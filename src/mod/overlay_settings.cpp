// Polarity settings: the rows the settings screen draws, built from the live
// state, and what a change to each does (docs/overlay.md).

#include "mod/overlay_internal.h"

#include "core/text.h"
#include "mod/game_options.h"

namespace sfv::mod::overlay {

void UseServer(const std::string& chosen) {
    if (chosen.empty()) return;
    Act([chosen] {
        NetplayOptions& o = NetOptions();
        o.server = o.savedServer = chosen;
        auto& recent = o.recentServers;
        recent.erase(std::remove(recent.begin(), recent.end(), chosen), recent.end());
        recent.insert(recent.begin(), chosen);
        if (recent.size() > 6) recent.resize(6);
        if (!g_panelPath.empty()) ConfigSaveNetplayChoices(g_panelPath, o, o.stageCode);
        Log("overlay: server %s for the next sessions", chosen.c_str());
    });
}

std::vector<std::string> ServerChoices() {
    std::vector<std::string> list{kDefaultServer};
    for (const std::string& s : NetOptions().recentServers) {
        if (std::find(list.begin(), list.end(), s) == list.end()) list.push_back(s);
    }
    if (std::find(list.begin(), list.end(), NetOptions().server) == list.end()) list.push_back(NetOptions().server);
    return list;
}

std::string ServerLabel(const std::string& server) { return server == kDefaultServer ? std::string(TR(Str::common_public_server)) : server; }

namespace {

constexpr Str kPresetNames[] = {Str::settings_quality_low, Str::settings_quality_medium, Str::settings_quality_high,
                                Str::settings_quality_max, Str::settings_quality_auto, Str::settings_quality_custom};
constexpr Str kWindowModeNames[] = {Str::common_on, Str::settings_fullscreen_borderless, Str::common_off};
constexpr Str kLevelNames[] = {Str::settings_quality_low, Str::settings_quality_medium, Str::settings_quality_high, Str::settings_quality_max};

struct GroupRow {
    const char* id;
    Str label, line;
};

constexpr GroupRow kGroupRows[] = {{"scaling", Str::settings_scaling_label, Str::settings_scaling_line},
                                   {"antialiasing", Str::settings_antialiasing_label, Str::settings_antialiasing_line},
                                   {"postprocessing", Str::settings_postprocessing_label, Str::settings_postprocessing_line},
                                   {"shadow", Str::settings_shadow_label, Str::settings_shadow_line},
                                   {"texture", Str::settings_texture_label, Str::settings_texture_line},
                                   {"effects", Str::settings_effects_label, Str::settings_effects_line}};
constexpr GroupRow kVolumeRows[] = {{"bgm", Str::settings_bgm_label, Str::settings_bgm_line},
                                    {"sfx", Str::settings_sfx_label, Str::settings_sfx_line},
                                    {"charactervoice", Str::settings_character_voice_label, Str::settings_character_voice_line},
                                    {"announcer", Str::settings_announcer_label, Str::settings_announcer_line},
                                    {"othervoice", Str::settings_other_voice_label, Str::settings_other_voice_line}};

// The game's Graphics Settings and Sound Settings rows, in the game's order.
template <class Row>
void AddGameRows(Row& row) {
    auto describe = [](SettingsRow& r, Str section, Str line) {
        r.arrows = true;
        r.kicker = TR(section);
        r.title = r.label;
        r.lines = {TR(line), TR(Str::settings_game_line)};
    };
    GameGraphics g;
    if (GameGraphicsRead(&g)) {
        SettingsRow& res = row("resolution", Str::settings_section_display, TR(Str::settings_resolution_label));
        res.value = TRF(Str::settings_resolution_value, g.width, g.height);
        describe(res, Str::settings_section_display, Str::settings_resolution_line);
        if (g.window == GameWindowMode::Borderless) res.lines.insert(res.lines.begin() + 1, TR(Str::settings_resolution_borderless_line));
        SettingsRow& full = row("fullscreen", Str::settings_section_display, TR(Str::settings_fullscreen_label));
        full.value = TR(kWindowModeNames[static_cast<size_t>(g.window)]);
        describe(full, Str::settings_section_display, Str::settings_fullscreen_line);
        SettingsRow& quality = row("quality", Str::settings_section_quality, TR(Str::settings_quality_label));
        quality.value = TR(kPresetNames[static_cast<size_t>(g.preset)]);
        describe(quality, Str::settings_section_quality, Str::settings_quality_line);
        quality.lines.insert(quality.lines.begin() + 1, TR(Str::settings_quality_auto_line));
        for (size_t i = 0; i < std::size(kGroupRows); ++i) {
            SettingsRow& r = row(kGroupRows[i].id, Str::settings_section_quality, TR(kGroupRows[i].label));
            const int v = g.group[i];
            r.value = i == 0 ? std::to_string(v) : TR(kLevelNames[std::clamp(v, 0, kQualityLevelMax)]);
            describe(r, Str::settings_section_quality, kGroupRows[i].line);
        }
        SettingsRow& blur = row("motionblur", Str::settings_section_quality, TR(Str::settings_motion_blur_label));
        blur.value = TR(GameMotionBlur() ? Str::common_on : Str::common_off);
        describe(blur, Str::settings_section_quality, Str::settings_motion_blur_line);
        blur.lines.pop_back();
    }
    GameSound s;
    if (GameSoundRead(&s)) {
        for (size_t i = 0; i < std::size(kVolumeRows); ++i) {
            SettingsRow& r = row(kVolumeRows[i].id, Str::settings_section_sound, TR(kVolumeRows[i].label));
            r.value = std::to_string(s.volume[i]);
            describe(r, Str::settings_section_sound, kVolumeRows[i].line);
        }
        SettingsRow& r = row("informationvoice", Str::settings_section_sound, TR(Str::settings_information_voice_label));
        r.value = TR(s.informationVoice ? Str::common_on : Str::common_off);
        describe(r, Str::settings_section_sound, Str::settings_information_voice_line);
    }
}

// A press on one of the game's rows; false when the row is not one.
bool ApplyGameSetting(const SettingsInput& in) {
    if (!in.delta) return false;
    const int step = in.delta > 0 ? 1 : -1;
    for (size_t i = 0; i < std::size(kVolumeRows); ++i) {
        if (in.row != kVolumeRows[i].id) continue;
        GameSoundStep(static_cast<GameVolume>(i), step);
        return true;
    }
    for (size_t i = 0; i < std::size(kGroupRows); ++i) {
        if (in.row != kGroupRows[i].id) continue;
        GameGraphicsStepGroup(static_cast<GameQualityGroup>(i), step);
        return true;
    }
    if (in.row == "informationvoice") GameSoundToggleInformationVoice();
    else if (in.row == "resolution") GameGraphicsStepResolution(step);
    else if (in.row == "fullscreen") GameGraphicsStepWindowMode(step);
    else if (in.row == "quality") GameGraphicsStepPreset(step);
    else if (in.row == "motionblur") GameMotionBlurToggle();
    else return false;
    return true;
}

} // namespace

std::vector<SettingsRow> SettingsRows() {
    std::vector<SettingsRow> rows;
    auto row = [&](const char* id, Str section, const std::string& label) -> SettingsRow& {
        SettingsRow& r = rows.emplace_back();
        r.id = id;
        r.tab = section == Str::settings_section_online                                                ? SettingsTab::Online
                : section == Str::settings_section_training                                            ? SettingsTab::Training
                : section == Str::settings_section_display || section == Str::settings_section_quality ? SettingsTab::Graphics
                : section == Str::settings_section_sound                                               ? SettingsTab::Audio
                                                                                                       : SettingsTab::General;
        r.section = TR(section);
        r.label = label;
        return r;
    };
    const UpdateView u = UpdateViewNow();
    using U = UpdateView::State;
    const std::string current = u.current.empty() ? g_build : TRF(Str::common_version, u.current.c_str());
    if (u.state == U::Available || u.state == U::Downloading || u.state == U::Ready) {
        SettingsRow& r = row("install", Str::settings_section_updates, TRF(Str::settings_install_label, u.latest.c_str()));
        r.highlight = true;
        r.notice = true;
        r.kicker = TR(Str::settings_install_kicker);
        r.title = TRF(Str::common_version, u.latest.c_str());
        if (!u.notes.empty()) r.lines.push_back(u.published.empty() ? u.notes : TRF(Str::settings_install_notes_from, u.published.c_str(), u.notes.c_str()));
        r.goldFirst = !r.lines.empty();
        r.lines.push_back(TR(Str::settings_install_same_version));
        if (u.state == U::Available) {
            r.value = TR(Str::settings_install_value);
            r.action = TR(Str::settings_install_action);
            r.hint = TR(Str::settings_install_hint);
        } else if (u.state == U::Downloading) {
            const int pct = u.total ? static_cast<int>(100 * u.done / u.total) : 0;
            r.value = TRF(Str::settings_install_downloading, pct);
            r.hint = TR(Str::settings_install_downloading_hint);
        } else {
            r.value = TR(Str::settings_install_restart_value);
            r.action = TR(Str::settings_install_restart);
            r.hint = "";
        }
    }
    {
        SettingsRow& r = row("check", Str::settings_section_updates, TR(Str::settings_check_label));
        r.highlight = true;
        r.value = TR(u.state == U::Checking ? Str::settings_check_checking : u.state == U::Off ? Str::common_off
                                                                                               : Str::settings_check_action);
        r.enabled = u.state != U::Off;
        r.action = u.state == U::Checking ? "" : TR(Str::settings_check_action);
        r.kicker = TR(Str::settings_section_updates);
        r.title = current;
        switch (u.state) {
            case U::Off: r.lines = {TRF(Str::settings_check_off_line, u.message.c_str())}; break;
            case U::Idle: r.lines = {TR(Str::settings_check_idle)}; break;
            case U::Checking: r.lines = {TR(Str::settings_check_checking_line)}; break;
            case U::UpToDate: r.lines = {TR(Str::settings_check_up_to_date)}; break;
            case U::Available: r.lines = {TRF(Str::settings_check_available, u.latest.c_str())}; break;
            case U::Downloading: r.lines = {TRF(Str::settings_check_downloading, u.latest.c_str())}; break;
            case U::Ready: r.lines = {TRF(Str::settings_check_ready, u.latest.c_str())}; break;
            case U::Failed: r.lines = {TRF(Str::settings_check_failed, u.message.c_str())}; break;
        }
        r.hint = TR(Str::settings_check_hint);
    }
    {
        SettingsRow& r = row("checkstart", Str::settings_section_updates, TR(Str::settings_check_start_label));
        r.arrows = true;
        r.value = TR(ConfigReadMainIni(L"update", L"check", 1) ? Str::common_on : Str::common_off);
        r.kicker = TR(Str::settings_section_updates);
        r.title = TR(Str::settings_check_start_label);
        r.lines = {TR(Str::settings_check_start_line)};
    }
    {
        SettingsRow& r = row("loader", Str::settings_section_startup, TR(Str::settings_loader_label));
        r.arrows = true;
        r.value = TR(CfnModeStartsWithPolarity() ? Str::common_on : Str::common_off);
        r.kicker = TR(Str::settings_section_startup);
        r.title = TR(Str::settings_loader_label);
        r.lines = {TR(Str::settings_loader_line), TR(Str::settings_loader_back)};
    }
    {
        SettingsRow& r = row("name", Str::settings_section_online, TR(Str::settings_name_label));
        r.text = true;
        r.editValue = g_choices.name;
        r.value = g_choices.name[0] ? std::string(g_choices.name) : TRF(Str::settings_name_steam, NetLocalPlayerName().c_str());
        r.kicker = TR(Str::settings_section_online);
        r.title = g_choices.name[0] ? std::string(g_choices.name) : NetLocalPlayerName();
        r.lines = {TR(Str::settings_name_line), TR(Str::settings_name_deck)};
    }
    {
        SettingsRow& r = row("fps", Str::settings_section_online, TR(Str::settings_fps_label));
        r.arrows = true;
        r.value = TR(g_choices.showFps ? Str::common_shown : Str::common_hidden);
        r.kicker = TR(Str::settings_section_online);
        r.title = TR(Str::settings_fps_label);
        r.lines = {TR(Str::settings_fps_line)};
    }
    {
        SettingsRow& r = row("country", Str::settings_section_online, TR(Str::settings_country_label));
        r.arrows = true;
        r.value = TR(g_choices.shareCountry ? Str::common_shown : Str::common_hidden);
        r.kicker = TR(Str::settings_section_online);
        r.title = TR(Str::settings_country_label);
        r.lines = {TR(Str::settings_country_line), TR(Str::settings_country_hidden)};
    }
    {
        SettingsRow& r = row("wordfilter", Str::settings_section_online, TR(Str::settings_filter_label));
        r.arrows = true;
        r.value = TR(g_choices.wordFilter ? Str::common_on : Str::common_off);
        r.kicker = TR(Str::settings_section_online);
        r.title = TR(Str::settings_filter_label);
        r.lines = {TR(Str::settings_filter_line), TR(Str::settings_filter_always)};
    }
    {
        SettingsRow& r = row("streamer", Str::settings_section_online, TR(Str::settings_streamer_label));
        r.arrows = true;
        r.value = TR(g_choices.streamerMode ? Str::common_on : Str::common_off);
        r.kicker = TR(Str::settings_section_online);
        r.title = TR(Str::settings_streamer_label);
        r.lines = {TR(Str::settings_streamer_line), TR(Str::settings_streamer_copy)};
    }
    {
        SettingsRow& r = row("delay", Str::settings_section_online, TR(Str::settings_delay_label));
        const int fixed = NetOptions().delaySetting;
        r.arrows = true;
        r.value = fixed >= 0 ? FramesText(fixed) : std::string(TR(Str::common_auto));
        r.kicker = TR(Str::settings_section_online);
        r.title = fixed >= 0 ? TRF(Str::settings_delay_title_frames, FramesText(fixed).c_str()) : std::string(TR(Str::settings_delay_title_auto));
        r.lines = {fixed == 0  ? std::string(TR(Str::settings_delay_none))
                   : fixed > 0 ? TRF(Str::settings_delay_fixed, FramesText(fixed).c_str())
                               : std::string(TR(Str::settings_delay_auto)),
                   TR(Str::settings_delay_tradeoff)};
    }
    {
        SettingsRow& r = row("server", Str::settings_section_online, TR(Str::settings_server_label));
        const std::vector<std::string> servers = ServerChoices();
        r.arrows = servers.size() > 1;
        r.value = ServerLabel(NetOptions().server);
        r.kicker = TR(Str::settings_section_online);
        r.title = ServerLabel(NetOptions().server);
        r.lines = {TR(Str::settings_server_line), TR(Str::settings_server_others)};
    }
    {
        SettingsRow& r = row("autosave", Str::settings_section_online, TR(Str::settings_autosave_label));
        r.arrows = true;
        r.value = TR(g_choices.autosaveReplays ? Str::common_on : Str::common_off);
        r.kicker = TR(Str::settings_section_online);
        r.title = TR(Str::settings_autosave_label);
        r.lines = {TR(Str::settings_autosave_line), TR(Str::settings_autosave_off)};
    }
    {
        SettingsRow& r = row("trainingmenu", Str::settings_section_training, TR(Str::settings_training_menu_label));
        r.arrows = true;
        r.value = TR(TrainingMenuEnabled() ? Str::settings_training_menu_polarity : Str::settings_training_menu_game);
        r.kicker = TR(Str::settings_section_training);
        r.title = TR(Str::settings_training_menu_label);
        r.lines = {TR(Str::settings_training_menu_line)};
        if (TrainingMenuEnabled()) r.lines.push_back(TR(Str::settings_training_menu_moved));
    }
    if (!TrainingMenuEnabled()) {
        SettingsRow& r = row("hitboxes", Str::settings_section_training, TR(Str::settings_hitboxes_label));
        r.arrows = true;
        r.value = TR(HitboxesInTraining() ? Str::common_shown : Str::common_hidden);
        r.kicker = TR(Str::settings_section_training);
        r.title = TR(Str::settings_hitboxes_label);
        r.lines = {TR(Str::settings_hitboxes_line)};
    }
    if (!TrainingMenuEnabled()) {
        SettingsRow& r = row("framemeter", Str::settings_section_training, TR(Str::settings_meter_label));
        r.arrows = true;
        r.value = TR(FrameMeterInTraining() ? Str::common_shown : Str::common_hidden);
        r.kicker = TR(Str::settings_section_training);
        r.title = TR(Str::settings_meter_label);
        r.lines = {TR(Str::settings_meter_line)};
    }
    AddGameRows(row);
    {
        SettingsRow& r = row("bench", Str::settings_section_benchmark, TR(Str::settings_bench_label));
        r.highlight = true;
        r.value = TR(Str::settings_bench_action);
        r.action = TR(Str::settings_bench_action);
        r.hint = TR(Str::settings_bench_hint);
    }
    {
        const BenchmarkResult b = BenchmarkLast();
        SettingsRow& r = row("benchlast", Str::settings_section_benchmark, TR(Str::settings_bench_last_label));
        if (b.valid) {
            const std::time_t t = static_cast<std::time_t>(b.when);
            std::tm tm{};
            localtime_s(&tm, &t);
            const Str month = static_cast<Str>(static_cast<int>(Str::common_month_1) + std::clamp(tm.tm_mon, 0, 11));
            r.value = TRF(b.Pass() ? Str::settings_bench_last_pass : Str::settings_bench_last_fail, b.averageFps, TR(month), tm.tm_mday);
            r.action = TR(Str::settings_bench_last_action);
            r.hint = TR(Str::settings_bench_last_hint);
        } else {
            r.value = TR(Str::settings_bench_last_none);
            r.enabled = false;
        }
    }
    {
        SettingsRow& r = row("reports", Str::settings_section_reports, TR(Str::settings_reports_label));
        r.arrows = true;
        r.value = TR(g_choices.uploadReports ? Str::common_on : Str::common_off);
        r.kicker = TR(Str::settings_section_reports);
        r.title = TR(Str::settings_reports_label);
        r.lines = {TR(Str::settings_reports_line), TR(Str::settings_reports_what)};
    }
    {
        SettingsRow& r = row("folder", Str::settings_section_reports, TR(Str::settings_folder_label));
        r.highlight = true;
        r.value = TR(Str::settings_folder_action);
        r.action = TR(Str::settings_folder_action);
        r.kicker = TR(Str::settings_folder_kicker);
        std::string path;
        for (wchar_t ch : FilesDataDir()) path += ch < 128 ? static_cast<char>(ch) : '_';
        r.title = path;
        r.lines = {TR(Str::settings_folder_line)};
        r.hint = TR(Str::settings_folder_hint);
    }
    {
        SettingsRow& r = row("pack", Str::settings_section_reports, TR(Str::settings_pack_label));
        r.highlight = true;
        r.value = TR(Str::settings_pack_value);
        r.action = TR(Str::settings_pack_action);
        r.kicker = TR(Str::settings_pack_kicker);
        r.title = TR(Str::settings_pack_label);
        r.lines = {TR(Str::settings_pack_line)};
        if (!g_packResult.empty()) r.lines.push_back(g_packResult);
    }
    {
        SettingsRow& r = row("credits", Str::settings_section_about, TR(Str::settings_credits_label));
        r.kicker = TR(Str::settings_section_about);
        r.title = TR(Str::settings_credits_label);
        r.lines = {"Dear ImGui by Omar Cornut, MIT",
                   "GekkoNet and Weyvelength by Jamie Meyer, BSD 2-Clause",
                   "MinHook by Tsuda Kageyu, BSD 2-Clause",
                   "libjuice by Paul-Louis Ageneau, MPL 2.0",
                   "Asio by Christopher M. Kohlhoff, Boost Software License 1.0",
                   "zpp::bits by Eyal Z, MIT",
                   "Barlow, Archivo Black and Noto Sans CJK fonts, SIL Open Font License 1.1",
                   "IP Geolocation by DB-IP (db-ip.com), CC BY 4.0",
                   "List of Dirty, Naughty, Obscene, and Otherwise Bad Words (LDNOOBW), CC BY 4.0"};
    }
    return rows;
}

void ApplySetting(const SettingsInput& in) {
    if (ApplyGameSetting(in)) return;
    if (in.row == "install" && in.confirm) {
        if (UpdateViewNow().state == UpdateView::State::Ready) {
            std::string error;
            if (!GameRestart(g_window, RestartWith::Polarity, &error)) g_packResult = TRF(Str::settings_restart_failed, error.c_str());
        } else UpdateInstall();
    } else if (in.row == "check" && in.confirm) UpdateCheck();
    else if (in.row == "bench" && in.confirm) OpenBenchmarkModal(false);
    else if (in.row == "benchlast" && in.confirm) OpenBenchmarkModal(true);
    else if (in.row == "checkstart" && in.delta) ConfigSaveMainIni(L"update", L"check", ConfigReadMainIni(L"update", L"check", 1) ? 0 : 1);
    else if (in.row == "loader" && in.delta) CfnModeSetStartsWithPolarity(!CfnModeStartsWithPolarity());
    else if (in.row == "trainingmenu" && in.delta) TrainingMenuSetEnabled(!TrainingMenuEnabled());
    else if (in.row == "hitboxes" && in.delta) HitboxesSetInTraining(!HitboxesInTraining());
    else if (in.row == "framemeter" && in.delta) FrameMeterSetInTraining(!FrameMeterInTraining());
    else if (in.row == "name" && in.typed) {
        std::snprintf(g_choices.name, sizeof(g_choices.name), "%s", in.text.c_str());
        SaveChoices();
    } else if (in.row == "delay" && in.delta) {
        const int n = kMaxDelaySetting + 2;
        const int8_t next = static_cast<int8_t>(((NetOptions().delaySetting + 1 + in.delta) % n + n) % n - 1);
        NetOptions().delaySetting = next;
        Act([next] {
            NetOptions().delaySetting = next;
            if (!g_panelPath.empty()) ConfigSaveNetplayChoices(g_panelPath, NetOptions(), NetOptions().stageCode);
            Log("overlay: input delay setting %s", next >= 0 ? std::to_string(next).c_str() : "auto");
        });
    } else if (in.row == "fps" && in.delta) {
        g_choices.showFps = !g_choices.showFps;
        SaveChoices();
    } else if (in.row == "country" && in.delta) {
        g_choices.shareCountry = !g_choices.shareCountry;
        SaveChoices();
    } else if (in.row == "wordfilter" && in.delta) {
        g_choices.wordFilter = !g_choices.wordFilter;
        RoomsSetWordFilter(g_choices.wordFilter);
        SaveChoices();
    } else if (in.row == "streamer" && in.delta) {
        g_choices.streamerMode = !g_choices.streamerMode;
        RoomsScreenSetStreamerMode(g_choices.streamerMode);
        SaveChoices();
    } else if (in.row == "autosave" && in.delta) {
        g_choices.autosaveReplays = !g_choices.autosaveReplays;
        SaveChoices();
    } else if (in.row == "reports" && in.delta) {
        g_choices.uploadReports = !g_choices.uploadReports;
        SaveChoices();
    } else if (in.row == "server" && in.delta) {
        const std::vector<std::string> servers = ServerChoices();
        const auto at = std::find(servers.begin(), servers.end(), NetOptions().server);
        const int i = at == servers.end() ? 0 : static_cast<int>(at - servers.begin());
        const int n = static_cast<int>(servers.size());
        const std::string next = servers[((i + in.delta) % n + n) % n];
        if (next != NetOptions().server) {
            UseServer(next);
            RoomsClose();
        }
    } else if (in.row == "folder" && in.confirm) FilesOpenDataFolder();
    else if (in.row == "pack" && in.confirm) {
        std::string error;
        const std::wstring zip = FilesPackLogsToShare(&error);
        if (zip.empty()) g_packResult = TRF(Str::settings_pack_failed, error.c_str());
        else {
            std::string name;
            for (wchar_t ch : zip.substr(zip.find_last_of(L'\\') + 1)) name += ch < 128 ? static_cast<char>(ch) : '_';
            g_packResult = TRF(Str::settings_pack_done, name.c_str());
            FilesOpenDataFolder(zip);
        }
    }
}

} // namespace sfv::mod::overlay
