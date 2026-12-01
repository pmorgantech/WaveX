#include "inter_mcu.h"

#include <string.h>

#include "../../shared/config/hardware_config.h"
#include "../../shared/config/link_config.h"
#include "../../shared/spi_protocol/protocol.h"
#include "../../shared/uart_protocol/uart_protocol.h"
#include "comm/listener_slot.h"
#include "comm/note_delivery.h"
#include "comm/rate_limited_log.h"
#include "comm/statistics.h"
#include "comm/task_mutex.h"
#include "midi_settings_store.h"
#if WAVEX_SPI_LINK_ENABLED
#include "links/esp_spi_link.h"
#else
#include "links/esp_uart_link.h"
#endif

#include <atomic>
#include <initializer_list>

#ifdef ESP_PLATFORM
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#else
#include <stdio.h>
#define ESP_LOGI(tag, fmt, ...) printf("[%s] " fmt "\n", tag, ##__VA_ARGS__)
#define ESP_LOGE(tag, fmt, ...) printf("[%s] ERROR: " fmt "\n", tag, ##__VA_ARGS__)
#define ESP_LOGD(tag, fmt, ...) printf("[%s] DEBUG: " fmt "\n", tag, ##__VA_ARGS__)
#endif

namespace {
portMUX_TYPE s_session_lock = portMUX_INITIALIZER_UNLOCKED;
WaveX::Comm::BackendSessionState s_backend_session;
}  // namespace
static void invalidate_backend_snapshots();
WaveX::Comm::SampleSessionSnapshot inter_mcu_sample_session() {
    taskENTER_CRITICAL(&s_session_lock);
    const auto result = s_backend_session.Read(static_cast<uint32_t>(esp_timer_get_time() / 1000),
                                               WAVEX_LINK_STALE_MS);
    taskEXIT_CRITICAL(&s_session_lock);
    return result;
}
void inter_mcu_observe_backend_session(uint64_t boot) {
    taskENTER_CRITICAL(&s_session_lock);
    const auto now = static_cast<uint32_t>(esp_timer_get_time() / 1000);
    const auto before = s_backend_session.Read(now, WAVEX_LINK_STALE_MS);
    s_backend_session.Observe(boot, now, WAVEX_LINK_STALE_MS);
    const auto after = s_backend_session.Read(now, WAVEX_LINK_STALE_MS);
    taskEXIT_CRITICAL(&s_session_lock);
    if (after.boot && before.epoch != after.epoch) {
        invalidate_backend_snapshots();
        inter_mcu_request_track_binding(0xFF);
        inter_mcu_request_sample_meta(0);
        inter_mcu_request_sample_meta_page(0, WaveX::Protocol::MAX_SAMPLE_META_PAGE);
    }
}

static const char* TAG = "InterMCU";

// Selected link state
static bool s_link_initialized = false;
static bool s_link_started = false;

// Statistics tracking (injected dependency)
static StatisticsManager* s_statistics = nullptr;

// Communication state. Read from every public entry point below (called from
// whichever task owns the caller - UI task, comm callbacks) and written from
// init()/deinit(); atomic per docs/esp32p4_coding_guide.md SS9.
static std::atomic<bool> s_initialized{false};

// Cached sample memory diagnostics
static wavex_sample_mem_status_t s_sample_mem_status = {};
static portMUX_TYPE s_sample_mem_lock = portMUX_INITIALIZER_UNLOCKED;
// Pages register these with `this` and clear them in onExit; the link task
// invokes them. ListenerSlot makes the pair swap atomic and makes a clear
// block until any in-flight callback has returned - see listener_slot.h.
static WaveX::Comm::ListenerSlot<wavex_envelope_chunk_cb_t> s_envelope_chunk_listener;
static WaveX::Comm::ListenerSlot<wavex_voice_status_cb_t> s_voice_status_listener;

// Failed sends, logged at most once a second. A down link fails every send
// (each MIDI clock tick, note and poll), and one line per failure floods the
// console and costs the sending tasks the time to print it.
static portMUX_TYPE s_send_fail_lock = portMUX_INITIALIZER_UNLOCKED;
static WaveX::Comm::RateLimitedLog s_send_fail_log(1000);

static void report_send_failure(uint8_t msg_type, bool ready) {
    uint32_t suppressed = 0;
    taskENTER_CRITICAL(&s_send_fail_lock);
    const bool log =
        s_send_fail_log.Record(static_cast<uint32_t>(esp_timer_get_time() / 1000), suppressed);
    taskEXIT_CRITICAL(&s_send_fail_lock);
    if (log)
        ESP_LOGE(TAG,
                 WAVEX_MCU_LINK_NAME " %s (msg=0x%02X, %u more since last report)",
                 ready ? "send failed" : "link not ready",
                 msg_type,
                 static_cast<unsigned>(suppressed));
}

uint32_t inter_mcu_send_failures() {
    taskENTER_CRITICAL(&s_send_fail_lock);
    const uint32_t total = s_send_fail_log.total();
    taskEXIT_CRITICAL(&s_send_fail_lock);
    return total;
}

static int send_link_message(uint8_t msg_type, const void* payload, uint16_t len) {
    if (!s_link_initialized || !s_link_started) {
        report_send_failure(msg_type, false);
        return -1;
    }

#if WAVEX_SPI_LINK_ENABLED
    int result = spi_link_send(msg_type, payload, len);
#else
    int result = uart_link_send(msg_type, payload, len);
#endif
    if (result < 0)
        report_send_failure(msg_type, true);
    return result;
}

esp_err_t inter_mcu_init(StatisticsManager& statistics) {
    if (s_initialized) {
        ESP_LOGI(TAG, "Inter-MCU communication already initialized");
        return ESP_OK;
    }

    s_statistics = &statistics;

    ESP_LOGI(TAG, "Initializing inter-MCU communication (" WAVEX_MCU_LINK_NAME ")...");

#if WAVEX_SPI_LINK_ENABLED
    esp_err_t ret = spi_link_init();
#else
    esp_err_t ret = uart_link_init();
#endif
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, WAVEX_MCU_LINK_NAME " link initialization failed");
        return ret;
    }
    s_link_initialized = true;
    ESP_LOGI(TAG, "Inter-MCU communication initialized successfully");
    s_initialized = true;

    return ESP_OK;
}

esp_err_t inter_mcu_start() {
    if (!s_initialized) {
        ESP_LOGE(TAG, "Inter-MCU communication not initialized");
        return ESP_ERR_INVALID_STATE;
    }

    ESP_LOGI(TAG, "Starting inter-MCU communication (" WAVEX_MCU_LINK_NAME ")...");

#if WAVEX_SPI_LINK_ENABLED
    esp_err_t ret = spi_link_start();
#else
    esp_err_t ret = uart_link_start();
#endif
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, WAVEX_MCU_LINK_NAME " link start failed");
        return ret;
    }
    s_link_started = true;

    ESP_LOGI(TAG, "Inter-MCU communication started successfully");

    return ESP_OK;
}

static WaveX::Comm::ListenerSlot<wavex_cv_cal_cb_t> s_cv_cal_listener;

esp_err_t inter_mcu_send_cv_cal_set(const WaveX::Protocol::CvCalMessage& cal) {
    if (!s_initialized) {
        return ESP_FAIL;
    }
    int result = send_link_message(WaveX::Protocol::MSG_CV_CAL_SET, &cal, sizeof(cal));
    return result >= 0 ? ESP_OK : ESP_FAIL;
}

esp_err_t inter_mcu_send_cv_cal_get(uint8_t group) {
    if (!s_initialized) {
        return ESP_FAIL;
    }
    WaveX::Protocol::CvCalGetMessage msg(group);
    int result = send_link_message(WaveX::Protocol::MSG_CV_CAL_GET, &msg, sizeof(msg));
    return result >= 0 ? ESP_OK : ESP_FAIL;
}

esp_err_t inter_mcu_send_cv_test(const WaveX::Protocol::CvTestMessage& test) {
    if (!s_initialized) {
        return ESP_FAIL;
    }
    int result = send_link_message(WaveX::Protocol::MSG_CV_TEST, &test, sizeof(test));
    return result >= 0 ? ESP_OK : ESP_FAIL;
}

void inter_mcu_set_cv_cal_listener(wavex_cv_cal_cb_t cb, void* user_data) {
    s_cv_cal_listener.set(cb, user_data);
}

void inter_mcu_invoke_cv_cal_callback(const WaveX::Protocol::CvCalMessage& cal) {
    s_cv_cal_listener.invoke(cal);
}

esp_err_t inter_mcu_send_control_change(uint8_t parameter, uint8_t channel, uint16_t value) {
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    WaveX::Protocol::ControlChangeMessage msg;
    msg.parameter = parameter;
    msg.channel = channel;
    msg.value = value;

    int result = send_link_message(WaveX::Protocol::MSG_CONTROL_CHANGE, &msg, sizeof(msg));
    return result >= 0 ? ESP_OK : ESP_FAIL;
}

// The one place a NoteMessage is built. `addressed_channel` is already
// encoded - either a raw MIDI channel or NoteChannelForTrack(track) - so the
// addressing decision is made by the caller-facing wrappers below and never
// re-derived here.
static WaveX::Comm::TaskMutex s_note_mutex;
static WaveX::Comm::NoteDelivery s_notes;

static bool send_note_packet(uint8_t type, const WaveX::Protocol::NoteMessage& message) {
    return s_initialized && send_link_message(type, &message, sizeof(message)) >= 0;
}

void inter_mcu_service_note_releases() {
    WaveX::Comm::TaskLock lock(s_note_mutex);
    if (lock)
        s_notes.Service(send_note_packet, static_cast<uint32_t>(esp_timer_get_time() / 1000));
}

static esp_err_t send_note(uint8_t msg_type,
                           uint8_t note,
                           uint8_t velocity,
                           uint8_t addressed_channel,
                           WaveX::Comm::NoteSource source) {
    WaveX::Protocol::NoteMessage msg;
    msg.note = note;
    msg.velocity = velocity;
    msg.channel = addressed_channel;
    msg.reserved = 0;
    WaveX::Comm::TaskLock lock(s_note_mutex);
    return lock && s_notes.Send(msg_type, msg, send_note_packet, source) ? ESP_OK : ESP_FAIL;
}

esp_err_t inter_mcu_send_note_on_midi(uint8_t note,
                                      uint8_t velocity,
                                      uint8_t channel,
                                      WaveX::Comm::NoteSource source) {
    // Raw MIDI channel, NOTE_ADDR_TRACK clear: the backend decides which
    // Tracks hear it. Masked rather than trusted so a caller that hands us a
    // channel with stray high bits cannot forge a Track address.
    return send_note(WaveX::Protocol::MSG_NOTE_ON,
                     note,
                     wavex_midi::MapInputVelocity(velocity),
                     channel & WaveX::Protocol::NOTE_ADDR_INDEX_MASK,
                     source);
}

esp_err_t inter_mcu_send_note_off_midi(uint8_t note,
                                       uint8_t channel,
                                       WaveX::Comm::NoteSource source) {
    return send_note(WaveX::Protocol::MSG_NOTE_OFF,
                     note,
                     0,
                     channel & WaveX::Protocol::NOTE_ADDR_INDEX_MASK,
                     source);
}

esp_err_t inter_mcu_send_note_on_track(uint8_t note, uint8_t velocity, uint8_t track) {
    return send_note(WaveX::Protocol::MSG_NOTE_ON,
                     note,
                     velocity,
                     WaveX::Protocol::NoteChannelForTrack(track),
                     WaveX::Comm::NoteSource::Track);
}

esp_err_t inter_mcu_send_note_off_track(uint8_t note, uint8_t track) {
    return send_note(WaveX::Protocol::MSG_NOTE_OFF,
                     note,
                     0,
                     WaveX::Protocol::NoteChannelForTrack(track),
                     WaveX::Comm::NoteSource::Track);
}

void inter_mcu_retire_notes(WaveX::Comm::NoteSource source) {
    WaveX::Comm::TaskLock lock(s_note_mutex);
    if (lock)
        s_notes.Retire(source);
}
esp_err_t inter_mcu_audition_note(uint8_t note,
                                  uint8_t velocity,
                                  uint8_t track,
                                  WaveX::Comm::NoteSource source) {
    WaveX::Protocol::NoteMessage message;
    message.note = note;
    message.velocity = velocity;
    message.channel = WaveX::Protocol::NoteChannelForTrack(track);
    message.reserved = 0;
    WaveX::Comm::TaskLock lock(s_note_mutex);
    return lock && s_notes.Audition(message,
                                    source,
                                    static_cast<uint32_t>(esp_timer_get_time() / 1000),
                                    send_note_packet)
               ? ESP_OK
               : ESP_FAIL;
}

esp_err_t inter_mcu_send_track_op(uint8_t op, uint8_t track, uint16_t value) {
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    WaveX::Protocol::TrackOpMessage msg(op, track, value);
    if (!WaveX::Protocol::IsValidTrackOp(msg))
        return ESP_ERR_INVALID_ARG;
    int result = send_link_message(WaveX::Protocol::MSG_TRACK_OP, &msg, sizeof(msg));
    return result >= 0 ? ESP_OK : ESP_FAIL;
}

esp_err_t inter_mcu_send_sample_ctrl(uint8_t slot, wavex_sample_ctrl_cmd_t cmd, float rate) {
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    WaveX::Protocol::SampleCtrlMessage msg;
    msg.slot = slot;
    msg.cmd = static_cast<uint8_t>(cmd);
    msg.rate = rate;

    int result = send_link_message(WaveX::Protocol::MSG_SAMPLE_CTRL, &msg, sizeof(msg));
    return result >= 0 ? ESP_OK : ESP_FAIL;
}

esp_err_t inter_mcu_send_envelope_req(uint16_t sample_id,
                                      uint16_t columns,
                                      uint32_t start_frame,
                                      uint32_t end_frame,
                                      uint64_t backend_session) {
    if (!WaveX::Protocol::SameBackendSession(backend_session, inter_mcu_sample_session().boot))
        return ESP_ERR_INVALID_STATE;
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    WaveX::Protocol::EnvelopeReqMessage msg(sample_id, columns, start_frame, end_frame);
    msg.backend_session = backend_session;
    int result = send_link_message(WaveX::Protocol::MSG_ENVELOPE_REQ, &msg, sizeof(msg));
    return result >= 0 ? ESP_OK : ESP_FAIL;
}

