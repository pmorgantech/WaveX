# Settings ownership

**Status:** As-built, 2026-09-26. This inventory defines save and reset scope.
Settings is a navigation group; it is not a second owner of musical state.

| Setting | Owner / saved location | Default | Apply and reset |
|---|---|---|---|
| Display brightness and blanking | Device / ESP32 NVS, one display record | 100%, five minutes | Brightness previews live; Save display commits both; leaving unsaved restores saved brightness. Blanking Off/1/5/10/30 minutes applies after successful save |
| USB port role | Device / ESP32 NVS | MIDI Device | Save mode; restart applies; independent of Project |
| Pot calibration | Device / ESP32 NVS | Uncalibrated | Explicit calibration save; independent of Project |
| Tempo, clock source | Project / WXP | 120 BPM, internal | Sequencer edits live; Project Save copy retains; New resets |
| Recording mode, quantization | Project / WXP | Play, off | Sequencer edits live; quantization preserves off, step and half-step |
| Global LFO waveform, rate, division, restart mode | Project / WXP | Sine, 1 Hz, free, free-running | Global LFO edits live; Save copy retains; Load/New resets phase and revises readback |
| Track Preset slot, MIDI routing, allocation override and mixer | Project / WXP (the Preset slot names a Preset of the Project's `sounds.wxb`) | Empty Tracks, Omni, inherited allocation, unity gain/center/unmuted | Project Save/Save as/Load; New resets |
| Voice Pool, Patterns, Songs, Scenes, referenced sample edits | Project / WXP | Empty Pool/arrangement/scenes, initial Pattern | Existing Project transaction owns save/load/reset |
| Oscillators, envelopes, filters, modulation, per-voice LFO and arp | Voice / WXV, embedded in Bank or Project snapshot | Voice defaults | Apply/Revert and Voice save; Project captures current sound |
| Solo, held keys, expression, transport position, LFO phase, selection and audition | Transient runtime | Cleared at boot | Never serialized as musical settings; Project load stops voices/transport and clears solos |
| MIDI clock output ports | Device / ESP32 NVS | Both available DIN/USB outputs | Settings → MIDI: Off/DIN/USB/Both; Save clock applies after successful commit, independent of Project |
| MIDI input velocity curve | Device / ESP32 NVS | Linear | Settings → MIDI: Linear/Soft/Hard/Fixed 100; Save curve applies to future DIN/USB presses after successful commit |
| Rotation | Fixed behavior / build | Landscape | No editable preference yet |
| CV calibration | Analog backend | Backend defaults | Analog hardware and persistent calibration acceptance remain deferred |

## Project transaction

Project file 1.7 adds an optional global-LFO chunk and preserves the full
quantization value. Older files without that chunk load the default LFO even
when decoder scratch was reused. Old boolean quantization records retain
strict 0/1 validation. Invalid/duplicate LFO records reject the candidate.
Voice and Bank saves do not own global LFO settings.

The foreground captures accepted LFO settings while Project edits are gated.
Load/New restores them only at the successful Project commit, through the
existing immutable callback mailbox; failed loads leave them unchanged.
Restoration increments the LFO revision and resets phase, so stale UI writes
cannot overwrite the loaded settings. Concurrent SET/RESET replies report
Project busy. No audio callback processing was added.

Device NVS stores remain separate from Project files and card formatting.
Read/write errors never erase the shared NVS partition or calibration. There
is no implemented all-device factory reset; use each settings page's explicit
save. Reboot, power interruption and physical acceptance remain open in
[HV-041](../hardware-validation.md#hv-041--settings-ownership-and-project-restoration).

## MIDI clock output routing

Settings → MIDI edits a draft output mask. **Save clock** persists and applies
Off, DIN, USB or Both without changing the Project clock source or the USB port
role. Only available output ports can transmit. Disabling a port clears queued
clock/transport/position traffic and queues a final Stop; an already-owned port
transfer may finish first. Newly enabled ports receive subsequent messages;
no synthetic Start or position is invented. Stop/restart transport to synchronize
a newly connected receiver. External-clock input is not echoed by this setting.

A missing preference defaults to Both. Invalid/unreadable records fall back to
Both with a visible error. A failed save retains the active and saved selection;
NVS is never erased. The application service task owns writes, and the output
queue lock owns route changes. Physical routing, restart and external receiver
checks remain in HV-041e/HV-014.

## Display inactivity

**Save display** stores brightness and blanking timeout together as one NVS
integer record. Existing brightness-only records migrate on read with the
five-minute timeout; saving writes the new record. Invalid records use defaults
and report an error. Failed saves retain both confirmed values.

Blanking supports Off, 1, 5, 10 or 30 minutes. A confirmed timeout change starts
a fresh inactivity interval; repeated polls do not reset it. Off wakes a blank
panel. Touch/button/encoder activity wakes at the selected brightness. The UI
service owns backlight I/O and only marks wake complete after a successful
hardware write. MIDI/transport and audio keep running while the screen is blank.
Physical timing and wake/recovery acceptance remain in HV-041f/HV-018c.

## MIDI input velocity

**Save curve** persists Linear, Soft, Hard or Fixed 100 independently of the
Project. Linear preserves input. Hard uses rounded `v²/127` with a minimum
press velocity of 1; Soft uses its reflected curve; Fixed maps presses to 100.
All preserve zero-velocity release semantics. Missing preferences use Linear;
invalid/unreadable records report an error and use Linear without erasing NVS.
Failed saves retain the confirmed curve and permit retry.

DIN, USB Device and USB Host share one mapping at MIDI note admission, before
routing/velocity-zone selection on Daisy. Existing held-note identities and
releases remain intact when the curve changes. Panel/Track-addressed notes and
programmed Pattern velocities bypass this input preference. The MIDI path reads
one atomic choice and performs no NVS I/O. Physical/playing checks are HV-041g.
