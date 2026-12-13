// Online Training's recordings (training_records.h).

#include "mod/training_records.h"

#include "mod/flow.h"
#include "mod/image.h"
#include "mod/log.h"
#include "mod/sfv_offsets.h"
#include "mod/ue4.h"

#include <MinHook.h>

#include <algorithm>
#include <cstring>
#include <intrin.h>

namespace sfv::mod {

namespace {

// The save's recordings: KWTrainingRecordSaveData.TrainingRecordDataList, of
// {CharaID, Data[], Guard_delay_frame, Rise_delay_frame}. The record options:
// KWTrainingMenuSettingsSave.RecordOptions.Data, after its Options.
constexpr size_t kRecordListOff = 0x30, kOptionsOff = 0x30, kRecordOptionsOff = 0x40;
constexpr size_t kEntrySize = 0x20, kEntryDataOff = 0x8, kEntryGuardOff = 0x18, kEntryRiseOff = 0x1C;
// Where the record options keep the dummy character's intervals.
constexpr int kPlaybackIntervalOption = 21, kGuardOption = 22, kRiseOption = 23;
// The game's lookup of a character's recordings in the save (save, chara id,
// &data, &size): Training's start (rva 0x679930) loads them into the recorder.
constexpr game::CodeSite kGetRecordData{
    "recordings lookup", 0x78C570, {0x48, 0x8B, 0x41, 0x30, 0x4C, 0x63, 0x51, 0x38, 0x49, 0xC1, 0xE2, 0x05, 0x4C, 0x03, 0xD0, 0x49}};
// The game's store of a character's recordings into the save (save, chara id,
// data, size): leaving Training (rva 0x671F60) stores what the recorder holds.
constexpr game::CodeSite kSetRecordData{
    "recordings store", 0x786F90, {0x4D, 0x85, 0xC0, 0x0F, 0x84, 0x16, 0x01, 0x00, 0x00, 0x48, 0x89, 0x6C, 0x24, 0x20, 0x56, 0x57}};
// The recorder (15 slots of 0x30 from +8, then the one a recording fills): a
// global object (rva 0x2F7EA0 makes it); its vtable[2] loads a `#BTR` blob into
// the slots. Each slot's +0x18..+0x30 holds its sizes and its play state (2
// while it plays); the battle reads that state (rva 0x44A6E0), so it rolls back.
constexpr uint32_t kRecorderGlobal = 0x39DA0E0, kRecorderVtable = 0x2C4E7F8;
// vtable[4] writes the slots out as a blob (a shared pointer to {data, size}),
// as leaving Training does before the store.
constexpr size_t kRecorderSize = 0x310, kRecorderLoadSlot = 2, kRecorderSaveSlot = 4, kSlotsAt = 0x8, kSlotSize = 0x30, kSlotCount = 15;
constexpr size_t kAllSlots = 16, kSlotStateAt = 0x18, kSlotStateSize = 0x18;
// A slot's recorded length in frames (the recorder's vtable[12] reads it).
constexpr size_t kSlotFramesAt = 0x20;
// The empty set: the header, 15 slot offsets, 15 empty slots.
constexpr uint8_t kBlobHeader[] = {'#', 'B', 'T', 'R', 0xFE, 0xFF, 0x14, 0x00, 0x00, 0x00, 0x01, 0x00, 0x0F, 0x00, 0x00, 0x00, 0x14, 0x00, 0x00, 0x00};
constexpr size_t kBlobSlotHeader = 16;
constexpr size_t kMostBlob = 1 << 20;

struct GameArray {
    uint8_t* data;
    int32_t count, capacity;
};

using GetRecordDataFn = bool (*)(void* save, int32_t chara, const uint8_t** data, int32_t* size);
using SetRecordDataFn = void (*)(void* save, int32_t chara, const uint8_t* data, int32_t size);
using LoadFn = bool (*)(void* recorder, const uint8_t* blob);

// The game's shared pointer: the object, then its count block (uses at +8,
// weak at +0xC; vtable[1] disposes, vtable[0] deletes).
struct GameShared {
    uint8_t* object;
    uint8_t* block;
};

struct GameBuffer {
    uint8_t* data;
    int32_t size;
};

using SaveFn = void (*)(void* recorder, GameShared* out);
using BlockFn = void (*)(uint8_t* block);
using BlockDeleteFn = void (*)(uint8_t* block, int32_t free);

uintptr_t g_base = 0;
GetRecordDataFn g_origGet = nullptr;
SetRecordDataFn g_origSet = nullptr;
// The recorder holds a session's set: the game must not store it in this
// player's save. Game thread.
bool g_holdsSession = false;
bool g_inForce = false;
TrainingRecordSet g_force;

struct Saved {
    bool have = false;
    std::vector<int32_t> options;
    int32_t chara = -1;
    bool haveEntry = false;
    int32_t guard = 0, rise = 0;
    std::vector<uint8_t> recorded; // recordings this player made online, for its save
};

Saved g_saved;

bool GetRecordDataDetour(void* save, int32_t chara, const uint8_t** data, int32_t* size) {
    if (g_inForce && chara == g_force.charaId && !g_force.blob.empty()) {
        *data = g_force.blob.data();
        *size = static_cast<int32_t>(g_force.blob.size());
        return true;
    }
    return g_origGet(save, chara, data, size);
}

void SetRecordDataDetour(void* save, int32_t chara, const uint8_t* data, int32_t size) {
    if (g_holdsSession) {
        Log("training records: the session's recordings of character %d stay out of this save", chara);
        return;
    }
    g_origSet(save, chara, data, size);
}

// A save object of GameSystemSave by its name and class.
uint8_t* SaveObject(const char* name, const char* className) {
    if (!g_base || !ue4::EnsureObjects(g_base)) return nullptr;
    const void* found = nullptr;
    ue4::ForEachObject([&](const void* o) {
        if (found || ue4::ObjectName(o) != name) return;
        const void* outer = ue4::OuterOf(o);
        if (outer && ue4::ObjectName(outer) == "GameSystemSave" && ue4::ObjectName(ue4::ClassOf(o)) == className) found = o;
    });
    return static_cast<uint8_t*>(const_cast<void*>(found));
}

GameArray* RecordList() {
    uint8_t* save = SaveObject("TrainingRecordSaveData", "KWTrainingRecordSaveData");
    auto* list = save ? reinterpret_cast<GameArray*>(save + kRecordListOff) : nullptr;
    return list && list->count >= 0 && IsReadable(list->data, kEntrySize * static_cast<size_t>(list->count)) ? list : nullptr;
}

GameArray* SavedTrainingOptions() {
    uint8_t* save = SaveObject("TrainingMenuSettingsSave", "KWTrainingMenuSettingsSave");
    auto* a = save ? reinterpret_cast<GameArray*>(save + kOptionsOff) : nullptr;
    return a && a->count == kTrainingOptionCount && IsReadable(a->data, sizeof(int32_t) * kTrainingOptionCount) ? a : nullptr;
}

GameArray* SavedOptions() {
    uint8_t* save = SaveObject("TrainingMenuSettingsSave", "KWTrainingMenuSettingsSave");
    auto* a = save ? reinterpret_cast<GameArray*>(save + kRecordOptionsOff) : nullptr;
    return a && a->count == kTrainingRecordOptionCount && IsReadable(a->data, sizeof(int32_t) * kTrainingRecordOptionCount) ? a : nullptr;
}

uint8_t* Entry(GameArray* list, int32_t chara) {
    for (int i = 0; list && i < list->count; i++) {
        uint8_t* e = list->data + kEntrySize * static_cast<size_t>(i);
        if (*reinterpret_cast<int32_t*>(e) == chara) return e;
    }
    return nullptr;
}

std::vector<uint8_t> EmptyBlob() {
    std::vector<uint8_t> b(std::begin(kBlobHeader), std::end(kBlobHeader));
    const size_t first = b.size() + sizeof(uint32_t) * kSlotCount;
    for (size_t i = 0; i < kSlotCount; i++) {
        const auto at = static_cast<uint32_t>(first + kBlobSlotHeader * i);
        b.insert(b.end(), reinterpret_cast<const uint8_t*>(&at), reinterpret_cast<const uint8_t*>(&at) + sizeof(at));
    }
    b.resize(first + kBlobSlotHeader * kSlotCount, 0);
    return b;
}

// The training menu reads the slots without the online part installed.
uint8_t* Recorder() {
    const uintptr_t base = g_base ? g_base : ImageBase();
    auto* r = *reinterpret_cast<uint8_t**>(base + kRecorderGlobal);
    return IsReadable(r, kRecorderSize) && *reinterpret_cast<uintptr_t*>(r) == base + kRecorderVtable ? r : nullptr;
}

bool LoadBlob(const std::vector<uint8_t>& blob) {
    uint8_t* r = Recorder();
    if (!r || blob.size() < sizeof(kBlobHeader) || std::memcmp(blob.data(), kBlobHeader, 4) != 0) return false;
    const auto load = reinterpret_cast<LoadFn>((*reinterpret_cast<uintptr_t**>(r))[kRecorderLoadSlot]);
    return load(r, blob.data());
}

void ReleaseShared(uint8_t* block) {
    if (!block || _InterlockedDecrement(reinterpret_cast<volatile long*>(block + 8)) != 0) return;
    const auto* vtable = *reinterpret_cast<uintptr_t* const*>(block);
    reinterpret_cast<BlockFn>(vtable[1])(block);
    if (_InterlockedDecrement(reinterpret_cast<volatile long*>(block + 0xC)) == 0) reinterpret_cast<BlockDeleteFn>(vtable[0])(block, 1);
}

void Put32(std::vector<uint8_t>& out, uint32_t v) {
    for (int i = 0; i < 4; i++) out.push_back(static_cast<uint8_t>(v >> (8 * i)));
}

uint32_t Get32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | static_cast<uint32_t>(p[3]) << 24; }

} // namespace

