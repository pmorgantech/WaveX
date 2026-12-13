#pragma once

#include "audio/note_group_admission.hpp"
#include "profiling/callback_detail.hpp"

namespace WaveX::AudioEngine {

// Admission metadata only: prepared sample/DSP parameters stay in their
// immutable map until the corresponding layer survives the batch. A batch
// has no intervening render, release, binding change or control update.
struct TriggerDescription {
    uint8_t track = 0, count = 0;
    struct Layer {
        // choke: the group this layer's trigger chokes; choked_by: the group
        // that chokes the voice it starts (resolved, 0 = never).
        uint8_t channels = 1, choke = 0, choked_by = 0;
        uint8_t clocked = 0;  // variable-clock budget units (see Admission)
    };
    std::array<Layer, WAVEX_NUM_VOICE_INSTANCES> layers{};
    Allocation::Policy policy;
    Allocation::Pad pad;    // kit pad identity of the whole note
    uint8_t pad_limit = 0;  // 0 = no pad cap
};

class NoteTriggerBatch {
   public:
    static constexpr uint16_t kExisting = UINT16_MAX;
    struct Slot {
        uint64_t id = 0;  // zero is free
        Allocation::Owner owner;
        uint16_t request = kExisting;
        uint8_t layer = 0, channels = 0, choked_by = 0;  // see Layer
        bool releasing = false;
        Allocation::Pad pad;
        uint8_t clocked = 0;
    };
    // Slot writes invalidate the derived groups. A const view is the only
    // escaping reference, so admissions can maintain the grouping incrementally.
    [[gnu::always_inline]] inline bool SetSlot(size_t index, const Slot& slot) {
        if (index >= slots_.size())
            return false;
        slots_[index] = slot;
        grouped_ = false;
        return true;
    }
    [[gnu::always_inline]] inline const auto& Slots() const { return slots_; }

    // Replays the ordinary whole-note admission and choke ordering. Rejected
    // notes cannot change the working state; superseded notes still consume
    // identities and RNG/age sequence positions in the caller.
    [[gnu::always_inline]] inline Allocation::Plan Admit(const TriggerDescription& note,
                                                         uint32_t binding,
                                                         uint64_t id,
                                                         uint16_t request) {
        CALLBACK_DETAIL_SCOPE(NoteAdmit);
        if (!id || request == kExisting || !note.count || note.count > slots_.size())
            return {};
        uint8_t channels = 0;
        unsigned clocked = 0;
        for (uint8_t i = 0; i < note.count; ++i) {
            if (note.layers[i].channels < 1 || note.layers[i].channels > 2)
                return {};
            channels += note.layers[i].channels;
            clocked += note.layers[i].clocked;
        }
        if (clocked > UINT8_MAX)
            return {Allocation::Result::NoCapacity};
        const auto chokes = [&](const Slot& slot) {
            if (!slot.choked_by || slot.owner.track != note.track)
                return false;
            for (uint8_t i = 0; i < note.count; ++i)
                if (note.layers[i].choke == slot.choked_by)
                    return true;
            return false;
        };
        if (!grouped_)
            RebuildGroups();
        for (auto& group: groups_)
            group.releasing = true;
        for (size_t i = 0; i < slots_.size(); ++i) {
            const auto& slot = slots_[i];
            if (slot.id)
                groups_[slot_groups_[i]].releasing &= slot.releasing || chokes(slot);
        }
        const auto plan =
            Allocation::Admission<>::Build(groups_,
                                           {{binding, note.track},
                                            note.policy,
                                            note.count,
                                            channels,
                                            note.pad,
                                            static_cast<uint8_t>(note.pad.id ? note.pad_limit : 0),
                                            static_cast<uint8_t>(clocked)});
        if (plan.result != Allocation::Result::Accepted)
            return plan;
        for (size_t i = 0; i < groups_.size(); ++i)
            if (plan.victims & (uint64_t{1} << i))
                groups_[i] = {};
        uint8_t layer = 0, first_new = 0;
        for (size_t i = 0; i < slots_.size(); ++i) {
            auto& slot = slots_[i];
            if (plan.retire_slots & (uint64_t{1} << i))
                slot = {};
            if (slot.id && chokes(slot))
                slot.releasing = true;
            if (plan.new_slots & (uint64_t{1} << i)) {
                if (!layer)
                    first_new = static_cast<uint8_t>(i);
                slot_groups_[i] = first_new;
                slot = {id,
                        {binding, note.track},
                        request,
                        layer,
                        note.layers[layer].channels,
                        note.layers[layer].choked_by,
                        false,
                        note.pad,
                        note.layers[layer].clocked};
                ++layer;
            }
        }
        groups_[first_new] = {id,
                              plan.new_slots,
                              {binding, note.track},
                              channels,
                              false,
                              note.pad,
                              static_cast<uint8_t>(clocked)};
        return plan;
    }

   private:
    [[gnu::always_inline]] inline void RebuildGroups() {
        groups_ = {};
        for (size_t i = 0; i < slots_.size(); ++i) {
            const auto& slot = slots_[i];
            if (!slot.id)
                continue;
            size_t group = 0;
            while (group < i && groups_[group].id != slot.id)
                ++group;
            slot_groups_[i] = static_cast<uint8_t>(group);
            auto& g = groups_[group];
            if (!g.slots) {
                g.id = slot.id;
                g.owner = slot.owner;
                g.pad = slot.pad;
            }
            g.slots |= uint64_t{1} << i;
            g.channels += slot.channels;
            g.clocked += slot.clocked;
        }
        grouped_ = true;
    }

    std::array<Slot, WAVEX_NUM_VOICE_INSTANCES> slots_{};
    Allocation::Admission<>::Snapshot groups_{};
    std::array<uint8_t, WAVEX_NUM_VOICE_INSTANCES> slot_groups_{};
    bool grouped_ = false;
};
}  // namespace WaveX::AudioEngine
