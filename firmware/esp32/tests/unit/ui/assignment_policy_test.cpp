#include "ui/assignment_policy.h"

#include <gtest/gtest.h>
using namespace wavex_ui;
using namespace WaveX::Protocol;
TEST(AssignmentPolicy, UnknownAndLoadingNeverAuthorizeReplacement) {
    AssignmentPolicy policy;
    EXPECT_EQ(policy.Decide(0, 12, nullptr), AssignmentPolicy::Decision::Unknown);
    TrackBindingMessage loading(0, TRACK_BINDING_LOADING);
    EXPECT_EQ(policy.Decide(0, 12, &loading), AssignmentPolicy::Decision::Loading);
    TrackBindingMessage empty(0, TRACK_BINDING_EMPTY);
    EXPECT_EQ(policy.Decide(0, 12, &empty), AssignmentPolicy::Decision::Ready);
    TrackBindingMessage sample(0, TRACK_BINDING_SAMPLE, 12);
    EXPECT_EQ(policy.Decide(0, 12, &sample), AssignmentPolicy::Decision::Ready);
}
TEST(AssignmentPolicy, ConsentBelongsToSampleTrackAndCompleteDisplayedBinding) {
    AssignmentPolicy policy;
    TrackBindingMessage binding(0, TRACK_BINDING_SAMPLE, 4);
    EXPECT_EQ(policy.Decide(0, 12, &binding), AssignmentPolicy::Decision::Confirm);
    binding.sample_id = 5;
    EXPECT_EQ(policy.Decide(0, 12, &binding), AssignmentPolicy::Decision::Confirm);
    EXPECT_EQ(policy.Decide(0, 13, &binding), AssignmentPolicy::Decision::Confirm);
    EXPECT_EQ(policy.Decide(0, 13, &binding), AssignmentPolicy::Decision::Ready);
    policy.Cancel();
    EXPECT_EQ(policy.Decide(0, 13, &binding), AssignmentPolicy::Decision::Confirm);
    policy.Decide(0, 13, nullptr);
    EXPECT_EQ(policy.Decide(0, 13, &binding), AssignmentPolicy::Decision::Confirm);
    binding.state = TRACK_BINDING_PATCH;
    std::strcpy(binding.name, "Piano");
    EXPECT_EQ(policy.Decide(0, 13, &binding), AssignmentPolicy::Decision::Confirm);
    std::strcpy(binding.name, "Bass");
    EXPECT_EQ(policy.Decide(0, 13, &binding), AssignmentPolicy::Decision::Confirm);
    binding.track = 1;
    EXPECT_EQ(policy.Decide(1, 13, &binding), AssignmentPolicy::Decision::Confirm);
}
TEST(AssignmentPolicy, PickerChecksPresentedBindingAgainAtConfirmation) {
    AssignmentPolicy policy;
    TrackBindingMessage binding(4, TRACK_BINDING_PATCH);
    std::strcpy(binding.name, "Piano");
    policy.Present(4, 0, &binding);
    EXPECT_TRUE(policy.Matches(4, 0, &binding));
    std::strcpy(binding.name, "Bass");
    EXPECT_FALSE(policy.Matches(4, 0, &binding));
    EXPECT_FALSE(policy.Matches(4, 0, nullptr));
    policy.Cancel();
    EXPECT_FALSE(policy.Matches(4, 0, &binding));
}
