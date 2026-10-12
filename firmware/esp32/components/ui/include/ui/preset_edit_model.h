#pragma once
// Delivery state for the Preset editor (Voice/Preset roadmap Stage 6b). The
// Daisy owns the Preset: every accepted edit returns the whole authoritative
// Preset with a new revision (MSG_PRESET_EDIT_SYNC). This model keeps a
// desired copy the encoder and touch edits change immediately, sends the first
// field that differs from the confirmed Preset when the link is idle, and
// coalesces rapid edits so only the final value of a field is sent. Structural
// edits (add or remove a ref) are sent only when nothing else is outstanding.
// UI-task owned; no LVGL, no link access, so it is host-testable.
#include "spi_protocol/protocol.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace wavex_ui {

class PresetEditModel {
   public:
    using Sync = WaveX::Protocol::PresetEditSyncMessage;
    using Op = WaveX::Protocol::PresetEditOpMessage;

    // Fields 0..7 belong to one ref row, 8..11 to the Preset.
    enum Field : uint8_t {
        KeyLo,
        KeyHi,
        VelLo,
        VelHi,
        Volume,
        Pan,
        Coarse,
        Fine,
        Master,
        Transpose,
        Send,
        Type,
        kFields
    };
    static constexpr uint8_t kRefFields = Master;
    static constexpr uint8_t kRows = WaveX::kMaxPresetRefs;

    void Reset(uint8_t slot) {
        *this = PresetEditModel{};
        slot_ = slot;
    }
    uint8_t Slot() const { return slot_; }

    // --- Link ----------------------------------------------------------------
    void Expect(uint32_t id) { expected_ = id; }
    void SendFailed() {
        pending_ = 0;
        expected_ = 0;
        structural_ = false;
    }
    bool Pending() const { return pending_ != 0; }
    // An add, replace or remove of a ref is outstanding: the row set is changing.
    bool Restructuring() const { return structural_; }
    bool Valid() const { return valid_; }
    bool Present() const { return valid_ && state_.id != 0; }
    // Idle and holding nothing unsent: safe to read again, or to add/remove a ref.
    bool Ready() const { return Present() && !pending_ && !Differs(); }
    bool Editable() const { return Present(); }
    bool Dirty() const { return Present() && (pending_ || Differs()); }
    const Sync& State() const { return state_; }
    uint8_t Count() const { return desired_.count; }
    // The error of the last edit the Daisy refused; cleared by the next edit.
    uint8_t Error() const { return error_; }
    void ClearError() { error_ = 0; }

    bool Get(uint32_t id, Op& out) {
        if (pending_)
            return false;
        out = Op{};
        out.request_id = id;
        out.op = WaveX::Protocol::PRESET_EDIT_GET;
        out.slot = slot_;
        expected_ = id;
        return true;
    }

    // The reply to the newest request. A reply that does not answer it is ignored.
    bool Accept(const Sync& s) {
        if (!expected_ || s.request_id != expected_ || s.slot != slot_)
            return false;
        const bool completed = pending_ && s.request_id == pending_;
        const bool was_structural = completed && structural_;
        if (completed)
            structural_ = false;
        const bool replaced = valid_ && state_.id && s.id && s.revision != state_.revision;
        const bool vanished = valid_ && state_.id && !s.id;
        state_ = s;
        valid_ = true;
        expected_ = 0;
        if (completed) {
            pending_ = 0;
            if (s.error)
                error_ = s.error;
        }
        const bool refused = completed && s.error != 0;
        if (refused || vanished || was_structural || (replaced && !completed) || !editing_) {
            // Nothing local survives a refusal or a Preset changed under us.
            Load();
        } else if (!Differs()) {
            editing_ = false;
        }
        return true;
    }

