# Electronic Tuba Multieffects Rig: Plan for AI-Led Development (iPlug edition)

**Status:** plan only. No code has been written yet.
**Date:** 2026-11-19
**Working name:** `TubaRig` (rename whenever)
**Companion to:** `PLAN.md` (JUCE edition) and `PLAN_YUP.md` (YUP edition). This file is the same product built on **iPlug2 today, designed to move to iPlug3** once iPlug3 is released. Pros and cons versus JUCE and YUP are in §15.

**Purpose, in two parts** (unchanged from `PLAN.md`):

1. **Build** a general, open, approachable multieffects rig for electronic tuba (and other low brass). A young tubist should be able to plug in a mic and a gamepad and get from "dry tuba" to "livetronica/dubstep tuba" in an afternoon. Then they should be able to grow into controllerism by editing bindings and effect chains visually.
2. **Measure** how good AI is at building this kind of software. Each milestone is a repeatable benchmark task with logged results (§11).

**What is shared with `PLAN.md` and not repeated here.** These parts do not depend on the framework, and `PLAN.md` stays the single source of truth for them:

| Shared part | Where |
| --- | --- |
| Reference material table | `PLAN.md` header |
| Binding port types, semantics, and the **44-block catalog** | `PLAN.md` §4.1, §4.2 |
| Binding editor UX (palette, live wires, Learn, sheets) | `PLAN.md` §4.3 |
| Hot-swap requirements, mechanism, policy table, swap-test metrics | `PLAN.md` §5 |
| Effect block concepts and **family catalog** (40 families, tiers) | `PLAN.md` §6 |
| Rig editor UX | `PLAN.md` §7 |
| Metering goals and color zones | `PLAN.md` §8 |
| Preset kinds, extensions, target resolution, auto-save | `PLAN.md` §9 |
| EVAL_LOG format, intervention taxonomy, headline metrics | `PLAN.md` §11 |

**Additional reference material for iPlug:**

| Source | What to take from it |
| --- | --- |
| `iPlug2/AGENTS.md` | iPlug2's own conventions (2-space indent, `mMember`, WDL over STL in core). These apply **only inside the vendored iPlug2 tree** (§13). |
| `iPlug2/.claude/skills/` | Ready-made agent skills: `build-cmake`, `screenshot`, `validate`, `webview-ui`, `igraphics-ui`, `parameters`, `setup-deps`. Copy the useful ones into TubaRig's own `.claude/skills/` (§2.4). |
| `iPlug2/Examples/IPlugWebUI`, `IPlugSvelteUI` | WebView UI with C++ ↔ JS messaging and Vite hot reload. The template for TubaRig's UI (§1.3). |
| `iPlug2/IPlug/APP/` | The standalone app wrapper (RtAudio/RtMidi, settings dialog, `--screenshot` CLI flag). |
| `iPlug2/Documentation/cmake.md` | CMake build on all platforms. |
| <https://github.com/iPlug2/iPlug2OOS> | Recommended out-of-source project template. |
| `iPlug3_README.md` | The iPlug3 manifesto: MPLUG (concepts-based plug-in abstraction on CHOC), MGFX (SDL3 + Dawn WebGPU + Skia Graphite, JS or C++ UI), MCP-native plug-ins, Python bindings, DSL integration. **Not released yet; license TBC.** |
| <https://github.com/Tracktion/choc> | ISC-licensed header-only utilities (FIFOs, JSON, `choc::value`, audio file readers). iPlug3 builds on it, so the TubaRig engine uses it too (§2.3). |

