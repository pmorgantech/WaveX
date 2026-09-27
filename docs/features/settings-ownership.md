# Settings ownership

**Status:** As-built, 2026-09-26. This inventory defines save and reset scope.
Settings is a navigation group; it is not a second owner of musical state.

| Setting | Owner / saved location | Default | Apply and reset |
|---|---|---|---|
| Display brightness | Device / ESP32 NVS | 100% | Live preview; Save brightness commits; leaving unsaved restores saved level |
| USB port role | Device / ESP32 NVS | MIDI Device | Save mode; restart applies; independent of Project |
| Pot calibration | Device / ESP32 NVS | Uncalibrated | Explicit calibration save; independent of Project |
| Tempo, clock source | Project / WXP | 120 BPM, internal | Sequencer edits live; Project Save copy retains; New resets |
| Recording mode, quantization | Project / WXP | Play, off | Sequencer edits live; quantization preserves off, step and half-step |
| Global LFO waveform, rate, division, restart mode | Project / WXP | Sine, 1 Hz, free, free-running | Global LFO edits live; Save copy retains; Load/New resets phase and revises readback |
| Track Instrument, MIDI routing, allocation override and mixer | Project / WXP with Instrument snapshots | Empty Tracks, Omni, inherited allocation, unity gain/center/unmuted | Project Save copy/Load; New resets |
| Bank map, Patterns, Songs, Scenes, referenced sample edits | Project / WXP | Empty map/arrangement/scenes, initial Pattern | Existing Project transaction owns save/load/reset |
| Oscillators, envelopes, filters, modulation, per-voice LFO and arp | Instrument / WXI, embedded in Bank or Project snapshot | Instrument defaults | Apply/Revert and Instrument save; Project captures current sound |
| Solo, held keys, expression, transport position, LFO phase, selection and audition | Transient runtime | Cleared at boot | Never serialized as musical settings; Project load stops voices/transport and clears solos |
| MIDI clock output ports | Device / ESP32 NVS | Both available DIN/USB outputs | Settings → MIDI: Off/DIN/USB/Both; Save clock applies after successful commit, independent of Project |
| Screen blanking, rotation, velocity curve | Fixed behavior / build | Five minutes, landscape, unchanged velocity | No editable preference yet |
| CV calibration | Analog backend | Backend defaults | Analog hardware and persistent calibration acceptance remain deferred |

## Project transaction

Project file 1.7 adds an optional global-LFO chunk and preserves the full
quantization value. Older files without that chunk load the default LFO even
when decoder scratch was reused. Old boolean quantization records retain
strict 0/1 validation. Invalid/duplicate LFO records reject the candidate.
Instrument and Bank saves do not own global LFO settings.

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
