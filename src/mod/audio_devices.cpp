// The sound output device: logged, and the game's sound updates held while
// it changes (audio_devices.h).

#include "mod/audio_devices.h"

#include "mod/image.h"
#include "mod/lifecycle.h"
#include "mod/log.h"
#include "mod/sfv_offsets.h"

#include <windows.h>

#include <initguid.h>

#include <mmdeviceapi.h>
#include <mmreg.h>

#include <atomic>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <thread>

namespace sfv::mod {
namespace {

// The middleware's lock: take and let go (CRI, see audio_devices.h).
constexpr game::CodeSite kSoundLock{
    "sound lock", 0x914F8, {0x48, 0x83, 0xEC, 0x28, 0x48, 0x8B, 0x0D, 0xB5, 0x07, 0xD5, 0x03, 0xE8, 0xBC, 0xC7, 0x08, 0x00}};
constexpr game::CodeSite kSoundUnlock{
    "sound unlock", 0x91514, {0x48, 0x8B, 0x0D, 0x9D, 0x07, 0xD5, 0x03, 0xFF, 0x0D, 0x93, 0x07, 0xD5, 0x03}};
constexpr size_t kUnlockBytes = 13;
// How long a change holds the game's sound updates.
constexpr DWORD kHoldMs = 250;

using LockFn = void (*)();
LockFn g_lock = nullptr, g_unlock = nullptr;
bool g_hold = false;

struct DeviceEvent {
    enum class Kind { DefaultChanged,
                      StateChanged,
                      Added,
                      Removed } kind;
    std::wstring id;
    DWORD state = 0;
};

std::mutex g_mutex;
std::deque<DeviceEvent> g_events;
// The default output last seen (helper thread only): Windows can announce
// one change more than once, and the repeats neither log nor hold.
std::wstring g_default;
HANDLE g_wake = nullptr, g_stop = nullptr;
std::atomic<bool> g_running{false};

void AudioQueue(DeviceEvent event) {
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (g_events.size() < 64) g_events.push_back(std::move(event));
    }
    if (g_wake) SetEvent(g_wake);
}

// Callbacks come on Windows' threads and only queue: the helper thread does
// the rest, since a callback must not block.
class Listener final : public IMMNotificationClient {
public:
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs_; }

    ULONG STDMETHODCALLTYPE Release() override { return --refs_; }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
        if (iid == __uuidof(IUnknown) || iid == __uuidof(IMMNotificationClient)) {
            *out = static_cast<IMMNotificationClient*>(this);
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }

    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow flow, ERole role, LPCWSTR id) override {
        if (flow == eRender && role == eConsole) AudioQueue({DeviceEvent::Kind::DefaultChanged, id ? id : L""});
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR id, DWORD state) override {
        AudioQueue({DeviceEvent::Kind::StateChanged, id ? id : L"", state});
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR id) override {
        AudioQueue({DeviceEvent::Kind::Added, id ? id : L""});
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR id) override {
        AudioQueue({DeviceEvent::Kind::Removed, id ? id : L""});
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override { return S_OK; }

private:
    std::atomic<ULONG> refs_{1};
};

Listener g_listener;

const char* AudioFormFactor(UINT factor) {
    switch (factor) {
        case RemoteNetworkDevice: return "network";
        case Speakers: return "speakers";
        case LineLevel: return "line out";
        case Headphones: return "headphones";
        case Headset: return "headset";
        case Handset: return "handset";
        case SPDIF: return "S/PDIF";
        case DigitalAudioDisplayDevice: return "HDMI or DisplayPort";
        default: return "unknown kind";
    }
}

const char* AudioStateName(DWORD state) {
    switch (state) {
        case DEVICE_STATE_ACTIVE: return "active";
        case DEVICE_STATE_DISABLED: return "disabled";
        case DEVICE_STATE_NOTPRESENT: return "not present";
        case DEVICE_STATE_UNPLUGGED: return "unplugged";
        default: return "unknown state";
    }
}

// "speakers, 2 channels, 48000 Hz, 24 bit" for a device; empty when it is
// not an output or can't be read. The name stays out of the log.
std::string AudioDescribe(IMMDevice* device) {
    IMMEndpoint* endpoint = nullptr;
    EDataFlow flow = eCapture;
    if (SUCCEEDED(device->QueryInterface(__uuidof(IMMEndpoint), reinterpret_cast<void**>(&endpoint)))) {
        endpoint->GetDataFlow(&flow);
        endpoint->Release();
    }
    if (flow != eRender) return {};
    IPropertyStore* store = nullptr;
    if (FAILED(device->OpenPropertyStore(STGM_READ, &store))) return "an output (properties unreadable)";
    std::string text;
    PROPVARIANT value;
    PropVariantInit(&value);
    if (SUCCEEDED(store->GetValue(PKEY_AudioEndpoint_FormFactor, &value)) && value.vt == VT_UI4) {
        text = AudioFormFactor(value.ulVal);
    } else {
        text = "unknown kind";
    }
    PropVariantClear(&value);
    if (SUCCEEDED(store->GetValue(PKEY_AudioEngine_DeviceFormat, &value)) && value.vt == VT_BLOB &&
        value.blob.cbSize >= sizeof(WAVEFORMATEX)) {
        WAVEFORMATEX format;
        std::memcpy(&format, value.blob.pBlobData, sizeof(format));
        text += ", " + std::to_string(format.nChannels) + " channels, " + std::to_string(format.nSamplesPerSec) +
                " Hz, " + std::to_string(format.wBitsPerSample) + " bit";
    }
    PropVariantClear(&value);
    store->Release();
    return text;
}