**Out of scope for now:** VFX/visuals, MIDI controllers (design for them, don't build them), mobile, plugin hosting of third-party VSTs.

---

## 0. iPlug2 now, iPlug3 later

iPlug3 cannot be the base today: per its README, it has no release, no public source, a "TBC" license, and known gaps such as state serialization. iPlug2 is mature, zlib-licensed, and actively maintained (latest commit 2026-11-20). So this plan:

1. **Builds on iPlug2** for the app shell, audio I/O, and the WebView host.
2. **Keeps everything iPlug-specific in a thin layer** (`app/iplug/`). The engine, bindings, CLI, and tests are plain C++20 plus CHOC and SDL3, with no iPlug or WDL types.
3. **Picks the same building blocks iPlug3 announced** wherever that costs nothing: SDL3 for gamepads, CHOC in the engine, CMake only, an MCP-style control surface, and Python-friendly headless rendering.
4. **Re-evaluates at each milestone boundary** whether iPlug3 has shipped with a usable license. If it has, migrating is its own milestone (M-iPlug3, §12), touching only `app/iplug/` and possibly the UI.

---

## 1. Decision summary

1. **iPlug2 + CMake, from the iPlug2OOS template, with iPlug2 as a pinned git submodule.** Build with Ninja for agents and `cmake -G Xcode` for humans. Set `IPLUG2_CXX_STANDARD 20`. The primary target is the iPlug **APP** (standalone) target. CLAP/VST3/AU builds of the same engine are later and optional. Windows builds come later from the same CMake.
2. **SDL3 for gamepads**, fetched by TubaRig via `FetchContent`, initialised with `SDL_INIT_GAMEPAD` only (no SDL video, since iPlug2 owns the window). iPlug2 does not use SDL, so there is no conflict. SDL3 rather than SDL2 because iPlug3's MGFX is built on SDL3, and SDL3's gamepad API has better sensor and DualSense support.
3. **UI in a WebView (TypeScript + Canvas 2D), not IGraphics.** iPlug2's `WebViewEditorDelegate` hosts WKWebView / WebView2. Both graph editors, the inspector, and the Perform view are web code built with Vite and hot-reloaded in development.
   - **Why:** TubaRig's UI is mostly two node-graph editors plus inspectors, list views, and text. IGraphics has good knobs and meters but no node graph, limited text and layout, and one editor view per app. The web platform has all of that, and it is where AI agents are strongest.
   - **Why Canvas 2D instead of a DOM framework for the canvases:** fast enough for hundreds of live wires, and iPlug3's MGFX advertises a JavaScript Canvas-like API. A Canvas 2D canvas layer is the most likely UI code to carry over to iPlug3 (not guaranteed; the MGFX API is unpublished). Panels such as the inspector and palette can be plain DOM with a light framework (Svelte, matching iPlug2's example).
   - **Fallback:** if the M0 spike shows WebView metering is too slow or janky, the Perform view moves to IGraphics (Skia on Metal) with `IVMeterControl`-style controls, and the editors stay in the WebView via `IWebViewControl`.
4. **C++ owns all state.** The Rig and Binding models, undo/redo, and presets live in C++. The UI sends small JSON *commands* (`addNode`, `connect`, `setParam`, ...) and receives *snapshots and diffs*. This keeps the app usable headless (CLI, tests, MCP) and avoids the "state in two contexts" problem the iPlug3 README warns about.
5. **TubaRig has its own dynamic parameter system.** iPlug2 parameters are fixed at compile time (`IPluginBase(int nParams, ...)`), which does not fit a user-editable graph. iPlug parameters are used only for master in/out gain and, in the optional plugin build, 16 generic **Macro** parameters that bindings can target, so the host can automate them.
6. **Real-time safety comes from compile-and-swap.** Same as `PLAN.md` §1.4. iPlug2 has no audio graph, so `RenderPlan`, `RigCompiler`, and `SwapManager` are written from scratch as in `PLAN.md`. The audio thread enters through `ProcessBlock()`.
7. **Bindings are evaluated on the audio thread, once per audio block.** Unchanged. Gamepad events reach the audio thread through `choc::fifo::SingleReaderSingleWriterFIFO`.
8. **Presets are JSON files with a schema version.** Unchanged. Serialized with `choc::json` / `choc::value`.
9. **Automated listening replaces human listening as far as possible.** Unchanged. Catch2, as in `PLAN.md`. iPlug2 ships no unit-test framework.

---

## 2. Architecture

```
┌──────────────────────── Main thread (Cocoa / Win32 via iPlug2 APP) ──────────┐
│  WebView (TS + Canvas 2D)                                                    │
│    Rig editor   Binding editor   Perform view   Inspector                    │
│        │  JSON commands  ▲ snapshots, diffs, meter frames (30–60 Hz)         │
│        ▼                 │                                                   │
│  UiBridge (OnMessage / SendArbitraryMsgFromDelegate)                         │
│        │                 ▲                                                   │
│        ▼                 │                                                   │
│  RigModel  BindingModel  UndoStack     MeterBus, BindingMonitor (lock-free)  │
│        │        │                                                            │
│        ▼        ▼                                                            │
│  RigCompiler ──► RenderPlan*    BindingCompiler ──► BindingProgram*          │
│   (worker thread prepares nodes, then atomic publish)                        │
│  ReleasePool: frees retired plans and nodes on the main thread               │
│                                                                              │
│  GamepadPump: main-thread timer → SDL_UpdateGamepads / event poll            │
│                        │ ns-timestamped events                               │
└────────────────────────┼─────────────────────────────────────────────────────┘
                         ▼ SPSC FIFO
┌──────────────────────── Audio thread (RtAudio → IPlugAPPHost → ProcessBlock) ┐
│ 1. drain gamepad FIFO → ControllerState                                      │
│ 2. read engine analysis (envelope, pitch, isPlaying, onset, tempo phase)     │
│ 3. run BindingProgram (block rate) → parameter writes, graph-action requests │
│ 4. run RenderPlan: nodes in topological order, per-sample param smoothing    │
│ 5. run SwapManager: crossfades, tail retirement                              │
│ 6. write meters / monitor values to lock-free slots                          │
└──────────────────────────────────────────────────────────────────────────────┘
```