bool TrainingRecordsInstall(const GameImage& image) {
    g_base = image.base;
    auto hook = [&](const game::CodeSite& site, void* detour, void** original) {
        void* target = image.At<void*>(site.rva);
        if (std::memcmp(target, site.bytes, sizeof(site.bytes)) == 0 && MH_CreateHook(target, detour, original) == MH_OK &&
            MH_EnableHook(target) == MH_OK) {
            return true;
        }
        Log("training records: hook failed at %s", site.name);
        return false;
    };
    const bool get = hook(kGetRecordData, reinterpret_cast<void*>(&GetRecordDataDetour), reinterpret_cast<void**>(&g_origGet));
    const bool set = hook(kSetRecordData, reinterpret_cast<void*>(&SetRecordDataDetour), reinterpret_cast<void**>(&g_origSet));
    return get && set;
}

bool TrainingRecordsReadOwn(const std::string& code, TrainingRecordSet* out) {
    TrainingRecordSet set;
    set.charaId = FlowCharaUniqueId(code);
    GameArray* options = SavedOptions();
    if (set.charaId < 0 || !options) return false;
    std::memcpy(set.options.data(), options->data, sizeof(int32_t) * kTrainingRecordOptionCount);
    set.options[kGuardOption] = set.options[kRiseOption] = 0;
    if (GameArray* training = SavedTrainingOptions()) {
        std::memcpy(set.training.data(), training->data, sizeof(int32_t) * kTrainingOptionCount);
        set.haveTraining = true;
    }
    if (uint8_t* e = Entry(RecordList(), set.charaId)) {
        const auto* data = reinterpret_cast<GameArray*>(e + kEntryDataOff);
        if (data->count > 0 && static_cast<size_t>(data->count) <= kMostBlob && IsReadable(data->data, static_cast<size_t>(data->count))) {
            set.blob.assign(data->data, data->data + data->count);
        }
        set.options[kGuardOption] = *reinterpret_cast<int32_t*>(e + kEntryGuardOff);
        set.options[kRiseOption] = *reinterpret_cast<int32_t*>(e + kEntryRiseOff);
    }
    if (set.blob.size() < sizeof(kBlobHeader) || std::memcmp(set.blob.data(), kBlobHeader, 4) != 0) set.blob = EmptyBlob();
    *out = std::move(set);
    return true;
}

