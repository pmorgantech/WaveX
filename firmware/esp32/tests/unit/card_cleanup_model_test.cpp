#include "ui/card_cleanup_model.h"

#include <gtest/gtest.h>
using namespace WaveX::Protocol;
namespace {
CardCleanupStateMessage Reply(uint32_t id,
                              uint8_t state,
                              uint32_t token = 0,
                              uint32_t completed = 0,
                              uint8_t error = CARD_OK) {
    CardCleanupStateMessage m{};
    m.request_id = id;
    m.token = token;
    m.completed_request_id = completed;
    m.state = state;
    m.error = error;
    m.mounted = 1;
    return m;
}
}  // namespace
TEST(CardCleanupModel, OnlyThisPagesScanArmsAConfirm) {
    wavex_ui::CardCleanupModel model;
    EXPECT_FALSE(IsValidCardCleanupOp(model.Request(CLEANUP_CONFIRM, 1)));
    // A confirmation another visit left, read by a GET, authorizes nothing.
    model.Request(CLEANUP_GET, 2);
    ASSERT_TRUE(model.Accept(Reply(2, CLEANUP_CONFIRMATION, 99, 99)));
    EXPECT_FALSE(model.CanConfirm());
    EXPECT_FALSE(model.Ours());
    model.Request(CLEANUP_SCAN, 3);
    EXPECT_TRUE(model.Busy());
    EXPECT_FALSE(model.Accept(Reply(2, CLEANUP_SCANNING)));  // a stale id
    ASSERT_TRUE(model.Accept(Reply(3, CLEANUP_SCANNING, 0, 99)));
    EXPECT_TRUE(model.Ours());
    EXPECT_FALSE(model.CanConfirm());
    // The scan finishes between polls: the GET reply carries its token.
    model.Request(CLEANUP_GET, 4);
    ASSERT_TRUE(model.Accept(Reply(4, CLEANUP_CONFIRMATION, 3, 3)));
    EXPECT_TRUE(model.CanConfirm());
    const auto confirm = model.Request(CLEANUP_CONFIRM, 5);
    EXPECT_TRUE(IsValidCardCleanupOp(confirm));
    EXPECT_EQ(confirm.token, 3u);
    EXPECT_FALSE(model.CanConfirm());
    EXPECT_FALSE(IsValidCardCleanupOp(model.Request(CLEANUP_CONFIRM, 6)));
}
TEST(CardCleanupModel, ConfirmedWalkIsOursUntilItsResult) {
    wavex_ui::CardCleanupModel model;
    model.Request(CLEANUP_SCAN, 1);
    ASSERT_TRUE(model.Accept(Reply(1, CLEANUP_CONFIRMATION, 1, 1)));
    model.Request(CLEANUP_CONFIRM, 2);
    EXPECT_FALSE(model.UnknownResult());  // still pending
    ASSERT_TRUE(model.Accept(Reply(2, CLEANUP_CLEANING, 0, 1)));
    EXPECT_TRUE(model.Ours());
    EXPECT_TRUE(model.Busy());
    EXPECT_FALSE(model.Armed());
    EXPECT_FALSE(model.UnknownResult());
    model.Request(CLEANUP_GET, 3);
    ASSERT_TRUE(model.Accept(Reply(3, CLEANUP_DONE, 0, 2)));
    EXPECT_TRUE(model.Ours());
    EXPECT_TRUE(model.Confirmed());
    EXPECT_FALSE(model.Busy());
    EXPECT_FALSE(model.UnknownResult());
}
TEST(CardCleanupModel, EmptyScanAndRebootAndCancel) {
    wavex_ui::CardCleanupModel model;
    model.Request(CLEANUP_SCAN, 1);
    ASSERT_TRUE(model.Accept(Reply(1, CLEANUP_DONE, 0, 1)));  // nothing found
    EXPECT_TRUE(model.Ours());
    EXPECT_FALSE(model.Confirmed());
    EXPECT_FALSE(model.Armed());
    // A Daisy that restarted mid-delete no longer knows the CONFIRM.
    model.Request(CLEANUP_SCAN, 2);
    ASSERT_TRUE(model.Accept(Reply(2, CLEANUP_CONFIRMATION, 2, 2)));
    model.Request(CLEANUP_CONFIRM, 3);
    model.Request(CLEANUP_GET, 4);
    ASSERT_TRUE(model.Accept(Reply(4, CLEANUP_IDLE)));
    EXPECT_TRUE(model.UnknownResult());
    // Cancel disarms and forgets this page's walk.
    model.Request(CLEANUP_SCAN, 5);
    model.Request(CLEANUP_CANCEL, 6);
    EXPECT_FALSE(model.Armed());
    ASSERT_TRUE(model.Accept(Reply(6, CLEANUP_IDLE)));
    EXPECT_FALSE(model.Ours());
    EXPECT_FALSE(model.CanConfirm());
}
TEST(CardCleanupModel, ExpiredOrForgottenConfirmationDisarms) {
    wavex_ui::CardCleanupModel model;
    model.Request(CLEANUP_SCAN, 1);
    ASSERT_TRUE(model.Accept(Reply(1, CLEANUP_CONFIRMATION, 1, 1)));
    ASSERT_TRUE(model.Armed());
    model.Request(CLEANUP_GET, 2);
    ASSERT_TRUE(model.Accept(Reply(2, CLEANUP_IDLE)));  // expired, or the Daisy restarted
    EXPECT_FALSE(model.Armed());
    EXPECT_FALSE(model.CanConfirm());
}
TEST(CardCleanupModel, SendFailureDisarms) {
    wavex_ui::CardCleanupModel model;
    model.Request(CLEANUP_SCAN, 1);
    model.SendFailed();
    EXPECT_FALSE(model.Pending());
    EXPECT_FALSE(model.Armed());
    EXPECT_FALSE(model.Ours());
}
