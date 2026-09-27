#pragma once
#include <array>
#include <cstdint>
#include <limits>
namespace WaveX::Storage {
// Immutable after preparation. CPU-only; no FAT traversal during transfer.
class FileSectorMap {
   public:
    static constexpr unsigned kMaxExtents = 256;
    void Clear() { count_ = sectors_ = 0; }
    bool Append(uint32_t sector, uint32_t count) {
        if (!count || sector > UINT32_MAX - count || sectors_ > UINT32_MAX - count)
            return false;
        if (count_ && extents_[count_ - 1].sector + extents_[count_ - 1].count == sector)
            extents_[count_ - 1].count += count;
        else {
            if (count_ == kMaxExtents)
                return false;
            extents_[count_++] = {sector, count};
        }
        sectors_ += count;
        return true;
    }
    bool Locate(uint32_t offset, uint32_t& sector) const {
        for (unsigned i = 0; i < count_; ++i) {
            if (offset < extents_[i].count) {
                sector = extents_[i].sector + offset;
                return true;
            }
            offset -= extents_[i].count;
        }
        return false;
    }
    uint32_t Sectors() const { return sectors_; }

   private:
    struct Extent {
        uint32_t sector, count;
    };
    std::array<Extent, kMaxExtents> extents_{};
    uint32_t count_ = 0, sectors_ = 0;
};
}  // namespace WaveX::Storage
