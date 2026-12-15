// Connect to CFN: the save backup and the restart without Polarity (docs/overlay.md).

#include "mod/cfn_mode.h"

#include "mod/battle_data.h"
#include "mod/files.h"
#include "mod/game_restart.h"
#include "mod/log.h"

#include <windows.h>

#include <cstdio>
#include <cwchar>

namespace sfv::mod {

namespace {

constexpr int kLoaderWithOneRun = 2;
constexpr size_t kKeptBackups = 5;
const wchar_t* const kSaveFiles[] = {L"GameProgressSave.sav", L"GameSystemSave.sav"};

std::wstring SaveDir() {
    wchar_t local[MAX_PATH] = {};
    const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return L"";
    return std::wstring(local) + L"\\StreetFighterV\\Saved\\SaveGames";
}

std::wstring BackupDir() { return FilesDataDir() + L"\\save-backups"; }

std::wstring LoaderIni() {
    const std::wstring data = FilesDataDir();
    return data.substr(0, data.find_last_of(L"\\/")) + L"\\polarity.ini";
}

// Copies each save that exists to save-backups\<stamp>_<name>, keeping the
// latest few of each.
bool BackUpSaves(std::string* error) {
    const std::wstring from = SaveDir(), to = BackupDir();
    if (from.empty() || !FilesEnsureDirectory(to)) {
        if (error) *error = "the save backup folder could not be made";
        return false;
    }
    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t stamp[32];
    swprintf(stamp, 32, L"%04u-%02u-%02u_%02u-%02u-%02u", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    int copied = 0;
    for (const wchar_t* name : kSaveFiles) {
        const std::wstring source = from + L"\\" + name;
        if (GetFileAttributesW(source.c_str()) == INVALID_FILE_ATTRIBUTES) continue;
        if (!CopyFileW(source.c_str(), (to + L"\\" + stamp + L"_" + name).c_str(), FALSE)) {
            Log("cfn: cannot back up %s (error %lu)", FilesUtf8Path(name).c_str(), GetLastError());
            if (error) *error = "the save could not be backed up";
            return false;
        }
        FilesPruneOldest(to, std::wstring(L"*_") + name, kKeptBackups);
        copied++;
    }
    Log("cfn: backed up %d save files to %s", copied, FilesUtf8Path(to).c_str());
    return true;
}

} // namespace

bool CfnModeOffered() {
    wchar_t version[8] = {};
    const DWORD n = GetEnvironmentVariableW(L"POLARITY_LOADER", version, 8);
    return n > 0 && n < 8 && _wtoi(version) >= kLoaderWithOneRun;
}

std::string CfnModeBattleMods() {
    std::string list;
    for (const ModPak& p : BattleDataScanModPaks().paks) {
        if (!p.Battle()) continue;
        if (!list.empty()) list += ", ";
        list += p.name.substr(p.name.find_last_of("\\/") + 1);
    }
    return list;
}

bool CfnModeStart(void* window, std::string* error) {
    Log("cfn: starting the game again without Polarity");
    return BackUpSaves(error) && GameRestart(window, RestartWith::NoPolarity, error);
}

bool CfnModeStartsWithPolarity() {
    wchar_t load[16];
    GetPrivateProfileStringW(L"loader", L"load", L"polarity", load, 16, LoaderIni().c_str());
    return _wcsicmp(load, L"none") != 0;
}

void CfnModeSetStartsWithPolarity(bool with) {
    WritePrivateProfileStringW(L"loader", L"load", with ? L"polarity" : L"none", LoaderIni().c_str());
    Log("cfn: the game starts %s from the next start ([loader] load)", with ? "with Polarity" : "without Polarity");
}

} // namespace sfv::mod