### 2.1 Core interfaces

`EffectNode` and `ParamSpec` are as in `PLAN.md` §2.1, using `std::string` instead of `juce::String`. They do not use iPlug2 or WDL types.

The iPlug layer is one class:

```cpp
class TubaRigPlugin final : public iplug::Plugin {   // app/iplug/
  // owns Engine; forwards ProcessBlock → engine.process(); OnMessage → UiBridge
  // kNumParams = 2 (in/out gain) + 16 Macros (§1.5)
};
```

### 2.2 Project layout

```
TubaRig/
  CMakeLists.txt            # from iPlug2OOS; adds SDL3, CHOC, Catch2 via FetchContent
  CMakePresets.json
  AGENTS.md                 # TubaRig rules for agents (§13)
  .claude/skills/           # adapted copies of iPlug2's build/screenshot/validate/webview skills
  third_party/iPlug2/       # git submodule, pinned commit
  patches/iPlug2/           # numbered patches, applied at configure time (§2.4)
  engine/                   # C++20 + CHOC only. No iPlug, no WDL, no SDL.
    graph/ blocks/<Family>/ bindings/ analysis/ presets/ meters/
    model/                  # RigModel, BindingModel, command ops, UndoStack
  io/gamepad/               # SDL3 GamepadPump, deadzones, ControllerState
  app/
    iplug/                  # TubaRigPlugin, UiBridge, config.h, resources (the only iPlug code)
    web/                    # TypeScript UI: canvas/, rig-editor/, binding-editor/, perform/
  cli/                      # tubarig-render (engine + CHOC audio I/O, no iPlug)
  tests/                    # Catch2
  presets/factory/  docs/  evals/
```

### 2.3 What comes from where

| Need | Source | We write |
| --- | --- | --- |
| App shell, window, menu, audio + MIDI I/O | iPlug2 APP (RtAudio, RtMidi) | |
| Audio settings dialog | iPlug2 APP (native dialog) | a friendlier device picker for M9 onboarding (§3.1) |
| UI host, JS ↔ C++ messages, hot reload | iPlug2 WebView (`WebViewEditorDelegate`, Svelte/Vite example) | `UiBridge`, message schema |
| Screenshots for agents | iPlug2 APP `--screenshot` (debug builds) | |
| Plugin formats (later) | iPlug2 (CLAP, VST3, AUv2/v3, AAX, WAM) + `validate` skill | |
| FIFOs, JSON, values, audio file read/write | CHOC (ISC) | |
| Data model, undo | nothing (no `ValueTree` / `DataTree` equivalent) | `RigModel`, `BindingModel`, command-pattern `UndoStack` |
| Audio graph | nothing | everything in `PLAN.md` §5 |
| DSP primitives | iPlug2 Extras: `SVF`, `NoiseGate`, `ADSREnvelope`, `LFO`, `Oversampler` (HIIR), `Smoothers`, `DCBlocker`, `NChanDelay`, resamplers, `Easing` | everything else: EQ biquads, crossovers, dynamics, reverbs, pitch, modulation (§6) |
| Node-graph canvas | nothing in iPlug2 | shared Canvas 2D framework in TS |
| Expression binding block | nothing | small allocation-free bytecode, as in `PLAN.md` |
| Gamepads | SDL3 | `GamepadPump` |
| OSC (future binding source) | iPlug2 Extras `IPlugOSC` | |

### 2.4 Pinning, patching, and agent skills

- `third_party/iPlug2` is pinned. `evals/iplug2_version.txt` records the commit for EVAL_LOG entries.
- Local changes are numbered patches in `patches/iPlug2/`, applied at configure time, failing loudly if they stop applying. Expected early patches: exposing device enumeration from `IPlugAPPHost` to the plugin for the in-app device picker (§3.1), if the stock API is not enough.
- iPlug2's SDKs (VST3, CLAP, WAM) are downloaded by its `Dependencies/download-*.sh` scripts. The APP target with the default WebView needs none of them, so M0 does not depend on them.
- Copy `build-cmake`, `screenshot`, `validate`, and `webview-ui` from `iPlug2/.claude/skills/` into `TubaRig/.claude/skills/`, edit them for TubaRig's paths, and keep them current. Skills inside a submodule are not picked up automatically.

---

## 3. Platform layer

### 3.1 Audio I/O

- iPlug2 APP uses **RtAudio** (CoreAudio on macOS; ASIO, WASAPI, DirectSound on Windows; ALSA, JACK, PulseAudio on Linux) and a native preferences dialog for device, sample rate, buffer size (32–8192), and channels.
- M0 measures round-trip latency at 64 samples on CoreAudio, and checks input-channel selection on a multi-input interface (the tuba mic is often on input 2).
- M9's onboarding wizard needs device choice inside the web UI. Either drive it through the stock `IPlugAPPHost` settings, or carry a small patch that exposes device lists and selection to `TubaRigPlugin`. If the APP wrapper fights this, write a minimal TubaRig host on RtAudio directly. It is only a few hundred lines, and iPlug3's standalone layer would replace it anyway.

