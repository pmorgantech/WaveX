# Analog Voice Board — Audio I/O, VCF/VCA, CV Calibration

**Status:** Deferred Phase 3 target design. Existing Daisy output/CV stubs and
both build configurations remain; no analog hardware acceptance is claimed.

**Target update (2026-09-24):** replace the earlier PCM1690-only output plan
with an audio codec for **eight outputs and two requested inputs**. **AD1938
is the selected codec** (confirmed 2026-09-25). It contains
**eight DAC channels and four ADC channels (two stereo pairs)**. WaveX uses
**eight mono outputs and two mono inputs (one stereo pair)**; leave the other
ADC pair unused.

AD1938 uses **SPI for configuration** and **TDM over SAI1 for audio** (the
target instance on the RT1176; on the Daisy, SAI1 belongs to the onboard codec
— see [architecture §3.3](../architecture.md)). It does not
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
Daisy SAI1 stereo out → shared VCF (SSI2144) → shared VCA (SSI2164) → out
MCP4728 (I2C, 400 kHz):  CH A = cutoff · CH B = resonance · CH C = VCA · CH D = spare
```

- **Build config**: `WAVEX_VOICE_OUTPUT_BACKEND = STEREO_MIX`, `WAVEX_CV_BACKEND = MCP4728`, `WAVEX_ANALOG_CV_GROUPS = 1`.
- **Paraphonic control law**: the shared filter/amp envelope **retriggers on every note-on** and enters release when the **last** active voice releases. Cutoff modulation source = the paraphonic envelope + global LFO; per-voice envelopes still shape each voice digitally (level only) before the sum, which keeps the mix articulate even with one analog VCA.
- **Timing budget**: one MCP4728 fast-write ≈ 225 µs @400 kHz — fits the 1 kHz tick comfortably for a single group. Staged in the control tick, flushed from the main loop (never blocking I2C in the callback — `architecture.md` §7).
- **What Stage A validates**: CV calibration workflow (gain/offset/curvature per `CvCal`), SSI2164 inversion, exponential cutoff mapping, control-tick → CV latency, and the analog signal levels — i.e. everything in §3 below, on one voice group, before committing to the PCB.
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
   → per-voice VCF (SSI2144) → VCA (SSI2164)
   → analog summing bus → main outs
Audio inputs → input conditioning → codec ADC → backend SAI RX
Backend SPI → MCP48CVB28 CV DACs → cutoff, resonance and VCA control
Backend SPI → codec configuration
```

AD1938 has single-ended DAC outputs and differential ADC inputs. Design the
analog conditioning from its datasheet; the earlier PCM1690 differential-output
stage cannot be copied unchanged. The Daisy's onboard SAI1 codec remains the
current stereo path. The RT1176 SAI instance, clock/data routing and ownership
must be resolved for the selected board, not inherited from Daisy SAI2 names.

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

- **VCA (SSI2164)**: control is *inverted* — 0 V ≈ 0 dB (loud), +3.3 V ≈ −100 dB. Invert the envelope before the DAC (`vca_inv = 1 − vca`).
- **VCF (SSI2144)**: exponential cutoff feel via `y = (e^{kx} − 1)/(e^k − 1)`, k ≈ 3, tuned by ear.
- **Per-voice calibration** (`CvCal`): gain/offset per CV + curvature k, calibrated per board: measure corner frequency at cutoff = 0 and 1, fit linear map to the target voltage range; verify VCA "silent is truly silent". Calibration table persists on SD; a UI calibration page walks the procedure.

### Timing rules

- CV values are **staged** in the control tick (audio context) and **flushed** from the main loop via DMA/IT transfers — no blocking bus transactions in the callback (`architecture.md` §7).
- CV update completes within the same 1 ms tick it was staged in (scope-verified gate in roadmap Phase 3).
- Gate outputs are direct GPIO writes (nanoseconds) and may be set in the tick.

## 4. Voice-count contract

Everything above assumes **8 voices × (cutoff, resonance, VCA) + spare CV headroom**. If the voice count or CV-per-voice changes, update in this order: this doc → DAC count/pinout in `pin_config.h` → `CvBus` mapping → TDM slot map. The TDM slot index, voice manager index, and CV channel group for a voice must always be the same number — one voice, one index, everywhere.
