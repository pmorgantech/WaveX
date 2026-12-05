#include "config/link_config.h"
#if !WAVEX_SPI_LINK_ENABLED
#include "../../shared/config/logging_config.h"
#include "../../shared/config/uart_debug_config.h"
#include "../../shared/spi_protocol/protocol.h"
#include "../../shared/uart_protocol/uart_protocol.h"
#include "../comm/packet_router.h"
#include "driver/uart.h"
#include "esp_cpu.h"
#include "esp_log.h"
#include "esp_uart_link.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "inter_mcu.h"

#include "../../shared/spi_protocol/sequence_tracker.hpp"
#include "../../shared/uart_protocol/frame_scanner.hpp"
#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>

namespace {

using namespace WaveX::UartProtocol;
using WaveX::Comm::PacketRouter;

constexpr char TAG[] = "esp_uart_link";

constexpr size_t RX_TEMP_BUFFER = 256;
// Frames are consumed between driver-ring chunks, leaving at most one partial
// frame plus RX_TEMP_BUFFER bytes. Overflow remains counted for corrupt input.
constexpr size_t RX_PENDING_CAPACITY = WAVEX_ESP_UART_INTER_BUF_SIZE * 4;
constexpr size_t MSG_QUEUE_SIZE = 8;

// Driver ring sizes (review Finding 10). RX: 4x the link buffer, so inbound
// survives this same task blocking while it feeds a max frame into the TX
// ring. TX: 2x the link buffer (about two max frames) so uart_write_bytes
// copies a whole frame into the ring and returns instead of blocking on wire
// drain. Wire rates follow WAVEX_ESP_UART_INTER_BAUD.
constexpr int DRIVER_RX_RING = WAVEX_ESP_UART_INTER_BUF_SIZE * 4;
constexpr int DRIVER_TX_RING = WAVEX_ESP_UART_INTER_BUF_SIZE * 2;

struct uart_msg_entry_t {
    uint8_t frame[UART_MAX_PAYLOAD + UART_FRAME_OVERHEAD];
    size_t frame_len = 0;
    uint16_t seq = 0;
};

// Individual counters are atomic; a diagnostic read is not a synchronized
// snapshot of all counters. RX and TX can both increment queue_overflows.
struct uart_stats_t {
    std::atomic<uint32_t> packets_sent = 0;
    std::atomic<uint32_t> packets_received = 0;
    std::atomic<uint32_t> crc_errors = 0;
    std::atomic<uint32_t> frame_sync_errors = 0;
    std::atomic<uint32_t> queue_overflows = 0;
    std::atomic<uint32_t> seq_drops =
        0;  // duplicate/out-of-order frames dropped by SequenceTracker
    std::atomic<uint32_t> seq_resyncs = 0;     // peer-reboot resyncs accepted by SequenceTracker
    std::atomic<uint32_t> fifo_overflows = 0;  // UART_FIFO_OVF: bytes lost in the HW FIFO
    std::atomic<uint32_t> ring_full = 0;       // UART_BUFFER_FULL
    std::atomic<uint32_t> framing_errors = 0, parity_errors = 0, breaks = 0;
};

// Fault injection for the debug harness (uart_link_debug_drop): the type to
// discard and how many are still armed.
std::atomic<uint8_t> s_drop_type{0};
std::atomic<uint8_t> s_drop_left{0};

std::atomic<TaskHandle_t> s_uart_task_handle{nullptr};
QueueHandle_t s_uart_event_queue = nullptr;
SemaphoreHandle_t s_uart_mutex = nullptr;

// Guarded by s_uart_mutex on every access below; plain ints rather than
// volatile/atomic because the mutex already provides the ordering guarantee -
// volatile here would be a second, misleading claim of synchronization.
static uart_msg_entry_t s_msg_queue[MSG_QUEUE_SIZE];
static int s_msg_head = 0;
static int s_msg_tail = 0;
static int s_msg_count = 0;

// RX frame extraction: shared scan/consume policy (frame_scanner.hpp,
// review P3.14) over caller-provided storage. Only uart_task touches it.
static uint8_t s_rx_storage[RX_PENDING_CAPACITY];
static WaveX::UartProtocol::FrameScanner s_scanner(s_rx_storage, sizeof(s_rx_storage));

// Waking the TX side.
//
// uart_link_send() used to only enqueue, leaving the frame to be picked up
// whenever uart_task's 10 ms event wait next expired - so a note-on could sit
// for most of that before reaching the wire, and a full queue drained one frame
// per tick (~80 ms). For a sequencer that jitter *is* the product.
//
// The task blocks on the driver's event queue, so the cheapest wake is to post
// a marker onto that same queue rather than introduce a second primitive and a
// queue set. The queue is only 20 deep and shared with the driver's own RX
// events, so at most one marker is ever outstanding: this flag is set before
// posting and cleared when the task takes it back off.
// UART_EVENT_MAX is a real enumerator the driver never posts, so it is a
// well-defined marker value. The previous 0x7F was outside the enum's value
// range, where the cast's result is formally unspecified (-Wconversion).
constexpr uart_event_type_t kTxWakeEvent = UART_EVENT_MAX;  // only we post it
static std::atomic<bool> s_tx_wake_pending{false};

static void post_tx_wake() {
    if (!s_uart_event_queue) {
        return;
    }
    if (s_tx_wake_pending.exchange(true)) {
        return;  // a marker is already queued; the task will drain everything
    }
    uart_event_t wake{};
    wake.type = kTxWakeEvent;
    if (xQueueSend(s_uart_event_queue, &wake, 0) != pdTRUE) {
        // Queue full: drop the marker rather than block a caller that may be
        // the UI task. The 10 ms wait still picks the frame up.
        s_tx_wake_pending.store(false);
    }
}
static uint16_t s_next_sequence = 1;
static uart_stats_t s_stats;

// Reboot-aware duplicate/out-of-order gate for the Daisy's RX sequence
// stream (same shared SequenceTracker the SPI path uses). Until 2026-07-05
// the live UART transport dispatched every CRC-valid frame regardless of
// sequence number (code review C4/M4). Only touched from uart_task.
static WaveX::Protocol::SequenceTracker s_rx_seq;

// PacketRouter reference (injected via uart_link_set_packet_router)
static WaveX::Comm::PacketRouter* s_packet_router = nullptr;

static WaveX::Comm::PacketRouter& GetRouter() {
    // Initialization requires an injected router and freezes its lifetime.
    // A violated invariant must not turn incoming traffic into a silent sink.
    if (!s_packet_router) {
        ESP_LOGE(TAG, "UART router missing after initialization");
        std::abort();
    }
    return *s_packet_router;
}

void append_rx_data(const uint8_t* data, size_t len) {
    WaveX::UartProtocol::ScanStats append_stats{};
    size_t dropped = s_scanner.Append(data, len, append_stats);
    if (dropped > 0) {
        s_stats.queue_overflows.fetch_add(1, std::memory_order_relaxed);
        UART_LOGW(TAG, "RX buffer overflow - dropped %u oldest bytes", (unsigned)dropped);
    }
}

// flush_stalled: the line has been idle past a max frame's wire time, so a
// buffered partial frame can never complete (see FrameScanner::FlushStalled).
void process_rx_frames(bool flush_stalled = false) {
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
            s_stats.crc_errors.fetch_add(1, std::memory_order_relaxed);
            inter_mcu_increment_invalid_packet();
            UART_LOGE(TAG, "Failed to parse UART packet (len=%d)", static_cast<int>(frame_len));
            return;
        }
        s_stats.packets_received.fetch_add(1, std::memory_order_relaxed);
        UART_LOGI(TAG,
                  "RX %s (0x%02X) len=%d seq=%u flags=0x%02X",
                  WaveX::Protocol::MessageTypeName(msg_type),
                  msg_type,
                  static_cast<int>(payload_len),
                  seq,
                  flags);

