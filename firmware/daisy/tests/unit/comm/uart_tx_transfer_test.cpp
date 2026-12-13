#include "comm/uart_tx_transfer.hpp"

#include <gtest/gtest.h>

namespace {
using namespace WaveX::Comm::Uart4Dma;

TEST(UartTxTransfer, OnlyCompletionReleasesAnActiveFrameBeforeDeadline) {
    TxTransfer tx;
    auto no_stop = [] {
        ADD_FAILURE();
        return false;
    };
    EXPECT_EQ(tx.Poll(0, no_stop), TxResult::Idle);
    ASSERT_TRUE(tx.Begin(0, 2058, 2000000));
    // An RX fault may make the UART handle look ready during these polls.
    EXPECT_EQ(tx.Poll(11, no_stop), TxResult::Pending);
    EXPECT_FALSE(tx.Begin(11, 24, 2000000));
    tx.CompleteFromIsr();
    EXPECT_FALSE(tx.Begin(12, 24, 2000000));
    EXPECT_EQ(tx.Poll(30, no_stop), TxResult::Sent);
    EXPECT_EQ(tx.Poll(30, no_stop), TxResult::Idle);
}

TEST(UartTxTransfer, LostCompletionAcrossTickWrapRequiresConfirmedStop) {
    TxTransfer tx;
    unsigned stops = 0;
    auto stop = [&] { return ++stops == 2; };
    ASSERT_TRUE(tx.Begin(UINT32_MAX - 5, 2058, 2000000));
    EXPECT_EQ(tx.Poll(6, stop), TxResult::Pending);
    EXPECT_EQ(stops, 0u);
    EXPECT_EQ(tx.Poll(7, stop), TxResult::Pending);
    EXPECT_EQ(stops, 1u);
    tx.CompleteFromIsr();  // late IRQ during stop
    EXPECT_FALSE(tx.Begin(7, 42, 2000000));
    EXPECT_EQ(tx.Poll(8, stop), TxResult::Failed);
    EXPECT_EQ(stops, 2u);
    ASSERT_TRUE(tx.Begin(8, 42, 2000000));
    EXPECT_EQ(tx.Poll(9, stop), TxResult::Pending);
    tx.CompleteFromIsr();
    EXPECT_EQ(tx.Poll(9, stop), TxResult::Sent);
}

TEST(UartTxTransfer, FailedStartAlsoRequiresStopBeforeRetry) {
    TxTransfer tx;
    ASSERT_TRUE(tx.Begin(1, 500, 2000000));
    tx.StartFailed();
    EXPECT_EQ(tx.Poll(1, [] { return false; }), TxResult::Pending);
    EXPECT_FALSE(tx.Begin(1, 500, 2000000));
    EXPECT_EQ(tx.Poll(2, [] { return true; }), TxResult::Failed);
    EXPECT_TRUE(tx.Begin(2, 500, 2000000));
}
}  // namespace
