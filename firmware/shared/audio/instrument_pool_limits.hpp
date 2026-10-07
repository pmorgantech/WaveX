#pragma once
#include "config/hardware_config.h"

#include <cstdint>
namespace WaveX {
constexpr uint8_t kInstrumentPoolCapacity = WAVEX_INSTRUMENT_POOL_CAPACITY;
constexpr uint8_t kNoInstrument = 0xff;
static_assert(WAVEX_INSTRUMENT_POOL_CAPACITY > 0 && WAVEX_INSTRUMENT_POOL_CAPACITY % 32 == 0 &&
                  WAVEX_INSTRUMENT_POOL_CAPACITY <= 224,
              "Instrument Pool capacity must be a multiple of 32 below the uint8_t sentinels");

// One bit per Instrument Pool storage slot. Fixed size; no allocation.
class InstrumentSlotMask {
   public:
    static constexpr uint8_t kWords = kInstrumentPoolCapacity / 32;
    constexpr bool Test(uint8_t slot) const {
        return slot < kInstrumentPoolCapacity && (words_[slot / 32] >> (slot % 32)) & 1u;
    }
    constexpr void Set(uint8_t slot, bool on = true) {
        if (slot >= kInstrumentPoolCapacity)
            return;
        const uint32_t bit = uint32_t{1} << (slot % 32);
        words_[slot / 32] = on ? words_[slot / 32] | bit : words_[slot / 32] & ~bit;
    }
    constexpr bool Any() const {
        for (const auto word: words_)
            if (word)
                return true;
        return false;
    }
    constexpr void Clear() {
        for (auto& word: words_)
            word = 0;
    }
    constexpr uint32_t Word(uint8_t i) const { return i < kWords ? words_[i] : 0; }
    constexpr void SetWord(uint8_t i, uint32_t value) {
        if (i < kWords)
            words_[i] = value;
    }
    constexpr bool operator==(const InstrumentSlotMask& other) const {
        for (uint8_t i = 0; i < kWords; ++i)
            if (words_[i] != other.words_[i])
                return false;
        return true;
    }
    constexpr bool operator!=(const InstrumentSlotMask& other) const { return !(*this == other); }

   private:
    uint32_t words_[kWords]{};
};
}  // namespace WaveX
