# Project, menus, mixing and voice channels

**Status:** Stereo/Mono rendering, saved Voice/Track allocation controls,
Mono held-key fallback and Project persistence are implemented with host,
compile and selected two-board coverage. Listening, physical controls, reboot
recovery and the complete soak gate remain open. The Project file now has eight
named Scene mix snapshots; the Daisy Project session can store its accepted
Track mix into a slot and retain it through Save/Load. Scene GET/STORE/CLEAR
requests dispatch on Daisy with correlated status; Recall applies an immutable
Track mix snapshot at the next bar/control-block boundary. Since Stage 7d Scenes
are mixer snapshots: Play → Mixer's Scenes view (Recall, Store; Clear on Shift, the slot
chosen by the encoders), with fresh correlated status.
Effects and drift retain their target/proposal status. Updated 2026-09-26.
This document consolidates the terminology and menu discussion so the remaining
work can be scheduled. It distinguishes current behavior, requested changes and
proposals; the [roadmap](../roadmap.md#next-steps-and-backlog) owns task order.

## Contents

- [Terminology and ownership](#terminology-and-ownership)
- [Menu structure](#menu-structure)
- [Scenes and Songs](#scenes-and-songs)
- [Track and Voice mixing](#track-and-voice-mixing)
- [Stereo, Mono and channel capacity](#stereo-mono-and-channel-capacity)
- [Voice and Kit allocation policy](#voice-and-kit-allocation-policy)
- [Oscillator drift backlog](#oscillator-drift-backlog)
- [Implementation boundaries](#implementation-boundaries)
- [Related](#related)

## Terminology and ownership

| Entity | Owns or describes | Relationship |
|---|---|---|
| Project | The working session: Track setup, mixer, Patterns, Songs, settings, asset references and Scenes | Top-level save/load unit |
| Track | Voice assignment, MIDI routing, mix strip and allocation-policy overrides | 16 per Project; shared selection across pages |
| Voice | A reusable sound: one oscillator, its map, filter, amp, envelopes, LFOs and modulation; saved allocation defaults | Loaded into a Track; saved as WXV; a Kit is a drum-mode Voice |
| Oscillator | One sound source and its source settings | One per Voice; a stereo sample uses two render channels |
| Sample / Zone | Sample is PCM plus metadata; Zone maps a Sample to key/velocity ranges | Zones reference Sample Pool entries; files persist asset references |
| Pattern | Musical events and parameter locks addressing Tracks | Project codec supports 128 named slots; Pattern changes preserve Track assignments |
| Song | An ordered arrangement of Pattern references and repeats | Project codec supports 16 Songs, each with up to 128 entries |
| Scene | A named snapshot of the 16 Track gain, pan and mute settings | Project-owned; eight file slots; Store/Recall/Clear implemented |
| Bank | A saved 128-slot Voice set | Target: Load Bank fills the Project's 128-slot Voice Pool ([decision](../architecture.md#numbered-pool-slots-bank-load-and-program-change-decided-2026-10-06)) |
| Voice instance | One resolved note/layer with sample cursors, envelopes and modulation | Temporary engine allocation; a stereo voice uses two render channels |
| Render channel | One mono lane of a voice's audio processing | Allocated from a configurable global budget; distinct from Tracks, MIDI channels and hardware outputs |

**Performance needs no separate saved object.** Its current meaning is the live
Track and mixer setup already owned by Project. Existing design documents use
“one Performance per Project”; read that as Project settings, not another file
or a second independently managed hierarchy. The existing Project data type
already stores Tracks directly.

Project Save copy/Load owns Track routing and mix, the Voice Pool,
Patterns, Songs, Scene slots and global LFO settings.
[Settings ownership](settings-ownership.md) defines defaults and reset scope. Device settings stay in ESP32 NVS: USB MIDI port
mode, panel pot calibration and saved display brightness. Display brightness
previews live, then Settings → Display → Save brightness commits it; leaving
without saving restores the last saved level. NVS failures keep that last
confirmed value and never erase calibration. Quantized Scene Recall is implemented; Song references and macros remain future
work. Physical reboot and recovery checks remain open.

## Menu structure

The former Track page already provided central Voice assignment and MIDI
routing. Renaming it Performance and adding Track level/pan was the first step.
The root is now **Project**, exposing assignment, MIDI, level, pan/balance and
mute. Project is the setup owner; there is no separate Performance save object. It is useful independently of sequencing and should remain globally
accessible.

Navigation direction (Tracks/Mixer is exposed directly on Project today):

```text
Project
  Tracks / Mixer   — assign Voices, MIDI routing, levels, pan, mute/solo
  Scenes           — store, name and recall Project snapshots (future)
  Save / Load      — manage the complete session (future device integration)
Voice         — edit/save the selected Track's sound; browse Voices/Banks
Sequencer
  Pattern          — events, steps, locks and Pattern management
  Song             — arrangement and section recall (future)
```

This shows the affected areas, not a replacement inventory of every existing
menu. Project now contains the existing setup page; separate tabs for future
Scene and session-storage workflows remain a UI decision. No separate Performance save or
Scene-as-Project container is needed. Track event editing belongs in Sequencer;
Track assignment and mixing belong in Project. Preserve the selected Track
when moving between these views.

## Scenes and Songs

The Project file has **eight named Scene slots**, each containing the
16 Tracks' gain, pan and mute settings. File version 1.6 adds one optional
bounded chunk per occupied slot; older Projects load with empty Scene slots.
The Daisy-owned Project session is the storage authority. Its foreground
Store operation snapshots the accepted 16-Track mix and Save/Load retains it;
wire GET/STORE/RECALL/CLEAR from Play → Mixer reach that owner.
*Before Stage 7d (history):* the root menu's **Shift → Scenes** action opened
eight selectable slots. Touch
or turn the encoder to select; **Name** edits the next Store name. **Store mix**
captures the accepted mix, with a second **Confirm replace** press for occupied
slots. **Clear** also requires confirmation. Selection changes, stale status
and changes to the selected stored name disarm confirmation. **Project files**
opens the existing Save copy/Load workflow; Scene edits are only durable after
Project Save. **Recall** is enabled for occupied slots. Cards label queued and
recalled slots; a subsequent accepted mix edit or Project load clears the
recalled marker without changing the stored Scene.

The frontend validates and copies status under a task lock; only its LVGL
service timer updates widgets. Fresh request IDs, completion IDs and operation
matching gate edits. Disconnect or a ten-second unconfirmed operation expires
pending UI state without replaying mutations. A matching busy reply keeps a
slow-clock recall pending past ten seconds. Read-only polling resumes and
the user must inspect the resulting slots before retrying. These are host-tested
behaviors; [HV-040](../hardware-validation.md#hv-040--scene-storage-and-menu)
retains panel, persistence and recovery acceptance.

Future additions can include macro values,
effect sends and selected modulation parameters after those systems exist.

Use explicit **Store/Update Scene** to capture current settings. Editing a
fader after recall changes the live setup; it does not silently overwrite the
stored Scene. Show the active Scene, modifications and any queued recall.

A Scene does not reload Voices, sample maps or PCM. Those belong to the
Project's prepared working set. Recall must use resident state and publish one
coherent change at an audio/control boundary, with gain ramps to avoid clicks.

As-built manual recall:

- Callback admission captures the next four-quarter-note bar on the absolute
  96-PPQN transport grid, independently of Pattern length. The complete mix is
  applied on the first audio block at or after that boundary (less than one
  block late, never early); while stopped it applies on the next block. Tempo
  changes retain the musical target through the scheduler's frame mapping.
- Stop, seek or restart after callback admission cancels the queued recall with
  `SCENE_CANCELLED`. A request first admitted while stopped applies immediately.
  A lost frontend connection does not cancel an already accepted backend job;
  reconnect reads its state without replaying it.
- Foreground Scene definitions remain Project-owned. One bounded snapshot is
  borrowed by the callback until its release/acquire acknowledgement. The
  foreground updates accepted mix readback only after that acknowledgement.
  Mix edits/readback and conflicting Project/Pattern file operations wait while
  recall is outstanding; notes, expression and MIDI clock remain live. A second
  recall, Store or Clear reports busy. Store
  and Recall during Song playback still report busy in this first manual path.
- Gain/pan slew from their current values over 5 ms at block rate. Mutes retain
  the existing short ramp. Master and transient solo remain unchanged. Later
  live mix edits win; an edit does not silently rewrite the Scene. Voice
  modulation and Pattern locks retain their own sound-parameter authority.
- Active/recalled identity is session telemetry, not a persisted Project field.
  Clearing/replacing that slot or changing the accepted mixer targets removes
  the marker. No Scene includes a Pattern selection or asset dependency.

Remaining Song-reference design:

- A Song entry may reference a Scene alongside its Pattern. For example,
  “Verse: Pattern 3, four repeats, Scene 1” then “Chorus: Pattern 7, Scene 2”.
- Apply the Scene once on entering that Song entry. Repeats retain subsequent
  live edits; an entry without a Scene leaves the current mix alone.
- Keep Pattern selection separate from Scene state initially. The older Scene
  draft's optional Pattern reference is an alternative, not a second authority
  over Song transitions.

Before adding Song references, settle missing/deleted references and whether
restarting an entry reapplies its Scene. Save/reload preserves stable Scene
slot identities. Extended Scene automation and macros remain roadmap work.

## Track and Voice mixing

The Voice controls its sound character and preset loudness. The Track
places that sound in the Project's mix. They compose rather than overwrite one
another: Voice gain 0.5 with Track gain 0.5 gives gain 0.25 before other
velocity, envelope and master factors. Two Tracks can use the same Voice
preset with different mix levels without changing the saved preset.

Project's mute control edits a user mute target. Sequencer Solo has a separate
temporary mask: manual mutes take priority, and clearing Solo restores current
mute targets, including edits made while soloed. Pattern row mute separately
stops row triggering and does not replace the Project mix.

Current pan combines Voice/zone placement with Track pan offset and
clamps the result. For the stereo implementation, interpret that effective
control as balance; for mono, retain the current linear pan law.

Track EQ and effects are future work. Voice filtering remains part of
sound design, per voice. Future Track EQ/inserts process the Track sum; Track
send amounts route that mix to shared effect buses, whose returns feed the
master. Exact EQ, insert/send order and pre/post-fader options require a DSP
budget and an explicit design. A level/pan implementation does not imply those
processors already exist.

## Stereo, Mono and channel capacity

**Implemented:** Stereo samples preserve both channels by default. The
oscillator exposes a **Mono** boolean, saved with the Voice, default Off. On explicitly
combines stereo to `(L + R) / 2`; a native mono sample remains mono in either
setting. PCM on disk is unchanged. This is independent of mono/legato keyboard
polyphony modes.

One oscillator can read a stereo waveform: its left and right samples share
one playback cursor, rate, loop and envelope timing. Stereo requires independent
left/right filter state. The oscillator's source does not by
itself mean more than one voice.

Reserve channels for the lifetime of the note, including release:

| Resolved sources in a note | Channel cost |
|---|---:|
| Native mono source, or stereo with Mono enabled | 1 |
| The oscillator preserves a stereo source | 2 |

A zero-level oscillator can become audible through live edits, so level zero
alone must not release its reservation. A layered Voice can resolve one
note into several voices; each voice consumes its own channel allocation.

The global render budget is `WAVEX_AUDIO_CHANNEL_BUDGET` in
[hardware_config.h](../../firmware/shared/config/hardware_config.h), with a
default of eight. Allocation and fixed storage derive from configuration,
so a future MCU can support more without finding hard-coded limits. `WAVEX_NUM_VOICE_INSTANCES` counts note slots and defaults to the channel budget,
so increasing the budget also increases all-mono capacity. A separate note-slot
override may impose a lower capacity.

Examples at the requested default: eight mono voices, four stereo voices, or
three stereo plus two mono voices. Admission must never exceed the budget.
Retain deterministic stealing, preferring release tails then oldest voices;
a stereo trigger may need to steal two mono voices. Mono changes apply to new
notes, keeping held notes' channel reservations stable.

Stereo balance at center preserves both channels. Turning left attenuates
right and vice versa; hard left silences the right channel rather than moving
its content left. Forced mono uses the existing downmix and mono pan behavior.

RAM Voice voices now preserve stereo through their submix, independent
filters and shared envelope; forced Mono retains the previous downmix behavior.
A mono source is centered at half gain on each side when paired with a stereo
source, preserving its center level. Streaming audition remains its separate
stereo path and does not inherit a Voice oscillator's Mono setting.
Sample metadata `channel_mode` controls and RAM-path reconciliation remain
separate Sample Edit work. The channel
budget describes Voice rendering, not the number of codec outputs or a
promise that audition, FX and other callback work have no cost.

## Voice and Kit allocation policy

**Implemented 2026-09-20:** Voice/Kit defaults and independent Track
inheritance/overrides, saved formats, Apply/Revert, confirmed UI controls and
Mono held-key fallback. Physical MIDI latency, audible transitions and the full
capacity gate remain [HV-019](../hardware-validation.md#hv-019--note-group-allocation-policy).
**Per-pad refinement implemented 2026-10-08** (Voice/Preset Stage 5): pad limit,
steal group and Protect for kit pads, stored in WXV 2.1 and edited on the Pad
Sound page. The global render budget is unchanged. Audible checks remain in
HV-019.

The [filter-quality proposal](virtual-analog-filters.md#polyphony-follows-measured-processing-cost)
would add measured DSP reservations alongside slot/channel limits, allowing
fewer voices for more expensive filters. It remains unimplemented; existing
group identity, local caps and stealing semantics stay authoritative here.

### Settings and ownership

| Setting | Values | Meaning |
|---|---|---|
| Play mode | Poly / Mono | Mono permits one musical note at a time; independent of the oscillator's stereo-to-Mono downmix switch |
| Polyphony | Auto / 1–8 initially | Maximum simultaneous note groups, including release tails; Auto adds no local cap |
| Steal from | Own only / Own first / Any | Eligible victim scope and preference when capacity is exhausted |
| Pad limit (kit pads) | Inherit / 1–8 | Implemented. Maximum note groups for that pad; a new hit at the limit replaces that pad's own oldest group, even with spare capacity and even for a protected pad. Inherit adds no pad cap |
| Steal group (kit pads) | Off / 1–8 | Implemented. Pads sharing a group are preferred victims of each other (closed, pedal and open hats), ahead of other pads, under the Kit cap and global pressure. Off means the pad alone |
| Protect (kit pads) | Off / On | Implemented. A protected pad's sounding groups are never victims of other pads, steal groups, the Kit cap or other Tracks; only that pad's own limit replaces them. This is the decided victim-protection policy |

The user requested Voice/Kit controls. Kit-wide plus per-pad settings are
implemented as above. A one-voice kick and a four-voice cymbal should be possible without
making the whole Kit monophonic. Choke groups still express deliberate
interactions such as a closed hat stopping an open hat.

Sound defaults are saved in WXV's optional Allocation chunk (0x0070, version
1.0; mode/limit/steal and a zero reserved byte). Missing chunks default to
Poly/Auto/Any even if the inert legacy `poly_mode` was nonzero. Projects write
version 1.2 Track chunks: bytes 269–271 hold mode (bit 7 means inherit), limit,
and steal scope. Older Track chunks require zero reserved bytes and default to
Use Voice. Legacy `poly_limit`/`priority` fields remain inert metadata;
they are never reinterpreted as these settings. Banks embed the same WXV codec.

The Voice sound undo point includes its policy. Track overrides have an
independent undo point and survive Instrument replacement; a new or loaded
Project resets that undo point. Apply retains edits in the session; Save copy
persists them. A Track override never mutates the Voice default.

Stage 6a of the Voice/Preset roadmap: with a Preset of several refs the note
group's policy is the Track override when one is set, otherwise the Voice
policy of the first ref whose key and velocity window matches the note (the
prepared key carries it); the pad fields of a kit come from the key that
fired. A Preset of one ref therefore behaves exactly as the single bound Voice
did.

At runtime, "own" means the requesting Track's loaded Voice instance,
with a binding generation. Two Tracks loading the same WXV remain independent.
For a pad override, own means that pad in that Track instance; **Own first**
can search other pads of the same Kit next, then other Tracks. The aggregate
Kit cap remains an upper bound over all pads. Never key ownership by shared
Sample Pool ID or file path.

Limits are ceilings, not reserved capacity or guaranteed minimum polyphony.
Eight stereo notes may require sixteen render channels; the configured engine
still decides whether those resources exist. A future MCU may expose larger
limits without changing their meaning. Own-only controls what this sound may
steal; it does not prevent other sounds from stealing it. Victim protection,
priority and guaranteed reservations are separate policy questions, not
implicit consequences of a cap. The exception is **Protect** on a kit pad,
the decided victim-protection policy: protected groups are excluded as victims
everywhere except that pad's own pad limit. A protected group still occupies
capacity, so with every sounding group protected a new unprotected hit is
refused rather than stealing.

### Note identity and mono behavior

Use a stable trigger-group identity for every admitted musical note/hit. One
group contains all resolved layer voices and their channel costs. Stereo L/R
remain inseparable inside one voice.
Count the musical group once for the user-facing polyphony limit, while
accounting for every layer slot and render channel against global capacity.
The live sampler and sequencer now submit each resolved note as one group.
Foreground queue admission publishes one compact press with its original Track
mask, regardless of the number of layers. The callback borrows its acquired
immutable prepared map and commits complete layer reservations. Same-frame
sequencer admission uses compact prepared metadata and initializes only surviving
layers, preserving admission order, chokes, identities and random sequences.
Different sample offsets remain separate batches; the measured result and open
capacity checks are in [the callback log](../callback-performance-log.md).

Live presses have FIFO identity per input source and pitch. MIDI channels and
explicitly addressed Tracks are separate sources. A note-off consumes the oldest
unreleased press, including a refused or stolen press, and releases only its
surviving groups. It does not re-route through current MIDI settings or release
sequencer groups. Track replacement revokes queued old-binding triggers without
allowing an old key release to touch a replacement. Velocity-zero Note On is a
release; unmatched offs do not consume future presses. One-shot layers still
ignore normal key releases.

The fixed 64-event queue admits at most 32 routed requests and 32 input events
per callback. With any Mono Track, sixteen routed input requests reserve the
other sixteen admissions for at most one final held-key fallback per Track. Overflow offs retain per-source/pitch serial watermarks, including
older triggers still waiting behind that work limit. Input counters and this
CPU-only handoff live in explicitly initialized DTCM. A source/pitch serial never
wraps into an old identity: after UINT32_MAX presses, new presses on that key
are refused until engine reinitialization. Burst queuing can add multiple blocks
of latency; this bound is not a claim that every burst meets physical MIDI latency.

Mono caps admission at one group. Gated keyboard presses use last-admitted-key
priority and full envelope retrigger. Releasing an older key leaves the current
key alone; releasing the latest retriggers the last admitted key still held.
The callback owns a fixed 64-entry held-key ledger independent of render slots.
Global stealing does not discard held keys. A full ledger refuses new Mono
Track requests without evicting a key or changing note-off identity. Admission
refusals never enter that ledger. Binding retirement and Poly/Mono transitions
clear the affected Track's held keys. All-one-shot groups and drum Voices
retrigger/replace without fallback. Legato, portamento, continuation and
click-free stealing are not implied by Mono.

Fallback requests coalesce to the final held candidate for each Track at the
end of a callback. A refused fallback is not retried every block; another key
change can cause a new request. Overflow release watermarks cover the held
ledger as well as surviving voices and queued triggers.

### Admission and stealing

Resolve the entire incoming group and its effective policy before mutating
the allocator. Plan a bounded set of whole-group victims, then commit only if
both local caps and the physical slot/channel budgets can be satisfied:

1. Enforce a pad cap, if present, by replacing that pad's own group(s)
   (release-first, then oldest). This applies to protected pads too.
2. Enforce the Voice/Kit cap using groups in that Track instance. Victims come
   from the new pad's steal group first (when set), then the Kit's other pads;
   protected groups are excluded. These
   cap checks happen **even when there are globally free slots**.
3. Use free global capacity for any remaining resources needed.
4. Under global pressure, apply **Own only** (no external victims), **Own
   first** (local victims before external candidates), or **Any** (global
   candidates using the normal victim ranking). The new pad's steal group is
   preferred in every scope, and protected groups are never candidates.
5. Within an eligible scope, prefer groups entirely in release, then oldest
   onset, with a stable tie-breaker. If none of the permitted victims can free
   enough capacity, reject the new group without partially stealing others.

At a local cap, stealing another Track cannot substitute for removing one of
the capped sound's own groups. Conversely, an own-only sound with no current
notes may be unable to start when other sounds fill the pool. This is expected
policy behavior, not an allocator fault.

Whole-group planning matters when a stereo or layered note needs several mono
victims. Keep selection bounded by configured voice/group capacities; no heap,
locks, filesystem work or partially published policies in the callback. M7
remains the sole runtime allocator if the proposed M4 I/O split is adopted.

Choke release still occupies channels until it ends or is explicitly reclaimed.
Define whether a rejected trigger applies its choke before implementation;
the proposed transactional rule applies choke only for an admitted trigger.
Steal/retrigger transitions need an audible click check and a bounded
transition strategy that includes any temporary tail processing in the global
budget. Do not promise click-free stealing from a metadata-only policy change.

Policy edits apply at a callback boundary. Existing notes can finish; a lowered
cap is enforced on the next attempted admission rather than cutting notes as
the control moves. Legacy files with no allocation settings retain current
Poly / Auto / Any behavior. Explicit old Track fields remain inert metadata as described above.

### Examples and acceptance

| Sound | Example setting | Result |
|---|---|---|
| Bass | Mono, Own only | Replaces its own note; cannot displace another Track to get started |
| Pad Instrument | Poly 4, Own only | Fifth note replaces one of its own; does not steal drums |
| Drum Kit | Poly 8, Own first | Recycles Kit notes before considering another Track under global pressure |
| Kick pad | Pad limit 1, Own only | Repeated kicks replace each other, not a cymbal |
| Cymbal pad | Pad limit 4, Own only | Allows overlapping hits, subject to the aggregate Kit/global budgets |

Voice editors expose defaults; Project/Track setup exposes inheritance
and overrides; Pad Map exposes adopted pad refinements. Labels must distinguish
**Mono play mode** from **Mono output**. Persist and round-trip policy before
adding UI behavior, and include allocation settings in the appropriate
Apply/Revert snapshot.

Required host cases include local caps with spare global capacity, own-only
refusal without side effects, independent instances of one WXV on two Tracks,
pad/Kit cap interaction, stereo/multilayer whole-group admission, release/choke
accounting, Mono held-key/repeated-note identity, policy changes and old-file
defaults. Hardware gates cover audible stealing/retrigger and worst-case DWT
cost during bursts at full capacity, with sequencer, modulation and audition.
Project's shifted softkeys open **Track poly** and **Sound poly**. Voice
editor stages other than Oscillator also expose **Polyphony** on Shift. Four
value tiles show inheritance, play mode, group limit and stealing; changing a
Track value creates an override. Confirmed snapshots and revision-checked edits
prevent stale pages from overwriting a replacement. A timeout reads back the
backend state and never automatically retries a mutation.

### Runtime admission foundation — 2026-09-18

[`note_group_admission.hpp`](../../firmware/daisy/src/audio/note_group_admission.hpp)
implements a pure, fixed-capacity victim/reservation planner, used by
`VoiceManager::TriggerGroup`. The callback derives the active snapshot from
live render slots, then commits admission without interleaved mutation. It
uses the resolved saved policy for live and sequencer notes.

| Record | Source of truth and lifetime |
|---|---|
| Owner | Track number plus nonzero binding generation. Shared WAVs and two instances of one WXV do not share ownership. |
| Group | One admitted musical trigger, with a unique increasing 64-bit ID, remaining layer-slot mask, total reserved channels and whether all remaining layers release or will be choked by an admitted request. |
| Request | The entire resolved trigger's slot/channel costs and one already-resolved Poly/Mono, Auto/1–8, Own only/Own first/Any policy. |
| Plan | Whole-group victims, all their retired render slots, and deterministic lowest free slots for the incoming trigger; every failure returns empty masks. |

The callback owns group IDs and Track binding generations. Group IDs also
order onset age; zero is reserved. Exhaustion refuses new notes until engine
initialization with audio stopped; IDs do not reset on Track or transport stops.
Track retirement kills all its voices before advancing its binding generation.
`ReleaseGroup(id)` ignores stale identities and respects one-shot layers.
Live note-offs use source/pitch FIFO identities and cannot release sequencer
groups. As individual layers end, their slots and
channel reservations leave the group; its identity survives until the last layer
ends. Choke/release tails remain charged until actually retired. Victim ranking accounts for the incoming note's prospective chokes without
changing envelopes; a group is eligible as releasing only when all surviving
layers already release or will be choked. Choke effects apply only after
successful admission and before starting any sibling layer,
so a rejected note cannot choke and a layered hit cannot choke itself.

Planning enforces the local cap first, including release tails and even when
global capacity is available. Global pressure then follows the selected scope;
within a scope, entirely releasing groups precede held groups, then older IDs
win. A local cap never evicts another Track as a substitute for an own victim.
The planner validates disjoint slots, unique identities, valid owners and channel
totals before choosing victims. Searches and bit operations are bounded by the
configured capacity (up to 64); there is no allocation, I/O or mutable global
state. That bound is not a measured callback-cost claim.

Host cases cover layered/stereo retirement, cap reduction, foreign release
versus own held victims, binding-generation isolation, rejection after tentative
victim selection, independent channel/slot exhaustion and the highest mask bit.
An exhaustive four-slot test enumerates victim subsets independently to check
feasibility and resource conservation. Cortex-M7 compilation supplements these
checks; audible transitions, callback DWT and the complete workload remain
[HV-019](../hardware-validation.md#hv-019--note-group-allocation-policy).

Remaining work is the audible transition/capacity gate and optional pad policy
refinements. No click-free transition or physical MIDI latency claim follows
from the host and console-injected checks.

## Oscillator drift backlog

**Backlog only, requested 2026-09-14.** Emulate small pitch differences between
voices. Default amount should be zero,
so existing sounds retain their tuning.

Candidate behaviors:

- **Note-on variation:** sample an independent signed random pitch offset for
  each voice/oscillator at note-on; hold it for that note's lifetime.
- **Continuous drift:** evolve a slow, smooth independent signal per
  voice/oscillator, using a low-frequency oscillator or smoothed random targets.
- Allow either behavior or a controlled blend, bounded by an amount in cents.

A single Voice-level amount could scale the variation. A
global device control could be a master scale, but must not silently become
another owner of saved Voice tuning. Scope, rate, distribution, retrigger,
seed/reproducibility and whether combined modes share one total pitch limit
remain decisions. Stereo L/R must share the same drift to preserve their phase
relationship. Reuse the existing oscillator pitch modulation path where useful;
keep random generation and smoothing bounded and measure callback cost before
promoting this work into the roadmap phase.

## Implementation boundaries

Schedule from the [canonical roadmap](../roadmap.md#composition-and-performance-workflows):
complete hardware verification of channel allocation and Mono renderer/UI
changes, then continue Project/Mixer integration within the
current Phase 2 dependencies. Scenes/macros and effects retain Phase 5 placement.
Drift remains unscheduled.

Stereo acceptance includes independent L/R interpolation/filtering, explicit
Mono downmix, mixed-cost stealing and release accounting, alternate macro
capacity builds, Voice save/load and Apply/Revert, and audible pan/balance.
Measure before/after DWT callback load at the same workload, then test the full
budget with stereo oscillators, streaming audition and active modulation. Host
checks and compile success do not close the hardware or one-hour soak gates.

## Related

- [Track and Voice model](track-and-patch-model.md)
- [Project persistence](project-persistence.md)
- [Output routing and mixer](output-routing-and-mixer.md)
- [Scene and macro draft](scenes-and-performance.md)
- [Oscillator source types](oscillator-sources.md)
- [Callback performance evidence](../callback-performance-log.md)
