#pragma once
// Whether the loader proxy loads polarity.dll into this game (docs/startup.md
// "Starting without Polarity"). When it doesn't, the proxy only forwards
// XInput.

#include <windows.h>

namespace sfv::proxy {

// Set by a proxy that knows every LoadChoice below, so the mod can tell an
// older proxy that would ignore POLARITY_LOAD.
constexpr wchar_t kLoaderVersion[] = L"2";

enum class LoadChoice { Polarity,
                        Ember,     // SFV Ember's launcher started the game
                        OneRun,    // POLARITY_LOAD=none: the hub restarted the game for one run
                        Argument,  // -cfn in the launch options
                        Setting }; // [loader] load=none in polarity.ini

// True when `word` is one whole argument of `line`, space- or tab-separated.
inline bool HasArgument(const wchar_t* line, const wchar_t* word) {
    if (!line) return false;
    const int n = lstrlenW(word);
    const int length = lstrlenW(line);
    for (int i = 0; i + n <= length; i++) {
        const bool starts = i == 0 || line[i - 1] == L' ' || line[i - 1] == L'\t';
        const bool ends = line[i + n] == 0 || line[i + n] == L' ' || line[i + n] == L'\t';
        if (starts && ends && CompareStringOrdinal(line + i, n, word, n, FALSE) == CSTR_EQUAL) return true;
    }
    return false;
}

inline bool IsNone(const wchar_t* value) { return value && lstrcmpiW(value, L"none") == 0; }

// `oneRun` is POLARITY_LOAD's value and `setting` [loader] load's (null or
// empty when unset).
inline LoadChoice ChooseLoad(const wchar_t* commandLine, bool emberLoaded, const wchar_t* oneRun, const wchar_t* setting) {
    if (emberLoaded || HasArgument(commandLine, L"-sfve_loader=launcher")) return LoadChoice::Ember;
    if (IsNone(oneRun)) return LoadChoice::OneRun;
    if (HasArgument(commandLine, L"-cfn")) return LoadChoice::Argument;
    if (IsNone(setting)) return LoadChoice::Setting;
    return LoadChoice::Polarity;
}

// Reads POLARITY_LOAD and clears it, so a game this one starts doesn't
// inherit it.
inline void TakeOneRunChoice(wchar_t* value, DWORD size) {
    const DWORD n = GetEnvironmentVariableW(L"POLARITY_LOAD", value, size);
    if (n == 0 || n >= size) value[0] = 0;
    SetEnvironmentVariableW(L"POLARITY_LOAD", nullptr);
}

inline LoadChoice ChooseLoadForThisGame(const wchar_t* ini) {
    wchar_t oneRun[16], setting[16];
    TakeOneRunChoice(oneRun, 16);
    GetPrivateProfileStringW(L"loader", L"load", L"polarity", setting, 16, ini);
    return ChooseLoad(GetCommandLineW(), GetModuleHandleW(L"sfv_ember.dll") != nullptr, oneRun, setting);
}

} // namespace sfv::proxy
