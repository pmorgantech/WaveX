# WaveX — Agent Instructions

WaveX is a dual-MCU sampler/groovebox: **ESP32-P4** frontend (ESP-IDF 5.5, LVGL 9, touchscreen UI) and **Daisy Seed / STM32H750** backend (libDaisy, real-time audio engine). Read `README.md` for the project map before touching code.

## Orientation — read before designing, implementing, or reviewing

1. **`docs/project-principles.md`** — WaveX's architectural constitution: why the architecture exists and the decision filter every significant design, implementation, and review must pass. Review findings that invoke it cite the violated principle and a concrete failure mode.
2. **`docs/roadmap.md`** — canonical implementation order (Phases 0–5), current phase, and the test gate for each phase. Always check which phase is active before proposing new work; do not jump ahead of the gate.
3. **`docs/architecture.md`** — single source of truth for system design: product vision, hardware split, real-time/DMA/cache rules (§7), memory layout, open decisions. When code and this doc disagree, code wins for _as-built_ sections, the doc wins for _target design_ sections (each section is labeled).
4. **`docs/features/*.md`** — as-built or target design for specific subsystems (inter-MCU protocol, sequencer, analog voice board, offline sample editing).
5. **`docs/ui-architecture.md`**, **`docs/ui-design-constraints.md`**, **`docs/testing_guide.md`**, **`docs/performance_monitoring.md`**, **`docs/flashing.md`**, **`docs/logging.md`** — working guides for UI, testing, profiling, flashing and debug logging. Load the `lvgl9` project skill as well whenever designing, implementing, or reviewing `firmware/esp32/components/ui/` code.
6. **`docs/daisy_rt_audio_coding_guide.md`** — required guidance for Daisy Seed / STM32H750 / libDaisy / CMSIS-DSP real-time audio code. Load the `daisy` project skill as well whenever designing, implementing, or reviewing code for that platform.
7. **`docs/esp32p4_coding_guide.md`** — required guidance for ESP32-P4 / ESP-IDF embedded code. Load the `esp32p4` project skill as well whenever designing, implementing, or reviewing code for that platform.
8. **Never read or implement from `docs/archive/`.** That directory is gitignored, so it exists only on machines that once held those files — it is not part of the repo and a clone will not have it. Its contents are superseded, carry mutually contradictory hardware claims, or report tests that were never run. Superseded docs are now deleted outright rather than moved there (`docs/roadmap.md` § Cross-Cutting Rules); git history is the archive.
9. **Pin assignments and hardware feature flags are never in prose docs.** They live exclusively in `firmware/shared/config/pin_config.h` and `firmware/shared/config/hardware_config.h`. Do not trust pin tables in commit history or archived docs.

If a task isn't clearly covered by the current roadmap phase or architecture doc, say so and propose where it fits rather than improvising a design.

## Code intelligence

Check for `.codegraph/` at the root of the checkout being edited. When it exists, use CodeGraph
before recursive text search or direct file inspection for symbol, call-path, dependency, impact,
or cross-file architecture questions. Treat this as a required preflight for cross-file code
changes: query the graph first, then inspect only the exact files or non-code content needed to
implement and verify the change.

```bash
codegraph explore "<question or symbol>"
codegraph callers <symbol>
codegraph impact <symbol>
codegraph affected <changed-files>
```

Use `rg`/`rg --files` when no checkout-local graph exists, for docs/non-code searches, or to verify
an edit just made. A nested worktree without its own graph can resolve the parent checkout's stale
index, so never trust an index from another tree. Treat `.codegraph/` as derived data and never
commit it.

Use local source and tests first. Consult current upstream documentation before changing behavior
that depends on an external crate or protocol.

## Data before code

Model the data and its relationships before you write algorithms or implementation.

Do not start coding, refactoring, or inventing helpers until you can state:

- the entities and the fields that actually matter
- how they relate (ownership, identity, cardinality, lifetime)
- which constraints must hold (uniqueness, invariants, valid transitions)
- where the source of truth lives, and what is derived from it

Prefer a clear shape (types, schema, records, graph, tables) that makes the operation obvious. If
the algorithm is doing a lot of work, the model is probably wrong — fix the structure first.

When the existing model is incomplete or inconsistent, stop and correct it (or propose the
correction) before adding logic on top. Do not paper over a bad shape with more code.

## Non-negotiable engineering constraints

