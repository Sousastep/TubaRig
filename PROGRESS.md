# TubaRig progress

One short entry per finished sub-step (PLAN.md §8). Everything through 2026-12-26 (pre-Biomes)
(milestones 1–14f and the pre-Biomes batches) is in
`PROGRESS_HISTORY.md`: not loaded every session; grep it when you need how something old was
built or measured. When a milestone's entries here stop being current, move them there too and
fold their lasting gotchas into the list below.

## Standing gotchas

Collected from the entries in `PROGRESS_HISTORY.md`; still true as of 2026-12-26 (pre-Biomes).

**Build and tools**
- After adding a source file or YUP module, the first Xcode build can miss it or fail on stale
  settings: build again (after a YUP module change, `just configure` first).
- `ld: warning: ignoring duplicate libraries: '-lobjc'` comes from YUP's link flags, not ours.
- Reading WAVs needs `yup::dr_libs` beside `yup_audio_formats` in a target's MODULES.
- RTSan: there's no public `ScopedSanitizeRealtime`; use `TUBARIG_NONBLOCKING`. A test's
  deliberate allocation must survive the optimiser (call `malloc` through a volatile pointer).
- In zsh, `$args` isn't word-split: use `${=args}` when scripting app flags.
- `just test-quick` skips the justfile's `slow_tests`: a newly slow test (≥ 3 s in Debug) isn't
  skipped until it's added there.
- More Info.plist keys: add `key value` pairs to `PLIST_ENTRIES` in CMakeLists.txt; don't bring
  back `CUSTOM_PLIST`.
- `yup::File::userApplicationDataDirectory` is `~/Library` on macOS; append `Application Support`.
- `RigSession::setAutoSave (false)` in test modes, so they never replace the user's rig.
- The human tests through Synergy (MacBook trackpad driving the mini); compare scrolling against
  Max when in doubt. Wheel deltas from SDL already include natural scrolling: never multiply by
  `isReversed()`.

**Gamepad**
- Only the gamepad poll thread may call SDL gamepad functions (it starts the subsystem and is the
  only producer of both queues). YUP's own pump is ≤ 60 Hz.
- macOS asks for Input Monitoring the first time a gamepad is replugged; approving it quits the
  app. Run gamepad tests through the bundle (`open`, as `just gamepad-rate` does).
