#include "sd_io_diagnostics.hpp"

#include "config/hardware_config.h"
#include "config/logging_config.h"
#include "sdram_layout.h"

#include <cstdint>
#include <cstring>

// WAVEX_SRAM_DEBUG is a firmware-target definition (CMakeLists.txt).
#if defined(WAVEX_SRAM_DEBUG) && WAVEX_SRAM_DEBUG
#define WAVEX_SRAM_DEBUG_IMAGE 1
#else
#define WAVEX_SRAM_DEBUG_IMAGE 0
#endif

#if WAVEX_DAISY_SD_CARD_ENABLED && (WAVEX_DAISY_SD_CARD_BACKEND == 1)
#include "comm/log_ring.h"
#include "diskio.h"
#include "sd_sdio.h"
#include "stm32h7xx_hal.h"
#include "sys/system.h"

extern "C" {
extern SD_HandleTypeDef hsd1;
DRESULT __real_disk_read(BYTE, BYTE*, DWORD, UINT);
DRESULT __real_disk_write(BYTE, const BYTE*, DWORD, UINT);
void __real_HAL_SD_IRQHandler(SD_HandleTypeDef*);
}

namespace WaveX::Storage::SdIo {
namespace {
FirstFailure capture;
bool reported = false;
#if WAVEX_DEBUG_HARNESS_ENABLED
bool bounce_enabled = false;
bool gap_enabled = false;
bool alignment_guard_off = false;
#endif
#if WAVEX_DEBUG_HARNESS_ENABLED || WAVEX_SRAM_DEBUG_IMAGE
// Foreground-owned AXI SRAM, no shared cache lines. The SRAM debug image keeps
// it in AXI through wavex_sram_debug.lds; sd_diskio does its cache maintenance.
// Used by the bounce experiment and the SRAM debug image's D2 reachability.
alignas(32) uint8_t bounce[4096];
#endif

// The alignment bounce lives in its own SDRAM partition (sdram_layout.h): AXI
// SRAM has no 4 KiB to spare. IDMA reaches SDRAM, and sd_diskio cleans and
// invalidates it like any other buffer.
uint8_t* const sdram_bounce = reinterpret_cast<uint8_t*>(WaveX::SdramLayout::kSdBounceBase);
constexpr UINT kSdramBounceBlocks = WaveX::SdramLayout::kSdBounceBytes / 512u;
uint32_t bounced_reads = 0;
uint32_t bounced_writes = 0;

// SDMMC1's IDMA ignores address bits [1:0] (IDMABASE0 reads 0x24000002 back as
// 0x24000000, checked over SWD 2026-12-09), so a buffer that is not word
// aligned transfers 1-3 bytes away from where FatFs asked. FatFs' direct
// multi-sector path hands over user buffer + partial-sector head, which is any
// alignment. Reads also need whole cache lines: libDaisy's SD_read invalidates
// every line the buffer touches, discarding an interrupt's write to a
// neighbour that shares the first or last line during the transfer.
bool NeedsAlignmentBounce(bool write, const BYTE* buffer) {
    const auto address = reinterpret_cast<uintptr_t>(buffer);
    return write ? (address & 3u) != 0 : (address & 31u) != 0;
}

// Copies through a bounce buffer in chunks, so any count works.
DRESULT BounceTransfer(
    uint8_t* via, UINT via_blocks, bool write, BYTE drive, BYTE* buffer, DWORD sector, UINT count) {
    while (count > 0) {
        const UINT n = count < via_blocks ? count : via_blocks;
        if (write)
            std::memcpy(via, buffer, n * 512u);
        const auto result = write ? __real_disk_write(drive, via, sector, n)
                                  : __real_disk_read(drive, via, sector, n);
        if (result != RES_OK)
            return result;
        if (!write)
            std::memcpy(buffer, via, n * 512u);
        buffer += n * 512u;
        sector += n;
        count -= n;
    }
    return RES_OK;
}

#if WAVEX_SRAM_DEBUG_IMAGE
// The SRAM debug image spills ordinary .bss into D2 SRAM (wavex_sram_debug.lds),
// which SDMMC1's IDMA cannot reach: the transfer fails with IDMATE. Anything
// outside AXI SRAM and SDRAM goes through bounce instead, so a new SD-facing
// object does not have to be listed in the linker script. Production keeps
// all .bss in AXI SRAM and never compiles this.
bool IdmaReachable(const BYTE* buffer, UINT count) {
    const auto begin = reinterpret_cast<uintptr_t>(buffer);
    const auto end = begin + count * 512u;
    const auto within = [&](uintptr_t lo, uintptr_t size) {
        return begin >= lo && end <= lo + size;
    };
    return within(D1_AXISRAM_BASE, 512u * 1024u) || within(0xC0000000u, 64u * 1024u * 1024u);
}
#endif

// PRIMASK restoration also works when called with interrupts already masked.
struct Guard {
    uint32_t saved = __get_PRIMASK();
    Guard() { __disable_irq(); }
    ~Guard() { __set_PRIMASK(saved); }
};

Registers ReadRegisters(const SD_HandleTypeDef& sd) {
    Registers r;
    if (sd.Instance) {
        r.status = sd.Instance->STA;
        r.remaining = sd.Instance->DCOUNT;
        r.dma = sd.Instance->IDMACTRL;
        r.buffer = sd.Instance->IDMABASE0;
        r.clock = sd.Instance->CLKCR;
        r.command = sd.Instance->CMD;
        r.argument = sd.Instance->ARG;
        r.response = sd.Instance->RESP1;
    }
    r.error = sd.ErrorCode;
    r.state = static_cast<uint32_t>(sd.State);
    r.context = sd.Context;
    return r;
}
}  // namespace

// Only Finish publishes first_ and only in foreground context. The IRQ owns
// the in-flight observation, so foreground readers need no interrupt mask.
Failure Snapshot() {
    return capture.Snapshot();
}
void Reset() {
    Guard guard;
    capture.Reset();
    reported = false;
    bounced_reads = 0;
    bounced_writes = 0;
}
BounceCounts Bounces() {
    return {bounced_reads, bounced_writes};
}
#if WAVEX_DEBUG_HARNESS_ENABLED
uint32_t Experiment() {
    return (bounce_enabled ? 1u : 0u) | (gap_enabled ? 4u : 0u) | (alignment_guard_off ? 8u : 0u) |
           ((hsd1.Instance->CLKCR & SDMMC_CLKCR_HWFC_EN) ? 2u : 0u);
}
bool ConfigureExperiment(uint32_t mode) {
    if (mode > 15 || hsd1.State != HAL_SD_STATE_READY ||
        (hsd1.Instance->STA & (SDMMC_FLAG_DPSMACT | SDMMC_FLAG_CMDACT)))
        return false;
    bounce_enabled = (mode & 1u) != 0;
    gap_enabled = (mode & 4u) != 0;
    alignment_guard_off = (mode & 8u) != 0;
    hsd1.Init.HardwareFlowControl =
        (mode & 2u) ? SDMMC_HARDWARE_FLOW_CONTROL_ENABLE : SDMMC_HARDWARE_FLOW_CONTROL_DISABLE;
    MODIFY_REG(hsd1.Instance->CLKCR, SDMMC_CLKCR_HWFC_EN, hsd1.Init.HardwareFlowControl);
    return true;
}
#endif
void Report() {
    if (reported || !capture.HasFailure())
        return;
    const auto f = Snapshot();
    reported = true;
    WaveX::Log::PrintLine(
        "SDIO_FAIL seq=%lu op=%c drive=%u lba=%lu blocks=%lu buf=%08lx ms=%lu result=%lu irq=%u",
        f.sequence,
        f.write ? 'W' : 'R',
        f.drive,
        f.sector,
        f.count,
        f.buffer,
        f.elapsed_ms,
        f.result,
        f.irq);
    const auto& r = f.registers;
    WaveX::Log::PrintLine(
        "SDIO_REG hal=%08lx state=%lu ctx=%08lx sta=%08lx remain=%lu dma=%08lx base=%08lx "
        "clk=%08lx cmd=%08lx arg=%08lx resp=%08lx",
        r.error,
        r.state,
        r.context,
        r.status,
        r.remaining,
        r.dma,
        r.buffer,
        r.clock,
        r.command,
        r.argument,
        r.response);
}

DRESULT Transfer(bool write, BYTE drive, BYTE* buffer, DWORD sector, UINT count) {
    if (drive == 0 && SdSdio::Quarantined())
        return RES_NOTRDY;
    if (drive != 0)
        return write ? __real_disk_write(drive, buffer, sector, count)
                     : __real_disk_read(drive, buffer, sector, count);
#if WAVEX_DEBUG_HARNESS_ENABLED
    // Diagnostic only: audio IRQs remain enabled; this is never callback code.
    if (gap_enabled)
        daisy::System::DelayUs(100);
#endif
    const uint32_t start = HAL_GetTick();
    {
        Guard guard;
        capture.Begin(write, drive, sector, count, reinterpret_cast<uint32_t>(buffer));
    }
    bool through_bounce = false;
#if WAVEX_DEBUG_HARNESS_ENABLED
    // The bounce experiment keeps its original reach: single-chunk transfers.
    through_bounce = bounce_enabled && count > 0 && count <= sizeof(bounce) / 512u;
#endif
#if WAVEX_SRAM_DEBUG_IMAGE
    through_bounce = through_bounce || (count > 0 && !IdmaReachable(buffer, count));
#endif
    bool misaligned = count > 0 && !through_bounce && NeedsAlignmentBounce(write, buffer);
#if WAVEX_DEBUG_HARNESS_ENABLED
    misaligned = misaligned && !alignment_guard_off;
#endif
    DRESULT result;
    if (misaligned) {
        ++(write ? bounced_writes : bounced_reads);
        result =
            BounceTransfer(sdram_bounce, kSdramBounceBlocks, write, drive, buffer, sector, count);
    }
#if WAVEX_DEBUG_HARNESS_ENABLED || WAVEX_SRAM_DEBUG_IMAGE
    else if (through_bounce)
        result = BounceTransfer(bounce, sizeof(bounce) / 512u, write, drive, buffer, sector, count);
#endif
    else
        result = write ? __real_disk_write(drive, buffer, sector, count)
                       : __real_disk_read(drive, buffer, sector, count);
    {
        Guard guard;
        capture.Finish(static_cast<uint32_t>(result), HAL_GetTick() - start, ReadRegisters(hsd1));
    }
    return result;
}

void Irq(SD_HandleTypeDef* sd) {
    // Capture pre-HAL registers: HAL clears flags and disables IDMA in its ISR.
    // Include DATAEND because STOP_TRANSMISSION itself may fail in this branch.
    const auto before = ReadRegisters(*sd);
    __real_HAL_SD_IRQHandler(sd);
    constexpr uint32_t errors = SDMMC_FLAG_DCRCFAIL | SDMMC_FLAG_DTIMEOUT | SDMMC_FLAG_RXOVERR |
                                SDMMC_FLAG_TXUNDERR | SDMMC_FLAG_IDMATE;
    if (sd == &hsd1 && ((before.status & errors) || sd->ErrorCode)) {
        auto failure = before;
        failure.error = sd->ErrorCode;
        capture.ObserveIrq(failure);
    }
}
}  // namespace WaveX::Storage::SdIo