        // Sequence gate (mirrors daisy_uart_link.cpp): evaluate every
        // frame so the tracker stays in step with the peer's counter;
        // drop duplicates and severe out-of-order, resync-and-continue
        // on the peer-reboot signature instead of wedging.
        const auto seq_result = s_rx_seq.Evaluate(seq);
        if (seq_result == WaveX::Protocol::SequenceTracker::Result::Duplicate ||
            seq_result == WaveX::Protocol::SequenceTracker::Result::OutOfOrder) {
            s_stats.seq_drops.fetch_add(1, std::memory_order_relaxed);
            UART_LOGW(TAG,
                      "RX seq=%u dropped (%s), expected=%u",
                      seq,
                      seq_result == WaveX::Protocol::SequenceTracker::Result::Duplicate
                          ? "duplicate"
                          : "out-of-order",
                      s_rx_seq.ExpectedSeq());
            return;
        }
        if (seq_result == WaveX::Protocol::SequenceTracker::Result::ResyncAccept) {
            s_stats.seq_resyncs.fetch_add(1, std::memory_order_relaxed);
            UART_LOGW(TAG, "peer reboot detected - seq resynced to %u", seq);
        }

#if WAVEX_DEBUG_HARNESS_ENABLED
        // After the sequence gate, so the tracker stays in step: the frame
        // arrived, it just never reaches the application.
        if (s_drop_left.load(std::memory_order_relaxed) &&
            msg_type == s_drop_type.load(std::memory_order_relaxed)) {
            s_drop_left.fetch_sub(1, std::memory_order_relaxed);
        ESP_LOGW(TAG, "debug: dropped received %s", WaveX::Protocol::MessageTypeName(msg_type));
            return;
        }
#endif
        GetRouter().route_uart_message(
            msg_type, payload_len ? payload : nullptr, payload_len, flags, seq);
    };
    if (flush_stalled)
        s_scanner.FlushStalled(on_frame, scan);
    else
        s_scanner.Scan(on_frame, scan);

    s_stats.crc_errors.fetch_add(scan.crc_errors, std::memory_order_relaxed);
    s_stats.frame_sync_errors.fetch_add(scan.sync_errors, std::memory_order_relaxed);
}

