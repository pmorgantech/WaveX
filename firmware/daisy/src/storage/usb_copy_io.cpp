#include "usb_copy_io.hpp"

#include "config/hardware_config.h"
#include "stm32h7xx_hal.h"
extern "C" {
uint32_t __real_SDMMC_CmdWriteSingleBlock(SDMMC_TypeDef*, uint32_t);
uint32_t __real_SDMMC_CmdSendStatus(SDMMC_TypeDef*, uint32_t);
}
namespace {
bool bounded_commands = false;
// The DMA starter and card-status query otherwise use the vendor's multi-second
// response budget. Bound only this exclusive import owner's command polling.
uint32_t Command(SDMMC_TypeDef* sd, uint32_t argument, uint32_t command) {
    SDMMC_CmdInitTypeDef config{};
    config.Argument = argument;
    config.CmdIndex = command;
    config.Response = SDMMC_RESPONSE_SHORT;
    config.WaitForInterrupt = SDMMC_WAIT_NO;
    config.CPSM = SDMMC_CPSM_ENABLE;
    SDMMC_SendCommand(sd, &config);
    return SDMMC_GetCmdResp1(sd, command, 1);
}
}  // namespace
extern "C" uint32_t __wrap_SDMMC_CmdWriteSingleBlock(SDMMC_TypeDef* sd, uint32_t argument) {
    return bounded_commands ? Command(sd, argument, SDMMC_CMD_WRITE_SINGLE_BLOCK)
                            : __real_SDMMC_CmdWriteSingleBlock(sd, argument);
}
extern "C" uint32_t __wrap_SDMMC_CmdSendStatus(SDMMC_TypeDef* sd, uint32_t argument) {
    return bounded_commands ? Command(sd, argument, SDMMC_CMD_SEND_STATUS)
                            : __real_SDMMC_CmdSendStatus(sd, argument);
}
#if WAVEX_DAISY_USB_HOST_ENABLED && WAVEX_DAISY_SD_CARD_ENABLED && \
    (WAVEX_DAISY_SD_CARD_BACKEND == 1)
#include "sd_sdio.h"

