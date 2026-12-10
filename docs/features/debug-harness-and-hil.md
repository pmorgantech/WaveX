# Debug Harness & Hardware-in-the-Loop Testing

**Status**: **Built 2026-09-04** — §8 stages 1–6 landed in one pass and
`make test-hil` runs 19 tests against both boards (the harness itself, page
routing by injected input, and the Track/Voice model's stage-2 Load-to-Track
workflow end to end). §10 records what was built as against what was proposed,
and what the first bench run found. The console channel it extends is the
model for everything here — see [`logging.md`](../logging.md).

**Where it fits**: this is test infrastructure, not a Phase 2 feature. It
belongs beside [`testing_guide.md`](../testing_guide.md) rather than
in a roadmap phase, and it earns its place now because the roadmap's
§ Outstanding hardware verification table has grown to ~20 rows of *manual bench
procedures*, several of which say in as many words that the fix was made by
reading code and nobody has seen it work. §7 below maps specific rows of that
table onto specific automated tests. A harness that turns a third of that table
into `make test-hil` is worth more than any one of the features waiting behind
it.

---

## 1. What exists today

Three ASCII tokens are already accepted on the boards' debug serial links, and
they are the whole of the remote-control surface:

| Token | Board | Where | Compiled out in release? |
|---|---|---|---|
| `WAVEX-ENTER-DFU` | Daisy | `daisy/src/main.cpp:64,96-104` | No, deliberately so ([Build profiles](../../README.md#build-profiles)) |
| `WAVEX-LOG <...>` | Daisy | `daisy/src/main.cpp:77-128, 512-526` | Yes, through `WAVEX_DEBUG_HARNESS_ENABLED` |
| `WAVEX-LOG <...>` | ESP32 | `esp32/components/ui/src/ui_screenshot.cpp:145-202` | Yes, `WAVEX_ESP_SCREENSHOT_DEBUG` |
| `WAVEX-SCREENSHOT` | ESP32 | `esp32/components/ui/src/ui_screenshot.cpp:204-278` | Yes, same flag |

The grammar parser is shared and host-tested (`ApplyLevelCommand`,
`shared/config/logging_config.h:230`; `shared/tests/config/logging_config_test.cpp`),
which is the property to preserve: **the command grammar cannot drift between
boards because neither board owns it.**

Three things are missing, and they are what this document adds:

1. **No input injection of any kind.** Nothing anywhere fabricates a button
   press, a detent or a tap.
2. **No machine-readable state.** A host can read the log, which is prose.
3. **No acknowledgement.** A command is written to the port and the sender
   hopes. The Daisy will silently *drop* a `WAVEX-LOG` that arrives while a
   previous one is still pending (`main.cpp:118-123`) — invisible to a human
   typing one command, fatal to a script issuing fifty.

### The touch finding

`InputType` declares `TouchDown`, `TouchUp` and `TouchMove`
(`ui/input_event.h:9-11`) and **nothing constructs any of them.** Touch does not
pass through `InputDispatcher` at all: GT9271 → `esp_lvgl_port` → LVGL widget
callbacks, directly. The only real producers of `InputEvent` are the TCA8418
keypad (`tca8418_keypad.cpp:55`) and the encoder/pot poll in the UI task
(`ui_task.cpp:221,255`).

This is why "fire a button push or a screen tap" is not one mechanism. Buttons
and detents inject into a queue; taps have to be injected into LVGL itself.

---

## 2. Injection points

**The principle, and it is the whole reason this is worth building: inject at
the boundary where the real driver hands off to the application, and never one
layer above it.** A harness verb that called `UINavigator::push(SampleEditPage)`
would make a test that proves a page renders and proves nothing about whether
you can *get* to that page. Injecting a keypress that the navigator routes for
itself tests the routing, the page, and everything between. The corollary is
§6's honest limitation: nothing below the injection point is tested either.

| What | Injection point | Context |
|---|---|---|
| Button press/release | `InputDispatcher::instance().post()` (`input_dispatcher.h:19`) | Harness console task |
| Encoder / pot detents | Same, `EncoderLeft/Right/Up/Down` | Harness console task |
| Touch down/move/up | A second LVGL `indev` (below) | lvgl_port task |
| Daisy backend commands | `WaveX::Comm::ProcessInterMcuMessage()` (`daisy_inter_mcu_message_handlers.h:10`) | Daisy main loop |

`InputDispatcher::post()` is already a public, multi-producer entry point with a
bounded queue and a drop counter, so button and encoder injection needs no new
plumbing whatsoever — the harness becomes a third producer alongside the keypad
task and the UI task.

`ProcessInterMcuMessage` is the transport-agnostic dispatcher every Daisy
message already flows through, whichever link delivered it. Injecting there
gives the host complete control of the backend **without the ESP32 in the
loop** — which is what makes a Daisy-only regression test possible, and what
makes malformed-packet fault injection possible.

### Synthetic touch: a second indev

Register an additional `LV_INDEV_TYPE_POINTER` indev whose `read_cb` drains a
small FreeRTOS queue filled by the harness console task. LVGL supports multiple
indevs of one type; the real touch indev is not modified, wrapped or displaced,
so a release build is byte-identical to today's and a debug build has one extra
indev that reports "not pressed" unless a test is driving it.

Two details that decide whether this works at all:

- **A tap is not one event.** LVGL derives click/long-press/gesture from press
  state observed across successive `read_cb` calls, so `TAP x y` must hold
  `LV_INDEV_STATE_PRESSED` for a bounded number of read cycles and then release.
  A single-cycle blip is a different gesture from a tap and some widgets will
  not see it.
- **`TOUCH DOWN/MOVE/UP` must be separately addressable**, not just `TAP`.
  Roadmap 1.5.2 item 2 (draggable marker handles) is unbuildable-by-test
  without drag injection, and it is the next UI work that needs it.

`read_cb` runs in lvgl_port task context (never an ISR), so an ordinary
`xQueueReceive` with a zero timeout is the right primitive — a real
synchronisation object rather than `volatile`, per esp32 guide §1/§9.

---

## 3. The command channel

### Replace the per-token matchers with one line reader

Both boards currently carry a separate static match index per token, hand-rolled
per call site (`main.cpp:90-127`, `ui_screenshot.cpp:213-244`). That pattern does
not survive a fourth and fifth command: the state multiplies, and the two
implementations have already diverged in whether a mid-token mismatch can start
a fresh match.

Replace it with one line-buffered reader per board that accumulates to `\n` and
dispatches on prefix, and put the dispatch table in
`firmware/shared/debug/console_command.h` next to `logging_config.h`, host-tested
in the same tree. `WAVEX-LOG` becomes a row in that table rather than a special
case.

**`WAVEX-ENTER-DFU` keeps its existing substring matcher and stays outside the
harness.** Two reasons: `scripts/daisy_dfu_trigger.py:45` writes the token with
**no trailing newline**, so a line reader would never fire it; and it must
survive into release builds because it is the only reflash path that does not
require someone physically holding BOOT+RESET. Gating the no-touch recovery
mechanism behind the debug profile is exactly backwards. (The script should gain
a newline anyway, for robustness — but the firmware should not depend on it.)

### Grammar

```
WAVEX-DBG <seq> <verb> [args...]        # host -> board
WAVEX-DBG: <seq> OK [key=value ...]     # board -> host
WAVEX-DBG: <seq> ERR <reason>           # board -> host
```

`<seq>` is a host-chosen integer echoed verbatim. **This is the single most
important difference between a debug console a human types at and a harness a
test suite drives**: the host never sleeps-and-hopes, it waits for the ack
carrying its own sequence number. It makes the existing silent-drop behaviour
(§1 item 3) reportable instead of invisible — a dropped command returns
`ERR busy` and the test fails honestly rather than flaking somewhere later.

**ESP32 verbs**

| Verb | Effect |
|---|---|
| `KEY <name> <PRESS\|RELEASE\|TAP>` | `KeyPress`/`KeyRelease` for any `PanelKey` by name into `InputDispatcher` |
| `ENC <delta>` | `EncoderLeft`/`EncoderRight`, magnitude in `delta` |
| `POT <delta>` | `EncoderUp`/`EncoderDown` |
| `TAP <x> <y>` | Press-hold-release through the synthetic indev |
| `TOUCH <DOWN\|MOVE\|UP> <x> <y>` | Individual pointer transitions, for drags |
| `STATE` | Machine-readable UI snapshot (§4) |
| `SCREENSHOT` | Existing capture, moved under this grammar |
| `LOG <...>` | Existing level control, moved under this grammar |

On the Sequencer page, `PAGE CELL <row 1..4> <column 1..16>` returns a cell's
current touch coordinates. `PAGE LATENCY` is available only in the opt-in UI
profiling build; its ESP-clock timestamps and pixel count are documented in
[UI latency notes](../ui-latency-notes.md). Both remain debug-harness commands.

The profiling-only `RENDER RESET` / `RENDER` commands reset/read display
counters under the UI lock on any page. They record refresh opportunities,
refreshes which actually submit pixels, full-screen-equivalent submissions,
total pixels/time, and per-refresh peaks. No per-frame logging is added.
See `scripts/bench_ui_redraws.py` and the UI latency notes for the workload.

**Daisy verbs**

| Verb | Effect |
|---|---|
| `MSG <type_hex> <payload_hex>` | Straight into `ProcessInterMcuMessage` |
| `NOTE <note> <vel>` | Convenience wrapper over `MSG` for the common case |
| `STATE` | Voice/underrun/allocator snapshot (§4) |
| `LOG <...>` | Existing level control |

`MSG` accepting arbitrary bytes is deliberate: malformed-payload handling is
exactly the class of defect `make test-asan` was added for, and on-target fault
injection reaches the paths the host tests cannot construct.

### Real-time discipline

Unchanged from the existing tokens, and non-negotiable per daisy guide §1/§6 and
esp32 guide §3:

- The Daisy USB ISR copies bytes into a fixed buffer and publishes one
  release-store. No parsing, no dispatch, no logging in ISR context.
- Parsing and `ProcessInterMcuMessage` run on the **main loop**, never the audio
  callback.
- The line buffer grows from 48 to ~192 bytes for `MSG` payloads. Over-length
  input returns `ERR toolong` — never truncates into a valid-looking command.
- If the harness injects faster than the main loop drains, commands are dropped
  and counted, never blocked on (daisy guide §11).

---

## 4. Observability: `STATE`, not log scraping

Log output is prose, interleaved from several tasks, and its ordering under load
is not a contract. Asserting on it produces exactly the flaky suite that gets
disabled six months later. The harness therefore exposes one query returning a
flat `key=value` line — cheap to format on-target, trivial to parse, and stable
under log-level changes:

```
WAVEX-DBG: 7 OK page=SampleEdit depth=2 shift=0 sk0=Audition sk1=<Param \
           dropped=0 envelope_chunks=142 fps=27
```

Everything needed is already reachable and needs no new bookkeeping:
`UINavigator::active()->name()`, `depth()`, `isShifted()`
(`ui_navigator.h:27,31,44`), `UIPage::getSoftkeys()` (`ui_page.h:26`),
`InputDispatcher::droppedEvents()` (`input_dispatcher.h:27`), and the counters
the diagnostics page already renders.

**Threading**: reading navigator and page state touches LVGL-owned objects, so
`STATE` follows the screenshot state machine exactly — the console task raises a
request, the **UI task** fills the buffer under the port lock, the console task
prints it (`ui_screenshot.cpp:46,282-319`). The rule that nothing outside the UI
task touches LVGL has been broken twice and froze the display both times
(roadmap § Cross-Cutting Rules); the harness does not get an exception.

On the Daisy, `STATE` is plain main-loop context and replies through the log
ring like every other line.

Screenshots remain available and complement this: `STATE` is for assertions,
screenshots are for diagnosing a failure after the fact and for deliberate
visual-regression checks.

---

## 5. Compile-out

The [build profiles](../../README.md#build-profiles) already provide the
release-hygiene boundary this harness needs. What matters here is only the
contract between the two:

- **`WAVEX_DEBUG_HARNESS_ENABLED`** gates everything in §2–§4 on both boards:
  the line reader, the injection entry points, the synthetic indev, and the
  `STATE` formatter. It defaults from the `WAVEX_BUILD_DEBUG` master, and stays
  individually overridable so a release image can carry the harness for a
  bring-up session without turning logging back on.
- **`WAVEX-ENTER-DFU` is outside the guard**, per §3 and the build-profile
  guide.
- **The CI proof is a `strings` check for `WAVEX-DBG` in the release image**,
  not a successful compile — the command token is a string literal that cannot
  survive without the code referencing it, so its absence is real evidence that
  the harness is gone. A build that merely succeeds proves nothing about a call
  site someone added outside the guard.

One consequence worth stating here rather than in the build doc: the harness is
a genuine removal (a task, its buffers, an indev), but **the runtime log-level
table is not** — 12 bytes and a byte-load per call site survive into release,
because no compiler can prove the command channel that writes them is gone. The
logging saving comes from lowering the compile-time ceilings, not from this
flag. The release-ceiling decision is tracked in [`roadmap.md`](../roadmap.md).

## 6. The HIL suite

### Shape

```
tests/hil/
├── conftest.py          # port discovery, session-scoped target fixtures
├── wavex_target.py      # the driver: send/ack, state(), expect_log(), screenshot()
├── test_ui_nav.py       # page routing, softkeys, shift
├── test_sample_edit.py  # the envelope-cache and waveform rows
├── test_link.py         # inter-MCU round trips, reboot recovery
└── test_soak.py         # long-running; not in the default run
```

Host-side Python, matching `scripts/` (stdlib + pytest; port discovery reuses
`scripts/serial_ports.py`, which already resolves both boards by VID:PID).

Markers gate what each test needs: `@pytest.mark.daisy`, `.esp32`, `.both`,
`.sdcard`, `.slow`.

### Running it

**`make test-hil`, from a `./devcontainer.sh` shell with both boards
attached** — the same rule as every other build and test in this repo, and for
the same reason: the container is where the toolchain and the Python
environment actually are.

Three consequences worth stating, because each is a way to waste an afternoon:

- **The bare `docker run` one-liner in `AGENTS.md` will not work.** It mounts
  the repo and nothing else. HIL needs the USB access and serial group/device
  forwarding that `./devcontainer.sh` sets up, so that script is the supported
  entry point here, not an optional convenience.
- **It does not run in CI.** No CI runner has a Daisy and an ESP32 hanging off
  it. `make test` stays board-free and CI-safe; `make test-hil` is a bench
  command, run deliberately. That makes it the gate for a *phase*, not for a
  commit — which is the right altitude for it anyway, since the roadmap's phase
  gates are exactly the bench procedures §7 replaces.
- **It skips, silently and successfully, when no board is enumerated.** Running
  `make test-hil` on a laptop must be a no-op rather than a failure, or nobody
  will run it at all. `scripts/serial_ports.py --present` already answers this
  question and is what the fixture should call.

### The driver

```python
esp = target("esp32")
esp.key("MENU", "TAP")                       # returns only when the board acks
esp.enc(+3)
assert esp.state()["page"] == "SampleEdit"
esp.wait_state(envelope_chunks=lambda n: n > 0, timeout=2.0)
```

Every call is ack-synchronous, which removes the `time.sleep()` guesswork that
makes serial test suites flaky.

**Port ownership is the operational trap.** The existing scripts deliberately
write to the port *without* reading it, because `serial_log.py` holds the read
side and they tail `logs/<board>.log` instead (`wavex_log.py:72,79-93`). A HIL
runner must own both directions to read acks, so it takes the port exclusively,
fails fast with a clear message if `serial_log.py` already holds it, and writes
its own capture to `logs/hil-<run>.log` so a failure is diagnosable after the
fact.

### What it cannot test — read this before trusting a green run

- **The input drivers themselves.** Injection enters at
  `InputDispatcher::post()` and at a second indev, so TCA8418 decode, GT9271
  coordinate handling and debounce are all *upstream* of every test here. The
  roadmap's "Keypad and encoder after the E-KEY/E-ENC fixes" row still needs a
  finger. What the harness does cover is everything downstream — which is where
  those fixes' *consequences* were.
- **Anything audible.** No test here can hear pitch, zipper noise, a click at a
  loop seam, or filter character. Those rows stay manual until there is a
  capture path.
- **Human-rate timing.** Injection runs at console-task cadence, not the 30 Hz
  UI poll, so tests drive the UI faster than a person can. Good for finding
  races; it will also miss ones that only appear at human speed, and can invent
  ones that cannot happen in the field.

---

## 7. Roadmap rows this automates

From § Outstanding hardware verification, the rows that become tests rather than
bench procedures:

| Row | Test |
|---|---|
| Diagnostics telemetry round trip | Navigate to Diagnostics, assert `DIAG_PUSH` row non-zero |
| Sample Edit waveform after the envelope-cache abort fix | Open Sample Edit on a loaded sample, assert `envelope_chunks > 0` within timeout — and, because the harness can repeat it 200×, actually identify the intermittent first-event cause the row says is still unknown |
| The August 2026 UI fix batch | Tab switching *by tap* (the exact path the row calls out), WAV duration past 97 s, encoder direction, audition/zoom without freeze |
| UART full-duplex DMA + IRQ priorities | Sustained `MSG` injection during SD streaming; assert counters and no drops |
| Both-MCU reboot recovery (cross-cutting gate) | Reset one board, assert the link re-establishes and `STATE` recovers |
| SD soak on libDaisy v8.1.0 | `@pytest.mark.slow` loop of load requests via `MSG` |
| LVGL port-lock hold time | Harness supplies the fast-encoder burst; `scripts/sysmon_stats.py` supplies the measurement |

Partially: Settings ▸ Display brightness (can drive the sweep and assert no I2C
error and a responsive UI; cannot see the panel dim). Not covered: the analog
path, MIDI latency, SVF cost and sound, DTCM placements — all need a scope, an
ear or a capture path.

---

## 8. Implementation order

Each stage is independently useful and independently committable.

1. **Shared line reader + `WAVEX-DBG` grammar with acks**, host-tested, both
   boards, existing commands moved onto it.
2. **ESP32 key/encoder injection** — smallest real capability, needs only
   `InputDispatcher::post()`.
3. **`STATE` on both boards.** With 2 and 3 the first meaningful HIL tests exist.
4. **Synthetic indev**: tap, then drag.
5. **Daisy `MSG` injection.**
6. **`tests/hil/` and `make test-hil`**, starting with the §7 rows.

## 9. Decisions

1. **`STATE` is extensible per page** — taken 2026-09-04, on the first real
   test: the Load-to-Track workflow's evidence (the picker prompt, the selected
   file, the last load's id) lives in the browser, and the Sample Manager's in
   its status line. `UIPage::consoleState()` appends a page's own `key=value`
   pairs; `UIPage::consoleCommand()` gives it a `PAGE <args>` verb. Both
   default to nothing. The tab host forwards to its live child and adds the
   tab titles and their button centres.

Settled while writing this:

- **Where HIL runs**: from a `./devcontainer.sh` shell with both boards
  attached, not CI. See § 6 *Running it*.
- **What C++ standard the shared parser may use**: C++17. `AGENTS.md` claimed a
  C++14 floor for `firmware/shared/`; that was stale — the Daisy device build
  and all three test trees are C++17, and `logging_config.h:36` `static_assert`s
  on it. AGENTS.md has been corrected.

## 10. As built

### The grammar and both boards

`firmware/shared/debug/console_command.h` — the `LineReader`, `ParseCommand`,
the reply builders and the hex/token helpers — is the one parser both boards
use, pinned by `firmware/shared/tests/debug/console_command_test.cpp`. The
marker is found anywhere in the line, not only at its start: the first line
after a port (re)opens can carry bytes already in flight, and the very first
Daisy PING of the bench run was lost to exactly that before the change.

The legacy seq-less lines (`WAVEX-LOG`, `WAVEX-SCREENSHOT`) still work and
still answer in their legacy form, so `scripts/wavex_log.py` and
`esp32_screenshot.py` use the same grammar (`WAVEX-FILTER` was retired on 2026-09-14
when slope and drive became Voice parameters). `WAVEX-ENTER-DFU`
keeps its own substring matcher, as §3 required.

**ESP32** (`main/ui_console.cpp`, `ui_console.h`; the console
task replaced the listener that lived in `ui_screenshot.cpp`):

| Verb | Effect | Answered from |
|---|---|---|
| `PING` | ack | console task |
| `LOG <...>` / `SCREENSHOT` | as before | console task |
| `KEY <PanelKey name> [PRESS\|RELEASE\|TAP]` | `InputDispatcher::post()`, posted as the keypad task posts a matrix key; `SOFT1`..`SOFT6`, `SAMPLE`/`PLAY`/`INSTRUMENT`/`TRACK`/`MIXER`/`SETTINGS`, `TRACK_PREV`/`TRACK_NEXT`, `PLAY_STOP`, `REC`, `PAD1`..`PAD16`, plus `SELECT`, `BACK`, `ENC`, `SHIFT` | console task |
| `ENC <±n>` / `POT <±n>` | one event carrying the magnitude, as the UI task's poll does | console task |
| `TAP <x> <y>` / `TOUCH <DOWN\|MOVE\|UP> <x> <y>` | the synthetic pointer indev; `TAP` holds PRESSED for three read cycles | console task |
| `STATE` | `page depth shift root lastkey track tstate tid tname sk0..5 sk<i>en sk<i>xy dropped leddriver ledready ledblank` + the page's own pairs (`tab`, `tab<i>xy`, `status`, `sel`, `dir`, `entries`, `picker`, `target`, `lastid`, `rows`, `focusid`, `selidx`, …) | UI task, under the LVGL lock |
| `MIDIPROGRAM <channel 1..16> <program 0..127>` | Inject one Program Change through the frontend parser and shared DIN/USB forwarder; ACK means injected, not recalled. Observe `BANKSTATS`, Bank status and Track state for outcome. No electrical MIDI coverage. | console task, debug only |
| `MIDIOUT [DIN\|USB\|BOTH CLOCK\|START\|CONTINUE\|STOP\|SPP [0..16383]]` | `accepted` destination mask (DIN=1, USB=2); `din`/`usb` tuples: ready,pending,accepted,sent,dropped,expired,failed. Queued is not delivered; inspect counters/analyzer. | console task, no LVGL or driver I/O |
| `LEDS [WALK\|ALL\|OFF]` | `driver ready blank test errors writes levels`; optional diagnostic override, ten-second expiry; `levels` is last transported physical brightness, not electrical readback | UI task, under the LVGL lock |
| `TRACK <n>` | selects a Track and asks the Daisy for its binding | UI task |
| `HOME` | opens the main menu, unwinding sub-pages (`UINavigator::goHome`); STATE then reports `mode=Home` | UI task |
| `PAGE <args>` | the live page's `consoleCommand`: `TAB <title>` on a tab host; `open <mode>` on the main menu; `DIR <path>` and `SEL <name>` on the Sample Browser | UI task |

Coordinates in `TAP`/`TOUCH` and in `sk<i>xy`/`tab<i>xy` are screen
(rotated) coordinates; the indev's `read_cb` inverts
`lv_display_rotate_point()` so LVGL lands the tap where `STATE` said the
button is. `TRACK`, `HOME`, `DIR` and `SEL` are set-up verbs, one layer above
the injection point on purpose: a test of Load should not also be a test of
scrolling an unknown card by pot detent.

**Daisy** (`daisy/src/main.cpp`; snapshots in `audio_engine.h` under
`WAVEX_DEBUG_HARNESS_ENABLED`):

| Verb | Effect |
|---|---|
| `PING`, `LOG`, `FILTER` | ack / as before |
| `SDPATH OPEN <hex-path>` / `NEXT` / `NAME <offset>` / `CLOSE` / `STAT <hex-path>` / `UNLINK <hex-path>` / `CREATE <hex-path> <bytes>` | Debug-only exact-path card inventory and deletion, in the foreground with storage idle. Canonical `0:/` paths are hex encoded to preserve spaces and filename bytes; maximum 255 bytes, no truncation or traversal. NEXT returns entry metadata and the first 80 filename bytes as hex; NAME reads subsequent chunks. UNLINK rejects the card root, operates on one exact path and never recursively deletes. CREATE makes a new file of that many zero bytes (at most 4096) and never opens an existing one; HIL uses it to plant Clean up card fixtures. Results are FatFs result codes. The host owns selection and the deletion manifest; see cleanup below. |
| `SDIO [REGS / RESET / INFO]` | Daisy SDMMC first failed disk transfer, retained until reset/reboot. Default: operation, LBA, block count, DMA buffer, elapsed ms, disk result, IRQ capture, selected speed index, and `bounce_r`/`bounce_w`: transfers copied through the SDRAM alignment bounce because the buffer was not cache-line aligned (reads) or word aligned (writes). RESET also clears the bounce counts. REGS: pre-HAL SDMMC registers plus post-handler HAL error; RESET explicitly clears the retained record. Foreground failure without IRQ captures registers at disk return. INFO reports silicon ID, raw card CID, live CLKCR and experiment mode. |
| `SDIO MODE <0..15>` | Debug-only experiment bit mask: 1 stages disk transfers up to 4 KiB through a dedicated 32-byte-aligned AXI buffer; 2 enables SDMMC hardware FIFO flow control; 4 adds 100 us before each disk transfer; 8 turns off the alignment bounce, so a buffer that is not word aligned reaches the IDMA as is (it then transfers to or from the address rounded down). Modes combine by OR. Requires mounted media, idle storage jobs and no SD streaming. No bus-width/clock change or implicit diagnostic reset. Reboot restores mode 0. |
| `SDTEST START <bytes> <chunk> <shift> <prefix> [<pattern> <directory> <gap_ms>]` / `SDTEST STATUS` | Debug-only cooperative scratch-file probe on mounted SDMMC. Bytes 1..67108864, chunk 512/4096, buffer shift 0/2/4 (2 exercises the alignment bounce), prefix 0/44. Exclusively creates `/wxHHHHHH.tmp`, writes deterministic bytes, syncs/closes/reopens and verifies every byte. Passed files are removed; failed files remain. Requires otherwise idle storage; do not use UI storage operations during the probe. No automatic retry/remount. Optional triplet: patterns 0 hash, 1 zero, 2 FF, 3 AA/55; directory 0 root or 1 existing `/wavex/recordings`; foreground gap 0..20 ms. Supply all three or none. |
| `LOGSTATS` | `usb_drop`, `isr_log`, and optional `rtt_drop`; foreground logging diagnostics |
| `UARTSTATS` | UART builds: received `rx_bytes`, `rx_overflow`, `profiled`, `mask_max_cycles`, `mask_max_bytes`, then the receive-path health: `frames` parsed, `seqdrop`, `resync`, `crc`, `sync`, `lastseq`/`expseq` (the ESP32's last sequence number and the one the gate expects), `rxerr` (HAL receive-error callbacks) and `rxrestart` (receiver restarts). Bytes growing with `frames` flat means a deaf or garbled stream; `seqdrop` climbing means the sequence gate is rejecting a live one. Profiling builds time the RX handoff body while IRQs are masked; entry/exit and timing bookkeeping are excluded. The associated byte count identifies that observation. Not an event-to-SAI-entry or DMA-continuity measurement. |
| `DEADLINE [RESET]` | All builds: the audio DMA interrupt as the hardware sees it, since boot or the last reset, from a wrap of `HAL_DMA_IRQHandler` on the SAI1 receive stream (`audio_deadline.cpp`, last in ITCM). `n`: half/complete events (1 kHz). `svc`/`svc_max`: cycles from interrupt entry to exit, including HAL dispatch and libDaisy's sample conversion, which the callback's own DWT interval leaves out. `ge90`: events at or over 90% of `budget` (cycles per block). `late_max`: DMA frames the receive stream had already passed its half boundary at entry (interrupt latency). `slack_min`: fewest frames the transmit stream still had to read before reaching the half just written, at exit; -1 until measured. `tx_inside`: exits after transmit had already started reading that half (the callback finished late). `missed`: the next event was already pending at exit, or both were pending at entry. `udr`/`ovr`/`fs`: SAI1 transmit underrun, receive overrun and frame-sync errors, cleared as counted. `RESET` reports, then clears all but `budget`. Measured 2026-12-09, 48-frame blocks: idle `svc` about 15k cycles, `slack_min` 45; one note playing `svc_max` 38k, `slack_min` 43; all error counts 0. |
| `LINKWAIT [RESET]` | UART builds: link pacing since boot or the last reset, in microseconds. `rx_n`/`rx_avg_us`/`rx_max_us`: how long the oldest received byte of each detached span waited (UART interrupt to main-loop pickup), which bounds frame-arrival-to-dispatch delay. `tx_n`/`tx_avg_us`/`tx_max_us`: how long each queued frame waited from `UartLinkSend` to its first DMA start. `RESET` reports, then clears both. TIM2-tick resolution; excludes wire time and handler cost. |
| `MEMSTATS` | Foreground `heap_total heap_used heap_peak heap_fail stack_total stack_free_min` in bytes/counts. Heap figures describe the checked newlib break, excluding its internal free lists. Stack coloring starts on entry to `main`; the watermark includes subsequent main/IRQ use, excludes pre-main boot/constructors and is not an overflow guard. Available during Bank/Project work. |
| `SAMPLEMEM` | Foreground sample-arena `requested reserved objects largest fail page`, plus live allocation counts in disjoint bins `le1k le4k le16k le64k gt64k`. Bytes describe allocation requests and their rounded reservations, including sequencer/Project/render storage as well as PCM; subtract the idle baseline to isolate sample slack. Read-only and available during Bank/Project work. Does not change the wire contract or measure callback timing. |
| `HEAPCHECK` | Bench-only foreground check: a malloc larger than the entire heap must return null/ENOMEM without advancing the break, then a 32-byte allocation must succeed. Frees only its own probe allocations; deliberately increments `heap_fail`. Rejected while a Bank/Project job is busy. |
| `STATE` | `voices underruns samples streaming blocks dropped` |
| `BANKSTATS` | Last accepted Bank job: `request op busy error pumps max_us work_us`; read-only, available during storage work. Rejected requests do not reset the measurement. |
| `TRACKS` | `t0..t15` = `empty` / `sample:<id>` / `instrument:<name>` / `loading:<name>` — what `MSG_TRACK_BINDING` would say |
| `ALLOFF` | `released=<n>` — releases every live key still pressed (a test that died mid-note leaves a press nobody released, and an off frees the OLDEST unreleased press of a Track and pitch); the HIL fixtures send it before every test |
| `SOUNDS` | `voices=<n> presets=<n> recbusy=<0/1>` — occupied Voice and Preset slots and whether the recorder holds the pools busy; `reset_sounds()` reads this instead of opening the Voices, Presets and Record pages |
| `MIXRESET` | every Track to 0 dB, centred, unmuted, with no mute mask and no Solo, in one call (the harness used to send 50 `MSG_MIX_OP`s) |
| `SAMPLES` | `n ids` — the WAV registry |
| `MSG <type_hex> <payload_hex>` | straight into `ProcessInterMcuMessage` |
| `NOTE <track> <note> <vel> [ON\|OFF]` | the wire's own `NoteMessage` |
| `SEQBURST <op> <arg>` | Bench only: queues one `SeqPatternOpMessage` with that op and `arg_u8` for every Track (step 0), back to back, so one callback drains them all; replies `ops=16`. `scripts/bench_row_sync.py` sends `SEQBURST 4 1` (Track mute op, enable). |
| `VMAPCOST <track mask>` | Bench only: republishes the sequencer voice map of the masked Tracks (hex or decimal, bit 0 = Track 1) exactly as a filter or envelope CC does once per main-loop pass, and replies `cycles` (480 MHz DWT) and `keys` (prepared keys in those Tracks). Refused with `busy_or_badarg` during a Voice load or a USB storage lease. Measured 2026-12-09: an empty Track 21k cycles, an 11-key Track 110k, all 16 Tracks 148k. |

### The suite

`tests/hil/`: `wavex_target.py` (driver), `conftest.py`, `test_console.py`,
`test_ui_nav.py`, `test_load_to_track.py`. `make test-hil` checks a board is
enumerated (else exits 0), starts the loggers if they are not running, and
runs pytest with the system interpreter (the IDF venv has no pytest).

**Transport deviates from §6.** The driver does not take the port exclusively:
it writes the command without claiming the port and reads the reply from the
serial logger's file, exactly as `wavex_log.py` does. That keeps the loggers
running through a HIL run — every board line, harness traffic included, lands
in `logs/<board>.log` — and the runner writes its own command/reply transcript
to `logs/hil-<run>.log`. The cost §6 feared is handled by `Target.probe()`:
a target is only used if a PING is answered *and* the log file moved, which is
the stale-logger symptom the bench notes describe. `LogTail` follows the file
across the loggers' rotation.

Encoder injection sends one event per detent by default (`enc(+3)` is three
`ENC 1`s): the main menu steps once per event whatever magnitude it carries,
and a slow turn is what a test means. `enc(n, steps=False)` posts one event
with the whole magnitude, as a fast spin would.

### What the first run found

Three defects, all fixed in the same change, none of which the host suites
could have seen:

- **The physical Back key acted as Select.** No page distinguishes button ids,
  so `ButtonPress` from `BUTTON_BACK` was "activate" on every page that handles
  presses. `InputDispatcher` now consumes Back globally and pops, the way it
  already handled Shift.
- **A rebooted peer wedged the link early in a session.** `SequenceTracker`
  only classified a fresh, out-of-tolerance sequence number as a reboot after
  100 frames of prior progress; an ESP32 reflashed after ~20 frames had every
  request dropped (`seqdrop` climbing on the Daisy) until its counter climbed
  back into tolerance. The prior-progress requirement is gone: the links are
  CRC'd point-to-point serial, where a seq 3 arriving against an expected 16
  is a reboot, not reordering.
- **The frontend's Track-binding cache went stale.** The Daisy only reported a
  binding when asked, so a Track that changed behind the UI's back (an
  unload, an eviction, an import completing) was still shown as it had been.
  The Daisy now pushes `MSG_TRACK_BINDING` on every change, the Browse tab
  warms the whole cache on entry, and `evict_oldest_loaded_sample()` drops the
  evicted id's bindings the way `UnloadSample()` already did — it had been
  leaving a Track's zone pointing at freed memory.

Not built: nothing from §2–§6 is missing. `test_soak.py` and the §7 rows
beyond the reboot-recovery and link ones are the open work.

### Sample-edit regression telemetry

The Daisy `STREAM` debug verb reports the open audition's Pool id (0 for an
unregistered file), region and loop frames, gain, and foreground rewind count.
`reads`, `read_avg_us` and `read_max_us` time the streaming refill reads
(`f_read`) since the last stream opened, and stay readable after it stops.
It reads main-loop state; it does not inspect or log from the audio callback.
`tests/hil/test_sample_edit.py` uses it to check that edits cannot affect a
different file and that Sample Edit audition preserves Track bindings.
The `MSG` payload and line bounds live in `debug/console_command.h`; they
cover the current `SampleLoadMessage`, checked at compile time.

The Daisy `OSC <track> <oscillator>` debug query reads the same authoritative
oscillator snapshot as the transport (zero-based indices). It reports revision,
last completed edit/error, type, occupied zone count, coarse/fine tuning and
key tracking; level and mix use thousandths. It is read-only. Changes use the
normal `MSG_VOICE_OSC_OP` dispatcher, including revision and busy checks.

### Allocation readback and pressure checks

Daisy `ALLOC <track> <scope>` reads the authoritative policy (scope 0 sound,
1 Track), effective mode/limit/steal, inheritance, revision and retained outcome.
Mutations use `MSG_ALLOC_OP` through the normal revision-checked dispatcher.
`tests/hil/test_polyphony.py` exercises confirmed UI controls, held/repeated keys,
Track caps, inheritance, independent undo and a uniquely named Project save/load.
The channel benchmark's `--mono-keys --midi-bursts` option keeps one base key held
and presses/releases two later pitches each pass to exercise fallback. It resets
Track inheritance explicitly because loading a new Voice preserves overrides.
These console injections do not validate physical DIN/USB MIDI latency.


### Melodic editor and pressure checks

Sequencer `PAGE NOTES` opens the same child page as the Notes touch button.
The note page supports `STEP <0..63>`, `LANE <0..3>`,
`NOTE <lane> <note> <velocity> <gate_ticks>`, `MELODIC <0|1>` and
`MODE <0..3>`. These use the normal scoped edit and readback path. `STATE`
reports confirmed `notesready`, `melodic`, `step`, `lane`, `note`, `velocity`,
`gate`, `record`, `quantize`, `feedback` and `playing` values.
`PAGE QUANTIZE <0|1|2>` selects off/step/half-step capture. The brief `feedback=1` marks a
confirmed displayed-step change while recording or erasing.

`tests/hil/test_melodic.py` checks chord gates/holds, live-key isolation on Stop,
step/live capture, erase and Pattern recall. `--hil-slow` adds a ten-minute
preprogrammed progression/drum loop. Tests balance their owned live presses
after failures; a stopped render voice does not erase FIFO MIDI key identity.

`bench_stereo_channels.py --melodic` adds four lanes and overlapping 96-tick
gates per enabled step to the existing full-channel workload. The default uses enough
Tracks to fill eight channels (two four-note Mono chords); `--burst-tracks 8`
requests 32 same-frame notes as a separate overload screen. It records the
flag in JSON alongside image identity, file cycles and MIDI pressure. This is
a capacity stress screen, not physical MIDI or audible gate verification.

### SD write diagnosis

Run `python3 scripts/bench_sd_write.py` inside the devcontainer with serial
loggers running and a freshly booted debug image. The default sequence tests
512 B, 4 KiB, 1 MiB and 48 MiB files with 4 KiB chunks. Use `--chunk 512`,
`--shift 4` or `--prefix 44` to isolate sector transfers, a word-aligned buffer
that is not cache-line aligned, or a WAV-like first write. `--resident-playback`
loads `/03 Lips of Ashes.wav` onto Track 15; use an empty bench
session. This is resident playback, not simultaneous SD streaming.

Run matched images at 25 and 12.5 MHz with four-bit mode retained; record each
binary SHA256 and the mounted speed from the boot log. The script never changes
clock or remounts. It refuses a pre-existing retained failure and stops on the
first failed case. Test recovery separately, preserving the original snapshot.
The foreground also emits `SDIO_FAIL` and `SDIO_REG` once per retained failure;
IRQ code never logs, allocates or changes the underlying transfer behavior.

Probe phases are 0 idle, 1 create, 2 write, 3 sync, 4 close-write, 5 reopen,
6 read/verify, 7 close-read, 8 remove, 9 done, 10 failed. `result` is FatFs's
code, or 100 short-write, 101 wrong file size, 102 short-read, 103 byte mismatch.
`offset` is progress within the failing phase. File creation uses `FA_CREATE_NEW`;
a name collision fails safely. See [HV-001](../hardware-validation.md#hv-001--sd-card-formatting)
for hardware evidence and remaining recovery/soak gates.

For isolation, add `--pattern 1`, `--directory 1` or `--gap-ms 5` to the
bench runner. The directory option never creates/removes the directory itself.
Application-chunk gaps leave the main loop free, but FatFs can still make
several disk transfers within a chunk. Mode bit 4 instead inserts 100 us before
each wrapped disk transfer, with audio interrupts enabled. This diagnostic
spacing is not a production recovery policy.

For actual recorder comparisons, select an experiment **after a fresh boot**
then run `python3 -m pytest -q tests/hil/test_recording.py`. Repeat before calling
an experiment successful: initial successes have been followed by CRC failures.
Run the probe checks with `python3 -m pytest -q tests/hil/test_sd_write_probe.py`
on mounted test media with a clear `SDIO` latch and otherwise idle storage.

The aligned-buffer mode preserves sector counts and does not split requests;
transfers larger than 4 KiB continue through the original path. `SDIO`'s `buf`
is the caller address, while `SDIO REGS`'s `base` is the actual IDMA address,
so a failed staged transfer can be distinguished from an untested direct one.
Do not interpret a short pass as proof of card/wiring integrity or a driver fix.

### HIL card cleanup

With current debug firmware and both serial loggers running, every `sdcard`
test inventories HIL-owned paths before execution. A passing test body removes
only newly created artifacts, then checks that each exact path is absent.
Failed/skipped tests retain their files; existing files are never swept by the
automatic finalizer. Cleanup errors fail teardown. The scan covers `/wavex`,
card-root HIL files and the parent folders of `--hil-sample`/`--hil-sample2`.
Portable HIL folders own their copied samples and sidecars as well as the
named top-level file. Ordinary sample-library subtrees are not traversed.

To remove accumulated files explicitly, first inspect the dry-run manifest:

```bash
/usr/bin/python3 tests/hil/hil_card_files.py --manifest logs/hil-cleanup.json
```

Repeat with `--apply` to delete the selected exact paths. `--sample-dir` adds
another sample-output folder; `--exact-root` selects a known diagnostic file
or folder that does not use an HIL name. The tool saves the inventory, all
observed entries, malformed/overlong-name anomalies and a progress manifest
of verified removals. Explicit cleanup records individual deletion failures
and continues with other selected paths; automatic teardown stops and fails.
Malformed portable folders are preserved whole, because their cluster chains
may reference file data. Unexpected portable-file extensions are also retained
for inspection. Malformed entries are never repaired or guessed at. Do not operate UI
storage controls concurrently. `SDPATH` runs directly on Daisy through USB;
this maintenance path does not test ESP32-to-Daisy delivery.

### Voice tags and browser filters

On Voice → Tags, `PAGE TAG <0..7>` stages a category toggle; the ordinary
Apply/Revert softkeys commit or discard it. STATE exposes `tags`, `tagsready` and
`tagsdirty`. Voice Browser accepts `PAGE TAGFILTER <0..8>` (All, then the
canonical category order) and exposes `tagfilter`. Filter changes are rejected
while a directory listing or target-Track picker is active. These commands use
the same guarded handlers as touch/encoder controls.