bool dequeue_tx_entry(uart_msg_entry_t& out_entry) {
    if (!s_uart_mutex) {
        return false;
    }

    if (xSemaphoreTake(s_uart_mutex, pdMS_TO_TICKS(2)) != pdTRUE) {
        return false;
    }

    bool has_entry = (s_msg_count > 0);
    if (has_entry) {
        uart_msg_entry_t& entry = s_msg_queue[s_msg_head];
        out_entry = entry;
        s_msg_head = (s_msg_head + 1) % MSG_QUEUE_SIZE;
        s_msg_count = s_msg_count - 1;
        UART_LOGI(TAG,
                  "TX dequeued: seq=%u frame_len=%u s_msg_count=%d",
                  out_entry.seq,
                  out_entry.frame_len,
                  s_msg_count);
    }

    xSemaphoreGive(s_uart_mutex);
    return has_entry;
}

// Drain everything currently in the driver ring into the scanner. Events
// only fire on NEW rx activity: bytes left in the ring after a partial read
// generate no further UART_DATA event until more data arrives, so anything
// not drained here would sit unread indefinitely (review Finding 9).
void drain_driver_rx(uint8_t* temp) {
    int read;
    while ((read = uart_read_bytes(WAVEX_ESP_UART_INTER_NUM, temp, RX_TEMP_BUFFER, 0)) > 0) {
        append_rx_data(temp, static_cast<size_t>(read));
        // A full driver ring plus a partial frame exceeds scanner capacity.
        // Consume incrementally so a backlog cannot discard valid old bytes.
        process_rx_frames();
    }
}

