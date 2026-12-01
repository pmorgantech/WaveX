#include "panel/panel_task.h"
#include "panel/pot_service.h"
#include "ui/panel/panel_led_service.h"
// ESP32 debug console: one line reader, two grammars, acknowledged verbs.
// See ui_console.h and docs/features/debug-harness-and-hil.md.
#include "ui/ui_console.h"

#if WAVEX_DEBUG_HARNESS_ENABLED

#include "config/hardware_config.h"
#include "debug/console_command.h"
#if CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG
#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#else
#include "driver/uart.h"
#endif
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "inter_mcu.h"
#include "links/esp_uart_link.h"
#include "lvgl.h"
#include "midi_out.h"
#include "midi_task.h"
#include "ui/current_cursor.h"
#include "ui/current_track.h"
#include "ui/input_dispatcher.h"
#include "ui/panel_key.h"
#include "ui/panel_led.h"
#include "ui/rotated_scanout.h"
#include "ui/transport_control.h"
#include "ui/ui_entry_profile.h"
#include "ui/ui_navigator.h"
#include "ui/ui_screenshot.h"
#include "ui/ui_softkey.h"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <utility>

namespace {

const char* TAG = "UI_CONSOLE";

// Commands arrive on the configured console, on the same tty as logs.
#if !CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG
constexpr uart_port_t kUart = static_cast<uart_port_t>(CONFIG_ESP_CONSOLE_UART_NUM);
#endif

using namespace WaveX::Debug;

// ---------------------------------------------------------------------------
// Synthetic touch: a second LVGL pointer indev fed from a queue (§2 of the
// design doc). The GT911 indev is untouched; this one reports "released"
// unless a test is driving it. A tap must hold PRESSED across several read
// cycles - LVGL derives click from press state seen on successive reads.
// ---------------------------------------------------------------------------
struct TouchStep {
    int16_t x;
    int16_t y;
    uint8_t pressed;
};
constexpr int kTapHoldReads = 3;
QueueHandle_t s_touch_q = nullptr;
lv_indev_t* s_touch_indev = nullptr;
TouchStep s_touch_now{0, 0, 0};

void touch_read_cb(lv_indev_t* indev, lv_indev_data_t* data) {
    // lvgl_port task context, never an ISR: a zero-timeout receive is the
    // right primitive. One step per read so a queued tap plays out over
    // real read cycles rather than collapsing into a single blip.
    TouchStep st;
    if (s_touch_q && xQueueReceive(s_touch_q, &st, 0) == pdTRUE) {
        s_touch_now = st;
    }
    // Hosts speak screen (rotated) coordinates - the ones STATE reports for
    // softkeys and tabs. LVGL applies lv_display_rotate_point() to every
    // pointer sample, so hand it the raw panel point that rotates onto the
    // requested screen point.
    lv_display_t* disp = lv_indev_get_display(indev);
    int32_t x = s_touch_now.x;
    int32_t y = s_touch_now.y;
    if (disp) {
        const int32_t hor = lv_display_get_horizontal_resolution(disp);  // rotated
        const int32_t ver = lv_display_get_vertical_resolution(disp);
        switch (lv_display_get_rotation(disp)) {
            case LV_DISPLAY_ROTATION_90:
                x = s_touch_now.y;
                y = hor - 1 - s_touch_now.x;
                break;
            case LV_DISPLAY_ROTATION_180:
                x = hor - 1 - s_touch_now.x;
                y = ver - 1 - s_touch_now.y;
                break;
            case LV_DISPLAY_ROTATION_270:
                x = ver - 1 - s_touch_now.y;
                y = s_touch_now.x;
                break;
            default:
                break;
        }
    }
    data->point.x = x;
    data->point.y = y;
    data->state = s_touch_now.pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

bool touch_enqueue(int16_t x, int16_t y, bool pressed) {
    TouchStep st{x, y, static_cast<uint8_t>(pressed ? 1 : 0)};
    return s_touch_q && xQueueSend(s_touch_q, &st, 0) == pdTRUE;
}

// Acks a touch verb only once the indev has consumed what it queued, plus a
// beat for the click handler of the last read. A tap takes several LVGL read
// cycles (many more while the UI task is busy rebuilding a page), so an ack at
// enqueue time let the host's next verb - a page change - run first and the
// click then landed on the new page's softkey.
void touch_wait_drained() {
    for (int i = 0; s_touch_q && i < 200 && uxQueueMessagesWaiting(s_touch_q) > 0; ++i) {
        vTaskDelay(pdMS_TO_TICKS(5));
    }
    vTaskDelay(pdMS_TO_TICKS(50));
}

// ---------------------------------------------------------------------------
// UI-task mailbox: verbs that touch LVGL are served by wavex_console_poll().
// One slot; a second request while one is in flight is answered ERR busy
// rather than queued, so the host always knows which reply is whose.
// ---------------------------------------------------------------------------
enum class ReqState : uint8_t { Idle, Pending, Done };
struct UiRequest {
    int32_t seq = 0;
    char verb[kMaxVerbBytes] = {};
    char args[160] = {};
};
std::atomic<ReqState> s_req_state{ReqState::Idle};
UiRequest s_req;
// Common navigation/softkey fields plus the full Voice state can
// exceed 640 bytes, and the cursor/transport keys add ~50. Keep this mailbox
// static, outside the UI task stack.
char s_reply[1280];
std::atomic<uint32_t> s_reply_dropped{0};

#if WAVEX_UI_LATENCY_PROFILE_ENABLED
// UI-domain counters: no logging/allocation in display callbacks. Count only
// refreshes which submit pixels; idle timer opportunities are separate.
struct RenderStats {
    int64_t started_us = 0, refresh_us = 0;
    uint64_t pixels = 0, time_us = 0;
    uint32_t runs = 0, frames = 0, full = 0, flushes = 0;
    uint32_t frame_pixels = 0, peak_pixels = 0, peak_us = 0;
    uint64_t transition_us = 0;
    uint32_t transitions = 0, transition_peak_us = 0;
} s_render;

void render_event(lv_event_t* event) {
    switch (lv_event_get_code(event)) {
        case LV_EVENT_REFR_START:
            s_render.frame_pixels = 0;
            s_render.refresh_us = esp_timer_get_time();
            break;
        case LV_EVENT_FLUSH_START: {
            ++s_render.flushes;
            const auto* area = static_cast<const lv_area_t*>(lv_event_get_param(event));
            if (area)
                s_render.frame_pixels += lv_area_get_size(area);
            break;
        }
        case LV_EVENT_REFR_READY: {
            ++s_render.runs;
            if (!s_render.frame_pixels || !s_render.refresh_us)
                break;
            const uint32_t elapsed = esp_timer_get_time() - s_render.refresh_us;
            auto* display = static_cast<lv_display_t*>(lv_event_get_target(event));
            const uint32_t screen_pixels = lv_display_get_horizontal_resolution(display) *
                                           lv_display_get_vertical_resolution(display);
            ++s_render.frames;
            if (s_render.frame_pixels >= screen_pixels)
                ++s_render.full;
            s_render.pixels += s_render.frame_pixels;
            s_render.time_us += elapsed;
            if (s_render.frame_pixels > s_render.peak_pixels)
                s_render.peak_pixels = s_render.frame_pixels;
            if (elapsed > s_render.peak_us)
                s_render.peak_us = elapsed;
            if (wavex_ui::page_transition_started_us) {
                const uint32_t transition =
                    esp_timer_get_time() - wavex_ui::page_transition_started_us;
                wavex_ui::page_transition_started_us = 0;
                ++s_render.transitions;
                s_render.transition_us += transition;
                s_render.transition_peak_us = std::max(s_render.transition_peak_us, transition);
            }
            break;
        }
        default:
            break;
    }
}
#endif

// ---------------------------------------------------------------------------
// Console-task verbs
// ---------------------------------------------------------------------------

// Applies a "LOG" command. Two level stores exist on the ESP32 and BOTH gate
// WAVEX_LOGx output: the shared module table and IDF's per-tag level
// (default INFO). A module hit therefore also mirrors into
// esp_log_level_set("WAVEX-<MODULE>", ...); an unmatched name is applied as
// a verbatim IDF tag (UI_NAVIGATOR, packet_router, ...), which is how the
// 400+ plain ESP_LOGx call sites are tuned. Replies go to the console so
// wavex_log.py can tail them from the logger's file.
bool handle_log_command(const char* cmd) {
    using namespace WaveX::Log;

    if (cmd[0] == '?' && cmd[1] == '\0') {
        for (size_t m = 0; m < kModuleCount; ++m) {
            printf("WAVEX-LOG: %s=%s\n",
                   kModuleNames[m],
                   kLevelNames[GetLevel(static_cast<Module>(m))]);
        }
        return true;
    }

    char name[32];
    char lvl_tok[8];
    const char* p = cmd;
    NextWord(&p, name, sizeof(name));
    NextWord(&p, lvl_tok, sizeof(lvl_tok));

    const int level = ParseLevelToken(lvl_tok);
    if (name[0] == '\0' || level < 0) {
        printf(
            "WAVEX-LOG: bad command '%s' - usage: WAVEX-LOG "
            "<MODULE|tag|*> <OFF|ERROR|WARN|INFO|DEBUG|TRACE|0-5>\n",
            cmd);
        return false;
    }
    const auto esp_level = static_cast<esp_log_level_t>(level);

    if (name[0] == '*' && name[1] == '\0') {
        SetAllLevels(static_cast<uint8_t>(level));
        esp_log_level_set("*", esp_level);
        printf("WAVEX-LOG: *=%s\n", kLevelNames[level]);
        return true;
    }
    if (SetLevelByName(name, static_cast<uint8_t>(level))) {
        char tag[40] = "WAVEX-";
        snprintf(tag + 6, sizeof(tag) - 6, "%s", name);
        esp_log_level_set(tag, esp_level);
        printf("WAVEX-LOG: %s=%s\n", tag + 6, kLevelNames[level]);
        return true;
    }
    // NextWord upper-cased the name; IDF tags are case-sensitive, so take
    // the tag verbatim from the original command instead.
    char raw[32];
    size_t n = 0;
    const char* q = cmd;
    while (*q == ' ')
        ++q;
    while (q[n] && q[n] != ' ' && n + 1 < sizeof(raw)) {
        raw[n] = q[n];
        ++n;
    }
    raw[n] = '\0';
    esp_log_level_set(raw, esp_level);
    printf("WAVEX-LOG: tag %s=%s\n", raw, kLevelNames[level]);
    return true;
}

bool post_input(wavex_ui::InputType type, uint8_t source, int16_t delta) {
    wavex_ui::InputEvent evt{};
    evt.type = type;
    evt.source_id = source;
    evt.delta = delta;
    evt.timestamp_ms = static_cast<uint32_t>(esp_timer_get_time() / 1000);
    return wavex_ui::InputDispatcher::instance().post(evt);
}

bool write_console_line(const char* text) {
#if CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG
    // Console-task only. Enqueue a complete line through the installed driver:
    // the VFS printf path can silently discard individual bytes on TX timeout.
    // Keep stdout writers out until this one bounded enqueue finishes. No UI
    // lock is held here. Replies and screenshots share this checked path.
    char line[sizeof(s_reply) + 2];
    const size_t len = std::strlen(text);
    if (len >= sizeof(s_reply)) {
        return false;
    }
    line[0] = '\n';  // Delimit from an incomplete asynchronous log chunk.
    std::memcpy(line + 1, text, len);
    line[len + 1] = '\n';
    flockfile(stdout);
    fflush(stdout);
    const int sent = usb_serial_jtag_write_bytes(line, len + 2, pdMS_TO_TICKS(100));
    funlockfile(stdout);
    return sent == static_cast<int>(len + 2);
#else
    return printf("%s\n", text) >= 0;
#endif
}

void write_reply(const char* reply) {
    if (!write_console_line(reply))
        s_reply_dropped.fetch_add(1, std::memory_order_relaxed);
}

void reply_ok(int32_t seq) {
    char out[64];
    FormatOk(seq, out, sizeof(out));
    write_reply(out);
}

void reply_err(int32_t seq, const char* reason) {
    char out[96];
    FormatErr(seq, reason, out, sizeof(out));
    write_reply(out);
}

// Hands a verb to the UI task and waits for its reply. The console task is
// dedicated, so blocking it here costs nothing; the bound keeps a wedged UI
// from silencing the console forever.
void run_on_ui_task(const Command& c) {
    // A request that timed out finishes later as Done with nobody waiting;
    // discard that stale reply so the slot frees. Only Pending is busy.
    ReqState done = ReqState::Done;
    s_req_state.compare_exchange_strong(done, ReqState::Idle, std::memory_order_acq_rel);
    if (s_req_state.load(std::memory_order_acquire) != ReqState::Idle) {
        reply_err(c.seq, "busy");
        return;
    }
    if (strlen(c.args) >= sizeof(s_req.args)) {
        reply_err(c.seq, "args too long");
        return;
    }
    // Fill the slot before publishing it: this task is the only writer, and
    // the release-store below is what makes the fields visible to the UI task.
    s_req.seq = c.seq;
    snprintf(s_req.verb, sizeof(s_req.verb), "%s", c.verb);
    snprintf(s_req.args, sizeof(s_req.args), "%s", c.args);
    s_req_state.store(ReqState::Pending, std::memory_order_release);
    // The UI task polls every ~32 ms; a page's consoleCommand may itself
    // start work (a directory listing) but replies before it completes.
    for (int waited = 0; waited < 3000; waited += 5) {
        if (s_req_state.load(std::memory_order_acquire) == ReqState::Done) {
            write_reply(s_reply);
            s_req_state.store(ReqState::Idle, std::memory_order_release);
            return;
        }
        vTaskDelay(pdMS_TO_TICKS(5));
    }
    // Give up on the reply but leave the slot to the UI task: it will still
    // write s_reply and flip to Done, and the next request discards it.
    // Reporting a timeout is the honest answer here.
    reply_err(c.seq, "timeout");
}

void dispatch(const Command& c) {
    const int32_t seq = c.seq;
    const char* p = c.args;

    if (c.legacy) {
        // Seq-less lines from the human-driven scripts keep their legacy
        // replies. Unknown legacy verbs are ignored, as they always were.
        if (!strcmp(c.verb, "LOG")) {
            handle_log_command(c.args);
        } else if (!strcmp(c.verb, "SCREENSHOT")) {
            wavex_screenshot_request();
        }
        return;
    }
    if (c.verb[0] == '\0') {
        reply_err(seq, "syntax");
        return;
    }

    if (!strcmp(c.verb, "PING")) {
        reply_ok(seq);
    } else if (!strcmp(c.verb, "LOG")) {
        if (handle_log_command(c.args)) {
            reply_ok(seq);
        } else {
            reply_err(seq, "badlog");
        }
    } else if (!strcmp(c.verb, "SCREENSHOT")) {
        if (wavex_screenshot_request()) {
            reply_ok(seq);
        } else {
            reply_err(seq, "busy");
        }
    } else if (!strcmp(c.verb, "KEY")) {
        // KEY <name> [PRESS|RELEASE|TAP]: any panel key by its panelKeyName()
        // (SOFT3, SAMPLE, TRACK_NEXT, PAD16 ...), plus the old SELECT/ENC
        // spellings. Posted exactly as the keypad task posts a matrix key, so
        // the dispatcher's key semantics are what gets exercised.
        char name[16], action[16];
        NextWord(&p, name, sizeof(name));
        if (!NextWord(&p, action, sizeof(action))) {
            snprintf(action, sizeof(action), "TAP");
        }
        const wavex_ui::PanelKey key = wavex_ui::panelKeyFromName(name);
        if (key == wavex_ui::PanelKey::None) {
            reply_err(seq, "badkey");
            return;
        }
        const auto id = static_cast<uint8_t>(key);
        bool ok = true;
        if (!strcmp(action, "PRESS") || !strcmp(action, "TAP")) {
            ok = post_input(wavex_ui::InputType::KeyPress, id, 0) && ok;
        }
        if (!strcmp(action, "RELEASE") || !strcmp(action, "TAP")) {
            ok = post_input(wavex_ui::InputType::KeyRelease, id, 0) && ok;
        }
        if (strcmp(action, "PRESS") && strcmp(action, "RELEASE") && strcmp(action, "TAP")) {
            reply_err(seq, "badaction");
            return;
        }
        ok ? reply_ok(seq) : reply_err(seq, "queuefull");
    } else if (!strcmp(c.verb, "ENC") || !strcmp(c.verb, "POT")) {
        // ENC <delta> / POT <delta>: one event carrying the magnitude, the
        // direction in the type - exactly what the UI task's poll posts.
        long delta = 0;
        if (!NextInt(&p, &delta) || delta == 0) {
            reply_err(seq, "baddelta");
            return;
        }
        const bool enc = !strcmp(c.verb, "ENC");
        const wavex_ui::InputType type =
            delta > 0 ? (enc ? wavex_ui::InputType::EncoderRight : wavex_ui::InputType::EncoderUp)
                      : (enc ? wavex_ui::InputType::EncoderLeft : wavex_ui::InputType::EncoderDown);
        const int16_t mag = static_cast<int16_t>(delta > 0 ? delta : -delta);
        post_input(type, 0, mag) ? reply_ok(seq) : reply_err(seq, "queuefull");
    } else if (!strcmp(c.verb, "TAP")) {
        // TAP <x> <y>: press-hold-release through the synthetic indev.
        long x, y;
        if (!NextInt(&p, &x) || !NextInt(&p, &y)) {
            reply_err(seq, "badxy");
            return;
        }
        bool ok = true;
        for (int i = 0; i < kTapHoldReads; ++i) {
            ok = touch_enqueue(static_cast<int16_t>(x), static_cast<int16_t>(y), true) && ok;
        }
        ok = touch_enqueue(static_cast<int16_t>(x), static_cast<int16_t>(y), false) && ok;
        if (ok)
            touch_wait_drained();
        ok ? reply_ok(seq) : reply_err(seq, "queuefull");
    } else if (!strcmp(c.verb, "TOUCH")) {
        // TOUCH <DOWN|MOVE|UP> <x> <y>: individual pointer transitions.
        char what[8];
        long x, y;
        NextWord(&p, what, sizeof(what));
        if (!NextInt(&p, &x) || !NextInt(&p, &y)) {
            reply_err(seq, "badxy");
            return;
        }
        bool pressed;
        if (!strcmp(what, "DOWN") || !strcmp(what, "MOVE")) {
            pressed = true;
        } else if (!strcmp(what, "UP")) {
            pressed = false;
        } else {
            reply_err(seq, "badtouch");
            return;
        }
        touch_enqueue(static_cast<int16_t>(x), static_cast<int16_t>(y), pressed)
            ? reply_ok(seq)
            : reply_err(seq, "queuefull");
    } else if (!strcmp(c.verb, "MIDICC") || !strcmp(c.verb, "MIDIPRESSURE")) {
        const bool pressure = !strcmp(c.verb, "MIDIPRESSURE");
        long channel, cc = 0, value;
        if (!NextInt(&p, &channel) || (!pressure && !NextInt(&p, &cc)) || !NextInt(&p, &value) ||
            channel < 1 || channel > 16 || cc < 0 || cc > 127 || value < 0 || value > 127 ||
            *detail::SkipSpaces(p)) {
            reply_err(seq, "badarg");
            return;
        }
        WaveX::Midi::StreamParser parser;
        WaveX::Midi::Event event;
        parser.Feed(static_cast<uint8_t>((pressure ? 0xD0 : 0xB0) | (channel - 1)), event);
        if (!pressure)
            parser.Feed(static_cast<uint8_t>(cc), event);
        if (parser.Feed(static_cast<uint8_t>(value), event))
            midi_forward_event(event);
        reply_ok(seq);
    } else if (!strcmp(c.verb, "MIDIPROGRAM")) {
        long channel, program;
        if (!NextInt(&p, &channel) || !NextInt(&p, &program) || channel < 1 || channel > 16 ||
            program < 0 || program > 127 || *detail::SkipSpaces(p)) {
            reply_err(seq, "badarg");
            return;
        }
        // Exercise the same parser/forwarder as DIN and USB, without claiming
        // electrical MIDI coverage. The acknowledgement is injection only.
        WaveX::Midi::StreamParser parser;
        WaveX::Midi::Event event;
        parser.Feed(static_cast<uint8_t>(0xC0 | (channel - 1)), event);
        if (parser.Feed(static_cast<uint8_t>(program), event))
            midi_forward_event(event);
        reply_ok(seq);
    } else if (!strcmp(c.verb, "LINK")) {
        // LINK: cumulative inter-MCU receive health since boot (UART builds).
        // `fifoovf` counts hardware-FIFO overflows: bytes the driver never saw,
        // so a frame in flight was lost. A test reads it before and after a flow
        // to prove the link stayed clean.
#if !WAVEX_SPI_LINK_ENABLED
        // LINK DROP <msg type> <count>: discard the next <count> received frames of that
        // type before dispatch (count 0 cancels), to prove a requester recovers from a
        // lost reply.
        if (*p) {
            char word[8]{};
            long type, count;
            NextWord(&p, word, sizeof(word));
            if (strcmp(word, "DROP") || !NextInt(&p, &type) || !NextInt(&p, &count) || type < 1 ||
                type > 255 || count < 0 || count > 255 || *detail::SkipSpaces(p)) {
                reply_err(seq, "badarg");
                return;
            }
            const uint8_t armed =
                uart_link_debug_drop(static_cast<uint8_t>(type), static_cast<uint8_t>(count));
            char out[64];
            size_t len = FormatOk(seq, out, sizeof(out));
            AppendKvInt(out, sizeof(out), len, "armed", armed);
            write_reply(out);
            return;
        }
        uart_link_stats_snapshot_t s;
        uart_link_get_stats(&s);
        char out[320];
        size_t len = FormatOk(seq, out, sizeof(out));
        len = AppendKvInt(out, sizeof(out), len, "rx", s.packets_received);
        len = AppendKvInt(out, sizeof(out), len, "tx", s.packets_sent);
        len = AppendKvInt(out, sizeof(out), len, "fifoovf", s.fifo_overflows);
        len = AppendKvInt(out, sizeof(out), len, "ringfull", s.ring_full);
        len = AppendKvInt(out, sizeof(out), len, "crc", s.crc_errors);
        len = AppendKvInt(out, sizeof(out), len, "sync", s.sync_errors);
        len = AppendKvInt(out, sizeof(out), len, "seqdrop", s.seq_drops);
        len = AppendKvInt(out, sizeof(out), len, "resync", s.seq_resyncs);
        len = AppendKvInt(out, sizeof(out), len, "queueovf", s.queue_overflows);
        len = AppendKvInt(out, sizeof(out), len, "framing", s.framing_errors);
        len = AppendKvInt(out, sizeof(out), len, "parity", s.parity_errors);
        len = AppendKvInt(out, sizeof(out), len, "breaks", s.breaks);
        // Sends the link refused (logged at most once a second) and MIDI
        // events/clock dropped because of them.
        len = AppendKvInt(out, sizeof(out), len, "sendfail", inter_mcu_send_failures());
        AppendKvInt(out, sizeof(out), len, "mididrop", midi_forward_dropped());
        write_reply(out);
#else
        reply_err(seq, "nolink");
#endif
    } else if (!strcmp(c.verb, "MIDIOUT")) {
        uint8_t accepted = 0;
        if (*p) {
            char port[8]{}, event[12]{};
            NextWord(&p, port, sizeof(port));
            NextWord(&p, event, sizeof(event));
            const uint8_t mask = !strcmp(port, "DIN")    ? wavex_midi::kDin
                                 : !strcmp(port, "USB")  ? wavex_midi::kUsb
                                 : !strcmp(port, "BOTH") ? wavex_midi::kBoth
                                                         : 0;
            const uint8_t kind = !strcmp(event, "CLOCK")      ? WaveX::Protocol::MIDI_CLK_TICK
                                 : !strcmp(event, "START")    ? WaveX::Protocol::MIDI_CLK_START
                                 : !strcmp(event, "CONTINUE") ? WaveX::Protocol::MIDI_CLK_CONTINUE
                                 : !strcmp(event, "STOP")     ? WaveX::Protocol::MIDI_CLK_STOP
                                 : !strcmp(event, "SPP")      ? WaveX::Protocol::MIDI_CLK_SPP
                                                              : 255;
            long spp = 0;
            if (!mask || kind == 255 ||
                (kind == WaveX::Protocol::MIDI_CLK_SPP &&
                 (!NextInt(&p, &spp) || spp < 0 || spp > 16383)) ||
                *detail::SkipSpaces(p)) {
                reply_err(seq, "badarg");
                return;
            }
            accepted = wavex_midi::SendClock({kind, 0, static_cast<uint16_t>(spp)}, mask);
        }
        char out[512];
        size_t len = FormatOk(seq, out, sizeof(out));
        len = AppendKvInt(out, sizeof(out), len, "accepted", accepted);
        for (auto port: {wavex_midi::Port::Din, wavex_midi::Port::Usb}) {
            const auto state = wavex_midi::Status(port);
            char value[128];
            snprintf(value,
                     sizeof(value),
                     "%u,%u,%lu,%lu,%lu,%lu,%lu",
                     state.ready,
                     state.pending,
                     static_cast<unsigned long>(state.accepted),
                     static_cast<unsigned long>(state.sent),
                     static_cast<unsigned long>(state.dropped),
                     static_cast<unsigned long>(state.expired),
                     static_cast<unsigned long>(state.failed));
            len = AppendKv(
                out, sizeof(out), len, port == wavex_midi::Port::Din ? "din" : "usb", value);
        }
        write_reply(out);
    } else if (!strcmp(c.verb, "STATE") || !strcmp(c.verb, "PAGE") || !strcmp(c.verb, "TRACK") ||
               !strcmp(c.verb, "HOME") || !strcmp(c.verb, "MODE") || !strcmp(c.verb, "LEDS") ||
               !strcmp(c.verb, "PANEL") || !strcmp(c.verb, "VOICE") || !strcmp(c.verb, "SESSION")
#if WAVEX_UI_LATENCY_PROFILE_ENABLED
               || !strcmp(c.verb, "RENDER") || !strcmp(c.verb, "SCANOUT")
#endif
    ) {
        run_on_ui_task(c);
    } else {
        reply_err(seq, "unknown");
    }
}

void console_task(void*) {
    uint8_t buf[64];
    LineReader reader;
    for (;;) {
#if CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG
        const int n = usb_serial_jtag_read_bytes(buf, sizeof(buf), pdMS_TO_TICKS(100));
#else
        const int n = uart_read_bytes(kUart, buf, sizeof(buf), pdMS_TO_TICKS(100));
#endif
        for (int i = 0; i < n; i++) {
            if (reader.Feed(static_cast<char>(buf[i]))) {
                Command c;
                if (ParseCommand(reader.Line(), c)) {
                    dispatch(c);
                }
                reader.Release();
            }
        }
        wavex_screenshot_service(write_console_line);
    }
}

// ---------------------------------------------------------------------------
// UI-task verbs (wavex_console_poll, under the LVGL lock)
// ---------------------------------------------------------------------------

const char* binding_state_name(uint8_t state) {
    switch (state) {
        case WaveX::Protocol::TRACK_BINDING_EMPTY:
            return "empty";
        case WaveX::Protocol::TRACK_BINDING_SAMPLE:
            return "sample";
        case WaveX::Protocol::TRACK_BINDING_PATCH:
            return "instrument";
        case WaveX::Protocol::TRACK_BINDING_LOADING:
            return "loading";
        default:
            return "?";
    }
}

size_t append_track_state(char* out, size_t cap, size_t len, uint8_t track) {
    len = AppendKvInt(out, cap, len, "track", track);
    WaveX::Protocol::TrackBindingMessage b;
    if (inter_mcu_get_track_binding(track, &b)) {
        len = AppendKv(out, cap, len, "tstate", binding_state_name(b.state));
        len = AppendKvInt(out, cap, len, "tid", b.sample_id);
        len = AppendKvText(out, cap, len, "tname", b.name);
    } else {
        len = AppendKv(out, cap, len, "tstate", "unknown");
    }
    return len;
}

void serve_state(int32_t seq) {
    auto& nav = wavex_ui::UINavigator::instance();
    auto page = nav.active();
    size_t len = FormatOk(seq, s_reply, sizeof(s_reply));
    len = AppendKvText(s_reply, sizeof(s_reply), len, "page", page ? page->name() : "-");
    len = AppendKvInt(s_reply, sizeof(s_reply), len, "depth", static_cast<long>(nav.depth()));
    len = AppendKvInt(s_reply,
                      sizeof(s_reply),
                      len,
                      "reply_dropped",
                      s_reply_dropped.load(std::memory_order_relaxed));
    len = AppendKvInt(s_reply, sizeof(s_reply), len, "shift", nav.isShifted() ? 1 : 0);
    len = AppendKvInt(s_reply, sizeof(s_reply), len, "lockevictions", nav.lockEvictions());
    len = AppendKvInt(s_reply, sizeof(s_reply), len, "memlow", nav.sampleMemoryLow() ? 1 : 0);
    wavex_sample_mem_summary_t mem{};
    if (inter_mcu_get_sample_mem_summary(&mem)) {
        len = AppendKvInt(s_reply, sizeof(s_reply), len, "memtotal", mem.total_bytes);
        len = AppendKvInt(s_reply, sizeof(s_reply), len, "memfree", mem.free_bytes);
        len = AppendKvInt(s_reply, sizeof(s_reply), len, "memlargest", mem.largest_free_bytes);
        len = AppendKvInt(s_reply, sizeof(s_reply), len, "memretired", mem.retired_bytes);
    }
    WaveX::Protocol::DiagPushMessage diag;
    if (inter_mcu_get_diag_push(&diag, 1500)) {
        len = AppendKvInt(s_reply, sizeof(s_reply), len, "midinotes", diag.midi_notes);
        len = AppendKvInt(s_reply, sizeof(s_reply), len, "midiccs", diag.midi_ccs);
        len = AppendKvInt(s_reply, sizeof(s_reply), len, "midiclocks", diag.midi_clock_ticks);
    }
    // "Home" on the main menu, where no mode is open and every mode LED is off.
    len = AppendKv(s_reply,
                   sizeof(s_reply),
                   len,
                   "mode",
                   nav.isHome() ? "Home" : wavex_ui::modeName(nav.activeMode()));
    // The header's Home and Back icons and the Track chip (the Track picker's touch route):
    // centres a host can TAP through the real touch path. The chip is reported only while
    // the header shows it.
    const auto& chips = nav.cursorChips();
    for (const auto& icon: {std::pair<const char*, lv_obj_t*>{"homexy", nav.homeChip()},
                            std::pair<const char*, lv_obj_t*>{"backxy", nav.backChip()},
                            std::pair<const char*, lv_obj_t*>{
                                "trackxy", chips.visible(0) ? chips.trackChip() : nullptr}}) {
        if (!icon.second)
            continue;
        lv_obj_update_layout(icon.second);
        lv_area_t a;
        lv_obj_get_coords(icon.second, &a);
        char v[24];
        snprintf(v,
                 sizeof(v),
                 "%ld,%ld",
                 static_cast<long>((a.x1 + a.x2) / 2),
                 static_cast<long>((a.y1 + a.y2) / 2));
        len = AppendKv(s_reply, sizeof(s_reply), len, icon.first, v);
    }
    len = AppendKvInt(s_reply, sizeof(s_reply), len, "edit", nav.editAvailable() ? 1 : 0);
    len = AppendKv(s_reply,
                   sizeof(s_reply),
                   len,
                   "lastkey",
                   wavex_ui::panelKeyName(wavex_ui::InputDispatcher::instance().lastKey()));
    len = append_track_state(s_reply, sizeof(s_reply), len, wavex_ui::getCurrentTrack());
    // The global cursor (1-based Pool slots, 0 = none) and the transport the
    // PLAY_STOP key toggles, readable from any page.
    {
        const auto& cursor_preset = wavex_ui::getCurrentPreset();
        const auto& cursor_voice = wavex_ui::getCurrentVoice();
        WaveX::Protocol::SeqPlayheadMessage head;
        len = AppendKvInt(s_reply,
                          sizeof(s_reply),
                          len,
                          "cpreset",
                          cursor_preset.valid() ? cursor_preset.slot + 1 : 0);
        len = AppendKvInt(s_reply,
                          sizeof(s_reply),
                          len,
                          "cvoice",
                          cursor_voice.valid() ? cursor_voice.slot + 1 : 0);
        len = AppendKvInt(
            s_reply,
            sizeof(s_reply),
            len,
            "transport",
            inter_mcu_backend_link_alive() && inter_mcu_get_seq_playhead(&head) && head.playing == 1
                ? 1
                : 0);
    }
    const auto leds = wavex_panel::ReadStatus();
    len = AppendKv(s_reply, sizeof(s_reply), len, "leddriver", wavex_panel::BackendName());
    len = AppendKvInt(s_reply, sizeof(s_reply), len, "ledready", leds.ready && leds.applied);
    len = AppendKvInt(s_reply, sizeof(s_reply), len, "ledblank", leds.frame.blanked);
    // Global REC (Stage 7b): the armed record mode and its LED, readable from any page.
    len = AppendKvInt(s_reply,
                      sizeof(s_reply),
                      len,
                      "recarmed",
                      inter_mcu_backend_link_alive() && wavex_ui::recordArmed() ? 1 : 0);
    len = AppendKvInt(s_reply,
                      sizeof(s_reply),
                      len,
                      "ledrec",
                      leds.frame.levels[static_cast<size_t>(wavex_ui::PanelLed::Rec)] ? 1 : 0);

    // The softkey row as the bar shows it now (shifted or not), with each
    // button's centre so a host can TAP it through the real touch path.
    if (auto* bar = nav.softkeyBar()) {
        for (int i = 0; i < wavex_ui::NUM_SOFTKEYS; ++i) {
            const auto& k = bar->key(i);
            char key[8];
            snprintf(key, sizeof(key), "sk%d", i);
            len = AppendKvText(
                s_reply, sizeof(s_reply), len, key, k.label.empty() ? "-" : k.label.c_str());
            if (!k.label.empty()) {
                char en[10];
                snprintf(en, sizeof(en), "sk%den", i);
                len = AppendKvInt(s_reply, sizeof(s_reply), len, en, k.enabled ? 1 : 0);
                int32_t x, y;
                if (bar->buttonCenter(i, &x, &y)) {
                    char xy[10], v[24];
                    snprintf(xy, sizeof(xy), "sk%dxy", i);
                    snprintf(v, sizeof(v), "%ld,%ld", static_cast<long>(x), static_cast<long>(y));
                    len = AppendKv(s_reply, sizeof(s_reply), len, xy, v);
                }
            }
        }
    }
    len = AppendKvInt(s_reply,
                      sizeof(s_reply),
                      len,
                      "dropped",
                      static_cast<long>(wavex_ui::InputDispatcher::instance().droppedEvents()));
    if (page) {
        len = page->consoleState(s_reply, sizeof(s_reply), len);
    }
    if (len >= sizeof(s_reply) - 1)
        FormatErr(seq, "state_overflow", s_reply, sizeof(s_reply));
}

void serve_request() {
    const int32_t seq = s_req.seq;
    if (!strcmp(s_req.verb, "STATE")) {
        serve_state(seq);
#if WAVEX_UI_LATENCY_PROFILE_ENABLED
    } else if (!strcmp(s_req.verb, "SCANOUT")) {
        unsigned w = 0;
        const size_t len = FormatOk(seq, s_reply, sizeof(s_reply));
        if (sscanf(s_req.args, "TILES %u", &w) == 1 && w >= 1 && w <= 64) {
            lv_display_set_tile_cnt(lv_display_get_default(), w);
        } else if (!strcmp(s_req.args, "VERIFY")) {
            snprintf(s_reply + len,
                     sizeof(s_reply) - len,
                     " mismatches=%lu",
                     static_cast<unsigned long>(wavex_ui::scanoutMismatchCount()));
        } else {
            FormatErr(seq, "badarg", s_reply, sizeof(s_reply));
        }
    } else if (!strcmp(s_req.verb, "RENDER")) {
        if (!strcmp(s_req.args, "RESET")) {
            s_render = RenderStats{};
            wavex_ui::resetScanoutMetrics();
            wavex_ui::page_transition_started_us = 0;
            s_render.started_us = esp_timer_get_time();
        } else if (s_req.args[0]) {
            FormatErr(seq, "badarg", s_reply, sizeof(s_reply));
            return;
        }
        const size_t len = FormatOk(seq, s_reply, sizeof(s_reply));
        snprintf(s_reply + len,
                 sizeof(s_reply) - len,
                 " elapsed=%lld runs=%lu frames=%lu full=%lu pixels=%llu time=%llu"
                 " peak_pixels=%lu peak_us=%lu flushes=%lu internal=%zu psram=%zu"
                 " psram_largest=%zu ui_stack=%u",
                 static_cast<long long>(esp_timer_get_time() - s_render.started_us),
                 static_cast<unsigned long>(s_render.runs),
                 static_cast<unsigned long>(s_render.frames),
                 static_cast<unsigned long>(s_render.full),
                 static_cast<unsigned long long>(s_render.pixels),
                 static_cast<unsigned long long>(s_render.time_us),
                 static_cast<unsigned long>(s_render.peak_pixels),
                 static_cast<unsigned long>(s_render.peak_us),
                 static_cast<unsigned long>(s_render.flushes),
                 heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                 heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
                 heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM),
                 static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)));
        const auto scan = wavex_ui::scanoutMetrics();
        const size_t used = strlen(s_reply);
        snprintf(s_reply + used,
                 sizeof(s_reply) - used,
                 " scan_frames=%lu rotate_us=%llu repair_us=%llu present_us=%llu"
                 " rotated_pixels=%llu repaired_pixels=%llu"
                 " transitions=%lu transition_us=%llu transition_peak_us=%lu",
                 static_cast<unsigned long>(scan.frames),
                 static_cast<unsigned long long>(scan.rotate_us),
                 static_cast<unsigned long long>(scan.repair_us),
                 static_cast<unsigned long long>(scan.present_us),
                 static_cast<unsigned long long>(scan.rotated_pixels),
                 static_cast<unsigned long long>(scan.repaired_pixels),
                 static_cast<unsigned long>(s_render.transitions),
                 static_cast<unsigned long long>(s_render.transition_us),
                 static_cast<unsigned long>(s_render.transition_peak_us));
#endif
    } else if (!strcmp(s_req.verb, "PANEL")) {
        if (s_req.args[0]) {
            FormatErr(seq, "badarg", s_reply, sizeof(s_reply));
            return;
        }
        const auto state = wavex_panel::ReadPots();
        size_t len = FormatOk(seq, s_reply, sizeof(s_reply));
        len = AppendKvInt(s_reply, sizeof(s_reply), len, "adc", state.adc_ready);
        len = AppendKvInt(s_reply, sizeof(s_reply), len, "scans", state.scans);
        len = AppendKvInt(s_reply, sizeof(s_reply), len, "errors", state.errors);
        len = AppendKvInt(s_reply, sizeof(s_reply), len, "calstage", static_cast<int>(state.stage));
        len = AppendKvInt(s_reply, sizeof(s_reply), len, "calresult", state.last_result);
        // Panel worker load: permille of the last 1 s window, worst pass and
        // worst pot service in microseconds since boot (wall time, an upper bound).
        const auto worker = wavex_panel::ReadStatus();
        len = AppendKvInt(s_reply, sizeof(s_reply), len, "load", worker.load_permille);
        len = AppendKvInt(s_reply, sizeof(s_reply), len, "maxpass", worker.max_pass_us);
        len = AppendKvInt(s_reply, sizeof(s_reply), len, "maxpots", worker.max_pots_us);
        for (size_t i = 0; i < 4; ++i) {
            char key[12], value[64];
            std::snprintf(key, sizeof(key), "pot%u", static_cast<unsigned>(i));
            std::snprintf(value,
                          sizeof(value),
                          "%u,%u,%u,%u,%u",
                          state.wipers[i][0],
                          state.wipers[i][1],
                          state.readings[i].angle,
                          state.readings[i].valid,
                          state.calibration[i].enabled);
            len = AppendKv(s_reply, sizeof(s_reply), len, key, value);
        }
    } else if (!strcmp(s_req.verb, "LEDS")) {
        if (!strcmp(s_req.args, "WALK"))
            wavex_ui::PanelLedWalk();
        else if (!strcmp(s_req.args, "ALL"))
            wavex_ui::PanelLedAll();
        else if (!strcmp(s_req.args, "OFF"))
            wavex_ui::PanelLedTestOff();
        else if (s_req.args[0]) {
            FormatErr(seq, "badarg", s_reply, sizeof(s_reply));
            return;
        }
        const auto leds = wavex_panel::ReadStatus();
        size_t len = FormatOk(seq, s_reply, sizeof(s_reply));
        len = AppendKv(s_reply, sizeof(s_reply), len, "driver", wavex_panel::BackendName());
        len = AppendKvInt(s_reply, sizeof(s_reply), len, "ready", leds.ready && leds.applied);
        len = AppendKvInt(s_reply, sizeof(s_reply), len, "blank", leds.frame.blanked);
        len = AppendKvInt(s_reply, sizeof(s_reply), len, "test", wavex_ui::PanelLedTestChannel());
        len = AppendKvInt(s_reply, sizeof(s_reply), len, "errors", leds.errors);
        len = AppendKvInt(s_reply, sizeof(s_reply), len, "writes", leds.writes);
        // Last successfully transported physical frame, not a hardware readback.
        char levels[WAVEX_LED_CHANNELS * 2 + 1]{};
        constexpr char hex[] = "0123456789abcdef";
        for (size_t i = 0; i < WAVEX_LED_CHANNELS; ++i) {
            const auto value = wavex_ui::PanelLedChannelLevel(leds.frame, i);
            levels[2 * i] = hex[value >> 4];
            levels[2 * i + 1] = hex[value & 15];
        }
        AppendKv(s_reply, sizeof(s_reply), len, "levels", levels);
    } else if (!strcmp(s_req.verb, "TRACK")) {
        // TRACK <n>: select a Track (0-based, as on the wire) and ask the
        // Daisy for its binding, the way the Track -/+ keys do.
        const char* p = s_req.args;
        long n;
        if (!NextInt(&p, &n) || n < 0 || n >= WAVEX_MIX_TRACKS) {
            FormatErr(seq, "badtrack", s_reply, sizeof(s_reply));
        } else {
            wavex_ui::setCurrentTrack(static_cast<uint8_t>(n));
            const esp_err_t req = inter_mcu_request_track_binding(static_cast<uint8_t>(n));
            wavex_ui::UINavigator::instance().refreshSoftkeys();
            size_t len = FormatOk(seq, s_reply, sizeof(s_reply));
            len = AppendKv(s_reply, sizeof(s_reply), len, "req", esp_err_to_name(req));
            append_track_state(s_reply, sizeof(s_reply), len, static_cast<uint8_t>(n));
        }
    } else if (!strcmp(s_req.verb, "VOICE")) {
        // VOICE <n>: what Track n's cached binding names (0-based, as on the wire).
        // The Voice editor messages address a Voice by Pool slot and boot-scoped id,
        // which the Daisy console does not print; a host test reads them here.
        // `vid` 0 means no Voice is bound (or the binding has not arrived yet).
        const char* p = s_req.args;
        long n;
        WaveX::Protocol::TrackBindingMessage b;
        if (!NextInt(&p, &n) || n < 0 || n >= WAVEX_MIX_TRACKS) {
            FormatErr(seq, "badtrack", s_reply, sizeof(s_reply));
        } else if (!inter_mcu_get_track_binding(static_cast<uint8_t>(n), &b)) {
            FormatErr(seq, "unknown", s_reply, sizeof(s_reply));
        } else {
            size_t len = FormatOk(seq, s_reply, sizeof(s_reply));
            len = AppendKvInt(
                s_reply, sizeof(s_reply), len, "vslot", b.voice_id ? b.pool_slot : 0xFF);
            len = AppendKvInt(s_reply, sizeof(s_reply), len, "vid", b.voice_id);
            len = AppendKvInt(s_reply, sizeof(s_reply), len, "pslot", b.preset_slot);
            AppendKvInt(s_reply, sizeof(s_reply), len, "pid", b.preset_id);
        }
    } else if (!strcmp(s_req.verb, "SESSION")) {
        // SESSION: the Daisy boot nonce this frontend last heard in a heartbeat (hex;
        // 0 when none is current). Resident sample edits carry it, and the Daisy
        // drops one without it, so a host test that sends them needs the value.
        char boot[20];
        snprintf(boot,
                 sizeof(boot),
                 "%08lx%08lx",
                 static_cast<unsigned long>(inter_mcu_sample_session().boot >> 32),
                 static_cast<unsigned long>(inter_mcu_sample_session().boot & 0xFFFFFFFFu));
        size_t len = FormatOk(seq, s_reply, sizeof(s_reply));
        AppendKv(s_reply, sizeof(s_reply), len, "boot", boot);
    } else if (!strcmp(s_req.verb, "HOME")) {
        // Boot's screen: the main menu.
        wavex_ui::UINavigator::instance().goHome();
        FormatOk(seq, s_reply, sizeof(s_reply));
    } else if (!strcmp(s_req.verb, "MODE")) {
        // MODE <name> [tab]: open a mode (Sample, Voice, Preset, Sequence, System, Play)
        // at its remembered tab, or at the named tab - the touch-free route to a page
        // when a test does not want to press the mode key and step tabs.
        const char* p = s_req.args;
        char name[16], tab[24];
        NextWord(&p, name, sizeof(name));
        const wavex_ui::UiMode mode = wavex_ui::modeFromName(name);
        if (mode == wavex_ui::UiMode::None) {
            FormatErr(seq, "badmode", s_reply, sizeof(s_reply));
        } else {
            int index = -1;
            if (NextWord(&p, tab, sizeof(tab))) {
                index = wavex_ui::modeTabIndex(mode, tab);
                if (index < 0) {
                    FormatErr(seq, "badtab", s_reply, sizeof(s_reply));
                    return;
                }
            }
            auto& nav = wavex_ui::UINavigator::instance();
            const bool ok = index < 0 ? nav.selectMode(mode, false)
                                      : nav.openModeTab(mode, static_cast<uint8_t>(index));
            if (ok) {
                FormatOk(seq, s_reply, sizeof(s_reply));
            } else {
                FormatErr(seq, "refused", s_reply, sizeof(s_reply));
            }
        }
    } else if (!strcmp(s_req.verb, "PAGE")) {
        auto page = wavex_ui::UINavigator::instance().active();
        char body[256] = {};
        if (page && page->consoleCommand(s_req.args, body, sizeof(body))) {
            size_t len = FormatOk(seq, s_reply, sizeof(s_reply));
            if (body[0]) {
                snprintf(s_reply + len, sizeof(s_reply) - len, " %s", body);
            }
        } else {
            FormatErr(seq, body[0] ? body : "unknown", s_reply, sizeof(s_reply));
        }
    } else {
        FormatErr(seq, "unknown", s_reply, sizeof(s_reply));
    }
}

}  // namespace

