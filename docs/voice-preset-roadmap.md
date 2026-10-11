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
14. **Modes live on the root screen.** Browse, Edit and Play are three root
    cards. The six jump keys keep their current legends and meanings, and
    there is no panel hardware change (2026-10-09).
15. **REC means sequencer record only.** From any page it arms or disarms
    live recording on the current Track. Sampling keeps its own Record
    control on the Sample pages (2026-10-09).
16. **Banks hold sounds; Projects hold the sequence** (2026-10-09; revises
    decision 11).
    - A Bank (`.wxb`) saves the whole Voice Pool, including unassigned Voices,
      plus the whole Preset Pool.
    - It loads and saves from Preset mode with no Project involved.
    - Exporting the selected Presets with their Voices is a smaller Bank.
    - A Project holds Tracks, Patterns, Songs, Scenes and tempo. It stores its
      sounds as an ordinary Bank in its own folder (`<Project>/sounds.wxb`),
      so a Project is self-contained.
    - Loading a Project replaces the current sounds with that Bank. If there
      are unsaved sound or sequence changes it warns first and offers Save,
      Discard or Cancel. Memory is checked before anything changes.
17. **Panel navigation** (2026-10-09; supersedes decision 14 and the Stage
    7b hubs).
    - Six lit mode keys: SAMPLE, VOICE, PRESET, SEQUENCE, SYSTEM, PLAY.
    - ◀ TAB and TAB ▶ step through the current mode's tabs; a tab strip in
      the header mirrors them and accepts touch.
    - A lit EDIT key edits the current selection in any mode. Encoder Select
      on a list does the same.
    - Each mode remembers its last tab. Pressing the lit mode key again goes
      to its first tab.
    - The device boots onto the main menu (decision 21).
18. **No Back softkeys.** Back is the physical BACK key plus a small Back icon
    in the header next to the Shift chip. Softkeys are page functions only.
19. **Tab rows:**
    - Sample: Record · Samples · Edit · Process. The Samples tab has a
      Memory/Card toggle.
    - Voice: Voices · Osc · Map · Env · Amp · Filter · Mod · LFO · Tags.
      Voice-file import lives on Voices.
    - Preset: Presets · Edit · Banks.
    - Sequence: Steps · Patterns · Songs · Tracks.
    - System: Projects · Display · Storage · MIDI · System · Calibrate · Pots
      · Diagnostics.
    - Play: Perform · Arp · Mixer · Global LFO.
20. **Scenes are mixer snapshots.** Store and recall them from softkeys on
    Play → Mixer. They are no longer a page of their own.
21. **Main menu and Home icon** (decided by the user 2026-10-10, after bench
    testing Stage 7d; refines 17 and 18).
    - A main menu exists: six cards, one per mode, mirroring the six mode keys.
      A card opens its mode at the mode's remembered tab, through the same call
      as the mode key. There are no hubs and no Browse/Edit/Play concepts.
    - A Home icon in the header, beside the Back icon and the Shift chip, opens
      the main menu from anywhere and unwinds pushed sub-pages. It is a touch
      route only; no hardware key.
    - Back at a mode's root goes Home instead of doing nothing. Back is dimmed
      only on the main menu itself. The BACK key behaves the same.
    - The device boots onto the main menu, and so does the console `HOME`
      verb. No mode is open there, so all six mode LEDs are off.
22. **ROM waveforms** (decided by the user 2026-10-10; Stage 8b, not built in
    8a). Sine, triangle, saw and square are baked into flash, band-limited per
    octave as looped single cycles. They give Voices 1-4 and Presets 1-4, with
    Track 1 bound to Preset 1 "Init Saw" at boot. The sample paths are read-only
    `rom:` paths, saved verbatim in a Bank or Project and resolved from flash on every
    load (no card file). Built as Stage 8b.
    This replaces the empty boot state that Clear all sounds (23) otherwise
    leaves.
23. **Clear all sounds** (decided by the user 2026-10-10; built as Stage 8a).
    Preset -> Banks, Shift, "Clear all..." empties the Voice Pool and the Preset
    Pool and unbinds every Track, after a confirmation. If the sounds are unsaved
    the dialog offers Save as Bank / Clear / Cancel. Samples are not unloaded
    (Unload stays explicit). The Daisy refuses it while a storage job runs and,
    without the discard flag, while the sounds are unsaved.

## What exists today

Audit of `5e854776`:

| Spec concept | Today | Gap |
|---|---|---|
| Voice | `Instrument` (`daisy/src/audio/instrument.hpp`): two `Oscillator`s, each with 32 `Zone`s; filter; 3 envelopes; 2 LFOs; 8 mod slots; `Allocation::Policy`; Keyboard/Drum `mode`. Lives in a 128-slot `InstrumentPool`. | Rename; collapse to one oscillator |
| Voice instance | Engine `Voice` (`voice_manager.hpp`): 8 mono render lanes, each with its own filter and envelopes | Rename only |
| Preset | Absent. A Track binds one Instrument. Layering works only by routing several Tracks to one MIDI channel. | New object |
| Multi-hit drum step | Built in Stage 4: a 16-bit pad mask with per-pad velocities. Melodic rows carry 4 `NoteLane`s. | Done |
| Drum/melodic type on the Preset | Stored on `Instrument::mode` and also on `TrackSteps.melodic` in every Pattern row | Two sources that drift |
| Per-pad caps and steal groups | Per-Track cap and steal scope only; per-zone choke groups | Missing |
| GM pads | Pads fixed at notes 60–75 | Change |
| Browse/Edit/Play and a global cursor | Built in Stage 7a (cursor, PLAY_STOP) and 7b (Browse / Edit / Play root, global REC). Before: 8-card root menu, only the Track and Sample global, PLAY_STOP and REC page-local. | Done |

