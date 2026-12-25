# WaveX recording inputs and codec migration

**Design target.** Build two independent mono line inputs, usable as a stereo pair. Keep the connector and line receiver circuit across backend revisions. Put converter-specific scaling, protection and filtering near each codec. See [architecture §3.4](../architecture.md#34-recording-and-backend-migration) and the [Daisy voice board](analog-voice-board.md).

## Shared input board

1. Use the ¼-inch section of the existing combo jacks if it exposes separate tip, ring and sleeve contacts. Verify the part drawing and continuity with TRS and TS plugs inserted. Otherwise use two standard TRS jacks. Label each input **LINE**.
2. Wire tip to hot and ring to cold. A balanced TRS cable carries one mono channel. A TS plug connects the ring contact to sleeve, providing the cold return. Preserve a sleeve return for unbalanced sources. Never permanently ground ring. A stereo headphone output needs a breakout cable to both inputs.
3. Fit symmetrical RF and ESD protection at the jack. Route each pair together, match series impedances, terminate shields at the chassis entry and keep digital return currents out of the audio path.
4. Use one [THAT1286 dual balanced line receiver](https://thatcorp.com/that-1280-series-dual-balanced-line-receiver-ics/) configured for −6 dB, or two THAT1246s. Start with ±12 V analog rails and local bypassing. Each output is single-ended. Put level trim **after** the receiver to preserve common-mode rejection. Check receiver headroom before relying on downstream attenuation.
5. Start with a clean path. Leave test points at the receiver output and converter driver. Defer drive, character filters and passive guitar Hi-Z mode.

**Optional XLR mic input.** Leave the XLR signal contacts unused on the line-only build. For mic support, route each independent XLR pair through a [THAT1512](https://thatcorp.com/datashts/THAT_1510-1512_Datasheet.pdf) with matched bias returns, protection and adjustable gain (roughly +10 to +60 dB). Select mic or line after their respective amplifiers. Keep XLR shield at chassis. No phantom supply. Avoid paralleling the preamp and receiver inputs. An external mic preamp can feed the line-only build.

## Prototype schematic • revision A

Build sheets 1 and 2 once for stereo using the right-channel substitutions. Populate **one** sheet 3 option. Matching net names connect across sheets. The ¼-inch inputs are line only. No XLR wiring or microphone power is included.

![Balanced TRS receiver and connector protection](line-1.svg)

![Variable gain and complementary outputs](line-2.svg)

![Alternative Seed and AD1938 connections](line-3.svg)

### Assembly and protection

- Follow [THAT1286 Fig. 1](https://www.thatcorp.com/datashts/THAT_1280-Series_Datasheet.pdf) for the internal 12 kΩ / 6 kΩ ratios. Short each sense terminal directly to its own output. Use ±12 V locally bypassed to AGND, with 10 µF bulk per rail near the board entry. Keep gain pot traces short.
- Put [PESD12VL1BA](https://assets.nexperia.com/documents/data-sheet/PESD12VL1BA.pdf) devices immediately beside the jacks with short chassis returns. Each has 12 V reverse standoff. Limit initial tests to +18 dBu sine (8.71 V peak differential) and keep each conductor within ±12 V relative to chassis, including common mode. The TVS handles ESD transients. It does **not** protect against sustained DC, phantom power or speaker outputs.
- U2/U3 are standard eight-pin [TLV9062](https://www.ti.com/lit/ds/symlink/tlv9062.pdf) dual op-amps. Use VDRV only, never ±12 V. Use 16 V or higher for C7/C9 and C14/C15, 25 V or higher for U1 bypass. R5/R9 limit overload current into the input protection network (15 V across 10 kΩ gives 1.5 mA). The series resistors and limited output rails reduce risk but do not guarantee fault tolerance.
- Supply the receiver and codec board together. Avoid driving unpowered circuitry. Check back-feeding, rail rise/fall, capacitor charging, overload recovery and ADC pin excursions with a scope. Mute monitoring during startup. Digital mute does not protect the analog pins. Verify the chassis return with USB and external audio equipment connected.
- For DC checks on the bench without an AD1938, emulate CM with a quiet 1.5 V source. Remove that source before connecting the real codec. At zero input both op-amp outputs should sit at BIAS. Use the actual codec CM only for high-impedance bias inputs and bypass it at the codec. Verify stability at the maximum gain and with the fitted output filters.

### Level settings

RV1 and RV2 are independent 20 kΩ linear potentiometers. Connect the CCW end to R6/R10 and strap the wiper to the CW end and output. The minimum is a hot-line pad, **not a mute**. An open wiper leaves maximum track resistance. Start at minimum and use the ADC meters. Use a dual-gang pot if a common stereo control is preferred and check tracking.

| Resistance in feedback pot | Gain from jack to POS, nominal | Gain from jack to POS minus NEG |
|---|---:|---:|
| 0 Ω | −20.0 dB | −14.0 dB |
| 8 kΩ | −6.0 dB | 0.0 dB |
| 20 kΩ | +0.8 dB | +6.8 dB |

Midband estimates neglect loading and tolerances. Each leg has magnitude 6000 / (12000 + 47) × (2000 + RV) / 10000 relative to tip minus ring. The 4.7 µF input coupling capacitor and 10 kΩ input resistor give about 3.4 Hz. The 33 pF feedback capacitor gives a minimum pole around 219 kHz. Check frequency response and channel matching on the assembled unit. Keep the −6 dB receiver and omit the earlier fixed divider when using this circuit.

## Daisy Seed Rev 7 / PCM3060

Keep the onboard stereo recording path at 48 kHz. Confirm board revision first. The [Rev 7 schematic](https://daisy.nyc3.cdn.digitaloceanspaces.com/products/seed/ES_Daisy_Seed_Rev7.pdf) shows 3.6 kΩ and 4.7 µF in series per channel. Sheet 3A uses a quiet regulated 5 V supply with a shared 2.5 V bias divider. C14/C15 isolate that DC bias and R14/R16 hold the external Seed inputs near ground. Retain the Seed’s own coupling network. NEG still drives the second inverter.

Use the [Seed board rating](https://daisy.nyc3.cdn.digitaloceanspaces.com/products/seed/Daisy_Seed_datasheet_v1-1-5.pdf) of 3.6 Vpp (1.27 Vrms sine) as a conservative starting limit. Measure actual clipping on the assembled board. The [PCM3060](https://www.ti.com/lit/ds/symlink/pcm3060.pdf) chip specification alone excludes the board input network. The optional PCM1690 handles playback only.

## Intended destination after migration to VisionSOM-RT1170 / AD1938

Use one AD1938 (e.g. AD1938YSTZ) for four differential ADCs and eight single-ended DACs. Plan 48 kHz audio over SAI/TDM and SPI control. Verify module routing, clock ownership, slot mapping and startup mute on the target hardware.

- **ADC1L and ADC1R** record the external channels. Sheet 3B adapts [AD1938 Rev E, pp. 13 and 30](https://www.analog.com/media/en/technical-documentation/data-sheets/AD1938.pdf). Figure 29 uses AC coupling. Here the dual amplifiers run on the same 3.3 V analog supply as the codec, with both noninverting inputs referenced to CM. This allows DC coupling through the 237 Ω resistors. Do not use the Daisy 2.5 V bias here. Nominal full scale is 1.9 Vrms differential or 0.95 Vrms per leg around 1.5 V. Confirm common-mode tracking and output swing under load before full-scale tests.
- **ADC2L and ADC2R** are spare. Reserve optional footprints for stereo resampling after the analog mixer. Keep monitoring feedback disabled. Verify unused input termination before layout.
- **DAC1–8** feed one voice each. Use Figs. 31–32 as starting points for single-ended reconstruction filtering, DC removal and scaling from 2.48 Vpp nominal full scale to the VCF/VCA chain. Omit the PCM1690 differential subtraction stages.

## Gain and bring-up

- At +18 dBu and minimum gain expect roughly 0.61 Vrms per leg before the output network. This is approximately −6.3 dBFS on the Seed and −3.8 dBFS on the AD1938 before loading. Begin with 100 mVrms at 1 kHz and RV = 8 kΩ. Expect 50 mVrms at RX and each driver leg, and 100 mVrms differentially. Check polarity and both TS and TRS operation.
- Verify hot balanced and TS inputs independently. Check receiver common-mode limits, clipping at every stage, power sequencing and overload protection before attaching the codec. Add a matched input pad if the receiver overloads. A downstream trim cannot correct earlier clipping. +24 dBu handling remains unverified.
- Capture raw samples with processing and monitoring off. Compare a calibrated direct driver feed against the complete path at equal recorded level (within 0.1 dB). Retain the converter interface in both tests. Check a 997 Hz tone, sweep, terminated noise, common-mode rejection, crosstalk and clipping onset with display and SD active and idle. Compare backends using the same source and receiver. This isolates front-end changes and avoids playback coloration.
