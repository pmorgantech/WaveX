# WaveX Component Decisions

## Backend Processor

### NXP i.MX RT1176

Module: SOMLabs VisionSOM-RT117x
Status: Selected

Purpose:

- main audio engine
- sample playback
- DSP
- audio/TDM
- control generation

References:

- [VisionSOM-RT117x datasheet and pinout](../datasheets/VisionSOM-RT117x_Datasheet_and_Pinout.pdf)
- [RT1170 consumer B-silicon datasheet](../datasheets/IMXRT1170BCEC.pdf) (assumed; confirm fitted silicon on arrival)
- [RT1170 reference manual](../datasheets/IMXRT1170RM.pdf)

Do not assign processor pins without checking the SOM pinout.

---

## Analog Filter

### SSI2140

Status: Likely (2026-09-27)

Supply:

- ±4 V to ±16 V (datasheet); rail choice open

Purpose:

- per-voice analog VCF; exponential cutoff (about −18 mV/octave, needs a
  DAC scaling stage), current-controlled resonance (0–500 µA)

Reference:

- [SSI2140 datasheet](../datasheets/SSI2140.pdf)

---

## VCA / Pan

### SSI2190

Status: Likely (2026-09-27)

Supply:

- ±4 V to ±18 V (datasheet); rail choice open

Purpose:

- 6-into-1 voltage-controlled mixer: per-voice level and stereo pan, one
  channel per voice per bus, each CTRL driven from a DAC through a series
  resistor (0–100 µA, linear). Four devices for eight voices (two per bus).
  See [analog voice board §3](../../docs/features/analog-voice-board.md).

Reference:

- [SSI2190 datasheet](../datasheets/SSI2190.pdf)
