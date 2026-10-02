# Arpeggiator

**Status:** implemented as Track performance on Play, with host and selected
board checks. Physical MIDI timing, listening, persistence combinations and
full-load acceptance remain open in [HV-031](../hardware-validation.md#hv-031--arpeggiator).
Implementation was authorized ahead of callback-capacity remediation; it does
not close the existing 85.3713% finding or a phase gate.

## Contents

- [Model and lifetime](#model-and-lifetime)
- [Editing and persistence](#editing-and-persistence)
- [Related](#related)

## Model and lifetime

Each Track owns one `Arp::Config`; its immutable prepared snapshot carries that
performance configuration, defined in
[arp_config.hpp](../../firmware/shared/audio/arp_config.hpp). The eight controls
are enable, mode, division, octaves, gate, latch, velocity mode and fixed velocity.
Six modes provide up, down, inclusive/exclusive up-down, as-played and seeded
random order. Up to sixteen held press identities expand over one to four
octaves; overflow refuses another held entry without corrupting existing keys.
Latch keeps the released chord until the first new press after all keys are up.

The callback intercepts enabled Track note input before prepared zone
resolution. Generated notes use the existing voice budget and group identity;
gate expiry releases only the admitted arp group. A stale physical release
cannot stop a newer press with the same pitch. Disable, rebind and stop fences
retire arp-owned groups through the same voice lifetime rules.

The HAL-free generator lives in `sequencer/arpeggiator.hpp`; `audio/arp_runtime.hpp`
adds bounded Track state, integer frame scheduling and voice-group gates. Arp
notes join the chronologically rendered sequencer events. Running transport uses
the sequencer's straight 96-PPQN timebase, excluding swing. Stopped transport uses
an integer free-running grid at the current tempo. Both derive rate conversion
from the scheduler-owned sample rate and tempo. Generated note-on/off pairs
feed the melodic live recorder with their own identities. Onset admission and
late-event catch-up both use rounded audio frames: a tick just before a block
boundary is still admitted if it rounds to that block's first frame.

## Editing and persistence

Play → Arp exposes all eight fields; Shift → Arp toggles it from Pads or Keys.
Changes apply automatically through a Track-performance revision, separate from
Instrument sound edits. Instrument Apply/Revert, sample assignment, WXI recall
and Program Change preserve the Track mode. Bank staging inherits performance;
Project Save captures it, Load restores it, and New disables it. WXP 1.9 adds an
optional fixed sixteen-Track performance chunk; missing chunks default to Off,
including when decoding into reused scratch. Legacy WXI arp chunks remain
readable and validated, but Instrument import ignores them and new writers omit
them. Loading a sound cannot silently enable a performance mode.
Protocol 12 is required on both MCUs because the revision domain has changed;
the legacy INST message names and payload sizes remain. GET stays readable during
Project/Bank transactions; SET returns busy without changing either owner. The
request/sync pair is defined in [protocol.h](../../firmware/shared/spi_protocol/protocol.h) and
mirrored in the [protocol reference](inter-mcu-protocol.md#recording-arpeggiator-and-performance-controls).
Retained completion IDs support read recovery without replaying mutations.

Host tests cover mode endpoints, octave ordering, latch/press identity, owned
release groups, persistence, revisions and ten-minute exact frame grids for
free-run and transport. The 2026-10-01 paired HIL check exercised Play Arp,
sound Revert, Project Save/New/Load and generated voice admission; its image
identities and remaining ownership checks are recorded in HV-031. Host grids do
not prove ten-minute
physical MIDI-clock alignment; hearing every mode, recording generated notes,
save/reload combinations and sustained callback pressure remain in HV-031.

## Related

- [Roadmap](../roadmap.md)
- [Melodic sequencing](melodic-sequencing.md)
- [Track and Instrument model](track-and-patch-model.md)
- [Callback measurements](../callback-performance-log.md)
