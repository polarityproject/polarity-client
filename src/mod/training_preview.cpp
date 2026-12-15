// The Controller Setting's Button Preview (training_preview.h).

#include "mod/training_preview.h"

#include "core/text.h"
#include "mod/ui_kit.h"
#include "mod/ui_sound.h"

#include <imgui.h>

#include <algorithm>
#include <cmath>

namespace sfv::mod {

using namespace ui;

namespace {

// Attacks as bits: LP MP HP on the top row, LK MK HK below.
constexpr int kLP = 1, kMP = 2, kHP = 4, kLK = 8, kMK = 16, kHK = 32;
// The attacks each function presses, by function index (training_extras.h).
constexpr int kFunctionAttacks[kKeyFunctions] = {kLP, kMP, kLK, kMK, kLP | kMP | kHP, kHP, kLK | kMK | kHK, kHK,
                                                 kLP | kLK, kMP | kMK, kHP | kHK, kLP | kMP, kLK | kMK, kMK | kHP, kMP | kLK};
constexpr const char* kAttackNames[] = {"LP", "MP", "HP", "LK", "MK", "HK"};

// The pad keys a function can be on (4 X ... 11 RT) as ImGui keys.
constexpr ImGuiKey kPadKeys[] = {ImGuiKey_GamepadFaceLeft, ImGuiKey_GamepadFaceUp, ImGuiKey_GamepadFaceDown, ImGuiKey_GamepadFaceRight,
                                 ImGuiKey_GamepadL1, ImGuiKey_GamepadR1, ImGuiKey_GamepadL2, ImGuiKey_GamepadR2};
constexpr int kFirstPadKey = 4;
constexpr float kHoldToClose = 0.6f;

float g_held = 0;     // seconds B has been held
bool g_waitUp = true; // B was down when it opened

bool Down(ImGuiKey k) { return ImGui::IsKeyDown(k); }

int HeldAttacks(const KeyConfig& keys) {
    int lit = 0;
    for (int f = 0; f < kKeyFunctions; f++) {
        const int key = keys[static_cast<size_t>(f)] - kFirstPadKey;
        if (key >= 0 && key < static_cast<int>(std::size(kPadKeys)) && Down(kPadKeys[key])) lit |= kFunctionAttacks[f];
    }
    return lit;
}

// The stick's direction as x and y, each -1, 0 or 1 (y down).
ImVec2 HeldDirection() {
    const float x = (Down(ImGuiKey_GamepadDpadRight) || Down(ImGuiKey_GamepadLStickRight) ? 1.0f : 0.0f) -
                    (Down(ImGuiKey_GamepadDpadLeft) || Down(ImGuiKey_GamepadLStickLeft) ? 1.0f : 0.0f);
    const float y = (Down(ImGuiKey_GamepadDpadDown) || Down(ImGuiKey_GamepadLStickDown) ? 1.0f : 0.0f) -
                    (Down(ImGuiKey_GamepadDpadUp) || Down(ImGuiKey_GamepadLStickUp) ? 1.0f : 0.0f);
    return {x, y};
}

void DrawStick(ImDrawList* d, float cx, float cy, ImVec2 held) {
    const float ring = 70, reach = 112;
    d->AddCircle(g_v.P(cx, cy), g_v.L(ring), look::kMuted, 48, g_v.L(10));
    for (int dy = -1; dy <= 1; dy++) {
        for (int dx = -1; dx <= 1; dx++) {
            if (!dx && !dy) continue;
            const float len = std::sqrt(static_cast<float>(dx * dx + dy * dy));
            const float ux = dx / len, uy = dy / len;
            const float tx = cx + ux * reach, ty = cy + uy * reach;
            const float bx = cx + ux * (reach - 26), by = cy + uy * (reach - 26);
            const bool lit = held.x == static_cast<float>(dx) && held.y == static_cast<float>(dy);
            const ImU32 c = lit ? look::kGold : look::kHairline;
            d->AddTriangleFilled(g_v.P(tx, ty), g_v.P(bx - uy * 16, by + ux * 16), g_v.P(bx + uy * 16, by - ux * 16), lit ? c : look::kMuted);
        }
    }
    if (held.x != 0 || held.y != 0) {
        const float len = std::sqrt(held.x * held.x + held.y * held.y);
        d->AddCircleFilled(g_v.P(cx + held.x / len * 40, cy + held.y / len * 40), g_v.L(26), look::kGold, 32);
    } else {
        d->AddCircleFilled(g_v.P(cx, cy), g_v.L(26), look::kMuted, 32);
    }
}

} // namespace

void TrainingPreviewOpen() {
    g_held = 0;
    g_waitUp = true;
}

bool TrainingPreviewDraw(const HubFonts& f, ImDrawList* d, const KeyConfig& keys, float x0, float y0, float x1, float y1) {
    ImFont* bold = f.bold ? f.bold : f.strong;
    const float midY = (y0 + y1) / 2 - 20;
    DrawStick(d, x0 + 170, midY, HeldDirection());
    const int lit = HeldAttacks(keys);
    for (int i = 0; i < 6; i++) {
        const float cx = x1 - 330 + static_cast<float>(i % 3) * 110, cy = midY - 60 + static_cast<float>(i / 3) * 120;
        const bool on = (lit & (1 << i)) != 0;
        d->AddCircleFilled(g_v.P(cx, cy), g_v.L(42), on ? look::kGold : IM_COL32(40, 42, 48, 255), 40);
        d->AddCircle(g_v.P(cx, cy), g_v.L(42), on ? look::kGold : look::kMuted, 40, g_v.L(2));
        Text(d, bold, g_v.L(22), g_v.P(cx, cy - 14), on ? look::kInk : look::kCream, kAttackNames[i], 0.5f);
    }
    // B can be an attack here: it closes only when held.
    const bool b = Down(ImGuiKey_GamepadFaceRight);
    if (!b) g_waitUp = false;
    g_held = b && !g_waitUp ? g_held + ImGui::GetIO().DeltaTime : 0;
    const float fill = std::min(g_held / kHoldToClose, 1.0f);
    const float barX0 = x0 + 60, barX1 = x1 - 60, barY = y1 - 70;
    d->AddRectFilled(g_v.P(barX0, barY), g_v.P(barX1, barY + 4), look::kHairline);
    if (fill > 0) d->AddRectFilled(g_v.P(barX0, barY), g_v.P(barX0 + (barX1 - barX0) * fill, barY + 4), look::kGold);
    int clicked = -1;
    PromptRow(d, f.body, 17, {{"button_b", TR(Str::training_preview_hold)}}, (x0 + x1) / 2 + 80, y1 - 52, 28, false, &clicked);
    const bool close = g_held >= kHoldToClose || clicked == 0 || Pressed({ImGuiKey_GamepadStart, ImGuiKey_GamepadBack}, false);
    if (close) {
        UiSoundPlay(UiSound::Close);
        TrainingPreviewOpen();
    }
    return close;
}

} // namespace sfv::mod