void uart_task(void* /*param*/) {
    UART_LOGI(TAG, "UART task started");
    uart_event_t event;
    uint8_t temp[RX_TEMP_BUFFER];
    uint32_t last_event_time = xTaskGetTickCount();
    uint32_t event_count = 0;
    // A partial frame that has not grown for this long never will: a max
    // frame is on the wire for well under it at the link baud.
    constexpr TickType_t kRxStallTicks = pdMS_TO_TICKS(
        (UART_MAX_PAYLOAD + UART_FRAME_OVERHEAD) * 10u * 1000u / WAVEX_ESP_UART_INTER_BAUD + 10u);
    size_t stall_len = 0;
    TickType_t stall_at = xTaskGetTickCount();
#if WAVEX_LINK_LATENCY_PROFILE_ENABLED
    uint32_t health_at = xTaskGetTickCount();
    uint32_t rx_overflows = 0, framing_errors = 0, parity_errors = 0;
#endif

    for (;;) {
        // This task starts independently of LCD/LVGL. Never hold s_uart_mutex
        // when entering the note owner: its sender acquires the link mutex.
        inter_mcu_service_note_releases();
        if (xQueueReceive(s_uart_event_queue, &event, pdMS_TO_TICKS(10))) {
            uint32_t now = xTaskGetTickCount();
            event_count++;
            UART_LOGI(TAG,
                      "UART event[%u] type=%d at_tick=%u gap_ms=%u",
                      event_count,
                      event.type,
                      now,
                      (now - last_event_time));
            last_event_time = now;

            if (event.type == kTxWakeEvent) {
                // Our own marker: a frame was queued for transmit. No work
                // needed here - the TX drain below runs every pass - but
                // clearing the flag lets the next send post a new marker.
                // Handled before the switch to keep the marker visibly
                // separate from the events the driver actually posts.
                s_tx_wake_pending.store(false);
            } else {
                switch (event.type) {
                    case UART_DATA: {
                        UART_LOGI(TAG, "UART_DATA event size=%d", (int)event.size);
                        // Drain the whole ring, not just up to event.size /
                        // RX_TEMP_BUFFER bytes of it (review Finding 9).
                        drain_driver_rx(temp);
                        process_rx_frames();
                        break;
                    }
                    case UART_FIFO_OVF:
                        s_stats.fifo_overflows.fetch_add(1, std::memory_order_relaxed);
#if WAVEX_LINK_LATENCY_PROFILE_ENABLED
                        ++rx_overflows;
#endif
                        // The driver already reset the hardware FIFO, so the bytes in
                        // it are gone and the frame they belonged to fails its CRC
                        // (the scanner resyncs on the next start byte). Everything the
                        // driver ring holds arrived before the gap and is intact:
                        // deliver it. Flushing the ring too used to throw away whole
                        // good frames queued ahead of the gap.
                        ESP_LOGE(TAG, "UART FIFO overflow: bytes lost, frame in flight dropped");
                        drain_driver_rx(temp);
                        process_rx_frames();
                        break;
                    case UART_BUFFER_FULL:
                        s_stats.ring_full.fetch_add(1, std::memory_order_relaxed);
                        // IDF retains the last FIFO chunk when its ring fills.
                        // Reading releases that stash and re-enables RX; flushing
                        // here used to discard otherwise recoverable frames.
                        drain_driver_rx(temp);
                        process_rx_frames();
                        break;
                    case UART_BREAK:
                        s_stats.breaks.fetch_add(1, std::memory_order_relaxed);
                        UART_LOGW(TAG, "UART break detected");
                        break;
                    case UART_PARITY_ERR:
                        s_stats.parity_errors.fetch_add(1, std::memory_order_relaxed);
#if WAVEX_LINK_LATENCY_PROFILE_ENABLED
                        ++parity_errors;
#endif
                        UART_LOGW(TAG, "UART parity error");
                        break;
                    case UART_FRAME_ERR:
                        s_stats.framing_errors.fetch_add(1, std::memory_order_relaxed);
#if WAVEX_LINK_LATENCY_PROFILE_ENABLED
                        ++framing_errors;
#endif
                        UART_LOGW(TAG, "UART frame error");
                        break;
                    default:
                        UART_LOGW(TAG, "Unknown UART event type=%d", event.type);
                        break;
                }
            }
        } else {
            // Periodic processing even without events. Also drain the
            // driver ring: leftover bytes here generate no new UART_DATA
            // event until MORE data arrives, so without this a frame tail
            // could sit unread indefinitely (review Finding 9).
            uint32_t now = xTaskGetTickCount();
            if (now - last_event_time > 5000) {  // No event for 5 seconds
                UART_LOGI(TAG,
                          "No UART events for %u ms (gap_ms=%u)",
                          (unsigned)(now - last_event_time),
                          (unsigned)(now - last_event_time));
                last_event_time = now;  // Reset to avoid spamming
            }
            drain_driver_rx(temp);
            process_rx_frames();
        }

#if WAVEX_LINK_LATENCY_PROFILE_ENABLED
        if (xTaskGetTickCount() - health_at >= pdMS_TO_TICKS(5000)) {
            health_at = xTaskGetTickCount();
            // These fields are owned by this task. TX producer overflow counts
            // are intentionally excluded because they have another writer.
            ESP_LOGI(
                TAG,
                "UART HEALTH sent=%lu received=%lu crc=%lu sync=%lu seqdrop=%lu "
                "rxoverflow=%lu framing=%lu parity=%lu",
                static_cast<unsigned long>(s_stats.packets_sent.load(std::memory_order_relaxed)),
                static_cast<unsigned long>(
                    s_stats.packets_received.load(std::memory_order_relaxed)),
                static_cast<unsigned long>(s_stats.crc_errors.load(std::memory_order_relaxed)),
                static_cast<unsigned long>(
                    s_stats.frame_sync_errors.load(std::memory_order_relaxed)),
                static_cast<unsigned long>(s_stats.seq_drops.load(std::memory_order_relaxed)),
                static_cast<unsigned long>(rx_overflows),
                static_cast<unsigned long>(framing_errors),
                static_cast<unsigned long>(parity_errors));
        }
#endif

        // Drain everything queued, not one frame per pass. One-per-pass meant
        // a backlog left the wire idle for 10 ms between frames; the bound is
        // the queue's own capacity, so a flooding producer cannot livelock
        // this loop and starve RX.
        uart_msg_entry_t entry;
        for (size_t sent = 0; sent < MSG_QUEUE_SIZE && dequeue_tx_entry(entry); ++sent) {
            // dequeue released the queue mutex; promptly reuse freed capacity.
            inter_mcu_service_note_releases();
            UART_LOGI(TAG, "TX: About to write %u bytes to UART", (unsigned)entry.frame_len);
            int written = uart_write_bytes(WAVEX_ESP_UART_INTER_NUM,
                                           reinterpret_cast<const char*>(entry.frame),
                                           entry.frame_len);
            UART_LOGI(TAG,
                      "TX: uart_write_bytes returned %d (expected %u)",
                      written,
                      (unsigned)entry.frame_len);
            if (written != static_cast<int>(entry.frame_len)) {
                UART_LOGE(TAG,
                          "UART write truncated (%d/%d)",
                          written,
                          static_cast<int>(entry.frame_len));
            } else {
                s_stats.packets_sent.fetch_add(1, std::memory_order_relaxed);
                UART_LOGI(TAG, "TX: Packet sent successfully (seq=%u)", entry.seq);
            }
            // No wait for the wire to drain: the TX ring holds the frame and
            // uart_write_bytes blocks only when the ring is full. Service RX
            // between frames so a burst of large outbound frames cannot hold
            // inbound past the driver ring.
            drain_driver_rx(temp);
            process_rx_frames();
        }

        // A start byte with a plausible length holds every frame behind it
        // until that many bytes arrive; if the line goes quiet first, retire it.
        const size_t buffered = s_scanner.Buffered();
        const TickType_t stall_now = xTaskGetTickCount();
        if (buffered != stall_len) {
            stall_len = buffered;
            stall_at = stall_now;
        } else if (buffered && stall_now - stall_at >= kRxStallTicks) {
            UART_LOGW(TAG, "RX partial frame stalled (%u bytes) - resyncing", (unsigned)buffered);
            process_rx_frames(true);
            stall_len = s_scanner.Buffered();
            stall_at = stall_now;
        }
    }
}

}  // namespace

