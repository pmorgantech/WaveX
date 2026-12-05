#include "daisy_uart_link.h"

#include "../../shared/config/link_config.h"
#include "../../shared/config/pin_config.h"
#include "../../shared/config/uart_debug_config.h"
#include "../../shared/spi_protocol/protocol.h"
#include "../../shared/uart_protocol/uart_protocol.h"
#include "comm/log_ring.h"
#include "daisy_inter_mcu_message_handlers.h"
#include "daisy_seed.h"
#include "memory_sections.h"
#include "sys/dma.h"
#include "uart4_dma_transport.h"
#include "util/scopedirqblocker.h"

#include "../../shared/spi_protocol/sequence_tracker.hpp"
#include "../../shared/uart_protocol/frame_scanner.hpp"
#include "comm/rx_pending.hpp"
#include <algorithm>
#include <cstring>

namespace WaveX {
namespace Comm {

using namespace WaveX::UartProtocol;

// Global hardware instance pointer (used by all comm handlers)
daisy::DaisySeed* s_hw = NULL;

#if !WAVEX_SPI_LINK_ENABLED

constexpr size_t RX_BUFFER_SIZE = WAVEX_DAISY_UART_INTER_BUF_SIZE;
constexpr size_t RX_PENDING_CAPACITY = RX_BUFFER_SIZE * 2;
constexpr size_t MSG_QUEUE_SIZE = 4;

struct uart_msg_entry_t {
    uint8_t frame[UART_MAX_PAYLOAD + UART_FRAME_OVERHEAD];
    size_t frame_len = 0;
    uint16_t seq = 0;
    bool pending = false;
    uint32_t queued_tick = 0;  // System::GetTick() at UartLinkSend
};

struct uart_stats_t {
    uint32_t packets_sent = 0;
    uint32_t packets_received = 0;
    uint32_t crc_errors = 0;
    uint32_t frame_sync_errors = 0;
    uint32_t queue_overflows = 0;
    uint32_t tx_queue_full = 0;
    uint32_t rx_overflows = 0;
    uint32_t tx_errors = 0;
    uint32_t seq_drops = 0;    // duplicate/out-of-order frames dropped by SequenceTracker
    uint32_t seq_resyncs = 0;  // peer-reboot resyncs accepted by SequenceTracker
    uint32_t rx_bytes = 0;     // payload bytes accepted from the DMA buffer
    uint32_t tx_bytes = 0;     // frame bytes handed to TX DMA
};

#if WAVEX_DAISY_UART_PERF_DEBUG
// Per-interval link cost. Ticks rather than microseconds: GetTick() is the raw
// counter, so a delta stays exact across its wrap, and one conversion happens
// at report time instead of on every pass.
struct uart_perf_t {
    uint32_t calls = 0;
    uint32_t ticks_total = 0;
    uint32_t ticks_max = 0;
    uint32_t rx_bytes_at_mark = 0;
    uint32_t tx_bytes_at_mark = 0;
    uint32_t rx_frames_at_mark = 0;
    uint32_t tx_frames_at_mark = 0;
    uint32_t errors_at_mark = 0;
};
static uart_perf_t s_perf;
#endif

alignas(32) static DMA_BUFFER_MEM_SECTION uint8_t s_uart_rx_dma[RX_BUFFER_SIZE];
alignas(32) static DMA_BUFFER_MEM_SECTION uint8_t
    s_uart_tx_dma[UART_MAX_PAYLOAD + UART_FRAME_OVERHEAD];
WAVEX_BACKGROUND_DATA static RxPending<RX_PENDING_CAPACITY> s_rx_pending;

// RX frame extraction: shared scan/consume policy (frame_scanner.hpp,
// review P3.14) over caller-provided storage. Single-context: only the
// main loop touches it.
static uint8_t s_frame_storage[RX_PENDING_CAPACITY];
static WaveX::UartProtocol::FrameScanner s_scanner(s_frame_storage, sizeof(s_frame_storage));

// The four-deep software queue stays in ordinary AXI SRAM. Only the current
// frame is copied to s_uart_tx_dma, keeping async TX DMA cache-safe without
// spending ~8.3 KiB of the fixed 32 KiB D2 DMA pool on queued frames.
static uart_msg_entry_t s_tx_queue[MSG_QUEUE_SIZE];
static int s_tx_head = 0;
static int s_tx_tail = 0;
static int s_tx_count = 0;

static uint16_t s_next_sequence = 1;
static uart_stats_t s_stats;
static bool s_initialized = false;
static bool s_dma_listening = false;
static uint32_t s_rx_restarts = 0;  // receiver restarts after an error (UARTSTATS)
static bool s_rx_wanted = false;    // UartLinkStart() ran: keep the receiver running
#if WAVEX_PROFILING_ENABLED
static uint32_t s_rx_mask_max_cycles = 0, s_rx_mask_max_bytes = 0;
#endif

// Reboot-aware duplicate/out-of-order gate for the peer's RX sequence
// stream (shared with the SPI path's implementation - see
// sequence_tracker.hpp). Until 2026-07-05 only the compiled-out SPI path
// had this protection; the live UART transport dispatched every CRC-valid
// frame regardless of sequence number (code review C4/M4).
static WaveX::Protocol::SequenceTracker s_rx_seq;
static uint16_t s_last_rx_seq = 0;  // last frame seen, for UARTSTATS

// Link pacing (LINKWAIT console verb): how long received bytes wait for
// the main loop to pick them up, and how long a queued frame waits before
// its DMA starts. TIM2 ticks, converted to microseconds per sample.
struct LinkWait {
    uint32_t count = 0, sum_us = 0, max_us = 0;
    void Add(uint32_t us) {
        ++count;
        sum_us += us;
        max_us = us > max_us ? us : max_us;
    }
};
static uint32_t s_ticks_per_us = 1;
static volatile uint32_t s_rx_first_tick = 0;  // oldest byte not yet detached
static LinkWait s_rx_wait, s_tx_wait;
// Quiet time after which a buffered partial frame cannot complete: a max
// frame's wire time plus margin (the transmit-timeout bound).
static constexpr uint32_t kRxStallMs =
    UartTxTimeoutMs(UART_MAX_PAYLOAD + UART_FRAME_OVERHEAD, WAVEX_DAISY_UART_INTER_BAUD);

void append_rx_data_isr(const uint8_t* data, size_t len) {
    if (!data || len == 0) {
        return;
    }

    // **CRITICAL**: The data pointer points into the UART DMA circular buffer.
    // We must copy it immediately to avoid reading recycled data on the next wraparound.
    // The transport already invalidated these cache lines, so the data is valid.

    if (!s_rx_pending.HasPending()) {
        s_rx_first_tick = daisy::System::GetTick();
    }
    const auto result = s_rx_pending.Append(data, len);
    if (result.truncated) {
        s_stats.queue_overflows++;
        s_stats.rx_overflows++;
    }

    if (result.discarded_pending) {
        // Overflow already means at least one frame is lost. Drop the stale
        // pending span and let the scanner resynchronize instead of doing a
        // multi-kilobyte memmove inside the UART DMA interrupt.
        s_stats.frame_sync_errors++;
        s_stats.rx_overflows++;
    }

    s_stats.rx_bytes += static_cast<uint32_t>(result.accepted);
}

void pull_pending_into_frame_buffer() {
    RxPending<RX_PENDING_CAPACITY>::Span span;
    uint32_t arrived_tick;
#if WAVEX_PROFILING_ENABLED
    uint32_t cycles;
#endif
    {
        daisy::ScopedIrqBlocker lock;
        arrived_tick = s_rx_first_tick;
#if WAVEX_PROFILING_ENABLED
        const uint32_t start = DWT->CYCCNT;
#endif
        span = s_rx_pending.Detach();
#if WAVEX_PROFILING_ENABLED
        cycles = DWT->CYCCNT - start;
#endif
    }
#if WAVEX_PROFILING_ENABLED
    if (cycles > s_rx_mask_max_cycles) {
        s_rx_mask_max_cycles = cycles;
        s_rx_mask_max_bytes = static_cast<uint32_t>(span.size);
    }
#endif
    if (!span.size)
        return;
    s_rx_wait.Add((daisy::System::GetTick() - arrived_tick) / s_ticks_per_us);
    WaveX::UartProtocol::ScanStats append_stats{};
    const bool overflow = s_scanner.Append(span.data, span.size, append_stats) > 0;
    s_rx_pending.Release();
    if (overflow) {
        daisy::ScopedIrqBlocker lock;
        s_stats.queue_overflows++;
        s_stats.rx_overflows++;
    }
}

// flush_stalled: the line has been idle past a max frame's wire time, so a
// buffered partial frame can never complete (see FrameScanner::FlushStalled).
void process_rx_frames(bool flush_stalled = false) {
    pull_pending_into_frame_buffer();

    WaveX::UartProtocol::ScanStats scan{};
    const auto on_frame = [&](const uint8_t* frame, size_t frame_len) {
        uint8_t msg_type;
        uint8_t flags;
        uint16_t seq;
        uint8_t payload[UART_MAX_PAYLOAD];
        size_t payload_len = sizeof(payload);  // in: capacity, out: bytes copied

        // FrameScanner::Scan already validated the CRC; do not repeat it.
        if (!ParseValidatedUartPacket(
                frame, frame_len, msg_type, payload, payload_len, seq, flags)) {
            s_stats.crc_errors++;
            UART_LOGE(
                "daisy_uart", "Failed to parse UART packet len=%d", static_cast<int>(frame_len));
            return;
        }
        s_stats.packets_received++;
        UART_LOGI("daisy_uart",
                  "RX msg=0x%02X len=%d seq=%u flags=0x%02X",
                  msg_type,
                  static_cast<int>(payload_len),
                  seq,
                  flags);
        UART_LOG_DUMP_PACKET("daisy_uart", frame, frame_len);

        // Sequence gate: every frame from the peer shares one sequence
        // counter, so evaluate all of them (ACK/NACK included) to keep
        // the tracker in step; only Accept/ResyncAccept dispatch.
        // Duplicates and severe out-of-order are dropped; a peer reboot
        // (low, fresh-looking seq after real progress) resyncs and
        // continues instead of wedging.
        s_last_rx_seq = seq;
        const auto seq_result = s_rx_seq.Evaluate(seq);
        if (seq_result == WaveX::Protocol::SequenceTracker::Result::Duplicate ||
            seq_result == WaveX::Protocol::SequenceTracker::Result::OutOfOrder) {
            s_stats.seq_drops++;
            UART_LOGW("daisy_uart",
                      "RX seq=%u dropped (%s), expected=%u",
                      seq,
                      seq_result == WaveX::Protocol::SequenceTracker::Result::Duplicate
                          ? "duplicate"
                          : "out-of-order",
                      s_rx_seq.ExpectedSeq());
            return;
        }
        if (seq_result == WaveX::Protocol::SequenceTracker::Result::ResyncAccept) {
            s_stats.seq_resyncs++;
            UART_LOGW("daisy_uart", "peer reboot detected - seq resynced to %u", seq);
            if (s_hw)
                WAVEX_HOT_PATH_LOG("DAISY: peer reboot detected - seq resynced to %u", seq);
        }

        if (flags & UART_FLAG_ACK) {
            UART_LOGI("daisy_uart", "ACK received for msg=0x%02X seq=%u", msg_type, seq);
        } else if (flags & UART_FLAG_NACK) {
            UART_LOGE("daisy_uart", "NACK received for msg=0x%02X seq=%u", msg_type, seq);
        } else {
            ProcessInterMcuMessage(msg_type, seq, payload, payload_len);
        }
    };
    if (flush_stalled)
        s_scanner.FlushStalled(on_frame, scan);
    else
        s_scanner.Scan(on_frame, scan);

    // append_rx_data_isr() (UART DMA ISR context) increments
    // frame_sync_errors directly; a non-atomic += here racing that ISR can
    // lose its increment (load-modify-store, ISR fires between the load and
    // the store). Same protection pull_pending_into_frame_buffer() already
    // uses for the analogous queue_overflows update above.
    daisy::ScopedIrqBlocker lock;
    s_stats.crc_errors += scan.crc_errors;
    s_stats.frame_sync_errors += scan.sync_errors;
}

void process_tx_queue() {
    // Producer and queue consumer remain main-loop-only. The DMA ISR touches
    // only the transport's completion flag, so it never logs, allocates, or
    // mutates queue ownership.
    static uint32_t first_fail_ms = 0;

    // In-flight gate FIRST. The old order polled TakeTransmitResult() and
    // then checked IsTransmitting(); a TX completing between those two calls
    // left its success result pending and the head entry un-retired, and the
    // send below then put an EXACT duplicate of the frame on the wire (the
    // ESP32's steady "RX seq=N dropped (duplicate), expected=N+1" warnings)
    // while StartTransmit() zeroed the un-taken result. No error fires
    // anywhere, so this was invisible on the Daisy side. Checked in this
    // order, "not transmitting" guarantees any pending result is final
    // before we decide what to send.
    if (Uart4Dma::IsTransmitting()) {
        return;
    }

    bool tx_success = false;
    if (Uart4Dma::TakeTransmitResult(tx_success)) {
        if (s_tx_count > 0) {
            uart_msg_entry_t& completed = s_tx_queue[s_tx_head];
            if (tx_success) {
                s_stats.packets_sent++;
                s_stats.tx_bytes += completed.frame_len;
                UART_LOGI("daisy_uart",
                          "TX DMA complete OK (seq=%u len=%u)",
                          completed.seq,
                          completed.frame_len);
                completed.pending = false;
                s_tx_head = (s_tx_head + 1) % MSG_QUEUE_SIZE;
                --s_tx_count;
                first_fail_ms = 0;
            } else {
                s_stats.tx_errors++;
                const uint32_t now = daisy::System::GetNow();
                if (first_fail_ms == 0) {
                    first_fail_ms = now;
                } else if (now - first_fail_ms > 1000) {
                    UART_LOGE(
                        "daisy_uart", "TX DMA gave up after 1s - dropping seq=%u", completed.seq);
                    completed.pending = false;
                    s_tx_head = (s_tx_head + 1) % MSG_QUEUE_SIZE;
                    --s_tx_count;
                    first_fail_ms = 0;
                }
            }
        }
    }

    while (s_tx_count > 0 && !s_tx_queue[s_tx_head].pending) {
        s_tx_head = (s_tx_head + 1) % MSG_QUEUE_SIZE;
        --s_tx_count;
    }
    if (s_tx_count == 0) {
        return;
    }

    uart_msg_entry_t& entry = s_tx_queue[s_tx_head];

    // Any second start of the same seq is a retransmit. After the reorder
    // above the only legitimate source is the explicit retry-after-failure
    // policy, so this should stay rare and is worth a log line; if the
    // ESP32 still reports duplicate drops while this stays silent, the
    // cause is on its receive side, not here.
    static uint16_t s_last_started_seq = 0;
    if (entry.seq == s_last_started_seq && s_hw) {
        WAVEX_HOT_PATH_LOG("DAISY: UART TX resend seq=%u", entry.seq);
    }
    if (entry.seq != s_last_started_seq) {
        s_tx_wait.Add((daisy::System::GetTick() - entry.queued_tick) / s_ticks_per_us);
    }
    s_last_started_seq = entry.seq;

    std::memcpy(s_uart_tx_dma, entry.frame, entry.frame_len);
    if (!Uart4Dma::StartTransmit(s_uart_tx_dma, entry.frame_len)) {
        // StartTransmit records an asynchronous-style failure result so the
        // same retry/drop policy runs on the next pump.
        if (!Uart4Dma::IsTransmitting()) {
            UART_LOGE("daisy_uart", "TX DMA start failed for seq=%u", entry.seq);
        }
    }
}

void uart_rx_listener(const uint8_t* buffer, size_t size) {
    if (size == 0) {
        return;
    }

    append_rx_data_isr(buffer, size);
}

bool configure_uart() {
    UART_LOGI("daisy_uart", "configure_uart: START");
    const daisy::Pin tx_pin = daisy::DaisySeed::GetPin(WAVEX_DAISY_UART_INTER_TX);
    const daisy::Pin rx_pin = daisy::DaisySeed::GetPin(WAVEX_DAISY_UART_INTER_RX);
    UART_LOGI("daisy_uart",
              "configure_uart: Pins configured TX=D%d RX=D%d, calling Init",
              WAVEX_DAISY_UART_INTER_TX,
              WAVEX_DAISY_UART_INTER_RX);

    const bool ok = Uart4Dma::Init(WAVEX_DAISY_UART_INTER_BAUD, tx_pin, rx_pin);
    if (!ok) {
        UART_LOGE("daisy_uart", "Uart init failed");
    }
    UART_LOGI("daisy_uart", "configure_uart: COMPLETE");
    return ok;
}

void start_dma_listener() {
    if (s_dma_listening) {
        if (s_hw)
            WAVEX_HOT_PATH_LOG("DAISY: DMA listener already started");
        return;
    }

    if (s_hw)
        WAVEX_HOT_PATH_LOG("DAISY: Attempting to start DMA listener on UART4...");
    if (s_hw)
        WAVEX_HOT_PATH_LOG(
            "DAISY: DMA RX buffer at %p, size=%u", s_uart_rx_dma, (unsigned)RX_BUFFER_SIZE);

    // Clear the DMA buffer to remove any stale data
    std::memset(s_uart_rx_dma, 0, RX_BUFFER_SIZE);

    if (!Uart4Dma::StartReceive(s_uart_rx_dma, RX_BUFFER_SIZE, uart_rx_listener)) {
        if (s_hw)
            WAVEX_HOT_PATH_LOG("DAISY: ERROR - Failed to start DMA listener");
        UART_LOGE("daisy_uart", "Failed to start DMA listener");
    } else {
        if (s_hw)
            WAVEX_HOT_PATH_LOG("DAISY: SUCCESS - DMA listener started");
        s_dma_listening = true;
        UART_LOGI("daisy_uart", "DMA listener started successfully");
    }
}

void stop_dma_listener() {
    // Always run the transport teardown, even when s_dma_listening is already
    // false (a failed start) or the error path cleared the receiver behind our
    // back, and always clear s_dma_listening: leaving it set after a failed
    // stop made start_dma_listener() return "already started" forever.
    if (s_hw)
        WAVEX_HOT_PATH_LOG("DAISY: Stopping DMA listener on UART4...");

    if (!Uart4Dma::StopReceive()) {
        if (s_hw)
            WAVEX_HOT_PATH_LOG("DAISY: ERROR - Failed to stop DMA listener");
        UART_LOGE("daisy_uart", "Failed to stop DMA listener");
    } else {
        UART_LOGI("daisy_uart", "DMA listener stopped successfully");
    }
    s_dma_listening = false;

    // Clear buffers after stopping
    std::memset(s_uart_rx_dma, 0, RX_BUFFER_SIZE);
    {
        daisy::ScopedIrqBlocker lock;
        s_rx_pending.Init();
    }
    s_scanner.Clear();
}

void reset_uart_dma_listener() {
    ++s_rx_restarts;
    if (s_hw)
        WAVEX_HOT_PATH_LOG("DAISY: UART recovery - resetting DMA listener");
    UART_LOGI("daisy_uart", "Resetting UART DMA listener");

    // No settle delay: StopReceive() is a register-level teardown that leaves
    // the stream startable at once (the immediate RX restart in
    // UartLinkProcess has always restarted this way). The old Delay(10)
    // blocked the main loop - audio-ring refill and SD streaming - per reset.
    stop_dma_listener();
    start_dma_listener();
}

}  // namespace Comm
}  // namespace WaveX

