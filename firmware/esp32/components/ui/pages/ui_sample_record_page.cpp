#include "ui/ui_sample_record_page.h"

#include <esp_random.h>

#include "debug/console_command.h"
#include "inter_mcu.h"
#include "ui/current_cursor.h"
#include "ui/current_sample.h"
#include "ui/ui_navigator.h"
#include "ui/ui_pad_map_page.h"
#include "ui/ui_pool_page.h"
#include "ui_theme.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace wavex_ui {
using namespace WaveX::Protocol;
namespace {
uint32_t nextId() {
    static uint32_t id = esp_random();
    if (!++id)
        ++id;
    return id;
}
const char* sources[] = {"Codec stereo", "Codec left", "Codec right", "Internal mix"};
const char* errors[] = {"",
                        "Storage or take is busy",
                        "Take changed; read its current state",
                        "Action unavailable in this state",
                        "Not enough sample memory",
                        "Capture overflow; contiguous audio retained",
                        "Card write failed; take retained for retry",
                        "Name already exists; choose another",
                        "Use letters, numbers, spaces, - or _"};
const char* const kDefaultTakeName = "Take name for Save";

// ---------------------------------------------------------------------------
// Layout. Local to this page: the shared theme only carries the frame
// (UI_PAGE_PAD/UI_GUTTER_WIDE/UI_CONTENT_*) and control heights, not this
// page's own grid - see ui_value_tile.cpp for the same pattern.
// ---------------------------------------------------------------------------
constexpr int kLeftW = 804;
constexpr int kRightW = 440;
constexpr int kLeftX = UI_PAGE_PAD;
constexpr int kRightX = UI_PAGE_PAD + kLeftW + UI_GUTTER_WIDE;
constexpr int kTop = UI_PAGE_PAD;
constexpr int kTakeNameH = 72;
// Both columns stop short of the page bottom so the shared hint line
// (hintCreate(), anchored to the page root's own bottom edge) never overlaps
// the last row of either column.
constexpr int kColumnBottom = UI_CONTENT_HEIGHT - UI_HINT_HEIGHT - 8;
constexpr int kHeroH = kColumnBottom - kTop - UI_GUTTER_WIDE - kTakeNameH;
constexpr int kTakeNameY = kTop + kHeroH + UI_GUTTER_WIDE;

constexpr int kHeroPad = 18;
constexpr int kHeroContentW = kLeftW - 2 * kHeroPad;
constexpr int kRow1Y = kHeroPad;
constexpr int kRow1H = 36;
constexpr int kHeroValueY = kRow1Y + kRow1H + 16;
constexpr int kProgressY = kHeroValueY + 90;
constexpr int kProgressH = 10;
constexpr int kMeterH = 22;
constexpr int kMetersBlockH = kMeterH + 10 + kMeterH + 10 + kMeterH;
constexpr int kMetersY = kHeroH - kHeroPad - kMetersBlockH;
constexpr int kMeterLabelW = 20;
constexpr int kMeterTrackX = kHeroPad + kMeterLabelW + 12;
constexpr int kMeterTrackW = kHeroContentW - kMeterLabelW - 12;
// The top 15% of the meter's range reads as hot: fill colour switches to
// warn at or above this linear level, rather than a static zone painted on
// the track (which reads as a stuck peak at silence).
constexpr uint32_t kMeterWarnLevel = 32768u * 85u / 100u;

// SOURCE segment labels: short enough to fit four to a ~100 px segment.
// Order and indices match WaveX::Protocol::RecordSource exactly; the hero
// card's source line carries the full protocol name instead.
const char* const kSourceSegmentLabels[] = {"Stereo", "Left", "Right", "Mix"};

constexpr int kSourceH = 108;
constexpr int kMonitorH = 108;
constexpr int kSourceY = kTop;
constexpr int kMonitorY = kSourceY + kSourceH + UI_GUTTER_WIDE;
constexpr int kTileH = 130;
constexpr int kTileW = (kRightW - UI_GUTTER_WIDE) / 2;
constexpr int kPairY = kMonitorY + kMonitorH + UI_GUTTER_WIDE;
constexpr int kMaxLenH = 64;
constexpr int kMaxLenY = kPairY + kTileH + UI_GUTTER_WIDE;
constexpr int kStepperW = 180;
// Below MAX LENGTH: the destination of To Voice, the cursor Voice by name.
constexpr int kVoiceY = kMaxLenY + kMaxLenH + UI_GUTTER_WIDE;
constexpr int kVoiceH = 64;

// The TO VOICE card's tap opens the Voice chooser. Deferred: push() exits this page and
// deletes the card while LVGL is still dispatching the card's own event.
void openVoicePickerAsync(void*) {
    UINavigator::instance().push(
        createCursorVoicePickerPage("Choose the Voice the take is assigned to"));
}

void setHidden(lv_obj_t* obj, bool hidden) {
    if (lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN) == hidden)
        return;
    if (hidden)
        lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
}

}  // namespace

