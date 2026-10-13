#include "ui/map_assignment_model.h"

#include <gtest/gtest.h>
using wavex_ui::MapAssignmentModel;
TEST(MapAssignmentModel, OrderedSelectionBoundsAndConfirmedProgress) {
    MapAssignmentModel m;
    EXPECT_FALSE(m.Toggle(0));
    ASSERT_TRUE(m.Toggle(90));
    ASSERT_TRUE(m.Toggle(4));
    ASSERT_TRUE(m.Toggle(90));
    ASSERT_TRUE(m.Toggle(90));
    EXPECT_EQ(m.Order(4), 1);
    EXPECT_EQ(m.Order(90), 2);
    EXPECT_FALSE(m.Start(15, 16, 8));
    ASSERT_TRUE(m.Start(14, 16, 8));
    EXPECT_TRUE(m.Ready(8));
    EXPECT_EQ(m.Destination(), 14);
    EXPECT_EQ(m.Sample(), 4);
    m.Sent(101);
    EXPECT_FALSE(m.Toggle(7));
    EXPECT_FALSE(m.Ready(8));
    EXPECT_FALSE(m.Accept(100, 9, 0));
    ASSERT_TRUE(m.Accept(101, 9, 0));
    EXPECT_EQ(m.Done(), 1);
    EXPECT_EQ(m.Destination(), 15);
    EXPECT_FALSE(m.Ready(10));
    EXPECT_TRUE(m.Ready(9));
    m.Sent(102);
    EXPECT_TRUE(m.Accept(102, 10, 0));
    EXPECT_EQ(m.Status(), MapAssignmentModel::State::Done);
}
TEST(MapAssignmentModel, FailureNeverAdvancesOrReplaysUnknownMutation) {
    MapAssignmentModel m;
    ASSERT_TRUE(m.Toggle(7));
    ASSERT_TRUE(m.Start(0, 32, 1));
    m.Sent(22);
    ASSERT_TRUE(m.Accept(22, 1, 3));
    EXPECT_EQ(m.Done(), 0);
    EXPECT_FALSE(m.Ready(1));
    EXPECT_FALSE(m.Accept(22, 2, 0));
}
TEST(MapAssignmentModel, SpreadCoversAllKeysWithoutOverlapsOrGaps) {
    MapAssignmentModel m;
    for (uint16_t i = 1; i <= 32; ++i)
        ASSERT_TRUE(m.Toggle(i));
    EXPECT_FALSE(m.Toggle(33));
    ASSERT_TRUE(m.Start(0, 32, 1));
    unsigned next = 0;
    for (uint32_t i = 0; i < 32; ++i) {
        const auto z = m.SpreadZone();
        EXPECT_EQ(z.key_lo, next);
        EXPECT_LE(z.key_lo, z.root_note);
        EXPECT_GE(z.key_hi, z.root_note);
        EXPECT_TRUE(WaveX::Protocol::IsValidKeyZoneRange(z));
        next = z.key_hi + 1u;
        m.Sent(i + 1);
        ASSERT_TRUE(m.Accept(i + 1, i + 2, 0));
    }
    EXPECT_EQ(next, 128u);
}
TEST(MapAssignmentModel, StopAccountsForTheInFlightEditWithoutSendingTheNext) {
    MapAssignmentModel m;
    ASSERT_TRUE(m.Toggle(1));
    ASSERT_TRUE(m.Toggle(2));
    ASSERT_TRUE(m.Start(0, 16, 1));
    m.Sent(10);
    m.Stop();
    EXPECT_TRUE(m.Active());
    ASSERT_TRUE(m.Accept(10, 2, 0));
    EXPECT_EQ(m.Done(), 1);
    EXPECT_EQ(m.Status(), MapAssignmentModel::State::Stopped);
    EXPECT_FALSE(m.Ready(2));
}

TEST(MapAssignmentModel, SingleSampleSpreadCoversEveryKeyAtC4) {
    wavex_ui::MapAssignmentModel model;
    ASSERT_TRUE(model.Toggle(7));
    ASSERT_TRUE(model.Start(0, 32, 1));
    const auto zone = model.SpreadZone();
    EXPECT_EQ(zone.sample_id, 7);
    EXPECT_EQ(zone.key_lo, 0);
    EXPECT_EQ(zone.key_hi, 127);
    EXPECT_EQ(zone.root_note, 60);
}
