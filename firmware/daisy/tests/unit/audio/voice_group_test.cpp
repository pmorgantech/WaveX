#include <gtest/gtest.h>

#include "audio/voice_manager.hpp"

using namespace WaveX::AudioEngine;

namespace {
int16_t pcm[256]{};
VoiceTriggerParams Layer(uint8_t track = 0, bool stereo = false) {
    VoiceTriggerParams p;
    p.sample = pcm;
    p.sample_frames = 128;
    p.channels = stereo ? 2 : 1;
    p.track = track;
    p.note = 60;
    p.loop = true;
    p.attack_s = 0;
    p.release_s = .001f;
    return p;
}
unsigned Members(const VoiceManager& voices, uint64_t id, bool releasing = false) {
    unsigned result = 0;
    for (uint8_t i = 0; i < WAVEX_NUM_VOICE_INSTANCES; ++i) {
        const auto& voice = voices.GetVoiceInstance(i);
        if (!voice.IsFree() && voice.group_id == id && voice.envelope.IsReleasing() == releasing)
            ++result;
    }
    return result;
}
VoiceTriggerParams Pad(uint8_t note, uint8_t limit = 0, uint8_t steal = 0, bool protect = false) {
    auto p = Layer(0);
    p.drum = true;
    p.trigger_note = note;
    p.pad_limit = limit;
    p.steal_group = steal;
    p.protect = protect;
    return p;
}
bool Alive(const VoiceManager& voices, uint64_t id) {
    return Members(voices, id) + Members(voices, id, true) != 0;
}
}  // namespace

TEST(VoiceGroupPad, PadLimitReplacesItsOwnPreviousHitAndLeavesTheCymbalRinging) {
    VoiceManager voices;
    voices.Init(48000);
    auto cymbal = Pad(49, 4);
    const auto ring = voices.TriggerGroup(&cymbal, 1);
    auto kick = Pad(36, 1);
    const auto first = voices.TriggerGroup(&kick, 1);
    const auto second = voices.TriggerGroup(&kick, 1);
    ASSERT_NE(second, 0u);
    EXPECT_TRUE(Alive(voices, ring));
    EXPECT_FALSE(Alive(voices, first));
    EXPECT_TRUE(Alive(voices, second));
    EXPECT_EQ(voices.ActiveVoiceCount(), 2);
}

TEST(VoiceGroupPad, ProtectedPadSurvivesGlobalPressureAndStealGroupIsPreferred) {
    VoiceManager voices;
    voices.Init(48000);
    auto cymbal = Pad(49, 0, 0, true);
    const auto ring = voices.TriggerGroup(&cymbal, 1);
    auto hat = Pad(42, 0, 1);
    const auto hat_id = voices.TriggerGroup(&hat, 1);
    auto kick = Pad(36);
    uint64_t kicks[WAVEX_NUM_VOICE_INSTANCES]{};
    for (uint8_t i = 2; i < WAVEX_NUM_VOICE_INSTANCES; ++i)
        kicks[i] = voices.TriggerGroup(&kick, 1);
    ASSERT_EQ(voices.ActiveVoiceCount(), WAVEX_NUM_VOICE_INSTANCES);
    // The pool is full: the oldest group is the protected cymbal, so the next
    // hit takes the hat (steal group member and oldest unprotected), not it.
    auto open = Pad(46, 0, 1);
    const auto open_id = voices.TriggerGroup(&open, 1);
    ASSERT_NE(open_id, 0u);
    EXPECT_TRUE(Alive(voices, ring));
    EXPECT_FALSE(Alive(voices, hat_id));
    // Without a steal group the oldest unprotected kick goes instead.
    auto snare = Pad(38);
    ASSERT_NE(voices.TriggerGroup(&snare, 1), 0u);
    EXPECT_TRUE(Alive(voices, ring));
    EXPECT_TRUE(Alive(voices, open_id));
    EXPECT_FALSE(Alive(voices, kicks[2]));
    // Rejection: every group protected.
    VoiceManager guarded;
    guarded.Init(48000);
    for (uint8_t i = 0; i < WAVEX_NUM_VOICE_INSTANCES; ++i) {
        auto pad = Pad(static_cast<uint8_t>(36 + i), 0, 0, true);
        ASSERT_NE(guarded.TriggerGroup(&pad, 1), 0u);
    }
    auto extra = Pad(60);
    EXPECT_EQ(guarded.TriggerGroup(&extra, 1), 0u);
    EXPECT_EQ(guarded.ActiveVoiceCount(), WAVEX_NUM_VOICE_INSTANCES);
}

