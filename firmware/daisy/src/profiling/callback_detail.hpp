#pragma once

#ifndef WAVEX_PROFILE_CALLBACK_DETAIL
#define WAVEX_PROFILE_CALLBACK_DETAIL 0
#endif

#if WAVEX_PROFILE_CALLBACK_DETAIL
#if !WAVEX_PROFILING_ENABLED
#error "Callback detail requires WAVEX_PROFILING_ENABLED"
#endif
#include "profiling/profiler.h"

#include "audio/snapshot_mailbox.hpp"
#include "profiling/callback_peak.hpp"

namespace WaveX::Profiling {
inline CallbackPeakWindow callback_detail_window;
inline AudioEngine::SnapshotMailbox<CallbackPeak> callback_detail_mailbox;

void InitCallbackIrqs();
void BeginCallbackIrqs();
const CallbackIrqs& EndCallbackIrqs();

class CallbackDetailScope {
   public:
    explicit CallbackDetailScope(CallbackStage stage) {
        callback_detail_window.Enter(scope_, stage, GetCycles());
    }
    ~CallbackDetailScope() { callback_detail_window.Leave(scope_, GetCycles()); }
    CallbackDetailScope(const CallbackDetailScope&) = delete;
    CallbackDetailScope& operator=(const CallbackDetailScope&) = delete;

   private:
    CallbackPeakWindow::Scope scope_;
};
}  // namespace WaveX::Profiling

#define CALLBACK_DETAIL_SCOPE(stage)                               \
    WaveX::Profiling::CallbackDetailScope callback_detail_##stage( \
        WaveX::Profiling::CallbackStage::stage)
#else
#define CALLBACK_DETAIL_SCOPE(stage)
#endif