extern "C" DRESULT __wrap_disk_read(BYTE d, BYTE* b, DWORD s, UINT n) {
    return WaveX::Storage::SdIo::Transfer(false, d, b, s, n);
}
extern "C" DRESULT __wrap_disk_write(BYTE d, const BYTE* b, DWORD s, UINT n) {
    return WaveX::Storage::SdIo::Transfer(true, d, const_cast<BYTE*>(b), s, n);
}
extern "C" void __wrap_HAL_SD_IRQHandler(SD_HandleTypeDef* sd) {
    WaveX::Storage::SdIo::Irq(sd);
}
#else
// Keep linker wrapping valid in builds that omit the SDMMC backend.
#include "diskio.h"
#include "stm32h7xx_hal.h"
extern "C" DRESULT __real_disk_read(BYTE, BYTE*, DWORD, UINT);
extern "C" DRESULT __real_disk_write(BYTE, const BYTE*, DWORD, UINT);
extern "C" void __real_HAL_SD_IRQHandler(SD_HandleTypeDef*);
extern "C" DRESULT __wrap_disk_read(BYTE d, BYTE* b, DWORD s, UINT n) {
    return __real_disk_read(d, b, s, n);
}
extern "C" DRESULT __wrap_disk_write(BYTE d, const BYTE* b, DWORD s, UINT n) {
    return __real_disk_write(d, b, s, n);
}
extern "C" void __wrap_HAL_SD_IRQHandler(SD_HandleTypeDef* sd) {
    __real_HAL_SD_IRQHandler(sd);
}
#endif