void wavex_console_start() {
    static bool started = false;
    if (started) {
        return;
    }
    started = true;

#if CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG
    // One driver owns both directions. Route stdout through its interrupt-driven
    // TX queue as well, so the polled VFS writer cannot race the TX ISR.
    usb_serial_jtag_driver_config_t config = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
    config.tx_buffer_size = 4096;
    config.rx_buffer_size = 1024;
    const esp_err_t err = usb_serial_jtag_driver_install(&config);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "USB console driver failed (%s) - commands disabled", esp_err_to_name(err));
        return;
    }
    usb_serial_jtag_vfs_use_driver();
#else
    // RX-only driver on the console UART. Console TX (logging, printf) does
    // not go through this driver, so output is unaffected.
    if (!uart_is_driver_installed(kUart)) {
        const esp_err_t err = uart_driver_install(kUart, 1024, 0, 0, nullptr, 0);
        if (err != ESP_OK) {
            ESP_LOGW(
                TAG, "uart_driver_install failed (%s) - console disabled", esp_err_to_name(err));
            return;
        }
    }

#endif

    s_touch_q = xQueueCreate(32, sizeof(TouchStep));
    lvgl_port_lock(portMAX_DELAY);
    s_touch_indev = lv_indev_create();
    if (s_touch_indev) {
        lv_indev_set_type(s_touch_indev, LV_INDEV_TYPE_POINTER);
        lv_indev_set_read_cb(s_touch_indev, touch_read_cb);
        lv_indev_set_display(s_touch_indev, lv_display_get_default());
    }
#if WAVEX_UI_LATENCY_PROFILE_ENABLED
    s_render.started_us = esp_timer_get_time();
    lv_display_add_event_cb(lv_display_get_default(), render_event, LV_EVENT_ALL, nullptr);
#endif
    lvgl_port_unlock();

    xTaskCreate(console_task, "console", 6144, nullptr, 3, nullptr);
    ESP_LOGI(TAG, "Debug console armed (WAVEX-DBG <seq> <VERB>; legacy WAVEX-LOG/SCREENSHOT)");
}

void wavex_console_poll() {
    if (s_req_state.load(std::memory_order_acquire) != ReqState::Pending) {
        return;
    }
    lvgl_port_lock(portMAX_DELAY);
    serve_request();
    lvgl_port_unlock();
    s_req_state.store(ReqState::Done, std::memory_order_release);
}

#endif  // WAVEX_DEBUG_HARNESS_ENABLED
