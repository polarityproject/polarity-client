// Polarity settings: the tabs, the rows, typing a value, the side panel
// (docs/overlay.md).

#include "mod/settings_screen.h"

#include "core/text.h"
#include "mod/log.h"
#include "mod/ui_kit.h"
#include "mod/ui_sound.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <atomic>

namespace sfv::mod {

using namespace ui;

namespace {

const ImU32 kGold = IM_COL32(233, 196, 106, 255);
const ImU32 kCream = IM_COL32(244, 241, 232, 255);
const ImU32 kSoft = IM_COL32(228, 224, 212, 255);

constexpr float kTabY0 = 96, kTabY1 = 140; // the tab bar, over the list
constexpr float kTop = 152, kBottom = 830, kRowH = 50, kRowPitch = 50, kHeaderH = 38;
constexpr int kTabs = static_cast<int>(SettingsTab::Count);
const Str kTabNames[kTabs] = {Str::settings_tab_general, Str::settings_tab_online, Str::settings_tab_training, Str::settings_tab_graphics,
                              Str::settings_tab_audio};
constexpr float kValueX = 766;
constexpr size_t kMaxText = 96;
// A row asked for may come a few frames late: the game's Graphics and Audio
// rows appear once the game thread has found the game's objects.
constexpr int kFocusWaitFrames = 30;

std::atomic<bool> g_open{false};

struct State {
    SettingsTab tab = SettingsTab::General; // kept until the game closes
    int focusOf[kTabs] = {};
    float scrollOf[kTabs] = {};
    int clickedTab = -1; // a tab clicked last frame
    int focus = 0;
    std::string focusId;
    int focusWait = 0; // frames the asked-for row may still take to appear
    float scroll = 0;
    bool typing = false;
    std::string text;
    bool testType = false;
    std::string testText;
} g;

void Wrapped(ImDrawList* d, ImFont* f, float size, float x, float y, float width, ImU32 col, const std::string& t, float* bottom) {
    d->AddText(f, TextPx(size), g_v.P(x, y), col, t.c_str(), nullptr, g_v.L(width));
    *bottom = y + f->CalcTextSizeA(TextPx(size), FLT_MAX, g_v.L(width), t.c_str()).y / g_v.s;
}

} // namespace

void SettingsScreenShow(const std::string& focusRow) {
    g.focusId = focusRow;
    g.focusWait = kFocusWaitFrames;
    g.typing = false;
    if (!g_open.exchange(true)) Log("settings: open");
}

void SettingsScreenShowTyping(const std::string& focusRow, const std::string& text) {
    SettingsScreenShow(focusRow);
    g.testText = text;
    g.testType = true;
}

void SettingsScreenHide() {
    if (g_open.exchange(false)) Log("settings: closed");
}

bool SettingsScreenOpen() { return g_open; }

void SettingsScreenDraw(const HubFonts& f, const std::string& version, const std::vector<SettingsRow>& all, bool takeInput,
                        SettingsInput* in) {
    *in = SettingsInput{};
    if (!g_open || !f.display || !f.strong || !f.body || all.empty()) return;
    BeginScreen();
    ImDrawList* d = ImGui::GetBackgroundDrawList();
    Backdrop(d);
    d->PushClipRect(g_v.P(0, 0), g_v.P(1600, 900), true);
    g_inputOn = takeInput;

    // The tabs that have rows, in order; the asked-for row's tab first.
    std::vector<SettingsTab> tabs;
    bool notice[kTabs] = {};
    for (const SettingsRow& r : all) {
        if (std::find(tabs.begin(), tabs.end(), r.tab) == tabs.end()) tabs.push_back(r.tab);
        notice[static_cast<int>(r.tab)] |= r.notice;
    }
    std::sort(tabs.begin(), tabs.end());
    auto showTab = [&](SettingsTab t) {
        if (t == g.tab) return;
        g.focusOf[static_cast<int>(g.tab)] = g.focus;
        g.scrollOf[static_cast<int>(g.tab)] = g.scroll;
        g.tab = t;
        g.focus = g.focusOf[static_cast<int>(t)];
        g.scroll = g.scrollOf[static_cast<int>(t)];
        Log("settings: tab %d", static_cast<int>(t));
    };
    std::string wantId;
    if (!g.focusId.empty()) {
        for (const SettingsRow& r : all) {
            if (r.id == g.focusId) showTab(r.tab), wantId = r.id;
        }
        if (!wantId.empty() || --g.focusWait <= 0) g.focusId.clear();
    }
    if (g.clickedTab >= 0) showTab(static_cast<SettingsTab>(g.clickedTab));
    g.clickedTab = -1;
    if (std::find(tabs.begin(), tabs.end(), g.tab) == tabs.end()) showTab(tabs.front());
    if (!g.typing && takeInput && tabs.size() > 1) {
        const int at = static_cast<int>(std::find(tabs.begin(), tabs.end(), g.tab) - tabs.begin());
        const int n = static_cast<int>(tabs.size());
        const int turn = Pressed({ImGuiKey_GamepadR1}, false) ? 1 : Pressed({ImGuiKey_GamepadL1}, false) ? -1
                                                                                                         : 0;
        if (turn) {
            UiSoundPlay(UiSound::Step);
            showTab(tabs[((at + turn) % n + n) % n]);
        }
    }
    std::vector<SettingsRow> rows;
    for (const SettingsRow& r : all) {
        if (r.tab == g.tab) rows.push_back(r);
    }
    const int count = static_cast<int>(rows.size());
    for (int i = 0; i < count; i++) {
        if (!wantId.empty() && rows[i].id == wantId) g.focus = i;
    }
    // Headers only where the tab holds more than one section.
    bool headers = false;
    for (const SettingsRow& r : rows) headers |= r.section != rows.front().section;
    const float headerH = headers ? kHeaderH : 0;
    g.focus = std::clamp(g.focus, 0, count - 1);
    if (g.testType) {
        g.testType = false;
        if (rows[g.focus].text) {
            g.typing = true;
            g.text = g.testText;
        }
    }
    auto step = [&](int from, int dir) {
        for (int i = from + dir; i >= 0 && i < count; i += dir) {
            if (rows[i].enabled) return i;
        }
        return from;
    };
    if (!rows[g.focus].enabled) g.focus = step(g.focus, 1) != g.focus ? step(g.focus, 1) : step(g.focus, -1);

    const SettingsRow& on = rows[g.focus];
    if (g.typing && takeInput) ui::g_textEntry = true;
    if (g.typing) {
        for (ImWchar c : ImGui::GetIO().InputQueueCharacters) {
            if (c < 32 || c == 127) continue;
            char utf8[5] = {};
            ImTextCharToUtf8(utf8, c);
            if (g.text.size() + std::char_traits<char>::length(utf8) <= kMaxText) g.text += utf8;
        }
        if (Pressed({ImGuiKey_Backspace}) && !g.text.empty()) {
            size_t n = g.text.size() - 1;
            while (n > 0 && (static_cast<unsigned char>(g.text[n]) & 0xC0) == 0x80) n--;
            g.text.erase(n);
        }
        if (Pressed({ImGuiKey_Enter, ImGuiKey_KeypadEnter}, false)) {
            UiSoundPlay(UiSound::Decide);
            in->row = on.id;
            in->typed = true;
            in->text = g.text;
            g.typing = false;
        } else if (Pressed({ImGuiKey_Escape, ImGuiKey_GamepadFaceRight}, false)) {
            UiSoundPlay(UiSound::Cancel);
            g.typing = false;
        }
    } else {
        if (Up()) g.focus = step(g.focus, -1);
        if (Down()) g.focus = step(g.focus, 1);
        const SettingsRow& r = rows[g.focus];
        if (r.arrows) {
            if (Left()) in->row = r.id, in->delta = -1;
            else if (Right()) in->row = r.id, in->delta = 1;
        }
        if (Confirm()) {
            if (r.text) {
                g.typing = true;
                g.text = r.editValue;
            } else if (r.arrows) {
                in->row = r.id;
                in->delta = 1;
            } else if (!r.action.empty()) {
                in->row = r.id;
                in->confirm = true;
            }
        } else if (Back()) {
            in->back = true;
        }
    }

    StageText(d, f.display, 40, 48, 22, Rgba(255, 255, 255), TR(Str::settings_title));
    StageText(d, f.body, 20, 48 + TextW(f.display, 40, TR(Str::settings_title)) + 28, 39, kCream, TRF(Str::settings_version, version.c_str()));
    {
        ImFont* tb = f.bold ? f.bold : f.strong;
        Pane(d, 48, kTabY0, 948, kTabY1);
        Control(d, 48, kTabY0, 948, kTabY1, false);
        const bool several = tabs.size() > 1;
        if (several) {
            Glyph(d, "button_lb", g_v.P(54, kTabY0 + 8), g_v.P(90, kTabY0 + 36));
            Glyph(d, "button_rb", g_v.P(906, kTabY0 + 8), g_v.P(942, kTabY0 + 36));
            if (takeInput && !g.typing && Clicked()) {
                if (MouseIn(g_v.P(50, kTabY0), g_v.P(94, kTabY1))) ClickPad(ImGuiKey_GamepadL1);
                if (MouseIn(g_v.P(902, kTabY0), g_v.P(946, kTabY1))) ClickPad(ImGuiKey_GamepadR1);
            }
        }
        const float x0 = 96, x1 = 900, w = (x1 - x0) / static_cast<float>(tabs.size());
        for (size_t k = 0; k < tabs.size(); k++) {
            const float a = x0 + w * static_cast<float>(k), b = a + w;
            const bool sel = tabs[k] == g.tab;
            const std::string name = TR(kTabNames[static_cast<int>(tabs[k])]);
            if (sel) d->AddRectFilled(g_v.P(a + 3, kTabY0 + 6), g_v.P(b - 3, kTabY1 - 6), Rgba(236, 228, 206, 56));
            Text(d, tb, g_v.L(18), g_v.P((a + b) / 2, kTabY0 + 11), sel ? kCream : look::kMuted, name, 0.5f);
            if (notice[static_cast<int>(tabs[k])]) {
                const float dx = (a + b) / 2 + TextW(tb, 18, name) / 2 + 10;
                d->AddCircleFilled(g_v.P(dx, kTabY0 + 15), g_v.L(4), kGold);
            }
            if (takeInput && !g.typing && !sel && Clicked() && MouseIn(g_v.P(a, kTabY0), g_v.P(b, kTabY1))) {
                UiSoundPlay(UiSound::Step);
                g.clickedTab = static_cast<int>(tabs[k]); // next frame: this one draws the rows it set up
            }
        }
    }
    std::vector<float> ys(count);
    float y = 0;
    std::string section;
    for (int i = 0; i < count; i++) {
        if (headers && rows[i].section != section) {
            section = rows[i].section;
            y += headerH;
        }
        ys[i] = y;
        y += kRowPitch;
    }
    const float total = y, view = kBottom - kTop;
    if (!g.typing) {
        if (const int w = WheelSteps(g_v.P(48, kTop), g_v.P(948, kBottom))) {
            g.scroll = std::clamp(g.scroll - w * kRowPitch, 0.0f, std::max(0.0f, total - view));
            auto inView = [&](int i) { return ys[i] - headerH >= g.scroll && ys[i] + kRowH <= g.scroll + view; };
            const bool above = ys[g.focus] - headerH<g.scroll, below = ys[g.focus] + kRowH> g.scroll + view;
            for (int k = 0; (above || below) && k < count; k++) {
                const int i = above ? k : count - 1 - k;
                if (rows[i].enabled && inView(i)) {
                    g.focus = i;
                    break;
                }
            }
        }
    }
    const float want = ys[g.focus];
    if (want - headerH < g.scroll) g.scroll = std::max(0.0f, want - headerH);
    if (want + kRowH > g.scroll + view) g.scroll = want + kRowH - view;
    g.scroll = std::clamp(g.scroll, 0.0f, std::max(0.0f, total - view));
    Pane(d, 48, kTop - 2, 948, kBottom + 2);
    d->PushClipRect(g_v.P(50, kTop), g_v.P(946, kBottom), true);
    section.clear();
    ImFont* bold = f.bold ? f.bold : f.strong;
    for (int i = 0; i < count; i++) {
        const SettingsRow& r = rows[i];
        const float ry = kTop + ys[i] - g.scroll;
        if (headers && r.section != section) {
            section = r.section;
            Strip(d, 50, ry - headerH, 946, ry, false);
            Text(d, bold, g_v.L(17), g_v.P(72, ry - headerH + 9), kGold, r.section);
        }
        if (ry > kBottom || ry + kRowH < kTop) continue;
        const bool focused = i == g.focus;
        const ImVec2 a = g_v.P(50, ry), b = g_v.P(946, ry + kRowH);
        if (focused) d->AddRectFilled(a, b, look::kGold);
        else d->AddLine(g_v.P(50, ry + kRowH - 0.5f), g_v.P(946, ry + kRowH - 0.5f), look::kHairline, std::max(1.0f, g_v.L(1)));
        ImFont* rowFont = focused ? bold : f.strong;
        auto valueAt = [&](float w) { return w > 260 ? 896.0f : kValueX + 0.0f; };
        auto valueAlign = [&](float w) { return w > 260 ? 1.0f : 0.5f; };
        if (focused && g.typing) {
            d->AddRectFilled(a, b, Rgba(0, 0, 0, 140));
            Text(d, f.strong, g_v.L(21), g_v.P(90, ry + 11), kCream, r.label);
            std::string shown = g.text;
            while (!shown.empty() && TextW(f.strong, 21, shown) > 680) {
                size_t n = 1;
                while (n < shown.size() && (static_cast<unsigned char>(shown[n]) & 0xC0) == 0x80) n++;
                shown.erase(0, n);
            }
            const float w = TextW(f.strong, 21, shown);
            const float x = valueAt(w), align = valueAlign(w);
            Text(d, f.strong, g_v.L(21), g_v.P(x, ry + 11), kCream, shown, align);
            if (static_cast<int>(ImGui::GetTime() * 2) & 1) {
                const float end = x + w * (1.0f - align);
                Text(d, f.strong, g_v.L(21), g_v.P(end + 1, ry + 11), kCream, "|");
            }
            d->AddRect(a, b, look::kRing, 0, 0, g_v.L(2));
        } else {
            const ImU32 labelCol = focused ? look::kInk : r.enabled ? kCream
                                                                    : Rgba(244, 241, 232, 90);
            Text(d, rowFont, g_v.L(21), g_v.P(90, ry + 11), labelCol, r.label);
            const ImU32 valueCol = focused ? look::kInk : !r.enabled ? Rgba(233, 196, 106, 90)
                                                      : r.highlight  ? kGold
                                                                     : kCream;
            const float w = TextW(rowFont, 21, r.value);
            Text(d, rowFont, g_v.L(21), g_v.P(valueAt(w), ry + 11), valueCol, r.value, valueAlign(w));
            if (r.arrows && focused) {
                d->AddTriangleFilled(g_v.P(kValueX - 144, ry + 19), g_v.P(kValueX - 144, ry + 31), g_v.P(kValueX - 154, ry + 25), look::kInk);
                d->AddTriangleFilled(g_v.P(kValueX + 144, ry + 19), g_v.P(kValueX + 154, ry + 25), g_v.P(kValueX + 144, ry + 31), look::kInk);
            }
        }
        if (takeInput && !g.typing && Clicked() && MouseIn(a, b) && r.enabled) {
            if (g.focus == i) {
                if (r.text) {
                    g.typing = true;
                    g.text = r.editValue;
                } else if (r.arrows) in->row = r.id, in->delta = MouseIn(g_v.P(48, ry), g_v.P(kValueX, ry + kRowH)) ? -1 : 1;
                else if (!r.action.empty()) in->row = r.id, in->confirm = true;
            }
            g.focus = i;
        }
    }
    d->PopClipRect();
    ScrollBar(d, 936, kTop + 4, kBottom - 4, g.scroll, view, total, false);

    const SettingsRow& r = rows[g.focus];
    if (!r.title.empty()) {
        float py = 140;
        const float x = 1026, width = 500;
        float bottom = py + 30 + 46;
        for (size_t k = 0; k < r.lines.size(); k++) {
            bottom += f.body->CalcTextSizeA(TextPx(20), FLT_MAX, g_v.L(width), r.lines[k].c_str()).y / g_v.s + 12;
        }
        Pane(d, 1000, 96, 1552, bottom + 12);
        Strip(d, 1002, 98, 1550, 140, false);
        Text(d, f.bold ? f.bold : f.strong, g_v.L(17), g_v.P(x, 109), kGold, r.kicker);
        std::string title = r.title;
        while (title.size() > 4 && TextW(f.display, 28, title) > width) title = "..." + title.substr(4);
        Text(d, f.display, g_v.L(28), g_v.P(x, py + 16), kCream, title);
        py += 66;
        for (size_t k = 0; k < r.lines.size(); k++) {
            float end = py;
            Wrapped(d, f.body, 20, x, py, width, k == 0 ? (r.goldFirst ? kGold : kCream) : kSoft, r.lines[k], &end);
            py = end + 12;
        }
    }

    PromptList prompts;
    if (!g.typing) {
        if (r.text) prompts.push_back({"button_a", TR(Str::common_prompt_type)});
        else if (!r.action.empty()) prompts.push_back({"button_a", r.action});
        prompts.push_back({"button_b", TR(Str::common_prompt_back)});
    }
    int clicked = -1;
    PromptLine(d, f.body, f.bold ? f.bold : f.strong, "", kGold,
               g.typing ? std::string(TR(Str::settings_typing_hint)) : r.hint, prompts, &clicked);
    (void)clicked;
    g_inputOn = false;
    d->PopClipRect();
}

} // namespace sfv::mod
