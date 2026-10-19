#include "config/hardware_config.h"
#include "debug/console_command.h"
#include "midi_settings_store.h"
#include "ui/ui_settings_page.h"
#include "ui/ui_system_pages.h"
#include "usb_midi_port.h"

namespace wavex_ui {
namespace {
using wavex_midi::UsbMode;
using wavex_midi::VelocityCurve;
const char* curveName(int curve) {
    constexpr const char* names[] = {"Linear", "Soft", "Hard", "Fixed 100"};
    return curve >= 0 && curve < 4 ? names[curve] : "Unknown";
}
const char* routeName(int ports) {
    constexpr const char* names[] = {"Off", "DIN", "USB", "Both"};
    return ports >= 0 && ports < 4 ? names[ports] : "Unknown";
}
const char* modeName(UsbMode mode) {
    return mode == UsbMode::Host ? "Host" : "Device";
}
// The mode row's hint depends on which draft is picked, the same fact the
// row used to state as two separate static "USB Device"/"USB Host" rows -
// folded into one live subtitle now that the row itself is a Segmented
// control rather than a plain value.
const char* modeHint(UsbMode mode) {
    return mode == UsbMode::Host ? "MIDI 1.0 adapter / first cable" : "Connect to computer / DAW";
}
const char* connectionText(wavex_midi::UsbConnection connection) {
    using Connection = wavex_midi::UsbConnection;
    switch (connection) {
        case Connection::Starting:
            return "Starting";
        case Connection::Waiting:
            return "Waiting for connection";
        case Connection::Connected:
            return "Connected";
        case Connection::Unsupported:
            return "Unsupported adapter";
        case Connection::Error:
            return "Error - reconnect / restart";
        case Connection::Disabled:
            return "Disabled";
    }
    return "Disabled";
}
const char* modeChangeText(const wavex_midi::UsbPortStatus& state, UsbMode draft) {
    return state.saving                  ? "Saving..."
           : state.save_result != ESP_OK ? "Save failed - retry"
           : draft != state.saved        ? "Select, then Save mode"
           : state.saved != state.active ? "Saved - restart to apply"
                                         : "Save + restart to change";
}
class MidiSettingsPage : public UISettingsPage {
   public:
    MidiSettingsPage() : UISettingsPage("MIDI") {}
    void onEnter(lv_obj_t* parent) override {
        settings_.clear();
        const auto state = wavex_midi::ReadUsbPort();
        draft_ = state.saved;
        route_draft_ = wavex_midi::ReadClockRoute().saved;
        curve_draft_ = wavex_midi::ReadVelocity().saved;
        soft_state_ = ~0u;

        addSection("INPUTS");

        // Index captured rather than assumed: a Section entry ahead of this
        // row means it is no longer settings_[0], and the softkey below has
        // to reach the same row the encoder and the segmented control do.
        portModeIndex_ = static_cast<int>(settings_.size());
#if WAVEX_ESP_USB_MIDI_ENABLED && (WAVEX_USB_MIDI_INPUT_ENABLED || WAVEX_USB_MIDI_OUTPUT_ENABLED)
        addSetting(
            "USB port mode",
            static_cast<int>(draft_),
            0,
            1,
            [this](int value) {
                draft_ = static_cast<UsbMode>(value);
                refresh();
            },
            [](int value) { return std::string(modeName(static_cast<UsbMode>(value))); });
        // Device/Host are named modes, not an on/off flag: a Segmented
        // control reads better than a toggle for a two-value row here.
        setSegmented("USB port mode");
        setDesc("USB port mode", modeHint(draft_));
#else
        addInfo("USB port mode", "disabled in build");
        portModeIndex_ = -1;
#endif
        // A fake "USB MIDI in" toggle would claim a setting that does not
        // exist; these four honest, already-real rows replace it. Seeded
        // with the real current text rather than "" - the control column is
        // now sized to fit its own content once, at rebuild, and a row that
        // starts empty and is immediately overwritten by the refresh() call
        // below would leave the title sized for zero width, not for
        // "Connected" or "Unsupported adapter".
        addInfo("USB active mode", modeName(state.active));
        setDesc("USB active mode", "What the port is running now");
        addInfo("USB connection", connectionText(state.connection));
        setDesc("USB connection", "Cable / adapter state");
        addInfo("USB saved mode", modeName(state.saved));
        setDesc("USB saved mode", "Used after restart");
        addInfo("USB mode change", modeChangeText(state, draft_));
        setDesc("USB mode change", "Status of Save mode, below");
        addInfo("DIN MIDI in", WAVEX_ESP_DIN_MIDI_ENABLED ? "Enabled" : "UNAVAILABLE");
        setDesc("DIN MIDI in",
                WAVEX_ESP_DIN_MIDI_ENABLED ? "5-pin DIN input" : "Not included in this build");
        addInfo("Receive channel", "Open Project");
        setDesc("Receive channel", "Set per Track");
        setAction("Receive channel", [] {
            UINavigator::instance().openModeTab(UiMode::Sequence, modetab::kSequenceTracks);
        });
        // Two chips in the mock (CC1 / Ch. Pressure); the engine's Info
        // control column draws one chip or one text run, not both, so this
        // stays plain text rather than inventing a two-chip row shape for a
        // single occurrence.
        addInfo("Expression", "CC1 / Ch. Pressure");
        setDesc("Expression", "Routed to Voice Mod");
        addSetting(
            "Velocity curve",
            static_cast<int>(curve_draft_),
            0,
            3,
            [this](int value) {
                curve_draft_ = static_cast<VelocityCurve>(value);
                refresh();
            },
            [](int value) { return std::string(curveName(value)); });
        setSegmented("Velocity curve");
        setDesc("Velocity curve", "DIN / USB input; Save curve applies to new notes");
        addInfo("Velocity status", "Select, then Save curve");
        setDesc("Velocity status", "Soft raises dynamics; Hard lowers; Fixed uses 100");

        addSection("CLOCK");
        addInfo("Clock source", "Internal or MIDI");
        setDesc("Clock source", "Set in Sequencer; saved with Project");
        addSetting(
            "MIDI clock out",
            route_draft_,
            0,
            3,
            [this](int value) {
                route_draft_ = static_cast<uint8_t>(value);
                refresh();
            },
            [](int value) { return std::string(routeName(value)); });
        setSegmented("MIDI clock out");
        setDesc("MIDI clock out", "Clock, Start/Stop and position; Save clock to apply");
        addInfo("Clock route status", "Select, then Save clock");
        setDesc("Clock route status", "Device preference; available outputs only");

        UISettingsPage::onEnter(parent);
        refresh();
        timer_ = lv_timer_create(
            [](lv_timer_t* timer) {
                static_cast<MidiSettingsPage*>(lv_timer_get_user_data(timer))->refresh();
            },
            100,
            this);
    }
    void onExit() override {
        if (timer_)
            lv_timer_delete(timer_);
        timer_ = nullptr;
        UISettingsPage::onExit();
    }
    std::array<Softkey, NUM_SOFTKEYS> getSoftkeys() override {
        auto keys = UISettingsPage::getSoftkeys();
        const auto state = wavex_midi::ReadUsbPort();
        keys[2] = {draft_ == UsbMode::Device ? "Use Host" : "Use Device",
                   [this] { updateSetting(portModeIndex_, draft_ == UsbMode::Device ? 1 : 0); },
                   state.connection != wavex_midi::UsbConnection::Disabled && !state.saving,
                   "USB disabled or saving"};
        const auto velocity = wavex_midi::ReadVelocity();
        keys[3] = {"Save curve",
                   [this] {
                       wavex_midi::SaveVelocity(curve_draft_);
                       refresh();
                   },
                   !velocity.saving && (curve_draft_ != velocity.saved || velocity.error != ESP_OK),
                   "No change or save in progress"};
        keys[4] = {"Save mode",
                   [this] {
                       wavex_midi::SaveUsbMode(draft_);
                       refresh();
                   },
                   state.connection != wavex_midi::UsbConnection::Disabled && !state.saving &&
                       (draft_ != state.saved || state.save_result != ESP_OK),
                   "No change or save in progress"};
        const auto route = wavex_midi::ReadClockRoute();
        keys[5] = {"Save clock",
                   [this] {
                       wavex_midi::SaveClockRoute(route_draft_);
                       refresh();
                   },
                   !route.saving && (route_draft_ != route.saved || route.error != ESP_OK),
                   "No change or save in progress"};
        return keys;
    }
    size_t consoleState(char* out, size_t cap, size_t len) override {
        const auto state = wavex_midi::ReadUsbPort();
        using WaveX::Debug::AppendKvInt;
        len = AppendKvInt(out, cap, len, "usbmode", static_cast<int>(state.active));
        len = AppendKvInt(out, cap, len, "usbsaved", static_cast<int>(state.saved));
        len = AppendKvInt(out, cap, len, "usbconnection", static_cast<int>(state.connection));
        len = AppendKvInt(out, cap, len, "usbsaving", state.saving);
        len = AppendKvInt(out, cap, len, "usbsaveerror", state.save_result);
        const auto route = wavex_midi::ReadClockRoute();
        len = AppendKvInt(out, cap, len, "clockports", route.active);
        len = AppendKvInt(out, cap, len, "clocksaved", route.saved);
        len = AppendKvInt(out, cap, len, "clocksaving", route.saving);
        len = AppendKvInt(out, cap, len, "clockerror", route.error);
        const auto velocity = wavex_midi::ReadVelocity();
        len = AppendKvInt(out, cap, len, "velocitycurve", static_cast<int>(velocity.active));
        len = AppendKvInt(out, cap, len, "velocitysaved", static_cast<int>(velocity.saved));
        len = AppendKvInt(out, cap, len, "velocitysaving", velocity.saving);
        return AppendKvInt(out, cap, len, "velocityerror", velocity.error);
    }

