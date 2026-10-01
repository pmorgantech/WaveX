/**
 * @file midi_task.cpp
 * @brief DIN MIDI I/O task (roadmap Phase 2.P.5)
 *
 * Latency shape (item 8 budget: < 5 ms MIDI-in to sound): a 3-byte note
 * message takes ~960 us on the wire at 31250 baud. The UART RX-full
 * threshold is set to 1 and the RX timeout to 1 symbol so the driver ISR
 * posts bytes to the ring as they arrive instead of batching them; the
 * task blocks on the first byte and then drains whatever else is pending
 * with a zero timeout. Interrupt load is bounded by the MIDI wire itself
 * (<= 3125 bytes/s). Forwarding is one small frame over the 2 Mbaud
 * inter-MCU link (~100 us wire time), and the Daisy applies the note at
 * the next 1 ms audio block.
 */

#include "midi_task.h"

#include "config/hardware_config.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "inter_mcu.h"
#include "midi_out.h"

#include "midi/clock_input.hpp"
#include <atomic>

static const char* TAG = "midi_task";

// No receive-channel filter here any more. Routing is per Track on the
// backend (Track.midi_in; track-and-patch-model.md §2.2): this task forwards
// every event with its channel unchanged and NOTE_ADDR_TRACK clear, and the
// Daisy decides which Tracks hear it. A global filter in front of sixteen
// per-Track settings was a second, conflicting filter - a Track set to
// listen on MIDI 5 could still be silenced here with nothing on screen to
// explain why.
// Shared with the USB MIDI reader (usb_midi_task.cpp) - declared in
// midi_task.h. Not gated on WAVEX_ESP_DIN_MIDI_ENABLED so either
// transport can be compiled out independently.
void midi_forward_event(const WaveX::Midi::Event& ev, WaveX::Comm::NoteSource source) {
    switch (ev.type) {
        case WaveX::Midi::EventType::NoteOn: {
            esp_err_t err = inter_mcu_send_note_on_midi(ev.data1, ev.data2, ev.channel, source);
            if (err != ESP_OK) {
                ESP_LOGW(
                    TAG, "note-on %u dropped (link send failed: %d)", (unsigned)ev.data1, (int)err);
            }
            break;
        }
        case WaveX::Midi::EventType::NoteOff: {
            esp_err_t err = inter_mcu_send_note_off_midi(ev.data1, ev.channel, source);
            if (err != ESP_OK) {
                ESP_LOGW(TAG,
                         "note-off %u dropped (link send failed: %d)",
                         (unsigned)ev.data1,
                         (int)err);
            }
            break;
        }
        case WaveX::Midi::EventType::ProgramChange: {
            const WaveX::Protocol::MidiProgramMessage message(ev.data1, ev.channel);
            if (inter_mcu_send_midi_program(message) != ESP_OK)
                ESP_LOGW(TAG, "program change dropped (link send failed)");
            break;
        }
        case WaveX::Midi::EventType::ControlChange:
            if (inter_mcu_send_midi_cc({ev.data1, ev.data2, ev.channel}) != ESP_OK)
                ESP_LOGW(TAG, "control change dropped (link send failed)");
            break;
        case WaveX::Midi::EventType::ChannelPressure:
            if (inter_mcu_send_midi_pressure({ev.data1, ev.channel}) != ESP_OK)
                ESP_LOGW(TAG, "channel pressure dropped (link send failed)");
            break;
    }
}

#if WAVEX_ESP_DIN_MIDI_ENABLED

#include "config/pin_config.h"
#include "driver/uart.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static std::atomic<TaskHandle_t> s_midi_task_handle{nullptr};
static bool s_driver_installed = false;
// Shutdown handshake. Deleting a task that is blocked inside the UART driver
// and then deleting that driver is undefined behaviour, so stop() asks the
// task to leave and waits for it to say it has.
static std::atomic<bool> s_midi_running{false};

