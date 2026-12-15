// Training's recordings in the save and the recorder (training_records.h).

#include "mod/training_records.h"

#include "mod/image.h"
#include "mod/log.h"
#include "mod/training_game.h"
#include "mod/ue4.h"

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

namespace sfv::mod {

namespace {

// The save's recordings: KWTrainingRecordSaveData.TrainingRecordDataList, of
// {CharaID, Data[], Guard_delay_frame, Rise_delay_frame}. The record options:
// KWTrainingMenuSettingsSave.RecordOptions.Data, after its Options.
constexpr size_t kRecordListOff = 0x30, kRecordOptionsOff = 0x40;
constexpr size_t kEntrySize = 0x20, kEntryDataOff = 0x8;
// The recorder (15 slots of 0x30 from +8, then the one a recording fills): a
// global object (rva 0x2F7EA0 makes it); its vtable[2] loads a `#BTR` blob into
// the slots.
constexpr uint32_t kRecorderGlobal = 0x39DA0E0, kRecorderVtable = 0x2C4E7F8;
constexpr size_t kRecorderSize = 0x310, kRecorderLoadSlot = 2, kSlotsAt = 0x8, kSlotSize = 0x30, kSlotCount = 15;
// A slot's recorded length in frames (the recorder's vtable[12] reads it).
constexpr size_t kSlotFramesAt = 0x20;
constexpr char kBlobMagic[] = {'#', 'B', 'T', 'R'};
constexpr size_t kBlobHeaderSize = 20;

struct GameArray {
    uint8_t* data;
    int32_t count, capacity;
};

using LoadFn = bool (*)(void* recorder, const uint8_t* blob);

// A save object of GameSystemSave by its name and class.
uint8_t* SaveObject(const char* name, const char* className) {
    const uintptr_t base = ImageBase();
    if (!base || !ue4::EnsureObjects(base)) return nullptr;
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

uint8_t* Recorder() {
    const uintptr_t base = ImageBase();
    auto* r = *reinterpret_cast<uint8_t**>(base + kRecorderGlobal);
    return IsReadable(r, kRecorderSize) && *reinterpret_cast<uintptr_t*>(r) == base + kRecorderVtable ? r : nullptr;
}

bool LoadBlob(const std::vector<uint8_t>& blob) {
    uint8_t* r = Recorder();
    if (!r || blob.size() < kBlobHeaderSize || std::memcmp(blob.data(), kBlobMagic, sizeof(kBlobMagic)) != 0) return false;
    const auto load = reinterpret_cast<LoadFn>((*reinterpret_cast<uintptr_t**>(r))[kRecorderLoadSlot]);
    return load(r, blob.data());
}

} // namespace

int TrainingRecordsSlotFrames(int slot) {
    uint8_t* r = Recorder();
    if (!r || slot < 0 || slot >= static_cast<int>(kSlotCount)) return 0;
    return std::max(0, *reinterpret_cast<const int32_t*>(r + kSlotsAt + slot * kSlotSize + kSlotFramesAt));
}

void TrainingRecordsLog() {
    uint8_t* r = Recorder();
    Log("training records: recorder %p", static_cast<void*>(r));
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
