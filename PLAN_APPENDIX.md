# TubaRig: Plan appendix

Reference for `PLAN.md`. Read a section only when a task needs it. Sections are numbered §A1–§A11 and cited from the core plan.

In catalogs, **◆** marks what the mini-rig builds (PLAN.md §4) and **★** marks the next core set after it.

---

## A1. Reference material

| Source | What to take from it |
| --- | --- |
| `~/Documents/SousaFX-rnbo-docs/docs/bindings.md` | The **complexity ceiling** for bindings: modifier layers, chords, multi-tap counts, long-press defaults, allow/deny latches tied to deadzones, tuba-is-playing gating, dual-function d-pad, hold/freeze. |
| `~/Documents/SousaFX-rnbo-docs/docs/overview.md` | Gain-stage structure (initial limiter → crossover → per-path compressors → final comp → last limiter), delay feedback limiters, presets, noise gate. |
| `~/Documents/Max 8/Projects/SousaFX-rnbo/patchers/` | Reference implementations: `deadzone scaled radial`, `function_with_two_curves`, `smoothstep3`, `selector_rampsmooth`, `switch_*_fx`, `jb.dpad_subdiv`, `jb.diagonally`, `jb.stutter*`, `jb.crossfade`, `ra.crossover`. |
| `/Volumes/Dev/sousa_fx_generator/` | About 280 DSP algorithms in codebox~ with paraminfo files, human ratings in `ratings.json` (1–5), tuba recordings in `tuba_recs/`, and `tools/pitch_lab`. Main source for the effect library. Read its `AGENTS.md` §3 (porting traps) before porting. Also: 229 RNBO patches (`generated_rnbopat/`) in 21 families, matching C++ exports (`generated_fx/`), and ports of third-party effects: Airwindows (19, MIT), mrelwood JSFX (9) and JSFX clones (23). **Check each third-party original's license before porting it into GPL-2.0-or-later TubaRig.** **Location:** the external NVMe `/Volumes/Dev`, the main copy since 2026-12-26 (before that, a network share from the human's other Mac). If `/Volumes/Dev` isn't mounted, stop and ask the human; never copy the folder (or its ~16 GB `papers_library/`) to the internal disk. |
| <https://github.com/Ableton/link> | Ableton Live Link, for later tempo sync (§A8, §A10). |
| <https://github.com/Minimuino/thumbstick-deadzones> | Deadzone modes. |
| <https://www.orderedbytes.com/controllermate/> | UX model for the binding language. |
| <https://github.com/pure-data/pure-data> | Visual style model for both editors (PLAN.md §5). |
| `third_party/yup/docs/` (also <https://yup.readthedocs.io>) | YUP API docs. Read the page before using a YUP class. |
| `third_party/yup/modules/yup_audio_graph/`, `examples/audiograph/` | Compile-and-publish audio graph and a working node-graph editor. Reference for the engine and canvas. |
| `third_party/yup/modules/yup_audio_gui/graph/` | `AudioGraphComponent` / `AudioGraphNodeView`: starting point for the canvas. |
| `third_party/yup/cmake/yup_dependencies.cmake` | How SDL3 is fetched and which subsystems are switched off. |

---

## A2. Hot-swap mechanism (full)

**Requirements.** Adding, deleting, rewiring, swapping variants and loading presets all happen while audio runs, with no click, dropout or CPU spike. Reverb/delay tails ring out naturally when the block is swapped out or deleted. From the user's view a swap completes within one audio block; preparation happens before that.

1. **Prepare off-thread.** RigCompiler instantiates new nodes, calls `prepare()`, preallocates delay lines and IR buffers on a worker thread, and applies the rig's parameter values. (A variant change writes the values it carries over by role tag into the rig: `edits::setVariant`.)
2. **Publish.** The new RenderPlan contains both old and new nodes, with a **swap envelope** per affected slot. Published by atomic swap.
3. **Run the outgoing block's `tailPolicy`:**

   | Policy | Used by | Behavior |
   | --- | --- | --- |
   | `crossfade` | EQ, filters, drive, dynamics, pitch, modulation | Equal-power crossfade old → new over **30 ms** (5–200 ms configurable). Both run during the fade. |
   | `ringOut` | reverb, delay, stutter, looper playback, resonant combs | Old node's **input** fades to 0 over 20 ms; its **output** stays summed into the same destination. New node's input fades in over 20 ms. Old node retires when output RMS < −80 dBFS for 100 ms, or after `tailEstimateSeconds() × 1.5`, or at a hard cap (default 12 s) with a 500 ms fade. |
   | `instant` | gain, utility, meters | Swapped at a block boundary with parameter smoothing only. |

4. **Retire.** Retired nodes go to the ReleasePool, a lock-free queue the main thread drains and destroys.
5. **Rewiring** (moving a cord or inserting mid-chain) crossfades the old plan's output with the new plan's output for the affected subgraph. Nodes shared by both plans keep their state.
6. **CPU guard.** Overlap temporarily doubles the cost of swapped nodes. The compiler warns if projected peak CPU exceeds a budget (default 70% of block time) and queues further swaps until earlier tails retire.
7. **Bypass** uses the same crossfade (dry/wet). Lookahead blocks need latency-compensated bypass.

**Fallback if our engine stalls:** a "slot node" design over YUP's `AudioGraphProcessor` (each slot holds outgoing and incoming instances and runs the tail policy) covers variant swap, insert, delete and bypass. Only full rewiring crossfades are lost. Before writing the engine, read `yup_AudioGraphProcessor.cpp`, `yup_AudioGraphModel.cpp` and `yup_AudioGraphAllocationStats.h` and note which ideas to reuse.

**Swap test metrics** (`tubarig-render --swap-test`): click detector = peak of a 2nd-order high-passed difference signal vs a no-swap baseline (≤ baseline + 3 dB); no NaN/Inf; no overruns at 64 samples; energy in the 200 ms after a ring-out swap ≥ a set fraction of the pre-swap reverb level.

---

## A3. Binding semantics

- **Port types:**

  | Type | Meaning | Cord (Pd look) |
  | --- | --- | --- |
  | `Value` | float, usually 0–1 or −1–1 | thin solid |
  | `Gate` | bool | thin solid |
  | `Trigger` | true for one tick | thin dotted |
  | `Index` | int | thin dashed |
  | `Vec2` | stick | thin double |

  Implicit coercions: Gate→Value (0/1), Value→Gate (> 0.5), Trigger→Gate (one tick), Index→Value. Anything else needs an explicit block.
- **Dataflow, evaluated every tick** (one audio block), topologically sorted. Stateful blocks keep state between ticks. Cycles are rejected unless they pass through a `Previous` block (one-tick delay).
- **Deterministic:** same input timeline + same program = same output.
- **Many-to-one:** a Target block's combine mode: last-writer-wins (default), add, multiply, max, min, priority.
- **Live editing:** recompiling keeps the state of blocks whose ID and type are unchanged, so edits mid-performance don't reset latches.
- **Macros:** any selection collapses into a reusable Macro with exposed inlets, outlets and parameters, saved in a user library (like Pd abstractions). This is the main defense against the sprawl of `jb.bindings.rnbopat` (≈300 `t`, ≈260 `change`, ≈200 `s`/`r` objects).

---

## A4. Binding block catalog: 45 blocks in 9 families

Every row is needed to express at least one line of `bindings.md`. Anything else can be built as a Macro.

**A. Sources**

| Block | Out | Notes |
| --- | --- | --- |
| ◆ Button | Gate, Trigger(press), Trigger(release) | any face, shoulder, start/select, L3/R3 |
| ◆ Trigger (analog) | Value | LT/RT 0–1 |
| ◆ Stick | Vec2 | raw left or right stick |
| ◆ D-pad | Index(0–8), 4× Gate, pressed Gate, press/release Trigger | 8-way with diagonals, 0 = released; `diagonal_mode` latch (default) / delay / off: jb.diagonally anti-ghosting (2026-12-10) |
| ★ Engine Input | Value/Gate | tuba envelope, pitch Hz, pitch confidence, onset Trigger (`yup::OnsetDetector`, tuned on `tuba_recs/`), tempo, beat/bar phase, looper state, any DSP control-out |
| Constant | Value/Index | |
| Gyro | Vec2/Value | later |

**B. Stick geometry**

| Block | Notes |
| --- | --- |
| ◆ Deadzone | scaled radial (default), radial, axial, sloped axial, hybrid. Inner and outer size. Out: Vec2 + `inDeadzone` Gate. |
| ◆ Split Axes | Vec2 → X, Y, Up, Down, Left, Right half-axes (each 0–1) |
| ★ Polar | Vec2 → magnitude (0–1), angle (0–1 of a turn, clockwise from up; kept below `hold_below`). Built 2026-12-21 |
| Sector | angle + magnitude threshold → Index of N zones (8-way stick menus) |

**C. Button gestures**

| Block | Notes |
| --- | --- |
| ◆ Toggle | Trigger → Gate flip, optional reset input |
| ★ Momentary/Latch | momentary while held; latches if the modifier is released first |
| ★ Multi-Tap | counts taps in a window. Out: Index(count) on window close, live count, long-press Trigger. Params: window ms, min/max count, offset, hold-for-default ms and value. Built 2026-12-21 as **MultiTap**, plus `tap1`–`tap4` Triggers; reaching the max answers at once |
| ◆ Long Press | Trigger after N ms held, plus "released before N ms" Trigger |
| Double Press | same input twice in a row |
| ★ Chord | N inputs within a window → Trigger/Gate; suppresses the individual presses |
| ★ Layer (Modifier) | routes one input to one of K outputs by held modifiers (none / Start / Select / Start+Select). Built 2026-12-10: an Index to none / a / b / ab, `on_switch` zero or hold. 2026-12-28: a Gate too, and `on_switch` press with keep / latch / off per bank (latch is SousaFX's "perma-enable", so it also covers Momentary/Latch) |

**D. Logic & routing**

| Block | Notes |
| --- | --- |
| ◆ Logic | AND / OR / XOR / NOT, N inputs |
| Edge | Gate → `rise` / `fall` Triggers. Built 2026-12-15 (first tick only looks) |
| QuickRelease | Value let go quickly (falls ≥ `drop` within `window_ms`, ends below `rearm`) → `snap` Trigger, `released` Gate (until the value rises above `rearm`). Built 2026-12-16 for Delay JB's Kill (SousaFX `R_magnitude` delta < −0.22) |
| ★ Compare | Value vs threshold with hysteresis → Gate. Built 2026-12-21: `a` against `b` (unwired: `value`) by `op` >= > == != <= <, `hysteresis` (0), `tolerance` for == / != |
| ★ Allow/Deny Latch | set/reset flip-flop with optional "reset only when X". The SousaFX idiom: "allowed after LB pressed, denied after LB released and stick in deadzone." Built 2026-12-21 as **Latch**: `set`, `reset` (both at their rise), `reset_when` (a reset waits for it). 2026-12-30: **ChangeWhen**, on / off memory that changes only while `when` is on (levels, not rises) |
| ★ Gate | passes Value while open; when closed: hold, return to default, or ramp to default. Built 2026-12-10 as **ValueGate**, plus `ignore` (default: changes made while closed never land) |
| ◆ Select (Mux) | Index chooses one of N inputs |
| Route (Demux) | Index sends input to one of N outputs |
| Change | Trigger when the input changes |
| Previous | one-tick delay; the only legal feedback |

**E. Shaping**

| Block | Notes |
| --- | --- |
| ◆ Scale | in-range → out-range, clamp, invert, bipolar↔unipolar |
| ◆ Curve / Taper | power, exp, log, S-curve (smoothstep-3), audio taper; bipolar with independent curve per side |
| ★ Breakpoint | multi-segment function with per-segment curve and an in-box editor (`yup_dsp` `BreakpointCurve`) |
| Easing | named easing curves applied to 0–1 |
| ★ Quantize | snap to N steps or a list |
| Math | + − × ÷ min max abs mod pow |
| Expression | one-line formula on `yup_expression`: compiled on a worker thread, non-allocating evaluate; string expressions rejected |

**F. Time & motion**

| Block | Notes |
| --- | --- |
| ◆ Smooth | one-pole lag, separate up and down times |
| ★ Ramp / Glide | on change, move to target over T ms with easing |
| Slew Limit | max units/s, separate rise and fall |
| Delay | delays a Trigger, Gate or Value by N ms |
| ★ Integrator | stick deflection → rate of change of an accumulated value, optional spring-back |
| Sample & Hold | Trigger samples the input |
| Envelope | AR/ADSR from a Gate |
| Timer | time between Triggers or how long a Gate was held |
| Interval | a Trigger every `period_s` (0.1–600 s) of wall-clock time, independent of tempo and transport; `enable` Gate (unwired = on), `reset` Trigger, `phase` 0–1 out. Built 2026-12-08 (§A12) |

**G. Tempo**

| Block | Notes |
| --- | --- |
| ★ Tap Tempo | Trigger → BPM, sets beat 1, round-to-integer option |
| ★ Subdivision | Index → note value (dotted, triplet, quintuplet table), out in ms, Hz, beats |
| SubdivMap | 8-way direction → a latched subdivision index; `changed` Trigger, `repeat_hold` Gate (re-pressing the current length, for LFO JB's 180 Flip), `enable` lock-out. From jb.dpad_subdiv; built 2026-12-10 |
| Clock | tempo → phase, beat and bar Triggers, swing |
| LFO (control-rate) | sync or free, shapes, phase offset, reset |

**H. State & menus**

| Block | Notes |
| --- | --- |
| ◆ Menu | Index state with next, prev, set, wrap/clamp; named items show in the Perform view |
| Counter | count Triggers, reset, limits |
| ★ Variable (Send/Receive) | named global value, the Pd `s`/`r` idiom; can be scoped to a Macro |
| Value Table | Index → row of values |

**I. Sinks**

| Block | Notes |
| --- | --- |
| ◆ Parameter Target | by node+param or role tag; absolute, relative or normalized; combine mode; shows in Active Bindings while changing |
| ◆ Graph Action | load preset, swap variant, bypass, mute a path, enable a send |
| Transport / Looper | tap, start, stop, clear, set length |
| Monitor | names a value for the Perform view |
| GateState | reads a chosen Noise Gate: `open` and `closed` Gates (fully open / fully closed): "is the tuba playing", by your own threshold. Built 2026-12-21; replaced Engine Input's `is_playing` 2026-12-23 |
| Rumble | on a Trigger, rumbles the controller: low and high motor strength, duration, active pad or all pads. Built 2026-12-08 (§A12) |

**Deliberately missing:** general loops and arrays, strings, scripting, MIDI. Expression + Macro cover the long tail. If a SousaFX behavior can't be expressed, add the smallest block that closes the gap.

**Later editor features:** palette with one-line descriptions, a small scope of a block's output over the last 2 s, sheets (organizational pages), Quick Map for beginners (pick control → pick parameter → curve).

---

## A5. Effect family catalog: 40 families in 9 groups

**Concepts.** Block = family + variant. All variants of a family expose a common macro parameter set tagged with role tags (e.g. `mix`, `decay`, `tone`, `predelay`, `size` for Reverb), then variant extras. Every block has in/out trims, mix where sensible, crossfaded bypass, mini meters (plus GR for dynamics). Port from `sousa_fx_generator`, prioritized by `ratings.json` (≥ 4 first), hand-translating codebox~ to C++. RNBO C++ export may be used locally as a reference to compare against, never shipped.

YUP lacks a compressor, limiter, gate, chorus, phaser and ladder filter; we write those. YUP provides biquads, Butterworth, Linkwitz-Riley, SVF/VA-SVF, oversamplers, ADAA antialiasers, clippers, fractional delays, partitioned convolution, onset detection, K-meter/loudness, Freeverb and Bungee time-stretch (reference only; too much latency).

**I/O & utility**

| Family | Notes |
| --- | --- |
| ◆ Input | mic in, trim, polarity, DC block, HPF, clip-latching meter |
| ◆ Output | main and monitor outs, monitor-only bus for metronome and alerts |
| ◆ Gain / Trim | |
| ★ Mixer / Sum | N inputs with level and pan |
| ★ Splitter / Send | parallel paths, pre/post sends |
| ★ Crossfade | A/B equal-power; manual or envelope-follow |
| ★ Crossover | Linkwitz-Riley 2/3-band (`yup_dsp`) |
| Stereo Tools | width, M/S, pan, autopan |
| Phase Rotator | allpass chain to even out tuba waveform asymmetry before dynamics |

**Dynamics**

| Family | Notes |
| --- | --- |
| ★ Compressor | clean VCA, vari-mu, opto. Sidechain HPF, external sidechain, GR meter. |
| ★ Limiter | lookahead brickwall, plus a clipper variant |
| ★ Noise Gate | threshold, hysteresis, hold, range; `isGating` control-out |
| Ducker | sidechain from drums, kick or metronome |
| Transient Shaper | |

**EQ & filters**

| Family | Notes |
| --- | --- |
| ◆ Parametric EQ | low shelf, 3 bells, high shelf, HP/LP 12/24 dB; response drawn in the inspector (live spectrum via `SpectrumAnalyzerState`) |
| ★ Filter | resonant multimode: SVF, ladder, OTA, dual SVF; envelope-to-cutoff input |
| ★ DJ Filter Sweep | one bipolar knob: left HP, center bypass, right LP |
| Tilt EQ | |
| Formant / Vowel | cascade formants, FOF vowel |
| Comb | tuned comb, tanh scream, pitch-tracked resonator |
| ★ Wobble | Filter + synced LFO + envelope-scaled floor/ceiling (the SousaFX bassline heart) |

**Drive**

| Family | Notes |
| --- | --- |
| ◆ Overdrive | Simper overdrive, tape (mini-rig); later triode bias shift, transformer flux. Pre-emphasis and post mid-trim. |
| Distortion / Fuzz | rat slew hardclip, rectifier sag, wavefolder |
| Bitcrusher / Decimator | |
| Cab / Speaker | speaker excursion model, IR loader later |

**Pitch & synth**

| Family | Notes |
| --- | --- |
| ★ Pitch Shifter | ±24 st, low-latency granular/delay; microshift detune, harmonizer |
| ★ Octaver / Sub | pitch-tracked sine/square 1–2 octaves down; optional 12th above |
| Pitch Tracker | analysis-only: Hz, confidence, onset; port `tuba_freq_tracker_v2/v3` |
| Tuba Synth | pitch-tracked synth: reese, sideband sub growl, phase distortion, VPS, sync laser |
| Freq Shifter / Ring Mod | |

**Modulation**

| Family | Notes |
| --- | --- |
| ★ Chorus | BBD Juno, BBD clock matrix, velvet ensemble |
| Flanger | through-zero, SSB |
| Phaser | allpass feedback, barberpole |
| ★ Tremolo / Autopan | synced, duty cycle, harmonic two-band |
| Rotary / Vibe | Leslie, Univibe |

**Time & space**

| Family | Notes |
| --- | --- |
| ◆ Delay | digital (mini-rig); later tempo sync, ping-pong, time-change modes (repitch, crossfade, jump), BBD, reverse, freq-shift spiral. Feedback loop has HP, LP and limiter. Freeze. |
| ◆ Reverb | Freeverb placeholder, Dattorro plate (mini-rig); later spring, SDN small room, velvet grain, hall |
| ★ Stutter / Beat Repeat | buffer repeat synced to subdivision, reverse, acceleration, autopan; `ringOut` |
| Granular / Freeze | grain cloud |

**Performance**

| Family | Notes |
| --- | --- |
| Looper | synced record/play/stop/clear, length in bars, status control-outs |
| Drum Sampler | 4 pads, retrigger at subdivision rate |
| Metronome | monitor bus only |

**Modulators as blocks:** LFO, Envelope Follower, Step Sequencer. Patchable to parameter modulation inputs and readable by bindings.

---

## A6. Metering and gain-stage view

Goal: answer "where am I clipping, and where is the gain going?" at a glance.

- **Per-block mini meters:** in/out, peak + RMS, 1.5 s peak hold. Dynamics add a GR bar.
- **Gain Strip** (Perform view): one thin vertical meter per block in signal order, main path by default, toggle per parallel path. Zones: green < −18 dBFS RMS; yellow −18 to −6; orange −6 to −1; red > −1 dBFS peak, latched until clicked. A ±dB delta label between meters shows each stage's gain change.
- **Headroom readouts:** input peak with a mic-gain hint, output true-peak, CPU/DSP load.
- **Implementation:** each node writes peak and sum-of-squares to a per-node atomic slot per block; UI reads at 30–60 Hz; no locks, no allocation.
- **Later:** K-system / LUFS-S on the main output (`KMeterState`, `LoudnessFilter`, `KMeterComponent`).

---

## A7. Presets (full)

| Kind | Contents | File |
| --- | --- | --- |
| Rig | nodes (type, variant, id, position), cords, parameter values, sends, latency settings | `*.tubarig.json` |
| Bindings | binding graph, embedded copies of macros used | `*.tubabind.json` |
| Scene | parameter snapshot for a Rig, partial allowed | inside the Rig file (later) |
| Performance | Rig + Bindings + Scenes + tempo defaults + notes | `*.tubaperf.json` |

- Files: `DataTree::createJson()` inside an outer `{ "schemaVersion": N, ... }`. Migrations run on JSON before it becomes a `DataTree`, live in `engine/presets/migrations/`, and old files always load.
- Targets resolve by `nodeId.paramId`, then role tag + node type. Missing targets show as red Target boxes.
- Loads go through the hot-swap path. Scene changes ramp parameters (default 50 ms).
- Auto-save on quit and preset change, with a ring of 20 numbered backups.
- Factory content over time: "Clean Tuba", "Dub Delay Solo", "Grit + Plate" (mini-rig), then "Wobble Bass", "Octave Growl", "SousaFX-lite".

---

## A8. Milestones after the mini-rig

Each ends with gates green and a short demo note.

**Bindings, full set.** All ★ binding blocks, Engine Inputs (envelope, `isPlaying`, onset), Macros and a Macro library, sheets, block scopes, Quick Map. Optional gamepad-timeline record/replay for regression tests of the SousaFX idioms (N+E chord bank select, Start-layer N/E/S/W, multi-tap looper length with hold-default, LB-allow/deadzone-deny latch, Select-hold of feedback, double-press reverse, quick-vs-held d-pad).

**Effect library.** ★ families first, then the rest, one task per family, ported from top-rated `sousa_fx_generator` variants. Per block: unit + RT-safety tests, and your rating ≥ 3 to enter the default palette; lower-rated blocks go to an "experimental" palette. Includes dynamics written from scratch and the full SousaFX gain-stage chain.

**Rig editor extras.** Parameter panel mode (flat list of all parameters), sub-rigs (group into a box, like Pd subpatches), beginner linear chain view, Scene presets.

**Tempo & performance.** Tap tempo, Clock, Subdivision tables, synced Delay/Stutter/Tremolo, **Ableton Link** (§A10); then Looper, Drum Sampler, Metronome on the monitor bus. Gate: sync drift < 1 sample per minute.

**SousaFX-lite.** Using only the two editors (no new C++), rebuild as much of SousaFX's `bindings.md` and signal flow as possible as a factory Performance. Missing behaviors become small new blocks or engine fixes.

**Young-tubist release.** Onboarding wizard (interface → mic gain with input meter → pair controller → starter Performance); docs for a 14-year-old (what a gain stage is, what a binding is, five recipes; mention the **controller keep-alive**: many controllers switch themselves off after ~15 minutes without input, and Interval (e.g. 240 s) → Rumble (soft, ~80 ms) keeps them awake; not shipped as a factory binding, by the human's choice); signed and notarized macOS build; Windows build (YUP's WASAPI/ASIO); opt-in crash reporting. Gate: a fresh tester gets sound and wobble in < 15 minutes without help.

---

## A9. More risks

| Risk | Default |
| --- | --- |
| Binding language grows into a programming language | Stick to the 44-block set; new blocks need a concrete `bindings.md`-style use case; push complexity into Macros. |
| Two editors may confuse beginners | Same Pd look for both; Quick Map hides the binding graph for simple mappings. |
| Missing YUP DSP classes (dynamics, modulation) | Written by us, mostly ported from the generator anyway. |
| YUP audio device layer is JUCE 7-derived | Test latency and interface hot-unplug in step 1 and before release; report upstream. |
| GPU-only rendering on macOS (Metal) | Test on the oldest supported Mac when the canvas lands. |
| Fewer stock widgets and examples than JUCE | Canvas is custom either way; budget extra time for knobs and inspector. |
| Heavy first build (Rive, HarfBuzz, SDL3, AsmJit…) | Link only needed modules; use a build cache. |
| CPU doubling during ring-out overlaps | CPU guard queues swaps; desktop only for v1. |
| Scope creep from ~280 generator algorithms | Only ★ families in the default palette; the rest are ported on demand. |
| SDL3 on macOS uses GameController.framework and IOKit HID side by side | Test the Xbox Elite 2 over USB and Bluetooth in step 1; document disabling "Share Gestures". |

---

## A10. Deferred ideas

- **YDSP** (YUP's JIT DSP language): on the Mac, done as the Script block (2026-12-31, PLAN_AI_CONTROL.md §5); still deferred on the Pi, whose player passes the sound through. The original note: fast A/B auditioning of generator variants, and a later "write your own effect" block. Needs a JIT entitlement (`com.apple.security.cs.allow-jit`) for notarized macOS builds; spike that first. A recompiled YDSP kernel would be a new `EffectNode` going through the normal SwapManager path. Limits: mono streams, no graph-level feedback, stepped params unless `smooth()`.
- **Debug MCP endpoint** using `yup_ai`, so an agent can inspect and drive the running app (list nodes, read meters, load presets, inject gamepad input). Debug builds only.
- **Plugin build** (AU/VST3/CLAP via `yup_audio_plugin(...)`), with a thin adapter wrapping a Rig as a `yup::AudioProcessor`.
- **Raspberry Pi 5, headless:** planned as milestone 13 (`PLAN_PI.md`): the same rig files played without a screen. Compiling a rig to C++ (as RNBO does) was considered and set aside there: the graph's overhead is about 2 %.
- **Multi-core** (see also `PLAN_PI.md` 13b)**:** borrow YUP's audio-workgroup joining for parallel branches if CPU gets tight.
- **Ableton Live Link** (<https://github.com/Ableton/link>): share tempo, beat phase and start/stop with Live and other Link apps on the network. The Clock block follows or leads the Link session; the audio thread reads Link's realtime-safe session state each block. **License:** Link is GPLv2+; TubaRig is GPL-2.0-or-later for exactly this reason, so Link can be built in directly.
- **MIDI and OSC:** built in milestone 10 (`PLAN_MIDI_OSC.md`): MIDI in and out, OSC out. OSC in waits for a request.
- **More gamepads:** DualSense (gyro, touchpad), Switch Pro, 8BitDo via SDL mappings (`gamecontrollerdb.txt`).
- **Performance capture and replay:** first-class capture and replay of an optional take containing dry microphone audio, raw controller trajectories, button events, tempo and transport information, the initial rig and binding configuration, and relevant parameter changes — a single capability supporting several otherwise independent activities. **Planned as milestone 12 (`PLAN_CAPTURE.md`):** explicit record, exact offline replay, in-app replay for mixing, and an agent that mixes and suggests blocks and bindings from reference recordings.

---

## A11. Gamepad layer details

- Apply patch 0001; call `SDL_InitSubSystem(SDL_INIT_GAMEPAD)` after YUP initializes SDL; load `gamecontrollerdb.txt` with `SDL_AddGamepadMappingsFromFile`.
- `SDL_AddEventWatch` for `SDL_EVENT_GAMEPAD_ADDED/REMOVED`, `BUTTON_DOWN/UP`, `AXIS_MOTION` (later `SENSOR_UPDATE`). YUP's own SDL dispatch ignores these types. The callback copies `event.common.timestamp` (ns) and the payload into the SPSC FIFO and never blocks.
- `ControllerState`: 15 buttons, 2 sticks (`vec2` in [−1, 1]), 2 triggers ([0, 1]), d-pad decoded to 8-way, gyro/accel (captured, unused at first), connection and battery.
- Deadzones are binding blocks, not hard-wired; raw sticks stay available. Modes: scaled radial (default), radial, axial, sloped scaled axial, hybrid, plus an outer (saturation) deadzone.

---

## A12. Interval and Rumble (controller keep-alive)

Added 2026-12-08 at the human's request. Many controllers turn off after about 15 minutes
without input; a soft, short rumble every few minutes keeps them on. Two general blocks
cover it, in a **Utility** section of the Bindings palette:

- **Interval** (source; in `enable` Gate, `reset` Trigger; out `trigger`, `phase`). Fires every
  `period_s` (0.1–600 s, default 240) of wall-clock time, counted from the binding ticks' `dt`,
  so it ignores the tempo and keeps running while the transport is stopped. `start`:
  `after_period` (default) or `immediately` (fire when it starts, is reset or enabled). An unwired
  `enable` is on; turning it off stops and clears the count. At most one trigger per tick. Its
  state survives recompiles (same id and type).
- **Rumble** (sink; in `trigger`, a Gate so Triggers and held buttons both wire). On each rising edge it queues a request: `low` and `high`
  motor strength (0–100 %, default 25 / 0), `duration_ms` (10–5000, default 80), `pad` active
  (default) or all. The audio thread pushes a trivially copyable `RumbleRequest` into an SPSC
  queue (`engine/io/Rumble.h`); the gamepad poll thread, which owns every SDL call, pops it
  and calls `SDL_RumbleGamepad` (joystick rumble: no `SDL_HAPTIC` needed). A full queue drops
  the request.
- Limits: bindings tick only while audio runs and power is on, so no keep-alive with the power
  off, in `--no-audio`, or with the audio device stopped. Not saved as a factory binding; the
  young-tubist docs mention the recipe (§A8).
- Gates: unit tests (Interval timing across block sizes and periods up to 600 s, enable,
  reset, start mode, recompile survival; Rumble edge detection, settings and clamping, a
  request through `Engine::process`); `just rtsan` clean with both ticked; the human feels the
  rumble on the Elite 2.

