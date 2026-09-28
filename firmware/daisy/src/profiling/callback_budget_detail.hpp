#pragma once

#if WAVEX_PROFILING_ENABLED
#include "audio/snapshot_mailbox.hpp"
#include "profiling/callback_budget.hpp"

namespace WaveX::Profiling {
inline CallbackBudgetWindow callback_budget_window;
inline AudioEngine::SnapshotMailbox<CallbackBudgetReport> callback_budget_mailbox;
}  // namespace WaveX::Profiling
#endif