## Stages

**Completion (2026-10-09).** Every stage, 0 through 7d, is code-complete on this
branch: host tests pass and both MCU images build. Nothing past the host tests
has run on the boards, so the audible, callback-cost and panel acceptance checks
stay open under HV-050 ([hardware-validation.md](hardware-validation.md)), and
that gate, not another stage, is what remains.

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

As built 2026-10-09:

- A `Step` carries `pad_mask` plus sixteen 7-bit pad velocities packed into 14
  bytes (a `Step` is 56 B, was 40 B). The note lanes stay beside them and both
  persist; `Step.note` and `TrackSteps.melodic` are gone.
- The scheduler plays pads or lanes from a 16-bit drum-row mask that the
  callback copies out of `SequencerVoiceMap::DrumTracks()` (the bound Voice's
  mode; Stage 6 swaps the source for the Preset type). Each pad is its own hit,
  so Stage 5's per-pad limit, steal group and protect apply per pad. The
  64-event tick bound is unchanged and documented in `sequencer.md`.
- Recording on a kit Track sets pad bits and velocities. Protocol 20
  (`SEQ_OP_SET_PAD`, pad mask on the page, pad velocities on `MSG_SEQ_NOTES`,
  `TrackBindingMessage::mode`), Pattern 2.0, Project 3.1.
- The Sequencer page shows a pads x steps grid for a kit Track.
- Cost: a native Pattern is about 56 KiB (was 40 KiB), so AXI SRAM grows by
  32.8 KB for the two transport buffers; a Project is 7.33 MiB (was 5.33 MiB) in
  SDRAM. Audible checks are open under HV-049.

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

Design (2026-10-09). Split into three commits.

**Data.**

- `Preset` holds:
  - name and tags;
  - `type` (Drum or Melodic);
  - master volume, transpose (semitones) and effect send;
  - `count` and `VoiceRef refs[8]`.
- Each `VoiceRef` holds a Voice Pool slot, key lo/hi, velocity lo/hi, volume
  (linear gain), pan offset and tune (coarse semitones, fine cents).
- `PresetPool` has 128 slots with the same identity/revision record shape as
  the Voice Pool. A Preset refers to Voices by slot and owns no Voice data;
  removing a Voice that a Preset references asks first and then clears those
  refs.
- There is no effect engine yet, so the effect send is saved and shown but
  has no audible effect until one exists.

**Type.**

- `Preset::type` is the only drum/melodic decision for a Track. The
  sequencer's drum-Track mask and the UI's row view read it.
- A Voice keeps its own Keyboard/Drum mode, which still decides pitch
  tracking and pad lookup inside that Voice.
- A new Preset takes its type from its first Voice.

**Engine.**

- A Track binds a Preset slot or nothing (decision 12).
- In the foreground, `SequencerVoiceMap::PrepareTrack` flattens the Preset.
  Each ref's Voice zones are intersected with the ref's key/velocity
  window. Ref and Preset gain, pan, tune and transpose are folded into the
  prepared trigger parameters.
- Each prepared key records its **layer** (ref index 0–7). The callback
  still sees one prepared snapshot per Track.
- A note fires at most `kMaxLayerTriggers` (4) layers in total across refs,
  taking refs in order. The bound stays fixed, and capacity is unchanged.
- Live sound edits (`VoiceLiveParams`) are keyed by (Track, layer), not
  Track alone, so editing one stacked Voice's filter moves only that layer's
  voice instances.
- The note group's allocation policy comes from the Track override if set,
  otherwise from the first matching ref's Voice. Stage 5 pad fields come
  from the zone that fired.
- Program Change n selects Preset slot n+1 on Program-Change-enabled Tracks.

**Stage 6a — engine, persistence and wire.**

- Preset Pool and Track→Preset binding.
- Flattening, layer-keyed live params and Program Change.
- Project 3.2 stores both pools and Track Preset slots (older refused).
- Wire Preset slot and edit ops, and a protocol bump.
- Interim UI so the device stays usable:
  - assigning a Voice to a Track creates a one-ref Preset named after the
    Voice and binds it;
  - Track and header chips show the Preset name;
  - Voice editors address the Track Preset's first Voice.

As built 2026-10-09:

- `Preset`, `VoiceRef` and the limits are shared (`audio/preset.hpp`); the
  128-slot `PresetPool` is Daisy-side, in its own 32 KiB SDRAM reservation.
  `Track.preset_id` replaces `voice_id`. "The Track's Voice" is the bound
  Preset's first ref's Voice, so the Voice editors and their wire messages are
  unchanged.
- Prepared keys per Track are 128 (`kMaxPresetKeys`), SDRAM only. Edits and
  assignments that would flatten past 128 are refused (`PRESET_TOO_MANY_KEYS`),
  never truncated. A key carries its layer and its Voice's policy; the
  velocity window narrows matching but the crossfade keeps the zone's own span.
- Live params are mailboxed per (Track, layer); the 16 x 8 mailbox storage
  moved out of AXI SRAM into the prepared-map allocation, leaving 16 dirty
  bytes behind.
- Voice refs name Voice Pool slots, so a Bank replace or Duplicate-over keeps
  them, a Move rewrites them, and Remove clears them after the existing
  confirm. Presets and Tracks survive `Replace complete set`.
- Wire (protocol 21): `MSG_PRESET_PAGE_REQ/PAGE/OP/STATUS/EDIT_OP/EDIT_SYNC`;
  `TrackBindingMessage` adds the Preset slot, id and revision; `MSG_POOL_OP`
  Assign and Unassign are retired. Project 3.2.
