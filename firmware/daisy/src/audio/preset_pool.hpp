#pragma once
// Foreground-owned working Presets (Voice/Preset roadmap Stage 6a): the same
// identity and revision record shape as VoicePool. IDs are boot-scoped and never
// reused during a boot; slot numbers are the saved, user-visible address
// (Program Change n selects slot n + 1). A Track references a Preset by id.
// The pool lives in SDRAM (sdram_layout.h); nothing here runs in the callback.
#include "audio/preset.hpp"
#include <cstdint>

namespace WaveX {
namespace AudioEngine {

class PresetPool {
   public:
    static constexpr uint8_t kCapacity = kPresetPoolCapacity;
    struct Record {
        uint32_t id = 0;
        uint32_t revision = 1;
        Preset preset;
    };
    Record* Find(uint32_t id) {
        if (id)
            for (auto& record: records_)
                if (record.id == id)
                    return &record;
        return nullptr;
    }
    const Record* Find(uint32_t id) const { return const_cast<PresetPool*>(this)->Find(id); }
    Record* Create() {
        for (uint8_t slot = 0; slot < kCapacity; ++slot)
            if (!records_[slot].id)
                return CreateAt(slot);
        return nullptr;
    }
    // Restoring a Project must put each Preset back at its own number.
    Record* CreateAt(uint8_t slot) {
        if (slot >= kCapacity || records_[slot].id || next_id_ == UINT32_MAX)
            return nullptr;
        auto& record = records_[slot];
        record = Record{};
        record.id = ++next_id_;
        return &record;
    }
    bool Remove(uint32_t id) {
        auto* record = Find(id);
        if (!record)
            return false;
        *record = Record{};
        return true;
    }
    uint8_t Slot(uint32_t id) const {
        for (uint8_t slot = 0; slot < kCapacity; ++slot)
            if (id && records_[slot].id == id)
                return slot;
        return kCapacity;
    }
    Record& At(uint8_t slot) { return records_[slot]; }
    const Record& At(uint8_t slot) const { return records_[slot]; }
    uint8_t Count() const {
        uint8_t count = 0;
        for (const auto& record: records_)
            if (record.id)
                ++count;
        return count;
    }
    static void Changed(Record& record) {
        if (!++record.revision)
            ++record.revision;
    }

   private:
    inline static uint32_t next_id_ = 0;  // one foreground writer; no reset on Project New
    Record records_[kCapacity];
};

}  // namespace AudioEngine
}  // namespace WaveX