void UISampleRecordPage::onEnter(lv_obj_t* parent) {
    root_ = lv_obj_create(parent);
    ui_theme_apply_container_style(root_, false);
    lv_obj_set_size(root_, UI_CONTENT_WIDTH, UI_CONTENT_HEIGHT);
    lv_obj_set_style_pad_all(root_, 0, 0);
    lv_obj_remove_flag(root_, LV_OBJ_FLAG_SCROLLABLE);

    // ---- Hero card: state is the border and pill ----
    heroCard_ = lv_obj_create(root_);
    lv_obj_remove_style_all(heroCard_);
    lv_obj_set_pos(heroCard_, kLeftX, kTop);
    lv_obj_set_size(heroCard_, kLeftW, kHeroH);
    lv_obj_set_style_bg_color(heroCard_, UI_COLOR_CARD, 0);
    lv_obj_set_style_bg_opa(heroCard_, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(heroCard_, UI_RADIUS_PANEL, 0);
    lv_obj_set_style_border_width(heroCard_, UI_BORDER_WIDTH_FOCUS, 0);
    lv_obj_set_style_border_color(heroCard_, UI_COLOR_LINE, 0);
    lv_obj_remove_flag(heroCard_, LV_OBJ_FLAG_SCROLLABLE);

    pillBox_ = lv_obj_create(heroCard_);
    lv_obj_remove_style_all(pillBox_);
    lv_obj_set_pos(pillBox_, kHeroPad, kRow1Y);
    lv_obj_set_height(pillBox_, kRow1H);
    lv_obj_set_width(pillBox_, LV_SIZE_CONTENT);
    lv_obj_set_style_radius(pillBox_, UI_RADIUS_PILL, 0);
    lv_obj_set_style_bg_opa(pillBox_, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(pillBox_, UI_COLOR_LINE, 0);
    lv_obj_set_style_pad_hor(pillBox_, 14, 0);
    lv_obj_set_style_pad_gap(pillBox_, 8, 0);
    lv_obj_set_flex_flow(pillBox_, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(
        pillBox_, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_remove_flag(pillBox_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(pillBox_, LV_OBJ_FLAG_HIDDEN);  // render() decides, from REC_IDLE at first.

    pillDot_ = lv_obj_create(pillBox_);
    lv_obj_remove_style_all(pillDot_);
    lv_obj_set_size(pillDot_, 10, 10);
    lv_obj_set_style_radius(pillDot_, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(pillDot_, UI_COLOR_BG, 0);
    lv_obj_set_style_bg_opa(pillDot_, LV_OPA_COVER, 0);
    lv_obj_remove_flag(pillDot_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(pillDot_, LV_OBJ_FLAG_HIDDEN);

    pillLabel_ = lv_label_create(pillBox_);
    lv_obj_set_style_text_font(pillLabel_, UI_FONT_MONO_SMALL, 0);
    lv_obj_set_style_text_color(pillLabel_, UI_COLOR_BG, 0);
    lv_label_set_text(pillLabel_, "");

    sourceLabel_ = lv_label_create(heroCard_);
    lv_obj_set_style_text_font(sourceLabel_, UI_FONT_SMALL, 0);
    lv_obj_set_style_text_color(sourceLabel_, UI_COLOR_DIM, 0);
    lv_label_set_text(sourceLabel_, "");
    lv_obj_set_pos(sourceLabel_, kHeroPad, kRow1Y + 8);

    maxLenLabel_ = lv_label_create(heroCard_);
    lv_obj_set_style_text_font(maxLenLabel_, UI_FONT_MONO_SMALL, 0);
    lv_obj_set_style_text_color(maxLenLabel_, UI_COLOR_DIM, 0);
    lv_label_set_text(maxLenLabel_, "");
    lv_obj_align(maxLenLabel_, LV_ALIGN_TOP_RIGHT, -kHeroPad, kRow1Y + 8);

    heroValue_ = lv_label_create(heroCard_);
    lv_obj_set_style_text_font(heroValue_, UI_FONT_MONO_HERO, 0);
    lv_obj_set_style_text_color(heroValue_, UI_COLOR_FG, 0);
    lv_label_set_text(heroValue_, "0.00");
    lv_obj_set_pos(heroValue_, kHeroPad, kHeroValueY);

    heroUnit_ = lv_label_create(heroCard_);
    lv_obj_set_style_text_font(heroUnit_, UI_FONT_TITLE, 0);
    lv_obj_set_style_text_color(heroUnit_, UI_COLOR_DIM, 0);
    lv_label_set_text(heroUnit_, "s");
    lv_obj_update_layout(heroValue_);
    lv_obj_align_to(heroUnit_, heroValue_, LV_ALIGN_OUT_RIGHT_BOTTOM, UI_PADDING_SMALL, -6);

    progressTrack_ = lv_obj_create(heroCard_);
    lv_obj_remove_style_all(progressTrack_);
    lv_obj_set_pos(progressTrack_, kHeroPad, kProgressY);
    lv_obj_set_size(progressTrack_, kHeroContentW, kProgressH);
    lv_obj_set_style_bg_color(progressTrack_, UI_COLOR_CARD_ALT, 0);
    lv_obj_set_style_bg_opa(progressTrack_, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(progressTrack_, kProgressH / 2, 0);
    lv_obj_remove_flag(progressTrack_, LV_OBJ_FLAG_SCROLLABLE);

    progressFill_ = lv_obj_create(progressTrack_);
    lv_obj_remove_style_all(progressFill_);
    lv_obj_set_pos(progressFill_, 0, 0);
    lv_obj_set_size(progressFill_, 0, kProgressH);
    lv_obj_set_style_bg_color(progressFill_, UI_COLOR_ACCENT, 0);
    lv_obj_set_style_bg_opa(progressFill_, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(progressFill_, kProgressH / 2, 0);
    lv_obj_remove_flag(progressFill_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(progressFill_, LV_OBJ_FLAG_SCROLLABLE);

    static const char* const kChan[2] = {"L", "R"};
    for (int i = 0; i < 2; ++i) {
        const int y = kMetersY + i * (kMeterH + 10);
        meterLabel_[i] = lv_label_create(heroCard_);
        lv_obj_set_style_text_font(meterLabel_[i], UI_FONT_MONO_SMALL, 0);
        lv_obj_set_style_text_color(meterLabel_[i], UI_COLOR_DIM, 0);
        lv_label_set_text(meterLabel_[i], kChan[i]);
        lv_obj_set_pos(meterLabel_[i], kHeroPad, y + 2);

        meterTrack_[i] = lv_obj_create(heroCard_);
        lv_obj_remove_style_all(meterTrack_[i]);
        lv_obj_set_pos(meterTrack_[i], kMeterTrackX, y);
        lv_obj_set_size(meterTrack_[i], kMeterTrackW, kMeterH);
        lv_obj_set_style_bg_color(meterTrack_[i], UI_COLOR_CARD_ALT, 0);
        lv_obj_set_style_bg_opa(meterTrack_[i], LV_OPA_COVER, 0);
        lv_obj_set_style_radius(meterTrack_[i], kMeterH / 2, 0);
        lv_obj_remove_flag(meterTrack_[i], LV_OBJ_FLAG_SCROLLABLE);

        meterFill_[i] = lv_obj_create(meterTrack_[i]);
        lv_obj_remove_style_all(meterFill_[i]);
        lv_obj_set_pos(meterFill_[i], 0, 0);
        lv_obj_set_size(meterFill_[i], 0, kMeterH);
        lv_obj_set_style_bg_color(meterFill_[i], UI_COLOR_OK, 0);
        lv_obj_set_style_bg_opa(meterFill_[i], LV_OPA_COVER, 0);
        lv_obj_set_style_radius(meterFill_[i], kMeterH / 2, 0);
        lv_obj_remove_flag(meterFill_[i], LV_OBJ_FLAG_CLICKABLE);
        lv_obj_remove_flag(meterFill_[i], LV_OBJ_FLAG_SCROLLABLE);
    }
    peakLine_ = lv_label_create(heroCard_);
    lv_obj_set_style_text_font(peakLine_, UI_FONT_MONO_SMALL, 0);
    lv_obj_set_style_text_color(peakLine_, UI_COLOR_DIM, 0);
    lv_label_set_text(peakLine_, "");
    lv_obj_set_pos(peakLine_, kMeterTrackX, kMetersY + 2 * (kMeterH + 10));

    // ---- Take name row ----
    takeNameCard_ = cardCreate(root_, kLeftX, kTakeNameY, kLeftW, kTakeNameH);
    auto* takeNameCaps = capsLabelCreate(
        takeNameCard_, "TAKE NAME", 20, (kTakeNameH - lv_font_get_line_height(UI_FONT_SMALL)) / 2);
    takeNameLabel_ = lv_label_create(takeNameCard_);
    lv_obj_set_style_text_font(takeNameLabel_, UI_FONT_BODY, 0);
    lv_obj_set_style_text_color(takeNameLabel_, UI_COLOR_DIMMER, 0);
    lv_label_set_text(takeNameLabel_, kDefaultTakeName);
    lv_obj_update_layout(takeNameCaps);
    lv_obj_align_to(takeNameLabel_, takeNameCaps, LV_ALIGN_OUT_RIGHT_MID, 24, 0);

    renameBtn_ = lv_button_create(takeNameCard_);
    lv_obj_remove_style_all(renameBtn_);
    lv_obj_set_size(renameBtn_, 140, 48);
    lv_obj_align(renameBtn_, LV_ALIGN_RIGHT_MID, -20, 0);
    lv_obj_set_style_bg_color(renameBtn_, UI_COLOR_CARD_ALT, 0);
    lv_obj_set_style_bg_opa(renameBtn_, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(renameBtn_, UI_RADIUS_CONTROL, 0);
    lv_obj_t* renameLabel = lv_label_create(renameBtn_);
    lv_obj_set_style_text_font(renameLabel, UI_FONT_TITLE, 0);
    lv_obj_set_style_text_color(renameLabel, UI_COLOR_ACCENT, 0);
    lv_label_set_text(renameLabel, "Rename");
    lv_obj_center(renameLabel);
    lv_obj_add_event_cb(
        renameBtn_,
        [](lv_event_t* e) {
            static_cast<UISampleRecordPage*>(lv_event_get_user_data(e))->openNameSheet();
        },
        LV_EVENT_CLICKED,
        this);

    // ---- Right column: SOURCE / MONITOR / THRESHOLD / PRE-ROLL / MAX LENGTH ----
    sourceCard_ = cardCreate(root_, kRightX, kSourceY, kRightW, kSourceH);
    sourceBadge_ = badgeCreate(sourceCard_, "E1", 14, 10);
    capsLabelCreate(sourceCard_, "SOURCE", 14, 12);
    sourceSeg_ = segmentedCreate(
        sourceCard_, 10, 42, kRightW - 20, UI_CONTROL_HEIGHT, kSourceSegmentLabels, 4);
    segmentedSetOnSelect(sourceSeg_, [this](int idx) {
        focus_ = 0;
        adjust(0, idx - int(config_.source));
    });

    monitorCard_ = cardCreate(root_, kRightX, kMonitorY, kRightW, kMonitorH);
    monitorBadge_ = badgeCreate(monitorCard_, "E2", 14, 10);
    capsLabelCreate(monitorCard_, "MONITOR", 14, 12);
    const char* const monitorLabels[2] = {"Off", "On"};
    monitorSeg_ =
        segmentedCreate(monitorCard_, 10, 42, kRightW - 20, UI_CONTROL_HEIGHT, monitorLabels, 2);
    segmentedSetOnSelect(monitorSeg_, [this](int idx) {
        focus_ = 1;
        adjust(1, idx - int(config_.monitor));
    });

    thresholdTile_ = valueTileCreate(root_, kRightX, kPairY, kTileW, kTileH, "THRESHOLD", nullptr);
    valueTileSetBadge(thresholdTile_, "E3");
    valueTileSetOnAdjust(thresholdTile_, [this](int d) {
        focus_ = 2;
        adjust(2, d);
    });

    prerollTile_ = valueTileCreate(
        root_, kRightX + kTileW + UI_GUTTER_WIDE, kPairY, kTileW, kTileH, "PRE-ROLL", "ms");
    valueTileSetBadge(prerollTile_, "E4");
    valueTileSetOnAdjust(prerollTile_, [this](int d) {
        focus_ = 3;
        adjust(3, d);
    });

    maxLenCard_ = cardCreate(root_, kRightX, kMaxLenY, kRightW, kMaxLenH);
    capsLabelCreate(
        maxLenCard_, "MAX LENGTH", 20, (kMaxLenH - lv_font_get_line_height(UI_FONT_SMALL)) / 2);
    maxLenStepper_ = stepperCreate(maxLenCard_,
                                   kRightW - 20 - kStepperW,
                                   (kMaxLenH - UI_CONTROL_HEIGHT) / 2,
                                   kStepperW,
                                   UI_CONTROL_HEIGHT);
    stepperSetOnStep(maxLenStepper_, [this](int d) { adjust(4, d); });

    // ---- TO VOICE: where To Voice sends the take ----
    voiceCard_ = cardCreate(root_, kRightX, kVoiceY, kRightW, kVoiceH);
    lv_obj_add_flag(voiceCard_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(
        voiceCard_,
        [](lv_event_t*) { lv_async_call(openVoicePickerAsync, nullptr); },
        LV_EVENT_CLICKED,
        nullptr);
    capsLabelCreate(voiceCard_, "TO VOICE", 20, 8);
    voiceLabel_ = lv_label_create(voiceCard_);
    lv_obj_set_style_text_font(voiceLabel_, UI_FONT_MONO_SMALL, 0);
    lv_obj_set_style_text_color(voiceLabel_, UI_COLOR_FG, 0);
    lv_label_set_long_mode(voiceLabel_, LV_LABEL_LONG_DOT);
    lv_obj_set_width(voiceLabel_, kRightW - 40);
    lv_obj_set_pos(voiceLabel_, 20, 34);
    voice_text_[0] = '\0';
    refreshVoiceTarget();

    hint_ = hintCreate(root_);

    alive_ = inter_mcu_backend_link_alive();
    valid_ = false;
    // The page object outlives a visit (tab revisit), but the softkey row built at entry sees
    // ready() == false. Forget the last row signature so the first status reply refreshes the
    // row even when it matches the one from the previous visit.
    keys_ = UINT32_MAX;
    read();
    render();
    timer_ = lv_timer_create(
        [](lv_timer_t* timer) {
            static_cast<UISampleRecordPage*>(lv_timer_get_user_data(timer))->service();
        },
        67,
        this);
}

void UISampleRecordPage::openNameSheet() {
    if (nameSheet_.open())
        return;
    NameSheetConfig cfg;
    cfg.initial = name_;
    cfg.placeholder = kDefaultTakeName;
    cfg.accepted = kNameSheetFileChars;
    cfg.max_len = FILE_NAME_MAX - 1;
    nameSheet_ = nameSheetOpen(
        root_,
        cfg,
        [this](const char* text) {
            detail::CopyWireString(name_, sizeof(name_), text);
            nameSheetClose(nameSheet_);
            render();
            UINavigator::instance().refreshSoftkeys();
        },
        [this] {
            nameSheetClose(nameSheet_);
            UINavigator::instance().refreshSoftkeys();
        });
    UINavigator::instance().refreshSoftkeys();
}

void UISampleRecordPage::onExit() {
    assignment_ = {};
    if (timer_)
        lv_timer_delete(timer_);
    timer_ = nullptr;
    if (root_)
        lv_obj_delete(root_);
    root_ = heroCard_ = pillBox_ = pillDot_ = pillLabel_ = nullptr;
    sourceLabel_ = maxLenLabel_ = heroValue_ = heroUnit_ = nullptr;
    progressTrack_ = progressFill_ = peakLine_ = nullptr;
    meterLabel_[0] = meterLabel_[1] = meterTrack_[0] = meterTrack_[1] = nullptr;
    meterFill_[0] = meterFill_[1] = nullptr;
    takeNameCard_ = takeNameLabel_ = renameBtn_ = hint_ = nullptr;
    sourceCard_ = sourceBadge_ = monitorCard_ = monitorBadge_ = maxLenCard_ = nullptr;
    voiceCard_ = voiceLabel_ = nullptr;
    voice_text_[0] = '\0';
    sourceSeg_ = Segmented{};
    monitorSeg_ = Segmented{};
    thresholdTile_ = ValueTile{};
    prerollTile_ = ValueTile{};
    maxLenStepper_ = Stepper{};
    nameSheet_ = NameSheet{};
    valid_ = false;
}
bool UISampleRecordPage::ready() const {
    return alive_ && valid_ && !pending_ && !status_.active_request_id &&
           lv_tick_get() - received_ < 1500;
}
void UISampleRecordPage::read() {
    RecordOpMessage query;
    query.request_id = nextId();
    read_id_ = query.request_id;
    inter_mcu_send_record_op(query);
    requested_ = lv_tick_get();
}
void UISampleRecordPage::send(uint8_t op) {
    if (!ready())
        return;
    auto request = config_;
    request.request_id = nextId();
    request.take_id = status_.take_id;
    request.op = op;
    if (op == REC_SAVE)
        detail::CopyWireString(request.name, sizeof(request.name), name_);
    if (op == REC_DISCARD && status_.path[0])
        setCurrentSampleId(status_.sample_id);
    if (inter_mcu_send_record_op(request) == ESP_OK) {
        pending_ = request.request_id;
        keys_ = UINT32_MAX;  // The disabled pending row must refresh even when state is unchanged.
        std::snprintf(message_, sizeof(message_), "Waiting for confirmation...");
        read();
        render();
        UINavigator::instance().refreshSoftkeys();
    }
}
void UISampleRecordPage::service() {
    const bool alive = inter_mcu_backend_link_alive();
    if (alive != alive_) {
        alive_ = alive;
        valid_ = false;
        assignment_ = {};
        if (alive)
            read();
    }
    RecordStatusMessage received;
    if (alive_ && inter_mcu_get_record_status(&received) && received.request_id == read_id_ &&
        IsValidRecordStatus(received)) {
        status_ = received;
        received_ = lv_tick_get();
        valid_ = true;
        if (status_.state != REC_IDLE) {
            config_.source = status_.source;
            config_.max_frames = status_.max_frames;
            config_.threshold = status_.threshold;
            config_.preroll_ms = status_.preroll_ms;
            config_.monitor = status_.monitor;
        }
        if (assignment_.Complete(received)) {
            const auto assignment = assignment_;
            assignment_ = {};
            pending_ = 0;
            UINavigator::instance().push(createSampleAssignmentPage(assignment.sample));
            return;  // Navigation deletes this page's widgets/timer.
        }
        if (pending_ && received.completed_request_id == pending_) {
            assignment_ = {};
            pending_ = 0;
            std::snprintf(message_, sizeof(message_), "%s", errors[received.error]);
            if (received.completed_op == REC_SAVE && received.error == REC_OK) {
                setCurrentSampleId(received.sample_id);
                std::snprintf(message_,
                              sizeof(message_),
                              "Saved: %s. To Voice assigns it; Done keeps it in the Pool.",
                              received.path);
            }
        } else if (pending_ && received.active_request_id != pending_ && !received.take_id &&
                   received.state == REC_IDLE) {
            pending_ = 0;
            std::snprintf(message_,
                          sizeof(message_),
                          "Take unavailable. The previous action was not replayed.");
        }
    }
    if (alive_ && lv_tick_get() - requested_ >= 300)
        read();
    render();
    const uint32_t keys =
        uint32_t(ready()) | uint32_t(status_.state) << 1 | uint32_t(bool(status_.path[0])) << 5;
    if (keys != keys_) {
        keys_ = keys;
        UINavigator::instance().refreshSoftkeys();
    }
}
void UISampleRecordPage::render() {
    if (!root_)
        return;

    // ---- Hero: the record state drives the border and pill ----
    lv_color_t tone = UI_COLOR_LINE;
    const char* pill_text = "";
    bool pill_on = false, dot_on = false;
    switch (status_.state) {
        case REC_ARMED:
            tone = UI_COLOR_WARN;
            pill_text = "ARMED";
            pill_on = true;
            break;
        case REC_CAPTURING:
            tone = UI_COLOR_ERR;
            pill_text = "RECORDING";
            pill_on = dot_on = true;
            break;
        case REC_READY:
            tone = UI_COLOR_OK;
            pill_text = "READY";
            pill_on = true;
            break;
        default:
            break;  // REC_IDLE, REC_DRAINING, REC_SAVING: neutral, pill hidden.
    }
    if (!lv_color_eq(lv_obj_get_style_border_color(heroCard_, LV_PART_MAIN), tone))
        lv_obj_set_style_border_color(heroCard_, tone, 0);
    if (lv_obj_has_flag(pillBox_, LV_OBJ_FLAG_HIDDEN) == pill_on) {
        setHidden(pillBox_, !pill_on);
        lv_obj_update_layout(heroCard_);
        if (pill_on)
            lv_obj_align_to(sourceLabel_, pillBox_, LV_ALIGN_OUT_RIGHT_MID, 14, 0);
        else
            lv_obj_set_pos(sourceLabel_, kHeroPad, kRow1Y + 8);
    }
    if (pill_on) {
        labelSet(pillLabel_, pill_text);
        if (!lv_color_eq(lv_obj_get_style_bg_color(pillBox_, LV_PART_MAIN), tone))
            lv_obj_set_style_bg_color(pillBox_, tone, 0);
        setHidden(pillDot_, !dot_on);
    }

    // ---- Source line / max length (hero) ----
    char buf[64];
    std::snprintf(buf,
                  sizeof(buf),
                  "%s / %s",
                  sources[config_.source],
                  RecordChannels(config_.source) == 2 ? "stereo" : "mono");
    labelSet(sourceLabel_, buf);
    std::snprintf(
        buf, sizeof(buf), "max %lu s", static_cast<unsigned long>(config_.max_frames / 48000u));
    labelSet(maxLenLabel_, buf);

    // ---- Hero value: elapsed / take length ----
    std::snprintf(buf, sizeof(buf), "%.2f", static_cast<double>(status_.frames) / 48000.0);
    if (labelSet(heroValue_, buf)) {
        lv_obj_update_layout(heroValue_);
        lv_obj_align_to(heroUnit_, heroValue_, LV_ALIGN_OUT_RIGHT_BOTTOM, UI_PADDING_SMALL, -6);
    }

    // ---- Progress bar: elapsed vs max ----
    const uint32_t max_frames = status_.max_frames ? status_.max_frames : config_.max_frames;
    const float frac =
        max_frames
            ? std::min(1.0f, static_cast<float>(status_.frames) / static_cast<float>(max_frames))
            : 0.0f;
    const int32_t bar_w = static_cast<int32_t>(frac * static_cast<float>(kHeroContentW));
    if (lv_obj_get_width(progressFill_) != bar_w)
        lv_obj_set_width(progressFill_, bar_w);
    const lv_color_t bar_color = status_.state == REC_CAPTURING ? UI_COLOR_ERR : UI_COLOR_ACCENT;
    if (!lv_color_eq(lv_obj_get_style_bg_color(progressFill_, LV_PART_MAIN), bar_color))
        lv_obj_set_style_bg_color(progressFill_, bar_color, 0);

    // ---- L/R meters ----
    const uint16_t rms[2] = {status_.rms_l, status_.rms_r};
    for (int i = 0; i < 2; ++i) {
        const int32_t w = static_cast<int32_t>(std::min<uint32_t>(rms[i], 32768u) *
                                               static_cast<uint32_t>(kMeterTrackW) / 32768u);
        if (lv_obj_get_width(meterFill_[i]) != w)
            lv_obj_set_width(meterFill_[i], w);
        const lv_color_t meter_color = rms[i] >= kMeterWarnLevel ? UI_COLOR_WARN : UI_COLOR_OK;
        if (!lv_color_eq(lv_obj_get_style_bg_color(meterFill_[i], LV_PART_MAIN), meter_color))
            lv_obj_set_style_bg_color(meterFill_[i], meter_color, 0);
    }
    const uint16_t peak = std::max(status_.peak_l, status_.peak_r);
    if (peak)
        std::snprintf(buf,
                      sizeof(buf),
                      "peak %.1f dB / clips %lu",
                      20.0 * std::log10(static_cast<double>(peak) / 32768.0),
                      static_cast<unsigned long>(status_.clip_count));
    else
        std::snprintf(buf,
                      sizeof(buf),
                      "peak -inf dB / clips %lu",
                      static_cast<unsigned long>(status_.clip_count));
    labelSet(peakLine_, buf);

    // ---- Take name ----
    const lv_color_t name_color = name_[0] ? UI_COLOR_FG : UI_COLOR_DIMMER;
    labelSet(takeNameLabel_, name_[0] ? name_ : kDefaultTakeName);
    if (!lv_color_eq(lv_obj_get_style_text_color(takeNameLabel_, LV_PART_MAIN), name_color))
        lv_obj_set_style_text_color(takeNameLabel_, name_color, 0);

    // ---- Right column: confirmed readback and focus ----
    segmentedSetChecked(sourceSeg_, config_.source);
    segmentedSetChecked(monitorSeg_, config_.monitor ? 1 : 0);
    cardSetFocus(sourceCard_, focus_ == 0);
    badgeSetActive(sourceBadge_, focus_ == 0);
    cardSetFocus(monitorCard_, focus_ == 1);
    badgeSetActive(monitorBadge_, focus_ == 1);

    if (config_.threshold)
        std::snprintf(buf, sizeof(buf), "%u%%", config_.threshold * 100u / 32768u);
    else
        std::strcpy(buf, "Manual");
    valueTileSetValue(thresholdTile_, buf, true);
    valueTileSetFill(thresholdTile_, static_cast<float>(config_.threshold) / 32768.0f);
    valueTileSetFocus(thresholdTile_, focus_ == 2);

    std::snprintf(buf, sizeof(buf), "%u", config_.preroll_ms);
    valueTileSetValue(prerollTile_, buf);
    valueTileSetFill(prerollTile_, static_cast<float>(config_.preroll_ms) / 500.0f);
    valueTileSetFocus(prerollTile_, focus_ == 3);

    std::snprintf(
        buf, sizeof(buf), "%lu s", static_cast<unsigned long>(config_.max_frames / 48000u));
    stepperSetValue(maxLenStepper_, buf);

    // ---- Hint line: link health, then errors/confirmations, then the static hint ----
    if (!alive_)
        labelSet(hint_, "Disconnected from the recorder.");
    else if (!valid_)
        labelSet(hint_, "Reading recorder status...");
    else if (status_.capture_error)
        labelSet(hint_, errors[status_.capture_error]);
    else if (message_[0])
        labelSet(hint_, message_);
    else
        labelSet(hint_,
                 "Capture continues if you leave this tab. An unsaved take is lost on power-off.");
    refreshVoiceTarget();
}
// Names the cursor Voice under TO VOICE (the chip's text, "V3 Kick"), so the map that
// To Voice opens is never a surprise; with no Voice the map's Actions create one.
void UISampleRecordPage::refreshVoiceTarget() {
    if (!voiceLabel_)
        return;
    char text[sizeof(voice_text_)];
    formatVoiceChip(text, sizeof(text));
    if (!text[0])
        std::snprintf(text, sizeof(text), "No Voice - the map's Actions create one");
    if (std::strcmp(text, voice_text_) != 0) {
        std::memcpy(voice_text_, text, sizeof(voice_text_));
        lv_label_set_text(voiceLabel_, voice_text_);
    }
}
void UISampleRecordPage::adjust(uint8_t field, int delta) {
    if (!ready() || status_.state != REC_IDLE || !delta)
        return;
    switch (field) {
        case 0:  // Source (E1)
            config_.source = static_cast<uint8_t>(std::clamp(int(config_.source) + delta, 0, 3));
            break;
        case 1:  // Monitor (E2)
            config_.monitor = delta > 0;
            break;
        case 2:  // Threshold (E3)
            config_.threshold =
                static_cast<uint16_t>(std::clamp(int(config_.threshold) + delta * 328, 0, 32768));
            break;
        case 3:  // Pre-roll (E4)
            config_.preroll_ms =
                static_cast<uint16_t>(std::clamp(int(config_.preroll_ms) + delta * 10, 0, 500));
            break;
        case 4:  // Max length: touch stepper only, not on the encoder cycle.
            config_.max_frames =
                static_cast<uint32_t>(std::clamp(int(config_.max_frames / 48000) + delta, 1, 120)) *
                48000;
            break;
    }
    render();
}
void UISampleRecordPage::onInput(const InputEvent& e) {
    // NAV_A chooses the field, NAV_B changes its value, a push moves to the next field.
    if (e.type == InputType::EncoderRight || e.type == InputType::EncoderLeft) {
        focus_ = static_cast<uint8_t>(std::clamp(int(focus_) + (e.steps() > 0 ? 1 : -1), 0, 3));
        render();
    } else if (e.isNavBTurn())
        adjust(focus_, e.steps());
    else if (e.isPush()) {
        focus_ = static_cast<uint8_t>((focus_ + 1) % 4);
        render();
    }
}
std::array<Softkey, NUM_SOFTKEYS> UISampleRecordPage::getSoftkeys() {
    if (nameSheet_.open()) {
        std::array<Softkey, NUM_SOFTKEYS> keys{};
        keys[0] = {"Cancel",
                   [this] {
                       nameSheetCancel(nameSheet_);
                       nameSheetClose(nameSheet_);
                       UINavigator::instance().refreshSoftkeys();
                   },
                   true,
                   ""};
        return keys;
    }
    const bool active =
        status_.state == REC_ARMED || status_.state == REC_CAPTURING || status_.state == REC_READY;
    const bool take = status_.state == REC_READY;
    std::array<Softkey, NUM_SOFTKEYS> keys{};
    keys[1] = {active ? "Stop" : "Arm",
               [this, active] { send(active ? REC_STOP : REC_ARM); },
               ready() && (active || status_.state == REC_IDLE),
               "Finish the current take",
               false,
               active ? SoftkeyRole::Primary : SoftkeyRole::Normal};
    keys[2] = {
        "Start", [this] { send(REC_START); }, ready() && status_.state == REC_ARMED, "Arm first"};
    keys[3] = {"Audition",
               [this] { send(REC_AUDITION); },
               ready() && take && status_.frames >= 2,
               "Record a take first"};
    if (take && status_.path[0])
        // Once saved, the next step is the Voice: one destination, named on the TO
        // VOICE card (the cursor Voice's map, as the Memory view's To Voice).
        keys[4] = {"To Voice", [this] { assign(); }, ready(), "Save the take first"};
    else
        keys[4] = {"Save",
                   [this] { send(REC_SAVE); },
                   ready() && take && !status_.path[0],
                   "No unsaved take"};
    keys[5] = {status_.path[0] ? "Done" : "Discard",
               [this] { send(REC_DISCARD); },
               ready() && take,
               "Stop first",
               false,
               status_.path[0] ? SoftkeyRole::Normal : SoftkeyRole::Destructive};
    return keys;
}
void UISampleRecordPage::assign() {
    if (!ready() || status_.state != REC_READY || !status_.path[0])
        return;
    send(REC_DISCARD);
    if (pending_)
        assignment_.Begin(status_, pending_, true);
}
std::array<Softkey, NUM_SOFTKEYS> UISampleRecordPage::getShiftedSoftkeys() {
    // Nothing rare or destructive lives here: Discard has its own key.
    return {};
}
size_t UISampleRecordPage::consoleState(char* out, size_t cap, size_t len) {
    if (len >= cap)
        return len;
    const int n = std::snprintf(out + len,
                                cap - len,
                                " recready=%u recstate=%u recsource=%u recframes=%lu rectake=%lu "
                                "recsample=%u recerror=%u reccaptureerror=%u recpending=%lu "
                                "recsaved=%u recpeak=%u recclips=%lu",
                                ready(),
                                status_.state,
                                config_.source,
                                static_cast<unsigned long>(status_.frames),
                                static_cast<unsigned long>(status_.take_id),
                                status_.sample_id,
                                status_.error,
                                status_.capture_error,
                                static_cast<unsigned long>(pending_),
                                bool(status_.path[0]),
                                status_.peak_l,
                                static_cast<unsigned long>(status_.clip_count));
    if (n <= 0)
        return len;
    len += static_cast<size_t>(n);
    // The TO VOICE destination: its text, and its centre for a TAP through the touch path.
    len = WaveX::Debug::AppendKvText(out, cap, len, "tovoice", voice_text_);
    if (voiceCard_) {
        lv_obj_update_layout(voiceCard_);
        lv_area_t a;
        lv_obj_get_coords(voiceCard_, &a);
        char xy[24];
        std::snprintf(xy, sizeof(xy), "%ld,%ld", long((a.x1 + a.x2) / 2), long((a.y1 + a.y2) / 2));
        len = WaveX::Debug::AppendKv(out, cap, len, "targetxy", xy);
    }
    return len;
}
bool UISampleRecordPage::consoleCommand(const char* args, char* reply, size_t cap) {
    unsigned source = 0;
    if (std::sscanf(args, "SOURCE %u", &source) == 1 && source <= REC_INTERNAL_MIX && ready() &&
        status_.state == REC_IDLE) {
        config_.source = static_cast<uint8_t>(source);
        render();
    } else if (!std::strncmp(args, "NAME ", 5)) {
        detail::CopyWireString(name_, sizeof(name_), args + 5);
        render();
    } else
        return false;
    std::snprintf(reply, cap, "OK");
    return true;
}
std::shared_ptr<UIPage> createSampleRecordPage() {
    return std::make_shared<UISampleRecordPage>();
}
}  // namespace wavex_ui
