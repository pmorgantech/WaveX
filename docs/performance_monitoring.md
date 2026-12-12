# Performance Monitoring

Two unrelated measurement problems live here, because `docs/roadmap.md` cites
this file for both.

- **[Part 1 - Daisy audio callback](#part-1---daisy-audio-callback)**: DWT cycle
  counting for per-block DSP cost. This is what the roadmap's DWT items mean.
- **[Part 2 - ESP32 UI rendering](#part-2---esp32-ui-rendering)**: LVGL FPS and
  render cost. This is what the roadmap's "FPS + UI-task CPU" items mean, and
  it was missing until 2026-08-30 - the roadmap had been pointing at a document
  that only covered the Daisy.

---

## Part 1 - Daisy audio callback

Two facilities consume the existing DWT counter: callback CPU telemetry and
optional profiling. Profiling includes per-section timing and threshold counts
from the existing callback interval. Reuse these facilities rather than adding
another hardware timer or an unconsumed instrumentation scaffold.

### Overall callback CPU load: existing DWT duration

`CpuLoadStats` (`firmware/daisy/src/audio/cpu_load_stats.hpp`) owns statistics,
not a timer. The callback records its existing unsigned DWT duration once, using
`SystemCoreClock` and the configured sample rate/block size to express load as a
fraction of the block budget. Values above 1 indicate overload; they are not
clamped. Init explicitly establishes this callback-owned DTCM state before audio.

The smoothing cutoff is **1 Hz**, preserving the previous libDaisy meter's
one-pole response. It is a frequency, not a block count. The first observed block
initializes average/min/max; reset leaves them NaN until that first observation.
Minimum and maximum retain the extrema since initialization/reset.

The existing callback telemetry snapshot carries these values to the main loop.
Use `AudioEngine::GetAvgCpuLoad()`, `GetMinCpuLoad()` and `GetMaxCpuLoad()` there;
do not directly read the callback-owned accumulator. Heartbeat and diagnostic
messages continue to use these APIs.

The inner DWT interval begins near callback entry and ends before the statistics
update. It excludes pre-callback dispatch, statistics update and telemetry
publication. Optional outer `audio_callback` profiling includes the latter two
and its epilogue; use that outer zone for before/after cost comparisons. The
[CPU-meter experiment](callback-performance-log.md#2026-09-28--cpu-telemetry-from-the-existing-dwt-interval)
records the changed inner boundary and the matched outer-zone measurements.

### Callback overruns versus stream starvation

At 48 kHz with 48-frame blocks, each block lasts **1 ms**. The vendored
libDaisy `AudioHandle::Impl::Start` gives SAI two stereo DMA halves; its receive
half/full interrupts refill the corresponding transmit half. While one half
plays, the other has one block period to become ready. This is not a deeper
queue of already-rendered blocks that can absorb arbitrary occasional overruns.

DMA continues transmitting when software is late. It can consume old contents
from a half that the CPU has not finished replacing, so the symptom may be a
short repeated/stale fragment or click rather than a silent gap. The affected
samples depend on RX/TX alignment, peripheral buffering and write timing; DWT
callback duration alone does not determine their exact count. Sparse events,
the signal itself and playback conditions can make artifacts hard to hear.
A quick following callback does not repair samples already sent to the codec.
A maximum and an average do not establish overrun frequency; preserve counts
or event-level timing if attributing how often the deadline is crossed.

The reported `underruns` count belongs to the **SD stream ring**. A nonempty
ring and zero stream underruns do not prove that output DMA deadlines were met;
resident voices can miss an output deadline without starving that ring. Both
inner and outer WaveX callback timers exclude libDaisy's final float-to-SAI
conversion/copy after the callback returns, as well as event-to-entry delay.
Those costs also consume the available output time.

Internal-mix recording observes generated samples before that final DMA handoff.
It can verify DSP/capture behavior but cannot prove what the codec actually
transmitted during an overrun. Use independent codec-output capture or SAI
capture plus a known deterministic signal for output continuity, with timing
records from the same image/workload. The open procedure is tracked in
[HV-019](hardware-validation.md#hv-019--note-group-allocation-policy).
No reported click or zero stream underruns is not a deadline or soak pass.

### Independent output probe

`WAVEX_PROFILE_OUTPUT_PROBE=ON` is a diagnostic build option. It requires
profiling and replaces the left output with a fixed-seed 32-bit test sequence
held for four frames per symbol, at a maximum amplitude of 0.05. The complete
DSP workload still runs, and the right output remains the musical mix. Probe
state belongs to the callback and is initialized before audio starts. The
probe enters the same libDaisy conversion, SAI DMA, codec and physical cable
path as normal output. Its work is included in callback timing.

Probe images print `output_probe:` identification and are rejected by the
capacity-report parser. They cannot establish normal-image performance or
sound quality. The probe replaces the final left mix after internal recording
and meters; it checks the downstream output handoff, not correctness of the
rendered mix. Restore the normal image after capture.

Build in the devcontainer, using a separate directory:

```bash
make -C firmware/daisy BUILD_DIR=build-output-probe \
  CMAKE_EXTRA_ARGS="-DWAVEX_PROFILING_ENABLED=ON -DWAVEX_PROFILE_OUTPUT_PROBE=ON" \
  bin -j$(nproc)
```

For the connected SSL 2+ Mk II, `scripts/capture_ssl_output.py` runs the host's
`arecord` against its ALSA hardware device at 48 kHz/PCM32. It retains physical
inputs 1–2 and discards USB loopback channels 3–4; no software remix/resampling
is requested. The [SSL guide](https://support.solidstatelogic.com/hc/en-gb/articles/20859917333789-SSL-2-MKII-User-Guide)
describes the physical inputs and separate loopback facility. Confirm cabling,
check levels first, and preserve WAV, JSON and stderr together. A capture error,
wrong frame count or clipping invalidates a continuity inference.

```bash
python3 scripts/capture_ssl_output.py logs/output-probe.wav --seconds 90
```

Run the analyzer in a host Python environment with NumPy and SciPy, isolated
from firmware dependencies. `--reference-seconds` must cover the device's entire
uptime through the end of capture because the probe begins at audio startup.
Choose the captured physical input receiving the Daisy left output:

```bash
python3 scripts/check_output_continuity.py logs/output-probe.wav \
  --reference-seconds 600 --channel 1 --output logs/output-probe-analysis.json
```

The analyzer identifies the sequence by normalized correlation, fits clock drift
from long windows and checks short windows for unexpected phase/correlation
changes. It excludes at least 100 ms at each capture edge and reports the exact start/end
exclusions, including any residual frames from the analysis hop.
Its controls inject repeated, deleted and silent 48-frame blocks while separately
checking a continuous signal with drift, filtering, gain/polarity changes and
noise. The default correlation threshold is 0.82, selected after the first
physical trial found that 0.70 missed partial-block corruption. Validate that
threshold against each capture chain; it is not a universal noise bound. One
synthetic eight-frame stale-prefix control still evades detection, so a clean
report cannot exclude all smaller glitches. The report preserves the worst
window location for inspection. Establish a low-load physical baseline before interpreting a stress
capture. Preserve suspect intervals for follow-up; analog captures do not give
bit-exact DAC samples, and a negative short test is limited by the validated
sensitivity, channel, workload and duration. The analyzer does not attribute
a flagged event to DMA versus the codec, cable or capture chain. Validate the
physical baseline and injected controls before narrowing a cause. Full HV-019
acceptance remains open.

### Callback frequency and consecutive overruns

Profiling images publish `callback_budget:` records for complete **5,000-call**
windows of the existing inner DWT interval. `ge70`, `ge80` and `ge90` are
cumulative counts at or above those budget percentages; `over` counts strictly
above 100%. `longest` is the longest over-budget run ending in that window,
including any consecutive prefix from the previous window. Equality with the
budget ends an over-budget run. `budget` comes from the actual core clock,
block size and sample rate; `inner=1` identifies the measurement boundary.

The callback owns the accumulator and publishes a completed value through the
existing snapshot mailbox. The foreground formats it. Window IDs expose skipped
publications when the foreground falls behind; sum only observed windows and
report gaps rather than estimating the missing counts. Counter windows are
callback-counted, while outer profiler windows are foreground-timed; neither is
automatically aligned to the start of a benchmark. Preserve this distinction
when comparing captures near workload transitions.

The foreground drains completed inner-budget and detail mailboxes on each main
loop pass, independently of the five-second outer report timer. Polling both
only at that timer could lose a report when the two schedules drifted apart.
Window IDs still expose genuine skipped publications or dropped log records;
do not infer missing counts even with the independent drain.

Use the host parser for a short diagnostic capture:

```bash
python3 scripts/callback_performance.py logs/example.log \
  --scenario "resident combined load" --voices 8 --features-remaining yes \
  --summary-only
```

This prints observed counts, gaps and the outer mean/maximum without evaluating
or recording the capacity gate. Older images report counts as unavailable.
The regular gate still uses the outer callback maximum and minimum duration.
`--summary-only` cannot be combined with `--record`.

These counts exclude the aggregation itself, telemetry, dispatch and libDaisy's
final output conversion. The outer profiler includes the new aggregation cost;
compare its cost before/after changing instrumentation, and keep the same
instrumentation in both optimization images. Counts are not a hardware DMA
miss detector or an output-continuity result. They compile out of normal images.
Use repeated or interleaved matched trials to investigate tails: a single worse
maximum in two short screens does not establish a systematic tail regression.

### Per-section cycle cost: `WaveX::Profiling::Profiler`

A separate, zone-based cycle counter (`firmware/daisy/src/profiling/profiler.h`/`.cpp`),
gated by `WAVEX_PROFILING_ENABLED` (compiles to nothing when off, so it costs
nothing in a release image). This is what to reach for when you need to know
*which section* of the callback is expensive, not just the total.

```cpp
// At file scope, once per zone:
PROFILE_DEFINE_ZONE(my_section);

// Once at init:
PROFILE_REGISTER_ZONE(my_section);

// Around the code to measure - either form:
PROFILE_SCOPE(my_section);                 // RAII, ends at scope exit
// ...or...
PROFILE_BEGIN(my_section);
/* ... */
PROFILE_END(my_section);
```

Real zones already registered in `audio_engine.cpp`: `audio_callback`,
`voice_events`, `voice_modulation`, `voice_render`,
`wav_pump_io`, `format_conversion`, `ring_buffer_push`, `prebuffer_audio`,
`sd_refill`, and the sequencer stages `seq_drain`, `seq_commands`,
`seq_tick`, `seq_arp`, `seq_gates`, `seq_admit` and `live_observe` (roadmap
2.S S1; nesting in the
[callback log](callback-performance-log.md#sequencer-context-baseline-2s-s1--2026-12-11)) —
grep `PROFILE_SCOPE`/`PROFILE_REGISTER_ZONE` there for live examples.

Call `Profiler::TakeWindow()` once from foreground before printing. It returns
an immutable `ProfileWindow` (`zones`, `count`, `sequence`), valid until the
next call. The inactive bank is cleared with IRQs enabled; only the constant
size bank/sequence handoff masks interrupts. No counter copying, clearing or
formatting runs in that mask. Interrupts record into the new bank throughout
printing; a peak arriving after a zone is printed is retained for the next
window. The 64-bit totals cannot tear while being read.

Register zones before audio starts. Each zone has one writer context: the
callback owns `audio_callback`/`voice_*`; the foreground owns the I/O/conversion
zones. A scope belongs to the window active when it ends, including one that
crosses the boundary. Do not share one zone between foreground and interrupts.
`ProfileZone` provides raw counters, `GetAvgCycles()` and converted time helpers.

Each report includes `window_seq` and `trace_dropped`. The capture parser accepts
legacy files for diagnostic summaries, labels their continuity unknown and
requires consecutive coherent outer windows for new gate results. Missing
inner windows also block gate recording. A capture beginning or ending between
reports covers only its observed complete windows. The separate inner budget
mailbox retains its existing callback-counted boundaries.

`WAVEX_PROFILING_ITM_ENABLED` is off by default. When explicitly compiled in,
trace publication tests the enabled/ready bits once under a short IRQ mask,
writes one word if ready, or increments that zone's drop count. It never waits
for a debugger or FIFO space. Keep ITM off for ordinary capacity comparisons;
its optional masking and MMIO costs are additional instrumentation.

For peak attribution, also enable `WAVEX_PROFILE_CALLBACK_DETAIL=ON` in a
separate profiling build directory. This adds bounded stage timing through the
existing DWT reader. Every 5,000 callbacks, the callback publishes one immutable
record containing the winning block number, total cycles and that **same
block's** stage cycles/call counts. The foreground prints `callback_peak:` and
`peak_stage:` lines, keyed by window ID. Windows are callback-counted and do not
align exactly with the foreground's normal five-second zone reports; skipped
window IDs indicate that the consumer missed a completed window.

Each stage prints inclusive `cycles`, `calls` and `exclusive` cycles after
subtracting timed child scopes. `batch_trigger` covers admission and voice-start
scopes shared by live notes and sequencing; its call count combines admission
attempts and materialized slots, not musical events. `voice_start` and its
source/filter/envelope/LFO stages nest within it. Only exclusive stage costs
may be summed. Total minus that sum contains unmarked work and instrumentation.
Older `seq_trigger` reports did not provide exclusive time and overlapped the
live-note queue; do not treat those stages as disjoint.

`note_admit` nests inside `batch_trigger` and measures the bounded planner plus
slot retirement/assignment, one call per attempted note. `materialize` measures
the surviving layer's prepared-record copy and source pairing in both live and
sequencer paths; it nests inside `seq_resolve` for sequencer notes. `map_refresh`
covers arp synchronization and the Mono-mask scan (two calls on an acquired-map
refresh). `live_apply` counts only acquired Track snapshots actually applied to
voices, beneath `controls`; an idle mailbox scan has no `live_apply` call. These
scopes compile out with detail OFF. Zero handoff calls in the winning callback
do not imply there were no handoffs elsewhere in that window.

`seq_schedule` isolates `SequencerScheduler::Process` inside the transport tick;
`seq_exchange` isolates the Pattern-exchange service; `seq_publish` counts only
actual playhead construction/publication. All three nest inside `seq_tick`.
`seq_commit` times the actual pending-Pattern commit, including publication and
rescheduling, inside transport Tick when it occurs there. Forced commits from
commands nest under their caller instead. The remaining `seq_tick` exclusive
time includes transport bookkeeping and boundary cleanup.
Arp generation and combined-event sorting remain outside `seq_tick`, under
the parent sequencer scope. These scopes compile out with detail OFF.

The `sequencer` parent surrounds command handling, transport/arp scheduling,
admission and chronological rendering. Its exclusive time identifies work
between those child scopes. `render_samples` measures each active voice's
complete sample loop (source reads, filter, envelope, mix and cursor advance);
`render` exclusive time is the remaining slice setup/teardown. `mod_matrix`
nests inside `modulation`, leaving envelope/LFO/source preparation in the
parent's exclusive time. Scope calls count render voices/slices or matrix
evaluations, not musical events. These nested elapsed times still include IRQ
overlap; they cannot separate memory stalls from instruction cost.

`mod_exp` nests inside `mod_matrix` only when a voice-owned exponent key changes;
it includes the cache update and exact-zero shortcut, so its call count is not
necessarily the number of library exponential calls. `seq_mirror` measures a
requested edit-row synchronization, including already-current rows. `song_exit`
measures the scheduling freeze and prepared-buffer adoption scopes only when a
Song is active. These may occur in different callbacks if preparation is late;
the foreground Pattern copy is outside the callback scope. Historical copy-based
images measured their Pattern copy and scheduler handoff here. Like the other
detail stages, these describe the selected peak block of each window, not every
edit or exit in the run, and are not per-exit averages. They compile out with detail
OFF. Use `scripts/bench_stereo_channels.py --song-exit-seconds 15` for repeated
loaded Song exits, separately from its Pattern-launch workload.

The detail image also copies the STM32H750 vector table into a 1,024-byte aligned
AXI RAM table before audio starts. A bounded wrapper forwards SysTick and every
nonzero external IRQ vector to its original handler; reset, faults and NMI are
unchanged. The table is cache-cleaned before the CMSIS VTOR switch. No vector or
priority changes occur in normal/detail-OFF images. See the upstream
[CMSIS vector-remap example](https://arm-software.github.io/CMSIS_5/latest/Core/html/using_VTOR_pg.html).

For the same winning block, `peak_dispatch` prints its audio exception number,
IRQ-wrapper-entry-to-callback `cycles`, and IRQ record overflow counts/cycles.
`peak_irq` prints up to eight distinct overlapping exceptions, IRQn, entry count
and exclusive cycles. External IRQn is IPSR exception number minus 16; SysTick
is exception 15 / IRQn -1. Match other numbers to the device header. Nested
handlers are counted once; additional distinct IRQs accumulate in the overflow
fields. Short PRIMASK guards serialize the shared tracker on this single core.
Completed snapshots use the existing callback-to-foreground mailbox; no ISR
logs, allocations or I/O are added.

Stage times still include interrupt overlap: **do not add IRQ cycles to stage
or total cycles**. Handler timing includes some tracing overhead and excludes
part of exception entry/exit and wrapper prologue/epilogue. The capture starts
near callback entry and ends before peak selection/publication and the outer
profiler epilogue. It does not separate cache misses from bus stalls or DSP work.
The wrapper and larger snapshots perturb timing and layout: use detail OFF for
capacity acceptance and matched images for performance comparisons.

Dispatch timing is not hardware-event-to-IRQ entry latency. That still requires
an independent audio-event timestamp or external trace. Neither a callback
clock nor the IRQ wrapper observes time spent pending/masked before IRQ entry.
Read live NVIC priorities after peripheral initialization/recovery before naming
an interrupt suspect. The [2026-09-27 priority experiment](callback-performance-log.md#2026-09-27--combined-load-deadline-breach-and-peak-attribution)
illustrates why elapsed-stage cost alone must not be labeled interrupt time.

These diagnostic scopes perturb timing and are compiled out by default.
`callback_performance.py` rejects detailed captures for the acceptance gate;
repeat that gate with detail **OFF**. Independent zone maxima alone cannot
identify which stages coincided in the worst callback.

`WaveX::Profiling::GetCycles()` / `CyclesToMicroseconds()` are the raw
DWT-cycle-counter primitives underneath both facilities, if you need a
one-off timestamp rather than either wrapper.

### Placement-controlled preparation experiments

When two builds change unrelated code/table/sample addresses, a timing change
cannot be attributed to removed arithmetic alone. For a narrow diagnostic,
link both equivalent paths into one image and choose them with a foreground
initialized scalar. Produce the second image by changing only that scalar's
load-image bytes; verify the ELF symbol, section VMA/LMA, original value, image
length and exact byte difference. Preserve both hashes and the patch script.
The [prepared-envelope experiment](callback-performance-log.md#2026-09-28--handoff-focused-capture-and-controlled-prepared-dsp-trial)
uses this method. Keep the selector experimental, never a product setting.

Both variants must have the same records, storage placement and instrumentation.
They therefore measure the selected operation **within the experimental
layout**; they do not measure the cost of introducing that layout into production.
After a promising result, remove diagnostic branching and compare the final
implementation against current production separately. Record added memory,
callback ownership and borrowed-view lifetime. Interleave/repeat detail-OFF
controls and balance freshly booted versus unrebooted repeats; use detailed
scopes only for attribution and retain all acceptance
gates, including independent output continuity.

### Callback headroom gate

This is a recurring hardware gate, not a Phase 5 cleanup exercise. Run it:

- once now to establish a baseline, at every roadmap phase gate, and at least
  every four weeks while callback-resident audio work is active;
- after a change to the callback, voice renderer, control tick, DSP topology,
  polyphony, block size, clock, compiler optimization, or hot-state memory
  placement; and
- before choosing or purchasing a replacement backend MCU.

The gate uses the **maximum raw DWT cycle count for the whole callback**.
Smoothed average load is useful supporting telemetry, but it cannot pass this
gate: one slow block can glitch even when the average looks comfortable.

**From roadmap stage 2.S S2 onward:** profiling images print a
`seq_context:` line after each `callback_budget:` line, with that window's
[sequencer context](features/sequencer-context.md#8-measurement) counters
(maxima restart every window). `callback_performance.py` then takes the
decision band from the worse of the callback maximum and the **maximum
callback + sequencer context cycles in one period**, and prints both. Any late
or skipped prepared block, or any feedback-queue overflow, blocks the gate
whatever the band. Captures without `seq_context:` lines keep the
whole-callback measure. The period figure pairs the callback's inner DWT
interval (it excludes the profiler epilogue) with the context's cycles net of
callback preemption; SAI2 and other interrupts above priority 7 that land
inside a context run are not excluded.

At the current target of 480 MHz, 48 kHz, and 48-sample blocks, the callback
deadline is 480,000 cycles. The decision bands are:

These are conservative project policy, not Cortex-M7 hardware limits or a
discontinuity at 70%. A higher acceptance threshold needs an explicit budget
decision backed by transition/burst tests, interrupt-entry latency and soak
evidence. Report weighted average load alongside the peak, but do not infer
deadline safety from that average. At this block size, 70%, 80% and 90% leave
300, 200 and 100 microseconds respectively. Entry delay before the callback's
profiling scope is not included in its DWT elapsed time.

| Worst callback | Current cycle boundary | Decision |
|---|---:|---|
| `< 60%` | `< 288,000` | **COMFORTABLE** — stay on the STM32H750. |
| `60%` to `< 70%` | `288,000` to `< 336,000` | **STAY** — enough measured margin; watch the trend. |
| `70%` to `< 80%` | `336,000` to `< 384,000` | **REVIEW** — the phase/release gate is blocked; attribute zones, reduce scope or optimize, then re-measure. |
| `>= 80%`, callback features remain | `>= 384,000` | **UPGRADE** — activate the backend chip-upgrade path in `rt1170-migration.md`; do not keep shopping by specification or adding callback load to the H750. |
| `>= 80%`, callback feature list complete | `>= 384,000` | **HOLD** — no release or new callback scope until load is reduced or the remaining margin is explicitly accepted. A chip migration is not automatic when the required feature set is already complete. |

The boundary is always recomputed from
`core_hz * block_size / sample_rate`; the numeric values above document the
current target rather than hard-coding the evaluator to it.

#### Measurement and report procedure

1. Build a dedicated **persistent QSPI `-O2`** image with profiling enabled.
   The profiling implementation is pinned to `-O2` so compiler-level trials
   keep their timing instrumentation comparable.
   Before interpreting a micro-optimization, audit the actual compiler flags
   and transitive ELF placement, repeat the unchanged baseline to characterize
   variance, and keep the profiler implementation fixed. A smaller peak alone
   is not a real gain when it is within baseline noise.
   Do not use the `-O0` SRAM debug image for a capacity decision:

   ```sh
   make -C firmware/daisy BUILD_DIR=build-profile \
     CMAKE_EXTRA_ARGS="-DWAVEX_PROFILING_ENABLED=ON -DWAVEX_BUILD_DEBUG=ON"
   make -C firmware/daisy BUILD_DIR=build-profile \
     CMAKE_EXTRA_ARGS="-DWAVEX_PROFILING_ENABLED=ON -DWAVEX_BUILD_DEBUG=ON" flash-auto
   ```

2. Start a fresh serial capture (`make logs-start`) **per scenario**, then
   exercise that worst-case scenario for at least ten minutes on target
   hardware. Use `WAVEX_NUM_VOICE_INSTANCES` simultaneously sounding voice instances and enable
   the most expensive intended oscillator/filter/drive/modulation combination.
   Run alternatives such as both filter topologies separately, and combine
   streaming, sequencing, parameter locks, mixer work, and control-rate
   modulation where the product can combine them. A convenient idle patch is
   not a gate workload. The capture has no per-window scenario tag, so a file
   holding two scenarios yields two rows that each describe both; the helper
   refuses a capture that spans a second serial session or boot.
3. The firmware states what it was measured under: every profiling dump
   starts with a `profile_config:` line carrying the core clock, sample rate,
   block size, storage layout and hot-path `-O` level, and the helper takes
   the budget and the **Image** column from it - refusing a capture without
   the line, from an SRAM image, or whose configuration changes mid-file.
   Voice count, feature flags and workload are not in the capture and are
   asserted on the command line. Stream underruns are counted from the
   firmware's underrun reports; zero is required but does not override a
   yellow or red cycle result.
4. Record every scenario. The checkpoint takes the worst decision across its
   rows:

   ```sh
   make perf-record LOG=logs/daisy.log \
     SCENARIO="8 voices; 24 dB SVF; drive; sequencer + stream" \
     VOICES=8 FEATURES_REMAINING=yes \
     NOTE="Phase 2 monthly checkpoint"
   ```

   `scripts/callback_performance.py` aggregates the five-second profiler
   windows, computes utilization from `DWT->CYCCNT`, appends the result to
   [`callback-performance-log.md`](callback-performance-log.md), and returns
   non-zero for `REVIEW`, `HOLD`, or `UPGRADE`. A non-green row remains useful
   evidence and is appended before the command fails.

Reports are committed with the code or roadmap checkpoint they evaluate. A
dirty-tree result is marked with `+` and is diagnostic only; repeat it on the
exact clean commit before using it for a phase, release, or chip decision.

---

### Isolated raw DSP benchmark

`WAVEX_RAW_DSP_BENCH=ON` selects a separate Daisy entry point and source list
for the Phase 2 capacity investigation. It runs the production resident sample
reader, VoiceManager, envelopes, LFOs, matrix, digital filters, stereo summing,
master gain and libDaisy SAI1 DMA output. UART RX/TX, inter-MCU parsers/queues,
sequencer, SD, Pool, recording, CV transactions, USB logging and telemetry are
absent. The link check rejects accidental inclusion of those control/storage
paths. Seed clock/codec/SDRAM setup and its system timebase remain.

The eight held notes are C2, E2, G2, C3, E3, G3, C4 and E4. Startup admits
each once; there is no subsequent allocation or stealing. A bench-only second
resident source feeds the same voice filter/amp, so this is eight voices and
sixteen independent source cursors, not sixteen filter/envelope chains. Both
sources use the existing band-limited ROM saw/square samples copied to SDRAM.
This exercises the production **single-cycle sampler**, not the deferred
wavetable scanning engine. Normal Voice data/files/wire messages still contain
one oscillator.

| Case | Voices | Oscillators per voice | Modulation | Filter |
|---|---:|---:|---|---|
| A | 8 | 1 saw | off, unity amp sustain | bypass |
| B | 8 | saw + square | off, unity amp sustain | bypass |
| C | 8 | saw + square | 3 envelopes, 2 LFOs, 5 routes | bypass |
| D | 8 | saw + square | same routes | production 24 dB, drive 0.25, resonance 0.35 |
| E | 8 | saw + square | faster LFOs, deeper pitch/cutoff movement | production 24 dB, drive 0.8, resonance 0.95 |

Routes are velocity → gain, LFO1 → pitch, LFO2 and ENV2 → cutoff, and ENV3 →
oscillator pitch. The production sampler has no modulation-index destination.
All three envelopes re-enter attack on the first control boundary at or after
each 250 ms interval without releasing gates or changing note identity. At
750 Hz the intervals alternate 188/187 ticks, preserving four retriggers per
second rather than slowing the envelopes. E's cutoff range remains below Nyquist so a filter
bypass cannot conceal its cost. Choose `SVF` or `LADDER`; both use their normal
nonlinear processing. Neither current production topology uses oversampling;
the retired Huovilainen implementations are not substituted.

Build **inside the devcontainer**, using a new build directory for every flag
combination (the wrapper preserves existing CMake caches):

```bash
make -C firmware/daisy -j$(nproc) BUILD_DIR=build-raw-E \
  CMAKE_EXTRA_ARGS="-DWAVEX_RAW_DSP_BENCH=ON -DWAVEX_RAW_DSP_CASE=E" bin
```

Other options are `WAVEX_RAW_DSP_FILTER=SVF|LADDER`,
`WAVEX_RAW_DSP_BLOCK_SIZE=16|32|48|64`, `WAVEX_RAW_DSP_CONTROL_HZ=1000|750`,
`WAVEX_RAW_DSP_SECONDS=60` (1–86400), and `WAVEX_RAW_DSP_DETAIL=ON|OFF`.
Defaults are E/SVF/48/1000/60/OFF. The independent control divider uses exact
audio-frame intervals (48 or 64); callbacks can straddle control boundaries.
Report version 3 records the selected rate, actual control ticks and envelope
retriggers. QSPI
layout is required; SRAM debug timing is deliberately refused. Debug type
information is retained in the ELF without changing the production `-O2`.

For a separate downstream continuity check, `WAVEX_RAW_DSP_OUTPUT_PROBE=ON`
reuses the [independent output probe](#independent-output-probe). It renders the
complete fixture, then replaces only the left output with the fixed sequence;
the right output remains musical. Probe work is included in callback timing,
and the SWD report identifies `output_probe=1`. Use the existing capture/analyzer
and its positive controls. This variant cannot establish normal-image timing
or sound quality, and the analyzer's documented short-prefix blind spot remains.
The option defaults OFF and does not enable normal profiling/logging.

`WAVEX_RAW_DSP_ADDBACK` is a bit mask, default `0` (strict raw isolation).
Add-back builds require one control tick per callback: **48 frames / 1,000 Hz**
or **64 frames / 750 Hz**. Keep the block size, modulation cadence, DSP fixture,
compiler options and capture boundary fixed within each component comparison.
Use 120-second screens first,
removing each component before enabling the next. Only proceed to cumulative
masks when the independent rows show no obvious cause. Necessary dependencies
are explicit:

| Mask | Active work |
|---:|---|
| 0 | Raw DSP baseline |
| 1 | Production SequencerTransport/Scheduler, 16 active rows at 180 BPM, swing and two retriggers; generated events counted/discarded before voice admission |
| 2 | Production 32-entry sequencer command queue and mixer mailbox: identical configuration published at the selected control rate, consumed in the callback; separate mixer preserves sounding state |
| 4 | Production UART RX DMA, pending buffers, scanner, CRC and sequence gate; bench dispatch counts/discards messages |
| 8 | UART TX queue/DMA only, 100 Hz heartbeat traffic; dependency baseline for telemetry |
| 12 | UART RX and TX together |
| 24 | TX plus stereo RMS/peak collection, CpuLoadStats and snapshot mailbox; 90 Hz meter and 10 Hz CPU heartbeat packets |
| 32 | Production SD mount/negotiation and disk_read/IDMA/cache path: read-only 4 KiB sequential transfers into dedicated aligned SDRAM, attempted every 2 ms |

Cumulative masks are `1`, `3`, `7`, `15`, `31`, `63`. The report includes a
separately frozen add-back snapshot, with scheduler events, queue activity,
UART receive/completion/errors and SD transfers/errors. DSP and enabled
background work continue after measurement freezes. Foreground contention can
reduce the observed control-publication rate; use the recorded command count,
not the requested cadence, when comparing combinations. The foreground publisher
retains fractional credit on its existing millisecond clock: 750 Hz uses
1/1/2-ms intervals and coalesces stalls to one publication. Synth modulation
remains audio-clocked at exact 64-frame intervals. Only SAI DMA handlers
contribute to the audio-service histogram: a UART DMA handler interrupted by
audio must not count that callback again.

These are component-attribution screens, not full application coverage. The
UART dispatcher intentionally cannot alter voices or launch jobs. The control
case covers sequencer configuration and mixer handoff, not every live-edit
handler. Telemetry reuses production math/state handoff and wire messages;
it does not instantiate the whole diagnostic service. The SD row isolates
storage/DMA contention without adding an audible stream: file decoding,
resampling, ring refill and audition mixing remain separate integrated checks.
Report received traffic volumes; an idle RX peripheral is not a traffic test.
The raw symbol-exclusion check remains strict for mask 0 and only permits the
selected subsystem families in add-back images. TX-only masks additionally
exclude the full RX/recovery pump: that pump can start receive DMA even when
startup never requested RX.

For a separate combined block/control-rate comparison, set mask `63`, block
size `64`, control rate `750`, duration `600`, detail OFF and output probe ON.
Repeat with `48`/`1000` for the same duration and external UART offered rate.
Compare average and maximum **budget percentages** as well as cycles: the
64-frame budget at 480 MHz is 640,000 cycles (1.333 ms), versus 480,000 cycles
(1 ms) at 48 frames. This changes both block size and control cadence, so it
cannot attribute an improvement to cache alignment alone. Both stereo float
buffer sizes occupy complete 32-byte cache lines. The benchmark does not link
the production recording path; its 48-frame buffers/guard still need separate
qualification before changing the normal application.

Flash through the existing [QSPI DFU procedure](flashing.md#daisy-seed-backend).
Keep a known-good normal binary for restoration. Once the raw image runs,
software USB DFU triggering is unavailable: use BOOT/RESET or the Daisy
bootloader's backup-SRAM request through SWD. Do not use the obsolete Makefile
`auto-flash` option-byte workflow. The raw build neither changes option bytes
nor replaces the internal-flash bootloader.

The connected ST-Link/V2 was reliable at `adapter speed 1000` (950 kHz
effective); the initial 4 MHz halt attempt timed out. With the application
running and backup SRAM initialized by the bootloader, the tested SWD recovery
command is:

```bash
openocd -f interface/stlink.cfg -f target/stm32h7x.cfg \
  -c 'adapter speed 1000; init; halt; mww 0x38800000 0xb0074efa; reset run; shutdown'
```

This writes the same backup-SRAM infinite-timeout request as libDaisy's
`System::ResetToBootloader(DAISY_INFINITE_TIMEOUT)`. Wait for the Daisy DFU
device before downloading the next image at `0x90040000`.

Counters freeze automatically after the configured number of **rendered audio
frames**, including cold callbacks; audio continues sounding indefinitely.
Leave the target running without debugger halts during capture. Wait the
capture duration plus a margin, start the [SWD server](flashing.md#debug-probe-workflows-swd-not-dfu),
then read the exact tested ELF:

```bash
gdb-multiarch -batch firmware/daisy/build-raw-E/wavex-daisy.elf \
  -ex 'target remote localhost:3333' -ex 'monitor halt' \
  -ex 'source scripts/raw_dsp_report.py' \
  -ex 'raw-dsp-report logs/raw-E.json' -ex 'detach'
```

The exporter refuses incomplete captures. If you attached too early, reset and
repeat; continuing after a debugger halt does not repair that measurement.
Archive the JSON, ELF, binary, build flags and physical-output capture together.
The report includes ELF/binary hashes, actual clock/rate/block budget, callback
counts, arithmetic average, P99 upper bound (512-cycle histogram resolution),
maximum, maximum CPU percentage and deadline overruns. Equality with the budget
is not counted as an overrun. The histogram's overflow bucket uses the observed
maximum as a conservative P99 bound. Counters and totals are 64 bit.

`callback` measures application DSP. `dma_service` wraps `HAL_DMA_IRQHandler`
through input conversion, DSP and final float-to-SAI conversion. Its output
conversion measurement includes the short driver return. Both exclude hardware
event-to-IRQ entry latency; `dma_service` also excludes the outer interrupt
prologue/epilogue and its own statistics update. `accounting_max` measures that
update; `service_with_accounting_max` includes it in the same invocation except
the final counter stores. These boundaries must accompany any timing claim.

Detail ON adds per-stage cycle reads for oscillators, modulation/envelopes,
filters (including tuning), mixing and output gain, with totals/maxima and the
stages of the exact peak DMA service. It has substantial per-sample overhead.
Run it separately to attribute work; use detail OFF for the primary comparison.
Stages exclude some control/loop/timer overhead and must not be forced to sum
to the total or treated as normal-image percentages.

**DMA underruns are reported as unavailable**, not zero. HAL DMA transfer
errors and SAI error callbacks are separate counters. Circular DMA can replay
stale samples without a hardware transfer error. Independent codec/SAI capture
and listening remain necessary; rendered-frame duration is not proof that
every physical output frame arrived on time. See [HV-051](hardware-validation.md#hv-051--isolated-raw-dsp-and-subsystem-add-back)
for the A–E procedure and gated subsystem add-back sequence. A short isolated
pass does not close HV-019 or the full production capacity/soak gate.

## Part 2 - ESP32 UI rendering

For touch-to-confirmed-refresh timestamps, submitted pixel counts and the
repeatable sequencer benchmark, see [UI latency notes](ui-latency-notes.md).
These distinguish time spent waiting for release/readback from drawing cost.

### What is instrumented

`CONFIG_LV_USE_SYSMON=y` with `CONFIG_LV_USE_PERF_MONITOR=y` and
`CONFIG_LV_USE_MEM_MONITOR=y` draw two small overlays that LVGL maintains
itself. **They are off in the tracked configuration** (since 2026-09-04; the
log-mode line was on every boot): enable them for a measurement build via
`idf.py menuconfig` -> Component config -> LVGL -> Others -> System monitor,
or uncomment the block in `firmware/esp32/sdkconfig.defaults` *and* mirror it
in `sdkconfig` (an existing `sdkconfig` wins over the defaults file), and turn
them off again before committing.

- **Top left - performance.** Frames per second and LVGL's CPU figure.
- **Top right - memory.** Used bytes and fragmentation of the LVGL pool
  (`CONFIG_LV_MEM_SIZE_KILOBYTES=128`). This one is not decoration: the drop
  shadow experiment (roadmap § 0.3 item 2) hung the UI purely by asking for a
  layer the pool could not satisfy, and that overlay is where such a thing
  becomes visible before it becomes a freeze.

They are aligned top-left and top-right specifically to stay clear of the
softkey bar along the bottom.

**Read the CPU number with care.** LVGL derives it from its own idle time, not
from the scheduler, so it describes how busy LVGL's refresh loop is, not core
load. It is a valid *relative* measure for A/B comparisons like the one below
and a poor absolute one. For true core load, use FreeRTOS run-time stats.

**This is not a shipping configuration.** The overlays draw on top of the
product UI. Turn both off before any build that is not a measurement build.

### Getting numbers instead of impressions

The on-screen overlay is fine for a glance and useless for a comparison — the
values move, and "it felt slower" is not a measurement. For anything you intend
to act on, use log mode:

```
CONFIG_LV_USE_LOG=y
CONFIG_LV_LOG_LEVEL_USER=y        # only the sysmon line; suppresses LVGL's own chatter
CONFIG_LV_LOG_PRINTF=y            # route to stdout, i.e. the console UART
CONFIG_LV_USE_PERF_MONITOR_LOG_MODE=y
```

LVGL then prints one line roughly every 300 ms and hides the perf overlay
(`lv_sysmon.c:125`), which also removes the overlay's own draw cost from what
you are measuring:

```
sysmon: 42 FPS (refr_cnt: 13 | redraw_cnt: 13), refr 21ms (render 18ms | flush 3ms), CPU 61%
```

**The `render` / `flush` split is the most useful thing here**, and the overlay
does not show it. `render` is LVGL drawing into the buffer — the part a draw
unit like the PPA can accelerate. `flush` is getting those pixels onto the
panel, which it cannot. A page dominated by `flush` will not be helped by any
amount of draw acceleration, and that single distinction decides whether a slow
page is worth optimising in LVGL at all.

Capture and summarise:

```
python3 scripts/serial_log.py --vid 303a --out logs/ppa-off.log
# ... drive the UI, one page at a time ...
python3 scripts/sysmon_stats.py logs/ppa-off.log logs/ppa-on.log
```

`sysmon_stats.py` prints mean, median, p95, min and max per field, and for two
captures a median-to-median delta plus each run's interquartile range. Use the
IQR: **if the two runs' middle-50% ranges overlap, a moving median is not yet
evidence.** It drops the first few samples by default (`--warmup`), because a
freshly opened page redraws everything once and those samples describe the
transition rather than the steady state.

Capture one page per file. FPS is not comparable across pages, so a single log
covering three screens averages away the thing you wanted to see.

### A/B procedure: is `CONFIG_LV_USE_PPA` actually faster?

Repeat this comparison when the drawing model changes. The PPA draw unit accelerates unrounded,
fully-opaque rectangle fills, but it also replaces LVGL's global
cache-invalidation callback (previously a free no-op) with a whole-buffer
`esp_cache_msync` called twice per draw task - so it can plausibly lose. The
only way to know is to measure both ways.

1. Build and flash with `CONFIG_LV_USE_PPA=y` (candidate; the normal image uses software drawing).
2. Open a page and let the FPS reading settle. Use the same page, the same
   content and the same interaction each time - FPS is meaningless across
   different pages. Good choices: the diagnostics tab (many cards, live
   updating) and a page the panel visibly struggles with.
3. Record FPS and the CPU figure.
4. Flip **only** `CONFIG_LV_USE_PPA` to `n` in `sdkconfig`. Leave
   `CONFIG_LVGL_PORT_ENABLE_PPA` alone - it is a different PPA consumer, and
   changing both at once makes the result unattributable. Note that
   `CONFIG_LV_DRAW_BUF_ALIGN` must stay 128 while PPA is on and may go back to
   4 when it is off; changing it also changes allocation behaviour, so for a
   clean comparison leave it at 128 for both runs.
5. Rebuild, reflash, repeat step 2 on the same page.

A difference smaller than the run-to-run spread is not a difference. If PPA
comes out slower, the cache-invalidation callback is the first suspect, not the
PPA hardware - see roadmap § 0.3 item 1.

### Attributing a slow page

FPS tells you *that* a page is slow, not *why*. Two LVGL settings turn the
question into an answerable one, both off by default and both worth enabling
temporarily rather than shipping:

- `CONFIG_LV_USE_REFR_DEBUG=y` tints each redrawn area a random colour. If a
  page is slow because it redraws far more than it changed, this shows it
  immediately - large flashing regions on a page where only one label updated
  means the invalidation is too coarse, which is a layout problem, not a
  rendering one.
- `CONFIG_LV_USE_PROFILER` with `CONFIG_LV_USE_PROFILER_BUILTIN` gives
  per-draw-task timings, which is what distinguishes "one expensive widget"
  from "a thousand cheap ones".

Check `LV_USE_REFR_DEBUG` first. It is cheaper to interpret and, on this
codebase, coarse invalidation is the more likely cause: a full-width redraw
costs the same whether the PPA is helping or not.

### Voice-path attribution

Profiling builds split the callback into `voice_events` (queued live notes
and live controls), `seq_drain` (the sequencer, render slices included),
`voice_modulation` and `voice_render`.
These nested zone maxima need not occur in the same callback. The complete
`audio_callback` measurement remains the capacity gate. Selective ITCM
placement and the inlined source reader are measured in
[callback-performance-log.md](callback-performance-log.md); profiling-off
builds retain the placement without the extra zone counters.

### Repeated menu transition measurements

With a `WAVEX_UI_LATENCY_PROFILE_ENABLED=1` image and the serial logger running:

```bash
python3 scripts/bench_menu_render.py --image <flashed-bin> \
  --out logs/menu-repeat.json --cycles 10 --workload idle
```

Use `--touch-tabs` to dispatch tab changes through synthetic touch. This tests
LVGL input dispatch, not physical touch latency. Prepare audio workloads
separately and describe them with `--workload`; that flag does not start audio.
The benchmark does not change setting values. Each phase records `RENDER`,
its serial log and `UI_ENTRY` records. `RENDER` adds flush count, free internal
and PSRAM bytes, largest free PSRAM block and UI-task stack high-water bytes.
`UI_ENTRY` times `onEnter` construction before logging and records the executing
task and its stack margin; a tab host includes its child's duration, so do not
sum nested entries. These measurements exclude subsequent layout/render/scanout.
`RENDER` also reports `transitions`, `transition_us` and `transition_peak_us`: navigation/tab activation before teardown through the first pixel-submitting refresh completion. Nested tab entry stays in the outer navigation sample. This includes page construction, layout, scheduling, drawing and (with frame handoff enabled) conservative native-buffer retirement. It excludes physical input acquisition and queueing before navigation begins.

`scan_frames`, `rotate_us`, `repair_us`, `present_us`, `rotated_pixels` and `repaired_pixels` separate the scanout work; these are cumulative across the measurement window, including small live-meter frames. `present_us` is the two-callback safe-reuse wait, not an optical latency measurement.

Use `--verify-scanout` to compare every pixel of the actual native front buffer against the rotated landscape image after each phase (outside its timing window). It requires the new handoff path. Profiling-only `SCANOUT VERIFY` returns `mismatches=0` on agreement (`UINT32_MAX` means unavailable); `SCANOUT TILES 1..64` permits same-image drawing-tile comparisons, with 16 the boot default. This is buffer-content evidence, not proof that the physical panel never tears.

Use per-transition peak refresh time when live meters add small frames to the
same window; report sample counts and spread. Neither metric is end-to-end
physical latency. Profiling is compiled out of the normal firmware.

See [menu measurements](ui-latency-notes.md#repeated-menu-comparison--2026-09-24)
for the buffer-size comparison, memory cost and remaining hardware gates.
