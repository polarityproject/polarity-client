// Extra Battles: the fight list, the focused fight's pane, and the result
// over a finished fight (polarity-notes plans/extra-battles, take B).

#include "mod/extra_battles_screen.h"

#include "core/text.h"
#include "mod/extra_battle.h"
#include "mod/flow.h"
#include "mod/log.h"
#include "mod/pak_textures.h"
#include "mod/ui_kit.h"
#include "mod/ui_sound.h"

#include <imgui.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <map>
#include <vector>

namespace sfv::mod {
namespace {

using namespace ui;
using look::kCream;
using look::kGold;
using look::kMuted;
using look::kSoft;

// The list on the left, the pane on the right (design units).
constexpr float kListX0 = 60, kListX1 = 940, kListTop = 110, kListBottom = 796;
constexpr float kHeaderH = 40, kHeaderGap = 8, kStripH = 80, kStripGap = 8, kSetGap = 16;
constexpr float kPaneX0 = 980, kPaneX1 = 1540;
constexpr float kCueH = 24;

constexpr const char* kClearIcon = "/Game/WinSysAsset/Challenge/img_ClearIcon";
constexpr const char* kSoldierEmblem = "/Game/Chara/AS1/HUD/FaceIconLeft";

// How a fight looks: its band color and where the strip crops the
// opponent's art (PartCharacter drawn `artW` wide, moved by `artY` and
// across by `artX` percent of the room left over, as the mock-up's CSS).
struct Look {
    const char* key;
    ImU32 band;
    float artW, artY, artX;
    Str name;
};

const Look kLooks[] = {
    {"shin_akuma", IM_COL32(0x8e, 0x1b, 0x1b, 255), 420, -88, 38, Str::eb_fight_shin_akuma},
    {"shin_bison", IM_COL32(0x4b, 0x2a, 0x7a, 255), 420, -48, 40, Str::eb_fight_shin_bison},
    {"shadow", IM_COL32(0x3c, 0x4a, 0x1f, 255), 420, -40, 42, Str::eb_fight_shadow},
    {"shadow_lady", IM_COL32(0x1d, 0x4f, 0x8f, 255), 420, -40, 46, Str::eb_fight_shadow_lady},
    {"ultra_heavyweight", IM_COL32(0x9a, 0x34, 0x12, 255), 420, -65, 81, Str::eb_fight_ultra_heavyweight},
    {"triggered_necalli", IM_COL32(0x0f, 0x5c, 0x56, 255), 420, -125, 44, Str::eb_fight_triggered_necalli},
    {"the_master", IM_COL32(0x5c, 0x5f, 0x66, 255), 420, -40, 44, Str::eb_fight_the_master},
    {"grunt_gold", IM_COL32(0x8a, 0x6a, 0x12, 255), 0, 0, 0, Str::eb_fight_grunt_gold},
    {"soldier_gold", IM_COL32(0x8a, 0x6a, 0x12, 255), 0, 0, 0, Str::eb_fight_soldier_gold},
    {"elite_gold", IM_COL32(0x8a, 0x6a, 0x12, 255), 0, 0, 0, Str::eb_fight_elite_gold},
    {"grunt_silver", IM_COL32(0x59, 0x61, 0x6b, 255), 0, 0, 0, Str::eb_fight_grunt_silver},
    {"soldier_silver", IM_COL32(0x59, 0x61, 0x6b, 255), 0, 0, 0, Str::eb_fight_soldier_silver},
    {"officer_silver", IM_COL32(0x59, 0x61, 0x6b, 255), 0, 0, 0, Str::eb_fight_officer_silver},
};

const Look& LookOf(const eb::Fight& f) {
    for (const Look& l : kLooks) {
        if (std::string_view(l.key) == f.key) return l;
    }
    return kLooks[0];
}

bool Soldier(const eb::Fight& f) { return f.set == eb::Set::Shadaloo; }

bool Silver(const eb::Fight& f) { return f.flavorLines > 2; }

// The Shadaloo emblem (blue in the paks) in grey, tinted gold or silver.
ImU32 EmblemTint(const eb::Fight& f) { return Silver(f) ? Rgba(214, 220, 230) : Rgba(255, 204, 96); }

const TextureView* Emblem(float pixels) {
    TexLook grey;
    grey.saturate = 0;
    bool failed = false;
    return PakTexturesGet(kSoldierEmblem, static_cast<uint32_t>(std::max(64.0f, pixels)), g_drawing, &failed, grey);
}

std::string DifficultyText(eb::Difficulty d) {
    switch (d) {
        case eb::Difficulty::Normal: return TR(Str::eb_difficulty_normal);
        case eb::Difficulty::Hard: return TR(Str::eb_difficulty_hard);
        case eb::Difficulty::VeryHard: return TR(Str::eb_difficulty_very_hard);
        case eb::Difficulty::ExtremelyHard: break;
    }
    return TR(Str::eb_difficulty_extremely_hard);
}

ImU32 Dim(ImU32 c, float k) {
    const int r = static_cast<int>(((c >> IM_COL32_R_SHIFT) & 0xFF) * k), g = static_cast<int>(((c >> IM_COL32_G_SHIFT) & 0xFF) * k),
              b = static_cast<int>(((c >> IM_COL32_B_SHIFT) & 0xFF) * k);
    return Rgba(std::min(r, 255), std::min(g, 255), std::min(b, 255));
}

// A word too wide for a line (text without spaces: Japanese, Chinese) in
// pieces that fit, broken between characters.
void BreakWord(ImFont* f, float size, const std::string& word, float width, std::vector<std::string>* lines, std::string* line) {
    size_t i = 0;
    while (i < word.size()) {
        size_t n = 1;
        while (i + n < word.size() && (static_cast<unsigned char>(word[i + n]) & 0xC0) == 0x80) n++;
        const std::string ch = word.substr(i, n);
        if (!line->empty() && TextW(f, size, *line + ch) > width) {
            lines->push_back(*line);
            line->clear();
        }
        *line += ch;
        i += n;
    }
}

// `text` in lines of at most `width` (design units), breaking at spaces
// (between characters in a word too wide) and at the text's own breaks.
std::vector<std::string> Wrap(ImFont* f, float size, const std::string& text, float width) {
    std::vector<std::string> lines;
    size_t at = 0;
    while (at <= text.size()) {
        size_t end = text.find('\n', at);
        if (end == std::string::npos) end = text.size();
        const std::string para = text.substr(at, end - at);
        std::string line;
        size_t w = 0;
        while (w < para.size()) {
            size_t next = para.find(' ', w);
            if (next == std::string::npos) next = para.size();
            const std::string word = para.substr(w, next - w);
            const std::string tried = line.empty() ? word : line + " " + word;
            if (TextW(f, size, tried) <= width) {
                line = tried;
            } else if (TextW(f, size, word) <= width) {
                lines.push_back(line);
                line = word;
            } else {
                if (!line.empty()) line += ' ';
                BreakWord(f, size, word, width, &lines, &line);
            }
            w = next + 1;
        }
        if (!line.empty()) lines.push_back(line);
        at = end + 1;
    }
    return lines;
}

// The soldier's own description, cut to its flavor lines; strings.tsv's
// when the game's text is not there, not in English or of another shape.
std::string Description(const eb::Fight& f) {
    static std::map<std::string, std::string> cache;
    if (const auto it = cache.find(f.key); it != cache.end()) return it->second;
    const std::string raw = FlowExtraBattleSpecText(f.specRow);
    std::string text = eb::FlavorLines(raw, f.flavorLines);
    if (!raw.empty()) {
        if (text.empty()) Log("extra battles: spec row %d is not in English or has another shape: the description from strings.tsv", f.specRow);
        cache[f.key] = text.empty() ? std::string(TR(Silver(f) ? Str::eb_soldier_silver : Str::eb_soldier_gold)) : text;
        return cache[f.key];
    }
    return TR(Silver(f) ? Str::eb_soldier_silver : Str::eb_soldier_gold);
}

struct Row {
    bool header = false;
    eb::Set set = eb::Set::Boss;
    const eb::Fight* fight = nullptr;
    float y = 0, h = 0;
};

bool g_open = false;
int g_focus = 0;
float g_scroll = 0;
std::map<std::string, uint32_t> g_records; // this frame's (ExtraBattleRecords)

const std::vector<const eb::Fight*>& Order() {
    static const std::vector<const eb::Fight*> order = [] {
        std::vector<const eb::Fight*> v = eb::FightsOf(eb::Set::Boss);
        for (const eb::Fight* f : eb::FightsOf(eb::Set::Shadaloo)) v.push_back(f);
        return v;
    }();
    return order;
}

std::vector<Row> Rows(float* total) {
    std::vector<Row> rows;
    float y = 0;
    for (const eb::Set set : {eb::Set::Boss, eb::Set::Shadaloo}) {
        if (!rows.empty()) y += kSetGap - kStripGap;
        rows.push_back({true, set, nullptr, y, kHeaderH});
        y += kHeaderH + kHeaderGap;
        for (const eb::Fight* f : eb::FightsOf(set)) {
            rows.push_back({false, set, f, y, kStripH});
            y += kStripH + kStripGap;
        }
    }
    *total = y - kStripGap;
    return rows;
}

int Cleared(eb::Set set, int* of) {
    int n = 0, all = 0;
    for (const eb::Fight* f : eb::FightsOf(set)) {
        all++;
        n += g_records.count(f->key) ? 1 : 0;
    }
    if (of) *of = all;
    return n;
}

void DrawStripArt(ImDrawList* d, const eb::Fight& f, float x0, float y0, float y1) {
    const Look& l = LookOf(f);
    if (Soldier(f)) {
        if (const TextureView* t = Emblem(g_v.L(62))) {
            const float s = 62, x = x0 + 30, y = (y0 + y1 - s) / 2;
            Image(d, t, g_v.P(x, y), g_v.P(x + s, y + s), ImVec2(0, 0), ImVec2(1, 1), FadeIn(t, EmblemTint(f)));
        }
        return;
    }
    const TextureView* t = TextureSized(CharaTex(f.chara, "PartCharacter"), g_v.L(l.artW));
    if (!t) return;
    constexpr float kRoom = 230;
    const float x = x0 + (kRoom - l.artW) * l.artX / 100, y = y0 + l.artY;
    static const FadeStop stops[] = {{0, 1}, {0.62f, 1}, {1, 0}};
    d->PushClipRect(g_v.P(x0, y0), g_v.P(x0 + kRoom, y1), true);
    ImageFadeX(d, t, g_v.P(x, y), g_v.P(x + l.artW, y + l.artW), ImVec2(0, 0), ImVec2(1, 1), stops, 3, false, FadeIn(t), g_v.P(x0, 0).x,
               g_v.P(x0 + kRoom, 0).x);
    d->PopClipRect();
}

void DrawRecord(ImDrawList* d, ImFont* bold, const eb::Fight& f, float x1, float yMid) {
    const auto it = g_records.find(f.key);
    const bool cleared = it != g_records.end();
    const std::string text = cleared ? eb::FormatClearTime(it->second) : std::string(TR(Str::eb_not_cleared));
    const float icon = cleared ? 28.0f : 0.0f;
    const float w = std::max(140.0f, TextW(bold, 16, text) + 24 + icon);
    const float rx0 = x1 - 12 - w, ry0 = yMid - 17, rx1 = x1 - 12, ry1 = yMid + 17;
    if (cleared) {
        d->AddRectFilled(g_v.P(rx0, ry0), g_v.P(rx1, ry1), Rgba(236, 228, 206, 235));
    } else {
        d->AddRectFilled(g_v.P(rx0, ry0), g_v.P(rx1, ry1), Rgba(10, 11, 14, 140));
        d->AddRect(g_v.P(rx0, ry0), g_v.P(rx1, ry1), Rgba(236, 228, 206, 77), 0, 0, std::max(1.0f, g_v.L(1)));
    }
    const float tw = TextW(bold, 16, text) + icon, tx = (rx0 + rx1 - tw) / 2;
    if (cleared) {
        if (const TextureView* t = Texture(kClearIcon)) Image(d, t, g_v.P(tx, yMid - 9.5f), g_v.P(tx + 20, yMid + 9.5f));
    }
    Text(d, bold, g_v.L(16), g_v.P(tx + icon, yMid - 10), cleared ? look::kInk : kSoft, text);
}

void DrawStrip(ImDrawList* d, const HubFonts& f, const eb::Fight& fight, float y0, bool on) {
    ImFont* bold = f.bold ? f.bold : f.strong;
    const float x0 = kListX0 + 6, x1 = kListX1 - 6, y1 = y0 + kStripH;
    const Look& l = LookOf(fight);
    d->AddRectFilled(g_v.P(x0, y0), g_v.P(x1, y1), on ? Dim(l.band, 1.2f) : l.band);
    DrawStripArt(d, fight, x0, y0, y1);
    const float nameX = Soldier(fight) ? x0 + 128 : x0 + 216, room = x1 - 168 - nameX;
    const std::string name = Upper(ExtraBattleName(fight));
    float size = 26;
    while (size > 16 && TextW(f.display, size, name) > room) size -= 1;
    const float yMid = (y0 + y1) / 2;
    if (Soldier(fight)) {
        Text(d, bold, g_v.L(13), g_v.P(nameX, yMid - 22), Rgba(255, 255, 255, 224), Upper(DifficultyText(fight.difficulty)));
        Text(d, f.display, g_v.L(size), g_v.P(nameX, yMid - 4), IM_COL32_WHITE, Ellipsize(f.display, size, name, room), 0, true);
    } else {
        Text(d, f.display, g_v.L(size), g_v.P(nameX, yMid - size * 0.62f), IM_COL32_WHITE, Ellipsize(f.display, size, name, room), 0, true);
    }
    DrawRecord(d, bold, fight, x1, yMid);
    if (!on) d->AddRectFilled(g_v.P(x0, y0), g_v.P(x1, y1), Rgba(0, 0, 0, 97));
    const float edge = g_v.L(2);
    d->AddRect(ImVec2(g_v.P(x0, y0).x + edge / 2, g_v.P(x0, y0).y + edge / 2), ImVec2(g_v.P(x1, y1).x - edge / 2, g_v.P(x1, y1).y - edge / 2),
               on ? kGold : Rgba(236, 228, 206, 71), 0, 0, edge);
}

void DrawHeader(ImDrawList* d, const HubFonts& f, eb::Set set, float y0) {
    ImFont* bold = f.bold ? f.bold : f.strong;
    const std::string title = TR(set == eb::Set::Boss ? Str::eb_set_boss : Str::eb_set_shadaloo);
    int of = 0;
    const int n = Cleared(set, &of);
    const std::string count = TRF(Str::eb_cleared, n, of);
    const float yMid = y0 + kHeaderH / 2;
    StageText(d, f.display, 20, kListX0, yMid - 13, kCream, title);
    const float lx0 = kListX0 + TextW(f.display, 20, title) + 14, lx1 = kListX1 - TextW(bold, 16, count) - 14;
    if (lx1 > lx0) d->AddLine(g_v.P(lx0, yMid), g_v.P(lx1, yMid), Rgba(236, 228, 206, 102), std::max(1.0f, g_v.L(1)));
    StageText(d, bold, 16, kListX1, yMid - 10, kMuted, count, 1);
}

void DrawCue(ImDrawList* d, float y0, bool down) {
    const float y1 = y0 + kCueH, cx = (kListX0 + kListX1) / 2, cy = (y0 + y1) / 2;
    d->AddRectFilled(g_v.P(kListX0, y0), g_v.P(kListX1, y1), Rgba(12, 14, 18));
    d->AddLine(g_v.P(kListX0, down ? y0 : y1), g_v.P(kListX1, down ? y0 : y1), look::kHairline, std::max(1.0f, g_v.L(1)));
    if (down) d->AddTriangleFilled(g_v.P(cx - 10, cy - 5), g_v.P(cx + 10, cy - 5), g_v.P(cx, cy + 5), kGold);
    else d->AddTriangleFilled(g_v.P(cx - 10, cy + 5), g_v.P(cx + 10, cy + 5), g_v.P(cx, cy - 5), kGold);
}

void DrawPane(ImDrawList* d, const HubFonts& f, const ExtraBattlesLive& live, const eb::Fight& fight) {
    ImFont* bold = f.bold ? f.bold : f.strong;
    const float x0 = kPaneX0, x1 = kPaneX1, y0 = kListTop, y1 = kListBottom;
    const Look& l = LookOf(fight);
    DropShadow(d, x0, y0, x1, y1, 6, 18, 0.32f, true);
    d->AddRectFilled(g_v.P(x0, y0), g_v.P(x1, y1), Rgba(13, 15, 19, 240));
    d->PushClipRect(g_v.P(x0, y0), g_v.P(x1, y1), true);

    // The band: kicker and the fight's name, on two lines when it needs them.
    const std::vector<std::string> title = Wrap(f.display, 34, Upper(ExtraBattleName(fight)), x1 - x0 - 48);
    const float bandH = 52 + static_cast<float>(std::min<size_t>(title.size(), 2)) * 40;
    const float split = x0 + (x1 - x0) * 0.7f;
    d->AddRectFilled(g_v.P(x0, y0), g_v.P(split, y0 + bandH), l.band);
    const ImU32 clear = l.band & ~IM_COL32_A_MASK;
    d->AddRectFilledMultiColor(g_v.P(split, y0), g_v.P(x1, y0 + bandH), l.band, clear, clear, l.band);
    Text(d, bold, g_v.L(14), g_v.P(x0 + 24, y0 + 16), Rgba(255, 255, 255, 230), TR(Soldier(fight) ? Str::eb_kicker_shadaloo : Str::eb_kicker_boss));
    for (size_t i = 0; i < title.size() && i < 2; i++) {
        Text(d, f.display, g_v.L(34), g_v.P(x0 + 24, y0 + 40 + static_cast<float>(i) * 40), IM_COL32_WHITE, title[i], 0, true);
    }

    // The bottom: the soldier's rows, then the fighter pick.
    constexpr float kPickH = 56;
    const float pickY0 = y1 - 22 - kPickH;
    float infoY0 = pickY0 - 16;
    std::vector<std::string> desc;
    float descSize = 17;
    if (Soldier(fight)) {
        const std::string text = Description(fight);
        desc = Wrap(f.body, descSize, text, x1 - x0 - 48);
        if (desc.size() > 6) desc = Wrap(f.body, descSize = 15, text, x1 - x0 - 48);
        infoY0 -= 44 + static_cast<float>(desc.size()) * descSize * 1.35f;
    }
    const float mediaY0 = y0 + bandH, mediaY1 = Soldier(fight) ? infoY0 : pickY0 - 16;
    if (const TextureView* s = TextureSized(StageTex(fight.stage, "StageSelectBG"), g_v.L(x1 - x0))) {
        const float w = x1 - x0, h = mediaY1 - mediaY0, ta = float(s->width) / float(s->height), fa = w / h;
        ImVec2 uv0(0, 0), uv1(1, 1);
        if (ta > fa) uv0.x = (1 - fa / ta) / 2, uv1.x = 1 - uv0.x;
        else uv0.y = (1 - ta / fa) / 2, uv1.y = 1 - uv0.y;
        Image(d, s, g_v.P(x0, mediaY0), g_v.P(x1, mediaY1), uv0, uv1, FadeIn(s, Rgba(220, 220, 220)));
    }
    d->PushClipRect(g_v.P(x0, mediaY0), g_v.P(x1, mediaY1), true);
    if (Soldier(fight)) {
        if (const TextureView* t = Emblem(g_v.L(190))) {
            const float s = 190, cx = (x0 + x1) / 2, cy = mediaY0 + (mediaY1 - mediaY0) * 0.45f;
            Image(d, t, g_v.P(cx - s / 2, cy - s / 2), g_v.P(cx + s / 2, cy + s / 2), ImVec2(0, 0), ImVec2(1, 1), FadeIn(t, EmblemTint(fight)));
        }
    } else if (const TextureView* t = TextureSized(CharaTex(fight.chara, "PartCharacter"), g_v.L(600))) {
        constexpr float kSize = 600;
        const float ax = x1 + 30 - kSize, ay = std::max(mediaY0 - 20, mediaY1 - kSize + 40);
        Image(d, t, g_v.P(ax, ay), g_v.P(ax + kSize, ay + kSize), ImVec2(0, 0), ImVec2(1, 1), FadeIn(t));
    }
    d->PopClipRect();
    const ImU32 ground = Rgba(13, 15, 19, 240), none = Rgba(13, 15, 19, 0);
    d->AddRectFilledMultiColor(g_v.P(x0, mediaY1 - 80), g_v.P(x1, mediaY1), none, none, ground, ground);

    if (Soldier(fight)) {
        float y = infoY0 + 12;
        Text(d, bold, g_v.L(17), g_v.P(x0 + 24, y), kMuted, TR(Str::eb_difficulty));
        Text(d, bold, g_v.L(17), g_v.P(x0 + 128, y), kCream, DifficultyText(fight.difficulty));
        y += 30;
        d->AddLine(g_v.P(x0 + 24, y), g_v.P(x1 - 24, y), look::kHairline, std::max(1.0f, g_v.L(1)));
        y += 10;
        for (const std::string& line : desc) {
            Text(d, f.body, g_v.L(descSize), g_v.P(x0 + 24, y), kCream, line);
            y += descSize * 1.35f;
        }
    }

    // The fighter: My Character's pick.
    const float px0 = x0 + 24, px1 = px0 + 300;
    d->AddRectFilled(g_v.P(px0, pickY0), g_v.P(px1, pickY0 + kPickH), Rgba(6, 8, 11, 200));
    d->AddRect(g_v.P(px0, pickY0), g_v.P(px1, pickY0 + kPickH), look::kEdgeControl, 0, 0, std::max(1.0f, g_v.L(1)));
    if (const TextureView* t = live.chara.empty() ? nullptr : TextureSized(CharaTex(live.chara, "CharaSelectIconLeft"), g_v.L(42))) {
        Image(d, t, g_v.P(px0 + 7, pickY0 + 7), g_v.P(px0 + 49, pickY0 + 49), ImVec2(0, 0), ImVec2(1, 1), FadeIn(t));
    }
    Text(d, bold, g_v.L(13), g_v.P(px0 + 62, pickY0 + 9), kMuted, TR(Str::eb_your_fighter));
    Text(d, bold, g_v.L(20), g_v.P(px0 + 62, pickY0 + 25), kCream, Ellipsize(bold, 20, live.charaName, px1 - px0 - 74));
    d->PopClipRect();
    const float edge = g_v.L(2);
    const ImVec2 a = g_v.P(x0, y0), b = g_v.P(x1, y1);
    d->AddRect(ImVec2(a.x + edge / 2, a.y + edge / 2), ImVec2(b.x - edge / 2, b.y - edge / 2), Rgba(236, 228, 206, 71), 0, 0, edge);
}

} // namespace

std::string ExtraBattleName(const eb::Fight& f) { return TR(LookOf(f).name); }

void ExtraBattlesShow() {
    if (!g_open) Log("extra battles: open");
    g_open = true;
}

void ExtraBattlesHide() { g_open = false; }

bool ExtraBattlesOpen() { return g_open; }

std::string ExtraBattlesInfo() {
    g_records = ExtraBattleRecords();
    int boss = 0, shadaloo = 0;
    const int n = Cleared(eb::Set::Boss, &boss) + Cleared(eb::Set::Shadaloo, &shadaloo);
    return TRF(Str::hub_tile_extra_info, n, boss + shadaloo);
}

void ExtraBattlesDraw(const HubFonts& f, const ExtraBattlesLive& live, bool takeInput, ExtraBattlesInput* in) {
    *in = ExtraBattlesInput{};
    BeginScreen();
    ImDrawList* d = ImGui::GetBackgroundDrawList();
    Backdrop(d);
    d->PushClipRect(g_v.P(0, 0), g_v.P(1600, 900), true);
    g_inputOn = takeInput && !live.launching;
    ImFont* bold = f.bold ? f.bold : f.strong;
    g_records = ExtraBattleRecords();
    const std::vector<const eb::Fight*>& order = Order();
    const int count = static_cast<int>(order.size());
    g_focus = std::clamp(g_focus, 0, count - 1);
    if (g_inputOn) {
        UiSoundUseSet(UiSoundSet::Menu);
        const int was = g_focus;
        if (Up()) g_focus = (g_focus + count - 1) % count;
        if (Down()) g_focus = (g_focus + 1) % count;
        const int bosses = static_cast<int>(eb::FightsOf(eb::Set::Boss).size());
        if (Pressed({ImGuiKey_GamepadL1}, false) || Pressed({ImGuiKey_GamepadR1}, false)) g_focus = g_focus < bosses ? bosses : 0;
        if (g_focus != was) UiSoundPlay(UiSound::Cursor);
        if (Confirm()) {
            UiSoundPlay(UiSound::Decide);
            in->fight = order[g_focus];
        }
        if (Pressed({ImGuiKey_GamepadFaceLeft}, false)) {
            UiSoundPlay(UiSound::Decide);
            in->fighter = true;
        }
        if (Back()) {
            UiSoundPlay(UiSound::Cancel);
            in->back = true;
        }
    }
    const eb::Fight& fight = *order[g_focus];

    StageText(d, f.display, 40, 60, 22, kCream, TR(Str::eb_title));
    StageText(d, bold, 20, kPaneX1, 34, kCream, ExtraBattlesInfo(), 1);

    float total = 0;
    const std::vector<Row> rows = Rows(&total);
    const float view = kListBottom - kListTop;
    float target = g_scroll;
    for (const Row& r : rows) {
        if (r.fight != &fight) continue;
        constexpr float kContext = kStripH + kStripGap;
        if (r.y - kContext < target) target = r.y - kContext;
        if (r.y + r.h + kContext > target + view) target = r.y + r.h + kContext - view;
    }
    target = std::clamp(target, 0.0f, std::max(0.0f, total - view));
    g_scroll += (target - g_scroll) * std::min(1.0f, ImGui::GetIO().DeltaTime * 14);
    if (std::fabs(target - g_scroll) < 0.5f) g_scroll = target;

    d->PushClipRect(g_v.P(kListX0 - 4, kListTop), g_v.P(kListX1 + 4, kListBottom), true);
    for (const Row& r : rows) {
        const float y = kListTop + r.y - g_scroll;
        if (y + r.h < kListTop || y > kListBottom) continue;
        if (r.header) DrawHeader(d, f, r.set, y);
        else DrawStrip(d, f, *r.fight, y, r.fight == &fight);
    }
    if (g_scroll > 0.5f) DrawCue(d, kListTop, false);
    if (g_scroll < total - view - 0.5f) DrawCue(d, kListBottom - kCueH, true);
    d->PopClipRect();
    for (const Row& r : rows) {
        const float y = kListTop + r.y - g_scroll;
        if (r.fight == &fight && y >= kListTop - 1 && y + r.h <= kListBottom + 1) Ring(d, kListX0 + 6, y, kListX1 - 6, y + r.h);
    }
    if (total > view) ScrollBar(d, kListX1 + 8, kListTop, kListBottom, g_scroll, view, total, true);

    DrawPane(d, f, live, fight);

    const PromptList prompts = {{"button_a", TR(Str::eb_prompt_fight)},
                                {"button_x", TR(Str::eb_prompt_fighter)},
                                {"button_lb", ""},
                                {"button_rb", TR(Str::eb_prompt_set)},
                                {"button_b", TR(Str::common_prompt_back)}};
    int clicked = -1;
    PromptLine(d, f.body, bold, "", kGold, TR(Str::eb_hint), g_inputOn ? prompts : PromptList{}, &clicked);
    d->PopClipRect();
}

namespace {

// While the result is up the overlay takes the input: the game's own
// Results Menu opens under the panel some seconds later (not from the flow
// events held), and A or B would also pick there.
std::atomic<bool> g_resultUp{false};

void HoldGamePads(bool hold) {
    if (g_resultUp.exchange(hold) != hold) Log("extra battles: the result %s", hold ? "takes the input" : "gives the input back");
}

} // namespace

bool ExtraBattleResultUp() { return g_resultUp; }

bool ExtraBattleResultDraw(const HubFonts& f, bool takeInput) {
    static double leavingAt = -1;
    static std::string leavingFrom;
    const std::string scene = FlowCurrentScene();
    if (leavingAt >= 0) {
        // Retry or Back pressed: black until the battle's scene is gone.
        const double t = ImGui::GetTime() - leavingAt;
        if (scene != leavingFrom || t > 15) {
            leavingAt = -1;
            HoldGamePads(false);
            return false;
        }
        const float black = static_cast<float>(std::min(1.0, t / 0.25));
        ImGui::GetForegroundDrawList()->AddRectFilled(ImVec2(0, 0), ImGui::GetIO().DisplaySize, IM_COL32(0, 0, 0, static_cast<int>(black * 255)));
        return true;
    }
    const ExtraBattleState s = ExtraBattleNow();
    const eb::Fight* fight = s.finished && scene == "ExtraBattleState" ? eb::FindFight(s.key) : nullptr;
    if (!fight || !f.display) {
        HoldGamePads(false);
        return false;
    }
    static double shownAt = -1;
    if (!g_resultUp) shownAt = ImGui::GetTime();
    HoldGamePads(true);
    BeginScreen();
    // Polarity's stage behind it: the game puts its CFN login dialog up
    // after the fight, whatever the flow events held.
    Backdrop(ImGui::GetBackgroundDrawList(), static_cast<float>(std::min(1.0, (ImGui::GetTime() - shownAt) / 0.4)));
    g_inputOn = takeInput;
    UiSoundUseSet(UiSoundSet::Menu);
    ImDrawList* d = ImGui::GetForegroundDrawList();
    ImFont* bold = f.bold ? f.bold : f.strong;
    // Opaque, over where the game's Results Menu opens.
    ModalSpec m;
    m.x0 = 370, m.y0 = 200, m.w = 860, m.h = 300;
    m.glass = Glass::Solid;
    m.kicker = Upper(ExtraBattleName(*fight));
    m.danger = !s.cleared;
    m.prompts = {{"button_a", TR(Str::eb_prompt_retry)}, {"button_b", TR(Str::common_prompt_back)}};
    int clicked = -1;
    const float y = Modal(d, bold, f.body, m, &clicked);
    const std::string verdict = TR(s.cleared ? Str::eb_result_cleared : Str::eb_result_lost);
    Text(d, f.display, g_v.L(44), g_v.P(m.x0 + m.w / 2, y + (s.cleared ? 30 : 76)), s.cleared ? kGold : look::kDanger, verdict, 0.5f, true);
    if (s.cleared) {
        Text(d, bold, g_v.L(20), g_v.P(m.x0 + m.w / 2, y + 100), kCream, TRF(Str::eb_result_time, eb::FormatClearTime(s.ms).c_str()), 0.5f);
        if (s.newRecord) {
            Text(d, bold, g_v.L(17), g_v.P(m.x0 + m.w / 2, y + 136), kGold, TR(Str::eb_result_new_record), 0.5f);
        } else if (const auto records = ExtraBattleRecords(); records.count(s.key)) {
            Text(d, bold, g_v.L(17), g_v.P(m.x0 + m.w / 2, y + 136), kSoft, TRF(Str::eb_result_best, eb::FormatClearTime(records.at(s.key)).c_str()), 0.5f);
        }
    }
    if (!g_inputOn) return true;
    if (Confirm()) {
        UiSoundPlay(UiSound::Decide);
        Log("extra battles: Retry");
        if (ExtraBattleRetry()) {
            leavingAt = ImGui::GetTime();
            leavingFrom = scene;
        }
    } else if (Back()) {
        UiSoundPlay(UiSound::Cancel);
        Log("extra battles: Back");
        ExtraBattleBack();
        leavingAt = ImGui::GetTime();
        leavingFrom = scene;
    }
    return true;
}

} // namespace sfv::mod
