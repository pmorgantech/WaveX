#pragma once

#include <algorithm>
#include <cstdint>

namespace wavex_ui {
// Inclusive bounds in the complete landscape image. Empty means no change.
struct ScanoutRect {
    int32_t x1 = 0, y1 = 0, x2 = -1, y2 = -1;
    bool empty() const { return x2 < x1 || y2 < y1; }
    uint32_t pixels() const {
        return empty() ? 0 : static_cast<uint32_t>((x2 - x1 + 1) * (y2 - y1 + 1));
    }
    bool contains(const ScanoutRect& other) const {
        return other.empty() ||
               (!empty() && x1 <= other.x1 && y1 <= other.y1 && x2 >= other.x2 && y2 >= other.y2);
    }
    void include(const ScanoutRect& other) {
        if (other.empty())
            return;
        if (empty()) {
            *this = other;
            return;
        }
        x1 = std::min(x1, other.x1);
        y1 = std::min(y1, other.y1);
        x2 = std::max(x2, other.x2);
        y2 = std::max(y2, other.y2);
    }
    ScanoutRect rotate90(int32_t landscape_width) const {
        return empty() ? ScanoutRect{}
                       : ScanoutRect{y1, landscape_width - 1 - x2, y2, landscape_width - 1 - x1};
    }
};

// Used only under the LVGL lock. Native buffers differ only in previous_dirty
// after a flip. Repair that area unless the current update replaces it all.
struct ScanoutPlan {
    ScanoutRect dirty{}, previous_dirty{};
    unsigned front = 0;
    unsigned back() const { return front ^ 1U; }
    ScanoutRect rotationArea() const {
        auto combined = dirty;
        combined.include(previous_dirty);
        return combined.pixels() <= dirty.pixels() + previous_dirty.pixels() ? combined : dirty;
    }
    bool needsRepair() const { return !rotationArea().contains(previous_dirty); }
    void presented() {
        front = back();
        previous_dirty = dirty;
        dirty = {};
    }
    // IDF samples the requested framebuffer before its completion callback.
    // One callback can race submission; two *subsequent* callbacks cannot.
    static bool retired(uint32_t submitted, uint32_t completed) {
        return static_cast<uint32_t>(completed - submitted) >= 2;
    }
};
}  // namespace wavex_ui