namespace WaveX {
namespace Comm {

void UartLinkInit(daisy::DaisySeed* hw) {
    if (s_initialized) {
        UART_LOGI("daisy_uart", "UART link already initialized");
        if (hw) {
            WAVEX_HOT_PATH_LOG("DAISY: UART link already initialized");
        }
        return;
    }

    if (hw) {
        WAVEX_HOT_PATH_LOG("DAISY: UART link init starting (UART4)");
    }
    if (!configure_uart()) {
        if (hw)
            WAVEX_HOT_PATH_LOG("DAISY: UART4 DMA initialization failed");
        return;
    }
    s_stats = {};
    s_next_sequence = 1;
    s_rx_pending.Init();
    s_scanner.Clear();
    s_tx_head = 0;
    s_tx_tail = 0;
    s_tx_count = 0;
    s_hw = hw;  // Store the hw pointer
    const uint32_t ticks_per_us = daisy::System::GetTickFreq() / 1000000u;
    s_ticks_per_us = ticks_per_us ? ticks_per_us : 1u;

    s_initialized = true;
    UART_LOGI("daisy_uart", "UART link initialized: UART4 @ %d baud", WAVEX_DAISY_UART_INTER_BAUD);
    if (hw) {
        WAVEX_HOT_PATH_LOG("DAISY: UART link initialized: UART4 @ %d baud",
                           WAVEX_DAISY_UART_INTER_BAUD);
    }
}

void UartLinkStart() {
    if (!s_initialized) {
        UART_LOGE("daisy_uart", "UartLinkStart before init");
        if (s_hw)
            WAVEX_HOT_PATH_LOG("DAISY: ERROR - UartLinkStart called before init");
        return;
    }
    if (s_hw)
        WAVEX_HOT_PATH_LOG("DAISY: UartLinkStart() called - starting DMA listener");
    s_rx_wanted = true;
    start_dma_listener();
    if (s_hw)
        WAVEX_HOT_PATH_LOG("DAISY: UartLinkStart() complete - s_dma_listening=%d", s_dma_listening);
    UART_LOGI("daisy_uart", "UART link started - DMA listener active");
}

int UartLinkSend(uint16_t msg_type, const void* payload, uint16_t len) {
    if (len > UART_MAX_PAYLOAD) {
        UART_LOGE("daisy_uart", "Payload too large (%u)", len);
        return -1;
    }

    if (!payload && len > 0) {
        UART_LOGE("daisy_uart", "Null payload");
        return -1;
    }

    // Single-context invariant: UartLinkSend (producer) and process_tx_queue
    // (consumer) both run exclusively on the main loop - every call site is
    // reachable only from main()'s loop or from message handlers dispatched
    // by UartLinkProcess(), and the UART RX ISR never touches TX state. No
    // lock is needed. This used to hold a ScopedIrqBlocker (global IRQ-off,
    // audio included) across CreateUartPacket - a memcpy plus a bitwise
    // software CRC16 over up to 2058 bytes, ~60-130us of masked interrupts
    // per large send, guarding no actual concurrency (review Finding 4).
    // If a future caller sends from ISR context, synchronization must be
    // reintroduced here AND in process_tx_queue.

    if (s_tx_count >= static_cast<int>(MSG_QUEUE_SIZE)) {
        uint32_t overflows;
        {
            daisy::ScopedIrqBlocker lock;
            overflows = ++s_stats.queue_overflows;
            ++s_stats.tx_queue_full;
        }
        // Once per burst, not once per attempt: callers retry every
        // main-loop pass (a directory listing, a binding refresh), and a
        // line per attempt flooded the log ring badly enough to drop the
        // console's own replies (the HIL suite lost acks to it, 2026-09-05).
        // The overflow count is in the stats line either way.
        static uint32_t s_last_full_ms = 0;
        const uint32_t now = daisy::System::GetNow();
        if (s_last_full_ms == 0 || (now - s_last_full_ms) >= 1000u) {
            UART_LOGE("daisy_uart",
                      "TX queue full (%lu overflows so far)",
                      static_cast<unsigned long>(overflows));
        }
        (void)overflows;  // read only by UART_LOGE, which may compile out
        s_last_full_ms = now ? now : 1u;
        return -1;
    }

    uart_msg_entry_t& entry = s_tx_queue[s_tx_tail];
    uint16_t seq = s_next_sequence++;
    if (seq == 0) {  // 0 is reserved (receivers reject it); skip it on uint16 wrap
        seq = s_next_sequence++;
    }
    size_t frame_len = CreateUartPacket(
        entry.frame, sizeof(entry.frame), static_cast<uint8_t>(msg_type), payload, len, seq, 0);

    if (frame_len == 0) {
        UART_LOGE("daisy_uart", "Failed to create packet");
        return -1;
    }

    entry.frame_len = frame_len;
    entry.seq = seq;
    entry.pending = true;
    entry.queued_tick = daisy::System::GetTick();

    s_tx_tail = (s_tx_tail + 1) % MSG_QUEUE_SIZE;
    ++s_tx_count;

    UART_LOGI("daisy_uart", "TX queued msg=0x%02X len=%u seq=%u", msg_type, len, seq);
    UART_LOG_DUMP_PACKET("daisy_uart", entry.frame, frame_len);

    return len;
}

#if defined(WAVEX_RAW_DSP_BENCH) && WAVEX_RAW_DSP_BENCH
UartBenchTxStats UartLinkBenchTxStats() {
    return {s_stats.packets_sent, s_stats.tx_errors};
}
#endif

bool UartLinkTxIdle() {
    return s_initialized && s_tx_count == 0;
}

void UartLinkPumpTx() {
    process_tx_queue();
}

void UartLinkProcess() {
    static uint32_t last_log = 0;
    static uint32_t last_error_recovery = 0;
    uint32_t now = daisy::System::GetNow();

#if WAVEX_DAISY_UART_PERF_DEBUG
    const uint32_t perf_start = daisy::System::GetTick();
#endif

    process_rx_frames();
    process_tx_queue();

#if WAVEX_DAISY_UART_PERF_DEBUG
    {
        const uint32_t elapsed = daisy::System::GetTick() - perf_start;
        s_perf.calls++;
        s_perf.ticks_total += elapsed;
        if (elapsed > s_perf.ticks_max) {
            s_perf.ticks_max = elapsed;
        }
    }
#endif

    // ========== UART ERROR DETECTION AND RECOVERY ==========
    // Detect when UART is in a broken state (e.g., after ESP32 reset with garbage data)

    // A receive error (ORE/DMA) aborts the RX DMA and the HAL error callback
    // leaves the receiver stopped. Restart it at once instead of waiting for
    // the 1 s check below: every frame the peer sends in between is lost, and
    // a peer that just rebooted sends its first requests immediately.
    // The restart is a register-level teardown with no settle delay, and is capped per
    // second so a floating or shorted RX line (no peer fitted) cannot spin the loop.
    static uint32_t rx_window_start = 0, rx_window_count = 0;
    if (s_rx_wanted && !Uart4Dma::IsReceiving()) {
        if (now - rx_window_start >= 1000) {
            rx_window_start = now;
            rx_window_count = 0;
        }
        if (rx_window_count < 50) {
            ++rx_window_count;
            if (s_hw && rx_window_count == 1)
                WAVEX_HOT_PATH_LOG("DAISY: UART RX stopped - restarting");
            stop_dma_listener();
            start_dma_listener();
            ++s_rx_restarts;
            last_error_recovery = now;
        }
    }

    // Check for UART hardware errors
    static uint32_t last_error_check = 0;
    if (now - last_error_check > 1000) {  // Check every 1 second
        uint32_t uart_error = Uart4Dma::TakeError();
        if (uart_error != 0) {
#if WAVEX_DAISY_HOT_PATH_LOGGING
            // Name the bits. A bare code sends the reader to the reference
            // manual for something that is usually self-explanatory, and one
            // case in particular is not a fault at all: until the ESP32 has
            // booted and configured its UART pin, our RX line is undriven, so
            // the receiver sees a start bit with no valid stop bit and reports
            // a framing error. The Daisy is up long before the ESP32 finishes
            // ESP-IDF, LVGL and display init, so exactly one FE at boot is
            // expected rather than alarming. The DMA reset below is still the
            // right response - it just is not an incident.
            char bits[48];
            bits[0] = '\0';
            const struct {
                uint32_t mask;
                const char* name;
            } kUartErrorBits[] = {
                {HAL_UART_ERROR_PE, "PE "},
                {HAL_UART_ERROR_NE, "NE "},
                {HAL_UART_ERROR_FE, "FE "},
                {HAL_UART_ERROR_ORE, "ORE "},
                {HAL_UART_ERROR_DMA, "DMA "},
            };
            for (const auto& bit: kUartErrorBits) {
                if (uart_error & bit.mask) {
                    strncat(bits, bit.name, sizeof(bits) - strlen(bits) - 1);
                }
            }

            // Only the first error, before any frame has ever arrived, gets
            // the benign reading; after that the peer is up and errors mean
            // something.
            const bool peer_never_seen = (s_stats.packets_received == 0);
            if (peer_never_seen && uart_error == HAL_UART_ERROR_FE) {
                if (s_hw)
                    WAVEX_HOT_PATH_LOG(
                        "DAISY: UART framing error before first frame (peer still booting) "
                        "- resetting DMA");
            } else if (s_hw) {
                WAVEX_HOT_PATH_LOG("DAISY: UART hardware error: 0x%04X [%s]- resetting DMA",
                                   (unsigned)uart_error,
                                   bits);
            }
            UART_LOGE("daisy_uart", "UART hardware error: 0x%04X", uart_error);

#endif
            // The error usually stopped RX, and the immediate restart above
            // has already recovered it; its stale bits must not trigger a
            // second reset (and drop the frames received since). Reset only
            // when nothing has recovered the link within this check window.
            if (now - last_error_recovery >= 1000) {
                reset_uart_dma_listener();
                last_error_recovery = now;
            }
        } else if (!Uart4Dma::IsReceiving()) {
            if (s_hw)
                WAVEX_HOT_PATH_LOG("DAISY: UART RX DMA stopped unexpectedly - restarting");
            reset_uart_dma_listener();
            last_error_recovery = now;
        }
        last_error_check = now;
    }

    // Detect excessive CRC errors (indicates a corrupted data stream, e.g.
    // after the ESP32 resets and sprays garbage). Counted over a real
    // 1-second window: the old code compared against the count from the
    // PREVIOUS UartLinkProcess() call - sub-millisecond apart - so the
    // ">10 errors" threshold was effectively per-main-loop-iteration, far
    // stricter than the "in 1 sec" its log claimed, and slow-drip
    // corruption could never trigger recovery (review Finding 7).
    static uint32_t crc_window_start_ms = 0;
    static uint32_t crc_count_at_window_start = 0;
    if (now - crc_window_start_ms >= 1000) {
        uint32_t errors_this_window = s_stats.crc_errors - crc_count_at_window_start;
        if (errors_this_window > 10 && (now - last_error_recovery > 2000)) {
            if (s_hw)
                WAVEX_HOT_PATH_LOG(
                    "DAISY: Excessive CRC errors detected (%lu in 1 sec) - resetting DMA",
                    (unsigned long)errors_this_window);
            UART_LOGE("daisy_uart",
                      "Excessive CRC errors: %u/sec - resetting DMA listener",
                      errors_this_window);

            reset_uart_dma_listener();
            last_error_recovery = now;
        }
        crc_window_start_ms = now;
        crc_count_at_window_start = s_stats.crc_errors;
    }

    // A start byte with a plausible length field holds every frame behind it
    // until that many bytes arrive (garbage after a peer reset can look like
    // a 2 KB header). Once the line has been quiet for longer than a max
    // frame takes on the wire, nothing buffered can still complete: retire
    // it and dispatch any real frames hidden behind it, as the ESP32 does.
    static size_t stall_len = 0;
    static uint32_t stall_since_ms = 0;
    const size_t buffered = s_scanner.Buffered();
    if (buffered != stall_len) {
        stall_len = buffered;
        stall_since_ms = now;
    } else if (buffered && now - stall_since_ms > kRxStallMs) {
        UART_LOGW(
            "daisy_uart", "RX partial frame stalled (%u bytes) - resyncing", (unsigned)buffered);
        process_rx_frames(true);
        stall_len = s_scanner.Buffered();
        stall_since_ms = now;
    }

#if WAVEX_MCU_LINK_DEBUG && WAVEX_DAISY_HOT_PATH_LOGGING
    if (now - last_log > 1000) {  // Log every 1 second
        if (s_hw)
            WAVEX_HOT_PATH_LOG(
                "DAISY: UartLinkProcess() executed (buffered=%u s_tx_count=%d "
                "dma_listening=%d)",
                (unsigned)s_scanner.Buffered(),
                s_tx_count,
                s_dma_listening);
        last_log = now;
    }
#else
    (void)last_log;
#endif
}

#if WAVEX_DAISY_UART_PERF_DEBUG
void TakeUartPerf(UartPerfSample& out) {
    const uint32_t per_us = daisy::System::GetTickFreq() / 1000000u;
    const uint32_t ticks_per_us = per_us ? per_us : 1u;

    out.calls = s_perf.calls;
    out.avg_us = s_perf.calls ? (s_perf.ticks_total / s_perf.calls / ticks_per_us) : 0u;
    out.max_us = s_perf.ticks_max / ticks_per_us;
    // Total time the loop spent in the link this interval - the figure that
    // says whether it competes with the audio ring refill.
    out.total_us = s_perf.ticks_total / ticks_per_us;

    // Deltas, so a report describes its own interval rather than all of boot.
    const uint32_t errors_now = s_stats.crc_errors + s_stats.frame_sync_errors +
                                s_stats.queue_overflows + s_stats.tx_errors;
    out.rx_bytes = s_stats.rx_bytes - s_perf.rx_bytes_at_mark;
    out.tx_bytes = s_stats.tx_bytes - s_perf.tx_bytes_at_mark;
    out.rx_frames = s_stats.packets_received - s_perf.rx_frames_at_mark;
    out.tx_frames = s_stats.packets_sent - s_perf.tx_frames_at_mark;
    out.errors = errors_now - s_perf.errors_at_mark;
    out.seq_drops = s_stats.seq_drops;
    out.queue_overflows = s_stats.queue_overflows;

    s_perf.rx_bytes_at_mark = s_stats.rx_bytes;
    s_perf.tx_bytes_at_mark = s_stats.tx_bytes;
    s_perf.rx_frames_at_mark = s_stats.packets_received;
    s_perf.tx_frames_at_mark = s_stats.packets_sent;
    s_perf.errors_at_mark = errors_now;
    s_perf.calls = 0;
    s_perf.ticks_total = 0;
    s_perf.ticks_max = 0;
}
#endif

void UartLinkLogStats() {
#if WAVEX_PROFILING_ENABLED
    decltype(s_stats) health;
    {
        daisy::ScopedIrqBlocker lock;
        health = s_stats;
    }
    WAVEX_HOT_PATH_LOG(
        "DAISY: UART HEALTH sent=%lu received=%lu crc=%lu sync=%lu overflow=%lu "
        "txerr=%lu seqdrop=%lu resync=%lu txfull=%lu rxoverflow=%lu",
        static_cast<unsigned long>(health.packets_sent),
        static_cast<unsigned long>(health.packets_received),
        static_cast<unsigned long>(health.crc_errors),
        static_cast<unsigned long>(health.frame_sync_errors),
        static_cast<unsigned long>(health.queue_overflows),
        static_cast<unsigned long>(health.tx_errors),
        static_cast<unsigned long>(health.seq_drops),
        static_cast<unsigned long>(health.seq_resyncs),
        static_cast<unsigned long>(health.tx_queue_full),
        static_cast<unsigned long>(health.rx_overflows));
#endif
    UART_LOGI("daisy_uart",
              "UART stats: sent=%u received=%u crc=%u sync=%u overflow=%u txerr=%u seqdrop=%u "
              "resync=%u",
              s_stats.packets_sent,
              s_stats.packets_received,
              s_stats.crc_errors,
              s_stats.frame_sync_errors,
              s_stats.queue_overflows,
              s_stats.tx_errors,
              s_stats.seq_drops,
              s_stats.seq_resyncs);
}

UartRxStats UartLinkRxStats() {
    UartRxStats stats{};
    {
        daisy::ScopedIrqBlocker lock;
        stats.bytes = s_stats.rx_bytes;
        stats.overflows = s_stats.rx_overflows;
        stats.frames = s_stats.packets_received;
        stats.seq_drops = s_stats.seq_drops;
        stats.seq_resyncs = s_stats.seq_resyncs;
        stats.crc_errors = s_stats.crc_errors;
        stats.sync_errors = s_stats.frame_sync_errors;
        stats.rx_restarts = s_rx_restarts;
    }
    stats.rx_errors = Uart4Dma::ErrorCount();
    stats.last_seq = s_last_rx_seq;
    stats.expected_seq = s_rx_seq.ExpectedSeq();
#if WAVEX_PROFILING_ENABLED
    stats.mask_max_cycles = s_rx_mask_max_cycles;
    stats.mask_max_bytes = s_rx_mask_max_bytes;
#endif
    stats.rx_wait_count = s_rx_wait.count;
    stats.rx_wait_avg_us = s_rx_wait.count ? s_rx_wait.sum_us / s_rx_wait.count : 0;
    stats.rx_wait_max_us = s_rx_wait.max_us;
    stats.tx_wait_count = s_tx_wait.count;
    stats.tx_wait_avg_us = s_tx_wait.count ? s_tx_wait.sum_us / s_tx_wait.count : 0;
    stats.tx_wait_max_us = s_tx_wait.max_us;
    return stats;
}

void UartLinkResetWaitStats() {
    s_rx_wait = {};
    s_tx_wait = {};
}

#endif  // !WAVEX_SPI_LINK_ENABLED

}  // namespace Comm
}  // namespace WaveX
