#include "storage/usb_copy_io.hpp"

#include <gtest/gtest.h>

#include "diskio.h"
#include "stm32h7xx_hal.h"

#include "storage/usb_host_storage.hpp"
#include <array>
#include <cstring>
#include <vector>
namespace {
std::array<std::vector<uint8_t>, 2> disks;
SDMMC_TypeDef registers;
unsigned usb_busy = 0, card_busy = 0, usb_aborts = 0, writes = 0;
bool quarantined = false, usb_error = false, sd_stall = false, write_error = false;
const uint8_t* dma_buffer = nullptr;
uint32_t dma_sector = 0;
std::array<FATFS, 2> volumes;
std::vector<uint8_t> data;
}  // namespace
unsigned sd_resets = 0;
extern "C" {
SD_HandleTypeDef hsd1{&registers};
DSTATUS disk_initialize(BYTE) {
    return 0;
}
DSTATUS disk_status(BYTE) {
    return 0;
}
DRESULT disk_read(BYTE d, BYTE* b, DWORD s, UINT n) {
    if (d > 1 || uint64_t{s} + n > disks[d].size() / 512)
        return RES_PARERR;
    std::memcpy(b, disks[d].data() + s * 512, n * 512);
    return RES_OK;
}
DRESULT disk_write(BYTE d, const BYTE* b, DWORD s, UINT n) {
    if (d > 1 || uint64_t{s} + n > disks[d].size() / 512)
        return RES_PARERR;
    std::memcpy(disks[d].data() + s * 512, b, n * 512);
    return RES_OK;
}
DRESULT disk_ioctl(BYTE d, BYTE cmd, void* out) {
    if (cmd == GET_SECTOR_COUNT)
        *static_cast<DWORD*>(out) = static_cast<DWORD>(disks[d].size() / 512);
    else if (cmd == GET_BLOCK_SIZE)
        *static_cast<DWORD*>(out) = 1;
    else if (cmd != CTRL_SYNC)
        return RES_PARERR;
    return RES_OK;
}
DWORD get_fattime() {
    return 0;
}
void SDMMC_SendCommand(SDMMC_TypeDef*, SDMMC_CmdInitTypeDef*) {}
uint32_t SDMMC_GetCmdResp1(SDMMC_TypeDef*, uint32_t, uint32_t timeout) {
    EXPECT_EQ(timeout, 1);
    return 0;
}
uint32_t __real_SDMMC_CmdWriteSingleBlock(SDMMC_TypeDef*, uint32_t) {
    return 0;
}
uint32_t __real_SDMMC_CmdSendStatus(SDMMC_TypeDef*, uint32_t) {
    return 0;
}
uint32_t __wrap_SDMMC_CmdWriteSingleBlock(SDMMC_TypeDef*, uint32_t);
uint32_t __wrap_SDMMC_CmdSendStatus(SDMMC_TypeDef*, uint32_t);
HAL_StatusTypeDef HAL_SD_WriteBlocks_DMA(SD_HandleTypeDef* h,
                                         const uint8_t* p,
                                         uint32_t s,
                                         uint32_t n) {
    EXPECT_EQ(n, 1);
    EXPECT_EQ(reinterpret_cast<uintptr_t>(p) % 32, 0);
    __wrap_SDMMC_CmdWriteSingleBlock(h->Instance, s);
    if (write_error)
        return HAL_ERROR;
    dma_buffer = p;
    dma_sector = s;
    ++writes;
    return HAL_OK;
}
void HAL_SD_IRQHandler(SD_HandleTypeDef* h) {
    h->Instance->STA = 0;
    dma_buffer = nullptr;
}
HAL_SD_CardStateTypeDef HAL_SD_GetCardState(SD_HandleTypeDef* h) {
    __wrap_SDMMC_CmdSendStatus(h->Instance, 0);
    if (card_busy) {
        --card_busy;
        return HAL_SD_CARD_PROGRAMMING;
    }
    return HAL_SD_CARD_TRANSFER;
}
}
namespace WaveX::Storage::SdSdio {
bool Quarantined() {
    return quarantined;
}
void Quarantine() {
    quarantined = true;
}
}  // namespace WaveX::Storage::SdSdio
namespace WaveX::Storage::UsbHostStorage {
ReadResult ReadSector(uint32_t lba, uint8_t* out) {
    if (usb_error)
        return ReadResult::Error;
    if (usb_busy) {
        --usb_busy;
        return ReadResult::Busy;
    }
    return disk_read(1, out, lba, 1) == RES_OK ? ReadResult::Done : ReadResult::Error;
}
void AbortRead() {
    ++usb_aborts;
}
}  // namespace WaveX::Storage::UsbHostStorage
namespace {
using namespace WaveX::Storage::UsbCopyIo;
class UsbCopyIoTest : public ::testing::Test {
   protected:
    void SetUp() override {
        sd_resets = usb_aborts = writes = usb_busy = card_busy = 0;
        usb_error = sd_stall = write_error = quarantined = false;
        dma_buffer = nullptr;
        registers = {};
        hsd1 = {&registers};
        std::array<uint8_t, 4096> scratch{};
        for (unsigned i = 0; i < 2; ++i) {
            disks[i].assign(16 * 1024 * 1024, 0);
            const char* path = i ? "1:" : "0:";
            ASSERT_EQ(f_mount(nullptr, path, 0), FR_OK);
            ASSERT_EQ(f_mkfs(path, FM_FAT | FM_SFD, 512, scratch.data(), scratch.size()), FR_OK);
            ASSERT_EQ(f_mount(&volumes[i], path, 1), FR_OK);
        }
        data.resize(1543);
        for (unsigned i = 0; i < data.size(); ++i)
            data[i] = static_cast<uint8_t>(i * 17);
    }
    void PrepareCopy(bool fragmented = false) {
        FIL s{}, d{}, gap{};
        UINT written = 0;
        ASSERT_EQ(f_open(&s, "1:/Sample.wav", FA_CREATE_ALWAYS | FA_WRITE), FR_OK);
        if (fragmented)
            ASSERT_EQ(f_open(&gap, "1:/Gap.bin", FA_CREATE_ALWAYS | FA_WRITE), FR_OK);
        for (unsigned offset = 0; offset < data.size();) {
            const auto n = std::min<unsigned>(512, static_cast<unsigned>(data.size()) - offset);
            ASSERT_EQ(f_write(&s, data.data() + offset, n, &written), FR_OK);
            ASSERT_EQ(written, n);
            if (fragmented) {
                ASSERT_EQ(f_write(&gap, data.data(), 512, &written), FR_OK);
            }
            offset += n;
        }
        if (fragmented)
            ASSERT_EQ(f_close(&gap), FR_OK);
        ASSERT_EQ(f_close(&s), FR_OK);
        ASSERT_EQ(f_open(&s, "1:/Sample.wav", FA_READ), FR_OK);
        ASSERT_EQ(f_open(&d, "0:/Output.part", FA_CREATE_NEW | FA_WRITE), FR_OK);
        ASSERT_TRUE(Prepare(s, d, static_cast<uint32_t>(data.size())));
        ASSERT_EQ(f_close(&s), FR_OK);
        ASSERT_EQ(f_close(&d), FR_OK);
    }
    Result Step(uint32_t now, bool cancel = false) {
        if (dma_buffer && !sd_stall) {
            EXPECT_EQ(disk_write(0, dma_buffer, dma_sector, 1), RES_OK);
            registers.STA = SDMMC_FLAG_DATAEND;
        }
        return Poll(now, cancel, copied);
    }
    uint32_t copied = 0;
};
TEST_F(UsbCopyIoTest, RealFatFsFragmentedSourceCopiesExactBytesWithBusyCompletions) {
    PrepareCopy(true);
    usb_busy = 4;
    card_busy = 3;
    Result result = Result::Busy;
    for (unsigned now = 0; now < 200 && result == Result::Busy; ++now)
        result = Step(now);
    ASSERT_EQ(result, Result::Done);
    EXPECT_EQ(copied, data.size());
    EXPECT_EQ(writes, 4);
    FIL file{};
    ASSERT_EQ(f_open(&file, "0:/Output.part", FA_READ), FR_OK);
    EXPECT_EQ(f_size(&file), data.size());
    std::vector<uint8_t> actual(data.size());
    UINT read = 0;
    ASSERT_EQ(f_read(&file, actual.data(), static_cast<UINT>(actual.size()), &read), FR_OK);
    EXPECT_EQ(actual, data);
    EXPECT_EQ(f_close(&file), FR_OK);
    EXPECT_EQ(sd_resets, 0);
    EXPECT_EQ(usb_aborts, 0);
}
TEST_F(UsbCopyIoTest, CancelDrainsUsbAndDoesNotStartSd) {
    PrepareCopy();
    usb_busy = 3;
    EXPECT_EQ(Step(0), Result::Busy);
    EXPECT_EQ(Step(1, true), Result::Busy);
    EXPECT_EQ(writes, 0);
    EXPECT_EQ(Step(2, true), Result::Busy);
    EXPECT_EQ(Step(3, true), Result::Cancelled);
    EXPECT_EQ(writes, 0);
}
TEST_F(UsbCopyIoTest, CancelDrainsSdAndCardBeforeReleasingBuffer) {
    PrepareCopy();
    EXPECT_EQ(Step(0), Result::Busy);
    EXPECT_EQ(Step(1), Result::Busy);
    sd_stall = true;
    EXPECT_EQ(Step(2, true), Result::Busy);
    EXPECT_NE(dma_buffer, nullptr);
    sd_stall = false;
    card_busy = 2;
    EXPECT_EQ(Step(3, true), Result::Busy);
    EXPECT_EQ(copied, 0);
    EXPECT_EQ(Step(4, true), Result::Busy);
    EXPECT_EQ(Step(5, true), Result::Busy);
    EXPECT_EQ(Step(6, true), Result::Cancelled);
    EXPECT_EQ(copied, 512);
    EXPECT_EQ(sd_resets, 0);
}
TEST_F(UsbCopyIoTest, UsbDeadlineAcrossWrapResetsOnlyUsb) {
    PrepareCopy();
    usb_busy = 100;
    EXPECT_EQ(Step(UINT32_MAX - 100), Result::Busy);
    EXPECT_EQ(Step(899, true), Result::Error);
    EXPECT_EQ(usb_aborts, 1);
    EXPECT_EQ(sd_resets, 0);
    EXPECT_EQ(copied, 0);
}
TEST_F(UsbCopyIoTest, SdTimeoutQuarantinesBeforeBufferRelease) {
    PrepareCopy();
    EXPECT_EQ(Step(0), Result::Busy);
    EXPECT_EQ(Step(1), Result::Busy);
    sd_stall = true;
    EXPECT_EQ(Step(1001, true), Result::Error);
    EXPECT_EQ(sd_resets, 1);
    EXPECT_TRUE(quarantined);
    EXPECT_TRUE(DestinationFailed());
    EXPECT_EQ(copied, 0);
    EXPECT_EQ(usb_aborts, 0);
}
TEST_F(UsbCopyIoTest, UsbFaultNeverReportsSuccess) {
    PrepareCopy();
    usb_error = true;
    EXPECT_EQ(Step(0), Result::Error);
    EXPECT_EQ(usb_aborts, 1);
}
}  // namespace

TEST_F(UsbCopyIoTest, SdCommandFailureResetsAndQuarantines) {
    PrepareCopy();
    write_error = true;
    EXPECT_EQ(Step(0), Result::Busy);
    EXPECT_EQ(Step(1), Result::Error);
    EXPECT_EQ(sd_resets, 1);
    EXPECT_TRUE(quarantined);
}

TEST_F(UsbCopyIoTest, SdDataErrorBypassesHalErrorWaitAndRetiresDma) {
    PrepareCopy();
    EXPECT_EQ(Step(0), Result::Busy);
    EXPECT_EQ(Step(1), Result::Busy);
    sd_stall = true;
    registers.STA = SDMMC_FLAG_DCRCFAIL;
    EXPECT_EQ(Step(2, true), Result::Error);
    EXPECT_EQ(sd_resets, 1);
    EXPECT_TRUE(DestinationFailed());
    EXPECT_EQ(copied, 0);
    EXPECT_EQ(Step(3, true), Result::Error);
    EXPECT_EQ(sd_resets, 1);
}