### 3.2 Gamepad input (SDL3)

- `SDL_Init (SDL_INIT_GAMEPAD)` with no video subsystem. Load `gamecontrollerdb.txt` via `SDL_AddGamepadMappingsFromFile`.
- **Pumping:** iPlug2's main loop is Cocoa/Win32, not SDL. A main-thread timer pumps SDL (`SDL_PumpEvents` + `SDL_PollEvent`, or `SDL_UpdateGamepads` + state reads). SDL3 events carry nanosecond timestamps, so tap timing stays accurate even if the timer jitters. **M0 must verify** two things on macOS 15 with Xbox Elite 2 and DualSense (Bluetooth and USB): whether SDL3 gamepads work without SDL video, and what timer rate is reachable (target ≥ 250 Hz). Fallback: a dedicated thread, if SDL3 allows it for these devices, or `GCController` directly on macOS behind the same interface.
- **Rejected:** the WebView's `navigator.getGamepads()`. It only works while the UI is visible and focused, polls on the UI's frame clock, and puts control input on the wrong side of the bridge.
- `ControllerState`, deadzone blocks, and the macOS "Share Gestures" note are as in `PLAN.md` §3.

### 3.3 UI bridge

- **JS → C++:** `IPlugSendMsg` / `OnMessage` with JSON commands. Each command maps to one undoable model operation.
- **C++ → JS:** `SendArbitraryMsgFromDelegate`. iPlug2 base64-encodes the payload into an `EvaluateJavaScript` call. Message types:
  - *snapshot* on load
  - *diff* after each model change
  - *meter frame*: one packed float array per UI frame with every node's peak, RMS, and GR, plus live binding wire values, at 30–60 Hz
- **Budget:** a 40-node Rig plus 200 live binding values is about 2–3 KB per frame. M0 measures CPU and frame pacing at 60 Hz on WKWebView. If it is too costly, drop to 30 Hz and send only wires visible on screen.
- **Dev loop:** Vite dev server with hot reload, pointed at by the WebView in debug builds; static bundle embedded in release builds (as in `IPlugSvelteUI`).
- **Headless UI tests:** the same TS UI also runs in a normal browser against a mock bridge that replays recorded snapshots and meter frames. Agents can test UI logic with Playwright without launching the app.

---

## 4. Binding language

**Shared:** `PLAN.md` §4 in full (semantics, 44 blocks, editor UX). iPlug notes:

- The binding editor's canvas, live wire values, block scopes, and Learn mode live in `app/web/binding-editor/`. Learn-from-gamepad works through a `learnArmed` command. C++ reports the next gamepad control that moves, so the UI never reads the gamepad itself.
- Breakpoint and curve evaluation is C++. The in-node editor draws the curve from points sent by C++, so the audio thread and the UI never disagree about the shape.
- **Future binding sources:** iPlug2's `IPlugOSC` makes an OSC Source block cheap later (phones, TouchOSC). Still out of scope for v1, as in `PLAN.md`.

---

## 5. Hot-swapping effects without clicks

**Shared:** `PLAN.md` §5 in full. iPlug2 adds nothing here and gets in the way of nothing. Notes:

- Everything runs inside `ProcessBlock()`. Use `ScopedNoDenormals` (or set FTZ/DAZ ourselves) at its top.
- RtAudio in the APP target can change block size between callbacks on some devices. The engine must handle any `nFrames ≤ maxBlock`, which `PLAN.md` §13 rule 5 already requires.

---

## 6. Effect blocks

**Shared:** `PLAN.md` §6 in full (concepts, porting from `sousa_fx_generator`, 40 families). iPlug notes:

- iPlug2 ships very little DSP. Useful pieces: `SVF` (for the Filter family), `NoiseGate` (a starting point; check it against the `PLAN.md` gate spec), `Oversampler` with HIIR halfband filters (drive blocks), `LFO`, `ADSREnvelope`, `Smoothers`, `DCBlocker`, `NChanDelay`. Everything else is written or ported, which `PLAN.md` mostly planned anyway.
- **Porting paths** are `PLAN.md`'s (a) hand-written C++ and (b) RNBO export as a test oracle, plus an optional:
  - **(c) Faust, offline codegen.** iPlug3 lists Faust, Cmajor, and JSFX as first-class DSLs. In iPlug2 today, the low-risk version is to run the Faust compiler at build time to emit C++ (the generated code can use any license) and wrap it in an `EffectNode`. Use it only to audition generator variants quickly. Shipped Tier 1 blocks stay hand-written C++. No runtime JIT in v1.

---

## 7. Rig editor UX

