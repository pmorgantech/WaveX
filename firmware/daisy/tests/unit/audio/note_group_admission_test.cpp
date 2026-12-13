#include "audio/note_group_admission.hpp"

#include <gtest/gtest.h>

namespace {
using namespace WaveX::AudioEngine::Allocation;
using Planner = Admission<4, 4>;
constexpr Owner own{1, 0}, other{1, 1};
Group Note(
    uint64_t id, uint64_t slots, Owner owner = own, uint8_t channels = 1, bool releasing = false) {
    return {id, slots, owner, channels, releasing};
}
Request Hit(uint8_t slots = 1,
            uint8_t channels = 1,
            uint8_t limit = 0,
            StealFrom steal = StealFrom::Any) {
    return {own, {PlayMode::Poly, limit, steal}, slots, channels};
}
void Rejected(const Plan& plan, Result result) {
    EXPECT_EQ(plan.result, result);
    EXPECT_EQ(plan.victims, 0u);
    EXPECT_EQ(plan.retire_slots, 0u);
    EXPECT_EQ(plan.new_slots, 0u);
}
unsigned Bits(uint64_t mask) {
    unsigned count = 0;
    for (unsigned i = 0; i < 64; ++i)
        count += (mask >> i) & 1;
    return count;
}

TEST(NoteGroupAdmission, ConfiguredCapacityAcceptsDefaultPolicyWithDeterministicSlots) {
    Admission<>::Snapshot groups{};
    const auto plan = Admission<>::Build(groups, Hit(2, 2));
    ASSERT_EQ(plan.result, Result::Accepted);
    EXPECT_EQ(plan.new_slots, 3u);
    EXPECT_EQ(plan.victims, 0u);
}

TEST(NoteGroupAdmission, LocalCapCountsNotesRatherThanLayersWithSpareCapacity) {
    Planner::Snapshot groups{};
    groups[0] = Note(1, 3, own, 2);  // one musical note, two layers
    auto plan = Planner::Build(groups, Hit(1, 1, 2));
    ASSERT_EQ(plan.result, Result::Accepted);
    EXPECT_EQ(plan.victims, 0u);
    EXPECT_EQ(plan.new_slots, 4u);
    plan = Planner::Build(groups, Hit(1, 1, 1));
    ASSERT_EQ(plan.result, Result::Accepted);
    EXPECT_EQ(plan.victims, 1u);
    EXPECT_EQ(plan.retire_slots, 3u);
    EXPECT_EQ(plan.new_slots, 1u);
}

TEST(NoteGroupAdmission, LoweredCapRetiresEnoughOwnGroupsIncludingReleaseTails) {
    Planner::Snapshot groups{Note(3, 1), Note(2, 2, own, 1, true), Note(1, 4), {}};
    auto request = Hit(1, 1, 8, StealFrom::OwnOnly);
    request.policy.mode = PlayMode::Mono;
    const auto plan = Planner::Build(groups, request);
    ASSERT_EQ(plan.result, Result::Accepted);
    EXPECT_EQ(plan.victims, 7u);
    EXPECT_EQ(plan.retire_slots, 7u);
    EXPECT_EQ(plan.new_slots, 1u);
}

TEST(NoteGroupAdmission, OwnOnlyRejectionDiscardsTentativeLocalVictims) {
    const Planner::Snapshot groups{
        Note(1, 1), Note(2, 2, other), Note(3, 4, other), Note(4, 8, other)};
    Rejected(Planner::Build(groups, Hit(1, 2, 1, StealFrom::OwnOnly)), Result::NoCapacity);
    // The caller's group remains active even after a cap victim was considered.
    EXPECT_EQ(groups[0].slots, 1u);
    EXPECT_EQ(groups[0].id, 1u);
    auto newcomer = Hit(1, 1, 0, StealFrom::OwnOnly);
    newcomer.owner = {2, 0};  // same Track, a different loaded Voice instance
    Rejected(Planner::Build(groups, newcomer), Result::NoCapacity);
}

TEST(NoteGroupAdmission, OwnFirstPrefersItsPlayingGroupBeforeForeignRelease) {
    const Planner::Snapshot groups{
        Note(4, 1), Note(1, 2, other, 1, true), Note(2, 4, other), Note(3, 8, other)};
    const auto local = Planner::Build(groups, Hit(1, 1, 0, StealFrom::OwnFirst));
    ASSERT_EQ(local.result, Result::Accepted);
    EXPECT_EQ(local.victims, 1u);
    const auto global = Planner::Build(groups, Hit());
    ASSERT_EQ(global.result, Result::Accepted);
    EXPECT_EQ(global.victims, 2u);
}

TEST(NoteGroupAdmission, StereoAdmissionRetiresWholeGroupsAndRanksReleaseThenOnset) {
    Planner::Snapshot groups{
        Note(4, 1), Note(2, 2, other, 1, true), Note(1, 4, other), Note(3, 8, other, 1, true)};
    auto plan = Planner::Build(groups, Hit(1, 2));
    ASSERT_EQ(plan.result, Result::Accepted);
    EXPECT_EQ(plan.victims, 10u);  // both release tails before older held note
    EXPECT_EQ(plan.new_slots, 2u);
    groups = {Note(1, 9, other, 3), Note(2, 2), {}, {}};
    plan = Planner::Build(groups, Hit(2, 3));
    ASSERT_EQ(plan.result, Result::Accepted);
    EXPECT_EQ(plan.victims, 1u);
    EXPECT_EQ(plan.retire_slots, 9u);  // retire both nonadjacent layers
    EXPECT_EQ(plan.new_slots, 5u);     // no collision with retained slot 1
}

TEST(NoteGroupAdmission, RenderSlotAndChannelBudgetsAreIndependent) {
    Admission<4, 8>::Snapshot groups{
        Note(1, 1), Note(2, 2, other), Note(3, 4, other), Note(4, 8, other)};
    Rejected(Admission<4, 8>::Build(groups, Hit(2, 2, 0, StealFrom::OwnOnly)), Result::NoCapacity);
    auto plan = Admission<4, 8>::Build(groups, Hit(2, 2));
    ASSERT_EQ(plan.result, Result::Accepted);
    EXPECT_EQ(plan.victims, 3u);
    EXPECT_EQ(plan.new_slots, 3u);
    Planner::Snapshot stereo{Note(1, 1, own, 2), Note(2, 2, other, 2), {}, {}};
    plan = Planner::Build(stereo, Hit());
    ASSERT_EQ(plan.result, Result::Accepted);
    EXPECT_EQ(plan.victims, 1u);  // free slots do not provide free channels
}

TEST(NoteGroupAdmission, ClockedBudgetRetiresOnlyClockedGroupsOldestFirst) {
    using Clocked = Admission<4, 4, 8>;
    auto held = Note(1, 1), old_eii = Note(2, 2, other), new_eii = Note(3, 4, other);
    old_eii.clocked = new_eii.clocked = 4;
    Clocked::Snapshot groups{held, old_eii, new_eii, {}};
    auto request = Hit();
    request.clocked = 4;
    auto plan = Clocked::Build(groups, request);
    ASSERT_EQ(plan.result, Result::Accepted);
    EXPECT_EQ(plan.victims, 2u);  // not the older unbudgeted group
    EXPECT_EQ(plan.retire_slots, 2u);
    EXPECT_EQ(plan.new_slots, 2u);
    // Unbudgeted notes ignore a full budget and take the free slot.
    plan = Clocked::Build(groups, Hit());
    ASSERT_EQ(plan.result, Result::Accepted);
    EXPECT_EQ(plan.victims, 0u);
    EXPECT_EQ(plan.new_slots, 8u);
    // Releasing clocked groups go first, as everywhere else.
    groups[2].releasing = true;
    plan = Clocked::Build(groups, request);
    ASSERT_EQ(plan.result, Result::Accepted);
    EXPECT_EQ(plan.victims, 4u);
    // A scope with no clocked group cannot relieve the budget.
    request.policy.steal = StealFrom::OwnOnly;
    Rejected(Clocked::Build(groups, request), Result::NoCapacity);
    // A note larger than the whole budget never plays.
    request = Hit(2, 2);
    request.clocked = 9;
    Rejected(Clocked::Build(Clocked::Snapshot{}, request), Result::NoCapacity);
}

TEST(NoteGroupAdmission, RejectsInvalidRequestsAndInconsistentSnapshots) {
    Planner::Snapshot groups{};
    for (const auto request: {Hit(0, 0), Hit(2, 1), Hit(1, 3), Hit(1, 1, 9)})
        Rejected(Planner::Build(groups, request), Result::InvalidRequest);
    Rejected(Planner::Build(groups, Hit(3, 6)), Result::NoCapacity);
    auto request = Hit();
    request.owner.binding = 0;
    Rejected(Planner::Build(groups, request), Result::InvalidRequest);
    request = Hit();
    request.owner.track = 17;
    Rejected(Planner::Build(groups, request), Result::InvalidRequest);
    request = Hit();
    request.policy.steal = static_cast<StealFrom>(3);
    Rejected(Planner::Build(groups, request), Result::InvalidRequest);
    request = Hit();
    request.policy.mode = static_cast<PlayMode>(2);
    Rejected(Planner::Build(groups, request), Result::InvalidRequest);
    for (const auto invalid: {Note(0, 1),
                              Note(1, 16),
                              Note(1, 1, {0, 0}),
                              Note(1, 1, {1, 17}),
                              Note(1, 3, own, 1),
                              Note(1, 1, own, 3)}) {
        groups[0] = invalid;
        Rejected(Planner::Build(groups, Hit()), Result::InvalidSnapshot);
    }
    groups = {Note(1, 1), Note(1, 2), {}, {}};
    Rejected(Planner::Build(groups, Hit()), Result::InvalidSnapshot);  // duplicate identity
    groups = {Note(1, 1), Note(2, 1), {}, {}};
    Rejected(Planner::Build(groups, Hit()), Result::InvalidSnapshot);  // shared render slot
    groups = {Note(1, 1, own, 2), Note(2, 2, own, 2), Note(3, 4), {}};
    Rejected(Planner::Build(groups, Hit()), Result::InvalidSnapshot);  // over budget
}

TEST(NoteGroupAdmission, SupportsHighestSlotAndGroupBitsWithoutShiftOverflow) {
    Admission<64, 64>::Snapshot groups{};
    for (unsigned i = 0; i < 64; ++i)
        groups[i] = Note(i + 1, uint64_t{1} << i, other);
    groups[63].owner = own;
    const auto plan = Admission<64, 64>::Build(groups, Hit(1, 1, 1, StealFrom::OwnOnly));
    ASSERT_EQ(plan.result, Result::Accepted);
    EXPECT_EQ(plan.victims, uint64_t{1} << 63);
    EXPECT_EQ(plan.retire_slots, uint64_t{1} << 63);
    EXPECT_EQ(plan.new_slots, uint64_t{1} << 63);
}

// Independent brute-force feasibility oracle: enumerate all victim subsets,
// rather than duplicating the planner's ranking/selection algorithm.
TEST(NoteGroupAdmission, ExhaustiveSmallSnapshotsMatchFeasibilityAndConserveResources) {
    unsigned cases = 0;
    for (unsigned encoded = 0; encoded < 625; ++encoded) {
        Planner::Snapshot groups{};
        unsigned value = encoded, total = 0;
        uint64_t occupied = 0;
        for (unsigned i = 0; i < 4; ++i, value /= 5) {
            const unsigned state = value % 5;
            if (state) {
                const auto channels = static_cast<uint8_t>(state > 2 ? 2 : 1);
                groups[i] = Note(i + 1, 1u << i, state % 2 ? own : other, channels, i % 2);
                total += channels;
                occupied |= 1u << i;
            }
        }
        if (total > 4)
            continue;
        for (auto steal: {StealFrom::Any, StealFrom::OwnFirst, StealFrom::OwnOnly})
            for (uint8_t cap: {0, 1, 2})
                for (uint8_t slots = 1; slots <= 4; ++slots)
                    for (uint8_t channels = slots; channels <= 2 * slots; ++channels) {
                        bool possible = false;
                        for (unsigned victims = 0; victims < 16; ++victims) {
                            unsigned remaining_slots = 0, remaining_channels = 0, own_count = 0;
                            bool allowed = true;
                            for (unsigned i = 0; i < 4; ++i) {
                                const auto& g = groups[i];
                                if (victims & (1u << i)) {
                                    allowed &=
                                        g.slots && (steal != StealFrom::OwnOnly || g.owner == own);
                                } else if (g.slots) {
                                    ++remaining_slots;
                                    remaining_channels += g.channels;
                                    own_count += g.owner == own;
                                }
                            }
                            possible |= allowed && remaining_slots + slots <= 4 &&
                                        remaining_channels + channels <= 4 &&
                                        (!cap || own_count < cap);
                        }
                        const auto plan = Planner::Build(groups, Hit(slots, channels, cap, steal));
                        ASSERT_EQ(plan.result == Result::Accepted, possible) << encoded;
                        if (!possible) {
                            Rejected(plan, Result::NoCapacity);
                            continue;
                        }
                        uint64_t retired = 0;
                        unsigned freed_channels = 0, own_count = 0;
                        for (unsigned i = 0; i < 4; ++i) {
                            const auto& g = groups[i];
                            if (plan.victims & (1u << i)) {
                                ASSERT_NE(g.slots, 0u);
                                if (steal == StealFrom::OwnOnly)
                                    ASSERT_TRUE(g.owner == own);
                                retired |= g.slots;
                                freed_channels += g.channels;
                            } else if (g.slots)
                                own_count += g.owner == own;
                        }
                        EXPECT_EQ(plan.retire_slots, retired);
                        EXPECT_EQ(plan.new_slots & (occupied & ~retired), 0u);
                        EXPECT_EQ(plan.new_slots & ~uint64_t{15}, 0u);
                        EXPECT_EQ(Bits(plan.new_slots), slots);
                        EXPECT_LE(total - freed_channels + channels, 4u);
                        EXPECT_TRUE(!cap || own_count < cap);
                        ++cases;
                    }
    }
    EXPECT_GT(cases, 1000u);
}

// Kit pad allocation (Stage 5). Pad ids are arbitrary nonzero labels here.
Group PadNote(uint64_t id,
              uint64_t slots,
              uint8_t pad,
              uint8_t steal = 0,
              bool protect = false,
              Owner owner = own,
              bool releasing = false) {
    Group g = Note(id, slots, owner, 1, releasing);
    g.pad = {pad, steal, protect};
    return g;
}
Request PadHit(uint8_t pad,
               uint8_t pad_limit,
               uint8_t steal = 0,
               bool protect = false,
               uint8_t kit_limit = 0,
               StealFrom scope = StealFrom::Any) {
    auto request = Hit(1, 1, kit_limit, scope);
    request.pad = {pad, steal, protect};
    request.pad_limit = pad_limit;
    return request;
}

TEST(NoteGroupAdmissionPad, PadLimitReplacesItsOwnGroupWithSpareCapacityAndSparesCymbal) {
    constexpr uint8_t kick = 1, cymbal = 2;
    const Planner::Snapshot groups{PadNote(1, 1, kick), PadNote(2, 2, cymbal), {}, {}};
    const auto plan = Planner::Build(groups, PadHit(kick, 1));
    ASSERT_EQ(plan.result, Result::Accepted);
    EXPECT_EQ(plan.victims, 1u);  // the previous kick only
    EXPECT_EQ(plan.retire_slots, 1u);
    EXPECT_EQ(Bits(plan.new_slots), 1u);
    // Without a pad limit the same hit simply layers on spare capacity.
    const auto free_plan = Planner::Build(groups, PadHit(kick, 0));
    ASSERT_EQ(free_plan.result, Result::Accepted);
    EXPECT_EQ(free_plan.victims, 0u);
}

TEST(NoteGroupAdmissionPad, PadLimitReplacesReleaseFirstThenOldest) {
    constexpr uint8_t cymbal = 2;
    const Planner::Snapshot groups{PadNote(1, 1, cymbal),
                                   PadNote(2, 2, cymbal, 0, false, own, true),
                                   PadNote(3, 4, cymbal),
                                   {}};
    // Limit 3 with three groups: one must go, the releasing one.
    auto plan = Planner::Build(groups, PadHit(cymbal, 3));
    ASSERT_EQ(plan.result, Result::Accepted);
    EXPECT_EQ(plan.victims, 2u);
    // Limit 2: two must go, the releasing group then the oldest playing one.
    plan = Planner::Build(groups, PadHit(cymbal, 2));
    ASSERT_EQ(plan.result, Result::Accepted);
    EXPECT_EQ(plan.victims, 3u);
}

TEST(NoteGroupAdmissionPad, PadLimitIgnoresOtherOwnersWithTheSamePad) {
    constexpr uint8_t kick = 1;
    const Planner::Snapshot groups{PadNote(1, 1, kick, 0, false, other), {}, {}, {}};
    const auto plan = Planner::Build(groups, PadHit(kick, 1));
    ASSERT_EQ(plan.result, Result::Accepted);
    EXPECT_EQ(plan.victims, 0u);
}

TEST(NoteGroupAdmissionPad, StealGroupRecyclesItsOldestMemberUnderKitCap) {
    constexpr uint8_t kick = 1, closed = 2, pedal = 3, open = 4;
    // Kick is the oldest group; the Kit cap is three.
    const Planner::Snapshot groups{
        PadNote(1, 1, kick), PadNote(2, 2, closed, 1), PadNote(3, 4, pedal, 1), {}};
    auto plan = Planner::Build(groups, PadHit(open, 0, 1, false, 3));
    ASSERT_EQ(plan.result, Result::Accepted);
    EXPECT_EQ(plan.victims, 2u);  // oldest hat, not the kick
    // Pads outside any steal group fall back to the normal ranking.
    plan = Planner::Build(groups, PadHit(open, 0, 0, false, 3));
    ASSERT_EQ(plan.result, Result::Accepted);
    EXPECT_EQ(plan.victims, 1u);
    // A steal group that has no member falls back to the normal ranking too.
    plan = Planner::Build(groups, PadHit(open, 0, 2, false, 3));
    ASSERT_EQ(plan.result, Result::Accepted);
    EXPECT_EQ(plan.victims, 1u);
}

TEST(NoteGroupAdmissionPad, StealGroupPreferenceAlsoAppliesUnderGlobalPressure) {
    constexpr uint8_t kick = 1, closed = 2, open = 4;
    const Planner::Snapshot groups{
        PadNote(1, 1, kick), PadNote(2, 2, closed, 1), PadNote(3, 4, kick), PadNote(4, 8, kick)};
    for (const auto scope: {StealFrom::OwnOnly, StealFrom::OwnFirst, StealFrom::Any}) {
        const auto plan = Planner::Build(groups, PadHit(open, 0, 1, false, 0, scope));
        ASSERT_EQ(plan.result, Result::Accepted);
        EXPECT_EQ(plan.victims, 2u);
    }
}

TEST(NoteGroupAdmissionPad, ProtectedGroupSurvivesKitCapAndGlobalPressure) {
    constexpr uint8_t cymbal = 2, snare = 3, kick = 4, tom = 5, hit = 6;
    const Planner::Snapshot groups{PadNote(1, 1, cymbal, 0, true),  // oldest, protected
                                   PadNote(2, 2, snare),
                                   PadNote(3, 4, kick),
                                   PadNote(4, 8, tom)};
    // Global pressure (all four slots used).
    for (const auto scope: {StealFrom::OwnOnly, StealFrom::OwnFirst, StealFrom::Any}) {
        const auto plan = Planner::Build(groups, PadHit(hit, 0, 0, false, 0, scope));
        ASSERT_EQ(plan.result, Result::Accepted);
        EXPECT_EQ(plan.victims, 2u);  // the oldest unprotected group
    }
    // Kit cap of four with the same groups.
    const auto capped = Planner::Build(groups, PadHit(hit, 0, 0, false, 4));
    ASSERT_EQ(capped.result, Result::Accepted);
    EXPECT_EQ(capped.victims, 2u);
    // A foreign Track cannot take it either.
    auto foreign = PadHit(hit, 0);
    foreign.owner = other;
    const auto from_other = Planner::Build(groups, foreign);
    ASSERT_EQ(from_other.result, Result::Accepted);
    EXPECT_EQ(from_other.victims, 2u);
}

TEST(NoteGroupAdmissionPad, EverythingProtectedRejectsWithoutPartialStealing) {
    const Planner::Snapshot groups{PadNote(1, 1, 2, 0, true),
                                   PadNote(2, 2, 3, 0, true),
                                   PadNote(3, 4, 4, 0, true),
                                   PadNote(4, 8, 5)};
    // The only victim (id 4) frees one slot but the hit needs two channels.
    auto request = PadHit(6, 0);
    request.slots = 2;
    request.channels = 2;
    Rejected(Planner::Build(groups, request), Result::NoCapacity);
    // A Kit cap cannot be met from protected groups either.
    Rejected(Planner::Build(groups, PadHit(6, 0, 0, false, 1)), Result::NoCapacity);
}

TEST(NoteGroupAdmissionPad, ProtectedPadStillReplacesItsOwnOldestGroup) {
    constexpr uint8_t cymbal = 2, other_cymbal = 3;
    const Planner::Snapshot groups{PadNote(1, 1, cymbal, 0, true),
                                   PadNote(2, 2, cymbal, 0, true),
                                   PadNote(3, 4, other_cymbal, 0, true),
                                   {}};
    // Spare global capacity, pad limit two: its oldest group goes, nothing else.
    const auto plan = Planner::Build(groups, PadHit(cymbal, 2, 0, true));
    ASSERT_EQ(plan.result, Result::Accepted);
    EXPECT_EQ(plan.victims, 1u);
    // A sibling protected pad is not touched by a different pad's limit.
    const auto sibling = Planner::Build(groups, PadHit(other_cymbal, 1, 0, true));
    ASSERT_EQ(sibling.result, Result::Accepted);
    EXPECT_EQ(sibling.victims, 4u);
}

TEST(NoteGroupAdmissionPad, DefaultsMatchPlanningWithoutPadMetadata) {
    // Pad identities alone (no limit, steal group or protection) never change a plan.
    Planner::Snapshot plain{Note(4, 1), Note(1, 2, own, 1, true), Note(2, 4, other), Note(3, 8)};
    auto tagged = plain;
    for (size_t i = 0; i < tagged.size(); ++i)
        tagged[i].pad.id = static_cast<uint8_t>(i + 1);
    for (const auto scope: {StealFrom::OwnOnly, StealFrom::OwnFirst, StealFrom::Any})
        for (uint8_t limit = 0; limit <= 4; ++limit)
            for (uint8_t pad = 0; pad <= 5; ++pad) {
                auto request = Hit(1, 1, limit, scope);
                const auto expected = Planner::Build(plain, request);
                request.pad.id = pad;
                const auto actual = Planner::Build(tagged, request);
                EXPECT_EQ(actual.result, expected.result);
                EXPECT_EQ(actual.victims, expected.victims);
                EXPECT_EQ(actual.retire_slots, expected.retire_slots);
                EXPECT_EQ(actual.new_slots, expected.new_slots);
            }
}

TEST(NoteGroupAdmissionPad, InvalidPadSettingsAreRejected) {
    const Planner::Snapshot groups{};
    EXPECT_EQ(Planner::Build(groups, PadHit(1, 9)).result, Result::InvalidRequest);
    EXPECT_EQ(Planner::Build(groups, PadHit(1, 1, 9)).result, Result::InvalidRequest);
    Planner::Snapshot bad{PadNote(1, 1, 1, 9), {}, {}, {}};
    EXPECT_EQ(Planner::Build(bad, PadHit(2, 0)).result, Result::InvalidSnapshot);
}
}  // namespace