TEST(VoiceGroupPad, BatchStampsPadIdentityAndHonoursTheSameRules) {
    VoiceManager voices;
    voices.Init(48000);
    const auto describe = [](uint16_t request) {
        TriggerDescription note;
        note.track = 0;
        note.count = 1;
        note.pad = {static_cast<uint8_t>(37), 2, request == 0};
        note.pad_limit = 1;
        return note;
    };
    const auto materialize = [](uint16_t, uint8_t, VoiceTriggerParams& p) { p = Pad(36); };
    ASSERT_NE(voices.TriggerBatch(1, describe, materialize), 0u);
    int found = 0;
    for (uint8_t i = 0; i < WAVEX_NUM_VOICE_INSTANCES; ++i) {
        const auto& v = voices.GetVoiceInstance(i);
        if (v.IsFree())
            continue;
        ++found;
        EXPECT_EQ(v.pad.id, 37);
        EXPECT_EQ(v.pad.steal, 2);
        EXPECT_TRUE(v.pad.protect);
    }
    EXPECT_EQ(found, 1);
    // A second batch for the same pad replaces it (pad limit 1) even though it
    // is protected, and the new hit (request 1) is not.
    ASSERT_NE(voices.TriggerBatch(2, describe, materialize), 0u);
    EXPECT_EQ(voices.ActiveVoiceCount(), 1);
}

TEST(VoiceGroup, StereoLayerStealRetiresTheEntireOldNote) {
    VoiceManager voices;
    voices.Init(48000);
    VoiceTriggerParams layers[4] = {Layer(0, true), Layer(0, true), Layer(0, true), Layer(0, true)};
    const auto old = voices.TriggerGroup(layers, 4);
    ASSERT_NE(old, 0u);
    EXPECT_EQ(voices.ActiveChannelCount(), 8);
    auto mono = Layer(1);
    const auto current = voices.TriggerGroup(&mono, 1);
    ASSERT_NE(current, 0u);
    EXPECT_NE(current, old);
    EXPECT_EQ(voices.ActiveVoiceCount(), 1);
    EXPECT_EQ(voices.ActiveChannelCount(), 1);
    EXPECT_EQ(Members(voices, old), 0u);
    voices.ReleaseGroup(old);
    EXPECT_EQ(Members(voices, current), 1u);
}

TEST(VoiceGroup, RefusalLeavesExistingVoicesAndChokesUntouched) {
    VoiceManager voices;
    voices.Init(48000);
    auto own = Layer(0);
    own.choke_group = 2;
    const auto held = voices.TriggerGroup(&own, 1);
    auto foreign = Layer(1);
    for (int i = 0; i < 7; ++i)
        voices.Trigger(foreign);
    VoiceTriggerParams layers[2] = {Layer(0, true), Layer(0, true)};
    layers[0].choke_group = 2;
    Allocation::Policy policy;
    policy.steal = Allocation::StealFrom::OwnOnly;
    EXPECT_EQ(voices.TriggerGroup(layers, 2, policy), 0u);
    EXPECT_EQ(Members(voices, held), 1u);
    EXPECT_EQ(voices.ActiveChannelCount(), 8);
    layers[1].sample = nullptr;
    EXPECT_EQ(voices.TriggerGroup(layers, 2), 0u);
    EXPECT_EQ(Members(voices, held), 1u);
    EXPECT_EQ(voices.ActiveChannelCount(), 8);
}

TEST(VoiceGroup, ChokeDoesNotReleaseSiblingLayers) {
    VoiceManager voices;
    voices.Init(48000);
    VoiceTriggerParams layers[2] = {Layer(), Layer()};
    layers[0].choke_group = layers[1].choke_group = 3;
    const auto first = voices.TriggerGroup(layers, 2);
    EXPECT_EQ(Members(voices, first), 2u);
    const auto second = voices.TriggerGroup(layers, 2);
    EXPECT_EQ(Members(voices, first, true), 2u);
    EXPECT_EQ(Members(voices, second), 2u);
}

