# Changelog

All notable changes to WaveX are documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

Frontend (ESP32-P4) and backend (Daisy Seed) firmware share a single version
number, defined in the root [`VERSION`](VERSION) file. See `AGENTS.md` for the
versioning and release process.

## [Unreleased]

### Added

- EII and DSS-1 playback share a voice cap sized to the Daisy's callback
  budget (`WAVEX_CLOCKED_VOICE_BUDGET`): two EII notes, three DSS-1 notes, or
  one EII and one DSS-1 at once (a stereo note counts twice). Measured
  2026-12-19: the worst admitted mix peaks at 69.2% of the block (two EII at
  +7 semitones beside six Held voices); four DSS-1 reached 71.0%, so the cap
  admits three. A further note
  steals the oldest EII or DSS-1 note in its steal scope, release tails
  first; notes in other modes are never stolen for it. The Osc page shows
  the limit next to the playback mode. Accurate rendering is kept rather than
  a cheaper Held approximation; a faster backend can raise the budget.

- Process lists its operations in one scrolling list grouped by machine
  (Edit, Mirage, Emulator II, Emax, DSS-1) instead of stepping through them
  with `< Operation` / `Operation >`. Turn the encoder or tap to choose, then
  click the encoder or press Process. A running job shows a spinner, a
  progress bar and its percentage.

- Daisy runs a sequencer context: a PendSV handler at priority 7, below the
  audio interrupt, which the callback pends after each block (roadmap 2.S
  S2). It prepares the next block one block ahead into a two-slot ring in D2
  SRAM. It carries no sequencer work yet, so playback is unchanged. The
  `SEQCTX [RESET]` console verb reports its runs, cycles, callback + context
  cycles per period, late and skipped blocks and its feedback queue.
  Profiling images print the same as a `seq_context:` line every 5 s, and
  `callback_performance.py` now bands the gate on callback + context and
  blocks it on any late or skipped block.

- EII playback (Voice → Osc → Playback... → EII, `PLAYBACK 3`). Each note runs
  on its own 10 MHz / N DAC clock, so pitch and bend step by integer divisors
  (about 5 cents near the root). Every DAC edge is a band-limited step. The
  S3528 reconstruction filter sits at 0.45 of the sample's recorded rate and
  does not follow pitch, so notes below the root keep their images. The
  DOC32 step engine now serves any clock with up to two edges per host frame;
  DOC32 output is unchanged. Notes are capped by the shared EII/DSS-1 voice
  cap (see above); uncapped, eight EII voices played well above their root
  overran the audio callback (screened 2026-12-12, HV-043j).

- DSS-1 playback (Voice → Osc → Playback... → DSS-1, `PLAYBACK 4`–`8`). Each
  note runs on its own 32 MHz / N clock, limited to 64 Hz–64 kHz, with no
  reconstruction filter; the Voice's SVF or Ladder stands in for the
  NJM2069. The picker's DSS-1 rows set the DAC resolution to 12, 10, 8, 7 or
  6 bits, truncating each level as the DSS-1's HC08 does. The resolution is
  saved with the playback choice and applies at the next note. Notes are
  capped by the shared EII/DSS-1 voice cap; uncapped, eight DSS-1 voices at
  the 64 kHz clock peaked at 89% of the callback budget (HV-043k).

- Daisy profiling builds time the sequencer's stages as separate profiler
  zones: `seq_drain`, `seq_commands`, `seq_tick`, `seq_arp`, `seq_gates`,
  `seq_admit` and `live_observe`. They are the baseline for moving the
  sequencer out of the audio callback (roadmap 2.S S1); normal images are
  unchanged.

- Process keeps the original and the processed copy resident as an A/B
  pair: slot 0 on the Process page offers Hear original / Hear processed,
  which swaps the zone's binding for the next notes. Undo from either
  version returns to the original and drops the copy. Copies are named
  `<source> <operation>` (for example `kick Mirage`), which Save offers as
  the file name. Swapping does not stop playback; publishing a process no
  longer makes the retirement collector stop every Track either. The bound
  copy stays editable (trim, loop) for the life of the pair; the original
  stays locked as the Undo point.

- Process offers DSS-1-inspired captures with the DSS-1's reduced DAC
  resolutions: 32 kHz with the 12-bit word cut to 10, 8, 7 or 6 bits by
  dropping its low bits.

- `DEADLINE [RESET]` Daisy console verb, all builds: a link-time wrap of
  the audio DMA interrupt reports whole-interrupt cycles (`svc`,
  `svc_max`, events at 90% of the block budget), how late the interrupt
  started and how much headroom the transmit DMA had left, both in DMA
  frames, blocks missed, and SAI underrun, overrun and frame-sync errors.
  An underrun at the codec was invisible before. Idle 15k cycles, 45 of
  48 frames of slack.

- `VMAPCOST <track mask>` Daisy console verb: main-loop cycles of one
  voice-map republish of those Tracks, the work a filter or envelope CC
  costs per pass. An 11-key Track measured 110k cycles (229 µs), an empty
  Track 21k.

- Daisy `STREAM` console verb reports `reads`, `read_avg_us` and
  `read_max_us`: the streaming refill reads of the current or last stream.

- `LINKWAIT [RESET]` Daisy console verb: how long received link bytes
  wait for the main loop (UART interrupt to pickup) and how long a queued
  frame waits for its DMA start, as count, mean and max in microseconds.
  `scripts/bench_link_wait.py` reports it for idle, SD-streaming and loaded
  phases under ESP32 UI traffic.
- `scripts/elf_layout_diff.py` compares two Daisy ELFs: per-section size
  change and symbol shifts, whether code behind the I-cache (QSPI, D2)
  moved, whether ITCM 8-byte fetch alignment changed, and (`--callees`)
  which cross-region callees moved. Run it with every callback A/B.
- `scripts/bench_transport_start.py` toggles sequencer transport play/stop
  against an idle phase and reports `callback_budget` windows for each.
- `scripts/bench_ab_rounds.sh` runs callback A/B rounds: flashes each
  profiling image by DFU, then the stereo-channel, envelope and (with
  `TRANSPORT=1`) transport benches. It stops after a second DFU failure,
  since only a power cycle clears a stuck QSPI erase.

### Changed

- Load on Project Files and Pattern Files now opens a list of the saved
  files (Cancel / Load, `NAV_A` one file, `NAV_B` a page) instead of asking for
  a typed name; the usual unsaved-changes or confirm question follows the
  choice. The browse protocol gains `Projects` (`.wxp`) and `Patterns`
  (`.wxpat`) filters, which list files only.

- Sample Record, Samples (Memory and Card), the sample picker, Sample Edit,
  Review, Patterns, Songs, Tracks, Polyphony and Preset Edit follow the
  navigation conventions (stage G, the last page stage). Sample Record,
  Polyphony and Tracks walk their fields with `NAV_A` and change them with
  `NAV_B`; Sample Edit's `NAV_A` chooses the parameter and `NAV_B` changes
  it, zoom is a new last parameter, Loop, Snap, Gain and Check Seam join the
  normal row with Save and Save as..., and Shift holds only Reset. Memory and
  the Card browser lose Previous / Next (`NAV_A` walks, `NAV_B` pages),
  Unload and Refresh stay on Shift, and the pickers and Replace prompts put
  Cancel in slot 0 and the commit in slot 5. Preset Edit loses its `< Ref` /
  `Ref >`, `< Field` / `Field >` and `Value -` / `Value +` pairs: `NAV_A`
  picks the field, `NAV_B` changes it, a push moves to the next ref, and
  Change Voice... moves to the normal row with Remove ref on Shift. Patterns
  and Songs put Launch and Apply in slot 5 with Songs and Patterns as
  normal-row links; Polyphony is Revert (4) / Apply (5); Tracks' Assign...
  is slot 5. Sample Record's To Voice replaces Save once saved, so its Shift
  row is empty. Songs' Move up / Move down remain on Shift.

- Perform, Arp, the Mixer, Save Sample As and the settings pages follow the
  navigation conventions (stage F). On Perform `NAV_A` walks the fields
  (cutoff, resonance, envelope, Track, and now Octave and Semi) and `NAV_B`
  changes one; the `< Param` / `Param >`, `Value -` / `Value +`, `Oct` and
  `Semi` keys are gone, Arp On/Off and All Off move to the normal row (All Off
  is still one press) and the Shift row is empty. Arp is walked and changed the
  same way. On the Mixer `NAV_A` chooses the strip and `NAV_B` its level or pan;
  the `Level` / `Pan -/+` and `< Slot` / `Slot >` keys are gone and Scenes is a
  view with a panel of eight slots (Recall, Store, and Clear... on Shift). The
  Save page's `Use Trim/Loop/All`, gain, fades and reverse keys become four rows
  chosen with `NAV_A` and changed with `NAV_B`, a push or a tap, with Review copy
  on the normal row and the commit in slot 5. The Display, MIDI, System and
  Calibrate pages lose Edit / Done: `NAV_A` walks the rows, `NAV_B` changes the
  value and a push flips a two-value row; MIDI loses `Use Host` / `Use Device`.
  Pots drops `< Pot` / `Pot >` (Start/Verify/Save is slot 5, Disable is on
  Shift), the USB import page drops Previous / Next (`NAV_B` turns the pages) and
  Diagnostics drops `< Page` / `Page >` for either encoder or a numbered strip.

- The Voices, Presets and Banks grids, Bank Files, Projects and Pattern Files
  follow the navigation conventions (stage E). `NAV_A` walks one slot and
  crosses the 16-slot pages; `NAV_B` moves a whole page to the same cell (a
  row of four in Assign's Track picker); a push of either encoder opens the
  focused sound or Preset, offers the import on an empty slot or toggles the
  selection. The `Page n/8` key is gone, replaced by a strip of page numbers
  under the cards for touch. Assign drops `< Track` / `Track >`; the picker
  with preview drops `Page >`; Bank Files drops `Open name`, `Previous 20`
  and `Next 20` (`NAV_B` pages the list). Common actions move to the normal
  row: New Keys... and New Kit... (Voices), New... and Save as Bank...
  (Presets) and New... and Save as Bank... (Banks). Shift holds only the rare
  or destructive ones (Copy/Move... and Remove..., New from Voice..., Rename...,
  Remove... and Import..., Replace all..., Clear all... and Save copy...), and
  every prompt, picker and the Project and Pattern file pages have an empty Shift
  row. The commit is slot 5 throughout: Assign... / Import..., Add selected,
  Save (Projects) and Save copy (Pattern Files); Confirm moved from slot 1 to
  slot 5 on Project and Pattern Files. Load on those two pages still takes a
  typed name (listing them needs a new browse filter on the Daisy).

- Steps, Locks and Notes follow the navigation conventions. On the Steps
  grid `NAV_A` walks the step and `NAV_B` walks the Track row (the pad row on
  a kit Track), so the `< Tracks` / `Tracks >` and `< Pads` / `Pads >` keys
  are gone; either push toggles the step. The normal row is Steps n-m · Mute
  · Solo · Locks · Patterns · Notes: Mute, Solo and Locks no longer need
  Shift, and the Play / Stop / Arm key is gone because PLAY_STOP starts and
  stops the sequencer from every page. Shift holds only Clear row... and the
  Clock INT / MIDI toggle. The Clear row prompt puts Cancel in slot 0 and
  Confirm in slot 5 (it was slot 2) and its Shift row is empty. In Locks
  `NAV_A` still walks the step; `NAV_B` turns the lit card (LOCK SLOT,
  PARAMETER or VALUE) and a push moves the light. The row is Grid · Clear
  lock, with no `< Lock` / `Lock >`, Play / Stop or Shift copy. Notes
  has no normal-row keys: `NAV_A` walks the step, `NAV_B` changes the lit
  card (Lane, Note, Velocity, Gate, and new Mode and Quantize cards that
  replace the cycling `Mode:` and `Quant:` keys), and a push moves the
  light. Clear lane is the Shift row's only key.

- Map, Pad Sound and the card picker follow the navigation conventions. On
  Pad Map and Key Map `NAV_A` walks the pads or zones; `NAV_B` changes a
  pad's choke group, or jumps a page of 8 zones on Keys; either push
  auditions or opens Choose sample. The Previous / Next, Previous 8 / Next
  8, `< Pad` / `Pad >` keys and the Actions overlay are gone: Sound and
  Process (Pads), Audition and Process (Keys) are on the normal row, Apply
  and Revert take slots 5 and 4 while ranges are staged, and Shift holds
  only Rename..., Save copy..., Clear pad / zone and the New drum kit... /
  New keys... actions. The Samples overlay is driven by the encoders (`NAV_A`
  one Pool sample, `NAV_B` a page of 8, push toggles or assigns) and gains
  **Assign**. Every prompt puts Cancel in slot 0 and Confirm in slot 5
  (Save copy's name sheet had it in slot 1). Pad Sound chooses the pad with
  `NAV_A` (a PAD card shows it) and changes the highlighted field with
  `NAV_B`; a tap on a card moves the highlight. The card picker behind From
  card is walked by both encoders (`NAV_B` a page of rows); a push is Use
  sample / Open folder, in slot 5 beside Cancel in slot 0, with an empty
  Shift row. Samples → Card and Voice import now also walk with `NAV_A`, and
  lose their Previous / Next keys.

- The Voice editor follows the navigation conventions. `NAV_A` walks the
  parameters and `NAV_B` changes the focused one on every stage; the Edit
  mode and the `< Param`, `Param >`, `Value -`, `Value +`, `< Env`,
  `Env >`, `< Slot`, `Slot >`, `< LFO`, `LFO >`, `< Tag` and `Tag >` keys
  are gone. Env gains an ENV selector row like Mod's SLOT and LFO's LFO (a
  tap on the envelope pane also moves to the next one). Every stage's
  normal row is Key Map, its own actions, Revert and Apply, so Apply,
  Revert, Key Map and Polyphony no longer need Shift, and the Shift row is
  empty. Playback is chosen from a Playback picker (Osc → Playback..., or
  push the encoder on Osc) listing all nine modes with a description and,
  for EII and DSS-1, the note limit; it replaces the `Use <mode>` and
  `Use N-bit` cycling keys. The picker shares a new list component with
  Process.

- Pushing either navigation encoder now works on the Voice editor stages
  (enter or leave value editing), Voice Tags (toggle), Notes and Sample
  Record (next field), Bank files (open) and USB import (choose). The panel
  delivers both pushes as a button press, which these pages ignored. The UI
  design brief now records the navigation conventions: `NAV_A` chooses,
  `NAV_B` changes, either push opens or runs, Shift holds only rare actions,
  and long choices are pick lists. Pages adopt them stage by stage (roadmap,
  "Menu navigation redesign").

- The Daisy sequencer context now owns the transport (roadmap 2.S S3). It
  drains the sequencer commands, ticks the scheduler and Pattern exchange,
  and prepares each block's triggers, Stop/seek/Pattern-change cleanup, mute
  mask and mixer-recall timing one block ahead of the audio. The callback
  applies the prepared block; it no longer reads the scheduler. The context
  still runs synchronously at the end of the callback, so nothing runs
  concurrently yet. Transport commands and Pattern edits take effect one
  block (1 ms) later. MIDI clock follow and clock out are compensated for the
  lookahead, so external sync keeps its alignment, and live recording still
  places notes where they sounded. Sequenced triggers, gate ends and cleanup
  are unchanged; a host differential test checks them against the old
  callback derivation.

- DSS-1-inspired Process recipes sample through the DSS-1's fixed 20 kHz
  input low-pass (modelled as a 4-pole Butterworth; its order is not
  documented) instead of a brick wall at the recipe's Nyquist. 32, 24 and
  16 kHz captures now alias as the hardware does. Process adds the 48, 24
  and 16 kHz rates. Modelled input filters keep 16 taps of the pre-ringing
  that band-limiting adds; the Mirage CEM3328 model shifts by under 0.15 dB.
- The Emax-inspired Process recipe codes like the E-chip: closed-loop
  log-DPCM (AM6072-law levels into a leaky accumulator, 0.9805 / 0.4375 as
  ConvertWithMoss decodes it) through the 12-bit DAC, sampled through a
  modelled RF5609 7th-order elliptic at 0.45 of the rate. The result is
  peak-normalized, like EII prep. Process also offers the Emax's other
  8 MHz/N rates: 10, 15.625, 20, 31.25 and 41.667 kHz. The constants and
  the filter's cutoff are fitted or assumed, not documented.
- Mirage DOC32 playback renders each DAC step band-limited at its exact
  time instead of averaging the held level over each output frame. The
  DAC's ultrasonic images no longer fold into the audible band: a 5 kHz
  tone's image at 13.6 kHz fell from −26 dB to below −85 dB. Response is
  flat to 15 kHz and −1.8 dB at 20 kHz; DOC32 voices lag the other playback
  modes by 8 frames (0.17 ms).

- EII prep follows the Emulator II's hardware path (service manual; the
  open-source eii-emu, emu2utils and ConvertWithMoss): 27,778 Hz (was
  27,700, 4.8 cents flat), the S3528 7th-order elliptic input filter at
  12.5 kHz instead of a brick wall, and closed-loop DPCM: the 8-bit
  mu-255 DAC codes the error of a 50/51 leaky integrator, whose output is
  the sound. Coding noise now follows the signal's slope (−1 dBFS tones:
  70 dB SINAD at 100 Hz, 33 dB at 10 kHz; plain mu-law was a flat 38.7 dB),
  and loud bright transients overload. Normalized output now reaches
  PCM16 full scale rather than 32124.

- The Mirage-inspired capture recipe samples through a model of the
  Mirage's CEM3328 input filter (four poles at 15 kHz, the input filter
  fully open) instead of a brick wall at Nyquist: −6.4 dB at 10 kHz, and
  content above 14.7 kHz aliases as far as that filter lets it (−12 dB
  just above Nyquist instead of −64 dB). The filter's continuous-time
  response is folded into the capture kernel, which equals running it at
  unlimited oversampling.

- Capture recipes (EII prep, Emax, DSS-1, Mirage) blend between the
  resampler's two nearest filter phases instead of using the nearest one.
  The resampler alone measured 70 dB SINAD at 1 kHz and 50 dB at 10 kHz, so
  the 12-bit recipes behaved like ~9-bit converters above 1 kHz; it now
  measures ~94 dB (the PCM16 floor) at every tested frequency, and a −1 dBFS
  tone through the Emax or DSS-1 recipe reaches the 12-bit ideal of 73 dB.
  Offline processing costs two filter dot products per output sample instead
  of one.

- The Mirage-inspired capture recipe records at 29,412 Hz, the
  musician's manual's default 34 µs sample period and the DOC32 scan
  rate, instead of 30,000 Hz. A Mirage-recipe sample played in DOC32
  mode no longer skips a source frame about 574 times a second at its
  root note (side tones were −29 dB on a 1 kHz tone, −13 dB at 5 kHz).
  Its 8-bit levels, and DOC32 playback's, stop at −127 like the chip,
  whose lowest code marks the end of a sample.

- Streaming refill reads land in their 8 KiB slot (and the prebuffer and
  loop-head buffers) at the file offset's position within a cache line, so
  FatFs' whole-sector middle starts on a line boundary and skips the SD
  alignment bounce added for unaligned buffers. A 44-byte-header 16-bit
  stereo stream drops from 1,904/1,833 µs to 1,596/1,551 µs per refill read
  (two files, matched images, A-B-A); bounces fall from about 2.3 to one per
  read (FatFs' own tail sector). One cache line of slack per buffer, 128 B
  of AXI SRAM.

- The Daisy's sine and `exp2f` lookup tables (`sinTable_f32`,
  `__exp2f_data`, 2,384 bytes) are copied into DTCM instead of ITCM;
  `arm_sin_f32` and `exp2f` stay in QSPI. ITCM use drops by 2,384 bytes
  with no measured callback change.
- `SequencerTransport::ApplyTransport` and `SequencerScheduler::Start`
  (1,544 bytes, run only on transport commands) move from ITCM to
  cacheable D2 SRAM via the new `WAVEX_CALLBACK_SRAM_CODE_NAMED`, placed
  after the existing D2 callback code so that code keeps its addresses.
  The worst transport play/stop block costs about 1,700 cycles more.
  Normal-image ITCM is 59,296 of 65,536 bytes after both moves (was 63,144).
- The audio callback tests the idle preview case (nothing published or
  active) inline instead of calling `VoicePreview::BeginBlock` in QSPI
  every block; the rest moves out of line as `BeginBlockSlow`. About 550
  cycles less per callback under the modulation bench.
- The Daisy QSPI `.text` starts on an 8 KiB boundary (one I-cache way), so
  size changes in the ITCM and D2 load images ahead of it no longer shift
  every QSPI function's cache set. Costs under 8 KiB of QSPI and measured
  about +680 cycles on its own (a different, fixed cache mapping); it makes
  callback A/Bs measure code rather than layout.
- `exp2f`, `arm_linear_interp_q31` (both per modulation route per voice
  per slice) and `arm_sin_f32` (per LFO) run from ITCM instead of QSPI
  (+416 bytes, ITCM 60,168 in the profiling image). Under eight routes per
  voice the modulation stage drops about 550 cycles, the callback average
  about 1,050 and its worst block about 4,800.
- The voice render loop's mix-buffer pointers are `__restrict`, letting
  GCC reorder two loads ahead of the buffer stores: `voice_render` about
  770 cycles lower (two matched runs with identical cached code layout).

- Both MCUs check each received inter-MCU frame's CRC once instead of
  twice: the frame scanner (UART) or `InspectFrame` (SPI) validates it, and
  the new `ParseValidatedUartPacket` repeats only the structural checks.
- The software link CRC uses a 256-entry table built at compile time
  instead of the bit-at-a-time loop. Boot logs time it against the bitwise
  reference over a 2,048-byte payload: ESP32 24,628 vs 247,687 cycles,
  Daisy 14,360 vs 123,233 (the Daisy still uses its CRC peripheral, 6,289).
- The Daisy computes inter-MCU frame CRCs on the STM32H7 CRC peripheral
  (`WAVEX_DAISY_UART_HW_CRC`, on by default). A boot self-test checks it
  against the software CRC over several lengths and alignments, logs both
  timings (`Link CRC: hardware; 2048 bytes hw 6285 cyc, sw 122902 cyc` on
  the bench) and falls back to software on any mismatch. A call that nests
  inside one already running also uses software. The ESP32 is unchanged.
- The modulation matrix scales route depth and pitch with precomputed
  reciprocals instead of dividing, removing its per-route `vdiv.f32`
  (up to 8 routes × 8 voices per event slice). Full-scale depth still maps
  exactly to ±1; other results can differ from the divide by 1 ulp. The
  matched A/B under eight routes per voice measured about
  1,060 cycles per callback saved (5.9% of the modulation stage).
- A Pattern change no longer cuts sequenced notes. A note with a gate keeps
  sounding across a Pattern launch or Song step and releases at its own end.
  A held (gate 0) note still ends at the boundary, and stop, seek, restart
  and Song end still cut everything. A Track muted or disabled in the new
  Pattern still goes silent.
- Gate ends follow swing: an end sits the same fraction into its swung step
  as it would unswung, so a full-step gate on a swung Pattern ends exactly on
  the next swung step. Micro offset still moves a note's start and end
  together.
- Pan and Pitch CCs no longer republish the sequencer voice map: they reach
  new notes through the live Track trims alone. Filter and envelope CCs mark
  their Tracks and the main loop republishes each once per pass, so a CC
  stream costs one map prepare per pass instead of one per message. The
  republish waits out a Voice load and a USB storage lease.

### Removed

- The Save-a-copy EII preparation path and the EII preparation tag. Process
  is the only EII conversion. The file-copy request rejects the old EII bit;
  sample sidecars and Project files reserve the tag's byte as zero, and files
  that still carry the tag no longer load (no legacy load, by decision
  2026-12-12). The `EiiResample` alias and `MuLaw::Prepare` are gone.

### Added

- Low sample memory warning. The heartbeat now carries the sample pool's
  total, free and largest-free bytes, and the bytes held by PCM that sample
  edits replaced (freed only once nothing plays). The header shows an amber
  MEM LOW pill on any page without a status of its own when free memory is
  under 10% or the largest free block is under 4 MB. It clears at 12% and
  5 MB. The Sample Process page says how much stopping playback would free.
  Debug STATE reports `memlow`, `memtotal`, `memfree`, `memlargest` and
  `memretired`.
- Clean up card (`MSG_CARD_CLEANUP_OP` / `MSG_CARD_CLEANUP_STATE`, 0x14/0x15,
  additive to protocol 26). A scan counts the save temporaries interrupted
  saves left anywhere on the card, and the partial WAVs (no RIFF/WAVE header,
  or a data chunk longer than the file) in the folders WaveX writes WAVs into,
  including a Bank's `banks/<name>/samples/`. A confirmation echoing the scan's
  token within 60 s deletes them, and a partial WAV's `.wxs` sidecar with it.
  `.old` backups stay with mount recovery. Each walk takes a new storage owner
  bit (`kCardCleanup`), so every other storage job, Pattern file and Voice op,
  and a new browser audition waits it out. System → Storage has a Clean up...
  softkey. The scan shows its counts and size, and Delete files (or Cancel)
  answers it. Leaving the page cancels a scan, but deleting that was already
  confirmed runs on. The Daisy bench verb `SDPATH CREATE <hex-path> <bytes>`
  makes a new zero-filled file of at most 4096 bytes, which
  `tests/hil/test_card_cleanup.py` uses to plant its fixtures.
- Daisy bench verb `CCBURST <param> <track> <count>` and
  `scripts/bench_cc_cost.py`, which time control changes in the main loop on
  Track 16 and put its Pan and Pitch back to centre afterwards
  (2026-11-29: a Pan or Pitch CC fell from about 14 to 10 us, peaks from
  196 to 120 us or less, with the coalesced republish).
- `scripts/bench_envelope_ab.py`: callback cost of held voices, live-note
  bursts and Track rebinds, plus inter-MCU link health over the run. On
  2026-11-27 it showed no measurable cost for the 2026-11-25 Daisy envelope,
  admission and hard-stop fixes, and no false UART stall flushes.
- Daisy bench verb `SEQBURST <op> <arg>` and `scripts/bench_row_sync.py`,
  which measure the callback cost of full-row Pattern edits after a launch
  (2026-11-27: up to 28.5% of the block budget for all 16 Tracks at once).
- SFZ round robin and random selection: `seq_length`, `seq_position`,
  `lorand` and `hirand`. Turns are counted per region per Track in the
  audio callback. Stateless resolvers such as preview play the first turn.
- `.wxv` zones carry the new selection fields (`choked_by`, `seq_length`,
  `seq_position`, `rand_lo`, `rand_hi`) through a wider zone stride.
  Files written before the change still read, with defaults that play as
  before.

### Fixed

- `make daisy-debug` links again. Sequencer work had pushed the SRAM debug
  image 4,448 bytes past its 16 KiB heap reserve; it now runs the Bank,
  Project and sample file storage code from ITCM, which that image had
  mostly free. The normal QSPI image is unchanged.

- PLAY_STOP right after a change on the Notes page's Mode card (or a tempo
  edit on the Sequencer page) no longer sends the previous settings back. The
  global key reuses the settings of the last sequencer page read for 2 s, and
  the page's own CONFIGURE did not update them, so pressing Play turned Live
  rec back to Play. Exposed when stage D removed the Notes page's own Play
  key. Pages now report what they send (`noteTransportSent`).

- The Load list on Project Files and Pattern Files read past its entries once
  the folder held more files than one listing window: the browser keeps one
  window resident, and the page indexed it by the total. It now reads only the
  loaded window. The page's console gains `SEEK <index>`, so HIL finds a file
  window by window.

- Daisy keeps UART transmit buffers owned through receive faults and recovers lost
  completions only after the TX DMA stream stops.

- Daisy plays locks after empty slots and applies Live Erase to every step due in a block.

- Daisy preserves interrupted Project Save markers across recovery errors and card cleanup.
  Master gain and recorded gates changed after capture now trigger the unsaved prompt.

- Browsing into a large folder while a sample auditions no longer drops
  out. The Daisy read the whole directory in one main-loop pass; a folder of
  1,289 non-matching files took 86 ms and underran the audition stream on
  every listing. The listing is now read 32 entries per pass, and the page
  reply follows when it finishes.

- Round-robin zones keep their turn when a Track's voice map is republished
  without a change to its key layout. A filter or envelope CC sweep
  republishes the Track every main-loop pass, and each republish restarted
  every turn, so a round-robin set played turn 1 for as long as the knob
  moved. Turns now restart only when a key's note or velocity window,
  sequence length or position, random window or the key order changes.

- SD transfers from buffers that are not word aligned no longer land 1–3
  bytes off. SDMMC1's IDMA ignores address bits [1:0], and FatFs hands its
  direct multi-sector path the caller's buffer plus the partial-sector head,
  so in every other 8 KiB slot of a 24-bit stream the whole-sector middle
  landed two bytes early, and any load or write starting at an unaligned
  file offset could do the same (inferred from the FatFs path; reproduced
  with the write probe, not yet with a 24-bit audition). The Daisy's diskio wrapper now copies
  writes that are not word aligned, and reads that are not cache-line
  aligned, through a 4 KiB buffer in its own SDRAM partition. `SDIO` reports
  `bounce_r`/`bounce_w`; debug `SDIO MODE` 8 turns the guard off and
  `SDTEST` accepts buffer shift 2 to reproduce the fault
  (`tests/hil/test_sd_alignment.py`).

- `make daisy-debug` links and boots again. The SRAM debug image now loads its
  DTCM data and ITCM code straight to their run addresses over SWD instead of
  staging copies in AXI SRAM (about 42 KB freed; it had overflowed by 3,352 B).
  The first 32 bytes of ITCM stay empty, because libDaisy's QSPI init clears a
  bit at address 0 through a null handle before the QSPI image copies ITCM.

- SD card writes and reads work on the SRAM debug image. It keeps ordinary
  `.bss` in D2 SRAM, which the SD card's DMA cannot reach, so Sample Process
  saves failed with an IO error. The SD driver wrapper now copies any transfer
  whose buffer lies outside AXI SRAM and SDRAM through a 4 KB AXI buffer, in
  the SRAM debug image only.

- Save As to a name whose Project folder exists without its `.wxp` (what a
  Save As cut off before its Project file leaves) now reuses the folder
  instead of answering EXISTS. A Bank left in it is replaced. A file, rather
  than a folder, under the name still answers EXISTS.
- A filter cutoff modulated past Nyquist (by an envelope, LFO or modulation
  slot) now holds just below it instead of jumping to an unfiltered bypass,
  so a sweep up to the top stays continuous. Static cutoffs are unchanged.
- A Track mute no longer copies its 64-step Pattern row into the edit mirror
  and back, and a Track clear zero-fills instead of copying. After a Pattern
  launch, a mute on all 16 Tracks in one callback peaked at 136,608 cycles
  (28.5% of the block budget); it now peaks at 32,770 (6.8%), the same as a
  launch alone.
- Ladder-filter notch on the Daisy: the notch is now the ladder's own loop
  input less its band-pass tap, so it nulls at the cutoff for any resonance
  and drive. Before, it subtracted the band-pass from the raw input, which
  turned the notch into a resonant peak once resonance was raised (about
  +6 dB at 30% resonance). Its passband now follows drive and resonance
  compensation like the other ladder modes.
- The Daisy's reported CPU min/max cover the last 1-2 s instead of
  everything since boot.
- The global LFO's delay/fade timer counts whole control ticks and
  saturates, instead of a float seconds sum that stopped advancing after
  a few hours.
- Daisy memory and storage:
  - The SD remount back-off measures elapsed time, so it still waits 2 s
    after the millisecond tick wraps (~49.7 days) instead of ~49 days or
    not at all.
  - Small sample-memory slab pages return to the shared arena once empty,
    so other size classes can use them. Before, a page stayed with its
    first size class forever.
  - Sample-handle checks binary-search the free list instead of scanning
    up to 2048 runs on every pointer lookup and release.
  - The SDRAM layout fails to compile with a named reason when the
    reservations beside the sample arena outgrow 4 MiB. Before, the
    scratch size wrapped and every coverage assert still passed.
  - Browse pages stop reading WAV metadata once a page has spent 2 s on
    it, and the remaining WAVs go out without durations. Before, the 2 s
    limit applied per file and only after the read, so it discarded
    headers already read without bounding the stall.
  - A linker assert keeps the CDC class records and other background
    data outside the non-cacheable DMA window.
- CV calibration Save no longer writes the SD card inside the Daisy's
  message handler. The Daisy applies the values and replies at once, then
  writes the table once no storage job owns the card and reports the
  outcome. The ESP32 Save softkey shows Saving, Saved or Save failed;
  before, a failed save was invisible.
- WAV audition's 20 ms SD retry back-off survives the millisecond tick
  wrap; a failure just before the wrap stalled the refill for ~49 days.
- SFZ `pitch_keycenter=sample` reads the root note from the WAV's `smpl`
  chunk. Before, it fell back to the region's key, so such instruments could
  play out of tune.
- Sample ownership is rebuilt per Voice zone, not per Sample against every
  Voice. That scan ran up to 1024 × 128 × 32 times on each load and edit.
- SFZ `#include` is followed, up to 4 deep, with paths relative to the
  root `.sfz`. Before, it was rejected, so multi-file instruments could not
  load. A missing or self-including file still fails the import.

- Sequencer timing and capture on the Daisy:
  - `LIVE_ERASE` erases the step the held Track fires in the coming
    block, taken from the playing Pattern's timing. Before, it aimed at the
    nominal grid of the pending Pattern, so a step pulled early by its
    micro offset slipped past, and an uncommitted length or scale edit
    could aim it at the wrong step.
  - With half-step quantize and swing, a note quantized onto a swung odd
    step plays at that step's swung time instead of a further swing later.
  - A save no longer fails while lock record is running. A live row edit
    recopies only that row, so a continuous CC stream cannot keep
    restarting the capture until it times out.
  - Pending Pattern edits commit on the nominal step grid. Before, the
    boundary followed Track 0's trigger, so Track 0's micro offset moved
    the commit point for every Track.

- Sample-editor and preview hardening on the Daisy:
  - A sample-process request rejected as BUSY no longer closes the running
    audition or cancels the envelope scan.
  - A render or save fails STALE when the source lease cannot be taken,
    instead of later releasing a lease it never held.
  - A cancelled candidate's PCM is freed only after its record is removed.
  - A preview USE with no preset session answers UNAVAILABLE instead of
    faulting.
  - The `STREAM` debug command no longer divides by zero.
  - `UartLinkSend` no longer warns about `overflows` when `UART_LOGE`
    compiles out.
- Removed the dead `lfname` branches from the Daisy directory readers.
  libDaisy's FatFs returns the long name in `fname`, so those branches
  never compiled on the firmware. The FatFs test mock now matches the real
  `FILINFO`, so host tests read directories the way the firmware does.
  Daisy SRAM is down 256 B.
- SFZ import follows more of the format:
  - `<master>` sits between `<global>` and `<group>`.
  - `<curve>`/`<effect>` no longer end the group they appear in.
  - `/* */` block comments are stripped.
  - CR-only line endings load; before, the file read as one over-long line.
  - `key=-1` regions are skipped, where before they played on note 0 or
    failed the import.
  - `pitch_keycenter=sample` no longer fails the import.
  - `sample=` values lose leading spaces.
  - Paths that differ only in case load once.
  - `#include` now fails the import with `BAD_FILE` rather than loading it
    silently incomplete.
  - A region count past 65535 can no longer wrap below the 32-region limit.
  - A probe now flags `EXCEEDS_MEMORY` when the largest sample fits no
    single free extent. Before, the byte total passed on a fragmented arena
    and the load stopped the Tracks before failing.
- The SFZ missing-sample search no longer blocks the Daisy main loop. It reads
  at most 32 directory entries per pass and resumes on the next one. It also
  no longer collapses velocity layers: before, it matched a file name alone,
  so `soft/C4.wav` and `hard/C4.wav` in a renamed folder both loaded
  whichever `C4.wav` it found first. A hit now prefers the file whose
  folders match the missing path, and the next sample tries the same folder
  move first. Two samples that still resolve to one file are logged.
- SFZ `group`/`off_by` now follow the spec. `off_by=N` stops a region when
  a region of `group=N` starts, and the reverse no longer happens. A
  `group=` that no `off_by` names no longer chokes its own group.
- SFZ regions with `trigger=release`, `first`, `legato` or
  `release_key`, or with `sw_down`, `sw_up` or `sw_previous`, are skipped
  instead of playing on note-on, and are no longer counted toward the
  32-region cap. Keyswitched files play only their `sw_default`
  articulation, instead of every articulation at once.

- Daisy saves now survive a power cut at any point:
  - A Project Save writes its `.wxp` to a temporary in full before either Bank
    moves. The rename of that `.wxp` commits the pair. Before, the
    `sounds.wxb` swap ran before the Project file existed, so a cut could
    leave a new Bank beside an old Project.
  - Recordings and sample copies now publish the WAV before its sidecar. A cut
    between the two renames leaves a playable WAV. Before, it left an orphan
    `.wav.wxs` that blocked the name with EXISTS.
  - A new recovery pass (`storage/save_recovery.hpp`) runs once per card
    mount, one directory entry per main-loop pass. It holds every storage
    admission while it runs. It rolls back an uncommitted Project Save (the old
    `sounds.wxb` and `.wxp` come back), restores a `.wxp.old` that has no
    `.wxp`, and drops the backups of a committed Save. It also removes
    leftover request, recorder and sample-copy temporaries, and sidecars whose
    WAV is missing. The pass logs `SAVE_RECOVERY` when it changes anything.

- The Pool, Preset, Bank and Project sessions no longer block the Daisy main
  loop to stop Tracks either; `StopTracksAndWait` is gone. A Pool or Preset
  command, or a MIDI Program Change, whose stop is still pending waits with its
  Tracks silent and runs again from the main loop, re-checked first; it is
  answered once it completes. Bank import-all, Project Load and New wait a pass
  per pending stop. Clear sounds shows the Project busy until its stop is
  answered.

- Sample select and unload, the retired-PCM collector, card format and USB
  storage no longer block the Daisy main loop while the audio callback stops
  their Tracks. Before, each one polled the callback for at least 1 ms, and up
  to 10 ms when the callback was stalled. Now each revokes the Tracks, asks the
  new `TrackStopGate` for the stop, and retries on a later pass. A stop the
  callback has not answered within 10 ms is withdrawn and refused, so it cannot
  cut a Track later. A deferred unload still reports the remaining resident set
  once it completes, and a deferred USB operation is answered once it is
  admitted.

### Added

- The console `PANEL` verb reports the panel worker's load: `load` is the
  busy share of the last second in permille, `maxpass` and `maxpots` are the
  longest loop pass and pot service since boot in microseconds. Wall time is
  measured, so preemption counts against the worker and the figure is an
  upper bound.

### Changed

- Daisy storage admission goes through one arbiter
  (`storage/storage_arbiter.hpp`). Each job that can own the card, the sample
  pools or the stop boundary has an owner bit, `BusyStorageOwners()` builds
  the busy set from the jobs' own state in one place, and every admission asks
  with a named conflict set instead of its own list of busy predicates. The
  sets reproduce the lists they replace, so behaviour is unchanged; host tests
  pin the table. There is no separate lease token: the main loop is the only
  admitter and each job is busy from the call that admits it.

- ESP32 dead code removed: the unused unified-packet path in `PacketRouter`
  (`route_packet`, which also held a 2 KB stack buffer), the meter callback,
  the UI, panel, PCNT and UART task stop paths that nothing called, the SPI
  link's unused receive/recycle/packet-callback API, and ten encoder and USB
  MIDI knobs in `hardware_config.h` that no code read. Fixed-size UART
  messages must still match their size exactly. Header comments now say that
  `pcnt_task_start()` starts the whole panel worker and that `usb_midi_task`
  is device mode only.

- Softkey labels follow one convention on every page: step pairs use `-` / `+`
  for a value, `<` / `>` for a choice among items (`< Pad` / `Pad >`, `< Track` /
  `Track >`, `< Lock` / `Lock >`, `< Slot` / `Slot >`) and `Previous` / `Next`
  for a list (the Samples views' `Up` / `Down`); a key that opens a further step
  ends in `...` (`Assign...`, `Select...`, `Save as...`, `Rename...`,
  `Save copy...`, `From card...`, `Fill pads...`, `New drum kit...`,
  `New keys...` / `New kit...`, `Clear row...`, `Clear...`, `Format Card...`,
  `Save sample...`); a prompt that takes over the row puts Cancel in slot 0 (the
  Replace prompts on both Samples views, Steps' Clear row, Format Card, pot
  calibration); a job cancel names its job (`Cancel copy`, `Cancel process`);
  USB import's `Up` is `Parent`.

- Sample -> Samples (Card) keeps its list keys on Shift (`Previous` / `Next`,
  then `Previous 20` / `Next 20`), as the Memory view does; the encoder walks the
  list and the normal row holds page actions only. Voice -> Map's Pad Map lost
  its page-local `Track +`: the Track changes from the header's Track chip or the
  panel keys, as everywhere.

- Sample -> Record's Shift row offers one **To Voice** instead of `To pad` /
  `To keys`: it opens the cursor Voice's map, following that Voice's pads/keys
  kind (the Memory view's To Voice), with the take ready to assign; a map with no
  Voice creates one from its Actions. A **TO VOICE** card names that Voice, and
  tapping it opens the Voice chooser, whose Choose moves the cursor to the pick.

### Fixed

- Changing a pattern's length or step scale while it plays no longer breaks
  the step grid. The scheduler now rebases its origin and every Track's next
  step onto the new geometry. Shortening a pattern past the playhead used to
  leave a long silent gap; lengthening it used to make Tracks go quiet.

- The Daisy UART link now drops a partial inter-MCU frame that has stalled
  for longer than one maximum frame takes to arrive. A lost byte used to wedge
  the receive scanner. The old "frame buffer stuck" check could never fire.

- An SD speed downgrade after a CRC error during audition is skipped while
  another card job may hold an open file. The downgrade now bumps the media
  generation, and if the slower clock also fails it marks the card unmounted
  instead of reporting it as mounted.

- An SFZ import no longer substitutes a same-named sample from another
  instrument's folder. The missing-sample cache is used only inside the
  current `.sfz`'s own directory tree.

- A live press that costs more than the whole per-block budget (an audition
  plus every Track under mono) is admitted on its own. It used to block the
  queue head and stall all keyboard input behind it.

- A hard-stopped voice (Track rebind, sample retirement, a stopped group)
  zeroes its envelopes. The next note on that voice starts its attack
  from silence instead of clicking in at the old note's level.

- Removing a sample that is still leased or owned by a Voice no longer frees
  its memory. The pool removal is checked first. Unload reports the refusal
  instead of announcing a sample that is still resident as gone.

- Very long envelope stages no longer stall. The amp envelope keeps its
  level in double precision; a float level could not take the tiny step of a
  multi-minute decay or attack, so the stage never ended and held its voice.
  A sustain edit on a held note now glides over 5 ms instead of stepping.

- A one-shot zone with a loop no longer plays forever. One-shots ignore
  note-off, so the loop is dropped for them.

- A sequenced release that falls before its note's start offset in the same
  block fires on the note's first sample instead of a block late.

- Stacked gain modulation is capped at +6 dB rather than unbounded, and the
  cutoff and pitch parameter locks use the callback's exp2 table instead of
  libm. The stream resampler rejects a NaN or infinite ratio and never reads
  more than its one history frame back.

- Removed the unused `ParamSlewEngine`; corrected the `StopAll` and arp
  release comments.

- Daisy inter-MCU handlers require each fixed-size message to match its
  size exactly and copy it out of the receive buffer instead of casting the
  unaligned bytes to a struct. A mismatched frame is rejected rather than
  read with shifted fields.

- A UART link reset no longer blocks the Daisy main loop for 10 ms, and a
  receive error that the immediate restart already recovered no longer
  triggers a second reset a second later, dropping the frames received since.

- The Daisy USB log no longer skips unsent lines after the ring overflows
  while a packet is staged.

- A browse that fails (no card, a FatFs error) answers with an empty page
  instead of leaving the ESP32 to time out. A sample-play path too long for
  the buffer is rejected instead of truncated to a different file. Diag CPU
  load values are clamped before conversion.

- A step-0 ratchet on a launched pattern or a new song section plays all its
  repeats instead of one. A step micro offset is clamped to within one step
  either side, on edit and at playback, so an out-of-range value can no
  longer stall the Track's later steps or block edit commits.

- MIDI clock sync locks onto the master's Start/Continue position instead of
  holding the phase offset built up while acquiring the tempo (about 9 ms
  with a 90 BPM master), and keeps that anchor through a freewheel and
  re-acquire.

- The first MIDI clock-out tick after Start or Continue is no longer dropped
  when the audio callback runs between the main loop reading the transport
  state and reading the tick. Clock-out ticks that expire before the main
  loop sends them are now counted as drops.

- External MIDI clock slaves no longer fall behind after a main-loop stall.
  Clock-out ticks that were dropped or failed to send are repaid, one after
  each fresh tick, up to one bar's worth.

- A mixer edit (mute, solo, gain, pan, master or CC7) made while a scene
  recall waits for its bar is applied once the recall finishes, instead of
  being lost while the frontend shows it as applied.

- A sample select, unload, bank or project operation whose Track stop timed
  out no longer cuts those Tracks' notes later, after it has already
  reported failure and left everything unchanged.

- Every sample freed by the retired-PCM collector now reaches the frontend
  as removed. Past a few at once the notices overflowed the link queue and
  the frontend kept listing samples that no longer existed.

- A down inter-MCU link no longer floods the ESP32 log. Failed link sends
  are logged at most once a second with the number not logged since, and
  MIDI input no longer logs each dropped note or controller. Dropped MIDI
  events and clock messages, which were not counted before, are now
  counted; the console `LINK` verb reports `sendfail` and `mididrop`.

- Open Voice, Preset, Pool and Bank pages now reread when the Daisy reboots
  and the link never drops. The Daisy can restart its Pool generation and Bank
  revision at the same numbers, so before this fix the open page kept pages,
  selections and edits read from the previous boot until it was re-entered.
  Each page now watches the backend session epoch and resets as it does on a
  reconnect.

- Unplugging a USB MIDI device from the ESP32 host port now shows Waiting
  instead of an adapter error. Transfers that end with NO_DEVICE or CANCELED
  count as a disconnect. If the interface release or device close fails
  during teardown, the port is now logged once and set to Error, where
  before it retried silently.

- The ESP32 comm task no longer calls into the UI's Mixer solo model when a
  Project load completes. It bumps a project-load revision, and the UI task
  clears the solo when it sees that revision change.

- Removed the ESP32 inter-MCU suspend gate and `inter_mcu_is_busy`.
  Nothing set the gate, only some senders checked it, and the busy query
  always returned false.

- The ESP32 packet router now requires fixed-size UART messages to be exactly
  their struct size. About 30 types used to accept longer payloads and
  silently truncate them. The padded SPI envelope still allows zero padding
  after the struct.

- ESP32 link statistics now count frames that fail to parse and payloads the
  packet router rejects as invalid, instead of counting rejected payloads as
  valid traffic. The TX statistics, which nothing updated or read, are
  removed.

- A Track binding update that changes only the bound Voice (its id or name) or
  the Preset's Voice references now counts as a Pool change, so views watching
  the Pool revision refresh. A Track name that fills the whole wire field no
  longer reads as changed on every repeat, and the Voice name is now
  terminated in the cache too.

- A USB MIDI device on the host port that pads its transfers with all-zero
  packets no longer resets the MIDI parser and clock follower on every padding
  packet. That reset lost the clock interval measurement. Only malformed
  message packets reset them now.

- The ESP32 UART link no longer holds valid frames behind a corrupt header. A
  start byte with a plausible length used to keep every frame after it buffered
  until that many bytes arrived. Once the line has been idle for longer than a
  max frame's wire time, the scanner now drops that header (counted as a sync
  error) and delivers the frames behind it.

- The ESP32 UART link task no longer waits for each outbound frame to leave
  the wire before sending the next one. It services RX between frames, so a
  burst of large outbound frames cannot hold inbound traffic until the driver
  ring overflows.

- The debug console no longer answers `ERR busy` to every UI verb after one
  times out: the next request discards the late reply and frees the slot.
  Arguments longer than the UI slot are refused with `ERR args too long`
  instead of being cut silently.

- A Daisy reboot now retires every backend snapshot the ESP32 holds (Track
  bindings, Voice/Preset/Pool pages, mix, sequencer, record and the rest) and
  re-asks for the Track bindings, instead of refreshing only sample metadata
  and serving the previous boot's Voice and Preset ids.

- USB-device MIDI no longer drops input in a burst: the I/O task reads TinyUSB's
  endpoint FIFO itself, so bytes it has not reached yet wait in TinyUSB (which
  NAKs the host) instead of overflowing a 16-chunk ring that silently discarded
  them, and lost note-offs no longer leave notes stuck.

- Voice -> Map now follows the cursor Voice's kind: the tab was built from the
  plain Key Map page, so a kit Voice showed as a read-only Key Map with Use Pads
  disabled, and the following page's one-shot flag was spent by the first
  readback even when no map had loaded yet. The tab uses the following page and
  the page keeps following whenever a loaded readback disagrees with the view.

### Added

- The header's Track chip opens a **Track picker** from every page: Track setup's
  sixteen cards in pick mode, each naming what the Track holds. A tap makes that
  Track current and returns; Cancel and BACK change nothing. Sample -> Samples
  shows the destination under **LOAD & PLAY** (Card) and **PLAY ON KEYS** (Memory)
  as the Track and its current sound, and tapping either card opens the same
  picker, so Load & Play no longer lands on Track 1 (bound to Init Saw at boot)
  with no way to choose another Track. Host and HIL checks only; the panel route
  stays open in HV-050o.

- Preset Add/Change Voice now offers playable resident preview with touch keys,
  panel pads, MIDI and a hardware-mapped Audition softkey. Use commits the guarded
  ref change; Cancel/navigation preserve the Preset and unsaved sounds. Preview
  shares the channel budget under a separate owner and expires on link loss.
  Card-file preview and physical acceptance remain open in HV-052.

- The Daisy raw-DSP benchmark supports a 64-frame / 750 Hz control-rate
  comparison, with matched-duration average/peak budget reporting and explicit
  control-tick/retrigger counts. The normal application retains its current
  block size; the combined hardware comparison is tracked in HV-051f.

- Daisy raw-DSP subsystem add-back masks exercise scheduler/control handoffs,
  UART, telemetry and read-only SD DMA independently or cumulatively, with
  frozen activity counters and unchanged held voices. TX-only images exclude
  receive/recovery code through a post-link guard. Short hardware comparisons
  and the filter/sample-format audit are recorded in HV-051; full production
  and soak acceptance remain open.

- An isolated Daisy `WAVEX_RAW_DSP_BENCH` QSPI image with deterministic A–E
  workloads, eight held notes, bench-only dual resident saw/square sources,
  production envelopes/LFOs/modulation and SVF/ladder filtering. UART, control
  queues, sequencing, SD and telemetry are excluded. Silent DWT counters expose
  callback and DMA-service averages, bounded P99, maxima, overruns and optional
  stage attribution through an SWD report with image hashes. A separate variant
  reuses the physical-output continuity probe after rendering the full fixture.
  Physical output, subsystem add-back and full-load acceptance remain tracked
  in HV-051/HV-019.

- Sample Memory now offers **Play on keys**, with confirmed Track replacement
  and an automatic full-keyboard Voice/Preset, plus **To Voice** for assigning
  to an existing map. **From card** loads directly into the selected Voice pad
  or key zone. **New drum kit** confirms creation, supplies a default name and
  opens ordered sample selection; **Fill pads** exposes batch pad assignment
  directly. Existing split ranges and sound settings are retained on replacement.
  Single-sample Spread keys now uses root C4 across all 128 keys. Host/compile
  checks do not close the physical shortcut acceptance in HV-047 step 6.

- HIL storage tests inventory their files and remove newly created test artifacts
  after a passing test body, including portable folders and sample sidecars.
  Failed/skipped tests and pre-existing artifacts are retained. A debug-only
  Daisy `SDPATH` console and host manifest tool support exact-path cleanup of
  old HIL files while recording malformed directory entries for diagnosis.

- Home **Load sample** opens the card browser directly. **Load & Play** loads a
  WAV onto the selected Track using an automatic keyboard Voice/Preset and
  opens the playable Keys screen after backend confirmation. Occupied Tracks
  require **Replace Tn** confirmation; Cancel preserves the Track and previous
  sounds remain in the Pool. **Load** still imports to memory only. Encoder
  Select opens folders or follows the same Load & Play path. Loaded files use
  a readable `[loaded]` label instead of an unsupported dot glyph.

- Boot-time ROM waveform generator for the SRAM debug image (Stage 8b follow-up):
  `firmware/shared/audio/rom_waveform_generator.hpp` builds the 34 tables with the same
  algorithm and parameters as `scripts/gen_rom_waveforms.py` (harmonic caps, Lanczos
  taper, FFT, -1 dBFS peak, round-to-nearest-even int16) from a 48 KB workspace in the
  debug image's SDRAM block, so `make daisy-debug` / `flash-fast` link again (the baked
  tables overflowed its `.text`). The persistent QSPI image still bakes the tables. A
  host test compares every sample of every table with the Python output (bit-exact).
  Boot-time generation takes about 0.51 s on the device in the debug image (5 ms baked).
- Audition of a `rom:` sample streams the resident table instead of opening a card file
  (`MemoryWavStream`, host-tested); the Sample Edit waveform preview already read the
  resident PCM and is now covered by a HIL check.
- Debug console `ALLOFF` releases every live key a dead test left pressed
  (`LiveNoteQueue::ReleaseAllHeld`), host-tested.

- ROM waveforms and the Init sounds (Voice/Preset Stage 8b, roadmap decision 22): sine,
  triangle, saw and square are baked into the Daisy image as band-limited single
  cycles (2048 frames, -1 dBFS; triangle, saw and square in 11 octave zones whose
  harmonics stay below 0.45 of the engine rate at the zone's top key) and registered at
  boot as resident Samples under the read-only `rom:/<wave>/<zone>` paths. The tables are
  generated at build time by `scripts/gen_rom_waveforms.py` and live in QSPI flash
  (+142 KB; no RAM image growth). Every key plays within 0.1 cent of 12-TET (root note A0,
  rate metadata 56,320 Hz). WXV, Bank and Project files keep the `rom:` paths and load
  with no card file; "Save with samples" skips them; Sample Edit cannot Save over one
  (Save As writes a WAV to the card). A fresh boot now has Voices and Presets 1 to 4
  (**Init Saw**, **Init Square**, **Init Triangle**, **Init Sine**) and Track 1 on
  Preset 1, as the clean baseline of the unsaved-changes digests; Clear all sounds
  empties them again. HIL `test_rom_waveforms.py`; listening check HV-050n.

- Clear all sounds (Voice/Preset Stage 8a, roadmap decision 23): Preset -> Banks,
  Shift, **Clear all...** empties the Voice Pool and the Preset Pool and unbinds
  every Track, after a confirmation that names the Voice and Preset counts and the
  Tracks that go silent. Unsaved sounds offer Save as Bank / Clear / Cancel; Save as
  Bank writes the whole set and clears only after the file exists. Samples stay
  loaded (Unload is still explicit). The Daisy runs it as the new `PROJECT_CLEAR_SOUNDS`
  op of `MSG_PROJECT_OP` (protocol 26, sizes unchanged), through the Project's
  unsaved-changes digests: it is refused with `PROJECT_UNSAVED` unless
  `PROJECT_DISCARD_CHANGES` is sent when the sounds are unsaved, and with
  `PROJECT_BUSY` while a storage job runs. The Shift > Presets key on the Banks
  grid moved out (the tab strip reaches it). The HIL `reset_sounds()` helper now uses
  the op instead of removing slots one by one, and `test_clear_sounds.py` covers it.

- Main menu and Home icon (Voice/Preset Stage 7e): the device now boots onto a
  main menu of six cards, Sample, Voice, Preset, Sequence, System and Play,
  mirroring the mode keys. Each card shows the mode's tab names and the cursor
  object the mode acts on (`V12 Kick` style) and opens the mode at its
  remembered tab, exactly as the mode key does. A Home icon beside the Back icon
  in the header opens the main menu from anywhere and unwinds pushed
  sub-pages; there is no new hardware key. Back at a mode's root now goes Home
  instead of doing nothing, and is dimmed only on the main menu. No mode is open
  on the main menu, so all six mode LEDs are off. The header icons are 52 px
  wide (Back was 56) with an 8 px gap. The debug console `HOME` verb opens the
  main menu, STATE reports `mode=Home` there and `homexy=`/`backxy=` icon
  centres, and the HIL helpers gain `perform()` (the old Play -> Perform reset)
  with the fixture renamed `at_perform`. Corrects the Stage 7d entry below,
  which booted into Play -> Perform. No Daisy or wire change.
- Mode and tab navigation (Voice/Preset Stage 7d): six lit mode keys, SAMPLE,
  VOICE, PRESET, SEQUENCE, SYSTEM and PLAY, replace the six jump keys. Each
  mode is one flat row of tabs: Sample (Record, Samples, Edit, Process), Voice
  (Voices, Osc, Map, Env, Amp, Filter, Mod, LFO, Tags), Preset (Presets, Edit,
  Banks), Sequence (Steps, Patterns, Songs, Tracks), System (Projects, Display,
  Storage, MIDI, System, Calibrate, Pots, Diagnostics) and Play (Perform, Arp,
  Mixer, Global LFO). A mode key opens the mode at its last tab; pressing the
  lit key again goes to the first tab. New TAB_PREV and TAB_NEXT keys step and
  wrap the tabs, and the header shows the tab strip, which accepts touch and
  scrolls to keep the current tab in view. A Back icon beside the Shift chip is
  the touch Back. A tab that cannot be left (an unsaved or in-flight edit)
  refuses the move. The new EDIT key (lit when it would do something) sets the
  cursor from the focused item on a list tab and opens the mode's editor tab;
  encoder Select does the same on those lists, and on the Play tabs EDIT opens
  Preset -> Edit for the current Track's Preset. The device boots into Play ->
  Perform. The matrix positions of the new keys and EDIT's LED channel are
  provisional until the panel PCB exists. The debug console KEY names follow the
  new keys, `MODE <name> [tab]` opens a mode and tab, `HOME` goes to Play ->
  Perform, and STATE reports `mode=`, `edit=` and the open tab. No Daisy or wire
  change.
- Sample -> Samples (Stage 7d) merges the Sample Manager and the card browser
  behind a Memory/Card toggle that remembers its view. Memory view badges a
  resident sample with no file on the card as unsaved and offers Edit, New
  Voice, Unload and Audition; Card view marks files already resident and offers
  Load, Audition and folder navigation.
- Scenes as Mixer snapshots (Stage 7d): Store, Recall, Slot -, Slot + and Clear
  are on Play -> Mixer's Shift row, the second encoder steps the slot, and
  Store over an occupied slot and Clear ask for a second press. Wire messages
  and Project persistence are unchanged.
- Browse / Edit / Play root and global REC (Voice/Preset Stage 7b; the root and
  hubs were superseded by Stage 7d, REC remains): the root
  screen is now three large mode cards, Browse, Edit and Play, over compact
  Settings and Diagnostics cards. Each mode opens a hub of destination cards.
  Browse holds Presets, Voices, Samples (Manage and Browse), Patterns, Songs,
  Projects and Banks. Edit holds Preset, Voice, Sample, Pattern and Track setup;
  the Preset, Voice and Sample cards name the cursor's object ("Voice: V12 Kick")
  and are dimmed, with the reason, while the cursor holds none. Play holds Play,
  Mixer and Scenes. A menu card can now be blocked with a reason. The six jump
  keys keep their legends and destinations. The REC panel key is global
  sequencer record: from any page it arms live recording on the current Track
  (a record target, then the live-record input mode) or disarms a record mode
  that is on, is never forwarded to a page, does nothing while a Song plays or
  the link is down, and its LED shows the armed mode on every page. Sampling
  keeps its own Record control. The debug console STATE reply gains `recarmed`,
  `ledrec`, and `selblocked` on menu pages. No wire change.
- Global cursor and global transport (Voice/Preset Stage 7a): the ESP32 holds a
  current Preset and current Voice (slot plus the Daisy's boot-scoped identity)
  beside the current Track and Sample. Selecting a Track sets the Preset to the
  Track's Preset and the Voice to its first ref (none when it has no Preset);
  focusing a Preset on the Presets page sets the Preset and its first ref
  Voice; selecting a Voice (Voices page, a ref row in the Preset editor) sets
  the Voice only; a backend session or epoch change clears both. The header
  shows the cursor as chips (Track, Preset, Voice) left of the page's tabs; on a
  crowded header the Preset chip hides first, then the Voice chip is clipped.
  The PLAY_STOP panel key now starts and stops sequencer transport from any page
  (it is no longer forwarded to pages; its LED already followed the transport).
  The debug console STATE reply gains `cpreset`, `cvoice` and `transport`.
- Bank 3.0 (Voice/Preset Stage 6c): a Bank (`.wxb`) now stores up to 128
  numbered Presets plus the Voices they reference, each Voice stored once in a
  Voice table; a Preset's references are rewritten to table indices on save and
  to free Voice Pool slots on import. Save as Bank (from the Banks grid or the
  Presets page's Shift key) writes every Preset and its Voices and reports how
  many unused Voices it left out. Import has the same three modes over Presets:
  Add selected (own Preset number if free, else the first free; Voices always
  copied into free Voice slots, never reused; the Presets that moved are listed),
  Replace selected (confirmed, names the affected Tracks; Presets keep their
  identity so Tracks keep their slot numbers) and Replace complete set (replaces
  the Preset Pool and Voice Pool; Tracks keep their Preset slot numbers). Every
  mode refuses before any change with a size report (Voice slots, Preset slots,
  sample memory, Sample Pool records). The Banks grid shows Preset names and
  types; the Presets page gains Import (Shift, or on an empty slot, one Bank
  Preset into that slot) and Save as Bank. The Banks grid gains New and Save copy
  (with optional WAVs). New message fields: Preset-slot readback with type and
  Voice counts in `MSG_BANK_STATUS`, and Voice and Preset slot counts in
  `MSG_BANK_IMPORT_RESULT`. The shared Preset record codec (`preset_record.hpp`)
  is now used by both the Project and Bank files.
- Preset UI (Voice/Preset Stage 6b): a **Presets** page (root softkey beside
  Voices, Project Shift) shows the 128 Preset slots like the Voices page, with an
  inspector listing the focused Preset's type, Voices and Tracks, and actions
  New (empty), New from Voice (Voice picker), Duplicate, Rename, Remove (names
  the Tracks that go silent), Assign to Track (T1 to T16 picker that names and
  confirms a replaced Preset, or unassigns) and Edit. The **Preset editor**
  edits one Preset: up to eight ref rows (Voice, key range, velocity range,
  volume, pan, tune) with value tiles, encoder and pots (E1 to E4) editing the
  focused ref and the Preset's master, transpose, effect send (marked "no FX
  yet") and drum/melodic type; Add Voice, Change Voice and Remove ref; edits go
  out as revision-checked Preset edits and the Daisy's refusals, such as the
  128-key limit, are shown. **Edit Voice** opens the Voice editor on that
  layer. The Voices page gains a pick mode (Cancel and Choose) for the pickers.
- Voice layers (Voice/Preset Stage 6b): the Voice edit messages (sound, filter
  and amp, oscillator, envelopes and modulation, LFO, Sound polyphony and the
  Track readback) carry a `layer` (0 to 7, the Preset ref) and the Daisy
  resolves (Track, layer) to the Voice the Track's Preset names there. The ESP32
  keeps a current layer beside the current Track, reset to 0 when the Track
  changes, and the Voice editor header reads "Layer n: <Voice name>" on a later
  layer. Sample Map, Key Map, Tags and Browse stay on the first Voice and are
  disabled on other layers.
- Presets (Voice/Preset Stage 6a): a Preset is the playable patch, a stack of up
  to eight Voice references (each with a key range, velocity range, volume, pan
  offset and coarse/fine tune) plus master volume, transpose, effect send, a
  drum or melodic type and a name. The Project holds a 128-slot Preset Pool
  beside the Voice Pool (SDRAM), and a Track now plays a Preset instead of a
  Voice. Preparing a Track flattens its Preset into up to 128 keys (was 32);
  each key records its layer, ref volume, pan and tune and the Preset's master
  and transpose fold into the prepared trigger, a note fires at most four
  layers across refs in order, and a Preset that would flatten past 128 keys is
  refused when it is edited or assigned. The note group's allocation policy is
  the Track override, else the first matching ref's Voice policy. Live sound
  edits are keyed by (Track, layer), so editing one stacked Voice moves only its
  layer's voices. MIDI Program Change *n* selects Preset slot *n* + 1. The wire
  gains `MSG_PRESET_PAGE_REQ/PAGE/OP/STATUS/EDIT_OP/EDIT_SYNC` (slot view, new,
  duplicate, rename, remove, assign, whole ref rows, globals, type) and
  `TrackBindingMessage` reports the Preset's slot, id and name. The Preset
  editor page is Stage 6b; until then the Voices page's Assign to Track makes a
  one-ref Preset named after the Voice and binds it (as do Sample Manager,
  Quick Voice, SFZ/WXV load into a Track and new Voices), and the Voice
  editors address the Track's Preset's first Voice.
- Multi-pad drum steps (Voice/Preset Stage 4): a kit step stores a 16-bit pad
  mask plus one velocity per pad (16 x 7 bits packed into 14 bytes), so any
  combination of the sixteen pads fires together on one step, each at its own
  velocity, as separate admitted hits (the Stage 5 pad limit, steal group and
  protect apply per pad). Probability, micro offset and retrig apply to the
  whole step. Live and step recording on a kit Track set the pad bit and that
  pad's velocity. The Sequencer page shows a pads x steps grid for a kit
  Track: rows are pads (Pads -/+ page them in fours), touching a cell toggles
  that pad with the step's default velocity, and the VELOCITY tile edits the
  selected pad's velocity. Melodic Tracks keep the Track rows.
- Per-pad allocation for kit Voices (Voice/Preset Stage 5): each pad has a
  pad limit (Auto or 1 to 8 note groups, replacing that pad's own oldest group
  even with spare capacity), a steal group (Off or 1 to 8; pads in one group
  recycle each other first) and Protect (a protected pad's sounding notes are
  never stolen by other pads, the Kit cap or other Tracks; only its own pad
  limit replaces them). The Pad Sound page edits all three. Defaults (Auto,
  Off, Off) reproduce the previous behaviour; non-kit Voices ignore the fields.

- Bank 4.0 and Project 4.0 (Voice/Preset Stage 7c, protocol 25): Banks hold
  sounds and Projects hold the sequence. A Bank (`.wxb`) now stores the whole
  Voice Pool at its slot numbers, Voices no Preset references included, plus the
  Preset Pool, with Presets naming Voice slot numbers. Save as Bank writes the
  whole set. Export selected (Presets page, Shift, Save as Bank, mark Presets,
  Export marked) writes just the marked Presets and the Voices they name and
  reports how many Voices it left out. Import keeps Add selected, Replace
  selected and Replace complete set; Replace complete set brings every Voice,
  and Add and Replace report the Bank Voices they left behind. The new
  `BANK_IMPORT_ALL_VOICES` flag (Banks grid, Shift, Voices: Named / All) brings
  them too; with it an Add may select no Preset and import only the Voices. A
  Project (`.wxp`) holds Tracks, Patterns, Songs, Scenes, tempo, the global LFO,
  the master and the per-path sample edits, and no longer embeds Voice
  snapshots or Preset records. Project Save writes `<Project>/sounds.wxb`, an
  ordinary Bank 4.0 of the whole Pools, then the Project file; a failed write
  leaves the previous Project intact. Project Load indexes that Bank, runs the
  Bank's Replace complete set against it (preflight first, so both sets are
  never resident) and then installs the sequence; a missing or old `sounds.wxb`
  fails the Load with a plain message and changes nothing. New clears the
  sequence and keeps the current sounds. `PROJECT_SAVE` saves over the current
  Project atomically. The Daisy now owns an unsaved-changes state, reported as
  `dirty` in `MSG_PROJECT_STATUS` (sounds, sequence); a Load or New without the
  new `PROJECT_DISCARD_CHANGES` flag is refused with `PROJECT_UNSAVED`, and the
  Project files page asks Save / Discard / Cancel (a never-saved Project asks for
  a name). New Project errors: `PROJECT_UNSAVED`, `PROJECT_SOUNDS_MISSING`,
  `PROJECT_SOUNDS_REFUSED`, `PROJECT_PARTIAL`. `MSG_BANK_IMPORT_RESULT` gains
  `voices_skipped` (152 to 156 bytes). Host tests only; card and panel checks are
  open under HV-050 (050k).

### Changed

- Record independent 48-frame / 1 kHz ladder cutoff-cache and saturation-LUT
  hardware trials. Neither improves the loaded callback result, so production
  retains its existing filter math; numerical/decay limits and open acceptance
  gates are recorded with the measured image identities.

- Daisy envelopes reuse prepared rates when effective ADSR settings are
  unchanged, while sample-rate changes and choke overrides invalidate them.
  Repeated 48-frame / 1 kHz loaded screens lower the observed peak from
  65.02–66.16% to 60.20–60.30%; full soak/listening acceptance remains open
  in HV-005e. The separately measured region-fade cache was not retained.

- Song exit adopts a foreground-prepared Pattern through the existing owned
  buffer exchange, removing the callback's full-Pattern copy. Section changes
  retain immutable Project playback; a stale preparation stops scheduling and
  preserves queued command order until the correct snapshot is ready. Project
  release follows adoption, and prepared Play/Continue exits accept subsequent
  edits in the same block. No additional Pattern allocation is required. The
  fallback's restart latency depends on foreground service. Matched ten-minute
  loaded Song runs reduce peak callback cost from 91.77% to 62.48%, with zero
  observed overruns, stream underruns or report gaps; mean cost rises 1.00%.
  Broader working-set, physical latency/listening and RT1176 qualification remain
  open in HV-005f.

- Daisy modulation uses an explicitly initialized 4,100-byte q31 octave table
  with CMSIS interpolation for changing exponents. Existing voice caches,
  sub-block timing and playback behavior are retained;
  numerical, timing and hardware acceptance are recorded in HV-005e. The
  corrected loaded comparison saves 0.95–0.97% mean callback cost, with no
  established peak reduction. The corrected 61-minute mixed-channel soak
  passes with zero observed overruns, underruns, drops or report gaps; distinct
  working sets, physical timing/listening and RT1176 qualification remain open.
  At that revision, loaded Song exit exceeded 90% on both candidate and unchanged
  baseline; the subsequent prepared-handoff qualification is tracked in HV-005f.

- The full-channel benchmark supports a distinct PCM16 stereo source per Track,
  verifies unique Pool identities and per-source loop/format readbacks before
  timing, and retains sample-arena/heap snapshots for working-set qualification
  in HV-005g. The eight-source 61-minute mixed-channel soak passes at 48.62%
  peak, and the ten-minute loaded Song-exit run passes at 58.41%; both have zero
  recorded overruns, stream underruns, drops, report gaps or recording clips.

- The full-channel benchmark can exercise looping Song entry/exit and immediate
  Pattern edits separately from Pattern launches. Detail profiling identifies
  exponent preparation, edit-row refresh and Song-exit work.

- Recorded a matched full-channel Pattern-publication comparison: baseline /
  candidate / baseline peaks of 56.16% / 54.64% / 56.40%, with zero measured
  overruns across three ten-minute runs. The loaded benefit is modest; the 87%
  reduction applies to the separately measured light-load commit stage.
  One recording clip on the baseline repeat and all remaining physical/soak
  gates stay open.

- The full-channel benchmark uses current Voice addresses and UI navigation,
  verifies resident loop edits, and can stress Pattern launches and immediate
  edits during the combined playback workload.

- Pattern install and launch now exchange owned buffers instead of copying a
  complete 56 KiB Pattern into playback storage. A lazy edit mirror preserves
  step/row publication, outgoing edits, cancellation and coherent capture without
  another Pattern allocation. First-Project capture waits for an observed
  completion before allocation and consumption, avoiding a false no-memory race.
  Song exit retains one copy before releasing the
  Project lease. RT1176 performance assumptions require fresh target measurements;
  Daisy timing and physical acceptance are recorded separately.

- The repaired-card develop baseline is green: fresh-boot full HIL completed
  with 168 passed, 3 skipped, 1 deselected and zero failures/errors in 32:48.
  Successful-test cleanup left no HIL files or malformed directory entries.
  HV-001k is closed; the original metadata overwrite, loaded SD faults,
  physical acceptance and capacity/soak gates remain open.

- Voice/Preset integration into `develop` uses a merge commit to preserve
  cited feature hashes. The user's 2026-10-11 exception allows local integration
  and the hardware-branch re-ports while storage failures and the green full
  HIL run remain open; it does not grant physical or release acceptance.
- Daisy Voice/Pattern save failures now report the operation, FatFs result,
  request and path; rename failures also inspect the temporary and destination
  paths before existing cleanup. These failure-only diagnostics add no I/O to
  successful saves and do not change save behavior. The 153 selected Daisy host
  tests and firmware build pass; the persistence fault remains unresolved.
- The Voices and Presets grids no longer repaint every card every 100 ms:
  `render()` set each card's background and text colours on every service tick,
  and LVGL invalidates an object on every style set even when the value is
  unchanged. New `styleSetBgColor()` / `styleSetTextColor()` (`ui_controls`)
  compare the local value first; a marked Preset card writes its state line once
  instead of twice per tick. Page switch on a UI-profile image (median of 5):
  Voices render 539 -> 354 ms over 3 frames (was 5), Presets 539 -> 275 ms over
  2 frames and its ack 182 -> 102 ms.
- Sequence > Steps builds in 122 ms instead of 270 ms. A step cell paints its own
  number and parameter-lock dot in its draw event instead of carrying a label and a
  dot object (128 fewer objects to create and lay out); cells are born in the look
  `render()` gives a cell with no data yet, so the first render restyles only what
  differs instead of all 64; the step label font, lock dot and disabled fade are
  shared styles. Page switch on a UI-profile image (median of 5): ack 365 -> 163 ms,
  navigation to first frame 437 -> 291 ms, render 392 -> 311 ms over 4 frames
  (was 5). The wait for the Daisy's first row now shows as data time (42 -> 154
  ms), so MODE to data shown is 650 -> 580 ms.
- No Back softkeys (Stage 7d): Back is the BACK key and the header icon, and
  pops pushed sub-pages without leaving the mode. Slot 0 of a bar is reassigned
  only where a page function needed it: Play -> Perform Pads/Keys, Mixer
  Tracks 1-8/9-16, Steps window, Voices/Presets/Banks `Page n/8`, Voice -> Map
  Pads/Keys type, Samples Memory/Card. Pages that block leaving during a command
  now do so through `canLeave()`, so BACK and the tab keys honour it.
  Diagnostics' `Tab </>` softkeys are `Page </>`; Diagnostics, the Voice
  editor's stages and the Play page's Arp and Pads/Keys are tabs or toggles of
  the new rows. Cross-mode softkeys open the target tab instead of pushing a
  duplicate page.
- Pages split along Browse / Edit / Play lines (Voice/Preset Stage 7b; the hubs are
  superseded by Stage 7d). The
  Project page is now Track setup: the Track grid, Preset Assign, MIDI input,
  Program Change and the Track polyphony override; Track level, pan and mute are
  the Mixer's, Banks, Project files and Presets browsing are Browse cards, and
  Edit sound is the Edit hub's Voice card (the Mixer's Project key is now
  Track). The Voice editor lost its Browse button and Shift key; Voice browsing
  and import are on the Voices page (Import, then From file), and Sound
  polyphony is only the Voice editor's Shift key. The Sample Manager's Edit key
  now opens the Sample editor on the focused sample. The Sequencer's shifted
  Patterns key and the SAMPLE key's four-tab group are unchanged. HIL helpers
  and tests follow the new navigation; none of it has run on hardware.
- Voice editors address the current Voice (Voice/Preset Stage 7a, protocol 24):
  the Voice edit, oscillator, LFO, modulation/envelope, Sound-scope allocation,
  Key Map, Pad Map, Pad Sound, sample-process and Voice save/rename/tags/map-mode
  messages name a Voice Pool slot, the Voice's boot-scoped id and the expected
  revision (the Pool record's revision) instead of (Track, layer). The Daisy
  refuses a stale id or revision and never edits a Voice that has taken over the
  slot. Unassigned Voices are fully editable and republish nothing to Tracks;
  edits of a played Voice still fan out to every (Track, layer) that plays it.
  The 6b `layer` byte and its "first layer only" limits on Key Map, Sample Map,
  Pad Sound, Tags and Browse are gone. `TrackBindingMessage` appends the first
  Voice's id and name and every ref's Voice slot. Track allocation override, Arp,
  MIDI, mix and the CC knobs stay Track-addressed. Editor note keys and pads
  still play the current Track and the editors say so when the Voice is not on
  it. `PROTOCOL_VERSION` is 24.
- Stage 6c wire and format change: `PROTOCOL_VERSION` is 23 (Bank import,
  export, result and status messages carry Preset semantics; sizes in
  `inter-mcu-protocol.md`; both MCUs must be built together) and the Bank file is
  version 3.0. Banks below 3.0 are refused with a message and must be recreated
  (roadmap decision 5). Bank import and Save as Bank are no longer on the Voices
  page; a standalone `.wxv` import there is unchanged. The Banks grid's Shift row
  now reads Presets (not Voices) and Save copy (not Slot tools).
- Stage 6b wire and UI change: `PROTOCOL_VERSION` is 22 (the `layer` field in
  the Voice edit messages; sizes in `inter-mcu-protocol.md`; both MCUs must be
  built together). The Track page's Assign opens Preset selection instead of the
  Voice browser (the Voices page's Assign still makes a one-ref Preset), its
  Shift key 3 is Presets in place of the duplicate Project files key, and the
  root menu's softkeys are Patterns, Songs, Voices and Presets (Project files
  moved to Shift).
- Stage 6a stored-format and wire change: Projects are written as 3.2 (Tracks
  hold a Preset slot and the Preset Pool is stored in new chunks); 3.1 and older
  Projects are refused (no read compatibility). `PROTOCOL_VERSION` is 21 and
  `MSG_POOL_OP` Assign and Unassign are retired. Removing a Voice from the Voice
  Pool (after the existing confirm) clears its refs from every Preset instead
  of emptying Tracks, and removing a Preset empties the Tracks that play it.
  The drum/melodic row kind of a Track now comes from its Preset's type. Daisy
  memory: prepared maps and the per-layer live-edit mailboxes are 2.0 MiB of the
  sample arena (was 0.5 MiB), the Preset Pool takes 32 KiB of render scratch,
  and AXI SRAM use falls by 5.9 KB.
- Stage 4 stored-format and wire change: Pattern files are written as 2.0 and
  Projects as 3.1; older Pattern and Project files are refused (no read
  compatibility). `PROTOCOL_VERSION` is 20: `SEQ_OP_SET_PAD` replaces
  `SEQ_OP_SET_STEP_NOTE`, `SeqStepState` carries `pad_mask` instead of a note
  (page 336 to 352 B), `SeqNotesMessage` carries the pad mask and sixteen pad
  velocities (40 to 57 B) and `TrackBindingMessage` carries the bound Voice's
  mode. Whether a Track row plays kit pads or note lanes, and which view the
  page shows, now comes from the bound Voice's mode instead of a per-row flag
  in the Pattern. A native Pattern is 56 KiB (was 40 KiB) and a Project 7.33 MiB
  (was 5.33 MiB). Daisy memory: ITCM 57,584 to 58,192, SRAM 471,688 to 504,840
  (3,064 bytes above the 16 KiB AXI heap reserve), DTCM 30,600 unchanged, QSPI
  408,524 to 412,132 bytes; 76 veneers (was 74).

- Stage 5 stored-format and wire change: Voice files are written as WXV 2.1
  (the zone record gains the three pad fields; WXV 2.0 files and Banks that
  embed them are refused, no read compatibility) and `PROTOCOL_VERSION` is 19
  (`PAD_SOUND_LIMIT`/`STEAL`/`PROTECT` ops; the pad sound sync grows to 27
  bytes). Daisy memory: ITCM 57,168 to 57,584, SRAM 471,560 to 471,688, DTCM
  30,600 unchanged, QSPI 407,232 to 408,524 bytes.

- Voice/Preset re-architecture, Stage 3: kit pads use the General MIDI drum
  notes. Pad i (0-based) is note `VOICE_PAD_FIRST_NOTE` + i with the constant
  at 36, so pad 1 is the kick (36), pad 3 the snare (38), pad 7 the closed
  hi-hat (42) and pad 16 the ride (51); the base was 60. `KitEdit`, the Pad
  Map and Pad Sound pages, the Play page pad grid (its piano keeps a C4 root)
  and the Sequencer Note tile follow the constant, and a new Sequencer step now
  defaults to the first kit pad. `PROTOCOL_VERSION` is 18. Saved Patterns are not
  reset in this stage, so drum steps saved with notes 60 to 75 no longer hit
  kit pads.
- Stage 3 stored-format reset: Voice files (`.wxv`) are written as WXV 2.0,
  Banks (`.wxb`) as Bank 2.0 and Projects as Project 3.0, with the retired
  oscillator-type and oscillator-mix bytes dropped from the layout. Loaders
  refuse older versions with the existing invalid-file messages, which now say
  the file may be from an older WaveX version and must be recreated. Daisy
  memory: ITCM 57,168 and SRAM 471,560 bytes unchanged, DTCM 30,600, QSPI
  407,360 to 407,232 bytes.

- The stored sound recipe is renamed Instrument to Voice throughout the firmware: wire messages `MSG_VOICE_*` (`PROTOCOL_VERSION` 17, numeric ids unchanged), the `Wxv` codec, `.wxv` files, the Voice Pool and the UI. `.wxi` files are no longer listed or read. Stage 2b of the Voice/Preset roadmap.
- Engine voice renamed to voice instance (`VoiceInstance`,
  `WAVEX_NUM_VOICE_INSTANCES`), with matching UI wording ("note" for the
  limit). No behaviour change. Stage 2a of the Voice/Preset roadmap.
- Voice/Preset re-architecture, Stage 1: an Instrument has one sample-player
  oscillator. Wire protocol is 16: the oscillator index leaves the sample
  process, pad map, oscillator and Key Map messages, `InstOscSettings` loses its
  mix field, and the Osc 2 pitch and Osc mix modulation destinations (ids 7 and
  8, never renumbered) are rejected. Both MCUs must run the same build. WXI
  files are written as format 1.2 with one oscillator; 1.1 files still load, with
  the second oscillator chunk skipped. The Instrument page Osc tab, Sample Map
  and Pad Map pages show a single oscillator. Daisy memory change: ITCM
  63,688 to 57,168 bytes, SRAM 485,192 to 471,560, QSPI 423,436 to 407,392.

- MIDI Program Change selects a resident Instrument Pool slot: program n points
  every matching Program-Change-enabled Track at Pool slot n immediately, with
  no card access and no Bank needed. Only Tracks that change sound are stopped;
  an empty slot changes nothing.
- The working Instrument Pool holds 128 sounds instead of 32, matching a Bank
  and the MIDI Program Change range. The capacity is now
  `WAVEX_INSTRUMENT_POOL_CAPACITY` in `hardware_config.h`. Its SDRAM reservation
  grows from 192 KiB to 640 KiB, taken from unused offline-render scratch, and
  now also holds each sound's undo point, freeing 6,624 bytes of AXI SRAM and
  6,024 bytes of QSPI in the Daisy image. Project files are written as format
  2.1 (a 128-bit Instrument occupancy mask); format 2.0 Projects still load.
  Numbered slot addressing, resident Program Change and Load Bank remain
  follow-up steps (architecture §5.3).
- Working Instruments now belong to a fixed-capacity Project Pool independently
  of the sixteen Tracks. Unassign/replacement retains sounds, Sample dependencies
  and sound Undo; shared bindings receive sound edits while Track settings remain
  independent. Backend Duplicate/removal use identity and revision checks.
- Project files now use format 2.0: all working Instruments, including unassigned
  sounds, are saved once with compact Track references. Legacy Projects are
  rejected instead of migrated. Instrument exports stamp format 1.1 in their
  header; firmware and wire versions are unchanged. Separate Pool editor/browser
  commands and unassigned audition remain follow-up work.

- Sample Browse imports WAVs into the resident Sample Pool without selecting,
  replacing or creating a Track Instrument. The Import destination is visible;
  completion selects the sample for editing. Explicit Sample Manage Assign
  remains available. Browse cards reserve space for the completion hint.
  The experimental Instrument Pool ownership migration is
  defined in architecture §5.3; separate editor selection and audition remain open.

- Instrument shows a visible Browse button beside every editor tab, including
  Osc and Tags. The main-menu description now reads Browse / Edit sound.
  Browsing uses the existing Instrument load/replacement flow; pending sound
  edits retain the navigation guard. Physical navigation acceptance stays open.

- Arpeggiator controls move from Instrument to Play as a per-Track performance
  mode, with a quick toggle from Pads/Keys. Project Save/Load retains settings;
  New disables them. Sound Apply/Revert and replacement preserve performance.
  New WXI files omit Arp; legacy WXI is readable without enabling it. Project
  2.0 stores Track performance separately; legacy Projects are rejected. Protocol 12 requires paired
  frontend/backend images for the independent revision domain.
  The callback workload runner resets session performance and records confirmed
  Play Arp settings before admitting its chord.

- Stage 7c: the Project files page keys are Save, Save as..., Load and New (Save
  copy became Save as...). Project documents shrank by 59,616 bytes (no Voice paths
  or Preset records), a Project Load no longer reserves the old candidate Voice and
  Preset Pools in SDRAM (it stages a 4.6 KiB Bank index instead), and the Bank file
  size cap is 8 MiB plus 64 KiB so a full Voice Pool fits. A Replace complete set
  probe no longer fails when the Voice Pool is full.

### Removed

- The Voice browser's unreachable load-onto-the-current-Track branch: Voice files
  import only into the chosen Voice Pool slot, and a timed-out import now says to
  check that slot rather than "the destination Track".
- The Stage 7b root menu, the Browse / Edit / Play hubs, `UIMenuPage`, the Scene
  page, the header "tab group" bar mode, the root group and assignment policy
  code, the six jump keys, and the TRACK, MIXER and SETTINGS console key names
  (Stage 7d). Sample Manager Assign, the Track-targeting Voice browser and
  Voice-file (.wxv, SFZ) import from the sample browser are gone; Voice import
  is Voice -> Voices -> Import. The STATE `root=` field is replaced by `mode=`.
- Reading Bank 3.0 and Project 3.2 files (Stage 7c): both are refused and must be
  recreated. The Project's recorded Bank path, Voice snapshot table (`voiceNN.wxv`
  per Voice) and embedded Preset Pool are gone; a Project keeps its sounds in
  `sounds.wxb`.
- The Bank Manager page, Bank Store copy, Clear copy and slot copy/move
  (`MSG_BANK_SLOT_OP`, `BankOpMessage` operations 4, 5, 9 and 10), Voice-slot
  Export selected on the Voices page, and Bank import of a single Voice slot into
  the Voice Pool (Stage 6c). A Bank holds Presets, not numbered Voices.
- The per-row melodic flag (`TrackSteps.melodic`), `Step.note`,
  `SEQ_OP_SET_STEP_NOTE`, `SEQ_OP_SET_MELODIC` and the Notes page drum/melody
  toggle; the bound Voice decides the row type.
- Reading older stored files (Stage 3 of the Voice/Preset roadmap): WXV 1.x,
  Bank 1.x and Project 2.0 and 2.1 files are refused and must be recreated.
  The OSC2 chunk skip, the legacy arpeggiator chunk read, the short FILT, LFO
  and oscillator-header forms and the 2.0 occupancy-mask read path are deleted.
- The second oscillator, the oscillator mix, the Wavetable oscillator
  placeholder, oscillator pairing in the voice, the Copy Other action, and the
  Osc 2 pitch and Osc mix modulation destinations.

### Changed (HIL harness)

- `scripts/bench_pattern_swap.py` measures a whole-Pattern swap in the callback on the
  Daisy detail-profiling image: about 63,500 cycles (13% of a block) per launch.
- `Esp32.select_file` reaches any entry of a listing up to the Daisy's 500: it sends the
  highlight to the top with POT (the browser ignores ENC), then pages 20 entries at a time,
  searching each page once it has arrived. It used to give up after 200 single Down steps,
  which `/wavex/voices` (over 200 HIL-saved files) had outgrown. `test_key_map` imports its
  saved Voice through the browser again; `import_voice_by_wire` is gone.
- A Voice page widget test walks every object of all six stage pages (bounded, so a
  cycle fails rather than hangs); the Stage 7b scan hang it replaces did not reproduce.
- HIL suite wall time 31:10 -> 22:48 (163 passed). Daisy console verbs `SOUNDS` (occupied
  Voice/Preset slots, recorder busy) and `MIXRESET` (all Tracks to 0 dB, centred, unmuted,
  no Solo) let `reset_sounds()` read the Daisy instead of opening the Voices, Presets and
  Record pages, and reset the mixer in one call instead of 50 messages; the ROM tests reboot
  the Daisy once per file (and again only after a test disturbs the boot state) instead of
  around every test; `wait_state()` polls every 25 ms instead of 100 ms; `softkey()` waits up
  to 2 s for a key to appear or enable, since pages rebuild their row after a readback.
  `scripts/bench_page_switch.py` splits a mode/tab switch into ack, shown, data and (on a
  `WAVEX_UI_LATENCY_PROFILE_ENABLED` image) render time.

### Fixed

- UI softkeys now name the action or destination of a press throughout Samples,
  Play/Arp, Mixer, Voice maps, Pool/Bank paging, sequencer/Notes, Song, Track,
  MIDI and CV settings, and sample/Voice/Bank save options. Samples names the
  current Card/Memory source in the header; Save Sample As shows selected
  options separately. Normal and Shift rows, page wraparound and bench clients
  follow the same rule. Physical label/action acceptance remains HV-050p.

- The full-channel benchmark now writes note lanes for its keyboard Voices.
  Pad triggers were silent on those Tracks, so earlier default-fixture runs
  exercised live/arp-driven audio and Pattern publication without the claimed
  sequencer retrigger pressure. Earlier timing is retained with that limitation;
  corrected fixtures require new measurements.

- Profiling drains completed callback reports independently of the foreground
  five-second report timer, preventing clock drift between the two reporting
  schedules from silently replacing an unread callback window. Profiling is
  still disabled in the normal image.

- Sample Edit retains the latest desired values when the UART queue rejects
  an edit, retries only its enqueue, and holds navigation/seam work until
  admission. Rapid encoder changes no longer silently lose the final value;
  backend/session loss retires unsent edits.

- Frontend lock-eviction counts and header notices retire when Daisy's boot
  identity changes; queued notices from an older observed boot cannot restore
  the stale count after a backend-only reboot.

- HIL boot checks run reset/logger commands directly when already inside the
  devcontainer, avoiding an unavailable nested Docker invocation. The image
  includes Pillow, which the existing ROM waveform screenshot assertion uses.

- HIL Voice import accepts a directory containing only the saved file; successful
  cleanup no longer causes mapping-recall tests to wait for unrelated files.

- HIL console replies use a 2 ms host log polling interval, reducing per-entry
  directory-cleanup overhead while retaining acknowledged, sequential commands.

- Track the shared ROM waveform CMake helper required by firmware and host
  builds. A narrow ignore exception preserves this existing build input in
  fresh checkouts; generated waveform tables remain build outputs.

- ESP32 screenshot lines use the existing checked, bounded console USB driver
  writer. A failed line aborts capture without an END marker. Four C++ tests,
  eleven Python parser tests and the ESP32 build pass; console/ROM HIL passes
  all nine tests, followed by five complete 1280×800 captures. Full console
  reconnect and physical acceptance remain open under HV-021a.
- Serial screenshot capture accepts complete ESP-IDF log records interleaved with
  the image dump, preventing periodic system-status logs from breaking HIL
  screenshots. The harness bounds the payload by its declared length and rejects
  malformed base64, nested frames, length mismatches and CRC mismatches.
- ESP32 inter-MCU UART lost bytes while the display redrew (UART_FIFO_OVF). The
  cache-to-memory `esp_cache_msync()` of each LVGL area ran with interrupts off for longer
  than the 128-byte RX FIFO lasts at 4 Mbaud. It now runs in 8 KiB chunks
  (`CONFIG_ESP_MM_CACHE_MSYNC_C2M_CHUNKED_OPS`). The Voice browser's probe reply, lost about
  half the time, now arrives (bench: 0 overflows over `test_sample_pool`, against 6 overflows
  and 15 CRC errors without it). The Voice browser also re-asks a lost probe or load reply
  under the same request id, and the Daisy answers from its retained result instead of
  repeating the work. An overflow now keeps the intact frames already in the driver ring
  instead of flushing them. The ESP32 console `LINK` verb reports the receive counters and
  can drop a received frame type for fault-injection tests.
- Sample Edit changes (loop, region, fades, gain, channel mode) on a Sample a Voice plays were
  refused by the Daisy and silently snapped back on the panel: the edit path reused the Unload
  ownership check (since the Instrument Pool, `3ee0632a`). Edits now apply, and the Tracks that
  play the Sample are re-prepared; held notes continue with the parameters they started with.
  Only a load in flight or a recording take still protects a Sample.
- HIL harness: the ESP32 console's `TAP` now answers only after the synthetic touch indev has
  consumed the tap (`touch_wait_drained` in `firmware/esp32/main/ui_console.cpp`). It acked at
  enqueue time, so a following `MODE` verb could change the page first and the click landed on
  the new page's softkey 1 - on Sample > Record that was Arm, which left the Daisy recorder
  armed and refused every later Project, Scene and Bank request as busy.
- `Voice > Map`: Use Pads / Use Keys switches the view when no Voice is selected, so
  Actions > New kit (or New keys) is reachable from either mode, as its hint says.
- `Voice > Env`: the selected envelope (and the Mod slot) now survives a round trip to
  another tab on the same Voice, as the selected LFO already did.
- Unloading a `rom:` sample while it is being auditioned is refused (the audition streams
  from that record's memory), and a failed `rom:` stream read no longer runs the SD card
  reopen recovery.
- The Daisy SRAM debug image links again: `make daisy-debug` defaults to `DEBUG_OPT=-Os`
  (the `-Og` and `-O2` images had been over the 16 KiB heap reserve since 2026-10-06).

- The Daisy's Track binding (`MSG_TRACK_BINDING`) now carries the bound Preset's
  `preset_id` and `preset_revision`. They were always zero, so the frontend's Preset
  cursor did not follow a Track's Preset and Preset commands that name it by identity
  (unassign, replace) were addressed to an empty id.

- **An ESP32 restart no longer leaves the inter-MCU link deaf until the Daisy is
  reset.** The restart's line glitch raised a UART4 receive error (framing and
  overrun), the HAL aborted the RX DMA, and `Uart4Dma::StopReceive()` returned
  early because the error callback had already cleared `s_receiving`, so the
  recovery never tore the stream down and `HAL_UART_Receive_DMA()` kept refusing
  to start. Teardown now always runs (DMA re-initialised when the HAL left it
  mid-abort), a stopped receiver is restarted on the next main-loop pass instead
  of up to 1 s later, and `SequenceTracker` accepts a restarted peer whose first
  frames were lost (three ascending out-of-tolerance numbers) instead of
  dropping it until its counter catches up. `UARTSTATS` now reports frames,
  sequence drops/resyncs, CRC/sync errors, last and expected sequence, receive
  errors and receiver restarts.
- **Sample > Record softkeys no longer stay disabled after leaving and
  re-entering the page** with the recorder armed. The page kept the previous
  visit's softkey signature, so the first status reply (which matches it) never
  refreshed the row built at entry; the signature is reset on entry.
- **The Preset / Voice cursor follows a Daisy-side rebind of the current Track**
  (bank load, Program Change, a bind from the bench), the way selecting the
  Track does. A change of the Track's Preset (or of its Voice when it has no
  Preset) sets the cursor to follow the new binding; an unchanged refresh
  leaves a Voice the user picked alone.
- **The cursor drops a removed Preset or Voice.** Every Preset and Voice Pool page
  the UI reads, and a Preset removal confirmation, now tell the cursor what each
  slot holds; a cursor entry whose slot is empty or holds another identity is
  cleared, so EDIT no longer reads available for something that is gone.
- **Voice > LFO keeps the selected LFO across a tab round trip** on the same
  Voice. The tab host keeps the page object but each visit rebuilt the LFO model
  at LFO 1; the selection is carried over while the cursor names the same Voice.

- Stage 6a follow-up: each layer of a stacked Preset now runs its own Voice's
  mod matrix (modulation tables are published per Track and layer into SDRAM,
  about 20 KB, and a Voice mod edit republishes every Track that plays it),
  where every layer used the first ref's mod slots. Key-map, pad sample and
  map-mode edits that would push a Preset referencing the Voice past 128
  flattened keys are now refused and rolled back (new
  `VOICE_ERROR_PRESET_TOO_MANY_KEYS`; the pad map page says so) instead of
  letting prepare drop keys.
- Project Load now restores each Instrument into the Pool slot it was saved
  from. Previously sparse slots were packed down on load (sounds saved in slots
  1 and 6 came back as 1 and 2), which would break numbered-slot addressing.

- Keep the Project session's embedded FatFs sector buffers in AXI SRAM in the
  direct-SWD image, preventing SDMMC writes through inaccessible D2 memory.

- Keep the resident SampleLoadJob and Sample sidecar reader in SDMMC-accessible
  AXI SRAM in the direct SWD debug image. Their FIL buffers previously landed
  in D2, causing valid WAV imports to report a format error.

- Instrument Browse initially opens `/wavex/instruments` and retains confirmed
  navigation on later visits. Daisy retries terminal Instrument load/probe
  replies when the transport queue is full; probes cannot displace a load
  result. The browser prevents overlapping loads and reports an unconfirmed
  result after its two-minute deadline instead of leaving a Loading hint.
  Lost-link readback and physical/listening acceptance remain open.

- Restore the default Daisy SRAM debug build with `-Og` and a debug-only
  late-initialized SDRAM runtime reservation. DMA placement, the 60 MiB sample
  arena, 64 KiB stack and minimum 16 KiB linked heap reserve are retained.
  ST-Link startup passes; persistence, debugger and loaded timing gates stay open.

- Sequencer Stop stays available while Pattern rows are stale or unreadable,
  in Grid and Locks views. Stop preserves backend tempo, clock and recording
  settings; Project installation configures its saved settings explicitly.
  Host regressions cover the change; loaded panel/MIDI acceptance stays open.

- EP4-001: bind sample metadata, marker/seam edits and waveforms to a Daisy boot
  nonce. Reboot or heartbeat expiry retires cached metadata, selected samples,
  pending edits and browser load/bind intent. Stale marker/seam commands and
  waveform chunks cannot reuse a new boot's sample ID. Reselection restores editing. Protocol 11
  requires matching frontend/backend images; saved formats are unchanged.
  Host regressions and firmware builds cover the fix; HV-034 remains open.

- EP4-004: the UI owner delivers polled encoder/pot movement directly after
  older queued keys, so a full input queue cannot discard consumed deltas.
  Fractional detents survive; extreme magnitudes saturate visibly rather than
  reversing or replaying later. Four host regressions cover pressure and routing;
  physical detent/latency acceptance remains open in HV-045.

- EP4-003: Display settings publish brightness requests; one UI service owns
  backlight writes, blank/wake state and retries. A completed older write cannot
  erase preview/rollback, and failed blank/wake retries on the next pass.
  Seven host regressions cover ownership and failure; physical timing stays open.

- EP4-002: screen blanking samples touch activity before its reference clock
  and rejects future activity as elapsed inactivity. Host regressions cover
  the cross-core ordering and millisecond rollover; physical wake checks stay open.

- DP-009: sample-arena extents use 16 KiB pages, reducing short-sample slack
  while preserving live addresses and foreground ownership. Bounded compact
  metadata covers worst-case fragmentation; release merges before consuming a
  slot and retains rejected handles. `SAMPLEMEM` and a repeatable card-backed
  Kit/Instrument bench expose requested/reserved bytes and live size bins.
  Fragmentation, exhaustion, pointer stability and reclamation regressions
  cover the smaller pages; physical storage/output qualification stays open.

- DP-007: stereo voices prepare filter tuning once and copy only coefficients
  into the right channel; integrators, drive, mode and reset behavior remain
  independent. Exact-output modulation/transition regressions and matched DWT
  screens cover the change. Sub-block update cadence and the mono path remain.

- DP-005: ordinary sequencer edits publish only dirty steps, rows or timing
  fields at the existing step boundary. Recording edits compose with them;
  replacements/launches retain full publication and retrigger/Stop ordering.
  Play/Continue no longer recopy unchanged Pattern data. Host event-stream
  comparison covers the previous full-copy policy, edit composition and barriers.

- DP-006: reconcile the PCM-locality audit with the already completed controlled
  source-memory experiment. Its 0.54% mean gain does not justify a general
  callback cache; retain the resident readers and conditional larger-working-set
  investigation without repeating the completed experiment or closing gates.

- DP-004: the live-note queue borrows an explicitly initialized, foreground-owned
  32 KiB serial ledger in CPU D2. Callback events, held-key state and atomic
  release watermarks remain in DTCM. Full-source, serial-wrap and release/Mono
  regressions preserve note identity while recovering static DTCM capacity.

- DP-008: profiling reports now consume immutable numbered windows while IRQs
  keep recording, preserving peaks and coherent 64-bit totals during printing.
  Optional ITM output makes one bounded attempt and counts drops. Regression
  tests cover handoff/DWT rollover and unavailable trace; the capture gate
  rejects legacy or missing outer windows while retaining diagnostic summaries.

- DP-003: Daisy UART RX now detaches a producer buffer under a short interrupt
  mask and copies/scans it with audio interrupts enabled. Two fixed CPU D2
  buffers preserve byte order and overflow recovery while protecting a span
  held by the foreground. Host ownership/framing tests and a selected loaded
  board screen pass; full burst/entry-delay/output acceptance remains open.
- DP-002: Daisy's newlib heap rejects out-of-region growth/shrink with ENOMEM,
  retains peak/failure counters and has a 16 KiB linker-enforced minimum reserve.
  Foreground conversion scratch moved to CPU D2, increasing the normal linked
  reserve to 34,616 bytes. `MEMSTATS` reports the heap and stack watermark from
  entry to main; `HEAPCHECK` and its board regression verify real newlib failure
  and recovery. Normal/profile builds pass; SRAM-debug capacity and full
  workload/physical acceptance remain open.
- DP-001: Daisy USB CDC uses fixed, separate FS/HS class records in CPU D2
  storage instead of allocating/freeing the general heap in USB interrupts.
  Three real-driver host lifecycle regressions and the normal device build
  pass; physical reconnect, DFU and loaded-audio acceptance remain open.

- FA-007: Process mutations retain admission/target identity separately from GETs.
  Missing backend admission becomes unconfirmed after five seconds and requires
  authoritative reconciliation; active jobs survive re-entry/reconnect without replay.

- FA-006: resident processing allocates and renders from one resolved output
  plan. Trim reserves only the effective Zone region and preserves shared sources,
  rebased markers, Undo and failure/cancellation cleanup.

- FA-005: generic resident PCM saves validate overflow-safe WAV geometry without
  the recording-duration cap. Native-rate long mono/stereo saves retain metadata;
  recording and Instrument dependency admission keep their existing limits.

- FA-004: Sample Manager and Browser share assignment readiness, naming and
  binding-specific replacement consent. Unknown targets cannot authorize writes;
  target changes during confirmation or loading require fresh consent.

- FA-003: pending note releases and timed auditions are serviced by the UART
  worker independently of LCD startup and LVGL, after releasing the TX mutex.
  Congested physical release latency remains an open hardware check.

- FA-002: USB Device/Host retirement shares source-owned press accounting;
  colliding wire addresses cannot cross-release. Pad Map/Sound auditions now
  expire and preserve queued releases across navigation and backpressure.

- FA-001: Bank recall/preload restores sidecars for cold dependencies, separately
  from private staging. Project snapshots and live Pool edits retain precedence.

- FA-008: reconciled canonical rendering and persistence summaries with the
  implemented foreground owners and current wire version; physical gates remain open.
- Sample browser hides dot directories, supports tappable ancestor breadcrumbs
  and touch scrolling through each bounded page, with More/Previous controls.
  Browser encoder events preserve movement beyond ten accumulated detents.
- Saved recordings accept Sample Edit changes without dismissing Recording.
  Enabled loop encoder edits keep the streaming minimum; metadata readback
  cannot replace marker positions during an active drag.
- Link diagnostics recognize current backend telemetry, rather than counting
  valid playhead, sequencer and editor replies as Unknown.

### Changed

- Incorporated the supplied Daisy H750 and ESP32-P4 embedded notes into the
  platform coding guides, code-review rules and Daisy/ESP32-P4/LVGL skills.
  Reviews explicitly trace worst-case callback work, linked placement, RX/TX
  cache ownership, frontend/backend boundaries and shared display traffic;
  ESP32 guidance links the applicable Daisy lessons while preserving measured
  allocation/placement decisions and open physical acceptance gates.

- Sample Edit offers an explicit Regular/Seam view selector while looping.


- Added independent Interpolated/Held reconstruction per oscillator, selected
  from Instrument → Osc → Shift and retained by sound Revert and WXI. Held
  reads the current accumulator frame without interpolation; capture processing
  stays offline. Host-grid approximation and next-note application are explicit.
  Selected connected-board HIL/DWT checks are recorded; complete 85% timing,
  physical/listening and recovery acceptance remains open.

- EII Process now filters and resamples to 27,700 Hz before stereo-linked peak
  normalization and mu-law quantization. The new resident buffer is immediately
  playable with Undo; Save As directs preparation to Process. Rate and mapped
  markers persist in the result; callback playback is unchanged by this step.

### Added

- Branch integration notes with preserved backup references, the HIL backlog,
  local integration exception and agreed ESP32 Core/RT1176 port plan. The
  record now includes the completed Voice/Preset merge, validated Core port
  checkpoint and common ROM build-input fix before the RT re-port.

- Import into a chosen Instrument Pool slot (protocol 15): a WXI or SFZ load
  with `INST_OP_FLAG_POOL_SLOT` creates an unassigned sound at a chosen empty
  slot or the first free one without touching any Track, and a Bank Add of a
  single slot can name its destination Pool slot. An occupied target is
  refused and nothing changes. On the Sounds page, Import... on an empty slot
  imports from a file or from one slot of a Bank.

- Sounds page (UI v3): the 128-slot Project Instrument Pool as a 4x4 grid on
  eight pages, with Assign (Track picker, confirms before replacing), Duplicate
  to first free slot, Copy/Move with swap and Replace confirmation, Rename,
  Remove (confirms and unassigns Tracks), New Keys/Kit, Export selected as a new
  Bank. Root menu Bank key renamed Sounds and opens it; Banks page gains a Shift
  key back to Sounds.
- Instrument Pool slot commands (protocol 14, backend): `MSG_POOL_PAGE_REQ`/
  `MSG_POOL_PAGE` read the Pool 16 slots at a time with each sound's identity,
  revision, Tracks, mode, zone count and name, plus a whole-Pool generation.
  `MSG_POOL_OP` assigns a sound to a Track or unassigns it, duplicates it to
  the first free or a chosen slot (replacing an occupied slot, whose Tracks
  then play the copy), moves it (swapping with an occupied slot, Tracks keep
  their sounds), renames, removes (its Tracks become empty) or creates a new
  empty Keys or Kit sound. Each command names the sound it expects by identity
  and revision, replacement and removal need confirmation, and only Tracks
  whose sound changes are stopped. The Pool page that sends them follows.
  Daisy image: +3,288 B QSPI text and +640 B AXI SRAM; ITCM and DTCM unchanged.
- Bank import backend: `MSG_BANK_IMPORT` (protocol 14) copies selected slots
  of the open Bank into the Instrument Pool. Add keeps each sound's own slot
  number when free, otherwise the first free slot, and never replaces a sound;
  Replace uses the same numbers, needs confirmation and retargets only the
  Tracks that used a replaced sound. The whole selection stages privately and
  commits all or nothing. A preflight first sums the selection's new sample
  audio (each file once) against free memory and Sample Pool records and
  refuses a shortfall before staging. `MSG_BANK_IMPORT_RESULT` then reports
  each sound's destination slot and the needed/available memory. Replace
  complete set (`BANK_IMPORT_ALL`) makes the Pool the whole Bank: after the
  preflight credits the outgoing set, it stops every Track, releases the old
  sounds (keeping samples the new set uses), loads each sound separately and
  reports late failures as `BANK_PARTIAL`; Tracks keep their slot numbers.
- Banks page (first UI v3 page): the open Bank as a 4x4 grid of slots on eight
  pages, opened from the root Bank key and Project → Shift → Banks. Select
  sounds and Add selected (no confirmation), Replace selected or Replace all
  with a preview of the Tracks that switch sounds, Save as Bank, Open and New.
  Results list moved sounds and memory shortfalls; the earlier Bank Manager is
  under Shift → Slot tools. `TrackBindingMessage` gains `pool_slot`.
- Save as Bank / Export selected: `MSG_BANK_EXPORT` writes all occupied (or
  selected) Instrument Pool slots to the same numbers of a new named Bank,
  which then opens. Existing files are never replaced. The Daisy dispatches imports and the ESP32 can send them;
  Bank Manager controls are still to come.

- Instrument Sample Map opens without Shift, with visible Pads/Keys mode,
  single or ordered multiple Sample Pool assignment, keyboard spreading,
  consecutive pad filling, Stop batch and normal-key Actions. Both oscillators
  support pad assignment. Mode conversion confirms changed ranges and rejects
  hidden zones; revisioned map commands require paired protocol-13 firmware.

- Added nine Daisy allocation and real-time efficiency review findings to the
  roadmap, incorporating refined callback guidance, source evidence, linked
  memory margins and validation criteria. USB interrupt allocation, unchecked
  heap growth and UART interrupt masking lead the open backlog.

- Added four ESP32-P4 review findings to the roadmap covering backend-session
  sample identity, screen blanking, backlight ownership and input backpressure,
  with source evidence, regression criteria and open hardware acceptance.

- Added a firmware architecture audit handoff to the roadmap with eight open
  remediation tasks, implementation ownership, regression criteria and hardware
  gate links. Firmware behavior and existing acceptance gates are unchanged.

- Added an offline implicit nonlinear-feedback ladder variation, six host tests
  and reproducible raw/RMS-matched A/B WAV renders against the existing ladder.
  Documented the SSM2044/Chamberlin distinction and a separate resonance bass-loss
  comparison. Device filters remain unchanged; listening, circuit calibration
  and DWT/capacity acceptance remain open.

- Opt-in Mirage DOC32 oscillator playback with a selected 8 MHz/32-slot scan
  clock, 16-bit frequency-word pitch steps, PCM8 amplitude hold and fractional
  DAC-edge interval integration at 48 kHz. Sound Revert/WXI retain the mode;
  existing Interpolated/Held sounds retain their meanings. Long regions/stereo
  are explicit WaveX extensions; factory timing and analog fidelity remain open.
  Eight normal-image HIL cases and selected physical continuity checks pass;
  ten-minute DOC32 peak is 75.43%, leaving broader capacity acceptance open.

- Recorded connected-board EII/Held validation: three ten-minute matched
  runs peak at 70.68% / 71.14% / 64.87%, with Held mean 16.67% below candidate
  Interpolated and zero reported underruns. Short calibrated physical probe
  captures detect no discontinuity. Six final-profile HIL tests pass; complete
  physical/listening, recovery and capacity acceptance remains open.

- Added Emax-inspired 27,778 Hz/12-bit, DSS-1-inspired 32,000 Hz/12-bit and
  Mirage-inspired 30,000 Hz/8-bit offline capture recipes in Process. They
  filter/resample into private PCM16, preserve level and use the existing
  immediate audition, one-step Undo and separate Save lifecycle. Playback
  reconstruction remains an independent oscillator choice. Circuit/listening
  equivalence and complete hardware acceptance are not claimed.

- Added immediate resident sample processing from Key/Pad Map with one-step Undo,
  private PCM buffers and safe retirement. Normalize, reverse, trim and gain/fade
  printing publish to the selected zone for keyboard audition; saving is separate.
  Instrument/Project saves materialize unsaved dependencies. Panel/listening
  acceptance remains open.

- Defined the revised offline-edit target: render a new resident sample, make
  it immediately playable with Undo, and save separately. The design specifies
  resampling before peak normalization and independent Interpolated/Held selection.
  The shared lifecycle also covers normalize, compression,
  excitation and later sampler profiles. Firmware behavior is unchanged.

- Closed the current callback experiment round with measured rejection evidence:
  deferred DSP skips eight of sixteen setups in the worst diagnostic callback,
  but admission/queue/render costs still dominate. The 80% target remains open;
  restored the exact accepted normal firmware and preserved all hardware gates.

- Recorded deferred DSP on accepted placement: peaks of 83.06% / 99.66% and
  a higher mean reject the candidate. Archived provisional SRAM changes and
  reproduced the accepted firmware binaries with all 997 tests passing.

- Recorded the deferred-DSP/group/render/runtime combination: 1,001 tests pass,
  but peaks remain 81.62% / 80.93% and mean rises versus the prior combination.
  The candidate is not retained.

- Recorded deferred voice DSP against a one-byte, address-matched eager control:
  999 tests pass, but mean is unchanged and repeated peaks remain above 80%.
  The isolated candidate is not retained.

- Recorded address-matched PLD/NOP prefetch trials: short peaks of 76.76% /
  76.72% fail longer qualification at 91.01%. The hints are not retained.
  Consolidated the callback roadmap around remaining validation/design work.

- Recorded the validation-cache combination: 1,000 tests pass, but the repeat
  peaks at 83.87% with only a 0.09% mean change against the prior combination.

- Recorded private batch-validation reuse: 999 tests pass, but mean rises
  about 0.44% against group caching and peaks remain 86.60% / 85.55%.

- Recorded the combined group/render/runtime candidate: 999 tests pass and
  mean falls about 1.27%, but the repeated peak reaches 81.93%. The 80% target
  and independent output/recovery gates remain open.

- Recorded and rejected immutable held-policy reuse: 998 tests pass, but
  mean is unchanged and peaks remain 89.71% / 90.05%.
- Recorded and rejected the held-key free-slot bitmap: 999 tests pass, but
  callback mean rises about 1.07% and peaks remain 88.51% / 87.54%.

- Recorded matched debugger controls: five cycles per image pass, with exact
  SRAM code readbacks. The earlier UNALIGNED fault remains unreproduced and
  unexplained; hardware recovery acceptance stays open.

- Recorded ten-minute burst attribution: remaining expensive callbacks combine
  19/35 admissions and 12/16 voice starts, with no recorded IRQ overlap.
  Admission and live-queue work remain the next measured optimization targets.

- Recorded specialized Mono/stereo rendering: short-run mean falls about
  0.73%, but ten-minute qualification reaches 86.37% with seven >=80% callbacks.
  The 4.2 KiB ITCM expansion remains experimental; longer attribution follows.

- Recorded the unpadded runtime-helper retest: about 0.61% lower mean than
  the earlier D2 candidate, but peaks are 74.96% / 85.68%. The target, output
  checks and debugger-fault investigation remain open; placement is provisional.

- Recorded matched two-body live-batch ITCM placement: mean changes only
  about -0.03% and peaks remain 82.81% / 94.18%. The diagnostic layout is not
  retained; integrated SRAM-helper qualification remains the next timing step.

- Recorded address-controlled runtime-helper SRAM placement: about 0.33%
  lower mean and 75.30% / 75.66% short peaks. Startup-used shared code stays
  in QSPI; integrated, longer-load and output qualification remain pending.

- Recorded the combined batch-group/exact-frame trial: 998 Daisy and 514
  shared tests pass, but peaks remain 86.65% / 83.10% without a mean gain.
  The combination is not retained; capacity and output gates remain open.

- Recorded and rejected starting the sample loop at its active offset:
  callback mean rises about 5.04% despite fewer source-level checks. The
  existing loop remains; peak and independent output qualification stay open.

- Recorded and rejected redundant-source-reset and retained exponent-memo
  trials: means barely change and callback peaks remain 86.9–88.7%. Existing
  source/modulation initialization is restored; capacity/output gates stay open.

- Recorded owned batch-group caching and integrated exact-frame arithmetic:
  neither reaches repeatable sub-80% peaks. Original admission validation and
  trigger-record size are preserved; combined and longer qualification remain.

- Recorded the byte-controlled sample-memory experiment: SRAM lowers callback
  mean about 0.54%, but peaks remain 86.6–86.9%. The fixture-only relocation is
  not retained; independent output and full capacity acceptance remain open.

- Recorded focused SRAM burst attribution and rejected validated-layer/shared
  exponent caches: both raise mean cost, and the exponent cache's under-80%
  first peak fails to repeat. Existing admission and modulation behavior stay
  unchanged; sample-memory and per-batch grouping experiments remain open.

- Recorded the integrated SRAM callback candidate: about 1.13% lower mean and
  88.02% / 89.23% peaks against fresh 98.68% / 98.76% references. Placement
  remains provisional: a debugger-sequence fault, the 80% target, longer load
  and independent output validation are unresolved.

- Added Save As **EII prep**: stereo-linked peak normalization followed by
  offline 8-bit mu-law encode/decode to a new PCM16 WAV at the source rate.
  Sidecar/Project persistence and Pool metadata retain its preparation tag.
  The live callback is unchanged; held-DAC playback and capture-rate conversion
  remain backlogged. Hardware listening, UI, recovery and render-load acceptance
  remain open in HV-043.

- Bound callback burst work with changed-Track schedule refresh, unchanged-top
  held-key fast paths and small-slot admission counts; debug USB now yields to
  audio DMA. The measured combination passes 994 tests and repeats at 82.24% /
  81.80% peaks. New detail-only arp/sort scopes narrow remaining work. The 80%
  target, integrated retest and independent output/listening gates remain open.

- Recording now publishes changed Tracks at the existing step boundary,
  preserving gate release, target changes, motion locks and replacement behavior.
  993 tests pass; paired screens reduce >=80% callback frequency about 96.7%.
  A byte-controlled copy trial confirms local savings. Combined scheduler/
  recording screens reach 84.4% / 102.3% peaks with 19 total >=80% callbacks;
  rare overruns, output continuity and physical listening remain open.

- Skip scheduler sorting when events are already strictly ordered, retaining
  original equal-key/unsorted behavior. Paired screens reduce >=80% callback
  frequency about 15.9%; isolated deadline breaches and output gates remain.

- Recorded and rejected incremental admission slot counting: 990 tests pass,
  but paired callback screens show unchanged >=80% frequency and an overrun.

- Added a detail-only Pattern-commit scope after scheduler attribution left
  about 46k cycles in transport/boundary work; normal/profile images are
  unchanged. Recording-copy and USB-preemption experiments remain pending.

- Recorded and rejected the shared ITCM admission-helper trial: mean cost
  increased about 0.41%, with unchanged >=80% callback frequency. Existing
  admission semantics remain; recording-copy and IRQ attribution continue.

- Recorded address-controlled live-batch placement: unchanged mean and >=80%
  frequency, with lower observed peaks against the padded QSPI control but no
  established production capacity gain. Diagnostic relocation is not adopted.

- Added detail-only scheduler, Pattern-exchange and playhead-publication scopes
  to narrow burst peaks; normal and detail-OFF binaries remain byte-identical.

- Recorded handoff-focused and one-byte controlled prepared-envelope trials.
  Precalculation reduces local setup time but shows no consistent whole-callback
  or deadline gain; the experimental record/view is not adopted. The roadmap
  now targets remaining QSPI live admission and scheduling work, with balanced
  reboot/repeat controls and physical output/capacity gates still open.

- Detail-only callback scopes distinguish note admission, prepared-layer
  materialization, map refresh and acquired live-parameter application.
  Matched burst diagnostics identify repeated admission/scheduling ahead of
  envelope setup; normal and detail-OFF firmware remain byte-identical.

- Recorded matched parameter-lock experiments: rejected compact position
  snapshots after a 0.194% mean regression; retained only an empty-list fast
  return with neutral whole-callback timing. Added repeated/order-independent,
  dual-source boundary and zero-count regression coverage; output faults and
  capacity gates remain open.

- Profiling-only physical output probe, direct SSL capture helper and continuity
  analyzer with clock-drift and injected-fault controls. Probe-disabled images
  are unchanged and probe logs cannot pass the capacity gate. A 240-second
  physical capture found two anomalies consistent with 7–8 stale samples
  during isolated callback overruns, despite zero SD underruns; output
  continuity, listening and full capacity acceptance remain open.

- Recorded and rejected the owned trigger return-value optimization: redundant
  default copies disappear, but means rise 0.32–0.38%; the ordinary workload
  improves its 80% count while the layered workload shows no reliable deadline
  benefit. All 984 Daisy tests pass; the accepted implementation is restored.

- Profiling-only callback threshold counts, over-budget frequency and consecutive
  runs, published through a snapshot mailbox with explicit window IDs. The host
  report supports short diagnostic summaries and reports missing windows; the
  outer capacity gate and normal firmware remain unchanged.

- Recorded and rejected typed compact trigger composition: all 976 Daisy
  tests and three builds pass; four maps save 814,080 SDRAM bytes without
  a full-trigger template copy, but fresh controls show 0.96–0.97% higher
  callback means and mixed peaks. Original trigger records remain active.

- Clarified that zero SD stream underruns and internal recordings do not prove
  output-DMA continuity during callback overruns. Added the independent output
  capture/listening procedure to the open hardware-validation backlog.

- Recorded and rejected the shared-template compact zone layout: 292 focused
  tests and three builds pass; four maps save 799,744 SDRAM bytes, but paired
  callback means rise 1.55–1.56%. Original prepared records and the retained
  direct output accumulation remain active.

- Recorded and rejected foreground fade-frame preparation in the current
  record layout: 307 Daisy and six shared tests pass, but triggers grow
  312→328 bytes and four maps grow 64 KiB. Fresh controls show a 1.49–1.54%
  mean regression despite removing three callback division call sites.

- Recorded and rejected voice gate-frame caching: 230 focused tests preserve
  exact releases and mapping invalidation, but fresh melodic controls show a
  0.72% mean regression and worse paired peaks. Original gate calculations
  remain active; no extra DTCM is retained.

- Recorded and rejected primary-event frame caching: 110 focused tests and
  three builds pass, and means improve about 0.19%, but both paired peaks
  worsen. Original scheduling remains; the untimed console-drop failure and
  unmeasured external-servo cost are preserved in the evidence.

- Recorded and rejected the arpeggiator pitch-order cache: 43 focused tests
  and three builds pass, but matched means rise 0.06–0.08% for 256 bytes of
  added arp state. Slightly lower short-run peaks do not establish headroom.

- Recorded and rejected guarded arp-event insertion: 43 focused tests preserve
  existing equal-key admission behavior, but matched means rise 0.43–0.44%
  with mixed peaks. The original combined event sort remains active.

- Recorded and rejected the inline LFO idle-path split: 121 focused tests and
  three builds pass, but fresh control screens confirm a 0.16% mean regression
  with mixed peaks. The existing ITCM LFO implementation remains active.

- Recorded and rejected the committed sequence-release mask: 65 focused tests
  and three builds pass, but callback means rise 1.55–1.56% and both peaks
  worsen. The committed playback-row scan remains active.

- Recorded the Mono held-key occupancy-count experiment: 22 focused tests and
  three builds pass, but callback means rise 0.163% / 0.169% and the worst peak
  rises to 97.78%. Restored the existing bounded scan; full-ledger device pressure
  and capacity acceptance remain open.
- Added an optional, readback-verified pitch-follow workload to callback timing.
  The sample-rate LFO-limit cache trial passes 121 tests and three builds but
  raises means 0.17–0.19%; the existing implementation remains active.

- Recorded and rejected a bounded LFO sine polynomial: 140 focused tests and
  three startup-audited builds pass, but callback means rise 0.31% in both
  screens. The CMSIS kernel and accepted ITCM sine table remain active.

- Recorded and rejected a bounded modulation exponential polynomial: numerical
  sweeps, 136 focused tests and three linked/startup-audited builds pass, but
  callback means rise 0.28% in both screens. Existing libm mapping remains.

- Recorded and rejected the cutoff-lock `powf` to `exp2f` substitution: the
  full-input numerical sweep and three builds pass, but fresh matched controls
  show flat callback means and mixed peaks. Original cutoff mapping remains.

- Recorded and rejected isolated `tanf` range-reduction placement: 51 focused
  tests and three startup-audited builds pass, but means rise 0.18–0.19% for
  608 more ITCM bytes without dependable worst-case headroom. Helper stays QSPI.

- Recorded and rejected caching the scheduler frame-anchor conversion: 78 timing/
  transport tests and three builds pass, but matched means remain flat with no
  consistent peak benefit. Original scheduler state and open gates remain.

- Recorded and rejected foreground recording-meter normalization: wide-sum and
  partial-block tests pass, and callback divisions move, but the larger snapshot
  regresses whole-workload means 0.48–0.49%. Original meter storage remains.

- Recorded and rejected firmware-target LTO: three builds and linked startup/
  HAL audits pass, but hot functions return to QSPI, callback means regress
  6.44%, and peaks reach 145.75–148.32% of the deadline. Non-LTO remains active.

- Recorded and rejected moving output RMS roots into foreground telemetry:
  means regress 0.57–0.58% despite smaller ITCM. Linked code confirms the original
  normal path already uses hardware roots; callback RMS and open gates remain.

- Recorded and rejected code-only `powf` relocation: startup audits and three
  builds pass, but callback means regress 0.25–0.28% without a repeatable peak
  improvement. The implementation stays in QSPI; capacity gates remain open.

- Recorded and rejected isolated `powf` logarithm-table placement in ITCM:
  byte-identical coefficients and safe startup ordering pass, but paired callback
  means regress 0.34–0.36%. Original placement and open capacity gates remain.

- Recorded two rejected per-callback modulation-table view variants. Tests
  preserve slice advancement and LFO-rate feedback, but measured means regress
  0.43–0.47% and 0.83–0.88%. Existing resolution and open capacity gates remain.

- Recorded DTCM mixer/master/meter and isolated master-only placement trials.
  Combined means regress 0.25–0.35%; master-only means are flat. Original
  placements remain, with the fresh reference's 100.7467% deadline breach and
  open capacity/physical gates preserved.

- Recorded two rejected SVF second-stage preparation variants. Small mean gains
  in the first came with higher observed peaks and extra ITCM; the smaller cached
  variant regressed means. Linked code already removes the duplicate ladder
  loop calculation. Original filters and open capacity gates are preserved.

- Recorded and rejected the disabled-CV mailbox guard: paired callback means
  regress 0.63–0.67% despite smaller code/state, and one peak reaches 100.6462%.
  The original callback path and open capacity/physical gates are preserved.

- Recorded and rejected code-only CMSIS sine relocation: the linked kernel
  reaches ITCM, but matched means show no useful gain and the repeat peak is
  99.9860%. The kernel stays in QSPI; table placement is measured separately.

- Recorded and rejected the empty-command-queue initialization guard: matched
  callback means rise 0.13–0.14%, and a fresh identical reference remains close
  to its earlier timing. The existing queue path remains; a 100.5190% repeat
  peak keeps capacity acceptance open.

- Recorded and rejected two inline-DWT timestamp variants: plain and
  compiler-barrier reads show small mean regressions in matched screens. The
  existing timer implementation remains; a 100.6290% peak preserves the open
  capacity gate.

- Recorded and rejected the Pattern-exchange idle fast-path experiment: matched
  callback means regress 0.49–0.53% despite avoiding its idle QSPI call. The
  original ownership state machine and open capacity gates are preserved.

- Added region-fade controls and device readback checks to the combined callback
  benchmark. Recorded two rejected fade-cache variants: local copies improve
  fade-enabled means but regress the common crossfade workload and consume extra
  DTCM. The accepted renderer and open capacity gates are preserved.

- Daisy detailed callback profiling separates sample-loop rendering from slice
  setup, modulation-matrix evaluation from source preparation, and sequencer
  work between child stages. These bounded nested measurements use the existing
  same-block snapshot and compile out of normal firmware.

- Daisy detailed callback profiling now correlates per-IRQ overlap and
  IRQ-to-callback dispatch cycles with each peak block, using bounded storage
  and foreground-only reporting. Inclusive/exclusive stage timing corrects
  double counting of shared live/sequencer batch work. Normal builds omit the
  diagnostic vector wrappers; true interrupt-entry latency remains unmeasured.

- Recorded the combined-load callback checkpoint and same-block peak attribution:
  detail-OFF peak 121.8796% exceeds the deadline; lowering USB debug IRQ priority
  did not eliminate breaches. Documented 13,824 bytes of normal AXI static margin,
  UART saturation, diagnostic limits and remaining capacity/import gates.

- Daisy USB copies now permit resident notes and sequencer playback between idle
  preparation and final publication/cleanup. Prepared sector maps remove FatFS
  calls from the copy phase; single-sector USB/SD DMA steps, bounded command
  polling, transfer watchdogs and explicit cancellation ownership keep foreground
  work bounded. Controller failures require restart. Streamed audition remains
  excluded; real-FatFS/dispatch/UI tests and HV-042 retain the hardware boundary.

- Settings → MIDI now saves Linear, Soft, Hard or Fixed 100 input velocity
  curves. DIN and both USB roles share one mapping before note admission;
  releases, held-note identity and programmed Pattern velocities are preserved.
  Failed saves retain the active curve; physical acceptance remains HV-041g.

- Display settings now offer Off/1/5/10/30-minute screen blanking. Save display
  persists brightness and timeout together, migrates existing brightness
  preferences, and retains confirmed values on save failure. Backlight wake
  is confirmed only after successful I/O; physical checks remain HV-041f.

- Settings → MIDI can save clock output routing as Off, DIN, USB or Both.
  Successful saves apply immediately; removed outputs discard clock backlog
  and receive Stop. Failed saves preserve the route, which is independent of
  Project and USB Device/Host mode. Physical acceptance remains HV-041e/HV-014.

- Daisy-owned USB sample import with a read-only MSC host, local WAV-to-SD copy,
  no-overwrite publication and Settings → Storage browser/progress/cancel UI.
  ESP32 OTG remains available for MIDI; no PCM crosses the MCU link. Import
  requires idle audio for preparation/publication; resident playback is allowed
  during prepared copying. Host coverage and build checks accompany the feature;
  physical/recovery/headroom acceptance remains open in HV-042.

- Completed Project ownership of global LFO settings and preserved half-step recording quantization in WXP 1.7; documented setting defaults/save/reset scope and corrected Settings persistence and MIDI-clock guidance.

- Scenes now recall all 16 Track levels, pans and mutes as one callback-owned
  snapshot at the next four-beat bar, or next audio block when stopped. Short
  gain/pan ramps preserve master and solo; Stop/seek cancels queued recall.
  Correlated queued/recalled UI state and Project conflict guards prevent
  partial application or stale readback. HV-040 retains listening and full-load
  acceptance.

- Root menu Shift → Scenes now shows eight Project-owned mix snapshots, with
  naming, confirmed replacement/clearing and a Project files shortcut. Fresh,
  correlated backend status gates edits; disconnect and timeout never replay
  mutations. Quantized Recall remains disabled. HV-040 owns hands-on acceptance.

- Confirmed sample Save As results now offer Shift → Review copy. Load the
  result into the Pool, compare source/result audition, then open the existing
  pad or key assignment editor. Correlated load replies gate assignment;
  timeout, disconnect and page exit never replay a load or replace a Track.
  Physical listening and assignment acceptance remain open in HV-039.
- Sample Edit Save As now cycles Range All/Trim/Loop. Render loop writes the
  enabled PCM16 loop's repeating period, with the stereo crossfade baked in,
  to a new WAV. Its sidecar clears crossfade and fades to avoid applying them
  twice. Source audio and Track assignments remain intact; HV-039 owns listening
  and loaded-playback acceptance.
- Offline sample save/render jobs now adapt their PCM scan/copy chunk size from
  measured DWT step time and report maximum cycles and 2 ms target overruns.
  SD and file publication latency remain unbounded; HV-039 tracks measurement.
- Daisy now dispatches Scene GET/STORE/CLEAR to the Project session and returns
  a correlated eight-slot status. RECALL explicitly reports not-ready until
  its atomic, quantized handoff and frontend controls are implemented.
- Reserved correlated Scene GET/STORE/RECALL/CLEAR and eight-slot status wire
  layouts with round-trip tests. Dispatch, quantized Recall and UI controls
  remain open.
- The Daisy Project session can capture accepted Track gain, pan and mute into
  a named Scene slot. Save/Load retains the snapshot and Project New clears it;
  wire, Recall and menu controls remain to be implemented.
- Sample Edit Save As can reverse complete PCM16/24 frames in bounded offline
  reads, with or without Trim. New sidecar region/loop markers are mirrored,
  fade directions swap, and Reverse can combine with PCM16 Level/fade prints.
  Physical audition and loaded-playback checks remain open in HV-039.
- Sample Edit Save As can print saved region fades into a new PCM16 WAV,
  alone or with Trim and Level. The new sidecar clears printed fades; an
  active loop crossfade is refused pending its separate render path. Physical
  audition, card recovery and loaded-playback checks remain open in HV-039.
- Project files can now carry eight named Scene snapshots of all 16 Tracks'
  gain, pan and mute settings. The optional bounded records round-trip without
  changing older Project loads; Scene Store/Recall and menu controls follow.
- Sample Edit's pending Save As job now offers Cancel. A correlated cancel
  stops the Daisy file job, closes handles and removes its owned temporary
  output; the UI waits for terminal status before enabling another save.
- Sample Edit Save As can normalize PCM16 to full-scale peak, with or without
  Trim. Daisy scans and renders in separate bounded passes; the new sidecar
  resets gain to unity. Loaded playback and card recovery remain open in HV-039.
- Sample Edit Save As now also offers `Level: Gain` to print the selected
  sample-wide gain into a new PCM16 WAV, alone or with Trim. The new sidecar
  resets gain to unity while the source and live sample remain unchanged.
- Sample Edit Save As now offers `Trim: On` to render START–END into a new
  PCM WAV in bounded Daisy main-loop chunks. The source and current Track
  remain untouched; the new sidecar rebases retained loop markers. Card and
  loaded-playback acceptance remains open in HV-039.
- Bank Save copy can include its referenced WAVs. The frontend asks for an
  explicit `WAVs: Off/On` choice; the Daisy checks dependencies and free space
  before copying into the new Bank's sample folder, then publishes the new
  `.wxb` only after every copy and write succeeds. Physical portability,
  recovery and loaded-audio acceptance remain open in HV-038.
- Display brightness now has an explicit NVS Save action. Saved brightness is
  restored at boot; leaving with an unsaved preview restores the confirmed
  level. Flash writes run on the application loop. Reboot and panel checks
  remain open in HV-018c.

- Project-wide MIDI Bank Select: assign up to 128 stable Bank numbers across
  the full CC0/CC32 range in Bank Manager's MIDI banks tab. Project Save/Load
  retains the map. CC selects an address; Program Change atomically recalls
  its Bank slot to matching enabled Tracks. Failed recall preserves the active
  Bank and sounds. Physical MIDI, panel and recovery acceptance remains open
  in HV-037.

- **Save with samples** for Instruments: `INST_OP_SAVE` with the new
  `INST_OP_FLAG_WITH_SAMPLES` copies every referenced WAV into
  `/wavex/instruments/<name>/` and writes the zones' paths relative to the
  `.wxi`, so the file and its folder move between cards together. Zones that
  share a sample share one copy, and two different files with the same name
  are told apart by a Pool-id suffix. The name, card space and source files are
  checked before copying starts. A failed copy removes its partial file, and
  the Track keeps playing throughout. Loading a `.wxi` now resolves relative
  zone paths against the file's own folder. The flag uses half of a reserved
  byte pair in `InstOpMessage`, so the wire layout and `PROTOCOL_VERSION` are
  unchanged. Pad Map and Key Map now offer a `WAVs: Off/On` choice when naming a
  Save copy; the page waits while readback confirms the copy is still busy.
  `tests/hil/test_instrument_file.py` checks save, save with samples, reload,
  a zone-less kit and the refusals on hardware.

- Expanded correlated directory browsing to 500 entries using protocol 10 and
  16-bit cursors, with a fixed 20-entry frontend cache. Sample and Instrument
  browsers gain page navigation; Bank Manager Open lists saved Banks while
  retaining typed-name opening. Both MCU images must be updated together.

- Added an SRAM-only Daisy SD diagnostic with no audio engine or inter-MCU
  link: repeated bulk and WAV-shaped writes, sync/remount, exact byte readback,
  and retained failure files. It preserves the persistent QSPI firmware.
  Selectable comparisons reuse production disk/IRQ wrappers, mount code and
  the SD probe, with separate peripheral-init and silent-callback modes.
  Synthetic callback occupancy and AXI/QSPI read traffic separate interrupt
  duration and memory traffic from WaveX engine activity. An explicit QSPI
  build supports XIP/cache-refill comparisons and software DFU restoration.

- Added the design's shared controls (segmented, toggle, stepper, cycle, hint,
  card and encoder badge helpers) and one name-entry sheet with the WaveX
  keyboard maps, deferred confirm/cancel and FAT-safe filtering; value tiles
  gained an encoder badge, caps captions and the accent fill.

- Relaid every mock page of the UI v2 design out of the shared controls: Main
  Menu as a 4x2 card grid with Open/Project files/Patterns/Songs/Bank keys;
  Project with all sixteen Track cards, a MIDI stepper, level/pan tiles and a
  mute toggle; Mixer strips with rails, instrument names, pan markers, lit
  Mute/Solo and header tabs for the two halves; Sequencer with seven badged
  cards, flat step cells, header step-window chips and Notes/clock softkeys;
  Pad Map and Key Map with an inspector, a zone map and a choke stepper;
  Sample Browse with breadcrumbs, taller rows and a Load-to stepper; Sample
  Edit with a taller tagged waveform, LOOP toggle and CHANNEL segmented
  control; Record with a state hero card, meters and Rename through the name
  sheet; Polyphony and Global LFO as segmented/toggle/cycle cards with a shape
  preview; Settings as two-column row cards (MIDI grouped into INPUTS/CLOCK);
  Diagnostics as a 4x2 card grid with a LINK pill; and one name sheet on every
  naming screen. Every page keeps its console verbs, readback rules and
  idle-no-redraw tests; visual and touch checks on the panel remain open.

- Added USB MIDI 1.0 host support for a directly connected adapter on the
  first cable, plus a saved Settings → MIDI Device/Host port-mode choice
  applied after restart, connection and save feedback, and MIDI clock output.
  Hardware acceptance remains open.

- Extended filter research with self-oscillation and circuit-nonlinearity
  comparisons, primary ladder-paper findings and a proposed DSP-cost admission
  budget for trading polyphony for quality. Runtime behavior is unchanged.

- Added virtual-analog filter design notes grounded in the existing TPT SVF,
  ZDF ladder and measured topology costs, with primary references and an
  unscheduled, capacity-gated plan for modulation and antialiasing
  comparisons.

- Added revision-checked Instrument Tags editing with Apply/Revert and WXI
  persistence. Instrument Browser can filter the eight categories using
  bounded, cooperative metadata reads without loading sample audio; wire
  protocol and bench/HIL request encoders now use version 9.

- Added Record → Shift → To pad / To keys: wait for the saved take's Done
  acknowledgment, then choose and explicitly assign a destination in the
  existing map editor. Failed/stale replies, link loss and navigation cannot
  assign a take.

- Extended SD diagnostics with card/silicon identity,
  payload/directory/cadence comparisons and guarded debug-only aligned-buffer,
  hardware-flow-control and transfer-spacing experiments. Production defaults
  remain unchanged; repeated recorder trials retain the unresolved CRC failure
  and physical isolation gate.

- Added retained first-failure SD disk/IRQ diagnostics and a debug-only,
  cooperative scratch-file write/sync/readback probe. The bench runner
  compares size, transfer chunks, buffer alignment and WAV-like offsets
  without raw-sector writes or changing production clock negotiation.

- Added Instrument modulation destinations for oscillator mix and LFO 1/2
  rates, with runtime evaluation, touch selection and WXI/protocol round-trip
  coverage.

- Added live Play-control lock capture for the armed Track while recording;
  callback-owned pattern epochs reject stale updates and sparse lock
  publication limits each capture to the touched steps.

- Added recording from codec stereo, codec left/right or the internal
  post-master mix, with threshold and pre-roll capture, source meters,
  optional input monitoring, immediate audition through a normal Pool
  identity, WAV plus sidecar saving and assignment of the saved sample.
  Capacity and full physical acceptance remain open.

- Added an Instrument arpeggiator with six modes, octave and division
  controls, gate and latch behavior, velocity modes, revisioned Apply/Revert
  handling and an optional backward-compatible WXI chunk.

- Added session-owned global LFO settings with a dedicated edit/reset page;
  Instrument Apply/Revert and Save do not alter the global settings.

- Added held-step encoder editing for parameter locks and an authoritative
  lock-eviction notice when a new lock replaces an existing one.

- Added authoritative received MIDI note, CC and clock counts to diagnostics.

- Instrument modulation now accepts MIDI CC1 (Mod Wheel) and channel pressure
  from DIN/USB, routed per Track with CC121 reset and coalesced callback
  snapshots. Both sources are selectable on the Mod tab.

- Sample-save failure logs now preserve the failing phase, copied bytes, FatFS
  file errors and original SD peripheral error before cleanup.

- Sample Edit CHANNEL selection now applies Recorded, Left, Right or Mono Sum
  consistently to audition, new resident notes and waveform views, with
  labelled mono traces and waveform cache invalidation.

- Sample Edit stereo-linked zero-crossing Snap and correlated seam checks,
  plus a 0–20 ms playback loop crossfade shared by resident voices and
  streamed audition. The overlap shortens the loop period; raw waveforms stay
  unchanged. Standalone sidecar 1.1 and Project 1.4 persist the setting and
  read older crossfade-off files. Editing an audition clears old queued PCM
  before replay. Protocol 7 requires matching firmware on both boards;
  physical listening and full phase acceptance remain tracked in HV-026.

- Sample Edit now offers standalone Save and Save As: validated WXCF sidecars
  retain trim/loop/gain/fades and channel metadata; Save As cooperatively
  copies the complete WAV to a new name without overwriting sources. Fresh
  standalone loads, Instrument imports and stream opens restore saved
  defaults, while Project snapshots retain their own edits. Backup recovery
  and correlated save status are covered by host tests and short/multi-minute
  two-board save/recall checks; physical recovery, listening and capacity
  remain open.

- Added melodic rows with four note lanes, musical tick gates including
  explicit holds, callback-clock step/live capture with Off, step and
  half-step quantization, held-pitch erase and Stop cleanup. The confirmed
  Step Notes UI edits lane note, velocity and gate values, cycles all capture
  modes and gives transient confirmed-step feedback for recording and erase;
  queued pre-rebind presses are excluded from recording, and manual lane
  replacement invalidates held-capture gate ownership. Pattern 1.1 and Project
  1.3 files retain the data while remaining backward-compatible with older
  files.

- Added chronological sequencer rendering so a later-frame steal cannot erase
  audio rendered earlier in the callback, plus `--melodic` bench coverage for
  four-lane chords with overlapping gates. Hardware acceptance remains open.

- Added saved Instrument/Kit Poly/Mono, Auto/1–8-group and Own only/Own
  first/Any allocation policies, per-Track inheritance and overrides, and
  confirmed polyphony-page Apply/Revert controls. WXI, Bank and Project saves
  retain the settings; older files retain Poly/Auto/Any and Track inheritance.
  Mono keyboards retrigger the last admitted key still held using a bounded
  ledger independent of stolen voices, while one-shots retain replacement
  behavior.

- Added `ALLOC` policy readback and a `--mono-keys --midi-bursts` bench mode
  for exercising held-key fallback and repeated-note identity.

- Repeatable isolated-peer restart checks and callback bench scenarios for
  cycling all stereo/Mono mixes, layered notes and foreground MIDI trigger
  bursts, with image identities and per-run captures.

- Optional Daisy RTT foreground log mirror over SWD, with nonblocking loss
  counters and a byte-for-byte USB/RTT comparison script; normal builds keep
  USB CDC logging and require no RTT dependency.

- Optional correlated callback-peak profiling reports note queue, live
  controls, sequencer preparation, voice initialization, modulation and
  rendering from the same callback. Detailed captures are excluded from the
  normal timing gate.

- Sampler and sequencer whole-note admission: all resolved layers enter as one
  group, queue pressure refuses the whole note, and stealing retires all its
  surviving layers. Stable group releases ignore reused voice slots; admitted
  choke groups cannot choke sibling layers, and matching chokes keep priority
  over unrelated held notes at capacity.

- Full 16-pad kit and pad-pattern hardware regression: alternating
  sample/choke assignments, WXI recall onto another Track, and all-pad Pattern
  save/load.

- Host-tested whole-note admission planner for the polyphony roadmap: bounded
  layered/stereo reservations, Track-instance ownership, local note caps and
  Own only / Own first / Any victim selection with side-effect-free refusal.
  The live allocator now uses this planner with Poly / Auto / Any defaults;
  full audio/DWT acceptance remains open.

- Project Save copy captures the selected Bank; Load restores its file
  identity and slot index with the completed Project transaction. New and
  Projects with no Bank reference clear the selection. Missing/invalid Banks
  or failed Track dependencies retain the previous session. Bank sample
  preload remains explicit.

- SD-format serial diagnostics retain the formatting and remount FatFs/HAL
  results and identify failed WaveX directory creation.

- ESP32 display bring-up for Waveshare 8-DSI-TOUCH-A using the existing
  JD9365/GT911 BSP stack: RGB565, PPA-rotated 1280×800 landscape, PSRAM draw
  buffers and updated UI geometry. The current partial-flush path is not
  tear-free; panel/touch/brightness verification and ten-contact support
  remain open in the roadmap.

- Bank Manager → Shift → Slot tools copies or moves an occupied slot into a
  new named Bank, with explicit source/destination and replacement
  confirmation. Serialized Instrument extensions are preserved, every save
  checks free space, and the original Bank, Tracks and Pool remain intact.
  Host checks cover slot identity, cancellation and failure isolation. The
  two-board HIL extension is ready but unrun with boards disconnected;
  physical validation remains HV-016.

- MIDI Program Change recalls active-Bank slots into every enabled matching or
  Omni Track using one staged transaction and target-mask audio fence. Track
  mix/routing and non-target sounds remain unchanged; failed staging rolls
  back. Project → Shift exposes Program On/Off. New Tracks enable it; saved
  Projects retain their value. Busy events are ignored without deferred
  replay. Parser, wire, routing/rollback and frontend-injected two-board HIL
  coverage are added; physical DIN/USB and full-load timing remain open in
  HV-016.

- Bank Manager Preload loads and pins all active-Bank sample dependencies in
  one private transaction, preserving Tracks and existing PCM. Failed
  admission rolls back new samples and pin changes. Host tests cover full
  slot/zone capacity and failure isolation; sparse two-board HIL confirms
  cold/shared preload and repeated reuse with a held voice and zero reported
  underruns.

- Bank save/recall HIL coverage through the real UI/UART/SD path, including
  shared and newly admitted samples, cancellation and failure preservation.
  Debug-only `BANKSTATS` reports per-job foreground service timing; JUnit
  retains those measurements separately from UI completion time.

- Project → Shift → Banks: 128 stable slots, named New/Open/Save copy,
  explicit Track Store/Clear copies and confirmed recall into the selected
  Track. Recall stages samples before replacement, preserves Track routing/mix
  and other Tracks' shared samples, and rolls back failed admission. New wire,
  backend and real-LVGL tests cover the workflow; physical acceptance is
  HV-016.

- Sample Edit → Shift → Select opens a paged resident-sample picker with touch
  and encoder selection, cancellation and stale/offline selection guards.
  Track assignment stays unchanged; pending marker edits finish before
  switching samples. Real-LVGL host checks pass; physical validation is
  tracked in HV-017.

- Bank SD transaction adapter for empty creation, save copies with stable-slot
  store/clear, bounded copying of unchanged Instruments, index scans and
  private Instrument reads. Saves check free space and preserve earlier files
  on failure. Host-tested and compile-verified; physical SD durability remains
  open.

- Save/load HIL coverage for complete Projects, Pattern session ownership and
  Instrument LFO range endpoints, with current Mixer/Pattern Slots navigation
  and a repeatable JUnit-producing bench command.

- LFO Sync Off/On with Rate switching between logarithmic **0.01–100 Hz**
  adjustment and musical durations, including 3/16. Sync preserves the Hz
  setting; existing saved division IDs retain their meanings. Both per-voice
  and global runtime limits use the wider range. Held-note phase is preserved;
  physical quality, rendering and callback checks are tracked in HV-015.

- End-to-end MIDI clock sync: Daisy 24-PPQN output, timestamped DIN/USB input,
  single-source following, next-Clock Start/Continue and SPP Pattern/Song
  seek. The sequencer has Internal/MIDI selection, measured tempo and an
  explicit Stop control. USB batches preserve reception timestamps, and
  transport output supersedes stale clock backlog. Host/build checks cover the
  implementation; DAW drift, wire jitter and callback capacity remain open in
  HV-014.

- MIDI clock/transport output queues, DIN UART TX and USB-MIDI event-packet
  serialization, connected to the existing inter-MCU clock-out message.
  `MIDIOUT` provides per-port diagnostics and bench event injection. USB input
  and output flags operate independently, and shutdown callbacks no longer
  target a task handle that may have been deleted. DIN remains disabled until
  receiver wiring is confirmed; hardware checks are in HV-014.

- MCP3208 support for four RV112FF 20 kΩ endless pots, with DMA scans,
  verified per-pot calibration saved in NVS and Settings → Pots diagnostics.
  Pots default disabled until saved; failed saves preserve active calibration.
  Play and Instrument Filter/Amp expose four labeled bindings with Shift for
  finer continuous edits. ADC and temporary LED output share a panel-owned SPI
  bus without coupling their device lifetimes. Hardware validation is tracked
  in HV-013; the RV112FF waveform and acquisition settling remain unverified.

- Panel LED feedback through a temporary DMA-driven TLC5947 backend, with
  chip-independent brightness frames and an explicit PCA9956B replacement
  stub. Softkeys, Shift, root navigation, transport, held pads and sequencer
  steps drive the LEDs; blanking covers sleep, stale UI state and output
  failures. Diagnostics provides channel-walk/all-on tests and console LED
  status. Physical acceptance remains open in HV-012.

- Interrupt-driven TCA8418 keypad processing with polling fallback, bounded
  FIFO draining, retained events under queue pressure and held-key recovery
  after overflow/I2C errors. Missing keypad hardware no longer aborts through
  the managed wrapper. Diagnostics exposes interrupt mode and fault counts;
  physical verification remains open in HV-011.

- Waveform playback line in Browser, Sample Edit and Record: source positions
  follow the newest matching RAM voice or streamed audition, including rate
  conversion and loop wraps. Zoom clips the line, stale replies expire, and
  loop-splice views omit it. Consumed audio positions replace read-ahead as
  the cursor source; unchanged pixels do not redraw the waveform. Physical
  timing and panel validation remain open in HV-010.

- Song arrangement and playback: 16 named Songs reference Project Patterns
  with repeat counts, insert/remove/reorder controls, Song tempo,
  selected-section starts and optional looping. Sections switch on the Daisy
  audio clock; Pattern edits stay read-only until callback release. Project
  saves retain arrangements. Physical acceptance is tracked in HV-009.

- Pattern Launch selects while stopped or queues a sample-offset switch at the
  next full-loop boundary. Stop/restart cancels; outgoing edits and voice
  tails survive. Scoped grid epochs reject delayed edits after switching,
  including returning to the same slot. Callback/panel checks remain open in
  HV-008.

- Sequencer Project Patterns now creates, copies, renames and selects 128
  stable slots while stopped. Switching preserves outgoing hidden steps/locks
  and session tempo, sounds and mixer; Project saves retain the collection.
  Playing/MIDI-armed requests are rejected without stopping playback.
  Correlated UI readback recovers lost replies without replaying mutations;
  HV-008 tracks panel, reboot and callback checks.

- Project files now provides confirmed Load/New and new-copy Save, backed by
  one foreground session transaction. Saves include quiet Instrument copies,
  referenced Sample edits, mixer/Track settings and retained Patterns/Songs.
  Private loading preserves the old session on admission/I/O failure; success
  installs stopped state and clears transient Solo. Long jobs/reconnects poll
  retained completion without replaying operations. Hardware recovery, audible
  recall and timing checks are open in HV-007.

- Project format 1.1 retains path-keyed Sample editor markers, gain, fades and
  channel mode with dependency dimension checks before candidate restore.
  Version 1.0 remains readable; device transaction wiring remains in progress.

- Added isolated Project Instrument/Pool staging with rollback of newly loaded
  PCM, preserved live edits/modulation, and explicit commit after dependency
  admission. Session orchestration and the Project file UI remain open.

- Mixer Track peak bars now use 40 ms peak-hold snapshots with a renewable
  subscription, three-second backend timeout and stale-display clearing. Meter
  capture and UI lifecycle are host-tested; DWT/link/soak checks remain open
  in HV-006.

- Added a paged Mixer with eight Track strips plus master, touch faders,
  encoder level/pan adjustment, manual mute and shared Sequencer Solo.
  Correlated engine readback guards edits; link loss disables controls.
  Physical checks are tracked in HV-006.

- Added Project-owned Instrument snapshot export, sharing WXI sample and
  free-space admission while preserving the live Instrument's name, editor
  revision and Revert point. Session orchestration remains the next layer.

- Added a cooperative Project SD file job with complete pre-write validation,
  exact free-space admission, checked new-copy publication, cancellation and
  private-scratch loading. This is the storage adapter for upcoming session
  integration; it does not yet expose Project save/load on the device.

- Added a hardware-validation checklist with stable case IDs, setup, pass
  criteria and result records, seeded with storage and remaining stereo/Phase
  2 checks. Project instructions now require an entry as each physical gate is
  reached; SD formatting remains deferred for a later user bench session.

- Settings > Storage now offers a confirmed SD-card format flow that warns
  **ALL CARD DATA WILL BE LOST**, stops playback, formats FAT/FAT32 and
  creates the WaveX directory layout. Confirmation expires and is invalidated
  by card changes; status polling never retries a format. Automatic formatting
  on mount failure has been removed. Host/compile verified; destructive card
  tests remain a separate bench step.
- Instrument, Pattern and CV calibration saves check available card space
  before creating or truncating files, including cluster rounding and
  directory headroom. Full-card and free-space-query failures preserve
  existing files; Instrument and Pattern pages report insufficient space
  explicitly.

- Added manufacturer datasheets and RT1170 module/processor references under
  `hardware/datasheets/`, with source/revision indexing in
  `hardware/docs/index.md` and SHA-256 checksums for the downloaded PDFs.

- Added `hardware/Makefile` targets for ERC/DRC checks, Gerber and drill
  exports, and schematic PDF documentation, with generated outputs under
  `hardware/build/`.

- Added hardware agent instructions and a project KiCad skill covering native
  editing, CLI/IPC tooling, local Python automation, layout checks, and
  fabrication handoff, with a separate electrical-review reference for circuit
  and component decisions.

- Added stereo/Mono hardware-verification harnesses:
  `tests/hil/test_stereo_channels.py` covers mixed 0–4 stereo capacity, held
  Mono next-note/undo, Project mixing, WXI Mono persistence, and Solo/manual
  mute. `scripts/bench_stereo_channels.py` provides a reusable
  default-eight-channel profiler with two oscillators, modulation, locks,
  streaming, and periodic pattern save/load. HIL menu labels now use Project
  in place of Performance. All 10 stereo/Project cases plus the existing
  Project MIDI-routing case passed together (11/11) on both boards in 75.17
  seconds, including WXI Mono recall and incoming stereo stealing the two
  oldest Mono voices. Three 605-second DWT capacity captures each had zero
  underruns/drops and 10 pattern save/load cycles; details are in the
  [callback performance log](docs/callback-performance-log.md).

- Stereo Instrument voices preserve both sample channels through independent
  filters. Per-oscillator Mono defaults Off, downmixes stereo when On, applies
  on new notes, and follows WXI save/load and sound Apply/Revert. Legacy WXI
  files default to stereo preservation. `WAVEX_AUDIO_CHANNEL_BUDGET` sets the
  shared render-lane limit (default eight); stereo notes cost two channels and
  mono notes one, including release tails. Mixed-cost stealing stays bounded.
- Project replaces the Performance main-menu label and exposes Track
  assignment, MIDI input, level, pan/balance and mute with authoritative
  readback. Instrument trim remains independent. Solo uses a separate mask so
  Unsolo preserves manual mutes, including edits made while soloed. Scene,
  Project file integration, EQ/FX and drift retain their roadmap stages.
  Stereo/UI changes are host/compile verified; target timing, panel, listening
  and soak verification remain open.

- Documented the Project/menu ownership model, proposed Scene workflow and
  Track/Instrument mixing rules; roadmapped configurable stereo/Mono channel
  allocation and deferred oscillator pitch drift. These are design/planning
  changes, not implemented Scene, stereo or drift features.

- Performance replaces the Track main-menu page, keeping central Instrument
  assignment and MIDI routing and adding Track level/pan controls. Mix values
  use correlated backend readback and remain separate from Instrument sound
  settings. Assign opens the existing confirmed Instrument load flow; Edit
  sound opens its editor. Track selection and the logical panel jump remain
  shared with the other pages. Scene recall remains future work.

- Sequencer page Solo: Shift ▸ Solo mutes every other Track through one mixer
  mute-mask message (5 ms ramps, no intermediate states), Unsolo or Solo on
  another row moves it. The soloed Track's button turns green with a green
  outline around its steps, every other row dims to half (as row-muted rows
  now do), and the label shows `/ SOLO`. The mask is re-sent whenever the link
  comes up so a reboot cannot desynchronise it. It takes the former Step off
  softkey slot, which only duplicated tapping a step. Console `seqsolo` /
  `SOLO <n>`; a HIL case checks the mask through the output meters.
- `scripts/bench_filter_listen.py`: the ladder listening test - Tracks 1-3 on
  one looped Minimoog saw with identical filter settings except MODEL (Ladder,
  Ladder 2x, ZDF), the same bass line with cutoff locks on alternate steps and
  a short filter envelope, playback left running for Solo-driven A/B. `--svf`
  adds the SVF on Track 4.

- Historical same-day filter comparison: `Ladder 2x` and `ZDF` were added for
  listening and measurement, then withdrawn after the A/B. Their wire values
  are retired and are not reused; the supported ladder is now ZDF.

- Independent GT911 touch pointers for up to five contacts, preserving finger
  identity when contacts reorder or lift. Separate parameters and pads can be
  operated together; Shift activates on touch-down for Shift-plus-button use
  while retaining tap-to-latch behavior. Physical panel verification remains
  open in the roadmap.

- Two more filter topologies for the ladder A/B: `Ladder 2x` (the Huovilainen
  port at 2x oversampling) and `ZDF` (the zero-delay-feedback ladder),
  selectable per Instrument on the MODEL tile alongside SVF and Ladder,
  carried as wire values 2 and 3 and in WXI. `bench_filter_topology.py` takes
  `--topology ladder2x|zdf`. These two are a comparison set and may be
  withdrawn once heard and measured.

- `ladder_zdf.hpp`: a first-party zero-delay-feedback Moog ladder
  (Zavalishin's TPT ladder with the Valimaki/Huovilainen response mixing),
  exact tuning with no oversampling, one saturation per sample, resonance to
  1.25 for bounded self-oscillation; about the cost of the 24 dB SVF. Its
  drive follows the Huovilainen port's law (gain into the clip, no make-up) so
  the ladders sit at the same level for the same setting. Host tests pin
  tuning, resonance peak, self-oscillation frequency, the six responses, and
  agreement with the Huovilainen port's linear response.
- `fast_tan.hpp`: tan(pi f) for filter retunes via the stmlib (MIT) polynomial
  below 12 kHz, the real tan above, error-bound tested. The WaveX SVF's retune
  uses it, so cutoff modulation no longer calls the library tan per voice per
  block.

- `ladder_huovilainen.hpp`: a first-party, MIT-attributed port of the
  DaisySP/Teensy Huovilainen ladder templated on its oversampling factor, with
  a real state `Reset()`. The 4x instantiation is pinned bit-for-bit against
  the vendored `daisysp::LadderFilter` on the host and is what the `Ladder`
  topology now runs; the 2x instantiation is the same model at about half the
  cost, for the coming A/B. DaisySP is no longer linked into the firmware.

- The Instrument Filter tab gained SLOPE (12/24 dB) and DRIVE (0-100%) tiles
  beside MODEL, completing the Instrument-owned filter; both preview on held
  notes, follow Apply/Revert and save with the preset. Console: `filterslope`
  / `filterdrive` in the page state, `SLOPE` / `DRIVE` on the Filter tab. The
  topology HIL case now covers them through WXI reload.

- The Daisy engine applies each Instrument's own filter slope and drive to its
  voices, on held notes and the next note alike, restored by Revert and loaded
  from WXI. The console `EDIT` readback adds `slope` and `drive`.

- The Instrument filter's slope (12/24 dB) and drive are Instrument
  parameters: carried by `INST_EDIT_FILTER_SETTINGS` and its sync (edit
  request 28 to 36 bytes, sync 36 to 44), persisted in the `.wxi` FILT chunk
  (now 23 bytes; older 17- and 18-byte chunks load with 12 dB and no drive),
  and delivered by the frontend edit model as fields 6 and 7.

- Added `scripts/bench_filter_topology.py`, a repeatable eight-voice filter
  workload (looped kick per Track, chosen topology, slow triangle voice LFO
  and long Env 2/3 into cutoff and resonance, cutoff updates) for A/B captures
  on the profiling image. First result: SVF 30% versus ladder 70% peak on the
  same workload; recorded in the callback performance log.

- The Instrument Filter tab gained a fourth control, MODEL, selecting the
  filter that renders the mode: SVF or Ladder. It previews on held notes,
  coalesces with cutoff/resonance/type into one edit, and follows Apply/Revert
  and WXI save like the other sound controls. Debug console: `filtertopology`
  in the page state and `MODEL <0|1>` on the Filter tab.

- Instruments now select which filter renders their mode: the WaveX
  state-variable filter or the DaisySP four-pole Huovilainen ladder
  (`daisysp::LadderFilter`, MIT). The topology is Instrument-owned like the
  mode, reaches held voices through the live handoff and the next note through
  the trigger path, persists in WXI and is restored by Revert. The ladder
  renders LP/HP/BP at the bench slope and Notch as input minus its 12 dB
  band-pass tap. Its eight-voice callback cost is unmeasured and is recorded
  as an open hardware gate.

- Added the Instrument filter topology to the wire contract and the `.wxi`
  file: `INST_EDIT_FILTER_SETTINGS` and its sync now carry which filter
  implementation renders the Instrument's mode (`SVF` or `LADDER`) in the
  formerly reserved bytes, and the FILT chunk grew by one byte with older
  17-byte files still loading as `SVF`. Round-trip and compatibility tests
  cover both; the frontend edit model delivers the byte alongside the mode.

- Added a repeatable drum/chord hardware benchmark and a debug-only sample
  marker readback to verify unlooped playback lengths. Note-length gate
  semantics remain backlogged for discussion.

- Added a shared experimental UART baud preset with matched-board overrides,
  UART-local Daisy prescaler selection, startup baud readback validation and
  profiling-only link-health counters. The default remains the existing UART
  rate; limited 4 and 5 Mbaud control, audio-load and two-board integration
  results are recorded in the UART notes.

- Documented the proposed hybrid link: UART controls, confirmations and
  health; SPI waveform/meters with bounded ownership, diagnostic interval
  handling and session/recovery acceptance gates. Hybrid firmware is not yet
  implemented.

- Added an opt-in, shared macro UART/SPI transport selector for matched MCU
  builds. SPI uses the existing exact-length codec and a bounded deferred RX
  queue so foreground TX pumping cannot recursively dispatch commands. UART
  remains the default; experimental SPI requires the documented bench gates. A
  separate hardware macro selects the SPI speed, verifies the resulting clock
  at startup, and replaces unused misleading clock constants. Optional
  ESP-clock Instrument control timestamps support acknowledged-latency
  comparisons. Experimental fast scheduling removes the launch interval and
  dispatches a received command before preparing its response frame; its macro
  restores the original cadence for A/B tests. The clock presets also support
  PLL1Q/4 and an intermediate HSI64/2 rate without retuning shared PLLs.
  Electrical comparison macros select matched SPI clock modes and ESP MISO
  drive capability, with optional bounded TX/rejected-RX prefix diagnostics.

- Added OSC1_PITCH and OSC2_PITCH as Instrument matrix destinations.
  Full-depth source 1 spans ±2 semitones and composes with common pitch,
  tuning and pitch locks through the existing preview, Apply/Revert and WXI
  path.

- Added the Instrument matrix's resonance destination (id 5), using the
  existing revisioned snapshot, automatic preview, Apply/Revert and WXI save
  path. Signed normalized routes sum before clamping and compose with the base
  resonance; oscillator mix/pitch and LFO-rate destinations remain open.

- Added four Instrument-owned filter modes (low-pass, high-pass, band-pass and
  notch) to the Filter editor and typed filter-settings transport. Mode,
  cutoff and resonance share the existing preview, Apply/Revert and WXI save
  path; the existing global bench slope and drive controls remain intact. The
  normal host suites and filter-mode preview/Apply/Revert/WXI HIL coverage
  pass; a fresh callback capacity gate for the mode implementation remains
  pending.

- Added held-note live updates for Instrument gain/pan, oscillator level/mix/
  tuning/key tracking, Env 2/3 and both LFO settings. The prepared handoff
  preserves source cursors and loop/sample references, zone gain/tuning,
  envelope phase, LFO phase and actual note age; map/sample assignment and
  Instrument replacement retain their stop/next-note boundaries. HIL verified
  gain/pan and oscillator zero-to-restore, muted/restored Env 2/3 routes and
  both LFO pan routes through DSP meters. The clean held-edit repeat reached
  71.1283% peak and was REVIEW; the subsequent clean filter-cache repeat
  reached 69.0852% peak and is the accepted STAY result. Each future callback
  milestone requires a fresh full measurement; the one-hour phase soak remains
  open. Normal-image HIL passed four live preview, Apply/Revert, save/recall
  and held-note editing cases (81.34 seconds).

- Added the Instrument LFO touch page with two selectable per-voice LFOs and
  eight tiles in two rows for waveform, Hz rate, sync, retrigger, delay, fade
  and pitch-follow. The page uses revisioned transport with automatic preview,
  common Apply/Revert actions and WXI save of the audible working copy.
  Held-note propagation is covered by the later live Instrument editing
  milestone; the clean LFO capacity result is STAY at 68.0921% peak with zero
  underruns and does not close the one-hour phase gate.

- Added automatic Instrument sound preview across the Osc, Env, Mod, Filter
  and Amp editors, typed filter/amp readback, and per-Track Apply/Revert undo
  for filter cutoff/resonance and Instrument trim gain/pan. Successful WXI
  saves commit the audible working values while failed saves retain the undo
  point; replacing an Instrument clears it. Supported held-note controls are
  covered by the later held-note milestone entry. The earlier LFO REVIEW was
  superseded by a clean 68.0921% STAY repeat; the one-hour phase gate remains
  open.

- Added backend runtime support for two per-voice LFOs with revisioned typed
  GET/SET snapshots, Q32 frame/beat timing, Hz and tempo-division rates,
  waveform, sync, retrigger, pitch-follow, delay and fade settings, appended
  modulation source ids, CMSIS sine evaluation and WXI retention. Legacy
  15-byte LFO records remain readable with a zero pitch-follow default; the
  new record size is 16 bytes. The LFO touch tab and live Apply/Revert
  audition flow are implemented; the one-hour phase soak remains open.

- Added runtime Env 3, saved Env 2/Env 3 Instrument mapping, append-only Env 1
  and Env 3 modulation sources, and revisioned envelope/matrix edit and
  readback messages with retained outcomes. Auxiliary envelope trigger
  offsets, release and choke behavior are covered by host and HIL tests. Touch
  controls now provide revisioned Env and matrix drafts with Apply/Revert and
  WXI retention; additional LFOs/destinations and filter work remain open.

- Added selected-oscillator Key Map editing for 32 keyboard zones, including
  source-aware readback, assignment into empty Sample maps, shared revision
  and voice-stop checks, cross-map sample retention, and navigation from the
  Osc editor. Pad Map remains on Oscillator 1.

- Added an Instrument > Oscillator editor with authoritative backend
  snapshots, draft/apply/revert controls, source selection,
  level/mix/tuning/key-tracking edits, copy-into-empty-map, stale-revision
  handling, retained outcomes and WXI save retention. Additional
  oscillator-map editing, touch modulators and envelope/LFO controls remain
  open.

- Added oscillator copy, stale-edit and WXI-recall HIL coverage for the paired
  source renderer and its shared filter/amp behavior.

- Added dual-source voice rendering for independently resolved Sample
  oscillator maps paired within the existing four-layer cap and mixed through
  the shared mono filter/amp path. Oscillator level, mix, tuning, key
  tracking, pitch/start locks, transport readback, empty-map copy, and WXI
  retention are covered; touch oscillator controls and additional modulators
  remain open.

- Added the Instrument storage and ownership foundation: WXI mapping now
  round-trips two oscillator maps, three envelopes, two LFO settings, filter
  tracking, tuning, mix, tags, output/poly settings, and modulation fields;
  sample paths are deduplicated across maps and retained until both maps
  release them. The active renderer and editor still use Oscillator 1.

- Added the host-tested WXCF Bank container and bounded resident index for 128
  stable WXI slots, including dual-oscillator Instrument documents, metadata,
  duplicate/truncation checks, and slot-bounded recall validation. SD working
  copies, Bank UI, Track replacement, preload, and Program Change recall
  remain to be connected.

- Added the host-tested WXCF project data model and cooperative codec for
  sparse Patterns, Songs, Performance metadata, Instrument/Bank references,
  hidden steps, and parameter locks, with bounded foreground I/O and malformed
  input validation. Device SD transactions, session restore, project
  selection, and Song playback remain to be connected.

- Added voice-scoped per-step parameter locks for cutoff, resonance, amp ADSR,
  pitch, pan, gain, sample start, and loop start, with four-slot touch
  editing, atomic replacement and clearing, pattern persistence, backend
  readback, and two-board edit/save/recall coverage.

- Added keyboard Key Map editing for 32 stable key/velocity zones with staged
  ranges and root notes, sample assignment and clearing, New keys, naming,
  Save copy, paging, audition, retained outcomes, and shared Pad Map overlays.

- Added a dedicated Instrument Browser from Track and Instrument pages with
  Root and Saved views, WXI/SFZ preflight and Track confirmation, independent
  browser state, WAV-only Sample browsing, and filtering before pagination.

- Added a touchscreen Track page with eight Tracks per view, authoritative
  binding and MIDI input readback, Omni/1-16/Off routing choices, and stale,
  busy, and link-state guards.

- Added Pad Map Sound editing for per-pad cutoff and amp attack, decay, and
  sustain overrides, with Instrument inheritance reset, backend-authoritative
  readback, retained completions, coalesced UI edits, and WXI persistence.

- Added a touchscreen step grid with backend-authoritative page readback, live
  playhead feedback, and position-preserving tempo configuration; grid
  navigation remains usable during playback and row clears retain track mute.

- Added a sixteen-pad drum Instrument editor with backend-authoritative pad
  readback, resident sample assignment and clearing, audition, Track-local
  choke groups, confirmed kit creation, naming, and new-copy WXI saves.
  Protocol version 5 retains completed mutation results across read retries.

- Added per-step MIDI note values across the full 0-127 range, with Pad 1-16
  labels for drum notes 60-75, immutable prepared Track voice maps, and
  bounded key/velocity layer matching without callback-time Pool lookups.

- Added named pattern files in the touchscreen Shift → Files flow, including
  new-copy WXCF save/load, complete hidden-step and groove-setting
  persistence, tempo and Track preservation, foreground I/O validation, and
  confirmed replacement. The additive file operations use protocol messages
  0x5A/0x5B; protocol version 6 remains unchanged.


- The Instrument loader accepts `.wxi` as well as `.sfz`. The parse is the
  only difference: both front halves produce the same `MappedInstrument` and
  hand it to the same probe/allocate/read/commit back half, so an `.sfz` is an
  import format for an Instrument rather than a different kind of thing. The
  format is chosen by extension, and anything that is not `.sfz` is offered to
  the `.wxi` reader, which rejects it by content — magic, file type, version —
  rather than refusing over a spelling. A document is read in one pass rather
  than a phase per line, which is main-loop work comparable to the existing
  streaming pump and leaves the audio callback untouched.
- The mapper between the `.wxi` document and the engine's Instrument
  (`instrument_map.hpp`), the seam a Load and a Save meet at. The two models
  differ on purpose: a stored zone names its sample by **card path** while an
  engine zone names it by Pool id (a slot in this boot's registry, meaningless
  across a power cycle), and a stored zone carries an explicit **index** so
  "pad 5" is still pad 5 after a save that wrote only three zones. Loading
  leaves `sample_id` at 0 for the loader to assign on admission rather than
  guessing an id that would resolve to whatever occupies that slot, and a
  stored index this build cannot hold is dropped rather than wrapped onto a
  good zone.


- Sampler stage 4, first step: the `.wxi` Instrument file codec over WXCF
  (`firmware/shared/wxi/wxi.hpp`, `docs/features/track-and-patch-model.md`
  §3.3). An Instrument can now be written to and read from a byte stream with
  the full chunk set — `HEAD`, a typed `OSC1`/`OSC2` whose Sample body is the
  Zone array with each Zone's **card path** rather than a runtime Pool id,
  `FILT`, `AMP`, `ENV1..3`, `LFO1..2`, `MODM`, and a reserved `FXCH` that
  readers skip. The file model is ahead of the engine on purpose: the fields
  stage 5 will add (two oscillators, instrument-level filter/envelopes/LFOs)
  already have their place, so files saved now survive that work without a
  format bump. Readers skip unknown chunks, skip trailing fields in known
  ones, walk repeated records by an explicit stride so a future wider Zone
  stays aligned, reject a *short* known chunk as corruption, and replace a
  non-finite or out-of-range float with that field's default rather than
  letting a NaN reach the audio path. Host-tested end to end
  (`firmware/shared/tests/wxi/`). Nothing calls it yet — the protocol ops and
  editors are the rest of stage 4.

- Panel controls stage 1 (`docs/features/panel-controls.md` §5): the panel's
  37 keys and 31 LEDs have a model. `PanelKey`/`PanelLed` name every control
  by meaning; the TCA8418 keycode and TLC5947 channel behind each are the
  `WAVEX_KEYCODE_*` / `WAVEX_LED_CH_*` maps in `hardware_config.h`, checked
  unique and in range at compile time. The key semantics live in one place,
  `InputDispatcher`: Shift and Back as before, the six softkey buttons press
  whatever the on-screen row shows (the shifted row while Shift is latched),
  the six jump keys go straight to their root group from anywhere
  (`UINavigator::jumpToRoot`, which the main menu's items now share), and
  Track −/+ step the shared current Track with every page redrawing through a
  new `UIPage::onTrackChanged()` hook. Transport and pad keys are seen but
  inert until Phase 2. Jumps to Track and Mixer are refused until those pages
  exist. The console's `KEY` verb takes any key by name, `STATE` reports
  `root=` and `lastkey=`, and a Diagnostics ▸ Panel tab shows the last raw
  keycode with its row, column and mapped key (or "unmapped") so the matrix
  geometry can be verified on the bench. HIL: `tests/hil/test_panel_keys.py`.

- Per-Track MIDI routing (Track/Instrument model stage 7). A Track now carries
  its own settings alongside its Instrument — `midi_in` (Omni, one of the 16
  channels, or Off), plus `poly_limit`, `priority` and `program_change` stored
  for later stages. A note arriving on a MIDI channel reaches **every** Track
  listening on it, so layering is free and Omni means what it says; the
  default is one channel per Track, which is exactly the behaviour that came
  before, so nothing changes for a user who does not go looking. `midi_in` is
  1-based because it is displayed: Track 1 listens on MIDI channel 1, and
  MIDI's own 0-based wire channel is converted in one named place.
- `NoteMessage::channel` is now an addressing byte: bit 7 (`NOTE_ADDR_TRACK`)
  set means the low nibble is a Track index — what the Play grid, the
  sequencer and auditions send — and clear means it is the MIDI channel the
  event arrived on. The frontend has separate `_track`/`_midi` senders rather
  than one function with a flag. Backward compatible, so `PROTOCOL_VERSION`
  stays at 2.
- `MSG_TRACK_OP` (0x63) carries one Track setting, idempotent like the mixer
  ops. Out-of-range track or value is rejected and logged rather than clamped
  onto Track 0.
- Debug console: `NOTE <index> <note> <vel> [ON|OFF] [TRACK|MIDI]` can now
  address a MIDI channel as well as a Track, so per-Track routing is testable
  from the bench without a MIDI cable, and a new `ROUTING` verb reports every
  Track's `midi_in`.
- `tests/hil/test_track_routing.py`: per-Track routing verified on hardware —
  a Track hears its own channel and no other, an Omni Track hears every
  channel, an Off Track ignores MIDI but still takes sequencer-addressed
  notes, moving a Track to another channel takes effect both ways, and a bad
  `midi_in` is refused. Backend-only, so it needs no MIDI cable and does not
  depend on the frontend's browser.
- `docs/features/panel-controls.md`: the design for the physical panel —
  logical key/LED model, keypad interrupt, a single task owning SPI2 for the
  TLC5947 LED chain and the MCP3008 behind four endless pots, a per-page
  four-knob binding contract, and DIN + USB MIDI I/O — with its port budget,
  parts reassessment and staged plan. Entered in the roadmap as Phase 2.P, a
  prerequisite for the pad grid and MIDI clock out.

### Changed

- Retained the user-accepted combined Daisy callback optimizations measured at
  81.62% / 80.93% peaks: owned admission-group caching, Mono/stereo rendering,
  same-callback deferred DSP and audited CPU-SRAM code/runtime placement.
  Preserved optimization notes, exact image identities and open hardware gates.

- Recorded a clean 330-second direct SSL continuity-probe acquisition spanning
  the complete loaded callback workload; detector sensitivity, earlier partial-block
  findings and the 80% timing/full hardware gates remain explicit and open.

- Recorded matched callback SRAM helper relocation: a 75.13% / 76.82% short
  pair reaches 87.53% over ten minutes. Seven >=80% callbacks and no overruns
  leave the peak target open; production layout and output qualification continue.

- Recorded exact source-frame arithmetic without prepared-record growth:
  507 shared / 994 Daisy tests pass, with repeated 81.86% / 81.36% peaks.
  A dense-group combination fails to repeat its near-target result. The
  experiments remain unadopted; integrated and output/capacity gates stay open.

- Recorded native-width admission masks, dense active-group scans and their
  combination. Host tests pass, but near-80% peaks fail to repeat; none is adopted.

- Recorded a broader address-matched SRAM callback-code trial: about 0.99%
  lower mean cost and fewer high-load blocks, but 90.12% / 90.34% peaks still
  miss the target. The diagnostic placement is not adopted.

- Recorded admission-helper inlining and address-matched live-batch D2 code
  placement. Neither establishes the requested peak margin; experimental code
  is restored and full output/capacity gates remain open.

- Record additional callback burst experiments and reduced-scope attribution.
  Lower average costs have not established under-80% peaks; the later event-order
  and recording candidates remain unadopted, and output/soak gates stay open.

- Empty parameter-lock lists return before copying source parameters. The
  surrounding firmware bytes and memory footprint remain unchanged; measured
  whole-callback headroom improvement is not established.

- Placed the concrete global-LFO tick in ITCM with unchanged DSP and state.
  Three builds and startup audits pass; paired callback means fall 2.22–2.23%
  (about 13.1 µs). Peak improvement is inconsistent; capacity gates stay open.

- Placed concrete voice-LFO advancement/recomputation in ITCM with unchanged
  phase, math and feedback behavior. Fourteen focused tests and three builds
  pass; clean paired callback means fall about 0.37%. Near-deadline peaks and
  an initial console-input setup failure remain documented with open gates.

- Placed the original `tanf` wrapper and kernel in ITCM after linked startup
  audits. Matched callback means fall 0.15–0.19% with unchanged math and static
  RAM; the near-deadline repeat peak leaves capacity acceptance open.

- Daisy CPU telemetry reuses the existing DWT duration, removing two redundant
  TIM2 reads per callback and eight aligned bytes of DTCM. First-sample, min/max
  and 1 Hz smoothing behavior are preserved. Matched whole-callback timing is
  essentially flat; capacity gates remain open. Inner cycle telemetry now ends
  before statistics update, as documented in the performance guide.

- Batch recorder ring and preroll copies into contiguous runs while preserving
  onset, chronology, recording limits and overflow prefixes. Host PCM/publication
  tests and paired board screens pass; mean callback cost falls 0.38–0.40% in
  the combined workload. Physical recording and capacity gates remain open.

- Cache the exact mixer mute-ramp step at sample-rate/block-size changes.
  Exact-value and settling tests preserve existing transitions; paired callback
  means improve 0.23–0.24%, with capacity and physical acceptance still open.

- Daisy copies the byte-identical CMSIS sine table into ITCM while retaining
  its kernel in QSPI. Matched callback means improve about 0.27–0.32%; two peaks
  fall to 94.4079% / 92.8802%. The 2,056-byte ITCM cost is measured in all builds;
  full capacity, runtime memory, listening and active-import gates remain open.

- Daisy reuses bounded callback-owned event/selection arrays, removing two
  clearing calls and about 4.7 KiB of sequencer stack reservation. Matched means
  fall 1.17–1.18% (about 7.1 µs). The tradeoff is 4,800 bytes of array storage in AXI;
  tight diagnostic memory and near-deadline peaks keep capacity gates open.

- Arp scheduling now reuses the scheduler-owned prepared timebase, removing its
  hardcoded 48 kHz calculation and refreshing the reciprocal only on rate change.
  Host tests preserve exact frames across sample rates and tempo corrections;
  matched 48 kHz callback timing is flat, with capacity gates still open.

- Daisy global LFO now prepares rate/tick increments on change and refreshes
  wave/rate configuration at settings or synced-tempo boundaries. Per-tick phase,
  retriggers and sample-and-hold are preserved. Matched callback means improve
  0.70–0.72%; near-deadline peaks leave capacity and physical acceptance open.

- Daisy refreshes Mono-policy and arp-configuration summaries on acquired
  prepared-map publications instead of scanning all Tracks every callback.
  Initial use, reset and invalidation remain explicit; per-block note/release
  work is unchanged. Matched means fall about 0.74–0.78% (4.5–4.8 µs), while
  both short-run peaks still breach 1 ms and leave capacity acceptance open.

- Daisy scheduling writes directly into full-capacity caller buffers, removing
  a duplicate 3 KiB staging clear/copy and skipping zero/one-event sorts.
  Smaller buffers preserve sort-before-truncate behavior. Transition, bounds
  and clock-only tests pass; matched means fall about 0.40–0.41% (2.4–2.5 µs),
  but a 100.2960% peak keeps capacity acceptance open.

- Daisy now copies the shared exp2f/powf coefficient table into ITCM while
  keeping math code in QSPI. Matched screens lower mean callback cost about
  0.68–0.70% (4.2–4.4 µs) for 328 ITCM bytes; coefficients are unchanged.
  Peaks remain almost at 1 ms, so capacity and listening acceptance stay open.

- Evaluated exp2f code-only ITCM placement in all three firmware variants and
  two matched hardware screens. Mean changes are effectively flat (0.045–0.075%
  lower), so the candidate is not retained. Recorded startup/ELF evidence and
  near-deadline peaks; coefficient-table placement remains a separate trial.

- Daisy SAI dispatch bodies now use ITCM via a section include before the QSPI
  wildcard, with early-boot dependencies preserved. Median dispatch associated
  with peak callbacks falls from 22.22 to 8.87 µs in matched detailed screens.
  Callback means remain effectively flat and short-run peaks still breach
  1 ms; full capacity and independent IRQ-entry latency remain open.

- Daisy voices now accumulate directly into initialized callback output slices,
  removing the 384-byte AXI scratch pair, per-slice clearing and add-back pass.
  Matched clean runs lower mean callback cost about 0.64% (4 µs); host stereo
  comparisons preserve peak holds with at most 6e-8 sample difference in the
  fixtures. The 99.0794% short-run peak does not close capacity acceptance;
  failed setup-console evidence and deferred listening checks are recorded.

- Daisy render slices now use a named ITCM helper with explicit borrowed inputs.
  Matched short runs lower mean callback cost about 0.21–0.25%; peaks still
  include a deadline breach. Scratch accumulation is unchanged for this trial.

- Evaluated and rejected forced trigger-batch inlining: verified ITCM placement
  costs another 9,720 bytes and increases matched mean callback cost about
  0.51%, with overlapping peaks and a deadline breach. Production retains the
  concrete live drain; render placement and accumulation remain separate trials.

- Evaluated and rejected shared function-table trigger batching in ITCM:
  matched short runs increased mean callback cost about 0.73–0.79%, without a
  clear peak benefit. Retained the concrete live drain and queued batch inlining
  and direct render accumulation as separate measured experiments.

- Daisy live-note draining now uses a concrete ITCM function and a synchronous
  borrowed observer/context, preserving queue and admission semantics. Matched
  short runs lower mean callback cost about 4.0%; peaks of 962 / 1,031 µs still
  include a deadline breach. Full capacity and physical acceptance remain open.

- Evaluated and rejected a two-entry Daisy cutoff/pitch lock cache: matched
  short runs increased mean callback cost about 0.30–0.37%, with overlapping
  peaks and continued deadline breaches. Recorded image identities and results;
  production retains foreground live-pitch preparation and direct lock mappings.
  Prioritized the next placement/preparation experiments and their ownership,
  numerical and memory validation requirements.

- Daisy live Track snapshots now carry their pitch multiplier prepared in the
  foreground. Callback application reads the consumer-owned mailbox slot
  directly, preserving coalescing, lock precedence and release tails. Short
  timing repeats show about 0.24% lower mean cost but peaks of 1,093 / 1,009 µs;
  worst-case improvement and capacity acceptance remain unproven.

- Daisy modulation and pitch updates use libm's table-based `exp2f` for base-2
  powers, retaining the existing per-voice cache and slice timing. Numerical
  checks pass; matched short runs reduce average callback cost by about 3.2%,
  with peaks at 1,054 / 984 µs. Base-1000 cutoff locks remain unchanged;
  a deadline breach remains and capacity/listening acceptance stays open.

- Forced the Daisy SVF/ladder sample kernels inline into their caller, removing
  per-sample QSPI calls without changing DSP arithmetic. Matched short runs show
  a small average reduction, overlapping peak ranges and continued deadline
  breaches; ITCM grows by 1,408 bytes. Capacity/listening acceptance stays open.

- Daisy's single-use sequencer driver is now concrete so its ITCM section
  attribute takes effect; the previous function-template instance still ran
  from QSPI. Event ordering, DSP arithmetic and channel limits are preserved.
  Logging-disabled short timing repeats reduce observed peaks from
  1,233–1,258 µs to 1,085–1,088 µs against a 1,000 µs deadline. Stage/IRQ
  evidence is recorded; callback capacity and physical/soak acceptance remain open.

- Daisy audio/playback and note/link logs now require the opt-in
  `WAVEX_DAISY_HOT_PATH_LOGGING` build flag, OFF by default even in debug and
  profiling images. Disabled messages skip argument evaluation and formatting;
  counters, recovery, command replies and DWT timing reports remain available.
  ISR log attempts are rejected before formatting, including per-module and
  vendor stdio entry points. The capacity benchmark reads source format from
  explicit STREAM fields instead of depending on suppressed WAV-open text.
  Matched short DWT runs still breach the deadline (logging OFF peaks
  123.2863% / 125.8208%); no worst-case improvement or capacity acceptance is claimed.

- Recorded the end-state hardware target in `docs/architecture.md` §3.1.1:
  ESP32-P4 frontend with an MCP3208 reading four RV112FF 20 kΩ endless pots,
  two PCNT encoders, the 8-DSI-TOUCH-A 1280×800 display, USB MIDI on the OTG
  port, DIN MIDI in/out, TCA8418 buttons and PCA9956B LEDs; backend (Daisy Seed
  now, VisionSOM-RT1176 later) with the UART link, microSD (SDMMC on the Daisy,
  USDHC or SPI on VisionSOM), an AD1938 codec (eight mono outputs, two mono
  inputs, SAI1 TDM plus SPI configuration) and four MCP48CVB28 CV DACs,
  expandable to six to eight. AD1938 is now selected rather than a candidate.
  Recorded that the Daisy's SAI1 serves its onboard codec, so the AD1938's SAI
  on the Daisy remains open.
- Added ESP32-P4, RV112FF, PEC11R and 8-DSI-TOUCH-A outline datasheets to
  `hardware/datasheets/` with checksums and index entries. The RT1176 and
  ESP32-P4 feature branches held no datasheets beyond those already on
  `develop`. AD1938, Daisy Seed, JD9365 and GT9271 datasheets are listed as not
  yet held.
- Retargeted the frontend to the Waveshare ESP32-P4-Core-DEV-KIT (WIFI6 stays
  the bench board), placed the AD1938 on VisionSOM-RT1176 SAI1, and replaced
  the SSI2144/SSI2164 analog plan with the likely SSI2140 VCF and SSI2190
  voltage-controlled mixer. Each voice drives one SSI2190 channel per stereo
  bus straight from a DAC through a series resistor for level and pan, making
  32 CV (cutoff, resonance, left, right) and four SSI2190. The prototype's
  SSI2164/SSI2144 control mapping no longer applies. Added the SSI2140, SSI2190
  and Core carrier schematic PDFs.

- Bank Files restores its prior selected index on re-entry, handles bounded
  multi-step encoder turns and filters portable sample folders out of the
  500-file Bank listing.
- Instrument browsing now retains its last confirmed directory and selection
  across an in-flight or failed listing; directory state changes only after a
  correlated reply is accepted.

- Keep the fixed LVGL softkey bar across page transitions. Only keys whose
  visible state changes are redrawn; callbacks and metadata still follow the
  active page. A matched idle device benchmark cut median Settings entry from
  181.00 to 166.55/166.39 ms in two runs and removed full-screen redraws on
  Settings and root entry; loaded and physical acceptance remains open.

- Increase resident sample-load reads from 4 KiB to 8 KiB per foreground pass,
  retaining cooperative note/control service between reads and private PCM
  ownership until loading completes. Worst-case input latency remains a
  hardware profiling gate.

- Run the inter-MCU UART at 4 Mbaud by default and retain the SD-protective
  low Daisy TX slew through the 2/3/4 Mbaud presets. Matched 4 and 3 Mbaud
  write/readback trials passed; the browser reply overflow also reproduces
  on the saved 2 Mbaud firmware and remains open, along with loaded/long-soak
  acceptance in HV-001.

- Rotate completed UI damage into an inactive native framebuffer and switch
  at frame completion, replacing writes to active scanout. Use measured LVGL
  drawing tiles and combine overlapping repair/rotation work. Add full page
  transition and scanout-stage profiling, plus native framebuffer verification
  in the menu benchmark. Physical tear-free acceptance remains open in HV-018g.

- Render unavailable Settings cards with theme-derived opaque colours instead
  of temporary transparency layers, reducing their transition rendering cost.
  Retain 80-row display buffers after comparing larger buffers on hardware.

- Reduce menu transition rendering with measured 80-row partial draw buffers
  and avoid repeated whole-screen layout while sizing Settings labels. Add
  opt-in page construction, flush, heap and stack profiling and repeatable
  transition benchmarks; physical tear-free acceptance remains open.

- Clarified the backend hardware target: eight audio outputs/two inputs and at
  least four eight-channel MCP48CVB28 SPI CV DACs without nonvolatile memory.
  Corrected the earlier dual-channel/MCP48CMB28 description and identified
  AD1938 as the SPI-controlled codec candidate, using one stereo ADC pair
  for the two mono inputs; final part confirmation remains open. PCA9956B remains the frontend I2C LED driver.
  Analog implementation and physical acceptance remain deferred.

- Bank creation yields between space admission, directory creation and destination
  lookup. Debug `BANKSTATS` identifies the step behind the maximum foreground
  delay; individual FatFs calls still require hardware latency validation.

- Reserve 32 KiB of SDRAM for the foreground WXI loader document, preserving
  the 60 MiB sample arena and reducing internal SRAM use. Construct it only
  after successful SDRAM bring-up; failed bring-up refuses document jobs.

- Restyled the ESP32 UI chrome to the WaveX UI v2 design: the Graphite palette
  (with new Midnight and Stage Light themes), an accent rail beside the page
  title, tab chips and an optional status pill in the header (Sample, Settings
  and Diagnostics tabs now live there, returning the 56 px bar to content),
  softkey roles (primary accent fill, destructive text, ghosted empty slots)
  and a shared static style set. Panel checks remain open.


- Defer hidden Sample Edit cards, Play piano keys and the Record typing
  keyboard until first use, retaining them within the page. Host lifecycle
  tests cover current values, reopening and note release; device first-use
  timing remains open.

- Recording save transactions now use short temporary names after long names
  failed on real SD media; the short-name path passed two-source HIL checks,
  while the underlying FatFs cause remains undetermined. Later final-image
  saves still fail with `FR_DISK_ERR`; RAM takes remain available and SD
  save/recovery acceptance stays open in HV-030.

- Require a commit for each completed, validated task, including its related
  documentation and changelog, while preserving open hardware acceptance.

- Keep the roadmap focused on open work and require closing updates to
  highlight remaining roadmap/backlog tasks; retain completed work in the
  changelog and validation evidence in the hardware checklist.

- Removed file-backed editing from the roadmap: oversized samples remain
  available for streamed browser audition; editing requires the complete
  sample in RAM.

- Place sequencer start/step preparation and transport hot paths in ITCM. The
  eight-Mono profiling capture reduced average callback cost by about 4.3% and
  observed peak from 71.15% to 64.76%; full capacity/soak acceptance remains
  open, including a missing frontend console acknowledgement in the workload.

- ESP32 logs, console commands, HIL replies and screenshots use native USB
  Serial/JTAG instead of the 115,200-baud CH343 bridge. Flash/monitor targets
  pause and resume the managed logger to avoid competing for USB replies.

- Cache per-voice LFO configuration and precompute integer-note pitch ratios
  before audio starts, avoiding repeated trigger-time math while preserving
  the existing tuning, retrigger, free-run, delay and fade behavior. Keep
  bounded group admission and filter tuning in ITCM; matched DWT results and
  remaining capacity checks are recorded in the callback performance log.

- Consolidate the roadmap around remaining work: retire the separate Phase 0/1
  lists while retaining unfinished work and gates, remove completed/duplicate
  entries, and move deferred analog-board Phase 3 to the end.

- Mixer master now controls the final stereo output through a 5 ms ramp, with
  correlated target readback. Legacy volume controls use the same master
  target. Hardware click and callback-timing validation remains open (HV-006).

- Hardware Make targets and KiCad/Python IPC tooling now run on the host with
  KiCad 10. Firmware builds/tests, pre-commit, and commits remain in the
  devcontainer; no container KiCad installation is required. Hardware targets
  run serially to avoid contention over KiCad's shared CLI instance lock.

- Resonance under the one RES control: the ladder's loop gain is now 5.4 ×
  resonance (self-oscillation from about 74%, a clean saturation-bounded tone
  at the top) and the SVF's cubic Q curve tops out at Q 16, so both sit near
  +13 to +15 dB at 70%.

- The SVF's drive law: drive now raises and soft-saturates the input with the
  ladders' 1x..2.5x gain law, blended in continuously from zero, and no longer
  touches the resonance loop. Before, the first non-zero step switched a
  limiter on inside the loop (a level jump, since resonance 0.7 is Q 14 and
  any per-sample limit damps such a ring hard) and full drive crushed the
  resonance term, so more drive sounded duller and quieter.

- `WAVEX-FILTER` and `scripts/wavex_filter.py` now take only the bench slope
  and drive (`WAVEX-FILTER <12|24> [drive 0-100]`); the topology word is gone
  because the topology is an Instrument setting. The Daisy console `EDIT`
  readback adds `topology`.

- Extend the LVGL project skill with page-construction and verification rules
  for local redraws, unchanged-value updates and safe visual-cache lifetimes.

- Consolidate unscheduled work and open decisions into the roadmap, update
  active references, and track Mixer, Bank Manager, Pattern/Song editors and
  proposed Sequencer/Performance navigation together with their phase gates.

- Kept the profiling implementation at `-O2` when profiling is enabled so
  compiler-level comparisons measure DSP changes rather than changed timing
  instrumentation. The control build reproduced the original image exactly; an
  O3 runtime result remains unmeasured.

- Placed the audio callback and modulation-matrix evaluation in named ITCM
  sections for a controlled placement experiment. The O2 algorithms and fixed
  profiling implementation are unchanged. The clean placement gate measured
  63.8106% peak utilization with zero audio underruns and zero console RX
  dropped bytes; the one-hour phase soak remains open.

- Established a three-run unchanged-image ITCM baseline before candidate
  retesting. Across all three captures, average cost ranged from 148,233 to
  148,248 cycles (15 cycles, 0.0101%) and peak cost ranged from 306,291 to
  312,790 cycles (6,499 cycles, 2.12%), with zero audio underruns and console
  RX dropped bytes; the failed pre-timing setup attempt was excluded.

- Retested the filter cutoff prewarp cache after ITCM placement. Two full runs
  improved average callback cost by 1.46--1.48%, but both exceeded the
  unchanged baseline’s worst peak. Both capacity results were STAY; the
  candidate was rejected for adoption on headroom.

- Retested envelope and voice-LFO setup caches after ITCM placement. The full
  capacity result was STAY at 65.9806% peak, but average callback cost rose
  1.93% and peak rose 1.25% over the unchanged baseline worst peak; the
  candidate was rejected for adoption on headroom.

- Adopted the voice-owned modulation exponent cache after ITCM placement. Two
  clean full runs showed about a 0.2% average callback benefit, with peaks
  within the unchanged baseline variation; no peak headroom gain is claimed.

- Rejected the specialized single- and dual-source render-loop retest after
  ITCM placement. The full capacity result was STAY at 66.1496% peak, but
  average callback cost increased 2.18% and peak rose 1.70% against the
  accepted modulation-cache reference; all four authorized retests are now
  recorded, and the roadmap/backlog were refreshed with normal profiling-off
  firmware restored and selected two-board HIL passing.

- Reduced repeated filter work during live Instrument snapshot delivery by
  skipping unchanged filter configuration and cutoff/resonance retuning. The
  filter cache test repeats topology, drive, slope, clamp and reset cases
  against the separate-setter waveform reference. The 125-second retry is
  diagnostic evidence only; the accepted clean filter-cache gate is 69.0852%
  peak. Each future callback milestone requires a fresh full measurement.

- Reduced the short dirty dual-source renderer diagnostic peak from 97.1019%
  to 63.3992% through source-reader inlining, profiling zones and named ITCM
  placement; all four runs had zero underruns. The final 126.1-second run used
  one file cycle and is diagnostic evidence only, not the ten-minute capacity
  gate.

- Recorded the accepted clean two-source callback gate at 65.6921% peak
  utilization over 605.2 seconds and 121 windows, with zero underruns and six
  file cycles. The result is a STAY decision for the measured workload;
  broader future voice workloads and the full Phase 2 gate remain open.

- Recorded the accepted clean Env3/matrix callback gate at 66.9571% peak
  utilization over 605.2 seconds and 121 windows, with zero underruns and six
  file cycles. The expanded-envelope workload remains a STAY result; the full
  Phase 2 gate and future per-voice LFO capacity remain open.

- Recorded the pad-sound callback checkpoint at 69.4104% peak utilization
  (STAY) over 605.2 seconds with six save/load cycles, zero underruns, file
  errors or queue drops; documented normal-firmware save/restart validation
  and updated the kit guide. Arbitrary power-loss recovery remains unverified.

- Recorded the completed persistence follow-up: six pattern save/load cycles
  passed after the authorized directory preservation/recreation, with a
  68.9444% peak callback utilization (STAY) over 605.2 seconds, zero
  underruns, file errors or sequencer queue-drop messages, successful restart
  loading, and nine focused HIL tests passing. Arbitrary power-loss recovery,
  longer write soaks, physical panel/MIDI-clock checks and the full Phase 2
  gate remain open.

- Recorded the touch kit/grid capacity follow-up at 67.0844% worst-case
  callback usage with 32.9156% headroom across 122 DWT windows (610.2 s), zero
  underruns or dropped commands, and a STAY decision. Updated Phase 2 status
  to reflect the completed touchscreen kit/grid workflows while keeping
  arbitrary pad lanes, parameter locks, pattern/song persistence, physical
  panel work and the full phase gate open.

- Sequencer rows now address their matching Tracks at MIDI note 60 across all
  16 rows. Scoped voice-map revocation preserves unaffected Tracks during
  rebinds and SFZ loads, and sample metadata edits refresh future hits without
  altering active voice snapshots. Zone resolution remains fixed at velocity
  127 until editable note and velocity lanes are implemented.

- Recorded the recurring callback-headroom evidence: WaveX remains in the
  60–<70% STAY band at 65.8029% with zero underruns, while the DaisySP
  comparison reaches 89.6635% and correctly activates backend-upgrade
  planning. The measured workload and unverified limits are documented in
  docs/callback-performance-log.md; this does not approve a board port or
  purchase.

- The Track-addressed sequencer follow-up measured 66.3492% callback
  utilization for 605.2 seconds with zero underruns and dropped commands; this
  workload remains in STAY and does not close the Phase 2 gate.

- Default Daisy builds now reject the experimental DaisySP filter selection
  with an explicit FILTER error; comparison builds must opt in, while the
  WaveX filter remains the production fallback.

- Waveform previews use **8-bit min/max extrema on the wire**, halving
  amplitude payloads (4,560 bytes for 1,140 stereo columns). Quantization
  rounds outward to preserve peaks and represents silence and both full-scale
  endpoints exactly. The frontend expands bounded chunks onto the existing
  display scale; audio samples remain unchanged. **Protocol version 4 requires
  both MCU images to be updated together.** Unknown/old encodings and
  malformed chunks are rejected before delivery to the UI.
- Waveform scans retain partial columns and unsent packets instead of
  rescanning on TX backpressure. Work yields within 24,576 PCM reads, and
  256-byte envelope data chunks enter UART only when its TX queue is idle. An
  8-million-frame, 1,280-column stereo scan uses 20 packets / 5,720 framed
  bytes (previous batching: 640 / 29,440); shorter scans trade some framing
  overhead for a 1.43 ms maximum waveform-frame wire time at 2 Mbaud. Cached
  waveforms redraw before the 150 ms request settle, and finer cached runs
  satisfy coarser views without another transfer. EOF clipping preserves the
  requested last-bin grid. Host-tested and firmware-built; panel latency,
  control timing and zero-underrun playback still require bench verification.

- Consolidated navigation, sequencer/audition and testing references; removed
  their superseded documents, corrected runtime and memory descriptions, and
  separated completed audit fixes from remaining coverage and hardware gates.

- Started a first-party firmware audit and recorded its remediation task list
  in `docs/backlog.md`.

- **One waveform preview, shared by the Sample tabs.** Browse, Edit and Record
  each ran their own request/receive/render cycle for the trace they show;
  Browse's never fired for a selection made by scrolling, and Record drove a
  separate decimated-preview protocol. All three now hand a sample and a
  window to one `EnvelopePanel` component, which owns the chunk listener, the
  cache and the retry policy. Traces are drawn at one column per pixel from
  the envelope cache's exact min/max downsample, in theme colours. The cache
  keeps several runs at a tier, so the Edit tab's loop-seam halves no longer
  evict each other and re-request forever, and a view is shown from a coarser
  run the moment one lands while its own is still on the way.
- The waveform draw only issues LVGL tasks for the strip being rendered, and
  merges columns on their clipped spans. A 44 s stereo trace cost the UI task
  ~200 ms per frame (18 strips × ~12 ms, every one of them drawing all 2460
  column fills); it is now ~37 ms, no strip over ~3.5 ms. A marker moving over
  the trace costs the sliver it invalidates rather than a whole redraw.
- Sample ▸ Browse previews **any resident sample** under the cursor, not only
  the one this page loaded since boot: the highlighted path is resolved
  against the backend's own records, so a sample loaded before the last
  reboot, or from another page, shows its trace without being loaded again.
  The preview well and its "Load to preview" hint take their colours from the
  theme (the well was a fixed near-black).
- Sample ▸ Record says what it is: recording is not implemented (the backend
  ignores the command; roadmap Phase 1), so the Record key is dimmed with the
  reason and the page shows the current sample's trace instead of reporting
  "Recording..." for a command nothing acts on.
- Sample ▸ Manage asks the backend only when something can have changed. Its
  refresh tick sent twelve messages a second the whole time the page was up -
  five Track-binding probes and a Pool page every 500 ms, each answered - for
  a backend that already pushes every load, edit, unload and bind it makes.
  The page now asks for all sixteen bindings once on entry (the backend paces
  those replies itself), re-asks for its window of the Pool when a push says
  the Pool changed, and only redraws when something has arrived. Sitting on
  the page is now 0 messages a second in either direction, from 600 per 50 s
  each way. A bind made from another tab shows up on the card badge as well as
  the strip.
- **One path bound across the system.** Three different limits coexisted — 96
  on the wire, 200 in the SFZ importer, 255 for a FatFs long name — so the
  importer could resolve a path the wire could not carry and the Pool could
  not store. All three are now `BROWSE_PATH_MAX`, raised to 256 against
  FatFs's own limit rather than any message's convenience; a request carrying
  a long path simply lands in a larger packet class, which the size-driven
  selector already handles and the Pool's metadata paging already exercises. A
  sample library nested a few folders deep no longer silently fails to load or
  save.
- The `.wxi` zone codec and its tests walk a running offset instead of
  hard-coded byte indices (`b[97]`, `b[98]`, …), and the zone's wire size and
  the codec's scratch buffer are derived from the fields rather than typed as
  literals. The old literals were correct only at the old path width — the
  192-byte scratch would have overflowed on the first save of a 312-byte zone.


- An Instrument now owns its filter and amp envelope, and a parameter change
  is addressed to a Track (Track/Instrument model stage 4, in progress). A
  zone follows its Instrument's values unless it sets the new
  `ZONE_FLAG_OWN_FILTER_ENV` — so a 16-pad kit can be given one envelope
  instead of sixteen — and an SFZ import sets that override on every region,
  leaving imported Instruments sounding exactly as before.
  `MSG_CONTROL_CHANGE` carries the Track in its previously-unused `channel`
  field; the backend writes the value into that Track's Instrument, which is
  what a later note reads, and pushes the change only onto that Track's
  sounding voices, so a knob on one Track no longer moves another's held
  notes.
- The runtime filter A/B (`WAVEX-FILTER`) has its own mailbox rather than
  riding on the voice-parameter snapshot: it is an engine-wide bench aid, and
  sharing that path would have carried one Track's cutoff and envelope onto
  every voice.


- `wxcf.hpp`'s `Writer` gained `BeginChunk()`/`WriteData()`, a streaming
  variant of `WriteChunk()` for a payload too large to hold in one buffer — an
  Instrument's oscillator chunk is 32 Zone records and must not land on the
  Daisy's stack. `WriteChunk()` is now those two calls; the wire format is
  unchanged.

- **ESP32 pin allocation** (`pin_config.h`) reconciled against the Waveshare
  ESP32-P4-WIFI6 header. Stale ESP32-S3-era entries that named pins the board
  does not expose (MIPI lanes, touch reset/interrupt, a WaveX I2C bus that
  never existed, the encoder push) are gone; the first encoder's channel B
  moves off a non-existent pin; SPI2 no longer collides with the second PCNT
  encoder; DIN MIDI RX/TX leave the USB-Serial/JTAG pin for an adjacent free
  pair (DIN stays compiled out until the receiver is rewired); the second
  full-speed USB pair is reserved for a future host port. The CD74HC4067 mux
  plan and its flag are removed from `hardware_config.h`. Nothing wired today
  moves except the first encoder's B channel, which could not have been
  connected as defined.

### Fixed

- Fixed arp notes skipped when their musical tick falls just before a block
  boundary but rounds to the block's first audio frame. Free-run and sequencer
  admission now compare rounded frames; host regression and matched board timing
  pass. Mean callback cost rises 0.19–0.22%; physical clock/onset checks stay open.

- Sample/Instrument Browser coalesces progress by active request and retains
  completion/failure independently of audition and inspection traffic. Progress
  bursts no longer overflow the UI reply queues and discard load-to-Track
  completion. Instrument request identities now survive page recreation.
  Physical burst/recovery acceptance remains in HV-034.

- Settings Edit/Done and touches on the selected control preserve focus and
  scroll position instead of repainting the selected card. Added a repeatable
  menu/Settings RENDER benchmark and real-LVGL regression coverage; measured
  ten on-device Edit/Done refreshes at 39,560 pixels versus 636,680 before.
  Long read-only Settings values now obey their column width rather than
  overlapping the title on the 8-inch layout.

- Reduced Daisy inter-MCU UART TX GPIO slew at up to 2 Mbaud after matched
  bench tests linked very-high TX edge rate to SD write CRC failures. UART
  baud, DMA and audio processing are unchanged; faster presets retain their
  existing setting pending qualification.

- Bank HIL stats polling now uses the job's existing deadline so a slow SD
  step does not trigger premature cleanup into an occupied Daisy console.
  The measured 5.107388-second storage stall remains an open hardware gate.

- Play octave and active Pads/Keys range labels now agree with MIDI note names
  without transposing performance notes.
- Busy-overlay load failures and timeouts retain non-spinning error text until
  dismissal. Root-menu Sample/Instrument context reads shared backend
  snapshots.
- Directory browsing retries missing/rejected pages up to three attempts with
  fresh request IDs and a 1.5-second deadline; exhausted listings clear
  selection and expose Retry. The 256-entry limit remains pending the larger
  paging contract.
- UI/main component cycle removed through shared frontend contracts and
  injected panel/browser context; debug console stays with application code.
  Content-change notifications are atomic. Removed unused interface methods,
  task panel-handle and navigation queries, and the bypassed host theme mock.

- Encoder polling uses IDF limit-watch accumulation with an IRAM-safe ISR
  instead of clearing a running counter; edges between reads and re-centres
  are retained. Removed unused counter-reset/snapshot APIs that bypassed
  poller ownership.

- Correlated frontend resident sample loads end-to-end with an additive
  versioned request/reply pair. Delayed progress, failures and completions
  from a previous browser visit cannot change a new load or bind the wrong
  sample. Legacy bench loading remains supported; both updated images are
  required for UI loading.

- UART initialization now rejects missing PacketRouter injection with an error
  instead of routing to a silent dummy. The router is fixed after
  initialization; an impossible missing-router dispatch fails explicitly.

- Made ESP32 UART diagnostic counters atomic, preserving concurrent RX/TX
  overflow increments and allowing race-free reads from diagnostic tasks.

- Removed the uncalled UART stop API and its incomplete
  teardown/reinitialization path. The frontend link retains application
  lifetime; UI suspension does not destroy the driver or its synchronization
  objects.

- Removed the unused ESP32 packet-router singleton and accessor; the injected
  ApplicationContext router remains the sole frontend routing owner.

- Fixed frontend review F8: load-to-Track retries rejected bind enqueues, then
  confirms the resident ID through correlated Track readback before reporting
  success. Timeout, navigation and disconnect stop UI retry; admitted binding
  mutations are never resubmitted.

- Fixed frontend review F7: sample-load RAM admission is backend-owned,
  allowing resident reuse when the file exceeds the remaining free block.
  Added a loader regression proving reuse preserves identity and performs no
  allocation/read.

- Fixed frontend review F6: Play filter/envelope controls start from
  correlated per-Track Instrument readback and wait for confirmation after
  edits. Stale, disconnected and out-of-range values cannot cause
  default-based jumps.

- Fixed frontend review F5 with additive versioned directory-page correlation
  across both MCUs. Old directory/filter/page replies and duplicates cannot
  populate the active browser. Legacy bench browsing remains supported.

- Fixed frontend review F4: pending sample-load tags and geometry no longer
  replace the confirmed resident editor selection. Failed sends/loads and page
  exit preserve the previous sample; success adopts the backend-assigned ID.

- Fixed frontend review F3: browser responses cross synchronized bounded value
  queues; RX no longer writes directory entries, selection, persistent strings
  or status buffers. Added concurrent handoff and deferred-application tests.

- Fixed frontend review F2: the inter-MCU client retains releases for admitted
  Play/DIN/USB presses through queue pressure and page exit, with bounded
  retry and ordered retriggers. Play no longer marks rejected presses as held.

- Fixed frontend review F1: held Play notes retain their originating Track
  across selection changes. Added a real-LVGL regression; physical acceptance
  is HV-034.

- Fix a use-after-free in the Sample Browser's deferred metadata update. The
  queued update held a pointer into the file browser's entry array and
  survived leaving the page, so re-entering the browser replayed it against
  the freed array. The entry is now copied by value and every deferred flag is
  cleared on page exit.

- Make resident sample loading cooperative so UART notes, releases, controls
  and MIDI clock are serviced between bounded payload reads. Keep incomplete
  PCM private, reject conflicting storage work, release failed allocations,
  and retain completion/error replies when the UART queue is full.

- Match streamed audition to resident sample gain across -24 through +12 dB:
  retain attenuation at the minimum, amplify positive settings with saturating
  CMSIS q15 scaling, and preserve bit-exact unity playback.

- Correct sequencer probability weighting: a 50% step now fires near 50%,
  rather than 58.6%, with bounded deterministic random-number scaling.

- Preserve already-scheduled drum retriggers across unrelated live Pattern
  edits; mute/melodic changes cancel them and earlier boundaries clip them.

- Retain session Track pan for future notes as well as held voices, combining
  it with Instrument/zone pan while preserving step locks and preview
  isolation.

- Keep melodic Song gates alive by deriving callback cleanup from the playing
  Project pattern; pending editor changes no longer affect cleanup early.

- Publish complete Instrument arpeggiator settings to the audio callback,
  including updates and disable across reused snapshot slots.

- Prevent sequencer Locks/Grid mode changes from overflowing LVGL's
  invalidation list into a full-screen refresh. Real-LVGL host regression
  reduces submitted pixels from 1,024,000 to about 270,000; device timing
  remains unverified.

- Fixed Menu selection scrolling, Pad Map naming/sample overlays, Song
  playback labeling and disabled Song buttons on the dark UI theme. Shared
  header context now stays within the meter/CPU strip boundary and uses
  ellipsis with bounded cached text to avoid repainting identical labels. MIDI
  diagnostics now identifies unavailable legacy fields instead of presenting
  zero as a measurement.

- Removed leftover Global LFO unit placeholders and made recording help text
  follow the confirmed take state.

- Sample-save SD bus errors now attempt a lower clock after closing job files,
  retaining 4-bit mode and the failed result for explicit retry. Fixed-clock
  bench copies fail with a data-CRC error at 25 MHz and pass at 12.5 MHz;
  remount after the write fault still fails on the bench card (HV-025). No
  save is automatically replayed.

- Mono sample audition now feeds both stereo outputs instead of only the left
  output.

- Restore four-bit SD operation starting at 25 MHz, with the existing
  automatic clock fallback to 12.5 MHz. Negotiation keeps the bus width fixed
  instead of starting every card on the temporary slow one-bit configuration.

- Sample Edit touch drags now reach the value tile through its fill and knob;
  touching a tile selects it without moving the strip. Loop-marker drags keep
  the continuous waveform until release instead of hiding the held handle.
  Navigation encoder pushes now advance the focused parameter.

- Queue live MIDI/Track presses once per input instead of once per resolved
  layer, and batch routed admission through the prepared voice map. FIFO key
  identities preserve repeated-key, stolen-note and routing-change releases;
  live note-offs cannot release unrelated sources or sequencer notes. Overflow
  releases remain effective for triggers waiting behind the callback work
  limit.

- Simultaneous layered sequencer events now plan admission before
  materializing surviving voices. The 16-Track/four-layer pressure workload
  fell from a 114.51% callback peak to 66.00% over ten minutes, preserving
  whole-note steals, choke ordering, sample offsets and random seeds. Full
  mixed-channel soak and physical acceptance remain open.
- WAV read recovery retries the failed absolute read position, preserving
  trimmed region and loop boundaries instead of calculating a position from
  the full file. SD fault-injection validation remains pending.
- Bound metadata-page wire lengths and remove undefined FatFs-option and
  MIDI-routing enum conversion warnings without changing their behavior.

- Browser replies survive Daisy transmit-queue backpressure; the latest
  pending listing is retried from the main loop. UART health separates RX
  overruns from rejected TX enqueue attempts. ESP32 UART service uses the IDF
  IRAM ISR and an earlier FIFO threshold, and drains recoverable ring-full
  events.
- Finishing directory pagination preserves an already selected sample instead
  of resetting selection to the parent directory. Restart HIL follows logger
  files truncated in place.

- Native-USB debug replies use one bounded driver enqueue instead of the
  best-effort character writer, with failed enqueues exposed as
  `reply_dropped`. Sequencer/sampler hardware tests wait for confirmed mixer
  and Instrument readiness before issuing the next edit.

- Sample and Instrument browsers now expose all 256 entries supported by the
  current listing protocol, instead of hiding saved kits after entry 50. Daisy
  retains the matching complete index cache for late-page audition lookups.

- Kit hardware tests wait for paginated entries, sample-reference inspection
  and confirmed save completion; parameter-lock tests and the stereo capacity
  benchmark use the current Pattern Manager navigation.

- Use the conservative SD bus defaults in `hardware_config.h` after the
  inserted card repeatedly failed format/folder writes with CRC errors in the
  previous configuration. Physical formatting, repeated Pattern saves and
  reboot/reload pass with the fallback. Faster/wider bus operation and
  streaming throughput/soak remain open at HV-001.

- Use RGB565 for the 8-inch display after RGB888 produced a stable scrambled
  physical image despite a clean UI snapshot. The same panel geometry, PPA
  rotation and timing rendered correctly in the RGB565 hardware comparison.

- Opening the Instrument LFO tab no longer accesses a missing unit widget;
  Rate updates the tile description used for its Hz/note label. Found by the
  save/load hardware test.

- Sequencer tempo changes retain musical phase, and Project Save permits MIDI
  clock ticks/Stop through its dispatcher lease.

- Instrument Save copy now checks both oscillator maps' on-card WAV
  dependencies against the same format and per-sample size limits as recall
  before creating a temporary WXI. Oversized, missing or invalid dependencies
  reject the save without changing Track bindings, Sample Pool ownership or
  the sound undo point. Host regressions cover oversized resident samples, the
  exact stereo size boundary, missing/truncated files and sparse Oscillator 2
  dependencies; device save rejection still needs a bench check.

- Fixed ESP32 debug `STATE` replies truncating full Instrument/filter values
  before `oscmono`: the static reply buffer is now 1024 bytes and emits
  explicit `ERR state_overflow` on exhaustion. Complete `oscmono` readback is
  covered by the frontend build and flash; 293 ESP32 host tests passed via
  hooks, and the final HIL run passed 11/11 cases in 75.17 seconds.

- A single-source voice's region fade-out was applied after the filter and
  envelope, so once a sample passed its end frame the whole voice was
  multiplied by zero: no release tail, and no resonant ring through it. It now
  shapes the source before the filter, as the dual-source path always did, so
  a filter at high resonance rings through the amp release.

- The SRAM debug image (`make daisy-debug-build`) links again. It had
  overflowed the SRAM region by about 10 KB at `-O0`; the vendor archives
  (libDaisy, HAL, FatFS, USB) are now built `-Os` in that profile only
  (`WAVEX_SRAM_DEBUG_VENDOR_OPT`), leaving WaveX sources at `-O0` and about 60
  KB of headroom. The QSPI and Stage B images are unchanged.

- Shared headers skip unchanged title/context text. Diagnostics updates card
  text, warning colours and table cells only when their displayed values
  change, preserving live sampling, sparklines and Freeze while avoiding
  repeated full-screen Daisy-tab repaints.

- Shared value tiles/dials skip unchanged appearance updates; Instrument
  curves redraw only when their points change. Play latch updates restyle
  affected keys and keep the latch/transpose tiles current. Compact tile text
  restores its content width when returning to numeric display. Broader
  hardware redraw comparisons are documented separately from the completed
  sequencer measurements.

- Reduced sequencer touch latency by caching unchanged softkey/header/row
  styles, using flat grid cells, retaining confirmed rows during readback and
  consuming replies more promptly. Step toggles act once on touch-down.
  Matched two-board playback measurements fell from 561 ms to 44 ms mean
  touch-event-to-confirmed-refresh time; see the UI latency notes for limits.
  Added opt-in timestamp/pixel tracing and a repeatable UI latency benchmark.

- Apply the bench-verified SPI output slew setting after initialization and
  recovery. Previously failing 24 MHz receive checks passed with this setting;
  the shared hardware macro retains an electrical A/B option.

- Fixed an SPI cutover stall found on hardware: a late Daisy TX-DMA interrupt
  could outlive libDaisy's transfer owner and starve foreground/USB service.
  Successful completion now retires pending DMA interrupts only after both
  streams stop; errors retain ownership for bounded recovery.

- Fixed named, split, and multi-zone keyboard Instruments being reported as
  bare first-sample bindings instead of their actual zone map.

- Fixed WXI files being omitted from Instrument Browser listings and rejected
  malformed or overlong browse requests before filesystem access.

- Fixed Track MIDI input values being narrowed before validation, which could
  wrap a wide value into another channel.

- Fixed per-voice filter updates recalculating coefficients redundantly when
  cutoff and resonance change together during triggers or inherited live
  edits.

- Rapid velocity and probability drags now retain pending edits while waiting
  for backend readback; stale replies cannot replace the latest local preview.

- Fixed scheduled note playback to honor each step's note and velocity,
  preserve note/step identity through retriggers, and select overlapping
  velocity layers with the configured crossfade.

- Fixed prepared sequencer voice-map publication to copy only live zone
  capacity during Instrument and control updates, preserving mailbox ownership
  for the borrowed consumer snapshot.

- Fixed sequencer preparation and publication to refresh only changed Tracks,
  preserving unaffected Track voice maps during control and pattern updates.

- Fixed accepted pattern Save and Load operations stopping the streaming
  preview before foreground file work while resident Track voices continue;
  the original FatFs `FR_INVALID_OBJECT` cause remains unproven.

- Set the default Daisy SD clock to the conservative 25 MHz setting after
  sustained 50 MHz pattern writes produced controller CRC and timeout errors,
  and added first-error FatFs/HAL diagnostics for foreground pattern I/O. The
  original pattern directory was preserved as `wavex/patterns-failed-0908` and
  replaced with a fresh `wavex/patterns` after explicit authorization.

- Avoided full zone scans for unique single-note drum pads within the compact
  indexed window while retaining the generic ordered layering fallback for
  wider ranges, overlapping layers, and velocity splits.

- Removed duplicate WaveX filter coefficient calculation during voice retuning
  by applying cutoff and resonance together, preserving the existing filter
  response and integrator state. A clean audio/grid-only follow-up measured
  68.3521% peak utilization and 31.6479% headroom over 605.2 seconds (STAY),
  with file operations excluded; the later persistence workload is recorded
  below.


- Callback-headroom reports retain the distinct STAY decision for 60–<70%
  utilization; duplicate Python enum values previously printed that band as
  COMFORTABLE. Boundary tests cover every gate decision.

- Daisy stream startup now publishes the audio ring only after prebuffered
  frames arrive, preventing a false underrun and premature empty playback on
  each audition. Hardware regression coverage repeats start, loop, and stop
  five times.

- Sample Edit audition now previews by Pool id through the Daisy stream
  without changing Track bindings. Edits apply only to the matching open
  sample, and opening a new sample resets unrelated stream metadata. HIL
  coverage verifies track and loop preservation, stream ownership, loop
  wrapping, and page teardown during waveform traffic.
- Browser HIL tests now isolate each test's home page, wait for deferred UI
  state, and use the full SampleLoad path payload. The complete 45-test suite
  passes, including the Sample Edit, loop, and navigation cases.

- Deferred softkey actions now use a bounded queue and are cancelled before
  page or tab exit, so stale callbacks cannot reach destroyed UI owners.
  Queue-full and LVGL scheduling failures reject the press without running it
  inline; focused host tests cover cancellation, capture release, and
  ordering.

- Listener registrations now fail closed when mutex allocation fails,
  serialize registration and observation with recursive synchronization, and
  release listener mutexes during teardown. Host coverage exercises allocation
  failure, concurrent registration, and receiver-safe deregistration.

- Harden the dormant inter-MCU SPI DMA paths: retain driver-owned descriptors
  through timeouts, process both directions before releasing buffers, use
  hardware READY signaling, recover Daisy DMA without blocking audio, and fix
  parser capacity, actual-length checks, sequence wrap and duplicate delivery.
  Regression tests cover shared state and both device adapters. Both SPI flags
  remain disabled; live UART behavior is unchanged. Hardware DMA verification
  remains a separate gate.

- Sample load failures display the instrument-import busy reason consistently.

- Calibration responses publish complete snapshots before the UI consumes
  them.

- A timed-out UI task stop preserves the object still referenced by the
  running task.

- UART teardown leaves the event queue to its owning driver and releases the
  driver when subsequent mutex allocation fails.

- Browse responses reject entry counts beyond their copied buffer and bound
  logging of wire filenames.

- Waveform reception synchronizes request identity and publication, accepts
  backend EOF clamping, and bounds retries when cache admission fails; late or
  aborted responses cannot overwrite a newer request.

- Sample retirement waits for generation-specific callback acknowledgement;
  live parameters, mixer controls, modulation and telemetry cross complete
  snapshots. Per-track updates preserve other tracks, malformed note addresses
  are rejected, and imports exclude conflicting pool mutations. Sample
  identity compares full paths to avoid hash collisions.

- SD reinitialization restores the SDMMC interrupt priority so recovery cannot
  leave it above the audio interrupt.

- Sample memory validates allocation identity and bounds before mapping or
  freeing handles, and resets allocator state on initialization.

- Hardened protocol message defaults and added an explicit busy reason for
  sample loads while an instrument import owns the sample pool.
- WXCF/WXI readers now distinguish clean EOF from I/O failure and reject
  truncated, overlong, duplicate, or otherwise malformed records.

- Daisy sample rebinding now retains a sample selected from the track's
  previous instrument until the replacement binding owns it.

- Shared WAV header parsing now rejects chunk extents that overflow the
  representable reader offset instead of wrapping into a later header.

- Sample ▸ Edit: the parameter strip follows `Param >` / `< Param` onto a card
  past the visible four. It was laid out only with the values, so the focus
  ring landed on a hidden card and the strip stayed put until a value changed.
- Sample ▸ Manage: a freshly built card list carried no focus ring or bound
  fill; they were applied by the next tick's unchanged-rows pass, which no
  longer runs unprompted.
- Sample ▸ Edit edits landed on the wrong sample. `SampleEditMessage`
  addressed the sample with a one-byte `slot`, but Sample Pool ids start at
  1024, so every id was truncated — to 0 for the first Pool entry, which the
  backend read as "the newest loaded sample". Loop On for one sample silently
  set the loop on whichever sample had loaded last. The message now carries
  the 16-bit Pool id (`PROTOCOL_VERSION` 3), and the backend drops an edit for
  an id it does not hold instead of guessing. Both boards need reflashing
  together.
- Sample ▸ Edit: the waveform's "L" lane label was hidden under the S handle
  whenever the start marker sat at the file's head. The L/R labels now sit
  either side of the channel divider, the one band the S/E and LS/LE handles
  never cover.
- The Sample Pool now remembers each sample's **card path**, which saving an
  Instrument depends on. A Pool id names a slot in this boot's registry and
  means nothing in a file, and the only path the Pool kept was in the wire's
  display field (`SampleMetadata::name`, `FILE_NAME_MAX`) — too short for a
  real card path, so `/99 - Vintage Sound Library/Minimoog/Samples/…` arrived
  truncated and unopenable. The path is now stored per record, deliberately
  off the wire so the paged metadata frame does not grow. A path too long even
  for that bound (an SFZ region can resolve one) stores nothing rather than a
  truncation: a truncated path is not a shorter path, it is a wrong one, so a
  save that needs it fails loudly instead of writing a zone that silently
  never loads.
- The Pool's SDRAM partition grows 192 KB → 256 KB to hold the paths, taken
  from the render scratch, which shares a fixed budget with it and has no
  consumer yet. The sample arena — the one number that would have cost
  user-visible sample memory — is unchanged.
- Sample ▸ Browse **"Load to preview" never showed a waveform.** The browser
  compared the loaded sample's path against the selected entry's *name*, so
  the "is the selection the loaded sample" test could not pass, and the
  envelope request went out under the request tag rather than the Pool id the
  Daisy had assigned, so the Daisy dropped it and the panel sat through a full
  timeout. Both are fixed; the request now waits for the sample's metadata to
  arrive (it lands with LOAD_COMPLETE) and uses its id.
- **Waveform drawn into the left half of the panel**, zero line on the right,
  for any file whose length is not a whole number of envelope tier columns —
  which is nearly every file. The cache clamped a request's end frame to the
  file and then derived the tier from that clamped span, filing the run one
  tier finer than it was and so claiming half the frames it covered. The
  request end is no longer clamped (the Daisy clamps at end-of-file itself); a
  regression test uses the 4m39s file that exposed it.
- "Sample will not fit" was raised through the busy spinner, so it spun over a
  refusal and, six seconds later, rewrote itself as "No response from
  backend". It is now a plain notice: no spinner, tap to dismiss.
- The Browse detail panel's headline truncates with dots instead of wrapping a
  long file name over the waveform, and its status line has room for two
  lines, so the Track-replace prompt no longer runs under the play bar.
- Per-load `LOAD_PROGRESS` callbacks (about a hundred per file) no longer log
  at INFO; they flooded the log ring on every load.


- A shifted softkey fired the *unshifted* action in the same slot: Shift was
  unstuck (swapping the row back) before the callback was read, so "Track +"
  on the Sample Manager ran "Unload". Present since Shift landed, on the touch
  path too; found by the new panel-key HIL test.
- Clockwise on the panel encoder decremented values on the Play and Sample
  Edit pages while feeling right in the Sample Browser, Sample Manager and
  Instrument stages. Root cause was one level down: the encoder (PCNT unit 1)
  counts negative on a clockwise turn as wired, so clockwise arrived at pages
  as `EncoderDown`. The pages that felt right were the ones that had
  (unknowingly) compensated by treating `EncoderDown` as "forward"; the pages
  honouring the documented clockwise-is-positive contract were the ones that
  looked broken. Direction is now a single per-encoder setting
  (`WAVEX_ENCODER_DIRECTION`, `WAVEX_PCNT1_DIRECTION` in `hardware_config.h`)
  applied once in the PCNT task; the three compensating pages read
  `InputEvent::steps()` like the rest, so clockwise is forward/increase
  everywhere and no page decides direction.
- The debug console's `NOTE ... MIDI` form rejected MIDI channel 16: Track
  indices (0..15) and MIDI channels (1..16) were bounds-checked with one
  shared comparison. Found on the bench by the new routing tests.
- The console's `TRACKS` reply overran `PrintLine`'s 256-byte line when Track
  routing was first appended to it, truncating the last entries — routing
  moved to its own `ROUTING` verb. Also found on the bench.
- The Daisy dispatch tests' malformed-payload sweep silently stopped covering
  `MSG_MIX_OP`: `TotalCalls()` did not count `mix_ops`, so an undersized mixer
  payload reaching a handler would not have failed the test its own comment
  says it should.

### Removed

- MIDI Bank Select: the Project-wide Bank number map, its MIDI banks tab and
  `MSG_BANK_MAP_OP`/`MSG_BANK_MAP_STATUS` (IDs 0x97/0x98 reserved). CC0/CC32 are
  ignored; Project files skip old map chunks.

- Bank Manager Recall (one Bank slot into the selected Track) and Preload (pin
  every Bank sample): sounds now load with the Banks page's Add, Replace and
  Replace all. `MSG_BANK_OP` rejects operations 6 and 7, whose values stay
  reserved; Slot tools keeps the file and slot copy/move operations.

- Withdrawn the ESP32-hosted USB sample importer, Storage USB role, MSC dependency
  and bulk UART file-transfer protocol. USB import belongs on Daisy with local
  USB-to-SD copies; ESP32 OTG remains dedicated to MIDI. Daisy implementation
  and its host-port/storage prerequisites remain open in the roadmap/HV-042.

- The `WAVEX-FILTER` console command, `scripts/wavex_filter.py` and the
  engine-wide slope/drive mailbox: slope and drive are Instrument parameters
  now, so the bench switch had nothing left to switch.

- The engine-wide DaisySP `Svf` bench topology and the
  `WAVEX_DAISYSP_FILTER_ENABLED` build option. Its measured callback cost had
  already blocked it, and the Instrument-owned topology replaces the A/B.

- **The decimated waveform preview** (`MSG_PREVIEW_REQ` 0x0A /
  `MSG_WAVE_CHUNK` 0x11, roadmap Phase 1.5 item 5). Every Sample tab now draws
  from the envelope protocol, so the request, the chunk, the Daisy's
  most-recently-loaded preview job and the ESP32's chunk listener are gone
  rather than left as a second path nothing calls; the two type values are not
  reused. A board still sending them is counted under the Diagnostics link
  card's unknown-packet figure, which is the version-mismatch signal that card
  already reports; for that figure to mean it, the Pool page and stop-audition
  replies - routed, but never listed as known - no longer count there either,
  so an ordinary session reads 0 unknown. The link cards read `envelope` where
  they read `wave`.


- `ZONE_FLAG_LIVE_FILTER_ENV`, and the engine-global "what the knobs say"
  parameter block behind it. It existed only because nothing could write a
  zone or an Instrument default; both are now writable, so note resolution
  takes no engine state at all.


- `SoftkeyBar::focusNext()/pressFocused()` and the focus index behind them:
  nothing called them, and `SoftkeyBar::press(n)` is what the panel needed.
- The global MIDI receive-channel filter on the ESP32
  (`midi_set_input_channel`, Settings › MIDI). It sat in front of sixteen
  per-Track `midi_in` settings as a second, conflicting filter — a Track set
  to listen on channel 5 could be silenced by it with nothing on screen to
  explain why. Everything it could express is expressible per Track. The
  settings row now points at the Track page; until that page lands (stage 4)
  the defaults reproduce the old behaviour and the debug console sets routing
  for bench work.

## [0.5.0] - 2026-09-05

### Added

- A recurring Daisy callback-headroom gate and durable performance log. Raw
  `DWT->CYCCNT` counts from persistent QSPI `-O2` profiling builds are
  evaluated by `make perf-eval` / `make perf-record`: under 70% worst-case
  stays on the STM32H750, 70–80% blocks for investigation, and 80% or above
  with callback features remaining activates the documented backend
  chip-upgrade path. The gate runs at phase boundaries, after callback-budget
  changes, and every four weeks during active callback work. The row records
  what was measured, not what was typed: the profiling image prints a
  `profile_config:` line (core clock, sample rate, block size, storage layout,
  hot-path `-O` level) with every window, and the evaluator takes the cycle
  budget, the Image column and the stream-underrun count from the capture,
  refusing one without the line, from an SRAM image, or spanning more than one
  serial session (one capture per scenario).
- A debug harness and a hardware-in-the-loop suite
  (`docs/features/debug-harness-and-hil.md`, now built). Both boards accept
  `WAVEX-DBG <seq> <VERB> ...` on their consoles and answer `WAVEX-DBG: <seq>
  OK|ERR ...`, so a script waits for its own ack instead of sleeping. ESP32:
  key/encoder/pot injection into `InputDispatcher`, a synthetic touch indev
  (`TAP`/`TOUCH`), `STATE` (navigator, selected Track and its binding, softkey
  labels/enabled/centres, plus per-page state via `UIPage::consoleState`),
  `TRACK`, `HOME` and `PAGE` (tab switch, browser `DIR`/`SEL`). Daisy:
  `STATE`, `TRACKS`, `SAMPLES`, `MSG` (any message straight into the
  dispatcher) and `NOTE`. One shared, host-tested line reader and parser
  (`firmware/shared/debug/console_command.h`) replaces the per-token matchers;
  the legacy `WAVEX-LOG`/`WAVEX-FILTER`/`WAVEX-SCREENSHOT` lines still work.
  `make test-hil` runs `tests/hil/` (19 tests: the harness, page routing, and
  the stage-2 Load-to-Track workflow end to end) from the devcontainer with
  both boards attached; it skips with no board.
- `make flash-fast` updates both boards for an edit/test loop: ESP32
  persistently over the P4's USB-Serial/JTAG port and the Daisy volatilely
  into SRAM over SWD, concurrently, with the serial loggers left attached.
  10.8 s wall for both from the devcontainer. ESP32 flashing prefers that JTAG
  port (fallback: the CH343 bridge) and the Daisy SWD targets check for the
  ST-Link and the GDB server first; a Daisy SRAM load that does not complete
  now fails the target instead of printing success.
- The Daisy's per-voice lowpass can be switched at runtime between the
  first-party TPT SVF and `daisysp::Svf` for A/B listening
  (`audio/voice_filter.hpp`): `WAVEX-FILTER <wavex|daisysp> [12|24] [drive
  0-100]` on the debug console, or `scripts/wavex_filter.py`. Only `svf.cpp`
  from DaisySP is compiled and linked (~1.8 KB); it is a listening aid, not a
  parameter, and does not survive a reboot.
- `docs/firmware-size-log.md` and `scripts/firmware_size.py` (`make size`,
  `make size-record NOTE="..."`): one row per measured build with text/data/
  bss, flashed image size and RAM, so growth is attributable per feature and a
  regression shows as a step. Backfilled from v0.4.0 through the 2026-09-04
  image-slimming series by rebuilding each commit.
- The ESP32 blanks the panel backlight after five minutes without touch,
  button, or encoder activity, then restores the selected brightness on the
  next interaction to reduce panel burn-in risk.
- A fast Daisy SRAM iteration path (`make daisy-debug`) now builds in a
  dedicated cache and loads over ST-Link/GDB without touching the persistent
  QSPI image. The existing DFU targets remain the guarded QSPI persistence
  path.
- Play now asks the Daisy for backend-authoritative state for its selected
  Track and reports whether a bare sample or imported Instrument is actually
  bound and playable. Empty Tracks explicitly distinguish **Audition**
  (streaming preview only) from **Load + Select** (creates a Play binding).
  The Sample Manager now reads the same shared binding cache instead of
  highlighting the last Select command it sent. Hardware verification of
  chromatic playback remains outstanding.
- `MSG_TRACK_BINDING` carries the bound instrument's name, so the UI can say
  *which* Instrument is on a Track. An import's samples are private to the
  loader and never pushed as `MSG_SAMPLE_META`, so the frontend had no other
  way to name one.

### Changed

- **The Sample Pool** (Track/Instrument model stage 3, §4). One indexed,
  refcounted registry (`firmware/shared/audio/sample_registry.hpp`,
  host-tested) replaces the engine's 32-entry WAV list and the SFZ loader's
  private sample table. `WAVEX_SAMPLE_POOL_CAPACITY` = 1024; ids name their
  registry slot with a generation in the high bits, so a lookup is one index
  and one compare and a stale id fails rather than resolving to whatever
  recycled its slot; records live in a 192 KB SDRAM partition, the 2 KB id
  index in SRAM. Refcounted by path: loading a file that is already resident
  is a hit that answers with the id it had and reads nothing from the card; an
  import's WAVs are ordinary Pool entries - listable in the Sample Manager,
  shared between imports and with user loads, released per Track behind a
  per-track voice stop (the other fifteen Tracks keep sounding). Consequences
  the user sees: any number of Tracks can hold imports at once; a sample can
  replace an imported Instrument (behind the usual prompt) and frees what only
  that Track held; loading a sample no longer cuts off sounding notes (a load
  frees nothing); nothing is ever silently evicted - a full Pool or arena
  fails with a reason. The Daisy assigns ids now: `MSG_SAMPLE_LOAD`'s id is a
  request tag and the browser adopts the id LOAD_COMPLETE reports. An unload
  pushes the record with its resident flag clear, so the frontend's cache
  stops listing unloaded samples (it used to).
- The Sample Pool is paged, not mirrored: `MSG_SAMPLE_META_PAGE_REQ` /
  `MSG_SAMPLE_META_PAGE` (0x49/0x4A) return one window of resident records in
  a single frame, retried when the Daisy's TX queue is full, and the Sample
  Manager pages through the Pool (Down past the last row turns the page,
  wrapping around) with a "used by: T1,T3" column and a `[loaded]` mark for
  user-pinned samples. `SampleMetadata` gained `used_by` and a pinned flag (88
  -> 90 B); PROTOCOL_VERSION is 2.
- `BenchmarkRegistryScan()` (profiling builds) is retired: it measured the
  linear scan the Pool replaces; its numbers stand in the model doc §4.
- The Daisy's "TX queue full" log line is rate-limited to one per second with
  the running overflow count: a directory listing produced hundreds per second
  and overran the log ring badly enough to drop console replies.
- Browse **Load** now lands a sample on the selected Track: once the Daisy
  reports it resident the browser binds it (`MSG_SAMPLE_SELECT`), so the Keys
  play it with no further step (Track/Instrument model §6.1 A). An empty Track
  needs no prompt; an occupied one opens the Track picker with "Track *n*
  holds *X* - replace?", the same picker `.sfz` loads already use. A Track
  holding an imported Instrument is not offered as a sample target - the
  picker says why - until the Sample Pool lands.
- Sample Manager **Select** is now **Assign**, and asks once ("press Assign
  again to replace") before rebinding a Track that holds a different sample.
- A sample load that fails on the Daisy now says why on the browser's status
  line instead of leaving the spinner to time out: `MSG_SAMPLE_STATUS` gained
  `SAMPLE_STATUS_LOAD_FAILED` (0x12) carrying a `SampleLoadFailReason` (no
  SDRAM / open / format / RAM / read / registry full). Additive; the load
  states are now named (`SampleStatusState`) rather than bare numbers.
- The "Voice" page is now the **Instrument** page (main menu, page title, Init
  default name and status). It edits the selected Track's Instrument; the
  Save/Load softkeys say they wait on the `.wxi` Instrument file rather than
  "a preset format". Track/Instrument model stage 1, strings-and-docs half.
- Code identifiers follow the Track/Instrument vocabulary (stage 1, second
  half; no behaviour change): `Tracks::Track()` replaces
  `InstrumentBank::Slot()`, `kNumTracks` replaces `kNumInstrumentSlots`,
  `Voice::track`/`VoiceTriggerParams::track` replace `slot`,
  `VoiceManager::StopTrack/ReleaseTrack`, `SfzLoader::TrackLoading/
  TrackLoaded/TrackName`, the pattern's per-track step row is `TrackSteps`,
  and the ESP32 page is `UIInstrumentPage` (`ui_instrument_page.*`) with
  `Param::Track`/`currentTrack()` on Play, Instrument and Sample Manager. The
  digital voice count is now `WAVEX_NUM_VOICES` in `hardware_config.h` (was
  `kNumVoices` in `voice_manager.hpp`), `static_assert`ed by `VoiceManager`.
  Daisy log lines say `track=` where they meant a Track. Wire-struct field
  names in `protocol.h` still say `slot`; they change with the protocol-doc
  rename.
- Daisy region fades no longer divide per sample. `RegionFade` is prepared
  once per voice per audio block and the per-sample gain is a multiply and a
  table lerp; the previous per-sample 64-bit integer divide was a 100+-cycle
  library call, up to twice per sample for a region with both fades. The fade
  table is also built in single precision, which drops ~4 KB of
  double-precision libm from the image.
- SFZ import parses opcode numbers with a small decimal parser instead of
  `strtof`. newlib's `strtof` is the full correctly-rounded `strtod` with
  hex-float and inf/nan handling; it cost ~8 KB of flash and put `malloc` on
  the import path through its big-integer scratch allocator. Hex floats and
  `inf`/`nan` - which no opcode carries - are now rejected as invalid values.
- Daisy `UART_LOGx` output now reaches the log ring. On the Daisy the shared
  macros expanded to `printf`, whose stdout is libnosys's failing `_write`
  stub - the text was discarded, yet the call kept newlib's buffered stdio (~5
  KB) linked. `WaveX::Debug::Printf` now formats into the non-blocking log
  ring like every other line; a first-party `printf`/`putchar` sink catches
  the four `USBD_ErrLog` calls libDaisy's USB stack still makes. The
  never-called `wavex_sd_log` bridge is removed.
- The Daisy build no longer compiles or links DaisySP or the CMSIS-DSP shim.
  Neither contributed anything to the image: no DaisySP symbol was linked, and
  CMSIS-DSP's only surviving routine was `arm_copy_q15`, a plain copy loop now
  written as `memcpy`. Both remain available as submodules for the roadmap
  items that would justify them (band-limited oscillators, send effects,
  FFT/polyphase resampling); `docs/architecture.md` no longer describes
  streaming resampling as CMSIS-based.
- The Daisy SD mount links FatFs to libDaisy's SD driver directly instead of
  through `daisy::FatFSInterface`. That wrapper references the USB host disk
  driver unconditionally, so it pulled the entire USB host MSC stack (~8 KB of
  flash, 2 KB of RAM) into a firmware with no USB host in use. Mount behaviour
  is unchanged; SD streaming on hardware has not been re-verified since the
  change.
- The ESP32 no longer prints LVGL's `sysmon: NN FPS ... CPU N%` line every 300
  ms, and no longer draws the FPS/memory overlays: `CONFIG_LV_USE_SYSMON` and
  its perf/memory monitors are off in the tracked `sdkconfig` and
  `sdkconfig.defaults`. They are measurement instrumentation; the defaults
  file keeps the block commented with the re-enable recipe, and
  `docs/performance_monitoring.md` says when to use it.
- The per-voice SVF gained a 12/24 dB slope switch and a drive control that
  soft-clips the bandpass term inside the integrator loop, so a hot resonance
  folds into a level-limited tone instead of a clean sine that grows without
  bound. Both default off: an unconfigured filter is bit-identical to the
  linear 12 dB filter it was. Neither is on the wire or in the UI yet; see the
  `WAVEX-FILTER` console command (next entry) for A/B listening.
- The Daisy image shrinks by ~117 KB (409 KB to 292 KB) because its large
  callback/loader state no longer ships as a flash image of its defaults.
  `SequencerTransport`, the sequencer voice map and its mailbox, the SFZ
  `InstrumentBank`, mapped instrument and sample table were constant-
  initialised - a few non-zero defaults (`key_hi = 127`, `velocity = 100`,
  `tempo = 120`) made the linker emit all 121 KB into `.data`, to be copied
  into SRAM at boot. They are now constructed into zero-cost `.bss` storage at
  startup (`bss_static.hpp`), and `SfzLoader::Reset()` /
  `Sfz::Parser::Reset()` rebuild in place instead of through 34 KB and 20 KB
  stack temporaries.
- **The Daisy real-time path is now built at `-O2`** (`WAVEX_DAISY_OPT`,
  previously `-O0`). Image 275 772 to 189 636 bytes; RAM unchanged. At `-O0`
  the voice render loop made ~19 calls per sample per voice, all of which now
  inline. `-O3` was measured at 218 816 bytes and not adopted. Existing build
  directories keep their configured level: `make daisy-clean` first. The DWT
  callback measurement and a zero-underrun soak on the `-O2` image are still
  owed (roadmap "Callback budget").
- Daisy main-loop-only sources (SFZ import, file browsing, inter-MCU message
  dispatch, SD bring-up, `main.cpp`) are now compiled `-Os` regardless of
  `WAVEX_DAISY_OPT`, which still governs the real-time path and stays `-O0` by
  default. Override with `-DWAVEX_DAISY_COLD_OPT=-O0` to step through them.
  Image 292 KB to 273 KB.
- `make daisy-debug` links again. The SRAM debug layout had been over its
  SRAM/DTCM budget since the sequencer transport grew; with the large state
  now constructed rather than shipped as `.data`, the transport and the SFZ
  bank spill into DTCM (`.sram_debug_dtcm_bss`, cleared before constructors)
  and the rest of `.bss` fits in D2. The SD/AXI placement rule follows the
  `FATFS` object that replaced `FatFSInterface`.
- **One shared current Track across the UI.** Play, Sample Manager, Voice and
  the Sample Browser each kept a private "current slot", so "which Track?" had
  four different answers at once. They now read one shared value
  (`ui/current_track.h`).
- **Loading an SFZ Instrument asks which Track to load into** instead of
  always using slot 0. The browser's Load on a `.sfz` opens a Track picker
  that reports when the chosen Track already holds an Instrument or a bound
  sample, so nothing is overwritten unseen. Combined with the shared Track,
  this is what makes an Instrument on Track 2 possible at all from the UI.
- **`WAVEX_DAISY_SFZ_BOOT_ENABLED` now defaults to 0.** It loaded an
  Instrument into slot 0 before audio started, so on any card holding the
  conventional file Track 1 came up owned by an Instrument and refused
  `Select` for the whole session. Set it to 1 to restore the old boot-time
  import.
- Every Track is displayed 1-based. Play's status strip, Play's `TRACK`
  parameter, the Voice header and the Sample Manager previously disagreed,
  showing a mix of 0- and 1-based numbering for the same Track.
- The Sample Manager's slot selector is labelled `Track -/+`, and Voice's
  `SLOT` parameter is `TRACK`, matching the vocabulary in
  `docs/features/track-and-patch-model.md`.

### Fixed

- SFZ import: a `sample=` path containing spaces and followed by more opcodes
  on the same line (`sample=saw mini.wav oscillator=on`, `sample=Ahh 2 -
  006c.wav key=f4`) took the whole rest of the line as the path and probed as
  "missing". The value now ends before the next `<space>identifier=` token or
  a `<header>`. Every wavetable and vocal pack on the bench card is this
  shape; `2saws.sfz` now imports (HIL test).
- The physical Back key acted as Select: no page distinguishes button ids, so
  its press was "activate" wherever presses are handled. `InputDispatcher` now
  consumes Back globally and pops the page, as it already did for Shift. Found
  by the HIL suite.
- A peer that rebooted early in a session wedged the inter-MCU link:
  `SequenceTracker` only treated a fresh, out-of-tolerance sequence number as
  a reboot after 100 frames of progress, so an ESP32 reflashed after ~20
  frames had every request dropped until its counter climbed back. The links
  are CRC'd point-to-point serial; a fresh number below tolerance is now
  always a resync.
- The frontend's Track-binding cache could go stale: the Daisy only reported a
  binding when asked. It now pushes `MSG_TRACK_BINDING` whenever a binding
  changes (select, unload, eviction, an import finishing) and the Browse tab
  warms the whole cache on entry.
- Evicting the oldest resident sample to make room for a load left any Track
  bound to it with a zone pointing at freed memory; eviction now drops those
  bindings the way `MSG_SAMPLE_UNLOAD` already did.

- The Daisy no longer receives a flood of ~700 phantom note-on/off per second
  when the ESP32-P4's USB cable is plugged in: DIN MIDI RX shares GPIO24 with
  the chip's USB-Serial/JTAG D- line, so UART2 was parsing USB traffic as
  MIDI. DIN MIDI input is disabled by default (`WAVEX_ESP_DIN_MIDI_ENABLED`)
  until it is re-pinned; USB MIDI is unaffected, and a storm detector logs a
  warning if it recurs.
- `scripts/serial_log.py` follows a board across a USB re-enumeration again
  (it sat on a dead descriptor after the Daisy moved from ACM1 to ACM2), and
  `make esp32-reset` recovers an ESP32 left in download mode by an aborted
  bridge session.
- The last large `obj = T{}` resets on the Daisy (the sequencer voice map, its
  publish scratch, and the SFZ mapper's output) rebuild in place; they were
  6-8 KB stack frames against the 64 KB DTCM stack. The console's bad-command
  reply bounds the echoed text so it cannot truncate.
- The Daisy SWD targets (`make daisy-debug`, `daisy-debug-load`,
  `daisy-debug-server`) now check for an ST-Link on USB by VID:PID before
  doing anything, and `daisy-debug-load` refuses immediately when no GDB
  server is listening instead of letting GDB time out and print a page of
  errors against a missing target.
- The Daisy QSPI link no longer mixes full newlib into a newlib-nano image.
  libDaisy's linker script names `libc.a`, `libm.a` and `libgcc.a` in an
  output section called `DISCARD` (not `/DISCARD/`), which makes ld open the
  full `libc.a` ahead of `-lc_nano`; full-newlib `malloc`, `findfp` and
  `exit`/`atexit` won over their nano versions (~3 KB flash, 1.3 KB SRAM). The
  build now links a generated copy of the vendor script without that block;
  the WaveX SRAM debug script omits it directly.
- **Select on a Track holding an Instrument now says so.**
  `SfzLoader::BindSample` refuses a bare-sample bind on a Track owned by an
  SFZ import; that refusal previously reached only the Daisy's log, so Select
  appeared to do nothing. The Sample Manager now states it in the detail pane
  before the press and in the status line on it.
- A broadcast Track-binding request (`track == 0xFF`) enqueued 16 replies into
  a 4-deep UART TX queue, dropping most of them as overflow. Replies are now
  drained a bounded number per main-loop iteration.

## [0.4.0] - 2026-09-02

### Documentation

- `features/track-and-patch-model.md` (new, **proposed - decisions pending**):
  the end-state paradigm for the UI/voice effort, requested directly. Renames
  *slot* → Track and the *Voice* page/entity → Patch (Voice stays the engine
  term for a polyphony channel); per-track MIDI receive (Omni / channel / Off)
  routed on the Daisy with a `NOTE_ADDR_TRACK` addressing bit so internal
  sources and MIDI input stay distinct; the Patch as `Instrument` +
  name/tags/trim/transpose, saved as `.wxi` with `.sfz` as an import format;
  one refcounted sample registry replacing today's two (makes two soundfonts
  at once ordinary and dissolves the single-residency limit); a track-aware
  voice-steal policy with a measure-first rule on the voice count; a page map;
  ordered stages. Track, Patch, Pattern and Song definitions confirmed the
  same day (§1/§3.5): tempo moves to the Song, swing stays per Pattern with a
  Song default, default pattern length becomes 32, and `pattern.hpp`'s inner
  `Track` struct is to become `TrackSteps` (`sequencer.md` §3 updated to
  match). Three 2026-09-02 bench findings recorded in `docs/backlog.md` as its
  stage 0: the Sample Manager cannot see an import's samples (registry split;
  Audition-vs-Load to confirm), SFZ import does not search subfolders, and
  Sample Edit can only edit the Browser's last load.

- `features/instrument-model.md` §12: a quick design for Voice/Preset bank
  management and on-device pad→sample mapping, requested directly (a Voice/
  Preset is already `Instrument`, not a new entity; a pad/key sample map is
  already the `Zone` model - the gap is entirely the on-device workflow to
  build one without hand-authoring an `.sfz` off-device). Corrected the doc's
  Status line and §6 in the same pass: only `INST_OP_SFZ_PROBE`/
  `_SFZ_LOAD`/`_SET_MOD_SLOT` were ever actually built: `BIND`/`SAVE`/`NEW`/
  `SET_ZONE`/etc. were a target design that was never implemented, which the
  doc previously did not distinguish from what shipped. Cross-referenced from
  `docs/backlog.md`'s "Voice / Preset does not exist as an entity" and
  `docs/roadmap.md`'s Phase 2.5 item 1.

### Fixed

- Voice page: SLOT (and every param past the first in a stage) had no
  discoverable way to reach it — the only path was the rotary encoder while
  not in "Edit" mode, with no touch or softkey equivalent, unlike the Play
  page's dedicated Param</Param> keys. Added `< Param`/`Param >` to the
  primary softkey bank (swapped with `< Stage`/`Stage >`, moved to the shifted
  bank alongside Save/Load/Init - stage navigation already has a touch
  equivalent via the tab bar, param navigation had none at all). Also fixed
  `sendParam()` forwarding the new SAMPLE/SLOT sentinel `wire_param` values as
  bogus `PARAM_*` ids when the shifted "Init" softkey resent every parameter -
  it now skips them the same way `stepParam()` already did.

- Sample Edit could only ever edit the Sample Browser's most recent Load
  (`track-and-patch-model.md` §8 stage 0, first of the 2026-09-02 bench
  findings): a sample that arrived any other way - an import, a second load, a
  reopened frontend - left the page with "no sample" and no way to change
  that. Added a **current sample**, shared UI state (`ui/current_sample.h`)
  set by the Browser's Load and by a new "Edit" softkey on the Sample Manager
  (shifted bank); Sample Edit now reads it and takes geometry from the
  backend's cached `SampleMetadata` rather than the Browser's listing, so any
  resident sample is editable regardless of how it got there. ESP32 build and
  full host suite (174 tests) verified green.

- SFZ import did not search subfolders for a sample (second of the 2026-09-02
  bench findings): `Sfz::detail::ResolvePath` is SFZ-spec-correct (`sample=`
  relative to the `.sfz`, `default_path=` prepended), but real-world packs are
  routinely rearranged - the `.sfz` moved next to, or above, its own
  `Samples/` folder - and nothing looked further than the one resolved path.
  `sfz_loader.cpp`'s `ProbeCurrent()` now falls back to a depth-limited (2
  levels), case-insensitive basename search of the `.sfz`'s own directory when
  the resolved path does not open, main-loop FatFs only; the hit directory is
  cached and tried first so a multi-sample instrument does not walk the tree
  once per sample. Daisy device build verified green; bench verification with
  a real rearranged sample pack still open.

- Sample Manager showed an empty "No samples in RAM" list while an SFZ import
  was actually resident (third of the 2026-09-02 bench findings): an import's
  samples live in the Daisy's own private registry (`sfz_loader.cpp`), never
  pushed as `MSG_SAMPLE_META`, so the page's row count stayed at 0 with no
  indication anything was loaded. `rebuildList()` now updates its status label
  on every call rather than only on a row-count change (which a
  permanently-zero count would never trigger), and distinguishes the two
  zero-row cases using `SampleMemStatusMessage::in_use_bytes` - the allocator
  both registries share - so RAM in use with nothing listed now says an import
  is resident instead of implying nothing is loaded. ESP32 build and full host
  suite (174 tests) verified green. Not a fix for the underlying split
  registry (`track-and-patch-model.md` §4, stage 3).

### Added

- Retired the bare-WAV note-on fallback's any-channel behaviour (roadmap Phase
  2.5 item 1): `MSG_SAMPLE_SELECT` now binds a sample to one of 16 instrument
  slots (`SampleSelectMessage{sample_id, slot}`, matching `MSG_NOTE_ON`'s
  channel), replacing the single engine-global "notes on any channel play
  whatever was most recently loaded" selection. A slot with nothing bound now
  drops the note rather than guessing. `SelectSample`/ `SelectedSample` are
  per-slot; `find_playable_sample()` looks up exactly what a slot is bound to,
  nothing else. Updated round-trip and dispatch tests; full host suites and
  both the Daisy device build and ESP32 build verified green. `OnNoteOn` still
  has two separate branches (SFZ-instrument vs. bare-WAV) — unifying them via
  a synthesised one-zone instrument is still open, along with the
  single-instrument-residency limit found while scoping this (recorded in
  `docs/backlog.md`).

### Changed

- Unified `OnNoteOn`'s two branches (roadmap Phase 2.5 item 1, the part left
  open by the fallback retirement below): a bare sample bound to a slot with
  `MSG_SAMPLE_SELECT` is now a one-zone Keyboard `Instrument` in `SfzLoader`'s
  bank (`SfzLoader::BindSample()`) and resolves through exactly the
  `InstrumentBank::ResolveNote()` path an `.sfz` import uses, so the note path
  has one branch and no hardcoded root note - it is the zone's `root_note`. To
  carry the old branch's behaviour across as zone/resolver state rather than
  special cases: `SampleRef` gained the sample record's resolved
  region/loop/fades/gain, which a zone inherits wherever it leaves its own
  field at 0 (`instrument-model.md` §2's rule, now implemented;
  `Zone::loop_mode` distinguishes an explicit `ZONE_LOOP_OFF` from
  `ZONE_LOOP_INHERIT`, and the SFZ mapper emits Off for `no_loop`);
  `ZONE_FLAG_LIVE_FILTER_ENV` makes a zone take filter/ADSR from
  `VoiceLiveParams` at trigger (`ResolveNoteOn()` takes an optional `live`
  pointer); and `Instrument::origin` (`None`/`SfzImport`/`Built`) says which
  sample-id registry a zone's ids index - the SFZ table or the engine's WAV
  registry, whose ids overlap - so `SfzLoader::ResolveNote()` picks the SFZ
  table or a bridging resolver the engine registers with
  `SetLoadedSampleResolver()`. This settles the `SampleResolver` question
  `instrument-model.md` §12.1 had deferred. `audio_engine.cpp`'s parallel
  `s_slot_sample_id[]` registry is gone (`SelectSample`/`SelectedSample`
  delegate to `BindSample`/`BoundSample`; `UnloadSample` calls
  `ForgetLoadedSample`). Two behaviour changes: note-offs on a bare-bound slot
  are now slot-scoped like an import's, and the SFZ-replacement bank reset is
  scoped to the slot being replaced, so bare bindings and mod slots on other
  slots survive an import (previously wiped). One refusal: binding a bare
  sample over a slot holding an SFZ import is rejected with a log line rather
  than silently shadowed - see `docs/backlog.md`'s residency entry. 5 new
  `instrument_test` cases + 1 `sfz_import_test`; full Daisy host suite (410)
  green; Daisy device build green. Bench 2026-09-02: notes play through the
  unified path.

- The Play page's parameter cycle gained a Slot control (0..15): notes now go
  out on the selected instrument slot instead of hardcoded channel 0. The
  Sample Manager page gained a Slot selector (Shift+Slot -/+) and its Select
  action now binds the focused sample to that slot rather than to "any
  channel". The Voice page's Sample tab gained SAMPLE (cycle resident samples)
  and SLOT controls, replacing the passive "mirror whatever the Sample Browser
  last loaded" behaviour — it now genuinely lets a voice choose which sample
  it plays and which slot that binding targets. Compile-verified (both
  firmware images build); not yet verified on hardware.

- Wired the modulation matrix's mod-slot protocol op end to end (roadmap Phase
  2.5 item 4, `param-locks-and-modulation.md` §9 stage 4):
  `Instrument::mod_slots[8]` (`instrument.hpp`) replaces the previous
  temporary engine-global slot array, written by a new `INST_OP_SET_MOD_SLOT`
  op riding the existing `MSG_INST_OP` (extends `InstOpMessage` with
  `mod_slot_index`/`mod_source`/`mod_dest`/`mod_depth`/`mod_curve`/
  `mod_flags`; `path` is unused for this op) via `SfzLoader::SetModSlot()`.
  `VoiceManager::TickModulation()` now takes a `ModSlotResolver` (function
  pointer + context, mirroring `instrument.hpp`'s `SampleResolver`) and looks
  up each voice's OWN instrument's slots via `Voice::slot` instead of applying
  one shared array to every voice — two voices from different instruments can
  now be modulated completely independently in the same tick. ESP32 send
  wrapper `inter_mcu_send_mod_slot()`; round-trip test
  (`message_types_test.cpp`) and dispatch test (`message_dispatch_test.cpp`);
  `inter-mcu-protocol.md` updated. `PARAM_MODULATION_MATRIX`'s (0x0A)
  temporary `OnControlChange` case is deleted now that real matrix slots exist
  (enum value stays reserved, per the design doc's own note). Read directly
  from the audio callback with no mailbox — a `ModSlot` is smaller than this
  architecture's atomic word, but every field a torn read could produce is
  still bounds-checked downstream (`ModSources::Get()`/
  `EvaluateModMatrix()`'s `default` cases), so the worst case is one
  self-correcting control tick, a different risk class from
  `VoiceLiveParams`/`ParaphonicParams` where a torn read could reach hardware
  CV or a sustained audible wrong state. 7 new tests (2 protocol, 2
  `Instrument` storage, 3 `VoiceManagerModulationTest`, including one proving
  two instrument slots are modulated independently — the actual behavior this
  change exists for). No UI sends this op yet, so it remains a no-op on
  hardware until something does; `SRC_MODWHEEL`/`SRC_AFTERTOUCH` still read 0
  (MIDI CC/aftertouch forwarding is a separate, still-open, gap). Daisy device
  build and ESP32 build both verified green.

- Added the second envelope, `Voice::env2` (roadmap Phase 2.5 item 4,
  `SRC_ENV_FILTER`): the same `Envelope` class as the amp envelope, triggered
  and released alongside it from
  `Trigger()`/`Release()`/`ReleaseSlot()`/`Choke()`. Unlike the amp envelope,
  it's a modulation source rather than audio, so it advances via the new
  `Envelope::AdvanceBlock(n)` once per control tick instead of `Process()`
  once per sample — the same result (pinned by matching `n` calls to
  `Process()` across every attack/decay/sustain/release boundary a block can
  land on) without doubling the amp envelope's per-sample cost for a value
  nothing reads between ticks. ADSR comes from new
  `VoiceTriggerParams::filter_env_*` fields, defaulted the same as the amp
  envelope rather than zone-derived — giving `Zone` its own filter- envelope
  ADSR is a wire-format chunk bump, still open. 10 host tests (6 for
  `AdvanceBlock` itself against a `Process()` reference, 4 extending
  `VoiceManagerTest`/`VoiceManagerModulationTest`, plus the choke/release
  pairing).

- Wired the modulation matrix and the two global LFOs into the audio callback
  (roadmap Phase 2.5 item 4): `Voice::SetBlockModulation()` and
  `VoiceManager::TickModulation()`, called once per callback from
  `audio_engine.cpp` — one callback is one 1kHz control tick by construction
  (`timebase.hpp`), so this ticks both LFOs and evaluates every sounding
  voice's destinations exactly once per block, never per sample. Pitch and
  cutoff are gated on the multiplier being away from identity, so an
  unmodulated voice pays neither the filter's `tan()` recompute nor an
  increment rewrite; gain and pan are unconditional (one multiply/add each,
  already the mixer's application point). A stolen voice resets its modulation
  to identity at `Trigger()` so it never renders a block with the previous
  note's sweep still applied. The mod-slot array is engine-global and
  currently empty — nothing writes it yet, so this is a no-op on hardware
  until the mod-slot protocol op (Phase 2.5 item 4, still open) lands. 9 host
  tests extending `VoiceManagerTest`.

- Added the modulation matrix, `audio/mod_matrix.hpp` (roadmap Phase 2.5 item
  4): eight instrument-scoped slots routing a source to cutoff, gain, pitch or
  pan with a depth and a linear/exponential/S curve, evaluated at control rate
  into block-rate multipliers. Slots on one destination sum. Gain floors at
  silence rather than inverting, cutoff is exponential in octaves so a depth
  means the same thing at 200 Hz and 2 kHz, and an empty matrix is an exact
  identity so an unmodulated voice is unchanged. 19 host tests.

- Added the two modulation primitives (roadmap Phase 2.5 item 4):
  `audio/param_slew.hpp`, a 32-entry control-tick ramp table used anywhere a
  parameter step would zipper, and `audio/lfo.hpp`, a control-rate LFO with
  sine/triangle/saw/square/sample-hold, a seeded and therefore repeatable S&H
  sequence, and the delayed-vibrato ramp that gates amplitude without freezing
  phase. 23 host tests. The slew engine applies through a caller-supplied sink
  rather than writing parameters itself, which is what enforces the design's
  requirement that ramped values and live CCs share one apply path.

- The Daisy now applies the per-track mixer in the voice render sum (roadmap
  Phase 2.5 item 2, stage 2b) and drives it from `MSG_MIX_OP`. Track gain and
  pan offset fold into each voice's existing gain/pan once per voice per
  block, outside the sample loop, so the cost is two multiplies and an add per
  voice per block and nothing per sample. A voice is scoped by its instrument
  slot, and an unbound mixer reproduces the previous output exactly.
  `MIX_OP_SET_MASTER` is accepted and stored but deliberately not applied yet
  — `PARAM_VOLUME` still owns master gain, and two controls writing one value
  with no defined winner is worse than waiting to reconcile them.

- Added the mixer protocol (roadmap Phase 2.5 item 2, stage 2): `MSG_MIX_OP`
  (0x78, E→D) carrying one idempotent control change, and `MSG_MIX_METERS`
  (0x79, D→E) carrying per-track peak. Wire encodings are documented per op
  and converted through `WaveX::Mix`, so the two ends cannot disagree about
  what a fader position means; pan reuses `PARAM_PAN`'s existing convention
  rather than inventing a second one. Adds `SET_MUTE_MASK` beyond the original
  design list, because expanding a solo into up to 16 separate mute messages
  walks the engine through intermediate states that are audible through the 5
  ms mute ramps. Round-trip tested; nothing drives it yet.

- Added the per-track mixer model, `firmware/shared/audio/track_mix.hpp`
  (roadmap Phase 2.5 item 2, stage 1): a 16-track gain/pan/mute table with
  click-free 5 ms soft-mute ramps, dB↔linear conversion, solo-set→mute-set
  expansion, and the peak↔meter-byte mapping. Shared by both MCUs so the fader
  the frontend draws and the gain the engine applies cannot disagree; solo is
  expanded to mutes on the frontend by design, so a dropped link cannot leave
  a hidden solo stranded on the backend. 22 host tests. Not yet wired into the
  audio callback or the wire — that lands with the 0x78/0x79 protocol.

- Added the **loop splice view** to the sample edit page (roadmap 1.5.6 item
  1): the audio before `loop_end` on the left and from `loop_start` on the
  right, butted at a centre seam, so a loop can be aligned by eye — the only
  way to see a discontinuity that exists between two distant points. It
  appears when a loop marker is focused with Loop on, and both halves always
  span the same number of frames, so they stay comparable even near the start
  or end of a file. Built from two ordinary `WaveformView`s, so stacked L/R
  traces apply to each half and a seam can be judged per channel.

- The sample edit page's four marker handles (S, E, LS, LE) are now
  **touch-draggable** (roadmap 1.5.2 item 2), not encoder-only. Each is
  bounded by its neighbours so it stops against them instead of pushing them
  along, the encoder focus follows the handle you drag, and edits are
  coalesced to ~12 Hz during a drag rather than one per LVGL press event. The
  frontend now also enforces the backend's 256-frame loop minimum: shorter
  loops were never rejected, they silently cleared `loop_enabled`, so a tight
  loop could be drawn as ON and then turn itself off a round trip later.

- Added [`docs/spi-notes.md`](docs/spi-notes.md): what libDaisy 8.1 actually
  supports for SPI slave/DMA, a minimal fixed-frame bring-up recipe, and a
  source-level diagnosis of why the dormant inter-MCU SPI link was unstable
  (transaction ownership, a lossy ATTN handshake, recovery that does not reset
  the peripheral, and an SPI IRQ at priority 0 that can preempt audio). Also
  records that libDaisy funnels SPI1–SPI5 DMA through one shared stream pair,
  which couples any future link to Phase 3's Stage B CV DAC bus. Conclusion is
  unchanged: UART remains the transport of record.

- The sample browser's detail panel now shows a **waveform preview** of the
  loaded sample (roadmap 1.5.3), with a "Load to preview" hint when the
  highlighted row is something else. `MSG_ENVELOPE_REQ` is served from sample
  RAM on the Daisy, so only a loaded sample has an envelope to fetch — which
  is also why this costs nothing while scrolling, the concern that had kept
  the item open. It shares the envelope cache with the edit page, so
  revisiting a sample redraws without a round trip.
- Added `EnvelopeFetcher` (`components/envelope_fetcher.{h,cpp}`): the
  envelope request/assemble/commit/timeout state machine, extracted from the
  sample edit page so the browser could share it rather than repeat its
  cross-task release/acquire handling. Host-tested with 13 tests — coverage
  that logic never had — including the case it was shaped by, where a run
  abandoned without releasing the cache's arming blocked every subsequent
  waveform in the process until reboot.

- Added `firmware/esp32/tests/widget/`, a host test target that renders LVGL
  widgets with the **real vendored LVGL** and asserts on the resulting pixels.
  LVGL's software renderer draws into a plain memory buffer, so a widget's
  actual output is checkable without a panel — correcting a previously
  recorded belief that UI widgets could not be host-tested.
  `waveform_view_test.cpp` covers the stacked L/R traces, including the
  channel-swap case that was the only real correctness risk there; the suite
  was verified by mutation to fail against a deliberately swapped
  de-interleave. Adds ~12 s to `make test-esp32`. See `docs/testing_guide.md`
  § *Testing LVGL widgets by pixel*.

- The sample edit page's waveform now draws **two stacked traces for stereo**
  — L above R, each labelled on the panel, each with its own grid zero line
  and separated by a divider — with mono files using the full height (roadmap
  1.5.7 item 1). A loop seam can now be judged per channel, which a combined
  trace could not show: a loop tuned to look clean on L can click audibly on
  R. This needed no protocol change; the wire, the envelope cache and the
  Daisy's channel resolution already carried both channels, and `WaveformView`
  was collapsing them to the widest excursion of either on arrival.

### Fixed

- Fixed inverted encoder direction on the voice page: while editing a
  parameter, turning the encoder counter-clockwise *increased* the value. The
  cause was a disagreement between the two input producers rather than the
  page itself — `ui_task.cpp` posted the rotary encoder's raw **signed** count
  as `InputEvent::delta` while posting the pot's as a **magnitude**, so the
  same `-delta` negation was correct for one control and inverting for the
  other. The sample edit page shipped with this and patched it locally; the
  voice page never was.

### Changed

- **The analog CV path is deferred and now compiled out by default.** WaveX's
  filter and VCA are digital — a per-voice state-variable filter and gain —
  but the earlier paraphonic analog plan (one MCP4728 quad-DAC feeding an
  external SSI2164 across the stereo mix) was still compiled in
  unconditionally, with no enable flag at all. Every 1 kHz control tick was
  computing a paraphonic envelope and two `expf()` calls inside the audio
  callback for hardware that is not fitted, and the main loop was flushing I2C
  to a DAC that never answers. `WAVEX_ANALOG_CV_ENABLED` now defaults to 0 and
  guards both. Nothing is deleted: the CV router, both backends and the
  calibration page remain, and `make daisy-stageb` sets the flag so the
  enabled path keeps building in CI. The Phase 1 and 2.5 gates no longer
  require analog bench work that no build could have passed, and Phase 3 is
  marked deferred.

- The Daisy now runs at **480 MHz** instead of 400 MHz — `main()` calls
  `hw.Init(true)` to select `System::Config::Boost()`, the STM32H750's rated
  maximum. The project had been on libDaisy's 400 MHz default by omission
  rather than by choice. `Boost()` differs from `Defaults()` only in CPU
  frequency (both already enable D/I-cache), and SDRAM/FMC and the audio SAI
  are clocked from PLL2/PLL3, so neither sample-memory timing nor the 48 kHz
  rate is affected. **Unproven on hardware**: a 20% core clock change moves
  every real-time margin, so it is listed in `docs/roadmap.md` § Outstanding
  hardware verification with a soak and a DWT re-measurement.

- `InputEvent::delta` is now a magnitude from both input producers, with
  direction carried solely by the event type, and `InputEvent::steps()` is the
  single supported way to read it — size from `delta`, sign from the type.
  Clockwise increases, always, on every page (roadmap 1.5.2 item 5). The
  helper takes the magnitude defensively, so a producer regression can no
  longer reverse a page, and host tests pin the contract including the
  signed-delta case that caused both defects.

## [0.3.0] - 2026-09-01

### Added

- Added debug and release build profiles on both MCUs, with
  `WAVEX_BUILD_DEBUG` as the master switch ([Build
  profiles](README.md#build-profiles)). `make daisy-release` / `make
  esp32-release` build with it off, dropping the console command surface —
  runtime log-level control on both boards, plus screenshots on the ESP32 —
  from the image. `make release` builds both and runs `make
  check-release-clean`, which fails if any console token string survives into
  a release image. The Daisy's `WAVEX-LOG` handling previously had no compile
  guard at all and shipped in every build; `WAVEX-ENTER-DFU` deliberately
  still does, being the only reflash path needing no BOOT+RESET.
- Added `-Wundef` to the Daisy's first-party warning flags. A `#if` on an
  undefined macro evaluates to 0 silently, so a feature guard whose flag was
  renamed or never included compiles the feature out with no diagnostic and no
  build failure — a defect this project shipped for exactly one commit. Not
  enabled on the ESP32, where `#if CONFIG_FOO` on an unset Kconfig bool is the
  idiomatic spelling and the flag produces thousands of warnings.
- Added SFZ v1 import on the Daisy: an optional boot instrument at
  `0:/wavex/sfz/default/default.sfz` maps up to 32 key/velocity zones onto the
  existing instrument model, deduplicates and loads resident PCM16 WAVs, and
  supports tuning, gain/pan, regions/loops, cutoff, amp envelopes, choke
  groups, and one-shot note behavior. Imports are all-or-nothing with a 4 MiB
  per-sample cap and 8 MiB RAM reserve; unsupported SFZ opcodes are skipped.
- Enabled `.sfz` files in the sample browser. SFZ selection disables Audition,
  preflights referenced WAVs and resident-memory requirements in the info
  pane, blocks invalid/oversized loads with explicit warnings, and shows
  separate total-instrument and current-WAV progress bars during cooperative
  runtime load.

## [0.2.1] - 2026-08-31

### Changed

- Added the WaveX architectural constitution and made its decision filter a
  required gate in the Daisy and ESP32-P4 review skills; mapped every open
  firmware-audit remediation to a roadmap phase and completion test.

## [0.2.0] - 2026-08-31

### Fixed — Daisy resident-sample safety and long-playback correctness

- Rejected malformed, empty, truncated, partial-frame, and over-capacity WAV
  payloads before sample eviction/allocation; resident metadata now comes from
  the Daisy-parsed WAV geometry rather than optional ESP32 hints, including
  sample rates above 65,535 Hz.
- Prevented near-4 GiB allocation sizes from wrapping the SDRAM extent count
  to zero and returning an unreserved pointer, and bounded unterminated
  `MSG_SAMPLE_LOAD` paths at the Daisy dispatch boundary.
- Replaced RAM-voice float playback position with an exact frame plus fixed
  fractional phase so long mono samples continue beyond binary32's 2^24-frame
  adjacent-integer limit.
- Kept proportional region-fade clamping correct for minute-long samples by
  widening its intermediate arithmetic.
- Preserved note-off events when the main-loop-to-audio queue is saturated by
  coalescing overflow releases per MIDI note, preventing stuck voices without
  converting dropped triggers into false releases.
- Published live voice, paraphonic envelope, CV-test, calibration, and DAC
  state as complete block-boundary snapshots instead of allowing the audio
  callback and main loop to observe partially updated multi-field values.
- Aligned resident loading with the PCM16 mono/stereo voice-renderer contract:
  the ESP32 browser now rejects known PCM24 loads with an Audition hint, and
  the Daisy validates the parsed WAV format authoritatively.

### Added — runtime log-level control on both consoles, and a configurator

- **Daisy**: `WAVEX-LOG <MODULE|*> <LEVEL>` (or `WAVEX-LOG ?` to list) on the
  CDC port adjusts the runtime level table live. Same discipline as the DFU
  trigger: the USB ISR only captures bytes; parsing and the reply happen on
  the main loop through the log ring.
- **ESP32**: the same grammar on the console UART (same listener as the
  screenshot token). Module names also mirror into their `WAVEX-<MODULE>` IDF
  tag — on the ESP32 both the module byte and IDF's per-tag level gate output
  — and unmatched names apply as verbatim IDF tags via `esp_log_level_set`,
  which makes the 400+ plain `ESP_LOGx` call sites (`UI_NAVIGATOR`,
  `packet_router`, ...) individually tunable too.
- **sdkconfig**: `CONFIG_LOG_MAXIMUM_LEVEL` raised to VERBOSE with the default
  level still INFO, so DEBUG/VERBOSE call sites exist in the binary and can be
  enabled per tag at runtime. Previously `MAXIMUM_EQUALS_DEFAULT=y` compiled
  them out — detail could never be turned on without a rebuild.
- **`scripts/wavex_log.py`**: the configurator. `--list` prints the module
  table (parsed from `logging_config.h`, the single source of truth);
  `wavex_log.py <board> <MODULE|tag|*|?> [LEVEL]` sends the command over the
  right serial port (without claiming it, so it coexists with `serial_log.py`)
  and tails `logs/<board>.log` for the confirmation.
- `docs/logging.md` documents the model, the commands, and level-choice
  guidance; remaining migrations (UART_LOGx fold-in, leveling the legacy Daisy
  call sites) are recorded in `docs/backlog.md`.

### Added — leveled, per-module debug logging core (`logging_config.h` rework)

- `WAVEX_LOGE/W/I/D/T(MODULE, ...)` replace the flat per-component on/off
  booleans. Two gates per call: a compile-time ceiling
  (`WAVEX_LOG_CEILING_<MODULE>`, default TRACE — calls above it constant-fold
  away for hot paths) and a runtime per-module level (`WaveX::Log::SetLevel`),
  so one subsystem can be deep-dived without a reflash and without dragging
  every other subsystem's chatter along. The module list is a single X-macro
  table; levels are numerically `esp_log_level_t`, and ESP32 emission routes
  through `ESP_LOG` (IDF per-tag control stacks on top). Daisy emission still
  goes through the non-blocking log ring with its main-loop-only contract.
- `WaveX::Log::ApplyLevelCommand` parses the shared console grammar `WAVEX-LOG
  <MODULE|*> <OFF|ERROR|WARN|INFO|DEBUG|TRACE|0-5>` used by both boards'
  control channels (wired up in subsequent stages), host-tested in
  `firmware/shared/tests/config/`.
- Legacy `WAVEX_LOG_DAISY(component, ...)` call sites keep working as INFO via
  an alias until each site is given a real level. Removed the unused macro
  families (`WAVEX_LOG_ESP_*`, `WAVEX_IF_LOGGING`, convenience wrappers) and
  the dead per-component booleans.

### Changed — per-request browse tracing on the Daisy is DEBUG level now

- The `BROWSE_REQ`/"Directory listing" trace lines in `daisy_filesystem.cpp`
  printed on every file-browser page fetch; they are now `WAVEX_LOGD(STORAGE,
  ...)` — silent at the default INFO level, one `WAVEX-LOG STORAGE DEBUG` away
  when needed. Listing failures remain errors.

### Fixed — file browser no longer flashes "Error loading files" on every navigation

- `update_file_browser_ui()` labeled the gap before a fresh directory's first
  browse page arrives as an error row. It now shows the pagination spinner row
  for that state, and the row's label reads "Loading..." (it previously said
  "Loading more...", which was wrong for a first page). Found by the
  2026-08-30 comment audit: the branch's own comment admitted the mislabel.

### Fixed — SPI link config: Daisy `PIN_SPI_MOSI` aliased to the MISO pin

- `link_config.h` defined the non-ESP fallback `PIN_SPI_MOSI` as
  `WAVEX_DAISY_SPI_MISO`; corrected to `WAVEX_DAISY_SPI_MOSI` (D10). Also
  removed `SPI_POOL_SIZE`, which expanded to a macro defined nowhere in the
  tree. Both were latent — `WAVEX_SPI_LINK_ENABLED` is 0 — but would have
  bitten a future SPI-link revival. The remaining SPI2/PCNT1 GPIO collision
  stays in `docs/backlog.md` pending the P4 pin re-verification.

### Added — host tests can run under AddressSanitizer/UBSan

- `make test-asan` builds and runs all three host test suites with
  `-fsanitize=address,undefined` into separate `build-asan/` directories, and
  CI runs it as its own step. Individual suites take
  `-DWAVEX_TEST_SANITIZE=address` (or `=thread`). `-fno-sanitize-recover=all`
  is set so a UBSan diagnostic fails the test rather than printing and
  continuing. Rationale: an out-of-bounds read returns a plausible value, so
  the existing suite executed two of the August 2026 audit defects on every
  run without observing them — the release-tail overread in
  `VoiceManager::Render` is reported by ASan under the *existing*
  `voice_manager_test`, with no new test body. See
  `docs/testing-remediation.md`.

### Added — the ESP32 firmware builds its first-party components with `-Wconversion`

- ESP-IDF already applies `-Wall -Wextra` everywhere, so the delta on the
  `main`, `ui` and `shared` components is `-Wconversion` plus re-enabling the
  `-Wunused-parameter`/`-Wsign-compare` warnings IDF suppresses globally.
  LVGL's interface headers are re-declared `SYSTEM` in the `ui` and `main`
  components (inline helpers in `lv_draw_buf.h` fired in every TU that sees
  lvgl.h). `shared` was already clean; nearly all first-party warnings were in
  `ui`, plus two in `main`'s `esp_uart_link.cpp`. The count is now zero.
- Two finds with substance: the sample-load request's `sample_rate` is a
  `uint16_t` hint, so a >65535 Hz rate silently wrapped (96 kHz → 30464) — it
  now degrades to 0 = unknown, which Daisy treats as "re-read from the file";
  and the UART TX wake marker was `0x7F` cast into `uart_event_type_t`, a
  value outside the enum's range where the cast's result is formally
  unspecified — it is now `UART_EVENT_MAX`, a real enumerator the driver never
  posts. ~60 warnings were one root cause — `Softkey::why` added without a
  default member initializer — fixed with one `{}`.

### Added — the Daisy firmware image builds with `-Wall -Wextra -Wconversion`

- The Daisy firmware target previously compiled with **no warning flags at
  all**. It now builds with the same set as the host tests, scoped to
  first-party code: `daisy`, `DaisySP`, the STM32 HAL and the CMSIS-DSP object
  library are marked `SYSTEM` so their headers are consumed via `-isystem`
  (none of them build clean under `-Wconversion`). Warnings, not `-Werror`,
  for the same reason as the host suites. First-party warning count is zero in
  both the Stage A and Stage B flag-set builds.
- The sweep's findings: `CvCalFile`'s `packed` attribute had **always been
  ignored** by GCC (non-POD field), so it was deleted and the actual on-disk
  layout — which never changed — is now pinned by `static_assert`s;
  `s_output_sink` is constructed but driven by nothing, meaning the
  `WAVEX_VOICE_OUTPUT_BACKEND` flag currently selects which sink *compiles*,
  not which one runs (recorded in `docs/backlog.md`); two `size_t` narrowings
  in the browse-response path were provably in range; dead statics (`s_fs`,
  `s_sample_hdr`, `s_last_io_log`) and the unused `LinearResampleFrames`
  wrapper are gone.

### Added — host tests build with `-Wall -Wextra -Wconversion`

- All three test suites now compile first-party code with warnings enabled,
  placed after GoogleTest is configured so the vendored library (which does
  not build clean under `-Wconversion`) is unaffected. Warnings, not
  `-Werror`. First-party warning count is zero, which is what makes a new one
  worth reading. Note the limitation: `1d16237`'s `size_t` → `uint16_t`
  narrowing, which motivated the flag, is in `inter_mcu.cpp` — a translation
  unit the test build excludes — so this covers shared and test-compiled code
  only.

### Removed — the dead `metrics` message counter

- `firmware/daisy/src/metrics/` and its five host tests are gone. The module
  held one `volatile uint32_t g_message_count` plus a getter and a non-atomic
  incrementer, and **nothing called any of it**: `main.cpp` included the
  header without referencing the namespace, and the only caller was its own
  test file. Deleted rather than made atomic, since a counter nothing
  increments cannot race — same treatment as the dead `Utils::CircularBuffer`
  and `ui_sample_detail` page. If a real message counter is wanted later it
  should be `std::atomic<uint32_t>` with `fetch_add`, landed together with a
  caller.

### Fixed — protocol packet helpers mishandled undersized and empty inputs

- `ProtocolHandler::CalculatePacketCrc` and `ValidatePacketCrc` had the same
  `size_t` underflow that was fixed in `ValidateWaveXPacket` in August 2026
  but not in these two siblings: a `packet_size` below the minimum wrapped
  `packet_size - 2` to ~`SIZE_MAX`, running the CRC pass off the end of the
  buffer. Both now reject null buffers and undersized frames.
- `CreateWaveXPacket` called `memcpy(dst, nullptr, 0)` for the legitimate
  empty-payload case (heartbeats, ACKs). `memcpy` declares both pointers
  non-null, so this was undefined behaviour that a compiler may use to elide
  later null checks. Found by UBSan on the first `make test-asan` run.

### Changed — pre-commit hooks are devcontainer-only, host commits blocked

- `pre-commit` now lives in the devcontainer image (with a
  `WAVEX_DEVCONTAINER=1` marker), and hooks are wired through the tracked
  `.githooks/pre-commit` wrapper via `core.hooksPath` (set automatically by
  `./devcontainer.sh` and the VS Code `postCreateCommand`; `pre-commit
  install` must no longer be run). Commits from the host are blocked with
  instructions to commit from a container shell — `WAVEX_ALLOW_HOST_COMMIT=1`
  is the no-checks emergency escape hatch. `./devcontainer.sh` also sources
  the ESP-IDF env, mounts `~/.gitconfig` read-only for commit identity, and
  persists pre-commit's hook environments in a named volume. Rationale: hook
  builds/tests assume the container toolchain, and host-side hook runs left
  stale-pathed build caches that then broke container builds.

### Fixed — file browser built `//name` paths at root

- The browse-response parser stripped the leading slash from entry names,
  which made its root special case dead code, so every root-level entry's path
  was built as `//name`. Harmless in practice (playback is index-based) but
  wrong; root entries now join as `/name`. The parser's `static` path-trimming
  scratch buffer is also now a local — it runs on the UART RX task and the
  static made it non-reentrant.

### Fixed — `ListDir` swallowed mid-directory read errors

- A mid-listing `f_readdir` error was indistinguishable from end-of-directory:
  `ListDir` returned `true` with a silently truncated listing presented as
  complete. It now fails the listing (`false`, zeroed outputs).
  `entries_written` is also zeroed on every failure path (it was previously
  left untouched), and a filesystem-returned `".."` is now always dropped —
  non-root listings insert their own, and root has no parent (unreachable on
  real FAT, but the contract no longer depends on that). The 256-entry listing
  cap is unchanged: serving more requires the paging redesign recorded in
  `docs/backlog.md`.

### Fixed — `SampleMemMgr::ptr()` "succeeded" on released handles

- `ptr()` had no guard for the `len == 0` released-handle sentinel, so a
  zeroed handle routed to small-pool class 0 / page 0 / slot 0 and returned a
  live pointer instead of failing. It now rejects released handles, so callers
  no longer have to remember to gate on `h.len` themselves.

### Fixed — sample-play-request path could be read past the frame

- `HandleSamplePlayRequestMessage` forwarded the payload as a `const char*`
  with no guarantee of a NUL within `payload_size`, so a malformed frame's
  path was `strlen()`ed past the frame into adjacent memory. Now bounded with
  `strnlen` and copied into a terminated 95-char buffer — the same hardening
  the browse handler directly above it already had.

### Fixed — `ValidateWaveXPacket` size-underflow guard

- A 0- or 1-byte buffer made `buffer_size - 2` underflow `size_t`, turning the
  CRC pass into a ~`SIZE_MAX`-byte scan with out-of-bounds reads. Latent (all
  callers passed ≥ 4 bytes), now rejected up front: anything smaller than the
  4-byte header + 2-byte CRC minimum frame, or a null buffer, fails
  validation.

### Fixed — loop windows dropped their final frame

- `VoiceManager::Render()`'s wrap check fired at `loop_end - 1`, before the
  current frame was read, so the last frame of every loop window was never
  rendered: a 6-frame loop played a 5-sample cycle, truncating loop content
  and sharpening loop pitch by one frame per pass. The wrap now happens at
  `loop_end`, subtracts the loop length (preserving fractional phase, so loop
  pitch is exact rather than re-quantized every pass, with a snap fallback for
  phases far outside the window), and the window's final frame interpolates
  circularly toward `loop_start` instead of reading the frame after the
  window. `voice_manager_test.cpp` now asserts the exact full-period cycle.

### Removed — dead `ui_sample_detail` page

- `UISampleDetail`/`createSampleDetailPage()` had no callers anywhere in the
  frontend — `ui_main_menu.cpp` included the header but never referenced it.
  It also fabricated fixed placeholder strings ("Sample Rate: 44.1 kHz",
  "Duration: 2:34", ...) regardless of the actual sample, the exact
  anti-pattern the Diagnostics page's own comments warn against elsewhere.
  Deleted rather than fixed, since nothing could reach it to show the fake
  data in the first place.

### Fixed — debug screenshot capture handoff used `volatile` instead of `std::atomic`

- `wavex_screenshot_poll()` (UI task) fills `s_pixels`/`s_w`/`s_h`/`s_stride`
  and only then publishes `State::Captured`; the listener task reads the state
  and consumes those buffer fields. This is exactly the producer/consumer
  publication pattern `docs/esp32p4_coding_guide.md` §9 documents — fill the
  buffer, then a release-store a reader acquire-loads — but the flag was
  `volatile`, which gives neither the ordering nor the cross-core visibility
  that handoff needs. Debug-only feature (`WAVEX_ESP_SCREENSHOT_DEBUG`), so no
  production impact.

### Fixed — diagnostics page update flag used `volatile` instead of `std::atomic`

- `UIDiagnosticsPage::ui_update_pending` is set by `collectDiagnosticsData()`
  (the `esp_timer` Timer Service task, not the UI task) and read/cleared by
  `applyUiUpdates()` (the UI task's `lv_timer`) — the same cross-task publish
  pattern this codebase already handles correctly elsewhere with `std::atomic`
  (`ui_sample_edit_page.h`, `file_browser.h`). This one was still `volatile`.
  Worst case was a stale read delaying a diagnostics-tab refresh by one 500 ms
  sampling cycle, self-correcting on the next tick — low severity, but the
  same anti-pattern `docs/esp32p4_coding_guide.md` §9 calls out.

### Fixed — file browser pagination flag raced across tasks

- `wavex_file_browser_t::pagination_in_progress` is written from the UART RX
  task (`browse_resp_callback` and its siblings) and read from the UI task
  (the loading-row spinner and the empty-directory check) as a plain `bool`,
  with no ordering guarantee between the two cores — unlike every other
  cross-task field on the same struct, which already goes through a
  release/acquire pair (`ui_update_pending`, `selection_update_pending`). This
  one was missed. Worst case: the spinner lingers after pagination finished or
  never shows at all. Now goes through the same
  `browser_{set,clear,}_pagination_in_progress()` helper pattern.

### Fixed — inter-MCU link layer used `volatile` for cross-task state

- `inter_mcu.cpp`'s `s_suspended`/`s_initialized` gate every public entry
  point (called from whichever task owns the caller) and are written from
  `init()`/`deinit()`/`suspend()` on a different task; `esp_uart_link.cpp`'s
  `s_uart_running` and its task handle have the same shape. All were
  `volatile`, which `docs/esp32p4_coding_guide.md` §9 flags as giving no
  cross-core ordering or visibility guarantee. Now `std::atomic`.
- `esp_uart_link.cpp`'s and `esp_spi_link.cpp`'s TX queue head/tail/count
  counters were also `volatile`, but every access already goes through
  `s_uart_mutex`/`s_spi_mutex` — the mutex is the real synchronization, and
  `volatile` on top of it was a second, misleading claim. Changed to plain
  `int`. `esp_spi_link.cpp`'s one read that skipped the mutex (the "did a
  message arrive while we were waiting" check in the SPI slave task) now takes
  it like every other access. `esp_spi_link.cpp` is compiled out today
  (`WAVEX_SPI_LINK_ENABLED=0`); verified by temporarily building with it
  enabled in the devcontainer.

### Fixed — ESP32 task shutdown handshakes used `volatile` instead of `std::atomic`

- `pcnt_task.cpp`, `ui_task.cpp`/`.h`, `midi_task.cpp`, `usb_midi_task.cpp`
  and `tca8418_keypad.cpp` each stop their task by clearing a `running` flag
  and polling the task handle to `NULL` from a different task (sometimes a
  different core). All were `volatile bool`/plain `TaskHandle_t`, which
  `docs/esp32p4_coding_guide.md` §9 explicitly calls out: `volatile` gives no
  cross-core visibility or ordering guarantee, only that the compiler won't
  elide the access. Every one is now `std::atomic`, matching the pattern
  already used correctly elsewhere in this codebase (`esp_uart_link.cpp`'s
  `s_tx_wake_pending`, `midi_task.cpp`'s `s_input_channel`).
- `usb_midi_task.cpp` had a real race, not just a missing-guarantee risk:
  `tud_midi_rx_cb()` (running on the TinyUSB device task) checked
  `s_usb_midi_task_handle` and called `xTaskNotifyGive()` on it, while
  `usb_midi_task()` clears that handle and self-deletes right beforehand. The
  callback now takes a single atomic snapshot before the null check and
  notify, closing the check-then-use window.

### Added — Daisy heap and uptime on the Diagnostics Daisy tab

- `DiagPushMessage` (`MSG_DIAG_PUSH`) gains `heap_total` and `heap_free`, the
  backend's **system** heap — a different allocator from the SDRAM sample
  pools reported beside it, with a different failure mode. The Daisy fills
  them from the main loop, never the audio callback.
- Both fields are appended **after** `interval_ms`, so every pre-existing
  field keeps its offset. A backend still running the old 94-byte layout
  parses against the new 102-byte one with the two new fields reading zero —
  which is also the "not reported" sentinel the UI renders as unknown.
  `PROTOCOL_VERSION` is therefore unchanged, and the packet stays in the
  128-byte size class.
- The two Diagnostics cards that read `-` / "not on the wire yet" are live.
  Uptime turned out to need no protocol change at all: `HeartbeatMessage` has
  always carried it and the frontend has always stored it, so the card renders
  it from the heartbeat the same tab already reads for engine CPU — one copy
  of the number, and it survives the diagnostics subscription closing.
- Free heap is **headroom** (the gap between the allocator's break and the top
  of the heap region), not the allocator's true free total:
  `--specs=nano.specs` makes `mallinfo()` unlinkable, since referencing it
  pulls full newlib's `mallocr.o` in beside `nano-mallocr.o` and the link
  fails on a duplicate `_malloc_r`. This under-reports free rather than
  over-reporting it.

### Fixed — two `ControlParameter` ids had duplicate values

- `PARAM_LFO_RATE` was `0x08`, the same value as `PARAM_PAN`, and
  `PARAM_LFO_DEPTH` was `0x09`, the same as `PARAM_PITCH` — in one flat enum
  used as a wire id space. Never a live mis-route, because nothing sends or
  handles the LFO ids, but one wiring-up away from being one.
- The LFO ids move to `0x16`/`0x17`, clear of the `0x0B`–`0x15` block reserved
  by `docs/features/param-locks-and-modulation.md` §1. `PARAM_PAN` and
  `PARAM_PITCH` keep their values, so nothing on the wire changed. A
  round-trip test now asserts the whole enum is collision-free.

### Added — Settings tab group (UI IA stage 6)

- `Settings` is now a tab group in the shared tab chrome
  (`tabGroupCreate`/`UITabHostPage`), with tabs **Display, Storage, MIDI,
  System, Calibrate**. **CV Calibration** moves into it as the `Calibrate`
  tab, so it is one tap from the main menu instead of two.
- **Display ▸ Brightness** is real: it drives the panel's I2C backlight
  through `bsp_display_brightness_set()`. `display_manager` now sets 100% at
  start-up, because the BSP inits the brightness path but never sets a level
  and offers no getter — without that the row would open showing a number that
  was not the truth.
- **MIDI ▸ Receive channel** is real: `Omni` or 1–16, applied in
  `midi_forward_event()` so it covers the DIN and USB readers alike. Note On
  only — a Note Off is always forwarded, or moving the filter between press
  and release would strand a sounding voice.
- **System** replaces the `System Info` entry that logged and returned:
  firmware version, build stamp, ESP-IDF version, silicon revision and core
  count, last reset reason, and live uptime / internal heap / heap low-water /
  PSRAM on a 1 Hz timer.

### Changed — settings entries either work or say they do not

- Every remaining Settings control used to log its new value and return. Each
  is now either implemented (above) or drawn dimmed with a plain statement in
  the value column of what it does not do. Marked, not implemented: Display
  (Screen blanking, Rotation, Save on power-off), Storage (Format SD card,
  Sample folder), MIDI (Velocity curve, Clock source, MIDI out, CC mapping,
  Save on power-off), System (Save settings, Factory reset).
- **No setting persists across a reboot**, and the pages say so. The frontend
  has no NVS code at all today; adding a store is its own decision, not a side
  effect of this page.
- `Setting` rows carry a kind (`Value`, `Info`, `Unimplemented`). The encoder
  skips anything it cannot change, and `Edit` is rendered disabled with a
  reason on read-only tabs.
- The settings page was laid out for a 480x320 screen with a fixed 460x250
  list, which clipped its own contents past six rows — CV Calibration has
  eleven. It now fills the content area, scrolls, and keeps the selection in
  view.
- Settings rows render from shared `lv_style_t` after
  `lv_obj_remove_style_all()`, per `docs/backlog.md`: page entry is what this
  UI pays for. A selection change restyles two rows instead of rebuilding the
  list.

### Removed — Display ▸ Contrast, and two unreachable menu builders

- `Contrast` is deleted rather than marked: the panel is MIPI-DSI driven by an
  HX8394 with no contrast control, so the row could never have done anything.
- `createSampleMenu()` and `createSystemMenu()` (`ui_navigation_integration`)
  were unreachable — nothing had called them since the tab groups landed.

### Changed — Diagnostics split into ESP32 and Daisy tabs

- Diagnostics now has six tabs — **ESP32, Daisy, Audio, Link, Storage, MIDI**
  — replacing the single `System` tab that mixed both machines across eight
  cards (`docs/ui-information-architecture.md` §5).
- **ESP32 tab**: CPU0 and CPU1 are separate tiles, each with its own sparkline
  and gauge. They previously shared one tile whose single sparkline tracked
  whichever core was busier, which is exactly the presentation that hides an
  imbalance between them. Heap, PSRAM, LVGL pool, tasks, uptime and
  min-free-heap are unchanged.
- **Daisy tab**: engine CPU with its trend, the small/large sample-RAM pools,
  largest contiguous free block with the failed-alloc count, and a table of
  resident samples.
- **Sample Memory page removed.** `ui_sample_memory_page.{h,cpp}` is deleted
  and the Diagnostics `Samples` softkey with it; that content is the Daisy tab
  now. It was never reachable from the main menu, only from that softkey.

### Fixed — Diagnostics Link tab showed a CPU percentage under a `FRAMES/s` heading

- When Daisy CPU moved to the System tab, the Link tab's second card was
  retitled `FRAMES/s` but its refresh kept writing
  `heartbeat.cpu_avg_percent`. It now shows the packet rate over a 1 s window
  of the frontend's own counter.

### Fixed — Diagnostics sparklines were drawn over the card's context line

- The sparkline sat at y=118 and the sub-text at y=112, so the context line
  ("min/max", "core0/core1") was hidden behind the chart on every card that
  had one. The chart now starts at y=140, below the text and above the gauge.

### Changed — Diagnostics builds tab content on first show

- Only the visible tab's cards are built at page entry; the other five are
  built the first time they are shown and then kept, so a sparkline's 30 s of
  history survives tab switching. Six tabs built eagerly would have made the
  worst page-entry cost in the UI (`docs/backlog.md`: 30–47 ms) worse; this
  makes the common case — open Diagnostics, read one tab — roughly a sixth of
  the work.
- Card chrome (container, gauge, and the title/value/unit/sub labels) now
  comes from shared `lv_style_t` objects applied with `lv_obj_add_style` after
  `lv_obj_remove_style_all`, rather than ~18 per-object style property stores
  per card. Same pattern as `ui_play_page.cpp` `makeKey()`. ESP32 image is
  1,504 bytes smaller.
- Not yet measured on the panel: the page-entry figures above are the expected
  shape of the change, not a measurement. `scripts/sysmon_stats.py` over a
  serial capture is the check.

### Fixed — Sample Edit drew an empty waveform because an abandoned envelope run wedged the cache

- `EnvelopeCache::noteRequest()` armed `pending_.active`, and `nextRequest()`
  refuses to issue anything while it is set. Only a run that *completed* ever
  cleared it, so any run that was abandoned instead left the cache armed for a
  reply that was never coming. The guard is not per-sample, and the cache is a
  process-wide singleton, so **one** lost run stopped every waveform request
  for the rest of the boot: `requestWaveform()` fell into its "already cached"
  branch, `render()` found nothing, and `WaveformView::setEnvelope()` was
  never called — matching the observed `has_data=0` with correct draw
  geometry, and zero envelope traffic in either direction.
- Three routes reached that state, all now released via a new
  `EnvelopeCache::abortPending()`: - **Send failure.** `requestWaveform()`
  armed the cache *before* sending, and the failure path returned without
  setting `request_in_flight_` — so the timeout below could not fire either.
  The send now happens first and the cache is armed only once the request is
  actually on the wire. - **Timeout.** The 3 s timeout cleared only
  `request_in_flight_`, never the cache. It now clears both, redraws whatever
  partial data arrived, and retries up to 3 times before reporting that the
  waveform is unavailable. - **Leaving the page mid-run.** `onExit()`
  unregisters the chunk listener, so the remaining chunks are dropped and the
  run can never commit; it now disarms the cache too. `onEnter()` also clears
  any stale arming, since nothing can be in flight when a page is built.
- Sample Record was unaffected because it draws through `setSamples()` and
  does not use the envelope cache at all.
- Regression tests in `firmware/esp32/tests/unit/ui/envelope_cache_test.cpp`
  cover the abort path, discarding a partially received run, and
  `abortPending()` being a no-op on an idle cache.

### Changed — Voice is a tab group

- The Voice page's five stages are now tabs over the shared chrome
  (`tabGroupCreate`/`tabGroupAddTab`), replacing the row of chain tiles it
  drew itself. Tab set and order come from
  `docs/ui-information-architecture.md` §4: **Sample, Env, Amp, Filter, Mod**.
  That is deliberately not the signal order (Mod sits second in the chain) —
  Mod is the one stage the protocol cannot carry, so the doc puts the unwired
  tab last, out of the way of the four that work.
- The voice name, the sample it is editing and the status line moved **above**
  the tabview into a page-scoped strip. Built into a tab body they would have
  vanished on every tab switch, taking the only readout of what the encoder is
  editing with them — the same reason the Play page's parameter strip sits
  outside its tabs.
- The Modulation menu was already deleted (previous release note, "Sample
  group; Modulation menu removed"); this completes the other half of that move
  by giving its subject a real home. `ui_main_menu.h`'s header comment still
  described the pre-redesign menu and labelled `createSampleGroup()` as "the
  modulation submenu"; corrected.
- Softkeys are unchanged (`Back / < Stage / Stage > / Value - / Value + /
  Edit`), so the encoder-first workflow still moves between stages without
  reaching for the tab bar. `< Stage`/`Stage >` now drive the tabview rather
  than a second copy of the selection, so the bar always shows where focus is.
- A tab's parameter rows are built the first time that tab is shown, so
  entering the page costs one stage's widgets rather than five, and the rows,
  bars and panel now share `lv_style_t` objects instead of setting properties
  per object. Both target page-entry cost, which `docs/backlog.md` identifies
  as what these pages actually pay for.

### Removed — LVGL PPA draw unit (measured, then reverted)

- `CONFIG_LV_USE_PPA` is off again, and `CONFIG_LV_DRAW_BUF_ALIGN` back to 4
  (128 was a hard requirement of the PPA, not a tuning choice). Saves 5,760
  bytes.
- It was not a simple failure: on the Diagnostics page it cut render median
  25%, p95 37→29 ms and max 95→47 ms. But it cost ~14% more CPU and ~7% FPS,
  because `ppa_evaluate()` applies no minimum-area threshold and
  `lv_draw_ppa_fill.c:39` uses `PPA_TRANS_MODE_BLOCKING` — so a 4×4-pixel fill
  becomes a blocking hardware round-trip. Large fills win, the many small ones
  lose, and the sum is negative. Fixing that means editing
  `managed_components/`, which the component manager regenerates.
- `wavexInvalidateCacheArea()` from the previous entry is **retained**. It
  compiles out with `LV_USE_PPA`, and it corrects a real upstream defect, so
  any future retry starts from the fixed version rather than rediscovering it.
- Full numbers, method and the conditions for a retry: `docs/roadmap.md` § 0.3
  item 1.

### Changed — LVGL cache invalidation narrowed to the dirty area

- `CONFIG_LV_USE_PPA` does more than add a draw unit: `lv_draw_ppa_init()`
  overrides LVGL's **global** `invalidate_cache_cb` with one that
  `esp_cache_msync`s the entire draw buffer, ignoring the `lv_area_t` it is
  handed, twice per draw task. LVGL's own default for that callback is `NULL`
  and the caller early-returns on `NULL`, so before the PPA this cost nothing.
- `display_manager.cpp` now installs `wavexInvalidateCacheArea()` after the
  port's `lv_init()`, syncing only the rows the dirty area covers — rounded
  out to cache-line boundaries, clamped to the buffer, cache-to-memory
  direction so flushing extra already-clean lines is harmless.
- Measured on the Diagnostics page before this change (`docs/performance_
  monitoring.md` Part 2): the PPA cut render p95 from 37 ms to 21 ms, so the
  hardware genuinely accelerates what it claims to — but `refr` went 3→8 ms,
  `flush` 1→3 ms and CPU 18.5%→23%. `flush` tripling is the tell, since a draw
  unit cannot make flushing slower; that was the global sync landing outside
  render. The hardware was winning and the callback was losing by more.
- Whether this recovers the difference is **not yet measured** — that is the
  next capture.

### Added — LVGL performance and memory overlays

- `CONFIG_LV_USE_SYSMON` with `CONFIG_LV_USE_PERF_MONITOR` (FPS and CPU,
  top-left) and `CONFIG_LV_USE_MEM_MONITOR` (LVGL pool use and fragmentation,
  top-right), aligned to stay clear of the softkey bar. Nothing measured LVGL
  rendering before this, which is why the roadmap's "LVGL 9.5 performance
  claim" could not be settled either way.
- `docs/performance_monitoring.md` gained a Part 2 covering ESP32 UI
  rendering, including the A/B procedure for deciding whether
  `CONFIG_LV_USE_PPA` actually helps, and how to attribute a slow page with
  `LV_USE_REFR_DEBUG`. The roadmap had been citing this document for ESP32 FPS
  work while it covered only the Daisy audio callback.
- **Measurement instrumentation, not a shipping setting** — the overlays draw
  on top of the product UI and must be turned off for a release build.
- LVGL's CPU figure comes from its own idle time, not the scheduler, so it is
  a valid relative measure for A/B comparisons and a poor absolute one.

### Removed — Card drop shadows (tried and reverted)

- LVGL 9.5's native `drop_shadow_*` properties were applied to the diagnostics
  cards and voice page tiles, and **froze the display on both pages** — half
  rendered, then hung. Reverted.
- Cause: a drop shadow allocates a whole extra A8 layer sized to the object
  plus twice the blur radius on each side, then blurs and composites it. The
  diagnostics message panel needs 654x496 = 324 KB and the voice parameter
  panel 1288x332 = 428 KB, against `CONFIG_LV_MEM_SIZE_KILOBYTES=128`. The
  allocation returns NULL, and `lv_draw_rect.c:79` follows it with
  `LV_ASSERT_NULL`, whose default handler is `while(1);` — so the UI task
  spins forever mid-frame, with no message because `CONFIG_LV_USE_LOG` is off.
- Recorded in `docs/roadmap.md` § 0.3 item 2 with the layer-size arithmetic
  and what would have to change to retry. The short version: the earlier claim
  that these properties are "already compiled in, so the only cost is render
  time" was true about flash and wrong about RAM.

### Changed — LVGL PPA draw unit enabled

- Enabled `CONFIG_LV_USE_PPA` (plus `CONFIG_LV_PPA_BURST_LENGTH=128`) in both
  `sdkconfig` and `sdkconfig.defaults`. This is LVGL's own PPA draw unit,
  which accelerates unrounded fully-opaque rectangle fills inside LVGL's
  renderer. It is a **different** PPA consumer from the already-enabled
  `CONFIG_LVGL_PORT_ENABLE_PPA`, which offloads display rotation inside
  `esp_lvgl_port` — enabling that one never accelerated any drawing, which is
  why the original "~30% faster" rationale for the 9.5 upgrade did not follow
  from the flag that was actually set.
- `CONFIG_LV_DRAW_BUF_ALIGN` raised 4 → 128 as a hard requirement, not a
  tuning choice: `lv_draw_ppa_private.h` `#error`s unless it equals
  `CONFIG_CACHE_L2_CACHE_LINE_SIZE` (128 on the ESP32-P4). It raises alignment
  for every LVGL draw-buffer allocation, not just PPA ones.
- `CONFIG_LV_USE_PPA_IMG` deliberately left off: it accelerates image blits
  and this firmware draws no images — no `lv_image_*` or `lv_canvas_*` call
  exists outside the host preview harness — so it would be pure code size.
- Cost: +5,368 bytes, entirely External RAM `.text`/`.rodata`; DIRAM
  unchanged.
- **Not verified on hardware.** Build- and link-verified only: the four
  `lv_draw_ppa*.c.obj` objects compile, the symbols are in the map, and
  `lv_init.c` calls `lv_draw_ppa_init()`, so the flag is genuinely active
  rather than a no-op. What is unproven is whether it helps. Two known risks
  are recorded in `docs/roadmap.md` § 0.3 and § Outstanding hardware
  verification: the fill path rejects rounded corners (and nearly all our
  chrome is rounded), and `lv_draw_ppa_init()` overrides LVGL's *global*
  cache-invalidation handler — previously `NULL`, i.e. free — with an
  `esp_cache_msync` over the entire draw buffer, called twice per draw task.

### Changed — Sample group; Modulation menu removed

- `Sample Browser`, `Edit Sample` and `Sample Manager` were three top-level
  entries for three views of *the same sample*. They are now tabs under one
  **Sample** entry (Manage / Browse / Edit / Record), joined by the record
  page, which had no menu entry at all and was therefore unreachable.
- Grouping them is what gives the edit page a way to change *which* sample it
  edits — selecting in Browse or Manage is now that mechanism, closing roadmap
  1.5.1 item 7 without the Shift-row `Select` key it reserved.
- New `UITabHostPage` hosts existing pages unchanged: each child keeps its own
  `onEnter`/`onExit`, softkeys and input handling, and the host forwards the
  page contract to the selected tab. Converting four substantial working pages
  into tab-body builders would have been a large rewrite for a navigation
  change. Children are entered lazily and exited when switched away from, so a
  page that polls the backend stops polling once its tab is hidden.
- **`Modulation` is deleted from the main menu.** Its three entries (LFO 1,
  LFO 2, Envelopes) were stubs that logged and returned; modulation belongs to
  a voice, and lands under Voice when there is a mod matrix to edit.


### Changed — Play page: Pads and Keys, replacing the Keyboard page

- The main menu's `Keyboard` becomes **Play**, a tabbed group with two
  surfaces: **Pads** (the existing 4×4 chromatic grid) and **Keys** (a new
  two-octave piano — 15 white keys with 10 black keys overlaid at the correct
  seams). First step of `docs/ui-information-architecture.md`.
- **One behaviour, two layouts.** Note handling, latch, panic, transpose and
  the voice-parameter strip are shared; each surface supplies only its
  geometry and the semitone each key carries. Keys store an *offset from the
  root* rather than an absolute note, so a transpose is one root change
  instead of a rewrite.
- White keys are created before black ones because LVGL hit-tests later
  siblings on top — a black key drawn first would be unreachable wherever it
  overlaps a white one, which is everywhere.
- The status/parameter strip sits **above** the tabview rather than inside a
  tab, because parameters are page-scoped: a strip built into one tab body
  would disappear when the other tab was selected, taking the only readout of
  what the encoder is editing with it.
- Switching tabs releases all held notes, for the same reason latched keys are
  drawn lit: a sustaining note whose key is on the tab you just left is one
  you cannot see and will not think to stop.


### Changed — Sample load reads sized from the filesystem, not a guess

- The load path staged through a **1 KB** buffer while the streaming path next
  door used 8 KB, so loading issued eight times the `f_read` calls to move the
  same bytes. FatFS and the SDMMC driver charge a largely fixed cost per call
  (cluster walk, bookkeeping, IDMA setup), so it is the call count — not the
  transfer — that dominated load time.
- The read size is now **derived from the mounted filesystem**: the largest
  whole multiple of the cluster size that fits a 64 KB buffer. Cluster size
  comes free from the open file (`FIL::obj.fs->csize`), avoiding
  `f_getfree()`, which scans the entire FAT and can take seconds on a large
  card. Reading whole clusters matters because a read ending mid-cluster
  leaves the next one straddling a boundary, costing an extra FAT walk every
  pass.
- **64 KB and not more, for a specific reason.** The expected ceiling — a long
  blocking read starving the WAV ring's ~42 ms of headroom — does not apply:
  `OnSampleLoad` calls `StopAudition()` and `CloseWav()` first, so nothing is
  streaming during a load. The real limit is AXI SRAM (a permanent static
  allocation for a transient job, now 55% → 64.5% of the region), and beyond
  one cluster the transfer is already contiguous multi-block at the card's
  streaming rate, so a larger buffer has no mechanism left to exploit.
- Load completion logs elapsed time, throughput, read size **and cluster
  size**, so the next bench session can confirm the read size tracked the card
  instead of trusting the reasoning. **Not measured on hardware.**
- Not bundled: the loop still `memcpy`s each chunk into SDRAM, a second full
  pass. Reading straight into SDRAM would remove it but needs SDMMC IDMA
  reachability of the FMC region and cache discipline verified first.

### Fixed — Unload now removes the sample from the frontend's list

- Unload freed the sample on the Daisy but the row stayed on screen, so it
  looked like nothing happened. The backend was right; the frontend had no way
  to find out. `MSG_SAMPLE_META` can only ever describe a sample that
  *exists*, so pushing the remaining set is silent about what left — and
  unloading the last sample pushes nothing at all. The frontend's metadata
  cache is add/update-only with no invalidation path, so a freed sample stayed
  cached forever and every consumer of that cache kept listing RAM that was
  gone.
- `SampleMemStatus` is now used as the authority on what is resident, since it
  is the only message carrying a count plus every id — so it can express both
  a deletion and "nothing is loaded". The frontend prunes its cache against
  it, which also fixes **eviction**, a path that notifies nobody at all.
- The Daisy now sends that status unsolicited after a successful unload, so
  the row disappears on the keypress rather than up to a second later at the
  next poll.
- Pruning is skipped when `sample_count` reaches
  `WAVEX_SAMPLE_STATUS_MAX_ENTRIES`, because the list is then possibly
  truncated and cannot prove absence — the Daisy holds up to 32 samples and
  this message carries 8. See `docs/backlog.md` for the consequence and the
  proper fix.


### Removed — A diagnostics path that invented its CPU figure

Found by the 2026-08-29 ESP32-P4 review (item E-MISC1). A second CPU-usage
implementation, selectable by `WAVEX_CPU_USAGE_METHOD`, derived its percentage
from the number of runnable tasks and how much heap was free — a
plausible-looking number with no relationship to CPU time. It was unreachable at
the configured value, but a diagnostics page that can be switched into reporting
a fabricated metric is worse than one that reports nothing, because the entire
purpose of the page is to be believed. Deleted along with the selector.

### Changed — USB serial is per-unit; browse requests no longer allocate

Also from item E-MISC1.

- The USB MIDI serial was the literal `"0001"`, so two WaveX units on one host
  present the same serial — and DAWs key saved port assignments on it, so the
  second unit silently inherits the first's routing. Now derived from the
  eFuse MAC.
- `inter_mcu_send_browse_req()` built its payload in a `std::vector` on a send
  path, and `<vector>` was included only under `ESP_PLATFORM` while the use
  was unconditional — so the non-ESP branch of that file could not compile at
  all. It went unnoticed because the host tests exclude the file. Now a fixed
  buffer sized from the protocol.
- Two comments that had drifted from the code: a main loop labelled "2 second"
  that delays 1 s, and a sample-edit page header still calling GAIN and LOOP
  "drawn but inert" after they were wired to `MSG_SAMPLE_EDIT`.

### Removed — The rest of the dead ESP32 surface; quietened the browse path

Found by the 2026-08-29 ESP32-P4 review (items E-DEAD1, E-LOG1).

- Deleted `common/window_manager.{cpp,h}` (no external callers, and it did
  pixel arithmetic on `lv_pct`-encoded values — a bug waiting for whoever
  revived it), `inter_mcu_toggle_debug`, `inter_mcu_send_test_messages`,
  `inter_mcu_process_packet_data`, and the `inter_mcu_toggle_inversion`
  declaration that had no definition anywhere — an undefined-reference trap
  for the first caller.
- The browse-response path logged seven lines at INFO per response while
  holding the listener mutex on the UART task. Dropped to DEBUG, along with
  the `StatisticsManager` lock-init banners.

### Added — The ESP32 task architecture is written down

Found by the same review (item E-TASK1). Task names, priorities, stack sizes,
core affinity and what each blocks on existed only as inline magic numbers, with
no table anywhere — `architecture.md` documented the Daisy split only. §4.3 now
carries the full inventory, notes the two tasks that still poll where an
interrupt would do, and records the **LVGL → UART lock order** that the comm and
input paths both depend on.

The watchdog and assertion posture (`ESP_INT_WDT_TIMEOUT_MS=5000`,
`ESP_TASK_WDT_INIT=n`, assertions compiled out) is now explained in
`sdkconfig.defaults` as the deliberate bench-time choice it is, with what to
change before hardware sign-off (item E-SDK1).

### Fixed — Configuration headers now describe the hardware the firmware runs on

Found by the 2026-08-29 ESP32-P4 review (item E-CFG1). Everything decidable from
source is fixed; the parts that need a schematic are recorded as open rather
than guessed at.

- `hardware_config.h`'s inter-MCU dependency guard tested five macro names
  that do not exist. An undefined identifier in `#if` evaluates to 0, so a
  guard that looked like it covered eight subsystems actually covered two. It
  now uses the real `WAVEX_ESP_*` names.
- `pin_config.h` announced the assignments as "VERIFIED for
  ESP32-S3-DevKitC-1" and headed the block "ESP32-S3 Frontend" — on an
  ESP32-P4 target. It now names the right chip and states plainly that the
  pins are unverified against this board, which is the honest position.
- The pin-range validator capped at 48, an S3 number, and would have rejected
  this same file's SPI pins 49-51. Raised to the P4's GPIO54.
- The five `WAVEX_TCA8418_*` macros had no users while the keypad hardcoded
  its own values. The macros were set to what the firmware actually runs and
  the call sites now use them — **behaviour is unchanged**; adopting the
  macros' previous numbers would have silently altered the matrix geometry,
  task priority and stack size. The I2C address moved into a macro too.
- Pin numbers written into comments (two of them wrong) are gone. AGENTS.md
  forbids this precisely because the copies drift.

Still open and flagged in the review: the PCNT1/SPI2 pin collision on 46/47, and
whether the keypad matrix really has 10 columns. Both need the schematic.

### Fixed — Every task teardown path now signals and joins instead of killing

Found by the 2026-08-29 ESP32-P4 review (item E-STOP1). All six `stop()` APIs
called `vTaskDelete()` on a task that could be blocked inside a driver or
holding a lock, and then freed the very objects it was parked on — deleting a
FreeRTOS object a task is blocked on is undefined behaviour. Each now clears a
running flag, waits for the task to leave its loop and clear its own handle, and
only then releases resources; if the task does not exit in time the resources
are deliberately leaked rather than freed underneath it.

Specifically: the UI task takes the LVGL port lock, so killing it could leave
that lock held forever and wedge the LVGL port task; the keypad task talks I2C
on the bus shared with the touch controller, so a kill mid-transaction would
leak the bus mutex and take touch down permanently; TinyUSB's device task
notifies the USB MIDI handle, so deleting that task left a live callback
notifying freed memory. `uart_link_stop()` had sent a task notification and
slept 20 ms, but the task blocks in `xQueueReceive()`, which a notification does
not wake — so neither half did what it looked like. The DIN MIDI reader's
`portMAX_DELAY` UART read became a 100 ms bounded wait so it can observe the
flag at all.

These paths have no production callers today (the instrument runs until power
off), so this is not a behaviour change — it makes an API that could not be
called safely into one that can.

### Changed — Firmware version comes from the single source

Found by the same review (item E-VER1). `version.h` hardcoded 0.1.0 alongside
the repo-root `VERSION` file, so a release bump would have left the startup
banner reporting the old number. The banner now reads `esp_app_desc_t`, which
CMake fills from `VERSION` via `PROJECT_VER`. `version.h` is deleted — the
duplicate backend block in it had no users, and the `__DATE__`/`__TIME__` macros
that broke reproducible builds went with it.

### Fixed — File browser pagination and error-code contract

Found by the same review (items E-UIM1, E-PROTO1 remainder).

- The browse protocol's `start_index` is a `uint8_t`, and the page-start
  calculation truncated silently past 255 entries — which would have
  re-requested an earlier page and looped over it forever. It now stops
  paginating and says so. Unreachable at the current 50-entry cap, but the cap
  was the only thing preventing it.
- Clearing the file list destroys the pagination spinner row, but the handle
  to it was left dangling, so a later `lv_obj_del()` could delete whatever
  LVGL had since allocated at the same address.
- Sixteen sites returned a bare `-1` under a comment claiming
  `ESP_ERR_INVALID_STATE` or `ESP_ERR_INVALID_ARG`. `-1` is `ESP_FAIL`, so
  callers could not tell "not initialised" from "send failed"; they now return
  what the comments promised.

### Added — Dropped input events are counted and shown on the diagnostics page

Found by the 2026-08-29 ESP32-P4 review (item E-INQ1). `InputDispatcher::post()`
drops on a full queue and every caller ignores the return value, so a keypress
or encoder detent the instrument never saw left no trace at all. Drops are now
counted and shown as INPUT DROPPED on the diagnostics Link tab — that table is
where someone looks when input feels lost, and a non-zero value there is the
direct answer.

### Changed — The C++ standard is pinned rather than inherited

Found by the same review (item E-STD1). The device build rode whatever ESP-IDF
defaulted to, which the guide explicitly warns against because a toolchain bump
then moves it silently. It is now pinned to `gnu++2b` in the two first-party
component build files — the standard already in use, so nothing changes today.

Investigating this turned up something the review had not: **the same
first-party code is compiled at three different standards** — C++23 for the
ESP32 device image, C++17 for the ESP32 host tests, C++14 for the Daisy host
tests. Anything under `firmware/shared/` is built by all three, so shared code
has to be valid C++14 or the Daisy test build breaks. `AGENTS.md` said only
"match the standard already declared in each target's build files" and pointed
at an ESP-IDF `sdkconfig` that declares none; it now states the three values and
the constraint they impose.

### Removed — Duplicate-symbol landmine, the demo page trio, and the pre-unified protocol fossil

Found by the 2026-08-29 ESP32-P4 review (items E-ODR1, E-DEAD1 in part).

- `ui_main.cpp` and `ui_api.cpp` both defined `ui_init_demo()` and
  `ui_set_active_context()`, and both were compiled. It linked only because
  `ui_main.o` was never pulled from the static archive — the first reference
  to anything unique in that file would have turned into a multiple-definition
  error. `ui_api.cpp` is the live one; the duplicate is gone.
- Both entry points had no callers, and `ui_init_demo()` was the last
  reference to the demo pages, so `ui_patch_list.cpp`, `ui_param_edit.cpp` and
  `ui_demo.h` went with it. Those handlers also made unlocked `lv_*` calls and
  reassigned the active context from inside their own event dispatch — a
  use-after-free waiting for anyone who wired them up.
- `include/ui/waveform_view.h` was a stale divergent copy of
  `components/waveform_view.h` (256 vs 512 points, different layout) with both
  directories on the include path — one wrong `#include` from an ODR violation
  against the compiled class.
- `comm/shared_packet_handler.{h,cpp}` described a pre-unified wire format,
  called `ProtocolHandler` functions that do not exist (so it could not
  compile if built), was excluded from the test build for that reason, and was
  never in the source list — while `inter_mcu.cpp` still included its header.
  AGENTS.md rule 4 forbids a competing message format; this was one on paper.

### Fixed — The last `volatile` cross-core handoff, and diagnostics that called known traffic "unknown"

Found by the 2026-08-29 ESP32-P4 review (items E-SYNC1, E-STAT1).

- **The sample edit page's envelope handoff uses release/acquire atomics.**
  Its run state was `volatile`, which orders nothing between cores on the P4,
  so the UI task could observe `run_ready_` before the column data that flag
  advertises — a torn waveform rather than a crash, but the guide bans
  `volatile` here for exactly this reason. With this and the earlier browser
  conversions, all three comm-driven pages now use the same pattern and no
  `volatile` cross-task handoff remains in the tree.
- **Recognised link messages no longer count as "unknown".** Every message in
  the 0x30/0x40 response blocks — browse replies, sample status, storage
  status, sample metadata, CV calibration — fell through to `unknown_packets`.
  Those are the busiest messages on the live link, so the counter that should
  mean "corruption or version mismatch" was dominated by normal traffic. They
  now have their own bucket, shown separately on the diagnostics Link tab.
  Also corrected a comment claiming `MSG_DATA_REQUEST` is 0x0C (it is 0x0B)
  and deleted `get_packet_type_name()`, which was both unused and shifted one
  type off across the board.

### Fixed — MIDI: a truncated System Common message no longer swallows the next message

Found by the 2026-08-29 ESP32-P4 review (item E-MIDI1). `StreamParser` tracked
how many data bytes a System Common message still owed, but never cleared that
count when a new status byte arrived. So a Song Position (`F2`) whose own data
was lost — a glitched cable, a peer reset mid-message — left the parser
expecting two more bytes, and it took them from whatever came next: `F2`
followed by `90 3C 64` lost the note number and velocity, and the note never
sounded.

Any status byte now abandons an unfinished System Common, which is what the MIDI
spec means by one. Three regression tests cover it, including that a *complete*
System Common still consumes exactly its own data bytes — the fix must not make
the parser under-consume and misread them as notes. All three fail against the
old parser.

### Fixed — Keyboard "All Off" no longer leaves pads lit

Found by the same review (item E-KBD1). The softkey released every held note but
did not repaint, so latched pads stayed green with nothing sounding — the
display claiming notes were held that had just been released. `releaseAll()` now
repaints, so the invariant holds for every caller rather than each one having to
remember (the two other call sites already did).

### Fixed — Protocol hardening on the receive and send paths

Found by the same review (item E-PROTO1, partial).

- The packet router logged `ErrorMessage::msg` with `%s` directly off the
  wire, with no guarantee of NUL termination — a full 48-byte field would read
  past the struct into the caller's stack frame. Bounded explicitly.
- `inter_mcu_send_sample_data()` passed a `size_t` length into a `uint16_t`
  parameter, so a length of 65536+n truncated to n, passed the internal
  payload-size check, sent the wrong bytes and returned `ESP_OK`.
  Range-checked.
- One residual instance of the 2026-07-05 review's inverted error check (`if
  (result)` treating `-1` as success) in a log line.

### Removed — The unreachable meter pipeline in `ui_task`, and the refresh storm it caused

Found by the 2026-08-29 ESP32-P4 review (item E-METER1). `UITask` carried a
complete second meter implementation — display widgets, an LVGL apply timer, a
33 ms `esp_timer`, a comm listener and a set of `volatile` meter fields — whose
entry point `createMeterDisplay()` was never called from anywhere.

Because nothing created the widgets, the LVGL timer that was supposed to clear
`meter_update_pending` never ran, so the 33 ms timer set that flag and marked
content changed on every tick forever. That drove `lv_refr_now()` at its ~16 ms
cap continuously while the Daisy streamed meter packets, and once a second even
with no data — full-display refreshes for a screen that had not changed.

The live meters were never this code: they are in the header status strip, which
drives itself from an `lv_timer` and reads `inter_mcu_get_meter_data()`.
Deleting the dead path also removed the fake meter values injected at startup, a
comm listener that was registered and never unregistered, and the `volatile`
meter fields the review flagged separately under E-SYNC1.

### Changed — Diagnostics CPU sampling no longer formats and reparses every task

Found by the same review (item E-DIAG1). `updateCpuUsageFreertosStats()` ran
`malloc(2048)` plus `vTaskGetRunTimeStats()` — which formats every task in the
system into text — and then `strtok`-parsed that text straight back into
numbers, all inside the shared `esp_timer` task that also delivers LVGL's tick.

It now calls `uxTaskGetSystemState()` into a static array and reads the counters
directly: no allocation, no formatting, no reparse. The name-padding workaround
the old text path needed is gone with it, since `pcTaskName` is the real name.

### Fixed — Outbound link frames go out when queued, not on the next poll tick

Found by the 2026-08-29 ESP32-P4 review (item E-TX1). `uart_link_send()` only
enqueued: nothing woke the UART task, which sat in a 10 ms event wait, and it
serviced at most one frame per pass. A queued note-on could wait most of that 10
ms, and a full 8-deep queue drained at roughly one frame per tick (~80 ms). On
the sequencer/audition path that jitter is the product.

Sending now posts a wake marker onto the driver's own event queue — the queue
the task already blocks on, so no second primitive or queue set is needed — and
the task drains the whole TX queue per pass instead of one frame. At most one
marker is ever outstanding, since that queue is only 20 deep and shared with the
driver's RX events; if it is full the marker is dropped rather than blocking a
caller that may be the UI task, and the existing 10 ms wait still picks the
frame up.

### Fixed — UI correctness: LVGL tick, touch driver, browser taps and menu activation

Found by the 2026-08-29 ESP32-P4 review (items E-TICK1, E-TOUCH1, E-BRWS1,
E-MENU1). The first two are deletions of code that duplicated what the BSP and
`esp_lvgl_port` already do.

- **LVGL time no longer runs at double speed.** `DisplayManager` ran its own 5
  ms `esp_timer` calling `lv_tick_inc(5)` while `lvgl_port_init()` was already
  running one. Every animation, `lv_timer` period, long-press threshold and
  overlay timeout was firing twice as fast as written — the sample edit page's
  50 ms service timer was effectively 25 ms. The redundant `lv_init()` went
  with it; the LVGL log callback moved after the port's init, since
  `lv_init()` zeroes the global that holds it.
- **Removed the second GT911 touch driver.** The BSP already creates and
  registers the touch indev, so `initTouchController()` was hard-resetting the
  controller over the RST line *while the live indev polled it*, then creating
  a second driver on the same I2C address configured with the wrong panel
  geometry (800×480 on a 720×1280 panel). The second handle was registered
  nowhere.
- **A browser tap selects the row you touched.** The click handler derived the
  entry index by counting the list's children, but rows exist only for the
  visible window, so once the list had scrolled a tap opened the wrong
  directory or auditioned the wrong file. It now reads the index stored on the
  row when it was built. Non-entry rows (the pagination spinner, "No files
  found") are tagged so a tap on one is ignored rather than selecting entry 0.
- **The menu list fallback no longer destroys the list mid-dispatch.** It
  called `activateSelection()` synchronously, and activating pushes a page,
  which `lv_obj_clean()`s the list while its own event is still being
  dispatched — the hazard the per-item handler right above it defers around.
  Its match condition was also wrong: it accepted any target with
  `LV_OBJ_FLAG_EVENT_BUBBLE`, true of any bubbling child, so it selected item
  0 regardless of what was pressed.

Also deleted `parse_browse_response` (~85 lines), which the compiler confirmed
unused once the surrounding changes landed; the build is warning-free again.

### Fixed — Startup failure now restarts instead of corrupting itself; build files no longer misdescribe the image

Found by the 2026-08-29 ESP32-P4 review (items E-INIT1, E-BLD1, E-BLD2).

- **A failed init restarts the chip.** `WaveXApplication` is stack-local in
  `app_main`, so returning on failure ran its destructor and freed the
  `StatisticsManager` and `PacketRouter` — while the UART link task, started
  earlier in the same `initialize()`, still reached both through file-scope
  pointers. The next frame off the wire was a use-after-free. A reboot loop is
  a visible failure; a silently corrupted one is not.
- **Removed the inert `-Os -flto …` compile/link options.** They were added
  *after* `project()`, and ESP-IDF configures every component target inside
  it, so they applied to nothing: the image builds `-O2` with no LTO. Anyone
  tuning against those flags was reading fiction. Optimisation level belongs
  in sdkconfig.
- **Pruned `EXCLUDE_COMPONENTS` to the entries that take effect.** Twelve of
  the 32 were being built anyway (IDF pulls back anything still depended on),
  including two that contradicted the rest of the tree — `main/` `REQUIRES
  esp_mm`, and sdkconfig sets `CONFIG_ESP_GDBSTUB_ENABLED=y`.

A clean rebuild after both build changes came out within 48 bytes of the
previous image, which is the expected result if the options really were applying
to nothing and the pruned exclusions really were being built anyway.

### Fixed — Keypad and encoder: the physical controls now decode correctly

Found by the 2026-08-29 ESP32-P4 review (items E-KEY1/2, E-ENC1). All three were
diagnosed from source and the TI datasheet, so they want a bench pass.

- **The TCA8418 keypad no longer gates reads on the INT line.** Nothing
  configures the controller to drive it — the vendored driver's `hw_init()`
  never writes the CFG register — so gating on INT meant either no key was
  ever read, or, if INT did assert, a 100% busy-spin at priority 5 pinned to
  core 1, starving the UI task on that same core. It now polls the event
  count, which works whatever CFG holds, and always yields.
- **`KEY_EVENT_A` bit 7 is masked.** It carries the press/release flag, so
  reading the register raw made a press of key 1 arrive as `0x81` and get
  dropped by the keycode mapping, while its release arrived as `0x01` and was
  posted as a **press**. Every button fired on release, and simultaneous keys
  (the Shift modifier) were unrepresentable. The FIFO is now drained per pass
  and each event decoded on its own, replacing the single-`last_keycode`
  press/release synthesis.
- **Encoder deltas are exchanged atomically.** `pcnt_consume_delta` bracketed
  a plain read/write with `portSET_INTERRUPT_MASK_FROM_ISR()` against "an ISR
  race" — but there is no ISR, and masking interrupts only affects the calling
  core, so it did nothing about the unpinned producer task on the other one.
  Detents were silently dropped under load.
- **The PCNT counter is re-centred rather than cleared every poll.** Counts
  landing between `get_count()` and `clear_count()` were destroyed; that
  window is now hit about once per 8000 counts instead of on every poll during
  movement. Both driver return codes are checked, and a failed clear no longer
  zeroes the baseline — which had re-applied the whole count as fresh delta on
  every later poll.

### Fixed — Comm listener lifetime: a page can no longer be destroyed under a running callback

Found by the 2026-08-29 ESP32-P4 review (items E-LIFE1/2/3). Listener
`{callback, user_data}` pairs are registered by UI pages passing `this` and
invoked from the UART RX task, so both halves of this were live use-after-free
windows on the normal path.

- **One mechanism for all seven listener slots**
  (`main/comm/listener_slot.h`). They were previously four different
  disciplines in `StatisticsManager` alone — one mutex held across the call,
  one *deliberately released before* it ("to avoid deadlocks", which threw
  away the only thing it was buying), one spinlock covering just the write,
  and one with no locking at all — plus three unguarded global pairs in
  `inter_mcu.cpp`. `ListenerSlot` holds its mutex across the invocation, so a
  page's `set(nullptr, nullptr)` in `onExit` cannot return while its handler
  is still running, and the pair can no longer tear. The mutex is recursive so
  a callback that re-registers itself works rather than hanging.
- **The file browser now deregisters on destroy.** It registered two listeners
  with `browser` as user_data and cleared neither, so a browse response or an
  SD-eject notification arriving after the page was popped wrote through freed
  memory — reachable by pressing Back while a listing was still paginating.
- **Per-entry browse logging dropped to `ESP_LOGD`.** At 115200 baud a
  20-entry page of INFO lines is a few hundred ms; once the listener mutex
  spans the callback, that became a stall for any page deregistering in
  `onExit`. The `StatisticsManager` mutex-trace INFO lines went with them.
- Also fixed while in the same function: the file browser leaked `browser` and
  its entry array when created without a comm interface.

Covered by six new host tests (`listener_slot_test.cpp`) pinning the contract
the concurrency is wrapped around: user_data paired with its own callback,
clearing stops invocation, and re-registering from inside a callback does not
deadlock.

### Fixed — LVGL thread safety: widgets are no longer touched from the UART task

Found by the 2026-08-29 ESP32-P4 review
([`docs/code_review_esp32_20260829.md`](docs/code_review_esp32_20260829.md),
items E-LVGL1/2/3). The LVGL port task renders on the other core, so every one
of these was a live object-tree/heap corruption race — the "display freeze"
class the code's own comments already described.

- **Input dispatch now holds the port lock.** `InputDispatcher::processAll()`
  ran unlocked while `onInput` handlers built and restyled widgets,
  contradicting the contract written down in `ui_navigator.cpp`. Four pages
  were affected (keyboard, sample edit, menu, and the global Shift softkey
  rebuild). The lock is taken around **each event** rather than around the
  whole queue drain: a backlog — a fast encoder spin queued while a page was
  still building — would otherwise hold it across every queued event back to
  back, stalling the render task for as many frames as there are events.
- **Lock order is now LVGL → UART**, recorded at the lock site. Handlers send
  over the link while holding the LVGL lock; `s_uart_mutex` is only ever held
  briefly and with a timeout, and never across `uart_write_bytes`. Nothing may
  take these in the other order — in particular the UART RX task's callbacks
  must stay flag-only.
- **Sample browser status callbacks no longer draw.** Play-bar position,
  status text, softkey rebuilds and load progress arrived on the UART RX task
  and wrote to LVGL directly; they are now staged behind release/acquire
  atomics and applied by the UI task in `processDeferredUpdates_()`.
- **Record page wave chunks no longer draw.** `handleWaveChunk` pushed 512
  chart writes per packet from the UART task; it now stages the chunk and a 50
  ms `lv_timer` renders it, matching the sample edit page.
- **`lv_async_call` is no longer used as an escape hatch from the wrong
  task.** It links an `lv_timer` itself, so calling it off the LVGL context
  races the list it is deferring onto. Removed from the file browser (an
  ~90-line `DEBUG: Direct refresh test` block that duplicated
  `update_file_browser_ui()` and dereferenced a browser that page teardown can
  free) and from two sample browser paths.
- **Busy overlay progress/hide are now task-safe** (`requestProgress`/
  `requestHide`/`service`), and live on the overlay rather than the page that
  started the load, so a completion still dismisses it after the user
  navigates away.

### Added — Voice parameter editing on the keyboard page (digital voice audition, stage 4)

- CUTOFF, RES, ATTACK, DECAY, SUSTAIN and RELEASE are editable from the
  Keyboard page and sent as `MSG_CONTROL_CHANGE`, completing the chain Stage 1
  built: an edit reaches sounding voices *and* the next trigger.
  `inter_mcu_send_control_change()` existed but had never had a caller.
- **The parameters live on the keyboard page rather than a page of their own,
  and that is forced, not a layout preference.** Leaving a page releases every
  held note, so a control on another page could never be swept against a
  sounding one.
- **Two ways to change a value, because the touchscreen alone cannot do it.**
  The LVGL port is single-touch, so a finger holding a pad cannot also drag a
  slider - "hold a note and sweep" is physically impossible with touch alone.
  So: the **physical encoder** (hold a pad, turn with the other hand), and
  **Latch** (tap to sustain, both hands free). `Value -` / `Value +` softkeys
  duplicate the encoder because the encoder is exactly the part that cannot be
  verified from here. Latched pads stay lit so what is sounding is visible.
- Values display in engine units (Hz, ms, percent) using the *same* mapping
  the Daisy applies, so the number on screen is the number the engine used
  rather than a second opinion about it. Initial values mirror
  `VoiceLiveParams` defaults, so opening the page does not change the sound
  before anything is touched.
- Root-note controls moved to the Shift row to make space; encoder direction
  takes the magnitude of `delta` and lets the event type supply the sign, per
  the global contract.

### Added — On-screen keyboard / pad grid (digital voice audition, stage 3)

- A 4x4 grid of touch pads under **Main Menu → Keyboard**, where cell *n*
  sends note `root + n` — which *is* a chromatic keyboard spanning 16
  semitones, so the "virtual piano" and "pad grid" surfaces are one widget
  differing only in note map and labels. Softkeys shift the root by octave or
  semitone; pads are labelled with note names in scientific pitch notation
  (MIDI 60 = C4).
- **This is currently the only way to trigger a digital voice without external
  MIDI hardware**, and therefore the only way to hear the per-voice filter,
  envelope and live parameter edits at all. It needed no new protocol work:
  `inter_mcu_send_note_on/off()` already existed and were already in service
  from the MIDI task — nothing in the UI had ever called them.
- Uses `LV_EVENT_PRESSED`/`RELEASED` rather than the `LV_EVENT_CLICKED` every
  other button in this UI uses, because CLICKED fires on release only and
  would make every note zero-length; gate length follows the finger instead.
  `LV_EVENT_PRESS_LOST` is handled too — a finger that slides off a pad emits
  it *instead of* RELEASED, so without it that note would hang.
- Held notes are released on page exit and on any root change, and the note
  number sent at press is remembered per pad rather than recomputed at
  release, so a root change mid-press cannot end a note that was never
  started. An "All Off" panic softkey is there as cheap insurance while this
  page is the only note source.

### Added — Live voice-parameter editing on the digital path (digital voice audition, stage 1)

- `MSG_CONTROL_CHANGE` now reaches the **digital** per-voice filter and
  envelope, not only the Stage A analog VCF/VCA. Previously the per-voice
  filter and ADSR were written once at `Trigger()` time, so on an all-digital
  configuration a cutoff, resonance or envelope knob did nothing at all.
- `VoiceLiveParams` + `VoiceManager::ApplyLiveParams()` push edits onto
  **sounding** voices, driven at block rate from the audio callback behind a
  dirty flag so an unchanged parameter set costs nothing. `OnNoteOn` reads the
  same record, so an edit also carries forward to the next note instead of
  surviving only until one is played.
- **Filter and envelope edits are deliberately asymmetric.** Filter changes
  reach every sounding voice including ones in their release tail — a sweep
  that froze at note-off would sound like the filter jammed. Envelope changes
  skip releasing voices, because `Choke()` forces a short release onto a voice
  immediately before releasing it and rewriting the ADSR would hand back the
  full-length release mid-choke, so an open hat would not cut off.
- Each parameter now has **two** destinations rather than moving: the analog
  board is optional hardware and the digital voices always render, so a knob
  has to reach both. Cutoff needed a mapping the analog path does not — it
  passes the normalized value through as a CV — so the digital side maps
  exponentially over 20 Hz – 20 kHz; a linear map spends most of its travel
  above 10 kHz and crosses the whole musically useful range in the first few
  percent.
- Scoped **engine-global, not per-slot**, deliberately. `param-locks-and-
  modulation.md` scopes base values to an instrument slot, but nothing can
  address a slot differently yet, so a 16-entry table would be 16 copies with
  no way to reach 15 of them. It becomes per-slot with the instrument model.
- 5 host tests. **Not verified on hardware**: nobody has heard a sweep, and
  the block-rate cadence is exactly where zipper noise would appear.

### Changed — Resonant state-variable filter per voice (digital voice audition, stage 1)

- `OnePoleFilter` is replaced by `SvfFilter` (`src/audio/svf_filter.hpp`), a
  topology-preserving-transform state-variable lowpass with both cutoff and
  **resonance**. `VoiceTriggerParams` gains `filter_resonance` (0–1, default
  0). The old header anticipated this swap; the reason to make it now is that
  `PARAM_FILTER_RESONANCE` had **no digital consumer at all** — a one-pole has
  no resonance state to give it, and a filter that cannot resonate barely
  exercises the voice architecture.
- **Chosen over a CMSIS-DSP biquad deliberately.**
  `arm_biquad_cascade_df1_f32` covers the *static* resonant lowpass, but it is
  a block kernel with fixed coefficients, and direct-form biquads behave badly
  when coefficients are modulated — the state no longer means what it meant
  under the previous coefficients, which is audible as zipper noise and, at
  high Q, as blow-ups. The TPT structure tolerates cutoff and resonance
  changing between samples, which is the whole point of the stage it serves:
  sweeping the filter *while a note sounds*. The block-kernel route stays open
  as a measured optimization.
- Rolloff goes 6 → 12 dB/octave, so existing material is filtered more steeply
  at the same cutoff. Resonance defaults to 0 (Q = 0.5, no peak) so a trigger
  that never asked for resonance does not get one. Cutoff at or above Nyquist
  remains an **exact** bypass, resonance included — the voice-manager tests
  depend on that contract to mean "no filtering at all".
- Filter state is in DTCM automatically, by containment in the DTCM-placed
  `s_voice_manager`; the measured cost is 872 → 1144 B of the 128 KB region.
  Coefficients are computed on tuning change rather than tabulated partly to
  keep it that way — a shared static table would land in cacheable AXI SRAM,
  not DTCM, however hot it is.
- 14 host tests (`svf_filter_test`) pin the bypass contract, monotone rolloff,
  the resonant peak, clamping of out-of-range resonance, and stability under
  per-sample cutoff and resonance sweeps. **Not measured on hardware**: the
  per-sample cost of a 2-pole against the old 1-pole across 8 voices still
  needs a DWT number, and FPSCR flush-to-zero should be confirmed rather than
  paying for a denormal guard on a guess.

### Added — Region fades and de-click at playback time (roadmap 1.5.6 item 3)

- A region that starts mid-waveform starts on a step from silence to whatever
  the sample happened to be doing at that frame, and a step is a click.
  `fade_in_ms` / `fade_out_ms` now ride on `SampleMetadata` (0x3D) and
  `MSG_SAMPLE_EDIT_SET` (0x3C), and are applied on **both** playback paths —
  the streaming audition and RAM voices — so the editor auditions what a pad
  plays. `SampleMetadata` grows 84 → 88 bytes and still fits `PKT_SIZE_128`.
- **De-click is the default, not an opt-in.** Both fields default to 1 ms. The
  step exists whether or not anyone asked for a fade, so the honest default is
  the one that removes it; 0 turns it off and is a real, reachable value. 1 ms
  is short enough to be inaudible against a drum transient, whose rise time is
  5–20 ms.
- The curve is **tabulated**, not computed. `VoiceManager::Render()` evaluates
  it per sample in the audio callback, where `cosf` is a library call of
  50–150 cycles with no worst-case guarantee — precisely what the real-time
  rules keep out of the callback. 257 entries (~1 KB) plus one interpolation
  is a handful of cycles and, more importantly, the same handful every time.
  Built at static-init time so no `__cxa_guard` lands on the callback's path.
- **Raised cosine, not linear** (`src/audio/fade.hpp`, host-tested): a linear
  ramp has a corner at each end, and a corner in amplitude is a discontinuity
  in the first derivative — audible as a faint thump on exactly the material a
  click was the problem on. Deliberately *not* the equal-power (sin/cos) shape
  the roadmap recommends for crossfades: equal power is right when two signals
  sum and the sum must hold level, but a fade to or from silence has nothing
  to hold level against, and an equal-power fade-in would start at −3 dB
  rather than zero — which is a step, i.e. the thing being fixed.
- The streaming fade is applied **before** resampling, because the fade
  position is a *source* frame index: after resampling the block no longer
  maps one-to-one onto file frames and the ramp would drift against the
  boundary it covers. That needed the SD buffer slots to record the file
  offset they were read from — by the time a block is converted the file
  handle has moved on.
- Fade lengths are counted at the **file's** rate, not the engine's. A 44.1
  kHz sample on a 48 kHz engine advances 0.919 source frames per output frame,
  so using the engine rate would make the ramp 9% short in source terms.
- The backend clamps fades to the region, since only it knows what the region
  ended up being after its own clamping; a fade longer than the audio it
  shapes never reaches unity, which reads as "the sample got quieter" rather
  than as a fade. Overlapping fades share the region proportionally instead of
  multiplying into a permanent dip.
- The per-voice fade is separate from the ADSR and multiplied with it: the
  ADSR belongs to the instrument (how this note is played), the fade belongs
  to the sample (where its region was cut). Folding one into the other would
  make a marker move change the envelope.
- Sample edit page: FADE IN and FADE OUT join the paged parameter strip, 1 ms
  per detent up to 20 ms and 5 ms above it — a de-click lives in the first few
  milliseconds and a fade you hear as a fade lives above 50, so a single
  linear step would make one of the two useless. The gauge reads green while
  the value is doing the de-click job and blue once it is long enough to be a
  fade.
- **The loop seam is deliberately not covered.** Fades are anchored to the
  region start and end, so with looping on and the loop starting at the region
  start the fade-in re-fires each pass — a short dip, better than the click
  but not seam smoothing. That is the crossfade in roadmap 1.5.6 item 2.

### Changed

- Added required Daisy and ESP32-P4 coding-guide references to `AGENTS.md` and
  project-local platform skills under `skills/`.

### Added — Waveform envelopes, cached and mip-mapped (roadmap 1.5.5)

- **The preview aliased.** It sent every *n*th sample, so a bright sample drew
  a trace that did not resemble it and transients vanished entirely — the one
  sample kept per column is almost never the peak. `MSG_ENVELOPE_REQ` (0x3F) /
  `MSG_ENVELOPE_CHUNK` (0x44) send a min/max pair **per channel** per display
  column instead. The payload follows the display width, not the file length:
  1256 columns of stereo is ~10 KB for a whole file, whatever its duration.
- **Per channel, not summed**, decided now rather than after the format ships.
  An out-of-phase stereo sample sums to near silence and would draw as a flat
  line for audio that is perfectly fine, and a loop seam has to be judged on
  both channels.
- **The scan is a job, not a message handler.** A true envelope reads *every*
  sample in the window — that is the difference from decimation and the reason
  it does not alias — which is ~16 M reads for a three-minute stereo file.
  Doing that inline would stall the Daisy's main loop for ~100 ms, four times
  the audio ring's headroom, i.e. an audible dropout on every zoom.
  `PumpEnvelopeJob` measures ~24 k frames per main-loop pass, after the WAV
  refill, and sends each chunk as it completes. On a full TX queue it rewinds
  and retries next pass rather than blocking or punching a hole.
- **Mip-mapped cache in PSRAM** (`components/envelope_cache`), host-tested
  with an instrumented allocator. Tiers are powers of two derived from the
  view — the largest that still fits inside one display column — so merging
  tier columns into display columns is exact rather than approximate. Entries
  are contiguous windowed runs; `nextRequest()` returns only the part of the
  view not already held, so scrolling sideways fetches the newly exposed edge
  and nothing else, and a zoom step that lands inside a cached tier costs no
  round trip at all.
- The budget is measured, not assumed: an eighth of **free** PSRAM at page
  open, clamped to 128 KB–2 MB, with LRU eviction. LVGL's draw buffers and the
  display rotation path share that pool, and a cache that starves them would
  trade a fast waveform for a slow UI.
- **`generation` is part of the cache key**, not a field checked afterwards,
  so an entry from generation N can never be read for N+1. The Daisy now bumps
  it when a load rewrites a sample id that was already in use — a content
  change even though nothing renders destructively yet. Marker and gain edits
  do not bump it: they change what plays, not what the sample contains.
- Chunks still arrive on the UART RX task, which now must not touch the cache
  either, since the cache allocates. The callback assembles the run in a
  buffer allocated once at its ceiling; the UI timer hands the completed run
  over. An epoch counter is bumped before each request and re-checked after
  the copy, so a chunk cannot be filed against a request that changed
  underneath it, and an unanswered run times out after 3 s rather than wedging
  the page — the backend drops a scan when the sample under it is reloaded and
  does not say so.
- `WaveformView` gained `setEnvelope()`, drawn against a **fixed** full-scale
  range. An envelope that rescales itself cannot be read as a level, which is
  most of what it is for. It currently collapses stereo to the widest
  excursion of either channel; two stacked traces is roadmap 1.5.7 and the
  format no longer blocks it.
- The Link tab counts ENVELOPE_CHUNK, so the per-message table stays complete.
- The legacy `MSG_PREVIEW_REQ` / `MSG_WAVE_CHUNK` path stays for the record
  page and is unchanged.

### Added — Sample browser status strip, audition progress and pagination row

- The audition progress bar had no data source: the Daisy never reported
  playback position at all. It now emits position at a fifth of the meter rate
  — a progress bar does not need 20–50 Hz, and sharing the audition's existing
  send budget beats adding a second periodic sender. It reuses
  `MSG_SAMPLE_STATUS` state 1 with `sample_rate` carrying the *region* length,
  so the UI scales without a second message. This is the **read** position: it
  leads the audible one by the ring (~42 ms), which is invisible on a bar but
  makes it useless as a playhead.
- Status strip: directory and position in the listing on the left, card state
  on the right, tracked by a `storage_mounted` flag on the browser widget. It
  defaults to true, since the frontend cannot poll the slot — "unknown" and
  "present" are the same thing until `MSG_STORAGE_STATUS` says otherwise.
- Free space is **not** shown. The design's "SD 12.4 GB free" would have to be
  invented; neither `FileEntryWire` nor `StorageStatusMessage` carries
  capacity. The gap is recorded in `docs/roadmap.md` § 1.5.3 instead.
- Pagination spinner row (design 1b), deliberately not the modal busy overlay:
  pagination must not block the list, and rows already fetched stay usable
  while more load. It is polled from the UI task rather than created at each
  of the nine `pagination_in_progress` sites — several of those run on the
  UART task, and creating LVGL objects off the UI task is what froze the
  sample edit page.

### Added — Audition loop gap, sample-load progress, design 1b sample browser

- **Loop gap** rides on `SamplePlayIndexMessage`, *not* on `SampleMetadata`:
  it is a property of this audition rather than of the sample, so the caller
  decides. The browser passes 300 ms so a short file does not loop seamlessly
  and read as a drone; the editor passes 0 so the loop seam is heard exactly
  as it will play. The Daisy pushes silence into the ring at the rewind point
  rather than skipping the pass, so the gap is genuine silence and not an
  underrun — and it needs no SD read, which makes it free.
- **Load progress**: the Daisy emits `MSG_SAMPLE_STATUS` state `0x11` from
  inside the read loop, rate-limited to whole percent, with `frames_played`
  carrying the percentage. `0x11` is distinct from `0x10` (complete) so an
  older frontend ignores it rather than misreading a percentage as a frame
  count. The sender pumps the TX queue itself — it is 4 deep and nothing
  drains it from that context, so progress would otherwise be dropped.
- **Browser port to design 1b**: list 770×487, detail panel 474×521 with a
  filename headline, format and length rows, audition state and a progress
  bar. The three row-building sites in `wavex_file_browser` had drifted apart
  — different fonts, different selection colours, no duration at all — and now
  share one `fb_style_row` (54 px rows, green selection ring, dim directories,
  right-aligned duration), so the selection restyle cannot diverge from the
  initial build as it had.
- Two things deliberately **not** built: the design's "Data offset 44
  (aligned)" row, because `data_start` is carried by neither `FileEntryWire`
  nor `SampleMetadata` and inventing the one field that correlated exactly
  with the stutter would be worse than omitting it; and a waveform in the
  detail panel, because without an envelope cache a per-selection round trip
  would make scrolling unusable.

### Added — `SampleMetadata`: one authoritative record per sample

- Markers and gain applied to streaming audition only; `VoiceManager` ignored
  both, and the preview generator silently rendered the left channel. Those
  looked like three bugs but were one: there was no record for the playback
  and display paths to agree on, so each carried its own partial view.
- `SampleMetadata` (84 B, `MSG_SAMPLE_META` 0x3D) is owned by the Daisy and
  pushed on every change. `MSG_SAMPLE_META_REQ` (0x3E) asks for a resend, with
  id 0 meaning "every loaded sample" — which is how the frontend repopulates
  after its own restart without the backend tracking who has seen what.
- `MSG_SAMPLE_EDIT_SET` is now explicitly the **command** and the record is
  the **state**. That closes the gap where the backend clamped silently (it
  refuses loops under 256 frames and narrows out-of-order regions) while the
  UI kept displaying the request rather than the result. The edit page adopts
  any newer record, so a refused loop becomes visible instead of believed.
- Three consumers now read it: `OnNoteOn` fills `VoiceTriggerParams` from the
  record (every field it needed already existed; nothing was filling them), so
  a note-triggered voice plays the region the editor auditioned; the streaming
  reader derives its byte offsets through one `ApplyMetaToStreaming`; and
  `OnPreviewReq` takes its channel selection from `channel_mode` instead of a
  hard-coded left, with the 24-bit branch rewritten around a `read24` helper
  that had the same left-only assumption baked into its index arithmetic.
- `Resolve()` — sentinel expansion plus clamping — lives on the struct, so the
  rule is shared rather than reimplemented per consumer.

### Added — Sample edit page: real geometry, four markers, loop, gain

- The reported faults shared one root cause: `kSampleFrames` was hard-coded to
  48000, exactly one second at 48 kHz. That is why Start and End would not
  move past 1 s and why zoom appeared not to open out — it was already showing
  the whole "sample" it believed existed. Geometry now comes from the browse
  listing (rate, duration, channels, bits, size) via `SampleBrowserState`, so
  the page opens fully zoomed out with the region spanning the whole clip.
- New `MSG_SAMPLE_EDIT_SET` (0x3C) carries start, end, loop start, loop end, a
  loop flag and gain. The backend clamps and is the authority; it refuses a
  loop shorter than 256 frames, which would re-seek on every refill pass and
  starve the ring. `0` means "to the end" for `end_frame` and `loop_end`, so a
  frontend that does not know the file length can still send a region.
- Daisy: the refill reader caps at the region (or loop) end and rewinds to the
  loop point instead of the file start. Gain is a **saturating** q15 multiply
  on the converted block, written out rather than `arm_scale_q15` (not in this
  target's linked CMSIS set). Saturating deliberately: a wrapping multiply
  turns a hot sample into full-scale noise at the moment the user raises gain.
- UI: five parameters in four card slots, scrolled by `< Param` / `Param >` so
  the design's 305 px card pitch survives. Encoder steps scale to the
  *visible* span, not the whole sample, or a three-minute file would be
  unadjustable. Zoom anchors on the focused marker. Loop handles sit on the
  bottom edge so they never collide with S/E when the loop is at the region
  bounds.
- Sample loading shows the shared `ui_busy_overlay`, which is honest because
  the ESP32 is not blocked during a load — the Daisy does the SD work and
  answers over the link.
- Oversized samples are refused with both numbers on screen, checked against
  the allocator's **largest free block** rather than total free: extents are
  contiguous, so a fragmented pool with plenty of total space still cannot
  take a big sample.

### Added — Global Shift modifier for alternate softkey rows

- The sample edit page needs more operations than six softkeys hold.
  `UIPage::getShiftedSoftkeys()` opts a page in, `UINavigator` owns the state,
  and `BUTTON_SHIFT` is intercepted in `InputDispatcher` so no page can
  swallow the modifier by consuming `ButtonPress` for something else.
- **Latched, not held** — hold-and-press is awkward one-handed on a touch
  panel, and holding a key while turning the encoder is worse. **Sticky** — it
  clears after one shifted key fires, and on navigation, because a plain
  toggle gets left on and the next press does the wrong thing. **Inert rather
  than hidden** on pages with no alternate row, because a control that appears
  and disappears as you navigate is harder to learn than one that is always
  present and sometimes dim.
- Sample edit gets the first shifted row: Select / Loop / Gain / Save / Save
  As / Reset. All but Reset are disabled with their reason attached, since
  each needs protocol work that does not exist yet (`docs/roadmap.md` §
  1.5.1). Its unshifted row is Back / Audition / Zoom − / Zoom + / `< Param` /
  `Param >`, with Audition toggling to Stop like the browser and stopping on
  page exit — it used to play on under a page that no longer existed.
- Physical Shift still needs a key: keycode 4 maps to `BUTTON_SHIFT`, but the
  matrix mapping is a three-key stub, so the header chip is the only way in.

### Fixed — WAV duration overflow, blank diagnostics tabs, sample-edit freeze

- **WAV duration was silently wrong.** `(frames * 1000u)` is a 32-bit multiply
  and overflows above 4,294,967 frames — 97.4 s at 44.1 kHz. A 3:00 file
  wrapped to 82 s and longer files wrapped repeatedly, so the reported figure
  looked like a plausible duration rather than like garbage, which is why it
  survived. Moved to a shared `WaveX::Wav::DurationMs` that promotes the
  multiply, with tests straddling the wrap point at 44.1 and 48 kHz. Every
  existing WAV fixture is a few seconds long, which is exactly how this
  reached hardware.
- **Blank diagnostics tabs.** The page refreshed only the tab named by
  `active_tab`, but nothing updated that member when the tab bar was touched —
  `lv_tabview` switches pages itself. `active_tab` stayed at `TAB_SYSTEM` and
  the refresh timer kept updating a tab nobody was looking at. Touch and
  softkey now share one `setActiveTab()` path, which also refreshes
  immediately rather than waiting for the next 500 ms tick.
- **Sample edit page froze on Audition and zoom.** `handleWaveChunk` runs in
  the UART RX task and called `lv_chart`/`lv_label` directly — LVGL from a
  non-UI task with no lock. The callback now only fills the buffer and raises
  a flag; a 50 ms `lv_timer` draws on the UI task. Two things had to change
  with it: the preview buffer is allocated once at a fixed ceiling and never
  resized, because a reallocation while the RX task is mid-copy is a
  use-after-free where a torn value is merely one stale frame; and encoder
  movement is coalesced into a single request after 150 ms instead of one
  preview request per detent.
- **CPU tiles merged.** ESP32 CPU is one tile (busier core as the headline, a
  bar per core, one sparkline) and the freed slot became DAISY CPU with its
  own sparkline — `HeartbeatMessage` already carries it, so no protocol
  change. Its old spot on the Link tab became FRAMES/s as a rate.

### Fixed — Sample Browser scrolling responsiveness (ESP32)

- Scrolling was never waiting on the Daisy — file metadata is served from the
  cached browse response — but each encoder detent paid for ~1 KiB of
  INFO-level logging pushed synchronously through the 115200-baud console
  (~100 ms per detent, much of it under the LVGL lock). `ESP_LOGx` output now
  goes through a non-blocking ring buffer (`main/log_ring`, mirroring the
  Daisy's `comm/log_ring`): writers append and never block, a lowest-priority
  task drains to the console, and on overflow the oldest bytes are dropped and
  counted, with gaps marked inline.
- Scroll-path log messages dropped from INFO to DEBUG (one INFO line per
  selection change remains). This includes the PCNT task's per-poll delta log,
  which fired every 2 ms while a knob turned.
- The PCNT1 detent accumulator previously posted one step and then reset to
  zero, discarding every count beyond the first detent per 32 ms poll window —
  fast turns lost most of their steps. It now consumes whole detents
  (`WAVEX_PCNT1_COUNTS_PER_DETENT` = 4, PEC11R 4x quadrature), carries the
  remainder, and posts the full detent count in one event.
- Moving the file-browser selection within the visible page now restyles the
  highlight in place; the destroy-and-recreate rebuild of all visible list
  buttons only runs when the viewport actually scrolls (or the entry list
  changes).

### Changed — Diagnostics page rebuilt as a five-tab layout

- Replaces three static text columns (roughly 90% empty space, every figure a
  since-boot total) with an `lv_tabview`: System / Audio / Link / Storage /
  MIDI, following `docs/ui-diagnostics-spec.md` and the WaveX Wireframes v2
  card anatomy (305x226 cards, 273x14 gauges).
- **System** shows eight cards from sources the ESP32 already has: CPU per
  core, internal heap, PSRAM, LVGL pool with fragmentation, task count, uptime
  and minimum-free-heap watermark. Gauges carry a per-card warning threshold
  rather than one blanket 85% rule, because on several of these a full bar is
  the healthy state.
- **Link** shows link state with heartbeat age, Daisy CPU (avg/min/max, the
  only backend figure `HeartbeatMessage` already carries), packet totals and
  error counts, plus a scrollable per-message-type table driven straight from
  `wavex_packet_stats_t` — 19 message types with no new plumbing.
- **Audio**, **Storage** and **MIDI** state what they are waiting for instead
  of rendering invented numbers: those figures live on the Daisy and do not
  cross the link until `MSG_DIAG_PUSH` exists.
- Softkeys are now Back / Tab < / Tab > / Freeze / — / Samples. **Freeze**
  holds the last values so a transient can actually be read; during the August
  audition debugging, values routinely changed faster than they could be
  noted.
- The sampling timer no longer formats display text. It samples the CPU
  counters (which need a steady cadence to mean anything) and flags the UI;
  each tab reads its own sources on the UI task when it is the visible one, so
  hidden tabs cost nothing.

### Changed — ESP32 links against Picolibc instead of Newlib

- `CONFIG_LIBC_PICOLIBC=y`. Picolibc has been selectable since ESP-IDF v5.0
  and becomes the default in v6.0, so this is available on the pinned v5.5
  toolchain today and removes one more difference from a future 6.x baseline.
- Measured on this project, not quoted from the vendor benchmark: the app
  image drops from 912,992 to 884,624 bytes, a 27.7 KiB (3.1%) saving. That is
  well short of the ~20% Espressif reports because their figure comes from a
  stdio-dominated microbenchmark, whereas this image is mostly LVGL and
  application code. The flash saving is therefore incidental — the reason to
  do it is the per-task stack and heap-allocation overhead on stdio paths,
  which is a runtime property this build cannot show and which wants
  confirming on hardware against `display_manager`'s DMA-heap telemetry.
- Safe for this project, checked rather than assumed: nothing in WaveX touches
  `struct _reent` or redirects `stdin`/`stdout`/`stderr` per task (the two
  documented `LIBC_PICOLIBC_NEWLIB_COMPATIBILITY` limitations), and no
  prebuilt archive in the dependency tree targets RISC-V — the NemaGFX
  libraries are ARM Cortex-M builds and the zl38063 blob is codec firmware,
  neither of which links on ESP32-P4. Revert with `CONFIG_LIBC_NEWLIB=y`.
- Note the project was on full Newlib, not newlib-nano, which is the
  comparison where Picolibc has the most room to help.

### Changed — ESP32 encoders move to the pulse_cnt driver

- `pcnt_task` now uses `driver/pulse_cnt.h` instead of the legacy
  `driver/pcnt.h`, which ESP-IDF removed in v6.0 along with the ADC, DAC, I2S,
  Timer Group, MCPWM, RMT, temperature-sensor and sigma-delta legacy drivers.
  The replacement API exists from IDF v5.0, so this builds on the pinned v5.5
  toolchain today and removes the project's only hard blocker to a future 6.x
  upgrade (a full sweep of the removed 6.0 headers and symbols found no other
  use, in WaveX sources or in resolved components).
- Units and channels are opaque handles rather than fixed hardware indices, so
  `WAVEX_ENCODER_PCNT_UNIT` / `WAVEX_PCNT1_UNIT` are now WaveX logical indices
  (0/1) into this module's own table, and the `*_CH_A` / `*_CH_B` macros are
  gone — the driver allocates both quadrature channels from the unit handle,
  so there was no longer anything for them to select.
- Quadrature decoding is preserved exactly: each channel counts both edges of
  one signal and takes direction from the other's level, reproducing the
  legacy pos/neg + lctrl/hctrl matrix. Glitch filtering moves from a raw APB
  cycle count to `pcnt_unit_set_glitch_filter()`'s nanoseconds, so
  `WAVEX_ENCODER_FILTER_NS` / `WAVEX_PCNT1_FILTER_NS` (10 µs, the previous 800
  cycles at an assumed 80 MHz APB) are the new source of truth. **The
  converted filter width is the one behavioural change and wants confirming
  against real encoders.**
- Polling cadence, delta accumulation, counter-clear-on-change and the public
  entry points are unchanged, so `ui_task` and `wavex_application` call sites
  are untouched.

### Fixed — SD bring-up, driver-link leak, and remount retries

- `TrySpeed()` ran `f_mount(nullptr, ...)` and `HAL_SD_DeInit()` on every
  attempt including the first, de-initializing a peripheral that had never
  been brought up. `HAL_SD_DeInit()` invokes `HAL_SD_MspDeInit`, releasing
  clocks and GPIOs that libDaisy configures only from `HAL_SD_MspInit` inside
  `HAL_SD_Init` — which does not run until first disk access. No card would
  mount at any speed. Teardown is now gated on the peripheral actually having
  been brought up, so boot follows the sequence that worked before negotiation
  existed.
- `FatFSInterface::Init()` was called per attempt. It calls
  `FATFS_LinkDriver()`, which claims a slot in a fixed table of `_VOLUMES` (2)
  and is not idempotent, so the third speed always failed with "FatFS link
  failed". The driver is linked exactly once; the link is independent of the
  mount.
- A failed remount is retried every 2 s instead of being abandoned until the
  card is physically reseated — a card can report ready before it is readable.
- Mount attempts now log card type and capacity, and name the FatFS result
  (`FR_NO_FILESYSTEM` calls out exFAT, which this build cannot read).

### Fixed — Resampler phase continuity across chunk boundaries

- `LinearResampleFrames()` restarted at phase 0 on every call and stopped one
  frame short of its input, which is right for a self-contained buffer and
  wrong for successive chunks of one continuous stream: each boundary
  discarded up to a frame and jumped the fractional phase. Measured at one
  lost frame per chunk (4410 frames fed as 30 chunks produced 4770 output
  frames where 4800 is correct), i.e. a discontinuity every ~24 ms — roughly
  42 Hz, audible as warble.
- Added `ResampleStreamInterleaved()`, which carries the phase and one history
  frame per channel so the first output of a chunk interpolates against the
  last input of the previous one. Covered by four new tests pinning chunked
  output against whole-buffer output, total-output accounting, per-channel
  history for stereo and 8-channel, and state reset.

### Added — Audition exits automatically when storage goes away

- Ejecting the card, or exhausting SD read recovery, now tells the frontend
  via `Comm::NotifyStorageLost()`: a `MSG_SAMPLE_STOP_RESP` so the UI leaves
  audition mode, and an empty `MSG_BROWSE_RESP` so the browser clears its
  listing. Previously the Daisy fell silent while the ESP32 kept showing
  "Playing" over a file list it could no longer open. Both reuse existing
  message shapes, so no protocol change and no version bump.
- Sent on ejection even when nothing is playing, since the listing refers to
  files that are no longer reachable.
- ESP32: an empty browse response now clears the list. `loaded_entries` is
  reset only by `refresh_file_list()`, so an *unsolicited* empty response
  re-adopted the stale count and left the old files on screen — and with
  `current_page` non-zero it did not even mark a UI update.

### Changed — Audition telemetry

- Removed the per-pump `Transferred N frames` logging (96% of log volume
  during playback), the per-pass pre-buffer progress line, and the
  per-100-reads `SD I/O Stats` line that duplicated `SD PERF` and still
  printed ticks labelled as milliseconds.
- Added `RING: low_water`, the lowest ring occupancy seen per interval,
  sampled in the audio callback. Zero underruns only proves the ring never
  reached empty; it says nothing about how close it came, and a dip toward
  empty is audible well before zero.
- `WAV open:` now reports `data_start` with its frame and sector remainders.
  This identified the difference between files that stutter and files that do
  not: `data_start % 4 == 2` stutters, `== 0` does not.
- Fixed `SD PERF` KB/s integer truncation, which read about 3% low.

### Added — Sample browser responds to card insertion

- New `MSG_STORAGE_STATUS` (0x39, backend → frontend, unsolicited) reports the
  SD card mounting or being lost. The frontend has no view of the card slot
  and cannot poll for this, so insertion was previously invisible: the browser
  only re-listed when the user left the page and came back.
- The file browser subscribes to it and re-lists its current path when a card
  appears, so swapping cards while the browser is open now works without
  leaving the menu.
- Sent on successful (re)mount and alongside the existing loss notification.

### Fixed — Boot-time UART framing error reported as a fault

- `0x0004` is `HAL_UART_ERROR_FE`. Until the ESP32 boots and drives its UART
  pin, the Daisy's RX line is undriven, so the receiver sees a start bit with
  no valid stop bit. The Daisy is up long before the ESP32 finishes ESP-IDF,
  LVGL and display init, so exactly one framing error at boot is expected. It
  is now reported as such before the first frame arrives, and error bits are
  named rather than printed as a bare hex code. The DMA reset still runs — it
  is the right response, just not an incident.

### Fixed — SD remount after card insertion

- `SD_initialize()` (libDaisy `sd_diskio.c:106`) leaves its `Stat` static
  unchanged when `BSP_SD_Init()` fails, so a failed re-init returned the stale
  "ready" status from boot. FatFS then skipped its `STA_NOINIT` check and read
  from an uninitialized peripheral, making every bus clock report
  `FR_DISK_ERR` while the real failure stayed invisible. The card is now
  brought up explicitly with `HAL_SD_Init()` +
  `HAL_SD_ConfigWideBusOperation()`, checked, and logged with the HAL error
  and card state on failure.
- Added a 200 ms settle delay after insertion: card-detect closes before the
  card is electrically ready, and the debounce covers switch bounce, not
  power-up.

### Added — UART link instrumentation

- `WAVEX_DAISY_UART_PERF_DEBUG` (default 0) reports per-interval link cost:
  call count, total/avg/max microseconds spent in `UartLinkProcess()`, the
  percentage of the interval that represents, RX/TX bytes and frames, and
  error deltas. `total_us` is the figure that answers whether the link
  competes with the audio ring refill — nothing previously measured it.
  Accumulators reset on read, so each line describes its own interval.
- Added RX/TX byte counters to the link stats.

### Added — docs/backlog.md

- New home for unscheduled work, kept out of `roadmap.md` so phase gates stay
  readable. Each entry records why the item is not urgent, so the reasoning
  can be re-checked rather than re-derived. Seeded with the runtime-tunable
  logging bitmask, the SPI-link question (with the measurements arguing
  against it for now), the non-frame-aligned WAV `data` chunk finding, and the
  open SD remount verification.

### Added — UI design constraints brief

- New `docs/ui-design-constraints.md`: a one-page, paste-ready brief for
  design passes (Claude Design or human), with every claim sourced to code —
  1280×720 landscape (720×1280 panel, software-rotated), LVGL 9.4 at RGB565,
  75 px header + 100 px six-softkey bar leaving a 1280×545 content area,
  Montserrat-only typography at the eight compiled-in sizes, the existing dark
  palette, the 20-line-strip rendering budget that rules out large animated
  regions, the enabled widget inventory, and encoder-first input.
- `ui-architecture.md` re-verified against code and updated: hardware summary
  added, dead `.cursor/rules` reference corrected (untracked local file, not
  shared truth).
- Backlog: recorded a GT911 touch-range mismatch found during the audit —
  `x_max=800, y_max=480` configured against a 720×1280 panel; flagged for
  corner-tap verification rather than a blind fix.

### Added — Off-host UI preview harness (tools/ui_preview)

- Compiles the same vendored LVGL 9.4 the firmware uses for the host and
  renders WaveX screens to BMP at the logical 1280×720 — same fonts, palette
  and chrome geometry as the device, no hardware or serial dump needed.
  Renders a replica of the current diagnostics page plus proposed tabbed
  diagnostics and sample-browser designs, for iterating with design tools.
- These are previews for design work, not captures of the firmware pages
  (those depend on ESP-IDF services; compiling them against the existing test
  mocks is the natural next step).

### Added — On-device screenshots over serial (debug builds)

- `WAVEX_ESP_SCREENSHOT_DEBUG` (follows `WAVEX_DEBUG_LOGGING_ENABLED`, this
  codebase's debug/release switch — the ESP32 compiles `OPTIMIZATION_PERF`
  even day-to-day, so the compiler's notion of a debug build would never
  fire): a listener task watches the console UART for `WAVEX-SCREENSHOT`, the
  UI task captures the active LVGL screen into PSRAM under the LVGL lock
  (`lv_snapshot`, now enabled in sdkconfig), and the listener prints it as
  RLE+base64 RGB565 between markers — so the UI never blocks on the
  seconds-long 115200-baud dump.
- `scripts/esp32_screenshot.py` triggers a capture and decodes to PNG with CRC
  verification. By default it writes the trigger to the tty and harvests the
  dump from `logs/esp32.log`, so it coexists with the running serial logger;
  `--direct` reads the port when no logger holds it. Decoder round-trip
  verified against a synthetic dump.

### Added — WaveX Wireframes v2 rendered in LVGL

- `tools/ui_preview` now implements all seven screens from the Claude Design
  project *WaveX Wireframes v2* using that design's own coordinates, colours
  and sample content: Diagnostics System/Audio/Link/Storage/MIDI, the refined
  sample browser, and a new sample-edit screen. Renders are pixel-true at
  1280×720 with the device's fonts, so they can be compared against the
  wireframe directly and reused as the reference for the firmware port.
- Two design rules are encoded rather than approximated: gauge fills only turn
  orange at a real warning threshold (a full pre-buffer or plenty of free
  space stays green — high is not universally bad), and cards omit the gauge
  entirely when the metric has no budget, so there are no empty tracks.

### Added — Diagnostics page specification

- New `docs/ui-diagnostics-spec.md`: tab-by-tab content for the diagnostics
  screen (System / Audio / Link / Storage / MIDI), each stat marked as already
  available on the ESP32, present on the Daisy but needing a wire message, or
  needing new instrumentation — plus the reason each figure earns its place,
  drawn from the August 2026 audition debugging where none of the numbers that
  actually identified faults were on the page.
- Specifies `MSG_DIAG_SUBSCRIBE`/`MSG_DIAG_PUSH` (94 bytes, fits
  `PKT_SIZE_128`, ~188 B/s at 2 Hz) as the single addition that unblocks most
  of the content, and two presentation rules: per-interval counters that reset
  on read, and sparklines over bare numbers.

### Added — Firmware flash and serial log workflow

- Added `make flash-all` to stop serial loggers, flash Daisy and ESP32 in
  parallel, wait for both operations, and restart logging with the result
  status preserved.
- Added canonical `make start-logs` and `make stop-logs` targets with
  configurable log rotation (`LOG_KEEP`, default 4); the existing `logs-start`
  and `logs-stop` names remain compatible aliases.
- Log rotation now copies and truncates the primary `.log` files in place,
  preserving their inodes for existing `tail -f` sessions.

### Added — Daisy development and audition tooling

- Added software-triggered Daisy DFU entry (`make daisy-flash-auto`), serial
  logging with reconnect support (`make logs-start` / `make logs-stop`), and
  USB serial-device discovery helpers.
- Added CodeGraph configuration for focused repository indexing and installed
  `vim-tiny` in the devcontainer image.

### Fixed — SD read failures now recover instead of killing playback

- A failed streaming read had no recovery path: `refill_sd_buffer()` returned
  `false` on every subsequent pump forever, so audio stopped permanently and
  only stopping and re-triggering the audition by hand brought it back. FatFS
  latches a disk error into the `FIL`, after which every `f_read` fails
  immediately and nothing short of a fresh `f_open` clears it — which is
  exactly what the manual workaround was doing. The engine now performs that
  reopen automatically, resuming from the current byte offset, capped at 5
  recoveries per file so a genuinely dead card ends playback cleanly instead
  of reopening forever.

### Added — SD card hot-swap, and auto-format disabled by default

- `SdSdio::Poll()` watches the card-detect pin (debounced 250 ms) and handles
  hot-swap: unmount on removal, remount with a fresh bus-clock negotiation on
  insertion, so a different card can be swapped in without a reboot. A new
  card renegotiates from the configured start rather than inheriting the
  previous card's rate. Playback stops cleanly on removal instead of failing
  reads against a card that is physically gone.
- **`WAVEX_DAISY_SD_AUTO_FORMAT` added, defaulting to 0, and `main()` no
  longer passes `true`.** FatFS reports `FR_NO_FILESYSTEM` for a card whose
  boot sector could not be *read*, not only for one that has no filesystem —
  and read corruption is a demonstrated failure mode here (SDMMC data CRC
  errors). The previous unconditional `auto_format = true` meant a single
  corrupted boot-sector read could erase a user's card.
- Added per-interval SD throughput and latency reporting under
  `WAVEX_DAISY_SD_DEBUG` (`SD PERF:` — KB/s, read count, avg/min/max latency,
  and the negotiated bus clock). Accumulators reset on read so each report
  describes its own interval, and rates use the measured `dt` rather than the
  nominal 5 s.

### Added — SD bus clock negotiation

- `SdSdio::InitAndMount()` now starts at `WAVEX_DAISY_SD_CARD_SPEED` and steps
  down one bus clock at a time until the card both mounts and reads, so a card
  or harness that cannot hold the configured rate lands on the fastest rate it
  can instead of failing. Each candidate is proven with a real directory read,
  since a mount that succeeds but cannot be read is exactly what a marginal
  clock looks like.
- Added `SdSdio::DowngradeSpeed()`, invoked from the streaming recovery path
  when `HAL_SD_GetError()` reports `SDMMC_ERROR_DATA_CRC_FAIL`. Marginal
  timing only shows up after sustained transfer, so a boot probe cannot catch
  it; reopening at the same clock would just fail again. Restricted to CRC:
  timeouts and absent cards are not fixed by going slower.
- The default start moves from STANDARD (25 MHz) to FAST (50 MHz), which
  negotiation makes safe. Watch for `SD: negotiated DOWN` or `SD: downgrading`
  — either means that board is not holding the configured rate.

### Fixed — Failed SD reads no longer spin the main loop

- After a read failure the pump retried as fast as the loop ran — measured at
  ~40,000 failed reads per second, each returning in ~8 µs — burning the main
  loop and flooding the log, when a poisoned `FIL` cannot succeed until it is
  reopened. Retries now back off 20 ms, well inside the ring's ~42 ms of
  headroom, so a transient error costs no audio if the next attempt succeeds.
- The failure line now reports `HAL_SD_GetError()` and the card state
  alongside the FatFS code, since `FR_DISK_ERR` only means "disk_read said no"
  and says nothing about why the SDMMC layer refused.

### Fixed — Silent SD read failures

- A failing `f_read` in the streaming refill was invisible: the error log sat
  behind `WAVEX_DAISY_SD_DEBUG`, and `s_io_duration` was recorded before the
  error check while `s_io_count++` came after it. A card that stopped
  responding therefore presented as "count frozen, last still changing" with
  no error anywhere — audio stopped while the log looked healthy. Read
  failures are now logged unconditionally (rate-limited to 1/s) with the FatFS
  result code, counted separately from successful reads, and surfaced in the
  periodic stats.
- `WAVEX_DAISY_SD_DEBUG` and `WAVEX_DAISY_STREAM_DEBUG` temporarily default to
  1 to exercise the non-blocking log ring under playback load. Both revert to
  0 once confirmed.

### Added — Loop-point and output-level telemetry

- The WAV loop point (EOF rewind) is now logged unconditionally with its
  period and `f_lseek` duration. It previously sat behind
  `WAVEX_DAISY_SD_DEBUG`, and `f_lseek` falls outside the timer that wraps
  only `f_read`, so a file looping — and any cost of doing so — was invisible
  in `I/O Stats`. It fires once per pass through the file, so it cannot spam.
- The periodic stats now include output peak/RMS, separating a healthy audio
  clock that is emitting silence (a data problem) from one whose output never
  reaches the ear (codec, SAI, or analog).

### Fixed — SDMMC interrupt outranked audio

- `SDMMC1_IRQn` ran at priority 0 (installed by libDaisy `per/sdmmc.cpp:84`),
  above the audio SAI DMA at 5, inverting the architecture.md §7.1.5 rule that
  audio is highest. SD init runs before the priority block in `main()`, so
  nothing had corrected it and every SD transfer's interrupt could preempt the
  audio callback. Now set to 8 — below audio, above the SPI link. Safe to
  demote: SDMMC1 moves data through its own IDMA, so this IRQ only signals
  completion.
- The periodic stats line now carries `now`/`dt`/`blocks`/`cpu`/`logdrop`.
  `blocks` counts audio callbacks, which the SAI DMA drives independently of
  the main loop, so it distinguishes a starved ring from a callback that
  stopped running — the latter reports no underrun at all, since underruns are
  only detected inside the callback.

### Fixed — SD card speed configuration

- `WAVEX_DAISY_SD_CARD_SPEED` documented three mutually contradictory sets of
  clock figures (20/40 MHz in one comment, 12.5/25 MHz in another, neither
  matching libDaisy). Replaced with values derived from the clock tree:
  `SDMMC_CK = sdmmc_ker_ck / (2 x ClockDiv)` with `sdmmc_ker_ck = PLL2R = 200
  MHz`, giving 400 kHz / 12.5 / 25 / 50 / 100 MHz. The speed itself is
  unchanged (STANDARD, 25 MHz).
- Setting 4 (VERY_FAST) was selectable but unreachable: the switch in
  `sd_sdio.cpp` had no case for it and fell through to `default: STANDARD`,
  and the `speed_names[]` log array had only four entries, so that setting
  would also have read out of bounds. Both fixed, with a `static_assert`
  binding the array to the macro's range.
- Documented that raising this setting yields roughly 10%, not 2x: most of an
  8 KiB read is command and card-state polling overhead in libDaisy's
  `SD_read()`, not transfer time.

### Fixed — Logging no longer stalls the audio ring refill

- Daisy logging now goes through a non-blocking ring buffer
  (`src/comm/log_ring.h`) drained one USB packet per main-loop pass, replacing
  `DaisySeed::PrintLine`. libDaisy's `Logger` latches into blocking mode after
  two successful packets (`hid/logger.cpp:73`) and then spins unbounded —
  `while(false == impl_.Transmit(...)) {}`, no timeout — waiting for the USB
  host to drain the CDC endpoint. This happens even with `StartLog(false)`.
  Since the main loop is the only thing refilling the audio ring, every log
  line was an unbounded stall bounded only by how fast the host read the port:
  the root cause behind the audition underruns, and why each reduction in log
  volume improved audio. Overflow now drops the oldest bytes and counts them
  (`WaveX::Log::DroppedBytes()`) instead of ever blocking audio.

### Added — Resampler test coverage

- Extracted the streaming linear resampler from `audio_engine.cpp` into
  header-only, HAL-free `src/audio/linear_resampler.hpp` and added 12 host
  tests. It had no coverage while being the subject of three playback-stall
  fixes, all edge cases in how many frames a pass may consume or produce.
- The per-channel core now reads through a stride, so the per-channel
  de-interleave copy (and the scratch buffer it required) is gone — one fewer
  full pass over each chunk. Mono, stereo and the Stage B 8-channel layout all
  run through the same core, and callers may drive one channel at a time.
- Arithmetic is bit-identical to the CMSIS `arm_linear_interp_q15` it
  replaces, pinned by test. Retires that function's packed 12.20 index, whose
  sign bit capped a usable source at 2047 frames and silently returned the
  first sample for every position past it (latent — callers were bounded below
  that by ring capacity).
- Testing surfaced a pre-existing quirk, preserved deliberately and now
  pinned: the interpolator weights sum to 2^20-1 rather than 2^20, so every
  output is 1 LSB low and unity-ratio resampling is not bit-transparent. ~-120
  dBFS; worth correcting when the polyphase rewrite rebuilds the weights
  anyway.

### Fixed — Audition underruns from diagnostic logging

- Rate-limited the ring-buffer underrun log to one line per second with an
  episode count. It logged once per underrun episode, which under intermittent
  starvation meant a blocking USB CDC write every few main-loop passes — 13k+
  lines in a single audition — stealing the main-loop time the ring refill
  needs. The logging deepened the starvation it was reporting.
- Inverted the periodic stats throttle: report every interval while playing
  and every 10th when idle. Throttling during playback produced no stats at
  all for any audition shorter than 50 s — no data exactly when the ring is
  under load.
- Hoisted `System::GetTickFreq()` out of the per-pump I/O timing path; it
  reaches `HAL_RCC_GetSysClockFreq()`, which recomputes the PLL tree in
  floating point.

### Fixed — Daisy sample audition

- Prevented non-48 kHz sample prebuffering from spinning when only one frame
  remains, allowing playback to proceed instead of stalling silently.
- Fixed the matching stall in the streaming path: a 1-frame SD-slot tail
  cannot be resampled (the linear resampler needs ≥2 input frames), and the
  skip-without-consume retry then re-requested the same frame forever —
  playback of non-48 kHz files froze into permanent underrun after ~15 s. The
  1-frame tail is now retired with the slot. Both stalls date to the
  2026-07-03 pair `bb3f2cb` (engine 44.1 → 48 kHz, so 44.1 kHz files began
  resampling at all) + `db0b626` (Finding 6 made resample-failure paths skip
  without consuming); needs a hardware listen test.
- Raised the LONG I/O log threshold to 10 ms and report the periodic
  I/O/stream stats only every 10th interval while a sample is playing — a
  normal resampling pump costs 1.7–5 ms, so the previous 1 ms threshold logged
  every pump and the blocking USB CDC writes starved the ring-buffer refill,
  causing the very underruns being reported.
- Corrected Daisy I/O timing diagnostics to use microseconds and put the
  stream-state telemetry behind `WAVEX_DAISY_STREAM_DEBUG` (off by default)
  rather than deleting it, since resample-path stalls are invisible without
  it.
- Fixed bogus `LONG I/O: 4273494187 us` readings: the measurement subtracted
  two `System::GetUs()` values, but that counter wraps at 2^32/200 = 21474836
  (not a power of two), so any pump spanning the ~21.5 s wrap produced
  garbage. Timing now subtracts raw `GetTick()` values, which wrap exactly at
  2^32, and converts once via `GetTickFreq()`.

### Fixed — DMA and memory allocation

- Daisy UART4 now uses simultaneous non-blocking DMA: continuous circular RX
  on DMA1 Stream 5 and asynchronous TX on DMA2 Stream 4. A WaveX-owned HAL
  transport bypasses libDaisy v8.1.0's single-operation UART scheduler; only
  one in-flight TX frame occupies D2 DMA RAM while the queue remains in AXI
  SRAM. UART RX position handling is placed in ITCM and all three IRQs remain
  below audio.
- SDRAM failure now disables sample-RAM operations instead of leaving an
  allocator pointed at unavailable memory. The centralized layout gives the
  sample allocator 60 MiB and reserves 4 MiB for offline render scratch.
- The small-sample slab reservation is reduced from an unreachable 4 MiB to
  256 KiB, and statistics now report the whole reserved slab arena rather than
  only lazily formatted pages.
- Replaced the Daisy loaded-sample `std::vector` with a fixed 32-entry
  registry so sample loads do not grow or fragment the bare-metal heap. The
  registry retires its least recently loaded entry when it runs out of slots
  or when the sample arena cannot fit an incoming load, so auditioning is no
  longer capped at 32 loads per boot and no longer strands SDRAM the browser
  can never reclaim (it allocates a fresh `sample_id` per audition).
  Re-loading an existing id now moves that entry to the newest slot, keeping
  the "most recently loaded sample" that note playback and preview select
  correct.
- Added a copied-at-boot ITCM section, a 30 KiB D2 DMA link-time ceiling, a
  DTCM static-data ceiling that preserves 64 KiB for stacks, and ESP32
  capability-specific internal/PSRAM DMA heap telemetry around display
  initialization.

### Fixed — ESP32 CPU usage diagnostics

- The diagnostics page reported a constant `Total=100.0% Core0=100.0%
  Core1=100.0%`, which was a parsing artifact rather than a measurement.
  FreeRTOS pads task names with spaces to `configMAX_TASK_NAME_LEN-1`, so the
  run-time-stats field reads `"IDLE0          "` and never matched
  `strcmp(name, "IDLE0")`; both idle deltas stayed zero and every sample
  computed `100 - 0`. Trailing padding is now trimmed before comparison.
- Per-core usage divided one core's idle time by the run-time total summed
  across BOTH cores, halving every idle fraction — a fully idle system would
  have read 50%, never 0%. The denominator is now per-core.

### Fixed — Daisy→ESP32 UART duplicate frames

- The TX pump re-sent an already-delivered frame whenever its DMA completion
  landed between the result poll and the busy check: the completed head entry
  was never retired, went out again with the same sequence number (the ESP32's
  steady `RX seq=N dropped (duplicate), expected=N+1` warnings, ~2–4% of
  frames), and `StartTransmit()` silently zeroed the un-taken success result.
  The in-flight gate now runs first, so a taken result is always final. Any
  remaining retransmit (the deliberate retry-after-failure policy) now logs
  `UART TX resend seq=N`.
- A UART receive error (PE/FE/NE/ORE) no longer fails the in-flight transmit:
  the old handler marked the TX failed on any error and cleared the busy flag
  while TX DMA could still be running, allowing the next send to `memcpy` into
  the DMA buffer mid-transfer. TX is now only failed when the HAL actually
  aborted it (gState left `BUSY_TX`). Latent on current hardware — the error
  path has never been observed to fire — but it was a real corruption window.

### Docs

- `architecture.md` §4.2: recorded the "Why bare-metal, not an RTOS" decision
  for the Daisy backend — the audio DMA clock is the timebase (sequencer
  events counted in audio frames, phase-locked to the callback), the workload
  is a two-level foreground/background split, hand-off is lock-free (the
  callback never blocks on a mutex), and the real timing risk is callback CPU
  budget, which an RTOS would only worsen. Cross-linked from §5.1.

### Added — Instrument model core (Phase 2.5 stage 1)

- `firmware/daisy/src/audio/instrument.hpp` per `instrument-model.md` §2-3:
  the E-mu-lineage `Zone` / `Instrument` / `InstrumentBank` keymap model and
  `ResolveNoteOn()`, which turns an incoming note into up to
  `kMaxLayerTriggers` `VoiceTriggerParams` ready for `VoiceManager::Trigger`.
  HAL-free — sample bytes are looked up through a caller-supplied
  `SampleResolver` (function pointer + context, no `std::function`), so zone
  key/velocity matching, velocity switch/layer/crossfade, coarse+fine tuning
  fold (`TuneRatio` → `pitch_ratio_mul`), zone gain (→ `gain_mul`), choke
  group, region/loop, and drum-vs-keyboard note handling are all testable
  without SDRAM or the audio HAL. A kit is a drum-mode instrument
  (`instrument-model.md` §8), so the Phase 2 sequencer's per-track sample
  lookup resolves through exactly this path once wired.
- 18 host tests (`instrument_test.cpp`): range matching, velocity
  switch/layer, layer cap, unresolved-sample skip, drum root-forcing,
  tune/gain/region flow-through, both crossfade directions, and bank slot
  routing. Host tests green; `instrument.hpp` ARM-compiles clean.
- Not yet wired: the sample table that populates a `SampleResolver` from
  loaded WAVs (stage 4) and the callback note path calling `ResolveNoteOn`
  (replaces the item-8 stopgap) land next, together enabling audible
  sequencer/kit playback.

### Added — Voice manager extensions for the instrument model (Phase 2.5 stage 2)

- `voice_manager.hpp` per `instrument-model.md` §3/§10: `Voice` gains `slot`
  and `choke_group`; `VoiceTriggerParams` gains `slot`, `choke_group`, and the
  identity-default multipliers `gain_mul` / `pitch_ratio_mul` (so the
  instrument layer can fold in zone gain and coarse/fine/scale tuning without
  re-deriving the base velocity/pitch). `VoiceManager::Choke(group,
  fast_release_s)` mutually-excludes a choke group (open/closed hat) via a
  forced fast release; `StopSlot(slot)` hard-stops only one slot's voices (so
  rebinding one instrument slot doesn't cut the others). `Trigger()` applies
  choke before allocating so a voice can't choke itself.
- `envelope.hpp`: `SetReleaseTime()` (reconfigure release only, for choke).
- 6 new host tests (gain/pitch multipliers, slot+choke storage, choke cuts
  same-group / spares other groups, StopSlot scoping). Host tests green and
  the Daisy ARM firmware links clean.

### Added — Sequencer message dispatch + engine forwarding (Phase 2 wiring)

- `daisy_inter_mcu_message_handlers.cpp` now routes `MSG_SEQ_TRANSPORT`,
  `MSG_SEQ_PATTERN_OP`, `MSG_MIDI_CLOCK_EVENT`, and `MSG_MIDI_CC` (with
  payload-size validation) to new `AudioEngine::OnSeqTransport` /
  `OnSeqPatternOp` / `OnMidiClockEvent` / `OnMidiCc` hooks. `audio_engine.cpp`
  implements them as **real forwarding** to an engine-owned
  `SequencerTransport` (not log-only stubs — the C1 lesson).
- 5 new dispatch host tests (`message_dispatch_test.cpp`, driving the real
  dispatcher against recording mocks) pin each routed type to its subsystem
  call plus truncated-payload rejection, so a handler can't silently regress
  to a stub.
- **Deliberately deferred to the next stage** (documented at the
  `s_seq_transport` declaration): the transport is mutated only from main-loop
  message context and is **not yet driven from the audio callback**. Advancing
  the scheduler from the 1 kHz control tick and turning its `TriggerEvent`s
  into voice triggers needs the double-buffered edit-between-steps discipline
  (`sequencer.md` §4) and a track→sample kit mapping (instrument model, Phase
  2.5). Until then the transport accumulates fully unit-tested state but does
  not yet produce audio.

### Added — Sequencer transport controller (host-tested glue)

- `firmware/daisy/src/sequencer/sequencer_transport.hpp`: `SequencerTransport`
  binds the two engine cores (`SequencerScheduler` + `TempoFollower`) to the
  Phase 2 wire messages. HAL-free and host-tested; it is the layer the audio
  callback will drive (`Tick()`) and the dispatcher will feed (`Apply*`/
  `OnMidi*`), keeping all of that logic testable before touching
  `audio_engine.cpp`. - `ApplyPatternOp` maps every `SeqPatternOpCode` onto
  the `Pattern` model with wire-untrusted bounds checks (out-of-range
  track/step is a silent no-op) and value clamping (velocity ≤127, probability
  ≤100, swing 50–75, length 1–64). Param-lock set overwrites in place / evicts
  oldest. - `ApplyTransport` handles play/stop/continue, tempo, and clock
  source. Internal mode starts immediately; MIDI mode **arms** and starts the
  scheduler on MIDI START so sequencer step 0 aligns to the master downbeat.
  `Tick()` in MIDI mode syncs the scheduler tempo to the follower's
  servo-corrected instantaneous BPM each tick. - `BuildPlayhead()` produces
  the coalesced `SeqPlayheadMessage`.
- Small additive core support: `TempoFollower::InstantaneousBpm()` (raw
  estimate × phase-servo trim, factored via a new `CurrentTrim()` helper), and
  `SequencerScheduler::PlayheadStep()`/`PlayheadLoop()` (track-0 grid
  crossings define the global playhead).
- 19 new host tests (`sequencer_transport_test.cpp`): pattern-op edits +
  clamping + bounds, internal transport timing, tempo from wire, MIDI
  arm→START→lock→tempo-track→STOP, playhead, MIDI-CC forwarding.

### Added — Phase 2 sequencer / transport / MIDI-clock protocol messages

- `firmware/shared/spi_protocol/protocol.h`: seven new wire messages in the
  reserved 0x50–0x57 block: `MSG_SEQ_TRANSPORT` (0x50), `MSG_SEQ_PATTERN_OP`
  (0x51), `MSG_SEQ_PLAYHEAD` (0x53), `MSG_MIDI_CLOCK_EVENT` (0x55),
  `MSG_MIDI_CC` (0x56), `MSG_SEQ_CLOCK_OUT` (0x57), plus
  `MSG_SEQ_PATTERN_SYNC` (0x52) reserved as an enum value (bulk sync deferred;
  project persistence uses WXCF on SD). All structs follow the packed +
  named-constructor + zero-default convention. `SeqPatternOpMessage` is a
  compact idempotent-op envelope (op-code selects which of track/step/arg_*
  apply — table documented at the struct). `MidiClockEventMessage` carries the
  ESP-domain **delta** between events, never an absolute timestamp, baking the
  clock-domain-safety rule (`midi-sync-tempo-follower.md` §2) into the wire
  contract.
- 7 round-trip host tests (`message_types_test.cpp`), incl. signed
  micro-offset survival; `docs/features/inter-mcu-protocol.md` catalog rows.

### Added — WXCF chunk container (roadmap Phase 2 item 6 / Phase 2.5 shared infra)

- `firmware/shared/wxcf/wxcf.hpp`: `Writer`/`Reader` per
  `docs/features/instrument-model.md` §5 - one versioned little-endian TLV
  container format (`magic "WXCF" + file_type/file_version/total_len` header,
  then `chunk_id/chunk_version/payload_len` chunks) shared by every planned SD
  artifact: instruments (`.wxi`), tunings (`.wxt`), scenes/mixer project
  chunks, and eventually patterns/projects (`.wxp`). HAL-free: I/O goes
  through a context-pointer + function-pointer `IoContext` (deliberately not
  `std::function`, so the header stays includable from the Daisy's C++14
  firmware build without pulling in heap-allocation- capable machinery), so it
  round-trips against an in-memory buffer on host and will wrap FatFs
  `f_read`/`f_write` on target with a thin adapter (not implemented in this
  stage). Forward-compatibility is provided by `Reader::SkipPayload()`
  (unrecognized `chunk_id`s can be skipped without a schema-specific buffer)
  and `VersionMajor()`/ `VersionMinor()` helpers for the caller's own
  major-version-reject policy - this class only frames bytes, it doesn't know
  any file_type's chunk schema. - Atomic-save (temp file + rename) is
  explicitly out of scope for this class - it has no notion of files or paths,
  only a byte stream. That discipline belongs to whatever wraps this with real
  FatFs calls.
- 11 new host tests (`wxcf_test.cpp`): header/chunk round-trip, unknown- chunk
  skip forward-compatibility, skip-payload across a multi-iteration (>64 B)
  scratch buffer, bad magic / truncated header / truncated payload error
  paths, version major/minor packing, on-wire little-endian byte order, and
  I/O-callback-failure propagation.

### Added — MIDI clock PLL tempo follower (roadmap Phase 2 item 3)

- `firmware/daisy/src/sequencer/tempo_follower.hpp`: `TempoFollower` per
  `docs/features/midi-sync-tempo-follower.md` §3-4 - period estimator
  (median-of-5 + EMA, ±25% outlier rejection with 3-consecutive-consistent
  hard re-acquire for real tempo jumps), phase servo (proportional rate trim,
  clamped ±0.5%), and the Unlocked/Acquiring/Locked/Freewheel state machine.
  HAL-free, not yet wired to the UART message or the sequencer scheduler
  (protocol work is a separate follow-up stage).
- 22 new host tests (`tempo_follower_test.cpp`) covering the design doc's test
  plan: clean lock across several tempos, jittered-clock phase-error bounds, a
  simulated one-hour 50 ppm master-clock offset with no unbounded drift, step
  and gradual tempo changes, dropout/freewheel/ resume, single-glitch
  rejection, and Start/Stop/Continue+SPP transport math.
- Fixed a real bug caught by an early version of this class's linked binary:
  `Tick()`'s rate-trim clamp used `std::min`/`std::max` against a `static
  constexpr` member, which odr-uses it and fails to link without an
  out-of-class definition in a header-only class - replaced with a manual
  clamp.

### Added — Sequencer scheduler core (roadmap Phase 2 item 1)

- `firmware/daisy/src/sequencer/pattern.hpp`: HAL-free pattern data model
  (`Pattern`/`Track`/`Step`/`ParamLock`/`TriggerEvent`, 96-internal-PPQN step
  scales including triplets) per `docs/features/sequencer.md` §3.
- `firmware/daisy/src/sequencer/sequencer_scheduler.hpp`: sample-accurate step
  scheduler (`SequencerScheduler`) - swing, per-step micro-timing, probability
  gating via a seeded xorshift64* RNG, retrig with correct next-step clipping,
  sorted `(frame, event)` output. Host-testable, not yet wired into the audio
  callback (engine wiring is separate follow-up work once the pattern-edit
  protocol and double-buffer discipline from `sequencer.md` §4 exist). -
  Anti-drift design note: frame timing is computed fresh per candidate event
  (`frame = tick * frames_per_tick`) rather than via an accumulated per-block
  phase delta - an accumulated Q32.32 fixed-point version was tried first and
  failed the 10-minute drift golden test at exactly 120 BPM (accumulated
  fixed-point rounding over 600,000 control-tick calls flipped an
  exact-integer target tick onto the wrong side of a block boundary). The
  non-accumulating design is documented in the class header.
- 20 new host tests (`sequencer_scheduler_test.cpp`) covering the
  `sequencer.md` §6 test plan: the 10-minute/120 BPM drift golden test (beat
  1200 at exactly frame 28,800,000), swing/micro-timing/retrig arithmetic,
  seeded-probability determinism, pattern looping, and event-sort ordering.
- Fixed a stale `firmware/daisy/CMakeLists.txt` entry (`src/sampler.hpp`) left
  over from the `Sampler` class's removal (2026-07-05, code review C2) - the
  file no longer exists and would fail a from-scratch Daisy configure.

### Added — Feature-expansion design suite (docs only, 2026-07-05)

- Nine design docs in `docs/features/` covering the E-mu Emax/Emulator-lineage
  feature set: instrument model (presets/zones/velocity layers + the shared
  WXCF chunk container), MIDI clock sync (PLL tempo follower), melodic
  sequencing/live record, param locks + mod matrix/LFOs, sampling & recording,
  arpeggiator, scenes/macros/param slew, tuning & scales, output routing &
  mixer. The inter-MCU protocol reserves message-ID blocks (0x50–0x5F,
  0x60–0x6F, 0x70–0x7F, 0xA0–0xAF).
- `docs/roadmap.md`: new **Phase 2.5 — Sampler Instrument Layer** with its own
  gate; Phase 2/4/5 items now reference the new designs. Kit representation
  decision recorded: a kit is a drum-mode instrument (`KIT_OP` 0x54
  reserved-unused, subsumed by `MSG_INST_OP`).

### Added — Stage A paraphonic analog path, engine side (Phase 1 item 5)

- `ParaphonicEnvelope` (`firmware/daisy/src/audio/paraphonic_envelope.hpp`):
  the shared VCF/VCA envelope law from `analog-voice-board.md` §0 — retrigger
  on every note-on (from the drained note queue), release when the last held
  voice releases (`VoiceManager::HeldVoiceCount()`), at the 1 kHz control
  tick. HAL-free, 6 new host tests.
- The control tick now stages CV values each millisecond (cutoff = base +
  envelope×depth through the exponential VCF shaping, resonance, envelope→VCA
  with SSI2164 inversion) via the CV group router; `AudioEngine::FlushCv()`
  performs the blocking MCP4728 fast-write from the main loop (§7.1.4), with
  an absent-hardware backoff (8 consecutive I2C failures disable the flush
  with one log).
- `MSG_CONTROL_CHANGE` has a real consumer again: cutoff base, resonance, and
  the shared-envelope ADSR map onto the paraphonic path
  (`PARAM_MODULATION_MATRIX` temporarily carries env→cutoff depth). `Flush()`
  returns the transaction result through the CV backend concept.
- CV calibration wire contract + Daisy workflow (item 5 stage 4): new messages
  `MSG_CV_CAL_SET/GET/RESP` (`CvCalMessage`, mirrors `CvCal`) and
  `MSG_CV_TEST` (steady CV override for the measurement procedure), with
  round-trip tests and `inter-mcu-protocol.md` rows. The Daisy applies cal to
  the CV backend (read-back via new `GroupCal()`), persists the full 8-group
  table to SD (`0:/wavex_cvcal.bin`, magic+version, format documented in
  `cv_cal_store.hpp`), loads it at boot after SD mount, and the control tick
  honors the CV-test override. Dispatcher routes pinned by 4 new dispatch
  tests.
- CV Calibration UI page (item 5 stage 5, Settings → CV Calibration):
  per-control gain/offset/curvature editing applied live on the Daisy (every
  change sends `MSG_CV_CAL_SET`), CV test mode with Cut=0/Cut=1
  corner-measurement softkeys (steady CVs via `MSG_CV_TEST`, auto-disabled on
  page exit), Save-to-SD, and read-back of the stored table on entry
  (`MSG_CV_CAL_GET` → deferred `lv_timer` apply, never touching LVGL from the
  UART task). `UISettingsPage` internals opened up (`protected`) for
  purpose-built settings pages.
- Item 5 is code-complete; outstanding is bench verification only
  (CV-update-within-tick scope check, SSI2164 inversion, analog levels).


### Removed — inert legacy DSP surface (review C2)

- Deleted the Daisy audio engine's never-rendered mono-synth remnants: the SVF
  filter, ADSR, LFO, test oscillator, and the `AudioParameters` bank they
  shared — `Callback()` never processed any of them, so every
  `MSG_CONTROL_CHANGE` parameter and the "test oscillator fallback" for
  note-on had been silently doing nothing. `OnControlChange` remains as a
  routed, documented no-op hook until Phase 2 defines real parameter routing.
- Deleted the `Sampler` (`sampler.hpp` + its 18 host tests): inert end-to-end
  — nothing fed it input, nothing rendered its playback, and its record/play
  wire commands were dispatcher stubs. `OnSampleCtrl` remains a routed no-op
  hook (logs "recording not implemented"); recording will be rebuilt against
  the voice/streaming architecture when scheduled. `GetInputMeters` (which
  could only ever report zero) went with it.
- Deleted `OnSampleData`/`SampleLoadState`: the `MSG_SAMPLE_DATA`
  push-sample-over-the-link receiver was unreachable (its `loading` flag was
  never set). The message id stays reserved in `protocol.h`; the dispatcher
  logs and ignores it.

### Fixed — one shared WAV header parser, RIFF padding respected (review M12)

- The three hand-rolled RIFF chunk walks (`OpenWav`, `OnSampleLoad`,
  `ParseWavMetadata`) are replaced by one host-tested parser
  (`firmware/shared/wav/wav_header_parser.hpp`, 10 tests) templated over a
  Reader (FatFS adapter on device, `MemReader` for probes/tests). Real bug
  fixed: the two audio-engine copies skipped odd-sized chunks **without the
  RIFF pad byte**, so any WAV carrying an odd-length LIST/INFO chunk before
  `data` mis-parsed (wrong data offset or unsupported-format rejection). The
  walk is also bounded now (a corrupt size field can no longer loop or stall
  the stream), and `data`-before-`fmt` files are tolerated.

### Changed — shared UART frame scanner; TX failures retry (review §6.2/M6)

- Both links' RX byte-stream scanning (start-byte search, length/CRC
  validation, resync, overflow and no-start-byte drain policy) now lives in
  one shared, host-tested class (`firmware/shared/uart_protocol/
  frame_scanner.hpp`, 9 tests including the H2 wedge regression). The two
  hand-rolled copies had already diverged once with real consequences (H2
  existed only on the Daisy). New behavior for both sides: a start byte with
  an impossible length field resyncs immediately instead of stalling the
  stream until buffer overflow.
- Daisy TX (review M6): a failed `BlockingTransmit` now retries on every
  main-loop pass (bounded by a 1 s per-frame give-up) instead of head-blocking
  the queue for a second and dropping the frame without one retransmit
  attempt. The `s_tx_inflight` stuck-transmission machinery — built for an
  async-TX design that no longer exists — and the 30-line
  validate-our-own-frame block are deleted.

### Fixed — sample-memory stats and handle semantics (review M8)

- `SampleMemMgr` stats now cover both pools: `in_use_bytes`, `objects_alive`,
  and `failed_allocs` previously tracked only the small slab pool, so the UI's
  sample-memory page was blind to the dominant consumer — the samples
  themselves in the large extent pool.
- Removed the per-handle `refcnt`/`retain()`: handles are copied by value, so
  each copy counted independently — broken sharing semantics that nothing
  used. `release()` frees unconditionally and zeroes the handle (idempotent);
  zero-byte allocations are rejected (a `len==0` handle is the released
  sentinel). New host tests cover cross-pool stats, failed-alloc counting, and
  zero-byte rejection.

### Changed — preview pipeline bounded (review M7)

- `OnPreviewReq` no longer heap-allocates from wire-controlled values: the
  preview buffer is a fixed 4096-point static array, and an oversized
  start/end/decim request widens the decimation to fit (full selection stays
  visible, coarser) instead of reserving megabytes of newlib heap — which,
  with exceptions disabled, terminated the firmware on allocation failure.
  `SendPreviewChunks` stages frames in a static buffer instead of a fresh
  `std::vector` per chunk.

### Removed — dead protocol artifacts; browse path hardened (review H6/M10)

- Deleted `spi_protocol.h` — a third, competing wire framing (`pkt_t`, its own
  CRC, a barrier-free "lock-free" ring) with zero users; deleted the
  misleading `WaveXPacket` struct (placed `crc` at offset 4 where the wire
  puts it at the end) in favor of a layout comment; deleted
  `ParseBrowseReq`/`ParseSamplePlayReq` (parsed a browse-request format
  nothing sends — the live `[start_index u8][path][NUL]` format is pinned by
  the dispatch host test); `MAX_PAYLOAD_SIZE` moved out of `protocol.h` into
  its only user (`esp_spi_link.cpp`) with an SPI-revival warning that 220 B
  cannot carry browse pages.
- Browse path (review H6): response staging buffers (~11 KB) and ListDir's ~14
  KB directory page buffer moved off the shared main-loop stack into statics;
  the per-response entry clamp is now derived from the payload capacity (31)
  instead of a hard-coded 50 that would have overflowed the staging buffer at
  32+ entries.

### Changed (Tooling/Repo hygiene, review §8)

- Untracked five stale committed binaries (`firmware/daisy/tests/lib/*.a`,
  `libwavex_test_lib.a` — obsolete since the vendored-source GoogleTest
  switch) and added `*.a` to `.gitignore`; removed `protocol.o` and an empty
  `node_modules/` from the repo root.
- `scripts/graphify-refresh.sh` works again with graphify 0.8.x (`update` no
  longer takes `--no-viz`), and `.graphifyignore` now excludes vendored code
  (libDaisy, DaisySP, managed components, vendored GoogleTest) so the graph is
  first-party signal (~7k nodes) instead of 64k mostly-vendor nodes.
  Pre-commit format hooks also exclude `firmware/**/_deps/`.

### Changed — hot-path logging gated (review M5/M11)

- Daisy no longer logs unconditionally on hot paths: the per-received-frame
  `PrintLine`, the dispatcher's per-message header + hex-dump ladder, the
  per-note NOTE_ON/OFF logs, per-TX and per-preview-chunk traces, and the 1 Hz
  link-status lines are now compile-gated behind `WAVEX_MCU_LINK_DEBUG` /
  `WAVEX_MCU_LINK_PACKET_DEBUG` / `WAVEX_DAISY_SD_DEBUG` (all default 0).
  Error paths and one-shot boot/ user-action logs remain. `fs_browse.cpp`'s
  seven tracing `printf`s and the 22-step `SAMPLE_LOAD: [n/10]` scaffolding
  are deleted. ESP32 per-packet/heartbeat/browse-timing logs demoted from INFO
  to DEBUG.
- Deleted `main.cpp`'s dead CPU-measurement scaffold (review M11): eight state
  variables plus a 100 ms boot busy-loop baseline whose results nothing read
  (superseded by `CpuLoadMeter`), the unused
  `wav_path`/`last_sync`/`last_tx_pump`/`busy_start_ticks` locals, the
  duplicate 1 Hz stats logger with its bare `printf`, and a boot log line
  claiming a hardcoded STM32H7B3 revision on an H750.

### Added — UART link sequence protection (review C4/M4)

- Both live UART links (`daisy_uart_link.cpp`, `esp_uart_link.cpp`) now run
  every received frame through the shared reboot-aware `SequenceTracker`
  (previously wired only into the compiled-out SPI path): duplicate and severe
  out-of-order frames are dropped (counted in link stats as `seq_drops`), and
  a peer reboot (low, fresh-looking sequence number after real progress)
  resyncs and continues (`seq_resyncs`) instead of being double-processed or
  wedging.

### Fixed

- **MIDI notes now actually reach the voice manager** (code review C1): the
  Daisy message dispatcher's `MSG_NOTE_ON`/`MSG_NOTE_OFF`/
  `MSG_CONTROL_CHANGE`/`MSG_SAMPLE_CTRL` handlers were log-only stubs, so the
  entire item-8 MIDI path (ESP32 DIN/USB in → UART link → SPSC note queue →
  `VoiceManager`) was unreachable from the wire despite being implemented and
  unit-tested. The four handlers now validate payload size and dispatch to the
  audio engine; the dead `audio_adapter.{h,cpp}` (zero callers) was deleted. A
  new dispatch-level host suite
  (`firmware/daisy/tests/unit/comm/message_dispatch_test.cpp`, 12 tests)
  drives the real dispatcher against recording mocks and pins every routed
  message type to its observable subsystem call — the test class that would
  have caught this. Bench verification (in-to-sound latency) still pending.
- Daisy no longer requires a USB serial terminal to boot (code review H8):
  `StartLog(true)` put libDaisy's logger in synchronous mode — an unbounded
  busy-wait on every `PrintLine` until a host accepts the transfer, so a
  standalone unit hung inside `StartLog` before the audio engine started. Boot
  logging is now gated by `WAVEX_DAISY_WAIT_FOR_SERIAL` (hardware_config.h,
  default 0 = boot standalone, drop early logs; set 1 on the bench to keep the
  old wait-for-terminal behavior).
- Reclaimed ~254 KB of Daisy internal RAM (code review H1): each `SlabPage`
  bitmap in the sample-memory manager was sized at one *word* per possible
  slot instead of one *bit* (512 B where 16 B suffices — ~190 KB of BSS across
  6 classes × 64 pages of bookkeeping), and `audio_engine.cpp` carried a 64 KB
  `s_conversion_buffer` unreferenced since the scratch-pool refactor. New
  `SampleMemTest` host suite (6 tests) pins the slot bookkeeping the bitmap
  drives (full-page fill of the smallest class, slot distinctness,
  release/reuse, extent coalescing).
- `CreateWaveXPacket` rejects payloads of 2043–2048 bytes (code review H4):
  `GetOptimalSizeCode` saturates to the 2048-byte class, whose real payload
  capacity is 2042 (header + CRC overhead), so those six sizes previously
  memcpy'd past the caller's buffer and underflowed the zero-pad `memset`
  length into a wild multi-GB write. Boundary host tests added (2042 OK,
  2043–2048 rejected).
- `ParseUartPacket` takes the destination capacity in/out (code review H5):
  the copy length previously came entirely from the wire — the same overflow
  class fixed earlier in `ParseWaveXPacket`. A frame whose payload exceeds the
  caller's buffer is now rejected outright (a truncated UART message is never
  valid). Both link call sites updated; host tests added.
- ESP32 `PacketRouter` validates payload length before copying typed messages
  (code review H3): a CRC-valid frame with an empty payload previously reached
  `memcpy(&msg, nullptr, sizeof)` (undefined behavior), and truncated payloads
  filled message tails with stale stack bytes. All eight fixed-size message
  cases now go through one checked helper; new host tests drive every type
  with null and truncated payloads.
- Daisy UART RX can no longer wedge permanently on a frame buffer full of
  start-byte-free garbage (code review H2): the no-start-byte path now
  discards the scanned window (keeping the last frame-overhead-minus-one
  bytes), mirroring the guard the ESP32 side already had. Previously the
  buffer never drained, new bytes were discarded on arrival, and none of the
  existing recovery paths could trigger.
- ESP32 `inter_mcu_send_*` wrappers no longer invert their error result (code
  review C3): `uart_link_send` returns -1 on failure, and the old `return
  result ? ESP_OK : -1` mapped that truthy -1 to **ESP_OK**, so every
  link-send failure (queue full, link down) was reported as success and all
  upstream error handling — including midi_task's "note dropped" warnings and
  the UI pages' send-failure paths — was unreachable. Now `result >= 0 →
  ESP_OK`, else `ESP_FAIL`.
- Pre-commit's five repo-local hooks (ESP32/Daisy build checks and all three
  test suites) never actually ran: their `files:` regexes
  (`^(firmware/esp32/|Makefile)$` etc.) matched only the literal directory
  string, never files under it, so every hook silently skipped on every
  commit. Patterns now match directory contents, and shared-code changes
  (`firmware/shared/`) trigger both build checks and both MCU test suites,
  since shared sources are compiled into all of them.
- Sequence-number generators (shared `CreatePacket` and both UART links) now
  skip the reserved value 0 when the 16-bit counter wraps; previously one
  packet per 65,535 would carry seq 0, which receivers reject. Host tests
  cover the wrap on both the generator and tracker sides.

### Changed (Docs)

- `docs/code_review_20260705.md`: comprehensive code review of the full
  first-party tree (findings C1–C4, H1–H8, M1–M13 + smells inventory,
  prioritized P0–P3 action list, doc-drift appendix).
- `docs/architecture.md` corrected to match transport reality (review C4):
  **UART (UART1↔UART4 @ 2 Mbaud) is the transport of record and carries all
  inter-MCU traffic**; the SPI link is wired but compiled out
  (`WAVEX_SPI_LINK_ENABLED=0`) and its revival requires bench re-validation.
  Also refreshed stale "as-built" claims: voice manager is implemented and
  callback-wired (but unreachable from the wire until review C1 is fixed),
  sampler storage fix vs. inert sampler, partition-table rework done,
  event-dispatch consolidation status. `docs/roadmap.md`: corrected 0.2.1's
  "SPI carries browse/wave" premise, marked Phase 1 item 6 blocked on SPI
  re-enablement, and corrected item 8's "Done" claim (dispatcher hop missing).

### Changed (Tooling)

- Graphify analysis is now scoped to source directories and root-level build
  metadata, and the refresh helper no longer generates a submodule ignore
  list.

### Added — MIDI note path (Phase 1 item 8)

- Shared serial-MIDI byte-stream parser
  (`firmware/shared/midi/midi_stream_parser.hpp`) — HAL-free/header-only,
  handles running status, real-time interleave (including inside SysEx), SysEx
  skipping, system-common alignment, orphan-data discard, and velocity-0
  NoteOn → NoteOff normalization. 16 host tests
  (`tests/midi/midi_stream_parser_test.cpp`).
- Daisy: `MSG_NOTE_ON/OFF` now plays loaded samples through the 8-voice
  `VoiceManager`, finally wired into the audio callback. Note events are
  resolved to trigger params in the main loop and handed to the callback
  through an SPSC ring (release/acquire, one-block worst-case latency);
  mapping policy: most-recently-loaded 16-bit sample, root note 60, velocity →
  gain, stored sample rate → pitch compensation on the 48 kHz engine. Falls
  back to the test oscillator when nothing playable is loaded. `VoiceManager`
  gained interleaved-stereo source support (averaged to mono pre-pan) and
  `StopAll()`; `OnSampleLoad` now hard-stops voices before releasing/rewriting
  sample memory. 3 new host tests (76 total Daisy-side).
- ESP32: DIN MIDI input task (`main/midi_task.cpp`) — UART2 @ 31250 baud (pins
  in `pin_config.h`), per-byte RX delivery (RX-full threshold 1, 1-symbol idle
  timeout) for the < 5 ms latency budget, shared parser, notes forwarded as
  `MSG_NOTE_ON/OFF` over the inter-MCU link. Gated by new
  `WAVEX_ESP_DIN_MIDI_ENABLED` (default on); MIDI init failure is non-fatal.
  CC events are parsed but not yet forwarded (CC→parameter mapping is Phase
  2).
- ESP32: USB MIDI device (`main/usb_midi_task.cpp`) — the P4's native USB-OTG
  port now enumerates as a class-compliant USB MIDI device ("WaveX Sampler")
  via new `esp_tinyusb` (^2.0) dependency with `CONFIG_TINYUSB_MIDI_COUNT=1`.
  Callback-driven RX (no polling): TinyUSB's `tud_midi_rx_cb` notifies a
  reader task that drains the class driver's byte stream through the same
  shared parser and note forwarding as DIN. Gated by the existing
  `WAVEX_ESP_USB_MIDI_ENABLED` / `WAVEX_USB_MIDI_INPUT_ENABLED` flags. This
  completes Phase 1 item 8 (code-complete; in-to-sound latency measurement
  needs bench hardware).

### Fixed — DMA/timing review Findings 4–12 (medium/low batch)

- **F4**: `UartLinkSend` no longer disables all interrupts (audio included)
  while building the frame — the ~60–130 µs CRC-under-IRQ-lock guarded no
  actual concurrency (producer and consumer both main-loop-only; invariant now
  documented in code).
- **F5**: preview wave chunks no longer silently dropped past the 4-deep TX
  queue — new `UartLinkPumpTx()` (TX-only, safe from message-handler context)
  drains a frame and the same chunk retries; a pump budget bounds the added
  main-loop blocking, and a genuine stall aborts loudly instead of punching
  silent mid-stream gaps.
- **F7**: the excessive-CRC-error DMA-listener reset is now measured over a
  real 1-second window instead of per-main-loop-iteration (which its own log
  claimed was "per sec" but made slow-drip corruption unable to ever trigger
  recovery).
- **F8**: the UART TX queue moved out of `DMA_BUFFER_MEM_SECTION` (it's
  CPU-polled `BlockingTransmit`, never DMA) — measured RAM_D2_DMA drop: 28204
  B (86.07%) → 19932 B (60.83%), reclaiming ~8.3 KB of the scarcest region for
  future DMA TX / SPI buffers.
- **F9 (ESP32)**: `uart_task` now drains the driver ring fully on every data
  event *and* in the idle branch — leftover bytes generate no new UART_DATA
  event until more data arrives, so frame tails could previously sit unread
  indefinitely. `uart_wait_tx_done`'s result is checked and its timeout sized
  above a max frame's wire time.
- **F10 (ESP32)**: driver rings resized — RX 2 KB → 8 KB (~10 ms → ~40 ms of
  margin at 2 Mbaud), TX 2 KB → 4 KB (a max 2058 B frame now fits entirely, so
  `uart_write_bytes` returns without blocking on wire drain); `s_rx_pending`
  grown to match.
- **F11 (ESP32)**: the `ui_update_pending` cross-task handoff (UART task → UI
  task) is now a release-store/acquire-load atomic pair — a plain bool gave no
  ordering guarantee on the dual-core P4 that `entries[]` writes were visible
  before the flag.
- **F12**: architecture.md §7.1.2 now documents the load-time SD→SDRAM
  direct-DMA exception instead of silently contradicting the code.

### Fixed (Daisy link) — DMA/timing review Finding 2

- **Frames ≥ ~1990 bytes are no longer deterministically un-sendable.** The
  UART blocking-transmit timeout was a fixed 10 ms, but a max frame (2058
  bytes) at 2 Mbaud needs 10.29 ms of wire time — so near-max frames always
  timed out mid-frame, sprayed a truncated frame at the peer (CRC/sync storm),
  and retried the whole frame every main-loop pass (~10 ms blocked each) until
  the 1-second stuck-TX force-clear dropped the message, starving the audio
  pump throughout. The timeout is now derived from the frame's own wire time
  plus margin (`UartTxTimeoutMs()` in `uart_protocol.h`, host-tested —
  including a regression test documenting that the max frame's wire time
  really did exceed the old fixed timeout). Documented tradeoff: a max-size
  frame now legitimately blocks ~13 ms, slightly over §7.1.4's ~10 ms
  guideline, until TX moves to DMA; typical traffic stays well under 10 ms.

### Fixed (Daisy link) — DMA/timing review Finding 3

- **UART interrupts no longer preempt audio.** libDaisy hardcodes UART4_IRQn
  (`HAL_UART_MspInit`) and DMA1_Stream5 / UART4 RX DMA (`dsy_dma_init`) to
  NVIC priority (0,0) — the maximum, above the audio SAI DMA at 5 — letting
  the UART RX callback's multi-KB memmoves preempt the audio callback,
  inverting architecture.md §7.1.5's "audio highest" rule. `main.cpp` now
  re-sets both to priority 7 (below audio 5/6, above SPI 10) immediately after
  `UartLinkStart()`. Compile-verified; the jitter improvement needs DWT
  measurement on hardware.

### Changed (CI)

- GitHub Actions now runs inside `espressif/idf:release-v5.5` — the same base
  image as `.devcontainer/Dockerfile` — instead of git-cloning ESP-IDF v5.2
  from scratch every run. This fixes the toolchain-version mismatch with dev
  (5.5 vs 5.2), removes ~10 minutes of per-run IDF install, and makes the
  Daisy toolchain identical too (the image's `gcc-arm-none-eabi` is 13.2.1,
  matching dev). The stale build-directory caches (which risked restoring
  stale absolute paths) were dropped along with the separate IDF/ARM-GCC
  install steps. The full new CI recipe — fresh recursive clone through both
  firmware builds and all host tests — was dry-run locally in the exact
  container image before landing. Cosmetic: `make esp32`'s banner no longer
  claims "ESP32-S3 / ESP-IDF v5.2" (it's P4 / release-v5.5).

### Changed (submodules)

- **libDaisy submodule re-pinned to the public upstream v8.1.0 tag**
  (`9498417a`), and its nested `Drivers/STM32H7xx_HAL_Driver` to the upstream
  commit v8.1.0 ships with (`404a70d`). The local-only patch commits (44.1 kHz
  SAI support, ADC HAL sources disabled, `stdint.h` include fix) are now fully
  obsolete: the 48 kHz switch removed the only consumer of the SAI patch, and
  a clean-from-scratch build against pure upstream confirms the ADC/stdint
  build fixes are no longer needed (the CMSIS-include fix in
  `firmware/daisy/CMakeLists.txt` covers it). This unblocks pushing the repo:
  fresh clones and CI (`submodules: recursive` checkout) can now fetch every
  pinned submodule commit from its public upstream. The old patches remain
  available locally on the `wavex-v8.1.0-with-local-patches` branch in the
  submodule clone if ever needed for reference.

### Changed (Daisy audio) — needs hardware listen test

- **Engine sample rate: 44.1 kHz → 48 kHz** (decision 2026-07-03,
  `docs/dma-timing-review-2026-07-03.md` Finding 1). Restores the 1-block =
  1-ms control-tick invariant (48-sample blocks at 48 kHz), which 44.1 kHz had
  silently broken — the "1 kHz" tick was running at 918.75 Hz, and a Phase 2
  sequencer built on it would have run ~110 BPM at a setting of 120.
  `timebase.hpp` now `static_assert`s the integer-ms invariant so this can't
  silently regress again. 44.1 kHz WAV content is rate-converted at playback:
  streaming/audition through `PumpWavIO`'s existing resampler (made
  trustworthy by the Finding-6 fix in the previous commit, since resampling is
  now the *normal* path for 44.1k files), and RAM-resident samples via new
  playback-rate compensation — `VoiceTriggerParams::sample_rate_hz` scales
  `Voice::increment` by native/engine rate (0.91875 for 44.1k on 48k),
  composing multiplicatively with note pitch; 3 new host tests.
  Resample-on-load stays a later option for Phase 4 uniformity. **Verify on
  hardware**: audition one 44.1 kHz and one 48 kHz WAV and confirm correct
  pitch on both.

### Added

- **DMA/timing code review** (`docs/dma-timing-review-2026-07-03.md`): 12
  findings across the UART link and audio path, three high-severity — the
  control tick actually runs at 918.75 Hz not 1 kHz (engine is at 44.1 kHz
  with 48-sample blocks, violating architecture.md §5.1's 1-block=1-ms
  invariant; **decision recorded: return to 48 kHz**, with 44.1 kHz WAVs
  handled by the existing streaming resampler plus playback-rate compensation
  in `VoiceManager`); Daisy→ESP32 frames ≥ ~1990 bytes deterministically
  exceed the 10 ms `BlockingTransmit` timeout at 2 Mbaud and can never
  transmit (retry storm starves audio ~1 s per attempt-cycle); and libDaisy
  leaves UART4 + its RX DMA stream at NVIC priority 0, above audio's 5
  (priority inversion vs §7.1.5). Fix sequencing added to the front of
  `roadmap.md`'s Phase 1 next steps; no code changed in this commit.

- **Link robustness regression tests** (roadmap Phase 1 item 7): investigation
  found the disabled SPI path's sequence-number validation
  (`is_duplicate_packet`, byte-for-byte duplicated between
  `daisy_spi_link.cpp`/`esp_spi_link.cpp`) would have permanently wedged on a
  real peer reboot — a sender resetting its sequence counter to 1 gets
  classified "out-of-order" against the receiver's still-high expectation
  forever, with no recovery path. Extracted into a single shared
  `firmware/shared/spi_protocol/sequence_tracker.hpp` (`SequenceTracker`) that
  detects that specific reboot signature (a low, fresh-looking sequence number
  arriving far below an already-advanced expectation) and resyncs instead of
  wedging, replacing both duplicated copies. Added
  `firmware/shared/spi_protocol/attn_watchdog.hpp` (`AttnWatchdog`): the
  ESP32-side ATTN-assertion code had **no timeout at all** for "asserted ATTN,
  transaction never completed" — a wedged Daisy left ATTN stuck high forever
  with no recovery; now force-deasserted after 500ms, mirroring the UART fix's
  threshold. Both are HAL-free/host-tested (12 new tests) since real GPIO/SPI
  electrical timing isn't testable without hardware — see the roadmap entry
  for exactly what is and isn't covered.

- Synced versioning: a single root `VERSION` file now drives both the ESP32
  (`PROJECT_VER`) and Daisy (`project(... VERSION ...)`) firmware builds.
- `AGENTS.md` / `CLAUDE.md` project instructions.
- **Output/CV backend seam** (roadmap Phase 1 item 1, architecture.md §5.3):
  `WAVEX_VOICE_OUTPUT_BACKEND`/`WAVEX_CV_BACKEND`/`WAVEX_ANALOG_CV_GROUPS`
  flags (`hardware_config.h`); `StereoMixSink` (real, sums per-voice buffers
  into the SAI1 stereo stream) and `TdmVoiceSink` (compiling stub for the
  Phase 3 PCM1690/SAI2 bring-up) in
  `firmware/daisy/src/audio/output_sink.hpp`; a template-based `CvGroupRouter`
  (`firmware/daisy/src/cv/cv_group_router.hpp`, zero vtable overhead) that
  folds voice-indexed CV targets onto `WAVEX_ANALOG_CV_GROUPS` physical
  groups, backed by `Mcp4728Backend` (real I2C, Stage A) or `Mcp48Backend`
  (compiling stub, Stage B). New CMake cache vars in
  `firmware/daisy/CMakeLists.txt` plus a `make daisy-stageb` target and CI
  step prove both flag-set combinations compile. 10 new host tests for the
  router's voice-to-group folding and the sinks' mixing logic (both are
  HAL-free and run without any Daisy hardware). **Not wired into the audio
  callback yet** — today's engine has exactly one playback source (the WAV
  ring buffer / `Sampler`), not an array of per-voice buffers, so there's
  nothing for the sink/router to consume until the voice manager (Phase 1 item
  2) exists. The paraphonic envelope law (which voice's envelope drives the
  shared Stage A VCF/VCA) is Phase 1 item 5's job, not this seam's.
- **Voice manager, RAM-resident half** (roadmap Phase 1 item 2):
  `firmware/daisy/src/audio/voice_manager.hpp` — `VoiceManager`, 8-voice
  array, allocation with oldest-triggered stealing when all 8 are busy,
  per-voice gain (from MIDI velocity) and linear pan, a pitch hook
  (`Voice::increment`, hardcoded to 1.0 - note-to-pitch mapping is item 4's
  job), zero-I/O triggering (`Trigger()` just stores a pointer into
  already-SDRAM-resident sample data - no allocation, no blocking), and
  `Render()` into the stereo buffer shape `output_sink.hpp` (item 1) consumes.
  HAL-free like the CV router, so it's host-testable without any Daisy
  hardware; 12 new tests cover allocation, stealing, release-by-note, gain/pan
  scaling, self-stop at sample end (no looping yet), and rejecting
  null/too-short samples. Constructed in `audio_engine.cpp` (compiles for the
  real ARM target - a first pass at this forgot to actually `#include` it into
  any compiled translation unit, so the ARM build silently never checked it;
  caught before committing) but **not wired into `Callback()`** —
  `OnNoteOn`/`OnNoteOff` still only drive the test oscillator, since there's
  no note-to-sample mapping policy yet (item 8's job). **Streamed-voice
  concurrency (2 concurrent streams + prebuffer admission control), the other
  half of item 2's roadmap text, is not started** — the existing WAV-streaming
  path is a separate, still-singleton subsystem; see `docs/roadmap.md` item 2
  for why it's scoped as its own follow-up rather than bundled into this
  change.
- **Per-voice digital processing** (roadmap Phase 1 item 4): extends the voice
  manager above with the pieces it was deliberately missing —
  `Voice::increment` is now a real 12-TET pitch ratio (`note` relative to a
  per-trigger `root_note`, octave up/down verified exactly); start/end/loop
  playback region (`Voice::start_frame/end_frame/loop/loop_start/loop_end` — a
  looping voice now keeps playing indefinitely instead of self-stopping at the
  sample's natural end); a one-pole lowpass filter stand-in for the analog VCF
  (`firmware/daisy/src/audio/one_pole_filter.hpp`, picked over SVF for
  simplicity — no per-voice resonance state needed for "a stand-in"); and a
  linear ADSR envelope (`firmware/daisy/src/audio/envelope.hpp` — deliberately
  not DaisySP's `Adsr`, which isn't linked into the host test libraries).
  `Release()` now starts the envelope's release phase instead of hard-stopping
  the voice — a voice stays allocated and rendering through its release tail,
  matching real synth behavior; this is a real, deliberate behavior change
  from the item-2 version. Voice-stealing now prefers a voice already
  releasing over an older sustaining one (the follow-up the item-2 code
  comment predicted). `Trigger()`'s signature changed to a
  `VoiceTriggerParams` struct (named fields) since the old
  5-positional-argument form doesn't scale to this many parameters. **Did not
  adopt `arm_linear_interp_q15`** despite the roadmap citing it — that's a
  profiling-driven ARM-only optimization (needs the DWT cycle counter on real
  hardware) that would cost this class's host-testability; the roadmap text
  reads as "(exists) for later use," not a mandate for this pass. 10 new host
  tests (22 total). Still not wired into `Callback()`, same reasoning as item
  2.

### Fixed (Daisy SPI link) — roadmap Phase 1 item 7

- **`daisy_spi_link.cpp`'s `extern daisy::DaisySeed* s_hw;` was declared at
  file/global scope**, before any `namespace WaveX::Comm` block in the file
  opens — the same namespace-scoping bug class as the UART `PacketRouter`
  injection fix (Phase 0.2, `c3c7967`). The real `s_hw` is
  `WaveX::Comm::s_hw`, defined in `daisy_uart_link.cpp`; the mismatched extern
  declared a different, never-defined `::s_hw`. Harmless while
  `WAVEX_SPI_LINK_ENABLED=0` wraps this entire file out of the build (the
  default), which is exactly why nobody had noticed: this dead code hadn't
  actually compile-checked, let alone linked, in some time. Found and fixed
  while verifying the sequence-resync/ATTN-watchdog changes below actually
  compile — temporarily flipped the flag to 1, confirmed the link error, hit
  this bug, fixed it, confirmed a clean build+link on both MCUs, then reverted
  the flag (SPI stays disabled; re-enabling it for real is roadmap Phase 1
  item 6, blocked on oscilloscope access to verify the raised clock).

### Fixed (Daisy audio) — roadmap Phase 1 item 3

- **`Sampler`'s recording buffer no longer grows via `std::vector::push_back`
  in the audio path.** `Sampler::Init()` now takes a `SampleMemMgr&` and a
  frame-count capacity, and preallocates one fixed-size extent from it up
  front (`audio_engine.cpp` requests 30 seconds at the current sample rate,
  right after `SampleMemMgr::init()` — reordered so the manager exists before
  `Sampler` allocates from it). `FeedInputBlock()` now writes within that
  fixed capacity and silently stops once full, instead of triggering a heap
  reallocation on every sample past the old 1024-sample `reserve()` (AGENTS.md
  constraint #1: no heap allocation in the audio path). **Found in the
  process**: `FeedInputBlock()` was never actually called from `Callback()` in
  production (only from tests) — recording is wired up via `OnSampleCtrl`'s
  `StartRec`/`StopRec`, but `Callback()` discards its input buffer
  (`(void)in;`) and never feeds it to the sampler, so recording currently
  produces silence regardless of this fix. Making the storage real-time-safe
  doesn't make recording functional; actually wiring live input into
  `FeedInputBlock()` is separate, deferred work (same reasoning as items 1/2 -
  no hardware here to verify audio-input correctness).

- `firmware/daisy/src/cv_bus.hpp` (the `CvBus` class) — superseded by the CV
  backend seam above. Its `Flush()` had a real bug: hardcoded to always flush
  DAC slot 0 regardless of which voice/group was queued (harmless in practice
  only because nothing ever called `QueueVoice`/`Flush` on it — `s_cv.Init()`
  was the only call site anywhere in the tree). The same calibration math and
  MCP4728 fast-write protocol now live correctly in `Mcp4728Backend`.

### Changed (ESP32 UI) — needs hardware verification

- Upgraded LVGL 9.3.0 → 9.5.0 and `esp_lvgl_port` to 2.8.0 (roadmap Phase
  0.1): pinned `lvgl/lvgl: '>=9.4,<10'` in `idf_component.yml` so the
  component manager can't silently resolve back down. Enabled
  `CONFIG_LVGL_PORT_ENABLE_PPA=y` (in both `sdkconfig` and
  `sdkconfig.defaults`) to offload display rotation to the ESP32-P4's PPA
  hardware instead of software. **Important correction to the original roadmap
  risk assessment**: our UI does use display rotation (`display_manager.cpp`
  sets `LV_DISPLAY_ROTATION_90`) — the roadmap had assumed otherwise when
  calling this low-risk, and `LVGL_PORT_ENABLE_PPA`'s Kconfig help text is
  literally "Enable PPA for screen rotation," so this is likely the correct
  fix but also puts us squarely in the "known PPA rotation-mode bugs on P4"
  risk category the roadmap flagged. **Only compile/build-verified so far**
  (full ESP32 build green in the devcontainer) — this needs to be flashed to
  the real HX8394/MIPI-DSI panel and checked for tearing/corruption during
  rotation before being trusted, and the FPS/CPU before-after profiling the
  roadmap called for on the waveform-preview and meter pages hasn't been done.
  Flip `CONFIG_LVGL_PORT_ENABLE_PPA` back to unset in both sdkconfig files if
  it misbehaves on hardware.

### Fixed (ESP32 dispatch)

- **UART `PacketRouter` injection was silently broken** (roadmap Phase 0.2
  item 4): `application_context.cpp` had the injection call commented out with
  "function not linking properly." Root cause was a namespace-scoping bug —
  the hand-rolled `extern` declaration was lexically inside `namespace WaveX`,
  so it declared (and looked up) `WaveX:: uart_link_set_packet_router` instead
  of the real global-scope function defined in `esp_uart_link.cpp`. Fixed by
  including the real header and qualifying the call with `::`. Production UART
  traffic now routes through `ApplicationContext`'s single owned
  `PacketRouter` instead of a throwaway `dummy_router` fallback instance in
  `esp_uart_link.cpp`.

### Removed (ESP32 dispatch consolidation)

- **One event-dispatch owner on ESP32** (roadmap Phase 0.2 item 4):
  `PacketRouter` now owns fan-out; `inter_mcu` is the thin facade over
  `StatisticsManager` it was meant to be. Deleted: `ListenersManager`
  (`comm/listeners.h/.cpp`, wholesale dead — never instantiated anywhere);
  `inter_mcu_set_meter_listener`/`_set_browse_resp_listener` (dead redundant
  entry points — the live registration path is `CommInterfaceImpl` →
  `StatisticsManager` directly, bypassing these); the
  `s_sample_status_listener` static and its always-unreachable fallback branch
  in `inter_mcu_invoke_sample_status_callback` (`s_statistics` always wins in
  production); two dead duplicate SPI dispatch functions in `esp_spi_link.cpp`
  (`handle_control_message_from_daisy`, `_new_format`, zero callers) and the
  hand-rolled byte-unpacking `inter_mcu_process_daisy_control_message` they
  alone called (duplicated what `PacketRouter::handle_meter_push`/
  `handle_heartbeat` already do with typed structs). Left alone:
  `inter_mcu_set_wave_chunk_listener`/`_set_sample_status_listener` — both are
  genuinely live, used by production UI code, and `ICommInterface` has no
  wave-chunk equivalent to consolidate onto yet.

### Changed

- Upgraded `libDaisy` submodule v8.0.0 → v8.1.0 (roadmap Phase 0.1). Pulls in
  the `volatile`/error-flag fix for the SD DMA wait-loop compiler-optimization
  hazard and `HAL_SD_ErrorCallback` wiring, plus a reworked `WavPlayer`
  (unused by our custom streaming path). Local build-fix patches (44.1kHz SAI
  support, ADC HAL sources disabled, missing `stdint.h` include in the nested
  HAL driver) were rebased onto the new tag with no conflicts. `make daisy`
  and `make test` (79/79) pass; on-hardware SD soak test still needed before
  calling the Phase 0 gate closed.

- ESP32 partition table now uses the full 16 MB flash (roadmap Phase 0.2):
  factory image + two 4 MB OTA app slots with `otadata`, `userdata` grown from
  192 KB to ~3.9 MB, and the vestigial `samples` partition removed (samples
  live on the Daisy's SD card; no code referenced the partition). The app
  offset moved 0x10000 → 0x20000 — reflash via `flash-esp32.sh`/`idf.py flash`
  as usual; NVS offset/size are unchanged so stored settings survive.

### Removed

- Dead legacy SPI-based SD card backend: `sd_spi.cpp`/`sd_spi.h`/
  `diskio_sd_spi.cpp` (roadmap Phase 0.2). `WAVEX_DAISY_SD_CARD_BACKEND`
  defaults to `1` (SDIO) and nothing in the tree set it to `0`, so this path
  was unreachable. `esp_uart_link`/`daisy_uart_link` were left in place —
  despite the roadmap calling them legacy, they're the live transport for
  heartbeat/meter/status/ACK messages alongside SPI; `docs/roadmap.md` has
  been corrected.

### Fixed

- Test-build brittleness (roadmap Phase 0.2): GoogleTest is now a single
  vendored submodule (`firmware/shared/tests/_deps/googletest-src`, pinned
  `release-1.12.1`) referenced by all three test suites via
  `FetchContent_Declare(... SOURCE_DIR ...)`, so `make test` no longer needs
  network access. Removed a malformed duplicate nested submodule entry
  (`.../tests/_deps/firmware/daisy/tests/_deps/googletest-src`) left over from
  a `git submodule add` run in the wrong directory. `make test-daisy`/
  `test-esp32`/`test-shared` now wipe their build dirs before each run instead
  of reusing stale ones.
- The top-level `Makefile` and `firmware/daisy/Makefile` — the build
  entrypoints documented in `AGENTS.md` — were never in git: `.gitignore`'s
  bare `Makefile` pattern (meant for CMake-generated makefiles) was swallowing
  them. Added negation exceptions and tracked both files.
- **`ProtocolHandler::ParseWaveXPacket` buffer overflow** (roadmap Phase 0.2,
  found while writing exhaustive round-trip tests): the function ignored the
  caller-supplied destination capacity and always copied the packet's full
  zero-padded payload region, which is rounded up to the next size class (32/
  64/128/...). Any message struct smaller than its packet's padded region
  (e.g. `ErrorMessage`, `SampleLoadMessage`, `SampleMemStatusMessage`,
  `BrowseRespMessage`'s entries buffer) could be overrun by the extra padding
  bytes — reproducible as `*** stack smashing detected ***` once round-trip
  tests actually parsed those types back. Also fixed the one real firmware
  caller (`firmware/esp32/main/comm/packet_router.cpp`), which read the
  `payload_size` in/out parameter uninitialized. `payload_size` is now
  correctly treated as an in/out capacity: at most that many bytes are copied,
  and the true byte count copied is returned.

### Changed (protocol)

- **Wire-struct hygiene** (roadmap Phase 0.2): every message struct in
  `firmware/shared/spi_protocol/protocol.h` now has a zero-initializing
  default constructor and a named-argument constructor, and no other
  constructors — this makes each type a non-aggregate, so `Type x = {a, b,
  c};` / designated-initializer construction is now a **compile error**
  instead of a style guideline (`docs/features/inter-mcu- protocol.md` already
  warned about field-order bugs from aggregate init; now the compiler enforces
  it). All ~40 call sites across app and test code were migrated to `Type x(a,
  b, c);`. `SampleMemStatusMessage` gained a bounds-checked `AddEntry()` for
  its fixed `entries[]` array.
- Round-trip tests in `firmware/shared/tests/protocol/message_types_test.cpp`
  are now exhaustive: every message type is both created and parsed back with
  field-level assertions (several were previously create-only), and the four
  types with no coverage at all (`DataRequestMessage`, `StatusRequestMessage`,
  `SampleLoadMessage`, `SampleMemStatusMessage`/ `SampleMemEntryMessage`) now
  have tests. This is what surfaced the `ParseWaveXPacket` overflow above.

## [0.1.0] - 2026-07-02

### Added

- Initial versioned baseline. Dual-MCU sampler/groovebox: ESP32-P4 frontend
  (LVGL touchscreen UI, encoders, MIDI I/O) and Daisy Seed backend (real-time
  audio engine, SD sample streaming, CV outputs), linked over SPI with a
  shared wire protocol.

[Unreleased]: https://github.com/maxamplitude/WaveX/compare/v0.2.1...HEAD
[0.2.1]: https://github.com/maxamplitude/WaveX/compare/v0.2.0...v0.2.1
[0.2.0]: https://github.com/maxamplitude/WaveX/compare/v0.1.0...v0.2.0
[0.1.0]: https://github.com/maxamplitude/WaveX/releases/tag/v0.1.0
