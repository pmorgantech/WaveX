#pragma once
// Names of the Voices in the Voice Pool, for pages that show a Preset's refs
// (Voice/Preset roadmap Stage 6b). The Daisy owns the Pool; the Presets page
// and the Preset editor only need a slot's name, so this reads the Pool's
// 16-slot pages on demand, one request at a time, and keeps the names. The
// whole-pool generation tells it when to drop what it holds (a rename, remove
// or move elsewhere). UI task only.
#include "inter_mcu.h"
#include "spi_protocol/protocol.h"

#include <cstdio>
#include <cstring>

namespace wavex_ui {

class VoiceNameCache {
   public:
    static constexpr uint8_t kSlots = 128;
    static constexpr uint8_t kPageSlots = WaveX::Protocol::POOL_PAGE_SLOTS;
    static constexpr uint8_t kPages = WaveX::Protocol::POOL_PAGES;

    void Reset() { *this = VoiceNameCache{}; }

    // The Voice name in `slot`: empty string for an empty slot, nullptr until
    // its page has been read. Asking for a slot queues its page.
    const char* Name(uint8_t slot) {
        if (slot >= kSlots)
            return nullptr;
        const uint8_t page = slot / kPageSlots;
        wanted_ |= static_cast<uint8_t>(1u << page);
        return known_ & (1u << page) ? names_[slot] : nullptr;
    }
    bool Occupied(uint8_t slot) const { return slot < kSlots && names_[slot][0]; }
    // The boot-scoped id of the Voice in `slot`: zero for an empty slot or until
    // its page has been read. Does not queue a read; call Name() for that.
    uint32_t Id(uint8_t slot) const {
        return slot < kSlots && (known_ & (1u << (slot / kPageSlots))) ? ids_[slot] : 0;
    }

    // Call from the page's tick. Absorbs the reply to the outstanding read,
    // then sends the next wanted (or stale) page.
    void Service(bool alive, uint32_t now) {
        if (!alive) {
            known_ = 0;
            request_id_ = 0;
            return;
        }
        WaveX::Protocol::PoolPageMessage page;
        if (request_id_ && inter_mcu_get_pool_page(&page) && page.request_id == request_id_ &&
            page.page == requested_page_) {
            request_id_ = 0;
            if (page.generation != generation_) {
                generation_ = page.generation;
                known_ = 0;  // every other cached page is now stale
            }
            for (uint8_t i = 0; i < kPageSlots; ++i) {
                const uint8_t slot = static_cast<uint8_t>(page.page * kPageSlots + i);
                ids_[slot] = page.entries[i].id;
                std::snprintf(names_[slot],
                              sizeof(names_[slot]),
                              "%s",
                              page.entries[i].id ? page.entries[i].name : "");
            }
            known_ |= static_cast<uint8_t>(1u << page.page);
            read_at_ = now;
        }
        if (request_id_ && now - sent_at_ < kTimeoutMs)
            return;
        if (now - sent_at_ < kPollMs && sent_at_)
            return;
        // Unknown wanted pages first; otherwise one wanted page again so a
        // generation change is noticed.
        const uint8_t missing = static_cast<uint8_t>(wanted_ & ~known_);
        uint8_t next = kPages;
        for (uint8_t p = 0; p < kPages && next == kPages; ++p)
            if (missing & (1u << p))
                next = p;
        if (next == kPages && wanted_ && now - read_at_ >= kRefreshMs)
            for (uint8_t p = 0; p < kPages && next == kPages; ++p)
                if (wanted_ & (1u << p))
                    next = p;
        if (next == kPages)
            return;
        WaveX::Protocol::PoolPageReqMessage request;
        request.request_id = request_id_ = ++counter_ ? counter_ : ++counter_;
        request.page = requested_page_ = next;
        if (inter_mcu_request_pool_page(request) != ESP_OK) {
            request_id_ = 0;
            return;
        }
        sent_at_ = now;
    }

   private:
    static constexpr uint32_t kPollMs = 60;
    static constexpr uint32_t kTimeoutMs = 500;
    static constexpr uint32_t kRefreshMs = 1500;
    char names_[kSlots][WaveX::Protocol::VOICE_NAME_BYTES]{};
    uint32_t ids_[kSlots]{};
    uint8_t known_ = 0, wanted_ = 0, requested_page_ = 0;
    uint32_t request_id_ = 0, generation_ = 0;
    uint32_t sent_at_ = 0, read_at_ = 0;
    uint32_t counter_ = 0x50000000u;  // apart from the Pool page's own ids
};

}  // namespace wavex_ui
