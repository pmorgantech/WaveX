#pragma once

#include "profiling/callback_irqs.hpp"
#include <array>
#include <cstddef>
#include <cstdint>

namespace WaveX::Profiling {

// Scopes can nest dynamically (batch triggering is shared by live notes and
// the sequencer). Inclusive time overlaps; exclusive time subtracts children.
enum class CallbackStage : size_t {
    Queue,
    Controls,
    SeqCommands,
    SeqTick,
    SeqResolve,
    SeqLocks,
    BatchTrigger,
    Modulation,
    Render,
    VoiceStart,
    SourceInit,
    FilterInit,
    EnvelopeInit,
    LfoInit,
    Sequencer,
    ModMatrix,
    RenderSamples,
    Count
};
inline constexpr size_t kCallbackStages = static_cast<size_t>(CallbackStage::Count);
inline constexpr const char* kCallbackStageNames[kCallbackStages] = {"queue",
                                                                     "controls",
                                                                     "seq_commands",
                                                                     "seq_tick",
                                                                     "seq_resolve",
                                                                     "seq_locks",
                                                                     "batch_trigger",
                                                                     "modulation",
                                                                     "render",
                                                                     "voice_start",
                                                                     "source_init",
                                                                     "filter_init",
                                                                     "envelope_init",
                                                                     "lfo_init",
                                                                     "sequencer",
                                                                     "mod_matrix",
                                                                     "render_samples"};

struct CallbackPeak {
    uint32_t window = 0;
    uint32_t block = 0;
    uint32_t total = 0;
    std::array<uint32_t, kCallbackStages> cycles{};
    std::array<uint32_t, kCallbackStages> exclusive{};
    std::array<uint32_t, kCallbackStages> calls{};
    CallbackIrqs irqs{};
};

// Callback-owned state. A finished fixed-size window is copied into the
// existing ISR-to-main-loop mailbox; readers never touch this mutable state.
class CallbackPeakWindow {
   public:
    static constexpr uint32_t kWindowBlocks = 5000;

    struct Scope {
        Scope* parent = nullptr;
        CallbackStage stage{};
        uint32_t start = 0;
        uint32_t children = 0;
    };

    void Enter(Scope& scope, CallbackStage stage, uint32_t start) {
        scope = {active_, stage, start, 0};
        active_ = &scope;
    }

    void Leave(Scope& scope, uint32_t end) {
        const uint32_t elapsed = end - scope.start;
        Add(scope.stage, scope.start, end, scope.children);
        active_ = scope.parent;
        if (active_)
            active_->children += elapsed;
    }

    void Begin() {
        if (in_window_ == 0)
            peak_ = {};
        current_ = {};
        current_.window = window_;
        current_.block = ++blocks_;
    }

    void Add(CallbackStage stage, uint32_t start, uint32_t end, uint32_t children = 0) {
        const auto i = static_cast<size_t>(stage);
        current_.cycles[i] += end - start;  // DWT wrap is intentional.
        current_.exclusive[i] += end - start - children;
        ++current_.calls[i];
    }

    void SetIrqs(const CallbackIrqs& irqs) { current_.irqs = irqs; }

    bool End(uint32_t start, uint32_t end) {
        current_.total = end - start;
        if (current_.total >= peak_.total)
            peak_ = current_;
        if (++in_window_ < kWindowBlocks)
            return false;
        in_window_ = 0;
        ++window_;
        return true;
    }

    const CallbackPeak& Peak() const { return peak_; }

   private:
    CallbackPeak current_{};
    CallbackPeak peak_{};
    uint32_t blocks_ = 0;
    uint32_t window_ = 1;
    uint32_t in_window_ = 0;
    Scope* active_ = nullptr;
};

}  // namespace WaveX::Profiling