std::string AudioDescribeId(IMMDeviceEnumerator* devices, const std::wstring& id) {
    IMMDevice* device = nullptr;
    if (id.empty() || FAILED(devices->GetDevice(id.c_str(), &device))) return {};
    std::string text = AudioDescribe(device);
    device->Release();
    return text;
}

void AudioLogDefault(IMMDeviceEnumerator* devices, const char* when) {
    IMMDevice* device = nullptr;
    if (FAILED(devices->GetDefaultAudioEndpoint(eRender, eConsole, &device))) {
        Log("sound: no default output %s", when);
        return;
    }
    Log("sound: default output %s: %s", when, AudioDescribe(device).c_str());
    LPWSTR id = nullptr;
    if (SUCCEEDED(device->GetId(&id)) && id) {
        g_default = id;
        CoTaskMemFree(id);
    }
    device->Release();
}

// Takes the middleware's lock for kHoldMs. A change that comes in meanwhile
// holds again once this hold ends.
void AudioHoldSound() {
    if (!g_hold || !g_lock || !g_unlock) return;
    g_lock();
    Sleep(kHoldMs);
    g_unlock();
    Log("sound: held the game's sound updates for %lu ms while the output changed", kHoldMs);
}

void AudioProcess(IMMDeviceEnumerator* devices) {
    std::deque<DeviceEvent> events;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        events.swap(g_events);
    }
    bool hold = false;
    for (const DeviceEvent& e : events) {
        const std::string what = AudioDescribeId(devices, e.id);
        switch (e.kind) {
            case DeviceEvent::Kind::DefaultChanged:
                if (e.id == g_default) break;
                g_default = e.id;
                Log("sound: the default output changed to %s", what.empty() ? "none" : what.c_str());
                hold = true;
                break;
            case DeviceEvent::Kind::StateChanged:
                if (what.empty()) break; // an input
                Log("sound: an output (%s) is now %s", what.c_str(), AudioStateName(e.state));
                hold = true;
                break;
            case DeviceEvent::Kind::Added:
                if (!what.empty()) Log("sound: an output was added (%s)", what.c_str());
                break;
            case DeviceEvent::Kind::Removed: Log("sound: a device was removed"); break;
        }
    }
    if (hold) AudioHoldSound();
}

void AudioListen() {
    ThreadGuard running;
    if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) {
        Log("sound: COM did not start; output changes go unlogged");
        return;
    }
    IMMDeviceEnumerator* devices = nullptr;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator),
                                reinterpret_cast<void**>(&devices)))) {
        Log("sound: no device enumerator; output changes go unlogged");
        CoUninitialize();
        return;
    }
    AudioLogDefault(devices, "at start");
    const bool listening = SUCCEEDED(devices->RegisterEndpointNotificationCallback(&g_listener));
    if (!listening) Log("sound: cannot listen for output changes");
    const HANDLE waits[2] = {g_stop, g_wake};
    while (listening && WaitForMultipleObjects(2, waits, FALSE, INFINITE) == WAIT_OBJECT_0 + 1) {
        AudioProcess(devices);
    }
    if (listening) devices->UnregisterEndpointNotificationCallback(&g_listener);
    devices->Release();
    CoUninitialize();
}

bool AudioSiteMatches(const GameImage& image, const game::CodeSite& site, size_t bytes) {
    const auto* code = image.At<const uint8_t*>(site.rva);
    if (std::memcmp(code, site.bytes, bytes) == 0) return true;
    Log("sound: signature mismatch at %s; output changes are only logged", site.name);
    return false;
}

} // namespace

bool AudioDevicesInstall(const GameImage& image, bool hold) {
    if (g_running.exchange(true)) return true;
    if (hold && AudioSiteMatches(image, kSoundLock, sizeof(kSoundLock.bytes)) &&
        AudioSiteMatches(image, kSoundUnlock, kUnlockBytes)) {
        g_lock = reinterpret_cast<LockFn>(image.base + kSoundLock.rva);
        g_unlock = reinterpret_cast<LockFn>(image.base + kSoundUnlock.rva);
    }
    g_hold = hold;
    if (!hold) Log("sound: output changes are only logged ([control] hold_sound_on_device_change=0)");
    g_wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    g_stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!g_wake || !g_stop) return false;
    std::thread(AudioListen).detach();
    return true;
}

void AudioDevicesRemove() {
    if (g_stop) SetEvent(g_stop);
}

} // namespace sfv::mod
