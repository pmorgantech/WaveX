// WaveX Scenes as Mixer snapshots (Voice/Preset roadmap decision 20)
#pragma once

#include "inter_mcu.h"
#include "spi_protocol/protocol.h"

#include "wxcf/pattern_file.hpp"
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace wavex_ui {

/**
 * @brief Store and recall Mixer snapshots: the Scene wire protocol, without a page of its own.
 *
 * A Scene is a snapshot of every Track's level, pan and mute. The Scene page is gone; Play ->
 * Mixer owns this: a slot chooser, Store, Recall and Clear, working over the same
 * MSG_SCENE_OP / MSG_SCENE_STATUS exchange and the same Project persistence as before.
 *
 * Rules carried over from the page: a mutation is sent once and never replayed; its outcome
 * is the status that names its request id; an unconfirmed outcome is read back, not retried;
 * Store over an occupied slot and Clear ask for a second press. UI task only.
 */
class SceneSnapshots {
   public:
    static constexpr uint8_t kSlots = WaveX::Protocol::SCENE_CAPACITY;

    /// Forget everything cached and read the status afresh (page entry, link change).
    void reset(bool alive, uint32_t now) {
        alive_ = alive;
        valid_ = false;
        pending_ = 0;
        armed_ = WaveX::Protocol::SCENE_GET;
        message_ = "";
        if (alive_)
            read(now);
    }

    /// One pass of the page's timer.
    void service(bool alive, uint32_t now) {
        using namespace WaveX::Protocol;
        if (!confirmed(now))
            armed_ = SCENE_GET;
        if (alive != alive_) {
            alive_ = alive;
            valid_ = false;
            pending_ = 0;
            armed_ = SCENE_GET;
            message_ =
                "Connection changed. Inspect the Scene before retrying; nothing was "
                "replayed.";
            if (alive_)
                read(now);
        }
        SceneStatusMessage received;
        if (alive_ && inter_mcu_get_scene_status(&received) && IsValidSceneStatus(received) &&
            received.request_id == read_id_ && received.request_id != seen_) {
            seen_ = received.request_id;
            if (received.used_mask != status_.used_mask ||
                std::memcmp(received.names[slot_], status_.names[slot_], SCENE_NAME_BYTES))
                armed_ = SCENE_GET;
            status_ = received;
            valid_ = true;
            received_at_ = now;
            if (pending_ && status_.completed_request_id == pending_ &&
                status_.completed_op == pending_op_) {
                pending_ = 0;
                message_ = outcome(status_.error, status_.completed_op);
            }
        }
        if (pending_ && now - pending_at_ >= 10000 &&
            !(confirmed(now) && status_.busy && status_.active_request_id == pending_)) {
            pending_ = 0;
            valid_ = false;
            message_ = "Scene outcome unconfirmed. Refreshing; inspect it before retrying.";
            read(now);
        }
        if (alive_ && now - sent_at_ >= 500)
            read(now);
    }

    bool confirmed(uint32_t now) const { return alive_ && valid_ && now - received_at_ < 1500; }
    bool ready(uint32_t now) const { return confirmed(now) && !status_.busy && !pending_; }
    bool pending() const { return pending_ != 0; }
    uint8_t slot() const { return slot_; }
    bool used() const { return status_.used_mask & (1u << slot_); }
    uint8_t armed() const { return armed_; }
    const char* message() const { return message_; }
    const WaveX::Protocol::SceneStatusMessage& status() const { return status_; }

    /// The slot chooser. Refused while an operation is in flight.
    void select(int slot) {
        if (pending_)
            return;
        const int clamped = slot < 0 ? 0 : (slot >= kSlots ? kSlots - 1 : slot);
        slot_ = static_cast<uint8_t>(clamped);
        armed_ = WaveX::Protocol::SCENE_GET;
        message_ = "";
    }
    void step(int delta) { select(static_cast<int>(slot_) + delta); }

    /// "Scene 3 Verse" / "Scene 3 (empty)" / "Scene 3 ..." while the status is not fresh.
    void describe(char* out, size_t cap, uint32_t now) const {
        using namespace WaveX::Protocol;
        const char* tag = !confirmed(now)                 ? "..."
                          : status_.queued_scene == slot_ ? "queued"
                          : status_.active_scene == slot_ ? "recalled"
                          : used()                        ? status_.names[slot_]
                                                          : "(empty)";
        std::snprintf(out, cap, "Scene %u %.23s", slot_ + 1u, tag);
    }

    bool store(uint32_t now) { return send(WaveX::Protocol::SCENE_STORE, now); }
    bool recall(uint32_t now) { return send(WaveX::Protocol::SCENE_RECALL, now); }
    bool clear(uint32_t now) { return send(WaveX::Protocol::SCENE_CLEAR, now); }

   private:
    static const char* outcome(uint8_t error, uint8_t op) {
        using namespace WaveX::Protocol;
        switch (error) {
            case SCENE_OK:
                return op == SCENE_RECALL
                           ? "Scene recalled. Live edits leave the stored snapshot unchanged."
                           : "Done. Save the Project to keep these Scenes.";
            case SCENE_CANCELLED:
                return "Recall cancelled by Stop or a transport position change.";
            case SCENE_BUSY:
                return "Project operation or Song playback active. Stop and try again.";
            case SCENE_EMPTY:
                return "This Scene is empty. Store a mix first.";
            case SCENE_BAD_NAME:
                return "Invalid Scene name.";
            case SCENE_NO_MEMORY:
                return "Not enough sample memory for a Project document.";
            default:
                return "This Scene operation is not available yet.";
        }
    }
    static uint32_t nextId() {
        static uint32_t id = 0x5C3E0000u;
        if (!++id)
            ++id;
        return id;
    }
    void read(uint32_t now) {
        if (!alive_)
            return;
        WaveX::Protocol::SceneOpMessage request;
        request.request_id = read_id_ = nextId();
        sent_at_ = now;
        if (inter_mcu_send_scene_op(request) != ESP_OK)
            valid_ = false;
    }
    bool send(uint8_t op, uint32_t now) {
        using namespace WaveX::Protocol;
        if (!ready(now) || ((op == SCENE_CLEAR || op == SCENE_RECALL) && !used())) {
            if (confirmed(now) && !used() && op == SCENE_RECALL)
                message_ = "This Scene is empty. Store a mix first.";
            return false;
        }
        if (op != SCENE_RECALL && used() && armed_ != op) {
            // Replacing or removing a stored Scene asks for a second press.
            armed_ = op;
            message_ = op == SCENE_STORE ? "Press Store again to replace this Scene with the "
                                           "current mix."
                                         : "Press Clear again to remove this Scene.";
            return false;
        }
        SceneOpMessage request;
        request.request_id = nextId();
        request.slot = slot_;
        request.op = op;
        if (op == SCENE_STORE) {
            std::snprintf(
                request.name, sizeof(request.name), "%s", used() ? status_.names[slot_] : "");
            if (!request.name[0])
                std::snprintf(request.name, sizeof(request.name), "Scene %u", slot_ + 1u);
            if (!WaveX::PatternFile::ValidName(request.name)) {
                message_ = "Scene name is not valid; Clear it and Store again.";
                return false;
            }
        }
        armed_ = SCENE_GET;
        if (inter_mcu_send_scene_op(request) != ESP_OK) {
            message_ = "Link busy. Try again.";
            return false;
        }
        pending_ = read_id_ = request.request_id;
        pending_op_ = op;
        pending_at_ = sent_at_ = now;
        message_ = "Applying Scene operation...";
        return true;
    }

    WaveX::Protocol::SceneStatusMessage status_{};
    uint32_t read_id_ = 0, seen_ = 0, pending_ = 0, sent_at_ = 0, received_at_ = 0, pending_at_ = 0;
    uint8_t slot_ = 0, armed_ = WaveX::Protocol::SCENE_GET,
            pending_op_ = WaveX::Protocol::SCENE_GET;
    bool alive_ = false, valid_ = false;
    const char* message_ = "";
};

}  // namespace wavex_ui
