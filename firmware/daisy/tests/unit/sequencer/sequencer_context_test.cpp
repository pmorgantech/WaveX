#include "sequencer/sequencer_context.hpp"

#include <gtest/gtest.h>

#include <memory>
#include <vector>

using WaveX::Sequencer::FeedbackEntry;
using WaveX::Sequencer::FeedbackQueue;
using WaveX::Sequencer::FeedbackType;
using WaveX::Sequencer::PreparedBlock;
using WaveX::Sequencer::PreparedBlockRing;
using WaveX::Sequencer::SequencerContext;

namespace {

constexpr uint16_t kBlock = 48;

// One audio period: the callback renders `block`, then the context runs.
void Period(SequencerContext& context, uint32_t block, bool context_runs = true) {
    context.BlockStart(block);
    context.BlockEnd(block, 1000);
    if (context_runs)
        context.Run();
}

std::unique_ptr<SequencerContext> MakeContext() {
    auto context = std::make_unique<SequencerContext>();
    context->Init(kBlock);
    return context;
}

}  // namespace

TEST(PreparedBlockRingTest, PublishesWholeSlotsInOrderAndRefusesWhenFull) {
    auto ring = std::make_unique<PreparedBlockRing<2>>();
    ring->Init();
    EXPECT_EQ(ring->Front(), nullptr);

    PreparedBlock* first = ring->BeginWrite();
    ASSERT_NE(first, nullptr);
    first->header.start_frame = 48;
    EXPECT_EQ(ring->Front(), nullptr) << "unpublished slot must stay invisible";
    ring->Publish();
    PreparedBlock* second = ring->BeginWrite();
    ASSERT_NE(second, nullptr);
    second->header.start_frame = 96;
    ring->Publish();
    EXPECT_EQ(ring->BeginWrite(), nullptr) << "both slots held by the consumer";

    ASSERT_NE(ring->Front(), nullptr);
    EXPECT_EQ(ring->Front()->header.start_frame, 48u);
    ring->Pop();
    EXPECT_EQ(ring->Front()->header.start_frame, 96u);
    EXPECT_NE(ring->BeginWrite(), nullptr);
    ring->Pop();
    EXPECT_EQ(ring->Front(), nullptr);
}

TEST(FeedbackQueueTest, KeepsOrderAndCountsHighWaterAndOverflow) {
    FeedbackQueue<3> queue;
    queue.Init();
    for (uint32_t i = 0; i < 3; ++i) {
        FeedbackEntry entry;
        entry.type = FeedbackType::LiveInput;
        entry.id = i + 1;
        ASSERT_TRUE(queue.Push(entry));
    }
    FeedbackEntry extra;
    EXPECT_FALSE(queue.Push(extra));
    EXPECT_EQ(queue.HighWater(), 3u);
    EXPECT_EQ(queue.Overflows(), 1u);

    FeedbackEntry out;
    for (uint32_t i = 0; i < 3; ++i) {
        ASSERT_TRUE(queue.Pop(out));
        EXPECT_EQ(out.id, i + 1);
    }
    EXPECT_FALSE(queue.Pop(out));
    queue.ResetCounters();
    EXPECT_EQ(queue.HighWater(), 0u);
    EXPECT_EQ(queue.Overflows(), 0u);
}

TEST(SequencerContextTest, StartsWithoutBlocksThenDeliversEachBlockOnTime) {
    auto context = MakeContext();
    EXPECT_EQ(context->Run(), 0u) << "nothing to prepare before the first callback";

    // First callback: nothing prepared yet, which is startup, not late.
    EXPECT_EQ(context->BlockStart(0), nullptr);
    context->BlockEnd(0, 1000);
    EXPECT_EQ(context->Run(), 1u);

    for (uint32_t block = 1; block < 100; ++block) {
        const PreparedBlock* prepared = context->BlockStart(block);
        ASSERT_NE(prepared, nullptr) << block;
        EXPECT_EQ(prepared->header.start_frame, uint64_t{block} * kBlock);
        EXPECT_EQ(prepared->header.trigger_count, 0u);
        EXPECT_EQ(prepared->header.control_count, 0u);
        context->BlockEnd(block, 1000);
        EXPECT_EQ(context->Run(), 1u);
    }
    const auto counters = context->Snapshot();
    EXPECT_EQ(counters.consumed, 99u);
    EXPECT_EQ(counters.published, 100u);
    EXPECT_EQ(counters.late, 0u);
    EXPECT_EQ(counters.skipped, 0u);
}

