#pragma once

#include "comm/task_mutex.h"

#include <cstdint>
#include <type_traits>

namespace wavex_ui {
// One UI-owned request, one RX-written snapshot. Progress is replaceable;
// its first terminal result is sticky, even after consumption. Expect(0)
// cancels admission. Never hold this lock across UI or transport calls.
template <typename T>
class BrowserReplyMailbox {
    static_assert(std::is_trivially_copyable<T>::value, "Replies own no pointers");

   public:
    void Expect(uint32_t request) {
        WaveX::Comm::TaskLock lock(mutex_);
        if (!lock)
            return;
        request_ = request;
        pending_ = terminal_ = false;
    }
    bool Publish(uint32_t request, const T& value, bool terminal) {
        WaveX::Comm::TaskLock lock(mutex_);
        if (!lock || !request || request != request_ || terminal_)
            return false;
        value_ = value;
        pending_ = true;
        terminal_ = terminal;
        return true;
    }
    bool Take(T& value) {
        WaveX::Comm::TaskLock lock(mutex_);
        if (!lock || !pending_)
            return false;
        value = value_;
        pending_ = false;
        return true;
    }

   private:
    WaveX::Comm::TaskMutex mutex_;
    T value_{};
    uint32_t request_ = 0;
    bool pending_ = false, terminal_ = false;
};
}  // namespace wavex_ui
