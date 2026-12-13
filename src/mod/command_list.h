#pragma once
// The game's command lists (each character's moves, per balance version):
// CommandListDataProvider assets under /Game/Chara/<code>/CommandList, named
// for a version by the character's CommandFileList (docs/training-menu.md).

#include <string>
#include <vector>

namespace sfv::mod {

// A piece of a move's text: an icon of /Game/CommonAsset/TaggedImages (its
// path), or text.
struct CommandListPiece {
    bool icon = false;
    std::string text;
};

using CommandListLine = std::vector<CommandListPiece>;

struct CommandListMove {
    std::string name, image, property, description; // as the game holds them
    CommandListLine command, marks, about;          // image, property and description in pieces
};

struct CommandListPage {
    std::string kind; // the page's title (Special Move, Critical Art...)
    int index = 0;
    std::vector<CommandListMove> moves;
};

struct CommandList {
    std::string code, name, asset;
    std::vector<CommandListPage> pages;
};

// Game thread: the command list of the character's balance version (-1: the
// newest), loaded if needed. False when the character has none.
bool CommandListRead(const std::string& code, int version, CommandList* out);
// The game's markup in pieces: "{CMD_236}{plus}{punch}" is three icons,
// "{ID_SYS_...}" the localized text `text` gives, the rest text.
CommandListLine CommandListParse(const std::string& markup, std::string (*text)(const std::string& id));
// Game thread: a localized text by its id (ID_SYS_...), or the id when it
// has none.
std::string CommandListText(const std::string& id);
// Research (`commandlist <code> [version]`): logs every move.
void CommandListLog(const std::string& code, int version);

} // namespace sfv::mod