TEST(VoiceGroup, IdentityReleaseKeepsRepeatedNotesAndOneShotsIndependent) {
    VoiceManager voices;
    voices.Init(48000);
    VoiceTriggerParams layers[2] = {Layer(), Layer()};
    const auto first = voices.TriggerGroup(layers, 2);
    layers[1].one_shot = true;
    const auto second = voices.TriggerGroup(layers, 2);
    voices.ReleaseGroup(first);
    EXPECT_EQ(Members(voices, first, true), 2u);
    EXPECT_EQ(Members(voices, second), 2u);
    voices.Release(60);
    EXPECT_EQ(Members(voices, second, true), 1u);
    EXPECT_EQ(Members(voices, second), 1u);
}

TEST(VoiceGroup, PlannedChokeReclaimsItsWholeGroupBeforeUnrelatedHeldNotes) {
    VoiceManager voices;
    voices.Init(48000);
    auto unrelated = Layer(1);
    uint64_t older[6];
    for (auto& id: older)
        id = voices.TriggerGroup(&unrelated, 1);
    VoiceTriggerParams hats[2] = {Layer(), Layer()};
    hats[0].choke_group = hats[1].choke_group = 3;
    const auto open_hat = voices.TriggerGroup(hats, 2);
    ASSERT_EQ(voices.ActiveVoiceCount(), 8);
    const auto closed_hat = voices.TriggerGroup(hats, 1);
    EXPECT_EQ(voices.ActiveVoiceCount(), 7);
    EXPECT_EQ(Members(voices, open_hat), 0u);
    EXPECT_EQ(Members(voices, closed_hat), 1u);
    for (const auto id: older)
        EXPECT_EQ(Members(voices, id), 1u);
}

TEST(VoiceGroup, PartialLayerCompletionKeepsRemainingReservationsGrouped) {
    VoiceManager voices;
    voices.Init(48000);
    VoiceTriggerParams layers[2] = {Layer(), Layer()};
    layers[0].loop = false;
    layers[0].sample_frames = 2;
    layers[0].release_s = 0;
    const auto old = voices.TriggerGroup(layers, 2);
    float left[48], right[48];
    voices.Render(left, right, 48);
    ASSERT_EQ(voices.ActiveVoiceCount(), 1);
    EXPECT_EQ(Members(voices, old), 1u);
    auto other = Layer(1);
    for (int i = 0; i < 7; ++i)
        voices.Trigger(other);
    voices.Trigger(other);
    EXPECT_EQ(Members(voices, old), 0u);
    EXPECT_EQ(voices.ActiveVoiceCount(), 8);
}

TEST(VoiceGroup, LocalCapsCountNotesAndRetirementCannotReleaseReplacement) {
    VoiceManager voices;
    voices.Init(48000);
    VoiceTriggerParams layers[2] = {Layer(), Layer()};
    Allocation::Policy mono;
    mono.mode = Allocation::PlayMode::Mono;
    const auto old = voices.TriggerGroup(layers, 2, mono);
    const auto replacement = voices.TriggerGroup(layers, 2, mono);
    EXPECT_EQ(Members(voices, old), 0u);
    EXPECT_EQ(Members(voices, replacement), 2u);
    voices.StopTrack(0);
    const auto rebound = voices.TriggerGroup(layers, 2, mono);
    voices.ReleaseGroup(replacement);
    EXPECT_EQ(Members(voices, rebound), 2u);
    voices.StopAll();
    const auto after_stop = voices.TriggerGroup(layers, 2, mono);
    EXPECT_NE(after_stop, rebound);
    voices.ReleaseGroup(rebound);
    EXPECT_EQ(Members(voices, after_stop), 2u);
}

TEST(VoiceGroup, RejectsMixedIdentityAndOverBudgetNotes) {
    VoiceManager voices;
    voices.Init(48000);
    VoiceTriggerParams layers[5] = {
        Layer(0, true), Layer(0, true), Layer(0, true), Layer(0, true), Layer(0, true)};
    EXPECT_EQ(voices.TriggerGroup(layers, 5), 0u);
    layers[1].track = 1;
    EXPECT_EQ(voices.TriggerGroup(layers, 2), 0u);
    layers[1].track = 0;
    layers[1].trigger_note = 61;
    EXPECT_EQ(voices.TriggerGroup(layers, 2), 0u);
    layers[1].trigger_note = 60;
    layers[1].start_offset_frames = 7;
    EXPECT_EQ(voices.TriggerGroup(layers, 2), 0u);
    EXPECT_EQ(voices.ActiveVoiceCount(), 0);
}

