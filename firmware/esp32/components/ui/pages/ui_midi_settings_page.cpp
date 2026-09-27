#include "config/hardware_config.h"
#include "debug/console_command.h"
#include "ui/ui_main_menu.h"
#include "ui/ui_settings_page.h"
#include "usb_midi_port.h"

namespace wavex_ui {
namespace {
using wavex_midi::UsbMode;
const char* modeName(UsbMode mode) {
    return mode == UsbMode::Storage ? "Storage" : mode == UsbMode::Host ? "Host" : "Device";
}
// The mode row's hint depends on which draft is picked, the same fact the
// row used to state as two separate static "USB Device"/"USB Host" rows -
// folded into one live subtitle now that the row itself is a Segmented
// control rather than a plain value.
const char* modeHint(UsbMode mode) {
    return mode == UsbMode::Storage ? "USB stick / sample import"
           : mode == UsbMode::Host  ? "MIDI 1.0 adapter / first cable"
                                    : "Connect to computer / DAW";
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
            2,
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
        setAction("Receive channel", [] { UINavigator::instance().jumpToRoot(RootGroup::Track); });
        // Two chips in the mock (CC1 / Ch. Pressure); the engine's Info
        // control column draws one chip or one text run, not both, so this
        // stays plain text rather than inventing a two-chip row shape for a
        // single occurrence.
        addInfo("Expression", "CC1 / Ch. Pressure");
        setDesc("Expression", "Routed to Instrument Mod");
        addUnimplemented("Velocity curve", "Velocity passes through unchanged");

        addSection("CLOCK");
        // The mock draws these as live segmented controls, but MIDI does not
        // own clock source/output - the Sequencer does - so a control here
        // would silently do nothing on press. Honest Info rows instead.
        addInfo("Clock source", "Internal or MIDI");
        setDesc("Clock source", "Set in Sequencer; saved with Project");
        addInfo("MIDI clock out", "DIN / USB");
        setDesc("MIDI clock out", "Automatic on available ports; follows transport");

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
        keys[2] = {"USB role",
                   [this] { updateSetting(portModeIndex_, (static_cast<int>(draft_) + 1) % 3); },
                   state.connection != wavex_midi::UsbConnection::Disabled && !state.saving,
                   "USB disabled or saving"};
        keys[4] = {"Save mode",
                   [this] {
                       wavex_midi::SaveUsbMode(draft_);
                       refresh();
                   },
                   state.connection != wavex_midi::UsbConnection::Disabled && !state.saving &&
                       (draft_ != state.saved || state.save_result != ESP_OK),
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
        return AppendKvInt(out, cap, len, "usbsaveerror", state.save_result);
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
        const unsigned flags =
            unsigned(state.saving) | (unsigned(draft_ != state.saved) << 1) |
            (unsigned(state.save_result != ESP_OK) << 2) |
            (unsigned(state.connection == wavex_midi::UsbConnection::Disabled) << 3);
        if (flags != soft_state_) {
            soft_state_ = flags;
            UINavigator::instance().refreshSoftkeys();
        }
    }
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