- The bridge: every path that used to bind a Voice (Voices page Assign, Sample
  Manager and Quick Voice, SFZ/WXV load into a Track, Voice New) goes through
  `Tracks::BindVoice`, which makes a one-ref Preset flagged
  `kPresetFlagBridge` or rewrites the Track's own unedited one in place.
  Unassign drops an unedited bridge Preset; any edit or rename hands it to the
  user. This keeps 128 slots from filling before 6b has a Preset page.
- Tests are host only. Audible and callback-cost checks are open under HV-050.

**Stage 6b — Preset UI (built 2026-10-09).**

- A Presets page: the 128-slot view, with New, New from Voice, Duplicate,
  Rename, Remove and Assign to Track.
- A Preset editor:
  - up to 8 ref rows, each with Voice, key range, velocity range, volume,
    pan and tune;
  - Preset-wide settings: master, transpose, send and type.
- Opening a ref's Voice from the editor makes it the Voice the editors
  address. The full global cursor is Stage 7.

As built 2026-10-09:

- The Presets page (root softkey beside Voices) and the Preset editor follow
  the Voices page and the revisioned-editor pattern; the layout, keys and
  console are in [ui-architecture.md](ui-architecture.md#presets-voicepreset-stage-6b-2026-10-09).
  The Track page's Assign opens Preset selection. The Voices page gained a pick
  mode that serves as the Voice picker for New from Voice and for adding or
  changing a ref.
- The Voice edit messages carry a `layer` (protocol 22): sound, filter and amp,
  oscillator, envelopes and modulation, LFO, Sound polyphony and the Track
  readback. The Daisy resolves (Track, layer) through the Track's Preset. The
  ESP32 current layer resets with the Track. Key Map, Sample Map, Pad Sound, Tags
  and Browse are not layered and are disabled on later layers; Stage 7's global
  cursor removes the need.
- Edit Voice needs a Track that plays the Preset (the editors address a Track).
  A Preset no Track plays can be edited but its Voices open only from the
  Voices page. Panel checks are open under HV-050 (050g).

**Stage 6c — Bank (built 2026-10-09).**

- A Bank stores up to 128 Presets plus the Voices they reference (decision
  11), with each Voice saved once.
- Import copies the chosen Presets and their Voices into free slots,
  remapping refs, using the existing preflight and memory-refusal rules.
- Bank 3.0; older Banks are refused.

As built 2026-10-09:

- Bank 3.0 has Preset chunks (the Project file's Preset record, Voice
  references as Voice-table indices) and a Voice table of embedded WXV
  documents. The resident index stays 4,632 bytes. Voices no saved Preset names
  are not saved; Save as Bank reports how many it left out.
- Add copies Voices into free slots and never reuses a resident one (proving two
  Voices identical costs a snapshot each). Replace and Replace complete set keep
  each overwritten Preset's identity, so Tracks keep their Preset slot numbers.
  Every mode refuses with a size report (Voice slots, Preset slots, memory,
  Sample Pool records) before changing anything.
- The Banks grid shows Preset names and types; the Presets page imports (Shift,
  or Import... on an empty slot) and saves Banks. The Voices page lost its Bank
  import and Export. The Bank Manager page and Store/Clear/slot copy/move are
  gone; Open, New and Save copy live on the Banks grid. Protocol 23.
- Tests are host only. Panel checks are open under HV-050 (050h).

### Stage 7 — UI model

Design (2026-10-09), in two commits.

**Stage 7a — global cursor and transport.**

- The ESP32 holds a global cursor: current Track (exists), current Preset,
  current Voice and current Sample (exists).
- How the cursor moves:
  - Selecting a Track sets the current Preset to that Track's Preset, and
    the current Voice to that Preset's first ref.
  - Selecting a Preset (Presets page) sets the current Preset and its first
    ref Voice.
  - Selecting a Voice (Voices page, Preset editor ref row) sets the current
    Voice only.
- The header shows the cursor as chips.
- Voice editors (every Voice tab, Key Map, Sample Map, Pad Map, Pad Sound,
  Tags) address the **current Voice by Voice slot**, with its boot-scoped
  identity and expected revision. They no longer address (Track, layer).
- Unassigned Voices are editable. The Stage 6b layer gating and the layer
  byte on Voice ops go away.
- Live edits still republish to every (Track, layer) that plays the Voice.
- Playing notes from an editor plays the current Track. If the current Voice
  is not in that Track's Preset, the editor says so. Bounded audition
  without a Track remains a later item.
- PLAY_STOP is global: transport start/stop from any page, with its LED
  showing the transport state.

Stage 7a built 2026-10-09. The cursor is `ui/current_cursor.h`; the Voice
messages carry a Voice slot, id and revision (protocol 24); the header shows
Track, Preset and Voice chips; PLAY_STOP is global. Host tests only; panel
checks are open under HV-050 (050i).

**Stage 7b — Browse / Edit / Play root.**

The root is reorganised into three visible modes, with one job per screen:

| Mode | Contents |
|---|---|
| Browse | Lists that set the cursor and organise objects: Presets, Voices, Samples, Patterns, Songs, Projects, Banks |
| Edit | One editor per object type, each acting on the cursor: Preset, Voice, Sample, Pattern, Track setup |
| Play | Performance surface: pads/keys, transport, mixer, scenes, arp and main knobs |

Pages that currently mix jobs (Project, Voice editor Browse, Sample Map
audition, Play page parameter edits) are split along these lines. Settings
and Diagnostics sit outside the three modes. The modes are root-screen cards
(decision 14), and REC is global sequencer record (decision 15).

Stage 7b built 2026-10-09: the root is three mode cards over compact Settings and
Diagnostics cards, each mode opens a hub (`ui_mode_hubs.cpp`), and an Edit card
with an empty cursor object is disabled with its reason. Project became Track
setup (level, pan, mute to the Mixer; Banks, Project files and Presets browsing to
Browse), the Voice editor lost its Browse button, Sample Manager's Edit opens the
Sample editor, and REC is global. Moved actions are listed in
[ui-architecture.md](ui-architecture.md#root-modes-and-hubs-voicepreset-stage-7b).
Left mixed on purpose: the Sequencer's shifted Patterns key, the SAMPLE key's
four-tab group (Record stays with it), Sample Map audition and the Play page's
knobs. Tests are host only; panel checks are open under HV-050 (050j).

### Stage 7c — Bank / Project split (decision 16)

- Bank 4.0 saves the whole Voice Pool and Preset Pool, with a
  selected-Preset export.
- Bank import keeps Add selected, Replace selected and Replace complete set,
  with preflight.
- Project 4.0 stores the sequence plus a reference to its folder Bank.
  Project Save writes `<Project>/sounds.wxb`.
- Project Load warns about unsaved changes (Save, Discard or Cancel), then
  preflights and replaces the sounds with the Project's Bank.
- Older Bank and Project files are refused.

Stage 7c built 2026-10-09 (protocol 25, Bank 4.0, Project 4.0). Host tests only;
panel and card checks are open under HV-050 (050k).

- **Bank 4.0** stores Voices at their Voice Pool slot numbers and Presets name those
  slots. Save as Bank writes the whole set; Export selected (Presets page, Shift, Save as
  Bank) writes the marked Presets and the Voices they name. Add and Replace report the
  Bank Voices they left behind; `BANK_IMPORT_ALL_VOICES` (Banks grid, Shift, Voices: All)
  brings them; Replace complete set always does.
- **Project 4.0** holds the sequence and the name of `sounds.wxb`, written by the Bank
  writer in the Project's folder. Save over an existing Project swaps both files and
  restores them on failure; Load indexes the Bank, then runs Replace complete set (so
  both sets are never resident), then installs the sequence.
- **Unsaved changes** are the Daisy's: digests of the sounds and of the sequence against
  those taken at the last Save, Load or New; Load / New without the discard flag are
  refused (`PROJECT_UNSAVED`). The Project files page asks Save / Discard / Cancel.
- **New keeps the sounds** and clears only the sequence (a judgement call, recorded in
  [Project persistence](features/project-persistence.md#session-workflow)).
- Projects below 4.0 and Banks below 4.0 are refused.

### Stage 7d — mode and tab navigation (decisions 17–20)

- Rename the panel keys and remove the Stage 7b hubs and root cards.
- Add the mode/tab host and the header tab strip and Back icon. Remove Back
  from every softkey bar.
- Add the EDIT key, the merged Samples tab with its Memory/Card toggle, and
  Scenes as Mixer snapshots.
- Key rows and columns follow the panel PCB; the logical key namespace
  changes.

**Built 2026-10-09.** Host tests only; the panel checks are open under HV-050
(050l). No Daisy change and no `PROTOCOL_VERSION` change.

- Six lit mode keys (SAMPLE, VOICE, PRESET, SEQUENCE, SYSTEM, PLAY) replace the
  six jump keys; TAB_PREV, TAB_NEXT and a lit EDIT key are new. Matrix
  positions are provisional until the panel PCB exists.
- Each mode is one flat row of tabs (decision 19) on a tab host that builds
  pages lazily and remembers the last tab per mode. The root menu, the
  Browse / Edit / Play hubs, `UIMenuPage` and the Scene page are gone. Boot lands
  in Play -> Perform (changed to the main menu in Stage 7e).
- Header tab strip (touch select, scrolls, keeps the current tab in view) and a
  Back icon beside the Shift chip. No page has a Back softkey; pages that block
  leaving do so through `canLeave()`.
- EDIT and encoder Select on a list set the cursor and open the mode's editor
  tab (UI architecture, "EDIT key").
- Sample -> Samples merges the Sample Manager and the card browser behind a
  Memory/Card toggle; Voice-file import and the Track-targeting Voice browser
  are removed from it.
- Scenes are Mixer snapshots on the Shift row (decision 20); the wire and the
  Project format are unchanged.
- Debug console: `MODE <name> [tab]`; STATE reports `mode=`, `edit=` and the
  open tab.

### Stage 7e — main menu and Home (decision 21)

**Built 2026-10-10.** Host tests only; the panel checks are in HV-050l. No
Daisy change and no `PROTOCOL_VERSION` change.

- `createMainMenuPage()` (`pages/ui_main_menu_page.cpp`) draws six cards, three
  by two, titled with the mode name. Each shows the mode's tab names from the one
  table in `ui_mode.h` and, for the modes that act on a cursor object, the
  object in the header chips' text: Sample `S<id>`, Voice `V<slot> <name>`,
  Preset `P<slot> <name>`, Sequence and Play the Track chip. System has none.
  Touch or encoder Select calls `UINavigator::selectMode()`, the mode key's call.
  It has no softkeys.
- `UINavigator` gains a home factory, `goHome()` (the main menu, unwinding like a
  mode switch, with `activeMode()` None and `isHome()` true), `back()` and
  `backAvailable()`. The Back icon and the BACK key call `back()`: pop a
  sub-page, else go Home, else nothing. `canLeave()` is honoured throughout.
- The header gains a Home icon left of Back. Both icons are 52 px wide with an
  8 px gap (Back was 56 px with an 18 px gap), so the pair costs the strip 46 px
  more than Back alone did; the strip scrolls, and the Track and Voice chips
  keep their minimum room.
- Console: `HOME` opens the main menu; STATE reports `mode=Home` there (no
  `tab=`), plus `homexy=` and `backxy=` icon centres on every page;
  `PAGE open <mode>` on the main menu does what touching the card does. The
  HIL helper `home()` waits for `mode=Home`; the new `perform()` is the old
  Play → Perform baseline, and the fixture is now `at_perform`.

### Stage 8a — Clear all sounds (decision 23)

**Built 2026-10-10.** Host tests and both MCU builds; the panel and bench checks are
open under HV-050 (050m). Protocol 26.

- `PROJECT_CLEAR_SOUNDS` (5) joins `MSG_PROJECT_OP`. It sits in the Project family,
  not Bank or Pool, because the unsaved-changes digests, `PROJECT_UNSAVED` and
  `PROJECT_DISCARD_CHANGES` already live there; a Pool op would have needed a second
  copy of the dirty state. Sizes unchanged (32 / 44 B). It completes synchronously
  (`ProjectSession::ClearSounds`, no card access): the Project boundary stops every
  Track, `SfzLoader::ClearAllSounds` unbinds the Tracks and removes every Preset and
  Voice, and the empty maps are republished. No sample is unloaded.
- Refusals: `PROJECT_BUSY` (storage job), `PROJECT_AUDIO_BUSY` (stop not
  acknowledged), `PROJECT_UNSAVED` (unsaved sounds, no flag). Unsaved sequence
  changes alone do not refuse it. Afterwards the sounds (and the unbound Tracks)
  read as changed since the last save.
- Banks page: Shift key 4 "Clear all..." replaces the Shift "Presets" jump, which the
  tab strip makes redundant (a judgement call; the Banks page header comment and
  [UI architecture](ui-architecture.md) say so). The dialog reads the Project status
  and page 0 of each Pool (the page carries the whole Pool's count) before it
  enables its keys, and times out after 3 s. Save as Bank then clear sends the clear
  only after the Bank is written, with the discard flag (Save as Bank does not make
  the Project's digests clean). A `PROJECT_UNSAVED` reply to an unflagged clear
  re-asks.
- HIL: `reset_sounds()` now sends the op instead of removing slots one by one;
  `clear_pool()` / `clear_sounds()` are gone. `test_clear_sounds.py` covers the
  refusal, Cancel and Clear.
- Daisy memory against Stage 7e: ITCM, SRAM (AXI) and DTCM unchanged (58,536,
  494,952, 30,664 B); QSPI 418,776 -> 419,032 B; 76 veneers.

### Stage 8b — ROM waveforms and the Init sounds (decision 22)

**Built 2026-10-10.** Host tests and both MCU builds; the Daisy was flashed and the HIL
subset below passes on the bench. The listening check (alias-free sweep up the keyboard
for each wave) and the panel checks are open under HV-050 (050n). No wire change
(protocol stays 26).

- **Tables** are generated at build time by `scripts/gen_rom_waveforms.py` (CMake
  `add_custom_command` in the Daisy image and both host test trees; nothing generated is
  committed). 34 tables of 2048 frames at -1 dBFS: sine, and triangle/saw/square in 11
  octave zones (zone `z` = keys `12z` to `min(12z + 11, 127)`; harmonic caps 1023, 699,
  349, 174, 87, 43, 21, 10, 5, 2, 1, from 0.45 of 48 kHz at the zone's top key, never above
  1023). A mild Lanczos sigma on the upper half of the harmonics is used.
- **Pitch** is exact because the Sample metadata carries root note 21 and rate 56,320 Hz
  (`27.5 * 2048`); all 128 keys land within 0.1 cent (tested; A4 = 440 Hz). The
  per-zone fine tune is whole cents and could not meet 0.1 cent, so the rate carries it
  (the Sample Manager shows 56.3 kHz).
- **Pool.** `rom:/<wave>/<zone>` paths resolve from flash in the SFZ/WXV probe and
  load, the direct WAV loader, Bank and Project loads, and SFZ path resolution. At boot
  every table is copied into the sample arena and registered (not pinned, so Unload is
  allowed and a later reference registers it again). Clear all sounds leaves them
  resident and unowned. Save with samples (WXV and Bank copy) skips `rom:` zones and keeps
  the path. Sample Edit disables Save for a `rom:` sample with a reason; the Daisy
  refuses Save and every render for it; Save As writes a WAV and sidecar to
  `0:/wavex/samples`.
- **Boot defaults** (`SfzLoader::InstallInitSounds`): Voices/Presets 1 to 4 Init Saw,
  Square, Triangle, Sine; Track 1 on Preset 1; clean digests at boot. Project New after
  Clear all keeps the sounds empty (decision 16); the defaults return at the next boot.
- **Found and fixed on the bench:** the Daisy never filled `preset_id` and
  `preset_revision` in `MSG_TRACK_BINDING`, so the Preset cursor could not follow
  a Track's Preset (V1 followed, P1 stayed empty). `BuildTrackBinding` now sets them.
- **Daisy memory** against Stage 8a: ITCM, SRAM (AXI) and DTCM unchanged (58,536,
  494,952, 30,664 B); QSPI 419,032 -> 561,416 B (+142,384 B: 139,264 of tables); 76
  veneers. SDRAM sample arena: the 34 tables take 544 KiB (4 KiB of PCM each, rounded up
  to the allocator's 16 KiB extents). Boot adds 5.1 ms (34 copies plus the Init sounds,
  measured on the device and logged as `AUDIO_ENGINE: ROM waveforms ready`).
- **Tests.** Shared: table layout, paths, peak level, DFT harmonic caps, series shapes,
  pitch, generator determinism. Daisy: registration and metadata, boot defaults, clean
  baseline, per-key pitch through the real trigger, WXV/Bank/Project round trips with no
  card file, SFZ `rom:` paths, read-only Save and Save As (`SampleFileJob`). ESP32: Save
  disabled with a reason. HIL: `tests/hil/test_rom_waveforms.py` (boot defaults after a
  Daisy reset, Track 1 plays, Clear all then New).

## Open decisions

None outstanding as of 2026-10-09.

## Recorded concerns

- **The SRAM debug image no longer links (Stage 8b) (resolved 2026-10-10).** The 34 ROM
  tables (139,264 B of `.rodata`) overflowed the image's `.text`. `make daisy-debug` /
  `flash-fast` now link no tables: `rom_waveform_generator.hpp` builds each table into the
  sample arena at boot with the script's algorithm (bit-exact against the baked tables in a
  host test; maths is self-contained so libm's double sin/cos/pow stay out), using a 48 KB
  workspace in the image's SDRAM block. Boot-time generation takes 0.51 s on the device
  (5 ms baked); Save As of a `rom:` sample builds its table into the job's idle fade buffer.
  The `-Og` image was already over the 16 KiB heap reserve (docs/flashing.md, 2026-10-06), so
  `DEBUG_OPT` now defaults to `-Os`: SRAM 458,088 B of 480 KB (33 KB heap reserve). Bench:
  loaded over SWD, Track 1 plays all three octave tables, then restored with
  `make daisy-flash-auto`.
- **Sample Edit audition of a `rom:` sample does not play (resolved 2026-10-10).** Audition
  opens the card file by path, which a `rom:` sample lacks. `OpenWav` now streams the
  resident table through a `MemoryWavStream` cursor (the refill code's f_tell / f_lseek /
  f_read go through three small wrappers), so no card file is opened; bench: the stream
  reports 56,320 Hz mono 16-bit, loops the whole 2048-frame cycle, zero underruns. The
  waveform preview never read the card: its envelope request names the Pool id and scans
  the resident PCM, and a HIL screenshot check confirms it draws.
- **ROM tables take 544 KiB of the sample arena** (34 tables, each rounded up to the
  allocator's 16 KiB extent). A tighter extent class or one shared slab would return about
  400 KiB; unmeasured need, so not done.
- **Voices → Import HIL flow is stale (Stage 7d) (resolved 2026-10-10).** Ported:
  `Esp32.import_voice` (Voice > Voices > Import... > From file...) and `assign_voice`
  (Voices > Assign...), with `import_voice_by_wire` for files the browser cannot list.
- **Provisional key positions.** TAB_PREV, TAB_NEXT and EDIT have provisional
  matrix positions, and EDIT has a provisional LED channel, in
  `hardware_config.h` until the panel PCB exists.
- **Voice page widget scan hang (Stage 7b) (resolved 2026-10-11).** Not reproduced. A
  widget test now walks every object of all six Voice stage pages looking for a "Browse"
  label (`AWalkOfEveryStagePageEndsAndFindsNoBrowseLabel`); the walk ends in 0.01 s and
  is bounded at 20,000 objects, so a cycle would fail the test rather than hang the
  binary. The original check was never committed, so its loop cannot be inspected.
- **Track-targeting Voice browser is dead code (resolved 2026-10-11).** Stage 7d
  (`f8a92d6a`) had already deleted `createVoiceBrowserPage()`. The Voice browser still
  carried a load-onto-the-current-Track branch that nothing could reach (`loadVoice()`
  only runs when a Pool slot is chosen); its Track texts and the post-load
  `followCurrentTrack()` are gone. The Daisy keeps the Track-targeted
  `VOICE_OP_SFZ_LOAD`, which HIL tests still send by wire.
- **A Voice directory past 500 entries hides its newest files.** The Daisy lists a
  directory in FAT order, which puts new files last, and stops at
  `BROWSE_DIRECTORY_ENTRY_LIMIT` (500); there is no file delete op, so nothing on the
  panel or in the harness can trim `/wavex/voices`. Every HIL run adds Voice files (over
  200 by 2026-10-11). The "bounded window" seen earlier was the harness, not the browser
  (fixed 2026-10-11): `Esp32.select_file` gave up after 200 single Down steps, and its
  encoder moves went to ENC, which the browser ignores. It now sends the highlight to the
  top with POT, then pages 20 entries at a time to the last entry, and `test_key_map`
  imports through the browser again (`import_voice_by_wire` is gone). Unscheduled: a
  delete op, or newest-first listing, before a real card reaches 500 files.
- **Pattern swap copy grew (measured 2026-10-11).** A whole-Pattern commit (Pattern
  launch, Song transition, `ReplacePattern`) copies the 56 KiB pending Pattern into the
  active one inside the callback; ordinary edits copy only their dirty rows and steps.
  On the detail-profiling image, 40 launches while playing cost 61,034-65,648 cycles each
  in `seq_commit` (median about 63,500, 13% of the 480,000-cycle block), and the winning
  callbacks rose from 4.3-6.9% to 18.4-19.3% of a light load
  ([callback log](callback-performance-log.md#2026-10-11--whole-pattern-swap-cost);
  `scripts/bench_pattern_swap.py`). A launch on a heavily loaded block adds that on top,
  so it stays with the roadmap 2.C capacity work. Not changed; no fix is designed.
- **Drum hits per tick (closed 2026-10-11: left as is).** The scheduler emits at most 64
  events per tick across all Tracks (`kMaxEventsPerTick`); four kit Tracks all firing 16
  pads on one tick drop the later hits. Not raised: the engine has 8 voice instances
  (`WAVEX_NUM_VOICE_INSTANCES`), so at most 8 of those hits can sound anyway. A higher cap
  would only change which 8 survive an overload, at a cost in callback time and SRAM.
- **Thin AXI SRAM margin.** After Stage 4, AXI SRAM is 3,064 B above the
  linker's 16 KiB heap reserve. Stage 6 must not add AXI statics without
  freeing space first. The SDRAM Project grew from 5.33 MiB to 7.33 MiB per
  resident copy, which comes out of the sample arena.
- **Trigger fan-out.** A Preset of 8 refs × up to 4 matched zones gives up to
  32 triggers per note against 8 render lanes. Admission rejects whole groups
  rather than partially stealing, so a dense Preset can refuse notes. The
  callback cost is unmeasured; it belongs in roadmap 2.C and is not a gate here
  (decision 3).
- **Removing oscillator 2 and Wavetable** removes saved sound designs that use
  them. This is accepted under decision 5.
- **Callback key scan is 128 keys, unmeasured.** `Select` scans a Track's
  prepared keys in order until four match, so a note no key matches reads all
  128 compact keys (18 B each, sequential SDRAM). The bound is 128 per routed
  note: 32 routed admissions per live block and 64 events per sequencer tick
  give at most 4,096 and 8,192 key checks. Single-kit drum Presets keep the
  16-pad index and multi-ref drum Presets scan. Measure it under 2.C.
- **Prepared maps grew.** Four `SequencerVoiceMap` copies at 128 keys per Track
  are 2.0 MiB of the sample arena (was 0.5 MiB); the arena shrinks by 1.5 MiB.
  The map could drop its `pending` copy or keep zones per distinct Voice zone.
- **Mod matrix per layer (resolved, Stage 6a follow-up).** Modulation tables are
  published per (Track, layer) from each ref's own Voice, in SDRAM, and a Voice
  mod edit republishes every Track that plays it.
- **128-key re-check on Voice edits (resolved, Stage 6a follow-up).** Key-map
  assign/range, pad sample and map-mode edits now refuse with
  `VOICE_ERROR_PRESET_TOO_MANY_KEYS` and roll back when any Preset referencing
  the Voice would flatten past 128 keys.
- **HV-019, HV-033, HV-047 and HV-048** were written against the Instrument
  model. Re-scope them as each stage lands; do not close them against the old
  model.
- **HIL triage 2026-10-10: ESP32 restart leaves the Daisy link wedged (resolved 2026-10-10).**
  Cause: the restart's line glitch raised a UART4 receive error, the HAL aborted
  the RX DMA and `Uart4Dma::StopReceive()` returned early (the error callback
  had cleared `s_receiving`), so the 1 s recovery never restarted reception.
  `StopReceive()` now always tears down, the receiver restarts on the next loop
  pass, and `SequenceTracker` resyncs on a run of three ascending stragglers.
  Bench: 11 ESP32 restarts with the Daisy running, ready in 2.4-2.7 s each.
  Original report: After
  `make esp32-flash` (and once after an interrupted run) every ESP32 page that
  reads the Daisy (`projectready`, `poolready`, `seqready`, `trackready`) stayed
  at 0 while the Daisy's `UARTSTATS rx_bytes` kept growing; a Daisy reset
  through openocd recovered it. The Daisy appears to ignore or stop answering
  a restarted ESP32 (the `SequenceTracker` reboot rule in
  debug-harness-and-hil.md should have covered this). Not diagnosed.
- **HIL triage: Sample > Record softkeys stay disabled after a visit (resolved 2026-10-10).**
  Cause: `keys_` (the softkey signature) survived the visit, so the first status
  reply matched it and never refreshed the row built at entry; reset in `onEnter`.
  Original report: With the
  recorder armed (`recstate=1`, `recready=1`) the Stop and Start softkeys read
  disabled until Shift is pressed twice; `UISampleRecordPage::service` only
  refreshes the row when its `ready()`/state signature changes, and a revisit
  can leave the stale row. HIL works around it (`Esp32.refresh_softkeys`).
- **HIL triage: the Preset / Voice cursor does not follow a Daisy-side rebind (resolved
  2026-10-10).** Cause: the cursor only re-followed on a Track change;
  `current_cursor` now also watches the current Track's binding identity.
  The "`cvoice=0` after `TRACK n`" symptom in the Map / Kit tests was not
  reproduced and stays open. Original report:
  `TRACK n` follows the Track's Preset and Voice only when the selection
  changes; a Track bound from the Daisy side after it was selected leaves
  `cvoice`/`cpreset` at 0 (Voice editors show `voice=-1`). HIL works around it
  by stepping to another Track first (`Esp32.track`). Several Voice > Map /
  Kit tests (`open_map`) still end with `cvoice=0` after `TRACK n`; not
  reproduced alone.
- **HIL triage: Voice > LFO forgets LFO 2 across a tab round trip (resolved 2026-10-10).**
  A UI regression, not the test: `UIVoicePage::onEnter` rebuilt the LFO model at
  LFO 1 on every tab visit; the index is now kept while the cursor Voice is the
  same. Original report:
  `test_touch_lfo_preview_apply_revert_and_save` leaves the LFO tab for Amp and
  returns: the page shows LFO 1 with defaults, `editdirty=1`. Stale test or UI
  regression is undecided.
- **HIL triage: EDIT availability with a removed Preset (resolved 2026-10-10).**
  Cause: nothing told the cursor a Pool slot had been emptied; the Pool and
  Presets pages now call `noteVoiceSlot` / `notePresetSlot` for every entry they
  read and the Presets page on a Remove confirmation. Original report: After the Pool is
  emptied `cpreset` can still be non-zero while Preset > Presets is empty, so
  EDIT reads unavailable (`test_edit_key_availability_follows_the_focused_object`).
  Check that the cursor drops a removed Preset / Voice.
- **HIL triage: the Voice editor tests are only partly ported (resolved 2026-10-10).**
  Ported in the second bench pass: `test_sample_pool`, `test_sample_edit`, `test_recording`,
  `test_load_to_track`, `test_kit_editor`, `test_kit_sequence`, `test_key_map`,
  `test_map_assignment`, `test_bank_files`, `test_project_bank`, `test_play_notes`,
  `test_polyphony`, the `instrument_*` and `matrix_destinations` flows, `test_note_groups`,
  `test_live_locks`, `test_live_note_identity`, `test_scenes`, `test_sequencer_grid` and
  `test_sequencer_tracks`. What changed under them, for the next port:
  - A Sample owned by a Voice (a Track binding makes a Quick Voice) refuses
    `MSG_SAMPLE_EDIT_SET`; tests edit first, bind after.
  - A bound Sample reads `sample:<id>` until its Preset is read back from a Bank, then
    `instrument:Quick_Voice`; tests compare both spellings as one binding.
  - Stop ends sequenced voices; only live keys survive it. A step gate far longer than the
    test (`SEQ_OP_SET_NOTE_LANE` gate 6000) keeps a sequenced note up.
  - Kit pads sit on GM notes 36..51, so a pad-to-key conversion keeps note 36 + (pad - 1).
  - Tap on the grid toggles a step on release; a hold writes locks. Mod / Env are Voice-mode
    tabs at depth 1, and `Mod` destinations 7 and 8 are retired.
  - Scenes' Shift row drops Shift after a tap, `sceneused` is a slot bitmask, and `Project
    New` / Clear all leave the mixer alone (`Daisy.reset_mixer`).
  - The Daisy drops a Voice-op request id it already finished (fixed ids in two tests
    collided) and frees the OLDEST unreleased press of a (Track, pitch): `Daisy.all_notes_off`
    (console `ALLOFF`) balances the ledger before every test.
- **HIL: console `TAP` acked before the tap landed (resolved 2026-10-11).** The synthetic
  indev plays a tap over several LVGL read cycles (many more while the UI task rebuilds a
  page), but `TAP` replied at enqueue time, so the next verb (`MODE Sample Record`) changed
  the page first and the click hit the new page's softkey 1, Arm. The Daisy recorder stayed
  armed and refused every later Project New, Scene and Bank request as busy, which looked
  like an order-dependent wedge across `test_sample_pool`, `test_scenes` and others (only a
  Daisy reset cleared it). `ui_console.cpp` now acks after the indev has drained
  (`touch_wait_drained`). Not host-testable (FreeRTOS console task); bench: 3 repeats of
  `test_scenes` + `test_sample_pool` all green where they wedged about half the runs before.
- **ESP32 UART FIFO overflow loses the Voice-probe reply (resolved 2026-10-11).**
  `esp_cache_msync()` in the cache-to-memory direction wrote back each LVGL-drawn area,
  up to the full framebuffer, inside one interrupts-off section. That held off the UART ISR
  past the 128-byte RX FIFO's roughly 160 us of margin at 4 Mbaud. With
  `CONFIG_ESP_MM_CACHE_MSYNC_C2M_CHUNKED_OPS` (8 KiB chunks), a bench A/B run of
  `test_sample_pool` saw 0 FIFO overflows, against 6 overflows and 15 CRC errors without it.
  A lost probe or load reply is also asked for again under its request id, and the Daisy
  answers from the retained result. UART break counts on the ESP32 accrue only while the
  Daisy resets and are harmless.
- **HIL: `test_stereo_channels` held-note tests (resolved 2026-10-11).** Not a Voice-edit
  regression: held instances survive edits and Apply (host test
  `VoiceEditAndApplyKeepHeldInstancesAndTheirChannelCost`). The Daisy refused
  `MSG_SAMPLE_EDIT_SET` for any Sample a Voice owns, a check copied from Unload in `3ee0632a`,
  so the fixture's loop edit after the Track bind was dropped and held notes ran out. On the
  panel, loop, region and channel-mode edits on a Sample in use silently snapped back. Edits
  are now refused only for a load in flight or a recording take.
- **HIL harness additions (2026-10-10).** The ESP32 console gained `VOICE n`
  (Track binding's Voice slot / id) and `SESSION` (Daisy boot nonce) in
  `firmware/esp32/main/ui_console.cpp`; resident sample edits are dropped by the
  Daisy without that nonce (since 2026-10-01), which silently disabled every
  `_loop` and sample-edit step in the suite.
- **Page-switch render cost (2026-10-11), partly addressed.** Measured with
  `scripts/bench_page_switch.py` on a UI-profile image. Voices and Presets no longer
  repaint every card on each 100 ms tick, but still render for 354 / 275 ms over 3 / 2
  frames, about one per Daisy data reply. Batching them was declined (2026-10-11): replies
  inside one 100 ms tick already share a frame, and merging the rest would hold the grid
  back about 40 ms, showing an empty page instead of placeholders. The Voice
  and Preset tab hosts take about 64 ms to build: the grid page about 30 ms, the header
  tab strip about 8 ms and `refreshContext()` about 25 ms. That 25 ms is the new page's
  first whole-screen layout, forced early by `layoutHeader()` measuring the title
  (`lv_obj_update_layout()` lays out the whole screen); the header tabs, cursor chips,
  softkey bar and value tiles force it the same way, so removing one call only moves it.
  The work is needed before the first frame either way; only moving the header to its
  own layer would keep its measurements off the content. Sequence > Steps (122 ms to
  build) still spends about 23 ms on the seven tiles, 32 ms on the grid and 34 ms on the
  first whole-screen layout. The lock dot a step cell now paints itself is covered by the
  HIL lock tests but has not been checked in a screenshot, and the LVGL heap saved by
  128 fewer objects is unmeasured.

## Deferred

Proposed, not decided: an optional **Startup Project** setting. When set, boot
loads the chosen Project, with its `sounds.wxb`, from the card, instead of
starting with an empty session on the main menu. It needs a place to store the
choice (settings ownership), a behaviour for a missing card or file, and the
Project unsaved-changes rule at boot. Raised with decision 21; also listed under
Next steps and backlog in the main roadmap.

These are not built in this work:

- remappable pads
- a second pad bank (leave room for a bank bit on the pad index)
- automation lanes
- multi-Preset Tracks
- a shared Keymap object
- a separate Layer object
- per-Preset insert effects
