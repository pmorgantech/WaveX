#include "storage/usb_storage_job.hpp"

#include <gtest/gtest.h>

#include "fatfs_mock.h"

#include "storage/usb_copy_io.hpp"
#include "wxcf/wxcf.hpp"
#include <vector>
namespace WaveX::Storage::UsbCopyIo {
namespace {
FIL source, destination;
uint32_t total, done;
}  // namespace
bool Prepare(FIL& s, FIL& d, uint32_t bytes) {
    source = s;
    destination = d;
    total = bytes;
    done = 0;
    return f_lseek(&source, 0) == FR_OK;
}
Result Poll(uint32_t, bool cancel, uint32_t& copied) {
    if (cancel)
        return Result::Cancelled;
    uint8_t buffer[512];
    UINT read = 0, written = 0;
    const auto size = std::min<uint32_t>(sizeof(buffer), total - done);
    if (f_read(&source, buffer, size, &read) != FR_OK || read != size ||
        f_write(&destination, buffer, size, &written) != FR_OK || written != size)
        return Result::Error;
    done += written;
    copied = done;
    return done == total ? Result::Done : Result::Busy;
}
bool DestinationFailed() {
    return false;
}
}  // namespace WaveX::Storage::UsbCopyIo
namespace {
using namespace WaveX;
using namespace Protocol;
class UsbStorageTest : public ::testing::Test {
   protected:
    Storage::UsbStorageJob job;
    std::vector<uint8_t> wav;
    uint32_t id = 40;
    void SetUp() override {
        MockFatFS::Instance().Reset();
        wav.assign(2044, 0);
        std::memcpy(wav.data(), "RIFF", 4);
        std::memcpy(wav.data() + 8, "WAVEfmt ", 8);
        Wxcf::detail::WriteU32LE(wav.data() + 4, 2036);
        Wxcf::detail::WriteU32LE(wav.data() + 16, 16);
        Wxcf::detail::WriteU16LE(wav.data() + 20, 1);
        Wxcf::detail::WriteU16LE(wav.data() + 22, 2);
        Wxcf::detail::WriteU32LE(wav.data() + 24, 48000);
        Wxcf::detail::WriteU32LE(wav.data() + 28, 192000);
        Wxcf::detail::WriteU16LE(wav.data() + 32, 4);
        Wxcf::detail::WriteU16LE(wav.data() + 34, 16);
        std::memcpy(wav.data() + 36, "data", 4);
        Wxcf::detail::WriteU32LE(wav.data() + 40, 2000);
        for (size_t i = 44; i < wav.size(); ++i)
            wav[i] = static_cast<uint8_t>(i);
        MockFatFS::Instance().AddFile("1:/Drum.wav", wav);
        job.Media(true, 7);
    }
    UsbStorageOpMessage Op(uint8_t op = USB_STORAGE_COPY, const char* path = "1:/Drum.wav") {
        UsbStorageOpMessage r;
        r.request_id = ++id;
        r.op = op;
        r.media = 7;
        std::strcpy(r.path, path);
        return r;
    }
    void Complete() {
        for (unsigned i = 0; i < 200 && job.Busy(); ++i)
            job.Pump(i + 1);
        EXPECT_FALSE(job.Busy());
    }
};
TEST_F(UsbStorageTest, CopiesLocallyAndNeverReplaysTerminalMutation) {
    const auto request = Op();
    job.Request(request, 0, true, true);
    Complete();
    EXPECT_EQ(job.Reply().state, USB_STORAGE_DONE);
    const auto* result = MockFatFS::Instance().GetFile("0:/wavex/imports/Drum.wav");
    ASSERT_NE(result, nullptr);
    EXPECT_EQ(*result, wav);
    EXPECT_EQ(*MockFatFS::Instance().GetFile("1:/Drum.wav"), wav);
    job.Request(request, 0, true, true);
    EXPECT_FALSE(job.Busy());
    EXPECT_EQ(job.Reply().state, USB_STORAGE_DONE);
    auto cancel = Op(USB_STORAGE_CANCEL);
    cancel.target_id = request.request_id;
    job.Request(cancel, 0, true, true);
    EXPECT_EQ(job.Reply().state, USB_STORAGE_DONE);
    EXPECT_NE(MockFatFS::Instance().GetFile("0:/wavex/imports/Drum.wav"), nullptr);
}
TEST_F(UsbStorageTest, BusyPlayingAndStaleMediaRefuse) {
    auto r = Op();
    job.Request(r, 0, false, true);
    EXPECT_EQ(job.Reply().error, USB_STORAGE_BUSY);
    EXPECT_FALSE(job.Busy());
    job.Request(r, 0, true, false);
    EXPECT_EQ(job.Reply().error, USB_STORAGE_STOP_FIRST);
    EXPECT_FALSE(job.Busy());
    job.Request(r, 0, true, true);
    job.Media(true, 8);
    Complete();
    EXPECT_EQ(job.Reply().error, USB_STORAGE_STALE);
}
TEST_F(UsbStorageTest, FullCardAndCollisionPreserveExistingFiles) {
    auto& fs = MockFatFS::Instance();
    fs.free_clusters = 0;
    job.Request(Op(), 0, true, true);
    Complete();
    EXPECT_EQ(job.Reply().error, USB_STORAGE_NO_SPACE);
    fs.free_clusters = 10000;
    fs.AddFile("0:/wavex/imports/Drum.wav", {1, 2});
    job.Request(Op(), 0, true, true);
    Complete();
    EXPECT_EQ(job.Reply().error, USB_STORAGE_EXISTS);
    EXPECT_EQ(*fs.GetFile("0:/wavex/imports/Drum.wav"), (std::vector<uint8_t>{1, 2}));
}
TEST_F(UsbStorageTest, InvalidWavAndWriteCloseRenameFailuresNeverPublish) {
    auto& fs = MockFatFS::Instance();
    wav[0] = 0;
    fs.AddFile("1:/Drum.wav", wav);
    job.Request(Op(), 0, true, true);
    Complete();
    EXPECT_EQ(job.Reply().error, USB_STORAGE_BAD_FILE);
    wav[0] = 'R';
    fs.AddFile("1:/Drum.wav", wav);
    fs.write_limit = 2;
    job.Request(Op(), 0, true, true);
    Complete();
    EXPECT_EQ(job.Reply().error, USB_STORAGE_RESTART_REQUIRED);
    fs.write_limit = -1;
    fs.close_result = FR_DISK_ERR;
    job.Request(Op(), 0, true, true);
    Complete();
    EXPECT_EQ(job.Reply().error, USB_STORAGE_IO);
    fs.close_result = FR_OK;
    fs.rename_result = FR_DISK_ERR;
    job.Request(Op(), 0, true, true);
    Complete();
    EXPECT_EQ(job.Reply().error, USB_STORAGE_IO);
    EXPECT_EQ(fs.GetFile("0:/wavex/imports/Drum.wav"), nullptr);
}
TEST_F(UsbStorageTest, CancellationAndDisconnectCleanTemporaryOutput) {
    const auto r = Op();
    job.Request(r, 0, true, true);
    for (int i = 0; i < 6; ++i)
        job.Pump(i);
    auto cancel = Op(USB_STORAGE_CANCEL);
    cancel.target_id = 999;
    job.Request(cancel, 0, true, true);
    EXPECT_TRUE(job.Busy());
    cancel.target_id = r.request_id;
    job.Request(cancel, 0, true, true);
    Complete();
    EXPECT_FALSE(job.Busy());
    EXPECT_EQ(job.Reply().error, USB_STORAGE_CANCELLED);
    EXPECT_EQ(MockFatFS::Instance().GetFile("0:/wavex/imports/.usb-00000029.part"), nullptr);
    job.Request(Op(), 0, true, true);
    for (int i = 0; i < 6; ++i)
        job.Pump(i);
    job.Media(false, 8);
    Complete();
    EXPECT_FALSE(job.Busy());
    EXPECT_EQ(job.Reply().error, USB_STORAGE_STALE);
    EXPECT_EQ(MockFatFS::Instance().GetFile("0:/wavex/imports/Drum.wav"), nullptr);
}
TEST_F(UsbStorageTest, MissingOrReplacedDestinationNeverTouchesReplacementCard) {
    job.Request(Op(), 0, true, true, false);
    EXPECT_FALSE(job.Busy());
    EXPECT_EQ(job.Reply().error, USB_STORAGE_NOT_READY);
    auto request = Op();
    job.Request(request, 0, true, true);
    for (int i = 0; i < 6; ++i)
        job.Pump(i);
    char temp[100];
    std::snprintf(temp,
                  sizeof(temp),
                  "0:/wavex/imports/.usb-%08lx.part",
                  static_cast<unsigned long>(request.request_id));
    auto& fs = MockFatFS::Instance();
    ASSERT_NE(fs.GetFile(temp), nullptr);
    fs.AddFile(temp, {9, 8, 7});
    job.DestinationLost();
    Complete();
    EXPECT_FALSE(job.Busy());
    EXPECT_EQ(job.Reply().error, USB_STORAGE_NOT_READY);
    EXPECT_EQ(*fs.GetFile(temp), (std::vector<uint8_t>{9, 8, 7}));
    EXPECT_EQ(fs.GetFile("0:/wavex/imports/Drum.wav"), nullptr);
}
TEST_F(UsbStorageTest, MissingDeviceExpiresAndGetOnlyObserves) {
    job.Media(false, 0);
    auto r = Op();
    job.Request(r, 0, true, true);
    auto get = Op(USB_STORAGE_GET);
    job.Request(get, 9000, true, true);
    EXPECT_EQ(job.Reply().operation_id, r.request_id);
    job.Pump(10000);
    EXPECT_FALSE(job.Busy());
    EXPECT_EQ(job.Reply().error, USB_STORAGE_TIMEOUT);
}
TEST_F(UsbStorageTest, BrowserPagesOnlyFoldersAndSupportedNames) {
    std::vector<MockFileEntry> entries;
    entries.emplace_back("..", true);
    entries.emplace_back("Folder", true);
    entries.emplace_back("wrong.txt");
    for (int i = 0; i < 12; ++i)
        entries.emplace_back("Sample" + std::to_string(i) + ".wav", false, 100, true);
    MockFatFS::Instance().AddDirectory("1:/", entries);
    auto r = Op(USB_STORAGE_BROWSE, "1:/");
    job.Request(r, 0, true, true);
    Complete();
    EXPECT_EQ(job.Reply().count, 8);
    EXPECT_EQ(job.Reply().more, 1);
    EXPECT_STREQ(job.Reply().entries[0].name, "Folder");
    r.request_id = ++id;
    r.page = 1;
    job.Request(r, 0, true, true);
    Complete();
    EXPECT_EQ(job.Reply().count, 5);
    EXPECT_EQ(job.Reply().more, 0);
}
}  // namespace

