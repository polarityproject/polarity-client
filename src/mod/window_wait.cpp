// Waits on the game thread that answer sent messages (window_wait.h).

#include "mod/window_wait.h"

#include "mod/image.h"
#include "mod/lifecycle.h"
#include "mod/local_input.h"
#include "mod/log.h"

#include <windows.h>

#include <atomic>
#include <intrin.h>

namespace sfv::mod {
namespace {

// The exe's import entry for KERNEL32!WaitForSingleObject.
constexpr uint32_t kWaitImport = 0x2C28358;

using WaitFn = DWORD(WINAPI*)(HANDLE, DWORD);
WaitFn g_next = nullptr;
void** g_slot = nullptr;
uintptr_t g_base = 0;
std::atomic<DWORD> g_windowThread{0};
constexpr ULONGLONG kLookupEveryMs = 100;
std::atomic<ULONGLONG> g_nextLookup{0};
std::atomic<long long> g_answered{0};
std::atomic<bool> g_told{false};

bool WaitWriteSlot(void** slot, void* value) {
    DWORD old = 0;
    if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &old)) return false;
    InterlockedExchangePointer(slot, value);
    VirtualProtect(slot, sizeof(void*), old, &old);
    return true;
}

bool WaitOnWindowThread() {
    DWORD thread = g_windowThread.load(std::memory_order_relaxed);
    if (!thread) {
        // Until the window exists, look for it at most every 100 ms: waits
        // come from many threads, often.
        const ULONGLONG now = GetTickCount64();
        if (now < g_nextLookup.load(std::memory_order_relaxed)) return false;
        g_nextLookup.store(now + kLookupEveryMs, std::memory_order_relaxed);
        const HWND window = InputGameWindow();
        if (!window) return false;
        thread = GetWindowThreadProcessId(window, nullptr);
        g_windowThread.store(thread, std::memory_order_relaxed);
    }
    return thread == GetCurrentThreadId();
}

DWORD WINAPI WaitDetour(HANDLE handle, DWORD ms) {
    if (ms == 0 || !WaitOnWindowThread()) return g_next(handle, ms);
    HookGuard guard;
    const ULONGLONG start = GetTickCount64();
    for (;;) {
        DWORD left = INFINITE;
        if (ms != INFINITE) {
            const ULONGLONG spent = GetTickCount64() - start;
            if (spent >= ms) return WAIT_TIMEOUT;
            left = static_cast<DWORD>(ms - spent);
        }
        const DWORD result = MsgWaitForMultipleObjectsEx(1, &handle, left, QS_SENDMESSAGE, 0);
        if (result != WAIT_OBJECT_0 + 1) return result;
        // Delivers the messages other threads sent this one; nothing else.
        MSG message;
        PeekMessageW(&message, nullptr, 0, 0, PM_NOREMOVE | PM_QS_SENDMESSAGE);
        g_answered.fetch_add(1, std::memory_order_relaxed);
        if (!g_told.exchange(true)) {
            const auto from = reinterpret_cast<uintptr_t>(_ReturnAddress());
            Log("window wait: answered a message sent during the game's wait (returns to rva 0x%llx)",
                static_cast<unsigned long long>(from - g_base));
        }
    }
}

} // namespace

bool WindowWaitInstall(const GameImage& image, bool on) {
    if (!on) {
        Log("window wait: off ([control] answer_during_waits=0)");
        return false;
    }
    void** slot = image.At<void**>(kWaitImport);
    if (!IsReadable(slot, sizeof(void*))) {
        Log("window wait: the import entry is not readable; NOT installed");
        return false;
    }
    void* current = *slot;
    const HMODULE kernel32 = GetModuleHandleW(L"kernel32.dll");
    const HMODULE kernelbase = GetModuleHandleW(L"kernelbase.dll");
    void* fromKernel32 = kernel32 ? reinterpret_cast<void*>(GetProcAddress(kernel32, "WaitForSingleObject")) : nullptr;
    void* fromKernelbase =
        kernelbase ? reinterpret_cast<void*>(GetProcAddress(kernelbase, "WaitForSingleObject")) : nullptr;
    if (!current || (current != fromKernel32 && current != fromKernelbase)) {
        Log("window wait: the import entry holds %p, not WaitForSingleObject; NOT installed", current);
        return false;
    }
    g_base = image.base;
    g_next = reinterpret_cast<WaitFn>(current);
    if (!WaitWriteSlot(slot, reinterpret_cast<void*>(&WaitDetour))) {
        Log("window wait: cannot write the import entry (error %lu); NOT installed", GetLastError());
        return false;
    }
    g_slot = slot;
    Log("window wait: the game thread answers sent messages while it waits");
    return true;
}

void WindowWaitRemove() {
    if (!g_slot) return;
    if (*g_slot == reinterpret_cast<void*>(&WaitDetour)) {
        WaitWriteSlot(g_slot, reinterpret_cast<void*>(g_next));
    } else {
        Log("window wait: the import entry was replaced after ours; left as it is");
    }
    g_slot = nullptr;
}

long long WindowWaitAnswered() { return g_answered.load(std::memory_order_relaxed); }

} // namespace sfv::mod