void uart_link_set_packet_router(WaveX::Comm::PacketRouter* packet_router) {
    if (s_uart_mutex) {
        if (packet_router != s_packet_router)
            ESP_LOGE(TAG, "Cannot replace UART router after initialization");
        return;
    }
    s_packet_router = packet_router;
    if (s_packet_router) {
        s_packet_router->set_stats_callback([](uint8_t packet_type, bool accepted) {
            if (accepted)
                inter_mcu_increment_packet_stat(packet_type);
            else
                inter_mcu_increment_invalid_packet();
        });
    }
}

// One-shot boot measurement of the link CRC: the table the link uses
// against the bit-at-a-time reference, over one maximum payload. Each runs
// once untimed first so flash-cache misses do not count.
static void log_crc_timing() {
    constexpr size_t kBytes = UART_MAX_PAYLOAD;
    auto* buffer = static_cast<uint8_t*>(std::malloc(kBytes));
    if (!buffer) {
        return;
    }
    uint32_t x = 0x12345678u;
    for (size_t i = 0; i < kBytes; ++i) {
        x = x * 1664525u + 1013904223u;
        buffer[i] = static_cast<uint8_t>(x >> 24);
    }
    using WaveX::Protocol::ProtocolHandler;
    volatile uint16_t sink = ProtocolHandler::CalculateWaveXCrc(buffer, kBytes);
    sink = ProtocolHandler::CalculateWaveXCrcBitwise(buffer, kBytes);
    uint32_t start = esp_cpu_get_cycle_count();
    const uint16_t table = ProtocolHandler::CalculateWaveXCrc(buffer, kBytes);
    const uint32_t table_cycles = esp_cpu_get_cycle_count() - start;
    start = esp_cpu_get_cycle_count();
    const uint16_t bitwise = ProtocolHandler::CalculateWaveXCrcBitwise(buffer, kBytes);
    const uint32_t bitwise_cycles = esp_cpu_get_cycle_count() - start;
    (void)sink;
    std::free(buffer);
    ESP_LOGI(TAG,
             "Link CRC: table%s; %u bytes table %lu cyc, bitwise %lu cyc",
             table == bitwise ? "" : " MISMATCH",
             static_cast<unsigned>(kBytes),
             static_cast<unsigned long>(table_cycles),
             static_cast<unsigned long>(bitwise_cycles));
}