**Shared:** `PLAN.md` §7. iPlug notes:

- Built in `app/web/rig-editor/` on the shared Canvas 2D framework (`app/web/canvas/`), which provides nodes, ports, curved wires, selection, zoom/pan, and hit-testing for both editors. Write it ourselves rather than adopting a node-graph library. The live-value wires and two port-type systems are custom anyway, and a small owned layer ports more easily to MGFX.
- Knobs and sliders are web components with the `PLAN.md` behaviors (numeric entry, double-click reset, binding dot).
- The `PLAN.md` M3 gate of ≥ 30 fps with 40 nodes stays. Measure it inside WKWebView, not in a desktop browser.

---

## 8. Metering and gain-stage view

**Shared:** `PLAN.md` §8. Per-node peak and sum-of-squares go into atomic slots on the audio thread. The main thread packs them into one meter frame per UI tick (§3.3), and the web Perform view draws the Gain Strip with Canvas 2D. If the WebView cannot hold 60 Hz, the IGraphics fallback in §1.3 applies to the Perform view only.

---

## 9. Presets

**Shared:** `PLAN.md` §9. Serialization is `choc::json` over `choc::value`. Undo history is not saved. iPlug2's own preset and chunk system (`SerializeState`) is used only in the plugin build, to save one embedded Performance JSON blob in the host session.

---

## 10. Testing strategy

Same layers as `PLAN.md` §10, with these changes:

| Layer | Change |
| --- | --- |
| Unit, golden, swap clicks, bindings, performance, plots, human | unchanged (Catch2, `tubarig-render`) |
| Real-time safety | RealtimeSanitizer on `tubarig-render` and on a debug APP build |
| Audio file I/O | CHOC audio-file classes (WAV and FLAC at least; M0 confirms). CHOC has no AIFF reader, so convert `tuba_recs/*.aif` to WAV once in M0. Fallback: dr_wav (public domain). |
| UI logic | new: Playwright tests of `app/web/` in a browser against the mock bridge (§3.3) |
| UI visual | new: `TubaRig --screenshot out.png` (iPlug2 APP, debug builds) for agent visual checks after each UI task |
| Plugin build (later) | iPlug2's `validate` skill: auval, pluginval, clap-validator |

---

## 11. Tracking how good AI is at this

**Shared:** `PLAN.md` §11. iPlug additions:

- Record the iPlug2 commit (`evals/iplug2_version.txt`) in every entry.
- Tag each intervention with the **layer** it happened in: `engine` (C++), `web-ui` (TS), `bridge`, or `iplug` (framework). This shows whether the WebView split helped AI (expected: fewer UI interventions, more bridge ones).
- **Framework API hallucination** counts as its own category, as in `PLAN_YUP.md`. iPlug2 is better known to models than YUP and less known than JUCE, and its WDL idioms (`WDL_String`, `WDL_PtrList`) are a common trap.
- **Debug MCP endpoint (optional, M5).** iPlug3 promises MCP-native plug-ins. Until then, add a debug-only MCP server to TubaRig (stdio in `tubarig-render --mcp`, and optionally HTTP in the app). It would list nodes, read meters, apply commands, inject gamepad timelines, and take screenshots. The command protocol from §3.3 is already the right shape, so this is a thin wrapper. Log whether it reduces interventions.

---

## 12. Milestones

Each milestone ends with all gates green, an EVAL_LOG entry, and a short demo note, as in `PLAN.md` §12. Changes from `PLAN.md` are in **bold**.

**M0: Scaffold, spikes & gamepad** (small–medium)
- **Project from iPlug2OOS, iPlug2 pinned as submodule, SDL3 + CHOC + Catch2 via FetchContent.** Targets: `TubaRig` (**iPlug2 APP**), `tubarig-render`, `tubarig-tests`. Ninja and `cmake -G Xcode` both build.
- Audio pass-through with **the iPlug2 APP settings dialog. Measure 64-sample round-trip latency and input-channel selection.**
- **WebView spike:** Vite hot reload in the APP; one Canvas 2D view drawing 40 fake meters and 200 live wire values at 60 Hz from C++. Measure CPU and frame pacing. Decide WebView vs IGraphics for the Perform view (§1.3).
- **SDL3 gamepad spike:** gamepads without SDL video, main-thread pump rate, ns timestamps through the FIFO (§3.2).
- Gamepad visualizer **in the web UI**, fed from C++: both sticks, triggers, buttons, 8-way d-pad, gyro. Hot-plug works.
- Scaled radial deadzone with a live deadzone circle and a % control.
- **`--screenshot` works and the adapted iPlug2 skills are in `.claude/skills/`.**
- **Gates:** builds clean with `-Wall`, tests run, timeline record/replay format defined, **spike results written to `evals/`**.

