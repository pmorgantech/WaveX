# WaveX recording inputs and codec migration

**Design target.** Build two independent mono line inputs, usable as a stereo pair. Keep the connector and line receiver circuit across backend revisions. Put converter-specific scaling, protection and filtering near each codec. See [architecture §3.4](../architecture.md#34-recording-and-backend-migration) and the [Daisy voice board](analog-voice-board.md).

## Shared input board

1. Use the ¼-inch section of the existing combo jacks if it exposes separate tip, ring and sleeve contacts. Verify the part drawing and continuity with TRS and TS plugs inserted. Otherwise use two standard TRS jacks. Label each input **LINE**.
2. Wire tip to hot and ring to cold. A balanced TRS cable carries one mono channel. A TS plug connects the ring contact to sleeve, providing the cold return. Preserve a sleeve return for unbalanced sources. Never permanently ground ring. A stereo headphone output needs a breakout cable to both inputs.
3. Fit symmetrical RF and ESD protection at the jack. Route each pair together, match series impedances, terminate shields at the chassis entry and keep digital return currents out of the audio path.
4. Use one [THAT1286 dual balanced line receiver](https://thatcorp.com/that-1280-series-dual-balanced-line-receiver-ics/) configured for −6 dB, or two THAT1246s. Start with ±12 V analog rails and local bypassing. Each output is single-ended. Put level trim **after** the receiver to preserve common-mode rejection. Check receiver headroom before relying on downstream attenuation.
5. Start with a clean path. Leave test points at the receiver output and converter driver. Defer drive, character filters and passive guitar Hi-Z mode.

**Optional XLR mic input.** Leave the XLR signal contacts unused on the line-only build. For mic support, route each independent XLR pair through a [THAT1512](https://thatcorp.com/datashts/THAT_1510-1512_Datasheet.pdf) with matched bias returns, protection and adjustable gain (roughly +10 to +60 dB). Select mic or line after their respective amplifiers. Keep XLR shield at chassis. No phantom supply. Avoid paralleling the preamp and receiver inputs. An external mic preamp can feed the line-only build.

## Daisy Seed Rev 7 / PCM3060

Keep the onboard stereo recording path at 48 kHz. Confirm board revision first. The [Rev 7 schematic](https://daisy.nyc3.cdn.digitaloceanspaces.com/products/seed/ES_Daisy_Seed_Rev7.pdf) shows 3.6 kΩ and 4.7 µF in series per channel. Drive each input from a low-impedance, ground-referenced buffer. The board already provides AC coupling.

Use the [Seed board rating](https://daisy.nyc3.cdn.digitaloceanspaces.com/products/seed/Daisy_Seed_datasheet_v1-1-5.pdf) of 3.6 Vpp (1.27 Vrms sine) as a conservative starting limit. Measure actual clipping on the assembled board. The [PCM3060](https://www.ti.com/lit/ds/symlink/pcm3060.pdf) chip specification alone excludes the board input network. The optional PCM1690 handles playback only.

## Intended destination after migration to VisionSOM-RT1170 / AD1938

Use one AD1938 (e.g. AD1938YSTZ) for four differential ADCs and eight single-ended DACs. Plan 48 kHz audio over SAI/TDM and SPI control. Verify module routing, clock ownership, slot mapping and startup mute on the target hardware.

- **ADC1/2** record the two external channels. Follow [AD1938 Rev E, p. 30, Fig. 29](https://www.analog.com/media/en/technical-documentation/data-sheets/AD1938.pdf#page=30). One dual op-amp per input generates opposite phases from the single-ended receiver output. AC-couple both legs through the specified RC networks. The codec establishes its 1.5 V common mode. At nominal unity gain per leg, 0.95 Vrms at the driver input gives 1.9 Vrms differential full scale. A dedicated fully differential amplifier is optional.
- **ADC3/4** are spare. Reserve optional footprints for stereo resampling after the analog mixer. Keep monitoring feedback disabled. Verify unused input termination before layout.
- **DAC1–8** feed one voice each. Use Figs. 31–32 as starting points for single-ended reconstruction filtering, DC removal and scaling from 2.48 Vpp nominal full scale to the VCF/VCA chain. Omit the PCM1690 differential subtraction stages.

## Gain and bring-up

- Example hot-line setting for +18 dBu peaks (6.16 Vrms sine) uses −6 dB at the receiver and approximately −14 dB after it (e.g. 10 kΩ series, 2.49 kΩ shunt into a high-impedance buffer). This gives about 0.62 Vrms, roughly −6.3 dBFS on the Seed or −3.8 dBFS with Fig. 29. Allow less attenuation for quieter sources. Calibrate each board.
- Verify hot balanced and TS inputs independently. Check receiver common-mode limits, clipping at every stage, power sequencing and overload protection before attaching the codec. Add a matched input pad if the receiver overloads. A downstream trim cannot correct earlier clipping. +24 dBu handling remains unverified.
- Capture raw samples with processing and monitoring off. Compare a calibrated direct driver feed against the complete path at equal recorded level (within 0.1 dB). Retain the converter interface in both tests. Check a 997 Hz tone, sweep, terminated noise, common-mode rejection, crosstalk and clipping onset with display and SD active and idle. Compare backends using the same source and receiver. This isolates front-end changes and avoids playback coloration.