#include "file_sector_map.hpp"
#include "usb_host_storage.hpp"
#include <algorithm>
#include <cstring>
extern "C" SD_HandleTypeDef hsd1;
namespace WaveX::Storage::UsbCopyIo {
namespace {
FileSectorMap source_map, target_map;
// SDMMC IDMA owns dedicated complete cache lines in AXI SRAM. USB has its own
// non-cacheable D2 bounce buffer; never point SDMMC at USB's D2 storage.
alignas(32) uint8_t sector_data[512];
enum class Phase { Read, Write, Data, Card, Done, Failed };
Phase phase = Phase::Done;
uint32_t total = 0, done = 0, started = 0;
bool cancelling = false, sd_failed = false, irq_disabled = false, read_started = false;
uint32_t irq_enabled = 0;
static_assert(_MIN_SS == 512 && _MAX_SS == 512 && !_FS_EXFAT,
              "Extent mapping requires FAT12/16/32, 512-byte sectors");
bool Map(FIL& file, FileSectorMap& map, uint32_t bytes, uint8_t drive) {
    map.Clear();
    auto* fs = file.obj.fs;
    if (!fs || fs->drv != drive || !fs->csize)
        return false;
    const uint32_t cluster_bytes = uint32_t{fs->csize} * 512u;
    for (uint32_t offset = 0; offset < bytes; offset += cluster_bytes) {
        // A position inside the cluster, not on its preceding end boundary.
        if (f_lseek(&file, offset + 1) != FR_OK || f_tell(&file) != offset + 1 || file.clust < 2 ||
            file.clust >= fs->n_fatent)
            return false;
        const uint64_t lba = uint64_t{fs->database} + uint64_t{file.clust - 2} * fs->csize;
        const uint32_t count = std::min<uint32_t>(fs->csize, (bytes - offset + 511) / 512);
        if (lba > UINT32_MAX || !map.Append(static_cast<uint32_t>(lba), count))
            return false;
    }
    return true;
}
void Release() {
    bounded_commands = false;
    if (irq_disabled && !sd_failed) {
        HAL_NVIC_ClearPendingIRQ(SDMMC1_IRQn);
        if (irq_enabled)
            HAL_NVIC_EnableIRQ(SDMMC1_IRQn);
    }
    irq_disabled = false;
}
Result Fail(bool sd) {
    if (sd) {
        HAL_NVIC_DisableIRQ(SDMMC1_IRQn);
        __HAL_RCC_SDMMC1_FORCE_RESET();
        __DSB();
        __HAL_RCC_SDMMC1_RELEASE_RESET();
        hsd1.State = HAL_SD_STATE_RESET;
        sd_failed = true;
        SdSdio::Quarantine();
    } else {
        UsbHostStorage::AbortRead();
    }
    phase = Phase::Failed;
    Release();
    return Result::Error;
}
Result Finish() {
    phase = Phase::Done;
    Release();
    return cancelling ? Result::Cancelled : Result::Done;
}
}  // namespace
bool Prepare(FIL& source, FIL& destination, uint32_t bytes) {
    sd_failed = cancelling = false;
    total = bytes;
    done = 0;
    phase = Phase::Done;
    if (!bytes || SdSdio::Quarantined() || f_lseek(&destination, bytes) != FR_OK ||
        f_tell(&destination) != bytes || f_sync(&destination) != FR_OK ||
        !Map(source, source_map, bytes, 1) || !Map(destination, target_map, bytes, 0))
        return false;
    phase = Phase::Read;
    read_started = false;
    return true;
}
Result Poll(uint32_t now, bool cancel, uint32_t& copied) {
    cancelling |= cancel;
    copied = done;
    uint32_t lba = 0;
    if (phase == Phase::Done)
        return cancelling ? Result::Cancelled : Result::Done;
    if (phase == Phase::Failed)
        return Result::Error;
    if (phase == Phase::Read) {
        if (!read_started) {
            if (cancelling || done == total)
                return Finish();
            started = now;
            read_started = true;
        }
        if (uint32_t(now - started) >= 1000 || !source_map.Locate(done / 512, lba))
            return Fail(false);
        const auto result = UsbHostStorage::ReadSector(lba, sector_data);
        if (result == UsbHostStorage::ReadResult::Error)
            return Fail(false);
        if (result == UsbHostStorage::ReadResult::Done) {
            if (cancelling)
                return Finish();
            if (total - done < 512)
                std::memset(sector_data + (total - done), 0, 512 - (total - done));
            phase = Phase::Write;
        }
        return Result::Busy;
    }
    if (phase == Phase::Write) {
        if (cancelling)
            return Finish();
        if (!target_map.Locate(done / 512, lba))
            return Fail(true);
        if (!irq_disabled) {
            irq_enabled = NVIC_GetEnableIRQ(SDMMC1_IRQn);
            HAL_NVIC_DisableIRQ(SDMMC1_IRQn);
            irq_disabled = true;
        }
        bounded_commands = true;
        SCB_CleanDCache_by_Addr(reinterpret_cast<uint32_t*>(sector_data), sizeof(sector_data));
        __DSB();
        started = now;
        if (HAL_SD_WriteBlocks_DMA(&hsd1, sector_data, lba, 1) != HAL_OK)
            return Fail(true);
        phase = Phase::Data;
        return Result::Busy;
    }
    if (uint32_t(now - started) >= 1000)
        return Fail(true);
    if (phase == Phase::Data) {
        const auto status = hsd1.Instance->STA;
        constexpr uint32_t errors = SDMMC_FLAG_DCRCFAIL | SDMMC_FLAG_DTIMEOUT | SDMMC_FLAG_RXOVERR |
                                    SDMMC_FLAG_TXUNDERR | SDMMC_FLAG_IDMATE;
        if ((status & errors) || hsd1.ErrorCode)
            return Fail(true);
        if (status & SDMMC_FLAG_DATAEND) {
            // Successful single-block HAL completion has no stop-command wait.
            // Error handling is ours; never enter HAL's blocking error branch.
            HAL_SD_IRQHandler(&hsd1);
            phase = Phase::Card;
        }
        return Result::Busy;
    }
    const auto state = HAL_SD_GetCardState(&hsd1);
    if (hsd1.ErrorCode)
        return Fail(true);
    if (state != HAL_SD_CARD_TRANSFER)
        return Result::Busy;
    done += std::min<uint32_t>(512, total - done);
    copied = done;
    phase = Phase::Read;
    read_started = false;
    return (done == total || cancelling) ? Finish() : Result::Busy;
}
bool DestinationFailed() {
    return sd_failed;
}
}  // namespace WaveX::Storage::UsbCopyIo
#else
namespace WaveX::Storage::UsbCopyIo {
bool Prepare(FIL&, FIL&, uint32_t) {
    return false;
}
Result Poll(uint32_t, bool, uint32_t&) {
    return Result::Error;
}
bool DestinationFailed() {
    return false;
}
}  // namespace WaveX::Storage::UsbCopyIo
#endif