TEST(VoiceGroup, SameFrameBatchMaterializesOnlySurvivingLayers) {
    VoiceManager voices;
    voices.Init(48000);
    unsigned materialized = 0;
    const auto last = voices.TriggerBatch(
        16,
        [](uint16_t request) {
            TriggerDescription note;
            note.track = static_cast<uint8_t>(request);
            note.count = 4;
            return note;
        },
        [&](uint16_t request, uint8_t, VoiceTriggerParams& p) {
            ++materialized;
            p = Layer(static_cast<uint8_t>(request));
            p.start_offset_frames = 17;
        });
    EXPECT_EQ(last, 16u);
    EXPECT_EQ(materialized, 8u);
    EXPECT_EQ(voices.ActiveChannelCount(), 8u);
    for (uint8_t i = 0; i < WAVEX_NUM_VOICE_INSTANCES; ++i) {
        const auto& v = voices.GetVoiceInstance(i);
        EXPECT_GE(v.track, 14);
        EXPECT_EQ(v.start_offset_frames, 17);
        EXPECT_EQ(v.age, 56u + i);
    }
}

TEST(VoiceGroup, BatchMatchesSequentialAdmissionChokesRandomnessAndAudio) {
    // Deterministic differential workload: whole groups, partial chokes,
    // stereo, caps, refusals, release tails and reused slots across batches.
    VoiceManager sequential, batched;
    sequential.Init(48000);
    batched.Init(48000);
    uint32_t random = 71237;
    const auto next = [&]() {
        random ^= random << 13;
        random ^= random >> 17;
        random ^= random << 5;
        return random;
    };
    for (auto& sample: pcm)
        sample = static_cast<int16_t>(next() & 0x7fff);
    for (unsigned round = 0; round < 100; ++round) {
        SCOPED_TRACE(round);
        VoiceTriggerParams notes[16][4];
        TriggerDescription descriptions[16];
        uint64_t expected_id = 0;
        for (uint8_t n = 0; n < 16; ++n) {
            auto& description = descriptions[n];
            description.track = static_cast<uint8_t>(next() % 4);
            description.count = static_cast<uint8_t>(1 + next() % 4);
            description.policy.limit = static_cast<uint8_t>(next() % 9);
            description.policy.mode = static_cast<Allocation::PlayMode>(next() % 2);
            description.policy.steal = static_cast<Allocation::StealFrom>(next() % 3);
            for (uint8_t i = 0; i < description.count; ++i) {
                auto& p = notes[n][i];
                p = Layer(description.track, next() % 2);
                p.choke_group = static_cast<uint8_t>(next() % 4);
                // Mix symmetric groups with one-way SFZ off_by chokes.
                const auto choked_by = static_cast<uint8_t>(next() % 5);
                p.choked_by = choked_by == 4 ? kChokedByOwnGroup : choked_by;
                p.one_shot = next() % 2;
                p.start_offset_frames = 13;
                p.lfo[0].wave = 4;  // sample and hold
                description.layers[i] = {
                    p.channels, p.choke_group, ResolveChokedBy(p.choke_group, p.choked_by)};
            }
            const auto id =
                sequential.TriggerGroup(notes[n], description.count, description.policy);
            if (id)
                expected_id = id;
        }
        const auto actual_id = batched.TriggerBatch(
            16,
            [&](uint16_t n) { return descriptions[n]; },
            [&](uint16_t n, uint8_t layer, VoiceTriggerParams& p) { p = notes[n][layer]; });
        ASSERT_EQ(actual_id, expected_id);
        for (uint8_t i = 0; i < WAVEX_NUM_VOICE_INSTANCES; ++i) {
            const auto& a = sequential.GetVoiceInstance(i);
            const auto& b = batched.GetVoiceInstance(i);
            ASSERT_EQ(a.IsFree(), b.IsFree());
            if (a.IsFree())
                continue;
            EXPECT_EQ(a.group_id, b.group_id);
            EXPECT_EQ(a.age, b.age);
            EXPECT_EQ(a.track, b.track);
            EXPECT_EQ(a.render_channels, b.render_channels);
            EXPECT_EQ(a.choked_by, b.choked_by);
            EXPECT_EQ(a.envelope.IsReleasing(), b.envelope.IsReleasing());
            EXPECT_FLOAT_EQ(a.mod_random, b.mod_random);
        }
        float expected_l[48], expected_r[48], actual_l[48], actual_r[48];
        sequential.TickModulation({}, {}, 48);
        batched.TickModulation({}, {}, 48);
        sequential.Render(expected_l, expected_r, 48);
        batched.Render(actual_l, actual_r, 48);
        for (unsigned i = 0; i < 48; ++i) {
            EXPECT_FLOAT_EQ(expected_l[i], actual_l[i]);
            EXPECT_FLOAT_EQ(expected_r[i], actual_r[i]);
        }
        if (round % 3 == 0) {
            sequential.ReleaseGroup(expected_id);
            batched.ReleaseGroup(actual_id);
        }
    }
    for (auto& sample: pcm)
        sample = 0;
}