**M1: Engine core** (large). As `PLAN.md`, plus: **`RigModel` and the command-pattern `UndoStack` (no framework data model to lean on); `choc::json` presets skeleton; all M1 blocks written from scratch except where iPlug2 Extras help (`NoiseGate` as a reference).**

**M2: Hot-swap & tails** (medium, hard). As `PLAN.md`.

**M3: Rig editor + presets** (large, UI-heavy). As `PLAN.md`, but **built in TypeScript on the shared Canvas 2D framework over the bridge; snapshot/diff protocol finalized; Playwright tests against the mock bridge; fps gate measured in WKWebView.**

**M4: Binding engine (headless)** (large). As `PLAN.md`. Expression block uses the custom bytecode.

**M5: Binding editor + Perform view** (large, UI-heavy). As `PLAN.md`, **in the web UI. Optional debug MCP endpoint (§11).**

**M6: Effect library** (very large). As `PLAN.md`. **Optional Faust offline-codegen path for quick auditions (§6).**

**M7: Tempo & performance** (medium). As `PLAN.md`.

**M8: The SousaFX-lite benchmark** (medium, headline eval). As `PLAN.md`. **Also report interventions by layer (§11).**

**M9: Young-tubist release** (medium). As `PLAN.md`, plus: **in-app device picker (§3.1); signed/notarized macOS build via iPlug2's `notarise.sh` or CMake signing; Windows build with WebView2 runtime check (WebView2 ships with Windows 11 but may be missing on older Windows 10 machines).**

**M-iPlug3: Migration** (only when iPlug3 is released with an acceptable license). Replace `app/iplug/` with an MPLUG adapter. Evaluate porting `app/web/canvas/` to MGFX's JS canvas, or keep a WebView (MGFX includes one). Swap the debug MCP endpoint for iPlug3's native one. **Gates:** full test suite, swap test, and bench unchanged; UI parity checklist; EVAL_LOG entry. This is also a strong AI benchmark on its own: "port an app to a new framework from its docs."

**Suggested order with parallelism:** M0 → M1 → (M2 ∥ M4) → (M3 ∥ M6-tier1) → M5 → M6-tier2 ∥ M7 → M8 → M9. M3 and M5 can start their TS-only parts (canvas framework, mock bridge) as early as M1.

---

## 13. Real-time, DSP, and framework rules for every agent

Rules 1–7 of `PLAN.md` §13 apply, with these substitutions:

- Rule 1 also bans **`EvaluateJavaScript`, `SendArbitraryMsgFromDelegate`, or any WebView call from the audio thread**. The audio thread writes to lock-free slots, and the main thread sends to the UI.
- Rule 3: set FTZ/DAZ at the top of `ProcessBlock()` (`ScopedNoDenormals` or our own equivalent).

iPlug-specific rules:

8. **`iPlug2/AGENTS.md` style rules govern only the vendored tree.** TubaRig code is C++20 with the STL, never WDL containers or strings, and has no iPlug types outside `app/iplug/`.
9. **Never edit `third_party/iPlug2` directly.** Use `patches/iPlug2/`, and offer fixes upstream.
10. **C++ is the single source of truth.** The web UI never holds model state that C++ does not have. Every user edit is a command, and every visual state comes from a snapshot or diff.
11. **Keep `engine/` iPlug-free.** It must build and pass tests with only CHOC, the STL, and Catch2. This is what makes the iPlug3 migration (or a move to YUP/JUCE) cheap.
12. **Run the UI's Playwright tests and take a `--screenshot` after every UI task**, and attach the screenshot to the demo note.

---

## 14. Risks and open questions

Rows from `PLAN.md` §14 still apply, except the SDL2 and license rows, which are replaced below.

| Risk / question | Mitigation / default |
| --- | --- |
| **iPlug3 is unreleased and its license is TBC.** It may arrive late, change shape, or ship under terms that don't fit. | Build on iPlug2. Keep the iPlug layer thin. Treat M-iPlug3 as optional. |
| **iPlug2 is a plug-in framework; TubaRig is an app.** No data model, undo, audio graph, node-graph UI, or multi-window. | Write those ourselves (most were TubaRig code in every plan). Budget extra time in M1 (model/undo) and M3 (canvas). |
| **Fixed parameter count.** | Own dynamic parameter system. 16 Macros for host automation in the plugin build (§1.5). |
| **WebView bridge cost and jank** for meters and live wires. | M0 spike. Packed meter frames, visible-only wires, 30 Hz floor. IGraphics fallback for the Perform view. |
| **WebView runtime downsides** listed in the iPlug3 README (cache files, subprocesses, memory, first-load flicker). | Mostly a plug-in-in-a-DAW problem. In a single standalone app they cost about 100 MB RAM and a brief first-load flash, which is acceptable. Revisit only for the plugin build. |
| **Two languages (C++ and TS) and a bridge.** More moving parts; bridge bugs fall between layers. | One command schema, generated TS types from a JSON Schema, mock-bridge tests, and per-layer intervention tagging. |
| **SDL3 gamepads without SDL video on macOS.** | M0 spike. Fallback: `GCController` behind the same interface. |
| **Basic standalone host** (stock native settings dialog; less polished than JUCE's or YUP's device panels). | M9 device picker via patch or a minimal own RtAudio host (§3.1). |
| **Very little bundled DSP.** | Expected: the effect library is ported from `sousa_fx_generator` in every plan. M1 writes biquads and dynamics. |
| **Smaller team than JUCE.** iPlug2 is a small group led by Oli Larkin, whose focus is moving to iPlug3. iPlug2 may get fewer features from now on. | It is mature and zlib-licensed. TubaRig uses only its stable core (APP, WebView). Fork if needed. |
| **License.** | iPlug2 is zlib-like. CHOC is ISC, SDL3 zlib, RtAudio/RtMidi MIT. TubaRig can use any license. iPlug3's is unknown, so check it before M-iPlug3. VST3 SDK (MIT since 3.8) and AAX terms matter only for plugin builds. |

