# Daisy callback performance log

**Current acceptance (2026-09-29):** the user accepts the combined 81.62% /
80.93% candidate for continuation. See [retained components and image identities](callback-optimization-notes.md).
This supersedes the historical rejection/restoration decisions below; original
measurements and open hardware checks remain unchanged.

**2026-10-13 benchmark correction:** that day's default `bench_stereo_channels.py`
fixture wrote pad triggers for keyboard Voices. Its live/arp-driven audio,
Pattern publication and file operations were measured, but the claimed
sequencer retrigger pressure was absent. Retain those timings with this scope
limitation; see the [fixture correction and new qualification](#fixture-correction-and-sequencer-driven-qualification).

This is the durable report for the recurring callback-headroom gate defined in
[`performance_monitoring.md`](performance_monitoring.md#callback-headroom-gate).
One row represents one scenario, captured in its own serial log, on the
persistent QSPI `-O2` image with DWT profiling enabled. Host timings and the
`-O0` SRAM debug image do not belong here, and the helper refuses them.

Record a run with `make perf-record`. The helper reads the firmware's
`profile_config:` line (core clock, sample rate, block size, storage layout,
optimization level) and every `audio_callback` profiling window in the
capture, computes utilization from the raw `DWT->CYCCNT` counts against the
budget `core_hz * block_size / sample_rate`, and classifies the worst observed
callback. **Hz/block**, **Core**, **Image**, **Budget cycles** and
**Stream underruns** are read from the capture, not typed in. A trailing `+`
in **Commit** means the measurement came from a dirty tree.

**Stream underruns** counts the SD-stream ring running dry
(`AudioEngine::CheckAndLogUnderruns()` episodes), which is a refill problem and
can happen under a comfortable callback. It is not a callback overrun. Zero is
required for the gate to pass, but the cycle columns are what the **Decision**
band is made from.

The log deliberately records whether callback-resident features remain. At
80% or above that answer changes the architectural decision: remaining work
activates the backend chip-upgrade path; a feature-complete build is still
blocked from release or further callback scope until its margin is resolved.

## Full-row edit burst — 2026-11-27

`scripts/bench_row_sync.py` on `f3050475+`, QSPI `-O2`, 480 MHz, 48 kHz /
48-frame blocks, profiling On / detail Off (the detail image no longer
links). A diagnostic screen, not a gate run: the default Pattern playing,
Pattern slots 1 and 2 launched alternately 40 times per phase. The burst
phase sends the Daisy console verb `SEQBURST 4 1` 0.2 s after each launch: a
Track mute op (enable) for all 16 Tracks, queued so one callback drains them
all. That is the worst case for the edit mirror: 16 whole-row copies at edit
time, then 16 row commits at the next step boundary.

| Phase | Windows | Worst callback (cycles) | Budget share | Window averages (cycles) |
|---|---:|---:|---:|---:|
| Playing, no edits | 6 | 23,355 | 4.87% | 12,688–12,705 |
| Launches only | 17 | 31,845 | 6.63% | 12,741–13,036 |
| Launch, then 16-Track burst | 17 | 136,608 | 28.46% | 12,759–13,008 |

Every burst window peaked at 130,420–136,608 cycles, so the full-row cost is
about 105,000 cycles (about 22% of the budget) in one callback. Averages do
not move. Normal UI use sends one edit per action, so 16 in one callback
needs a backed-up link queue; this figure is the upper bound. Stream
underruns 0.

**After the fix (same day, over `48e5e505+`):** a mute now commits only the
Track's enabled flag, and a clear zero-fills instead of copying. Same bench
and image settings:

| Phase | Windows | Worst callback (cycles) | Budget share |
|---|---:|---:|---:|
| Playing, no edits | 6 | 27,681 | 5.77% |
| Launches only | 17 | 32,354 | 6.74% |
| Launch, then 16-Track burst | 17 | 32,770 | 6.83% |

The burst now costs no more than the launch itself. Clear is covered by the
unit tests, not by this bench.

## Recording, arpeggiator and performance controls — 2026-09-21

User-authorized continuation over `90b7329+`, Stage A QSPI `-O2`, 480 MHz,
48 kHz / 48-frame blocks, ordinary DWT profiling. The workload retains both
oscillators, ladder filters, eight modulation routes, live locks, streaming,
live filter edits and a Pattern save/load cycle. These short diagnostic screens
retain the earlier UPGRADE finding; they are not ten-minute or one-hour gates.

| Scenario | Windows / callbacks | Weighted mean cycles | Peak cycles / block budget |
|---|---:|---:|---:|
| Eight Mono, new image with recorder/arp idle | 15 / 82,098 | 217,648.91 | 414,625 / 86.3802% |
| Eight Mono, internal-mix recording + arp | 16 / 80,016 | 223,327.88 | 415,219 / 86.5040% |
| Four stereo, codec-input recording + arp | 16 / 80,020 | 169,624.16 | 333,460 / 69.4708% |

The internal take contains exactly 960,000 frames (20 seconds), peak 9,299,
zero clipped frames and no capture error. Capture runs during the first
20 seconds; the take remains Ready until discard before the 60-second Pattern
file cycle. The complete 80-second run includes both capture and idle periods,
so its mean is not a capture-only cost. Arp runs on Track 1 with a latched
C/E/G chord. All three screens report zero sampled stream underruns and console
drops and complete one Pattern save/load cycle. They do not test saving the
captured WAV under the same workload. A 90-second take was first correctly
refused for insufficient RAM with the large resident source already loaded.

Evidence: `logs/stereo-0-ladder-20260921-180958.{json,log}` and
`logs/stereo-0-ladder-20260921-181708.{json,log}`, and
`logs/stereo-4-ladder-20260921-181931.{json,log}`. The codec take also contains
960,000 frames without capture error; peak 9 is background input, not a
verified external test signal. Daisy profiling SHA256:
`2cd6a37516046f6c1ac61e5ae555001b9cdc443dad0ff56168323d50c8772c62`.
The earlier 85.3713% result is retained below; workload variance and changed
features prevent interpreting these screens as a general speed comparison.
Final firmware restores profiling off. See HV-030–HV-032 for functional and
physical acceptance, and HV-001/HV-025 for the unresolved SD write/recovery fault.

## Expanded modulation and live locks — 2026-09-21

Short diagnostic screens on Stage A QSPI `-O2`, 480 MHz, 48 kHz/48 frames;
the callback budget is 480,000 cycles. All runs use sixteen Tracks with four
layers per trigger, the unchanged eight-render-channel admission budget, two
oscillators, three envelopes, both per-voice LFOs, eight matrix routes, ladder
filters, four locks per enabled step, 512-frame loops with 20 ms crossfade,
streamed audition and live edits. Extended routes add moving wheel/pressure
mix offsets and both LFO-rate destinations. Motion capture records cutoff on
Track 1 through `MSG_CONTROL_CHANGE`.

| Screen | Windows / callbacks | Weighted mean cycles | Peak cycles / utilization |
|---|---:|---:|---:|
| Four stereo voices, original routes | 8 / 40,009 | 201,926.98 | 330,714 / 68.8988% |
| Four stereo, extended routes + MIDI expression | 8 / 40,012 | 201,744.26 | 320,612 / 66.7942% |
| Above + live locks, full Pattern publication | 8 / 40,013 | 203,257.46 | 358,532 / 74.6942% |
| Above + touched-lock publication | 8 / 40,008 | 207,327.59 | 321,997 / 67.0827% |
| **Eight Mono voices, extended routes + live locks + file cycle** | **16 / 80,046** | **302,295.66** | **409,782 / 85.3713%** |

The lock change publishes only four-slot records for touched steps at the
existing safe boundary. The matched short screen has a lower observed peak,
but the higher mean and single-run variance do not establish a general speed
improvement. **The eight-Mono result is UPGRADE**, because sampling/recording
and arpeggiator callback work remained at that measurement. The user subsequently
authorized that continuation with all capacity gates retained; continue the
[activated migration plan](rt1170-migration.md) or measured capacity remediation.
No phase/release gate is closed. These 40/80-second captures are shorter than
the ten-minute measurement gate and one-hour acceptance soak.

All runs reported zero sampled stream underruns and console RX drops. The
Mono run completed one Pattern save/load cycle; the four shorter screens did
not reach the first file cycle. The bench script's `passed` result covers its
functional assertions, **not** the DWT capacity decision.

Evidence stems under `logs/` (each has `.json` and `.log`), in table order:
`stereo-4-ladder-20260921-111505`, `stereo-4-ladder-20260921-111828`,
`stereo-4-ladder-20260921-112301`, `stereo-4-ladder-20260921-112911`,
`stereo-0-ladder-20260921-113202`. Source: `90b7329+`.
Profile image SHA256, first two rows:
`6c1fefd377ee3986264a690ff3bd0820a834ff3f706f7a5a6a41c045f4fc9598`;
full-copy row:
`87fceb020c0eb7a1b20aaf5e356dfa2c659ae07f31ddfab3980be457f28b0569`;
last two rows:
`1da8f16001f04a5e578f3ba32acec67b8d16aef2a6518aff22d333981af442c4`.

## Melodic chord pressure — 2026-09-20

The first melodic screen requested **32 simultaneous notes** (eight Tracks ×
four lanes) against the unchanged eight-channel budget. Both oscillators,
ladder filters, modulation, locks, repeated MIDI fan-out, SD audition, live
filter edits and one Pattern save/load remained active. Admission materializes
only surviving whole notes; this was an overload workload, not a claim of
32-voice capacity.

The 80.45 s capture contains 16 complete windows / 80,016 callbacks. DWT average
was **43.8639%** and maximum **454,226 cycles / 94.6304%** of the 480,000-cycle
budget. This is above the continuation threshold. Sampled stream underruns and
console RX drops were zero; no live-note queue-full warning appeared. Two
logged UART TX-queue pressure warnings are distinct from MIDI admission loss.

Evidence: `logs/stereo-0-ladder-20260920-175338.log/.json`, source `99f3ca1+`,
Daisy QSPI `-O2` profiling image
`1b3e430c43f78c288807333e49ecd1c0ea9a818ec752d4be19dd95a346519442`,
ESP32 `8f76bc763cc9ef2ce3992262ea92e99f519b207c8e7b414594364f53af5468d8`.
This short screen cannot enter the accepted-run table or pass the ten-minute
gate. Capacity remediation remains open per the user's explicit allowance to
document the limit and complete the functional sequencing work.

The normal full-channel melodic screen used **two Tracks × four notes**, with
the same sound/stream/edit/file load and 68 MIDI note-ons. In 80.61 s it
captured 16 windows / 80,074 callbacks: average **211,793.20 cycles / 44.1236%**,
maximum **364,600 cycles / 75.9583%**. Sampled stream underruns and console RX
drops stayed zero; no live-note admission warning appeared. Two UART TX-pressure
warning lines were logged during this run as well. Evidence:
`logs/stereo-0-ladder-20260920-175655.log/.json`, same images as above.

The eight-note case has more headroom than the 32-note overload, but **neither
passes the current continuation threshold**. These pitched chord workloads
are not matched speed comparisons with the previous unison/Mono-fallback
screens. Keep final-image extended capacity, physical MIDI latency and audible
quality checks open; the functional implementation does not certify capacity.

**Final-source recheck:** after half-step capture, recording feedback and stale
capture hardening, the same eight-note screen ran 80.49 s / 16 windows /
80,125 callbacks. Average was **211,939.62 cycles / 44.1541%**; maximum was
**370,415 cycles / 77.1698%**. There were 68 MIDI note-ons and one Pattern
cycle, zero sampled stream underruns/console RX drops, no live-note admission
warning, and two UART TX-pressure warning lines. The gate tool correctly
rejects this sub-600-second capture; it is not entered in the accepted table.

Evidence: `logs/stereo-0-ladder-20260920-183227.log/.json` and
`logs/melodic-final-pressure-summary.json`, source `99f3ca1+`.
Daisy QSPI `-O2` profile SHA256
`a462346519a7783734f854f63e1dbc1b18ccdfa6445bf96a33f128e926a99730`;
normal ESP32 `0b71e8aae8037f214ec785c20ebcc65a6b3d5d3e0ea6cc8ab2a45659f636027b`.
Capacity remains deferred. This recheck does not establish a speed improvement
or erase the earlier 32-note overload result.

## Saved policy and Mono held-key fallback — 2026-09-20

Short diagnostic screen, **not** the ten-minute/one-hour acceptance gate:
16 Tracks × four Mono-output layers with both oscillators, ladder, modulation,
locks, sequencer, streaming, filter edits and one Pattern save/load. All sound
policies use Mono play mode. One MIDI key stays held while two later pitches
are pressed and released each pass, exercising fallback independently of
sequencer steals. There were 131 injected note-ons in 81.14 s.

DWT: 16 complete windows / 80,018 callbacks, average 175,238.73 cycles
(**36.5081%**), maximum 333,800 cycles (**69.5417%** of 480,000).
Zero queue-full refusals, stream underruns or sampled console RX drops.
This is close to the continuation threshold; keep extended and physical MIDI /
audible-transition checks open. It is a different release workload from the
prior note-on-only Poly screen, not a matched performance improvement claim.

Persistent QSPI `-O2`, profiling on, detail/RTT off; source `c3c0d04+`.
Daisy SHA256 `206c5fb93aef9a9d6efae7809d8a4ccc2f9f58d7514d029b05e985a6638310ad`;
ESP32 `09c527f75ba21eef9ce24b03a5372e47418724cba99bccbd636e50c76577c936`.
Capture: `logs/stereo-0-ladder-20260920-170323.log/.json`.

The matched **Poly note-on-only** screen on the same image completed 80.09 s,
68 note-ons and one Pattern cycle: 16 windows / 80,021 callbacks, average
173,349.59 cycles (**36.1145%**), maximum 318,478 cycles (**66.3496%**), zero
queue-full refusals, stream underruns or sampled console RX drops. Capture:
`logs/stereo-0-ladder-20260920-170706.log/.json`. The earlier compact-queue image
screen was 34.8683% average / 62.1127% peak; this is not a claimed speedup.
Both new screens remain short diagnostics with limited residual headroom.

## Compact live-note admission — 2026-09-20

The foreground now queues one input press with a captured Track mask, rather
than four full layer records for each of sixteen destinations. The callback
selects from its immutable prepared map and uses survivor-only batch admission.
Live source/pitch FIFO serials separate key release from render-slot lifetime.
The work limit is 32 routed admissions / 32 input events per callback; overflow
release watermarks cover requests still queued behind that bound.

Matched 80.024-second DWT screen, 68 MIDI fan-out injections and one Pattern
save/load, on QSPI `-O2`, profiling On/detail Off/RTT Off:

| Candidate | Average | Maximum | Queue refusals | Stream underruns |
|---|---:|---:|---:|---:|
| Prior layered queue | 35.4688% | 65.0469% | 540 | 0 |
| Compact live queue | 34.8683% | 62.1127% | 0 | 0 |

New raw maximum: 298,141 / 480,000 cycles; average 167,368 cycles. Image built
from `1f096b7+`, Daisy SHA256
`8b086712b17e5ccb7c6d8cc0ebee400e7ec88272780057922de4855e20bd103c`;
frontend remains `82fbc61818891bfaf1885f52213e6a67d09c277f3c7a8a21761a0bcb16b38a1a`.
Evidence: `logs/stereo-0-ladder-20260920-162813.log` / `.json`. Both runs use
16 four-layer Mono Tracks, eight rendered channels, dual oscillators, ladder,
modulation, locks, sequencer, streaming and live edits. This fixes the reproduced
queue-pressure case; it is a short screen, not physical MIDI or the final
ten-minute/one-hour acceptance. The earlier captures and failures remain below.

## Same-frame admission batching — 2026-09-20

The 16-Track/four-layer deadline failure below exposed work for notes stolen
before rendering: 64 full parameter resolutions, lock applications and DSP
starts for eight surviving channels. The callback now selects compact prepared
zone indices, replays whole-note admission/choke decisions in order, and
materializes only surviving layers. Batches stop at each sample-offset boundary.
Rejected notes remain side-effect-free; superseded admissions still advance
note identities, ages and random seeds exactly as the sequential path does.

Persistent QSPI `-O2`, profiling On/detail Off/RTT Off candidate SHA256:
`ac4f254f5d2b1b3570ab37da041701a36cac47a9d79b11fde7ece401002cb736`.
Built from `dbd1ebf+` before the storage commit; frontend remains
`82fbc61818891bfaf1885f52213e6a67d09c277f3c7a8a21761a0bcb16b38a1a`.
The same 16-Track/four-layer Mono preset, both oscillators, full ladder,
modulation, four locks, live edits and stereo audition produced:

| Capture | DWT duration | Average | Maximum | Pattern cycles | Stream underruns |
|---|---:|---:|---:|---:|---:|
| Initial screen | 40.01 s | 35.57% | 58.0788% | 0 | 0 |
| Extended pressure | 605.86 s | 35.35% | 66.0025% | 10 | 0 |

The extended maximum is 316,812 / 480,000 cycles. The boot/setup-inclusive
capture peaks at 320,827 cycles (66.8390%). The previous image exceeded
100% in the same pressure preset (114.5108% playback / 118.0392% with setup).
This closes that reproduced deadline failure for the tested preset; it does
not clear the earlier 74.5896% mixed-channel transition or the complete phase
gate. Preserve the original failure and repeat the full mixed-channel soak
on the final image. Broader live-MIDI coincidence, physical MIDI latency,
listening and saved polyphony controls remain separate checks.

Evidence: `logs/stereo-0-ladder-20260920-144239.log` / `.json`,
`logs/stereo-0-ladder-20260920-144554.log` / `.json`, and
`logs/capacity-batch-pressure-full.log`. All sampled console RX-drop counts
were zero. Host validation: 779 Daisy tests, including sequential-versus-batch
state/audio comparisons across 1,600 notes and scheduler offset checks;
22 targeted address/undefined-behavior sanitizer cases pass. These checks do
not substitute for listening or a one-hour final-image soak.

**Combined MIDI screen:** an 80.024-second run on the same image added 68
foreground MIDI-channel injections fanning out to all 16 four-layer Tracks,
plus one Pattern save/load. Average was 35.4688%, peak 312,225 cycles
(65.0469%), and stream underruns/console RX drops remained zero. However,
`logs/stereo-0-ladder-20260920-145821.log` / `.json` contains **540 whole-note
queue refusals**. The bounded queue protects callback time by refusing complete
notes; this is not evidence that all routed MIDI notes sound. Keep admission
pressure in the held-key/routing work and distinguish it from console RX drops.
This short screen is not a ten-minute gate row or a physical MIDI test.

**Rapid mixed-channel transitions:** the same batching image then rotated
through all five full-budget stereo/Mono mixes every ten seconds, with both
oscillators, ladder, modulation, locks, streaming, live edits and ten Pattern
save/load cycles. The 121 DWT windows span 605.2 seconds: average 145,494 cycles
(30.3113%), maximum 287,832 (59.9650%), zero stream underruns and sampled console
RX drops. Evidence: `logs/stereo-0-ladder-20260920-150155.log` / `.json`.
This targeted repeat did not reproduce the earlier 74.5896% transition peak;
it does not replace the one-hour soak on the final image.

## Full-channel soak and transition peak — 2026-09-20

The recovery image completed 3,667.23 seconds of the mixed workload and 61
Pattern save/load cycles, with zero stream underruns and sampled console RX
drops. Both oscillators, full-drive ladder, three envelopes, two sine LFOs,
eight modulation routes, four locks per hit, sequencing, stereo SD audition
and live filter edits were active. All five channel mixes ran for more than
ten minutes, followed by a return to eight Mono voices. Source: `dbd1ebf+`;
Daisy profiling/detail-Off/RTT-Off SHA256
`bbb29c9e2ef70a4708829871344ce5076c777f6c7a568b0670cd0d58146495ac`;
ESP32 SHA256
`82fbc61818891bfaf1885f52213e6a67d09c277f3c7a8a21761a0bcb16b38a1a`.

| Segment | DWT duration | Average callback | Maximum callback |
|---|---:|---:|---:|
| Eight Mono | 610.19 s | 35.31% | 65.56% |
| One stereo + six Mono | 610.19 s | 32.84% | 59.50% |
| Two stereo + four Mono | 610.20 s | 30.37% | 56.38% |
| Three stereo + two Mono | 610.19 s | 27.86% | 51.18% |
| Four stereo | 610.18 s | 25.36% | 49.18% |
| Return to eight Mono | 610.19 s | 35.27% | 64.85% |
| Final switch to one stereo, with Pattern reload | 5.00 s | 33.30% | **74.59%** |

The final requested seconds crossed another mix boundary at 3,660 seconds,
coinciding with the 61st file cycle. This last window contains the overall
maximum of **358,030 cycles / 480,000 (74.5896%, REVIEW)**. Across all 733
windows / 3,666.13 seconds, weighted average was 149,634 cycles (31.1738%).
The workflow passed; the callback capacity gate did not. Keep the final window
in the result rather than trimming the run to its lower steady peaks. The
ordinary event/render window maxima do not identify coincident stage costs.

Evidence: `logs/stereo-0-ladder-20260920-043125.log` / `.json`, per-segment
`-mix0.log` through `-mix6.log`, `logs/capacity-all-mixes-full.log` and
`logs/capacity-all-mixes-esp32.log`. Segment boundaries include transition
windows and are not isolated optimization comparisons. The boot/setup-inclusive
maximum is also 74.5896%. The last periodic Daisy UART health record has zero
CRC, sync, sequence drop and RX-overflow counts; 7,558 TX-full rejections are
reported separately.
The captured frontend log has no hardware FIFO-overflow report. This run does
not establish physical MIDI timing, interrupt-entry latency, panel behavior or
listening acceptance, and it is not a clean-commit repeat.

**Detailed follow-up:** A separate instrumented image
`b07430d430c4cb72a5f06ea664af077c4ec7ee6737bf69e19c7e60fbd9eb0880`
repeated mix changes every ten seconds for 187.83 seconds: 18 transitions,
three Pattern cycles and zero stream underruns/console RX drops. It did not
reproduce the original high window. Its boot/setup-inclusive maximum was
316,431 cycles (65.9231%), comprising 141,714 render, 49,151 sequencer-trigger,
24,634 sequencer-command, 23,268 modulation, 22,569 resolve, 15,420 tick,
10,474 lock, 5,923 control and 331 queue cycles, plus unclassified callback
work. Voice initialization is nested inside trigger cost (35,213 cycles for
eight starts), not another additive stage. These measurements identify costs
in that diagnostic peak, not the cause of the original 74.5896% event.
No speculative audio change or raised threshold was accepted. Detailed
instrumentation is excluded from gate rows; the original REVIEW still applies.
Evidence: `logs/stereo-0-ladder-20260920-053920.log` / `.json` and
`logs/capacity-transition-detail-full.log`.

### Layered and repeated-note runs

The ordinary recovery image then completed both full ten-minute layer runs.
Each used the same DSP/streaming/live-edit workload and ten Pattern save/load
cycles, with four overlapping zones per note and both oscillators. Repeated
MIDI-channel notes were injected through the Daisy console's real foreground
routing/queue path alongside the sequencer. These are not physical DIN/USB
input or latency tests.

| Scenario | DWT duration | MIDI injections | Average | Workload peak | Setup-inclusive peak |
|---|---:|---:|---:|---:|---:|
| Two four-layer Mono notes, eight channels | 605.2 s | 504 | 35.22% | 57.1544% | 59.9229% |
| One four-layer stereo note, eight channels | 605.5 s | 505 | 25.24% | 43.4917% | 50.3442% |

Both runs maintained the expected voice counts, active streaming, zero stream
underruns and zero sampled console RX drops. They pass their workload timing
checks, but do not supersede the higher transition result above. Captures:
`logs/stereo-0-ladder-20260920-054503.log` / `.json`,
`logs/stereo-4-ladder-20260920-055612.log` / `.json`, and
`logs/capacity-layer-{mono,stereo}-full.log` for setup/cleanup boundaries.
A preceding 40-second Mono screen (`20260920-053626`) passed; the first
attempt (`20260920-053442`) stopped on a harness-only zero-based MIDI-channel
argument before any injected burst, and is excluded from acceptance.

### Simultaneous Track pressure — deadline failure

The supported 16-Track/four-layer sequencer case keeps only eight Mono render
channels active, but resolves and starts **64 layers at each simultaneous hit**.
With the same DSP/streaming/live-edit load, its 30.078 seconds of ordinary DWT
windows averaged 35.7736% and peaked at **549,652 cycles (114.5108%)**. The
setup-inclusive maximum was **566,588 cycles (118.0392%)**. The workflow retained
eight voices, active streaming and zero stream underruns/console RX drops.
Those counters therefore do not detect this callback deadline violation.
The screen was short and had no Pattern file cycle; it is failure evidence,
not a ten-minute acceptance row. Source/image identities are unchanged from
the ordinary recovery image above. Capture:
`logs/stereo-0-ladder-20260920-060830.log` / `.json` and
`logs/capacity-track-pressure-full.log`.

The separate detailed image repeated this case for 15 seconds. Its largest
setup/workload callback was 603,154 cycles, with **16 resolves and triggers,
64 voice starts**, and these disjoint costs: trigger 170,702; render 141,753;
resolve 124,266; locks 53,193; modulation 23,369; sequencer commands 22,168;
tick 17,979; controls 6,105; queue 290. Voice-start cost (135,477 cycles) is
nested in trigger cost. This shows substantial work initializing layers that
are stolen before the block renders. Avoiding initialization alone does not
remove the resolution and lock costs; a bounded admission/resolution design
must preserve whole-note, choke and sample-offset semantics. No such behavior
change was made in this validation pass. The callback gate is **blocked**, and
the guide's backend-upgrade planning condition is active while callback
features remain. Evidence:
`logs/stereo-0-ladder-20260920-061211.log` / `.json` and
`logs/capacity-pressure-detail-full.log`. Detailed percentages are diagnostic
only and are not substituted for the ordinary-image failure above.

Normal profiling-Off/detail-Off/RTT-Off firmware was restored afterward
(Daisy SHA256 `45fed7701b849639d4d911a5f13fef7ef997b2d8b6e83b3fe600087ae39d0660`).
The normal-image functional regressions and idle-state smoke check pass as
recorded at [HV-022](hardware-validation.md#hv-022--peer-restart-and-browse-delivery).
Those functional passes do not close the callback capacity failure.

## Mixed-channel sequencer/sampler validation — 2026-09-20

The unchanged scheduler-placement Daisy image (`f6c8a1957f89e08a590d989462aac553dd8cfd3a559914ba532068b8bb3c04fa`)
completed the full two-stereo/four-Mono workload at the eight-channel budget:
two oscillators, full-drive ladder, modulation, four locks per hit, sequencing,
streaming, live filter edits and ten Pattern save/load cycles. Frontend image
`78c63611b1f5425d41639b0211d5969b83eb25925655e1fc54ffe4ebd6dfbffe`
includes complete-line console replies. No audio code changed in this pass.

Capture `logs/stereo-2-ladder-20260920-031805.log` / `.json` contains 121 DWT
windows spanning 605.3 s; the workload completed in 606.44 s. Weighted callback
average is 144,912 cycles (30.2%), maximum 268,865 (56.0135%, COMFORTABLE),
with zero stream underruns and sampled console RX drops. The complete boot/setup
and workload capture (`logs/seq-sampler-mixed-full.log`) peaks at 272,900 cycles
(56.85%). This is another workload, not an optimization comparison against the
eight-Mono trial. The normal profiling-off image was restored afterward.

An earlier setup failed before playback: following a Daisy-only reflash,
the frontend browser stayed empty although the card mounted successfully.
The combined UART overflow counter increased; restarting the frontend restored
browsing. Follow-up inspection found rejected TX enqueues and an explicitly
dropped root browse response, not evidence of Daisy RX overflow. Preserve
`logs/seq-sampler-mixed-run.log`, `logs/seq-sampler-mixed-boot.log` and the failed
`logs/stereo-2-ladder-20260920-031623.json`; this is a separate peer-restart gate.
The successful retry is `logs/seq-sampler-mixed-retry.log`. Clean-commit repeat,
other channel mixes, layered/repeated-note burst timing, interrupt latency,
listening and the one-hour soak remain open.

## Sequencer placement trial — 2026-09-19

The Phase 2 callback checkpoint now has a placement-only candidate: named ITCM
sections on scheduler Start/Process/AppendRange/ComputeTriggerTick and transport
ApplyTransport/Tick. Pattern/event data, ordering and arithmetic are unchanged.
The linker places the emitted hot entry points in ITCM; some small annotated
helpers inline into their callers. Standard-library sorting helpers remain in
QSPI. ITCM use grows from 28,792 to 35,680 of 65,536 bytes; the QSPI image grows
by 40 bytes. Both images keep `-O2`, profiling On, detail Off and RTT Off.
The profiler object is byte-identical (SHA256
`9fb4c0a44933f739f13ff9a478f8d92fcb7cee32b17e793a15b3a895130d282b`).

Fresh control: source `dbd1ebf+`, Daisy SHA256
`d92696779f82dd17d855f6e2ef7e84ff6803e1b609a7b249789b376e77578609`;
frontend SHA256
`2c1f693d3a0dfdbd369b36e74cedc06ee22c4b55c0d1e9d3e574a742ba5a5403`,
using its committed native-USB console. Capture
`logs/stereo-0-ladder-20260919-044706.log` / `.json`: 605.2 seconds / 121 DWT
windows, ten Pattern file cycles, average 176,232 (36.7%) and peak 341,506
(71.1471%, REVIEW), zero stream underruns and console RX drops. Setup peaked
at 350,309 cycles (72.9810%); retained in `logs/seq-control-boot.log`.

Candidate SHA256:
`f6c8a1957f89e08a590d989462aac553dd8cfd3a559914ba532068b8bb3c04fa`.
The candidate captured 605.2 seconds / 121 DWT windows: average 168,675 cycles
(35.1406%), maximum 310,836 (64.7575%), with zero observed stream underruns or
console RX drops. Setup peaked at 316,762 (65.9921%). Nine Pattern cycles were
fully confirmed; in cycle ten the saved/loaded Pattern restarted and Back
navigation executed, but console ACK 940623 never arrived. The harness
therefore records **failed**, with its exception preserved; this is valid
callback timing evidence, not a passing complete workflow. Evidence:
`logs/stereo-0-ladder-20260919-045956.log` / `.json`, `logs/seq-itcm-run.log`,
`logs/seq-itcm-boot.log`, and the corresponding section of `logs/esp32.log`.

An unchanged-control return check flashed the original binary directly, after
verifying its SHA256 (no rebuild against the annotated headers). Its 185.1
seconds / 37 windows and three Pattern cycles passed with zero underruns or
console RX drops: mean 176,289 (36.7269%), maximum 339,485 (70.7260%), setup
353,279 (73.5998%). Evidence:
`logs/stereo-0-ladder-20260919-051348.log` / `.json` and
`logs/seq-control-repeat-boot.log`. This shorter repeat characterizes variance;
it is not another ten-minute gate row. The first 37 windows of control /
candidate / returned control averaged 176,322 / 168,604 / 176,289 cycles,
with maxima 341,506 / 305,276 / 339,485 respectively. Average cost returned to the control
level, and the control peak spread is much smaller than the candidate's gain.

Retain the placement: against the full control, average work fell 4.29% and
observed workload peak fell 30,670 cycles (63.90 µs, 6.39 percentage points).
This is a measured result for this fixture, not a worst-case execution proof.
This dirty-tree trial does not close a phase gate; clean-commit repeat, a fully
acknowledged workflow, other channel mixes, burst/latency checks and the
one-hour soak remain required.

## Callback and note-group iteration — 2026-09-18

The replacement-card eight-Mono workload first measured 336,019 cycles
(70.0040%, REVIEW). Reusing LFO configuration alone did not clear the gate:
`logs/stereo-0-ladder-20260919-030633.log` spans 610.4 s / 122 windows,
ten Pattern save/load cycles, zero underruns, average 178,111 and maximum
339,743 cycles (70.7798%, REVIEW). The image is SHA256
`ff8d8c2e5d597c2a4406027fa6d24ff88fac55d1b77b9dc8820203ba95b7024d`.
Do not claim a standalone LFO-cache performance win from this result.

Two subsequent short screens exercised whole-note admission plus an immutable
startup pitch-ratio table. They were deliberately interrupted after exceeding
the threshold; neither is a ten-minute gate result:

| Candidate | Windows | Pattern file cycles | Peak cycles | Load | Capture |
|---|---:|---:|---:|---:|---|
| Group planner in QSPI | 38 | 3 | 354709 | 73.8977% | `logs/stereo-0-ladder-20260919-031905.log` |
| Group planner in ITCM | 38 | 3 | 339174 | 70.6613% | `logs/stereo-0-ladder-20260919-032606.log` |

Both sampled zero stream underruns and dropped console bytes. QSPI candidate
SHA256: `d86a89be2a289118e72561879b9753c9bd64575ae12329909726128e04b97f27`;
ITCM candidate: `8fc82d30d72cd9d6881b01573cf21901e0f0b49a7e8c42359447a76ad115c769`.
Only planner placement changed between those two images. The earlier LFO-only
and group images differ in both admission and pitch preparation; that comparison
does not isolate either change's cost. JSON metadata retains exact image hashes,
workload state and the interrupted-run status.

Setup windows before the benchmark's steady-workload capture also exposed
higher startup peaks (359,985 / 367,132 / 352,043 cycles respectively). They are
not silently discarded as evidence: the full serial log is
`logs/callback-cache-daisy.log`, with separate boots for these images. The
follow-up placement run must inspect setup as well as the recorded workload.

The completed candidate (pitch table, whole-note admission with prospective
choke priority, planner and filter preparation in ITCM) measured **174,512
average cycles (36.4%) and 338,778 maximum (70.5787%)**, across 610.5 seconds /
122 windows and ten Pattern save/load cycles. No stream underruns or console
RX drops were observed. Setup peaked separately at 348,202 cycles (72.5421%).
The unchanged policy classifies this **REVIEW**; there is no demonstrated net
peak improvement against the pre-group baseline. Evidence:
`logs/stereo-0-ladder-20260919-033711.log` / `.json`;
Daisy SHA256 `386259b62c24a2dd338e441026be99b939b739fd3729fe1655fb830a29eb0e5c`.

### Correlated peak attribution (diagnostic image)

The separate `WAVEX_PROFILE_CALLBACK_DETAIL=ON` image, SHA256
`c65fe60a19cbb3d36d8a88b6d46bfe22d47502ddbdc01504fe0187d0a454a716`,
completed 189.1 seconds and three Pattern save/load cycles with no observed
stream underruns or console RX drops. This is diagnostic evidence, **not** a
600-second acceptance row. Capture:
`logs/stereo-0-ladder-20260919-035249.log` / `.json`; setup-inclusive boot:
`logs/callback-detail-boot.log`; correlated records:
`logs/callback-detail-peaks.json`.

Each column below describes one complete callback; unlike independent zone
maxima, the costs are known to coincide. Both blocks resolved and triggered
eight notes. The setup peak was block 92,329 / detail window 19; the captured
workload peak was block 228,235 / window 46, after a Pattern reload/restart.

| Disjoint stage | Setup peak cycles | Workload peak cycles |
|---|---:|---:|
| Note queue | 321 | 308 |
| Live controls | 5,628 | 4,897 |
| Sequencer commands/readback | 32,464 | 32,260 |
| Sequencer tick/exchange/telemetry | 42,401 | 41,890 |
| Zone resolution (8 hits) | 21,217 | 22,648 |
| Parameter locks (8 hits) | 10,790 | 10,131 |
| Group admission/voice start (8 hits) | 47,408 | 38,532 |
| Modulation | 22,475 | 19,921 |
| Rendering | 141,712 | 138,184 |
| Unmarked work / instrumentation | 27,602 | 27,599 |
| **Measured detail total** | **352,018 (733.37 µs)** | **336,370 (700.77 µs)** |

Within group triggering, `voice_start` accounted for 33,945 / 17,517 cycles
respectively. Its filter initialization cost was 16,177 / 2,592; source setup
7,583 / 6,629; envelopes 2,984 / 2,984; LFO setup 4,408 / 2,512. These are nested
costs, not extra time to add to the table. The detail total excludes peak
selection/publication and the outer profiler epilogue; instrumentation itself
perturbs timing. It does not measure interrupt-entry latency.

The next measured candidates are sequencer start/step preparation and placement:
the linked image leaves `SequencerTransport::Tick`, `SequencerScheduler::Process`
and sorting helpers in QSPI. The command path includes Pattern commit/copy on
Play; finer timing is needed before attributing all command cost to that copy.
Rendering remains the largest individual stage, but the peak combines it with
sequencer work and eight new notes. Keep `-O2`; the earlier global `-O3` trial
in this log increased average cost. Selective ITCM/inlining and then LTO deserve
controlled trials; neither an LTO gain nor a new compiler-flag gain is claimed.

### LUT candidates — 2026-09-19

The remaining repeated library powers are `ModScaleCache::Scale` (four
exponential destination mappings when their inputs change) and cutoff/pitch
parameter locks. Static note/root ratios, fades and CMSIS sine are already
lookup-based; the modulation curves themselves are quadratic/smoothstep math.
A 257-entry one-octave `2^x` table plus integer-octave scaling needs 1,028 bytes.
A float32 arithmetic simulation over 1,048,577 evenly spaced exponents from
-32 to +32 observed maximum relative error 1.02217e-6, equivalent to
0.00177 cents. This is a sampled numerical result, not an exhaustive bound,
on-device timing, audio-quality evidence or an adopted implementation.
CMSIS `arm_linear_interp_f32` provides the interpolation kernel already vendored
with libDaisy. Table initialization/placement and finite/range behavior still
need an explicit implementation and validation.

Before adding a custom table, benchmark `std::exp2(power)` against the current
`std::pow(2.f, power)`. Inspection of this ARM toolchain's hard-float libm
(`libm_a-sf_exp2.o`) shows a 32-entry `__exp2f_data` lookup, polynomial arithmetic
and hardware double-precision FMA. Its text is 208 bytes versus 840 for `powf`;
code size is not a cycle measurement. This existing implementation is the
preferred first trial under the library-first rule, with cache behavior,
numerical differences and actual DWT cost checked before adoption.

High-cutoff `TanPi` falls back to `tanf` above 12 kHz at 48 kHz; below that it
already uses a polynomial. The ladder's per-sample saturation is a rational
approximation with a divide, not a `tanhf` call. Tables for those operations
need filter response, high-resonance stability and listening tests; neither
should be bundled into the scheduler placement experiment.

## Stereo channel verification — 2026-09-16

The Daisy profiling image was built from clean tracked firmware at
`8714ad010cd297b9154233ef7e983cf2af9f0fb3`, persistent QSPI `-O2`, 480 MHz,
48 kHz and 48-sample blocks. Its SHA256 is
`8665204064c8ec5ccdf975f496a07cc49e5d47856fdbb3a20e63957308283f90`.
The reporting helper adds `+` because verification files and the frontend
console fix were being edited during evaluation; the captured Daisy audio
image was unchanged.

`scripts/bench_stereo_channels.py` drives the default eight-channel budget.
Each voice has two oscillators using the same resident stereo PCM, Oscillator
2 detuned +17 cents, the 24 dB Ladder filter at full drive, three envelopes,
two 20 Hz sine LFOs and eight modulation routes. The 120 BPM sequencer plays
all active Tracks every other step, with cutoff/resonance/pan/pitch locks.
A stereo SD audition runs concurrently; live filter edits continue and each
minute a new Pattern copy is saved and reloaded before playback restarts.
The source is `/03 Lips of Ashes.wav` (44.1 kHz, PCM16 stereo), with a resident
loop from ten to eleven seconds. Metadata JSON records exact configuration,
file cycles and sampled board state next to each log.

These are capacity measurements of the new stereo renderer, not a matched
before/after comparison against the earlier mono renderer. The two maps share
one PCM and do not reproduce the older sixteen-zone/per-pad workload. They do
not close the full phase gate or establish analog output quality.

| Voices | Duration | Average cycles | Peak cycles | Peak load | Stream underruns | Decision | Capture |
|---|---:|---:|---:|---:|---:|---|---|
| 8 Mono | 605.2 s | 176656 | 319229 | 66.5060% | 0 | STAY | `logs/stereo-0-ladder-20260916-051033.log` |
| 4 stereo | 605.2 s | 126070 | 241636 | 50.3408% | 0 | COMFORTABLE | `logs/stereo-4-ladder-20260916-054217.log` |
| 2 stereo + 4 Mono | 605.3 s | 151756 | 276542 | 57.6129% | 0 | COMFORTABLE | `logs/stereo-2-ladder-20260916-055718.log` |

All three accepted captures contain 121 profiling windows, ten successful
Pattern save/load cycles, zero stream underruns and zero sampled console
dropped bytes. The worst measured peak is 66.5060% (STAY).

The earlier four-stereo attempt,
`logs/stereo-4-ladder-20260916-053748.log`, stopped at approximately two
minutes when the harness requested Load before Save copy completed. It is
excluded from the gate results. The corrected harness waits for the new
saved filename and enabled Load softkey before continuing. The first mixed
attempt, `logs/stereo-2-ladder-20260916-055302.log`, was also excluded: its
date-stamped save name exceeded the Pattern format's 23-character limit.
Compact date/time names correct that harness error.

The final normal-firmware HIL selection passed 11/11 in 75.17 seconds:
ten stereo/Project cases plus the existing Project MIDI-routing regression.
The stereo checks use
`/Drums/Loops/loop15_3.wav.wav`, a stereo fixture small enough for WXI import.
They cover every full-budget mono/stereo mix, whole-note stealing (including
two Mono notes evicted by one stereo note), Mono
next-note lifetime and Revert, Project gain/balance/mute, per-oscillator Mono
WXI recall and manual mute edits across Solo. Digital peak meters verify the
output controls; no external audio capture or physical-panel check was made.
The frontend required a static debug reply-buffer increase from 640 to 1024
bytes: full filter values previously truncated the final `oscmono` field.
Its build and ESP32 host tests passed; the same longer values now pass HIL.

Normal QSPI `-O2` Daisy firmware was rebuilt and restored with profiling Off;
its SHA256 is
`bb741897abe28876dab82d99399df90e9afc0c87b02ef53156057938a38a3ce0`.
Build/flash logs, the final HIL transcript and binary hashes are retained
locally in `build/stereo-verification-20260916/` (gitignored). The accepted
capture logs and per-scenario metadata remain in `logs/` (gitignored).
After HIL, a backend reset cleared temporary sound/mixer settings; both
consoles responded with no loaded samples, active voices or stream, and the
frontend was left at the main menu on Track 1. The frontend retains the
tested debug reply fix. Listening, physical panel
operation, MIDI timing, a matched pre-stereo baseline and the full one-hour
phase soak remain unverified.


## Filter topology A/B — 2026-09-14

Profiling QSPI `-O2` image at f9e823b, 480 MHz, 48 kHz, 48-sample blocks, driven
by `scripts/bench_filter_topology.py`: Tracks 0–7 bound to a full-file-looped
`/Drums/Kicks/bassdr01.wav`, every Instrument LP with the chosen topology,
`WAVEX-FILTER 24 100`, voice LFO 1 triangle at 0.05 Hz and Env 2/Env 3 at
6 s/6 s/0.4/6 s routed through four matrix slots into cutoff and resonance, one
held note per Track, cutoff alternated on all eight Tracks every 1.2 s, 200 s
per topology, no sequencer, SD stream or parameter locks. Zero underruns in both.

| Topology | Peak cycles | Peak | Active-window average |
|---|---|---|---|
| WaveX SVF | 145183 | 30.25% | 18.0% |
| ZDF ladder (`ladder_zdf.hpp`) | 161532 | 33.65% | 20.3% |
| Huovilainen ladder, 2x (`HuovilainenLadder<2>`) | 227922 | 47.48% | 30.9% |
| Huovilainen ladder, 4x (`HuovilainenLadder<4>`, the DaisySP model) | 335154 | 69.82% | 47.5% |

The 4x and SVF rows are at f9e823b; the ZDF and 2x rows are at a42c255 with
the same driver and the same workload. These are not gate rows
(`callback_performance.py` requires 600 s), but the deltas are the numbers
that matter: eight voices cost ~3 points on the ZDF ladder, ~17 on the 2x
Huovilainen and ~40 on the 4x. The modulation drives cutoff above Nyquist for
part of each LFO cycle, where every topology takes the exact-bypass path,
which is why the averages swing more than the peaks. Captures:
`logs/perf-svf-mod-20260914-023223.log`,
`logs/perf-zdf-mod-20260914-033817.log`,
`logs/perf-ladder2x-mod-20260914-033436.log`,
`logs/perf-ladder-mod-20260914-022750.log`.

Outcome the same day: the ZDF ladder was kept as the `Ladder` topology and
both Huovilainen variants were pruned; at working settings the three had
differed by -35 dB and the 4x model's cost could not be an eight-voice
default.

## Workload and evidence notes — 2026-09-07

Both captures used firmware commit 176ce1f, persistent QSPI -O2, 480 MHz,
48 kHz, and 48-sample blocks; only the filter topology/slope differed. Capture
metadata and image SHA256 values are in the local, gitignored logs/
perf-wavex-20260907-212459.json and logs/perf-daisysp-20260907-222524.json. The
WaveX run covered Track 0 pitches 60–67 at velocity 100,
/Drums/Kicks/bassdr01.wav (44.1 kHz mono, full-file loop), the singleton SD
stream, 120 BPM / 16 steps / 60% swing, eight simultaneous preview rows every
four steps, eight instrument modulation slots (LFO1, LFO2, and voiceLFO to
cutoff, gain, pitch, and pan; depth 8000; exponential and S curves), cutoff
alternating between 32768 and 60000 about once per second, resonance 45000,
and sustain 65535.

Parameter locks were programmed, but the current callback does not apply them;
they add no measured DSP workload and remain roadmap Phase 2 item 5. Both
captures recorded zero measured boot/runtime underruns. The measurements cover
the whole callback only; they do not separately time Render(), placement A/B,
physical DIN/USB latency, listening or loop-seam quality, hot-unmount recovery,
or the four-track sequencer gate. TSAN discovery was unavailable with
FATAL: ThreadSanitizer: unexpected memory mapping. Normal persistent firmware was
restored after profiling, and the final two-board console smoke run passed 7/7
selected tests (39 deselected).


## Track-addressed follow-up — 2026-09-07

Commit 66d0330 used the same persistent QSPI -O2, 480 MHz, 48 kHz and
48-sample-block configuration. The local capture is
logs/perf-wavex-20260908-003427.log (UTC filename); its companion JSON records
the clean commit, image SHA256, baseline and periodic device state.

This workload bound Tracks 0–7 to the same full-file-looped
/Drums/Kicks/bassdr01.wav and triggered MIDI note 60 on each. All eight
Instruments had eight modulation slots with the source, destination, depth
and curve settings described above. Each Track used resonance 45000 and
sustain 65535; cutoff alternated between 32768 and 60000 on all eight Tracks
roughly every 1.2 seconds. The WaveX 24 dB filter ran at 100% drive.
Sequencing used 120 BPM, 16 steps, 60% swing and simultaneous hits every
four steps. The other eight rows were muted, and the singleton SD stream
ran concurrently.

All sampled states retained eight voices and an active stream with zero
underruns or dropped commands. The DWT run remains in STAY. This is a
different workload from the earlier fixed-Track chromatic preview, so the
rows are capacity evidence rather than a direct performance comparison.
Parameter locks are still stored but not applied. Physical panel timing,
DIN/USB clock sync, audible loop quality and the full Phase 2 gate remain
unverified.

Normal persistent firmware was restored after capture. The final console and
Track-routing HIL selection passed 12/12 tests (39 deselected), including
scoped releases on four Tracks, rebinding, asynchronous SFZ replacement and
sample edits reaching future sequenced hits. Five new host voice-map tests
also passed, along with the required commit hooks.

## Touch kits and grid follow-up — 2026-09-07

Clean commit 271c8e3 used persistent QSPI -O2 firmware at 480 MHz, 48 kHz
and 48-sample blocks, with profiling enabled and DaisySP disabled. The
local capture is logs/perf-wavex-20260908-023420.log; its companion JSON
records the commit, image SHA256 and all sampled device states.

The workload created eight drum Instruments, one on each of Tracks 0–7,
with pad 1 assigned to /Drums/Kicks/bassdr01.wav and choke group 1. Choke
is scoped to its Track. Each Instrument used eight modulation slots with
the source, destination, depth and curve settings described above. Each
Track used resonance 45000 and sustain 65535; cutoff alternated between
32768 and 60000 on all eight Tracks roughly every 1.2 seconds. The WaveX
24 dB filter ran at 100% drive. At 120 BPM, 16 steps and 60% swing, all
eight rows triggered one-shot hits every second step; the other rows
were muted. The sample-pool record retained its full-file loop for the
concurrent singleton SD stream, while each drum zone used loop-off playback.
The touch Sequencer page remained open with live row readback and the
25 Hz playhead.

After warm-up, the runner observed 606.1 seconds; the capture contains 122
complete five-second DWT windows covering 610.2 seconds, including the
window already in progress when capture began. All 498 backend samples
retained eight voices and an active stream, with zero underruns or dropped
commands. All 50 frontend samples reported current readback, running
transport and zero dropped commands. Maximum callback usage was 67.0844%,
leaving 32.9156% headroom: STAY. This is capacity evidence for a different
workload from the previous looped-voice run, not a direct performance
improvement claim.

The host regressions cover kit ownership and failed saves, sparse and empty
WXI reloads, Track-local choke, wire round trips and stale grid replies.
These measurements do not verify physical panel wiring, MIDI clock sync,
audible quality or reboot/power-loss recovery. Arbitrary pad-note lanes,
velocity-aware prepared resolution, parameter-lock application and
pattern/song persistence remain open; the full Phase 2 gate is not passed.

Normal firmware was restored with profiling disabled and DaisySP disabled; the
final two-board HIL selection passed all 20 selected tests, including console,
kit save/reload, sequencer grid and Track-routing workflows.

The first full sixteen-pad persistence stress run at `e38df1d` did not
complete the ten-minute gate. `logs/perf-wavex-20260908-043405.log` and its
JSON metadata record three completed save/load cycles, then an I/O failure
during the fourth save at about 384 seconds. The stream reported FatFs
`FR_INVALID_OBJECT`, recovered by reopening, and accumulated 37 underruns.
The peak was 351404 cycles (73.2092%), also outside the headroom gate.
This short diagnostic run is not a passing capacity result. Follow-up work
limits cutoff preparation/publication to changed Tracks and stops the
streaming preview before accepted pattern Save/Load operations, matching
kit-save admission. Foreground failures now retain the first FatFs error
for diagnosis; the original invalid-handle cause is not established.

The first retest on `e5ed856` (`logs/perf-wavex-20260908-050136.log`)
failed its first save with `FR_DISK_ERR`; the short capture peaked at
321736 cycles (67.0283%) with no underruns. A diagnostic build then
reproduced the write/close failure at file offset 20672 with controller
error `0x00000006` (data CRC plus command-response timeout), captured in
`logs/perf-wavex-20260908-050641.log`. Both ran at 50 MHz. Pattern failures
now log that controller error before cleanup. The default clock was lowered
to 25 MHz for the next read/write validation; faster overrides require a
write soak as well as mount/read probes.

At 25 MHz, the original test directory still failed rename with
`FR_NO_FILE` (`logs/perf-wavex-20260908-051136.log` and
`logs/perf-wavex-20260908-051621.log`). A read-only trace showed only four
entries, including an interrupted temporary, while two previously completed
test saves were no longer visible. This is consistent with damage during
the earlier failed writes; it is not a filesystem-repair diagnosis.
A fresh, separate diagnostic directory passed six save/load cycles over
146 seconds with eight voices, zero underruns and zero dropped console
bytes (`logs/perf-wavex-20260908-051957.log`). That diagnostic image used
the same codec and file operations with only its directory redirected.
The production path remains `wavex/patterns`. At that point, no original directory had been
renamed or deleted; preserving/recreating it awaited user authorization.
The temporary listing and rename instrumentation was removed. A retained
visible-file restart check passed after backend restart (`logs/pattern-reboot-
check.json`), preserving note, groove, tempo and Track bindings. The full
persistence soak and new-save recovery were still blocked by the original
directory failure; the short fresh-directory run did not satisfy the
ten-minute gate.

## Full-kit audio/grid follow-up — 2026-09-08

The clean `70deebd` run completed 605.2 seconds (121 profiling windows) at
68.3521% maximum utilization, 31.6479% headroom and zero underruns: STAY.
Its 328090-cycle maximum compares with 337649 cycles (70.3435%) on
`38b83b0` using the same eight-Track, fully populated sixteen-pad kit
workload and SD clock. The change combines cutoff and resonance into one
WaveX coefficient calculation per retune; host tests verify equal output
through live tuning, bypass, slope and sample-rate transitions. Average
utilization was 25.8%, up from 24.8% in the preceding run.

Both runs used the WaveX 24 dB filter at full drive, eight modulation slots
per Track, simultaneous hits every second step, changing step notes, live
cutoff edits, a looping SD preview and the touch grid's readback/playhead.
The latter run recorded 50 UI samples and retained eight voices throughout,
with zero sequencer queue-drop messages and dropped console bytes.
`logs/perf-wavex-20260908-060531.json` records the clean commit, binary
SHA256, confirmed SD mount clock and device states.

Normal firmware was restored with profiling and DaisySP disabled. The final
console smoke passed all eight selected tests in 2.01 seconds. A subsequent
retained-file restart check on that restored image loaded `Perf 043405 75`
with note 75, step bits 21845, swing 60, tempo 149, empty Track bindings,
zero samples, zero voices and zero underruns; the check ended back at the
Sequencer home state with playback stopped and tempo 120.

File operations were excluded because the original pattern directory
was unresolved; this audio/grid capacity pass does not satisfy the
persistence soak or the overall Phase 2 gate. The earlier retained-file
restart check (`logs/pattern-reboot-check.json`) successfully loaded
`Perf 043405 75` with its notes, step bits and swing intact while preserving
session tempo and empty Track bindings. No original directory had been renamed
or deleted at that point.

## Pattern directory recovery and persistence follow-up — 2026-09-08

With explicit user authorization, the idle backend renamed `wavex/patterns`
to `wavex/patterns-failed-0908` and created a fresh `wavex/patterns`. The
maintenance operation first checked that the source was a directory and the
archive path did not exist. FatFs returned success for both operations and
subsequent directory checks, captured in
`logs/pattern-directory-recovery-0908.log`. The original directory was
preserved without deleting its contents; this is not a claim that its
damaged or missing entries were repaired. All temporary maintenance code
was removed before rebuilding and flashing the measured image.

Clean commit `27b7fd6` then passed the full persistence workload on the
production path at the default 25 MHz SD clock. The runner observed 606.0
seconds; 121 complete DWT windows cover 605.2 seconds. Maximum callback
time was 330933 cycles (68.9444%), leaving 31.0556% headroom: STAY.
Average utilization was 25.8%. All 473 periodic backend samples retained
eight voices and an active stream, with zero underruns or dropped console
bytes. The capture contains no sequencer queue-drop messages or pattern
I/O errors; 48 UI samples confirmed live grid readback and playback.

The workload used the eight fully populated sixteen-pad kits, Track-local
choke, 64 modulation slots, WaveX 24 dB filter at full drive, live cutoff
edits and alternating-step note lanes described above. Six new-copy saves
and confirmed loads completed at approximately 97, 193, 289, 385, 482 and
578 seconds. File operations stopped the streaming preview while resident
voices continued; the driver restarted the preview and sequencer after
each load. Parameter locks remain stored but unapplied.

`logs/perf-wavex-20260908-102335.log` contains the capture; its companion
JSON records the clean commit, image SHA256, SD mount clock, file results
and device states. This passes the ten-minute persistence workload and
callback capacity check; it does not verify arbitrary power interruption,
physical panel operation, MIDI-clock synchronization or the full Phase 2 gate.

Normal firmware was rebuilt and flashed to both boards with Daisy profiling
and the experimental DaisySP filter disabled. After backend restart,
`Perf 102335 450` loaded successfully with note 75, step bits 21845 and
swing 60 while preserving session tempo 149 and all empty Track bindings.
The check began with no resident samples or voices and ended at Home with
the sequencer stopped and tempo 120; Home here means the Main Menu action.
The retained result is
`logs/pattern-reboot-check.json`. The subsequent console and pattern-file
HIL selection passed all nine tests (45 deselected, 36.11 seconds),
including hidden-step values, mute, duplicate-name rejection, confirmation
cancellation, missing-file handling and resident voice/Track preservation.

## Pad sound editing and combined tuning — 2026-09-10

The per-pad sound workload adds filter/envelope overrides on pads 1, 5, 9
and 13 of all eight kits, then alternates Pad 13 cutoff between 1200 and
18000 Hz while the existing live Instrument cutoff edits continue. The
remaining workload matches the preceding persistence run: sixteen populated
pads per kit, Track-local choke, 64 modulation slots, WaveX 24 dB at full
drive, 25 MHz SD streaming, step-note playback, touch grid readback and six
pattern save/load cycles. Parameter locks remain stored but unapplied.

The clean pad-editor commit `3e415cf` completed all file operations with
zero underruns, console drops or sequencer queue-drop messages, but its
maximum callback reached 339751 cycles (70.7815%, REVIEW). The baseline is
`logs/perf-wavex-20260911-011618.log` and its companion JSON.

A follow-up on clean `f904032` submits cutoff and resonance together at
voice trigger and inherited live updates, eliminating the intermediate
coefficient recalculation. Pad-owned cutoff remains unchanged by Instrument
edits; filter integrators, modulation and envelope ownership are preserved.
The focused filter/voice selection passed 84 host tests, including equivalent
output across topology, slope, drive, sample rate, clamping, bypass, reset
and topology-switch transitions. The commit's Daisy build and full host
suite also passed.

The same bench driver then observed 605.7 seconds; 121 complete DWT windows
cover 605.2 seconds. The maximum was 333170 cycles (69.4104%, STAY), leaving
30.5896% headroom. This is 6581 fewer peak cycles than the baseline in these
two runs; it is not a bound on every future workload. Average utilization
was 25.7%. All 465 periodic backend samples retained eight voices and an
active stream, with zero underruns or dropped console bytes. Six save/load
cycles and 47 live grid samples passed; no file errors or sequencer
queue-drop messages appeared. Streaming preview stopped for each file
operation and restarted afterward while resident voices continued.

The capture is `logs/perf-wavex-20260911-013012.log`; its companion JSON
records the clean commit, image SHA256, SD clock, file results and states.
This passes the measured workload and capacity checkpoint. Physical panel
operation, arbitrary power interruption, MIDI timing and the full Phase 2
gate remain unverified.

Normal firmware was rebuilt and flashed to both MCUs with profiling and
the experimental DaisySP filter disabled. After backend restart,
`Perf 013012 450` loaded with note 75, step bits 21845 and swing 60,
preserving session tempo 149 and all empty Track bindings. The saved
`HIL kit 1789088901` then loaded into Track 3 with Pad 16's override
enabled, cutoff 1200 Hz, amp attack 7 ms, decay 250 ms and sustain 35%.
Both checks started with no resident samples; their results are retained in
`logs/pattern-reboot-check.json` and `logs/pad-sound-reboot-check.json`.
These verify completed saves across restart, not interruption during a write.

The final normal-firmware console, kit-editor and pattern-file HIL selection
passed all ten tests (44 deselected, 62.09 seconds). This includes the default
build rejecting the experimental filter, sparse kit sound save/reload and
inheritance, hidden pattern steps, duplicate/missing files and preservation
of another Track's voice. The devices finished at the Main Menu with no
resident samples, voices or stream and zero underruns; the retained state is
`logs/pad-sound-final-state.json`.

## Two-source renderer placement diagnostics (2026-09-12)

These four short, dirty-tree captures diagnose cost; none is a phase gate.
They use eight Tracks with two independently resolved 16-pad maps each,
different resident kick samples, a 50/50 mono submix and Oscillator 2 detuned
17 cents. The workload retains eight modulation slots per Instrument, four
applied locks per hit, WaveX 24 dB full drive, live Track/pad cutoff edits,
25 MHz SD streaming, the touch grid and periodic pattern save/load.
All runs completed one file cycle. Image hashes and setup/readback evidence
are retained in each capture's adjacent JSON.

| Change | Duration | Mean cycles | Peak cycles (budget %) | Underruns | Capture |
|---|---:|---:|---:|---:|---|
| Initial paired-source renderer | 126.1s | 194248 | 466089 (97.1019%) | 0 | `perf-dual-wavex-20260912-013126.log` |
| Inline source reader; split profiling zones | 126.2s | 172181 | 406031 (84.5898%) | 0 | `perf-dual-wavex-20260912-013854.log` |
| Renderer in ITCM | 126.1s | 154868 | 401614 (83.6696%) | 0 | `perf-dual-wavex-20260912-014331.log` |
| Renderer and event paths in ITCM | 125.1s | 151645 | 304316 (63.3992%) | 0 | `perf-dual-wavex-20260912-014917.log` |

The source reader initially remained out of line in the per-sample loop.
Inlining removes that call and its frame/end-state spills. Separate
`voice_events`, `voice_modulation` and `voice_render` profiling zones then
identified the renderer's steady cost and event-path spikes. Selective ITCM
placement covers Render, Trigger, source initialization, live-parameter
application, prepared-map resolution, lock application and sequencer dispatch.
Named subsections keep ordinary functions separate from header COMDAT groups;
the existing startup copier installs them before audio starts. No voice count,
filter/drive setting, sample rate, block size or DSP algorithm was reduced.
The short runs justify a clean-commit ten-minute gate; they do not replace it.

The 2026-09-12 placement diagnostic moved `VoiceLfo::Start` and
`VoiceManager::TickModulation` into ITCM after the clean LFO run identified
them in QSPI. The dirty build-profile-edit image measured 125.035 seconds
over 25 windows, 152,798 average cycles and 313,693 peak cycles (65.3527%),
with zero underruns/drops and one file cycle. Capture metadata is in
`logs/perf-lfo-wavex-20260912-041514.json`. This is placement-only diagnostic
evidence, not an accepted clean-commit gate. The clean 8730cfd
build-profile-edit repeat subsequently reached 68.0921% peak (30.7% average)
over 605.2 seconds with zero underruns/drops and six file cycles, and is the
accepted STAY result for the LFO workload. The clean 328a419 held-edit repeat
then reached 71.1283% peak (33.0% average) over 605.2 seconds with zero
underruns/drops, 386 live-edit cycles and five file cycles. It was REVIEW. The
subsequent clean `5466a96` filter-cache repeat reached 69.0852% peak (32.0%
average) over 605.2 seconds with zero underruns/drops and five file cycles;
it was the pre-filter-mode baseline. The clean `1a2eb5e` filter-mode repeat
reached 69.4887% peak (32.1% average) over 610.2 seconds and 122 helper
windows, with zero underruns/drops, 376 live-edit cycles and five pattern file
cycles. It is the accepted STAY result for the filter-mode implementation.
The clean `d891d3c` resonance repeat reached 69.9237% peak (32.8% average)
over 610.2 seconds and 122 helper windows, with zero underruns/drops, 376
live-edit cycles and five pattern file cycles. It is the accepted STAY result
for the resonance implementation and is near the 70% threshold. Each future
callback milestone requires a fresh full measurement. These runs do not close
the one-hour phase soak. The held-edit capture used the
clean `328a419` source and `build-profile-held` image SHA256
`d87b14a063c261b7395f5b7bb2f8f7c98e9f6ba45f66a2fffa3f111ff17d0c67`; full
provenance is in the recorded JSON metadata.

The filter-mode capture used clean source `1a2eb5e` and the
`build-profile-modes` image SHA256
`35aa620ee0aeadfa72cf0726b5a69fc2cc4e4afe996602fe5de32a9b9bd29c19`.
The helper reports 610.2 seconds and 122 windows; the capture metadata reports
607.85955 seconds of workload duration. Full provenance is in
`logs/perf-modes-wavex-20260912-123616.json`.

The final normal-image HIL passed both filter-mode preview/Apply/Revert/WXI
recall and held-note filter preview cases in 54.46 seconds; the final Filter
capture is `logs/filter-modes-20260912.png`.

Candidate 1 (`perf/dsp-1-filter`, commit `701aaab`) was rejected by its
controlled short trial. The `build-profile-dsp1` image SHA256 was
`3671abc926a1781512c07c623d62efe26e774add9a9c743d539230af115f4a0b`;
the interrupted capture ran 311.136 seconds over 62 windows, averaging
159,280 cycles and peaking at 340,745 cycles (70.9885%), versus the clean
baseline's 69.9396% peak. It had zero underruns/drops, 195 live edits and two
file cycles. The exact-output check covered 160 cases and matched the
2,027,520-byte baseline. This is rejected non-gating evidence; the helper did
not record a gate row because the trial was intentionally stopped below ten
minutes. Full capture metadata is in
`logs/perf-dsp1-wavex-20260912-232515.json`.

The resonance capture used clean source `d891d3c` and the
`build-profile-resonance` image SHA256
`cabc828e618c6faad759b30bc54977b7e4c38b3ee2355fc4b0616105353733b4`.
The helper reports 610.2 seconds and 122 windows; the capture metadata reports
607.679544 seconds of workload duration. Eight resonance routes were verified
in the capture metadata at voiceLFO2 → resonance depth 8000 with S-curve.
Full provenance is in `logs/perf-resonance-wavex-20260912-144145.json`.

The clean oscillator-pitch follow-up ran from source `6a58a7b` with the
`build-profile-osc-pitch` image SHA256
`ba026e56917a6ac46380ff053f37adc9b6d1ba94182da11e53a059f7593ba358`.
Its workload changes the per-Track matrix routes to LFO1 → OSC1_PITCH and
LFO2 → OSC2_PITCH, with route readback asserted; source provenance is also
retained in `/tmp/wavex-osc-pitch-source.json`. The helper row records the
accepted 69.9396% STAY result; the capture metadata reports 606.728292068
seconds of workload duration, with 376 live-edit cycles, five file cycles,
zero underruns/drops and 16 pitch routes verified. The exact capture files are
`logs/perf-osc-pitch-wavex-20260912-193020.log` and
`logs/perf-osc-pitch-wavex-20260912-193020.json`. This is near the 70%
threshold and does not close the one-hour phase soak. Final normal-firmware
HIL passed five selected pitch, resonance, filter-mode and held-note cases in
80.22 seconds (`/tmp/wavex-pitch-final-hil.log`).

Candidate 2 (`perf/dsp-2-setup`, commit `63cf37d`) was rejected by its clean
trial. The `build-profile-dsp2` image SHA256 was
`3233ba41f26d17e383b3b6f3fa5a42a6ff587964e52c06b70f1c043fd18662a6`;
the 607.454-second workload ran 121 windows with 164,388 average cycles and
339,017 peak cycles (70.6285%, REVIEW), versus the accepted 69.9396% baseline.
It had zero underruns/drops, 376 live-edit cycles and five file cycles. The
profiling zones measured events 11,303/146,105, modulation 29,294/73,014 and
render 117,674/177,404 cycles (average/peak). Host validation remained 613
tests with identical 2,027,520-byte output. The full helper row is recorded
below; this candidate is rejected and must not be adopted.

Candidate 3 (`perf/dsp-3-modulation`, commit `e581418d279ef91f6c8002d0ed9f086f926f5aa6`)
was also rejected. Its clean `build-profile-dsp3` image SHA256 was
`ba46e832b4c129d90970a0603bf8d1c5a6aeab526628111283c12c48a80c47d3`. The
first setup attempt (`logs/perf-dsp3-wavex-20260912-235334.json`) stopped before
capture because the baseline reported one dropped console RX byte; the same image was
rebooted and the retry completed successfully. The retry capture is
`logs/perf-dsp3-wavex-20260912-235623.log` with metadata in the matching JSON:
607.852755 seconds, 121 windows, 163,923 average cycles and 336,380 peak
cycles (70.0792%, REVIEW), versus the accepted 69.9396% baseline. It had zero
underruns/drops, 376 live-edit cycles and five file cycles. Profiling zones
measured events 11,159/140,877, modulation 26,270/68,831 and render
118,964/193,692 cycles (average/peak). Host validation remained 612 tests
with identical 2,027,520-byte output. The full helper row is recorded below;
this candidate is rejected and must not be adopted.

Candidate 4 (`perf/dsp-4-render`, commit `131313ab0df03c704258fdd967bbdbdb6efd74f0`)
was rejected as well. Its clean `build-profile-dsp4` image SHA256 was
`cd8e04fd1faa0108b9b78b167525c0daa660e89c0e3732928bfbaaed741b296d`. The
607.0647-second capture is
`logs/perf-dsp4-wavex-20260913-001252.log` with matching JSON metadata:
121 windows, 162,371 average cycles and 338,011 peak cycles (70.4190%, REVIEW),
with zero underruns/drops, 376 live-edit cycles and five file cycles. Profiling
zones measured events 9,551/149,014, modulation 25,378/70,139 and render
120,384/174,084 cycles (average/peak). Host validation remained 611 tests
with identical 2,027,520-byte output. The full helper row is recorded below;
this candidate is rejected and must not be adopted. The comparison is against
a single accepted baseline run, so it does not establish causality or separate
the change from run-to-run variation; repeat the unchanged baseline before
making further optimization decisions.

The unchanged original oscillator-pitch binary was then repeated twice to
measure baseline variation. Both runs used source commit
`6a58a7bbe5438691d0347e1755e2e78f89299e71`, the retained binary
`/tmp/wavex-original-baseline.bin`, and image SHA256
`ba026e56917a6ac46380ff053f37adc9b6d1ba94182da11e53a059f7593ba358` without
a rebuild. Repeat 1 is
`logs/perf-baseline-repeat1-wavex-20260913-002947.log` with matching JSON:
607.4224 seconds, average 159,767 cycles and peak 325,684 (67.8508%). Repeat
2 is `logs/perf-baseline-repeat2-wavex-20260913-004142.log` with matching JSON:
607.3339 seconds, average 159,765 and peak 336,606 (70.1262%, REVIEW). Both
had 376 live-edit cycles, five file cycles and zero underruns/drops; the
console reports RX dropped bytes, rather than audio-block or engine-command
drops. Event/modulation/render zones were 9,829/143,627, 25,560/73,299 and
117,596/186,863 for repeat 1, and 9,829/155,819, 25,566/69,647 and
117,591/176,365 for repeat 2 (average/peak). The first setup attempt,
`logs/perf-baseline-repeat1-wavex-20260913-002626.json`, reported one dropped
RX-byte count before timing and was retried successfully. The average span is
only eight cycles, but the peak span is 10,922 cycles (about 3.2%), so the
original near-70% result is not a robust single-run baseline.

The compiler/placement audit for this baseline found `-O2`, Cortex-M7 and hard
FPU flags on DSP objects, no LTO, and cold translation units. The callback is
at `0x900523c8` (0xe00 bytes); `EvaluateModMatrix` is QSPI at `0x90049ea0`
(0x344 bytes). VoiceManager render/trigger/live-apply/tick paths occupy about
19 KiB of the 64 KiB ITCM budget. Library `powf`, `tanf` and `arm_sin` remain
in QSPI. These facts are recorded to separate compiler and placement effects
from algorithm changes before the next candidate.

The profiling-control proof kept `src/profiling/profiler.cpp` at `-O2` for
profiling-enabled builds. The timing-control image
`build-profile-timing-control/wavex-daisy.bin` matched the original binary
SHA256 `ba026e56917a6ac46380ff053f37adc9b6d1ba94182da11e53a059f7593ba358`.
The profiler object SHA256 was identical across the original `-O2`, timing
control and `-O3` builds:
`9fb4c0a44933f739f13ff9a478f8d92fcb7cee32b17e793a15b3a895130d282b`.
The O3 image under test is `build-profile-o3-baseline`, SHA256
`8eba00eda23a0c288e9b98525802b7a3481d7f5106bd9a1c65d61796c4c65922`; no
runtime capacity claim is made until it is measured with this fixed profiler.

The adopted ITCM placement gate used source `6ae93efe142776b1c00ebc35ea07648946d8b450`,
image SHA256 `52fb21487fbc57a19175f5b19caa41955b9f750618ae01aed52553ce6b9ceb6f`,
and capture `logs/perf-itcm-control-wavex-20260913-011208.log` with matching
JSON metadata. Its 607.650711-second workload measured 148,248 average and
306,291 peak cycles (63.8106%, STAY), with 376 live edits, five file cycles,
zero audio underruns and zero console RX dropped bytes. The named ITCM
sections used 23,640 of 65,536 bytes (36.07%); host validation passed 611
tests with identical golden output. This is an accepted placement result, not
the one-hour Phase 2 soak.

After the gate, normal profiling-off O2 firmware was restored successfully;
the binary SHA256 was
`e0453c6a8fe12228bc1be2e87b1a98f34a280d7efdf952909b2b8a774c59b539`, with the
ITCM callback at `0x00004d94` (0xd50 bytes) and
`EvaluateModMatrix` at `0x000000ac` (0x344 bytes). The first HIL launch before
USB re-enumeration skipped five cases and is excluded. After an explicit Daisy
probe, the rerun passed all five selected matrix-destination, held-note and
filter-mode cases (80.12 seconds, 64 deselected) in
`/tmp/dsp-final-hil-retry.log`; this covers preview/revert/apply/save, held-note
editing and matrix destinations 5/6/7 preview/undo/WXI behavior. The full
one-hour Phase 2 soak remains open.

The fixed-profiler O3 trial was stopped intentionally after 188.205 seconds
and 38 windows, so it is diagnostic evidence only and has no full gate row.
The capture is `logs/perf-compiler-o3-wavex-20260913-010201.log` with matching
JSON metadata, using source `ff8248a00618036791f9bd385fa29ef2db9b0aca` and the
O3 image above. It completed 119 live edits and one file cycle with zero audio
underruns and zero console RX dropped bytes. Average callback cost was 168,248
cycles versus 159,765--159,773 in the unchanged repeats (about 5.3% higher);
peak cost was 336,660 versus the repeat maximum of 336,606, a small difference
within observed peak noise and not evidence of causality. Profiling zones were
events 10,359/146,623, modulation 21,506/64,420 and render 126,756/184,800
cycles (average/peak). Host validation passed 611 O3 Release tests with the
identical golden output. The O2 default remains unchanged; the O3 trial is
rejected for adoption pending a better-controlled experiment.

The accepted ITCM profiling-control image was then repeated twice more before
retesting the four optimization candidates. Both captures used source commit
`6ae93efe142776b1c00ebc35ea07648946d8b450`, image SHA256
`52fb21487fbc57a19175f5b19caa41955b9f750618ae01aed52553ce6b9ceb6f`, the
retained workload helper SHA256
`f3e1a168eb605ed5db8667b5f1bae197e7ed521308ab49983f75734c2f986e84`, and the
fixed profiler object SHA256
`9fb4c0a44933f739f13ff9a478f8d92fcb7cee32b17e793a15b3a895130d282b`.
Repeat 1 is `logs/perf-itcm-baseline-repeat1-wavex-20260913-043026.log` with
matching JSON metadata: 607.6513 seconds, average 148,248 cycles and peak
312,790 cycles (65.1646%). Repeat 2 is
`logs/perf-itcm-baseline-repeat2-wavex-20260913-044230.log` with matching JSON:
607.6060 seconds, average 148,233 cycles and peak 308,425 cycles (64.2552%).
Both completed 376 live-edit cycles and five file cycles with eight voices,
zero audio underruns and zero console RX dropped bytes.
Profiling zones were events 6,791/145,639, modulation 19,162/52,800 and
render 118,130/177,425 cycles for repeat 1, and events 6,790/148,837,
modulation 19,162/51,681 and render 118,118/186,503 for repeat 2
(average/peak). Together with the original accepted run (148,248 average,
306,291 peak), the three-run average range is 148,233--148,248 cycles (15
cycles, 0.0101%); the peak range is 306,291--312,790 (6,499 cycles, 2.12%).
The failed setup attempt `logs/perf-itcm-baseline-repeat1-wavex-20260913-042753.json`
reported three console RX dropped bytes before timing and produced no timed
capture, so it is excluded from gate evidence. The successful retry included
10 seconds of post-flash settling outside the workload. This establishes a
stable unchanged-image baseline for the four candidate comparisons. Fresh host
validation passed all 611 Daisy tests in 3.15 seconds, with the unchanged
2,027,520-byte output fingerprint SHA256
`f4834359cff7f37bb97790d6feb9419bc5c6495bc21967bd9bf103eeb672957a`.

Candidate 1 (cutoff prewarp cache, source
`26132d4b507f431af25a0caa08aa8ef4e85daa83`) was retested twice after ITCM
placement. Both used candidate image SHA256
`b33f13f08ed8dd365813ab8a483eb95b988d837609f6ea4ca415d69e1abeb2a2`,
the unchanged O2 profiler, and the baseline workload. Captures
`logs/perf-itcm-dsp1-wavex-20260913-050343.log` and
`logs/perf-itcm-dsp1-repeat-wavex-20260913-051604.log` have matching JSON
metadata: 607.3940 and 607.4261 seconds, 376 live-edit cycles and five file
cycles each, with zero audio underruns and zero console RX dropped bytes.
Their average/peak callback costs were 146,054/315,354 and 146,075/316,824
cycles. The average gain of 1.46--1.48% repeated, but both observed peaks
exceeded the unchanged baseline's worst peak of 312,790 cycles, by 0.82%
and 1.29%. Both capacity results are **STAY**; the optimization is nevertheless
not adopted because this headroom-focused comparison does not justify trading
higher observed peaks for lower average cost. This is a conservative selection,
not statistical proof of a worst-case regression. ITCM grew by 704 bytes to
24,344 bytes. All 612 host tests and the exact-output fingerprint passed.

Candidate 2 (envelope/LFO setup caches, source
`79802233dd806733956907c089e788d2dd96a764`) used image SHA256
`9f552fd6350a9103eb2a725636c2198919849fab9058c20b0e45084afa8e161f`
with the same profiler and unchanged ITCM baseline comparison. Capture
`logs/perf-itcm-dsp2-wavex-20260913-053214.log` and its JSON metadata
record 607.5871 seconds, 376 live-edit cycles, five file cycles, zero audio
underruns and zero console RX dropped bytes. Callback cost was 151,111 average
and 316,707 peak cycles: roughly 1.93% more average work and a 1.25% higher
observed peak than the baseline's maximum. Events measured 8,174/153,088,
modulation 19,934/50,853 and rendering 118,624/181,482 cycles (average/peak).
Capacity remains **STAY**; the optimization is not adopted. ITCM used
23,920 bytes, 280 more than baseline. All 613 host tests and the unchanged
2,027,520-byte output fingerprint passed. No candidate has changed the accepted
firmware baseline at this point.

The dirty filter-cache retry used the same held-edit workload before the
follow-up clean commit: `build-profile-filter-cache`, image SHA256
`e598775059836ad6a95cc0675a6fcf10b9d9e3ecfde4cdd54acffca1fb96a91f`,
125.032 seconds over 25 windows, 153,323 average cycles and 306,410 peak
cycles (63.8354%), with zero underruns/drops, 80 live-edit cycles and one file
cycle. This is short diagnostic evidence only; the clean 328a419 result at
71.1283% is historical REVIEW evidence. The 5466a96 result is the pre-mode
baseline, the 1a2eb5e result is the pre-resonance baseline, and the d891d3c
result is the pre-pitch baseline; all are superseded as the latest full result
by the accepted 6a58a7b gate.

Candidate 3 (modulation exponent cache, source
`af2804eb160a7d021b9d5315fa24ce28a5745ae5`) is adopted after two full
matched captures of image SHA256
`4b1268c4ec656039017a0240c24757ea0ef16d7de5428095047dbae5b76e914d`.
The O2 profiler object and workload helper hashes remain unchanged.
`logs/perf-itcm-dsp3-wavex-20260913-054739.log` and
`logs/perf-itcm-dsp3-repeat-wavex-20260913-060007.log` have matching JSON
metadata, recording 607.6649 and 607.1274 seconds of workload. Both completed
376 live-edit cycles and five file cycles with zero audio underruns and zero
console RX dropped bytes. Average/peak callback costs were 147,942/312,215
and 147,957/310,493 cycles. The average reduction is about 0.2%, larger than
the observed unchanged-image average range; peaks remain inside the original
baseline range, so no peak-headroom improvement is claimed. Both capacity
results are **STAY**.

The candidate has 122 five-second profiler windows per capture, versus 121
in the original baseline captures; the helper's summed window time includes
capture edges and differs from workload elapsed time. Excluding the first
and last windows, and then two windows at each end, preserves the average
gain. The exact calculations are retained in
`logs/perf-itcm-edge-window-check.json`. The cache costs 32 bytes per
voice (256 bytes for eight voices); ITCM grows by 288 bytes to 23,928 bytes.
All 612 host tests and the unchanged exact-output fingerprint passed. The two
candidate captures establish the new accepted comparison range for candidate 4:
147,942--147,957 average cycles and 310,493--312,215 peak cycles. These short
repeats do not replace the one-hour Phase 2 soak.

Candidate 4 (specialized rendering loops, source
`59783fec3a22296b68081d14c7e4af3202112103`) was measured against the
newly accepted modulation-cache pair, not the older pre-cache baseline.
Image SHA256
`dd0f74de577f5e826d9f6d8448a7ea1df01cf18f528c9eee82bc8670532ed857`
retained the O2 profiler and the accepted ITCM placement and modulation cache.
`logs/perf-itcm-dsp4-wavex-20260913-061613.json` and its matching log
record 607.7122 seconds, 376 live-edit cycles, five file cycles, zero audio
underruns and zero console RX dropped bytes. Average/peak callback cost was
151,174/317,518 cycles: about 2.18% more average work and a 1.70% higher peak
than the accepted pair's worst values. Events measured 7,759/147,039,
modulation 18,551/52,856 and rendering 120,134/179,585 cycles (average/peak).
Capacity is **STAY**, but the optimization is not adopted. ITCM grew by
1,048 bytes to 24,976 bytes. All 612 host tests and the unchanged exact-output
fingerprint passed.

All four candidates have now been retested in order after the repeated ITCM
baseline. Only the modulation cache is adopted; candidate 4 includes that
accepted change for its comparison. Candidates 1, 2 and 4 remain isolated on
their experiment branches. The accepted profiling image remains the two-run
modulation-cache reference above, with a worst observed callback of 312,215
cycles (65.0448%, STAY). The one-hour Phase 2 soak and full phase gate remain
open.

Normal profiling-off O2 firmware was then rebuilt and restored from the
accepted source on `develop` (`251a96b`; firmware code `af2804e`).
Its binary SHA256 is
`87a94650bcd3125f1cbab31e09d71379078ba2ab6a67ea3472682c7533b35bdb`.
The callback remains at `0x00004eb4` (0xd50 bytes), and the modulation
evaluator at `0x000000ac` (0x43e bytes); normal ITCM usage is 23,720 bytes.
After USB readiness was confirmed, all five selected two-board HIL cases
passed in 80.60 seconds (64 deselected, none skipped): held-note preview,
Apply/Revert, filter-mode preview/save, and matrix destinations 5/6/7 with
preview/undo/WXI recall. The container log is `/tmp/itcm-final-hil.log`.
The accepted source retains the modulation cache and excludes the three
rejected code changes. The exact unchanged benchmark script is retained
locally as `logs/perf-itcm-workload.py` under its baseline SHA256 above.

## Recorded runs

| Date | Commit | Scenario | Voices | Hz/block | Core | Image | Duration | Budget cycles | Average cycles | Maximum cycles | Worst headroom | Stream underruns | Callback features left | Decision | Note |
|---|---|---|---:|---:|---:|---|---:|---:|---:|---:|---:|---:|---|---|---|
| 2026-09-07 | 176ce1f | 8 voices; WaveX 24 dB; drive 100%; 8 mod slots; sequencer; SD stream; cutoff updates | 8 | 48000/48 | 480 MHz | qspi `-O2` | 3606.0s (721 windows) | 480000 | 125013 (26.0%) | 315854 (65.8029%) | 34.1971% | 0 | yes | STAY | One-hour soak; zero startup/runtime underruns; console-triggered notes; locks stored but not applied. Capture: perf-wavex-20260907-212459.log |
| 2026-09-07 | 176ce1f | 8 voices; DaisySP SVF; drive 100%; 8 mod slots; sequencer; SD stream; cutoff updates | 8 | 48000/48 | 480 MHz | qspi `-O2` | 605.2s (121 windows) | 480000 | 125695 (26.2%) | 430385 (89.6635%) | 10.3365% | 0 | yes | UPGRADE | Capacity gate blocked; zero startup/runtime underruns; slope argument ignored by DaisySP. Capture: perf-daisysp-20260907-222524.log |
| 2026-09-07 | 66d0330 | 8 Tracks; WaveX 24 dB; drive 100%; 8 mod slots per Track; sequencer; SD stream; cutoff updates | 8 | 48000/48 | 480 MHz | qspi `-O2` | 605.2s (121 windows) | 480000 | 119331 (24.9%) | 318476 (66.3492%) | 33.6508% | 0 | yes | STAY | Track-addressed follow-up; zero startup/runtime underruns and dropped commands; locks stored but not applied. Capture: perf-wavex-20260908-003427.log |
| 2026-09-07 | 271c8e3 | 8 kits; Track-local choke; 64 mod slots; WaveX 24 dB drive 100%; sequencer; SD stream; touch grid readback | 8 | 48000/48 | 480 MHz | qspi `-O2` | 610.2s (122 windows) | 480000 | 123172 (25.7%) | 322005 (67.0844%) | 32.9156% | 0 | yes | STAY | Ten-minute kit/grid follow-up; zero startup/runtime underruns and dropped commands; one-shot hits every second step; locks stored but not applied. Capture: perf-wavex-20260908-023420.log |
| 2026-09-07 | 664c6d3 | 8 kit voices, note/velocity prepared zones, 24 dB WaveX drive, 8 mod slots, SD stream, touch grid | 8 | 48000/48 | 480 MHz | qspi `-O2` | 610.2s (122 windows) | 480000 | 123900 (25.8%) | 337694 (70.3529%) | 29.6471% | 0 | yes | REVIEW | 605 s clean-commit note/velocity resolver run; eight voices, one stream, zero dropped events; metadata logs/perf-wavex-20260908-034526.json |
| 2026-09-08 | 00fdd08 | 8 kit voices, sparse prepared-zone publication, 24 dB WaveX drive, 8 mod slots, SD stream, touch grid | 8 | 48000/48 | 480 MHz | qspi `-O2` | 605.2s (121 windows) | 480000 | 120465 (25.1%) | 331758 (69.1162%) | 30.8838% | 0 | yes | STAY | 605 s clean-commit sparse publication comparison; eight voices, one stream, zero dropped events; metadata logs/perf-wavex-20260908-040257.json |
| 2026-09-08 | 95ac09b | 8 Tracks, 16 populated pads per kit, WaveX 24 dB full drive, 64 mod slots, SD 25MHz stream, touch grid, no file operations | 8 | 48000/48 | 480 MHz | qspi `-O2` | 605.2s (121 windows) | 480000 | 115946 (24.2%) | 337098 (70.2288%) | 29.7712% | 0 | yes | REVIEW | 605 s audio/grid-only run; zero underruns and sequencer queue-drop messages; persistence directory recovery pending; metadata logs/perf-wavex-20260908-053146.json |
| 2026-09-08 | 38b83b0 | 8 Tracks, indexed 16-pad kits, WaveX 24 dB full drive, 64 mod slots, SD 25MHz stream, touch grid, no file operations | 8 | 48000/48 | 480 MHz | qspi `-O2` | 605.2s (121 windows) | 480000 | 118946 (24.8%) | 337649 (70.3435%) | 29.6565% | 0 | yes | REVIEW | 605 s indexed-pad comparison; zero underruns and sequencer queue-drop messages; full persistence gate blocked; metadata logs/perf-wavex-20260908-054919.json |
| 2026-09-08 | 70deebd | 8 Tracks, 16-pad kits, combined WaveX filter retune, 24 dB full drive, 64 mod slots, SD 25MHz stream, touch grid, no file operations | 8 | 48000/48 | 480 MHz | qspi `-O2` | 605.2s (121 windows) | 480000 | 124071 (25.8%) | 328090 (68.3521%) | 31.6479% | 0 | yes | STAY | 605 s combined-retune comparison; zero underruns and sequencer queue-drop messages; full persistence soak remains blocked by original directory; metadata logs/perf-wavex-20260908-060531.json |
| 2026-09-08 | 27b7fd6 | 8 Tracks, 16-pad kits, WaveX 24 dB full drive, 64 mod slots, SD 25MHz stream, touch grid, repeated pattern save/load | 8 | 48000/48 | 480 MHz | qspi `-O2` | 605.2s (121 windows) | 480000 | 123978 (25.8%) | 330933 (68.9444%) | 31.0556% | 0 | yes | STAY | 605 s persistence run after authorized directory preservation/recreation; six save/load cycles; zero underruns, sequencer queue-drop messages and file errors; metadata logs/perf-wavex-20260908-102335.json |
| 2026-09-10 | 3e415cf | 8 Tracks,16-pad kits,pad sound overrides,WaveX24dB full drive,64mod slots,live Instrument/pad cutoff,SD25MHz stream,grid,pattern save/load | 8 | 48000/48 | 480 MHz | qspi `-O2` | 605.2s (121 windows) | 480000 | 124555 (25.9%) | 339751 (70.7815%) | 29.2185% | 0 | yes | REVIEW | 605 s pad-sound baseline; six save/load cycles; zero underruns, sequencer queue drops and file errors; metadata logs/perf-wavex-20260911-011618.json |
| 2026-09-10 | f904032 | 8 Tracks,16-pad kits,pad sound overrides,combined voice filter tuning,WaveX24dB full drive,64mod slots,live Instrument/pad cutoff,SD25MHz stream,grid,pattern save/load | 8 | 48000/48 | 480 MHz | qspi `-O2` | 605.2s (121 windows) | 480000 | 123316 (25.7%) | 333170 (69.4104%) | 30.5896% | 0 | yes | STAY | 605 s matched combined-tuning comparison; six save/load cycles; zero underruns, sequencer queue drops and file errors; metadata logs/perf-wavex-20260911-013012.json |
| 2026-09-12 | 9dc8498 | 8 Tracks; 16-pad kits; 8 mod slots; 24 dB drive; grid; SD stream; live cutoff; pattern files | 8 | 48000/48 | 480 MHz | qspi `-O2` | 610.2s (122 windows) | 480000 | 122000 (25.4%) | 336230 (70.0479%) | 29.9521% | 0 | yes | REVIEW | Clean pre-lock image captured before source edits; 610.2 s; image hash and workload in adjacent JSON. Fresh REVIEW supersedes prior STAY. |
| 2026-09-12 | 9dc8498+ | 8 Tracks; four applied locks per hit; 8 mod slots; 24 dB drive; grid; SD stream; live cutoff; pattern files | 8 | 48000/48 | 480 MHz | qspi `-O2` | 605.2s (121 windows) | 480000 | 137231 (28.6%) | 352288 (73.3933%) | 26.6067% | 0 | yes | REVIEW | Diagnostic lock implementation before moving DSP initialization to startup; image/workload in adjacent JSON; no clean-commit gate claim. |
| 2026-09-12 | 3dee3bf | 8 voices; four applied locks per hit; WaveX 24dB full drive; 64 mod slots; SD streaming; live Track/pad edits; grid; periodic pattern save/load | 8 | 48000/48 | 480 MHz | qspi `-O2` | 605.2s (121 windows) | 480000 | 142765 (29.7%) | 334546 (69.6971%) | 30.3029% | 0 | yes | STAY | Clean 3dee3bf, identical audio image to 5d9683a; startup DSP initialization; eight voices checked after every file-load restart; stopped one-shot voices may finish during load. Capture JSON records image SHA and six file cycles. Earlier 004704 run failed a benchmark voice-count assertion during stopped transport and is not a gate result. |
| 2026-09-12 | 409e40c | Two source maps, 8 Tracks x 16 pads, 64 mod slots, 4 locks per hit, WaveX 24dB/full drive, live cutoff, SD stream, grid, pattern file cycles | 8 | 48000/48 | 480 MHz | qspi `-O2` | 605.2s (121 windows) | 480000 | 151643 (31.6%) | 315322 (65.6921%) | 34.3079% | 0 | yes | STAY | Clean source at capture start; image d020cd6f400c29b10bc01c751f2f4b3865c021533b2dd24ebe42757b3d7bc0b9; full two-source gate; metadata logs/perf-dual-wavex-20260912-020336.json |
| 2026-09-12 | db6f1805e31b82aa61f860721d3be6cd621115e5 | 8 Tracks, 2x16 zones, Env 1-3 and 64 live routes, 4 locks per hit, WaveX 24 dB full drive, stream/grid/file cycles | 8 | 48000/48 | 480 MHz | qspi `-O2` | 605.2s (121 windows) | 480000 | 154075 (32.1%) | 321394 (66.9571%) | 33.0429% | 0 | yes | STAY | Clean source at capture; image SHA256 bf8bd1929024a7a6988d9d68fde64f34151b6e677f17d900edcb9a781023a20e; logs/perf-env-wavex-20260912-025245.json records all maps, envelopes, routes and six file cycles. Frontend-only edits during the fixed-image run. |
| 2026-09-12 | 6ad289694be8590ec53d9e7bb67800d41e90a537 | Eight voices; sixteen voice-owned sine LFOs at20Hz; two sixteen-zone maps per Track;64routes;four locks per hit;WaveX24dB full drive;SDstream;live cutoff;touchgrid;periodic files | 8 | 48000/48 | 480 MHz | qspi `-O2` | 605.2s (121 windows) | 480000 | 169743 (35.4%) | 349837 (72.8827%) | 27.1173% | 0 | yes | REVIEW | Clean source image build-profile-events, SHA256 744c05c6c99ef0393857bc5d34e1254e347cdcbf26b2d92b8addb9328b149cd4. Retried after USB reenumeration using the retained clean pre-flash snapshot; source edits resumed after flashing while the image stayed unchanged. Metadata logs/perf-lfo-wavex-20260912-035853.json records provenance, LFO readbacks, voice counts and file cycles. |
| 2026-09-12 | 8730cfd49a349dd265014baaaa55137d72df38ec | 8 Tracks; sixteen populated pads per kit; step notes 60-75; 8 mod slots per Instrument; four applied locks (cutoff/resonance/pan/pitch) per enabled step; WaveX 24 dB drive 100%; sequencing; SD stream; cutoff updates on all 8 Tracks; per-pad sound overrides on pads 1/5/9/13, live per-pad cutoff edits; eight drum Instruments; sixteen populated pads with choke group 1 per Track; one-shot at every second step; periodic save/load; streaming preview stops for file operations and restarts afterward; touch sequencer grid active with 16-step readback and 25 Hz playhead; during stopped file-load transitions one-shot voices may finish naturally; eight voices required after each restart; two 16-zone oscillator maps per Track with distinct kick PCM; 50/50 mono submix; Oscillator 2 detuned +17 cents; three active envelope sources with independent Env2/Env3 timing; all 64 routes use available sources; sixteen voice-owned sine LFOs at 20 Hz, gate retrigger with 1 ms delay and 3 ms fade; CMSIS sine kernel | 8 | 48000/48 | 480 MHz | qspi `-O2` | 605.2s (121 windows) | 480000 | 147323 (30.7%) | 326842 (68.0921%) | 31.9079% | 0 | yes | STAY | Clean 8730cfd source captured before flash; build-profile-edit image SHA256 81dc208fdccb0dd2a5c78e4b3ea7b69257dbc00c0bcd4d64b4f552d10fe5e64d; metadata logs/perf-lfo-wavex-20260912-043416.json; frontend LFO page source edits continued after capture, flashed firmware unchanged. Identical two-source /16 sine LFO workload; ITCM VoiceLfo::Start and TickModulation placement. Zero underruns/drops; six successful pattern file cycles. |
| 2026-09-12 | 328a4193fce09de9070f2f76642705233b0487eb | 8 voices; held Instrument sound edits; two oscillator maps; Env 1-3; two per-voice LFOs; 64 routes; four locks per hit; WaveX 24 dB full drive; SD stream; periodic save/load | 8 | 48000/48 | 480 MHz | qspi `-O2` | 605.2s (121 windows) | 480000 | 158319 (33.0%) | 341416 (71.1283%) | 28.8717% | 0 | yes | REVIEW | Clean held-note callback checkpoint; REVIEW requires callback optimization before further scope |
| 2026-09-12 | 5466a96bd01b6c1af5c161fe56ad824904e56471 | 8 voices; held Instrument sound edits; two oscillator maps; Env 1-3; two per-voice LFOs; 64 routes; four locks per hit; WaveX 24 dB full drive; SD stream; periodic save/load | 8 | 48000/48 | 480 MHz | qspi `-O2` | 605.2s (121 windows) | 480000 | 153509 (32.0%) | 331609 (69.0852%) | 30.9148% | 0 | yes | STAY | Clean filter snapshot cache repeat; image SHA256 e598775059836ad6a95cc0675a6fcf10b9d9e3ecfde4cdd54acffca1fb96a91f; capture logs/perf-held-wavex-20260912-053400.log and JSON metadata; five file cycles, 386 live-edit cycles; accepted STAY, one-hour phase soak remains open |
| 2026-09-12 | 1a2eb5ee714e78d5cc89cdbdde4ec290f7eb6341 | 8 Tracks; two 16-zone oscillator maps; 64 routes; four locks per hit; WaveX 24 dB drive 100%; sixteen sine LFOs at 20 Hz; Env 1-3; SD stream; touch grid 25 Hz; all Tracks HP then alternating HP/Notch live filter edits on rotating Tracks | 8 | 48000/48 | 480 MHz | qspi `-O2` | 610.2s (122 windows) | 480000 | 154101 (32.1%) | 333546 (69.4887%) | 30.5113% | 0 | yes | STAY | Clean filter-mode gate; accepted STAY, one-hour phase soak and polyphony gate remain open |
| 2026-09-12 | d891d3c7ed2ee95991910c806db97bf41ed5e4ec | 8 Tracks; two 16-zone oscillator maps; 64 routes; four locks per hit; WaveX 24 dB full drive; sixteen sine LFOs at 20 Hz; Env 1-3; SD stream; touch grid 25 Hz; HP/Notch filter modes; voiceLFO2 to resonance depth 8000 S-curve on slot 8 of each Track | 8 | 48000/48 | 480 MHz | qspi `-O2` | 610.2s (122 windows) | 480000 | 157210 (32.8%) | 335634 (69.9237%) | 30.0763% | 0 | yes | STAY | Clean resonance matrix gate; accepted STAY, near-70% threshold; one-hour phase soak remains open |
| 2026-09-12 | 6a58a7bbe5438691d0347e1755e2e78f89299e71 | 8 Tracks; two 16-zone oscillator maps; 64 routes; four locks per hit; WaveX 24 dB full drive; sixteen sine LFOs at 20 Hz; Env 1-3; SD stream; touch grid 25 Hz; HP/Notch filter modes; LFO1 to OSC1_PITCH and LFO2 to OSC2_PITCH on every Track | 8 | 48000/48 | 480 MHz | qspi `-O2` | 605.2s (121 windows) | 480000 | 159773 (33.3%) | 335710 (69.9396%) | 30.0604% | 0 | yes | STAY | Clean oscillator-pitch gate; accepted STAY near 70%; one-hour phase soak remains open |
| 2026-09-12 | 63cf37dca45e39ed6e511077b36fdf8aed46bb73 | 8 voices; held Instrument sound edits; two oscillator maps; Env 1-3; two per-voice LFOs; 64 routes; four locks per hit; WaveX 24 dB full drive; SD stream; periodic save/load | 8 | 48000/48 | 480 MHz | qspi `-O2` | 605.2s (121 windows) | 480000 | 164388 (34.2%) | 339017 (70.6285%) | 29.3715% | 0 | yes | REVIEW | Rejected candidate 2; clean setup-cache trial is REVIEW versus accepted 69.9396% baseline; do not adopt |
| 2026-09-13 | e581418d279ef91f6c8002d0ed9f086f926f5aa6 | 8 voices; held Instrument sound edits; two oscillator maps; Env 1-3; two per-voice LFOs; 64 routes; four locks per hit; WaveX 24 dB full drive; SD stream; periodic save/load; four cached modulation mappings | 8 | 48000/48 | 480 MHz | qspi `-O2` | 605.2s (121 windows) | 480000 | 163923 (34.2%) | 336380 (70.0792%) | 29.9208% | 0 | yes | REVIEW | Rejected candidate 3; clean modulation-cache trial is REVIEW versus accepted 69.9396% baseline; do not adopt |
| 2026-09-13 | 131313ab0df03c704258fdd967bbdbdb6efd74f0 | 8 voices; held Instrument sound edits; two oscillator maps; Env 1-3; two per-voice LFOs; 64 routes; four locks per hit; WaveX 24 dB full drive; SD stream; periodic save/load; specialized single/dual-source render loops | 8 | 48000/48 | 480 MHz | qspi `-O2` | 605.2s (121 windows) | 480000 | 162371 (33.8%) | 338011 (70.4190%) | 29.5810% | 0 | yes | REVIEW | Rejected candidate 4; clean render-loop specialization trial is REVIEW versus accepted 69.9396% baseline; do not adopt; single-baseline comparison |
| 2026-09-13 | 6a58a7bbe5438691d0347e1755e2e78f89299e71 | Unchanged accepted oscillator-pitch baseline repeat 1; 8 voices; held sound edits; two oscillator maps; Env 1-3; two per-voice LFOs; 64 routes; four locks per hit; WaveX 24 dB full drive; SD stream; periodic save/load | 8 | 48000/48 | 480 MHz | qspi `-O2` | 605.2s (121 windows) | 480000 | 159767 (33.3%) | 325684 (67.8508%) | 32.1492% | 0 | yes | STAY | Unchanged baseline repeat 1; zero underruns/drops and console RX dropped bytes 0; original binary retained without rebuild |
| 2026-09-13 | 6a58a7bbe5438691d0347e1755e2e78f89299e71 | Unchanged accepted oscillator-pitch baseline repeat 2; 8 voices; held sound edits; two oscillator maps; Env 1-3; two per-voice LFOs; 64 routes; four locks per hit; WaveX 24 dB full drive; SD stream; periodic save/load | 8 | 48000/48 | 480 MHz | qspi `-O2` | 605.2s (121 windows) | 480000 | 159765 (33.3%) | 336606 (70.1262%) | 29.8738% | 0 | yes | REVIEW | Unchanged baseline repeat 2; zero underruns/drops and console RX dropped bytes 0; original binary retained without rebuild |
| 2026-09-13 | 6ae93efe142776b1c00ebc35ea07648946d8b450 | Unchanged accepted ITCM profiling-control baseline repeat 1; 8 voices; held sound edits; two oscillator maps; Env 1-3; two per-voice LFOs; 64 routes; four locks per hit; WaveX 24 dB full drive; SD stream; periodic save/load | 8 | 48000/48 | 480 MHz | qspi `-O2` | 605.2s (121 windows) | 480000 | 148248 (30.9%) | 312790 (65.1646%) | 34.8354% | 0 | yes | STAY | Same accepted image SHA256 `52fb2148…`; 376 live edits, five file cycles, zero audio underruns and console RX dropped bytes 0; metadata `logs/perf-itcm-baseline-repeat1-wavex-20260913-043026.json` |
| 2026-09-13 | 6ae93efe142776b1c00ebc35ea07648946d8b450 | Unchanged accepted ITCM profiling-control baseline repeat 2; 8 voices; held sound edits; two oscillator maps; Env 1-3; two per-voice LFOs; 64 routes; four locks per hit; WaveX 24 dB full drive; SD stream; periodic save/load | 8 | 48000/48 | 480 MHz | qspi `-O2` | 605.2s (121 windows) | 480000 | 148233 (30.9%) | 308425 (64.2552%) | 35.7448% | 0 | yes | STAY | Same accepted image SHA256 `52fb2148…`; 376 live edits, five file cycles, zero audio underruns and console RX dropped bytes 0; metadata `logs/perf-itcm-baseline-repeat2-wavex-20260913-044230.json` |
| 2026-09-13 | 6ae93efe142776b1c00ebc35ea07648946d8b450 | 8 voices; held Instrument sound edits; two oscillator maps; Env 1-3; two per-voice LFOs; 64 routes; four locks per hit; WaveX 24 dB full drive; SD stream; periodic save/load; Callback and modulation evaluation in named ITCM | 8 | 48000/48 | 480 MHz | qspi `-O2` | 605.2s (121 windows) | 480000 | 148248 (30.9%) | 306291 (63.8106%) | 36.1894% | 0 | yes | STAY | Accepted ITCM placement gate; clean full run with fixed O2 profiler, zero audio underruns and zero console RX dropped bytes; ITCM placement adopted; one-hour phase soak remains open |
| 2026-09-13 | 26132d4b507f431af25a0caa08aa8ef4e85daa83 | 8 voices; two oscillator maps; Env 1-3; two LFOs per voice; 64 routes; four locks per hit; WaveX 24 dB full drive; SD stream; live edits; grid; periodic save/load; Cutoff cache trial 1 | 8 | 48000/48 | 480 MHz | qspi `-O2` | 605.2s (121 windows) | 480000 | 146054 (30.4%) | 315354 (65.6988%) | 34.3012% | 0 | yes | STAY | Cutoff cache trial 1; not adopted; 376 live edits and five file cycles; zero audio underruns and console RX dropped bytes; metadata logs/perf-itcm-dsp1-wavex-20260913-050343.json |
| 2026-09-13 | 26132d4b507f431af25a0caa08aa8ef4e85daa83 | 8 voices; two oscillator maps; Env 1-3; two LFOs per voice; 64 routes; four locks per hit; WaveX 24 dB full drive; SD stream; live edits; grid; periodic save/load; Cutoff cache trial 2 | 8 | 48000/48 | 480 MHz | qspi `-O2` | 605.2s (121 windows) | 480000 | 146075 (30.4%) | 316824 (66.0050%) | 33.9950% | 0 | yes | STAY | Cutoff cache trial 2; not adopted; 376 live edits and five file cycles; zero audio underruns and console RX dropped bytes; metadata logs/perf-itcm-dsp1-repeat-wavex-20260913-051604.json |
| 2026-09-13 | 79802233dd806733956907c089e788d2dd96a764 | 8 voices; two oscillator maps; Env 1-3; two LFOs per voice; 64 routes; four locks per hit; WaveX 24 dB full drive; SD stream; live edits; grid; periodic save/load; Envelope/LFO setup cache | 8 | 48000/48 | 480 MHz | qspi `-O2` | 605.2s (121 windows) | 480000 | 151111 (31.5%) | 316707 (65.9806%) | 34.0194% | 0 | yes | STAY | Envelope/LFO setup cache; not adopted; 376 live edits and five file cycles; zero audio underruns and console RX dropped bytes; metadata logs/perf-itcm-dsp2-wavex-20260913-053214.json |
| 2026-09-13 | af2804eb160a7d021b9d5315fa24ce28a5745ae5 | 8 voices; two oscillator maps; Env 1-3; two LFOs per voice; 64 routes; four locks per hit; WaveX 24 dB full drive; SD stream; live edits; grid; periodic save/load; modulation exponent cache | 8 | 48000/48 | 480 MHz | qspi `-O2` | 610.2s (122 windows) | 480000 | 147942 (30.8%) | 312215 (65.0448%) | 34.9552% | 0 | yes | STAY | Modulation cache trial 1; adopted average gain, no peak gain claimed; 376 live edits and five file cycles; zero audio underruns and console RX dropped bytes; metadata logs/perf-itcm-dsp3-wavex-20260913-054739.json |
| 2026-09-13 | af2804eb160a7d021b9d5315fa24ce28a5745ae5 | 8 voices; two oscillator maps; Env 1-3; two LFOs per voice; 64 routes; four locks per hit; WaveX 24 dB full drive; SD stream; live edits; grid; periodic save/load; modulation exponent cache | 8 | 48000/48 | 480 MHz | qspi `-O2` | 610.2s (122 windows) | 480000 | 147957 (30.8%) | 310493 (64.6860%) | 35.3140% | 0 | yes | STAY | Modulation cache trial 2; adopted average gain, no peak gain claimed; 376 live edits and five file cycles; zero audio underruns and console RX dropped bytes; metadata logs/perf-itcm-dsp3-repeat-wavex-20260913-060007.json |
| 2026-09-13 | 59783fec3a22296b68081d14c7e4af3202112103 | 8 voices; two oscillator maps; Env 1-3; two LFOs per voice; 64 routes; four locks per hit; WaveX 24 dB full drive; SD stream; live edits; grid; periodic save/load; accepted modulation cache plus specialized render loops | 8 | 48000/48 | 480 MHz | qspi `-O2` | 605.2s (121 windows) | 480000 | 151174 (31.5%) | 317518 (66.1496%) | 33.8504% | 0 | yes | STAY | Not adopted; higher average and peak than accepted modulation-cache pair; 376 live edits, five file cycles, zero audio underruns and console RX dropped bytes; metadata logs/perf-itcm-dsp4-wavex-20260913-061613.json |
| 2026-09-16 | 8714ad0+ | 8 Mono voices, two oscillators, Ladder, locks, stream, file cycles | 8 | 48000/48 | 480 MHz | qspi `-O2` | 605.2s (121 windows) | 480000 | 176656 (36.8%) | 319229 (66.5060%) | 33.4940% | 0 | yes | STAY | Stereo channel checkpoint; unchanged Daisy image 8665204064c8; verification working tree dirty; see 2026-09-16 evidence notes |
| 2026-09-16 | 8714ad0+ | 4 stereo voices, two oscillators, Ladder, locks, stream, file cycles | 4 | 48000/48 | 480 MHz | qspi `-O2` | 605.2s (121 windows) | 480000 | 126070 (26.3%) | 241636 (50.3408%) | 49.6592% | 0 | yes | COMFORTABLE | Stereo channel checkpoint; unchanged Daisy image 8665204064c8; verification working tree dirty; see 2026-09-16 evidence notes |
| 2026-09-16 | 8714ad0+ | 2 stereo + 4 Mono voices, two oscillators, Ladder, locks, stream, file cycles | 6 | 48000/48 | 480 MHz | qspi `-O2` | 605.3s (121 windows) | 480000 | 151756 (31.6%) | 276542 (57.6129%) | 42.3871% | 0 | yes | COMFORTABLE | Stereo channel checkpoint; unchanged Daisy image 8665204064c8; verification working tree dirty; see 2026-09-16 evidence notes |
| 2026-09-18 | 3341de1d03633e4cbe648cc4ebf51eceafc85310+ | HV-019 baseline: 8 Mono voices, dual oscillators, ladder/drive, modulation, locks, sequencer, stereo streaming, Pattern saves/loads | 8 | 48000/48 | 480 MHz | qspi `-O2` | 610.2s (122 windows) | 480000 | 175783 (36.6%) | 336019 (70.0040%) | 29.9960% | 0 | yes | REVIEW | Replacement-card pre-group baseline; profile SHA256 778b0c77d07ae328733568199b41b1e69ab9960c49b76723fecacaf32b41242f; HV-019a partial, other mixes and burst tests pending. |
| 2026-09-18 | 3341de1d03633e4cbe648cc4ebf51eceafc85310+ | 8 Mono; LFO configuration cache; dual oscillators, ladder, modulation, locks, stream and file operations | 8 | 48000/48 | 480 MHz | qspi `-O2` | 610.4s (122 windows) | 480000 | 178111 (37.1%) | 339743 (70.7798%) | 29.2202% | 0 | yes | REVIEW | LFO-only candidate; SHA256 ff8d8c2e5d597c2a4406027fa6d24ff88fac55d1b77b9dc8820203ba95b7024d; 10 Pattern save/load cycles; retain REVIEW peak including full-load transition. |
| 2026-09-19 | 3341de1d03633e4cbe648cc4ebf51eceafc85310+ | 8 Mono dual-osc ladder; live note groups, pitch table, LFO cache and ITCM preparation | 8 | 48000/48 | 480 MHz | qspi `-O2` | 610.5s (122 windows) | 480000 | 174512 (36.4%) | 338778 (70.5787%) | 29.4213% | 0 | yes | REVIEW | SHA256 386259b62c24a2dd338e441026be99b939b739fd3729fe1655fb830a29eb0e5c; logs/stereo-0-ladder-20260919-033711.json; ten Pattern save/load cycles; startup separately 348202 cycles |
| 2026-09-19 | dbd1ebf5afb1dd1cbab8af857e18e97a685e1e39+ | Sequencer placement control; 8 Mono dual-osc ladder, modulation, locks, SD and Pattern cycles | 8 | 48000/48 | 480 MHz | qspi `-O2` | 605.2s (121 windows) | 480000 | 176232 (36.7%) | 341506 (71.1471%) | 28.8529% | 0 | yes | REVIEW | Daisy SHA256 d92696779f82dd17d855f6e2ef7e84ff6803e1b609a7b249789b376e77578609; seq-control-boot.log retains startup; no scheduler placement annotations |
| 2026-09-19 | dbd1ebf5afb1dd1cbab8af857e18e97a685e1e39+ | Sequencer ITCM; 8 Mono dual-osc ladder, modulation, locks, SD and Pattern cycles | 8 | 48000/48 | 480 MHz | qspi `-O2` | 605.2s (121 windows) | 480000 | 168675 (35.1%) | 310836 (64.7575%) | 35.2425% | 0 | yes | STAY | Daisy SHA256 f6c8a1957f89e08a590d989462aac553dd8cfd3a559914ba532068b8bb3c04fa; setup 316762 cycles; 9 confirmed file cycles; harness failed on missing Back ACK in cycle 10 despite logged navigation; DWT capture valid, acceptance incomplete; unchanged-control repeat reproduced higher costs; phase gate open |
| 2026-09-20 | dbd1ebf5afb1dd1cbab8af857e18e97a685e1e39+ | Two stereo plus four Mono; two oscillators, ladder, modulation, locks, sequencing, streaming, live edits and ten Pattern save/load cycles | 6 | 48000/48 | 480 MHz | qspi `-O2` | 605.3s (121 windows) | 480000 | 144912 (30.2%) | 268865 (56.0135%) | 43.9865% | 0 | yes | COMFORTABLE | Daisy f6c8a195 / ESP32 78c63611; full workflow passed, zero stream underruns. Setup/session peak 272900 cycles (56.85%). Dirty-tree evidence; other mixes, bursts, latency and one-hour soak remain open. |
| 2026-09-20 | dbd1ebf+ | 61-minute full-channel mix rotation, two oscillators, ladder, modulation, locks, streaming, live edits and 61 Pattern cycles | 8 | 48000/48 | 480 MHz | qspi `-O2` | 3666.1s (733 windows) | 480000 | 149634 (31.2%) | 358030 (74.5896%) | 25.4104% | 0 | yes | REVIEW | HV-005/HV-019: zero stream underruns; final transition peak requires REVIEW; Daisy bbb29c9e, ESP32 82fbc618 |
| 2026-09-20 | dbd1ebf+ | Two four-layer Mono notes, sequencer plus repeated MIDI fan-out, two oscillators, ladder, modulation, locks, streaming, live edits, ten Pattern cycles | 8 | 48000/48 | 480 MHz | qspi `-O2` | 605.2s (121 windows) | 480000 | 169034 (35.2%) | 274341 (57.1544%) | 42.8456% | 0 | yes | COMFORTABLE | HV-019: 504 injected MIDI bursts; Daisy bbb29c9e, ESP32 82fbc618; no physical MIDI/listening claim |
| 2026-09-20 | dbd1ebf+ | One four-layer stereo note, sequencer plus repeated MIDI fan-out, two oscillators, ladder, modulation, locks, streaming, live edits, ten Pattern cycles | 4 | 48000/48 | 480 MHz | qspi `-O2` | 605.5s (121 windows) | 480000 | 121146 (25.2%) | 208760 (43.4917%) | 56.5083% | 0 | yes | COMFORTABLE | HV-019: 505 injected MIDI bursts; Daisy bbb29c9e, ESP32 82fbc618; no physical MIDI/listening claim |
| 2026-09-20 | dbd1ebf+ | 16 Tracks x 4 Mono layers, same-frame batch, dual osc, ladder, modulation, locks, stream and Pattern files | 8 | 48000/48 | 480 MHz | qspi `-O2` | 605.9s (121 windows) | 480000 | 169698 (35.4%) | 316812 (66.0025%) | 33.9975% | 0 | yes | STAY | ac4f254f candidate; 10 Pattern cycles, zero stream underruns; mixed-channel final-image soak pending |
| 2026-09-20 | dbd1ebf+ | Rapid full-channel stereo/Mono rotation every ten seconds, two oscillators, ladder, modulation, locks, streaming, live edits and ten Pattern cycles | 8 | 48000/48 | 480 MHz | qspi `-O2` | 605.2s (121 windows) | 480000 | 145494 (30.3%) | 287832 (59.9650%) | 40.0350% | 0 | yes | COMFORTABLE | Batched admission candidate ac4f254f, ESP32 82fbc618; rapid transitions only, final-image one-hour soak remains open |
| 2026-09-21 | 7fbee5ed+ | Sample edit baseline: 4 stereo, 2 oscillators, ladder/modulation/locks, 16-Track bursts, SD audition and Pattern I/O; 1s loop, crossfade absent | 4 | 48000/48 | 480 MHz | qspi `-O2` | 606.2s (121 windows) | 480000 | 138670 (28.9%) | 320513 (66.7735%) | 33.2265% | 0 | yes | STAY | Pre-crossfade baseline only. SHA256 4adb9f177a1048ccbc66ac9d0c3f22ca995ffe2ba05b0f84b2724f2f820d1ab4; HV-026 candidate comparison remains open. |
| 2026-12-10 | 611efd74 | 8 Mono voices, one oscillator (current architecture); full-drive 24 dB ladder; 8 routes incl. extended destinations; four locks per step; live lock recording; MIDI expression and Mono held-key bursts; arp; 20 s internal recording; 512-frame loop, 20 ms crossfade; SD audition; Pattern save/load | 8 | 48000/48 | 480 MHz | qspi `-O2` | 610.2s (122 windows) | 480000 | 194579 (40.5%) | 297270 (61.9312%) | 38.0688% | 0 | yes | STAY | Combined 2.C workload on the current one-oscillator architecture; see "Combined 2.C capacity gate — 2026-12-10" |
| 2026-12-10 | 611efd74 | 8 Mono voices, one oscillator (current architecture); full-drive 24 dB SVF; 8 routes incl. extended destinations; four locks per step; live lock recording; MIDI expression and Mono held-key bursts; arp; 20 s internal recording; 512-frame loop, 20 ms crossfade; SD audition; Pattern save/load | 8 | 48000/48 | 480 MHz | qspi `-O2` | 610.2s (122 windows) | 480000 | 180189 (37.5%) | 280552 (58.4483%) | 41.5517% | 0 | yes | COMFORTABLE | Combined 2.C workload on the current one-oscillator architecture; see "Combined 2.C capacity gate — 2026-12-10" |

## Sample channel selection — diagnostic screen, 2026-09-21

Two isolated 40-second screens exercised eight render channels (four stereo
voices), both oscillators, ladder filtering, eight modulation routes, four
locks, sequencing, 16-Track/four-layer note bursts and SD audition. The source
was `/03 Lips of Ashes.wav`, with a 512-frame loop and 20 ms crossfade setting
(effective overlap 256 frames). Both images used QSPI, `-O2`, 480 MHz,
48 kHz / 48-frame blocks and ordinary DWT profiling without callback-detail
instrumentation.

| Image | DWT windows | Average cycles / budget | Peak cycles / budget | Sampled underruns / drops |
|---|---:|---:|---:|---:|
| Before channel selection, `a4b9981c1d14f86d36053731e00c9cecca311ba022bd06edf91056a7e3f08ea0` | 8 | 191,779.87 / 39.9541% | 293,980 / 61.2458% | 0 / 0 |
| Channel selection candidate, `081cbdb317abba2740fe2d8a28dc7609245bac4577763f702a9d0cd7e59d9be0` | 8 | 206,115.88 / 42.9408% | 291,641 / 60.7585% | 0 / 0 |

Evidence: `logs/stereo-4-ladder-20260921-044100.{log,json}` and
`logs/stereo-4-ladder-20260921-044740.{log,json}`. The baseline used the prior
narrow-bus SD settings; the candidate used the restored wider/faster settings.
This limits attribution of the difference. Average cost increased; no
optimization claim is made. These runs ended before the first 60-second file
cycle, and are **not capacity or soak passes**. HV-001's current write failure
blocks a clean file-inclusive acceptance run; HV-019, HV-026d and HV-027d remain
open. Selected-channel functional checks are recorded in HV-027.

The first candidate attempt stopped during setup on a pre-existing cumulative
dropped-event count of one after the functional tests
(`logs/stereo-4-ladder-20260921-044528.json`). It is excluded. A fresh reset
preceded the isolated candidate run; two initial harness starts before USB tty
re-enumeration produced no timing evidence. Normal firmware is restored after
measurement.

## MIDI expression — diagnostic screen, 2026-09-21

Eight render channels / four stereo groups, 16 Tracks × four prepared layers,
both oscillators, full-drive 24 dB ladder, three envelopes, two voice LFOs,
eight routes, four locks, 512-frame loop / 20 ms requested crossfade, streamed
49 MB source and live filter edits. The same script/40-second measurement
window follows each setup; no file cycle is reached before 60 seconds.
SD starts at 25 MHz / 4-bit in both images. This is a per-change continuation
screen, not a full workload/one-hour phase gate.

| Image / scenario | Mean callback cycles | Peak cycles | Peak block budget | Evidence |
|---|---:|---:|---:|---|
| Before MIDI expression | 205,971.68 | 289,092 | 60.2275% | `logs/stereo-4-ladder-20260921-100224.{log,json}` |
| Candidate, matched unchanged routes | 205,436.07 | 296,349 | 61.7394% | `logs/stereo-4-ladder-20260921-100631.{log,json}` |
| Candidate, varying CC1/pressure | 203,845.60 | 295,378 | 61.5371% | `logs/stereo-4-ladder-20260921-100917.{log,json}` |

Eight reporting windows in each run, mean weighted by callback count, zero
sampled stream underruns and dropped replies. The active-expression run
replaces two routes with Mod Wheel → Cutoff and Pressure → OSC1 pitch and
injects both through the ESP32 parser/forwarder. Its different signal path is
functional stress evidence, not an optimization comparison.

Baseline Daisy SHA256:
`081cbdb317abba2740fe2d8a28dc7609245bac4577763f702a9d0cd7e59d9be0`;
candidate profiling Daisy:
`97d33a08cc185b30afe28cc8b2372d7e63a28fa1b1a87b847d010a600cfa59a8`.
Baseline ESP32 `36aa058a2cfbe77da5a922e93de1902766a51706ed7f94a711976319b4a6f93c`;
candidate ESP32 `e647e9145cdd0c52dc6e4979bbb31588cb6d9ce729b52c45600358acb1cfc98b`.
Sources are the working tree over `7fbee5ed21d189ae0e762f27db5b86de6630712f`;
image hashes identify the measured builds. Profiling is disabled in the final
functional image. Physical MIDI, listening, file-inclusive load and full soak
acceptance remain in HV-028 and the existing callback gate.


## 2026-09-26 — Manual Scene recall

Feature measurement, not an optimization or capacity acceptance. Baseline is
committed `e2d4287`; candidate is the Scene recall implementation over that
commit. Both use QSPI, `-O2`, profiling ON/detail OFF, UART, 480 MHz, 48 kHz and
48-frame blocks. Four Tracks hold note 60 on the same resident PCM16 stereo
`/Drums/Loops/loop15_3.wav.wav`, looping with default sound settings. Load and
admission windows are excluded from the steady samples.

| Screen | Profiled blocks | Weighted average cycles | Maximum cycles | Deadline used |
|---|---:|---:|---:|---:|
| Before, steady four stereo voices | 15,004 | 84,698 | 113,329 | 23.6102% |
| After, steady four stereo voices | 15,004 | 91,291 | 115,152 | 23.9900% |
| After, 40 acknowledged stopped recalls | 20,006 | 86,789 | 132,004 | 27.5008% |

The recall screen alternates two snapshots across all 16 Track gains/pans/mutes;
its different mute/gain state and UI polling make it functional stress evidence,
not a like-for-like optimization comparison. All screens reported four active
voices and zero sampled audio underruns. The steady average grew about 7.8%;
no performance improvement is claimed. UART TX-queue-full logs during the
broader session leave delivery/soak acceptance open.

Linker regions (baseline → candidate): AXI SRAM 502,736 → 503,216 bytes;
ITCM 35,088 → 41,016 bytes; QSPI 380,296 → 382,008 bytes. DTCM remains 62,208
bytes. Moving the mix tick after transport-command processing and adding
recall/ramp code increases the callback's compiled footprint. The candidate's
AXI SRAM use is 95.98%; the remaining memory/headroom pass stays on the roadmap.

SHA256 identities of the measured images:

- Baseline Daisy: `2fede9c3b99063e126976ea085320168207a2a72f74e8da07cb58e63c2f4847c`.
- Candidate Daisy: `5d5e866f146e9756eea30f297cf438696417255bd8c5696038afd09089ce9ce8`.
- ESP32 for both screens and HIL: `4a7d6aabb0def5fdb980bf948aca51597e8a9f24ce4ff139afa746ddb56285cc`.

The selected two-board Scene Store/edit/Recall/Stop-cancel test passed in
16.25 seconds. Host tests separately cover non-integral bar/frame boundaries,
tempo changes and seek cancellation. No physical listening, external-clock
latency, maximum modulation load, SD streaming or one-hour soak was established.
HV-040 retains those checks; previous **85.3713%** and **86.5040%** capacity
findings remain open. Raw local artifacts are
`build/scene-{before,after,active}-dwt.log` and `build/scene-final-hil.log`.

## 2026-09-27 — Combined-load deadline breach and peak attribution

Firmware source: clean `4bd8129` on both boards. Persistent QSPI `-O2`,
480 MHz, 48 kHz, 48-frame blocks, UART. USB import was **inactive** throughout;
these are callback diagnostics after the resident-import implementation, not
USB throughput/concurrency acceptance or an A/B regression claim.

The existing `bench_stereo_channels.py` ran eight Mono voices with two
oscillators, full-drive 24 dB ladder, eight modulation routes including the
extended destinations, sequencer locks, live lock recording, MIDI expression
and Mono held-key bursts, arpeggiator, 20 seconds of internal recording, a
512-frame loop with requested 20 ms crossfade, streamed audition and a Pattern
save/load cycle. Arguments shared by the three runs:

```sh
python3 scripts/bench_stereo_channels.py --stereo 0 --topology ladder \
  --crossfade-ms 20 --loop-frames 512 --midi-expression --midi-bursts \
  --mono-keys --extended-modulation --live-lock-recording --arpeggiator \
  --record-source 3 --seconds <610-or-90> --image <profile-image> --commit 4bd8129
```

| Screen | Profiled blocks / windows | Weighted mean cycles | Whole-callback maximum | Deadline used |
|---|---:|---:|---:|---:|
| Detail OFF; original USB priorities | 110,756 / 22 | 328,989.00 | 585,022 | **121.8796%** |
| Detail ON; original USB priorities | 90,915 / 18 | 343,740.22 | 607,870 | 126.6396% |
| Same detail image; USB debug priority 8 | 96,066 / 19 | 343,015.68 | 630,353 | 131.3235% |

The first run requested 610 seconds but was deliberately interrupted after
repeated deadline breaches (110.756 seconds of profiled blocks). The two
90-second diagnostic scripts completed their functional assertions. Their
`result=passed` means those assertions passed, **not callback capacity**.
All sampled stream-underrun and console RX-drop counters remained zero; UART
TX-queue saturation was present (maximum cumulative `txfull`: 251, 253, 503;
the last two runs share a boot). There were 36,146 unconditional `WAV loop:`
lines in the first capture. Zero sampled stream underruns do not negate a
callback deadline breach or prove audible stability.

### Same-block attribution and interrupt experiment

Live NVIC reads confirmed audio DMA priority 5 and USB FS debug/CDC priority 0.
The experiment changed only USB FS / EP1 IN / EP1 OUT to priority 8 through SWD
between runs; a post-run read confirmed those values. Audio stayed at 5.
Normal firmware and original priorities were restored afterward. No production
priority change was made. The lower-priority run still exceeded the deadline:
USB preemption alone cannot explain these peaks. One trial per configuration
does not establish a performance improvement or regression from the priority
change; event alignment, memory stalls and detailed instrumentation also matter.

Each column below belongs to one winning detailed callback, not a sum of
independent zone maxima. Both blocks recorded 34 shared batch-trigger scope
calls, 20 zone-resolution scopes, eight lock scopes and 15 nested voice starts.
**Attribution correction:** the old `seq_trigger` name covered both live and
sequenced admission/start scopes; its count is not a sequencer/arp event count.
It overlaps live-note queue time, so the original disjoint-stage description
and derived unmarked remainder were incorrect. Raw total/peak timings stand.

| Inclusive stage (overlaps possible) | USB priority 0: block 140,698 / window 29 | USB priority 8: block 287,839 / window 58 |
|---|---:|---:|
| Live-note queue | 125,713 | 128,589 |
| Controls | 5,269 | 4,536 |
| Sequencer commands | 393 | 800 |
| Sequencer tick | 64,083 | 64,519 |
| Zone resolution | 28,688 | 29,221 |
| Parameter locks | 20,509 | 19,865 |
| Shared batch admission/start | 154,210 | 157,604 |
| Modulation | 26,538 | 26,445 |
| Rendering | 154,957 | 155,993 |
| **Detailed total** | **607,689** | **629,322** |

Nested voice-start costs were 42,785 / 44,602 cycles; do not add them again.
The detailed total excludes its peak-publication and outer-profiler epilogue.
Existing scopes attribute elapsed stage time, including any preemption; they
do not identify IRQ-handler time separately or measure delay before callback
entry. The follow-up diagnostic below adds overlap and exclusive stage data;
true event-to-IRQ entry latency, burst work and loop-log pressure remain open.

### Static memory and remaining acceptance

The normal image uses AXI SRAM **510,464 / 524,288 bytes (97.36%)**, leaving
**13,824 bytes** of static margin. The detail-OFF profiling image uses 511,528
bytes, leaving 12,760. Normal-image DTCM static state is 62,208 bytes, ITCM
40,952, DMA D2 22,268 and CPU D2 143,648. These are linker measurements, not
runtime heap/stack high-water or USB-host allocation acceptance. Actual import
memory/throughput and controller timing remain HV-042.

The older **85.3713% / 86.5040%** findings remain open. This combined workload
adds a deadline-breaching diagnostic; it does not complete the ten-minute or
one-hour gates, justify new callback load, validate other channel mixes,
measure physical MIDI/interrupt-entry latency, or establish listening/recovery
acceptance. HV-019 remains partial; the roadmap retains remediation and backend
migration planning.

Image SHA256 identities:

- Normal Daisy (restored): `892e95fff9831d13ed368e6cb3f58ba9f91a0c5be01c026445052e30d095ac87`.
- Daisy detail OFF: `e83ae69776d668a41e1f25c13a89b29479d3ffaf365eb307da9559fb8add8388`.
- Daisy detail ON, both priority trials: `72ff07635b60b463edf6b8b976ae4be7a19154aedfea12d6adb0d234b8fe9027`.
- ESP32 throughout: `23b209e5bb09183379a3be9414e18b5ea20edff38f5e830f831cf059806fed29`.

Raw local evidence: `logs/stereo-0-ladder-20260927-{210133,210617,210929}.{log,json}`;
NVIC snapshots `build/usb-resident-{nvic,usb-priority-experiment,priority-after}.log`;
link sections `build/usb-resident-elf-sections.log`. An earlier attempt failed
before sample setup when Daisy UART RX recovery remained stuck after frontend
flashing; resetting the idle Daisy recovered the link. That attempt supplies no
load evidence (`build/usb-resident-headroom-run.log`). Reboot/recovery remains open.

## 2026-09-27 — Direct IRQ overlap and exclusive stage attribution

Source `f71ebcd` plus the callback-IRQ diagnostic change in this commit. The
same combined workload above ran for **90.146 seconds**, with 115 injected MIDI
bursts and one Pattern save/load cycle. Functional assertions passed; sampled
stream underruns and console RX drops stayed zero, while cumulative `txfull`
reached 239. USB import remained inactive. Evidence:
`logs/stereo-0-ladder-20260927-213638.log` / `.json`, extracted same-block records
`logs/irq-attribution-peaks.json`, and `logs/irq-attribution-nvic.log`.

The 18 foreground profiling windows cover 91,055 blocks: weighted mean
**340,665.04 cycles**, outer callback maximum **601,557 cycles (125.3244%)**.
This is diagnostic timing, not a performance comparison against the previous
image: wrappers, exclusive-scope accounting and snapshot layout add overhead.
It does not close capacity acceptance.

The largest detailed record is window 25 / block 124,699, **601,322 cycles**.
Its seven USB FS/CDC interrupts (exception 117 / IRQn 101) consumed **48,177
exclusive cycles (100.369 µs)** within that callback. IRQ-to-callback dispatch
was 9,835 cycles. Rendering occupied 315,905 cycles across two slices and
modulation 76,454 across two slices; those elapsed scopes include preemption.
Never add IRQ time to them. The largest recorded IRQ overlap across the winning
blocks was 51,575 cycles in window 15.

Window 23 / block 113,449 reached **578,534 cycles (120.5279%)** with **zero
recorded overlapping handlers and zero overflow**. Its costs illustrate the
corrected accounting:

| Stage | Inclusive cycles | Exclusive cycles | Scope calls |
|---|---:|---:|---:|
| Live queue | 126,899 | 64,281 | 1 |
| Shared batch admission/start | 104,132 | 75,056 | 19 |
| Voice start | 29,076 | 4,059 | 8 |
| Sequencer tick | 59,738 | 59,738 | 1 |
| Modulation | 61,617 | 61,617 | 2 |
| Render | 192,033 | 192,033 | 2 |

The complete record includes controls, locks, resolution and nested voice-init
scopes. Summing all exclusive scopes leaves 76,920 unmarked/instrumentation
cycles. The old `seq_trigger` overlapped queue time and combined admission/start
scope counts; it never represented 34 distinct sequencer events. The earlier
report is corrected above without changing its measured callback peaks.

All 18 captured peak records had zero IRQ-record overflow; only USB FS appeared
in their overlap lists. Dispatch ranged from 7,768 to 11,668 cycles for audio
exception 28. One detailed window was not captured (21), so this is not an
exhaustive trace of every callback or interrupt. Live SWD reads confirmed RAM
VTOR, audio priority 5 and USB priority 0. Dispatch excludes pending/masked delay
before IRQ entry; cache/bus-stall attribution and true event-to-IRQ latency remain
open. Normal-image repeat, burst/sliced-render remediation, reduced loop-log
pressure, heap/stack high-water and HV-019/HV-042 acceptance remain open.

Diagnostic AXI static use is **515,400 / 524,288 bytes**, leaving **8,888 bytes**;
DTCM remains 62,208 and ITCM is 34,280. Normal AXI remains 510,464, DTCM 62,208
and ITCM 40,952. These are static linker figures, not runtime safety margins.

Image SHA256 identities:

- Measured detail image: `01a1ab7f0f5b8d5c96a6c62c5502e00cdf01c5fd45bcf8232aa7877c6c152f94`.
- ESP32 unchanged: `23b209e5bb09183379a3be9414e18b5ea20edff38f5e830f831cf059806fed29`.

Normal Daisy firmware was restored after the capture (SHA256
`16700f0f23d8d0ab8b97fd0ee004dba6d9c7eb8b9789cfac4eea896919556aab`).
Both probes passed, Daisy reported zero voices/samples/streaming and zero
underruns/drops, and the frontend returned to Main Menu.

Six focused host tests cover nested IRQ exclusion, pre/post-callback isolation,
record overflow/reset, cycle wrap, dynamic scope nesting and same-block peak
correlation. Normal and detailed Daisy builds pass. The normal ELF contains
no IRQ-tracker/wrapper symbols. Hardware entry-latency, physical MIDI, listening,
long soak and active USB import results are not claimed.

## 2026-09-27 — Hot-path logging disabled

Source `9d94010` plus the hot-path logging change in this commit. The new
`WAVEX_DAISY_HOT_PATH_LOGGING` option defaults OFF, independently of debug and
profiling builds. It removes audio-engine/note/UART chatter, rewind-only
formatting/timing work and periodic foreground playback statistics. No direct
callback log call was found; the logging sink now rejects exception-context
calls before formatting as a defensive backstop. Counters, recovery, bench
replies and foreground DWT reports remain available. See [logging.md](logging.md).

Both variants below include the same explicit `STREAM` sample-format readback;
the benchmark no longer scrapes optional WAV-open text. Builds use persistent
QSPI, `-O2`, 480 MHz, 48 kHz / 48-frame blocks, callback detail OFF and unchanged
USB/audio IRQ priorities. Each run uses eight Mono channels, ladder filters,
20 ms crossfade, a 512-frame streaming loop, MIDI expression/bursts, Mono held
keys, extended modulation, live locks, arpeggiator, internal capture and a
Pattern save/load cycle. USB sample import is inactive. The deadline is
480,000 cycles / 1,000 µs.

| Logging | Duration | Windows / blocks | Weighted mean cycles | Peak cycles | Peak µs | Deadline |
|---|---:|---:|---:|---:|---:|---:|
| ON, matched reference | 91.194 s | 18 / 90,614 | 332,974.62 | 579,481 | 1,207.252 | 120.7252% |
| OFF, first | 90.609 s | 18 / 90,666 | 331,780.38 | 591,774 | 1,232.863 | 123.2863% |
| OFF, repeat | 90.356 s | 18 / 90,653 | 331,791.38 | 603,940 | 1,258.208 | 125.8208% |

The matched ON reference emitted **30,844 loop / 268 note lines**, versus
zero of either message in both OFF runs. All three functional runs passed.
The ON readback also reported zero USB drops, ISR attempts, sampled stream
underruns and console RX drops.

The OFF post-run
`LOGSTATS` readback reported `usb_drop=0`, `isr_log=0`; sampled stream underruns
and console RX drops stayed zero. Missing periodic UART text is not evidence
that UART TX queue-full attempts were zero. Timing and functional checks are
separate: a benchmark's `passed` result does not accept an over-budget callback.

Removing logs does not resolve the deadline breach. OFF means were about
0.36% lower than the matched ON mean, but OFF peaks were higher; this is not
evidence of a worst-case timing improvement. The two OFF means agree
closely, but their peaks differ by 12,166 cycles (25.346 µs). These short trials
cannot establish an improvement in worst-case headroom or assign residual time
to specific IRQs: detail profiling is OFF, and foreground profiler/bench USB
traffic remains. Next use the exclusive stage/IRQ diagnostic with hot-path
logging OFF to isolate burst admission, repeated render/modulation slices and
unmarked time, then measure a focused mitigation on the same workload.
True event-to-IRQ latency, ten-minute/full mixed-channel one-hour gates,
heap/stack high-water and active USB import (HV-042) remain open. Preserve the
85.3713%, 86.5040% and 121.8796% findings; HV-019 remains partial.

Matched ON capture: `logs/stereo-0-ladder-20260927-234352.{log,json}`;
counters: `logs/hotlogs-on-v2-final-state.json`.
OFF captures: `logs/stereo-0-ladder-20260927-{233607,233957}.{log,json}`;
counters: `logs/hotlogs-off-final-state.json`. An earlier OFF attempt
(`233158`) failed during setup because the old benchmark required WAV-open
text; it is excluded from timing results. The earlier ON run (`232750`), before
the explicit metadata readback change, peaked at 594,429 cycles and emitted
30,728 loop / 268 note lines; it is supporting evidence, not the matched
comparison above.

Image SHA256 identities:

- OFF profiling: `88876998ea30c27f322e8fc9c45f46f1aa779efac2affae113c684cc60a8b9a6`.
- ON profiling: `3503450e1ac3798b7bf28e43bc62ab2873429826c1f30f82083410a0aa36bf0e`.
- Normal OFF: `8a09ce58ed33bf21a47bed2e70013df46baaf80f0c051245737be9603e882e87`.
- ESP32 unchanged: `23b209e5bb09183379a3be9414e18b5ea20edff38f5e830f831cf059806fed29`.

Normal OFF static AXI use is **510,432 / 524,288 bytes**, leaving **13,856 bytes**.
DTCM is 62,208 bytes, ITCM 40,952, DMA D2 22,268, CPU D2 143,648 and QSPI
383,728. These are linker figures, not runtime memory acceptance.

Normal and both profiling builds pass. Two focused host tests verify that ISR
formatting entry points reject calls before format side effects and preserve
foreground formatting/newlines. The disabled binary omits loop/note/periodic
playback strings. These checks do not establish physical listening acceptance.

Normal OFF firmware was restored after testing. Both board probes passed;
Daisy reported zero voices, samples, streaming, underruns, console drops and ISR
log attempts, and the frontend returned to Main Menu. Evidence:
`logs/hotlogs-normal-restored.json`.

## 2026-09-27 — Logging-off attribution and sequencer-driver placement

Source `a82ed823` plus this change; capture filenames use UTC on September 28
(local bench date September 27). The combined workload and configuration match
[the logging comparison](#2026-09-27--hot-path-logging-disabled): eight Mono
channels, ladder, expression/MIDI bursts, held keys, extended modulation, live
locks, arpeggiator, internal recording, short-loop streaming and Pattern files.
Hot-path logging stays OFF throughout. USB import is inactive.

### Attribution before the candidate

The existing detail image ran **91.179 seconds**, 18 foreground windows /
90,876 blocks, weighted mean **339,504.13 cycles** and outer maximum **612,487
cycles (127.6015%)**. Functional assertions passed. Its largest detailed block
(window 23 / block 111,290) was **611,672 cycles** with **zero recorded IRQ
overlap or overflow**. Summed exclusive stages left 98,688 cycles unmarked.
This reinforces that USB logging/interrupts alone cannot explain the breach.
Evidence: `logs/stereo-0-ladder-20260928-003127.{log,json}` and
`logs/logoff-detail-peaks.json`.

Three nested scopes then separated sequencer work between existing stages,
modulation-matrix evaluation and each voice's sample loop. That refined baseline
ran **90.281 seconds**, 18 windows / 90,912 blocks, mean **348,527.17 cycles**,
outer maximum **631,261 cycles (131.5127%)**, functional assertions passing.
Added instrumentation changes timing/layout; do not call the difference from
the preceding diagnostic image a regression.

Two representative refined records:

| Same-block measurement | Window 18 / block 86,442 | Window 22 / block 106,319 |
|---|---:|---:|
| Detailed total | 630,974 | 626,833 |
| USB FS overlap (included in elapsed stages) | 71,273 / 10 calls | 0 |
| Queue exclusive | 11,213 | 64,822 |
| Shared batch admission/start exclusive | 32,132 | 117,189 |
| Sequencer driver exclusive | 60,171 | 80,458 |
| Transport tick exclusive | 61,732 | 67,835 |
| Render sample loops | 274,147 / 16 calls | 147,983 / 8 calls |
| Render setup/teardown exclusive | 48,189 | 6,224 |
| Modulation matrix | 35,641 / 16 calls | 13,482 / 8 calls |
| Other modulation work exclusive | 33,191 | 14,103 |

The burst block started 15 voice slots, while the two-slice block started one.
These are surviving slot starts, not counts of distinct musical notes. The
sequencer parent accounts for much of the old unmarked time. Remaining outer
work, source/filter/envelope/LFO initialization, locks and resolution are not
all shown in this compact table. IRQ time must not be added to elapsed stages.
Evidence: `logs/stereo-0-ladder-20260928-003612.{log,json}` and
`logs/logoff-refined-peaks.json`; both baseline counter readbacks reported zero
USB drops, ISR log attempts, sampled stream underruns and console RX drops.

### Focused candidate

The emitted `drain_sequencer` function-template instance remained in QSPI
(`0x9005bd40` in the initial detail image) despite its named ITCM attribute.
The normal pre-change image likewise placed it at `0x90059ed0`. The candidate
makes this single-use driver a concrete function, with its existing render
lambda and global-source update inside it. Immutable snapshot lifetime, event
order, arithmetic, voice limits and slice boundaries are preserved.

ELF inspection places the candidate driver in ITCM at `0x00006c20` (detail) /
`0x00006940` (detail OFF). Sorting helpers and the outlined slice lambda remain
in QSPI; this is not a claim that every transitive helper moved. No new DMA
buffers, shared state, allocation, logging or runtime dependencies are added.

### Candidate diagnostic result

The candidate's detailed run passed for **90.137 seconds**, 18 windows / 90,189
blocks, weighted mean **336,138.96 cycles** and outer maximum **543,110 cycles
(113.1479%)**. Evidence: `logs/stereo-0-ladder-20260928-004158.{log,json}`,
`logs/logoff-placement-detail-peaks.json` and its `*-state.json` counter readback.

A comparable no-overlap burst block (window 20 / block 95,751) retained 34
batch scope calls and 15 voice starts. Its total was **536,905 cycles**, versus
626,833 in the refined baseline's no-overlap block: **89,928 cycles / 187.350 µs
less**. Sequencer exclusive cost fell 80,458 → 48,124; shared batch exclusive
117,189 → 80,476. Render sample loops stayed near-identical, 147,983 → 148,070,
and matrix work was 13,482 → 12,947. These records support the placement
hypothesis without changing sample processing, though they are individual
blocks under diagnostic instrumentation, not a WCET proof.

The candidate's largest detailed block was **542,836 cycles**, with two render
slices and seven USB FS handlers totaling 54,788 included cycles. Its sample
loops consumed 295,358 cycles. CPU work and USB overlap therefore remain
separate contributors. Runtime memory, physical listening, true event-to-IRQ
latency and full workload/soak acceptance are not established by these runs.

Image SHA256 identities (ESP32 unchanged from the logging comparison):

- Initial detail: `e029a77d04bd89d5ff1b4b05d10a54b3a70b4a10dc47481053858fe5c78f155b`.
- Refined detail baseline: `f41abe1eb5276aefb741303000b24058d825b3e2e18b8c7e582743c64cf36d33`.
- Placement detail: `745c4ca97bd9c533bfb493432ee34d46523bc0dd3e69a9c156725746566c01b2`.
- Placement detail OFF: `1e36aaaa73bae70d9336ce790c96a522eabdcab101b6f0128999b857448796dd`.
- Placement normal: `7a8f60e2b03819be0578f002cf0f740c2dd35b09c45e2b9bb0ce67b20cb081b2`.

The initial build reused an incompatible old toolchain cache and failed before
producing a new image; the successful measurements use fresh supported wrapper
build directories. No failed-build image was flashed.

### Detail-OFF comparison and remaining work

All rows below have profiling ON, detailed scopes OFF and hot-path logging OFF.
The two pre-change rows are the unchanged-image repeats from the preceding
logging task; the candidate uses the same bench script/options and frontend.
Each run is a short screen, not a ten-minute or one-hour gate.

| Image / run | Duration | Windows / blocks | Weighted mean cycles | Peak cycles | Peak µs | Deadline |
|---|---:|---:|---:|---:|---:|---:|
| Pre-change, first | 90.609 s | 18 / 90,666 | 331,780.38 | 591,774 | 1,232.863 | 123.2863% |
| Pre-change, repeat | 90.356 s | 18 / 90,653 | 331,791.38 | 603,940 | 1,258.208 | 125.8208% |
| Candidate, first | 90.555 s | 18 / 90,204 | 324,457.60 | 520,862 | 1,085.129 | 108.5129% |
| Candidate, repeat | 90.904 s | 18 / 90,112 | 324,554.04 | 522,374 | 1,088.279 | 108.8279% |

Retain the concrete-driver change: both observed peaks are below both baseline
peaks, and the weighted means fall from about 331.8k to 324.5k cycles. The
remaining **85–88 µs deadline overrun** still blocks capacity acceptance. The
runs are workload-matched screens with live arrival timing, not a deterministic
worst-case bound. Both functional checks passed with zero sampled stream
underruns/console drops; the final same-boot counters also report zero USB drops
and ISR logging attempts. Candidate evidence:
`logs/stereo-0-ladder-20260928-{004601,004846}.{log,json}` and
`logs/logoff-placement-off-state.json`.

The normal candidate uses **44,864 / 65,536 bytes ITCM**, versus 40,952 before,
and **510,400 / 524,288 bytes AXI SRAM**, leaving **13,888 bytes**. DTCM remains
62,208, DMA D2 22,268 and CPU D2 143,648; QSPI is 383,584 bytes. Detail-OFF
profiling uses 44,936 ITCM / 511,464 AXI; the refined detailed candidate uses
45,520 ITCM / 515,400 AXI. These are static linker figures, not runtime
heap/stack acceptance.

Retain the outstanding work: live burst queue/admission planning, transport
boundary work and sample-loop costs; USB IRQ overlap and event-entry latency;
then the complete detail-OFF capacity gate, mixed-channel one-hour soak,
runtime memory high-water and active USB import (HV-042). Earlier 85.3713%,
86.5040%, 121.8796% and logging-OFF deadline breaches remain part of the evidence.
No physical MIDI, listening or release acceptance is claimed.

Normal profiling-OFF firmware was restored after both repeats. Both board
probes passed; Daisy reported zero voices, samples, streaming, underruns,
console/USB drops and ISR log attempts, and the frontend returned to Main Menu.
Evidence: `logs/logoff-placement-normal-restored.json`. Normal, detail-OFF and
detailed firmware builds pass; host/build commit gates remain required.

### Follow-up from the independent placement audit

The user supplied branch `analysis/daisy-audio-dwt`, commit `69aa1f6` based on
`9d94010`, and its `docs/callback-hot-path-audit.md`. Its reported 61,944-byte
ITCM image and filter/dispatch changes are a separate, unmeasured candidate;
that branch has not been merged into this measured image. Use filter-kernel
inlining first as a separate experiment, then selective placement of remaining
batch/slice helpers and SAI dispatch, checking actual ELF placement and boot
ordering at each step. Rebase placement rules onto the concrete driver before
use, and check all supported profiling configurations against the 64 KiB limit.
SDRAM-versus-SRAM source trials and a compact prepared-map summary are useful
follow-ups after code-fetch costs are isolated. Static stall estimates do not
establish a measured partition of callback time.

Do not adopt once-per-block matrix evaluation as an equivalent transformation:
`TickModulation` advances envelopes/LFOs before evaluating each slice, and
`Voice::SetBlockModulation` also changes the rate used by the next LFO advance.
Holding destinations across slices can change cutoff, pitch and LFO phase even
for an already-playing voice. Any preparation cache must distinguish invariant
inputs from advancing sources and mid-block events, with explicit invalidation
and equivalence coverage before timing it.

## 2026-09-27 — Filter-kernel inlining

Source `b7c24af` plus only forced inline attributes on `VoiceFilter::Process`,
`SvfFilter::{Process,Stage,Saturate}` and `ZdfLadder::{Process,Stage,Clip}`.
This extracts one experiment from the independent `69aa1f6` audit; its linker,
topology-switch and cold-function changes are not included. GCC's
[`always_inline` attribute](https://gcc.gnu.org/onlinedocs/gcc/Common-Function-Attributes.html)
keeps these kernels in their caller. Filter arithmetic, integrator lifetime,
voice limits, slice boundaries and all profiling/logging flags are unchanged.

ELF inspection confirms no out-of-line filter Process symbols and no calls to
those kernels in `VoiceManager::Render`. Its size increases from 6,092 to
7,512 bytes. Render still calls block/slice setup helpers, including tuning,
`memset` and the existing region-clamp integer division; it is not wholly
call-free. The normal image uses **46,272 / 65,536 bytes ITCM** (+1,408),
**510,400 / 524,288 bytes AXI SRAM** (unchanged, 13,888 static bytes free),
62,208 DTCM, 22,268 DMA D2 and 143,648 CPU D2. QSPI is 384,272 bytes.
Detail-OFF profiling uses 46,344 ITCM. Normal and both profiling variants build.

The same eight-Mono combined workload and frontend from the preceding section
ran with profiling ON, detail OFF and hot-path logs OFF; USB import inactive.
Capture names use September 28 UTC (September 27 local):

| Image / run | Duration | Windows / blocks | Weighted mean cycles | Peak cycles | Peak µs | Deadline |
|---|---:|---:|---:|---:|---:|---:|
| Prior driver placement, first | 90.555 s | 18 / 90,204 | 324,457.60 | 520,862 | 1,085.129 | 108.5129% |
| Prior driver placement, repeat | 90.904 s | 18 / 90,112 | 324,554.04 | 522,374 | 1,088.279 | 108.8279% |
| Filter inline, first | 90.350 s | 18 / 90,063 | 323,803.53 | 524,041 | 1,091.752 | 109.1752% |
| Filter inline, repeat | 90.323 s | 18 / 90,064 | 323,678.71 | 505,892 | 1,053.942 | 105.3942% |

Retained as a small removal of sample-loop call overhead: both means improve
about 0.2–0.3%, but peak ranges overlap. **No reliable worst-case headroom gain
is established**, and both peaks still exceed 1 ms. Both functional checks
passed, with zero sampled stream underruns/console drops; final counters show
zero USB drops and ISR log attempts. Host/build commit gates remain required;
physical listening and HV-019 capacity/soak/memory acceptance remain open.

Evidence: `logs/stereo-0-ladder-20260928-{010231,010509}.{log,json}`,
`logs/filter-inline-off-state.json`, `logs/filter-inline-profile-symbols.txt`
and `logs/filter-inline-profile-disassembly.txt`. An initial benchmark launch
occurred before DFU flashing finished and exited with no Daisy present; it
produced no timing capture and is excluded. The detailed image was build-checked
but not flashed or timed in this experiment.

Image SHA256 identities (frontend unchanged):

- Detail OFF: `2e0d0fc24d43848b9d454836cc3e519dd48bd748c4c958ab6f33f5c00a552f0b`.
- Normal: `09de1ac69ffde9e780f5c868a7cfa2c67b7108bd5a8bcbce658e7d8d31f538cc`.
- Detail ON, build only: `89b9fa64f9da45ed44e8c3b085fbb76e9fbea46ff87918d638a85c5829ecc309`.

## 2026-09-27 — Base-2 exponential library trial

Source `86a4098` plus the math change. Four float expressions now use
`std::exp2`: cached and uncached modulation mappings, pitch locks and live
pitch updates. Exponent construction and float precision, final-exponent cache
keys, zero identity, route ordering, clamps, control slices and LFO feedback
are unchanged. The base-1000 cutoff lock mapping still uses `powf`; foreground
Instrument preparation and startup note-ratio tables are unchanged.

[Newlib documents `exp2f`](https://sourceware.org/newlib/libm.html#exp2) as the
base-2 exponential. Inspection of this installed hard-float libm confirms a
208-byte `exp2f` using the existing 32-entry table and double-precision hardware
arithmetic (`logs/exp2-newlib-{symbols,disassembly}.txt`). The emitted candidate
calls `exp2f` from each changed callback path; cutoff locks still call `powf`.
This adds no WaveX table, initialization step, shared state or dependency.

### What can be precalculated

- Integer note/root ratios already use a startup table. Prepared Instrument
  tuning is already computed in the foreground.
- Modulation's six per-voice exponent/value cache entries already reuse
  unchanged results, including constant note/velocity/random contributions.
  Moving sources change the final sum each slice; freezing those values would
  alter the sound. `exp2f` uses its own precomputed table for the changing input.
- Live pitch scale is now prepared in the foreground-to-callback Track snapshot;
  see the prepared-live-pitch follow-up below. Its derived scale travels with
  matching raw settings under the existing immutable publication/coalescing rules.
- Stored cutoff/pitch locks can retain derived values, but live lock recording,
  step edits and Pattern replacement must invalidate/publish them correctly.
  A shared bounded mapping table is another option; do not allocate full 16-bit
  cutoff/pitch tables in scarce internal SRAM or assume SDRAM lookup is free.

### Numerical and build checks

The new host tests sweep 65,537 changing exponents slightly beyond +/-32 octaves
against a double-precision reference, require relative error <=1.2e-7, check all
six cache slots/repeated inputs/return to unity, and check infinity, NaN,
overflow/underflow and recovery. Existing lock, live-pitch and cached-versus-fresh
matrix behavior is retained. The focused run passes 113 tests.

A separate 524,289-point host sweep found both float functions identical on
that host, with maximum relative error 5.95199e-8 versus double precision
(`logs/exp2-numerical-host.log`). This is not an ARM bit-identity claim or
physical listening acceptance. Newlib may round differently from the host.

Normal and both profiling configurations build. Normal static use is
**46,248 / 65,536 bytes ITCM**, **510,400 / 524,288 AXI SRAM**, 62,208 DTCM,
22,268 DMA D2 and 143,648 CPU D2; QSPI is 384,504 bytes. Relative to filter-only,
ITCM falls 24 bytes and QSPI grows 232; runtime memory remains unmeasured.
Detail-OFF uses 46,320 ITCM / 511,464 AXI; detail ON uses 46,920 / 515,400.

Image SHA256 identities (frontend unchanged):

- Detail OFF: `e0f2b1884366a0d18a9dc05402c98cde107ccb04a4b0fffe11f6a0b12000e7a0`.
- Normal: `eecf0e2bb920a676cebae54def84c1897570d12258f4b2b09a5a76c150540bb6`.
- Detail ON, build only: `a98a5716490f5b1b36b313bfabeec72df101cf716fb4d644a4a7bc0dd0a1b0b4`.

### Matched detail-OFF results and decision

Same combined workload, frontend, QSPI `-O2`, 480 MHz, 48 kHz / 48 frames,
profiling ON and hot-path logs OFF as the filter-only comparison. USB import
remains inactive. Each run contains 135 MIDI bursts and one Pattern file cycle.

| Image / run | Duration | Windows / blocks | Weighted mean cycles | Peak cycles | Peak µs | Deadline |
|---|---:|---:|---:|---:|---:|---:|
| Filter-only, first | 90.350 s | 18 / 90,063 | 323,803.53 | 524,041 | 1,091.752 | 109.1752% |
| Filter-only, repeat | 90.323 s | 18 / 90,064 | 323,678.71 | 505,892 | 1,053.942 | 105.3942% |
| exp2, first | 90.285 s | 18 / 90,050 | 313,291.45 | 505,701 | 1,053.544 | 105.3544% |
| exp2, repeat | 90.363 s | 18 / 90,068 | 313,276.52 | 472,324 | 984.008 | 98.4008% |

Retain the base-2 change: average cost falls consistently by about **3.2%**
(about 21.7 µs per callback). Observed peaks are lower, but remain variable and
**one run still exceeds the deadline**; the sub-1-ms repeat cannot pass a
capacity gate or erase the breach. Both functional runs pass with zero sampled
stream underruns/console drops; final USB-drop and ISR-log counters are zero.
These are short screens, not ten-minute/full mixed-channel one-hour acceptance.
No attribution to cache, IRQ or individual math-call cycles is made from these
whole-callback detail-OFF observations. The detailed image was build-checked,
not flashed/timed in this experiment.

Evidence: `logs/stereo-0-ladder-20260928-{011330,011610}.{log,json}` and
`logs/exp2-off-state.json`. Continue batch/slice helper and dispatch placement,
prepared-map traffic and explicit foreground preparation before a final full
capacity run. Preserve earlier 85.3713%, 86.5040%, 121.8796% and subsequent
logging-OFF deadline breaches. HV-019, runtime memory, listening and HV-042
active USB import remain open.

Normal profiling-OFF firmware was restored after the repeats. Both board probes
passed; Daisy returned zero voices, samples, streaming, underruns, console/USB
drops and ISR log attempts, and the frontend returned to Main Menu. Evidence:
`logs/exp2-normal-restored.json`. Host/build commit gates remain required.

## 2026-09-27 — Foreground live-pitch preparation

Source `01b22a5` plus this change. `PreparedVoiceLiveParams` owns the raw
settings and their derived pitch multiplier as one value. Foreground Track
publication calculates the same float `exp2` expression before handing the
complete value to the existing per-Track mailbox. The callback accepts only
this prepared type and applies the acquired consumer-owned slot directly;
no references survive application. Coalescing, lock precedence, release tails
and per-slice modulation are unchanged. This removes both live-pitch math and
the temporary snapshot copy from callback application. It does not move dynamic
modulation or step-lock conversion to the foreground.

The existing mailbox enforces trivially copyable payloads. Tests cover raw
settings changed after preparation, matching Track/pitch ownership, default
unity, reset discarding a stale update, per-Track coalescing, lock preservation
and release tails. The focused run passes **117 tests**. Final profile ELF
inspection confirms `ApplyLiveParams` contains no `exp2f` or `powf` call
(`logs/prepared-pitch-disassembly.txt`).

Normal and both diagnostic configurations build. Payload storage grows by
**192 bytes** (one float per slot, three slots per Track, 16 Tracks). Normal
static memory uses **46,216 / 65,536 ITCM**, **510,592 / 524,288 AXI SRAM**
(**13,696 bytes margin**), 62,208 DTCM, 22,268 DMA D2 and 143,648 CPU D2;
QSPI is 384,752 bytes. Detail OFF uses 46,288 ITCM / 511,656 AXI; detail ON
uses 46,912 / 515,400. The detail-ON aggregate AXI total is unchanged; the
prepared payload itself still grows. Runtime margins remain unmeasured.

Image SHA256 identities (frontend unchanged):

- Detail OFF: `d93ac8b8511f88975134cc9c9273961799dc32b99e98fc802799486f56dc9b73`.
- Normal: `e0e111d00f051f599c5019ed903782bd5ef2ca9539dc39dabdbfbc2e56f3c196`.
- Detail ON, build only: `1c38fd429ac0d39ac9465524f9398551130acfb351b7fd09ec4d734e4e63197d`.

### Matched detail-OFF results

Same combined eight-Mono workload and flags as the exp2 trial: QSPI `-O2`,
480 MHz, 48 kHz / 48 frames, detail OFF, hot-path logging OFF, streaming,
internal recording, arpeggiator, moving modulation, MIDI bursts, live locks and
Pattern file work. Active USB import is excluded. The detail-ON image is build
verification only.

| Image / run | Duration | Windows / blocks | Weighted mean cycles | Peak cycles | Peak µs | Deadline |
|---|---:|---:|---:|---:|---:|---:|
| exp2, first | 90.285 s | 18 / 90,050 | 313,291.45 | 505,701 | 1,053.544 | 105.3544% |
| exp2, repeat | 90.363 s | 18 / 90,068 | 313,276.52 | 472,324 | 984.008 | 98.4008% |
| Prepared pitch, first | 90.188 s | 18 / 90,046 | 312,558.72 | 524,681 | 1,093.085 | 109.3085% |
| Prepared pitch, repeat | 90.217 s | 18 / 90,052 | 312,538.84 | 484,233 | 1,008.819 | 100.8819% |

Both functional runs pass, each with 135 MIDI bursts and one Pattern file
cycle. Sampled stream underruns, console/USB drops and ISR log attempts are
zero. Mean callback cost falls about **0.24%** (about 1.5 µs), while peaks
remain variable and both breach the deadline. **No worst-case improvement or
capacity acceptance is established.** Retain the explicit foreground
preparation and immutable handoff; the measured small mean change does not
justify attributing the earlier jitter to this calculation.

Evidence: `logs/stereo-0-ladder-20260928-{022037,022313}.{log,json}` and
`logs/prepared-pitch-off-state.json`. Preserve earlier 85.3713%, 86.5040%,
121.8796% and subsequent logging-OFF breaches. Continue bounded lock mapping
reuse and batch/slice/dispatch work. Full HV-019 capacity/soak, runtime memory,
physical listening and HV-042 active-import acceptance remain open. Normal
firmware restoration follows the separate lock-mapping experiment.

## 2026-09-27 — Exact cutoff and pitch lock cache trial (rejected)

Experimental source `4088ffb` plus `logs/lock-cache-candidate.patch` (not retained
in production). The trial's callback-owned `ParamLockMappingCache`
contains two eight-byte entries: exact uint16 input, validity and float output,
separately for cutoff Hz and pitch multiplier. The mapping depends solely on
kind/input, so edits, live recording, Pattern replacement and different Tracks
need no identity-based invalidation. Changed values miss, and first/changed
values still calculate the original float expression in the callback. There
is no approximation, new table, allocation, scan, wire/file change or moving
modulation change. Gain/source-region results are not cached.

`AudioEngine::Init` resets the DTCM object before audio starts; the callback is
its only runtime reader/writer. The explicit cache argument keeps ownership
visible to `ApplyParamLocks` callers. ELF inspection places the 16-byte object
at `0x2000cb08` and the application function in ITCM. Both mapping methods
inline; exact-key hit branches load the result and bypass `powf`/`exp2f`.
Other existing work in this function, including source-region copies and
normalization, remains. See `logs/lock-cache-{symbols,apply-disassembly}.txt`.

The focused **27 host tests pass**, including all 65,536 inputs against the
original mapping expressions, repeated hits with both kinds sharing a key,
changing/revisited values across layers, reset, no-lock behavior, independent
source regions and locked-versus-live Instrument fields. These verify mapping
semantics on the host; they do not constitute physical listening acceptance.

Normal and both profiling configurations build. Normal static usage is
**46,344 / 65,536 ITCM**, **510,592 / 524,288 AXI SRAM** (13,696 bytes margin),
**62,224 DTCM**, 22,268 DMA D2 and 143,648 CPU D2; QSPI is 384,904 bytes.
Relative to prepared pitch, this adds 16 bytes DTCM and 128 ITCM, with unchanged
AXI usage. Detail OFF uses 46,416 ITCM / 511,656 AXI; detail ON uses
46,992 / 515,400. Runtime high-water remains unmeasured.

Image SHA256 identities (frontend unchanged):

- Detail OFF: `aef693ea5ebba43821b80a581649cdba1032c838561e52db0a5e69e13fdd82bb`.
- Normal: `19058c4e131da159b0c54afb2d5a29adbbdb5ca304dfd4b367c1337f5b85b8f7`.
- Detail ON, build only: `73bf04b3507db1cd66cfe96e8f053807d09e57fb1aed81437162abeeb49f5940`.

### Matched detail-OFF results

Same eight-Mono combined workload as the prepared-pitch trial, including
moving controls/live lock recording and Pattern file work. USB import remains
inactive. Neither cache hits nor individual math cycles are instrumented in
these detail-OFF runs; compare whole-callback cost without attributing peak
variation to cache/IRQ causes.

| Image / run | Duration | Windows / blocks | Weighted mean cycles | Peak cycles | Peak µs | Deadline |
|---|---:|---:|---:|---:|---:|---:|
| Prepared pitch, first | 90.188 s | 18 / 90,046 | 312,558.72 | 524,681 | 1,093.085 | 109.3085% |
| Prepared pitch, repeat | 90.217 s | 18 / 90,052 | 312,538.84 | 484,233 | 1,008.819 | 100.8819% |
| Lock cache, first | 90.335 s | 19 / 95,089 | 313,490.57 | 503,510 | 1,048.979 | 104.8979% |
| Lock cache, repeat | 90.275 s | 18 / 90,050 | 313,699.73 | 516,312 | 1,075.650 | 107.5650% |

**Decision: reject this candidate and retain `4088ffb` production code.**
Mean cost is about **0.30–0.37% higher** than prepared pitch (roughly 2 µs per
callback); peak ranges overlap and both exceed the deadline. The first capture
contains 19 complete reporting windows: five-second reports do not align
exactly with the 90-second workload window. The repeat has 18 windows and also
shows higher mean cost. These data do not isolate the cause of the difference;
image layout and other callback work remain potential factors. Avoided library
calls alone do not establish a whole-callback win, so the additional cache
state/code is not adopted.

Both functional runs pass, each with 135 MIDI bursts and one Pattern file
cycle, zero sampled stream underruns/console drops, and final zero USB drops
and ISR log attempts. Evidence:
`logs/stereo-0-ladder-20260928-{023149,023430}.{log,json}` and
`logs/lock-cache-off-state.json`. The detail-ON candidate is build-only, not
flashed/timed. Cache code/tests and its as-built feature text were removed;
normal production remains the foreground-prepared live-pitch implementation.

Continue batch/slice and SAI dispatch placement plus prepared-map traffic
attribution. Revisit lock precomputation only with targeted stage evidence and
a whole-callback improvement. Earlier 85.3713%, 86.5040%, 121.8796% and later
breaches remain valid. Full HV-019 capacity/soak, runtime memory, listening and
HV-042 active-import gates remain open.

Normal profiling-OFF firmware from `4088ffb` was restored after rejecting the
cache. A rebuild from restored production source exactly matches the archived
normal SHA256 `e0e111d00f051f599c5019ed903782bd5ef2ca9539dc39dabdbfbc2e56f3c196`.
Both board probes pass; Daisy reports zero voices, samples, streaming,
underruns, console/USB drops and ISR log attempts. Evidence:
`logs/prepared-pitch-normal-restored.json` and
`logs/prepared-pitch-normal-rebuild.log`. The accepted prepared-pitch commit
passed all **959 Daisy host tests** and required commit hooks. Candidate tests
are not retained as production changes.

The next experiment sequence is captured in [the roadmap](roadmap.md#next-steps-and-backlog):
concrete live admission/batch/render helpers, bounded initialization/map traffic,
vendor dispatch/math placement and preparation at verified change boundaries.
One review correction is already established: ordinary mute edits update the
pending Pattern revision, and `CommitPendingPattern` installs them without
advancing `PatternEpoch`; epoch-only mute caching would miss those edits.

## 2026-09-27 — Concrete live-note drain placement

Source `95b1df9` plus the first callback-roadmap experiment. `LiveNoteRuntime::Drain`
is a non-template ITCM function with an optional function-pointer observer and
borrowed context. The observer runs synchronously after binding-cutoff filtering
and before playback, preserving mutable arpeggiator routing and sequencer
recording order. The production observer is also a named ITCM function. Queue
budgets, held-key ownership, release barriers and admission order are unchanged.

All three firmware variants build; **18 focused host tests pass**. Profile ELF
places `Drain` at `0x6660` (2,616 bytes) and `ObserveLiveInput` at `0x5398`
(720 bytes). The compiler now outlines a fallback `TriggerBatch` in QSPI in
addition to the existing live batch; this code-generation difference is included
in the whole-callback comparison rather than hidden by annotation-only claims.
Normal static ITCM is **49,576 / 65,536**, AXI **510,592 / 524,288** (13,696
bytes margin), DTCM 62,208 / 65,536 static budget, DMA D2 22,268 and CPU D2
143,648 bytes. Normal QSPI is 384,848 bytes. Detail OFF uses 49,656 ITCM /
511,656 AXI; detail ON uses 50,264 / 515,400. Runtime margins remain open.

Image SHA256 identities (frontend unchanged):

- Detail OFF: `b276c1835f690837d97b443d320ceb018cd1e0a2d69c5628d57d6e8ba2b83361`.
- Normal: `e65d993981a6dcfd07464a341c5507f6b08556c57aabe0a0665eccb6c637ea46`.
- Detail ON, build only: `dd35b8c7e97ea8dec912412e64f45ab0ef4070db3da768d38df2471ceda6a34a`.

Same matched combined eight-Mono workload, QSPI `-O2`, 480 MHz, 48 kHz / 48
frames, detail OFF and hot-path logs OFF as the accepted prepared-pitch build.
Streaming, internal recording, arp, live locks, moving modulation and MIDI
bursts are enabled; active USB import remains excluded. Detailed images are
build-only for this comparison.

| Image / run | Duration | Windows / blocks | Weighted mean cycles | Peak cycles | Peak µs | Deadline |
|---|---:|---:|---:|---:|---:|---:|
| Prepared pitch, first | 90.188 s | 18 / 90,046 | 312,558.72 | 524,681 | 1,093.085 | 109.3085% |
| Prepared pitch, repeat | 90.217 s | 18 / 90,052 | 312,538.84 | 484,233 | 1,008.819 | 100.8819% |
| Concrete drain, first | 90.088 s | 18 / 90,040 | 300,110.17 | 461,961 | 962.419 | 96.2419% |
| Concrete drain, repeat | 90.336 s | 18 / 90,029 | 300,185.85 | 494,937 | 1,031.119 | 103.1119% |

Retain the concrete drain: both means are about **4.0% lower** (roughly 25.8 µs
per callback). Peak ranges overlap and the repeat still breaches 1 ms, so no
reliable worst-case gain or capacity pass is established. Both functional runs
pass with 135 MIDI bursts and one Pattern file cycle each; sampled stream
underruns/console drops and final USB-drop/ISR-log counters are zero. Evidence:
`logs/stereo-0-ladder-20260928-{030131,030355}.{log,json}`,
`logs/concrete-drain-state.json` and `logs/concrete-drain-*-symbols.txt`.

Continue concrete batch/render helpers next. Earlier 85.3713%, 86.5040%,
121.8796% and later deadline breaches remain valid; full HV-019 capacity/soak,
runtime memory, physical listening and active-import HV-042 remain open.

## 2026-09-27 — Concrete shared trigger batch trial (rejected)

Experimental source `f95093a` plus `logs/concrete-batch-candidate.patch`;
this shared-function-table variant is not retained in production. `VoiceManager::TriggerBatch`
uses one concrete ITCM body with a borrowed function table/context. Live notes,
Mono fallback and sequencer events provide named ITCM describe/materialize/
admission callbacks; their contexts and referenced selections/events remain
alive for the synchronous call. The existing template API becomes a thin host
fixture adapter. No context or function table is retained by sounding voices.
Admission/age/random ordering, release barriers, held-key updates, step locks,
arp notification and sample offsets are preserved.

All three variants build and **41 focused host tests pass**, including the
concrete API's surviving-layer materialization and existing batch-versus-
sequential admission comparisons. Profile symbols verify the batch body at
`0x563c` (2,704 bytes) and every production callback in ITCM, with no emitted
production batch-template instance. Normal ITCM is **50,240 / 65,536** (+664),
QSPI **379,080 bytes** (-5,768). AXI remains 510,592 / 524,288; static DTCM
62,208 / 65,536; DMA/CPU D2 remain 22,268 / 143,648. Detail OFF uses
50,320 ITCM / 511,656 AXI; detail ON 50,960 / 515,400. Runtime margins remain
unmeasured.

Image SHA256 identities (frontend unchanged):

- Detail OFF: `e5741dc834f22e9ba9243f52f2edef774747e4b74fc2d4e8512003df1657df06`.
- Normal: `492bd76e4bb579d41e579da48e405d71bb63212d9cdc60acc910f123e195a577`.
- Detail ON, build only: `e8f07d62837fea2b029fc433dbddb2a9bb3da9eeda1db72a6c6a74f9209222d5`.

Same combined detail-OFF workload as the preceding concrete-drain trial,
including streaming, internal recording, arp, live locks, moving modulation,
MIDI bursts and one Pattern file cycle. Active USB import is excluded.

| Image / run | Duration | Windows / blocks | Weighted mean cycles | Peak cycles | Peak µs | Deadline |
|---|---:|---:|---:|---:|---:|---:|
| Concrete drain, first | 90.088 s | 18 / 90,040 | 300,110.17 | 461,961 | 962.419 | 96.2419% |
| Concrete drain, repeat | 90.336 s | 18 / 90,029 | 300,185.85 | 494,937 | 1,031.119 | 103.1119% |
| Shared batch, first | 90.238 s | 19 / 95,133 | 302,484.45 | 468,922 | 976.921 | 97.6921% |
| Shared batch, repeat | 90.630 s | 19 / 95,041 | 302,367.20 | 486,826 | 1,014.221 | 101.4221% |

**Reject this candidate.** Mean callback cost is about **0.73–0.79% higher**,
while peak ranges overlap and the repeat still breaches 1 ms. Reporting windows
straddle the workload boundaries, yielding 19 complete five-second reports in
each capture. No attribution of the regression to function pointers versus
changed inlining/layout is established. Smaller total code and verified ITCM
placement do not establish a callback improvement. Restore `f95093a` source
and try forced batch inlining into its concrete ITCM callers next.

Both functional runs pass with 135 MIDI bursts and one Pattern cycle each;
sampled stream underruns/console drops and final USB-drop/ISR-log counters are
zero. Evidence: `logs/stereo-0-ladder-20260928-{031215,031440}.{log,json}`,
`logs/concrete-batch-state.json`, candidate patch, binaries and symbol reports.
No capacity, runtime-memory, physical listening or active-import gate is closed.

## 2026-09-27 — Forced trigger-batch inlining (rejected)

Source `8482310` plus this trial. Keep the existing template batch API and
admission semantics, but force its body and live capture helpers inline into
the concrete ITCM drivers. No new function-pointer dispatch or state is added.
ELF inspection finds no emitted `TriggerBatch` instance or QSPI live-drain
lambda; `LiveNoteRuntime::Drain` is 12,340 bytes at `0x6660`.

All three firmware variants build and **31 focused host tests pass**. Normal
ITCM is **59,296 / 65,536**, QSPI 388,128 bytes; AXI remains 510,592,
static DTCM 62,208 / 65,536, DMA/CPU D2 22,268 / 143,648. Detail OFF uses
59,376 ITCM / 511,656 AXI; detail ON 60,816 / 515,400. The extra ITCM cost
is 9,720 bytes versus the concrete-drain reference. Runtime margins are open.

Image SHA256 identities (frontend unchanged):

- Detail OFF: `4947ba9cf3f811f28da60549743eeef897b73fae60f5983f98c73ab336dd2a31`.
- Normal: `e633310ea950fffe81efa5b3c88e09a7652ed7b1193aa3ec37c4eb33da6dc603`.
- Detail ON, build only: `1402e5c8201907001bed93d943d7cd9a8ad847c5e51fa0888d40e31708e5dd6a`.

Same combined detail-OFF workload as the concrete-drain reference: streaming,
internal recording, arp, live locks, moving modulation, MIDI bursts and one
Pattern file cycle; active USB import excluded.

| Image / run | Duration | Windows / blocks | Weighted mean cycles | Peak cycles | Peak µs | Deadline |
|---|---:|---:|---:|---:|---:|---:|
| Concrete drain, first | 90.088 s | 18 / 90,040 | 300,110.17 | 461,961 | 962.419 | 96.2419% |
| Concrete drain, repeat | 90.336 s | 18 / 90,029 | 300,185.85 | 494,937 | 1,031.119 | 103.1119% |
| Forced inline, first | 90.281 s | 18 / 90,030 | 301,637.43 | 491,126 | 1,023.179 | 102.3179% |
| Forced inline, repeat | 90.317 s | 18 / 90,030 | 301,710.85 | 469,855 | 978.865 | 97.8865% |

**Reject this candidate.** Both matched means increase about **0.51%**;
peak ranges overlap and the first run breaches the deadline. Moving the batch
into ITCM alone does not establish a gain, and the additional 9,720 bytes are
not justified here. No causal attribution to code size/layout is established.
Restore the concrete-drain production code before the named render-slice trial.

Both functional runs pass with 135 MIDI bursts and one Pattern file cycle;
sampled stream underruns/console drops and final USB-drop/ISR-log counters
are zero. Evidence: `logs/stereo-0-ladder-20260928-{032559,032824}.{log,json}`,
`logs/inline-batch-state.json`, `logs/inline-batch-candidate.patch` and
`logs/inline-batch-*-symbols.txt`. Full capacity/soak, runtime memory,
physical listening and active USB import remain open.

## 2026-09-27 — Named render-slice placement

Source `4e68a0c` plus this trial. The former capture lambda is a named ITCM
function with a synchronous borrowed context. Global modulation sources remain
referenced so command/LFO updates are visible at each chronological slice.
Gates, modulation, voice rendering and accumulation retain their order. The
384-byte AXI scratch and add-back pass are deliberately unchanged for this
placement comparison; direct accumulation is the following separate trial.

All three firmware variants build; **214 focused host tests pass**. Profile
ELF places `RenderSequenceSlice` at `0x5398`, 684 bytes, with no QSPI render
lambda. Normal ITCM is **50,192 / 65,536** (+616), QSPI 384,808 bytes;
AXI 510,592, static DTCM 62,208 / 65,536, DMA/CPU D2 22,268 / 143,648.
Detail OFF uses 50,328 ITCM / 511,656 AXI; detail ON 51,112 / 515,400.
Runtime memory margins remain open.

Image SHA256 identities (frontend unchanged):

- Detail OFF: `8a090d4eaffd7e3ed707353e23ca306344f25fff4fe588a0b92f18ae6b55cb5a`.
- Normal: `8f99e74e4642890c2d6123dfc028c70797a2cf50cc3e394d756063206e9eae2c`.
- Detail ON, build only: `60f37e0b76470ad8b8f87d47402c8b147ccae4327cfbcb46b42c82781a32c280`.

Same combined detail-OFF workload as the concrete-drain reference; active USB
import excluded.

| Image / run | Duration | Windows / blocks | Weighted mean cycles | Peak cycles | Peak µs | Deadline |
|---|---:|---:|---:|---:|---:|---:|
| Concrete drain, first | 90.088 s | 18 / 90,040 | 300,110.17 | 461,961 | 962.419 | 96.2419% |
| Concrete drain, repeat | 90.336 s | 18 / 90,029 | 300,185.85 | 494,937 | 1,031.119 | 103.1119% |
| Named render, first | 90.192 s | 18 / 90,025 | 299,469.06 | 491,999 | 1,024.998 | 102.4998% |
| Named render, repeat | 90.573 s | 18 / 90,038 | 299,426.54 | 472,723 | 984.840 | 98.4840% |

Retain the named helper: verified placement with a small **0.21–0.25% lower
mean** in both matched runs (about 1.34–1.58 µs per callback). This is a small
whole-image difference, not an isolated function-cost measurement. Peak ranges
overlap and one run still exceeds 1 ms; no reliable worst-case gain or capacity
pass is established. Direct accumulation remains a separate next experiment.

Both functional runs pass with 135 MIDI bursts and one Pattern file cycle each;
sampled stream underruns/console drops and final USB-drop/ISR-log counters are
zero. Evidence: `logs/stereo-0-ladder-20260928-{033411,033636}.{log,json}`,
`logs/render-helper-state.json` and `logs/render-helper-*-symbols.txt`.
Full HV-019 capacity/soak, runtime memory, physical listening and HV-042 active
USB import remain open; earlier 85.3713%, 86.5040%, 121.8796% and later
breaches remain valid.

## 2026-09-27 — Direct voice accumulation

Source `5fae4d2` plus this trial. `VoiceManager::RenderAdd` borrows an already
initialized stereo span and adds each voice directly. `Render` retains its
clear-then-render contract for existing callers/tests. The production slice
helper passes `out[0/1] + offset`, removing the two 48-float AXI scratch arrays,
their clears and the add-back traversal. The callback first fills streamed
frames and zeroes any remainder. libDaisy's callback float outputs are CPU-owned;
its integer SAI DMA buffers and cache/ownership protocol are unchanged. The
float output already lives on the callback stack in DTCM, so direct rendering
needs no new static DTCM allocation.

All three firmware variants build; **216 focused host tests pass**, including
silent/nonzero output preservation, guard samples around subspans, delayed
starts, fractional stereo playback, repeated admission/stealing across three
slices per block, both filter topologies and peak holds. Independent engines
compare scratch-then-add with direct accumulation over 16 blocks per topology.
Maximum observed absolute difference is at most **6e-8** in these fixtures,
under the 2e-6 regression tolerance; addition order changes, so bit-identical
audio is not claimed. This host comparison is not physical listening acceptance.
Numerical evidence: `logs/render-accumulate-numerical.xml`.

Profile ELF places `RenderAdd` in ITCM at `0x1d7c`, 7,444 bytes; its disassembly
has no `memset` calls and the `vm_l/vm_r` symbols are absent. Normal ITCM is
**50,056 / 65,536** (-136), AXI **510,208 / 524,288** (-384; 14,080 margin),
QSPI 384,672 bytes. Static DTCM remains 62,208 / 65,536; DMA/CPU D2 remain
22,268 / 143,648. Detail OFF uses 50,184 ITCM / 511,272 AXI; detail ON
50,944 / 515,400. Static figures do not establish runtime stack/heap margins.

Image SHA256 identities (frontend unchanged):

- Detail OFF: `ed76c1aa03be553d822f9f917ef223ce705625c078112ce8cc4a5267eb253dc6`.
- Normal: `73db0e2908337cd1539721c99e0a44c310279e2b7c782e097d9a769d69e659d6`.
- Detail ON, build only: `e7450463be640f81b82002cb749b294dfb48e7712d9dd1a365ff9459d44d4558`.

Same combined detail-OFF workload as the named-render reference; active USB
import excluded.

| Image / run | Duration | Windows / blocks | Weighted mean cycles | Peak cycles | Peak µs | Deadline |
|---|---:|---:|---:|---:|---:|---:|
| Named render, first | 90.192 s | 18 / 90,025 | 299,469.06 | 491,999 | 1,024.998 | 102.4998% |
| Named render, repeat | 90.573 s | 18 / 90,038 | 299,426.54 | 472,723 | 984.840 | 98.4840% |
| Direct accumulation, first | 90.200 s | 19 / 95,167 | 297,562.73 | 475,581 | 990.794 | 99.0794% |
| Direct accumulation, repeat | 90.387 s | 19 / 95,047 | 297,525.57 | 449,868 | 937.225 | 93.7225% |

Retain direct accumulation: both matched means fall about **0.64%**, roughly
**4 µs per callback**, and the normal image frees 384 bytes of AXI SRAM.
The five-second reporting windows straddle workload boundaries, giving 19
complete reports per candidate run versus 18 in the reference; these are
whole-image short screens, not an isolated kernel benchmark. The two observed
peaks are below 1 ms, but ranges overlap the reference and 99.0794% leaves
insufficient headroom. No reliable worst-case gain or full capacity pass is
claimed. Scratch no longer exists, so the conditional DTCM scratch-placement
alternative is unnecessary; mixer/master placement remains a separate trial.

Both clean functional runs pass with 135 MIDI bursts and one Pattern file
cycle each; sampled stream underruns/console drops and final USB-drop/ISR-log
counters are zero. Evidence:
`logs/stereo-0-ladder-20260928-{034734,034958}.{log,json}`,
`logs/render-accumulate-clean-boot-state.json`,
`logs/render-accumulate-state.json`, symbols and render disassembly.
Earlier 85.3713%, 86.5040%, 121.8796% and subsequent breaches remain valid.
Full HV-019 capacity/soak, runtime memory, listening (019e) and HV-042 active
USB import remain open.

The initial accumulation attempt `logs/stereo-0-ladder-20260928-034419.json`
aborted at its setup baseline before the timed workload: `STATE` reported four
console RX **bytes** dropped, eight voices, streaming active and zero stream
underruns. The counter is `LineReader::DroppedBytes`, not lost MIDI events;
it increments when bytes arrive while a complete command is still held. The
specific sender/timing cause is not established. The failed attempt and
`logs/render-accumulate-setup-failed-state.json` are preserved; it supplies no
matched timing result. The identical image is reflashed for a fresh-counter
retry; no firmware or benchmark pacing change is made.

## 2026-09-28 — Vendor SAI dispatch placement

Source `f7cdb05` plus this trial. A WaveX-owned section fragment is included
before the generated QSPI script's generic `.text` wildcard; the trailing
auxiliary script cannot reclaim sections already assigned there. It owns the
existing annotated ITCM functions and selects only the vendor audio callback,
DMA dispatcher and SAI RX completion chain. No vendor source is patched.

Startup audit: `DaisySeed::Init` initializes audio before `InitItcm`, and
`AudioHandle::Impl::Init` calls `SaiHandle::GetConfig`. That accessor remains
in QSPI, as do `GetOffset`, interrupt vector entry stubs and startup-used
`memcpy`/`memset`. Selected callback bodies run only after audio DMA starts;
UART DMA is also initialized after the copy. The boot sequence is unchanged.
Cold WaveX functions need no eviction for this trial. The SRAM debug linker
script is unaffected. The included fragment participates in CMake configure
dependencies; the generated primary script is already a link dependency.

All three persistent variants build. Normal ITCM is **54,144 / 65,536**,
up 4,088 bytes; detail OFF **54,272**, detail ON **55,032**. AXI remains
510,208 / 511,272 / 515,400 respectively; static DTCM 62,208 / 65,536,
DMA/CPU D2 22,268 / 143,648. Normal QSPI load-region usage is 384,696 bytes
(+24): that region includes the ITCM load image, so relocation does not remove
those bytes from storage. Runtime margins remain open.

Normal ELF verifies these addresses (bytes):

| Body | ITCM address | Size |
|---|---:|---:|
| AudioHandle::Impl::InternalCallback | `0xc1f8` | 2,672 |
| HAL_DMA_IRQHandler | `0xcc68` | 1,060 |
| SAI_DMARxCplt | `0xd08c` | 90 |
| SAI_DMARxHalfCplt | `0xd0e8` | 10 |
| HAL_SAI_RxCpltCallback | `0xd0f4` | 112 |
| HAL_SAI_RxHalfCpltCallback | `0xd164` | 120 |

The vendor callback still makes far calls to the two intentionally retained
QSPI accessors. `DMA1_Stream0/1_IRQHandler` remain QSPI entry stubs.
Evidence: `logs/sai-dispatch-*-symbols.txt` and vendor disassembly.

Image SHA256 identities (frontend unchanged):

- Baseline detail ON (`f7cdb05`): `e7450463be640f81b82002cb749b294dfb48e7712d9dd1a365ff9459d44d4558`.
- Candidate detail ON: `5f66bba904f7a63686cbbbd14bdd1a11f1fa784861e28d20ce939736ce5515aa`.
- Candidate detail OFF: `40a9bd234ca30f134dac88a64529a80e67d8c9864eb21c4a3de4dec25f1051d3`.
- Candidate normal: `e27314f33e588bcf40e72484c265706477e3b6b0de8767f47503ab78f620f4cc`.

Same combined workload; active USB import excluded. Detail ON is used for
IRQ-entry-to-callback attribution, detail OFF for callback-budget comparison.
These dispatch records belong to the callback selected as each window's peak;
they are not maxima or a distribution over every IRQ. They exclude event-to-IRQ
pending/masked latency and the vendor's post-callback conversion work.
Detailed matched runs each contain 18 complete five-second windows:

| Detail ON | Duration | Blocks | Mean callback cycles | Peak callback cycles | Dispatch min / median / max cycles |
|---|---:|---:|---:|---:|---:|
| Baseline | 90.523 s | 90,052 | 309,054.30 | 511,979 | 6,025 / 10,666.5 / 13,135 |
| SAI in ITCM | 90.277 s | 90,021 | 307,613.88 | 502,337 | 3,114 / 4,256 / 12,704 |

Median dispatch associated with each peak falls about **60.1%**, from
22.22 to 8.87 µs. The 12,704-cycle outlier remains. The tracker only accumulates
per-IRQ overlap after callback entry; dispatch can include earlier preemption,
which this trace cannot identify. No cause for that remaining outlier is
established, and this median is not a per-block dispatch average. Neither
masked event latency nor post-callback conversion cost is measured here.

Both detailed functional runs pass with 135 MIDI bursts and one Pattern file
cycle each. Stream underrun, console/USB drop and ISR-log counters are zero;
IRQ overflow fields are zero. Evidence:
`logs/stereo-0-ladder-20260928-{035652,040058}.{log,json}`,
`logs/sai-dispatch-{baseline,candidate}-peaks.json` and state snapshots.
Detail-OFF comparison:

| Image / run | Duration | Windows / blocks | Mean callback cycles | Peak cycles | Peak µs | Deadline |
|---|---:|---:|---:|---:|---:|---:|
| Direct accumulation, first | 90.200 s | 19 / 95,167 | 297,562.73 | 475,581 | 990.794 | 99.0794% |
| Direct accumulation, repeat | 90.387 s | 19 / 95,047 | 297,525.57 | 449,868 | 937.225 | 93.7225% |
| SAI in ITCM, first | 91.211 s | 18 / 90,024 | 297,587.55 | 486,993 | 1,014.569 | 101.4569% |
| SAI in ITCM, repeat | 90.146 s | 18 / 90,023 | 297,659.97 | 483,492 | 1,007.275 | 100.7275% |

Retain this placement **for the measured dispatch reduction**, not as a
callback-body optimization. Detail-OFF means are effectively flat (increases
of 0.008% / 0.045%, about 0.05 / 0.28 µs). Both observed callback peaks now
breach 1 ms. Short-run peak variation and different report-window alignment
prevent attributing that difference to placement; no worst-case gain, complete
IRQ-service-time improvement or capacity acceptance is established. Dispatch
is outside the callback timer, so its reduction is a separate result.

Both detail-OFF functional runs pass with one Pattern file cycle each, zero
sampled stream underruns/console drops and final zero USB-drop/ISR-log counters.
The first ran 91.211 seconds with **137** MIDI bursts; the repeat ran 90.146
seconds with **135**. Five-second reports straddle workload boundaries.
Evidence: `logs/stereo-0-ladder-20260928-{040455,040721}.{log,json}`,
`logs/sai-dispatch-state.json` and the three-ELF placement check JSON.
Full HV-019 capacity/soak, runtime memory, physical listening, independent
IRQ-entry latency and HV-042 active USB import remain open. Preserve earlier
85.3713%, 86.5040%, 121.8796% and subsequent breaches.

## 2026-09-28 — exp2f code placement

Source `151cac5` plus this trial. Select only `libm_a-sf_exp2.o(.text)`
from the linked libm archive into ITCM; this object contains the 208-byte
`exp2f`. Its 328-byte `__exp2f_data` table and exceptional-range helpers remain
in QSPI. No arithmetic, approximation, caller or input range changes. The
archive/member selector follows the [GNU ld input-section syntax](https://sourceware.org/binutils/docs/ld/Input-Section-Basics.html).

The startup audit walks direct calls/branches from all 22 init-array entries,
`DaisySeed::Init` and DTCM initialization in the accepted ELF. It finds 178
reachable symbols and no unresolved indirect calls or path to `exp2f`.
`cosf` is reached by static fade-table initialization and remains in QSPI,
as do startup-used memory routines. Evidence: `logs/math-startup-audit.json`,
`logs/math-startup-audit-summary.txt` and `logs/math-startup-init-array.txt`.

All three builds pass, with `exp2f` verified in ITCM and the table, exceptional
helpers, `cosf`, `memcpy` and `memset` verified in QSPI. Normal ITCM is
54,368 / 65,536 bytes (+224 including linkage/alignment); detail OFF 54,496,
detail ON 55,256. AXI remains 510,208 / 511,272 / 515,400; static DTCM 62,208,
DMA/CPU D2 22,268 / 143,648. Normal QSPI load-region usage is 384,640 bytes.
Evidence: `logs/exp2-code-placement-check.json` and variant symbols/build logs.

Image SHA256 identities (frontend unchanged):

- Detail OFF: `261c61aaa4945e6dd00e3793bb171e69cd6182831715e57e96f97d3d9d7bb9de`.
- Detail ON: `cee7f3d40d9d21e8361c71278059dd22cac6b683375876cacab830bd9cf88c8f`.
- Normal: `68dc426a8b3afd96220e86c71dda7f27ba67a7196bd900136618fce7d9f04a65`.

Matched detail-OFF combined workload, active USB import excluded:

| Image / run | Duration | Windows / blocks | Mean callback cycles | Peak cycles | Peak µs | Deadline |
|---|---:|---:|---:|---:|---:|---:|
| SAI reference, first | 91.211 s | 18 / 90,024 | 297,587.55 | 486,993 | 1,014.569 | 101.4569% |
| SAI reference, repeat | 90.146 s | 18 / 90,023 | 297,659.97 | 483,492 | 1,007.275 | 100.7275% |
| exp2f code, first | 90.149 s | 18 / 90,030 | 297,453.95 | 469,958 | 979.079 | 97.9079% |
| exp2f code, repeat | 90.223 s | 18 / 90,029 | 297,436.90 | 477,476 | 994.742 | 99.4742% |

**Do not retain code-only placement.** Mean changes of -0.045% / -0.075%
(0.28 / 0.46 µs) are effectively flat at this screen's resolution, with no
isolated instruction-fetch measurement. The lower short-run peaks do not
establish worst-case improvement. Preserve the candidate patch for a later
combined comparison; table placement is a separate trial on the accepted
reference. No mathematical approximation was evaluated here.

Both functional runs pass with 135 MIDI bursts and one Pattern file cycle
each. Sampled stream underruns/console drops and final USB-drop/ISR-log counters
are zero. Evidence: `logs/stereo-0-ladder-20260928-{042015,042239}.{log,json}`,
`logs/exp2-code-state.json`, three-variant placement checks and
`logs/exp2-code-candidate.patch`. Firmware changes are restored after the trial;
no new host behavioral tests are needed for a rejected linker-only candidate.
Full capacity/soak, listening, runtime memory, independent IRQ-entry latency
and HV-042 active-import acceptance remain open. Earlier breaches remain valid.

## 2026-09-28 — Shared exponential table placement

Source `b5bf0c5` plus this trial, using the accepted SAI firmware reference.
Copy only the 328-byte `__exp2f_data` table into ITCM through the existing
section copy. `exp2f` and `powf` code remain in QSPI. The archive also lists
`expf` as a table consumer; the startup call audit covers all three and finds
no pre-copy path. Static initialization's `cosf` and memory routines remain
in QSPI. This is a placement experiment, with unchanged math and coefficients.
All 328 bytes in the normal ELF match the archive's original table exactly.

All three builds pass. ELF checks verify the table in ITCM and functions in
QSPI. Normal ITCM is 54,472 / 65,536 bytes (+328), detail OFF 54,600, detail ON
55,360. AXI remains 510,208 / 511,272 / 515,400; static DTCM 62,208, DMA/CPU D2
22,268 / 143,648. Normal QSPI load-region usage is 384,688 bytes. The table is
8-byte aligned and copied by the existing startup routine; no new startup
sequence, DMA buffer or dynamic allocation is introduced.

Image SHA256 identities (frontend unchanged):

- Detail OFF: `efa1eaaebdb384ca04adee1b9ec2df6edf14aff055c55ba7b460419cbc0cfb75`.
- Detail ON: `e6371bebe50d40a451397c17b2b2725af6dea90aa49fcb650aad52667de761db`.
- Normal: `eec6b692961d6cdfbb808b7a4eb9fa1e69b3b61b6f7067a149c2004f5629399b`.

Evidence: `logs/exp2-table-{archive-users.txt,startup-audit.json,placement-check.json,bytes-check.json}`,
variant symbols and build logs. The earlier code-only trial is not included.

Matched detail-OFF combined workload, active USB import excluded:

| Image / run | Duration | Windows / blocks | Mean callback cycles | Peak cycles | Peak µs | Deadline |
|---|---:|---:|---:|---:|---:|---:|
| SAI reference, first | 91.211 s | 18 / 90,024 | 297,587.55 | 486,993 | 1,014.569 | 101.4569% |
| SAI reference, repeat | 90.146 s | 18 / 90,023 | 297,659.97 | 483,492 | 1,007.275 | 100.7275% |
| Table in ITCM, first | 90.290 s | 18 / 90,026 | 295,492.19 | 479,840 | 999.667 | 99.9667% |
| Table in ITCM, repeat | 90.122 s | 18 / 90,025 | 295,626.90 | 479,260 | 998.458 | 99.8458% |

**Retain table placement.** Matched means fall 0.704% / 0.683%
(4.37 / 4.24 µs), with a 328-byte ITCM cost and no AXI/DTCM growth. The table
is shared with `powf`, so the change cannot be attributed to `exp2f` alone.
Whole-image layout also changes; this is not an isolated memory-stall counter.
The near-deadline peaks supply no adequate headroom or reliable worst-case
improvement. Dispatch and post-callback conversion are outside this timer.

Both functional runs pass with 135 MIDI bursts and one Pattern file cycle
each. Sampled stream underruns/console drops and final USB-drop/ISR-log counters
are zero. Evidence: `logs/stereo-0-ladder-20260928-{042847,043112}.{log,json}`
and `logs/exp2-table-state.json`. Full capacity/soak, runtime memory, physical
listening, independent IRQ-entry latency and HV-042 active-import acceptance
remain open; preserve historical breaches. No new numerical approximation or
new behavioral unit test is introduced for this byte-identical relocation.

## 2026-09-28 — Direct scheduler event output

Source `46a30c4` plus this trial. The callback's event array has at least the
scheduler's 64-event admission capacity, so `ProcessEvents` now writes complete
events directly into it. Small output buffers retain a separate fixed stack
array and sort-before-truncate path; zero-capacity calls still advance the
clock and consume due events. Sorts with zero or one event are skipped.
No queue, event order, Pattern ownership, RNG sequence or admission bound changes.

Lifetime/write-before-read proof: caller storage contains live `TriggerEvent`
objects. `AppendRange` assigns a complete `MakeEvent` value to every emitted
slot before returning its live count (melodic lanes then fill timing/gate fields). Only
`[0, count)` is sorted/read, and the existing bound prevents overflow. Default
member initialization and the remaining caller event/selection arrays are
unchanged; no raw unconstructed storage is introduced. Truncation still keeps
the earliest sorted events, rather than the first tracks traversed.

All three builds and 31 focused scheduler tests pass. New tests compare full
and truncated buffers through 64-event chords, tempo changes, queued Pattern
launch/Stop, seek, retriggers and restart, with surrounding and unused-span
sentinels. A separate zero-capacity test verifies clock/event consumption.
ELF checks place `ProcessEvents` in ITCM (544 bytes) and the small-buffer
fallback in QSPI (98 bytes). The normal path has no 3,072-byte staging clear,
per-record default-fixup loop or copy to the caller. The callback still owns
its original event array, so this reduces transient stack use, not static RAM.

Normal ITCM is 54,672 / 65,536 bytes (+200); detail OFF 54,800, detail ON
55,560. AXI remains 510,208 / 511,272 / 515,400, static DTCM 62,208 and DMA/CPU
D2 22,268 / 143,648. Normal QSPI load-region usage is 384,992 bytes.

Image SHA256 identities (frontend unchanged):

- Detail OFF: `923d3c0a78182ef2b5579aa58ddd6c8606723a83d89d98f675e4d27e7ac35d68`.
- Detail ON: `91fc7c3be4dc498e2401c1e8d285b8b17c93eac3aea27105e53ddf7f969b38ab`.
- Normal: `5afd9810f585f954f026a8e3b25a6fb5dca3672de37a0fc191301f4b1ae8ba12`.

Evidence: `logs/scheduler-direct-{placement-check.json,normal-disassembly.txt,transport-disassembly.txt,host-tests.log}`,
variant build logs and symbols.

Matched detail-OFF combined workload, active USB import excluded:

| Image / run | Duration | Windows / blocks | Mean callback cycles | Peak cycles | Peak µs | Deadline |
|---|---:|---:|---:|---:|---:|---:|
| Table reference, first | 90.290 s | 18 / 90,026 | 295,492.19 | 479,840 | 999.667 | 99.9667% |
| Table reference, repeat | 90.122 s | 18 / 90,025 | 295,626.90 | 479,260 | 998.458 | 99.8458% |
| Direct output, first | 90.153 s | 18 / 90,025 | 294,323.13 | 473,484 | 986.425 | 98.6425% |
| Direct output, repeat | 90.281 s | 18 / 90,025 | 294,418.72 | 481,421 | 1,002.960 | 100.2960% |

**Retain direct output and the zero/one-event sort guard.** Matched mean
reductions are 0.396% / 0.409% (2.44 / 2.52 µs). The repeat still breaches
1 ms, and the peak ranges overlap; no reliable worst-case gain is established.
The change includes a whole-image layout shift, not an isolated memset timing.

Both functional screens pass with 135 MIDI bursts and one Pattern file cycle
each, zero sampled stream underruns/console drops and final zero USB drops/ISR
logs. Evidence: `logs/stereo-0-ladder-20260928-{044023,044248}.{log,json}` and
`logs/scheduler-direct-state.json`. Full capacity/soak, runtime stack margin,
physical listening/latency and active-import acceptance remain open. Preserve
historical overloads and this new 100.2960% peak.

## 2026-09-28 — Prepared-map publication gating

Source `1c2b579` plus this trial. The prepared map is immutable while held by
the callback's mailbox consumer. Mono policy and arp configuration are derived
from that map; their two 16-Track SDRAM scans now run only on first use or a
successful `AcquireLatest`. Publication, including revocation, remains the sole
update boundary. Pointer equality and foreground Track revisions are not used
as publication identities, so reused mailbox slots cannot hide an update.

A callback-owned first-use flag is explicitly cleared by engine initialization;
all map-pointer replacement happens there before audio starts. The live drain's
`refresh_map` argument defaults true for existing callers, and production passes
the same acquisition decision used for arp synchronization. Refreshing null
clears the Mono summary/ledger as before. Note draining, overflow release/pruning,
Mono fallback and stop fences still run every block, in their original order.
No references survive a later mailbox acquisition, and no new foreground writer
is introduced for callback state.

All three builds and 39 focused live-note, arp, prepared-map and mailbox tests
pass. New cases cover unchanged-map fallback, same-address mode refresh,
null-map invalidation and runtime reset. ELF checks retain the concrete drain
in ITCM; its false-refresh branch skips the 16-Track scan before touching those
policy fields. The one-byte first-use flag uses existing AXI alignment slack.
Normal ITCM is 54,760 / 65,536 (+88), detail OFF 54,880 (+80), detail ON 55,656
(+96). AXI remains 510,208 / 511,272 / 515,400; static DTCM 62,208 and DMA/CPU
D2 22,268 / 143,648. Normal QSPI load-region usage is 385,064 bytes.

Image SHA256 identities (frontend unchanged):

- Detail OFF: `75618fb24ced7c6113b13c359f3cc8f50ba38a335d4bf876d23788ee565df765`.
- Detail ON: `996d81a589e0e9db595f524fb981c290fb686ce2819f745c186f6477a0b84b32`.
- Normal: `ccf7770b444d3953ae566a5b11e977d009e21a9df50434c78344678aed7a21b5`.

Evidence: `logs/map-publication-{placement-check.json,normal-disassembly.txt,host-tests.log}`,
variant symbols and build logs.

Matched detail-OFF combined workload, active USB import excluded:

| Image / run | Duration | Windows / blocks | Mean callback cycles | Peak cycles | Peak µs | Deadline |
|---|---:|---:|---:|---:|---:|---:|
| Direct scheduler reference, first | 90.153 s | 18 / 90,025 | 294,323.13 | 473,484 | 986.425 | 98.6425% |
| Direct scheduler reference, repeat | 90.281 s | 18 / 90,025 | 294,418.72 | 481,421 | 1,002.960 | 100.2960% |
| Publication gating, first | 90.284 s | 18 / 90,024 | 292,146.15 | 484,404 | 1,009.175 | 100.9175% |
| Publication gating, repeat | 90.116 s | 18 / 90,034 | 292,133.70 | 482,095 | 1,004.365 | 100.4365% |

**Retain publication gating.** Matched means fall 0.740% / 0.776%
(4.54 / 4.76 µs), without static RAM growth. Both observed peaks still breach
1 ms; no worst-case improvement or capacity acceptance is established.
The source change removes repeated invariant reads, but this whole-image
comparison does not isolate their memory-stall cycles from layout effects.

Both functional runs pass with 135 MIDI bursts and one Pattern file cycle
each. Sampled stream underruns/console drops and final USB-drop/ISR-log counters
are zero. Evidence: `logs/stereo-0-ladder-20260928-{045133,045357}.{log,json}`
and `logs/map-publication-state.json`. Full capacity/soak, runtime memory,
physical MIDI/listening, independent IRQ-entry latency and HV-042 active import
remain open. Preserve earlier overloads and both new deadline breaches.

## 2026-09-28 — Per-source region-fade preparation

Source `b5f726e` plus this trial. The first candidate stores a prepared
`RegionFade` in each callback-owned sample source, derived in `InitSource`
after start/end bounds,
source-rate fade conversion and crossfade suppression/clamping. Its render slices
borrow this immutable value while advancing the source cursor. Trigger/reuse
replaces it for each oscillator, and removal clears the secondary source.
Pitch and modulation do not change the source-frame region or fade lengths.
The per-sample gain, interpolation, filter ordering and dual-source behavior
are unchanged. This moves preparation to admission; it does not move sample
processing or evolving modulation out of a render slice.

Both candidates pass all three firmware builds and 120 focused voice/fade
tests. The candidate-only regression reuses one Mono voice with overlapping head/tail requests, independent primary
and secondary regions at 44.1 kHz on a 48 kHz engine, then removes fades and the
secondary source. Existing tests cover fades, crossfade suppression, fractional
cursors and slicing. Both `InitSource` and `RenderAdd` remain in ITCM. The linked
normal RenderAdd has no unsigned 64-bit divide calls (four previously); its
floating divide sites fall from thirteen to two. InitSource gains two unsigned
64-bit divide sites and four floating divide sites. These are static call-site
counts, not measured execution counts or cycle attribution.

The cache costs 24 bytes per source, 384 bytes across eight dual-source voices.
Static DTCM is 62,592 / 65,536 bytes, leaving 2,944 bytes under the static cap
reserved against runtime stack growth. Normal ITCM is 54,568 (-192), detail OFF
54,688 (-192), detail ON 55,472 (-184). AXI remains 510,208 / 511,272 / 515,400;
DMA/CPU D2 remains 22,268 / 143,648. Normal QSPI load usage is 384,920 bytes.

Image SHA256 identities (frontend unchanged):

- Detail OFF: `83641ebd2869c93cd200fbcf29eea626711d53179ab0927f117eb57c374c9566`.
- Detail ON: `55aaf811125a0ecd6bdd8b337f94d0d83c6d63dc2f6b40060c8b6dc3760b03cb`.
- Normal: `6cbcb610a8108234996954e02c0bcba448cfced8581c98bafcb1c68172f17ef9`.

The original combined workload sets region fades to zero. New benchmark
`--fade-in-ms` / `--fade-out-ms` options record requested values and verify the
SAMPLE reply; a silently clamped request fails setup. The matched fade workload
sets both to 10 ms on the 512-frame 44.1 kHz region, with loop crossfade zero.
Its overlapping requests exercise proportional fade clamping. All other
combined controls, bursts, streaming and file operations are retained; active
USB import remains excluded. Two further runs of each candidate repeat the original
20 ms crossfade / zero-region-fade workload to check its common-case cost.


A second candidate copies the cached value into local render-slice variables
instead of borrowing it. This leaves the preparation boundary and source state
unchanged, while allowing the compiler to treat fade values as independent of
output-buffer writes. It is an access/layout experiment, not proof that aliasing
caused the first result. The same 120 focused tests and all three builds pass.
Normal/detail-OFF/detail-ON ITCM is 54,552 / 54,672 / 55,544; DTCM and AXI are
unchanged from the first candidate. Normal QSPI load usage is 384,920 bytes.

Local-copy image identities:

- Detail OFF: `04c3bae556b761a7bc72246888701f37a8700ba8626dc10af921da5c17a1dbea`.
- Detail ON: `3c2de87beca7e9b743e6ba85dbedb2f9308e945f7705f08542e7076e79236e71`.
- Normal: `1ff5bc0dadc02d768b62818ae96818496ba1fdc088109ea3f388ae8e842a4e67`.

Detail-OFF comparisons (fades and crossfade are separate workloads):

| Image / run | Duration | Windows / blocks | Mean callback cycles | Peak cycles | Peak µs | Deadline |
|---|---:|---:|---:|---:|---:|---:|
| Fades: reference, first | 90.205 s | 18 / 90,039 | 248,827.57 | 477,392 | 994.567 | 99.4567% |
| Fades: reference, repeat | 90.153 s | 18 / 90,049 | 248,903.35 | 513,426 | 1,069.638 | 106.9638% |
| Fades: borrowed cache, first | 90.208 s | 18 / 90,028 | 249,120.42 | 479,864 | 999.717 | 99.9717% |
| Fades: borrowed cache, repeat | 90.912 s | 18 / 90,041 | 249,004.04 | 543,644 | 1,132.592 | 113.2592% |
| Fades: local copy, first | 90.185 s | 18 / 90,176 | 246,268.44 | 524,931 | 1,093.606 | 109.3606% |
| Fades: local copy, repeat | 90.265 s | 18 / 90,042 | 246,308.78 | 474,391 | 988.315 | 98.8315% |
| Crossfade: reference, first | 90.284 s | 18 / 90,024 | 292,146.15 | 484,404 | 1,009.175 | 100.9175% |
| Crossfade: reference, repeat | 90.116 s | 18 / 90,034 | 292,133.70 | 482,095 | 1,004.365 | 100.4365% |
| Crossfade: borrowed cache, first | 91.223 s | 18 / 90,020 | 294,758.47 | 485,918 | 1,012.329 | 101.2329% |
| Crossfade: borrowed cache, repeat | 90.273 s | 18 / 90,023 | 294,821.48 | 480,855 | 1,001.781 | 100.1781% |
| Crossfade: local copy, first | 90.271 s | 18 / 90,029 | 293,249.28 | 484,801 | 1,010.002 | 101.0002% |
| Crossfade: local copy, repeat | 90.616 s | 18 / 90,022 | 293,223.36 | 471,131 | 981.523 | 98.1523% |

**Reject both source-cache candidates.** Borrowing the cached struct is
0.04–0.12% slower on fade-enabled means and 0.89–0.92% slower on the original
crossfade workload. Local copies lower fade-enabled means by 1.03–1.04%
(5.33–5.41 µs), but raise original-workload means by 0.37–0.38% (2.27–2.30 µs).
That tradeoff does not justify the 384-byte DTCM cost for the common zero-fade
path. Peaks still breach the deadline in both candidates, with overlapping
ranges; none establishes a worst-case gain. These whole-image comparisons
include changed voice layout and code generation. They do not isolate an
aliasing, register-pressure or memory-stall cause.

Restore the accepted renderer and voice layout. Keep the benchmark fade options
and readback checks. A compact foreground-prepared source record remains a
separate roadmap experiment; do not repeat this larger per-source cache without
new evidence. Both rejected patches, build/ELF evidence, and candidate-only
regression tests are preserved in `logs/fade-{prep,copy}-candidate.patch` and
corresponding build, symbol, disassembly and host-test logs. Static site counts
are in `logs/fade-prep-placement-check.json`.

All ten new functional screens pass (two baselines plus four per candidate).
Each has one Pattern file cycle; runs `051313` and `051559` have 137 MIDI bursts,
the others 135. Sampled stream underruns/console drops and final USB-drop/ISR-log
counters are zero. Evidence: `logs/stereo-0-ladder-20260928-{050116,050341,051049,051313,051559,051824,052205,052429,052710,052935}.{log,json}`
and `logs/fade-{prep-baseline,prep-fades,prep-crossfade,copy-fades,copy-crossfade}-state.json`.
Retain the new overloads, including 106.9638% baseline and 113.2592% candidate
peaks. Full capacity/soak, runtime memory, physical listening/MIDI and HV-042
active-import gates remain open. Functional PASS does not mean deadline PASS.

## 2026-09-28 — Global LFO invariant preparation

Source `f8175e9` plus this trial. The callback remains the sole owner of the active global LFO. Its source of
truth is the latest immutable settings snapshot and current scheduler tempo;
Wave/rate configuration is derived on first use and each settings publication;
rate is also refreshed on each synced tempo change. Small MIDI-clock servo corrections are not quantized
away. Unsynced tempo changes do not alter the rate. The underlying control-rate
LFO derives phase increment and tick duration when its rate or tick frequency
changes, with the same clamping and floating-point operations as before.

Every tick still advances phase, elapsed delay/fade time and sample-and-hold,
and applies the same explicit/transport/note retrigger decisions in the same
order. Voice LFOs, per-slice modulation evaluation and destination feedback are
unchanged. This removes redundant configuration and the associated waveform
recomputation; it does not hold changing modulation sources across slices.

Eighteen focused LFO/global-LFO tests pass. New coverage checks default/changed
control frequency, rate-before-Init, clamping, reset/retrigger and delay/fade
against direct per-tick arithmetic, then compares cached global configuration
with per-tick configuration across every waveform/division, live settings
publication, Project restore, run changes and fine/coarse tempo changes.

All three builds pass. `GlobalLfo::Tick` remains in QSPI (1,112 bytes, +32);
its settings/tempo checks bypass redundant preparation in the unchanged-settings
path. The object grows 12 bytes to 160, using existing AXI alignment slack.
Normal/detail-OFF/detail-ON ITCM remains 54,760 / 54,880 / 55,656; AXI remains
510,208 / 511,272 / 515,400; static DTCM remains 62,208. Normal QSPI load usage
is 385,128 bytes (+64). Voice layout is the accepted pre-fade-cache layout.

Image SHA256 identities (frontend unchanged):

- Detail OFF: `1ef605a083ed3646600d2ea8312b9789b24acd8f9d80e1a012148a5d353bff50`.
- Detail ON: `da8ff0a7240ff00ca0d3b07ddbc1a3afb452da2ca9dce1c1bbd972dc5073b1d2`.
- Normal: `f512b034e24418970b837f77a1bc543fcd5cd66e66c330121732b868a0b79867`.

Matched detail-OFF combined workload, active USB import excluded:

| Image / run | Duration | Windows / blocks | Mean callback cycles | Peak cycles | Peak µs | Deadline |
|---|---:|---:|---:|---:|---:|---:|
| Publication reference, first | 90.284 s | 18 / 90,024 | 292,146.15 | 484,404 | 1,009.175 | 100.9175% |
| Publication reference, repeat | 90.116 s | 18 / 90,034 | 292,133.70 | 482,095 | 1,004.365 | 100.4365% |
| LFO preparation, first | 90.314 s | 18 / 90,023 | 290,106.54 | 478,553 | 996.985 | 99.6985% |
| LFO preparation, repeat | 90.093 s | 18 / 90,026 | 290,022.15 | 477,798 | 995.413 | 99.5413% |

**Retain global LFO preparation.** Matched means fall 0.698% / 0.723%
(4.25 / 4.40 µs), without growth in the reported static RAM totals. The peaks
are still near the full callback budget, which excludes dispatch and output
conversion. Two short runs do not establish worst-case margin or close capacity.
Whole-image layout effects are included; this is not isolated sine/divide timing.

Both functional screens pass with 135 MIDI bursts and one Pattern file cycle
each, zero sampled stream underruns/console drops and final zero USB drops/ISR
logs. This screen covers steady global-LFO ticking, not hardware verification of
every sync/restart/clock-servo transition; those transitions have host coverage
and retain HV-032 physical/listening checks. Full capacity/soak, runtime memory
and HV-042 active import remain open; historical deadline breaches are retained.
Evidence: `logs/stereo-0-ladder-20260928-{053532,053757}.{log,json}`,
`logs/global-lfo-prep-state.json`, the variant build/symbol files, focused host
logs and `logs/global-lfo-prep-normal-disassembly.txt`.

## 2026-09-28 — Arp rounded block-boundary admission

Source `14511e7` plus this fix. The next arp onset is a musical tick, while
admission uses its rounded audio frame in a half-open block. The old catch-up
check compared the unrounded tick with the block's start tick first. At 48 kHz
and 120.001 BPM, tick 24 lies just before frame 6,000 and rounds to that first
frame of block 125; the old check silently skipped it. This was exposed while
preparing the separate shared-rate experiment, and reproduced with the accepted
48 kHz implementation before changing it (`logs/arp-rounding-repro.log`).

Catch-up now compares the rounded onset frame with the block origin. A genuinely
elapsed onset still advances to the next grid point; a note rounded to this
block's first frame is admitted once. Musical tick identity, half-open frame
bounds, group gates, note ordering and free/transport ownership remain unchanged.
Four focused arp tests pass, including the new boundary regression in both free
and running modes and the existing ten-minute exact-grid checks.

ELF inspection caught GCC outlining the enlarged Events template into QSPI
(1,236 bytes) and shrinking the ITCM sequencer driver. An explicit always-inline
guard keeps that method in the existing concrete ITCM driver; no mangled-name
linker rule or startup code relocation is introduced. The outlined image was not
flashed. Its symbols are retained in `logs/arp-rounding-outlined-normal-symbols.txt`.

All three final builds pass. Normal/detail-OFF/detail-ON ITCM is 54,896 /
55,016 / 55,168 bytes. Arp Events has no out-of-line symbol in any variant.
Normal and detail-OFF grow 136 bytes relative to the LFO reference; the detailed
variant shrinks 488 because GCC separately outlines the existing MIDI-clock
command handler into QSPI (628 bytes). No detailed timing comparison is claimed.
AXI remains 510,208 / 511,272 / 515,400; static DTCM remains 62,208.
Normal QSPI load usage is 385,320 bytes. Placement deltas are recorded in
`logs/arp-rounding-placement-check.json`.

Image SHA256 identities (frontend unchanged):

- Detail OFF: `dc898a582aee4300d91ba7ad7103f9e9db25714fd1efcf36a64c38741b7dace3`.
- Detail ON: `fc4dce57c967577421f5f3a302ff3e20f9918ba2606ee1b1585451b6d9a7d9b9`.
- Normal: `07facdbbe9434f835599d5ad05761391886be07673e15af2f3f7bbf636cc1fad`.

Matched detail-OFF combined workload (120 BPM), active USB import excluded:

| Image / run | Duration | Windows / blocks | Mean callback cycles | Peak cycles | Peak µs | Deadline |
|---|---:|---:|---:|---:|---:|---:|
| LFO reference, first | 90.314 s | 18 / 90,023 | 290,106.54 | 478,553 | 996.985 | 99.6985% |
| LFO reference, repeat | 90.093 s | 18 / 90,026 | 290,022.15 | 477,798 | 995.413 | 99.5413% |
| Arp boundary fix, first | 90.200 s | 18 / 90,018 | 290,651.02 | 470,298 | 979.788 | 97.9788% |
| Arp boundary fix, repeat | 90.378 s | 18 / 90,026 | 290,662.71 | 473,234 | 985.904 | 98.5904% |

**Retain the correctness fix, with no speed-gain claim.** Mean callback cost
rises 0.188% / 0.221% (1.13 / 1.33 µs). Peaks are lower in these two screens,
but that does not establish repeatable worst-case margin. The frame-boundary
regression is host-reproduced and fixed; the 120 BPM board workload checks
functional compatibility and callback cost, not physical onset timing at the
fractional tempo. Whole-image layout effects are included in the comparison.

Both functional runs pass with 135 MIDI bursts and one Pattern file cycle each.
Sampled stream underruns/console drops and final USB-drop/ISR-log counters are
zero. Evidence: `logs/stereo-0-ladder-20260928-{054742,055007}.{log,json}`,
`logs/arp-rounding-state.json`, build/symbol/ELF files and focused host logs.
HV-031 retains physical clock/onset verification; capacity/soak, runtime memory
and HV-042 active import remain open. Earlier deadline breaches are preserved.

## 2026-09-28 — Shared scheduler and arp rate preparation

Source `a48b167` plus this trial. The scheduler owns sample rate and tempo, and already derives frames per tick
when either changes. Arp event scheduling now reads that prepared value instead
of independently recomputing it with a hardcoded 48 kHz numerator. The arp's
existing tempo-change branch also refreshes ticks per frame; its free-running
anchor is still advanced with the old rate before installing the new rate.
No new cache fields or ownership domains are introduced. Fine clock-servo changes
are retained, and gates continue to use the current block's conversion.

The existing 48 kHz arithmetic is preserved; the shared timebase also makes free
and running arp behavior consistent at other scheduler sample rates. Thirty-six
focused scheduler/arp tests pass, including exact frames across 44.1, 48 and
96 kHz, fine/coarse tempo changes, free/running modes, ten-minute grids, transport
transitions and the separately fixed rounded-block-boundary regression.

All three builds pass. Normal/detail-OFF/detail-ON ITCM is 54,888 / 55,008 /
55,152 bytes (8 / 8 / 16 fewer than the boundary-fix reference). Arp Events and
the rate getter remain inlined. AXI remains 510,208 / 511,272 / 515,400; static
DTCM remains 62,208. Normal QSPI load usage is 385,256 bytes (-64).

Image SHA256 identities (frontend unchanged):

- Detail OFF: `6623600ed361811abfb24184e5c286dad19bffb5d7069a8975d932109479eda8`.
- Detail ON: `9246a434a382fc91cf736860e7f43c9c4fa043cdc5ca9866cb9603d3adcb4087`.
- Normal: `109c0a20f276fa29216e71ffa60c98419f4b5a3f2d5fd79b49adb1b1fa5076a1`.

Matched detail-OFF combined workload, active USB import excluded:

| Image / run | Duration | Windows / blocks | Mean callback cycles | Peak cycles | Peak µs | Deadline |
|---|---:|---:|---:|---:|---:|---:|
| Boundary-fix reference, first | 90.200 s | 18 / 90,018 | 290,651.02 | 470,298 | 979.788 | 97.9788% |
| Boundary-fix reference, repeat | 90.378 s | 18 / 90,026 | 290,662.71 | 473,234 | 985.904 | 98.5904% |
| Shared rate, first | 90.282 s | 18 / 90,023 | 290,669.62 | 464,959 | 968.665 | 96.8665% |
| Shared rate, repeat | 90.417 s | 18 / 90,025 | 290,628.18 | 481,015 | 1,002.115 | 100.2115% |

**Retain the shared timebase for ownership/correctness, with no measured speed
gain.** Means are effectively flat (+0.006% / -0.012%, +0.04 / -0.07 µs).
The repeat's 100.2115% peak breaches 1 ms. Removing two repeated divisions does
not establish a useful callback gain in this whole-image comparison, nor does
it isolate their cost from layout effects. The change removes a duplicate
sample-rate assumption and adds no static storage; the exact-frame host tests
cover the supported scheduler model at three rates. Board timing used 48 kHz.

Both functional screens pass with 135 MIDI bursts and one Pattern file cycle
each, zero sampled stream underruns/console drops and final zero USB drops/ISR
logs. Evidence: `logs/stereo-0-ladder-20260928-{055745,060009}.{log,json}`,
`logs/arp-rate-prep-state.json`, build/symbol/disassembly files and the focused
arp/scheduler logs. HV-031 physical MIDI/onset checks, full capacity/soak,
runtime memory and HV-042 active import remain open. Preserve historical
breaches and this new over-budget peak.

## 2026-09-28 — Idle Pattern-exchange fast path

Pattern exchange remains a single acquire/release ownership protocol. The
callback now observes the state once in a small inline wrapper and returns
false immediately for Idle. Every other state passes that exact observed enum
into the unchanged out-of-line state machine. No second load, new ownership
state or request coalescing is introduced. Capture row/revision/timeout rules,
install/discard behavior, launch/Song transitions and terminal states retain
the same return values and side effects.

Sixteen existing Pattern-exchange and Song tests pass. They cover ownership
return, capture retries/timeout, trigger-block deferral, stopped capture,
install/pause, queued launch/cancel, scoped edits and Song transitions.

Source `fa9960e` plus the trial. All three configurations build. ELF inspection
shows the idle load/acquire barrier/zero branch in the ITCM sequencer driver,
with the 2,110-byte ProcessState body in QSPI. Normal/detail-OFF/detail-ON ITCM
is 54,896 / 55,016 / 55,160 bytes (+8 each). AXI remains 510,208 / 511,272 /
515,400 and static DTCM remains 62,208. Normal QSPI load is 385,296 bytes (+40).

Image SHA256 identities (frontend unchanged):

- Detail OFF: `0beb8ba3cb1bfcfe5b300edcf478539cc0aaf953c97c06158ecd818f90645bc2`.
- Detail ON: `81532214d95539e42c02529f19ccb027e8e8b08a10843b2debe849d031d45cf5`.
- Normal: `3ad5aa0a57d093e29248a88f4c41f2a332c26a56512dcc6ccaa5a793dc29c647`.

Matched detail-OFF combined workload, active USB import excluded:

| Image / run | Duration | Windows / blocks | Mean callback cycles | Peak cycles | Peak µs | Deadline |
|---|---:|---:|---:|---:|---:|---:|
| Shared-rate reference, first | 90.282 s | 18 / 90,023 | 290,669.62 | 464,959 | 968.665 | 96.8665% |
| Shared-rate reference, repeat | 90.417 s | 18 / 90,025 | 290,628.18 | 481,015 | 1,002.115 | 100.2115% |
| Pattern idle, first | 90.072 s | 19 / 95,057 | 292,099.21 | 475,022 | 989.629 | 98.9629% |
| Pattern idle, repeat | 90.440 s | 19 / 95,035 | 292,160.33 | 478,460 | 996.792 | 99.6792% |

**Reject and restore the original implementation.** Mean callback cost rises
0.492% / 0.527% (2.98 / 3.19 µs). Avoiding the idle QSPI call does not produce
a whole-image gain in these matched screens; code layout and cache effects
are included, so this does not isolate the cost of the removed call itself.
Five-second profiling windows straddle the timed interval; actual sampled
block counts are shown. Near-deadline peaks do not establish capacity.

Both functional screens pass with 135 MIDI bursts and one Pattern file cycle
each. Sampled stream underruns/console drops and final USB-drop/ISR-log counters
are zero. Evidence: `logs/stereo-0-ladder-20260928-{061121,061346}.{log,json}`,
`logs/pattern-idle-state.json`, the candidate patch and build/symbol/disassembly
files under `logs/pattern-idle-*`. No production change is retained. HV-019
capacity/soak/runtime memory, HV-031/HV-032 physical controls/listening and
HV-042 active import remain open, with all earlier deadline breaches preserved.

## 2026-09-28 — Reusable callback event and selection storage

The callback exclusively owns two fixed arrays: 80 TriggerEvent records and
80 Selection records. Scheduler production fully assigns every emitted event,
arp production value-initializes each appended event, and sorting/rendering
only read entries below event_count. Each batch description fully assigns its
Selection before Describe, Materialize or admitted handling can read it.
Selection stores indices, not pointers into an acquired map; stale entries are
not consumed on subsequent callbacks. The callback is non-reentrant and no
foreground code accesses either array.

The candidate keeps normal C++17 object lifetime/default initialization but
reuses static arrays instead of reinitializing them on every block. This trades
callback stack/clearing work for 3,840 bytes of initialized AXI data and 960 bytes
of AXI BSS. It introduces neither raw-storage lifetime assumptions nor DTCM/DMA
sharing. Existing dirty-output scheduler tests cover full batches, bounds,
truncation, tempo, seek, launch, melodic lanes, locks, retriggers and stop/start.

The first linked candidate caused GCC to inline the concrete sequencer driver
into Callback and outline its 3,722-byte TriggerBatch instantiation into QSPI.
It was not flashed. A noinline driver variant was built separately to test
whether the intended ITCM placement could be preserved.

The driver noinline variant restores the trigger batch inside ITCM. After
removing the independently rejected Pattern-idle candidate, the final image
uses source `59f68ad` plus only this event-storage patch. Sixty-one focused
scheduler, arp, map and admission tests pass. All three builds fit; no array
guard symbol or runtime initialization call is emitted. Normal ELF driver
local stack reservation drops from 5,804 to 1,036 bytes (register saves excluded),
and its memset call sites drop from 14 to 12. These are static facts, not
standalone cycle attribution.

Normal/detail-OFF/detail-ON ITCM is 54,800 / 54,920 / 54,808 bytes. AXI is
515,008 / 516,104 / 520,520 bytes, leaving 9,280 / 8,184 / 3,768 bytes of static
margin. Array storage is 4,800 bytes; alignment/compiler changes bring total
AXI growth to 4,800 / 4,832 / 5,120 bytes. Static DTCM remains 62,208 bytes.
Normal QSPI load usage is 389,040 bytes (+3,784, including initialized events).
The reduced stack use does not increase the separate AXI static margin.

Image SHA256 identities (frontend unchanged):

- Detail OFF: `7c4e25d31946f733b653b8d9f790d05564e1b640b175087cd909abde17328023`.
- Detail ON: `2022a1628bcad74df5921e83c720101d0a137d1f91c113f808520de2208685ea`.
- Normal: `e4bcca5dbe4361e1a949d98334221315a73dd71c99165db68193696bda55df7a`.

Matched detail-OFF combined workload, active USB import excluded:

| Image / run | Duration | Windows / blocks | Mean callback cycles | Peak cycles | Peak µs | Deadline |
|---|---:|---:|---:|---:|---:|---:|
| Shared-rate reference, first | 90.282 s | 18 / 90,023 | 290,669.62 | 464,959 | 968.665 | 96.8665% |
| Shared-rate reference, repeat | 90.417 s | 18 / 90,025 | 290,628.18 | 481,015 | 1,002.115 | 100.2115% |
| Reused arrays, first | 90.078 s | 18 / 90,032 | 287,235.25 | 474,473 | 988.485 | 98.8485% |
| Reused arrays, repeat | 90.081 s | 18 / 90,024 | 287,233.03 | 471,092 | 981.442 | 98.1442% |

**Retain the bounded callback-owned arrays and concrete driver.** Mean callback
cost falls 1.182% / 1.168% (7.15 / 7.07 µs), while stack reservation falls by
4,768 bytes. This repeatable whole-image gain justifies the measured AXI cost
for this candidate; it does not prove that its static/runtime margins cover
full workloads. The detailed build has only 3,768 bytes of AXI static margin.
Peaks remain close to 1 ms, and earlier deadline breaches remain relevant.

Both functional screens pass with 135 MIDI bursts and one Pattern file cycle
each; sampled stream underruns/console drops and final USB-drop/ISR-log counters
are zero. Evidence: `logs/stereo-0-ladder-20260928-{061938,062202}.{log,json}`,
`logs/event-reuse-accepted-state.json`, candidate patches, all three binaries,
symbol/disassembly files and the four focused test logs. The intermediate
`event-reuse` and `event-reuse-fixed` images included the rejected Pattern
candidate and were never flashed. Only `event-reuse-accepted` is measured here.
HV-019 capacity/soak and runtime memory must cover the tighter AXI margin;
HV-031/HV-032 physical checks and HV-042 concurrent USB import remain open.

## 2026-09-28 — Inline DWT timestamp experiments

The first candidate moves the existing conditional volatile DWT->CYCCNT read from
profiler.cpp into an always-inline header function. Register, fallback value,
call sites and unsigned-delta wrap behavior are unchanged. InitHardware remains
unconditionally called by AudioEngine::Init before audio starts, including
normal profiling-OFF builds. The first variant adds no barriers; neither variant changes timer resets or
CPU-load metering. This removes timestamp-call overhead, so changes to reported
intervals include instrumentation cost and whole-image layout; detailed ON
numbers must not be directly compared with earlier detailed-ON overhead.

All three variants build. Linked symbols contain no GetCycles function and the
normal callback contains direct register loads. Static RAM is unchanged. No new
behavioral host test is warranted for moving the identical register read; ELF
placement and matched on-board DWT screens are the relevant checks.

Source `30cde5c` plus the isolated timestamp patch. The plain inline variant
uses normal/detail-OFF/detail-ON ITCM 54,800 / 54,920 / 55,448 bytes and normal
QSPI load 389,088 bytes. Hashes:

- Detail OFF: `139955ba78df4864bfcf0e5105ec872c24daff8b384d1504d4f6da3d65796d4f`.
- Detail ON: `bd5820a3a293a1e540f049a75920c0484116b8683e2068c2ad42380d4a8a36c2`.
- Normal: `88495d93c7d9172a670c63ee3410c76f968beabd19a95c7060e871e1a029b9b8`.

A follow-up adds the vendored CMSIS `__COMPILER_BARRIER()` before and after
the volatile read. Removing an external call also removes its compiler memory
boundary; a volatile register access alone does not order unrelated nonvolatile
memory accesses. The macro expands to empty volatile assembly with a memory
clobber. It prevents compiler movement of memory accesses without adding a
CPU DMB/DSB or guaranteeing completion of outstanding bus operations. It also
is not a universal fence for pure register arithmetic. See
[CMSIS compiler control](https://arm-software.github.io/CMSIS_6/main/Core/group__compiler__conntrol__gr.html)
and [GCC memory clobbers](https://gcc.gnu.org/onlinedocs/gcc/Extended-Asm.html).
The generated images differ, so this variant gets separate board measurements.

Barrier variant normal/detail-OFF/detail-ON ITCM is 54,800 / 54,928 / 55,016;
normal QSPI load is 388,992 bytes. Both variants leave AXI at 515,008 / 516,104 /
520,520 and DTCM at 62,208 bytes. Neither emits a GetCycles symbol. Hashes:

- Detail OFF: `dc241e69f437c7d3abefe89d5899d15b8d38448bf24689ec53d8c0f54bcfab0f`.
- Detail ON: `4293541d0803dccdb2e2c9f8855ed15f8f8e837465c69ec1dfc69d746e84a218`.
- Normal: `574ac2b9acbbf3e6655e105d0d372a3d95281e81c0f0c383dcb5bb09b6730772`.

Matched detail-OFF combined workload, active USB import excluded:

| Image / run | Duration | Windows / blocks | Mean callback cycles | Peak cycles | Peak µs | Deadline |
|---|---:|---:|---:|---:|---:|---:|
| Event-storage reference, first | 90.078 s | 18 / 90,032 | 287,235.25 | 474,473 | 988.485 | 98.8485% |
| Event-storage reference, repeat | 90.081 s | 18 / 90,024 | 287,233.03 | 471,092 | 981.442 | 98.1442% |
| Plain inline, first | 90.157 s | 18 / 90,278 | 287,864.74 | 483,019 | 1,006.290 | 100.6290% |
| Plain inline, repeat | 90.334 s | 18 / 90,027 | 287,815.29 | 468,482 | 976.004 | 97.6004% |
| Compiler barriers, first | 90.423 s | 18 / 90,024 | 287,634.56 | 473,774 | 987.029 | 98.7029% |
| Compiler barriers, repeat | 90.199 s | 18 / 90,027 | 287,610.73 | 475,840 | 991.333 | 99.1333% |

**Reject both variants and restore the out-of-line timestamp implementation.**
Mean cost rises 0.219% / 0.203% (1.31 / 1.21 µs) for plain inlining and
0.139% / 0.131% (0.83 / 0.79 µs) with compiler barriers. Neither demonstrates a
useful whole-image speed gain; the plain variant also weakens the compiler
memory boundary. These screens include instrumentation/layout effects and do
not isolate call latency. The 100.6290% plain-inline peak exceeds 1 ms; all
near-deadline values and earlier overload findings remain relevant.

All four functional screens pass, each with 135 MIDI bursts and one Pattern
file cycle, zero sampled stream underruns/console drops and final zero USB-drop/
ISR-log counters. Evidence: `logs/stereo-0-ladder-20260928-{062724,062948,063401,063626}.{log,json}`,
`logs/inline-dwt-state.json`, `logs/inline-dwt-barrier-state.json`, both candidate
patches and all build/symbol/disassembly files. No production source change is
retained. Capacity/soak/runtime memory, physical acceptance and HV-042 active
import remain open. The independent command-queue candidates were not part of
these measured images.

## 2026-09-28 — Empty command-queue initialization

The main loop is the sole SequencerCommandQueue producer and cannot run while
the audio callback consumes it. A single acquire Empty check now guards the
local command construction and existing Pop loop. Commands still have their
normal C++17 lifetime/defaults and Pop assigns their complete payload. No raw
storage, new persistent buffer, queue capacity/order or wire behavior changes.
Read/notes coalescing and replies remain outside the empty guard. For detailed
profiling, nonempty command construction is now included in SeqCommands rather
than unassigned callback setup; matched timing uses detail OFF.

Three queue tests pass, and all three builds preserve the concrete ITCM driver
and inlined sequencer TriggerBatch without additional static RAM.

Final isolated source is the accepted event-storage implementation plus this
queue guard, with both timestamp experiments removed. Normal/detail-OFF/detail-ON
ITCM is 54,728 / 54,848 / 54,984 bytes; normal QSPI load is 388,976 bytes.
AXI remains 515,008 / 516,104 / 520,520 and static DTCM remains 62,208 bytes.
Normal sequencer-driver local stack reservation falls from 1,036 to 980 bytes.
Memset call-site count remains 12; the source guard skips construction on the
empty path rather than removing all constructor code from the image.

Image SHA256 identities (frontend unchanged):

- Detail OFF: `8406cb003b376596060a07d0e01c5dddec311b4c2bc4c085fed6f7f1c2d5bd6d`.
- Detail ON: `dead4ea6ef77c51185f15df528e1b910d966195123ffa7bbb76a04944b6b7e94`.
- Normal: `cefee19ee9342b845dee03aca360dfaa8aac3e52beb041c75f9dde7b69ce41b1`.

Matched detail-OFF combined workload, active USB import excluded:

| Image / run | Duration | Windows / blocks | Mean callback cycles | Peak cycles | Peak µs | Deadline |
|---|---:|---:|---:|---:|---:|---:|
| Event-storage reference, first | 90.078 s | 18 / 90,032 | 287,235.25 | 474,473 | 988.485 | 98.8485% |
| Event-storage reference, repeat | 90.081 s | 18 / 90,024 | 287,233.03 | 471,092 | 981.442 | 98.1442% |
| Empty guard, first | 90.501 s | 18 / 90,025 | 287,606.52 | 468,678 | 976.413 | 97.6412% |
| Empty guard, repeat | 90.199 s | 18 / 90,027 | 287,628.30 | 482,491 | 1,005.190 | 100.5190% |
| Fresh identical reference control | 91.237 s | 19 / 95,028 | 287,086.27 | 474,413 | 988.360 | 98.8360% |

**Reject the empty guard and restore the accepted command loop.** Means rise
0.129% / 0.138% (0.77 / 0.82 µs) against the paired earlier reference. The fresh
control reuses the exact accepted image (SHA256
`7c4e25d31946f733b653b8d9f790d05564e1b640b175087cd909abde17328023`),
and returns within 0.052% of its earlier means. This control does not support
time drift as an explanation for a useful hidden gain. Whole-image layout and
instrumentation-window differences still prevent isolated constructor-cost
attribution. Saving 56 stack bytes does not justify retaining a new guard with
no measured callback improvement. The repeat's 100.5190% peak breaches 1 ms.

Both candidate screens pass with 135 MIDI bursts and one Pattern file cycle
each. The control passes with 137 bursts and one file cycle over its slightly
longer 91.237-second interval; actual windows/blocks are shown. All have zero
sampled stream underruns/console drops and final USB-drop/ISR-log counters.
Evidence: `logs/stereo-0-ladder-20260928-{064127,064351,064827}.{log,json}`,
`logs/command-idle-accepted-state.json`, `logs/ref-control-state.json`, the
candidate patch, queue test log and all build/ELF artifacts. Only
`command-idle-accepted` was flashed; earlier command variants included rejected
timestamp code and were build-only. No production change is retained. Capacity/
soak/runtime memory, physical listening and active USB import remain open.

## 2026-09-28 — CMSIS sine code placement

The WaveX-owned linker include claims only .text.arm_sin_f32 before generic
QSPI text. The 136-byte vendored CMSIS kernel moves into ITCM; its 2,052-byte
sinTable_f32 remains in QSPI for a separate experiment. No DSP implementation,
coefficients, phase, waveforms or numeric behavior changes. Both normal-image
table payloads match SHA256 0e805578a690fbf1eb1eca2bf611e78f6ffedf3cd3a876e76ebb119c56416850.

Startup audit: linked call sites are ApplyLiveParams, StartVoice, GlobalLfo::Tick,
VoiceLfo::Advance/Recompute and AudioEngine::Init. libDaisy/src has no sine use.
LFO types have no constructor calling the kernel. main copies ITCM at line810
before InitDSP at898 enters AudioEngine::Init (including global LFO Init/Reset).
The relocated kernel is therefore ready before its first use. Source and the
linked ELF, not an annotation alone, establish these facts.

All three builds place arm_sin_f32 in ITCM and sinTable_f32 in QSPI. Normal/
detail-OFF/detail-ON ITCM grows128bytes (136kernel minus an8byte ITCM veneer);
QSPI callers acquire a reverse veneer. Static RAM is unchanged. The kernel and
table have no algorithm change; retained host numeric coverage remains relevant.

The measured candidate is `ce41ead` plus only the linker rule. Intermediate
`sine-code` builds included the rejected command guard and were not flashed;
`sine-code-accepted` removes it. Thirty-two existing LFO/global-LFO/voice-LFO
host tests pass. Normal/detail-OFF/detail-ON ITCM is 54,928 / 55,048 / 54,936;
AXI remains 515,008 / 516,104 / 520,520 and static DTCM remains 62,208.
Normal QSPI load remains 389,040 bytes. Table identity is recorded in
`logs/sine-code-accepted-table-check.json`; input-section names and startup
call-site evidence are retained with the ELF disassembly.

Image SHA256 identities (frontend unchanged):

- Detail OFF: `a7b75716bfcd1a95855c64c183e8078184ea218052bd71278aae6e412e3630f1`.
- Detail ON: `61f795cbf3d90df785cc975470519aa9b62085086c3210c22b6da12060d766b5`.
- Normal: `34efd414c3071105001ed157a469d4fb74aa5a232e6207d96f096733bacf1a5b`.

Matched detail-OFF combined workload, active USB import excluded:

| Image / run | Duration | Windows / blocks | Mean callback cycles | Peak cycles | Peak µs | Deadline |
|---|---:|---:|---:|---:|---:|---:|
| Event-storage reference, first | 90.078 s | 18 / 90,032 | 287,235.25 | 474,473 | 988.485 | 98.8485% |
| Event-storage reference, repeat | 90.081 s | 18 / 90,024 | 287,233.03 | 471,092 | 981.442 | 98.1442% |
| Fresh identical reference | 91.237 s | 19 / 95,028 | 287,086.27 | 474,413 | 988.360 | 98.8360% |
| Sine code, first | 90.199 s | 18 / 90,028 | 287,548.26 | 468,556 | 976.158 | 97.6158% |
| Sine code, repeat | 90.522 s | 18 / 90,024 | 287,531.70 | 479,933 | 999.860 | 99.9860% |

**Reject code-only relocation; keep the kernel in QSPI.** Mean cost rises
0.109% / 0.104% (0.65 / 0.62 µs) against the paired earlier reference, and
0.161% / 0.155% against the fresh control. These small differences establish
no useful whole-image gain. They do not isolate kernel latency, cache behavior
or reverse-veneer overhead. The near-1 ms repeat peak gives no capacity margin.
Sine-table placement remains a separate experiment; no custom sine approximation
is introduced.

Both candidate screens pass with 135 MIDI bursts and one Pattern file cycle
each, zero sampled stream underruns/console drops and final zero USB-drop/ISR-log
counters. The fresh control used 137 bursts over 91.237 seconds as recorded in
the preceding experiment. Evidence: `logs/stereo-0-ladder-20260928-{065318,065543}.{log,json}`,
`logs/sine-code-accepted-state.json`, all three binaries/symbol files, input
sections, disassembly, table hash and 32 host test results. No production
code-placement change is retained. Capacity/soak/runtime memory, physical
acceptance and HV-042 active import stay open.

## 2026-09-28 — CMSIS sine-table placement

Source `0cd37da` plus only the WaveX linker rule for .rodata.sinTable_f32.
The kernel stays in QSPI; the 2,052-byte read-only table moves into ITCM before
the generic QSPI text/rodata rules can claim it. This follows the same startup
proof as the preceding code-only trial: every linked LFO use, including
AudioEngine::Init, occurs after InitItcm. No DSP algorithm or table value changes.

The raw copied table is byte-identical to the accepted QSPI table: SHA256
`0e805578a690fbf1eb1eca2bf611e78f6ffedf3cd3a876e76ebb119c56416850`.
All three builds preserve QSPI kernel/ITCM table placement. Thirty-two existing
LFO tests pass. Normal/detail-OFF/detail-ON ITCM is 56,856 / 56,976 / 56,864 bytes;
AXI remains 515,008 / 516,104 / 520,520 and static DTCM remains 62,208.
Normal QSPI load is 389,032 bytes. ITCM growth is 2,056 bytes including alignment.

Image SHA256 identities (frontend unchanged):

- Detail OFF: `a2b6cd72c26e457eb6ab436453fe68719f8804f4228d654f2260679db6d2e2b2`.
- Detail ON: `c095d4b99f136190fe6b585ade9a9ec1c14b6b3139529fa71bb4cae6e7ad3db9`.
- Normal: `dfe1711d22967617b677f463cccc038f78cb73dcfadff8442cf793c796463db7`.

The mixer cache is excluded from these measured images. Evidence includes
`logs/sine-table-table-check.json`, the input-section inspection, all three
builds and symbol tables, the candidate patch, and the normal ELF disassembly.

Matched detail-OFF combined workload, active USB import excluded:

| Image / run | Duration | Windows / blocks | Mean callback cycles | Peak cycles | Peak µs | Deadline |
|---|---:|---:|---:|---:|---:|---:|
| Event-storage reference, first | 90.078 s | 18 / 90,032 | 287,235.25 | 474,473 | 988.485 | 98.8485% |
| Event-storage reference, repeat | 90.081 s | 18 / 90,024 | 287,233.03 | 471,092 | 981.442 | 98.1442% |
| Fresh identical reference | 91.237 s | 19 / 95,028 | 287,086.27 | 474,413 | 988.360 | 98.8360% |
| Sine table, first | 90.228 s | 18 / 90,022 | 286,322.83 | 453,158 | 944.079 | 94.4079% |
| Sine table, repeat | 90.174 s | 18 / 90,029 | 286,318.49 | 445,825 | 928.802 | 92.8802% |

**Retain the byte-identical table in ITCM, with the kernel in QSPI.** Mean
callback cost falls 0.318% / 0.318% (1.90 / 1.91 µs) versus the paired earlier
reference, and 0.266% / 0.267% (1.59 / 1.60 µs) versus the fresh control. This
repeatable whole-image gain justifies the 2,056-byte ITCM allocation. Peaks are
lower in these screens but remain above the continuation threshold; they do
not prove worst-case margin or erase the earlier deadline breaches.

Both functional screens pass with 135 MIDI bursts and one Pattern file cycle
each, zero sampled stream underruns/console drops and final zero USB-drop/ISR-log
counters. Evidence: `logs/stereo-0-ladder-20260928-{070057,070322}.{log,json}` and
`logs/sine-table-state.json`, alongside the image/ELF/table evidence above.
Capacity/soak/runtime memory, physical MIDI/listening and HV-042 active USB
import remain open. No custom sine approximation or phase/rate change is used.

## 2026-09-28 — Exact mixer mute-ramp preparation

TrackMixer is callback-owned. Its ramp step is derived only from sample rate
and nonzero block frame count. The candidate caches the exact original divide,
invalidates the key in SetSampleRate/Reset, and recomputes on block-size change.
Scene interpolation, mute targets/clamping, zero-frame no-op, default rate and
rate fallback remain unchanged. No new cross-domain handoff is introduced.

A reciprocal multiply was deliberately not substituted: float32 at 48 kHz and
48 frames gives a slightly different step, changing descending-ramp exact-zero
arrival from block 6 to block 5. The new test compares every gain value and Settled
result against the original arithmetic across eight rates, repeated/changing/
zero blocks, rate changes, mute toggles and Reset. All 28 mixer tests pass.
The cache grows the mixer from 524 to 532 bytes; it is ordinary initialized AXI
storage, not NOLOAD DTCM. First use is keyed by zero cached frames and positive
Tick sizes. All three Daisy builds fit and preserve trigger-batch inlining.

The measured candidate is `93f7d4a` plus only the mixer cache and its host test.
Earlier `mixer-ramp` images included the rejected sine-code relocation and were
not flashed; `mixer-ramp-table` includes the accepted sine-table placement.
Normal/detail-OFF/detail-ON ITCM is 56,880 / 57,000 / 57,016 bytes; AXI is
515,040 / 516,104 / 520,520. The object grows eight bytes; normal AXI grows
32 bytes including layout/alignment, while both profiling AXI totals are
unchanged. Static DTCM remains 62,208. Normal QSPI load is 389,120 bytes.

Image SHA256 identities (frontend unchanged):

- Detail OFF: `51acd8b3ba3d9c02023be4af99924aef0d7784bd427094fefd556c11e641185f`.
- Detail ON: `b02bd1882964334bee3443cad969192644961bdf39571d24b331e3152c2a7d07`.
- Normal: `dee7fd77a7aed8111d2cac828de9db35623c332809eab1e29864bb7d827fd96d`.

Matched detail-OFF combined workload, active USB import excluded:

| Image / run | Duration | Windows / blocks | Mean callback cycles | Peak cycles | Peak µs | Deadline |
|---|---:|---:|---:|---:|---:|---:|
| Sine-table reference, first | 90.228 s | 18 / 90,022 | 286,322.83 | 453,158 | 944.079 | 94.4079% |
| Sine-table reference, repeat | 90.174 s | 18 / 90,029 | 286,318.49 | 445,825 | 928.802 | 92.8802% |
| Mixer cache, first | 90.347 s | 18 / 90,022 | 285,664.15 | 453,107 | 943.973 | 94.3973% |
| Mixer cache, repeat | 90.161 s | 18 / 90,026 | 285,628.37 | 468,943 | 976.965 | 97.6965% |

**Retain the exact step cache.** Mean callback cost falls 0.230% / 0.241%
(1.37 / 1.44 µs) in the paired screens. This is a whole-image gain: it does not
isolate the single division from instruction/layout effects. Peak variation,
including the higher repeat peak, gives no worst-case guarantee. No ramp
arithmetic or audible transition timing is intentionally changed.

Both screens pass with 135 MIDI bursts and one Pattern file cycle each, zero
sampled stream underruns/console drops and final zero USB-drop/ISR-log counters.
Evidence: `logs/stereo-0-ladder-20260928-{071328,071553}.{log,json}`,
`logs/mixer-ramp-table-state.json`, all three images/build logs/symbol tables,
and the 28 shared mixer tests. Capacity/soak/runtime memory, physical mute/Scene
listening and HV-042 active import remain open.

## 2026-09-28 — Contiguous recorder copies

Capture remains a single callback producer and foreground consumer over
caller-owned interleaved q15 buffers. No DMA touches these buffers. The candidate
scans for the first threshold crossing, writes the preceding preroll in at most
two contiguous runs, and captures the crossing frame exactly once. Preroll writes
that would be overwritten within the same block are skipped; the history is not
published until Start freezes it. Capturing copies runs bounded by the available
input, acquired ring capacity, wrap boundary and remaining recording length.
Each release store publishes a fully copied prefix. Limit stops take precedence
at the configured length; overflow preserves the existing contiguous prefix.
No heap, new persistent storage or wire-format change is introduced.

Ten recorder tests pass, including 480 block-versus-single-frame partition
configurations spanning mono/stereo, threshold/manual start, preroll overwrite,
ring wrapping, limit/overflow, output identity and canaries. A concurrent stereo
producer publishes 32-frame runs while the consumer drains seven frames at a
time; the existing single-frame publication test remains. All three firmware
builds fit; the sequencer batch remains within its concrete ITCM driver.

The combined workload exercises internal-mix capture. Any timing conclusion here
applies to that whole-image workload; armed-preroll-specific timing and physical
onset/listening/long-recording acceptance remain separate.

The measured source is `5a9f698` plus recorder batching (built while the mixer
commit was pending; JSON records `93f7d4a+recorder-batch-mixer`). The disabled-CV
guard is excluded. Normal/detail-OFF/detail-ON ITCM remains 56,880 / 57,000 /
57,016 bytes; AXI remains 515,040 / 516,104 / 520,520; static DTCM remains
62,208. Normal QSPI load grows 224 bytes to 389,344.

Image SHA256 identities (frontend unchanged):

- Detail OFF: `5e67c1c36b95eef91f8233ee7763aca0437843fd5ef0ad4bb840f21590092f54`.
- Detail ON: `c1f0ba2417713569be84cbf212d1917cf16740106a3e321dd6a01c4ca452900c`.
- Normal: `424e2386aa906fa79ae4620725fa7f7aa91daae91f8d6b16672dc2a7b4912a74`.

Matched detail-OFF combined workload, active USB import excluded. Recording
reaches its configured 20-second maximum early in each 90-second screen; the
mean includes both capturing and stopped periods, not continuous 90-second
capture. The first candidate screen sends 137 MIDI bursts; the other three send
135. Each completes one Pattern file cycle.

| Image / run | Duration | Windows / blocks | Mean callback cycles | Peak cycles | Peak µs | Deadline |
|---|---:|---:|---:|---:|---:|---:|
| Mixer reference, first | 90.347 s | 18 / 90,022 | 285,664.15 | 453,107 | 943.973 | 94.3973% |
| Mixer reference, repeat | 90.161 s | 18 / 90,026 | 285,628.37 | 468,943 | 976.965 | 97.6965% |
| Recorder runs, first | 90.798 s | 18 / 90,206 | 284,526.92 | 459,665 | 957.635 | 95.7635% |
| Recorder runs, repeat | 90.126 s | 18 / 90,019 | 284,530.63 | 453,946 | 945.721 | 94.5721% |

**Retain contiguous recorder copies.** Mean callback cost falls 0.398% / 0.384%
(2.37 / 2.29 µs) across the paired complete screens. This does not establish
isolated capture-kernel cost or armed-preroll timing. No extra RAM/ITCM budget
is required, and the host partition/publication tests preserve PCM semantics.

Both screens capture 960,000 frames with zero capture errors and nonzero peaks
8,914 / 8,836; sampled stream underruns/console drops and final USB-drop/ISR-log
counters are zero. Evidence: `logs/stereo-0-ladder-20260928-{072032,072256}.{log,json}`,
`logs/recorder-batch-mixer-state.json`, the candidate patch, three builds/images/
symbol tables, normal ELF disassembly and ten recorder tests. These checks do
not verify physical input chronology, listening, save/reload or long recording;
HV-030, capacity/soak/runtime memory and HV-042 active import remain open.

## 2026-09-28 — Disabled analog-CV mailbox work

The candidate guards the paraphonic parameter and CV-test mailbox consumers
with the existing analog-CV feature flag. Their sole callback consumers are
already inside the analog control branch. Digital Track sound edits use the
independent live-parameter handoff. Foreground publication remains bounded:
the triple-buffer mailbox can replace its middle slot indefinitely without a
consumer. The flag is compile-time only; enabled builds retain the same control
consumption order, and initialization is unchanged.

Thirteen existing mailbox/envelope tests pass. All three standard firmware
builds fit, plus a separate normal build with WAVEX_ANALOG_CV_ENABLED=1. The
enabled flags and linked callback were inspected; that image was not flashed.
Default disabled normal/detail-OFF/detail-ON ITCM is 56,512 / 56,640 / 56,672
bytes and static DTCM is 62,192, 16 bytes below the preceding reference. AXI
remains 515,040 / 516,104 / 520,520. Normal QSPI load is 388,952 bytes.

Image SHA256 identities (frontend unchanged):

- Detail OFF: `ae37de9880da686d4a4f0f712afac6d35ba2c28742873dff0fb2eb2612147425`.
- Detail ON: `908d6e0600753d97074cf2741178fc2006af351fec034f2f2ae35179ad0f30e8`.
- Normal: `8f3458b4b3f4330777a05e881c93cb6d6e9b26a11b48f6d35e548046f6b99a32`.

The measured source is `6b8c3f9` plus only the two-line compile guard; the
recorder commit was pending at build/start, so JSON records
`5a9f698+cv-idle-recorder`. The SVF preparation candidate is excluded.

Matched detail-OFF combined workload, active USB import excluded:

| Image / run | Duration | Windows / blocks | Mean callback cycles | Peak cycles | Peak µs | Deadline |
|---|---:|---:|---:|---:|---:|---:|
| Recorder reference, first | 90.798 s | 18 / 90,206 | 284,526.92 | 459,665 | 957.635 | 95.7635% |
| Recorder reference, repeat | 90.126 s | 18 / 90,019 | 284,530.63 | 453,946 | 945.721 | 94.5721% |
| CV guard, first | 90.097 s | 18 / 90,034 | 286,423.36 | 483,102 | 1,006.462 | 100.6462% |
| CV guard, repeat | 90.406 s | 18 / 90,026 | 286,316.96 | 465,145 | 969.052 | 96.9052% |

**Reject this guard variant and restore the existing callback path.** Mean
cost rises 0.667% / 0.628% (3.95 / 3.72 µs) despite reducing code and static
DTCM. This is a whole-image regression, not evidence that mailbox reads are
intrinsically faster than omitting them. Instruction/data layout or fetch effects
remain possible causes; this experiment does not isolate them. The first run
also exceeds the callback deadline. No speed or capacity acceptance follows from
removing source-level work or from zero stream-underrun counters.

Both screens pass their functional checks with 135 MIDI bursts and one Pattern
file cycle each, zero sampled stream underruns/console drops and final zero
USB-drop/ISR-log counters. The earlier first reference had 137 bursts as recorded
above. Evidence: `logs/stereo-0-ladder-20260928-{072807,073031}.{log,json}`,
`logs/cv-idle-recorder-state.json`, candidate patch, all three standard builds,
the separate enabled compile, ELF/symbol evidence and thirteen host tests.
No production code change is retained. Capacity/soak/runtime memory, physical
analog-CV checks and HV-042 active import remain open.

## 2026-09-28 — Inactive SVF stage and ladder retune experiments

The accepted linked VoiceFilter::Retune already eliminates the first redundant
ladder UpdateLoop across SetFreq followed by SetRes. Its ladder branch contains
three explicit divisions: normalized frequency, the integrator coefficient and the final
feedback-loop reciprocal. There is no extra loop reciprocal to remove. Evidence:
`logs/ladder-retune-existing-elision.txt`, from the accepted recorder ELF; Retune
is 660 bytes in normal/detail-OFF/detail-ON images. No ladder source refactor or
new performance gain is claimed for this existing compiler optimization.

Two SVF variants were built over `bf9d820`, with DTCM relocation excluded:

1. **Refresh on selection:** skip second-stage coefficients in 12 dB mode;
   call UpdateCoeffs when selecting 24 dB. This preserves state but repeats
   first-stage tuning, including TanPi, on the transition. VoiceFilter applies
   configuration to both objects, so this can also affect the ladder workload.
2. **Cache tuning:** retain the derived g value and refresh only b1..b3 when
   selecting 24 dB. Every valid cutoff/sample-rate update refreshes g; boundary
   states bypass the second stage until valid tuning returns. This avoids the
   extra first-stage calculation at a cost of 64 bytes across the voices.

Both preserve the second-stage reset policy and first-stage integrator history.
Forty-two filter tests pass, including an experimental exact-output test against
an explicitly refreshed filter across rates, modes, boundary/valid tuning and
slope changes. The added test is archived with the candidate patches, not retained
on its own. All three firmware builds fit and sample kernels remain inlined.

| Image | ITCM normal / detail OFF / detail ON | Static DTCM | Normal QSPI load |
|---|---:|---:|---:|
| Recorder reference | 56,880 / 57,000 / 57,016 | 62,208 | 389,344 |
| Refresh on selection | 58,112 / 58,232 / 58,232 | 62,208 | 390,896 |
| Cache tuning | 57,192 / 57,312 / 57,320 | 62,272 | 389,752 |

AXI is unchanged at 515,040 / 516,104 / 520,520 bytes. Earlier `svf-stage-cv`
images included the rejected CV guard and were never flashed. Measured
`svf-stage-recorder` and `svf-stage-cached` exclude that guard and the separate
DTCM placement candidate.

Image SHA256 identities (frontend unchanged):

| Image | Detail OFF | Normal | Detail ON |
|---|---|---|---|
| Recorder reference | `5e67c1c36b95eef91f8233ee7763aca0437843fd5ef0ad4bb840f21590092f54` | `424e2386aa906fa79ae4620725fa7f7aa91daae91f8d6b16672dc2a7b4912a74` | `c1f0ba2417713569be84cbf212d1917cf16740106a3e321dd6a01c4ca452900c` |
| Refresh on selection | `1946bc1ef137ab5d2b63cc0f7ccdf6ad02679ffa8358799cf3df5ce04c5823a8` | `744c512e4fbaa55b9d53ab4a6f3ccc947c83e52d0cc3ada3ff76df22e7075e2c` | `5ad7967d010c9c3602f631fe09aea34b4aa6b38f557df249dde5da65a1ffd7e9` |
| Cache tuning | `b2731704b2964387a75d14e7af5d2d2dad47e0175185f7b77298044d1d9dbac4` | `84f061df649d5d58c28947a53d6184c072ae95ee022d78e0855b033231a2dc29` | `9f6aa59fd77c0c018c93f6b0acadcc79fa113142713dc282542bdc7641540977` |

Matched detail-OFF combined workloads, active USB import excluded. The SVF
reference changes only the existing topology option from the ladder workload.
Recording reaches its 20-second limit early in each approximately 90-second
screen; these are whole-workload means, not isolated filter-kernel costs.

| Workload / image / run | Duration | Windows / blocks | Mean cycles | Peak cycles | Peak µs | Deadline |
|---|---:|---:|---:|---:|---:|---:|
| SVF reference, first | 91.215 s | 18 / 90,031 | 268,119.01 | 407,179 | 848.290 | 84.8290% |
| SVF reference, repeat | 90.282 s | 18 / 90,032 | 268,120.70 | 433,287 | 902.681 | 90.2681% |
| SVF refresh, first | 90.403 s | 18 / 90,027 | 267,015.41 | 466,006 | 970.846 | 97.0846% |
| SVF refresh, repeat | 90.196 s | 18 / 90,032 | 267,069.64 | 443,923 | 924.840 | 92.4840% |
| SVF cached, first | 90.159 s | 18 / 90,033 | 269,346.00 | 460,333 | 959.027 | 95.9027% |
| SVF cached, repeat | 90.138 s | 18 / 90,035 | 269,338.85 | 430,787 | 897.473 | 89.7473% |
| Ladder reference, first | 90.798 s | 18 / 90,206 | 284,526.92 | 459,665 | 957.635 | 95.7635% |
| Ladder reference, repeat | 90.126 s | 18 / 90,019 | 284,530.63 | 453,946 | 945.721 | 94.5721% |
| Ladder refresh, first | 90.364 s | 18 / 90,024 | 283,474.79 | 478,718 | 997.329 | 99.7329% |
| Ladder refresh, repeat | 90.170 s | 18 / 90,030 | 283,390.13 | 477,127 | 994.015 | 99.4015% |

**Reject both SVF variants; retain the original filter.** The first reduces
means 0.39–0.41% on SVF and 0.37–0.40% on ladder, but costs about 1.2 KiB ITCM
and raises all paired run peaks. Across the 36 SVF reporting windows, the number
whose maximum exceeds 90% grows from 1 to 6; window-maximum p90 grows from
406,763.5 to 440,963 cycles. These are statistics of five-second window maxima,
not per-callback percentiles or proof of a specific stall. This trade does not
establish improved headroom. Extra transition tuning is a concrete added cost;
layout/fetch effects and IRQ overlap are not isolated here.

The cached variant removes that redundant transition calculation and reduces
code growth, but regresses SVF means 0.458% / 0.454% (2.56 / 2.54 µs) and uses
64 extra DTCM bytes. It is rejected on its primary workload; no additional ladder
screen is needed once its primary workload already regresses.
No coefficient algorithm, voice layout or test-only residue is retained.

All six candidate screens pass their functional checks with 135 MIDI bursts,
one Pattern file cycle and 960,000 captured frames each, zero capture errors,
zero sampled stream underruns/console drops and final zero USB-drop/ISR-log
counters. The first reference in each topology uses 137 bursts; the other
references use 135. Evidence:

- SVF reference: `logs/stereo-0-svf-20260928-{073528,073753}.{log,json}` and
  `logs/svf-reference-state.json`.
- First variant: `logs/stereo-0-svf-20260928-{074221,074446}.{log,json}` and
  `logs/stereo-0-ladder-20260928-{074743,075008}.{log,json}`, with
  `logs/svf-stage-recorder-state.json` / `logs/svf-stage-ladder-state.json`.
- Cached variant: `logs/stereo-0-svf-20260928-{075439,075703}.{log,json}` and
  `logs/svf-stage-cached-state.json`.
- `logs/svf-stage-window-peaks.json`, candidate patches, all three builds/images/
  symbols, linked disassembly and 42-test outputs for both variants.

Capacity/soak/runtime memory, filter listening/response acceptance and HV-042
active import remain open. The higher observed peaks are preserved despite zero
stream-underrun counters. A fresh accepted ladder control precedes the next
DTCM experiment; no conclusion here requires that later control to pass.

## 2026-09-28 — callback-private mixer state in DTCM

Trial base: accepted recorder batching `6b8c3f9`; intervening commits only record
rejected CV/SVF experiments. The original filters and analog mailbox path are
present. Move only `TrackMixer` (532 bytes), `MasterGain` (20) and
`MixMeterWindow` (72) from cacheable AXI into static DTCM. Their 624 bytes are
CPU-only and callback-owned after initialization; no DMA buffer or foreground
mailbox moves. Render scratch is already eliminated by `f7cdb05`.

`InitDtcmBss` precedes `InitDSP`/`AudioEngine::Init`. Existing `Reset`,
`SetSampleRate` and `Init` calls establish every live field before audio starts.
Scene arrays are unread while the reset scene-frame count is zero; recall fills
all of them before activating a transition. This does not rely on C++ defaults
surviving NOLOAD clearing. Host mixer/master/meter tests: 43 pass.

| Build | ITCM | Static DTCM | AXI | QSPI load |
|---|---:|---:|---:|---:|
| Normal | 56,880 | 62,832 | 514,400 | 388,716 |
| Detail OFF | 57,000 | 62,832 | 515,464 | 391,616 |
| Detail ON | 57,016 | 62,832 | 519,496 | 394,920 |

Static DTCM grows 624 bytes, leaving 2,704 below the 64 KiB project cap that
reserves the remaining physical DTCM for stacks. AXI falls 640/640/1,024 bytes
including alignment; ITCM is unchanged. These are link budgets, not a runtime
stack-watermark result. Linked addresses of meter/master/mixer are respectively
`0x2000cb08`, `0x2000cb50`, `0x2000cb64`.

Candidate image SHA256 (`hot-dtcm-recorder`; frontend unchanged):

- Detail OFF: `0777adcc7930c5344e139a8d7ebb1280096905a3772c149bbe5b343ec5aae0d1`.
- Normal: `09ec53f784764c4bb9f19b48dedf27a5fbe1a32c99708945b01bc63129fa6f28`.
- Detail ON: `f5d5fb69ac1ee60392b4f42baf96f12f1c8647ebe95fbb7acb206aa60756526c`.

Preliminary `hot-dtcm-svf`/`hot-dtcm-cached` builds included rejected filter
experiments and were not flashed. All measured candidate images contain only
this placement change over the recorder baseline.

Fresh matched detail-OFF ladder references use the accepted recorder image
`5e67c1c36b95eef91f8233ee7763aca0437843fd5ef0ad4bb840f21590092f54`.
The existing combined workload includes internal capture (its 20-second limit),
MIDI bursts/expression, Mono fallback, modulation, locks, arp, stream and Pattern
file activity. Active USB import is excluded. Meter subscriptions occur during
navigation; this is not a continuous-meter workload.

| Image / run | Duration | Windows / blocks | Mean cycles | Peak cycles | Peak µs | Deadline |
|---|---:|---:|---:|---:|---:|---:|
| Reference first | 90.179 s | 18 / 90,031 | 284,704.60 | 469,575 | 978.281 | 97.8281% |
| Reference repeat | 90.284 s | 18 / 90,026 | 284,599.23 | 483,584 | 1,007.467 | 100.7467% |

| Combined first | 90.549 s | 19 / 95,055 | 285,417.68 | 474,153 | 987.819 | 98.7819% |
| Combined repeat | 90.057 s | 18 / 90,301 | 285,591.61 | 461,706 | 961.888 | 96.1887% |

**Reject combined placement.** Means regress 0.250% / 0.349% (1.49 / 2.07 µs).
One peak rises and one falls; two short screens do not establish tail-latency
improvement. Both pass their functional checks with 135 MIDI bursts, one Pattern
file cycle, 960,000 captured frames and zero capture errors. Sampled stream
underruns/console drops and final USB-drop/ISR-log counters remain zero.
The two fresh reference means are within 0.03–0.06% of the earlier recorder
measurements; the paired candidate regressions are larger. Layout and fetch
changes remain confounded; these numbers do not prove DTCM loads are slower.

Candidate evidence: `logs/stereo-0-ladder-20260928-{081112,081338}.{log,json}`,
`logs/hot-dtcm-recorder-state.json` and `logs/hot-dtcm-candidate.patch`.
The 19-window first capture includes reporting windows straddling the measured
interval, as with the existing five-second profiler; counts are shown explicitly.

### Master gain alone

Separate the 20-byte per-sample master ramp from the mixer/meter placement.
All three builds fit: static DTCM 62,232 (+24 with alignment), AXI
515,008 / 516,072 / 520,520, ITCM unchanged at 56,880 / 57,000 / 57,016,
and QSPI load 389,320 / 392,216 / 395,520 bytes. The same explicit Init proof
and host tests apply; mixer and meter remain in AXI.

- Detail OFF: `d89b164da37d7046b53c5a8ed96bc09518f4fd154f93d8e59de866213f36bac6`.
- Normal: `3455dfb8b1b491df1b472db1a286e29153e07786c4053916bf39802c50a40d46`.
- Detail ON: `10396bfd8341b911b07d04ba18f70fdf9bb3180ad6b0e876f2cc3eb93ae68130`.

| Image / run | Duration | Windows / blocks | Mean cycles | Peak cycles | Peak µs | Deadline |
|---|---:|---:|---:|---:|---:|---:|
| Master only first | 90.481 s | 18 / 90,024 | 284,711.65 | 446,019 | 929.206 | 92.9206% |
| Master only repeat | 90.248 s | 18 / 90,025 | 284,737.23 | 472,090 | 983.521 | 98.3521% |

**Do not retain master-only placement.** Means are effectively flat
(+0.0025% / +0.0485%, 0.015 / 0.288 µs), with no demonstrated repeated mean
benefit. Both observed peaks are below the fresh reference peaks, but the repeat
still approaches the deadline; this small sample does not establish a reliable
tail improvement worth spending DTCM headroom. No claim is made that AXI is
intrinsically faster. The original three object placements are restored.

Both screens pass with 135 MIDI bursts, one Pattern file cycle and 960,000
captured frames each. Capture errors, sampled stream underruns/console drops
and final USB-drop/ISR-log counters are zero. Evidence:
`logs/stereo-0-ladder-20260928-{081757,082022}.{log,json}`,
`logs/master-dtcm-recorder-state.json`, the three `master-dtcm-recorder` builds,
images/symbols/disassembly and `logs/master-dtcm-candidate.patch`.
No continuous-meter, listening, runtime memory, capacity/soak or active-import
acceptance is claimed. A future placement retry needs a workload isolating the
state accesses or a measured runtime-memory need; do not repeat this trial on
the assumption that DTCM placement alone guarantees a win.

Reference evidence: `logs/stereo-0-ladder-20260928-{080403,080628}.{log,json}`
and `logs/pre-dtcm-reference-state.json`. Candidate builds, symbols, disassembly
and focused test logs use `logs/hot-dtcm-*`. The reference deadline breach is
preserved; zero stream-underrun counters do not pass the capacity gate.

## 2026-09-28 — one modulation table view per Track per callback

Trial base: accepted recorder code `6b8c3f9`, with rejected DTCM trials recorded
in `63c4619`. Original AXI state, filters and CV callback work are present.
`ModSlotBlockView` is local to `drain_sequencer`, borrowing the existing provider
and caching at most sixteen table pointers, including null results. A seen mask
makes invalid/unread slots safe without clearing the pointer array. It dies only
after the last render slice; no view escapes into a voice or foreground state.

SfzLoader's main loop publishes complete tables. Only the callback consumes them
into `s_mod_active`; Reset initializes the arrays before audio starts. Foreground
cannot publish during this ISR. Each Track's first use consumes its latest table,
and later voices/slices reuse the same stable pointer until the next callback.
LFOs, envelopes, matrix destinations and LFO-rate feedback still advance/evaluate
on every slice. Preview and invalid Tracks retain their null-slot behavior.

109 voice-manager tests pass, including new provider-count/null/invalid cases,
fresh-block publication acquisition, and exact rendered output and LFO phases
against uncached evaluation over three slices and two voices sharing a Track.
The provider is called once rather than six times in the latter case.

The named 66-byte resolver actually links into ITCM. Normal sequencer stack
reservation grows from 1,036 to 1,116 bytes (+80); both images retain twelve
sequencer `memset` calls, so the pointer array introduces no clearing pass.

| Build | ITCM | Static DTCM | AXI | QSPI load |
|---|---:|---:|---:|---:|
| Normal | 56,952 | 62,208 | 515,040 | 389,408 |
| Detail OFF | 57,072 | 62,208 | 516,104 | 392,368 |
| Detail ON | 57,096 | 62,208 | 520,520 | 395,608 |

ITCM grows 72/72/80 bytes, with no static RAM growth. Startup calls cannot reach
the callback-local resolver before the existing ITCM copy. These link results
do not establish runtime stack capacity.

Candidate image SHA256 (`mod-slot-view`; frontend unchanged):

- Detail OFF: `f6e9ee98315b95a994a519cc6cd17cf69d59f8123dadc8387741d5fd0025cad3`.
- Normal: `4352d68e2f74110b2480a7c7bd36c08afbd57628bb3447b60ce029dc2ddfcd32`.
- Detail ON: `d8a7b7bffbb468ecb72dfe139fca752116e8ee8ef0bc570043f853c4a89bd9bc`.

Compare the matched combined ladder detail-OFF workload against the recent
accepted recorder reference (`5e67c1c36b95eef91f8233ee7763aca0437843fd5ef0ad4bb840f21590092f54`),
including stream/file work, MIDI bursts/expression, Mono fallback, modulation,
locks, arp and internal capture up to its 20-second limit. USB import is excluded.

| Image / run | Duration | Windows / blocks | Mean cycles | Peak cycles | Peak µs | Deadline |
|---|---:|---:|---:|---:|---:|---:|
| Reference first | 90.179 s | 18 / 90,031 | 284,704.60 | 469,575 | 978.281 | 97.8281% |
| Reference repeat | 90.284 s | 18 / 90,026 | 284,599.23 | 483,584 | 1,007.467 | 100.7467% |
| Generic view first | 91.199 s | 18 / 90,026 | 285,918.54 | 426,796 | 889.158 | 88.9158% |
| Generic view repeat | 90.220 s | 18 / 90,026 | 285,930.58 | 469,242 | 977.587 | 97.7588% |

The generic provider variant increases means 0.426% / 0.468% (2.53 / 2.77 µs).
Its first peak falls substantially, but the repeat approaches the deadline;
these short screens do not prove reliable tail improvement. The cache adds an
extra indirect provider call on each Track's first use. Test a concrete resolver
that can directly call the known SfzLoader provider before choosing an outcome.

Both screens pass: first/repeat use 137/135 MIDI bursts, one Pattern file cycle,
960,000 captured frames, zero capture errors, zero sampled stream underruns/
console drops and zero final USB-drop/ISR-log counters. Evidence:
`logs/stereo-0-ladder-20260928-{082725,082951}.{log,json}`,
`logs/mod-slot-view-state.json`, three builds/symbols/images/disassembly,
109-test output and `logs/mod-slot-view-candidate.patch`.

### Concrete provider variant

Keep only the bounded pointer array and seen mask in the view. Its always-inline
lookup accepts a provider at the call site; the engine's named ITCM resolver
supplies a known provider, allowing a direct SfzLoader call on a miss. Tests use
the same lookup with a fixture provider. A user-provided constructor initializes
only the seen mask, deliberately leaving unread pointer entries uninitialized.
No template/lambda placement assumptions are needed.

The 56-byte named resolver links into ITCM and directly branches through the
SfzLoader veneer on a miss; no nested indirect call or separate acquisition
wrapper remains. Normal sequencer stack reservation is 1,108 bytes (+72 over
reference, eight fewer than the generic variant). Static RAM is unchanged.

| Build | ITCM | Static DTCM | AXI | QSPI load |
|---|---:|---:|---:|---:|
| Normal | 56,944 | 62,208 | 515,040 | 389,400 |
| Detail OFF | 57,064 | 62,208 | 516,104 | 392,296 |
| Detail ON | 57,072 | 62,208 | 520,520 | 395,600 |

Candidate image SHA256 (`mod-slot-direct`):

- Detail OFF: `0c6a63a96780177dede136d2282779b3f59607e8e0d00e32898ad60c335c10d6`.
- Normal: `9bb8b9cdc197cb2d49cb163fa8ef181400d4fef760619fa4953aabf2c46728dd`.
- Detail ON: `8e6ba7f74e7d4f9089f2b0ba1294a4bd95a34bc61ba611c57fe6ca68032feb4e`.

| Image / run | Duration | Windows / blocks | Mean cycles | Peak cycles | Peak µs | Deadline |
|---|---:|---:|---:|---:|---:|---:|
| Concrete first | 90.500 s | 18 / 90,028 | 287,075.44 | 432,954 | 901.987 | 90.1988% |
| Concrete repeat | 90.196 s | 18 / 90,067 | 287,089.08 | 465,457 | 969.702 | 96.9702% |

**Reject both views; keep existing per-voice/slice resolution.** Concrete-provider
means regress 0.833% / 0.875% (4.94 / 5.19 µs), despite eliminating the extra
indirect call. The repeat peak is still near 97%; the lower observed peaks do not
establish a dependable tail improvement. Neither variant demonstrates a mean
benefit on the combined workload, and both spend callback stack/ITCM. Their
correctness tests establish semantic safety, not performance suitability.

Cache bookkeeping and linked instruction/data layout remain possible costs;
these measurements do not isolate their shares. This eight-Mono workload often
has one voice per Track, so a per-Track cache can miss without avoiding another
lookup in that block. No gain is claimed for a denser layered workload that was
not measured. A future retry needs attribution or a different prepared-data
shape, rather than assuming fewer provider calls make the whole image faster.

Both concrete screens pass with 135 MIDI bursts, one Pattern file cycle,
960,000 captured frames and zero capture errors. Sampled stream underruns/
console drops and final USB-drop/ISR-log counters are zero. Evidence:
`logs/stereo-0-ladder-20260928-{083607,083832}.{log,json}`,
`logs/mod-slot-direct-state.json`, three builds/symbols/images/disassembly,
109-test output and `logs/mod-slot-direct-candidate.patch`. Candidate source and
its three experimental tests are restored together; accepted static memory and
code placement are unchanged. The reference's **100.7467%** deadline breach and
all capacity/soak, runtime-memory, listening and active-import gates remain open.

## 2026-09-28 — CPU telemetry from the existing DWT interval

Trial base: accepted recorder code `6b8c3f9`; intervening experiments through
`ea0d30a` did not retain source changes. Replace libDaisy's duplicate TIM2 timer
pair with callback-owned `CpuLoadStats` over the already-computed unsigned DWT
delta. Keep the original 1 Hz smoothing expression, first-cycle initialization,
NaNs after reset, and lifetime min/max without clamping overload values.
`SystemCoreClock`, not TIM2 frequency, establishes the duration-to-load scale.
No extra timer, logging, allocation, submodule change or foreground read of
callback-owned state is introduced. Existing telemetry snapshots and APIs remain.

Explicit Init establishes every field after DTCM clearing; DWT initialization
already runs unconditionally before audio, including normal profiling-OFF builds.
Four host tests cover first/zero/overload values, the analytic smoothing response,
min/max, reset/timebase changes and initialization over poisoned storage.

**Measurement boundary:** inner DWT/CPU telemetry now ends before statistics
update; previously inner DWT included the old meter update. The outer
`audio_callback` zone still includes statistics, telemetry publication and the
epilogue. Compare that outer zone for this experiment; a shorter inner interval
alone is not a performance gain. CPU telemetry still omits pre-callback dispatch.

Normal disassembly confirms two `GetCycles` calls and zero `GetTick` calls in
Callback, versus two of each before. The 24-byte accumulator replaces a 28-byte
meter; static DTCM falls eight bytes including alignment. All three builds fit.

| Build | ITCM | Static DTCM | AXI | QSPI load |
|---|---:|---:|---:|---:|
| Normal | 56,856 | 62,200 | 515,040 | 389,288 |
| Detail OFF | 56,984 | 62,200 | 516,104 | 392,248 |
| Detail ON | 57,056 | 62,200 | 520,520 | 395,544 |

Candidate SHA256 (`cpu-load-dwt`; frontend unchanged):

- Detail OFF: `0e110c8f8f5ab88289b14f9501b323798741bf48a00e078c0933a92f4b2cc9f6`.
- Normal: `eebbeceb32d7c50a96134c4e4013f5ffba0cdc791b9c251889010e00d8f965ec`.
- Detail ON: `3ff3a80cdcf9b807df56524a4e48524fc8063b04863ce84eacee2e0cbd5f7fea`.

Fresh detail-OFF controls use the accepted recorder image
`5e67c1c36b95eef91f8233ee7763aca0437843fd5ef0ad4bb840f21590092f54` and the same
combined ladder/MIDI/Mono/modulation/locks/arp/stream/file workload, with internal
capture up to its 20-second limit. Active USB import is excluded.

| Image / run | Duration | Windows / blocks | Mean cycles | Peak cycles | Peak µs | Deadline |
|---|---:|---:|---:|---:|---:|---:|
| Reference first | 90.127 s | 18 / 90,024 | 284,740.63 | 448,726 | 934.846 | 93.4846% |
| Reference repeat | 90.365 s | 18 / 90,024 | 284,739.65 | 425,807 | 887.098 | 88.7098% |
| Candidate first | 90.413 s | 18 / 90,027 | 284,625.57 | 460,731 | 959.856 | 95.9856% |
| Candidate repeat | 90.342 s | 18 / 90,026 | 284,692.41 | 472,232 | 983.817 | 98.3817% |

**Retain single-counter accounting; timing is essentially flat.** Means are
0.040% / 0.017% lower (0.240 / 0.098 µs), too small to claim an established
headroom gain. Both candidate peaks exceed the fresh paired controls, while
remaining below the earlier identical reference's deadline breach. These short
runs do not establish an improved or worsened tail distribution. Retention is
for removing redundant clock reads/timebases and eight aligned bytes of DTCM,
with the existing telemetry behavior and explicit interval boundary preserved.

Both candidate and fresh reference pairs pass their functional checks: each
uses 135 MIDI bursts, one Pattern file cycle, 960,000 captured frames and zero
capture errors. Sampled stream underruns/console drops and final USB-drop/
ISR-log counters are zero. Candidate evidence:
`logs/stereo-0-ladder-20260928-{085025,085251}.{log,json}`,
`logs/cpu-load-dwt-state.json`, all three builds/images/symbols/disassembly,
four-test output and `logs/cpu-load-dwt-candidate.patch`.
Full capacity/soak, runtime-memory, physical/listening and active USB import
acceptance remain open. Lower inner telemetry cycles cannot close those gates.

Reference evidence: `logs/stereo-0-ladder-20260928-{084355,084620}.{log,json}`
and `logs/pre-cpu-reference-state.json`. Its means differ by less than one cycle;
both are within 0.08% of the earlier accepted recorder measurements. Its lower
short-run peaks do not erase the earlier **100.7467%** reference breach.

## 2026-09-28 — original powf logarithm table in ITCM

Trial base: `207f1b5`, including retained single-counter CPU telemetry. Select
only `libm_a-sf_pow_log2_data.o(.rodata)` ahead of the generic QSPI section.
`powf` code remains in QSPI; existing shared exponential and CMSIS sine tables
remain in ITCM. No approximation, table generation or lock-mapping change.

The pinned toolchain member contains one 296-byte, eight-byte-aligned table.
All three linked images put `__powf_log2_data` in ITCM at aligned addresses
`0xde18` / `0xde98` / `0xdee0`, with every byte matching the original archive
section (SHA256 `7ec533a8fb322fe9e82ad2eb0bba7d53003e78359d51b55c94bcc2f66facc2fd`).
The 840-byte `powf` implementation remains at QSPI addresses.

Startup audit, repeated against all three linked images: 22 init-array entries
plus early-main/reset helper roots reach 183 functions; no `powf`, `tanf`,
`expf` or `exp2f` use occurs before `InitItcm`. The preinit array is empty and
`_init` does no work. The only indirect external branch in that transitive set,
`register_tm_clones`, has equal begin/end addresses and a zero weak target, so
is not taken. Other computed transfers are returns or local GPIO/SAI/DMA/RCC
switch dispatch. Keep `cosf` and libc memory routines in QSPI: constructors use
the former, and reset/ITCM initialization use the latter.

Seed initialization configures SAI buffers but does not start audio. USB/link,
SD, DSP initialization and `StartAudio` follow the existing ITCM copy in main.
No startup IRQ handler uses the powf table. This preserves first-use ordering;
no vendor/submodule code is edited.

| Build | ITCM | Static DTCM | AXI | QSPI load |
|---|---:|---:|---:|---:|
| Normal | 57,152 | 62,200 | 515,040 | 389,312 |
| Detail OFF | 57,280 | 62,200 | 516,104 | 392,272 |
| Detail ON | 57,352 | 62,200 | 520,520 | 395,568 |

ITCM grows exactly 296 bytes; static RAM is unchanged. QSPI total load grows
24 bytes from alignment/layout, despite moving the table's execution address.
All builds remain within the 64 KiB ITCM limit.

Candidate SHA256 (`powf-log-table`; frontend unchanged):

- Detail OFF: `12372bd1fb2bcf65d9533d9bbc563e19ea7b8b619535bb7b652b49671f12ecf8`.
- Normal: `584bc686634dec6a8cdddb32f9a254c7d1e47faf68426d798511f5605ff4bf4c`.
- Detail ON: `a4798b80bd955408bb2fc7f98eabcb48a9bf6fc43c80d5415a38396802853924`.

The matched combined ladder detail-OFF comparison uses the accepted CPU-meter
image `0e110c8f8f5ab88289b14f9501b323798741bf48a00e078c0933a92f4b2cc9f6`.
Internal capture stops at its 20-second limit within each roughly 90-second
workload. Active USB import is excluded. Compare outer `audio_callback` zones.

| Image / run | Duration | Windows / blocks | Mean cycles | Peak cycles | Peak µs | Deadline |
|---|---:|---:|---:|---:|---:|---:|
| CPU reference first | 90.413 s | 18 / 90,027 | 284,625.57 | 460,731 | 959.856 | 95.9856% |
| CPU reference repeat | 90.342 s | 18 / 90,026 | 284,692.41 | 472,232 | 983.817 | 98.3817% |
| Table first | 90.295 s | 18 / 90,021 | 285,639.07 | 457,735 | 953.615 | 95.3615% |
| Table repeat | 90.348 s | 18 / 90,030 | 285,673.23 | 477,112 | 993.983 | 99.3983% |

**Reject table-only placement.** Means regress 0.356% / 0.345%
(2.11 / 2.04 µs), with no repeatable peak improvement. Byte identity and
startup safety establish that the experiment is valid; they do not establish
that a faster memory location improves the complete callback. Instruction/data
layout and cache interactions are not isolated by this whole-image comparison.
Restore the original table location; measure code placement independently.

Both candidate screens pass functional checks with 135 MIDI bursts, one Pattern
file cycle, 960,000 captured frames and zero capture errors. Sampled stream
underruns/console drops and final USB-drop/ISR-log counters are zero. Evidence:
`logs/stereo-0-ladder-20260928-{090505,090730}.{log,json}`,
`logs/powf-log-table-state.json`, three builds/images/symbols/disassemblies,
startup audits, byte-comparison results and `logs/powf-log-table-candidate.patch`.
Reference captures are `logs/stereo-0-ladder-20260928-{085025,085251}.{log,json}`.
Earlier deadline breaches and capacity/soak, runtime-memory, physical/listening
and active USB import gates remain open.

## 2026-09-28 — isolated powf code in ITCM

Trial base: `fee2c96` (accepted CPU telemetry; the table-only trial was rejected).
Select only `libm_a-sf_pow.o(.text)` before generic QSPI text. The original
840-byte implementation now links in ITCM; `__powf_log2_data` remains in QSPI
and the previously accepted shared exponential coefficients remain in ITCM.
No math approximation, lock mapping or initialization change is made.

The three linked startup audits each traverse 183 functions from 22 init-array
entries plus early-main/reset helpers and find no pre-copy powf/tanf/expf/exp2f
call. The unreachable clone-registration branch and local switch transfers
retain the earlier table-trial audit conclusions. Constructors still use QSPI
cosf and ITCM initialization still uses QSPI memcpy. DSP initialization and
callback start follow InitItcm; vendor/submodule source is unchanged.

| Build | ITCM | Static DTCM | AXI | QSPI load |
|---|---:|---:|---:|---:|
| Normal | 57,728 | 62,200 | 515,040 | 389,360 |
| Detail OFF | 57,848 | 62,200 | 516,104 | 392,320 |
| Detail ON | 57,928 | 62,200 | 520,520 | 395,616 |

The powf symbol is at `0xdc78` / `0xdcd0` / `0xdd48` respectively, each
840 bytes and eight-byte aligned. ITCM grows 872 / 864 / 872 bytes including
changed alignment/veneers. Static RAM is unchanged; all three builds fit.

Candidate SHA256 (`powf-code`; frontend unchanged):

- Detail OFF: `ac2dde35b7ee3704e2c294db6acca8cb5f8318390da163a9f69b5c0bd3bfad1c`.
- Normal: `006e940918c21e443969b92742d8241dcd78fa2e06a32509eda2d8e15f1d865f`.
- Detail ON: `0f99eb7595473b145c7c5feb610d5836efefad77385fa6ce2d6d55096c77f731`.

Matched detail-OFF combined ladder workload and CPU reference image
`0e110c8f8f5ab88289b14f9501b323798741bf48a00e078c0933a92f4b2cc9f6` are unchanged.
Internal capture reaches its 20-second limit within each roughly 90-second
screen; active USB import is excluded. Compare outer audio_callback zones.

| Image / run | Duration | Windows / blocks | Mean cycles | Peak cycles | Peak µs | Deadline |
|---|---:|---:|---:|---:|---:|---:|
| CPU reference first | 90.413 s | 18 / 90,027 | 284,625.57 | 460,731 | 959.856 | 95.9856% |
| CPU reference repeat | 90.342 s | 18 / 90,026 | 284,692.41 | 472,232 | 983.817 | 98.3817% |
| Code first | 90.299 s | 19 / 95,031 | 285,343.81 | 442,150 | 921.146 | 92.1146% |
| Code repeat | 90.194 s | 18 / 90,158 | 285,499.22 | 473,034 | 985.487 | 98.5487% |

**Reject code-only placement.** Means regress 0.252% / 0.283%
(1.50 / 1.68 µs), and the lower first peak does not repeat. The first candidate
has 19 reporting windows versus 18 because five-second reports straddle the
workload boundaries; no isolated powf-kernel cost or dependable tail improvement
is established. Keep the existing QSPI implementation and the accepted shared
exponential table. Fewer QSPI instruction fetches alone do not guarantee a
whole-image benefit; linked layout/cache effects remain unseparated.

Both screens pass with 135 MIDI bursts, one Pattern file cycle, 960,000 captured
frames and zero capture errors. Sampled stream underruns/console drops and final
USB-drop/ISR-log counters are zero. Evidence:
`logs/stereo-0-ladder-20260928-{091350,091614}.{log,json}`,
`logs/powf-code-state.json`, three builds/images/symbols/disassemblies and
startup audits, plus `logs/powf-code-candidate.patch`. Reference captures:
`logs/stereo-0-ladder-20260928-{085025,085251}.{log,json}`.
The linker candidate is restored. Capacity/soak, runtime-memory,
physical/listening and active USB import gates remain open.

## 2026-09-28 — tanf wrapper and kernel in ITCM

Trial base: `f9d4d6e`, accepted CPU telemetry with both powf placement trials
restored. Select `libm_a-sf_tan.o(.text)` (84 bytes) and
`libm_a-kf_tan.o(.text)` (448 bytes). Original coefficients in their literal
pools move with code. No filter calculation or approximation changes.
`__ieee754_rem_pio2f`, its general reduction kernel and fabsf stay in QSPI;
this is a wrapper/kernel experiment, not relocation of every transitive callee.

All three linked startup audits reach the same 183 functions from constructors
and early-main/reset helpers, with no pre-copy use of tanf or its kernel. The
current linked cosf does not use tanf's range reducer; no shared startup callee
is moved. Existing ITCM initialization and vendor source are unchanged.

| Build | ITCM | Static DTCM | AXI | QSPI load |
|---|---:|---:|---:|---:|
| Normal | 57,400 | 62,200 | 515,040 | 389,296 |
| Detail OFF | 57,520 | 62,200 | 516,104 | 392,256 |
| Detail ON | 57,600 | 62,200 | 520,520 | 395,552 |

Normal tanf/kernel addresses are `0xdc78` / `0xdccc`, detail OFF
`0xdcd0` / `0xdd24`, detail ON `0xdd48` / `0xdd9c`; sizes are 84 / 448 bytes
in every image. ITCM grows 544 / 536 / 544 bytes including alignment/veneers;
all builds fit and static RAM is unchanged.

Candidate SHA256 (`tanf-kernel`; frontend unchanged):

- Detail OFF: `472975516352f1b6fda5897fc4c62433da1c6bb4078fbc6ab850d87aa89cebe8`.
- Normal: `b9b07b51194fcf9a0e9ec215feadedc379a5353c6f299d8037b800cb4c0e9c3d`.
- Detail ON: `ec6b69a6336944bdcf3387f590bf54c282edef3378f201dc42d5efeba03fe13a`.

Use the unchanged detail-OFF combined ladder/MIDI/Mono/modulation/locks/arp/
stream/file workload with internal capture up to its 20-second limit. Moving
cutoff can reach the exact-tangent branch above 12 kHz; this screen does not
count tanf invocations or isolate its kernel cost. Active USB import is excluded.
CPU reference image:
`0e110c8f8f5ab88289b14f9501b323798741bf48a00e078c0933a92f4b2cc9f6`.

| Image / run | Duration | Windows / blocks | Mean cycles | Peak cycles | Peak µs | Deadline |
|---|---:|---:|---:|---:|---:|---:|
| CPU reference first | 90.413 s | 18 / 90,027 | 284,625.57 | 460,731 | 959.856 | 95.9856% |
| CPU reference repeat | 90.342 s | 18 / 90,026 | 284,692.41 | 472,232 | 983.817 | 98.3817% |
| Tanf first | 90.564 s | 18 / 90,021 | 284,199.76 | 440,243 | 917.173 | 91.7173% |
| Tanf repeat | 90.352 s | 18 / 90,022 | 284,164.83 | 467,276 | 973.492 | 97.3492% |

**Retain wrapper/kernel placement for the small repeated mean reduction:**
0.150% / 0.185% (0.89 / 1.10 µs). Both observed peaks are below their paired
controls, but the repeat remains near the deadline and two short screens do not
establish a reliable worst-case improvement. These are whole-image results;
linked layout/cache effects and the math body's own savings are not separated.
No numerical behavior changes, new state, dependency or callback work are added.

Both screens pass with 135 MIDI bursts, one Pattern file cycle, 960,000 captured
frames and zero capture errors. Sampled stream underruns/console drops and final
USB-drop/ISR-log counters are zero. Evidence:
`logs/stereo-0-ladder-20260928-{092207,092432}.{log,json}`,
`logs/tanf-kernel-state.json`, all three builds/images/symbols/disassemblies and
startup audits, plus `logs/tanf-kernel-candidate.patch`. Reference captures:
`logs/stereo-0-ladder-20260928-{085025,085251}.{log,json}`.
Earlier deadline breaches and full capacity/soak, runtime-memory,
physical/listening and active USB import gates remain open.

## 2026-09-28 — output RMS roots in the foreground

Trial base: `23956bc`, retained tanf wrapper/kernel placement. The callback
publishes post-master mean squares and peaks through its existing telemetry
mailbox; foreground GetMeters applies the same sqrtf operations and returns the
unchanged public BlockMeters representation. Internal BlockPowerMeters names
its mean-square fields explicitly. A static assertion preserves the 16-byte
meter payload; mailbox and callback state sizes are unchanged. Existing main-loop
console, diagnostic and wire-telemetry callers are the only GetMeters consumers.
No mutable callback data is read directly by foreground code.

Post-master sample traversal, float sums/division, peaks, audio output and
recording behavior are unchanged. Moving roots does not move normalization,
change floating-point expressions or introduce allocation. Initial zero powers
still produce zero RMS. The private snapshot does not change a wire structure.

**Linked-code correction to the original hypothesis:** accepted normal Callback
already uses two hardware vsqrt instructions for ordinary nonnegative inputs;
its two QSPI sqrtf calls are negative-input fallbacks, not unconditional work.
A third static vsqrt instruction handles the zero-size branch. The candidate
has no callback vsqrt or sqrtf call; GetMeters now has the two hardware roots
and fallback calls. This is a small arithmetic/domain-placement experiment,
not elimination of two routine QSPI calls per block.

| Build | ITCM | Static DTCM | AXI | QSPI load |
|---|---:|---:|---:|---:|
| Normal | 57,272 | 62,200 | 515,040 | 389,232 |
| Detail OFF | 57,408 | 62,200 | 516,104 | 392,192 |
| Detail ON | 57,464 | 62,200 | 520,520 | 395,488 |

All three builds pass. ITCM falls 128 / 112 / 136 bytes; static RAM is unchanged.
Normal meter state remains 16 bytes, telemetry consumer 36 and mailbox 120.
The disassembly comparison is archived in `logs/meter-roots-call-audit.json`
and the callback/GetMeters excerpts for both reference and candidate.

Candidate SHA256 (`meter-roots`; frontend unchanged):

- Detail OFF: `57ff214cec6833246a7fdc9efb9016db89b29d806d9f6f2222af247d202bd1c1`.
- Normal: `f765d7c7ab47badd7e93b3aac9318f572f13e252c3e381cfc17a999d3d6054a2`.
- Detail ON: `89047f083438b8ee71d75563bc30ccdb8a2bec3662040011eab326b8f64d8c12`.

Use the same combined ladder detail-OFF workload, including internal capture
up to its 20-second limit. Active USB import is excluded. Reference tanf image:
`472975516352f1b6fda5897fc4c62433da1c6bb4078fbc6ab850d87aa89cebe8`.

| Image / run | Duration | Windows / blocks | Mean cycles | Peak cycles | Peak µs | Deadline |
|---|---:|---:|---:|---:|---:|---:|
| Tanf reference first | 90.564 s | 18 / 90,021 | 284,199.76 | 440,243 | 917.173 | 91.7173% |
| Tanf reference repeat | 90.352 s | 18 / 90,022 | 284,164.83 | 467,276 | 973.492 | 97.3492% |
| Foreground roots first | 90.412 s | 18 / 90,032 | 285,826.63 | 463,568 | 965.767 | 96.5767% |
| Foreground roots repeat | 90.198 s | 18 / 90,023 | 285,822.55 | 445,560 | 928.250 | 92.8250% |

**Reject this relocation; restore callback RMS calculation.** Means regress
0.572% / 0.583% (3.39 / 3.45 µs), while peaks move in opposite directions.
The candidate means differ by only four cycles. Its smaller ITCM footprint
does not justify the repeatable whole-callback regression. The original
hardware roots are already inexpensive; these screens do not isolate the
remaining code-layout/cache or foreground-work contributions to the regression.

Both candidate screens pass with 135 MIDI bursts, one Pattern file cycle,
960,000 captured frames and zero capture errors. Sampled stream underruns/
console drops and final USB-drop/ISR-log counters are zero. Evidence:
`logs/stereo-0-ladder-20260928-{093216,093441}.{log,json}`,
`logs/meter-roots-state.json`, three builds/images/symbols, linked disassembly
and `logs/meter-roots-candidate.patch`. Reference captures are
`logs/stereo-0-ladder-20260928-{092207,092432}.{log,json}`.
Source and API comments are restored together. No new numerical algorithm was
introduced; three builds and the two-board workload validate the candidate,
not physical/listening or full capacity acceptance. Earlier deadline breaches
and capacity/soak, runtime-memory and active-import gates remain open.

## 2026-09-28 — concrete voice LFO code in ITCM

Trial base: `ae9cc4e`, retained tanf placement with the RMS experiment restored.
Apply the existing named ITCM attribute to VoiceLfo::Advance and Recompute.
No settings, arithmetic, phase/age advancement, disabled/zero-frame behavior,
rate feedback, table or ownership changes. GlobalLfo::Tick remains in QSPI for
a separate experiment; arm_sin_f32 remains QSPI with its accepted ITCM table.

Fourteen focused VoiceLfo tests pass, including retrigger/free-run ownership,
phase wrap, delay/fade, live edits, sync/tempo, pitch follow, sample-rate changes,
sine interpolation, sample-and-hold and modulated-rate bounds. All three builds
pass. Linked startup audits reach the same 183 early functions and no VoiceLfo
method; implicit object initialization only initializes fields before ITCM copy.
Actual Start/Advance work follows DSP/audio initialization after InitItcm.

Normal/detail-OFF Advance is 688 bytes at `0xac`; its inlined recomputation
moves with it. The separately emitted 288-byte Recompute is at `0xb8c0` /
`0xb91c`. Detail ON has no standalone Recompute in either reference or candidate;
its uses are inlined, and Advance still moves to ITCM. Attributes are verified
against linked symbols/disassembly, not assumed from declarations.

| Build | ITCM | Static DTCM | AXI | QSPI load |
|---|---:|---:|---:|---:|
| Normal | 58,360 | 62,200 | 515,040 | 389,280 |
| Detail OFF | 58,480 | 62,200 | 516,104 | 392,240 |
| Detail ON | 58,280 | 62,200 | 520,520 | 395,504 |

ITCM grows 960 / 960 / 680 bytes including veneer changes; static RAM is
unchanged. Every configuration remains below 64 KiB.

Candidate SHA256 (`voice-lfo-itcm`; frontend unchanged):

- Detail OFF: `4b3717b438e1eb6ebc7d82f407aaf50b4a741c540748753a1af190fdbcfe5fb6`.
- Normal: `a5352d67623e1f36bdb5d71c3ee9c9f7c7f492a5b7ad6cd3839234c3f1c4eb69`.
- Detail ON: `04eb643a95411d0de8b112c1bfbd09ac9c189ac20e66dca6f661ee91e83be1cb`.

Use the same combined ladder detail-OFF workload, including moving modulation
and rate feedback and internal capture up to its 20-second limit. Active USB
import is excluded. Reference tanf image:
`472975516352f1b6fda5897fc4c62433da1c6bb4078fbc6ab850d87aa89cebe8`.

Initial attempt `logs/stereo-0-ladder-20260928-094200.{log,json}` failed the
setup baseline assertion with three console input bytes dropped, before a timed
interval began (no started_utc/duration_actual). Stream underruns and final
USB-output-drop/ISR-log counters were zero. The counter is LineReader's
while-a-line-is-pending input discard count, not a sample underrun. Its cause is
not attributed to LFO placement. Preserve this failure and reflash the identical
candidate before repeating; do not include this untimed attempt in timing means.
Evidence: `logs/voice-lfo-itcm-failed-setup-{console.log,state.json}`.

| Image / run | Duration | Windows / blocks | Mean cycles | Peak cycles | Peak µs | Deadline |
|---|---:|---:|---:|---:|---:|---:|
| Tanf reference first | 90.564 s | 18 / 90,021 | 284,199.76 | 440,243 | 917.173 | 91.7173% |
| Tanf reference repeat | 90.352 s | 18 / 90,022 | 284,164.83 | 467,276 | 973.492 | 97.3492% |
| Voice LFO first clean | 90.470 s | 18 / 90,020 | 283,144.53 | 468,462 | 975.962 | 97.5962% |
| Voice LFO repeat clean | 90.043 s | 18 / 90,023 | 283,128.63 | 465,591 | 969.981 | 96.9981% |

**Retain concrete voice-LFO placement.** Clean paired means fall 0.371% /
0.365% (2.20 / 2.16 µs) without additional state or altered source advancement.
Peaks remain near 97%; the first exceeds its paired reference, so no reliable
tail/headroom gain is established. This measures the complete linked image,
including changed instruction-fetch/layout effects, not an isolated LFO kernel.

Both clean screens pass with 135 MIDI bursts, one Pattern file cycle, 960,000
captured frames and zero capture errors. Sampled stream underruns/console drops
and final USB-drop/ISR-log counters are zero. Evidence:
`logs/stereo-0-ladder-20260928-{094540,094805}.{log,json}`,
`logs/voice-lfo-itcm-state.json`, all three builds/images/symbols/disassemblies,
startup audits, 14-test output and `logs/voice-lfo-itcm-candidate.patch`.
Reference captures: `logs/stereo-0-ladder-20260928-{092207,092432}.{log,json}`.
The earlier setup failure remains a separate open console-input finding; clean
repeats do not erase it. Earlier deadline breaches and full capacity/soak,
runtime-memory, physical/listening and active USB import gates remain open.

## 2026-09-28 — concrete global LFO tick in ITCM

Trial base: `fc816af`, retained voice-LFO placement. Add the existing named ITCM
attribute to GlobalLfo::Tick and include its defining local header explicitly.
The foreground settings/reset mailbox, cached-rate invalidation, transport/note
restart rules and per-block phase/shape advancement are unchanged. No table,
state, DSP algorithm or transitive library placement changes.

Four focused GlobalLfo tests pass, covering revisions/duplicate reset, busy edit
rejection, Project restore, synced tempo/rate caching and restart modes. All
three firmware builds pass. Their linked startup audits again reach 183 early
functions and no GlobalLfo/VoiceLfo method; DSP initialization and callback
execution follow InitItcm. The 1,112-byte Tick symbol reaches `0xac` in ITCM in
all three images. Its QSPI arm_sin_f32/ldexpf helpers are not moved implicitly.

| Build | ITCM | Static DTCM | AXI | QSPI load |
|---|---:|---:|---:|---:|
| Normal | 59,472 | 62,200 | 515,040 | 389,256 |
| Detail OFF | 59,592 | 62,200 | 516,104 | 392,216 |
| Detail ON | 59,392 | 62,200 | 520,520 | 395,544 |

ITCM grows 1,112 bytes in each build; static RAM is unchanged. All images fit
below 64 KiB. Normal/detail-OFF QSPI load falls 24 bytes; detail ON grows 40
bytes from code/alignment/veneer changes.

Candidate SHA256 (`global-lfo-itcm`; frontend unchanged):

- Detail OFF: `6aeb791f294aa1a456ae03d3a0109e41d8d3afc4f3c241d136eafdbe55a2246f`.
- Normal: `ba08c14538072bbda8ec0ef04e8943f910e527f2ae98463b066e7dc85e6e2d2f`.
- Detail ON: `621a1823c900509c66f85152af66f1bbf0db24d276107d0fb4305c498a471bd2`.

Use the same combined ladder detail-OFF workload, including internal capture
up to its 20-second limit. Active USB import is excluded. Voice-LFO reference:
`4b3717b438e1eb6ebc7d82f407aaf50b4a741c540748753a1af190fdbcfe5fb6`.

| Image / run | Duration | Windows / blocks | Mean cycles | Peak cycles | Peak µs | Deadline |
|---|---:|---:|---:|---:|---:|---:|
| Voice LFO reference first | 90.470 s | 18 / 90,020 | 283,144.53 | 468,462 | 975.962 | 97.5962% |
| Voice LFO reference repeat | 90.043 s | 18 / 90,023 | 283,128.63 | 465,591 | 969.981 | 96.9981% |
| Global LFO first | 90.174 s | 18 / 90,028 | 276,847.57 | 468,909 | 976.894 | 97.6894% |
| Global LFO repeat | 90.361 s | 18 / 90,027 | 276,819.85 | 452,312 | 942.317 | 94.2317% |

**Retain concrete global-LFO placement.** Paired means fall 2.224% / 2.228%
(13.12 / 13.14 µs). The first peak slightly exceeds its paired reference;
no consistent peak/headroom improvement is established. This measures the
complete image, including instruction-fetch/layout effects, not an isolated
kernel or a per-invocation saving.

Both screens pass with 135 MIDI bursts, one Pattern file cycle, 960,000
captured frames and zero capture errors. Clean-boot and final state checks
show zero stream underruns, console drops, USB drops and ISR logging. Evidence:
`logs/stereo-0-ladder-20260928-{095704,095929}.{log,json}`,
`logs/global-lfo-itcm-{clean-boot-state,state}.json`, all three builds/images/
symbols/disassemblies, startup audits, focused tests and candidate patch.
Reference captures: `logs/stereo-0-ladder-20260928-{094540,094805}.{log,json}`.
Earlier deadline breaches and the separate console-input setup failure remain
recorded. Full capacity/soak, runtime-memory, physical/listening and active USB
import gates remain open.

## 2026-09-28 — firmware-target link-time optimization

Trial base: `c704068`, retained global-LFO placement. Set CMake IPO only on the
WaveX firmware executable, with explicit `-O2` at link. Vendor libraries and
the CMSIS object target retain native compilation. Vendor header bodies used
by WaveX remain eligible for optimization. Actual first-party compile flags
include `-flto=auto -fno-fat-lto-objects`, existing `-O2` and cold-source `-Os`.
Do not infer unchanged cold code generation from the compile flags: this trial
permits cross-translation-unit optimization. No `-fwhole-program` is added.

The temporary CMake additions after firmware target creation are:

```cmake
set_property(TARGET ${FIRMWARE_NAME} PROPERTY INTERPROCEDURAL_OPTIMIZATION TRUE)
target_link_options(${FIRMWARE_NAME} PRIVATE ${WAVEX_DAISY_OPT})
```

All three builds pass with no LTO type/ODR mismatch diagnostic. Linked startup
inspection accounts for InitDtcmBss/InitItcm being inlined into main: the prefix
still clears DTCM, copies ITCM via QSPI memcpy, executes DSB/ISB, and only then
starts USB and later audio. Constructors plus the explicit main prefix reach
172 functions from 17 roots; none execute from ITCM before that copy. The
remaining register_tm_clones indirect branch has the same unreachable bounds
case. Early-used cosf/memcpy/memset remain QSPI. This is a linked call-path
inspection, not a formal proof over arbitrary indirect calls.

All 198 previously strong HAL/IRQ/wrapper symbols remain strong in each image;
all strong device IRQ entries still appear in the vector table. Disassembly
retains calls through all five SD wrappers. The vendor SAI/DMA dispatch chain,
sine table, shared exponential table and tanf wrapper/kernel remain in ITCM;
the exponential table retains eight-byte alignment. LTO moves VoiceLfo::Advance
and the concrete live-note Drain back to QSPI; the render-slice, sequencer drain
and callback remain ITCM. Thus lower ITCM occupancy is not solely code removal.
GlobalLfo::Tick and RenderAdd no longer have standalone emitted symbols.

| Build | ITCM | Static DTCM | AXI | QSPI load |
|---|---:|---:|---:|---:|
| Normal | 37,824 | 62,208 | 515,032 | 372,004 |
| Detail OFF | 37,832 | 62,208 | 516,120 | 375,108 |
| Detail ON | 38,328 | 62,208 | 521,296 | 380,804 |

Detail-ON AXI leaves just 2,992 static bytes below 512 KiB; this does not prove
runtime heap/stack margin. All three images remain within linker budgets.

Candidate SHA256 (`firstparty-lto`; frontend unchanged):

- Detail OFF: `537013855a6ec3899861c7699ae9aaedfde1213ae667c61b775e85430c4226c2`.
- Normal: `4120d1aa2456a0e85a003a51406f06853d142d26ccca918c79ef7f8552c95bab`.
- Detail ON: `983a5c1d6f3d0323ddc60d7b77087fc51e9768e52a3a4c3845b110e444cfd987`.

Use the same combined ladder detail-OFF workload, including internal capture
up to its 20-second limit. Active USB import is excluded. Global-LFO reference:
`6aeb791f294aa1a456ae03d3a0109e41d8d3afc4f3c241d136eafdbe55a2246f`.

Initial attempt `logs/stereo-0-ladder-20260928-101047.{log,json}` failed
before timing with one debug-console input byte dropped. The initial postboot
state already showed that byte; stream underruns, USB-output drops and ISR logs
were zero. Preserve the untimed capture, `firstparty-lto-failed-setup-console.log`
and `firstparty-lto-clean-boot-state.json`. Reflash the identical image before
clean repeats; this does not attribute the intermittent input fault to LTO.

| Image / run | Duration | Windows / blocks | Mean cycles | Peak cycles | Peak µs | Deadline |
|---|---:|---:|---:|---:|---:|---:|
| Global LFO reference first | 90.174 s | 18 / 90,028 | 276,847.57 | 468,909 | 976.894 | 97.6894% |
| Global LFO reference repeat | 90.361 s | 18 / 90,027 | 276,819.85 | 452,312 | 942.317 | 94.2317% |
| LTO first clean | 90.404 s | 18 / 90,244 | 294,662.01 | 699,621 | 1,457.544 | 145.7544% |
| LTO repeat clean | 90.386 s | 18 / 90,252 | 294,641.75 | 711,931 | 1,483.190 | 148.3190% |

**Reject this LTO configuration; restore the accepted non-LTO build.** Paired
means regress 6.435% / 6.439% (37.11 / 37.13 µs), with both peaks far beyond
the one-millisecond deadline. The smaller image is not an audio-path gain.
The placement regressions are concrete linked evidence; these whole-image
screens do not isolate their share from changed code generation/layout.
Further LTO work would first need a dependable placement contract and a fresh
three-configuration startup/HAL/size audit, not blanket enabling of more targets.

Both clean screens complete 135 MIDI bursts, one Pattern file cycle and 960,000
captured frames without capture errors. Sampled stream underruns/console drops
and final USB-drop/ISR-log counters are zero. The harness's functional pass does
not mean its DWT deadline passed. Evidence:
`logs/stereo-0-ladder-20260928-{101309,101534}.{log,json}`,
`logs/firstparty-lto-state.json`, all three builds/images/symbols/disassemblies,
main prefixes, startup/vector/wrapper/table audits, compiler/link flags and
`logs/firstparty-lto-candidate.patch`. Reference captures:
`logs/stereo-0-ladder-20260928-{095704,095929}.{log,json}`.
The untimed setup failure, all earlier breaches and full capacity/soak,
runtime-memory, physical/listening and active-import gates remain open.

## 2026-09-28 — recording normalization in foreground snapshots

Trial base: `2e773d3`, accepted global-LFO image with LTO restored. Replace the
private recording meter's two normalized uint32 fields with two uint64 square
sums plus their frame count. The callback owns the accumulated peaks/clips and
publishes one immutable latest-block snapshot. Pump divides the sums by that
snapshot's frame count before converting to float and taking roots, preserving
integer truncation. Initial/reset zero-frame snapshots yield zero RMS. Public
RecordStatus fields, source routing and the capture/PCM publication path are
unchanged; the callback still converts and accumulates input samples.

The largest sum is 48 * 32768^2 = 51,539,607,552, below 2^36. The private Meter
grows 16 to 32 bytes; its three mailbox slots and callback copy grow the
recording session by 64 bytes (7,296 to 7,360). No heap or new ownership boundary
is introduced. Eight focused recording tests pass, including full-scale mono
source selection, latest partial-block coalescing, invalid/zero frame rejection,
source routing, ownership, save/discard and meter reset behavior.

All three builds pass. Linked disassembly confirms two unsigned 64-bit divide
calls in Process become zero; Pump's total becomes three from one (including
its pre-existing unrelated divide). No replacement memcpy call is introduced
in Process. In normal mode Process grows 478 to 494 bytes and Pump 1,500 to
1,538 bytes; moving work does not necessarily shrink its caller.

| Build | ITCM | Static DTCM | AXI | QSPI load |
|---|---:|---:|---:|---:|
| Normal | 59,472 | 62,200 | 515,104 | 389,352 |
| Detail OFF | 59,592 | 62,200 | 516,168 | 392,320 |
| Detail ON | 59,392 | 62,200 | 520,520 | 395,640 |

ITCM/DTCM are unchanged. AXI grows 64 bytes in normal/detail OFF; section
alignment absorbs that object growth in detail ON. QSPI load grows 96 / 104 /
96 bytes. All builds remain within linker budgets, without claiming runtime
memory acceptance.

Candidate SHA256 (`recording-normalize`; frontend unchanged):

- Detail OFF: `7f6d7f9911a540e43fdd9cbf868a80b627c63dc66b1614b38483a081ee42518e`.
- Normal: `263ca0745a3ef823d5038895703505291a7109cb330207c0436d332c07607a75`.
- Detail ON: `845e258f8bc1eeb8f88f8e7de91783ec920e36a790161f936d844a1b774117d3`.

Use the same combined ladder detail-OFF workload. Internal capture reaches
its 20-second limit; means cover the whole 90-second workload, not continuous
recording. Active USB import is excluded. Accepted reference:
`6aeb791f294aa1a456ae03d3a0109e41d8d3afc4f3c241d136eafdbe55a2246f`.

| Image / run | Duration | Windows / blocks | Mean cycles | Peak cycles | Peak µs | Deadline |
|---|---:|---:|---:|---:|---:|---:|
| Global LFO reference first | 90.174 s | 18 / 90,028 | 276,847.57 | 468,909 | 976.894 | 97.6894% |
| Global LFO reference repeat | 90.361 s | 18 / 90,027 | 276,819.85 | 452,312 | 942.317 | 94.2317% |
| Foreground normalization first | 90.343 s | 18 / 90,031 | 278,182.64 | 452,241 | 942.169 | 94.2169% |
| Foreground normalization repeat | 90.431 s | 18 / 90,023 | 278,170.22 | 464,517 | 967.744 | 96.7744% |

**Reject this snapshot variant; restore callback normalization and original
meter storage.** Paired means regress 0.482% / 0.488% (2.78 / 2.81 µs), with
opposing paired peak changes. Moving the divisions alone does not yield a
whole-workload gain after increased snapshot traffic and code/data layout
changes. These screens do not isolate each contribution or establish the cost
of continuous recording; candidate tests and source are archived in the patch.

Both screens complete 135 MIDI bursts, one Pattern file cycle and 960,000
captured frames without capture errors. Sampled stream underruns/console drops
and final USB-drop/ISR-log counters are zero. Evidence:
`logs/stereo-0-ladder-20260928-{102205,102430}.{log,json}`,
`logs/recording-normalize-state.json`, eight-test output, all three builds/
images/symbols/disassemblies, `recording-normalize-division-audit.json` and
`recording-normalize-candidate.patch`. Reference captures:
`logs/stereo-0-ladder-20260928-{095704,095929}.{log,json}`.
Earlier deadline breaches and the console-input finding, full capacity/soak,
runtime-memory, physical/listening and active-import gates remain open.

## 2026-09-28 — scheduler frame-anchor conversion cache

Trial base: `291adb7`, accepted global-LFO image after rejected trials were
restored. Cache only the double conversion of the scheduler's integer frame
anchor. Its source of truth remains the uint64 anchor; SetTempo refreshes the
cache when it reanchors, and Start/Seek clear it with the frame epoch. Init's
sample-rate change does not change that anchor. CurrentTick still subtracts
integer frames before conversion; TickToFrame retains the same absolute
multiply/add and nearest-frame rounding. No running fractional accumulator,
event-frame or gate cache is introduced. Pattern transitions, tempo/servo,
swing and per-slice sources retain their current owners and invalidation.

Thirty-one scheduler and 47 transport tests pass, including fractional tempi,
drift, retriggers, microtiming, queued launches, tempo changes, seek, chords,
bounded sorting/admission and lock publication. All three builds pass. The
scheduler's methods inline into callers, so audit emitted call sites rather
than requiring a standalone TickToFrame symbol. Normal linked ul2d call sites
fall 2 to 0 in AppendRange, 1 to 0 in ProcessEvents, 1 to 0 in RenderSequenceSlice,
8 to 6 in drain_sequencer and 2 to 1 in ApplyRecall. ApplyTransport, Init and
Tick each gain one conversion site for actual anchor changes. Static call-site
counts are not execution counts; these remain software integer conversions,
not evidence that the H750 lacks double-precision arithmetic hardware.

The transport storage grows 87,024 to 87,032 bytes in AXI, not DTCM. Alignment
absorbs the eight-byte growth in all three final static RAM budgets.

| Build | ITCM | Static DTCM | AXI | QSPI load |
|---|---:|---:|---:|---:|
| Normal | 59,464 | 62,200 | 515,040 | 389,248 |
| Detail OFF | 59,592 | 62,200 | 516,104 | 392,208 |
| Detail ON | 59,368 | 62,200 | 520,520 | 395,472 |

Candidate SHA256 (`scheduler-anchor`; frontend unchanged):

- Detail OFF: `6e2e293d3b05c5fefb8f738421699fe761f4c22c15055fd8666727b773f07908`.
- Normal: `a975386e2279d2cf3740241be8c61951bebbff7d54f615a88c388e871e8e3687`.
- Detail ON: `272c23d55cfd3622e81f965712f1f0c759d3d79dcadbe425bfbcb81d36509dfa`.

Use the same combined ladder detail-OFF workload, including internal capture
up to its 20-second limit. Active USB import is excluded. Accepted reference:
`6aeb791f294aa1a456ae03d3a0109e41d8d3afc4f3c241d136eafdbe55a2246f`.

| Image / run | Duration | Windows / blocks | Mean cycles | Peak cycles | Peak µs | Deadline |
|---|---:|---:|---:|---:|---:|---:|
| Global LFO reference first | 90.174 s | 18 / 90,028 | 276,847.57 | 468,909 | 976.894 | 97.6894% |
| Global LFO reference repeat | 90.361 s | 18 / 90,027 | 276,819.85 | 452,312 | 942.317 | 94.2317% |
| Anchor cache first | 90.269 s | 18 / 90,023 | 276,906.97 | 466,837 | 972.577 | 97.2577% |
| Anchor cache repeat | 90.489 s | 18 / 90,027 | 276,874.80 | 462,994 | 964.571 | 96.4571% |

**Reject the added cache; restore the original scheduler fields/conversion.**
Means are effectively flat: +0.021% / +0.020% (0.124 / 0.114 µs), with opposing
paired peak changes. Fewer emitted conversions do not establish a useful
whole-callback gain. This does not reject separately caching event/gate frames
with their full tempo/servo/transport invalidation contract.

Both screens complete 135 MIDI bursts, one Pattern file cycle and 960,000
captured frames without capture errors. Sampled stream underruns/console drops
and final USB-drop/ISR-log counters are zero. Evidence:
`logs/stereo-0-ladder-20260928-{103047,103312}.{log,json}`,
`logs/scheduler-anchor-state.json`, 78-test output, all three builds/images/
symbols/disassemblies, `scheduler-anchor-conversion-callers.json` and
`scheduler-anchor-candidate.patch`. Reference captures:
`logs/stereo-0-ladder-20260928-{095704,095929}.{log,json}`.
Earlier breaches, console-input attribution and full capacity/soak,
runtime-memory, physical/listening and active-import gates remain open.

## 2026-09-28 — tanf range-reduction code in ITCM

Trial base: `cb28687`, accepted global-LFO image after rejected trials were
restored. Add only `libm_a-ef_rem_pio2.o(.text)` to the owned ITCM section.
The original 608-byte `__ieee754_rem_pio2f` implementation moves; its 920 bytes
of tables (128-byte npio2_hw and 792-byte two_over_pi), 1,596-byte large-angle
kernel, fabsf and scalbnf remain in QSPI. The already accepted tanf wrapper and
kernel retain their placements. No coefficient or mathematical algorithm changes.

All three builds pass, along with 51 focused tangent/SVF/ladder/voice-filter
tests. Linked startup audits again reach 183 functions from 29 roots, with no
tanf/range-reduction first use before InitItcm. Startup-used cosf and memory
routines remain QSPI. Linked helper addresses are normal `0xe6b4`, detail OFF
`0xe70c`, detail ON `0xe664`, all four-byte aligned. The branch to the large-angle
kernel remains a far call, not an implicit relocation. Valid filter fallback
arguments lie in [pi/4, pi/2), using the small-angle reduction path; this workload
does not establish large-angle kernel/table performance.

| Build | ITCM | Static DTCM | AXI | QSPI load |
|---|---:|---:|---:|---:|
| Normal | 60,080 | 62,200 | 515,040 | 389,320 |
| Detail OFF | 60,200 | 62,200 | 516,104 | 392,216 |
| Detail ON | 60,000 | 62,200 | 520,520 | 395,544 |

ITCM grows exactly 608 bytes in each build; static RAM is unchanged. Normal
QSPI load grows 64 bytes from placement/alignment, profiling loads are unchanged.
Every build stays below the 64 KiB ITCM cap.

Candidate SHA256 (`tanf-reduction`; frontend unchanged):

- Detail OFF: `2e3c6c10862ea3a7872a5583a95fa60688e321a442c782423b7b561b1a151932`.
- Normal: `2354b78d19292557a678428f1f331747a9eaeaf02b05f0fbf8d2e9eb1a62926a`.
- Detail ON: `681f305f00e057a302a63596a0b262360cd46c9fd484568d149de80336fa5f2d`.

Use the same combined ladder detail-OFF workload, including moving filter
modulation and internal capture up to its 20-second limit. No per-invocation
helper count is collected. Active USB import is excluded. Accepted reference:
`6aeb791f294aa1a456ae03d3a0109e41d8d3afc4f3c241d136eafdbe55a2246f`.

| Image / run | Duration | Windows / blocks | Mean cycles | Peak cycles | Peak µs | Deadline |
|---|---:|---:|---:|---:|---:|---:|
| Global LFO reference first | 90.174 s | 18 / 90,028 | 276,847.57 | 468,909 | 976.894 | 97.6894% |
| Global LFO reference repeat | 90.361 s | 18 / 90,027 | 276,819.85 | 452,312 | 942.317 | 94.2317% |
| Range helper first | 90.317 s | 18 / 90,022 | 277,337.24 | 467,376 | 973.700 | 97.3700% |
| Range helper repeat | 90.351 s | 18 / 90,078 | 277,350.09 | 420,743 | 876.548 | 87.6548% |

**Reject this relocation; restore the helper to QSPI.** Means rise 0.177% /
0.192% (1.02 / 1.10 µs) for 608 additional ITCM bytes. Both observed peaks are
lower, but the worst peak remains essentially unchanged (97.69% to 97.37%);
the much lower repeat does not establish dependable worst-case headroom from
two short screens. The mean cost and added ITCM are not justified by that tail
evidence. The accepted tanf wrapper/kernel stay in ITCM, with their prior
measurements intact. Large-angle helpers/tables were not exercised or relocated.

Both screens complete 135 MIDI bursts, one Pattern file cycle and 960,000
captured frames without capture errors. Sampled stream underruns/console drops
and final USB-drop/ISR-log counters are zero. Evidence:
`logs/stereo-0-ladder-20260928-{104037,104301}.{log,json}`,
`logs/tanf-reduction-state.json`, 51-test output, all three builds/images/symbols/
disassemblies, startup audits and `tanf-reduction-candidate.patch`.
Reference captures: `logs/stereo-0-ladder-20260928-{095704,095929}.{log,json}`.
Prior breaches, console-input attribution, full capacity/soak, runtime-memory,
physical/listening and active-import gates remain open.

## 2026-09-28 — cutoff-lock exp2 mapping

Trial base: `3480a47`, accepted global-LFO image after rejected trials were
restored. Replace the callback cutoff-lock mapping `20 * pow(1000, norm)` with
`20 * exp2(norm * log2(1000))`, using a rounded float constant and an explicit
65535-input branch to retain exactly 20 kHz. Zero remains exactly 20 Hz. This
is mathematically equivalent but not float-identical. No Pattern/prepared-map
cache, ownership, invalidation, protocol or destination range changes.

Eight parameter-lock tests pass. The new full 65,536-input sweep checks finite,
strictly increasing output, both exact endpoints and bounds against the legacy
float curve. Maximum measured host error is about 0.009766 Hz / 0.001083 cents,
with relative error below 1e-6; limits are 0.02 Hz, 1e-6 and 0.002 cents. The
standalone preflight records relative error 6.256698578e-7. These use host libm,
not a target-newlib exhaustive numerical sweep; device timing and physical
response/listening remain distinct evidence. Existing tests preserve locked
source regions, update composition, bounded editing and other voices/base state.

All three builds pass. Linked ApplyParamLocks has two exp2f call sites and no
powf call, replacing its previous one exp2f and one powf site. Unrelated powf
users are unchanged. ITCM grows 16 bytes in each build; static RAM and QSPI load
sizes are unchanged after alignment. Existing library/table placements remain.

| Build | ITCM | Static DTCM | AXI | QSPI load |
|---|---:|---:|---:|---:|
| Normal | 59,488 | 62,200 | 515,040 | 389,256 |
| Detail OFF | 59,608 | 62,200 | 516,104 | 392,216 |
| Detail ON | 59,408 | 62,200 | 520,520 | 395,544 |

Candidate SHA256 (`cutoff-exp2`; frontend unchanged):

- Detail OFF: `ecef069dc6143049a6da6195cda13ba12cc67015196d001ca4d82a62cf745bf6`.
- Normal: `7a28c9f11398078d836dcefb0ad9d7432e4a039337d37ea0f68f0160b5a2132b`.
- Detail ON: `61c33405581d00fa86d2a9b43c29ef9beece88c1a2291a0fadca6106f1274e41`.

Use the same combined ladder detail-OFF workload, with cutoff locks, modulation
and internal capture up to its 20-second limit. Active USB import is excluded.
Accepted reference: `6aeb791f294aa1a456ae03d3a0109e41d8d3afc4f3c241d136eafdbe55a2246f`.

| Image / run | Duration | Windows / blocks | Mean cycles | Peak cycles | Peak µs | Deadline |
|---|---:|---:|---:|---:|---:|---:|
| Candidate first | 90.155 s | 18 / 90,024 | 276,752.73 | 424,369 | 884.102 | 88.4102% |
| Candidate repeat | 90.192 s | 18 / 90,026 | 276,768.02 | 458,244 | 954.675 | 95.4675% |
| Fresh reference first | 90.417 s | 18 / 90,029 | 276,755.32 | 422,602 | 880.421 | 88.0421% |
| Fresh reference repeat | 90.285 s | 18 / 90,019 | 276,736.60 | 465,094 | 968.946 | 96.8946% |

**Reject this substitution; restore the original cutoff mapping.** Fresh
reference controls reduce the apparent tiny improvement against the older
095704/095929 captures to effectively flat means: -0.001% / +0.011%
(-0.005 / +0.065 µs). Paired peak changes oppose each other. A different float
curve, endpoint branch and 16 more ITCM bytes have no demonstrated benefit here.
This does not reject a separately measured modulation exponential implementation.

All four screens complete 135 MIDI bursts, one Pattern file cycle and 960,000
captured frames without capture errors. Sampled stream underruns/console drops
and final USB-drop/ISR-log counters are zero. Evidence:
`logs/stereo-0-ladder-20260928-{105147,105412,105856,110121}.{log,json}`,
`logs/cutoff-exp2{,-reference}-state.json`, all three builds/images/symbols/
disassemblies, eight-test output, numerical probe, `cutoff-exp2-callers.json`
and `cutoff-exp2-candidate.patch`. Source and experimental test are restored.
Earlier breaches, console-input attribution, full capacity/soak, runtime-memory,
physical/listening and active-import gates remain open.

## 2026-09-28 — scalar modulation exponential polynomial

Trial base: `f0c3a4c`, accepted global-LFO image after rejected cutoff mapping
was restored. Replace only the moving-exponent evaluation in ModScaleCache and
the uncached matrix path with a concrete, named ITCM function. The six
voice-owned exponent/value entries, exact-zero shortcut, route accumulation,
per-slice envelope/LFO advancement and LFO-rate feedback are unchanged. Cutoff
and pitch locks still use their original libm mappings; there is no new shared
mutable state, initialization, heap or per-voice table.

The finite path covers [-64, 64], wider than the nominal eight-route cutoff
span of +/-32 octaves. Reduce to the nearest integer exponent and a residual
in [-0.5, 0.5]; evaluate the seventh-degree Taylor polynomial with seven fused
float multiply-adds, then scale by an exact binary power. IEEE binary32 is
asserted. Ordered range checks precede integer conversion, sending NaN,
infinities and all out-of-range inputs to the existing libm exp2f. Integer
powers, including unity at either signed zero, remain exact. The finite path
produces normal-range results without table reads or runtime setup.

Local CMSIS review: this Cortex-M7 build lacks the MVE/NEON vector exponential
implementation; the scalar arm_vexp_f32 fallback calls expf per element. CMSIS
linear-interpolation probes needed 2,048 intervals / 8,196 table bytes to pass
the existing 65,537-point 1.2e-7 relative-error bound. A 1,024-interval table,
including a curvature-biased variant, fails broader probes; no bound was relaxed.
The passing table would exceed remaining ITCM without a separate eviction.
These are numerical/budget preflights, not device performance trials.

136 focused matrix/voice tests pass. Existing 65,537-point cache coverage stays
unchanged. Two new tests cover 4,194,305 points across the finite interval,
integer/half-integer adjacent-float monotonicity, exact powers, signed zero,
NaN/infinities and out-of-range underflow/overflow fallback. Standalone probes
measure worst relative error 6.874718e-8 and pitch error about 0.000119 cents;
these are host numerical sweeps, not an exhaustive target FPU sweep or listening
acceptance. The unchanged tolerance is 1.2e-7.

All three builds pass. Linked ModulationExp2 is 236 bytes, including constants,
at normal 0xbd18, detail OFF 0xbd74 and detail ON 0xc30c. Each has seven vfma.f32
instructions, no fmaf/memcpy calls, no separately emitted QSPI clone and only
the explicit exceptional-domain branch to libm. Startup audits reach 183
functions from 29 roots without early use of the new function. The existing
unreachable register_tm_clones indirect branch remains; this is a linked
call-path audit rather than a proof of arbitrary indirect control flow.

| Build | ITCM | Static DTCM | AXI | QSPI load |
|---|---:|---:|---:|---:|
| Normal | 59,704 | 62,200 | 515,040 | 389,512 |
| Detail OFF | 59,832 | 62,200 | 516,104 | 392,472 |
| Detail ON | 59,624 | 62,200 | 520,520 | 395,736 |

Static RAM is unchanged; ITCM grows 232 / 240 / 232 bytes including call-site
and veneer changes. All configurations fit the 64 KiB ITCM limit. QSPI load
includes the ITCM initialization image.

Candidate SHA256 (`modulation-exp2`; frontend unchanged):

- Detail OFF: `a67375d372df483e6c262f026fd5d8239418ff05a007e6c71640d2c7b8c26e9f`.
- Normal: `858604e01a4c77f48d0587993c2e93fd1477300dc96f09fae2ac9bddc52d6a34`.
- Detail ON: `f13ef0063a7987a937cde6753a1c5363cf9575b2c9f6f182b82afff067b171b5`.

Use the same combined ladder detail-OFF workload, including moving modulation
and internal capture up to its 20-second limit. Active USB import is excluded.
Fresh reference controls immediately precede this trial, using accepted image
`6aeb791f294aa1a456ae03d3a0109e41d8d3afc4f3c241d136eafdbe55a2246f`.

| Image / run | Duration | Windows / blocks | Mean cycles | Peak cycles | Peak µs | Deadline |
|---|---:|---:|---:|---:|---:|---:|
| Fresh reference first | 90.417 s | 18 / 90,029 | 276,755.32 | 422,602 | 880.421 | 88.0421% |
| Fresh reference repeat | 90.285 s | 18 / 90,019 | 276,736.60 | 465,094 | 968.946 | 96.8946% |
| Polynomial first | 90.174 s | 18 / 90,023 | 277,531.48 | 458,713 | 955.652 | 95.5652% |
| Polynomial repeat | 90.316 s | 18 / 90,032 | 277,524.40 | 435,872 | 908.067 | 90.8067% |

**Reject this polynomial and restore the libm mapping.** Mean callback cycles
rise 0.280% / 0.285% (1.617 / 1.641 µs), with opposing paired peak changes.
Numerical accuracy and removal of the normal-path far call do not demonstrate
an overall speed gain. These measurements do not isolate arithmetic cost from
image layout or small downstream numerical changes; no cause is asserted.
This result applies to this seven-FMA implementation, not every approximation.

Both candidate screens complete 135 MIDI bursts, one Pattern file cycle and
960,000 captured frames without capture errors. Sampled stream underruns/console
drops and final USB-drop/ISR-log counters are zero. Evidence:
`logs/stereo-0-ladder-20260928-{110945,111210}.{log,json}`,
`logs/modulation-exp2-state.json`, 136-test output, all three builds/images/
symbols/disassemblies and startup audits, numerical probes and
`modulation-exp2-candidate.patch`. Fresh reference captures are
`logs/stereo-0-ladder-20260928-{105856,110121}.{log,json}`.
Experimental source, build wiring and tests are restored; libm and its retained
ITCM table remain active. Earlier breaches, console-input attribution, full
capacity/soak, runtime-memory, physical/listening and active-import gates remain open.

## 2026-09-28 — bounded LFO sine polynomial

Trial base: `13c8c18`, accepted global-LFO image after the rejected modulation
exponential was restored. Change only the shared LfoSine implementation used by
global and voice LFOs. Their phase, delay/fade, retrigger/free-run, pitch-follow,
rate-feedback and slice cadence remain unchanged. The concrete named ITCM
function reduces wrapped radians [0, 2*pi] to [-pi/2, pi/2], evaluates a
ninth-degree Taylor polynomial using four fused multiply-adds and clamps to
the existing [-1, 1] source range. Other inputs use the existing CMSIS fallback;
this does not extend CMSIS's valid input domain or define its NaN/infinity
behavior. The normal runtime call sites supply bounded phase-derived radians.
No new mutable state, tables, allocation or initialization is introduced.

The vendored CMSIS implementation uses a 512-interval sine table and linear
interpolation. Keep its code and accepted ITCM table placement unchanged for
this isolated calculation trial, including fallback calls. Do not infer that
accuracy alone justifies replacing CMSIS.

140 focused LFO/global-LFO/voice tests pass. The original 16,385-point sine
reference test retains its 3e-5 absolute-error bound. New coverage checks
4,194,305 points over the wrapped phase, finite/bounded output, adjacent floats
at all quadrant boundaries, exact quadrant outputs and unchanged CMSIS fallback
for representative finite inputs outside the wrapped range. The new tighter
sweep bound is 4e-6. A standalone host probe measures maximum absolute error
3.571854e-6 against double sine. This is numerical evidence, not a target-wide
FPU sweep, musical-response or listening acceptance.

All three builds pass. Linked LfoSine occupies 208 ITCM bytes including constants,
at normal 0xbd18, detail OFF 0xbd74 and detail ON 0xc30c. The bounded path has
four vfma.f32 instructions and no library calls; the explicit fallback still
branches to arm_sin_f32 in QSPI. Startup audits reach 183 functions from 29
roots without early LfoSine use. Runtime DSP initialization remains after
InitItcm. No read-only table or vendor code is relocated by this trial.

| Build | ITCM | Static DTCM | AXI | QSPI load |
|---|---:|---:|---:|---:|
| Normal | 59,680 | 62,200 | 515,040 | 389,456 |
| Detail OFF | 59,800 | 62,200 | 516,104 | 392,416 |
| Detail ON | 59,600 | 62,200 | 520,520 | 395,744 |

ITCM grows exactly 208 bytes in each image; static RAM is unchanged. QSPI load
includes the ITCM initialization image. Every build fits the 64 KiB ITCM limit.

Candidate SHA256 (`sine-polynomial`; frontend unchanged):

- Detail OFF: `c4c501eb392aefbb7ea1af847b741229570d2ad15e74b24e5e5d5c235af6efc7`.
- Normal: `6ce967d0a06130914765884015526a46e68536616853b54acd516125cc9de3ba`.
- Detail ON: `46f26461847aae951d70fd10e8e021e82a1248b2ca5a290f23210ad54addec74`.

Use the same combined ladder detail-OFF workload, with both sine voice LFOs,
modulation, sequencing and internal capture up to its 20-second limit. Active
USB import is excluded. Reference controls use the unchanged accepted image
`6aeb791f294aa1a456ae03d3a0109e41d8d3afc4f3c241d136eafdbe55a2246f`.

| Image / run | Duration | Windows / blocks | Mean cycles | Peak cycles | Peak µs | Deadline |
|---|---:|---:|---:|---:|---:|---:|
| Reference first | 90.417 s | 18 / 90,029 | 276,755.32 | 422,602 | 880.421 | 88.0421% |
| Reference repeat | 90.285 s | 18 / 90,019 | 276,736.60 | 465,094 | 968.946 | 96.8946% |
| Sine polynomial first | 90.410 s | 18 / 90,025 | 277,603.65 | 465,201 | 969.169 | 96.9169% |
| Sine polynomial repeat | 90.392 s | 18 / 90,027 | 277,597.64 | 452,988 | 943.725 | 94.3725% |

**Reject this polynomial; restore the CMSIS wrapper.** Mean callback cycles rise
0.307% / 0.311% (1.767 / 1.794 µs), with opposing paired peak changes. The worst
candidate peak is essentially the same as the worst reference. Numerical error
is small, but neither that nor eliminating the bounded-path QSPI call establishes
a whole-callback improvement. Arithmetic, image layout and downstream numerical
effects are not isolated by this comparison; no specific cause is asserted.

Both screens complete 135 MIDI bursts, one Pattern file cycle and 960,000
captured frames without capture errors. Sampled stream underruns/console drops
and final USB-drop/ISR-log counters are zero. Evidence:
`logs/stereo-0-ladder-20260928-{111937,112201}.{log,json}`,
`logs/sine-polynomial-state.json`, 140 focused tests (including the final
16-test voice-LFO run), all three builds/images/symbols/disassemblies/startup
audits, the standalone probe and `sine-polynomial-candidate.patch`.
Reference captures: `logs/stereo-0-ladder-20260928-{105856,110121}.{log,json}`.
Experimental source, tests and build wiring are restored; the accepted CMSIS
sine table remains ITCM. Earlier breaches, console-input attribution, capacity/
soak, runtime-memory, physical/listening and active-import gates remain open.

## 2026-09-28 — voice-LFO sample-rate limits cache

Trial base: `693bdd0`, accepted global-LFO image after the rejected sine
polynomial was restored. The callback-owned VoiceLfo already stores derived
minimum/maximum rate increments and the normalized sample-rate key. Refresh
those two increments only on first configuration or an actual sample-rate
change. Pitch-follow or settings changes still recompute their dependent rate,
delay/fade and waveform values; Start still resets phase/age/seed as before.
No new state, cross-domain cache, destination hold or rate rounding is added.
The existing whole-configuration match remains the first early exit.

121 focused voice-LFO/voice tests pass. New coverage compares a reused voice
with a fresh one over normalized zero, repeated and changed sample rates,
changed followed pitches and both active rate clamps. Existing tests cover
held-voice settings updates, exact rate progression, retrigger/free-run, age,
sync changes and modulation limits. Python formatting/lint and syntax checks
cover the benchmark extension.

All three builds pass. Linked Configure grows from 624 to 684 bytes. Its two
limit divisions are bypassed on same-rate configuration changes: for example,
normal-image 0x9da compares the old and new rates, branching to the divisions
at 0x88e only on a change; the equal path reaches 0x808. The actual Hz division
still runs when required. Static emitted double-divide sites fall from four to
three because the compiler also changes branch sharing; this count alone is
not a runtime speed claim. The whole-configuration cache-hit path bypassed
these divisions in the reference too.

| Build | ITCM | Static DTCM | AXI | QSPI load |
|---|---:|---:|---:|---:|
| Normal | 59,536 | 62,200 | 515,040 | 389,320 |
| Detail OFF | 59,656 | 62,200 | 516,104 | 392,280 |
| Detail ON | 59,448 | 62,200 | 520,520 | 395,608 |

Static RAM is unchanged. Total ITCM grows 64 / 64 / 56 bytes including layout;
all three builds fit the 64 KiB cap. Existing startup/placement contracts stay
unchanged; no library code or table moves.

Candidate SHA256 (`lfo-limits`; frontend unchanged):

- Detail OFF: `7ed887d1c980edf0f28df399599c0b8ab625726b96c5a0d3f3687523cf9183f7`.
- Normal: `fe39143798aba036caa9a40c3dde20c528f8cbab193e10838c5bc0e5cdae2d16`.
- Detail ON: `2e2e3bb35384adba8508ebe898e23d10b34b01662edbebac4fd742496d906b9e`.

Add optional `--lfo-pitch-follow` to the bench script, default OFF. It sends the
existing wire field, checks every LFO's returned `follow` value and records the
flag and scenario text in the capture. Both reference and candidate use it ON,
with changing 60/64/67 MIDI notes, Mono fallback and the existing combined ladder
workload. This exercises configuration misses beyond the previous fixed-pitch
LFO scenario. Run fresh controls; do not compare these means with pitch-follow
OFF captures. Internal capture stops at its existing 20-second limit; active
USB import and physical MIDI input are not covered.
Reference image: `6aeb791f294aa1a456ae03d3a0109e41d8d3afc4f3c241d136eafdbe55a2246f`.

| Image / run | Duration | Windows / blocks | Mean cycles | Peak cycles | Peak µs | Deadline |
|---|---:|---:|---:|---:|---:|---:|
| Pitch-follow reference first | 90.365 s | 18 / 90,028 | 276,859.35 | 458,708 | 955.642 | 95.5642% |
| Pitch-follow reference repeat | 90.437 s | 18 / 90,029 | 276,836.87 | 461,500 | 961.458 | 96.1458% |
| Limits cache first | 90.223 s | 18 / 90,025 | 277,340.80 | 426,172 | 887.858 | 88.7858% |
| Limits cache repeat | 90.434 s | 18 / 90,030 | 277,370.37 | 460,413 | 959.194 | 95.9194% |

**Reject the cache change; retain the optional benchmark flag.** Whole-callback
means rise 0.174% / 0.193% (1.003 / 1.111 µs) despite skipping the intended
same-rate limit divisions. Both observed peaks fall, but the worst is nearly
unchanged (96.15% to 95.92%); two short screens do not establish dependable tail
headroom. The extra code is not justified by this evidence. This does not
remove the existing whole-configuration cache or change rate/clamp semantics.

All four screens complete 135 MIDI bursts, one Pattern file cycle and 960,000
captured frames without capture errors. Every configured LFO reads back follow=1.
Sampled stream underruns/console drops and final USB-drop/ISR-log counters are
zero. Evidence: `logs/stereo-0-ladder-20260928-{112723,112948,113406,113631}.{log,json}`,
`logs/lfo-limits{,-reference}-state.json`, 121-test output, Python checks, all
three candidate builds/images/symbols/disassemblies and extracted Configure
bodies, `lfo-limits-baseline-configure.txt` and `lfo-limits-candidate.patch`.
Source and experimental test are restored; script default remains pitch-follow
OFF. Earlier breaches, console-input attribution, capacity/soak, runtime-memory,
physical/listening and active-import gates remain open.

## 2026-09-28 — Mono held-key capacity count

Trial base: `48cf101`, accepted global-LFO image after rejected LFO-limit caching
was restored. Replace MonoHeldKeys::Available's up-to-64-key scan with one
callback-owned byte counting entries whose velocity is nonzero. Init resets it;
Add increments only when a nonzero-velocity key occupies a free slot; Remove
and Clear decrement only for occupied entries actually removed. Full refusal,
zero velocity, repeat clear, top-key age and fallback flags retain their behavior.
The count fits existing alignment padding: no RAM growth.

This is a current occupancy count, not one stale Boolean captured per flush.
TriggerBatch calls admitted immediately after each accepted request, before
calling describe for the next request; that admission updates the count.
Later descriptions therefore see earlier admissions in the same batch. No
second writer, atomic, heap, lock or cross-domain snapshot is introduced.

22 focused tests pass: three new ledger tests plus nineteen live-note tests.
They cover 64-entry capacity, refusal identity, filtered release/refill,
selective/repeated clear, reset, zero velocity and surviving fallback identity.
Existing tests exercise routed Mono admission, complete refusal, overflow
release and map/policy changes. Full-ledger correctness is host-tested; the
combined device workload does not hold all 64 ledger entries simultaneously.

All three builds pass. In each linked live TriggerBatch, availability is one
byte load and comparison with 63, replacing the capacity scan; Add and release
searches remain bounded loops. The concrete LiveNoteRuntime::Drain remains in ITCM
(2,640 bytes); live TriggerBatch template instances retain their existing QSPI
placement. The DTCM live-note runtime remains 51,848 bytes, with total static
DTCM unchanged at 62,200 bytes. No startup or library-placement change is made.

| Build | ITCM | Static DTCM | AXI | QSPI load |
|---|---:|---:|---:|---:|
| Normal | 59,488 | 62,200 | 515,040 | 389,240 |
| Detail OFF | 59,600 | 62,200 | 516,104 | 392,200 |
| Detail ON | 59,408 | 62,200 | 520,520 | 395,560 |

Total ITCM changes +16 / +8 / +16 bytes including layout. All builds fit 64 KiB.

Candidate SHA256 (`mono-capacity`; frontend unchanged):

- Detail OFF: `a6e4fc483fea583f9ff0eb651d294615812cabc19399b9c4407d4bb68cc0ad97`.
- Normal: `af5303a77fe55efc7eb9d29dfb2e0a40057e57f6b53a734b52c5b6f83c4809db`.
- Detail ON: `af3f2d3ab0f26ec3cbf9c5ba7c4e5246d72277746db57cce1b9607a9602a791a`.

Use the combined ladder detail-OFF workload with pitch-follow ON, matching the
fresh LFO-trial controls. It includes 60/64/67 Mono fallback bursts, modulation,
arp and internal capture up to 20 seconds. Active USB import and physical MIDI
input are excluded. Reference remains
`6aeb791f294aa1a456ae03d3a0109e41d8d3afc4f3c241d136eafdbe55a2246f`.

| Image / run | Duration | Windows / blocks | Mean cycles | Peak cycles | Peak µs | Deadline |
|---|---:|---:|---:|---:|---:|---:|
| Pitch-follow reference first | 90.365 s | 18 / 90,028 | 276,859.35 | 458,708 | 955.642 | 95.5642% |
| Pitch-follow reference repeat | 90.437 s | 18 / 90,029 | 276,836.87 | 461,500 | 961.458 | 96.1458% |
| Capacity count first | 90.261 s | 18 / 90,021 | 277,310.46 | 457,753 | 953.652 | 95.3652% |
| Capacity count repeat | 90.270 s | 18 / 90,026 | 277,304.33 | 469,365 | 977.844 | 97.7844% |

**Reject the occupancy count; restore the bounded scan.** Whole-callback means
rise 0.163% / 0.169% (0.940 / 0.974 µs), with mixed paired peaks and a higher
worst peak. The linked capacity check is smaller, but this workload does not
establish a net gain after the added maintenance and image-layout changes.
Their individual contributions are not isolated. A future full-ledger pressure
experiment would need its own matched controls; these results do not measure
that case. Caching one availability Boolean per batch would be incorrect because
earlier admissions can fill the ledger before later descriptions.

Both screens complete 135 MIDI bursts, one Pattern file cycle and 960,000
captured frames without capture errors. Sampled stream underruns/console drops
and final USB-drop/ISR-log counters are zero. Evidence:
`logs/stereo-0-ladder-20260928-{114402,114627}.{log,json}`,
`logs/mono-capacity-state.json`, 22 focused tests, all three builds/images/symbols/
disassemblies, `mono-capacity-availability-code.json` and
`mono-capacity-candidate.patch`. Reference captures are
`logs/stereo-0-ladder-20260928-{112723,112948}.{log,json}`.
Experimental source and tests are restored. Earlier deadline breaches and
capacity/soak, console-input attribution, physical/listening and active-import
gates remain open.

## 2026-09-28 — committed sequence-release summary

Trial base: `52a72e7`, accepted global-LFO image after rejected Mono occupancy
count was restored. Replace the per-block sixteen-Track scan for disabled or
nonmelodic playback rows with a transport-owned uint16_t summary. This is a
release mask, not merely a mute mask. Its source is PlaybackPattern: the active
working copy or the foreground-frozen Song slot. Refresh at Init, full committed
Pattern copies, Song-entry installation and explicit Pattern slot changes.
Lock-only publications do not affect row flags. Pending editor revisions and
PatternEpoch are not cache keys; ordinary mute edits can leave the epoch intact.
The callback consumes the summary at the same pre-Tick point as the old scan.

65 focused tests pass: 48 transport, seven Song playback and ten Pattern exchange.
New assertions cover pending mute/melodic changes through the existing step
boundary, an unchanged epoch, replacement before/after its commit, reset, Song
section/stop, install, stopped and queued launch, and cancellation. Source data
and derived mask have the same callback owner; no new mailbox, lock or heap use.

All three builds pass. Each linked drain reads the mask with one halfword load
(normal 0x8a16, detail-OFF 0x8a46, detail-ON 0x8e66) instead of the row scan.
It still performs the existing voice release work. The uint16_t fits alignment
padding: the transport remains 87,024 bytes and total static RAM is unchanged.
Normal/detail-OFF driver stack reservation remains 1,036 bytes; detail-ON uses
1,068 bytes. No vendor code/table placement or pre-ITCM startup call changes.

| Build | ITCM | Static DTCM | AXI | QSPI load |
|---|---:|---:|---:|---:|
| Normal | 59,416 | 62,200 | 515,040 | 389,504 |
| Detail OFF | 59,536 | 62,200 | 516,104 | 392,464 |
| Detail ON | 59,968 | 62,200 | 520,520 | 395,808 |

Total ITCM changes -56 / -56 / +576 bytes including compiler layout/inlining.
All configurations fit the 64 KiB limit.

Candidate SHA256 (`sequence-mask`; frontend unchanged):

- Detail OFF: `30a736fabfca5a096a698b9d397a4b841706dd7e4877764b1be1569ce2044289`.
- Normal: `ed9badaddb999990f11459721632e5af6c986be59c22f978d35c992695d46b1b`.
- Detail ON: `6f1536e20bbbbe8c992635a4189145ea480c953a62d7e3404fe3783531684c7c`.

Matched combined ladder workload uses pitch-follow ON, MIDI fallback bursts,
arp/modulation, Pattern file cycling and internal capture to its 20-second cap.
Active USB import and physical input/listening are excluded. Reference remains
`6aeb791f294aa1a456ae03d3a0109e41d8d3afc4f3c241d136eafdbe55a2246f`,
with captures `logs/stereo-0-ladder-20260928-{112723,112948}.{log,json}`.

| Image / run | Duration | Windows / blocks | Mean cycles | Peak cycles | Peak µs | Deadline |
|---|---:|---:|---:|---:|---:|---:|
| Pitch-follow reference first | 90.365 s | 18 / 90,028 | 276,859.35 | 458,708 | 955.642 | 95.5642% |
| Pitch-follow reference repeat | 90.437 s | 18 / 90,029 | 276,836.87 | 461,500 | 961.458 | 96.1458% |
| Release summary first | 90.168 s | 18 / 90,026 | 281,176.11 | 471,523 | 982.340 | 98.2340% |
| Release summary repeat | 90.112 s | 18 / 90,030 | 281,137.61 | 473,138 | 985.704 | 98.5704% |

**Reject this summary; restore the playback-row scan.** Callback means rise
1.559% / 1.554% (8.993 / 8.960 µs), and both observed peaks worsen. Replacing
the scan is verified, but generated code/layout changes and the added commit
work are not independently attributed. This comparison establishes no net
benefit. A future revision must still derive from committed playback rows;
pending revision or PatternEpoch alone remains an invalid shortcut.

Both screens complete 135 MIDI bursts, one Pattern file cycle and 960,000
captured frames without capture errors. Sampled stream underruns/console drops
and final USB-drop/ISR-log counters are zero. Evidence:
`logs/stereo-0-ladder-20260928-{115355,115620}.{log,json}`,
`logs/sequence-mask-state.json`, 65 focused tests, all three builds/images/symbols/
disassemblies, extracted drain bodies and `sequence-mask-candidate.patch`.
Source and experimental tests are restored. Earlier deadline breaches and
capacity/soak, console-input attribution, physical/listening and active-import
gates remain open.

## 2026-09-28 — inline voice-LFO idle paths

Trial base: `13b33de`, accepted global-LFO image after rejected sequence-release
summary was restored. Split VoiceLfo::Advance into an always-inline guard/age
wrapper and one named noinline ITCM AdvanceActive. Zero frames return the current
value without advancing phase/age; nonzero disabled calls still advance saturated
note age then return zero. Enabled calls retain the same phase, rate-feedback,
delay/fade, random and per-slice destination behavior. No cached destination or
sample-rate arithmetic change is included.

121 focused tests pass: fifteen voice-LFO and 106 voice tests. The new case
preserves disabled note age through a settings enable and repeated zero-frame
calls, checking unchanged phase/value before advancing again. There is no
supported user "off" waveform: protocol validation accepts waves 0–4, and zero
rate clamps to 0.01 Hz. Disabled evaluation applies internally to unsupported
settings. The VoiceManager API permits zero active frames when a voice starts
after a slice, but the current chronological sequencer driver sets new voice
start offsets to zero. The combined workload measures active-LFO overhead, not
full disabled-state capacity or an established frequent zero-frame case. Any claim about that special case would need a separate fixture.

The initial build let GCC inline the entire active body twice, increasing ITCM
960 bytes. That image was not flashed or timed. After explicit noinline on the
active helper, all three final ELFs contain exactly one 644-byte AdvanceActive
at 0x504 and a 1,208-byte TickModulation in ITCM; the latter contains the two
conditional calls and inline idle guards. No QSPI LFO clone is emitted. No
startup call ordering, vendor routine or read-only table changes.

| Build | ITCM | Static DTCM | AXI | QSPI load |
|---|---:|---:|---:|---:|
| Normal | 59,536 | 62,200 | 515,040 | 389,320 |
| Detail OFF | 59,656 | 62,200 | 516,104 | 392,280 |
| Detail ON | 59,456 | 62,200 | 520,520 | 395,608 |

Total ITCM grows 64 bytes in each configuration; static RAM is unchanged.
All configurations fit the 64 KiB limit.

Candidate SHA256 (`lfo-idle`; frontend unchanged):

- Detail OFF: `19ba79af1cc7e76bdf590b601ff33161cd9bf43fe608145a170f58393d9de70c`.
- Normal: `b1d045735ec1dee9ec3706e98a12c8ff218c2239fe34cf056ba0beddd80da48a`.
- Detail ON: `19cbd8f9933ac101f8e7c8e13b3089fe5910949dd20d2b02addf8cd4449a473f`.

Use the matched combined ladder workload with pitch-follow ON, both sine LFOs,
MIDI fallback bursts, arp/modulation, Pattern file cycling and internal capture
up to its 20-second cap. Active USB import and physical input/listening are
excluded. Reference remains
`6aeb791f294aa1a456ae03d3a0109e41d8d3afc4f3c241d136eafdbe55a2246f`,
with fresh captures `logs/stereo-0-ladder-20260928-{120942,121207}.{log,json}`.
The fresh means differ from the earlier pitch-follow controls by less than
0.016%, checking for drift before deciding on this small effect.

| Image / run | Duration | Windows / blocks | Mean cycles | Peak cycles | Peak µs | Deadline |
|---|---:|---:|---:|---:|---:|---:|
| Fresh reference first | 90.319 s | 18 / 90,028 | 276,817.56 | 461,227 | 960.890 | 96.0890% |
| Fresh reference repeat | 90.242 s | 18 / 90,024 | 276,834.33 | 424,036 | 883.408 | 88.3408% |
| Idle split first | 90.251 s | 18 / 90,029 | 277,276.55 | 454,219 | 946.290 | 94.6290% |
| Idle split repeat | 90.271 s | 18 / 90,024 | 277,288.80 | 465,756 | 970.325 | 97.0325% |

**Reject the split; restore the existing ITCM Advance.** Whole-callback means
rise 0.166% / 0.164% (0.956 / 0.947 µs), with mixed paired peaks and a higher
worst candidate peak. The inline guard behavior is verified, but the common
active workload shows no benefit. This does not establish the cost of a future
supported disabled-LFO mode. Inlining, register allocation and layout effects
are not independently attributed by this whole-image comparison.

All four screens complete 135 MIDI bursts, one Pattern file cycle and 960,000
captured frames without capture errors. Sampled stream underruns/console drops
and final USB-drop/ISR-log counters are zero. Evidence:
`logs/stereo-0-ladder-20260928-{120322,120547,120942,121207}.{log,json}`,
`logs/lfo-idle{,-reference}-state.json`, 121 focused tests, all three final
builds/images/symbols/disassemblies, `lfo-idle-linked-audit.json` and
`lfo-idle-candidate.patch`. Untimed initial inlined images are archived separately
as `lfo-idle-inlined-*`. Source and experimental test are restored. Earlier
breaches and capacity/soak, console-input attribution, physical/listening and
active-import gates remain open.

## 2026-09-28 — bounded arp insertion with original tie ordering

Trial base: `0ec9ee6`, accepted global-LFO image after rejected LFO idle paths
were restored. The scheduler supplies a sorted prefix of at most 64 events;
ArpRuntime appends at most one event per Track, at most sixteen. TryMergeArpEvents
inserts only that tail when all frame/Track keys are unique. First scan adjacent
prefix keys and lower-bound-search the prefix for each appended key. On any tie,
return false without writing, and run the original comparator/sort on the
original input. Tail keys are unique because each comes from a different Track.
The zero-tail path leaves the scheduler order untouched.

A plain stable insertion candidate was built but not flashed or timed: changing
relative equal-key order can change Mono/voice admission winners. Preserving
existing behavior takes priority over removing every sort. The final candidate
uses the original ordering even on four-lane chords and simultaneous arp/sequence
keys. Unique keys have one total order, so insertion matches the old sort exactly.

43 focused tests pass: two merge, five arp-runtime, five arpeggiator and 31
scheduler tests. The merge sweep checks 640 prefix/tail/seed combinations through
64+16 capacity, empty cases, unchanged tie input, insertion and fallback paths,
all event/lock fields, and untouched sentinel/trailing records. Existing tests
cover arp timing, modes, gate identity, launch boundaries, retriggers and sorting.

All three builds pass. The helper and lower-bound search inline into the concrete
ITCM driver; no out-of-line merge/lookup clone is emitted. Address-to-source
checks of every linked driver call identify no call from the new header in any
configuration, including no memcpy/memmove helper for event shifts. Original
sort helpers remain available for fallback. The driver retains its existing
1,036-byte normal/detail-OFF stack reservation; no second event array is added.
Static RAM is unchanged, as are startup/vendor/table placement contracts.

| Build | ITCM | Static DTCM | AXI | QSPI load |
|---|---:|---:|---:|---:|
| Normal | 59,984 | 62,200 | 515,040 | 389,768 |
| Detail OFF | 60,104 | 62,200 | 516,104 | 392,728 |
| Detail ON | 59,456 | 62,200 | 520,520 | 396,016 |

Total ITCM grows 512 / 512 / 64 bytes including compiler layout/inlining.
All configurations fit the 64 KiB limit.

Candidate SHA256 (`arp-merge`; frontend unchanged):

- Detail OFF: `a3a1ff58a035b07a3c049680d8f2a0d6d184956f8487104271cd1c76a8b6a28d`.
- Normal: `07056b9221eb0c582d1f5f4da79bfc57fece83db2e38ce5f1310d508db1706b6`.
- Detail ON: `510b8a3eb43f35e4ab91a09f04095618440be3997687b876d49113da51b9ed12`.

Use the matched combined ladder workload with pitch-follow ON, MIDI fallback
bursts, arp/modulation, Pattern file cycling and internal capture to its 20-second
cap. It exercises one active arpeggiator, not sixteen full held chords. The
64+16 bound is host-tested. Active USB import and physical input/listening are
excluded. Reference remains
`6aeb791f294aa1a456ae03d3a0109e41d8d3afc4f3c241d136eafdbe55a2246f`,
with fresh captures `logs/stereo-0-ladder-20260928-{120942,121207}.{log,json}`.

| Image / run | Duration | Windows / blocks | Mean cycles | Peak cycles | Peak µs | Deadline |
|---|---:|---:|---:|---:|---:|---:|
| Fresh reference first | 90.319 s | 18 / 90,028 | 276,817.56 | 461,227 | 960.890 | 96.0890% |
| Fresh reference repeat | 90.242 s | 18 / 90,024 | 276,834.33 | 424,036 | 883.408 | 88.3408% |
| Arp insertion first | 90.428 s | 18 / 90,025 | 278,040.84 | 440,267 | 917.223 | 91.7223% |
| Arp insertion repeat | 90.479 s | 18 / 90,024 | 278,023.04 | 439,169 | 914.935 | 91.4935% |

**Reject the guarded insertion; restore the original combined sort.** Means rise
0.442% / 0.429% (2.548 / 2.477 µs). The worst observed candidate peak is lower,
but the paired peaks move in opposite directions; two short screens do not
establish dependable tail savings. Extra guard work and image-layout changes
are not independently attributed. The result does not measure a sixteen-arp
burst or justify changing equal-key admission behavior to remove the fallback.

Both screens complete 135 MIDI bursts, one Pattern file cycle and 960,000
captured frames without capture errors. Sampled stream underruns/console drops
and final USB-drop/ISR-log counters are zero. Evidence:
`logs/stereo-0-ladder-20260928-{122252,122516}.{log,json}`,
`logs/arp-merge-state.json`, 43 focused tests (including the final two-test sweep),
all three builds/images/symbols/disassemblies, `arp-merge-call-audit.json` and
`arp-merge-candidate.patch`. Untimed stable-insertion prototypes are archived
as `arp-merge-stable-untimed-*`. Source and experimental header/tests are restored.
Earlier breaches and capacity/soak, console-input attribution, physical/listening
and active-import gates remain open.

## 2026-09-28 — cached arpeggiator pitch ordering

Trial base: `be473b7`; accepted global-LFO production code. Arpeggiator owns
sixteen keys in physical press order. The candidate adds sixteen sorted key
indices plus a validity flag. Clear, accepted new presses and non-latched
removals invalidate the cache; duplicate/refused presses and latched releases
leave it valid. Mode 4 reads press order directly. Other modes rebuild lazily
using the same total `(pitch, index)` ordering. Octaves, velocity settings,
step/RNG advancement and latch replacement retain their existing semantics.
Only indices are cached, not the sixty-four-note octave expansion.

43 focused tests pass: seven arpeggiator, five arp-runtime and 31 scheduler.
New coverage compares a reused chord with freshly reconstructed keys through
all six modes and three velocity modes, repeated-pitch identities, full-chord
refusal, pruning/refill, clearing and latch/mode transitions. All three firmware
builds pass. Linked Next remains in QSPI, with a cache-valid branch before its
sort; no placement change is bundled. The sixteen-Track arp object grows from
4,032 to 4,288 bytes in AXI. Static DTCM stays unchanged. Detail-image section
padding absorbs the 256-byte object growth; normal/profile AXI usage rises 256 bytes.

| Build | ITCM | Static DTCM | AXI | QSPI load |
|---|---:|---:|---:|---:|
| Normal | 59,608 | 62,200 | 515,296 | 389,424 |
| Detail OFF | 59,736 | 62,200 | 516,360 | 392,384 |
| Detail ON | 59,408 | 62,200 | 520,520 | 395,584 |

Candidate SHA256 (`arp-order`; frontend unchanged):

- Detail OFF: `91f13ca696750db3c7135885736d362778c394afe9936c00e27629ba4ad05800`.
- Normal: `c6340fd9bb61444b29f647fb3649f363efb3f6caa28c0302c0c52e07414eee45`.
- Detail ON: `da94d9c3b5ad40211556a9a72b56994314794177fd64d2e4e570b33ce5abd100`.

Matched pitch-follow-ON combined workload and fresh reference captures remain
as in the preceding arp-insertion trial. The workload exercises one active
arpeggiator, not sixteen full held chords. Full key bounds/mode transitions
are host-tested. Active USB import, physical input and listening are excluded.

| Image / run | Duration | Windows / blocks | Mean cycles | Peak cycles | Peak µs | Deadline |
|---|---:|---:|---:|---:|---:|---:|
| Fresh reference first | 90.319 s | 18 / 90,028 | 276,817.56 | 461,227 | 960.890 | 96.0890% |
| Fresh reference repeat | 90.242 s | 18 / 90,024 | 276,834.33 | 424,036 | 883.408 | 88.3408% |
| Cached order first | 90.211 s | 18 / 90,019 | 277,041.37 | 454,703 | 947.298 | 94.7298% |
| Cached order repeat | 90.299 s | 18 / 90,031 | 277,008.39 | 420,713 | 876.485 | 87.6485% |

**Reject this cache and restore the original implementation.** Mean cost rises
0.081% / 0.063% (0.466 / 0.363 µs). Both observed peaks are slightly lower, but
two short screens do not establish dependable tail savings. The larger state
and changed image layout are not independently attributed. This does not rule
out a benefit under a separate full-chord/sixteen-arp workload.

Both screens complete 135 MIDI bursts, one Pattern file cycle and 960,000
captured frames without capture errors. Sampled stream underruns/console drops
and final USB-drop/ISR-log counters are zero. Evidence:
`logs/stereo-0-ladder-20260928-{123623,123848}.{log,json}`,
`logs/arp-order-state.json`, 43 focused tests, all three builds/images/symbols/
disassemblies, `arp-order-linked-audit.json` and `arp-order-candidate.patch`.
Source and experimental tests are restored. Earlier breaches and capacity/soak,
physical/listening and active-import acceptance remain open.

## 2026-09-28 — cached primary-event frame deadlines

Trial base: `be2344a`; accepted global-LFO production code.

Each callback-owned scheduler TrackState keeps its next musical trigger tick.
The candidate stores the corresponding absolute frame alongside that tick,
using the existing TickToFrame formula without changing rounding. Every tick
assignment refreshes the frame; Init and actual tempo changes refresh all
sixteen records after rebasing the mapping. Start, Seek and Pattern replacement
reschedule through the same paths. Retrigger and queued-launch boundary
conversions remain unchanged. The per-block primary-event test becomes an
integer deadline comparison, with conversion paid when the deadline changes.

110 focused tests pass: 32 scheduler, 47 transport, seven Song playback,
fifteen tempo-follower and nine Pattern-exchange tests. New coverage changes
tempo every block, preserves noninteger swing/micro offsets, seeks and restarts
at 44.1 kHz/64 frames. Existing tests cover queued launches, retriggers, song
transitions and MIDI timing behavior. These establish event correctness, not
MIDI-servo device headroom; refreshing sixteen frames on every actual servo
rebase has a different cost distribution from stable internal clock.

All three firmware builds pass. Linked AppendRange remains in ITCM and loads
the primary deadline as a 64-bit integer before comparing it with block end.
The transport object grows 128 bytes (87,024 to 87,152) in AXI; static DTCM is
unchanged. Detail-image section padding absorbs its object growth. No startup,
math-table or vendor-placement contracts change.

| Build | ITCM | Static DTCM | AXI | QSPI load |
|---|---:|---:|---:|---:|
| Normal | 59,840 | 62,200 | 515,168 | 390,272 |
| Detail OFF | 59,960 | 62,200 | 516,232 | 393,240 |
| Detail ON | 59,760 | 62,200 | 520,520 | 396,568 |

Candidate SHA256 (`event-frames`; frontend unchanged):

- Detail OFF: `ef4f082f5efa02557bf6d0d64bcb7e97d7a0e36a842925e6dd772f6abab949f6`.
- Normal: `c5e8b9ff7e58043d62edd4d4442bbed669ccba17a4a498185b81120caf45e19e`.
- Detail ON: `b1b6728f22ab85369573ab92a2b8ac88a4e2a9fd265a0a5de6f01bcb2f531547`.

Matched pitch-follow-ON combined workload and fresh reference captures remain
as in the arp-insertion trial. The workload includes eight voices, MIDI bursts,
arp/modulation, live locks, Pattern file activity and 20-second internal capture.
External MIDI clock, active USB import and physical/listening are excluded.

Initial setup `logs/stereo-0-ladder-20260928-124506.{log,json}` failed before
any timed interval: five debug-console input bytes were dropped. Stream
underruns, USB-output drops and ISR-log attempts remained zero. Preserve
`event-frames-setup-failed-{console.log,state.json}`; reflash the identical
candidate for the timed retry. This is another instance of the open console-
input lifetime/attribution issue, not evidence that event caching caused it.

| Image / run | Duration | Windows / blocks | Mean cycles | Peak cycles | Peak µs | Deadline |
|---|---:|---:|---:|---:|---:|---:|
| Fresh reference first | 90.319 s | 18 / 90,028 | 276,817.56 | 461,227 | 960.890 | 96.0890% |
| Fresh reference repeat | 90.242 s | 18 / 90,024 | 276,834.33 | 424,036 | 883.408 | 88.3408% |
| Primary cache first | 90.366 s | 18 / 90,021 | 276,306.78 | 469,024 | 977.133 | 97.7133% |
| Primary cache repeat | 90.405 s | 18 / 90,028 | 276,316.70 | 440,004 | 916.675 | 91.6675% |

**Do not retain this candidate.** Means improve 0.185% / 0.187%
(1.064 / 1.078 µs), but both paired peaks increase, by 16.244 / 33.267 µs.
The 128-byte state and 368-byte ITCM increases have not established a capacity
benefit; external-servo cost is unmeasured. Two short peaks do not prove that
caching causes the regression, but a small mean gain alone is insufficient
for adoption here. Restore the original conversion. Any revisit needs a
separate burst and external-servo comparison, preserving these results.

Both clean screens complete 135 MIDI bursts, one Pattern file cycle and 960,000
captured frames without capture errors. Sampled stream underruns/console drops
and final USB-drop/ISR-log counters are zero. Evidence:
`logs/stereo-0-ladder-20260928-{124735,125000}.{log,json}`,
`logs/event-frames-state.json`, 110 focused tests, all three builds/images/symbols/
disassemblies, `event-frames-linked-audit.json` and `event-frames-candidate.patch`.
The separate untimed setup failure remains recorded above. Source and
experimental test are restored. Earlier deadline breaches, console-input
attribution, full-load/soak, physical/listening and active-import gates remain open.

## 2026-09-28 — cached voice gate deadlines

Trial base: `e855cef`; accepted global-LFO production code. Each callback-owned
voice caches its absolute sequencer gate frame with the scheduler mapping
revision. Init, actual tempo changes and Start advance a nonzero 64-bit mapping
identity; Seek calls Start before changing its anchor, with no intermediate
render consumer. Pattern edits and grid changes do not change the absolute
mapping. StartVoice invalidates the voice's cache on every admission. The gate
still checks each slice and uses the original FrameAtTick rounding when stale.
Hold gates remain unchanged. No source modulation or destination value is held
across slices.

230 focused tests pass: 32 scheduler, 47 transport, seven Song playback,
fifteen tempo-follower, nine Pattern-exchange, fourteen voice-group and 106
voice-manager tests. New tests check exact release frames after a tempo rebase,
seek and slot reuse, conversion counts across repeated slices, and mapping
identity across unchanged tempo and Pattern edits. Direct render accumulation
regressions continue to pass.

All three builds pass. Gate preparation inlines into the named ITCM render
slice; linked code compares the cached revision before entering frame
conversion. VoiceManager grows 128 bytes (10,232 to 10,360) in static DTCM.
The transport's eight-byte revision grows its AXI object, absorbed by section
padding. The project 64 KiB static DTCM cap retains 3,208 bytes of margin.
Startup/vendor/table placement is unchanged.

| Build | ITCM | Static DTCM | AXI | QSPI load |
|---|---:|---:|---:|---:|
| Normal | 59,648 | 62,328 | 515,040 | 389,560 |
| Detail OFF | 59,768 | 62,328 | 516,104 | 392,528 |
| Detail ON | 59,560 | 62,328 | 520,520 | 395,792 |

Candidate SHA256 (`gate-frames`; frontend unchanged):

- Detail OFF: `7605e4a767533f0f4759d49854379bae18a9e316667dd009743509a7c708c8ad`.
- Normal: `ec03cd74ecac554cb2a8b6e793161783dd03163bb812d33e9dc23ee320052d97`.
- Detail ON: `24b37203b6f92540d26855a4f1c12164f175083b6f10fa85b6418accd83d7efd`.

The ordinary combined workload uses drum rows, not musical gates. Use the
existing `--melodic` workload in place of `--mono-keys`, with all other options
unchanged: two active Tracks, four lanes each, 96-tick overlapping gates,
eight mono audio voices with Poly admission, MIDI bursts, pitch-follow,
arp/modulation, live locks, Pattern file activity and internal capture. Obtain
fresh accepted-image controls for these exact options. Internal clock only;
external-servo timing, active import, physical input/listening and soak are
not established by this comparison.

Reference detail-OFF SHA256:
`6aeb791f294aa1a456ae03d3a0109e41d8d3afc4f3c241d136eafdbe55a2246f`.
Candidate screens ran first, followed by a clean flash of that accepted image
and two controls. Each uses the same melodic command/options and frontend.

| Image / run | Duration | Windows / blocks | Mean cycles | Peak cycles | Peak µs | Deadline |
|---|---:|---:|---:|---:|---:|---:|
| Melodic reference first | 90.599 s | 18 / 90,029 | 278,182.27 | 420,051 | 875.106 | 87.5106% |
| Melodic reference repeat | 90.739 s | 18 / 90,026 | 278,192.25 | 452,340 | 942.375 | 94.2375% |
| Gate cache first | 90.551 s | 18 / 90,029 | 280,181.76 | 448,696 | 934.783 | 93.4783% |
| Gate cache repeat | 90.817 s | 18 / 90,024 | 280,196.51 | 453,951 | 945.731 | 94.5731% |

**Reject the gate cache; restore the original calculation.** Both means rise
0.719% / 0.720% (4.166 / 4.176 µs), and both paired peaks worsen. The extra
revision checks, Voice stride change (992 to 1,008 bytes) and compiled layout
are not independently attributed; this comparison does not establish which
one caused the regression. The cache passes exact-timing tests but does not
justify its additional DTCM in the tested gated workload.

All four screens complete 71 MIDI bursts, one Pattern file cycle and 960,000
captured frames without capture errors. Sampled stream underruns/console drops
and final USB-drop/ISR-log counters are zero. Final voice counts can fall to
two after the timed eight-voice workload as gates expire. Evidence:
`logs/stereo-0-ladder-20260928-{125736,125951,130410,130625}.{log,json}`,
`logs/gate-frames{,-reference}-state.json`, 230 focused tests, all three candidate
builds/images/symbols/disassemblies, `gate-frames-linked-audit.json` and
`gate-frames-candidate.patch`. Source and experimental tests are restored.
Earlier breaches, full-load/soak, external MIDI timing, physical/listening and
active-import acceptance remain open.

## 2026-09-28 — foreground source-fade frame preparation

Trial base: `9fdfa1c`; accepted global-LFO production code. SampleRef/metadata
retain raw milliseconds. Foreground trigger preparation converts requested
fade-in, fade-out and crossfade lengths to source frames. Every preparation API
receives the actual engine rate explicitly for records whose native rate is
zero; a nonzero native rate takes precedence. The prepared trigger carries
only frame counts, not a duplicate millisecond/cache-valid representation.
Engine rate is fixed for the engine lifetime.

Voice admission still validates the final region and loop after locks, clamps
crossfade overlap to the existing minimum/maximum/half-loop/headroom limits,
computes the ramp step, limits initial fade-in to the crossfade resume point,
and suppresses fade-out when crossfade is active. The old shared crossfade API
and callback now use the same extracted clamp helper. No PCM or storage format
changes, live settings reownership or once-per-block modulation holds occur.

307 focused Daisy tests pass: 44 Instrument, eighteen live-Instrument, nineteen
live-note runtime, twelve prepared-map, 82 loader, 106 voice-manager, thirteen
voice-group and thirteen fade tests. Six shared crossfade tests also pass.
New tests cover native/fallback rates, saturation, capped requests, final-region
changes after preparation and valid two/three-frame crossfades. Existing audio
and map tests retain source pairing, channel selection, loop and snapshot behavior.

All three builds pass. Linked InitSource has zero 64-bit division call sites,
down from three; clamps/ramp work remain. The ordinary workload enables 20 ms
crossfades but leaves fade-in/out at zero, so it exercises crossfade conversion
removal, not every former division site. The before-function audit uses the
unchanged InitSource in archived arp-order images; no arp code is retained.

The ARM ABI probe finds VoiceSampleParams grows 76 to 80 bytes, but derived
VoiceTriggerParams grows **312 to 328** because of alignment. PreparedOscillator
grows 10,264 to 10,776; PreparedTrack 20,552 to 21,576; the map 328,832 to 345,216.
That is 16,384 more SDRAM bytes per map, 65,536 across four copies, and sixteen
more bytes materialized per layer. Static DTCM is unchanged; normal/profile AXI
grows 64 bytes. The whole-workload comparison must include this traffic cost.

| Build | ITCM | Static DTCM | AXI | QSPI load |
|---|---:|---:|---:|---:|
| Normal | 59,232 | 62,200 | 515,104 | 389,408 |
| Detail OFF | 59,352 | 62,200 | 516,168 | 392,376 |
| Detail ON | 59,152 | 62,200 | 520,520 | 395,704 |

Candidate SHA256 (`prepared-fades`; frontend unchanged):

- Detail OFF: `1086a1b5dd30530e226a9466ded60939b93523dbe4834b808cb151beae80687d`.
- Normal: `6ed6d478ca0e0268f6f92c5945a7e55d5e747e797c7bc131b0a06d7764302a63`.
- Detail ON: `152aaba3cfe2443481eb609a886614ac8901d7bba9f440aedad174143a6a2d84`.

Use the original combined Mono-key workload with pitch-follow ON, eight voices,
arp/modulation, live locks, Pattern file activity and capped internal capture.
External MIDI clock, active import and physical/listening acceptance are excluded.

Fresh reference detail-OFF SHA256:
`6aeb791f294aa1a456ae03d3a0109e41d8d3afc4f3c241d136eafdbe55a2246f`.
Candidate screens precede a clean accepted-image flash and two matched controls.

| Image / run | Duration | Windows / blocks | Mean cycles | Peak cycles | Peak µs | Deadline |
|---|---:|---:|---:|---:|---:|---:|
| Fresh reference first | 90.241 s | 18 / 90,025 | 276,803.40 | 467,736 | 974.450 | 97.4450% |
| Fresh reference repeat | 90.473 s | 18 / 90,023 | 276,747.73 | 451,259 | 940.123 | 94.0123% |
| Prepared fades first | 90.417 s | 18 / 90,030 | 280,940.14 | 464,906 | 968.554 | 96.8554% |
| Prepared fades repeat | 90.244 s | 18 / 90,023 | 280,999.50 | 418,889 | 872.685 | 87.2685% |

**Reject foreground fade preparation in this record layout.** Means rise
1.494% / 1.536% (8.618 / 8.858 µs). Both observed peaks are lower, but two
short captures do not establish dependable tail savings against the mean
regression and additional record traffic. Extra SDRAM copying, address/layout
changes and compiler effects are not separately attributed. Removing arithmetic
alone is not a measured win. Restore raw trigger fields and callback conversion;
any revisit should follow compact prepared records and include fade-enabled
as well as ordinary workloads.

All four screens complete 135 MIDI bursts, one Pattern file cycle and 960,000
captured frames without capture errors. Sampled stream underruns/console drops
and final USB-drop/ISR-log counters are zero. Evidence:
`logs/stereo-0-ladder-20260928-{131713,131937,132449,132714}.{log,json}`,
`logs/prepared-fades{,-reference}-state.json`, 307 focused Daisy plus six shared
tests, all three builds/images/symbols/disassemblies,
`prepared-fades-{linked,size}-audit.json`, the ARM sizeof probe and
`prepared-fades-candidate.patch`. Source and experimental tests are restored.
Earlier breaches, full-load/soak, physical/listening, external MIDI timing and
active-import gates remain open.

## 2026-09-28 — compact prepared zone records

Trial base: `cc0b976`; accepted global-LFO production code. Foreground-owned
immutable maps retain one complete shared Instrument/default trigger template
per Track. Each oscillator stores 112-byte source/zone records instead of
312-byte triggers. Materialize copies the Track template, overwrites every
zone-owned source/filter/amp/pan/choke field, then applies original note,
velocity and paired-oscillator logic. Source references remain borrowed from
the acquired map; no new runtime cache, PCM copy or storage-format change occurs.
CopyLiveFrom publishes the common template only with its Track revision and
copies only live oscillator records. Raw fade milliseconds remain unchanged.

292 focused Daisy tests pass: thirteen prepared-map, 41 Instrument, eighteen
live-Instrument, nineteen live-note runtime, 82 loader, 106 voice-manager and
thirteen voice-group. The added equivalence test first passes against the
original layout, then the candidate: all primary/secondary source and trigger
fields match ResolveNoteOn across Keyboard/Drum, primary-only/secondary-only/
paired sources, note/velocity layering, zone filter/amp overrides, repeated
shared edits and dirty output records. Existing revocation, sparse-publication,
voice-offset and direct-accumulation tests pass.

The ARM ABI probe finds PreparedOscillator 10,264→3,860 bytes; PreparedTrack
20,552→8,056; map 328,832→128,896. Four maps save **799,744 SDRAM bytes**.
VoiceSampleParams remains 76 bytes; VoiceTriggerParams 312; static DTCM/AXI
remain unchanged. ApplyTo is inlined into ITCM Materialize, which still calls
QSPI memcpy for the 312-byte common template and a new 73-byte primary source
copy (the base's non-padding bytes), plus explicit override loads/stores. A
paired secondary source still needs its original copy. Reduced map size does
not establish reduced per-trigger traffic or callback time. No library code
moves and no boot ordering changes.

| Build | ITCM | Static DTCM | AXI | QSPI load |
|---|---:|---:|---:|---:|
| Normal | 59,656 | 62,200 | 515,040 | 389,896 |
| Detail OFF | 59,784 | 62,200 | 516,104 | 392,856 |
| Detail ON | 59,496 | 62,200 | 520,520 | 396,032 |

Candidate SHA256 (`compact-zones`; frontend unchanged):

- Normal: `24b5a0bd405e1c0959e2e51aed251cd40fa797c4e8967851e7929f1795b5710c`.
- Detail OFF: `d3ea090dbbbacd49c5f0e1b2e4b121a8e44f4d451e05f38202fdf4c4f024fa7f`.
- Detail ON: `c219057b63380b456b0a68330ddb4a215c99bf7c1a035d0a211304eb3c27788b`.

Compare the unchanged resident eight-Mono, ladder, 20 ms crossfade/512-frame
loop, MIDI-expression/burst/held-key, extended-modulation with LFO pitch follow,
lock-recording, arp, internal-recording and Pattern-file workload with the
fresh accepted `132449`/`132714` controls in the preceding fade trial. Each
screen is 90 seconds with detailed profiling OFF. Accepted image SHA256 is
`6aeb791f294aa1a456ae03d3a0109e41d8d3afc4f3c241d136eafdbe55a2246f`.

| Image / screen | Duration | Windows / calls | Mean cycles | Peak cycles | Peak µs | Deadline |
|---|---:|---:|---:|---:|---:|---:|
| Reference 132449 | 90.241 s | 18 / 90,025 | 276,803.40 | 467,736 | 974.450 | 97.4450% |
| Reference 132714 | 90.473 s | 18 / 90,023 | 276,747.73 | 451,259 | 940.123 | 94.0123% |
| Candidate 133914 | 90.265 s | 18 / 90,020 | 281,101.52 | 443,075 | 923.073 | 92.3073% |
| Candidate 134139 | 90.247 s | 18 / 90,167 | 281,063.51 | 447,272 | 931.817 | 93.1817% |

**Rejected:** callback means rise **1.553% / 1.559%** (8.954 / 8.991 µs).
Lower short-screen peaks do not establish a dependable tail benefit. The
extra materialization copy is a concrete remaining cost, but its share versus
map/sample placement, instruction layout and cache effects is not independently
attributed. Restore the original map and trigger-copy path. A future compact
layout should compose source and shared DSP records without first copying a
full default trigger and overwriting its source portion; repeat matched timing
before building foreground-derived DSP caches on that layout.

Both candidate screens complete 135 MIDI bursts, one Pattern file cycle and
960,000 captured frames with no capture error. Sampled underruns/console drops
and final USB-drop/ISR-log counters are zero. Evidence:
`logs/stereo-0-ladder-20260928-{133914,134139}.{log,json}`,
`logs/compact-zones-state.json`, baseline equivalence preflight, 292 focused
tests, all three builds/images/symbols/disassemblies, ARM sizeof probe and
`compact-zones-candidate.patch`. Source and experimental tests are restored.
Direct RenderAdd output accumulation remains active. These are short resident
screens, not active USB sample-import, listening, external MIDI timing or
full-load/soak acceptance; earlier callback breaches remain open.

## 2026-09-28 — typed compact trigger composition

Trial base: `85613df`; accepted global-LFO production code. This follows the
rejected shared-template map without retaining its source. A preliminary
DSP-only Track record plus `out = VoiceTriggerParams{}` passed 292 focused tests
and three builds, but linked Materialize still copied a full 312-byte constant
from QSPI before overwriting its fields. That preflight (`compact-dsp`) was not
flashed/timed; removing only the SDRAM template does not remove default-copy work.

The measured candidate groups VoiceTriggerParams by source, zone settings,
Instrument DSP and admission runtime, preserving named-field access and defaults.
A compact zone stores source plus zone-owned overrides; each Track stores one
shared DSP record. Materialize resets only admission runtime, copies each typed
group and sets Track/note/velocity. It copies a paired secondary source or clears
that source when absent. CopyLiveFrom publishes common DSP with the Track revision.
Neither sample ownership nor live/lock rules change, and raw fade milliseconds
remain. This is an internal C++ layout change, not a wire/storage-format change.

All **976 Daisy tests pass**, including the new full-field materialization versus
ResolveNoteOn comparison. The 292 focused tests cover Instrument/live edits,
map publication, zone overrides, drum/keytrack, primary/secondary/pairs, dirty
output defaults, layers/velocity fades, admission, gates, source rendering and
direct accumulation. The equivalence test also passed against the original map
in the preceding trial. No new production dependency or DSP approximation occurs.

ARM ABI: compact zones are 112 bytes, shared DSP 84, per-Track state 7,832
(previously 20,552), map 125,312 (previously 328,832). Four maps save **814,080
SDRAM bytes**. VoiceSampleParams remains 76 bytes; VoiceTriggerParams grows
312→320 because of grouped layout/alignment. All three linked Materialize bodies
stay in ITCM with no full 312/320-byte trigger copy: shared DSP is copied with
84 bytes, source base with 73 non-padding bytes, and zone/runtime groups with
inline loads/stores. Profile Materialize grows 570→728 bytes. Smaller memcpy calls remain, including secondary defaults;
libc stays in QSPI. Static DTCM is unchanged. Normal/profile AXI grows 32 bytes;
detail padding absorbs the change. No new library relocation/startup ordering.

| Build | ITCM | Static DTCM | AXI | QSPI load |
|---|---:|---:|---:|---:|
| Normal | 59,608 | 62,200 | 515,072 | 389,504 |
| Detail OFF | 59,728 | 62,200 | 516,136 | 392,464 |
| Detail ON | 59,544 | 62,200 | 520,520 | 395,784 |

Candidate SHA256 (`compact-compose`; frontend unchanged):

- Normal: `fbed49dbffa992fd83a284c38ab4a4e3c2f3611797213f82c7ef51835c8e3222`.
- Detail OFF: `ed071af078a16f595305cec5426362a11c59e8b7dc2895aea0637540255efa1c`.
- Detail ON: `6672dc3cb62dd25f0df8f2c96094790a7b79822deae8317e8a46d42cdad300b6`.

Use the unchanged resident eight-Mono, ladder, 20 ms crossfade/512-frame loop,
MIDI-expression/burst/held-key, extended-modulation with LFO pitch follow,
lock-recording, arp, internal-recording and Pattern-file workload. Two 90-second
candidate screens precede two fresh accepted-reference screens, all detail OFF.
The workload has eight active Tracks with one layer each; it does not measure
full 32-zone/multilayer Instrument pressure. Accepted image SHA256 is
`6aeb791f294aa1a456ae03d3a0109e41d8d3afc4f3c241d136eafdbe55a2246f`.

| Image / screen | Duration | Windows / calls | Mean cycles | Peak cycles | Peak µs | Deadline |
|---|---:|---:|---:|---:|---:|---:|
| Candidate 170845 | 90.191 s | 18 / 90,029 | 279,466.57 | 415,866 | 866.388 | 86.6388% |
| Candidate 171110 | 90.334 s | 18 / 90,032 | 279,477.08 | 435,636 | 907.575 | 90.7575% |
| Reference 171518 | 90.299 s | 19 / 95,027 | 276,769.71 | 470,115 | 979.406 | 97.9406% |
| Reference 171743 | 90.388 s | 18 / 90,211 | 276,817.13 | 410,458 | 855.121 | 85.5121% |

**Rejected:** candidate means rise **0.974% / 0.961%** (5.618 / 5.542 µs).
One paired peak improves and one worsens; no reliable tail benefit is established.
Typed composition reduces the preceding compact candidate's regression, but
still loses to the original production representation. This does not attribute
the difference among smaller-copy calls, default initialization, changed trigger
ABI, compiler layout and SDRAM/cache effects. Saving mostly unused map capacity
is not automatically a reduction in the live callback working set.

Restore the original 312-byte trigger and full-zone records. Before another
layout trial, isolate remaining composition cost or model an immutable prepared
DSP view plus bounded per-trigger lock overrides, consumed only while the
acquired map is valid. Do not retain borrowed prepared pointers in Voice state
or assume foreground DSP preparation is free with the present copy contract.

All four screens complete 135 MIDI bursts, one Pattern file cycle and 960,000
captured frames with no capture errors. Sampled stream underruns/console drops
and final USB-drop/ISR-log counters are zero. These counters do not establish
output continuity; the independent codec/SAI capture and listening procedure
remains open in HV-019. No active USB import, external MIDI timing, full-zone
pressure or complete capacity/soak qualification occurs here. Earlier deadline
breaches remain open and direct output accumulation remains active.

Evidence: `logs/stereo-0-ladder-20260928-{170845,171110,171518,171743}.{log,json}`,
`compact-compose{,-reference}-state.json`, 976-test full Daisy suite, focused
tests, all three candidate/reference builds/images/symbols/disassemblies,
`compact-compose-{linked,size}-audit.json` and `compact-compose-candidate.patch`.
The untimed default-reset preflight has separate `compact-dsp-*` artifacts and
`compact-dsp-default-preflight.patch`. Candidate source/tests are restored;
all three rebuilt reference SHA256 identities match the accepted images.

## 2026-09-28 — Callback budget frequency and observation cost

The recent optimization series has reliable repeat means but noisy maxima.
Two short runs cannot establish that a candidate systematically worsens the tail
merely because one peak is higher. Earlier mean regressions remain measured;
peak-only rejection rationale should be read as an unproven capacity benefit,
not proof of causality. More representative and repeated/interleaved controls
are needed for paths barely exercised by the combined-load screen.

### Measurement change

Profiling-only `CallbackBudgetWindow` records the existing inner DWT interval,
with cumulative >=70/80/90% counts, strict >100% counts, a longest consecutive
run spanning window boundaries, sum/min/max and a monotonic window ID. The
callback publishes complete 5,000-call values through the existing mailbox;
foreground owns formatting. It does not add a timer read, callback logging,
allocation or I/O. Missing/latest-only publications are visible as ID gaps.
The parser reports observed counts without extrapolation and supports short
`--summary-only` diagnostics; it preserves the outer maximum/duration gate.

The inner interval ends before these counters and telemetry. The outer
`audio_callback` measurement includes the new accounting/publication cost.
Neither includes event-to-entry delay or libDaisy's final float-to-SAI output
conversion. Counts are not DMA underrun detection. Counter and outer report
windows are independently aligned; completed windows can straddle setup and
workload boundaries. See [measurement semantics](performance_monitoring.md#callback-frequency-and-consecutive-overruns).

All three builds pass. Linked code inlines ordinary counting and 48-byte
mailbox publication into the ITCM callback. Rollover clears part of the 48-byte report with one 36-byte QSPI
`memset` every 5,000 calls (the other fields use inline stores), outside the
inner interval and inside the outer one;
there is no new per-block library call. This is bounded diagnostic overhead,
not a performance optimization. No library is relocated or startup order changed.
The counter/mailbox occupy AXI; static DTCM remains unchanged.

| Build | ITCM | Static DTCM | AXI | QSPI load |
|---|---:|---:|---:|---:|
| Normal | 59,472 | 62,200 | 515,040 | 389,256 |
| Detail OFF | 59,872 | 62,200 | 516,328 | 393,552 |
| Detail ON | 59,688 | 62,200 | 520,520 | 396,888 |

SHA256 identities:

- Normal: `ba08c14538072bbda8ec0ef04e8943f910e527f2ae98463b066e7dc85e6e2d2f`,
  byte-identical to the accepted normal image.
- New detail OFF: `a6d14ea4100dbd35fd1b8c93f33095604b718bb93dc8484a09278b4e63d71d4f`.
- New detail ON: `0542f7cc9bfc9cadd7757095a8d31fdcbaeec04b2283943e5503389d6403959e`.
- Old detail-OFF control: `6aeb791f294aa1a456ae03d3a0109e41d8d3afc4f3c241d136eafdbe55a2246f`.
- Frontend unchanged: `23b209e5bb09183379a3be9414e18b5ea20edff38f5e830f831cf059806fed29`.

### Board comparison

Two 90-second counter-enabled screens precede two fresh old-profile controls.
The workload remains resident eight-Mono, one layer per Track, ladder,
20 ms crossfade/512-frame loop, MIDI expression/bursts/held keys, extended
modulation with LFO pitch follow, live lock recording, arpeggiator, internal
recording and Pattern-file activity. It does not exercise full 32-zone/layer
pressure or active USB sample import. The detail-ON image is build-verified only.

| Image / screen | Duration | Outer windows / calls | Mean cycles | Peak cycles | Deadline |
|---|---:|---:|---:|---:|---:|
| Counters 174032 | 90.098 s | 18 / 90,019 | 278,983.26 | 476,009 | 99.1685% |
| Counters 174257 | 90.260 s | 18 / 90,026 | 279,001.08 | 444,167 | 92.5348% |
| Reference 174750 | 90.297 s | 18 / 90,029 | 276,853.63 | 459,695 | 95.7698% |
| Reference 175014 | 90.010 s | 18 / 90,020 | 276,832.38 | 434,915 | 90.6073% |

The new profiling image raises outer means **0.769% / 0.783%** (4.437 / 4.518 µs).
This measures the whole diagnostic image change, including aggregation,
publication, foreground reporting and changed code/data layout; it is not an
isolated instruction cost. Retain the counters for better diagnostic evidence,
with the observation cost explicit. Compare future optimization images with
identical instrumentation; the normal image remains byte-identical. The pair
of short maxima does not establish a tail distribution or physical continuity.

| Counter screen | Observed inner calls | >=70% | >=80% | >=90% | >100% | Longest run | Missing windows |
|---|---:|---:|---:|---:|---:|---:|---:|
| 174032 | 90,000 | 813 | 304 | 1 | 0 | 0 | 0 |
| 174257 | 90,000 | 818 | 314 | 2 | 0 | 0 | 0 |

Both screens contain 18 complete inner windows. Absence of inner overruns here
neither refutes earlier breaches nor establishes output deadlines; the first
outer peak is already 99.17% before final output conversion. The old controls
have no frequency counters: unavailable is not zero. Positive/cross-window
overdue sequences and skipped-window handling are host-tested, not deliberately
induced on these board runs.

All **983 Daisy tests** and **eight host parser tests** pass. The focused C++
run covers 21 budget/peak/CPU/mailbox tests. All four board screens complete
135 MIDI bursts, one Pattern file cycle and 960,000 internally captured frames
without capture errors. Sampled stream underruns/console drops and final
USB-drop/ISR-log counters are zero. These are short functional/measurement
screens; independent output capture/listening and full capacity/soak gates
remain open in HV-019, with active USB import in HV-042.

Evidence: `logs/stereo-0-ladder-20260928-{174032,174257,174750,175014}.{log,json}`,
`callback-budget{,-reference}-state.json`, all three `callback-budget-*` images,
build logs/symbols/disassemblies, full/focused tests and parser test logs.
Controls use the archived accepted image identified above; capture labels name
the experiment checkout, while image SHA256 identifies the firmware actually
flashed. The accepted normal image is restored after the experiment.

### What the optimization series supports

These are independent matched trials, not additive percentages or a common
end-to-end baseline. The workload evolved, including LFO pitch-follow coverage.

| Retained change | Measured mean reduction / observation |
|---|---|
| Concrete live-note Drain in ITCM | About 4% |
| Base-2 modulation exponent/cache changes | About 3.2% |
| Global LFO code in ITCM | About 2.23% |
| Reusable event/selection storage | About 1.18% |
| Gated prepared-map scans / global-LFO invariant cache | About 0.7% each |
| Direct output accumulation | About 0.64%; removes 384-byte scratch and extra passes |
| `exp2f` data / sine table in ITCM | About 0.7% / 0.27% |
| Vendor SAI dispatch placement | Dispatch median 10,666.5→4,256 cycles; not a 60% total-callback gain |

Removing repeated work and expensive instruction/data fetches has produced the
clearest wins. A smaller representation or fewer arithmetic operations alone
has not predicted speed. Custom exp2/sine polynomials passed accuracy checks
but raised means; code placement sometimes lost while table placement won.
The compiler had already removed the duplicated ladder update and used hardware
square roots, reducing the value of those proposed changes.

Prepared-layout trials saved roughly 0.8 MB across four SDRAM maps but raised
means about 0.96–1.56% on eight active one-zone Tracks. Foreground fade-frame
preparation removed three software division sites but grew records and raised
means about 1.5%. Gate-frame caching raised means about 0.72%. These results
justify rejecting those implementations on the measured workload; they do not
isolate the contribution of copy calls, initialization, cache traffic and code
layout. Target-only LTO raised means about 6.4% while moving hot code back to
QSPI, a concrete placement failure that needs a contract before another trial.

The next experiments should isolate trigger composition/ownership costs and
exercise full zone/layer pressure before adding more prepared DSP fields.
An SDRAM-versus-SRAM source comparison needs the complete real fixture and
explicit memory budgeting. Remaining pre-entry IRQ latency needs separate
attribution. Keep physical output capture/listening and complete capacity/soak
acceptance open in HV-019, with active import concurrency in HV-042.


## 2026-09-28 — Owned trigger return-value trial (rejected)

Tested direct initialization from a returned, owned `VoiceTriggerParams`
instead of default construction followed by materialization into an output
parameter. Ownership, the 312-byte record, prepared-map lifetime and lock/live
metadata semantics remain unchanged. ELF inspection confirms removal of one
redundant 312-byte default/template copy in each live TriggerBatch path and
in sequencer drain; the necessary prepared-map copy remains. All 984 Daisy
tests (145 focused) and normal/profile/detail builds pass. The candidate is
reverted: less copying did not provide a repeatable deadline benefit.

Accepted source is `eaa32df`; frontend SHA256 remains
`23b209e5bb09183379a3be9414e18b5ea20edff38f5e830f831cf059806fed29`.
The control profile SHA256 is
`a6d14ea4100dbd35fd1b8c93f33095604b718bb93dc8484a09278b4e63d71d4f`.
Candidate SHA256 identities:

- Normal: `fb8a769708d85d4fa85c6a9a6e36d451fd6083596793e138f2e554e85f632754`.
- Profile: `3b632146db3d238c7619b96e9b1ebb33f52968330764f4e5631e4a4514918d17`.
- Detail: `900000f5f3bb8229f963f8a1c479b4f6ec49fcb5bc8ee83e84c6d57e5fcce003`.

Candidate ITCM normal/profile/detail is 59,456 / 59,856 / 59,656 bytes;
DTCM remains 62,200, AXI 515,040 / 516,328 / 520,520, and QSPI usage
388,872 / 393,176 / 396,536. No prepared-map size change.

All timed screens use resident eight-Mono playback, ladder filters, 20 ms
crossfade, a 512-frame loop, MIDI expression/bursts/held keys, extended modulation,
LFO pitch follow, live-lock recording, arpeggiator, internal recording and
Pattern file operations and looped SD audition. Ordinary screens use eight Tracks/one layer;
the follow-up uses 16 burst Tracks/four layers. These are detail-OFF images.

| Image / capture suffix | Seconds | Outer calls | Mean cycles | Peak cycles | Peak budget |
|---|---:|---:|---:|---:|---:|
| Candidate 184050 | 90.199 | 90,021 | 279,909.59 | 427,335 | 89.0281% |
| Candidate 184315 | 90.668 | 90,025 | 279,869.41 | 458,288 | 95.4767% |
| Control 185235 | 90.493 | 90,024 | 278,860.24 | 413,578 | 86.1621% |
| Control 185500 | 90.683 | 90,023 | 278,855.94 | 465,161 | 96.9085% |
| Layered control 185937 | 90.507 | 90,022 | 278,748.79 | 541,933 | 112.9027% |
| Layered candidate 190402 | 90.896 | 90,026 | 279,651.11 | 539,722 | 112.4421% |

Each screen has 18 complete inner windows, 90,000 observed calls and no
missing windows. Inner interval thresholds exclude final output conversion,
reporting/aggregation and pre-entry dispatch.

| Capture | >=70% | >=80% | >=90% | >100% | Longest over-budget run |
|---|---:|---:|---:|---:|---:|
| 184050 | 779 | 171 | 0 | 0 | 0 |
| 184315 | 772 | 170 | 3 | 0 | 0 |
| 185235 | 816 | 313 | 0 | 0 | 0 |
| 185500 | 804 | 322 | 1 | 0 | 0 |
| 185937 | 787 | 714 | 7 | 2 | 1 |
| 190402 | 768 | 710 | 3 | 1 | 1 |

Ordinary means regress 0.363–0.376%, while >=80% counts improve from
635 to 341 per 180,000 calls. This positive threshold result is preserved,
but the layered follow-up shows a 0.324% mean regression and nearly identical
>=80% counts (714 versus 710). One versus two rare inner overruns does not
establish causality. Both layered peaks exceed 112%. Reject this implementation;
continue isolating trigger layout, lifetime and memory traffic before expanding
prepared records. Fewer copies alone are not a reliable predictor on this image.

Every successful screen completes 135 MIDI bursts, one Pattern file cycle and
960,000 internal capture frames without capture errors. Sampled stream
underruns/debug-console drops and final USB-drop/ISR-log counters are zero.
The initial control setup at **184901** failed before timing with console
`dropped=3` (debug reader bytes, not musical event loss); `usb_drop=0` and
`isr_log=0`. Reflashing the identical control preceded both successful controls.
Do not hide this setup failure.

Two three-second SSL physical-input level checks during ordinary runs contain
144,000 frames each, no clips or ALSA errors, with peaks around -31/-29 dBFS.
They establish capture connectivity/level only, not output continuity. Independent
probe analysis, listening, mixed-channel capacity, active import and the full
soak remain separate open checks.

Evidence (local, gitignored): `logs/trigger-value-candidate.patch`,
`trigger-value-{normal,profile,detail}*`, `trigger-value-size-audit.json`,
focused/full test logs, `stereo-0-ladder-20260928-*.{log,json}` with the seven
suffixes above, `trigger-value-*-state.json`, failed-setup/retry-flash logs and
`output-{level-check,reference-level-check}.{wav,json,stderr}`. The accepted
source is restored; the next output probe is built on that accepted source.


## 2026-09-28 — Independent SSL output capture and partial-block faults

**Result: output continuity is not accepted.** The user confirmed physical
Daisy-to-SSL cabling. A deterministic diagnostic probe survives an idle capture,
but the loaded physical capture contains two short anomalies consistent with
stale prefixes from the same DMA half's previous cycle. The initial full-block
correlation screen missed them; its negative result is preserved, not treated
as proof of continuity. No normal-image optimization is retained in this task.

### Image and acquisition

Source is `7810093` plus the output-probe change; frontend remains
`23b209e5bb09183379a3be9414e18b5ea20edff38f5e830f831cf059806fed29`.
Profiling/detail-OFF probe SHA256:
`fcc2bbc327151de1680062f06b0e23013c0e88b7d855bc1719659ae78177dc5a`.
ITCM is 60,000 bytes, DTCM 62,200, AXI 516,328 and QSPI usage 393,800.
The diagnostic replaces only the final left output after complete DSP,
internal capture and meters. It exercises conversion/SAI/DMA/codec/cable/ADC;
it does not establish correctness of the generated musical mix. Its small
additional work and layout change prevent normal-image capacity inference.

Hardware: SSL 2+ Mk II (`31e9:0009`), ALSA `hw:CARD=II,DEV=0`, direct 48 kHz
S32_LE four-channel capture. Retain physical inputs 1/2, discard USB loopback
3/4, with no requested software resampling/remixing. Correlation identifies
Daisy left on **SSL input 2**; input 1 records the right musical output.
No interface gain or cabling change was required. Both stable recordings have
exact requested frame counts, zero clips, zero ALSA errors and no leftover bytes.
The first 20-second capture overlapped firmware startup and is retained as
`output-probe-idle.*`; use `output-probe-idle-stable.*` for the idle control.

| Capture | Duration / frames | Input 2 peak / RMS | Fitted clock drift | Minimum short-window correlation |
|---|---|---|---:|---:|
| Stable idle | 20 s / 960,000 | -38.698 / -48.114 dBFS | 232.413 ppm | 0.843800 |
| Layered | 240 s / 11,520,000 | -38.396 / -48.104 dBFS | 232.180 ppm | 0.711677 |

The 240-second recording brackets the complete 180.957-second workload:
eight Mono resident voices, 16 burst Tracks, four layers, ladder filters,
20 ms crossfade, 512-frame loop, looped SD audition, sequencer/locks,
MIDI expression/bursts/held keys, extended modulation, LFO pitch follow,
live-lock recording, arpeggiator, internal mix recording and Pattern I/O.
Capture `stereo-0-ladder-20260928-191517` passes functional checks:
273 bursts, two file cycles, 960,000 internal capture frames and no recording
errors. Outer timing: 36 windows / 180,051 calls, mean **278,477.84 cycles**,
peak **557,692 cycles (116.1858%)**. This is diagnostic-image timing, not a
candidate/control optimization comparison.

The timed log contains 36 complete inner windows (29–64): 180,000 calls,
>=70% 1,554, >=80% 1,427, >=90% 12, **three isolated >100% calls**, no missing
windows. The longer physical recording also includes window 65, which reports
another isolated overrun. All 47 complete windows wholly inside the physical
capture (28–74, 235,000 calls) contain **four** overruns, longest run one:

| Inner window | Maximum cycles | Physical observation |
|---|---:|---|
| 32 | 557,141 | No anomaly flagged by the calibrated correlation screen |
| 36 | 540,817 | No anomaly flagged by the calibrated correlation screen |
| 40 | 539,205 | Short anomaly around capture 61.009 s |
| 65 | 529,833 | Short anomaly around capture 187.743 s; outside the timed log's last complete window |

Sampled SD underruns/debug-reader drops and final USB-drop/ISR-log counters
are zero. These counters did not report the physical anomalies.

### Detector calibration and causative evidence

The analyzer fits sequence alignment and capture-clock drift, then checks
96-frame windows every 24 frames. Both captures exclude exactly 4,800 frames
at each edge. Stable idle has 39,597 checked windows and no flags. Layered has
479,597 windows, no persistent coarse phase jump (maximum 0.250 frame), but
two short suspect intervals when the threshold is raised from **0.70 to 0.82**:

| Capture interval | Minimum correlation | Best stale-prefix hypothesis | Residual squared-error ratio versus continuous signal |
|---|---:|---|---:|
| 61.008–61.0115 s | 0.809483 | Eight source frames, starting at 9,370,512, from 96 frames earlier | 0.429 |
| 187.7415–187.745 s | 0.711677 | Seven source frames, starting at 15,455,136, from 96 frames earlier | 0.235 |

The interval widths include overlapping analysis windows and analog ringing;
they are not glitch lengths. The best-fit stale prefixes are approximately
**0.167 / 0.146 ms**. Exploratory fitting uses a 25-tap linear analog response
learned from neighboring samples excluding the suspect interval, then compares
continuous reference with 1–48-frame stale prefixes at nearby 48-frame callback
boundaries, for lags of 48 and 96 frames. Both best fits select **96 frames**,
the same half's preceding turn in a two-half buffer. Source-frame alignment
places the faults in windows 40 and 65. This supports partial stale output
rather than a long silence or accumulated clock slip. It is not an exact
SAI trace, per-callback timestamp match or proof of the sole cause.

The initial 0.70 screen reports no faults. The final default is 0.82, calibrated
against this idle chain; retain both results. Synthetic drift/filter/gain/noise
controls and injected 48-frame repeat/silence/deletion in the actual idle WAV
pass their expected controls at the final threshold. A synthetic eight-frame
stale-prefix case still evades detection: detection depends on sample values,
so neither the threshold nor this experiment guarantees every small glitch is
found. Do not interpret the two unflagged overrun windows as proven continuity.

### Mitigation and remaining gate

Continue reducing burst admission/render cost until the complete handoff has
margin, including pre-entry delay and final conversion. Sparse overruns do not
become safe merely because the mean is low or the fault is hard to hear. Before
changing buffer size or scheduling, obtain synchronized SAI/IRQ evidence to
measure which output frames were consumed before replacement, and repeat this
physical check with matched normal-output/listening coverage. Do not hide the
fault with a larger buffer without evaluating latency and sustained capacity.
HV-019 remains partial/failed for continuity on this diagnostic workload;
complete mixed-channel, one-hour, human listening and HV-042 active-import gates
remain open. No hardware wiring work was needed for this acquisition.

All **987 Daisy tests**, **nine parser tests**, and **five analyzer controls**
pass. Probe-disabled normal/profile/detail builds are byte-identical to the
accepted images (`ba08c145…`, `a6d14ea4…`, `0542f7cc…`, full hashes in the
preceding counter/trial records). The capacity parser rejects probe logs.
Accepted normal firmware is restored, both boards are idle, and no gain claim
is made for this instrumentation.

Evidence (local, gitignored): `logs/output-probe-accepted*`,
`output-probe-reference-*`, `output-probe-{idle,idle-stable,layered}.{wav,json,stderr}`,
initial/final/sensitive analysis JSON/logs, `output-probe-physical-controls.{py,json}`,
`output-probe-residual.{py,json}`, `output-probe-full-capture-budgets.{log,json}`,
`output-probe-budget-summary.json`, `stereo-0-ladder-20260928-191517.{log,json}`,
unit/build/parser logs, final normal-flash log and `output-probe-final-state.json`.
Host analysis used NumPy 2.5.3 / SciPy 1.18.1 in an isolated container environment;
no production dependency was added. Reproduction commands and limitations are
in [the profiling guide](performance_monitoring.md#independent-output-probe).


## 2026-09-28 — Parameter-lock snapshot and empty-list experiments

Two isolated candidates follow the trigger-copy experiment. The compact
position snapshot is **rejected**. Only the one-line empty-lock return is
**retained as a no-op fast path**, with no demonstrated whole-callback headroom
gain. Dates below use UTC capture filenames; this session starts September 28
in the user's local time and crosses September 29 UTC.

### Model, linked evidence and correctness

`ApplyParamLocks` applies at most four locks to one callback-owned trigger.
Only sample-start and loop-start change within a source-position lock batch;
lengths, end markers and loop enablement remain fixed. The original function
copies both complete sample-parameter records before checking a zero count.
The linked control contains 73-byte and 76-byte calls into QSPI `memcpy` and a
188-byte local stack allocation.

1. **Compact basis:** retain only original start/loop-start for each oscillator
   (four integers), apply positions against those originals, and return for
   zero locks. Both copy calls disappear; local stack allocation drops to
   12 bytes and the ITCM routine shrinks 836→772 bytes. No prepared-map or
   Voice layout changes. Full function saved-register stack is additional to
   the reported local allocation. The two measured means regress and threshold
   rates do not improve meaningfully, so the compact rewrite is reverted.
2. **Empty list only:** retain the original snapshots and arithmetic, adding
   `!n` to the existing null-pointer guard. Empty calls skip both copies;
   nonempty calls retain them. The compiler still allocates the local stack
   before the count check, so this variant does **not** claim stack savings.
   The routine shrinks 836→832 bytes within existing section padding.
   All three image sizes and symbol addresses are unchanged: byte comparison
   finds exactly 767 changed bytes, all inside the old lock-function extent,
   with every byte outside it identical to the corresponding control. This
   eliminates surrounding image-placement changes from this comparison.

Both candidates pass **990 Daisy tests**, including ten focused lock tests.
New regressions cover repeated/reordered locks, original fallback bounds,
independent oscillator ranges, disabled/too-short regions and zero-count calls.
No approximation, new library, ownership transfer or retained pointer is added.
Neither code size nor fewer operations is treated as a measured deadline gain.

### Images and memory

Source control is `73f757d`; frontend remains
`23b209e5bb09183379a3be9414e18b5ea20edff38f5e830f831cf059806fed29`.
Control profiling SHA256 is
`a6d14ea4100dbd35fd1b8c93f33095604b718bb93dc8484a09278b4e63d71d4f`.
Both candidates use QSPI `-O2`, profiling ON, detail/output-probe/hot-path logging
OFF for timing. All normal/profile/detail builds pass.

| Variant | Normal SHA256 | Profile SHA256 | Detail SHA256 |
|---|---|---|---|
| Rejected compact | `1e01dbd0a6da307ff3551345e8ccede3e361dd704e4eb4ea249c8d7e77c82257` | `c7e2f01adcf59a7cfceba97845dee793425363960a5555714e4222fa1fc40eea` | `8b86c3e00843a85e3e52d12123b0d4896aee34439d7cc4f5e6df9cb568a6a62b` |
| Retained empty return | `6d03b1cf8cd77f609e610f83fcbf839b057fe6d259a156db32792a54d0b5e312` | `01d0e299c07939dada41eff3ee1ac148e0071d2f6661d251d31a5c5798521e26` | `2113cc866dc987ba37c44f581383cc24fa94bb0a63ac62c94a82f43cd4982dac` |

Compact ITCM normal/profile/detail: 59,408 / 59,808 / 59,624 bytes; QSPI usage
389,192 / 393,488 / 396,824. Empty-return/control ITCM: 59,472 / 59,872 / 59,688;
QSPI usage 389,256 / 393,552 / 396,888. DTCM remains 62,200 bytes in every image,
and AXI remains 515,040 / 516,328 / 520,520 by configuration. Prepared records,
map SDRAM use and sample placement are unchanged.

### Matched board screens

Order: two controls, two compact candidates, fresh reflash of the same control,
then two empty-return candidates. Every screen requests 90 seconds of eight
Mono resident voices with 16 burst Tracks/four layers, ladder filters, 20 ms
crossfade, 512-frame loop, looped SD audition, sequencer/locks, MIDI expression,
bursts/held keys, extended modulation, LFO pitch follow, live-lock recording,
arpeggiator, internal mix recording and Pattern file I/O.

| Image | UTC capture suffix | Seconds | Outer windows / calls | Mean cycles | Peak cycles | Peak budget |
|---|---|---:|---:|---:|---:|---:|
| Control A | 20260928-235143 | 90.461 | 19 / 95,022 | 278,733.05 | 471,313 | 98.1902% |
| Control B | 20260928-235425 | 90.188 | 18 / 90,023 | 278,841.99 | 540,867 | 112.6806% |
| Compact A | 20260928-235905 | 90.500 | 18 / 90,029 | 279,350.87 | 548,476 | 114.2658% |
| Compact B | 20260929-000148 | 90.604 | 18 / 90,030 | 279,268.21 | 538,349 | 112.1560% |
| Control C | 20260929-000607 | 90.394 | 19 / 95,082 | 278,738.39 | 456,464 | 95.0967% |
| Empty A | 20260929-001048 | 90.372 | 18 / 90,023 | 278,780.62 | 526,735 | 109.7365% |
| Empty B | 20260929-001331 | 90.541 | 18 / 90,029 | 278,679.37 | 472,070 | 98.3479% |

Report publication boundaries yield 18 or 19 complete observed windows; these
are the actual counts, not an assumption of exactly 90,000 calls per capture.
All inner windows contain 5,000 calls and every capture has zero missing windows.
Normalize threshold counts when comparing unequal observation lengths:

| Image | Inner calls | >=70% | >=80% | >=90% | >100% | Longest run | >=80% / 100k |
|---|---:|---:|---:|---:|---:|---:|---:|
| Control A | 95,000 | 851 | 754 | 9 | 0 | 0 | 793.68 |
| Control B | 90,000 | 780 | 717 | 7 | 0 | 0 | 796.67 |
| Compact A | 90,000 | 807 | 716 | 7 | 3 | 1 | 795.56 |
| Compact B | 90,000 | 795 | 712 | 7 | 1 | 1 | 791.11 |
| Control C | 95,000 | 819 | 753 | 11 | 0 | 0 | 792.63 |
| Empty A | 90,000 | 783 | 712 | 6 | 1 | 1 | 791.11 |
| Empty B | 90,000 | 790 | 712 | 7 | 0 | 0 | 791.11 |

Pooled control mean is **278,769.87 cycles**. Compact mean is **279,309.54**
(**+0.1936%**); individual compact runs are +0.179–0.208% against the pooled
control. The fresh control returns to the earlier range, supporting rejection
rather than attributing the difference to monotonic bench drift. This does not
isolate instruction scheduling, stack access and code-placement effects.

The empty-return mean is **278,729.99 cycles** (**-0.0143%**), within run-to-run
variation; individual results bracket the pooled control closely. Its >=80%
rate is 791.11 per 100,000 versus 794.29 for pooled controls. Rare peaks and
one versus zero inner overruns are not causal evidence of a deadline change.
Retain only this clear no-op shortcut: it avoids needless copies for empty lists,
adds no footprint and has no observed whole-callback regression. Do not present
it as a capacity improvement or infer that the compact regression was solely
caused by image layout.

Every timed screen passes 135 MIDI bursts, one Pattern file cycle and 960,000
internal capture frames with zero recording errors. Sampled stream underruns,
console drops and final USB-drop/ISR-log counters are zero. An initial harness
attempt ran before DFU/USB reenumeration finished and failed with `no daisy on
USB`, before any setup or timing; preserve `lock-basis-reference-preboot-attempt.log`.
The retry starts only after a successful STATE/LOGSTATS response.

The second control has an outer 112.6806% peak despite zero observed inner
>100% counts. The inner boundary excludes statistics/telemetry/outer epilogue;
it also differs from the output handoff boundary. Independently published
windows need not cover identical boundary callbacks. Correlate exact callbacks
before attributing the discrepancy to epilogue work or assuming the render body
caused every breach.

No new independent physical capture or listening was performed in this trial.
The earlier SSL partial-block faults remain unresolved; neither zero SD
underruns nor the no-op shortcut closes HV-019. The retained **normal** image
is restored after the experiment and both boards are returned to idle.
Full mixed-channel capacity/one-hour soak, normal-output listening, SAI/IRQ
attribution and active USB import in HV-042 remain open.

Evidence (local, gitignored): `logs/lock-basis-candidate.patch`,
`lock-empty-candidate.patch`, both variants' normal/profile/detail binaries,
build logs/symbols/disassemblies, `lock-basis-size-audit.json`,
`lock-empty-{symbol-comparison.txt,binary-comparison.json,all-image-comparisons.json}`,
full/focused host-test logs, all seven `stereo-0-ladder-*.{log,json}` captures
named above, `lock-basis-timing-summary.json` and its summary script,
control/candidate state and flash logs, and `lock-empty-final-state.json`.
The remaining experiment priority is to isolate dominant burst and handoff
costs, using address/byte-matched controls where practical, before another
prepared-layout or copy-removal proposal.

## 2026-09-28 — Burst admission and handoff attribution

Base `001a826`. Add detail-only scopes for `note_admit`, `materialize`,
`map_refresh` and `live_apply`; their nesting and call meanings are documented
in [performance monitoring](performance_monitoring.md). No audio algorithm,
record layout, allocation policy or foreground ownership changes. Normal and
detail-OFF images are byte-identical to the accepted base, including all
symbols/placement; no performance improvement is claimed for instrumentation.
All **990 Daisy tests** and normal/profile/detail builds pass.

| Image | SHA256 |
|---|---|
| Normal, unchanged | `6d03b1cf8cd77f609e610f83fcbf839b057fe6d259a156db32792a54d0b5e312` |
| Detail OFF, unchanged | `01d0e299c07939dada41eff3ee1ac148e0071d2f6661d251d31a5c5798521e26` |
| Previous detail ON | `2113cc866dc987ba37c44f581383cc24fa94bb0a63ac62c94a82f43cd4982dac` |
| Expanded detail ON | `1402142f3075a7beebe43904c712cfbd34537e1dd6c89b095774bd67fd1e0085` |

Expanded detail uses 59,976 bytes ITCM, 62,200 static DTCM, 520,520 AXI and
397,504 QSPI load bytes. Frontend remains
`23b209e5bb09183379a3be9414e18b5ea20edff38f5e830f831cf059806fed29`.
The fixed workload is eight Mono voices, 16 burst Tracks/four layers, ladder,
20 ms crossfade/512-frame loops, MIDI expression/bursts/held keys, extended
modulation with LFO pitch follow, live-lock recording, arp, internal capture,
SD audition and Pattern save/load. Output probe and hot-path logging are OFF.

Captures are local September 28 / UTC September 29:

| Detail image / capture suffix | Duration | Complete windows / missing | Largest inner callback |
|---|---:|---:|---:|
| Previous / `005627` | 91.074 s | 18 / 0 | 570,831 cycles |
| Expanded / `010037` | 90.363 s | 18 / 0 | 573,423 cycles |

Do not interpret the difference as a regression: instrumentation and code
layout differ. The expanded winning callback is window 24, block 117370. It
combines live and sequencer admissions, with **35 planner attempts and 16 voice
starts**, despite only eight render slots. Same-callback exclusive costs:

| Work | Cycles | Calls |
|---|---:|---:|
| Sample rendering | 143,889 | 8 |
| Note planner and slot commit | 84,440 | 35 |
| Transport / Pattern exchange / playhead publication (`seq_tick`) | 74,673 | 1 |
| Remaining live queue work | 49,584 | 1 |
| Remaining sequencer work | 40,085 | 1 |
| Remaining batch bookkeeping | 28,625 | 51 |
| Surviving-layer materialization | 24,518 | 16 |
| Source setup | 21,393 | 16 |
| Envelope setup, all three | 5,968 | 16 |
| Map refresh / acquired live-parameter application | 0 / 0 | 0 / 0 |

This is a subset of disjoint exclusive stages, not a full sum; elapsed scopes
include instrumentation and any IRQ overlap. No overlapping IRQ is recorded in
this particular peak. Across the 18 selected peaks, planner cost averages
2,030.4 cycles per attempt and materialization 1,468.4 per layer. These are
**peak-selected callbacks**, not averages over all admissions. Envelope setup
is consistently 373 cycles per voice in both captures. Even eliminating all
three envelopes' setup would save only about 1.04% of the winning callback;
preparing the two unlocked modulation envelopes has a smaller ceiling.

Only one expanded winning callback includes acquired handoffs: 4,016 cycles
for the two map-refresh scopes and 3,672 for one Track application. This does
not bound handoff cost elsewhere. A separate handoff-focused diagnostic is
needed before attributing all snapshot costs from total-peak selection. The
largest observed burst is currently explained more by repeated planning,
scheduling and live queue work than envelope arithmetic. The `seq_tick` scope
includes transport Tick, Pattern exchange, boundary cleanup, playhead publication
and tempo application; arp event generation and the combined sort are outside
it, in remaining sequencer work. Preserve bounded
admission order, stealing/choke policy and source identities in future trials.

Both screens pass workload assertions with 135 MIDI bursts, one Pattern file
cycle and 960,000 recorded frames; sampled SD underruns/console drops are zero.
A readiness check issued before the first flash completed returned `no daisy
on USB`; no benchmark started until flashing and a later state check succeeded.
No independent SSL capture/listening or complete capacity gate ran. Earlier
physical output faults remain unresolved.

Evidence (local, gitignored): `logs/stereo-0-ladder-20260929-{005627,010037}`
with `.json`, `.log` and `-attribution.json` outputs;
`burst-{reference-detail,attribution}-bench.log`, `burst-attribution-*` builds,
binaries, symbols/disassembly and tests; `logs/burst-summarize.py`. Normal and
detail-OFF acceptance are unchanged; these detail captures cannot pass the
capacity gate.

## 2026-09-28 — Handoff-focused capture and controlled prepared DSP trial

### Handoff selection

After `8e78ccf`'s scope experiment, one temporary detail image selects the
callback with the largest `map_refresh + live_apply` elapsed sum per 5,000-block
window. It emits **`callback_handoff:`**, not `callback_peak:`. All stage and IRQ
fields still belong to that exact callback; the reported total is **not** the
largest callback in the window. The selector/label patch is preserved locally
and reverted in source; production and ordinary peak selection are unchanged.

Image SHA256 `8ffdd684dce80ed7fa9aacb981674a19a0f2e806feaa4da853712851507d58bf`;
frontend unchanged. Capture `stereo-0-ladder-20260929-010448` runs the preceding
16-Track/four-layer workload for 90.472 seconds, with 18 complete records and
zero missing windows. It passes workload assertions. Seventeen selected
callbacks refresh the map; twelve apply a Track snapshot. Those are counts
of selected callbacks, **not all publications during the run**.

The largest combined handoff is window 27, block 132596:

| Same callback | Cycles | Calls |
|---|---:|---:|
| Map refresh (arp synchronization and Mono scan) | 12,567 | 2 |
| Acquired live-parameter application | 5,514 | 1 |
| Combined handoff | **18,081** | — |
| Complete inner callback | 315,494 | 1 |

The largest individual live application among selected callbacks is 8,379
cycles. These bounds apply only to this workload/image; they do not establish
worst-case simultaneous sixteen-Track edits. The combined handoff uses 3.77%
of the 480,000-cycle budget and occurs in a callback below its deadline.
It is not the main contributor to the previously captured 573,423-cycle
burst. Earlier source/cache/IRQ concerns remain open; elapsed stages do not
identify hardware stalls by themselves.

Evidence: `logs/burst-handoff-{bench.log,detail.bin,detail-build.log,summary.json,winners.json}`,
`burst-handoff-candidate.patch` (selector; the final image also changes the
record label), and capture `.log/.json/-attribution.json`. No independent
physical output/listening, synchronized SAI trace or full capacity/soak gate is
performed by this diagnostic.

### Immutable modulation-envelope view: model and control

The prototype prepares only Instrument envelopes 2 and 3. Both are Track-owned,
independent of zone amp/filter overrides and of the current amp-envelope lock
IDs. One immutable per-Track record stores the engine-rate tag and eight
prepared floats (attack/decay/release rates and sustain for each envelope).
Foreground `PrepareTrack` derives it and revision-aware `CopyLiveFrom` publishes
it with the rest of the Track. Materialize assigns a pointer to the **acquired
destination map**, never to the producer's slot. `StartVoice` copies rates into
its owned envelopes and retains no pointer. A missing view or engine-rate
mismatch uses the original raw-parameter computation. Amp-envelope locks,
per-slice envelope advancement and existing live-update/choke rules are unchanged.

This deliberately tests a narrow preparation opportunity before a record split.
It does not prepare filters, LFOs, source fades or live-edit application. The
48 kHz prepared tag is checked against the runtime engine rate; non-48 kHz
engines fall back rather than reusing wrong rates. Host tests check exact
per-sample transitions at 0/44.1/48/96 kHz, instant/negative/short/long times,
sustain clamping, release/retrigger/choke, destination-map rebinding, lifetime
after rate storage changes, and sample-rate fallback. **993 Daisy tests pass**,
and all three firmware configurations build.

For each configuration, build **once** with both raw and prepared paths linked.
A volatile initialized `.data` word `prepared_envelope_trial` selects the path.
Change its value from `0x44535000` to `0x44535001` by patching the generated bin
at the symbol's verified load address. The toggler checks the ELF symbol and
`.data` VMA/LMA, checks the original bytes and asserts exactly one changed byte.
Thus instructions, function addresses, tables, records, sample placement and
instrumentation are identical within each pair. This is stronger placement
control than separately linking two optimized builds. It does not remove
run-to-run workload/interrupt/cache variation or the experiment's branch cost.

Both variants pay the prototype's record/layout cost. ARM sizes: trigger
312→320 bytes, oscillator record 10,264→10,520, Track 20,552→21,096, map
328,832→337,536. Four maps add **34,816 SDRAM bytes**; the prepared pair itself
is 36 bytes per Track. The comparison isolates using prepared rates under
this layout; it is **not** a comparison against unmodified production and
cannot by itself justify adopting record growth.

| Build | ITCM | Static DTCM | AXI | QSPI load | Patched file offset |
|---|---:|---:|---:|---:|---:|
| Normal | 57,928 | 62,200 | 515,072 | 387,536 | `0x58fec` |
| Detail OFF | 58,328 | 62,200 | 516,360 | 391,840 | `0x59c4c` |
| Detail ON | 60,080 | 62,200 | 520,520 | 398,088 | `0x5ad3c` |

StartVoice remains ITCM (`0x4918` normal/profile, `0x49e0` detail). The raw-mode
prototype itself changes compiler layout versus production; that is why all
performance attribution below uses its one-byte pairs rather than comparing
against the earlier production captures.

| Build | Raw-path SHA256 | Prepared-path SHA256 |
|---|---|---|
| Normal | `d9a000a4cba8dc5d21ab226255b5de894bbc674998250015bd347e55ce0affdb` | `f4af60c71f003d69d7f8f58e772b64015c62377332242bac693772e28598bc0e` |
| Detail OFF | `b118ff34daaba2f742411693450b18a9052e60db3bd75109a5dfad11862965ae` | `cc48d3b06c5b4798df1f1138200a1b4f48717f68d7ef47b0f3d8f2c017a092b1` |
| Detail ON | `0154365210ba9c09644b2c9c2ae2218c4a69bb7bfa14b07e078e1a07fca3cea1` | `5c832ffa6727b30e38214deed1886fd628631a7c46b8bc82175cb46df71eb8c6` |

### Detailed prepared-path result

Identical workload and one-byte pair, raw then prepared, each 90 seconds:

| Capture / path | Actual duration | Complete peak windows / missing | Voice starts in selected callbacks | Envelope cycles/start, inclusive mean | Median per-callback cycles/start |
|---|---:|---:|---:|---:|---:|
| `011122` / raw | 90.581 s | 18 / 0 | 120 | 389.625 | 390.042 |
| `011441` / prepared | 90.473 s | 18 / 0 | 120 | 290.958 | 210.250 |

The prepared path has one envelope-stage outlier: window 27, block 131246,
10,044 cycles for four starts. That same callback records seven USB IRQ entries
(60,373 cycles), but the IRQ record does not locate them inside a particular
stage. Do not subtract that IRQ total from the envelope stage or discard the
outlier silently. Across callbacks with **no recorded IRQ overlap**, raw has
11 selected callbacks/80 starts, weighted 389.488 cycles/start (range of block
averages 389.0–390.5); prepared has 14/96, weighted 215.531 (186.25–255.25).
The sets are selected independently, not paired identical note events.

This establishes a local setup reduction under controlled placement, with
roughly 174 fewer cycles/start in the no-recorded-IRQ subset, about 0.36 µs.
For sixteen starts that is around 2,800 cycles/5.8 µs—less than 0.6% of the
480,000-cycle budget. It cannot resolve a roughly 90,000-cycle deadline breach
on its own. The inclusive average retains the interruption-sensitive outlier.
Detail outer means are 287,440.04 / 287,493.07 cycles; maxima 582,599 / 559,759.
Neither detail maximum nor the local stage gain is capacity acceptance.

Both captures pass workload assertions (135 MIDI bursts, one Pattern file
cycle, 960,000 captured frames), with zero sampled stream underruns/console
drops and no missing records. Evidence includes `prepared-envelope-stage-comparison.json`
and its script, both detail summaries and the named capture files. A separate
repeated detail-OFF comparison is required before any adoption decision.

### Detail-OFF comparison and decision

Run order is raw A, prepared A, prepared B without reboot, raw B after reflash,
then raw C without reboot. The fifth run was added because the first four's
pooled mean slightly favored the prepared pair while its second run had a
different reboot history. All images within the pair differ only in the one
selector byte. All five captures have 18 complete inner windows, 90,000 inner
callbacks and **zero missing windows**; outer call counts are independent.

| Path / UTC capture suffix | Duration | Outer calls | Mean cycles | Peak cycles | Peak/deadline | Inner ≥70 / ≥80 / ≥90 / over | Longest over |
|---|---:|---:|---:|---:|---:|---|---:|
| Raw A / `011800` | 90.414 s | 90,025 | 279,945.98 | 470,386 | 97.9971% | 799 / 717 / 4 / 0 | 0 |
| Prepared A / `012115` | 90.506 s | 90,090 | 279,953.64 | 555,129 | 115.6519% | 804 / 716 / 11 / 1 | 1 |
| Prepared B, no reboot / `012358` | 90.438 s | 90,028 | 279,849.82 | 537,756 | 112.0325% | 802 / 716 / 9 / 1 | 1 |
| Raw B / `012713` | 90.506 s | 90,025 | 279,956.15 | 558,510 | 116.3563% | 799 / 716 / 8 / 2 | 1 |
| Raw C, no reboot / `013055` | 90.405 s | 90,025 | 279,780.38 | 479,477 | 99.8910% | 807 / 714 / 7 / 0 | 0 |

The first four runs give pooled raw/prepared means of 279,951.06 / 279,901.75
cycles (**−0.0176%**), with two inner overruns in 180,000 callbacks on each path.
That small pooled difference is not a reliable preparation gain:

- Prepared A versus the two freshly flashed raw controls is **+0.0009%**.
- The unrebooted prepared repeat versus the unrebooted raw repeat is **+0.0248%**.
- Both unrebooted repeats have lower means than their freshly flashed cases.
  These observations motivate balancing run history; they do not identify
  cache state, musical phase or event alignment individually as the cause.
- Rare peaks and threshold counts establish no consistent tail benefit. Inner
  and outer intervals remain separately measured, not exact shared windows.

**Do not adopt this prepared-view prototype.** The detailed comparison supports
precalculating these rates as a local arithmetic reduction, but there is no
consistent whole-callback or deadline improvement to justify the added record
size, pointer contract and mode branch. Restore the original 312-byte triggers
and callback envelope setup. The local saving may be useful in a future DSP
record model; it is not the current burst bottleneck. No production prepared
pointer, test-only selector or unused preparation API remains.

Across these five runs, each completes 135 MIDI bursts, one Pattern file cycle
and 960,000 captured frames, with zero sampled stream underruns/console drops.
Post-test `LOGSTATS` reports zero USB drops and ISR logs. This brings the task
to **ten board screens** (three attribution, two detailed DSP and five
detail-OFF comparisons). The prototype's 993 host tests are experimental;
retained firmware remains the previously validated 990-test source. No
independent SSL capture, normal-mix listening, synchronized SAI trace, active
USB import or full mixed-channel/soak acceptance ran.

Evidence: `logs/prepared-envelope-candidate.patch`, `prepare-envelope-trial.py`,
`prepared-envelope-toggle.py`, `prepared-envelope-byte-controls.json`, ARM size
probe, linked audit, all build/test logs, binaries/symbols/disassemblies,
`prepared-envelope-*-bench.log`, `prepared-envelope-timing-summary.json` and
its script, named captures, and `prepared-envelope-post-tests-state.json`.
Restoration rebuilds are checked byte-for-byte against all three accepted
`burst-attribution` images before normal firmware is flashed. The first
restoration preflight failed this check after a host Git restore was denied;
no flash occurred, and container restoration corrected it. Preserve
`burst-restore-preflight-mismatch.log`, `burst-restore.log` and the final idle
state in `burst-final-state.json`. All three restored binaries match their
accepted baseline byte-for-byte; normal firmware is flashed and both boards
are idle with clean counters. Physical output faults and all capacity gates
remain open.

### Remaining placement candidate

The accepted profile ELF still contains two distinct live-note TriggerBatch
bodies in QSPI: `0x900652bc` (3,516 bytes, normal flush) and `0x90066078`
(2,906 bytes, held-key fallback). Alias symbols at the same addresses are not
additional copies. The planner is inlined into those bodies for live notes,
whereas sequencer planning is in the ITCM driver. This **6,422-byte** execution
placement difference is a concrete next experiment; it is not proof that
QSPI fetches caused a particular slow admission. Verify the complete call path
and 64 KiB ITCM budget, separate relocation from algorithm/record changes, and
control unrelated code/data addresses when comparing. Evidence:
`logs/burst-live-batch-placement.json` and accepted profile symbols/disassembly.

## 2026-09-28 — Scheduler attribution scopes

Source `5810bc5` plus three detail-only stages: `seq_schedule` times scheduler
Process within transport Tick, `seq_exchange` times Pattern exchange, and
`seq_publish` times actual playhead construction/publication. Transport
bookkeeping and boundary cleanup remain in `seq_tick` exclusive time; arp
generation/sorting remain outside it. No scheduling or ownership changes.

All three firmware variants build and **990 Daisy host tests pass**. Normal
SHA256 `6d03b1cf8cd77f609e610f83fcbf839b057fe6d259a156db32792a54d0b5e312`
and detail-OFF `01d0e299c07939dada41eff3ee1ac148e0071d2f6661d251d31a5c5798521e26`
are byte-identical to the accepted images. New detail image SHA256 is
`43ee2f426d670e5fd8714d16f24192d8866a670bd45fb1feb1db6f46696b175e`.
Hardware attribution is queued; this instrumentation alone establishes no
performance gain or capacity/output-continuity acceptance. Evidence:
`logs/iterate-scheduler-{build.log,tests.log,format.log}` and
`logs/iterate-scheduler-detail-{normal,profile,detail}*`.

## 2026-09-28 — Address-controlled ordinary live batch placement

This isolates the ordinary live-note `TriggerBatch` body (3,516 profile bytes),
without refactoring its algorithm, callbacks, records or inlining decisions.
The held-key fallback body stays in QSPI. Base source is `5810bc5`; the later
`4506aac` scheduler scopes leave normal/detail-OFF binaries identical.

A temporary linker rule selects the existing emitted section. Both controls
reserve ITCM through 64 KiB and a 5,376-byte QSPI block before ordinary text.
The candidate places the batch at ITCM `0xeb00`; the control places it at
QSPI `0x90050298`. In all three configurations every other named function and
data symbol retains its address and size. Linker-generated branch veneers
move/change as required by relocation; this is address-controlled, not a
one-byte code-identical comparison. Both images pay the padding/layout cost.
The mangled selector and fixed reservations are diagnostic only and are removed.

All six images build. No algorithm or data ownership changes, so the existing
990-test baseline remains the functional reference. AXI normal/profile/detail
is 515,040 / 516,328 / 520,520 bytes; static DTCM remains 62,200. ITCM is
reserved to 65,536 in both controls; this does not mean all padding executes.
QSPI usage is 397,192 / 401,112 / 404,656 bytes. Startup copies the reserved
ITCM image before the live-note path can execute.

| Variant | Normal SHA256 | Profile SHA256 | Detail SHA256 |
|---|---|---|---|
| QSPI | `ee55941b1fbe44964e5d7caa4f99c548165108abae32550e12cb401d271317a5` | `8b52fdf9cff0c9a5d4ed309f5251254bc23df5d09b2b2570e1e163892b2c4ee3` | `d043ecea0d216be535a69c21e740b2bcb45024bb0954285bf5d3faeff3d954d3` |
| ITCM | `634d394bd8aaa3ded85a916d5c61230ccbd2fc51e3823610487bc0b07913d6ee` | `14e86dc023e03be9d32d065dd8701c97a45ca589f8cbb00ff35838ee62303a2c` | `b203833a5454216c95d2065b88f8315700460a63d92a748e8e927bf97b5e9042` |

Frontend remains `23b209e5bb09183379a3be9414e18b5ea20edff38f5e830f831cf059806fed29`.
Unpadded profile reference is
`01d0e299c07939dada41eff3ee1ac148e0071d2f6661d251d31a5c5798521e26`.

Order: two original references, two padded QSPI controls, two ITCM candidates.
The first of each pair follows a fresh reflash; the second repeats without
reboot. Each screen uses the established eight-Mono, 16-Track/four-layer
combined workload: ladder, two oscillators, 20 ms crossfade/512-frame loop,
SD audition, MIDI bursts/held keys/expression, moving modulation/pitch-follow,
sequencer locks, live recording/arp, internal recording and Pattern file I/O.
QSPI `-O2`, 480 MHz, 48 kHz/48 frames; profiling ON, detail/output-probe and
hot-path logging OFF. Dates in capture names are UTC September 29.

| Variant | Capture suffix | Seconds | Outer calls | Mean cycles | Peak cycles | Peak % | >=70 | >=80 | >=90 | >100 |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| reference | 020830 | 90.380 | 90,077 | 278,791.57 | 456,118 | 95.0246 | 785 | 716 | 4 | 0 |
| reference | 021113 | 90.287 | 90,022 | 278,642.66 | 459,147 | 95.6556 | 798 | 714 | 4 | 0 |
| batch-qspi | 021433 | 91.227 | 90,018 | 279,573.15 | 534,292 | 111.3108 | 821 | 711 | 5 | 1 |
| batch-qspi | 021716 | 90.392 | 90,028 | 279,560.53 | 544,191 | 113.3731 | 809 | 712 | 6 | 2 |
| batch-itcm | 022036 | 90.243 | 90,056 | 279,570.08 | 445,467 | 92.8056 | 775 | 714 | 4 | 0 |
| batch-itcm | 022319 | 90.174 | 90,022 | 279,528.03 | 451,490 | 94.0604 | 800 | 716 | 3 | 0 |

Every screen has 18 observed inner windows / 90,000 calls and zero missing
windows. The padded QSPI pair has three isolated inner overruns; every other
run has zero. All pass workload assertions, with one Pattern file cycle and
960,000 internal capture frames each. QSPI A lasts 91.227 s and sends 137 MIDI
bursts; the other screens send 135. Sampled SD underruns and console drops
are zero. No new SSL output capture or listening check was performed.

Pooled means: original **278,717.13**, padded QSPI **279,566.84**, ITCM
**279,549.06** cycles. ITCM versus its matched padded control is **-0.0064%**;
>=80% counts are 1,430 versus 1,423 across 180,000 calls each. Both ITCM peaks
are lower than padded QSPI (92.8–94.1% versus 111.3–113.4%), but the original
unpadded pair also has no overruns and peaks at 95.0–95.7%. These observations
do not establish a reliable production tail improvement or meet the 80% goal.
The fixed-padding layout itself raises mean cost about 0.3% versus production.

**Do not adopt the diagnostic relocation.** Continue with a named shared
admission helper and measured scheduler/recording work. The remaining fallback
placement is not independently measured by this ordinary-batch experiment.
The accepted linker script is restored, while sequential bench experiments
continue using saved image identities. Full HV-019 capacity/soak, independent
output continuity, normal listening and active USB-import HV-042 remain open.

Evidence: `logs/iterate-placement.py`, `iterate-original-itcm.ld`,
`iterate-batch-itcm.ld`, `iterate-placement-symbol-audit.json`,
`iterate-placement-timing.json`, `iterate-summary.py`, all
`iterate-batch-{qspi,itcm}-{normal,profile,detail}` binaries/build/symbol/
disassembly files, and the six `stereo-0-ladder-20260929-*.{log,json}` captures
named above.

## 2026-09-28 — Shared concrete admission helper (rejected)

Base `4506aac`; prototype `logs/iterate-concrete-admit.patch`. `NoteTriggerBatch::Admit`
becomes a named, noinline ITCM function; the validated planner algorithm,
identity/RNG ordering, choke/rejection rules and slot/trigger layout are unchanged.
It serves live flush, held-key fallback and sequencer callers. Profile ELF places
the 2,098-byte helper at `0xfd4`; this changes callers and overall code layout,
so the experiment is not an address-matched or instruction-fetch-only comparison.

All three variants build; **990 host tests pass**, including the independent
small-snapshot feasibility oracle, highest-bit coverage and batch-versus-
sequential admission/audio comparison. ITCM normal/profile/detail is
59,456 / 59,856 / 61,080 bytes; QSPI 385,192 / 389,496 / 393,976. AXI
515,040 / 516,328 / 520,520 and static DTCM 62,200 remain unchanged.

Image SHA256: normal `747cf763656320c1e70a050339373dc81ef602ef614d807353772b75b7d78762`,
profile `77c5334c82d98d011426b05b345417ff898ee860f1acda43f8005adab78f6749`,
detail `617b368dc2220b38d36e164361b2ecfb9475a770412c6fdb72af0da39748622f`.
Frontend unchanged from the preceding placement trial. Both screens use its
established eight-Mono combined workload with profiling ON/detail OFF; first
follows reflash, second runs without reboot. Detail image is build-only.

| UTC suffix | Seconds | Outer calls | Mean | Peak | Peak % | >=70 | >=80 | >=90 | >100 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 022956 | 90.298 | 90,028 | 279,925.14 | 517,987 | 107.9140 | 766 | 716 | 5 | 1 |
| 023239 | 90.211 | 90,024 | 279,809.30 | 461,098 | 96.0621 | 777 | 715 | 3 | 0 |

Each has 18 inner windows / 90,000 calls, zero missing windows, 135 MIDI bursts,
one Pattern file cycle and 960,000 error-free internal capture frames. Sampled
SD underruns and console drops are zero. The single inner overrun is isolated.
The earlier original-reference pair has mean 278,717.13, peaks 456,118/459,147
and 1,430 >=80% callbacks. This candidate has pooled mean **279,867.22**
(**+0.4126%**) and 1,431 >=80% callbacks: no headroom improvement. A later
interleaved reference is queued to check longer-run drift; the current evidence
already does not support retaining the helper or claiming a placement win.

**Reject this implementation.** Candidate source is removed; saved binaries and
patch preserve the experiment. Fewer duplicated planner bytes do not prove lower
runtime cost; call/return overhead and changed surrounding placement are not
separately attributed. Continue with scheduling/recording data movement and
measured preemption. Full capacity/soak, independent output and listening gates
remain open. Evidence: `logs/iterate-concrete-admit-*` builds/tests/symbols/
disassemblies/timing JSON and `stereo-0-ladder-20260929-{022956,023239}.{log,json}`.

## 2026-09-28 — Scheduler breakdown and Pattern-commit scope

The detail image from `4506aac` completed capture
`stereo-0-ladder-20260929-022638`: 90.450 seconds, 18 windows, no missing
windows, outer mean **288,243.31** and maximum **491,164** cycles. It uses the
same combined workload as the surrounding trials, with detail ON; these values
are attribution evidence, not a comparison against detail-OFF images.

Largest inner record: window 23 / block 111,602, **490,890** cycles, with
seven USB FS interrupts totaling **59,078 cycles**. Render samples consumed
271,591 cycles over 16 voice-slice calls; IRQ time overlaps elapsed stages and
must not be added to them or assigned to a particular stage without correlation.
In this callback `seq_tick` is 56,083 inclusive / 46,032 exclusive, scheduling
8,379, Pattern exchange 1,672, and no playhead publication. Across the eighteen
selected peaks, medians are scheduling **28,242.5**, exchange **1,668**, and
remaining `seq_tick` **46,080** cycles. None selects a publishing callback; this
does not mean publication never ran. The residual points toward transport/
commit work rather than proving that scheduling or a particular copy caused it.

A new `seq_commit` scope isolates `CommitPendingPattern`, including data
publication and scheduler refresh. It nests in transport Tick or the command
caller that performs a forced commit. It is detail-only: all three builds pass,
normal/profile remain byte-identical to the accepted `6d03b1...` / `01d0e299...`
images. Detail SHA256:
`33c96b3f4a1e74db0720692f858ff1eb5891d4eb20e96316136812fd227a3b8d`.
The subsequent recording trial uses a one-byte copy-path control with this
scope instead of measuring this exact detail image. ARM size probe reports **40,996 bytes per
Pattern / 2,562 per Track**. The candidate dirty-Track copy has separate
functional tests and awaits timing; no gain is claimed here.

Evidence: `logs/iterate-scheduler-summary.json`, capture above,
`iterate-commit-scope-*`, `iterate-pattern-size.{cpp,o,log}`. Output continuity,
full mixed-channel capacity/soak and listening remain open in HV-019.

## 2026-09-28 — Incremental admission slot count (rejected)

Base `00f3abb`; local prototype `logs/iterate-slot-count.patch`. The validated
planner accumulates occupied slots during its existing group validation and
subtracts retired groups, replacing repeated population counts of the occupied
mask. Policies, 64-slot masks, identities and rejected-request behavior remain
unchanged. All three builds and **990 host tests** pass, including the independent
small-snapshot feasibility oracle. This is a compiler/layout-changing comparison.

SHA256: normal `9281599077bcef802234456f2e3d718e762faf009331ef11d8eda817ecb0df0d`,
profile `96423536b95488a54625998070cf46bc4aa2c08a57a518a6800124f74454323a`,
detail `e64963ee307d5ffa6f17791d50a1b905776f62425ad4dabcf359e0fd7d498696`.
The profiling ON/detail OFF pair uses the preceding established combined workload,
first after reflash and then without reboot; the frontend is unchanged.

| UTC suffix | Seconds | Outer calls | Mean cycles | Peak cycles | >=70 | >=80 | >=90 | >100 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| 024201 | 90.467 | 90,034 | 278,698.33 | 535,939 | 792 | 717 | 8 | 1 |
| 024444 | 90.388 | 90,020 | 278,608.75 | 470,070 | 777 | 715 | 6 | 0 |

Each capture has 18 inner windows / 90,000 calls, no missing windows, 135 MIDI
bursts, one Pattern file cycle and 960,000 internal capture frames. Workload
assertions pass; sampled SD underruns and drops are zero. One isolated overrun
occurs. Pooled mean is about **278,653.54** versus reference **278,717.13**
(-0.023%); >=80% counts are **1,432 versus 1,430**. Peaks remain 111.6540% /
97.9313%. There is no meaningful threshold-frequency or tail improvement.

**Reject this candidate** and retain the original planner. A smaller number of
population-count expressions alone does not establish lower total cost. No new
SSL continuity or listening test was performed; HV-019 remains open. Evidence:
`logs/iterate-slot-count-*` patch, builds, images, symbols, tests and bench log;
`stereo-0-ladder-20260929-{024201,024444}.{log,json}`.

## 2026-09-28 — Strictly ordered scheduler events

Base `00f3abb`; `SequencerScheduler::ProcessEvents` checks whether its bounded
local event array is already strictly ordered by the existing frame/Track/lane
comparator. If so, no sorting is necessary. The first inversion or equal key
runs the original `std::sort`, preserving its tie handling. Zero/one-event
blocks also avoid sorting. Event payloads, RNG, truncation and scheduling state
are unchanged. This introduces no persistent state or allocation.

All **990 host tests** and all three firmware builds pass, including event
ordering, retriggers and earliest-event truncation coverage. Normal/profile
SHA256: `100ecab696f312da59a078a7e29d8c526397be1642fda28688910514adc2fcba` /
`1fb3fa852866649d972f813e420e002fa81ec90485dbdef358bc9e53ea17c790`.
The measured profile image is byte-identical after adding the new Pattern-commit
scope. Current detail SHA256 is
`02b8b7dc865221752041be259e6a30a44b2fa9ed0dd9029c2453a2e46c992b16`;
detail is build-only for this experiment. The earlier detail build/hash is
preserved in `logs/iterate-ordered-events-*`. Profile ITCM is 59,896 bytes,
AXI 516,328 and static DTCM 62,200; all variants remain within their limits.

Same established combined workload and unchanged frontend as the preceding
trials; profiling ON/detail OFF, first after reflash, then without reboot:

| UTC suffix | Seconds | Outer calls | Mean cycles | Peak cycles | >=70 | >=80 | >=90 | >100 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| 023559 | 90.072 | 90,021 | 278,594.97 | 452,451 | 773 | 598 | 3 | 0 |
| 023842 | 90.308 | 90,023 | 278,522.95 | 539,495 | 788 | 605 | 4 | 2 |

Each screen passes assertions with 18 inner windows / 90,000 calls, zero
missing windows, 135 MIDI bursts, one Pattern file cycle and 960,000 internal
capture frames. Sampled SD underruns and console drops are zero. Two overruns
in the second screen are isolated. Pooled mean is **278,558.96** versus original
reference **278,717.13** (-0.057%, too small to establish a robust mean gain).
>=80% counts fall from **1,430 to 1,203**, about **15.9%** across 180,000 calls.
Observed peaks remain **94.2606% / 112.3948%**: this does not meet the 80% goal
or establish better output continuity. Longer-run drift is checked separately
by the interleaved original reference following the recording-copy trial.

**Retain the bounded shortcut** for the repeated reduction in expensive callback
frequency. Continue measuring recording publication, preemption and combined
changes; do not infer that independent improvements add. No new SSL output or
listening check was performed. Full HV-019 capacity/soak and output gates remain
open. Evidence: `logs/iterate-ordered-events-*`, `iterate-ordered-current-*`,
`stereo-0-ladder-20260929-{023559,023842}.{log,json}`.

## 2026-09-28 — Recording publishes dirty Tracks

**Retain the bounded publication change; the 80% goal is not met.** Note capture,
note-off gate capture and live erase previously marked the entire pending Pattern
dirty. `SequencerTransport` now owns a 16-bit dirty-Track mask, accumulating target
changes until the same stopped/post-step commit boundary. It copies each changed
2,562-byte Track instead of the 40,996-byte Pattern, then performs the original
scheduler refresh. Motion-lock patches compose with it. Global edits/forced
replacement still copy the whole Pattern and clear all dirty state. Song entry
also clears the mask. No ownership, file/wire format, RNG or event-offset change
is introduced. Native transport storage grows eight bytes due to alignment.

**993 host tests pass**, including new boundary/gate-release, multiple recording
targets plus motion locks, and full-edit/Pattern-replacement regressions. The
isolated candidate and the combination with the retained ordered-event shortcut
build in normal/profile/detail configurations. The three combined builds and
993 tests are verified; combined hardware timing is recorded below and is
not inferred by adding the independent gains.

### Detail-OFF production-path screens

Same established combined workload and frontend as the preceding experiments.
Isolated recording candidate hashes: normal
`c67625a6c5cc3d124871b0e247c1c4928f74903f3cd5caee23ac9652ca64fd27`,
profile `2debb9bba0425ace77375b97ee226f72c59f12e71112882d898a99362ee87760`.
The recording pair is reflash/repeat; the unchanged original reference is then
reflashed to check drift. Reference hash remains `01d0e299...` from the placement
section above.

| UTC suffix | Variant | Seconds | Outer calls | Mean | Peak | >=70 | >=80 | >=90 | >100 |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|
| 024800 | dirty Tracks | 90.476 | 90,020 | 281,882.64 | 500,691 | 881 | 27 | 2 | 2 |
| 025043 | dirty Tracks | 90.311 | 90,021 | 281,865.05 | 497,017 | 893 | 20 | 2 | 1 |
| 025401 | original reference | 90.097 | 90,025 | 278,817.96 | 544,316 | 804 | 720 | 9 | 3 |

Each passes workload assertions with 18 inner windows / 90,000 calls, no missing
windows, 135 bursts, one Pattern file cycle and 960,000 internal capture frames.
Sampled SD underruns and console drops are zero; overruns are isolated. Against
the initial reference pair's 1,430 >=80% calls, the candidate has **47**, a
**96.7% reduction** across equal 180,000-call observations. The interleaved
reference's 720 confirms the original frequency persists. Candidate mean is
**281,873.85**, about **1.10% higher** than the initial reference; peaks remain
**104.3106% / 103.5452%**. Code/data layout changes confound attributing that
mean regression to the smaller copy itself.

### One-byte control: copy size with identical placement

A local diagnostic image contains both copy paths behind an initialized,
volatile selector that is never changed at runtime. Only one `.data` byte is
patched before flashing; all instruction/data addresses and bytes otherwise
match. Both paths use identical dirty-mask bookkeeping and scheduler refresh.
The control copies the whole Pattern on a recording commit; the candidate
copies only marked Tracks. This isolates copy-path selection from the preceding
production implementation's code/layout changes. It is not retained in source.

Detail hashes: full copy
`cf59e88bfa904bc7ff779799a902dd75a4cff01e87286414730d13014325f33c`,
Track copy `3d9fc80724ae986b48ced23a6e2be00efd88e4b092035422f417906e9780e807`.
All three byte-control builds/offsets/hashes are in
`logs/iterate-record-switch-byte-controls.json`. Both detail screens follow
reflash and use the same workload; instrumentation makes their absolute timing
incomparable with detail-OFF capacity results.

| UTC suffix | Copy | Seconds | Mean | Peak | >=70 | >=80 | >=90 | >100 |
|---|---|---:|---:|---:|---:|---:|---:|---:|
| 025718 | whole Pattern | 90.394 | 288,125.67 | 568,758 | 1,266 | 717 | 35 | 2 |
| 030037 | dirty Tracks | 90.344 | 287,729.89 | 455,876 | 1,262 | 183 | 1 | 0 |

Both have 18 complete windows, 90,000 inner calls, 135 bursts, one file cycle,
960,000 capture frames and passing assertions. Original control outer calls
90,019; candidate 90,020. Mean falls about **0.137%** with identical placement.
Across selected peak callbacks, `seq_commit` median falls from **45,799** to
**12,171** cycles; 18 control peaks execute it versus 16 candidate peaks. These
are separately selected callbacks, not matched executions of identical events.
The control's largest inner peak, 568,453, has no recorded IRQ overlap and
35 admission calls (82,928 cycles), 16 starts and 44,599 commit cycles. The
candidate's largest, 455,568, includes seven USB FS interrupts / 53,782 cycles.
IRQ overlap is already included in elapsed stage timing and cannot be added.
This supports a copy-cost reduction while demonstrating both burst and
preemption causes remain relevant.

Combined ordered-event/recording hashes: normal
`e909731e48a8067ddce93be8dadabb045fa90378e9157c571553ebdc5b8fe3d8`,
profile `7452979e6d5840b7bd9b82e61747dc95efede2e392103434ffbd63a77d7586ae`,
detail `df01c35d12d5924e133e6c020c0f5856ad713ead7738e4fb7c2e8fd9ea939cc2`.
Continue with combined timing, Track-only scheduler refresh, commit placement
and USB priority controls. Full HV-019 soak, independent SSL output continuity,
normal listening and physical recording acceptance remain open. Evidence:
`logs/iterate-record-{tracks,ordered,switch,switch-on}-*`, corresponding
`stereo-0-ladder-20260929-*.{log,json}` captures above, and both switch attribution
summaries. The diagnostic selectors and alternative placements remain local.

### Combined recording and ordered-event retest

The committed `6dd3c51` combination uses profile SHA256 `7452979e...` above.
The same combined-load pair follows reflash/repeat, with the unchanged frontend
and profiling ON/detail OFF. Both pass functional assertions with one Pattern
file cycle, 960,000 internal recording frames, 18 complete inner windows /
90,000 calls and zero missing windows. Sampled SD underruns/drops are zero.

| UTC suffix | Seconds | Bursts | Outer calls | Mean | Peak | >=70 | >=80 | >=90 | >100 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 030956 | 91.185 | 137 | 90,020 | 281,803.16 | 404,971 | 876 | 7 | 0 | 0 |
| 031240 | 90.143 | 135 | 90,026 | 281,750.97 | 491,042 | 876 | 12 | 2 | 2 |

Pooled mean **281,777.06** is about 0.034% below recording-only, too small to
establish a robust average gain. >=80% counts total **19**, versus recording-
only **47** and the original pair **1,430** across equal observed call counts.
Peaks are **84.3690% / 102.3004%**; the second run's overruns are isolated.
The first promising maximum therefore does not establish a repeatable peak
limit. Keep the validated bounded changes and continue IRQ/burst experiments.
No additional physical SSL or listening acceptance is claimed. Evidence:
`logs/iterate-record-ordered-bench.log` and the two captures above.

## 2026-09-28 — Bounded burst work and debug-USB priority

**Retain the measured combination; under-80% peaks are not established.**
On top of `bb5e120` (recording dirty Tracks plus ordered scheduler events):

- Recording-only publication refreshes the schedules of its dirty Tracks.
  Pattern identity, length, scale and swing must be unchanged; global edits
  still use the original full refresh. The post-step boundary is unchanged.
- Mono held-key removal skips fallback reconstruction when no top key was
  removed. Non-top removals still occur, and pending fallback bits are preserved.
- The planner uses a fixed sequence of byte-population-count operations for
  capacities up to eight slots. Snapshot validation independently rejects high
  bits; generic capacities, including 64, retain their original implementation.
  Admission order, policy, identities, rejection and RNG behavior are unchanged.
- Debug USB FS and its EP1 interrupts use priority 8; audio DMA remains priority
  5. The separate USB HS host/import controller is unchanged. Console/DFU and
  workload commands still pass. Startup register reads before timed captures
  confirm DMA bytes `0x50 0x50`, FS bytes `0x80 0x80 0x00 0x80`.

The combination passes **994 host tests** and all three firmware builds. A new
12,000-block differential test compares Track-only refresh with full refresh
under probability, microtiming, retriggers, note gates, enable/type changes and
tempo changes. Existing planner oracle/invalid-snapshot/high-bit and live-key
fallback/overflow tests remain green. No allocation, logging or I/O is added
to the callback. Static DTCM remains 62,200 bytes. Normal/profile/detail ITCM
is 59,400 / 59,800 / 60,240; AXI is 515,040 / 516,328 / 520,520.

### Measured variants

All use the established eight-Mono combined workload, profiling ON/detail OFF,
reflash then repeat. Each has 18 complete inner windows / 90,000 calls, zero
missing windows, one Pattern file cycle and 960,000 internal capture frames.
Workload assertions pass; sampled SD underruns and console drops are zero.
Only the first final-combination run sends 137 bursts; the rest send 135.

| UTC suffix | Variant | Seconds | Outer calls | Mean | Peak | >=70 | >=80 | >=90 | >100 |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|
| 031557 | recording + USB selector 8 | 90.237 | 90,023 | 280,088.81 | 408,382 | 817 | 11 | 0 | 0 |
| 031841 | recording + USB selector 8 | 90.483 | 90,032 | 280,007.73 | 484,913 | 821 | 14 | 1 | 1 |
| 032159 | recording + ordered + USB 8 | 90.206 | 90,026 | 281,006.50 | 491,914 | 823 | 6 | 1 | 1 |
| 032442 | recording + ordered + USB 8 | 90.102 | 90,019 | 280,936.00 | 481,692 | 843 | 5 | 1 | 1 |
| 032803 | plus bounded burst changes | 91.203 | 90,035 | 280,445.64 | 394,742 | 781 | 1 | 0 | 0 |
| 033047 | plus bounded burst changes | 90.132 | 90,021 | 280,350.00 | 392,630 | 770 | 2 | 0 | 0 |

The last pair has **82.2379% / 81.7979% peaks**, no observed overruns, and
**three >=80% callbacks** across 180,000. Pooled mean **280,397.82** is about
0.49% below the accepted recording/ordered pair's 281,777.06; its >=80% count
was 19, and its repeat had two overruns. The intervening USB-only addition still
has isolated overruns, so it is not a sufficient fix. These are source/layout-
changing comparisons: the three burst changes are retained as a measured
combination, with no independent speed claim for each component. Saved standalone
builds (`iterate-record-refresh`, `iterate-retop`, `iterate-byte-count`) are
build/test evidence only, not independent hardware measurements.

Profile SHA256 by variant: recording + USB selector 8
`d7a6859f8801f11db28199c2e61053a63237246171d5424efd1c8a2f4372368d`;
recording + ordered + fixed USB 8
`52c0b7bc12c10f13e85b19ace371b3a06ca85a8687dda92ce11265b7c7ec7dc8`;
final burst combination
`9dd880fb486ede9c322d2e29a902ee7112ba9b6308084a88036e0bb66290af71`.
Final normal SHA256:
`386303e601dd21fdd052aaae19a1757ba37959cc47afbeaed535f7fb3055298c`;
original detail SHA256:
`46139cdb3d28c7d2ffa03273fb333ea0a6142d0430af1667971ad89e8dbff6fa`.
The selector is diagnostic only and is not retained. Its matching recording/
priority-0 binary was built but not measured, so this is not presented as a
one-byte causal priority comparison. An earlier priority-0 pair on the original
pre-recording engine (`030356`, `030639`; hash `099292e5...`) passed with means
279,084.44 / 278,986.87, peaks 459,374 / 540,565 and >=80 counts 721 / 714.
The local runner ended after both captures due to a script-edit error; its
priority-8 half did not run. Both completed captures remain valid; no missing
comparison is invented.

### Attribution and provenance

Original combined detail capture `033533` passes the workload with 18 complete
windows, mean 286,833.28 and outer maximum 503,363. Its largest inner peak is
**503,055**, no recorded IRQ overlap: 35 admissions take 81,600 cycles, 16 voice
starts take 48,831, and rendering takes 143,915 over eight voice calls. Sequencer
commit is now 9,415, schedule 13,561, exchange 935; remaining sequencer exclusive
work is 37,631. These are overlapping/nested elapsed stages, not additive totals.
The detailed image still overruns twice and does not establish production headroom.

New `arp_generate` and `seq_sort` scopes split the remaining sequencer work.
All builds and 994 tests pass; normal/profile hashes above remain byte-identical.
New detail hash `26f1fa2b2350ae89ce167937464516ccec84b92ca71fd4cc82fcf06dba77d40d`;
ITCM 59,864 and AXI 521,544. Capture `034537` passes at 90.496 seconds,
18 complete windows, zero missing windows, mean 289,110.34 and outer peak
507,831. The largest inner peak is 507,204 with no IRQ overlap: arp generation
is 8,549 cycles, event sorting 13,796, and remaining sequencer exclusive work
13,429. Across selected peak blocks, sorting has eight calls averaging
11,220.63 cycles (maximum 14,298). This supports testing an indirect event
order that moves byte indices instead of complete records while preserving
tie ordering. Detail results are attribution only; compare capacity with detail OFF.

Concurrent sample-format development advanced primary develop to `044a5af`.
These saved candidate binaries were built from the earlier callback source;
they do **not** contain that concurrent change. The isolated worktree at
`bb5e120` reproduces all accepted pre-combination hashes exactly. Some older
capture `source_commit` labels reflect the checkout HEAD at capture time rather
than the saved binary's source; hashes and saved patches identify the actual
images. New captures carry explicit source-revision sidecars. Integration onto
newer develop requires another build and timing screen.

Evidence: `logs/iterate-{record-usb,combined-usb,combined-burst-usb,arp-scope}-*`,
`iterate-isolated-reference-*`, saved patches, register reads, and the dated
captures above. Continue narrowing burst work, then recheck the integrated image
and a longer workload. Full HV-019 capacity/soak, independent SSL output
continuity, normal listening and active USB-import acceptance remain open.

### Empty-Track clear shortcut (rejected)

A separate candidate uses existing top-key state to skip a 64-key scan when
clearing only empty Tracks. It passes **995 tests**, including pending-fallback,
other-Track preservation and full-ledger capacity coverage, and all three builds.
It adds no persistent state. Profile SHA256:
`f8e14132f71f3756f148fe571086474bffcc7f24a1a67d4224905c738ad8d000`.

| UTC suffix | Seconds | Outer calls | Mean | Peak | >=70 | >=80 | >=90 | >100 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| 033853 | 90.137 | 90,045 | 280,988.77 | 400,186 | 808 | 3 | 0 | 0 |
| 034136 | 90.431 | 90,023 | 280,898.27 | 477,581 | 791 | 3 | 1 | 0 |

Both pass the same workload, with 135 bursts, one file cycle, 960,000 recording
frames, 18 complete windows / 90,000 calls and no missing windows. Sampled SD
underruns/drops are zero. Mean increases about 0.19%, >=80% frequency doubles
from three to six, and peaks are **83.3721% / 99.4960%**. Do not retain this
shortcut or its test-only addition; source and evidence remain in the local
`iterate-clear-empty-*` / `iterate-combined-clear-usb-*` artifacts. No isolated
performance claim is made for the standalone empty-Track build.

## 2026-09-29 — Event ordering and recording publication refinements

Trials start from isolated `9f44a3bf` (integrated separately as `d5c2b797`).
The newer primary sample-format implementation is absent from these binaries.
All use the established combined workload, profiling ON/detail OFF, reflash then
repeat. Every row below passes with 135 bursts, one Pattern file cycle, 960,000
internal capture frames, 18 complete inner windows / 90,000 calls and zero
missing windows. Sampled SD underruns and console drops remain zero.

| UTC suffix | Trial | Mean cycles | Peak cycles | >=70 | >=80 | >=90 | >100 |
|---|---|---:|---:|---:|---:|---:|---:|
| 035507 | byte event indices | 277,328.16 | 490,246 | 721 | 5 | 1 | 1 |
| 035750 | byte event indices | 277,138.92 | 390,309 | 717 | 1 | 0 | 0 |
| 040111 | publication in ITCM | 278,302.45 | 391,626 | 682 | 3 | 0 | 0 |
| 040354 | publication in ITCM | 278,186.46 | 400,082 | 667 | 2 | 0 | 0 |
| 040714 | recorder guards | 280,713.57 | 484,967 | 798 | 5 | 1 | 1 |
| 040957 | recorder guards | 280,628.74 | 468,023 | 791 | 3 | 1 | 0 |

Byte event indices preserve fully assigned `TriggerEvent` records in their
callback-owned storage. The ordered view is borrowed only until the synchronous
admission finishes. `std::sort` compares the same frame/Track keys and swaps
indices instead of 48-byte records. Differential tests cover every count 0–80,
128 distributions per count, dense ties, ordered/reversed input, long absolute
frames and exact payload identity. Two added tests bring the suite to 996.
All three firmware variants build. The pair's pooled mean is about 1.13% below
the 280,397.82-cycle reference, but six >=80% calls and one isolated overrun
remain; peaks are 102.1346% / 81.3144%. This is not an under-80% result.

Named ITCM placement of `CommitPendingPattern` retains the original data and
publication boundary. Normal/profile/detail ITCM is 60,496 / 60,896 / 61,064
bytes, static DTCM 62,200. Paired peaks are 81.5888% / 83.3504%, with five >=80%
callbacks and no observed overrun. Mean improves about 0.77%; differing code
layout prevents assigning that whole-callback gain solely to the moved body.

The recorder-guard candidate moves the existing acceptance predicate before
Pattern-time conversion and limits the second held-key scan to step-entry
releases. Releases still reach the recorder with a zero Track mask. Existing
chord, gate-duration, replacement, erase and Song tests pass. The source's
baseline 994 tests plus the two uncommitted index-order tests pass; those two
extra tests do not provide recorder evidence. All three builds fit. The pair's
mean is about 0.10% higher, with eight >=80% calls and one isolated overrun;
peaks are 101.0348% / 97.5048%. **Do not retain it independently on these results.**
A guard-only release-scan binary was built but not measured separately.

Profile SHA256 by trial:

- Byte indices: `99121d59bef3370018aa3811ec757f80d1f1ff7286ce93efcf3809b983743763`.
- Publication ITCM: `31a82a22799804927229cd4fd728a5e8ff5e5df4864996f69e9835d19a142431`.
- Recorder guards: `a542efeac8c3679116db897a1d52498ddb7e61f737dba1627e20609ca706ed6a`.

**None of these later variants is adopted into the reference.** Some lower
mean time or the >=70% count, but none establishes a repeatable peak improvement
over the retained 82.24% / 81.80% pair, let alone the 80% target. These short
comparisons do not establish a universal regression either. Keep the saved
candidates for a specifically justified combination; do not accumulate their
code based only on arithmetic expectations. All physical output/listening,
full mixed-channel capacity/one-hour soak and active USB-import gates remain open.

Evidence: `logs/iterate-{index-sort,burst-commit-itcm,recorder-release,recorder-skip,record-steps,step-combined,packed-sort}-*`,
including exact source patches/revision sidecars, ELF symbol/disassembly maps,
three-configuration builds, host test logs and the dated captures above.

### Step masks, combined trial and compact sort keys

Recording step masks add 128 callback-owned bytes. `NoteRecorder::Input` returns
every changed step, including multi-capture releases; publication copies those
40-byte steps and the row melodic flag at the existing post-step boundary.
The Track mask is a cached nonempty summary. Full edits/replacement still copy
the complete Pattern, and all dirty state clears at the same lifetime boundaries.
Two new tests cover duplicate-identity releases spanning steps 0/63 and committed
visibility across both mask halves. The combined suite passes 998 tests (994
baseline, two event-order, two step-publication); all three builds fit.
The standalone step build was also checked with the first new step test.

The combined candidate includes byte-index sorting, step masks, recorder guards
and publication ITCM placement. The compact-key trial is separate on `9f44a3bf`:
precompute relative-frame/Track keys with identity bits ignored by the comparator,
falling back to wide-frame index sorting outside the supported range. Its 996
tests cover both paths and equivalent-key identity; all three builds fit.

| UTC suffix | Trial | Mean | Peak | >=70 | >=80 | >=90 | >100 |
|---|---|---:|---:|---:|---:|---:|---:|
| 041318 | dirty steps | 278,019.58 | 394,001 | 764 | 4 | 0 | 0 |
| 041601 | dirty steps | 277,996.10 | 402,342 | 764 | 3 | 0 | 0 |
| 041926 | combined | 277,836.95 | 463,409 | 446 | 4 | 3 | 0 |
| 042210 | combined | 277,808.32 | 467,680 | 469 | 3 | 3 | 0 |
| 043219 | packed sort keys | 279,759.36 | 463,313 | 731 | 3 | 1 | 0 |
| 043502 | packed sort keys | 279,625.47 | 398,426 | 726 | 4 | 0 | 0 |

Each row has the same complete-window/workload counts described above. Step masks
peak at 82.0835% / 83.8213%; the combination at 96.5435% / 97.4333%; compact keys
at 96.5235% / 83.0054%. The combination reduces >=70% calls from 1,551 to 915
across paired runs, but has six >=90% calls versus none in the retained pair.
Compact keys have higher mean cost than the simpler byte-index candidate.
These results do not justify replacing the accepted reference for a peak target.

Profile SHA256:

- Steps: `9a724f4595001757e0480a094c56b7799856e6fd4d564a07366643be30ef9e11`.
- Combined: `4c3bfa2cb465664cd581b7cd8d309d8e12d73e4cfd1dadbc09a341926084d497`.
- Compact keys: `d1e2c533d22e6e4c134287d079bb895fa84085be4c6554ab7f8779f402f04777`.

### Coarser diagnostic scopes

A temporary scope filter removes per-voice/per-admission timers and adds one
recording-capture scope. The major queue, sequencer, modulation, render, handoff,
arp and sort stages remain. The change is diagnostic only and is reverted.
Normal/profile images are byte-identical to their corresponding reference or
combined image; the two diagnostic hashes are
`0c41dbde15b37f643591ac02f1bde5a9cf33c34362af4206717d8e45dce8d284` and
`b0d7ad621d9147ac81b2fc16a145bec8fd61d1e69701fb228143962f0f8a52ab`.
The reference suite plus the two uncommitted event-order tests passes (996).
All diagnostic builds fit. This does not make their timing production timing:
code placement and observer cost still differ, and selected callbacks differ.

Reference capture `042533`: 90.417 seconds, 18 complete windows / 90,000 calls,
zero missing, mean 282,649.57, outer peak 493,256 and two isolated overruns. Its
largest inner callback is **492,945**, window 19/block 91,529, no recorded IRQ
overlap. Queue processing is 137,876 cycles; sequencer inclusive 339,734 (render
151,066, modulation 18,052, sort 14,508, arp 12,007, commit 10,226). Recording
capture itself is only **1,520**. Nested times overlap; do not sum them as siblings.
The residual expensive callback is a burst-processing problem, not explained
by capture work or a recorded interrupt in this observation.

Combined capture `042854`: 90.426 seconds, 18 complete windows / 90,000 calls,
zero missing, mean 282,268.09, outer peak 395,934 and no overruns. Its largest
inner callback is 395,627, no IRQ overlap: queue 129,176, sequencer 251,265,
render 158,492 across two slices, sort 1,955 and recording 1,150. This is a
different selected callback, so the lower maximum cannot establish a causal
normal-image gain. Both captures pass all workload checks (135 bursts, one
file cycle, 960,000 internal frames, sampled SD underruns/drops zero).
Recent profile overruns also precede the Pattern file cycle, so that cycle does
not explain those specific spikes. Evidence: `iterate-{coarse,combined-coarse}-*`
and the corresponding raw captures/attribution JSON.

## 2026-09-29 — Admission helper inlining and controlled D2 placement

### Tiny admission helpers (not retained)

Forcing `Owner::operator==` and the existing SWAR `Admission::Count` inline
removes their QSPI bodies/veneers without changing policy or rejection
invariants. The isolated reference is `9f44a3bf`; newer primary sample-format
work is absent. All three configurations build and the baseline 994 host tests
pass. The paired established combined workload gives:

| UTC suffix | Mean cycles | Peak cycles | >=70 | >=80 | >=90 | >100 |
|---|---:|---:|---:|---:|---:|---:|
| 044507 | 279,275.34 | 468,070 | 785 | 3 | 2 | 0 |
| 044751 | 279,239.05 | 467,263 | 790 | 5 | 1 | 0 |

Both runs pass with 135 bursts, one Pattern file cycle, 960,000 capture frames,
18 complete inner windows / 90,000 calls, zero missing windows and sampled
SD underruns/console drops zero. Peaks are 97.5146% / 97.3465%; eight >=80%
callbacks versus three in the accepted pair do not justify retention for the
peak target. The source change is restored. Mean improvement alone does not
establish deadline headroom. Normal/profile/detail SHA256:

- `0d57e442a964a30aabd834d406e7f95df81ba64b000cfc16cfa133441a7b9bf6`.
- `2a0f426e24489a46b13497349b5d8999d41eb87661cf01209987f51a7982d4ef`.
- `8cb60eab6de8fd4f51e5c24c5add74a21a7c44777b7632807a2b9be69e773a1d`.

Evidence: `logs/iterate-inline-planner-*`, including saved patch, source identity,
ELF maps, builds, the baseline test log and the captures above. Output continuity,
physical listening, mixed-channel capacity and active USB-import gates remain open.

### Matched live-batch SRAM placement (not retained)

The two live `TriggerBatch` instantiations, ordinary and Mono fallback, occupy
6,302 unique bytes in normal/profile and 6,794 in detail (symbol aliases must
not be counted twice). The trial changes placement only. Both images reserve
12 KiB in CPU D2 at `0x30008000` and 12 KiB in QSPI, placing the two bodies in
one reservation and padding the other. Normal/profile/detail ELF audits find
no address/size changes to any other sized named function/data symbol; branch
veneers and relocated call targets necessarily differ. This control's padding
and startup work mean it is not the unmodified production reference.

D2 code is above the first 32 KiB noncacheable DMA interval. `InitItcm` copies
it after `hw.Init`, cleans the aligned D-cache range, invalidates I-cache and
issues barriers before USB/audio initialization. Neither selected body can
run before the copy. Startup-used libc remains in QSPI. The cache operation
follows the vendored CMSIS implementation and the official
[D-cache](https://arm-software.github.io/CMSIS_6/latest/Core/group__Dcache__functions__m7.html)
and [I-cache](https://arm-software.github.io/CMSIS_6/latest/Core/group__Icache__functions__m7.html)
contracts. Profile ITCM is 59,800 bytes, static DTCM 62,200, AXI 516,328;
background plus reserved CPU D2 occupies 155,936 / 262,144 bytes.

One initial readback while running differs from the expected image in 120 bytes
within offsets `0x388..0x3ff`. The wrapper stops before timing that attempt.
After reflash, two readbacks while halted at 1 MHz SWD exactly match all 12 KiB
of expected bytes. The mismatch does not reproduce; no firmware fix or causal
claim is inferred from that debugger observation. Timed SRAM runs use this
verified boot. The matched QSPI control also passes its copy check.

| UTC suffix | Placement | Mean cycles | Peak cycles | >=70 | >=80 | >=90 | >100 |
|---|---|---:|---:|---:|---:|---:|---:|
| 043823 | QSPI | 279,348.39 | 472,590 | 779 | 4 | 0 | 0 |
| 044106 | QSPI | 279,262.62 | 466,392 | 753 | 3 | 1 | 0 |
| 045115 | D2 | 279,301.84 | 444,367 | 746 | 3 | 1 | 0 |
| 045358 | D2 | 279,242.88 | 457,990 | 757 | 3 | 2 | 0 |

Every capture passes the unchanged combined workload: 135 MIDI bursts, one
Pattern file cycle, 960,000 recording frames, 18 complete inner windows / 90,000
calls, no missing windows and sampled SD underruns/drops zero. Outer peaks and
inner threshold counts have different observation boundaries; do not invent a
>=90 count for the first control from its outer maximum. Pooled means differ
by only about 0.012%. The SRAM peaks are 92.5765% / 95.4146%; six >=80% calls
versus seven in the padded control do not establish a useful deadline gain,
or beat the accepted unpadded pair. The diagnostic linker/startup changes are
restored. Wider owned callback code remains a separate queued experiment.

Profile QSPI SHA256:
`790c9f49cefcc05b2bd716d54df31630cc6beb437629c36cae9c8244fee42e16`.
Profile D2 SHA256:
`333a301caf6fe1e8a93296ba8363ab9629cde294cd6660a4200855e3a7cc31d8`.
Evidence: `logs/iterate-d2-{qspi,ram}-*`, `iterate-d2-address-audit.json`,
`iterate-d2-ram-retry-bench.log`, exact expected/two halted readback files,
saved patches/build logs and the captures above. No output-continuity or
full capacity gate is closed.

### Wider owned-code SRAM placement (partial gain, not adopted)

A separate matched pair extends the same boot/cache contract to 16 unique
function bodies: both live admission batches, NoteRecorder input, Pattern
exchange/publication, recording commands/monitor/capture, mixer control/recall,
arp recording and the arp next-note/sort helpers. These total 13,706 bytes in
normal/profile and 14,298 in detail. Every first use follows the startup copy;
default constructors do not call these methods. Startup libc stays in QSPI.
Both images reserve 16 KiB in D2 and QSPI. All three configurations build, and
ELF audits find no other sized named symbol address/size changes. Two halted
readbacks of the complete D2 reservation match the expected bytes before each
placement's timing. CPU D2 including background/reservation is 160,032 bytes;
profile ITCM/AXI/DTCM stay at 59,800 / 516,328 / 62,200 bytes.

| UTC suffix | Placement | Mean cycles | Peak cycles | >=70 | >=80 | >=90 | >100 |
|---|---|---:|---:|---:|---:|---:|---:|
| 045722 | QSPI | 279,347.40 | 494,241 | 754 | 3 | 1 | 1 |
| 050005 | QSPI | 279,229.59 | 473,981 | 767 | 4 | 1 | 0 |
| 050325 | D2 | 276,545.65 | 432,553 | 415 | 1 | 1 | 0 |
| 050607 | D2 | 276,484.77 | 433,648 | 416 | 2 | 1 | 0 |

All four unchanged combined-workload screens pass: 135 bursts, one file cycle,
960,000 capture frames, 18 complete inner windows / 90,000 calls, zero missing
windows and sampled SD underruns/drops zero. Pooled mean improves about 0.99%;
>=70% calls fall from 1,521 to 831. The SRAM peaks repeat at **90.1152% / 90.3433%**,
with three >=80% calls and no observed overrun, versus seven and one isolated
overrun in the padded QSPI control. This is evidence that the broader placement
helps this workload, but it still fails the 80% target. It does not establish
that a production image with different padding/layout will retain the gain.
The source changes are restored, with the candidate saved for justified further
comparison. An incremental experiment will keep these bodies in D2 in both
controls while moving the remaining event-sort/voice-setup helpers separately.

Profile QSPI SHA256:
`36045cd4f8f678b99d6cc1ad8a69e8a8432b9faf42ded2a3c00f67cf1996bf1f`.
Profile D2 SHA256:
`5bc10160ba51cabb814e65c60f008bc81a35ae8cfdd35826d92cdf3f040126cf`.
Evidence: `logs/iterate-d2wide-*`, including all three configuration builds,
source patches, address audit, section tables, expected/two actual D2 copies
and the four dated captures. Independent output continuity, integrated-image
qualification, long mixed-channel soak and physical listening remain open.

## 2026-09-29 — Bounded admission working masks and dense group views

Three isolated candidates retain source `9f44a3bf` and unchanged prepared/voice
record sizes. Native masks keep public Group/Plan masks and high-bit validation
64-bit while using 32-bit working masks when capacity is <=32. Two tests cover
the highest 32-slot bit and every forbidden high bit; the existing 64-slot and
independent feasibility tests remain. The 996-test Daisy suite passes.

The separate dense-group candidate builds a contiguous prefix of active groups
inside the existing snapshot. Its explicit prefix length bounds validation and
victim scans; default callers still validate the full snapshot. The prefix must
contain every active group, and no suffix entry is read. No policy, age, RNG,
choke ordering, render-slot assignment or rejected-request effects change.
13,824 prefix/full-snapshot comparisons, invalid-bound/suffix checks and existing
100-batch serial-versus-batched audio/state comparisons pass (996 tests total).
The combined candidate applies both changes and passes all four new tests
(998 total). All three firmware configurations build for each candidate.

All trials use the unchanged established combined workload with detail OFF.
Every capture has one Pattern file cycle, 960,000 recorded frames, 18 complete
inner windows / 90,000 calls, no missing windows and sampled SD underruns/drops
zero. All have 135 MIDI bursts except `051822`, which runs 91.216 seconds and
has 137; do not present that repeat as an exactly equal burst count.

| UTC suffix | Candidate | Mean cycles | Peak cycles | >=70 | >=80 | >=90 | >100 |
|---|---|---:|---:|---:|---:|---:|---:|
| 050932 | native masks | 279,321.56 | 486,183 | 780 | 3 | 2 | 1 |
| 051215 | native masks | 279,277.35 | 481,750 | 772 | 3 | 1 | 1 |
| 051539 | dense groups | 280,416.64 | 389,708 | 794 | 2 | 0 | 0 |
| 051822 | dense groups | 280,350.28 | 485,885 | 781 | 5 | 4 | 1 |
| 052146 | combined | 278,934.54 | 464,358 | 773 | 5 | 1 | 0 |
| 052429 | combined | 278,869.15 | 388,140 | 773 | 1 | 0 | 0 |

Native masks peak at 101.2881% / 100.3646%; dense groups at 81.1892% / 101.2260%;
the combination at 96.7413% / 80.8625%. The six/seven/six paired >=80% counts
compare with three in the accepted short reference pair. None establishes a
repeatable deadline-margin improvement. The lower combined mean does not
justify adoption for the peak target, and compiler/layout changes prevent
assigning every whole-callback difference to the intended operation. In
particular, the dense candidate's first near-target result fails to repeat.
All source/test experiments are restored and saved for justified combinations;
full output/capacity/listening gates remain open. Exact frame-time arithmetic
is a separate subsequent experiment, including a dense-group combination.

Profile SHA256:

- Native masks: `b087cdc3d71df6fa1c14e3aa1c174b983215f5505fc60cf5a91b5330d3b15b79`.
- Dense groups: `c235746630e2d36fb97905e04600511d1741d223e114edc4ad4f1e33f6f2253c`.
- Combined: `30ec55d9fb95fe4a14649734d3ad94f68cca8dbc8af2a471be7a6ad0f18e9346`.

Evidence: `logs/iterate-{native-masks,dense-groups,compact-planner}-*`, exact
patches, revision sidecars, all configuration builds/maps, host test logs and
the six dated captures above. Newer primary sample-format work is absent from
these isolated images; integrated qualification remains required.

## 2026-09-29 — Exact source-frame arithmetic without prepared-record growth

Source `9f44a3bf`; no newer primary sample-format work is included. The candidate
retains raw millisecond fields and the 312-byte trigger record. It computes
`floor(ms * rate / 1000)` by splitting rate into quotient and remainder, with
an exact 64-bit final product and the existing uint32 saturation. For uint16
milliseconds, the remainder product fits uint32. Crossfade clamps and the
zero-fade fast path are preserved. InitSource has zero linked 64-bit division
call sites, down from three, without adding SDRAM traffic or cached state.

507 shared and 994 Daisy tests pass, including all 65,536 millisecond values
at seventeen native/boundary rates and every byte-sized crossfade request
across eight rates and nine region lengths. Normal/profile/detail builds pass.
The separate combination with dense active groups passes 507 shared / 996
Daisy tests and all three builds. The ordinary fixture exercises crossfade
conversion; zero fade-in/out values do not exercise all removed division sites.

| UTC suffix | Candidate | Mean cycles | Peak cycles | >=70 | >=80 | >=90 | >100 |
|---|---|---:|---:|---:|---:|---:|---:|
| 052755 | exact frame arithmetic | 278,905.39 | 392,926 | 733 | 3 | 0 | 0 |
| 053038 | exact frame arithmetic | 278,890.93 | 390,549 | 760 | 2 | 0 | 0 |
| 053400 | dense groups + arithmetic | 280,737.91 | 386,592 | 637 | 2 | 0 | 0 |
| 053643 | dense groups + arithmetic | 280,742.54 | 464,463 | 621 | 1 | 1 | 0 |

All four screens pass the unchanged combined workload: 135 MIDI bursts, one
Pattern file cycle, 960,000 captured frames, eighteen complete inner windows /
90,000 calls, zero missing windows, sampled SD underruns/drops zero. Arithmetic
alone repeats at **81.8596% / 81.3644%**. Its lower mean against the historical
accepted pair is not yet a fresh interleaved causal comparison. The combined
candidate's **80.5400%** first peak fails to repeat (**96.7631%**), despite fewer
>=70% calls. Neither meets the requested peak target; both source experiments
are saved and restored pending justified further comparison. Do not select a
winner from the lowest short-run maximum or equate counters with output continuity.

Profile SHA256:

- Arithmetic: `9ff083cc7a215e7c5c1e859d2a1eef23d7619e947bfa58904f180560b12ce2f3`.
- Dense combination: `00eabd0ecf47bc4464312b1d6c668899be06b57324b475325e177f22956e7885`.

Evidence: `logs/iterate-{frame-math,dense-frame}-*`, exact source patches and
new-header/test copies, revision sidecars, all builds/maps/tests and the four
dated captures. The linked reference also confirms `vdiv.f64` in VoiceLfo
Configure: double division here is hardware, while integer 64-bit division
and some integer conversions still call helpers. Do not infer software-double
cost from the C++ type alone. Integrated timing, independent SSL continuity,
full mixed-channel soak and physical listening remain open in HV-019.

## 2026-09-29 — Incremental SRAM helpers and longer qualification

This matched experiment keeps the previous sixteen owned callback bodies in
D2 in **both** images. It moves only the remaining TriggerEvent sort helpers,
filter reset/mode/config, envelope parameter setup, channel/pitch accessors,
Owner equality and admission count bodies from QSPI into D2. These are eighteen
additional unique bodies / 4,308 bytes in normal/profile, thirteen / 3,834 in
detail. Symbol aliases are not counted twice. The three ELF pairs preserve
every other sized named function/data address and size; selected call targets
and linker veneers necessarily differ. Baseline source is `9f44a3bf` with
subsequent documentation-only commits, excluding newer primary sample-format work.

Both controls reserve 32 KiB in CPU D2 and 32 KiB in QSPI. The selected helpers
have no pre-copy first use; startup-used libc remains in QSPI. All six builds
pass. For each flash, two halted 1 MHz SWD readbacks exactly match the complete
32 KiB expected copy before timing. Cache cleaning, instruction invalidation
and barriers follow the earlier D2 experiment. Profile ITCM / static DTCM /
AXI stay at 59,800 / 62,200 / 516,328 bytes; background plus reserved CPU D2
occupies 176,416 bytes. This padded experiment is not the production layout.

| UTC suffix | Extra helper placement | Mean cycles | Peak cycles | >=70 | >=80 | >=90 | >100 |
|---|---|---:|---:|---:|---:|---:|---:|
| 054011 | QSPI | 277,095.20 | 422,539 | 359 | 2 | 0 | 0 |
| 054253 | QSPI | 277,040.59 | 418,952 | 357 | 1 | 0 | 0 |
| 054619 | D2 | 277,127.72 | 360,630 | 336 | 0 | 0 | 0 |
| 054902 | D2 | 277,017.04 | 368,726 | 353 | 0 | 0 | 0 |

Each short run passes the established combined workload: 135 bursts, one
Pattern file cycle, 960,000 internal capture frames, eighteen complete inner
windows / 90,000 calls, no missing windows and sampled SD underruns/drops zero.
The paired D2 peaks are **75.1313% / 76.8179%**, versus **88.0290% / 87.2817%**
for the matched QSPI control. Pooled means are effectively unchanged; this
is a promising tail observation, not an established average improvement.
Optional diagnostic/source-reset/ITCM comparisons were not started after this
pair; their saved builds are not hardware measurements.

### Longer run prevents premature acceptance

A fresh flash of the identical D2 binary, with another exact double readback,
runs for **605.888 seconds** (`055349`). It completes 899 MIDI bursts, ten
Pattern file cycles and 960,000 internally recorded frames. All workload
assertions pass; sampled SD underruns/drops remain zero. It contains 121
complete inner windows / **605,000 calls**, no missing windows, 2,355 >=70%,
**seven >=80%, zero >=90%, zero overruns**, longest over-budget run zero.
Outer mean is **275,158.41**, maximum **420,146 cycles (87.5304%)** across
605,182 calls. Do not compare its mean directly with 90-second screens: the
fixed-duration internal capture and repeated file cycles have different weights.

**The requested under-80% peak gate is not met.** The longer observation
invalidates treating the short pair as qualification. It does not show a
physical audio fault or establish output continuity; no SSL acquisition was
performed in this trial. Source remains restored and saved. A production-sized
section, current-develop integration, fresh integrated controls and independent
output checks are separate subsequent work, with full mixed-channel/one-hour,
listening and active-import gates still open.

Profile QSPI SHA256:
`162869094f6332c004c18d52939cc043ebd2667baa23e0ce02cfe071b69e023f`.
Profile D2 and long-run SHA256:
`e7f9e1e4dd82ad3963c01d2d9c1669ff959d079bfcf38005f38c73027d1052e4`.
Evidence: `logs/iterate-d2extra-*`, address audit, exact patches/revision
sidecars, all build/maps, expected/double actual copies, and the five dated
captures. The newer production candidate is not represented by these hashes.


## 2026-09-29 — Integrated production-sized SRAM trial

The candidate selects the same measured callback bodies as the incremental D2
trial, removes its padding and QSPI reservation, and integrates onto `d3674eb1`
(including the newer sample-format work). It remains provisional while burst
experiments and output checks continue. Fresh integrated reference screens
replace comparisons against the older isolated-tree short pair.

The CPU-owned `.wavex_callback_text` is copied after hardware/ITCM initialization
and before USB/audio initialization, with aligned D-cache cleaning, I-cache
invalidation and barriers. Startup libc stays in QSPI. Normal/profile use
18,208 bytes; detail uses 18,336. Total CPU D2 use is 161,856 bytes in profile,
ITCM 59,800, static DTCM 62,200 and AXI 516,328. A post-link guard checks selected
emitted bodies and both unique live-admission instantiations; six host controls
cover aliases, veneers and placement failures. All three firmware builds,
997 Daisy tests and the formatting/hook checks pass. These are build/startup
facts, not qualification of callback capacity.

| UTC suffix | Image | Mean cycles | Peak cycles | >=70 | >=80 | >=90 | >100 |
|---|---|---:|---:|---:|---:|---:|---:|
| 060622 | Integrated reference | 279,848.89 | 473,653 | 775 | 4 | 1 | 0 |
| 060906 | Integrated reference | 279,825.73 | 474,060 | 769 | 7 | 2 | 0 |
| 062100 | Production-sized D2 | 276,730.85 | 422,517 | 359 | 1 | 0 | 0 |
| 062343 | Production-sized D2 | 276,646.12 | 428,307 | 360 | 2 | 0 | 0 |

Each run passes the fixed combined workload with 135 bursts, one Pattern file
cycle, 960,000 internally recorded frames, eighteen complete inner windows /
90,000 calls, no missing windows, and sampled SD underruns/drops zero. Candidate
peaks are **88.0244% / 89.2306%**, versus **98.6777% / 98.7625%**. Pooled mean
falls about **1.13%** and >=70% count falls from 1,544 to 719. Three >=80% blocks
remain. Neither the target margin nor independent output continuity is proven;
rare maxima require longer/interleaved observation.

### Fault during the pre-timing debugger sequence

The first candidate flash answered both-board readiness and had completed 1,154
callbacks. The subsequent OpenOCD attach reported an examine-end register-read
failure and stopped in HardFault. Two 18,208-byte SRAM readbacks nevertheless
matched each other and the linked image. No timing from that attempt is valid.

Captured CFSR is `0x01000000` (unaligned access), HFSR `0x40000000`; the exception
stack reports PC `0x9006efc4`, LR `0x9006453b`, in foreground
`SfzLoader::PumpEditorReply` / `PumpInstrumentLoad`, outside the relocated code.
Saved instruction bytes agree with the exact rebuilt candidate ELF. This does
**not** establish the cause: a debugger interaction is a hypothesis, not a
confirmed diagnosis. SWD reset recovered the board. A subsequent fresh flash
without debugger readback completes the two workload screens above without
another fault. Keep the incident open before accepting the placement; do not
silently discard it as measurement noise.

Reference profile SHA256:
`bdac504d6021523734e85ff45f19e6d9d102ed8c01d74b7e51f17e06360c1c9c`.
Candidate profile:
`b18e2cd6dcdb1e7bc5fab38c80477f1c66ebe89668ec20b813309404d3cc9aee`.
Candidate normal/detail:
`fac4fbe37a178d73444f0941a461de479d7c3a6320bc66d1e2b95ee96d13a226` /
`ce46c0942387b8e809a75405f667c6874396bc8871da96180b20e9357056b924`.
Evidence: `logs/iterate-integrated-control-bench.log`,
`logs/iterate-production-d2-*` (exact ELF, builds, source, expected/actual copies,
fault/register/stack recovery logs), and the four dated captures. Prepared
layer, exponent-cache and source-reset images are separate experiments; their
builds do not constitute timing results.


## 2026-09-29 — Focused SRAM burst scopes and rejected memoization trials

All three candidates below use the provisional production-sized D2 layout from
the preceding experiment, not the padded isolated-tree image. Their ordinary
reference is the `062100` / `062343` pair; no further placement is accepted by
these measurements.

### Focused diagnostic

A diagnostic retains burst materialization/admission/source/filter/envelope/LFO
setup, scheduler/exchange/commit, render/modulation and recording-capture scopes.
It omits the per-voice matrix/LFO/sample timers. Normal and detail-OFF outputs
remain byte-identical to the production D2 candidate. 997 tests and all builds
pass. Detail SHA256 is
`811c6e9a987fed582ce0fbda1479842f1e32bec795f18a5203c0d85a23665fc2`.

Capture `062725` passes the full 90-second workload; outer mean is 281,306.25
cycles and maximum 375,687. Its largest recorded callback (375,369 inner cycles)
has render 253,262, modulation 34,397, source initialization 8,907 / four starts,
admission 7,385 / four attempts, materialization 6,231, envelope initialization
1,494 and filter initialization 1,280. No preempting IRQ is recorded in that
callback. Across the eighteen peak records, admission reaches 35,983 cycles,
source setup 19,841, envelope setup 4,480 and Pattern commit 33,980. These maxima
belong to different callbacks and must not be added together. Inclusive parent
scopes overlap their children.

This capture does not reproduce the larger detail-OFF tail. Its lower maximum
is not a performance result or evidence that the workload is qualified. The
bounded envelope cost still limits the gain available from its precalculation;
render/sample-memory and burst grouping remain separate hypotheses. Evidence:
`logs/iterate-production-burst-coarse-*`, dated capture and attribution JSON.

### Owned validated-layer snapshot

The candidate validates slot identity/owner/channel constraints while building
an owned grouped snapshot, then avoids repeating those checks in the planner.
The raw-snapshot API retains full validation. 1,000 Daisy tests pass, including
252,000 raw/builder plan comparisons, invalid input, high-bit/unordered slots
and existing serial-versus-batch state/audio checks. All builds and placement
checks pass. This candidate is **rejected**: moving validation to each layer
raises whole-callback mean about 0.45%; code/layout effects are not isolated.

### Shared exponent memoization

A 48-byte callback-owned cache reuses the existing `exp2` result when another
voice has the exact same final exponent. Private caches, evolving sources and
per-slice destination evaluation remain; no approximation or destination hold
is introduced. Explicit initialization covers DTCM placement. 999 Daisy tests
pass, including changing routes/exponents across eight voices, aliasing and
nonfinite/zero recovery; all builds and placement checks pass. This candidate
is **rejected**: pooled mean rises about 0.10%, and its first under-80% peak does
not repeat. A short maximum alone cannot justify retaining the extra cache.

| UTC suffix | Candidate | Mean cycles | Peak cycles | >=70 | >=80 | >=90 | >100 |
|---|---|---:|---:|---:|---:|---:|---:|
| 063048 | Validated layers | 277,946.82 | 429,484 | 356 | 1 | 0 | 0 |
| 063331 | Validated layers | 277,926.27 | 427,017 | 358 | 1 | 0 | 0 |
| 063654 | Shared exponent | 276,988.62 | 360,663 | 358 | 0 | 0 | 0 |
| 063937 | Shared exponent | 276,940.66 | 424,635 | 357 | 1 | 0 | 0 |

Each run passes with 135 bursts, one Pattern cycle, 960,000 capture frames,
eighteen complete windows / 90,000 inner calls, zero missing windows and sampled
SD underruns/drops zero. No new SSL acquisition was made. Their source is
restored; exact patches, builds/tests and dated captures remain under
`logs/iterate-production-layer-proof-*` and `logs/iterate-production-shared-exp-*`.

| Candidate | Profile SHA256 | Normal SHA256 | Detail SHA256 |
|---|---|---|---|
| Validated layers | `e32914038b33fe01accc80a520a4b168835ba63cb02f354309c81e3d5079c0ce` | `b7296ad2fc811d06e96cfb7e588b680704ed311b6a7843332bd641f7e7963317` | `03bc9c7d11bd605126e851e21b25f9d1180c906d3e721a7fa337fa548e0f0268` |
| Shared exponent | `fa872632b3e129bc34ce5e9ff464d18568c609da828e738e76404fc1f02f5001` | `ab4bab4f685e9ebcdc9f83ecb5d81965f94c1fa5353a0add98ba62e558b22930` | `6743ce5296aafb24c27101d3b0591c1f72b23324e5feab55073475dfbf8b173a` |


## 2026-09-29 — Byte-controlled resident sample-memory comparison

A diagnostic prepares the same 512-frame stereo source window beginning at
frame 441,000 in the 44.1 kHz fixture. Both images reserve a 2,048-byte CPU D2
buffer and copy the window once before publishing the prepared voice map. The
control retains the SDRAM pointer; the candidate selects the D2 copy. Every
other code/data address and binary byte matches: one immutable selection byte
is the only difference in each normal/profile/detail pair. The source is
rebased identically in both images, preserving PCM, loops and DSP settings.
This is one fixture per boot, not a production cache or a general lifetime
model. Fresh flashes bracket the interleaved SDRAM/SRAM/SRAM/SDRAM sequence.

998 Daisy tests and all three builds pass. The added reused-source comparison
covers both oscillators, mono/stereo inputs, four channel modes, pitch changes,
fades and crossfades with bit-identical output. The foreground diagnostic logs
exactly one source-window copy in each measured run. Profile ITCM is 59,800
bytes, static DTCM 62,200, AXI 516,360 and CPU D2 total 163,904.

| UTC suffix | Source | Mean cycles | Peak cycles | >=70 | >=80 | >=90 | >100 |
|---|---|---:|---:|---:|---:|---:|---:|
| 064324 | SDRAM | 277,769.29 | 428,207 | 360 | 1 | 0 | 0 |
| 064644 | SRAM | 276,256.14 | 417,133 | 358 | 2 | 0 | 0 |
| 065005 | SRAM | 276,264.80 | 415,564 | 355 | 0 | 0 | 0 |
| 065327 | SDRAM | 277,756.75 | 427,645 | 358 | 2 | 0 | 0 |

Each 90-second run passes 135 bursts, one Pattern cycle, 960,000 captured frames,
eighteen complete windows / 90,000 inner calls, zero missing windows and zero
sampled SD underruns/drops. SRAM reduces pooled mean about **0.54%**, with
**86.90% / 86.58%** outer peaks versus **89.21% / 89.09%** for SDRAM. It does not
reach the 80% target. Source-memory cost contributes modestly in this small-loop
fixture; these results do not establish it as the dominant remaining tail cost.
The second SRAM screen has no inner >=80% count but an outer peak above 80%:
the timers cover different windows/call populations, so this is not evidence
of an interrupt cause without exact callback correlation. Some independent
host builds ran concurrently; final qualification needs a longer quiet run.

No SSL acquisition was made. All source changes are restored. Preserve output,
listening, longer-load and the provisional D2 fault gates. Evidence:
`logs/iterate-source-memory-*`, especially the byte audit, interleaved runner,
source observations, build/test logs, archived patch and four dated captures.

| Image | SDRAM SHA256 | SRAM SHA256 |
|---|---|---|
| Profile | `5371e8063e4cf6f482d3e2653f647ee53695a635861b99ea739a0753de8956f1` | `e52d56eeb19741548b2eab7169a3a88ddfc846d2a24f9942a1bb318b8bf5e1c5` |
| Normal | `66ddaf94b67c96b58fa73c729060e57f88338a759cc5014b0b829fa6fe266995` | `46d8286a7462b0afbd039b2e471cb3e49500f37925686637a10e44bccae1e139` |
| Detail | `5b35664217eadfae7c2a2daa5477658c8971a57d921a98ae723aa89a226f2216` | `8a78a8ab8f2f8c28cd0e5f9c00068fb91cf7d10da8df4cb61fa052109dd13e5c` |


## 2026-09-29 — Owned batch-group cache and integrated exact-frame arithmetic

Both candidates use the provisional production-sized D2 image. The owned
batch cache makes the working slot array private: writes invalidate derived
identity/owner/channel groups, while accepted admissions update those groups
in place. Request-specific release/choke eligibility is still recomputed,
and the original Admission validator remains unchanged. Rejection cannot
mutate the working slots. 998 Daisy tests pass, including 12,000 cached versus
fresh grouping comparisons with rejection, mutations and invalid indices,
and the existing serial-versus-batch state/audio checks. The extra bounded
state is local to a batch; static DTCM is unchanged.

The independently tested exact-frame candidate uses the previously verified
quotient/remainder conversion for floor(milliseconds * rate / 1000), preserving
saturation and zero cases without enlarging the trigger record. It passes
514 shared and 997 Daisy tests. Both candidates pass all three firmware builds
and callback-placement checks.

| UTC suffix | Candidate | Mean cycles | Peak cycles | >=70 | >=80 | >=90 | >100 |
|---|---|---:|---:|---:|---:|---:|---:|
| 065800 | Group cache | 276,890.68 | 402,659 | 357 | 2 | 0 | 0 |
| 070042 | Group cache | 276,795.18 | 407,462 | 355 | 1 | 0 | 0 |
| 070406 | Exact frames | 276,581.47 | 360,256 | 341 | 0 | 0 | 0 |
| 070649 | Exact frames | 276,536.78 | 426,507 | 347 | 1 | 0 | 0 |

All four 90-second screens pass 135 bursts, one Pattern cycle, 960,000 capture
frames, eighteen complete windows / 90,000 inner calls, zero missing windows
and zero sampled SD underruns/drops. Group-cache peaks are **83.89% / 84.89%**;
mean is essentially unchanged against the earlier production D2 reference.
Exact-frame peaks are **75.05% / 88.86%**: its low first maximum does not repeat.
Neither reaches the target or is adopted. Their combination is a distinct
pending test; no combined timing benefit is implied. Fresh controls and longer
qualification remain necessary. No new independent output capture was made.

Source is restored after each independent build. Exact patches, builds/tests,
ELFs and dated captures are archived under `logs/iterate-production-group-cache-*`
and `logs/iterate-production-frame-*`, with test logs also under
`logs/iterate-group-cache-*`. The frame header/test are archived separately.

| Candidate | Profile SHA256 | Normal SHA256 | Detail SHA256 |
|---|---|---|---|
| Group cache | `18d54900ca91b0601a1746dc6bace213253932464d9c4813ebd70eb0bdd37fb2` | `3f4230be82a306a34f9a05fd7f5a8ccff2dcb327dab4a61297f19ff045b4e8cc` | `7314a3c3c9e37915fa0562d306cceed963f9931b10b0dfe4e1654aec66fae229` |
| Exact frames | `9184cd5612755c4287c4f6f4aa4632249df094e46fbd6272cc1050f46be4ebdd` | `1f5b8bd505bcccb2487538f8bf6bb6278936d9cbdcdfa75d9be94e2876feaf1a` | `93a0af57932b42bb5a82cd0e01af76f001888bdfd1e67add9393e3ae385aaef6` |


## 2026-09-29 — Source reset and retained exponent-cache trials

Two independent candidates retain the provisional production D2 layout. The
first skips clearing a secondary source immediately before InitSource writes
all of its state, while still clearing absent/invalid sources. The second
retains each voice's pure exponent/result memo across note reuse; destination
values still reset and every slice evaluates current modulation sources.
VoiceManager initialization still clears the cache. Neither changes record
sizes or introduces shared cache ownership.

Each passes 998 Daisy tests and all three firmware builds/placement checks.
Source-reset coverage compares reused and fresh voices through twelve source
changes, while cache-retention coverage compares thirty-six retriggers and
changing routes/exponents against fresh voices. These changes are **rejected**:
mean differences against the earlier D2 reference are negligible, and neither
establishes a repeatable peak gain or the target margin.

| UTC suffix | Candidate | Mean cycles | Peak cycles | >=70 | >=80 | >=90 | >100 |
|---|---|---:|---:|---:|---:|---:|---:|
| 071011 | Source reset | 276,702.91 | 417,169 | 354 | 1 | 0 | 0 |
| 071253 | Source reset | 276,630.36 | 425,809 | 352 | 2 | 0 | 0 |
| 071615 | Retained memo | 276,597.17 | 418,968 | 352 | 2 | 0 | 0 |
| 071859 | Retained memo | 276,552.05 | 422,299 | 359 | 3 | 0 | 0 |

Peaks remain 86.91% / 88.71% and 87.29% / 87.98%, respectively. Each screen
passes 135 bursts, one Pattern cycle, 960,000 capture frames, eighteen complete
windows / 90,000 inner calls, zero missing windows and zero sampled SD
underruns/drops. There is no independent output acquisition. Source is restored;
patches, exact images/ELFs, builds/tests and dated captures are archived under
`logs/iterate-production-secondary-*` and `logs/iterate-production-retain-exp-*`.

| Candidate | Profile SHA256 | Normal SHA256 | Detail SHA256 |
|---|---|---|---|
| Source reset | `fa91113eb613f81005726dcc3a8fc846c2ef131fcb7285b473736b2fe7ac0540` | `aec2bf8c095068e6b11f912d08557a48f89a8d5bf793d6f699882e931ca5b249` | `3c501f72944d7145689b54b497109373a012ef3c50a7bb272ca1ccf7c3913cac` |
| Retained memo | `d806f65480fc4462aaaa89eb6bfbaaa97efda0884a8463148b0417d0db0715ba` | `7d9aa93cc934752bc0c78d3906e5502ae8a0d8926ebb13c33089501b5eaf3893` | `191c88ce745ddd7f5b53d9964fc72cc2c9a37c16d296670f6364a708b0672eeb` |


## 2026-09-29 — Starting the render loop at the active offset (rejected)

A one-line loop transformation begins RenderAdd at the clamped start offset,
removing the per-sample skip of the silent prefix. Delayed-start and release
semantics are unchanged; all 997 Daisy tests and three firmware builds pass.
It uses the provisional production D2 layout. This candidate is **rejected**:
pooled mean rises about **5.04%**, despite fewer source-level checks.

| UTC suffix | Mean cycles | Peak cycles | >=70 | >=80 | >=90 | >100 |
|---|---:|---:|---:|---:|---:|---:|
| 072246 | 290,625.07 | 441,610 | 423 | 2 | 1 | 0 |
| 072529 | 290,658.50 | 382,582 | 428 | 0 | 0 | 0 |

Peaks are 92.00% / 79.70%; the second low maximum does not erase the first
breach or the repeatable mean regression. Both screens pass 135 bursts, one
Pattern cycle, 960,000 capture frames, eighteen complete windows / 90,000 inner
calls, zero missing windows and zero sampled SD underruns/drops. No output
acquisition was made, and the original loop is restored.

RenderAdd retains address 0x2484 but grows from 7,444 to 7,472 bytes. Static
instruction and stack-load/store counts change, confirming different register
allocation/generated code. Those static totals are not dynamic sample-loop
costs. Other following code addresses are not held fixed, so this comparison
does not isolate register allocation from layout as the cause. Evidence:
`logs/iterate-render-offset-*`, `logs/iterate-render-{d2,render-offset}-body.txt`,
`logs/iterate-production-render-offset-*` and the dated captures.

Profile SHA256:
`94f93dc02005068663b4d90810ca9c4d1309f271c099b480084f964f4208feaa`.
Normal/detail SHA256:
`2e0355a73a2faf05a3b9434ad26683c245aeb81e7c2cdef52bada1990db8d2f2` /
`d9676ac9f8f3366c476a12ed23e567502ba0262ce8c2f9b3a1325aef9ee11676`.


## 2026-09-29 — Combined group cache and exact-frame arithmetic (not retained)

Combine only the two independently tested changes above on the provisional
production D2 image: owned batch grouping and exact source-frame conversion.
No new record fields, render-loop changes, source-reset shortcuts or exponent
memo retention are included. 998 Daisy and 514 shared tests pass, as do all
three builds and callback-placement checks. Profile ITCM is 60,040 bytes,
static DTCM 62,200, AXI 516,328 and CPU D2 total 162,240.

| UTC suffix | Mean cycles | Peak cycles | >=70 | >=80 | >=90 | >100 |
|---|---:|---:|---:|---:|---:|---:|
| 072850 | 276,912.32 | 415,914 | 337 | 2 | 0 | 0 |
| 073133 | 276,903.03 | 398,863 | 353 | 1 | 0 | 0 |

Peaks are **86.65% / 83.10%**, and pooled mean is about 0.08% above the earlier
production D2 reference. The combination does not reach the target or establish
a repeatable whole-callback benefit; it is **not retained**. Both screens pass
135 bursts, one Pattern cycle, 960,000 capture frames, eighteen complete
windows / 90,000 inner calls, zero missing windows and zero sampled SD
underruns/drops. Output continuity and longer/full-load acceptance remain open.

Source is restored. Evidence: `logs/iterate-group-frame-*`,
`logs/iterate-production-group-frame-*`, the separately archived exact-frame
header/test and dated captures. Profile SHA256:
`72804626acbd0eaf361a4798cd3067ff27721c3ab72f8c5db1716d039ea2769b`.
Normal/detail:
`4735b1054eaeea600dc599339f8e1b37edbd35c001cbd0d54f182a7dbd6f5110` /
`33fe96c2b7d9c3a6722066edbcb40e31a95472fd8804e7fa4a9fe2c1216cf49f`.


## 2026-09-29 — Address-controlled runtime-helper SRAM placement

Both diagnostic images reserve 32 KiB of CPU D2 code and 4 KiB of QSPI space.
The same owned callback functions remain in D2; only libgcc's unsigned 64-bit
divide wrapper/kernel and double-to-unsigned-64 conversion move. Their three
archive objects total 812 code bytes. All unrelated named function/data
addresses and sizes match in normal/profile/detail images; veneers remain
with their callers. All three configurations build and pass placement guards.
The existing startup copy/cache-barrier sequence initializes the D2 range.

An initial, **never flashed**, wider selection also included the object holding
unsigned-64-to-double conversion. The expanded disassembly audit found static
constructors calling cosf and then another helper in that shared object before
SRAM initialization. The whole shared object stays in QSPI. The final three
objects have no paths from the enumerated constructors or pre-copy startup
roots, following direct calls, tail branches and veneers. This does not resolve
arbitrary indirect calls by itself; startup source ordering was also checked.

The divide object's CANTUNWIND descriptor cannot encode the QSPI-to-D2 distance
with R_ARM_PREL31. Both diagnostic link scripts discard only that object's
ARM exidx/extab inputs. Exceptions are disabled; no libc or general unwind
sections are moved or discarded. This remains a diagnostic linker change,
not an accepted production policy.

| UTC suffix | Helpers | Mean cycles | Peak cycles | >=70 | >=80 | >=90 | >100 |
|---|---|---:|---:|---:|---:|---:|---:|
| 073454 | QSPI | 275,630.19 | 412,357 | 357 | 1 | 0 | 0 |
| 073737 | QSPI | 275,559.67 | 361,739 | 351 | 0 | 0 | 0 |
| 074059 | SRAM | 274,683.12 | 361,461 | 338 | 0 | 0 | 0 |
| 074342 | SRAM | 274,705.80 | 363,178 | 356 | 0 | 0 | 0 |

SRAM lowers pooled mean about **0.33%**; its two observed peaks are
**75.30% / 75.66%**. This is a promising short pair, not target qualification:
the padded layout needs an integrated-image retest and longer load. Each
90-second screen passes 135 bursts, one Pattern cycle, 960,000 capture frames,
eighteen complete windows / 90,000 inner calls, zero missing windows and zero
sampled SD underruns/drops. No independent output acquisition was made. The
provisional D2 debugger-sequence fault remains open.

Source is restored. Evidence: `logs/iterate-runtime-*`,
`logs/iterate-sram-math-*`, address and startup audits (including the rejected
initial audit), exact images/ELFs and dated captures. An unpadded production
candidate is built separately under `logs/iterate-production-runtime-*`; its
build/startup audit is not yet a measured result.

| Image | QSPI SHA256 | SRAM SHA256 |
|---|---|---|
| Profile | `a59da224253b233f7dc0169e485a90f19185a1b47442897467feca54198deb46` | `d93ad7f80ae5f49a1e50fff0fcf1feca4f27d258d7827d4cd720a7fc9a3f4c98` |
| Normal | `555b989ce23ee1edab985650e1064213ead67288e22c00d0bf0f543bae02c0f2` | `04c81ff11b330e0056c83dcdfcaf9e580f604ad5fb8114953a14fb268f53d75a` |
| Detail | `9fda0c5a3a1e8a0983e40de06cb46c7daffe558e6ed3a9a6976975672c2d738b` | `374d97e12c587729c67b6d97c7f271bd5899cdc1d70cd6be4b2486e26d67bbd2` |


## 2026-09-29 — Matched two-body live-batch ITCM placement (not retained)

This isolated-tree diagnostic holds all unrelated named code/data addresses
and sizes fixed in normal/profile/detail images. Both images move cold
TriggerGroup and ApplyTransport bodies into the same reserved QSPI span.
The two live TriggerBatch bodies occupy either a fixed QSPI span or the final
8 KiB of ITCM; both images reserve the same spans, including a full 64 KiB ITCM
allocation. No admission, DSP or data-ownership behavior changes. All three
builds and address audits pass. This pair has its own control and must not be
compared directly with the integrated D2/runtime images.

| UTC suffix | Live batches | Mean cycles | Peak cycles | >=70 | >=80 | >=90 | >100 |
|---|---|---:|---:|---:|---:|---:|---:|
| 074706 | QSPI | 279,032.89 | 477,180 | 771 | 6 | 2 | 0 |
| 074949 | QSPI | 278,968.40 | 471,342 | 764 | 5 | 1 | 0 |
| 075312 | ITCM | 278,918.82 | 397,494 | 746 | 1 | 0 | 0 |
| 075555 | ITCM | 278,902.56 | 452,053 | 756 | 3 | 2 | 0 |

Pooled mean improves only about **0.03%**. ITCM peaks are **82.81% / 94.18%**
versus **99.41% / 98.20%** for QSPI; >=80% counts fall from eleven to four,
but the large tail remains and this pair does not reach the target. The layout
is **not retained**. Any revisit must justify the scarce ITCM budget against
the already tested D2 alternatives, rather than treating one lower maximum
as reliable capacity margin.

Each screen passes 135 bursts, one Pattern cycle, 960,000 capture frames,
eighteen complete windows / 90,000 inner calls, zero missing windows and zero
sampled SD underruns/drops. No independent output acquisition was made. Source
is restored. Evidence: `logs/iterate-live-*`, matched address audit, exact
images/ELFs and dated captures; the source sidecars identify the isolated base.

| Image | QSPI SHA256 | ITCM SHA256 |
|---|---|---|
| Profile | `983656c96ecd9dcfa5bc0be151f13e47db47fefdaf4d6fe06a31745a806f5f9d` | `bcda83b13d045a17907467ec3bb006f9813192b94b5255aa90b57ffe1c7a42ae` |
| Normal | `8a8b5cb2225b871492214520cf4de1877af49f12beac5ccd04083a3cd7778412` | `bf5b87836dcf674433252389a0366de72af4ddf7322f33dc060098ea1e8a23df` |
| Detail | `e2e49d78c8409027ea38798bb72a1247e64b79576fd2bc8a6a4ee73814c204c5` | `56b323314094b03b5a25780257f395067ca46b38a529d864366ea74ac386f3d3` |


## 2026-09-29 — Integrated runtime-helper placement (partial gain)

Remove the diagnostic padding while retaining the same audited three libgcc
objects in the provisional CPU D2 callback section. The shared constructor-used
conversion object remains in QSPI, and the narrow CANTUNWIND discard remains
explicit. All three builds/placement checks and the expanded startup audit
pass. This is a separate integrated image, not the byte/address-matched pair.

| UTC suffix | Mean cycles | Peak cycles | >=70 | >=80 | >=90 | >100 |
|---|---:|---:|---:|---:|---:|---:|
| 080019 | 275,009.37 | 359,786 | 340 | 0 | 0 | 0 |
| 080302 | 275,012.83 | 411,282 | 356 | 2 | 0 | 0 |

The first **74.96%** peak does not repeat: the second reaches **85.68%**. Mean
is about **0.61%** below the earlier production D2 pair, but code layout is not
held fixed in that integration comparison. This is a partial gain, **not target
qualification or production adoption**. The next independent candidate is
specialized Mono/stereo rendering; longer focused attribution remains useful
if the rare tail persists.

Each screen passes 135 bursts, one Pattern cycle, 960,000 capture frames,
eighteen complete windows / 90,000 inner calls, zero missing windows and zero
sampled SD underruns/drops. No SSL acquisition was made. The earlier debugger
fault, independent output and longer/full-load gates remain open. Source is
restored to the provisional D2 base. Evidence:
`logs/iterate-production-runtime-*`, integrated build/startup audit, archived
linker patch and dated captures.

Profile SHA256:
`0151b9428f7affd18525d7058acac69a42f884ec1070038bc5c3aa68332cf479`.
Normal/detail:
`0b8346711cf37fb0970cd63261345650b2b593d4c0fbc73e0d043c88020781ee` /
`7bc08a6942c479865a65d1d07739db526b333df118036a2427a080f8da3834ba`.

## 2026-09-29 — Specialized Mono/stereo sample loops

Select the mono or stereo sample loop once per voice/slice using two always-inline
instantiations. Source stepping, filters, envelopes, accumulation and the original
start-offset loop remain unchanged. A frozen host reference compares output and
meters byte-for-byte across both filter topologies, four channel reservations,
single/dual sources, loops, fades, delayed starts and scheduled releases.
All 998 Daisy tests and normal/profile/detail builds pass. The device contains
no reference implementation. Profile ITCM grows from 59,800 to 63,952 bytes;
normal/detail use 63,552 / 64,128 bytes. DTCM remains 62,200 bytes.

| UTC suffix | Duration | Mean cycles | Peak cycles | >=70 | >=80 | >=90 | >100 |
|---|---:|---:|---:|---:|---:|---:|---:|
| 080626 | 90 s | 274,667.23 | 358,357 | 345 | 0 | 0 | 0 |
| 080909 | 90 s | 274,645.33 | 358,820 | 351 | 0 | 0 | 0 |
| 081503 | 600 s | 272,785.13 | 414,599 | 2,330 | 7 | 0 | 0 |

Both short screens pass 135 bursts, one Pattern cycle, 960,000 recording frames,
eighteen complete windows / 90,000 inner calls, no missing windows and zero
sampled SD underruns/drops. Peaks are **74.66% / 74.75%**; pooled mean is about
**0.73%** below the earlier production D2 pair. Code layout is not held fixed.
The fresh ten-minute qualification reaches **86.37%**: seven of 600,000 inner
callbacks exceed the target, with no deadline overruns. It completes 897 bursts,
nine Pattern cycles, 960,000 recording frames and 120 complete windows, with no
missing windows or sampled SD underruns/drops. The longer mean is not directly
comparable with the short pair because recording occupies a smaller share of
the run. This remains a partial improvement, not target qualification or
production adoption. A longer focused burst capture follows. The provisional
D2 debugger fault, independent output and full-load/listening gates stay open.

Source is archived and restored to the provisional D2 base. Evidence:
`logs/iterate-mono-render-*`, `logs/iterate-production-mono-render-*` and dated
captures. Profile SHA256:
`71345f0d79fd417f16f95583ec5ed591eac23da20c0ed420805ad6f54ae7df46`.
Normal/detail:
`484bc5ae667b374c24a229c5f3648aeb47ac0e007e1212d8996594592d9a1949` /
`cbbd3ab3a803002431b78cfd0fb040d719fe38d722522fc61ed133de49145f93`.

## 2026-09-29 — Longer focused burst attribution

The existing focused-burst image (`811c6e9a987fed582ce0fbda1479842f1e32bec795f18a5203c0d85a23665fc2`)
completes 600.119 seconds: 895 bursts, nine Pattern cycles, 960,000 recording
frames, 120 complete windows / 600,000 inner calls, no missing windows and zero
sampled SD underruns/drops. Mean is 279,814.09 cycles, outer peak 458,326, with
2,460 / 11 / 3 / 0 callbacks at >=70 / >=80 / >=90 / >100%. These totals include
diagnostic overhead and are not a capacity comparison with detail OFF.

Worst inner callback: window 111, block 550,911, **458,008 cycles**. Its disjoint
exclusive stages include:

| Work | Cycles | Calls |
|---|---:|---:|
| Render | 148,620 | 1 slice |
| Admission planner | 74,860 | 35 |
| Remaining sequencer work | 41,159 | 1 |
| Remaining live queue work | 38,748 | 1 |
| Materialization | 21,875 | 16 layers |
| Source initialization | 20,913 | 16 voices |
| Remaining batch bookkeeping | 20,177 | 51 scopes |
| Modulation | 17,206 | 1 slice |
| Scheduling | 13,998 | 1 |
| LFO initialization | 12,560 | 16 voices |
| Envelope initialization | 5,972 | 16 voices |
| Filter initialization | 5,080 | 16 voices |
| Pattern commit | 3,485 | 1 |

No overlapping IRQ is recorded in any of the eleven selected >=80% callbacks.
They contain either 19 admissions / 12 starts or 35 admissions / 16 starts.
This repeats the earlier live/sequencer collision finding after the intervening
optimizations; it does not implicate a new handoff or envelope bottleneck.
The worst record has no map refresh or live-parameter application.

Survivor-only materialization already operates within each batch. Avoiding
additional setup across batches would require preserving intervening releases,
held-key identities, controls, sample offsets, RNG and stealing/choke order.
Do not silently merge or defer those boundaries. The next small experiment
targets repeated held-key free-slot lookup, including insertion, rather than
repeating the rejected availability-only counter.

Evidence: `logs/stereo-0-ladder-20260929-082753.{log,json}`,
`logs/iterate-production-burst-long-{attribution,outliers}.json` and the archived
focused image/patch. Independent output, debugger fault, full capacity and human
listening remain open.

## 2026-09-29 — Debugger-sequence control and SRAM readback repeat

Fresh-flash the unchanged integrated profile (`bdac504d6021523734e85ff45f19e6d9d102ed8c01d74b7e51f17e06360c1c9c`),
then repeat attach, halt, register/fault-status reads, an 18,208-byte D2 dump,
resume and a console readiness probe five times. Repeat on the provisional D2
profile (`b18e2cd6dcdb1e7bc5fab38c80477f1c66ebe89668ec20b813309404d3cc9aee`).
Use the same OpenOCD 0.12.0 / HLA-SWD / ST-LINK V2J29S7 setup at 1 MHz.

Both images complete all five cycles without a HardFault and respond after
each resume. All five candidate dumps match the linked callback section exactly.
The control's initial second connection failed before target examination;
retrying with a one-second gap between sessions completed the remaining cycles.
That probe connection failure is not a firmware fault. Its observed error is
preserved in a separate note because the retry reused that attempt's log path.

The earlier UNALIGNED fault is **not reproduced or explained**. These checks
reduce the reproducibility concern but do not prove the original failure was
debugger-caused or close the recovery gate. No performance result is taken
while the target is halted, and no output-continuity claim follows from readback.
Evidence: `logs/iterate-debugger-{control,d2}-*`,
`logs/iterate-debugger-comparison.json` and the original fault capture.

## 2026-09-29 — Held-key free-slot bitmap (rejected)

Unlike the earlier availability-only count, two callback-owned 32-bit free-slot
masks replace both Available's search and Add's first-free-slot search. Init,
Remove and Clear maintain the velocity-zero invariant; allocation still chooses
the lowest free index. Zero-velocity and full-refusal behavior are preserved.
Static DTCM grows eight bytes to 62,208. No cross-domain state is introduced.

All **999 Daisy tests** pass, including a chronological held-note history oracle
over capacity pressure and 4,096 release/clear/refill operations, plus explicit
zero-velocity/capacity coverage. Normal/profile/detail builds and placement
checks pass. Profile ITCM is 59,744 bytes. Whole-image layout changes, so this
does not isolate bitmap arithmetic from code placement.

| UTC suffix | Mean cycles | Peak cycles | >=70 | >=80 | >=90 | >100 |
|---|---:|---:|---:|---:|---:|---:|
| 084449 | 279,661.02 | 424,835 | 357 | 1 | 0 | 0 |
| 084732 | 279,628.70 | 420,169 | 352 | 1 | 0 | 0 |

Mean regresses about **1.07%** versus the earlier production D2 pair; peaks are
**88.51% / 87.54%**. Reject the bitmap and restore the original scans. Each
90-second screen passes 135 bursts, one Pattern cycle, 960,000 recording frames,
18 complete windows / 90,000 inner calls, no missing windows and zero sampled
SD underruns/drops. No output acquisition was made.

Evidence: `logs/iterate-held-slots-*`, `logs/iterate-production-held-slots-*`
and dated captures. Profile SHA256:
`8e191d036105458abf16d2acec1f5396b76a4e29e86adcde70cd882e599e8ebb`.
Normal/detail:
`e13e98ee66a4a547bbb000ace39a1ffffb54e9a25676f83bde0574fc2e6c5df0` /
`dcce2403f7a7c17b23762dd6d4b3e7c061b7ed75db8e7bb1dd6771f02941be8f`.

## 2026-09-29 — Immutable held-policy reuse (rejected)

Cache each selected request's held-key policy in a callback-local 32-entry bool
array. Describe and Admitted reuse it; capacity remains a live check after each
admission. Reused selection indices overwrite their policy after release
barriers. No map or held-key lifetime changes are introduced. All **998 Daisy
tests** pass, including mixed gated/one-shot Mono requests, release barriers,
selection reuse and fallback. Normal/profile/detail builds and placement checks
pass. Whole-image placement changes, so arithmetic alone is not isolated.

| UTC suffix | Mean cycles | Peak cycles | >=70 | >=80 | >=90 | >100 |
|---|---:|---:|---:|---:|---:|---:|
| 085055 | 276,815.20 | 430,605 | 355 | 2 | 0 | 0 |
| 085338 | 276,742.46 | 432,220 | 363 | 4 | 0 | 0 |

Mean changes only +0.03% versus the production D2 pair; peaks remain
**89.71% / 90.05%**. Reject and restore the original policy lookup. Both
90-second screens pass 135 bursts, one Pattern cycle, 960,000 recording frames,
18 complete windows / 90,000 inner calls, no missing windows and zero sampled
SD underruns/drops. No independent output acquisition was made.

Evidence: `logs/iterate-held-policy-*`,
`logs/iterate-production-held-policy-profile-bench.log` and dated captures.
Profile SHA256: `291e7da7830fa18dcd5a28c51327962efaea6aaa6a5223e7ce1a4d3771ab19e5`.
Normal/detail: `57a54a1644a428d1eced5da3aecb7e0604f393b6d1b2ff4e4be8b72b1195a9c6` /
`850673af759a0144e2dec085129e68f4540c10dd29af79befa1ffd2935eb8066`.

## 2026-09-29 — Combined group cache, specialized render and runtime placement

Combine the independently measured owned group cache, Mono/stereo render
specialization and three startup-audited libgcc SRAM objects on the provisional
D2 placement. All **999 Daisy tests** pass; normal/profile/detail builds pass
placement checks. Profile ITCM is 64,152 bytes, normal 63,752, detail 60,856;
static DTCM remains 62,200. No resource/workload limit changes are made.

The detailed build emitted the sequencer batch out of line into QSPI. Broaden
the input-section selector to every emitted TriggerBatch body: the detailed
sequencer instance is now at `0x30009c48`, size 4,544. Normal/profile binaries
remain byte-identical after this correction. The expanded direct/tail/veneer
startup audit finds no pre-copy path into the selected SRAM functions; indirect
calls remain a source-review limitation. Runtime relocation retains the earlier
shared-object exclusions and narrow CANTUNWIND-section discard.

| UTC suffix | Mean cycles | Peak cycles | >=70 | >=80 | >=90 | >100 |
|---|---:|---:|---:|---:|---:|---:|
| 090011 | 273,196.66 | 356,350 | 319 | 0 | 0 | 0 |
| 090254 | 273,150.58 | 393,272 | 346 | 1 | 0 | 0 |

Pooled mean falls about **1.27%** versus the provisional D2 pair, but peaks are
**74.24% / 81.93%**. The repeated sub-80% target is not met, so no ten-minute
qualification follows this pair. Layout changes prevent attributing the combined
gain to any one operation. Each 90-second screen passes 135 bursts, one Pattern
cycle, 960,000 recording frames, 18 complete windows / 90,000 inner calls, no
missing windows and zero sampled SD underruns/drops. No SSL acquisition was
made. Source experiments are archived/restored; D2 adoption remains provisional.

Profile SHA256: `f663fbb787362b66e4e2132cd00bc4ced1822c0b9af81285e3e54754fbafaef3`.
Normal/detail: `9cfb6d5acf23126f0a4ca52c92b35252dde1c300309c7c3e96da5cf4cd35318f` /
`95a3d53c761e87a1dbcf04fdba99acfc0131eb8a3572a57b97ab46eab5482117`.
Evidence: `logs/iterate-combined-burst-*`, `logs/iterate-production-combined-burst-*`
and dated captures. Original debugger fault, independent output, full capacity
and human listening remain open.

## 2026-09-29 — Reusing private batch validation (not retained)

Extend the owned group cache with a validity proof. Raw Admission::Build still
validates every snapshot; only the friend batch's private implementation can
reuse proof. The first successful admission validates the grouped state and
request; subsequent commits remove whole groups and insert disjoint valid
costs. Every external slot write forces rebuilding and validation. Duplicate
incoming identities also force original regrouping before the next request.
Rejections leave musical state unchanged; request validation is never skipped.

All **999 Daisy tests** pass, including 12,000 cached-versus-fresh comparisons,
explicit invalid writes, duplicate identities, rejection, and existing
serial/batched state/audio checks. Normal/profile/detail builds and placement
checks pass. This is a whole-image test, not a byte-controlled arithmetic test.

| UTC suffix | Mean cycles | Peak cycles | >=70 | >=80 | >=90 | >100 |
|---|---:|---:|---:|---:|---:|---:|
| 090822 | 278,083.56 | 415,667 | 355 | 3 | 0 | 0 |
| 091105 | 278,029.55 | 410,656 | 356 | 1 | 0 | 0 |

Mean rises about **0.44%** versus the owned-group-cache pair (0.49% versus
the D2 base). Peaks are **86.60% / 85.55%**. The isolated candidate is not
retained. Both 90-second screens pass 135 bursts, one Pattern cycle, 960,000
recording frames, 18 complete windows / 90,000 inner calls, no missing windows
and zero sampled SD underruns/drops. No output capture was made.

Profile SHA256: `7b27ee0c1247e610f084a090fed6271712029d2fd6190ed17c09900ab4f88083`.
Normal/detail: `d5d61c46e21e9775fbf40e548052c6ddcfd2800d72fbaf282aff30b986bf11e2` /
`0498f08c6d1ae0a511b0f3e944384850685ecf86342b199d9f64ba7038aec06b`.
Evidence: `logs/iterate-validation-cache-*`,
`logs/iterate-production-validation-cache-*` and dated captures.

## 2026-09-29 — Validation-cache combination (not retained)

Add private validation-proof reuse to the group/render/runtime combination.
All **1,000 Daisy tests** pass, all three builds pass placement checks, and the
expanded startup audit reports no direct/tail/veneer path into SRAM before its
copy. Profile ITCM is 64,288 bytes, normal 63,888, detail 60,856; DTCM is 62,200.
No callback workload or musical ordering changes are made.

| UTC suffix | Mean cycles | Peak cycles | >=70 | >=80 | >=90 | >100 |
|---|---:|---:|---:|---:|---:|---:|
| 091449 | 272,964.72 | 354,516 | 295 | 0 | 0 | 0 |
| 091731 | 272,897.51 | 402,588 | 316 | 1 | 0 | 0 |

Mean improves only about **0.09%** against the previous combination. Peaks are
**73.86% / 83.87%**; the target still fails on repeat. Do not retain the extra
cache/proof complexity on this evidence. Each screen passes 135 bursts, one
Pattern cycle, 960,000 recording frames, 18 complete windows / 90,000 inner
calls, no missing windows and zero sampled SD underruns/drops. No SSL capture
was made; these short results do not qualify longer load or output continuity.

Profile SHA256: `803a597941fbb50060612db70bb87071e4cfca830b59f586a1e9574c38fa2c15`.
Normal/detail: `2d9980e7ac2caf12bc636eb3705f0446d9f8f677a7ed9277c60c57e15e4cf61d` /
`f09f9d98fa26eb807dfddff87b866ebf529db11c31e248181360c2190a2496a3`.
Evidence: `logs/iterate-validated-combination-*`,
`logs/iterate-production-validated-combination-*` and dated captures.

## 2026-09-29 — Address-matched next-layer prefetch (target failed)

Materialize preloads the next selected layer's immutable trigger records, one
32-byte step plus the final byte per record. The final-byte hint covers an
unaligned record's last cache line. No pointers, copied state or ownership
escape the acquired map's callback lifetime. The implementation follows the
[Arm PLD contract](https://support.arm.com/documentation/dui0646/c/The-Cortex-M7-Instruction-Set/Memory-access-instructions/PLD)
and [GCC prefetch builtin](https://gcc.sourceware.org/projects/prefetch.html).

All **997 Daisy tests** and normal/profile/detail builds pass. Disassembly
contains four PLD instruction sites in Materialize (two bounded loops and two
final-line hints). For the control, replace only those instructions with
assembler-generated same-size NOPs. Every code/data address and all other image
bytes remain unchanged: 14 differing bytes in four four-byte instructions at
`0x6d98`, `0x6da2`, `0x6dc2`, `0x6dcc`. ELF-to-binary round trips verify both
images. The control retains the address arithmetic and loops, isolating the
preload hints rather than their total source-level overhead.

| UTC suffix | Image | Mean cycles | Peak cycles | >=70 | >=80 | >=90 | >100 |
|---|---|---:|---:|---:|---:|---:|---:|
| 092123 | NOP control | 276,951.86 | 422,407 | 363 | 2 | 0 | 0 |
| 092447 | PLD | 277,016.34 | 368,436 | 363 | 0 | 0 | 0 |
| 092730 | PLD repeat | 276,976.38 | 368,272 | 357 | 0 | 0 | 0 |

Mean is essentially unchanged (+0.02%). Each short screen passes 135 bursts,
one Pattern cycle, 960,000 recording frames, 18 complete windows / 90,000 inner
calls, no missing windows and zero sampled SD underruns/drops. The PLD pair
peaks at **76.76% / 76.72%**, so a fresh 600-second qualification is attempted.

That qualification **fails**. Inner window 45 reaches 408,944 cycles; window 50
reaches 435,924. Stop early with SIGINT after the threshold failure, preserving
the harness's capture and cleanup. This is a deliberately interrupted failed
qualification, not a completed ten-minute soak or a functional assertion failure.
Saved evidence contains 43 complete windows / 215,000 inner calls (215,069
outer calls), 323 bursts, three Pattern cycles and 960,000 recording frames.
Counts are 866 / 2 / 1 / 0 at >=70 / >=80 / >=90 / >100%, with no missing windows;
outer peak is **436,856 cycles (91.01%)**. The last periodic state is at 210.604 s;
the interrupted harness does not populate its final wall-duration field.
All sampled SD underruns/drops remain zero. The longer mean, 275,722.50 cycles,
has a different recording-duty share and is not a direct short-run comparison.

Do not retain the hints on short maxima alone. Source is archived/restored.
An independent output-probe acquisition is separate work; the timing screen
provides no output-continuity acceptance.

PLD profile SHA256: `2a813e4cc43ddb786927f7c0c92ea274b65d837fd69754116576224831f37b4c`.
NOP control: `6420b57dd95c047f7aec4579bf73c3baeb4cd23462827cc0860edb10daf6dccf`.
Normal/detail: `d7d7a9a79352fc7583a33b0f5e9296d980c21e6c034370518c48babfcc498589` /
`557bf0908b110eba12cabb7ab9695717ab9d0b0de70e1b4b88cc2d0447a85add`.
Evidence: `logs/iterate-prefetch-*`, `logs/iterate-next-layer-prefetch-*`,
`logs/iterate-production-next-layer-prefetch-*`, dated captures and the explicit
qualification-stop note.

## 2026-09-29 — Independent SSL output check after prefetch trial

Run the profiling-only final-left-channel continuity probe on the provisional
D2 plus prefetch image. This probe replaces that output after musical DSP and
internal recording; it does not qualify the musical mix or capacity. Daisy left
is physically connected to SSL 2+ Mk II input 2. Capture directly through ALSA,
48 kHz S32_LE, retaining physical inputs 1/2 and excluding USB loopback channels.

The 20-second idle control captures exactly 960,000 frames with no capture errors,
clipping or pending bytes. Channel 2 has no detected suspect events across 39,597
fine windows (minimum correlation 0.845437, threshold 0.82). The subsequent
**330-second loaded capture** contains exactly 15,840,000 frames, return code zero,
no ALSA overruns/errors, no clipping and no pending bytes. It brackets the complete
combined workload: capture 09:39:55.808–09:45:25.814 UTC; timed workload starts
09:41:11 UTC and lasts 186.054 seconds. All 275 MIDI bursts, three Pattern cycles
and 960,000 recording frames pass; sampled SD underruns/drops remain zero.

Loaded input 2 peaks at -38.39 dBFS. Analysis finds **zero suspect events** across
659,597 fine windows; minimum correlation is 0.838346 against threshold 0.82,
anchor correlation 0.940938, fitted clock drift 232.187 ppm, maximum coarse phase
error 0.270134 frames and zero bad coarse windows. The first/last 4,800 frames are
excluded. This is a clean acquisition within the detector's sensitivity and
recorded duration, not proof against every short stale-sample pattern. Earlier
synthetic controls include an eight-frame stale-prefix miss, and the earlier
physical partial-block findings remain unexplained.

The probe image's callback mean is 276,617.50 cycles and peak **425,615 (88.67%)**;
37 complete windows contain 185,000 inner calls, counts 742 / 2 / 0 / 0 at
>=70 / >=80 / >=90 / >100%, with no missing windows. This diagnostic output run
neither meets the 80% target nor replaces uninstrumented qualification.

Daisy SHA256: `ce70f416be0d37192ba2920109e1b3051cff1d71bb5fbfffd1f76561f59b6c02`.
ESP32 remains its reported 0.5.0 image, compiled Sep 22 2026 23:07:33, reported ELF
SHA prefix `64237e057`; no full flashed ESP identity was independently recovered.
Evidence: `logs/iterate-prefetch-output-{idle,loaded}*`, full logger slice/context,
and `logs/stereo-0-ladder-20260929-094001*`. No physical listening, synchronized
SAI trace, debugger-fault resolution or full HV-019 acceptance is claimed.

## 2026-09-29 — Deferred voice DSP with an address-matched eager control

Keep callback admission, group identities, RNG/age, envelope state, releases,
chokes and event offsets immediate. Each slot owns a pending copy of the trigger
record plus trigger-time frame/beat clocks, rate, RNG and pitch scale. Defer only
source, filter and LFO initialization; successful replacement supersedes pending
DSP, rejection leaves it untouched, and retirement discards it. Flush before
modulation, rendering, live-control application, voice observation and callback
exit. No borrowed prepared-map pointer survives materialization, and no musical
event moves to another block. Sample retirement remains protected by the existing
callback/foreground handoff. Explicit Init clears the mode/mask for DTCM startup.
Production raw voice observation is callback-owned through FindVoicePlayhead.

All **999 Daisy tests** pass, including exact eager/deferred rendered samples and
state across 96 rounds of mixed groups/batches, rejection, release/choke/stop,
slot reuse, stereo/dual sources, both filters, LFO modes, tempo/live edits, const
observation and mutation of the original trigger records. A second test covers
direct render flush and reset with pending state. Normal/profile/detail builds
and placement checks pass; the profile image startup audit passes. Static DTCM grows from 62,200 to **64,960 bytes**,
leaving 576 bytes under the 64 KiB static cap; ITCM is 59,624 / 60,032 / 61,832
bytes for normal/profile/detail. This remains on the provisional D2 placement.

The eager control changes only the callback's enable immediate at ITCM 0xb0e2:
`movs r3,#1` becomes `movs r3,#0`. Both entry paths converge before this store;
r3 and flags are overwritten before any other use. Exactly **one binary byte**
changes, all code/data addresses remain fixed, and both ELF-to-bin round trips
match. Thus the comparison isolates deferred scheduling within the split-DSP
implementation, rather than attributing different compiler placement to it.

| UTC suffix | Mode | Mean cycles | Peak cycles | >=70 | >=80 | >=90 | >100 |
|---|---|---:|---:|---:|---:|---:|---:|
| 094826 | Deferred | 276,993.71 | 389,991 | 355 | 1 | 0 | 0 |
| 095109 | Deferred | 276,929.10 | 414,235 | 358 | 3 | 0 | 0 |
| 095606 | Eager control | 276,953.27 | 424,616 | 353 | 2 | 0 | 0 |
| 095850 | Eager control | 276,936.75 | 421,792 | 355 | 1 | 0 | 0 |

Mean is unchanged (+0.006% deferred). Deferred peaks are **81.25% / 86.30%**,
versus 88.46% / 87.87% eager, but >=80% counts are four versus three. These short
maxima do not establish a reliable tail reduction or justify adopting the extra
state. The isolated candidate is not retained; its combined and accepted-placement
variants are separate experiments. Every screen passes 135 bursts, one Pattern
cycle, 960,000 recording frames, 18 complete windows / 90,000 inner calls,
zero missing windows and zero sampled SD underruns/drops. No matching output
capture or longer qualification was run.

The first eager-control DFU attempt fails the initial erase status request and
never starts a benchmark. Preserve that log; the bootloader remains enumerated,
the same-image retry succeeds and readiness checks pass before the recorded pair.
This is separate from the earlier unexplained debugger fault.

Deferred profile SHA256: `693e4bc12aeef01f846cf58fc42a21ae802bd938e2df90deaedc972af968b956`.
Eager control: `63efe1f56d0d79bf71cbde8be19c289088b45e4d2ed1279cc823e4161cad612f`.
Normal/detail: `b50e046a5dda36cf697292bf7865c399a65ad4f9ad5c860114aa5f260e28a33a` /
`bbaeb59b308f7f91c4490fd63bed9a7d3db9b0d5db6f82b84cc4670e73daa412`.
Evidence: `logs/iterate-deferred-dsp-*`, `logs/iterate-deferred-control*`,
`logs/iterate-deferred-eager-control-*`, exact images/ELFs and dated captures.
Source is archived/restored; the 80% target and full HV-019 gate remain open.

## 2026-09-29 — Deferred DSP combined with grouping, render and runtime changes

Combine the owned pending-DSP experiment with the already tested group cache,
Mono/stereo render specialization and three startup-audited runtime objects in
D2. All **1,001 Daisy tests**, normal/profile/detail builds and placement checks
pass; the profile startup audit finds no direct/tail/veneer path into the relocated
code before its copy. Static DTCM is 64,960 bytes. Normal/profile/detail ITCM is
64,000 / 64,408 / 62,872 bytes; no memory cap is raised.

| UTC suffix | Mean cycles | Peak cycles | >=70 | >=80 | >=90 | >100 |
|---|---:|---:|---:|---:|---:|---:|
| 100229 | 273,702.24 | 391,771 | 338 | 1 | 0 | 0 |
| 100512 | 273,608.44 | 388,465 | 349 | 0 | 0 | 0 |

Peaks are **81.62% / 80.93%**, so neither screen meets the outer callback target.
The inner threshold windows and outer profiler intervals have different bounds;
the second screen's zero inner >=80% count does not supersede its outer peak.
Mean rises about **0.18%** against the earlier group/render/runtime pair without
pending DSP. Do not retain the added pending state or this combination on these
results. A longer qualification is not warranted after both short screens fail.

Each 90-second screen passes 135 bursts, one Pattern cycle, 960,000 recording
frames, 18 complete windows / 90,000 inner calls, no missing windows and zero
sampled SD underruns/drops. No matching SSL capture was made. Source is archived
and restored; accepted-placement testing is separate. Recovery, independent
output/listening and full HV-019 acceptance remain open.

Profile SHA256: `435ea62f2b9fab241db645207ea0919dcda4c3f9e4dcfcaf9ac24c4fbb684147`.
Normal/detail: `ee5c8febfd6805323dbe55539434243d671a2de7eccf2a57710f78e8f08a9703` /
`3a14757203e1a6db26beeea1194dededfa8d597a130a4b53735f5522359f8b12`.
Evidence: `logs/iterate-deferred-combination-*`, exact images/ELFs and dated captures.

## 2026-09-29 — Deferred DSP on accepted placement (not retained)

Remove the provisional D2 relocation and run the same owned pending-DSP change
on accepted placement. All **999 tests** and normal/profile/detail builds pass.
Static DTCM is 64,960 bytes; ITCM is 59,624 / 60,032 / 61,832 bytes. This is a
whole-image comparison, not an address-controlled comparison with the earlier
accepted reference. The matching eager/deferred scheduling control is recorded
separately above.

| UTC suffix | Mean cycles | Peak cycles | >=70 | >=80 | >=90 | >100 |
|---|---:|---:|---:|---:|---:|---:|
| 100953 | 280,803.18 | 398,668 | 829 | 5 | 0 | 0 |
| 101236 | 280,974.73 | 478,368 | 842 | 6 | 3 | 0 |

Peaks are **83.06% / 99.66%**. Pooled mean rises about **0.38%** against the
fresh accepted-reference pair (279,837.31 cycles). This does not justify adding
2,760 DTCM bytes of pending state. Do not retain the candidate or run longer
capacity qualification after the repeated failure. Existing detailed-image
attribution is a separate diagnostic to check how often setup can actually be
skipped before any intervening audio slice.

Both screens pass 135 bursts, one Pattern cycle, 960,000 recording frames,
18 complete windows / 90,000 inner calls, zero missing windows and zero sampled
SD underruns/drops. No matching SSL capture was made. Before these measurements,
archive/remove the provisional D2 source and its placement guard/tests, rebuild
the accepted source, and pass all 997 accepted-source tests. No build runs during
the timed workload. Accepted normal/profile/detail binaries exactly reproduce
the earlier reference hashes; device restoration follows the final diagnostic.

Candidate profile SHA256: `70378abb31533ef417279843a2fd9bac64b9d1e469ff004a5940151de6b20221`.
Normal/detail: `8bd6065e3cba81da998b9ab4bb7aa8a34b119d5c4f5474e62eda345b4f2c540c` /
`1d60a4d3d86bed723dee9373656b98cc0a0d730975083dc11eed6aec5c2ddc08`.
Evidence: `logs/iterate-deferred-no-d2-*`, exact candidate images/ELFs,
`logs/iterate-final-provisional-d2.patch`, archived placement guard/tests,
`logs/iterate-restored-*` and dated captures. The timing target remains open.

## 2026-09-29 — Final deferred-DSP attribution and iteration decision

Use the existing accepted-placement detailed image to check whether deferral's
skip path is actually exercised. This is diagnostic instrumentation, not the
capacity image: source SHA256
`1d60a4d3d86bed723dee9373656b98cc0a0d730975083dc11eed6aec5c2ddc08`,
48 frames / 48 kHz / 480 MHz / QSPI `-O2`, hot-path logging disabled.
The 90.602-second complete workload passes 135 bursts, one Pattern cycle and
960,000 recording frames, with zero sampled SD underruns/drops and no missing
windows. Eighteen windows cover 90,000 inner callbacks; >=70 / >=80 / >=90 /
>100% counts are 1,158 / 7 / 1 / 1, longest over-budget run one. Outer mean is
284,358.33 cycles and peak **493,227 (102.76%)**. No independent output acquisition
was made on this detailed image; zero stream underruns do not qualify output.

Across the **18 selected peak callbacks**, 124 logical voice starts require 108
source/filter/LFO initializations. Three selected callbacks skip 16 setups in
total. This selected-peak sample is not the population's average skip rate.
The worst selected callback (window 18, block 89,268, 492,912 inner cycles) has
**35 admissions, 16 voice starts, eight DSP initializations and one render slice**.
Thus the intended optimization does run and skips half the DSP setup in that
callback. Other expensive callbacks have 12 starts, 12 initializations and two
render slices: rendering between replacements preserves necessary setup.

| Worst selected callback scope | Exclusive cycles | Calls |
|---|---:|---:|
| Render samples | 146,147 | 8 |
| Note admission | 79,800 | 35 |
| Remaining live queue work | 47,867 | 1 |
| Batch bookkeeping | 22,589 | 51 |
| Trigger materialization | 20,531 | 16 |
| Sequence resolution | 17,235 | 28 |
| Sequence sort | 14,994 | 1 |
| Scheduler | 13,351 | 1 |
| Source initialization | 8,604 | 8 |
| LFO initialization | 6,160 | 8 |
| Envelope initialization | 6,128 | 16 |
| Filter initialization | 2,584 | 8 |

Dynamic exclusive scopes account for nesting after the initialization moves.
These instrumented costs do not reconstruct a detail-OFF peak or isolate a
cache-stall mechanism. They do show that successful DSP skipping leaves much
larger admission, queue and rendering work. The address-matched experiment's
unchanged mean, failed repeated peaks and DTCM cost remain the adoption evidence.
Do not merge event boundaries or omit intermediate audio to make the trial win.
Evidence: `logs/stereo-0-ladder-20260929-101621*`,
`logs/iterate-deferred-final-attribution.json` and
`logs/iterate-deferred-starts-versus-dsp.json`.

### Iteration decision and restored state

The current concrete, behavior-preserving roadmap experiments and follow-up
combinations are exhausted. **Repeated peaks below 80% were not achieved.**
Several short screens below 80% failed on repetition or longer qualification;
mean savings from the late placement/render/runtime trials were small, and
extra caches/records frequently erased them. The byte-controlled prefetch and
address-matched pending-DSP controls prevent attributing layout changes to an
algorithm. No further speculative cache, table or state is retained without a
new measured hypothesis. This is not a claim that all future architecture or
DSP designs are exhausted.

Restore and flash the accepted normal image after the diagnostic. All **997
accepted-source tests** pass, all three builds pass, and the binaries exactly
match the earlier fresh reference:

- Normal (flashed): `0750670d5d0a2110b560fdb43962bae2573ec5a604595ec5e4522ab1f953d33d`.
- Profile: `bdac504d6021523734e85ff45f19e6d9d102ed8c01d74b7e51f17e06360c1c9c`.
- Detail: `9a0f573fad6b1e131031997933bedf57107fe193c6f84b43430afdea9d906716`.

The accepted reference's last matched peaks remain **98.68% / 98.76%**; restoration
is a hash/readiness check, not a new loaded capacity screen. Daisy reaches 1,119
callbacks with zero voices/streaming/underruns/drops, zero USB-console drops and
zero ISR log attempts. ESP32 returns to Main Menu with zero reply drops; its
reported image remains 0.5.0 / Sep 22 2026 23:07:33 / ELF prefix `64237e057`.
Preserve both user-owned untracked datasheet images. Stop the task-owned serial
loggers after readiness, releasing the ports. Evidence is in
`logs/iterate-restored-*`; rejected D2 and DSP source/guard/test patches remain
archived under `logs/`, while the tracked source is restored.

Capacity/soak, the original provisional-SRAM debugger fault, synchronized output
attribution, earlier partial-block findings and normal-mix listening stay open
in HV-019. The clean 330-second SSL probe is useful bounded evidence, and does
not close those gates. Future callback work needs new evidence or an explicit
architecture/DSP tradeoff; it must preserve the fixed workload and musical
semantics unless that tradeoff is deliberately approved.

## 2026-09-29 — User acceptance of the combined candidate

The user explicitly accepts the 81.62% / 80.93% results as sufficient, requests
retention/commit of that exact combined candidate and asks to move on. Restore
its group cache, specialized render, owned pending DSP, CPU D2 placement and
three audited runtime objects. Preserve the historical results; the earlier
rejection and restoration decision is superseded for this bundle only.

[Optimization notes](callback-optimization-notes.md) document the retained code,
exact measured/build identities, invariants, test coverage and memory limits.
No new optimization search or longer timing qualification is required for this
acceptance. HV-019 keeps recovery, full capacity/soak, exact-image output and
listening checks open, including the earlier unreproduced debugger fault.

## 2026-09-29 — Held reconstruction candidate, compile evidence only

**No DWT result or capacity acceptance.** The user permits **85% peak** for
this task (408,000 cycles at 480 MHz, 48-frame 48 kHz blocks). No serial device
or USB probe was exposed in this environment. The remaining matched runs and
independent continuity/listening checks are [HV-043g](hardware-validation.md#hv-043--eii-offline-preparation-and-tagging).
Existing capacity findings are retained.

Baseline source is `4f0dd7e2` (EII capture conversion; interpolation only).
Candidate source is the held-mode change following that commit. Both normal
images are Stage A QSPI `-O2`, profiling off. A separate candidate build with
ordinary DWT profiling on also links and passes the callback placement check.
Fresh binaries were generated from the corresponding ELFs; none was flashed.

| Compile/link measure | Baseline normal | Candidate normal | Candidate profiling |
|---|---:|---:|---:|
| ITCM bytes used / 65,536 | 64,000 | 64,808 | 65,216 |
| AXI SRAM bytes used / 524,288 | 522,272 | 522,400 | 523,688 |
| CPU D2 SRAM bytes used | 162,720 | 162,848 | 162,848 |
| DTCM bytes used | 64,960 | 64,960 | 64,960 |

The initial fully inlined held crossfade overflowed profiling ITCM by 160 bytes.
Keeping that optional seam path in one 204-byte ITCM function fixes the link;
ordinary held reads stay inline. Normal `RenderAdd` grows from 11,752 to 12,344
bytes; `InitSource` from 820 to 832. This is code-size evidence, not cycle data.
Profiling leaves only 320 bytes ITCM and 600 bytes AXI SRAM, so further additions
must account for both budgets.

Held and interpolated sources share the same Q24 phase advance and rate/pitch
calculation. Without crossfade, mono/picked-channel PCM reads are two versus one,
and stereo reads four versus two. Held removes fractional conversion and lerp
arithmetic; it retains envelope, filter, modulation and mix work, plus a per-read
mode branch. Crossfade still performs the requested loop head/tail blend and
uses the helper call in Held mode. No callback allocation, I/O, logarithm or
companding was introduced. Do not infer a whole-callback speedup from load counts.

Host checks: 517 shared, 536 frontend and 1,019 Daisy tests pass. Held output
checks cover fractional rates, 27,700/48,000 rate ratio, stereo/channel modes,
independent oscillators, loop seams, crossfade, large increments, release bounds,
next-note ownership, sound Revert and saved settings. Normal firmware builds
for both MCUs and the Daisy profiling build pass; physical behavior is untested.

SHA256 image identities for these **unflashed build candidates**:

- Baseline Daisy normal: `28ac25134db9d429636ea396d68d00da8d6f69ce80036a413e6776dec5061434`
- Held Daisy normal: `ba090f45c4a8e5000b0fc0783d8be1b8fc38898e7fbab8f40c32cb5d33d92457`
- Held Daisy profiling: `ac8c72ec39f26058778b6f0af1d3e2efc62cccf6c8041cd921b732d360046cc2`
- ESP32: `ecc9c02c7fbc100ac65d3818390262fb452c161fba86656e66d698875a56192c`

For timing, build a profiling-enabled baseline from `4f0dd7e2` with the same
flags as the candidate. Compare baseline interpolation, candidate interpolation
and candidate Held under the same workload. The profiling-off baseline above
is solely a compiled-size comparison and cannot supply DWT timing.

## 2026-09-29 — EII Held connected-board continuation

**Partial hardware evidence; HV-043f/g remain open.** Stage A Daisy codec output,
UART transport and ESP32 touchscreen firmware are connected. Software-injected
controls/MIDI exercise the production paths; physical panel/MIDI operation and
human listening are not inferred. The task-specific peak limit is 85%
(408,000 cycles), with the older capacity findings and release gates retained.

Matched timing uses baseline `4f0dd7e2` and Held candidate `036470ff`, both
QSPI `-O2`, DWT profiling on, detailed callback instrumentation/output probe off,
hot-path logging off and runtime logging `* OFF`. Each run starts from a fresh
Daisy flash. ESP32 SHA256 is
`8778b10aa2520789ba5c07bb2afb713b43d14c719539343d3ff7333ca9b0a9d5`.
Daisy timing SHA256 identities:

- Baseline: `49e3f07a3c8125027a73bdd7eea0b329295f6c8e433ab323e673e1f23a99a3d2`.
- Candidate (both reconstruction choices):
  `ac8c72ec39f26058778b6f0af1d3e2efc62cccf6c8041cd921b732d360046cc2`.

The controlled stereo source is `/wavex/recordings/DWT Source 0929 182028.wav`,
646,752 frames at 48 kHz, captured through internal mix. Its input peak was
126/32768, so it is quiet and is not representative listening material. Each
run applies EII conversion/normalization, saves that result and loops its
10–11 second region. Eight Mono voices use two oscillators (+17 cents on Osc2),
full-drive Ladder 24 dB, three envelopes, two pitch-follow LFOs, eight routes,
step locks, sequencer, arpeggiator, forwarded MIDI expression, Mono key bursts,
internal recording, live edits and Pattern save/load. Rendering happens during
setup; these matched runs do **not** measure concurrent EII render contention.

| Run | Measured interval | Outer mean cycles | Outer peak cycles / budget | Inner distribution | Stream underruns / dropped triggers |
|---|---:|---:|---:|---|---:|
| Baseline interpolation | 605.16 s / 605,160 calls | 177,403 | 339,284 / 70.6842% | 605,000 calls; >=70% 4, >=80% 0, >=90% 0, >100% 0; no missing windows | 0 / 0 |
| Candidate Interpolated | 605.15 s / 605,154 calls | 181,680 | 341,464 / 71.1383% | 605,000 calls; >=70% 5, >=80% 0, >=90% 0, >100% 0; no missing windows | 0 / 0 |
| Candidate Held | 605.49 s / 605,486 calls | 151,392 | 311,386 / 64.8721% | 605,000 calls; >=70% 0, >=80% 0, >=90% 0, >100% 0; no missing windows | 0 / 0 |

Baseline evidence: `logs/stereo-0-ladder-20260929-182350.{log,json}` and
`logs/eii-held-baseline-clean-bench.log`. Inner windows exclude dispatch/output
conversion; outer peaks include that work. Both are observed data, not an
independent DMA continuity measurement.

Console/touch-injected HIL on the original candidate passes immediate EII
publication, three keyboard pitches, another Track's unchanged shared sample,
Save/reload with rate/markers, page reentry and Undo. Per-oscillator Held choice
and sound Revert pass (two tests, 8.34 s;
`logs/eii-held-hil-process-rerun.log`). The broader oscillator/sample-edit run
passed six cases then failed locating the standalone Save As copy in the
source directory (`logs/eii-held-hil-rerun.log`); that check remains open.

An attempted EII conversion of the four-minute `/03 Lips of Ashes.wav` exceeded
resident RAM. Hardware returned `SAMPLE_PROCESS_NO_MEMORY`, retained the source
binding and remained responsive. This is one low-RAM rejection check, not
complete cancellation/recovery acceptance. The failed setup and retry captures
are excluded from the timing table.

Candidate Interpolated capture: `logs/stereo-0-ladder-20260929-183542.{log,json}`.
Its mean is 2.41% above baseline; the peak remains below this task's 85% limit.
The internal 20-second recording reports a clip count of 57 (peak 26,951);
this is distinct from the five-second SSL physical capture, which reports no
clipped ADC samples. Neither recording supplies human listening acceptance.

Held capture: `logs/stereo-0-ladder-20260929-184735.{log,json}`. Mean falls
16.67% against candidate Interpolated and 14.66% against baseline. All three
observed outer peaks are below 85%; this approves neither broader capacity nor
complete HV-043g. This is one run per mode, not a confidence interval. Table
intervals derive from reported outer calls at 1 kHz; wall intervals are 606.49,
605.79 and 606.53 seconds. Internal recording clip counts are 76, 57 and 72.
Ordinary untagged interpolation, four-stereo/mixed channels, short-loop
crossfade, concurrent rendering, Project/reboot recall and listening remain
separate acceptance checks. Both oscillator mode mutations completed with
correlated success; the original Daisy OSC debug reply omits playback itself.
Subsequent probe/final-image runs additionally record authoritative frontend
mode readbacks for both oscillators of every active Track.

### Independent physical-output probe controls

Diagnostic images replace codec output channel 0 with the existing four-frame
pseudorandom sequence after mixing; they cannot supply capacity timing. Baseline
probe SHA256 is
`ca91e4b8047f078680c8ec8f2589bd9561149a67a037ded5badb3d0b5f87430c`;
candidate probe SHA256 is
`fdd802be0b2e21dcf35e45f059fcff13c9034da3654cd3a339f3217b66af524f`.
Normal candidate timing uses the distinct probe-OFF image above.

The SSL 2+ Mk II captures physical inputs 1/2 directly at 48 kHz PCM32,
discarding USB loopback channels. Codec channel 0's sequence appears on **SSL
input 2** in this cable mapping. Initial input-1 identification fails (idle RMS
-88.89 dBFS, correlation 0.148); that is not a detected dropout. Calibration on
input 2 identifies the sequence with anchor correlation 0.9525. Its 20-second
idle control has minimum short-window correlation 0.8475, zero suspect events
and zero coarse phase violations; fitted relative clock drift is 232.24 ppm.
Evidence: `logs/eii-continuity-idle-ssl.{wav,json}` and
`logs/eii-continuity-idle-channel2-analysis.{json,log}`.

The analyzer's five control tests plus two subtests pass in the devcontainer
(`logs/eii-continuity-analyzer-tests.log`): clock drift/filter/gain/polarity/noise
remain continuous, complete repeated/deleted/silent 48-frame blocks are detected,
and absent/clipped probes reject. Preserve its documented eight-frame stale
prefix blind spot. These controls do not guarantee detection of every glitch.

| 20-second SSL input-2 capture | Minimum short-window correlation | Coarse phase violations | Suspect events |
|---|---:|---:|---:|
| Idle baseline | 0.8475 | 0 | 0 |
| Eight-Mono pre-Held interpolation | 0.8518 | 0 | 0 |
| Eight-Mono candidate Interpolated | 0.8523 | 0 | 0 |
| Eight-Mono candidate Held | 0.8441 | 0 | 0 |

Loaded baseline evidence: `logs/eii-continuity-baseline-ssl.{wav,json}` and
`logs/eii-continuity-baseline-channel2-analysis.{json,log}`. Loaded captures use
the EII source and active controls described above, without the 20-second
internal recording or periodic Pattern save/load in their short 40-second
bench interval. Analysis excludes 100 ms at each capture edge. Negative results
cover this channel, duration, load and detector sensitivity only.

Candidate Interpolated continuity evidence:
`logs/eii-continuity-interpolated-ssl.{wav,json}` and
`logs/eii-continuity-interpolated-channel2-analysis.{json,log}`. Both oscillators
of all eight Tracks report Interpolated through authoritative frontend snapshots
in `logs/stereo-0-ladder-20260929-190211.json`.

Held continuity evidence: `logs/eii-continuity-held-ssl.{wav,json}` and
`logs/eii-continuity-held-channel2-analysis.{json,log}`. Its sixteen oscillator
readbacks report Held in `logs/stereo-0-ladder-20260929-190450.json`. All four
physical captures contain exactly 960,000 frames, no ALSA errors and no clipped
ADC samples. No detected discontinuity is a bounded negative result, not full
output/soak acceptance. Default input-1 analyses of loaded captures fail probe
identification as expected; only calibrated input-2 reports populate this table.
The older capacity findings, ordinary untagged playback and all broader
physical/listening/recovery gates remain open.

### Additional capture-profile image validation

The new Emax/DSS-1/Mirage recipes share the foreground capture renderer; no new
DSP enters the callback. The final profiling image has 65,216 bytes ITCM and
523,688 bytes AXI SRAM in use (320/600 bytes free), unchanged from the original
Held profiling budget; 30 unique callback SRAM bodies pass the placement audit.
Host suites pass 1,023 Daisy, 537 frontend and 517 shared tests. Six connected
HIL tests pass in 29.45 seconds, including all four capture recipes' immediate
audition with a held shared source, Save/reload and Undo, independent modes,
sound Revert and Held WXI recall. See `logs/sampler-profiles-hil.log`.

Final image SHA256 identities:

- Daisy profiling: `a2627c5930768b2c35a6d975770cf7a3b0a1e4cff229dc0a3e57ed8b2cbfaaf8`.
- Daisy normal: `5c60d616fa312fdd3b00fb077df9282302dc7b6ae5d4b73776571c6d1c172061`.
- ESP32: `b9a9e14be4521683bde53e457df800b03c41c0ca39977ab732091ba848c7f101`.

These include the capture-profile changes atop `036470ff`; exact binaries are
preserved under `logs/sampler-profiles-{profile,normal,esp32}.bin`. The matched
three-mode table above measures the original Held candidate, not this later
image. Separate loaded-render screens qualify only their observed workload
and duration; they do not substitute for a final-image ten-minute/soak gate.

Loaded-render screens use a fresh final profiling flash per recipe, eight Mono
voices with both oscillators Held, and the same EII source/control workload.
After the first Pattern/recording cycle, Process renders only **Track 1 / Osc 1's
selected zone**; the other fifteen oscillator bindings retain their EII source.
Singleton SD audition is intentionally closed during Process, then restarted.
Before/after readbacks retain eight voices, zero underruns and zero dropped
triggers. These runs screen foreground contention; they are not eight voices
all switched to each new recipe, nor uninterrupted streamed audition.

| Capture operation under load | Requested screen | Observed outer calls | Mean cycles | Peak cycles / budget | UI entry-to-completion interval | Output rate |
|---|---:|---:|---:|---:|---:|---:|
| EII | 125 s | 125,027 | 155,908 | 320,135 / 66.6948% | 13.50 s | 27,700 Hz |
| Emax | 125 s | 130,034 | 156,209 | 307,563 / 64.0756% | 8.75 s | 27,778 Hz |
| DSS-1 | 125 s | 130,035 | 156,314 | 313,712 / 65.3567% | 10.52 s | 32,000 Hz |
| Mirage | 125 s | 130,031 | 156,272 | 308,678 / 64.3079% | 9.47 s | 30,000 Hz |

The complete profiling windows can straddle the harness interval; Pattern
operations also extend the requested wall time. Entry-to-completion includes
UI navigation/admission/polling, not just DSP execution. These screens have
zero inner >=70/80/90% or >100% events and no missing windows. Evidence:
`logs/stereo-0-ladder-20260929-190902.{log,json}` and
`logs/stereo-0-ladder-20260929-191300.{log,json}`. Foreground **per-step** DWT
peaks are not instrumented here; complete loaded-render/soak acceptance and
concurrent-render physical output continuity remain open.

DSS-1 screen evidence: `logs/stereo-0-ladder-20260929-191703.{log,json}`. Its
result has 431,168 frames at 32 kHz, region/loop 320,000–352,000, with unchanged
shared bindings and no reported underruns/dropped triggers. It also has zero
inner threshold/deadline events and no missing windows.

Mirage screen evidence: `logs/stereo-0-ladder-20260929-192104.{log,json}`. Its
result has 404,220 frames at 30 kHz, region/loop 300,000–330,000. All four
loaded-render screens complete successfully with zero observed underruns or
dropped triggers, zero inner threshold/deadline events and no missing windows.
Their peaks span 64.08–66.69%; they remain short screens, not final-image
ten-minute/soak acceptance.

Normal firmware is restored to the exact Daisy/ESP32 hashes listed above; no
probe or profiling image remains installed. The expanded six-case HIL suite
passes on that normal image in 36.82 seconds
(`logs/sampler-profiles-normal-hil-rerun.log`), explicitly retaining Osc1 Held
and Osc2 Interpolated through each capture and Undo. An initial repeat exposed
a fixture dependency: resetting samples retained the preceding Instrument's
Held setting. The fixture now claims fresh sounds through NEW_KEYBOARD before
binding samples; the failed test-isolation transcript remains in
`logs/sampler-profiles-normal-hil.log`. No firmware fix was needed.

The standalone Save As browse/reload failure remains separate and open.
Physical/listening, normal untagged interpolation comparison, other channel
mixes, per-step foreground peaks, rendering-time physical output, long soak
and Project/reboot/card-removal recovery remain required by HV-043 and the
broader Phase 2 gates. The 85.3713% / 86.5040% findings and subsequent capacity
records are retained.


## 2026-09-30 — Selected Mirage DOC32 digital profile

Three matched ten-minute trials use the existing 13.47-second stereo bench
recording (`/wavex/recordings/DWT Source 0929 182028.wav`), prepared with Mirage
Process to 30 kHz uniform PCM8 levels. The region loops frames 300000..330000.
The full eight-Mono workload includes two sample oscillators per voice, Osc2
+17 cents, full-drive 24 dB WaveX filter, three envelopes, two sine LFOs,
eight routes per Instrument, four locks per step, SD audition, live filter
changes and Pattern save/load every 60 seconds. Streaming pauses/restarts for
file cycles by the existing admission design. This is selected digital-path
evidence, not factory Mirage or full-load acceptance.

All images use 480 MHz, 48 kHz/48-frame blocks, UART, QSPI `-O2`, profiling ON,
callback detail and output probe OFF. Raw metadata/logs share the stems below;
`logs/mirage-doc-matched-summary.json` contains hashes, observed counts and
source/region metadata. The candidate is `c4f9dbb5 + Mirage DOC32`; final
constant/comment refinements are proven byte-identical to the measured binaries.

| Image/mode | UTC capture suffix | Actual seconds | Outer mean cycles | Outer peak cycles | Peak budget | Pattern cycles |
|---|---|---:|---:|---:|---:|---:|
| c4f9dbb5 Held | 084603 | 606.26 | 144934.54 | 277178 | 57.7454% | 10 |
| Candidate Held | 085800 | 606.03 | 148134.20 | 284236 | 59.2158% | 10 |
| Candidate DOC32 | 083408 | 606.73 | 223203.69 | 362042 | 75.4254% | 10 |

Each capture is `logs/stereo-0-ladder-20260930-<suffix>`. Each reports zero
sampled underruns/dropped triggers. DOC32 has 122 observed complete inner
windows / 610000 calls and no missing IDs; candidate Held has 121 / 605000
and no missing IDs. Baseline Held has 121 / 605000 with **one missing window**;
do not infer its counts or peak. DOC32 has nine observed inner calls >=70%,
none >=80% or >100%; observed Held windows have none >=70%. Inner counts
exclude profiler aggregation and
are not a DMA deadline detector. Their boundaries need not align to the
benchmark's start or file operations.

Candidate Held mean rises **2.21%** in this pair, consistent with the additional
mode/state/placement cost; this single pair does not isolate those contributions
or qualify a systematic tail change. DOC32 mean is **50.68%** above candidate
Held. Its peak exceeds the broader 70% target: **capacity acceptance remains
open**. The earlier 85% resident/EII/Held task exception and previous 85.3713%,
86.5040% and >100% capacity findings remain unchanged. No phase/release gate is
closed by this record.

| Artifact | SHA256 |
|---|---|
| Baseline profiling (`logs/sampler-profiles-profile.bin`) | `a2627c5930768b2c35a6d975770cf7a3b0a1e4cff229dc0a3e57ed8b2cbfaaf8` |
| Candidate profiling (`logs/mirage-doc-profile.bin`) | `c43975d497c76586916a8f844d5a2c4cd05c6a814b786cafb780c256d8ce6693` |
| Candidate normal (`logs/mirage-doc-normal.bin`) | `308adcb56b2ab05e28cdd860a40647ff347fd748cd01f77c0e35fa1ea9ceae6a` |
| Frontend (`logs/mirage-doc-esp32.bin`) | `a7572d77e97681365c44c1d630beaaff16f0393d6c437fb79b54aaa24cf16c17` |
| Candidate physical probe (`logs/mirage-doc-probe.bin`) | `8435ea4784cb0c0189f5075b26989a6bf8d3837124fc9e777a90436801497f7b` |

Normal/profile/probe builds and the callback placement audit pass (34 selected
function bodies). Profiling uses 64992 bytes ITCM, 65152 bytes static DTCM and
523688 bytes AXI SRAM: only 544/384/600 bytes remain before the respective
64 KiB ITCM/static-DTCM and 512 KiB AXI ceilings. D2 usage is 164608 bytes.
These are linked placement limits, not a runtime stack/heap or capacity pass.
The full-length song first returned NO_MEMORY for capture; using the bounded
recording resolves fixture capacity. The retry exposed stale previous error
readback while a new render was busy; the bench helper now evaluates completion
errors after busy clears. The production render lifecycle is unchanged.

Host suites pass 522 shared, 537 frontend and 1026 Daisy tests, including native
accumulator addressing, exact rational timing/edge boundaries, frequency-word
rounding/saturation, independent waveform interval references, long regions,
short-loop/high-pitch bounds, slice equivalence, per-note immutability, Revert,
WXI and packet round trips. Required pre-commit hooks pass. Selected physical
and normal-image HIL results are recorded below and at HV-043i; native chip
modes/slot phase, analog transfer, physical listening, Project/reboot recovery
and complete load breadth remain open.


### Physical output continuity (selected short check)

Probe image `8435ea...` runs the same DOC32 workload for 126.50 seconds
(`logs/stereo-0-ladder-20260930-091058.{json,log}`), with two Pattern file cycles
and zero sampled underruns/drops. Outer peak is 358759 cycles (74.7415%); this
instrumented short run is not a replacement for the probe-OFF timing trials.
A twenty-second SSL2+ Mk II capture retains physical inputs 1/2 and discards
USB loopback 3/4. Input 2 carries the injected output probe. The capture spans
loaded playback and the first Pattern file cycle, contains 960000 frames,
returns status 0 and has no clipping. Raw evidence is
`logs/mirage-doc-continuity-ssl.{wav,json,stderr}`.

The existing analyzer uses threshold 0.82, accounts for 232.29 ppm clock drift,
and finds **zero coarse bad windows and zero suspect events** across 39597
fine windows. Minimum fine correlation is 0.84199; maximum coarse phase error
is 0.10215 frames. The first/last 0.1 seconds are excluded. Evidence:
`logs/mirage-doc-continuity-analysis.{json,log}`. On the first two seconds of
that physical recording, synthetic 48-frame repeat/silence/deletion controls
are detected while the clean control passes
(`logs/mirage-doc-continuity-controls.{json,log}`). These controls establish
sensitivity for the inserted faults, not proof of every possible hardware miss.
This is short output-continuity evidence; it does not measure Mirage analog
transfer, certify waveform fidelity/listening or close a full-load/soak gate.


### Normal-image restoration and repeat

The normal Daisy/frontend artifacts in the table above are installed; no
profiling/probe image is left running. The first normal DFU attempt fails during
ERASE_PAGE status and leaves Daisy enumerated in DFU; retrying the identical
artifact completes successfully. Expanded paired-board HIL passes **eight
cases in 41.40 seconds** (`logs/mirage-doc-hil-normal.log`): capture/Undo retains
DOC32 on the Mirage case, independent oscillator selection and Revert work for
Held and DOC32, and both modes survive WXI save/load and injected-key audition.
The final empty/idle session is recorded in
`logs/mirage-doc-normal-final-state.json`. These selected workflows leave all
unchecked HV-043i and prior roadmap acceptance open.


## 2026-10-01 — Coherent profiler windows (DP-008)

The foreground now retires one fixed bank before formatting, while callback
and foreground zones continue into the other bank. Each zone has one writer;
only the bank/sequence handoff masks IRQs. The final target record is 32 bytes,
with two banks of 32 records. Optional ITM makes one attempt and counts drops.
Normal/profile builds, all Daisy host tests, ten parser tests and the opt-in ITM
translation-unit compile pass. The compiled handoff has no loop in its mask;
the compiled ITM path has no readiness polling loop.

Same established 90-second eight-Mono combined workload as DP-003: dual
oscillators, moving modulation, 512-frame loop, crossfade, SD audition, 135
live MIDI bursts, Mono fallback, lock recording, arp, Pattern copy/load and
960,000 internal capture frames. All workload checks pass. No independent
output acquisition or listening was performed.

| Capture suffix | Profiler | Outer calls | Mean cycles | Peak cycles | Inner calls / >=80 | Missing outer / inner |
|---|---|---:|---:|---:|---:|---:|
| `150137` | DP-003 legacy window | 90,030 | 292,930 | 362,453 | 90,000 / 0 | unknown / 0 |
| `151703` | DP-008 initial 40-byte record | 90,039 | 292,556 | 363,958 | 90,000 / 0 | 0 / 0 |
| `152133` | DP-008 final 32-byte record | 90,032 | 292,564 | 360,382 | 90,000 / 0 | 0 / 0 |

The final mean is 0.12% below the preceding legacy run, and its peak is
75.0796% of the 480,000-cycle block budget. These short whole-image screens
check instrumentation in the workload; they do not isolate profiler overhead
or demonstrate a callback speedup. The legacy reader/reset race can omit
peaks, and code/data placement differs. Use the same new profiler in both
images for subsequent performance decisions; retain every historical capacity
finding and the full HV-019/output/soak gates.

All new runs have zero sampled stream underruns/console drops. Final profile
map: AXI 487,912 bytes, CPU D2 206,656, D2 DMA 22,268, DTCM 65,152 and ITCM
64,992. `MEMSTATS`: heap capacity 36,376, used/peak/failures 0; stack free minimum
58,960 of 65,536 bytes. The optional ITM build is compile/host verified only;
physical unavailable/saturated/draining trace acceptance remains open.

Evidence: `logs/stereo-0-ladder-20261001-{150137,151703,152133}.{json,log}`,
`logs/dp008-screen.log`, `logs/dp008-final-screen.log`. Initial profile BIN SHA-256
`ba4702d4ad418b998bb5d1799e14dde7edbd9a119895bc4ae0323fa357899465`;
final `logs/dp008-final-profile.bin` SHA-256
`3cfa3800f85e17b82e27f50d3758c157fb5dc9522ddd30c4a3c1ad5218d946cf`.
Base commit `3608587d` plus DP-008. An immediate post-flash harness start preceded
USB enumeration and was retried after readiness; the measured run above passed.


## 2026-10-01 — Foreground note-ledger placement (DP-004)

Separate foreground press/release serials from the callback's event queue and
atomic overflow watermarks. The 32 × 128 × 8-byte ledger moves to CPU D2 and is
explicitly initialized before audio. No DMA storage or callback allocation is
introduced. All source/note, dirty-startup, serial-wrap, overflow and existing
Mono regressions pass, as do all Daisy tests and normal/profile builds.

Normal map: static DTCM falls from 65,152 to **32,392 bytes**, recovering
**32,760 bytes** after pointer/alignment cost. `s_live_notes` is 19,088 bytes at
`0x20000030`; the 32,768-byte producer ledger is at `0x300175a0` in CPU D2.
CPU D2 is 239,424 bytes; AXI is 485,576; D2 DMA is 22,268 and ITCM is 64,584.
The 64 KiB stack reservation is unchanged. Profile AXI is 487,912 and ITCM
65,008. Board `MEMSTATS` has 36,376 heap capacity, used/peak/failures 0 and
58,960 stack free minimum of 65,536 bytes.

Same requested 90-second eight-Mono combined workload and coherent-profiler
settings as the preceding DP-008 final screen. DP-008's outer mean/maximum were
292,564 / 360,382 cycles; DP-004 gives **293,030 / 369,517** (76.9827% peak).
Mean is about 0.16% higher in this short comparison; different report/workload
boundaries and placement prevent attribution to the ledger alone. No speedup
is claimed. The measured benefit is static DTCM capacity, with no observed
underrun or loss of release behavior in the selected workload.

The passing run contains 19 observed inner windows / 95,000 callbacks, 466 >=70%
and zero >=80%, >=90% or >100%; outer calls 95,043. Both window sequences have
zero gaps. Workload checks pass, including live bursts, Mono fallback, SD,
recording, arp and one Pattern cycle; no sampled underruns or console drops.
The failed first attempt stopped during setup at a console drop count of one,
before the timed screen. A fresh flash and retry passed; this is not proof
against every console/physical-MIDI loss. Independent output/listening,
all-source physical pressure, longer mixed-channel and one-hour gates stay open.

Evidence: `logs/stereo-0-ladder-20261001-153059.{json,log}` and
`logs/dp004-screen.log`; rejected setup `...-152851.{json,log}` and
`logs/dp004-setup-failed.log`. Base `2c8d8d6b` plus DP-004;
`logs/dp004-profile.bin` SHA-256
`d3857f06b14aea2eb56b691d6e909b5415ac4c370d1e91bf39f47f36a79d9b1d`.


## 2026-10-01 — Narrow Pattern publication (DP-005)

Ordinary editor commands now mark touched steps, rows or header fields; motion
recording retains lock-only publication. Full replacements and Song ownership
transitions keep their full copies. Play/Continue reset scheduling without
recopying unchanged data. The 32-entry command drain retains FIFO order,
including immediate Stop; this change adds no command deferral.

All Daisy tests and normal/profile builds pass. Focused coverage includes
79 sequencer/exchange/Song/lock tests, 7,000 blocks comparing event streams
against the former full-copy scheduling policy, recording/editor composition,
invalid commands and repeated edit/Play barriers. The comparison covers event
frames, notes, velocity, retriggers and locks. Normal/profile ITCM is
64,680 / 65,104 bytes; the profile image therefore has only 432 bytes remaining.

Same coherent-profiler, requested 90-second eight-Mono combined workload as
DP-004, with an extra 960 ordinary editor commands including setup: after
each existing filter edit, alternate SET_STEP velocities 98/99 and
SET_PARAM_LOCK cutoff values 40000/40001 on steps 0,2,...,14 of that active
Track (message 0x51, existing `<BBBBHh` payload, operations 0 and 8). Commands
are acknowledged individually; this is not a full-queue arrival test. Both
runs retain dual oscillators, modulation, crossfade, Mono fallback, live-lock
recording, arp, SD audition, 960,000 internal capture frames and a Pattern cycle.
Both issue 105 MIDI bursts. The driver is retained as
`logs/dp005-grid-screen.py`; its only change to the existing bench is the
additional editor traffic described above.

| Capture suffix | Image | Outer calls | Mean cycles | Peak cycles | Inner >=80% / calls | Missing outer / inner |
|---|---|---:|---:|---:|---:|---:|
| `153600` | DP-004 control | 90,037 | 293,365 | 400,800 (83.5000%) | 71 / 90,000 | 0 / 0 |
| `154350` | DP-005 candidate | 90,040 | 294,320 | 367,598 (76.5829%) | 0 / 90,000 | 0 / 0 |

Candidate mean is 0.33% higher; its observed edit-time tail is lower. These
whole-image short screens do not isolate instruction placement or establish
a universal speedup. They support retaining the smaller, semantically checked
publication under this editor workload. Both pass workload checks with zero
sampled stream underruns/console drops and zero >=90% or >100% inner calls.
No independent output capture/listening was performed. Full-queue pressure,
physical control/MIDI timing, mixed-channel load and one-hour acceptance stay
open in HV-005/HV-019; preserve all historical capacity findings.

Evidence: `logs/stereo-0-ladder-20261001-{153600,154350}.{json,log}` and
`logs/dp005-grid-{control,candidate}.log`. Control BIN is DP-004
`d3857f06b14aea2eb56b691d6e909b5415ac4c370d1e91bf39f47f36a79d9b1d`.
Candidate base `345aa97e` plus DP-005, `logs/dp005-profile.bin` SHA-256
`e3031f304a55cf0ecf75c1644c1cd52cd374af4952bdf974f8f5fcaa60e63745`.


## 2026-10-01 — Stereo filter preparation (DP-007)

`VoiceFilter::SetTuningFrom` reuses the left channel's active tuning at the
existing note-start, live-edit and modulation update sites. It copies only
coefficients and cutoff/resonance/boundary state. Each channel retains its
integrators, mode, slope and drive; topology transitions reset the incoming
history. Same-rate voices avoid duplicate tangent/reciprocal preparation;
different-rate callers use the ordinary setters. No coefficient pointer or
extra per-sample branch is introduced. The existing TPT/nonlinear filters and
sub-block update cadence remain; this is not a CMSIS kernel replacement.

All 1,058 Daisy host tests pass, including exact-output comparison through
1,200 48-frame blocks of changing topology, cutoff, resonance, slope, mode,
drive, silence, impulses and sweeps. Separate tests cover channel-history
isolation and differing sample rates. Normal/profile builds pass. ITCM falls
from 64,680 / 65,104 to **63,656 / 64,080 bytes**, a 1,024-byte reduction in
each configuration. Static DTCM remains 32,392 bytes; profile AXI 488,040,
CPU D2 239,712 and DMA D2 22,268. The compiled image/layout also changes, so
whole-callback gains cannot be assigned solely to saved tuning arithmetic.

The matched requested 90-second screens use the existing combined workload,
eight rendered channels (four stereo or eight mono voices), ladder, two
oscillators, 512-frame loop, 20 ms crossfade, moving modulation, 135 live MIDI
bursts, Mono fallback, lock recording, arp, SD audition, internal recording
and Pattern copy/load. Both images use the coherent DP-008 profiler.

| Capture suffix | Voices / image | Outer calls | Mean cycles | Peak cycles | Inner calls / >=80% |
|---|---|---:|---:|---:|---:|
| `155102` | Four stereo / control | 90,029 | 199,076 | 260,017 (54.1702%) | 90,000 / 0 |
| `155535` | Four stereo / candidate | 95,031 | 197,745 | 252,678 (52.6412%) | 95,000 / 0 |
| `155758` | Eight mono / candidate | 90,035 | 292,567 | 363,607 (75.7515%) | 90,000 / 0 |
| `160357` | Eight mono / control retry | 90,492 | 294,141 | 371,083 (77.3090%) | 90,000 / 0 |
| `160623` | Four stereo / control repeat | 90,027 | 199,095 | 262,568 (54.7017%) | 90,000 / 0 |

The two stereo control means differ by 19 cycles; the candidate mean is
0.67% lower than their pooled mean. The mono candidate is also 0.54% below
its control, so this is evidence for a modest whole-image effect, not a
measurement isolating stereo arithmetic. Retain the change with its 1 KiB
ITCM saving and exact-output regressions. All five successful screens pass
workload checks with zero sampled underruns/drops, zero inner >=80% callbacks
and no inner/outer window gaps. These short screens do not establish full capacity. Physical SVF/ladder sweep listening, independent
output, longer mixed-channel and one-hour gates remain in HV-019.

Evidence: `logs/stereo-{0,4}-ladder-20261001-<suffix>.{json,log}` and
`logs/dp007-{stereo,mono}-{control,candidate}.log`. Control base `74f9fd67`,
`logs/dp005-profile.bin` SHA-256
`e3031f304a55cf0ecf75c1644c1cd52cd374af4952bdf974f8f5fcaa60e63745`;
candidate that base plus DP-007, `logs/dp007-profile.bin` SHA-256
`d5d23b97314824f7303bb420105fadf67442d4f70438f9318aea83c44229911d`.
An immediate candidate start preceded USB enumeration and never began a
workload; a subsequent control attempt stopped during setup with six console
dropped bytes and no timed result. Preserve both attempts in
`logs/dp007-stereo-enumeration-retry.log` and
`logs/dp007-mono-control-setup-failed.log`. A second stereo candidate attempt
also stopped during setup at five dropped console bytes after a fresh flash
and settling delay (`logs/dp007-stereo-candidate-repeat-setup-failed.log`).
It contributes no timed result. These setup losses remain open USB/control
qualification evidence; successful short captures cannot close USB/physical-MIDI
loss or full output acceptance. No second successful stereo candidate is claimed.


## 2026-10-01 — Sample arena granularity (DP-009)

Measure before choosing a policy: a telemetry-only image retained 64 KiB
extent pages, loaded nine existing `/Drums/Kicks` WAVs into a native Kit, then
loaded `/99 - Vintage Sound Library/Minimoog/Saw_Synth_Bass.sfz`. The repeatable
`scripts/bench_sample_allocation.py` records per-file requested/reserved bytes,
metadata, live size bins, image SHA and reclamation. Sources are preserved and
this screen saves no files; it replaces the unsaved bench session.

The allocator also owns persistent sequencer state. With no Pool samples the
baseline is **1,315,344 requested bytes / one object**, not zero. The initial
probe correctly exposed this; the driver was corrected to compare each workload
against its idle baseline. `SAMPLEMEM` includes every arena object, including
Project/render transactions, rather than claiming those bytes are PCM. Its
five disjoint live bins end at 1, 4, 16 and 64 KiB, then larger.

| Workload (excluding idle reservation) | Requested bytes | 64 KiB reserved | 16 KiB reserved | Reduction |
|---|---:|---:|---:|---:|
| Nine-pad drum Kit | 495,684 | 720,896 | 573,440 | 147,456 (20.45%) |
| Seven-sample SFZ Instrument | 2,708,454 | 2,752,512 | 2,752,512 | 0 |

The Kit has seven requests <=64 KiB and two larger; none are <=16 KiB. Its
measured requests would reserve 622,592 bytes with 32 KiB pages, compared with
573,440 at 16 KiB. Adopt 16 KiB for lower bounded slack across short resident
sets, with an explicit 4 KiB additional AXI metadata cost. The large SFZ gets
no PCM saving here; this is not a universal percentage reduction or a callback
speedup. Persistent sequencer reservation separately falls from 1,376,256 to
1,327,104 bytes (49,152 saved). Both actual board runs return exactly to their
own idle requested/reserved/object/bin counts and largest free extent.

The fixed free list has 2,048 records of two 16-bit page fields (8 KiB total).
Arena admission bounds page handles and requires enough records for the worst
case of alternating free/used pages; a 64 MiB arena needs at most 2,048 runs.
Release merges neighbors before asking for another record, including when
metadata is full. Runs remain sorted with bounded shifts, and an unsuccessful
release retains its handle. No live sample pointer moves, no callback/ISR
allocation is introduced, and the registry/refcount retirement boundary and
wire contract are unchanged. This is separate from Trim's output-size policy.

All **1,062 Daisy host tests** pass. Twenty allocator cases also pass under
ASan/UBSan. Coverage fills all 4,096 pages of a 64 MiB test arena, frees every
other page to exhaust the metadata, verifies surviving pointers/content,
rejects a fragmented two-page request, and reclaims/reallocates the entire
arena. Tests also cover size-bin boundaries, failed/double release, invalid
arenas, reinitialization, overflow, repeated eviction and 128 × 20 KiB requests
(4 MiB reserved instead of 8 MiB). Existing Bank/Project/render/Undo host tests pass.
Three former validation fixtures used a fixed 70,000-byte request in a
four-page arena; they now request `page + 1`, retaining the intended two-page
bounds checks with the smaller policy.

Normal/profile maps: AXI **489,832 / 492,168 bytes**, leaving
**34,456 / 32,120 bytes** for the bounded newlib heap. Static DTCM is 32,392,
CPU D2 239,712, DMA D2 22,268; ITCM 63,656 / 64,080. Both builds satisfy the
>=16 KiB heap reserve, 64 KiB static DTCM cap and other linker/placement guards.
Candidate board `MEMSTATS` after the selected allocation screen reports heap
used/peak/failures zero and 60,688 stack free-min of 65,536 bytes. Control stack
free-min was 60,212. Both screens have zero sampled underruns/console drops.

Control base `be24776a` content plus DP-009 telemetry (built before that commit),
`logs/dp009-64k-profile.bin` SHA-256
`21c723b46c37e930f0f2ecc6a8ba9604c93624e521601f4697d0dea697106f83`.
Candidate adds 16 KiB extents/compact metadata,
`logs/dp009-16k-profile.bin` SHA-256
`c1fea4cc53cfff66d6ce4e6c4a787d5e893a41bb579c1035104ee4afbff636a9`.
Evidence: `logs/dp009-{64k,16k}.{json,log}`, the initial
`logs/dp009-64k-baseline-probe.{json,log}`, and
`logs/dp009-final-{build,tests,asan}.log`. HV-016o/HV-042 retain full Bank/Project
pressure, memory exhaustion/recovery, active import, physical output/listening
and soak; the selected capacity screen does not close those gates.

The first combined board workflow run failed all three selected tests
(`logs/dp009-workflows.xml`, `logs/hil-20261001-161921.log`): Bank New,
Store/Recall and cancellation ran, but Save copy never advanced `BANKSTATS`;
Project navigation timed out waiting for Main Menu; render/publish/Save/Undo
completed its content checks but one voice remained after the final release.
The latter test passes unchanged when run alone after fresh flashes on both
64 KiB control and 16 KiB candidate (`dp009-{control,candidate}-render.xml`,
HIL captures `162249` and `162727`). The original combined failure remains
evidence; its cause is not established by the isolated passes. An isolated
candidate Project run also fails navigation (`dp009-candidate-project.xml`,
capture `162758`). None of these failures is counted as physical acceptance.

A diagnostic runner adding 300 ms after each ESP32 input makes Project pass,
while Bank Save copy and the following render/Undo release still fail
(`logs/dp009-paced-workflows.py`, `dp009-paced-workflows.xml`, capture `162845`).
The pacing changes only the test driver; it does not establish UI latency or
repair the ordinary HIL workflow.
Repeating the same paced sequence after a fresh 64 KiB-control flash gives the
same two failures (Bank Save copy and subsequent render/Undo release) and a
Project pass (`dp009-control-paced-workflows.xml`, capture `163231`). Thus these
failures also occur before the 16 KiB policy; their root cause and the full
workflow gate remain open. They are not a successful allocator stress result.
The ESP32 image was not independently read back and identified for these
follow-ups; identify both boards before closing the two-board acceptance gate.

The final candidate's requested 90-second combined eight-Mono screen passes
with 135 MIDI bursts, internal recording, arpeggiator, modulation/locks,
SD audition and one Pattern copy/load cycle. Capture
`logs/stereo-0-ladder-20261001-163605.{json,log}` contains 95,129 outer calls,
mean **290,924 cycles**, peak **363,460 cycles (75.7208%)**. Nineteen coherent
inner windows contain 95,000 calls, 394 >=70%, zero >=80% and zero overruns;
inner/outer window gaps and sampled underruns/console drops are zero. This is
an integrated-image screen, not a matched timing experiment for allocation
granularity or physical DMA/output continuity acceptance. Preserve longer,
mixed-channel, listening and one-hour gates in HV-019.

Restored the normal QSPI image with profiling disabled:
`logs/dp009-normal.bin`, SHA-256
`e42b744fb4d4235d64bb500978ba0024691f6cdcaa7e713d55b95184bdf4dc7c`.
The real newlib fault/recovery HIL passes (`dp009-normal-memory.xml`,
`logs/hil-20261001-164004.log`). `MEMSTATS` reports heap capacity 34,456 bytes,
used/peak 0 before the probe and 40 afterward, exactly one intentional failure,
and stack free-min 60,096 of 65,536 bytes. The idle callback continues with zero
sampled underruns/drops. This startup/probe watermark does not qualify the full
nested-IRQ or Bank/Project stack workload.

## 2026-10-01 — Track-owned Arp and SRAM startup

The Track-performance change moves Arp configuration ownership and editing;
the bounded callback generator and prepared snapshot fields are unchanged.
The preceding Stop fix separates stopping from configuration, and the SRAM
repair defers CPU runtime construction only in the debug image. A short matched
normal-QSPI screen checks the integrated callback path; it does not measure an
optimization or qualify debug timing.

Both images use 480 MHz, 48 kHz, 48-frame blocks, QSPI `-O2`, outer DWT profiling
enabled and callback detail disabled. Eight raw-sample Mono Tracks share the
resident `/Drums/Kicks/bassdr01.wav`, with step zero enabled in a
four-step Pattern at 120 BPM, other Tracks muted, Arp Off and the frontend on
Home. Setup settles for six seconds before capture; the same probe and polling
run on both images (`logs/arp_timing_probe.py`). Seven coherent outer windows
contain 35,010 callbacks per run:

| Image | Mean cycles | Peak cycles | Peak / 480,000-cycle budget |
| --- | ---: | ---: | ---: |
| Pre-change callback source | 85,261 | 164,053 | 34.1777% |
| Track-performance candidate | 85,379 | 163,113 | 33.9819% |

Mean cost differs by 118 cycles (0.14%); this single short pair supports no
performance-gain claim. Each inner capture contains 35,000 calls, zero >=70%,
zero overruns and no missing windows. STATE confirms eight voices and zero
stream underruns throughout; each image already reports one console drop at
the first post-boot probe, with no increment through the workload. The screen
excludes active-Arp edits, burst MIDI, extended modulation, recording,
streaming/file operations and independent codec output capture. The probe's
raw sample-loop request omits the current boot-session field; its region/loop
setup was not confirmed. This is matched eight-voice timing evidence only,
not validation of loop behavior.

The baseline is `1bf831a26e2aa5c8efde02b826e486b65856a629`, built in an isolated
worktree with only the protocol-version constant changed to 12 for the current
frontend handshake. Its callback source precedes all three changes. The
candidate is the Track-performance tree atop Stop/SRAM commit `7b001741`.
Profiling binary SHA-256 identities:

- Baseline: `f175548d8a60dd2aa5dd96f235b490f71e32736df19e29c63a80d254ae1052ef`
- Candidate: `df9213979a849ada88bece9857f207343a08e06aff0cbe3e415368bf2ee2fc72`

Raw evidence: `logs/arp-timing-{baseline,candidate}.log`,
`logs/arp-timing-{baseline,candidate}-commands.log`, corresponding run/flash
logs and `logs/arp-timing-images.sha256`. The normal paired-image Arp HIL and
framebuffer checks are recorded in [HV-031](hardware-validation.md#hv-031--arpeggiator).
The repaired SRAM ST-Link startup/MEMSTATS checks are recorded in
[HV-016k](hardware-validation.md#hv-016--bank-sd-transactions).
Retain the 85.3713%/86.5040% findings, later deadline breaches, loaded Stop and
recovery checks, physical MIDI/listening, full callback workload and one-hour
soak. These diagnostic windows close no phase or capacity gate.

The workload runner now uses confirmed Play Arp readback instead of the
Instrument revision, starts with Project New to clear prior Track performance,
and disables its mode during cleanup. A paired setup/reset/disable smoke passes
(`logs/arp-bench-owner-{smoke,commands}.log`). A requested 20-second eight-Mono
screen with Arp, the existing two-oscillator modulation/lock workload, live
filter edits and streamed audition passes its sampled voice/underrun/drop
assertions (`logs/stereo-0-ladder-20261002-034454.{json,log}`). JSON records
confirmed enabled Up, two octaves, division 0, 75% gate, latch On and as-played
velocity before chord admission. Four coherent windows contain 20,009 outer
calls: mean **224,580 cycles**, peak **319,184 cycles (66.4967%)**; inner calls
20,000, no >=70% blocks, overruns or window gaps. The profiling binary identity
matches the candidate above. The derived `.dwt.log` prefixes the raw capture
with its boot `profile_config` for the parser.

The first attempt fails before Arp setup because the region readback remains
at one-millisecond fades after requesting zero (`logs/arp-verified-bench-run.log`,
`logs/stereo-0-ladder-20261002-034241.json`). Retrying with those existing fade
values passes the short screen, but the runner's raw sample-edit request also
omits boot-session identity: readback remains full-file, Loop Off, rather than
the requested ten-second loop. Preserve both results. Migrate these raw harness
messages and require complete region readback before using the runner for
loop/region or loaded-recovery acceptance. No recording, MIDI burst, file cycle,
physical output or long soak was exercised by this 20-second screen.

## 2026-10-11 — Whole-Pattern swap cost

Question: what a whole-Pattern commit costs in the callback since Stage 4 grew a
Pattern to 56 KiB (roadmap concern "Pattern swap copy grew"). Ordinary step and lock
edits commit only their dirty rows and steps; a Pattern launch, Song transition or
`ReplacePattern` copies the whole pending Pattern in `CommitPendingPattern()`, timed by
the `seq_commit` detail scope.

Image: Daisy `WAVEX_PROFILE_CALLBACK_DETAIL=ON` from `1cd8805c`
(`build-profile-detail`), SHA256
`71810561120797e0c3b3bfb48c4d35d6bdc338e8ac3d817c3fc1496ce330f01f`. Workload:
`scripts/bench_pattern_swap.py` plays one Pattern for 30 s, then launches Pattern
slots 1 and 2 alternately (40 launches, 40 confirmed) while playing. Budget 480,000
cycles per 48-frame block.

| Phase | Windows | Peak callback | `seq_commit` in the peak block |
|---|---|---|---|
| Playing, no launches | 6 | 20,659-32,920 cycles (4.3-6.9%) | 0 (one window: 661 cycles, an edit commit) |
| Launching while playing | 16 of 17 | 88,441-92,841 cycles (18.4-19.3%) | 61,034-65,648 cycles, 1 call |

Every launch window's peak block is the commit: about 63,500 cycles (13% of a block)
added to whatever else that block renders. This screen ran a light load (no voices
held) and closes no capacity gate; a launch landing on a block near the recorded
melodic peaks (77.2% eight-note, 94.6% 32-note) would add the same amount. Both boards
were restored to normal images afterwards.

## 2026-10-13 — Owned-pointer Pattern publication

Launch and install exchange the existing engine-lifetime Pattern buffers. A
lazy edit mirror refreshes only the step or row needed by an edit; capture and
page readback merge pending edits with committed storage. The scheduler still
refreshes its timing state during publication, so the measured scope is more
than the pointer exchange alone. Song sections already borrow Project pointers;
Song exit retains one full copy to release that lease, removing its former
second publication copy. See [ownership details](features/sequencer.md#4-edits-and-protocol).

The same `scripts/bench_pattern_swap.py` workload ran on both images: 30 seconds
playing, then 40 alternating slot launches, all 40 confirmed in each run. Both
used 480 MHz, 48 kHz, 48-frame blocks, QSPI `-O2`, UART and callback detail
profiling. No voices were held. Each run supplied five quiet and 18 launch
windows, with 115,000 inner callback samples total and zero >=70% or over-budget
samples. Detail stages describe the **peak block in each window**, not every
individual launch.

The baseline predates foreground SD/save diagnostics added before `b1c65639`;
that range contains no callback or sequencer runtime changes. This is a matched
workload comparison of identified binaries, not an identical-layout microbenchmark.

| Image | Launch-window peak callback maximum | `seq_commit` range in commit-bearing peak blocks | Median `seq_commit` |
| --- | ---: | ---: | ---: |
| Whole-copy baseline | 94,907 cycles (19.7723%) | 59,996–65,284 cycles, 16 windows | 63,057 cycles |
| Owned-pointer candidate | 35,765 cycles (7.4510%) | 7,825–8,644 cycles, 17 windows | 8,208 cycles |

The median observed commit cost fell by **54,849 cycles (87.0%)**. The remaining
launch windows selected a peak block with no commit. Quiet-window peaks ranged
from 25,845–33,372 baseline and 23,760–27,958 candidate cycles. These are short,
light-load measurements; do not extrapolate a fixed saving to a loaded callback
or claim the capacity gate passed.

Binary SHA-256 identities:

- Whole-copy detail image (`1cd8805c`, same image as the October 11 screen):
  `71810561120797e0c3b3bfb48c4d35d6bdc338e8ac3d817c3fc1496ce330f01f`.
- Candidate detail image (working tree atop `b1c65639`):
  `b72b529db693f0e3082f95042036987eec144cb4238fc37dbe237334e39a3607`.
- Candidate normal image used for subsequent HIL:
  `a6c19edd89f07315b9ea2db78649514ab9a538c55b8a29afd59379fe8a682bf4`.
- Unchanged frontend:
  `583b806b9e9e64e3c86c60531e04d10fd462623dc452094aaa43b63fd99bda19`.

An initial candidate setup exposed a foreground race: capture could complete
between the Project allocation check and its consumer's state read, producing
`SEQ_SLOT_NO_MEMORY` without an allocation attempt. The fix defers consumption
when the pump observed capture still in flight. The successful candidate above
includes it. A separate stale `.bin` attempt was stopped and excluded; the
default build refreshes ELF/HEX, and the flash target regenerates BIN.

Evidence is under `logs/pattern-pointer-20261013/`: `{baseline,candidate}-bench.log`,
`{baseline,candidate}-daisy.log`, image hashes, build/flash logs and the preserved
`capture-race-attempt.log`. Host ownership/readback/Song tests and sanitizer
checks passed (78 sequencer tests and 22 storage tests). The normal candidate
then passed all eight selected grid, Track, solo and Pattern-file HIL tests in
104.13 seconds (`hil.{log,xml}`); it remains installed. These checks are separate
from physical output acceptance. Remaining work is
[HV-005d](hardware-validation.md#hv-005--phase-2-timing-and-soak-gate): first-edit row
refresh, the single Song-exit copy and launches under full MIDI/SD contention,
physical listening/release timing and the one-hour mixed-channel soak. Preserve
the earlier 85.3713%/86.5040% findings and later deadline breaches. Reassess all
placement, locality and callback assumptions on identified RT1176 images;
Daisy savings do not qualify that target.

## 2026-10-13 — Full-load Pattern launches after pointer publication

The pointer-update firmware (`162d9650`) completed a **621.196-second** combined
eight-Mono workload. The persistent QSPI `-O2` image used 480 MHz, 48 kHz,
48-frame blocks, UART, outer/inner DWT profiling, detail OFF and hot-path logging
OFF. The harness migration and workload extension are recorded with this entry;
no firmware behavior was changed for this test.

The run used all eight render channels, one sample oscillator per voice,
full-drive 24 dB ladder filters, three envelopes, two pitch-follow LFOs, eight
modulation routes per Voice, sequencer locks, live filter edits, live-lock
recording, forwarded MIDI expression, MIDI note bursts and the arpeggiator.
SD audition ran alongside playback, with restart after file operations. Two
workload Patterns alternated every ten seconds; each launch was followed by a
hidden-step lock edit and row enable to exercise the stale edit mirror.

| Measurement | Result |
| --- | ---: |
| Outer callbacks / complete windows | 620,186 / 124 |
| Weighted mean callback | 146,393 cycles (30.4985%) |
| Maximum callback | **266,733 cycles (55.5694%)** |
| Worst measured headroom | 44.4306% |
| Inner callbacks | 620,000 |
| Inner >=70% / over-budget / missing windows | 0 / 0 / 0 |
| Confirmed Pattern launches / save-load cycles | 61 / 10 |
| Console-injected MIDI-channel bursts | 283 |
| Sampled stream underruns / console RX drops | 0 / 0 |

Every sampled state reported eight voices and streaming active. Internal-mix
recording captured 960,000 frames (20 seconds), peak 32,112, zero clip count and
zero recording/capture errors; it was discarded after verification. Recording
was active only for that initial interval. File load intentionally stops and
restarts the sequencer; this is not a claim of uninterrupted transport during
load. The evaluator classifies this workload **COMFORTABLE** (<60%).

Fixture: `/Drums/Loops/loop15_3.wav.wav`, PCM16 stereo at 44.1 kHz, 74,887 frames.
Readback confirmed Loop On over frames 30,787–74,887, zero fades/crossfade and
as-recorded channels before per-Voice Mono downmix. This is a shared resident
fixture, not distinct large assets per voice. The initial historical harness
failed setup because its Voice messages/navigation were obsolete; the old
song-length fixture was also refused by resident admission. Those attempts
produced no capacity evidence. The updated harness uses current Voice slot/id
and session identity, current navigation, and complete region readback.

Run: `scripts/bench_stereo_channels.py --stereo 0 --seconds 620 --topology ladder
--extended-modulation --lfo-pitch-follow --live-lock-recording --midi-expression
--midi-bursts --arpeggiator --record-source 3 --pattern-launch-seconds 10`, with
the identified image and `--commit 162d965097338de35688b2b09679d95d0bf1f24d`.
Evidence: `logs/stereo-0-ladder-20261013-121056.{json,log}` and
`logs/pattern-full-load-20261013/{run.log,performance.txt,summary.json,images.sha256,harness.sha256}`.
Image SHA-256:

- Profiled Daisy: `0d1cda69496c41e367846615b22e116e0853886f769f3b59cdcdcdc6077496a2`.
- Normal Daisy restored afterward: `a6c19edd89f07315b9ea2db78649514ab9a538c55b8a29afd59379fe8a682bf4`.
- Unchanged frontend: `583b806b9e9e64e3c86c60531e04d10fd462623dc452094aaa43b63fd99bda19`.

This passes the measured fixed eight-Mono scenario. It does not close the
mixed-channel one-hour soak, independent output/listening, physical MIDI or
interrupt-entry latency gates. Console drops are not a musical queue-overflow
counter. Loaded first-edit work was included in total callback timing but not
isolated by stage; Song exit was not exercised. Keep those HV-005d checks and
the earlier 85.3713%/86.5040% and deadline-breach findings open; this is not a
matched before/after run against those workloads. RT1176 needs fresh measurements.

## 2026-10-13 — Matched loaded Pattern publication comparison

The comparison uses the immediate parent `b1c65639` and pointer-update commit
`162d9650`, in baseline → candidate → baseline order. The baseline is an isolated
`git archive` snapshot; the working branch remains `develop`. The current
`10a074ff` firmware sources match `162d9650`. Production differences are limited
to `sequencer_transport.hpp`, `pattern_exchange.hpp` and the associated
foreground capture/allocation race fix in `project_session.cpp`.

Each run starts from a fresh session and uses the unchanged harness and exact
command from the preceding loaded screen: 620 seconds requested, eight Mono
voices, one sample oscillator per Voice, ladder filters, modulation/locks,
MIDI expression/bursts, arpeggiator, streaming, initial 20-second internal
recording, alternating Pattern launches every ten seconds followed by step/row
edits, and Pattern save/load every minute. The shared resident fixture is
`/Drums/Loops/loop15_3.wav.wav`, PCM16 stereo at 44.1 kHz, with frames
30,787–74,887 looped and fades/crossfade disabled. This is a matched workload
procedure, not a cycle-synchronized event replay: console/foreground timing and
the number of control/MIDI passes can vary.

Both images use the same GCC 13.2.1 toolchain and matching CMake configuration:
persistent QSPI `-O2`, profiling ON, detail OFF, hot-path logging OFF, 480 MHz,
48 kHz and 48-frame blocks. Callback SRAM placement checks pass. This tests the
whole committed change, including its linked-layout effects; it does not
isolate cache locality or the cost of an individual loaded launch.

| Run | Actual duration | Outer callbacks / windows | Weighted average | Maximum callback |
| --- | ---: | ---: | ---: | ---: |
| Baseline 1, `b1c65639` | 621.039 s | 620,189 / 124 | 149,175 cycles (31.0781%) | 269,553 cycles (56.1569%) |
| Candidate, `162d9650` | 620.713 s | 620,355 / 124 | 146,445 cycles (30.5094%) | 262,286 cycles (54.6429%) |
| Baseline 2, `b1c65639` | 620.121 s | 620,367 / 124 | 149,096 cycles (31.0617%) | 270,724 cycles (56.4008%) |

The candidate's peak was **1.51–1.76 percentage points lower**, or **2.70–3.12%**
fewer cycles, than the two baselines. Its average cost was **1.78–1.83% lower**.
The baseline peaks differed by 0.2440 percentage points. Retain the preceding
candidate run's **55.5694%** peak too: the same candidate binary and workload
procedure produced a 0.9265-point peak spread across those two runs. These
observations support a modest loaded improvement, not a guaranteed percentage
reduction in worst-case callback cost.

The separate light-load commit-stage reduction of **87.0%** remains valid for
that measured stage. It does not describe the full loaded callback. In
particular, the historical **85.3713%/86.5040% → 55.5694%** comparison cannot be
attributed to this change: the older workloads had two oscillators, short
crossfaded loops and other firmware differences. The matched pre-change image
already runs this current workload near 56%.

Each run completed 61 confirmed Pattern launches and ten save/load cycles;
console MIDI burst counts were 282, 281 and 283 respectively. All sampled states
reported eight voices, streaming active, zero stream underruns and zero console
RX drops. Each capture contains 620,000 inner samples with zero >=70%, >=80%,
>=90% or over-budget blocks, and no missing outer or inner windows. Across the
three runs this totals **183 launches, 30 file cycles and 1,860,000 inner samples**.
All three pass the measured callback timing screen and classify COMFORTABLE.

Each internal recording captured 960,000 frames with zero recording/capture
errors. Recording peaks were 32,367, 31,134 and 32,767; clip counts were **0, 0
and 1**. The single clipped sample in the baseline repeat is retained as an
audio-level finding, not a callback overrun. This is not clean-output/listening
acceptance. Song exit, isolated loaded first-edit costs, distinct large resident
assets, mixed-channel one-hour soak and physical MIDI/interrupt-entry timing
remain open. Preserve all historical higher-load and deadline-breach findings;
RT1176 requires fresh qualification.

Raw JSON/log pairs, in run order:

- `logs/stereo-0-ladder-20261013-183223.{json,log}`.
- `logs/stereo-0-ladder-20261013-184422.{json,log}`.
- `logs/stereo-0-ladder-20261013-185621.{json,log}`.

Binary SHA-256 identities:

- Baseline `b1c65639`:
  `be734283a6d6671de6fba74946e57db0be8d5ab33fe4f3ff2f2992628d85f9cb`.
- Candidate `162d9650` (same profiling binary as the preceding loaded screen):
  `0d1cda69496c41e367846615b22e116e0853886f769f3b59cdcdcdc6077496a2`.
- Unchanged frontend:
  `583b806b9e9e64e3c86c60531e04d10fd462623dc452094aaa43b63fd99bda19`.
- Unchanged benchmark script:
  `5adb0e55c65b3d8c533511e366fb937993908bda16da1c6e815f2eba10ba1d9e`.

Source/submodule identities, matching CMake configuration, compiler version,
image sizes, builds, flashes and per-run commands are preserved under
`logs/pattern-loaded-ab-20261013/`. The session-only runner restores the normal
firmware after the final run or a benchmark failure.
`summary.json`, `workload-validation.json` and the three `*-performance.txt`
files record the aggregation and matched workload checks. Normal firmware
(`a6c19edd89f07315b9ea2db78649514ab9a538c55b8a29afd59379fe8a682bf4`)
was restored, and both boards answered afterward (`restore-normal-state.json`).

## 2026-10-13 — Beads-inspired modulation and playback trials

Starting source: `99ebc75d`, following the matched Pattern-publication comparison
above. Upstream Beads is local at `/home/petem/git/src/Synth/eurorack`, revision
`f4cfa7697095a28d292bff758beb51deb49b5a86`. Its small pitch tables and compile-time
render choices motivate separate experiments; its internal-SRAM delay buffer
and grain capacity are not WaveX SDRAM or RT1176 performance evidence.

The data contract stays the same: each voice owns five exponent/value cache
entries; the final accumulated exponent is the key. A candidate shared table is
initialized before audio and read-only thereafter, outside DMA memory. Event
subdivision, modulation advancement, route order, exact unity and exceptional
libm behavior remain unchanged. Playback selection moves outside the sample
loop without changing the source clock, trim/loop boundaries, crossfade math,
release offsets or sample representation. No general PCM cache is added.

**Numerical preflight:** the original 2,048-interval float table passes the
existing 65,537-point sweep but fails a new 4,194,305-point sweep at relative
error `1.22257e-7`, above the unchanged `1.2e-7` bound. A 4,096-interval float
table passes (16,388 bytes; measured maximum below 117 ppb / 202 microcents).
The smaller candidate stores 1,025 q31 values (4,100 bytes), interpolates through
the pinned CMSIS `arm_linear_interp_q31`, then converts once to the existing
float multiplier. The denser sweep plus one million non-grid inputs pass the
same bound (maxima below 115 / 116 ppb, respectively; dense-sweep pitch error
below 198 microcents). Integer powers and adjacent-float boundaries, monotonicity
on the sweep, signed zero, NaN/infinities and libm fallback are checked. This is
host numerical evidence, not listening acceptance.

The following independent 90-second screens all use eight Mono voices, one
oscillator per voice, the same stereo PCM/one-second loop, ladder filters,
three envelopes, two pitch-following LFOs, eight routes, locks/live edits,
MIDI bursts/expression, arp, streamed audition, internal recording and Pattern
launches every ten seconds with immediate hidden-step/row edits. Each finishes
eight launches and one save/load cycle. Mean values are weighted outer DWT
cycles; maxima are observed maxima, not estimates of the worst possible block.

| Image | Duration (s) | Mean cycles | Peak cycles | Peak budget |
|---|---:|---:|---:|---:|
| Unchanged baseline | 91.069 | 147,456 | 236,817 | 49.3369% |
| Float table only | 91.234 | 146,330 | 244,838 | 51.0079% |
| Mono/stereo common-reader specialization only | 90.309 | 144,658 | 261,706 | 54.5221% |
| Unchanged baseline repeat | 90.954 | 147,559 | 238,899 | 49.7706% |

All four have 18 complete inner windows / 90,000 callbacks, no >=70% blocks,
no overruns, no missing outer/inner windows and zero sampled stream underruns
and console drops. The lower candidate means do not establish improved tails.
The full Mono/stereo specialization adds about 5 KiB of ITCM; the combined
candidate instead specializes only the common Mono reader to bound code size.

The separate detail baseline observes changing-exponent stage totals of
2,365–7,044 cycles (median 5,463; 19–48 calls) in its selected peak callbacks.
These inclusive measurements include timing-scope overhead and only describe
those selected blocks. Detail images are excluded from capacity comparisons.

Evidence so far: `logs/beads-dsp-20261013/` contains immutable candidate images,
source snapshots, numerical results, builds/disassembly, manifests, and
`summary.json`. Raw short captures are
`logs/stereo-0-ladder-20261013-{211322,211640,211945,212257,212603}.{json,log}`;
`211322` is detail instrumentation. Further qualification and final disposition
are recorded below; these short screens alone do not close HV-005/HV-019.

The q31-only 90-second screen (`214023`) measured mean **145,565 cycles** and
peak **233,092 cycles / 48.5608%**. It completed eight launches, one file cycle
and 90,000 inner samples with zero >=70% samples, overruns, report gaps,
sampled stream underruns or console drops. Its mean is about 1.3% below the
short baseline/repeat; this screen does not establish a sustained tail benefit.
The float-table and full Mono/stereo variants are not retained.

**Reporting correction:** the initial 621.142-second baseline (`212827`)
measured mean 146,461 cycles and peak 263,945 cycles / 54.9885%, completing 61
launches and ten file cycles. Its 124 observed inner windows contain 620,000
samples with no threshold crossings, but window 157 is absent (156 → 158).
The callback publishes every 5,000 calls while the foreground previously read
the latest-value mailbox on a separate five-second wall timer. Drift can replace
an unread report. Completed inner/detail reports now drain every foreground
iteration, independently of the outer report timer. No callback timing boundary
changes, and the normal binary remains byte-identical. The original gap is
retained; only a fresh comparison with the same correction on both images can
qualify that corrected measurement path.

Host verification separately passes all **1,187 Daisy tests** and **203 focused
ASan/UBSan tests**. The renderer differential test compares exact output with
the established reference across playback/channel/filter/loop/release cases,
now alternating crossfade on/off to exercise both selected paths. Normal,
profiling, detail, output-probe, Stage B and direct-SRAM debug configurations
build; linked callback placement checks pass. The combined profile uses
62,880 bytes of ITCM, 30,664 bytes of DTCM, 498,024 bytes of AXI SRAM and 191,456
bytes of CPU D2 SRAM. These builds do not establish physical timing or listening.

The initial combined candidate (`214326`, prior reporting schedule) completed
**621.254 seconds**, 61 launches and ten file cycles. Its mean was **142,233
cycles / 29.6319%**, peak **246,561 cycles / 51.3669%**. All 124 inner windows
were present: 620,000 callbacks, zero >=70% samples and zero overruns. Sampled
stream underruns and console drops stayed zero. The 960,000-frame internal take
reported no recording/capture error and no clipping. Against the preceding long
baseline, mean cost fell **2.89%** and observed peak cost **6.59%**; the baseline's
missing inner report remains a qualification limitation. Corrected-profile
comparison and soak results follow below.

### Matched comparison with complete report draining

Both images use the same foreground reporting correction and matching CMake
settings (480 MHz, 48 kHz / 48 frames, QSPI `-O2`, detail and hot-path logging
OFF; GCC 13.2.1). The baseline is an isolated `99ebc75d` archive with only the
`main.cpp` reporting correction. The candidate adds the q31 table and Mono
reader specialization. The frontend remains unchanged.

| Image | Duration (s) | Mean cycles | Mean budget | Peak cycles | Peak budget |
|---|---:|---:|---:|---:|---:|
| Baseline + reporting fix | 620.845 | 146,501 | 30.5210% | 265,671 | 55.3481% |
| Combined candidate + reporting fix | 621.079 | 142,252 | 29.6358% | 265,688 | 55.3517% |

**This workload shows 2.90% lower average callback cost. No peak reduction is
established:** the maxima differ by only 17 cycles, and the
earlier candidate's 51.37% peak did not repeat. Each run completes 61 launches,
ten file cycles and 124 complete inner windows / 620,000 samples, with zero
>=70% samples, overruns, missing outer/inner windows, sampled stream underruns
or console drops. Both 960,000-frame internal recordings report zero
recording/capture errors and **one clipped sample**; these are timing passes,
not clean-output/listening acceptance.

Raw captures: `logs/stereo-0-ladder-20261013-{215520,220712}.{json,log}`.
Evidence under `logs/beads-dsp-20261013/` includes commands/manifests, source
patches, `matched-configs.json`, `compiler-version.txt`, `final-placement.txt`
and `elf-bin-checks.json`. The table occupies 4,100 bytes at CPU D2 address
`0x30035a8c`; the existing CMSIS kernel remains in QSPI. No independent code
placement optimization is included.

SHA-256 image identities:

- Corrected baseline: `5a348d228fd40499fd9952b5960a51ba4bc1469b30df49af7ec316be5d31f4cf`.
- Combined profiling trial: `af79c1fd732d5b7fa604a73d4f1d6f02c04b7badfc4b871fcf6fde9f22e4273b`.
- Combined normal trial: `94b012c6c98d6166e6617440086ad52a05dde58849699dbcf22fd211f033f735`.
- Combined detail trial: `d4702f93c8b1a3f1b344821f59d463ec78043a584ad8a455630164903da540d1`.
- Combined output-probe build: `768c5375a99165ec38207323453bfe66faa563b327f56e3cee9248f71ee9813e`.
- Unchanged frontend: `583b806b9e9e64e3c86c60531e04d10fd462623dc452094aaa43b63fd99bda19`.

### Fixture correction and sequencer-driven qualification

The first mixed-channel attempt (`221812`) failed immediately: eight voices
were expected but six were active. Removing arp from the short transition
preflight (`222004`) then exposed **zero** sequencer voices. Inspection against
the current HIL sequencer fixture identified the cause: sample-bound Tracks own
keyboard Voices, while the benchmark's default path wrote pad triggers.
The existing `--melodic` four-lane path used notes, but the default path did not.

The benchmark now writes note lane 0 on enabled steps (note 60, velocity 100,
96-tick overlapping gates), clearing the lane on other steps. The optional
four-lane chord workload remains separate. The corrected mixed-channel workload
omits arp and MIDI bursts; the fixed-mix workload exercises those separately.
No firmware or timing-image change is involved in this fixture correction.

All preceding default-fixture measurements on this date remain evidence for
live/arp-driven audio with Pattern publication, edits and file operations. They
**do not** establish sequencer-retrigger load, including the earlier loaded
Pattern-pointer comparisons. Their reported callback values are retained; new
fixture results must not be compared to them as matched workloads. Both failed
setup captures and their exact commands remain under
`logs/beads-dsp-20261013/`; neither contributes soak time.


The corrected fixture's short mixed-channel preflight (`222214`) completes all
five channel mixes and repeated transitions in 76.792 seconds (75 requested), with the expected
8/7/6/5/4 voice counts, one file cycle and uninterrupted streamed audition.
Its 75,000 inner samples contain zero threshold crossings, overruns or report
gaps; the observed outer peak is 226,239 cycles / 47.1331%. This is a fixture
preflight, not the one-hour gate.

The first matched corrected-fixture pair keeps both firmware images unchanged:

| Image | Duration (s) | Mean cycles | Peak cycles | Peak budget |
|---|---:|---:|---:|---:|
| Baseline + reporting fix (`222520`) | 620.011 | 145,099 | 274,330 | 57.1521% |
| q31 + Mono-reader candidate (`223711`) | 621.271 | 140,942 | 290,300 | 60.4792% |

Each completes 61 Pattern launches and ten file cycles. Both provide 125
complete inner windows / 625,000 samples with zero >=70% samples, overruns,
missing outer/inner windows, sampled stream underruns or console drops.
The candidate lowers mean cost by 2.87%, but its observed maximum is higher.
The longer soak is therefore deferred while an unchanged baseline repeat and
table-only candidate distinguish repeatability from renderer/image-layout
cost. No peak-headroom improvement is claimed from this pair.


**Renderer disposition:** retain the existing reader. The additional Mono
specialization improves mean cost in the combined image, but a repeat control
also reaches above 60%: the initial peak difference does not prove a renderer
regression. Its sustained tail benefit remains unestablished, and it consumes
another 2,016 bytes of ITCM over the q31-only candidate. Prefer the smaller
change while keeping this experiment available for a separately justified retry. Its source is preserved as `combined-reader-final.hpp`; the expanded
crossfade-on/off differential regression remains. The table-only comparison
and qualification below determine the final DSP change.


The unchanged control repeat (`224938`, same baseline SHA-256) completes
620.343 seconds with mean **145,125 cycles** and peak **294,455 cycles /
61.3448%**. It completes 61 launches and ten file cycles, with 625,000 complete
inner samples, zero threshold crossings, gaps, sampled underruns or drops.
Its internal recording has 960,000 frames, zero errors and zero clips. The
baseline means agree within 26 cycles, while their maxima differ by 20,125
cycles. The combined candidate's 60.4792% maximum lies between these controls;
there is no demonstrated renderer tail regression or sustained peak benefit.


The retained table-only source passes **1,187/1,187 Daisy host tests** and
**204 focused ASan/UBSan tests** (184 plus 20 additional curve/Song/reader
checks). Normal, profiling, detail, output-probe, Stage B and direct-SRAM debug
builds pass. The profiling image uses **60,864 bytes of ITCM**, leaving 4,672
bytes; the shared table remains 4,100 bytes in CPU D2 SRAM at `0x30035a8c`.
The CMSIS interpolation kernel is at QSPI `0x9008d628`. The normal/profile/
detail/probe binaries built from the working tree match the isolated q31-only
trial binaries byte-for-byte. Evidence: `selected-image-identities.json`,
`selected-placement.txt`, `selected-sections.txt`, `q31-final-host-tests.log`
and `q31-final-asan-{tests,additional}.log` under the experiment directory.


### Retained table-only comparison

The q31-only image (`230131`) completes **620.147 seconds**, with mean
**143,720 cycles / 29.9417%** and observed peak **294,718 cycles / 61.3996%**.
It completes 61 Pattern launches, ten file cycles and 282 injected MIDI bursts.
All 125 inner windows / 625,000 samples are present, with zero >=70% samples,
report gaps or overruns. Stream underruns and console drops remain zero.
The 960,000-frame internal recording reports zero errors and zero clips.

Against the two corrected-fixture controls (145,099 / 145,125 mean cycles),
this is **0.95–0.97% lower mean cost**, or about 2.9 microseconds per callback.
The peak differs from the repeat control by 263 cycles (0.055 percentage points
of budget), far below the observed control-to-control variation. **No sustained
peak-headroom improvement is established.** Both images fall in the performance
guide's **STAY** band for this workload; they do not supersede the historical
high-pressure findings or qualify different assets/targets.

Retain the q31 table and existing voice caches, reporting correction, benchmark
fixture correction and diagnostic stages. Reject the extra reader specialization
for this change. The table-only image identities used for remaining qualification
are:

- Profiling: `9a75f0d60cafcce085527bf57199f9b71a498f14c490974638ff4ea84048690b`.
- Normal: `39e0a7aac4e39949c98cb480d40112aa50ecb8c342da974428c0de5a66bda238`.
- Detail: `f6e34af0dd77386737a8bc2bc7de468cfa043f48476d8c6bfd7c1c287aed3111`.
- Output probe: `dd077c1373d34d70ee4906768be508b2e0857fa61aaf3229d15dedc7c9bae9a9`.
- Frontend unchanged: `583b806b9e9e64e3c86c60531e04d10fd462623dc452094aaa43b63fd99bda19`.


### Corrected-fixture one-hour mixed-channel soak

The retained profiling image completes **3,669.881 seconds** (3,665 requested)
on the corrected note-lane fixture, switching every 610 seconds through all
five full-channel mixes (8/7/6/5/4 voices), then returning to Mono and repeating
the first stereo transition. All **61 Pattern save/load cycles** pass. Streamed
audition, extended modulation, pitch-follow, live lock recording/edits and MIDI
expression remain active; the initial internal capture is 20 seconds. Arp,
MIDI bursts and Pattern launches are covered by the separate fixed-mix screen,
not this constant-voice-count mix cycle.

The outer result is mean **126,007 cycles / 26.2515%**, peak **236,106 cycles /
49.1888%**, in the **COMFORTABLE** band for this scenario. All **734 complete
inner windows / 3,670,000 callbacks** are present: zero >=70%, >=80%, >=90% or
over-budget samples, longest over-budget run zero, no missing outer/inner
windows. Sampled stream underruns and console drops remain zero. All five
voice counts match the channel budget, with streaming active throughout. The
960,000-frame recording reports zero recording/capture errors and zero clips.

This passes **HV-005b for this identified shared-PCM workload**. It does not
qualify distinct large resident assets, physical MIDI/IRQ-entry latency,
listening, the historical higher-pressure cases, or RT1176. Inner DWT counters
also do not independently prove output-DMA continuity. Do not compare the
mixed-soak mean/peak with the fixed-Mono MIDI/arp screen as an optimization gain.

Evidence: `logs/stereo-0-ladder-20261013-231252.{json,log}` and
`logs/beads-dsp-20261013/selected-soak-{manifest.json,run.log,ready.json}`.
The profiling SHA-256 is the retained `9a75f0d6…` identity above; the benchmark
SHA-256 is `48594055f7a399cba0257460b1127a21ceb34a767ab7dabf844d6bc9bf8c3a7a`.


### Loaded Pattern and Song attribution

Detail image `f6e34af0…` completes the corrected 90.334-second Pattern workload
(`logs/stereo-0-ladder-20261014-001536.{json,log}`): eight launches, one file
cycle, 19 complete peak reports and no sampled underruns/drops. In selected
peak callbacks, inclusive `seq_commit` totals range 4,098–12,712 cycles
(median 5,687; one or two calls); `seq_mirror` ranges 1,825–13,644 (median
2,839; one call). The latter includes requests where the row is already valid;
it is not a per-copy average. `mod_exp` totals range 2,734–7,895 cycles
(median 4,015; 16–40 calls). These are diagnostic selected-block totals with
instrumentation overhead, not capacity measurements or a matched kernel speedup.

The 90.950-second looping Song workload (`001745`) completes five confirmed
Song entries/exits and one file cycle. All 18 peak reports are present, with
no sampled stream underruns or console drops. Every exit appears in a selected
peak block: `song_exit` spans **167,462–173,487 cycles** (median 171,922).
The largest instrumented outer callback reaches **100.5852%** of budget;
inner observed windows have five >=90% samples but zero over-budget samples.
This exposes a large remaining owned-copy cost. The instrumented result cannot
qualify ordinary firmware; paired detail-OFF Song confirmation follows below.


The retained **normal image** `39e0a7aa…` and unchanged frontend pass **all 36
selected two-board HIL tests**, covering the sequencer grid/Track/Solo paths,
Pattern files, modulation destinations/envelopes/LFOs, stereo/Mono channel
admission, oscillator edits and sample-edit/audition/save controls. Evidence:
`logs/beads-dsp-20261013/hil.{log,xml}`, `hil-command.json` and the final
`selected-normal-ready.json`. These functional checks do not substitute for
callback capacity, listening or physical MIDI/IRQ latency.


**Detail-OFF Song confirmation — capacity gate blocked:** the retained profiling
image (`logs/stereo-0-ladder-20261014-003231.{json,log}`) completes 90.394
seconds, five confirmed exits, one file cycle and 56 MIDI bursts. Mean cost is
142,696 cycles; the outer maximum is **439,891 cycles / 91.6440%**. All 18
inner windows / 90,000 samples are present: five >=70%, five >=80%, three >=90%,
zero over-budget samples and no report gaps. Sampled stream underruns and
console drops remain zero. The internal recording reports zero errors but
**three clips**. Functional workload assertions pass; capacity acceptance does
not. This short screen already exceeds the performance threshold and is not
claimed as a ten-minute capacity pass. The baseline confirmation follows.


The unchanged baseline (`003537`, SHA-256 `5a348d22…`) completes 90.634
seconds with the same five exits, one file cycle and 56 MIDI bursts. Mean is
143,819 cycles; peak is **441,886 cycles / 92.0596%**. Its 19 complete inner
windows / 95,000 samples likewise contain five >=70%, five >=80%, three >=90%,
zero overruns and no report gaps. Stream underruns/drops remain zero; its
960,000-frame recording has zero errors and zero clips. Thus the loaded
Song-exit capacity failure **predates the DSP table**. The candidate's small
improvement does not resolve it. The scripted workload's `result: passed`
means its functional assertions passed; both images fail the performance
acceptance threshold for this exit path. Keep HV-005d/e and overall Phase 2
capacity open. The next change needs an explicit prepared ownership handoff,
not removal of the Project lease or an unqualified single-pattern shortcut.


The same diagnostic scopes on the original `exp2` implementation
(`003842`, 91.172 seconds, eight launches, one file cycle, 19 complete peak
reports) observe `mod_exp` totals of 2,826–8,487 cycles, median 4,268, with
16–24 calls. The q31 detail screen observes median 4,015 cycles with 16–40
calls. These selected-block totals include scope/IRQ overhead and different
winning callbacks; they support attribution but do not isolate a universal
per-call speedup or separate every code-layout effect. The defensible retained
performance claim remains the 0.95–0.97% detail-OFF whole-callback mean reduction,
with no established sustained peak improvement. Control detail SHA-256:
`bdb7292cfd9fc3c5e5be5d639b9b2aead5464eebb1146c7b443b5a72adf9bd21`.

### Retained-image physical output continuity

The identified output-probe image `dd077c13…`, with the unchanged frontend,
passes a 15-second idle control and separate 90-second physical captures during
120-second loaded Pattern and Song workloads. SSL 2+ Mk II acquisition uses
48 kHz PCM32, retaining physical inputs 1/2 and excluding USB loopback channels.
The probe is on physical input 2. Each capture has exactly its requested frame
count (720,000 / 4,320,000 / 4,320,000), no ALSA errors and no clipped ADC samples.

| Capture | Minimum fine correlation | Fine windows | Suspect events / bad coarse windows |
| --- | ---: | ---: | ---: |
| Idle control | 0.849667 | 29,597 | 0 / 0 |
| Loaded Pattern | 0.837182 | 179,597 | 0 / 0 |
| Loaded Song | 0.838701 | 179,597 | 0 / 0 |

Analysis keeps the existing 0.82 threshold, compensates approximately 232 ppm
clock drift and excludes 100 ms at each edge. The initial channel-1 analysis
failed to identify the probe; analyzing input 2 of that same saved acquisition
passed, followed by the fresh idle control above. Preserve that channel-selection
failure in `probe-idle-analysis.log` and `probe-channel-note.txt`.

This is a bounded negative continuity result for the final-output test signal,
which replaces one output channel after mixing/recording. It does not validate
rendered-audio quality, rule out the analyzer's known eight-frame blind spot,
or clear the measured Song-exit capacity failure. Listening, physical MIDI/IRQ
timing and broader working-set qualification remain open.

Evidence: `logs/beads-dsp-20261013/probe-{idle-confirm,loaded,song}.{wav,json}`,
the matching `*-continuity.json` and `*-analysis.log`, and
`selected-probe{,-song}-manifest.json`. After both loaded captures passed, the
runner restored normal image `39e0a7aa…` and confirmed both boards ready with
a nonzero frontend session in `selected-normal-ready.json`.


## 2026-10-15 — Prepared Song-exit ownership handoff

### Ownership and verification scope

The foreground primes the existing Pattern exchange buffer before Song start and
refreshes it from immutable Project storage after section changes. The callback
freezes the selected slot on exit, validates the prepared slot, adopts its owned
buffer by pointer swap, then acknowledges Project release. No additional Pattern
allocation or bulk callback copy is introduced. Prepared Play/Continue and
subsequent queued edits retain same-drain ordering. A preparation miss retains
the Project loan and the unconsumed command suffix while scheduling is stopped;
rendering and releases continue. Fallback restart latency depends on foreground
service. See [the ownership contract](features/song-sequencing.md#data-and-ownership).

The source starts from `8aac891b`. Final host verification passes **1,192/1,192
Daisy tests** and **104 focused ASan/UBSan tests**, including the real Project
session/save/recall path, foreground pauses across section changes, stale prepared
slots, same-block Play/Continue, queued edits and Project retirement. An isolated
pointer-identity regression fails against the unchanged headers and passes with
the candidate; it checks actual adoption rather than inferring it from equal
Pattern contents. Normal, profile, detail, output-probe, Stage B and direct-SRAM
debug builds pass. The profiling image uses **60,472 bytes ITCM** (5,064 free),
30,664 bytes static DTCM and 21,824 bytes callback CPU D2 code; the placement check
verifies all 32 selected bodies. These are compile/host results, not physical
latency or listening acceptance.

Evidence is under `logs/song-exit-20261015/`: `image-identities.json`,
`sections.txt`, `symbols.txt`, `host-tests-final.log`, `asan-tests-final.log`,
`pointer-regression-{baseline,candidate}.log`, build logs and per-run manifests.
Identified QSPI images (480 MHz, 48 kHz, 48 frames, `-O2`, UART):

| Image | SHA-256 |
| --- | --- |
| Baseline profile (retained q31 implementation) | `9a75f0d60cafcce085527bf57199f9b71a498f14c490974638ff4ea84048690b` |
| Candidate profile | `5b6f21f56c00f66e6b0d90fee1a5a76752d536430debbc823ae3961b46db57e6` |
| Candidate detail | `35cfb63f8a5eee786c58ae19962c2c422bb970670547219511ac35fade81ca50` |
| Candidate normal | `bf98fc5fa6d04eb5ee067a62eb01ebcf9de02a4bf68247b5b36fa10974f42550` |
| Candidate output probe | `2d855319ac76e5e623673a4834d167f3ea830d3986b35cc92ad767862f1146fb` |
| Unchanged frontend | `583b806b9e9e64e3c86c60531e04d10fd462623dc452094aaa43b63fd99bda19` |

### Matched loaded exit workload

Both runs use the corrected keyboard-note fixture: eight Mono voices sharing
`/Drums/Loops/loop15_3.wav.wav`, ladder filtering, extended modulation,
pitch-follow, live lock recording/edits, MIDI expression/bursts, arp, streamed
audition, an initial 20-second internal capture, Pattern file cycles and looping
Song exit via ordinary Play every 15 seconds. This is a specific shared-PCM
workload, not distinct resident assets or physical MIDI injection. The benchmark
comment describing the old copy was updated between runs; executable workload
logic and arguments are unchanged. The measured callback excludes final libDaisy
conversion and IRQ-entry delay as described in the performance guide.

Baseline `logs/stereo-0-ladder-20261015-045501.{json,log}` completes **620.794
seconds**, 41 exits, ten file cycles and 382 MIDI bursts. Mean cost is **140,448
cycles**; peak **440,508 cycles / 91.7725%**. Its 125 complete inner windows /
625,000 callbacks contain 41 >=70%, 41 >=80%, 14 >=90%, zero overruns and longest
overrun run zero. There are no missing inner/outer reports, sampled stream
underruns or console drops. The 960,000-frame internal recording has zero errors
and zero clips. This reproduces the copy-based capacity failure on a complete
ten-minute run; functional workload assertions passing do not clear that failure.

Candidate `logs/stereo-0-ladder-20261015-050702.{json,log}` completes **620.205
seconds**, 41 exits, ten file cycles and 381 MIDI bursts. Its 124 complete inner
windows cover 620,000 callbacks; outer reports cover 621,008 callbacks. All
threshold counts (>=70%, >=80%, >=90% and overruns) are zero, with no missing
inner/outer reports, sampled stream underruns or console drops. Its 960,000-frame
internal recording also has zero errors and clips.

| Matched full-load measurement | Copy-based baseline | Prepared handoff |
| --- | ---: | ---: |
| Mean callback cycles | 140,448 (29.2600%) | 141,848 (29.5517%) |
| Peak callback cycles | 440,508 (91.7725%) | 299,905 (62.4802%) |
| Callbacks >=70% / >=80% / >=90% | 41 / 41 / 14 | 0 / 0 / 0 |
| Observed callback overruns | 0 | 0 |

The observed peak falls **31.92%** (29.2923 percentage points of the block
budget), while mean cost rises **1.00%** (1,400 cycles, 0.2917 budget points).
This supports removing the exit spike, not a general mean-throughput improvement.
The candidate clears the callback threshold for this ten-minute shared-PCM
recipe; distinct working sets, physical IRQ/MIDI timing, listening and broader
capacity acceptance remain open. Summary evidence: `summary.json` and both
manifests in the evidence directory.

### Detailed exit attribution

Separate 90-second detail runs complete five exits each, with 18 peak windows and
no missing windows. Baseline detail image
`f6e34af0dd77386737a8bc2bc7de468cfa043f48476d8c6bfd7c1c287aed3111`
records **169,694–174,433 cycles** in `song_exit` (median 170,952; one scope).
Candidate detail records **12,465–13,341 cycles** (median 13,140; two scopes for
freeze and adoption). All five exits occur in selected peak blocks in each run.
The median observed stage total falls 92.31%, consistent with moving the bulk
copy to foreground ownership. These nested elapsed scopes include scheduler
adoption and IRQ overlap; they are not pure pointer-swap instruction costs or
universal per-exit averages. Detail instrumentation does not establish capacity.

Raw captures are `logs/stereo-0-ladder-20261015-051902.{json,log}` (candidate,
90.513 seconds) and `logs/stereo-0-ladder-20261015-052212.{json,log}` (baseline,
90.555 seconds); `detail-summary.json` retains the selected-window values.

### Normal-image integration

On candidate normal image `bf98fc5f…` and the unchanged frontend, **15/15 selected
two-board HIL tests pass in 262.12 seconds**, with no skips. The new four-case
test verifies natural completion across distinct sections, explicit section-2
Stop/Play/Continue exits, immediately ordered hidden-step edits, subsequent
editing and Project replacement. Adjacent sequencer grid/Track/Solo, Pattern
file and Project file/bank suites also pass. The sole warning is the existing
Project-bank test's `record_property`/JUnit-format warning, not a device failure.

The initial HIL attempt is retained in `hil.log`: its new test incorrectly waited
for editable Steps readback during active Song playback, when `seqready=0` is
intentional. The failure left playback active and Project cleanup correctly
reported busy; that run was interrupted. The corrected test selects section 2
before Play here and always stops playback before Project teardown. Firmware
source and image identities did not change. Final evidence is `hil-final.log`,
`hil-final.xml` and `hil-final-collection.log` in the evidence directory, with
console transcript `logs/hil-20261015-052903.log`.

### Independent output continuity

Candidate probe image `2d855319…` passes the existing analyzer on verified SSL
physical input 2, with the unchanged **0.82** correlation threshold. Idle
confirmation captures 15 seconds; the loaded Song run captures **90 seconds /
4,320,000 frames** during the separate 120.971-second, seven-exit workload.
Capture reports the expected frame count, zero clipped samples on both retained physical channels
and no pending bytes. The loaded analysis has **179,597 fine windows**, minimum
correlation **0.842329**, zero coarse bad windows and **no suspect events**; idle
minimum correlation is 0.851695 across 29,597 fine windows.

This is a bounded negative result for the known post-mix probe through the
libDaisy/SAI/codec/output path. The four-frame symbols retain the documented
eight-frame blind spot; edge exclusions, independent interface clock drift and
analyzer thresholds still apply. It does not establish rendered-audio quality,
listening acceptance, physical MIDI/IRQ latency or callback capacity. Evidence:
`probe-{idle-confirm,song}.{wav,json}`, matching `*-continuity.json` and
`*-analysis.log`, `candidate-probe-song-manifest.json` and `probe-check.log` in
the evidence directory.

After the probe passed, the runner restored normal image `bf98fc5f…` and
confirmed both boards ready with a nonzero frontend session in
`candidate-normal-ready.json`. No detailed/probe image remains deployed.

## 2026-10-15 — Distinct resident working-set qualification

### Fixture and measurement scope

HV-005g extends the shared-source workload on the retained prepared-Song-handoff
QSPI profile image `5b6f21f56c00f66e6b0d90fee1a5a76752d536430debbc823ae3961b46db57e6`
(firmware source `970699db`; 480 MHz, 48 kHz, 48 frames, `-O2`, detail OFF,
UART). Frontend image remains
`583b806b9e9e64e3c86c60531e04d10fd462623dc452094aaa43b63fd99bda19`.
The benchmark extension changes host fixture preparation and evidence only.
No DSP, memory placement, channel budget or firmware implementation changes.

Each initially active Track owns a different sample identity. Startup verifies
canonical distinct paths, eight unique resident Pool IDs, matching stream
header IDs, stereo PCM16 source format and exact loop readback before timing.
All eight sources are 44.1 kHz. Together they contain **5,294,892 bytes PCM**;
the eight one-second loop regions total **1,411,200 bytes**, versus 176,400 bytes
for the earlier shared source. These are resident data/loop sizes, not a measured
cache-miss count or a claim that all PCM is simultaneously accessed each block.
Audition still streams the first drum source; the voice channel-selection policy
chooses Mono or stereo processing without replacing the resident assets.

| Initial Track | Source under card root | Frames | Loop frames |
| --- | --- | ---: | ---: |
| 1 | `Drums/Loops/loop15_3.wav.wav` | 74,887 | 44,100 |
| 2 | `Drums/Loops/loop18_2.wav.wav` | 188,384 | 44,100 |
| 3 | `Drums/Loops/loop7_1.wav.wav` | 136,946 | 44,100 |
| 4 | `21 - Vocals/8 Voice Aah Choir/8Voice AahChoir-(01).wav` | 96,513 | 44,100 |
| 5 | `21 - Vocals/16 Monks/16 Monks(01)-.wav` | 183,767 | 44,100 |
| 6 | `21 - Vocals/8 Voice Aah Choir/8Voice AahChoir-(02).wav` | 182,905 | 44,100 |
| 7 | `21 - Vocals/8 Voice Aah Choir/8Voice AahChoir-(08).wav` | 222,591 | 44,100 |
| 8 | `21 - Vocals/8 Voice Aah Choir/8Voice AahChoir-(12).wav` | 237,730 | 44,100 |

Evidence directory `logs/distinct-soak-20261015/` retains exact commands and
image hashes in manifests, `samples.json`, source inventories/format probes,
Python hook results, invalid-argument checks, memory snapshots and raw captures.
The first candidate vocal probe encountered a PCM24 source that resident import
correctly refused; it was excluded before timing. The selected fixtures pass
stereo PCM16 readback. Source files and sidecars are not saved or overwritten;
the workload creates uniquely named Pattern copies and discards its capture.

### Distinct-source loaded Song exits

`logs/stereo-0-ladder-20261015-102104.{json,log}` completes **620.045 seconds**,
41 exits, ten Pattern save/load cycles and 381 MIDI bursts. Eight Mono voices
run ladder filtering, extended modulation, pitch-follow, live lock recording,
MIDI expression, arp and streamed audition. The initial internal capture records
960,000 frames with zero errors and clips. The benchmark hash is
`631280ef254941f209b4b637ca461cad1a2bdf71c617be5dae72db9f9c0793fd`.

Mean callback cost is **143,725 cycles / 29.9427%**; peak **280,346 cycles /
58.4054%**. All 124 complete inner windows / 620,000 callbacks have zero >=70%,
>=80%, >=90% or overrun counts and longest overrun run zero. The 124 outer
windows cover 620,189 callbacks. Neither report stream has missing windows;
sampled stream underruns and console drops are zero. This clears the unchanged
callback threshold for this distinct-source recipe. It is a different PCM
workload from the shared-source A/B; its smaller peak does not demonstrate an
additional firmware optimization. Physical MIDI/IRQ timing, listening and the
foreground-stall restart-latency gate remain separate.

### Complete mixed-channel soak

`logs/stereo-0-ladder-20261015-103319.{json,log}` completes **3,665.634 seconds
(61.094 minutes)** and **61 Pattern save/load cycles**. The benchmark/image
hashes match the distinct-source Song run. Ladder filtering, extended modulation,
pitch-follow, live lock recording/edits, MIDI expression and streamed audition
remain active. The initial 20-second internal capture again records 960,000
frames with zero errors and clips. MIDI note bursts and arp are exercised by
the separate Song run; they are excluded from this steady channel-count recipe.

| Reported mix interval | Stereo voices | Mono voices | Seconds |
| --- | ---: | ---: | ---: |
| Initial | 0 | 8 | 614.900 |
| 2 | 1 | 6 | 610.038 |
| 3 | 2 | 4 | 610.089 |
| 4 | 3 | 2 | 608.753 |
| 5 | 4 | 0 | 610.954 |
| Final repeat | 0 | 8 | 610.899 |

Intervals use the benchmark's confirmed-transition timestamps, not physical
event-to-audio latency measurements. All five mixes run for nominal 610-second
holds and pass the recorded >=600-second interval check. All eight assets remain
resident throughout; only the admitted active Tracks/channel modes change.

Mean callback cost is **129,626 cycles / 27.0054%**; peak **233,375 cycles /
48.6198%**, including transitions. The 733 outer windows cover 3,666,109
callbacks; 734 complete inner windows cover **3,670,000 callbacks** with zero
>=70%, >=80%, >=90%, overruns or longest overrun run. Inner and outer windows
use independent publication boundaries, including the timed capture edges;
their counts need not match the host stopwatch exactly. Neither stream has
missing windows. Sampled stream underruns and console drops remain zero;
expected voice counts 8/7/6/5/4 and active streaming are confirmed by the harness.

Both runs have identical before/after sample-arena snapshots: **15,212,876 bytes
requested, 15,712,256 reserved, 44 objects, 46,940,160-byte largest free run and
zero allocation failures**. These figures include Project/sequencer and default
sample storage, not just the eight PCM assets. Newlib heap use/high-water/failure
counts remain zero. The 65,536-byte reserved stack's minimum untouched watermark
is 58,552 bytes for Song and 58,480 for mixed; neither watermark changes during
timed playback. This shows no observed growth/failure in these workloads, not
universal stack or full-arena admission acceptance.

`summary.json` and `fixture-verification.json` retain counts, exact mix intervals,
asset identities, matching hashes and memory snapshots. Python formatting/lint
and four invalid-argument checks pass; the actual board runs validate the new
distinct-source path. Firmware is unchanged, so prior firmware host/build checks
are not presented as newly rerun tests.

**HV-005g passes for this fixture and these two workloads.** The results extend
resident working-set coverage beyond the shared-source recipe. They do not
erase historical higher-pressure deadline findings or close the Phase 2 gate,
physical MIDI/IRQ timing, listening, independent output under this distinct
fixture, foreground-stall restart latency or RT1176 qualification.

The runner restores normal image
`bf98fc5fa6d04eb5ee067a62eb01ebcf9de02a4bf68247b5b36fa10974f42550`
after the runs and confirms both boards ready with a nonzero frontend session
(`normal-ready.json`). `exit-codes.json` records successful Song, mixed and
normal-restore commands. No profiling image remains deployed.

## 2026-10-18 — Envelope and region-fade preparation trials

The user retained **48 frames per channel at 48 kHz / 1 kHz control** and
requested separate DSP optimization screens before combining changes. These
HV-005e screens use the production engine, QSPI `-O2`, 480 MHz, profiling ON,
callback detail/output probe/hot-path logging OFF, and raw-DSP mode OFF.
The normal filter quality and sample representation are unchanged.

Baseline source is `a7d7e53c`; unchanged frontend image is
`583b806b9e9e64e3c86c60531e04d10fd462623dc452094aaa43b63fd99bda19`.
`scripts/bench_stereo_channels.py` has SHA-256
`631280ef254941f209b4b637ca461cad1a2bdf71c617be5dae72db9f9c0793fd`.
Each application was checked by SWD QSPI readback before timing. Evidence,
ELFs/binaries, candidate source snapshots/patches, section sizes, build/test
logs and `comparison.json` are under `logs/dsp-prep-20261018/` (ignored bench
artifacts); the table identifies the original serial/JSON captures.

The identical command recipe requests 180 seconds, eight Mono voices sharing
`/Drums/Loops/loop15_3.wav.wav`, ladder filtering, 20 ms region fade-in/out,
extended modulation, pitch-follow LFOs, live lock recording, MIDI expression
and note bursts, arp, internal recording and Pattern launches every ten seconds.
Each production voice has one oscillator, three envelopes, two sine LFOs and
eight modulation routes. Four locks per enabled step, live filter edits, looped
SD audition and Pattern save/load every 60 seconds remain active. This is the
current production workload, not the separate held 16-oscillator raw fixture.

Every run completes 17 launches, 84–86 MIDI bursts and two or three file cycles.
The host-timed loop may finish an in-flight file cycle beyond 180 seconds; it is
the same activity recipe, not a cycle-identical external event schedule. Each
initial internal capture contains 960,000 frames with zero errors/clips.

| Trial | Seconds | Average cycles | Average budget | Maximum cycles | Peak budget | Capture stem (`logs/`) |
| --- | ---: | ---: | ---: | ---: | ---: | --- |
| baseline | 185.452 | 154,212 | 32.1275% | 317,561 | 66.1585% | `stereo-0-ladder-20261018-042459` |
| envelope | 185.440 | 153,733 | 32.0277% | 289,425 | 60.2969% | `stereo-0-ladder-20261018-043017` |
| fade | 180.292 | 153,063 | 31.8881% | 313,083 | 65.2256% | `stereo-0-ladder-20261018-043530` |
| baseline-repeat | 180.157 | 154,259 | 32.1373% | 312,099 | 65.0206% | `stereo-0-ladder-20261018-044344` |
| envelope-repeat | 180.340 | 153,834 | 32.0487% | 288,975 | 60.2031% | `stereo-0-ladder-20261018-045238` |

All **183 complete inner windows / 915,000 callbacks** have zero >=70%, >=80%,
>=90% and deadline-overrun counts, zero consecutive overruns, and no missing
inner windows. Outer reports also have no gaps. Sampled stream underruns and
console drops remain zero. These counters cover the instrumented callback;
they do **not** independently qualify DMA-service deadlines or physical output
continuity. No per-callback P99 is inferred from averages or window maxima.

### Candidates and disposition

- **Retain envelope-rate reuse only.** Each `Envelope` owns its previous A/D/R
  times and uses its normalized sustain as the remaining cache key. Unchanged
  effective settings reuse the existing rates; changed settings use the exact
  original arithmetic. `Init` and choke's `SetReleaseTime` invalidate the cache,
  so sample-rate changes and reused choked voices restore the correct rates.
  Stage/level evolution, sample/block advancement, live-update release guards
  and event offsets are unchanged. Profile image SHA-256 is
  `ad9e165fcfef3982b9d57d47c7c745ce79807308bdd83a05640c9d91b44d4046`.
- **Do not retain region-fade preparation.** This isolated trial stored a
  `RegionFade` per admitted source after region/crossfade normalization, replacing
  repeated slice preparation with an owned reference. It saved roughly
  0.24 percentage point of mean callback budget, but its 65.2256% peak did not
  convincingly improve on the repeated baseline's 65.0206–66.1585%. The
  production renderer remains unchanged. Trial image SHA-256 is
  `6e2c877182528335804ccc1039d0a99c3cbd23dd1482187972617ed87ab2fd1a`.

Both baseline runs use image
`5b6f21f56c00f66e6b0d90fee1a5a76752d536430debbc823ae3961b46db57e6`.
Envelope peaks repeat at **60.2031–60.2969%**, versus **65.0206–66.1585%** for
baseline; mean savings are only about **0.08–0.11 percentage point**. Retention
is based on the repeated lower observed peak, not a large average-throughput
claim. These short screens do not establish a worst-case upper bound.

| Isolated trial | DTCM delta | ITCM code delta | Callback D2 code delta |
| --- | ---: | ---: | ---: |
| Envelope | +400 B | +536 B | +96 B |
| Fade | +192 B | -368 B | +480 B |

Both trials also shift linked placement. The measured image differences cannot
be attributed entirely to removed divisions. Memory remains within the linked
limits; the added state is CPU-owned and introduces no DMA handoff.

### Verification and remaining gates

The original and retained-envelope trees each pass **1,201 Daisy host tests**.
Focused envelope/voice-manager suites pass 112 tests for both trials; the fade
suite passes 13. Address/undefined-behavior sanitizer runs pass the focused
suites, including the final expanded renderer cases. The added regressions
compare repeated/changed ADSR settings through sample/block stages, choke reuse
and sample-rate changes. The frozen renderer comparison covers no/ordinary/
overlong fades, reuse and active crossfade clamping; the old 190-frame loop had
silently disabled crossfades, so it now alternates short and >256-frame loops.
A focused read-only DSP review found no blocking correctness defect.

The intermediate baseline repeat was delayed by DFU erase-exchange failures;
CPU fault registers were clear and a recovered transfer passed exact SWD
readback. Initial physical-output verification also exposed missing `arecord`
in the container; the documented host ALSA recorder performs those captures,
while builds, tests and board control remain in the devcontainer. These were
between-run tooling failures, not callback timing or stream failures.

The retained normal build has profiling/raw DSP/detail/output probe/hot-path
logging OFF and SHA-256
`d948f9fc0d58d1795c2c27233ce094033ea0f7fab30957ca52d5f9acf4aacc1a`.
It was deployed and verified at **2026-10-18 04:59:52 UTC**: memory-mapped QSPI
readback matches byte for byte, both consoles respond, UART Pool readback and
the default `Init_Saw` Track are correct, and note release returns to zero
voices. The five-second SSL capture contains all 240,000 stereo frames,
zero clips and non-silent output (RMS -34.78/-32.33 dBFS). `restoration.json`
and the matching `restored-note-*` sidecars retain the verification. This is
a boot/output smoke check, not a continuity or listening qualification. The
normal image is active; no profiling or raw-benchmark image remains deployed.

Keep HV-005e open for the complete mixed-channel one-hour workload, independent
output continuity on the retained bundle, physical timing/listening and RT1176
qualification. Preserve historical higher-pressure findings; these selected
screens do not close Phase 2 capacity. Filter tuning above 12 kHz, saturation
LUTs, DOC32 conversion and silent-source/FPU denormal timing remain separate
experiments. No combined envelope-plus-fade image was retained or measured.

## 2026-10-18 — Ladder cutoff-cache and saturation-LUT trials

### Scope and independent candidates

Continue from the retained envelope-rate optimization (`728e4d42`), at
**48 frames / 48 kHz / 1 kHz control**, using the same QSPI `-O2` production
profiling recipe as the preceding preparation trials. Eight Mono channels run
ladder filters, extended modulation, pitch-follow, live locks, MIDI expression
and bursts, arp, streaming, Pattern launches/save/load, and a 20-second internal
recording. Each screen requests 180 seconds; file work may finish afterward.
These are selected production screens, not the raw 16-oscillator fixture or the
complete one-hour mixed-channel acceptance workload.

Two changes were built and tested independently against the envelope baseline:

- **Cutoff cache:** retain each ladder's last clamped cutoff, reuse its pole
  coefficients when unchanged, invalidate at Init and copy the key with stereo
  tuning. The math and histories stay unchanged; no resonance caching or SVF
  change is included. Adds 64 B DTCM and 24 B ITCM to the profiling image.
- **Saturation LUT:** replace only the ladder's rational soft clip with a
  512-interval positive-half q31 table and CMSIS interpolation, restoring sign.
  A 2,052-byte CPU-only D2 object is filled with the existing rational curve
  during explicit modulation-table startup, then remains immutable. This is
  not a tanh replacement, a sample-storage conversion, or an oversampling
  change. It adds 408 B ITCM and 2,048 B linked D2 background storage after
  alignment. The q31 helper stays in QSPI at `0x9008d760`, called through an
  ITCM veneer; float/fixed conversions and table loads remain in the sample path.

The generic CMSIS float interpolator was inspected rather than substituted:
its vendored implementation and existing linked float-table experiment execute
two float divides, versus one in the original rational clip. The SVF saturator
is already a division-free cubic. The compiler also already eliminates the
ladder's redundant intermediate loop-reciprocal calculation; combining setters
alone would not remove that division again.

### Measurements and disposition

| Trial | Actual seconds | Mean cycles | Mean budget | Peak cycles | Peak budget |
| --- | ---: | ---: | ---: | ---: | ---: |
| baseline | 185.341 | 153,775 | 32.0365% | 288,665 | 60.1385% |
| cache | 180.092 | 154,811 | 32.2523% | 288,910 | 60.1896% |
| lut | 185.172 | 177,217 | 36.9202% | 338,774 | 70.5779% |

**Neither candidate is retained.** The cutoff cache adds state without improving
this workload's observed peak; its mean rises 0.216 percentage point. The LUT
raises the mean by 4.884 points and the observed peak by 10.439 points. No
combined cache-plus-LUT image was measured. This rejects these specific
implementations/placements, not every possible filter table.

Across 110 complete inner windows / 550,000 callbacks, there are zero deadline
or consecutive overruns, zero >=80% or >=90% callbacks, and no missing inner or
outer windows. The LUT has one >=70% callback; the other images have none.
Sampled streaming underruns and dropped events remain zero. Each run records
960,000 internal frames with zero capture errors/clips and completes 17 Pattern
launches, 85 MIDI bursts and two or three file cycles. These counters do not
independently measure missed DMA service or physical output continuity.

| Image | SHA-256 | Capture suffix (UTC) |
| --- | --- | --- |
| baseline | `ad9e165fcfef3982b9d57d47c7c745ce79807308bdd83a05640c9d91b44d4046` | `121903` |
| cache | `202c481a012a9594bb9ec6fbd565b24e873c8c51bc702c2a9844db46f6963f11` | `122435` |
| lut | `a7c7db43e8fdda7f7c15cb06b9b419297398f49222a9b2dd018f60de7b968784` | `122942` |

All images were verified by memory-mapped QSPI SWD readback before testing.
Evidence lives in `logs/filter-lut-20261018/`: `comparison.json`, per-trial runner
logs, image/section/symbol/disassembly files, and frozen rejected headers/tests.
The linked layout changes too; these screens do not isolate instruction cost
from placement effects. Workload settings match, but host-driven event timing
and completed file-cycle counts are not identical. Short maxima are observations,
not upper bounds or a capacity guarantee.

### Numerical and ownership checks

The cutoff-cache trial passes the full Daisy host suite (1,202 tests at that
point), followed by focused ASan/UBSan ladder and wrapper suites including
the additional copied-key regression
and a 5 kHz key immediately before reinitialization at another sample rate.
Exact comparisons force coefficient recomputation without advancing histories.
A read-only DSP review found no cache initialization/copy/ownership blocker.

The LUT's standalone ASan/UBSan comparison also instruments the actual CMSIS
q31 kernel. Against a frozen original ladder, the three-million-point clip
sweep observes maximum absolute error **3.2783e-6** and RMS **1.3193e-6**,
with odd symmetry and bounded output. Both implementations show float rounding
reversals: the LUT has 86, at most `5.96e-8`; this is not a strict monotonicity
proof. NaN/infinity handling precedes integer conversion; signed zero and
adjacent-float endpoint checks pass.

Across six modes, six cutoffs, five resonances and three drive settings,
25.92 million filter samples remain finite/bounded; another 2.88 million
samples sweep cutoff at maximum resonance and drive. Those checks do **not**
establish feedback equivalence. At resonance 1.0, the LUT's second-second peak
is approximately 2.18%, 2.84% and 3.38% lower at 6, 12 and 20 kHz respectively.
Its first segment has slightly less than unit slope, and inputs below roughly
`5.59e-9` quantize to zero. Crossing counts in almost-vanished tails are not
ordinary pitch-error measurements. Aggregate waveform RMS and printed
self-oscillation diagnostics have no per-case quality acceptance bound; these
host `-O1` sanitizer checks do not replace target/listening qualification.

The unchanged normal image (`d948f9fc0d58d1795c2c27233ce094033ea0f7fab30957ca52d5f9acf4aacc1a`)
is restored with profiling/raw/detail/output-probe/hot-path logging OFF. At
**2026-10-18T12:35:31.726813+00:00**, exact SWD readback, boot, both consoles,
UART Pool/Init_Saw readback, note release and the physical SSL capture pass.
The five-second capture contains all 240,000 stereo frames, zero clips and
non-silent output. `restoration.json` and `restored-note-*` sidecars hold the
results. No experimental code or benchmark image remains active. This is an
output smoke check, not a continuity or listening qualification.

Keep HV-005e open for mixed-channel one-hour soak, independent physical output
continuity, timing/listening and RT1176 qualification. High-cutoff tuning above
12 kHz, DOC32 conversion and silent-source/FPU-denormal behavior remain separate
experiments. Preserve historical higher-pressure findings and all Phase 2 gates.

## Daisy audit fixes on hardware — 2026-11-27

`scripts/bench_envelope_ab.py` on two QSPI profiling images (profiling on,
detail off), flashed in turn. "Before" is HEAD (676a6505) with
`envelope.hpp` from 4fd5a159, the float envelope level and no sustain slew.
"After" is HEAD: double level plus the 5 ms sustain slew. Both images carry
the `HardStop` envelope resets and first-press live-note admission, so
those two are measured after-only. Track 1 plays a resident ROM Sample;
phases are 15 s idle, 30 s holding 24 notes (8 voices sounded), 30 s of
16-note on/off bursts every 0.5 s, and 20 rebinds of Track 1 with 16 notes
sounding. Cycles per 5000-callback window; the budget is 480,000.

| Phase | Before worst | After worst | Before mean avg | After mean avg |
|---|---:|---:|---:|---:|
| Idle | 20,271 (4.2%) | 21,920 (4.6%) | 9,705 | 9,702 |
| Held notes | 110,978 (23.1%) | 108,888 (22.7%) | 80,850 | 75,587 |
| 16-note bursts | 113,940 (23.7%) | 112,760 (23.5%) | 55,432 | 53,873 |
| Rebind, 16 sounding | 110,364 (23.0%) | 110,688 (23.1%) | 31,003 | 35,308 |

The double envelope level costs nothing measurable: peaks agree within 2%,
and the held-note average is lower after, inside window-to-window noise. The
rebind average differs only through how much of each window was rebinding.
Rebinds with 16 voices sounding peak no higher than held notes, so the
`HardStop` resets and the admission change add no visible peak.

The profiling images differ by ITCM +544 B (62,448 → 62,992) and DTCM
+936 B (33,592 → 34,528); SRAM is unchanged.

Inter-MCU link over each run: about 1,600 frames each way, with `sync`,
`crc`, `seqdrop` and `resync` all 0 on both the Daisy (UARTSTATS) and
the ESP32 (LINK). Under this load the stall flush never fired. No underruns.

## Link CRC and modulation divides — 2026-12-05

`scripts/bench_envelope_ab.py --label crc-table` on a QSPI profiling image
(profiling on, detail off) at HEAD of the change that adds the table CRC and
single CRC check, after 8fe55884 (modulation-matrix reciprocals). Same
phases as the 2026-11-27 run above; after-only, compared with that run's
"After" column. Budget 480,000 cycles.

| Phase | 2026-11-27 worst | This run worst | 2026-11-27 mean | This run mean |
|---|---:|---:|---:|---:|
| Idle | 21,920 (4.6%) | 19,692 (4.1%) | 9,702 | 8,936 |
| Held notes | 108,888 (22.7%) | 106,174 (22.1%) | 75,587 | 76,720 |
| 16-note bursts | 112,760 (23.5%) | 109,582 (22.8%) | 53,873 | 51,950 |
| Rebind, 16 sounding | 110,688 (23.1%) | 107,829 (22.5%) | 35,308 | 34,372 |

Peaks are 2–3% lower and means move either way, inside the window-to-window
noise the earlier run noted. This workload plays a ROM Sample on one Track
with few modulation routes, so it barely exercises `EvaluateModMatrix`; the
reciprocal change is not separately resolved here. No underruns. The bench
drives notes through the Daisy console, so no ESP32→Daisy frames crossed
during it (Daisy UARTSTATS delta all 0; ESP32 received 3,213, crc/sync 0).
A separate UI-navigation check sent 44 ESP32→Daisy frames: 44 received,
crc/sync/seqdrop 0; `tests/hil/test_arpeggiator.py` passes.

Profiling image ITCM 63,632 B (97.09%), DTCM 34,528 B; normal image ITCM
63,224 B, QSPI 603,840 B.

## Modulation-matrix reciprocals A/B — 2026-12-05

Matched A/B of 8fe55884 under heavy modulation. Both QSPI profiling images
(profiling on, detail off) build 6907826a; image A reverts only
`mod_matrix.hpp` to its pre-8fe55884 divides (10 more `vdiv.f32` in the
ELF, ITCM 16 B smaller). A: `aa8f2cc1c72bd1cccbfbd1ac22d8f4e3cd06e1c2a294f04fc6a31fd511cb63f7`;
B: `516c37e66d426001b482aa3449b756e95e4a0e99676dc96b9e9863865d527f95`.
Run order A, B, A, B, each:

```sh
/usr/bin/python3 scripts/bench_stereo_channels.py --stereo 0 --topology ladder \
  --extended-modulation --seconds 180 --image <bin> --commit 6907826a-<A|B>
```

Eight Mono voices, eight routes per Instrument (extended destinations: LFO
rates and oscillator pitch), two 20 Hz LFOs, full-drive 24 dB ladder,
sequencer with locks, looped SD audition. Means over 34–35 windows of 5,000
callbacks, skipping the first two setup windows:

| Run | Image | `voice_modulation` avg | its worst max | Callback avg | Callback worst max |
|---|---|---:|---:|---:|---:|
| 1 | A | 18,175 | 29,635 | 143,904 | 226,586 |
| 2 | B | 17,084 | 28,105 | 142,835 | 216,902 |
| 3 | A | 18,117 | 28,868 | 143,848 | 216,750 |
| 4 | B | 17,080 | 28,626 | 142,887 | 215,419 |

The reciprocals save about 1,060 cycles per callback (5.9% of the
modulation stage, 0.22% of the 480,000-cycle budget), consistently across
runs: A-to-A spread 58 cycles, B-to-B 4. Peaks are within noise. No
underruns in any run. 180 s runs are below `callback_performance.py`'s 600 s
capacity gate; this is a stage comparison, not a capacity qualification.
Captures: `logs/stereo-0-ladder-20261205-{130723,131350,131838,132325}.{log,json}`.

## Callback QSPI calls and render-loop restrict A/B — 2026-12-05

Two roadmap callback items (§ Link and callback efficiency audit) tried as a
cumulative three-image A/B on 30943a68. Both regressed and were reverted;
nothing from this entry is in the tree.

- **base**: 30943a68 unchanged.
- **item2** (QSPI per-block calls): `Profiling::GetCycles` inlined in
  `profiler.h`; `VoicePreview::BeginBlock` placed by an `.itcm_text` selector
  in `wavex_itcm_sections.ld`; the callback silence fill rewritten as a loop
  with an empty `asm volatile` memory clobber so it cannot become `memset`.
- **item3** (item2 plus the render loop): `RenderAdd` takes
  `float* __restrict` mix pointers, keeps the block peak in a local, and starts
  the per-sample loop at `start_offset` instead of testing it per sample.

| Image | SHA-256 (bin) | ITCM | Selected veneers |
|---|---|---:|---:|
| base | `c34604810ee8da2bf3721c0245aec16d5e886906487ccb8fb4939e5e9434400e` | 63,632 B | 4 |
| item2 | `fd83470f7c703ebc7594c3ea97573f133b5569bfcd6edace5456dbf6ce0adc94` | 63,616 B | 3 |
| item3 | `18cba9e2219830025697a4e0236d43632b4507f57ef79eeae273633228626887` | 63,568 B | 3 |

"Selected veneers" counts `GetCycles`, `BeginBlock` and `__memset` veneers in
the ELF. Profiling images (`-DWAVEX_PROFILING_ENABLED=ON
-DWAVEX_BUILD_DEBUG=ON`), flashed by DFU. Rounds ran base, item2, item3,
base, item2, item3; each round ran `bench_stereo_channels.py --stereo 0
--topology ladder --extended-modulation --seconds 180` then
`bench_envelope_ab.py`.

Stereo bench (8 Mono voices × 8 modulation routes, ladder, looped SD
audition; means over 34–35 windows of 5,000 callbacks, first two skipped):

| Run | Image | `voice_modulation` avg | `voice_render` avg | Callback avg | Callback worst max |
|---|---|---:|---:|---:|---:|
| 1 | base | 17,497 | 110,721 | 142,866 | 217,160 |
| 2 | item2 | 17,628 | 110,732 | 144,015 | 218,347 |
| 3 | item3 | 17,988 | 118,283 | 152,422 | 225,610 |
| 4 | base | 17,439 | 110,716 | 142,744 | 218,380 |
| 5 | item2 | 17,600 | 110,729 | 143,992 | 218,454 |
| 6 | item3 | 17,994 | 118,282 | 152,464 | 228,987 |

Envelope bench (ROM sample, no streaming; callback cycles):

| Run | Image | Idle mean | Held 24 mean / worst | Bursts mean / worst | Rebind mean / worst |
|---|---|---:|---:|---:|---:|
| 1 | base | 9,772 | 72,520 / 108,352 | 52,616 / 114,149 | 30,330 / 110,248 |
| 2 | item2 | 10,232 | 76,859 / 107,032 | 52,627 / 114,786 | 35,803 / 108,474 |
| 3 | item3 | 10,906 | 84,511 / 115,042 | 57,766 / 122,611 | 38,998 / 115,864 |
| 4 | base | 8,962 | 76,394 / 106,852 | 51,521 / 115,297 | 34,707 / 111,828 |
| 5 | item2 | 10,216 | 77,317 / 108,599 | 58,041 / 115,187 | 35,825 / 107,793 |
| 6 | item3 | 14,681 | 83,327 / 114,852 | 58,443 / 119,984 | 38,907 / 115,196 |

- **item2** is worse, not better: callback avg +1,200 cycles over base in
  both rounds (render unchanged), idle mean +800 (≈+8%). Removing the veneers
  did not pay; the likely cost is ITCM/D2 layout shifting other hot code, but
  this was not isolated.
- **item3** adds +7,560 cycles to `voice_render` (+6.8%) and +8,440 to the
  callback over item2, repeatably (run-to-run spread under 50 cycles), and
  about +7,000 to every envelope-bench worst max. Static disassembly of
  `RenderAdd` showed fewer stack spills (199 vs 240) with a similar
  instruction mix; the unverified suspect is the block-peak local, now a
  loop-carried compare/select every sample instead of a conditional store.
- Idle worst max outliers (149,694; 154,296; 218,306) appear in base and
  item3 rounds alike, so they are not attributable to either change.
- No underruns, dropped blocks or link errors in any run; `test-daisy` passed
  1,299/1,299 with item3 applied.

Not re-tried: each sub-change of item2 alone (inline `GetCycles` only), and
`__restrict` without the block-peak local. Captures:
`logs/stereo-0-ladder-20261205-{172639,173330,174018,174711,175405,180058}.{log,json}`,
envelope output in `logs/ab/R{1..6}_env.out`.

## Isolated variants, I-cache layout, DTCM tables and transport placement — 2026-12-05

Follow-up to the previous entry. Profiling images (`-DWAVEX_PROFILING_ENABLED=ON
-DWAVEX_BUILD_DEBUG=ON`) flashed by DFU. Each round ran
`bench_stereo_channels.py --stereo 0 --topology ladder --extended-modulation
--seconds 180` (eight Mono voices × eight routes, ladder, looped SD audition;
means over 34–35 windows of 5,000 callbacks, first two skipped) and
`bench_envelope_ab.py`; the transport A/B also ran
`bench_transport_start.py`. `scripts/elf_layout_diff.py` gives the layout
column.

### Isolated variants (base 30943a68; stopped after five of eight runs)

| Image | SHA-256 (bin) |
|---|---|
| base | `c34604810ee8da2bf3721c0245aec16d5e886906487ccb8fb4939e5e9434400e` |
| A: inline `GetCycles` only | `34eac76257183c86d4830392d028244b003a7607249ee2a42ff86f2d47bd3475` |
| B: `__restrict` mix pointers only | `429fb59a5662dbc51e0bc635e1d28149da7b9fd6c40d03df7f5b330615fd8032` |
| C: B + local peak, still conditional | `0723f3c95fc2f38aa81a9a97b606e5b9952f1ed87d7007faa9619c60650efc3f` |

| Run | Image | QSPI/D2 layout vs base | `voice_render` | `voice_events` | Callback avg |
|---|---|---|---:|---:|---:|
| 1 | base | — | 110,708 | 2,812 | 142,691 |
| 2 | A | QSPI +24/+32 B | 110,711 | 3,623 | 142,843 |
| 3 | B | identical | 109,941 | 2,819 | 141,949 |
| 4 | C | QSPI −64 B | 110,961 | 3,156 | 143,774 |
| 5 | base | — | 110,712 | 2,866 | 142,844 |

- `__restrict` alone changes `RenderAdd` by two reordered load/store pairs:
  the per-sample reloads come from the `*peak` store, not the output
  buffers. B is the only image whose cached layout is identical to base, and
  its `voice_render` is 770 cycles lower against a base spread of ±5. One
  run; confirm before adopting.
- The previous entry's item 3 cost is therefore not `__restrict`: C (local
  peak, conditional update) adds only ~250 to `voice_render`, so the
  unconditional per-sample max or the `start_offset` loop start carries it.

### I-cache layout sensitivity

ITCM and DTCM are uncached; QSPI and cacheable D2 code share the 16 KiB
I-cache (32-byte lines) with the main loop's SD, FatFS and link code. The
callback still reaches about 40 QSPI functions through veneers (profiler,
`arm_sin_f32`, `exp2f`, `arm_linear_interp_q31`, `__aeabi_ul2d`, `llround`,
`sqrtf`, `VoicePreview::BeginBlock`, `memcpy`/`memset` and others).
`voice_events` (base 2,812–2,866) tracked QSPI layout, not code: identical
layout (B) 2,819; +32 B (DTCM tables) 3,180–3,189; −64 B (C) 3,156;
+24/+32 B (A) 3,623. The ITCM hot code (`RenderAdd` at 0x3b60, the callback)
kept its address in every image. Deltas below about 1,000 cycles between
images whose cached layout moved are not attributable to the change under
test. Even a cold edit moves hot code: the DTCM table copy grew `InitItcm`
(QSPI startup code) by a few bytes and shifted the 885 QSPI functions after
it by one cache line.

### Lookup tables to DTCM (`a572d8c2…`, tables only)

`sinTable_f32` and `__exp2f_data` (2,384 B) move from `.itcm_text` to a new
`.wavex_dtcm_rodata` section (DTCM at 0x20000000, ahead of `.dtcmram_bss`),
copied by `InitItcm`. Image SHA-256
`a572d8c2a272b00701547bb2fb555ce101aa8552a2d8da3f287a4df9c05be34a`.

| Run | Image | `voice_modulation` | `voice_events` | Callback avg | Callback worst max |
|---|---|---:|---:|---:|---:|
| 1 | base | 17,454 | 2,821 | 142,732 | 217,568 |
| 2 | dtcm | 17,325 | 3,180 | 142,942 | 217,792 |
| 3 | base | 17,455 | 2,821 | 142,729 | 217,616 |
| 4 | dtcm | 17,360 | 3,189 | 142,975 | 217,607 |

Modulation (the table reader) is ~110 cycles lower; the +360 in
`voice_events` is the one-line QSPI shift above. Envelope-bench phases are
within noise. Profiling ITCM 63,632 → 61,248 B.

### Transport functions to D2 (`65171a5f…`, on top of the tables)

`ApplyTransport` (1,156 B) and `Scheduler::Start` (388 B) move to cacheable
D2 SRAM through `WAVEX_CALLBACK_SRAM_CODE_NAMED`, placed last in
`.wavex_callback_text`. A first build placed them first and shifted all 36
existing D2 functions by 1,552 B; placed last, the cached layout is
identical to the dtcm image (only `SequencerVoiceMap::Select`, in ITCM,
changes 8-byte fetch alignment). Image SHA-256
`65171a5fadeee58c8a7a8e5ef126777b73b1f266be6d1843ec570247d43cd9ec`.

| Run | Image | Callback avg | `voice_events` | Play/stop worst max | Idle worst max |
|---|---|---:|---:|---:|---:|
| 1 | dtcm | 143,017 | 3,187 | 221,164 | 22,289 |
| 2 | transport | 142,703 | 3,217 | 222,388 | 23,896 |
| 3 | dtcm | 143,010 | 3,187 | 221,532 | 23,332 |
| 4 | transport | 142,697 | 3,209 | 223,784 | 22,944 |

`bench_transport_start.py`: 193 play/stop cycles in 40 s, eight Tracks
triggering on step 0; the play/stop worst block includes those note-ons.
The move costs about 1,700 cycles on the worst transport block (0.35% of
budget) and the steady-state callback average is ~310 lower. Run 4's stereo
worst max (229,980) is a single window; its median max is 216,136. Profiling
ITCM 61,248 → 59,704 B; normal image 63,144 → 59,296 B. `test-daisy` passed
1,299/1,299. Two DFU erase failures (`ERASE_PAGE get_status`) voided an
earlier attempt at this A/B; the runner now retries the flash and skips
rounds that do not boot.

Captures: `logs/stereo-0-ladder-20261205-{200637,201323,202006,202651,203335,
204448,205133,205826,210514,212730,213538,214344,215149}.{log,json}`; the
envelope and transport outputs are in `logs/ab2/`.

## BeginBlock idle test, QSPI alignment and modulation math in ITCM — 2026-12-06

Same benches and image settings as the previous entry. Base is 778f41d6
(`head`). `elf_layout_diff.py` checked every pair.

| Image | SHA-256 (bin) | ITCM (profiling) |
|---|---|---:|
| head | `65171a5fadeee58c8a7a8e5ef126777b73b1f266be6d1843ec570247d43cd9ec` | 59,704 |
| + `.text` ALIGN(8192) | `a5fc7921ca1387faa58e44a9601f97dd70530b0d5c0756bf23a56cfec31fdcde` | 59,704 |
| + BeginBlock idle test (c76bed41) | `474030695e55aeb0b2aaf2d8f5be2c9c4a296ae91976072e9a27bff3f4af91ca` | 59,752 |
| + math in ITCM | `28dab297cbae71c866c738e0c2809d1b45a1184b9a9443aba65c0eb769513888` | 60,168 |

### BeginBlock and alignment (run order head, aligned, bb, head, aligned, bb)

| Image | Callback avg | `voice_modulation` | `voice_events` | Callback worst max |
|---|---:|---:|---:|---:|
| head | 142,668 / 142,672 | 17,187 / 17,191 | 3,204 / 3,207 | 219,128 / 218,704 |
| aligned | 143,362 / 143,344 | 17,460 / 17,447 | 3,072 / 3,044 | 219,500 / 222,606 |
| aligned + bb | 142,787 / 142,820 | 17,429 / 17,449 | 2,560 / 2,539 | 219,496 / 219,349 |

- The BeginBlock image adds 48 B of ITCM. Unaligned, that shifted all
  2,014 QSPI functions by 64 B; aligned, its cached layout is identical to
  the aligned image, so its −550 callback average and −510 `voice_events`
  are the code change. Pairs agree within 35 cycles.
- Alignment moves `.text` from 0x900550c0 to 0x90056000 (+3,904 B), a
  different fixed cache mapping that costs about +680 on its own.
- `sqrtf` was not touched: the callback already uses `vsqrt.f32` inline
  and calls the library only for negative input (errno).

### Math to ITCM (run order bb, math, bb, math)

`exp2f` (libm `sf_exp2.o`), `arm_linear_interp_q31` and `arm_sin_f32`
(+416 B). Their callers (EvaluateModMatrix, ApplyParamLocks,
PublishLayerLive, the LFOs, `AudioEngine::Init`) all run after
`InitItcm`. QSPI functions after them shift by −192 to −400 B; unavoidable
when code leaves QSPI.

| Run | Image | `voice_modulation` | `voice_events` | Callback avg | Worst max | Max median |
|---|---|---:|---:|---:|---:|---:|
| 1 | bb | 17,440 | 2,529 | 142,787 | 219,468 | 215,080 |
| 2 | math | 16,938 | 2,388 | 141,789 | 214,228 | 211,752 |
| 3 | bb | 17,443 | 2,571 | 142,838 | 217,860 | 214,660 |
| 4 | math | 16,844 | 2,456 | 141,742 | 213,464 | 211,252 |

Modulation −550 (−3.2%), callback average −1,050, worst max about −4,800,
max median −3,400. Envelope bench worst blocks: held notes 106,460 /
108,464 → 103,032 / 103,892; rebind 107,564 / 108,016 → 104,740 / 104,776.
The 2026-09 placement trial that kept this code in QSPI predates eight
routes per voice. Four DFU attempts failed and were retried; every round
booted.

Captures: `logs/stereo-0-ladder-20261205-{230011,230708,231358,232105,
232808,233509,234254,234958,235756}` and `-20261206-000510`; envelope
output in `logs/ab2/{bb,math}-R*_env.out`.

## Render-loop `__restrict` confirmed — 2026-12-06

Variant B of the 2026-12-05 entry (mix pointers `__restrict` only; no
peak or loop-start change) on 1f4faa84. `elf_layout_diff.py`: cached code
layout identical, ITCM fetch alignment kept. Run order head, restrict,
head (round 4 lost to a DFU erase failure):

| Run | Image | `voice_render` | `voice_modulation` | Callback avg | Worst max |
|---|---|---:|---:|---:|---:|
| 1 | head | 110,704 | 16,848 | 141,795 | 215,424 |
| 2 | restrict | 109,936 | 16,836 | 140,939 | 213,092 |
| 3 | head | 110,713 | 16,946 | 141,833 | 215,707 |

−770 in `voice_render`, matching the 2026-12-05 single run (−771), and
about −875 on the callback. Captures:
`logs/stereo-0-ladder-20261206-{221534,222233,222930}`.

## SD, voice-map and deadline commits A/B — 2026-12-10

Matched profiling images (`-DWAVEX_PROFILING_ENABLED=ON
-DWAVEX_BUILD_DEBUG=ON`) flashed by DFU:
- **base**: c8735e63, `build-profile-restrict`, SHA-256
  `50490d6af3b6b568701ffec7081203418da62bdcd002f81afc567d3f2cdb0439`. It was
  built from the uncommitted variant that became c8735e63; the commit's
  firmware diff is that variant alone.
- **HEAD**: 611efd74, SHA-256
  `8150725ac52006d9152f7cf6d6244bd21c281be78c4e4641151ee0045083a803`. It
  adds 1599480b (SD alignment bounce), 0c7b176b (stream phase placement),
  520e224a (round-robin layout revision), 3c469a70 (VMAPCOST) and 611efd74
  (DEADLINE wrapper).

Each round ran `scripts/bench_ab_rounds.sh` (8 Mono × 8 routes, ladder,
looped SD audition, 180 s, then the envelope bench), in the order base,
HEAD, base, HEAD. Bench values are means over 34 windows, skipping the
first two.

| Run | Image | `voice_render` | `voice_modulation` | `voice_events` | Callback avg | Worst max | Envelope idle mean |
|---|---|---:|---:|---:|---:|---:|---:|
| 1 | base | 109,931 | 16,837 | 2,394 | 141,462 | 213,957 | 7,985 |
| 2 | HEAD | 109,934 | 16,609 | 3,671 | 141,638 | 215,106 | 9,091 |
| 3 | base | 109,935 | 16,836 | 2,394 | 141,461 | 214,782 | 7,969 |
| 4 | HEAD | 109,932 | 16,606 | 3,670 | 141,609 | 214,838 | 9,122 |

Envelope 24-held-note mean (window 50): base 78,868 / 78,875, HEAD
79,574 / 79,536.

- **`voice_events` +1,277 cycles and idle +1,130 on HEAD, repeatably.**
  `voice_events` covers only the note-queue drain and the control
  publishes, and none of these commits changes that code, so this is a
  layout effect.
  - Data: the stream slots and prebuffer grew by a line each, moving every
    later AXI `.bss` object 160–192 B (for example
    `s_track_live_updates` 0x240644c8 → 0x24064568), which changes D-cache
    sets.
  - Code: `elf_layout_diff.py` reports D2 callback code +64 B with 34
    functions moved, and ITCM fetch alignment changed for 11 functions:
    `Callback` −20 B, `drain_sequencer` −16 B, `Select` −6 B.
  - Neither cause was isolated.
- `voice_modulation` −230 and `voice_render` unchanged. Net callback avg
  +160 (+0.03% of budget), worst max about +600.
- HEAD's `DEADLINE` after each full round: whole-interrupt max 235,449 /
  232,115 cycles, slack_min 23 / 24 frames; late_max, missed, tx_inside
  and SAI error counts all 0.
- No underruns or drops in any round.

Captures: `logs/stereo-0-ladder-20261209-{235242,235943}` and
`logs/stereo-0-ladder-20261210-{000648,001351}`; envelope output in
`logs/ab/dl{1..4}-R1_env.out`.

## Combined 2.C capacity gate — 2026-12-10

The first full-length run of the 2.C combined workload since the second
oscillator was removed (4a6ce8ac, 2026-10-09). It uses the 2026-09-27
arguments: 8 Mono voices, 8 routes with extended destinations, sequencer
locks, live lock recording, MIDI expression and Mono held-key bursts,
arpeggiator, 20 s internal recording, a 512-frame loop with a 20 ms
crossfade, streamed audition and a Pattern save/load cycle.
`bench_stereo_channels.py` now builds one oscillator per voice; the
2026-10-01 screens (75.75% / 77.31%) rendered two per voice, so they are
not a like-for-like baseline. USB import was inactive.

The image is HEAD 611efd74 as a profiling build (SHA-256 `8150725a…`,
above). Firmware and bench scripts were clean; the tree's only uncommitted
changes were docs, an unused bench script and settings, so the rows carry
the commit without `+`.

| Run | Duration | Windows / calls | Mean | Peak | Decision |
|---|---:|---:|---:|---:|---|
| Ladder, 90 s screen | 90.7 s | 18 / 90,029 | 196,149 | 254,720 (53.07%) | screen only |
| Ladder, gate | 610.2 s | 122 / 610,000 | 194,579 | 297,270 (61.93%) | STAY |
| SVF, gate | 610.2 s | 122 / 610,000 | 180,189 | 280,552 (58.45%) | COMFORTABLE |

- Checkpoint decision: **STAY**, the worse of the two rows. Inner budget
  windows: no blocks at or above 70%, no missing windows. Zero sampled
  stream underruns and console drops.
- The 90 s screen missed the rarer peaks: 53% against 62% over ten minutes.
  Short screens understate this workload's peak.
- `DEADLINE` (whole DMA interrupt, including dispatch and conversion) over
  each gate run:

  | Run | `svc_max` | `slack_min` | missed / tx_inside / SAI errors |
  |---|---|---|---|
  | Ladder | 303,989 (63.3%) | 17 frames | all 0 |
  | SVF | 287,285 (59.9%) | 18 frames | all 0 |

  The interrupt adds about 6–7k cycles over the callback's own peak.
- Gate means:

  | Stage | Ladder | SVF |
  |---|---:|---:|
  | voice_render | 157,293 | 143,003 |
  | voice_modulation | 16,986 | 16,968 |
  | voice_events | 5,412 | 5,426 |

  765 / 763 MIDI bursts. Render accounts for nearly all of the gap to the
  simpler A/B bench (render 110k).

The roadmap's 2.C figures (85–122%, 2026-09) predate both the 2026-09-28/29
remediation and the oscillator removal; this run supersedes them for the
current architecture. Still open: the one-hour soak, physical listening,
and active USB import (HV-042) concurrent with this load.

Captures: `logs/stereo-0-ladder-20261210-{002117,002404}` and
`logs/stereo-0-svf-20261210-003453` (`.log`/`.json`); `DEADLINE` readings
in `logs/deadline/{combined-90,gate}.summary`.

## DOC32 band-limited steps — 2026-12-11

Matched before/after pair for roadmap Phase 4 "Vintage sampler accuracy"
stage 7. Each DOC32 DAC edge now adds a 16-tap band-limited step to a
per-voice ring, in place of the box aperture. Workload:
`bench_stereo_channels.py --stereo 0 --playback 2 --prepare-capture 12
--topology ladder` on `/wavex/recordings/DWT Source 0929 182028.wav`.
That is eight Mono voices with one DOC32 oscillator each, reading the
29,412 Hz Mirage capture (looped one-second region), plus the bench's
usual modulation, locks, sequencer, streamed audition and Pattern file
cycles.

Both images are profiling builds (QSPI `-O2`, 480 MHz, 48 kHz/48-frame
blocks, callback detail off).

- **Before** is d3008686 plus 874fe84d. That is the pre-stage-7 tree, plus the
  lease fix the bench needs to region-edit the processed copy. SHA-256
  `f60ba764b7212b4e93c703d61a692b8a6062948006f00ed3208b4dc1e120173b`.
- **After** is 7a0e0d88. SHA-256
  `441268ed7c6a4f9348203f97e44886f7d251cb2bcc1d5dcace7842d8a6eee928`.

| Run | Duration | Windows / calls | Mean | Peak | Decision |
|---|---:|---:|---:|---:|---|
| Before (box aperture) | 610.2 s | 122 / 605,000 | 158,805 (33.1%) | 232,501 (48.44%) | COMFORTABLE |
| After (band-limited steps) | 605.2 s | 121 / 605,000 | 222,568 (46.4%) | 300,290 (62.56%) | STAY |

- The steps cost +63,763 cycles per block on the mean (+13.3% of the
  budget) and +67,789 on the peak. That is about 166 cycles per DOC32
  source-frame, above the 100–150 the disassembly suggested.
- Neither run had an inner call at or above 70% or any missing windows, and
  both had zero sampled stream underruns and drops.
- The peak stays under the 70% gate, so stage 7 stands as built.
- If DOC32 headroom is needed later, these are the cheaper options:
  - an exact 125-row step table at 48 kHz (no phase interpolation);
  - a shorter kernel;
  - moving ReadDoc and its ring from D2 SRAM into ITCM.
- The 2026-09-30 DOC32 figures (75.4% peak) used two oscillators per voice
  and older callback code; they are not a baseline for this pair.

Captures: `logs/stereo-0-ladder-20261211-{073826,075129}` (`.log`/`.json`);
images `logs/doc-blep-{before,after}-profile.bin`.

## EII and DSS-1 voice-cap screen — 2026-12-19

The DWT half of HV-043j/k: the worst load the shared EII/DSS-1 cap admits.
The image is a profiling build of a131490d (QSPI `-O2`, 480 MHz, 48 kHz with
48-frame blocks, `-DWAVEX_PROFILING_ENABLED=ON -DWAVEX_BUILD_DEBUG=ON`),
SHA-256 `fd2f944e91c7c0c27d44e0347b60e7f0d9a4bf9083f92839b5e037b4ca6b08ee`.

The workload is the 2026-12-12 one (`bench_stereo_channels.py --stereo 0
--topology ladder --coarse 7`, eight Mono voices) with the new
`--clocked-tracks N`: the first N Tracks use the screened mode and the rest
Held, so all eight voices sound under the cap. Each run lasted about 605 s.

| Run | Callback mean | Callback peak | Callback + context peak | Decision |
|---|---:|---:|---:|---|
| Held on 8 Tracks | 146,234 (30.5%) | 232,128 (48.36%) | 230,225 (47.96%) | COMFORTABLE |
| EII on 2, Held on 6 | 236,820 (49.3%) | 332,266 (69.22%) | 331,361 (69.03%) | STAY |
| DSS-1 12-bit on 4, Held on 4 | 257,914 (53.7%) | 340,782 (71.00%) | 339,882 (70.81%) | REVIEW: over the gate |

All three runs had zero underruns, drops and missing windows, no inner call
at or above 70%, and no late or skipped sequencer-context block.

Peak over Held, per lane: **EII 50,069 cycles, DSS-1 27,164.** The
2026-12-13 estimates (57,600 and 28,800) were close. The budget was not:
the Held peak has risen from 216,574 to 232,128 since 2026-12-12, leaving
336,000 − 232,128 = 103,872 cycles, not 119,400. So the budget is now 14
units of 7,200 cycles (100,800), EII costs 7 and DSS-1 4:
- two EII (14 units, measured 69.2%) are still admitted;
- four DSS-1 (16, measured 71.0%) are not; three are (12, about 65.3% by the
  per-lane cost);
- one EII and one DSS-1 (11) are admitted; one EII and two DSS-1 (15, about
  104,400 cycles) are not.

Two EII sit 0.8% under the gate, so any callback growth needs a re-screen.
Not screened: EII at its two-edge bound, three DSS-1 and the mixed cases
directly. About 25,000 cycles recovered per block would admit a fourth
DSS-1; the per-edge profile is the place to look.

Captures: `logs/stereo-0-ladder-20261219-{161101,154900,155948}`
(`.log`/`.json`; Held, EII, DSS-1); image
`logs/cap-screen-20261219/cap-profile.bin`.

## EII and DSS-1 playback screen — 2026-12-12

This screens roadmap Phase 4 "Vintage sampler accuracy" stages 12–13
(HV-043j, HV-043k). **Both modes cross the 70% gate with eight voices at
their high clock, and EII overruns the callback.** No formal EII or DSS-1
capture exists.

The image is a profiling build of a635357a: QSPI `-O2`, 480 MHz, 48 kHz with
48-frame blocks, callback detail off. Its SHA-256 is
`117dddb8d2bcadf25faf4a1b540131801746b8ca60beaeb805db597425f11017`.

The workload is `bench_stereo_channels.py --stereo 0 --topology ladder
--coarse 7 --playback {1,3,4}` on the default stereo loop. That is eight
Mono voices with one oscillator each, plus the bench's usual modulation,
locks, sequencer, streamed audition and Pattern file cycles. The +7
semitones puts:
- EII near 1.5 DAC edges per host frame (N ≈ 139);
- DSS-1 at its 64 kHz clamp (N = 500, 1.33 edges per frame).

| Run | Source | Voice render mean | Callback mean | Callback peak | Decision |
|---|---|---:|---:|---:|---|
| Held | full capture, 605.2 s, 121 windows | ~98,000 | 132,346 (27.6%) | 216,574 (45.12%) | COMFORTABLE |
| EII | one setup window (w145) | 445,409 | 291,918 | 578,363 (120%) | fails: overruns |
| DSS-1 12-bit | two setup windows (w152–153) | 318,613 | 352,398 | 427,747 (89.1%) | fails the 70% gate |

**Held.** The trial passed with zero underruns, drops and missing windows,
and no inner call reached 70%.

**EII.** The setup never finished:
- callbacks overran (9,331 calls in one window) and starved the foreground;
- the sequencer never reported playing;
- the run stopped and left one stream underrun.

**DSS-1.** Its bench run stopped at its baseline check, which requires zero
underruns since boot, so it never reached the timed phase. The two windows
above ran its eight voices while that check was made.

Over the Held render, per voice per host frame:

| Mode | Extra cycles per voice-frame | Edges per frame | Per edge |
|---|---:|---:|---:|
| EII | about 900 | about 1.5 | about 600, including its stereo S3528 |
| DSS-1 | about 570 | 1.33 | about 430 |
| DOC32 (2026-12-11 pair) | about 166 per source frame | — | — |

The per-edge cost is several times DOC32's. The cause is not yet traced;
candidates are:
- the step ring's stereo writes;
- the extra `ReadLinearOrHeld` calls per edge;
- running out of D2 SRAM rather than ITCM.

Remedies the roadmap names are an 8-tap step table or a voice cap; a
per-edge profile should come first.

**Cap sizing (2026-12-13).** The cap was taken first. The budget is the
gate minus the Held peak: 336,000 − 216,574 ≈ 119,400 cycles per 48-frame
block, in units of 300 cycles per frame (14,400 per block), so 8 units.
A mono DSS-1 lane costs 2 (570 measured, at its 64 kHz worst case). A mono
EII lane costs 4: 900 at 1.5 edges per frame, scaled to its two-edge bound
(1,200). Stereo lanes count twice, which is conservative and unmeasured.
These are estimates from the screen above; the re-screens are HV-043j/k.
Release build after the change: ITCM 56,304 / 65,536 (85.9%), AXI SRAM
505,000 / 524,288 (96.3%); the cost helpers inline into TriggerGroup and
TriggerBatch (no new symbols or veneers).

Evidence:
- the Held capture is `logs/stereo-0-ladder-20261212-155114` (`.log`/`.json`);
- the screen windows are in `logs/variable-clock-screen-20261212.log`
  (SHA-256 `84a0ef9a789ab855afff2f48e2173f341296756f6decfef728fd02a7aeaa60d2`),
  window_seq 145 and 151–153;
- the failed runs' metadata is `logs/stereo-0-ladder-20261212-{160202,160240}.json`.

## Sequencer-context baseline (2.S S1) — 2026-12-11

Baseline for [roadmap 2.S](roadmap.md#2s--sequencer-out-of-the-audio-callback):
what each sequencer stage costs inside the callback today, before any of it
moves to the [sequencer context](features/sequencer-context.md). The
callback-detail image no longer links (AXI heap reserve; roadmap backlog), so
S1 adds ordinary profiler zones instead. They print avg/max per 5 s window,
not the stages of one peak block:

| Zone | Covers | 2.S |
|---|---|---|
| `seq_drain` | all of `drain_sequencer`, render slices included | parent |
| `seq_commands` | command drain and Pattern ops (`SeqCommands`) | moves (S3) |
| `seq_tick` | transport tick: scheduler, exchange, publish, commits (`SeqTick`) | moves (S3) |
| `seq_arp` | arp generation and the event sort (`ArpGenerate`, `SeqSort`) | moves (S4) |
| `seq_gates` | arp and sequence gate preparation, per render slice | moves (S3/S4) |
| `live_observe` | live-input observer: arp input and live recording, row copy included; nests in `voice_events` | moves (S4) |
| `seq_admit` | `TriggerBatch`: resolution, admission, materialization, locks | stays |

`MapRefresh` runs in the live-note drain and is only inside `voice_events`
here.

The image is 64081f2a plus the S1 zones as a profiling build (QSPI `-O2`,
480 MHz, 48 kHz/48-frame blocks, callback detail off), SHA-256
`17900cee855fe1ccaf8b01cc2affd6663f0c16ab876c3c7475eac2e1f50dfe72`.
The workload is the 2026-12-10 2.C gate's, ladder topology.

| Run | Duration | Windows / calls | Mean | Peak | Decision |
|---|---:|---:|---:|---:|---|
| Ladder, 2.C + S1 zones | 610.4 s | 122 / 610,000 | 197,725 (41.2%) | 298,832 (62.26%) | STAY |

The peak matches the 2026-12-10 gate (61.93%), so the zones cost little. No
inner call reached 70%, no windows were missing, and there were no stream
underruns or drops.

Per zone over the run, as cycles (share of the 480,000 budget):

| Zone | Calls / window | Mean per block | Max |
|---|---:|---:|---:|
| `seq_drain` | 5,003 | 187,877 (39.1%) | 242,692 (50.6%) |
| `seq_commands` | 5,003 | 182 (0.04%) | 10,719 (2.2%) |
| `seq_tick` | 5,003 | 5,600 (1.2%) | 27,066 (5.6%) |
| `seq_arp` | 5,003 | 846 (0.2%) | 22,254 (4.6%) |
| `seq_gates` | 5,063 | 1,092 (0.2%) | 6,283 (1.3%) |
| `live_observe` | 13 | 19 (0.0%) | 9,285 (1.9%) |
| `seq_admit` | 100 | 460 (0.1%) | 61,836 (12.9%) |
| `voice_events` | 5,003 | 5,055 (1.1%) | 62,310 (13.0%) |
| `voice_modulation` | 5,063 | 17,625 (3.7%) | 33,223 (6.9%) |
| `voice_render` | 5,063 | 159,787 (33.3%) | 169,786 (35.4%) |

- The stages that move average **7,739 cycles per block (1.6%)**. The
  callback's mean falls by about that much and the context's grows by the
  same amount; the gate counts both.
- In the four highest-peak windows (296–299k) the moving stages' maxima are
  about `seq_tick` 26k, `seq_arp` 6k, `seq_gates` 6k, `seq_commands` 4k and
  `live_observe` 8–9k. Together that is at most about 51k, 10.6% of a block,
  if they coincide. These are window maxima, not one block's stages.
- `seq_tick`'s maximum is steady: 25.7–27.1k in every window (median 26.1k).
  It is a recurring step-boundary cost, not a rare event. `seq_arp` reached
  22k in one window; its median maximum is 5.9k.
- What stays is larger: `seq_admit` peaks at 61.8k and live-note admission
  (`voice_events`) at 62.3k. The peak windows are render (~168k), the
  sequencer drain (~240k, render included) and a live-note burst (~60k)
  together.
- Live recording (`live_observe`) costs 7.5k cycles per live note on average,
  9.3k at most, row copy included. That is under 2% of a block.

**Clear burst.** `bench_row_sync.py` on the same image, straight after the
run (the 2.C Patterns still playing until the first clear emptied them).
40/40 launches were confirmed in each phase.

| Phase | Callback max | `seq_commands` max | `seq_tick` max |
|---|---:|---:|---:|
| Playing, no edits | 245,820 (51.2%) | 3,507 | 16,542 |
| Launching slots 1/2 | 247,678 (51.6%) | 3,489 | 28,724 |
| Launch + 16-Track mute `SEQBURST` | 244,816 (51.0%) | 6,203 | 27,940 |
| Launch + 16-Track clear `SEQBURST` | 309,034 (64.4%) | 103,421 (21.5%) | 117,907 (24.6%) |

- Sixteen `CLEAR_TRACK` ops in one drain cost about 100k cycles in the drain
  and about 118k in the commit at the next step boundary. The two land in
  different blocks. The loaded worst case was 64.4%: under the 70% gate,
  above the roadmap's 10%-of-a-block revisit threshold for each part.
- It is not the row copy: the mute burst copies and commits the same sixteen
  rows for 6k and 28k. Attributing the clear cost needs the detail image.
- A real clear is one Track per user action; sixteen in one drain needs a
  backed-up queue, as with the mute burst.

**Memory.** Profiling image link: `RAM_D2` 193,472 / 262,144 bytes (73.8%),
`RAM_D2_DMA` 22,268 / 32,768, AXI `SRAM` 507,112 / 524,288 (96.7%: 17,176
bytes above `end`, 792 over the 16 KiB heap reserve), `ITCMRAM` 60,944 /
65,536 (93.0%).

Captures: `logs/stereo-0-ladder-20261211-092007` (`.log`/`.json`); clear
burst in `logs/daisy.log` windows 142–199 of that boot; image
`logs/s1-seq-baseline-profile.bin`.

## Sequencer-context skeleton (2.S S2) — 2026-12-12

Overhead of the [sequencer context](features/sequencer-context.md) skeleton
from [roadmap 2.S](roadmap.md#2s--sequencer-out-of-the-audio-callback) S2.
PendSV runs at priority 7 after every callback and publishes empty prepared
blocks. The callback brackets each block with `BlockStart`/`BlockEnd`. No
sequencer work has moved yet, so this is pure bookkeeping, plus whatever cache
and code-layout cost comes with it. Same 2.C ladder workload as the
[S1 baseline](#sequencer-context-baseline-2s-s1--2026-12-11): eight Mono
voices, ladder, MIDI expression and bursts, extended modulation, live lock
recording, arpeggiator, record source 3, 610 s. Profiling image (QSPI `-O2`,
480 MHz, 48 kHz/48-frame blocks, callback detail off), source 389ac185, SHA-256
`3f106e487659882db6d09839fc9331e6d07e940020ba2c4d3eda14714962aa66`.

| Run | Windows / calls | Mean per block | Outer peak | Next window | Decision |
|---|---:|---:|---:|---:|---|
| S1 baseline | 122 / 610,000 | 197,725 (41.2%) | 298,832 (62.26%) | — | STAY |
| S2 skeleton | 122 / 610,000 | 200,454 (41.8%) | 318,490 (66.35%) | 301,713 (62.86%) | STAY |

- The skeleton adds 2,729 cycles per block on the mean (+0.57% of the
  budget). The bookkeeping itself is a few hundred cycles. The rest is most
  likely cache and code-layout cost from PendSV running between callbacks:
  its code is in QSPI and its data in D2 SRAM.
- The outer peak comes from one window (window 17). No zone in that window
  stands out: `seq_drain` 248k, `voice_events` 58k, `voice_render` 170k,
  `seq_admit` 60k. Every other window peaks at 301.7k (62.86%) or below.
  S1's clear burst reached 309k (64.4%) on the same load. Treat it as the
  workload's tail, not an S2 regression; S3 re-measures.
- Context: 610,000 runs, at most 4,209 cycles per run (empty blocks), one
  run per period. The gate band (callback + context in one period) is
  320,631 (66.80%). Nothing was late or skipped, and the feedback queue
  stayed empty.
- Inner callback counts: no call at or above 70%; no missing windows; zero
  underruns and drops.

Captures: `logs/stereo-0-ladder-20261212-113758` (`.log`/`.json`); image
`logs/s2-seq-context-profile.bin`.

## Sequencer operations, context synchronous (2.S S3) — 2026-12-12

[Roadmap 2.S](roadmap.md#2s--sequencer-out-of-the-audio-callback) S3 moves
the command drain, Pattern exchange, scheduler tick, cleanup and mixer-recall
decision into the context's `PrepareSequencerBlock`. The context fills the
next prepared block, and the callback applies the current one
(`apply_sequencer_block`). The callback still calls `Run()` itself, after
`BlockEnd`, so the context runs synchronously at the end of every callback.
The outer `audio_callback` zone includes the context. The inner callback
interval (`callback_budget`) ends before it. Same 2.C ladder workload and
image type as [S2](#sequencer-context-skeleton-2s-s2--2026-12-12). Source
5a5e3152 plus the uncommitted S3 diff, SHA-256
`9af4e2949a186361ef626cf3793f238e22d2abd76edd2d3a33d522597ec92c19`.

| Run | Windows / calls | Mean per block (outer) | Outer peak | Inner mean | Inner peak | Callback + context | Decision |
|---|---:|---:|---:|---:|---:|---:|---|
| S2 skeleton | 122 / 610,000 | 200,454 (41.8%) | 318,490 (66.35%) | 199,639 (41.59%) | 316,896 (66.02%) | 320,631 (66.80%) | STAY |
| S3 synchronous | 122 / 610,000 | 216,590 (45.1%) | 317,870 (66.22%) | 196,949 (41.03%) | 290,000 (60.42%) | 315,338 (65.70%) | STAY |

- The callback without the context is 2.7k cycles cheaper on the mean. Its
  peak drops 27k, because the sequencer peaks moved into the context.
- The context costs about 18.8k cycles per block on the mean (outer minus
  inner, less S2's 0.8k epilogue). Its code is in QSPI, as
  [sequencer-context §2](features/sequencer-context.md) allows: ITCM dropped
  5.4k. Total cycles per block rise 16k (+3.4% of the budget) over S2. That
  is the price of the prepared-block form plus I-cache misses, and S5 moves
  it out of the callback. `seq_tick`, which now covers the whole build, rose
  from a 5.2k to a 12.3k mean.
- Context: 609,999 runs, at most 57,251 cycles per run, one per period.
  Nothing was late or skipped; the feedback queue stayed empty.
- Inner callback counts: no call at or above 70%, no missing windows, zero
  underruns and drops.

**16-Track clear burst** (`scripts/bench_row_sync.py`, 40 launches per
phase). The first attempt ran with voices sounding. Its output pipe closed,
but the script finished its phases. The second ran after that attempt had
emptied bench slots 1 and 2, so its callback stayed near 4%.

- Every burst costs the context about 130k cycles in its worst run:
  `seq_commands` 101–106k (the 16 row syncs), then `seq_tick` 123–127k (the
  16 row commits at the next step boundary), in separate runs. S1 measured
  103k and 118k inside the callback.
- In one of the 80 bursts (window 198), the drain and the commit fell in the
  same block: one context run took 238,832 cycles (49.8%). The legacy drain
  did both in one callback too, so this is not new, but S1 did not catch it.
  With voices sounding, a burst window's callback + context reached 328,683
  (68.48%). S1's clear-burst peak was 308,616 (64.30%).
- In S5, the context runs from PendSV in the time left after the callback.
  A 239k run beside a 290k callback exceeds one period. S5 must bound the
  per-run drain (for example, defer the commit when the drain was heavy) or
  accept a late block there. The gate fails on any late block.

Captures: `logs/stereo-0-ladder-20261212-115539` (`.log`/`.json`); burst
windows 144–260 in `logs/s3-clear-burst-daisy.log`, bench output
`logs/s3-clear-burst-rowsync.txt`; image
`logs/s3-seq-context-profile.bin`.

## Daisy review fixes and ITCM usage — 2026-12-13

[Phase 2.S S3](roadmap.md#2s--sequencer-out-of-the-audio-callback) remains
synchronous. Compared clean Stage A UART QSPI builds at `-O2` from
`44e2111f` and `3ad98058` using `arm-none-eabi-objdump -h`,
`arm-none-eabi-nm -SnC` and `scripts/elf_layout_diff.py --callees`.
The fixes change scheduling, Project persistence and UART buffer ownership.
Linker rules stayed the same.

| Image | Baseline ITCM bytes | Fixed ITCM bytes | Free of 65,536 | AXI bytes above the 16 KiB heap minimum |
|---|---:|---:|---:|---:|
| Normal | 56,432 | 55,896 (85.29%) | 9,640 | 2,904 |
| Profiling | 56,320 | 56,424 (86.10%) | 9,112 | 504 |
| Release | — | 55,856 (85.23%) | 9,680 | 14,608 |
| Callback detail, failed link | — | 59,704 (91.10%) | 5,832 | −3,400 |

The last row uses linker diagnostics. The known [AXI reserve issue](roadmap.md)
still blocks that image. Keep the heap assertion. The 504-byte profiling margin
is the tightest limit on new static state among the successful builds.

### What occupies ITCM

The normal image copies `.itcm_text` from QSPI `0x90040298` into
`[0x00000000, 0x0000da58)` before DSP initialization and audio start.
[Startup](../firmware/daisy/src/memory_sections.cpp) also copies the
2,384-byte lookup tables into DTCM and the 22,816-byte callback section
into cacheable D2. Neither counts against ITCM. The 55,896 bytes include
55,466 bytes of function bodies, 49 eight-byte linker veneers and 38 bytes
of alignment gaps. The largest three bodies use 22,018 bytes, 39.4% of the
occupied region.

| Normal image function | Bytes | Change |
|---|---:|---:|
| `VoiceManager::RenderAdd` | 8,352 | 0 |
| `apply_sequencer_block` | 8,270 | +754 |
| `AudioEngine::Callback` | 5,396 | +12 |
| `VoiceManager::ApplyLiveParams` | 3,488 | 0 |
| `SequencerScheduler::AppendRange` | 2,676 | −120 |
| `AudioHandle::Impl::InternalCallback` | 2,672 | 0 |
| `EvaluateModMatrix` | 2,476 | 0 |
| `SequencerTransport::Tick` | 2,180 | −540 |
| `SequencerScheduler::ProcessEvents` | 784 | +8 |
| `RenderSequenceSlice` | 580 | −632 |

The normal image saves 536 bytes. The profiler adds 104 bytes versus its
own baseline because `RenderSequenceSlice` stays at 656 bytes there and
`apply_sequencer_block` grows by 744. Each comparison changes 12 ITCM
function alignments relative to the eight-byte fetch width and moves cached
code. Section size alone cannot predict the cycle change.

`PrepareSequencerBlock` remains in QSPI (5,988 bytes normal, 6,092 profiled).
The new 278-byte erase handler and 354-byte `NoteRecorder::Erase` also
execute from QSPI on the armed Track. Keep the present placement through S4.
Moving the whole preparation function would leave about 3 KiB in ordinary
profiling before new veneers and padding. Revisit specific functions if a
loaded trace identifies a deadline problem as the context moves to PendSV.

### Short DWT check on the Daisy Seed

Used USB debug commands with the paired frontend unchanged. In RAM, retain
Init Saw on Track 1, create seven default Instruments on Tracks 2–8 and
set master to −34 dB. Loop two sixteenths at 120 BPM with +12 and −12
ticks so both land together. On each Track set lane 1 to MIDI 60 through
67 respectively, velocity 90 and gate 96 ticks on both steps. Put Pan
20,000 then 30,000 in slot 3 only. Arm Track 1 for Live Erase and hold
MIDI 48 through capture. The unmatched pitch exercises the erase scan
without removing the load. No SD streaming or file writes were requested.

Each row covers four complete five-second reports at 480 MHz, 48 kHz,
48 frames per block. The outer profiler counted 20,006 calls per row.
The inner and context counters each covered 20,000 blocks per row.
Window numbers identify the reports within each boot. All values are cycles.

| Image and windows | Outer mean | Outer peak | Inner peak | `seq_tick` peak | Context peak | Combined period peak |
|---|---:|---:|---:|---:|---:|---:|
| Baseline 20–23 | 93,487 | 129,658 (27.01%) | 106,236 | 35,069 | 43,757 | 128,324 (26.73%) |
| Fixed 10–13 | 98,104 | 138,220 (28.80%) | 111,754 | 41,305 | 52,353 | 136,189 (28.37%) |

Outer maxima in window order were 127,954 / 129,658 / 127,960 / 128,731
and 138,220 / 135,660 / 135,905 / 136,581. Each context window published
and consumed 5,000 blocks with zero late, skipped or feedback overflow
counts. Both runs ended with zero reported underruns and console drops.
Two readers shared the serial log. Repeated the baseline after a split line
and the fixed run after a damaged outer report. The first fixed capture
(windows 4–7) still had a complete combined period peak of 136,217 cycles
and a largest intact outer report of 138,417 cycles.

The complete runs show an increase of 8,562 cycles at the outer peak.
The fixed image applies previously skipped Pan locks and visits both
steps during erase. Code layout also changed, so this comparison cannot
attribute the increase to any one cause. It does not qualify the full-load
soak, matching-note erasure, audible Pan, storage recovery or UART fault
injection.

QSPI binary SHA-256 values for this check

- Baseline profiling `9af4e2949a186361ef626cf3793f238e22d2abd76edd2d3a33d522597ec92c19`
- Fixed profiling `06daa3e8db6ab1833c49cfd45d0b0e275d9bc5ff748dd4bb52df0b21a9d44210`
- Fixed normal `4f703cd009ac56d6e8939e49d2fe964ae3b89d3b3ca4b7be83f2950861c641d5`

## HV-019 allocation and capacity experiments (moved 2026-11-27)

**2026-09-29 follow-up candidates — rejected:** owned validated-layer snapshots
and shared exponent memoization pass 1,000 / 999 host tests but increase mean
callback cost. The latter's 75.14% first peak becomes 88.47% on repeat. Focused
burst scopes bound setup costs but miss that detail-OFF tail. See
[full evidence](callback-performance-log.md#2026-09-29--focused-sram-burst-scopes-and-rejected-memoization-trials).
No source from these trials is retained; capacity, fault diagnosis, output
continuity, listening and longer/mixed-channel acceptance remain open.

**2026-09-29 incremental D2 qualification — target still unmet:** matched
sort/voice-setup helper relocation gives 75.13% / 76.82% short peaks, but the
identical image reaches **87.53%** over 605.9 seconds: seven >=80% callbacks /
605,000 observed blocks, zero >=90% or overruns, no missing windows. All workload
checks pass. See [image identities and complete evidence](callback-performance-log.md#2026-09-29--incremental-sram-helpers-and-longer-qualification).
This does not close independent output, integrated production-layout timing,
mixed-channel/one-hour, listening or active-import acceptance.

**2026-09-29 exact frame arithmetic — still partial:** 507 shared / 994 Daisy
tests and all builds pass without growing trigger records. Peaks repeat at
81.86% / 81.36%; the dense-group combination's 80.54% first peak does not repeat.
Neither meets the target or is adopted. See
[identities and results](callback-performance-log.md#2026-09-29--exact-source-frame-arithmetic-without-prepared-record-growth).
Integrated timing, independent output, mixed-channel soak and listening remain open.

**2026-09-29 planner representation trials — still partial:** native masks,
dense active-group scans and their combination pass 996/996/998 host tests,
but the near-target peaks fail to repeat. They are not adopted; see
[full counts and image identities](callback-performance-log.md#2026-09-29--bounded-admission-working-masks-and-dense-group-views).
Independent output, integrated qualification and full capacity/listening remain open.

**2026-09-29 broader D2 trial — still partial:** matched placement lowers mean
about 0.99% and >=70% counts from 1,521 to 831 across paired screens, but
90.12% / 90.34% peaks miss the target. It remains an unadopted diagnostic; see
[the comparison and image identities](callback-performance-log.md#wider-owned-code-sram-placement-partial-gain-not-adopted).
Production layout, independent output and full capacity/listening remain open.

**2026-09-29 admission helper trial — still partial:** helper inlining passes
994 tests but repeats at 97.51% / 97.35% peaks and is not retained. Address-matched
live-batch D2 placement repeats at 92.58% / 95.41%, with essentially unchanged
mean cost against its padded control; it is not retained either. See
[image identities and timing](callback-performance-log.md#2026-09-29--admission-helper-inlining-and-controlled-d2-placement).
No new independent output or full-load acceptance is claimed.

**2026-09-29 further burst trials — still partial:** event indices, compact sort
keys, step-granular recording publication, recording guards and publication
placement do not establish the requested peak margin and are not retained.
The coarser reference captures a 492,945-cycle callback with no recorded IRQ
overlap; capture processing accounts for only 1,520 cycles. See
[identities and results](callback-performance-log.md#2026-09-29--event-ordering-and-recording-publication-refinements).
The accepted reference remains `9f44a3bf` / primary `d5c2b797`; no new SSL output
capture, listening or full capacity acceptance is claimed.

**2026-09-28 bounded burst work — still partial:** the combined Track refresh,
held-key fallback, small-slot count and debug-USB priority changes pass 994 tests
and paired screens at 82.24% / 81.80%, with three total >=80% callbacks and no
observed overruns. The detail image still overruns; no 80% or output-continuity
pass is claimed. The additional empty-Track clear shortcut is rejected. See
[identities, comparisons and attribution](callback-performance-log.md#2026-09-28--bounded-burst-work-and-debug-usb-priority).
Integration onto the concurrent newer develop, longer mixed-channel capacity,
independent SSL continuity and physical listening remain open.

**2026-09-28 recording publication — still partial:** 993 tests and all three
builds pass. Paired detail-OFF screens reduce >=80% calls from 1,430 to 47,
confirmed against a fresh unchanged reference; peaks still exceed 100% and
mean cost rises about 1.1%. A one-byte detail control independently reduces
copy/commit cost ([identities and attribution](callback-performance-log.md#2026-09-28--recording-publishes-dirty-tracks)).
The committed combined recording/scheduler image passes paired short screens
with 19 total >=80% callbacks, but peaks at 84.4% / 102.3% and has two isolated
overruns. No new SSL continuity/listening acceptance is claimed. Full
capacity/soak remains open.

**2026-09-28 ordered-events follow-up — still partial:** the scheduler shortcut
passes 990 tests and reduces >=80% callback frequency about 15.9% in paired
short screens, but peaks remain 94.3% / 112.4%. Retain the bounded shortcut;
[exact evidence and limits](callback-performance-log.md#2026-09-28--strictly-ordered-scheduler-events).
The 80% target, combined-image retest, full soak and physical output/listening
acceptance remain open.

**2026-09-28 planner-count follow-up — still partial:** the incremental occupied-
slot count passes all 990 tests and both short workload screens but leaves
>=80% frequency unchanged and records an isolated overrun. It is rejected;
see [images and measurements](callback-performance-log.md#2026-09-28--incremental-admission-slot-count-rejected).
Full capacity, independent output continuity and listening remain open.

**2026-09-28 shared admission follow-up — still partial:** two full-workload
short screens pass functional assertions but show no headroom improvement;
the concrete helper is rejected ([images and counts](callback-performance-log.md#2026-09-28--shared-concrete-admission-helper-rejected)).
No additional listening/output-continuity acceptance is claimed.

**2026-09-28 placement follow-up — still partial:** six short combined-load
screens isolate ordinary live-batch relocation with matching unrelated symbol
addresses. Means/threshold frequency do not improve; the padded diagnostic is
not adopted. Lower candidate peaks against its padded control do not establish
production headroom or output continuity. See [images, counts and limitations](callback-performance-log.md#2026-09-28--address-controlled-ordinary-live-batch-placement).
The full mixed-channel/one-hour, physical output and listening gates remain open.

**2026-09-28 controlled DSP follow-up — still partial:** a handoff-focused
capture finds an 18,081-cycle combined refresh/application in a 315,494-cycle
callback. A one-byte A/B pair reduces local modulation-envelope setup but
five detail-OFF screens show no consistent whole-callback gain; the prepared
view is not adopted. See [images, counts, reboot-history controls and decision](callback-performance-log.md#2026-09-28--handoff-focused-capture-and-controlled-prepared-dsp-trial).
The prototype passes 993 tests; its data/API/selector changes are removed and
the accepted source and normal firmware are restored. Next measure remaining QSPI live admission
placement and scheduling work. Independent SSL output/listening, synchronized
SAI/IRQ attribution, 019a/019b/019e and active-import HV-042 remain open.

**2026-09-28 burst attribution — still partial:** two full-burst detail screens
pass functional assertions but peak at 570,831 / 573,423 cycles. New scopes
separate planner/materialization from actual acquired handoffs; normal and
detail-OFF images remain byte-identical. See [same-callback evidence](callback-performance-log.md#2026-09-28--burst-admission-and-handoff-attribution).
All 990 Daisy tests pass. Prepared DSP evaluation and broader handoff attribution
continue; independent SSL output/listening, synchronized SAI/IRQ tracing,
019a/019b/019e and HV-042 remain open. No capacity or physical gate closes.

**2026-09-28 lock-work follow-up — still partial:** seven matched 90-second
screens reject the compact position snapshot (+0.194% pooled mean) and retain
only the empty-lock fast return, whose -0.014% mean difference is within run
variation. Peaks still exceed the deadline. See [images, counts and exact
comparison limits](callback-performance-log.md#2026-09-28--parameter-lock-snapshot-and-empty-list-experiments).
All 990 Daisy tests pass, including repeated/reordered dual-source position
locks. These runs do not repeat the physical output check; prior partial-block
faults remain unresolved. Repeat independent output capture, normal-mix
listening and position-lock playback after deadline remediation. Complete
019a/019b/019e, synchronized SAI/IRQ attribution and HV-042 remain open.

**2026-09-28 independent output check — partial / continuity failure:** the
user-connected SSL 2+ Mk II captured the diagnostic left output on input 2.
A 20-second stable idle control passes; a 240-second loaded capture contains
two short anomalies consistent with 7–8 stale frames from the same DMA half's
previous cycle. The aligned reporting windows each contain an overrun, while
SD underruns remain zero. The initial full-block detector missed these faults;
the calibrated threshold and its remaining small-fault blind spot are recorded
in the [complete evidence and image identities](callback-performance-log.md#2026-09-28--independent-ssl-output-capture-and-partial-block-faults).
Normal firmware was restored. Repeat after deadline remediation; obtain a
synchronized SAI/IRQ trace for exact attribution. This checks the downstream
handoff on a diagnostic image, not normal mix correctness or human listening.
Complete 019a/019b/019e and HV-042 remain open.

**2026-09-28 trigger-copy follow-up — still partial:** six 90-second screens
reject the owned return-value candidate despite fewer default copies. Layered
control/candidate peaks reach 112.9027% / 112.4421%, with two/one isolated
inner overruns and zero sampled SD underruns. The [trial record](callback-performance-log.md#2026-09-28--owned-trigger-return-value-trial-rejected)
retains identities, counts and the separate pre-timing debug-reader failure.
Three-second SSL level checks confirm connected physical inputs, not continuity.
Independent output, listening, full mixed-channel/soak and HV-042 remain open.

**2026-09-28 measurement follow-up — still partial:** profiling images now report
complete inner-interval threshold/over-budget counts and consecutive runs, with
window IDs for missing reports. See the [counter trial](callback-performance-log.md#2026-09-28--callback-budget-frequency-and-observation-cost)
for image identities, observation cost and short board results. Repeat matched
candidate/control captures using the same instrumentation before interpreting
rare maxima; record counts, gaps, outer mean/maximum and the workload exercised.
These inner counts exclude final output conversion and event-to-entry delay.
Independent codec/SAI capture/listening, active import (HV-042), mixed-channel
capacity and full one-hour acceptance remain open; no gate closes here.

**2026-09-27 update — still partial:** clean `4bd8129` combined-load diagnostics
reached **121.8796%** of the callback deadline with detail OFF. The longer run
was stopped after the breach; two short detailed runs passed functional
assertions but exceeded the timing budget, including with USB debug IRQs moved
below audio. UART TX saturation was also observed. See the [measured workload,
same-block stages, image identities and evidence](callback-performance-log.md#2026-09-27--combined-load-deadline-breach-and-peak-attribution).
Repeat 019a/019b after remediation, with IRQ-overlap and entry-latency attribution,
heap/stack high-water and reduced diagnostic-log pressure. These results do not
validate active USB import (HV-042), listening or one-hour acceptance.

**2026-09-27 IRQ follow-up — still partial:** the [direct overlap capture](callback-performance-log.md#2026-09-27--direct-irq-overlap-and-exclusive-stage-attribution)
ran 90.146 seconds with functional checks passing. Its detail-image maximum
was 125.3244%; another winning block reached 120.5279% with no recorded IRQ
overlap or overflow. USB FS consumed 48,177 cycles inside the largest detailed
block. Corrected exclusive scopes show that the old shared trigger scope
overlapped live queue time. These measurements validate diagnostic attribution
on this workload, not normal-image capacity or true audio-event entry latency.

**2026-09-27 logging follow-up — still partial:** hot-path logging now defaults
OFF. Two matched-workload, detail-OFF 90-second screens reached **123.2863%**
and **125.8208%**, with no loop/note text and zero sampled stream underruns,
console RX drops or ISR log attempts. Functional checks pass; the callback
budget still fails. See the [logging comparison, images and evidence](callback-performance-log.md#2026-09-27--hot-path-logging-disabled).
Repeat stage/IRQ attribution with logging OFF, then remediate burst/render work
before the complete 019a/019b gates. Physical/listening, true entry-latency,
long soak and active-import checks remain open.

**2026-09-27 placement follow-up — still partial:** logging-OFF stage/IRQ
captures confirm a deadline breach without overlapping handlers. Refined scopes
locate substantial sequencer-driver and batch work. The concrete-driver ITCM
candidate reduces a comparable no-overlap burst from 626,833 to 536,905 cycles,
still above the deadline. Two detail-OFF repeats peak at **108.5129% / 108.8279%**
with zero sampled stream underruns and console drops; these short screens do
not close the capacity gate. See the [attribution and placement evidence](callback-performance-log.md#2026-09-27--logging-off-attribution-and-sequencer-driver-placement)
for exact images, workload, detail-OFF comparison and limitations. Repeat full
019a/019b after remaining CPU/IRQ remediation; listening, true event-entry
latency, runtime memory and active USB import remain open.

**2026-09-27 filter-inlining follow-up — still partial:** two matched detail-OFF
screens pass their functional checks but peak at **109.1752% / 105.3942%**.
Average cost falls slightly; peak ranges overlap the preceding image. See
[filter evidence](callback-performance-log.md#2026-09-27--filter-kernel-inlining)
for image identities and limitations. All full HV-019 gates remain open.

**2026-09-27 base-2 math follow-up — still partial:** replacing callback base-2
powers with libm `exp2f` reduces the two short-run means by about 3.2%. Peaks
are **105.3544% / 98.4008%**: one remains above deadline, and the passing short
repeat does not close capacity acceptance. Functional checks and final sampled
underrun/drop counters pass. See [math evidence](callback-performance-log.md#2026-09-27--base-2-exponential-library-trial)
for image identities, numerical limits and remaining full-load/listening gates.

**2026-09-27 foreground-pitch follow-up — still partial:** prepared Track
snapshots remove pitch conversion and temporary copying from callback
application. Two matched detail-OFF screens pass functional checks, but peak at
**109.3085% / 100.8819%**. Mean cost falls about 0.24%; neither the variable peaks
nor zero sampled underrun/drop counters close capacity acceptance. See
[prepared-pitch evidence](callback-performance-log.md#2026-09-27--foreground-live-pitch-preparation)
for image identities, memory cost and unrun listening/runtime-memory/soak gates.

**2026-09-27 lock-cache trial — rejected, gates still partial:** a two-entry
exact-value cache passed functional checks but increased short-run mean cost
about 0.30–0.37%, with peaks **104.8979% / 107.5650%**. The candidate was not
adopted; production retains the prepared-pitch build. See
[trial evidence](callback-performance-log.md#2026-09-27--exact-cutoff-and-pitch-lock-cache-trial-rejected)
for experimental image identities and comparison limits. Full 019a/019b,
physical listening, runtime memory and active-import validation remain open.

**2026-09-27 concrete live-drain follow-up — still partial:** the named ITCM
drain/observer lowers short-run mean callback cost about 4.0%. Functional checks
pass, but peaks **96.2419% / 103.1119%** still include a deadline breach. See
[placement evidence](callback-performance-log.md#2026-09-27--concrete-live-note-drain-placement)
for image identities, memory use and limits. Full 019a/019b, physical listening,
runtime memory and active-import gates remain open.

**2026-09-27 shared-batch trial — rejected:** a shared ITCM batch with named
function-table callbacks passes functional tests but increases short-run mean
callback cost about 0.73–0.79%. Peaks **97.6921% / 101.4221%** overlap the
concrete-drain reference and retain a breach. See the
[trial record](callback-performance-log.md#2026-09-27--concrete-shared-trigger-batch-trial-rejected).
The candidate is not adopted; all full HV-019 and physical gates remain open.

**2026-09-27 forced batch-inlining trial — rejected:** both short-run means
increase about 0.51%, with peaks **102.3179% / 97.8865%**. The verified ITCM
placement costs another 9,720 bytes and is not adopted. See the
[trial record](callback-performance-log.md#2026-09-27--forced-trigger-batch-inlining-rejected).
Full capacity, runtime memory, listening and active-import gates remain open.

**2026-09-27 named render-slice follow-up — still partial:** verified ITCM
placement lowers matched mean callback cost about 0.21–0.25%, while peaks
**102.4998% / 98.4840%** retain a deadline breach. Scratch accumulation is
unchanged; see [trial evidence](callback-performance-log.md#2026-09-27--named-render-slice-placement).
Full capacity/soak, runtime memory, physical listening and active-import gates
remain open.

**2026-09-27 direct accumulation — still partial:** 216 focused host tests and
all three builds pass. Two clean combined screens reduce mean callback cost
about 0.64%, with peaks **99.0794% / 93.7225%**, zero sampled stream underruns
and zero console/USB drops or ISR-log attempts. An earlier attempt aborted
before timing with four console RX bytes dropped; cause remains unisolated.
See [image identities and all evidence](callback-performance-log.md#2026-09-27--direct-voice-accumulation).
Scratch removal frees 384 normal AXI bytes; no runtime-memory or capacity gate
is closed. Host sample comparisons do not replace 019e below.

**2026-09-28 SAI dispatch placement — still partial:** all three ELF checks
verify the selected vendor chain in ITCM and early dependencies in QSPI. Matched
detail-ON screens reduce peak-associated median dispatch **22.22 → 8.87 µs**,
with an unattributed **26.47 µs** outlier. Per-IRQ attribution starts after
callback entry, so earlier preemption is not identified. Detail-OFF means are
effectively flat; peaks **101.4569% / 100.7275%** both breach 1 ms. All four
functional screens pass with zero sampled stream underruns/console drops and
final zero USB drops/ISR logs. See
[identities and comparison limits](callback-performance-log.md#2026-09-28--vendor-sai-dispatch-placement).
Neither complete IRQ service time, 019a/019b capacity, runtime memory nor
independent event-to-IRQ latency is accepted.

**2026-09-28 exp2f code-only trial — not retained:** all three builds and ELF
checks pass; two combined functional screens pass with zero sampled stream
underruns/console drops and final zero USB drops/ISR logs. Means are effectively
flat (0.045–0.075% lower); peaks **97.9079% / 99.4742%** do not establish
worst-case improvement or capacity acceptance. See
[startup audit, identities and evidence](callback-performance-log.md#2026-09-28--exp2f-code-placement).
The accepted SAI reference is retained; table placement is separate.

**2026-09-28 exponential table placement — still partial:** all three builds
and ELF checks pass, with identical coefficient bytes. Two combined functional
screens lower mean callback cost **0.68–0.70%**, with peaks **99.9667% /
99.8458%** and zero sampled stream underruns/console drops or final USB drops/
ISR logs. Retain the 328-byte ITCM table placement; code remains QSPI. See
[identities and evidence](callback-performance-log.md#2026-09-28--shared-exponential-table-placement).
The almost-full callback budget excludes dispatch/post-conversion; no capacity,
runtime-memory or physical-listening acceptance follows.

**2026-09-28 direct scheduler output — still partial:** all three builds and
31 focused host tests pass, including buffer boundaries, truncation, transport
transitions and clock-only calls. Matched combined screens lower mean callback
cost **0.40–0.41%** with peaks **98.6425% / 100.2960%**; the latter breaches
the deadline. Both functional runs have zero sampled stream underruns/console
drops and final zero USB drops/ISR logs. See
[identities, lifetime proof and evidence](callback-performance-log.md#2026-09-28--direct-scheduler-event-output).
Retain the staging removal; capacity, runtime stack and physical gates stay open.

**2026-09-28 prepared-map publication gating — still partial:** all three
builds and 39 focused tests pass, including same-address Mono refresh, null
invalidation and reset. Two combined functional runs reduce mean callback cost
**0.74–0.78%**, but peaks **100.9175% / 100.4365%** both breach 1 ms. Sampled
stream underruns/console drops and final USB drops/ISR logs are zero. See
[ownership proof, identities and evidence](callback-performance-log.md#2026-09-28--prepared-map-publication-gating).
Retain the gating; full capacity/soak, runtime memory and physical gates stay open.

**2026-09-28 region-fade cache trials — not retained:** both candidates pass
all three builds and 120 focused host tests. Ten new functional screens pass,
including a matched fade-enabled baseline and two workloads per candidate.
Borrowed caches regress both workloads; local copies improve fade-enabled means
**1.03–1.04%** but regress ordinary crossfade means **0.37–0.38%**, with 384 bytes
of extra DTCM. Restore the accepted renderer. Peaks include **106.9638%** on the
baseline and **113.2592%** on a candidate, despite zero sampled stream underruns/
console drops and final USB-drop/ISR-log counters. See
[identities, rejected patches and evidence](callback-performance-log.md#2026-09-28--per-source-region-fade-preparation).
Capacity, runtime memory, physical listening/MIDI and active-import gates stay open.

**2026-09-28 global LFO preparation — still partial:** all three builds and
18 focused tests pass, including tempo corrections and settings/reset transitions.
Two combined functional screens lower mean callback cost **0.70–0.72%**, with
peaks **99.6985% / 99.5413%**. Sampled stream underruns/console drops and final
USB-drop/ISR-log counters are zero. See
[identities and evidence](callback-performance-log.md#2026-09-28--global-lfo-invariant-preparation).
Retain the preparation; near-full budget, dispatch/output conversion, full-load
soak, runtime memory, HV-032 physical controls/listening and active import remain open.

**2026-09-28 arp rounded-boundary fix — still partial:** all three builds
and four focused arp tests pass, including a reproduced missing onset at frame
6,000 with 48 kHz / 120.001 BPM. Two combined functional screens pass with mean
cost **0.19–0.22% higher**, peaks **97.9788% / 98.5904%**, and zero sampled stream
underruns/console drops or final USB-drop/ISR-log counters. See
[identities, inlining guard and evidence](callback-performance-log.md#2026-09-28--arp-rounded-block-boundary-admission).
Retain the correctness fix; this 120 BPM screen does not validate physical
fractional-tempo onset timing. HV-031, capacity/soak and active import stay open.

**2026-09-28 shared scheduler/arp timebase — still partial:** all three
builds and 36 focused scheduler/arp tests pass, including exact frames at three
sample rates and fine/coarse tempo changes. Two 48 kHz combined screens have
flat mean cost (**+0.006% / -0.012%**) and peaks **96.8665% / 100.2115%**;
the latter breaches the deadline. Sampled stream underruns/console drops and
final USB-drop/ISR-log counters are zero. See
[identities and evidence](callback-performance-log.md#2026-09-28--shared-scheduler-and-arp-rate-preparation).
Retain the single timebase and remove the duplicate sample-rate assumption;
no speed, capacity or physical MIDI/onset acceptance is claimed.

**2026-09-28 Pattern idle experiment — rejected, gate still partial:** all
three builds and 16 focused Pattern/Song tests pass. Two combined functional
screens pass, but mean cost rises **0.49–0.53%**, with peaks **98.9629% /
99.6792%**. Sampled stream underruns/console drops and final USB-drop/ISR-log
counters are zero. See [identities and evidence](callback-performance-log.md#2026-09-28--idle-pattern-exchange-fast-path).
The original implementation is restored; no capacity, soak or physical
acceptance is implied. Active USB import remains untested in these screens.

**2026-09-28 inline timestamp trials — rejected, gate still partial:** plain
and compiler-barrier inline reads build in all three configurations and pass
four combined functional screens. Means regress **0.20–0.22%** / **0.13–0.14%**;
plain-inline peaks are **100.6290% / 97.6004%**, barrier peaks **98.7029% /
99.1333%**. Sampled stream underruns/console drops and final USB-drop/ISR-log
counters are zero. See [compiler-boundary limitations, hashes and evidence](callback-performance-log.md#2026-09-28--inline-dwt-timestamp-experiments).
The original out-of-line timestamp is restored. The over-budget peak, full
capacity/soak/runtime memory and active-import gate remain open.

**2026-09-28 empty command guard — rejected, gate still partial:** all three
builds and three queue tests pass. Two combined screens raise mean cost
**0.13–0.14%**, with peaks **97.6412% / 100.5190%**. A fresh byte-identical
accepted-reference control returns within **0.052%** of the earlier means,
with a **98.8360%** peak. All sampled stream underruns/console drops and final
USB-drop/ISR-log counters are zero. See [durations, image identities and evidence](callback-performance-log.md#2026-09-28--empty-command-queue-initialization).
Restore the original queue path. No capacity, soak, physical or active-import
acceptance is claimed; the new deadline breach remains recorded.

**2026-09-28 sine-code placement — rejected, gate still partial:** all three
builds and 32 LFO tests pass; the linked kernel moves to ITCM with the table
unchanged in QSPI. Two combined screens show no useful mean gain (**+0.10–0.11%**
against the paired reference), with peaks **97.6158% / 99.9860%**. Sampled stream
underruns/console drops and final USB-drop/ISR-log counters are zero. See
[startup audit, table identity, image hashes and evidence](callback-performance-log.md#2026-09-28--cmsis-sine-code-placement).
The kernel remains in QSPI. No capacity, soak, listening or active-import
acceptance is claimed; sine-table placement remains independently unmeasured.

**2026-09-28 sine-table placement — still partial:** all three builds and
32 LFO tests pass, with byte-identical lookup data in ITCM and the kernel in
QSPI. Two combined screens reduce mean cost **0.27–0.32%** depending on paired/
fresh reference, with peaks **94.4079% / 92.8802%**. Sampled stream underruns/
console drops and final USB-drop/ISR-log counters are zero. See
[startup proof, memory budgets, hashes and evidence](callback-performance-log.md#2026-09-28--cmsis-sine-table-placement).
Retain the table, using **56,856 / 56,976 / 56,864 bytes** of ITCM in normal/
detail-OFF/detail-ON builds. AXI and static DTCM are unchanged. These short
screens do not pass capacity/soak, physical acceptance or active USB import.

**2026-09-28 mixer-ramp preparation — still partial:** 28 shared mixer tests
preserve exact gain values and settling across sample rates, changing/zero block
sizes, target changes and reset. All three Daisy builds fit. Paired combined
screens reduce mean cost **0.23–0.24%**, with peaks **94.3973% / 97.6965%**.
Sampled stream underruns/console drops and final USB-drop/ISR-log counters are
zero. See [identities, memory and evidence](callback-performance-log.md#2026-09-28--exact-mixer-mute-ramp-preparation).
Retain the cache; mute/Scene listening remains under HV-006 and the existing
019e comparison, and capacity/soak/active USB import remain open.

**2026-09-28 recorder batching — still partial:** ten recorder tests include
480 partition cases and concurrent block publication; all three builds fit
without RAM/ITCM growth. Paired combined screens lower whole-run mean cost
**0.38–0.40%**, with peaks **95.7635% / 94.5721%**. Each captures 960,000 internal
mix frames with zero capture errors; sampled stream underruns/console drops and
final USB-drop/ISR-log counters are zero. See [durations, hashes and evidence](callback-performance-log.md#2026-09-28--contiguous-recorder-copies).
Retain batching. Recording content/listening remains HV-030; these screens do
not pass capacity/soak, runtime memory or active USB import.

**2026-09-28 disabled-CV guard — rejected, gate still partial:** all three
standard builds, a separate enabled-CV compile and thirteen mailbox/envelope
tests pass. Matched combined means regress **0.63–0.67%**; peaks are
**100.6462% / 96.9052%**. Sampled stream underruns/console drops and final USB-drop/
ISR-log counters are zero. See [hashes, workload and evidence](callback-performance-log.md#2026-09-28--disabled-analog-cv-mailbox-work).
Restore the existing callback path. The deadline breach remains recorded;
no capacity/soak, physical analog or active-import acceptance is claimed.

**2026-09-28 SVF preparation — both variants rejected, gate still partial:**
42 filter tests and all three builds pass for each variant. Refresh-on-selection
lowers means 0.37–0.41% across SVF/ladder, but raises paired run peaks (ladder
**99.7329% / 99.4015%**) and grows ITCM by about 1.2 KiB. The smaller cached-g
variant regresses SVF means **0.45–0.46%** and adds 64 DTCM bytes. Six candidate
screens capture 960,000 frames each with zero capture/stream/console errors;
final USB-drop/ISR-log counters are zero. See [image identities, window maxima
and limitations](callback-performance-log.md#2026-09-28--inactive-svf-stage-and-ladder-retune-experiments).
Original filters remain. No capacity/soak, physical listening or active-import
acceptance is claimed. The linked ladder already elides the duplicate loop
calculation; no source rewrite or gain is claimed for that existing behavior.

**2026-09-28 hot-state DTCM trials — not retained, gate still partial:**
43 focused mixer/master/meter tests and all three builds pass. Combined placement
uses 624 more DTCM bytes and regresses means **0.25–0.35%**; master-only means are
flat. Four candidate screens pass their functional checks with zero capture,
stream, console, USB-drop and ISR-log counters. The fresh reference peak of
**100.7467%** remains a deadline breach; candidate peaks are **98.7819% / 96.1887%**
and **92.9206% / 98.3521%** respectively. See [identities, initialization proof,
budgets and limitations](callback-performance-log.md#2026-09-28--callback-private-mixer-state-in-dtcm).
Original AXI placements remain. Short timing screens do not establish improved
tails or pass continuous metering, physical listening, runtime-memory,
capacity/soak or active USB import acceptance.

**2026-09-28 modulation-table views — both rejected, gate still partial:**
Each variant passes 109 voice-manager tests and all three builds, preserving
per-slice sources/destinations and LFO-rate feedback. Generic and concrete
provider means regress **0.43–0.47%** and **0.83–0.88%** respectively. Observed
peaks are **88.9158% / 97.7588%** and **90.1988% / 96.9702%**; lower short-run
maxima do not prove a reliable tail benefit. All four screens pass functional
checks with zero capture/stream/console errors and final USB-drop/ISR-log
counters. See [identities, stack costs, workload limits and evidence](callback-performance-log.md#2026-09-28--one-modulation-table-view-per-track-per-callback).
Existing resolution is restored. The reference **100.7467%** breach and all
capacity/soak, runtime-memory, physical/listening and active-import gates remain.

**2026-09-28 CPU telemetry consolidation — retained, gate still partial:**
Four statistics tests and all three builds pass; linked callback code removes
both duplicate TIM2 reads and static DTCM falls eight bytes. Matched outer-zone
means are effectively flat (**0.040% / 0.017% lower**), with candidate peaks
**95.9856% / 98.3817%**. Both exceed the fresh controls; neither tail improvement
nor a meaningful headroom gain is established. All four control/candidate screens
pass functional checks with zero capture/stream/console errors and final
USB-drop/ISR-log counters. See [interval boundary, image identities and evidence](callback-performance-log.md#2026-09-28--cpu-telemetry-from-the-existing-dwt-interval).
Retain the single-counter accounting with existing 1 Hz smoothing/min/max.
Earlier deadline breaches and capacity/soak, runtime-memory, physical/listening
and active-import gates remain open; use outer profiling for cost comparisons.

**2026-09-28 powf logarithm-table trial — rejected, gate still partial:**
All three builds preserve the original 296-byte coefficients in aligned ITCM
and pass first-use ordering audits. Matched means regress **0.356% / 0.345%**;
peaks are **95.3615% / 99.3983%**. Both screens pass functional checks with zero
capture/stream/console errors and final USB-drop/ISR-log counters. See
[identities, placement and evidence](callback-performance-log.md#2026-09-28--original-powf-logarithm-table-in-itcm).
The table returns to QSPI. Earlier deadline breaches and capacity/soak,
runtime-memory, physical/listening and active-import gates remain open.

**2026-09-28 powf code-only trial — rejected, gate still partial:**
All three builds and startup audits pass; the 840-byte implementation reaches
ITCM while its logarithm table stays in QSPI. Matched callback means regress
**0.252% / 0.283%**, with peaks **92.1146% / 98.5487%** and no repeatable tail
gain. Both screens pass functional checks with zero capture/stream/console
errors and final USB-drop/ISR-log counters. See [identities and evidence](callback-performance-log.md#2026-09-28--isolated-powf-code-in-itcm).
Restore the QSPI implementation. Earlier deadline breaches and capacity/soak,
runtime-memory, physical/listening and active-import gates remain open.

**2026-09-28 tanf wrapper/kernel — retained, gate still partial:**
Three builds and linked startup audits pass. Matched means fall
**0.150% / 0.185%** (0.89 / 1.10 µs); peaks are **91.7173% / 97.3492%**.
Both screens pass functional checks with zero capture/stream/console errors
and final USB-drop/ISR-log counters. See [image identities, placement and evidence](callback-performance-log.md#2026-09-28--tanf-wrapper-and-kernel-in-itcm).
Retain unchanged math in ITCM, with range helpers still in QSPI. The repeat
remains near the deadline; no dependable tail or full capacity gain is proved.
Earlier breaches and capacity/soak, runtime-memory, physical/listening and
active-import gates remain open.

**2026-09-28 foreground RMS roots — rejected, gate still partial:**
Three builds pass with unchanged static RAM and 112–136 fewer ITCM bytes.
Matched callback means regress **0.572% / 0.583%**; peaks are
**96.5767% / 92.8250%**. The original normal path already uses hardware roots,
with QSPI calls only as error fallbacks. Both screens pass functional checks
with zero capture/stream/console errors and final USB-drop/ISR-log counters.
See [image identities, linked-code evidence and measurements](callback-performance-log.md#2026-09-28--output-rms-roots-in-the-foreground).
Restore callback RMS calculation. Earlier breaches and capacity/soak,
runtime-memory, physical/listening and active-import gates remain open.

**2026-09-28 concrete voice LFO placement — retained, gate still partial:**
Fourteen focused tests, three builds and linked startup audits pass. Clean
paired means fall **0.371% / 0.365%** (2.20 / 2.16 µs), with peaks
**97.5962% / 96.9981%**. Both clean screens pass with zero capture/stream/
console errors and final USB-drop/ISR-log counters. The first attempt failed
before timing with **three console input bytes dropped**; preserve that finding
and its clean-flash repeats, not just successful captures. See [all attempts,
identities and evidence](callback-performance-log.md#2026-09-28--concrete-voice-lfo-code-in-itcm).
Retain placement with unchanged math and state. Console-input attribution,
earlier deadline breaches and capacity/soak, runtime-memory, physical/listening
and active-import gates remain open.

**2026-09-28 concrete global LFO placement — retained, gate still partial:**
[Paired placement screen](callback-performance-log.md#2026-09-28--concrete-global-lfo-tick-in-itcm)
records unchanged DSP/state with linked Tick in ITCM in all three builds.
Four focused tests and startup audits pass. Two 90-second combined ladder runs
reduce mean callback cycles 2.224% / 2.228% (13.12 / 13.14 µs); peaks are
97.6894% / 94.2317%, with no consistent paired peak improvement. Each completes
135 MIDI bursts, one Pattern file cycle and 960,000 captured frames without
capture errors; stream/console/USB/ISR counters are zero. All image identities
and raw capture paths are in the linked record. Prior deadline breaches and the
separate console-input setup failure remain recorded. Full capacity/soak,
runtime-memory, physical/listening and active-import gates remain open.

**2026-09-28 firmware-target LTO — rejected, gate still partial:**
[Linked audits and paired screens](callback-performance-log.md#2026-09-28--firmware-target-link-time-optimization)
record three successful builds and intact startup/strong HAL/vector/wrapper
behavior, but concrete hot code moves back to QSPI. Mean callback cycles
regress **6.435% / 6.439%**, with peaks **145.7544% / 148.3190%**.
Clean repeats complete the workload with zero capture/stream/console errors
and USB-drop/ISR-log counters; the functional pass is not deadline acceptance.
An initial untimed setup failure with one console-input byte dropped is also
preserved. Restore non-LTO. Prior breaches, console-input attribution, full
capacity/soak, runtime-memory, physical/listening and active-import gates stay open.

**2026-09-28 foreground recording normalization — rejected, gate still partial:**
[Snapshot model, identities and paired evidence](callback-performance-log.md#2026-09-28--recording-normalization-in-foreground-snapshots)
record eight passing focused tests and three builds. Linked Process loses two
64-bit divisions, but larger snapshots add 64 bytes to the recording session.
Paired whole-workload means regress **0.482% / 0.488%**; peaks are
**94.2169% / 96.7744%**, with opposing paired changes. Both runs complete with
zero capture/stream/console errors and USB-drop/ISR-log counters. Capture runs
for its 20-second limit within the 90-second screens; this is not continuous
recording acceptance. Restore original code/storage. Prior breaches, console
attribution, capacity/soak, runtime-memory, physical/listening and active-import
gates remain open.

**2026-09-28 scheduler anchor conversion cache — rejected, gate still partial:**
[Exact cache model, identities and measurements](callback-performance-log.md#2026-09-28--scheduler-frame-anchor-conversion-cache)
record 78 passing scheduler/transport tests and three builds. Linked conversion
sites decrease, but paired whole-callback means are flat (**+0.021% / +0.020%**);
peaks **97.2577% / 96.4571%** do not establish a consistent improvement.
Both runs complete with zero capture/stream/console errors and USB-drop/ISR-log
counters. Restore the original scheduler state. Event/gate-deadline caching is
a separate experiment requiring complete invalidation. Prior breaches,
console-input attribution, capacity/soak, runtime-memory, physical/listening
and active-import gates remain open.

**2026-09-28 tanf range-reduction placement — rejected, gate still partial:**
[Linked placement, startup audits and paired evidence](callback-performance-log.md#2026-09-28--tanf-range-reduction-code-in-itcm)
record 51 passing focused tests and three builds. Mean callback cycles rise
**0.177% / 0.192%** for 608 more ITCM bytes. Peaks are **97.3700% / 87.6548%**,
but the worst is essentially unchanged from the reference's 97.6894%; two
short screens do not establish dependable worst-case headroom. Both runs have
zero capture/stream/console errors and USB-drop/ISR-log counters. Restore only
the range helper to QSPI; accepted wrapper/kernel placement remains. Large-angle
paths are unmeasured. Prior breaches, console-input attribution, capacity/soak,
runtime-memory, physical/listening and active-import gates remain open.

**2026-09-28 cutoff exp2 mapping — rejected, gate still partial:**
[Numerical sweep, image identities and fresh controls](callback-performance-log.md#2026-09-28--cutoff-lock-exp2-mapping)
record eight passing tests and three builds. Candidate means are effectively
flat (**-0.001% / +0.011%**) against fresh controls; peaks **88.4102% / 95.4675%**
versus **88.0421% / 96.8946%** change in opposite directions. All four screens
have zero capture/stream/console errors and USB-drop/ISR-log counters. Restore
the original cutoff mapping; host numerical coverage does not establish physical
response/listening acceptance. Earlier breaches, console-input attribution,
capacity/soak, runtime-memory, physical/listening and active-import gates remain open.

**2026-09-28 modulation exponential polynomial — rejected, gate still partial:**
[Numerical/placement evidence, identities and paired measurements](callback-performance-log.md#2026-09-28--scalar-modulation-exponential-polynomial)
record 136 passing focused tests and three startup-audited builds. Means rise
**0.280% / 0.285%**, with mixed peaks **95.5652% / 90.8067%**. Numerical sweeps
meet the existing 1.2e-7 bound; this does not establish target-wide numerical or
listening acceptance. Both screens have zero capture/stream/console errors and
USB-drop/ISR-log counters. Restore libm and retain its accepted ITCM table.
Earlier breaches, console-input attribution, capacity/soak, runtime-memory,
physical/listening and active-import gates remain open.

**2026-09-28 bounded sine polynomial — rejected, gate still partial:**
[Numerical bounds, linked placement, identities and timing](callback-performance-log.md#2026-09-28--bounded-lfo-sine-polynomial)
record 140 passing focused tests and three startup-audited builds. Means rise
**0.307% / 0.311%** for 208 more ITCM bytes; peaks **96.9169% / 94.3725%** show
no consistent improvement. Both screens have zero capture/stream/console errors
and USB-drop/ISR-log counters. Restore CMSIS and retain its accepted ITCM table.
The numerical sweep does not replace listening or full-load validation. Earlier
breaches, console-input attribution, capacity/soak, runtime-memory, physical/
listening and active-import gates remain open.

**2026-09-28 Mono capacity count — rejected, gate still partial:**
[Ownership, linked code, identities and matched comparisons](callback-performance-log.md#2026-09-28--mono-held-key-capacity-count)
record 22 passing focused tests and three builds without static RAM growth.
Callback means rise 0.163% / 0.169%; the worst peak rises from 96.15% to 97.78%.
Both screens complete MIDI bursts, file cycling and 20-second internal capture
with sampled/final counters zero. The candidate is restored. Full 64-key ledger
behavior is host-tested only; this workload does not fill that ledger. A future
full-ledger timing comparison needs matched controls. Earlier breaches and all
full-load, physical/listening and active-import acceptance remain open.

**2026-09-28 LFO sample-rate limits cache — rejected, gate still partial:**
[Ownership, linked code, identities and pitch-follow comparisons](callback-performance-log.md#2026-09-28--voice-lfo-sample-rate-limits-cache)
record 121 passing focused tests and three builds. With pitch-follow verified
ON in every LFO, means rise **0.174% / 0.193%**. Peaks **88.7858% / 95.9194%**
are both lower, but worst-case headroom is effectively unchanged from 96.1458%.
All four candidate/reference screens have zero capture/stream/console errors
and USB-drop/ISR-log counters. Restore the cache implementation; retain the
optional benchmark flag with default OFF. Earlier breaches, console-input
attribution, capacity/soak, runtime-memory, physical/listening and active-import
gates remain open.

**2026-09-28 committed release summary — rejected, gate still partial:**
[Ownership, boundary tests, identities and timing](callback-performance-log.md#2026-09-28--committed-sequence-release-summary)
record 65 passing focused tests and three builds without static RAM growth.
Means rise **1.559% / 1.554%**; peaks rise to **98.2340% / 98.5704%**. Both
screens complete bursts, file cycling and internal capture with zero sampled/
final error counters. Restore the row scan. Pending edits must remain inaudible
until their existing commit boundary in any future summary. Earlier breaches
and all full-load, physical/listening and active-import acceptance remain open.

**2026-09-28 inline LFO idle paths — rejected, gate still partial:**
[Scope, linked code, identities and fresh controls](callback-performance-log.md#2026-09-28--inline-voice-lfo-idle-paths)
record 121 passing focused tests and three builds. Means rise **0.166% / 0.164%**
against fresh controls; peaks **94.6290% / 97.0325%** have opposing changes.
All four screens complete bursts, file cycling and internal capture with zero
sampled/final error counters. The supported workload uses enabled LFOs, not a
user Off mode. Restore the existing ITCM Advance. Earlier breaches and all
full-load, physical/listening and active-import acceptance remain open.

**2026-09-28 guarded arp insertion — rejected, gate still partial:**
[Ordering contract, linked code, identities and timing](callback-performance-log.md#2026-09-28--bounded-arp-insertion-with-original-tie-ordering)
record 43 passing focused tests and three builds. Means rise **0.442% / 0.429%**;
peaks **91.7223% / 91.4935%** improve the observed worst but have mixed paired
changes. Both screens complete bursts, file cycling and internal capture with
zero sampled/final counters. Restore the existing sort. Full 64+16 event bounds
are host-tested, not measured with sixteen active arps on device. Any future
burst comparison must preserve equal-key admission order and use matched
controls. Earlier breaches and all full-load, physical/listening and active-
import acceptance remain open.

**2026-09-28 arpeggiator order cache — rejected, gate still partial:**
[Invalidation, linked state, identities and timing](callback-performance-log.md#2026-09-28--cached-arpeggiator-pitch-ordering)
record 43 passing focused tests and three builds. Means rise **0.081% / 0.063%**;
peaks **94.7298% / 87.6485%** are slightly lower, without dependable tail
qualification. Both screens complete bursts, file cycling and internal capture
with zero sampled/final counters. Restore the original sort. The workload uses
one active arp; any full-chord/sixteen-arp comparison needs matched controls.
Earlier breaches and all full-load, physical/listening and active-import
acceptance remain open.

**2026-09-28 primary-event deadlines — rejected, gate still partial:**
[Mapping rules, linked code, identities and timing](callback-performance-log.md#2026-09-28--cached-primary-event-frame-deadlines)
record 110 passing focused tests and three builds. Means improve **0.185% /
0.187%**, but both paired peaks worsen to **97.7133% / 91.6675%**. Restore
original scheduling. Both clean screens finish bursts, file cycling and capture
with zero sampled/final counters. An earlier untimed setup dropped five console
input bytes; its failed capture/counters are preserved separately. Any revisit
must compare bursts and external-MIDI-servo timing as well as internal-clock
means. Earlier breaches, console-input attribution and all full-load,
physical/listening and active-import acceptance remain open.

**2026-09-28 voice gate deadlines — rejected, gate still partial:**
[Ownership, linked state, identities and melodic timing](callback-performance-log.md#2026-09-28--cached-voice-gate-deadlines)
record 230 passing focused tests and three builds. Fresh controls use two
four-lane Poly Tracks with 96-tick gates, rather than ungated drum rows.
Candidate means rise **0.719% / 0.720%**, with worse paired peaks **93.4783% /
94.5731%**. All four screens complete bursts, file cycling and capture with
zero sampled/final counters. Restore original gate calculations and DTCM
usage. Exact release timing is host-tested; external MIDI timing and all
full-load, physical/listening and active-import acceptance remain open.

**2026-09-28 prepared source fades — rejected, gate still partial:**
[Rate/lock semantics, ARM layouts, identities and timing](callback-performance-log.md#2026-09-28--foreground-source-fade-frame-preparation)
record 307 Daisy and six shared tests plus three builds. Fresh controls show
mean regressions **1.494% / 1.536%**; lower observed peaks **96.8554% / 87.2685%**
do not qualify reliable tail savings. All four screens finish bursts, file
cycling and capture with zero sampled/final counters. Restore callback
conversion and original 312-byte records. The measured workload has active
crossfades and zero fade-in/out; any revisit after record compaction needs both
ordinary and fade-enabled comparisons. Earlier breaches and all full-load,
physical/listening, external-MIDI and active-import acceptance remain open.

**2026-09-28 compact prepared zones — rejected, gate still partial:**
[Ownership, equivalence, ARM layouts and matched timing](callback-performance-log.md#2026-09-28--compact-prepared-zone-records)
record 292 focused tests and three builds. Four maps save 799,744 SDRAM bytes,
but means rise **1.553% / 1.559%**. Observed peaks **92.3073% / 93.1817%**
do not establish reliable tail savings. Both screens complete bursts, file
cycling and capture with zero sampled/final counters. Restore original records;
direct output accumulation remains active. Any record-split revisit must avoid
the extra full-template/source copy and repeat timing before adding derived DSP
state. Earlier breaches and all full-load, physical/listening, external-MIDI
and active-import acceptance remain open.

**2026-09-28 typed compact composition — rejected, gate still partial:**
[Typed ownership, linked copies, identities and fresh controls](callback-performance-log.md#2026-09-28--typed-compact-trigger-composition)
record all 976 Daisy tests passing and three builds. Four maps save 814,080
SDRAM bytes, but means rise **0.974% / 0.961%** and paired peaks are mixed
(**86.6388% / 90.7575%** versus **97.9406% / 85.5121%**). All four screens
finish bursts, file cycling and capture with zero sampled/final counters.
Restore original records; direct accumulation remains active. The one-layer
workload does not qualify full-zone pressure, and zero stream underruns/internal
recording do not establish output continuity. Earlier breaches, independent
output capture/listening, external-MIDI, full-load/soak and active-import gates
remain open.

**2026-09-29 sample-memory diagnostic — gate still partial:**
The [byte-controlled source comparison](callback-performance-log.md#2026-09-29--byte-controlled-resident-sample-memory-comparison)
passes four interleaved 90-second screens and 998 Daisy tests. SRAM reduces
mean about 0.54%, but peaks remain 86.90% / 86.58%. The diagnostic reserves and
copies one 512-frame fixture per boot; it is not retained as a production cache.
No new SSL acquisition was made. Output continuity, the provisional D2 fault,
longer/full load, physical listening and complete HV-019 acceptance stay open.

**2026-09-29 batch grouping/frame arithmetic — gate still partial:**
The [integrated independent trials](callback-performance-log.md#2026-09-29--owned-batch-group-cache-and-integrated-exact-frame-arithmetic)
pass four 90-second screens. Group-cache peaks are 83.89% / 84.89%; exact-frame
peaks are 75.05% / 88.86%. No candidate reaches repeatable sub-80% peaks, and
neither is adopted. Combined/longer timing, output capture, the provisional
SRAM fault, listening and full capacity acceptance remain open.

**2026-09-29 source reset/cache retention — rejected, gate still partial:**
The [independent reset/memo trials](callback-performance-log.md#2026-09-29--source-reset-and-retained-exponent-cache-trials)
pass four 90-second screens and 998 Daisy tests per candidate. Peaks remain
86.9–88.7%, with negligible mean change. Original behavior is restored; there
is no new independent output acquisition. Longer/full load, output continuity,
physical listening and the provisional SRAM fault remain unresolved.

**2026-09-29 render-offset trial — rejected, gate still partial:**
The [loop-start comparison](callback-performance-log.md#2026-09-29--starting-the-render-loop-at-the-active-offset-rejected)
passes 997 Daisy tests and two workload screens, but mean rises about 5.04%
and peaks are 92.00% / 79.70%. Original code is restored. No output acquisition
was made; the 80% target and complete output/listening/capacity gates stay open.

**2026-09-29 combined burst trial — gate still partial:**
The [group-cache/exact-frame combination](callback-performance-log.md#2026-09-29--combined-group-cache-and-exact-frame-arithmetic-not-retained)
passes 998 Daisy / 514 shared tests and two workload screens. Peaks remain
86.65% / 83.10%, with no mean gain. It is not retained; longer/full load,
independent output, physical listening and the provisional SRAM fault stay open.

**2026-09-29 runtime-helper placement — promising short pair, gate partial:**
The [matched runtime-helper comparison](callback-performance-log.md#2026-09-29--address-controlled-runtime-helper-sram-placement)
reduces mean about 0.33% and repeats at 75.30% / 75.66% peaks. The padded
diagnostic is not adopted: integrated and longer-load timing, independent
output, the provisional SRAM fault and full capacity/listening gates remain
open. The initially unsafe shared constructor dependency was excluded before
any flash; retain the startup and narrow unwind-descriptor constraints.

**2026-09-29 two-body ITCM trial — not retained, gate partial:**
The [matched live-batch placement](callback-performance-log.md#2026-09-29--matched-two-body-live-batch-itcm-placement-not-retained)
passes four workload screens and all build/address checks. Mean changes only
about -0.03%, and candidate peaks remain 82.81% / 94.18%. The layout is not
retained. Independent output, longer/full load, listening and full HV-019
acceptance remain open.

**2026-09-29 integrated runtime helpers — partial gain, gate open:**
The [unpadded retest](callback-performance-log.md#2026-09-29--integrated-runtime-helper-placement-partial-gain)
passes two screens at 74.96% / 85.68% peaks, with about 0.61% lower mean than
the earlier D2 pair. This does not qualify the 80% target. No SSL acquisition
was made; the debugger fault, independent output, longer/full load and human
listening remain open. Placement is still provisional.

**2026-09-29 specialized render loops — longer qualification fails target:**
The [Mono/stereo specialization](callback-performance-log.md#2026-09-29--specialized-monostereo-sample-loops)
passes 998 Daisy tests and two short screens at 74.66% / 74.75%, but a fresh
600-second run reaches 86.37%. Seven of 600,000 inner callbacks are >=80%,
none overruns; all 120 windows are present and workload assertions pass.
The additional 4.2 KiB of ITCM is not adopted on this evidence. No independent
output capture was made; the debugger fault, output, full capacity and human
listening gates remain open. Continue with longer burst attribution.

**2026-09-29 longer burst attribution — diagnostic evidence, gate open:**
The [600-second focused capture](callback-performance-log.md#2026-09-29--longer-focused-burst-attribution)
passes 895 bursts, nine Pattern cycles and all 120 timing windows. Eleven
selected >=80% callbacks contain 19/35 admissions and 12/16 starts, with no
recorded IRQ overlap; the worst inner callback is 458,008 cycles. Detail timing
does not qualify normal-image capacity. Output, debugger fault, full-load and
human listening checks remain open.

**2026-09-29 debugger controls — original fault remains unresolved:**
The [matched attach/halt/read/resume checks](callback-performance-log.md#2026-09-29--debugger-sequence-control-and-sram-readback-repeat)
complete five times on the unchanged image and five times on the provisional
SRAM image. Both respond after each resume; all five SRAM code dumps match the
ELF. A control-side probe connection failure succeeds on retry. The original
UNALIGNED fault neither recurs nor gains a demonstrated cause; recovery and
full hardware acceptance remain open.

**2026-09-29 held-key bitmap — rejected, gate open:**
The [free-slot bitmap](callback-performance-log.md#2026-09-29--held-key-free-slot-bitmap-rejected)
passes 999 tests and both 90-second screens, but mean rises about 1.07% and
peaks remain 88.51% / 87.54%. Original scans are restored. No independent output
capture was made; peak margin, recovery, full load and human listening stay open.

**2026-09-29 held-policy reuse — rejected, gate open:**
The [immutable policy cache](callback-performance-log.md#2026-09-29--immutable-held-policy-reuse-rejected)
passes 998 tests and both 90-second screens, but mean is unchanged and peaks
remain 89.71% / 90.05%. Original lookup is restored. No output acquisition
was made; peak margin, recovery, full load and human listening remain open.

**2026-09-29 combined burst candidate — target unmet:**
The [group/render/runtime combination](callback-performance-log.md#2026-09-29--combined-group-cache-specialized-render-and-runtime-placement)
passes 999 tests and both short screens. Mean improves about 1.27% versus the
provisional D2 pair, but peaks are 74.24% / 81.93%; no longer qualification or
SSL acquisition follows this pair. Recovery, output and full acceptance remain open.

**2026-09-29 cached validation — not retained:**
The [private proof reuse](callback-performance-log.md#2026-09-29--reusing-private-batch-validation-not-retained)
passes 999 tests and both short screens, but mean rises about 0.44% against the
group-cache comparison and peaks remain 86.60% / 85.55%. No output acquisition
was made. Independent output, recovery and full capacity remain open.

**2026-09-29 validation-cache combination — not retained:**
The [combined proof-cache trial](callback-performance-log.md#2026-09-29--validation-cache-combination-not-retained)
passes 1,000 tests and both short screens but peaks at 73.86% / 83.87%. Mean
changes only -0.09% against the preceding combination. No independent output
capture was made; longer capacity, output, recovery and listening remain open.

**2026-09-29 matched prefetch — qualification failed:**
The [PLD/NOP comparison](callback-performance-log.md#2026-09-29--address-matched-next-layer-prefetch-target-failed)
keeps all addresses fixed and passes 997 tests. Short PLD peaks are 76.76% /
76.72%, but fresh longer qualification reaches 91.01% and is deliberately
interrupted after the target failure. Saved evidence has 43 complete windows /
215,000 inner calls, two >=80% and one >=90% callback, no >100% callbacks and
zero sampled SD underruns/drops. This is not a completed ten-minute soak.
Hints are not retained; independent output, recovery and full acceptance remain open.

**2026-09-29 deferred DSP — isolated candidate not retained:**
The [owned pending-DSP experiment and address-matched control](callback-performance-log.md#2026-09-29--deferred-voice-dsp-with-an-address-matched-eager-control)
pass 999 host tests, three device builds and all four short workload screens.
Deferred peaks are 81.25% / 86.30%, eager 88.46% / 87.87%; mean is unchanged
and >=80% counts are four versus three. Extra state consumes 2,760 DTCM bytes.
This does not establish repeatable headroom; no matching SSL capture or longer
qualification is claimed. Exact image identities, erase-error/retry evidence and
all workload/window counts are in the linked record. Combined/accepted-placement
trials, recovery, output/listening and full capacity acceptance remain open.

**2026-09-29 deferred combination — not retained:**
The [combined pending-DSP trial](callback-performance-log.md#2026-09-29--deferred-dsp-combined-with-grouping-render-and-runtime-changes)
passes 1,001 tests and both complete short workloads, but outer peaks are 81.62%
/ 80.93%. Mean rises about 0.18% versus the combination without pending DSP.
No longer qualification or matching output capture is claimed; recovery,
accepted-placement testing, output/listening and full capacity remain open.

**2026-09-29 accepted-placement deferred DSP — rejected:**
The [accepted-placement pair](callback-performance-log.md#2026-09-29--deferred-dsp-on-accepted-placement-not-retained)
passes both complete workloads but peaks at 83.06% / 99.66%, with mean about
0.38% higher than the accepted reference. Eleven inner calls reach >=80%, three
reach >=90%, none exceed budget; SD underruns/drops and missing windows remain
zero. The candidate is not retained. Accepted source is restored and its three
binaries reproduce prior reference hashes; final detailed attribution/device
restoration are separate. Output/listening, recovery and full capacity stay open.

**2026-09-29 final attribution and accepted-image restoration:**
The [final diagnostic and iteration decision](callback-performance-log.md#2026-09-29--final-deferred-dsp-attribution-and-iteration-decision)
confirm eight skipped DSP setups in the worst selected callback, with admission,
queue and rendering costs still dominant. The detailed image reaches 102.76%
and one over-budget callback; no independent output capture was made on it.
The concrete experiment round is exhausted without repeated <80% acceptance.
All 997 accepted-source tests and three builds pass; restore normal image
`0750670d5d0a2110b560fdb43962bae2573ec5a604595ec5e4522ab1f953d33d`.
Both boards pass readiness and task loggers stop afterward. This restoration is
not a new capacity run. The accepted reference's recorded peaks remain 98.68%
/ 98.76%. Keep full capacity/soak, earlier partial-block attribution, listening
and the original SRAM/debugger fault open; do not adopt archived experiments.

**2026-09-29 user acceptance — combined candidate retained:**
The user accepts **81.62% / 80.93%** as sufficient and requests the exact combined
candidate be committed. This supersedes the rejection/restoration decisions
above for that bundle. [Retained components, identities and evidence](callback-optimization-notes.md)
remain explicit; the original two short screens are not relabeled as longer
qualification. Profile SHA256:
`435ea62f2b9fab241db645207ea0919dcda4c3f9e4dcfcaf9ac24c4fbb684147`;
normal SHA256:
`ee5c8febfd6805323dbe55539434243d671a2de7eccf2a57710f78e8f08a9703`.
Keep the unreproduced SRAM/debugger fault, longer/mixed capacity and soak,
exact-image output checks, earlier partial-block findings and listening open.
The clean SSL capture on the prefetch image does not qualify this bundle.
Continuation is authorized; none of these validation checks is marked passed.

**2026-09-29 independent SSL acquisition — partial pass:**
The [idle and loaded output checks](callback-performance-log.md#2026-09-29--independent-ssl-output-check-after-prefetch-trial)
record zero detected suspect events over 20 seconds idle and 330 seconds bracketing
186.054 seconds of the complete workload. Direct ALSA capture returns exact frame
counts, no errors/overruns or clipping; all 275 bursts, three Pattern cycles and
960,000 recording frames pass. Daisy diagnostic image SHA256 is
`ce70f416be0d37192ba2920109e1b3051cff1d71bb5fbfffd1f76561f59b6c02`;
ESP reports 0.5.0 / Sep 22 2026 23:07:33 / ELF prefix `64237e057`.
The final-left-channel probe bypasses the musical mix. Threshold/sensitivity,
excluded edges and the earlier synthetic eight-frame miss limit this result;
earlier physical partial-block findings are not explained or closed. Peak timing
is 88.67%, so capacity, longer qualification, listening and full acceptance remain
open. Exact setup, identities and evidence are in the linked performance record.
