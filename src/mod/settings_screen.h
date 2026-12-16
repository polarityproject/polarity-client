#pragma once
// Polarity settings (docs/online-lobby.md "The Polarity hub and settings"; mock-up
// board "Settings"): Start in the hub. Tabs over a scrolling list (LB and RB,
// or a click), a header per category on a tab that has more than one, a side
// panel for the focused row, and the stripe's hint. A tab with no rows is not
// shown. Each change saves at once.
//
// The screen only draws rows and reports what was done to them; the overlay
// builds the rows from the live state and applies the changes.

#include "mod/hub_screen.h"

#include <cstdint>
#include <string>
#include <vector>

namespace sfv::mod {

enum class SettingsTab : uint8_t { General,
                                   Online,
                                   Training,
                                   Graphics,
                                   Audio,
                                   Count };

struct SettingsRow {
    std::string id; // what the overlay calls it ("check", "name", ...)
    SettingsTab tab = SettingsTab::General;
    std::string section;   // "UPDATES"; a new header where it changes
    std::string label;     // "Check at start"
    std::string value;     // "On"
    bool arrows = false;   // left and right change it
    bool text = false;     // A types into it (keyboard), Enter keeps, Escape drops
    std::string editValue; // what typing starts from (`value` may say "(Steam name)")
    bool enabled = true;
    bool highlight = false; // the value in gold (an action: "Check", "Open")
    std::string action;     // the A prompt's word ("Check", "Install"); empty: none
    std::string hint;       // the stripe while focused
    // The side panel while focused.
    std::string kicker, title;
    std::vector<std::string> lines; // the first in gold when `goldFirst`
    bool goldFirst = false;
    bool notice = false; // its tab shows a dot (an update to install)
};

struct SettingsInput {
    std::string row; // the row acted on ("" none)
    int delta = 0;   // left / right
    bool confirm = false;
    bool typed = false; // `text` holds the row's new text
    std::string text;
    bool back = false;
};

void SettingsScreenShow(const std::string& focusRow = "");
// Test (`settings <row> type <text>`): opened on that row, typing that text.
void SettingsScreenShowTyping(const std::string& focusRow, const std::string& text);
void SettingsScreenHide();
bool SettingsScreenOpen();
void SettingsScreenDraw(const HubFonts& fonts, const std::string& version, const std::vector<SettingsRow>& rows, bool takeInput,
                        SettingsInput* input);

} // namespace sfv::mod