namespace {
// Fixed cache of the records the Daisy has pushed. A record whose resident
// flag is clear (an unload) leaves the cache. Sized for what the pages
// actually display; the Sample Pool is far larger and is paged, not
// mirrored (track-and-patch-model.md §4).
constexpr size_t kMetaCacheSize = 32;
constexpr uint8_t kTrackBindingCount = WAVEX_MIX_TRACKS;
portMUX_TYPE s_meta_lock = portMUX_INITIALIZER_UNLOCKED;
WaveX::Protocol::SampleMetadata s_meta[kMetaCacheSize];
bool s_meta_valid[kMetaCacheSize] = {};
uint32_t s_meta_epoch[kMetaCacheSize] = {};
size_t s_meta_next = 0;
uint16_t s_meta_newest_id = 0;

// The last Pool page. Written by the link RX task, read by the UI task.
portMUX_TYPE s_meta_page_lock = portMUX_INITIALIZER_UNLOCKED;
WaveX::Protocol::SampleMetadata s_meta_page[WaveX::Protocol::MAX_SAMPLE_META_PAGE];
uint8_t s_meta_page_n = 0;
uint16_t s_meta_page_first = 0;
uint16_t s_meta_page_total = 0;
bool s_meta_page_valid = false;
uint32_t s_meta_page_epoch = 0;
uint32_t s_meta_page_received_ms = 0;

portMUX_TYPE s_track_binding_lock = portMUX_INITIALIZER_UNLOCKED;
WaveX::Protocol::TrackBindingMessage s_track_bindings[kTrackBindingCount];
bool s_track_binding_valid[kTrackBindingCount] = {};
uint32_t s_track_binding_received_ms[kTrackBindingCount] = {};

// Bumped on the RX task, compared on the UI task; a page that keeps the
// value it last acted on can tell "nothing new" from "something arrived"
// without touching the caches or the link. Relaxed is enough: a reader that
// sees the bump then reads the caches under their own locks.
std::atomic<uint32_t> s_pool_revision{0};
std::atomic<uint32_t> s_cache_revision{0};

// One record into the per-id cache, no revision. The single-push entry point
// counts it as a Pool change; the page store, which files a whole page of
// records the Pool already had, must not.
void store_meta_record(const WaveX::Protocol::SampleMetadata& msg) {
    const auto session = inter_mcu_sample_session();
    if (!WaveX::Protocol::SameBackendSession(msg.backend_session, session.boot))
        return;
    taskENTER_CRITICAL(&s_meta_lock);
    size_t slot = kMetaCacheSize;
    for (size_t i = 0; i < kMetaCacheSize; ++i) {
        if (s_meta_valid[i] && s_meta[i].sample_id == msg.sample_id) {
            slot = i;  // update in place, so an edit does not consume a slot
            break;
        }
    }
    if ((msg.flags & 1u) == 0) {
        // Not resident any more: forget it rather than store a ghost.
        if (slot != kMetaCacheSize) {
            s_meta_valid[slot] = false;
        }
        if (s_meta_newest_id == msg.sample_id) {
            s_meta_newest_id = 0;
        }
        taskEXIT_CRITICAL(&s_meta_lock);
        return;
    }
    if (slot == kMetaCacheSize) {
        slot = s_meta_next;
        s_meta_next = (s_meta_next + 1) % kMetaCacheSize;
    }
    s_meta[slot] = msg;
    s_meta_epoch[slot] = session.epoch;
    s_meta_valid[slot] = true;
    s_meta_newest_id = msg.sample_id;
    taskEXIT_CRITICAL(&s_meta_lock);
}
}  // namespace

void inter_mcu_store_sample_meta(const WaveX::Protocol::SampleMetadata& msg) {
    store_meta_record(msg);
    s_pool_revision.fetch_add(1, std::memory_order_relaxed);
    s_cache_revision.fetch_add(1, std::memory_order_relaxed);
}

uint32_t inter_mcu_sample_pool_revision() {
    return s_pool_revision.load(std::memory_order_relaxed) + inter_mcu_sample_session().epoch;
}

uint32_t inter_mcu_sample_cache_revision() {
    return s_cache_revision.load(std::memory_order_relaxed) + inter_mcu_sample_session().epoch;
}

bool inter_mcu_get_sample_meta(uint16_t sample_id, WaveX::Protocol::SampleMetadata* out) {
    const auto session = inter_mcu_sample_session();
    if (!out) {
        return false;
    }
    bool found = false;
    taskENTER_CRITICAL(&s_meta_lock);
    const uint16_t want = sample_id ? sample_id : s_meta_newest_id;
    for (size_t i = 0; i < kMetaCacheSize; ++i) {
        if ((s_meta_valid[i] && session.boot && s_meta_epoch[i] == session.epoch) &&
            s_meta[i].sample_id == want) {
            *out = s_meta[i];
            found = true;
            break;
        }
    }
    taskEXIT_CRITICAL(&s_meta_lock);
    return found;
}

bool inter_mcu_find_sample_meta_by_name(const char* path, WaveX::Protocol::SampleMetadata* out) {
    const auto session = inter_mcu_sample_session();
    if (!path || !path[0] || !out) {
        return false;
    }
    constexpr size_t kKept = WaveX::Protocol::FILE_NAME_MAX - 1;
    const size_t path_len = strnlen(path, kKept + 1);
    bool found = false;
    taskENTER_CRITICAL(&s_meta_lock);
    for (size_t i = 0; i < kMetaCacheSize; ++i) {
        if (!(s_meta_valid[i] && session.boot && s_meta_epoch[i] == session.epoch)) {
            continue;
        }
        const char* name = s_meta[i].name;
        const size_t name_len = strnlen(name, kKept);
        // A name that fills the field was cut at kKept; a path that long can
        // only be compared on what survived.
        const bool match = (name_len == kKept && path_len >= kKept)
                               ? (strncmp(name, path, kKept) == 0)
                               : (name_len == path_len && strncmp(name, path, kKept) == 0);
        if (match) {
            *out = s_meta[i];
            found = true;
            break;
        }
    }
    taskEXIT_CRITICAL(&s_meta_lock);
    return found;
}

size_t inter_mcu_sample_meta_snapshot(WaveX::Protocol::SampleMetadata* out, size_t max) {
    const auto session = inter_mcu_sample_session();
    size_t n = 0;
    taskENTER_CRITICAL(&s_meta_lock);
    for (size_t i = 0; i < kMetaCacheSize && n < max; ++i) {
        if ((s_meta_valid[i] && session.boot && s_meta_epoch[i] == session.epoch)) {
            out[n++] = s_meta[i];
        }
    }
    taskEXIT_CRITICAL(&s_meta_lock);
    return n;
}

esp_err_t inter_mcu_request_sample_meta_page(uint16_t first, uint8_t count) {
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    WaveX::Protocol::SampleMetaPageReqMessage msg(first, count);
    const int result =
        send_link_message(WaveX::Protocol::MSG_SAMPLE_META_PAGE_REQ, &msg, sizeof(msg));
    return result >= 0 ? ESP_OK : ESP_FAIL;
}

void inter_mcu_store_sample_meta_page(const WaveX::Protocol::SampleMetaPageHeader& header,
                                      const uint8_t* records) {
    const auto session = inter_mcu_sample_session();
    if (!WaveX::Protocol::SameBackendSession(header.backend_session, session.boot))
        return;
    const uint8_t n = header.n > WaveX::Protocol::MAX_SAMPLE_META_PAGE
                          ? WaveX::Protocol::MAX_SAMPLE_META_PAGE
                          : header.n;
    if (n && !records)
        return;
    for (uint8_t i = 0; i < n; ++i) {
        WaveX::Protocol::SampleMetadata record;
        memcpy(&record, records + i * sizeof(record), sizeof(record));
        if (record.backend_session != session.boot)
            return;
    }
    taskENTER_CRITICAL(&s_meta_page_lock);
    if (n)
        memcpy(s_meta_page, records, n * sizeof(WaveX::Protocol::SampleMetadata));
    s_meta_page_n = n;
    s_meta_page_first = header.first;
    s_meta_page_total = header.total;
    s_meta_page_valid = true;
    s_meta_page_epoch = session.epoch;
    s_meta_page_received_ms = static_cast<uint32_t>(esp_timer_get_time() / 1000);
    taskEXIT_CRITICAL(&s_meta_page_lock);
    // The per-id cache sees them too, so a page a list showed can be looked
    // up by id afterwards (detail views, the picker prompt).
    for (uint8_t i = 0; i < n; ++i) {
        WaveX::Protocol::SampleMetadata m;
        memcpy(&m, records + i * sizeof(m), sizeof(m));
        store_meta_record(m);
    }
    s_cache_revision.fetch_add(1, std::memory_order_relaxed);
}

bool inter_mcu_get_sample_pool_count(uint16_t* total, uint32_t max_age_ms) {
    const auto session = inter_mcu_sample_session();
    if (!total || !inter_mcu_backend_link_alive())
        return false;
    const uint32_t now = static_cast<uint32_t>(esp_timer_get_time() / 1000);
    taskENTER_CRITICAL(&s_meta_page_lock);
    const bool valid = (s_meta_page_valid && session.boot && session.epoch == s_meta_page_epoch) &&
                       now - s_meta_page_received_ms <= max_age_ms;
    if (valid)
        *total = s_meta_page_total;
    taskEXIT_CRITICAL(&s_meta_page_lock);
    return valid;
}

size_t inter_mcu_get_sample_meta_page(WaveX::Protocol::SampleMetadata* out,
                                      size_t max,
                                      uint16_t* total,
                                      uint16_t* first) {
    const auto session = inter_mcu_sample_session();
    size_t n = 0;
    taskENTER_CRITICAL(&s_meta_page_lock);
    if ((s_meta_page_valid && session.boot && session.epoch == s_meta_page_epoch)) {
        n = s_meta_page_n < max ? s_meta_page_n : max;
        for (size_t i = 0; i < n; ++i) {
            out[i] = s_meta_page[i];
        }
        if (total) {
            *total = s_meta_page_total;
        }
        if (first) {
            *first = s_meta_page_first;
        }
    } else {
        if (total) {
            *total = 0;
        }
        if (first) {
            *first = 0;
        }
    }
    taskEXIT_CRITICAL(&s_meta_page_lock);
    return n;
}

esp_err_t inter_mcu_request_sample_meta(uint16_t sample_id) {
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    WaveX::Protocol::SampleMetaReqMessage msg(sample_id);
    int result = send_link_message(WaveX::Protocol::MSG_SAMPLE_META_REQ, &msg, sizeof(msg));
    return result >= 0 ? ESP_OK : ESP_FAIL;
}

esp_err_t inter_mcu_request_track_binding(uint8_t track) {
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    if (track != 0xFF && track >= kTrackBindingCount) {
        return ESP_ERR_INVALID_ARG;
    }
    WaveX::Protocol::TrackBindingReqMessage msg(track);
    const int result = send_link_message(WaveX::Protocol::MSG_TRACK_BINDING_REQ, &msg, sizeof(msg));
    return result >= 0 ? ESP_OK : ESP_FAIL;
}

void inter_mcu_store_track_binding(const WaveX::Protocol::TrackBindingMessage& msg) {
    if (msg.track >= kTrackBindingCount) {
        return;
    }
    // A binding that differs from the cached one is a Pool change as well:
    // the record's used_by moved, and the backend does not push the record
    // for a bind. A reply that only confirms the cache (the all-Tracks
    // request a page makes on entry) is not.
    //
    // The names are fixed-width wire fields, not guaranteed C strings: a name
    // that exactly fills one carries no terminator. Terminate before comparing
    // and caching so every UI reader can treat the copy as an ordinary string.
    WaveX::Protocol::TrackBindingMessage in = msg;
    in.name[sizeof(in.name) - 1] = '\0';
    in.voice_name[sizeof(in.voice_name) - 1] = '\0';
    bool changed = true;
    taskENTER_CRITICAL(&s_track_binding_lock);
    if (s_track_binding_valid[in.track]) {
        const WaveX::Protocol::TrackBindingMessage& was = s_track_bindings[in.track];
        changed = was.state != in.state || was.sample_id != in.sample_id ||
                  was.pool_slot != in.pool_slot || was.mode != in.mode ||
                  was.preset_slot != in.preset_slot || was.preset_id != in.preset_id ||
                  was.preset_revision != in.preset_revision || was.voice_id != in.voice_id ||
                  was.ref_count != in.ref_count ||
                  memcmp(was.ref_voices, in.ref_voices, sizeof(was.ref_voices)) != 0 ||
                  strncmp(was.name, in.name, sizeof(was.name)) != 0 ||
                  strncmp(was.voice_name, in.voice_name, sizeof(was.voice_name)) != 0;
    }
    s_track_bindings[in.track] = in;
    s_track_binding_valid[msg.track] = true;
    s_track_binding_received_ms[msg.track] = static_cast<uint32_t>(esp_timer_get_time() / 1000);
    taskEXIT_CRITICAL(&s_track_binding_lock);
    if (changed) {
        s_pool_revision.fetch_add(1, std::memory_order_relaxed);
    }
    s_cache_revision.fetch_add(1, std::memory_order_relaxed);
}

bool inter_mcu_get_track_binding(uint8_t track,
                                 WaveX::Protocol::TrackBindingMessage* out,
                                 uint32_t max_age_ms) {
    if (!out || track >= kTrackBindingCount) {
        return false;
    }
    taskENTER_CRITICAL(&s_track_binding_lock);
    const bool found =
        s_track_binding_valid[track] &&
        static_cast<uint32_t>(esp_timer_get_time() / 1000) - s_track_binding_received_ms[track] <=
            max_age_ms;
    if (found) {
        *out = s_track_bindings[track];
    }
    taskEXIT_CRITICAL(&s_track_binding_lock);
    return found;
}

esp_err_t inter_mcu_send_sample_select(uint16_t sample_id, uint8_t slot) {
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    WaveX::Protocol::SampleSelectMessage msg(sample_id, slot);
    int result = send_link_message(WaveX::Protocol::MSG_SAMPLE_SELECT, &msg, sizeof(msg));
    return result >= 0 ? ESP_OK : ESP_FAIL;
}

esp_err_t inter_mcu_send_sample_unload(uint16_t sample_id) {
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    if (sample_id == 0) {
        return ESP_ERR_INVALID_ARG;  // the backend rejects it; fail here rather than round-trip
    }
    WaveX::Protocol::SampleUnloadMessage msg(sample_id);
    int result = send_link_message(WaveX::Protocol::MSG_SAMPLE_UNLOAD, &msg, sizeof(msg));
    return result >= 0 ? ESP_OK : ESP_FAIL;
}

esp_err_t inter_mcu_send_sample_edit(uint16_t sample_id,
                                     bool loop_enabled,
                                     int16_t gain_db_x10,
                                     uint32_t start_frame,
                                     uint32_t end_frame,
                                     uint32_t loop_start,
                                     uint32_t loop_end,
                                     uint16_t fade_in_ms,
                                     uint16_t fade_out_ms,
                                     uint8_t loop_crossfade_ms,
                                     uint8_t channel_mode,
                                     uint64_t backend_session) {
    WaveX::Protocol::SampleMetadata confirmed;
    if (!WaveX::Protocol::SameBackendSession(backend_session, inter_mcu_sample_session().boot) ||
        !inter_mcu_get_sample_meta(sample_id, &confirmed) ||
        confirmed.backend_session != backend_session)
        return ESP_ERR_INVALID_STATE;
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    WaveX::Protocol::SampleEditMessage msg(sample_id,
                                           loop_enabled ? 1 : 0,
                                           gain_db_x10,
                                           start_frame,
                                           end_frame,
                                           loop_start,
                                           loop_end,
                                           fade_in_ms,
                                           fade_out_ms);
    msg.loop_crossfade_ms = loop_crossfade_ms;
    msg.channel_mode = channel_mode;
    msg.backend_session = backend_session;
    int result = send_link_message(WaveX::Protocol::MSG_SAMPLE_EDIT_SET, &msg, sizeof(msg));
    return result >= 0 ? ESP_OK : ESP_FAIL;
}

