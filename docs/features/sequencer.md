# Sequencer and Digital Voice Playback

**Status:** The scheduler, transport, command queue, callback trigger path and
playhead publication are implemented. Each of the 16 pattern rows addresses
the matching Track's Voice. A row bound to a kit Voice fires the step's pads
(a 16-bit mask with one velocity per pad); any other row fires its four note
lanes. Velocity layers and crossfades use each note's velocity. Four-lane
melodic rows, gates and note recording are implemented in the
[melodic contract](melodic-sequencing.md).
Voice-scoped parameter locks and their touch editor are implemented.
Physical panel integration, MIDI clock hardware validation and
song/project recovery checks remain open Phase 2 work in [roadmap.md](../roadmap.md).
Host tests and device compilation do not establish audible timing or the
hardware phase gate.

## Contents

- [1. Ownership and execution](#1-ownership-and-execution)
- [2. Clocking](#2-clocking)
- [3. Pattern and voice models](#3-pattern-and-voice-models)
- [4. Edits and protocol](#4-edits-and-protocol)
- [5. UI surfaces](#5-ui-surfaces)
- [6. Validation](#6-validation)

## 1. Ownership and execution

The [sequencer context](sequencer-context.md) (roadmap 2.S) owns
`SequencerTransport`. The main loop decodes transport, pattern and clock
commands into a fixed SPSC queue. The context drains the queue, ticks the
scheduler one block ahead of the audio and publishes a prepared block of
triggers and cleanup operations (`PrepareSequencerBlock()` in
`audio_engine.cpp`, `PreparedBlockBuilder`). It drains the queue before
ticking, so foreground edits do not mutate a pattern being read by the
scheduler. The callback applies each prepared block in
`apply_sequencer_block()`: resolution, admission and rendering stay there.

Since S3 the context runs synchronously at the end of the callback; S5 moves
it to PendSV below the audio interrupt. Transport and edits take effect one
block (1 ms) later than before; MIDI clock in and out are compensated. Until
S4 the arp and the live recorder stay in the callback and take their timing
from the prepared block.

The main loop prepares each Track's zones into immutable sample/parameter
snapshots, excluding loading Tracks. A fixed engine-lifetime allocation from
the existing SDRAM allocator holds the pending map and triple-buffer mailbox;
its bytes remain allocated when the Sample Pool is cleared. This storage is
accounted in allocator usage, and allocation failure leaves sequencing silent.
The callback acquires a consumer-owned snapshot without copying the whole map.
For a trigger, it scans at most 32 contiguous zone keys and copies at most four
matched parameter records. Tuning, Sample Pool lookups and inherited parameter
resolution remain foreground work; only key/velocity matching and crossfade
gain depend on the actual event.

Rebinding revokes only the affected Track before requesting the callback's
voice-stop acknowledgement. The callback acquires the revoked map before
acknowledging retirement, so no later step can resurrect a freed sample.
Other Tracks continue. A completed or failed load republishes the current
bindings, and sample edits refresh future triggers without modifying already
sounding snapshots.

The ESP32 edits and displays sequencer state; it never generates audio trigger
timing. Callback playhead state crosses a mailbox to the main loop, which
coalesces UART publication. The existing Play grid and live-parameter controls
are independent of the step-editor workflow.

## 2. Clocking

The timebase is the audio frame count, with the current control tick at an
audio-block boundary. `sequencer_scheduler.hpp` implements double-precision anchored
musical timing with intra-block frame offsets, swing, microtiming, retriggers
and seeded probability.

`tempo_follower.hpp` and its transport integration are host-testable.
[MIDI sync](midi-sync-tempo-follower.md) distinguishes the implemented core
from the remaining physical timing and bench work. Wire deltas are in the
ESP32 clock domain; they must not be treated as absolute Daisy timestamps.

Internal Continue seeks to its SPP. MIDI Start/Continue wait for the following
Clock; SPP relocates Patterns and Song sections/repeats while stopped. External
Stop preserves the paused Song lease; local Stop releases it. Live recording
remains separate work.

## 3. Pattern and voice models

The shared `sequencer/pattern_data.hpp` model contains 16 rows, up to 64 steps
per row and four parameter locks per step. The default length is 16 steps.
Row r addresses Track r. A step owns velocity (the default a new pad hit
starts with), probability, micro offset, retrigs and locks, plus two
independent representations that always persist together: four note lanes
(melodic rows) and a kit pad mask with sixteen per-pad velocities (drum rows).
Pad p is MIDI note `VOICE_PAD_FIRST_NOTE` + p (General MIDI drum range). The
bound Preset's type (drum or melodic, Stage 6a) decides which one plays: the
engine derives a 16-bit drum-row mask from the prepared map
(`SequencerVoiceMap::DrumTracks`, from `Preset::type`) and hands it to the
scheduler, which never looks at a Voice or Preset. There is no row flag in the
Pattern, so rebinding a Track to a drum or melodic Preset changes how the row
plays and is shown without losing the other representation. A Preset made from
a Voice takes its type from that Voice's mode. Empty or loading Tracks are
silent and never borrow another Track's Voice.
Retriggers repeat the primary hit's whole pad set at the original velocities and
step identity even when the pending pattern is edited.

**Kit steps.** Every set pad of a drum-row step fires at the same frame, in
ascending pad order, as its own hit (`lane` 0xFF, no gate) at that pad's
velocity. Probability, micro offset and retrig apply to the whole step. Each hit
is admitted separately like any single drum hit, so the per-pad limit, steal
group and protect fields (Stage 5) apply per pad. At most 16 hits come from one
step. The scheduler's per-tick bound is unchanged at 64 events
(`kMaxEventsPerTick`); a step that would pass it keeps the hits already queued
and drops the rest, lowest pads first, then later Tracks, exactly as melodic
lanes do (four Tracks of sixteen pads fill it exactly). The batch admitter
accepts at most 64 requests per frame and the engine has eight render lanes, so
a full 16-pad step can sound at most what admission and steal rules leave room
for; rejected hits are silent, never partial.

The foreground prepares immutable zone data and derives a compact lookup
when drum zones each own a distinct note within a sixteen-note window.
The callback then inspects only that pad's zone, retaining its velocity
bounds and fades. Wider ranges and overlapping layers keep the bounded,
ordered zone scan; empty and retired pads remain silent.

All resolved layers of one sequencer hit enter one callback-owned note group.
Compact costs are prepared before admission; surviving layers receive locks
and start at the current render-segment boundary.
Stealing retires whole groups, including all surviving layer/channel reservations;
a refused hit neither steals partially nor applies a choke. Group IDs provide a
release target independent of pitch or render-slot reuse. Melodic gates belong
to sounding group members and release at their sample deadline. Rendering
advances to each event frame before admission, preserving earlier audio when a
later event steals a group. Kit hits have no gate and run to their own end.

The target hierarchy is defined once in
[track-and-patch-model.md](track-and-patch-model.md): Patterns address Tracks;
Tracks hold Voices; a Kit is a drum-mode Voice; Songs own their
arrangement and tempo. The target default is 32 steps. Bank/Project/Song
storage have their own implementations and recovery gates. Melodic row data
shares the same Pattern owner and persistence path.

Digital voice playback is already implemented in `voice_manager.hpp`:
resident PCM16 mono/stereo, root-note-aware tuning, layering, choke/one-shot
semantics, region/fade/loop parameters, per-voice filter and envelopes.
Live filter edits reach release tails; envelope edits preserve an already
releasing/choked voice's release. The filter A/B console and its measurement
requirements live in [logging.md](../logging.md) and
[performance_monitoring.md](../performance_monitoring.md).

Browser audition streams a file without making it resident. Loading and
binding create the Voice used by Play. Binding state is reported by the
Daisy, not inferred from the frontend metadata cache.

## 4. Edits and protocol

`SequencerTransport` owns a complete committed Pattern and a lazily refreshed
edit mirror. The callback is their sole runtime writer. Playback and the
scheduler borrow the committed pointer. A separate `PatternExchange` buffer
belongs to the foreground only before a request or after its release/acquire
completion; all three backing allocations have engine lifetime and never move.

A launch first commits any outgoing edits, then exchanges the committed pointer
with the incoming exchange buffer. The foreground receives a complete outgoing
Pattern, including edits accepted while the launch was queued. Install/load uses
the same ownership exchange after stopping. Neither path copies a whole Pattern.
A cancelled queued launch returns the untouched incoming buffer. Epoch changes
still reject commands addressed to the old Pattern.

After replacement the edit mirror is stale. Its header is refreshed immediately;
fixed validity masks make an untouched step read from committed storage. The
first step edit copies only that step into the mirror; Track changes and note
recording refresh only their affected row, preserving previously edited steps.
At the existing stopped/step boundary, dirty steps, rows, header fields or motion
locks copy back to committed storage. A row subsumes step/lock edits. Page/note
readback and one-row-per-callback capture merge committed and pending data without
materializing the entire mirror. The mutable `pattern()` accessor materializes a
complete mirror for tests only; runtime code must use edits and row readback.

Song playback borrows immutable Project Patterns directly. The foreground
prepares the current section's exit copy in the existing exchange buffer;
Song exit adopts that buffer by pointer swap before releasing the Project lease.
A stale or unfinished copy stops scheduling while retaining the lease and queued
command order until the correct copy is ready. Prepared exits retain same-block
Play/Continue and subsequent edits; fallback restart latency depends on foreground
service. See [Song ownership](song-sequencing.md#data-and-ownership). Ordinary
section transitions remain pointer changes independent of foreground progress.
Invalid edits do not advance revisions.

The callback drains at most 32 queued commands because its sole producer is the
interrupted foreground; order and Stop responsiveness are preserved. A pending
Song-exit preparation leaves the unconsumed command suffix queued. Page/note
readback is coalesced and the Pattern exchange processes one owned request per
callback. The mirror adds validity metadata, not another Pattern allocation.
Complete full-queue/MIDI/SD DWT and physical
output acceptance remain in HV-005/HV-019.

The foreground Project pump observes capture completion before both allocation
and consumption. If the callback still owns capture at that observation, it
defers the consumer to the next pump; completion between two state reads cannot
skip first-Project allocation and produce a false no-memory result.

The ownership model is portable to RT1176; the performance conclusions are not.
Reassess copy costs, cache locality, code/data placement, interrupt contention and
callback headroom on identified RT1176 images and workloads. Daisy cycle counts
and accepted optimizations are baselines for comparison, not RT1176 acceptance.

Use the existing transport, pattern-op, playhead and MIDI messages in
[inter-mcu-protocol.md](inter-mcu-protocol.md).
MSG_SEQ_PATTERN_SYNC provides the pending-pattern page readback below.
KIT_OP is not a live competing Voice format.

Locks are stored by the pattern model and carried in `TriggerEvent`.
`apply_sequencer_block()` applies voice-scoped overrides to prepared layers before
whole-note admission. The
trigger-override and one-step lifetime rules are in
[param-locks-and-modulation.md](param-locks-and-modulation.md#2-parameter-locks).
Pure mapping/clamping tests cover that path.

## 5. UI surfaces

The existing Play page provides Pads and Keys with shared note lifecycle,
Track selection, binding status and live sound controls. Navigation and
threading are described in [ui-architecture.md](../ui-architecture.md).

The Notes button opens the confirmed four-lane editor and note-recording controls.
Live lock recording remains outstanding.
Pattern selection and Song arrangement exist; panel keys, LEDs and endless-pot
drivers still need physical integration and acceptance in
[panel-controls.md](panel-controls.md). Do not describe a debug-console
transport command as a completed panel workflow.

### Pattern files (as-built)

From the sequencer, choose **Shift → Patterns → Files**. Enter a name and choose
**Save copy**, or enter an existing name and choose **Load → Confirm**.
**New → Confirm** clears the working pattern and restores its default groove
settings. The keyboard's checkmark dismisses the keyboard; file operations
use the named softkeys.

Patterns are new-copy saves in `0:/wavex/patterns/<name>.wxpat`. Names use
1–23 ASCII letters/numbers, spaces, hyphens or underscores, without outer
spaces. Existing names are refused. The page reports the last successful
save/load name; it is not a dirty-state indicator or a file browser.

A pattern contains all sixteen rows and all 64 steps, including hidden steps,
mute, length, scale, swing, notes, velocity, probability, microtiming,
retriggers and stored locks. It contains no tempo, Track instruments or
runtime sample IDs. Loading stops sequencing after validation; current
melodic voices release while drum/live voices retain their own lifecycle.
Tempo, clock settings and Track bindings stay in the session. All four chord
lanes, gate lengths, pad masks and pad velocities are included; Song arrangement
is Project-owned.

The codec is [pattern_file.hpp](../../firmware/shared/wxcf/pattern_file.hpp):
WXCF file type 5, schema 2.0, one metadata chunk and sixteen row chunks
([format](pattern-management.md#pattern-file-format)). Older schemas are
refused and must be recreated.
Fields are explicitly little-endian; native C++ struct layout is never a
file format. Duplicate/missing required chunks, invalid field values, newer
major versions and truncation fail the load. Unknown chunks are skipped
incrementally within a 64 KiB file limit.

The foreground owns the FatFs job. It creates a unique temporary file,
checks every write and close, then renames to a previously unused destination.
Failed jobs remove only their own temporary. Interrupted temporary files are
ignored; this is not a claim of FAT recovery after arbitrary power loss.

One fixed pattern buffer crosses the callback boundary by exclusive
release/acquire ownership. Saving captures one row on each block without
scheduled triggers, restarts on intervening edits, and fails after 500
callback opportunities if no consistent capture is possible. Loading decodes
privately, then the callback installs the complete validated pattern and
discards that block's old-pattern events. Load/New block incoming pattern
edits and Play/Continue until completion; Stop, tempo configuration and
readback remain available. No filesystem work runs in the callback.

The storage pump advances at most eight codec records per main-loop service.
Accepted Save/Load operations stop the singleton streaming preview before
filesystem work, matching kit-save admission. Resident Track voices continue;
preview playback can be started again afterward. Read retries and rejected
requests do not repeat that stop. File status retains the active and last
completed request IDs. Read retries recover a lost completion without
replaying Save, Load or New.

## 6. Validation

The named-file path has host/sanitizer coverage for every truncated file
prefix, field/chunk validation, short writes, failed close/rename, retained
completion, capture retries and install ownership. The two-board test in
`tests/hil/test_pattern_files.py` passed on 2026-09-08: it saved/reloaded hidden
Track 16 / Step 64 data, rejected duplicate/missing names, exercised New and
Load confirmation/cancel, preserved tempo and bindings, and kept another
Track's held voice alive. Both device images compiled and flashed; real
touchscreen captures are `logs/sequencer-notes.png` and
`logs/pattern-files.png`. The whole Phase 2 gate and arbitrary-power-loss
recovery are not established by this focused test.

The later sustained write test found SD controller CRC/time-out errors and
missing directory entries. The default bus clock was reduced, and six
save/load cycles passed in a fresh diagnostic directory. Existing visible
files reload after restart, but new saves in the original test directory
still require recovery/recreation approval. The final ten-minute audio/grid
capacity run passed with file operations excluded; see
[the complete bench evidence](../callback-performance-log.md).


Host coverage includes scheduler event ordering and timing, transport edits
between steps, probability/retrigger boundaries, tempo-follower state,
command-queue handoff, Track mapping, scoped snapshot revocation and voice
rendering and voice-scoped lock application. The hardware regressions in
`tests/hil/test_sequencer_tracks.py` exercise four independently released
Tracks (including Track 16), rebinding and SFZ import during sequencing, and sample-edit
refresh for subsequent hits.

Hardware acceptance remains in the roadmap: audible pitch across the Keys,
SFZ root-note behavior, sample-loop behavior, live parameter sweeps,
sample-offset triggering, MIDI sync/jitter, peer restart during playback,
DWT callback headroom and an eight-voice zero-underrun soak.
No performance improvement is claimed without the corresponding DWT result.

## Related

- [Voice and sample ownership](voice-model.md)
- [Melodic sequencing target](melodic-sequencing.md)
- [Testing guide](../testing_guide.md)


## Touch grid implementation

The main menu's Sequencer page shows four Tracks by sixteen steps, with
Track and step paging across sixteen Tracks and sixty-four steps. Touch a
cell to select its Track/step and toggle it; drag the tempo, swing, length,
scale, velocity, probability and note tiles to edit. Play/Stop leaves the pattern
running across navigation. Shift exposes Track mute, Step off and confirmed
Clear row (all sixty-four steps, including locks and hidden pages).

Daisy owns the pending pattern and publishes requested sixteen-step windows
from the callback through a snapshot mailbox. Request IDs reject stale
responses after a page/Track change. The UI disables unread cells and retries
lost readback; link loss invalidates its editable cache. Main-loop UART
publication retains unsent state, including a coalesced 25 Hz playhead.
Tempo configuration preserves transport position.

**Kit view.** When the focused Track's bound Preset is a drum Preset (the type rides
`MSG_TRACK_BINDING`; `trackIsKit()` is the one place the page decides) the four
grid rows are four of the kit's sixteen pads instead of four Tracks, and the
columns are the same sixteen-step window. Row labels read `Pad n` / `Note m`;
the Pads -/+ softkeys page the sixteen pads in fours as Tracks -/+ page Tracks.
Touching a cell toggles that pad on that step; a new hit takes the step's
default velocity. The VELOCITY tile shows the selected cell's pad velocity
(read with the single-step `MSG_SEQ_NOTES`, which carries all sixteen) and the
encoder or tile edits it; on a dark pad it edits the step default instead. The
seventh tile (PAD, which replaces NOTE) moves the cursor pad. Melodic Tracks keep the Track-row view
and the Notes page.

The connected-board regression test covers edits at Track 16/step 64, tempo
and swing changes, navigation while playing, and confirmed row clearing
through on-screen softkeys. It does not verify physical panel wiring, audible
timing, external MIDI synchronization or the Phase 2 gate.


### Per-step parameter locks

Sequencer → Shift → Locks edits four voice-scoped overrides on the selected
step. Tapping a step in this view selects it without toggling the note.
The existing pattern codec retains every lock, including hidden steps.
Application, mappings and the future live-recording/analog scope are documented
in [param-locks-and-modulation.md](param-locks-and-modulation.md).


### Project Pattern selection

The stopped slot manager is implemented separately from standalone files:
[Pattern management](pattern-management.md). It captures the outgoing working
Pattern and installs the selected slot without changing session settings.
Queued launch switches on the Daisy full-loop boundary with intra-block frame
offsets. [Song execution](song-sequencing.md) counts repeats and advances sections
on the same clock, with immutable Pattern references and explicit stop/loop rules. No UI timer schedules musical events.

### Same-frame admission cost

The callback groups contiguous scheduler events at the same sample frame. It
selects compact immutable zone indices and plans whole-note channel/layer costs
first; only surviving layers receive full parameter copies, locks and DSP
initialization. Earlier accepted notes still consume their group IDs and random
sequence positions and apply admitted choke effects. Different sample offsets
are separate batches. The bounded planner uses at most the configured render
slots, and selection storage is capped by the scheduler event limit. See the
[measured pressure result](../callback-performance-log.md#same-frame-admission-batching--2026-09-20);
the later melodic integration adds chronological rendering and gates; saved
allocation controls share the prepared Track policy.