esp_err_t uart_link_init(void) {
    if (!s_packet_router) {
        ESP_LOGE(TAG, "Inject PacketRouter before initializing the UART link");
        return ESP_ERR_INVALID_STATE;
    }
    if (s_uart_mutex) {
        return ESP_OK;
    }
    log_crc_timing();

    uart_config_t config = {
        .baud_rate = WAVEX_ESP_UART_INTER_BAUD,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .rx_flow_ctrl_thresh = 0,
        .source_clk = UART_SCLK_DEFAULT,
        .flags = {},
    };

    esp_err_t err = uart_param_config(WAVEX_ESP_UART_INTER_NUM, &config);
    if (err != ESP_OK) {
        UART_LOGE(TAG, "uart_param_config failed: %d", err);
        return err;
    }

    uint32_t actual_baud = 0;
    err = uart_get_baudrate(WAVEX_ESP_UART_INTER_NUM, &actual_baud);
    if (err != ESP_OK) {
        return err;
    }
    const uint32_t requested_baud = WAVEX_ESP_UART_INTER_BAUD;
    const uint32_t baud_error =
        actual_baud > requested_baud ? actual_baud - requested_baud : requested_baud - actual_baud;
    if (!actual_baud || static_cast<uint64_t>(baud_error) * 200u > requested_baud) {
        ESP_LOGE(TAG,
                 "UART baud outside tolerance: requested=%lu actual=%lu",
                 static_cast<unsigned long>(requested_baud),
                 static_cast<unsigned long>(actual_baud));
        return ESP_FAIL;
    }
    ESP_LOGI(TAG,
             "UART baud requested=%lu actual=%lu",
             static_cast<unsigned long>(requested_baud),
             static_cast<unsigned long>(actual_baud));

    err = uart_set_pin(WAVEX_ESP_UART_INTER_NUM,
                       WAVEX_ESP_UART_INTER_TX,
                       WAVEX_ESP_UART_INTER_RX,
                       UART_PIN_NO_CHANGE,
                       UART_PIN_NO_CHANGE);
    if (err != ESP_OK) {
        UART_LOGE(TAG, "uart_set_pin failed: %d", err);
        return err;
    }

    err = uart_driver_install(
        WAVEX_ESP_UART_INTER_NUM, DRIVER_RX_RING, DRIVER_TX_RING, 20, &s_uart_event_queue, 0);
    if (err != ESP_OK) {
        UART_LOGE(TAG, "uart_driver_install failed: %d", err);
        return err;
    }

    // The default 120-byte threshold leaves only eight bytes (tens of
    // microseconds at the link baud) before the 128-byte FIFO overflows. Service half-full instead;
    // the IDF ISR is kept in IRAM by sdkconfig.defaults during flash writes.
    err = uart_set_rx_full_threshold(WAVEX_ESP_UART_INTER_NUM, 64);
    if (err != ESP_OK) {
        uart_driver_delete(WAVEX_ESP_UART_INTER_NUM);
        s_uart_event_queue = nullptr;
        return err;
    }
    s_uart_mutex = xSemaphoreCreateMutex();
    if (!s_uart_mutex) {
        UART_LOGE(TAG, "Failed to create UART mutex");
        uart_driver_delete(WAVEX_ESP_UART_INTER_NUM);
        s_uart_event_queue = nullptr;
        return ESP_ERR_NO_MEM;
    }

    // Init precedes task creation and producer admission. Diagnostics use
    // relaxed atomics: counters carry no ownership/publication relationship.
    s_stats.packets_sent.store(0, std::memory_order_relaxed);
    s_stats.packets_received.store(0, std::memory_order_relaxed);
    s_stats.crc_errors.store(0, std::memory_order_relaxed);
    s_stats.frame_sync_errors.store(0, std::memory_order_relaxed);
    s_stats.queue_overflows.store(0, std::memory_order_relaxed);
    s_stats.seq_drops.store(0, std::memory_order_relaxed);
    s_stats.seq_resyncs.store(0, std::memory_order_relaxed);
    s_stats.fifo_overflows.store(0, std::memory_order_relaxed);
    s_stats.ring_full.store(0, std::memory_order_relaxed);
    s_stats.framing_errors.store(0, std::memory_order_relaxed);
    s_stats.parity_errors.store(0, std::memory_order_relaxed);
    s_stats.breaks.store(0, std::memory_order_relaxed);
    s_next_sequence = 1;
    s_tx_wake_pending.store(false);
    s_scanner.Clear();
    s_msg_head = 0;
    s_msg_tail = 0;
    s_msg_count = 0;

    // Register statistics callback (reuse router instance)
    GetRouter().set_stats_callback([](uint8_t msg_type, bool accepted) {
        if (accepted)
            inter_mcu_increment_packet_stat(msg_type);
        else
            inter_mcu_increment_invalid_packet();
    });

    UART_LOGI(TAG,
              "UART link initialized: UART%d @ %d baud on GPIO%d(TX)/GPIO%d(RX)",
              WAVEX_ESP_UART_INTER_NUM,
              WAVEX_ESP_UART_INTER_BAUD,
              WAVEX_ESP_UART_INTER_TX,
              WAVEX_ESP_UART_INTER_RX);

    return ESP_OK;
}

