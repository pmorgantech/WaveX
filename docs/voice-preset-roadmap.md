# Voice / Preset re-architecture roadmap

**Status:** accepted 2026-10-08; staged work in progress. It replaces [roadmap Phase 2.5 item 7](roadmap.md#phase-25--sampler-instrument-layer)
(the Project Instrument Pool migration) and revises
[architecture §5.3](architecture.md#53-musical-ownership-hierarchy-target-design-revised-2026-10-08).
**Baseline:** `feature/instrument-pool` at `5e854776`, preserved as
`backup/before-voice-refactor`.
**Source:** the WaveX v1 Design Spec (Grok conversation, 2026-10-04) and the
user's decisions of 2026-10-08 recorded below.

## Contents

- [Target model](#target-model)
- [Decisions](#decisions-2026-10-08)
- [What exists today](#what-exists-today)
- [Stages](#stages)
- [Open decisions](#open-decisions)
- [Recorded concerns](#recorded-concerns)
- [Deferred](#deferred)

## Target model

```text
Sample -> Voice -> Preset -> Track (Pattern rows, Songs, Scenes unchanged)
```

| Object | Definition |
|---|---|
| Sample | Unchanged: Sample Pool record, WAV plus sidecar. Audible only through a Voice. |
| Voice | The stored recipe. One sample-player oscillator with a key/velocity zone map (multisample or 16-pad kit), plus its own filter, amp, envelopes, LFOs, mod slots and polyphony cap. Kit Voices also have a per-pad instance cap, a steal group and a do-not-steal flag. Voices live in a Project Voice Pool and are referenced, never copied. |
| Voice instance | The sounding copy the engine admits for one note: its own sample position, filter state and envelope state. This is today's engine `Voice`. |
| Preset | The playable patch. A stack of up to **8** Voice references. Each reference has a key range, a velocity range, volume, pan and tune. Preset-wide settings are master volume, transpose, effect send and a type (drum or melodic). Presets live in a Project Preset Pool. Program Change selects a Preset. |
| Track | Unchanged count (16). References one Preset slot and owns MIDI routing, performance, allocation overrides and mix. Holds no drum/melodic flag. |
| Pattern | Unchanged structure. A drum step may hold several simultaneous pad hits. The sequencer chooses a pad grid or piano roll from the bound Preset's type. |

## Decisions (2026-10-08)

1. **Rename.** Instrument becomes **Voice**. Today's engine `Voice` (the
   sounding copy) becomes **voice instance**.
2. **One oscillator per Voice.** It is a sample player. Oscillator 2, the
   oscillator mix and the Wavetable source type are removed.
3. **Callback budget is not a gate for this work.** The DWT findings stay in
   [roadmap 2.C](roadmap.md#2c--callback-capacity-checkpoint) and are not
   repeated here.
4. **16 Tracks, Songs, Scenes and pattern chaining stay.** The spec's 8-track,
   no-Song limits are read as "do not expand further".
5. **GM pad layout.** Kit pads use MIDI notes 36–51. Stored WXI, Bank and
   Project files are wiped and recreated. Loaders refuse the old versions; there
   is no read compatibility for them.
6. **Preset stack depth: 8 Voices.**
7. **The Pool migration plan may be dropped entirely.** Its remaining steps are
   superseded by this roadmap; reuse whatever infrastructure fits.

8. **Base branch.** The work happens on `feature/voice-preset`, branched from
   `feature/instrument-pool`. The Pool's slot identity, revision, link commands,
   Bank and Program Change infrastructure become the Voice Pool and Preset Pool
   foundations instead of being rebuilt from `develop`.
9. **Pool sizes.** The Voice Pool and the Preset Pool each have 128 numbered
   slots. Program Change 0–127 selects Preset slots 1–128.
10. **Voice file extension: `.wxv`.** It replaces `.wxi` with the Stage 2 rename.
    Under decision 5, `.wxi` files are not read.
11. **A Bank saves Presets plus the Voices they reference.** Voices that no
    saved Preset references are not written to a Bank.
12. **Tracks always use Presets.** A Track binds a Preset slot or nothing; it
    never binds a Voice directly.
13. **Drum steps** store a 16-pad mask with per-pad velocity (Stage 4).

## What exists today

Audit of `5e854776`:

| Spec concept | Today | Gap |
|---|---|---|
| Voice | `Instrument` (`daisy/src/audio/instrument.hpp`): two `Oscillator`s, each with 32 `Zone`s; filter; 3 envelopes; 2 LFOs; 8 mod slots; `Allocation::Policy`; Keyboard/Drum `mode`. Lives in a 128-slot `InstrumentPool`. | Rename; collapse to one oscillator |
| Voice instance | Engine `Voice` (`voice_manager.hpp`): 8 mono render lanes, each with its own filter and envelopes | Rename only |
| Preset | Absent. A Track binds one Instrument. Layering works only by routing several Tracks to one MIDI channel. | New object |
| Multi-hit drum step | Drum rows emit one `step.note`. Melodic rows already carry 4 `NoteLane`s. | Missing |
| Drum/melodic type on the Preset | Stored on `Instrument::mode` and also on `TrackSteps.melodic` in every Pattern row | Two sources that drift |
| Per-pad caps and steal groups | Per-Track cap and steal scope only; per-zone choke groups | Missing |
| GM pads | Pads fixed at notes 60–75 | Change |
| Browse/Edit/Play and a global cursor | 8-card root menu. The only global selections are current Track and current Sample. PLAY_STOP and REC are page-local. | Large |

## Stages

Each stage is one buildable, tested commit (or a short series) on the work
branch. Every stage needs host tests and both MCU builds. Stages that change
audible behaviour also add a HIL or bench check, filed in
[hardware-validation.md](hardware-validation.md).

### Stage 0 — Branch and docs

- Create `feature/voice-preset` from `feature/instrument-pool` (decision 8).
- Accept this document, link it from `roadmap.md`, and mark Phase 2.5 item 7 as
  superseded.
- Add the target model to architecture §5.3, above the description of the
  current Instrument Pool implementation.
- The vocabulary tables in `features/track-and-patch-model.md` and
  `features/project-menu-and-voice-model.md` change with Stage 2, when the code
  names change.

### Stage 1 — One sample-player oscillator

- Remove oscillator 2, `osc_mix`, oscillator pairing (`PairOscillatorTrigger`,
  `PreparedTrack::secondary`) and `OscType::Wavetable`.
- Engine: drop the second sample cursor from the voice instance, and simplify
  `VoiceInstrumentParams`.
- WXI: drop the OSC2 chunk. Protocol: remove the oscillator index from
  `MSG_INST_OSC_*` / `MSG_INST_KEY_MAP_*` and bump `PROTOCOL_VERSION`.
- UI: the Osc tab and Sample Map show one oscillator.
- Record ITCM/SRAM/QSPI before and after.

### Stage 2 — Rename

Mechanical renames only, with no behaviour change. Two commits:

- **2a** Engine `Voice` → `VoiceInstance`. `WAVEX_NUM_VOICES` gets a matching
  name in `hardware_config.h`.
- **2b** `Instrument` → `Voice` across the engine, files (`.wxi` becomes
  `.wxv`, decision 10), protocol (`MSG_INST_*` →
  `MSG_VOICE_*`), UI strings and pages, and docs. "Instrument Pool" becomes
  "Voice Pool".

### Stage 3 — GM pads and format reset

- Kit pads move to notes 36–51. The constants are `INST_PAD_FIRST_NOTE` (then
  `VOICE_PAD_FIRST_NOTE`), `KitEdit` and the SFZ import pad placement.
- Bump the WXI, Bank and Project file versions. Loaders refuse older versions
  with a clear message. Remove the read paths for Project 2.0 / 2.1.
- Wipe and recreate the test card contents.

### Stage 4 — Sequencer drum steps

Decided 2026-10-09: a drum step stores a **16-bit pad mask plus 16 per-pad
velocity bytes**, so any combination of the 16 pads can fire on one step,
each at its own velocity.

- The scheduler emits every set pad of a drum step as a simultaneous hit
  (note `VOICE_PAD_FIRST_NOTE` + pad). Retrig applies to the whole step.
- Remove `TrackSteps.melodic`. Until Stage 6 the row view comes from the
  bound Voice's mode; after Stage 6 it comes from the Preset type.
- Sequencer page: for a drum Track, show a pads × steps grid (rows are
  pads, columns are steps) and toggle individual pads within a step.
- Bump the Pattern file version and refuse older files (decision 5).

### Stage 5 — Per-pad allocation

As built 2026-10-08:

- Each kit pad has a **pad limit** (Auto or 1–8 note groups), a **steal
  group** (Off or 1–8) and **protect**. Defaults reproduce the earlier
  behaviour.
- Admission order in `note_group_admission.hpp`:
  1. The pad limit replaces that pad's own oldest group, even for a
     protected pad and even with free global capacity.
  2. The Kit cap.
  3. Free global capacity.
  4. The Track steal scope.
- In every scope, victims from the same steal group are preferred.
  Protected groups are never victims of anything except their own pad
  limit. A group no permitted victim set can admit is rejected whole.
- The fields live in the WXV zone record (WXV 2.1) and the Pad Sound wire
  ops (protocol 19). They are edited on the Pad Sound page (PAD LIMIT,
  STEAL GRP, PROTECT).
- Audible checks are open under HV-019.

### Stage 6 — Preset object

- Add `Preset` (≤8 `VoiceRef{voice slot, key lo/hi, vel lo/hi, volume, pan,
  tune}` plus master volume, transpose, effect send and type) and a Project
  **Preset Pool**.
- Track binds a Preset slot. Program Change selects a Preset slot.
- `SequencerVoiceMap::PrepareTrack` flattens the Preset into the existing
  prepared snapshot in the foreground, so the callback's trigger path does not
  change shape.
- Project and Bank formats store both pools. Protocol adds Preset slot and
  edit commands.

### Stage 7 — UI model

- Make three modes visible at the root: **Browse / Edit / Play**.
- Add a global cursor of current Preset, current Voice and current Sample.
  Edits apply to the selection.
- Give PLAY_STOP and REC global transport meaning.
- Split pages that currently mix browse, edit and play (Project, Instrument,
  Sounds/Pool, Sample Map, Play) so that each answers one question.

## Open decisions

None outstanding as of 2026-10-08.

## Recorded concerns

- **Trigger fan-out.** A Preset of 8 refs × up to 4 matched zones gives up to
  32 triggers per note against 8 render lanes. Admission rejects whole groups
  rather than partially stealing, so a dense Preset can refuse notes. The
  callback cost is unmeasured; it belongs in roadmap 2.C and is not a gate here
  (decision 3).
- **Removing oscillator 2 and Wavetable** removes saved sound designs that use
  them. This is accepted under decision 5.
- **HV-019, HV-033, HV-047 and HV-048** were written against the Instrument
  model. Re-scope them as each stage lands; do not close them against the old
  model.

## Deferred

These are not built in this work:

- remappable pads
- a second pad bank (leave room for a bank bit on the pad index)
- automation lanes
- multi-Preset Tracks
- a shared Keymap object
- a separate Layer object
- per-Preset insert effects
