# TubaRig progress

One short entry per finished sub-step (PLAN.md §8). Everything through 2026-12-30
(milestones 1–14f, the Biomes, and all before the Plugin block) is in
`PROGRESS_HISTORY.md`: not loaded every session; grep it when you need how something old was
built or measured. When a milestone's entries here stop being current, move them there too and
fold their lasting gotchas into the list below.

## Standing gotchas

Collected from the entries in `PROGRESS_HISTORY.md`; still true as of 2026-12-31.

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
- Play with `just run-release`: the human's full rig needs about 88 % of the CPU time in Debug at
  512 samples, 10 % in Release. Such dropouts aren't in a take's heard.wav.
- Don't run two `just` gates that configure at the same time: one fails in CMake.
- Tests run as parallel shards: give each test's temporary file its own name.

**Gamepad**
- Only the gamepad poll thread may call SDL gamepad functions (it starts the subsystem and is the
  only producer of both queues). YUP's own pump is ≤ 60 Hz.
- macOS asks for Input Monitoring the first time a gamepad is replugged; approving it quits the
  app. Run gamepad tests through the bundle (`open`, as `just gamepad-rate` does).
- Elite 2 paddles arrive as independent P1–P4 over Bluetooth in Profile 0 (all LEDs off) or an
  unmapped profile with SDL HIDAPI enabled (`YUP_ENABLE_SDL_HIDAPI ON`); active profile slots 1–3
  remap them in firmware.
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
- JB's Freeze doesn't mute new input (the other variants' does): it piles into the loop. A new
  Delay variant must be a `DelaySource` (an `EchoBlock`: call `loopGainNow`); `getLoopLevel()` is
  for the audio thread only.
- A Stutter engaged while its input is silent holds the silence, and with Dry mode Gated mutes
  whatever comes next until it is released.
- Pitch inlets never sum or fade (the last cord wired wins; no note holds the last one). Only the
  pitch comes from the cord: playing state, envelope and onsets stay the engine's.
- `AudioPorts::maxPorts` is 4; Filter and both Loopers use all four inlets. Loopers' `fx` /
  `mod fx` (`BlockInfo::fxInlets`) take the wets of effects before them; leave that Delay's `dry`
  unwired (it carries the Stutter's repeats too).
- A param that takes a note length uses `subdivisionChoices` (extra choices after it), so an
  index means the same everywhere.
- Fundamental goes after everything that filters: phase shifts make its sine partly cancel.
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
- Layer's `latch` looks at the layer at the moment of release: back where the press began, nothing
  latches. GateState's `open` and `closed` are both off while the gate moves: wire both into a
  ChangeWhen (`on`, `off`) to hold through that.
- Don't group Targets to save boxes (the human had it removed): the fan-out must stay visible.
- Ports count from 1 on screen and in descriptions (`"when" (in3)`), from 0 in files and the AI
  tools.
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
- Bindings are at v4 (`BindingModel.h`; grouped Targets split): builds from before refuse them.
  Rig v13 changed the Sampler's `roll` indices (Off is 19); bindings that send it aren't migrated.
- Rig fixtures must be schema v1 (a preset test checks), where an Env Follower keeps its inlet
  cord only with `source` 1.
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
- `measure_blocks`: the output meter is a block's first outlet (a dry/wet block's wet): read a
  Crossover's highs as the input of what they feed. RMS counts silence, so give `from_s` / `to_s`; the first reply is
  usually `pending` (`get_job`).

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
- The Gain Strip's red light means a sample peak at 0 dBFS or over; the bar's red zone starts at
  -1 dB but follows the RMS.
- The toolbar's status text is hidden in narrow windows (1280), and the Biome button moves into
  `>>` below about 1750: don't rely on `flash (text)` alone to answer a click.
- Open a side panel's menu with `panelMenuOptions (*this, area)` (`app/ui/PanelMenu.h`), never with
  the panel as its parent (it gets cut off).
- Anything new that sets `Canvas::offset` must call `stopGlide()`. Option is taken (Learn).
- Windows that float over the main one use `app/ui/FloatAbove` (macOS child windows, no minimise
  button), not `SDL_SetWindowParent`: SDL shows a focused child again as it hides it.
- `yup::Component` is opaque by default: one that doesn't fill its area calls `setOpaque (false)`,
  or YUP asserts.
- `Path::cubicTo` takes its controls first, `quadTo` its end first: swapped, curves look faceted.
- A scratch home without `view-state.txt` can open with the Rig out of view: write one
  (`rig single 60 60 60 60 60 60 0 0 0 0 0 0`).

**Biomes (`docs/BIOMES.md`, `PLAN_BIOMES.md`)**
- PD is the default and must not change: compare captures (`scripts/capture-biome-matrix.sh`;
  flags `--biome`, `--theme`, `--view`, `--zoom`, `--snapshot`). Measure paint with
  `scripts/biome-bench.sh`; the 64-box dense Bindings fixture is the tight one.
- `--snapshot`, Gallery previews and Reduce Motion show the still pose at t = 0; High Contrast has
  no critters. Look at moving things live. Animated canvases repaint at ~30 Hz.
- `yup_yui_tool verify` skips drawings no document uses, and a misspelled custom palette colour is
  silently transparent: put every drawing in a sheet. Never add rows to `biome_sheet.yui` (near
  Metal's 16,384 px limit); use `biome_sheet_living.yui`.
- High Contrast labels stay opaque white (blue selected text misses 7:1).
- Dragging sets `boxes[i].pos` directly in `Canvas::mouseDrag()`: caches must notice that too.
- Saved positions are never rewritten, so taller boxes (28–34 u) can overlap in tight layouts.
- Port inset (`BoxMetrics::portInset`): Drafting, Loom, Mecha HUD and others stamp their ports in
  the `.yui`, which assumes 4.5; change that and the native port code together.
- Routers: `LoomRouter` orders only the cords of one outlet. `StreetRouter` (Underpass) routes
  every cable again on each move (about 20 ms on dense Bindings in Debug, under 2 optimised); a
  corner without tangents in its route is a junction and gets a dot. Clicks follow the flat street.
- Critters carry state from frame to frame (`LivingEcology`: treks, slips, `KoiBody`): a pose isn't
  a function of patch, view and time alone.

**Capture, replay and candidates (milestone 12, `PLAN_CAPTURE.md`)**
- Rec restarts the engine fresh (`restartFresh`: cuts tails, loops, latches) and holds the
  bindings while it fades. Rec's stop and a replay's stop or end do the same: a loop you meant to
  keep ends too. Anything that applies a GraphAction while a take records must call
  `Engine::saveTakeRig`. Mouse drags set params directly; only the commit counts as an edit.
- Replay is exact only from the take's start, with its rig and bindings, the take's rate, a
  buffer no smaller than the take's and a take recorded after 12c. Takes from
  before 2026-12-28 (variant swaps) and 12-31 (a sidechain's source deleted) differ from such an
  edit on. Release replay of a Debug take nulled so far, but float results may differ between build configs: when one doesn't null,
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

## Script: effects written while the app runs — 2026-12-31

**Built.**
- One block, **Script** (Utility): runs an effect written as text in YDSP, YUP's language for sound. Its Script row in the Inspector offers six examples (`presets/scripts/`), your own files (Application Support/TubaRig/Scripts), any file, or the editor. In the editor, Cmd+Return (Run) compiles the text and tries it on a second of sound; if it is fit to play it takes over while you play, one undo step. If not, the old one plays on and the lines at fault are marked.
- The text is saved with the rig. Its params are ordinary ones (Targets, takes, the AI). A script can also hear the sidechain, `mod`, the note you play, how loud you are, and the tempo.
- Nothing leaves it louder than +6 dBFS; one that puts out NaN is silent for a moment and starts afresh.
- For the AI: `get_script` (without an id: how to write one) and `write_script`. `tubarig-render` on the Mac runs scripts too, so candidates and measurements hear them.
- The engine knows only `engine/core/ScriptHost.h`; the compiler is `scripting/YdspHost`. The Pi player passes the sound through and says so.

**Checked.** `just build`; every `just test` and `just rtsan` test and all 28 RTSan renders pass (parallel shards, the timing-sensitive tests alone); swap-test and edit-test at 32/64/128, replay-test and canvas-fps pass. New: `Script.*` (each example at three rates and blocks of 1 to 2048), `ControlEdits.WriteScript`, `scripts.tubarig.json`. By hand in a scratch copy: example chosen, an error shown and mended, Run twice over a metronome playing into VB-Cable, undo, the block deleted and brought back, saved to a file, quit. Not tried: a tuba, by ear, the AI in the running app, `just run-release`, a take with scripts, the player on the Pi (not built there).

**Try.** Drag in a Script, choose Note Ring, play a scale: the bells follow you. Then Edit..., change a number, Cmd+Return.

**Gotchas.**
- The Pi needs this build (`just push-pi`, `just build-linux`) before it gets a rig with a Script: an older player skips the block, which breaks the chain.
- Compiling takes 15 to 50 ms a script, the first time a rig with it loads.
- A param is found by its name in the text: rename it, and its value is lost and its Targets turn red (they never fall back to another Script's).
- Only `std.*` imports: a rig carries all it needs. No MIDI notes.
- A new text starts afresh: an echo's old repeats ring out, the new one's line is empty.
- The params are set by slot *and type* (`YdspHost`: YUP ignores a setter of the wrong type without a word).
- Release signing with a hardened runtime will need `com.apple.security.cs.allow-jit`.

## The manual: a docs website — 2026-12-31

**Built.**
- `manual/`: thirteen pages for players (installing, first rig, the views, takes, plugins and scripts, AI, shortcuts, troubleshooting) and a reference of every block, made from the app's own help texts at each build (`tubarig-render --describe-blocks`, `scripts/docs/reference.py`).
- MkDocs Material, with versions by Mike on this repo's `gh-pages` branch. `just docs`, `just docs-check`, `just docs-deploy`, `just docs-screenshots`.
- `--snapshot` takes `--panels` (keep the sidebars) and `--select BLOCK`.

**Checked.** `just build`; every `just test` and `just rtsan` test passes (parallel shards, the timing-sensitive tests alone); canvas-fps passes; `just docs-check`, and the pages looked at in a browser, wide and at phone width. The engine didn't change, so its RTSan renders and swap-test were not run. A trial publish in a scratch clone. Not tried: following the pages on another Mac, and with a real gamepad.

**Try.** `just docs`, and read "Your first rig" beside the app.

**Gotchas.**
- Published as `dev` on https://tubarig.sousastep.quest (publish again only when the human asks). The `CNAME` file on `gh-pages` holds that address: keep it.
- `docs-deploy` publishes `dev`; a release is `just docs-deploy 1.0 latest`, and visitors land on it from then on.
- The pictures of the Presets, Takes and Script windows and of Perform are taken by hand (a scratch copy playing a recording through BlackHole into VB-Cable).
- The reference leaves out the developer notes in the blocks' source lines ("rated 5"), which the app still shows.
- Material for MkDocs gets fixes until May 2027; its makers' successor, Zensical, reads the same `mkdocs.yml`.

## Octaver Sub locks to the horn — 2027-01-01

**Built.** The Sub's three voices ran at the right pitch but from a random phase, so the same note met your own sound differently each time. Now they cross zero with the fundamental of the block's input (`PhaseLock`, as Fundamental uses it; new: `getPhase()`). The oscillator keeps its own Glide and is pulled to the lock: at once while the block is silent, else bending the pitch by a semitone at most, and not while a glide is more than a semitone from its note. The level doesn't dip meanwhile (Fundamental's `aligned` fade isn't used). Settings, outlets and latency (none) are as before.

**Checked.** `just test`, `just rtsan` (all renders), `just swap-test` and `just replay-test` pass; no help text changed, so `docs-check` was not run. New: `Octaver.SubLocksToTheNotesPhase`, `SubLocksAtEveryRateAndBlockSize`, `SubSlursSmoothlyAndLocksAgain` (Glide 0, 15 and 200 ms), `SubHoldsItsNoteWithoutAPitch`. On the two tuba recordings, -1 octave against the dry 50 ms into each note: the phase agrees from note to note by 0.99 (low chromatic, 5 notes) and 0.89 (F major scale, 25 notes), where 1 is always the same; before, 0.45 and 0.05. Not tried: by ear, a tuba live.

**Try.** Octaver Sub with the 12th up, tongue the same low note several times: each should have the same colour. Then slur fast: listen for a small scoop at the start of a note.

**Gotchas.**
- On a slur the voices may bend by up to a semitone while they find their place (mostly within 50 to 100 ms on the recordings), most on the 12th. The limit is `semitone` in `SubOctaver::tick`.
- An octave down fits the fundamental in two ways and two octaves in four; it takes the nearest, so the sub's first half cycle can go up or down.
- Tone turned low shifts the voices' phase (most on the 12th), and so does a filter after the block on one outlet only.
- The 12th lines up with the fundamental, not with the horn's own 3rd harmonic: the two can still partly cancel, but the same way each time.
- A take with an Octaver Sub recorded before this replays differently.

## AI control of the Visuals canvas — 2027-01-01

**Built.** The AI reads and edits the Visuals as it does the Bindings, with ten tools of the same shape (`get_visuals`, `list_visual_blocks`, `add_visual_block`, `connect_visual`, `set_visual_settings` ...); `undo` and `arrange` take `which: visuals`, batches fold there too, and `status` names visuals that don't run or read something that isn't there. The app goes to the Visuals view and flashes each edit. A Look's rows ("song 0.2..0.8") are checked before anything changes. Bindings and Visuals share one code path (`Controller::editBlocks`, `EditCanvas`).

**Checked.** `just build`, `just docs-check`; every `just test` and `just rtsan` test and all 28 RTSan renders pass (parallel shards, the timing-sensitive tests alone; `Layout.HundredBoxesAreQuick` failed once right after the load, passed three times alone); canvas-fps passes. New: `ControlVisuals.*`. By hand in a scratch copy, through `tubarig-mcp`: a VFX Send, a Look, Scenes, a Palette and an LED Bell built in one batch and tidied; Cmd+Z took back the tidy, then the build. The audio path didn't change: swap-test and replay-test were not run. Not tried: a real bell (it was off), a Claude session using the tools, the player on the Pi (not built there).

**Try.** AI on, a new conversation: "Make the bell's arms grow when I play louder."

**Gotchas.**
- Restart a Claude session to get the new tools.
- Candidates have no visuals: these tools take no `target`, and always edit the live canvas.
- The AI can't see the bell or press a block's button (Scenes: Draw again).
- A new tool for the Visuals must be listed in `isVisualTool` (`ControlProtocol.cpp`), or it is offered a `target`.

## LooperState `ended` / `played_out`, and AllNew — 2027-01-01

**Built.** What "a new song once both loops have ended, one of them by playing out" took 18 blocks for now takes an `or` and one new block, on either canvas.
- LooperState has two more outlets, both gates: `ended` (out6), on once the looper has stopped, finished or cleared, until it is used again; `played_out` (out7), the same but only if the loop finished.
- **AllNew** (Logic): fires once all its wired inlets are on, each having come on since it last fired. `when` (in5) must be on too, but may have been on all along.

**Checked.** `just build`, `just docs-check`; every `just test` and `just rtsan` test and all 28 RTSan renders pass (parallel shards, the timing-sensitive tests alone); swap-test and edit-test at 32/64/128, replay-test and canvas-fps pass. New: `AllNewBinding.*` (one plays the new-song wiring at random against the rule in plain code). Not tried: in the running app, with real loopers in a rig.

**Try.** Each LooperState's `ended` into an AllNew, both `played_out` through a Logic `or` into its `when`, its outlet into Scenes' `new_song`.

**Gotchas.**
- It can't be a reset inlet on LooperState: feeding the new song back would be a loop, which the compiler refuses.
- An Overdub looper never gives `played_out`, as it never gives `finished`.
- Switching the power off makes a LooperState on the Visuals canvas forget what ended.
- The Pi needs this build before it gets visuals or bindings with an AllNew. A Claude session started before it knows the new block once the app is restarted.

## Gamepad input display: Kenney Xbox prompts — 2027-01-01

**Built.** Replaced the schematic gamepad display with an ergonomic Xbox-style visualizer inspired by SousaFX-rnbo, using 47 original CC0 PNGs from Kenney's Input Prompts 1.5A (`Xbox Series/Double/`, plus `License.txt`, embedded app-only via `TubaRigGamepadArt` in `app/resources/gamepad/`) and native YUP ellipses for the stick travel rings (no Emojione SVG needed). Designed by Codex; implemented and polished by Claude Opus 5.6.
- Shows every control TubaRig previously reported: header (replay / controller name / disconnected), continuous LT and RT (bottom-up fill clip + horizontal meter + `0.00` readout), LB and RB, radially clamped L and R stick caps with inverted + double-ring LS/RS click states and raw coordinate readouts, 8-way D-pad with independent 4-arm clipping so diagonals light both arms, Y/X/B/A diamond (tinted for >= 4.5:1 contrast per biome; monochrome in High Contrast / Differentiate Without Color), View/Xbox/Menu/Share, and explicit P1–P4 Elite paddles (`rightPaddle1`/`rightPaddle2`/`leftPaddle1`/`leftPaddle2`) with inverted pressed labels.
- Pure headless `app/ui/GamepadLayout.h` and `app/ui/GamepadColors.h` handle geometry (short 84–167 px, compact, ergonomic, and spacious modes, plus a parent height allocation safeguard so Visuals never crushes the pad), stick clamping, trigger/D-pad math, and face contrast across all 15 biomes × 3 modes. `app/ui/GamepadArt.h/.cpp` decodes all 47 PNGs once at startup with fallbacks if missing.
- `app/ui/BellPreview.cpp` skips drawing the disc below 8 px; `app/ui/MidiMonitorView.cpp` vertically centers its header when squeezed to 20 px; `app/Main.cpp` adds snapshot-only `--gamepad-demo <idle|active|alternate|disconnected|replay>` (requires `--snapshot`) and `justfile` adds `just gamepad-snapshot`.

**Checked.** `just build` (only the known `-lobjc` linker warning), `just test` (100% passed, 387 s), `just canvas-fps 5 --no-audio` (`PASS`, 60.0 fps, 0.69 ms mean / 0.81 ms max paint), and RTSan compile + filtered `GamepadLayout.*:GamepadColors.*:GamepadDemo.*` (46/46 passed). Snapshots reviewed across Perform, Visuals, and Rig in Light, Dark, High Contrast, PD, Mossgrove, Underpass, and Cyberdeck from `1280×400` to `1440×900`, covering all five demo states; Codex reviewed the diff and 8 captures (`PASS WITH MINOR POLISH`), and all 3 polish items were applied and re-checked (ABXY shifted 4 px left for a 6 px Y–RB gap, MIDI header centered at 20 px, `std::popcount` in tests). Not tried: a physical gamepad live, replaying a real recorded take with the new display, `manual/` updates, or running the full 28 RTSan audio renders (no engine/audio code changed).

**Try.** `just run-no-audio` or `just gamepad-snapshot perform dark pd active 1280x760`; with a controller plugged in, squeeze triggers halfway, click a stick while holding it diagonally, and roll across a D-pad diagonal.

**Gotchas.**
- Clicked sticks inset the backing ink disc by 3% so no hairline peeks around the inverted cap's antialiased edge.
- `ControllerState` orders paddles interleaved (`rightPaddle1`, `leftPaddle1`, `rightPaddle2`, `leftPaddle2`); `GamepadLayout.h` maps P1–P4 explicitly, never by enum index.
- All 47 embedded PNGs are app-only (`TubaRigGamepadArt`), not linked into `tubarig-tests`, `tubarig-render`, `tubarig-mcp`, or the Pi player.
- `--gamepad-demo` fails without `--snapshot` and refuses `--split` / `--biome-gallery`; snapshots also fail if any embedded PNG fails to decode.

## Gamepad display: physical Xbox layout & butterfly paddles — 2027-01-01

**Built.** Moved from the SousaFX-rnbo arrangement to the physical Xbox Series / Elite Series 2 layout (geometry and tests only; artwork, colors, mappings and `GamepadView.cpp` unchanged). Designed by Codex, implemented by Claude Opus 5.6.
- **Front:** `LT`/`LB` and `RT`/`RB` sit cleanly above the upper face tier (9 px `RB`–`Y` gap at full size). Center cluster is `Xbox` top-center, `View` / `Menu` flanking below, `Share` centered below them. Upper tier (`L` stick, ABXY) and inward lower tier (`D-pad`, `R` stick) are each horizontally aligned and mirrored around `x = 170`.
- **Bottom paddles:** Replaced the flat row with a mirrored 2×2 butterfly cluster (`P3` over `P4` on the left, `P1` over `P2` on the right), stems 4 px apart at the center and labels on the outside.
- **Responsive breakpoints:** Compact covers 168–219 px (inline shoulders, so Visuals at `1280×760` keeps the physical layout), ergonomic 220–459 px (full size at 380 px), spacious 460 px+. Below 144 px the paddles share the second shelf; from 144 px they sit in their own bottom section.
- Added 11 structural layout tests in `tests/GamepadLayoutTests.cpp` (57 tests across the 3 gamepad suites).

**Checked.** Codex verified the geometry across 404,397 integer sizes (`240–680 × 84–1000`, 0 overlaps / 0 out of bounds) and reviewed 8 snapshots (`PASS`, zero blockers). `just test` (100% passed, 391.62 s), `just canvas-fps 5 --no-audio` (`PASS`, 60.0 fps, 0.89 ms mean / 0.96 ms max paint), and RTSan `tubarig-tests` (`GamepadLayout.*:GamepadColors.*:GamepadDemo.*`, 57/57 passed in 17 ms). Not tried: live physical controller.

**Try.** `just run-no-audio` or `just gamepad-snapshot perform dark pd active 1280x760`; check `visuals` at `1280×760`, `1280×680`, and `1280×400`.

**Gotchas.**
- Existing paddle nomenclature mismatch left unchanged: `GamepadLayout.h` labels `rightPaddle2` `P2` and `leftPaddle1` `P3`, whereas `BindingBlocks.cpp:58` and `BindingEditor.cpp:56–59` label `leftPaddle1` `p2` and `rightPaddle2` `p3`. Decide separately whether to align them.
- D-pad is now equidistant from the left and right stick centers (`x = 111.7` at full size, `130` in separated short mode; `98.3 px` to each stick at full size). Verified with `just test` (384.69 s), `canvas-fps` (`PASS`, 60.0 fps), and RTSan `tubarig-tests` (57/57 passed).

## Elite 2 independent paddles (SDL HIDAPI) and aligned P1–P4 labels — 2027-01-02

**Built.**
- `CMakeLists.txt`: enabled `YUP_ENABLE_SDL_HIDAPI ON` beside `YUP_ENABLE_SDL_JOYSTICK` (native macOS IOKit / Linux hidraw; `SDL_HIDAPI_LIBUSB` stays `OFF`). Previously SDL3 fell back to Apple's `GCController` / MFI backend, which misreported the BLE Elite 2 as `0x02e0` with zero paddles.
- Aligned `GamepadLayout.h`, `GamepadArt.cpp` and `tests/GamepadLayoutTests.cpp` with `BindingBlocks.cpp`, `BindingEditor.cpp` and SDL3: `P1` = `rightPaddle1` (upper right), `P2` = `leftPaddle1` (upper left), `P3` = `rightPaddle2` (lower right), `P4` = `leftPaddle2` (lower left).

**Checked.** Live diagnostic probe (`IOHIDManager` + rebuilt `libSDL3.a`) against the connected BLE Elite 2 (`0x045e:0x0b22`, fw 5.23, all LEDs off) confirmed raw byte 19 toggles `0x01`/`0x04`/`0x02`/`0x08` in order `upper-right → upper-left → lower-right → lower-left` with zero face-button duplication, and SDL3 now opens exactly **1** gamepad (`Xbox One Elite 2 Controller`, `R1=1 R2=1 L1=1 L2=1`, `paddle1:b11,paddle2:b13,paddle3:b12,paddle4:b14`). `just test` (100% passed, 388.62 s), `just canvas-fps 5 --no-audio` (`PASS`, 60.0 fps, 0.59 ms mean / 0.66 ms max paint), and RTSan `tubarig-tests` (`GamepadLayout.*:GamepadColors.*:GamepadDemo.*`, 57/57 passed in 17 ms). Inspected updated `perform` dark/light snapshots confirming `P2`/`P1` over `P4`/`P3`. Not tried: pressing the physical paddles inside the rebuilt `TubaRig.app` window yet (and the Pi player wasn't rebuilt).

**Try.** `just run-no-audio` (or `just run-release`) with the Elite 2 over Bluetooth in Profile 0 (all 3 LEDs off) or an unmapped profile: each paddle lights its own `P1`–`P4` slot and matches `p1`–`p4` in Bindings.

**Gotchas.**
- On the Pi, `just push-pi` and `just build-linux` will also build SDL3 with HIDAPI.
- The `p1`–`p4` labels now match Bindings, Learn mode and SDL3's `paddle1`–`paddle4` mapping everywhere.

## macOS Input Monitoring check and GamepadView notice — 2027-01-02

**Built.** Added `app/ui/InputMonitoring.h` and `app/ui/InputMonitoring_mac.mm` wrapping `IOHIDCheckAccess` / `IOHIDRequestAccess` (`kIOHIDRequestTypeListenEvent`). On normal startup (skipped in `--snapshot`, `--benchmark`, `--biome-gallery`, and `--gamepad-rate`), `app/Main.cpp` requests Input Monitoring if access is `unknown`, then passes the granted state to `GamepadView` and refreshes it on `onActiveChanged`. When denied (and not replaying a take), `GamepadView` reserves an 18 px strip below the pad (when height ≥ 102 px; also shown below the disconnected header) reading `Input Monitoring off: allow TubaRig in System Settings for paddles`. Added `--gamepad-demo denied` (`justfile` comment updated) and two tests in `tests/GamepadLayoutTests.cpp`.

**Checked.** `just configure && just build` (clean), `just test` (100% passed, 385.02 s), `just canvas-fps 5 --no-audio` (`PASS`, 60.0 fps, 0.60 ms mean / 0.65 ms max paint), and RTSan `tubarig-tests` (`GamepadLayout.*:GamepadColors.*:GamepadDemo.*`, 59/59 passed in 17 ms). Inspected `denied` snapshots in Perform (Dark, Mossgrove Light, High Contrast) and Visuals (`1280×760`, hides cleanly when squeezed to 85 px). Also confirmed by the human that Elite 2 paddles now work live in TubaRig once Input Monitoring is granted. Not tried: revoking Input Monitoring on the running bundle to see the live macOS prompt.

**Try.** `just gamepad-snapshot perform dark pd denied 1280x760`; on a fresh Mac without Input Monitoring, TubaRig prompts once and shows the note until access is enabled.

**Gotchas.**
- Debug and Release bundles share the `TubaRig Local Dev` designated requirement, so approving Input Monitoring once sticks across rebuilds.
- If macOS denies `IOHIDDeviceOpen` (`0xE00002E2`), SDL3 silently disables HIDAPI and falls back to `GCController` (`Xbox One Wireless Controller`, zero paddles); remove any stale ad-hoc entry in System Settings → Privacy & Security → Input Monitoring and re-add the signed bundle.

## Gamepad display: tighter header, notice below paddles, no floats/meters — 2027-01-02

**Built.** Tightened and simplified the gamepad input display in `app/ui/GamepadLayout.h`, `app/ui/GamepadView.h/.cpp`, and `tests/GamepadLayoutTests.cpp`:
- Removed the stick axis coordinate floats (`leftCoords`/`rightCoords`/`paintCoordinates`/`showCoordinates`/`shownValue`), trigger floats, and rectangular trigger meters (`TriggerLayout`/`detail::trigger`/`triggerFill`); `LT` and `RT` keep their continuous bottom-up filled Kenney artwork (`triggerArtFill`).
- Removed the downward `offset` in `controllerLayout()` so the controller stays right under the gamepad name header in Perform and Rig views (`6 px` gap at full size, which now settles at `352 px` instead of `380 px`; paddles separate at `128 px` in short mode instead of `144 px`).
- Placed the Input Monitoring notice directly beneath the lower paddles (`contentBottom + 8 px`, clamped within the component height) instead of pinning it to the bottom edge of tall panels.
- Updated `tests/GamepadLayoutTests.cpp` (56 tests across `GamepadLayout.*:GamepadColors.*:GamepadDemo.*`), including assertions for header-to-controller proximity, exact D-pad equidistance across all controller and separated short heights, and notice placement directly below the paddles.

**Checked.** `just build`, `just test` (100% passed, 383.59 s), `just canvas-fps 5 --no-audio` (`PASS`, 60.0 fps, 0.63 ms mean / 0.72 ms max paint), and RTSan `tubarig-tests` (`GamepadLayout.*:GamepadColors.*:GamepadDemo.*`, 56/56 passed in 14 ms). Visually inspected fresh snapshots in Perform (`dark`, `light`/`mossgrove`, `high-contrast` with `denied`), Rig (`dark` `active`), and Visuals (`1280×760` `denied`, `1280×400` `active`). Not tried: live physical controller after this layout change.

**Try.** `just gamepad-snapshot perform dark pd denied 1280x760` or `just run-no-audio`: notice the tighter header gap, cleaner controls without numbers/meters, and the Input Monitoring message directly beneath the paddles when access is off.

**Gotchas.**
- Without coordinate rows, the D-pad's bbox-corner guard in `controllerLayout()` no longer triggers at any height, so equidistance holds exactly across every controller size and separated short size (`>= 128 px`).

## Gamepad display: hide unsupported Share and P1–P4 — 2027-01-02

**Built.** `GamepadInput` now queries `SDL_GamepadHasButton` on the SDL poll thread when a controller activates and publishes a button-support bitmask (`getActiveButtons()`) before delivering `added` (cleared on disconnect). `GamepadLayout.h` adds `OptionalButtons` / `optionalButtonsFromMask()` and hides unsupported `Share` (`misc1`) and `P1`–`P4` slots:
- In short mode without `Share`, `View` / `Xbox` / `Menu` re-center around `x = 170`.
- In short mode without paddles, the lower shelf uses the spacious 4-control spacing (equidistant D-pad even at `84 px`).
- The Input Monitoring notice tucks directly under the lowest visible controls (sticks/D-pad when paddles are hidden, or the lowest visible paddle).
- `GamepadView` applies the active controller's optional buttons (and shows all during take replay or demos unless overridden); `app/Main.cpp` wires `getActiveButtons()` on startup and `onActiveChanged`.
- Added `--gamepad-demo elite2` (no `Share`, `P1`–`P4` shown) and `--gamepad-demo standard` (`Share` shown, no paddles), updated `justfile`'s comment, and added tests in `tests/GamepadLayoutTests.cpp` (59 tests across `GamepadLayout.*:GamepadColors.*:GamepadDemo.*`).

**Checked.** `just build`, `just test` (100% passed, 381.18 s), `just canvas-fps 5 --no-audio` (`PASS`, 60.0 fps, 0.61 ms mean / 0.78 ms max paint), and RTSan `tubarig-tests` (`GamepadLayout.*:GamepadColors.*:GamepadDemo.*`, 59/59 passed in 14 ms). Visually inspected fresh snapshots in Perform (`1280×760`) and Visuals (`1280×400`) for both `elite2` and `standard`. Not tried: live physical Elite 2 or Series X|S controller after this commit.

**Try.** `just run-no-audio` with an Elite 2 (`Share` hidden, `P1`–`P4` shown) or standard Xbox Series controller (`Share` shown, paddles hidden), or `just gamepad-snapshot perform dark pd elite2 1280x760` / `standard 1280x760`.

**Gotchas.**
- `ControllerState` and `GamepadEvent` are unchanged, so capture/replay files stay compatible; replay shows all optional buttons since recorded takes don't store controller capabilities.