static void midi_task(void* arg) {
    (void)arg;
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);  // start publishes the handle before service
    wavex_midi::Ready(wavex_midi::Port::Din, true);
    WaveX::Midi::StreamParser parser;
    WaveX::Midi::ClockInput clock(0);
    WaveX::Midi::Event ev;
    uint8_t buf[64];

    ESP_LOGI(TAG,
             "DIN MIDI reader running (UART%d, %d baud)",
             (int)WAVEX_ESP_MIDI_UART_NUM,
             (int)WAVEX_ESP_MIDI_BAUD);

    // Storm detector. Real MIDI cannot exceed 3125 bytes/s, i.e. ~1000
    // running-status note events per second at the theoretical limit, and a
    // player produces a few tens. A sustained rate above kStormEventsPerSec
    // is not music: it is a floating or shared input being parsed (seen
    // 2026-09-04 at ~700 events/s - USB D- traffic on GPIO24 read as MIDI,
    // note numbers 0/4/8/32/64), and it loads the inter-MCU link. Warn once
    // per storm rather than per event.
    constexpr uint32_t kStormEventsPerSec = 500;
    uint32_t events_this_window = 0;
    int64_t window_start_us = esp_timer_get_time();
    bool storm_reported = false;

    while (s_midi_running) {
        const int64_t now_us = esp_timer_get_time();
        if (now_us - window_start_us >= 1000000) {
            if (events_this_window > kStormEventsPerSec && !storm_reported) {
                ESP_LOGW(TAG,
                         "DIN MIDI input storm: %u events/s - check the MIDI-in wiring "
                         "(floating RX reads as notes)",
                         (unsigned)events_this_window);
                storm_reported = true;
            } else if (events_this_window <= kStormEventsPerSec && storm_reported) {
                ESP_LOGI(
                    TAG, "DIN MIDI input storm over (%u events/s)", (unsigned)events_this_window);
                storm_reported = false;
            }
            events_this_window = 0;
            window_start_us = now_us;
        }
        // Only this task writes UART2. A completed prior TX guarantees room
        // for one <=3-byte message in the configured driver ring; never park
        // the link/UI task behind UART wire time or a full TX queue.
        if (uart_wait_tx_done(WAVEX_ESP_MIDI_UART_NUM, 0) == ESP_OK) {
            WaveX::Midi::ClockPacket packet;
            if (wavex_midi::Take(wavex_midi::Port::Din, packet))
                wavex_midi::Complete(
                    wavex_midi::Port::Din,
                    uart_write_bytes(WAVEX_ESP_MIDI_UART_NUM, packet.bytes.data(), packet.size) ==
                        packet.size);
        }
        // Bound each RX pass so a continuous stream cannot starve output/stop.
        int n = uart_read_bytes(WAVEX_ESP_MIDI_UART_NUM, buf, 1, pdMS_TO_TICKS(1));
        if (n > 0) {
            const int extra = uart_read_bytes(WAVEX_ESP_MIDI_UART_NUM, buf + 1, sizeof(buf) - 1, 0);
            if (extra > 0)
                n += extra;
            for (int i = 0; i < n; ++i) {
                WaveX::Protocol::MidiClockEventMessage message;
                if (clock.Feed(buf[i], static_cast<uint32_t>(esp_timer_get_time()), message))
                    inter_mcu_send_midi_clock(message);
                if (parser.Feed(buf[i], ev)) {
                    ++events_this_window;
                    midi_forward_event(ev);
                }
            }
        }
    }

    // Publish the exit before self-deleting: stop() waits on this, and only
    // then is it safe to delete the driver this task was reading from.
    wavex_midi::Ready(wavex_midi::Port::Din, false);
    s_midi_task_handle = nullptr;
    vTaskDelete(nullptr);
}

