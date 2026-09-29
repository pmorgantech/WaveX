#include "audio/sample_process_session.hpp"

#include <gtest/gtest.h>

#include "fatfs_mock.h"

#include <vector>
using namespace WaveX::AudioEngine;
using namespace WaveX::Protocol;
namespace {
SampleEditBinding binding;
bool Read(uint8_t, uint8_t, uint8_t, SampleEditBinding& out) {
    out = binding;
    return true;
}
bool Replace(SamplePool& pool,
             uint8_t,
             uint8_t,
             uint8_t,
             const SampleEditBinding& expected,
             const Zone& next,
             bool edited) {
    if (binding.revision != expected.revision || binding.epoch != expected.epoch ||
        binding.zone.sample_id != expected.zone.sample_id)
        return false;
    pool.Find(binding.zone.sample_id)->retired = true;
    pool.SetUsedBy(binding.zone.sample_id, 0, false);
    pool.SetUsedBy(next.sample_id, 0, true);
    binding.zone = next;
    ++binding.revision;
    binding.edited = edited;
    return true;
}
struct SampleProcessSessionTest : testing::Test {
    std::vector<uint8_t> arena = std::vector<uint8_t>(4 * 1024 * 1024);
    std::vector<SamplePool::Record> records =
        std::vector<SamplePool::Record>(WAVEX_SAMPLE_POOL_CAPACITY);
    SamplePool pool{records.data()};
    SampleMemMgr memory;
    SampleProcessSession session;
    uint32_t id = 1;
    uint16_t original = 0;
    int16_t* source = nullptr;
    void SetUp() override {
        MockFatFS::Instance().Reset();
        ASSERT_TRUE(memory.init(arena.data(), arena.size(), 4096));
        SamplePool::Record* r;
        ASSERT_EQ(pool.AdmitTransient(&r), SamplePool::Admit::Ok);
        wxsamp_t h{};
        void* pcm = nullptr;
        ASSERT_TRUE(memory.alloc(4096, &h));
        ASSERT_TRUE(memory.ptr(h, &pcm));
        source = static_cast<int16_t*>(pcm);
        for (unsigned i = 0; i < 2048; ++i)
            source[i] = (i % 2) ? -1000 : 500;
        ResidentSampleInfo info{r->sample_id, 4096, 48000, 1024, 2, 16};
        FillLoadedSample(r->payload, r->sample_id, "/original.wav", info, h);
        original = r->sample_id;
        pool.SetUsedBy(original, 0, true);
        pool.SetUsedBy(original, 1, true);
        binding = {};
        binding.revision = 1;
        binding.epoch = 1;
        binding.zone.sample_id = original;
        binding.zone.in_use = true;
        session.Init(&pool, &memory, {Read, Replace});
    }
    SampleProcessOpMessage Request(uint8_t op, const char* name = "Edited") {
        SampleProcessOpMessage r;
        r.request_id = id++;
        r.op = op;
        r.sample_id = binding.zone.sample_id;
        r.revision = binding.revision;
        std::strncpy(r.name, name, sizeof(r.name) - 1);
        session.Request(r, false);
        return r;
    }
    void Finish() {
        for (unsigned i = 0; i < 1000 && session.Busy(); ++i)
            session.Pump();
        ASSERT_FALSE(session.Busy());
    }
    const int16_t* Pcm(uint16_t id) {
        void* p = nullptr;
        memory.ptr(pool.Find(id)->payload.handle, &p);
        return static_cast<const int16_t*>(p);
    }
};
TEST_F(SampleProcessSessionTest, PublishesCompletePrivateBufferAndUndoPreservesSharedOriginal) {
    auto r = Request(SAMPLE_PROCESS_NORMALIZE);
    EXPECT_TRUE(session.Busy());
    EXPECT_EQ(binding.zone.sample_id, original);
    EXPECT_FALSE(pool.Remove(original));
    Finish();
    const auto result = binding.zone.sample_id;
    ASSERT_NE(result, original);
    EXPECT_TRUE(binding.edited);
    EXPECT_EQ(source[0], 500);
    EXPECT_EQ(source[1], -1000);
    EXPECT_NE(pool.Find(original)->used_by & 2, 0);
    EXPECT_EQ(pool.Find(original)->leases, 1);
    EXPECT_GT(Pcm(result)[0], 16000);
    EXPECT_LT(Pcm(result)[1], -32700);
    EXPECT_EQ(session.Status().undo, 1);
    EXPECT_EQ(session.Status().unsaved, 1);
    session.Request(r, false);
    EXPECT_EQ(binding.zone.sample_id, result);  // duplicate cannot render again
    Request(SAMPLE_PROCESS_UNDO);
    EXPECT_EQ(binding.zone.sample_id, original);
    EXPECT_EQ(session.Status().undo, 0);
    EXPECT_TRUE(pool.Find(result)->retired);  // remains allocated until engine stop fence
}
TEST_F(SampleProcessSessionTest, CancelAndStaleCompletionPreservePreviousUndo) {
    Request(SAMPLE_PROCESS_REVERSE);
    Finish();
    const auto first = binding.zone.sample_id;
    auto r = Request(SAMPLE_PROCESS_NORMALIZE);
    r.op = SAMPLE_PROCESS_CANCEL;
    session.Request(r, false);
    EXPECT_FALSE(session.Busy());
    EXPECT_EQ(binding.zone.sample_id, first);
    EXPECT_EQ(session.Status().undo, 1);
    Request(SAMPLE_PROCESS_NORMALIZE);
    ++binding.revision;
    Finish();
    EXPECT_EQ(session.Status().error, SAMPLE_PROCESS_STALE);
    EXPECT_EQ(binding.zone.sample_id, first);
    Request(SAMPLE_PROCESS_UNDO);
    EXPECT_EQ(binding.zone.sample_id, original);
}
TEST_F(SampleProcessSessionTest, SavesCurrentPcmWithoutRerenderingAndRetainsUndoOnFailure) {
    Request(SAMPLE_PROCESS_REVERSE);
    Finish();
    const auto edited = binding.zone.sample_id;
    Request(SAMPLE_PROCESS_SAVE);
    session.Pump();
    MockFatFS::Instance().write_limit = 1;
    Finish();
    EXPECT_EQ(session.Status().error, SAMPLE_PROCESS_IO);
    EXPECT_EQ(binding.zone.sample_id, edited);
    EXPECT_EQ(session.Status().undo, 1);
    EXPECT_EQ(pool.Find(edited)->payload.path[0], 0);
    MockFatFS::Instance().write_limit = -1;
    Request(SAMPLE_PROCESS_SAVE);
    Finish();
    ASSERT_EQ(session.Status().error, SAMPLE_PROCESS_OK);
    const auto* wave = MockFatFS::Instance().GetFile(pool.Find(edited)->payload.path);
    ASSERT_NE(wave, nullptr);
    EXPECT_EQ(std::memcmp(wave->data() + 44, Pcm(edited), 4096), 0);
    EXPECT_EQ(session.Status().undo, 1);
    EXPECT_EQ(session.Status().unsaved, 0);
}
TEST_F(SampleProcessSessionTest, EiiPublishesRateAndSavesSamePcmThenUndoRestoresSource) {
    Request(SAMPLE_PROCESS_EII);
    EXPECT_EQ(binding.zone.sample_id, original);
    Finish();
    const auto edited = binding.zone.sample_id;
    ASSERT_NE(edited, original);
    const auto& meta = pool.Find(edited)->payload.meta;
    EXPECT_EQ(meta.sample_rate, 27700u);
    EXPECT_EQ(meta.total_frames, 591u);
    EXPECT_NE(meta.flags & SAMPLE_META_EII_PREPARED, 0);
    EXPECT_EQ(Pcm(edited)[1], -32124);
    EXPECT_EQ(source[1], -1000);
    Request(SAMPLE_PROCESS_SAVE);
    Finish();
    ASSERT_EQ(session.Status().error, SAMPLE_PROCESS_OK);
    const auto* wave = MockFatFS::Instance().GetFile(pool.Find(edited)->payload.path);
    ASSERT_NE(wave, nullptr);
    uint32_t rate = 0;
    std::memcpy(&rate, wave->data() + 24, sizeof(rate));
    EXPECT_EQ(rate, 27700u);
    EXPECT_EQ(std::memcmp(wave->data() + 44, Pcm(edited), meta.total_frames * 4), 0);
    Request(SAMPLE_PROCESS_UNDO);
    EXPECT_EQ(binding.zone.sample_id, original);
    EXPECT_EQ(pool.Find(original)->payload.meta.sample_rate, 48000u);
}
TEST_F(SampleProcessSessionTest, ReplacedInstrumentCannotUndoEvenWithSameSample) {
    Request(SAMPLE_PROCESS_REVERSE);
    Finish();
    ++binding.epoch;
    session.Pump();
    Request(SAMPLE_PROCESS_UNDO);
    EXPECT_EQ(session.Status().error, SAMPLE_PROCESS_STALE);
    EXPECT_EQ(pool.Find(original)->leases, 0);
}
TEST_F(SampleProcessSessionTest, LinearCapturePublishesSavesAndUndoesWithoutChangingSharedSource) {
    for (auto op: {SAMPLE_PROCESS_EMAX, SAMPLE_PROCESS_DSS1, SAMPLE_PROCESS_MIRAGE}) {
        Request(op);
        Finish();
        ASSERT_EQ(session.Status().error, SAMPLE_PROCESS_OK);
        const auto result = binding.zone.sample_id;
        ASSERT_NE(result, original);
        const auto& meta = pool.Find(result)->payload.meta;
        const auto recipe = WaveX::Audio::CaptureRecipe(op);
        EXPECT_EQ(meta.sample_rate, recipe.rate);
        EXPECT_EQ(pool.Find(original)->payload.meta.sample_rate, 48000u);
        EXPECT_EQ(pool.Find(original)->used_by, 2);
        EXPECT_EQ(source[0], 500);
        EXPECT_EQ(source[1], -1000);
        Request(SAMPLE_PROCESS_SAVE,
                op == SAMPLE_PROCESS_EMAX   ? "Emax"
                : op == SAMPLE_PROCESS_DSS1 ? "DSS1"
                                            : "Mirage");
        Finish();
        ASSERT_EQ(session.Status().error, SAMPLE_PROCESS_OK);
        const auto* wave = MockFatFS::Instance().GetFile(pool.Find(result)->payload.path);
        ASSERT_NE(wave, nullptr);
        uint32_t rate = 0;
        std::memcpy(&rate, wave->data() + 24, sizeof(rate));
        EXPECT_EQ(rate, recipe.rate);
        EXPECT_EQ(std::memcmp(wave->data() + 44, Pcm(result), meta.total_frames * 4), 0);
        Request(SAMPLE_PROCESS_UNDO);
        EXPECT_EQ(binding.zone.sample_id, original);
        EXPECT_EQ(session.Status().undo, 0);
    }
}
TEST(ResidentSampleRender, StereoReverseAndNormalizeAreChunkInvariant) {
    SampleMetadata m;
    m.total_frames = m.end_frame = m.loop_end = 1024;
    m.channels = 2;
    m.bits_per_sample = 16;
    m.sample_rate = 48000;
    std::vector<int16_t> input(2048), a(2048), b(2048);
    for (unsigned i = 0; i < input.size(); ++i)
        input[i] = static_cast<int16_t>(i - 1000);
    for (auto op: {SAMPLE_PROCESS_NORMALIZE, SAMPLE_PROCESS_REVERSE, SAMPLE_PROCESS_EII}) {
        ResidentSampleRender first, second;
        std::vector<float> work_a(SampleCapture::kWorkspaceFloats),
            work_b(SampleCapture::kWorkspaceFloats);
        ASSERT_TRUE(first.Begin(op, input.data(), a.data(), m, work_a.data()));
        ASSERT_TRUE(second.Begin(op, input.data(), b.data(), m, work_b.data()));
        while (first.Busy())
            first.Pump(1);
        while (second.Busy())
            second.Pump(256);
        EXPECT_EQ(a, b);
        if (op == SAMPLE_PROCESS_REVERSE) {
            EXPECT_EQ(a[0], input[2046]);
            EXPECT_EQ(a[1], input[2047]);
        }
    }
}
}  // namespace
