# TubaRig: Plan

**Status:** plan only. No code has been written yet.
**Date:** 2026-11-27 (merged from the JUCE, iPlug and YUP drafts in `archive/`; decisions in `archive/INTERVIEW_DECISIONS.md`)
**Working name:** `TubaRig`
**License:** GNU GPL v2 or later (`GPL-2.0-or-later`), chosen so Ableton Link can be built in

**Goal.** Build an open, approachable multieffects rig for electronic tuba and other low brass. A young tubist should be able to plug in a mic and a gamepad and get from "dry tuba" to "livetronica/dubstep tuba" in an afternoon. Then they should be able to grow into controllerism by editing effect chains and gamepad bindings visually, the way ControllerMate + Ableton once did for the author.

**How to use this plan.** This file is the core: what to build first and the rules for building it. `PLAN_APPENDIX.md` holds the full catalogs (44 binding blocks, 40 effect families), detailed mechanisms and later milestones. Read an appendix section only when a task needs it; each section below says which one.

**Out of scope for now:** mobile, YDSP on the Raspberry Pi (on the Mac: the Script block, 2026-12-31, `PLAN_AI_CONTROL.md` §5). (Third-party AUv2 / VST3 effects and instruments: the Plugin block, 2026-12-31. MIDI and OSC: milestone 10, `PLAN_MIDI_OSC.md`. AI control: milestone 11, `PLAN_AI_CONTROL.md`. Performance capture, replay and reference mixing: milestone 12, `PLAN_CAPTURE.md`. Headless on a Raspberry Pi 5: milestone 13, planned, `PLAN_PI.md`. Visuals for an LED bell: milestone 14, planned, `PLAN_VFX.md`.)

---

## 1. Decisions