extern "C" esp_err_t midi_task_start(void) {
    if (s_midi_task_handle) {
        return ESP_OK;  // already running
    }
    if (s_driver_installed)
        return ESP_ERR_INVALID_STATE;

    uart_config_t cfg = {};
    cfg.baud_rate = WAVEX_ESP_MIDI_BAUD;
    cfg.data_bits = UART_DATA_8_BITS;
    cfg.parity = UART_PARITY_DISABLE;
    cfg.stop_bits = UART_STOP_BITS_1;
    cfg.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
    cfg.source_clk = UART_SCLK_DEFAULT;

    // RX/TX rings belong to the one DIN I/O task.
    esp_err_t err = uart_driver_install(WAVEX_ESP_MIDI_UART_NUM,
                                        WAVEX_DIN_MIDI_RX_BUF_SIZE,
                                        WAVEX_DIN_MIDI_TX_BUF_SIZE,
                                        0,
                                        nullptr,
                                        0);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "uart_driver_install failed: %s", esp_err_to_name(err));
        return err;
    }
    s_driver_installed = true;

    err = uart_param_config(WAVEX_ESP_MIDI_UART_NUM, &cfg);
    if (err == ESP_OK) {
        err = uart_set_pin(WAVEX_ESP_MIDI_UART_NUM,
                           WAVEX_ESP_MIDI_TX,
                           WAVEX_ESP_MIDI_RX,
                           UART_PIN_NO_CHANGE,
                           UART_PIN_NO_CHANGE);
    }
    // Receiver wiring is still a physical gate; keep the compile-time enable
    // in hardware_config.h off until confirmed. No implicit GPIO pull changes.
    // Per-byte delivery for latency: ISR fires on every RX byte (threshold
    // 1) and the idle timeout is 1 symbol, so nothing sits in the FIFO.
    if (err == ESP_OK) {
        err = uart_set_rx_full_threshold(WAVEX_ESP_MIDI_UART_NUM, 1);
    }
    if (err == ESP_OK) {
        err = uart_set_rx_timeout(WAVEX_ESP_MIDI_UART_NUM, 1);
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "UART config failed: %s", esp_err_to_name(err));
        midi_task_stop();
        return err;
    }

    s_midi_running = true;
    TaskHandle_t handle = nullptr;
    BaseType_t rc = xTaskCreate(midi_task,
                                "din_midi",
                                WAVEX_DIN_MIDI_TASK_STACK_SIZE,
                                nullptr,
                                WAVEX_DIN_MIDI_TASK_PRIORITY,
                                &handle);
    s_midi_task_handle = handle;
    if (rc != pdPASS) {
        ESP_LOGE(TAG, "task create failed");
        s_midi_task_handle = nullptr;
        s_midi_running = false;
        midi_task_stop();
        return ESP_ERR_NO_MEM;
    }
    xTaskNotifyGive(handle);
    return ESP_OK;
}

extern "C" esp_err_t midi_task_stop(void) {
    s_midi_running = false;
    wavex_midi::Ready(wavex_midi::Port::Din, false);
    // Wait for the task to leave its loop and self-delete rather than killing
    // it: vTaskDelete() on a task blocked inside uart_read_bytes() leaves the
    // driver's internals inconsistent, and the uart_driver_delete() below then
    // frees objects it is still parked on.
    for (int waited_ms = 0; s_midi_task_handle && waited_ms < 300; waited_ms += 10) {
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    if (s_midi_task_handle) {
        // It did not leave. Deleting the driver now would be worse than
        // leaking the task, so keep the driver and say so.
        ESP_LOGE(TAG, "DIN MIDI task did not exit; leaving the UART driver installed");
        return ESP_ERR_TIMEOUT;
    }
    if (s_driver_installed) {
        const auto result = uart_driver_delete(WAVEX_ESP_MIDI_UART_NUM);
        if (result != ESP_OK)
            return result;
        s_driver_installed = false;
    }
    return ESP_OK;
}

#else  // !WAVEX_ESP_DIN_MIDI_ENABLED

extern "C" esp_err_t midi_task_start(void) {
    return ESP_OK;
}

extern "C" esp_err_t midi_task_stop(void) {
    return ESP_OK;
}

#endif  // WAVEX_ESP_DIN_MIDI_ENABLED
