#include "storage/usb_import_job.hpp"

#include <gtest/gtest.h>

#include "fatfs_mock.h"

#include "usb_import_sender.hpp"
#include "wxcf/wxcf.hpp"
#include <vector>

namespace {
using namespace WaveX;
using namespace WaveX::Protocol;
Storage::UsbImportJob* receiver;
uint32_t now;
std::vector<uint8_t> wave;
bool drop_data, read_failure;
unsigned begins, commits, reads;
bool Op(const ImportOpMessage& m) {
    if (m.op == IMPORT_BEGIN)
        ++begins;
    if (m.op == IMPORT_COMMIT)
        ++commits;
    receiver->Request(m, now, false);
    return true;
}
bool Data(const ImportDataMessage& m) {
    if (drop_data) {
        drop_data = false;
        return true;
    }
    receiver->Data(m, now);
    return true;
}
bool Read(uint32_t offset, uint8_t* out, uint16_t bytes) {
    ++reads;
    if (read_failure || offset + bytes > wave.size())
        return false;
    std::memcpy(out, wave.data() + offset, bytes);
    return true;
}
const wavex_usb::ImportSender::Io io{Op, Data, Read};
class UsbImportTest : public ::testing::Test {
   protected:
    Storage::UsbImportJob job;
    wavex_usb::ImportSender sender;
    void SetUp() override {
        MockFatFS::Instance().Reset();
        receiver = &job;
        now = 1;
        begins = commits = reads = 0;
        drop_data = read_failure = false;
        wave.assign(44 + 2000, 0);
        std::memcpy(wave.data(), "RIFF", 4);
        std::memcpy(wave.data() + 8, "WAVEfmt ", 8);
        Wxcf::detail::WriteU32LE(wave.data() + 4, static_cast<uint32_t>(wave.size() - 8));
        Wxcf::detail::WriteU32LE(wave.data() + 16, 16);
        Wxcf::detail::WriteU16LE(wave.data() + 20, 1);
        Wxcf::detail::WriteU16LE(wave.data() + 22, 2);
        Wxcf::detail::WriteU32LE(wave.data() + 24, 48000);
        Wxcf::detail::WriteU32LE(wave.data() + 28, 192000);
        Wxcf::detail::WriteU16LE(wave.data() + 32, 4);
        Wxcf::detail::WriteU16LE(wave.data() + 34, 16);
        std::memcpy(wave.data() + 36, "data", 4);
        Wxcf::detail::WriteU32LE(wave.data() + 40, 2000);
        for (size_t i = 44; i < wave.size(); ++i)
            wave[i] = static_cast<uint8_t>(i);
    }
    void Begin() {
        ASSERT_TRUE(sender.Begin(42, "Drum.wav", static_cast<uint32_t>(wave.size()), now));
    }
    void Tick(bool reply = true) {
        now += 10;
        if (job.ReplyPending()) {
            if (reply)
                sender.Accept(job.Status(), now);
            job.ReplySent();
        }
        sender.Pump(io, now);
        job.Pump(now);
    }
    void Complete() {
        for (int i = 0; i < 1200 && sender.Busy(); ++i)
            Tick();
        EXPECT_FALSE(sender.Busy());
    }
};
TEST_F(UsbImportTest, CopiesExactBytesWithLostChunkAndAcknowledgement) {
    Begin();
    Tick();       // begin -> receiver admitted
    Tick(false);  // lose initial status, poll recovers without another Begin
    drop_data = true;
    Complete();
    EXPECT_EQ(sender.Outcome(), wavex_usb::ImportSender::Result::Done);
    const auto* file = MockFatFS::Instance().GetFile("0:/wavex/imports/Drum.wav");
    ASSERT_NE(file, nullptr);
    EXPECT_EQ(*file, wave);
    EXPECT_EQ(begins, 1u);
    EXPECT_EQ(commits, 1u);
    EXPECT_EQ(reads, 4u);
    EXPECT_EQ(MockFatFS::Instance().GetFile("0:/wavex/imports/.usb-0000002a.part"), nullptr);
    // Retransmitted terminal commands cannot recreate or remove the published file.
    ImportOpMessage cancel{42, 0, IMPORT_CANCEL, {}};
    job.Request(cancel, now, false);
    EXPECT_EQ(job.Status().state, IMPORT_DONE);
    EXPECT_FALSE(job.Busy());
}
TEST_F(UsbImportTest, CollisionBusyAndFullCardDoNotWrite) {
    auto& fs = MockFatFS::Instance();
    fs.AddFile("0:/wavex/imports/Drum.wav", {1, 2, 3});
    Begin();
    Complete();
    EXPECT_EQ(sender.Error(), IMPORT_EXISTS);
    EXPECT_EQ(*fs.GetFile("0:/wavex/imports/Drum.wav"), (std::vector<uint8_t>{1, 2, 3}));
    ImportOpMessage m{43, 100, IMPORT_BEGIN, "Other.wav"};
    job.Request(m, now, true);
    EXPECT_EQ(job.Status().error, IMPORT_BUSY);
    EXPECT_FALSE(job.Busy());
    fs.free_clusters = 0;
    job.Request(m, now, false);
    job.Pump(now);
    EXPECT_EQ(job.Status().error, IMPORT_NO_SPACE);
    EXPECT_FALSE(job.Busy());
}
TEST_F(UsbImportTest, MalformedWavAndShortWriteNeverPublish) {
    wave[0] = 0;
    Begin();
    Complete();
    EXPECT_EQ(sender.Error(), IMPORT_BAD_FILE);
    EXPECT_EQ(MockFatFS::Instance().GetFile("0:/wavex/imports/Drum.wav"), nullptr);
    EXPECT_EQ(MockFatFS::Instance().GetFile("0:/wavex/imports/.usb-0000002a.part"), nullptr);
    MockFatFS::Instance().write_limit = 5;
    ASSERT_TRUE(sender.Begin(43, "Other.wav", static_cast<uint32_t>(wave.size()), now));
    Complete();
    EXPECT_EQ(sender.Error(), IMPORT_IO);
    EXPECT_EQ(MockFatFS::Instance().GetFile("0:/wavex/imports/Other.wav"), nullptr);
}
TEST_F(UsbImportTest, CancelTimeoutAndSourceReadFailureCleanTemporaryFile) {
    Begin();
    Tick();
    ASSERT_TRUE(job.Busy());
    sender.Cancel(io, now);
    EXPECT_FALSE(job.Busy());
    EXPECT_EQ(job.Status().error, IMPORT_CANCELLED);
    sender.Accept(job.Status(), now);
    ASSERT_TRUE(sender.Begin(43, "Other.wav", static_cast<uint32_t>(wave.size()), now));
    Tick();
    job.Pump(now + 10000);
    EXPECT_FALSE(job.Busy());
    EXPECT_EQ(job.Status().error, IMPORT_TIMEOUT);
    sender.Accept(job.Status(), now);
    ASSERT_TRUE(sender.Begin(44, "Again.wav", static_cast<uint32_t>(wave.size()), now));
    read_failure = true;
    Complete();
    EXPECT_EQ(sender.Error(), IMPORT_IO);
    EXPECT_FALSE(job.Busy());
}
TEST_F(UsbImportTest, BadOffsetAndDuplicateChunkCannotAppendTwice) {
    ImportOpMessage m{42, static_cast<uint32_t>(wave.size()), IMPORT_BEGIN, "Drum.wav"};
    job.Request(m, now, false);
    job.Pump(now);
    ImportDataMessage data;
    data.request_id = 42;
    data.offset = 512;
    data.size = 512;
    job.Data(data, now);
    EXPECT_EQ(job.Status().error, IMPORT_BAD_OFFSET);
    data.offset = 0;
    std::memcpy(data.bytes, wave.data(), 512);
    job.Data(data, now);
    job.Pump(now);
    EXPECT_EQ(job.Status().received, 512u);
    job.Data(data, now);
    job.Pump(now);
    EXPECT_EQ(job.Status().received, 512u);
    m.op = IMPORT_COMMIT;
    job.Request(m, now, false);
    EXPECT_EQ(job.Status().error, IMPORT_BAD_OFFSET);
    m.op = IMPORT_CANCEL;
    job.Request(m, now, false);
}
TEST_F(UsbImportTest, UnknownBeginTimesOutWithoutMutationReplay) {
    Begin();
    Tick(false);
    for (int i = 0; i < 510; ++i)
        Tick(false);
    EXPECT_EQ(begins, 1u);
    EXPECT_EQ(commits, 0u);
    EXPECT_EQ(sender.Outcome(), wavex_usb::ImportSender::Result::Unknown);
    EXPECT_FALSE(job.Busy());
}
TEST_F(UsbImportTest, CancelAfterPublishReportsConfirmedSuccess) {
    Begin();
    for (int i = 0; i < 100 && job.Status().state != IMPORT_DONE; ++i)
        Tick();
    ASSERT_EQ(job.Status().state, IMPORT_DONE);
    ASSERT_TRUE(sender.Busy());  // final reply has not reached the sender
    sender.Cancel(io, now);
    sender.Accept(job.Status(), now);
    EXPECT_EQ(sender.Outcome(), wavex_usb::ImportSender::Result::Done);
    EXPECT_EQ(sender.Error(), IMPORT_OK);
    EXPECT_NE(MockFatFS::Instance().GetFile("0:/wavex/imports/Drum.wav"), nullptr);
}

TEST_F(UsbImportTest, CloseAndRenameFailuresNeverPublish) {
    auto& fs = MockFatFS::Instance();
    fs.close_result = FR_DISK_ERR;
    Begin();
    Complete();
    EXPECT_EQ(sender.Error(), IMPORT_IO);
    EXPECT_EQ(fs.GetFile("0:/wavex/imports/Drum.wav"), nullptr);
    EXPECT_EQ(fs.GetFile("0:/wavex/imports/.usb-0000002a.part"), nullptr);
    fs.close_result = FR_OK;
    fs.rename_result = FR_DISK_ERR;
    ASSERT_TRUE(sender.Begin(43, "Other.wav", static_cast<uint32_t>(wave.size()), now));
    Complete();
    EXPECT_EQ(sender.Error(), IMPORT_IO);
    EXPECT_EQ(fs.GetFile("0:/wavex/imports/Other.wav"), nullptr);
    EXPECT_EQ(fs.GetFile("0:/wavex/imports/.usb-0000002b.part"), nullptr);
}
TEST_F(UsbImportTest, DestinationCreatedDuringTransferIsPreserved) {
    Begin();
    Tick();
    auto& fs = MockFatFS::Instance();
    fs.AddFile("0:/wavex/imports/Drum.wav", {8, 9});
    Complete();
    EXPECT_EQ(sender.Error(), IMPORT_EXISTS);
    EXPECT_EQ(*fs.GetFile("0:/wavex/imports/Drum.wav"), (std::vector<uint8_t>{8, 9}));
    EXPECT_EQ(fs.GetFile("0:/wavex/imports/.usb-0000002a.part"), nullptr);
}
TEST_F(UsbImportTest, ForeignStatusAndReceiverRestartCannotCompleteTransfer) {
    Begin();
    Tick();
    ImportStatusMessage stale{43,
                              43,
                              static_cast<uint32_t>(wave.size()),
                              static_cast<uint32_t>(wave.size()),
                              IMPORT_DONE,
                              IMPORT_OK};
    sender.Accept(stale, now);
    EXPECT_TRUE(sender.Busy());
    EXPECT_EQ(sender.Received(), 0u);
    // A new receiver knows no old transfer. GET is observational and must not
    // recreate the file, even when the sender still has a BEGIN in flight.
    Storage::UsbImportJob rebooted;
    receiver = &rebooted;
    for (int i = 0; i < 510; ++i) {
        now += 10;
        if (rebooted.ReplyPending()) {
            sender.Accept(rebooted.Status(), now);
            rebooted.ReplySent();
        }
        sender.Pump(io, now);
        rebooted.Pump(now);
    }
    EXPECT_EQ(sender.Outcome(), wavex_usb::ImportSender::Result::Unknown);
    EXPECT_EQ(begins, 1u);
    EXPECT_EQ(commits, 0u);
    EXPECT_EQ(MockFatFS::Instance().GetFile("0:/wavex/imports/Drum.wav"), nullptr);
    job.Request(ImportOpMessage{42, 0, IMPORT_CANCEL, {}}, now, false);
}

}  // namespace
