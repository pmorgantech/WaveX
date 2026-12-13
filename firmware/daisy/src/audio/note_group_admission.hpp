#pragma once

#include "config/hardware_config.h"

#include "audio/note_policy.hpp"
#include <array>
#include <cstddef>
#include <cstdint>

namespace WaveX::AudioEngine::Allocation {
using WaveX::Allocation::Override;
using WaveX::Allocation::PlayMode;
using WaveX::Allocation::Policy;
using WaveX::Allocation::StealFrom;
// Internal audition identity; never accepted as a wire Track or a Track-mask bit.
inline constexpr uint8_t kAuditionOwner = 16;
struct Owner {
    uint32_t binding = 0;  // nonzero Track binding generation, never a Sample ID
    uint8_t track = 0;
    bool operator==(const Owner& other) const {
        return track == other.track && binding == other.binding;
    }
};
// Kit pad identity of one note group. `id` is the trigger note plus one inside a
// kit (drum) Voice, zero otherwise; it is only compared between groups of the
// same Owner. `steal` is the pad's steal group (0 = the pad alone, 1..8) and
// `protect` makes the group immune as a victim to every request except a
// request of the same pad (its own pad limit).
struct Pad {
    uint8_t id = 0, steal = 0;
    bool protect = false;
};
struct Group {
    // Unique monotonically increasing admission identity also orders onsets.
    // Zero is reserved. The future owner must drain/reset before ID wrap.
    uint64_t id = 0;
    uint64_t slots = 0;  // zero = inactive; remaining live layer slots otherwise
    Owner owner;
    uint8_t channels = 0;  // total remaining reservations, including release tails
    // Every remaining layer releases, or will be choked if this request admits.
    bool releasing = false;
    Pad pad;
    uint8_t clocked = 0;  // variable-clock budget units held, including release tails
};
struct Request {
    Owner owner;
    Policy policy;
    uint8_t slots = 0, channels = 0;  // cost of the entire resolved note/hit
    Pad pad;
    uint8_t pad_limit = 0;  // 0 = Inherit (no pad cap), else 1..8 groups for this pad
    uint8_t clocked = 0;    // variable-clock budget units of the whole note
};
enum class Result : uint8_t { Accepted, InvalidRequest, InvalidSnapshot, NoCapacity };
struct Plan {
    Result result = Result::InvalidRequest;
    uint64_t victims = 0;  // whole-group indices in the supplied snapshot
    uint64_t retire_slots = 0;
    uint64_t new_slots = 0;  // deterministic lowest available render slots
};

// Pure bounded planning used by the callback-owned VoiceManager. The caller
// must plan/commit without changing this snapshot
// in between. Rejection publishes no victims, slot assignments or choke effects.
//
// The variable-clock budget (EII, DSS-1) is a third global resource. Only
// groups that hold some of it can relieve it, so while it is over, victims
// come from those groups alone: a capped mode never silences another mode.
template <size_t Slots = WAVEX_NUM_VOICE_INSTANCES,
          size_t Channels = WAVEX_AUDIO_CHANNEL_BUDGET,
          size_t Clocked = WAVEX_CLOCKED_VOICE_BUDGET>
class Admission {
   public:
    static_assert(Slots > 0 && Slots <= 64 && Channels > 0 && Channels <= 64 && Clocked <= 255);
    using Snapshot = std::array<Group, Slots>;