std::vector<uint8_t> TrainingRecordsEncode(const TrainingRecordSet& set) {
    std::vector<uint8_t> out;
    Put32(out, static_cast<uint32_t>(set.charaId));
    for (int32_t v : set.options) Put32(out, static_cast<uint32_t>(v));
    Put32(out, static_cast<uint32_t>(set.blob.size()));
    out.insert(out.end(), set.blob.begin(), set.blob.end());
    Put32(out, set.haveTraining ? 1 : 0);
    for (int v : set.training) Put32(out, static_cast<uint32_t>(v));
    return out;
}

std::optional<TrainingRecordSet> TrainingRecordsDecode(const std::vector<uint8_t>& bytes) {
    constexpr size_t kHead = sizeof(uint32_t) * (2 + kTrainingRecordOptionCount);
    constexpr size_t kTail = sizeof(uint32_t) * (1 + kTrainingOptionCount);
    if (bytes.size() < kHead + kTail) return std::nullopt;
    TrainingRecordSet set;
    const uint8_t* p = bytes.data();
    set.charaId = static_cast<int32_t>(Get32(p));
    for (int i = 0; i < kTrainingRecordOptionCount; i++) set.options[i] = static_cast<int32_t>(Get32(p + 4 + 4 * i));
    const uint32_t size = Get32(p + kHead - 4);
    if (size != bytes.size() - kHead - kTail || size > kMostBlob || size < sizeof(kBlobHeader) || std::memcmp(p + kHead, kBlobHeader, 4) != 0) {
        return std::nullopt;
    }
    set.blob.assign(p + kHead, p + kHead + size);
    const uint8_t* tail = p + kHead + size;
    set.haveTraining = Get32(tail) != 0;
    for (int i = 0; i < kTrainingOptionCount; i++) set.training[i] = static_cast<int>(Get32(tail + 4 + 4 * i));
    return set;
}

