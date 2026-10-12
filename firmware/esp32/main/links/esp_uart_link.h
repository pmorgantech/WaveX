#ifndef WAVEX_ESP_UART_LINK_H
#define WAVEX_ESP_UART_LINK_H

#include <stddef.h>
#include <stdint.h>

#include "link_config.h"

namespace WaveX {
namespace Comm {
class PacketRouter;
}
}  // namespace WaveX

#ifdef ESP_PLATFORM
#include "esp_err.h"
#else
typedef int esp_err_t;
#ifndef ESP_OK
#define ESP_OK 0
#endif
#endif

#ifdef __cplusplus
extern "C" {
#endif

// Initialize the ESP-IDF interrupt-driven UART and its software rings (must
// be called before uart_link_start). The current legacy driver is not GDMA.
esp_err_t uart_link_init(void);

esp_err_t uart_link_start(void);

// Returns payload length queued, or <0 on error.
int uart_link_send(uint16_t msg_type, const void* payload, uint16_t len);

void uart_link_log_stats(void);

// Link health counters (cumulative since boot). `fifo_overflows` counts UART
// FIFO overflow events: the 128-byte hardware FIFO filled before the ISR
// drained it, so received bytes were lost on the wire side of the driver.
// `ring_full` counts driver-ring-full events (the task fell behind instead).
typedef struct {
    uint32_t packets_sent, packets_received;
    uint32_t crc_errors, sync_errors, seq_drops, seq_resyncs;
    uint32_t queue_overflows;  // software queues: scanner span or TX queue
    uint32_t fifo_overflows, ring_full;
    uint32_t framing_errors, parity_errors, breaks;
} uart_link_stats_snapshot_t;
void uart_link_get_stats(uart_link_stats_snapshot_t* out);

// Debug harness only: discard the next `count` valid received frames of
// `msg_type` before dispatch (as if the link had lost them), to prove a
// requester recovers from a lost reply. count 0 cancels. Returns how many
// drops are still armed.
uint8_t uart_link_debug_drop(uint8_t msg_type, uint8_t count);

#ifdef __cplusplus
}

// Inject before init; the owner must outlive the application-lifetime link.
// Router replacement after initialization is rejected.
void uart_link_set_packet_router(WaveX::Comm::PacketRouter* packet_router);
#endif

#endif  // WAVEX_ESP_UART_LINK_H