    // Keep planning in the caller's execution region. On the M7 that is the
    // ITCM TriggerGroup path; QSPI planner fetches amplified measured peaks
    // during Pattern file operations. Storage and algorithm remain unchanged.
    [[gnu::always_inline]] static inline Plan Build(const Snapshot& groups,
                                                    const Request& request) {
        const auto& policy = request.policy;
        if (!ValidOwner(request.owner) || policy.limit > 8 || request.pad_limit > 8 ||
            request.pad.steal > 8 ||
            static_cast<uint8_t>(policy.mode) > static_cast<uint8_t>(PlayMode::Mono) ||
            static_cast<uint8_t>(policy.steal) > static_cast<uint8_t>(StealFrom::Any) ||
            !request.slots || request.channels < request.slots ||
            request.channels > 2u * request.slots)
            return {};
        if (request.slots > Slots || request.channels > Channels || request.clocked > Clocked)
            return {Result::NoCapacity};

        uint64_t occupied = 0;
        unsigned used_channels = 0, used_clocked = 0, own_groups = 0, pad_groups = 0;
        const auto pad_id = request.pad.id;
        for (size_t i = 0; i < Slots; ++i) {
            const auto& g = groups[i];
            if (!g.slots)
                continue;
            const auto count = Count(g.slots);
            if (!g.id || !ValidOwner(g.owner) || (g.slots & ~AllSlots()) || (g.slots & occupied) ||
                g.channels < count || g.channels > 2u * count || g.pad.steal > 8)
                return {Result::InvalidSnapshot};
            for (size_t j = 0; j < i; ++j)
                if (groups[j].slots && groups[j].id == g.id)
                    return {Result::InvalidSnapshot};
            occupied |= g.slots;
            used_channels += g.channels;
            used_clocked += g.clocked;
            own_groups += g.owner == request.owner;
            pad_groups += pad_id && g.owner == request.owner && g.pad.id == pad_id;
        }
        if (used_channels > Channels)
            return {Result::InvalidSnapshot};

        Plan plan{Result::Accepted};
        const auto retire = [&](size_t i) __attribute__((always_inline)) {
            const auto& g = groups[i];
            plan.victims |= uint64_t{1} << i;
            plan.retire_slots |= g.slots;
            occupied &= ~g.slots;
            used_channels -= g.channels;
            used_clocked -= g.clocked;
            own_groups -= g.owner == request.owner;
            pad_groups -= pad_id && g.owner == request.owner && g.pad.id == pad_id;
        };
        const unsigned cap = policy.mode == PlayMode::Mono ? 1 : policy.limit;
        const unsigned pad_cap = pad_id ? request.pad_limit : 0;
        // One loop applies the admission order: (1) the pad's own cap, (2) the
        // Voice/Kit cap, then (3) free capacity and (4) global pressure. Each
        // later condition can only be cleared by retiring, so this equals
        // running the steps in sequence. Caps apply even with spare global
        // capacity; foreign victims cannot satisfy them.
        for (size_t n = 0; n < Slots; ++n) {
            const bool pad_over = pad_cap && pad_groups >= pad_cap;
            const bool cap_over = cap && own_groups >= cap;
            const bool clocked_over = request.clocked && used_clocked + request.clocked > Clocked;
            const bool pressure = Count(occupied) + request.slots > Slots ||
                                  used_channels + request.channels > Channels || clocked_over;
            if (!pad_over && !cap_over && !pressure)
                break;
            // One search site keeps the inlined planner small: pass 0 looks
            // in the permitted scope; Own first then widens in pass 1.
            size_t victim = Slots;
            const bool local = pad_over || cap_over;
            for (unsigned pass = 0; pass < 2 && victim == Slots; ++pass) {
                if (pass && (local || policy.steal != StealFrom::OwnFirst))
                    break;
                victim = Best(groups,
                              plan.victims,
                              request.owner,
                              local || (!pass && policy.steal != StealFrom::Any),
                              pad_over ? 0 : request.pad.steal,
                              pad_over ? pad_id : 0,
                              !local && clocked_over);
            }
            if (victim == Slots)
                return {Result::NoCapacity};
            retire(victim);
        }
        if (Count(occupied) + request.slots > Slots ||
            used_channels + request.channels > Channels ||
            (request.clocked && used_clocked + request.clocked > Clocked) ||
            (cap && own_groups >= cap) || (pad_cap && pad_groups >= pad_cap))
            return {Result::NoCapacity};

        unsigned assigned = 0;
        for (size_t i = 0; i < Slots && assigned < request.slots; ++i) {
            const uint64_t bit = uint64_t{1} << i;
            if (!(occupied & bit)) {
                plan.new_slots |= bit;
                ++assigned;
            }
        }
        return plan;
    }

   private:
    static constexpr uint64_t AllSlots() {
        if constexpr (Slots == 64)
            return ~uint64_t{0};
        else
            return (uint64_t{1} << Slots) - 1;
    }
    static bool ValidOwner(Owner owner) { return owner.binding && owner.track <= kAuditionOwner; }
    static unsigned Count(uint64_t bits) {
        if constexpr (Slots <= 8) {
            // Capacity masks fit one byte. Snapshot validation independently
            // rejects every out-of-range bit before using this count.
            uint32_t value = static_cast<uint32_t>(bits) & 0xffu;
            value -= (value >> 1) & 0x55u;
            value = (value & 0x33u) + ((value >> 2) & 0x33u);
            return (value + (value >> 4)) & 0x0fu;
        }
        unsigned count = 0;
        for (; bits; bits &= bits - 1)
            ++count;  // at most Slots iterations for a validated snapshot
        return count;
    }
    // Victim ranking: same steal group (own groups only), then releasing, then
    // oldest. Protected groups are never chosen unless `pad` names the
    // requester's own pad, which restricts candidates to that pad's groups.
    // `clocked` restricts candidates to groups holding variable-clock budget.
    [[gnu::always_inline]] static inline size_t Best(const Snapshot& groups,
                                                     uint64_t victims,
                                                     Owner owner,
                                                     bool own_only,
                                                     uint8_t steal,
                                                     uint8_t pad,
                                                     bool clocked) {
        size_t best = Slots;
        bool best_steal = false;
        for (size_t i = 0; i < Slots; ++i) {
            const auto& g = groups[i];
            const bool own = g.owner == owner;
            if (!g.slots || (victims & (uint64_t{1} << i)) || (own_only && !own) ||
                (pad ? !(own && g.pad.id == pad) : g.pad.protect) || (clocked && !g.clocked))
                continue;
            const bool same_steal = steal && own && g.pad.steal == steal;
            if (best == Slots || (same_steal && !best_steal)) {
                best = i;
                best_steal = same_steal;
                continue;
            }
            if (same_steal != best_steal)
                continue;
            if ((g.releasing && !groups[best].releasing) ||
                (g.releasing == groups[best].releasing && g.id < groups[best].id))
                best = i;
        }
        return best;
    }
};
}  // namespace WaveX::AudioEngine::Allocation
