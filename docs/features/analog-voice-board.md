# Analog Voice Board — Audio I/O, VCF, VC Mixer, CV Calibration

**Status:** Deferred Phase 3 target design. Existing Daisy output/CV stubs and
both build configurations remain; no analog hardware acceptance is claimed.

**Target update (2026-09-24):** replace the earlier PCM1690-only output plan
with an audio codec for **eight outputs and two requested inputs**. **AD1938
is the selected codec** (confirmed 2026-09-25). It contains
**eight DAC channels and four ADC channels (two stereo pairs)**. WaveX uses
**eight mono outputs and two mono inputs (one stereo pair)**; leave the other
ADC pair unused.

AD1938 uses **SPI for configuration** and **TDM over SAI1 on the VisionSOM-RT1176**
for audio (decided 2026-09-27; the Daisy keeps its onboard codec on its own
SAI1 — see [architecture §3.3](../architecture.md)). It does not
require I2C. [PCA9956B](https://www.nxp.com/docs/en/data-sheet/PCA9956B.pdf) is
the frontend's 24-channel I2C LED driver, not the audio codec.
See [AD1938 product information](https://www.analog.com/en/products/ad1938.html)
and [its datasheet](https://www.analog.com/media/en/technical-documentation/data-sheets/ad1938.pdf).

CV control uses **four MCP48CVB28** eight-channel, 12-bit SPI DACs without
nonvolatile memory to drive the analog filter and mix circuitry: four devices
provide 32 outputs, and the design should leave room for **six to eight**
devices (48–64 outputs). MCP48CMB28 includes
nonvolatile MTP memory. See the manufacturer pages for
[CVB28](https://www.microchip.com/en-us/product/mcp48cvb28) and
[CMB28](https://www.microchip.com/en-us/product/mcp48cmb28).
**These CV DACs and AD1938 do not require backend I2C.** Retaining the older
MCP4728 prototype would require I2C.

**Branch cross-check:** `feat/rt1176-backend`, inspected 2026-09-24, still names
PCM1690 and MCP48CMB28 in its analog design. Its migration plan identifies a
NAU88C22YG carrier codec, not AD1938. That carrier bring-up option is distinct
from this multi-output target; the branch does not settle the replacement codec.

## 0. Stage A — Paraphonic Prototype (stereo codec + MCP4728)

Retained, disabled prototype design; no board is fitted: all voices sum digitally to the **SAI1 stereo codec output**, which feeds **one shared analog VCF/VCA pair**; a single **MCP4728** provides the CVs.

```
Daisy SAI1 stereo out → shared VCF (SSI2140) → one SSI2190 mixer channel (level) → out
MCP4728 (I2C, 400 kHz):  CH A = cutoff · CH B = resonance · CH C = level · CH D = spare
```

- **Build config**: `WAVEX_VOICE_OUTPUT_BACKEND = STEREO_MIX`, `WAVEX_CV_BACKEND = MCP4728`, `WAVEX_ANALOG_CV_GROUPS = 1`.
- **Paraphonic control law**: the shared filter/amp envelope **retriggers on every note-on** and enters release when the **last** active voice releases. Cutoff modulation source = the paraphonic envelope + global LFO; per-voice envelopes still shape each voice digitally (level only) before the sum, which keeps the mix articulate even with one analog VCA.
- **Timing budget**: one MCP4728 fast-write ≈ 225 µs @400 kHz — fits the 1 kHz tick comfortably for a single group. Staged in the control tick, flushed from the main loop (never blocking I2C in the callback — `architecture.md` §7).
- **What Stage A validates**: CV calibration workflow (gain/offset/curvature per `CvCal`), SSI2190 linear level law and mute, SSI2140 cutoff scaling, control-tick → CV latency, and the analog signal levels — i.e. everything in §3 below, on one voice group, before committing to the PCB.
- **What it cannot validate**: TDM slot ordering, per-voice CV fan-out timing, inter-channel crosstalk on the voice board.

### Stage A → Stage B transition checklist

1. Flip flags: `VOICE_OUTPUT_BACKEND = TDM8`, `CV_BACKEND = MCP48`, `ANALOG_CV_GROUPS = 8` — nothing above the CV group router changes (`architecture.md` §5.4).
2. Selected codec bring-up (§2) and bidirectional channel/slot verification.
3. Re-run the §3 calibration per voice; the Stage-A calibration procedure and UI page are reused, table already sized for 8 groups.
4. Keep the Stage A configuration buildable in CI (a cheap compile matrix over both flag sets) — it remains the fallback/bring-up config for new boards.

## 1. Signal chain (Stage B target)

```text
Backend SAI1 TX → AD1938 DAC (eight channels)
   → output reconstruction/conditioning
   → per-voice VCF (SSI2140)
   → SSI2190 mixer channels: one on the left bus and one on the right bus per voice
     (level × pan), current outputs paralleled per bus → I/V stage → main outs
Audio inputs → input conditioning → codec ADC → backend SAI RX
Backend SPI → MCP48CVB28 CV DACs → cutoff, resonance, left and right level
Backend SPI → codec configuration
```

AD1938 has single-ended DAC outputs and differential ADC inputs. Design the
analog conditioning from its datasheet; the earlier PCM1690 differential-output
stage cannot be copied unchanged. The Daisy's onboard SAI1 codec remains the
current stereo path. The AD1938 goes on RT1176 SAI1; its clock/data routing
and ownership must be resolved for that board, not inherited from Daisy SAI2
names.

## 2. Codec bring-up checklist

1. Map eight mono outputs and two mono inputs (one stereo pair) on the
   AD1938, leaving the second ADC pair unused.
2. Validate supplies, reset, clock source, SAI TX/RX format and channel/slot
   mapping against the selected codec and backend board. Do not reuse PCM1690
   register definitions or its I2C initialization for AD1938.
3. Implement SPI register configuration/readback, then prove clocks and digital
   audio transport with the analog outputs muted before enabling output.
4. Verify eight distinct output test tones and every intended input channel;
   measure levels, noise and loopback before connecting the analog voice paths.
5. Use DMA buffers with the target's alignment/cache/ownership discipline and
   measure callback headroom under simultaneous input/output and CV traffic.

Existing `WAVEX_PCM1690_*` configuration and `TdmVoiceSink` are retained
scaffolding, not an AD1938 driver. Hardware pins and flags remain owned by
`pin_config.h` and `hardware_config.h`; implementation must reconcile them.

## 3. CV subsystem

### Hardware (Stage B target — implementation deferred)

Stage A retains the disabled **MCP4728** I2C prototype backend. Stage B targets
**at least 4× MCP48CVB28** (SPI, eight channels, 12-bit, volatile-only), with
shared SPI and per-device chip select. Four devices provide 32 CV outputs,
enough for eight groups of four; final allocation and connectivity remain open.
Authoritative pin assignments remain in `pin_config.h`; existing MCP48CMB28
reservations require reconciliation during hardware implementation.

Budget check at the 1 kHz control tick, 8 voices × 3 CVs = 24 channels/tick:
- I2C @400 kHz: ~25 µs/byte → a 4-ch fast write ≈ 225 µs; 6 devices ≈ 1.35 ms → **does not fit the tick**. Multiple I2C buses or 1 MHz FM+ would still be marginal.
- SPI @12 MHz: 24-bit frame ≈ 2 µs + CS overhead; 24 channels ≪ 100 µs → comfortable, and DMA-able.

**Recommendation**: SPI DACs for the Stage B voice board; the MCP4728 is the sanctioned Stage A backend, not a scaling path.

### Control mapping (validated design from prototyping, keep)

The part change to **SSI2140 / SSI2190 (likely, 2026-09-27)** invalidates the
SSI2144/SSI2164 mapping validated on the earlier prototype (inverted VCA
control; `y = (e^{kx} − 1)/(e^k − 1)` cutoff curve). The laws below come from
the datasheets and are unverified on hardware.

- **Level and pan (SSI2190), driven straight from the DAC.** Each channel's
  CTRL pin takes a current, 0 µA (mute) to 100 µA (full on, unity gain in the
  datasheet's Figure 1), referenced to CTRL REF, with a *linear* gain law
  (`gain = I_CTRL / 100 µA`); absolute maximum is 500 µA. A single series
  resistor from an MCP48CVB28 output makes it voltage-controlled: size it so
  the DAC's full-scale output gives 100 µA (the datasheet's 49.9 kΩ for 0–5 V;
  about 33 kΩ for 0–3.3 V). No op-amp stage is needed. Each voice uses two
  mixer channels, one on the left-bus SSI2190 and one on the right-bus
  SSI2190, each on its own DAC channel. The backend computes
  `CV_L = g·cos θ`, `CV_R = g·sin θ` (constant-power pan) and any dB curve
  digitally, since the chip's law is linear, not exponential. Considerations:
  - **Low-level resolution.** A linear 12-bit code gives about 4 codes at
    −60 dB, so slow fades to silence will step. Smooth CV at the control tick,
    and measure zipper noise; the 1 kHz update rate is the other half of this.
  - **True mute.** DAC offset near code 0 leaves a small control current.
    The datasheet suggests biasing CTRL REF slightly positive (it gives
    +100 mV as an example) to create a mute region; the resistor then spans
    CTRL REF to the DAC full scale.
  - **Control feedthrough** is typically −60 dB; fast CV steps can click.
    Use the datasheet's offset trim if measurements need it.
  - **Chip count.** One SSI2190 has one output, so a bus cannot share a chip
    with the other bus. Eight voices × two buses = 16 channels: two SSI2190
    per bus, four in total, leaving eight spare channels (effects returns,
    audio-input monitoring). Current outputs parallel onto one I/V stage per bus.
  - Do not ground unused CTRL inputs; leave them unconnected (datasheet).
- **Cutoff (SSI2140).** EXPO CTRL is exponential at about −18 mV/octave, so a
  DAC cannot drive it directly: it needs an attenuating, offsetting (and
  inverting if more DAC code should mean higher cutoff) scaling stage, with
  the optional tempco resistor for temperature compensation. The chip already
  provides the exponential law, so software maps cutoff *linearly in octaves*
  and calibration fits gain/offset per voice.
- **Resonance (SSI2140).** Q CTRL is a ground-referenced current input,
  0 µA (none) to 500 µA (maximum); a DAC plus series resistor drives it, as
  with the SSI2190. The datasheet notes the filter is close to
  self-oscillation near 200 µA; set the resistor to cap the usable range.
- **Per-voice calibration** (`CvCal`): gain/offset per CV, calibrated per board: measure corner frequency at two cutoff codes and fit the octave scale and offset; for each SSI2190 channel measure unity and mute codes and verify "silent is truly silent"; match left/right channel gain so pan is centred. Calibration table persists on SD; a UI calibration page walks the procedure.

### Timing rules

- CV values are **staged** in the control tick (audio context) and **flushed** from the main loop via DMA/IT transfers — no blocking bus transactions in the callback (`architecture.md` §7).
- CV update completes within the same 1 ms tick it was staged in (scope-verified gate in roadmap Phase 3).
- Gate outputs are direct GPIO writes (nanoseconds) and may be set in the tick.

## 4. Voice-count contract

Everything above assumes **8 voices × (cutoff, resonance, left level, right level)** = 32 CV, exactly four MCP48CVB28; more CV per voice needs the 6–8 DAC expansion. If the voice count or CV-per-voice changes, update in this order: this doc → DAC count/pinout in `pin_config.h` → `CvBus` mapping → TDM slot map. The TDM slot index, voice manager index, and CV channel group for a voice must always be the same number — one voice, one index, everywhere.
