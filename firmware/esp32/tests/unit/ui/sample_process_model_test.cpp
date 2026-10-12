#include "ui/sample_process_model.h"

#include <gtest/gtest.h>
using namespace wavex_ui;
using namespace WaveX::Protocol;
namespace {
SampleProcessOpMessage Mutation() {
    SampleProcessOpMessage r;
    r.request_id = 77;
    r.voice = 3;
    r.voice_id = 33;
    r.zone = 5;
    r.sample_id = 123;
    r.revision = 4;
    r.op = SAMPLE_PROCESS_TRIM;
    return r;
}
SampleProcessStatusMessage Status() {
    SampleProcessStatusMessage s;
    s.voice = 3;
    s.voice_id = 33;
    s.zone = 5;
    s.sample_id = 123;
    s.revision = 4;
    return s;
}
}  // namespace
TEST(SampleProcessModel, HealthyGetCannotLeaveLostCommandPendingForever) {
    SampleProcessModel model;
    model.Sent(Mutation(), 100);
    auto s = Status();
    s.completed_request_id = 66;  // retained unrelated completion is no admission evidence
    model.Observe(s, 5000, 4900);
    EXPECT_TRUE(model.Pending());
    model.Check(5100);
    EXPECT_TRUE(model.Unconfirmed());
    model.Observe(s, 5200, 5000);  // a reply to a pre-deadline read cannot reconcile
    EXPECT_TRUE(model.Pending());
    model.Observe(s, 5500, 5300);
    EXPECT_FALSE(model.Pending());
    EXPECT_TRUE(model.Unconfirmed());
}
TEST(SampleProcessModel, SlowPositivelyObservedJobRetainsOwnershipAcrossReconnect) {
    SampleProcessModel model;
    auto r = Mutation();
    model.Sent(r, 100);
    auto s = Status();
    s.busy = 1;
    s.active_request_id = r.request_id;
    model.Observe(s, 200, 150);
    model.Check(60000);  // page absent or link offline; elapsed time is not job completion
    EXPECT_TRUE(model.Pending());
    EXPECT_FALSE(model.Unconfirmed());
    model.Observe(s, 61000, 60500);
    EXPECT_TRUE(model.Pending());
    s.busy = 0;
    s.completed_request_id = r.request_id;
    model.Observe(s, 62000, 61500);
    EXPECT_FALSE(model.Pending());
    EXPECT_FALSE(model.Unconfirmed());
}
TEST(SampleProcessModel, LostReplyCanUseRetainedCompletionWithoutReplayingMutation) {
    SampleProcessModel model;
    model.Sent(Mutation(), UINT32_MAX - 2000);
    model.Check(4000);
    EXPECT_TRUE(model.Unconfirmed());
    auto s = Status();
    s.completed_request_id = 77;
    model.Observe(s, 4100, 4000);
    EXPECT_FALSE(model.Pending());
    EXPECT_FALSE(model.Unconfirmed());
}
TEST(SampleProcessModel, LostActiveCompletionRequiresSubsequentIdleReadAndMatchingTarget) {
    SampleProcessModel model;
    model.Sent(Mutation(), 0);
    auto s = Status();
    s.busy = 1;
    s.active_request_id = 77;
    model.Observe(s, 10, 0);
    s.busy = 0;
    model.Observe(s, 20, 15);
    EXPECT_TRUE(model.Pending());
    s.voice = 4;
    model.Observe(s, 50, 30);
    EXPECT_TRUE(model.Pending());
    s.voice = 3;
    s.voice_id = 34;  // same slot, another Voice
    model.Observe(s, 55, 35);
    EXPECT_TRUE(model.Pending());
    s.voice_id = 33;
    model.Observe(s, 60, 40);
    EXPECT_FALSE(model.Pending());
    EXPECT_TRUE(model.Unconfirmed());
}