1. **YUP + CMake, pinned.** [YUP](https://github.com/kunitoki/yup) is a git submodule at `third_party/yup`, pinned to the **latest `main` commit on the day work starts** (you start once you judge YUP ready). Record the hash in `third_party/yup_version.txt`. Local changes are numbered patches in `patches/yup/`, applied at configure time and **idempotently**: for each patch, skip it if `git apply --reverse --check` succeeds (already applied), apply it if `git apply --check` succeeds, and otherwise fail configure loudly naming the patch. Needs C++20, CMake ≥ 3.31, Xcode ≥ 15.2. App target via `yup_standalone_app(...)`. macOS first; Windows later from the same CMake.
2. **Gamepads through SDL3**, which YUP already links. YUP builds SDL with `SDL_JOYSTICK OFF` by default; TubaRig sets YUP's `YUP_ENABLE_SDL_JOYSTICK` option ON (it was our patch 0001 until YUP adopted it upstream). Use the `SDL_Gamepad` API. SDL2 is impossible (symbol clashes with SDL3). **Day-one hardware: Xbox family (Elite 2 etc.).**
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
  RigModel + BindingModel (DataTree) ──► Compiler (worker thread)             │
     ──► EngineSnapshot* { RenderPlan, BindingProgram }  (one atomic publish) │
  Graph-action FIFO from audio thread ──► apply to RigModel ──► recompile     │
  ReleasePool: frees retired snapshots/nodes on the main thread               │
  Meters/monitors read from lock-free slots at 30–60 Hz                       │
                                                                              │
Audio thread, each block                                                      │
  1. drain gamepad FIFO → ControllerState  ◄──────────────────────────────────┘
  2. run BindingProgram → parameter writes; graph actions (bypass, swap,
     preset) are only *requested*, via a FIFO back to the main thread
  3. run RenderPlan: nodes in topological order, per-sample param smoothing
  4. SwapManager: crossfades and tail retirement
  5. write meters to lock-free slots
```

- **RenderPlan and BindingProgram are published together** as one `EngineSnapshot`, swapped through a single atomic pointer. Bindings name targets by stable `(nodeId, paramId)`; the compiler resolves those to parameter slots in *that snapshot's* RenderPlan. Any change to either model (an effect added, deleted or reordered, or a binding edited) re-resolves the bindings and publishes a new snapshot, so the audio thread can never run bindings against a plan they weren't resolved for, or write into a retired node. Targets that no longer resolve compile to no-ops (and show red in the editor). Retired snapshots stay alive in the ReleasePool until the audio thread has moved past them.
- **Gamepad poll thread** (decided in Step 1b): YUP's macOS main loop pumps SDL at ≤ 60 Hz, so a dedicated thread owns all SDL gamepad calls and runs `SDL_UpdateGamepads()` about every 1 ms (`SDL_HINT_AUTO_UPDATE_JOYSTICKS` off). It pushes timestamped events into two SPSC queues: one for the audio thread, one for the UI. Measured: the Xbox Elite 2 reports 125 Hz over USB and ~44 Hz over Bluetooth, and TubaRig delivers every report, idle or redrawing.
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

This repo *is* the project: the plan files stay at the root next to the code.

```
TubaRig/                # repo root: github.com/Sousastep/TubaRig (public)
  PLAN.md, PLAN_APPENDIX.md
  archive/              # superseded plans; agents skip it (rule 12)
  .gitignore            # build/, build-*/, .DS_Store, Xcode user state
  CMakeLists.txt        # add_subdirectory(third_party/yup); targets: app, cli, tests
  justfile              # §7.1 targets
  CMakePresets.json     # default (Xcode), rtsan (Ninja + Homebrew llvm)
  AGENTS.md             # agent rules (§9); points at PLAN.md
  CLAUDE.md             # loaded by Claude Code every session: @AGENTS.md, @PROGRESS.md, just targets
  PROGRESS.md           # one short entry per finished sub-step (§8), standing gotchas
  PROGRESS_HISTORY.md   # older PROGRESS entries, read on demand (not loaded)
  YUP_UPSTREAM.md       # YUP bugs, feature requests, patches to send upstream (§9.1)
  LICENSE               # GPL-2.0-or-later
  third_party/yup/      # submodule, pinned
  third_party/yup_version.txt  # pinned hash
  patches/yup/          # numbered .patch files
  engine/               # yup_core, yup_audio_basics, yup_dsp, yup_data_model. No yup_gui*.
    graph/              # RigModel, RigCompiler, RenderPlan, SwapManager
    blocks/<Family>/    # effect blocks, one .h/.cpp per block + variants
    bindings/           # BindingModel, BindingCompiler, BindingProgram, blocks/
    io/                 # SDL3 gamepad, ControllerState
    presets/            # schemas, load/save, migrations
    meters/
  app/                  # yup_standalone_app: canvas, editors, Perform view
  cli/                  # tubarig-render: offline render, used by the swap test
  tests/                # GoogleTest
    fixtures/           # 2–3 short tuba WAVs (§7)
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

Port DSP from `/Volumes/Dev/sousa_fx_generator/` (§A1: on the external NVMe; if it isn't mounted, ask the human) where a good variant exists (prefer `ratings.json` ≥ 4). Read `sousa_fx_generator/AGENTS.md` §3 before porting codebox~ to C++.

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
- **Dark mode** (the human's choice, 6b): a toolbar toggle, saved between launches, swaps the white page and black ink for a dark page and light ink. Light stays the default.
- **Flow is top to bottom, as in Pd:** inlets on the top edge, outlets on the bottom edge. Mic input pinned at the top, outputs at the bottom.
- **Cords:** straight lines. **Thick for audio, thin for control.** In the Binding editor, control types differ only subtly (e.g. `Trigger` dotted, `Vec2` double line).
- **Live values** appear in small Pd-style number boxes and toggles on the canvas, not as animated wire fills. Meters are thin bars beside the box.
- **Editing:** drag from a palette to add; drag a box onto a cord to insert it; delete closes the gap with a crossfade; variant dropdown on the box triggers a hot-swap; inspector panel for all parameters; undo/redo, multi-select, copy/paste.
- **Shared canvas framework** for both editors. Start from YUP's `yup_audio_gui` graph components and `examples/audiograph/`, copied into `app/canvas/` and restyled. Never edit them inside `third_party/yup`.
- **"Learn"** (its button, or while Option is held): press a gamepad control to drop its Source box; click a parameter in the Rig editor to drop its Target box.
- **Quick-focus keys:** Cmd+K gives the selected block a letter or digit; pressing it brings the block into view from any view. **Sidebars** collapse one by one (the strip on their canvas side).
- **Power button** in the toolbar toggles the audio engine. **Off:** the audio callback outputs silence and runs nothing; meters freeze; edits, undo/redo and preset loads apply straight to the models with no compiling, swapping or crossfades, so heavy editing is fast and costs no DSP. Turning power off also drops every in-flight swap and ring-out tail. **On:** compile the current models once into fresh, `reset()` nodes (empty delay lines and reverbs, so no stale tail bursts out) and fade the output in over ~50 ms (no click). Power state is not saved in presets; the app starts with power on.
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
| Real-time safety | `just rtsan`: RealtimeSanitizer (`-fsanitize=realtime`) on the engine, CLI and tests: no allocation or locks during process, swaps or preset loads. Apple's Xcode clang may not ship RTSan, so this uses a **separate CMake preset `rtsan`: Ninja + Homebrew `llvm` (clang ≥ 20)**, built in `build-rtsan/`. Don't try to make RTSan work inside the Xcode generator. |
| Swap/click test | `just swap-test` (`tubarig-render --swap-test`): scripted swaps every 750 ms over the tuba fixtures and sine sweeps. Gates: high-passed click peak ≤ no-swap baseline + 3 dB; no NaN/Inf; no overruns at 64 samples; tails still present after ring-out |
| Unit tests (GoogleTest, `just test`) | deadzone maths, EQ response vs analytic curve (±0.1 dB), a few binding blocks (Toggle, Long Press, Smooth, Scale), preset save/load round trip |
| By ear | you play-test at the end of each step |

**Test fixtures:** in Step 1a, pick 2–3 short clips from `sousa_fx_generator/tuba_recs/` (e.g. a sustained low note, a staccato phrase, a loud passage; ≤ 20 s each), convert them to 48 kHz WAV (YUP reads AIFF only through CoreAudio) and commit them to `tests/fixtures/`. Never copy the whole recordings folder.

### 7.1 `just` targets

Every gate is a command an agent can run itself:

| Target | Does |
| --- | --- |
| `just configure` / `just build` / `just run` | Xcode-generator build of all targets; launch the app |
| `just test` | GoogleTest suite |
| `just rtsan` | configure + build the `rtsan` preset and run the tests and a CLI render under RealtimeSanitizer |
| `just swap-test` | swap/click test at 32, 64 and 128 samples; exits non-zero on any failed gate |
| `just gamepad-rate` | prints gamepad update rate and max gap, idle and while the UI redraws (needs a controller connected and moving) |
| `just latency` | round-trip latency via an impulse through a loopback cable from output to input (needs the human to patch the cable) |

## 8. Steps to the mini-rig

Five steps, split into sub-steps. **Run each sub-step in a fresh Claude Code session** so it starts with a clean context: the session reads `CLAUDE.md` (which pulls in `AGENTS.md` and `PROGRESS.md`), then the plan sections the sub-step names. A sub-step ends when its gates pass, it has appended a short entry to `PROGRESS.md` (what was built, what to try and what you should hear, gotchas for the next session), and its work is committed.

**Model** per sub-step: **Opus** for engine, concurrency and DSP work, where mistakes are subtle; **Sonnet** for scaffolding, UI and presets once the interfaces exist. Switch with `/model`. If a Sonnet sub-step gets stuck on a real-time or YUP API problem, switch to Opus rather than looping.

**Step 1: Scaffold, audio and gamepad**
- **1a. Scaffold** (Sonnet). CMake project, pinned YUP submodule, idempotent patch mechanism with patch 0001, CMake presets (default Xcode, `rtsan`), `justfile` with the §7.1 targets (stubs where the feature doesn't exist yet). Targets: `TubaRig`, `tubarig-render`, `tubarig-tests`. Create `AGENTS.md` (§9 rules), `CLAUDE.md`, `PROGRESS.md`, `YUP_UPSTREAM.md` (first entry: ask for an `SDL_JOYSTICK` CMake option, upstream: yes), `LICENSE`. Commit the test fixtures (§7).
  Gates: `just build` clean with `-Wall`; `just test` runs; `just rtsan` builds; re-running `just configure` doesn't fail on already-applied patches.
- **1b. Audio and gamepad** (Sonnet). Pass-through with `AudioDeviceManagerPanel`. SDL3 gamepad: `SDL_INIT_GAMEPAD`, event watch, timestamps through the FIFO, hot-plug; choose main-thread watch or poll thread from `just gamepad-rate`. Gamepad visualizer (sticks, triggers, buttons, 8-way d-pad) with a live scaled-radial deadzone circle.
  Gates: `just gamepad-rate` delivers the controller's full report rate (redrawing ≥ 95% of idle, max gap ≤ 2.5 report periods; the Elite 2 reports 125 Hz USB, ~44 Hz Bluetooth); Xbox controller works over USB and Bluetooth; `just latency` < 6 ms at 64 samples **on your usual audio interface** (name it in `PROGRESS.md`). Latency is a hardware/driver sanity check: if it's over, report the number and the interface; don't try to fix it in code beyond buffer settings.

**Step 2: Engine and the five effects**
- **2a. Engine core** (Opus). `EffectNode`, RigModel (DataTree + schema), compiler, `EngineSnapshot` atomic publish (§3), ReleasePool, latency compensation. Input, Output and Gain blocks; per-block meters; `tubarig-render` CLI (render a Rig JSON over a WAV). A JSON-loaded chain plays live.
  Gates: `just test`; `just rtsan` clean.
- **2b. EQ and Overdrive** (Opus). Parametric EQ on `yup_dsp` biquads; Overdrive (Simper, Tape) ported from `sousa_fx_generator`, oversampled.
  Gates: `just test` (EQ vs analytic curve ±0.1 dB); `just rtsan` clean.
- **2c. Delay and Reverb** (Opus). Digital delay with HP, LP and limiter in the feedback loop, freeze; Freeverb placeholder and Dattorro plate.
  Gates: `just test`; `just rtsan` clean; you play the full chain by ear.

**Step 3: Hot-swap**
- **3a. Tail policies** (Opus). SwapManager with `crossfade`, `ringOut` and `instant`; variant swap; insert and delete.
  Gates: `just swap-test` passes; `just rtsan` clean; reverb and delay tails audibly ring out.
- **3b. Rewiring and bypass** (Opus). Rewiring crossfade, crossfaded bypass, CPU guard (§A2).
  Gates: `just swap-test` passes with rewires and bypass toggles added to the script; `just rtsan` clean.

**Step 4: Rig editor and Rig presets**
- **4a. Canvas and Rig editor** (Sonnet). Shared canvas framework in the Pd look (§5), copied from YUP's graph components; boxes, cords, palette, insert-on-cord, delete, variant dropdown.
  Gates: editing during playback passes `just swap-test`'s scripted equivalent; canvas ≥ 60 fps with 20 boxes and meters running.
- **4b. Inspector, undo, Gain Strip, power button** (Sonnet; Opus for the power button's engine side).
  Gates: undo/redo of every edit type; power off → 50 edits → power on gives no click and the expected chain (a unit test drives this through the engine API).
- **4c. Rig presets** (Sonnet). Schema version, migrations folder, auto-save with backups.
  Gates: `just test` includes a save/load round trip that is identical.

**Step 5: Bindings**
- **5a. Binding engine, headless** (Opus). BindingModel, compiler integration into `EngineSnapshot`, state carry-over on recompile, combine modes, graph-action FIFO; blocks from §4.2.
  Gates: `just test` (binding unit tests, plus a test that deletes a targeted node and confirms the binding becomes a no-op); `just rtsan` clean with bindings running.
- **5b. Binding editor** (Sonnet). Binding canvas on the shared framework, Learn, live number boxes.
  Gate: you can build "left stick Y → delay feedback, with deadzone, curve and smoothing" in under 2 minutes.
- **5c. Perform view and presets** (Sonnet). Perform view (Gain Strip, controller visualizer, Active Bindings), Binding and Performance presets, the three factory presets.
  Gates: `just test` round trips for both preset kinds; each factory preset loads and plays.

**After the mini-rig** (details in §A8; the effect library's plan is `PLAN_EFFECTS.md`): more binding blocks (multi-tap, chords, layers, latches, macros), the effect library from `sousa_fx_generator` (wobble, filter, octaver, pitch, dynamics, chorus…), tempo and sync (including Ableton Link), looper, a SousaFX-lite factory Performance, and a young-tubist release (onboarding, docs for a 14-year-old, signed macOS build, Windows).

## 9. Rules for every agent

Copy these into `AGENTS.md`. `CLAUDE.md` contains just:

```
@AGENTS.md
@PROGRESS.md

Plan: PLAN.md (core) and PLAN_APPENDIX.md (read sections on demand).
Build/verify: just build | just test | just rtsan | just swap-test | just run
```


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
12. **Don't read `archive/` unless the human asks.** It holds superseded plans, the original prompt and the planning-interview answers, all already folded into this plan.
13. **Verify with `just` targets** (§7.1), not ad-hoc commands, and don't call a sub-step done until its gates pass.
14. `sousa_fx_generator` is at `/Volumes/Dev/sousa_fx_generator`, on the external NVMe (§A1). If the drive isn't mounted, ask the human; never copy it to the internal disk (space there is tight).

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
| Main-thread SDL pump too slow for smooth sticks | Confirmed in Step 1b (≤ 60 Hz on macOS); gamepads run on a poll thread. |
| Pulling both editors into the first goal makes it large | Five playable steps in 12 sub-steps, one fresh session each; any step can stop and ship on its own. |
| Bluetooth gamepad latency (4–12 ms) | Timestamps; recommend USB for stage use. |
| Crossfades of parallel paths can comb-filter | Fade at a common latency-compensated point; keep inline fades short. |
| License compatibility | YUP ISC, SDL3 zlib, Rive MIT, HarfBuzz MIT, AsmJit zlib, Ableton Link GPLv2+: all compatible with GPL-2.0-or-later. Recheck any new dependency for GPL compatibility (e.g. Apache-2.0 code is compatible only with GPLv3, so avoid it or move to GPLv3 later, which "or later" allows). |

More risks and the original YUP-vs-JUCE analysis: §A9 and `archive/`.
