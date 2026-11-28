# Electronic Tuba Multieffects Rig: Plan for AI-Led Development (YUP edition)

**Status:** plan only. No code has been written yet.
**Date:** 2026-11-19
**Working name:** `TubaRig` (rename whenever)
**Companion to:** `PLAN.md` (the JUCE edition). This file is the same product built on [YUP](https://github.com/kunitoki/yup) instead of JUCE. Pros and cons of the switch are in §15.

**Purpose, in two parts** (unchanged from `PLAN.md`):

1. **Build** a general, open, approachable multieffects rig for electronic tuba (and other low brass). A young tubist should be able to plug in a mic and a gamepad and get from "dry tuba" to "livetronica/dubstep tuba" in an afternoon. Then they should be able to grow into controllerism by editing bindings and effect chains visually.
2. **Measure** how good AI is at building this kind of software. Each milestone is a repeatable benchmark task with logged results (§11). YUP adds a second measurement: how well AI works in a framework it has seen far less of in training, with good local docs (§11.1).

**What is shared with `PLAN.md` and not repeated here.** These parts do not depend on the framework. `PLAN.md` stays the single source of truth for them, so the two plans cannot drift:

| Shared part | Where |
| --- | --- |
| Reference material table | `PLAN.md` header |
| Binding port types, semantics, and the **44-block catalog** | `PLAN.md` §4.1, §4.2 |
| Effect **family catalog** (40 families, tiers) | `PLAN.md` §6.2 |
| Swap policies table and swap-test metrics | `PLAN.md` §5.2, §5.3 |
| Preset kinds and file extensions | `PLAN.md` §9 |
| EVAL_LOG format, intervention taxonomy, headline metrics | `PLAN.md` §11 |

Everything else below is rewritten for YUP. Where a section only differs in small ways, it lists the deltas.

**Additional reference material for YUP:**

| Source | What to take from it |
| --- | --- |
| `yup/AGENTS.md` | YUP's own coding rules. They apply **only to edits inside the vendored `yup/` tree**, not to TubaRig code (see §13). |
| `yup/docs/` (also <https://yup.readthedocs.io>) | API docs. Agents must read the relevant page before using a YUP class, because YUP has diverged from JUCE 7. |
| `yup/docs/dsp/yup-dsp-language.md`, `ydsp-command-line.md` | YDSP, YUP's JIT-compiled DSP language. Third porting path for effects (§6.1). Read §5 "Realtime contract" and §8 "Known limitations". |
| `yup/modules/yup_audio_graph/`, `yup/examples/audiograph/` | Compile-and-publish audio graph and a working node-graph editor. Reference for the Rig engine and Rig editor. |
| `yup/modules/yup_audio_gui/graph/` | `AudioGraphComponent` / `AudioGraphNodeView`: starting point for the shared canvas. |
| `yup/cmake/yup_dependencies.cmake` | How SDL3 is fetched and which SDL subsystems are switched off (§3). |

**Out of scope for now:** VFX/visuals, MIDI controllers (design for them, don't build them), mobile, plugin hosting of third-party VSTs. (YUP makes mobile and web more reachable later. See §15.)

---

## 1. Decision summary

1. **YUP + CMake, pinned to a specific commit.** YUP is a git submodule at `third_party/yup`, pinned to a known-good commit, with a small `patches/` directory for local changes. Xcode projects are generated with `cmake -G Xcode`. Needs C++20, CMake ≥ 3.31, Xcode ≥ 15.2. The app target uses `yup_standalone_app(...)`. An AU/VST3/CLAP build of the same engine is later and optional, using `yup_audio_plugin(...)`. Windows builds come later from the same CMake.
   - **Why pin:** YUP is early-stage and its APIs change. Upgrades are deliberate tasks with their own EVAL_LOG entry, never a side effect of a fresh fetch.
2. **SDL3 for gamepads, reusing the SDL3 that YUP already links.** YUP uses SDL3 (release-3.4.x) for windowing on desktop, but builds it with `SDL_JOYSTICK OFF` and `SDL_HAPTIC OFF`. TubaRig carries a one-line patch to turn joystick (and later haptics) back on, then uses the `SDL_Gamepad` API. SDL2 is **not an option** here: SDL2 and SDL3 export clashing `SDL_*` symbols and cannot both be linked into one binary.
3. **Two visual languages share one canvas framework.** Same as `PLAN.md` §1.3. The canvas is built on YUP's GPU renderer (Rive, Metal on macOS), starting from `yup_audio_gui`'s graph components.
4. **Real-time safety comes from compile-and-swap.** Same design as `PLAN.md` §1.4. TubaRig owns its `RenderPlan` and `SwapManager`. YUP's `AudioGraphProcessor` already does compile, immutable-plan publish, delay compensation, and worker threads, but it swaps plans hard at block boundaries with no crossfade or ring-out. It is a reference and a fallback, not the engine (§5.4).
5. **Hot-swapping effects uses a per-block *tail policy*.** Unchanged (`PLAN.md` §1.5, §5.2).
6. **Bindings are evaluated on the audio thread, once per audio block.** Unchanged. Gamepad events reach the audio thread through a `yup::AbstractFifo`-backed SPSC queue.
7. **Presets are JSON files with a schema version.** Unchanged. Models live in `yup::DataTree` (YUP's evolution of `ValueTree`, with schemas and an undo manager), serialized with `DataTree::createJson()` / `fromJson()`.
8. **Automated listening replaces human listening as far as possible.** Unchanged. Tests use **GoogleTest**, to match YUP's own test setup, instead of Catch2.
9. **New: three effect-porting paths instead of two.** Hand-written C++ (default), RNBO export as a test oracle, and **YDSP** for fast iteration and user-written blocks (§6.1).

---

## 2. Architecture

```
┌──────────────────────────── Main (UI) thread ────────────────────────────────┐
│  YUP event loop (SDL3 pump)                                                  │
│    ├─ windowing / input events → YUP components                              │
│    └─ SDL_AddEventWatch: SDL_EVENT_GAMEPAD_*  ──► GamepadInput               │
│                                                    │ ns-timestamped events   │
│  Rig editor   Binding editor   Perform view        ▼                         │
│        │              │            ▲          SPSC FIFO ──────────────┐      │
│        ▼              ▼            │ atomics / SPSC (30–60 Hz)        │      │
│  RigModel (DataTree)  BindingModel MeterBus, BindingMonitor           │      │
│        │              │                                               │      │
│        ▼              ▼                                               │      │
│  RigCompiler ──► RenderPlan*    BindingCompiler ──► BindingProgram*   │      │
│   (worker thread prepares nodes, compiles YDSP kernels, then atomic   │      │
│    publish)                                                           │      │
│  ReleasePool: frees retired plans and nodes on the main thread        │      │
└───────────────────────────────────────────────────────────────────────┼──────┘
┌──────────────────────────── Audio thread ─────────────────────────────▼──────┐
│ 1. drain gamepad FIFO → ControllerState                                      │
│ 2. read engine analysis (envelope, pitch, isPlaying, onset, tempo phase)     │
│ 3. run BindingProgram (block rate) → parameter writes, graph-action requests │
│ 4. run RenderPlan: nodes in topological order, per-sample param smoothing    │
│ 5. run SwapManager: crossfades, tail retirement                              │
│ 6. write meters / monitor values to lock-free slots                          │
└──────────────────────────────────────────────────────────────────────────────┘
```

Difference from `PLAN.md`: there is no separate gamepad thread. YUP already pumps SDL events on the main thread, and SDL3 events carry nanosecond timestamps, so tap and hold timing does not depend on when the main thread gets around to them. M0 must confirm that the main-thread pump rate is high enough for stick motion (target: state updates ≥ 250 Hz while the UI is idle *and* while it is busy redrawing). Fallback: a dedicated thread calling `SDL_UpdateGamepads()` and polling state, if SDL3 allows it on macOS for the devices we care about.

### 2.1 Core interfaces (sketch, not final)

Same shape as `PLAN.md` §2.1, using YUP types:

```cpp
struct ParamSpec { ParamId id; yup::String name; float min, max, def; Taper taper;
                   yup::String unit; SmoothMode smooth; float smoothMs; RoleTag role; };

class EffectNode {                    // one per block instance
public:
  virtual BlockInfo info() const = 0;                  // type, variant, ports, params, tailPolicy
  virtual void prepare (double sr, int maxBlock) = 0;  // worker/main thread only
  virtual void process (AudioPorts&, ControlPorts&, int n) noexcept = 0; // audio thread
  virtual void reset() noexcept = 0;
  virtual float tailEstimateSeconds() const { return 0; }
  virtual ~EffectNode() = default;
};

class YdspEffectNode : public EffectNode;   // wraps a compiled YDSP graph (§6.1 path c)
```

- Audio ports, control outputs, and latency reporting: unchanged from `PLAN.md` §2.1.
- `EffectNode` deliberately does **not** derive from `yup::AudioProcessor`. That keeps the engine small and insulated from churn in YUP's processor API. A thin adapter can wrap a whole Rig as a `yup::AudioProcessor` for the plugin build.

### 2.2 Project layout

```
TubaRig/
  CMakeLists.txt            # add_subdirectory(third_party/yup); targets: app, cli, tests
  justfile                  # tubarig recipes: configure, build, test, render, bench
  AGENTS.md                 # TubaRig rules for agents (§13); points at PLAN_YUP.md
  third_party/yup/          # git submodule, pinned commit
  patches/yup/              # numbered .patch files applied at configure time (§2.4)
  engine/                   # depends on yup_core, yup_audio_basics, yup_dsp, yup_data_model,
                            #   yup_expression, yup_dsp_jit. No yup_gui.
    graph/                  # RigModel, RigCompiler, RenderPlan, SwapManager
    blocks/<Family>/        # effect blocks (C++), one .h/.cpp per block + variants
    blocks/ydsp/            # .ydsp sources for YDSP-backed blocks
    bindings/               # BindingModel, BindingCompiler, BindingProgram, blocks/
    io/                     # gamepad (SDL3), deadzones, controller state
    analysis/               # envelope, pitch, onset (wraps yup::OnsetDetector), tempo
    presets/                # JSON schema, load/save, migrations
    meters/
  app/                      # yup_standalone_app: editors, perform view, canvas
  cli/                      # tubarig-render: offline render + metrics (no yup_gui)
  tests/                    # GoogleTest: unit, golden, swap-click, binding timelines
  presets/factory/
  docs/
  evals/
```

TubaRig code uses its own namespace and file naming. It does not have to follow YUP's `yup_ClassName.h` convention.

### 2.3 What comes from YUP, and what we write

| Need | From YUP | We write |
| --- | --- | --- |
| App shell, windows, event loop | `yup_gui` (`YUPApplication`, `DocumentWindow`) | |
| Audio device I/O + selector UI | `yup_audio_devices`, `yup_audio_gui` (`AudioDeviceManagerPanel`) | |
| Audio file I/O for the CLI and tests | `yup_audio_formats` (WAV, FLAC, Ogg, Opus, MP3; AIFF only through `AppleCoreAudioFormat` on Apple platforms) | convert `tuba_recs/*.aif` to WAV once (M0) so the CLI and tests run on every platform |
| Data model, undo | `yup_data_model` (`DataTree`, `DataTreeSchema`, undo manager) | schemas, migrations |
| Lock-free FIFOs, atomics, threads | `yup_core` (`AbstractFifo`, `Thread`, `HighResolutionTimer`) | SPSC wrappers |
| Filters, crossovers | `yup_dsp` (RBJ/Zoelzer biquads, Butterworth, **Linkwitz-Riley**, SVF, VA-SVF, comb, first-order) | tuned variants |
| Oversampling, antialiasing | `yup_dsp` (`HalfbandOversampler`, `SincOversampler`, `AaIirAntialiaser`) | |
| Delay lines, convolution | `yup_dsp` (`FractionallyAddressedDelay`, `PartitionedConvolver`) | delay effects |
| Onset detection | `yup_dsp` (`OnsetDetector`, SuperFlux/ComplexFlux ODFs) | real-time tuning for tuba |
| Pitch shifting raw material | `yup_dsp` time stretching (Bungee backend) | low-latency shifter (Bungee is not low latency) |
| Metering | `yup_dsp` (`LevelProcessor`, `KMeterState`, `LoudnessFilter`), `yup_audio_gui` (`KMeterComponent`) | Gain Strip |
| Expression binding block | `yup_expression` (compile once, `noexcept` non-allocating evaluate) | binding wrapper |
| User-programmable DSP | `yup_dsp_jit` (YDSP) | `YdspEffectNode`, block templates |
| Node-graph canvas | `yup_audio_gui` graph components (starting point) | shared canvas, live wire values, binding blocks |
| Widgets | `yup_gui` (Slider incl. rotary, ComboBox, buttons, PopupMenu, ListBox, TreeView, TextEditor, TabBar, CodeEditor) | knob style, breakpoint editor, scopes |
| **Compressor, limiter, noise gate, chorus, phaser, ladder filter** | **not in YUP** (JUCE's `juce_dsp` has these; YUP does not) | all of them (most were going to be ported from `sousa_fx_generator` anyway) |
| Reverb | `yup_audio_basics` `Reverb` (Freeverb, from JUCE 7) as a placeholder only | Dattorro etc. |
| Pitch tracking | not in YUP or JUCE | port `tuba_freq_tracker_v2/v3` |
| Gamepads | SDL3 (already linked) | patch + `GamepadInput` |

### 2.4 Pinning and patching YUP

- `third_party/yup` is pinned to a commit hash. `evals/yup_version.txt` records it so EVAL_LOG entries can cite it.
- Local changes live as numbered patches in `patches/yup/`, applied by CMake at configure time, and fail the configure step loudly if they no longer apply.
- Initial patch set:
  1. `0001-enable-sdl-joystick.patch`: in `cmake/yup_dependencies.cmake`, `SDL_JOYSTICK ON` (and `SDL_HIDAPI` left at its default). `SDL_HAPTIC` stays off until the Haptics block is built.
- Anything that should be upstream (bugs, the joystick option as a proper CMake switch) is offered to YUP as a PR. Fewer local patches means cheaper upgrades.
- **Upgrade procedure:** bump the submodule in a branch, re-apply patches, run the full test suite + swap test + bench, log it in EVAL_LOG as its own task.

---

## 3. Gamepad input layer (SDL3)

- **Build:** apply patch 0001 (§2.4). Call `SDL_InitSubSystem (SDL_INIT_GAMEPAD)` after YUP has initialised SDL video and events. Load `gamecontrollerdb.txt` via `SDL_AddGamepadMappingsFromFile`.
- **Events:** register an `SDL_AddEventWatch` callback for `SDL_EVENT_GAMEPAD_ADDED/REMOVED`, `BUTTON_DOWN/UP`, `AXIS_MOTION`, and `SENSOR_UPDATE`. YUP's own SDL event dispatch ignores these event types, so they do not conflict with YUP. The callback copies `event.common.timestamp` (ns) and the payload into the SPSC FIFO, and never blocks.
- `ControllerState`: same fields as `PLAN.md` §3 (15 buttons, 2 sticks, 2 triggers, 8-way d-pad, gyro + accel, connection and battery). SDL3's gamepad API has first-class sensor support (`SDL_SetGamepadSensorEnabled`, `SDL_EVENT_GAMEPAD_SENSOR_UPDATE`), and better DualSense support than SDL2, including touchpad.
- **Deadzones are binding blocks, not hard-wired.** Unchanged from `PLAN.md` §3, including the scaled radial default and the `inDeadzone` Gate.
- macOS: document disabling Game Controller "Share Gestures". Also note that SDL3 on macOS may use GameController.framework and IOKit HID side by side. M0 tests both Xbox Elite 2 and DualSense over Bluetooth and USB.

---

## 4. Binding language: function blocks

### 4.1 Semantics and 4.2 block set

**Shared:** see `PLAN.md` §4.1 and §4.2. No change to port types, evaluation model, combine modes, live-edit state carry-over, Macros, or the 44 blocks.

YUP-specific implementation notes:

- **Expression block** is built on `yup_expression`: compile on the worker thread, evaluate with `ExpressionState::evaluate()` on the audio thread. Evaluation is `noexcept` and does not allocate unless the program uses strings. The binding compiler rejects string-typed expressions. M4 verifies "no allocation" under RealtimeSanitizer. Fallback: the small custom bytecode described in `PLAN.md`.
- **Breakpoint and Curve blocks** can reuse `yup_dsp` `BreakpointCurve` / `CurveEnvelope` for the maths, so the in-node editor and the audio-thread evaluator share one implementation.
- **Engine Input onset** comes from `yup::OnsetDetector` with a low-latency configuration tuned on `tuba_recs/` (M4 task: pick ODF and peak-picker settings by measuring detection latency and false positives against hand-labeled onsets).

### 4.3 Binding editor UX

Same as `PLAN.md` §4.3. YUP notes:

- Live wire values, block scopes, and "tiny animated previews" in the palette are cheap on YUP's GPU renderer. Target 60 fps with every wire animating.
- The `yup_gui` `CodeEditor` component is available for the Expression block's inline editor.

---

## 5. Hot-swapping effects without clicks

### 5.1–5.3

**Shared:** requirements, mechanism, policy table, and swap-test metrics are exactly `PLAN.md` §5.1–§5.3.

### 5.4 YUP-specific notes

- **YUP's `AudioGraphProcessor` is not the engine.** It already compiles a graph model off the audio thread, publishes an immutable plan, keeps retired plans alive until a later control-thread commit, rebuilds delay compensation on latency changes, and can run on worker threads that join an audio workgroup. That is close to what TubaRig needs, but it swaps plans **hard** at a block boundary. TubaRig needs dual-instance overlap (crossfade and ring-out) per slot and crossfaded rewiring. Building that on top of `AudioGraphProcessor` would mean fighting its internals and tracking its API changes. TubaRig's own `RenderPlan` is also the heart of the benchmark, so it should be written, not borrowed.
- **Read it before writing ours.** M1's first task is to read `yup_AudioGraphProcessor.cpp`, `yup_AudioGraphModel.cpp`, and `yup_AudioGraphAllocationStats.h` and record which ideas are reused (plan retirement, allocation stats, workgroup joining).
- **Fallback:** if our own engine stalls, a "Slot node" design over `AudioGraphProcessor` (each slot is one processor that internally holds outgoing and incoming instances and runs the tail policy) covers variant swaps, insert, delete, and bypass. Only full rewiring crossfades would be lost.
- **YDSP kernels:** YDSP's own hot reload resets state with no crossfade. Inside TubaRig that does not matter: a recompiled YDSP block is just a new `EffectNode` instance going through the normal `SwapManager` path, so it gets a crossfade or ring-out like any other block.
- **Multi-core:** v1 runs the plan on the audio thread only, as in `PLAN.md`. If the CPU budget gets tight, borrow YUP's audio-workgroup joining for parallel branches. This is a later optimisation, not a v1 requirement.

---

## 6. Effect blocks

### 6.1 Concepts

Same as `PLAN.md` §6.1 (family + variant, common macro parameters with role tags, per-block trims, mix, crossfaded bypass, mini meters, porting prioritized by `ratings.json`). The porting paths are now three:

- **(a) Hand-written C++.** The default for shipped Tier 1 blocks. AI translates codebox~ to C++. This is still the main benchmark.
- **(b) RNBO C++ export as a reference oracle** for null tests. Never shipped. Same licensing note as `PLAN.md`.
- **(c) YDSP.** Translate codebox~ to YDSP. YDSP is per-sample, has `state` history variables, `@` / `mem` / `'` delays, `smooth()`, and typed parameter endpoints, so it is semantically close to codebox~ and gen~. A YDSP block compiles to native code in milliseconds and can be hot-reloaded while audio runs.
  - **Use it for:** fast A/B auditioning of many generator variants before choosing which to hand-port; the "experimental" palette; and a later **User Code block** that lets advanced users write their own effects inside TubaRig (the "grow into it" path, beyond bindings).
  - **Limits to respect** (from `yup-dsp-language.md` §8): mono streams only, so stereo blocks are two kernels or a mid/side pair; feedback must stay inside a single processor (graph-level `~` is rejected); transcendentals call libm and are not cycle-bounded; parameter automation is stepped unless `smooth()` is used.
  - **Gate:** a YDSP block must pass the same unit, RT-safety, golden, and swap tests as a C++ block. Record the YDSP vs C++ CPU cost for every block ported both ways. This is useful data on its own.
  - **Benchmark angle:** for a few blocks, do both (a) and (c) and compare wall-clock, interventions, and null-test residual. This shows whether AI does better writing a small DSL with a strict realtime contract or plain C++.

### 6.2 The block set

**Shared:** see `PLAN.md` §6.2 for the 40 families and their tiers.

YUP starting points per Tier 1 family (what exists versus what we write):

| Family | YUP gives us | We write |
| --- | --- | --- |
| Input, Output, Gain, Mixer, Splitter, Crossfade | buffers, `FloatVectorOperations`, `SmoothedValue`-style helpers | all blocks |
| Crossover | `LinkwitzRileyFilter` (2/3-band) | block, phase checks |
| Compressor (3 variants), Limiter, Noise Gate | clippers (`SoftClipper`, `HardClipper`, `BlunterClipper`) for the clipper variant; `LevelProcessor` | detectors, gain computers, lookahead limiter, gate |
| Parametric EQ | RBJ/Zoelzer biquads, `FilterDesigner`, `BiquadCascade` | block, response drawing |
| Filter | `StateVariableFilter`, `VAStateVariableFilter` | ladder, OTA, dual-SVF variants |
| DJ Filter Sweep, Wobble | SVF, `LFO` | macro blocks |
| Overdrive | `AaIirAntialiaser`, oversamplers | variants from generator |
| Pitch Shifter, Octaver | Bungee time-stretch (reference only, latency too high) | low-latency granular shifter, tracked sub |
| Chorus, Tremolo | `LFO`, `FractionallyAddressedDelay` | BBD and ensemble variants |
| Delay | `FractionallyAddressedDelay` | synced delay with feedback-loop filters and limiter |
| Reverb | Freeverb in `yup_audio_basics` (placeholder for M2 tail tests) | Dattorro and the rest |
| Stutter | `CircularBuffer` | block |

---

## 7. Rig editor UX

Same as `PLAN.md` §7 (graph view, node faces, inspector, parameter panel mode, undo/redo, sub-rigs, beginner linear view). YUP notes:

- Start from `yup/examples/audiograph/` and `yup_audio_gui`'s `AudioGraphComponent` / `AudioGraphNodeView`. Copy them into `app/canvas/` and evolve them into the shared canvas for both graphs. Do not modify them inside `third_party/yup`.
- Rendering is GPU-backed (Rive on Metal). The `PLAN.md` M3 gate of ≥ 30 fps with 40 nodes becomes **≥ 60 fps with 40 nodes and all meters and wire values animating**.
- YUP's `ApplicationTheme` supplies fonts and colors. TubaRig ships one theme, with a high-contrast option for stage use.

---

## 8. Metering and gain-stage view

Same goals and color zones as `PLAN.md` §8. YUP notes:

- Per-node peak and RMS use TubaRig's own lock-free slots, as in `PLAN.md`.
- The main-output **K-system and LUFS-S readout**, which `PLAN.md` deferred, is cheap here because `yup_dsp` has `KMeterState` and `LoudnessFilter`, and `yup_audio_gui` has `KMeterComponent`. Move it into M3.
- `SpectrumAnalyzerState` gives the EQ inspector a live spectrum behind the response curve at low cost.

---

## 9. Presets

**Shared:** preset kinds, extensions, target resolution, scene ramps, auto-save, and factory content are as in `PLAN.md` §9.

YUP notes: Rig and Binding models are `DataTree`s with a `DataTreeSchema` per kind. Files are written with `createJson()` and an outer `{ "schemaVersion": N, ... }` wrapper. Migrations operate on the JSON before it becomes a `DataTree`.

---

## 10. Testing strategy

Same layers as `PLAN.md` §10, with these changes:

| Layer | Change |
| --- | --- |
| Unit | **GoogleTest** instead of Catch2, matching YUP. YUP's own `tests/yup_dsp/` show the conventions. |
| Real-time safety | RealtimeSanitizer (`-fsanitize=realtime`, clang ≥ 20) on the engine and CLI. Also run YDSP's own realtime-safety execution report on every YDSP kernel. |
| Golden render, swap clicks, bindings, performance, plots, human | unchanged |
| Null test vs reference | unchanged, plus YDSP-vs-C++ null tests for blocks ported both ways |
| Framework upgrade | new: full suite + swap test + bench before any YUP submodule bump (§2.4) |

---

## 11. Tracking how good AI is at this

**Shared:** `PLAN.md` §11 (EVAL_LOG entries, `results.json`, frozen task prompts, intervention taxonomy, headline metrics).

### 11.1 YUP-specific additions

- Every EVAL_LOG entry records the YUP commit hash from `evals/yup_version.txt`.
- **New intervention category: *framework API hallucination*.** The agent used a JUCE API that does not exist or differs in YUP (for example `Colour` vs `Color`, `toFloat()` vs `.to<float>()`, JUCE's `Graphics` calls, `juce_dsp` classes that YUP lacks). Count it separately from "bug the agent couldn't find." This is the main extra signal YUP gives.
- **Optional A/B benchmark.** If time allows, run M0 and M1 on both frameworks from the same frozen prompts (one branch each) and compare wall-clock, interventions, and hallucination counts. That separates "AI is good at audio software" from "AI is good at JUCE specifically."
- **Optional in-app MCP server.** `yup_ai` contains an MCP server with HTTP and stdio transports. A debug-only MCP endpoint in TubaRig (list nodes, read meters, load a preset, inject a gamepad timeline, grab a screenshot) would let an agent drive and inspect the running app during M3/M5 instead of relying only on the CLI. It is off in release builds. Treat it as an experiment and log whether it reduced interventions.

---

## 12. Milestones

Each milestone ends with all gates green, an EVAL_LOG entry, and a short demo note, as in `PLAN.md` §12. Changes from `PLAN.md` are in **bold**.

**M0: Scaffold, YUP spikes & gamepad** (small–medium)
- CMake project with **YUP as a pinned submodule and the patch mechanism (§2.4)**. Targets: `TubaRig` (`yup_standalone_app`), `tubarig-render` (console, no `yup_gui`), `tubarig-tests` (GoogleTest). `cmake -G Xcode` builds and runs. **A `justfile` wraps configure, build, test.**
- Audio pass-through, using **`AudioDeviceManagerPanel`** for interface choice. **Measure round-trip latency at 64 samples on CoreAudio.**
- **SDL3 gamepad spike:** patch 0001, `SDL_INIT_GAMEPAD`, event watch, ns timestamps through the FIFO. Measure main-thread event rate while idle and while the UI redraws. Decide main-thread watch vs dedicated poll thread (§2).
- Gamepad visualizer with both sticks, triggers, buttons, 8-way d-pad, **gyro readout**. Hot-plug works.
- Scaled radial deadzone with a live deadzone circle and a % control.
- **YDSP spike:** compile and run one small `.ydsp` effect (for example a one-pole tone control) inside the app through `YdspEffectNode`, and check it under RealtimeSanitizer.
- **Notarization spike:** build a signed, notarized app with the JIT entitlement (`com.apple.security.cs.allow-jit`) and confirm YDSP still runs under the hardened runtime. If it does not, YDSP becomes dev-only and path (c) is limited to prototyping.
- **Gates:** builds clean with `-Wall`, tests run, gamepad timeline record/replay format defined, **all four spikes have written results in `evals/`**.

**M1: Engine core** (large)
- **Read `AudioGraphProcessor` first and write down what is reused (§5.4).**
- EffectNode interface, RigModel (**DataTree + schema**), RigCompiler, RenderPlan atomic publish, ReleasePool, latency compensation.
- Blocks: Input, Output, Gain, Mixer, Splitter, Parametric EQ (**on `yup_dsp` biquads**), Compressor (VCA), Limiter, Noise Gate (**written from scratch, since YUP has none**).
- Per-node meters, plus a Gain Strip prototype.
- `tubarig-render` CLI with metrics JSON and PNG plots (**PNG via YUP's image writers**).
- **Gates:** RT-safety clean, EQ responses match analytic curves (±0.1 dB), golden renders stored.

**M2: Hot-swap & tails** (medium, hard). As `PLAN.md`. The temporary reverb can be YUP's Freeverb. **Add one YDSP-backed block to the swap stress test** so recompiled kernels are proven to go through `SwapManager` cleanly.

**M3: Rig editor + presets** (large, UI-heavy). As `PLAN.md`, but the canvas starts from **`yup_audio_gui` graph components**, the fps gate is **≥ 60 fps with 40 nodes**, and the **K-meter/LUFS readout** moves in here (§8).

**M4: Binding engine (headless)** (large, the core of the benchmark). As `PLAN.md`, plus: **Expression block on `yup_expression` with an allocation check**, and **onset Engine Input tuned on `tuba_recs/`** (§4.2 notes).

**M5: Binding editor + Perform view** (large, UI-heavy). As `PLAN.md`. **Optional: debug MCP endpoint (§11.1).**

**M6: Effect library** (very large, run as many sub-tasks). As `PLAN.md`, plus: **use YDSP (path c) to audition top-rated generator variants quickly, then hand-port the winners to C++. For at least three blocks, port both ways and log the comparison (§6.1).**

**M7: Tempo & performance** (medium). As `PLAN.md`.

**M8: The SousaFX-lite benchmark** (medium, the headline eval). As `PLAN.md`. **Also report the framework-hallucination count across M0–M8.**

**M9: Young-tubist release** (medium). As `PLAN.md`. **Windows build uses YUP's WASAPI/ASIO backends. Signed and notarized macOS build includes the JIT entitlement if YDSP ships (decided in M0).**

**Suggested order with parallelism:** unchanged: M0 → M1 → (M2 ∥ M4) → (M3 ∥ M6-tier1) → M5 → M6-tier2 ∥ M7 → M8 → M9.

---

## 13. Real-time, DSP, and framework rules for every agent

Rules 1–7 of `PLAN.md` §13 apply, with these substitutions:

- Rule 1: also never call SDL from the audio thread (unchanged), and **never compile YDSP or `yup_expression` programs on the audio thread**. Compilation happens on a worker thread. Only evaluation and kernel calls run on the audio thread.
- Rule 3: use YUP's `ScopedNoDenormals` (in `yup_simd`'s `FloatVectorOperations`) in the top-level callback.

YUP-specific rules:

8. **Never assume a JUCE API exists in YUP.** Before using any YUP class, open its header or its page in `yup/docs/`. Spelling is American (`Color`, `center`), `Graphics` differs from JUCE, conversions use `.to<float>()`, fonts come from `ApplicationTheme`. YUP is based on JUCE 7, not JUCE 8/9, and `juce_dsp` was not carried over.
9. **`yup/AGENTS.md` governs the vendored tree only.** Its rules (for example "never run build commands unless directed" and "only use `just`") are for contributors to YUP. In TubaRig, agents may and should build and test, using TubaRig's own `justfile` and CMake. TubaRig's `AGENTS.md` says this explicitly.
10. **Never edit files under `third_party/yup` directly.** Changes go into `patches/yup/` (and ideally upstream). Copy YUP code you want to evolve (such as the graph components) into TubaRig's tree.
11. **Do not bump the YUP submodule as part of another task.** Upgrades are their own task (§2.4).

---

## 14. Risks and open questions

Rows from `PLAN.md` §14 still apply, except the SDL2 and license rows, which are replaced below.

| Risk / question | Mitigation / default |
| --- | --- |
| **YUP API churn.** Early-stage, APIs may change. | Pin the commit. Keep the engine on a small YUP surface (`core`, `audio_basics`, `dsp`, `data_model`, `expression`, `dsp_jit`). Upgrades are scheduled tasks with a full test run. |
| **Bus factor.** YUP is essentially one maintainer's project. | ISC license means we can fork and carry it ourselves if it stalls. Keep local patches small so a fork stays cheap. Keep `engine/` free of `yup_gui` so the UI layer is the only big dependency to replace. |
| **AI knows JUCE far better than YUP.** Agents will write JUCE-isms. | Rule 8, YUP docs in the repo, compile errors catch most of it fast, and the hallucination category in EVAL_LOG measures the cost. |
| **Missing DSP classes** (compressor, limiter, gate, chorus, phaser, ladder, JUCE-style `dsp::Oversampling`, `dsp::ProcessorChain`). | Most were going to be ported from `sousa_fx_generator` anyway. Write the dynamics in M1. YUP's oversamplers cover the rest. |
| **SDL3 joystick is off in YUP's build.** | Patch 0001 (one line). Offer an upstream CMake option. M0 verifies main-thread event rate. |
| **SDL2 cannot be used.** | Use SDL3. Its gamepad API is a superset for our needs (sensors, touchpad, better DualSense). |
| **JIT under the macOS hardened runtime and notarization.** | M0 spike. Needs `com.apple.security.cs.allow-jit`. If blocked, YDSP is dev-only and shipped blocks are C++. |
| **YDSP limits** (mono streams, no graph feedback, stepped params by default). | Two kernels or M/S for stereo. Keep feedback inside one processor. Always `smooth()` parameters. |
| **Fewer ready-made widgets and fewer community examples than JUCE.** | The UI is mostly custom canvas work in either framework. Budget extra time in M3/M5 for knob and inspector widgets. |
| **GPU renderer on unusual hardware** (old Intel Macs, VMs, remote desktop). | Test on the oldest supported Mac in M3. YUP lists OpenGL as a fallback on Windows/Linux; on macOS it is Metal only. |
| **Audio device layer maturity** (YUP's is JUCE 7-derived; JUCE 9 has had more fixes since). | Measure latency and test hot-unplug of the interface in M0 and M9. Report bugs upstream. |
| **License.** | YUP is ISC: TubaRig can be **any** license, including permissive (MIT/ISC) or closed, with no commercial framework fee. Still decide before M9. GPLv3 remains an option for the educational goal but is no longer forced. Check third-party pieces we link (SDL3 zlib, Rive MIT, Bungee MPL-2.0 if used, AsmJit zlib). |

---

## 15. YUP vs JUCE: pros and cons

Compared against the JUCE checkout in `./JUCE` (JUCE **9.0.6**; note that `PLAN.md` says "JUCE 8") and YUP at commit `266b0bf` (2026-11-16).

### 15.1 Pros of YUP

| # | Pro | Why it matters for TubaRig |
| --- | --- | --- |
| 1 | **ISC license.** No AGPLv3 obligation and no commercial license fee. | JUCE 9 is AGPLv3 or paid (not GPL, as `PLAN.md` §14 assumes). With YUP, TubaRig can be MIT, GPL, or closed, and schools, forks, and hardware makers can reuse it freely. This fits the "open, approachable stepping stone" goal best. |
| 2 | **GPU-native UI (Rive on Metal/D3D/GL/WebGPU).** | The two canvases need many animated wires, live values, meters, and scopes. This is exactly where JUCE's CPU renderer on macOS is weakest. Higher fps targets come cheap. |
| 3 | **SDL3 is already linked.** | One fewer dependency. SDL3's gamepad API has sensors, touchpad, and better DualSense support than the SDL2 that `PLAN.md` picked. Events carry ns timestamps. |
| 4 | **YDSP: a realtime JIT DSP language** with Faust-style composition, Cmajor-style processors, hot reload, a realtime-safety report, and a WASM backend. | Adds a fast porting and audition path for the ~280 codebox~ algorithms, and a future "write your own effect" block for advanced users. JUCE has nothing equivalent built in. |
| 5 | **Compile-and-publish audio graph already exists** (`AudioGraphProcessor`: immutable plans, delay compensation, worker threads, audio workgroups, allocation stats). | A tested reference for the hardest part of M1, and a fallback engine (§5.4). JUCE's `AudioProcessorGraph` is older in design. |
| 6 | **Working node-graph editor** (`yup_audio_gui` graph components, `examples/audiograph`). | Head start on M3's shared canvas. |
| 7 | **Useful DSP that JUCE lacks:** Linkwitz-Riley designers, VA SVF, onset detection (SuperFlux/ComplexFlux), K-meter and loudness, partitioned convolution, Bungee time-stretch, antialiased nonlinearities, SIMD module. | Onset detection feeds the binding Engine Inputs directly. K-meter/LUFS moves from "later" to M3. |
| 8 | **`yup_expression`**: a compiled, typed, non-allocating expression language. | The binding Expression block is mostly done instead of a custom bytecode. |
| 9 | **`DataTree` with schemas and undo.** | Schema validation for presets and models, beyond what `ValueTree` gives. |
| 10 | **Easier path to web, mobile, and Linux later.** Wasm with AudioWorklet, iOS, Android, ALSA/JACK are in YUP's CI. | A browser demo or iPad version of TubaRig becomes realistic later, even though it is out of scope now. |
| 11 | **Agent-friendly repo:** `AGENTS.md`, docs in-tree, CMake-only (no Projucer), GoogleTest, `just` recipes. | Lowers setup friction for the AI benchmark. |
| 12 | **In-tree MCP server (`yup_ai`).** | Optional route for agents to inspect and drive the running app (§11.1). |
| 13 | **Small, reachable upstream.** | Bugs we hit can be fixed upstream quickly, and our feedback can shape the framework. |

### 15.2 Cons of YUP

| # | Con | Impact and mitigation |
| --- | --- | --- |
| 1 | **Early-stage and fast-moving.** The README warns that APIs may change. | Pin, patch, and schedule upgrades (§2.4). Expect some breakage per upgrade. |
| 2 | **Bus factor of about one.** Copyright and most work belong to one maintainer. | ISC makes forking legal and practical. Keep YUP usage narrow in `engine/`. JUCE has a funded company, a large team, and decades of history. |
| 3 | **AI has seen far less YUP code than JUCE code.** Agents will write JUCE APIs that do not exist in YUP. | More interventions, especially early. Measured by the new hallucination category. It also muddies the core benchmark: a weaker result may reflect the framework, not audio-software skill. The optional A/B (§11.1) separates the two. |
| 4 | **No `juce_dsp` equivalent for dynamics and modulation.** No compressor, limiter, gate, chorus, phaser, ladder filter, `ProcessorChain`, or `dsp::Oversampling` API. | More M1 work (dynamics from scratch). Small overall impact, since most effects were going to be ported from the generator anyway. |
| 5 | **Smaller community.** Few forum answers, tutorials, or third-party modules. Stack Overflow and the JUCE forum do not apply directly. | Agents and humans rely on reading YUP source and docs. Budget more time for UI-heavy milestones. |
| 6 | **Based on JUCE 7.** Fixes and features JUCE added in 8 and 9 (audio device fixes, newer plugin wrappers, WebView UIs, etc.) are not necessarily in YUP. | Test device handling carefully (M0, M9). Report upstream. |
| 7 | **SDL3 joystick must be patched on.** | One-line patch plus a main-thread event-rate check. Low risk, but a local patch to carry. |
| 8 | **Locked to SDL3** (SDL2 cannot be linked alongside). | Fine in practice, since SDL3 is the better choice now. It does remove the option. |
| 9 | **JIT needs a hardened-runtime entitlement** to ship YDSP in a notarized macOS app. | M0 spike. If blocked, YDSP is dev-only. |
| 10 | **Heavier build.** YUP pulls in many third-party libraries (Rive, HarfBuzz, SDL3, AsmJit, image codecs, and optionally 3D, shading, Python). Needs CMake ≥ 3.31 and C++20. | Longer first configure and build. Only link the modules we use. Use a build cache in CI. |
| 11 | **GPU-only rendering on macOS.** | Old or virtualized Macs may struggle. Test early on the oldest target machine. |
| 12 | **Plugin formats are less battle-tested** than JUCE's (AAX and Linux plugin formats still under construction). | Low impact: the standalone app is primary and the plugin build is optional. |
| 13 | **Fewer stock widgets and look-and-feel options** than JUCE. | Low impact: TubaRig's UI is mostly custom canvases in either framework. |
| 14 | **No portable AIFF reader** (JUCE has one; YUP reads AIFF only through CoreAudio on Apple platforms). | `tuba_recs/` is AIFF. Convert to WAV once in M0 for cross-platform tests. |

### 15.3 Bottom line

- **Choose YUP** if licensing freedom, a fast GPU canvas, SDL3/gyro support, and YDSP's quick-audition path matter more than stability. All of these serve the "open stepping stone for young tubists" goal. The engine is mostly TubaRig's own code in either framework, so YUP's churn mostly hits the UI and app shell, and pinning contains it.
- **Choose JUCE** if the priority is the cleanest possible measurement of "AI building audio software." JUCE's familiarity to models removes a confounding variable, and its stability and community reduce non-audio interventions. The price is AGPLv3 (or a paid license) and a slower UI renderer on macOS.
- **Hedge:** keep `engine/` and `cli/` framework-light (YUP's `core` / `audio_basics` / `dsp` are JUCE 7 derivatives, so they port easily either way). Run M0 on both frameworks from the same frozen prompt and decide with the M0 EVAL_LOG data in hand.
