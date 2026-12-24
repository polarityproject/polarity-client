#pragma once
// What the room screen's files share: the screen's state and its parts.

#include "mod/room_screen.h"

#include "core/keeper_protocol.h"
#include "core/rules.h"
#include "mod/rooms_screen.h"
#include "mod/ui_kit.h"

#include <imgui.h>

#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace sfv::mod::roomui {

inline const ImU32 kGold = IM_COL32(233, 196, 106, 255);
inline const ImU32 kRing = IM_COL32(240, 194, 74, 255);
inline const ImU32 kCream = IM_COL32(244, 241, 232, 255);
inline const ImU32 kSoft = IM_COL32(228, 224, 212, 255);
inline const ImU32 kMuted = IM_COL32(198, 193, 180, 255);
inline const ImU32 kGreen = IM_COL32(127, 216, 139, 255);
inline const ImU32 kRed = IM_COL32(255, 107, 94, 255);

constexpr float kTablePitch = 190, kTableH = 182;
constexpr int kTablesInView = 4;
// A player shows as typing for this long after their last change to the box.
constexpr double kTypingSeconds = 5;
constexpr int kPlayersInView = 8;
constexpr double kCardMarginSeconds = 1.5;
constexpr int kKeeperCallSeconds = 21;
constexpr int kMaxCardDelay = 10;
// The chat panel (design units): the your-turn card leaves it lit and usable.
constexpr float kChatX0 = 892, kChatTop = 538, kChatX1 = 1552, kChatBottom = 832;
constexpr int kCardChara = 0, kCardCostume = 1, kCardColor = 2, kCardVSkill = 3, kCardVTrigger = 4, kCardDelay = 5, kCardRows = 6;

enum class Modal { None,
                   Leaving,
                   Rules,
                   Remove,
                   Limit }; // the owner's player limit

struct State {
    int table = 0;
    float scroll = 0;
    Modal modal = Modal::None;
    bool typing = false;
    std::string text;
    double textChangedAt = -100; // ImGui time: "is typing" lasts kTypingSeconds after it
    float chatScroll = 0;
    uint32_t chatSeenFrom = 0;
    std::string chatSeenText;
    bool chatHeard = false;
    uint32_t chatHeardFrom = 0;
    std::string chatHeardText;
    int cardTick = -1;
    int choice = 0;
    int seatSide = 0;
    bool onPlayers = false;
    int player = 0;
    float playersFirst = 0;
    std::set<uint32_t> muted;
    uint32_t removing = 0;
    int limit = keeper::kRoomCap; // the Limit modal's value
    int cardTable = -1;
    uint32_t cardCall = 0;
    double cardSince = 0;
    int cardDelay = 2;
    bool cardReady = false;
    int cardRow = kCardVSkill;
    bool charaList = false; // the card's Character list is open
    int charaCursor = 0;
    int charaListFrame = -1; // the frame it opened: the press that opened it is not its own
    int cardVs = 1, cardVt = 1;
    int cardMouseRow = -1, cardMouseDir = 0;
    int oppVs = 0, oppVt = 0;
    double oppChangedAt = -10;
    int handoffTable = -1, handoffStep = -1;
    double handoffSince = 0;
    TableRulesEditor rules;
    std::vector<int> rulesPending;
};

inline State g;
inline TableHandoff g_handoff;
inline std::map<std::string, std::string> g_names;
inline std::vector<RoomChara> g_charas;
inline std::map<std::string, std::pair<std::vector<std::string>, std::vector<std::string>>> g_skillNames;
inline CardPick g_cardPick;

// Whether the card's row `r` can be changed: Character and Delay always, the
// skills only when the pick's are not random.
inline bool CardRowUsable(int r) { return r == kCardDelay || r == kCardChara || g_cardPick.editable; }

// The characters this player owns, in the Character list's order.
std::vector<const RoomChara*> OwnedCharas();
std::string SkillLabel(const std::string& code, bool trigger, int index);
int SkillCount(const std::string& code, bool trigger);
// A character's name from the overlay's tables, or its code.
std::string CharaName(const std::string& code);
// The your-turn card's Character list (g.charaList): A picks (in->chara), B closes.
void CharaList(ImDrawList* d, const HubFonts& f, RoomScreenInput* in);
const RoomMember* Member(const RoomsView& v, uint32_t id);
std::string NameOf(const RoomsView& v, uint32_t id);
std::vector<RoomMember> PlayerOrder(const RoomsView& v);

void Seat(ImDrawList* d, const HubFonts& f, float x, float y, const RoomMember* m, bool ready, bool sitHere, int seat, bool dim);
void Table(ImDrawList* d, const HubFonts& f, const RoomsView& v, float y, int index, bool on, bool dim);
void Players(ImDrawList* d, const HubFonts& f, const RoomsView& v);
void Chat(ImDrawList* d, const HubFonts& f, const RoomsView& v, bool* clickedBox, bool* clickedSend);
void Dialog(ImDrawList* d, const HubFonts& f, const std::string& kicker, const std::string& title, const std::string& text, bool danger,
            const char* yes, const char* no, const ui::PromptList& prompts, int* clicked, int* pressed);

std::string LeaveText(const RoomsView& v);
void Card(ImDrawList* d, const HubFonts& f, const RoomsView& v, int t, const ui::PromptList& prompts, const std::string& hint, ImU32 hintCol, int* clicked);

struct HandoffStep {
    enum Progress { ToCome,
                    InProgress,
                    Done };

    std::string text;
    Progress state;
};

std::vector<HandoffStep> HandoffSteps(const HubFonts& f, const RoomsView& v, const keeper::TableState& s, const TableHandoff& h);
void HandoffModal(ImDrawList* d, const HubFonts& f, const RoomsView& v, int t, const std::vector<HandoffStep>& steps, double stepSeconds,
                  const ui::PromptList& prompts, int* clicked);
void RulesModal(const HubFonts& f, const RoomsView& v, const ui::PromptList& prompts, int* clicked);
// The owner's player limit: g.limit, left and right to change it.
void LimitModal(ImDrawList* d, const HubFonts& f, const RoomsView& v, const ui::PromptList& prompts, int* clicked);
void Request(RoomScreenInput* in, const char* kind, std::vector<std::string> args = {});

} // namespace sfv::mod::roomui