---

## 15. iPlug2 / iPlug3 vs JUCE and YUP: pros and cons

Compared against `./JUCE` (JUCE 9.0.6), `./yup` (commit `266b0bf`), `./iPlug2` (commit `e9e6e7d`, 2026-11-20), and `iPlug3_README.md`.

### 15.1 At a glance

| | JUCE 9 | YUP | iPlug2 | iPlug3 (announced) |
| --- | --- | --- | --- | --- |
| License | AGPLv3 or paid | ISC | zlib-like | **TBC** |
| Available today | yes | yes (early, fast-moving) | yes (mature) | **no** (README only) |
| Built for | apps + plug-ins | apps + plug-ins + GPU graphics | plug-ins (apps as a wrapper) | plug-ins + creative-coding apps |
| UI rendering | CPU (CoreGraphics on macOS), WebView option | GPU (Rive on Metal/D3D/GL/WebGPU) | NanoVG or Skia (Metal/GL), or WebView, SwiftUI | Skia Graphite on Dawn WebGPU, 120 fps; JS or C++ UI; WebView |
| Data model + undo | `ValueTree`, `UndoManager` | `DataTree` + schemas, undo | none | not described |
| Audio graph | `AudioProcessorGraph` | `AudioGraphProcessor` (compiled plans, PDC) | none | not described |
| Node-graph UI | none | `yup_audio_gui` graph components | none | none mentioned |
| Bundled DSP | broad (`juce_dsp`) | broad, different mix (no dynamics) | minimal | CHOC; DSLs |
| DSL / JIT DSP | none built in | YDSP (JIT, hot reload) | none | Faust, Cmajor, JSFX "first class" |
| Gamepad route | add SDL2/SDL3 | SDL3 already linked (patch to enable) | add SDL3 | SDL3 is the windowing layer |
| Dynamic parameters | yes | yes | **fixed at compile time** | not described |
| Agent support | `AGENTS.md` + `CLAUDE.md`; models know it best | `AGENTS.md`, docs in-tree, in-tree MCP lib | `AGENTS.md`, **7 Claude skills**, `--screenshot` | "agentic-first": MCP-native plug-ins, screenshots, hot reload, Python bindings |
| Web target | no | Wasm + AudioWorklet | WAM v1 (Wasm) | WebCLAP, WAMv2 |

### 15.2 Pros of iPlug2 (vs JUCE and YUP)

| # | Pro | Why it matters for TubaRig |
| --- | --- | --- |
| 1 | **Mature and stable.** In production since 2018 (Neural Amp Modeler, Full Bucket, Surreal Machines), with history back to 2008. | Fewer framework surprises than YUP. Upgrades rarely break things. |
| 2 | **zlib-like license.** | Same freedom as YUP and much freer than JUCE's AGPLv3. |
| 3 | **Small and readable.** Little framework surface to learn. | Agents can read the parts they touch in full. Less "framework magic" in the benchmark than with JUCE. |
| 4 | **First-class WebView UI** with a Svelte/Vite hot-reload example. | Puts the UI-heavy milestones (M3, M5) on the web stack, where AI agents are strongest and node-graph UI prior art is richest. |
| 5 | **Agent tooling in-repo:** `AGENTS.md`, Claude skills for build/screenshot/validate/UI/parameters, and an APP `--screenshot` flag. | Lowers setup cost and gives agents a visual check without extra work. JUCE and YUP ship `AGENTS.md` files but no skills. |
| 6 | **Clean split between engine and framework.** Because iPlug2 provides so little, the engine stays plain C++20 + CHOC. | The engine is portable to iPlug3, YUP, or JUCE. Fair benchmarking: the hard parts are TubaRig's own code. |
| 7 | **Light build.** No Rive, HarfBuzz, or GPU-library stack. The WebView and NanoVG paths need no big downloads. | Faster clean builds than YUP. Quicker agent feedback loops. |
| 8 | **Free choice of gamepad library.** iPlug2 does not use SDL, so SDL3 drops in unpatched (unlike YUP, which needs a patch). | |
| 9 | **Broadest plug-in format support** (CLAP, VST3, AUv2/v3, AAX, WAM, REAPER extensions), with validation tooling. | Matters only for the optional plugin build, but it is the most proven of the three there. |
| 10 | **Clear forward path to iPlug3,** whose stated stack (SDL3, CHOC, CMake, MCP, Python bindings, DSLs) this plan already follows. | If iPlug3 delivers, TubaRig gets a 120 fps GPU UI, native MCP, and DSL hot reload with a contained migration. |

