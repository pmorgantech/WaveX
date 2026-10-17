#include "bench/raw_dsp_addback.hpp"

#include "daisy_seed.h"
#include "memory_sections.h"
#include "spi_protocol/protocol.h"

#include "audio/cpu_load_stats.hpp"
#include "audio/snapshot_mailbox.hpp"
#include "bench/raw_dsp_config.hpp"
#include "bench/raw_dsp_control_clock.hpp"
#include <atomic>
#include <cmath>
#include <cstring>

#if WAVEX_RAW_DSP_ADDBACK & 3
#include "bss_static.hpp"
#include "sequencer/sequencer_transport.hpp"
#endif
#if WAVEX_RAW_DSP_ADDBACK & 2
#include "audio/mixer_control_handoff.hpp"
#include "sequencer/sequencer_command_queue.hpp"
#endif
#if WAVEX_RAW_DSP_ADDBACK & 12
#include "comm/daisy_uart_link.h"
#include "comm/uart4_dma_transport.h"
#endif
#if WAVEX_RAW_DSP_ADDBACK & 32
#include "diskio.h"
#include "storage/sd_sdio.h"
extern "C" SD_HandleTypeDef hsd1;
#endif

using namespace WaveX;
using namespace WaveX::RawDspBench::Addback;
extern "C" {
Report wavex_raw_addback_report WAVEX_DTCM_DATA;
}

namespace {
std::atomic<bool> frozen{false};
Report foreground;
uint32_t last_tx = 0, last_sd = 0;
#if WAVEX_RAW_DSP_ADDBACK & 3
// Same AXI storage class as the production transport. No audio allocation.
BssStatic<Sequencer::SequencerTransport> transport;
#if WAVEX_RAW_DSP_ADDBACK & 1
Sequencer::TriggerEvent events[Sequencer::kMaxEventsPerTick];
#endif
#endif
#if WAVEX_RAW_DSP_ADDBACK & 2
RawDspBench::ControlPublisherClock<WAVEX_RAW_DSP_CONTROL_HZ> control_clock;
Sequencer::SequencerCommandQueue<32> commands;
AudioEngine::MixerControlHandoff mixer_handoff;
Mix::TrackMixer control_mixer;
#endif
#if WAVEX_RAW_DSP_ADDBACK & 16
struct TelemetrySnapshot {
    Protocol::MeterPushMessage meters;
    float average = 0, minimum = 0, maximum = 0;
};
AudioEngine::SnapshotMailbox<TelemetrySnapshot> meters;
TelemetrySnapshot foreground_meters;
AudioEngine::CpuLoadStats cpu;
uint32_t telemetry_start = 0;
#endif
#if WAVEX_RAW_DSP_ADDBACK & 32
// Dedicated complete cache lines, DMA-accessible SDRAM, no sharing with PCM.
alignas(32) uint8_t sd_buffer[4096] DSY_SDRAM_BSS;
uint32_t sd_sector = 2048, sd_limit = 0;
#endif
}  // namespace

// No USB/logging transport is linked in this experiment. Storage's foreground
// notices are deliberately silent; errors are retained in the SWD report.
namespace WaveX::Log {
void PrintLine(const char*, ...) {}
}  // namespace WaveX::Log

#if WAVEX_RAW_DSP_ADDBACK & 12
namespace WaveX::Comm {
// The real frame scanner, CRC, sequence gate, DMA and queues run unchanged.
// Terminate dispatch at this bench boundary: no incoming message may alter
// the fixed voices or start a file job. This is NOT production handler coverage.
void ProcessInterMcuMessage(uint8_t, uint16_t, const uint8_t*, size_t) {
    ++foreground.received;
}
}  // namespace WaveX::Comm
#endif

