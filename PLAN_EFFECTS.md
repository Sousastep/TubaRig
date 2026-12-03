# TubaRig: effect library plan (milestone 7)

The first milestone after the mini-rig (PLAN_APPENDIX §A8, "Effect library"). It turns
the ★ families of §A5 into blocks, then the rest. Sources are ported from
`sousa_fx_generator` (§A1), picked by the human's `ratings.json`.

**Status: agreed 2026-12-03** (decisions in §6). Nothing here is built yet.

## 1. Rules for this milestone

- **What counts.** The current sources are `generated_fx/ai_*`, `airwindows`, `JSFXClones`
  and `mrelwood`. The other keys in `ratings.json` (`Chorus/`, `FMPD/`, `reverbs/`,
  `harmonizers/`, `Compressor Limiter/`…) are stale entries from an older layout. Where the
  two disagree, the `ai_*` rating wins.
- **Default palette:** a variant enters the default palette when it is rated ≥ 4 at the
  source and the human rates the TubaRig port ≥ 3 after playing it. A port rated lower goes
  to the **Experimental** palette section (§A8). Sources rated ≤ 3 are only ported on request.
- **Unrated sources** (listed in §5) are rated by the human in Max before their family's
  sub-step starts.
- **Licences.** `ai_*` are the human's own. Airwindows and JClones are MIT (fine). mrelwood
  is GPL-3.0-or-later and is left out (§6). Every port's header names its source and licence.