bool TrainingRecordsLoad(const TrainingRecordSet& set) {
    if (g_saved.have) {
        g_force = set;
        g_inForce = true;
        g_holdsSession = true;
    }
    const bool loaded = LoadBlob(set.blob);
    Log("training records: character %d, %zu bytes of recordings %s", set.charaId, set.blob.size(), loaded ? "loaded" : "NOT loaded");
    return loaded;
}

bool TrainingRecordsSetOptions(const TrainingRecordSet& set) {
    int32_t* live = TrainingLiveRecordOptions();
    if (!live) return false;
    std::memcpy(live, set.options.data(), sizeof(int32_t) * kTrainingRecordOptionCount);
    TrainingApplyLive();
    return true;
}

void TrainingRecordsBegin(int32_t charaId) {
    g_saved = {};
    GameArray* options = SavedOptions();
    if (!options) {
        Log("training records: no saved record options to keep");
        return;
    }
    g_saved.options.assign(reinterpret_cast<int32_t*>(options->data), reinterpret_cast<int32_t*>(options->data) + kTrainingRecordOptionCount);
    g_saved.chara = charaId;
    if (uint8_t* e = Entry(RecordList(), g_saved.chara)) {
        g_saved.haveEntry = true;
        g_saved.guard = *reinterpret_cast<int32_t*>(e + kEntryGuardOff);
        g_saved.rise = *reinterpret_cast<int32_t*>(e + kEntryRiseOff);
    }
    g_saved.have = true;
    Log("training records: this player's own kept (playback interval %d, guard %d, wake-up %d)", g_saved.options[kPlaybackIntervalOption],
        g_saved.haveEntry ? g_saved.guard : g_saved.options[kGuardOption], g_saved.haveEntry ? g_saved.rise : g_saved.options[kRiseOption]);
}