esp_err_t uart_link_start(void) {
    if (!s_uart_mutex) {
        esp_err_t err = uart_link_init();
        if (err != ESP_OK) {
            return err;
        }
    }

    if (s_uart_task_handle) {
        return ESP_OK;
    }

    // Increased stack size to 16384 bytes to prevent stack overflow when processing
    // browse response callbacks which allocate large temporary arrays
    TaskHandle_t handle = nullptr;
    BaseType_t rc = xTaskCreate(uart_task, "uart_link", 16384, nullptr, 6, &handle);
    s_uart_task_handle = handle;
    if (rc != pdPASS) {
        UART_LOGE(TAG, "Failed to create UART task");
        s_uart_task_handle = nullptr;
        return ESP_FAIL;
    }

    UART_LOGI(TAG, "UART link started - task created successfully");
    return ESP_OK;
}

int uart_link_send(uint16_t msg_type, const void* payload, uint16_t len) {
    if (len > UART_MAX_PAYLOAD) {
        UART_LOGE(TAG, "uart_link_send: payload too large (%u)", len);
        return -1;
    }

    if (!payload && len > 0) {
        UART_LOGE(TAG, "uart_link_send: null payload");
        return -1;
    }

    if (!s_uart_mutex) {
        UART_LOGE(TAG, "uart_link_send before init");
        return -1;
    }

    if (xSemaphoreTake(s_uart_mutex, pdMS_TO_TICKS(10)) != pdTRUE) {
        UART_LOGE(TAG, "uart_link_send: mutex timeout");
        return -1;
    }

    if (s_msg_count >= static_cast<int>(MSG_QUEUE_SIZE)) {
        s_stats.queue_overflows.fetch_add(1, std::memory_order_relaxed);
        UART_LOGE(TAG, "UART TX queue full (size=%d)", MSG_QUEUE_SIZE);
        xSemaphoreGive(s_uart_mutex);
        return -1;
    }

    uart_msg_entry_t& entry = s_msg_queue[s_msg_tail];
    uint16_t seq = s_next_sequence++;
    if (seq == 0) {  // 0 is reserved (receivers reject it); skip it on uint16 wrap
        seq = s_next_sequence++;
    }
    size_t frame_len = CreateUartPacket(
        entry.frame, sizeof(entry.frame), static_cast<uint8_t>(msg_type), payload, len, seq, 0);
    if (frame_len == 0) {
        UART_LOGE(TAG, "Failed to create UART packet (msg=0x%02X)", msg_type);
        xSemaphoreGive(s_uart_mutex);
        return -1;
    }

    entry.frame_len = frame_len;
    entry.seq = seq;

    s_msg_tail = (s_msg_tail + 1) % MSG_QUEUE_SIZE;
    s_msg_count = s_msg_count + 1;

    xSemaphoreGive(s_uart_mutex);

    // Outside the mutex: post_tx_wake() touches only the event queue, and the
    // task it wakes will want this mutex immediately.
    post_tx_wake();

    UART_LOGI(TAG,
              "TX queued %s (0x%02X) len=%u seq=%u",
              WaveX::Protocol::MessageTypeName(msg_type),
              msg_type,
              len,
              seq);
    UART_LOG_DUMP_PACKET(TAG, entry.frame, frame_len);

    return len;
}