TEST(VoiceGroup, SequenceGateReleasesAtExactFrameIncludingOneShotAndLeavesLiveKeys) {
    VoiceManager voices;
    voices.Init(48000);
    auto p = Layer();
    p.sequence_lane = 0;
    p.sequence_gate_tick = 1;
    p.one_shot = true;
    p.release_s = 1;
    const auto seq = voices.TriggerGroup(&p, 1);
    auto live = Layer();
    const auto held = voices.TriggerGroup(&live, 1);
    voices.PrepareSequenceGates(
        240, 48, [](double tick) { return static_cast<uint64_t>(tick * 250); });
    float l[48], r[48];
    voices.Render(l, r, 10);
    EXPECT_EQ(Members(voices, seq), 1u);
    // Fresh block preparation expresses the same deadline at its new offset.
    voices.PrepareSequenceGates(
        250, 48, [](double tick) { return static_cast<uint64_t>(tick * 250); });
    voices.Render(l, r, 1);
    EXPECT_EQ(Members(voices, seq, true), 1u);
    EXPECT_EQ(Members(voices, held), 1u);
    voices.EndSequence();
    voices.Render(l, r, 1);
    EXPECT_EQ(Members(voices, held), 1u);
}
TEST(VoiceGroup, PatternChangeEndsOnlyHeldSequenceVoices) {
    VoiceManager voices;
    voices.Init(48000);
    auto hold = Layer();
    hold.release_s = 1;
    hold.sequence_lane = 0;
    const auto held = voices.TriggerGroup(&hold, 1);
    auto gated = Layer();
    gated.release_s = 1;
    gated.sequence_lane = 1;
    gated.sequence_gate_tick = 24;
    const auto ringing = voices.TriggerGroup(&gated, 1);
    auto key = Layer();
    const auto live = voices.TriggerGroup(&key, 1);
    float l[48], r[48];
    voices.Render(l, r, 1);
    voices.EndSequence(0xffff, 0, true);
    voices.Render(l, r, 1);
    EXPECT_EQ(Members(voices, held, true), 1u);
    EXPECT_EQ(Members(voices, ringing), 1u);
    EXPECT_EQ(Members(voices, live), 1u);
    // The gated voice still releases at its own tick.
    voices.PrepareSequenceGates(
        6000, 48, [](double tick) { return static_cast<uint64_t>(tick * 250); });
    voices.Render(l, r, 1);
    EXPECT_EQ(Members(voices, ringing, true), 1u);
    // Stop still cuts everything sequenced.
    auto again = Layer();
    again.release_s = 1;
    again.sequence_lane = 2;
    again.sequence_gate_tick = 1000;
    const auto late = voices.TriggerGroup(&again, 1);
    voices.Render(l, r, 1);
    EXPECT_EQ(Members(voices, late), 1u);
    voices.EndSequence();
    voices.Render(l, r, 1);
    EXPECT_EQ(Members(voices, late, true), 1u);
    EXPECT_EQ(Members(voices, live), 1u);
}
TEST(VoiceGroup, StolenSequenceDeadlineCannotReleaseReusedLiveSlot) {
    VoiceManager voices;
    voices.Init(48000);
    auto p = Layer();
    p.sequence_lane = 0;
    p.sequence_gate_tick = 1;
    const auto old = voices.TriggerGroup(&p, 1);
    auto live = Layer();
    uint64_t newest = 0;
    for (int i = 0; i < 8; ++i)
        newest = voices.TriggerGroup(&live, 1);
    EXPECT_EQ(Members(voices, old), 0u);
    voices.EndSequenceLane(0, 0, 0);
    voices.PrepareSequenceGates(250, 48, [](double t) { return static_cast<uint64_t>(250 * t); });
    float l[48], r[48];
    voices.Render(l, r, 48);
    EXPECT_EQ(Members(voices, newest), 1u);
}
TEST(VoiceGroup, HeldLaneRetriggerEndsOnlyItsOldGroupAndTempoReanchorsGate) {
    VoiceManager voices;
    voices.Init(48000);
    auto hold = Layer();
    hold.release_s = 1;
    hold.sequence_lane = 0;
    const auto old = voices.TriggerGroup(&hold, 1);
    float warm_l[1], warm_r[1];
    voices.Render(warm_l, warm_r, 1);
    voices.EndSequenceLane(0, 0, 0);
    auto fresh = hold;
    fresh.sequence_gate_tick = 24;
    const auto next = voices.TriggerGroup(&fresh, 1);
    float l[48], r[48];
    voices.Render(l, r, 48);
    EXPECT_EQ(Members(voices, old, true), 1u);
    EXPECT_EQ(Members(voices, next), 1u);
    voices.PrepareSequenceGates(
        3590, 48, [](double tick) { return static_cast<uint64_t>(1200 + (tick - 12) * 200); });
    voices.Render(l, r, 48);
    EXPECT_EQ(Members(voices, next, true), 1u);
}