TEST(SequencerContextTest, OneMissedRunRendersOneBlockLateAndCatchesUp) {
    auto context = MakeContext();
    for (uint32_t block = 0; block < 10; ++block)
        Period(*context, block);
    Period(*context, 10, false);  // context starved for one period

    // Block 11 was never prepared: rendered without operations, counted late.
    EXPECT_EQ(context->BlockStart(11), nullptr);
    context->BlockEnd(11, 1000);
    // The context prepares the late block 11, then block 12.
    EXPECT_EQ(context->Run(), 2u);

    // Block 12 releases the late slot (its operations would land at offset 0)
    // and gets its own.
    const PreparedBlock* prepared = context->BlockStart(12);
    ASSERT_NE(prepared, nullptr);
    EXPECT_EQ(prepared->header.start_frame, uint64_t{12} * kBlock);
    context->BlockEnd(12, 1000);
    context->Run();

    const auto counters = context->Snapshot();
    EXPECT_EQ(counters.late, 1u);
    EXPECT_EQ(counters.skipped, 0u);
}

TEST(SequencerContextTest, FallingFurtherBehindSkipsBlocksWithoutOperations) {
    auto context = MakeContext();
    for (uint32_t block = 0; block < 5; ++block)
        Period(*context, block);
    for (uint32_t block = 5; block < 9; ++block)
        Period(*context, block, false);
    // Last prepared was block 5; blocks 6..8 rendered without one. The context
    // skips 6 and 7, prepares the just-rendered 8 late and 9 on time.
    EXPECT_EQ(context->Run(), 2u);
    ASSERT_NE(context->BlockStart(9), nullptr);
    context->BlockEnd(9, 1000);

    const auto counters = context->Snapshot();
    EXPECT_EQ(counters.late, 3u);
    EXPECT_EQ(counters.skipped, 2u);
}

TEST(SequencerContextTest, PrepareSeesEveryBlockInOrderAndSkippedOnesWithoutASlot) {
    auto context = MakeContext();
    struct Call {
        bool slot;
        uint64_t frame;
    };
    std::vector<Call> calls;
    const auto prepare = [&](PreparedBlock* slot, uint64_t frame) {
        calls.push_back({slot != nullptr, frame});
        if (slot) {
            EXPECT_EQ(slot->header.start_frame, frame) << "the header arrives with its frame";
            slot->header.trigger_count = 1;
        }
    };
    for (uint32_t block = 0; block < 3; ++block) {
        context->BlockStart(block);
        context->BlockEnd(block, 1000);
        context->Run(prepare);
    }
    for (uint32_t block = 3; block < 6; ++block) {
        context->BlockStart(block);
        context->BlockEnd(block, 1000);
    }
    context->Run(prepare);
    // Blocks 1..3 on time; then 4 is skipped (no slot, still advanced), 5 is
    // prepared late and 6 on time. The sequencer sees every block once.
    ASSERT_EQ(calls.size(), 6u);
    for (size_t i = 0; i < calls.size(); ++i)
        EXPECT_EQ(calls[i].frame, (i + 1) * kBlock) << i;
    EXPECT_TRUE(calls[0].slot && calls[1].slot && calls[2].slot);
    EXPECT_FALSE(calls[3].slot);
    EXPECT_TRUE(calls[4].slot && calls[5].slot);
    const auto* block = context->BlockStart(6);
    ASSERT_NE(block, nullptr);
    EXPECT_EQ(block->header.trigger_count, 1u) << "what prepare wrote is what the callback reads";
}

TEST(SequencerContextTest, PeriodCountsCallbackPlusContextCycles) {
    auto context = MakeContext();
    context->BlockStart(0);
    context->BlockEnd(0, 200000);
    context->Run();
    context->RecordRun(30000);
    context->Run();
    context->RecordRun(5000);
    context->BlockStart(1);  // closes the period that began at block 0
    context->BlockEnd(1, 100000);
    context->RecordRun(1000);
    context->BlockStart(2);

    const auto counters = context->Snapshot();
    EXPECT_EQ(counters.period_cycles_max, 235000u);
    EXPECT_EQ(counters.period_runs_max, 2u);
    EXPECT_EQ(counters.runs, 3u);
    EXPECT_EQ(counters.run_cycles_last, 1000u);
    EXPECT_EQ(counters.run_cycles_max, 30000u);
    EXPECT_EQ(context->CallbackCyclesTotal(), 300000u);
}

TEST(SequencerContextTest, ResetClearsEachWritersCountersAtItsNextEntry) {
    auto context = MakeContext();
    for (uint32_t block = 0; block < 4; ++block) {
        Period(*context, block);
        context->RecordRun(500);
    }
    Period(*context, 4, false);
    context->BlockStart(5);  // late
    context->BlockEnd(5, 1000);
    ASSERT_GT(context->Snapshot().late, 0u);

    context->RequestReset();
    context->Run();
    context->BlockStart(6);
    context->BlockEnd(6, 1000);

    const auto counters = context->Snapshot();
    EXPECT_EQ(counters.late, 0u);
    EXPECT_EQ(counters.runs, 0u);
    EXPECT_EQ(counters.run_cycles_max, 0u);
    EXPECT_EQ(counters.consumed, 1u);
}