bool TrainingRecordsReadRecorder(std::vector<uint8_t>* blob) {
    uint8_t* r = Recorder();
    if (!r) return false;
    GameShared out{};
    reinterpret_cast<SaveFn>((*reinterpret_cast<uintptr_t**>(r))[kRecorderSaveSlot])(r, &out);
    const auto* b = reinterpret_cast<const GameBuffer*>(out.object);
    const bool ok = IsReadable(b, sizeof(GameBuffer)) && b->size >= static_cast<int32_t>(sizeof(kBlobHeader)) &&
                    static_cast<size_t>(b->size) <= kMostBlob && IsReadable(b->data, static_cast<size_t>(b->size)) &&
                    std::memcmp(b->data, kBlobHeader, 4) == 0;
    if (ok) blob->assign(b->data, b->data + b->size);
    ReleaseShared(out.block);
    return ok;
}

void TrainingRecordsRecorded(const std::vector<uint8_t>& blob, bool own) {
    if (g_inForce) g_force.blob = blob;
    if (own && g_saved.have) g_saved.recorded = blob;
}

void TrainingRecordsKeepOwnOption(int index, int32_t value) {
    if (!g_saved.have || index < 0 || index >= kTrainingRecordOptionCount) return;
    if (g_saved.haveEntry && index == kGuardOption) g_saved.guard = value;
    else if (g_saved.haveEntry && index == kRiseOption) g_saved.rise = value;
    else g_saved.options[static_cast<size_t>(index)] = value;
}

namespace {

// Game thread: this player's own recordings, record options and intervals
// again, in the save and in the battle.
void PutOwnBack() {
    g_inForce = false;
    g_force = {};
    g_holdsSession = false;
    if (!g_saved.have) return;
    if (GameArray* options = SavedOptions()) std::memcpy(options->data, g_saved.options.data(), sizeof(int32_t) * kTrainingRecordOptionCount);
    if (!g_saved.recorded.empty()) {
        if (uint8_t* save = SaveObject("TrainingRecordSaveData", "KWTrainingRecordSaveData")) {
            g_origSet(save, g_saved.chara, g_saved.recorded.data(), static_cast<int32_t>(g_saved.recorded.size()));
            Log("training records: this player's online recordings of character %d stored, %zu bytes", g_saved.chara, g_saved.recorded.size());
        }
    }
    if (!g_saved.haveEntry) {
        g_saved.guard = g_saved.options[kGuardOption];
        g_saved.rise = g_saved.options[kRiseOption];
    }
    uint8_t* e = g_saved.haveEntry || !g_saved.recorded.empty() ? Entry(RecordList(), g_saved.chara) : nullptr;
    if (e) {
        *reinterpret_cast<int32_t*>(e + kEntryGuardOff) = g_saved.guard;
        *reinterpret_cast<int32_t*>(e + kEntryRiseOff) = g_saved.rise;
    }
    // The battle may go on offline: the recorder and the live options hold
    // this player's own again, so a new recording saves among its own slots.
    const auto* data = e ? reinterpret_cast<GameArray*>(e + kEntryDataOff) : nullptr;
    LoadBlob(data && data->count > 0 && IsReadable(data->data, static_cast<size_t>(data->count))
                 ? std::vector<uint8_t>(data->data, data->data + data->count)
                 : EmptyBlob());
    if (int32_t* live = TrainingLiveRecordOptions()) {
        std::memcpy(live, g_saved.options.data(), sizeof(int32_t) * kTrainingRecordOptionCount);
        if (e) {
            live[kGuardOption] = g_saved.guard;
            live[kRiseOption] = g_saved.rise;
        }
    }
    Log("training records: this player's saved record options are back (playback interval %d, guard %d, wake-up %d)",
        g_saved.options[kPlaybackIntervalOption], e ? g_saved.guard : g_saved.options[kGuardOption], e ? g_saved.rise : g_saved.options[kRiseOption]);
    g_saved = {};
}

} // namespace

