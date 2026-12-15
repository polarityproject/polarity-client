// Starting the game again, with or without Polarity (docs/startup.md).

#include "mod/game_restart.h"

#include "mod/log.h"

#include <windows.h>

namespace sfv::mod {

namespace {

// Set only around CreateProcess, so the new process inherits them and this
// one keeps none.
struct ScopedEnvironment {
    const wchar_t* name;

    ScopedEnvironment(const wchar_t* n, const wchar_t* value) : name(n) { SetEnvironmentVariableW(name, value); }

    ~ScopedEnvironment() { SetEnvironmentVariableW(name, nullptr); }
};

} // namespace

bool GameRestart(void* window, RestartWith with, std::string* error) {
    wchar_t exe[MAX_PATH] = {};
    if (!GetModuleFileNameW(nullptr, exe, MAX_PATH)) {
        if (error) *error = "cannot find the game's program";
        return false;
    }
    std::wstring dir = exe;
    dir = dir.substr(0, dir.find_last_of(L"\\/"));
    std::wstring command = GetCommandLineW();
    const std::wstring pid = std::to_wstring(GetCurrentProcessId());
    const bool without = with == RestartWith::NoPolarity;
    PROCESS_INFORMATION pi{};
    DWORD failure = 0;
    {
        const ScopedEnvironment wait(L"POLARITY_WAIT_PID", pid.c_str());
        const ScopedEnvironment sfvrWait(L"SFVR_WAIT_PID", pid.c_str());
        const ScopedEnvironment load(L"POLARITY_LOAD", without ? L"none" : nullptr);
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        if (!CreateProcessW(exe, command.data(), nullptr, nullptr, FALSE, 0, nullptr, dir.c_str(), &si, &pi)) failure = GetLastError();
    }
    if (failure) {
        Log("restart: cannot start the game again (error %lu)", failure);
        if (error) *error = "the game could not start again (error " + std::to_string(failure) + ")";
        return false;
    }
    Log("restart: started the game again%s (process %lu); closing this one", without ? " without Polarity" : "", pi.dwProcessId);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    PostMessageW(static_cast<HWND>(window), WM_CLOSE, 0, 0);
    return true;
}

} // namespace sfv::mod