1. **The audio callback never blocks.** No SD I/O, no heap allocation, no I2C/SPI transactions, no logging inside the callback.
2. **All bulk data movement is DMA-driven** (audio SAI, SDMMC, inter-MCU SPI, MIPI-DSI) with explicit cache/alignment discipline — see `docs/architecture.md` §7 before writing any DMA-adjacent code.
3. **Sample editing/mangling is offline only.** Any DSP that cannot be guaranteed to finish within the audio block budget runs as a background render job (Daisy main loop), never in the real-time path.
4. **The inter-MCU wire contract is centralized** in `firmware/shared/spi_protocol/protocol.h`, mirrored in `docs/features/inter-mcu-protocol.md`, and covered by round-trip tests. Never hand-roll a competing message format.

## Audio/DSP performance discipline

- The real-time audio path (Daisy, 480 MHz Cortex-M7) is the one part of this codebase where micro-performance is a correctness property, not an optimization. A stable audio path with zero underruns is the product.
- Use **CMSIS-DSP** kernels (`arm_math.h`, e.g. `arm_linear_interp_q15`, biquad/FIR routines) wherever they cover the operation — do not hand-write scalar loops for filtering, interpolation, or FFT work the library already provides efficiently.
- Prefer fixed-point (q15) in the hot audio path where the existing engine already does; don't introduce float conversions in a loop that's currently integer unless profiling shows a real win.
- SDRAM access from the audio callback must be sequential/batched, never random single-word access (see architecture §7.1.3).
- Measure before/after with the DWT cycle counter (`docs/performance_monitoring.md`) for any change touching the audio callback, control tick, or a CMSIS-DSP kernel swap — don't assert a performance win without a number.
- Offline DSP (waveform mangling, time-stretch, pitch-shift, render jobs) still benefits from CMSIS-DSP, but has no hard real-time budget — correctness and audio quality take priority over cycle-shaving there.

## C++ conventions for this embedded target

- Target is bare-metal Cortex-M7 (Daisy) and FreeRTOS/ESP-IDF (ESP32-P4) — assume no OS heap guarantees on Daisy and a constrained one on ESP32.
- **Exceptions and RTTI are disabled on both targets** (`CONFIG_COMPILER_CXX_EXCEPTIONS`/`CXX_RTTI` off on ESP-IDF; equivalent on Daisy). Do not write code that throws, catches, or relies on `dynamic_cast`/`typeid`. Use return codes / status enums / `std::optional` for error signaling.
- No heap allocation in the audio callback or any interrupt context — this includes hidden allocations from `std::vector::push_back` past capacity, `std::string` growth, lambdas that capture by value into `std::function`, etc. Preallocate from the SDRAM allocator (`memory.h`) or use fixed-capacity containers.
- Avoid `<iostream>`/`<sstream>` and other heavyweight STL on-device; prefer the existing logging/metrics facilities.
- Templates and constexpr are fine and encouraged for zero-cost abstraction; avoid patterns that bloat code size unpredictably (heavy recursive template instantiation, excessive `std::variant`/`std::function` in hot paths) without checking the resulting binary size.
- **The same code is built at more than one C++ standard, so target the lowest that will compile it.** The ESP32 device image is `gnu++2b` (pinned explicitly in `firmware/esp32/main/CMakeLists.txt` and `components/ui/CMakeLists.txt` — not inherited from ESP-IDF's default, so a toolchain bump cannot move it silently). **Everything else is C++17**: the Daisy device build (`firmware/daisy/CMakeLists.txt`, raised deliberately from the ARM toolchain's `gnu++14` default because shared logging state uses C++17 inline variables) and all three host test trees (`firmware/{daisy,esp32,shared}/tests/CMakeLists.txt`). Anything under `firmware/shared/` is compiled by all of them, so **shared code must be valid C++17** — `firmware/shared/config/logging_config.h` `static_assert`s on exactly that. Target-specific code may use its own target's standard.
- Follow `.clang-format` for style; run pre-commit (from a devcontainer shell — see "Building and the devcontainer") rather than hand-formatting. Never run `pre-commit install`; hooks are wired through the tracked `.githooks/` directory.

## Versioning and changelog