    // --- Edits ---------------------------------------------------------------
    // Current value of a field in display units (see Range). A row past the
    // Preset's last ref reads as 0.
    int Value(uint8_t row, uint8_t field) const {
        if (field >= Master)
            return GlobalValue(field);
        if (row >= desired_.count)
            return 0;
        const auto& r = desired_.refs[row];
        switch (field) {
            case KeyLo:
                return r.key_lo;
            case KeyHi:
                return r.key_hi;
            case VelLo:
                return r.vel_lo;
            case VelHi:
                return r.vel_hi;
            case Volume:
                return Percent(r.volume);
            case Pan:
                return Percent(r.pan);
            case Coarse:
                return r.coarse_tune;
            default:
                return r.fine_tune;
        }
    }
    static void Range(uint8_t field, int* lo, int* hi) {
        static constexpr int kRange[kFields][2] = {{0, 127},
                                                   {0, 127},
                                                   {1, 127},
                                                   {1, 127},
                                                   {0, 400},
                                                   {-100, 100},
                                                   {-WaveX::kMaxRefCoarse, WaveX::kMaxRefCoarse},
                                                   {-WaveX::kMaxRefFine, WaveX::kMaxRefFine},
                                                   {0, 400},
                                                   {-WaveX::kMaxRefCoarse, WaveX::kMaxRefCoarse},
                                                   {0, 100},
                                                   {0, 1}};
        const uint8_t f = std::min<uint8_t>(field, kFields - 1);
        *lo = kRange[f][0];
        *hi = kRange[f][1];
    }
    // Moves a field by `steps` (display units), clamped to its range and to its
    // partner (a range's low end never passes its high end). False when nothing
    // changed or the Preset is not editable now.
    bool Adjust(uint8_t row, uint8_t field, int steps) {
        if (!Present() || structural_ || field >= kFields)
            return false;
        if (field < Master && row >= desired_.count)
            return false;
        return Set(row, field, Value(row, field) + steps);
    }
    bool Set(uint8_t row, uint8_t field, int value) {
        if (!Present() || structural_ || field >= kFields ||
            (field < Master && row >= desired_.count))
            return false;
        int lo, hi;
        Range(field, &lo, &hi);
        if (field < Master) {
            const auto& r = desired_.refs[row];
            if (field == KeyLo)
                hi = r.key_hi;
            else if (field == KeyHi)
                lo = r.key_lo;
            else if (field == VelLo)
                hi = r.vel_hi;
            else if (field == VelHi)
                lo = r.vel_lo;
        }
        value = std::clamp(value, lo, hi);
        if (value == Value(row, field))
            return false;
        auto& r = desired_.refs[std::min<uint8_t>(row, WaveX::kMaxPresetRefs - 1)];
        switch (field) {
            case KeyLo:
                r.key_lo = static_cast<uint8_t>(value);
                break;
            case KeyHi:
                r.key_hi = static_cast<uint8_t>(value);
                break;
            case VelLo:
                r.vel_lo = static_cast<uint8_t>(value);
                break;
            case VelHi:
                r.vel_hi = static_cast<uint8_t>(value);
                break;
            case Volume:
                r.volume = static_cast<float>(value) / 100.0f;
                break;
            case Pan:
                r.pan = static_cast<float>(value) / 100.0f;
                break;
            case Coarse:
                r.coarse_tune = static_cast<int8_t>(value);
                break;
            case Fine:
                r.fine_tune = static_cast<int8_t>(value);
                break;
            case Master:
                desired_.master_volume = static_cast<float>(value) / 100.0f;
                break;
            case Transpose:
                desired_.transpose = static_cast<int8_t>(value);
                break;
            case Send:
                desired_.effect_send = static_cast<float>(value) / 100.0f;
                break;
            default:
                desired_.type = value ? WaveX::PresetType::Drum : WaveX::PresetType::Melodic;
                break;
        }
        editing_ = true;
        error_ = 0;
        return true;
    }

    // The next request that brings the Daisy's Preset to the desired one: the
    // first ref row, then the globals, then the type that differs. False while a
    // request is outstanding or nothing differs.
    bool Next(uint32_t id, Op& out) {
        if (pending_ || !Present() || !Differs())
            return false;
        using namespace WaveX::Protocol;
        out = Op{};
        out.request_id = id;
        out.id = state_.id;
        out.revision = state_.revision;
        out.slot = slot_;
        for (uint8_t i = 0; i < desired_.count && i < state_.count; ++i)
            if (RefDiffers(i)) {
                out.op = PRESET_EDIT_SET_REF;
                out.index = i;
                out.ref = ToWire(desired_.refs[i]);
                return Sent(id);
            }
        if (GlobalsDiffer()) {
            out.op = PRESET_EDIT_SET_GLOBALS;
            out.master_volume = desired_.master_volume;
            out.effect_send = desired_.effect_send;
            out.transpose = desired_.transpose;
            return Sent(id);
        }
        out.op = PRESET_EDIT_SET_TYPE;
        out.type =
            desired_.type == WaveX::PresetType::Drum ? PRESET_TYPE_DRUM : PRESET_TYPE_MELODIC;
        return Sent(id);
    }

