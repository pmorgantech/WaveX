#include "hid/usb.h"
#include "per/sdmmc.h"
#include "stm32h7xx_hal.h"
#include "sys/fatfs.h"
#include "sys/system.h"

#if SD_PRODUCTION_WRAPPERS
#include "storage/sd_io_diagnostics.hpp"
#endif
#if SD_HARDWARE_MODE > 0
#include "daisy_seed.h"
#endif
#if SD_PRODUCTION_MOUNT
#include "storage/sd_sdio.h"
#endif

#if SD_PRODUCTION_PROBE
#include "storage/sd_write_probe.hpp"
#endif

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstring>

extern "C" SD_HandleTypeDef hsd1;
extern "C" uint32_t _ssram1_bss, _esram1_bss;

namespace {
#if SD_HARDWARE_MODE == 0
daisy::System platform;
#endif
daisy::UsbHandle usb;
#if SD_PRODUCTION_MOUNT || SD_HARDWARE_MODE > 0
daisy::DaisySeed seed;
#endif
#if !SD_PRODUCTION_MOUNT
daisy::SdmmcHandler sd;
alignas(32) daisy::FatFSInterface fs;
#endif
#if !SD_PRODUCTION_PROBE
FATFS* mounted_fs = nullptr;
#endif
#if SD_PRODUCTION_PROBE
alignas(32) WaveX::Storage::SdWriteProbe probe;
#else
alignas(32) FIL file;
alignas(32) uint8_t buffer[4096 + 64];
#endif
char report[384];
std::atomic<bool> requested{false};
#if SD_EXECUTE_QSPI
std::atomic<bool> boot_requested{false};
#endif
static_assert(std::atomic<bool>::is_always_lock_free);

// USB/D2 state must be cleared after SystemInit enables D2, before constructors.
void Prepare() {
#if SD_HARDWARE_MODE > 0 && !SD_EXECUTE_QSPI
    // Direct SWD launch has not run the bootloader's peripheral setup.
    daisy::System::InitBackupSram();
    daisy::boot_info.status = daisy::System::BootInfo::Type::INVALID;
    daisy::boot_info.data = 0;
    daisy::boot_info.version = daisy::System::BootInfo::Version::NONE;
#endif
    for (auto* p = &_ssram1_bss; p < &_esram1_bss; ++p) {
        *p = 0;
    }
}
__attribute__((section(".preinit_array"), used)) void (*const prepare)() = Prepare;

#if SD_HARDWARE_MODE == 2
std::atomic<uint32_t> audio_blocks{0}, callback_max_cycles{0};
static_assert(std::atomic<uint32_t>::is_always_lock_free);
#if SD_CALLBACK_READ > 0
constexpr uint32_t kReadWords = 32768;  // 128 KiB, beyond the data-cache capacity.
#if SD_CALLBACK_READ == 1
alignas(32) volatile uint32_t read_storage[kReadWords];
#endif
const volatile uint32_t* read_source = nullptr;
uint32_t read_offset = 0;  // ISR-owned, one cache line per read.
std::atomic<uint32_t> read_checksum{0};
#endif
void Silence(daisy::AudioHandle::InputBuffer, daisy::AudioHandle::OutputBuffer out, size_t frames) {
    const uint32_t start = DWT->CYCCNT;
#if SD_COLD_ICACHE
    // Diagnostic stress only: force instruction refills around SD transfers.
    // CMSIS supplies the required DSB/ISB sequence; data cache is unchanged.
    SCB_InvalidateICache();
#endif
    for (size_t i = 0; i < frames; ++i) {
        out[0][i] = 0.0f;
        out[1][i] = 0.0f;
    }
#if SD_CALLBACK_READ > 0
    uint32_t sum = read_checksum.load(std::memory_order_relaxed);
    for (unsigned i = 0; i < 256; ++i) {
        sum += read_source[read_offset];
        read_offset = (read_offset + 8) % kReadWords;
    }
    read_checksum.store(sum, std::memory_order_relaxed);
#endif
#if SD_CALLBACK_US > 0
    // Diagnostic-only synthetic ISR occupancy. No storage, heap or peripherals;
    // capped at half the 1 ms block period. Never used by the production image.
    while (static_cast<uint32_t>(DWT->CYCCNT - start) < SD_CALLBACK_US * 480u) {
        __NOP();
    }
#endif
    audio_blocks.fetch_add(1, std::memory_order_relaxed);
    const uint32_t elapsed = DWT->CYCCNT - start;
    // Single ISR writer; foreground only reads the maximum.
    if (elapsed > callback_max_cycles.load(std::memory_order_relaxed)) {
        callback_max_cycles.store(elapsed, std::memory_order_relaxed);
    }
}
#endif

void Receive(uint8_t* data, uint32_t* size) {
#if SD_EXECUTE_QSPI
    // Same recovery token as the application; serviced between complete suites.
    static constexpr char token[] = "WAVEX-ENTER-DFU";
    static size_t matched = 0;  // USB callback owns the parser.
#endif
    for (uint32_t i = 0; i < *size; ++i) {
#if SD_EXECUTE_QSPI
        matched = data[i] == token[matched] ? matched + 1 : (data[i] == token[0] ? 1 : 0);
        if (matched == sizeof(token) - 1) {
            matched = 0;
            boot_requested.store(true, std::memory_order_relaxed);
        }
#endif
        if (data[i] == 'r') {
            requested.store(true, std::memory_order_relaxed);
        }
    }
}

void Print(const char* format, ...) {
    va_list args;
    va_start(args, format);
    vsnprintf(report, sizeof(report), format, args);
    va_end(args);
    const auto start = daisy::System::GetNow();
    while (usb.TransmitInternal(reinterpret_cast<uint8_t*>(report), strlen(report)) !=
           daisy::UsbHandle::Result::OK) {
        if (daisy::System::GetNow() - start > 1000) {
            return;
        }
        daisy::System::Delay(1);
    }
    // Keep the static TX buffer alive until the short USB transfer completes.
    daisy::System::Delay(20);
}

#if !SD_PRODUCTION_PROBE
uint8_t Pattern(uint32_t offset, uint32_t seed) {
    uint32_t value = offset ^ (seed * 0x9e3779b9u);
    value ^= value >> 16;
    value *= 0x7feb352du;
    value ^= value >> 15;
    return static_cast<uint8_t>(value);
}

#endif

bool Fail(const char* phase, FRESULT result, uint32_t offset) {
    // Snapshot before any other filesystem operation can change the error.
    Print("FAIL phase=%s fatfs=%u offset=%lu hal=0x%08lx sta=0x%08lx dcount=%lu clkcr=0x%08lx\r\n",
          phase,
          unsigned(result),
          static_cast<unsigned long>(offset),
          static_cast<unsigned long>(hsd1.ErrorCode),
          static_cast<unsigned long>(SDMMC1->STA),
          static_cast<unsigned long>(SDMMC1->DCOUNT),
          static_cast<unsigned long>(SDMMC1->CLKCR));
#if SD_PRODUCTION_WRAPPERS
    const auto fault = WaveX::Storage::SdIo::Snapshot();
    Print(
        "FIRST valid=%u irq=%u op=%c lba=%lu count=%lu buffer=%08lx hal=%08lx sta=%08lx "
        "remaining=%lu ms=%lu\r\n",
        unsigned(fault.valid),
        unsigned(fault.irq),
        fault.write ? 'W' : 'R',
        static_cast<unsigned long>(fault.sector),
        static_cast<unsigned long>(fault.count),
        static_cast<unsigned long>(fault.buffer),
        static_cast<unsigned long>(fault.registers.error),
        static_cast<unsigned long>(fault.registers.status),
        static_cast<unsigned long>(fault.registers.remaining),
        static_cast<unsigned long>(fault.elapsed_ms));
#endif
    return false;
}

struct Case {
    uint32_t bytes;
    uint32_t chunk;
    uint32_t shift;
    uint32_t prefix;
};
constexpr Case cases[] = {
    {8 * 1024 * 1024, 4096, 0, 0},
    {1024 * 1024, 512, 4, 44},
    {1024 * 1024, 512, 0, 0},
    {1024 * 1024, 512, 4, 0},
    {1024 * 1024, 512, 0, 44},
};

#if SD_PRODUCTION_PROBE
bool RunCase(const Case& test, unsigned round, unsigned index) {
    Print("CASE round=%u case=%u bytes=%lu chunk=%lu shift=%lu prefix=%lu production_probe=1\r\n",
          round,
          index,
          static_cast<unsigned long>(test.bytes),
          static_cast<unsigned long>(test.chunk),
          static_cast<unsigned long>(test.shift),
          static_cast<unsigned long>(test.prefix));
    if (!probe.Begin(test.bytes, test.chunk, test.shift, test.prefix, 0, SD_RECORDINGS_DIR, 0)) {
        return Fail("probe-begin", FR_NOT_READY, 0);
    }
    const auto start = daisy::System::GetNow();
    while (probe.Busy()) {
        probe.Pump();
        if (daisy::System::GetNow() - start > 120000) {
            return Fail("probe-timeout", FR_TIMEOUT, 0);
        }
    }
    char status[320];
    probe.Status(status, sizeof(status), 0);
    Print("PROBE %s\r\n", status);
    char expected[24];
    snprintf(expected,
             sizeof(expected),
             " phase=%u ",
             unsigned(WaveX::Storage::SdWriteProbe::Phase::Done));
    if (!strstr(status, expected)) {
        return Fail("probe", FR_DISK_ERR, 0);
    }
    Print("PASS round=%u case=%u verified=%lu elapsed_ms=%lu\r\n",
          round,
          index,
          static_cast<unsigned long>(test.bytes),
          static_cast<unsigned long>(daisy::System::GetNow() - start));
    return true;
}
#else
bool RunCase(const Case& test, unsigned round, unsigned index) {
    char path[64];
    FRESULT result = FR_EXIST;
    // Never overwrite an existing file, including evidence from a failed run.
    for (unsigned n = 0; n < 1000 && result == FR_EXIST; ++n) {
        snprintf(path,
                 sizeof(path),
                 SD_RECORDINGS_DIR ? "0:/wavex/recordings/WXSD%03u.TMP" : "0:/WXSD%03u.TMP",
                 n);
        result = f_open(&file, path, FA_WRITE | FA_CREATE_NEW);
    }
    if (result != FR_OK) {
        return Fail("create", result, 0);
    }
    mounted_fs = file.obj.fs;
    Print(
        "CASE round=%u case=%u path=%s bytes=%lu chunk=%lu shift=%lu prefix=%lu buffer=0x%08lx\r\n",
        round,
        index,
        path,
        static_cast<unsigned long>(test.bytes),
        static_cast<unsigned long>(test.chunk),
        static_cast<unsigned long>(test.shift),
        static_cast<unsigned long>(test.prefix),
        reinterpret_cast<unsigned long>(buffer + test.shift));
    const uint32_t seed = 1 + round * 5 + index;
    const uint32_t total = test.bytes + test.prefix;
    const auto start = daisy::System::GetNow();
    uint8_t* data = buffer + test.shift;
    uint32_t offset = 0;
    while (offset < total) {
        uint32_t size = offset == 0 && test.prefix ? test.prefix : test.chunk;
        if (size > total - offset) {
            size = total - offset;
        }
        for (uint32_t i = 0; i < size; ++i) {
            data[i] = Pattern(offset + i, seed);
        }
        UINT done = 0;
        result = f_write(&file, data, size, &done);
        if (result != FR_OK || done != size) {
            return Fail("write", result, offset);
        }
        offset += size;
    }
    result = f_sync(&file);
    if (result != FR_OK) {
        return Fail("sync", result, total);
    }
    result = f_close(&file);
    if (result != FR_OK) {
        return Fail("close-write", result, total);
    }
    // Unmount/remount discards FatFS's sector cache as well as FIL's buffer.
    result = f_mount(nullptr, "0:/", 0);
    if (result == FR_OK) {
        result = f_mount(mounted_fs, "0:/", 1);
    }
    if (result != FR_OK) {
        return Fail("remount", result, 0);
    }
    result = f_open(&file, path, FA_READ);
    if (result != FR_OK) {
        return Fail("reopen", result, 0);
    }
    if (f_size(&file) != total) {
        return Fail("size", FR_INT_ERR, f_size(&file));
    }
    for (offset = 0; offset < total;) {
        const uint32_t size = total - offset < 4096 ? total - offset : 4096;
        memset(buffer, 0xa5, sizeof(buffer));
        UINT done = 0;
        result = f_read(&file, buffer, size, &done);
        if (result != FR_OK || done != size) {
            return Fail("read", result, offset);
        }
        for (uint32_t i = 0; i < size; ++i) {
            if (buffer[i] != Pattern(offset + i, seed)) {
                Print("MISMATCH expected=%u actual=%u\r\n",
                      unsigned(Pattern(offset + i, seed)),
                      unsigned(buffer[i]));
                return Fail("verify", FR_INT_ERR, offset + i);
            }
        }
        offset += size;
    }
    result = f_close(&file);
    if (result != FR_OK) {
        return Fail("close-read", result, total);
    }
    result = f_unlink(path);
    if (result != FR_OK) {
        return Fail("remove", result, total);
    }
    Print("PASS round=%u case=%u verified=%lu elapsed_ms=%lu\r\n",
          round,
          index,
          static_cast<unsigned long>(total),
          static_cast<unsigned long>(daisy::System::GetNow() - start));
    return true;
}
#endif
}  // namespace