esp_err_t inter_mcu_send_diag_subscribe(bool enable, uint8_t interval_hz) {
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    WaveX::Protocol::DiagSubscribeMessage msg(enable ? 1 : 0, interval_hz);
    int result = send_link_message(WaveX::Protocol::MSG_DIAG_SUBSCRIBE, &msg, sizeof(msg));
    return result >= 0 ? ESP_OK : ESP_FAIL;
}

namespace {
// Written by the link RX task, read by the UI task. A portMUX critical
// section, matching the meter and heartbeat snapshots either side of it - the
// struct is 94 bytes, so a torn read would mix two intervals.
portMUX_TYPE s_diag_lock = portMUX_INITIALIZER_UNLOCKED;
WaveX::Protocol::DiagPushMessage s_diag;
uint32_t s_diag_rx_ms = 0;
bool s_diag_valid = false;
}  // namespace

void inter_mcu_store_diag_push(const WaveX::Protocol::DiagPushMessage& msg) {
    taskENTER_CRITICAL(&s_diag_lock);
    s_diag = msg;
    s_diag_rx_ms = (uint32_t)(esp_timer_get_time() / 1000);
    s_diag_valid = true;
    taskEXIT_CRITICAL(&s_diag_lock);
}

bool inter_mcu_get_diag_push(WaveX::Protocol::DiagPushMessage* out, uint32_t max_age_ms) {
    if (!out) {
        return false;
    }
    taskENTER_CRITICAL(&s_diag_lock);
    const bool valid = s_diag_valid;
    const uint32_t rx_ms = s_diag_rx_ms;
    if (valid) {
        *out = s_diag;
    }
    taskEXIT_CRITICAL(&s_diag_lock);
    if (!valid) {
        return false;
    }
    const uint32_t now_ms = (uint32_t)(esp_timer_get_time() / 1000);
    return (now_ms - rx_ms) <= max_age_ms;
}

namespace {
// Written by the link RX task, read by the UI task; 16 bytes, so a lock keeps
// the four figures from two heartbeats apart.
portMUX_TYPE s_heartbeat_mem_lock = portMUX_INITIALIZER_UNLOCKED;
wavex_sample_mem_summary_t s_heartbeat_mem{};
bool s_heartbeat_mem_valid = false;
}  // namespace

void inter_mcu_store_sample_mem_summary(const wavex_sample_mem_summary_t& summary) {
    taskENTER_CRITICAL(&s_heartbeat_mem_lock);
    s_heartbeat_mem = summary;
    s_heartbeat_mem_valid = true;
    taskEXIT_CRITICAL(&s_heartbeat_mem_lock);
}

bool inter_mcu_get_sample_mem_summary(wavex_sample_mem_summary_t* out) {
    if (!out)
        return false;
    taskENTER_CRITICAL(&s_heartbeat_mem_lock);
    const bool valid = s_heartbeat_mem_valid;
    *out = s_heartbeat_mem;
    taskEXIT_CRITICAL(&s_heartbeat_mem_lock);
    return valid && inter_mcu_backend_link_alive();
}

esp_err_t inter_mcu_request_sample_mem_status() {
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    WaveX::Protocol::StatusRequestMessage req{};
    req.category = WaveX::Protocol::STATUS_CATEGORY_SAMPLE_MEM;
    int result = send_link_message(WaveX::Protocol::MSG_STATUS_REQUEST, &req, sizeof(req));
    return result >= 0 ? ESP_OK : ESP_FAIL;
}

namespace {

// Drops meta-cache entries for samples the backend no longer holds.
//
// The meta cache is otherwise add/update-only and there is no way to express a
// deletion through it: MSG_SAMPLE_META can only ever describe a sample that
// EXISTS, and a push of the remaining set says nothing about what left.
// Unloading the LAST sample pushes nothing at all, so even "replace the whole
// set on receive" would never fire. Without this, an unloaded (or evicted -
// that path notifies nobody at all) sample stayed cached forever, and every
// consumer reading the cache kept listing RAM that had been freed. That is what
// made Unload look like it did nothing: the backend really did free it, and the
// UI had no way to find out.
//
// SampleMemStatus is used as the authority because it is the only message that
// carries a COUNT plus every resident id, so it can express both deletion and
// "nothing is loaded".
//
// IMPORTANT: it can only do so when it is not truncated. The Daisy holds up to
// kLoadedSampleCapacity (32) samples but this message carries at most
// WAVEX_SAMPLE_STATUS_MAX_ENTRIES (8) and GetSampleMemStatus() clamps to that.
// A full list is therefore possibly-truncated, and pruning against it would
// drop live entries - the truncation keeps the FIRST 8 loaded, while this cache
// holds the 8 most recently pushed, so the two sets need not overlap. Prune
// only when the count proves the list complete.
// The comparison is done OUTSIDE the critical section and only the resulting
// flags are written inside it.
//
// The first version ran the whole nested scan - up to 8x8 comparisons plus a
// second pass - under taskENTER_CRITICAL, on the link RX task. That disables
// interrupts on the core for the duration, and this runs on the path every
// sample-status message takes, including the burst a load emits. Long critical
// sections are exactly what docs/esp32p4_coding_guide.md and the esp32p4 skill
// warn against ("short portMUX_TYPE critical sections"), and a section held too
// long is how the interrupt watchdog fires.
//
// Reading s_meta[] unlocked is safe here: this task is the only writer, and a
// concurrent UI-task reader is also only reading. The worst a race can do is
// mark a slot that changed in between, which the next status corrects.
// Returns whether a record left the cache: the one Pool change nothing else
// announces (an eviction notifies nobody), so the caller counts it as one.
bool prune_sample_meta_to(const wavex_sample_mem_status_t& status) {
    if (status.sample_count >= WAVEX_SAMPLE_STATUS_MAX_ENTRIES) {
        return false;  // possibly truncated: cannot prove absence
    }

    bool drop[kMetaCacheSize] = {};
    for (size_t i = 0; i < kMetaCacheSize; ++i) {
        if (!s_meta_valid[i]) {
            continue;
        }
        bool live = false;
        for (uint8_t e = 0; e < status.sample_count; ++e) {
            if (status.entries[e].sample_id == s_meta[i].sample_id) {
                live = true;
                break;
            }
        }
        drop[i] = !live;
    }

    // "Newest" may have been what was just unloaded. Re-point it at the
    // backend's last entry (the most recently loaded, since loads append)
    // rather than leaving it naming freed memory - callers pass id 0 to mean
    // "whatever is current" and would otherwise get nothing, or worse, a stale
    // hit if the id were reused.
    bool newest_live = false;
    for (uint8_t e = 0; e < status.sample_count; ++e) {
        if (status.entries[e].sample_id == s_meta_newest_id) {
            newest_live = true;
            break;
        }
    }
    const uint16_t new_newest =
        status.sample_count > 0 ? status.entries[status.sample_count - 1].sample_id : 0;

    // Only the writes are guarded, so the section is a handful of stores.
    bool dropped = false;
    taskENTER_CRITICAL(&s_meta_lock);
    for (size_t i = 0; i < kMetaCacheSize; ++i) {
        if (drop[i]) {
            s_meta_valid[i] = false;
            dropped = true;
        }
    }
    if (!newest_live) {
        s_meta_newest_id = new_newest;
    }
    taskEXIT_CRITICAL(&s_meta_lock);
    return dropped;
}

}  // namespace

void inter_mcu_update_sample_mem_status(const wavex_sample_mem_status_t& status) {
    taskENTER_CRITICAL(&s_sample_mem_lock);
    s_sample_mem_status = status;
    taskEXIT_CRITICAL(&s_sample_mem_lock);
    // Outside the lock above: this takes s_meta_lock, and nesting the two
    // spinlocks would create the only lock ordering in this file.
    if (prune_sample_meta_to(status)) {
        s_pool_revision.fetch_add(1, std::memory_order_relaxed);
    }
    s_cache_revision.fetch_add(1, std::memory_order_relaxed);
}

void inter_mcu_get_sample_mem_status(wavex_sample_mem_status_t* out) {
    if (!out) {
        ESP_LOGE(TAG, "Invalid sample mem status output pointer");
        return;
    }

    taskENTER_CRITICAL(&s_sample_mem_lock);
    memcpy(out, &s_sample_mem_status, sizeof(s_sample_mem_status));
    taskEXIT_CRITICAL(&s_sample_mem_lock);
}

void inter_mcu_set_envelope_chunk_listener(wavex_envelope_chunk_cb_t cb, void* user_data) {
    s_envelope_chunk_listener.set(cb, user_data);
}

void inter_mcu_invoke_envelope_chunk_callback(const WaveX::Protocol::EnvelopeChunkMessage& header,
                                              const WaveX::Protocol::EnvelopeColumn* columns) {
    // No page open that wants a waveform is the normal case; not worth a log line.
    if (WaveX::Protocol::SameBackendSession(header.backend_session,
                                            inter_mcu_sample_session().boot))
        s_envelope_chunk_listener.invoke(header, columns);
}

void inter_mcu_invoke_browse_resp_callback(const uint8_t* data, size_t length) {
    if (!s_statistics) {
        ESP_LOGE(TAG, "StatisticsManager not initialized");
        return;
    }
    ESP_LOGD(TAG, "Invoking browse response callback with %d bytes", (int)length);
    s_statistics->invoke_browse_resp_callback(data, length);
}

void inter_mcu_invoke_storage_status_callback(bool mounted) {
    if (!s_statistics) {
        return;
    }
    s_statistics->invoke_storage_status_callback(mounted);
}

void inter_mcu_set_sample_status_listener(wavex_sample_status_cb_t cb, void* user_data) {
    if (!s_statistics) {
        ESP_LOGE(TAG, "StatisticsManager not initialized");
        return;
    }
    s_statistics->set_sample_status_callback(cb, user_data);
    ESP_LOGI(TAG, "Sample status listener registered: %p", cb);
}

void inter_mcu_invoke_sample_status_callback(uint16_t sample_id,
                                             uint8_t state,
                                             uint32_t sample_rate,
                                             uint8_t channels,
                                             uint32_t frames_played) {
    if (s_statistics) {
        s_statistics->invoke_sample_status_callback(
            sample_id, state, sample_rate, channels, frames_played);
    }
}

void inter_mcu_set_voice_status_listener(wavex_voice_status_cb_t cb, void* user_data) {
    s_voice_status_listener.set(cb, user_data);
}

void inter_mcu_invoke_voice_status_callback(const WaveX::Protocol::VoiceStatusMessage& status) {
    s_voice_status_listener.invoke(status);
}

bool inter_mcu_backend_link_alive(void) {
    wavex_backend_heartbeat_t hb;
    memset(&hb, 0, sizeof(hb));
    inter_mcu_get_backend_heartbeat(&hb);
    if (!hb.valid || hb.last_rx_ms == 0) {
        return false;
    }
    const uint32_t now_ms = static_cast<uint32_t>(esp_timer_get_time() / 1000);
    // Unsigned subtraction, so a wrapped timer reads as "just heard from it"
    // for one tick rather than as a dead link for 49 days.
    return (now_ms - hb.last_rx_ms) < WAVEX_LINK_STALE_MS;
}

void inter_mcu_get_backend_heartbeat(wavex_backend_heartbeat_t* out) {
    if (!s_statistics) {
        ESP_LOGE(TAG, "StatisticsManager not initialized");
        return;
    }
    if (!out) {
        ESP_LOGE(TAG, "Invalid heartbeat output pointer");
        return;
    }

    uint32_t uptime_ms, rx_total, loop_counter, last_rx_ms;
    float cpu_usage_percent;
    bool valid;
    s_statistics->get_backend_heartbeat(
        &uptime_ms, &rx_total, &loop_counter, &last_rx_ms, &cpu_usage_percent, &valid);

    out->uptime_ms = uptime_ms;
    out->rx_total = rx_total;
    out->loop_counter = loop_counter;
    out->last_rx_ms = last_rx_ms;
    out->cpu_usage_percent = cpu_usage_percent;
    // For backward compatibility, set all CPU fields to the same value
    out->cpu_avg_percent = cpu_usage_percent;
    out->cpu_min_percent = cpu_usage_percent;
    out->cpu_max_percent = cpu_usage_percent;
    out->valid = valid;
}

void inter_mcu_get_backend_heartbeat_detailed(wavex_backend_heartbeat_t* out) {
    if (!s_statistics) {
        ESP_LOGE(TAG, "StatisticsManager not initialized");
        return;
    }
    if (!out) {
        ESP_LOGE(TAG, "Invalid heartbeat output pointer");
        return;
    }

    uint32_t uptime_ms, rx_total, loop_counter, last_rx_ms;
    float cpu_avg_percent, cpu_min_percent, cpu_max_percent;
    bool valid;
    s_statistics->get_backend_heartbeat_detailed(&uptime_ms,
                                                 &rx_total,
                                                 &loop_counter,
                                                 &last_rx_ms,
                                                 &cpu_avg_percent,
                                                 &cpu_min_percent,
                                                 &cpu_max_percent,
                                                 &valid);

    out->uptime_ms = uptime_ms;
    out->rx_total = rx_total;
    out->loop_counter = loop_counter;
    out->last_rx_ms = last_rx_ms;
    out->cpu_usage_percent = cpu_avg_percent;  // Legacy compatibility
    out->cpu_avg_percent = cpu_avg_percent;
    out->cpu_min_percent = cpu_min_percent;
    out->cpu_max_percent = cpu_max_percent;
    out->valid = valid;
}

void inter_mcu_get_packet_stats(wavex_packet_stats_t* out) {
    if (!s_statistics) {
        ESP_LOGE(TAG, "StatisticsManager not initialized");
        return;
    }
    if (!out) {
        ESP_LOGE(TAG, "Invalid packet stats output pointer");
        return;
    }

    s_statistics->get_packet_stats(out);
}

void inter_mcu_reset_packet_stats(void) {
    if (!s_statistics) {
        ESP_LOGE(TAG, "StatisticsManager not initialized");
        return;
    }
    s_statistics->reset_packet_stats();
    ESP_LOGI(TAG, "Packet statistics reset");
}

void inter_mcu_get_packet_summary(wavex_packet_summary_t* out) {
    if (!s_statistics) {
        ESP_LOGE(TAG, "StatisticsManager not initialized");
        return;
    }
    if (!out) {
        ESP_LOGE(TAG, "Invalid packet summary output pointer");
        return;
    }

    s_statistics->get_packet_summary(out);
}

uint32_t inter_mcu_get_meter_packet_count(void) {
    if (!s_statistics) {
        ESP_LOGE(TAG, "StatisticsManager not initialized");
        return 0;
    }
    return s_statistics->get_meter_packet_count();
}

uint32_t inter_mcu_get_total_packet_count(void) {
    if (!s_statistics) {
        ESP_LOGE(TAG, "StatisticsManager not initialized");
        return 0;
    }
    return s_statistics->get_total_packet_count();
}

