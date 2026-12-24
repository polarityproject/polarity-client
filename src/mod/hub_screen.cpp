// The hub: its tiles, the Custom Rooms panel, the problem and update modals (docs/overlay.md).

#include "mod/hub_screen.h"

#include "core/text.h"
#include "mod/log.h"
#include "mod/ui_kit.h"
#include "mod/ui_sound.h"

#include <imgui.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <mutex>
#include <string>
#include <vector>

namespace sfv::mod {
namespace {

using namespace ui;

enum class Icon { Pad,
                  Training,
                  Rooms,
                  Log,
                  Chat,
                  Globe,
                  Star,
                  None };

struct Entry {
    HubAction action;
    const char* title;
    Icon icon;
    std::string info;
    std::string text;
    std::string chara, stage;
};

struct Frame {
    float x, y, w, h;
};

std::atomic<bool> g_open{false};
// The tiles, in the entries' order.
constexpr int kPlayOffline = 0, kCustomRooms = 1, kBattleLog = 2, kMyCharacter = 3, kQuickTraining = 4, kDiscord = 5,
              kConnectCfn = 6, kExtraBattles = 7;
// The left column, top to bottom; a tile that isn't offered leaves no gap.
constexpr int kColumnOrder[] = {kQuickTraining, kExtraBattles, kBattleLog, kPlayOffline, kConnectCfn, kDiscord};
int g_focus = kCustomRooms;
int g_column = kPlayOffline;
double g_openedAt = 0;
bool g_fromBlack = false;
float g_blackFade = 0;
bool g_clickedTile = false;

// The left column's tiles share one height, from the panel's top (y 118) to
// the bottom of My Character (y 824).
constexpr float kColumnTop = 118, kColumnBottom = 824, kColumnGap = 16, kColumnX = 60, kColumnW = 470;
constexpr Frame kCustomRoomsFrame{546, 464, 650, 360};
constexpr Frame kMyCharacterFrame{1212, 464, 328, 360};
constexpr Frame kPanel{546, 118, 994, 330};

const ImU32 kGold = IM_COL32(233, 196, 106, 255);
const ImU32 kCream = IM_COL32(244, 241, 232, 255);

bool Offered(int tile, const HubLive& live) { return tile != kConnectCfn || live.cfnOffered; }

std::vector<int> Column(const HubLive& live) {
    std::vector<int> column;
    for (const int tile : kColumnOrder) {
        if (Offered(tile, live)) column.push_back(tile);
    }
    return column;
}

Frame FrameOf(int tile, const std::vector<int>& column) {
    if (tile == kCustomRooms) return kCustomRoomsFrame;
    if (tile == kMyCharacter) return kMyCharacterFrame;
    const int rows = static_cast<int>(column.size());
    const int row = static_cast<int>(std::find(column.begin(), column.end(), tile) - column.begin());
    const float h = (kColumnBottom - kColumnTop - (rows - 1) * kColumnGap) / rows;
    return {kColumnX, kColumnTop + row * (h + kColumnGap), kColumnW, h};
}

std::vector<Entry> Entries(const HubLive& live) {
    return {
        {HubAction::PlayOffline, TR(Str::hub_tile_offline), Icon::Pad, TR(Str::hub_tile_offline_info), TR(Str::hub_tile_offline_text),
         live.offlineChara, live.offlineStage},
        {HubAction::CustomRooms, TR(Str::hub_tile_rooms), Icon::Rooms, live.roomsInfo, TR(Str::hub_tile_rooms_text),
         live.roomsChara, live.roomsStage},
        {HubAction::BattleLog, TR(Str::hub_tile_log), Icon::Log, live.logInfo, TR(Str::hub_tile_log_text),
         live.offlineChara, live.offlineStage},
        {HubAction::MyCharacter, TR(Str::hub_tile_my), Icon::None, live.mySubtitle, TR(Str::hub_tile_my_text),
         live.myChara, live.myStage},
        {HubAction::QuickTraining, TR(Str::hub_tile_training), Icon::Training, live.mySubtitle, TR(Str::hub_tile_training_text),
         live.myChara, live.myStage},
        {HubAction::Discord, TR(Str::hub_tile_discord), Icon::Chat, TR(Str::hub_tile_discord_info), TR(Str::hub_tile_discord_text),
         live.offlineChara, live.offlineStage},
        {HubAction::ConnectCfn, TR(Str::hub_tile_cfn), Icon::Globe, TR(Str::hub_tile_cfn_info), TR(Str::hub_tile_cfn_text),
         live.offlineChara, live.offlineStage},
        {HubAction::ExtraBattles, TR(Str::hub_tile_extra), Icon::Star, live.extraInfo, TR(Str::hub_tile_extra_text), "Z21", "S01"},
    };
}

void Cover(ImDrawList* d, const TextureView* t, float x, float y, float w, float h, ImU32 tint) {
    if (!t || !t->width || !t->height) return;
    const float ta = float(t->width) / float(t->height), fa = w / h;
    ImVec2 uv0(0, 0), uv1(1, 1);
    if (ta > fa) {
        const float keep = fa / ta;
        uv0.x = (1 - keep) / 2;
        uv1.x = 1 - uv0.x;
    } else {
        const float keep = ta / fa;
        uv0.y = (1 - keep) / 2;
        uv1.y = 1 - uv0.y;
    }
    Image(ImGui::GetBackgroundDrawList(), t, g_v.P(x, y), g_v.P(x + w, y + h), uv0, uv1, tint);
    (void)d;
}

void DrawIcon(ImDrawList* d, Icon icon, float cx, float cy, float size, ImU32 col) {
    const float k = size / 24.0f;
    auto at = [&](float x, float y) { return g_v.P(cx + (x - 12) * k, cy + (y - 12) * k); };
    const float stroke = g_v.L(1.4f * k);
    if (icon == Icon::Pad) {
        static const ImVec2 body[] = {{6.5f, 8}, {17.5f, 8}, {20.3f, 9.2f}, {21.4f, 11.1f}, {22.4f, 15.7f}, {21.8f, 17.5f}, {20, 18.4f}, {18.1f, 17.9f}, {15.8f, 16}, {8.2f, 16}, {5.9f, 17.9f}, {4, 18.4f}, {2.2f, 17.5f}, {1.6f, 15.7f}, {2.6f, 11.1f}, {3.7f, 9.2f}};
        for (const ImVec2& p : body) d->PathLineTo(at(p.x, p.y));
        d->PathStroke(col, ImDrawFlags_Closed, stroke);
        d->AddLine(at(7.5f, 10.5f), at(7.5f, 13.5f), col, stroke);
        d->AddLine(at(6, 12), at(9, 12), col, stroke);
        d->AddCircleFilled(at(15.5f, 11.2f), g_v.L(0.9f * k), col);
        d->AddCircleFilled(at(17.3f, 13), g_v.L(0.9f * k), col);
    } else if (icon == Icon::Training) {
        d->AddCircle(at(12, 12), g_v.L(9 * k), col, 0, stroke);
        d->AddCircle(at(12, 12), g_v.L(5 * k), col, 0, stroke);
        d->AddCircleFilled(at(12, 12), g_v.L(1.6f * k), col);
    } else if (icon == Icon::Chat) {
        d->AddRect(at(2.5f, 4), at(21.5f, 16), col, g_v.L(3 * k), 0, stroke);
        d->AddTriangleFilled(at(6, 15.5f), at(11, 15.5f), at(6, 20.5f), col);
        for (const float x : {8.0f, 12.0f, 16.0f}) d->AddCircleFilled(at(x, 10), g_v.L(1.1f * k), col);
    } else if (icon == Icon::Globe) {
        d->AddCircle(at(12, 12), g_v.L(9.5f * k), col, 0, stroke);
        d->AddEllipse(at(12, 12), ImVec2(g_v.L(4 * k), g_v.L(9.5f * k)), col, 0, 0, stroke);
        d->AddLine(at(2.5f, 12), at(21.5f, 12), col, stroke);
        d->AddLine(at(4, 7.5f), at(20, 7.5f), col, stroke);
        d->AddLine(at(4, 16.5f), at(20, 16.5f), col, stroke);
    } else if (icon == Icon::Star) {
        for (int i = 0; i < 10; i++) {
            const float a = -1.5707964f + i * 0.62831855f, r = i % 2 ? 4.2f : 10.0f;
            d->PathLineTo(at(12 + r * std::cos(a), 12.6f + r * std::sin(a)));
        }
        d->PathStroke(col, ImDrawFlags_Closed, stroke);
    } else if (icon == Icon::Log) {
        d->AddTriangleFilled(at(3, 4.5f), at(3, 9.5f), at(7, 7), col);
        d->AddLine(at(9.5f, 7), at(21, 7), col, stroke);
        d->AddLine(at(3, 12.5f), at(21, 12.5f), col, stroke);
        d->AddLine(at(3, 18), at(21, 18), col, stroke);
    } else {
        for (const ImVec2& o : {ImVec2(3, 3), ImVec2(13.5f, 3), ImVec2(3, 13.5f), ImVec2(13.5f, 13.5f)}) {
            d->AddRect(at(o.x, o.y), at(o.x + 7.5f, o.y + 7.5f), col, g_v.L(1 * k), 0, stroke);
        }
    }
}

void DrawPanel(ImDrawList* d, const HubFonts& f, const Entry& e) {
    const Frame p = kPanel;
    DropShadow(d, p.x, p.y, p.x + p.w, p.y + p.h, 6, 18, 0.32f, true);
    d->AddRectFilled(g_v.P(p.x, p.y), g_v.P(p.x + p.w, p.y + p.h), look::kGround);
    d->PushClipRect(g_v.P(p.x, p.y), g_v.P(p.x + p.w, p.y + p.h), true);
    if (!e.stage.empty()) Cover(d, TextureSized(StageTex(e.stage, "StageSelectBG"), g_v.L(p.w)), p.x, p.y, p.w, p.h, Rgba(230, 230, 230));
    d->AddRectFilled(g_v.P(p.x, p.y), g_v.P(p.x + p.w, p.y + p.h), Rgba(10, 12, 16, 97));
    if (!e.chara.empty()) {
        if (const TextureView* art = TextureSized(CharaTex(e.chara, "PartCharacter"), g_v.L(460))) {
            const float size = 460, x = p.x + p.w - 30 - size, y = p.y - 40;
            Image(d, art, g_v.P(x, y), g_v.P(x + size, y + size));
        }
    }
    StageText(d, f.display, 64, p.x + 40, p.y + 150, Rgba(255, 255, 255), e.title);
    StageText(d, f.bold ? f.bold : f.strong, 19, p.x + 40, p.y + 232, look::kGold, e.info);
    d->PopClipRect();
    const float edge = g_v.L(2);
    const ImVec2 a = g_v.P(p.x, p.y), b = g_v.P(p.x + p.w, p.y + p.h);
    d->AddRect(ImVec2(a.x - 1, a.y - 1), ImVec2(b.x + 1, b.y + 1), Rgba(0, 0, 0, 140), 0.0f, 0, 1.0f);
    d->AddRect(ImVec2(a.x + edge / 2, a.y + edge / 2), ImVec2(b.x - edge / 2, b.y - edge / 2), Rgba(236, 228, 206, 102), 0.0f, 0, edge);
    d->AddLine(ImVec2(a.x + edge, a.y + edge + 0.5f), ImVec2(b.x - edge, a.y + edge + 0.5f), Rgba(255, 255, 255, 77), std::max(1.0f, g_v.L(1)));
}

void DrawPickTile(ImDrawList* d, const HubFonts& f, const Entry& e, const Frame& r, bool on) {
    Pane(d, r.x, r.y, r.x + r.w, r.y + r.h);
    d->PushClipRect(g_v.P(r.x + 2, r.y + 2), g_v.P(r.x + r.w - 2, r.y + r.h - 2), true);
    if (!e.stage.empty()) Cover(d, TextureSized(StageTex(e.stage, "StageSelectBG"), g_v.L(r.w)), r.x, r.y, r.w, r.h, Rgba(205, 205, 205));
    d->AddRectFilled(g_v.P(r.x, r.y), g_v.P(r.x + r.w, r.y + r.h), Rgba(10, 12, 16, 70));
    if (!e.chara.empty()) {
        if (const TextureView* art = TextureSized(CharaTex(e.chara, "PartCharacter"), g_v.L(380))) {
            const float size = 380, x = r.x + (r.w - size) / 2, y = r.y + 44;
            Image(d, art, g_v.P(x, y), g_v.P(x + size, y + size));
        }
    }
    d->AddRectFilledMultiColor(g_v.P(r.x, r.y + r.h - 96), g_v.P(r.x + r.w, r.y + r.h), Rgba(0, 0, 0, 0), Rgba(0, 0, 0, 0), Rgba(0, 0, 0, 200),
                               Rgba(0, 0, 0, 200));
    d->PopClipRect();
    Strip(d, r.x + 2, r.y + 2, r.x + r.w - 2, r.y + 46, on);
    Text(d, f.display, g_v.L(22), g_v.P(r.x + 24, r.y + 11), on ? look::kInk : kCream, e.title);
    if (!e.info.empty()) {
        ImFont* bold = f.bold ? f.bold : f.strong;
        float size = 20;
        while (size > 14 && TextW(bold, size, e.info) > r.w - 48) size -= 1;
        Text(d, bold, g_v.L(size), g_v.P(r.x + 24, r.y + r.h - 44), kGold, e.info);
    }
    if (on) Ring(d, r.x, r.y, r.x + r.w, r.y + r.h);
}

void DrawTile(ImDrawList* d, const HubFonts& f, const Entry& e, const Frame& r, bool on, const std::string& state) {
    if (e.icon == Icon::None) return DrawPickTile(d, f, e, r, on);
    Pane(d, r.x, r.y, r.x + r.w, r.y + r.h);
    Strip(d, r.x + 2, r.y + 2, r.x + r.w - 2, r.y + 46, on);
    Text(d, f.display, g_v.L(22), g_v.P(r.x + 24, r.y + 11), on ? look::kInk : kCream, e.title);
    if (!state.empty()) Text(d, f.bold ? f.bold : f.strong, g_v.L(15), g_v.P(r.x + r.w - 24, r.y + 14), on ? look::kInkSoft : look::kSoft, state, 1);
    const float icon = std::min(r.h > 400 ? 96.0f : 80.0f, (r.h - 46) * 0.75f);
    DrawIcon(d, e.icon, r.x + r.w / 2, r.y + 46 + (r.h - 46) / 2, icon, on ? kGold : look::kSoft);
    if (on) Ring(d, r.x, r.y, r.x + r.w, r.y + r.h);
}

struct Loading {
    std::string kicker, title, text;
};

std::mutex g_loadingMutex;
Loading g_loading;

// A hub modal: a kicker, a title and wrapped text, then an optional bar and
// up to two buttons, `primary` and `close` (alone, either spans the row).
struct HubModal {
    std::string kicker, title, text;
    bool danger = false;
    // The bar under the text: none below 0, else the share done (0..1), or
    // kBarSweep: a light sweeping along it, for a load that reports no progress.
    float bar = -1;
    const char* primary = nullptr;
    const char* close = nullptr;
    // The B prompt's label; `close` when null.
    const char* closePrompt = nullptr;
    // The button lit when there are two.
    int choice = 0;
};

constexpr float kBarSweep = 2;

// Draws `h`; returns the button clicked (0 the first, 1 the second), or -1.
int DrawHubModal(ImDrawList* d, const HubFonts& f, const HubModal& h) {
    ImFont* bold = f.bold ? f.bold : f.strong;
    const float wrap = 544;
    const float textH = h.text.empty() ? 0 : f.body->CalcTextSizeA(TextPx(19), FLT_MAX, g_v.L(wrap), h.text.c_str()).y / g_v.s;
    const int buttons = (h.primary ? 1 : 0) + (h.close ? 1 : 0);
    ModalSpec m;
    m.w = 600;
    m.x0 = 500;
    m.h = 44 + 22 + 34 + 12 + textH + (h.bar >= 0 ? 30 : 0) + (buttons ? 24 + 48 : 0) + 26 + 48;
    m.y0 = (844 - m.h) / 2;
    m.kicker = h.kicker;
    m.danger = h.danger;
    if (h.close) m.prompts = {{"button_a", TR(Str::common_prompt_select)}, {"button_b", h.closePrompt ? h.closePrompt : h.close}};
    int prompt = -1;
    float y = Modal(d, bold, f.body, m, &prompt) + 22;
    Text(d, f.display, g_v.L(28), g_v.P(528, y), look::kCream, h.title);
    y += 46;
    d->AddText(f.body, TextPx(19), g_v.P(528, y), look::kCream, h.text.c_str(), nullptr, g_v.L(wrap));
    y += textH;
    if (h.bar >= 0) {
        y += 14;
        d->AddRectFilled(g_v.P(528, y), g_v.P(1072, y + 6), Rgba(255, 255, 255, 31));
        if (h.bar == kBarSweep) {
            const float t = static_cast<float>(std::fmod(ImGui::GetTime(), 1.4) / 1.4);
            const float x = 528 + (544 - 136) * t;
            d->AddRectFilled(g_v.P(x, y), g_v.P(x + 136, y + 6), kGold);
        } else {
            d->AddRectFilled(g_v.P(528, y), g_v.P(528 + 544 * std::clamp(h.bar, 0.0f, 1.0f), y + 6), kGold);
        }
        y += 16;
    }
    y += 24;
    int pressed = -1;
    if (buttons == 2) {
        if (Button(d, bold, 528, y, 806, y + 48, h.primary, h.choice == 0)) pressed = 0;
        if (Button(d, bold, 822, y, 1072, y + 48, h.close, h.choice == 1)) pressed = 1;
    } else if (buttons == 1 && Button(d, bold, 528, y, 1072, y + 48, h.primary ? h.primary : h.close, true)) {
        pressed = 0;
    }
    return pressed;
}

void DrawLoadingModal(ImDrawList* d, const HubFonts& f, const Loading& l) {
    HubModal h;
    h.kicker = l.kicker;
    h.title = l.title;
    h.text = l.text;
    h.bar = kBarSweep;
    DrawHubModal(d, f, h);
}

bool g_discordOpen = false;
int g_discordChoice = 0;

// Before the Discord tile opens the browser: says so, Open or Cancel.
HubAction DrawDiscordModal(ImDrawList* d, const HubFonts& f) {
    HubModal h;
    h.kicker = TR(Str::hub_discord_kicker);
    h.title = TR(Str::hub_discord_title);
    h.text = TR(Str::hub_discord_text);
    h.primary = TR(Str::hub_discord_open);
    h.close = TR(Str::common_prompt_cancel);
    h.choice = g_discordChoice;
    const int pressed = DrawHubModal(d, f, h);
    if (!g_inputOn) return HubAction::None;
    if (Left() || Right()) g_discordChoice = 1 - g_discordChoice;
    if (pressed >= 0) g_discordChoice = pressed;
    if (Back() || ((Confirm() || pressed >= 0) && g_discordChoice == 1)) {
        g_discordOpen = false;
        return HubAction::None;
    }
    if (Confirm() || pressed >= 0) {
        g_discordOpen = false;
        return HubAction::Discord;
    }
    return HubAction::None;
}

bool g_cfnOpen = false;
int g_cfnChoice = 0;

// Before Connect to CFN restarts the game: says so, warns about mod paks that
// change battle data, Restart or Cancel. It stays up through the restart; a
// restart that failed shows why.
HubAction DrawCfnModal(ImDrawList* d, const HubFonts& f, const HubLive& live) {
    HubModal h;
    h.kicker = TR(Str::hub_cfn_kicker);
    h.title = TR(Str::hub_cfn_title);
    h.text = TR(Str::hub_cfn_text);
    if (!live.cfnMods.empty()) h.text += std::string("\n\n") + TRF(Str::hub_cfn_mods, live.cfnMods.c_str());
    if (!live.cfnError.empty()) h.text += std::string("\n\n") + TRF(Str::hub_cfn_failed, live.cfnError.c_str());
    h.danger = !live.cfnError.empty();
    h.primary = TR(Str::hub_cfn_restart);
    h.close = TR(Str::common_prompt_cancel);
    h.choice = g_cfnChoice;
    const int pressed = DrawHubModal(d, f, h);
    if (!g_inputOn) return HubAction::None;
    if (Left() || Right()) g_cfnChoice = 1 - g_cfnChoice;
    if (pressed >= 0) g_cfnChoice = pressed;
    if (Back() || ((Confirm() || pressed >= 0) && g_cfnChoice == 1)) {
        g_cfnOpen = false;
        return HubAction::None;
    }
    if (Confirm() || pressed >= 0) return HubAction::ConnectCfn;
    return HubAction::None;
}

bool g_problemOpen = false;
int g_problemChoice = 0;
bool g_updateOpen = false;
int g_updateChoice = 0;

HubAction DrawRoomsProblem(ImDrawList* d, const HubFonts& f, const HubLive& live) {
    using P = HubLive::RoomsProblem;
    if (live.roomsProblem == P::None) {
        g_problemOpen = false;
        Log("hub: custom rooms can be used now: opening them");
        return HubAction::CustomRooms;
    }
    const std::string server = live.roomsServer.empty() ? std::string(TR(Str::hub_problem_the_server)) : live.roomsServer;
    std::string title, text;
    const char* primary = nullptr;
    HubAction primaryAction = HubAction::None;
    switch (live.roomsProblem) {
        case P::Connecting:
            title = TR(Str::hub_problem_connecting);
            text = TR(Str::hub_problem_connecting_text);
            break;
        case P::Unreachable:
            title = TR(Str::hub_problem_unreachable);
            text = TRF(Str::hub_problem_unreachable_text, server.c_str());
            primary = TR(Str::common_try_again);
            primaryAction = HubAction::RetryRooms;
            break;
        case P::CheckingUpdate:
            title = TR(Str::hub_problem_checking);
            text = TR(Str::hub_problem_checking_text);
            break;
        case P::UpdatePending:
            title = TR(Str::hub_problem_update);
            text = TRF(Str::hub_problem_update_text, live.update.latest.c_str());
            primary = TR(Str::hub_problem_update_now);
            primaryAction = HubAction::UpdateInstall;
            break;
        case P::UpdateNeeded:
            title = TR(Str::hub_problem_needed);
            text = live.roomsBuild.empty() ? std::string(TR(Str::hub_problem_needed_text)) : TRF(Str::hub_problem_needed_protocol, live.roomsBuild.c_str());
            primary = TR(Str::hub_problem_settings);
            primaryAction = HubAction::Settings;
            break;
        default:
            title = TR(Str::hub_problem_unavailable);
            text = TR(Str::hub_problem_unavailable_text);
            primary = TR(Str::common_try_again);
            primaryAction = HubAction::RetryRooms;
            break;
    }
    const int buttons = primary ? 2 : 1;
    if (g_problemChoice >= buttons) g_problemChoice = 0;
    HubModal h;
    h.kicker = TR(Str::hub_problem_kicker);
    h.title = title;
    h.text = text;
    h.danger = live.roomsProblem == P::Unreachable;
    h.primary = primary;
    h.close = TR(Str::common_close);
    h.closePrompt = TR(Str::common_prompt_close);
    h.choice = g_problemChoice;
    const int pressed = DrawHubModal(d, f, h);
    if (!g_inputOn) return HubAction::None;
    if (buttons == 2 && (Left() || Right())) g_problemChoice = 1 - g_problemChoice;
    if (pressed >= 0) g_problemChoice = pressed;
    if (Back()) {
        g_problemOpen = false;
        return HubAction::None;
    }
    if (Confirm() || pressed >= 0) {
        const bool primaryChosen = primary && g_problemChoice == 0;
        if (!primaryChosen || primaryAction != HubAction::RetryRooms) g_problemOpen = false;
        if (primaryChosen && primaryAction == HubAction::UpdateInstall) {
            g_updateOpen = true;
            g_updateChoice = 0;
        }
        return primaryChosen ? primaryAction : HubAction::None;
    }
    return HubAction::None;
}

HubAction DrawUpdateModal(ImDrawList* d, const HubFonts& f, const HubLive& live) {
    using S = UpdateView::State;
    const UpdateView& u = live.update;
    std::string title, text;
    const char* primary = nullptr;
    HubAction primaryAction = HubAction::None;
    const char* close = TR(Str::hub_update_later);
    float progress = -1;
    switch (u.state) {
        case S::Available: {
            title = TRF(Str::hub_update_out, u.latest.c_str());
            std::string notes = u.notes.substr(0, u.notes.find("\n\n"));
            if (notes.size() > 360) notes = notes.substr(0, notes.rfind(' ', 357)) + "...";
            text = notes.empty() ? std::string(TR(Str::hub_update_ready_to_download)) : notes;
            primary = TR(Str::hub_update_update_now);
            primaryAction = HubAction::UpdateInstall;
            break;
        }
        case S::Downloading:
            title = TRF(Str::hub_update_updating, u.latest.c_str());
            progress = u.total ? static_cast<float>(u.done) / static_cast<float>(u.total) : 0.0f;
            text = TRF(Str::hub_update_downloading, static_cast<int>(progress * 100));
            close = nullptr; // it stays up until the download ends
            break;
        case S::Ready:
            title = TRF(Str::hub_update_ready, u.latest.c_str());
            text = live.restartError.empty() ? std::string(TR(Str::hub_update_restart_to_finish))
                                             : TRF(Str::hub_update_restart_failed, live.restartError.c_str());
            primary = TR(Str::hub_update_restart_now);
            primaryAction = HubAction::UpdateRestart;
            break;
        case S::Failed:
            title = TR(Str::hub_update_failed);
            text = TRF(Str::hub_update_failed_text, u.message.empty() ? TR(Str::hub_update_went_wrong) : u.message.c_str());
            primary = TR(Str::common_try_again);
            primaryAction = HubAction::UpdateRetry;
            close = TR(Str::common_close);
            break;
        case S::Checking:
            title = TR(Str::hub_update_checking);
            text = TR(Str::hub_update_one_moment);
            close = TR(Str::common_close);
            break;
        default:
            title = TR(Str::hub_update_up_to_date);
            text = TR(Str::hub_update_latest);
            close = TR(Str::common_close);
            break;
    }
    const int buttons = (primary ? 1 : 0) + (close ? 1 : 0);
    if (g_updateChoice >= buttons) g_updateChoice = 0;
    HubModal h;
    h.kicker = TR(Str::hub_update_kicker);
    h.title = title;
    h.text = text;
    h.danger = u.state == S::Failed;
    h.bar = progress;
    h.primary = primary;
    h.close = close;
    h.choice = g_updateChoice;
    const int pressed = DrawHubModal(d, f, h);
    if (!g_inputOn || !buttons) return HubAction::None;
    if (buttons == 2 && (Left() || Right())) g_updateChoice = 1 - g_updateChoice;
    if (pressed >= 0) g_updateChoice = pressed;
    if (Back()) {
        g_updateOpen = false;
        Log("hub: update modal closed (%s)", close);
        return HubAction::None;
    }
    if (Confirm() || pressed >= 0) {
        const bool primaryChosen = primary && g_updateChoice == 0;
        if (!primaryChosen) {
            g_updateOpen = false;
            Log("hub: update modal closed (%s)", close);
            return HubAction::None;
        }
        g_updateChoice = 0;
        return primaryAction;
    }
    return HubAction::None;
}

const char* ActionName(HubAction action) {
    switch (action) {
        case HubAction::None: return "none";
        case HubAction::PlayOffline: return "play offline";
        case HubAction::CustomRooms: return "custom rooms";
        case HubAction::Settings: return "settings";
        case HubAction::RetryRooms: return "retry rooms";
        case HubAction::UpdateInstall: return "update install";
        case HubAction::UpdateRestart: return "update restart";
        case HubAction::UpdateRetry: return "update retry";
        case HubAction::BattleLog: return "battle log";
        case HubAction::MyCharacter: return "my character";
        case HubAction::QuickTraining: return "quick training";
        case HubAction::Discord: return "discord";
        case HubAction::ConnectCfn: return "connect to cfn";
        case HubAction::ExtraBattles: return "extra battles";
    }
    return "?";
}

void DrawTop(ImDrawList* d, const HubFonts& f, const HubLive& live) {
    StageText(d, f.display, 42, 800, 30, Rgba(255, 255, 255), "Polarity", 0.5f);
    float x = 1560;
    const float y = 22;
    StageText(d, f.body, 20, x, y, look::kSoft, live.version, 1);
    x -= TextW(f.body, 20, live.version) + 24;
    StageText(d, f.bold ? f.bold : f.strong, 20, x, y, kCream, Upper(live.player.empty() ? std::string(TR(Str::common_player)) : live.player), 1);
}

} // namespace

void HubShow(bool fromBlack) {
    if (!g_open.exchange(true)) {
        g_openedAt = -1;
        g_fromBlack = fromBlack;
        g_blackFade = 0;
        Log("hub: open%s", fromBlack ? " (at launch)" : "");
    }
}

void HubHide() {
    if (g_open.exchange(false)) Log("hub: closed");
}

bool HubOpen() { return g_open; }

void HubOpenUpdateModal() {
    if (!g_updateOpen) Log("hub: update modal open");
    g_updateOpen = true;
    g_updateChoice = 0;
    g_problemOpen = false;
}

bool HubUpdateModalOpen() { return g_updateOpen; }

void HubOpenCfnModal() {
    Log("hub: connect to cfn modal open");
    g_focus = g_column = kConnectCfn;
    g_cfnOpen = true;
    g_cfnChoice = 0;
}

void HubWarmTextures(const HubLive& live) {
    g_drawing = false;
    for (const char* icon : {"button_a", "button_start"}) Texture(PadTex(icon));
    for (const std::string& c : {live.roomsChara, live.offlineChara, live.myChara}) {
        if (!c.empty()) Texture(CharaTex(c, "PartCharacter"));
    }
    for (const std::string& s : {live.roomsStage, live.offlineStage, live.myStage}) {
        if (!s.empty()) Texture(StageTex(s, "StageSelectBG"));
    }
    g_drawing = true;
}

HubAction HubDraw(const HubFonts& f, const HubLive& live, bool takeInput) {
    if (!g_open || !f.display || !f.strong || !f.body) return HubAction::None;
    BeginScreen();
    const double now = ImGui::GetTime();
    if (g_openedAt < 0) g_openedAt = now;
    float alpha = static_cast<float>(std::clamp((now - g_openedAt) / 0.25, 0.0, 1.0));
    if (g_fromBlack) {
        const bool ready = BackdropReady() || now - g_openedAt > 1.5;
        if (ready && g_blackFade == 0) Log("hub: fading in from black after %.0f ms", (now - g_openedAt) * 1000);
        if (ready) g_blackFade += std::min(ImGui::GetIO().DeltaTime, 1.0f / 30);
        alpha = std::clamp(g_blackFade / 0.6f, 0.0f, 1.0f);
    }
    ImDrawList* d = ImGui::GetBackgroundDrawList();
    if (g_fromBlack) {
        if (alpha < 1) d->AddRectFilled(ImVec2(0, 0), ImGui::GetIO().DisplaySize, IM_COL32(0, 0, 0, 255));
        else g_fromBlack = false;
    }
    const int from = d->VtxBuffer.Size;
    Backdrop(d);
    d->PushClipRect(g_v.P(0, 0), g_v.P(1600, 900), true);
    g_inputOn = takeInput;
    if (takeInput) UiSoundUseSet(UiSoundSet::MainMenu);
    const std::vector<Entry> entries = Entries(live);
    const std::vector<int> column = Column(live);
    const int count = static_cast<int>(entries.size());
    if (!Offered(g_column, live)) g_column = kPlayOffline;
    if (!Offered(g_focus, live)) g_focus = g_column;
    g_focus = std::clamp(g_focus, 0, count - 1);

    HubAction action = HubAction::None;
    const int rows = static_cast<int>(column.size());
    const int row = static_cast<int>(std::find(column.begin(), column.end(), g_focus) - column.begin());
    const bool inColumn = row < rows;
    Loading loading;
    {
        std::lock_guard lock(g_loadingMutex);
        loading = g_loading;
    }
    const bool modal = g_problemOpen || g_updateOpen || g_discordOpen || g_cfnOpen || !loading.title.empty();
    const bool free = !modal;
    if (free && Left()) g_focus = g_focus == kMyCharacter ? kCustomRooms : g_column;
    if (free && Right()) g_focus = inColumn ? kCustomRooms : kMyCharacter;
    if (free && inColumn && Up()) g_focus = column[std::max(row - 1, 0)];
    if (free && inColumn && Down()) g_focus = column[std::min(row + 1, rows - 1)];
    if (std::find(column.begin(), column.end(), g_focus) != column.end()) g_column = g_focus;
    for (int i = 0; i < count && free; i++) {
        if (!Offered(i, live)) continue;
        const Frame r = FrameOf(i, column);
        if (takeInput && MouseIn(g_v.P(r.x, r.y), g_v.P(r.x + r.w, r.y + r.h))) {
            if (ImGui::GetIO().MouseDelta.x != 0 || ImGui::GetIO().MouseDelta.y != 0) g_focus = i;
            if (Clicked()) {
                g_focus = i;
                g_clickedTile = true;
            }
        }
    }
    DrawTop(d, f, live);
    DrawPanel(d, f, entries[g_focus]);
    for (int i = 0; i < count; i++) {
        if (Offered(i, live)) DrawTile(d, f, entries[i], FrameOf(i, column), i == g_focus, entries[i].action == HubAction::CustomRooms ? live.roomsState : "");
    }
    int prompt = -1;
    PromptLine(d, f.body, f.bold ? f.bold : f.strong, "", kGold, modal ? std::string() : entries[g_focus].text,
               modal ? PromptList{} : PromptList{{"button_a", TR(Str::common_prompt_select)}, {"button_start", TR(Str::hub_prompt_settings)}}, &prompt);
    if (!loading.title.empty()) DrawLoadingModal(d, f, loading);
    else if (g_updateOpen) action = DrawUpdateModal(d, f, live);
    else if (g_problemOpen) action = DrawRoomsProblem(d, f, live);
    else if (g_discordOpen) action = DrawDiscordModal(d, f);
    else if (g_cfnOpen) action = DrawCfnModal(d, f, live);
    else {
        if (Confirm() || std::exchange(g_clickedTile, false)) action = entries[g_focus].action;
        if (action == HubAction::Discord) {
            action = HubAction::None;
            g_discordOpen = true;
            g_discordChoice = 0;
        }
        if (action == HubAction::ConnectCfn) {
            action = HubAction::None;
            g_cfnOpen = true;
            g_cfnChoice = 0;
        }
        if (Pressed({ImGuiKey_GamepadStart}, false)) action = HubAction::Settings, UiSoundPlay(UiSound::Decide);
        if (action == HubAction::CustomRooms && live.roomsProblem != HubLive::RoomsProblem::None) {
            action = HubAction::None;
            g_problemOpen = true;
            g_problemChoice = 0;
            Log("hub: custom rooms cannot be used now (%d): the modal", static_cast<int>(live.roomsProblem));
        }
    }
    g_inputOn = false;
    d->PopClipRect();
    FadeFrom(d, from, alpha);
    if (action != HubAction::None) Log("hub: %s", ActionName(action));
    return action;
}

void HubSetLoading(const std::string& kicker, const std::string& title, const std::string& text) {
    std::lock_guard lock(g_loadingMutex);
    g_loading = {kicker, title, text};
}

bool HubDrawLoadingOver(const HubFonts& f) {
    Loading l;
    {
        std::lock_guard lock(g_loadingMutex);
        l = g_loading;
    }
    if (l.title.empty() || !f.strong || !f.body) return false;
    BeginScreen();
    DrawLoadingModal(ImGui::GetForegroundDrawList(), f, l);
    return true;
}

void HubShowRoomsProblem() {
    g_problemOpen = true;
    g_problemChoice = 0;
}

} // namespace sfv::mod
