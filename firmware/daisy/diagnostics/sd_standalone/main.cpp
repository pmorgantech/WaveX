#include "hid/usb.h"
#include "per/sdmmc.h"
#include "stm32h7xx_hal.h"
#include "sys/fatfs.h"
#include "sys/system.h"

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstring>

extern "C" SD_HandleTypeDef hsd1;
extern "C" uint32_t _ssram1_bss, _esram1_bss;

namespace {
daisy::System platform;
daisy::UsbHandle usb;
daisy::SdmmcHandler sd;
alignas(32) daisy::FatFSInterface fs;
alignas(32) FIL file;
alignas(32) uint8_t buffer[4096 + 64];
char report[384];
std::atomic<bool> requested{false};
static_assert(std::atomic<bool>::is_always_lock_free);

// USB/D2 state must be cleared after SystemInit enables D2, before constructors.
void Prepare() {
    for (auto* p = &_ssram1_bss; p < &_esram1_bss; ++p) {
        *p = 0;
    }
}
__attribute__((section(".preinit_array"), used)) void (*const prepare)() = Prepare;

void Receive(uint8_t* data, uint32_t* size) {
    for (uint32_t i = 0; i < *size; ++i) {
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

uint8_t Pattern(uint32_t offset, uint32_t seed) {
    uint32_t value = offset ^ (seed * 0x9e3779b9u);
    value ^= value >> 16;
    value *= 0x7feb352du;
    value ^= value >> 15;
    return static_cast<uint8_t>(value);
}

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

bool RunCase(const Case& test, unsigned round, unsigned index) {
    char path[64];
    FRESULT result = FR_EXIST;
    // Never overwrite an existing file, including evidence from a failed run.
    for (unsigned n = 0; n < 1000 && result == FR_EXIST; ++n) {
        snprintf(path, sizeof(path), "0:/WXSD%03u.TMP", n);
        result = f_open(&file, path, FA_WRITE | FA_CREATE_NEW);
    }
    if (result != FR_OK) {
        return Fail("create", result, 0);
    }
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
    result = f_mount(nullptr, fs.GetSDPath(), 0);
    if (result == FR_OK) {
        result = f_mount(&fs.GetSDFileSystem(), fs.GetSDPath(), 1);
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
}  // namespace

int main() {
    daisy::System::Config config;
    config.Boost();
    platform.Init(config);
    usb.Init(daisy::UsbHandle::FS_INTERNAL);
    usb.SetReceiveCallback(Receive, daisy::UsbHandle::FS_INTERNAL);
    daisy::SdmmcHandler::Config storage;
    storage.Defaults();
    storage.speed = daisy::SdmmcHandler::Speed::STANDARD;
    sd.Init(storage);
    bool finished = false;
    while (true) {
        if (requested.exchange(false, std::memory_order_relaxed) && !finished) {
            finished = true;  // Fresh reset required after either success or failure.
            Print("SD-STANDALONE v1 cpu=480MHz sd=25MHz width=4 caches=on audio=off link=off\r\n");
            if (fs.Init(daisy::FatFSInterface::Config::MEDIA_SD) != daisy::FatFSInterface::OK) {
                Print("FAIL phase=interface\r\n");
                continue;
            }
            const auto result = f_mount(&fs.GetSDFileSystem(), fs.GetSDPath(), 1);
            if (result != FR_OK) {
                Fail("mount", result, 0);
                continue;
            }
            Print("CARD cid=%08lx:%08lx:%08lx:%08lx clkcr=0x%08lx\r\n",
                  static_cast<unsigned long>(hsd1.CID[0]),
                  static_cast<unsigned long>(hsd1.CID[1]),
                  static_cast<unsigned long>(hsd1.CID[2]),
                  static_cast<unsigned long>(hsd1.CID[3]),
                  static_cast<unsigned long>(SDMMC1->CLKCR));
            bool ok = true;
            for (unsigned round = 0; round < 10 && ok; ++round) {
                for (unsigned index = 0; index < sizeof(cases) / sizeof(cases[0]) && ok; ++index) {
                    ok = RunCase(cases[index], round, index);
                }
            }
            Print("DONE passed=%u reset_required=1\r\n", unsigned(ok));
        }
        daisy::System::Delay(1);
    }
}
