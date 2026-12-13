// The game's command lists (command_list.h).

#include "mod/command_list.h"

#include "mod/flow.h"
#include "mod/flow_internal.h"
#include "mod/log.h"
#include "mod/sfv_offsets.h"
#include "mod/image.h"

#include <cctype>
#include <cstdint>
#include <cstring>
#include <map>
#include <mutex>

namespace sfv::mod {

namespace {

using flow::FStringText;
using flow::FTextText;
using flow::kArrayBytes;
using flow::kArrayNumOff;
using flow::kFTextBytes;

// KWCommandListFileNameDataAsset: CommandListFileList, {chara_version,
// CommandListName} per version.
constexpr size_t kFileListOff = 0x38, kFileEntryBytes = 0x18, kFileNameOff = 0x8;
// CommandListDataProvider: items (SkillItems), charaName (FText).
constexpr size_t kItemsOff = 0x28, kCharaNameOff = 0x38;
// SkillItems: SkillType (FText), Commands (CommandItems), PageIndex.
constexpr size_t kSkillBytes = 0x40, kSkillCommandsOff = 0x28, kSkillPageOff = 0x38;
// CommandItems: Name, Image, Property, Description (FTexts).
constexpr size_t kCommandBytes = 0xA0, kImageOff = 0x28, kPropertyOff = 0x50, kDescriptionOff = 0x78;
constexpr int kMostEntries = 400;
// Makes the FText of a localized text id, as LOCTEXT does:
// (out, source, namespace, key); the game's own ids use namespace "KW".
constexpr game::CodeSite kMakeText{
    "localized text", 0x2DBB50, {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x48, 0x89, 0x7C, 0x24, 0x18, 0x55}};
using MakeTextFn = void*(__fastcall*)(void* out, const wchar_t* source, const wchar_t* ns, const wchar_t* key);
constexpr wchar_t kTextNamespace[] = L"KW";

struct Array {
    const uint8_t* data;
    int count;
};

Array ArrayAt(const uint8_t* object, size_t off) {
    if (!IsReadable(object + off, kArrayBytes)) return {nullptr, 0};
    const auto* data = *reinterpret_cast<const uint8_t* const*>(object + off);
    const int count = *reinterpret_cast<const int32_t*>(object + off + kArrayNumOff);
    if (!data || count <= 0 || count > kMostEntries) return {nullptr, 0};
    return {data, count};
}

// By its full path: every character's file list has the same name. A loaded
// asset comes back as it is.
const uint8_t* Load(const std::string& className, const std::string& path) {
    const std::string name = path.substr(path.find_last_of('/') + 1);
    return static_cast<const uint8_t*>(FlowLoadAsset(className, path + "." + name));
}

// The provider's asset name for the version: the newest entry at or below it.
std::string AssetFor(const std::string& code, int version) {
    const uint8_t* list = Load("KWCommandListFileNameDataAsset", "/Game/Chara/" + code + "/CommandList/CommandFileList");
    const Array files = list ? ArrayAt(list, kFileListOff) : Array{nullptr, 0};
    std::string best;
    int bestVersion = -1;
    for (int i = 0; i < files.count; i++) {
        const uint8_t* e = files.data + i * kFileEntryBytes;
        const int v = *reinterpret_cast<const int32_t*>(e);
        if ((version < 0 || v <= version) && v > bestVersion) {
            bestVersion = v;
            best = FStringText(e + kFileNameOff);
        }
    }
    return best;
}

constexpr char kIconFolder[] = "/Game/CommonAsset/TaggedImages/";
constexpr char kTextToken[] = "ID_";

std::mutex g_textsMutex;
std::map<std::string, std::string> g_texts;

} // namespace

std::string CommandListText(const std::string& id) {
    {
        std::lock_guard lock(g_textsMutex);
        if (const auto it = g_texts.find(id); it != g_texts.end()) return it->second;
    }
    const auto* code = reinterpret_cast<const uint8_t*>(ImageBase() + kMakeText.rva);
    if (!IsReadable(code, sizeof(kMakeText.bytes)) || std::memcmp(code, kMakeText.bytes, sizeof(kMakeText.bytes)) != 0) return id;
    const std::wstring key(id.begin(), id.end());
    // The text keeps its shared data: each id is made once and kept.
    alignas(16) static thread_local uint8_t text[kFTextBytes * 2];
    std::memset(text, 0, sizeof(text));
    reinterpret_cast<MakeTextFn>(code)(text, key.c_str(), kTextNamespace, key.c_str());
    std::string value = FTextText(text);
    std::lock_guard lock(g_textsMutex);
    g_texts[id] = value;
    return value;
}

CommandListLine CommandListParse(const std::string& markup, std::string (*text)(const std::string& id)) {
    CommandListLine line;
    const auto addText = [&line](const std::string& t) {
        if (t.empty()) return;
        if (!line.empty() && !line.back().icon) line.back().text += t;
        else line.push_back({false, t});
    };
    size_t at = 0;
    while (at < markup.size()) {
        const size_t open = markup.find('{', at);
        const size_t close = open == std::string::npos ? open : markup.find('}', open);
        if (close == std::string::npos) {
            addText(markup.substr(at));
            break;
        }
        addText(markup.substr(at, open - at));
        std::string token = markup.substr(open + 1, close - open - 1);
        if (token.rfind(kTextToken, 0) == 0) {
            addText(text ? text(token) : token);
        } else {
            for (char& c : token) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            line.push_back({true, kIconFolder + token});
        }
        at = close + 1;
    }
    return line;
}

bool CommandListRead(const std::string& code, int version, CommandList* out) {
    const std::string asset = AssetFor(code, version);
    if (asset.empty()) return false;
    const uint8_t* provider = Load("CommandListDataProvider", "/Game/Chara/" + code + "/CommandList/" + asset);
    if (!provider) return false;
    CommandList list;
    list.code = code;
    list.asset = asset;
    list.name = FTextText(provider + kCharaNameOff);
    const Array skills = ArrayAt(provider, kItemsOff);
    for (int i = 0; i < skills.count; i++) {
        const uint8_t* s = skills.data + i * kSkillBytes;
        CommandListPage page;
        page.kind = FTextText(s);
        page.index = *reinterpret_cast<const int32_t*>(s + kSkillPageOff);
        const Array moves = ArrayAt(s, kSkillCommandsOff);
        for (int m = 0; m < moves.count; m++) {
            const uint8_t* c = moves.data + m * kCommandBytes;
            CommandListMove move{FTextText(c), FTextText(c + kImageOff), FTextText(c + kPropertyOff), FTextText(c + kDescriptionOff)};
            move.command = CommandListParse(move.image, &CommandListText);
            move.marks = CommandListParse(move.property, &CommandListText);
            move.about = CommandListParse(move.description, &CommandListText);
            page.moves.push_back(std::move(move));
        }
        list.pages.push_back(std::move(page));
    }
    *out = std::move(list);
    return true;
}

void CommandListLog(const std::string& code, int version) {
    CommandList list;
    if (!CommandListRead(code, version, &list)) {
        Log("command list: none for %s (version %d)", code.c_str(), version);
        return;
    }
    Log("command list: %s %s (%s), %zu pages", list.code.c_str(), list.name.c_str(), list.asset.c_str(), list.pages.size());
    for (const CommandListPage& p : list.pages) {
        Log("command list: page %d %s, %zu moves", p.index, p.kind.c_str(), p.moves.size());
        for (const CommandListMove& m : p.moves) {
            Log("command list:   %s | %s | %s | %s", m.name.c_str(), m.image.c_str(), m.property.c_str(), m.description.c_str());
        }
    }
}

} // namespace sfv::mod