TEST(VoiceGroup, BatchCachedGroupsMatchFreshGroupingAfterRejectionsAndExplicitWrites) {
    NoteTriggerBatch cached;
    uint32_t random = 842933;
    const auto next = [&]() {
        random ^= random << 13;
        random ^= random >> 17;
        random ^= random << 5;
        return random;
    };
    for (uint16_t request = 0; request < 12000; ++request) {
        SCOPED_TRACE(request);
        if (request % 11 == 0) {
            const auto index = next() % WAVEX_NUM_VOICE_INSTANCES;
            auto slot = cached.Slots()[index];
            if (request % 33 == 0)
                slot = {};
            else if (request % 33 == 11)
                slot.owner.binding = 1 + next() % 4;
            else {
                slot.releasing = !slot.releasing;
                if (slot.id)
                    slot.channels = 3 - slot.channels;
            }
            ASSERT_TRUE(cached.SetSlot(index, slot));
        }
        NoteTriggerBatch fresh;
        for (size_t i = 0; i < cached.Slots().size(); ++i)
            ASSERT_TRUE(fresh.SetSlot(i, cached.Slots()[i]));
        TriggerDescription note;
        note.track = next() % 16;
        note.count = next() % 6;
        note.policy.limit = next() % 9;
        note.policy.mode = static_cast<Allocation::PlayMode>(next() % 2);
        note.policy.steal = static_cast<Allocation::StealFrom>(next() % 3);
        for (size_t i = 0; i < note.count; ++i)
            note.layers[i] = {static_cast<uint8_t>(1 + next() % 2),
                              static_cast<uint8_t>(next() % 4)};
        const uint32_t binding = next() % 5;
        const auto a = cached.Admit(note, binding, request + 1, request);
        const auto b = fresh.Admit(note, binding, request + 1, request);
        ASSERT_EQ(a.result, b.result);
        ASSERT_EQ(a.victims, b.victims);
        ASSERT_EQ(a.retire_slots, b.retire_slots);
        ASSERT_EQ(a.new_slots, b.new_slots);
        for (size_t i = 0; i < cached.Slots().size(); ++i) {
            const auto& x = cached.Slots()[i];
            const auto& y = fresh.Slots()[i];
            ASSERT_EQ(x.id, y.id);
            ASSERT_EQ(x.owner.binding, y.owner.binding);
            ASSERT_EQ(x.owner.track, y.owner.track);
            ASSERT_EQ(x.request, y.request);
            ASSERT_EQ(x.layer, y.layer);
            ASSERT_EQ(x.channels, y.channels);
            ASSERT_EQ(x.choked_by, y.choked_by);
            ASSERT_EQ(x.releasing, y.releasing);
        }
    }
    EXPECT_FALSE(cached.SetSlot(WAVEX_NUM_VOICE_INSTANCES, {}));
}