    // Appends a ref over the Voice in Pool slot `voice` (full range, unity).
    bool AddRef(uint32_t id, uint8_t voice, Op& out) {
        using namespace WaveX::Protocol;
        if (!Ready() || state_.count >= WaveX::kMaxPresetRefs)
            return false;
        WaveX::VoiceRef ref;
        ref.voice = voice;
        out = Op{};
        out.request_id = id;
        out.op = PRESET_EDIT_SET_REF;
        out.id = state_.id;
        out.revision = state_.revision;
        out.slot = slot_;
        out.index = state_.count;
        out.ref = ToWire(ref);
        error_ = 0;
        structural_ = true;
        return Sent(id);
    }
    // Points row `row` at another Voice, keeping its ranges, gain and tune.
    bool ReplaceVoice(uint32_t id, uint8_t row, uint8_t voice, Op& out) {
        using namespace WaveX::Protocol;
        if (!Ready() || row >= state_.count)
            return false;
        auto ref = FromWire(state_.refs[row]);
        ref.voice = voice;
        out = Op{};
        out.request_id = id;
        out.op = PRESET_EDIT_SET_REF;
        out.id = state_.id;
        out.revision = state_.revision;
        out.slot = slot_;
        out.index = row;
        out.ref = ToWire(ref);
        error_ = 0;
        structural_ = true;
        return Sent(id);
    }
    bool RemoveRef(uint32_t id, uint8_t row, Op& out) {
        using namespace WaveX::Protocol;
        if (!Ready() || row >= state_.count)
            return false;
        out = Op{};
        out.request_id = id;
        out.op = PRESET_EDIT_REMOVE_REF;
        out.id = state_.id;
        out.revision = state_.revision;
        out.slot = slot_;
        out.index = row;
        error_ = 0;
        structural_ = true;
        return Sent(id);
    }

    const WaveX::VoiceRef& Ref(uint8_t row) const {
        return desired_.refs[std::min<uint8_t>(row, WaveX::kMaxPresetRefs - 1)];
    }
    const char* Name() const { return state_.name; }

   private:
    static int Percent(float v) { return static_cast<int>(std::lround(v * 100.0f)); }
    int GlobalValue(uint8_t field) const {
        switch (field) {
            case Master:
                return Percent(desired_.master_volume);
            case Transpose:
                return desired_.transpose;
            case Send:
                return Percent(desired_.effect_send);
            default:
                return desired_.type == WaveX::PresetType::Drum ? 1 : 0;
        }
    }
    bool Sent(uint32_t id) {
        pending_ = expected_ = id;
        return true;
    }
    void Load() {
        desired_ = WaveX::Preset{};
        desired_.count = std::min(state_.count, WaveX::kMaxPresetRefs);
        desired_.type = state_.type == WaveX::Protocol::PRESET_TYPE_DRUM
                            ? WaveX::PresetType::Drum
                            : WaveX::PresetType::Melodic;
        desired_.master_volume = state_.master_volume;
        desired_.transpose = state_.transpose;
        desired_.effect_send = state_.effect_send;
        for (uint8_t i = 0; i < desired_.count; ++i)
            desired_.refs[i] = WaveX::Protocol::FromWire(state_.refs[i]);
        editing_ = false;
    }
    bool RefDiffers(uint8_t i) const {
        const auto w = WaveX::Protocol::ToWire(desired_.refs[i]);
        return std::memcmp(&w, &state_.refs[i], sizeof(w)) != 0;
    }
    bool GlobalsDiffer() const {
        return desired_.master_volume != state_.master_volume ||
               desired_.transpose != state_.transpose || desired_.effect_send != state_.effect_send;
    }
    bool TypeDiffers() const {
        return (desired_.type == WaveX::PresetType::Drum) !=
               (state_.type == WaveX::Protocol::PRESET_TYPE_DRUM);
    }
    // Local edits the Daisy has not confirmed yet.
    bool Differs() const {
        if (!Present() || !editing_)
            return false;
        for (uint8_t i = 0; i < desired_.count && i < state_.count; ++i)
            if (RefDiffers(i))
                return true;
        return GlobalsDiffer() || TypeDiffers();
    }

    Sync state_{};
    WaveX::Preset desired_{};
    uint32_t expected_ = 0, pending_ = 0;
    uint8_t slot_ = 0, error_ = 0;
    bool valid_ = false, editing_ = false, structural_ = false;
};

}  // namespace wavex_ui
