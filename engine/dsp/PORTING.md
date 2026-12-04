# Porting a sousa_fx_generator effect to a TubaRig block

Short notes for milestone 7 (PLAN_EFFECTS.md). Read the generator's `AGENTS.md` §3
(codebox~ traps) and §4 (IO contract) first; this file is what changes on the C++ side.
Sources live on the share (`/Volumes/jbaylies/Documents/sousa_fx_generator`, PLAN_APPENDIX
§A1): `generated_fx/<folder>/<name>.txt` plus `<name>_paraminfo.txt` (the musician's
description, a good start for the param names and the block's doc comment).

## Shape of a port

- One family = one block type, its variants share role-tagged common params (see
  `Overdrive`, `Reverb`). Register each variant in `engine/graph/BlockRegistry.cpp` with its
  palette category; the default variant first, experimental ones last. Registering it puts
  it under the block conformance test (`tests/ConformanceTests.cpp`); add one unit test of
  what makes it *that* effect.
- File header: source path, author, licence (`ai_*` = the human's, Airwindows/JClones = MIT;
  mrelwood is GPL-3 and not ported).
- Port by hand into our style. Don't copy the generator's `let tmpN` / `s_` house style.

## codebox~ → C++

| codebox~ | C++ |
| --- | --- |
| `@param({min, max, exponent})` | `ParamSpec`: same id where it reads well for a musician, `Taper::logarithmic` for Hz/ms ranges, dB for gains. RNBO params jump; ours must be **smoothed** (rule 2): linear for gains, one-pole on the log for frequencies, crossfade or glide delay times. |
| `@state x = v` | member, set to `v` in `reset()` (and sized in `prepare()`); `reset()` must restore every `@state` initialiser. |
| `samplerate()` | `prepare()`'s rate, or the oversampled rate inside an oversampled core. Recompute coefficients there, not per sample. |
| `in1`/`in2`, `out1`/`out2` | input/output port 0. Mono or stereo in (`PortSpec::autoChannels`); process `getNumChannels()` channels with per-channel state. Stereo out only if the effect makes stereo. |
| `in3` (pitch Hz) | the engine's analysis context (7b), never a port. |
| `in4` (mod / tempo / bar) | a `mod` inlet (7c), or the Tempo milestone's context. |
| `history` / one-sample state | a member per channel. |
| `delay d(n)`; `d.next(x, t)` / `read`→`write`→`step` | `engine/dsp/DelayLine.h` (Hermite read, at least 2 samples back; see its comments), sized in `prepare()` for the maximum time at the actual rate (× oversampling). Check the source's read/write order to get its exact delay. |
| `svf` built-in | Chamberlin with a cubic limiter (AGENTS §3, `example26`): not linear. Reproduce it only where the sound depends on it; elsewhere use a TPT SVF. |
| `onepole`, `dcblock`, `slide`, `phasewrap`, `wrap`, `clamp`, `mstosamps`, `atodb`/`dbtoa` | write them out; check the coefficient formula in the RNBO-generated C++ (`verify_codebox.js --keep`) rather than guessing. |
| `Int` arithmetic | integer division traps are already in the source if it was ported from airwindows; keep the *intended* float maths. |
| `noise()` | a per-instance xorshift seeded in `reset()` (deterministic tests). |

## Real-time and quality rules (PLAN.md §9) that ports usually break

- No allocation, locks, strings or logging in `process()`; size everything in `prepare()`.
  New audio-thread entry points get `TUBARIG_NONBLOCKING`.
- Nonlinear cores run oversampled (rule 4; see `OverdriveBlock`'s 4× polyphase IIR), or use
  ADAA. The source usually runs at 1×: knobs that depend on the rate (airwindows'
  `overallscale`) must use the oversampled rate.
- Feedback loops: flush denormals (the engine sets `ScopedNoDenormals`) and keep DC out.
- **Report latency honestly** (`latencySamples()`): oversamplers, lookahead, and any fixed
  delay inside the wet path (box averages, a modulated delay's mean offset). The
  conformance test cross-correlates the wet output with the input and fails beyond ±1
  sample (it caught ToTape9's hidden ~2 samples). Time effects (`ringOut`) are exempt.
- The dry path inside `mix` and the common bypass are delayed by the reported latency.
- Ring-out blocks implement `tailEstimateSeconds()`; the tail must fall below −80 dBFS
  within 1.5× that estimate (capped at 12 s).
- Survive 44.1/48/96 kHz, blocks 1–2048, and every parameter at its min and max.

## Checking against the source

`tools/pitch_lab/rnbo_harness.cpp` runs RNBO's generated C++ offline over a mono file
(params baked in with `lab.py --set`). Matching level within 1 dB and the spectrum shape by
eye is a useful check, not a gate.