- NEVER place AI metadata into git commit messages: "Co-Authored-By: Claude Opus 5 <noreply@anthropic.com>"
- **Frontend (ESP32) and backend (Daisy) firmware share one version number**, defined in the single root **[`VERSION`](VERSION)** file (plain `MAJOR.MINOR.PATCH`, no prefix/suffix — required by CMake's `project(... VERSION ...)` parser). Both builds read it:
  - `firmware/daisy/CMakeLists.txt` reads `VERSION` into `project(wavex-daisy VERSION ...)`.
  - `firmware/esp32/CMakeLists.txt` reads `VERSION` into `PROJECT_VER` before the ESP-IDF `project()` call, which embeds it in `esp_app_desc_t`.
  - To bump the version, edit the root `VERSION` file only — never hardcode a version number in either CMakeLists.txt.
- This project follows **[Semantic Versioning](https://semver.org/)** (MAJOR.MINOR.PATCH). Given the project is pre-1.0 during active roadmap phases, breaking changes bump MINOR; treat 1.0.0 as the point where the wire protocol and on-disk formats (kits/patterns/songs, sidecar metadata) are considered stable.
- Maintain **`CHANGELOG.md`** at the repo root following **[Keep a Changelog](https://keepachangelog.com/)** conventions: an `[Unreleased]` section at the top, entries grouped under `Added` / `Changed` / `Fixed` / `Removed`, one dated version section per release.
- Every change with user- or developer-visible impact (new feature, protocol message, behavior change, bug fix) gets a changelog entry in the same commit/PR that makes the change. Pure refactors, formatting, and internal test-only changes don't require an entry.
- Do not bump the version number (the root `VERSION` file) as part of an unrelated change; version bumps are their own deliberate step tied to a release, done together with moving the corresponding `CHANGELOG.md` `[Unreleased]` entries into a new dated version section and tagging `vMAJOR.MINOR.PATCH`.
- `PROTOCOL_VERSION` in `firmware/shared/spi_protocol/protocol.h` is a separate concern — the SPI wire-format version, not the firmware release version. Don't conflate the two.

## Building and the devcontainer

- Full build/flash instructions (prerequisites, individual `idf.py`/`make` commands, debug probes) live in **`README.md`** and **`docs/flashing.md`** — don't duplicate them here. Quick reference: `make all` (both MCUs), `make esp32` / `make daisy` (individually), `make test` (host tests).
- The supported CLI entry point is `./devcontainer.sh` from the repository root. It starts `wavex-devcontainer:latest` with the repository mounted at `/workspaces/WaveX`, USB access enabled, and the serial groups/devices exposed. Build the image first when it is not present: `docker build -t wavex-devcontainer:latest -f .devcontainer/Dockerfile .devcontainer/`. The script requires Docker and, for hardware access, a host user/device setup that permits privileged USB/serial forwarding.
- After cloning or when submodules are missing, run `git submodule update --init --recursive` (or `make setup`) before building. The Daisy libraries and the vendored GoogleTest source are required for reproducible builds/tests.
- **Firmware work happens inside the devcontainer — builds, tests, AND `git commit`** (`.devcontainer/Dockerfile` → image `wavex-devcontainer:latest`). **Hardware CAD is the exception:** run `hardware/Makefile` targets and KiCad/Python IPC tooling on the host with KiCad 10; see [`hardware/AGENTS.md`](hardware/AGENTS.md). Pre-commit and all commits remain container-only. The host toolchain is incomplete (no ESP-IDF env, `arm-none-eabi-gcc` present but the CMake toolchain file needs `CMAKE_C_COMPILER`/`CMAKE_CXX_COMPILER` set explicitly, which only the Daisy wrapper Makefile does correctly), and host-side hook runs leave stale-pathed build caches that then break container builds.
- **Commits are enforced container-only.** `pre-commit` is installed only in the image, and the tracked hook wrapper `.githooks/pre-commit` (wired via `core.hooksPath`, set automatically by `./devcontainer.sh` and the VS Code `postCreateCommand`) blocks any `git commit` where the image's `WAVEX_DEVCONTAINER=1` marker is absent. Commit from a `./devcontainer.sh` shell (it mounts `~/.gitconfig` read-only for identity and a named volume for pre-commit's hook environments), or non-interactively:
  ```bash
  docker run --rm -v "$(pwd)":/workspaces/WaveX -v "$HOME/.gitconfig":/home/petem/.gitconfig:ro \
    -v wavex-precommit-cache:/home/petem/.cache/pre-commit -w /workspaces/WaveX \
    wavex-devcontainer:latest bash -lc 'source /opt/esp/idf/export.sh && git commit ...'
  ```
  `WAVEX_ALLOW_HOST_COMMIT=1` is an emergency escape hatch that commits with **no checks at all** — don't reach for it to save a build cycle.
- The container runs as non-root user `petem` (uid 1000) by default, so bind-mounted build output is owned by the host user — no `chown` workaround needed after a CLI-driven build.
- A shell started by `./devcontainer.sh` is not the VS Code Dev Containers session: source `/opt/esp/idf/export.sh` before invoking `idf.py` directly. The top-level ESP32 Make targets source it themselves; VS Code sessions do so through `postCreateCommand`.
- For a one-off CLI build/test without opening VS Code's Dev Containers UI:
  ```bash
  docker build -t wavex-devcontainer:latest -f .devcontainer/Dockerfile .devcontainer/
  docker run --rm -v "$(pwd)":/workspaces/WaveX -w /workspaces/WaveX wavex-devcontainer:latest \
    bash -lc 'source /opt/esp/idf/export.sh && make all -j$(nproc) && make test'
  ```
  Mount at `/workspaces/WaveX` (matching what VS Code's Dev Containers extension uses) so `build/` CMake caches generated by either path stay compatible — a mismatched mount path leaves stale absolute paths in `CMakeCache.txt` that only surface as a confusing compiler-not-found error; `make clean` / `idf.py fullclean` recovers.
  `source /opt/esp/idf/export.sh` is required in a raw `docker run` even though `PATH`/`IDF_TOOLS_PATH` are already baked into the image, because it also activates the Python venv `idf.py` depends on; VS Code sessions get this for free via `postCreateCommand`.
- **Use `-j$(nproc)`** on `make` invocations (top-level `make all`/`make daisy`, or inside `firmware/daisy`) — GNU Make's jobserver propagates through the nested `$(MAKE)` calls in the Daisy wrapper Makefile automatically. `idf.py build` (ESP32) already parallelizes via ninja without needing an explicit flag.
- `build/` directories are gitignored; if compiles fail immediately with a compiler-not-found or path error, suspect a stale cache left by a build under a different mount path or an older toolchain version, and `make clean`/`idf.py fullclean` before re-investigating.

## Current implementation state and transport

- **Continuation priority (2026-09-21):** the user authorized sampling from both codec input and internal mix, then arpeggiator, then global LFO editing, step-hold locks, eviction feedback and diagnostic counters ahead of capacity/SD remediation. Retain the 85.3713% finding and all physical/capacity/release gates.

- The roadmap is currently in **Phase 2 — Groovebox Core: Sequencer + Pads**. The scheduler and callback trigger path address matching Tracks at each step's MIDI note, with velocity-aware prepared zones. The touch sequencer grid, named Pattern save/load, 16-pad kit editor, Voice editors and held-note sound Apply/Revert path have selected two-board integration coverage. Compact live MIDI admission preserves press identity; saved Voice/Kit and Track polyphony controls include Mono held-key fallback. Melodic rows provide four note lanes, musical gates/holds and step/live recording. Pattern and Project persistence retain the lanes; tempo and Track instruments remain session-owned. Song/Project workflows, parameter locks and MIDI-clock output are implemented as described in the canonical [roadmap](docs/roadmap.md). Callback capacity, physical panel/MIDI integration and full phase gates remain open. Host tests and individual bench checks do not satisfy a whole phase gate.
- **2026-09-21 implementation update:** resident sample editing includes channel selection, stereo Snap/seam checks, playback crossfade and standalone Save/Save As. Instrument modulation includes LFO 1/2 rate destinations (the oscillator-mix destination was retired when the Instrument went to a single oscillator); live Play-control lock recording captures onto the armed Track. UI contrast, header clipping, menu scrolling and diagnostic availability text have been corrected. These features have host and selected two-board checks; physical acceptance remains open in [hardware-validation.md](docs/hardware-validation.md).
- **Sampling/arp implementation (2026-09-21):** codec stereo/left/right and internal post-master capture, audition, WAV/sidecar Save and existing Pool assignment are implemented, as are the Voice arpeggiator and session-global LFO controls. Held-step encoder locks, eviction notices and received-MIDI diagnostic counts are implemented. Selected board workflows do not close physical/listening, recovery, MIDI-clock or full-load gates (HV-030–HV-032). The latest short eight-Mono internal-recording/arp screen reached **86.5040%**, following the earlier **85.3713%** finding; preserve the user's continuation exception without claiming capacity acceptance.
- The live inter-MCU transport is currently **UART**. `WAVEX_SPI_LINK_ENABLED` is `0`, so SPI code is compiled out and UART carries all current traffic, including browse and waveform data. Do not design new behavior around SPI availability without first re-validating the link and updating the architecture/roadmap decision.
- The current analog configuration is **Stage A**: voices mix to the Daisy SAI1 stereo codec and use one shared MCP4728-driven VCF/VCA path. Stage B's TDM8 output and SPI CV backend are compile-time alternatives/stubs for later hardware bring-up; keep Stage A buildable as the fallback.
- The roadmap and architecture distinguish code-complete from hardware-verified work. Clearly report when a change was only host-tested or compile-verified; real-panel rendering, MIDI/audio latency, CV timing, SD streaming, reboot recovery, and zero-underrun soak behavior require hardware tests.

## Testing

- Whenever implemented work reaches a physical validation gate, add or update an entry in [`docs/hardware-validation.md`](docs/hardware-validation.md) in the same change. Include a stable ID, roadmap/design link, setup, actionable steps, pass criteria and any blocker; record hardware results with date, tested image identities and evidence. Leave deferred/unrun checks open, preserve partial results, and update the corresponding roadmap gate only when its complete acceptance criteria pass. This checklist owns bench procedures/results; the roadmap still owns implementation order and phase gates.
- Host tests run via GoogleTest (`make test`); see `docs/testing_guide.md`. Every roadmap phase ends with a stated test gate (`docs/roadmap.md`) — don't consider a phase's work done until its gate is green.
- New wire-protocol messages require round-trip tests in `firmware/shared/tests/protocol/` before UI or engine work that depends on them.
- For hardware-dependent behavior that can't be host-tested (SD soak tests, CV calibration, scope-verified timing), state explicitly what was and wasn't verified rather than claiming untested behavior works.

## Review discipline

- Load the applicable `daisy`, `esp32p4` and `lvgl9` skills even when entering
  through a general code-review workflow. The two platform coding guides
  incorporate the supplied embedded performance notes; ESP32-P4 guide §15
  explicitly maps its shared rules to Daisy guide §§1, 4, 6, 8 and 10.
  Cross-MCU reviews read both. Use current architecture/linker/driver contracts
  instead of copying generic note memory maps or optimization prescriptions.
- Treat deadline violations as correctness failures: inspect transitive callback
  work, bounded queues and bulk operations, linked memory placement/startup,
  both DMA ownership directions and worst-case timing under contention. Keep
  CPU synchronization distinct from cache coherency and UI views distinct from
  backend state. Mean utilization is not capacity evidence; physical timing and
  soak gates remain required. Do not expand the review into an unmeasured rewrite.
- Apply the decision filter in `docs/project-principles.md` to every significant review. Constitutional findings cite the relevant principle number(s) and a concrete bug, risk, ownership conflict, or maintenance failure in the reviewed scope.
- Trace audio stability and determinism first, then ownership and immutable cross-domain handoffs, responsibility and hardware boundaries, library reuse and measurement evidence, roadmap phase alignment, and documentation changes.
- Do not manufacture style findings from the principles or demand a big-bang cleanup. Principle-driven remediation stays small, phase-aligned, and independently buildable; existing debt belongs in `docs/roadmap.md` under Next steps and backlog, not an unrelated patch.
- Do not invent a new architectural principle during review. Propose an update to `docs/project-principles.md` when the constitution genuinely needs to evolve.

## General discipline

- Commit each completed, validated task as part of finishing it, with its related documentation and changelog entries in the same commit. Do not accumulate completed tasks as uncommitted work; keep unrelated tasks in separate commits and preserve open hardware acceptance honestly.
- Finish every final response by highlighting the open roadmap and backlog tasks most relevant to the current work.
- Keep `docs/roadmap.md` focused on remaining work: remove completed implementation tasks and completion recaps, retain their record in `CHANGELOG.md` and feature docs, and keep unrun or partial hardware acceptance open in `docs/hardware-validation.md`.
- Clean up after yourself when a task finishes. Remove each worktree you created with `git worktree remove <path>`, run `git worktree prune`, and delete its branch with `git branch -d` once it is merged. Never `rm -rf` a worktree directory: that leaves orphaned multi-GB build trees under `.claude/worktrees/`. A dirty worktree is not finished. Commit its work, or save `git diff` as a patch and tell the user, before you remove it.
- Write scratch output (build logs, test summaries, disassembly, research downloads, venvs) to one per-task directory, e.g. `mktemp -d /tmp/wavex-XXXXXX`, not as loose files in `/tmp`. Delete that directory when the task is done. Other sessions share this host and `/tmp`, so never delete scratch you did not create. Evidence a `docs/hardware-validation.md` entry relies on goes in the repository, not in `/tmp`.
- Prefer small, reviewable changes. Don't bundle unrelated refactors with feature work.
- Don't duplicate pin tables, wire-format tables, or architecture diagrams into new docs or comments — link to the single source of truth (`pin_config.h`, `hardware_config.h`, `protocol.h`, `architecture.md`) instead.
- If you find contradictory information between an archived doc and `architecture.md`/`roadmap.md`/code, trust the canonical doc or code, and flag the discrepancy rather than silently picking one.