   private:
    // Looked up by label, not a fixed row index: Section headers and the
    // build-time #if above both shift where a given row lands in settings_,
    // and other agents' pages already showed the index approach breaks the
    // moment a row is inserted ahead of one.
    void info(const char* label, const char* value) {
        for (size_t i = 0; i < settings_.size(); ++i) {
            if (settings_[i].label != label) {
                continue;
            }
            if (settings_[i].text == value) {
                return;
            }
            settings_[i].text = value;
            if (i < valueLabels_.size() && valueLabels_[i]) {
                lv_label_set_text(valueLabels_[i], value);
            }
            return;
        }
    }
    void refresh() {
        const auto state = wavex_midi::ReadUsbPort();
#if WAVEX_ESP_USB_MIDI_ENABLED && (WAVEX_USB_MIDI_INPUT_ENABLED || WAVEX_USB_MIDI_OUTPUT_ENABLED)
        setDesc("USB port mode", modeHint(draft_));
#endif
        info("USB active mode", modeName(state.active));
        info("USB connection", connectionText(state.connection));
        info("USB saved mode", modeName(state.saved));
        info("USB mode change", modeChangeText(state, draft_));
        const auto route = wavex_midi::ReadClockRoute();
        info("Clock route status",
             route.saving                  ? "Saving..."
             : route.error != ESP_OK       ? "Save failed - retry"
             : route_draft_ != route.saved ? "Select, then Save clock"
                                           : "Saved and active");
        const auto velocity = wavex_midi::ReadVelocity();
        info("Velocity status",
             velocity.saving                  ? "Saving..."
             : velocity.error != ESP_OK       ? "Save failed - retry"
             : curve_draft_ != velocity.saved ? "Select, then Save curve"
                                              : "Saved and active");
        const unsigned flags =
            (unsigned(velocity.saving) << 7) | (unsigned(curve_draft_ != velocity.saved) << 8) |
            (unsigned(velocity.error != ESP_OK) << 9) | (unsigned(route.saving) << 4) |
            (unsigned(route_draft_ != route.saved) << 5) | (unsigned(route.error != ESP_OK) << 6) |
            unsigned(state.saving) | (unsigned(draft_ != state.saved) << 1) |
            (unsigned(state.save_result != ESP_OK) << 2) |
            (unsigned(state.connection == wavex_midi::UsbConnection::Disabled) << 3);
        if (flags != soft_state_) {
            soft_state_ = flags;
            UINavigator::instance().refreshSoftkeys();
        }
    }
    VelocityCurve curve_draft_ = VelocityCurve::Linear;
    uint8_t route_draft_ = 3;
    UsbMode draft_ = UsbMode::Device;
    lv_timer_t* timer_ = nullptr;
    unsigned soft_state_ = ~0u;
    int portModeIndex_ = -1;
};
}  // namespace
std::shared_ptr<UIPage> createMidiSettingsPage() {
    return std::make_shared<MidiSettingsPage>();
}
}  // namespace wavex_ui