- Elite 2 paddles arrive as A/B/X/Y (firmware default profile).
- The Elite 2 rumbles over Bluetooth only (over USB SDL's rumble does nothing; not investigated).
  The Interval → Rumble keep-alive is only needed unplugged.

**Engine, swaps and blocks**
- The click floor (1e-4) is −80 dBFS: anything that "stops" must still fade, and fades must be
  smooth (raised cosine / S-curve): a linear fade's slope corner on a 41 Hz sine reads +30 dB in
  the swap-test click metric (per-10 ms peak of the 2nd difference vs no-swap renders).
- Rig param values the model doesn't mention reset to defaults on recompile.
- Make nodes with `BlockRegistry::create()`; a registry entry's raw `create()` has no params
  until `initialise()`.
- A block's latency is read at compile time: a latency that follows a param must be reported
  from it (`maxLatencySamples()` sizes the bypass ring); a binding moving it misaligns parallel
  paths until the next compile. Group delay isn't latency (`latencyMeasurable` false).
- Ghosts never change live nodes' port widths; a ghost's latency isn't compensated.
- A sidechain inlet: `PortSpec::sidechainInput()` (port 1 on Dynamics blocks); the block checks
  `AudioPorts::connected` (an unwired input is a silent buffer, not null). Cords have a
  `compensate` flag: off, no delay and the target doesn't wait for them.
- A new mod destination: mod inlets after the audio ones, a bipolar `mod_depth`-role param,
  clamp what it reads (fan-in can sum above 1).
- Variant swaps copy params by role tag within a family, whatever the units (a copy clamps):
  `edits::setVariant` writes them into the rig. The compiler copies nothing.
- Integer params (choices, counts) aren't smoothed: changing one while playing can step.
- Every param read by a binding or the inspector is read once per device block.
- Outside the engine (`noTempo`) and while stopped, `beatsPerSample` is 0: use
  `TempoContext::beatsPerSampleAt (sampleRate)`. Only the first beat/bar start per chunk is
  reported. Synced effects run on at the tempo while stopped; ControlLFO/Clock bindings hold.
  Reuse `engine/dsp/TempoSync.h` (`syncParam`, `subdivParam`, `SyncedPhase`, `BeatTracker`).
- Link: never call `commitAudioSessionState()` on the audio thread (it signals a condition
  variable; RTSan flags it); the bridge's commit thread does it. Link tests skip if another
  Link app is on the network.
- The engine gets hardware-numbered channels (inactive ones are null); an Output's
  `first_channel` is 0, 2, 4, …
- **Dry/wet blocks** (Delay, Granular, Octaver, Stutter, Looper, RissetDrop;
  `BlockInfo::dryWetOutputs`): port 0 `dry`, port 1 the wet, not summed. Out trim and the meters
  act on the wet only; with only the dry wired you hear no effect (the editor wires both on
  insert). "-60 dB means off" levels use `dbToGainOrOff()` / `offLevelDb` (`Params.h`).
- Shared DSP to reuse: `engine/blocks/Filter/LowpassShaping.h` (Bass suck, Res comp, S-curve,
  corner rounder), `engine/dsp/RnboHelpers.h` (`smoothstep3`, `RampSmooth`, `Slide`),
  `engine/dsp/Relock.h` (the re-lock loop), `LfoOutputStage.h` (both LFOs' Smooth).
- The lowpass variants' Res comp is computed from their *linear* loop (tabulated peaks, capped
  at 30 dB): driven hard, Res comp 100 % sounds a little quiet; OTA's BP/HP get none.
- LFO Classic at the default Smooth 25 % isn't smoothed between jumps; only steps over 0.05 are
  de-clicked.
- A block with no audio input 0 leaves `trim_in` out of the catalog (`blockCatalog()`, the same
  rule as `EffectNode::processNode`).
- Each RissetDrop holds ~32 MB of history at 48 kHz (~64 MB at 96 kHz), allocated in prepare().
- A compile's writes to a reused node's params land with its plan (`RenderPlan::paramWrites`,
  on the audio thread's first callback of it): after `setRigNow` a test must `process` a block
  before reading them. A block whose latency follows a param overrides `latencySamplesWith` too.
- A block without bypass: `BlockInfo::hasBypass = false` and its own toggle in `bypassParam`
  (Metronome: Active).
- A limiter keyed by something quieter than its input no longer holds its ceiling (Modern);
  the 2x blocks' key has its own upsampler (a key wired mid-stream starts it from silence).
  Inserting on or extracting from an uncompensated cord makes compensated cords.
- Delays: `BlockRegistry::create ("Delay", "")` gives JB (tests relying on Digital name it).
  Feedback is a curve % for the whole family (`engine/dsp/DelayFeedback.h`; 100 % plus Bar boost
  runs into the limiter on purpose); every echo-time change goes through `TimeGlide`
  (`engine/dsp/TimeGlide.h`, Smooth up / down, no crossfade).
- Env Window's output is 0 = dry: dry into Crossfade `a`, wet into `b` (Crossfade Envelope 0 %,
  Mod depth 100 %).

**Bindings**
- A Trigger can't feed a Target (Value) directly: put a Logic `or` between, or use a Gate.
- Bindings tick once per device block, before the audio; analysis signals are one block late.
  A press shorter than a block is missed.
- `setBindings` queues a background recompile: a test that then calls `setRigNow` and reads
  params per block must let it land first (50 ms).
- Binding block state carries over recompiles while id and type stay.
- Bindings only tick while the audio runs and power is on (no Interval keep-alive, MIDI or OSC
  with Power off or `--no-audio`).
- DPad defaults to latch (two pads pressed together are a diagonal); its delays round up to
  whole ticks. ValueGate `ignore` jumps to the input on its first move after reopening.
- A Gate becomes Triggers through Edge (`rise` / `fall`); there's no Gate → Trigger cord.
- GateState `open` drops between notes: a short gap counts as not playing. ValueGate
  `default` jumps to the input when it opens (a pad held when a lock-out ends fires at once).
- LFO `retrigger` Once arms only when the param *becomes* Once (Off, then Once, to re-arm).
- New binding blocks need a palette section and their texts in
  `engine/bindings/BindingDescriptions.cpp` (every setting, inlet and outlet; the tests fail
  until they have them).

**Presets and files**
- A new migration: `rig_vN_to_vN+1.cpp`, list it in `RigMigrations.cpp`, bump
  `RigModel::schemaVersion` (now 13), keep an old-version fixture (the fixtures stay v1 on
  purpose; the factory files v1/v2). Bindings and visuals (schema v2) have theirs in
  `BindingMigrations.cpp`, but none for renamed params: those leave user Targets red.
  Known red after renames: Delay / Granular `mix` (now `delay_send`), Octave-up fuzz `mix` /
  Sideband growl `blend` (now `dry_db`), DJ Filter Sweep's `sweep` / `mod_depth` (sign flipped),
  and Graph Action variant names `Shifter` / `Pitch-hold crush` (now Two-tap / Pitch-hold),
  `metronome.bypass` (now Active), Crossfade's `fade_mode` (now `fade_a` / `fade_b`). Changed meaning, not red: LFO Classic's `retrigger` (1 = Every,
  2 = Once) and a Delay's `feedback` (the curve %; above 100 clamps).
- JSON numbers come back as ints when whole, so a loaded DataTree isn't `isEquivalentTo` the one
  saved: compare JSON text, or two loaded trees.
- Loading a preset clears undo history; the backup ring (`backups/current.01…`) is the way back.
- Factory presets load from the source tree (`TUBARIG_FACTORY_DIR`) until packaging; they were
  written by a script, not saved by the app. TubaRig ships no samples: they use built-in sounds.

**MIDI and OSC**
- Switch MIDI devices on in TubaRig's MIDI... window. Input slots (16) are kept for the session.
- A MIDI message or OSC send happens on the next device block (bindings tick per block): nothing
  is sent or read with power off or `--no-audio`.
- Note Out follows the tracked pitch note by note (no pitch bend out); power off releases its
  notes but doesn't resend them at power on; an unplugged output can't get its note-offs.
- OscSend sends one argument per message; an unknown host only counts a failure
  (`OscOutput::getFailures()`, not shown in the UI).
- A binding setting must never be named `id`, `type`, `x` or `y`: settings are properties of the
  block's own tree (a test checks).

**AI control (tubarig-mcp)**
- A new tool needs its entry in `control::tools()` and a branch in `handle()` (the tests fail
  otherwise). Tools run on the message thread: keep them quick (reading models).
- Edits go through `edits::` / `bedits::`, one undo step each; batches fold by rig snapshots,
  so a batch longer than the undo history (100 steps) stays as separate steps.
- Binding errors arrive after the background compile: an edit's reply can't include them (the
  AI calls `status`). Two Targets on one param aren't warned about.
- Send with `control::writeLine`: a plain `StreamingSocket::write` blocks for as long as the
  other side doesn't read.
- A running Claude session keeps the `tubarig-mcp` (and tool list) it started with: restart it
  after a rebuild.
- `layout::boxWidth` / `portX` are the canvas's box geometry; `readoutWidth` (LayoutModels)
  mirrors `BindingEditor::paintValues`: change them together. Agent placement only moves the
  agent's own unmoved blocks; everything else moves only through `arrange` / Tidy layout.
- 11d (AI-written DSP blocks) waits until the human asks (PLAN_AI_CONTROL.md §5: YDSP, allow-jit).

**UI**
- `MeterSlot::take()` has one consumer, `MeterBank`; everything else shares its readings.
- New colours go in `theme::Colors` (every mode), never as literals.
- Theme colours live in `app/ui/ThemeData.h` (light, dark, High Contrast); YUP's `outline`
  role gives the High Contrast button borders. Accessibility 9b–9e wait on YUP (NSAccessibility
  is still missing upstream; Button and PopupMenu keyboard handling arrived in d138723b).
- Box and palette widths assume JetBrains Mono's 0.6 em advance.
- The main window no longer repaints every frame: anything that paints engine state must
  repaint itself (or be covered by its editor's `live` repaint while the engine runs).
- YUP (since d138723b) sends the wheel to the pressed component during a drag, else the one
  under the pointer; a focused `TextButton` clicks on Space/Enter, so a key handler that wants
  Space must not leave a toolbar button focused.
- Panels zoom through YUP Component transforms (`app/ui/PaneZoom.h`); popup menus opened from a
  zoomed panel are placed by YUP from the panel's area (convert with `getRelativeArea` if they
  land off). In Split view the Inspector and binding settings are reparented to the main
  component; `setPanelExternal (false)` hands them back.
- Cmd+Y aligns (Shift+Cmd+Z is Redo); moves go through `edits::moveBlocks` /
  `bedits::moveBlocks` (one undo step).
- YUP's window bounds include the title bar: size a new window with `centreWithContentSize`
  (`app/ui/ContentSize.h`). The main window is placed after it shows, so it may flash centred for
  a frame.
  `view-state.txt` holds canvas offsets in screen units.
- Bound params are locked in the Inspector (a binding Target drives them).
- Use `text::fillLine` / `fillLines` (`app/ui/TextDraw.h`) where text must stay in its box;
  plain `fillFittedText` spills downward when it wraps.
- A new block, param or file slot needs its text in `engine/graph/descriptions/` (and its
  ports in `descriptions/Ports.cpp` if they're special); catalog text must be ASCII. The tests
  fail until it has them.
- Automation clicks and scrolls don't reach YUP windows in the background; UI checks need
  full-screen control (allowed on the mini) or the human.
- Option-click and Learn-mode clicks take the click on mouse-down (Option-drag doesn't drag). A
  `Canvas::flash` started while its canvas is hidden has usually ended when it's shown.
- Drawing engine state goes in `MainComponent::drawUpdate()`: per display frame (a
  `FrameAttachment`) while the engine runs, else from the 60 Hz timer. On macOS the frame call
  runs on YUP's render thread holding the message manager lock. Scale per-frame decays by its
  `elapsedSeconds` (as `MeterBank::update`). Non-drawing work stays in `timerCallback()`.

**Capture, replay and candidates (milestone 12, `PLAN_CAPTURE.md`)**
- Rec restarts the engine fresh (`restartFresh`: cuts tails, loops, latches) and holds the
  bindings while it fades. Anything that applies a GraphAction while a take records must call
  `Engine::saveTakeRig`. Mouse drags set params directly; only the commit counts as an edit.
- Replay is exact only from the take's start, with its rig and bindings, the take's rate, a
  buffer no smaller than the take's and a take recorded after 12c. Release replay of a Debug take
  nulled so far, but float results may differ between build configs: when one doesn't null,
  try the recording config. `TUBARIG_REPLAY_VERBOSE=1` (tubarig-render) shows the first
  differing callbacks; `TUBARIG_REPLAY_TEST_ONLY=<name> just replay-test` runs one scenario.
- In-app replay runs 80 ms ahead of the device (knob edits are heard that late); graph-action
  `setRig` calls queue one by one (`Engine::series`). A selected take is held in memory
  (~25 MB per minute of control.bin at 64-sample callbacks, plus the WAVs).
- control.bin grows ~1 MB/min at 64-sample callbacks, ~7 MB/min with Link on. dry.wav holds the
  Input blocks' channels fixed at the start. heard.wav (and kept renders) hold every Output's
  pair: analyses take `output` ("1-2" default). `TUBARIG_GIT_HASH` is from the last configure.
- Mix analysis: note ends come from the dry against its own 95th percentile (busy takes give
  few decays); modulation peaks below ~1 Hz are usually the phrase shape (compare `depth_at_db`);
  tempo detection prefers 70–180 BPM near 120 (give `--tempo`).
- Candidates: `boundParams` aren't computed (no warning that a binding drives a param); Studio
  tools ignore `target`, others refuse a non-live one. Kept render WAVs are capped at 2 GB
  (oldest first); `analyses/` is never pruned. The read-only view's rings are computed when
  shown. Changing B in the Takes window restarts the pass.

**Pi, player and visuals (13a–14f)**
- `just push-pi` updates `~/TubaRig` on the Pi (`receive.denyCurrentBranch updateInstead`). The
  interface can only be opened once: stop `tubarig-player` before running the player by hand.
- `tubarig-player` needs real-time priority (`SCHED_FIFO 80`) and the `performance` governor;
  `Link.StartStopSync` flakes intermittently on both Mac and Pi (rerun `Link.*` alone).
- Visuals blocks tick under `TUBARIG_NONBLOCKING` too (no allocation in `tick()`). Test `BellPort`
  only via its finder argument (default lights the real bell); leave `current.tubavfx.json` out of
  scratch homes when testing without touching the bell.
- `Visuals::programLock` is taken before `lock`, never after. `BellPreview::paint` mirrors x to
  show the bell from the front (`BellRenderer` keeps the firmware's rear coordinates).
- After changing `PLIST_ENTRIES` in `CMakeLists.txt`, run `just configure`.
- `focus_key` is a non-setting property on binding blocks (skipped by `BindingDescription::fromModel`
  and `ControlHandler`); plain-key shortcuts use `characterOf` and must be refused by
  `focuskeys::normalise`.
- Running test shards with `&` from zsh nices them by 5, which fails `ControlRenderPool.CapAndCancel`.
- `Layout.HundredBoxesAreQuick` (< 5 ms) can fail under heavy CPU contention; rerun it alone.
- A scratch copy of the app with `CFFIXED_USER_HOME=<tmp>` and `--no-audio` never touches the
  user's real rig/preferences or mic permission.

## Biomes Step 0: baseline fixtures & capture harness — 2026-12-26

**Built.**
- Four self-contained fixtures in `tests/fixtures/biomes/`: `dense_rig.tubarig.json` (50 blocks, 74 cords: 4 faded, 8 uncompensated), `dense_bindings.tubabind.json` (64 blocks, 69 wires), `dense_visuals.tubavfx.json` (34 blocks, 44 wires), `edge_cases.tubarig.json` (12 blocks, 13 cords: 1 faded, 2 uncompensated).
- Transient CLI flags `--theme light|dark|hc`, `--split`, `--zoom`, `--snapshot FILE.png` in `app/Main.cpp` and `theme::setTransientMode` in `app/ui/Theme.{h,cpp}` (never writes `accessibility.json`). Loaded-patch `--canvas-fps` logs `biome=` and `theme=`, keeping the default 20-box Rig gate unchanged.
- `tests/BiomeFixtureTests.cpp` and executable `scripts/capture-biome-matrix.sh` (isolated `CFFIXED_USER_HOME`, 19 Retina captures). PD canvas rendering untouched.

**Checked.** `just build`, `just test` (all pass, including `BiomeFixtures.*`), `just rtsan` (all tests + 26 renders clean). 19 PD baseline PNGs (`2560x1520`) captured in `build/biome-evidence/step0-pd/`.
- Baseline `canvas-fps` (5 s, Debug, `--no-audio`, `biome=pd theme=dark`):
  - 20-box Rig gate (`just canvas-fps 5 --no-audio`): `60.0 fps`, `1.12 ms mean`, `1.18 ms max`, `17.7 ms gap` (PASS)
  - 50-box Dense Rig: `60.0 fps`, `4.33 ms mean`, `4.46 ms max`, `17.8 ms gap` (PASS)
  - 64-box Dense Bindings: `60.0 fps`, `6.05 ms mean`, `6.33 ms max`, `17.6 ms gap` (PASS)
  - 34-box Dense Visuals: `60.0 fps`, `3.99 ms mean`, `4.17 ms max`, `17.7 ms gap` (PASS)

**Gotchas.**
- Dense 64-box Bindings is already `6.05 ms mean` in Debug PD: tight budget for per-box rendering cost.

## Biomes Step 1: visual study & YUI trial — 2026-12-26

**Built.** Read-only design spec (`build/biome-evidence/step1-codex-study.md`) for Drafting and Underpass plus the Step 2 C++ contract, and YUI trial preserved on branch `spike/step1-yui` (`3e7fee4`, report in `build/biome-evidence/step1-opus-yui.md`). Four YUP findings logged in `YUP_UPSTREAM.md`.

**Checked.** `yup_gui_markup` embeds cleanly into `TubaRig` only (+3.70 MB Debug). Host `yup_yui_tool` builds in 122 s (incremental verify 2.3 s) → keep as dedicated `just yui-verify`, not in `just build`. Embedded resources load with `app/ui/yui` moved away; missing/parse/compile errors fall back to PD. Default PD captures are byte-identical to Step 0.
- YUI steady-state `canvas-fps` (Debug, zoom 1.0, mean ms):
  - PD: `1.03` / `4.29` / `5.86` / `3.98` (Rig20 / DenseRig / DenseBind / DenseVis, all 60 fps)
  - Shared filtered: `5.10` / `15.08` (50 fps) / `19.48` (39 fps) / `10.72` (raster thrash confirmed)
  - Per-box vector: `2.01` / `6.14` / `8.70` / `5.42` (all 60 fps)
  - **Cached YUI textures: `0.89` / `4.00` / `5.54` / `3.72` (all 60 fps — beats PD by 5–14 %)**
- **Decision:** YUI owns biome identity (faces, sockets, gallery/selector) via a bounded `YuiStampCache` with quantized zoom buckets; C++ owns JetBrains Mono labels, geometry, crossings/occlusion, cables, hit testing, live overlays, and the PD fast path.

**Gotchas.**
- Blue selected text on `#0B131D` is `6.94:1` (< `7.0:1` AAA): keep HC labels opaque white.
- `Canvas::mouseDrag()` mutates `boxes[i].pos` directly: cache invalidation must hook drag moves too.
- `yup_yui_tool verify` skips drawings not used by a document, and misspelled custom palette colors silently read transparent (`YUP_UPSTREAM.md`).

## Biomes Step 2: foundation, YUI StampCache, and Drafting — 2026-12-26

**Built.**
- `app/ui/BiomeData.h`, `app/ui/Biome.{h,cpp}` (`biome.json` persistence, `--biome` transient override, checked Toolbar & Overflow Biome menu + `Cmd+B`).
- `app/canvas/CordGeometry.{h,cpp}` (64-unit spatial-bucket crossings & occlusions, deterministic layering, incremental drag updates) and `app/canvas/CanvasBiome.h`.
- `app/canvas/YuiStampCache.{h,cpp}` (embedded `TubaRigYui`, `2^(k/4)` zoom buckets, 32 MB / 512 LRU), `app/ui/yui/{drafting,biome_sheet}.yui`, `app/canvas/DraftingBiome.{h,cpp}`, untouched PD fast path in `Canvas.{h,cpp}`, non-PD opaque backing / HC fixes in `RigEditor.cpp` and `BindingEditor.cpp`.
- `just yui-verify` / `just yui-render`, `scripts/biome-bench.sh`, `tests/BiomeGeometryTests.cpp`, extended `tests/AccessibilityTests.cpp`.

**Checked.** `just build`, `just yui-verify`, full `just test`, and `just rtsan` all pass. 16/19 PD captures byte-identical to Step 0 (only live-animated Visuals bell differs). Embedded-only and missing/broken/compile fallbacks verified.
- `canvas-fps` (Debug, 5 s, `--no-audio`, 60 fps): 20-box Rig `1.09 ms` (PD `1.14 ms`), Dense Rig `4.30 ms` (PD `4.44 ms`), Dense Bindings `5.62 ms` (PD `5.74 ms`), Dense Visuals `3.35 ms` (PD `4.03 ms`); continuous zoom sweep 0 misses on Rig20/DenseRig/DenseBind (`4.32 ms` / `5.71 ms`).

**Try.** `just run`, click `Biome` (or `Cmd+B`) and switch between PD and Drafting across Light, Dark, and High Contrast.

**Gotchas.**
- Live drag/rewire/audio playback manual checks still pending human smoke test.
- The first benchmark run before `--zoom 1` was added briefly shifted `ui-zoom.txt` (restored to `1.000`).

## Biomes Step 3A: Underpass — 2026-12-26

**Built.**
- Enabled `underpass` in `app/ui/BiomeData.h`; authored `app/ui/yui/underpass.yui` and added Underpass row to `biome_sheet.yui`.
- Implemented `app/canvas/UnderpassBiome.{h,cpp}`: raised bevelled faces, baked directional contact/cast shadows capped at `2z`, machined socket collars with crisp Dark rims, symmetric 3-band Liang–Barsky pass-under cable fades, bright entry/exit plug sleeves, cased crossings, lifted traced paths, geometry-only HC.
- Factored shared paint helpers into `app/canvas/BiomePaint.h` and `createCanvasBiome` into `app/canvas/CanvasBiome.cpp`. Updated `scripts/biome-bench.sh` to use per-run scratch `CFFIXED_USER_HOME`. Updated `tests/AccessibilityTests.cpp`.

**Checked.** `just build`, `just yui-verify`, full `just test`, and `just rtsan` all pass. Embedded-only and `TUBARIG_YUI_BREAK` native fallbacks verified. 19 Retina PNGs captured in `build/biome-evidence/step3a-underpass/`.
- `canvas-fps` (Debug, 5 s, `--no-audio`, 60 fps, 0 cache misses incl. continuous zoom sweep): 20-box Rig gate `1.06 ms` (PD `1.16 ms`), Dense Rig `4.32 ms` (PD `4.48 ms`), Dense Bindings `6.00 ms` (`5.80 ms` sweep; PD `5.79 ms`), Dense Visuals `3.33 ms` (PD `4.02 ms`).

**Try.** `just run`, `Cmd+B` → Underpass across Light, Dark, and High Contrast.

**Gotchas.**
- Optional recess line under cables left out to preserve Dense Bindings headroom.
- Live drag/rewire/audio playback manual checks still pending human smoke test.

## Biomes Step 3B: Drafting polish, Cut Paper, and Night Garden — 2026-12-26

**Built.**
- Applied Codex's Drafting peer-review fixes (shortened crowded-fan stems, local casing over latency ticks, `nearestVisible` faded/drop-check placement, `masksFit()` >30-port native fallback, unified `CordPass` envelopes, suppressed top-left L over inlet tabs).
- Added Cut Paper, Night Garden, and Loom palettes + `PaperCategory` classifier in `app/ui/BiomeData.h`, and side-effect-free `biome::colorsFor(Id, theme::Mode)` in `app/ui/Biome.{h,cpp}`.
- Implemented **Cut Paper** (`cut_paper.yui`, `CutPaperBiome.{h,cpp}`: category silhouettes, flat backing, notched slot ports, diamond mod punch, HC lower edge strip, neutral Visuals) and **Night Garden** (`night_garden.yui`, `NightGardenBiome.{h,cpp}`: asymmetric specimen labels, bud & seed sockets, daylight herbarium Light theme, restrained Dark accents, smoothstep tapered stem flares, sparse 192-unit tile, muted Visuals, geometry-only HC).
- Extended `YuiStampCache::Key` (`Kind` + packed `faceFlags`), `biome_sheet.yui`, `tests/AccessibilityTests.cpp` (5 non-PD HC checks, ordinary palette readability, `PaperCategory`), and logged YUP `quadTo` endpoint-first order in `YUP_UPSTREAM.md`.

**Checked.** `just build`, `just yui-verify`, full `just test`, and `just rtsan` all pass; native fallbacks verified; 19 PNGs each in `build/biome-evidence/step3b-{cut-paper,night-garden,drafting}/`.
- `canvas-fps` (Debug, 5 s, `--no-audio`, 60 fps): Rig20 formal gate Cut Paper `1.01 ms` / Night Garden `1.10 ms`; Dense Rig `4.26 / 4.34 ms`; Dense Bindings `5.68 / 5.62 ms`; Dense Visuals `3.28 / 3.33 ms`.

**Try.** `just run`, `Cmd+B` → Cut Paper (notice role silhouettes in Bindings) and Night Garden (compare Light herbarium ink vs Dark).

**Gotchas.**
- YUP `quadTo` takes endpoint before control point (`YUP_UPSTREAM.md`).
- `CordPass` caches fan/pitch tables on `CordGeometry::rebuildCount()`.

## Biomes Step 3C: Loom and polyline route provider — 2026-12-27

**Built.**
- Extended `app/canvas/CordGeometry.{h,cpp}` with `CordRouteProvider` polylines (`RoutePoint`, `CordRoute`, `RouteSample`, `PendingWire`), spatial-bucket segment crossings & merged arc-length occlusions, `nearestCord()` (0.35 px tie band + shared-socket tie collection), `cordsTouching()`, and `sampleAtDistance()`. GUI adapters moved to `CanvasGeometry.cpp`.
- Implemented deterministic `app/canvas/LoomRouter.{h,cpp}` (shared-outlet ribbon bundling, 5/6/6/5 distinct corridors on `dense_bindings` right fan) and `tests/LoomRouterTests.cpp`.
- Authored `app/ui/yui/loom.yui` (shuttle bevels, end bars, stadium eyelets) + 5th row in `biome_sheet.yui`, and implemented `app/canvas/LoomBiome.{h,cpp}` (continuous arc-length dash phase, mitred doubled rails, low-zoom width cap < lane pitch, local crossings only, perpendicular latency ticks, lifted strand + departure chevron + endpoint rings, routed drag preview, native fallback).
- Wired `app/canvas/Canvas.{h,cpp}` to sync routed geometry before hit tests, open a keyboard/pointer strand chooser `PopupMenu` on shared-socket clicks (`chooseStrand`), restrict box drops to one nearest strand per ribbon (`oneStrandPerRibbon`), and paint routed wire previews (`OverlayState::wireRoute`). PD fast path untouched. Enabled `loom` in `BiomeData.h` and `CanvasBiome.cpp`; updated `tests/AccessibilityTests.cpp` and `scripts/biome-bench.sh` (all 6 biomes).

**Checked.** `just build`, `just yui-verify`, full `just test`, and `just rtsan` all pass. 66/66 individual strand picks across `z = 0.55/1.0/1.8`; Debug drag rebuild median `1.33 ms` (SplitAxes) / `0.59 ms` (single target). 16/19 PD captures byte-identical to Step 0; `TUBARIG_YUI_BREAK=compile` fallback verified (`60 fps`, `6.41 ms` Dense Bindings). 19 PNGs in `build/biome-evidence/step3c-loom/`.
- `canvas-fps` (Debug, 5 s, `--no-audio`, 60 fps, 0 misses/evictions across all 48 runs): Rig20 formal gate Loom `1.02 ms`; matrix: Rig20 `1.50 ms`, Dense Rig `4.28 ms` (`1.22 ms` rebuild), Dense Bindings `5.77 ms` (`2.45 ms` rebuild, 28 bundled, 558 segments, 282 crossings), Dense Visuals `3.43 ms`.

**Try.** `just run`, `Cmd+B` → Loom, open Bindings (`Stick right → SplitAxes` fans into 4 parallel ribbons; click near a shared outlet for the strand chooser).

**Gotchas.**
- Trunk obstacle avoidance does not bend post-departure branches around nearby boxes (cosmetic stub on `edge_cases` Gain → Overdrive behind LFO JB).
- Live mouse/audio playback checks remain pending human smoke test.

## Biomes Step 4: responsive YUI Biome Gallery and docs — 2026-12-27

**Built.**
- `app/ui/yui/biome_gallery.yui`, `app/ui/BiomeGalleryLayout.h` (pure `yup_core`), and `app/ui/BiomeGalleryWindow.{h,cpp}`: owned top-level window with YUI chrome + native fallback, responsive 3/2/1-column card grid, keyboard navigation, and live miniature previews rendered via `Canvas::setBiomeOverride` inside `YuiStampCache::PrivateScope` so live canvas stamps are never evicted.
- Wired `"Biome Gallery…"` in `app/Main.cpp`'s `Biome` menu, appearance refresh hooks, and non-persisting `--biome-gallery` / `--size WIDTHxHEIGHT` CLI flags (+ gallery `--snapshot` support). Registered `biome_gallery.yui` in `CMakeLists.txt` and `justfile` (`yui-verify` / `yui-render`).
- Added `BiomeGallery.WindowSizeAndResponsiveGrid` in `tests/AccessibilityTests.cpp` and musician + developer docs in `docs/BIOMES.md`.

**Checked.** `just build`, `just yui-verify`, full `just test`, `just rtsan`, and `just canvas-fps 5 --no-audio` (60.0 fps, 1.13 ms mean) all pass. Captured and visually verified all 6 Gallery PNGs (`light`, `dark`, `hc`, `dark_2col`, `dark_1col`, `TUBARIG_YUI_BREAK=compile` fallback) in `build/biome-evidence/step4-gallery/` with zero YUP assertions.

**Try.** `just run`, `Cmd+B` → `Biome Gallery…`, resize across 3/2/1 columns, compare all 6 biomes live across Light, Dark, and High Contrast, and test `Return to PD`.

**Gotchas.**
- `yup::Component` defaults to opaque; non-painting containers (`Area`) and components with transparent focus margins (`Card`, `Button`) must call `setOpaque (false)` to avoid `yup_Component.cpp:1879` assertions.
- Live interactive drag/rewire/audio playback manual smoke test remains for the human (`just run`).

## Biomes Step 5A: LoomRouter clearance polish and HUD biome specs — 2026-12-27

**Built.**
- `app/canvas/LoomRouter.{h,cpp}`: widened obstacle clearance (`clearanceX = 10`, `clearanceY = 6`) and search offsets (`0, ±12, ±24, ±36, ±48 u`), two-pass `Obstacles` (`padded` vs `solid`) minimizing `(hiddenTrunks, clearanceViolations)` with nearest-offset left-before-right ties so obstructed banks stay bundled underneath boxes instead of collapsing to straight diagonals, and expanded incremental dirty-check pad to cover the full search range + clearance halo.
- `tests/LoomRouterTests.cpp`: updated trunk-only intra-bundle crossing check, updated `ShiftWholeBankAndRestore` for bundled pass-under routing, and added `ClearanceAtSearchLimit`.
- Authored Step 5B design spec for 3 Game/FUI biomes (**Mecha HUD**, **Cyberdeck**, **Callout**) in `build/biome-evidence/step5-codex-hud-specs.md` (untracked).

**Checked.** `just build`, focused `LoomRouter.*:BiomeGeometry.*:Biome.*` (16/16), full `just test` (294.22 s, 100% pass), and `just rtsan` (61.30 s, 100% pass + all 26 RTSan renders) all pass. Visually verified 6 updated captures (`bindings`, `rig`, `edge_cases` in Dark + Light) in `build/biome-evidence/step5a-loom-polish/` against Step 3C.

**Try.** `just run`, `Cmd+B` → Loom, open dense Bindings (`SubdivMap 1/8` stays bundled along the left of the `Target *.subdiv` stack) and drag a box across the right fan to watch lanes shift together and route underneath when fully blocked.

**Gotchas.**
- Independent branches can cross after leaving their bundles on dense patches (3 new post-branch crossings where banks now stay bundled instead of collapsing straight).

## Biomes Step 5B: HUD box-metrics/fonts, Mecha HUD, Cyberdeck, Callout, and 3×3 Gallery — 2026-12-27

**Built.**
- Extended `app/canvas/CanvasBiome.h` (`BoxMetrics`, `BoxTypography`, `LabelRun`, `BoxLayout`, `boxMetrics()`, `boxTypography()`) and `app/canvas/Canvas.{h,cpp}` (GUI-thread cached system-font resolution with theme fallback, per-content `BoxLayout` cache, `syncBiomeIfNeeded()`, shared `variantBounds()`, HUD `describeBiome()` font diagnostics) while keeping PD and the 5 legacy non-PD biomes on their exact `20 u` / `0.6 em` JetBrains Mono paths. Updated `app/editor/BindingEditor.cpp` `learnSpot()` to use `canvas.getBoxHeight()` and added `LoomRouter.TallHudBoxes` in `tests/LoomRouterTests.cpp`.
- Added 3 Game/FUI biomes with YUI stamps, full native fallbacks, Light/Dark/HC palettes (HC primary labels `18.66:1`), and rows 6–8 in `app/ui/yui/biome_sheet.yui`:
  - **Mecha HUD** (`mecha_hud.yui`, `MechaHudBiome.{h,cpp}`): `30 u`, `DIN Condensed Bold`, floating sight brackets, vernier ticks, clipped jack saddles, `LoomRouter` harness routing.
  - **Cyberdeck** (`cyberdeck.yui`, `CyberdeckBiome.{h,cpp}`): `28 u`, `Menlo Bold`, unequal chamfers, stepped left spine, status slots, recessed jacks, straight armored crossings.
  - **Callout** (`callout.yui`, `CalloutBiome.{h,cpp}`): `32 u`, `Futura Medium`, raised double-stepped header tabs, target-lock socket rings, straight precision leaders.
- Expanded `app/ui/BiomeData.h`, `app/ui/BiomeGalleryLayout.h`, `app/ui/BiomeGalleryWindow.cpp` (HUD-aware miniature spacing + `setBiomeOverride` before `fitDemo`, 3×3 grid), `app/Main.cpp`, `CMakeLists.txt`, `justfile`, `scripts/biome-bench.sh`, `tests/AccessibilityTests.cpp`, and `docs/BIOMES.md`.

**Checked.** `just build`, `just yui-verify` (10 `.yui` files), `just yui-render`, `just canvas-fps 5 --no-audio` (`60.0 fps`, `1.03 ms` mean, Loom), `just rtsan` (`100%` pass + all 26 renders), and full `just test` (only transient UDP `Link.StartStopSync` flake, passed immediately on re-run). PD byte-identity: `16/19` deterministic PNGs match Step 0 (`diff_non_vfx=0`). All 30 preview/gallery PNGs captured with `YUP Assertion count: 0` and visually inspected; primary fonts resolved (`DIN Condensed/Bold`, `Menlo/Bold`, `Futura/Medium`).
- 72-run 9-biome benchmark (`build/biome-evidence/step5b-bench.tsv`, `2 s/run`, `--no-audio`): `59.9–60.4 fps`, `0` evictions, `Rig20 < 2.0 ms` throughout. `5 s/run` confirmation (`step5b-bench-confirm.tsv`) for `underpass`/`cyberdeck`/`callout`: `60.0–60.1 fps`, `0` evictions, `23/24` with `0` misses (`callout rig20 sweep`: `1` `0.2 ms` miss).

**Try.** `just run`, `Cmd+B` → `Biome Gallery…` (3×3 grid of all 9 biomes), try **Mecha HUD**, **Cyberdeck**, and **Callout** across Light, Dark, and High Contrast (plus `Mecha HUD` in dense Bindings for bundled harness routing).

**Gotchas.**
- Taller HUD boxes (`28–32 u`) preserve saved model coordinates; dense patches may look tighter until the user spaces boxes out.
- Live interactive drag/rewire/audio playback smoke test remains for the human (`just run`).

## Biomes Step 6: CurveRouter, floating glass/gel biomes (Black Tide, Jellybean, Ion Kiln), and 3×4 Gallery — 2026-12-27

**Built.**
- `app/canvas/CurveRouter.{h,cpp}` and `tests/CurveRouterTests.cpp` (Codex): deterministic zero-`yup_gui` `CordRouteProvider` with `rope`, `liquidGlass`, and `pipe` modes (≤ 13/15/13 segments), monotonic arc lengths, `tickSample` averaged join tangents, shared-port rope fans, incremental `updateBoxes()`, and bidirectional `preview()`.
- `app/canvas/CanvasBiome.h` (`paintBoxShadows` batched whole-pass hook), `app/canvas/Canvas.{h,cpp}` (pre-box shadow call outside HC, HC-only `paintSolidFlashes` for `biome::isGlass`, and per-box `StyledText` + `lineHeight` shaping cache on HUD/glass labels), `app/ui/BiomeData.h` (`blackTide`, `jellybean`, `ionKiln`, `isGlass`, exact Light/Dark/HC palettes), `app/ui/BiomeGalleryLayout.h`, and `app/ui/BiomeGalleryWindow.cpp` (3×4 grid with compact glass demo patch & shadow-aware fit).
- `app/canvas/GlassBiome.{h,cpp}` and `app/canvas/{BlackTide,Jellybean,IonKiln}Biome.{h,cpp}` + `app/ui/yui/{black_tide,jellybean,ion_kiln}.yui` + rows 9–11 in `app/ui/yui/biome_sheet.yui` (`3000×15760` at 2×, under Metal's 16,384 px limit): 3-part YUI body stamps (`0.01–0.47 MB`), batched native `Graphics::setFeather` floating shadows (zero stamp VRAM), translucent pass-under cables with protected `0.84/0.94` text coat, native fallbacks, HC geometry-only (`18.66:1` primary labels).
- Updated `app/canvas/CanvasBiome.cpp`, `app/Main.cpp`, `CMakeLists.txt`, `justfile`, `scripts/biome-bench.sh`, `tests/AccessibilityTests.cpp`, and `docs/BIOMES.md`.

**Checked.** `just build` (zero warnings), `just yui-verify` (13 `.yui` files), `just yui-render`, `just canvas-fps 5 --no-audio` (`60.0 fps`, `0.53 ms` mean Callout), full `just test` (`299.70 s`, `100%` pass), and `just rtsan` (`59.76 s`, `100%` pass + all 26 renders). PD byte-identity: `17/19` deterministic PNGs match Step 0 (`diff_non_vfx=0`). All 42 preview/gallery captures have `YUP Assertion count: 0` and were visually inspected; primary fonts resolved (`Optima/Bold`, `Avenir Next/Demi Bold`, `DIN Alternate/Bold`).
- Post-`StyledText`-cache benchmark (`build/biome-evidence/step6b-bench-glass-opt.tsv`, Debug, `2 s/run`, `--no-audio`, `0` evictions, `0.01–0.47 MB`):
  - **Black Tide:** Rig20 `1.81 ms` (60.0 fps), Dense Rig `3.80 ms`, Dense Bindings `5.02 ms` (59.9 fps), Dense Visuals `2.99 ms`.
  - **Jellybean:** Rig20 `1.83 ms` (60.0 fps), Dense Rig `3.73 ms`, Dense Bindings `4.61 ms` (60.0 fps), Dense Visuals `2.99 ms`.
  - **Ion Kiln:** Rig20 `1.46 ms` (60.0 fps), Dense Rig `3.04 ms`, Dense Bindings `3.70 ms` (60.0 fps), Dense Visuals `2.51 ms`.

**Try.** `just run`, `Cmd+B` → `Biome Gallery…` (scroll to Row 4 of the 3×4 grid), try **Black Tide** (smoked glass + liquid-glass S-curves), **Jellybean** (glossy gel pills + candy ropes), and **Ion Kiln** (chamfered uranium glass + rounded neon pipes) across Light, Dark, and High Contrast.

**Gotchas.**
- Taller glass/gel boxes (`30–34 u`) can overlap on tight legacy layouts (saved positions are never rewritten).
- During continuous zoom sweep on Dense Bindings, Black Tide (`12.17 ms`, `53.6 fps`) and Jellybean (`12.07 ms`, `53.6 fps`) rebuild cached cord/shadow paths per frame in Debug; Release is far faster.
- Live interactive drag/rewire/strand-menu/audio smoke test remains for the human (`just run`).

## Pitch cords and pitch-tracked lowpasses — 2026-12-27

**Built.**
- Pitch is now a cord (the human's rule: anything that follows the pitch shows it, but works unwired). `engine/dsp/PitchSignal.h`: 0..1 = C0..C6, evenly in octaves, 0 = no note. `PortSpec::pitchInput()` / `pitchOutput()` / `envelopeInput()`, with the flags `pitch` and `replacesEngine`.
- **Pitch Tracker** has an `in` inlet (wired: an analyser of its own, shown under its box) and a `pitch` outlet (unwired: passes on the engine's note). It lost its trims and bypass, which did nothing.
- **Filter** (JB LPF, Dual-SVF, OTA, Sallen-Key): Pitch track (0–100 %), Track offset (−2..+6 oct, default +1), Glide (0–500 ms, 5 ms floor), and `env` and `pitch` inlets. Shared code: `lowpass::CutoffSource` in `LowpassShaping.h`. Pitch track 0 is bit-identical to a filter given no pitch at all.
- The other 21 variants that follow the pitch have a `pitch` inlet, their last one (`followsPitch()`; `EffectNode::processNode` puts the wired note in the analysis they already read).
- `edits::setVariant` moves a cord to the inlet of the same name, or removes it if the new variant has none (same undo step).

**Checked.** `just build`; every `just test` and `just rtsan` test and all 27 RTSan renders pass (run as parallel shards, the timing-sensitive tests alone); swap-test and edit-test at 32/64/128, replay-test and canvas-fps pass. New: `tests/PitchTrackingTests.cpp`, fixture `pitch_tracking.tubarig.json`.

**Try.** Load `tests/fixtures/rigs/pitch_tracking.tubarig.json`, or wire Input → Pitch Tracker → the last inlet of a Filter JB LPF, Pitch track 100 %. A scale keeps the same tone on every note instead of getting duller going up; Track offset 1.58 with Resonance up sings the 3rd harmonic; Glide 150 ms slides like an acid bass.

**Gotchas.**
- A pitch inlet never sums or fades: the last cord wired wins, and no note on it holds the last one.
- Only the pitch comes from the cord. Playing state, envelope and onsets stay the engine's, so an Octaver's gate still follows the main Input.
- `AudioPorts::maxPorts` is 4 and Filter now uses all four inlets.
- Rig fixtures must be schema v1 (a preset test checks), where an Env Follower only keeps its inlet cord with `source` 1 (migration v11 removes it otherwise).

## Sampler Roll on the shared note lengths — 2026-12-27

**Built.** Sampler's `roll` had a list of its own (Off, 1/4, 1/8, …), so SubdivMap's index picked other lengths there than on every `subdiv`. It now has the 19 lengths of `engine/core/Subdivision.h`, then Off (19, the default): dotted, quintuplet and bar rolls too. Rig v13 (`rig_v12_to_v13.cpp`) converts saved Rolls, same lengths.

**Checked.** `just build`; every `just test` and `just rtsan` test and all 27 RTSan renders pass (parallel shards). New: `Sampler.RollPlaysTheLengthASubdivParamWouldAtEveryIndex`, `Sampler.RollMigratesToTheSharedNoteLengths`.

**Try.** DPad → SubdivMap → Targets on a Sampler's roll and a Stutter's subdiv: hold a pad and press D-pad up-left; both play dotted eighths.

**Gotchas.**
- Bindings aren't migrated: one that sent `roll` 0 for Off, or 1–6 from the old list, needs new numbers (Off is 19). An index from SubdivMap or Subdivision is right as it is.
- A new param that takes a note length uses `subdivisionChoices` (extra choices go after it), so indices mean the same everywhere.

## Edge scrolling, Markdown copy, ToVisuals jumps, tracker values — 2026-12-27

**Built.**
- Dragging boxes or a cord to a canvas edge scrolls it (`arrange::EdgeScroll`: a 32 px zone, faster further out and past the edge; `Canvas::tickAutoScroll`). Selection bands and palette drags don't scroll.
- Cmd+C puts one name on the clipboard in backticks, several in a fenced block after a newline (`app/canvas/CopyText.h`).
- Right-clicking a ToVisuals or FromBindings shows the block(s) of the same name on the other canvas, selected and flashing; without one, the box's menu says so.
- A Pitch Tracker's note, frequency, confidence and envelope are in the Inspector; only the onset square stays beside its box.

**Checked.** `just build`; every `just test` and `just rtsan` test and all 27 RTSan renders pass (parallel shards); canvas-fps passes. By hand in a scratch copy (`--no-audio`): box and cord drags, both clipboard forms, jumps both ways. The tracker's values weren't seen moving with live sound.

**Try.** Drag a box to the right edge and hold: the page moves on under it. Right-click a ToVisuals. Select a Pitch Tracker and play: the Inspector shows the note.

**Gotchas.**
- A drag that begins in an edge zone scrolls only once it goes nearer that edge.
- The toolbar's status text is hidden when the window is narrow (1280): don't rely on `flash (text)` alone for an answer to a click.
- A scratch home with no `view-state.txt` opened with the Rig's boxes out of view (not investigated): write one (`rig single 60 60 60 60 60 60 0 0 0 0 0 0`).

## Biome arrows, smooth cables and glass polish — 2026-12-27

**Built.**
- The Biome button steps like View: left third previous, right third next, middle the menu (`StepButton` in `app/Main.cpp`, shared with View; `biome::neighbour`).
- Cables of the three glass biomes are drawn as true curves: `RoutePoint::tangent` and `app/canvas/RouteCurve.h` give one cubic per chord. Chords (up to 40, within 0.3 u) are still what clicks, crossings and occlusions use.
- **Black Tide:** `filament` routes after medusa tentacles (vertical ends, a sway taken from a canvas-wide current, siblings hanging at different lengths), tapered cores, fine strands beside long audio cables, small glow beads, marine-snow floor, softer glass. **Jellybean:** curved gloss, softer foot, candy stripes only close up. **Ion Kiln:** pipes of one socket run side by side, furnace glow, highlight inside the rim.
- Cables sharing a socket no longer cut gaps into each other next to it.

**Checked.** `just build`, `just yui-verify`, every `just test` and `just rtsan` test and all 27 RTSan renders pass (parallel shards), canvas-fps passes. Arrows clicked by hand in a scratch copy, in both directions and round the ends. PD Bindings captures match Step 0; the Rig ones differ only by the later pitch inlets and tracker values. Debug paint (ms: Rig20 / Dense Rig / Bindings / Visuals): Black Tide `1.79 / 4.94 / 6.75 / 3.29`, Jellybean `1.68 / 4.27 / 5.73 / 3.17`, Ion Kiln `1.41 / 3.24 / 4.59 / 2.62`, all about 60 fps.

**Try.** `just run` in a wide window: click `<` and `>` on the Biome button. In Black Tide, zoom in on a long cable (no corners), then drag a box: its cables sway as it moves.

**Gotchas.**
- Continuous zoom on the 64-box Bindings is slower than in Step 6 in Debug: Black Tide `42 fps` (was 53.6), Jellybean `46.7` (was 53.6). Cord paths are rebuilt each zoom frame; fewer chords barely helped, and label shaping costs about as much.
- `Path::cubicTo` takes its controls first, `quadTo` its end first: swapped, curves look faceted.
- The Biome button still moves into `>>` in windows narrower than about 1750, where there are no arrows.
- One arrow click of the first run seemed to be skipped; 21 more, some in quick succession, all counted. Not explained.

## Biomes Step 7: animated, zoom-emergent living biomes (Mossgrove, Sporeglow, Clearwater) and 3×5 Gallery — 2026-12-27

**Built.**
- **Assets & spec** (Codex `gpt-6.3-astra` high, commit `cb861c2`): `app/ui/yui/{mossgrove,sporeglow,clearwater,biome_sheet_living}.yui` (separate sheet to stay under Metal's 16,384 px limit; `3360×10256` at 2×; 3-part bodies matching to ≤1 RGB level) and `build/biome-evidence/step7-living/step7-codex-living-specs.md`.
- **Animation & routing** (Claude Opus): `BiomeFrame::timeSeconds` and `CanvasBiome::isAnimated()` (`app/canvas/CanvasBiome.h`); throttled ~30 Hz `FrameAttachment` clock in `app/canvas/Canvas.{h,cpp}` (wraps mod 3600 s; frozen when hidden, in `Reduce Motion`, in `High Contrast`, in Gallery previews, or under `--snapshot` via `Canvas::freezeBiomeAnimation()`); `CurveRouter::Mode::{vine,hypha,stream}` (`app/canvas/CurveRouter.{h,cpp}`, zero `yup_gui`).
- **Renderers** (Claude Opus): `app/canvas/LivingBiome.{h,cpp}` shared base (3-part YUI stamps with separate `mx`/`my`, 4-tier zoom-emergent LOD `0..3` with smooth `F1/F2/F3` bands `[0.75, 0.90]`, `[1.35, 1.55]`, `[2.20, 2.50]`, batched floor shadows, `RouteCurve` cable walks, native fallbacks, Visuals-quiet mode, solid geometry-only HC) plus:
  - **Mossgrove** (`mossgrove`, Forest, `Georgia/Bold`, `34 u`): mossy bark slabs, sprouting foliage, canopy sun-dapple floor with bent twigs/leaf veins/dew, climbing vine cables with alternating leaves, drifting golden pollen.
  - **Sporeglow** (`sporeglow`, Mushroom, `Trebuchet MS/Bold`, `34 u`): bioluminescent fungal capsules, spotted toadstools & gill striations, mycelial floor web with glowing spore tip rings, undulating hyphae with forked wisps/cyan nodules, drifting spores.
  - **Clearwater** (`clearwater`, Water, `Avenir Next/Demi Bold`, `34 u`): translucent meniscus droplet glass (`0.84`/`0.94` protected text coat), hanging surface-tension droplets, diagonal sunbeams & staggered caustic lattice floor, flowing stream cables with foam lenses/wakes, rising hollow bubbles.
- **Wiring, tests & docs** (Claude Sonnet): `app/ui/BiomeData.h` (indices 12–14, `isLiving`, `solidHcFlashes`; `isGlass` includes Clearwater), `app/canvas/CanvasBiome.cpp`, `app/ui/BiomeGalleryLayout.h`, `app/ui/BiomeGalleryWindow.cpp` (3×5 grid), `CMakeLists.txt`, `justfile` (`yui-verify`/`yui-render`), `scripts/biome-bench.sh`, `app/Main.cpp`, `tests/AccessibilityTests.cpp` (15 biomes, readability, Clearwater coat), `tests/CurveRouterTests.cpp` (all 6 modes), `docs/BIOMES.md`, and `YUP_UPSTREAM.md` (additive-blend coverage note).

**Checked.** `just configure`, `just build` (zero warnings), `just yui-verify` (17 `.yui` files), `just yui-render`, `just canvas-fps 5 --no-audio` (`60.0 fps`, `0.59 ms` mean), full `just test` (100% pass), and `just rtsan` (100% pass + all 27 renders). All 9 `TUBARIG_YUI_BREAK=compile|missing|broken` fallbacks clean with zero assertions. PD `bindings_*.png` match `step6b-pd-check` byte-for-byte (Rig differs only from later pitch-cord/tracker commits). Visual matrix (`19×3`), `--zoom 2.6` macro close-ups, and 3×5 Gallery captures inspected and peer-reviewed by Codex (`SHIP`, zero blocking defects) in `build/biome-evidence/step7-living/`.
- Benchmark (`build/biome-evidence/step7-living/bench.tsv`, Debug, `3 s/run`, `--no-audio`, `0` evictions, `0.01 MB` zoom-1 / `0.16–0.19 MB` sweep, all primary fonts resolved):
  - **Mossgrove:** Rig20 `2.77 ms` · Dense Rig `4.68 ms` · Dense Bindings `5.66 ms` (60.2 fps; sweep `55.8 fps`) · Dense Visuals `3.47 ms`.
  - **Sporeglow:** Rig20 `2.19 ms` · Dense Rig `4.18 ms` · Dense Bindings `5.10 ms` (60.0 fps; sweep `58.6 fps`) · Dense Visuals `3.24 ms`.
  - **Clearwater:** Rig20 `2.31 ms` · Dense Rig `4.17 ms` · Dense Bindings `5.16 ms` (60.0 fps; sweep `57.1 fps`) · Dense Visuals `3.27 ms`.
  - **PD:** Rig20 `1.54 ms` · Dense Rig `4.33 ms` · Dense Bindings `5.83 ms` (60.0 fps; sweep `60.0 fps`) · Dense Visuals `4.00 ms`.

**Try.** `just run`, `Cmd+B` → `Biome Gallery…` (Row 5 of the 3×5 grid), try **Mossgrove**, **Sporeglow**, and **Clearwater** across Light, Dark, and High Contrast, and zoom past `1.35` and `2.2` to watch veins, gills, filaments, caustics, and dew/bubbles emerge.

**Gotchas.**
- Idle animated canvases repaint at ~30 Hz (~30% of one core in Debug); pauses automatically when hidden, in Reduce Motion, or in High Contrast.
- Never append rows to `app/ui/yui/biome_sheet.yui` (`3000×15760`, near Metal's 16,384 px limit); use `biome_sheet_living.yui` for new sheets.
- Optional future polish noted by Codex: chunkier moss silhouette, richer mid-zoom landscape depth, and bluer violet for Sporeglow modulation.

## Biomes Step 7B: living ecology — generative ornaments, lifecycles, space-aware vine leaves & critters — 2026-12-27

**Built.**
- **YUI gating & spec** (Codex `gpt-6.3-astra` high): moved fixed corner leaves/toadstools/teardrops in `app/ui/yui/{mossgrove,sporeglow,clearwater}.yui` behind `sheet == true` (keeping live bark/moss/crust/meniscus intact; `biome_sheet_living.yui` unchanged and pixel-identical across all 117 instances), plus `build/biome-evidence/step7b-ecology/step7b-codex-ecology-spec.md`.
- **Ecology engine** (Claude Opus): `app/canvas/LivingEcology.{h,cpp}` (zero `yup_gui`, pure deterministic functions of patch + view + clock, seamless mod-3600 periods, `t = 0` rest pose):
  - `generateBoxSites`: stratified-jittered full-width `[7, W - 7]` placement per box (`box.id` seed), scaling count with width, clearing ports (`>= 6 u`), siblings (`>= 11 u`), text band `y ∈ [5, 30]`, selection tabs, and Mossgrove root curls.
  - Lifecycles: **Clearwater** condensation → calm convex bead (`~80%`) → brief necking (`5.1%`, `[0.80, 0.85)`) → falling drop → 2-ring splash ripple (all lower drops calm at `t = 0`, obstacle-shortened/gated falls); **Sporeglow** pin → grow → mature glow (perchable) → lean → downward tumble + 8-spore puff; **Mossgrove** bud → unfurl → sway → warm/loosen → fluttering S-sway drift down toward the bottom of the visible canvas.
  - Critters (`updateCritter`, 12-slot particle ring, Koi spine history): **Woodland Squirrel** (Mossgrove — scampers along clear vines, chases fallen leaves + pollen burst), **Bioluminescent Luna Moth** (Sporeglow — swoops around hyphae, perches on mature caps / circles tumbling ones + spore sparkles), **Sunlit Koi Fish** (Clearwater — undulating S-wave glide avoiding boxes, darts to boop condensation ripples + rising bubbles).
- **Renderers & cable foliage** (Claude Opus): `app/canvas/LivingBiome.{h,cpp}` (`Sprout::clearance` capped at 54 u, widened 28 u culling, `paintBackgroundLife` before cords, `paintBoxOrnaments` before states/ports), `app/canvas/{Mossgrove,Sporeglow,Clearwater}Biome.{h,cpp}` (all ornament variants, close/macro details, critters, and Mossgrove cable leaves gated to `z >= 1.35` scaling `5.5 u → 16–22 u` with open clearance, companion sprays at `clearance >= 24 u && z >= 1.8`, veins at `z >= 2.2`). HC omits all ecology; Visuals keeps quiet attached `F1` rest forms only.
- **Tests & docs** (Claude Sonnet): `tests/LivingEcologyTests.cpp` (6 headless tests including width/port clearance, 5% necking, tumble/flutter, 15-min critter sim, empty/NaN views) and new Ecology section in `docs/BIOMES.md`.

**Checked.** `just configure`, `just build` (zero warnings), `just yui-verify`, `just yui-render`, `just canvas-fps 5 --no-audio`, full `just test` (100% pass incl. `LivingEcology.*` in ~170 ms), and `just rtsan` (100% pass + all 27 renders). All 3 `TUBARIG_YUI_BREAK=compile` fallbacks clean (zero assertions, no doubled corner ornaments). Dark/Light/HC, `1.8`/`2.6` close-ups, `dense_bindings`, `visuals`, and 3×5 Gallery captures inspected and peer-reviewed by Codex (`SHIP`, zero blockers) in `build/biome-evidence/step7b-ecology/`.
- Benchmark (`build/biome-evidence/step7b-ecology/bench.tsv`, Debug, `3 s/run`, `--no-audio`, `0` evictions, `0.01–0.19 MB` stamps): Rig20 holds `60.0 / 60.0 / 59.9 fps` (`3.46 / 3.09 / 2.98 ms`); Dense Rig `59.2 / 54.8 / 60.0 fps`; Dense Bindings `47.8 / 42.7 / 56.5 fps` (zoom 1) / `42.7 / 41.3 / 47.9 fps` (sweep); PD `60.0 fps` across all runs.

**Try.** `just run`, switch to **Mossgrove**, **Sporeglow**, or **Clearwater**, watch each box's unique ornaments grow, detach, drip, or flutter down while the Squirrel, Luna Moth, or Koi explores around your patch; zoom past `1.35` and `2.2` in Mossgrove to watch cable leaves expand into open space.

**Gotchas.**
- Panning while a leaf chase is underway can jump the squirrel if the visible bottom shifts by ≥32 u and triggers a plan rebuild.
- On very sparse 4-box patches, moth perch targets can sit beyond its detour reach from home.
- Codex noted the Gallery miniature's squirrel sits partly under a cable (minor future nudge).
- Richer per-box native ecology lowers Debug `dense_bindings` FPS (`42.7–56.5 fps`); Release builds are substantially faster.

## Visuals canvas full biome rendering — 2026-12-28

**Built.** Removed `canvas.setVisualsMode (document.isVisuals())` from `app/editor/BindingEditor.cpp` so the Visuals canvas renders every biome at full fidelity and animation alongside Rig and Bindings (restoring Mecha HUD's grid, floor motifs across all biomes, full LOD, particles, generative ornament lifecycles, cable leaves, and background critters). `BellPreview` lives in its own panel outside the canvas and is unaffected. Updated `docs/BIOMES.md`.

**Checked.** `just build` (zero warnings), `just yui-verify`, `just canvas-fps 5 --no-audio`, full `just test` (100% pass), and `just rtsan` (100% pass + all 27 renders). Visually confirmed `mecha-hud`, `mossgrove`, `sporeglow`, and `clearwater` in `--view visuals --zoom 1.0` Dark captures in `build/biome-evidence/step7b-ecology/visuals-fix/`: Mecha HUD grid and all three living floors, motes, ornaments, and critters render cleanly.

**Try.** `just run`, open Visuals view, and switch across **Mecha HUD**, **Mossgrove**, **Sporeglow**, and **Clearwater** — backgrounds and animation now match Rig and Bindings.

## Overhead-parallel and curved cable crossing cuts — 2026-12-28

**Built.** Replaced perpendicular `StrokeCap::Butt` crossing breaks across all 14 non-PD biomes (PD untouched) with exact GPU clip cutouts parallel to / curving with the overhead cable:
- Added symmetric `otherT` to `CordGeometry::Crossing` (`app/canvas/CordGeometry.{h,cpp}`), covered by new checks in `tests/BiomeGeometryTests.cpp` and `tests/CurveRouterTests.cpp`.
- Added shared `app/canvas/CrossingClip.h`: builds oriented rectangular ribbons for straight/polygonal overhead cords and smoothly flattened curved ribbons (≤ 2.5 px chords, `createStrokePolygon` fallback only on tight bends) for curved overhead cords, partitioned into AABB-disjoint masks (Even-Odd + opposite winding) so dense multi-way crossings never double-cancel.
- Updated all 10 non-PD renderers (Drafting, Underpass, Cut Paper, Night Garden, Cyberdeck, Callout, Loom, Mecha HUD, `GlassBiome`, `LivingBiome`): stroke layers clip cleanly at crossings (floor grids/caustics/sunbeams show through with no paper blotches); markers, ticks, drop checks, and ornaments stay crossing-free and unclipped; `GlassBiome` and `LivingBiome` cache `clipGroups` once per rebuild (and `LivingBiome::paintGlints` clips traveling glints along curved overhead edges). Cyberdeck and Callout now limit local upper paper casings to latency-tick crossings only.

**Checked.** `just build` (zero warnings), `just yui-verify`, `just canvas-fps 5 --no-audio`, full `just test` (only transient UDP `Link.StartStopSync` flake, passed immediately alone in 623 ms), and `just rtsan` (100% pass + all 27 renders). Visually inspected zoom `1.8`, `2.2` (Dark + HC), and `2.6` (Dark + Light) crossing captures across all 14 biomes in `build/biome-evidence/crossing-clip/` and `build/biome-evidence/step7c-crossings/captures/`.
- Benchmark (`build/biome-evidence/step7c-crossings/bench.tsv`, Debug, `3 s/run`, `--no-audio`, `0` evictions): all `rig20` & `dense_visuals` hold `60.0 fps`; `dense_bindings` zoom 1 holds `60.0 fps` on Drafting (`7.38 ms`), Loom (`7.39 ms`), Mecha HUD (`4.28 ms`), and Black Tide (`7.51 ms`), and `39.7–51.4 fps` on Sporeglow / Mossgrove / Clearwater (`PD` `60.0 fps`).

**Try.** `just run`, open dense Bindings or `edge_cases.tubarig.json` and zoom to `2.2–2.6` in **Black Tide**, **Clearwater**, **Mossgrove**, **Drafting**, or **Loom** — oblique and curved crossings now slice evenly parallel to the overhead cable.

## Biomes Step 7D: six background critters (glass & HUD biomes) — 2026-12-28

**Built.**
- **Spec** (Codex `gpt-6.3-astra` high): `build/biome-evidence/step7d-critters/step7d-codex-critters-spec.md` covering sizes, Light & Dark contrast-verified palettes, local-unit geometry, kinematics, landmark visits, particle bursts, LOD tiers (`f2`/`f3`), and `t = 0.0` rest poses.
- **Ecology & native painter** (Claude Opus):
  - `app/canvas/LivingEcology.{h,cpp}` (zero `yup_gui`, squirrel/moth/koi untouched): appended 6 `CritterKind` values, `motion`, pose fields (`pulse`, `arch`, `hop`, `wingOpen`, `lookAngle`, `blink`, `scanPhase`, `attention`), `dashLo`, exact `nameOf` seeds, cable-free home selection (with cached still pose at `t = 0.0`), explorer plan (crossing/box-corner visit + optional cable leg via `sampleAtDistance`), inchworm discrete-cycle Ω-arch crawl, and analytical particle bursts.
  - `app/canvas/BiomeCritters.{h,cpp}` (new): `BiomeCritterLayer` painting shadow → effects → animal clipped to the viewport with reusable scratch paths, exact Dark/Light palettes, `f2`/`f3` close/macro details, state/feather restoration, and `theme::mode() != theme::Mode::light`.
  - Wired `isAnimated() = true`, `viewport` recording in `paintSurface`, and background `critter.paint(...)` at the top of `paintCords` (before empty-run early-outs and cord-cache checks) in `GlassBiome.{h,cpp}` (**Black Tide** Bioluminescent Moon Jellyfish, **Jellybean** Confectionery Guinea Pig, **Ion Kiln** Molten-Glass Inchworm), `MechaHudBiome.{h,cpp}` (Tactical Scout Robot), `CyberdeckBiome.{h,cpp}` (Neon Cyber-Ladybug), and `CalloutBiome.{h,cpp}` (Companion Survey Drone).
- **Tests & docs** (Claude Sonnet): added 5 explorer tests to `tests/LivingEcologyTests.cpp` (15-min sim, deterministic `t = 0.0` rest & minute-wrap, spine bounds, degenerate/NaN inputs, motion attenuation; 11/11 `LivingEcology.*` pass in 289 ms) and documented the 6 critters and ~30 Hz animation expansion in `docs/BIOMES.md`.

**Checked.** `just configure`, `just build` (zero warnings), `just yui-verify`, full `just test` (100% pass, zero flakes), `just rtsan`, and `just canvas-fps 5 --no-audio` (`60.0 fps`, `1.62 ms` mean, `3.14 ms` max, `misses=0`, `evicted=0`, `cord-builds=0`). Captured 28 Retina snapshots (`1×`/`2.6×` Dark & Light for all 6 biomes, HC checks for `black-tide` & `cyberdeck`, Dark & Light 3×5 Galleries) in `build/biome-evidence/step7d-critters/captures/`; inspected directly and peer-reviewed by Codex (`gpt-6.3-astra` medium, no blocking defects).
- Benchmark (`build/biome-evidence/step7d-critters/bench.tsv`, Debug, `3 s/run`, `--no-audio`, `0` evictions, `cord-builds=0` on steady zoom-1): Rig20 holds `60.0–60.3 fps` (`0.96–1.80 ms`) across all 6 biomes (`black-tide 1.80`, `jellybean 1.57`, `ion-kiln 1.51`, `mecha-hud 0.96`, `cyberdeck 0.99`, `callout 1.02 ms`). Mecha HUD, Cyberdeck, and Callout hold `59.9–60.3 fps` across every fixture and sweep; Jellybean and Ion Kiln hold `60.0 fps` across all zoom-1 fixtures (`dense_bindings` sweep `41.7` / `54.3 fps`); Black Tide holds `53.3–60.3 fps` at zoom-1 (`dense_bindings` sweep `37.5 fps`); PD `60.0 fps` across all runs.

**Try.** `just run`, switch across **Black Tide**, **Jellybean**, **Ion Kiln**, **Mecha HUD**, **Cyberdeck**, and **Callout** (in Rig, Bindings, or Visuals view) and zoom past `1.35` and `2.2` to watch their micro-details, gaits, and landmark interactions. All 6 hide in High Contrast and pause at `t = 0.0` in Reduce Motion and Gallery previews.

**Gotchas.**
- Like the 3 living biomes, idle animated canvases repaint at ~30 Hz (paused automatically when hidden, in Reduce Motion, or in High Contrast).
- Static `--snapshot` captures show the `t = 0.0` open-space rest pose; occlusion behind cables/boxes is enforced by paint order (critter painted first in `paintCords` before cords, box shadows, and faces).
- Optional future polish noted by Codex: slightly plumper Ion Kiln inchworm at Gallery scale, and a tiny asymmetric antenna on Callout's survey drone so it reads less like a UI reticle.

## Biomes Step 7E: interactive critters, continuity, max-zoom follow & polish — 2026-12-28

**Built.**
- **Spec** (Codex `gpt-6.3-astra` high): `build/biome-evidence/step7e-critters-interactive/step7e-codex-spec.md` covering both approved Step 7D polish tweaks, 9 contrast-checked food items (`>= 6.9x` against every biome paper), 9 `sprintToFood`, 9 `eatFood`, and 18 geometry-aware `inspectBox`/`inspectCable` animations.
- **Core mechanics** (Claude Opus):
  - `app/canvas/LivingEcology.{h,cpp}` (zero `yup_gui`): added `CritterAction` (`roam`, `inspectBox`, `inspectCable`, `sprintToFood`, `eatFood`), action fields on `CritterPose`, `particles[16]`, 4-slot `foods` queue, `seedCritter()`, `dropCritterFood()`, `foodAge()`, `foodCentre()`, `critterTuning()`, and analytical `stepCriticallyDamped()`. Added dual obstacle-aware `inspectBox`/`inspectCable` visits (up to 2 per minute, preserving living ornament encounters outside holds), obstacle-avoiding sprint→eat→chain→roam feeding with `3600 s` wrap safety, and `phaseOffset` handoff so seeded/post-meal transitions have zero jump or fade blink.
  - `app/canvas/CanvasBiome.h` & all 9 critter renderers: added `CritterSnapshot` and `critterSnapshot()` / `placeCritterAt()` / `dropCritterFood()` virtuals wired through `BiomeCritterLayer` and `LivingBiome`.
  - `app/canvas/Canvas.{h,cpp}`: biome-switch position + uneaten-treat handoff in `syncBiome()`, empty-background click-to-feed in `mouseDown`/`mouseUp`, and max-zoom (`zoom >= 3.99`) critically-damped auto-scroll (`omega = 7.0`, bypassing the 30 Hz throttle while moving, paused immediately by manual scroll/pan/drag or zooming out) in `tickBiomeAnimation()`.
- **Polish & painters** (Claude Opus):
  - **Ion Kiln** inchworm plumper rings `(1.95, 2.55)` / head `(3.0, 3.0)` with stronger rims (nose `spine[7]` updated to `head + 3k`); **Callout** survey drone asymmetric upper-right telemetry mast, glowing cyan beacon tip, and `f2` strut/collar.
  - Shared zero-allocation `critterfx` food and action-aware particle glyph painter in `app/canvas/BiomeCritters.{h,cpp}` reused across all 9 critters (`Acorn`, `Nectar Spore-Drop`, `Koi Pellet`, `Bioluminescent Plankton Cluster`, `Mini Baby Carrot`, `Molten Glass Ember Bead`, `Micro Energy Cell`, `Micro Data-Chip Wafer`, `Calibration Prism`), plus all 9 sprint, 9 eating, and 18 box/cable inspection animations and overlays across `BiomeCritters.{h,cpp}` and `{Mossgrove,Sporeglow,Clearwater}Biome.cpp`.
- **Tests & docs** (Claude Sonnet): raised `particlesSane` cap to 16 and added 4 tests across all 9 critters (`SeededBiomeSwitchContinuity`, `ClickToFeedFullLifecycle`, `ObjectAndCableInspections`, `CriticallyDampedSpring`; 15/15 `LivingEcology.*` pass in 0.65 s) in `tests/LivingEcologyTests.cpp`, plus new Interactive critters section in `docs/BIOMES.md`.

**Checked.** `just build` (zero warnings), `just yui-verify`, full `just test` (100% pass, zero flakes), `just rtsan`, and `just canvas-fps 5 --no-audio` (`60.0 fps`, `0.65 ms` mean, `0.70 ms` max, `misses=0`, `evicted=0`, `biome=callout`). Captured 12 Retina snapshots (`ion-kiln`/`callout` `1×` & `2.6×` Dark/Light + HC, Dark & Light 3×5 Galleries) in `build/biome-evidence/step7e-critters-interactive/captures/`; inspected directly (critters hidden in HC, polish tweaks unmistakable at `2.6×` and Gallery scale) and approved by Codex (`gpt-6.3-astra` medium, no blocking defects).
- Benchmark (`build/biome-evidence/step7e-critters-interactive/bench.tsv`, Debug, `3 s/run`, `--no-audio`, `0` evictions, `cord-builds=0` on steady zoom-1): Callout `59.9–60.3 fps` across every fixture and sweep (`Rig20 1.07 ms`); Ion Kiln `59.9–60.0 fps` on dense zoom-1 (`Rig20 1.83 ms`, initial overlap with snapshot run caused a one-time 985 ms gap); Black Tide `59.9–60.0 fps` zoom-1 (`Rig20 2.22 ms`); Mossgrove `59.5–60.0 fps` on `rig20`/`dense_rig`/`dense_visuals` (`dense_bindings 45.6 fps`); PD `59.9–60.2 fps` everywhere.

**Try.** `just run`, click empty background in any of the 9 critter biomes to drop biome-specific food and watch the sprint + eating animation (click multiple times to queue up to 4 treats). Watch critters pause to inspect box edges and cables, switch biomes while a critter is visible to see it hand off in place, and zoom all the way to `4×` on a critter to watch the canvas smoothly follow it near the edges.

**Gotchas.**
- Static `--snapshot` captures freeze at `t = 0.0` (calm resting pose, no food or actions); food, sprints, eating, and inspections are verified in headless simulation/unit tests and live interaction.
- In `ObjectAndCableInspections`, some homes on a sparse patch only see box or cable inspections unless varied across homes; the test seeds 8 homes to exercise both for all 9 kinds.
- Living critters can now paint (still, without shed leaves/caps) on flagged Visuals canvases per spec; unrelated to active app mode since Visuals view runs full fidelity.
- Deferred minor items noted during Step 3/review: inchworm sprint arch uses `5.2` (vs `5.7` in spec); koi box inspection omits the tiny secondary body wave; Codex noted Dark Gallery inchworm segment separation and Light Gallery drone beacon could be subtly crisper if revisited later.

## Layer presses and SousaFX's ABXY layers — 2026-12-28

Start of rebuilding SousaFX's bindings and effects from `~/Documents/SousaFX-rnbo-docs/docs/bindings.md` (checked out at an older commit on purpose).

**Built.**
- **Layer** takes a button (Gates and Indexes now connect both ways). `on_switch` press: a press stays with the bank it began in. When the layer changes before the release, each bank's `none_change` / `a_change` / `b_change` / `ab_change` decides: `keep` (on until released), `latch` (stays on; SousaFX's "perma-enable"; press again in its layer to turn it off) or `off`.
- **MultiTap** counts to 16 and has a `decided` trigger; **Transport** has `beats_per_bar` with a `value` inlet.
- The user's live bindings (not a factory preset) have the ABXY layers: Start = `mod_a`, Select (`back`) = `mod_b`.

**Checked.** `just build`; every `just test` and `just rtsan` test and all 27 RTSan renders pass (parallel shards; `BellPort.ReplugReconnectsByItself` failed once under load, passed alone). The saved live bindings were ticked headless with every wired button and layer. Not tried with the real gamepad or by ear.

**Try.** Hold A, press Select, let go of A, then Select: the bassline stutter stays on; tap A to stop it. Start+Select, five taps of Y: 5 beats per bar; hold Y: back to 4.

**Gotchas.**
- `latch` looks at the layer at the moment of release: if it is back to where the press began, nothing latches.
- Not wired yet: Start+Y (power chord), Start+B (kick ducker) and Start+Select+A (octaver) need effects the rig lacks. Their Layer outlets are free, with latch set.
- Start+X (talkback, CC 50) sends to TubaRig's virtual MIDI port, which is off until switched on in MIDI....
- The looper lengths are now driven by bindings and start at 8 and 16 bars each launch.

## Delay feedback holds, and a Freeze that holds — 2026-12-28

**Built.**
- **Delay JB's Freeze** is an infinite loop at the level the echoes had, whatever Feedback says; where Feedback × Bar boost is above unity (100 %) it still swells, into the limiter. After one more pass the filters and DC block leave the loop and a 32-tap sinc replaces the cubic read (`DelayLine::readTaps`), so passes lose nothing. Off: Feedback takes over, falling slowly as before. Before, Freeze only slowed the feedback's fall, let go by itself, and turning it off did nothing.
- The user's live bindings: Select while the right stick is up (past 0.1) turns Freeze on for all four Delays (`latch7`); Select+X (`layer3.b`) turns it off. The stick's flick-to-kill is blocked meanwhile; the stick still drives Feedback.

**Checked.** `just build`; every `just test` and `just rtsan` test and all 27 RTSan renders pass (parallel shards; `LoomRouterTest.DragAndReorder`'s timing failed once under load, passed alone); swap-test at 32/64/128 and replay-test pass. New `JbDelay.Freeze*`: 60 Hz to 8 kHz within 0.1 dB after 280 passes. The saved bindings were ticked headless with a Delay. Not tried with the real gamepad or by ear.

**Try.** Play with the stick up and left, press Select, let everything go: the echoes stay. Push the stick fully up: they swell. Select+X: they fade over about 5 s.

**Gotchas.**
- JB's Freeze doesn't mute new input (the other variants' does): with Delay send up while frozen, everything played piles into the loop until the limiter.
- The echoes hold at the level of the next repeat, already lowered by the Feedback set at that moment.
- Freeze left on holds again after a reset; after a Kill it needs turning off and on.

## DelayState, and a hold for each delay — 2026-12-28

**Built.**
- **DelayState** (Bindings, Rig section): `sounding` and `level` for one Delay, any variant (`DelaySource`, `engine/dsp/LoopLevel.h`: the peak of what went in over the last pass). A note counts before its first echo and in the gaps between echoes. Threshold -54 dB by default.
- The user's live bindings: Select with the right stick pushed now holds only the delays that are sounding, each with its own Latch; Select+X releases all. A hold blocks the flick-to-kill of its own delay only.

**Checked.** `just build`; every `just test` and `just rtsan` test and all 27 RTSan renders pass (parallel shards); swap-test and replay-test pass. The saved bindings were ticked headless with four JB delays, two of them fed. Not tried with the real gamepad or by ear.

**Try.** Play into the solo delay only, right stick up, Select, let go: only it stays. Flick the stick: the others are killed, it isn't.

**Gotchas.**
- An empty delay stays unheld when notes reach it later: press Select again with the stick pushed.
- `getLoopLevel()` is for the audio thread only. A new Delay variant must be a `DelaySource` (an `EchoBlock` gets it by calling `loopGainNow`).
- Kill counts as empty at once; a delay bypassed until its tail is over reads 0.
- Don't run two `just` gates that configure at the same time: one fails in CMake.

## Variant swaps no longer jump at the next recompile — 2026-12-28

The noise at 3:17.5 of the take `2026-12-28 21-23-40`: not the Delays (their outputs are clean there) but the solo Reverb after them.

**Built.** A Graph Action changed that Reverb from Velvet to Cloud at 3:15.8. The compiler gave Cloud the Decay (2 s), Predelay (10 ms) and Damping of Velvet, but nothing wrote them into the rig, so the next recompile (the solo Chorus changing variant at 3:17.5) set them to Cloud's defaults (12 s, 40 ms, 6 kHz) at once: a click and a gliding predelay. Now `edits::setVariant` writes the values it carries into the rig, in the same undo step, and the compiler's own copy is gone: a param the rig doesn't mention is always its default.

**Checked.** `just build`; every `just test` and `just rtsan` test and all 27 RTSan renders pass (parallel shards); swap-test and edit-test at 32/64/128, replay-test and canvas-fps pass. New: `Swap.ARecompileAfterAVariantSwapChangesNothing`. The take replayed with the fix is identical up to that callback, and the click is gone. Not tried live.

**Try.** Hold a loop with the solo delay, change the solo Reverb's variant, then the Chorus's: the reverb stays as it was.

**Gotchas.**
- Takes recorded before this replay differently from the first recompile after a variant swap.
- A block swapped before this fix has lost its carried values: its Decay and so on are the variant's defaults.
- Loading a preset no longer hands values from the old rig's block of the same id to the new one.
- This rig in the Debug app needs 88 % of the CPU time available at 512 samples (some callbacks over 100 %), 10 % in Release. Such dropouts aren't in a take's heard.wav: play with `just run-release`.

## The bassline loop is heard from its first pass — 2026-12-28

The late playback at 0:57 of the take `2026-12-28 21-23-40`: not the Looper (its loop outlet starts on time, 2.5 s before it stops recording) but the bassline looper's Stutter after it. The left stick had been held left since 0:45 (it also drives the bass filter), so that Stutter had frozen a half note of silence and kept its dry outlet gated until the stick was let go.

**Built.** The user's live bindings only: a ValueGate (`valuegate17`) lets the stick reach that Stutter's `active` only once the bassline Looper is playing (LooperState past recording); before that it is forced off. The bindings from before are `backups/before-loop-stutter-gate.tubabind.json`.

**Checked.** The take replayed with the saved bindings: the loop comes through at 57.0 s, as it leaves the Looper, instead of 57.9 s, and nothing before that changes. No code changed, so no gates were run. Not tried live.

**Try.** Record a bassline loop holding the left stick left past the loop's end: the loop is heard at once. With the loop playing, the stick stutters it as before.

**Gotchas.**
- A Stutter engaged while its input is silent holds the silence: with Dry mode Gated, whatever arrives next is muted until it is released.
- The human then tied the gate to the stick's `in_deadzone` through a Latch: it opens or closes only with the stick at rest, so a stick held since the recording doesn't start the stutter until it is let go and pushed again. Works live.

## LooperState and DelayState jumps, controller moves in Takes, a clean stop — 2026-12-29

**Built.**
- Right-clicking a LooperState or DelayState selects the Looper or Delay it reads on the Rig canvas (Split view if the Rig isn't on screen), as a Target does. If the block it names is gone, the one standing in for it (`bedits::rigBlockRead`, the compiler's rule).
- The Takes window draws the recorded controller under the dry waveform: a lane each for left stick, right stick, triggers, buttons (higher with more held) and MIDI, only for those used (`engine/capture/ControlOverview`).
- Stopping a take clears loops, tails and latches: both Rec's stop and a replay's Stop or end restart the engine fresh (`restartFresh`), as Rec's start does.

**Checked.** `just build`; every `just test` and `just rtsan` test and all 27 RTSan renders pass (parallel shards); swap-test and edit-test at 32/64/128, replay-test and canvas-fps pass. New: `BindingEdits.AStateBlockFindsTheRigBlockItReads`, `ControlOverview.*`, `LiveReplay.StoppingClearsWhatTheTakeLeftRinging`. The lanes were seen in light and dark with the take `2026-12-28 21-23-40`. Not tried live: the right-clicks, and Rec's stop with sound.

**Try.** Record a take with a loop running and press Rec again: everything fades out and the rig is live and empty. Replay it and press Stop: the same.

**Gotchas.**
- Rec's stop also ends a loop you meant to keep playing, and lets go of latches (a held Delay, a perma-enabled layer).
- A replay that reached its end is silent until `Engine::stopReplay` is called (the Takes window does at once); before, the engine went live by itself, loops and all.
- With a right-click on a state block with nothing chosen, its menu opens as before.

## Fundamental: a phase-locked sine that steadies the lowest notes — 2026-12-29

**Built.** A **Fundamental** block (Pitch & synth), used in line: it measures the level and phase of the played note's fundamental in its own input and adds a sine, in phase, of just the missing level. Target, Max boost, Follow (soft playing gets less), Speed, Lowest note; pitch from the engine or its `pitch` inlet. The sine is never louder than the input's own peaks, so a muted input adds nothing whatever the player does. `engine/dsp/PhaseLock.h` is the lock of `tuba_freq_tracker_v3` (section 5) with the filters' own quadrature instead of the Hilbert pair (right at any sample rate) and a slower pull (8 ms, not 1.4: the 2nd harmonic wobbled the sine).

**Checked.** `just build`; every `just test` and `just rtsan` test and all 27 RTSan renders pass (parallel shards); swap-test and edit-test at 32/64/128, replay-test and canvas-fps pass. New: `tests/FundamentalTests.cpp`; the block is in `pitch_tracking.tubarig.json`. In the user's rig, replaying the scale take (F3 to C#1) with it between the bassline EQ and Stutter: the fundamental's level varies by 1.7 dB (sd) from note to note at Target -22, 6.9 dB without. Not heard yet, nor tried through a PA.

**Try.** Put it after the bassline EQ, Target -22, and play a slow scale down to C#1: the bottom stays as strong, instead of thinning out below Ab1.

**Gotchas.**
- Put it after everything that filters: the phase of the fundamental at the Octaver's inlet and after the EQ differs by up to 180 degrees, note by note, and a sine locked at the wrong place partly cancels.
- It only raises. Target above the level the notes already have makes every note louder, fills included (-16 did, -20 a little).
- A note gets its full bottom about 0.1 s after it starts (Speed 60 ms), so very fast lines get less of it.

## Play powers on, band scrolling, calm critters — 2026-12-29

**Built.**
- Takes window: the waveform's hint says right-click only (the double-click it promised did nothing); Play with the power off turns it on first, and off again if the take can't be replayed.
- A selection band dragged to a canvas edge scrolls the page, as box and cord drags do (Shift still adds).
- Critters no longer jump when boxes or cables move near them. Every step of a drag used to plan the animal's whole minute again, so it leapt to wherever the new path was by then. Now a plan is kept until a moved box is in its way (`reviewPlan`, `wayBlocked` in `LivingEcology.cpp`); then the animal glides aside and starts a calm minute there (`resettle`, `Slip`). Scrolling doesn't replan either (the squirrel's old gotcha), and in Reduce Motion the still animal keeps its place.

**Checked.** `just build`; every `just test` and `just rtsan` test and all 27 RTSan renders pass (parallel shards); canvas-fps passes. New: `LivingEcology.DraggedBoxesNeverMakeTheAnimalJump` (all nine animals; fails with the old code), `EditsElsewhereDontDisturbTheAnimal`, `TheStillAnimalKeepsItsPlaceThroughEdits`, `LiveReplay.PlaysExactlyRightAfterPowerOn`. Not tried by hand in the app.

**Try.** Power off, open a take, Play. Drag a band past the right edge and hold. In any animated biome, drag a box round and over the animal: it slides out of the way.

**Gotchas.**
- A critter's pose is no longer a pure function of patch, view and time once a box has got in its way.

## The koi turns instead of flipping — 2026-12-29

**Built.** The koi's body followed the trail of its nose, so it flipped end to end whenever the nose went back the way it came: at stops, and several times a second while it rocked along a cable. `turnKoiBody` (`LivingEcology.cpp`) now eases each piece of the body toward the trail, head first, and keeps it as it lies while the koi hangs still. While inspecting, it noses up to a box or lies along the cable, and the rocking no longer steers it.

**Checked.** `just build`; every `just test` and `just rtsan` test and all 27 RTSan renders pass (parallel shards); canvas-fps passes, also in Clearwater. New: `LivingEcology.KoiTurnsInsteadOfFlipping` (five minutes from each of four places, every frame; fails with the old code). Not watched in the app.

**Try.** Clearwater, zoomed in on the koi: it curls round at a stop, and lies along a cable while it looks it over.

**Gotchas.**
- The koi's body is state carried from frame to frame (`KoiBody`): stepping the clock by more than 0.5 s, or t = 0, puts it straight in place.

## Loom lanes ordered by direction — 2026-12-29

**Built.** `LoomRouter` ordered the cords of one outlet by their inlets' x alone, so a cord to a high box could cross those to lower boxes farther out. `orderLanes` now sorts them by direction from the end of the trunk (flat left, straight down, flat right): higher inlets get the outer lanes. Cords also leave the trunk early enough to pass over nearer inlets, or late enough to pass under higher ones (`branchToPass`). Loom, Mecha HUD, Cyberdeck and Callout use it.

**Checked.** `just build`; every `just test` and `just rtsan` test and all 27 RTSan renders pass (parallel shards, the timing-sensitive tests alone); canvas-fps passes. New: `LoomRouter.HigherInletsTakeTheOuterLanes`, `LoomRouter.ScatteredFansRarelyCross`. Of 20,000 random fans, 0.7 % have a crossing (64 % before); of rows with inlets within 30 u of level, 6 % (38 %). Seen in Mecha HUD on the user's main Input and its targets.

**Try.** Mecha HUD, the main Input: the Pitch Tracker's cord leaves from the outermost lane and crosses none of the Noise Gates' cords.

**Gotchas.**
- "Higher is outer" isn't absolute: of two inlets at nearly the same height the farther one is outside, or its cord would have to cross the nearer one's.
- Only cords of the same outlet are ordered; those of neighbouring outlets, and short or upward ones, can still cross.

## Ordered bundles for Mossgrove, Sporeglow and Clearwater — 2026-12-29

**Built.** The living biomes' cables no longer wiggle: they use `LoomRouter`, now with a `Style` (lane pitch, bend sizes, smooth curves), so the cables of an outlet run side by side in Loom's order. Each biome draws its own trunk (`LivingBiome::buildTrunk`, `trunkBed`): **Mossgrove** vines on bark, tied with withies, leaving as boughs; **Sporeglow** close hyphae in a glowing sheath with a bright node at each fork; **Clearwater** a river bed with foam banks and a delta of long bends. Leaves and wisps keep to the outside of a bundle. High Contrast has the routes without the trunks. `CurveRouter`'s `vine`, `hypha` and `stream` are gone; Loom's own routes are unchanged.

**Checked.** `just build`, `just yui-verify`; every `just test` and `just rtsan` test and all 27 RTSan renders pass (parallel shards, the timing-sensitive tests alone); canvas-fps passes. New: `BundleStyles.*` (few crossings, strands never wander, dragging matches a rebuild), `LoomRouterTest.SmoothStylesDragQuickly`. Random fans with a crossing: under 1 % scattered, about 9 % with inlets nearly level (Loom 7 %). Seen in captures: dark, Light, High Contrast, the Gallery and the user's own bindings. Debug paint, Rig20 / Dense Rig / Bindings: Mossgrove `3.5 / 8.1 / 10.6 ms`, Sporeglow `3.1 / 8.7 / 11.7`, Clearwater `3.0 / 6.7 / 8.9` (Bindings 45, 41 and 53 fps, about as in Step 7B). Not tried by hand.

**Try.** Each of the three with your own rig, zoomed to about 1.5 on the main Input. Drag a box round it: the lanes swap order as it passes another.

**Gotchas.**
- Bends tighten to 8 u for a bundle whose strands would otherwise cross (`tangled`), so a bundle can change shape at once during a drag.
- A trunk's bed is drawn under every cable, its lashings and nodes over them; they skip heights where another cable crosses.

## measure_blocks and set_params for the AI — 2026-12-29

From a day of mixing through `tubarig-mcp`: most of the extra work was finding levels inside the rig, and one gain move between two blocks only shifted an overload along.

**Built.**
- **measure_blocks** (`engine/capture/BlockLevels`; by hand `tubarig-render --take DIR --blocks OUT.json`): every block's own meters while a take replays with its own rig, the live one or a candidate: input and output peak and RMS, when the peak came, gain reduction (most, mean, % of the time), and a list of the blocks at 0 dBFS or over (the Gain Strip's red light).
- **set_params**: several params, and cords' latency compensation, in one undo step; all or nothing. On the live rig the rises may total 6 dB per call.

**Checked.** `just build`; every `just test` and `just rtsan` test and all 27 RTSan renders pass (parallel shards; six Link tests and one Capture test skipped, another Link app was on the network); replay-test passes. New: `ControlStudio.MeasureBlocksFollowsGainThroughTheRig`, `ControlEdits.SetParamsIsAllOrNothing`. On the take `2026-12-29 20-29-18` it finds the overload that was missed by hand (compressor3's input, +0.98 dB at 83.0 s). Both tools were then called through the running app.

**Try.** Restart TubaRig (`just run-release`) and the Claude session, then ask which blocks clip or work hardest in the last take.

**Gotchas.**
- A whole take replays at about 9x real time: 147 s take 17 s, so the first reply is usually `pending` (`get_job`).
- The output meter is a block's first outlet (a dry/wet block's wet): read a Crossover's highs as the input of what they feed.
- RMS counts silence too: give `from_s` / `to_s` for one passage.

## The red light means 0 dB — 2026-12-29

**Built.** The Gain Strip's red light comes on when a block's input or output reaches 0 dBFS, not -1 dB (the human's wish: a last limiter with its ceiling between the two lit it with nothing wrong). `MeterBank::Meter::hot` is gone; `clipped` is the one latch. `measure_blocks` lost its `red_light` list: `over_0_db` is the same thing now.

**Checked.** `just build`; every `just test` and `just rtsan` test and all 27 RTSan renders pass (parallel shards; Link tests skip while another Link app is on the network); replay-test and canvas-fps pass. The light itself was not watched in the app.

**Try.** Play loud into the output limiters (ceiling -0.5): no light. Turn a block's In trim up until its input passes 0 dB: it lights, and a click clears it.

**Gotchas.**
- The meter bar's own red zone still starts at -1 dB, but it follows the RMS, not the peak.
- The light reads sample peaks: a true peak between samples can pass 0 dB unseen. Keep True Peak on for the last limiter.

## Clear meters, treats anywhere, wandering critters — 2026-12-30

**Built.**
- The meters beside the Rig's boxes have no backing of their own in any biome: the canvas shows through. (The Looper's readout and the Pitch Tracker's square keep theirs.)
- Power off empties every meter (`MeterBank::update`): modulators held their last value before. The clip lights stay until cleared.
- Food lands on any empty spot. The sprint could get round one box only, and food it couldn't reach vanished without a word. Now it finds a way through (`findWay`, A* over a 12 u grid), close by the boxes in a narrow gap, behind them if there is no other way.
- Critters trek (`findTrek`): most minutes end at a far spot, which is home from then on (`CritterPlan::open`, `end`). They cover the visible canvas, and at 4x (`ecology::followZoom`, where the view follows) the whole patch.

**Checked.** `just build`, `just yui-verify`; every `just test` and `just rtsan` test and all 27 RTSan renders pass (`just test` as parallel shards; `ControlRenderPool.CapAndCancel` failed once under load, passed alone); canvas-fps passes. New: `LivingEcology.FoodIsReachedWhereverItIsDropped`, `LivingEcology.TreksAcrossThePatch` (both fail with the old code), `Power.OffEmptiesTheMetersButNotTheClipLights`. In ten simulated minutes at 4x the view scrolls 2400 u (inchworm) to 7000 u (robot); before, 0 to 55. Not seen in the app: the meters with sound, and the animals moving (captures show neither).

**Try.** Zoom to 4x on a critter and leave it: the view goes with it across the patch. Click between two close boxes: it comes to eat. Power off with an LFO running: its meter empties.

**Gotchas.**
- A click that only clears a selection still drops no food: click again.
- Where an animal is now depends on where its earlier treks led, not only on patch, view and time.
- At zooms below 4x it stays inside the view it started the minute in.

## Sockets clear of the corners in six biomes — 2026-12-30

**Built.** The outer inlets and outlets sit farther in from a box's sides (4.5 u before): Mossgrove 13, Sporeglow 17, Clearwater 15, so a bundle's outline meets the flat of the edge instead of hanging past the rounded corner; Black Tide 13, Ion Kiln 11, Callout 11, so round corners, chamfers and lock corners show whole. `BoxMetrics::portInset`, passed on in `CordGeometry::Box::portInset`; the other biomes keep 4.5. Callout's header tab and marked pennant move with it.

**Checked.** `just build`, `just yui-verify`; every `just test` and `just rtsan` test and all 27 RTSan renders pass (parallel shards); canvas-fps passes. New: `BiomeGeometry.PortsKeepTheirInset`. A six-cable fan seen in dark captures of all six, crowded boxes in Callout and Ion Kiln (High Contrast), and Callout's native fallback. Not tried by hand.

**Try.** Any of the six, zoomed in on the main Input.

**Gotchas.**
- Narrow boxes with several ports are a little wider in these six (ports stay at least 15 u apart).
- In a biome with bundle outlines the inset is about the corner radius plus half the bed.
- Callout's YUI drawing gets `portInset` from the app; `black_tide.yui` and `ion_kiln.yui` repeat the number for the tool sheet only (the app draws those ports natively).
- To inset another biome whose YUI face stamps its ports (Drafting, Loom, Mecha HUD ...), change its `.yui` and native port code too: they assume 4.5.

## Underpass: right-angle cables with overpasses — 2026-12-30

After the graph drawing of Hydridae (MIT; the idea, no code), which the human found neat.

**Built.** `app/canvas/StreetRouter`: Underpass's cables run down, along and down, like streets. The cables of one outlet are a tree that splits at dots; those of different outlets keep a lane (8 u) apart. They go round boxes when the way is short, else under them. Where two cross, the level one hops over on a small raised bridge with a shadow, and the upright one fades out under it. The drag preview and clicks use the same routes. Zoomed out below 0.75 there are plain gaps instead of bridges.

**Checked.** `just build`, `just yui-verify`; every `just test` and `just rtsan` test and all 27 RTSan renders pass (parallel shards, the timing-sensitive tests alone); canvas-fps passes. New: `tests/StreetRouterTests.cpp` (no two outlets' cables on top of each other in the dense patches; 3 pairs in 1080 random cables; dragging matches a rebuild; the preview is what wiring gives). Seen in captures: dark, light, High Contrast, Visuals, the Gallery, the native fallback. Debug paint, Rig20 / Dense Rig / Bindings / Visuals: `1.7 / 4.5 / 7.3 / 3.9 ms`, all 60 fps, zoom sweep too. Not tried by hand.

**Try.** Underpass with your own rig, zoomed to about 1.5. Drag a box: its cables find new streets. Select a box: its cables lie on top of everything.

**Gotchas.**
- Every move routes all cables again, so a cable elsewhere can change lanes during a drag. On the 64-box Bindings that takes 18 ms per step in Debug (1.4 ms optimised); play with `just run-release`.
- Clicks follow the flat street, not the raised bridge (3.5 u higher).
- A corner without a tangent in a route is a junction and gets a dot; a new corner that isn't one needs tangents.
- A dot also marks cables from different outlets joining on the way into one inlet.

## Underpass: air above the boxes — 2026-12-30

**Built.** Underpass's level cables ran 6 u above the boxes they enter or pass. They now run 16 u above and 12 u below, or halfway to the next box when that is nearer (`StreetRouter::airAbove`, `airBelow`), and streets close along a box cost more. Two things came with it: a cable no longer turns a corner hidden behind a box when there is another way, and one that would land on another cable tries again close to the boxes.

**Checked.** `just build`; every `just test` and `just rtsan` test and all 27 RTSan renders pass (parallel shards, the timing-sensitive tests alone); canvas-fps passes, Underpass at 60 fps on every fixture. New: `StreetRouterTest.BoxTopsHaveAir`, `StreetRouter.ArrivesWithAirAboveTheInlet`. Level pieces within 8 u of a box's top: dense Bindings 43 before, 1 now; dense Rig 30, 3. Random cables on top of each other: 3 pairs before, 0 now. Seen in captures, not tried by hand.

**Try.** Underpass with your own Bindings: the cables over a Target sit well clear of it, or midway between two stacked ones.

**Gotchas.**
- Where many cables enter one box, the last still runs 6 to 8 u above it, and so does one with a box close overhead.
- Routing takes a little longer: 21 ms per drag step on the 64-box Bindings in Debug, under 2 ms optimised.

## Effects from before a loop stay out of it — 2026-12-30

SousaFX's `timefxbypass.rnbopat`, built into the Looper rather than as a block of its own: the Looper knows when recording starts, to the sample.

**Built.** Both Loopers have `fx` and `mod fx` inlets (ports 2 and 3) for the wets of a Stutter or Delay placed before them. They are always heard at the dry outlets, but effects still sounding at a record start (Overdub: also a punch in) are recorded only once they have been silent: under -60 dBFS on a 100 ms release, then a 33 ms fade in (`engine/dsp/LoopFxGuard.h`). `BlockInfo::fxInlets`: in trim, in meter and bypass take `in` + `fx`. Unlike the patch, each recording decides afresh.

**Checked.** `just build`; every `just test` and `just rtsan` test and all 27 RTSan renders pass (parallel shards); swap-test and edit-test at 32/64/128, replay-test and canvas-fps pass. New: `tests/LooperFxTests.cpp`. On a copy of the user's rig, rewired: the live sound is the same (difference under -130 dB, the bassline stutter in use), and echoes ringing at the press, at the top of the loop before, are gone from it. Not tried live; the user's own rig isn't rewired yet (it needs the new build running).

**Try.** Stutter `dry` to the Looper's `in`, Stutter `stutter` and Delay `wet` to `fx`, Stutter `mod dry` to `mod`, `mod wet` to `mod fx`; the Delay's `dry` goes nowhere. Let echoes ring, press record, play: the loop starts clean.

**Gotchas.**
- Leave the Delay's `dry` unwired here: it carries the Stutter's repeats too.
- A gap of about 0.7 s between loud echoes counts as silence, so a long delay's next echo can still get in (as in SousaFX).
- Notes played while the echoes never pause are recorded without their echoes. A gated Stutter held over the press mutes the dry, so the loop is silent until it is let go.

## Hover help grows to fit its text — 2026-12-30

**Built.** The help panel at the bottom of the Inspector and of the Bindings settings starts higher when a text needs more room (over the rows there, never over the one pointed at), so long descriptions show whole (Auto Gain, Fundamental). A parameter's range and "Driven by a binding…" wrap instead of being cut. Both panels share `app/ui/HelpText.h`.

**Checked.** `just build`; every `just test` and `just rtsan` test and all 27 RTSan renders pass (parallel shards; `Link.StartStopSync` flaked, as noted under Standing gotchas, and passed on reruns); canvas-fps passes. Seen in a scratch copy, in a normal and a short window: Auto Gain's and Fundamental's texts whole. In the Bindings panel only texts that already fitted were tried.

**Try.** Select a Fundamental, point at its name: the panel rises and shows the text and its source.

**Gotchas.**
- In a very short window, a long text for a low row can still be cut: the row stays in view.
- Two Sampler tests wrote the same temporary WAV and could fail when run as parallel shards; they have their own now. Give each test's file its own name.

## ChangeWhen — 2026-12-30

**Built.** **ChangeWhen** (`on`, `off`, `when`): an on/off memory that may change only while `when` is on, and holds in between. It replaces two Logics and a Latch, the "only change over while the stick is at rest" wiring. It reads levels, not rises: what `on` and `off` did meanwhile is forgotten. `off` wins; unwired, it is the opposite of `on`.

**Checked.** `just build`; every `just test` and `just rtsan` test and all 27 RTSan renders pass (parallel shards); swap-test, edit-test, replay-test and canvas-fps pass. New: `ChangeWhenBinding.*`. The human's live bindings with it ran side by side with the old ones on the three takes' controller moves and on random ones: every bound param and the audio identical.

**Try.** A Gate into `on`, a Deadzone's `in_deadzone` into `when`: the switch changes over only with the stick at rest.

**Gotchas.**
- GateState's `open` and `closed` are both off while the gate moves: wire both (`on`, `off`) to hold through that.

## Side panels' menus show whole — 2026-12-30

**Built.** The menus of the Bindings settings and the Inspector (a Target's node and param, device channels, sample files) were cut off at the panel's edge. They now belong to the window (`app/ui/PanelMenu.h`).

**Checked.** `just build`; every `just test` test passes (parallel shards); canvas-fps passes. No engine code changed, so RTSan was not run. By hand in a scratch copy: a Target's node and param menus, also with the panel zoomed. The Inspector's menus use the same code but were not opened.

**Try.** Select a Target and click its param: long names show whole.

**Gotchas.**
- Open a panel's menu with `panelMenuOptions (*this, area)`, never with the panel as its parent.

## Port names in quotes, ports counted from 1 — 2026-12-30

**Built.** Every description that names an inlet or outlet puts it in quotes, and the block's own ports get their number: `"when" (in3)`. Ports count from 1 everywhere on screen; the port list in the Bindings settings still counted from 0. Rig texts that said "the orange mod inlet" use its real name ("cutoff", "fold", "sweep"...).

**Checked.** `just build`; every `just test` and `just rtsan` test passes (parallel shards); canvas-fps passes. Only texts changed in the engine, so the RTSan renders were not run. New: `Descriptions.PortNumbersCountFromOneAndAreRight` (each numbered port must be that port). Not looked at in the app.

**Try.** Select a ChangeWhen and point at its name and inlets.

**Gotchas.**
- Files and the AI tools still count ports from 0; `describe_*` replies say so (`port_numbers`).
- Select's inlets are now "value 0" to "value 3", after the index that picks them (they were "in0" to "in3", but are inlets 2 to 5). Files are unaffected: wires are saved by number.

## Cmd-click a cable to go to its other end — 2026-12-30

**Built.** Cmd-click on a cable selects it and scrolls, critically damped, to its end that is out of view, or to the one farther from the click if neither shows. It works in Rig, Bindings, Visuals and a read-only candidate (which selects nothing). With both ends in view it only selects. Where several cables lie under the click, the usual menu asks which. Any click, scroll or zoom stops the glide; with Reduce Motion the view jumps. `arrange::endToShow`, `Canvas::glideAlongCord`.

**Checked.** `just build`; every `just test` and `just rtsan` test and all 27 RTSan renders pass (parallel shards, the timing-sensitive tests alone); canvas-fps passes. New: `CanvasCordEnds.GoesToTheEndOutOfView`. By hand in a scratch copy: there and back in PD, a scroll stopping it, and in Underpass's dense Bindings a routed cable and the menu. Not tried: Reduce Motion, a read-only candidate.

**Try.** Cmd-click a cable that leaves the view; Cmd-click it again to come back.

**Gotchas.**
- A socket within 20 px of the view's edge counts as out of view.
- The end lands in the middle, or as near to it as scrolling by hand could bring it.
- Anything new that sets `Canvas::offset` must call `stopGlide()`, or the glide pulls it back.
- Option was taken: holding it is Learn.

## Grouped Targets removed: one param each again — 2026-12-30

**Built.** Targets that moved several params (`also`, Merge, Split; commit `fff3764`) are gone. The human's wish: they hid which blocks move many params at once, which the cables show at a glance. Bindings v4: a file with grouped Targets loads as one Target per param, below the first, on the same wire. The human's live bindings are split already (223 blocks to 249), near where the boxes used to be; the ones from before are `backups/before-target-split.tubabind.json`.

**Checked.** `just build`; every `just test` and `just rtsan` test and all 27 RTSan renders pass (parallel shards, the timing-sensitive tests alone); swap-test and edit-test at 32/64/128, replay-test and canvas-fps pass. New: `BindingMigration.AGroupedTargetBecomesOneTargetEach`. Grouped and split live bindings ran side by side on the three takes' controller moves and on random ones: all bound params and the audio identical. Seen in one capture; not tried live.

**Try.** Bindings: a stick's four `delay_send` Targets are boxes of their own again, each with its cable.

**Gotchas.**
- Don't propose grouping Targets again to save boxes: seeing the fan-out matters more.
- Bindings saved from now on are v4: builds from before this refuse them.

## The glide follows the cable — 2026-12-30

**Built.** Cmd-click's scroll runs along the cable as it is drawn, round its corners and bends, instead of straight to its end (`app/canvas/CordGlide.h`). How far along it is goes critically damped; the place followed moves from under the click to the middle of the view and stays there until the end lands. Corners are rounded (150 px each way). Longer cables take longer, far less than in proportion. In the biomes with straight cables it is a straight line, as before.

**Checked.** `just build`; every `just test` and `just rtsan` test and all 27 RTSan renders pass (parallel shards, the timing-sensitive tests alone); canvas-fps passes. New: `CanvasCordGlide.*`. Seen in a scratch copy: Underpass's dense Bindings at zoom 2.5, a Target back to its SplitAxes round two corners. The curved biomes and the bundles were not tried by hand.

**Try.** Underpass, zoomed in, Cmd-click a cable that turns out of view.

**Gotchas.**
- The speed is `omega` in `CordGlide` (8 for cables up to 800 px, down to 3 for very long ones).
- The route is taken at the click: a box moved during the glide doesn't change it.

## Presets window; Takes and Presets float — 2026-12-30

**Built.**
- **Presets...** in the toolbar replaces Load and Save. The window has a tab each for performance, rig, bindings and visuals presets (it opens on the one in view): Save under a name (asks before it replaces one), the list with the factory's presets below the user's own, Load (or double-click), rename, Delete to the Trash, Show in Finder, and a performance's notes. "Load file..." and "Save to file..." are the old dialogs; Export for player moved here too. Files are in `Application Support/TubaRig/presets`, where a preset Graph Action already looks. `app/ui/PresetsWindow`, `engine/presets/PresetFiles.h`.
- The Takes and Presets windows stay in front of the main window, whichever is clicked, but not in front of other apps (`app/ui/FloatAbove`). The main window gets the keyboard back when one closes.
- A preset's name may have a dot in it ("Mix 1.5").

**Checked.** `just build`; every `just test` and `just rtsan` test and all 27 RTSan renders pass (parallel shards, the timing-sensitive tests alone); canvas-fps passes. New: `PresetFiles.*`. By hand in a scratch copy (`--no-audio`): save, the replace question, rename, loading a factory performance, the load dialog, both windows open at once, closing, reopening, moving the main window, quitting with one open. Not tried: Delete, "Save to file...", Export, a full-screen main window.

**Try.** Presets..., type a name, Save rig. Click the main window: Presets stays on top. Double-click a preset to load it.

**Gotchas.**
- They are macOS child windows of the main one: they move and minimise with it, and have no minimise button (it would minimise all of them).
- Don't use `SDL_SetWindowParent` for this: SDL shows a focused child again as it hides it, and destroys children with their parent.

## Left edges spaced evenly — 2026-12-30

**Built.** Cmd+Opt+Ctrl+Shift+H spaces three or more selected boxes so their left edges are the same distance apart, between the leftmost and the rightmost left edge, whatever the widths (`arrange::distributeLeftEdges`). Rig, Bindings and Visuals; one undo step. Cmd+Opt+Shift+H still makes the gaps between boxes equal.

**Checked.** `just test`; every `just rtsan` test (parallel shards, the timing-sensitive tests alone) and all 27 RTSan renders pass; canvas-fps passes. New: `Arrange.DistributeLeftEdgesIgnoresWidths`. The keys were not pressed in the app.

**Try.** Select a row of boxes of different widths and press it.

**Gotchas.**
- Boxes wider than the spacing overlap. There is no vertical version: with Ctrl, V does what it does without.

## Plugin: Audio Units and VST3 effects in the Rig — 2026-12-31

**Built.**
- One block, **Plugin** (Utility): stereo, runs an AUv2 or VST3 effect installed on this Mac. The Inspector has the list under its rows: type any words of a name, maker, kind or format ("arturia tape vst3"), All / AU / VST3, Return or a double-click to choose. "Open window" (or a click on the plugin's name) shows its own window, or plain sliders if it has none; it stays in front of the main window.
- Its settings are saved with the rig (`plugin_state` on the node) as they change; choosing another plugin is one undo step, settings and all. Its latency is compensated, tempo and transport are passed on. A plugin that isn't there or fails lets the sound through and is shown in red.
- The engine knows only `engine/core/PluginHost.h`; the host is `app/plugins/PluginManager`, in the app alone (since "Offline tools run plugins", tubarig-render on the Mac has one too). Without one (the Pi player) the block passes its input through. Exports for the player leave plugins out and don't call them missing.
- Plugins are found by a second copy of the app (`app/plugins/ScanWorker`), so a crashing one can't take the rig down while scanning; the list is kept in `plugins.db`.

**Checked.** `just build`; every `just test` and `just rtsan` test and all 27 RTSan renders pass (parallel shards, the timing-sensitive tests alone); swap-test and edit-test at 32/64/128, replay-test and canvas-fps pass. New: `tests/PluginTests.cpp` (a stand-in host). By hand in a scratch copy playing the metronome into VB-Cable: 159 effects found in a few seconds; AUDelay, Pro-Q 3, The Drop and Delay TAPE-201 (VST3) load and show their windows; Pro-Q's band survives a restart and an undo; power off and on, deleting a block with its window open and quitting with one open. Not tried: a tuba through it, a plugin with latency (only the stand-in), presets, Rec and replay, the slider window, `just run-release`. The player was not built on the Pi.

**Try.** Drag in a Plugin, type "reverb" in the Inspector, arrow down, Return, Open window.

**Gotchas.**
- The Pi needs this build (`just push-pi`, `just build-linux`) before it gets a rig with a Plugin: an older player doesn't know the block and skips it, which breaks the chain.
- In-app replay runs plugins, but a plugin needn't repeat itself exactly.
- No MIDI for effects, no AUv3 (instruments: "Plugin: instruments").
- A plugin that crashes while it runs takes TubaRig with it (YUP can run them in another process; not used).
- Settings are read when a parameter has moved and settled, when the window closes, and before saves while it is open. A change that moves no parameter counts only at the last two.
- Attach a plugin's editor after its window is shown (`Window::open`), or some stay blank.
- The first YUP patch: after a fresh clone or a change in `patches/yup`, `just configure` applies it.
- Release signing with a hardened runtime will need `com.apple.security.cs.disable-library-validation`.

## Configure: a plugin's own controls in the Rig — 2026-12-31

**Built.**
- **Configure** beside a Plugin's "Open window": while it is on (or until the window closes), each control moved in the plugin's window becomes a row of the block, in the plugin's own words; the red x takes one out. Up to 16, saved with the rig (`plugin_controls` on the node, `engine/core/PluginControls.h`); adding and removing are undo steps, and choosing another plugin clears them.
- They are ordinary params, `control1` to `control16`, 0 to 100 % of the parameter's range: Targets, takes and the AI's `set_param` use them like any other. Bindings and `get_rig` show the plugin's names.
- It works both ways: a control moved in the plugin's window (or by a preset chosen there) moves the row, unless a Target drives it; then the plugin gets the Target's value back.
- `patches/yup/0002`: YUP's Audio Unit host now applies parameter changes on the audio thread (it ignored them) and its window follows.

**Checked.** `just build`; every `just test` and `just rtsan` test and all 27 RTSan renders pass (parallel shards, the timing-sensitive tests alone); swap-test and edit-test at 32/64/128, replay-test and canvas-fps pass. New: `PluginControls.*`, `ControlEdits.APluginsControlsAreParams`. By hand in a scratch copy: AUDelay (AU) picked, moved from both sides, reset, taken out, undone, kept over a restart and driven by a ControlLFO; Pro-Q 3 picked by dragging a band, and 16 rows of it scrolled. Not tried: a gamepad, the AI in the running app, controls during a replayed take, a Target on a VST3.

**Try.** Open a plugin with Configure, move its mix, press Done. In Bindings: a stick through Scale (0 to 100) into a Target on it.

**Gotchas.**
- A Target's value is 0 to 100, straight across the plugin's range: a frequency may need a Curve.
- One change per device block, not smoothed here: a plugin that doesn't smooth its own controls can step.
- More than four parameters moving at once while configuring count as a preset and add nothing.
- `control*` params aren't in `blockCatalog()`: ask `edits::paramsOf` for a block's params as it stands.
- A Target on a control that was taken out turns red, and never falls back to another Plugin's. Its slot isn't given to a new control while the Target is there.
- A new `PluginHost` must answer `controlsChanged` with `enableControls`, or the controls rest.

## Offline tools run plugins — 2026-12-31

**Built.**
- `tubarig-render` on the Mac runs the rig's AU and VST3 plugins, with their settings and controls: plain renders, `--take`, `--blocks`, `--analyse`, `--bench`, and so the AI's candidates and `measure_blocks`. `cli/OfflinePlugins` opens them on the spot, so they play from the first sample and their latency is compensated from the start. A rig without plugins sets nothing up.
- What it shares with the app is in `hosting/HostedPlugin` (finding, opening and running a plugin), moved out of `PluginManager`.
- A plugin that can't run is named: on stderr, in a take's notes, and as `notes` of a render or measurement for the AI (`Engine::getPluginProblems`).

**Checked.** `just build`; every `just test` and `just rtsan` test and all 27 RTSan renders pass (parallel shards, the timing-sensitive tests alone); swap-test and edit-test at 32/64/128, replay-test and canvas-fps pass. New: `ControlStudio.RendersHearPlugins` (Apple's AUDelay through measure_blocks), `Plugin.OfflineItPlaysFromTheFirstSample`, `Plugin.ProblemsAreNamed`. By hand: all 33 VST3 effects on this Mac opened, rendered and exited cleanly in 0.3 to 2 s; beside a dry path, Pro-MB's 960 samples of latency line up. The app still loads a rig's plugins after the move. Not tried: a take played with plugins, the AI in the running app, a third-party AU.

**Try.** Record a take with a plugin in the rig, then ask the AI to measure its blocks, or for candidates with other settings of its Configure controls.

**Gotchas.**
- Plugins are told it is an offline render (but for `--bench`): some then use a better quality than live, and may report another latency.
- A replay of a rig with plugins has a note and isn't expected to null.
- No plugins in the RTSan build or on Linux: those renders pass the sound through and say so.
- Plugins want the event loop: a new offline render loop must call `PluginHost::current()->idle()` between callbacks.
- With plugins used, `tubarig-render` leaves by `_Exit` (some crash on the way out): write and close every file before `run()` returns.
- A plugin whose latency changes during a render isn't compensated anew.

## Plugin: a sidechain inlet — 2026-12-31

**Built.**
- The Plugin block has a `sidechain` inlet (in2). It feeds the plugin's own sidechain (its second input bus), stereo, or summed to mono for a plugin that wants that. Unwired, or wired while the plugin has none, nothing changes: the plugin's sidechain hears silence.
- `HostedPlugin` hands a plugin its audio bus by bus now, not as one row of channels.
- `patches/yup/0003`: YUP's Audio Unit host gets a sidechain at all (it connected the first input only). VST3 had it.

**Checked.** `just build`; every `just test` and `just rtsan` test and all 27 RTSan renders pass (parallel shards, the timing-sensitive tests alone; `Link.StartStopSync` flaked, as noted under Standing gotchas, and passed on reruns); swap-test and edit-test at 32/64/128, replay-test and canvas-fps pass. New: `Plugin.HearsItsSidechain`. With tubarig-render and the plugins' external input switched on: Comp DIODE-609 (VST3) and UltraChannel (AU) compress by 6 and 13 dB with a sound wired there and not at all without; soothe2 (AU) hears it too. 157 installed VST3 and AU effects opened, rendered and exited cleanly; Temperance Lite, which macOS can't open, was named. Not tried: by hand in the app, by ear, a mono sidechain.

**Try.** A Plugin with Comp DIODE-609 on the solo, the drums wired into `sidechain`, and the external sidechain turned on in the plugin's window: the drums duck the solo.

**Gotchas.**
- Most plugins ignore the inlet until their external sidechain is on (Configure can pick that switch).
- Nothing says whether a plugin has a sidechain; look for the switch in its window.

## A deleted sidechain source counts as unwired — 2026-12-31

**Built.** Deleting the block that fed a sidechain left the inlet wired to silence until the next edit, so a Compressor stopped compressing (8 to 27 dB louder in tests). Now the detector returns to its input at once, as when only the cord is deleted. Every other inlet stays wired until the deleted block's tail is over (`RenderPlan::Source::ghost`) and then counts as unwired: an Env Follower or Pitch Tracker goes back to the tuba by itself.

**Checked.** `just build`; every `just test` and `just rtsan` test and all 27 RTSan renders pass (parallel shards, the timing-sensitive tests alone); swap-test and edit-test at 32/64/128, replay-test and canvas-fps pass. New: `Sidechain.DeletingItsSourceReturnsToTheInput` (all nine Dynamics blocks with the inlet, keyed by a Gain and by a Delay; fails with the old code), `Sidechain.AnEnvFollowerReturnsToTheTubaWhenItsSourceIsGone`. Not tried by hand.

**Try.** Key a Compressor from a Gain, play, delete the Gain: it goes on compressing, by its own input.

**Gotchas.**
- A deleted Delay's or Reverb's tail no longer keys a sidechain it fed.
- A take in which a sidechain's source was deleted replays differently from that moment.

## Plugin: instruments — 2026-12-31

**Built.**
- The Plugin block runs instruments too (AU and VST3), from the same list: they are marked "instrument", and searching that word shows only them. An instrument is heard instead of the block's input: to layer it, leave `in` unwired and wire its outlet beside the sound.
- **Notes**: Tuba (the note you play, one at a time, louder is harder), MIDI (every input switched on in MIDI...) or one MIDI channel. A `pitch` inlet (in3) replaces the main Input's note, for a Pitch Tracker. `engine/dsp/TubaNotes.h` turns the tracked pitch into notes.
- Bypass, deleting the block, changing Notes and unplugging a MIDI device let go of what is held (`PluginNotes`, in the slot, so it survives a recompile).
- The first thing in the Rig that reads MIDI: an exception to PLAN_MIDI_OSC decision 1.

**Checked.** `just build`; every `just test` and `just rtsan` test and all 27 RTSan renders pass (parallel shards, the timing-sensitive tests alone); swap-test and edit-test at 32/64/128, replay-test and canvas-fps pass (edit-test at 32 failed once with six other renders beside it, passed twice alone). New: `PluginNotes.*`, `TubaNotes.PlaysTheRecordedNotes`. All 63 instruments on this Mac opened, played the scale recording in tubarig-render and exited cleanly; the pitch, measured for four of them, was right on 29 of 29 notes (Serum 2), 27 (Apple's DLS) and 25 (Mini V3, both formats). By hand in a scratch copy: Mini V3 found, chosen, its window opened, and played by a stand-in MIDI keyboard (its meter moved). Not tried: a tuba live, by ear, a real keyboard, a replayed take with an instrument.

**Try.** A Plugin with nothing in `in`, its outlet into the Output beside your sound; search "instrument", choose a pad and play a slow scale. Then Notes on MIDI, and play it from a keyboard.

**Gotchas.**
- From the tuba, a note comes about 65 ms after yours (up to 130 ms): good for pads and layers, late for fast lines. On the two recordings 66 of 68 notes were right, with 5 extra neighbours on slurs. No pitch bend.
- An instrument's own latency isn't compensated: the tuba beside it would be held back.
- MIDI notes start at the next device block. Program changes aren't passed on.
- `notes` sits after the 16 controls in the block's params.

## App icon — 2026-12-31

**Built.** `app/resources/app-icon.png` (`TARGET_ICON` in CMakeLists.txt): the human's green LED bell from sousastep.quest, 512 px of art on a 636 px canvas, the margin macOS icons have.

**Checked.** `just build`, and the Release app; macOS shows the new icon for both. Only the bundle changed, so no tests were run.

**Try.** `just run-release`: the bell in the Dock.

**Gotchas.**
- A bundle built before this keeps YUP's own icon in `Contents/Resources/Assets.car`, which macOS prefers: delete that file and build again.
- The art is 512 px, so the largest sizes are a little soft on Retina.

## Quieter gain strip, Cmd+I, panels in the biome's colours — 2026-12-31

**Built.**
- The small Gain Strip's "main" is the Input and Output blocks only. "all" is every block, at a readable width (22 px or more), scrolled sideways with either wheel direction; a thin bar shows where you are. Perform's strip is as before (`GainStrip::setWide`).
- **Cmd+I** hides or shows the Inspector (the block settings in Bindings and Visuals; in Split view the right column). Nothing in Perform, which has none.
- The sidebars, toolbar, Perform view, menus and the Takes, Presets and MIDI windows follow the biome in Light and Dark: panels in the colour of its boxes, text in its ink, borders in its outline (`biome::panelPalette`, `theme::colors.line`). PD and High Contrast look as before.

**Checked.** `just build`; every `just test` and `just rtsan` test and all 27 RTSan renders pass (parallel shards, the timing-sensitive tests alone); canvas-fps passes. New: `Biome.PanelsReadableInEveryBiome` (text at least 4.5:1 on every panel, the main ink 7:1). By hand in a scratch copy with the user's rig: both strips, scrolling to the end, Cmd+I in Rig and Split view, stepping biomes and themes, Perform. Perform seen in captures of all 15 biomes, Light and Dark; PD and High Contrast captures match the old build outside the MIDI monitor (its device list arrives late in some captures). Not tried: the Takes, Presets and MIDI windows in a biome, Rec while recording, Cmd+I on a read-only candidate.

**Try.** `just run-release`, step through the biomes with the arrows, in Light and Dark. Click "main" on the small strip and scroll it.

**Gotchas.**
- `theme::colors` is now the panels' palette and changes with the biome. `theme::plain` is the mode's own: the PD canvas uses it, as the Gallery shows PD beside the others. Borders of panels use `line`, not `ink`.
- In Split view Cmd+I hides the small Gain Strip too: they share the column.
- `--snapshot` with `--no-audio` shows no meters in the strip: look at it in a scratch copy with sound (VB-Cable).

## Audio and MIDI windows float too — 2026-12-31

**Built.** The Audio Device Settings and MIDI Devices windows stay in front of the main window, as Takes and Presets do (`keepAbove` in `app/Main.cpp`), and the main window gets the keyboard back when one closes.

**Checked.** `just build`; every `just test` test passes (parallel shards, the timing-sensitive tests alone); canvas-fps passes. No engine code changed, so RTSan was not run. By hand in a scratch copy: both stay in front after a click on the main window, also after reopening; the buffer size menu opens; quitting with both open. Not tried: a full-screen main window.

**Try.** Audio... or MIDI..., then click the main window: it stays on top.

**Gotchas.**
- Like the others, they have no minimise button and move with the main window.

## YUP bumped to 9397caf2 — 2026-12-31

**Built.** YUP from v3.0.0 (`cb65d96a`) to `9397caf2`, 23 commits. All three patches are still needed and still apply. Gone, because YUP fixed what they were for (`YUP_UPSTREAM.md`): the window frame read from SDL, the hover filter for covered windows, our PNG encoder and the ImageIO fallback, our K-weighting, the `nice` prefix, the FFT limit in the tests, the socket's retry loop and most symlink flags. The Audio window has lost its useless MIDI section, and "Save to file..." suggests a name.

New for us because of the bump:
- The `.yui` files name their enums in full (`StrokeCap.round`, `PaletteMode.light`): YUP no longer takes bare words.
- Window sizes include the title bar, so our windows are sized by their contents (`app/ui/ContentSize.h`).
- Tab does nothing in the main window, as before. YUP now moves the focus with it: from the canvas to the Power button, where Space would turn the sound off.

**Checked.** `just build`, `just yui-verify`; every `just test` and `just rtsan` test and all 27 RTSan renders pass (parallel shards, the timing-sensitive tests alone); swap-test and edit-test at 32/64/128, replay-test and canvas-fps pass. Against the old build: all 31 rig fixtures render bit for bit the same, and 94 captures (15 biomes, three themes, the Gallery, Perform) look the same but for the MIDI device list, which arrives late in some. Four VST3 plugins render. By hand in a scratch copy: the window keeps its size and place over a move and a restart, the Audio window has no MIDI section, the save dialog suggests the name, the main window doesn't react behind Presets, Pro-Q 3 (VST3) opens in a window of the right size. Not tried: an Audio Unit's window, a gamepad, a tuba, and the player on the Pi.

**Try.** `just run-release` with your own rig. Drag a window behind another and move the pointer over both: the cursor stays calm.

**Gotchas.**
- A bare enum word in a `.yui` file fails to compile, and the app then draws its native fallback without a word: run `just yui-verify`.
- The Pi's YUP needs updating with the next `just push-pi` (`git submodule update` there), and the player now links libpng too.
- In the other windows Tab does move the focus.