void uart_link_get_stats(uart_link_stats_snapshot_t* out) {
    if (!out)
        return;
    const auto get = [](const std::atomic<uint32_t>& v) {
        return v.load(std::memory_order_relaxed);
    };
    out->packets_sent = get(s_stats.packets_sent);
    out->packets_received = get(s_stats.packets_received);
    out->crc_errors = get(s_stats.crc_errors);
    out->sync_errors = get(s_stats.frame_sync_errors);
    out->seq_drops = get(s_stats.seq_drops);
    out->seq_resyncs = get(s_stats.seq_resyncs);
    out->queue_overflows = get(s_stats.queue_overflows);
    out->fifo_overflows = get(s_stats.fifo_overflows);
    out->ring_full = get(s_stats.ring_full);
    out->framing_errors = get(s_stats.framing_errors);
    out->parity_errors = get(s_stats.parity_errors);
    out->breaks = get(s_stats.breaks);
}

uint8_t uart_link_debug_drop(uint8_t msg_type, uint8_t count) {
#if WAVEX_DEBUG_HARNESS_ENABLED
    s_drop_type.store(msg_type, std::memory_order_relaxed);
    s_drop_left.store(count, std::memory_order_relaxed);
    return count;
#else
    (void)msg_type;
    (void)count;
    return 0;
#endif
}

void uart_link_log_stats(void) {
    UART_LOGI(TAG,
              "UART stats: sent=%u received=%u crc_errors=%u sync_errors=%u overflow=%u "
              "seq_drops=%u resyncs=%u",
              s_stats.packets_sent.load(std::memory_order_relaxed),
              s_stats.packets_received.load(std::memory_order_relaxed),
              s_stats.crc_errors.load(std::memory_order_relaxed),
              s_stats.frame_sync_errors.load(std::memory_order_relaxed),
              s_stats.queue_overflows.load(std::memory_order_relaxed),
              s_stats.seq_drops.load(std::memory_order_relaxed),
              s_stats.seq_resyncs.load(std::memory_order_relaxed));
}

#endif  // !WAVEX_SPI_LINK_ENABLED
