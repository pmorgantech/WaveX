#include "../shared/config/pin_config.h"
#include "comm/daisy_filesystem.h"
#include "comm/daisy_spi_link.h"
#include "comm/diag_push.h"
#include "comm/log_ring.h"
#include "comm/mcu_link.h"
#include "config/link_config.h"
#include "config/logging_config.h"
#include "daisy_seed.h"
#include "debug/console_command.h"
#include "memory_sections.h"
#include "uart_protocol/uart_protocol.h"
#if WAVEX_SRAM_DEBUG
extern "C" uint8_t __wavex_debug_runtime_start__;
extern "C" uint8_t __wavex_debug_runtime_end__;
#endif
#include "per/gpio.h"
#include "per/rng.h"
#include "runtime/system_heap.h"
#include "stm32h7xx_hal.h"
#include "usb/cdc_storage.h"

#include "config.hpp"
#include <atomic>
#include <cerrno>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

// Feature macros moved to config.hpp
#include "audio/audio_engine.h"
#include "comm/daisy_inter_mcu_message_handlers.h"
#include "profiling/profiler.h"

#include "audio/audio_deadline.hpp"
#include "audio/sfz_loader.hpp"
#include "profiling/callback_budget_detail.hpp"
#include "profiling/callback_detail.hpp"
#include "profiling/output_probe.hpp"
#include "timebase.hpp"

using namespace daisy;
using namespace WaveX::Protocol;

// Hardware
DaisySeed hw;
#if WAVEX_SPI_LINK_ENABLED
// Every use of spi_handle is guarded by the selected transport macro.
static daisy::SpiHandle spi_handle;
#endif

#if WAVEX_DAISY_SD_CARD_ENABLED && (WAVEX_DAISY_SD_CARD_BACKEND == 1)
#include "storage/sd_sdio.h"
extern "C" SD_HandleTypeDef hsd1;

#include "storage/sd_io_diagnostics.hpp"
#if WAVEX_DEBUG_HARNESS_ENABLED
#include "storage/sd_file_console.hpp"
#include "storage/sd_write_probe.hpp"
static WaveX::Storage::SdFileConsole s_sd_files;
static WaveX::Storage::SdWriteProbe s_sd_probe;
#endif

#include "storage/card_service.hpp"
#endif

// (Review M11: a hand-rolled CPU-usage measurement scaffold sat here -
// eight state variables plus a 100 ms boot-time busy-loop baseline - whose
// results nothing ever read. Deleted; audio CPU load comes from libDaisy's
// CpuLoadMeter in the audio engine and is reported in heartbeats.)

// ---------------------------------------------------------------------------
// Host-triggered DFU entry (scripts/daisy_dfu_trigger.py)
//
// The persistent app runs from QSPI (CMake DAISY_STORAGE=qspi), so the Daisy
// bootloader is present in internal flash and System::ResetToBootloader() is
// valid - it refuses only when the program itself runs from internal flash.
// Writing the token below to the USB CDC port reboots into the bootloader's
// DFU mode with an infinite timeout, letting dfu-util flash without anyone
// touching BOOT/RESET. Firmware that is already wedged cannot answer, so the
// manual BOOT+RESET sequence behind `make daisy-flash` remains the recovery
// path.
// ---------------------------------------------------------------------------
static constexpr char kDfuTriggerToken[] = "WAVEX-ENTER-DFU";
static constexpr size_t kDfuTriggerLen = sizeof(kDfuTriggerToken) - 1;
static volatile bool s_dfu_requested = false;

// ---------------------------------------------------------------------------
// Host-driven console commands on the CDC port
//
// Every line is captured by the USB ISR (bytes only, into the shared
// LineReader) and parsed on the main loop, which replies through the log
// ring on the same port. Two grammars, one parser
// (firmware/shared/debug/console_command.h, host-tested):
//
//   WAVEX-LOG <MODULE|*> <LEVEL> / WAVEX-LOG ?     legacy, seq-less, no ack
//   WAVEX-DBG <seq> <VERB> [args]                  acknowledged, for tests/hil:
//     PING | LOG ... | FILTER ... | STATE | TRACKS | SAMPLES
//     MSG <type_hex> <payload_hex>   straight into ProcessInterMcuMessage
//     NOTE <track> <note> <vel> [ON|OFF]  convenience over MSG for note on/off
//   -> WAVEX-DBG: <seq> OK [key=value ...] / WAVEX-DBG: <seq> ERR <reason>
//
// Same discipline as the DFU token: the USB ISR only stores bytes; parsing,
// dispatch and the reply happen on the main loop.
//
// Guarded by WAVEX_DEBUG_HARNESS_ENABLED so a release image carries neither
// the buffer nor the reader (README.md#build-profiles). The DFU token above
// is deliberately NOT guarded - it is the only reflash path that needs no
// BOOT+RESET, and its script sends no newline, so it keeps its own
// substring matcher. (Its bytes also reach the reader as the legacy verb
// "ENTER-DFU", which the dispatcher ignores.)
// ---------------------------------------------------------------------------
#if WAVEX_DEBUG_HARNESS_ENABLED
static WaveX::Debug::LineReader s_console_reader;
// release/acquire pair: the ISR fills the reader and only then publishes
// via this flag; the main loop must not observe true before those writes.
static std::atomic<bool> s_console_line_pending{false};
#endif

#if WAVEX_DEBUG_HARNESS_ENABLED
// "LOG ?" lists; "LOG <MODULE|*> <LEVEL>" applies. Returns true if applied.
static bool HandleLogCommand(const char* args) {
    if (args[0] == '?' && args[1] == '\0') {
        for (size_t m = 0; m < WaveX::Log::kModuleCount; ++m) {
            WaveX::Log::PrintLine(
                "WAVEX-LOG: %s=%s",
                WaveX::Log::kModuleNames[m],
                WaveX::Log::kLevelNames[WaveX::Log::GetLevel(static_cast<WaveX::Log::Module>(m))]);
        }
        return true;
    }
    char reply[128];  // ApplyLevelCommand's longest reply is 117 bytes
    const bool ok = WaveX::Log::ApplyLevelCommand(args, reply, sizeof(reply));
    WaveX::Log::PrintLine("%s", reply);
    return ok;
}

static const char* BindingStateName(uint8_t state) {
    switch (state) {
        case TRACK_BINDING_EMPTY:
            return "empty";
        case TRACK_BINDING_SAMPLE:
            return "sample";
        case TRACK_BINDING_PATCH:
            return "instrument";
        case TRACK_BINDING_LOADING:
            return "loading";
        default:
            return "?";
    }
}

