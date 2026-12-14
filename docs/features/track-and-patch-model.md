# Track and Voice Model — the user-facing paradigm and its end state

> **2026-10-06 ownership revision:** [Architecture §5.3](../architecture.md#53-musical-ownership-hierarchy-target-design-revised-2026-10-08)
> supersedes this document's Track-owned Voice hierarchy, release rules and
> automatic sample-to-Track loading. The experimental branch imports WAVs into
> the Sample Pool, owns working sounds in a separate Voice Pool and saves
> all sounds/references in Project 2.0. Separate selection, Pool commands/UI and
> unassigned audition remain migration work. Earlier sections below retain
> historical implementation context; use architecture §5.3 and
> [Voice model](voice-model.md) for current ownership.

> **2026-09-14 planning update:** See
> [Project, menus, mixing and voice channels](project-menu-and-voice-model.md)
> for the Project-owned setup model, proposed Scene/menu simplification,
> configurable stereo/Mono allocation and deferred oscillator drift. Its
> proposed Scene scope/recall rules are newer than this document's draft;
> implementation still follows the canonical roadmap.


**Status**: **Proposed 2026-09-02; all decisions taken 2026-09-03/04** (see §9). Written in response to direct requests for an end-state design so that the Phase 2/2.5 UI and voice work converges on one paradigm rather than accreting. Track/Voice/Pattern/Song/Bank vocabulary is confirmed; the ownership hierarchy is accepted architecture; the Voice (§3), reduced to a single sample oscillator by Stage 1 of [the Voice/Preset roadmap](../voice-preset-roadmap.md), is *designed now, implementation order to be decided* (§8). Nothing here is built as one unit; the pieces that already are, are marked. The file keeps its historical name so links from code comments, commits and other docs stay valid.
**Supersedes, in vocabulary only**: "slot" (`voice-model.md` §1), "voice" as a page/entity name (now "voice instance" for the sounding copy), and **"Patch"** (used 2026-09-02 to 2026-09-03 for what is now called a Voice — the user chose Voice on 2026-09-03 because it is the natural noun for a sampler and matches the `.wxv` extension). The engine-side data model in `voice-model.md` stands; this document says what it is *called*, what it grows into, and how Tracks, MIDI and memory are arranged around it.
**Dependencies**: `voice-model.md` (the sampler `Voice`/`Zone` model, built), `oscillator-sources.md` (typed sampler/wavetable boundary), `param-locks-and-modulation.md` (mod matrix, envelopes, LFOs — partly built), `output-routing-and-mixer.md` (`TrackMix`, built), `sequencer.md` (tracks, built core), `wxcf.hpp` (built).

---

## 1. Vocabulary

The words the UI, the docs and the code use. Engine identifiers were renamed to match in stage 1 (2026-09-04); the "engine identifier" column records what they were called before, for reading older history.

| Term | Meaning | Was called | Engine identifier today |
|---|---|---|---|
| **Sample** | A resident PCM buffer with its own record (markers, gain, name), loaded from an SD asset. Referenced by Voices; owned by nobody but the Sample Pool. | sample, WAV | `LoadedSampleInfo` / `s_loaded_samples` (bare) and `Sfz::SampleTable` (import) |
| **Sample Pool** | The single registry of resident Samples (§4): every Sample the Daisy holds, whoever loaded it, refcounted by path. What the Sample Manager lists. | registry, loaded samples | two registries today; `SampleRegistry` target |
| **Asset** | A stored audio file on the SD card: a recording, a wavetable, an `.sfz` set. Becomes a Sample when loaded into the Pool. | file | SD path + sidecar metadata |
| **Oscillator** | A Voice's **single** sound source (§3.1): a *Sample* oscillator (a Zone map over Samples — a multisample or a pad map). There is no oscillator type field; a wavetable source is a deferred design (`oscillator-sources.md`). | oscillator source, layer | sampler `Zone[]` today; no typed `Oscillator` yet |
| **Zone** | One Sample mapped to a key × velocity range inside a Sample oscillator. Unchanged. | zone | `Zone` |
| **Voice** | **Confirmed 2026-09-03 (replacing "Patch"):** one playable, named, tagged, saveable sound: one Oscillator → Filter → Amp/Pan, with three envelopes, two LFOs and a mod matrix (§3). Saved as `.wxv`. Gets loaded *into* a Track. A drum **Kit** is a drum-mode Voice, not another kind of thing. *Was called Instrument until 2026-10-08.* | Instrument, Patch, Preset, Program, Sound | `Voice` (`voice.hpp`) |
| **Track** | **Confirmed 2026-09-02:** one sequencer track (formerly "slot") *and* one space in which an active Voice can be loaded, responding to MIDI messages on its designated channel. Sixteen of them. Also owns a mixer strip and a polyphony limit. What a note is *addressed to*. | slot, voice slot, channel | `kNumTracks`, `Tracks::Track()`, `VoiceInstance::track`, `NoteMessage::channel` (was `kNumVoiceSlots`, `VoiceBank::Slot()`, `Voice::slot`); `pattern.hpp`'s per-track step row is `TrackSteps` (was `Track`) so the word means one thing |
| **Bank** | **Confirmed 2026-09-04:** a numbered table of **128 Voice slots** (0–127) saved as one self-contained file, `.wxb`, addressable by MIDI Program Change (§3.6). A Bank is *storage* — target (2026-10-06): Load Bank fills the Project's 128-slot Voice Pool and Program Change selects a Pool slot ([decision](../architecture.md#numbered-pool-slots-bank-load-and-program-change-decided-2026-10-06)); a Bank never owns runtime sound. | bank, sound pool, program bank | none; the 16 runtime Tracks are `Tracks` (was `VoiceBank`) so "Bank" means only this |
| **Voice instance** | One temporary note/layer using one mono or two stereo render channels from the configured budget, through a Voice's signal path. An *engine* term; it never names a page or a user entity again. Track → Voice → voice instance is a dynamic allocation from one shared pool, never a static Track↔voice-instance mapping (§5). | voice | `VoiceInstance`, `WAVEX_NUM_VOICE_INSTANCES` (`hardware_config.h`; were `Voice`, `WAVEX_NUM_VOICES`, `kNumVoices`) |
| **Performance** | Former page name for the live Track/mixer setup now accessed through Project. No separate saved entity or file; Project directly owns the setup. | multi, part, performance | Project's target `Tracks[16]` plus mixer state |
| **Pattern** | A group of notes/velocities over a fixed span — default **2 bars of 16ths = 32 steps** — with one step row per Track. The sequencer's unit of composition. | pattern | `Pattern` (`pattern.hpp`, built: 1–64 steps, default 16 → 32) |
| **Song** | An ordered arrangement of Patterns over time, at a tempo and swing setting. | song, chain | target Song arrangement — not yet in code |
| **Scene** | A performance snapshot of mixer, macros, mutes, and optional Pattern selection. It references content and never embeds Samples, Voices, or Pattern data. | performance | target only; `scenes-and-performance.md` |
| **Project** | The portable root that stores Track/mixer setup, Patterns, Songs, settings, Bank and Voice/asset references; Scenes when implemented. | project | Project codec built; device save/load and Scene storage remain open |
| **MIDI channel** | 1–16 on the DIN/USB input. A *routing input* to Tracks, never the same word as Track. | channel | `MidiEvent::channel` |
| **Mod slot** | One row of a Voice's modulation matrix. Keeps "slot" — it is the conventional word there and it is never confused with a Track once Track exists. | mod slot | `ModSlot`, `Voice::mod_slots[8]` |

Why **Track** and not Channel: with MIDI routing configurable (§2.2), track≠channel is the whole point, and the sequencer and mixer already say "track". Why **Voice** and not Patch/Preset/Program: it is what E-mu, Akai and every sampler manual call the thing a keyboard plays; "Preset" is now planned as the saved *stack of Voices* (stage 6 of the Voice/Preset roadmap); "Program" is MIDI-accurate but unfamiliar as a noun; "Patch" was tried and felt wrong for a sampler. Tracks are numbered **1–16 on screen** and 0–15 on the wire, formatted only through `trackDisplayNumber()` (`ui/current_track.h`, built 2026-09-04).

### 1.1 Ownership hierarchy

The hierarchy is a set of ownership and reference rules, not a requirement that
every object be serialized inside the object above it:

```text
SD assets ──load──▶ Sample Pool (resident Samples, refcounted) ◀──┐
                                                                  │ Oscillator Zones reference Samples
Bank (.wxb): Voice slots[128] ──copy into──▶ Track               │
                                                                  │
Project                                                           │
├── Tracks[16]                                                    │
│   ├── active Voice ──────────────────────────────────────────────┘
│   └── MIDI routing, polyphony, mixer strip
├── Patterns -> TrackSteps[16] -> Tracks
├── Scenes   -> performance state + optional Pattern reference
└── Songs    -> ordered Pattern references, repeats, tempo, overrides
```

The resulting save policy is explicit:

- Assets belong to the card and are referenced by stable path; Samples belong
  to the Pool and are referenced by runtime id only inside the engine — never
  in a file.
- A Voice owns sound design: its Oscillators (and their Zones), filter,
  amp, envelopes, LFOs and mod matrix. A drum Kit is a drum-mode Voice,
  not another layer.
- A Track owns the active Voice binding, MIDI routing, polyphony policy,
  and mixer strip.
- Project directly owns the live Track/Voice bindings, routing, mixer
  and mutes. Performance is the former page label, not another saved object.
- A Pattern owns musical time: notes, triggers, probability, micro-timing, and
  parameter locks. It does not own or silently replace Track Voices.
- A Scene owns recallable performance state, not content.
- A Song owns form by arranging Pattern references and overrides.
- A Bank owns 128 saved Voices as a unit. It is a file: loading from it
  copies; nothing plays "from the Bank".
- A Project owns the portable working set and its references. Export/snapshot
  may copy referenced assets; normal save does not duplicate them.

Pattern changes preserve Project Track/Voice setup. Scenes recall only
their defined controls; Voice replacement remains an explicit Project/Track
action. Pattern ownership does not change when menus are regrouped.

### 1.2 Oscillator type is below Voice, voice instance is below note resolution

Sampler and wavetable data may both be PCM, but they are different oscillator
contracts. A Sample oscillator maps arbitrary recordings through Zones; a
wavetable oscillator (deferred design, not in the Voice today) would scan fixed-length single-cycle frames. They share
the Voice, Track, Pattern, and Song hierarchy, not source-specific
assumptions. See `oscillator-sources.md`.

A Voice is the saved blueprint. A Voice is the temporary runtime
allocation created after a Track's Voice resolves a note or trigger. UI
and persistence must never use "Voice" as a synonym for Voice.

### 1.3 Nothing claims a Track without asking (rule, 2026-09-03)

Anything that binds, replaces or reserves a Track — loading an Instrument,
loading a Sample onto a Track, replacing Pool sounds from a Bank — names the
Track it will use and, **if that Track already holds something, asks before
replacing it** ("Track 3 holds *Piano* — replace?"). An empty Track needs no
prompt. The boot-time SFZ autoload that silently owned Track 1 was the
mechanism behind the 2026-09-03 "Select does nothing" finding
(`WAVEX_DAISY_SFZ_BOOT_ENABLED` now defaults to 0). MIDI Program Change is the
one exception (§3.6): it is addressed to a Track by the user's own routing and
cannot wait for a dialog.

---

## 2. Track

**Built 2026-09-05** (stage 7). What follows describes the shipped model; the
differences from the original sketch are named where they occur.

### 2.1 Fields (engine-resident, host-testable)

```cpp
struct Track {
    Voice  instrument;       // the resident Voice (voice.hpp), by value as today
    uint8_t     midi_in;          // 0 = Omni, 1..16 = that channel, 0xFF = Off
    uint8_t     poly_limit;       // 1..WAVEX_NUM_VOICE_INSTANCES; 0 = no limit (default)
    uint8_t     priority;         // steal priority, 0 = lowest (default), see §5
    uint8_t     program_change;   // 1 = Program Change on midi_in selects Pool slots (§3.6), 0 = ignore
    // TrackMix strip lives in TrackMixer (built); sequencer lane in Pattern (built).
};
```

`Tracks` (renamed from `InstrumentBank` in stage 1) holds 16 of these behind `Tracks::At()` — not `Track()` as sketched above, because a member function of that name hides the `Track` type inside the class. Nothing about `Instrument` changed for this step.

**Numbering.** `midi_in` is **1-based (1..16) because it is displayed**, so Track 1 listens on MIDI channel 1 and no screen has to re-derive an offset; 0 is then free for Omni without colliding with a real channel. The wire channel MIDI itself delivers is 0-based, and that conversion happens in exactly one place — `MidiWireToDisplayChannel()` in `protocol.h`, which `TrackAcceptsMidiChannel()` uses. Track indices stay 0-based in code and 1-based on screen, as since stage 1.

`midi_in` routes notes and enabled Program Changes. Track setup exposes the
saved Program Change enable flag. `poly_limit`/`priority` remain stored and on
the wire as inert legacy metadata. The explicit saved allocation policy in §5
owns runtime caps and stealing.

### 2.2 MIDI routing: poly, omni, and everything between

A note from the **MIDI input** carries a channel. A note from an **internal source** (Play page grid, sequencer, arpeggiator) is addressed to a track directly. These are different things and the wire must say which:

- `NoteMessage::channel` gains an addressing bit: `NOTE_ADDR_TRACK = 0x80`. Set → `channel & 0x0F` is a track index (internal sources). Clear → it is a MIDI channel (the ESP32 MIDI task forwards raw events unchanged, as it does today).
- The Daisy routes: a MIDI-addressed note-on goes to **every** track whose `midi_in` matches (`Omni`, or equal channel), each resolving through its own Voice. That is layering for free, and it is exactly standard MIDI behaviour:
  - **Multi/poly mode** (default): track *t* has `midi_in = t+1`. One channel per track, as today.
  - **Omni**: any set of tracks with `midi_in = Omni` all play from any channel. "All tracks omni" is the classic single-timbral mode; "two tracks omni" is a split-less layer.
  - **Off**: sequencer-only tracks that ignore the keyboard.
- Note-off consumes the oldest unreleased press for its input source/pitch and
  releases its original groups, even after routing changes or stealing. MIDI
  channels and direct Track sources have separate identities.
- The existing global ESP32-side channel filter (`midi_set_input_channel`) was redundant and is **removed** rather than kept as a second, conflicting filter — a Track set to listen on MIDI 5 could otherwise be silenced by a settings page with nothing on screen to explain why. Settings › MIDI now shows "Receive channel — per Track"; the Track page (stage 4) is where it is edited. Until then the defaults reproduce the previous behaviour exactly, and the debug console sets it for bench work.

Routing lives on the **Daisy**, not the ESP32, because tracks live there, it is a 16-entry compare in the note handler (main loop, not the callback), and it keeps one note = one link message regardless of how many tracks it lands on. The mixer's "ESP32 expands solo before sending" precedent does not apply: solo is UI state, routing is engine state.

Protocol: `MSG_TRACK_OP` **0x63** (decided at implementation, keeping the instrument/track block contiguous) with `{op, track, value}`: `SET_MIDI_IN`, `SET_POLY_LIMIT`, `SET_PRIORITY`, `SET_PROGRAM_CHANGE`. Idempotent, tiny, round-trip tested.

Two consequences worth stating, found while building this:

- **A routing change does not disturb a sounding note.** `midi_in` decides where the *next* note goes; a Track switched to Off while holding notes releases them normally rather than cutting. The one window is a note whose routing changed between its on and off, which resolves on the next note-off from that source. A mid-note routing change is a user action, not a real-time path, so it does not justify per-voice routing state.
- **Addressing is chosen at the call site, not by a flag.** The frontend has `inter_mcu_send_note_{on,off}_track()` and `..._midi()` rather than one function taking a bool: the caller always knows which it means, and a boolean argument at the call site is exactly the kind of thing that gets passed the wrong way round.

### 2.3 What a track does *not* own

Filter/envelope/tuning are Instrument properties (§3). A parameter change is addressed to a Track — `MSG_CONTROL_CHANGE`'s `channel` field, which the frontend used to send as 0 — and `OnControlChange` writes it into **that Track's Instrument**, which is the authority a later note reads. `VoiceManager::ApplyLiveParams` pushes the bounded live controls onto *sounding* voices for only that Track, so a knob on Track 3 cannot move Track 5's held notes. The prepared handoff preserves source cursors/loops, zone gain/tuning, envelope phase and LFO phase; map/sample assignment and Instrument replacement retain their stop/next-note boundaries. Gain/pan and oscillator controls compose separately from per-zone gain and tuning, while gain locks remain relative to the resolved trigger.

The filter's mode, topology, slope and drive are Voice properties as well and ride the same per-Track snapshot; the former engine-wide `WAVEX-FILTER` bench switch and its mailbox are gone (2026-09-14).

### 2.4 The selected Track (shared UI state — built 2026-09-04)

The root setup page is named **Project** from 2026-09-14. Track remains
the musical entity; this page configures those parts collectively and stays
outside Sequencer. Historical references to the Track page below refer to
this same page. Its initial controls include assignment, MIDI input, level
pan/balance and mute; future polyphony/Bank/Scene controls retain their roadmap stages.

Every page acts on **one** selected Track (`ui/current_track.h`): Play sends notes on it, the Sample Manager assigns to it, the Instrument page edits it, the browser loads into it. Before this existed, four pages kept four private copies, which was the whole of the "which Track?" bench finding. Rules:

- The Track selector shows **eight Tracks per page** (1–8, 9–16); paging, not a 16-wide strip, so the numbers stay legible on the 1280×800 panel.
- The selection is **displayed on every page** as a header chip — `T3 · Piano` — alongside the SHIFT chip, and **changed from anywhere** with one gesture (Shift + encoder, or Track −/+ softkeys on the pages that act on a Track: Play, Instrument, Sample). The Track page (§6) holds what does not fit in a chip: MIDI in, poly limit, program change, mixer strip, Load/Save. Decided 2026-09-04 (§9 item 4); the bench finding was precisely that no page said which Track it was acting on. As built from 2026-10-20 the one gesture is the chip itself: touching the Track chip opens the Track picker on every page, and the Samples tab's destination cards open the same picker (`ui-architecture.md` "Track picker"); the panel's TRACK_PREV/NEXT keys remain the hardware route.

---

## 3. Voice

### 3.1 What it is — the signal path (target, decided 2026-09-04)

A Voice is a small synthesizer whose oscillator happens to play samples:

```text
Osc (Sample) ─▶ Filter ─▶ Amp / Pan ─▶ Track mix bus
                                        (Stage B: per-voice DAC / TDM slot)

Env 1 → Amp (hard-wired)      LFO 1 (per voice)      Mod matrix: 8 rows
Env 2 → Filter (default)      LFO 2 (per voice)      source → destination × depth × curve
Env 3 → Pitch (default)       + 1 global LFO (engine)
```

Stage B has exactly one analog VCF/VCA per voice (`analog-voice-board.md`), so the digital voice takes the same shape (one oscillator into one filter) and the analog build is a routing change, not a different instrument. The oscillator is resolved from the note at trigger time from its Zone map. A map with no Zone for the note is silent and costs nothing. (Stage 1 of the Voice/Preset roadmap removed the former second oscillator, the oscillator mix and the oscillator type; the design below is the single-oscillator shape.)

```cpp
// Target shape. Everything below the first line is additive to today's Voice.
enum class FilterType : uint8_t { SvfLp = 0, SvfHp, SvfBp, SvfNotch /* 4 defined; 8 values reserved */ };
enum class FilterTopology : uint8_t { Svf = 0, Ladder /* which implementation renders the type; 2 and 3 retired */ };

struct Oscillator {
    float    level;                   // into the filter
    float    pan;
    int8_t   coarse_tune, fine_tune;  // composes with each Zone's own tune
    uint8_t  keytrack;                // 1 = pitch follows the note (Keyboard); 0 = fixed (pads)
    Zone     zones[kMaxZonesPerOsc];  // Sample: the key × velocity map (kMaxZonesPerOsc = 32, as kMaxZones today)
};

struct Voice {
    char            name[24];            // built 2026-09-04
    uint8_t         tags;                // bitmask (§3.4)
    InstrumentMode  mode;                // Keyboard / Drum (built) — see §3.2
    InstrumentOrigin origin;             // built 2026-09-02; "imported vs built on-device" only, once §4 lands
    int8_t          transpose, fine_tune;
    float           trim_gain, trim_pan; // the Voice's own level/centre, NOT the Track fader
    Oscillator      osc;                 // the single sample oscillator
    struct { FilterType type; float cutoff_hz, resonance, keytrack, env2_amount; } filter;
    struct { uint8_t velocity_curve; }                                              amp;
    Adsr            env[3];              // env[0] amp (hard-wired), env[1] filter, env[2] pitch by default
    LfoParams       lfo[2];              // per-voice LFOs: wave, rate (Hz or tempo division), delay/fade, retrigger
    ModSlot         mod_slots[8];        // built
    uint8_t         output;              // 0 = Track's stereo bus (now); Stage B: DAC/TDM slot. Moves here from Zone::output_bus
    uint8_t         poly_mode;           // poly / mono / legato
    // Reserved, not fields yet: FX selection + params (a WXCF chunk id is reserved so files written
    // before FX exists load after it).
};
```

**What exists today**: one Sample oscillator with a single zone map
feeds one mono/stereo filter path with independent filter state per channel and one amp envelope per voice. Env 1 runs per sample; Env 2
and Env 3 run at block rate. The eight-row matrix supports cutoff/gain/pitch/pan
and the three envelope sources. Oscillator settings, the Key Map, Env 1–3,
matrix rows and two per-voice LFOs have revisioned touch editors; the live
handoff preserves held-note state for their supported controls. Expanded WXV
fields have a Voice-owned storage home. Selectable filter modes,
additional modulation destinations and Voice output/polyphony behavior
remain open.
See [the as-built Voice model](voice-model.md) for validation and
the [roadmap capacity checkpoint](../roadmap.md#2c--callback-capacity-checkpoint)
before expanding the callback.

**Trim vs. mixer.** A Voice's `trim_gain/pan` is part of the *sound* ("this piano is quiet"); the Track's `TrackMix` fader/pan/mute/solo is part of the *mix* ("bring the piano down in this song"). Loading a Voice never touches the mixer strip. This is the same split every DAW and every E-mu makes, and it is what lets a Voice be reused across projects.

**Filter type.** The TPT SVF (`svf_filter.hpp`) is the v1 filter: it is built, stable under modulation, and already computes LP/BP/HP internally, so exposing the mode is cheap. `FilterType` is a 3-bit field — 8 values reserved, 4 defined — so a 24 dB cascade or a ladder model is a new value and a new renderer, not a file-format change.

**Envelopes.** Env 1 is hard-wired to the amp because a voice must always have one. Env 2 and Env 3 reach their defaults *through the mod matrix*: the Filter page's "Env amount" and the Osc page's "Pitch env" knobs edit those two matrix rows, so the common case needs no matrix editing and the matrix stays the single truth. All three envelopes are mod sources (`SRC_ENV1..3`; today's `SRC_ENV_FILTER` keeps its wire value and becomes Env 2).

**LFOs.** Two per-voice LFOs owned by the Voice (rate, wave, delay/fade, retrigger — the E-mu delayed-vibrato shape) plus **one** engine-global LFO (free-running or tempo-synced; the "modular's LFO bank" case, `param-locks-and-modulation.md` §5). A Voice must sound the same on any Track, which is why its vibrato and wobble are its own; the global one is for performance-wide movement. Today's `SRC_LFO1` becomes the global LFO, `SRC_LFO2` is retired-but-reserved (reads 0, like `SRC_PARA_ENV`), `SRC_LFO_VOICE` is voice LFO 1, and `SRC_LFO_VOICE2` is appended.

**Mod matrix destinations** grow, append-only, from today's `CUTOFF / GAIN / PITCH / PAN` to add `RESONANCE`, `OSC1_PITCH` (the oscillator pitch route), `LFO1_RATE`, `LFO2_RATE`. Ids 7 (`OSC2_PITCH`) and 8 (`OSC_MIX`) are retired and never reused; wavetable-position destinations are not allocated. Evaluation stays control-rate, per voice, per `param-locks-and-modulation.md` §3.

### 3.2 One Voice type, two editors (drum pads vs. keyboard ranges)

Akai has two program types — *Drum* (a pad is one fixed-pitch sound with its own filter/envelopes) and *Keygroup* (a key range pitch-tracks one multisample, parameters per range). The differences are only (a) whether pitch tracks the note and (b) how finely the voice parameters are set. WaveX does not need two types: `InstrumentMode::Drum` (built) is "zone per key, note forced to root, no pitch tracking" and `Keyboard` is "ranges that pitch-track", over the **same** `Zone` model; and the "per-pad parameter set" is the per-zone override below. So there is one Voice type and **two editors** — a **Pad Map** (16 pads, per-pad Sample, choke, and optional per-pad filter/env) and a **Key Map** (key/velocity ranges over a keyboard) — chosen by `mode`. Decided 2026-09-04 (§9 item 8).

**Voice-level defaults vs. zone overrides.** A Voice owns `filter` (type, cutoff, resonance) and `env`; a zone follows them unless it sets `ZONE_FLAG_OWN_FILTER_ENV`. That is what lets a 16-pad kit be given one envelope instead of sixteen. The Voice page's Filter and Env tabs edit the Voice; the Pad Map overrides per pad (the MPC drum case). SFZ import sets the override on every region, since an `.sfz` always carries its own values, so imported Voices sound exactly as they did before the split. Resonance has no per-zone field and always comes from the Voice.

The touch Pad Map's **Sound** key opens per-pad cutoff and amp
attack/decay/sustain controls, audition, pad choice with the first navigation
encoder, and **Inherit** to clear the shared override. Edits affect subsequent hits and
are saved by the kit's **Save copy** operation. Sounding overridden voices
also retain their cutoff/envelope through Voice live edits. Resonance
remains Voice-owned; one-shot pads ignore note-off, so this page does
not offer an ineffective release control. General zone editing is built;
future filter-envelope/multiple-envelope expansion remains separate work.

The connected-board kit workflow verifies these four values through WXV
save/reload on a different Track, inheritance reset, empty-pad navigation
and preservation of another Track's sounding voice. The host tests cover
stale selection, malformed values, busy/replayed edits, pending UI drags
and immutable prepared snapshots. The normal two-board build and ten
focused HIL cases passed on 2026-09-10. Hardware listening quality and the
complete Phase 2 gate remain separate checks.

### 3.3 Persistence: `.wxv` over WXCF

`voice-model.md` §5 specified the container; the Voice codec over it is `firmware/shared/wxv/wxv.hpp` (host-tested, `firmware/shared/tests/wxv/`). Chunks are laid out so that a file written before a feature exists still loads after it (readers skip unknown chunks), and so that an oscillator's chunk is typed by the oscillator, never by the Voice.

**Stored-format reset (Stage 3 of the Voice/Preset roadmap).** The persisted formats were wiped and recreated; older versions are refused, never read:

| WXCF file type | Format | Version written | Readers accept |
|---|---|---|---|
| 1 | Voice (`.wxv`) | 2.1 | 2.1 and later 2.x |
| 6 | Project | 4.0 | 4.0 only |
| 7 | Bank (`.wxb`) | 4.0 | 4.0 and later 4.x |

Stage 4 reset the Pattern file (type 5) to 2.0 and the Project to 3.1: drum steps carry a pad mask with per-pad velocities and the per-row melodic flag is gone. Stage 6a reset the Project again, to 3.2: Tracks bind Preset slots and the Preset Pool is stored (see [Project persistence](project-persistence.md#file-transaction)). Stage 6c reset the Bank to 3.0: it stores up to 128 numbered Presets plus a deduplicated table of the Voices they reference (see [Bank persistence](bank-persistence.md#model-and-format)); Banks below 3.0 are refused. Stage 7c reset both again, to 4.0 (decision 16): a Bank stores the whole Voice Pool and Preset Pool at their slot numbers (or a selected subset), and a Project stores the sequence only, with its sounds in a Bank in its own folder (see [Bank persistence](bank-persistence.md#model-and-format) and [Project persistence](project-persistence.md#file-transaction)); Banks and Projects below 4.0 are refused. Pattern 2.0 is the only Pattern version read. The WAV sample sidecar keeps its version. The 1.x read-compatibility code is deleted: the retired OSC2 chunk, the legacy ARP chunk, the ignored oscillator type and mix bytes, and the short FILT/LFO/oscillator-header forms. Chunk ids 0x11 and 0x42 stay retired and are skipped like any unknown chunk. The chunk table:

| chunk | payload | status |
|---|---|---|
| `HEAD` | name, tags, mode, transpose/fine, trim gain/pan, output, poly mode (WXV 2.0 carries no oscillator-mix field) | built |
| `OSC1` | `{level, pan, tune, keytrack, mono}` then the Zone array, each Zone **plus its Sample's card path** (never a runtime id) and per-zone overrides. There is no second oscillator chunk (id 0x11 is retired); a Wavetable body is a deferred design (`oscillator-sources.md`) | built |
| `FILT` | type, cutoff, resonance, keytrack, env2 amount | built |
| `AMP` | velocity curve | built |
| `ENV1`, `ENV2`, `ENV3` | ADSR each | built |
| `LFO1`, `LFO2` | per-voice LFO params | built |
| `MODM` | the mod rows | built |
| `FXCH` | *reserved*, empty — readers skip it today | reserved |

The codec now retains the oscillator map, filter,
Env 1–3, matrix and per-voice LFO settings. The live sound handoff updates
supported held-note controls while preserving source cursors, loop state and
envelope/LFO phase. Map or sample assignment and Instrument replacement keep
their stop/next-note boundaries. Additional destinations
remain reserved for later stages.

Three things the format does that the container alone does not. A known chunk
whose payload is *longer* than the reader understands has its tail skipped, so
a later writer's extra fields are harmless. Repeated records (Zones, mod rows)
carry an explicit **stride**, so a future wider Zone is walked rather than
misaligned. And a known chunk *shorter* than its fixed part is rejected as
corruption rather than defaulted — widths only grow, so a short one can only
be a bad read, and a bad read must not load as a silent half-Voice.
Floats are validated on read (`voice-model.md` §5's "no floats-with-NaN
risk"): a non-finite or out-of-range value falls back to that field's default,
because one bad gain should not cost the user the Voice.

Load: parse, dedupe paths, load Samples through the Pool (§4), bind. Exactly the SFZ loader's pipeline with a different front half — `SfzLoader`'s phases (`Probe → AwaitVoiceStop → Allocate → Read → Commit`) become a generic **InstrumentLoader** with two parsers feeding the same `MappedInstrument`. **An `.sfz` is an import format for a Voice, not a different kind of thing**; "Save" always writes `.wxv`. The Voice Browser lists both. A zone path is either absolute or relative to the `.wxv` it is read from (the rule the SFZ importer applies to `sample=`); a document nested in a Bank has no location, so its paths are taken as written.

Location: `0:/wavex/voices/<name>.wxv`, Samples referenced by absolute card path. **Save with samples** (`VOICE_OP_FLAG_WITH_SAMPLES`) instead copies every referenced WAV into `voices/<name>/` and writes the zones' paths relative to the `.wxv` (`<name>/<file>`), so the file and its folder move between cards as a unit. Zones sharing a sample share one copy; the folder is flat, so a second source with the same file name gets its Pool id as a suffix (`kick-12.wav`). A sample that already sits where its copy would go is not copied over itself. The name, card space for every copy plus the document, and the source files are all checked before the first byte is copied; a failed copy removes its partial file, but files already copied stay in the folder. Card layout, so user data stays apart from everything else:

On Pad Map or Key Map, **Shift → Save copy...** opens the name sheet. Its `WAVs: Off/On`
softkey defaults to Off on each entry; On sends the save flag with the name.
The page retains the pending request while readback reports the backend busy,
and still treats five seconds without that confirmation as an uncertain save.

```text
0:/wavex/samples/      user WAVs, any subfolders (Browse root)
0:/wavex/sfz/          imported multisample sets (as today)
0:/wavex/voices/  *.wxv  (+ <name>/ for "save with samples")
0:/wavex/banks/        *.wxb  (+ optional <name>/samples/ for "save with samples")
0:/wavex/projects/     *.wxp
0:/wavex/recordings/   Record page output
```

### 3.4 Tags

**As built, 2026-09-21:** the fixed vocabulary is `Drum, Bass, Lead, Pad,
Keys, FX, Vocal, Loop`. Voice → Tags stages multiple categories with
Apply/Revert. Apply checks the current Voice revision and changes metadata
without stopping voices; Voice Save persists the existing WXV HEAD bitmask.
A changed revision replaces a staged draft with authoritative tags. Leaving the
page discards an unapplied draft; a pending mutation blocks navigation until
confirmed, disconnected or timed out. Timeout rereads without replaying the edit.

Voice Browser → Shift → All tags / Tag < / Tag > selects All or one category.
The choice survives page re-entry. Folders remain visible. Tagged listings inspect
WXV metadata, excluding untagged files, malformed/unreadable WXV and SFZ imports;
All includes SFZ, which can be tagged after import and saved as WXV.
The existing directory cache admits at most 256 entries including folders **before**
tag filtering. Filtered pagination uses that same compacted snapshot. Wider
listings remain roadmap work.

The Daisy foreground scans at most one 42-byte-or-smaller metadata read per pass,
skips unrelated chunk payloads and closes the file before yielding. It pauses
while streaming or another storage job owns the card. No sample PCM is loaded for
filtering. Host tests cover metadata bounds, revision rejection, save/recall and
real-LVGL Apply/Revert/stale-state behavior; hardware acceptance is HV-033.

### 3.5 Pattern and Song (the sequencer's nouns)

Confirmed 2026-09-02 alongside Track and Voice, so that the four words are defined in one place. The sequencer design proper is `sequencer.md`; this section records only how these nouns relate to Tracks and Voices and where the current model differs.

```
Project (.wxp)
├── Tracks[16]      : Voice (by .wxv/.sfz path), midi_in, poly_limit, TrackMix strip   ← §2
├── Bank            : path of the current .wxb (§3.6)
├── Patterns[≤128]  : length (default 32 = 2 bars of 16ths), scale, swing*, TrackSteps[16]
└── Songs[≤16]      : tempo, swing*, ordered (pattern, repeats) list
```

- **A Pattern's step row *t* plays through Track *t*'s Voice.** There is no separate "kit" object: a drum kit is a drum-mode Voice on a Track (`voice-model.md` §8, already decided). Loading a different Voice into a Track changes what every Pattern's row *t* sounds like — which is the point, and how a Song can be re-voiced.
- **Tempo belongs to the Song.** Today it is a single project-level value (see `sequencer.md` "Pattern and voice models"); a Song that carries its own tempo is what "arranged over time at a tempo" means. The project keeps a default for pattern-mode playback with no Song selected.
- **Swing (*)**: built as *pattern*-level (`Pattern::swing`, 50–75), and that is musically right — different patterns can have different feel. The Song's swing is a **default** that a Pattern follows unless it sets its own (`swing = 0` meaning "follow song"). Confirm or simplify (§9 item 8 of the 2026-09-02 list).
- **Default length 32.** `pattern.hpp` supports 1–64 steps and defaults to 16; the default becomes 32 (2 bars × 16 sixteenths). No model change, one constant plus the step-editor UI showing two bars.
- Steps carry `{on, velocity, probability, micro_offset, retrig, param_locks[≤4]}` (built) — "notes/volumes" is `on`/`velocity`; the rest is already there for later.

### 3.6 Bank: Presets and their Voices in one file (`.wxb`)

**Bank 4.0 (Stage 7c, 2026-10-09):** a Bank saves the **whole Voice Pool and Preset
Pool**, Voices no Preset names included, or a selected subset of Presets with the
Voices they name (roadmap decision 16, which revises decision 11's "referenced Voices
only"). A Project keeps its sounds as an ordinary Bank in its own folder. Bank 3.0
(Stage 6c) saved Presets plus the Voices they reference. The [Banks grid](../ui-architecture.md#banks-ui-v3-2026-10-07)
imports Bank Presets with their Voices into the Preset Pool and Voice Pool, Save as
Bank writes the whole set to a new Bank, the Presets page exports a marked subset,
Save copy duplicates a Bank, and channel-routed MIDI Program Change selects resident
Preset slots. The earlier Bank Manager, Store/Clear copy and slot Copy/Move
(2026-09-18) and selected-Track recall and sample preload are retired. The as-built
wire contract is in [the protocol reference](inter-mcu-protocol.md). A Project no
longer records a Bank from `banks/`: it carries its own `sounds.wxb`
([Project persistence](project-persistence.md)). V1 retains named-file editing rather
than an unsaved Bank copy. Save copy optionally includes the referenced WAVs; physical card portability
remains open in HV-038.

Every machine surveyed (Digitakt's 128-Sound pool, Octatrack's 128 Flex slots, E-mu's bank image, EP-133's numbered sounds, MIDI itself) has a numbered table of ready sounds. WaveX's playable unit is the Preset, so the **Bank** is a numbered table of Presets:

- **Shape**: 128 numbered Preset slots, each empty or one fixed-size Preset record, plus up to 128 numbered Voice slots, each an embedded Voice — the same chunk stream as a `.wxv`, so the two readers are one reader. A whole-set Bank holds every Voice of the Pool, named by a Preset or not; an exported subset holds the selected Presets and the Voices they name. Each Voice is stored once, at its Voice Pool slot number, and a Preset's references are those slot numbers (an import into free slots rewrites them; Replace complete set keeps slot *n* at slot *n*). Samples are referenced by card path, as in `.wxv`. `file_type` is allocated in `wxcf.hpp` alongside the others.
- **Residency**: only the Bank's *index* (128 × Preset name/tags/type/offset plus 128 Voice offsets, ~4.6 KB) is resident; a Preset or Voice chunk is read when it is imported into the Pools. Samples come from the Pool, so importing Voices that share files with resident ones loads only the Samples not already resident — this is the workload the 1024-entry Pool (§4) is sized for.
- **Operations** (`MSG_BANK_OP`): open, new, save copy and Preset-slot readback; import into the Pools (`MSG_BANK_IMPORT`: Add, Replace, Replace complete set) and Save as Bank (`MSG_BANK_EXPORT`: an empty selection is the whole set, a selection is Export selected). Store Track → slot, Clear slot, slot copy/move, selected-Track recall and `PRELOAD` are retired. Status via `MSG_BANK_STATUS` with the same progress shape as `MSG_VOICE_STATUS`.
- **Program Change** (revised 2026-10-07; Preset slots since Stage 6a): MIDI PC *n* on a Track's `midi_in` channel points that Track at resident **Preset** Pool slot *n* (a Track binds a Preset, never a Voice) when `Track::program_change` is on (default on), with no card access. It replaces without a dialog — the message *is* the instruction, addressed by the user's own routing — and stops only the Tracks that change sound. Bank Select is retired. See [Bank persistence](bank-persistence.md#midi-program-change-resident-preset-slots-2026-10-07).
- **Not** an owner: a Bank never plays. The Pools hold working copies. Editing an imported Preset or Voice does not write back to the Bank; Save as Bank or Save copy publishes a new file, which is what makes "tweak, compare, keep or discard" safe.
- **Location**: `0:/wavex/banks/<name>.wxb`. "Save with samples" copies referenced WAVs into `banks/<name>/samples/` and rewrites each Zone path to that fixed card location. Copy the `.wxb` and its same-named folder together to the same WaveX layout on another card.

---

## 4. Sample residency: one registry — the Sample Pool

**Built 2026-09-05** (stage 3): `firmware/shared/audio/sample_registry.hpp` instantiated as `AudioEngine::SamplePool` (`audio/sample_pool.hpp`). Until then there were **two** sample registries: `audio_engine.cpp`'s `s_loaded_samples[]` (bare WAVs, pushed to the ESP32 as `MSG_SAMPLE_META`, visible in the Sample Manager, editable in Sample Edit) and `sfz_loader.cpp`'s private `s_loaded_samples[]` + `Sfz::SampleTable` (an import's samples: invisible to every page, un-editable, released wholesale when the next import replaced them), with `Instrument::origin` telling a zone which registry its ids meant. The design that replaced them, kept here because its measurements are the reason for its shape:

**One registry, refcounted by path** — the Sample Pool the UI names — exactly as `voice-model.md` §4 specified:

- `SampleRegistry` (shared, host-testable, HAL-free over a `SampleMemMgr`): `{sample_id, path hash, refcount, handle, LoadedSampleInfo record}`; capacity **`WAVEX_SAMPLE_POOL_CAPACITY` = 1024** (was 32; decided 2026-09-04). Ids are registry-allocated, unique for the life of the boot; `sample_id` is `uint16_t` on the wire, so 1024 is well inside the id space.

  1024 is a deliberate stretch past what the Track/zone model alone needs — 16 Tracks × 2 oscillators × 32 zones tops out at 1024 zone references, and a Bank's working set is meant to stay resident across Voice changes instead of being reloaded per swap. Five constraints come with it, and none of them are satisfied by simply raising the constant:

  - **The registry must be indexed, not scanned — measured, and it does not survive 1024.** This is the constraint that actually breaks, and it is not a bandwidth problem. `find_loaded_sample` (`audio_engine.cpp`) is a linear scan, and `ResolveNoteOn` calls the resolver once per zone that passes key/velocity filtering, stopping only after `kMaxLayerTriggers` (4) zones resolve successfully — so a note where many zones match but fail to resolve walks up to `kMaxZones` (32) scans.

    Measured on the Daisy at 480 MHz (DWT, `BenchmarkRegistryScan`, worst-case miss scan, nothing else resident):

    | entries | ns/scan | ns/entry | x32 zones |
    |--:|--:|--:|--:|
    | 32 (SRAM, today) | 1 412 | 44 | 45 us |
    | 32 (SDRAM) | 1 633 | 51 | 52 us |
    | 128 | 7 762 | 60 | 248 us |
    | 512 | 29 120 | 56 | 931 us |
    | **1024** | **205 645** | **200** | **6 580 us** |

    Three things that estimation would have got wrong:

    - **Per-entry cost is not flat.** It holds near 51-60 ns to 512 entries, then jumps ~3.5x to 200 ns at 1024. The working set crosses ~123 KB there and cache/SDRAM row behaviour changes, so the curve cannot be linearly extrapolated — which is precisely why this needed measuring rather than reasoning.
    - **SDRAM is barely the issue.** SRAM vs SDRAM at 32 entries is 44 vs 51 ns/entry, ~16%. Entry count and the 120-byte stride dominate, not which memory the table sits in.
    - **The 32-zone worst case is 6.6 ms**, past the `< 5 ms` in-to-sound budget the note path documents — from lookup alone, on a main loop that also refills SD. Typical cost is far lower (a hit averages half a scan, and most instruments match 1-4 zones, so ~0.1-0.4 ms at 1024), but the worst case is a real instrument shape, not a pathological one.

    The fix was measured too, at 1024 entries, both variants still reading the record from SDRAM afterwards because a real resolve has to:

    | lookup | ns/lookup | x32 zones | vs linear |
    |---|--:|--:|--:|
    | linear scan (today's shape) | 188 391 | 6 028 us | 1x |
    | binary search over a 4 KB SRAM index | 990 | 32 us | **190x** |
    | id encodes its own slot — no search | 330 | 11 us | **575x** |

    Both clear the budget by two orders of magnitude, so the choice is not about speed. What the numbers show is that **the floor is the record read, not the search**: direct indexing costs ~330 ns, which is essentially one random 120-byte SDRAM record access — the thing you must do regardless. Binary search costs 3x that, and the extra is the search itself (10 unpredictable branches plus index probes), not memory.

    That is also why **a hash buys nothing here.** A hash and a direct index both end at "compute a position, read the record", so both land on the same ~330 ns floor; the hash only adds a collision path and a table to size. Prefer making `sample_id` carry its own registry slot — e.g. slot index in the low bits, a generation counter in the spare high bits, with the record's own id re-checked on read so a stale id fails instead of silently resolving to whatever recycled that slot. That is O(1), needs no auxiliary structure and no extra memory at all, and it is the cheapest thing measured. Ids become registry-allocated under this design anyway, so this is the moment to pick the encoding.

    Do not ship the linear scan at this capacity.

  - **The registry table cannot live in Daisy SRAM.** `sizeof(LoadedSampleInfo)` is **120 B** (measured — it embeds an 88 B `SampleMetadata`), so 1024 entries is **120 KB** against roughly 140 KB of SRAM left at 73% used. Taking ~86% of the remaining internal RAM for one table is not viable, so the records belong in SDRAM (64 MB, currently unused) — which means the registry is only available on boots where SDRAM came up, the same way `sdram_available` already gates the SFZ loader. Note this is the *records*; the 4 KB lookup index above still belongs in SRAM.
  - **Audio data, not table size, is the real cap.** The sample arena is ~60 MB; 1024 resident samples means averaging <60 KB each (~0.6 s of 16-bit mono at 48 kHz). 1024 is the ceiling the table permits, not a working set to expect. Admission still runs through `WAVEX_INST_LOAD_RESERVE_BYTES`, and **eviction is never silent: a load that does not fit — in bytes or in entries — fails with a reason the UI shows** ("Pool full: 1024 samples", "RAM: 3.2 MB needed, 1.1 MB free"), replacing the oldest-first drop `audio_engine.cpp` does today. The user unloads; the engine never guesses.
  - **The frontend cannot mirror the whole registry.** `SampleMetadata` is 88 B, so 1024 records is 88 KB — PSRAM on the ESP32-P4, not internal SRAM. At UART4's 2 Mbaud (~200 KB/s at 8N1) a full mirror is ~510 ms, so it cannot be pushed eagerly on every change. The Sample Manager needs a windowed/paged query (`MSG_SAMPLE_META_REQ` by range) rather than the current "push everything, cache 8" model. A ~20-row visible window is ~2 KB, about 10 ms — comfortable against a 500 ms refresh.
  - **A page must be ONE batched message, not one per record.** `UART_MAX_PAYLOAD` is 2048, so ~23 `SampleMetadata` records fit in a single message, and the Daisy TX queue is only 4 deep (`daisy_uart_link.cpp` `MSG_QUEUE_SIZE`). Replying to a page with 20 separate messages drops most of them as queue overflow — exactly the defect the `MSG_TRACK_BINDING` broadcast had before it was changed to drain a bounded number per main-loop pass.
- `Load(path)` returns the existing entry (refcount++) if the path is already resident. Binding an Instrument to a track refs its Samples; unbinding/replacing derefs; refcount 0 frees — after the voice-stop handshake, which becomes **per-track** (`VoiceManager::StopTrack()` is already built; `s_voice_stop_all` stops being the only tool).
- The Sample Manager lists the Pool — every resident Sample, whoever loaded it, with a "used by: Track 3 (Piano), Track 7" column. Sample Edit can edit any of them; an import's samples get markers like any other.
- `MSG_SAMPLE_META` capacity on the ESP32 (8 today, the "can only describe 8 of 32" backlog item) grows, but at a 1024 registry it **pages** rather than mirrors — see the frontend constraint above. The Sample Manager's current "probe ids 1..64 every 500 ms" rebuild does not survive this and becomes a range query over the visible window.
- `Voice::origin` then means only "imported vs. built on-device" for the UI, not "which registry". `SfzLoader::ForgetLoadedSample` and the bridging resolver go away; there is one `SampleResolver`.

This is what makes **two soundfonts at once** ordinary: an Instrument on track 1 and an Instrument on track 2 hold refs into the same Pool; loading a third evicts nothing. It is also what lets a Track holding an import accept a bare-Sample assignment: today `SfzLoader::BindSample` must refuse (the import owns its samples and can only release them through the load handshake), and the UI says so; with the Pool the replacement is a deref plus a per-track stop, behind the §1.3 confirmation. Budget: `WAVEX_INST_LOAD_RESERVE_BYTES` (8 MB) stays as the guard; the RAM-resident cap per sample (`WAVEX_INST_MAX_RAM_SAMPLE_BYTES`, 4 MB) stays until streamed zones exist.

---

## 5. Polyphony

`WAVEX_AUDIO_CHANNEL_BUDGET` in `hardware_config.h` limits active mono render
lanes. One stereo voice instance costs two; a mono one costs one. `WAVEX_NUM_VOICE_INSTANCES`
counts note slots and defaults to that budget, so a future MCU can increase
capacity centrally. Configured capacity still requires a DWT workload and
linker-memory check. Physical output/CV groups are separate hardware limits.

The allocator includes release tails, prefers stealing releasing notes then
the oldest note, and can steal two mono notes to admit one stereo note. Two
oscillators share one voice's mono/stereo reservation; a silent oscillator
still reserves capacity because live level edits can make it audible.
Mono changes affect new notes, and never expand a held voice's reservation.
The user requested saved Voice/Kit allocation defaults on 2026-09-17:
Mono, 1–8-note limits and own-versus-global stealing. The newer
[allocation model](project-menu-and-voice-model.md#voice-and-kit-allocation-policy)
owns the semantics and supersedes this section's earlier Track-only algorithm.
Tracks may override those defaults without changing the saved sound.

Keep one shared physical pool. Enforce local limits before using a free slot,
then plan whole-note/layer-group victims within the permitted steal scope.
Own-only behavior does not reserve capacity or protect a sound from incoming
steals. Choke groups remain Track-local. Saved policies now use a separate
versioned WXV Allocation chunk and Project Track override, with centralized
`MSG_ALLOC_OP`/`MSG_ALLOC_SYNC`, confirmed UI and independent Track undo.
Voice policy shares sound Apply/Revert. Legacy limit/priority/poly-mode
fields remain inert metadata; old files default to Poly/Auto/Any and inheritance.
Mono keyboard fallback follows the last admitted held key without tying key
identity to voice-instance slots. See the allocation model for bounds and open bench gates.

---

## 6. UI map

Pages reorganised around the nouns. Each page owns exactly one thing.

| Page | Owns | Exists today as |
|---|---|---|
| **Project** | the live Track setup: selection (8 per page, §2.4), Instrument assignment, MIDI routing and Track mix | renamed from Track, with the current binding, Assign/Instrument Browser, Edit sound, MIDI input, Track level and pan; polyphony, Program Change, full Mixer and Scene recall follow their engine stages |
| **Instrument** | the selected Track's Instrument. Tabs: **Osc** (level, coarse/fine tune, key track, Mono, → Key Map or Pad Map by mode), **Filter**, **Amp**, **Env** (1/2/3), **LFO** (1/2), **Mod**; Name/Tags on the Track page's Save | Instrument page (renamed from "Voice" in stage 1, 2026-09-04; Sample/Env/Amp/Filter/Mod/LFO tabs exist; its TRACK param follows the selected Track — done 2026-09-12) |
| **Key Map** | Keyboard-mode oscillator: zones over key × velocity ranges | 32 stable slots, resident sample assignment/clear, staged inclusive key/velocity ranges and root note, audition, naming and WXV save copies (2026-09-11) |
| **Pad Map** | Drum-mode oscillator: 16 pads × Sample, choke, optional per-pad filter/env | touch editor with assignment, audition, choke, naming and new-copy saves; per-pad cutoff and amp attack/decay/sustain overrides with inheritance reset |
| **Voice Browser** | `0:/wavex/voices/*.wxv` and `sfz/**/*.sfz`; preflight; load into the selected Track (asks, §1.3); tag filter | Dedicated WXV/SFZ browser with Saved/Root shortcuts, preflight and confirmed Track load (2026-09-11); tag filtering awaits metadata support |
| **Bank** | the current `.wxb`: 128 Preset slots plus the Voice Pool, Open/New Bank, import Presets (with their Voices) into the Pools, Save as Bank (whole set) and Export selected (subset), Save copy | Banks Preset grid (UI v3, Bank 4.0 in Stage 7c, 2026-10-09); the earlier Bank Manager and its Store/Clear/slot tools were retired |
| **Sample Browser** | what is on the card; audition; **Import into Sample Pool** | WAV-only listing; Import never binds a Track (2026-10-05) |
| **Sample Manager** | the Pool: what is resident, who uses it, unload, assign to Track / to pad, **set current sample for editing** | exists; today cannot see an import's samples (§4); "Assign" with a replace confirm (stage 2, 2026-09-04); "to pad" waits for the Pad Map |
| **Sample Edit** | the **current sample**'s markers/gain/fades | exists |
| **Play** | the grid, addressed to the selected Track | exists; follows the selected Track (2026-09-04) |
| **Mixer** | 16 strips (Track level/pan already exposed in Project) | `output-routing-and-mixer.md` stage 3, not built |

"Selected Track" and "current sample" are the two pieces of shared UI state; both are ESP32-side, both survive page navigation like `SampleBrowserState` does. The selected Track is always visible as the header chip (§2.4), so no page needs its own Track readout — the strip on Play that today says "Track 3: …" collapses into the chip.

### 6.1 Workflows — what "frictionless" means in taps

The survey's common trait: every groovebox loads a sample straight onto the current pad/track and it plays, creating the sound object implicitly. WaveX's equivalents, counted from the main menu:

- **A. Hear a card sample on the keys (4 taps).** Play → pick Track → Browse → **Load**. Load with a Track selected builds a **Quick Instrument** on the Daisy — Init + one Zone at root C4 on the oscillator, Env/Filter at defaults — and binds it to that Track (today: `MSG_SAMPLE_LOAD` + `MSG_SAMPLE_SELECT`, which already does exactly this via `SfzLoader::BindSample`). Keys play it immediately. If the Track is occupied, the §1.3 prompt names what it would replace. Audition remains the non-destructive preview.
- **B. Build a kit.** Sample → Browse → Import collects WAVs in the Sample Pool.
  Voice → Osc → Sample Map → Pads → Shift → New drum kit... creates the sound
  on the selected Track. Choose a pad → Choose sample; Single assigns one hit,
  Multiple selects hits in tap order and Apply samples fills consecutive pads.
  Shift → Save copy... exports the Voice. Keys uses the same picker, with
  Spread keys or Keep ranges for multiple samples. See the
  [map authoring contract](../ui-architecture.md#sample-maps-as-built-2026-10-06).
  Separate Voice selection remains migration work. The Track-addressed
  editor now modifies Pool-owned sounds; Track assignment no longer owns their
  lifetime. See architecture §5.3 for the migration boundary.
- **C. Load a soundfont.** Browse → `.sfz` → Load → asks which Track (built 2026-09-04), keeps its name (built). Two on two Tracks share the Pool (§4).
- **D. Bank.** Banks → Open a Bank; select slots → Add selected (or Replace / Replace all, which preview the Tracks they switch); assign Pool slots to Tracks; tweak; Save as Bank. From a DAW: Program Change *n* selects Pool slot *n*.
- **E. Sequence.** Patterns address Tracks (Phase 2); nothing here changes that.

### 6.2 Replacing is always confirmed

Per §1.3: Load (sample, `.wxv`, `.sfz`) and Assign show "Track *n* holds *X* — replace?" when *n* is occupied. There is no undo for a replaced Instrument (its Samples may be freed), which is why the prompt exists; "Store to Bank first" is offered on the same dialog when a Bank is loaded.

---

## 7. Protocol deltas (summary)

| Change | Kind |
|---|---|
| `MSG_TRACK_BINDING_REQ` / `MSG_TRACK_BINDING` (0x47/0x48) carrying state, sample id and the Voice name | **built 2026-09-04** |
| `NoteMessage::channel` bit 7 = `NOTE_ADDR_TRACK` | **built 2026-09-05**; MIDI task never sets it, internal sources always do |
| `MSG_TRACK_OP {track, op, value}` (0x63) — `SET_MIDI_IN`, `SET_POLY_LIMIT`, `SET_PRIORITY`, `SET_PROGRAM_CHANGE` | **built 2026-09-05** |
| `VOICE_OP_NEW`, `VOICE_OP_SAVE`, `VOICE_OP_SET_NAME`, `VOICE_OP_SET_PAD_SAMPLE`, `VOICE_OP_SET_ZONE`, `VOICE_OP_SET_OSC`, `VOICE_OP_SET_FILTER`, `VOICE_OP_SET_ENV`, `VOICE_OP_SET_LFO` | new ops on the existing `MSG_VOICE_OP`; `MSG_VOICE_ZONE_SYNC` (0x62, reserved) for editor readback |
| `MSG_VOICE_OP` load path accepts `.wxv` as well as `.sfz` | behaviour |
| `MSG_BANK_OP` / `MSG_BANK_STATUS` (§3.6) | new messages |
| `MSG_SAMPLE_META_PAGE_REQ` / `MSG_SAMPLE_META_PAGE` (0x49/0x4A): one window of the Pool per frame | **built 2026-09-05** |
| `MSG_SAMPLE_META` gains `used_by` bitmask (16 bits) and a pinned flag; PROTOCOL_VERSION 2 | **built 2026-09-05** |
| `MSG_SAMPLE_LOAD` failure carries a reason code (`SAMPLE_STATUS_LOAD_FAILED` + `SampleLoadFailReason`) | **built 2026-09-04** |
| Doc rename: slot → track in `inter-mcu-protocol.md` | docs |

`PROTOCOL_VERSION` does not need to move for any additive change here; `NOTE_ADDR_TRACK` is the one to think about, and it is backward-compatible (an old Daisy masks `& 0x0F` and behaves as today).

---

## 8. Stages (one verified commit each)

Listed by dependency. Stages 1–3 and 7 are done. **Order for the rest, decided 2026-09-05 (§9 item 19): 7 → 4 → 5 → 6 → 8** — 7 is closed, so 4 is next.

- ~~**7 first**~~ **(done)** (Track model + MIDI routing). Smallest and independent of everything; it unblocks the *current* phase (the Phase 2 sequencer addresses Tracks with `NOTE_ADDR_TRACK`) and stage 4's Track page cannot exist without the `Track` fields it adds (`midi_in`, `poly_limit`, `program_change`). Removing the ESP32's global channel filter at the same time takes away a second, conflicting filter before the Track page would have to explain it.
- **4 second** (`.wxv` + editors), Pad Map piece first: persistence is what makes every editor's work survive a reboot, the Pad Map is the workflow the 2026-09-02 bench session asked for by name, and the Bank (6) nests 4's chunks. `ENV3`/`LFO*` chunks are written empty until 5.
- **5 third** (voice architecture): immediately after 4 so files never carry empty chunks for long (readers skip unknown chunks, so `.wxv` files written between 4 and 5 still load after it). Its DWT measurement at `WAVEX_NUM_VOICE_INSTANCES` is the input stage 8 needs.
- **6 fourth** (Bank): last of the file formats, so `.wxb` nests 4's *and* 5's chunks from its first version and never migrates. Program Change recall needs 7's `program_change` field, which is why it is not earlier.
- **8 last** (polyphony policy): "measure first" - 5 measures; `poly_limit`/`priority` live on 7's `Track`.

Rejected: 4 before 7 (the Track page would have needed a second visit); 6 straight after 4 (a `.wxb` format that predates 5's chunks is a migration for every Bank a user saves in between).

0. ~~**Bench findings, 2026-09-02/03**~~ — **done** (`2728662`, `33a1312`, `504406a`, `6f87ce6`): current sample for Sample Edit; SFZ subfolder fallback; shared selected Track with 1-based display; Voice name on the wire; Sample Manager explains a refused Select; loading a Voice asks which Track; boot autoload off.
1. ~~**Rename**~~ — **done 2026-09-04** in two commits: UI strings and docs (Slot → Track, Voice page → Voice, "Patch"/"preset" → Voice), then the identifiers (`kNumTracks`, `Tracks::Track()`, `Voice::track`, `TrackSteps`, `WAVEX_NUM_VOICES`, `UIInstrumentPage`, `SfzLoader::TrackLoaded/TrackName`, `VoiceManager::StopTrack/ReleaseTrack`; `NoteMessage::channel` documented as the Track address). Still saying "slot": the wire-struct field names in `protocol.h` and the local variables in `audio_engine.cpp`/`sfz_loader.cpp` that carry them — these go with the §7 protocol-doc rename, not before it.
2. ~~**Load-to-Track workflow**~~ (§6.1 A, §6.2) — **done 2026-09-04**: Browse "Load" of a sample goes straight onto an empty selected Track and binds it when the Daisy reports it resident; an occupied (or not-yet-reported) Track opens the Track picker with "Track *n* holds *X* — replace?"; a Track holding an imported Instrument is not a valid sample target until the Pool (stage 3) and the picker says so. Sample Manager "Select" is "Assign" and asks once before replacing a different sample. `MSG_SAMPLE_STATUS` gained `SAMPLE_STATUS_LOAD_FAILED` with a `SampleLoadFailReason`, so a failed load says why instead of timing out. "To pad" waits for the Pad Map (stage 4).
3. ~~**Sample Pool**~~ (§4) — **done 2026-09-05** (`1622b9b` and the commit after it): `WaveX::Audio::SampleRegistry` (shared, host-tested; ids name their slot with a generation, 2 KB SRAM index, records in a 192 KB SDRAM partition, `WAVEX_SAMPLE_POOL_CAPACITY` = 1024, admission fails rather than evicts); the engine's WAV list and the loader's private table both replaced by it; an import's samples are Pool entries (hits by path cost nothing), released per Track behind a per-track voice stop (`s_voice_stop_tracks`), so two imports share files and a sample replaces an import; `MSG_SAMPLE_META_PAGE_REQ/PAGE` page the Pool in one frame per window with `used_by`/pinned on each record; the Sample Manager pages and shows "used by". Verified on the bench by `tests/hil/test_sample_pool.py`. Not renamed: `SfzLoader` keeps its name (it still only reads `.sfz`; the `.wxv` reader of stage 4 is where `InstrumentLoader` earns the rename).
4. **Voice file and editors** — requested core editors built 2026-09-11. Done: Voice-level defaults + zone overrides (§3.2) with parameter changes addressed to a Track; the `.wxv` codec (§3.3); the document↔engine mapper (`voice_map.hpp`); the loader accepting `.wxv` through the same phases as `.sfz`. Done: new drum Voices, naming, new-copy saves and the sixteen-pad editor with resident-sample assignment and Track-local choke groups. Done: the Track page with authoritative MIDI routing, and a dedicated Voice Browser for WXV/SFZ with preflight and Track confirmation. Done: general keyboard Key Map with 32 stable slots, staged key/velocity/root edits, assignment/clear and WXV copies. Tag metadata/filtering and the larger voice architecture remain later work. The Pad Map piece does not depend on stage 3 and may go first.

   **A load-then-save through a build normalises a Voice to what that build understands.** The codec and engine now model the oscillator map, Env 1–3, LFOs, trim, transpose, poly mode and modulation fields listed above. Unknown future chunks still follow the container's skip rule; Additional destinations remain reserved until implemented.
5. **Voice architecture** (§3.1) — typed `Oscillator` wrapper, `FilterType`, Env 3, two per-voice LFOs (global LFO 2 retired), new mod destinations, `output`/`poly_mode` on the Voice, `VOICE_OP_SET_OSC/FILTER/ENV/LFO`, Voice page tabs. **DWT-measured** with the oscillator at `WAVEX_NUM_VOICE_INSTANCES` before the count is changed. Can be split per sub-item; each is host-testable in `VoiceManagerTest`.
6. **Bank** (§3.6) — `.wxb` reader/writer (nests the stage-4 Voice chunks), `MSG_BANK_OP/STATUS`, Bank page, Program Change recall, "save with samples".
7. ~~**Track model + MIDI routing**~~ (§2) — **done 2026-09-05**: `Track` struct (Voice + `midi_in`/`poly_limit`/`priority`/`program_change`) behind `Tracks::At()`, `NOTE_ADDR_TRACK` addressing with split `_track`/`_midi` senders on the frontend, Daisy-side fan-out in the note handler (main loop), `MSG_TRACK_OP` 0x63, and the ESP32 global channel filter removed. `midi_in` is the only field with behaviour; the other three are stored and on the wire for stages 8 and 6. The sequencer (Goal B) can now address Tracks with `NOTE_ADDR_TRACK`.
8. **Polyphony policy** (§5) — implemented through the explicit saved allocation
   policy and Mono held-key runtime; remaining physical checks are HV-019.
9. **FX** — reserved chunk only; no design here.

Stage 4's pad-map piece and stage 7 are independent of 3 and can be done in any order. Stage 6 needs 4. Stage 5 needs nothing but changes the `.wxv` chunks it writes, so it should not trail stage 4 by long. Nothing in the remaining sequencer work (`sequencer.md`) waits on any of this except that the sequencer addresses tracks with `NOTE_ADDR_TRACK` from stage 7 on.

---

## 9. Decisions

Recorded with the date each was taken. "Open" items need a yes/no before the stage that depends on them.

| # | Decision | Status |
|---|---|---|
| 1 | Names: Track / **Voice** / Voice (engine-only) / Pattern / Song / Bank / Sample Pool (§1). "Patch" (2026-09-02) withdrawn. | **2026-09-03** |
| 2 | Routing on the Daisy (§2.2) rather than the ESP32. | accepted by default |
| 3 | Trim on the Voice, fader on the Track (§3.1) — loading a Voice never moves the mixer. | accepted by default |
| 4 | Selected Track shown as a header chip on every page and changed from anywhere, plus a Track page for MIDI-in/poly/mixer (§2.4). The alternative — a Track page only, other pages following it silently — was rejected: the bench finding was precisely that the user could not tell which Track a page was acting on. | **2026-09-04** |
| 5 | Sample Pool capacity **1024**, indexed not scanned, records in SDRAM, **fail with reason instead of evicting** (§4). | **2026-09-04** |
| 6 | Measure before choosing the voice count (§5); `WAVEX_NUM_VOICE_INSTANCES` is the single constant, separate from the analog 8. | **2026-09-04** |
| 7 | Tempo on the Song, project-level default for pattern mode (§3.5). | accepted by default |
| 8 | One Instrument type, two editors (§3.2) — no separate Drum/Keygroup program types; `mode` picks Pad Map or Key Map; per-pad parameters are zone overrides. The alternative, two Instrument types with different files and pages as Akai does, was rejected: one type means a kit and a multisample are the same file, load the same way (the former idea of drum pads on one oscillator and a chromatic layer on another went with the second oscillator). | **2026-09-04** |
| 9 | Swing: Song default, Pattern override (§3.5). | accepted by default |
| 10 | Default pattern length 32 (§3.5). | accepted by default |
| 11 | Bank = 128 embedded Voices in one `.wxb`, index-resident, Program-Change addressable (§3.6). | **2026-09-04** |
| 12 | Replacing an occupied Track is always confirmed from the UI (§1.3, §6.2); Program Change replaces without a dialog. | **2026-09-04** (PC exception to confirm) |
| 13 | Tracks 1–16 on screen, eight per page (§2.4). | **2026-09-04** |
| 14 | Voice page → Voice page rename lands in stage 1. | **2026-09-04**, done |
| 15 | ~~Two oscillators per Voice; Osc 2 Sample-only for v1; Wavetable is a reserved `OscType`~~ — **superseded**: Stage 1 of [the Voice/Preset roadmap](../voice-preset-roadmap.md) reduced the Voice to one sample oscillator with no oscillator type (§3.1). | **2026-09-04** |
| 16 | Two per-voice LFOs owned by the Voice plus one engine-global LFO; global LFO 2 retired (§3.1). | **2026-09-04** |
| 17 | Env 1 hard-wired to amp; Env 2/3 routed through the matrix with shortcut knobs (§3.1). | **2026-09-04** |
| 18 | SVF as the v1 filter; `FilterType` reserves 8 values (§3.1). | **2026-09-04** |
| 19 | The voice architecture is designed now (§3.1, §3.3 chunks); implementation ordering of stages 4–8: **7 → 4 → 5 → 6 → 8**, reasons in §8. | **2026-09-04**; order **2026-09-05** |

---

## 10. Deliberately out of scope

Streamed (disk) zones; FX design; per-zone editors beyond the Pad Map and Key Map; multi-output routing beyond the `output` field (Stage B); song/project files (they reference Voices and the Bank by path and are `sequencer.md`'s). The wavetable renderer is deliberately deferred and unscheduled; only its `OscType` value, its mod destination and its chunk placement are established here.

### Keyboard editor verification — 2026-09-11

The Key Map exposes the existing single-oscillator, keyboard-mode Voice:
32 stable zone slots, inclusive key/velocity limits and root notes. Overlaps use
the existing ordered resolver and four-layer trigger cap. Edits preserve the
other zone fields; assignment resets region/loop markers when the sample changes.

Host tests cover wire round trips, stale revisions, the Track-local sample
retirement barrier, pool references, immutable prepared triggers and sparse WXV
round trips. Two-board HIL covers boundary velocities, staged Apply/Revert,
held-note continuity, WXV Browser recall, clearing a copied zone without changing
the original, and sequencer-grid velocity selection. Track binding now identifies
only an unnamed full-range single-zone Quick Voice as a bare sample; named,
sparse and split maps remain Voice bindings.

This adds foreground editing and snapshot publication, with no callback, DSP,
control-tick or voice-count change. No new DWT performance claim is made.
Physical panel integration and the complete Phase 2 gate remain open. Bank
follow-ups continue in Phase 2.5; save/load and Program Change are implemented
as described in [Bank persistence](bank-persistence.md).

### Assignment confirmation (as built, FA-004)

Sample Manager's explicit Assign and the legacy Voice Browser's load
picker use a UI-owned assignment policy: target Track and the complete displayed
binding, plus selected Pool ID for Sample Manager. Unknown/stale readback never
means empty. Empty or already-bound targets need no replacement prompt;
occupied targets require consent tied to that binding. Track/sample changes,
cancellation or lost freshness invalidate consent. Sample Browse Import has no
assignment intent and never enqueues a post-load bind. GETs refresh state;
mutations are never replayed automatically. Physical acceptance remains HV-034
and sample-only import is HV-046.