TEST_F(UsbStorageTest, ResidentCopyNeedsNoIdleButPublicationAndCancelCleanupDo) {
    const auto request = Op();
    job.Request(request, 0, true, true);
    for (int i = 0; i < 20 && !job.CanPlayResident(); ++i)
        job.Pump(i, true);
    ASSERT_TRUE(job.CanPlayResident());
    EXPECT_EQ(job.Reply().state, USB_STORAGE_COPYING);
    while (!job.NeedsIdle())
        job.Pump(30, false);
    EXPECT_EQ(job.Reply().state, USB_STORAGE_FINALIZING);
    for (int i = 0; i < 20; ++i)
        job.Pump(50 + i, false);
    EXPECT_TRUE(job.Busy());
    EXPECT_EQ(MockFatFS::Instance().GetFile("0:/wavex/imports/Drum.wav"), nullptr);
    auto cancel = Op(USB_STORAGE_CANCEL);
    cancel.target_id = request.request_id;
    job.Request(cancel, 100, false, false);
    EXPECT_TRUE(job.Busy());
    job.Pump(101, false);
    EXPECT_TRUE(job.Busy());
    Complete();
    EXPECT_EQ(job.Reply().error, USB_STORAGE_CANCELLED);
    EXPECT_EQ(MockFatFS::Instance().GetFile("0:/wavex/imports/Drum.wav"), nullptr);
}
