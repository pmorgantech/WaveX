# Sequencer context

**Status:** design settled in roadmap stage
[2.S S0](../roadmap.md#2s--sequencer-out-of-the-audio-callback) on 2026-12-11.
The skeleton is built (S2, 2026-12-12): PendSV at priority 7, the
prepared-block ring, the feedback queue and the §8 counters, in
`firmware/daisy/src/sequencer/sequencer_context.hpp`. Since S3 (2026-12-12)
the context owns the transport and prepares each block one ahead
(`PreparedBlockBuilder`); it runs synchronously at the end of the callback
until S5 ([§10](#10-decisions-and-open-points)). The arp and the live
recorder stay in the callback until S4. The as-built ownership is in
[sequencer.md](sequencer.md#1-ownership-and-execution). This document is the
target for stages S4–S5; S3 changed §3 and §4 where noted.

## Contents

- [1. What moves and what stays](#1-what-moves-and-what-stays)
- [2. Execution](#2-execution)
- [3. The prepared block](#3-the-prepared-block)
- [4. Handles, gates and cleanup](#4-handles-gates-and-cleanup)
- [5. Feedback from the callback](#5-feedback-from-the-callback)
- [6. Timing rules](#6-timing-rules)
- [7. Ownership](#7-ownership)
- [8. Measurement](#8-measurement)
- [9. Failure handling](#9-failure-handling)
- [10. Decisions and open points](#10-decisions-and-open-points)

## 1. What moves and what stays

The audio callback keeps only the work that needs the voices' state at the
moment a note starts. Everything that decides *what* plays and *when* moves to
a new **sequencer context**.

| Moves to the sequencer context | Stays in the audio callback |
|---|---|
| Sequencer command queue (transport, Pattern ops, slot edits, record control, MIDI clock) | Live notes: drain, routing, voice preview |
| Pattern exchange, step-boundary commits, Song section changes and exit | Voice-map acquisition and the voice-stop fence |
| `BuildSlotPage`/`BuildNotes` readback, playhead and lock-notice publication, Pattern capture for save | Preset resolution: `Select`/`Describe`, round-robin state |
| Scheduler tick, tempo follower, clock-out generation | Admission (`TriggerBatch`), survivor materialization, parameter locks, voice setup |
| Arp event generation and arp note lifetimes | Rendering, modulation, track mixer, global LFO, meters |
| Live recorder and live erase | Applying the prepared block's operations in frame order |
| Gate ends, lane ends, Stop/seek/Pattern-change cleanup, mute mask, mixer-recall timing | Mapping note handles to voice groups |

**Why resolution and admission stay.** Admission decides stealing, choke,
pad limits and the channel budget from the voices that are sounding at that
frame, including live notes and natural note ends that the sequencer cannot
see. Materialization today copies parameters only for layers that survive
admission. Preparing every layer ahead would hold up to 64 events × four
layers of `VoiceTriggerParams` (about 250 bytes each) per block, roughly
64 KB, and cost up to about 256 materializations in the worst block. `Select`
also advances round-robin state that live and sequenced notes share. Moving it
would split that state and change how a key alternates when it is played live
over a running Pattern. Keeping all of this in the callback leaves sound and
voice allocation unchanged.

**What this buys.** Control-plane bursts leave the callback's deadline. In the
September worst block these were 74,673 cycles of transport, exchange and
playhead work plus 40,085 of other sequencer work
([log](../callback-performance-log.md)). Later fixes reduced them; S1
re-measures the current values. Sequencer code no longer needs ITCM, which
frees room for render code.

**What it does not buy.** Total CPU does not fall. Admission (84,440 cycles in
that block), materialization and voice setup remain in the callback. The
context must still finish inside the period, so the gate counts it
([§8](#8-measurement)).

## 2. Execution

- **Vector and priority.** PendSV, at NVIC preemption priority 7: below the
  SAI1 audio DMA (5) and SAI2 (6), and at the same level as the UART link (7),
  so neither preempts the other. The UART handlers are short; the UART RX DMA
  is circular, so a delay of a fraction of a millisecond loses nothing. PendSV
  is otherwise unused (only the startup file's default handler references it).
  Never use a peripheral vector that a later driver could claim.
- **Trigger.** The callback pends PendSV as its last action. Pending an
  already-pending PendSV is harmless; the handler loops until it has caught up.
- **Lookahead L = 1 block.** The handler prepares blocks until it has prepared
  the block after the one the callback just rendered: prepared frame
  P = R + L·B, where R is the start frame of the callback's current block and
  B is the block size. With the callback at its 2026-12-10 peak (about 62%),
  the context has at least about 180,000 cycles before the next callback.
  L = 2 would absorb a two-block burst but doubles the added transport latency
  and the ring memory. Revisit only if S2–S5 measure late blocks.
- **Preemption.** The callback preempts the context at any instruction. All
  state shared between them crosses through the two single-producer queues in
  §3 and §5, plus one latest-value mailbox. No locks, no interrupt masking
  in either context.
- **Code placement.** Context code may run from QSPI. Cache-miss variance then
  lands in the context, not in the callback deadline. ITCM stays reserved for
  callback code. In S2 (2026-12-12) the QSPI context was never late: at most
  4.2k cycles per run on the 2.C workload, with empty blocks.

## 3. The prepared block

One record per audio block, written by the context and read by the callback.

**Header:** absolute start frame, run epoch, Pattern epoch, tempo, playing
flag, mute mask (disabled rows and drum rows, whose lane notes end, as the
callback's `drain_sequencer` computed it before S3), and the operation
count. As built (S3) it also carries the scheduler's frame for the block,
its tick → frame timebase after the tick (§4), the position at the block's
start and the run epoch before the tick (both for the arp, until S4), the
record clock (§6), and whether the scheduler fired, for the global LFO's
retrigger.

**Operations,** in ascending frame offset, ties in today's order (by Track):

| Operation | Fields | Callback action |
|---|---|---|
| Trigger | offset, track, note, velocity, lane, handle (or none), arp flag, up to four locks | resolve, admit, materialize survivors, apply locks, record handle → group |
| Release | offset, handle | `ReleaseGroupAt(group, offset)` if the handle was admitted |
| End lane | offset, track, lane | `EndSequenceLane` |
| Cut | offset, Track mask, holds-only flag | `EndSequence` (Stop, seek, restart, Song end, Pattern change) |
| Mixer recall | offset | `TrackMixer::RecallTracks` from the existing recall mailbox |

The callback renders up to each distinct offset, applies the operations at
that offset, and continues, as `drain_sequencer` did with event frames.

As built (S3): Cut and Mixer recall apply at the block's start, before
anything renders; a Cut's offset is the frame its voices release at, which
`EndSequence` takes as a parameter. A Trigger also carries its gate end as a
tick (§4) and the cleanup release offset when a Cut later in the block ends
it. End lane is not emitted: each lane Trigger ends its own lane, as before.
Release waits for the arp in S4.

**Capacity.** Each slot holds two arrays, both in ascending offset. Triggers:
at most `kMaxEventsPerTick` (64) scheduler triggers plus one arp trigger per
Track, 80 records of 40 bytes (26 as designed; S3 added the gate tick and the
cleanup release offset, §4). Controls (Release,
End lane, Cut, Mixer recall): one Release per handle (80), one End lane per
lane (64) and four more, 148 records of 8 bytes. At the same offset the
callback applies controls before triggers, as `drain_sequencer` ended lanes
before admitting a frame's triggers. A slot is about 4.4 KB. Bounds are
compile-time constants with `static_assert`s; nothing can overflow at run
time.

**Placement.** The CPU-only part of D2 SRAM, not the first 32 KiB DMA region.
On the S1 profiling image (2026-12-11) `RAM_D2` holds 193,472 of 262,144
bytes (73.8%; about 67 KB free), callback code included. AXI SRAM has too
little margin: the profiling image leaves about 17 KB above `end`, against a
16 KiB heap reserve the linker asserts. S2 records before/after region usage
([size log](../firmware-size-log.md)).

**Ring.** Two slots with release/acquire indices. The context publishes a slot
only when it is complete. The callback consumes the slot whose start frame
equals its own block; it discards an older slot ([§9](#9-failure-handling)).

## 4. Handles, gates and cleanup

**Changed in S3 (2026-12-12): melodic gate ends stay per voice.** The design
below gave each melodic lane one handle. That assumes a lane's gated notes
never overlap, and they do: `gate_ticks` is not clamped to the step, and a
lane retrigger ends only held (gate 0) voices, so a long gate rings on under
the next note on its lane. A lane handle would release the wrong note, and
a pool sized for overlap needs voice-end feedback. Instead each Trigger
carries its gate end as a tick, the voice keeps it (`sequence_gate_tick`),
and `PrepareSequenceGates` converts it in each rendered slice with the
prepared block's timebase: the scheduler's tick → frame mapping after that
block's tick, the same function the scheduler uses (`TickTimebase`). That is
exactly the old behaviour, including tempo changes before a gate ends, and
the callback never reads the scheduler. Handles remain for arp notes (S4):
one per Track, which never overlap. The original design follows.

The context assigns a 16-bit handle to every sequenced note that needs a later
release: gated melodic lane notes and arp notes. Kit hits have no gate and get
no handle. The context keeps each handle's gate end as a tick, and emits
**Release** in the block where that tick falls, converted to a frame with its
current tempo. Because the conversion happens only when the gate becomes due,
tempo changes between note start and gate end still move the gate, as they do
today.

The callback keeps a fixed table of handle → note group (16 Tracks × 4 lanes
plus 16 arp notes = 80 entries). A refused Trigger leaves its handle unmapped,
so a later Release is a no-op. An arp note's next Trigger is preceded by a
Release of the previous handle at the same offset, which replaces
`ArpRuntime::End`.

This would have removed `PrepareSequenceGates`, `sequence_gate_tick` and
every scheduler call (`FrameAtTick`) from the callback. As built, the
scheduler calls are gone; the other two stay. The lane field and
`sequence_release_offset` stay, because cleanup still targets lanes.

## 5. Feedback from the callback

One single-producer queue, written by the callback and read by the context.
Every entry carries the absolute frame at which it happened in the rendered
audio.

| Entry | Producer site today | Context use |
|---|---|---|
| Live input (id, velocity, Track mask, frame) | `ObserveLiveInput` | arp press/release, live recorder |
| Live note overflow-released (id) | `OverflowReleased` checks | prune the recorder and arp held notes |
| Admission result (handle, admitted) | `TriggerBatch` admit callback | record arp notes only when admitted, as today |
| Tracks stopped (mask) | voice-stop fence | clear arp state and handles for those Tracks |

**Arp diversion stays in the callback.** A live note on an arp-enabled Track
must not sound directly. The callback clears those Track bits using the arp
configuration in the voice map it already holds, then forwards the press. A
latest-value mailbox carries the drum-row mask and arp configurations from
the callback (the map's sole consumer) to the context whenever the callback
acquires a new map.

**Capacity.** Sized for two blocks of the worst case: the live-note drain
bound (64), as many overflow releases, and one admission result per arp note
(only arp notes need one; a refused melodic trigger just leaves its handle
unmapped). That is 290 entries of 16 bytes. Each entry carries the low 32 bits
of its absolute frame. Overflow is counted and must stay zero. A dropped entry
can only cost a recorded note, never audio.

## 6. Timing rules

All times are on one absolute audio-frame axis. The scheduler runs at P; the
audio plays at R = P − L·B.

- **Sequenced events.** Unchanged: each lands at its sample offset in its own
  block.
- **Commands from the main loop** (transport, edits, Pattern launches, MIDI
  clock events) take effect at P, one block (1 ms) later than today.
- **Recorded input.** The recorder places live notes and recorded locks at the
  frame they sounded (from the feedback entry, or R for a command), converted
  to Pattern position with the scheduler's anchors. It never uses P.
  As built (S3, recorder still in the callback): each prepared block carries
  its record clock, the Pattern position, run epoch and play state at the
  block's start, captured before the tick. Live input records against the
  clock of the block it is heard in, and commands against the clock of the
  block just rendered. If the run or play state has changed since, the live
  position wins, so a note at Play or Stop never lands on a stale position.
  Arp notes record against the live (post-tick) position, as before.
- **Live erase** keeps its rule: erase the step that fires in the block being
  prepared.
- **MIDI clock in.** The follower attributes each clock to R, not P, so the
  scheduler leads incoming clock by exactly L·B. Without this, WaveX would
  play L·B late against external gear. As built (S3): the phase servo
  subtracts L blocks of phase from its error (`TempoFollower::SetLeadBlocks`).
  A host test checks both directions: uncompensated, the audio settles one
  block late; compensated, it stays on the clock. After a MIDI Start the
  servo pulls in the first block at its trim rate.
- **MIDI clock out.** Entries keep their prepared frame. The main loop sends an
  entry only when the published rendered frame reaches it, so clock out keeps
  today's alignment with the audio. Its existing stale-entry rule compares
  against the same published frame. As built (S3): Start, Continue and Stop
  are a separate control word, not ring entries, so they still go out when
  prepared, up to one block (1 ms) before the first tick of the run.
- **Mixer recall** at a bar boundary: the context finds the boundary frame and
  emits the operation in that block.
- **Global LFO and voice tempo stay in the callback.** They read tempo, playing
  state and run epoch from the block header. The global LFO's retrigger flag
  is "live note or Trigger in this block", as today.

## 7. Ownership

Every existing queue and mailbox keeps exactly one producer and one consumer.
Only the identity of the sequencer-side endpoint changes, from the callback to
the context:

- Sequencer command queue: main loop → context (was → callback).
- Page, notes, playhead and lock-notice mailboxes; clock-out ring; Pattern
  exchange and capture completion: context ↔ main loop.
- Track live updates, mixer controls, voice-map mailbox, voice-stop fence,
  live-note queue: unchanged (main loop ↔ callback).

New crossings, both single-producer: prepared blocks (context → callback) and
feedback (callback → context), plus the map-info mailbox (callback → context).

The main loop's unsynchronized reads of transport words (`EditRevision`,
`SessionSettings`, `IsPlaying`, `IsArmed`) keep their present tolerance: the
writer changes from the callback to the context, and both preempt the main
loop.

`architecture.md` §4.2 lists three execution contexts once S2 lands: audio
callback, sequencer context and main loop. It is still bare-metal with fixed
priorities and no scheduler.

## 8. Measurement

Counters in normal images (console verb and `DiagPushMessage`):

- context cycles per run (last, max) and runs per period;
- callback + context cycles in the same period (max);
- late blocks applied one block late, and blocks skipped while catching up;
- feedback queue high-water and overflows.

The [callback headroom gate](../performance_monitoring.md#callback-headroom-gate)
takes its decision band from the **maximum callback + context cycles in one
period**. It also reports the callback alone. It fails on any late or skipped
block, or any feedback overflow, regardless of band.

As built (S2): the `SEQCTX [RESET]` console verb on every image, and in
profiling images one `seq_context:` line per 5000-callback window, printed
after `callback_budget:`, whose maxima restart each window. `late` counts
blocks the callback rendered without their prepared block; `skipped` counts
blocks the context jumped over and slots the callback discarded as more than
one block old. A period runs from one `BlockStart` to the next. Its figure
adds the callback's inner DWT interval to the context cycles recorded in it;
context cycles exclude callback preemption but not other interrupts above
priority 7. Each counter has one writer, so a reset is applied by that writer
at its next run. The `DiagPushMessage` fields follow in a separate change.

## 9. Failure handling

- **Context late by one block.** The callback renders its block with no
  operations. The late block's operations apply at offset 0 of the next block,
  ahead of that block's own. Counted.
- **Further behind.** The context advances any block more than one behind
  without audible operations, keeping position, Pattern and loop counts in
  step. This is the rule the transport already applies to stale clocks.
  Counted.
- **Startup.** The callback renders without operations until the first slot
  arrives; the context starts after `SequencerTransport::Init`.
- **Stop while blocks are in flight.** Stop is a command; it takes effect at P
  as a Cut operation. Nothing already published is withdrawn.

## 10. Decisions and open points

Decided in S0 (2026-12-11):

1. L = 1. A late block plays one block late and is counted; further blocks
   are skipped silently.
2. Live notes stay in the callback, at offset 0, with no added latency. Their
   observers (arp, recorder) move to the context through the feedback queue.
3. Resolution, admission, materialization and locks stay in the callback;
   round-robin behaviour is unchanged.
4. PendSV at priority 7; context code may live in QSPI.
5. Prepared blocks: two slots in D2 CPU SRAM, about 5–8 KB.
6. Transport and edits take effect one block later. MIDI clock in and out are
   compensated, so external sync keeps its present alignment.
7. The gate measures callback + context per period, and fails on any late
   block.

Decided 2026-12-12: refactor first, flip last. S3 and S4 restructure the
sequencer into prepared-block operations and feedback while the callback
still runs `Run()` synchronously; S5 moves it to PendSV. The callback never
shares transport, arp or recorder state with a concurrent context.

Measure before relying on them:

- the context's worst case on the combined 2.C workload, with its code in
  QSPI;
- the current cost of each stage that moves: measured in S1
  ([callback log](../callback-performance-log.md#sequencer-context-baseline-2s-s1--2026-12-11)).
