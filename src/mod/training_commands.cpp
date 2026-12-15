// The training menu's Command List (training_commands.h).

#include "mod/training_commands.h"

#include "core/text.h"
#include "mod/command_list.h"
#include "mod/flow.h"
#include "mod/log.h"
#include "mod/ui_kit.h"
#include "mod/ui_sound.h"

#include <imgui.h>

#include <algorithm>
#include <mutex>
#include <sstream>
#include <vector>

namespace sfv::mod {

using namespace ui;

namespace {

struct Side {
    std::string code;
    int version = -2;
    bool done = false, ok = false;
    CommandList list;
};

std::mutex g_mutex;
Side g_sides[2];

struct Browse {
    int side = 0;
    int focus[2] = {};
    float scroll[2] = {};
} g;

// A line of the list: a page's title, or a move.
struct Line {
    const CommandListPage* page = nullptr;
    const CommandListMove* move = nullptr;
    float y = 0, h = 0;
};

constexpr float kTitleH = 38, kMoveH = 64, kIcon = 26, kAboutH = 118, kPadX = 28;

float IconWidth(const std::string& path, float h) {
    const TextureView* t = Texture(path);
    return t && t->height ? h * static_cast<float>(t->width) / static_cast<float>(t->height) : h;
}

// One line of pieces at `h` high, scaled down to fit `room`; returns its width.
float DrawCommand(ImDrawList* d, ImFont* f, float x, float y, float room, float h, const CommandListLine& line, ImU32 c, bool draw) {
    float w = 0;
    for (const CommandListPiece& p : line) w += p.icon ? IconWidth(p.text, h) : TextW(f, h * 0.8f, p.text) + 4;
    const float s = w > room && w > 0 ? room / w : 1;
    if (!draw) return w * s;
    for (const CommandListPiece& p : line) {
        if (p.icon) {
            const float iw = IconWidth(p.text, h * s);
            if (const TextureView* t = Texture(p.text)) Image(d, t, g_v.P(x, y + h * (1 - s) / 2), g_v.P(x + iw, y + h * (1 + s) / 2));
            x += iw;
        } else {
            Text(d, f, g_v.L(h * 0.8f * s), g_v.P(x + 2, y + h * 0.1f), c, p.text);
            x += (TextW(f, h * 0.8f, p.text) + 4) * s;
        }
    }
    return w * s;
}

// Words and icons from x, wrapping at `right`, at most `lines` lines.
void DrawWrapped(ImDrawList* d, ImFont* f, float size, float x0, float y, float right, int lines, const CommandListLine& line, ImU32 c) {
    const float lineH = size * 1.35f;
    float x = x0;
    int at = 1;
    const auto place = [&](float w) {
        if (x > x0 && x + w > right) {
            x = x0;
            y += lineH;
            at++;
        }
        return at <= lines;
    };
    for (const CommandListPiece& p : line) {
        if (p.icon) {
            const float w = IconWidth(p.text, size * 1.2f);
            if (!place(w)) return;
            if (const TextureView* t = Texture(p.text)) Image(d, t, g_v.P(x, y - size * 0.1f), g_v.P(x + w, y + size * 1.1f));
            x += w + 2;
            continue;
        }
        std::istringstream words(p.text);
        std::string word;
        while (words >> word) {
            const float w = TextW(f, size, word);
            if (!place(w)) return;
            Text(d, f, g_v.L(size), g_v.P(x, y), c, word);
            x += w + TextW(f, size, " ");
        }
    }
}

std::vector<Line> Layout(const CommandList& list) {
    std::vector<Line> lines;
    float y = 0;
    for (const CommandListPage& p : list.pages) {
        lines.push_back({&p, nullptr, y, kTitleH});
        y += kTitleH;
        for (const CommandListMove& m : p.moves) {
            lines.push_back({nullptr, &m, y, kMoveH});
            y += kMoveH;
        }
    }
    return lines;
}

int StepFocus(const std::vector<Line>& lines, int focus, int delta) {
    const int n = static_cast<int>(lines.size());
    for (int i = 1; i <= n; i++) {
        const int at = ((focus + delta * i) % n + n) % n;
        if (lines[static_cast<size_t>(at)].move) return at;
    }
    return focus;
}

} // namespace

void TrainingCommandsOpen(const std::array<std::string, 2>& codes, const std::array<int, 2>& versions) {
    std::lock_guard lock(g_mutex);
    for (int i = 0; i < 2; i++) {
        Side& s = g_sides[i];
        if (s.code == codes[static_cast<size_t>(i)] && s.version == versions[static_cast<size_t>(i)]) continue;
        s = Side{codes[static_cast<size_t>(i)], versions[static_cast<size_t>(i)]};
        g.focus[i] = 0;
        g.scroll[i] = 0;
        FlowRunOnGameThread([i, code = s.code, version = s.version] {
            CommandList list;
            const bool ok = CommandListRead(code, version, &list);
            Log("training menu: command list of %s (version %d): %s", code.c_str(), version, ok ? list.asset.c_str() : "none");
            std::lock_guard l(g_mutex);
            Side& side = g_sides[i];
            if (side.code != code || side.version != version) return;
            side.list = std::move(list);
            side.ok = ok;
            side.done = true;
        });
    }
    g.side = 0;
}

bool TrainingCommandsDraw(const HubFonts& f, ImDrawList* d, float x0, float y0, float x1, float y1) {
    ImFont* bold = f.bold ? f.bold : f.strong;
    std::lock_guard lock(g_mutex);
    const int turn = Pressed({ImGuiKey_GamepadR1}, false) ? 1 : Pressed({ImGuiKey_GamepadL1}, false) ? -1
                                                                                                     : 0;
    if (turn) {
        g.side = 1 - g.side;
        UiSoundPlay(UiSound::Step);
    }
    Side& side = g_sides[g.side];
    const std::vector<Line> lines = side.ok ? Layout(side.list) : std::vector<Line>{};
    int& focus = g.focus[g.side];
    if (!lines.empty() && !lines[static_cast<size_t>(std::clamp(focus, 0, static_cast<int>(lines.size()) - 1))].move) focus = StepFocus(lines, focus, 1);
    if (!lines.empty()) {
        if (Up()) focus = StepFocus(lines, focus, -1), UiSoundPlay(UiSound::Cursor);
        if (Down()) focus = StepFocus(lines, focus, 1), UiSoundPlay(UiSound::Cursor);
    }
    const bool back = Back() || Pressed({ImGuiKey_GamepadStart}, false);

    Pane(d, x0, y0, x1, y1, Glass::Solid);
    Strip(d, x0 + 2, y0 + 2, x1 - 2, y0 + 44, false);
    Text(d, bold, g_v.L(16), g_v.P(x0 + kPadX, y0 + 13), look::kGold, Upper(TR(Str::training_row_command_list)));
    float tx = x1 - 52;
    Glyph(d, "button_rb", g_v.P(tx, y0 + 8), g_v.P(tx + 30, y0 + 38));
    for (int i = 1; i >= 0; i--) {
        const std::string name = g_sides[i].ok && !g_sides[i].list.name.empty() ? g_sides[i].list.name : g_sides[i].code;
        const std::string t = TRF(i ? Str::training_cmd_side_2p : Str::training_cmd_side_1p, name.c_str());
        tx -= TextW(bold, 18, t) + 22;
        Text(d, bold, g_v.L(18), g_v.P(tx, y0 + 12), i == g.side ? look::kGold : look::kMuted, t);
    }
    Glyph(d, "button_lb", g_v.P(tx - 40, y0 + 8), g_v.P(tx - 10, y0 + 38));

    const float listY0 = y0 + 52, listY1 = y1 - kAboutH;
    if (!side.done || !side.ok) {
        Text(d, f.strong, g_v.L(20), g_v.P(x0 + kPadX, listY0 + 16), look::kMuted, TR(side.done ? Str::training_cmd_none : Str::training_cmd_loading));
        return back;
    }
    const Line& on = lines[static_cast<size_t>(focus)];
    float& scroll = g.scroll[g.side];
    const float view = listY1 - listY0, total = lines.back().y + lines.back().h;
    if (on.y < scroll) scroll = on.y - (focus > 0 && !lines[static_cast<size_t>(focus) - 1].move ? kTitleH : 0);
    if (on.y + on.h > scroll + view) scroll = on.y + on.h - view;
    scroll = std::clamp(scroll, 0.0f, std::max(0.0f, total - view));
    d->PushClipRect(g_v.P(x0 + 2, listY0), g_v.P(x1 - 2, listY1), true);
    for (size_t i = 0; i < lines.size(); i++) {
        const Line& l = lines[i];
        const float y = listY0 + l.y - scroll;
        if (y + l.h < listY0 || y > listY1) continue;
        if (l.page) {
            Text(d, bold, g_v.L(16), g_v.P(x0 + kPadX, y + 14), look::kGold, Upper(l.page->kind));
            continue;
        }
        const bool focused = static_cast<int>(i) == focus;
        if (focused) d->AddRectFilled(g_v.P(x0 + 2, y), g_v.P(x1 - 2, y + l.h), look::kGold);
        else d->AddLine(g_v.P(x0 + 2, y + l.h - 0.5f), g_v.P(x1 - 2, y + l.h - 0.5f), look::kHairline, std::max(1.0f, g_v.L(1)));
        const ImU32 c = focused ? look::kInk : look::kCream;
        const float marksW = DrawCommand(d, f.strong, 0, 0, 200, 22, l.move->marks, c, false);
        DrawCommand(d, f.strong, x1 - kPadX - marksW, y + 7, 200, 22, l.move->marks, c, true);
        Text(d, focused ? bold : f.strong, g_v.L(19), g_v.P(x0 + kPadX, y + 6), c, Ellipsize(bold, 19, l.move->name, x1 - x0 - 2 * kPadX - marksW - 16));
        DrawCommand(d, f.strong, x0 + kPadX + 12, y + 32, x1 - x0 - 2 * kPadX - 12, kIcon, l.move->command, c, true);
    }
    d->PopClipRect();
    if (total > view) ScrollBar(d, x1 - 8, listY0 + 4, listY1 - 4, scroll / kMoveH, view / kMoveH, total / kMoveH, false);
    d->AddLine(g_v.P(x0 + 2, listY1), g_v.P(x1 - 2, listY1), look::kHairline, std::max(1.0f, g_v.L(1)));
    DrawWrapped(d, f.body, 18, x0 + kPadX, listY1 + 14, x1 - kPadX, 4, on.move->about, look::kSoft);
    return back;
}

} // namespace sfv::mod
