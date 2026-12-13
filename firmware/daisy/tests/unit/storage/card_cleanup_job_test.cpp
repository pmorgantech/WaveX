#include "storage/card_cleanup_job.hpp"

#include <gtest/gtest.h>

#include "fatfs_mock.h"

#include <string>
#include <vector>

namespace {
using namespace WaveX::Protocol;
using WaveX::Storage::CardCleanupJob;
using Bytes = std::vector<uint8_t>;

void Le32(Bytes& b, uint32_t v) {
    for (int i = 0; i < 4; ++i)
        b.push_back(static_cast<uint8_t>(v >> (8 * i)));
}
void Tag(Bytes& b, const char* tag) {
    b.insert(b.end(), tag, tag + 4);
}
// A WAV whose data chunk claims `claimed` bytes and holds `held`.
Bytes Wav(uint32_t claimed, uint32_t held, bool list_chunk = false) {
    Bytes b;
    Tag(b, "RIFF");
    Le32(b, 36 + held);
    Tag(b, "WAVE");
    Tag(b, "fmt ");
    Le32(b, 16);
    b.insert(b.end(), 16, 0);
    if (list_chunk) {
        Tag(b, "LIST");
        Le32(b, 3);  // odd: one pad byte follows
        b.insert(b.end(), 4, 0);
    }
    Tag(b, "data");
    Le32(b, claimed);
    b.insert(b.end(), held, 0);
    return b;
}

// The mock lists only what a test declares, so each file goes in its folder too.
struct CardCleanupJobTest : testing::Test {
    CardCleanupJob job;
    uint32_t now = 1000, media = 7, next_id = 1;
    void SetUp() override {
        MockFatFS::Instance().Reset();
        MockFatFS::Instance().AddDirectory("0:/", {});
    }
    static std::string Parent(const std::string& path) {
        const auto slash = path.rfind('/');
        return slash == 2 ? "0:/" : path.substr(0, slash);
    }
    void List(const std::string& path, bool folder, uint32_t size) {
        auto& fs = MockFatFS::Instance();
        const std::string parent = Parent(path);
        if (parent != "0:/" && !fs.GetDirectory(parent))
            Folder(parent);
        auto entries = *fs.GetDirectory(parent);
        entries.emplace_back(path.substr(path.rfind('/') + 1), folder, size, true);
        fs.AddDirectory(parent, entries);
    }
    void Folder(const std::string& path) {
        List(path, true, 0);
        MockFatFS::Instance().AddDirectory(path, {});
    }
    void Put(const std::string& path, const Bytes& data) {
        List(path, false, static_cast<uint32_t>(data.size()));
        MockFatFS::Instance().AddFile(path, data);
    }
    bool Has(const char* path) { return MockFatFS::Instance().GetFile(path) != nullptr; }
    const CardCleanupJob::Reply& Send(uint8_t op, uint32_t token = 0, bool busy = false) {
        CardCleanupJob::Request request{};
        request.request_id = next_id++;
        request.op = op;
        request.token = token;
        job.Handle(request, now, media, true, busy);
        return job.State();
    }
    void Run() {
        for (unsigned i = 0; i < 10000 && job.Busy(); ++i)
            job.Pump(now, media, true);
        ASSERT_FALSE(job.Busy());
    }
    const CardCleanupJob::Reply& Scan() {
        Send(CLEANUP_SCAN);
        Run();
        return job.State();
    }
    const CardCleanupJob::Reply& Clean() {
        Scan();
        EXPECT_EQ(job.State().state, CLEANUP_CONFIRMATION);
        Send(CLEANUP_CONFIRM, job.State().token);
        Run();
        return job.State();
    }
};

TEST_F(CardCleanupJobTest, AScanCountsWithoutDeletingAndArmsAToken) {
    Put("0:/wavex/samples/kick-0000002a.tmp", Bytes(10));
    Put("0:/wavex/samples/cut.wav", Wav(1000, 100));
    const auto& state = Scan();
    EXPECT_EQ(state.state, CLEANUP_CONFIRMATION);
    EXPECT_EQ(state.error, CARD_OK);
    EXPECT_EQ(state.temporaries, 1);
    EXPECT_EQ(state.partial_wavs, 1);
    EXPECT_EQ(state.bytes, 10u + Wav(1000, 100).size());
    EXPECT_EQ(state.deleted, 0);
    EXPECT_NE(state.token, 0u);
    EXPECT_EQ(state.token, state.completed_request_id);
    EXPECT_TRUE(Has("0:/wavex/samples/kick-0000002a.tmp"));
    EXPECT_TRUE(Has("0:/wavex/samples/cut.wav"));
}

// Temporaries go wherever they are; the recorder's short names only where it writes.
TEST_F(CardCleanupJobTest, SaveTemporariesGoFromAnywhereOnTheCard) {
    Put("0:/my stuff/drums/loop.wav-00000102.tmp", Bytes(4));
    Put("0:/wavex/voices/lead.wxv.tmp", Bytes(4));
    Put("0:/wavex/imports/.usb-0000beef.part", Bytes(4));
    Put("0:/wavex/recordings/0000000a.tmp", Bytes(4));
    Put("0:/wavex/edits/0000000b.met", Bytes(4));
    Put("0:/wx00abcd.tmp", Bytes(4));
    Put("0:/my stuff/0000000c.tmp", Bytes(4));  // not where the recorder writes
    Put("0:/my stuff/notes.tmp", Bytes(4));
    const auto& state = Clean();
    EXPECT_EQ(state.state, CLEANUP_DONE);
    EXPECT_EQ(state.temporaries, 6);
    EXPECT_EQ(state.deleted, 6);
    EXPECT_EQ(state.failed, 0);
    EXPECT_FALSE(Has("0:/my stuff/drums/loop.wav-00000102.tmp"));
    EXPECT_FALSE(Has("0:/wavex/voices/lead.wxv.tmp"));
    EXPECT_FALSE(Has("0:/wavex/imports/.usb-0000beef.part"));
    EXPECT_FALSE(Has("0:/wavex/recordings/0000000a.tmp"));
    EXPECT_FALSE(Has("0:/wavex/edits/0000000b.met"));
    EXPECT_FALSE(Has("0:/wx00abcd.tmp"));
    EXPECT_TRUE(Has("0:/my stuff/0000000c.tmp"));
    EXPECT_TRUE(Has("0:/my stuff/notes.tmp"));
}

TEST_F(CardCleanupJobTest, PartialWavsGoOnlyFromWaveXFoldersWithTheirSidecars) {
    Put("0:/wavex/samples/short.wav", Wav(1000, 10));
    Put("0:/wavex/samples/short.wav.wxs", Bytes(8));
    Put("0:/wavex/recordings/noheader.WAV", Bytes(30));
    Put("0:/wavex/edits/empty.wav", Bytes{});
    Put("0:/wavex/banks/Kit/samples/000-00.wav", Wav(64, 0));
    Put("0:/wavex/banks/Kit/loose.wav", Wav(64, 0));
    Put("0:/wavex/banks/Kit/other/deep.wav", Wav(64, 0));  // not a Bank sample folder
    Put("0:/wavex/sfz/piano.wav", Wav(64, 0));
    Put("0:/elsewhere.wav", Wav(64, 0));
    const auto& state = Clean();
    EXPECT_EQ(state.partial_wavs, 5);
    EXPECT_EQ(state.deleted, 5);
    EXPECT_FALSE(Has("0:/wavex/samples/short.wav"));
    EXPECT_FALSE(Has("0:/wavex/samples/short.wav.wxs"));
    EXPECT_FALSE(Has("0:/wavex/recordings/noheader.WAV"));
    EXPECT_FALSE(Has("0:/wavex/edits/empty.wav"));
    EXPECT_FALSE(Has("0:/wavex/banks/Kit/samples/000-00.wav"));
    EXPECT_FALSE(Has("0:/wavex/banks/Kit/loose.wav"));
    EXPECT_TRUE(Has("0:/wavex/banks/Kit/other/deep.wav"));
    EXPECT_TRUE(Has("0:/wavex/sfz/piano.wav"));
    EXPECT_TRUE(Has("0:/elsewhere.wav"));
}

TEST_F(CardCleanupJobTest, CompleteWavsBackupsAndMacMetadataStay) {
    Put("0:/wavex/samples/full.wav", Wav(100, 100));
    Put("0:/wavex/samples/chunks.wav", Wav(100, 100, true));
    Put("0:/wavex/samples/._full.wav", Bytes(40));
    Put("0:/wavex/projects/.Set-00000006.tmp", Bytes(4));
    Put("0:/wavex/projects/Set.wxp.old", Bytes(4));
    Put("0:/wavex/projects/Set/.sounds-00000006.old", Bytes(4));
    Put("0:/wavex/samples/full.wav.wxs.bak", Bytes(4));
    const auto& state = Scan();
    EXPECT_EQ(state.state, CLEANUP_DONE);  // nothing found: no confirmation
    EXPECT_EQ(state.token, 0u);
    EXPECT_EQ(state.temporaries + state.partial_wavs, 0);
    EXPECT_EQ(state.failed, 0);
    EXPECT_NE(state.completed_request_id, 0u);
}

TEST_F(CardCleanupJobTest, AConfirmationNeedsTheTokenTheSameCardAndAMinute) {
    Put("0:/wavex/samples/a-00000001.tmp", Bytes(4));
    Scan();
    const uint32_t token = job.State().token;
    EXPECT_EQ(Send(CLEANUP_CONFIRM, token + 1).error, CARD_BAD_CONFIRMATION);
    EXPECT_TRUE(Has("0:/wavex/samples/a-00000001.tmp"));
    EXPECT_EQ(Send(CLEANUP_CONFIRM, token).error, CARD_BAD_CONFIRMATION);  // token spent

    Scan();
    media = 8;  // a different card
    EXPECT_EQ(Send(CLEANUP_CONFIRM, job.State().token).error, CARD_BAD_CONFIRMATION);

    Scan();
    now += CardCleanupJob::kTokenMs;
    EXPECT_EQ(Send(CLEANUP_CONFIRM, job.State().token).error, CARD_BAD_CONFIRMATION);

    Scan();
    Send(CLEANUP_CANCEL);
    EXPECT_EQ(job.State().state, CLEANUP_IDLE);
    EXPECT_EQ(Send(CLEANUP_CONFIRM, token).error, CARD_BAD_CONFIRMATION);
    EXPECT_TRUE(Has("0:/wavex/samples/a-00000001.tmp"));
}

TEST_F(CardCleanupJobTest, ABusyCardRefusesBothWalks) {
    Put("0:/wavex/samples/a-00000001.tmp", Bytes(4));
    EXPECT_EQ(Send(CLEANUP_SCAN, 0, true).error, CARD_BUSY);
    EXPECT_EQ(job.State().state, CLEANUP_FAILED);
    Scan();
    EXPECT_EQ(Send(CLEANUP_CONFIRM, job.State().token, true).error, CARD_BUSY);
    EXPECT_TRUE(Has("0:/wavex/samples/a-00000001.tmp"));
    CardCleanupJob::Request request{};
    request.request_id = next_id++;
    request.op = CLEANUP_SCAN;
    job.Handle(request, now, media, false, false);
    EXPECT_EQ(job.State().error, CARD_NOT_READY);
}

// A GET polls the retained state and never moves the walk's identity.
TEST_F(CardCleanupJobTest, PollingDuringAWalkKeepsItsIdentity) {
    Put("0:/wavex/samples/a-00000001.tmp", Bytes(4));
    const uint32_t scan_id = next_id;
    Send(CLEANUP_SCAN);
    EXPECT_TRUE(job.Busy());
    job.Pump(now, media, true);
    EXPECT_EQ(Send(CLEANUP_GET).state, CLEANUP_SCANNING);
    Send(CLEANUP_SCAN);  // a second scan while one runs is not started
    Run();
    EXPECT_EQ(job.State().completed_request_id, scan_id);
    EXPECT_EQ(job.State().token, scan_id);
    EXPECT_EQ(job.State().temporaries, 1);
}

TEST_F(CardCleanupJobTest, ACardChangeMidWalkFailsIt) {
    Put("0:/wavex/samples/a-00000001.tmp", Bytes(4));
    Scan();
    Send(CLEANUP_CONFIRM, job.State().token);
    job.Pump(now, media, true);
    job.Pump(now, media + 1, true);
    EXPECT_FALSE(job.Busy());
    EXPECT_EQ(job.State().state, CLEANUP_FAILED);
    EXPECT_EQ(job.State().error, CARD_NOT_READY);
}

TEST_F(CardCleanupJobTest, CancelStopsAWalk) {
    Put("0:/wavex/samples/a-00000001.tmp", Bytes(4));
    Send(CLEANUP_SCAN);
    job.Pump(now, media, true);
    Send(CLEANUP_CANCEL);
    EXPECT_FALSE(job.Busy());
    EXPECT_EQ(job.State().state, CLEANUP_IDLE);
}

TEST_F(CardCleanupJobTest, AnUnreadableCardFailsTheScan) {
    MockFatFS::Instance().SetOpendirResult(FR_DISK_ERR);
    const auto& state = Scan();
    EXPECT_EQ(state.state, CLEANUP_FAILED);
    EXPECT_EQ(state.error, CARD_IO);
}

TEST_F(CardCleanupJobTest, TheWireMessagesValidate) {
    CardCleanupOpMessage op{};
    EXPECT_FALSE(IsValidCardCleanupOp(op));  // no request id
    op.request_id = 1;
    op.op = CLEANUP_SCAN;
    EXPECT_TRUE(IsValidCardCleanupOp(op));
    op.op = CLEANUP_CONFIRM;
    EXPECT_FALSE(IsValidCardCleanupOp(op));  // a confirm carries its token
    op.token = 5;
    EXPECT_TRUE(IsValidCardCleanupOp(op));
    op.op = CLEANUP_CANCEL + 1;
    EXPECT_FALSE(IsValidCardCleanupOp(op));
    CardCleanupStateMessage state{};
    state.request_id = 1;
    state.state = CLEANUP_FAILED;
    state.error = CARD_IO;
    EXPECT_TRUE(IsValidCardCleanupState(state));
    state.state = CLEANUP_FAILED + 1;
    EXPECT_FALSE(IsValidCardCleanupState(state));
}
}  // namespace