TEST(VoiceGroup, DeferredDspMatchesEagerAcrossOrderedEventsAndObservations) {
    for (size_t i = 0; i < 256; ++i)
        pcm[i] = static_cast<int16_t>((i * 193u) % 22001u - 11000);
    VoiceManager eager, deferred;
    eager.Init(48000);
    deferred.Init(48000);
    ModSources global{};
    ModSlotResolver resolver{};
    for (unsigned round = 0; round < 96; ++round) {
        SCOPED_TRACE(round);
        deferred.BeginDeferredDsp();
        uint64_t last = 0;
        for (unsigned event = 0; event < 7; ++event) {
            VoiceTriggerParams layers[4];
            const uint8_t count = static_cast<uint8_t>(1 + (round + event) % 4);
            for (uint8_t layer = 0; layer < count; ++layer) {
                auto& p = layers[layer];
                p = Layer(static_cast<uint8_t>((round + event) % 4), (round + event) % 3 == 0);
                p.note = static_cast<uint8_t>(48 + (round + event + layer) % 29);
                p.trigger_note = static_cast<uint8_t>(48 + (round + event) % 29);
                p.choke_group = static_cast<uint8_t>(event % 3);
                p.one_shot = event % 4 == 0;
                p.start_offset_frames = static_cast<uint16_t>(event % 8);
                p.filter_topology = round % 2 ? FilterTopology::Ladder : FilterTopology::WaveXSvf;
                p.filter_mode = static_cast<SvfFilter::Mode>((round + event) % 4);
                p.filter_cutoff_hz = 700.f + 173.f * event;
                p.filter_resonance = .31f;
                p.filter_config.drive = .2f;
                p.attack_s = .002f;
                p.loop_end = 64;
                p.loop_crossfade_ms = 1;
                p.sample_rate_hz = 44100;
                for (uint8_t i = 0; i < 2; ++i) {
                    p.lfo[i].wave = static_cast<uint8_t>((round + i) % 5);
                    p.lfo[i].retrigger = event % 2;
                    p.lfo[i].pitch_follow = 1;
                    p.lfo[i].sync_div = event % 3 == 0 ? 3 : 0;
                    p.lfo[i].rate_hz = 2.31f + event;
                    p.lfo[i].delay_s = .0001f;
                    p.lfo[i].fade_s = .004f;
                }
            }
            Allocation::Policy policy;
            policy.steal = static_cast<Allocation::StealFrom>(event % 3);
            policy.mode = event % 2 ? Allocation::PlayMode::Mono : Allocation::PlayMode::Poly;
            uint64_t a, b;
            if (event % 2) {
                TriggerDescription description;
                description.track = layers[0].track;
                description.count = count;
                description.policy = policy;
                for (uint8_t layer = 0; layer < count; ++layer)
                    description.layers[layer] = {
                        static_cast<uint8_t>(layers[layer].channels == 2 ? 2 : 1),
                        layers[layer].choke_group,
                        ResolveChokedBy(layers[layer].choke_group, layers[layer].choked_by)};
                const auto describe = [&](uint16_t) { return description; };
                const auto materialize = [&](uint16_t, uint8_t layer, VoiceTriggerParams& out) {
                    out = layers[layer];
                };
                a = eager.TriggerBatch(3, describe, materialize);
                b = deferred.TriggerBatch(3, describe, materialize);
            } else {
                a = eager.TriggerGroup(layers, count, policy);
                b = deferred.TriggerGroup(layers, count, policy);
            }
            ASSERT_EQ(a, b);
            if (event % 3 == 1) {
                eager.ReleaseGroup(last);
                deferred.ReleaseGroup(last);
            }
            if (event == 2) {
                eager.Choke(1, .003f);
                deferred.Choke(1, .003f);
                eager.SetTempo(93.f + round);
                deferred.SetTempo(93.f + round);
            }
            if (event == 3 && round % 3 == 0) {
                VoiceLiveParams live;
                live.track = layers[0].track;
                live.filter_cutoff_hz = 1777;
                const PreparedVoiceLiveParams prepared(live);
                eager.ApplyLiveParams(prepared);
                deferred.ApplyLiveParams(prepared);
            }
            if (event == 4 && round % 3 == 1) {
                const VoiceManager& observed = deferred;
                for (uint8_t i = 0; i < WAVEX_NUM_VOICE_INSTANCES; ++i)
                    if (!eager.GetVoiceInstance(i).IsFree()) {
                        EXPECT_EQ(observed.GetVoiceInstance(i).sample,
                                  eager.GetVoiceInstance(i).sample);
                        EXPECT_EQ(observed.GetVoiceInstance(i).lfo[0].Phase(),
                                  eager.GetVoiceInstance(i).lfo[0].Phase());
                    }
            }
            if (event == 6) {
                eager.ReleaseGroupAt(last, 5);
                deferred.ReleaseGroupAt(last, 5);
            }
            if (event == 5 && round % 5 == 0) {
                eager.StopTrack(layers[0].track);
                deferred.StopTrack(layers[0].track);
            }
            for (auto& p: layers) {
                p.sample = nullptr;
                p.lfo[0].rate_hz = 999;
            }
            last = a;
        }
        if (round % 7 == 0) {
            eager.StopAll();
            deferred.StopAll();
        }
        deferred.EndDeferredDsp();
        for (unsigned block = 0; block < 8; ++block) {
            for (const auto frames: {13u, 7u, 28u}) {
                eager.TickModulation(resolver, global, frames);
                deferred.TickModulation(resolver, global, frames);
                float al[48]{}, ar[48]{}, bl[48]{}, br[48]{};
                eager.RenderAdd(al, ar, frames);
                deferred.RenderAdd(bl, br, frames);
                for (size_t i = 0; i < frames; ++i) {
                    ASSERT_EQ(al[i], bl[i]);
                    ASSERT_EQ(ar[i], br[i]);
                }
                ASSERT_EQ(eager.ActiveVoiceCount(), deferred.ActiveVoiceCount());
                for (uint8_t i = 0; i < WAVEX_NUM_VOICE_INSTANCES; ++i) {
                    const auto& x = eager.GetVoiceInstance(i);
                    const auto& y = deferred.GetVoiceInstance(i);
                    ASSERT_EQ(x.state, y.state);
                    if (x.IsFree())
                        continue;
                    ASSERT_EQ(x.group_id, y.group_id);
                    ASSERT_EQ(x.mod_random, y.mod_random);
                    ASSERT_EQ(x.phase.Frame(), y.phase.Frame());
                    ASSERT_EQ(x.envelope.IsReleasing(), y.envelope.IsReleasing());
                    for (uint8_t lfo = 0; lfo < 2; ++lfo) {
                        ASSERT_EQ(x.lfo[lfo].Phase(), y.lfo[lfo].Phase());
                        ASSERT_EQ(x.lfo[lfo].Value(), y.lfo[lfo].Value());
                    }
                }
            }
        }
    }
}

