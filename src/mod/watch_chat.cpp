// The room chat while watching a table set (docs/overlay.md).

#include "mod/watch_chat.h"

#include "core/text.h"
#include "core/keeper_protocol.h"
#include "mod/log.h"
#include "mod/room_screen.h"
#include "mod/ui_kit.h"

#include <imgui.h>
#include <windows.h>
#include <imgui_internal.h>

#include <algorithm>
#include <atomic>
#include <cfloat>
#include <mutex>

namespace sfv::mod {

using namespace ui;

namespace {

const ImU32 kGold = IM_COL32(233, 196, 106, 255);
const ImU32 kCream = IM_COL32(244, 241, 232, 255);
const ImU32 kSoft = IM_COL32(228, 224, 212, 255);

constexpr float kX0 = 540, kX1 = 1060, kBottom = 858, kTextSize = 17, kLines = 6, kPad = 10;

std::atomic<bool> g_shown{true};
std::atomic<bool> g_toggle{false}, g_type{false};
std::atomic<bool> g_typing{false};
std::string g_text;
std::mutex g_testMutex;
std::string g_testText;
bool g_testPending = false, g_testSend = false;

// A set's player has a box of their own: hidden until they show it, start
// typing or their opponent says something; it fades kPlayerHoldSeconds after
// the last new line (or the end of their typing).
constexpr double kPlayerHoldSeconds = 5, kPlayerFadeSeconds = 0.4;
bool g_wasPlayer = false, g_playerShown = false;
uint64_t g_seenLines = 0;
double g_playerLastAt = 0;

float PlayerAlpha(double now) {
    if (g_typing) return 1;
    if (!g_playerShown) return 0;
    const double quiet = now - g_playerLastAt;
    if (quiet < kPlayerHoldSeconds) return 1;
    if (quiet < kPlayerHoldSeconds + kPlayerFadeSeconds) return static_cast<float>(1 - (quiet - kPlayerHoldSeconds) / kPlayerFadeSeconds);
    g_playerShown = false;
    return 0;
}

// Lines added since the last frame, for a set's player: a line from their
// opponent shows the box, and any new line keeps a shown box up.
void PlayerNewLines(const RoomsView& v, uint32_t opponent, double now) {
    const size_t added = static_cast<size_t>(std::min<uint64_t>(v.chatAdded - g_seenLines, v.chat.size()));
    g_seenLines = v.chatAdded;
    if (!added) return;
    bool fromOpponent = false;
    for (size_t i = v.chat.size() - added; i < v.chat.size(); i++) {
        const ChatLine& line = v.chat[i];
        if (opponent && line.from == opponent && !RoomMemberMuted(line.from)) fromOpponent = true;
    }
    if (fromOpponent && !g_playerShown) Log("watch chat: shown (a line from the opponent)");
    if (fromOpponent) g_playerShown = true;
    if (g_playerShown) g_playerLastAt = now;
}

ImU32 Faded(ImU32 c, float alpha) {
    const ImU32 a = static_cast<ImU32>(((c >> IM_COL32_A_SHIFT) & 0xFF) * alpha);
    return (c & ~IM_COL32_A_MASK) | (a << IM_COL32_A_SHIFT);
}

} // namespace

void WatchChatToggle() { g_toggle = true; }

void WatchChatStartTyping() { g_type = true; }

bool WatchChatShown() { return g_shown; }

bool WatchChatTyping() { return g_typing; }

void WatchChatAway() {
    g_type = false;
    if (g_typing.exchange(false)) {
        g_text.clear();
        Log("watch chat: typing ended (the box went off screen)");
    }
}

void WatchChatTestText(const std::string& text, bool send) {
    std::lock_guard lock(g_testMutex);
    g_testText = text;
    g_testSend = send;
    g_testPending = true;
}

void WatchChatDraw(const HubFonts& f, const RoomsView& v, const WatchChatPlayer& player, bool takeInput, WatchChatInput* in) {
    *in = WatchChatInput{};
    if (!f.body || !f.strong) return;
    BeginScreen();
    const double now = ImGui::GetTime();
    if (player.inSet != g_wasPlayer) {
        g_wasPlayer = player.inSet;
        g_playerShown = false;
        g_seenLines = v.chatAdded;
    }
    if (player.inSet) PlayerNewLines(v, player.opponent, now);
    g_inputOn = takeInput;
    const bool toggle = g_toggle.exchange(false);
    if (toggle && takeInput) {
        bool shownNow;
        if (player.inSet) {
            g_playerShown = PlayerAlpha(now) <= 0;
            g_playerLastAt = now;
            shownNow = g_playerShown;
        } else {
            g_shown = !g_shown;
            shownNow = g_shown;
        }
        if (!shownNow) g_typing = false;
        Log("watch chat: %s", shownNow ? "shown" : "hidden");
    }
    const bool type = g_type.exchange(false);
    if (type && takeInput && !g_typing) {
        if (player.inSet) g_playerShown = true;
        else g_shown = true;
        g_typing = true;
        g_text.clear();
        Log("watch chat: typing");
    }
    if (!takeInput) g_typing = false;
    {
        std::lock_guard lock(g_testMutex);
        if (g_testPending && takeInput) {
            g_testPending = false;
            g_shown = true;
            g_playerShown = true;
            g_typing = true;
            g_text = g_testText;
            if (g_testSend) {
                in->send = g_text;
                g_text.clear();
            }
        }
    }
    if (g_typing) {
        ui::g_textEntry = true;
        for (ImWchar c : ImGui::GetIO().InputQueueCharacters) {
            if (c < 32 || c == 127) continue;
            char utf8[5] = {};
            ImTextCharToUtf8(utf8, c);
            if (keeper::Utf8Length(g_text) < keeper::kChatMaxChars) g_text += utf8;
        }
        if (Pressed({ImGuiKey_Backspace}) && !g_text.empty()) {
            size_t n = g_text.size() - 1;
            while (n > 0 && (static_cast<unsigned char>(g_text[n]) & 0xC0) == 0x80) n--;
            g_text.erase(n);
        }
        // Enter sends and keeps typing; Enter with nothing typed, Escape or B stops.
        if (Pressed({ImGuiKey_Enter, ImGuiKey_KeypadEnter}, false)) {
            if (!g_text.empty()) in->send = g_text;
            else g_typing = false;
            g_text.clear();
        } else if (Pressed({ImGuiKey_Escape, ImGuiKey_GamepadFaceRight}, false)) {
            g_text.clear();
            g_typing = false;
            Log("watch chat: typing cancelled");
        }
    }
    g_inputOn = false;
    if (g_typing) g_playerLastAt = now;
    const float alpha = player.inSet ? PlayerAlpha(now) : (g_shown ? 1.0f : 0.0f);
    if (alpha <= 0) return;

    ImDrawList* d = ImGui::GetBackgroundDrawList();
    ImFont* bold = f.bold ? f.bold : f.strong;
    const float wrap = kX1 - kX0 - 2 * kPad;
    const float lineH = kTextSize * 1.3f;

    struct Shown {
        std::string name, all;
        bool room;
        float h;
    };

    std::vector<Shown> shown;
    float used = 0;
    const float room = kLines * lineH;
    for (int i = static_cast<int>(v.chat.size()) - 1; i >= 0 && used < room; i--) {
        const ChatLine& line = v.chat[i];
        if (line.from && RoomMemberMuted(line.from)) continue;
        const std::string name = Upper(v.wordFilter ? line.name : line.realName);
        const std::string& text = v.wordFilter ? line.censored : line.text;
        std::string all = text;
        if (line.from) {
            const float nameW = TextW(bold, kTextSize, name) + 8;
            std::string pad;
            while (TextW(f.body, kTextSize, pad) < nameW) pad += ' ';
            all = pad + text;
        }
        const float h = f.body->CalcTextSizeA(TextPx(kTextSize), FLT_MAX, g_v.L(wrap), all.c_str()).y / g_v.s;
        if (used + h > room && !shown.empty()) break;
        used += h + 2;
        shown.push_back({name, all, line.from == 0, h});
    }
    // The bottom row: the line being typed, or how to start one.
    const float inputH = lineH + 8;
    const float top = kBottom - kPad - inputH - used - kPad;
    if (shown.empty() && !g_typing) return;
    d->AddRectFilled(g_v.P(kX0, top), g_v.P(kX1, kBottom), Faded(IM_COL32(8, 10, 14, 120), alpha), g_v.L(6));
    float y = kBottom - kPad - inputH;
    for (const Shown& s : shown) {
        y -= s.h + 2;
        if (s.room) {
            d->AddText(f.body, TextPx(kTextSize), g_v.P(kX0 + kPad, y), Faded(kSoft, alpha), s.all.c_str(), nullptr, g_v.L(wrap));
        } else {
            d->AddText(f.body, TextPx(kTextSize), g_v.P(kX0 + kPad, y), Faded(kCream, alpha), s.all.c_str(), nullptr, g_v.L(wrap));
            d->AddText(bold, TextPx(kTextSize), g_v.P(kX0 + kPad, y), Faded(kGold, alpha), s.name.c_str());
        }
    }
    if (g_typing) {
        const float fy = kBottom - kPad - lineH - 4;
        d->AddRectFilled(g_v.P(kX0 + kPad - 4, fy - 2), g_v.P(kX1 - kPad + 4, fy + lineH + 2), IM_COL32(0, 0, 0, 150), g_v.L(4));
        d->AddRect(g_v.P(kX0 + kPad - 4, fy - 2), g_v.P(kX1 - kPad + 4, fy + lineH + 2), kGold, g_v.L(4), 0, std::max(1.0f, g_v.L(1)));
        std::string shownText = g_text;
        while (!shownText.empty() && TextW(f.body, kTextSize, shownText) > wrap - 20) shownText.erase(0, 1);
        const bool caret = static_cast<int>(ImGui::GetTime() * 2) % 2 == 0;
        Text(d, f.body, g_v.L(kTextSize), g_v.P(kX0 + kPad + 2, fy + 1), kCream, shownText + (caret ? "|" : ""));
        if (g_text.empty()) Text(d, f.body, g_v.L(kTextSize), g_v.P(kX0 + kPad + 8, fy + 1), IM_COL32(198, 193, 180, 160), TR(Str::watch_chat_hint));
    } else {
        const float fy = kBottom - kPad - lineH - 4;
        Text(d, f.body, g_v.L(kTextSize), g_v.P(kX0 + kPad, fy + 1), Faded(IM_COL32(198, 193, 180, 160), alpha), TR(Str::watch_chat_prompt));
    }
}

} // namespace sfv::mod
