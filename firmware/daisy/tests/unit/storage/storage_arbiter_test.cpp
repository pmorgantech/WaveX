#include "storage/storage_arbiter.hpp"

#include <gtest/gtest.h>

namespace {
using namespace WaveX::Storage;

TEST(StorageArbiterTest, OwnersAreDistinctBitsCoveringTheWholeSet) {
    const Owners owners[] = {kVoicePreview,
                             kRecording,
                             kSampleFile,
                             kSampleProcess,
                             kUsbStorage,
                             kSampleLoad,
                             kBank,
                             kProject,
                             kPatterns,
                             kLoader,
                             kCardFormat,
                             kRecovery,
                             kCardCleanup};
    Owners seen = 0;
    for (const Owners owner: owners) {
        EXPECT_EQ(owner & (owner - 1), 0) << "one bit each";
        EXPECT_EQ(seen & owner, 0) << "no two owners share a bit";
        seen |= owner;
    }
    EXPECT_EQ(seen, kAllOwners);
}

TEST(StorageArbiterTest, BlocksOnlyOnABusyOwnerInTheConflictSet) {
    EXPECT_FALSE(Blocks(0, Conflicts::kExclusive));
    EXPECT_TRUE(Blocks(kCardFormat, Conflicts::kExclusive));
    EXPECT_FALSE(Blocks(kCardFormat, Conflicts::kAnyJob));
    EXPECT_TRUE(Blocks(kCardFormat | kLoader, Conflicts::kAnyJob));
}

// The table reproduces the per-caller lists it replaced; a change to it is a
// behaviour change and belongs in the changelog.
TEST(StorageArbiterTest, SessionsLeaveThemselvesOutOfTheirOwnSets) {
    EXPECT_FALSE(Blocks(kProject, Conflicts::kProject));
    EXPECT_FALSE(Blocks(kBank, Conflicts::kBank));
    EXPECT_FALSE(Blocks(kRecording, Conflicts::kRecording));
    EXPECT_TRUE(Blocks(kCardFormat, Conflicts::kProject));
    EXPECT_TRUE(Blocks(kCardFormat, Conflicts::kBank));
    EXPECT_TRUE(Blocks(kCardFormat, Conflicts::kRecording));
}

TEST(StorageArbiterTest, SequenceAndSceneOpsIgnoreTheAuditionAsBefore) {
    EXPECT_FALSE(Blocks(kVoicePreview | kRecording | kProject, Conflicts::kSequence));
    EXPECT_TRUE(Blocks(kBank, Conflicts::kSequence));
    EXPECT_TRUE(Blocks(kPatterns, Conflicts::kSequence));
    EXPECT_FALSE(Blocks(kVoicePreview | kBank | kProject, Conflicts::kScene));
    EXPECT_TRUE(Blocks(kRecording, Conflicts::kScene));
}

// Recording and Pattern file writes compete for card bandwidth: each blocks the other.
TEST(StorageArbiterTest, RecordingAndPatternFileWritesExcludeEachOther) {
    EXPECT_TRUE(Blocks(kRecording, Conflicts::kPatternFile));
    EXPECT_TRUE(Blocks(kRecording, Conflicts::kProject));  // the Project save
    EXPECT_TRUE(Blocks(kPatterns, Conflicts::kRecording));
    EXPECT_TRUE(Blocks(kProject, Conflicts::kRecording));
}

TEST(StorageArbiterTest, LinkGatedOpsCheckOnlyWhatTheGateLetsThrough) {
    EXPECT_EQ(Conflicts::kPatternFile, kRecording | kSampleLoad | kRecovery | kCardCleanup);
    EXPECT_EQ(Conflicts::kVoiceOp,
              kVoicePreview | kRecording | kSampleLoad | kRecovery | kCardCleanup);
}

// The mount-time recovery pass may move any save's files: every admission waits for it.
TEST(StorageArbiterTest, MountRecoveryBlocksEveryAdmission) {
    for (const Owners set: {Conflicts::kExclusive,
                            Conflicts::kAnyJob,
                            Conflicts::kRecording,
                            Conflicts::kProject,
                            Conflicts::kBank,
                            Conflicts::kSequence,
                            Conflicts::kScene,
                            Conflicts::kPatternFile,
                            Conflicts::kVoiceOp})
        EXPECT_TRUE(Blocks(kRecovery, set)) << set;
}
// Clean up card deletes files any job could hold: every admission but its own waits.
TEST(StorageArbiterTest, CardCleanupBlocksEveryOtherAdmission) {
    for (const Owners set: {Conflicts::kExclusive,
                            Conflicts::kAnyJob,
                            Conflicts::kRecording,
                            Conflicts::kProject,
                            Conflicts::kBank,
                            Conflicts::kSequence,
                            Conflicts::kScene,
                            Conflicts::kPatternFile,
                            Conflicts::kVoiceOp})
        EXPECT_TRUE(Blocks(kCardCleanup, set)) << set;
    EXPECT_FALSE(Blocks(kCardCleanup, Conflicts::kCardCleanup));
    EXPECT_TRUE(Blocks(kCardFormat | kRecovery | kUsbStorage, Conflicts::kCardCleanup));
}
}  // namespace
