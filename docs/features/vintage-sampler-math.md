# Vintage sampler math at a fixed 48 kHz engine rate

**Status:** research models below are distinct from the current implementation,
except the explicitly labeled DOC32 section at the end.
[EII Process](offline-sample-editing.md#eii-preparation-as-built-groundwork-2026-09-28)
now filters/resamples to 27,778 Hz, normalizes and DPCM-codes into a resident PCM16
version with Undo. Independent Interpolated/Held oscillator selection implements
a host-grid hold; fractional DAC-edge reconstruction and analog transfer matching
remain research. The smooth logarithmic quantizer below is not the G.711-level
approximation used by Process. Hardware/listening/DWT acceptance remains open
at [HV-043](../hardware-validation.md#hv-043--eii-offline-preparation-and-tagging).

## Contents

- [Mirage DOC32 as built](#mirage-doc32-as-built-2026-09-30)
- [EII playback as built (2026-12-12)](#eii-playback-as-built-2026-12-12)
- [DSS-1 playback as built (2026-12-12)](#dss-1-playback-as-built-2026-12-12)
- [Hardware research — 2026-12-11](#hardware-research--2026-12-11)
- [Data and ownership](#data-and-ownership)
- [Capture clock and playback clock](#capture-clock-and-playback-clock)
- [Companding with an exact zero](#companding-with-an-exact-zero)
- [Capture filtering](#capture-filtering)
- [Reconstructing a moving DAC clock](#reconstructing-a-moving-dac-clock)
- [Musical filter and saturation](#musical-filter-and-saturation)
- [Runtime cost and ARM library choices](#runtime-cost-and-arm-library-choices)
- [Numerical evidence and remaining work](#numerical-evidence-and-remaining-work)
- [Historical confidence and related references](#historical-confidence-and-related-references)

## Data and ownership

Keep the existing Sample Pool / Voice / Zone ownership described in the
[instrument model](voice-model.md). These are conceptual fields to resolve
within that model, not a new file format or voice hierarchy:

| Entity | Authoritative data | Lifetime / constraint |
|---|---|---|
| Preparation recipe | Source identity, capture rate, input trim, capture filter, compander/quantizer version | Saved with a newly rendered asset; original remains unchanged |
| Prepared asset | Decoded PCM16, actual capture rate, root/tuning, remapped sample/loop markers | Immutable during playback; decoded PCM saves callback work but gives no 8-bit storage saving |
| Playback settings | Reconstruction choice, post-filter, optional saturation | Saved sound settings; complete schema remains to be designed |
| Sounding voice | Fractional source position, held value, filter state, current rate ratio | Private runtime state; stereo channels share timing and retain separate signal state |
| Engine | 48,000 output frames/second | Fixed independently of all voice clocks |

Do not resample the prepared asset back to 48 kHz and then lose its capture-rate
identity. A complete offline print remains useful for a fixed-pitch one-shot,
but later transposition moves its baked filter/saturation response too. The
requested live mode must regenerate playback artifacts at each played pitch.

## Capture clock and playback clock

Let `Fc` be the asset's capture rate, `Fe = 48000`, and `s` the pitch interval in
semitones, including fine tuning in hundredths of a semitone. Apply the existing
note/root/tuning calculation exactly once:

```text
r = 2^(s / 12)
Fv = Fc * r                       virtual playback clock, Hz
increment = Fv / Fe               source frames per output frame
u[n + 1] = u[n] + increment       fractional source position
```

For a 27,700 Hz asset:

| Pitch | Virtual clock | Source increment at 48 kHz | Duration relative to root |
|---|---:|---:|---:|
| −12 semitones | 13,850 Hz | 0.288541667 | 2× |
| Root | 27,700 Hz | 0.577083333 | 1× |
| +12 semitones | 55,400 Hz | 1.154166667 | 0.5× |

The +12 case is valid even though the virtual clock exceeds the output rate.
It can contain two DAC transitions between output frames. Filtering a held
signal requires accounting for both; merely selecting the last source value
misses their contribution. Preserve fractional position across blocks. Define
note-on clock phase, loop boundaries, release and pitch-modulation interpolation
before implementing them; the numerical experiment below covers constant pitch.

For time-varying pitch, source position is the integral of `Fc * r(t)`;
transitions occur when that position crosses an integer. Glide changes this
trajectory continuously. It must not reset the clock or recapture the sample.
Arbitrary-time evaluation and interpolation are covered by
[Smith's resampling reference](https://ccrma.stanford.edu/~jos/resample/).

## Companding with an exact zero

The smooth compressor is useful as a creative model, with `mu = 255`:

```text
C(x) = sign(x) * log1p(mu * abs(x)) / log1p(mu)
E(y) = sign(y) * expm1(abs(y) * log1p(mu)) / mu
```

Clamp normalized input to `[-1, 1]` after input trim. The supplied
`round((y + 1) * 127.5)` endpoint mapping has no zero reconstruction level:
zero input expands to `+0.0000862116`, approximately −81.29 dBFS DC.

A simple alternative uses a sign and seven magnitude bits:

```text
j = min(127, floor(127 * abs(C(x)) + 0.5))
yq = sign(x) * j / 127
decoded = E(yq)
```

This has **255 distinct levels**, with two possible sign codes for zero. It is
monotone, symmetric and preserves silence exactly. It deliberately trades one
distinct level for these properties. This is our proposed generic quantizer,
not a normative G.711 encoder or a verified Emulator II converter.

The expander slope explains the character:

```text
dE/dy = log(1 + mu) / mu * (1 + mu)^abs(y)
local decoded step ≈ (dE/dy) / 127
```

Small signals receive fine steps; peaks receive coarse steps. Input trim
therefore changes the quantization character. Automatic normalization would
hide that behavior. Keep dither off in the first deterministic reference;
adding noise before the compressor and adding it in the compressed domain
produce different noise distributions after expansion.

A hardware-calibrated alternative should use a measured decoder table `D[c]`
and encoder decision thresholds `T[c]`. Do not assume that nearest midpoints
between DAC levels reproduce a particular successive-approximation converter.
The [ITU G.711 specification](https://www.itu.int/rec/T-REC-G.711/en) defines a
separate standardized codec; the smooth formula does not establish byte-code
compatibility.

## Capture filtering

Model capture as a causal input filter followed by evaluation at
`t[k] = k / Fc`, then companded quantization. Fractional capture times should
not be snapped to the nearest 48 kHz input frame. Offline interpolation can
estimate the input waveform at those times, using a sufficiently accurate
reference before choosing a bounded implementation.

Distinguish a clean resampling mode from a character mode. A converter that
automatically removes everything above `Fc/2` prevents the intentional input
foldover a weak vintage-style capture filter might allow. A character reference
can reconstruct the original input band, apply the chosen causal filter and
then evaluate at the capture clock. Residual content above capture Nyquist
folds at this last sampling step.

For an analog Butterworth low-pass of order `N`:

```text
|H(f)|² = 1 / (1 + (f / cutoff)^(2N))
```

At `cutoff = 0.45 * 27700 = 12465 Hz`, attenuation at capture Nyquist is only
**5.215 dB for four poles** or **8.059 dB for eight poles**. These are analytical
analog responses; a discrete filter has its own frequency mapping. Thus this
cutoff is a sound-design starting point, not a strong anti-alias guarantee.
Specify a stopband requirement separately for clean conversion.

Forward/backward filtering such as `sosfiltfilt` squares magnitude and removes
phase; it is unsuitable as a reference for one causal analog pass. Any digital
filter cutoff must also be below its actual processing Nyquist. Do not use a
fixed 12.5 kHz cutoff on a 22.05 kHz input.

## Reconstructing a moving DAC clock

For constant pitch, a zero-order-hold DAC model is:

```text
d(t) = decoded[floor(Fv * t)]
```

With normalized `sinc(x) = sin(pi*x)/(pi*x)`, its normalized hold response is:

```text
Hhold(f) = exp(-j*pi*f/Fv) * sinc(f/Fv)
```

It creates images around multiples of `Fv`, with sinc-shaped rolloff. Both
image positions and rolloff change with pitch. These are core reasons why
clean interpolation alone does not sound like a held DAC. See
[Analog Devices' DAC reconstruction explanation](https://www.analog.com/en/resources/technical-articles/equalizing-techniques-flatten-dac-frequency-response.html).

The host-rate shortcut `decoded[floor(u[n])]` samples the discontinuous hold
without first reconstructing/filtering it. This can fold images above 24 kHz
into the audible band. It is a useful crude effect, but the extra foldover is
not evidence of historical accuracy.

An exact timing reference is possible for linear continuous-time filters.
For one pole, between two DAC events the input `h` is constant:

```text
z(t + dt) = h + (z(t) - h) * exp(-2*pi*cutoff*dt)
```

Advance the filter to every source transition, change `h`, then advance to the
next 48 kHz observation time. This handles fractional events and clocks above
48 kHz without rounding transitions to host frames. The included experiment
uses this equation as an independent timing reference, **not as the proposed
SSM-style filter or a complete anti-alias solution**. One pole leaves substantial
out-of-band energy before the final 48 kHz sampling step.

For a higher-order linear filter `dz/dt = A*z + B*h`, the corresponding interval
update is `exp(A*dt)*z + integral(exp(A*tau), tau=0..dt)*B*h`. It can support an
offline reference; repeated matrix exponentials are not a callback proposal.

Implementation candidates to compare against that reference are:

- Oversampled reconstruction with fractional event handling, musical filter
  and optional saturation, followed by an output decimator below 24 kHz.
- A bandlimited step reconstruction at 48 kHz, followed by a separately
  evaluated filter/nonlinearity path.

Simply oversampling and snapping events to the new grid still introduces timing
error; measure convergence and spurious tones. Select oversampling factor,
kernel length and supported pitch range from spectral error and device budget.
Bound the maximum events per frame explicitly. Use existing CMSIS-DSP kernels
where they cover the selected algorithm, with sequential/batched sample access.

Keep three phenomena separate: intentional capture aliasing, audible DAC
images, and accidental aliasing introduced by the numerical model's output
rate. A mode may deliberately include the last, but it should say so.

## Musical filter and saturation

Start with a clearly named 12 or 24 dB/oct low-pass approximation, roughly
8–12 kHz, with modest resonance. Cutoff stays in absolute Hz unless explicit
keyboard tracking changes it. A reproducible digital baseline is the
[W3C/RBJ biquad low-pass](https://www.w3.org/TR/audio-eq-cookbook/), evaluated at
the actual processing rate `Fp`:

```text
w = 2*pi*cutoff/Fp; a = sin(w)/(2*Q)
b = [(1-cos(w))/2, 1-cos(w), (1-cos(w))/2]
a_coeff = [1+a, -2*cos(w), 1-a]
normalize every coefficient by a_coeff[0]
```

For a nonresonant fourth-order Butterworth baseline, cascade sections with
`Q = 0.5411961` and `1.3065630`. An arbitrary resonance adjustment changes that
response. These coefficients do not model an SSM2045 circuit.

Gentle saturation follows the musical filter. A simple memoryless baseline,
with unity small-signal slope and separate makeup gain, is:

```text
f_g(x) = tanh(g*x) / g                  g > 0; bypass at g = 0
A_g(x) = log(cosh(g*x)) / g²             antiderivative
```

First-order antiderivative antialiasing (ADAA) gives:

```text
y[n] = (A_g(x[n]) - A_g(x[n-1])) / (x[n] - x[n-1])
```

When the denominator is very small, use `f_g((x[n]+x[n-1])/2)` to avoid
cancellation. Evaluate `log(cosh(z))` stably: near zero use
`log1p(2*sinh(z/2)^2)`; for large magnitude use
`abs(z) + log1p(exp(-2*abs(z))) - log(2)`.

ADAA introduces its own delay and frequency response; it is not a transparent
drop-in. Compare it with oversampling before choosing either. The method comes
from [Parker, Zavalishin and Le Bivic, DAFx 2016](https://dafx16.vut.cz/dafxpapers/20-DAFx-16_paper_41-PN.pdf).
This tanh model has no transformer memory or tape hysteresis; those names would
overstate what it simulates.

## Runtime cost and ARM library choices

**Cost analysis, not a measured implementation.** At 480 MHz / 48 kHz there
are 10,000 CPU cycles per output frame for the entire engine. A 48-frame callback
has a 480,000-cycle deadline. Apply the existing
[worst-case headroom gate](../performance_monitoring.md#callback-headroom-gate)
to the whole callback; these are total budgets, not spare capacity.

The user confirmed the intended near-term **RT1176 migration** on 2026-09-17.
At a validated 1 GHz M7 clock, the same 48 kHz / 48-frame engine has about
20,833 cycles per frame and 1,000,000 cycles per callback: 2.083 times the raw
cycle budget of the 480 MHz H750. At 800 MHz those figures are 16,667 and
800,000, or 1.667 times. Use the selected part's allowed operating point and
the configured clock, not the family's maximum specification. This is clock
arithmetic, not a measured DSP speedup; memory placement and the board port
still determine actual timings.

NXP's [RT1170 data sheet](https://www.nxp.com/docs/en/data-sheet/IMXRT1170BCEC.pdf)
specifies an M7 up to 1 GHz, 32 KB instruction/data caches, up to 512 KB M7 TCM,
and a separate M4 up to 400 MHz. These help with hot kernels, lookup tables and
scratch buffers. Follow the [migration plan](../rt1170-migration.md): budget the
audio path on the M7 alone initially. The M4 does not automatically add cycles
to a serial callback. The CMSIS M7 kernels remain applicable; this upgrade does
not add NEON or Helium. Evaluate 2×/4× reconstruction on the new board, without
promising a polyphony count before measuring it.

WaveX already has an integer-frame plus Q24 fractional playback cursor and
native-rate compensation in `VoiceSampleState` / `PlaybackPhase` in
[`voice_manager.hpp`](../../firmware/daisy/src/audio/voice_manager.hpp).
Its RAM renderer uses PCM16 source data with selectable linear interpolation or
host-grid hold, followed by float filtering.
Reusing that cursor does not require evaluating `pow`, `log` or `exp` per output
sample. The extra feature cost is primarily the chosen reconstruction and
nonlinearity, plus their state and memory traffic.

| Stage | Candidate implementation | Cost character |
|---|---|---|
| Capture filtering and companded quantization | Offline render to decoded PCM16 | No added compander work during playback |
| Optional packed-code decode | 256-entry PCM16 lookup table (512 bytes) | One lookup per source code; a storage alternative, not required for this feature |
| Source speed | Existing fractional cursor; rate calculated at note/control updates | Small fixed arithmetic per frame |
| 12/24 dB musical low-pass | One/two float biquads | 5/10 multiplications and 4/8 additions per channel per processing sample, excluding loads/control |
| Held DAC with corrected fractional edges | Bounded step kernel or oversampled reconstruction | Depends on pitch, kernel length and quality target; not yet selected |
| Post-filter saturation | Bounded lookup/polynomial approximation; optional oversampling | More predictable than repeated transcendental functions; alias/error testing still required |
| Exact continuous-time research model | Exponentials at fractional events | Keep as an offline reference until a bounded approximation is measured |

For scale, two biquads at 48 kHz require 0.48 million multiplications/second per
mono voice, or 7.68 million across 16 mono voices. Running those filters at 4×
costs 30.72 million multiplications/second across 16 voices. An illustrative
32-tap decimator producing 48 kHz adds 24.576 million multiply-accumulates/second
across those voices, before reconstruction, saturation or ordinary playback.
Stereo doubles these channel operations. These are operation counts, not CPU
percentages or a claim that 32 taps meet the required stopband specification.

To translate a future measurement, an added `C` cycles per mono voice per output
frame across `V` voices costs approximately `100 * V * C / 10000` percent of
the 480 MHz CPU. For example, a **hypothetical measured** 50 cycles across 16
voices would add 8 percentage points of CPU use. Allocation, note starts,
control updates, memory stalls and the existing renderer remain additional
costs; only whole-callback maximum DWT timing can pass the gate.

Use the already vendored CMSIS-DSP implementation where it fits:

- [`arm_biquad_cascade_df2T_f32`](https://arm-software.github.io/CMSIS-DSP/latest/group__BiquadCascadeDF2T.html)
  and its stereo variant provide block filters. Process preallocated blocks
  rather than making one external library call per voice sample. Benchmark
  block staging against the existing fused renderer; buffering has a cost.
  Preserve CMSIS's feedback-coefficient sign convention.
- [`arm_fir_decimate_f32` / `arm_fir_decimate_q15`](https://arm-software.github.io/CMSIS-DSP/latest/group__FIR__decimate.html)
  compute only retained outputs. Use them for fixed-factor final decimation
  when oversampling is selected. The `fast_q15` variant uses a narrower
  accumulator and needs proven headroom; overflow is not an acceptable way to
  generate character.
- [`arm_fir_interpolate_f32` / `arm_fir_interpolate_q15`](https://arm-software.github.io/CMSIS-DSP/latest/group__FIR__Interpolate.html)
  provide integer-factor polyphase interpolation. They are useful building
  blocks, not a ready-made arbitrary-rate, pitch-modulated held-DAC model.
  Filtering out all images would also change the intended reconstruction.
- The vendored Q15 FIR has packed ARM DSP multiply-accumulate paths. Retain
  PCM16 for sample storage and benchmark Q15 for suitable FIR work; use float
  where the existing voice/filter path already does. Repeated conversions or
  changing the whole renderer's representation can erase a kernel-level win.

The STM32H750 Cortex-M7 has DSP instructions and hardware single- and
double-precision floating point, but no NEON or Helium vector unit. See the
[Daisy FPU guidance](../daisy_rt_audio_coding_guide.md#8-cmsis-dsp-policy).
In particular, CMSIS's
[`arm_vexp_f32` scalar path](https://github.com/ARM-software/CMSIS-DSP/blob/main/Source/FastMathFunctions/arm_vexp_f32.c)
calls `expf` in a loop, and the corresponding `arm_vlog_f32` uses `logf` on this
target. Merely using the fast-math namespace does not accelerate those calls.
Avoid repeated `log1p`/`expm1`/`tanh`/`log(cosh)` in the sample loop by doing
preparation offline or using validated tables/approximations.

Prefer the current renderer and its existing filters before adding duplicate
stages. CMSIS does not supply the complete proposed vintage sampler. A small
bounded phase/event adapter will still be needed around the selected kernels.
Do not change compiler floating-point semantics globally for this experiment;
the current build and baseline timings must remain comparable. Keep hot state
in fast internal memory and batch source reads. No library choice compensates
for poor SDRAM access or an unbounded high-pitch event loop.

## Numerical evidence and remaining work

Prerequisite: Python 3 in the WaveX devcontainer; no extra packages. Run:

```bash
python3 tools/vintage_sampler_math.py
```

The [reference experiment](../../tools/vintage_sampler_math.py) passed on
2026-09-17. It checks monotonicity, symmetry, exact silence, compander inverse,
analytical one-pole step responses, event counts, block-size invariance, and
the saturation antiderivative. It prints deterministic JSON.

Quantization-only sine tests use 8,192 samples containing 101 cycles. The linear
comparison uses the same sign/magnitude quantizer with the compander bypassed.
Values are signal/error RMS ratios; quantization distortion is included in the
error. They are not measured converter specifications:

| Sine peak | Companded signal/error ratio | Linear signal/error ratio |
|---|---:|---:|
| 0 dBFS | 38.400 dB | 49.949 dB |
| −20 dBFS | 38.143 dB | 29.494 dB |
| −40 dBFS | 34.853 dB | 11.113 dB |
| −60 dBFS | 22.648 dB | 0.000 dB (output is zero) |

A synthetic 1 kHz captured tone, through the held-DAC/one-pole timing reference,
measured 500.010, 1000.006 and 2000.006 Hz at −12, 0 and +12 semitones. Output
remained 48 kHz throughout. Rendering in one block or six unequal blocks gave
identical arrays; the +12 case correctly processed two transitions in some
output intervals. Frequency estimates use interpolated positive zero crossings.

These checks establish selected arithmetic and timing properties. They do not
test audio files, spectral rejection, dynamic pitch, loops, stereo, PCM16
rounding, hardware playback or subjective similarity. No device speed or
callback-headroom claim follows from the Python experiment.

Before production work, choose an error target and compare spectra for silence,
impulses, sweeps and near-Nyquist tones over the intended pitch range. Compare
candidate outputs with an oversampling-converged reference, then audition real
one-shots. Any runtime proposal needs DWT worst-case measurements, a fixed voice
budget and an on-device zero-underrun gate; add its bench procedure to
[hardware validation](../hardware-validation.md) when implementation reaches it.

## Historical confidence and related references

The primary [Emulator II service manual](https://archive.org/details/e-mu_Emulator_II_Service_Manual),
printed page 2-17, identifies a 6072 DAC, SSM2045 VCF/VCA and S3528
switched-capacitor filter, and describes using the DAC in the sampling converter.
That supports modeling separate conversion and filter stages. It does not
establish that the smooth mu=255 curve plus uniform quantization reproduces
the converter transfer function. A verified 6072 codebook, input thresholds,
filter response and clock measurements remain missing.

Treat 27,700 / 22,050 / 13,850 Hz as requested creative settings until a specific
machine's clocks are verified. Do not infer historical RAM-saving modes or a
complete EII emulation from those numbers.

- [Architecture notes: vintage sampler grit](../architecture-notes.md#vintage-sampler-grit)
- [Offline sample editing](offline-sample-editing.md)
- [Project principles](../project-principles.md)
- [Daisy real-time audio guide](../daisy_rt_audio_coding_guide.md)

## Mirage DOC32 as built (2026-09-30)

This opt-in digital profile uses an explicit **8 MHz clock and 32 enabled DOC
slots**, yielding `8,000,000 / (8 * (32 + 2)) = 29,411.7647059` scans/s.
The scan population stays fixed when WaveX notes start/stop. It is a selected
configuration, not verified factory timing for every Mirage OS or sound.
Mirage musical polyphony is eight notes; that does not establish the DOC's
enabled slot count. The [ES5503 manufacturer data](https://6502.org/documents/datasheets/ensoniq/ensoniq_5503_digital_oscillator_chip.pdf)
and [MAME's executable reference](https://github.com/mamedev/mame/blob/master/src/devices/sound/es5503.cpp)
support separating accumulator addressing from the scan clock.

| Data | Owner / rule |
|---|---|
| Saved playback choice | Voice oscillator; 0/1 retain existing meanings, 2 selects DOC32 |
| PCM16 asset and actual rate | Immutable Sample Pool source; capture tags do not activate DOC32 |
| Frequency word, source cursor, rational scan phase, held L/R | One callback-owned source; captured per note; live pitch changes the word without resetting either clock |
| Selected clock/slots/resolution | Compile-time profile, shared reference math; independent of sounding WaveX voice count |

`mirage_doc.hpp` provides the chip's 24-bit accumulator and size/resolution
address primitive. Runtime uses the resolution-0, size-0 **Q9 increment**, with
`frequency = round(actual_rate * pitch / scan_rate * 512)`, clamped to 0..65535.
It extends the integer address across arbitrary WaveX regions instead of
wrapping the address every 256 bytes or the accumulator every 32768 frames.
Rounding changes pitch slightly: a 30 kHz root asset requests 522.24 and uses
522, giving 29,986.2132 source frames/s, and steps over one source frame about
574 times a second. The Mirage capture recipe records at 29,412 Hz, the scan
rate, so its root note uses word 512, one frame per scan. Other
table/resolution modes remain research.

Each scan reads the current address without adjacent-address interpolation.
After existing channel/downmix and optional seam mapping, it rounds/saturates
to signed PCM8 levels (−127..+127; code 0 is the chip's end marker) and
holds those amplitudes until the next scan. WaveX's explicit region end
replaces the native raw-byte-zero stop sentinel, so PCM silence remains
playable. Stereo uses a shared clock with separate held L/R;
long regions, envelopes, musical filters, source gains and crossfades are WaveX
extensions, not a full DOC register/DAC-volume or Mirage voice-board emulation.
Disable seam crossfade for unblended reads. Large increments wrap loops with
bounded integer remainder arithmetic; no per-edge traversal depends on pitch.

The 48 kHz converter uses an exact rational scan phase (125/204 scans per
output frame); at most one scan edge falls in each output interval. Each DAC
edge is rendered as a band-limited step at its exact fractional time
(2026-12-10): an integrated Kaiser-windowed sinc (beta 6, cutoff 0.46 of the
host rate, 16 taps, 64 interpolated phases), accumulated in a 16-frame ring
per channel. The held staircase's images above 28 kHz used to fold below
20 kHz. A box average over each host frame put a 5 kHz tone's image at
13.6 kHz, −26 dB; it is now at the measurement floor, −85 to −100 dB, across
the harness's 1–12 kHz tones at root and +7 semitones. The passband is flat to
15 kHz, −0.3 dB at 18 kHz and −1.8 dB at 20 kHz; images between 24 and 28 kHz
still fold, but only into 20–24 kHz. In-band DAC images (scan rate minus the
tone, when below 24 kHz) are kept, as the hardware produces them. DOC32 output
lags the other playback modes by 8 frames (0.17 ms). This is an ideal
host-side bandlimit, not a measured Mirage analog reconstruction or output
filter; WaveRAM addresses are still never interpolated.
Note-on starts with address zero relative to the region and a scan at time zero;
clock/cursor survive render slices, pitch edits and loops. Per-note scan phase
is a deterministic adapter choice, not the original chip's global voice-slot
phase or measured note-on latency. Host test engines
below the selected scan rate fall back to Held; production remains 48 kHz.

DOC state adds 144 bytes per source (the step ring is 128 of them), plus one
4,160-byte step table per engine, built at Init; both live in DTCM.
Source initialization, optional frequency
math and DOC reads are selected into copied cacheable CPU D2 SRAM to keep the
profiling image inside ITCM; the ELF placement audit guards emitted bodies.
Host reference/persistence tests and selected connected-board checks are tracked
at HV-043i. Factory scan-register traces, paired-oscillator modes, native byte
termination, DAC gain/settling, analog transfer and long physical acceptance
remain open. This profile does not resolve EII feedback decoding or establish
DSS-1/Emax/FZ-1 playback topology.

## EII playback as built (2026-12-12)

Voice → Osc → Playback... → **EII** plays each note on its own DAC clock, as the
EII's per-channel 8254 counter does: 10 MHz divided by an integer N, one
sample fetched per period. N is the nearest divisor to the wanted rate
(source rate × pitch), so pitch and bend move in 1/N steps, about 4.8 cents
near N = 360. The firmware's note-to-N table is unknown. N is clamped to
65,535 at the bottom and to two edges per host frame (95.2 kHz) at the top.

The engine is DOC32's band-limited step engine, generalised:

- `HoldClock` times any `clock / divisor` exactly against the host rate in
  units reduced by their common factor. The DOC is 1 MHz over 34 (125/204
  at 48 kHz, unchanged); the EII is 10 MHz over N (625 / 3N).
- `Steps()` returns up to two edges per host frame, earliest first.
- `ReadClocked` renders each one as a band-limited step.

DOC32 still advances its fractional address; the EII advances one frame per
edge. Stored PCM is played at full resolution: an EII-prepared sample already
holds the integrator's decoded levels, and the integrator holds each for a
whole period.

After the steps, each source runs the S3528 7th-order elliptic as one
first-order and three second-order sections, by the bilinear transform
prewarped at the cutoff. The cutoff is 0.45 of the sample's **recorded**
rate (12.5 kHz at 27,778 Hz). It is set at note start and does not follow
pitch, as on the hardware, so notes below the root keep the images between
the clock minus the cutoff and the cutoff. The filter is bypassed when the
cutoff reaches 0.45 of the host rate (recordings at 48 kHz). The design uses
a series tangent, so note start calls no QSPI-resident library code.

Not modelled:

- the double amplitude path (the CV scales the DAC reference and the VCA);
- the SSM2045's unequal sections (WaveX's Ladder filter stands in);
- the firmware's S3528 code choice.

Host tests check the edge times and levels against an independent oracle,
including two-edge frames and the clamp; the filter against the analog
prototype within 0.05 dB; the divisor steps; and the kept images below the
root. Hardware cost and listening are HV-043j.

## DSS-1 playback as built (2026-12-12)

Voice → Osc → Playback... → **DSS-1** plays each note on its own sample clock,
as each DSS-1 oscillator does: one sample is fetched per period and held,
and every edge is a band-limited step in the same engine as the EII.

- **Clock.** The hardware derives 64 Hz to 64 kHz from a 32 MHz master
  through 82C53 timers and a predivider whose law is unknown. WaveX assumes
  32 MHz over one integer divisor N, the nearest to the wanted rate, with N
  from 500 (64 kHz) to 500,000 (64 Hz). At 48 kHz that is 2000 / 3N, so the
  top rate puts two edges in some host frames, which the step engine allows.
  Pitch steps are 1/N, about 2.6 cents near a 48 kHz root.
- **Resolution.** The DAC resolution is part of the playback value: 4 to 8
  select 12, 10, 8, 7 and 6 bits. Each fetched level has its low bits gated
  to zero, so it truncates rather than rounds, as the HC08 does. The
  sample's number format is unknown; two's complement is assumed, so
  truncation floors and biases a level half a dropped step negative. The
  mask comes from arithmetic rather than a table, so note start reads no
  QSPI-resident constants.
- **No reconstruction filter.** The hardware has none: the staircase's images
  reach the voice filter, the NJM2069 (12 or 24 dB/oct), for which the
  Voice's SVF and Ladder stand in. Images below the 24 kHz host Nyquist
  stay; the band-limited steps remove those above it instead of folding
  them back.

The roadmap asked for the resolution to change live. Playback choices are
captured into the prepared trigger at note start and have no live path, so
the resolution applies at the next note, like every playback mode.

Not modelled:

- the time-shared DAC's multiplexing and the second sample-and-hold stage;
- the 12-bit DAC's own nonlinearity;
- the NJM2069's exact response.

Host tests check:

- edge times and levels against an independent oracle at three pitches,
  including two-edge frames at 64 kHz, after an EII note on the same engine;
- the divisor range;
- the truncated level at each resolution for positive and negative input.

Hardware cost and listening are HV-043k.

## Hardware research — 2026-12-11

Roadmap stage 8 (vintage sampler accuracy). Each claim carries its source
grade: **primary** (manual, schematic, patent or ROM disassembly),
**secondary** (another project's reading of a primary source) or
**inferred**. The implementation stages that follow from it are in the
[roadmap](../roadmap.md#vintage-sampler-accuracy--2026-12-10).

### Ensoniq Mirage

- **Scan rate (primary).** The boot ROM writes `$FF` to the DOC's
  oscillator-enable register (32 oscillators); OS 3.2 only reads it. DOC32's
  29,411.76 Hz is the stock rate. Parameter 73 loads the VIA timer with
  `(p−1)×2` for exactly `p` µs, so the default 34 µs capture is one byte per
  scan at the root key. MASOS and SoundProcess were not checked.
- **Voices (primary).** Each voice owns 4 DOC oscillators: the manual's two
  "oscillators" are each an even/odd pair in swap mode that chains 256-byte
  pages from a per-wavesample page list. Oscillator 2 shares the frequency
  word plus a detune offset. Envelope, balance and mix mode all write the
  DOC's 8-bit volume registers, so there is no other per-voice VCA.
- **Output (primary).** The DOC's differential output feeds an I/V stage,
  then a CD4051 demultiplex into 8 per-voice RC networks (430 Ω shunt,
  620 Ω into 15 nF), then one CEM3328 4-pole low-pass per voice. The network
  is probably a leaky averager near 10 kHz rather than a true hold
  (inferred; needs a circuit simulation). One NE570 half serves as the
  master volume VCA. There is no expander and no fixed anti-imaging filter.
- **Input (primary).** Parameter 74's filter is voice 8's CEM3328 with zero
  resonance. In mic mode the other NE570 half compresses 2:1 ahead of the
  ADC (rectifier time constant about 33 ms); line mode bypasses it, and the
  manual recommends line mode. Parameter 74's Hz scale is unknown.
- **DAC (secondary).** The DAC is 8-bit offset binary with 0 as the end
  marker, and volume is applied by a multiplying DAC, so a low volume costs
  no resolution. MAME models two quirks measured on the Apple IIgs, a
  3-slot highest oscillator and a 0x80 sample at each swap; neither is
  verified on a Mirage.

### E-mu Emulator II, playback side

- **Clock (secondary, MAME confirms 10 MHz).** Each channel has its own
  8254 counter at 10 MHz/N with integer N. N is 360 at boot, and the
  firmware rewrote it between about 286 and 428 (35.0–23.4 kHz) during
  playback. Steps are 1/N, about 4.8 cents at N = 360, so pitch and bend
  move in audible quanta. The note-to-N table is unknown.
- **DAC (secondary).** Each channel has an AM6072, whose reference current
  is the amplitude CV. A switched-capacitor 50/51 leaky integrator decodes
  the DPCM in analog at the channel's own clock, so its output is a
  zero-order-hold staircase of the integrator value. A stored decoded PCM16
  sample therefore plays back exactly.
- **Filters (secondary).** The chain is SSM2045 4-pole VCF (sections Q 0.716
  and 1.054, cutoffs a factor 1.472 apart), then an S3528 7th-order
  elliptic, then the SSM2045's VCA. **The S3528 does not track pitch.** It
  runs from a fixed 5 MHz clock, `fc = 5 MHz/(40·code)`, set once per voice
  assignment from the sample's recorded rate (code 59 = 12.5 kHz). A note
  played below the root keeps images between `fs′ − 12.5 kHz` and 12.5 kHz.
- **Encode (secondary).** In encode mode, the AM6072's decision levels sit
  half a step of the current chord above the code levels. The SAR is
  sign-magnitude.

### E-mu Emax

- **Coding (primary for the structure, secondary for constants).** The
  service manual says the E-chip is "not companding" and best considered a
  12-bit system. Rossum's patents US 4,987,600 and US 5,144,676 describe a
  log-coded difference, antilog, then accumulation with an exponential leak.
  It is not confirmed that these patents describe the E-chip.
  ConvertWithMoss's decoder, which is byte-identical to EMXP exports, uses:
  - the AM6072 code law, `((2s+33)<<c) − 33`;
  - `y[n] = 0.9805·y[n−1] + 0.4375·code[n]`.

  That leak is 50/51 to four digits. The constants were fitted to spectra,
  not documented. Samples are stored as these bytes in RAM and on disk.
- **Converters and rates (primary).** The ADC is a 12-bit SAR. Playback uses
  one 6012 12-bit linear DAC per channel. The rates are 8 MHz/N, with N
  = 800, 512, 400, 288, 256 and 192 (10–41.667 kHz). The input passes an
  RF5609 7-pole elliptic switched-capacitor filter, whose cutoff ratio is
  undocumented.
- **Playback (primary).** The E-chip runs 16 channels at a fixed internal
  rate and pitches by a fractional address increment, with no interpolation
  described. The DPCM cannot skip samples, so fetch caps near 44 kHz
  (EMXP's transpose limits; inferred). The SSM2047 per-channel 4-pole
  VCF/VCA is the only reconstruction filter. Volume is applied in the log
  domain before integration. Unknown: the E-chip's output rate, its log
  table, the leak's update rate and the Emax's own encoder.
- **Emax II (secondary).** Storage is 16-bit linear. The reviewed rate list
  conflicts with ConvertWithMoss's, and the playback internals are
  undocumented.

### Korg DSS-1

- **Sampling (primary).** Rates are 48, 32, 24 and 16 kHz, through a 12-bit
  SAR. The input low-pass is **fixed at 20 kHz** for every rate, so 32, 24
  and 16 kHz captures alias. Its order is unknown.
- **Playback (primary).** Each of 16 oscillators runs a variable clock,
  64 Hz to 64 kHz, from a 32 MHz master through 82C53 timers and a gate-array
  predivider, whose divider law is unknown. A time-shared 12-bit BA9221 DAC
  feeds per-channel sample-and-holds, and a second sample-and-hold stage
  removes multiplexing noise. A per-voice NJM2069 VCF is switchable between
  12 and 24 dB/oct. There is no reconstruction filter.
- **DAC resolution (primary).** This is a per-program **playback** parameter.
  HC08 gates zero up to 6 LSBs live, which truncates rather than rounds. The
  sample's number format, and so the truncation bias, is unknown.

### Sources

- Mirage: [miragetools](https://github.com/gordonjcp/miragetools) (OS 3.2
  and boot ROM disassembly, DSK-8 analog schematic), MAME `enmirage.cpp` and
  `es5503.cpp`, [buchty.net 5503 notes](http://www.buchty.net/ensoniq/5503.html).
- EII: [eii-emu](https://github.com/Tuth/eii-emu) (GPL-3.0; facts only, no
  code), MAME `emu2.cpp`.
- Emax: [service manual](https://archive.org/stream/E-muSystemsEmaxServiceManual/EmaxServiceManual_djvu.txt),
  [US 5,144,676](https://patents.google.com/patent/US5144676A/en),
  [ConvertWithMoss](https://github.com/git-moss/ConvertWithMoss)
  (`EmuCompanding.java`, `EmaxDetector.java`, `EMAX_FORMAT.md`).
- DSS-1: [service manual](https://www.polynominal.com/Korg-DSS-1/korg-dss1-service-manual.pdf),
  pp. 32–41.