int inter_mcu_format_packet_stats(char* buffer, size_t buffer_size) {
    if (!s_statistics) {
        ESP_LOGE(TAG, "StatisticsManager not initialized");
        return -1;
    }
    if (!buffer || buffer_size == 0) {
        ESP_LOGE(TAG, "Invalid buffer for packet stats formatting");
        return -1;
    }

    return s_statistics->format_packet_stats(buffer, buffer_size);
}

void inter_mcu_update_backend_heartbeat(uint32_t uptime_ms,
                                        uint32_t rx_total,
                                        uint32_t loop_counter,
                                        float cpu_usage_percent) {
    if (!s_statistics) {
        ESP_LOGE(TAG, "StatisticsManager not initialized");
        return;
    }
    s_statistics->update_backend_heartbeat(uptime_ms, rx_total, loop_counter, cpu_usage_percent);
}

void inter_mcu_update_backend_heartbeat_detailed(uint32_t uptime_ms,
                                                 uint32_t rx_total,
                                                 uint32_t loop_counter,
                                                 float cpu_avg_percent,
                                                 float cpu_min_percent,
                                                 float cpu_max_percent) {
    if (!s_statistics) {
        ESP_LOGE(TAG, "StatisticsManager not initialized");
        return;
    }
    s_statistics->update_backend_heartbeat_detailed(
        uptime_ms, rx_total, loop_counter, cpu_avg_percent, cpu_min_percent, cpu_max_percent);
}

void inter_mcu_update_backend_meters(float rms_left,
                                     float rms_right,
                                     float peak_left,
                                     float peak_right) {
    if (!s_statistics) {
        ESP_LOGE(TAG, "StatisticsManager not initialized");
        return;
    }
    s_statistics->update_meter_data(rms_left, rms_right, peak_left, peak_right);
}

void inter_mcu_get_meter_data(wavex_meter_data_t* out) {
    if (!s_statistics) {
        ESP_LOGE(TAG, "StatisticsManager not initialized");
        return;
    }
    if (!out) {
        ESP_LOGE(TAG, "Invalid meter data output pointer");
        return;
    }

    s_statistics->get_meter_data(out);
}

void inter_mcu_increment_packet_stat(uint8_t packet_type) {
    if (!s_statistics) {
        ESP_LOGE(TAG, "StatisticsManager not initialized");
        return;
    }
    s_statistics->increment_packet_stat(packet_type);
}

void inter_mcu_increment_invalid_packet(void) {
    if (!s_statistics) {
        ESP_LOGE(TAG, "StatisticsManager not initialized");
        return;
    }
    s_statistics->increment_invalid_packet();
}

esp_err_t inter_mcu_send_browse_req(const char* path,
                                    uint8_t start_index,
                                    WaveX::Protocol::BrowseFilter filter) {
    ESP_LOGD("inter_mcu",
             "inter_mcu_send_browse_req: path='%s', start_index=%d",
             path ? path : "NULL",
             start_index);

    if (!s_initialized) {
        ESP_LOGE("inter_mcu", "inter_mcu not initialized");
        return ESP_ERR_INVALID_STATE;
    }

    if (!path) {
        ESP_LOGE("inter_mcu", "path is NULL");
        return ESP_ERR_INVALID_ARG;
    }

    uint8_t payload[WaveX::Protocol::BROWSE_DIRECTORY_PATH_MAX + 2]{};
    const size_t payload_len =
        WaveX::Protocol::EncodeBrowseRequest(payload, sizeof(payload), path, start_index, filter);
    if (!payload_len)
        return ESP_ERR_INVALID_ARG;

    int result = send_link_message(WaveX::Protocol::MSG_BROWSE_REQ, payload, (uint16_t)payload_len);

    return result >= 0 ? ESP_OK : ESP_FAIL;
}

esp_err_t inter_mcu_send_sample_play_index_req(uint32_t file_index, uint16_t loop_gap_ms) {
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    WaveX::Protocol::SamplePlayIndexMessage msg;
    msg.index = file_index;
    msg.loop_gap_ms = loop_gap_ms;

    int result = send_link_message(WaveX::Protocol::MSG_SAMPLE_PLAY_INDEX_REQ, &msg, sizeof(msg));
    return result >= 0 ? ESP_OK : ESP_FAIL;
}