void TrainingRecordsEnd() {
    FlowRunOnGameThread([] { PutOwnBack(); });
}

int TrainingRecordsSlotFrames(int slot) {
    uint8_t* r = Recorder();
    if (!r || slot < 0 || slot >= static_cast<int>(kSlotCount)) return 0;
    return std::max(0, *reinterpret_cast<const int32_t*>(r + kSlotsAt + slot * kSlotSize + kSlotFramesAt));
}

void TrainingRecordsLog() {
    uint8_t* r = Recorder();
    Log("training records: recorder %p, %s", static_cast<void*>(r), g_inForce ? "a session's set in force" : "this save's");
    for (size_t i = 0; r && i < kSlotCount; i++) {
        const auto* w = reinterpret_cast<const uint32_t*>(r + kSlotsAt + kSlotSize * i);
        Log("training records:   slot %2zu: %08X %08X %08X %08X %08X %08X %08X %08X %08X %08X %08X %08X", i, w[0], w[1], w[2], w[3], w[4], w[5],
            w[6], w[7], w[8], w[9], w[10], w[11]);
    }
    if (const int32_t* live = TrainingLiveRecordOptions()) {
        std::string s;
        for (int i = 0; i < kTrainingRecordOptionCount; i++) s += " " + std::to_string(live[i]);
        Log("training records: live record options%s", s.c_str());
    }
}

std::vector<std::pair<uint8_t*, size_t>> TrainingRecordsStateRegions() {
    std::vector<std::pair<uint8_t*, size_t>> out;
    if (uint8_t* r = Recorder()) {
        for (size_t i = 0; i < kAllSlots; i++) out.emplace_back(r + kSlotsAt + kSlotSize * i + kSlotStateAt, kSlotStateSize);
    }
    return out;
}

void TrainingRecordsLogEntry(int charaId) {
    uint8_t* e = Entry(RecordList(), charaId);
    const auto* data = e ? reinterpret_cast<GameArray*>(e + kEntryDataOff) : nullptr;
    Log("training records: character %d's save entry at %p: data %p, %d bytes", charaId, static_cast<void*>(e),
        data ? static_cast<void*>(data->data) : nullptr, data ? data->count : -1);
}

bool TrainingRecordsSetSavedOption(int index, int value) {
    GameArray* options = SavedOptions();
    if (!options || index < 0 || index >= kTrainingRecordOptionCount) return false;
    reinterpret_cast<int32_t*>(options->data)[index] = value;
    Log("training records: saved record option %d set to %d", index, value);
    return true;
}

bool TrainingRecordsLoadSaved(int charaId) {
    uint8_t* e = Entry(RecordList(), charaId);
    const auto* data = e ? reinterpret_cast<GameArray*>(e + kEntryDataOff) : nullptr;
    if (!data || data->count <= 0 || !IsReadable(data->data, static_cast<size_t>(data->count))) {
        Log("training records: no saved recordings for character %d", charaId);
        return false;
    }
    const bool loaded = LoadBlob(std::vector<uint8_t>(data->data, data->data + data->count));
    Log("training records: character %d's saved recordings %s", charaId, loaded ? "loaded" : "NOT loaded");
    return loaded;
}

} // namespace sfv::mod