// Main-loop context. Replies are one line each through the log ring.
static void DispatchConsoleCommand(const WaveX::Debug::Command& c) {
    using namespace WaveX::Debug;
    char reply[256];  // PrintLine's own line buffer; longer replies would be cut
    const int32_t seq = c.seq;
    const char* p = c.args;

#if WAVEX_AUDIO_ENGINE_ENABLED
    if ((WaveX::AudioEngine::ProjectBusy() || WaveX::AudioEngine::BankBusy()) &&
        std::strcmp(c.verb, "PING") && std::strcmp(c.verb, "STATE") && std::strcmp(c.verb, "LOG") &&
        std::strcmp(c.verb, "BANKSTATS") && std::strcmp(c.verb, "SDIO") &&
        std::strcmp(c.verb, "MEMSTATS") && std::strcmp(c.verb, "SAMPLEMEM")) {
        FormatErr(
            seq, WaveX::AudioEngine::BankBusy() ? "bankbusy" : "projectbusy", reply, sizeof(reply));
        WaveX::Log::PrintLine("%s", reply);
        return;
    }
#endif
    if (c.legacy) {
        if (std::strcmp(c.verb, "LOG") == 0) {
            HandleLogCommand(c.args);
        } else if (std::strcmp(c.verb, "ENTER-DFU") != 0) {
            WaveX::Log::PrintLine("WAVEX: unknown command '%s'", c.verb);
        }
        return;
    }
    if (c.verb[0] == '\0') {
        FormatErr(seq, "syntax", reply, sizeof(reply));
        WaveX::Log::PrintLine("%s", reply);
        return;
    }

    if (std::strcmp(c.verb, "PING") == 0) {
        FormatOk(seq, reply, sizeof(reply));
#if WAVEX_DAISY_SD_CARD_ENABLED && (WAVEX_DAISY_SD_CARD_BACKEND == 1)
    } else if (std::strcmp(c.verb, "SDPATH") == 0) {
        bool busy = !WaveX::Storage::SdSdio::IsMounted() || s_sd_probe.Busy() ||
                    WaveX::Storage::CardService::Busy();
#if WAVEX_AUDIO_ENGINE_ENABLED
        busy = busy || WaveX::AudioEngine::StorageJobBusy() ||
               WaveX::AudioEngine::DebugSounds().recorder_busy ||
               WaveX::AudioEngine::DebugStreamState().open;
#endif
        if (busy)
            FormatErr(seq, "storagebusy", reply, sizeof(reply));
        else
            s_sd_files.Command(
                p, seq, WaveX::Storage::SdSdio::MediaGeneration(), reply, sizeof(reply));
    } else if (std::strcmp(c.verb, "SDTEST") == 0) {
        unsigned long bytes, chunk, shift, prefix, pattern = 0, directory = 0, gap = 0;
        char extra;
        if (std::strcmp(p, "STATUS") == 0) {
            s_sd_probe.Status(reply, sizeof(reply), seq);
        } else if (std::sscanf(p,
                               "START %lu %lu %lu %lu %lu %lu %lu %c",
                               &bytes,
                               &chunk,
                               &shift,
                               &prefix,
                               &pattern,
                               &directory,
                               &gap,
                               &extra) == 7 ||
                   std::sscanf(
                       p, "START %lu %lu %lu %lu %c", &bytes, &chunk, &shift, &prefix, &extra) ==
                       4) {
            bool busy = WaveX::Storage::CardService::Busy();
#if WAVEX_AUDIO_ENGINE_ENABLED
            busy = busy || WaveX::AudioEngine::StorageJobBusy();
#endif
            if (busy || !s_sd_probe.Begin(bytes, chunk, shift, prefix, pattern, directory, gap)) {
                FormatErr(seq, "busy_or_invalid", reply, sizeof(reply));
            } else {
                s_sd_probe.Status(reply, sizeof(reply), seq);
            }
        } else {
            FormatErr(seq, "syntax", reply, sizeof(reply));
        }
    } else if (std::strcmp(c.verb, "SDIO") == 0) {
        unsigned long mode;
        char extra;
        if (std::sscanf(p, "MODE %lu %c", &mode, &extra) == 1) {
            bool busy = !WaveX::Storage::SdSdio::IsMounted() || s_sd_probe.Busy() ||
                        WaveX::Storage::CardService::Busy();
#if WAVEX_AUDIO_ENGINE_ENABLED
            busy =
                busy || WaveX::AudioEngine::StorageJobBusy() || WaveX::AudioEngine::IsWavPlaying();
#endif
            if (busy || !WaveX::Storage::SdIo::ConfigureExperiment(mode)) {
                FormatErr(seq, "busy_or_invalid", reply, sizeof(reply));
            } else {
                std::snprintf(reply,
                              sizeof(reply),
                              "WAVEX-DBG: %ld OK mode=%lu",
                              static_cast<long>(seq),
                              WaveX::Storage::SdIo::Experiment());
            }
            WaveX::Log::PrintLine("%s", reply);
            return;
        }
        if (std::strcmp(p, "INFO") == 0) {
            std::snprintf(reply,
                          sizeof(reply),
                          "WAVEX-DBG: %ld OK chip=%08lx cid0=%08lx cid1=%08lx cid2=%08lx "
                          "cid3=%08lx clk=%08lx mode=%lu",
                          static_cast<long>(seq),
                          DBGMCU->IDCODE,
                          hsd1.CID[0],
                          hsd1.CID[1],
                          hsd1.CID[2],
                          hsd1.CID[3],
                          hsd1.Instance->CLKCR,
                          WaveX::Storage::SdIo::Experiment());
            WaveX::Log::PrintLine("%s", reply);
            return;
        }
        if (*p && std::strcmp(p, "RESET") && std::strcmp(p, "REGS")) {
            FormatErr(seq, "syntax", reply, sizeof(reply));
            WaveX::Log::PrintLine("%s", reply);
            return;
        }
        if (std::strcmp(p, "RESET") == 0)
            WaveX::Storage::SdIo::Reset();
        const auto f = WaveX::Storage::SdIo::Snapshot();
        const auto& r = f.registers;
        if (std::strcmp(p, "REGS") == 0) {
            std::snprintf(reply,
                          sizeof(reply),
                          "WAVEX-DBG: %ld OK hal=%08lx state=%lu ctx=%08lx sta=%08lx remain=%lu "
                          "dma=%08lx base=%08lx clk=%08lx cmd=%08lx arg=%08lx resp=%08lx",
                          static_cast<long>(seq),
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
        } else {
            std::snprintf(reply,
                          sizeof(reply),
                          "WAVEX-DBG: %ld OK valid=%u seq=%lu op=%c lba=%lu blocks=%lu buf=%08lx "
                          "ms=%lu result=%lu irq=%u speed=%d bounce_r=%lu bounce_w=%lu",
                          static_cast<long>(seq),
                          f.valid,
                          f.sequence,
                          f.write ? 'W' : 'R',
                          f.sector,
                          f.count,
                          f.buffer,
                          f.elapsed_ms,
                          f.result,
                          f.irq,
                          WaveX::Storage::SdSdio::CurrentSpeedIndex(),
                          static_cast<unsigned long>(WaveX::Storage::SdIo::Bounces().reads),
                          static_cast<unsigned long>(WaveX::Storage::SdIo::Bounces().writes));
        }
#endif
#if !WAVEX_SPI_LINK_ENABLED
    } else if (std::strcmp(c.verb, "UARTSTATS") == 0) {
        const auto stats = WaveX::Comm::UartLinkRxStats();
        size_t len = FormatOk(seq, reply, sizeof(reply));
        len = AppendKvInt(reply, sizeof(reply), len, "rx_bytes", stats.bytes);
        len = AppendKvInt(reply, sizeof(reply), len, "rx_overflow", stats.overflows);
        len = AppendKvInt(reply, sizeof(reply), len, "profiled", WAVEX_PROFILING_ENABLED);
        len = AppendKvInt(reply, sizeof(reply), len, "mask_max_cycles", stats.mask_max_cycles);
        len = AppendKvInt(reply, sizeof(reply), len, "mask_max_bytes", stats.mask_max_bytes);
        len = AppendKvInt(reply, sizeof(reply), len, "frames", stats.frames);
        len = AppendKvInt(reply, sizeof(reply), len, "seqdrop", stats.seq_drops);
        len = AppendKvInt(reply, sizeof(reply), len, "resync", stats.seq_resyncs);
        len = AppendKvInt(reply, sizeof(reply), len, "crc", stats.crc_errors);
        len = AppendKvInt(reply, sizeof(reply), len, "sync", stats.sync_errors);
        len = AppendKvInt(reply, sizeof(reply), len, "lastseq", stats.last_seq);
        len = AppendKvInt(reply, sizeof(reply), len, "expseq", stats.expected_seq);
        len = AppendKvInt(reply, sizeof(reply), len, "rxerr", stats.rx_errors);
        AppendKvInt(reply, sizeof(reply), len, "rxrestart", stats.rx_restarts);
    } else if (std::strcmp(c.verb, "LINKWAIT") == 0) {
        // Link pacing: received bytes' wait for the main loop, queued frames'
        // wait for DMA start. "LINKWAIT RESET" reports, then restarts them.
        const auto stats = WaveX::Comm::UartLinkRxStats();
        size_t len = FormatOk(seq, reply, sizeof(reply));
        len = AppendKvInt(reply, sizeof(reply), len, "rx_n", stats.rx_wait_count);
        len = AppendKvInt(reply, sizeof(reply), len, "rx_avg_us", stats.rx_wait_avg_us);
        len = AppendKvInt(reply, sizeof(reply), len, "rx_max_us", stats.rx_wait_max_us);
        len = AppendKvInt(reply, sizeof(reply), len, "tx_n", stats.tx_wait_count);
        len = AppendKvInt(reply, sizeof(reply), len, "tx_avg_us", stats.tx_wait_avg_us);
        AppendKvInt(reply, sizeof(reply), len, "tx_max_us", stats.tx_wait_max_us);
        if (c.args && std::strncmp(c.args, "RESET", 5) == 0)
            WaveX::Comm::UartLinkResetWaitStats();
#endif
    } else if (std::strcmp(c.verb, "DEADLINE") == 0) {
        // Audio DMA deadline: whole-interrupt cycles, entry latency and exit
        // slack in DMA frames, missed blocks, SAI flags. "DEADLINE RESET"
        // reports, then clears them.
        const auto d = WaveX::AudioDeadline::Snapshot();
        size_t len = FormatOk(seq, reply, sizeof(reply));
        len = AppendKvInt(reply, sizeof(reply), len, "n", d.events);
        len = AppendKvInt(reply, sizeof(reply), len, "svc", d.service_last);
        len = AppendKvInt(reply, sizeof(reply), len, "svc_max", d.service_max);
        len = AppendKvInt(reply, sizeof(reply), len, "ge90", d.service_ge90);
        len = AppendKvInt(reply, sizeof(reply), len, "budget", d.budget);
        len = AppendKvInt(reply, sizeof(reply), len, "late_max", d.late_max);
        len = AppendKvInt(reply,
                          sizeof(reply),
                          len,
                          "slack_min",
                          d.slack_min == UINT32_MAX ? -1L : static_cast<long>(d.slack_min));
        len = AppendKvInt(reply, sizeof(reply), len, "tx_inside", d.tx_inside);
        len = AppendKvInt(reply, sizeof(reply), len, "missed", d.missed);
        len = AppendKvInt(reply, sizeof(reply), len, "udr", d.sai_underrun);
        len = AppendKvInt(reply, sizeof(reply), len, "ovr", d.sai_overrun);
        AppendKvInt(reply, sizeof(reply), len, "fs", d.sai_sync);
        if (c.args && std::strncmp(c.args, "RESET", 5) == 0)
            WaveX::AudioDeadline::Reset();
    } else if (std::strcmp(c.verb, "SEQCTX") == 0) {
        // Sequencer context (roadmap 2.S): runs, cycles net of callback
        // preemption, callback + context per period, late/skipped blocks and
        // the feedback queue. "SEQCTX RESET" reports, then clears them (each
        // writer clears at its next run). Profiling images clear them every
        // 5 s window after printing seq_context.
        const auto k = WaveX::AudioEngine::GetSequencerContextCounters();
        size_t len = FormatOk(seq, reply, sizeof(reply));
        len = AppendKvInt(reply, sizeof(reply), len, "runs", k.runs);
        len = AppendKvInt(reply, sizeof(reply), len, "run", k.run_cycles_last);
        len = AppendKvInt(reply, sizeof(reply), len, "run_max", k.run_cycles_max);
        len = AppendKvInt(reply, sizeof(reply), len, "period_max", k.period_cycles_max);
        len = AppendKvInt(reply, sizeof(reply), len, "period_runs_max", k.period_runs_max);
        len = AppendKvInt(reply, sizeof(reply), len, "published", k.published);
        len = AppendKvInt(reply, sizeof(reply), len, "consumed", k.consumed);
        len = AppendKvInt(reply, sizeof(reply), len, "late", k.late);
        len = AppendKvInt(reply, sizeof(reply), len, "skipped", k.skipped);
        len = AppendKvInt(reply, sizeof(reply), len, "fb_hw", k.feedback_high_water);
        AppendKvInt(reply, sizeof(reply), len, "fb_ovf", k.feedback_overflows);
        if (c.args && std::strncmp(c.args, "RESET", 5) == 0)
            WaveX::AudioEngine::ResetSequencerContextCounters();
    } else if (std::strcmp(c.verb, "HEAPCHECK") == 0) {
        // Bench-only, foreground: exercise newlib's failure propagation, then
        // prove a small allocation still works. No live allocations are freed.
        const auto before = WaveX::Runtime::SystemHeapStats();
        errno = 0;
        void* rejected = std::malloc(before.capacity + 1u);
        const bool failed = !rejected && errno == ENOMEM;
        std::free(rejected);
        const auto after = WaveX::Runtime::SystemHeapStats();
        void* probe = std::malloc(32);
        const bool recovered = probe != nullptr;
        std::free(probe);
        if (failed && after.used == before.used && recovered)
            FormatOk(seq, reply, sizeof(reply));
        else
            FormatErr(seq, "heapcheck", reply, sizeof(reply));
    } else if (std::strcmp(c.verb, "MEMSTATS") == 0) {
        const auto heap = WaveX::Runtime::SystemHeapStats();
        const auto stack = WaveX::MemorySections::StackWatermark();
        size_t len = FormatOk(seq, reply, sizeof(reply));
        len = AppendKvInt(reply, sizeof(reply), len, "heap_total", heap.capacity);
        len = AppendKvInt(reply, sizeof(reply), len, "heap_used", heap.used);
        len = AppendKvInt(reply, sizeof(reply), len, "heap_peak", heap.peak);
        len = AppendKvInt(reply, sizeof(reply), len, "heap_fail", heap.failures);
        len = AppendKvInt(reply, sizeof(reply), len, "stack_total", stack.capacity);
        AppendKvInt(reply, sizeof(reply), len, "stack_free_min", stack.free_min);
    } else if (std::strcmp(c.verb, "LOGSTATS") == 0) {
        size_t len = FormatOk(seq, reply, sizeof(reply));
        len = AppendKvInt(reply, sizeof(reply), len, "usb_drop", WaveX::Log::DroppedBytes());
        len = AppendKvInt(reply, sizeof(reply), len, "isr_log", WaveX::Log::IsrWrites());
#if WAVEX_RTT_LOGGING
        len = AppendKvInt(reply, sizeof(reply), len, "rtt_drop", WaveX::Log::RttDroppedBytes());
#endif
        (void)len;
    } else if (std::strcmp(c.verb, "LOG") == 0) {
        HandleLogCommand(c.args) ? FormatOk(seq, reply, sizeof(reply))
                                 : FormatErr(seq, "badlog", reply, sizeof(reply));
#if WAVEX_AUDIO_ENGINE_ENABLED
    } else if (std::strcmp(c.verb, "SAMPLEMEM") == 0) {
        const auto stats = WaveX::AudioEngine::DebugSampleAllocationStats();
        size_t len = FormatOk(seq, reply, sizeof(reply));
        len = AppendKvInt(reply, sizeof(reply), len, "requested", stats.requested);
        len = AppendKvInt(reply, sizeof(reply), len, "reserved", stats.reserved);
        len = AppendKvInt(reply, sizeof(reply), len, "objects", stats.objects);
        len = AppendKvInt(reply, sizeof(reply), len, "largest", stats.largest_free);
        len = AppendKvInt(reply, sizeof(reply), len, "fail", stats.failures);
        len = AppendKvInt(reply, sizeof(reply), len, "page", stats.page_bytes);
        constexpr const char* bins[] = {"le1k", "le4k", "le16k", "le64k", "gt64k"};
        for (unsigned i = 0; i < 5; ++i)
            len = AppendKvInt(reply, sizeof(reply), len, bins[i], stats.size_bins[i]);
    } else if (std::strcmp(c.verb, "STATE") == 0) {
        size_t len = FormatOk(seq, reply, sizeof(reply));
        len = AppendKvInt(
            reply, sizeof(reply), len, "voices", WaveX::AudioEngine::DebugActiveVoices());
        len = AppendKvInt(
            reply, sizeof(reply), len, "underruns", WaveX::AudioEngine::DebugUnderruns());
        uint16_t ids[8];
        len = AppendKvInt(reply,
                          sizeof(reply),
                          len,
                          "samples",
                          static_cast<long>(WaveX::AudioEngine::DebugLoadedSamples(ids, 0)));
        len = AppendKvInt(
            reply, sizeof(reply), len, "streaming", WaveX::AudioEngine::IsWavPlaying() ? 1 : 0);
        len = AppendKvInt(reply,
                          sizeof(reply),
                          len,
                          "blocks",
                          static_cast<long>(WaveX::AudioEngine::GetCallbackBlocks()));
        len = AppendKvInt(reply,
                          sizeof(reply),
                          len,
                          "dropped",
                          static_cast<long>(s_console_reader.DroppedBytes()));
        (void)len;
    } else if (std::strcmp(c.verb, "BANKSTATS") == 0) {
        const auto stats = WaveX::AudioEngine::DebugBankJobMetrics();
        size_t len = FormatOk(seq, reply, sizeof(reply));
        char number[11];
        std::snprintf(number, sizeof(number), "%lu", static_cast<unsigned long>(stats.request_id));
        len = AppendKv(reply, sizeof(reply), len, "request", number);
        len = AppendKvInt(reply, sizeof(reply), len, "op", stats.op);
        len = AppendKvInt(reply, sizeof(reply), len, "busy", stats.busy);
        len = AppendKvInt(reply, sizeof(reply), len, "error", stats.error);
        len = AppendKvInt(reply, sizeof(reply), len, "pumps", stats.pumps);
        len = AppendKvInt(reply, sizeof(reply), len, "max_us", stats.max_pump_us);
        len = AppendKv(reply, sizeof(reply), len, "max_step", stats.max_step);
        std::snprintf(number, sizeof(number), "%lu", static_cast<unsigned long>(stats.work_us));
        AppendKv(reply, sizeof(reply), len, "work_us", number);
    } else if (std::strcmp(c.verb, "METERS") == 0) {
        WaveX::AudioEngine::BlockMeters levels;
        WaveX::AudioEngine::GetMeters(levels);
        size_t len = FormatOk(seq, reply, sizeof(reply));
        len = AppendKvInt(
            reply, sizeof(reply), len, "left", static_cast<long>(levels.peakL * 1000000.f));
        len = AppendKvInt(
            reply, sizeof(reply), len, "right", static_cast<long>(levels.peakR * 1000000.f));
        (void)len;
    } else if (std::strcmp(c.verb, "STREAM") == 0) {
        const auto state = WaveX::AudioEngine::DebugStreamState();
        size_t len = FormatOk(seq, reply, sizeof(reply));
        len = AppendKvInt(reply, sizeof(reply), len, "open", state.open);
        len = AppendKvInt(reply, sizeof(reply), len, "id", state.sample_id);
        len = AppendKvInt(reply, sizeof(reply), len, "start", state.start);
        len = AppendKvInt(reply, sizeof(reply), len, "end", state.end);
        len = AppendKvInt(reply, sizeof(reply), len, "loop", state.loop);
        len = AppendKvInt(reply, sizeof(reply), len, "ls", state.loop_start);
        len = AppendKvInt(reply, sizeof(reply), len, "le", state.loop_end);
        len = AppendKvInt(reply, sizeof(reply), len, "gain", state.gain_q15);
        len = AppendKvInt(reply, sizeof(reply), len, "rewinds", state.rewinds);
        len = AppendKvInt(reply, sizeof(reply), len, "rate", state.sample_rate);
        len = AppendKvInt(reply, sizeof(reply), len, "channels", state.channels);
        len = AppendKvInt(reply, sizeof(reply), len, "bits", state.bits);
        len = AppendKvInt(reply, sizeof(reply), len, "reads", state.reads);
        len = AppendKvInt(reply, sizeof(reply), len, "read_avg_us", state.read_avg_us);
        AppendKvInt(reply, sizeof(reply), len, "read_max_us", state.read_max_us);
    } else if (std::strcmp(c.verb, "ALLOFF") == 0) {
        // Releases every live key still held (a bench run that died mid-note).
        size_t len = FormatOk(seq, reply, sizeof(reply));
        AppendKvInt(
            reply, sizeof(reply), len, "released", WaveX::AudioEngine::DebugReleaseAllNotes());
    } else if (std::strcmp(c.verb, "SOUNDS") == 0) {
        // Occupied Voice / Preset slots and recorder busy, for bench fixtures.
        const auto sounds = WaveX::AudioEngine::DebugSounds();
        size_t len = FormatOk(seq, reply, sizeof(reply));
        len = AppendKvInt(reply, sizeof(reply), len, "voices", sounds.voices);
        len = AppendKvInt(reply, sizeof(reply), len, "presets", sounds.presets);
        AppendKvInt(reply, sizeof(reply), len, "recbusy", sounds.recorder_busy ? 1 : 0);
    } else if (std::strcmp(c.verb, "MIXRESET") == 0) {
        WaveX::AudioEngine::DebugResetMixer();
        FormatOk(seq, reply, sizeof(reply));
    } else if (std::strcmp(c.verb, "TRACKS") == 0) {
        // t<i>=<state>[:<sample_id>][:<name>] for every Track.
        size_t len = FormatOk(seq, reply, sizeof(reply));
        for (uint8_t t = 0; t < WAVEX_MIX_TRACKS; ++t) {
            TrackBindingMessage b;
            WaveX::AudioEngine::DebugTrackBinding(t, b);
            char key[6], val[48];
            snprintf(key, sizeof(key), "t%u", static_cast<unsigned>(t));
            if (b.state == TRACK_BINDING_SAMPLE) {
                snprintf(val, sizeof(val), "sample:%u", static_cast<unsigned>(b.sample_id));
            } else if (b.state == TRACK_BINDING_EMPTY) {
                snprintf(val, sizeof(val), "empty");
            } else {
                snprintf(val, sizeof(val), "%s:%.12s", BindingStateName(b.state), b.name);
            }
            len = AppendKvText(reply, sizeof(reply), len, key, val);
        }
    } else if (std::strcmp(c.verb, "ALLOC") == 0) {
        long track, scope;
        if (!NextInt(&p, &track) || !NextInt(&p, &scope) || track < 0 || track >= 16 || scope < 0 ||
            scope > 1) {
            FormatErr(seq, "badallocation", reply, sizeof(reply));
        } else {
            // The console stays Track-addressed: scope 0 reads the Track's first Voice.
            namespace Loader = WaveX::AudioEngine::SfzLoader;
            const auto t = static_cast<uint8_t>(track);
            const auto state =
                scope == 0 ? Loader::ReadAllocationState(WaveX::Protocol::ALLOC_SOUND,
                                                         0,
                                                         Loader::TrackVoiceSlot(t),
                                                         Loader::TrackVoiceId(t))
                           : Loader::ReadAllocationState(WaveX::Protocol::ALLOC_TRACK, t, 0, 0);
            const auto policy = scope == 0 || state.inherited ? state.sound : state.track_policy;
            size_t len = FormatOk(seq, reply, sizeof(reply));
            len = AppendKvInt(reply, sizeof(reply), len, "valid", state.valid);
            len = AppendKvInt(reply, sizeof(reply), len, "busy", state.busy);
            len = AppendKvInt(reply, sizeof(reply), len, "dirty", state.dirty);
            len = AppendKvInt(reply, sizeof(reply), len, "revision", state.revision);
            len = AppendKvInt(reply, sizeof(reply), len, "completed", state.completed_request_id);
            len = AppendKvInt(reply, sizeof(reply), len, "error", state.error);
            len = AppendKvInt(reply, sizeof(reply), len, "mode", static_cast<uint8_t>(policy.mode));
            len = AppendKvInt(reply, sizeof(reply), len, "limit", policy.limit);
            len =
                AppendKvInt(reply, sizeof(reply), len, "steal", static_cast<uint8_t>(policy.steal));
            AppendKvInt(reply, sizeof(reply), len, "inherit", state.inherited);
        }
    } else if (std::strcmp(c.verb, "EDIT") == 0) {
        long track;
        if (!NextInt(&p, &track) || track < 0 || track >= 16) {
            FormatErr(seq, "badtrack", reply, sizeof(reply));
        } else {
            // The console stays Track-addressed: it reads the Track's first Voice.
            const auto state = WaveX::AudioEngine::SfzLoader::ReadEditState(
                WaveX::AudioEngine::SfzLoader::TrackVoiceSlot(static_cast<uint8_t>(track)),
                WaveX::AudioEngine::SfzLoader::TrackVoiceId(static_cast<uint8_t>(track)));
            size_t len = FormatOk(seq, reply, sizeof(reply));
            len = AppendKvInt(reply, sizeof(reply), len, "valid", state.valid);
            len = AppendKvInt(reply, sizeof(reply), len, "busy", state.busy);
            len = AppendKvInt(reply, sizeof(reply), len, "dirty", state.dirty);
            len = AppendKvInt(reply, sizeof(reply), len, "revision", state.revision);
            len = AppendKvInt(reply, sizeof(reply), len, "completed", state.completed_request_id);
            len = AppendKvInt(reply, sizeof(reply), len, "error", state.error);
            len = AppendKvInt(reply, sizeof(reply), len, "mode", state.filter_type);
            len = AppendKvInt(reply, sizeof(reply), len, "topology", state.filter_topology);
            len = AppendKvInt(reply, sizeof(reply), len, "slope", state.filter_slope);
            len = AppendKvInt(reply,
                              sizeof(reply),
                              len,
                              "drive",
                              static_cast<long>(state.filter_drive * 1000.0f + 0.5f));
            len = AppendKvInt(
                reply, sizeof(reply), len, "cutoff", static_cast<long>(state.sound.cutoff_hz));
            len = AppendKvInt(reply,
                              sizeof(reply),
                              len,
                              "resonance",
                              static_cast<long>(state.sound.resonance * 1000));
            len = AppendKvInt(
                reply, sizeof(reply), len, "gain", static_cast<long>(state.sound.gain * 1000));
            AppendKvInt(
                reply, sizeof(reply), len, "pan", static_cast<long>(state.sound.pan * 1000));
        }
    } else if (std::strcmp(c.verb, "LFO") == 0) {
        long track, index;
        if (!NextInt(&p, &track) || !NextInt(&p, &index) || track < 0 || track >= 16 || index < 0 ||
            index >= 2) {
            FormatErr(seq, "badlfo", reply, sizeof(reply));
        } else {
            const auto state = WaveX::AudioEngine::SfzLoader::ReadLfoState(
                WaveX::AudioEngine::SfzLoader::TrackVoiceSlot(static_cast<uint8_t>(track)),
                WaveX::AudioEngine::SfzLoader::TrackVoiceId(static_cast<uint8_t>(track)));
            const auto& v = state.values[index];
            size_t len = FormatOk(seq, reply, sizeof(reply));
            len = AppendKvInt(reply, sizeof(reply), len, "valid", state.valid);
            len = AppendKvInt(reply, sizeof(reply), len, "busy", state.busy);
            len = AppendKvInt(reply, sizeof(reply), len, "revision", state.revision);
            len = AppendKvInt(reply, sizeof(reply), len, "completed", state.completed_request_id);
            len = AppendKvInt(reply, sizeof(reply), len, "error", state.error);
            len = AppendKvInt(reply, sizeof(reply), len, "wave", v.wave);
            len = AppendKvInt(reply, sizeof(reply), len, "sync", v.sync_div);
            len = AppendKvInt(reply, sizeof(reply), len, "retrigger", v.retrigger);
            len = AppendKvInt(reply, sizeof(reply), len, "follow", v.pitch_follow);
            len = AppendKvInt(
                reply, sizeof(reply), len, "rate", static_cast<long>(v.rate_hz * 1000 + .5f));
            len = AppendKvInt(
                reply, sizeof(reply), len, "delay", static_cast<long>(v.delay_s * 1000 + .5f));
            AppendKvInt(
                reply, sizeof(reply), len, "fade", static_cast<long>(v.fade_s * 1000 + .5f));
        }
    } else if (std::strcmp(c.verb, "ENV") == 0 || std::strcmp(c.verb, "MOD") == 0) {
        const bool envelope = std::strcmp(c.verb, "ENV") == 0;
        long track, index;
        if (!NextInt(&p, &track) || !NextInt(&p, &index) || track < 0 || track >= 16 || index < 0 ||
            index >= (envelope ? 3 : 8)) {
            FormatErr(seq, "badmodulator", reply, sizeof(reply));
        } else {
            const auto state = WaveX::AudioEngine::SfzLoader::ReadModState(
                WaveX::AudioEngine::SfzLoader::TrackVoiceSlot(static_cast<uint8_t>(track)),
                WaveX::AudioEngine::SfzLoader::TrackVoiceId(static_cast<uint8_t>(track)));
            size_t len = FormatOk(seq, reply, sizeof(reply));
            len = AppendKvInt(reply, sizeof(reply), len, "valid", state.valid);
            len = AppendKvInt(reply, sizeof(reply), len, "busy", state.busy);
            len = AppendKvInt(reply, sizeof(reply), len, "revision", state.revision);
            len = AppendKvInt(reply, sizeof(reply), len, "completed", state.completed_request_id);
            len = AppendKvInt(reply, sizeof(reply), len, "error", state.error);
            if (envelope) {
                const auto& e = state.envelopes[index];
                len = AppendKvInt(reply,
                                  sizeof(reply),
                                  len,
                                  "attack",
                                  static_cast<long>(e.attack_s * 1000 + .5f));
                len = AppendKvInt(
                    reply, sizeof(reply), len, "decay", static_cast<long>(e.decay_s * 1000 + .5f));
                len = AppendKvInt(reply,
                                  sizeof(reply),
                                  len,
                                  "sustain",
                                  static_cast<long>(e.sustain * 1000 + .5f));
                AppendKvInt(reply,
                            sizeof(reply),
                            len,
                            "release",
                            static_cast<long>(e.release_s * 1000 + .5f));
            } else {
                const auto& m = state.slots[index];
                len = AppendKvInt(reply, sizeof(reply), len, "source", m.source);
                len = AppendKvInt(reply, sizeof(reply), len, "destination", m.destination);
                len = AppendKvInt(reply, sizeof(reply), len, "depth", m.depth);
                len = AppendKvInt(reply, sizeof(reply), len, "curve", m.curve);
                AppendKvInt(reply, sizeof(reply), len, "flags", m.flags);
            }
        }
    } else if (std::strcmp(c.verb, "OSC") == 0) {
        long track;
        if (!NextInt(&p, &track) || track < 0 || track >= 16) {
            FormatErr(seq, "badosc", reply, sizeof(reply));
        } else {
            const auto state = WaveX::AudioEngine::SfzLoader::ReadOscState(
                WaveX::AudioEngine::SfzLoader::TrackVoiceSlot(static_cast<uint8_t>(track)),
                WaveX::AudioEngine::SfzLoader::TrackVoiceId(static_cast<uint8_t>(track)));
            size_t len = FormatOk(seq, reply, sizeof(reply));
            len = AppendKvInt(reply, sizeof(reply), len, "valid", state.valid);
            len = AppendKvInt(reply, sizeof(reply), len, "busy", state.busy);
            len = AppendKvInt(reply, sizeof(reply), len, "revision", state.revision);
            len = AppendKvInt(reply, sizeof(reply), len, "completed", state.completed_request_id);
            len = AppendKvInt(reply, sizeof(reply), len, "error", state.error);
            len = AppendKvInt(reply, sizeof(reply), len, "zones", state.zones);
            len = AppendKvInt(
                reply, sizeof(reply), len, "level", static_cast<long>(state.value.level * 1000));
            len = AppendKvInt(reply, sizeof(reply), len, "coarse", state.value.coarse);
            len = AppendKvInt(reply, sizeof(reply), len, "fine", state.value.fine);
            AppendKvInt(reply, sizeof(reply), len, "keytrack", state.value.keytrack);
        }
    } else if (std::strcmp(c.verb, "ROUTING") == 0) {
        // m<i>=<midi_in> for every Track (0 Omni, 1..16 as displayed, 255
        // Off). Its own verb rather than more keys on TRACKS: `reply` is
        // capped by PrintLine's 256-byte line buffer, and 16 bindings plus
        // 16 routings overran it - the bench saw a truncated m14 and no m15
        // at all before this was split out.
        size_t len = FormatOk(seq, reply, sizeof(reply));
        for (uint8_t t = 0; t < WAVEX_MIX_TRACKS; ++t) {
            char key[6];
            snprintf(key, sizeof(key), "m%u", static_cast<unsigned>(t));
            len = AppendKvInt(reply,
                              sizeof(reply),
                              len,
                              key,
                              static_cast<long>(WaveX::AudioEngine::SfzLoader::TrackMidiIn(t)));
        }
    } else if (std::strcmp(c.verb, "SAMPLE") == 0) {
        long id;
        SampleMetadata meta;
        if (!NextInt(&p, &id) || id <= 0 || id > 65535 ||
            !WaveX::AudioEngine::DebugSampleMeta(static_cast<uint16_t>(id), meta)) {
            FormatErr(seq, "badsample", reply, sizeof(reply));
        } else {
            size_t len = FormatOk(seq, reply, sizeof(reply));
            len = AppendKvInt(reply, sizeof(reply), len, "id", meta.sample_id);
            len = AppendKvInt(reply, sizeof(reply), len, "rate", meta.sample_rate);
            len = AppendKvInt(reply, sizeof(reply), len, "frames", meta.total_frames);
            len = AppendKvInt(reply, sizeof(reply), len, "start", meta.start_frame);
            len = AppendKvInt(reply, sizeof(reply), len, "end", meta.end_frame);
            len = AppendKvInt(reply, sizeof(reply), len, "loop", meta.loop_enabled);
            len = AppendKvInt(reply, sizeof(reply), len, "ls", meta.loop_start);
            len = AppendKvInt(reply, sizeof(reply), len, "le", meta.loop_end);
            len = AppendKvInt(reply, sizeof(reply), len, "fi", meta.fade_in_ms);
            len = AppendKvInt(reply, sizeof(reply), len, "fo", meta.fade_out_ms);
            len = AppendKvInt(reply, sizeof(reply), len, "xf", meta.loop_crossfade_ms);
            len = AppendKvInt(reply, sizeof(reply), len, "channelmode", meta.channel_mode);
            AppendKvInt(reply, sizeof(reply), len, "wavegen", meta.generation);
        }
    } else if (std::strcmp(c.verb, "SAMPLES") == 0) {
        // n=<count> ids=<comma list> - the WAV registry (MSG_SAMPLE_LOAD ids).
        uint16_t ids[64];
        const size_t n = WaveX::AudioEngine::DebugLoadedSamples(ids, sizeof(ids) / sizeof(ids[0]));
        size_t len = FormatOk(seq, reply, sizeof(reply));
        len = AppendKvInt(reply, sizeof(reply), len, "n", static_cast<long>(n));
        char list[200];
        size_t ll = 0;
        for (size_t i = 0; i < n && ll + 8 < sizeof(list); ++i) {
            ll += static_cast<size_t>(snprintf(
                list + ll, sizeof(list) - ll, i ? ",%u" : "%u", static_cast<unsigned>(ids[i])));
        }
        list[ll] = '\0';
        len = AppendKv(reply, sizeof(reply), len, "ids", n ? list : "-");
        (void)len;
    } else if (std::strcmp(c.verb, "MSG") == 0) {
        // MSG <type_hex> <payload_hex>: straight into the transport-agnostic
        // dispatcher, so a test can drive the backend without the ESP32 and
        // a malformed payload reaches the same code a hostile link would.
        uint8_t type_byte[1];
        char hexword[8];
        if (!NextWord(&p, hexword, sizeof(hexword)) || ParseHexBytes(hexword, type_byte, 1) != 1) {
            FormatErr(seq, "badtype", reply, sizeof(reply));
        } else {
            static_assert(sizeof(WaveX::Protocol::SampleLoadMessage) <= kMaxMessageBytes,
                          "debug MSG must hold the live sample-load payload");
            static_assert(sizeof(WaveX::Protocol::VoiceOpMessage) <= kMaxMessageBytes,
                          "debug MSG must hold Voice editor requests");
            static uint8_t payload[kMaxMessageBytes];
            p = WaveX::Debug::detail::SkipSpaces(p);
            const size_t n = ParseHexBytes(p, payload, sizeof(payload));
            if (*p != '\0' && n == 0) {
                FormatErr(seq, "badhex", reply, sizeof(reply));
            } else {
                WaveX::Comm::ProcessInterMcuMessage(type_byte[0], 0, payload, n);
                size_t len = FormatOk(seq, reply, sizeof(reply));
                AppendKvInt(reply, sizeof(reply), len, "bytes", static_cast<long>(n));
            }
        }
    } else if (std::strcmp(c.verb, "SEQBURST") == 0) {
        // SEQBURST <op> <arg_u8>: one track-scoped Pattern op for every Track,
        // queued back to back so one callback drains them all. Bench only:
        // it sets the worst-case row mirror / commit copy (bench_row_sync.py).
        char word[8];
        long op = -1, arg = -1;
        if (NextWord(&p, word, sizeof(word)))
            op = std::strtol(word, nullptr, 10);
        if (NextWord(&p, word, sizeof(word)))
            arg = std::strtol(word, nullptr, 10);
        if (op < 0 || op > 255 || arg < 0 || arg > 255) {
            FormatErr(seq, "badarg", reply, sizeof(reply));
        } else {
            for (uint8_t track = 0; track < WaveX::Protocol::SEQ_TRACK_COUNT; ++track)
                WaveX::AudioEngine::OnSeqPatternOp(WaveX::Protocol::SeqPatternOpMessage(
                    static_cast<uint8_t>(op), track, 0, static_cast<uint8_t>(arg), 0, 0));
            size_t len = FormatOk(seq, reply, sizeof(reply));
            AppendKvInt(reply, sizeof(reply), len, "ops", WaveX::Protocol::SEQ_TRACK_COUNT);
        }
    } else if (std::strcmp(c.verb, "CCBURST") == 0) {
        // CCBURST <param> <track> <count>: main-loop cycles of <count> (1..16)
        // control changes, alternating between two values so each one is a
        // real edit. Bench only (bench_cc_cost.py). 16 stays inside the
        // motion-capture queue the callback drains.
        char word[8];
        long param = -1, track = -1, count = -1;
        if (NextWord(&p, word, sizeof(word)))
            param = std::strtol(word, nullptr, 10);
        if (NextWord(&p, word, sizeof(word)))
            track = std::strtol(word, nullptr, 10);
        if (NextWord(&p, word, sizeof(word)))
            count = std::strtol(word, nullptr, 10);
        if (param < 0 || param > 255 || track < 0 || track > 15 || count < 1 || count > 16) {
            FormatErr(seq, "badarg", reply, sizeof(reply));
        } else {
            CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
            DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
            uint32_t total = 0, peak = 0;
            for (long i = 0; i < count; ++i) {
                const WaveX::Protocol::ControlChangeMessage m(static_cast<uint8_t>(param),
                                                              static_cast<uint8_t>(track),
                                                              (i & 1) ? 30000 : 40000);
                const uint32_t start = DWT->CYCCNT;
                WaveX::AudioEngine::OnControlChange(m);
                const uint32_t cycles = DWT->CYCCNT - start;
                total += cycles;
                peak = cycles > peak ? cycles : peak;
            }
            size_t len = FormatOk(seq, reply, sizeof(reply));
            len = AppendKvInt(reply, sizeof(reply), len, "n", count);
            len = AppendKvInt(reply, sizeof(reply), len, "avg", static_cast<long>(total / count));
            AppendKvInt(reply, sizeof(reply), len, "max", static_cast<long>(peak));
        }
    } else if (std::strcmp(c.verb, "VMAPCOST") == 0) {
        // VMAPCOST <track mask>: main-loop cycles of one voice-map republish
        // of those Tracks, the work a filter/envelope CC costs per pass.
        char word[8];
        long mask = -1;
        if (NextWord(&p, word, sizeof(word)))
            mask = std::strtol(word, nullptr, 0);
        const auto cost = mask > 0 && mask <= 0xFFFF
                              ? WaveX::AudioEngine::DebugRepublishCost(static_cast<uint16_t>(mask))
                              : WaveX::AudioEngine::VoiceMapCost{};
        if (!cost.ok) {
            FormatErr(seq, "busy_or_badarg", reply, sizeof(reply));
        } else {
            size_t len = FormatOk(seq, reply, sizeof(reply));
            len = AppendKvInt(reply, sizeof(reply), len, "cycles", static_cast<long>(cost.cycles));
            AppendKvInt(reply, sizeof(reply), len, "keys", static_cast<long>(cost.keys));
        }
    } else if (std::strcmp(c.verb, "NOTE") == 0) {
        // NOTE <index> <note> <vel> [ON|OFF] [TRACK|MIDI]: the wire's own
        // NoteMessage. TRACK (the default, and what every existing caller
        // means) addresses Track <index> directly, as the Play grid and the
        // sequencer do. MIDI treats <index> as a 1-based MIDI channel and
        // sends it the way the MIDI task forwards a real cable event, so
        // per-Track routing (Track.midi_in) is testable from the bench
        // without one.
        long track, note, vel;
        char onoff[8] = "ON";
        char addr[8] = "TRACK";
        if (!NextInt(&p, &track) || !NextInt(&p, &note) || !NextInt(&p, &vel) || track < 0 ||
            note < 0 || note > 127 || vel < 0 || vel > 127) {
            FormatErr(seq, "badnote", reply, sizeof(reply));
        } else {
            NextWord(&p, onoff, sizeof(onoff));
            NextWord(&p, addr, sizeof(addr));
            const bool on = std::strcmp(onoff, "OFF") != 0;
            const bool by_midi = std::strcmp(addr, "MIDI") == 0;
            // MIDI channels are 1..16 inclusive as displayed; Track
            // indices are 0..15. Different bases, so different bounds -
            // sharing one comparison here rejected MIDI channel 16.
            const bool in_range =
                by_midi ? (track >= 1 && track <= 16) : (track < WAVEX_MIX_TRACKS);
            if (!in_range) {
                FormatErr(seq, "badnote", reply, sizeof(reply));
                WaveX::Log::PrintLine("%s", reply);
                return;
            }
            const uint8_t channel = by_midi ? MidiDisplayToWireChannel(static_cast<uint8_t>(track))
                                            : NoteChannelForTrack(static_cast<uint8_t>(track));
            NoteMessage m(static_cast<uint8_t>(note), static_cast<uint8_t>(vel), channel);
            WaveX::Comm::ProcessInterMcuMessage(on ? MSG_NOTE_ON : MSG_NOTE_OFF,
                                                0,
                                                reinterpret_cast<const uint8_t*>(&m),
                                                sizeof(m));
            FormatOk(seq, reply, sizeof(reply));
        }
#endif
    } else {
        FormatErr(seq, "unknown", reply, sizeof(reply));
    }
    WaveX::Log::PrintLine("%s", reply);
}
#endif

// Runs in USB interrupt context: match bytes and set a flag, nothing else.
// No logging, no allocation, and above all no reset from in here.
static void UsbRxCallback(uint8_t* buff, uint32_t* len) {
    if (buff == nullptr || len == nullptr) {
        return;
    }
    static size_t matched = 0;
    for (uint32_t i = 0; i < *len; ++i) {
        const char c = static_cast<char>(buff[i]);
        if (c == kDfuTriggerToken[matched]) {
            if (++matched == kDfuTriggerLen) {
                s_dfu_requested = true;
                matched = 0;
            }
        } else {
            // A mismatch can still be the start of a fresh match.
            matched = (c == kDfuTriggerToken[0]) ? 1u : 0u;
        }

#if WAVEX_DEBUG_HARNESS_ENABLED
        // The reader drops (and counts) bytes while a line awaits the main
        // loop, so a burst can never scribble over the line being parsed.
        if (s_console_reader.Feed(c)) {
            s_console_line_pending.store(true, std::memory_order_release);
        }
#endif
    }
}

// Card insertion/removal. On removal the filesystem is already unmounted and
// the card is physically gone, so the open WAV handle is dead: drop playback
// rather than let the streaming path keep failing reads against it.
static void OnSdCardEvent(bool inserted) {
    if (inserted) {
        // The browser does NOT refresh by itself - it only re-lists when the
        // user leaves the page and returns - so it has to be told.
        WaveX::Comm::NotifyStorageAvailable();
        return;
    }
#if WAVEX_AUDIO_ENGINE_ENABLED
    if (WaveX::AudioEngine::IsWavPlaying()) {
        WaveX::AudioEngine::CloseWav();
        WAVEX_LOG_DAISY(AUDIO_ENGINE, "SD card removed during playback - audio stopped");
    }
#endif
    // Sent even when nothing was playing: the browser's list refers to files
    // that no longer exist, so it has to be cleared either way.
    WaveX::Comm::NotifyStorageLost();
}

// Initialize DSP objects via AudioEngine
void InitDSP(bool sdram_available) {
    WaveX::AudioEngine::Init(hw, hw.AudioSampleRate(), sdram_available);
}

#if WAVEX_PROFILING_ENABLED
// Callback-counted mailboxes must be drained independently of the foreground
// wall-clock report interval: their two five-second clocks can drift apart.
static void PrintCallbackReports() {
    WaveX::Profiling::CallbackBudgetReport budget;
    if (WaveX::Profiling::callback_budget_mailbox.ConsumeLatest(budget)) {
        WaveX::Log::PrintLine(
            "callback_budget: window=%u calls=%u budget=%u avg=%u min=%u max=%u "
            "ge70=%u ge80=%u ge90=%u over=%u longest=%u inner=1",
            (unsigned)budget.window,
            (unsigned)budget.calls,
            (unsigned)budget.budget,
            (unsigned)(budget.calls ? budget.total_cycles / budget.calls : 0),
            (unsigned)budget.min,
            (unsigned)budget.max,
            (unsigned)budget.ge70,
            (unsigned)budget.ge80,
            (unsigned)budget.ge90,
            (unsigned)budget.over,
            (unsigned)budget.longest);
        // Same cadence, so the gate can pair each window with the sequencer
        // context's (roadmap 2.S). Maxima restart every window.
        const auto k = WaveX::AudioEngine::GetSequencerContextCounters();
        WaveX::AudioEngine::ResetSequencerContextCounters();
        WaveX::Log::PrintLine(
            "seq_context: window=%u runs=%u run_max=%u period_max=%u period_runs_max=%u "
            "published=%u consumed=%u late=%u skipped=%u fb_hw=%u fb_ovf=%u",
            (unsigned)budget.window,
            (unsigned)k.runs,
            (unsigned)k.run_cycles_max,
            (unsigned)k.period_cycles_max,
            (unsigned)k.period_runs_max,
            (unsigned)k.published,
            (unsigned)k.consumed,
            (unsigned)k.late,
            (unsigned)k.skipped,
            (unsigned)k.feedback_high_water,
            (unsigned)k.feedback_overflows);
    }
#if WAVEX_PROFILE_CALLBACK_DETAIL
    WaveX::Profiling::CallbackPeak peak;
    if (WaveX::Profiling::callback_detail_mailbox.ConsumeLatest(peak)) {
        // Every stage below belongs to this exact winning callback. These
        // 5000-block windows are independent of the main-loop dump interval.
        WaveX::Log::PrintLine("callback_peak: window=%u block=%u total_cycles=%u detail=1",
                              (unsigned)peak.window,
                              (unsigned)peak.block,
                              (unsigned)peak.total);
        for (size_t i = 0; i < WaveX::Profiling::kCallbackStages; ++i)
            WaveX::Log::PrintLine("peak_stage: window=%u name=%s cycles=%u calls=%u exclusive=%u",
                                  (unsigned)peak.window,
                                  WaveX::Profiling::kCallbackStageNames[i],
                                  (unsigned)peak.cycles[i],
                                  (unsigned)peak.calls[i],
                                  (unsigned)peak.exclusive[i]);
        WaveX::Log::PrintLine(
            "peak_dispatch: window=%u exception=%u cycles=%u overflow_calls=%u overflow_cycles=%u",
            (unsigned)peak.window,
            (unsigned)peak.irqs.callback_exception,
            (unsigned)peak.irqs.dispatch_cycles,
            (unsigned)peak.irqs.overflow_calls,
            (unsigned)peak.irqs.overflow_cycles);
        for (const auto& irq: peak.irqs.handlers)
            if (irq.exception)
                WaveX::Log::PrintLine("peak_irq: window=%u exception=%u irqn=%d calls=%u cycles=%u",
                                      (unsigned)peak.window,
                                      (unsigned)irq.exception,
                                      (int)irq.exception - 16,
                                      (unsigned)irq.calls,
                                      (unsigned)irq.cycles);
    }
#endif
}

static void PrintProfilingStats(DaisySeed& hw) {
    const auto window = WaveX::Profiling::Profiler::TakeWindow();
    WaveX::Log::PrintLine("\n=== Profiling Stats ===");
    // The target parameters every window was measured under, from the
    // running hardware and the build - the callback-headroom gate
    // (docs/performance_monitoring.md) takes its budget and Image column
    // from this line and rejects a capture without it. Repeated per window
    // so a capture started mid-run still carries it.
    WaveX::Log::PrintLine(
        "profile_config: core_hz=%u sample_rate=%u block_size=%u storage=%s opt=%s link=%s "
        "callback_detail=%u hot_path_logging=%u",
        (unsigned)SystemCoreClock,
        (unsigned)hw.AudioSampleRate(),
        (unsigned)hw.AudioBlockSize(),
        WAVEX_PROFILE_STORAGE,
        WAVEX_PROFILE_OPT,
        WAVEX_MCU_LINK_NAME,
        (unsigned)WAVEX_PROFILE_CALLBACK_DETAIL,
        (unsigned)WAVEX_DAISY_HOT_PATH_LOGGING);
#if WAVEX_PROFILE_OUTPUT_PROBE
    WaveX::Log::PrintLine("output_probe: seed=%u symbol_frames=%u amplitude_milli=50 channel=0",
                          (unsigned)WaveX::Profiling::OutputProbe::kSeed,
                          (unsigned)WaveX::Profiling::OutputProbe::kFramesPerSymbol);
#endif
    for (uint32_t i = 0; i < window.count; ++i) {
        const auto* zone = &window.zones[i];
        if (!zone || zone->entry_count == 0)
            continue;
        // Nanoseconds, not %f microseconds: newlib-nano's vfprintf has no
        // float support in this image, so the old "%.2f" printed nothing and
        // this dump reported empty avg/max/min for its whole life.
        uint32_t avg_ns, min_ns, max_ns;
        zone->GetStatsNs(avg_ns, min_ns, max_ns);
        // Keep raw DWT counts in the line as well as converted time. The
        // periodic callback-headroom gate consumes the cycle fields directly;
        // converting back from integer nanoseconds would add rounding error.
        WaveX::Log::PrintLine(
            "%s: calls=%u avg_cycles=%u max_cycles=%u window_seq=%u trace_dropped=%u "
            "min_cycles=%u last_cycles=%u "
            "avg=%u ns max=%u ns min=%u ns last=%u ns",
            zone->name,
            (unsigned)zone->entry_count,
            (unsigned)zone->GetAvgCycles(),
            (unsigned)zone->max_cycles,
            (unsigned)window.sequence,
            (unsigned)zone->trace_dropped,
            (unsigned)(zone->min_cycles == UINT32_MAX ? 0u : zone->min_cycles),
            (unsigned)zone->last_cycles,
            (unsigned)avg_ns,
            (unsigned)max_ns,
            (unsigned)min_ns,
            (unsigned)WaveX::Profiling::CyclesToNanoseconds(zone->last_cycles));
    }
    WaveX::Log::PrintLine("=======================\n");
}
#endif

int main(void) {
    WaveX::MemorySections::InitStackWatermark();
    // Initialize Daisy Seed hardware.
    //
    // Init(true) selects System::Config::Boost(): SysClk 480 MHz instead of
    // the 400 MHz default, which is the STM32H750's rated maximum. Boost()
    // differs from Defaults() in the CPU frequency and NOTHING else - both
    // already set use_dcache and use_icache - so this does not change cache
    // behaviour or the DMA coherency rules that depend on it.
    //
    // Safe for the peripherals that matter here because the clock tree keeps
    // them off PLL1: SDRAM/FMC runs from PLL2 and the audio SAI from PLL3, so
    // neither the sample memory timing nor the 48 kHz sample rate moves with
    // the core clock. What does move is the TIM2 tick feeding System::GetTick()
    // (PCLK1*2, 200 -> 240 MHz); every site converting ticks to microseconds
    // derives the divisor from System::GetTickFreq() at runtime, so they follow
    // it. Grep before adding a hard-coded one.
    hw.Configure();
    hw.Init(/*boost=*/true);
    // libDaisy initializes RNG in System::Init. Each read is bounded to 100 ms;
    // do this before audio starts, never in the callback or foreground service.
    const uint32_t session_high = daisy::Random::GetValue();
    const uint32_t session_low = daisy::Random::GetValue();
    WaveX::Comm::InitBackendSession(session_high, session_low);
    // Before anything reads DTCM-placed state: the section is (NOLOAD) and
    // libDaisy's startup does not cover it, so its initializers never landed.
    WaveX::MemorySections::InitDtcmBss();
    WaveX::MemorySections::InitItcm();
    WaveX::MemorySections::InitCallbackSram();

    // Initialize USB CDC for debugging
    wavex_cdc_storage_init();
    hw.usb_handle.Init(UsbHandle::FS_INTERNAL);

    // Route logging through the non-blocking ring before anything logs. See
    // comm/log_ring.h: libDaisy's Logger spins unbounded on a busy CDC
    // endpoint, which stalls the loop that refills the audio ring.
    WaveX::Log::Init(&hw);

    // Start USB CDC logging. WAVEX_DAISY_WAIT_FOR_SERIAL=1 (bench builds)
    // blocks here - and on every subsequent PrintLine - until a terminal
    // attaches; the default 0 boots standalone and drops early logs instead
    // (hardware_config.h / review H8).
    hw.StartLog(WAVEX_DAISY_WAIT_FOR_SERIAL != 0);

    // Listen for the host's DFU trigger token. Registered after StartLog so it
    // cannot be clobbered by the logger's own USB bring-up; the logger only
    // ever transmits, so there is no callback to conflict with.
    hw.usb_handle.SetReceiveCallback(UsbRxCallback, UsbHandle::FS_INTERNAL);

    // Add delay to ensure USB CDC is ready before logging
    System::Delay(100);

    WAVEX_LOG_DAISY(INTER_MCU_LINK, "=== WAVEX DAISY BOOT START ===");
    WAVEX_LOG_DAISY(INTER_MCU_LINK, "Hardware initialized successfully");
    WAVEX_LOG_DAISY(INTER_MCU_LINK, "USB CDC logging active");
    WAVEX_LOG_DAISY(INTER_MCU_LINK, "SPI Link Enabled: %d", WAVEX_SPI_LINK_ENABLED);
    WAVEX_LOG_DAISY(INTER_MCU_LINK, "SPI DMA Enabled: %d", WAVEX_SPI_DMA_ENABLED);

    // Initialize SD card (SDMMC + FatFS) if enabled
    bool sd_available = false;
#if WAVEX_DAISY_SD_CARD_ENABLED && (WAVEX_DAISY_SD_CARD_BACKEND == 1)
    WAVEX_LOG_DAISY(INTER_MCU_LINK, "SD: Starting SD card initialization...");
    uint32_t sd_start_time = System::GetNow();

#if WAVEX_DAISY_SD_DEBUG
    WAVEX_LOG_DAISY(INTER_MCU_LINK, "SD: InitAndMount start");
#endif
    WaveX::Storage::SdSdio::SetCardEventCallback(OnSdCardEvent);
    sd_available = WaveX::Storage::SdSdio::InitAndMount(hw);

    uint32_t sd_init_time = System::GetNow() - sd_start_time;
    WAVEX_LOG_DAISY(
        INTER_MCU_LINK, "SD: Initialization completed in %lu ms", (unsigned long)sd_init_time);
    if (sd_available) {
#if WAVEX_DAISY_SD_DEBUG
        WAVEX_LOG_DAISY(INTER_MCU_LINK, "SD: InitAndMount SUCCESS");
#endif
        // Give SD card time to stabilize after mount
        WAVEX_LOG_DAISY(INTER_MCU_LINK, "DEBUG: Starting SD card stabilization delay...");
        System::Delay(200);
        WAVEX_LOG_DAISY(INTER_MCU_LINK, "DEBUG: SD card stabilization delay complete");
    } else {
        WAVEX_LOG_DAISY(INTER_MCU_LINK, "SD: InitAndMount FAILED - no card or mount error");
    }
#endif

    // Initialize SDRAM (required for sample RAM manager)
    WAVEX_LOG_DAISY(INTER_MCU_LINK, "=== SDRAM INIT START ===");
    WAVEX_LOG_DAISY(INTER_MCU_LINK, "Initializing SDRAM...");
    System::Delay(10);  // Small delay before SDRAM init

    SdramHandle::Result sdram_result = hw.sdram_handle.Init();

    if (sdram_result != SdramHandle::Result::OK) {
        WAVEX_LOG_DAISY(
            INTER_MCU_LINK, "SDRAM initialization FAILED! Result: %d", (int)sdram_result);
#if WAVEX_SRAM_DEBUG
        // Debug runtime requires SDRAM; do not construct or start audio on failure.
        while (true)
            System::Delay(1000);
#endif
        // Continue with streaming-only audio. The audio engine receives this
        // state and leaves all SDRAM-backed sample operations disabled.
    } else {
        WAVEX_LOG_DAISY(INTER_MCU_LINK, "SDRAM initialized successfully");
    }
    WAVEX_LOG_DAISY(INTER_MCU_LINK, "=== SDRAM INIT COMPLETE ===");

#if WAVEX_SRAM_DEBUG
    const auto runtime_start = reinterpret_cast<uintptr_t>(&__wavex_debug_runtime_start__);
    const auto runtime_end = reinterpret_cast<uintptr_t>(&__wavex_debug_runtime_end__);
    std::memset(reinterpret_cast<void*>(runtime_start), 0, runtime_end - runtime_start);
#endif

    // Initialize audio (if enabled)
    WAVEX_LOG_DAISY(INTER_MCU_LINK, "=== AUDIO ENGINE INIT START ===");

#if WAVEX_AUDIO_ENGINE_ENABLED
    hw.SetAudioBlockSize(Timebase::kBlockSize);  // 48-sample blocks → 1 kHz control tick
    // 48 kHz: preserves the 1-block = 1-ms control-tick invariant (48-sample
    // blocks). Decision recorded 2026-07-03 - see timebase.hpp and
    // docs/dma-timing-review-2026-07-03.md Finding 1. 44.1 kHz WAV content
    // is rate-converted at playback (PumpWavIO resampler for streaming/
    // audition; VoiceInstance::increment scaling for RAM-resident samples).
    hw.SetAudioSampleRate(SaiHandle::Config::SampleRate::SAI_48KHZ);

    // Initialize DSP objects
    InitDSP(sdram_result == SdramHandle::Result::OK);
    WAVEX_LOG_DAISY(AUDIO_ENGINE, "DSP objects initialized");

    // Load the persisted CV calibration table (item 5 stage 4) - after
    // SD mount and engine init, before audio starts flushing CVs.
    if (sd_available) {
        WaveX::AudioEngine::LoadCvCalFromSd();
    }
#if WAVEX_DAISY_SFZ_BOOT_ENABLED
    // Narrow SFZ v1 trigger (docs/features/sfz-import.md): load the
    // conventional voice into MIDI channel/slot 0 before audio starts.
    // Missing/invalid files are non-fatal; the engine keeps its existing
    // single-sample note route available.
    if (sd_available && sdram_result == SdramHandle::Result::OK) {
        WaveX::AudioEngine::LoadSfzVoice(WAVEX_DAISY_SFZ_BOOT_PATH, 0);
    }
#endif
#else
    WAVEX_LOG_DAISY(AUDIO_ENGINE, "Audio engine disabled (WAVEX_AUDIO_ENGINE_ENABLED = 0)");
#endif

// AudioEngine already initializes sampler and CV bus internally
#if WAVEX_AUDIO_ENGINE_ENABLED
    // Configure interrupt priorities to prevent audio starvation
    // Audio DMA should have higher priority (lower number) than SPI
    // Debug USB yields to the audio DMA deadline.
    HAL_NVIC_SetPriority(OTG_FS_IRQn, 8, 0);
    HAL_NVIC_SetPriority(OTG_FS_EP1_IN_IRQn, 8, 0);
    HAL_NVIC_SetPriority(OTG_FS_EP1_OUT_IRQn, 8, 0);
    HAL_NVIC_SetPriority(SAI1_IRQn, 5, 0);
    HAL_NVIC_SetPriority(DMA1_Stream0_IRQn, 5, 0);  // SAI1 DMA A
    HAL_NVIC_SetPriority(DMA1_Stream1_IRQn, 5, 0);  // SAI1 DMA B
    HAL_NVIC_SetPriority(SAI2_IRQn, 6, 0);
    HAL_NVIC_SetPriority(DMA1_Stream3_IRQn, 6, 0);  // SAI2 DMA A
    HAL_NVIC_SetPriority(DMA1_Stream4_IRQn, 6, 0);  // SAI2 DMA B
    // Sequencer context (roadmap 2.S): pended by the audio callback, runs
    // below both SAIs and level with the UART link, so neither preempts the
    // other. Set before StartAudio, the first pend.
    HAL_NVIC_SetPriority(PendSV_IRQn, 7, 0);

    // libDaisy's SdmmcHandler installs SDMMC1_IRQn at priority 0
    // (per/sdmmc.cpp:84) - ABOVE audio - and SD init runs earlier in this
    // function, so nothing had corrected it. Every SD transfer's interrupt
    // could therefore preempt the audio callback, inverting the §7.1.5
    // hierarchy (audio highest). Re-set below audio and above the SPI link.
    // Safe to demote: SDMMC1 moves data through its own IDMA, so this IRQ
    // only signals completion; a few microseconds of added latency cannot
    // overrun the FIFO.
    HAL_NVIC_SetPriority(SDMMC1_IRQn, 8, 0);

    // Set SPI DMA to lower priority than audio (higher number = lower priority)
    HAL_NVIC_SetPriority(DMA2_Stream2_IRQn, 10, 0);  // SPI1 DMA RX
    HAL_NVIC_SetPriority(DMA2_Stream3_IRQn, 10, 0);  // SPI1 DMA TX
    HAL_NVIC_EnableIRQ(DMA2_Stream2_IRQn);
    HAL_NVIC_EnableIRQ(DMA2_Stream3_IRQn);
    WAVEX_LOG_DAISY(
        INTER_MCU_LINK,
        "Interrupt priorities configured: Audio DMA=5/6, sequencer PendSV=7, SDMMC=8, SPI DMA=10");
#endif

    // Initialize communication with ESP32
    WAVEX_LOG_DAISY(INTER_MCU_LINK, "=== COMMUNICATION INIT START ===");

    // Select the link CRC before any frame is built or checked.
    {
        const auto crc = WaveX::UartProtocol::UartCrcHardwareSelfTest();
        if (crc.available) {
            WAVEX_LOG_DAISY(INTER_MCU_LINK,
                            "Link CRC: %s; %lu bytes hw %lu cyc, table %lu cyc, bitwise %lu cyc",
                            crc.match ? "hardware" : "MISMATCH, software fallback",
                            (unsigned long)crc.bytes,
                            (unsigned long)crc.hw_cycles,
                            (unsigned long)crc.sw_cycles,
                            (unsigned long)crc.bitwise_cycles);
        }
    }

#if WAVEX_SPI_LINK_ENABLED
    WaveX::Comm::s_hw = &hw;
    if (!WaveX::Comm::Spi_Init(hw, &spi_handle))
        WaveX::Log::PrintLine("DAISY: SPI init failed; link offline");
#else
    WaveX::Comm::UartLinkInit(&hw);
    WaveX::Comm::UartLinkStart();
    // dsy_dma_init installs UART DMA IRQs at priority 0. Restore the §7.1.5
    // hierarchy after the WaveX UART4 driver initializes both streams:
    // audio (5/6), UART full-duplex RX/TX (7), dormant SPI link (10).
    HAL_NVIC_SetPriority(UART4_IRQn, 7, 0);
    HAL_NVIC_SetPriority(DMA1_Stream5_IRQn, 7, 0);
    HAL_NVIC_SetPriority(DMA2_Stream4_IRQn, 7, 0);
    WAVEX_LOG_DAISY(INTER_MCU_LINK,
                    "DAISY: UART full-duplex DMA started (IRQ priority 7, below audio)");
#endif
    WaveX::Log::PrintLine("DAISY: MCU link=" WAVEX_MCU_LINK_NAME);

// Start audio callback system
#if WAVEX_AUDIO_ENGINE_ENABLED
#if WAVEX_PROFILE_CALLBACK_DETAIL
    WaveX::Profiling::InitCallbackIrqs();
#endif
    hw.StartAudio(WaveX::AudioEngine::Callback);
    WAVEX_LOG_DAISY(AUDIO_ENGINE, "Audio engine started - callback system active");
#else
    WAVEX_LOG_DAISY(AUDIO_ENGINE, "Audio engine disabled (WAVEX_AUDIO_ENGINE_ENABLED = 0)");
#endif

    // Main loop
    // Periodic liveness beacon: respond proactively every ~1s with basic health
    uint32_t last_beacon = System::GetNow();
    uint32_t last_meter_send = System::GetNow();
#if WAVEX_PROFILING_ENABLED
    uint32_t last_profile_print = 0;
#endif
    bool wav_started = false;
    static uint32_t loop_counter = 0;

    WAVEX_LOG_DAISY(INTER_MCU_LINK, "=== BOOT COMPLETE - ENTERING MAIN LOOP ===");

    // Main loop
    while (1) {
#if WAVEX_DAISY_LOOP_PROBE_ENABLED
        s_loop_probe.Write(true);
#endif

#if WAVEX_MCU_LINK_DEBUG
        if (loop_counter == 0) {
            WAVEX_LOG_DAISY(INTER_MCU_LINK, "Daisy main loop started.");
        }
#endif

        loop_counter++;

        // Host adjusted the runtime log levels over CDC. Parse on the main
        // loop (log_ring context rules), reply through the ring so the host
        // script gets confirmation on the same port it sent the command.
#if WAVEX_DEBUG_HARNESS_ENABLED
        if (s_console_line_pending.load(std::memory_order_acquire)) {
            WaveX::Debug::Command cmd;
            if (WaveX::Debug::ParseCommand(s_console_reader.Line(), cmd)) {
                DispatchConsoleCommand(cmd);
            }
            s_console_line_pending.store(false, std::memory_order_release);
            s_console_reader.Release();
        }
#endif

        // Host asked us to hand the USB port over to the bootloader. Do it
        // from the main loop, not the USB ISR, and give the log a moment to
        // drain over CDC before the port disappears.
        if (s_dfu_requested) {
            s_dfu_requested = false;
            WAVEX_LOG_DAISY(INTER_MCU_LINK, "DFU trigger received - rebooting to bootloader");
            System::Delay(50);
#if WAVEX_AUDIO_ENGINE_ENABLED
            hw.StopAudio();
#endif
            System::ResetToBootloader(System::BootloaderMode::DAISY_INFINITE_TIMEOUT);
        }

        uint32_t current_time = System::GetNow();

        WaveX::Comm::LinkProcess();
        WaveX::Comm::PumpBrowseResponse();
        WaveX::Storage::CardService::Pump();

        // Push at most one USB packet of buffered log output. Non-blocking:
        // a busy or unread endpoint costs nothing here.
        WaveX::Log::Drain();

#if WAVEX_DAISY_SD_CARD_ENABLED && (WAVEX_DAISY_SD_CARD_BACKEND == 1)
        // Debounced card-detect read; handles hot-swap without a reboot.
#if WAVEX_AUDIO_ENGINE_ENABLED
        // USB import exclusively owns SD through preparation, raw DMA and
        // publication. Its transfer detects failures; do not remount mid-copy.
        if (!WaveX::AudioEngine::UsbStorageBusy())
#endif
            WaveX::Storage::SdSdio::Poll();
        WaveX::Storage::SdIo::Report();
#if WAVEX_DEBUG_HARNESS_ENABLED
#if WAVEX_AUDIO_ENGINE_ENABLED
        if (!WaveX::AudioEngine::UsbStorageBusy())
#endif
            s_sd_probe.Pump();
#endif
#endif

#if WAVEX_AUDIO_ENGINE_ENABLED
        // The audio engine aborts playback itself when reads stop working;
        // the frontend has no way to learn that except by being told.
        if (WaveX::AudioEngine::TakePlaybackAborted()) {
            WaveX::Comm::NotifyStorageLost();
        }
#endif

// Check for audio underruns (logging handled here to avoid blocking audio callback)
#if WAVEX_AUDIO_ENGINE_ENABLED
        WaveX::AudioEngine::CheckAndLogUnderruns();
        // Stage A paraphonic CV: flush tick-staged DAC values (blocking
        // I2C ~225 us; §7.1.4-compliant on the main loop, item 5).
        WaveX::AudioEngine::FlushCv();
#endif

// Pump WAV I/O for audio playback (including audition)
#if WAVEX_AUDIO_ENGINE_ENABLED
        if (WaveX::AudioEngine::ShouldPumpWavIO()) {
            // Measure in ticks, convert once. GetTick() is the raw TIM2
            // counter (period 0xFFFFFFFF), so an unsigned delta stays exact
            // across its wrap. GetUs() is that counter divided by MHz, which
            // wraps at 2^32/200 = 21474836 - NOT a power of two - so
            // subtracting two GetUs() readings across a wrap yields garbage
            // (the "LONG I/O: 4273494187 us" line). Ticks count at PCLK1*2,
            // which is 240 MHz now that main() boosts SysClk to 480 MHz - and
            // was 200 MHz before it did. Hence GetTickFreq() below rather than
            // a constant: the rate is a consequence of the clock setup, not a
            // property of the board.
            // Hoisted: GetTickFreq() reaches HAL_RCC_GetSysClockFreq(),
            // which recomputes the PLL tree in floating point. Fine once,
            // wasteful on every pump - which is where I first put it.
#if WAVEX_DAISY_HOT_PATH_LOGGING
            static const uint32_t io_ticks_per_us = System::GetTickFreq() / 1000000u;
            uint32_t io_start = System::GetTick();
#endif
            WaveX::AudioEngine::PumpWavIO();
#if WAVEX_DAISY_HOT_PATH_LOGGING
            uint32_t io_duration = (System::GetTick() - io_start) / io_ticks_per_us;

            // Log long I/O operations that might cause audio pauses. A normal
            // pump with resampling costs 1.7-5 ms, so a 1 ms threshold fired
            // on every pump and the USB CDC write itself stole main-loop time
            // from the refill - the logging caused the underruns it was
            // reporting. Only flag genuine outliers.
            if (io_duration > 10000) {  // More than 10ms
                WAVEX_LOG_DAISY(AUDIO_ENGINE,
                                "LONG I/O: %u us (might cause audio pause)",
                                (unsigned)io_duration);
            }
#endif  // WAVEX_DAISY_HOT_PATH_LOGGING
        }
#endif

// Advance any waveform envelope scan (roadmap 1.5.5), after the WAV pump:
// the refill is the thing with a deadline, so the envelope gets what is left
// over rather than competing for it. PumpEnvelopeJob is itself budgeted
// (including partial columns and retained TX packets) and returns when no scan is
// in flight, which is the normal state.
#if WAVEX_AUDIO_ENGINE_ENABLED
        // SFZ inspection/loading is one bounded cooperative step per pass.
        // It follows the deadline-driven streaming refill; a LOAD closes the
        // audition first, while a lightweight PROBE yields between files.
        WaveX::AudioEngine::PumpSaveRecovery();
        WaveX::AudioEngine::PumpCvCalSave();
        WaveX::AudioEngine::PumpRecording();
        WaveX::AudioEngine::PumpProjectSession();
        WaveX::AudioEngine::PumpSampleFile();
        WaveX::AudioEngine::PumpSampleProcess();
        WaveX::AudioEngine::PumpUsbStorage();
        WaveX::AudioEngine::PumpSampleLoad();
        WaveX::AudioEngine::PumpVoiceLoad();
        WaveX::AudioEngine::PumpEnvelopeJob();
        WaveX::AudioEngine::PumpTrackBinding();
        WaveX::AudioEngine::PumpControlEdits();
        WaveX::AudioEngine::PumpSequencerState();
        WaveX::AudioEngine::PumpMixMeters();
        WaveX::AudioEngine::PumpSamplePlayhead();
#endif

// Log SPI processing to verify it continues during auditioning
#if WAVEX_MCU_LINK_PACKET_DEBUG && WAVEX_DAISY_HOT_PATH_LOGGING
        static uint32_t spi_debug_count = 0;
        if (++spi_debug_count % 1000 == 0) {
            WAVEX_LOG_DAISY(INTER_MCU_LINK,
                            "SPI message processing active (loop %lu)",
                            (unsigned long)loop_counter);
        }
#endif

        bool send_beacon = (current_time - last_beacon >= 1000);

#if WAVEX_DAISY_HOT_PATH_LOGGING
        // Optional foreground diagnostics; timing reports below stay independent.
        static uint32_t last_stats_report = 0;
        static uint32_t stats_report_tick = 0;
        if (current_time - last_stats_report >= 5000) {
            last_stats_report = current_time;
            ++stats_report_tick;
#if WAVEX_AUDIO_ENGINE_ENABLED
            // Report every interval WHILE PLAYING and throttle to every 10th
            // when idle - the inverse of the first cut. Throttling during
            // playback produced zero stats for any audition shorter than
            // 50 s, i.e. no data exactly when the ring is under load and
            // something might be wrong. The block is 1-2 lines per interval;
            // the log volume that actually hurt was the per-pump LONG I/O
            // and per-episode underrun lines, both now rate-limited.
            const bool stats_throttled =
                !WaveX::AudioEngine::IsWavPlaying() && (stats_report_tick % 10 != 0);
            if (!stats_throttled) {
                uint32_t io_count, max_io_duration, last_io_duration;
                WaveX::AudioEngine::GetIOStats(io_count, max_io_duration, last_io_duration);
                // now/blocks give every other number a time base and say
                // which clock stopped. blocks advances at 1 kHz from the SAI
                // DMA interrupt, so over a nominal 5 s interval:
                //   dt ~5000, blocks ~5000 -> both healthy; a stall is
                //                             downstream (codec/analog)
                //   dt ~5000, blocks <<5000 -> audio callback starved: look
                //                              at IRQ priorities, not I/O
                //   dt >>5000              -> the main loop itself stalled
                static uint32_t last_blocks = 0;
                static uint32_t last_now = 0;
                const uint32_t now_ms = System::GetNow();
                const uint32_t blocks = WaveX::AudioEngine::GetCallbackBlocks();
                WAVEX_LOG_DAISY(AUDIO_ENGINE,
                                "I/O Stats: count=%u, max=%u ticks, last=%u ticks | "
                                "now=%lu dt=%lu blocks=+%lu cpu=%d%% logdrop=%lu",
                                (unsigned)io_count,
                                (unsigned)max_io_duration,
                                (unsigned)last_io_duration,
                                (unsigned long)now_ms,
                                (unsigned long)(now_ms - last_now),
                                (unsigned long)(blocks - last_blocks),
                                (int)(WaveX::AudioEngine::GetAvgCpuLoad() * 100.0f),
                                (unsigned long)WaveX::Log::DroppedBytes());

                // How close the ring came to empty this interval. 2048 frames
                // is full (~42 ms); a low figure with no underruns means the
                // margin is being eaten periodically, which is audible long
                // before it ever reaches zero.
                //
                // TakeRingLowWater()/TakeIOThroughput() are destructive
                // reads (they reset the interval on every call). DiagPushTick
                // drains the same counters whenever a diagnostics client is
                // subscribed, and two destructive consumers on independent
                // timers silently steal each other's window - the low-water
                // figure this block reports can read "healthy" solely
                // because diag_push already claimed the real dip a moment
                // earlier. Cede ownership to diag_push while it is active
                // rather than fight it over the same counters.
                const bool diag_owns_counters = WaveX::Comm::DiagIsSubscribed();
                if (!diag_owns_counters) {
                    WAVEX_LOG_DAISY(AUDIO_ENGINE,
                                    "RING: low_water=%lu of %u frames",
                                    (unsigned long)WaveX::AudioEngine::TakeRingLowWater(),
                                    2048u);
                } else {
                    WAVEX_LOG_DAISY(AUDIO_ENGINE, "RING: low_water owned by diag subscriber");
                }

#if WAVEX_DAISY_SD_DEBUG
                // Throughput/latency for THIS interval. Rates are derived from
                // the measured dt rather than the nominal 5 s, so a late
                // report does not read as a throughput drop. Computed
                // unconditionally (not just when this block owns the
                // counters): the WAVEX_DAISY_UART_PERF_DEBUG block further
                // down reuses dt_ms and needs it in scope either way.
                const uint32_t dt_ms = (now_ms - last_now) ? (now_ms - last_now) : 1u;
                if (!diag_owns_counters) {
                    uint32_t sd_bytes, sd_reads, sd_avg_us, sd_min_us, sd_max_us;
                    WaveX::AudioEngine::TakeIOThroughput(
                        sd_bytes, sd_reads, sd_avg_us, sd_min_us, sd_max_us);
                    WAVEX_LOG_DAISY(AUDIO_ENGINE,
                                    "SD PERF: %lu KB/s (%lu reads, %lu B) latency avg=%lu us "
                                    "min=%lu us max=%lu us @ %s",
                                    (unsigned long)((uint64_t)sd_bytes * 1000u / dt_ms / 1024u),
                                    (unsigned long)sd_reads,
                                    (unsigned long)sd_bytes,
                                    (unsigned long)sd_avg_us,
                                    (unsigned long)sd_min_us,
                                    (unsigned long)sd_max_us,
                                    WaveX::Storage::SdSdio::CurrentSpeedName());
                } else {
                    WAVEX_LOG_DAISY(AUDIO_ENGINE, "SD PERF: owned by diag subscriber");
                }
#endif

                uint32_t io_errors = 0, io_last_err = 0;
                WaveX::AudioEngine::GetIOErrors(io_errors, io_last_err);
                if (io_errors > 0) {
                    WAVEX_LOG_DAISY(AUDIO_ENGINE,
                                    "SD ERRORS: %lu failed reads, last FatFS result=%lu",
                                    (unsigned long)io_errors,
                                    (unsigned long)io_last_err);
                }

                // Output level, so a healthy-looking clock can be told apart
                // from a healthy clock emitting silence. blocks advancing with
                // peak at zero means the DSP is producing nothing (a data
                // problem); peak non-zero while audio is inaudible puts the
                // fault after the DSP - codec, SAI, or analog.
                WaveX::AudioEngine::BlockMeters lvl;
                WaveX::AudioEngine::GetMeters(lvl);
                WAVEX_LOG_DAISY(AUDIO_ENGINE,
                                "LEVEL: peakL=%d peakR=%d rmsL=%d rmsR=%d (x1000)",
                                (int)(lvl.peakL * 1000.0f),
                                (int)(lvl.peakR * 1000.0f),
                                (int)(lvl.rmsL * 1000.0f),
                                (int)(lvl.rmsR * 1000.0f));
                last_blocks = blocks;
                last_now = now_ms;

#if WAVEX_DAISY_STREAM_DEBUG
                // Where the chain stops when an audition goes silent:
                //   playing=1 prebuf=0        -> stuck pre-buffering (SD/convert)
                //   playing=1 prebuf=1 peak=0 -> data reaches the ring as silence
                //   playing=1 prebuf=1 peak>0 -> DSP is fine; look at codec/analog
                WaveX::AudioEngine::BlockMeters dbg_meters;
                WaveX::AudioEngine::GetMeters(dbg_meters);
                uint32_t dbg_filled, dbg_target, dbg_sr;
                uint8_t dbg_ch, dbg_bits;
                WaveX::AudioEngine::GetStreamDebug(
                    dbg_filled, dbg_target, dbg_sr, dbg_ch, dbg_bits);
                WAVEX_LOG_DAISY(AUDIO_ENGINE,
                                "STREAM: playing=%d prebuf=%u/%u peakL=%d peakR=%d (x1000) "
                                "wav=%luHz ch=%u bits=%u",
                                (int)WaveX::AudioEngine::IsWavPlaying(),
                                (unsigned)dbg_filled,
                                (unsigned)dbg_target,
                                (int)(dbg_meters.peakL * 1000.0f),
                                (int)(dbg_meters.peakR * 1000.0f),
                                (unsigned long)dbg_sr,
                                (unsigned)dbg_ch,
                                (unsigned)dbg_bits);
                uint32_t dbg_free, dbg_want, dbg_res, dbg_pushes;
                WaveX::AudioEngine::GetStreamDiscardDebug(dbg_free, dbg_want, dbg_res, dbg_pushes);
                WAVEX_LOG_DAISY(AUDIO_ENGINE,
                                "STREAM2: free=%u want=%u resampled=%u pushes=%u",
                                (unsigned)dbg_free,
                                (unsigned)dbg_want,
                                (unsigned)dbg_res,
                                (unsigned)dbg_pushes);

#endif  // WAVEX_DAISY_STREAM_DEBUG

#if WAVEX_DAISY_UART_PERF_DEBUG
                // total_us against the interval says what fraction of the
                // main loop the link consumed; max_us says whether any single
                // pass was long enough to matter to the ring refill.
                WaveX::Comm::LinkPerfSample uart_perf;
                WaveX::Comm::TakeLinkPerf(uart_perf);
                WAVEX_LOG_DAISY(INTER_MCU_LINK,
                                WAVEX_MCU_LINK_NAME
                                " PERF: %lu calls, %lu us total (%lu.%02lu%% of loop) "
                                "avg=%lu us max=%lu us | rx %lu B/%lu fr, tx %lu B/%lu fr | "
                                "err=%lu seqdrop=%lu ovf=%lu",
                                (unsigned long)uart_perf.calls,
                                (unsigned long)uart_perf.total_us,
                                (unsigned long)(uart_perf.total_us / (dt_ms * 10u)),
                                (unsigned long)((uart_perf.total_us * 100u / (dt_ms * 10u)) % 100u),
                                (unsigned long)uart_perf.avg_us,
                                (unsigned long)uart_perf.max_us,
                                (unsigned long)uart_perf.rx_bytes,
                                (unsigned long)uart_perf.rx_frames,
                                (unsigned long)uart_perf.tx_bytes,
                                (unsigned long)uart_perf.tx_frames,
                                (unsigned long)uart_perf.errors,
                                (unsigned long)uart_perf.seq_drops,
                                (unsigned long)uart_perf.queue_overflows);
#endif

                WaveX::Comm::LinkLogStats();
            }  // !stats_throttled
#else
            // Log selected-link stats
            WaveX::Comm::LinkLogStats();
#endif
        }

#endif  // WAVEX_DAISY_HOT_PATH_LOGGING

        if (send_beacon) {
#if WAVEX_MCU_LINK_PACKET_DEBUG && WAVEX_DAISY_HOT_PATH_LOGGING
            WAVEX_LOG_DAISY(INTER_MCU_LINK, "Sending heartbeat during auditioning (if active)");
#endif
            // Create heartbeat message using flexible packet system with detailed CPU metrics
            WaveX::Protocol::HeartbeatMessage heartbeat_msg(
                current_time,  // uptime_ms
                0,             // rx_total (placeholder)
                loop_counter,  // loop_counter
                (uint16_t)(WaveX::AudioEngine::GetAvgCpuLoad() *
                           1000.0f),  // cpu_avg_percent (scaled by 10)
                (uint16_t)(WaveX::AudioEngine::GetMinCpuLoad() *
                           1000.0f),  // cpu_min_percent (scaled by 10)
                (uint16_t)(WaveX::AudioEngine::GetMaxCpuLoad() *
                           1000.0f)  // cpu_max_percent (scaled by 10)
            );

            heartbeat_msg.backend_session = WaveX::Comm::BackendSession();
            WaveX::AudioEngine::FillHeartbeatSampleMem(heartbeat_msg);
            int heartbeat_result = WaveX::Comm::LinkSend(
                WaveX::Protocol::MSG_HEARTBEAT, &heartbeat_msg, sizeof(heartbeat_msg));
            (void)heartbeat_result;  // read only by the packet-debug log below
#if WAVEX_MCU_LINK_PACKET_DEBUG && WAVEX_DAISY_HOT_PATH_LOGGING
            WAVEX_LOG_DAISY(INTER_MCU_LINK, "Heartbeat send result: %d", heartbeat_result);
#endif

#if WAVEX_MCU_LINK_PACKET_DEBUG && WAVEX_DAISY_HOT_PATH_LOGGING
            float avg_cpu = WaveX::AudioEngine::GetAvgCpuLoad() * 100.0f;
            float min_cpu = WaveX::AudioEngine::GetMinCpuLoad() * 100.0f;
            float max_cpu = WaveX::AudioEngine::GetMaxCpuLoad() * 100.0f;
            WAVEX_LOG_DAISY(INTER_MCU_LINK,
                            "CPU in heartbeat: avg=%.1f%% min=%.1f%% max=%.1f%% -> scaled=%u/%u/%u",
                            avg_cpu,
                            min_cpu,
                            max_cpu,
                            (unsigned int)heartbeat_msg.cpu_avg_percent,
                            (unsigned int)heartbeat_msg.cpu_min_percent,
                            (unsigned int)heartbeat_msg.cpu_max_percent);
            WAVEX_LOG_DAISY(INTER_MCU_LINK,
                            WAVEX_MCU_LINK_NAME " Heartbeat sent: uptime=%lu loop_counter=%lu",
                            (unsigned long)current_time,
                            (unsigned long)loop_counter);
#endif
            last_beacon = current_time;
        }

        // Diagnostics telemetry. No-op unless the frontend has subscribed, so
        // this costs one comparison per pass while the page is closed.
        WaveX::Comm::DiagPushTick(current_time);

// Periodic meter update - Daisy (backend) sends to ESP32 (frontend)
// Enable during audition for audio level display
// Send meters during audition (when WAV is playing)
#if WAVEX_AUDIO_ENGINE_ENABLED
        bool should_send_meters =
            WaveX::AudioEngine::IsWavPlaying() &&
            (current_time - last_meter_send >= WAVEX_AUDIO_METERS_SEND_INTERVAL_MS);
#else
        bool should_send_meters = false;
#endif

        // Playback position, at a fifth of the meter rate. A progress bar does
        // not need 20-50 Hz, and this shares the audition's send budget with
        // the meters rather than adding a second periodic sender.
        static uint32_t s_pos_divider = 0;
        if (should_send_meters && (++s_pos_divider % 5u) == 0u) {
            uint32_t played = 0, region = 0;
            if (WaveX::AudioEngine::GetPlaybackPosition(played, region) && region > 0) {
                WaveX::Protocol::SampleStatusMessage pos{};
                pos.state = 1;  // playing
                pos.frames_played = played;
                pos.sample_rate = region;  // region length, so the UI can scale
                WaveX::Comm::LinkSend(WaveX::Protocol::MSG_SAMPLE_STATUS, &pos, sizeof(pos));
            }
        }

        if (should_send_meters) {
            last_meter_send = current_time;
#if WAVEX_MCU_LINK_PACKET_DEBUG && WAVEX_DAISY_HOT_PATH_LOGGING
            WAVEX_LOG_DAISY(INTER_MCU_LINK, "Sending meter update during auditioning (if active)");
#endif
            WaveX::AudioEngine::BlockMeters m;
            WaveX::AudioEngine::GetMeters(m);
            // Quantize to Q15 and clamp
            uint16_t q_rmsL = (uint16_t)(fminf(1.f, m.rmsL) * 32767.f);
            uint16_t q_rmsR = (uint16_t)(fminf(1.f, m.rmsR) * 32767.f);
            uint16_t q_pkL = (uint16_t)(fminf(1.f, m.peakL) * 32767.f);
            uint16_t q_pkR = (uint16_t)(fminf(1.f, m.peakR) * 32767.f);

            // Create the meter push message for the selected transport
            WaveX::Protocol::MeterPushMessage meter_msg(q_rmsL,  // rms_left
                                                        q_rmsR,  // rms_right
                                                        q_pkL,   // peak_left
                                                        q_pkR    // peak_right
            );

            // All traffic, including meters, follows the selected transport
            int result = WaveX::Comm::LinkSend(
                WaveX::Protocol::MSG_METER_PUSH, &meter_msg, sizeof(meter_msg));
            (void)result;  // read only by the packet-debug log below
#if WAVEX_MCU_LINK_PACKET_DEBUG && WAVEX_DAISY_HOT_PATH_LOGGING
            if (result > 0) {
                WAVEX_LOG_DAISY(INTER_MCU_LINK,
                                "Sent meter data via " WAVEX_MCU_LINK_NAME
                                ": RMS L=%u R=%u, Peak L=%u R=%u",
                                (unsigned)q_rmsL,
                                (unsigned)q_rmsR,
                                (unsigned)q_pkL,
                                (unsigned)q_pkR);
            } else {
                WAVEX_LOG_DAISY(INTER_MCU_LINK,
                                "Failed to send meter data via " WAVEX_MCU_LINK_NAME ": result=%d",
                                result);
            }
#endif
        }

#if WAVEX_DAISY_SD_CARD_ENABLED && (WAVEX_DAISY_SD_CARD_BACKEND == 1)
        // SD card is available but we don't auto-play - waiting for audition commands
        if (sd_available && !wav_started) {
#if WAVEX_DAISY_SD_DEBUG
            WAVEX_LOG_DAISY(AUDIO_ENGINE,
                            "SD: card ready, waiting for audition commands (no auto-play)");
#endif
            // Mark as "started" to prevent re-scanning, but don't actually start playback
            wav_started = true;
        }
#endif

#if WAVEX_PROFILING_ENABLED
        PrintCallbackReports();
        if (current_time - last_profile_print >= 5000) {
            PrintProfilingStats(hw);
            last_profile_print = current_time;
        }
#endif
    }
}