int main() {
#if SD_HARDWARE_MODE > 0
    seed.Init(true);
#else
    daisy::System::Config config;
    config.Boost();
    platform.Init(config);
#endif
    usb.Init(daisy::UsbHandle::FS_INTERNAL);
    usb.SetReceiveCallback(Receive, daisy::UsbHandle::FS_INTERNAL);
#if !SD_PRODUCTION_MOUNT
    daisy::SdmmcHandler::Config storage;
    storage.Defaults();
    storage.speed = daisy::SdmmcHandler::Speed::STANDARD;
    sd.Init(storage);
#endif
    bool finished = false;
    while (true) {
#if SD_EXECUTE_QSPI
        if (boot_requested.exchange(false, std::memory_order_relaxed)) {
            daisy::System::ResetToBootloader(daisy::System::BootloaderMode::DAISY_INFINITE_TIMEOUT);
        }
#endif
        if (requested.exchange(false, std::memory_order_relaxed) && !finished) {
            finished = true;  // Fresh reset required after either success or failure.
            Print("SD-STANDALONE v1 cpu=480MHz sd=25MHz width=4 caches=on audio=%s link=off\r\n",
                  SD_HARDWARE_MODE == 2 ? "silence" : "off");
            Print(
                "CONFIG wrappers=%u production_mount=%u recordings=%u production_probe=%u "
                "hardware=%u callback_us=%u callback_read=%u cold_icache=%u execution=%s\r\n",
                unsigned(SD_PRODUCTION_WRAPPERS),
                unsigned(SD_PRODUCTION_MOUNT),
                unsigned(SD_RECORDINGS_DIR),
                unsigned(SD_PRODUCTION_PROBE),
                unsigned(SD_HARDWARE_MODE),
                unsigned(SD_CALLBACK_US),
                unsigned(SD_CALLBACK_READ),
                unsigned(SD_COLD_ICACHE),
                SD_EXECUTE_QSPI ? "qspi" : "sram");
#if SD_PRODUCTION_MOUNT
            if (!WaveX::Storage::SdSdio::InitAndMount(seed)) {
                Fail("mount", FR_NOT_READY, 0);
                continue;
            }
#else
            if (fs.Init(daisy::FatFSInterface::Config::MEDIA_SD) != daisy::FatFSInterface::OK) {
                Print("FAIL phase=interface\r\n");
                continue;
            }
            mounted_fs = &fs.GetSDFileSystem();
            const auto result = f_mount(mounted_fs, "0:/", 1);
            if (result != FR_OK) {
                Fail("mount", result, 0);
                continue;
            }
#endif
            Print("IRQ priority=%lu\r\n",
                  static_cast<unsigned long>(NVIC_GetPriority(SDMMC1_IRQn)));
            Print("CARD cid=%08lx:%08lx:%08lx:%08lx clkcr=0x%08lx\r\n",
                  static_cast<unsigned long>(hsd1.CID[0]),
                  static_cast<unsigned long>(hsd1.CID[1]),
                  static_cast<unsigned long>(hsd1.CID[2]),
                  static_cast<unsigned long>(hsd1.CID[3]),
                  static_cast<unsigned long>(SDMMC1->CLKCR));
#if SD_HARDWARE_MODE == 2
#if SD_CALLBACK_READ == 1
            read_source = read_storage;
#elif SD_CALLBACK_READ == 2
            // Existing WaveX application area, read-only. QSPI is already
            // memory-mapped by Seed::Init; no programming or erasing occurs.
            read_source = reinterpret_cast<const volatile uint32_t*>(seed.qspi.GetData(0x40000));
#endif
#if SD_CALLBACK_READ > 0
            Print("READ source=%08lx span=%lu words_per_block=256 stride_bytes=32\r\n",
                  reinterpret_cast<unsigned long>(read_source),
                  static_cast<unsigned long>(kReadWords * sizeof(uint32_t)));
#endif
            seed.SetAudioBlockSize(48);
            seed.SetAudioSampleRate(daisy::SaiHandle::Config::SampleRate::SAI_48KHZ);
            HAL_NVIC_SetPriority(SAI1_IRQn, 5, 0);
            HAL_NVIC_SetPriority(DMA1_Stream0_IRQn, 5, 0);
            HAL_NVIC_SetPriority(DMA1_Stream1_IRQn, 5, 0);
            CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
            DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
            seed.StartAudio(Silence);
#endif
            bool ok = true;
            for (unsigned round = 0; round < 10 && ok; ++round) {
                for (unsigned index = 0; index < sizeof(cases) / sizeof(cases[0]) && ok; ++index) {
#if SD_HARDWARE_MODE == 2
                    const auto blocks_before = audio_blocks.load(std::memory_order_relaxed);
#endif
                    ok = RunCase(cases[index], round, index);
#if SD_HARDWARE_MODE == 2
                    if (ok && audio_blocks.load(std::memory_order_relaxed) == blocks_before) {
                        ok = Fail("audio-not-running", FR_INT_ERR, 0);
                    }
#endif
                }
            }
#if SD_PRODUCTION_WRAPPERS
            if (ok && WaveX::Storage::SdIo::Snapshot().valid) {
                ok = Fail("retained-sd", FR_DISK_ERR, 0);
            }
#endif
#if SD_HARDWARE_MODE == 2
            seed.StopAudio();
            const auto blocks = audio_blocks.load(std::memory_order_relaxed);
            Print("AUDIO blocks=%lu callback_body_max_cycles=%lu\r\n",
                  static_cast<unsigned long>(blocks),
                  static_cast<unsigned long>(callback_max_cycles.load(std::memory_order_relaxed)));
#if SD_CALLBACK_READ > 0
            Print("READ checksum=%08lx\r\n",
                  static_cast<unsigned long>(read_checksum.load(std::memory_order_relaxed)));
#endif
            if (blocks == 0) {
                ok = Fail("audio-not-running", FR_INT_ERR, 0);
            }
#endif
            Print("DONE passed=%u reset_required=1\r\n", unsigned(ok));
        }
        daisy::System::Delay(1);
    }
}
