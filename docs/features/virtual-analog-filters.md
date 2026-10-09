# Virtual-analog filters: lessons for WaveX

**Status:** Research and host reference comparison, updated 2026-09-30.
The user requested the contained nonlinear-loop experiment below. Device DSP
and selectable topologies are unchanged; adoption remains gated by the
[roadmap](../roadmap.md).

WaveX already uses the central idea in the supplied virtual-analog overview:
topology-preserving filters. The useful next step is to characterize their
modulation and nonlinear approximations, not replace them based on product-era
comparisons. This note condenses the applicable lessons for firmware and future
analog-board work, separating current behavior from experiments.

## Contents

- [What WaveX already has](#what-wavex-already-has)
- [Lessons worth keeping](#lessons-worth-keeping)
- [The ladder comparison that matters](#the-ladder-comparison-that-matters)
- [SSM2044 notes and runnable comparison](#ssm2044-notes-and-runnable-comparison)
- [Improving self-oscillation and analog character](#improving-self-oscillation-and-analog-character)
- [Antialiasing without breaking the filter](#antialiasing-without-breaking-the-filter)
- [Analog hardware implications](#analog-hardware-implications)
- [Polyphony follows measured processing cost](#polyphony-follows-measured-processing-cost)
- [Proposed evaluation order](#proposed-evaluation-order)
- [Related and primary references](#related-and-primary-references)

## What WaveX already has

| Area | As-built behavior and implication |
|---|---|
| [VoiceFilter](../../firmware/daisy/src/audio/voice_filter.hpp) | Instrument-owned topology, mode, slope and drive; runtime state belongs to each allocated voice renderer. SVF and Ladder share cutoff/resonance controls, with topology-specific response laws. |
| [SVF](../../firmware/daisy/src/audio/svf_filter.hpp) | Trapezoidal/TPT state-variable filter, LP/BP/HP/Notch. The 24 dB option cascades a resonant stage with a fixed-Q second stage. Input-only cubic saturation leaves the feedback equations linear. Q is limited to 16: ringing is intentional, sustained self-oscillation is not. |
| [Ladder](../../firmware/daisy/src/audio/ladder_zdf.hpp) | Four TPT one-poles, algebraically solved **linear** global feedback, then one rational soft clipper. No oversampling or nonlinear iteration. LP/BP/HP are stage-tap mixes; the wrapper's Notch is input minus BP12, irrespective of slope. |
| [Tuning](../../firmware/daisy/src/audio/fast_tan.hpp) | Prewarping uses a polynomial below 12 kHz and `tan` above it at 48 kHz. The ladder clamps internal cutoff to 5 Hz–0.45 × sample rate; wrapper cutoff boundaries have explicit bypass/silence semantics. “Exact to Nyquist” is not our implementation contract. |
| [Modulation](param-locks-and-modulation.md#3-modulation-matrix-instrument-scoped) | Cutoff/resonance destinations update once per nominal 1 ms control block. Per-sample filter processing does **not** mean audio-rate parameter modulation. |

Keep Instrument parameters, derived coefficients and integrator history distinct.
The callback owns evolving filter state; control handoffs carry complete values.
New solver/antialiasing history must follow the same voice lifetime, stereo
channel isolation, initialization and reset rules. DSP must remain independent
of CV DACs and output sinks (principles 3–6).

The [2026-09-14 comparison](../callback-performance-log.md#filter-topology-ab--2026-09-14)
measured callback peaks of **30.25% SVF, 33.65% ZDF, 47.48% 2× Huovilainen,
69.82% 4× Huovilainen**. Those were 200-second, eight-voice comparisons without
sequencing, streaming or locks, and included cutoff bypass periods. They justify
the earlier removal of those oversampled ladders; they do not establish today's
headroom or universal sonic equivalence.

## Lessons worth keeping

- **Topology and state matter when controls move.** For fixed parameters,
  equivalent TPT and direct-form realizations can implement the same bilinear
  transfer function. Their changing-parameter behavior need not match.
- **Feedback memory is necessary; an arbitrary extra loop delay is not.**
  Using a previous output alone does not diagnose a bad filter. The naive
  Euler coefficient choice and loop discretization must be examined together.
- **ZDF is not antialiasing or a universal stability proof.** Prewarping fixes
  a chosen frequency for a frozen linear model; nonlinear harmonics and
  modulation sidebands can still alias. The Nyquist endpoint is singular.
- **Solve the actual nonlinearity.** Saturating a linear solution is an
  approximation. One or two Newton steps are a cost choice, not a convergence
  guarantee. These distinctions follow the treatment in
  [Zavalishin, chapters 3–6](https://www.discodsp.net/VAFilterDesign_2.1.2.pdf).

The supplied one-pole exercise cannot demonstrate resonance by itself. Use it
for cutoff/transient comparisons; use a resonant SVF or ladder for resonance
and self-oscillation. Do not retain the unsourced Ion/Nord/Virus implementation
guesses, universal product-era sound claims, or broad conclusions about neural
filters from unspecified experiments.

## The ladder comparison that matters

**Derived from our implementation:** let `G` be one stage's instantaneous gain,
`S` the four stored states' contribution to the final output, `k` the feedback
gain, `x` the already drive/level-compensated input, and `phi` the current clipper.
With the states frozen for one sample:

```text
y4 = G^4 * u + S
current approximation: u = phi((x - k*S) / (1 + k*G^4))
nonlinear-loop model:  u = phi(x - k*(G^4*u + S))
```

These agree when `phi` is the identity, but generally differ under saturation.
The second equation is a useful **reference candidate**, not a claim to model
every transistor or the SSI2140. Its difference from current output should be
measured before adding complexity.

First compare a converged host reference using the **same** clipper and gain
laws. Measure residual error, resonance pitch/onset, decay, level and spectrum
over cutoff, drive and input level. A later device candidate needs a fixed
iteration cap, defined failure behavior and DWT measurements. Iterations must
not advance integrator history: commit state once after selecting the sample's
solution. This preserves deterministic work and single ownership (principles
1, 2, 5 and 10).

Per-stage saturation is a separate sound/model change. The current SVF input
drive deliberately avoids damping its resonant state; inserting a limiter
there would change resonance and gain. Compare these choices independently.

## SSM2044 notes and runnable comparison

The supplied notes correctly identify a four-pole ladder and resonance from
global feedback. They conflate that ladder with **Chamberlin's two-integrator
state-variable filter**, whose original digital form has tuning/stability limits.
Forward/backward Euler does not automatically produce a stable full-band ladder.
The [Chamberlin analysis by Lazzarini and Timoney](https://arxiv.org/html/2111.05592v2)
derives the corrected bilinear/TPT realization; WaveX already uses that family
of discretization in both filters.

For an ideal equal-pole ladder, the normalized linear denominator is
`(1 + s/wc)^4 + k`. At `k = 0` the four poles coincide at `-wc`; raising `k`
separates them and `k = 4` reaches a marginal imaginary pair. This is pole
movement and instability, not evidence of chaos: a linear system cannot
produce a bounded chaotic attractor. Here `wc` is the individual-pole frequency;
four cascaded unresonant poles have -12 dB there, not the full filter's -3 dB
corner. The [SSI2144 manufacturer datasheet](https://www.soundsemiconductor.com/downloads/ssi2144datasheet.pdf)
describes the SSM2044-derived improved ladder, resonance-related passband loss
and sinewave self-oscillation. It does not establish a chaotic resonance region.

The claim that a flawed SSM2044 caused the SP-1200's metallic/ring-mod character
is unsupported by the checked primary sources. [Dave Rossum's product account](https://www.rossum-electro.com/products/sp-1200)
identifies aliasing and imaging in its 12-bit/26.04 kHz playback and describes
replacing the SSM2044 with another analog IC, the SSI2144. We did not verify the
claim about replacing the filter with discrete logic. Keep sampler conversion,
pitch/hold reconstruction and analog output filtering as separate stages.

**Existing-code findings:** the linear TPT loop is already the appropriate
starting point. The single post-solve clipper is an intentional approximation,
not a solved nonlinear loop. Its gain compensation also differs from an
uncompensated SSM2044 application. Neither issue warrants silently changing
saved sounds. Claims of exact tuning or guaranteed nonlinear stability in
header comments should be read with the limits above: approximate prewarping,
cutoff clamp, nonlinear aliases and finite tested modulation ranges remain.

Library-first checks found the existing DaisySP/Teensy Huovilainen ladder and
the [D'Angelo/Välimäki ImprovedMoog implementation](https://github.com/ddiakopoulos/MoogLadders/blob/master/src/ImprovedModel.h)
(listed under ISC in that repository). These are Moog models; the
[Python project advertised as an SSM2044 approximation](https://github.com/mwcm/MoogFilter)
derives from ImprovedMoog rather than a calibrated folding-ladder circuit.
No verified drop-in SSM2044-specific model was identified in this search.
CMSIS-DSP does not provide this implicit nonlinear loop. A small first-party
reference isolates the approximation without adding a production dependency
or repeating the already rejected oversampling experiment (principles 8–10).

### Reference data and ownership

[ImplicitLadder](../../tools/ladder_compare/implicit_ladder.hpp) owns four float
TPT histories per instance, just like the baseline. Cutoff/resonance/drive/mode
are input settings; stage gains and compensation are derived coefficients.
Only `Process()` advances history, exactly once after solving the current
sample. `Init()` establishes all defaults even from zeroed storage; `Reset()`
clears history while preserving settings. Independent instances represent
independent voices/channels. This tool does not use the VoiceFilter wrapper's
Nyquist bypass or Notch behavior: it compares the six core ladder taps over
the same 5 Hz–0.45 × sample-rate tuning clamp.

The reference solves `u = phi(a - b*u)` for `a = x - k*S`, `b = k*G^4`, using
the baseline rational clipper evaluated in double precision. Since `b >= 0`
and the clipper is monotone and bounded, the residual is strictly increasing
and has one root in `[-1,1]`. Forty-eight bisections bound the root error before
float rounding; the tool reports the residual after rounding. Exactly zero
input/history remains exactly silent, even above oscillation threshold. This
is a converged reference for a **single nonlinearity**, not an SSM2044 circuit
emulation, antialiasing method or practical Daisy callback solver.

The first candidate retains all baseline gain laws. A second candidate removes
only resonance input compensation, keeping drive scaling fixed to isolate
bass loss. It is an exploratory voicing, not calibrated chip gain behavior.
Per-stage differential-pair saturation, thermal/bias effects and component
variation remain separate comparisons needing a circuit or measured reference.

### Build and audition

Prerequisites: the normal devcontainer image and vendored GoogleTest submodule.
From a [devcontainer shell](../../README.md#development-setup):

```bash
cmake -S firmware/daisy/tests -B firmware/daisy/tests/build
cmake --build firmware/daisy/tests/build --target implicit_ladder_test voice_filter_test ladder_compare -j$(nproc)
firmware/daisy/tests/build/bin/implicit_ladder_test
firmware/daisy/tests/build/bin/voice_filter_test
firmware/daisy/tests/build/ladder_compare build/ladder-comparison
```

The renderer writes 42 mono PCM16/48 kHz WAVs plus `measurements.csv` for low-level
LP24, driven LP24, high-cutoff LP24/HP24/BP24, impulse-seeded oscillation and a
block-held cutoff sweep. Each three-second source includes zero-input behavior;
the sustained sources stop at two seconds. `_raw.wav` files share one safety
gain within a case, preserving relative levels. `_matched.wav` files match RMS
over the full render and share additional peak headroom if necessary. CSV values
precede WAV gain/quantization; the gains are reported for reproducibility.
`difference_db` is RMS waveform difference relative to baseline RMS; phase
drift during self-oscillation can dominate it. It is not an audibility or alias
score. A baseline row uses -300 as the zero-difference sentinel.

Start with matched `clean_lp24` and `driven_lp24`, then compare `high_lp24`,
`high_hp24` and `high_bp24` at modest playback level. Compare raw files to judge
gain separately. Listen to `seeded_lp24` for oscillation amplitude/decay and
`sweep_lp24` for control artifacts. Proper high-rate reference resampling and
spectral alias measurements remain open; these renders cannot establish chip
fidelity or an antialiasing improvement.

**2026-09-30 host results:** six reference tests and sixteen existing wrapper
tests pass in the devcontainer. Small-signal impulse comparisons agree within
-80 dB difference energy across six taps and six cutoffs. The matched-gain
candidate's render differences are approximately -136 dB at low-level 1 kHz,
-117 dB for driven 1 kHz, and -10.6 dB for strongly driven/resonant 18 kHz LP24.
High-cutoff HP/BP differences exceed baseline RMS, including phase divergence
in the zero-input oscillation tail. Maximum rendered implicit-loop residual
is below `6.1e-8`; no nonfinite output occurs. These results identify useful
listening cases and do not select a winner. No DWT/device performance,
physical listening, new selectable topology or capacity acceptance is claimed.

Remaining device/listening procedures are owned by
[HV-019](../hardware-validation.md#hv-019--note-group-allocation-policy).
First listen to this host reference, then design a bounded device solver and
measured DSP reservations only if the difference justifies them. Retired wire
values 2 and 3 remain retired.

## Improving self-oscillation and analog character

**Recommended direction:** retain today's filters as the compatible baseline
and compare an optional, more expensive ladder model. Target a named circuit
or documented reference before calling the result more accurate.

| Desired improvement | Candidate and acceptance evidence |
|---|---|
| Natural onset and sustained oscillation | Measure resonance threshold, startup time, steady amplitude, pitch and decay after excitation stops across cutoff. Our wrapper's nominal threshold near 74% follows its loop-gain mapping; it is not proof of circuit-accurate onset across the range. |
| Level-dependent resonance and distortion | Compare the solved single-nonlinearity reference, then a circuit-derived differential-pair/stage model. Measure harmonic balance and resonance suppression as input level rises. Arbitrary `tanh` calls after each stage do not establish circuit fidelity. |
| Musical gain behavior | Compare our existing passband compensation with the reference's bass loss as resonance rises. Use level-matched listening, but also retain raw gain measurements so compensation cannot conceal a modeling error. |
| Oscillation without a continuing sample | Test the filter alone with zero input after a known excitation. For an optional playable filter-oscillator mode, define excitation and amp lifetime explicitly; an exactly zero deterministic state does not spontaneously start. A tiny seeded perturbation is a possible explicit policy, not an unconditional noise source. |
| Cleaner high notes and fast sweeps | Measure aliases separately from intended harmonics; compare bounded solving, antialiasing and modest oversampling independently. Add bias/asymmetry or slow component variation only for a specified reference behavior. |

The [current renderer](../../firmware/daisy/src/audio/voice_manager.hpp) releases
the amp when its sample sources end, filters through the release, then retires
the voice when the amp becomes idle. A filter-oscillator mode must deliberately
change that source-end rule, preserve note-off/steal behavior and keep reserving
resources while it sounds. A silent looping source with an open amp is a useful
bench setup; it is not a finished source-less Instrument design.

[D'Angelo and Välimäki's 2013 paper](https://raw.githubusercontent.com/ddiakopoulos/MoogLadders/master/research/DAngeloValimaki.pdf)
specifically compares distortion and self-oscillation against SPICE. Its digital
implementation still adds delays; its examples use 96/384 kHz. It is evidence
for useful circuit equations and tests, not a demonstrated 48 kHz WaveX drop-in.
Their [2014 Part II](https://aaltodoc.aalto.fi/server/api/core/bitstreams/3bb99681-d732-4643-94ae-fd1eddfea381/content),
§§III–V, provides a non-iterative alternative preserving the local linear
response. Its evaluation also shows remaining self-oscillation differences and
no universal winner under audio-rate modulation. Compare it with a converged
implicit reference; nonlinear modeling does not mandate Newton iteration.
Consult the author's [figure-caption erratum](https://dangelo.audio/assets/doc/errata_gladder2.pdf)
when reading those plots.

## Antialiasing without breaking the filter

The first contained experiment is **antiderivative antialiasing (ADAA) on the
SVF input clipper**, outside its feedback loop. For a fixed waveshaper `phi`
and antiderivative `F`, the first-order expression is:

```text
(F(x[n]) - F(x[n-1])) / (x[n] - x[n-1])
```

It needs a numerically safe limit for nearly equal inputs and a continuous
piecewise antiderivative at the clamp boundaries. The low-level response
introduces half a sample of delay and high-frequency attenuation; account for
the dry/drive blend, time-varying drive and exact drive-zero behavior. Inserting
ADAA inside the ladder loop requires a new loop derivation, not a replacement
of `Clip()`. See [Parker, Zavalishin and Le Bivic, DAFx 2016,
§§4–6](https://www.dafx.de/paper-archive/2016/dafxpapers/20-DAFx-16_paper_41-PN.pdf).

Oversampling remains a comparison option. Include interpolation, decimation,
state, delay and control-rate mapping in its cost. In a nonlinear feedback
filter, the entire coupled loop may need the higher rate even though some
elements are linear. An output lowpass cannot remove aliases already folded
into the wanted band. LP, HP and BP outputs need separate spectral checks.

Prefer libDaisy/DaisySP/CMSIS-DSP support where equivalent; a generic biquad
kernel is not automatically a replacement for changing TPT state or a nonlinear
solver. Preserve the existing q15 sample path and float filter state unless
measurement justifies a conversion (principles 9–10).

## Analog hardware implications

ZDF addresses digital discretization; it does not upgrade a physical VCF.
If the [analog board](analog-voice-board.md) is revived, measure cutoff/CV and
resonance laws, self-oscillation tracking, input headroom, distortion versus
level, output gain and CV settling/feedthrough on the actual circuit. Those
measurements can guide controls and a later digital reference. Do not infer
audio-rate analog FM from a 1 kHz staged CV path or software smoothing.

The Stage A output/CV configuration remains buildable; that is not evidence
that its external analog path has passed listening/calibration tests. Phase 3
and physical analog hardware remain deferred. A shared post-mix VCF also
cannot reproduce independent per-note filtering in a chord.

WDF is worth considering for a specific measured circuit, with stability claims
limited to the applicable passive elements/interconnections; active resonant
circuits and nonlinear solvers require further analysis. See
[Smith's WDF treatment](https://ccrma.stanford.edu/~jos/pasp/Wave_Digital_Filters_I.html).
The nodal/DK approach is a more general schematic-derived alternative, described
by [Yeh, Abel and Smith](https://ccrma.stanford.edu/~dtyeh/papers/yeh10_taslp.pdf).
Neither is a reason to add a general circuit solver to this callback. Neural
models, oscillator BLEP/DPW work and additional filter families remain separate,
unscheduled research.

## Polyphony follows measured processing cost

**User-requested direction, proposed on 2026-09-22:** exchange polyphony for
filter quality. This can support eight inexpensive mono voices or four more
expensive ones, provided measurements justify that exchange. Keep the fixed
render storage and add a **DSP reservation budget** to the existing slot/channel
and musical-group limits; do not change the global voice-count macro at runtime.

The [whole-group planner](../../firmware/daisy/src/audio/note_group_admission.hpp)
already plans bounded victims before committing a complete note. Extend that
one authority, shared by live notes and sequencing, rather than giving filters
their own allocator. The [allocation contract](project-menu-and-voice-model.md#instrument-and-kit-allocation-policy)
continues to own Track identity, local caps, Mono fallback and stealing.

| Proposed record | Ownership and invariant |
|---|---|
| Cost profile | Firmware-owned, measured for a specific backend/build and algorithm/quality configuration. Include rendering, retuning, maximum solver iterations and rate-conversion work. This is derived capacity data, never a value supplied by a patch. |
| Layer reservation | Callback-owned DSP units plus existing slot/channel cost. Account for both source oscillators and charge the selected filter for each rendered channel. Reserve the supported worst case across drive, resonance and cutoff, including coming out of bypass. |
| Group request/snapshot | Sum the remaining layers' reservations. Release/choke tails stay charged until retired. A musical note with several layers remains one indivisible admission/steal group. |
| Plan | Accept only if local group caps, slots, channels and DSP units all fit after eligible whole-group victims. Failed admission has no partial steals or parameter changes. |

Illustration only: suppose the **whole mono renderer** costs one unit in normal
quality, two in expensive quality, and the measured voice-work allowance is
eight units. This is not a measurement or permission to run eight current voices
under the already failing full workload.

| Single-layer voices sounding | DSP units | Render channels |
|---|---:|---:|
| 8 normal mono | 8 | 8 |
| 4 expensive mono | 8 | 4 |
| 2 expensive mono + 4 normal mono | 8 | 6 |
| 2 expensive stereo | 8 | 4 |

Stereo weights need measurement too; this example conservatively charges twice
the mono cost. An Instrument has one oscillator ahead of the filter (it formerly had two
submixed), so it never implies two filters per channel. Multilayer notes can consume several rows' worth of
resources; eight channels never guaranteed eight musical notes.

Calibrate units against **total callback peaks**, allowing separately for
sequencer/admission bursts, recording, streaming, control work and a margin.
Halving voice count does not halve fixed callback overhead. Validate mixtures
and transitions, not just isolated filters or average CPU load. Use stable
measured reservations rather than chasing live CPU readings, which would make
voice availability depend on incidental timing (principles 1–2).

For normal note admission, preserve Own only/Own first/Any and release-first,
oldest-group ranking; retire enough eligible groups to satisfy all resources.
Reject a layered note whose own cost exceeds the complete budget with clear
feedback. A UI polyphony cap of four alone cannot enforce global DSP safety
when several Tracks use expensive filters.

**Held-note quality changes:** reserve the cost increase for every affected
renderer before applying the new sound. For the first implementation, reject
the whole edit if it cannot fit and leave the sounding configuration intact;
the user can release notes and retry. Do not silently downgrade, partially
apply the edit or cut unrelated Tracks as a knob moves. Any later crossfade
must budget simultaneous old/new processing and state. Cheaper settings return
capacity only when the old processing actually ends.

Persist the chosen sound/quality, not a hardware-specific capacity number.
Keep existing files on the current sound; expose confirmed capacity and
admission refusals without promising a fixed note count for every Zone/Track
mix. New model/quality fields require the centralized wire contract and saved
format compatibility tests; retired topology values remain retired.

Start with a measured optional four-mono-voice quality experiment, then derive
the admission weights. Host checks must cover mixed costs, stereo/layers,
release accounting, simultaneous events, rejected edits and stale note-offs.
Device acceptance must include worst-case note bursts and the complete
one-hour workload gate. Reduced polyphony is a viable design direction, not
an exemption from the existing capacity checkpoint.

## Proposed evaluation order

1. **Characterize the current filters.** Extend the existing
   [SVF](../../firmware/daisy/tests/unit/audio/svf_filter_test.cpp) and
   [VoiceFilter](../../firmware/daisy/tests/unit/audio/voice_filter_test.cpp)
   coverage with response/spectral measurements and level-matched listening.
   Include high drive/resonance, HP/BP, the 12 kHz tuning crossover, cutoff
   boundaries, topology/mode/slope changes and held-note edits. Existing finite
   output tests do not establish click-free or alias-free sound.
2. **Separate control artifacts from nonlinear aliases.** Compare current
   block-held cutoff/resonance with a proposed bounded parameter ramp. Define
   the interpolation domain and coefficient derivation before implementing it;
   smoothing is not audio-rate modulation and must not blur step-lock intent.
3. **Compare one change at a time.** Try SVF-input ADAA and the ladder reference
   above independently, followed by a circuit-derived ladder if it improves
   the measured/listened result. Evaluate the quality/polyphony exchange above.
   Use a convergence-checked high-rate reference with
   proper resampling to distinguish intended harmonics from alias energy.
   Test zero-state silence separately from impulse-seeded self-oscillation.
4. **Require device acceptance before adoption.** Record matched QSPI-image
   identities, DWT peak/average, memory and full-workload results, then update
   [hardware validation](../hardware-validation.md) with listening, transitions
   and soak procedures in the implementation change. No new hardware result is
   claimed here.

This is Phase 2 filter validation plus an **unscheduled quality backlog**.
The current **85.3713% and 86.5040%** callback findings, mixed-channel one-hour
soak, SD recovery and physical panel/MIDI gates remain open. The previous
sampling/arpeggiator continuation exception does not authorize these additional
callback costs. Follow the [capacity checkpoint](../roadmap.md#2c--callback-capacity-checkpoint)
and [headroom gate](../performance_monitoring.md#callback-headroom-gate).

## Related and primary references

- [Project principles](../project-principles.md), [architecture](../architecture.md)
  and [Daisy guide](../daisy_rt_audio_coding_guide.md): ownership and real-time rules.
- [Andrew Simper, trapezoidal SVF derivation](https://cytomic.com/files/dsp/SvfLinearTrapOptimised2.pdf):
  the linear state-variable equations underlying the existing implementation.
- [Zavalishin, The Art of VA Filter Design, revision 2.1.2](https://www.discodsp.net/VAFilterDesign_2.1.2.pdf):
  chapters 3–6; the author's book hosted on its distribution mirror.
- [DAFx 2016 antialiasing companion code](https://github.com/julian-parker/DAFX-AntiAliasing):
  numerical comparison material, not a drop-in embedded implementation.
- [D'Angelo's Part II publication page](https://dangelo.audio/taslp-ladder-part2):
  author links to the paper, erratum and Octave implementation. Relevant paper
  sections and the erratum were reviewed; the Octave code was not evaluated.

Research scope: the linked TPT/SVF derivations, antialiasing delay/feedback
discussion, WDF/DK material and ladder evaluations informed this note. The
supplied 2024–2025 neural-model claims and commercial-product implementation
guesses remain unverified and are not design premises.
