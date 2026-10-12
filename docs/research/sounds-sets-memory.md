# How hardware samplers organize sounds, sets, and memory

Research for WaveX · 7 October 2026

> **Note (added on import):** this study read the older `main` copy of `architecture.md` (5-inch display, undefined persistence); the WaveX baseline it uses comes from the supplied brief. Its recommendations are reflected in [architecture §5.3](../architecture.md#numbered-pool-slots-bank-load-and-program-change-decided-2026-10-06) and roadmap Phase 2.5 item 7.

## Decision in brief

**Keep a project-owned Instrument Pool. Make a Bank an optional library/import/export collection, not another live owner of that same pool. Keep 128 instrument slots as a ceiling, without requiring 128 populated instruments or loading an entire library collection. Give MIDI Program Change a project-local 128-entry map to resident instruments.**

This combines the useful separation in MPC 2 and Elektron's library/project designs with Akai's independently numbered MIDI programs. The recommendation is an engineering synthesis, not a claim that any one instrument implements exactly this combination. A performance setup that recalls sound choices should be a separate object from WaveX's existing mixer-only Scenes. ([A5](https://www.platinumaudiolab.com/free_stuff/manuals/Akai/akai_s5000_s6000_manual.pdf), [A11](https://cdn.inmusicbrands.com/akai/ds/MPC%20Firmware/MPC%20X%2C%20MPC%20Live%2C%20MPC%20Live%20II%2C%20MPC%20One%2C%20MPC%20Touch%20-%20User%20Guide%20-%20v2.9.pdf), [E2](https://www.elektron.se/wp-content/uploads/2025/07/Digitakt-User-Manual_ENG_OS1.52A_250708.pdf), [E3](https://www.elektron.se/wp-content/uploads/2025/07/Digitakt-2-User-Manual_ENG_OS1.15A_250708.pdf), [M5](https://www.e-univercity.com/SynthGearDocs/ReOrg/E-Mu/Manuals/Emulator_EOS_Ultra/EOS%204.6%20-B.pdf))

## Scope, evidence, and reading conventions

The mandatory families are covered below. Closely related models share a note only where the source supports that grouping; important generation differences have separate notes. Optional families are omitted to concentrate on the mandatory comparison. This is a documentary comparison, not a hardware timing benchmark.

**P** means original manufacturer manual, supplement, specifications, or support article. A manufacturer manual hosted by an archive remains a primary document; the hosting site does not make it a review. **R** means a published review. **F** means a forum account, evidence of that person's experience rather than a verified general rule. **Inference** and **proposal** mark my interpretation. **Not found** means this research did not establish the requested fact; it does not mean the feature is absent. Source identifiers link directly to documents; the bibliography gives their type and relevant sections. Table claims use the same sources as their instrument notes.

Counts distinguish **instrument definitions**, **sample slots**, **parts/tracks**, and **polyphonic playback voices**. These are not interchangeable. A sound pool can contain parameters plus a sample reference; it does not necessarily contain another independent copy of the waveform. Legacy manuals use MB/Kbyte conventions that are reproduced as printed, not silently converted to MiB. Approximate workflow counts below are my counts of task-level actions reconstructed from documented procedures; they are not measured button presses, elapsed time, or counts for repeating every zone of a multisample.

WaveX baseline: the supplied brief is authoritative for this decision: 16 Tracks, 128 Patterns, 16 Songs, 8 mixer Scenes, up to 1,024 resident samples, up to 128 Instruments, and about 60 MiB for sample audio. I also read the repository's canonical architecture document. Its July 2026 description still specifies a 5-inch display and a different target voice configuration, and leaves persistence undefined. Those older details do not override this brief. Its rules against SD I/O/allocation in the audio callback remain relevant to any implementation proposed here. ([W1](https://github.com/pmorgantech/WaveX/blob/main/docs/architecture.md))

The supplied ESP32-P4 Technical Reference Manual is a pre-release v0.1 hardware reference. It documents MCU modules, not sampler file ownership or MIDI sound-set semantics; it provides no evidence for choosing a 32/64/128-instrument pool. No GPIO assignments are proposed in this report. ([W2](sandbox:/workspace/scratch/e20ba0dc35c7/project_sources/01-esp32-p4_technical_reference_manual_en_copy.pdf))

## 1. Comparison table

“Library unit” is deliberately qualified: some machines have bank files, others individual programs, preset banks, or entire projects. “Unknown” in this table means **not found** in the reviewed evidence. OOM means out of memory. A dash means not applicable to the documented architecture.

| Instrument | Hierarchy, short | Sounds per working set | Sounds per stored bank/library unit | What Program Change selects | Load-time residency rule | Out-of-memory behavior | Scenes/performances capture |
|---|---|---|---|---|---|---|---|
| Akai S900 ([A1](https://s900fx.com/resources/Akai-S900-Owners-Manual.pdf)) | Memory → Program → Keygroup → Sample | Exact program/sample ceilings not found; 750 Kbyte RAM | Programs, programs + samples, memory save; count not found | Programs; exact receive mapping not verified | Conventional samples in RAM | Exact load-failure rule not found | No separate performance object established |
| Akai S950 ([A2](https://www.firstpr.com.au/rwi/smem/akai-manuals-2006/S950Manual.pdf)) | Memory → Program → Keygroup → Sample | Up to 198 programs; 99 samples; 750K–2.25 Meg | Selected objects or entire saved memory | Resident program number; detailed collision behavior not found | Samples loaded to RAM | Exact partial/refuse rule not found | Program MIDI/keygroup configuration |
| Akai S1000, OS 2 ([A3](https://www.firstpr.com.au/rwi/smem/akai-manuals/S1000-V2.0-Manual.pdf)) | Volume → Programs → Keygroups → Samples | Exact object ceiling not found; 2–8 MB RAM in reviewed edition | Volume, or program + samples | Resident program; configured hard-disk volume loading also exists | Whole volume or selected program dependencies | Insufficient waveform memory; delete objects and retry | Older multitimbral/layer arrangement encoded in program numbers/channels |
| Akai S3000 ([A4](https://archive.org/stream/S3000XL_owners_manual/S3000XL_owners_manual_djvu.txt), [A5](https://www.platinumaudiolab.com/free_stuff/manuals/Akai/akai_s5000_s6000_manual.pdf)) | Volume → Programs → Keygroups → Samples | Exact ceiling/RAM configuration not established here | Volume or individual programs | Resident same-number program arrangement | RAM sample loading | Not found for original model | Legacy layers/multis via program numbers and MIDI channels |
| Akai S3000XL ([A4](https://archive.org/stream/S3000XL_owners_manual/S3000XL_owners_manual_djvu.txt)) | Volume → Multi parts → Programs → Keygroups → Samples | 16 Multi parts; program ceiling not found; 2–32 MB RAM | Volume, Multi, program + samples | Resident program/part sound | Selected dependency load or whole-volume load | Insufficient-memory load error documented | Multi: programs, channels, mix/routing |
| Akai S5000/S6000 ([A5](https://www.platinumaudiolab.com/free_stuff/manuals/Akai/akai_s5000_s6000_manual.pdf)) | Multis → Parts → Programs → Keygroups → Samples | 128 Multis; up to 128 parts/Multi; programs can exceed 128 | Folder, Multi + dependencies, individual program | Numbered resident program; resident Multi selection separately | RAM samples; explicitly designated virtual samples stream | Exact whole-load rollback rule not found; purge available | Multi sound choices and per-part mix/MIDI/routing |
| Akai Z4/Z8 ([A6](https://platinumaudiolab.com/free_stuff/manuals/Akai/akai_z4_z8_manual.pdf)) | Multis → Parts → Drum/Keygroup programs → Zones → Samples | 128-part multitimbrality; program ceiling not found; 16–512 MB | Multi, program, folder; no verified fixed bank size | Resident numbered program; Multi via configured PC/Bank Change | Selected samples/dependencies loaded to RAM | Exact failure policy not found; purge/defragment available | Multi programs, part level/pan/output/MIDI |
| MPC60 original vs OS 3.1 ([A7](https://archive.org/stream/synthmanual_MPC60_V3.1_owners_manual/MPC60_V3.1_owners_manual_djvu.txt), [A8](https://www.mpcstuff.com/content/MPC%5FManuals/MPC3000%5Fmanual.pdf)) | Original SET; OS 3: Programs → pad assignments → Sounds | Original 34 sounds; OS 3: 8 programs sharing 128 sounds | Original SET; OS 3 PGM + separate sound files | Resident program in OS 3; original receive rule not found | RAM; replacing original SET requires loading | Not found | Program pad assignment/parameters; sequences/songs separate |
| MPC3000 ([A8](https://www.mpcstuff.com/content/MPC%5FManuals/MPC3000%5Fmanual.pdf)) | Programs → 64 pad assignments → shared Sounds | 24 programs; 128 sounds; 2–16 MB | Individual PGM + sounds; ALL sequencer data separately | Resident drum program; only one active program | RAM; program dependencies loaded | Exact failure/partial rule not found | Program kit configuration; sequencer song structure |
| MPC2000XL ([A9](https://www.mpcstuff.com/content/MPC%5FManuals/MPC2000XL%5Fmanual.pdf)) | Sequences/tracks → Programs → pad/note assignments → Sounds | 24 programs, up to 4 simultaneous; 256 sounds; 2–32 MB | PGM + sounds, ALL sequences/songs | Resident program; sequence selection configurable | RAM sample pool | Exact load rollback not found; purge unused sounds | Mixer/program assignments, sequence/song data |
| MPC4000 ([A10](https://www.mpcstuff.com/content/MPC_Manuals/MPC4000_manual.pdf)) | Sequencer → Multi/Parts → Drum/Keygroup programs → Zones → Samples | Multiple programs/Multis; exact ceilings not found | ALL sequence file, Multi, program + samples | Numbered resident part program | RAM-loaded sample dependencies | Exact OOM policy not found; memory defragment documented | Multi part sound/mix/MIDI configuration |
| MPC Live/One/X, MPC 2.x ([A11](https://cdn.inmusicbrands.com/akai/ds/MPC%20Firmware/MPC%20X%2C%20MPC%20Live%2C%20MPC%20Live%20II%2C%20MPC%20One%2C%20MPC%20Touch%20-%20User%20Guide%20-%20v2.9.pdf), [A12](https://support.akaipro.com/en/support/solutions/articles/69000858922-akai-pro-mpc-series-how-to-set-up-the-mpc-to-receive-program-changes), [A13](https://support.akaipro.com/en/support/solutions/articles/69000866055-akai-pro-mpc-series-low-memory)) | Project → Sequences/Tracks → shared Programs → Samples | 128 programs; 128 MIDI tracks/sequence; RAM model-specific | Project; individual XPM program + samples | Configurable program, sequence, or track target | Project/sample pool in RAM in reviewed 2.x workflow | Low-memory limits; purge unused samples | Program/pad mix, sequence/song; no equivalent mixer-only Scene established |
| Same hardware, MPC 3.x ([A12](https://support.akaipro.com/en/support/solutions/articles/69000858922-akai-pro-mpc-series-how-to-set-up-the-mpc-to-receive-program-changes), [A14](https://support.akaipro.com/en/support/solutions/articles/69000873048-mpc-series-loading-mpc2-projects-in-mpc3), [A15](https://support.inmusicstore.com/en/support/solutions/articles/69000878402-akai-pro-mpc-series-saving-loading-drum-and-keygroups-in-mpc-desktop-standalone)) | Project → Track containers → Drum/Keygroup sound data → Samples | Track-based; exact version-specific ceiling not found here | Project; standalone XPM; desktop XTD/XTY + TrackData | Track or Sequence target; no Program target in MPC 3 | Disk streaming added; do not inherit 2.x all-RAM rule | Exact streaming-enabled OOM transaction rule not found | Track sound/mix/automation and arranger |
| Roland S-50, OS 2 ([R1](https://cdn.roland.com/assets/media/pdf/S-50_OM.pdf)) | Memory → Patch → Tones (wave + parameters) | 8 patches; 32 tones; 4-patch Multi Patch Play | Sound disk; individual object options not fully verified | Patch; detailed mapping not verified | Tones/waves loaded to RAM | Not found | Multi Patch Play: patches and receive channels |
| Roland S-550 ([R2](https://cdn.roland.com/assets/media/pdf/S330_550Basics.pdf)) | Performance disk/memory → Patches → Tones | 32 patches; 64 tones; 8 parts | Performance disk | Resident patch; detailed Bank Select not found | RAM; waveform banks constrain arrangement | Exact failure rule not found | Performance part/patch configuration |
| Roland S-760 ([R3](https://www.sgroup.ca/archive/docs/S760_Supplemental_Manual.pdf)) | Volume → Performances/Parts → Patches → Partials → Samples | 64 performances; 128 patches; 32 parts/performance | Volume; selected Performance/Patch dependencies | Resident sound/performance; detailed receive mapping not found | One memory Volume; selected dependency loading | Exact refusal/partial policy not found | Patch choice, channel, output/pan, performance settings |
| Roland S-770 ([R4b](https://www.muzines.co.uk/articles/roland-s770/388)) | Volume → Performance → Patch → Partial → Sample | 64 performances, 32 parts described by review; patch ceiling not verified | Volume or selected objects | Exact mapping not found | Conventional RAM sampling; 2–16 MB in launch review | Not found | Performance combinations and part configuration |
| Roland MC-505 ([R5](https://www.polynominal.com/roland-mc505/Roland-mc505-manual.pdf)) | Pattern/Parts → Patch or Rhythm Set → ROM waves | 7 melodic + rhythm Main parts; auxiliary RPS distinct | 256 User patches; 20 User kits; card/preset counts separate | Resident patch/rhythm bank | ROM waveforms; not a user audio sampler | Sample-RAM OOM not applicable | Pattern part choices and mixer/sequencer settings |
| Roland MC-909 ([R6](https://cdn.roland.com/assets/media/pdf/MC-909_OM.pdf)) | Pattern/Parts → Patch/Rhythm Set → ROM/user samples | 16 Main parts; sample RAM 16–272 MB | User/card patches, rhythm sets, sample collections | Patch/rhythm banks and part sound | Selected sample loading or Load All | Load All: User first, then lowest-numbered Card samples that fit | Pattern part sound/mix/sequencer |
| Roland MV-8000 ([R7](http://cdn.roland.com/assets/media/pdf/MVWS02.pdf)) | Project → Songs → 16 Parts/Patches → Partials → Samples; project patch library | 16 playable patches/song; project library separate | Individual patches/project library/project | Exact mapping not found | Project RAM; patch import loads samples | Insufficient room possible; exact rollback not found | Song instrument part setup |
| Roland MV-8800 ([R8](http://cdn.roland.com/assets/media/pdf/MV8800WS08.pdf)) | Project → Songs/Parts/Patches + audio phrases → Samples | 16 instrument parts; RAM 128–512 MB | Project and patches | Exact mapping not found | Project retains loaded/unused samples until removed | Optimize reclaims unused data, including unplayed notes | Song instrument/audio configuration |
| Roland SP-404MKII, v4/v5 ([R9b](https://static.roland.com/assets/media/pdf/SP-404MK2_v5_reference_eng03_W.pdf)) | Project → 10 sample banks + 10 pattern banks → 16 pads/slots | 160 sample positions/project; 16 internal projects | Project/bank/sample export | Pattern 1–16; channel identifies pattern bank in chart | Internal sample storage; physical RAM policy not documented here | Exact storage-full import policy not found | Pattern chains/DJ workflow; no multisample performance layer |
| Roland MC-707 ([R10a](https://static.roland.com/assets/media/pdf/MC-707_Reference_eng02_W.pdf)) | Project → 8 Tracks × 16 Clips → Tone/Drum kit/Looper → Samples | Up to 128 clips; sound can belong to track or clip | Project; clips/sounds imported from other projects/files | Clip on track channel; Scene on control channel | User/looper data imported into project memory | Import/copy refused on memory shortage; Looper Optimize | Clip selections; later update extends Scene system |
| Roland MC-101 ([R11a](https://static.roland.com/assets/media/pdf/MC-101_Reference_eng01_W.pdf)) | Project → 4 Tracks × 16 Clips → Tone/Drum kit/Looper | Up to 64 clips; track/clip sound source | Projects; clip/sound imports | Clip on track channel; Scene on control channel | Project samples imported; no Static-style stream rule established | Exact user-sample OOM rule not found | Later Scene system selects combinations of clips |
| Roland JV-1080 ([R12](https://static.roland.com/assets/media/pdf/Jv1080sq.pdf)) | Performance/16 Parts → Patch or Rhythm Set → ROM waves | 16 Performance parts | Resident patch/rhythm/performance banks | Patch/rhythm; Performance on control channel | ROM/expansion ROM waves; patch parameters resident | Sample RAM not applicable | Sound assignments, MIDI, mix/key ranges |
| Roland XV-5080 hardware ([R13](https://static.roland.com/assets/media/pdf/XV-5080_OM.pdf)) | Performance/32 Parts → Patch/Rhythm Set → Tones/Waves | 32 parts; User 128 patches, 4 rhythm sets, 64 performances | Resident user/card/preset groups; sample library separately | CC0/CC32 + PC select resident patch/rhythm/performance group | ROM; optional SIMM-loaded sample playback | Exact whole-library OOM behavior not found | Part sound selection, MIDI/mix/routing |
| Roland FANTOM 6/7/8, 2019 generation ([R14](https://static.roland.com/assets/media/pdf/FANTOM-6_7_8_eng02_W.pdf)) | Scene → 16 Zones/Tones + sequence/groups/song | 16 zone sounds/Scene | Scenes and tones; precise bank capacity not asserted here | Tone/Scene MIDI mapping requires relevant implementation edition | ROM and generation-specific sampling facilities | Not found in reviewed Quick Start | Tones, mix/FX, zone settings and sequence data |
| Octatrack MKI, OS 1.40A ([E1](https://www.elektron.se/wp-content/uploads/2024/09/Octatrack-User-Manual_ENG-OS1.40A_220204.pdf)) | Set/audio pool → Project → 16 Banks → Patterns linked to Parts → Machines/sample slots | 128 Flex + 128 Static slots; 4 Parts/Bank; 16 Scenes/Part | Set audio pool/files; projects, not 128-sound library banks | Patterns; 256-pattern Bank Select details not verified here | Flex RAM; Static CompactFlash streaming | Flex RAM limit; exact partial project-load policy not found | Parts: sound/machine/FX; Scenes: parameter locks for crossfader |
| Digitakt, OS 1.52A ([E2](https://www.elektron.se/wp-content/uploads/2025/07/Digitakt-User-Manual_ENG_OS1.52A_250708.pdf)) | Project → Patterns/track Sounds; 128-Sound pool → sample slots | 128 Sounds; **127 sample slots**, 64 MB sample RAM | +Drive: 2,048 Sounds, 256/bank | Patterns 1–128 | Project samples in RAM | Exact partial-load policy not found; unused selection/unload | Pattern embeds track sounds/settings; no Octatrack Parts |
| Digitakt II, OS 1.15A ([E3](https://www.elektron.se/wp-content/uploads/2025/07/Digitakt-2-User-Manual_ENG_OS1.15A_250708.pdf)) | Project → Patterns/Kits/16 Tracks; preset pool → Samples | 128 presets; **1,016 sample slots**, 400 MB | +Drive: 2,048 presets, 256/bank; Kits separate | Patterns 1–128 | Imported project sample pool in RAM | Exact rollback not found; pool/sample management | Kit: 16 presets; imported Kit becomes pattern copy |
| Analog Rytm MKII, OS 1.72 ([E4](https://elektron.se/wp-content/uploads/2025/01/Analog-Rytm-MKII-User-Manual_ENG_OS1.72_250130.pdf)) | Project → Patterns linked to Kits → 12 Sounds + FX → Samples | 128 kits; 128-Sound pool; 127 sample slots | +Drive: 4,096 Sounds, 256/bank | Patterns, indirectly recalling linked Kit | Project sample slots in RAM | Purge exists; exact OOM transaction policy not found | Kit, Scenes and Performance macros |
| Analog Four MKII ([E5](https://www.elektron.se/wp-content/uploads/2024/09/Analog-Four-MKII-Quick-Guide_ENG_211028.pdf)) | Project → Patterns linked to Kits → 4 synth Sounds + FX/CV | 128 kits; 128-Sound pool | +Drive: 4,096 Sounds | Patterns/linked resident Kit | Synth parameters; no user sample RAM | Sample OOM not applicable | Kit sound/FX/CV state; Performance macros |
| Syntakt, OS 1.30 ([E6](https://elektron.se/wp-content/uploads/2024/10/Syntakt-User-Manual_ENG_OS1.30_241016.pdf)) | Project → Patterns → 12 track Sounds + FX; Sound pool | 128-Sound pool; 12 audio/MIDI tracks | +Drive: 2,048 Sounds, 256/bank | Patterns 1–128 | Synth parameters; no sample loading | Sample OOM not applicable | Pattern sound state; FX track and modifier workflow |
| Emulator II/II+ ([M1](https://synthark.org/resource/emu/EmulatorII+_OwnersManual.pdf)) | Bank → Presets → Voices (sample + processing) | 99 presets; 99 Voices in reviewed manual | Bank/disk; selected Voice/Preset operations | Preset; Bank Select not established | Bank sample data in RAM | Not found | Preset key assignments, processing, MIDI configuration |
| Emulator III ([M2](https://synthmania.com/wp-content/uploads/2020/06/EmulatorIII_User_Guide.pdf)) | Bank → Presets → Zones/Samples | 100 presets; 4/8 MB configurations in manual | Bank or individual preset dependencies | Resident preset; MIDI Load Bank separately | Bank or selected preset sample data in RAM | Exact partial-load rule not found | Preset zones/MIDI and Bank sequence data |
| Emax ([M3](https://vintagesynth.com/sites/default/files/2017-05/EmaxManual.pdf)) | Bank → Presets → Voices → shared Samples | 100 presets; exact RAM capacity not established here | Bank/disk; individual Preset + samples | Resident preset; exact Bank Select not found | Bank replace or selective Preset dependency loading | Exact policy not found | Preset key/MIDI/arpeggiator; Bank sequences |
| Emax II ([M4](https://usersmanualguide.com/emu/musical-instrument/emax-ii/user-manual/1c3ds)) | Bank → Presets → Voices/Samples | Exact ceilings not found in usable primary text | Bank; individual preset operations | Exact receive/load mapping not found | Bank/sample RAM architecture documented; exact selective-load semantics unverified | Not found | Multitimbral Bank workflow; detailed setup ownership unverified |
| E-IV/EOS 4.6: E4XT/E5000/E6400 ([M5](https://www.e-univercity.com/SynthGearDocs/ReOrg/E-Mu/Manuals/Emulator_EOS_Ultra/EOS%204.6%20-B.pdf)) | Bank → Presets → Voices → Samples; Multisetups reference Presets | 1,000 presets; 1,000 samples; 100 RAM Multisetups | Bank; preset dependencies; exported Multisetup bank | CC0/CC32 + PC: resident preset; Magic Preset: disk Bank load | Bank/preset RAM loading; SoundSprint background audition loading | SoundSprint reports Memory Full; general load rollback not found | Per-channel presets/mix/controllers + sequence/tempo/RFX pointers |
| ESI-4000 ([M6](https://www.deepsonic.ch/deep/docs_manuals/e-mu_esi4000_manual.pdf)) | Bank → 256 Presets → Zones → shared Samples | 256 presets; 16 MIDI parts; up to 128 MB | Bank; preset/sample imports | PC lower 128; Bank Select upper half; Magic Preset loads disk Bank | Conventional RAM loading | Exact policy not found | MIDI Mix: sound/volume/pan per channel |
| Morpheus; Proteus distinction ([M7](https://www.deepsonic.ch/deep/docs_manuals/e-mu_morpheus_manual.pdf)) | Midimap → channel Presets/Hyperpresets → ROM instruments | Morpheus: 16 MIDI channels; preset groups resident | Morpheus RAM/ROM/card groups; original Proteus differs | Resident preset via banks or remap | ROM audio; no sampled Bank disk load | Sample RAM not applicable | Midimap sound/mix/MIDI enables/effects; Hyperpreset layers |

## 2. Per-instrument notes

### Akai S900

**P — hierarchy and memory.** The manual's Definitions and Edit Program sections distinguish samples, keygroups and programs. A keygroup supplies the keyboard assignment and playback processing for sample material; percussion can be mapped as a program rather than requiring a separately defined drum-kit file class. Specifications give 750 Kbyte internal memory. A reliable maximum program/sample count was not found in the usable extraction, so the S950's larger counts are not transferred here. ([A1](https://s900fx.com/resources/Akai-S900-Owners-Manual.pdf): Definitions; Edit Program; Specifications)

**P — loading and reuse.** Disk operations distinguish saving a program, saving program-and-samples, and saving memory contents. Thus a program definition and its audio dependencies are separable, while playback requires loaded audio. Editing the working copy is distinct from saving to disk; the manual repeatedly stresses saving volatile memory. Exact bank-load failure, automatic purge, Bank Select and MIDI collision behavior were not established. ([A1](https://s900fx.com/resources/Akai-S900-Owners-Manual.pdf): Disk functions; Importance of saving)

**Workflow reconstruction:** record/load → trim/loop → create program/keygroups → assign note ranges → save program and samples, about five task actions. Repeat assignment for drum notes or multisample ranges. For a gig, save/load the complete intended memory collection rather than assume program selection will fetch missing audio. This last suggestion is an inference from the load/save architecture. Specific model-level forum praise or complaints were not verified. ([A1](https://s900fx.com/resources/Akai-S900-Owners-Manual.pdf))

### Akai S950

**P — capacity correction.** The S950 overview explicitly allows **99 samples and as many as 198 programs**, with 750K base memory expandable to 2.25 Meg. This is a useful counterexample to the idea that a sampler must hold exactly 128 sounds because MIDI Program Change has 128 values. Programs still organize sample keygroups; capacity depends on sample length as well as object count. ([A2](https://www.firstpr.com.au/rwi/smem/akai-manuals-2006/S950Manual.pdf): “S950 — An overview”)

**P — working set.** Samples and programs are loaded/created in memory and saved through Disk mode. A playable drum layout is a program with suitable keygroup/note assignments. Several programs can use existing sample material; edits to the sample are therefore different from edits to an individual program's playback parameters. The precise receive-number mapping for all 198 program definitions, whether duplicate numbers layer or collide in each mode, and a guaranteed all-or-nothing memory-full loading rule were not found. ([A2](https://www.firstpr.com.au/rwi/smem/akai-manuals-2006/S950Manual.pdf): Edit Program; Disk; MIDI)

**Workflow reconstruction:** sample → Edit Sample → program/keygroups → note/velocity assignment → Disk save, approximately five stages, with per-zone repetition. A gig collection must fit the installed RAM before performance; resident program selection and loading a new disk collection are different operations. No trustworthy timing measurement or specific S950 user-experience complaint was found in the reviewed primary sources. ([A2](https://www.firstpr.com.au/rwi/smem/akai-manuals-2006/S950Manual.pdf))

### Akai S1000, software version 2.0

**P — hierarchy.** A Volume collects programs, samples and drum settings. Programs contain keygroups that reference sample material and specify mapping/processing. The reviewed edition describes 2 MB base RAM, expansion to 8 MB, one Volume in memory, and up to 128 hard-disk Volumes. That last number is a disk-collection count, not 128 resident instruments. ([A3](https://www.firstpr.com.au/rwi/smem/akai-manuals/S1000-V2.0-Manual.pdf): Introduction/Terminology; Disk operations)

**P — residency and MIDI.** Loading a program with its samples brings all associated samples into memory. A same-name sample already in memory is overwritten by this operation. Insufficient waveform memory produces an error and requires deleting existing material. The manual also permits hard-disk Volume loading in response to MIDI Program Change: the disk-loading exception must not be described as an instant patch switch. Ordinary program selection acts on loaded programs. ([A3](https://www.firstpr.com.au/rwi/smem/akai-manuals/S1000-V2.0-Manual.pdf): Select Prog; Loading from disk; hard-disk Volume load)

**P — shared sound versus setup.** Older multitimbral/layer arrangements use program numbering and MIDI-channel settings rather than the later explicit Multi container; Akai describes this legacy behavior in its S5000/S6000 conversion documentation. ([A5](https://www.platinumaudiolab.com/free_stuff/manuals/Akai/akai_s5000_s6000_manual.pdf): Convert Old Multi)

**Workflow reconstruction:** acquire sample → trim/loop → Edit Prog/keygroups → set key/velocity spans → save program+samples or Volume, about five actions. Drum and pitched maps use the same program architecture. Exact program/sample object ceilings and automatic purge were not established here. ([A3](https://www.firstpr.com.au/rwi/smem/akai-manuals/S1000-V2.0-Manual.pdf))

### Akai S3000 versus S3000XL

**P — generation difference.** Akai explicitly identifies the S1000/S1100/S3000 arrangement as several programs sharing a program number, with different channels for multitimbrality or the same channel for layers. It says the explicit Multi concept arrived with S2000/S3000XL/S3200XL. Therefore “S3000 has the S3000XL's 16-part Multi object” is not a safe summary. Exact original-S3000 RAM and object ceilings were not verified in this pass. ([A5](https://www.platinumaudiolab.com/free_stuff/manuals/Akai/akai_s5000_s6000_manual.pdf): Convert Old Multi)

**P — XL structure.** The S3000XL manual gives Single and Multi modes, up to 16 programs together in a Multi, 2 MB standard RAM expandable to 32 MB, and optional Flash ROM separate from ordinary RAM. Programs/keygroups/sample references remain the instrument layer. Drum mapping is constructed using keygroups rather than a new kit-file class. ([A4](https://archive.org/stream/S3000XL_owners_manual/S3000XL_owners_manual_djvu.txt): Features; Operating Modes; How the S3000XL works)

**P — loading.** Selected program-plus-samples loading differs from clearing memory and loading an entire Volume. Insufficient memory is reported; this research does not establish transactional rollback after every interrupted bulk load. Samples can be shared by program references, while Multi part settings provide arrangement-level control. ([A4](https://archive.org/stream/S3000XL_owners_manual/S3000XL_owners_manual_djvu.txt): Single Mode loading; Load Mode; Multi Mode)

**Workflow reconstruction:** sample/edit → program keygroups → Multi assignments → Save dependencies/Volume → Load before gig, roughly five stages. The Multi makes the playable arrangement explicit, which is the relevant precedent for WaveX. ([A4](https://archive.org/stream/S3000XL_owners_manual/S3000XL_owners_manual_djvu.txt))

### Akai S5000/S6000

**P — shared programs, independent parts.** Programs consist of keygroups referencing samples; Multis reference programs through parts. Up to 128 Multis can reside in memory, with up to 128 parts in a Multi. Different Multis can share programs. Part level, pan, output and MIDI settings are independently editable. The manual specifically says programs loaded in memory can exceed 128. ([A5](https://www.platinumaudiolab.com/free_stuff/manuals/Akai/akai_s5000_s6000_manual.pdf): Structure/Terminology; Multi; Renumber)

**P — crucial save/purge rule.** Purge removes programs and samples unused by any resident Multi. Saving only a Multi and its dependencies omits alternative programs intended solely for later MIDI selection; Akai lists this as a known Program Change problem. Thus “unused by current setup” is not equivalent to “unneeded at the gig.” ([A5](https://www.platinumaudiolab.com/free_stuff/manuals/Akai/akai_s5000_s6000_manual.pdf): Program List/Purge; Known problems with MIDI Program Change)

**P/R — residency.** Ordinary samples use RAM; virtual samples use a RAM start segment and disk playback. The contemporary review describes restrictions on looping/polyphonic use and praises direct-from-disk auditioning; those restrictions should not be generalized to modern unrestricted streaming. Program Change switches numbered resident sounds; Multi remote selection is separately configurable. Exact bulk-load OOM rollback was not found. ([A5](https://www.platinumaudiolab.com/free_stuff/manuals/Akai/akai_s5000_s6000_manual.pdf): Load; Selecting Multis remotely; Virtual Samples; [A16](https://www.soundonsound.com/reviews/akai-s6000-s5000))

**Workflow reconstruction:** load/sample → keygroup program → assign to Multi parts → number live alternatives → save folder/complete dependencies, roughly five stages. Drum kits are keygroup arrangements, not a distinct basic program type. ([A5](https://www.platinumaudiolab.com/free_stuff/manuals/Akai/akai_s5000_s6000_manual.pdf))

### Akai Z4/Z8

**P — structure.** Z4/Z8 use Samples, Programs and Multis. Programs have distinct Drum and Keygroup types, with conversion between them. Multis assign programs to parts with separate level, pan, output and MIDI controls. The manual advertises 128-part multitimbrality and 16 MB sample memory expandable to 512 MB; neither establishes the maximum number of program definitions in memory. ([A6](https://platinumaudiolab.com/free_stuff/manuals/Akai/akai_z4_z8_manual.pdf): Sound construction; Program Mode; Multi Mode; Specifications)

**P — live selection and maintenance.** Only resident Multis can be selected; disk Multis must be loaded first. Multi selection can use Program Change or Bank Change according to configuration. Programs have explicit 1–128 or Off Program Change numbers. Purge distinguishes unused samples from programs not assigned to Multis, and memory defragmentation is a separate operation. Exact OOM rollback and universal streaming behavior were not established. ([A6](https://platinumaudiolab.com/free_stuff/manuals/Akai/akai_z4_z8_manual.pdf): Selecting/Creating Multis; Program number; Purge; Utility memory)

**R — practical loading cost.** Sound On Sound reported a large factory piano folder taking just over seven minutes to load; that is the review's folder/system measurement, not a universal Z8 load time. It illustrates why resident sound switching is not interchangeable with library browsing. ([A17](https://www.soundonsound.com/reviews/akai-z8))

**Workflow reconstruction:** import samples → choose Drum/Keygroup type → assign zones → assign program to Multi → save program/Multi dependencies, about five stages. A stored file does not change merely because its loaded copy is edited. ([A6](https://platinumaudiolab.com/free_stuff/manuals/Akai/akai_z4_z8_manual.pdf))

### MPC60: original system versus version 3.1

**P — major OS change.** The version 3.1 manual describes the earlier system's 34-sound capacity and SET files, then replaces that workflow with eight resident programs drawing from a common pool of 128 sounds. Program changes can therefore alter assignments without loading a replacement SET. A version 3 program contains 64 assignments and sound parameters; its PGM file contains configuration while sounds are separate files. ([A7](https://archive.org/stream/synthmanual_MPC60_V3.1_owners_manual/MPC60_V3.1_owners_manual_djvu.txt): What's new; Programs; Disk operations)

**P — library and sharing.** Multiple PGM files on a disk can reuse sound files, avoiding the redundant audio in separate SET saves. At runtime, program-specific assignments/parameters are distinct from the common sound recordings. This is a particularly direct historical precedent for separate WaveX instrument definitions and sample assets. Exact RAM size for each MPC60 expansion, receive Bank Select behavior and load-failure rollback were not established from the reviewed text. ([A7](https://archive.org/stream/synthmanual_MPC60_V3.1_owners_manual/MPC60_V3.1_owners_manual_djvu.txt); [A8](https://www.mpcstuff.com/content/MPC%5FManuals/MPC3000%5Fmanual.pdf): MPC60 comparison)

**Workflow reconstruction:** record a sound → trim/edit → assign within program → save PGM and sounds → separately preserve sequences/songs, about five stages on OS 3. A kit is the program's pad map; a rack-sampler-style keygroup/multisample type was not established. Preparing resident programs before the gig avoids the earlier need to load another SET simply to change pad assignments. Specific praise here is the manufacturer's documented benefit, not an independent user survey. ([A7](https://archive.org/stream/synthmanual_MPC60_V3.1_owners_manual/MPC60_V3.1_owners_manual_djvu.txt))

### MPC3000

**P — capacities and identity.** The MPC3000 holds 24 programs, each with 64 assignments, sharing at most 128 sounds. RAM is 2 MB standard, expandable to 16 MB in the reviewed manual. Only one program is active at once. A “program” is effectively a drum set, not one of the 128 individual samples, and changing it replaces the pad assignments and their playback parameters immediately. ([A8](https://www.mpcstuff.com/content/MPC%5FManuals/MPC3000%5Fmanual.pdf): Features; New Programs system; Definitions)

**P — dependency saving.** PGM saves configuration separately from sound files, allowing several programs to refer to the same stored sounds. ALL files concern sequences/songs rather than a modern single self-contained Project definition. Sample waveform edits have different consequences from changing one program's assignment/processing. A specific automatic purge command, detailed Bank Select behavior and guaranteed memory-full partial-load policy were not verified here. ([A8](https://www.mpcstuff.com/content/MPC%5FManuals/MPC3000%5Fmanual.pdf): Programs/Sounds; Disk operations)

**Workflow reconstruction:** sample/import → edit recording → select/create program → assign notes/pads and parameters → save PGM+sounds and sequencer data, about five stages. A chromatic map may be built from note assignments, but this does not make the MPC3000 a documented Drum/Keygroup dual-type engine like the MPC4000. For a gig, the 24 programs are resident kit alternatives and their common sample pool must fit RAM. The “instant” assignment switch is explicitly claimed by the manual; no disk-load latency is implied. ([A8](https://www.mpcstuff.com/content/MPC%5FManuals/MPC3000%5Fmanual.pdf))

### MPC2000XL

**P — working set.** The manual specifies 24 programs, up to four played simultaneously, 256 resident sounds, and 99 sequences with 64 tracks each. The sample RAM starts at 2 MB and can reach 32 MB. Programs assign sounds to notes/pads; Auto Chromatic Assignment spreads a sample over notes, but this is not a separate keygroup-instrument type. ([A9](https://www.mpcstuff.com/content/MPC%5FManuals/MPC2000XL%5Fmanual.pdf): Features; Creating and Editing Programs; Sampling)

**P — MIDI and purge.** MIDI can change resident programs. A separate setting allows incoming Program Change to select sequences. Purge deletes sounds not used by **any program in memory**, not simply sounds missing from the current sequence. The manual's Purge window reports how many are unused before confirmation. That scope protects alternative resident kits better than scanning only the playing arrangement. ([A9](https://www.mpcstuff.com/content/MPC%5FManuals/MPC2000XL%5Fmanual.pdf): Setting MIDI parameters; Deleting unused sounds, printed p.119)

**P — media limitation.** A sound larger than a single floppy's capacity cannot be split across multiple floppies by this model; external SCSI storage is needed. This is a storage constraint distinct from sample RAM capacity. Exact load OOM rollback and Bank Select were not verified. ([A9](https://www.mpcstuff.com/content/MPC%5FManuals/MPC2000XL%5Fmanual.pdf): Sampling caution)

**Workflow reconstruction:** load/record → trim → program sound assignment → mix/note parameters → save PGM/sounds and sequences, about five stages. The purge workflow is two confirmations after reaching its program page. ([A9](https://www.mpcstuff.com/content/MPC%5FManuals/MPC2000XL%5Fmanual.pdf))

### MPC4000

**P — a different sound engine.** MPC4000 documentation distinguishes Drum programs from Keygroup programs, with up to four zones in a keygroup. A Multi supplies performance settings and parts that reference programs; the sequencer routes events to the sampler setup rather than making every sequence track its own independent sampled instrument. ([A10](https://www.mpcstuff.com/content/MPC_Manuals/MPC4000_manual.pdf): Sound construction; Creating and Editing Programs; Multi Mode)

**P — selection and storage.** Programs can receive assigned Program Change numbers; Multi Mode documents switching the programs used by parts. Saving/loading programs and their samples is separate from the ALL sequence/song file. The reference manual documents free-memory checking and defragmentation, which addresses fragmentation rather than deciding which musical objects are unused. Exact maximum program/Multis/sample-slot counts, installed RAM variants and a transactional bulk-load OOM rule were not established from the sections reviewed, and are not borrowed from Z4/Z8. ([A10](https://www.mpcstuff.com/content/MPC_Manuals/MPC4000_manual.pdf): Program Mode/Program Change; Multi Mode; Memory; Save/Load)

**Workflow reconstruction:** acquire samples → create Drum or Keygroup program → assign zones/root notes/key ranges → place program in Multi part → save sampler dependencies plus sequence data, about five stages. Two parts can reference an existing resident program while keeping part settings separate; changing a referenced program is consequently a shared edit, an ownership inference from the references. A kit is a distinct program type. Model-specific usability complaints were not verified. ([A10](https://www.mpcstuff.com/content/MPC_Manuals/MPC4000_manual.pdf))

### MPC Live/One/X using MPC 2.x

**P — close precedent for WaveX.** A Project owns programs, samples and sequencer data. Programs are independent of tracks and sequences, so several tracks can use the same program. The version 2.9 manual explicitly gives 128 programs per Project and 128 MIDI tracks per sequence; standalone audio-track limits differ from desktop software. Drum, Keygroup, Plugin, MIDI, Clip and CV are separate types. ([A11](https://cdn.inmusicbrands.com/akai/ds/MPC%20Firmware/MPC%20X%2C%20MPC%20Live%2C%20MPC%20Live%20II%2C%20MPC%20One%2C%20MPC%20Touch%20-%20User%20Guide%20-%20v2.9.pdf): Concepts; Programs)

**P — resident pool/library.** Browser loads samples into the Project sample pool and programs bring their assigned audio. Project load is distinct from selecting a loaded program; saving a program makes a reusable XPM with sample dependencies. Akai documents fixed hardware RAM, including 2 GB on the original Live/One/X generation, shared with operating/plugin needs rather than entirely available for samples. Purge removes unused samples, while RAM shortage constrains imports. ([A11](https://cdn.inmusicbrands.com/akai/ds/MPC%20Firmware/MPC%20X%2C%20MPC%20Live%2C%20MPC%20Live%20II%2C%20MPC%20One%2C%20MPC%20Touch%20-%20User%20Guide%20-%20v2.9.pdf): Browser; Save; [A12](https://support.akaipro.com/en/support/solutions/articles/69000858922-akai-pro-mpc-series-how-to-set-up-the-mpc-to-receive-program-changes); [A13](https://support.akaipro.com/en/support/solutions/articles/69000866055-akai-pro-mpc-series-low-memory))

**P — MIDI.** Akai's receive-Program-Change support article exposes Program, Sequence and Track target options; the chosen setting matters more than the MIDI message name alone. ([A12](https://support.akaipro.com/en/support/solutions/articles/69000858922-akai-pro-mpc-series-how-to-set-up-the-mpc-to-receive-program-changes))

**Workflow reconstruction:** choose track/program type → browse/load → assign sample/layers → edit keygroup or pad settings → Save Project or Save Program, around five stages. Sharing a program shares program edits; individual tracks retain sequencing/routing identity. The subsequent MPC 3 migration article confirms that this shared-program use is real, not merely theoretical. ([A11](https://cdn.inmusicbrands.com/akai/ds/MPC%20Firmware/MPC%20X%2C%20MPC%20Live%2C%20MPC%20Live%20II%2C%20MPC%20One%2C%20MPC%20Touch%20-%20User%20Guide%20-%20v2.9.pdf), [A14](https://support.akaipro.com/en/support/solutions/articles/69000873048-mpc-series-loading-mpc2-projects-in-mpc3))

### MPC 3.x on Live/One/X, and desktop format differences

**P — ownership changed.** MPC 3 unifies tracks and programs into a track container. When importing an MPC 2 Project with several tracks sharing one program, it creates a primary sound track and converts the other tracks to MIDI tracks pointing at it. This preserves a route to shared sound generation while changing the visible ownership model. Do not describe MPC 3 as simply the MPC 2 pool with a newer screen. ([A14](https://support.akaipro.com/en/support/solutions/articles/69000873048-mpc-series-loading-mpc2-projects-in-mpc3): MPC2 Project Import)

**P — library formats changed by platform.** Akai says MPC 3 standalone saves drum/keygroup sounds as XPM, while the desktop workflow uses XTD/XTY accompanied by TrackData. The distinction applies to the documented releases; it is not a universal historical rule for every MPC 3 build. MPC 3 also introduces disk streaming, so the reviewed MPC 2 RAM-residency assumptions do not automatically apply. Exact track caps, streamed categories, preload lengths and OOM rollback depend on the release and were not verified here. ([A15](https://support.inmusicstore.com/en/support/solutions/articles/69000878402-akai-pro-mpc-series-saving-loading-drum-and-keygroups-in-mpc-desktop-standalone); [A18](https://support.akaipro.com/en/support/solutions/articles/69000857771-mpc3-faq))

**Workflow reconstruction:** create track type → load/assign sample → edit pad/keygroup data → save track sound or Project → preload/test the gig Project, about five stages. Akai specifies Track and Sequence as MPC 3's receive-PC choices, with no Program option. ([A12](https://support.akaipro.com/en/support/solutions/articles/69000858922-akai-pro-mpc-series-how-to-set-up-the-mpc-to-receive-program-changes)) A sound file is still a reusable library artifact, not a continuously linked master for every imported track. Akai recommends saving a new Project copy during migration because behavior is not identical. ([A12](https://support.akaipro.com/en/support/solutions/articles/69000858922-akai-pro-mpc-series-how-to-set-up-the-mpc-to-receive-program-changes), [A14](https://support.akaipro.com/en/support/solutions/articles/69000873048-mpc-series-loading-mpc2-projects-in-mpc3), [A15](https://support.inmusicstore.com/en/support/solutions/articles/69000878402-akai-pro-mpc-series-saving-loading-drum-and-keygroups-in-mpc-desktop-standalone))

### Roland S-50, software version 2.0

**P — nouns and limits.** A Tone combines wave data and Tone parameters; a Patch assigns Tones to keyboard ranges. The OS 2 manual gives 32 Tones, eight Patches and Multi Patch Play for four Patches on individual receive channels. Reliable byte-size RAM capacity was not found in the usable extraction. These object limits are not the MIDI 128-program range. ([R1](https://cdn.roland.com/assets/media/pdf/S-50_OM.pdf): Introduction; Basic Course)

**P — residency and reuse.** Patches use the Tone layer rather than separate audio for every key. Drum arrangements and pitched maps use Tone assignment within this Patch architecture. Disk loading prepares sound material; selecting a Patch is a different operation. Exact PC numbering, CC0/CC32, memory-full partial loads and automatic purge were not established. ([R1](https://cdn.roland.com/assets/media/pdf/S-50_OM.pdf): Patch/Tone structure; Disk)

**Workflow reconstruction:** sample → edit Tone → map keyboard ranges → configure Multi Patch Play → save disk, about five stages. Kits and multisamples repeat the mapping step. Saving records volatile working data; the source disk does not update automatically with each edit. No separate Scene object or verified independent user complaint was found. The relevant precedent is separation of sound material, keyboard mapping and multitimbral setup. ([R1](https://cdn.roland.com/assets/media/pdf/S-50_OM.pdf))

### Roland S-550

**P — hierarchy and limits.** Roland's supplement gives eight-part multitimbrality, 64 Tones, 32 Patches and 28.8 seconds at 30 kHz. This differs from the S-50's eight-Patch/four-part arrangement. Tones provide waveform/playback material; Patches organize instruments; a Performance disk prepares the multitimbral collection. Roland identifies these as 12-bit mono samplers; “expanded 16-bit” processing language does not establish 16-bit sample storage. ([R2](https://cdn.roland.com/assets/media/pdf/S330_550Basics.pdf): Introduction; Performance Disk)

**P — library and memory.** The performance-disk construction/load procedures describe a RAM working set distinct from stored floppy/CD material. Wave-memory banks impose constraints beyond object counts. Exact RAM bytes, Bank Select, automatic library-wide purge and a guaranteed OOM load policy were not established in the reviewed text. Lower-level Tone references support reuse, but exact shared-edit propagation is not asserted without the relevant edit-mode procedure. ([R2](https://cdn.roland.com/assets/media/pdf/S330_550Basics.pdf))

**Workflow reconstruction:** load/sample Tone → edit → map in Patch → arrange performance parts → save Performance disk, about five task stages. Repeat mapping for drums or multisamples. The supplement's step-by-step preparation is evidence of a distinct performance-building task, not evidence that users disliked it. Specific praise/complaints were not verified. ([R2](https://cdn.roland.com/assets/media/pdf/S330_550Basics.pdf))

### Roland S-760

**P — graph and counts.** One memory Volume contains up to 64 Performances and 128 Patches. A Performance has 32 parts specifying Patch, MIDI channel, output and pan. Patches assign Partials; Partials contain samples and synthesis/velocity processing. The supplement says 255 Partials but its diagram ends at 256; that disagreement remains unresolved. Its diagram also shows 512 Samples. RAM installation combinations are given in the separate expansion chart. ([R3](https://www.sgroup.ca/archive/docs/S760_Supplemental_Manual.pdf): Adding Memory; Basic Architecture)

**P — load and sharing.** The loader targets Volume, Performance, Patch, Partial or Sample. Selected material can be assembled into a new Performance. Shared lower-level references imply potentially shared edits, but do not imply automatic rewriting of disk-library files. Exact MIDI receive maps and OOM rollback were not established. ([R3](https://www.sgroup.ca/archive/docs/S760_Supplemental_Manual.pdf): Loading Sounds; Creating Performance)

**Workflow evidence:** the Preview Disc load example has seven numbered steps after physical setup. Quick Sampling/Editing provide a shorter single-sound path; drum/multisample creation still needs Partial/Patch mapping. Save Performance preserves the arrangement. The supplement calls saving a 16 MB performance over many floppies tedious and describes parameter-only Volume Dump. This is primary workflow commentary, not a forum consensus. ([R3](https://www.sgroup.ca/archive/docs/S760_Supplemental_Manual.pdf): Loading; Saving; Volume Dump)

### Roland S-770

**P/R — evidence boundary.** The official manual was located, but scanned extraction was insufficient for comprehensive numeric/MIDI verification. A contemporary Music Technology review describes Performance → Patch → Partial → Sample, up to 64 Performances, 32-part arrangements and 512 sample ingredients. Its per-key mapping discussion does not establish a maximum total Patch count. ([R4a](https://cdn.roland.com/assets/media/pdf/S-770_OM.pdf); [R4b](https://www.muzines.co.uk/articles/roland-s770/388))

**R — working memory.** The launch review gives 2 MB RAM expandable to 16 MB. Performances combine prepared instruments, with disk-library loading a separate operation from resident selection. Exact PC/CC0/CC32 mapping, same-name conflicts, automatic purge and partial-versus-refused OOM behavior were not verified. The residency conclusion is conventional sample RAM, not an assumed modern streaming engine. ([R4b](https://www.muzines.co.uk/articles/roland-s770/388))

**Workflow reconstruction:** acquire/edit waveform → configure Partial/layers → map Patch → assign Performance → save Volume/dependencies, about five stages. Drum and multisample maps follow this hierarchy rather than modern MPC Drum/Keygroup classes. The review discusses the monitor-assisted interface and deep architecture; it is reviewer evidence rather than a user survey. For WaveX, the useful separation is instrument mapping versus per-part performance configuration. ([R4b](https://www.muzines.co.uk/articles/roland-s770/388))

### Roland MC-505

**P — ROM sound library.** Main parts comprise seven melodic parts plus a rhythm part; RPS has auxiliary resources. Specifications report 24 parts as Main eight plus RPS sixteen, not 24 ordinary song tracks. Counts are 512 Preset/256 User/512 Card Patches and 26 Preset/20 User/20 Card Rhythm Sets. Patches and Rhythm Sets are distinct types. ([R5](https://www.polynominal.com/roland-mc505/Roland-mc505-manual.pdf): Specifications; Overview)

**P — performance layer.** Patterns contain sequence/part information, while parts have sound and mixer settings. MIDI bank/program selection addresses resident parameter/ROM groups rather than loading audio files. This is not a user sampler, so sample RAM, sampled multisample import and sample-memory purge are not applicable. Exact temporary-edit sharing across several parts is not asserted here. ([R5](https://www.polynominal.com/roland-mc505/Roland-mc505-manual.pdf): Patch/Rhythm Edit; Pattern Play; MIDI)

**Workflow reconstruction:** select Patch/kit → edit → Write User sound → configure pattern parts → Write pattern, about five stages. “Make a playable sample” is not supported by this engine. The stored sound is changed by Write, not merely by recalling it. Specific independent praise/complaints were not verified. Its precedent is performance over an available resident library, not loading a RAM Bank. ([R5](https://www.polynominal.com/roland-mc505/Roland-mc505-manual.pdf))

### Roland MC-909

**P — persistent versus volatile.** MC-909 adds sampling to the patch/rhythm/pattern structure. It has 16 Main parts, with RPS separate, and 16 MB sample RAM expandable to 272 MB. User/Card storage survives power-off; sample RAM does not. Loaded samples can supply Patch/Rhythm wave material alongside built-in waves. ([R6](https://cdn.roland.com/assets/media/pdf/MC-909_OM.pdf): Features; Memory; Sampling)

**P — documented partial loading.** Load All Sample loads User samples first, then as many Card samples as fit, starting at the lowest sample number. Erase Sample removes RAM audio without deleting its stored file. The manual also warns that a sample larger than 128 MB can be played with sufficient RAM but cannot be saved by its described storage workflow. ([R6](https://cdn.roland.com/assets/media/pdf/MC-909_OM.pdf): Sample List/Load All/Erase; Sampling cautions)

**P — MIDI/workflow.** Patch/Rhythm bank selection and sample loading are separate. Roland's auto-load tutorial requires saving the sample and writing the new Patch. ([R6b](https://support.roland.com/hc/en-us/articles/201926599-MC-909-Saving-Samples-and-Patches-for-Auto-Load))

**Workflow reconstruction:** record/import → edit → map Patch/Rhythm notes → Write audio and sound → save pattern/configure auto-load, about five stages. A sound selector cannot compensate for unloaded audio. This warning follows primary documentation; no general user sentiment is inferred. Shared sample waves and per-part mixer state are separate layers. ([R6](https://cdn.roland.com/assets/media/pdf/MC-909_OM.pdf))

### Roland MV-8000

**P — closest pool precedent.** A song can play 16 Patches through 16 parts; separately, its Project has a Patch library. An external Patch can be imported to a part, a project-library location, or both. Setting either destination Off allows import solely to the other. The factory PATCHES folder's 103 entries is supplied content, not a fixed capacity. ([R7](http://cdn.roland.com/assets/media/pdf/MVWS02.pdf): How Many Patches?; Picking the Place)

**P — residency.** Patch import loads dependent samples to Project RAM. The workshop specifies 128 MB standard, expandable to 512 MB, and warns that loading can run out of room. Save Project preserves working material. Exact part/library alias-versus-copy semantics, MIDI receive maps and OOM rollback were not established, so the two destinations are not described as continuously linked. ([R7](http://cdn.roland.com/assets/media/pdf/MVWS02.pdf))

**Workflow evidence:** Instruments/part selection → Library → choose Patch → confirm is about four task actions for a prepared sound. Making a new playable sample adds acquisition/editing and instrument mapping before saving Patch/Project. Kits and multisamples use assignment within the instrument architecture; complete custom-mapping step counts were not verified. The project-local library's ability to hold unassigned material is the useful precedent for WaveX. Specific independent user complaints were not found. ([R7](http://cdn.roland.com/assets/media/pdf/MVWS02.pdf))

### Roland MV-8800

**P — RAM includes abandoned experiments.** Roland explains that auditioned/imported Patch samples remain in RAM when the Patch is replaced. Saving/reopening a Project preserves/reloads unused material. Destructive edits may also leave copies. The workshop specifies 128 MB standard RAM, expandable to 512 MB. Project sound ownership therefore extends beyond currently audible tracks. ([R8](http://cdn.roland.com/assets/media/pdf/MV8800WS08.pdf): How Sample RAM Gets Jammed Up)

**P — optimization scope.** Optimize removes samples from unused Patches, unused recordings/copies, and samples assigned to notes the arrangement does not play. Roland warns that it cannot know whether unused material is intended for later use. This is more aggressive than MPC2000XL purge against all resident program dependencies. ([R8](http://cdn.roland.com/assets/media/pdf/MV8800WS08.pdf): Optimization)

**Workflow evidence:** Project → Sample Manager → Menu → Optimize → confirm → Save Project is approximately six task actions. New sounds need acquire/edit/map, then instrument-part assignment; exact multisample and MIDI receive-map details were not verified here. ([R8](http://cdn.roland.com/assets/media/pdf/MV8800WS08.pdf))

**Inference for WaveX:** a gig-safe purge should not discard a valid unplayed key or velocity layer. An arrangement scan and a full instrument-dependency scan answer different questions. Specific forum complaints were not surveyed; the manufacturer's own warning documents this workflow risk.

### Roland SP-404MKII, v4 MIDI / v5 reference

**P — pad-bank organization.** A Project groups ten sample banks and ten pattern banks; the unit stores 16 Projects. Sixteen pad positions per bank give 160 sample positions per Project. Samples carry pad playback/edit settings. Chromatic playback is not the same as a full independent multisample Instrument with editable key/velocity zones. ([R9a](https://static.roland.com/manuals/sp-404mk2_reference/eng/17805074.html): Data organization; [R9b](https://static.roland.com/assets/media/pdf/SP-404MK2_v5_reference_eng03_W.pdf): Sample/Chromatic modes)

**P — MIDI selection.** The v4 implementation maps PC 0–15 to Patterns 1–16; its example selects Bank D Pattern 16 on channel 4. PC therefore chooses a pattern in a channel-selected bank, not an individual stored sound or another Project. PC reception is configurable. ([R9c](https://static.roland.com/manuals/sp-404mk2_reference_v4/en-US/8010996378593163.html))

**P — residency/workflow.** Samples/Projects/banks import/export through SD, while operational samples reside in internal storage. Physical complete-project RAM residency is not established by the manual. Exact storage-full rollback and unused-sample purge were not verified. ([R9b](https://static.roland.com/assets/media/pdf/SP-404MK2_v5_reference_eng03_W.pdf): Import/Export; Project)

**Workflow reconstruction:** choose pad → record/import → trim/loop → adjust playback → export Project/bank backup, about five stages. Kits repeat pad assignment; gig preparation selects an internal Project. Pattern chains and DJ functions supply performance structure, without a documented general mixer-only Scene equivalent. No model-specific forum consensus is claimed. ([R9b](https://static.roland.com/assets/media/pdf/SP-404MK2_v5_reference_eng03_W.pdf))

### Roland MC-707

**P — track or clip sound ownership.** A Project has eight tracks with 16 Clips each. Tone, Drum and Looper are separate engines. Sound Source chooses Track or Clip: several clips can share a track sound, or each clip can carry its own. Other Projects/files supply imported Clips, Tones/Kits and samples rather than a continuously linked external master. ([R10a](https://static.roland.com/assets/media/pdf/MC-707_Reference_eng02_W.pdf): Overview; Track Operations; Sound Browser)

**P — Scene/version distinction.** The base manual defines eight Scenes as combinations of Clips, recalled at a musical timing interval. A later update expands Scene facilities; the later MIDI chart recognizes Scene 0–127 on the control channel and Clip 0–15 on track channels. PC is therefore not an ordinary patch-library request. ([R10a](https://static.roland.com/assets/media/pdf/MC-707_Reference_eng02_W.pdf): Scenes; [R10b](https://static.roland.com/assets/media/pdf/MC-707_update_eng09_W.pdf); [R10c](https://static.roland.com/assets/media/pdf/MC-707_MIDIImpleChart_eng03_W.pdf))

**P — OOM.** Memory Full and insufficient contiguous memory are distinct errors. Some clip copies/imports are refused when memory is inadequate; Looper Optimize reclaims looper space. Exact byte limits and general sample-purge behavior were not established. ([R10a](https://static.roland.com/assets/media/pdf/MC-707_Reference_eng02_W.pdf): Error messages; Looper Optimize)

**Workflow reconstruction:** create track type → select Clip → load Tone/Kit/sample → edit/sequence → Save Project, about five stages. Kits are a separate drum engine. Full multisample construction and independent user complaints were not verified. ([R10a](https://static.roland.com/assets/media/pdf/MC-707_Reference_eng02_W.pdf))

### Roland MC-101

**P — smaller clip arrangement.** A Project has four tracks with 16 Clips each. Tone, Drum and Looper types distinguish pitched sounds, kits and loops. Sound ownership can be track-level or clip-level; imported sounds/Clips from SD Projects become working material in the current Project. The saved Project and currently edited state are separate. ([R11a](https://static.roland.com/assets/media/pdf/MC-101_Reference_eng01_W.pdf): Overview; Tracks; Sound Browser)

**P — later Scene support.** Original-manual behavior should not be used to infer later Scene capacity. Update documentation adds/extends Scene selection and banks. The later MIDI chart specifies Scene Change on the control channel and Clip Change 0–15 on track channels, rather than arbitrary card Tone loading. ([R11b](https://static.roland.com/assets/media/pdf/MC-101_update_eng07_W.pdf); [R11c](https://static.roland.com/assets/media/pdf/MC-101_MIDIImpleChart_eng03_W.pdf))

**P — memory/workflow.** User samples are imported for Project use. No Octatrack Static-style streaming guarantee, exact RAM bytes or detailed OOM rollback was established here. Import → select track/clip context → assign/edit → sequence → Save Project is approximately five task stages. Drum Kits and Tone sounds are distinct; full custom multisample editing was not verified. ([R11a](https://static.roland.com/assets/media/pdf/MC-101_Reference_eng01_W.pdf))

**Inference:** selectable sharing could suit WaveX better than making every sound either always shared or always copied. Specific user praise/complaints were not verified; interface constraints alone are not evidence of user sentiment.

### Roland JV-1080

**P — performance over ROM sounds.** Roland's supplement describes 16 parts, Patch/Rhythm Set/Performance modes, 512 factory sounds and eight factory kits. A Performance assigns sounds and part settings; Patch and Rhythm Set are distinct types using available waves. Factory-content counts are not ceilings for all User/Card data. ([R12](https://static.roland.com/assets/media/pdf/Jv1080sq.pdf): Overview; Terminology; Performance)

**P — MIDI/library.** Bank selection and the Performance control channel address resident parameter/ROM groups. They do not request audio loading from disk. User sample RAM, recording/importing audio, sampled multisample creation and sample purge are not applicable to this ROM module. Exact temporary-edit propagation between parts was not established in the supplement. ([R12](https://static.roland.com/assets/media/pdf/Jv1080sq.pdf): Changing Patch Banks; MIDI setup)

**Workflow reconstruction:** select Patch/kit → edit/Write if needed → assign Performance parts → set channels/mix/ranges → Write Performance, about five stages. Several parts can select the same stored sound with different part settings, while stored-sound overwrite remains a separate Write operation. Specific independent complaints were not researched deeply enough to characterize. The useful WaveX precedent is resident performance recall over a stable sound collection, not a sample-RAM Bank architecture. ([R12](https://static.roland.com/assets/media/pdf/Jv1080sq.pdf))

### Roland XV-5080 hardware

**P — avoid the plug-in manual.** The hardware manual specifies 32 parts and User storage for 128 Patches, four Rhythm Sets and 64 Performances. Patches use Tone/Wave layers; Rhythm Sets are distinct. Optional SIMM memory enables sample playback and S-700 library loading over SCSI, unlike a ROM-only JV module. ([R13](https://static.roland.com/assets/media/pdf/XV-5080_OM.pdf): Features; Sound/group tables)

**P — MIDI.** CC0/CC32 establish Patch/Rhythm/Performance groups; PC selects inside the chosen group. PC alone keeps the current group. Sample-library load operations are separately documented: receiving Bank Select does not itself establish a disk audio-load request. Exact sample RAM across installed SIMM combinations and whole-load OOM behavior were not verified here. ([R13](https://static.roland.com/assets/media/pdf/XV-5080_OM.pdf): Selecting sounds via MIDI; Sample playback)

**Workflow reconstruction:** load optional library → build/select Patch/Rhythm Set → assign Performance parts → set mix/MIDI → Write and preserve audio dependencies, about five stages. Parts keep performance settings separate from sound parameters. Exact temporary-edit sharing and automatic purge were not verified. The relevant distinction is resident sound-group addressing versus loading audio, with Performance providing a third layer for musical recall. Specific independent usability complaints were not verified. ([R13](https://static.roland.com/assets/media/pdf/XV-5080_OM.pdf))

### Roland FANTOM 6/7/8, 2019 generation

**P — broader Scene.** A Tone is sound material; a Zone is its playing container. Sixteen Zones can use internal Tones or control external devices, with independent range, volume, pan and controller settings. A Scene captures Zone Tone/MFX/volume choices, common effects and sequence data. Pattern Groups form songs; Scene Chain arranges gig-order recall. ([R14](https://static.roland.com/assets/media/pdf/FANTOM-6_7_8_eng02_W.pdf): Organization)

**P — generation boundary.** These claims concern FANTOM 6/7/8, not Fantom-S/X/G or FANTOM-0. Their sample facilities must not be merged into one rule. The Quick Start does not establish comprehensive RAM/streaming/purge/OOM behavior or the detailed incoming Tone/Scene Bank Select tables; those remain not found here. Stored Tones and Scene setup are separately described, without an assumed external library auto-update. ([R14](https://static.roland.com/assets/media/pdf/FANTOM-6_7_8_eng02_W.pdf))

**Workflow reconstruction:** choose Tones → assign Zones → set mix/splits → record pattern/group/song if required → Write Scene, around five stages. A sampled multisample requires generation/OS-specific documentation beyond this source. No specific independent complaint was verified. The important precedent is a Scene capable of recalling sound choices and arrangement state, whereas WaveX currently defines Scenes as mixer-only snapshots. Changing that definition would be a design decision, not merely matching Roland terminology. ([R14](https://static.roland.com/assets/media/pdf/FANTOM-6_7_8_eng02_W.pdf))

### Octatrack MKI, OS 1.40A

**P — hierarchy.** A Set supplies an audio pool and Projects. A Project contains 16 Banks, each with 16 Patterns and four Parts. Patterns reference Parts; a Part stores machine/sample/FX assignments, track parameters and 16 Scenes. Eight audio and eight MIDI tracks serve different roles. There are separate lists of 128 Flex and 128 Static sample slots, rather than 256 independent playable instrument presets. ([E1](https://www.elektron.se/wp-content/uploads/2024/09/Octatrack-User-Manual_ENG-OS1.40A_220204.pdf): §§4, 8, 10)

**P — residency/performance.** Flex samples load into RAM; Static samples stream from CompactFlash. The manual gives 85.5 MB shared by Flex and recorders, with 64 MB Flex by default. Parts switch machine/sound state without replacing the Project, and Banks switch seamlessly. Scenes hold parameter locks for crossfader morphing, not sound-library files or simply mixer snapshots. PC selects Patterns; the complete CC0/CC32 mapping across 256 Patterns was not verified here. Exact oversized-Project partial-load behavior remains not found. ([E1](https://www.elektron.se/wp-content/uploads/2024/09/Octatrack-User-Manual_ENG-OS1.40A_220204.pdf): Memory; sample-slot lists; Parts/Scenes; MIDI Sync)

**Workflow reconstruction:** choose machine → load slot → assign track → edit → save Part/Project and audio, about five stages. Kits are track arrangements; no native rack-style multisample Instrument was established. ([E1](https://www.elektron.se/wp-content/uploads/2024/09/Octatrack-User-Manual_ENG-OS1.40A_220204.pdf))

**R/F — experience.** Sound On Sound praises performance possibilities while describing significant learning effort. Forum threads show confusion about Part save/reload and changing a slot versus a track assignment; these are individual accounts, not proof of a general software defect. ([E7](https://www.soundonsound.com/reviews/elektron-octatrack-dps1); [F1](https://elektronstaging.discoursehosting.net/t/tripped-up-by-parts-logic-again/14009), [F2](https://www.elektronauts.com/t/reload-part-doesnt-change-back-to-original-sample/82177))

### Digitakt, OS 1.52A

**P — three distinct sound locations.** A Pattern includes its track sounds. Separately, a Project Sound pool holds 128 Sounds; the +Drive library holds 2,048 Sounds, in eight 256-Sound banks. A Sound combines a sample with SRC/FLTR/AMP/LFO settings. The manual specifies **127 sample slots and 64 MB** of sample RAM; some earlier reviews loosely say 128, but the cited manual governs this comparison. ([E2](https://www.elektron.se/wp-content/uploads/2025/07/Digitakt-User-Manual_ENG_OS1.52A_250708.pdf): §5; §9.1)

**P — copies and locks.** Imported sound data becomes pattern state; editing a track sound does not automatically overwrite the library item. Sound locks use the project pool, while sample selection references imported Project samples. PC 0–127 selects Patterns 1–128, not the 128 Sound-pool entries. Eight sampler tracks and eight MIDI tracks are distinct. Unused Sounds can be selected/deleted without deleting +Drive copies; sample unloading is a different operation. Exact OOM rollback remains not found. ([E2](https://www.elektron.se/wp-content/uploads/2025/07/Digitakt-User-Manual_ENG_OS1.52A_250708.pdf): §§5, 8, 9, 10, 15)

**Workflow evidence:** add sound to pool uses six numbered actions in §9.1.1. One playable sample takes browse/import → assign track → edit → save sound/Project, about four task stages. A kit is the Pattern's track arrangement; full keygroup multisampling is not established. ([E2](https://www.elektron.se/wp-content/uploads/2025/07/Digitakt-User-Manual_ENG_OS1.52A_250708.pdf))

**F — confusion.** Forum questions explicitly confuse extra Sound-pool entries with extra audio capacity. They support clear naming for WaveX, not the claim that Sounds provide another 64 MB. ([F3](https://www.elektronauts.com/t/sound-pool-track-sound/55480), [F4](https://elektronstaging.discoursehosting.net/t/sounds-vs-samples/70108))

### Digitakt II, OS 1.15A

**P — changed nouns and limits.** Sixteen tracks can each be audio or MIDI. A Kit comprises 16 presets, one per track. Presets include track parameters and sample references for audio; the +Drive library holds 2,048 presets. A Project has a 128-preset pool and **1,016 sample slots**, using up to **400 MB** of sample audio. +Drive size is 20 GB in this manual, not an assumed 16 GB. ([E3](https://www.elektron.se/wp-content/uploads/2025/07/Digitakt-2-User-Manual_ENG_OS1.15A_250708.pdf): §§5, 9)

**P — ownership.** Imported presets/Kits become independent pattern copies, explicitly unlinked from the +Drive original. MIDI presets can be stored but cannot be added to the preset pool. PC 0–127 selects Patterns 1–128. Sample slots/audio and preset entries remain different resources; exact load OOM rollback was not established. ([E3](https://www.elektron.se/wp-content/uploads/2025/07/Digitakt-2-User-Manual_ENG_OS1.15A_250708.pdf): §5.2; §8; §9.3)

**Workflow reconstruction:** import sample → select track/machine → assign/edit → save preset or Kit → Save Project, about five stages. Repeating track assignments builds a kit; rack-style multisample construction was not established. A gig can keep alternate pattern/Kits in one prepared Project without loading another library set at each change. ([E3](https://www.elektron.se/wp-content/uploads/2025/07/Digitakt-2-User-Manual_ENG_OS1.15A_250708.pdf))

**Inference:** its expanded sample capacity alongside an unchanged 128-preset pool demonstrates that the limits serve different purposes. Specific Digitakt II complaints were not verified; original Digitakt forum reports are not silently transferred to the newer model.

### Analog Rytm MKII, OS 1.72

**P — Kit is shared, imported Sound is copied.** A Project holds 128 Kits, 128 Patterns and a 128-Sound pool. Each Kit contains 12 drum-track Sounds and FX state. A Pattern links to a Kit non-exclusively; editing a Kit affects other Patterns using it. Loading a library Sound to a track makes it Kit data without editing the stored Sound. The +Drive library holds 4,096 Sounds in sixteen banks of 256. ([E4](https://elektron.se/wp-content/uploads/2025/01/Analog-Rytm-MKII-User-Manual_ENG_OS1.72_250130.pdf): §§9–10)

**P — samples/performance.** The sample manager exposes 127 user sample slots in Project RAM. Sounds combine synth/sample/filter/envelope/LFO/effect-send settings, but not every machine/Sound is compatible with every track. Scenes and Performance macros belong to performance control of Kit parameters. PC switches Patterns, indirectly recalling their Kits. The current manual documents Purge and unused selection; exact RAM-byte capacity and load-failure transaction were not verified in the reviewed extraction. ([E4](https://elektron.se/wp-content/uploads/2025/01/Analog-Rytm-MKII-User-Manual_ENG_OS1.72_250130.pdf): §§10–11, 14)

**Workflow reconstruction:** assign synth/sample Sound per track → edit → configure scenes/macros → Save Kit → Save Project, about five stages. There is no separate full keyboard multisample program type established here. ([E4](https://elektron.se/wp-content/uploads/2025/01/Analog-Rytm-MKII-User-Manual_ENG_OS1.72_250130.pdf))

**R — praise/complexity.** Sound On Sound describes the macro-based performance facilities and their utility; distinctions between saved Kit state and working state warrant explicit UI. That latter wording is my interpretation, not a reported universal complaint. ([E8](https://www.soundonsound.com/reviews/elektron-mkii-analog-four-analog-rytm-octatrack))

### Analog Four MKII

**P — pool versus library without samples.** Its Project contains 128 Patterns, 128 Kits, 16 Songs, four global slots and a 128-Sound pool. The +Drive holds 128 Projects and 4,096 library Sounds. Kits include four synth Sounds plus FX/CV settings; each Pattern links to a Kit. The current working state survives power-off, but the guide says it must be saved before loading another Project or it is lost. ([E5](https://www.elektron.se/wp-content/uploads/2024/09/Analog-Four-MKII-Quick-Guide_ENG_211028.pdf): §3)

**P — copy/shared boundary.** Loading a Sound makes its parameters part of a Kit, not a live-linked library master. Different Patterns can share the same Kit, and editing that Kit affects its users. The earlier Analog Four/Keys manual explicitly explains the copy relationship and Sound-lock purpose of the pool. Sample RAM, sample purge and making sampled keygroups are not applicable to this analog synth. ([E5](https://www.elektron.se/wp-content/uploads/2024/09/Analog-Four-MKII-Quick-Guide_ENG_211028.pdf); [E5b](https://www.manualsdir.com/manuals/657161/elektron-analog-four.html?page=22): Kits and Sounds)

**Workflow reconstruction:** create/select Sound → edit → store library Sound if reusable → Save Kit → Save Project, about five task stages. Pattern/Kit recall handles resident performance changes; detailed Bank Select beyond this selection was not verified here. Performance macros offset multiple parameters rather than being a disk-loading sound Bank. ([E5](https://www.elektron.se/wp-content/uploads/2024/09/Analog-Four-MKII-Quick-Guide_ENG_211028.pdf); [E8](https://www.soundonsound.com/reviews/elektron-mkii-analog-four-analog-rytm-octatrack))

**Inference:** this is strong evidence that a 128-Sound pool is useful for locally addressable parameter presets independently of any sample-memory budget.

### Syntakt, OS 1.30

**P — pattern-owned sound state.** Twelve audio/MIDI tracks and an FX track form the arrangement. A Project Sound pool holds 128 Sounds and +Drive holds 2,048, in eight banks of 256. An imported Sound becomes an independent copy in the Pattern, unlinked from the original +Drive item. Machine compatibility depends on track role; a Sound collection is not necessarily interchangeable across every track. ([E6](https://elektron.se/wp-content/uploads/2024/10/Syntakt-User-Manual_ENG_OS1.30_241016.pdf): §§5–6, 8)

**P — performance and selection.** PC 0–127 selects Patterns 1–128. Sound locks use the Project pool; FX track sequencing and modifiers provide performance control. This OS 1.30 model should not be retroactively described with any later Kit additions without their release manual. It has no sample-audio pool to load/purge, so sample RAM/OOM, turning sampled audio into an instrument and custom keygroup mapping are not applicable. ([E6](https://elektron.se/wp-content/uploads/2024/10/Syntakt-User-Manual_ENG_OS1.30_241016.pdf): §§7–8, 10–13)

**Workflow reconstruction:** select machine → edit Sound → save reusable Sound → construct Pattern/locks → Save Project, about five stages. Drum/synth machines operate inside the track structure rather than providing a user-sampled Drum/Keygroup file pair. ([E6](https://elektron.se/wp-content/uploads/2024/10/Syntakt-User-Manual_ENG_OS1.30_241016.pdf))

**Inference:** Syntakt reinforces that library copy, working sound and sound-lock pool can be distinct. Exact incoming Bank Select and specific user praise/complaints were not verified; they are not borrowed from Analog Rytm.

### E-mu Emulator II/II+

**P — Bank is the working memory.** The reviewed II+ manual defines the Bank as the central store of volatile data. A Voice is sampled material with processing, and a Preset assigns Voices to note ranges. It gives up to 99 Voices and 99 Presets, sharing 17.6 seconds/484,000 sample words in the described Bank. Exact byte capacities for all II/II+ hardware memory-bank variants were not verified here. ([M1](https://synthark.org/resource/emu/EmulatorII+_OwnersManual.pdf): Introduction, printed pp.21–23)

**P — storage boundary.** Disk saves preserve Bank data; power-on requires loading material before playing. Multiple Presets can reuse sound material; key assignments and processing form the sound definition. A drum kit is a Preset mapping Voices across notes, not a different underlying file class. Stored disks remain unchanged until a save. Detailed Bank Select, multitimbral preset-edit sharing and exact OOM partial-load rules were not established. ([M1](https://synthark.org/resource/emu/EmulatorII+_OwnersManual.pdf): Introduction; Preset Definition; Disk)

**Workflow evidence:** the introduction gives three conceptual Preset-creation steps: name/number, assign Voices, then additional processing/options. Including sample acquisition and Bank save makes approximately five task stages. Gig loading restores the Bank, which is a complete playable collection rather than a modern separate Project plus open Bank. Specific external user complaints were not verified; this is primary evidence of option (b)'s lineage. ([M1](https://synthark.org/resource/emu/EmulatorII+_OwnersManual.pdf))

### E-mu Emulator III

**P — Bank includes composition data.** A Bank contains samples, Presets and sequences. Up to 100 Presets, numbered 00–99, map sampled material into keyboard Zones; a sample can serve several Presets. The memory table gives 4 MB and 8 MB configurations and explains that samples and sequences share memory. Zone processing and common waveform material therefore have different ownership scopes. ([M2](https://synthmania.com/wp-content/uploads/2020/06/EmulatorIII_User_Guide.pdf): Basics; Master/Memory Available)

**P — loading/selection.** Save Bank preserves the complete collection; individual Presets and their samples can also be saved. Ordinary resident Preset selection is separate from the documented MIDI Load Bank facility. Exact CC0/CC32 rules, universal OOM rollback and an automatic purge command were not verified here; EOS 4.6 behavior is not retroactively assigned to EIII. ([M2](https://synthmania.com/wp-content/uploads/2020/06/EmulatorIII_User_Guide.pdf): Saving; Preset Management; Master/MIDI Load Bank)

**Workflow evidence:** its explanation lists three Preset-building stages—create/name, assign samples, add overlap/processing/MIDI options. Sample/edit and Save Bank bring the total to roughly five task stages. Drums and multisamples use the same Preset/Zone mapping architecture. ([M2](https://synthmania.com/wp-content/uploads/2020/06/EmulatorIII_User_Guide.pdf))

**Inference:** a loaded EIII Bank is effectively its playable session, so the “Bank is sound set” model works naturally when the complete session already fits that container. Its shared sequence/sample memory also warns against assuming all installed RAM is available to audio.

### E-mu Emax

**P — Bank, Preset, Voice, Sample.** The manual defines the Bank as all Preset, Voice, Sample and sequence data. Processing a sample creates a Voice; a Preset maps Voices, with up to two per key in the described architecture. A Bank holds 100 Presets; the same sample can serve multiple keyboard ranges/Presets. Exact RAM-byte capacity for all Emax variants was not established from the reviewed source. ([M3](https://vintagesynth.com/sites/default/files/2017-05/EmaxManual.pdf): Basics/Bank; Samples and Voices; Making a Preset)

**P — complete versus selective load.** Save All preserves the Bank; loading a saved Bank replaces current Bank data. Individual Presets with Voices/samples can be loaded. The Load Preset section says samples already present are not loaded again. Thus shared audio and selective dependency import exist despite the Bank-as-session vocabulary. Exact Program Change/Bank Select and general OOM transaction policy remain not found. ([M3](https://vintagesynth.com/sites/default/files/2017-05/EmaxManual.pdf): Disk Archives; Preset Management/Load Preset)

**Workflow evidence:** create/number Preset → assign Voice ranges → set options is the manual's three-step recipe. Acquire/process audio and Save All add two stages. Drum and multisample Presets use the same type. ([M3](https://vintagesynth.com/sites/default/files/2017-05/EmaxManual.pdf))

**Inference:** this is useful precedent for audio deduplication and Bank merging/import without requiring a separately active library owner. A stored disk is changed only through saving. Specific independent user complaints were not verified.

### E-mu Emax II

**P — verified structure, incomplete capacities.** The operation manual's accessible table of contents separates Bank, Samples/Voices, Preset Management, Preset Definition and Dynamic Processing. It separately lists Load Preset, Save Compressed, Save All 16 Bit, and Multitimbral Banks. These support Bank/Preset/sample terminology and distinct selective/full-save workflows. A usable full primary extraction for numerical ceilings was not obtained, so Preset count, sample slots and RAM maximum are **not found** here rather than borrowed from Emax or a hosting site's generated specification box. ([M4](https://usersmanualguide.com/emu/musical-instrument/emax-ii/user-manual/1c3ds): Basics; Preset Management; Multitimbral Banks)

**P — workflow coverage.** A multisample sound uses Preset/Voice assignments; saving the Bank differs from individual Preset housekeeping. Exact copy/reference propagation, automatic sample deduplication, PC/Bank Select, MIDI disk loading and OOM partial-load semantics were not verified. The listed procedures alone do not justify claiming a certain action takes four button presses. ([M4](https://usersmanualguide.com/emu/musical-instrument/emax-ii/user-manual/1c3ds))

**Workflow reconstruction, limited:** obtain sample material → assign/edit Preset → configure multitimbral Bank → save through an appropriate Bank/Presets operation → reload/test before gig. This is a task outline, not a verified low-level recipe. No independent Emax II praise/complaints were established. The limitation matters: similarity of terminology is sufficient to compare concepts, but insufficient to assert identical Emax-family memory behavior.

### E-IV/EOS: E4XT, E5000, E6400; EOS 4.6

**P — large working Bank, separate setup.** EOS 4.6 permits 1,000 Presets and 1,000 Samples in a Bank. Presets comprise Voices referring to samples with key/velocity/processing. A Multisetup captures per-channel Preset/input/volume/pan/submix and initial controllers, plus sequence, tempo and RFX pointers; the manual specifies 100 RAM and 100 Flash Multisetups. Hardware MIDI ports/RAM/RFX options differ, so its 32-channel feature descriptions are not assumed to exist on every E5000/E6400 configuration. ([M5](https://www.e-univercity.com/SynthGearDocs/ReOrg/E-Mu/Manuals/Emulator_EOS_Ultra/EOS%204.6%20-B.pdf): Basics; Multisetups, pp.65–71)

**P — two MIDI paths.** CC0=0, CC32=Bank and PC access resident Presets above the first 128. Separately, a configurable Magic Preset makes the next PC load a disk Bank. SoundSprint background-loads audition Presets into slots 990–999; up to ten can then be selected instantly, with Memory Full protection against overwriting conventionally loaded Presets. This is loading/caching, not direct waveform streaming. ([M5](https://www.e-univercity.com/SynthGearDocs/ReOrg/E-Mu/Manuals/Emulator_EOS_Ultra/EOS%204.6%20-B.pdf): pp.125–126; SoundSprint)

**R — hardware distinction.** E5000 Ultra shipped with 4 MB in the review, expandable to 128 MB; flagship extras differ. Sound On Sound discusses the E4XT's modulation depth and EOS interface. ([M8](https://www.soundonsound.com/reviews/emu-e4xt-ultra), [M9](https://www.soundonsound.com/reviews/emu-e5000-ultra))

**Workflow reconstruction:** acquire/edit → Voice/key mapping → Preset → Multisetup → save Bank/dependencies, about five stages. Drums are Preset maps. General bulk-load rollback/purge guarantees were not verified. ([M5](https://www.e-univercity.com/SynthGearDocs/ReOrg/E-Mu/Manuals/Emulator_EOS_Ultra/EOS%204.6%20-B.pdf))

### ESI-4000

**P — not EOS.** ESI-4000 uses a Bank containing samples, Zones and Presets, with **256 Presets**, not an assumed 100. It is 16-part multitimbral and expandable to 128 MB sample RAM. Samples can be shared among Presets; Zones combine mapping with dynamic processing. Drum kits use Preset note mapping rather than a separate kit class. ([M6](https://www.deepsonic.ch/deep/docs_manuals/e-mu_esi4000_manual.pdf): Introduction; Basics)

**P — MIDI separation.** PC accesses Presets 000–127; Bank Select followed by PC accesses 128–255. A distinct MIDI Load Bank feature uses two PC messages: Magic Preset, then disk Bank number. Bank Select for resident Presets is therefore not synonymous with disk Bank replacement. MIDI Mix provides channel Preset/volume/pan choices. ([M6](https://www.deepsonic.ch/deep/docs_manuals/e-mu_esi4000_manual.pdf): Selecting Presets; MIDI, printed pp.77–82)

**P — loading/workflow.** Saving records the whole Bank; loading a Bank replaces current Bank data. Preset/sample loading and merging also exist. Exact memory-full rollback and automatic purge were not found, and EOS SoundSprint is not attributed to ESI. ([M6](https://www.deepsonic.ch/deep/docs_manuals/e-mu_esi4000_manual.pdf): Bank; Sample/Preset Management)

**Workflow reconstruction:** load/record → edit sample → map Zones in Preset → configure MIDI Mix → Save Bank, about five stages. The manual specifically says large Banks make floppy backup impractical. That is primary workflow commentary, not a surveyed complaint. ([M6](https://www.deepsonic.ch/deep/docs_manuals/e-mu_esi4000_manual.pdf))

### Morpheus; Proteus-family relevance

**P — ROM hierarchy, not sampler Bank files.** Morpheus organizes ROM Instruments into Presets and layered Hyperpresets; a Midimap gives 16 channels sound assignments, volume/pan/output, MIDI enables and effects. Its resident RAM/ROM/card preset groups do not behave like a sample Bank copied from floppy into audio RAM. Original Proteus models have different counts and facilities; none are transferred from Morpheus here. ([M7](https://www.deepsonic.ch/deep/docs_manuals/e-mu_morpheus_manual.pdf): Introduction; Midimap; Preset/Hyperpreset)

**P — independent MIDI map precedent.** Morpheus offers four Program Change maps translating an incoming PC to a selected Preset/Hyperpreset. The manual says any resident Preset/Hyperpreset can be mapped, subject to the Midimap's bank/map enable rules. Its Bank Select explanation explicitly relates 128-entry banks to the MIDI limit. This does not involve disk loading. ([M7](https://www.deepsonic.ch/deep/docs_manuals/e-mu_morpheus_manual.pdf): Master/Program Change Map; Midimap/Bank Select)

**Workflow reconstruction:** choose ROM sound → edit Preset/layers → save → assign Midimap channels/mix → save Midimap, about five stages. New audio sampling/multisample import, sample RAM OOM and sample purge are not applicable. Exact original Proteus bank counts and temporary-edit propagation were not established; specific user complaints were not verified. ([M7](https://www.deepsonic.ch/deep/docs_manuals/e-mu_morpheus_manual.pdf))

**Inference:** a MIDI address table can be independent from sound-library organization. WaveX can use that idea without importing the ROM synth's restrictions.

## 3. Patterns across designs

### A stored collection and a loaded working set recur almost everywhere

The naming varies, but the separation is consistent: S1000 Volume on disk versus loaded memory, E-mu disk Bank versus the active Bank, MPC program files versus Project programs, Elektron +Drive Sounds versus Project pool/pattern state, and MV's stored Patches versus Project library/parts. What differs is whether a “Bank” names the live session, a library group, or an address range. Therefore the noun itself supplies no ownership rule. ([A3](https://www.firstpr.com.au/rwi/smem/akai-manuals/S1000-V2.0-Manual.pdf), [A5](https://www.platinumaudiolab.com/free_stuff/manuals/Akai/akai_s5000_s6000_manual.pdf), [A11](https://cdn.inmusicbrands.com/akai/ds/MPC%20Firmware/MPC%20X%2C%20MPC%20Live%2C%20MPC%20Live%20II%2C%20MPC%20One%2C%20MPC%20Touch%20-%20User%20Guide%20-%20v2.9.pdf), [E2](https://www.elektron.se/wp-content/uploads/2025/07/Digitakt-User-Manual_ENG_OS1.52A_250708.pdf), [M1](https://synthark.org/resource/emu/EmulatorII+_OwnersManual.pdf), [R7](http://cdn.roland.com/assets/media/pdf/MVWS02.pdf))

**Inference:** WaveX needs a clear ownership and save contract more than it needs the word Bank. If the Project and an open Bank are both writable owners of the same Instruments, users face two dirty flags, two save targets and ambiguous dependency ownership. None of those are required merely to support importing 128 sounds.

### Shared audio and shared instrument parameters are separate decisions

Legacy Akai keygroups and E-mu Presets can reuse samples; modern MPC 2 tracks can share a program; Octatrack Patterns share Parts; Analog Rytm/Four Patterns share Kits. In contrast, Digitakt/Syntakt pattern sounds and Digitakt II imported Kits are copied into pattern state. Several designs combine shared sample material with independent playback parameters. ([A3](https://www.firstpr.com.au/rwi/smem/akai-manuals/S1000-V2.0-Manual.pdf), [A11](https://cdn.inmusicbrands.com/akai/ds/MPC%20Firmware/MPC%20X%2C%20MPC%20Live%2C%20MPC%20Live%20II%2C%20MPC%20One%2C%20MPC%20Touch%20-%20User%20Guide%20-%20v2.9.pdf), [E1](https://www.elektron.se/wp-content/uploads/2024/09/Octatrack-User-Manual_ENG-OS1.40A_220204.pdf), [E2](https://www.elektron.se/wp-content/uploads/2025/07/Digitakt-User-Manual_ENG_OS1.52A_250708.pdf), [E3](https://www.elektron.se/wp-content/uploads/2025/07/Digitakt-2-User-Manual_ENG_OS1.15A_250708.pdf), [E4](https://elektron.se/wp-content/uploads/2025/01/Analog-Rytm-MKII-User-Manual_ENG_OS1.72_250130.pdf), [E5](https://www.elektron.se/wp-content/uploads/2024/09/Analog-Four-MKII-Quick-Guide_ENG_211028.pdf), [E6](https://elektron.se/wp-content/uploads/2024/10/Syntakt-User-Manual_ENG_OS1.30_241016.pdf), [M3](https://vintagesynth.com/sites/default/files/2017-05/EmaxManual.pdf), [M6](https://www.deepsonic.ch/deep/docs_manuals/e-mu_esi4000_manual.pdf))

**Inference:** WaveX should make shared Instrument edits visible, and provide Duplicate/Make Independent. Duplicating an Instrument should initially duplicate parameters/maps, not waveform bytes. Destructive audio editing needs a separate “new sample” versus “replace shared sample” choice. One sharing policy cannot cover all three layers.

### 128 is an address/UI convention, not a waveform budget

The S950 allows 198 Programs; MPC3000 has 24; EII has 99; EIII/Emax have 100; EOS has 1,000. S5000/S6000 explicitly allow more than 128 loaded Programs while assigning selected ones MIDI numbers. Elektron's 128-Sound pools coexist with libraries in 256-Sound banks and differing audio slot counts. ([A2](https://www.firstpr.com.au/rwi/smem/akai-manuals-2006/S950Manual.pdf), [A5](https://www.platinumaudiolab.com/free_stuff/manuals/Akai/akai_s5000_s6000_manual.pdf), [A8](https://www.mpcstuff.com/content/MPC%5FManuals/MPC3000%5Fmanual.pdf), [E2](https://www.elektron.se/wp-content/uploads/2025/07/Digitakt-User-Manual_ENG_OS1.52A_250708.pdf), [E3](https://www.elektron.se/wp-content/uploads/2025/07/Digitakt-2-User-Manual_ENG_OS1.15A_250708.pdf), [E4](https://elektron.se/wp-content/uploads/2025/01/Analog-Rytm-MKII-User-Manual_ENG_OS1.72_250130.pdf), [E5](https://www.elektron.se/wp-content/uploads/2024/09/Analog-Four-MKII-Quick-Guide_ENG_211028.pdf), [M1](https://synthark.org/resource/emu/EmulatorII+_OwnersManual.pdf), [M2](https://synthmania.com/wp-content/uploads/2020/06/EmulatorIII_User_Guide.pdf), [M3](https://vintagesynth.com/sites/default/files/2017-05/EmaxManual.pdf), [M4](https://usersmanualguide.com/emu/musical-instrument/emax-ii/user-manual/1c3ds), [M5](https://www.e-univercity.com/SynthGearDocs/ReOrg/E-Mu/Manuals/Emulator_EOS_Ultra/EOS%204.6%20-B.pdf))

Two primary explanations are especially direct. S5000/S6000: **“The range of MIDI program numbers is 1-128.”** Morpheus: **“The MIDI specification only allows for 128 presets per MIDI channel.”** These describe the Program Change addressing constraint, not a prohibition on larger sound storage. ([A5](https://www.platinumaudiolab.com/free_stuff/manuals/Akai/akai_s5000_s6000_manual.pdf): Renumber; [M7](https://www.deepsonic.ch/deep/docs_manuals/e-mu_morpheus_manual.pdf): Bank Select)

**Inference:** decimal/numeric displays help explain 99/100 designs; 16 pads and pattern grids help explain groups of 16; seven-bit MIDI selection helps explain 128-entry addressing. Those historical explanations are plausible, but were not established as manufacturers' design rationales for every capacity. Do not turn them into factual provenance without a direct statement.

### Slow storage encouraged preparing complete sets

Floppy performance disks, SCSI Volumes and E-mu Banks package work so the musician can load before playing. S-760's supplement notes the inconvenience of saving a 16 MB performance on multiple floppies; Z8's review measures a large piano-folder load exceeding seven minutes. MPC60's change from SET replacement to resident program selection explicitly removes disk loading just to change assignments. ([R3](https://www.sgroup.ca/archive/docs/S760_Supplemental_Manual.pdf), [A17](https://www.soundonsound.com/reviews/akai-z8), [A7](https://archive.org/stream/synthmanual_MPC60_V3.1_owners_manual/MPC60_V3.1_owners_manual_djvu.txt))

**Inference:** faster SD reduces preparation time, but does not remove RAM limits or guarantee bounded load latency. Preloading gig alternatives remains useful even with modern storage. A resident change and a project load should have different UI, MIDI and failure contracts.

### Streaming is a residency policy with capabilities and costs

Octatrack explicitly splits Flex RAM and Static streaming; S5000/S6000 virtual samples prebuffer a start segment and have documented restrictions; MPC 3 adds streaming to the modern workflow. EOS SoundSprint instead loads/caches Presets and then switches resident entries: it is not equivalent to streaming their waveforms. ([E1](https://www.elektron.se/wp-content/uploads/2024/09/Octatrack-User-Manual_ENG-OS1.40A_220204.pdf), [A5](https://www.platinumaudiolab.com/free_stuff/manuals/Akai/akai_s5000_s6000_manual.pdf), [A16](https://www.soundonsound.com/reviews/akai-s6000-s5000), [A18](https://support.akaipro.com/en/support/solutions/articles/69000857771-mpc3-faq), [M5](https://www.e-univercity.com/SynthGearDocs/ReOrg/E-Mu/Manuals/Emulator_EOS_Ultra/EOS%204.6%20-B.pdf))

**Inference:** WaveX should state residency as metadata or a policy, not hide it behind the word Instrument. A future streaming mode must define supported loops, pitch changes, reverse playback, concurrent voices and prebuffer requirements. The existing repository's single streaming path is not evidence that every future multisample voice can stream safely. ([W1](https://github.com/pmorgantech/WaveX/blob/main/docs/architecture.md))

### Purge is a musical policy, not just memory management

MPC2000XL protects audio referenced by any resident program. S5000/S6000 protects material referenced by resident Multis, potentially losing PC-only alternatives. MV-8800 optimization can remove unused note samples, and Roland warns about future intended use. Elektron provides separate sample and Sound/preset management. Memory defragmentation moves storage; purge removes musical material. ([A9](https://www.mpcstuff.com/content/MPC%5FManuals/MPC2000XL%5Fmanual.pdf), [A5](https://www.platinumaudiolab.com/free_stuff/manuals/Akai/akai_s5000_s6000_manual.pdf), [R8](http://cdn.roland.com/assets/media/pdf/MV8800WS08.pdf), [E2](https://www.elektron.se/wp-content/uploads/2025/07/Digitakt-User-Manual_ENG_OS1.52A_250708.pdf), [E3](https://www.elektron.se/wp-content/uploads/2025/07/Digitakt-2-User-Manual_ENG_OS1.15A_250708.pdf), [E4](https://elektron.se/wp-content/uploads/2025/01/Analog-Rytm-MKII-User-Manual_ENG_OS1.72_250130.pdf), [A6](https://platinumaudiolab.com/free_stuff/manuals/Akai/akai_z4_z8_manual.pdf))

**Inference:** “unused” must say unused by what. Project-wide dependency retention, audition cache cleanup and arrangement-only optimization should not share one silent command.

### Performance objects commonly recall more than mix

Roland Performance/Midimap/EOS Multisetup objects recall sound choice and part controls. Octatrack Parts recall machines, samples and FX; Scenes morph parameters. MC-707 Scenes select Clips, and FANTOM Scenes capture broader sound/sequence state. These are different operations despite overlapping names. ([R3](https://www.sgroup.ca/archive/docs/S760_Supplemental_Manual.pdf), [R12](https://static.roland.com/assets/media/pdf/Jv1080sq.pdf), [R13](https://static.roland.com/assets/media/pdf/XV-5080_OM.pdf), [R14](https://static.roland.com/assets/media/pdf/FANTOM-6_7_8_eng02_W.pdf), [M5](https://www.e-univercity.com/SynthGearDocs/ReOrg/E-Mu/Manuals/Emulator_EOS_Ultra/EOS%204.6%20-B.pdf), [M7](https://www.deepsonic.ch/deep/docs_manuals/e-mu_morpheus_manual.pdf), [E1](https://www.elektron.se/wp-content/uploads/2024/09/Octatrack-User-Manual_ENG-OS1.40A_220204.pdf), [R10a](https://static.roland.com/assets/media/pdf/MC-707_Reference_eng02_W.pdf))

**Inference:** retain WaveX's mixer Scene semantics unless there is a deliberate migration. Add a named Setup for sound assignments when needed; do not quietly expand Scene meaning so old snapshots unexpectedly change instruments.

## 4. Recommendation for WaveX

All behavior in this section is a **proposal**. Precedents explain the trade-offs; they do not constitute claims about existing WaveX implementation.

### Compare the four arrangements

| Option | Precedent | Benefit for WaveX | Main cost/risk | Recommendation |
|---|---|---|---|---|
| (a) Project Pool + Bank library | MPC 2 Project/program files; Elektron +Drive/project pools; MV Project Patch library | Project edits are isolated; selective imports and reusable collections | Two concepts need clear labels; whole-bank replace can invalidate assignments and exceed RAM | Good if Bank is a stored collection only; remove mandatory one-to-one replacement |
| (b) Open Bank is Project sound set | EII/EIII/Emax/EOS active Bank | Simple single live sound owner; a complete prepared set saves coherently | Redundant with existing Project unless Bank replaces its sound subsystem; cross-Project edits/save dependencies become complicated | Valid only with a strict single-owner contract; little advantage over naming the set Project Instruments |
| (c) Projects + individual sound files | Modern reusable MPC program/track files; exported Elektron Sounds | Smallest visible object model; easy one-sound reuse | Bulk gig-set import/export, slot maps and curated collection interchange need another mechanism | Good initial UI, but retain a collection format behind it |
| (d) Project working set + individual Instruments + optional Sound Collections + MIDI map | Synthesis of MPC 2, MV, Elektron copy behavior, Akai/Morpheus addressing | Separates editing, portable libraries, performance addressing and audio residency | Slightly more metadata; requires stable identity and dependency accounting | **Preferred** |

### Proposed ownership contract

1. **Project owns working Instruments and Samples.** Tracks reference Instrument IDs; Instruments reference sample IDs through oscillator zone/pad maps. Unassigned Instruments are legitimate Project content. The Project save includes them unless the user explicitly removes them.
2. **An individual sound file is a library artifact.** Import creates Project-owned sound parameters and resolves/deduplicates required audio. Editing the Project does not overwrite that file. Export/Overwrite Library Sound is explicit.
3. **A `.wxb` is an optional Sound Collection.** It can preserve named slots and recommended MIDI assignments, but is not another live editor or owner. It does not have to contain 128 sounds. A collection may be larger than available sample RAM; the browser can inspect metadata without loading its audio.
4. **Sample audio is deduplicated independently.** Identical content can be reused by many Instruments and oscillator zones. Store stable asset identity plus metadata; do not treat sample-path text alone as identity. Keep Project copies or immutable managed assets so later library edits cannot silently alter a gig Project.
5. **Setup is distinct from Scene.** A future Setup stores each Track's Instrument choice, MIDI/mix/arp/voice-allocation settings as explicitly scoped fields. Existing Scenes remain mixer snapshots. Whether Setups also select Patterns should be a separate documented choice.

This means **the Project's Instrument Pool is the live sound set**. “Open Bank” becomes “import collection” or “export collection,” eliminating the competing-owner problem while preserving `.wxb` usefulness.

### Pool size: 32, 64 or 128?

| Ceiling | Prepared alternatives on 16 Tracks | Advantages | Limitations |
|---|---|---|---|
| 32 | Average two Instrument definitions per Track | Simple browsing, low parameter metadata | Quickly tight for multiple songs/alternate kits; still permits huge audio dependencies |
| 64 | Average four definitions per Track | Comfortable small live set; easy four-page pad organization | PC range needs a map/empty entries; still an arbitrary metadata cap |
| 128 | Average eight definitions per Track | Full PC-map coverage; room for gig alternatives and imported maps | UI needs search/categories; does not guarantee 128 sounds' audio fits |

**Keep 128 as maximum, allocate/populate only what exists, and show a compact list by default.** Use 16-item pages where pads help; do not force browsing empty slots or reserving uniform waveform memory per sound. Thirty-two or sixty-four can be import presets or UI filters, rather than incompatible file-format limits.

The cost depends on the actual Instrument representation, especially zone-map counts. Do not claim 128 is cheap until `sizeof`/serialized size and maximum map allocations are measured. Separate fixed sound metadata, variable map data, sample headers, audio extents and load/edit scratch in the budget. Increasing the pool from 64 to 128 need not double audio bytes, because dependencies may be shared.

### What 60 MiB really means

At 48 kHz, ignoring headers/alignment/workspace, 60 MiB holds approximately:

| Resident audio representation | Total audio time |
|---|---:|
| 16-bit mono | 655.36 s = 10.92 min |
| 16-bit stereo | 327.68 s = 5.46 min |
| 32-bit mono | 327.68 s = 5.46 min |
| 32-bit stereo | 163.84 s = 2.73 min |

These are calculations from the brief's budget: `60 × 1,048,576 / (48,000 × bytes_per_frame)`. They are not measured WaveX capacities. Native-rate storage changes the numbers; decoding every sample into float changes RAM usage even if SD files are 16-bit. Actual budgets must subtract required alignment and any workspace that shares the audio allocation.

Across 1,024 resident sample entries, the same 60 MiB averages just 61.44 KiB each—0.64 seconds of 48 kHz 16-bit mono audio. A slot count is therefore an indexing ceiling, not a promise that 1,024 substantial samples fit. Across 128 Instruments the mean available distinct audio would be 0.46875 MiB each if evenly divided; a piano or stereo loop can consume far more. No evenly divided reservation is recommended.

### Program Change should address a map, not the browser order

Use a persistent Project-local `program_map[128]`, whose entries are Instrument IDs or Empty. A default newly created Project can map PC 0 to visible sound 1, and so on. Display names and human numbers 1–128 while preserving wire values 0–127. Sorting, renaming, deleting an unrelated sound or importing a library collection must not renumber these addresses silently.

On a Track's MIDI channel, PC selects the mapped resident Instrument for the matching Track(s). If two Tracks share that receive channel, define that **both switch**, or give an explicit per-Track receive-enable; do not accidentally choose whichever Track appears first. A reserved control channel for Setup/Pattern changes is optional and must not collide with per-Track sound selection. Default to one documented meaning, with separate configurable routing rather than a hidden mode switch.

Selecting a mapped Instrument should update the Track reference without mutating the Instrument or its library source. An empty/unavailable map entry keeps the previous sound and reports status; it does not load from SD. Existing active voices retain the old immutable playback definition until release/steal, or follow an explicitly documented cut-tail policy. “Instant” means no filesystem work and bounded audio-boundary application; validate it under maximum modulation/voice load.

**Do not use CC0/CC32 to trigger disk Bank loading.** With one map, Bank Select can be unsupported/ignored as documented. However, do not permanently remove the fields from protocol/file design: future multiple resident maps, more sounds, or pattern addressing could use them without loading disk audio. On interoperable MIDI input, define how nonzero CC0/CC32 affects subsequent PC—ignore them consistently, or reject unsupported banks explicitly. Never make the last arbitrary library folder change the receive map.

### Import and memory-full behavior

Default import should offer selected Instruments and show the **incremental decoded audio requirement** after deduplication. Calculate dependencies for every zone/velocity layer, both oscillators, all pads and protected alternatives; do not load only the keys heard during audition.

Provide three explicit collection operations: **Add selected**, **Replace selected slots**, and **Replace complete sound set**. The last is a deliberate edit operation with an assignment-impact preview; it is not the default consequence of selecting a collection in the browser. Preserve references by identity, and show how existing Track/Setup/PC-map assignments resolve.

When material does not fit, reject that import before destructive changes and offer fewer selections, freeing explicit Project objects, smaller rendered audio, or a supported streaming policy. Do not silently use MC-909-style first-that-fit loading for a gig set: partial collections can sound correct until the first missing note. If explicit partial import exists, report every omitted Instrument/sample and leave unresolved objects visibly unavailable.

**Transactional limits matter on 64 MB.** Preflight alone cannot guarantee rollback after an SD read error. Old and new full 60 MiB sets cannot both be staged in 64 MB. Use bounded selected imports that can retain the previous objects until commit. For complete replacement, either stage into available freed space with a recovery manifest/verified disk snapshot, or perform an explicitly blocking unload/load with a documented recovery path. Do not promise seamless atomic full-project swaps without proving peak memory and rollback behavior.

The repository's audio callback rules remain binding: SD reads, decoding, allocation and reference-graph preparation happen outside it. Only prepared handles/state swaps cross into audio execution. This does not require bulk sample audio to traverse the frontend SPI link. ([W1](https://github.com/pmorgantech/WaveX/blob/main/docs/architecture.md))

### Purge, save and the five everyday workflows

Default **Free audition cache** should remove temporary browser audio only. **Remove unreferenced Project samples** should retain dependencies of every working Instrument, every protected alternative and any direct sample users. Instruments remain roots even if no Track currently references them. If an Instrument-removal tool is offered, keep Instruments referenced by Tracks, Setups, PC-map entries and any pattern locks/future sound selections. Present unassigned, unmapped candidates for review rather than equating them with rubbish.

Avoid an arrangement-only optimizer as the default. Never drop multisample keys/velocity layers merely because the sequencer has not played them. Keep memory compaction separate; it moves allocation without altering musical identities. Do not compact storage referenced by active voices without safe relocation/handle discipline.

| Task | Proposed WaveX workflow | Task-action target |
|---|---|---:|
| Sample to playable sound | Load/record → Create Instrument → choose root/note mode → assign Track | 3–4 |
| Drum kit | New Instrument/Pads mode → select multiple samples → assign pads/chokes → save/export | 4 plus edits |
| Multisample | New Instrument/Keys mode → import samples → assign root/range/velocity zones → preview → save/export | 5 plus mapping |
| Save work | Save Project; portable save includes required audio and all working Instruments | 1 after destination exists |
| Prepare gig | Load Project → dependency/memory check → verify Setup/PC map → save/test complete set | 4 preparation stages |

These targets are proposals for WaveX's touchscreen/softkeys, not measured competitor button counts. The fast path should hide unnecessary empty slots while exposing memory cost and sharing only when those facts affect a decision.

### Concrete change from the current proposal

Retain Project → Tracks/Patterns/Songs/Scenes plus Sample and Instrument Pools. Retain up to 128 Instruments. Replace **“Pool slots equal the open Bank; loading Bank replaces all and loads every sample”** with **“Project owns working Instruments; `.wxb` imports/exports optional collections; only selected dependencies are loaded; PC maps to prepared resident Instruments.”** Add stable IDs, explicit shared-edit/duplicate behavior, and dependency-aware memory accounting before adding more live containers.

This keeps the existing architecture recognizable and solves the overlap without discarding useful library interchange.

## 5. Evidence gaps and what should not be treated as verified

The comparison identifies rather than invents missing capacities and behavior. Important gaps are original S900 object ceilings; original S3000 exact limits; complete S-770 MIDI data; Emax II numerical limits/full load semantics; model-specific general OOM rollback on many legacy machines; and exact current MPC 3 streaming categories/caps. Obtaining the relevant full manual editions or testing hardware would close these gaps. No load-time “instant” assertion here implies uninterrupted held voices unless the source explicitly discusses that behavior.

Several instrument notes lack independent user-complaint evidence. They explicitly say so; manufacturer warnings are identified as primary workflow evidence, not public sentiment. The representative forums establish recurring confusion in particular Elektron discussions, not prevalence across all users. The optional sampler families would add breadth but are not needed to justify the recommended separation.

## 6. Sources

Sources were located through Exa searches and then read as manual/review text where available. Many large manuals' text extraction was bounded; section-specific facts and explicit gaps above reflect that limitation. Page numbers are printed manual pages when given, not necessarily PDF viewer page numbers. Source-linked factual paragraphs are paraphrases except for the two short MIDI quotations.

### Akai — primary unless labeled review

- **A1:** [S900 owner's manual](https://s900fx.com/resources/Akai-S900-Owners-Manual.pdf). Definitions; Edit Program; Disk; Specifications. P, archived manufacturer manual.
- **A2:** [S950 owner's manual](https://www.firstpr.com.au/rwi/smem/akai-manuals-2006/S950Manual.pdf). Overview; Edit Program; Disk; MIDI. P.
- **A3:** [S1000 software 2.0 manual](https://www.firstpr.com.au/rwi/smem/akai-manuals/S1000-V2.0-Manual.pdf). Introduction; Select Prog; Edit Prog; Disk operations. P.
- **A4:** [S3000XL owner's manual](https://archive.org/stream/S3000XL_owners_manual/S3000XL_owners_manual_djvu.txt). Features; How it works, pp.19–20; Multi; Load Mode, pp.217 onward. P, OCR archive.
- **A5:** [S5000/S6000 manual](https://www.platinumaudiolab.com/free_stuff/manuals/Akai/akai_s5000_s6000_manual.pdf). Structure pp.23–27; Load pp.29–36; Multi; Program List/Purge; Convert Old Multi; Renumber/known MIDI issues; Virtual Samples. P. Reviewed edition identifies v1.21 sections; [v2.10 supplement](https://www.firstpr.com.au/rwi/smem/akai-manuals-2006/S56V210E.pdf) adds sorting/compatibility changes.
- **A6:** [Z4/Z8 manual](https://platinumaudiolab.com/free_stuff/manuals/Akai/akai_z4_z8_manual.pdf). Loading p.18; Program Mode p.48 onward; Multi pp.67–73; Save; Utility memory p.92; Specifications. P.
- **A7:** [MPC60 version 3.1 manual](https://archive.org/stream/synthmanual_MPC60_V3.1_owners_manual/MPC60_V3.1_owners_manual_djvu.txt). Changes from previous versions; Programs; Disk saves. P, Roger Linn Design manual. Original behavior is described retrospectively within this document.
- **A8:** [MPC3000 manual](https://www.mpcstuff.com/content/MPC%5FManuals/MPC3000%5Fmanual.pdf). Features; differences from MPC60; Programs/Sounds; Disk. P.
- **A9:** [MPC2000XL manual](https://www.mpcstuff.com/content/MPC%5FManuals/MPC2000XL%5Fmanual.pdf). Features; MIDI/sequence selection; Sampling; Programs; Purge, printed p.119. P. [Purge text mirror](https://www.manualsdir.com/manuals/720739/akai-mpc-2000xl.html?page=129) shows PDF/display p.129.
- **A10:** [MPC4000 reference manual](https://www.mpcstuff.com/content/MPC_Manuals/MPC4000_manual.pdf) and [User Guide](https://c3.zzounds.com/media/MPC4000E-bc91639d3a67edab5d014f8fc6ae00fe.pdf). Sound construction; Multi; Programs; memory/defragment; Save/Load. P. Edition pagination varies; section names used instead of mixing page numbers.
- **A11:** [MPC X/Live/Live II/One/Touch v2.9 guide](https://cdn.inmusicbrands.com/akai/ds/MPC%20Firmware/MPC%20X%2C%20MPC%20Live%2C%20MPC%20Live%20II%2C%20MPC%20One%2C%20MPC%20Touch%20-%20User%20Guide%20-%20v2.9.pdf). Concepts; Programs; Browser; Sample Pool; Save. P.
- **A12:** [Akai: Receive Program Changes](https://support.akaipro.com/en/support/solutions/articles/69000858922-akai-pro-mpc-series-how-to-set-up-the-mpc-to-receive-program-changes). Preferences MIDI/Sync targets. P support article; confirm applicability in the installed build.
- **A13:** [Akai: Low Memory](https://support.akaipro.com/en/support/solutions/articles/69000866055-akai-pro-mpc-series-low-memory). Hardware RAM and sampled-program memory. P support article. Later hardware entries are not transferred to original Live/One/X.
- **A14:** [Loading MPC2 Projects in MPC3](https://support.akaipro.com/en/support/solutions/articles/69000873048-mpc-series-loading-mpc2-projects-in-mpc3). Track/program unification and shared-program import routing. P.
- **A15:** [Saving/Loading Drum and Keygroups, desktop/standalone](https://support.inmusicstore.com/en/support/solutions/articles/69000878402-akai-pro-mpc-series-saving-loading-drum-and-keygroups-in-mpc-desktop-standalone). XPM versus XTD/XTY/TrackData. P.
- **A16:** [Sound On Sound: S6000/S5000](https://www.soundonsound.com/reviews/akai-s6000-s5000). Disk audition and virtual samples. R, January 1999.
- **A17:** [Sound On Sound: Akai Z8](https://www.soundonsound.com/reviews/akai-z8). Large piano loading measurement. R.
- **A18:** [Akai MPC3 FAQ](https://support.akaipro.com/en/support/solutions/articles/69000857771-mpc3-faq). Streaming and architectural features. P support article; some availability statements are historical rather than current global version status.

### Roland

- **R1:** [S-50 owner's manual, v2.0](https://cdn.roland.com/assets/media/pdf/S-50_OM.pdf). Introduction; Basic Course; Patch/Tone; Disk. P, scanned; limited extraction.
- **R2:** [S-330/S-550 Basics](https://cdn.roland.com/assets/media/pdf/S330_550Basics.pdf), Introduction and Performance Disk. P supplement. [S-550 manual](https://cdn.roland.com/assets/media/pdf/S-550_OM.pdf), v1.1. P.
- **R3:** [S-760 Supplemental Manual](https://www.sgroup.ca/archive/docs/S760_Supplemental_Manual.pdf). Memory p.3; Architecture p.4; Loading p.5; Performance/save p.6; Dump p.7; corrections p.10. P.
- **R4a:** [S-770 owner's manual](https://cdn.roland.com/assets/media/pdf/S-770_OM.pdf). P; primary extraction insufficient for all claims.
- **R4b:** [Music Technology S770 review, June 1990](https://www.muzines.co.uk/articles/roland-s770/388) and [August sampling installment](https://www.muzines.benhall.co.uk/articles/roland-s770/412). R; RAM and hierarchy. Not presented as a manufacturer capacity specification.
- **R5:** [MC-505 manufacturer's manual mirror](https://www.polynominal.com/roland-mc505/Roland-mc505-manual.pdf). Overview; Patch/Rhythm; patterns; MIDI. P, limited scanned extraction. [Service-manual specifications](https://sounds.martinjanus.com/files/rolandmc505/MC-505_groovebox_SM.pdf) and [Roland overview](https://static.roland.com/assets/media/pdf/MC505FX.PDF) corroborate counts. P.
- **R6:** [MC-909 owner's manual](https://cdn.roland.com/assets/media/pdf/MC-909_OM.pdf). Memory p.19; Sampling; Sample List/Load/Erase pp.115–124; System startup load settings. P.
- **R6b:** [Roland: Saving Samples and Patches for Auto Load](https://support.roland.com/hc/en-us/articles/201926599-MC-909-Saving-Samples-and-Patches-for-Auto-Load). P.
- **R7:** [MV-8000 Loading Patches Workshop](http://cdn.roland.com/assets/media/pdf/MVWS02.pdf). Parts, Project library, import destinations and RAM. P.
- **R8:** [MV-8800 Getting the Most from Sample RAM](http://cdn.roland.com/assets/media/pdf/MV8800WS08.pdf). Resident unused material and Optimize. P; [Sampling Workshop](http://cdn.roland.com/assets/media/pdf/MV8800WS03.pdf) describes broader sampler/sequencer. P.
- **R9a:** [SP-404MKII Banks and Projects](https://static.roland.com/manuals/sp-404mk2_reference/eng/17805074.html). P.
- **R9b:** [SP-404MKII version 5 reference](https://static.roland.com/assets/media/pdf/SP-404MK2_v5_reference_eng03_W.pdf). Organization, pad modes, Projects, Import/Export, MIDI settings. P.
- **R9c:** [SP-404MKII version 4 MIDI implementation](https://static.roland.com/manuals/sp-404mk2_reference_v4/en-US/8010996378593163.html). PC-to-pattern/channel example. P; edition explicitly distinguished from v5 prose.
- **R10a:** [MC-707 reference](https://static.roland.com/assets/media/pdf/MC-707_Reference_eng02_W.pdf). Project/sample management pp.17–19; Track/Sound Source p.20 onward; Scenes p.36; Looper Optimize p.55; errors. P.
- **R10b:** [MC-707 update notes](https://static.roland.com/assets/media/pdf/MC-707_update_eng09_W.pdf). Scene extensions and imports. P.
- **R10c:** [MC-707 MIDI chart](https://static.roland.com/assets/media/pdf/MC-707_MIDIImpleChart_eng03_W.pdf). Scene/Clip targets. P.
- **R11a:** [MC-101 reference](https://static.roland.com/assets/media/pdf/MC-101_Reference_eng01_W.pdf). Overview; tracks/clips; Project/SD sound import. P.
- **R11b:** [MC-101 update notes](https://static.roland.com/assets/media/pdf/MC-101_update_eng07_W.pdf). Scene bank and MIDI changes. P.
- **R11c:** [MC-101 MIDI chart](https://static.roland.com/assets/media/pdf/MC-101_MIDIImpleChart_eng03_W.pdf). Scene/Clip target channels. P.
- **R12:** [JV-1080 MIDI sequencing supplement](https://static.roland.com/assets/media/pdf/Jv1080sq.pdf). Terminology, Performance and bank selection. P, hardware supplement; not the software-emulation manual.
- **R13:** [XV-5080 hardware owner's manual](https://static.roland.com/assets/media/pdf/XV-5080_OM.pdf). Features, group tables, Performance and MIDI selection, sample playback. P; specifically excludes software-emulation bank-file semantics.
- **R14:** [FANTOM 6/7/8 Quick Start](https://static.roland.com/assets/media/pdf/FANTOM-6_7_8_eng02_W.pdf). Tone/Zone/Scene/group/song/Scene Chain definitions. P.

### Elektron

- **E1:** [Octatrack manual OS 1.40A](https://www.elektron.se/wp-content/uploads/2024/09/Octatrack-User-Manual_ENG-OS1.40A_220204.pdf). Data structure §4; Projects/memory §8; Banks/Parts/Scenes §10; MIDI §8.7. P, MKI edition; do not mix MKII pagination.
- **E2:** [Digitakt manual OS 1.52A](https://www.elektron.se/wp-content/uploads/2025/07/Digitakt-User-Manual_ENG_OS1.52A_250708.pdf). §5; Patterns/Kits/Sounds/Samples §9; locks §10; sample and MIDI management §15. P.
- **E3:** [Digitakt II manual OS 1.15A](https://www.elektron.se/wp-content/uploads/2025/07/Digitakt-2-User-Manual_ENG_OS1.15A_250708.pdf). Data structure §5; playing/MIDI §8; preset/Kit/pool §9; Project/Samples §14. P.
- **E4:** [Analog Rytm MKII manual OS 1.72](https://elektron.se/wp-content/uploads/2025/01/Analog-Rytm-MKII-User-Manual_ENG_OS1.72_250130.pdf). Project §9; Kits/Sounds §10; locks §11; samples/MIDI §14. P.
- **E5:** [Analog Four MKII Quick Guide](https://www.elektron.se/wp-content/uploads/2024/09/Analog-Four-MKII-Quick-Guide_ENG_211028.pdf). Data structure §3. P.
- **E5b:** [Earlier Analog Four/Keys manual, Kits and Sounds](https://www.manualsdir.com/manuals/657161/elektron-analog-four.html?page=22). Copy relationship and pool rationale. P manual mirror; generation named, not treated as MKII capacity authority.
- **E6:** [Syntakt OS 1.30 manual](https://elektron.se/wp-content/uploads/2024/10/Syntakt-User-Manual_ENG_OS1.30_241016.pdf). §§5–8, 10–13. P. Later OS manuals were found but are not silently substituted for this defined scope.
- **E7:** [Sound On Sound: Octatrack DPS1](https://www.soundonsound.com/reviews/elektron-octatrack-dps1). Parts/Scenes and usability. R, 2013-era review, not OS1.40A errata.
- **E8:** [Sound On Sound: MKII Analog Four/Rytm/Octatrack](https://www.soundonsound.com/reviews/elektron-mkii-analog-four-analog-rytm-octatrack). Performance controls. R, 2018.

### E-mu

- **M1:** [Emulator II+ owner's manual](https://synthark.org/resource/emu/EmulatorII+_OwnersManual.pdf). OS3.1 and 2.3 stated on cover; Bank/Voice/Preset pp.21–23; disk/preset procedures. P.
- **M2:** [Emulator III reference manual](https://synthmania.com/wp-content/uploads/2020/06/EmulatorIII_User_Guide.pdf). Basics; Master Memory table; MIDI Load Bank; Preset Management. P.
- **M3:** [Emax manual](https://vintagesynth.com/sites/default/files/2017-05/EmaxManual.pdf). Bank/Voice/Preset basics, Disk Archives, Load Preset. P.
- **M4:** [Emax II operation manual transcript](https://usersmanualguide.com/emu/musical-instrument/emax-ii/user-manual/1c3ds). Basics pp.11–16; Preset Management pp.105–112; Multitimbral Banks p.203 onward; accessible text mainly contents, so capacities are not asserted. P, incomplete accessible extraction. [Manual listing](https://angelspit.net/emax/emax2_manuals.html) and [secondary hosting page](https://www.easymanua.ls/e-mu/emax-ii/manual) were also located; auto-generated specifications were not treated as primary facts.
- **M5:** [EOS 4.6 manual](https://www.e-univercity.com/SynthGearDocs/ReOrg/E-Mu/Manuals/Emulator_EOS_Ultra/EOS%204.6%20-B.pdf). Basics/Bank; SoundSprint; Multisetups pp.65–71; MIDI pp.115–126. P. Hardware-dependent functions require applicable options.
- **M6:** [ESI-4000 operation manual](https://www.deepsonic.ch/deep/docs_manuals/e-mu_esi4000_manual.pdf). Introduction; Bank/Presets; MIDI Mix and MIDI Load Bank pp.77–82; Sample/Preset management. P; ESI is not EOS.
- **M7:** [Morpheus manual](https://www.deepsonic.ch/deep/docs_manuals/e-mu_morpheus_manual.pdf). Master Program Change Map p.24; Midimap/Bank Select pp.29–37; Presets/Hyperpresets. P.
- **M8:** [Sound On Sound: E4XT Ultra](https://www.soundonsound.com/reviews/emu-e4xt-ultra). EOS interface, modulation, model capabilities. R, 1999.
- **M9:** [Sound On Sound: E5000 Ultra](https://www.soundonsound.com/reviews/emu-e5000-ultra). 4 MB base/128 MB maximum and hardware differences. R, November 1999.

### User experience and WaveX context

- **F1:** [Elektronauts: Tripped up by Parts logic again](https://elektronstaging.discoursehosting.net/t/tripped-up-by-parts-logic-again/14009). F, 2015; individual's save/state confusion.
- **F2:** [Elektronauts: Reload part doesn't change back to original sample](https://www.elektronauts.com/t/reload-part-doesnt-change-back-to-original-sample/82177). F, 2019; slot/recorder/Part discussion.
- **F3:** [Elektronauts: Sound Pool = Track Sound](https://www.elektronauts.com/t/sound-pool-track-sound/55480). F, 2018; sound/pattern/sample distinction.
- **F4:** [Elektronauts: Sounds vs Samples](https://elektronstaging.discoursehosting.net/t/sounds-vs-samples/70108). F, 2019; mistaken expectation of additional audio capacity. Also [Soundpool basics](https://www.elektronauts.com/t/soundpool-basics-help/51201).
- **W1:** [WaveX canonical architecture](https://github.com/pmorgantech/WaveX/blob/main/docs/architecture.md), read 7 October 2026, document dated 2 July 2026. Product vision, audio callback rules, streaming/RAM, memory and persistence gaps. Project repository, not manufacturer evidence for competitor devices.
- **W2:** Supplied `esp32-p4_technical_reference_manual_en_copy.pdf`, scratch copy `project_sources/01-esp32-p4_technical_reference_manual_en_copy.pdf`. Cover/About this Document: Technical Reference Manual Pre-release v0.1. Hardware context only.
