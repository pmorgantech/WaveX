# ESP32 UI responsiveness — 2026-09-13

This report records measured causes, fixes, hardware comparisons and remaining
limits for the Phase 2 ESP32 UI responsiveness work.

## Contents

- [Scope and outcome](#scope-and-outcome)
- [What caused the delay](#what-caused-the-delay)
- [Play and Instrument follow-up](#play-and-instrument-follow-up)
- [Matched hardware results](#matched-hardware-results)
- [Regression coverage and provenance](#regression-coverage-and-provenance)
- [Final hardware state](#final-hardware-state)
- [Related](#related)
- [Step Notes follow-up](#step-notes-follow-up--2026-09-20)
- [Recording and performance controls](#recording-and-performance-controls--2026-09-21)

## Scope and outcome

Baseline: `40721eea3e3a2d1861429a78f37ce80aefdf6a22`, the committed UART
investigation, fast-forwarded to local `develop` and pushed to `origin`.
UI work is on `fix/esp32-sequencer-latency`. This is Phase 2 UI work;
Daisy audio scheduling, wire formats, transport configuration and sequenced
note-length semantics are unchanged in that September 13 comparison. Gates
were subsequently implemented; see the September 20 Step Notes results below.

The sequencer comparison candidate (`responsive2`) reduced average playback
press-to-confirmed-refresh time from **561.30 ms to 43.68 ms** (92.2%).
All 100 measured edits were confirmed by backend readback. Daisy reported
zero audio underruns and zero debug-command drops throughout the captures.
This is a software-path measurement on the physical boards, not an optical
measurement of the display or a new whole-Phase-2 acceptance gate.

## What caused the delay

- Grid cells acted on `LV_EVENT_CLICKED`, after release. The repeatable
  synthetic tap holds for about 105 ms, so that entire hold delayed the edit.
- Every 40 ms, the page reapplied unchanged row-button styles. Softkey refresh
  also rewrote six keys and the header Shift chip/rule. LVGL invalidates local
  styles even when their value has not changed.
- A pending edit temporarily made all 16 cells in its row unready. Rendering
  blanked/disabled the row and restyled it again when readback arrived.
  Default button shadows and state transitions amplified the work.
- Every baseline confirmed refresh submitted **921,600 pixels**, a full
  screen. LVGL's finite invalidation buffer falls back to a full-screen area
  on overflow. The observed many-widget invalidations match that mechanism;
  the experiment directly measures flushed pixels, not an overflow counter.

The UI service cannot consume an already-arrived reply while LVGL holds its
shared lock doing that work. The old 227 ms send-to-accepted interval therefore
must not be interpreted as UART wire RTT. The separate
[UART measurements](uart-baud-notes.md) measured sub-millisecond mean control
acknowledgements for the same normal UART configuration.

## Changes

1. Cache row selection, softkey appearance and Shift appearance. Always replace
   softkey callbacks and metadata, even when their visible labels match.
2. Build grid buttons with explicit flat styling, before setting geometry;
   omit inherited shadows and transitions.
3. Retain the last confirmed row while its readback is pending. Its snapshot
   does not authorize new toggles: the existing `Ready()` check still requires
   a validated reply. Link/window/global invalidation discards the snapshot.
   Existing bounded value-drag previews keep their original semantics.
4. Act once on `LV_EVENT_PRESSED`; holding and release do not toggle again.
5. Consume page updates every 16 ms. Background row requests remain spaced
   80 ms apart, with the existing 600 ms timeout. No new busy loop, task,
   cross-task callback or lock-order change was introduced.

## Matched measurements

Same physical boards, unchanged Daisy image/session and normal UART setting.
The workload was the eight one-shot drum Tracks plus four chord-note Tracks
from `scripts/bench_drum_chords.py`: 120 BPM, 32 steps, no sample loops or SD
preview, up to eight simultaneous engine voices. See the UART notes for the
sample-region and fixed-tempo chord limitations.

Each image had identical profiling and LVGL log-only sysmon options. Each
phase captured 20 seconds without edits, then 50 toggles of Track 1 / Step 2.
The even toggle count restores that cell's starting value. Baseline figures
below use `baseline-pixels`, which includes the same pixel instrumentation
as the candidates. Percentiles use the nearest-rank method.

| Image / phase | Press → confirmed refresh mean | p95 | Maximum |
|---|---:|---:|---:|
| Baseline, idle | 559.31 ms | 561.66 ms | 561.77 ms |
| Baseline, playback | 561.30 ms | 567.67 ms | 568.14 ms |
| Rendering cleanup only, idle | 332.44 ms | 333.69 ms | 334.63 ms |
| Rendering cleanup only, playback | 359.33 ms | 466.73 ms | 469.90 ms |
| Final candidate, idle | 43.47 ms | 49.86 ms | 49.88 ms |
| Final candidate, playback | 43.68 ms | 53.10 ms | 56.02 ms |

The rendering-only candidate still acted on release, blanked pending rows
and used the old service period. Its final refresh still covered the full
screen, so it was not the final fix.

| Final candidate, mean component | Idle | Playback |
|---|---:|---:|
| Press → edit submitted | 0.96 ms | 1.06 ms |
| Edit submitted → validated UI readback | 12.91 ms | 13.27 ms |
| Validated readback → refresh complete | 29.60 ms | 29.35 ms |
| Submitted pixels in that refresh | 44,943 | 49,065 |
| Maximum submitted pixels | 66,537 | 73,006 |

The final playback average refresh covers 5.3% of a screen. Baseline
release-to-refresh averaged 453.85 ms idle. In the final candidate refresh
completed before synthetic release in all samples, as expected for touch-down
handling; negative release-to-refresh values are valid.

| Steady LVGL busy time | Baseline mean / peak | Final mean / peak |
|---|---:|---:|
| Idle | 25.6% / 28% | 0.0% / 0% |
| Playback | 32.0% / 41% | 4.5% / 12% |

These are 300 ms LVGL sysmon reports (67–68 samples per window), **not ESP32
core utilization**. Zero means rounded below the monitor's resolution.
Both images continued around 28 reported refresh opportunities per second;
FPS alone did not reveal the input stall. See
[performance monitoring](performance_monitoring.md#part-2---esp32-ui-rendering)
for sysmon interpretation.

## Measurement boundary and reproduction

The opt-in UI profiling switch lives in
[`hardware_config.h`](../firmware/shared/config/hardware_config.h). It is off
in normal builds. `PAGE LATENCY` reports the latest cell interaction only:

| Field | Meaning |
|---|---|
| `id`, `row`, `col` | Trace sequence and zero-based visible cell |
| `down`, `up` | LVGL press/release event timestamps |
| `sent` | Successful existing step-operation submission |
| `read` | Matching request ID, validated page and expected step state accepted |
| `frame` | First LVGL `REFR_READY` after that acceptance |
| `pixels` | Areas submitted through `FLUSH_START` in that refresh |

Times are microseconds on the ESP32 monotonic clock. No log output occurs
inside the measured event/render path. The script queries the trace afterward.
Display callbacks are removed before the page's widgets are destroyed.

Use a separate ESP build/config as described in
[flashing](flashing.md) and [performance monitoring](performance_monitoring.md).
Enable UI profiling and optional log-only sysmon for that measurement image;
keep memory/performance overlays off. Flash ESP only to keep the Daisy session
identical, then run from the devcontainer with the HIL Python environment:

```bash
python scripts/bench_ui_latency.py --out logs/ui-latency/trial.json
python scripts/sysmon_stats.py --no-pages logs/ui-latency/trial-playback-steady.log
```

The script requires both boards and active serial loggers, uses the current
pattern, toggles one step an even number of times and leaves playback running.
On a failed run inspect the partial record and pattern before continuing.
Load the musical arrangement with `scripts/bench_drum_chords.py` only when
replacing the current session pattern and Track bindings is intended.

Synthetic touch exercises LVGL input/events, the UI lock, UART/backend readback
and real rendering/flush submission. It excludes touch-controller sensing and physical
finger timing. `REFR_READY` is not a panel scanout/photodiode timestamp, nor an
audio onset measurement. Physical touch and visual confirmation remain the
user-facing follow-up; do not claim every UI page now has these latencies.

## Validation and artifacts

- All pre-commit checks passed, including both normal firmware builds and
  the shared, ESP32 and Daisy host suites.
- Eight grid-model tests, including retained-snapshot authority and invalidation.
- Two real-LVGL softkey tests: unchanged appearance causes no redraw while the
  current callback still replaces the old one; empty/disabled/recreated keys
  preserve correct interaction and restore their border.
- 20 selected two-board HIL tests passed on the profiling candidate: navigation,
  touch/panel softkeys, Shift, step editing/page boundaries, press/hold/release
  and page exit while held, parameter locks, named pattern recall, and page
  teardown during waveform traffic.

Local ignored artifacts are under `logs/ui-latency-20260913/`: each candidate's
image, SHA-256 record, source patch, raw board/sysmon logs and JSON traces;
`comparison.json` holds aggregate figures. The accepted measurement image
`responsive2-esp32.bin` has SHA-256
`d2cbaf3a6919fba96a4823de4ff8076d7dce6212f1fcd69d7d3373618c19c978`.

A rejected intermediate candidate (`responsive`) passed a null transition
style descriptor and crashed on page entry. Pinned LVGL dereferences a found
transition descriptor during state updates. That call was removed; the final
candidate removes inherited styles before applying explicit styles instead.
The rejected image/ELF and crash logs are retained separately and contribute
no performance results. No vendored LVGL workaround was added.

## Sequencer normal-image checkpoint

The normal image was built with UI profiling and sysmon disabled. It is
`logs/ui-latency-20260913/normal-final-esp32.bin`, 1,259,024 bytes, SHA-256
`cf67fe23baa57fb05197cd2cab086531055f1c3885cf3c9217ae034eb989f564`.
Its ESP32-P4 image checksum/hash and fit in the existing application partition
were checked. After explicit user approval it was flashed successfully.
The normal-image smoke check confirmed profiling was off and a touch-down
edit/readback worked during musical playback, with zero Daisy underruns.
Further work now examines Play and Instrument redraws on the same branch.

## Play and Instrument follow-up

The user's follow-up expanded the investigation to Play Pads, Play Keys and
Instrument tabs. Static inspection found additional avoidable invalidation:

- Play's ordinary momentary press/release already uses the key's LVGL state.
  Latch/transpose refreshes instead rewrote labels and base colours across
  all 41 keys. The candidate tracks each key's applied base colour and note;
  it also refreshes the previously stale latch/octave/semitone tiles.
- Instrument sound/oscillator/modulator replies trigger parameter refreshes
  even when only request identity has changed. Shared value-tile and dial
  setters unconditionally rewrote font, text and focus colours. They now
  compare actual widget values before applying changes. No new parameter
  model or backend authority was introduced.
- Env/Filter curves reset their points on identical refreshes. The candidate
  compares the complete fixed-size point array and initializes each new line
  widget correctly, preserving page-owned pointer lifetime.

Three real-LVGL parameter-widget tests cover unchanged updates, actual value
changes, compact-to-numeric layout, focus/tone and copied handles. Before the
fix, 20 identical snapshots produced 40 flush callbacks; afterward they
produce zero. The existing compact-label path also retained its fixed width
when switching back to a number; the new layout regression test now passes.
These are host renderer results, not ESP32 latency or CPU measurements.
All formatting checks, both normal firmware builds and all three host suites
also passed with the broader candidate.

The broad measurement tool is `scripts/bench_ui_redraws.py`. It uses the
profiling-only `RENDER` command across Play's idle/momentary/latch cases and
all six Instrument tabs (idle plus alternating small edits). It stops the
sequencer and makes the selected Instrument's current sound its undo point;
subsequent benchmark parameter changes are reverted. Read its help before
using an arbitrary live session. The submitted-pixel threshold identifies a
full-screen-equivalent refresh; it does not independently count invalidation
buffer overflows. Average refresh cost is over refreshes submitting pixels.

The hardware comparison is complete. The baseline image
`pages-before-esp32.bin` includes the sequencer/chrome fix and counters, before
the shared-widget, Play and curve changes. Diagnostics was then measured on
that same baseline. The first combined fix (`pages-diag-after-esp32.bin`)
removed the full-screen latch and Daisy-tab repaints. Its remaining small
idle Instrument redraws came from the shared header resetting identical
text. The final candidate also guards title/context text and realigns only
when either changes.

Diagnostics compares displayed card text, warning colour and table cell text.
It keeps live sampling, time-series insertion, offline/warning presentation
and Freeze behavior. No telemetry cadence or audio processing was reduced.

### Matched hardware results

The accepted final comparison is `pages-before-r2.json` versus
`pages-final-r2.json`, and `diag-before.json` versus `diag-final.json`.
Each idle phase lasts five seconds after settling; interaction phases use ten
momentary/latch taps or ten alternating edits with confirmed state readback.
The sequencer is stopped, with the same twelve-sample drum/chord session and
Track 8 (zero-based) selected. The measurement images share the same profiling
and sysmon configuration. Screenshots are taken outside these windows.

Times below are **mean / peak milliseconds per pixel-submitting refresh**.
“None” means no refresh submitted pixels in that window, not a zero-time
render. Busy is **mean / peak LVGL sysmon percentage**, excluding the first
sysmon line of each phase because its interval can straddle the reset. It is
not ESP32 core utilization or end-to-end touch latency. Per-phase pixel totals,
frame counts and render/flush splits remain in `pages-comparison.json` and the
raw logs. These are short controlled comparisons, not a long soak.

#### Play

| Phase | Before refresh ms | After refresh ms | Before busy % | After busy % | Full-screen before / after |
|---|---:|---:|---:|---:|---:|
| play-pads-idle | 3.68 / 3.74 | None | 0.7 / 1 | 0.0 / 0 | 0 / 0 |
| play-pads-momentary | 2.68 / 3.73 | 1.99 / 2.30 | 2.2 / 3 | 0.7 / 2 | 0 / 0 |
| play-pads-latch | 33.81 / 105.34 | 2.54 / 14.84 | 19.1 / 24 | 1.6 / 6 | 10 / 0 |
| play-keys-idle | 3.69 / 3.73 | 2.85 / 4.15 | 0.8 / 1 | 1.6 / 3 | 0 / 0 |
| play-keys-momentary | 3.23 / 3.74 | 2.93 / 4.19 | 2.5 / 4 | 1.1 / 4 | 0 / 0 |
| play-keys-latch | 41.61 / 130.12 | 2.69 / 3.11 | 22.4 / 29 | 0.2 / 1 | 10 / 0 |

The ten latch taps previously caused ten full-screen refreshes on each
surface. Both final cases have zero. Pads latch peak area fell from 921,600
to 157,381 pixels; Keys from 921,600 to 40,919. The final Pads peak is higher
than the first combined candidate (14.84 versus 5.74 ms); both captures are
retained rather than selecting only the better peak. The final Keys idle
window still submitted small regions, so this is not a claim that every Play
idle interval becomes render-free. Ordinary momentary taps were already local.

#### Instrument

| Phase | Before refresh ms | After refresh ms | Before busy % | After busy % | Full-screen before / after |
|---|---:|---:|---:|---:|---:|
| instrument-Osc-idle | 26.72 / 26.80 | None | 11.2 / 15 | 0.0 / 0 | 0 / 0 |
| instrument-Osc-edits | 32.15 / 37.83 | 10.39 / 11.51 | 28.1 / 38 | 4.2 / 7 | 0 / 0 |
| instrument-Env-idle | 44.07 / 44.16 | None | 12.7 / 17 | 0.0 / 0 | 0 / 0 |
| instrument-Env-edits | 49.19 / 52.33 | 15.97 / 23.69 | 31.2 / 44 | 7.7 / 13 | 0 / 0 |
| instrument-Amp-idle | 23.88 / 24.08 | None | 9.0 / 11 | 0.0 / 0 | 0 / 0 |
| instrument-Amp-edits | 23.67 / 24.33 | 3.36 / 3.64 | 16.4 / 20 | 0.6 / 1 | 0 / 0 |
| instrument-Filter-idle | 28.00 / 28.13 | None | 10.9 / 13 | 0.0 / 0 | 0 / 0 |
| instrument-Filter-edits | 27.69 / 28.41 | 9.40 / 10.26 | 19.1 / 25 | 2.1 / 4 | 0 / 0 |
| instrument-Mod-idle | 28.57 / 28.68 | None | 11.8 / 14 | 0.0 / 0 | 0 / 0 |
| instrument-Mod-edits | 31.84 / 33.94 | 9.22 / 10.32 | 23.6 / 31 | 4.0 / 7 | 0 / 0 |
| instrument-LFO-idle | 38.95 / 39.03 | None | 13.1 / 18 | 0.0 / 0 | 0 / 0 |
| instrument-LFO-edits | 43.44 / 46.03 | 9.59 / 10.46 | 33.0 / 40 | 4.8 / 7 | 0 / 0 |

All six final Instrument idle windows submitted no pixels. Actual parameter
changes and their pending/confirmed status still render, and all sixty edits
completed with expected readback. Removing cheap unchanged-header frames can
raise the mean among the remaining refreshes relative to the intermediate
candidate; total work and busy percentage are the useful companion metrics.

#### Diagnostics

| Phase | Before refresh ms | After refresh ms | Before busy % | After busy % | Full-screen before / after |
|---|---:|---:|---:|---:|---:|
| diagnostics-ESP32 | 23.04 / 23.30 | 3.08 / 7.55 | 4.9 / 7 | 0.9 / 2 | 0 / 0 |
| diagnostics-Daisy | 106.30 / 106.42 | 2.73 / 3.37 | 24.7 / 39 | 0.5 / 2 | 10 / 0 |
| diagnostics-Audio | 17.74 / 17.99 | 1.30 / 2.45 | 3.9 / 5 | 0.5 / 2 | 0 / 0 |
| diagnostics-Link | 33.71 / 34.01 | 5.91 / 7.18 | 5.5 / 8 | 1.1 / 2 | 0 / 0 |
| diagnostics-Storage | 18.91 / 19.09 | None | 4.6 / 5 | 0.0 / 0 | 0 / 0 |
| diagnostics-MIDI | 8.24 / 8.32 | None | 2.0 / 3 | 0.0 / 0 | 0 / 0 |
| diagnostics-Panel | 14.31 / 14.44 | None | 3.3 / 5 | 0.0 / 0 | 0 / 0 |
| diagnostics-frozen | None | None | 0.0 / 0 | 0.0 / 0 | 0 / 0 |

Daisy-tab mean area fell from a full 921,600 pixels to 27,487, with a
33,097-pixel peak. Its refresh peak fell from 106.42 to 3.37 ms. Storage,
MIDI and Panel submit no pixels when their displayed data stays unchanged;
ESP32/Daisy/Audio/Link continue updating changing telemetry and history.
Freeze produced no redraws in both captures.

### Regression coverage and provenance

Ten two-board HIL tests passed on the first combined candidate (157.90 s):
Pads/Keys momentary and sustained latch notes, repeated toggle, transpose,
latch disable, tab switch and held exit; Instrument held-note preview,
Apply/Revert, filter modes, LFO/modulator/oscillator editing and saved recall;
sequencer edit boundaries and touch-down lifetime; and page teardown during
waveform traffic. The sustained Play fixture deliberately loops a short sample
so a lost note-off cannot pass because a one-shot simply ended. The normal
musical arrangement uses unlooped regions again afterward.

Seven further HIL checks passed on the final normal image (20.96 s): all
navigation cases and the sequencer touch-down/held-exit regression. An initial
normal-image invocation ran before the console was ready and skipped all
seven; those skips are not counted as passes.

The normal firmware builds and shared/ESP32/Daisy host suites passed. The final
header change also passed the ESP32 build/host suite, and formatting/lint
rechecks passed after their automatic corrections. The LVGL skill now includes
proactive repaint design and verification guidance and passes skill validation.
Shared widget changes cover other callers, but Settings, Track, Pad Map, Pad
Sound and Sample Edit do not acquire per-page timing evidence from these tests;
the remaining checks live in the consolidated roadmap.

Excluded trials are preserved: `pages-before.json` stopped because the harness
confused navigation `depth` with `moddepth`; that edit was reverted before the
corrected full baseline. `pages-final.json` left Play for Track during capture
for an unestablished reason. It is excluded, and the successful rerun checks
that the page stays unchanged through each capture. A screenshot attempt on
the profiling image had interleaved log text and failed its length check;
visual capture uses the normal image instead.

| Artifact | SHA-256 |
|---|---|
| Baseline `pages-before-esp32.bin` | `6f7e949da0261978815afc8b7e0c477a9ed9ed836c00191c197dd5dc28809f8e` |
| First combined fix `pages-diag-after-esp32.bin` | `0f277f33a56a8cf3cf77611a2443e6c9dd562dbc402b86d623e1ef319ff1b666` |
| Final profiling `pages-final-profile-esp32.bin` | `22bae0a9eb9c8a100e738f6cb890baa67b889f1594d26d796a817e513966e01f` |
| Final normal `pages-final-normal-esp32.bin` | `1b1c9505ac123ae1411cfd223c9238d8d3595937784ab9a6c0022149212dfc66` |

The final normal image is 1,260,816 bytes, has a valid ESP32 checksum/hash,
and fits the existing application partition. The final profiling image is
1,264,448 bytes. Prepared earlier `pages-after`/`pages-normal` images were
superseded by the Diagnostics/header-inclusive candidates. Exact captures,
image manifests and the complete source patch remain under the local ignored
`logs/ui-latency-20260913/` directory.

Reproduce each side with the appropriate profiling image already flashed:

```bash
python scripts/bench_ui_redraws.py --out logs/pages-candidate.json \
  --track 8 --count 10 --seconds 5
python scripts/bench_ui_redraws.py --diagnostics-only \
  --out logs/diag-candidate.json --track 8 --seconds 5
```

Do not use the physical controls during capture. A changed page invalidates
the run. Diagnostics mode measures seven tabs and Freeze; Play/Instrument mode
requires a loaded Track and temporarily edits/reverts its parameters.

## Final hardware state

The final normal image is flashed and running. Runtime checks reject both
profiling-only commands (`RENDER` and `PAGE LATENCY`), and normal sysmon is
disabled. Seven normal-image HIL checks passed. Eight integrity-checked
screenshots were inspected: Pads/Keys latched and released, Instrument
Env/Filter/LFO and Diagnostics Daisy. Curves, active focus, latch colours and
header alignment are present; the existing pitch-label and narrow sample-ID
column issues are recorded separately in the roadmap. Serial-log interference
occasionally invalidated a screenshot; only checksum-validated retries were
used for visual inspection.

The drum/chord arrangement is playing again at 120 BPM, 32 steps. The final
readback observed eight simultaneous voices, twelve resident samples, no SD
preview, zero Daisy underruns and zero debug drops. See
`current-hardware.json` and `measurement-restored-arrangement.json`.
Physical touch sensing, panel scanout/tearing, and the long audio soak retain
their existing hardware gates. This UI/planning work is included in the
`fix/esp32-sequencer-latency` release integration commit.

## Related

- [Roadmap and next steps](roadmap.md#next-steps-and-backlog)
- [UI architecture](ui-architecture.md)
- [Performance monitoring](performance_monitoring.md)
- [LVGL project skill](../skills/lvgl9/SKILL.md)

## Step Notes follow-up — 2026-09-20

The melodic editor preserves confirmed values while an edit is pending and
deduplicates repeated labels/focus styles. A corrected framebuffer capture,
`logs/melodic-notes-final.png`, verifies readable gate units and distinct
transport Play versus Mode: Play controls. It does not verify touch sensing
or physical scanout.

`logs/melodic-ui-sysmon2.json` and its per-phase logs record five seconds idle,
ten lane edits, ten selections and re-entry on the same profile image. SHA256:
`fd13850749735f798377cc7e33f3628b824981318030aa57964dd94c03c7bf15`.
Daisy used normal image
`2ec52b185dfa4bd956ec49212b8e6cfaa2ccf3d40f56236111ff7dff767194b6`.

| Phase | Submitted refreshes | Full-screen | Mean pixels | Mean / peak refresh |
|---|---:|---:|---:|---:|
| Idle | 0 | 0 | 0 | — |
| Lane edits | 19 | 0 | 271,489 | 53.40 / 54.51 ms |
| Lane selection | 9 | 0 | 18,825 | 3.26 / 3.45 ms |
| Re-entry | 3 | 1 | 492,049 | 94.51 / 186.61 ms |

Log-mode sysmon after the parser's default warm-up exclusion reports idle
0% LVGL busy time (15 samples); edits average 32.9%, peak 42% (8 samples).
These short screens characterize this page, not an A/B speedup or physical
touch latency. Local edits stay partial but exceed the 33 ms frame target;
pending/confirmed control restyling remains a possible refinement.

The first sysmon attempt stopped because Daisy already reported seven console
RX dropped bytes following flashing. The repeat explicitly recorded the
baseline and finish: seven in both, with zero stream underruns. It establishes
no additional drops during the UI measurement, not a zero-drop boot session.
An earlier counter-only image lacked sysmon; its results are retained separately
in `logs/melodic-ui-profile.json`. The final normal image disables profiling.

**Final half-step/feedback source:** `logs/melodic-ui-final.json` repeats idle
and ten edits, then replaces a lane through step recording and observes the
500 ms **Step updated** notice expire. ESP32 profile SHA256
`74ceed7265be9f51b5b70eae9cb1285a21ada9dc5d03f60106175acb3728432f`;
Daisy profile `a462346519a7783734f854f63e1dbc1b18ccdfa6445bf96a33f128e926a99730`.
Idle submits zero pixels. Edits submit 18 partial refreshes, mean 270,822 pixels
and 53.87 ms, peak 55.29 ms; feedback submits four partial refreshes, mean
111,483 pixels and 29.65 ms, peak 41.21 ms. Neither interaction submits a full
screen. Edit sysmon busy time averages 31%, peaks 43% (8 retained samples).
Both Daisy counters start and finish at zero. The short feedback trace checks
its rendering behavior, not a statistically stable performance distribution.
`logs/melodic-notes-halfstep.png` verifies the final half-step label/layout.

## Recording and performance controls — 2026-09-21

Normal Daisy `bb4502317c87549b523f402e60c5d7f0017869d3218b4b0337a8da73fd00f822`,
ESP32 measurement image `9c2132337bb54dddd3a81af8d59e1354c69df3dfa5530404854bfee3ec446701`,
working tree over `90b7329+`. Profiling-only RENDER and log-mode sysmon enabled.
Each idle window lasts five seconds; edit windows last one second after a
console-driven control. Transport is stopped, with small samples resident.
This is a repaint check, not a loaded rendering or physical touch-latency gate.

| Page / interaction | Frames / full | Submitted pixels | Mean refresh ms | Peak refresh ms |
|---|---:|---:|---:|---:|
| Record / idle | 13 / 0 | 3,276 | 0.79 | 1.06 |
| Record / edit | 3 / 0 | 136,064 | 10.41 | 29.79 |
| Arp / idle | 0 / 0 | 0 | 0.00 | 0.00 |
| Arp / edit | 3 / 0 | 120,508 | 6.88 | 9.47 |
| Global LFO / idle | 0 / 0 | 0 | 0.00 | 0.00 |
| Global LFO / edit | 2 / 0 | 312,508 | 34.93 | 35.94 |
| Held locks / idle | 0 / 0 | 0 | 0.00 | 0.00 |
| Held locks / edit | 1 / 1 | 1,024,000 | 243.52 | 243.52 |
| Held locks / held encoder | 1 / 0 | 77,714 | 18.52 | 18.52 |
| Diagnostics / idle | 10 / 0 | 305,442 | 4.66 | 9.10 |
| Diagnostics / edit | 2 / 0 | 768,256 | 64.34 | 127.49 |

Record source, Arp octave, global rate and held-lock encoder edits remain partial.
Entering the Locks layout from the grid cost a full 243.52 ms refresh.
The follow-up below identifies invalidation-list overflow rather than widget
reconstruction as the cause; device timing remains to be remeasured. Navigation
entry/re-entry includes Main Menu and the default tab before selecting the target,
so those totals are not isolated page-construction timings. Their largest
single refresh was 259.20 ms. Idle Arp, global LFO and sequencer submit no pixels;
Record and Diagnostics retain small status/meter updates.

Evidence: `logs/task3-ui-render.json`, `logs/task3-ui-render.log` and
`logs/task3-ui-sysmon.log`; sysmon retains render/flush splits. No general speed
comparison is claimed. Normal firmware restores profiling off. Physical feel,
loaded rendering and callback/soak acceptance remain in HV-018/HV-030–HV-032.

## Menu entry and Locks invalidation follow-up — 2026-09-21

The sequencer already retained its grid and seven cards during a Locks mode
change. Updating old/new label bounds overflowed LVGL's finite invalidation list,
which falls back to the entire display. Seeding the seven card bounds before
relabeling contains those invalidations without repainting the stable grid.
Ordinary single-parameter updates keep their existing granular path.

A real-LVGL 9.5 host regression at 1280×800 reproduces the full refresh with
only the containment loop removed and passes with it restored:

| Interaction | Baseline submitted pixels | Candidate submitted pixels | Full-screen baseline / candidate |
|---|---:|---:|---:|
| Enter held-step Locks | 1,024,000 | 269,543 | 1 / 0 |
| Return to Grid | 1,024,000 | 271,846 | 1 / 0 |

After returning to Grid, ten unchanged service intervals submit zero pixels.
Evidence: `logs/menu-locks-baseline.{log,xml}` and
`logs/menu-locks-candidate.{log,xml}`; the committed `sequencer_page_test` checks
partial redraws, retained grid widgets and idle behavior. This uses host direct
rendering, not the device's partial PSRAM buffers/PPA/DSI path. It establishes an
invalidation reduction, **not** a device millisecond result or physical latency.
The historical 243.52 ms hardware sample remains the comparison baseline.

Page entry also defers hidden controls: Sample Edit initially constructs four
visible cards rather than nine, Play constructs its 16 pads before building the
25 piano keys on first Keys entry, and Record constructs its typing keyboard on
first name-field click. These widgets are reused within the page and discarded
on exit. Tests cover authoritative values on first use, repeat paging, name
retention/reopening, transposition before Keys creation and note release across
tab changes. The continuous/splice waveform rendering remains unchanged.

Both first-use and re-entry timing must be measured on device: work deferred from
entry can add first-use latency. No page-entry speedup is claimed from widget
counts alone. Automatic approval review blocked the proposed firmware flash;
no new image was flashed for this follow-up. HV-018e retains the matched-image
RENDER/sysmon, loaded rendering and physical interaction checks.

## Refactored menu and Settings — 2026-09-24

Measured the refactored 4x2 root cards, header tabs and two-column Settings on
ESP32-P4 / 1280×800 RGB565, against source `bc0689b` plus this follow-up.
The data owner remains `UISettingsPage`: `selectedSetting_` is the selected
row, while `styledRow_` records which live card has focus. Edit mode does not
change that identity. Clearing and reapplying the same focus caused a card
redraw and scrolled back to that card after a touch scroll. Returning early
for unchanged selection removes both effects. Rebuild/exit reset the cache;
moving to a different row still focuses and scrolls it into view.

Real-LVGL host evidence (`logs/menu-host-{baseline,candidate}.{log,xml}`):
Edit mode alone falls from 59,712 submitted pixels to zero. After a 120 px
scroll, the baseline jumps to 12 px and submits 779,520 pixels; the candidate
retains 120 px and submits zero. The Settings and root-menu suites pass.

Device captures use `scripts/bench_menu_render.py`, five-second idle windows
and ten console-driven selection/Edit actions, with RENDER and log-only sysmon.
The baseline and focus candidate have identical display configuration.

| Interaction | Baseline pixels / mean refresh | Focus candidate pixels / mean refresh |
|---|---:|---:|
| Ten Display Edit/Done actions | 636,680 / 13.06 ms | 39,560 / 1.12 ms |
| Ten root selections | 1,830,000 / 27.78 ms | 1,830,000 / 24.34 ms |
| Root, Display and MIDI idle (each) | 0 / — | 0 / — |
| System idle (five live updates) | 44,415 / 5.19 ms | 44,415 / 4.07 ms |
| MIDI tab entry (one refresh) | 851,650 / 162.65 ms | 851,650 / 139.32 ms |
| Display tab re-entry (one refresh) | 837,248 / 148.70 ms | 837,248 / 134.62 ms |
| Return to root (one refresh) | 1,024,000 / 191.77 ms | 1,024,000 / 167.21 ms |

The Edit/Done pixel reduction is 93.8%; the remaining pixels are the softkey
label change. Its baseline sysmon medians are render 5 ms / flush 5 ms; the
candidate rounds both below 1 ms. These are short diagnostic runs, not a
stable timing distribution: unchanged workloads also varied, so do not
attribute the other timing differences to the focus fix. Transition refreshes
still exceed the frame target. Entry measurements are refresh wall time, not
isolated widget construction or physical touch-to-visible latency.

An additional 80-row partial-buffer experiment, versus the normal 20 rows,
measured MIDI entry 125.26 ms, Display re-entry 112.05 ms and root return
145.14 ms. Root selection remained 24.77 ms. It was **not adopted in that first pass**: repeated
matched transition distributions, PSRAM/stack evidence, loaded rendering and
visual checks are needed before accepting the extra buffer memory. The first
attempt ran before the console was ready and produced no navigation data;
the benchmark now probes readiness first.

| Image | ESP32 app SHA-256 |
|---|---|
| Baseline profiling | `20090b8bcb0b0a41dbb6334d47a89779c4b44024964682989e4b40da91230ecd` |
| Focus candidate profiling | `b0f66bdad759ae45a8a809fa5211d638d555211d55b2f4918bdc24f71e9c2362` |
| 80-row experiment | `b4949784758f342976bd00fc887e70909f1202f84c2a8937872a39d56042736a` |
| Normal candidate, profiling off | `bd7b000bc76c899ba5b73040768c9f42f99d89c65be9679e18d43ae16e7c4405` |
| Final normal image, including label bounds | `4059b051a03a98a01d07400380645374cce1a4d21f7cba65481c39390eb3b310` |

Normal-image screenshot inspection found the long Screen blanking Info value
overlapping its title: construction capped the width reserved for it but left
the actual label unconstrained. The value now has the same maximum width and
a single-line ellipsis. A fourth Settings host regression checks non-overlap.
`logs/menu-normal-root.png` and `logs/menu-normal-midi.png` show the root and
MIDI layout; `logs/menu-normal-display.png` reproduces the overlap and
`logs/menu-final-display.png` verifies the correction at 1280×800. The final
normal image was flashed, `RENDER` correctly rejected as unavailable, and the
board returned to Main Menu. Snapshot inspection does not validate physical
scanout or tearing. Container pre-commit, ESP32 build and ESP32 tests pass.

Raw local evidence is `logs/menu-baseline.json`, `logs/menu-candidate.json`,
`logs/menu-buffer80-repeat.json` and their per-phase `.log` files. Reproduce
with the matching image already flashed and the serial logger running:

```sh
python3 scripts/bench_menu_render.py --out logs/menu-new.json --image <flashed-bin>
python3 scripts/sysmon_stats.py --no-pages --warmup 0 \
  logs/menu-baseline-display-edit-mode.log logs/menu-candidate-display-edit-mode.log
```

Tear-free scanout is still open. The pinned JD9365 driver returns
`ESP_ERR_NOT_SUPPORTED` for axis swapping. The pinned port rotates partial
regions through blocking PPA, then copies them through `draw_bitmap`; it does
not hand a complete rotated back buffer to scanout. Its documented
[rotation restriction](https://components.espressif.com/components/espressif/esp_lvgl_port/versions/2.8.0~1/readme)
excludes direct/full-refresh mode. A follow-up needs explicit ownership of a
native-orientation back buffer, completion of all rotated writes, a confirmed
frame-boundary handoff, and preservation of unchanged pixels before buffer
reuse. Do not enable the BSP tear-avoidance flag alone or infer scanout quality
from screenshots. Procedures and remaining acceptance are HV-018d/f.

Daisy was not flashed or identified for these unloaded UI checks. No audio,
loaded timing, physical touch/encoder latency or phase-gate result is claimed.


## Repeated menu comparison — 2026-09-24

Follow-up to `19a3c2c`, with ten cycles per image/workload through MIDI,
System, Display, root and Settings. Each table cell is the median peak refresh
in milliseconds; live audio meters can add smaller frames to a phase, so the
mean across those frames would understate transition cost.

| Transition | 20 rows idle | 80 rows idle | 20 rows playback | 80 rows playback | 80 rows + label sizing, playback |
|---|---:|---:|---:|---:|---:|
| MIDI | 160.68 | 126.41 | 160.69 | 127.83 | 113.62 |
| System | 160.27 | 127.28 | 161.67 | 128.57 | 123.05 |
| Display | 147.09 | 111.75 | 146.89 | 111.83 | 103.65 |
| Root | 190.37 | 145.53 | 191.55 | 146.87 | 132.03 |
| Settings | 182.79 | 141.43 | 184.85 | 140.62 | 130.82 |

For the isolated buffer comparison, idle IQRs are MIDI 159.15–161.43 vs
125.94–127.11 ms, System 159.74–161.66 vs 126.81–127.76, Display
146.56–148.07 vs 111.24–111.89, root 189.61–190.93 vs 145.15–145.83,
and Settings 182.47–183.10 vs 137.52–141.80. The corresponding loaded
IQRs also do not overlap. This supports adopting 80-row partial buffers:
roughly 21–24% less refresh time, with root flushes reduced from 67 to 17.
It does not establish that 80 is the optimal size for every page.

The two RGB565 draw buffers grow from 32,000 to 128,000 bytes each; including
rotation scratch/allocation overhead, observed PSRAM use increases by 288,512
bytes. The final candidate retains at least 27,518,924 free PSRAM bytes and a
27,262,976-byte largest block. Sampled free internal memory stays above 89,000
bytes. No monotonic PSRAM loss appeared across the repeated cycles. Minimum
sampled UI-task stack margin is 13,460 bytes. Three additional synthetic-touch
cycles exercise header entry on `taskLVGL`, with 8,724 bytes of stack margin.
These are observed workload margins, not worst-case guarantees.

Settings now queries intrinsic label width plus padding/border instead of
forcing layout of the partially built screen for each read-only row. The
source of truth remains LVGL's text/style sizing; the existing 340 px bound
and ellipsis are retained. Median isolated `onEnter` times (80-row images,
idle) fall from 45.61 to 33.95 ms for MIDI, 34.42 to 12.81 ms for System and
18.38 to 14.35 ms for Display re-entry. Root construction stays about 32.1 ms.
The final candidate also has faster root refresh despite unchanged root
construction; do not attribute that additional run-to-run difference to the
label optimization. Nested Settings/Display timings must not be added.

Playback used four looped resident notes plus looping SD audition from
`/Drums/Kicks/bassdr01.wav`, with RAM-only trim/loop/gain changes and no saved
file changes. Each loaded run sampled Daisy state about once a second for
roughly 30 seconds: four active voices and streaming remained present, and
reported underruns/dropped counts stayed zero. Notes were released, temporary
track bindings removed and the sample unloaded afterward. Daisy was unchanged
throughout, but its running image identity was not established. This is a
short UI comparison, not callback capacity, listening or soak acceptance.
Concurrent sample loading, physical touches and tear-free scanout are unrun.

| Image | ESP32 app SHA-256 |
|---|---|
| 20 rows, profiling | `e3eab90234f18a83306946c2c04bc4a32a0cc7a8f2978c22fe1a94d58c6382bf` |
| 80 rows only, profiling | `9ef63634b2c9570092b3d1f8723aa611f71e19f3dac8d935a9a28da8a6e73071` |
| 80 rows + intrinsic sizing, profiling | `6978f4702af19d57581f5f85ae63b866aef74ede11e53d045748ced5c76b47d1` |
| Final normal firmware | `b9927ba73fe749f18f01c734ae1c968665b8d1d784ab7f6efb62d1c0251a5871` |

Local evidence: `logs/menu-repeat{20,80}-{idle,load}.json`,
`logs/menu-entry-{idle,load,touch}.json`, their per-phase serial logs and loaded
`.audio.json` state samples. The reproducible driver is
`scripts/bench_menu_render.py --cycles 10`; profiling fields and caveats are in
[the monitoring guide](performance_monitoring.md#repeated-menu-transition-measurements).
Settings, Main Menu and Header Tabs host suites pass (13 tests). Normal firmware
was restored after measurement; `RENDER` rejects requests as unavailable.
Framebuffer captures `logs/menu-optimized-{root,display,midi,system}.png` were
inspected at 1280×800 with no new overlap or corruption in the visible cards.
The board was returned to Main Menu. Full transitions remain well over 33 ms and
HV-018d/f remain open.


## Settings dim-card rendering — 2026-09-24

Follow-up to `ea11ece`. Unimplemented Settings rows have a fixed shape: an
opaque card, title, optional reason and COMING SOON chip over the page's solid
background. They cannot be selected or edited. Their theme colours now mix
with that background once at shared-style initialization, instead of applying
50% opacity to the whole card on every repaint. This removes the intermediate
layer required by [LVGL's group opacity](https://raw.githubusercontent.com/lvgl/lvgl/v9.5.0/src/core/lv_obj_style.c)
while retaining dimmed presentation and normal input behaviour. This technique
requires that known solid background; it is not a general opacity replacement.

### Isolated comparison

Separate firmware images showed an unrelated root-menu timing shift, so those
broad improvements were not attributed to dim-card rendering. A temporary
profiling-only `PAGE LAYERS 0/1` switch then selected the old/new presentation
on next entry **within one image**, with identical allocated shared styles.
That switch is absent from the committed source and normal firmware. Four
five-cycle blocks ran layered/opaque/opaque/layered, giving ten transitions per
mode. The unchanged root is the control. Peak refresh medians and IQRs:

| Transition | Layered median (IQR), ms | Opaque median (IQR), ms |
|---|---:|---:|
| MIDI | 112.70 (112.59–112.80) | 110.31 (110.13–110.52) |
| System | 122.17 (121.93–122.51) | 118.18 (117.79–118.40) |
| Display | 103.30 (103.21–103.49) | 98.25 (98.06–98.32) |
| Settings entry | 129.83 (129.67–130.18) | 124.79 (124.73–124.88) |
| Root control | 131.23 (131.04–131.50) | 131.20 (130.90–131.43) |

The isolated saving is about **2.4–5.1 ms**, not the larger cross-image shift.
These transitions remain well above 33 ms. The ordinary ten-action tour still
submits 39,560 pixels for Edit/Done and 1,830,000 for root selection; root,
Display and MIDI idle windows submit zero. The candidate also passed three
synthetic-touch cycles and the Settings host regressions, including noneditable
row skipping, control behaviour, scrolling and long-value bounds.

Ten additional cycles per mode in that same image ran with four resident
notes plus SD audition. Layered → opaque median peak refreshes were MIDI
113.75 → 110.60 ms, System 123.20 → 119.57 ms, Display 103.55 → 98.79 ms,
Settings 130.47 → 125.24 ms and root control 131.58 → 131.85 ms. Both runs
sampled zero underruns and zero dropped events. Each mode retained at least
89,511 free internal bytes, 27,517,772 free PSRAM bytes and 13,420 UI-task
stack bytes. These short runs do not establish worst-case margins or a soak.
The audio state records are `logs/menu-dim-ab-load{1,0}.audio.json`; matching
transition results are `logs/menu-dim-ab-load{1,0}.json`.

### Larger buffers rejected

Ten idle and ten playback cycles per size compared the accepted 80-row buffers
against 160 and 320. These were separate images with unchanged Settings code;
the result is useful for rejecting the larger configurations, not claiming a
precise isolated buffer benefit. A subsequent 80-row repeat reproduced its
root median at 145.23 ms. Representative idle peak-refresh medians:

| Capacity, native-width rows | MIDI, ms | System, ms | Display, ms | Root, ms | Settings, ms |
|---|---:|---:|---:|---:|---:|
| 80 | 126.66 | 138.86 | 111.12 | 145.25 | 141.34 |
| 160 | 125.93 | 138.17 | 104.99 | 146.05 | 134.90 |
| 320 | 123.77 | 137.95 | 102.75 | 151.18 | 138.68 |

Loaded root medians were 146.26, 146.67 and 151.82 ms respectively. Although
root flush count falls from 17 to 9 to 5, fewer transfers alone do not make
this workload faster. The larger sizes consume approximately 377 KiB and
1.10 MiB more PSRAM than 80 rows. Keep 80 rows and investigate the remaining
draw/rotation/copy costs rather than spending that memory on marginal gains.

| Profiling image | ESP32 app SHA-256 |
|---|---|
| 80-row reference | `6978f4702af19d57581f5f85ae63b866aef74ede11e53d045748ced5c76b47d1` |
| 160-row experiment | `bbb35d54e64d3a985ad73b04555d2086128f67ed57438913b112782304f05796` |
| 320-row experiment | `41ed0936b7cd16f927258a7fa104661611919ff53b5332512b296bce0d99835f` |
| Opaque-card candidate | `aa08f3a3d0caa2bb74af906465922058046269f100a4711665d1bb793f4c9fd8` |
| Same-image A/B switch | `2e6bee752e0231b9e4db314f1d7792b148035a1e52bf8255c8dbf4a83c325b09` |

Raw local evidence: `logs/menu-sweep{80,160,320}-{idle,load}.json`,
`logs/menu-sweep80-return.json`, `logs/menu-dim-{idle,load,tour,touch}.json`,
`logs/menu-dim-ab-{0,1,2,3}.json` and per-phase serial logs. Loaded runs use the
same four resident notes plus SD audition workload described above; Daisy was
not changed or independently identified. No physical latency, listening,
concurrent loading, tearing, callback-capacity or phase-gate result is claimed.


Final normal ESP32 app SHA-256:
`7b2e6c7be7618d4ba79a880254e5038de5b57340d4f67fab076a9930207df78f`.
It was flashed after the experiment; `RENDER` returns unavailable and the
board was left at Main Menu with the temporary audio workload removed.
`logs/menu-dim-final-{root,display,midi,system}.png` were inspected at 1280×800:
visible labels/cards remain correctly placed and unavailable rows remain dim.
The two Display unavailable-card rectangles differ from the previous snapshot
by at most 8/255 per colour channel, consistent with the changed RGB565
rounding path; this is visual equivalence, not pixel-identical rendering.
Snapshots do not validate physical scanout or tearing.

## Full page transitions and native scanout — 2026-09-24

The default path now draws a complete landscape image, rotates completed
regions into an inactive native framebuffer and waits for safe front-buffer
retirement. It does not modify the buffer being scanned. Ownership, the
previous-damage repair and the two-callback rule are documented in
[architecture §7](architecture.md#7-dma-cache-and-timing-rules-normative).
The legacy active-buffer partial-copy path remains a compile-time comparison
control. Neither framebuffer verification nor an LVGL screenshot closes
physical tear-free acceptance (HV-018g).

`RENDER transition_peak_us` measures from navigation/tab activation before
teardown through the first completed pixel refresh. This includes construction,
layout/scheduling, drawing, PPA work and safe retirement in the new path.
It excludes physical input acquisition and queueing before navigation starts.
Nested Settings/Display construction is counted once. The legacy endpoint
completes partial copies; it does not establish presentation of a coherent frame.

Ten idle cycles per image, median milliseconds:

| Transition | Legacy refresh | Handoff refresh | Legacy full transition | Handoff full transition |
|---|---:|---:|---:|---:|
| Return to root | 145.75 | 130.65 | 185.59 | 170.26 |
| Enter Settings | 135.05 | 127.29 | 189.07 | 181.06 |
| Display tab | 105.10 | 110.48 | 128.29 | 141.55 |
| MIDI tab | 123.84 | 122.97 | 158.66 | 157.63 |
| System tab | 134.62 | 127.14 | 150.58 | 148.72 |

Handoff full-transition ranges were root 168.66–173.24 ms, Settings
179.97–181.57 ms, Display 125.78–143.63 ms, MIDI 154.63–163.86 ms and System
140.26–172.15 ms. These ranges include refresh scheduling/frame-boundary phase;
small differences within that spread are not demonstrated wins. Full pages
remain well above 33 ms. Rotation alone takes about 53.5 ms; median retirement
waits in these windows are 17.7–27.6 ms. This is a correctness improvement with
measured tradeoffs, not a claim that every operation becomes faster.

Choices measured before adoption:

- In one image, 1/4/16/32/1 LVGL drawing tiles gave root drawing-only medians
  of 113.8/82.7/72.1/81.2/113.8 ms (three cycles each, excluding measured DMA
  and retirement time). Adopt 16 tiles. Small damage still uses one tile.
- Rotating the combined current/previous damage, when it moves no more pixels
  than separate repair plus rotation, avoids an extra approximately 53 ms
  full-image repair on the first tab change after page entry. Distant small
  damage retains separate DMA repair. Pixel-model tests cover both cases.
- PPA transfer tiling was rejected: full-image rotation median 53.05 ms,
  1280×100 strips 59.92 ms, 128×128 tiles 55.99 ms and 32×32 tiles 119.09 ms
  (five repeats each in one image).
- Enabling the LVGL PPA draw unit with 128-byte draw-buffer alignment did not
  improve the overall page result: root/System full-transition medians were
  184.9/186.7 ms in that candidate. Software drawing remains the default.
  Different binaries also shift rendering costs; the tile decision above
  rests on a same-image comparison, not attribution of every inter-image delta.

Ten loaded handoff cycles ran four looped resident notes plus looping SD
browser audition. Fifty phase-end comparisons of every native front-buffer
pixel against the rotated landscape image returned zero mismatches. The local
focus/Edit/Done tour added 12 passing comparisons and three synthetic-touch
cycles added 15 (77 total). These comparisons run after timing capture and add
CPU work/cadence outside the measurement window. Sampled audio underrun/drop
counters stayed zero; temporary notes, bindings and samples were cleaned up.
This is a short playback screen, not concurrent sample loading or a soak.
Daisy was not flashed and its running image identity remains unestablished.
The existing 85.3713%/86.5040% callback-capacity findings remain open.

Small-update cost is explicit: ten root selection moves averaged 60.03 ms per
refresh; ten Display Edit/Done actions averaged 27.41 ms with 39,560 LVGL pixels
submitted. Display/MIDI idle windows submitted no pixels; System retained its
live status updates. Safe retirement adds latency even to tiny changes.
During the loaded verification run, minimum sampled internal free heap was
89,379 bytes, free PSRAM 25,858,004 bytes, largest free PSRAM block 25,690,112
bytes and UI-task stack margin 13,396 bytes. Synthetic-touch page construction
reported at least 8,776 bytes remaining on the separate LVGL task. The new
complete image costs approximately 1.66 MB more PSRAM than the legacy draw
buffers/scratch; largest-block measurements do not establish long-soak safety.

Image identities (app SHA-256):

- Handoff profiling: `f61e6feeae73a6e9e86103c3812ed14bdcf0cb52f37a4ba9655337ebf72b9ef5`.
- Legacy control: `9470d54f63f5e983d4a4250ee1eeb9736450217d36477055818e806c3c405069`.
- Same-image drawing tile comparison: `05450fb50bfe0c532b879d297e68d3ae2d341defb9f260449c18bbb9ca9fa7b5`.
- PPA transfer-size probe: `c02af82efc3027b087d53675ce43d4ff9a5b778e1c57820d189fc4abe51e31fb`.
- PPA draw-unit candidate: `2b3d957fd8f81000716385313dc65fe9be208b6aa5b02367d63a8bcdc5c032f2`.
- Normal profiling-off image: `cc887fe353a42c5ba4b02ccc8aab81ed77f4725952b09f1c3d21c7528f4c40b1`.

Local evidence (gitignored): `logs/scanout-final-{idle,loaded,local,touch}.json`,
`logs/scanout-legacy-{idle,loaded}.json`, matching phase/serial logs and loaded
`.audio.json` samples; `logs/scanout-tiles-*.json`, `scanout-probes.json`,
`scanout-ppa.json`, build/flash logs and saved binaries. All 484 ESP32 host tests
passed; both firmware builds and the shared/Daisy host suites also passed.
The normal image was flashed, `RENDER`/`SCANOUT` were confirmed unavailable,
and root/Display/MIDI/System 1280×800 snapshots were inspected
(`logs/scanout-normal-*.png`). Direct MIDI capture dropped serial data twice;
the continuous logger capture passed length/CRC verification. The board was
left at Main Menu. Physical scanout/latency, concurrent loading, broader-page coverage,
reboot/blank-wake and sustained memory/audio checks remain open in HV-018.

## Softkey-bar transition follow-up — 2026-09-25

Navigation now retains its fixed six-key bar while the screen lives. Page changes
replace key actions and metadata, and update only labels or looks that changed.
The real-LVGL host test confirms that a same-parent transition with identical
key appearance submits zero refreshes, changes to a label still redraw, and the
new action fires. The ESP32 image compiles. The matched device comparison below
supersedes the earlier host-only timing limitation. HV-018d/f/g remain open.

### Matched idle A/B/A — 2026-09-26

On the connected ESP32-P4, `scripts/bench_menu_render.py --cycles 10`
completed reuse/recreate/reuse runs in that order. Each image used the same
source and profiling configuration; the middle image disabled only the
same-parent early return in `SoftkeyBar::create()`. No values or audio workload
were changed. Median full transition and peak refresh times are milliseconds;
each cell is ten transitions.

| Transition | Reuse first: full / refresh | Recreate: full / refresh | Reuse repeat: full / refresh |
|---|---:|---:|---:|
| MIDI | 155.51 / 121.40 | 158.11 / 124.17 | 155.14 / 121.02 |
| System | 140.54 / 125.51 | 140.41 / 125.34 | 141.78 / 126.74 |
| Display | 123.34 / 107.54 | 123.89 / 108.20 | 125.08 / 109.24 |
| Root | 169.44 / 131.75 | 169.67 / 131.32 | 168.28 / 130.71 |
| Settings | 166.55 / 117.44 | 181.00 / 128.31 | 166.39 / 117.29 |

Settings entry saves about 14.5 ms end to end and 10.9 ms of refresh work in
this matched idle workload. Its median submitted pixels fall from 1,024,000
to 953,134. Root falls from 1,024,000 to 947,502 pixels, but its time does
not show a clear saving. Recreating the bar caused 20 full-screen refreshes
over the 50 phases; both reuse runs caused zero. The three runs' minimum free
internal heap was 89,275 bytes or higher, with at least 13,420 bytes of UI-task
stack margin. Full-page rotation still took roughly 53 ms, and all measured
full transitions remain above the 33 ms frame target.

Profiling app SHA-256: reuse `7eefd5918ca446e9c831e584fcf8ae896cbb05bc57b0dd935572822ce72ab259`;
recreate `395b537562de658bd01a896a8f35b5dc0f0fa7870038ba0ca8eac0928882ff1c`.
Raw, gitignored results are `logs/menu-softkey-20260926-{idle,recreate,reuse-repeat}.json`
and their per-phase logs. These are console-driven idle transitions and do not
establish loaded rendering, physical touch latency, tear-free scanout or audio
continuity. The validation work remains in HV-018.
The normal profiling-off ESP32 app was restored after the benchmark (SHA-256
`9cb3081d14ce8bc888cf965dda7ec60af132bd55319582e2e081c8ac20f40360`);
the console reported Main Menu and rejected `RENDER` as unknown.
