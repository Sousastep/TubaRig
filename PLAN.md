# TubaRig: Plan

**Status:** plan only. No code has been written yet.
**Date:** 2026-11-27 (merged from the JUCE, iPlug and YUP drafts in `archive/`; decisions in `INTERVIEW_DECISIONS.md`)
**Working name:** `TubaRig`
**License:** GNU GPL v2 or later (`GPL-2.0-or-later`), chosen so Ableton Link can be built in

**Goal.** Build an open, approachable multieffects rig for electronic tuba and other low brass. A young tubist should be able to plug in a mic and a gamepad and get from "dry tuba" to "livetronica/dubstep tuba" in an afternoon. Then they should be able to grow into controllerism by editing effect chains and gamepad bindings visually, the way ControllerMate + Ableton once did for the author.

**How to use this plan.** This file is the core: what to build first and the rules for building it. `PLAN_APPENDIX.md` holds the full catalogs (44 binding blocks, 40 effect families), detailed mechanisms and later milestones. Read an appendix section only when a task needs it; each section below says which one.

**Out of scope for now:** visuals/VFX, MIDI controllers (design for them, don't build them), mobile, hosting third-party plugins, YDSP (§A10).

---

## 1. Decisions

1. **YUP + CMake, pinned.** [YUP](https://github.com/kunitoki/yup) is a git submodule at `third_party/yup`, pinned to the **latest `main` commit on the day work starts** (you start once you judge YUP ready). Record the hash in `third_party/yup_version.txt`. Local changes are numbered patches in `patches/yup/`, applied at configure time; configure fails loudly if one no longer applies. Needs C++20, CMake ≥ 3.31, Xcode ≥ 15.2. App target via `yup_standalone_app(...)`. macOS first; Windows later from the same CMake.
2. **Gamepads through SDL3**, which YUP already links. YUP builds SDL with `SDL_JOYSTICK OFF`, so patch `0001-enable-sdl-joystick.patch` turns it on. Use the `SDL_Gamepad` API. SDL2 is impossible (symbol clashes with SDL3). **Day-one hardware: Xbox family (Elite 2 etc.).**
3. **Two canvases, one Pure Data look.** A Rig editor (effects) and a Binding editor (gamepad → parameters), sharing one canvas framework drawn in a minimal Pd style (§5).
4. **Real-time safety by compile-and-swap.** Editors change models on the UI thread. A compiler builds an immutable plan on a worker thread and publishes it atomically. The audio thread only runs plans.
5. **Hot-swaps never click.** Each block has a *tail policy*: crossfade, ring-out (reverb and delay tails fade naturally) or instant.
6. **Bindings run on the audio thread, once per audio block.** Gamepad events reach it through a lock-free SPSC queue.
7. **Presets are JSON with a schema version.** Models are `yup::DataTree`s with schemas and undo.
8. **Lean testing.** Real-time safety, a swap/click test and a few unit tests. Your ears do the rest.

## 2. First goal: the playable mini-rig

The first thing worth celebrating. A tubist can:

- pick an audio interface and hear their mic pass through with low latency;
- build a chain from **Gain, Parametric EQ, Overdrive, Delay, Reverb** in the Rig editor, while playing, with no clicks, and hear delay/reverb tails ring out when those blocks are removed or swapped;
- connect an **Xbox controller** and, in the Binding editor, wire sticks, triggers and buttons to effect parameters through deadzones, scaling, curves and smoothing;
- see the gain structure at a glance (meters per block, plus a Gain Strip);
- save and load Rig, Binding and Performance presets, and start from a few factory presets.

Built in five steps (§8). Each ends in something you can play.

## 3. Architecture

```
Main (UI) thread
  YUP event loop (SDL3 pump)
    ├─ YUP components: Rig editor, Binding editor, Perform view
    └─ SDL_AddEventWatch(SDL_EVENT_GAMEPAD_*) ──► GamepadInput ──► SPSC FIFO ─┐
  RigModel (DataTree) ──► RigCompiler ──► RenderPlan*      (worker thread,    │
  BindingModel        ──► BindingCompiler ──► BindingProgram*  atomic publish)│
  ReleasePool: frees retired plans/nodes on the main thread                   │
  Meters/monitors read from lock-free slots at 30–60 Hz                       │
                                                                              │
Audio thread, each block                                                      │
  1. drain gamepad FIFO → ControllerState  ◄──────────────────────────────────┘
  2. run BindingProgram → parameter writes, graph actions (bypass, swap, preset)
  3. run RenderPlan: nodes in topological order, per-sample param smoothing
  4. SwapManager: crossfades and tail retirement
  5. write meters to lock-free slots
```

- No separate gamepad thread: SDL3 events carry nanosecond timestamps, so tap/hold timing doesn't depend on when the main thread handles them. Step 1 checks that the main-thread pump delivers stick updates at ≥ 250 Hz while the UI is idle and while it redraws. Fallback: a dedicated thread polling `SDL_UpdateGamepads()`.
- Core interface (sketch):

```cpp
struct ParamSpec { ParamId id; yup::String name; float min, max, def; Taper taper;
                   yup::String unit; SmoothMode smooth; float smoothMs; RoleTag role; };

class EffectNode {                     // one per block instance
public:
  virtual BlockInfo info() const = 0;                  // type, variant, ports, params, tailPolicy
  virtual void prepare (double sr, int maxBlock) = 0;  // worker/main thread only
  virtual void process (AudioPorts&, ControlPorts&, int n) noexcept = 0; // audio thread
  virtual void reset() noexcept = 0;
  virtual float tailEstimateSeconds() const { return 0; }
  virtual ~EffectNode() = default;
};
```

- `EffectNode` does **not** derive from `yup::AudioProcessor`, to stay insulated from YUP API churn. YUP's `AudioGraphProcessor` swaps plans hard with no crossfade, so it is a reference to read (plan retirement, allocation stats), not the engine.
- Audio ports are mono or stereo; the engine up/down-mixes at wire level. Each node reports latency; the compiler adds delay compensation on parallel paths.

### 3.1 Project layout

```
TubaRig/
  CMakeLists.txt        # add_subdirectory(third_party/yup); targets: app, cli, tests
  justfile              # configure, build, test, render
  AGENTS.md             # agent rules (§9); points at PLAN.md
  YUP_UPSTREAM.md       # YUP bugs, feature requests, patches to send upstream (§9.1)
  LICENSE               # GPL-2.0-or-later
  third_party/yup/      # submodule, pinned
  third_party/yup_version.txt  # pinned hash
  patches/yup/          # numbered .patch files
  engine/               # yup_core, yup_audio_basics, yup_dsp, yup_data_model. No yup_gui.
    graph/              # RigModel, RigCompiler, RenderPlan, SwapManager
    blocks/<Family>/    # effect blocks, one .h/.cpp per block + variants
    bindings/           # BindingModel, BindingCompiler, BindingProgram, blocks/
    io/                 # SDL3 gamepad, ControllerState
    presets/            # schemas, load/save, migrations
    meters/
  app/                  # yup_standalone_app: canvas, editors, Perform view
  cli/                  # tubarig-render: offline render, used by the swap test
  tests/                # GoogleTest
  presets/factory/
```

## 4. Mini-rig content

### 4.1 Effect blocks

Every block has input/output trims, a crossfaded bypass and mini in/out meters. Blocks are *family + variant*; variants of a family share a common parameter set (by role tag) so swapping keeps values and bindings. Full family catalog: §A5.

| Block | Variants (mini-rig) | Tail policy | Notes |
| --- | --- | --- | --- |
| Input / Output | — | instant | trim, DC block, HPF; clip-latching input meter |
| Gain | — | instant | |
| Parametric EQ | — | crossfade | low shelf, 3 bells, high shelf, HP/LP 12/24 dB; built on `yup_dsp` biquads |
| Overdrive | Simper overdrive, Tape | crossfade | pre-emphasis and post mid-trim as in SousaFX; oversampled (`yup_dsp` oversamplers) |
| Delay | Digital | ringOut | time in ms (tempo sync later); HP, LP and limiter inside the feedback loop; freeze |
| Reverb | Freeverb (placeholder from `yup_audio_basics`), Dattorro plate | ringOut | two variants so variant-swap is exercised early |

Port DSP from `/Volumes/jbaylies/Documents/sousa_fx_generator/` (§A1: a network share; if it isn't mounted, ask the human to mount it) where a good variant exists (prefer `ratings.json` ≥ 4). Read `sousa_fx_generator/AGENTS.md` §3 before porting codebox~ to C++.

### 4.2 Binding blocks (mini-rig subset)

Port types: `Value` (float), `Gate` (bool), `Trigger` (one tick), `Index` (int), `Vec2` (stick). Dataflow evaluated once per audio block in topological order; stateful blocks keep state across ticks and across recompiles when their ID and type are unchanged. Full semantics and the 44-block catalog: §A3, §A4.

| Family | Mini-rig blocks |
| --- | --- |
| Sources | Button, Trigger (analog), Stick, D-pad (8-way) |
| Stick geometry | Deadzone (scaled radial default, with `inDeadzone` Gate), Split Axes |
| Gestures | Toggle, Long Press |
| Logic | Logic (AND/OR/NOT), Select |
| Shaping | Scale, Curve/Taper |
| Time | Smooth (separate up/down times) |
| State | Menu |
| Sinks | Parameter Target (absolute/relative, combine mode), Graph Action (bypass, swap variant, load preset) |

Scaled radial deadzone: `m = |v|; out = m < dz ? 0 : (v/m) * clamp((m - dz)/(1 - dz), 0, 1)`.

### 4.3 Presets

`*.tubarig.json` (Rig), `*.tubabind.json` (Bindings), `*.tubaperf.json` (Rig + Bindings + notes). Every file has `schemaVersion`. Bindings find targets by `nodeId.paramId`, falling back to role tag + node type; missing targets show as red Target boxes. Preset loads go through the hot-swap path. Auto-save on quit and preset change. Factory content for the mini-rig: "Clean Tuba", "Dub Delay Solo", "Grit + Plate". Details: §A7.

## 5. Editors: the Pure Data look

Visual style only. Interaction stays mouse-and-palette (no type-to-create boxes, no edit/run mode toggle, no libpd).

- **Boxes:** plain rectangles, 1-px border, monospace label (`name` + variant), white canvas, black ink. Very little chrome.
- **Flow is top to bottom, as in Pd:** inlets on the top edge, outlets on the bottom edge. Mic input pinned at the top, outputs at the bottom.
- **Cords:** straight lines. **Thick for audio, thin for control.** In the Binding editor, control types differ only subtly (e.g. `Trigger` dotted, `Vec2` double line).
- **Live values** appear in small Pd-style number boxes and toggles on the canvas, not as animated wire fills. Meters are thin bars beside the box.
- **Editing:** drag from a palette to add; drag a box onto a cord to insert it; delete closes the gap with a crossfade; variant dropdown on the box triggers a hot-swap; inspector panel for all parameters; undo/redo, multi-select, copy/paste.
- **Shared canvas framework** for both editors. Start from YUP's `yup_audio_gui` graph components and `examples/audiograph/`, copied into `app/canvas/` and restyled. Never edit them inside `third_party/yup`.
- **"Learn":** press a gamepad control to drop its Source box; click a parameter in the Rig editor to drop its Target box.
- **Power button** in the toolbar toggles the audio engine. **Off:** the audio callback outputs silence and runs nothing; meters freeze; edits, undo/redo and preset loads apply straight to the models with no compiling, swapping or crossfades, so heavy editing is fast and costs no DSP. **On:** compile the current models once and fade the output in over ~50 ms (no click). Power state is not saved in presets; the app starts with power on.
- **Perform view:** Gain Strip (one meter per block in signal order, colored zones, ±dB deltas between stages), controller visualizer with deadzone circles, and an Active Bindings list. Metering details: §A6.

## 6. Hot-swapping

Edits (add, delete, rewire, variant swap, preset load) happen while audio runs.

1. **Prepare off-thread:** instantiate and `prepare()` new nodes, preallocate buffers, copy shared parameter values from the outgoing variant.
2. **Publish** a plan containing old and new nodes with a swap envelope per affected slot.
3. **Run the outgoing block's tail policy:** `crossfade` (equal-power, 30 ms default), `ringOut` (old node's input fades out over 20 ms, its output keeps sounding until RMS < −80 dBFS for 100 ms or a 12 s cap), or `instant`.
4. **Retire** old nodes to the ReleasePool.

Rewiring crossfades the affected subgraph; bypass uses the same crossfade. Full mechanism and CPU guard: §A2.

## 7. Testing (lean safety net)

| Check | How |
| --- | --- |
| Real-time safety | RealtimeSanitizer (`-fsanitize=realtime`, clang ≥ 20) on the engine and CLI: no allocation or locks during process, swaps or preset loads |
| Swap/click test | `tubarig-render --swap-test`: scripted swaps every 750 ms over tuba recordings and sine sweeps. Gates: high-passed click peak ≤ no-swap baseline + 3 dB; no NaN/Inf; no overruns at 64 samples; tails still present after ring-out |
| Unit tests (GoogleTest) | deadzone maths, EQ response vs analytic curve (±0.1 dB), a few binding blocks (Toggle, Long Press, Smooth, Scale), preset save/load round trip |
| By ear | you play-test at the end of each step |

`tuba_recs/*.aif` are converted to WAV once in step 1 (YUP reads AIFF only through CoreAudio).

## 8. Steps to the mini-rig

Each step ends with its gates green and a short demo note (what to try, what you should hear).

**Step 1: Scaffold, audio and gamepad**
- CMake project, pinned YUP submodule, patch mechanism with patch 0001, `justfile`. Start `YUP_UPSTREAM.md` with its first entry: ask for an `SDL_JOYSTICK` CMake option (upstream: yes). Targets: `TubaRig`, `tubarig-render`, `tubarig-tests`. `cmake -G Xcode` builds and runs.
- Audio pass-through with YUP's `AudioDeviceManagerPanel`. Measure round-trip latency at 64 samples.
- SDL3 gamepad: `SDL_INIT_GAMEPAD`, event watch, timestamps through the FIFO, hot-plug. Measure event rate (idle and redrawing); choose main-thread watch or poll thread.
- Gamepad visualizer (sticks, triggers, buttons, 8-way d-pad) with a live scaled-radial deadzone circle.
- **Gates:** builds clean with `-Wall`; tests run; Xbox controller works over USB and Bluetooth; round-trip latency < 6 ms at 64 samples.

**Step 2: Engine and the five effects**
- `EffectNode`, RigModel (DataTree + schema), RigCompiler, RenderPlan atomic publish, ReleasePool, latency compensation.
- Blocks from §4.1. Per-block meters. `tubarig-render` CLI (render a Rig JSON over a WAV).
- A hard-coded or JSON-loaded chain is playable live.
- **Gates:** RT-safety clean; EQ unit tests pass.

**Step 3: Hot-swap**
- SwapManager with all three tail policies, variant swap, rewiring crossfade, crossfaded bypass.
- **Gates:** swap/click test passes at 32, 64 and 128 samples; reverb and delay tails audibly ring out.

**Step 4: Rig editor and Rig presets**
- Shared canvas framework in the Pd look (§5); Rig editor, inspector, undo/redo; Gain Strip; power button.
- Rig presets with schema version and auto-save.
- **Gates:** editing during playback passes the swap test; power off → 50 edits → power on produces no click and the expected chain; save/load round trip is identical; canvas stays smooth (≥ 60 fps) with 20 boxes and meters running.

**Step 5: Bindings**
- BindingModel, BindingCompiler, BindingProgram, state carry-over on recompile, combine modes; blocks from §4.2.
- Binding editor on the shared canvas, with Learn; Perform view; Binding and Performance presets; factory presets.
- **Gates:** binding unit tests pass; RT-safety clean with bindings running; you can build "left stick Y → delay feedback, with deadzone, curve and smoothing" in under 2 minutes.

**After the mini-rig** (details in §A8): more binding blocks (multi-tap, chords, layers, latches, macros), the effect library from `sousa_fx_generator` (wobble, filter, octaver, pitch, dynamics, chorus…), tempo and sync (including Ableton Link), looper, a SousaFX-lite factory Performance, and a young-tubist release (onboarding, docs for a 14-year-old, signed macOS build, Windows).

## 9. Rules for every agent

Copy these into `AGENTS.md`.

1. **Never on the audio thread:** `new`/`malloc`, container growth, `yup::String`/`std::string`, locks, file I/O, logging (use a lock-free ring), ObjC/Cocoa or SDL calls, or compiling anything (`yup_expression` included).
2. Smooth every parameter (linear for gains, one-pole multiplicative for frequencies). Smooth or crossfade delay-time changes.
3. Use `ScopedNoDenormals` in the top-level callback; add DC offset or flush in feedback paths.
4. Oversample nonlinear blocks (2–4×) or use ADAA.
5. Every block survives `prepare()` at 44.1, 48 and 96 kHz and block sizes 1–2048, including odd sizes.
6. Tuba content is mostly 30 Hz–2 kHz with transients to ~8 kHz. Watch sub-bass phase on parallel paths.
7. **Never assume a JUCE API exists in YUP.** Open the header or `third_party/yup/docs/` first. YUP is JUCE 7-based with American spelling (`Color`), `.to<float>()` conversions, a different `Graphics`, fonts from `ApplicationTheme`, and no `juce_dsp` (no compressor, limiter, gate, chorus, phaser or ladder classes).
8. `yup/AGENTS.md` governs only the vendored tree. In TubaRig, agents build and test with TubaRig's `justfile`/CMake.
9. Never edit `third_party/yup` directly. Use `patches/yup/`. Copy YUP code you want to evolve into TubaRig's tree.
10. Never bump the YUP submodule as part of another task. Upgrades are their own task: bump in a branch, re-apply patches, run all tests.
11. **Log every YUP bug, missing feature and patch in `YUP_UPSTREAM.md`** (§9.1). Don't contact the YUP developer yourself.

### 9.1 YUP_UPSTREAM.md

The human reads this file and passes items to the YUP developer on Discord. One entry per item:

```
## <short title>                      e.g. "SDL joystick subsystem is disabled"
- Kind: bug | feature request | patch
- Status: new | sent | fixed upstream | wontfix
- Upstream? yes | no | unsure
- YUP commit: <hash from yup_version.txt>
- What happens / what we need: <2–4 sentences, with a minimal repro if it's a bug>
- Our workaround: <patch file, copied code, or none>
- Suggested message: <1–3 sentences ready to paste into Discord>
```

**Upstream or keep as a local patch?** The agent proposes, the human decides. Rule of thumb:
- **Upstream: yes** when other YUP users would hit it too: crashes and wrong behavior, missing build switches (e.g. "make `SDL_JOYSTICK` a CMake option, default off is fine"), missing general-purpose classes, docs that are wrong.
- **Upstream: no** when it only serves TubaRig's taste or design: styling, our own blocks, behavior YUP chose differently on purpose.
- **Unsure** otherwise; say why in one line.

When YUP fixes an item, the next submodule upgrade deletes the matching patch and marks the entry `fixed upstream`.

## 10. Top risks

| Risk | Default |
| --- | --- |
| YUP API churn and a bus factor of about one | Pin the commit; keep `engine/` free of `yup_gui`; ISC license lets us fork if needed. |
| Agents write JUCE APIs that don't exist in YUP | Rule 7; compile errors catch most of it quickly. |
| Main-thread SDL pump too slow for smooth sticks | Step 1 measures it; poll-thread fallback. |
| Pulling both editors into the first goal makes it large | Five playable steps; each can stop and ship on its own. |
| Bluetooth gamepad latency (4–12 ms) | Timestamps; recommend USB for stage use. |
| Crossfades of parallel paths can comb-filter | Fade at a common latency-compensated point; keep inline fades short. |
| License compatibility | YUP ISC, SDL3 zlib, Rive MIT, HarfBuzz MIT, AsmJit zlib: Ableton Link GPLv2+: all compatible with GPL-2.0-or-later. Recheck any new dependency for GPL compatibility (e.g. Apache-2.0 code is compatible only with GPLv3, so avoid it or move to GPLv3 later, which "or later" allows). |

More risks and the original YUP-vs-JUCE analysis: §A9 and `archive/`.