- **One block = family + variants** sharing role-tagged common params (PLAN §4, as
  Overdrive and Reverb do). Variant extras are allowed. ≤ 8 params per variant where the
  source allows (the generator's own rule).
- **Port, don't transliterate.** Hand-translate codebox~ to C++ in TubaRig's style. Read the
  generator's AGENTS.md §3 (porting traps) and §4 (IO contract) first. Mono in → mono or
  stereo out as the effect needs. Oversample nonlinear cores (rule 4). Smooth every param
  (rule 2).
- **Model:** Opus for each port (DSP, subtle). Sonnet for 7a's palette UI.

## 2. Per-port gates (every sub-step)

1. `just test`: the **block conformance test** (7a) passes for every new variant: 44.1/48/96
   kHz × block sizes 1–2048 incl. odd, finite, mix 0 = latency-aligned dry, bypass aligned,
   reported latency correct, ring-out tails retire.
2. A unit test of what makes the effect *that* effect (e.g. a compressor's static curve, a
   chorus's modulation depth, a pitch shifter's interval within ±5 cents).
3. `just rtsan` clean, with the new variant rendered over a tuba fixture.
4. Where the RNBO harness (`tools/pitch_lab/rnbo_harness.cpp`) can run the source, the port
   matches the RNBO render (level within 1 dB, spectrum shape by eye). Optional, not a gate.
5. The human plays it and rates it (default palette vs Experimental).
6. PROGRESS entry, commit.

## 3. Sub-steps

Order: infrastructure, then what the SousaFX gain-stage chain and bassline need first
(dynamics, filters, wobble, pitch), then colour (modulation, drive, space), then the
pitch-tracked synth and FM/phase-distortion sound design.

| # | Sub-step | Builds |
| --- | --- | --- |
| 7a | **Library scaffolding** | Palette sections by category (collapsible), an Experimental section, `CatalogEntry::category` and `experimental` flag; the block conformance test over every registry entry; a short codebox→C++ porting note in `engine/dsp/PORTING.md`. |
| 7b | **Tuba analysis** | Port `tuba_freq_tracker_v3` from `tools/pitch_lab/proto.cpp` (40 ms median to note, 96 % in-note accuracy, 0 octave errors on the lab set), plus an envelope follower and `isPlaying`. Published per block as an **analysis context** every effect can read (pitch Hz, confidence, envelope, isPlaying; tempo and beat phase join in milestone "Tempo"). A **Pitch Tracker** block shows it. |
| 7c | **Compressor** | §4 Dynamics. GR meter, sidechain HPF, GR control-out. |
| 7d | **Limiter, Gate, Transient Shaper** | §4 Dynamics. Gate written from scratch (`isGating` out). |
| 7e | **Routing: Crossover, Mixer, Crossfade** | Written from scratch (`yup_dsp` Linkwitz-Riley). Then the **SousaFX gain-stage chain** as a factory rig: limiter → crossover → per-band compressors → final comp → last limiter. |
| 7f | **Filter, DJ Filter** | §4 EQ & filters. SVF written from scratch on yup's VA-SVF; envelope-to-cutoff from the analysis context. |
| 7g | **Wobble** | Filter variants + LFO (rate in Hz; synced in the Tempo milestone) + envelope-scaled floor/ceiling, modelled on SousaFX's wobble patchers. |
| 7h | **Formant / Vowel, Comb** | §4 EQ & filters. |
| 7i | **Octaver / Sub, Pitch Shifter, Freq Shifter** | §4 Pitch. Need 7b. Sideband growl and SSB space shift are named priorities. |
| 7j | **Chorus, Tremolo** | §4 Modulation. |
| 7k | **Flanger, Phaser, Rotary / Vibe** | §4 Modulation. Through-zero flanger and barberpole comb phaser are named priorities. |
| 7l | **Drive: Overdrive variants, Distortion, Wavefolder, Bitcrusher, Cab** | §4 Drive. |
| 7m | **Delay variants, Granular** | §4 Time & space. |
| 7n | **Reverb variants** | §4 Time & space. |
| 7o | **Tuba Synth, PD Shaper** | §4 Pitch & synth and Sound design: three variants only (§6). Need 7b. |

A sub-step that grows past one session splits (e.g. 7l into 7l1 Overdrive/Distortion,
7l2 Wavefolder/Bitcrusher/Cab).

## 4. Families, variants and sources

Rating in brackets is the source's `ratings.json` value. **Bold** = planned for the default
palette (subject to the human's rating of the port). Plain = Experimental, ported if time
allows or on request. "Scratch" = written by us (no rated source).

### Dynamics

| Family | Variants (source) | Common params |
| --- | --- | --- |
| ★ Compressor | **VCA** (`comp_ssl_g384_bus_vca` [5]); **Vari-mu** (`comp_fairchild_6386_varimu` [5]); **Opto** (`JClones_CA2A` [5], LA-2A clone; beats `comp_la2a_t4b_opto_leveler` [3]); Character (`JClones_Molot` [4]); FET-ish (`JClones_LMC1` [4]); Tube opto (`JClones_CL1B` [4]); Auto (`comp_crest_flux_autoballistic` [4]); Airwindows (`VariMu` [5]) | threshold, ratio, attack, release, makeup, mix, sc_hpf |
| ★ Limiter | **Brickwall** (`JClones_Classic_Master_Limiter` [5], lookahead); **Modern** (`JClones_FabModern_Limiter` [4]); **Clipper** (Airwindows `ADClip9` [5]); Phase eraser (`limiter_allpass_phase_antiklip` [4]); `JClones_Hyrax` [4] | ceiling, release, gain |
| ★ Noise Gate | **Gate** (scratch) | threshold, hysteresis, attack, hold, release, range |
| Transient Shaper | **LDR** (`comp_ldr_microdynamics_shaper` [4]) | attack, sustain, mix |
| Multiband | OTT inflator (`comp_multiband_ldr_ott_inflator` [4]) | depth, mix |
| Ducker | later: needs a sidechain input (`comp_kick_sidechain_lowshelf_duck`, unrated) | |

### Routing & utility

| Family | Variants | Notes |
| --- | --- | --- |
| ★ Crossover | **2-band**, **3-band** (scratch, yup Linkwitz-Riley) | multi-output block |
| ★ Mixer | **Mixer** (scratch) | N inputs, level and pan each |
| ★ Crossfade | **A/B** (scratch) | equal-power; manual or envelope-follow |
| Splitter | dropped: cords already fan out | |
| Stereo Tools, Phase Rotator | later | |

### EQ & filters

| Family | Variants (source) | Common params |
| --- | --- | --- |
| ★ Filter | **SVF** multimode (scratch); **Dual-SVF ladder** (`lp_cat_dual_svf_ladder` [5]); **OTA** (`lp_pole_mixing_ota` [5]); **Sallen-Key** (`lp_korg35_sallen_key` [4]); Nonlinear biquad (`lp_nonlinear_biquad` [4]); Acid (Airwindows `ZAcidLowpass`, unrated) | cutoff, resonance, drive, env_amount, mix |
| ★ DJ Filter | **Sweep** (scratch, on SVF) | one bipolar knob, resonance |
| ★ Wobble | **Wobble** (scratch: Filter variant + LFO + envelope floor/ceiling) | rate, depth, floor, ceiling, shape, filter variant |
| Formant / Vowel | **Cascade** (`yoi_cascade_formants` [5]); **Parallel** (`yoi_parallel_formants` [4]); **Peaking** (`yoi_peaking_formants` [4]); **Wah** (`filter_crybaby_fasel_inductor_wah` [4]); Scream (`filter_ventricular_metal_scream_formant` [4]) | vowel, shift, resonance, mix |
| Comb | **Scream** (`comb_tanh_scream` [5]); **Pitch-tracked** (`09_pitch_tracked_comb_resonator` [5]); **Allpass** (`comb_allpass_cascade` [4]); **Lowpass loop** (`comb_lowpass_loop` [4]) | tune, feedback, damping, mix |
| Tilt EQ | later (small; may join EQ) | |

### Pitch & synth

| Family | Variants (source) | Notes |
| --- | --- | --- |
| Pitch Tracker | **Tracker v3** (pitch_lab `proto.cpp`; codebox v3 unrated, v2 [5]) | analysis only, 7b |
| ★ Octaver / Sub | **Sub** (scratch: tracked sine/square, −1/−2 oct, optional 12th); **Sideband growl** (`sideband_sub_growl` [5]); **Octave-up fuzz** (`octave_fwr_fuzz` [4]) | |
| ★ Pitch Shifter | **Microshift** (`harmonizer_minishift_doubler` [5]); **Interval** (`harmonizer_psola_interval` [4]); **Scale harmonizer** (`harmonizer_scale_degree` [4]); **Shifter ±24 st** (scratch, delay/granular; no rated source) | |
| Freq Shifter | **Bode SSB** (`11_bode_ssb_freq_shifter` [5]); **Space shift** (`ssb_space_shift` [5]) | |
| Tuba Synth | **Reese** (`reese_liquid_5limit` [5]); **VPS orbit** (`vps_liquid_orbit` [5]) | 7o. Later, on request: Laser, Bitwise, Van der Pol, Formant, Hard sync, Animator, Delay-loop, Supersaw, Phaseshaper lead, FOF vowel |

### Modulation

| Family | Variants (source) | Common params |
| --- | --- | --- |
| ★ Chorus | **BBD clock matrix** (`chorus_bbd_blep_clock_matrix` [5]); **Velvet ensemble** (`chorus_velvet_noise_ensemble` [5]); **Juno** (`chorus_bbd_compander_juno` [4]); **Supersaw animator** (`chorus_supersaw_waveform_animator` [5]); **Wide ITD** (`chorus_psychoacoustic_hyperbolic_itd` [4]); TakeCare (Airwindows `TakeCare` [5], modulated delay) | rate, depth, mix, width |
| ★ Tremolo | **Harmonic 2-band** (`harmonic_two_band_tremolo` [5]); **Harmonic 3-band** (`harmonic_triband_tremolo` [4]); **Classic / Autopan** (scratch) | rate, depth, shape, mix |
| Flanger | **Through-zero** (`flanger_through_zero_jet` [5]); **SSB** (`flanger_ssb_shift` [5]); **Barberpole** (`barberpole_comb_ssb_flanger` [4]) | rate, depth, feedback, mix |
| Phaser | **Allpass** (`phaser_allpass_feedback` [5]); **Harmonic-tracked** (`phaser_harmonic_track` [5]); **Barberpole comb** (`barberpole_comb_phaser` [5]) | rate, depth, feedback, mix |
| Rotary / Vibe | **Leslie** (`chorus_leslie_doppler_sdf` [5]); **Univibe** (`chorus_univibe_optical_throb` [5]); **Scanner** (`chorus_hammond_scanner_lc` [4]) | speed, depth, mix |

### Drive

| Family | Variants (source) |
| --- | --- |
| ◆ Overdrive (add variants) | **Triode** (`triode_bias_shift` [5]); **Transformer** (`transformer_flux_sat` [5]); **Tube Screamer** (`ts_feedback_diode_od` [4]); **Console** (`JClones_AC1` [4]); **Tape 2** (`JClones_AC2` [4]) |
| Distortion | **Rectifier sag** (`rectifier_sag` [5]); **RAT** (`rat_slew_hardclip` [4]); **High-gain amp** (`highgain_cascade_amp` [4]); **Push-pull** (`pushpull_crossover` [4]); **Heterodyne inverter** (`modal_heterodyne_inverter_dist` [5]) |
| Wavefolder | **Buchla 259** (`buchla259_parallel_wavefolder` [4]); **Chebyshev** (`12_adaa_chebyshev_wavefolder` [4]); **Liquid** (`adaa_fold_liquid` [4]) |
| Bitcrusher | **Pitch-hold crush** (`bitcrush_pitch_hold` [4]) |
| Cab | **Speaker excursion** (`cab_speaker_excursion` [5]); IR loader later |

### Time & space

| Family | Variants (source) |
| --- | --- |
| ◆ Delay (add variants) | **BBD** (`dly_bbd_echo` [5]); **Reverse** (`dly_reverse_echo` [5]); **Freq-shift spiral** (`dly_freqshift_spiral` [5]); **Dub** (`dly_dub_echo` [4], free time until synced) |
| ◆ Reverb (add variants) | **Spring** (`rev_spring_dispersion_tank_v2` [5]); **Room** (`rev_sdn_room` [5]); **Velvet** (`rev_velvet_grain` [5]); **Cloud** (`rev_kron_cloud` [5]); **Dark hall** (`rev_fdn4_dark_hall` [4]); **Coupled rooms** (`rev_coupled_rooms` [4]); **Thick** (Airwindows `VerbThic` [5]); **Tiny** (Airwindows `VerbTiny` [5]); Ultralight (Airwindows `Ultralight2`, unrated) |
| Granular | **Grain cloud** (`dly_grain_cloud` [5]) |
| ★ Stutter | moves to the Tempo milestone (§6) |

### Sound design: phase distortion (7o)

| Family | Variants (source) |
| --- | --- |
| PD Shaper | **Quadrature Chebyshev** (`quadrature_chebyshev_shaper` [5]) |

Later, on request (all rated 4–5, all pitch-tracked): Heterodyne PD, Vector Lissajous, Wave
pulse PM, Phasor sync, Retuned exp FM, Loopback FM, Asymmetric ADFM, Liquid ADFM, Chirp
spectral delay, Heterodyne FOF.

### Not planned (milestone 7)

Sources rated ≤ 3, mrelwood (GPL-3, §6), the drum synths (Performance milestone),
`ai_tuba_env` followers (feed 7b's envelope choice once rated; also Engine Inputs in the
Bindings milestone), `selector_ramp_24` (a utility already covered by bindings), and the
analysis-only `00c`/`00d`/`01_harmonic_isolator` (candidates for Engine Inputs later).

## 5. To rate before the relevant sub-step

| Sub-step | Unrated sources |
| --- | --- |
| 7b | `tuba_freq_tracker_v3`; `ai_tuba_env`: `cascade_env_follower`, `hilbert_envelope`, `log_db_follower`, `peak_ar_follower`, `rms_true_follower`, `vactrol_opto_env`, `vu_ppm_meter_env` |
| 7c–7d | `comp_ssl_g384_bus_vca_mono`, `comp_ssl_g384_bus_vca_mono_lowband`; Airwindows `ButterComp2`, `Dynamics3`, `PurestSquish`; JClones `O3_Maximizer`, `OInflator`, `VBL` |
| 7f | Airwindows `ZAcidLowpass` |
| 7l | Airwindows `Density3`, `ChannelX`, `TapeHack2`, `X2Buss`, `RCInflator2_Ideal`, `ZOutputStage`; JClones `SatBuss`, `SatChannel`, `TapeHead`, `RS124` |
| 7n | Airwindows `Ultralight2`, `PaulWide` |

## 6. Decisions (the human, 2026-12-03)

- **mrelwood is left out** (GPL-3.0-or-later would make TubaRig builds GPL-3). TubaRig stays
  GPL-2.0-or-later.
- **Pitch and envelope come from one engine-wide analysis** of the Input block (7b), published
  to every block per audio block, matching the generator's `in3` convention. Tempo and beat
  phase join the same context in the Tempo milestone.
- **Synced effects ship with rates in Hz / times in ms** (Wobble, Tremolo, Chorus, Dub delay)
  and gain sync in the Tempo milestone. **Stutter moves to the Tempo milestone.**
- **Sound design is narrowed to the human's list:** Reese and VPS orbit (Tuba Synth),
  Quadrature Chebyshev (PD Shaper). Named priorities elsewhere: sideband sub growl (Octaver),
  barberpole comb phaser (Phaser), through-zero flanger (Flanger), SSB space shift (Freq
  Shifter). Every other synth/FM variant waits for a request.
- **Order** as in §3 (dynamics and the gain-stage chain first). 7f–7g (Filter, Wobble) may move
  ahead of 7c–7e if wobble matters more for playing soon; they need only 7a and 7b.
