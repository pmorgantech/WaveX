# WaveX Testing Guide

Run and extend the firmware tests from the devcontainer. This guide owns test
commands, regression-test rules, coverage limits and open test work. Phase
gates and hardware acceptance remain in [roadmap.md](roadmap.md).

## Contents

- [Prerequisites and commands](#prerequisites-and-commands)
- [What the suites exercise](#what-the-suites-exercise)
- [Writing meaningful regressions](#writing-meaningful-regressions)
- [LVGL widget tests](#lvgl-widget-tests)
- [Coverage and open work](#coverage-and-open-work)
- [Hardware verification](#hardware-verification)

## Prerequisites and commands

Use `./devcontainer.sh` from the repository root. Initialize the tracked
submodules first; GoogleTest is vendored under
`firmware/shared/tests/_deps/googletest-src` and reused by all suites.
See the [project README](../README.md) for container setup.

From the container's `/workspaces/WaveX`:

```bash
make test -j$(nproc)           # shared, Daisy and ESP32 host tests
make test-shared -j$(nproc)
make test-daisy -j$(nproc)
make test-esp32 -j$(nproc)
make test-asan -j$(nproc)      # AddressSanitizer + UndefinedBehaviorSanitizer
make test-clean -j$(nproc)
```

Sanitizer builds use separate `build-asan/` directories. Run them for
changes to indexing, parsing, pointer lifetime or source playback regions.
A passing value assertion can hide an out-of-bounds read.

For a focused executable, configure the owning suite explicitly after adding
a test file; its CMake glob is evaluated at configure time:

```bash
cmake -S firmware/shared/tests -B firmware/shared/tests/build
cmake --build firmware/shared/tests/build --target wav_header_parser_test --parallel $(nproc)
ctest --test-dir firmware/shared/tests/build -R WavHeaderParser --output-on-failure
```

Use `ctest --test-dir <build-dir> -N` to inspect the discovered test names,
or run `<build-dir>/bin/<test-name> --gtest_filter=Suite.Case`. All three
host trees compile first-party code as C++17. They do not cross-compile the
device images.

For a separate sanitizer experiment, configure another build directory with
`-DWAVEX_TEST_SANITIZE=address` or `=thread`. TSan and ASan are separate
runs. A sanitizer that fails to start has not validated the tests.

## What the suites exercise

| Suite | Production behavior covered | Boundaries replaced or omitted |
|---|---|---|
| Shared | UART/fixed-packet framing and CRC, sequence tracking, protocol round trips, WAV/WXCF/WXI parsing, sample registry, MIDI and shared control math | In-memory file readers; no serial peripheral or real SD |
| Daisy | Voice rendering/envelopes/filter, instrument resolution, sequencer and tempo cores, allocators, CV laws, browsing and message dispatch | FatFs/board boundaries mocked; full audio callback and UART/DMA drivers remain HAL-bound |
| ESP32 | Packet routing and listener delivery, application init flow, file browsing, waveform cache/fetch/panel state, panel-key model | FreeRTOS/IDF and most LVGL calls mocked; complete UI task and page lifecycle are not executed |
| ESP32 widget | Waveform pixels rendered with the real vendored LVGL software renderer | Memory-backed display; no MIPI, PPA, touch driver or real panel |

Inspect the owning `tests/CMakeLists.txt` and each test's linked sources
before claiming coverage. A dispatch mock proves the command reached its
boundary; it does not prove that the real loader, callback or driver handled
it correctly. The shared and Daisy `tests/integration/` directories do
not themselves provide end-to-end coverage merely by existing.

The audit baseline on 2026-09-06 passed 287 shared, 463 Daisy and 207 ESP32
cases (957 total). This is a reproducible baseline, not a coverage percentage
or a hardware result. Fix-specific validation belongs in the change's commit
and changelog.

## Writing meaningful regressions

A regression must fail against the pre-fix production implementation. Keep
new tests present, substitute only the old implementation in an isolated
scratch checkout, rebuild the focused target and observe the intended
failure. Restore and rerun the fixed implementation. Do not overwrite an
active shared checkout while another worker is using it.

For HAL-bound defects, document the untested boundary and the exact bench
check needed. A test of a copied algorithm or a mock replacing the broken
method is not evidence for that fix.

Use these rules:

- Test observable contracts: a rejected packet reaches no handler, a failed
  load preserves the current binding, a freed allocation cannot still be
  referenced, a stale response cannot replace a newer request.
- Cover normal operation and failure transitions: empty, exact boundary,
  truncated, overflow, full queue, timeout, retry, replacement and teardown.
- Use exact-sized malformed buffers with ASan. Padding every short input to
  maximum size masks the overread being tested.
- Assert all material fields with distinct values in round-trip tests;
  default-zero fields do not catch swaps or omitted serialization.
- Mock hardware I/O, not the production behavior under investigation.
  A mock must model the failure or concurrency property its test claims.
- Keep test names explicit and fixtures independent. Reconfigure CMake for
  new `*_test.cpp` files; check discovery before treating a new file as run.
- Keep tests for compiled-out SPI and forward-built formats. Delete tests
  only when their production code is removed.

The default ESP32 mocks are useful for deterministic dispatch/value tests,
but do not emulate the complete FreeRTOS scheduler or SMP interleavings.
Concurrency tests need real host synchronization at the tested boundary.

## LVGL widget tests

`firmware/esp32/tests/widget/` renders real LVGL into a memory buffer.
Use it for leaf widgets before declaring rendering untestable on the host.

The widget CMake directory clears inherited include paths so the ordinary
suite's stub `mocks/lvgl.h` cannot shadow the real library. Keep this
separation when adding widget targets.

Measure structural relationships, not palette choices: a loud channel
should occupy more pixels than a silent channel; lane clipping should
preserve separation; strip rendering should match a whole-screen render.
Counting rows containing ink is insufficient when the grid crosses every row.
Mutation-check the relevant property, for example by swapping channel lanes
and confirming the stereo tests fail.

Complete page tests still need their `main` dependencies and lifecycle
modeled. Leaf-widget success does not validate navigation, listener teardown,
touch coordinates or rendering time on the panel.

## Coverage and open work

Prioritize defect classes over line counts. The previous >80% core / >60%
hardware numbers were goals, not measured results. No repository-wide
coverage percentage is established by `make test`.

Outstanding work:

- Expand exact-sized payload sweeps through the **real** ESP32 packet
  handlers and shared parsers. Assert both bounds safety and no dispatch on
  invalid input. Error-handler tests must not override the handler they
  claim to exercise.
- Stress listener registration/removal and complete snapshot handoffs with
  real synchronization under TSan. Check allocation-failure behavior
  independently of the normal mutex mock.
- Extract the HAL-free streaming ring from `audio_engine.cpp` when working
  in that path, then stress producer/consumer wrap, reset and shutdown.
  Host memory-model checks do not prove M7 interrupt/cache correctness.
- Add randomized voice-region properties with guarded storage: reads stay
  inside the selected source, interpolation does not cross trim bounds,
  phase remains valid, and initialization restores every voice.
- Exercise navigation/input with realistic page lifecycle boundaries.
  Use on-target assertions or focused architectural checks for LVGL call
  provenance; value-only tests cannot prove task ownership.
- Keep full `audio_engine.cpp` and `daisy_uart_link.cpp` listed as gaps.
  Their excluded `audio_engine_test.cpp` and `daisy_uart_link_test.cpp`
  placeholders are not executed coverage.

Concrete discovered firmware bugs are tracked once in
[roadmap.md](roadmap.md#firmware-audit-remediation--2026-09-06);
do not duplicate their task status here.

## Hardware verification

Use [hardware-validation.md](hardware-validation.md) for the pending bench
checklist and per-case results. Add or update an entry whenever implemented
work reaches a physical gate; record setup, pass criteria and blockers in the
same change. After a run, record image identities and evidence there, then
update the corresponding roadmap gate if all of its criteria passed.

`make test-hil` drives the boards' acknowledged debug consoles, with
`make logs-start` providing serial logs. See
[debug-harness-and-hil.md](features/debug-harness-and-hil.md) for setup,
commands and transcripts. Missing boards cause skips: an all-skipped run is
not a passing hardware gate.

### Resident sampler capture and reconstruction

With matching firmware, loggers and the short PCM16 WAV fixture on the card,
run inside the devcontainer:

```bash
python3 -m pytest -v tests/hil/test_sample_process.py
```

The six cases cover EII/Emax/DSS-1/Mirage publication, three injected keyboard
pitches while another Track holds the unchanged looping source, separate
Save/reload and Undo, independent oscillator reconstruction, sound Revert and
Held Instrument recall. Tests replace the bench's resident bindings and loop
metadata, leave uniquely named sample/Voice copies, and preserve source
WAVs/sidecars. They do not establish physical controls, listening, reboot/SD
recovery or a complete performance gate; retain [HV-043](hardware-validation.md#hv-043--eii-offline-preparation-and-tagging).

For matched timing, `bench_stereo_channels.py --prepare-eii` converts and saves
the selected source during setup. It must fit source, destination and Undo in
sample RAM, and have more than eleven seconds after conversion. `--playback 0`
selects Interpolated and `--playback 1` Held on the oscillator of every active
Track, with frontend readbacks. Omit this option on a pre-Held baseline image.
Keep all other parameters and material matched. `--render-under-load` accepts
a capture operation from [`protocol.h`](../firmware/shared/spi_protocol/protocol.h)
and publishes on Track 1 after 75 seconds; use a run longer than 90 seconds.
Process deliberately closes singleton SD audition, which the harness restarts
after completion. This screens resident playback contention, not uninterrupted
streaming through a render. Preserve image hashes, raw captures and partial
results; short screens cannot replace ten-minute/soak acceptance.

### Project, Pattern and Voice save/load

With both current firmware images loaded, the serial loggers running, and a
backed-up card containing the two short default WAV fixtures, run inside the
devcontainer:

```bash
/usr/bin/python3 -m pytest -v tests/hil/test_project_files.py \
  tests/hil/test_pattern_files.py tests/hil/test_instrument_lfos.py \
  --junitxml=logs/save-load-hil.xml
```

The Project test replaces the live bench session and leaves a new empty
session. All saves use unique names; earlier files and source WAVs remain
untouched. Override fixture paths with `--hil-sample` and `--hil-sample2`.
The tests leave their Project/Voice/Pattern copies on the card for
inspection. Keep the JUnit report and `logs/hil-*.log` transcript with the
flashed image hashes.

Coverage includes Project Save/New/Load, cancelled confirmation, duplicate
names, missing-file preservation, Track MIDI/mix/master settings, hidden
Pattern steps and groove, session-owned tempo for standalone Pattern loads,
and both Voice LFOs including 0.01/100 Hz and 3/16. The UI case also
exercises LFO tab entry, preview, Apply/Revert and WXI recall. These checks
cover subsets of HV-003, HV-007 and HV-015; reboot, power interruption, nearly
full cards, analog sound quality and callback/soak measurements remain open.
No card formatting occurs in this suite.

### Bank files and import

With both current debug firmware images and serial loggers running, execute:

```bash
/usr/bin/python3 -m pytest -v tests/hil/test_bank_files.py \
  -o junit_family=xunit1 --junitxml=logs/bank-hil.xml
```

This replaces the live bench session and creates uniquely named `.wxb` files.
Passing tests remove their new HIL artifacts; failed tests retain them for
diagnosis ([cleanup policy](features/debug-harness-and-hil.md#hil-card-cleanup)).
It uses the same `--hil-sample`/`--hil-sample2` WAV fixtures as the
save/load suite above. A Bank stores the whole Voice and Preset Pools or a
selected subset (Bank 4.0, Stage 7c). The first test exercises New and Save as Bank
(the whole set) from the Banks grid, then Add selected of a Bank Preset: its Voice is copied into a free Voice
slot, the Preset takes the first free number and the moved-Preset message names it,
while the working Presets, both Tracks and a held voice are unchanged and a repeat
Add reuses the resident samples. It then checks Replace selected (the confirmation
names the Track, which keeps its Preset slot number), Save copy, and duplicate-name
and missing-file isolation. The second test runs Replace complete set and checks
that every Track still reads the same Preset name; a third exports a marked subset
and the whole set from the Presets page. `test_project_bank.py` and
`test_project_files.py` cover the Project's `sounds.wxb` and the Save / Discard /
Cancel flow. (Program Change selects resident
Preset slots; its HIL coverage awaits a Preset-slot console readback.) The cases
are written against the host-tested pages and have not yet run on hardware.
This does not replace DIN/USB cable, DAW or jitter checks.

JUnit properties retain each accepted job's `BANKSTATS` counters and UI wall
completion time. Preserve the JUnit report, `logs/hil-*.log`, image hashes and
card identity with results in HV-016. A sparse one-zone Bank is a functional
regression fixture, not a full-Bank performance or power-loss gate. Unchanged
reported underrun counts and retained voices do not establish audible continuity
or callback headroom; DWT, clock-jitter and soak checks remain separate.

### Stereo channels and Project mixing

With both debug consoles logged, the default eight-channel firmware and a
resident-compatible PCM16 stereo WAV on the card, run:

```bash
WAVEX_HIL_STEREO='/Drums/Loops/loop15_3.wav.wav' \
  python3 -m pytest -q tests/hil/test_stereo_channels.py
```

This replaces the live bench session and writes a uniquely named WXI save
copy; it does not alter the source WAV. It checks all five full-budget
mono/stereo combinations, whole-note stealing (including two Mono notes
evicted by one stereo note), next-note Mono changes,
Apply/Revert, WXI recall, Track level/pan/mute and manual mutes across Solo.
Output assertions use the codec-bound digital meters, not a recording of the
analog output. Use a stereo file within the Voice import size limit
(`WAVEX_INST_MAX_RAM_SAMPLE_BYTES`). The tests loop a one-second region
at ten seconds, or the final second for shorter files.

For callback measurements, build/flash the persistent QSPI `-O2` profiling
image using [the performance guide](performance_monitoring.md), then run:

```bash
python3 scripts/bench_stereo_channels.py --stereo 4 --seconds 605 \
  --topology ladder --sample '/Drums/Loops/loop15_3.wav.wav' \
  --image path/to/flashed-daisy.bin --commit SOURCE_COMMIT
python3 scripts/callback_performance.py logs/stereo-4-ladder-TIMESTAMP.log \
  --scenario '4 stereo voices, one oscillator, locks, stream, file cycles' \
  --voices 4 --features-remaining yes
```

`--stereo 0` exercises eight downmixed voices; `--stereo 2` exercises two
stereo plus four downmixed voices. The harness assumes the default channel
budget. Each scenario uses one oscillator, modulation, sequencing, locks,
streaming and periodic new-copy Pattern save/load. It saves device readback,
source-commit attribution, image SHA256 and a separate serial capture in
`logs/`. Supply the exact binary flashed and its source commit; the script
does not verify the target's flash against that file. Avoid other console
clients or log rotation during a run. Restore normal firmware afterward.
These runs do not establish matched before/after performance, analog quality,
physical input timing or the complete Phase 2 gate.

The imported sample binds keyboard Voices, so the default fixture writes note
lane 0 with overlapping 96-tick gates; `--melodic` selects four-note chords.
The JSON records lane count, gate length and benchmark-script SHA-256. Older
default fixtures wrote silent pad triggers: live/arp activity could fill the
voice count while sequencer retrigger pressure was absent. Do not mix those
results with the corrected workload. `--cycle-mixes` keeps the channel budget
continuously filled and excludes arp releases; test arp and injected MIDI bursts
in separate fixed-mix runs.

Add `--pattern-launch-seconds 10` to a fixed-mix run to alternate two copies of
the workload Pattern while playing, then immediately edit a hidden step and
its row. The JSON records each confirmed launch. This option cannot be combined
with `--cycle-mixes`, whose mute layout changes between mixes. For the combined
eight-Mono workload, use `--stereo 0 --seconds 620 --extended-modulation
--lfo-pitch-follow --live-lock-recording --midi-expression --midi-bursts
--arpeggiator --record-source 3 --pattern-launch-seconds 10`. The recording lasts
20 seconds; file save/load runs every minute. Read the recorded durations and
counts rather than assuming every stressor runs continuously.

For the prepared Song-exit handoff, replace `--pattern-launch-seconds 10` with
`--song-exit-seconds 15`. The harness creates a looping Song while stopped,
enters it during the workload, exits through normal Play and immediately edits
the working Pattern. `song_exits` retains confirmed before/after states. Song
exit is a separate fixed-mix scenario; it cannot be combined with Pattern
launches or mix cycling. Detail images expose `song_exit` and `seq_mirror`
stage costs but do not qualify callback capacity.

For distinct resident working sets, repeat `--sample-per-track /card/path.wav`
once per initially active Track (eight paths for `--stereo 0 --cycle-mixes`).
The benchmark rejects duplicate/case-alias paths and requires unique Pool IDs;
it verifies each source's stereo PCM16 stream header and loop region before
timing, then binds each Track to its own sample. Audition uses the first source.
The JSON retains `resident_samples`, source formats and `memory_before_playback`
/ `memory_after_playback` snapshots. A mixed-channel run keeps all eight assets
resident while changing which Tracks sound. Use `--seconds 3665 --cycle-mixes
--mix-seconds 610` for the hour and ten minutes per mix; run Song exits separately.
Layered/chord/preparation recipes are excluded from this mode. See HV-005g.

`tests/hil/test_song_exit.py` separately exercises natural completion across two
distinct Pattern sections, then Stop and Play/Continue from an explicitly selected
second section with an immediately queued hidden-step edit. Its cleanup stops
playback before the Project fixture replaces storage. The host Song suite
also pauses foreground preparation across multiple section boundaries and checks
that stale snapshots cannot release the Project or consume queued edits early.
The loaded benchmark's single-section Song usually uses a prepared buffer;
it does not measure the fallback's physical restart latency. In detailed images,
`song_exit` includes both freeze and adoption scopes, potentially in different
callbacks; selected peak-block totals are not per-exit averages.

The harness uses the current Voice slot/id contract and backend session nonce.
It verifies loop bounds, fades, crossfade and channel selection before timing.
Use an admitted PCM16 stereo fixture; the old song-length default may exceed
the current resident admission limit. Shorter fixtures loop their final second.

Host tests cannot establish real-panel legibility, MIDI/audio latency,
cache/DMA ownership on silicon, CV settling, SD fault recovery, reboot
persistence or zero-underrun behavior. Device compilation also cannot prove
boot or audible output. Record DWT and soak results using
[performance_monitoring.md](performance_monitoring.md) and
[callback-performance-log.md](callback-performance-log.md).

## Related

- [Project principles](project-principles.md)
- [Roadmap and hardware gates](roadmap.md)
- [UI architecture](ui-architecture.md)
- [Daisy real-time guide](daisy_rt_audio_coding_guide.md)
- [ESP32-P4 guide](esp32p4_coding_guide.md)