esp_err_t inter_mcu_send_sample_audition(uint16_t sample_id) {
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    if (sample_id == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    WaveX::Protocol::SampleAuditionMessage msg(sample_id);
    return send_link_message(WaveX::Protocol::MSG_SAMPLE_AUDITION, &msg, sizeof(msg)) >= 0
               ? ESP_OK
               : ESP_FAIL;
}

esp_err_t inter_mcu_send_sample_stop_req() {
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    WaveX::Protocol::SampleStopReqMessage msg;
    msg.slot = 0;  // Currently single slot; extend when multi-slot is supported
    msg.reserved[0] = 0;
    msg.reserved[1] = 0;
    msg.reserved[2] = 0;

    int result = send_link_message(WaveX::Protocol::MSG_SAMPLE_STOP_REQ, &msg, sizeof(msg));
    return result >= 0 ? ESP_OK : ESP_FAIL;
}

static WaveX::Comm::ListenerSlot<wavex_sample_load_cb_t> s_sample_load_listener;
void inter_mcu_set_sample_load_listener(wavex_sample_load_cb_t cb, void* user_data) {
    s_sample_load_listener.set(cb, user_data);
}
void inter_mcu_invoke_sample_load_callback(const WaveX::Protocol::SampleLoadReply& reply) {
    if (WaveX::Protocol::SameBackendSession(reply.backend_session, inter_mcu_sample_session().boot))
        s_sample_load_listener.invoke(reply);
}
esp_err_t inter_mcu_send_sample_load(const WaveX::Protocol::SampleLoadRequest& request) {
    if (!s_initialized || !inter_mcu_sample_session().boot)
        return ESP_ERR_INVALID_STATE;
    if (!WaveX::Protocol::IsValidSampleLoadRequest(request))
        return ESP_ERR_INVALID_ARG;
    return send_link_message(WaveX::Protocol::MSG_SAMPLE_LOAD_REQ, &request, sizeof(request)) >= 0
               ? ESP_OK
               : ESP_FAIL;
}

esp_err_t inter_mcu_send_sample_load_req(uint16_t sample_id,
                                         uint32_t sample_size,
                                         uint16_t sample_rate,
                                         uint8_t channels,
                                         uint8_t bit_depth,
                                         const char* path) {
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    WaveX::Protocol::SampleLoadMessage msg;
    msg.sample_id = sample_id;
    msg.sample_size = sample_size;
    msg.sample_rate = sample_rate;
    msg.channels = channels;
    msg.bit_depth = bit_depth;
    if (path) {
        strncpy(msg.path, path, sizeof(msg.path) - 1);
        msg.path[sizeof(msg.path) - 1] = '\0';
    } else {
        msg.path[0] = '\0';
    }

    int result = send_link_message(WaveX::Protocol::MSG_SAMPLE_LOAD, &msg, sizeof(msg));
    return result >= 0 ? ESP_OK : ESP_FAIL;
}

esp_err_t inter_mcu_send_sample_data(const uint8_t* data, size_t length) {
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    if (!data || length == 0) {
        return ESP_ERR_INVALID_ARG;
    }

    // send_link_message takes a uint16_t length. Without this check a length
    // of 65536+n truncates to n, passes the payload-size test inside, and
    // sends the wrong bytes while returning ESP_OK.
    if (length > WaveX::UartProtocol::UART_MAX_PAYLOAD) {
        ESP_LOGE(TAG, "sample data too large (%u bytes)", (unsigned)length);
        return ESP_ERR_INVALID_SIZE;
    }

    int result =
        send_link_message(WaveX::Protocol::MSG_SAMPLE_DATA, data, static_cast<uint16_t>(length));
    return result >= 0 ? ESP_OK : ESP_FAIL;
}

esp_err_t inter_mcu_send_voice_op(uint32_t request_id,
                                  uint8_t slot,
                                  WaveX::Protocol::VoiceOpCode op,
                                  const char* path,
                                  uint8_t flags) {
    if (!s_initialized || !path || path[0] == '\0') {
        return ESP_ERR_INVALID_STATE;
    }
    WaveX::Protocol::VoiceOpMessage msg(request_id, slot, static_cast<uint8_t>(op), path);
    msg.flags = flags;
    const int result = send_link_message(WaveX::Protocol::MSG_VOICE_OP, &msg, sizeof(msg));
    return result >= 0 ? ESP_OK : ESP_FAIL;
}

esp_err_t inter_mcu_send_mod_slot(uint32_t request_id,
                                  uint8_t voice_slot,
                                  uint32_t voice_id,
                                  uint32_t revision,
                                  uint8_t mod_slot_index,
                                  uint8_t source,
                                  uint8_t dest,
                                  int16_t depth,
                                  uint8_t curve,
                                  uint8_t flags) {
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    WaveX::Protocol::VoiceOpMessage msg(
        request_id, voice_slot, mod_slot_index, source, dest, depth, curve, flags);
    msg.voice_id = voice_id;
    msg.revision = revision;
    const int result = send_link_message(WaveX::Protocol::MSG_VOICE_OP, &msg, sizeof(msg));
    return result >= 0 ? ESP_OK : ESP_FAIL;
}

void inter_mcu_handle_sample_stop_response(bool success) {
    ESP_LOGI("InterMCU", "inter_mcu_handle_sample_stop_response: success=%d", success ? 1 : 0);
    if (s_statistics) {
        s_statistics->invoke_sample_status_callback(
            0, 0, 0, 0, 0);  // sample_id=0, state=0 (stopped)
    } else {
        ESP_LOGE("InterMCU", "s_statistics is NULL in handle_sample_stop_response");
    }
}

namespace {
portMUX_TYPE s_seq_snapshot_lock = portMUX_INITIALIZER_UNLOCKED;
WaveX::Protocol::SeqPatternSyncMessage s_seq_page;
WaveX::Protocol::SeqPlayheadMessage s_seq_playhead;
bool s_seq_page_valid = false;
bool s_seq_playhead_valid = false;
}  // namespace

esp_err_t inter_mcu_send_mix_op(uint8_t op, uint8_t track, uint16_t value) {
    const WaveX::Protocol::MixOpMessage message(op, track, value);
    return send_link_message(WaveX::Protocol::MSG_MIX_OP, &message, sizeof(message)) >= 0
               ? ESP_OK
               : ESP_FAIL;
}

esp_err_t inter_mcu_send_midi_cc(const WaveX::Protocol::MidiCcMessage& message) {
    if (!WaveX::Protocol::IsValidMidiCc(message))
        return ESP_ERR_INVALID_ARG;
    return send_link_message(WaveX::Protocol::MSG_MIDI_CC, &message, sizeof(message)) >= 0
               ? ESP_OK
               : ESP_FAIL;
}
esp_err_t inter_mcu_send_midi_pressure(const WaveX::Protocol::MidiPressureMessage& message) {
    if (!WaveX::Protocol::IsValidMidiPressure(message))
        return ESP_ERR_INVALID_ARG;
    return send_link_message(WaveX::Protocol::MSG_MIDI_PRESSURE, &message, sizeof(message)) >= 0
               ? ESP_OK
               : ESP_FAIL;
}

esp_err_t inter_mcu_send_midi_program(const WaveX::Protocol::MidiProgramMessage& message) {
    if (!WaveX::Protocol::IsValidMidiProgram(message))
        return ESP_ERR_INVALID_ARG;
    return send_link_message(WaveX::Protocol::MSG_MIDI_PROGRAM, &message, sizeof(message)) >= 0
               ? ESP_OK
               : ESP_FAIL;
}

esp_err_t inter_mcu_send_midi_clock(const WaveX::Protocol::MidiClockEventMessage& message) {
    if (!WaveX::Protocol::IsValidMidiClockEvent(message))
        return ESP_ERR_INVALID_ARG;
    return send_link_message(WaveX::Protocol::MSG_MIDI_CLOCK_EVENT, &message, sizeof(message)) >= 0
               ? ESP_OK
               : ESP_FAIL;
}

esp_err_t inter_mcu_send_seq_transport(const WaveX::Protocol::SeqTransportMessage& message) {
    return send_link_message(WaveX::Protocol::MSG_SEQ_TRANSPORT, &message, sizeof(message)) >= 0
               ? ESP_OK
               : ESP_FAIL;
}

esp_err_t inter_mcu_send_seq_pattern_op(const WaveX::Protocol::SeqPatternOpMessage& message) {
    return send_link_message(WaveX::Protocol::MSG_SEQ_PATTERN_OP, &message, sizeof(message)) >= 0
               ? ESP_OK
               : ESP_FAIL;
}

esp_err_t inter_mcu_request_seq_page(const WaveX::Protocol::SeqPatternRequestMessage& request) {
    if (!WaveX::Protocol::IsValidSeqPatternRequest(request))
        return ESP_ERR_INVALID_ARG;
    return send_link_message(WaveX::Protocol::MSG_SEQ_PATTERN_SYNC, &request, sizeof(request)) >= 0
               ? ESP_OK
               : ESP_FAIL;
}

void inter_mcu_store_seq_page(const WaveX::Protocol::SeqPatternSyncMessage& page) {
    taskENTER_CRITICAL(&s_seq_snapshot_lock);
    s_seq_page = page;
    s_seq_page_valid = true;
    taskEXIT_CRITICAL(&s_seq_snapshot_lock);
}

void inter_mcu_store_seq_playhead(const WaveX::Protocol::SeqPlayheadMessage& playhead) {
    taskENTER_CRITICAL(&s_seq_snapshot_lock);
    s_seq_playhead = playhead;
    s_seq_playhead_valid = true;
    taskEXIT_CRITICAL(&s_seq_snapshot_lock);
}

bool inter_mcu_get_seq_page(WaveX::Protocol::SeqPatternSyncMessage* out) {
    if (!out)
        return false;
    taskENTER_CRITICAL(&s_seq_snapshot_lock);
    const bool valid = s_seq_page_valid;
    if (valid)
        *out = s_seq_page;
    taskEXIT_CRITICAL(&s_seq_snapshot_lock);
    return valid;
}

bool inter_mcu_get_seq_playhead(WaveX::Protocol::SeqPlayheadMessage* out) {
    if (!out)
        return false;
    taskENTER_CRITICAL(&s_seq_snapshot_lock);
    const bool valid = s_seq_playhead_valid;
    if (valid)
        *out = s_seq_playhead;
    taskEXIT_CRITICAL(&s_seq_snapshot_lock);
    return valid;
}

namespace {
portMUX_TYPE s_voice_map_lock = portMUX_INITIALIZER_UNLOCKED;
WaveX::Protocol::VoiceZoneSyncMessage s_voice_map;
bool s_voice_map_valid = false;
}  // namespace
esp_err_t inter_mcu_send_voice_edit(const WaveX::Protocol::VoiceOpMessage& request) {
    const bool by_voice = request.op == WaveX::Protocol::VOICE_OP_SAVE ||
                          request.op == WaveX::Protocol::VOICE_OP_SET_NAME ||
                          request.op == WaveX::Protocol::VOICE_OP_SET_PAD_SAMPLE ||
                          request.op == WaveX::Protocol::VOICE_OP_GET_PAD_MAP ||
                          request.op == WaveX::Protocol::VOICE_OP_SET_TAGS ||
                          request.op == WaveX::Protocol::VOICE_OP_SET_MAP_MODE;
    if (!request.request_id ||
        (by_voice ? !WaveX::Protocol::IsValidVoiceAddress(request.slot, request.voice_id)
                  : request.slot >= 16))
        return ESP_ERR_INVALID_ARG;
    return send_link_message(WaveX::Protocol::MSG_VOICE_OP, &request, sizeof(request)) >= 0
               ? ESP_OK
               : ESP_FAIL;
}
void inter_mcu_store_voice_map(const WaveX::Protocol::VoiceZoneSyncMessage& map) {
    taskENTER_CRITICAL(&s_voice_map_lock);
    s_voice_map = map;
    s_voice_map_valid = true;
    taskEXIT_CRITICAL(&s_voice_map_lock);
}
bool inter_mcu_get_voice_map(WaveX::Protocol::VoiceZoneSyncMessage* out) {
    if (!out)
        return false;
    taskENTER_CRITICAL(&s_voice_map_lock);
    const bool valid = s_voice_map_valid;
    if (valid)
        *out = s_voice_map;
    taskEXIT_CRITICAL(&s_voice_map_lock);
    return valid;
}

namespace {
portMUX_TYPE s_seq_file_lock = portMUX_INITIALIZER_UNLOCKED;
WaveX::Protocol::SeqFileStatusMessage s_seq_file_status;
bool s_seq_file_valid = false;
portMUX_TYPE s_card_lock = portMUX_INITIALIZER_UNLOCKED;
WaveX::Protocol::CardStateMessage s_card_state;
bool s_card_valid = false;
WaveX::Protocol::CardCleanupStateMessage s_card_cleanup_state;
bool s_card_cleanup_valid = false;
}  // namespace
esp_err_t inter_mcu_send_card_op(const WaveX::Protocol::CardOpMessage& request) {
    if (!WaveX::Protocol::IsValidCardOp(request))
        return ESP_ERR_INVALID_ARG;
    return send_link_message(WaveX::Protocol::MSG_CARD_OP, &request, sizeof(request)) >= 0
               ? ESP_OK
               : ESP_FAIL;
}
void inter_mcu_store_card_state(const WaveX::Protocol::CardStateMessage& state) {
    if (!WaveX::Protocol::IsValidCardState(state))
        return;
    taskENTER_CRITICAL(&s_card_lock);
    s_card_state = state;
    s_card_valid = true;
    taskEXIT_CRITICAL(&s_card_lock);
}
bool inter_mcu_get_card_state(WaveX::Protocol::CardStateMessage* out) {
    if (!out)
        return false;
    taskENTER_CRITICAL(&s_card_lock);
    const bool valid = s_card_valid;
    if (valid)
        *out = s_card_state;
    taskEXIT_CRITICAL(&s_card_lock);
    return valid;
}
esp_err_t inter_mcu_send_card_cleanup_op(const WaveX::Protocol::CardCleanupOpMessage& request) {
    if (!WaveX::Protocol::IsValidCardCleanupOp(request))
        return ESP_ERR_INVALID_ARG;
    return send_link_message(WaveX::Protocol::MSG_CARD_CLEANUP_OP, &request, sizeof(request)) >= 0
               ? ESP_OK
               : ESP_FAIL;
}
void inter_mcu_store_card_cleanup_state(const WaveX::Protocol::CardCleanupStateMessage& state) {
    if (!WaveX::Protocol::IsValidCardCleanupState(state))
        return;
    taskENTER_CRITICAL(&s_card_lock);
    s_card_cleanup_state = state;
    s_card_cleanup_valid = true;
    taskEXIT_CRITICAL(&s_card_lock);
}
bool inter_mcu_get_card_cleanup_state(WaveX::Protocol::CardCleanupStateMessage* out) {
    if (!out)
        return false;
    taskENTER_CRITICAL(&s_card_lock);
    const bool valid = s_card_cleanup_valid;
    if (valid)
        *out = s_card_cleanup_state;
    taskEXIT_CRITICAL(&s_card_lock);
    return valid;
}
esp_err_t inter_mcu_send_seq_file_op(const WaveX::Protocol::SeqFileOpMessage& request) {
    if (!WaveX::Protocol::IsValidSeqFileOp(request))
        return ESP_ERR_INVALID_ARG;
    return send_link_message(WaveX::Protocol::MSG_SEQ_FILE_OP, &request, sizeof(request)) >= 0
               ? ESP_OK
               : ESP_FAIL;
}
void inter_mcu_store_seq_file_status(const WaveX::Protocol::SeqFileStatusMessage& status) {
    taskENTER_CRITICAL(&s_seq_file_lock);
    s_seq_file_status = status;
    s_seq_file_valid = true;
    taskEXIT_CRITICAL(&s_seq_file_lock);
}
bool inter_mcu_get_seq_file_status(WaveX::Protocol::SeqFileStatusMessage* out) {
    if (!out)
        return false;
    taskENTER_CRITICAL(&s_seq_file_lock);
    const bool valid = s_seq_file_valid;
    if (valid)
        *out = s_seq_file_status;
    taskEXIT_CRITICAL(&s_seq_file_lock);
    return valid;
}

namespace {
portMUX_TYPE s_oscillator_lock = portMUX_INITIALIZER_UNLOCKED;
WaveX::Protocol::VoiceOscSyncMessage s_oscillator;
bool s_oscillator_valid = false;
}  // namespace
esp_err_t inter_mcu_send_oscillator(const WaveX::Protocol::VoiceOscOpMessage& request) {
    if (!WaveX::Protocol::IsValidVoiceOscOp(request))
        return ESP_ERR_INVALID_ARG;
    return send_link_message(WaveX::Protocol::MSG_VOICE_OSC_OP, &request, sizeof(request)) >= 0
               ? ESP_OK
               : ESP_FAIL;
}
void inter_mcu_store_oscillator(const WaveX::Protocol::VoiceOscSyncMessage& state) {
    taskENTER_CRITICAL(&s_oscillator_lock);
    s_oscillator = state;
    s_oscillator_valid = true;
    taskEXIT_CRITICAL(&s_oscillator_lock);
}
bool inter_mcu_get_oscillator(WaveX::Protocol::VoiceOscSyncMessage* out) {
    if (!out)
        return false;
    taskENTER_CRITICAL(&s_oscillator_lock);
    const bool valid = s_oscillator_valid;
    if (valid)
        *out = s_oscillator;
    taskEXIT_CRITICAL(&s_oscillator_lock);
    return valid;
}

namespace {
portMUX_TYPE s_allocation_lock = portMUX_INITIALIZER_UNLOCKED;
WaveX::Protocol::AllocationSyncMessage s_allocation;
bool s_allocation_valid = false;
}  // namespace
esp_err_t inter_mcu_send_allocation(const WaveX::Protocol::AllocationOpMessage& request) {
    if (!WaveX::Protocol::IsValidAllocationOp(request))
        return ESP_ERR_INVALID_ARG;
    return send_link_message(WaveX::Protocol::MSG_ALLOC_OP, &request, sizeof(request)) >= 0
               ? ESP_OK
               : ESP_FAIL;
}
void inter_mcu_store_allocation(const WaveX::Protocol::AllocationSyncMessage& state) {
    if (!WaveX::Protocol::IsValidAllocationSync(state))
        return;
    taskENTER_CRITICAL(&s_allocation_lock);
    s_allocation = state;
    s_allocation_valid = true;
    taskEXIT_CRITICAL(&s_allocation_lock);
}
bool inter_mcu_get_allocation(WaveX::Protocol::AllocationSyncMessage* out) {
    if (!out)
        return false;
    taskENTER_CRITICAL(&s_allocation_lock);
    const bool valid = s_allocation_valid;
    if (valid)
        *out = s_allocation;
    taskEXIT_CRITICAL(&s_allocation_lock);
    return valid;
}

namespace {
portMUX_TYPE s_voice_edit_lock = portMUX_INITIALIZER_UNLOCKED;
WaveX::Protocol::VoiceEditSyncMessage s_voice_edit;
bool s_voice_edit_valid = false;
}  // namespace
esp_err_t inter_mcu_send_voice_edit(const WaveX::Protocol::VoiceEditOpMessage& request) {
    if (!WaveX::Protocol::IsValidVoiceEditOp(request))
        return ESP_ERR_INVALID_ARG;
#if WAVEX_LINK_LATENCY_PROFILE_ENABLED && defined(ESP_PLATFORM)
    const int64_t started_us = esp_timer_get_time();
#endif
    const int result =
        send_link_message(WaveX::Protocol::MSG_VOICE_EDIT_OP, &request, sizeof(request));
#if WAVEX_LINK_LATENCY_PROFILE_ENABLED && defined(ESP_PLATFORM)
    // Print after admission; the timestamp precedes queueing. Correlate by
    // request ID/track offline, so the UI and RX tasks share no profiling state.
    ESP_LOGI(TAG,
             "LINK_LATENCY TX us=%lld id=%lu track=%u op=%u result=%d",
             static_cast<long long>(started_us),
             static_cast<unsigned long>(request.request_id),
             request.track,
             request.op,
             result);
#endif
    return result >= 0 ? ESP_OK : ESP_FAIL;
}
void inter_mcu_store_voice_edit(const WaveX::Protocol::VoiceEditSyncMessage& state) {
#if WAVEX_LINK_LATENCY_PROFILE_ENABLED && defined(ESP_PLATFORM)
    // This is a control round trip through backend processing, not one-way
    // wire latency or time until the audio callback applies the value.
    const int64_t received_us = esp_timer_get_time();
    ESP_LOGI(TAG,
             "LINK_LATENCY RX us=%lld id=%lu track=%u completed=%lu valid=%u busy=%u error=%u",
             static_cast<long long>(received_us),
             static_cast<unsigned long>(state.request_id),
             state.track,
             static_cast<unsigned long>(state.completed_request_id),
             state.valid,
             state.busy,
             state.error);
#endif
    taskENTER_CRITICAL(&s_voice_edit_lock);
    s_voice_edit = state;
    s_voice_edit_valid = true;
    taskEXIT_CRITICAL(&s_voice_edit_lock);
}
bool inter_mcu_get_voice_edit(WaveX::Protocol::VoiceEditSyncMessage* out) {
    if (!out)
        return false;
    taskENTER_CRITICAL(&s_voice_edit_lock);
    const bool valid = s_voice_edit_valid;
    if (valid)
        *out = s_voice_edit;
    taskEXIT_CRITICAL(&s_voice_edit_lock);
    return valid;
}

namespace {
portMUX_TYPE s_modulator_lock = portMUX_INITIALIZER_UNLOCKED;
WaveX::Protocol::VoiceModSyncMessage s_modulator;
bool s_modulator_valid = false;
}  // namespace
esp_err_t inter_mcu_send_modulator(const WaveX::Protocol::VoiceModOpMessage& request) {
    if (!WaveX::Protocol::IsValidVoiceModOp(request))
        return ESP_ERR_INVALID_ARG;
    return send_link_message(WaveX::Protocol::MSG_VOICE_MOD_OP, &request, sizeof(request)) >= 0
               ? ESP_OK
               : ESP_FAIL;
}
void inter_mcu_store_modulator(const WaveX::Protocol::VoiceModSyncMessage& state) {
    taskENTER_CRITICAL(&s_modulator_lock);
    s_modulator = state;
    s_modulator_valid = true;
    taskEXIT_CRITICAL(&s_modulator_lock);
}
bool inter_mcu_get_modulator(WaveX::Protocol::VoiceModSyncMessage* out) {
    if (!out)
        return false;
    taskENTER_CRITICAL(&s_modulator_lock);
    const bool valid = s_modulator_valid;
    if (valid)
        *out = s_modulator;
    taskEXIT_CRITICAL(&s_modulator_lock);
    return valid;
}

namespace {
portMUX_TYPE s_global_lfo_lock = portMUX_INITIALIZER_UNLOCKED;
WaveX::Protocol::GlobalLfoSyncMessage s_global_lfo;
bool s_global_lfo_valid = false;
}  // namespace
esp_err_t inter_mcu_send_global_lfo(const WaveX::Protocol::GlobalLfoOpMessage& request) {
    if (!WaveX::Protocol::IsValidGlobalLfoOp(request))
        return ESP_ERR_INVALID_ARG;
    return send_link_message(WaveX::Protocol::MSG_GLOBAL_LFO_OP, &request, sizeof(request)) >= 0
               ? ESP_OK
               : ESP_FAIL;
}
void inter_mcu_store_global_lfo(const WaveX::Protocol::GlobalLfoSyncMessage& state) {
    taskENTER_CRITICAL(&s_global_lfo_lock);
    s_global_lfo = state;
    s_global_lfo_valid = true;
    taskEXIT_CRITICAL(&s_global_lfo_lock);
}
bool inter_mcu_get_global_lfo(WaveX::Protocol::GlobalLfoSyncMessage* out) {
    if (!out)
        return false;
    taskENTER_CRITICAL(&s_global_lfo_lock);
    const bool valid = s_global_lfo_valid;
    if (valid)
        *out = s_global_lfo;
    taskEXIT_CRITICAL(&s_global_lfo_lock);
    return valid;
}
namespace {
portMUX_TYPE s_voice_arp_lock = portMUX_INITIALIZER_UNLOCKED;
WaveX::Protocol::VoiceArpSyncMessage s_voice_arp;
bool s_voice_arp_valid = false;
}  // namespace
esp_err_t inter_mcu_send_voice_arp(const WaveX::Protocol::VoiceArpOpMessage& request) {
    if (!WaveX::Protocol::IsValidVoiceArpOp(request))
        return ESP_ERR_INVALID_ARG;
    return send_link_message(WaveX::Protocol::MSG_VOICE_ARP_OP, &request, sizeof(request)) >= 0
               ? ESP_OK
               : ESP_FAIL;
}
void inter_mcu_store_voice_arp(const WaveX::Protocol::VoiceArpSyncMessage& state) {
    taskENTER_CRITICAL(&s_voice_arp_lock);
    s_voice_arp = state;
    s_voice_arp_valid = true;
    taskEXIT_CRITICAL(&s_voice_arp_lock);
}
bool inter_mcu_get_voice_arp(WaveX::Protocol::VoiceArpSyncMessage* out) {
    if (!out)
        return false;
    taskENTER_CRITICAL(&s_voice_arp_lock);
    const bool valid = s_voice_arp_valid;
    if (valid)
        *out = s_voice_arp;
    taskEXIT_CRITICAL(&s_voice_arp_lock);
    return valid;
}
namespace {
portMUX_TYPE s_voice_lfo_lock = portMUX_INITIALIZER_UNLOCKED;
WaveX::Protocol::VoiceLfoSyncMessage s_voice_lfo;
bool s_voice_lfo_valid = false;
}  // namespace
esp_err_t inter_mcu_send_voice_lfo(const WaveX::Protocol::VoiceLfoOpMessage& request) {
    if (!WaveX::Protocol::IsValidVoiceLfoOp(request))
        return ESP_ERR_INVALID_ARG;
    return send_link_message(WaveX::Protocol::MSG_VOICE_LFO_OP, &request, sizeof(request)) >= 0
               ? ESP_OK
               : ESP_FAIL;
}
void inter_mcu_store_voice_lfo(const WaveX::Protocol::VoiceLfoSyncMessage& state) {
    taskENTER_CRITICAL(&s_voice_lfo_lock);
    s_voice_lfo = state;
    s_voice_lfo_valid = true;
    taskEXIT_CRITICAL(&s_voice_lfo_lock);
}
bool inter_mcu_get_voice_lfo(WaveX::Protocol::VoiceLfoSyncMessage* out) {
    if (!out)
        return false;
    taskENTER_CRITICAL(&s_voice_lfo_lock);
    const bool valid = s_voice_lfo_valid;
    if (valid)
        *out = s_voice_lfo;
    taskEXIT_CRITICAL(&s_voice_lfo_lock);
    return valid;
}

namespace {
portMUX_TYPE s_key_map_lock = portMUX_INITIALIZER_UNLOCKED;
WaveX::Protocol::VoiceKeyMapSyncMessage s_key_map;
bool s_key_map_valid = false;
}  // namespace
esp_err_t inter_mcu_send_key_map(const WaveX::Protocol::VoiceKeyMapOpMessage& request) {
    if (!WaveX::Protocol::IsValidKeyMapOp(request))
        return ESP_ERR_INVALID_ARG;
    return send_link_message(WaveX::Protocol::MSG_VOICE_KEY_MAP_OP, &request, sizeof(request)) >= 0
               ? ESP_OK
               : ESP_FAIL;
}
void inter_mcu_store_key_map(const WaveX::Protocol::VoiceKeyMapSyncMessage& state) {
    taskENTER_CRITICAL(&s_key_map_lock);
    s_key_map = state;
    s_key_map_valid = true;
    taskEXIT_CRITICAL(&s_key_map_lock);
}
bool inter_mcu_get_key_map(WaveX::Protocol::VoiceKeyMapSyncMessage* out) {
    if (!out)
        return false;
    taskENTER_CRITICAL(&s_key_map_lock);
    const bool valid = s_key_map_valid;
    if (valid)
        *out = s_key_map;
    taskEXIT_CRITICAL(&s_key_map_lock);
    return valid;
}

namespace {
portMUX_TYPE s_pad_sound_lock = portMUX_INITIALIZER_UNLOCKED;
WaveX::Protocol::VoicePadSoundSyncMessage s_pad_sound;
bool s_pad_sound_valid = false;
}  // namespace
esp_err_t inter_mcu_send_pad_sound(const WaveX::Protocol::VoicePadSoundOpMessage& request) {
    if (!WaveX::Protocol::IsValidPadSoundOp(request))
        return ESP_ERR_INVALID_ARG;
    return send_link_message(WaveX::Protocol::MSG_VOICE_PAD_SOUND_OP, &request, sizeof(request)) >=
                   0
               ? ESP_OK
               : ESP_FAIL;
}
void inter_mcu_store_pad_sound(const WaveX::Protocol::VoicePadSoundSyncMessage& state) {
    taskENTER_CRITICAL(&s_pad_sound_lock);
    s_pad_sound = state;
    s_pad_sound_valid = true;
    taskEXIT_CRITICAL(&s_pad_sound_lock);
}
bool inter_mcu_get_pad_sound(WaveX::Protocol::VoicePadSoundSyncMessage* out) {
    if (!out)
        return false;
    taskENTER_CRITICAL(&s_pad_sound_lock);
    const bool valid = s_pad_sound_valid;
    if (valid)
        *out = s_pad_sound;
    taskEXIT_CRITICAL(&s_pad_sound_lock);
    return valid;
}

namespace {
portMUX_TYPE s_mix_meters_lock = portMUX_INITIALIZER_UNLOCKED;
WaveX::Protocol::MixMetersMessage s_mix_meters;
int64_t s_mix_meters_at = 0;
bool s_mix_meters_valid = false;
portMUX_TYPE s_mix_state_lock = portMUX_INITIALIZER_UNLOCKED;
WaveX::Protocol::MixStateMessage s_mix_state;
bool s_mix_state_valid = false;
portMUX_TYPE s_track_state_lock = portMUX_INITIALIZER_UNLOCKED;
WaveX::Protocol::TrackStateMessage s_track_state;
bool s_track_state_valid = false;
}  // namespace
esp_err_t inter_mcu_set_track_mix(const WaveX::Protocol::MixOpMessage& message) {
    using namespace WaveX::Protocol;
    if (message.track >= 16 ||
        (message.op != MIX_OP_SET_GAIN && message.op != MIX_OP_SET_PAN &&
         message.op != MIX_OP_SET_MUTE) ||
        (message.op == MIX_OP_SET_GAIN && message.value > 6600) ||
        (message.op == MIX_OP_SET_MUTE && message.value > 1))
        return ESP_ERR_INVALID_ARG;
    return send_link_message(MSG_MIX_OP, &message, sizeof(message)) >= 0 ? ESP_OK : ESP_FAIL;
}
void inter_mcu_store_mix_meters(const WaveX::Protocol::MixMetersMessage& meters) {
    const int64_t now = esp_timer_get_time();
    taskENTER_CRITICAL(&s_mix_meters_lock);
    s_mix_meters = meters;
    s_mix_meters_at = now;
    s_mix_meters_valid = true;
    taskEXIT_CRITICAL(&s_mix_meters_lock);
}
bool inter_mcu_get_mix_meters(WaveX::Protocol::MixMetersMessage* out) {
    if (!out)
        return false;
    const int64_t now = esp_timer_get_time();
    taskENTER_CRITICAL(&s_mix_meters_lock);
    const bool valid = s_mix_meters_valid && now - s_mix_meters_at < 200000;
    if (valid)
        *out = s_mix_meters;
    taskEXIT_CRITICAL(&s_mix_meters_lock);
    return valid;
}
esp_err_t inter_mcu_request_mix_state(const WaveX::Protocol::MixStateRequest& request) {
    if (!request.request_id ||
        (request.track >= 16 && request.track != WaveX::Protocol::MIX_MASTER_TRACK))
        return ESP_ERR_INVALID_ARG;
    return send_link_message(WaveX::Protocol::MSG_MIX_STATE_REQ, &request, sizeof(request)) >= 0
               ? ESP_OK
               : ESP_FAIL;
}
void inter_mcu_store_mix_state(const WaveX::Protocol::MixStateMessage& state) {
    if (!WaveX::Protocol::IsValidMixState(state))
        return;
    taskENTER_CRITICAL(&s_mix_state_lock);
    s_mix_state = state;
    s_mix_state_valid = true;
    taskEXIT_CRITICAL(&s_mix_state_lock);
}
bool inter_mcu_get_mix_state(WaveX::Protocol::MixStateMessage* out) {
    if (!out)
        return false;
    taskENTER_CRITICAL(&s_mix_state_lock);
    const bool valid = s_mix_state_valid;
    if (valid)
        *out = s_mix_state;
    taskEXIT_CRITICAL(&s_mix_state_lock);
    return valid;
}
esp_err_t inter_mcu_request_track_state(const WaveX::Protocol::TrackStateRequest& request) {
    if (!request.request_id || request.track >= 16)
        return ESP_ERR_INVALID_ARG;
    return send_link_message(WaveX::Protocol::MSG_TRACK_STATE_REQ, &request, sizeof(request)) >= 0
               ? ESP_OK
               : ESP_FAIL;
}
void inter_mcu_store_track_state(const WaveX::Protocol::TrackStateMessage& state) {
    taskENTER_CRITICAL(&s_track_state_lock);
    s_track_state = state;
    s_track_state_valid = true;
    taskEXIT_CRITICAL(&s_track_state_lock);
}
bool inter_mcu_get_track_state(WaveX::Protocol::TrackStateMessage* out) {
    if (!out)
        return false;
    taskENTER_CRITICAL(&s_track_state_lock);
    const bool valid = s_track_state_valid;
    if (valid)
        *out = s_track_state;
    taskEXIT_CRITICAL(&s_track_state_lock);
    return valid;
}

namespace {
portMUX_TYPE s_sample_seam_lock = portMUX_INITIALIZER_UNLOCKED;
WaveX::Protocol::SampleSeamStatus s_sample_seam_status;
bool s_sample_seam_valid = false;
portMUX_TYPE s_sample_process_lock = portMUX_INITIALIZER_UNLOCKED;
WaveX::Protocol::SampleProcessStatusMessage s_sample_process_status;
bool s_sample_process_valid = false;
portMUX_TYPE s_sample_file_lock = portMUX_INITIALIZER_UNLOCKED;
WaveX::Protocol::SampleFileStatusMessage s_sample_file_status;
bool s_sample_file_valid = false;
portMUX_TYPE s_project_lock = portMUX_INITIALIZER_UNLOCKED;
WaveX::Protocol::ProjectStatusMessage s_project_status;
bool s_project_valid = false;
uint32_t s_project_reset_completion = 0;
std::atomic<uint32_t> s_project_load_revision{0};
}  // namespace
esp_err_t inter_mcu_send_project_op(const WaveX::Protocol::ProjectOpMessage& request) {
    if (!WaveX::Protocol::IsValidProjectOp(request))
        return ESP_ERR_INVALID_ARG;
    return send_link_message(WaveX::Protocol::MSG_PROJECT_OP, &request, sizeof(request)) >= 0
               ? ESP_OK
               : ESP_FAIL;
}
esp_err_t inter_mcu_send_sample_seam_request(const WaveX::Protocol::SampleSeamRequest& request) {
    if (!WaveX::Protocol::SameBackendSession(request.expected.backend_session,
                                             inter_mcu_sample_session().boot))
        return ESP_ERR_INVALID_STATE;
    if (!WaveX::Protocol::IsValidSampleSeamRequest(request))
        return ESP_ERR_INVALID_ARG;
    return send_link_message(WaveX::Protocol::MSG_SAMPLE_SEAM_REQ, &request, sizeof(request)) >= 0
               ? ESP_OK
               : ESP_FAIL;
}
void inter_mcu_store_sample_seam_status(const WaveX::Protocol::SampleSeamStatus& status) {
    if (!WaveX::Protocol::IsValidSampleSeamStatus(status))
        return;
    taskENTER_CRITICAL(&s_sample_seam_lock);
    s_sample_seam_status = status;
    s_sample_seam_valid = true;
    taskEXIT_CRITICAL(&s_sample_seam_lock);
}
bool inter_mcu_get_sample_seam_status(WaveX::Protocol::SampleSeamStatus* out) {
    if (!out)
        return false;
    taskENTER_CRITICAL(&s_sample_seam_lock);
    const bool valid = s_sample_seam_valid;
    if (valid)
        *out = s_sample_seam_status;
    taskEXIT_CRITICAL(&s_sample_seam_lock);
    return valid && WaveX::Protocol::SameBackendSession(out->backend_session,
                                                        inter_mcu_sample_session().boot);
}
esp_err_t inter_mcu_send_sample_file_op(const WaveX::Protocol::SampleFileOpMessage& request) {
    if (!WaveX::Protocol::IsValidSampleFileOp(request))
        return ESP_ERR_INVALID_ARG;
    return send_link_message(WaveX::Protocol::MSG_SAMPLE_FILE_OP, &request, sizeof(request)) >= 0
               ? ESP_OK
               : ESP_FAIL;
}
void inter_mcu_store_sample_file_status(const WaveX::Protocol::SampleFileStatusMessage& status) {
    if (!WaveX::Protocol::IsValidSampleFileStatus(status))
        return;
    taskENTER_CRITICAL(&s_sample_file_lock);
    s_sample_file_status = status;
    s_sample_file_valid = true;
    taskEXIT_CRITICAL(&s_sample_file_lock);
}
bool inter_mcu_get_sample_file_status(WaveX::Protocol::SampleFileStatusMessage* out) {
    if (!out)
        return false;
    taskENTER_CRITICAL(&s_sample_file_lock);
    const bool valid = s_sample_file_valid;
    if (valid)
        *out = s_sample_file_status;
    taskEXIT_CRITICAL(&s_sample_file_lock);
    return valid;
}
esp_err_t inter_mcu_send_sample_process_op(const WaveX::Protocol::SampleProcessOpMessage& request) {
    if (!WaveX::Protocol::IsValidSampleProcessOp(request))
        return ESP_ERR_INVALID_ARG;
    return send_link_message(WaveX::Protocol::MSG_SAMPLE_PROCESS_OP, &request, sizeof(request)) >= 0
               ? ESP_OK
               : ESP_FAIL;
}
void inter_mcu_store_sample_process_status(
    const WaveX::Protocol::SampleProcessStatusMessage& status) {
    if (!WaveX::Protocol::IsValidSampleProcessStatus(status))
        return;
    taskENTER_CRITICAL(&s_sample_process_lock);
    s_sample_process_status = status;
    s_sample_process_valid = true;
    taskEXIT_CRITICAL(&s_sample_process_lock);
}
bool inter_mcu_get_sample_process_status(WaveX::Protocol::SampleProcessStatusMessage* out) {
    if (!out)
        return false;
    taskENTER_CRITICAL(&s_sample_process_lock);
    const bool valid = s_sample_process_valid;
    if (valid)
        *out = s_sample_process_status;
    taskEXIT_CRITICAL(&s_sample_process_lock);
    return valid;
}
void inter_mcu_store_project_status(const WaveX::Protocol::ProjectStatusMessage& status) {
    using namespace WaveX::Protocol;
    if (!IsValidProjectStatus(status))
        return;
    bool reset_samples = false, sounds_cleared = false;
    taskENTER_CRITICAL(&s_project_lock);
    s_project_status = status;
    s_project_valid = true;
    if (status.completed_request_id && status.completed_request_id != s_project_reset_completion &&
        (status.error == PROJECT_OK || status.error == PROJECT_PARTIAL) &&
        (status.completed_op == PROJECT_LOAD || status.completed_op == PROJECT_NEW)) {
        s_project_reset_completion = status.completed_request_id;
        reset_samples = true;
    } else if (status.completed_request_id &&
               status.completed_request_id != s_project_reset_completion &&
               status.error == PROJECT_OK && status.completed_op == PROJECT_CLEAR_SOUNDS) {
        // Clear all sounds: every Voice and Preset is gone, so views that read the Pools
        // re-ask. No sample was unloaded, so the sample caches stay valid.
        s_project_reset_completion = status.completed_request_id;
        sounds_cleared = true;
    }
    taskEXIT_CRITICAL(&s_project_lock);
    if (sounds_cleared)
        s_pool_revision.fetch_add(1, std::memory_order_relaxed);
    if (reset_samples) {
        s_project_load_revision.fetch_add(1, std::memory_order_release);
        // A retained PCM id can now have different Project-owned markers.
        // Invalidate display caches after commit; each view requests fresh data.
        // Locks stay unnested, matching the normal metadata cache paths.
        taskENTER_CRITICAL(&s_meta_lock);
        for (auto& valid: s_meta_valid)
            valid = false;
        s_meta_newest_id = 0;
        taskEXIT_CRITICAL(&s_meta_lock);
        taskENTER_CRITICAL(&s_meta_page_lock);
        s_meta_page_valid = false;
        s_meta_page_n = 0;
        taskEXIT_CRITICAL(&s_meta_page_lock);
        s_pool_revision.fetch_add(1, std::memory_order_relaxed);
        s_cache_revision.fetch_add(1, std::memory_order_relaxed);
    }
}
uint32_t inter_mcu_project_load_revision() {
    return s_project_load_revision.load(std::memory_order_acquire);
}

bool inter_mcu_get_project_status(WaveX::Protocol::ProjectStatusMessage* out) {
    if (!out)
        return false;
    taskENTER_CRITICAL(&s_project_lock);
    const bool valid = s_project_valid;
    if (valid)
        *out = s_project_status;
    taskEXIT_CRITICAL(&s_project_lock);
    return valid;
}

namespace {
portMUX_TYPE s_seq_slot_lock = portMUX_INITIALIZER_UNLOCKED;
WaveX::Protocol::SeqSlotStatusMessage s_seq_slot_status;
bool s_seq_slot_valid = false;
}  // namespace
esp_err_t inter_mcu_send_seq_slot_op(const WaveX::Protocol::SeqSlotOpMessage& request) {
    if (!WaveX::Protocol::IsValidSeqSlotOp(request))
        return ESP_ERR_INVALID_ARG;
    return send_link_message(WaveX::Protocol::MSG_SEQ_SLOT_OP, &request, sizeof(request)) >= 0
               ? ESP_OK
               : ESP_FAIL;
}
void inter_mcu_store_seq_slot_status(const WaveX::Protocol::SeqSlotStatusMessage& status) {
    if (!WaveX::Protocol::IsValidSeqSlotStatus(status))
        return;
    taskENTER_CRITICAL(&s_seq_slot_lock);
    s_seq_slot_status = status;
    s_seq_slot_valid = true;
    taskEXIT_CRITICAL(&s_seq_slot_lock);
}
bool inter_mcu_get_seq_slot_status(WaveX::Protocol::SeqSlotStatusMessage* out) {
    if (!out)
        return false;
    taskENTER_CRITICAL(&s_seq_slot_lock);
    const bool valid = s_seq_slot_valid;
    if (valid)
        *out = s_seq_slot_status;
    taskEXIT_CRITICAL(&s_seq_slot_lock);
    return valid;
}

namespace {
portMUX_TYPE s_notes_page_lock = portMUX_INITIALIZER_UNLOCKED;
WaveX::Protocol::SeqNotesMessage s_notes_page;
bool s_notes_page_valid = false;
}  // namespace
esp_err_t inter_mcu_request_seq_notes(const WaveX::Protocol::SeqPatternRequestMessage& request) {
    if (!WaveX::Protocol::IsValidSeqNotesRequest(request))
        return ESP_ERR_INVALID_ARG;
    return send_link_message(WaveX::Protocol::MSG_SEQ_NOTES, &request, sizeof(request)) >= 0
               ? ESP_OK
               : ESP_FAIL;
}
void inter_mcu_store_seq_notes(const WaveX::Protocol::SeqNotesMessage& page) {
    if (!WaveX::Protocol::IsValidSeqNotes(page))
        return;
    taskENTER_CRITICAL(&s_notes_page_lock);
    s_notes_page = page;
    s_notes_page_valid = true;
    taskEXIT_CRITICAL(&s_notes_page_lock);
}
bool inter_mcu_get_seq_notes(WaveX::Protocol::SeqNotesMessage* out) {
    if (!out)
        return false;
    taskENTER_CRITICAL(&s_notes_page_lock);
    const bool valid = s_notes_page_valid;
    if (valid)
        *out = s_notes_page;
    taskEXIT_CRITICAL(&s_notes_page_lock);
    return valid;
}

namespace {
portMUX_TYPE s_scoped_page_lock = portMUX_INITIALIZER_UNLOCKED;
WaveX::Protocol::SeqSlotPageMessage s_scoped_page;
bool s_scoped_page_valid = false;
}  // namespace
esp_err_t inter_mcu_send_seq_slot_edit(const WaveX::Protocol::SeqSlotEditMessage& message) {
    if (!WaveX::Protocol::IsValidSeqSlotEdit(message))
        return ESP_ERR_INVALID_ARG;
    return send_link_message(WaveX::Protocol::MSG_SEQ_SLOT_EDIT, &message, sizeof(message)) >= 0
               ? ESP_OK
               : ESP_FAIL;
}
esp_err_t inter_mcu_request_seq_slot_page(
    const WaveX::Protocol::SeqPatternRequestMessage& request) {
    if (!WaveX::Protocol::IsValidSeqPatternRequest(request))
        return ESP_ERR_INVALID_ARG;
    return send_link_message(WaveX::Protocol::MSG_SEQ_SLOT_PAGE, &request, sizeof(request)) >= 0
               ? ESP_OK
               : ESP_FAIL;
}
void inter_mcu_store_seq_slot_page(const WaveX::Protocol::SeqSlotPageMessage& page) {
    if (!WaveX::Protocol::IsValidSeqSlotPage(page))
        return;
    taskENTER_CRITICAL(&s_scoped_page_lock);
    s_scoped_page = page;
    s_scoped_page_valid = true;
    taskEXIT_CRITICAL(&s_scoped_page_lock);
}
bool inter_mcu_get_seq_slot_page(WaveX::Protocol::SeqSlotPageMessage* out) {
    if (!out)
        return false;
    taskENTER_CRITICAL(&s_scoped_page_lock);
    const bool valid = s_scoped_page_valid;
    if (valid)
        *out = s_scoped_page;
    taskEXIT_CRITICAL(&s_scoped_page_lock);
    return valid;
}

namespace {
portMUX_TYPE s_scene_lock = portMUX_INITIALIZER_UNLOCKED;
WaveX::Protocol::SceneStatusMessage s_scene_status;
bool s_scene_valid = false;
}  // namespace
esp_err_t inter_mcu_send_scene_op(const WaveX::Protocol::SceneOpMessage& request) {
    if (!WaveX::Protocol::IsValidSceneOp(request))
        return ESP_ERR_INVALID_ARG;
    return send_link_message(WaveX::Protocol::MSG_SCENE_OP, &request, sizeof(request)) >= 0
               ? ESP_OK
               : ESP_FAIL;
}
void inter_mcu_store_scene_status(const WaveX::Protocol::SceneStatusMessage& status) {
    if (!WaveX::Protocol::IsValidSceneStatus(status))
        return;
    taskENTER_CRITICAL(&s_scene_lock);
    s_scene_status = status;
    s_scene_valid = true;
    taskEXIT_CRITICAL(&s_scene_lock);
}
bool inter_mcu_get_scene_status(WaveX::Protocol::SceneStatusMessage* out) {
    if (!out)
        return false;
    taskENTER_CRITICAL(&s_scene_lock);
    const bool valid = s_scene_valid;
    if (valid)
        *out = s_scene_status;
    taskEXIT_CRITICAL(&s_scene_lock);
    return valid;
}

namespace {
portMUX_TYPE s_seq_song_lock = portMUX_INITIALIZER_UNLOCKED;
WaveX::Protocol::SeqSongStatusMessage s_seq_song_status;
bool s_seq_song_valid = false;
}  // namespace
esp_err_t inter_mcu_send_seq_song_op(const WaveX::Protocol::SeqSongOpMessage& request) {
    if (!WaveX::Protocol::IsValidSeqSongOp(request))
        return ESP_ERR_INVALID_ARG;
    return send_link_message(WaveX::Protocol::MSG_SEQ_SONG_OP, &request, sizeof(request)) >= 0
               ? ESP_OK
               : ESP_FAIL;
}
void inter_mcu_store_seq_song_status(const WaveX::Protocol::SeqSongStatusMessage& status) {
    if (!WaveX::Protocol::IsValidSeqSongStatus(status))
        return;
    taskENTER_CRITICAL(&s_seq_song_lock);
    s_seq_song_status = status;
    s_seq_song_valid = true;
    taskEXIT_CRITICAL(&s_seq_song_lock);
}
bool inter_mcu_get_seq_song_status(WaveX::Protocol::SeqSongStatusMessage* out) {
    if (!out)
        return false;
    taskENTER_CRITICAL(&s_seq_song_lock);
    const bool valid = s_seq_song_valid;
    if (valid)
        *out = s_seq_song_status;
    taskEXIT_CRITICAL(&s_seq_song_lock);
    return valid;
}

namespace {
portMUX_TYPE s_playhead_lock = portMUX_INITIALIZER_UNLOCKED;
WaveX::Protocol::SamplePlayheadMessage s_playhead;
bool s_playhead_valid = false;
}  // namespace
uint32_t inter_mcu_request_sample_playhead(uint16_t sample_id, uint16_t generation) {
    // UI-task-owned sequence; random boot seed rejects a previous image's
    // delayed reply. Zero is reserved for send failure.
    static uint32_t sequence = esp_random();
    if (++sequence == 0)
        ++sequence;
    WaveX::Protocol::SamplePlayheadRequest request{sequence, sample_id, generation};
    if (!WaveX::Protocol::IsValidSamplePlayheadRequest(request))
        return 0;
    return send_link_message(WaveX::Protocol::MSG_SAMPLE_PLAYHEAD, &request, sizeof(request)) >= 0
               ? sequence
               : 0;
}
void inter_mcu_store_sample_playhead(const WaveX::Protocol::SamplePlayheadMessage& status) {
    if (!WaveX::Protocol::IsValidSamplePlayhead(status))
        return;
    taskENTER_CRITICAL(&s_playhead_lock);
    s_playhead = status;
    s_playhead_valid = true;
    taskEXIT_CRITICAL(&s_playhead_lock);
}
bool inter_mcu_get_sample_playhead(WaveX::Protocol::SamplePlayheadMessage* out) {
    if (!out)
        return false;
    taskENTER_CRITICAL(&s_playhead_lock);
    const bool valid = s_playhead_valid;
    if (valid)
        *out = s_playhead;
    taskEXIT_CRITICAL(&s_playhead_lock);
    return valid;
}

namespace {
// Discard Sample caches before readers request the new authoritative view,
// after a command that can free or add Sample Pool records.
void invalidate_sample_caches() {
    taskENTER_CRITICAL(&s_meta_lock);
    for (auto& valid: s_meta_valid)
        valid = false;
    s_meta_newest_id = 0;
    taskEXIT_CRITICAL(&s_meta_lock);
    taskENTER_CRITICAL(&s_meta_page_lock);
    s_meta_page_valid = false;
    s_meta_page_n = 0;
    taskEXIT_CRITICAL(&s_meta_page_lock);
    s_pool_revision.fetch_add(1, std::memory_order_relaxed);
    s_cache_revision.fetch_add(1, std::memory_order_relaxed);
}
portMUX_TYPE s_voice_pool_lock = portMUX_INITIALIZER_UNLOCKED;
WaveX::Protocol::PoolPageMessage s_voice_pool_page;
bool s_voice_pool_page_valid = false;
WaveX::Protocol::PoolStatusMessage s_voice_pool_status;
bool s_voice_pool_status_valid = false;
}  // namespace
esp_err_t inter_mcu_request_pool_page(const WaveX::Protocol::PoolPageReqMessage& request) {
    if (!WaveX::Protocol::IsValidPoolPageReq(request))
        return ESP_ERR_INVALID_ARG;
    return send_link_message(WaveX::Protocol::MSG_POOL_PAGE_REQ, &request, sizeof(request)) >= 0
               ? ESP_OK
               : ESP_FAIL;
}
void inter_mcu_store_pool_page(const WaveX::Protocol::PoolPageMessage& page) {
    if (!WaveX::Protocol::IsValidPoolPage(page))
        return;
    taskENTER_CRITICAL(&s_voice_pool_lock);
    s_voice_pool_page = page;
    s_voice_pool_page_valid = true;
    taskEXIT_CRITICAL(&s_voice_pool_lock);
}
bool inter_mcu_get_pool_page(WaveX::Protocol::PoolPageMessage* out) {
    if (!out)
        return false;
    taskENTER_CRITICAL(&s_voice_pool_lock);
    const bool valid = s_voice_pool_page_valid;
    if (valid)
        *out = s_voice_pool_page;
    taskEXIT_CRITICAL(&s_voice_pool_lock);
    return valid;
}
esp_err_t inter_mcu_send_pool_op(const WaveX::Protocol::PoolOpMessage& request) {
    if (!WaveX::Protocol::IsValidPoolOp(request))
        return ESP_ERR_INVALID_ARG;
    return send_link_message(WaveX::Protocol::MSG_POOL_OP, &request, sizeof(request)) >= 0
               ? ESP_OK
               : ESP_FAIL;
}
void inter_mcu_store_pool_status(const WaveX::Protocol::PoolStatusMessage& status) {
    using namespace WaveX::Protocol;
    if (!IsValidPoolStatus(status))
        return;
    taskENTER_CRITICAL(&s_voice_pool_lock);
    const bool fresh = !s_voice_pool_status_valid ||
                       status.request_id != s_voice_pool_status.request_id ||
                       status.op != s_voice_pool_status.op;
    s_voice_pool_status = status;
    s_voice_pool_status_valid = true;
    taskEXIT_CRITICAL(&s_voice_pool_lock);
    // Remove and Copy-over free the replaced sound's unshared samples.
    if (fresh && status.error == POOL_OK &&
        (status.op == POOL_REMOVE || status.op == POOL_DUPLICATE))
        invalidate_sample_caches();
}
bool inter_mcu_get_pool_status(WaveX::Protocol::PoolStatusMessage* out) {
    if (!out)
        return false;
    taskENTER_CRITICAL(&s_voice_pool_lock);
    const bool valid = s_voice_pool_status_valid;
    if (valid)
        *out = s_voice_pool_status;
    taskEXIT_CRITICAL(&s_voice_pool_lock);
    return valid;
}

namespace {
portMUX_TYPE s_preset_lock = portMUX_INITIALIZER_UNLOCKED;
WaveX::Protocol::PresetPageMessage s_preset_page;
bool s_preset_page_valid = false;
WaveX::Protocol::PresetStatusMessage s_preset_status;
bool s_preset_status_valid = false;
WaveX::Protocol::PresetEditSyncMessage s_preset_edit;
bool s_preset_edit_valid = false;
}  // namespace
esp_err_t inter_mcu_request_preset_page(const WaveX::Protocol::PresetPageReqMessage& request) {
    if (!WaveX::Protocol::IsValidPresetPageReq(request))
        return ESP_ERR_INVALID_ARG;
    return send_link_message(WaveX::Protocol::MSG_PRESET_PAGE_REQ, &request, sizeof(request)) >= 0
               ? ESP_OK
               : ESP_FAIL;
}
void inter_mcu_store_preset_page(const WaveX::Protocol::PresetPageMessage& page) {
    if (!WaveX::Protocol::IsValidPresetPage(page))
        return;
    taskENTER_CRITICAL(&s_preset_lock);
    s_preset_page = page;
    s_preset_page_valid = true;
    taskEXIT_CRITICAL(&s_preset_lock);
}
bool inter_mcu_get_preset_page(WaveX::Protocol::PresetPageMessage* out) {
    if (!out)
        return false;
    taskENTER_CRITICAL(&s_preset_lock);
    const bool valid = s_preset_page_valid;
    if (valid)
        *out = s_preset_page;
    taskEXIT_CRITICAL(&s_preset_lock);
    return valid;
}
esp_err_t inter_mcu_send_preset_op(const WaveX::Protocol::PresetOpMessage& request) {
    if (!WaveX::Protocol::IsValidPresetOp(request))
        return ESP_ERR_INVALID_ARG;
    return send_link_message(WaveX::Protocol::MSG_PRESET_OP, &request, sizeof(request)) >= 0
               ? ESP_OK
               : ESP_FAIL;
}
void inter_mcu_store_preset_status(const WaveX::Protocol::PresetStatusMessage& status) {
    using namespace WaveX::Protocol;
    if (!IsValidPresetStatus(status))
        return;
    taskENTER_CRITICAL(&s_preset_lock);
    s_preset_status = status;
    s_preset_status_valid = true;
    taskEXIT_CRITICAL(&s_preset_lock);
}
bool inter_mcu_get_preset_status(WaveX::Protocol::PresetStatusMessage* out) {
    if (!out)
        return false;
    taskENTER_CRITICAL(&s_preset_lock);
    const bool valid = s_preset_status_valid;
    if (valid)
        *out = s_preset_status;
    taskEXIT_CRITICAL(&s_preset_lock);
    return valid;
}
esp_err_t inter_mcu_send_preset_edit(const WaveX::Protocol::PresetEditOpMessage& request) {
    if (!WaveX::Protocol::IsValidPresetEditOp(request))
        return ESP_ERR_INVALID_ARG;
    return send_link_message(WaveX::Protocol::MSG_PRESET_EDIT_OP, &request, sizeof(request)) >= 0
               ? ESP_OK
               : ESP_FAIL;
}
void inter_mcu_store_preset_edit_sync(const WaveX::Protocol::PresetEditSyncMessage& sync) {
    if (!WaveX::Protocol::IsValidPresetEditSync(sync))
        return;
    taskENTER_CRITICAL(&s_preset_lock);
    s_preset_edit = sync;
    s_preset_edit_valid = true;
    taskEXIT_CRITICAL(&s_preset_lock);
}
bool inter_mcu_get_preset_edit_sync(WaveX::Protocol::PresetEditSyncMessage* out) {
    if (!out)
        return false;
    taskENTER_CRITICAL(&s_preset_lock);
    const bool valid = s_preset_edit_valid;
    if (valid)
        *out = s_preset_edit;
    taskEXIT_CRITICAL(&s_preset_lock);
    return valid;
}

namespace {
portMUX_TYPE s_bank_lock = portMUX_INITIALIZER_UNLOCKED;
WaveX::Protocol::BankStatusMessage s_bank_status;
bool s_bank_valid = false;
uint32_t s_bank_pool_changed = 0;
uint8_t s_bank_pool_op = 0;
WaveX::Protocol::BankImportResultMessage s_bank_import_result;
bool s_bank_import_valid = false;
}  // namespace
esp_err_t inter_mcu_send_bank_import(const WaveX::Protocol::BankImportMessage& request) {
    if (!WaveX::Protocol::IsValidBankImport(request))
        return ESP_ERR_INVALID_ARG;
    return send_link_message(WaveX::Protocol::MSG_BANK_IMPORT, &request, sizeof(request)) >= 0
               ? ESP_OK
               : ESP_FAIL;
}
esp_err_t inter_mcu_send_bank_export(const WaveX::Protocol::BankExportMessage& request) {
    if (!WaveX::Protocol::IsValidBankExport(request))
        return ESP_ERR_INVALID_ARG;
    return send_link_message(WaveX::Protocol::MSG_BANK_EXPORT, &request, sizeof(request)) >= 0
               ? ESP_OK
               : ESP_FAIL;
}
void inter_mcu_store_bank_import_result(const WaveX::Protocol::BankImportResultMessage& result) {
    if (!WaveX::Protocol::IsValidBankImportResult(result))
        return;
    taskENTER_CRITICAL(&s_bank_lock);
    s_bank_import_result = result;
    s_bank_import_valid = true;
    taskEXIT_CRITICAL(&s_bank_lock);
}
bool inter_mcu_get_bank_import_result(WaveX::Protocol::BankImportResultMessage* out) {
    if (!out)
        return false;
    taskENTER_CRITICAL(&s_bank_lock);
    const bool valid = s_bank_import_valid;
    if (valid)
        *out = s_bank_import_result;
    taskEXIT_CRITICAL(&s_bank_lock);
    return valid;
}
esp_err_t inter_mcu_send_bank_op(const WaveX::Protocol::BankOpMessage& request) {
    if (!WaveX::Protocol::IsValidBankOp(request))
        return ESP_ERR_INVALID_ARG;
    return send_link_message(WaveX::Protocol::MSG_BANK_OP, &request, sizeof(request)) >= 0
               ? ESP_OK
               : ESP_FAIL;
}
void inter_mcu_store_bank_status(const WaveX::Protocol::BankStatusMessage& status) {
    using namespace WaveX::Protocol;
    if (!IsValidBankStatus(status))
        return;
    taskENTER_CRITICAL(&s_bank_lock);
    s_bank_status = status;
    s_bank_valid = true;
    const bool pool_changed =
        (status.completed_op == BANK_PROGRAM_RECALL || status.completed_op == BANK_IMPORT_ADD ||
         status.completed_op == BANK_IMPORT_REPLACE || status.completed_op == BANK_IMPORT_ALL) &&
        (status.error == BANK_OK ||
         (status.completed_op == BANK_IMPORT_ALL && status.error == BANK_PARTIAL)) &&
        status.completed_request_id &&
        (status.completed_request_id != s_bank_pool_changed ||
         status.completed_op != s_bank_pool_op);
    if (pool_changed) {
        s_bank_pool_changed = status.completed_request_id;
        s_bank_pool_op = status.completed_op;
    }
    taskEXIT_CRITICAL(&s_bank_lock);
    if (pool_changed)
        invalidate_sample_caches();  // Replace retires Sample IDs, Add adds records
}
bool inter_mcu_get_bank_status(WaveX::Protocol::BankStatusMessage* out) {
    if (!out)
        return false;
    taskENTER_CRITICAL(&s_bank_lock);
    const bool valid = s_bank_valid;
    if (valid)
        *out = s_bank_status;
    taskEXIT_CRITICAL(&s_bank_lock);
    return valid;
}

namespace {
portMUX_TYPE s_record_lock = portMUX_INITIALIZER_UNLOCKED;
WaveX::Protocol::RecordStatusMessage s_record_status;
bool s_record_valid = false;
}  // namespace
esp_err_t inter_mcu_send_record_op(const WaveX::Protocol::RecordOpMessage& request) {
    if (!WaveX::Protocol::IsValidRecordOp(request))
        return ESP_ERR_INVALID_ARG;
    return send_link_message(WaveX::Protocol::MSG_REC_OP, &request, sizeof(request)) >= 0
               ? ESP_OK
               : ESP_FAIL;
}
void inter_mcu_store_record_status(const WaveX::Protocol::RecordStatusMessage& status) {
    if (!WaveX::Protocol::IsValidRecordStatus(status))
        return;
    taskENTER_CRITICAL(&s_record_lock);
    s_record_status = status;
    s_record_valid = true;
    taskEXIT_CRITICAL(&s_record_lock);
}
bool inter_mcu_get_record_status(WaveX::Protocol::RecordStatusMessage* out) {
    if (!out)
        return false;
    taskENTER_CRITICAL(&s_record_lock);
    const bool valid = s_record_valid;
    if (valid)
        *out = s_record_status;
    taskEXIT_CRITICAL(&s_record_lock);
    return valid;
}

namespace {
portMUX_TYPE s_lock_notice_lock = portMUX_INITIALIZER_UNLOCKED;
WaveX::Protocol::SeqLockNoticeMessage s_lock_notice;
uint64_t s_lock_notice_boot = 0;
bool s_lock_notice_pending = false;
}  // namespace
void inter_mcu_store_lock_notice(const WaveX::Protocol::SeqLockNoticeMessage& value) {
    const auto boot = inter_mcu_sample_session().boot;
    taskENTER_CRITICAL(&s_lock_notice_lock);
    s_lock_notice = value;
    s_lock_notice_boot = boot;
    s_lock_notice_pending = true;
    taskEXIT_CRITICAL(&s_lock_notice_lock);
}
bool inter_mcu_take_lock_notice(WaveX::Protocol::SeqLockNoticeMessage* out, uint64_t backend_boot) {
    if (!out)
        return false;
    taskENTER_CRITICAL(&s_lock_notice_lock);
    const bool pending =
        s_lock_notice_pending && backend_boot && s_lock_notice_boot == backend_boot;
    if (pending) {
        *out = s_lock_notice;
        s_lock_notice_pending = false;
    }
    taskEXIT_CRITICAL(&s_lock_notice_lock);
    return pending;
}

esp_err_t inter_mcu_send_browse_page_req(const WaveX::Protocol::BrowsePageRequest& request) {
    if (!s_initialized)
        return ESP_ERR_INVALID_STATE;
    if (!WaveX::Protocol::IsValidBrowsePageRequest(request))
        return ESP_ERR_INVALID_ARG;
    return send_link_message(WaveX::Protocol::MSG_BROWSE_PAGE_REQ, &request, sizeof(request)) >= 0
               ? ESP_OK
               : ESP_FAIL;
}

namespace {
portMUX_TYPE s_usb_storage_lock = portMUX_INITIALIZER_UNLOCKED;
WaveX::Protocol::UsbStorageStatusMessage s_usb_storage_status;
bool s_usb_storage_valid = false;
}  // namespace
esp_err_t inter_mcu_send_usb_storage(const WaveX::Protocol::UsbStorageOpMessage& r) {
    if (!WaveX::Protocol::IsValidUsbStorageOp(r))
        return ESP_ERR_INVALID_ARG;
    return send_link_message(WaveX::Protocol::MSG_USB_STORAGE_OP, &r, sizeof(r)) >= 0 ? ESP_OK
                                                                                      : ESP_FAIL;
}
void inter_mcu_store_usb_storage(const WaveX::Protocol::UsbStorageStatusMessage& r) {
    if (!WaveX::Protocol::IsValidUsbStorageStatus(r))
        return;
    taskENTER_CRITICAL(&s_usb_storage_lock);
    s_usb_storage_status = r;
    s_usb_storage_valid = true;
    taskEXIT_CRITICAL(&s_usb_storage_lock);
}
bool inter_mcu_get_usb_storage(WaveX::Protocol::UsbStorageStatusMessage* out) {
    if (!out)
        return false;
    taskENTER_CRITICAL(&s_usb_storage_lock);
    const bool valid = s_usb_storage_valid;
    if (valid)
        *out = s_usb_storage_status;
    taskEXIT_CRITICAL(&s_usb_storage_lock);
    return valid;
}

namespace {
portMUX_TYPE s_preview_lock = portMUX_INITIALIZER_UNLOCKED;
WaveX::Protocol::VoicePreviewStatusMessage s_preview_status;
bool s_preview_valid = false;
}  // namespace
esp_err_t inter_mcu_send_voice_preview(const WaveX::Protocol::VoicePreviewOpMessage& m) {
    if (!WaveX::Protocol::IsValidVoicePreviewOp(m))
        return ESP_ERR_INVALID_ARG;
    return send_link_message(WaveX::Protocol::MSG_VOICE_PREVIEW_OP, &m, sizeof(m)) >= 0 ? ESP_OK
                                                                                        : ESP_FAIL;
}
void inter_mcu_store_voice_preview(const WaveX::Protocol::VoicePreviewStatusMessage& m) {
    if (!WaveX::Protocol::IsValidVoicePreviewStatus(m))
        return;
    taskENTER_CRITICAL(&s_preview_lock);
    s_preview_status = m;
    s_preview_valid = true;
    taskEXIT_CRITICAL(&s_preview_lock);
}
bool inter_mcu_get_voice_preview(WaveX::Protocol::VoicePreviewStatusMessage* out) {
    if (!out)
        return false;
    taskENTER_CRITICAL(&s_preview_lock);
    const bool valid = s_preview_valid;
    if (valid)
        *out = s_preview_status;
    taskEXIT_CRITICAL(&s_preview_lock);
    return valid;
}

// A Daisy reboot retires every boot-scoped identity the snapshots carry
// (Voice/Preset ids, Pool slots, request ids), so none of them may be shown or
// echoed back. Getters answer "not yet received" until the new boot replies.
static void invalidate_backend_snapshots() {
    const auto clear = [](portMUX_TYPE& lock, std::initializer_list<bool*> flags) {
        taskENTER_CRITICAL(&lock);
        for (bool* flag: flags)
            *flag = false;
        taskEXIT_CRITICAL(&lock);
    };
    clear(s_diag_lock, {&s_diag_valid});
    clear(s_seq_snapshot_lock, {&s_seq_page_valid, &s_seq_playhead_valid});
    clear(s_voice_map_lock, {&s_voice_map_valid});
    clear(s_seq_file_lock, {&s_seq_file_valid});
    clear(s_card_lock, {&s_card_valid});
    clear(s_oscillator_lock, {&s_oscillator_valid});
    clear(s_allocation_lock, {&s_allocation_valid});
    clear(s_voice_edit_lock, {&s_voice_edit_valid});
    clear(s_modulator_lock, {&s_modulator_valid});
    clear(s_global_lfo_lock, {&s_global_lfo_valid});
    clear(s_voice_arp_lock, {&s_voice_arp_valid});
    clear(s_voice_lfo_lock, {&s_voice_lfo_valid});
    clear(s_key_map_lock, {&s_key_map_valid});
    clear(s_pad_sound_lock, {&s_pad_sound_valid});
    clear(s_mix_meters_lock, {&s_mix_meters_valid});
    clear(s_mix_state_lock, {&s_mix_state_valid});
    clear(s_track_state_lock, {&s_track_state_valid});
    clear(s_sample_seam_lock, {&s_sample_seam_valid});
    clear(s_sample_process_lock, {&s_sample_process_valid});
    clear(s_sample_file_lock, {&s_sample_file_valid});
    clear(s_project_lock, {&s_project_valid});
    clear(s_seq_slot_lock, {&s_seq_slot_valid});
    clear(s_notes_page_lock, {&s_notes_page_valid});
    clear(s_scoped_page_lock, {&s_scoped_page_valid});
    clear(s_scene_lock, {&s_scene_valid});
    clear(s_seq_song_lock, {&s_seq_song_valid});
    clear(s_playhead_lock, {&s_playhead_valid});
    clear(s_voice_pool_lock, {&s_voice_pool_page_valid, &s_voice_pool_status_valid});
    clear(s_preset_lock, {&s_preset_page_valid, &s_preset_status_valid, &s_preset_edit_valid});
    clear(s_bank_lock, {&s_bank_valid, &s_bank_import_valid});
    clear(s_record_lock, {&s_record_valid});
    clear(s_usb_storage_lock, {&s_usb_storage_valid});
    clear(s_preview_lock, {&s_preview_valid});
    taskENTER_CRITICAL(&s_track_binding_lock);
    for (auto& valid: s_track_binding_valid)
        valid = false;
    taskEXIT_CRITICAL(&s_track_binding_lock);
    invalidate_sample_caches();
}