namespace WaveX::RawDspBench::Addback {
bool Init(daisy::DaisySeed& hw) {
    auto& r = wavex_raw_addback_report;
    r = Report{};
    frozen.store(false, std::memory_order_relaxed);
#if WAVEX_RAW_DSP_ADDBACK & 3
    auto& seq = transport.Get();
    seq.Init(48000, WAVEX_RAW_DSP_BLOCK_SIZE);
    auto& pattern = seq.pattern();
    pattern.scale = Sequencer::StepScale::ThirtySecond;
    pattern.swing = 67;
    for (uint8_t t = 0; t < 16; ++t)
        for (uint8_t s = 0; s < 16; ++s) {
            auto& step = pattern.tracks[t].steps[s];
            step.on = true;
            step.notes[0] = {static_cast<uint8_t>(36 + t), 100, 12};
            step.retrig_count = 2;
            step.retrig_rate_ticks = 3;
        }
    seq.ApplyTransport(
        {Protocol::SEQ_TRANSPORT_PLAY, Protocol::SEQ_CLOCK_INTERNAL, 0, 1, 18000, 0});
#endif
#if WAVEX_RAW_DSP_ADDBACK & 2
    commands.Init();
    mixer_handoff.Init();
    control_mixer.Reset();
#endif
#if WAVEX_RAW_DSP_ADDBACK & 16
    meters.Init(TelemetrySnapshot{});
    cpu.Init(48000.f, WAVEX_RAW_DSP_BLOCK_SIZE, SystemCoreClock);
#endif
#if WAVEX_RAW_DSP_ADDBACK & 12
    Comm::UartLinkInit(&hw);
    if (!Comm::UartLinkTxIdle())
        return false;
#if WAVEX_RAW_DSP_ADDBACK & 4
    Comm::UartLinkStart();
    if (!Comm::Uart4Dma::IsReceiving())
        return false;
#endif
#endif
#if WAVEX_RAW_DSP_ADDBACK & 32
    if (!Storage::SdSdio::InitAndMount(hw))
        return false;
    HAL_SD_CardInfoTypeDef info{};
    if (HAL_SD_GetCardInfo(&hsd1, &info) != HAL_OK || info.LogBlockNbr < 4096)
        return false;
    sd_limit = std::min<uint32_t>(info.LogBlockNbr, 131072);
    foreground.sd_speed = static_cast<uint32_t>(Storage::SdSdio::CurrentSpeedIndex());
#endif
    (void)hw;
    last_tx = last_sd = daisy::System::GetNow();
#if WAVEX_RAW_DSP_ADDBACK & 2
    control_clock.Init(last_tx);
#endif
    r.ready = 1;
    return true;
}

void BeforeAudio() {
#if WAVEX_RAW_DSP_ADDBACK & 16
    telemetry_start = DWT->CYCCNT;
#endif
    const bool counting = !frozen.load(std::memory_order_relaxed);
    auto& r = wavex_raw_addback_report;
#if WAVEX_RAW_DSP_ADDBACK & 2
    Sequencer::SequencerCommand command;
    uint32_t consumed = 0;
    while (consumed < 32 && commands.Pop(command)) {
        transport.Get().ApplyTransport(command.transport);
        ++consumed;
    }
    mixer_handoff.ApplyTo(control_mixer);
    control_mixer.Tick(WAVEX_RAW_DSP_BLOCK_SIZE);
    if (counting)
        r.commands += consumed;
#endif
#if WAVEX_RAW_DSP_ADDBACK & 1
    const size_t count = transport.Get().Tick(events, Sequencer::kMaxEventsPerTick);
    if (counting) {
        ++r.ticks;
        r.events += static_cast<uint32_t>(count);
        for (size_t i = 0; i < count; ++i)
            r.checksum += events[i].note + static_cast<uint32_t>(events[i].frame);
    }
#endif
    (void)counting;
    (void)r;
}

void AfterAudio(const float* left, const float* right, size_t frames) {
#if WAVEX_RAW_DSP_ADDBACK & 16
    // Match the production stereo RMS/peak collection and mailbox handoff.
    float sl = 0, sr = 0, pl = 0, pr = 0;
    for (size_t i = 0; i < frames; ++i) {
        sl += left[i] * left[i];
        sr += right[i] * right[i];
        pl = std::max(pl, std::fabs(left[i]));
        pr = std::max(pr, std::fabs(right[i]));
    }
    const auto wire = [](float x) { return static_cast<uint16_t>(std::min(x, 1.f) * 32767.f); };
    cpu.RecordCycles(DWT->CYCCNT - telemetry_start);
    meters.Publish({{wire(std::sqrt(sl / static_cast<float>(frames))),
                     wire(std::sqrt(sr / static_cast<float>(frames))),
                     wire(pl),
                     wire(pr)},
                    cpu.GetAvgCpuLoad(),
                    cpu.GetMinCpuLoad(),
                    cpu.GetMaxCpuLoad()});
    if (!frozen.load(std::memory_order_relaxed))
        ++wavex_raw_addback_report.meter_blocks;
#else
    (void)left;
    (void)right;
    (void)frames;
#endif
}

void Freeze() {
    frozen.store(true, std::memory_order_release);
}

void Pump() {
    auto& r = foreground;
    if (frozen.load(std::memory_order_acquire) && !wavex_raw_addback_report.finished) {
#if WAVEX_RAW_DSP_ADDBACK & 12
        const auto rx = Comm::UartLinkRxStats();
        r.rx_bytes = rx.bytes;
        r.rx_frames = rx.frames;
        r.rx_overflows = rx.overflows;
        r.rx_crc = rx.crc_errors;
        r.rx_sync = rx.sync_errors;
        r.rx_seq_drops = rx.seq_drops;
        r.rx_errors = rx.rx_errors;
        r.rx_restarts = rx.rx_restarts;
        const auto tx = Comm::UartLinkBenchTxStats();
        r.tx_completed = tx.completed;
        r.tx_errors = tx.errors;
#endif
        // Different fields have different owners. Copy only the contiguous
        // foreground suffix after the callback release; audio fields are frozen.
        constexpr size_t offset = offsetof(Report, foreground_calls);
        std::memcpy(reinterpret_cast<uint8_t*>(&wavex_raw_addback_report) + offset,
                    reinterpret_cast<const uint8_t*>(&r) + offset,
                    sizeof(Report) - offset);
        wavex_raw_addback_report.finished = 1;
    }
    ++r.foreground_calls;
    const uint32_t now = daisy::System::GetNow();
#if WAVEX_RAW_DSP_ADDBACK & 2
    if (control_clock.Due(now)) {
        Sequencer::SequencerCommand c;
        c.transport = {
            Protocol::SEQ_TRANSPORT_CONFIGURE, Protocol::SEQ_CLOCK_INTERNAL, 0, 1, 18000, 0};
        if (commands.Push(c))
            ++r.control_published;
        else
            ++r.control_drops;
        // Re-publish identical values through the production mixer mailbox.
        // A separate control mixer keeps the audible fixture bit-identical.
        mixer_handoff.Update({Protocol::MIX_OP_SET_GAIN, 0, 6000});
    }
#endif
#if WAVEX_RAW_DSP_ADDBACK & 12
#if WAVEX_RAW_DSP_ADDBACK & 4
    Comm::UartLinkProcess();
#else
    // The full link pump also recovers/restarts RX. TX-only cases must use
    // the dedicated production pump so that receive DMA remains stopped.
    Comm::UartLinkPumpTx();
#endif
#if WAVEX_RAW_DSP_ADDBACK & 8
    if (now - last_tx >= 10 && Comm::UartLinkTxIdle()) {
        last_tx = now;
#if WAVEX_RAW_DSP_ADDBACK & 16
        meters.ConsumeLatest(foreground_meters);
        int sent;
        if (r.tx_queued % 10 == 9) {
            const Protocol::HeartbeatMessage heartbeat{
                now,
                r.received,
                r.foreground_calls,
                static_cast<uint16_t>(foreground_meters.average * 1000.f),
                static_cast<uint16_t>(foreground_meters.minimum * 1000.f),
                static_cast<uint16_t>(foreground_meters.maximum * 1000.f)};
            sent = Comm::UartLinkSend(Protocol::MSG_HEARTBEAT, &heartbeat, sizeof(heartbeat));
        } else {
            sent = Comm::UartLinkSend(Protocol::MSG_METER_PUSH,
                                      &foreground_meters.meters,
                                      sizeof(foreground_meters.meters));
        }
#else
        // Existing harmless status packet, 100 Hz; no notes or controls.
        const Protocol::HeartbeatMessage heartbeat{now, r.received, r.foreground_calls};
        const int sent = Comm::UartLinkSend(Protocol::MSG_HEARTBEAT, &heartbeat, sizeof(heartbeat));
#endif
        if (sent >= 0)
            ++r.tx_queued;
        else
            ++r.tx_rejected;
    }
#endif
#endif
#if WAVEX_RAW_DSP_ADDBACK & 32
    if (now - last_sd >= 2 && !r.sd_errors) {
        last_sd = now;
        const uint32_t start = DWT->CYCCNT;
        const auto result = disk_read(0, sd_buffer, sd_sector, sizeof(sd_buffer) / 512);
        r.sd_max_cycles = std::max(r.sd_max_cycles, DWT->CYCCNT - start);
        ++r.sd_reads;
        if (result == RES_OK) {
            r.sd_bytes += sizeof(sd_buffer);
            sd_sector += sizeof(sd_buffer) / 512;
            if (sd_sector + sizeof(sd_buffer) / 512 > sd_limit)
                sd_sector = 2048;
        } else {
            ++r.sd_errors;
            r.sd_first_error = static_cast<uint32_t>(result);
        }
    }
#endif
    (void)now;
}
}  // namespace WaveX::RawDspBench::Addback
