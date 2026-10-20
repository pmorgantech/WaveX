// WaveX Sample Manager page
#include "ui/ui_sample_manager_page.h"

#include <esp_log.h>

#include "../components/ui_controls.h"
#include "../styles/ui_theme.h"
#include "debug/console_command.h"
#include "inter_mcu.h"
#include "ui/current_cursor.h"
#include "ui/current_sample.h"
#include "ui/current_track.h"
#include "ui/ui_navigator.h"
#include "ui/ui_pad_map_page.h"
#include "ui/ui_palette.h"
#include "ui/ui_play_page.h"

#include <cstdio>
#include <cstring>

namespace wavex_ui {

namespace {
static const char* TAG = "UI_SAMPLE_MGR";

// Local names for the shared palette (ui/ui_palette.h). These were
// hand-copied literals that had already drifted from it and from each
// other - three different "border" greys existed across five files - so a
// theme switch reached only the surfaces that happened to be in sync.
constexpr uint32_t kColPanel = palette::kColCard;
constexpr uint32_t kColBorder = palette::kColBorder;
constexpr uint32_t kColDim = palette::kColDim;
constexpr uint32_t kColGreen = palette::kColGreen;
constexpr uint32_t kColWarn = palette::kColOrange;

// The playback path takes 16-bit mono/stereo only (find_playable_sample on the
// backend). The browser will load 8 and 24-bit files quite happily, so a
// sample can be resident and still unplayable - worth saying on the row rather
// than leaving the user to discover it as silence.
bool meta_is_playable(const WaveX::Protocol::SampleMetadata& m) {
    return m.bits_per_sample == 16 && (m.channels == 1 || m.channels == 2);
}

// A take that was recorded or an edit that was rendered, and never written to the card,
// has no file path (its name is not a card path). It is playable but would not survive a
// Bank or Project load, so the card says so (sampling-and-recording.md, offline-sample-
// editing.md "Saved asset").
bool meta_is_unsaved(const WaveX::Protocol::SampleMetadata& m) {
    return std::strchr(m.name, '/') == nullptr;
}

// The sample cards take the left two thirds and the detail pane the right.
constexpr int kGridY = 14;
constexpr int kGridW = 820;
constexpr int kGridH = 396;
constexpr int kCardH = 92;
constexpr int kCardGap = 8;
constexpr int kCardW = (kGridW - kCardGap) / 2;
constexpr int kDetailX = UI_MARGIN_X + kGridW + 16;
constexpr int kDetailW = UI_SCREEN_WIDTH - UI_MARGIN_X - kDetailX;
// Inside the detail pane (20 px padded): the status line (two wrapped lines of
// UI_FONT_SMALL clear the card), the PLAY ON KEYS destination card, then the sample's
// details.
constexpr int kTargetCardY = 48;
constexpr int kTargetCardH = 64;
constexpr int kDetailTextY = kTargetCardY + kTargetCardH + 12;

// The destination card's tap opens the Track picker. Deferred: push() exits this page
// and deletes the card while LVGL is still dispatching the card's own event.
void openTrackPickerAsync(void*) {
    UINavigator::instance().openTrackPicker();
}

void format_frames(uint32_t frames, uint32_t rate, char* out, size_t n) {
    const uint32_t hz = rate ? rate : 48000;
    const uint32_t total_s = frames / hz;
    snprintf(out, n, "%lu:%02lu", (unsigned long)(total_s / 60), (unsigned long)(total_s % 60));
}
}  // namespace

void UISampleManagerPage::onEnter(lv_obj_t* parent) {
    lv_obj_clean(parent);

    root_ = lv_obj_create(parent);
    lv_obj_remove_style_all(root_);
    lv_obj_set_size(root_, lv_pct(100), lv_pct(100));
    lv_obj_set_style_bg_color(root_, UI_COLOR_BG, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(root_, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_remove_flag(root_, LV_OBJ_FLAG_SCROLLABLE);

    // The grid holds cards, not rows, so it is a plain container placed
    // absolutely and the cards are placed inside it - a flex column would
    // fight the two-column wrap the design asks for.
    list_ = lv_obj_create(root_);
    lv_obj_remove_style_all(list_);
    lv_obj_set_size(list_, kGridW, kGridH);
    lv_obj_set_pos(list_, UI_MARGIN_X, kGridY);
    lv_obj_set_style_bg_opa(list_, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_remove_flag(list_, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t* detail = lv_obj_create(root_);
    lv_obj_remove_style_all(detail);
    lv_obj_set_size(detail, kDetailW, kGridH);
    lv_obj_set_pos(detail, kDetailX, kGridY);
    lv_obj_set_style_bg_color(detail, UI_COLOR_CARD, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(detail, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_radius(detail, UI_RADIUS_CARD, LV_PART_MAIN);
    lv_obj_set_style_border_width(detail, UI_BORDER_WIDTH, LV_PART_MAIN);
    lv_obj_set_style_border_color(detail, UI_COLOR_LINE, LV_PART_MAIN);
    lv_obj_set_style_pad_all(detail, 20, LV_PART_MAIN);
    lv_obj_remove_flag(detail, LV_OBJ_FLAG_SCROLLABLE);

    status_label_ = lv_label_create(detail);
    lv_obj_set_style_text_font(status_label_, UI_FONT_SMALL, LV_PART_MAIN);
    lv_obj_set_style_text_color(status_label_, UI_COLOR_DIM, LV_PART_MAIN);
    lv_obj_set_width(status_label_, kDetailW - 40);
    lv_label_set_long_mode(status_label_, LV_LABEL_LONG_WRAP);
    lv_label_set_text(status_label_, "Samples resident in RAM");
    lv_obj_align(status_label_, LV_ALIGN_TOP_LEFT, 0, 0);

    if (select_only_) {
        // The picker says what it is choosing for.
        track_label_ = lv_label_create(detail);
        lv_obj_set_style_text_font(track_label_, UI_FONT_MONO_SMALL, LV_PART_MAIN);
        lv_obj_set_style_text_color(track_label_, UI_COLOR_FG, LV_PART_MAIN);
        lv_obj_align(track_label_, LV_ALIGN_TOP_LEFT, 0, kTargetCardY + 4);
    } else {
        // Play on keys claims the current Track: the card names it and what it holds, and
        // a tap opens the Track picker (the Card view's LOAD & PLAY card does the same).
        target_card_ = cardCreate(detail, 0, kTargetCardY, kDetailW - 40, kTargetCardH);
        lv_obj_add_flag(target_card_, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(
            target_card_,
            [](lv_event_t*) { lv_async_call(openTrackPickerAsync, nullptr); },
            LV_EVENT_CLICKED,
            nullptr);
        capsLabelCreate(target_card_, "PLAY ON KEYS", UI_PADDING_MEDIUM, 8);
        track_label_ = lv_label_create(target_card_);
        lv_obj_set_style_text_font(track_label_, UI_FONT_MONO_SMALL, LV_PART_MAIN);
        lv_obj_set_style_text_color(track_label_, UI_COLOR_FG, LV_PART_MAIN);
        lv_label_set_long_mode(track_label_, LV_LABEL_LONG_DOT);
        lv_obj_set_width(track_label_, kDetailW - 40 - 2 * UI_PADDING_MEDIUM);
        lv_obj_set_pos(track_label_, UI_PADDING_MEDIUM, 34);
    }
    target_text_[0] = '\0';

    detail_label_ = lv_label_create(detail);
    lv_obj_set_style_text_font(detail_label_, UI_FONT_SMALL, LV_PART_MAIN);
    lv_obj_set_style_text_color(detail_label_, UI_COLOR_DIM, LV_PART_MAIN);
    lv_label_set_long_mode(detail_label_, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(detail_label_, kDetailW - 40);
    lv_obj_align(detail_label_, LV_ALIGN_TOP_LEFT, 0, select_only_ ? 88 : kDetailTextY);
    lv_label_set_text(detail_label_, "");

    // The list is a window on the Pool, asked for on entry and again when
    // the Pool changes; the backend pushes every change it makes (load, edit,
    // unload, a Track bound or an import landing), so between those there is
    // nothing new to ask for. One 0xFF binding request covers all sixteen
    // Tracks: the backend paces the replies two per pass of its main loop,
    // which is what the old four-per-tick round-robin here was working
    // around from the wrong side of the link.
    page_first_ = 0;
    pool_revision_seen_ = inter_mcu_sample_pool_revision();
    cache_revision_seen_ = inter_mcu_sample_cache_revision();
    requestPage();
    inter_mcu_request_sample_mem_status();

    // An lv_timer runs in LVGL context with the lock held, so it may touch
    // widgets directly. Rebuilding from the cache is how new metadata reaches
    // the screen: the comm callback that fills that cache must not draw. The
    // tick itself is two counter reads when nothing has arrived.
    refresh_timer_ = lv_timer_create(refreshTimerCb, kRefreshMs, this);

    rebuildList();
    refreshDetail();
    refreshTrackLabel();
    if (!select_only_)
        inter_mcu_request_track_binding(getCurrentTrack());
}

void UISampleManagerPage::onExit() {
    play_intent_.Reset();
    if (refresh_timer_) {
        lv_timer_delete(refresh_timer_);
        refresh_timer_ = nullptr;
    }
    if (root_) {
        lv_obj_del(root_);
        root_ = nullptr;
        list_ = nullptr;
        status_label_ = nullptr;
        detail_label_ = nullptr;
        track_label_ = nullptr;
        target_card_ = nullptr;
    }
    target_text_[0] = '\0';
    for (auto& r: rows_) {
        r = Row{};
    }
    row_count_ = 0;
}

void UISampleManagerPage::refreshTimerCb(lv_timer_t* timer) {
    auto* self = static_cast<UISampleManagerPage*>(lv_timer_get_user_data(timer));
    if (!self) {
        return;
    }
    if (self->servicePlay())
        return;
    self->refreshTrackLabel();  // the Track's binding readback landing; else a strcmp
    // The Pool changed under the window (a push landed, or a status proved a
    // record gone): ask for the window again, and for the memory it now uses.
    // A request the link could not take is asked again next tick, so a full
    // TX queue delays the page rather than losing it.
    const uint32_t pool = inter_mcu_sample_pool_revision();
    if (pool != self->pool_revision_seen_ || self->page_request_pending_) {
        self->pool_revision_seen_ = pool;
        self->requestPage();
        inter_mcu_request_sample_mem_status();
    }
    // Something the page draws from arrived - a page, a record, a binding, a
    // status. Otherwise the widgets are left alone: a rebuild every tick
    // restyled rows under the user's finger for nothing.
    const uint32_t cache = inter_mcu_sample_cache_revision();
    if (cache != self->cache_revision_seen_) {
        self->cache_revision_seen_ = cache;
        self->rebuildList();
        self->refreshDetail();
    }
}

void UISampleManagerPage::requestPage() {
    page_request_pending_ =
        inter_mcu_request_sample_meta_page(page_first_, static_cast<uint8_t>(kMaxRows)) != ESP_OK;
}

const UISampleManagerPage::Row* UISampleManagerPage::focusedRow() const {
    if (focus_ < 0 || focus_ >= row_count_) {
        return nullptr;
    }
    return &rows_[focus_];
}

void UISampleManagerPage::rebuildList() {
    if (!list_) {
        return;
    }

    // The last page the Daisy sent for this window. Snapshot it first so the
    // row set cannot change under the rebuild.
    WaveX::Protocol::SampleMetadata metas[kMaxRows];
    uint16_t total = 0;
    uint16_t first = 0;
    int count = static_cast<int>(inter_mcu_get_sample_meta_page(metas, kMaxRows, &total, &first));
    if (first != page_first_) {
        // A page for a window we have since scrolled away from: keep the rows
        // until ours arrives rather than flash an empty list.
        count = -1;
    }
    pool_total_ = total;

    // The fill marks the cursor's Sample - the one Sample -> Edit shows.
    const uint16_t bound_id = getCurrentSampleId();

    // Runs every call, including the unchanged fast path below: an SFZ
    // import's samples live in the Daisy's own private registry
    // (sfz_loader.cpp), never pushed as MSG_SAMPLE_META, so `count` can sit
    // at 0 indefinitely while an import is actually resident - the "nothing
    // changed" path would otherwise never reach a status update at all. Both
    // registries share one allocator, so RAM in use with zero listed samples
    // is exactly that case, not "nothing loaded" (docs/roadmap.md "Sample
    // Manager cannot see an SFZ import's samples" - fixed properly by the
    // shared registry in track-and-patch-model.md §4; this is a status line
    // until then).
    if (count < 0) {
        return;
    }
    if (status_label_) {
        if (total > 0) {
            char s[80];
            if (total > kMaxRows) {
                snprintf(s,
                         sizeof(s),
                         "%u samples resident - showing %u-%u",
                         (unsigned)total,
                         (unsigned)(page_first_ + 1),
                         (unsigned)(page_first_ + count));
            } else {
                snprintf(
                    s, sizeof(s), "%u sample%s resident", (unsigned)total, total == 1 ? "" : "s");
            }
            lv_label_set_text(status_label_, s);
        } else {
            lv_label_set_text(status_label_, "No samples in RAM - load one from the Card view");
        }
    }

    // Same cards: leave the widgets alone. A page arrives for every Pool
    // change, most of which are edits to records already on it, and
    // rebuilding for those would restyle rows under the user's finger and
    // throw away focus. A card is the same when everything it prints is:
    // the badge names the Track a sample is bound to, and a bind elsewhere
    // (Browse, the sequencer) changes that without changing the row set.
    bool same = (count == row_count_);
    if (same) {
        for (int i = 0; i < count; ++i) {
            const auto& m = metas[i];
            const Row& r = rows_[i];
            if (m.sample_id != r.sample_id || m.used_by != r.used_by ||
                ((m.flags & WaveX::Protocol::SAMPLE_META_PINNED) != 0) != r.pinned ||
                meta_is_playable(m) != r.playable || meta_is_unsaved(m) != r.unsaved) {
                same = false;
                break;
            }
        }
    }
    if (same) {
        // Selection highlight can still have moved.
        styleRows(bound_id);
        return;
    }

    lv_obj_clean(list_);
    row_count_ = 0;
    for (auto& r: rows_) {
        r = Row{};
    }

    for (int i = 0; i < count; ++i) {
        const auto& m = metas[i];
        const int col = i % 2;
        const int row = i / 2;

        lv_obj_t* btn = lv_obj_create(list_);
        lv_obj_remove_style_all(btn);
        lv_obj_set_size(btn, kCardW, kCardH);
        lv_obj_set_pos(btn, col * (kCardW + kCardGap), row * (kCardH + kCardGap));
        lv_obj_set_style_bg_color(btn, UI_COLOR_CARD, LV_PART_MAIN);
        lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_radius(btn, UI_RADIUS_CARD, LV_PART_MAIN);
        lv_obj_set_style_border_width(btn, UI_BORDER_WIDTH, LV_PART_MAIN);
        lv_obj_set_style_border_color(btn, UI_COLOR_LINE, LV_PART_MAIN);
        lv_obj_set_style_pad_hor(btn, 16, LV_PART_MAIN);
        lv_obj_remove_flag(btn, LV_OBJ_FLAG_SCROLLABLE);
        {
            lv_obj_add_flag(btn, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_add_event_cb(
                btn,
                [](lv_event_t* event) {
                    auto* self = static_cast<UISampleManagerPage*>(lv_event_get_user_data(event));
                    if (self->play_intent_.Busy())
                        return;
                    if (self->play_intent_.Active())
                        self->cancelPlay("Selection changed. Track unchanged.");
                    auto* target = static_cast<lv_obj_t*>(lv_event_get_target(event));
                    for (int index = 0; index < self->row_count_; ++index) {
                        if (self->rows_[index].btn == target) {
                            self->focus_ = index;
                            self->styleRows(getCurrentSampleId());
                            self->refreshDetail();
                            break;
                        }
                    }
                },
                LV_EVENT_CLICKED,
                this);
        }

        // The basename, not the path. m.name carries the whole card path, and
        // on a card that fits about twenty characters the leading directories
        // are the part that is identical between every sample - what tells two
        // apart is at the end. The detail pane still shows the full path.
        const char* base = m.name;
        for (const char* p = m.name; *p; ++p) {
            if (*p == '/') {
                base = p + 1;
            }
        }

        lv_obj_t* label = lv_label_create(btn);
        lv_obj_set_style_text_font(label, UI_FONT_TITLE, LV_PART_MAIN);
        lv_obj_set_style_text_color(
            label, meta_is_playable(m) ? UI_COLOR_FG : UI_COLOR_WARN, LV_PART_MAIN);
        // Height pinned to one line as well as width: LONG_DOT only truncates
        // once the text exceeds BOTH, so a height-less label wraps to three
        // lines and spills out of a 92px card before any ellipsis appears.
        lv_obj_set_size(label, kCardW - 32 - 76, 34);
        lv_label_set_long_mode(label, LV_LABEL_LONG_DOT);
        lv_label_set_text(label, base);
        lv_obj_align(label, LV_ALIGN_TOP_LEFT, 0, 12);

        // The badge answers "is this one live" - an unsaved take or edit (it has no file
        // on the card), the Track whose Voice uses it, or that it is pinned resident
        // with no user. Those are the reasons a sample is taking up RAM.
        char badge_text[12] = {};
        bool bound_badge = false;
        const bool unsaved = meta_is_unsaved(m);
        if (unsaved) {
            snprintf(badge_text, sizeof(badge_text), "unsaved");
        }
        for (uint8_t t = 0; !unsaved && t < 16; ++t) {
            if (m.used_by & (1u << t)) {
                snprintf(badge_text, sizeof(badge_text), "T%u", trackDisplayNumber(t));
                bound_badge = true;
                break;
            }
        }
        if (!unsaved && !bound_badge && (m.flags & WaveX::Protocol::SAMPLE_META_PINNED)) {
            snprintf(badge_text, sizeof(badge_text), "loaded");
        }
        lv_obj_t* badge = nullptr;
        if (badge_text[0]) {
            badge = lv_label_create(btn);
            lv_label_set_text(badge, badge_text);
            lv_obj_set_style_text_font(badge, UI_FONT_MICRO, LV_PART_MAIN);
            lv_obj_set_style_radius(badge, UI_RADIUS_BADGE, LV_PART_MAIN);
            lv_obj_set_style_pad_all(badge, 4, LV_PART_MAIN);
            if (unsaved || bound_badge) {
                lv_obj_set_style_bg_color(
                    badge, unsaved ? UI_COLOR_WARN : UI_COLOR_OK, LV_PART_MAIN);
                lv_obj_set_style_bg_opa(badge, LV_OPA_COVER, LV_PART_MAIN);
                lv_obj_set_style_text_color(badge, UI_COLOR_ACCENT_FG, LV_PART_MAIN);
            } else {
                lv_obj_set_style_border_width(badge, UI_BORDER_WIDTH, LV_PART_MAIN);
                lv_obj_set_style_border_color(badge, UI_COLOR_LINE, LV_PART_MAIN);
                lv_obj_set_style_text_color(badge, UI_COLOR_DIM, LV_PART_MAIN);
            }
            lv_obj_align(badge, LV_ALIGN_TOP_RIGHT, 0, 12);
        }

        // Format chips, mono so the three of them line up card to card.
        const char* chips[3];
        // Wide enough for an unsigned that the compiler cannot bound: these
        // come off the wire, so "24" is expected but not guaranteed.
        char bits[16], rate[16];
        snprintf(bits, sizeof(bits), "%ub", (unsigned)m.bits_per_sample);
        snprintf(rate, sizeof(rate), "%uk", (unsigned)((m.sample_rate + 500) / 1000));
        chips[0] = bits;
        chips[1] = (m.channels == 2) ? "ST" : "MO";
        chips[2] = rate;
        int chip_x = 0;
        for (int c = 0; c < 3; ++c) {
            lv_obj_t* chip = lv_label_create(btn);
            lv_label_set_text(chip, chips[c]);
            lv_obj_set_style_text_font(chip, UI_FONT_MONO_MICRO, LV_PART_MAIN);
            lv_obj_set_style_text_color(chip, UI_COLOR_DIM, LV_PART_MAIN);
            lv_obj_set_style_bg_color(chip, UI_COLOR_CARD_ALT, LV_PART_MAIN);
            lv_obj_set_style_bg_opa(chip, LV_OPA_COVER, LV_PART_MAIN);
            lv_obj_set_style_radius(chip, 4, LV_PART_MAIN);
            lv_obj_set_style_pad_hor(chip, 7, LV_PART_MAIN);
            lv_obj_set_style_pad_ver(chip, 2, LV_PART_MAIN);
            lv_obj_align(chip, LV_ALIGN_BOTTOM_LEFT, chip_x, -12);
            lv_obj_update_layout(chip);
            chip_x += lv_obj_get_width(chip) + 8;
        }

        char dur[16];
        format_frames(m.total_frames, m.sample_rate, dur, sizeof(dur));
        lv_obj_t* dur_label = lv_label_create(btn);
        lv_label_set_text(dur_label, dur);
        lv_obj_set_style_text_font(dur_label, UI_FONT_MONO_SMALL, LV_PART_MAIN);
        lv_obj_set_style_text_color(dur_label, UI_COLOR_FG, LV_PART_MAIN);
        lv_obj_align(dur_label, LV_ALIGN_BOTTOM_RIGHT, 0, -12);

        rows_[i].btn = btn;
        rows_[i].label = label;
        rows_[i].badge = badge;
        rows_[i].dur = dur_label;
        rows_[i].sample_id = m.sample_id;
        rows_[i].used_by = m.used_by;
        rows_[i].pinned = (m.flags & WaveX::Protocol::SAMPLE_META_PINNED) != 0;
        rows_[i].playable = meta_is_playable(m);
        rows_[i].unsaved = unsaved;
        ++row_count_;
    }

    if (focus_ >= row_count_) {
        focus_ = row_count_ > 0 ? row_count_ - 1 : 0;
    }
    // New cards carry no ring or fill yet. This used to be left to the next
    // tick's "same rows" pass, which ran every 500 ms whether or not
    // anything had arrived; now nothing runs until something does.
    styleRows(bound_id);
}

// Focus is the accent border; "the cursor's Sample" is the card fill. They are
// different questions and the card has to be able to answer both at once.
void UISampleManagerPage::styleRows(uint16_t bound_id) {
    for (int i = 0; i < row_count_; ++i) {
        if (!rows_[i].btn || !lv_obj_is_valid(rows_[i].btn)) {
            continue;
        }
        const bool sel = rows_[i].sample_id == bound_id;
        const bool foc = (i == focus_);
        lv_obj_set_style_border_color(
            rows_[i].btn, foc ? UI_COLOR_ACCENT : UI_COLOR_LINE, LV_PART_MAIN);
        lv_obj_set_style_border_width(
            rows_[i].btn, foc ? UI_BORDER_WIDTH_FOCUS : UI_BORDER_WIDTH, LV_PART_MAIN);
        lv_obj_set_style_bg_color(
            rows_[i].btn, sel ? UI_COLOR_CARD_ALT : UI_COLOR_CARD, LV_PART_MAIN);
    }
}

void UISampleManagerPage::refreshDetail() {
    UINavigator::instance().refreshSoftkeys();
    if (!detail_label_) {
        return;
    }
    const Row* row = focusedRow();
    if (!row) {
        lv_label_set_text(detail_label_, "");
        return;
    }
    WaveX::Protocol::SampleMetadata m;
    if (!inter_mcu_get_sample_meta(row->sample_id, &m)) {
        lv_label_set_text(detail_label_, "");
        return;
    }

    char action[128];
    if (select_only_) {
        snprintf(action, sizeof(action), "Select opens this sample in the editor.");
    } else if (meta_is_unsaved(m)) {
        snprintf(action,
                 sizeof(action),
                 "Unsaved: no file on the card yet. Edit it, then Save from Sample > Edit.");
    } else {
        snprintf(
            action,
            sizeof(action),
            "Play on keys makes a full-keyboard Voice on this Track. To Voice edits a sample map.");
    }
    char text[420];
    snprintf(text,
             sizeof(text),
             "%.48s\n\n"
             "id %u   %u Hz   %u-bit %s\n"
             "%lu frames\n"
             "region %lu - %lu\n"
             "loop %s (%lu - %lu)\n"
             "gain %+.1f dB\n\n"
             "%s",
             m.name,
             (unsigned)m.sample_id,
             (unsigned)m.sample_rate,
             (unsigned)m.bits_per_sample,
             m.channels == 2 ? "stereo" : "mono",
             (unsigned long)m.total_frames,
             (unsigned long)m.start_frame,
             (unsigned long)m.end_frame,
             m.loop_enabled ? "on" : "off",
             (unsigned long)m.loop_start,
             (unsigned long)m.loop_end,
             (double)m.gain_db_x10 / 10.0,
             action);
    lv_label_set_text(detail_label_, text);
}

// The destination under PLAY ON KEYS: the current Track and what it holds, so the
// Replace prompt is never a surprise and the occupant is visible before the Track is
// claimed (track-and-patch-model.md §1.3).
void UISampleManagerPage::refreshTrackLabel() {
    if (!track_label_) {
        return;
    }
    if (select_only_) {
        lv_label_set_text(track_label_, "Choose a sample to edit");
        return;
    }
    char target[sizeof(target_text_)];
    formatTrackTarget(target, sizeof(target), getCurrentTrack());
    if (std::strcmp(target, target_text_) != 0) {
        std::memcpy(target_text_, target, sizeof(target_text_));
        lv_label_set_text(track_label_, target_text_);
    }
}

void UISampleManagerPage::moveFocus(int delta) {
    if (row_count_ == 0) {
        return;
    }
    // Past either end of the page: turn it, wrapping around the whole Pool
    // the way a single page always wrapped. The rows change when the next
    // page lands; until then the focus sits at the edge.
    const int next = focus_ + delta;
    if (next >= row_count_) {
        const bool more = page_first_ + row_count_ < pool_total_;
        page_first_ = more ? static_cast<uint16_t>(page_first_ + kMaxRows) : 0;
        focus_ = 0;
        requestPage();
    } else if (next < 0) {
        if (page_first_ > 0) {
            page_first_ =
                static_cast<uint16_t>(page_first_ >= kMaxRows ? page_first_ - kMaxRows : 0);
        } else if (pool_total_ > kMaxRows) {
            page_first_ = static_cast<uint16_t>(((pool_total_ - 1) / kMaxRows) * kMaxRows);
        }
        focus_ = kMaxRows - 1;  // clamped to the page's row count once it lands
        requestPage();
    } else {
        focus_ = next;
    }
    rebuildList();
    refreshDetail();
}

void UISampleManagerPage::onTrackChanged() {
    if (play_intent_.Active())
        cancelPlay("Track changed. Check its sound before trying again.");
    refreshTrackLabel();
    rebuildList();
    refreshDetail();
}

void UISampleManagerPage::unloadFocused() {
    const Row* row = focusedRow();
    if (!row) {
        return;
    }
    const uint16_t id = row->sample_id;
    if (inter_mcu_send_sample_unload(id) != ESP_OK) {
        if (status_label_) {
            lv_label_set_text(status_label_, "Unload failed - link busy?");
        }
        return;
    }
    // The row disappears when the backend's metadata push lands, not here: the
    // backend is the authority on what is resident, and guessing would let the
    // list drift from RAM the moment an unload failed on that side.
    if (status_label_) {
        lv_label_set_text(status_label_, "Unloading...");
    }
}

// Sets the row's sample as the cursor's Sample (track-and-patch-model.md §6 stage 0)
// and opens it in Sample -> Edit: the Samples tab picks, Edit edits. EDIT and the Edit
// softkey are the same action (Voice/Preset roadmap decisions 17 and 19).
bool UISampleManagerPage::editFocused() {
    const Row* row = focusedRow();
    if (!row) {
        return false;
    }
    setCurrentSampleId(row->sample_id);
    return UINavigator::instance().openModeTab(UiMode::Sample, modetab::kSampleEdit);
}

// Assign to the cursor Voice; its actual map mode is followed by the map page.
void UISampleManagerPage::assignToVoice() {
    const Row* row = focusedRow();
    if (!row) {
        return;
    }
    if (!row->playable) {
        if (status_label_)
            lv_label_set_text(status_label_,
                              "Not playable: the playback path takes 16-bit mono/stereo only");
        return;
    }
    setCurrentSampleId(row->sample_id);
    UINavigator::instance().push(createSampleAssignmentPage(row->sample_id));
}

void UISampleManagerPage::cancelPlay(const char* message) {
    play_intent_.Reset();
    if (status_label_)
        lv_label_set_text(status_label_, message);
    UINavigator::instance().refreshSoftkeys();
}
void UISampleManagerPage::playOnKeys() {
    using namespace WaveX::Protocol;
    const auto* row = focusedRow();
    SampleMetadata meta{};
    const auto session = inter_mcu_sample_session();
    TrackBindingMessage binding;
    if (play_intent_.Busy() || !row)
        return;
    if (!session.boot || !inter_mcu_backend_link_alive() ||
        !inter_mcu_get_sample_meta(row->sample_id, &meta) || !(meta.flags & SAMPLE_META_RESIDENT) ||
        !meta_is_playable(meta)) {
        cancelPlay("Sample unavailable or not playable");
        return;
    }
    if (!inter_mcu_get_track_binding(getCurrentTrack(), &binding, 1500) ||
        binding.state == TRACK_BINDING_LOADING) {
        inter_mcu_request_track_binding(getCurrentTrack());
        lv_label_set_text(status_label_, "Reading Track. Choose Play on keys when ready.");
        return;
    }
    if (play_intent_.phase == SamplePlayIntent::Phase::Confirm) {
        if (row->sample_id != play_sample_ ||
            !play_intent_.Confirm(getCurrentTrack(), session.epoch, binding)) {
            cancelPlay("Selection changed. Choose Play on keys again.");
            return;
        }
    } else {
        if (!play_intent_.Begin(binding, session.epoch))
            return;
        play_sample_ = row->sample_id;
        if (play_intent_.phase == SamplePlayIntent::Phase::Confirm) {
            lv_label_set_text_fmt(
                status_label_,
                "Play on Track %u? Replaces %.40s (it stays in the Pool). Tap the Track card "
                "to choose another Track.",
                binding.track + 1u,
                binding.name[0] ? binding.name : "its sound");
            UINavigator::instance().refreshSoftkeys();
            return;
        }
    }
    if (!play_intent_.Loaded(play_sample_, getCurrentTrack(), session.epoch, binding)) {
        cancelPlay("Track changed. Choose Play on keys again.");
        return;
    }
    if (auditioning_)
        auditionFocused();
    if (!play_intent_.Ready(binding) &&
        inter_mcu_send_sample_select(play_sample_, binding.track) != ESP_OK) {
        cancelPlay("Track request failed. Try again.");
        return;
    }
    play_started_ = lv_tick_get();
    lv_label_set_text(status_label_, "Preparing keyboard... waiting for Track confirmation");
    UINavigator::instance().refreshSoftkeys();
}
bool UISampleManagerPage::servicePlay() {
    const auto now = lv_tick_get();
    if (!select_only_ && inter_mcu_backend_link_alive() && uint32_t(now - play_polled_) >= 500u) {
        play_polled_ = now;
        inter_mcu_request_track_binding(getCurrentTrack());
    }
    if (!play_intent_.Active())
        return false;
    if (!inter_mcu_backend_link_alive() || inter_mcu_sample_session().epoch != play_intent_.epoch ||
        getCurrentTrack() != play_intent_.before.track) {
        cancelPlay("Connection or Track changed. Check the Track before trying again.");
        return false;
    }
    if (!play_intent_.Busy())
        return false;
    if (uint32_t(lv_tick_get() - play_started_) >= 5000u) {
        cancelPlay("Result unconfirmed. Check the Track before trying again.");
        return false;
    }
    WaveX::Protocol::TrackBindingMessage binding;
    if (!inter_mcu_get_track_binding(play_intent_.before.track, &binding, 1500) ||
        !play_intent_.Ready(binding))
        return false;
    play_intent_.Reset();
    setCurrentSampleId(play_sample_);
    followCurrentTrack();
    UIPlayPage::setRememberedKeysSurface(true);
    return UINavigator::instance().openModeTab(UiMode::Play, modetab::kPlayPerform);
}

// Streams the focused sample from the Pool without claiming a Track (the Sample editor's
// audition path); pressed again it stops.
void UISampleManagerPage::auditionFocused() {
    if (auditioning_) {
        auditioning_ = inter_mcu_send_sample_stop_req() != ESP_OK;
        if (status_label_)
            lv_label_set_text(status_label_, auditioning_ ? "Stop request failed" : "Stopped");
        UINavigator::instance().refreshSoftkeys();
        return;
    }
    const Row* row = focusedRow();
    if (!row) {
        return;
    }
    if (inter_mcu_send_sample_audition(row->sample_id) == ESP_OK) {
        auditioning_ = true;
        if (status_label_)
            lv_label_set_text(status_label_, "Audition requested");
    } else if (status_label_) {
        lv_label_set_text(status_label_, "Audition request failed");
    }
    UINavigator::instance().refreshSoftkeys();
}

void UISampleManagerPage::selectFocused() {
    const Row* row = focusedRow();
    WaveX::Protocol::SampleMetadata meta{};
    // Revalidate against the cache at activation; a removed row or an old page
    // must not change selection while a replacement page is in flight.
    WaveX::Protocol::SampleMetadata page[kMaxRows]{};
    uint16_t total = 0, first = 0;
    const auto count = inter_mcu_get_sample_meta_page(page, kMaxRows, &total, &first);
    if (!inter_mcu_backend_link_alive() || !row || first != page_first_ ||
        focus_ >= static_cast<int>(count) || page[focus_].sample_id != row->sample_id ||
        !inter_mcu_get_sample_meta(row->sample_id, &meta) ||
        !(meta.flags & WaveX::Protocol::SAMPLE_META_RESIDENT)) {
        lv_label_set_text(status_label_, "Sample unavailable - refresh the list");
        return;
    }
    setCurrentSampleId(row->sample_id);
    UINavigator::instance().pop();
}

void UISampleManagerPage::onInput(const InputEvent& evt) {
    if (play_intent_.Active())
        return;
    switch (evt.type) {
        // Clockwise (positive steps()) moves focus forward. EncoderDown used
        // to mean forward here - a compensation for a backwards-counting
        // encoder. Direction is set once per encoder in hardware_config.h
        // (WAVEX_*_DIRECTION), never in a page.
        case InputType::EncoderRight:
        case InputType::EncoderLeft:
        case InputType::EncoderUp:
        case InputType::EncoderDown:
            moveFocus(evt.steps() > 0 ? +1 : -1);
            break;
        case InputType::ButtonPress:
        case InputType::EncoderClick:
            // Select on the list is EDIT (decision 17); the picker's Select is its own.
            if (!evt.isSelect())
                break;
            if (select_only_)
                selectFocused();
            else
                editFocused();
            break;
        default:
            break;
    }
}

std::array<Softkey, NUM_SOFTKEYS> UISampleManagerPage::getSoftkeys() {
    std::array<Softkey, NUM_SOFTKEYS> keys{};
    if (select_only_) {
        keys[0] = {"Cancel", []() { UINavigator::instance().pop(); }};
        keys[1] = {"Select", [this]() { selectFocused(); }};
        keys[3] = {"Previous", [this]() { moveFocus(-1); }};
        keys[4] = {"Next", [this]() { moveFocus(1); }};
        keys[5] = {"Refresh", [this]() { requestPage(); }};
        return keys;
    }
    const bool have = focusedRow() != nullptr;
    const bool playable = have && focusedRow()->playable && inter_mcu_backend_link_alive();
    if (play_intent_.Active()) {
        char label[24];
        std::snprintf(label, sizeof(label), "Replace T%u", play_intent_.before.track + 1u);
        keys[1] = {play_intent_.Busy() ? "Preparing keys" : label,
                   [this] { playOnKeys(); },
                   !play_intent_.Busy(),
                   "Waiting for Track confirmation"};
        keys[1].role = SoftkeyRole::Primary;
        // Cancel takes slot 0 while the Replace prompt owns the row (the Samples tab's
        // Memory/Card toggle yields it); see ui-architecture.md "Back and softkeys".
        keys[0] = {"Cancel",
                   [this] { cancelPlay("Track unchanged"); },
                   !play_intent_.Busy(),
                   "Waiting for Track confirmation"};
        return keys;
    }
    keys[1] = {"Play on keys", [this] { playOnKeys(); }, playable, "Select a playable sample"};
    keys[1].role = SoftkeyRole::Primary;
    keys[2] = {"To Voice", [this] { assignToVoice(); }, playable, "Select a playable sample"};
    keys[3] = {"Edit", [this] { editFocused(); }, have, "No sample selected"};
    keys[4] = {auditioning_ ? "Stop" : "Audition",
               [this] { auditionFocused(); },
               have || auditioning_,
               "No sample selected"};
    keys[4].active = auditioning_;
    return keys;
}

std::array<Softkey, NUM_SOFTKEYS> UISampleManagerPage::getShiftedSoftkeys() {
    if (select_only_ || play_intent_.Active())
        return getSoftkeys();
    std::array<Softkey, NUM_SOFTKEYS> keys{};
    const bool have = focusedRow() != nullptr;
    keys[1] = {"Previous", [this]() { moveFocus(-1); }};
    keys[2] = {"Next", [this]() { moveFocus(+1); }};
    keys[3] = {"Unload", [this] { unloadFocused(); }, have, "No sample selected"};
    keys[3].role = SoftkeyRole::Destructive;
    keys[5] = {"Refresh", [this]() {
                   requestPage();
                   inter_mcu_request_sample_mem_status();
               }};
    return keys;
}

// EDIT on the Memory list: the focused sample becomes the cursor's Sample and Sample ->
// Edit opens on it.
bool UISampleManagerPage::canEdit() const {
    return !select_only_ && !play_intent_.Active() && focusedRow() != nullptr;
}

bool UISampleManagerPage::onEdit() {
    return canEdit() && editFocused();
}

// Debug harness: the focused row and the status line, which is where Unload and
// Audition explain themselves.
size_t UISampleManagerPage::consoleState(char* out, size_t cap, size_t len) {
    using namespace WaveX::Debug;
    const Row* row = focusedRow();
    len = AppendKvInt(out, cap, len, "rows", row_count_);
    len = AppendKvInt(out, cap, len, "total", pool_total_);
    len = AppendKvInt(out, cap, len, "first", page_first_);
    len = AppendKvInt(out, cap, len, "focusid", row ? row->sample_id : 0);
    len = AppendKvInt(out, cap, len, "focusused", row ? row->used_by : 0);
    len = AppendKvInt(out, cap, len, "focuspinned", row && row->pinned ? 1 : 0);
    len = AppendKvInt(out, cap, len, "focusunsaved", row && row->unsaved ? 1 : 0);
    len = AppendKvText(
        out, cap, len, "status", status_label_ ? lv_label_get_text(status_label_) : "");
    // The PLAY ON KEYS destination: its text, and its centre for a TAP through the touch path.
    len = AppendKvText(out, cap, len, "target", target_text_);
    if (target_card_) {
        lv_obj_update_layout(target_card_);
        lv_area_t a;
        lv_obj_get_coords(target_card_, &a);
        char xy[24];
        snprintf(xy, sizeof(xy), "%ld,%ld", long((a.x1 + a.x2) / 2), long((a.y1 + a.y2) / 2));
        len = AppendKv(out, cap, len, "targetxy", xy);
    }
    return len;
}

std::shared_ptr<UIPage> createSamplePickerPage() {
    return std::make_shared<UISampleManagerPage>(true);
}

std::shared_ptr<UIPage> createSampleManagerPage() {
    return std::make_shared<UISampleManagerPage>();
}

}  // namespace wavex_ui