### 15.3 Cons of iPlug2 (vs JUCE and YUP)

| # | Con | Impact and mitigation |
| --- | --- | --- |
| 1 | **No data model or undo** (JUCE has `ValueTree`, YUP has `DataTree`). | We write `RigModel`, command ops, and `UndoStack` (about 1 week of M1). |
| 2 | **No audio graph and no node-graph UI** (YUP has both; JUCE has the graph). | Engine was ours in every plan. The canvas is ours here, as in JUCE. |
| 3 | **Minimal DSP** (no biquad designers, crossovers, compressor, limiter, reverb, convolution, FFT helpers). | More M1 and M6 work than with JUCE or YUP. Partly moot, since the library is ported from the generator. |
| 4 | **Fixed, compile-time parameter list.** | Own dynamic parameter system. Macro params for host automation. |
| 5 | **Plug-in-shaped app wrapper:** one window, a basic native settings dialog, the plug-in lifecycle in charge. | Fine for v1. M9 needs a device-picker patch or a small own host. Multi-window palettes are not possible without extra work. |
| 6 | **The WebView choice brings two languages and a bridge.** | More moving parts. Mitigated by C++-owns-state, a typed command schema, and mock-bridge tests. JUCE (WebView option) and YUP (single C++ UI) can avoid this. |
| 7 | **IGraphics, if used instead of the WebView, is weaker for this UI** than YUP's GPU renderer and widget set (no node graph, limited text and layout). | That is why §1.3 picks the WebView. |
| 8 | **WDL legacy** in iPlug2's core (custom strings and containers that models know poorly; the iPlug3 README says so itself). | Confined to `app/iplug/` by rule 8. |
| 9 | **Maintainer focus is moving to iPlug3.** iPlug2 will likely get fixes but fewer new features. | Use only the stable core. Fork if needed (zlib). |
| 10 | **Smaller ecosystem than JUCE** (forum, tutorials, third-party modules), though larger and older than YUP's. | |

### 15.4 iPlug3 specifically

**Pros (as announced):** agentic-first design with MCP-native plug-ins, screenshot validation, hot reload, and Python/Node bindings. That is exactly the TubaRig benchmark workflow. It has a modern, concepts-based C++20 abstraction with no WDL, a 120 fps Skia Graphite/WebGPU UI that can be written in JS or C++, SDL3 built in (gamepads included), Faust/Cmajor/JSFX hot reload, WebGPU compute for heavy spectral work, offline rendering, and WebCLAP/WAMv2 for a browser version. It comes from an experienced author with Ableton-scale engineering practices.

**Cons:** not released, no public source, **license TBC**, version 0.0.1 "ETA: not sure," and known gaps (state serialization). The graphics stack (Dawn + Skia) is large, using prebuilt binaries that are downloaded at build time. It is greenfield with no track record, and there is no compatibility with iPlug2. Its "anti-slop" stance does not change anything for TubaRig. Its plug-in focus means app needs (data model, graph, node editor) would likely still be TubaRig's own code.

**Verdict on iPlug3:** promising, and the closest match to TubaRig's AI-measurement goal. It cannot be planned on until it ships and its license is known. This plan keeps the door open (§0) without betting on it.

### 15.5 Bottom line

- **YUP still fits TubaRig best overall.** It is the only option that gives us a data model, an audio-graph reference, a node-graph UI starting point, a GPU renderer, broad DSP, a permissive license, and a single-language C++ UI, all today. Its cost is churn and AI unfamiliarity.
- **Choose iPlug2 if** you want the most stable permissive base and are happy to put the UI on the web stack (TS + Canvas 2D in a WebView). That trade puts AI on its strongest ground for the UI-heavy milestones and keeps the C++ engine fully framework-free. In exchange, we write more ourselves (model, undo, DSP primitives) and maintain a C++ ↔ JS bridge.
- **Watch iPlug3.** If it ships under a permissive license with SDL3, MCP, and a JS/C++ GPU UI as described, it could overtake YUP for this project. Keeping the engine framework-free (rule 11 here; `PLAN_YUP.md` §15.3 "Hedge" says the same) keeps that switch cheap whichever framework M0 starts on.
