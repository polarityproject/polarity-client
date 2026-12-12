// Costume folders that look missing from the paks (pak_hide.h).

#include "mod/pak_hide.h"

#include "mod/lifecycle.h"
#include "mod/log.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdint>
#include <cwctype>
#include <memory>
#include <sstream>
#include <vector>

namespace sfv::mod {

namespace {

// FPakPlatformFile's table (pak_textures.cpp reads through the same one).
constexpr uint32_t kPakFileVtable = 0x33C49D8;
constexpr int kSlotFileExists = 9, kSlotFileSize = 10, kSlotOpenRead = 19;
constexpr int kLoggedHits = 20;

using ExistsFn = bool (*)(void*, const wchar_t*);
using SizeFn = int64_t (*)(void*, const wchar_t*);
using OpenFn = void* (*)(void*, const wchar_t*, bool);

struct Folder {
    std::string name;
    std::wstring needle;
    std::atomic<int> hits{0};
};

std::vector<std::unique_ptr<Folder>> g_folders;
void** g_table = nullptr;
ExistsFn g_exists = nullptr;
SizeFn g_size = nullptr;
OpenFn g_open = nullptr;
std::atomic<int> g_logged{0};

// The hidden folder a path lies in, or null. Paths come as the engine gives
// them ("../../../StreetFighterV/Content/Chara/Z32/SkelMesh/06/...").
Folder* HiddenFolder(const wchar_t* path) {
    if (!path) return nullptr;
    std::wstring lower(path);
    for (wchar_t& c : lower) c = c == L'\\' ? L'/' : static_cast<wchar_t>(std::towlower(c));
    for (const auto& f : g_folders) {
        if (lower.find(f->needle) != std::wstring::npos) return f.get();
    }
    return nullptr;
}

bool Hidden(const wchar_t* path, const char* call) {
    Folder* f = HiddenFolder(path);
    if (!f) return false;
    f->hits++;
    if (g_logged++ < kLoggedHits) {
        std::string narrow;
        for (const wchar_t* p = path; *p; p++) narrow += *p < 0x80 ? static_cast<char>(*p) : '?';
        Log("pakhide: %s %s: hidden", call, narrow.c_str());
    }
    return true;
}

bool ExistsDetour(void* self, const wchar_t* path) {
    HookGuard guard;
    return Hidden(path, "FileExists") ? false : g_exists(self, path);
}

int64_t SizeDetour(void* self, const wchar_t* path) {
    HookGuard guard;
    return Hidden(path, "FileSize") ? -1 : g_size(self, path);
}

void* OpenDetour(void* self, const wchar_t* path, bool allowWrite) {
    HookGuard guard;
    return Hidden(path, "OpenRead") ? nullptr : g_open(self, path, allowWrite);
}

bool WriteSlot(int slot, void* value) {
    DWORD old = 0;
    if (!VirtualProtect(g_table + slot, sizeof(void*), PAGE_READWRITE, &old)) return false;
    InterlockedExchangePointer(g_table + slot, value);
    VirtualProtect(g_table + slot, sizeof(void*), old, &old);
    return true;
}

// "Z32/06" -> "/chara/z32/skelmesh/06/"; empty when it is not a pair.
std::wstring Needle(const std::string& pair) {
    const size_t slash = pair.find('/');
    if (slash == std::string::npos || slash == 0 || slash + 1 == pair.size()) return L"";
    std::wstring out = L"/chara/";
    for (size_t i = 0; i < pair.size(); i++) {
        const char c = pair[i];
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != '/') return L"";
        if (i == slash) out += L"/skelmesh/";
        else out += static_cast<wchar_t>(std::tolower(static_cast<unsigned char>(c)));
    }
    return out + L"/";
}

} // namespace

bool PakHideInstall(const GameImage& image, const std::string& folders) {
    if (folders.empty()) return false;
    std::string list = folders;
    std::replace(list.begin(), list.end(), ',', ' ');
    std::stringstream ss(list);
    for (std::string pair; ss >> pair;) {
        const std::wstring needle = Needle(pair);
        if (needle.empty()) {
            Log("pakhide: \"%s\" is not a code/folder pair (Z32/06): skipped", pair.c_str());
            continue;
        }
        auto f = std::make_unique<Folder>();
        f->name = pair;
        f->needle = needle;
        g_folders.push_back(std::move(f));
    }
    if (g_folders.empty()) return false;
    g_table = image.At<void**>(kPakFileVtable);
    for (const int slot : {kSlotFileExists, kSlotFileSize, kSlotOpenRead}) {
        if (!ImageHolds(reinterpret_cast<uintptr_t>(g_table[slot]))) {
            Log("pakhide: the pak file's table is not this build's: nothing hidden");
            g_folders.clear();
            return false;
        }
    }
    g_exists = reinterpret_cast<ExistsFn>(g_table[kSlotFileExists]);
    g_size = reinterpret_cast<SizeFn>(g_table[kSlotFileSize]);
    g_open = reinterpret_cast<OpenFn>(g_table[kSlotOpenRead]);
    const bool ok = WriteSlot(kSlotFileExists, reinterpret_cast<void*>(&ExistsDetour)) &&
                    WriteSlot(kSlotFileSize, reinterpret_cast<void*>(&SizeDetour)) &&
                    WriteSlot(kSlotOpenRead, reinterpret_cast<void*>(&OpenDetour));
    Log("pakhide: %s %s", ok ? "costume folders look missing:" : "cannot write the pak file's table:", folders.c_str());
    return ok;
}

void PakHideRemove() {
    if (!g_exists) return;
    WriteSlot(kSlotFileExists, reinterpret_cast<void*>(g_exists));
    WriteSlot(kSlotFileSize, reinterpret_cast<void*>(g_size));
    WriteSlot(kSlotOpenRead, reinterpret_cast<void*>(g_open));
    g_exists = nullptr;
}

std::string PakHideStatus() {
    if (!g_exists) return "pakhide: off ([debug] hide_costumes)";
    std::string out = "pakhide:";
    for (const auto& f : g_folders) out += " " + f->name + "=" + std::to_string(f->hits.load());
    return out + " lookups hidden";
}

} // namespace sfv::mod