TEST(VoiceGroup, DeferredDspFlushesForRenderAndInitClearsPendingState) {
    VoiceManager eager, deferred;
    eager.Init(48000);
    deferred.Init(48000);
    auto params = Layer();
    deferred.BeginDeferredDsp();
    eager.Trigger(params);
    deferred.Trigger(params);
    params.sample = nullptr;  // pending state must own its parameters
    float al[48]{}, ar[48]{}, bl[48]{}, br[48]{};
    eager.Render(al, ar, 48);
    deferred.Render(bl, br, 48);
    for (size_t i = 0; i < 48; ++i) {
        EXPECT_EQ(al[i], bl[i]);
        EXPECT_EQ(ar[i], br[i]);
    }
    deferred.Trigger(Layer());
    deferred.Init(48000);
    deferred.EndDeferredDsp();
    EXPECT_EQ(deferred.ActiveVoiceCount(), 0);
    deferred.Trigger(Layer());
    EXPECT_EQ(deferred.GetVoiceInstance(0).sample, pcm);
}

// A hard stop (Track rebind, sample retirement) must zero the envelopes: a
// later note that reuses the voice is a fresh attack from silence, not an
// instant jump to the level the cut-off note had reached.
TEST(VoiceGroup, HardStopZeroesEveryEnvelope) {
    VoiceManager voices;
    voices.Init(48000);
    auto loud = Layer(0);
    const auto id = voices.TriggerGroup(&loud, 1);
    ASSERT_NE(id, 0u);
    float l[64]{}, r[64]{};
    voices.Render(l, r, 64);
    bool sounding = false;
    for (uint8_t i = 0; i < WAVEX_NUM_VOICE_INSTANCES; ++i)
        sounding = sounding || voices.GetVoiceInstance(i).envelope.Level() > 0.5f;
    ASSERT_TRUE(sounding);
    voices.StopTrack(0);
    for (uint8_t i = 0; i < WAVEX_NUM_VOICE_INSTANCES; ++i) {
        const auto& v = voices.GetVoiceInstance(i);
        EXPECT_TRUE(v.IsFree());
        EXPECT_EQ(v.envelope.Level(), 0.0f);
        EXPECT_EQ(v.env2.Level(), 0.0f);
        EXPECT_EQ(v.env3.Level(), 0.0f);
    }
}
