# TubaRig progress

One short entry per finished sub-step (PLAN.md §8). Everything through 2026-12-17
(milestones 1–12 and the batches between) is in
`PROGRESS_HISTORY.md`: not loaded every session; grep it when you need how something old was
built or measured. When a milestone's entries here stop being current, move them there too and
fold their lasting gotchas into the list below.

## Standing gotchas

Collected from the entries in `PROGRESS_HISTORY.md`; still true as of 2026-12-17.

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
- Variant swaps copy params by role tag within a family, whatever the units (a copy clamps).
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
  `RigModel::schemaVersion` (now 12), keep an old-version fixture (the fixtures stay v1 on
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
- Switch MIDI devices on in TubaRig's MIDI... window; YUP's stock Audio settings window has a
  MIDI section of its own that TubaRig ignores. Input slots (16) are kept for the session.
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
- YUP's `StreamingSocket::read (…, false)` leaves the socket non-blocking: big writes need
  `control::writeLine`.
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
- Window bounds (`window-bounds.json`) come from SDL's frame on macOS only (YUP mixes frame and
  client area); the window is placed after it shows, so it may flash centred for a frame.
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
  tempo detection prefers 70–180 BPM near 120 (give `--tempo`); yup FFTProcessor caps at 65536.
- Candidates: `boundParams` aren't computed (no warning that a binding drives a param); Studio
  tools ignore `target`, others refuse a non-live one. Kept render WAVs are capped at 2 GB
  (oldest first); `analyses/` is never pruned. The read-only view's rings are computed when
  shown. Changing B in the Takes window restarts the pass.

## UX and effect pass — 2026-12-19

The human's notes after practising; one commit each.

**Built.**
- Gain Strip: a modulator's meter is its 0..1 value in the solid mod colour (no zones or clip).
- Rec shows the take's size with one decimal (`yup::String (double, 0)` is full precision).
- **C** in the main window clears every clip indicator (Gain Strip and box meters), like T taps.
- Takes window: takes and B renders load on a `Loader` thread (latest wins) with turning dots;
  right-click (or ctrl-click) the waveform drops the region.
- Cursor flicker over another window's buttons: YUP's windows each hover the global pointer; the
  app's input filter drops hover moves for a window another of ours covers
  (`app/ui/PointerWindow_mac.mm`; YUP_UPSTREAM). Found under lldb (`Desktop::setMouseCursor`).
- A palette block's help takes the whole Inspector (name, whole description, ports, params).
- Input: `channel` is a menu of the device's mono inputs; the app switches the chosen ones on
  (`AudioEngine::requireInputChannels`).
- Crossfade A/B: Fade A and Fade B (Equal power | Linear each), no JB; rig schema v10.
- Re-lock (Stutter, LFO JB): 0–50 % never overshoots (zeta 1.5 → 1), 70 % 0.5, 90 % rings, 100 %
  unstable; for zeta >= 1 the loop never approaches the grid faster than w x err.
- (12-21) Right-click a Target on the Bindings canvas: its Rig block is selected, revealed and
  flashed (Split view opens with the Rig side active if the Rig canvas is hidden; a Target whose
  block is gone flashes a message).
- (12-21) Split view: pointing at either palette shows its help in the side panel without a click
  first; the active side doesn't change (`MainComponent::showPaletteHelpFor`), and its panel is
  back when the pointer leaves. Not while a value is being typed in the other panel.
- **Auto Gain** (I/O): Calibrate on, play your loudest; from the first note it listens Listen s,
  then the app sets Gain = Target − loudest 100 ms RMS and turns Calibrate off (one undo step).

- (12-21) **Block names:** click a Rig block's title in the Inspector (or Cmd+R) and type "Drum": the
  box reads **Drum** Delay JB (type and variant dimmed), Targets `Drum Delay.feedback`, the Gain
  Strip "Drum". Only a label (`edits::setName`, Node property `name`, no schema bump): ids, cords
  and bindings don't change. A name that says the type ("Solo delay") doesn't repeat it. The AI
  reads names and the canvas selection (`get_rig`: `name`, `selected`) and has `set_block_name`.
- (12-21) The AI's `arrange` is always its own undo step: refused inside a batch (call it after
  `end_batch`; scope touched still means that batch's blocks), so one Cmd+Z drops a tidy you
  dislike and keeps the build.
- (12-21) **Faded cables:** right-click a Rig cable, Faded (50%): drawn at half strength until
  pointed at or selected; only a look (Cord property `faded`, no schema bump, one undo step).
  Inserting a block fades both halves; a cord that closes a gap is faded if both sides were.
- (12-21) With power off (or no audio) bound params stay blue and locked in the Inspector, and
  Active Bindings lists them, with their saved values: `RigSession::getBoundParams()`.
- (12-21) BPM, beats per bar and swing survive a relaunch (`tempo.json`, written 1 s after a
  change and at quit, not during a replay). Link and Play always start off; loading a
  Performance still sets its own tempo.
- (12-21) **Hover help on the canvases:** with no block selected, pointing at a Rig or Bindings block
  shows its palette help in the side panel (either canvas in Split view, if neither has a
  selection). `Canvas::getPointedBox`, polled by `updateHover` from the main window's timer (not
  `drawUpdate`: it can switch the side panel).
- (12-21) **-inf dB:** a level whose minimum is silence is marked `silentAtMin ({...})` (`Params.h`,
  `ParamSpec::offAtMin`); the Inspector, Active Bindings and the AI show "-inf" there and take it
  typed. Newly truly silent at the minimum: Gain, Metronome Level, Noise Gate Range (-80), BBD Hiss
  (-90). Thresholds, trims and Gain's Mod depth stay numbers.
- (12-21) **Scroll while dragging** (as in Max): hold a block and two-finger scroll or Cmd+scroll, and
  it stays under the pointer; a cord or selection box being dragged follows too. The usual scroll
  limits apply (`Canvas::mouseWheel` moves `downScreen` with the canvas, then redoes the drag).
- (12-21) **Compare** (Bindings, Logic): on while `a` is `>=`, `>`, `==`, `!=`, `<=` or `<` `b`, or the
  `value` setting while `b` is unwired. `hysteresis` (default 0) keeps a greater / less gate on
  until `a` is that far back past the limit; `tolerance` (0.0001) is how close `==` / `!=` count as equal.
- (12-21) **Latch** (Logic): `set` turning on turns it on, `reset` turning on turns it off (together:
  reset); `reset_when`, if wired, makes a reset wait for it (a new set cancels the wait).
- (12-21) **MultiTap** (Logic): `tap1`..`tap4` and `hold` Triggers, `count` (kept; `offset`,
  `default_value` after a hold) and `live`. Each press restarts `window_ms` (300); reaching
  `max_taps` (3) answers at once; only the first press can be a hold (`hold_ms` 500, 0 = off).
- (12-21) **Polar** (Gamepad): `magnitude` 0..1 and `angle` 0..1 clockwise from up (0.25 right), kept
  while the stick is pushed less than `hold_below` (0.05).
- (12-21) **GateState** (Rig): follows a Noise Gate chosen by `node`: `open` while it is fully open
  (or bypassed), `closed` while fully closed, both off while its attack or release runs. "Is the
  tuba playing" with your own threshold, hold and release (`GateSource`, `engine/core/Gate.h`). Its
  node menu, and LooperState's, list only blocks of the right type (`SettingSpec::choices` of a node).

**Try.** `just run`: hover Loop / Show in Finder in Takes (steady hand); select a long take (dots
while it loads); right-click its waveform. Put Auto Gain after the Input, click Calibrate, play
loud for 8 s: a flash says your loudest and the new Gain; nudge the interface knob and calibrate
again: the level after Auto Gain comes back the same. Stick → Deadzone → SplitAxes `up` → Compare
(value 0.7, hysteresis 0.1) → a Target: on past 0.7, off again only below 0.6. Stutter at Re-lock 0–50 % glides in
without passing the beat; 70 % swings past once.
Bindings: Button `held` → MultiTap, `tap1` / `tap2` / `hold` → three Toggles: a single tap answers
0.3 s late; with `max_taps` 2 a double tap answers at once. LB `held` → Latch `set`, its release →
`reset`, Deadzone `inDeadzone` → `reset_when`: on from the press until LB is up and the stick at rest.
GateState on your gate, `open` in place of an EngineInput `is_playing`: it turns on when you play and
off as soon as the gate starts to close; `closed` comes on once its release has finished.

**Gotchas.**
- The Input menu and Auto Gain's flashes were checked by reasoning and tests, not clicked: the
  automation's clicks were refused (a screen overlay app covers the display); hovers worked.
- A block can't edit the rig: Auto Gain's result reaches the model through
  `MainComponent::pollAutoGains` (main window timer), so it calibrates only with the app's
  window open and the audio running; a calibration during a take isn't replayed.
- Show a Rig block away from its box with `edits::spokenName`; box widths count the name
  (`CanvasBox::heading`, `layout::rigLabel`, `bedits::summary (block, rig)`): change them together.
- To try the app without touching the user's rig: copy the state files to a scratch home and run the
  binary with `CFFIXED_USER_HOME=<home>` and `--no-audio`.
- Running test shards with `&` from zsh nices them by 5, which fails `ControlRenderPool.CapAndCancel`.
- UI code asks `RigSession::getBoundParams()`, not the engine's (empty while off).
  `boundParamsOf` (`engine/graph/BoundParams.cpp`) mirrors `resolveTarget` in
  BindingProgram.cpp: change them together.
- `--no-audio` shows 120 BPM whatever `tempo.json` says: the clock only moves in the callback.
- A new dB level reaching -60 must be silent there (`dbToGainOrOff`) and marked: the
  `Levels.MinimumMeansSilenceAndIsMarked` test fails otherwise. Takes recorded before 12-21 with a
  gate shut or a Gain at -60 dB no longer null on replay (they had a -80 / -60 dB residue).
- Polar's `angle` jumps between 1 and 0 at up: a Smooth after it sweeps the long way round.
- Test shards run at once also disturb each other's Link sessions: rerun `Link.*` alone.
- `Layout.HundredBoxesAreQuick` (< 5 ms) can fail when test shards share the CPU: rerun it alone.
- Saved Re-lock values keep their numbers but not their feel (40 % no longer overshoots).

## 13a: build and benchmark on the Pi — 2026-12-22

**Built.** Preset `linux-arm64` (Ninja, clang 19, Release, `build-linux/`), `just build-linux`,
`test-linux`, `bench-linux` (on the Pi), `just push-pi` (from the Mac), and `tubarig-render --bench`
(`cli/Bench.h`: a take, or a rig / Performance over a WAV; `--realtime` paces it, `--swap ID,ID` changes
variants every 5 s). Engine, CLI and tests build on the Pi without errors, about 10 min clean; no YUP
problem to log. The suite passes: 930 tests, as on the Mac, none skipped for needing macOS.

**Numbers.** Share of the deadline, 48 kHz, the human's take, official supply, in the case (it has a fan).
"Repeats" = worst callback after taking each one's best of the passes, so without the system's interruptions.

| Flat out, 2.4 GHz | Block | Average | 99.9th | Worst | Repeats | M4 average |
| --- | --- | --- | --- | --- | --- | --- |
| The take's rig (49 blocks) | 64 | 29.3 % | 38.2 % | 281.6 % (5 over) | 36.0 % | 7.5 % |
| | 128 | 28.6 % | 34.3 % | 39.3 % | 34.2 % | 7.4 % |
| | 256 | 28.1 % | 33.2 % | 37.8 % | 32.7 % | 7.3 % |
| Current rig (51 blocks) | 64 | 32.0 % | 39.7 % | 47.0 % | 40.1 % | 8.0 % |
| | 128 | 31.2 % | 37.7 % | 43.3 % | 38.0 % | 7.9 % |
| | 256 | 30.7 % | 36.2 % | 42.3 % | 36.3 % | 7.8 % |

- Factory presets: average 4–11 %, worst 19.4 % (Gain Stage, 64). Peak memory about 240 MB.
- Current rig paced as a device would, 11.5 min at 64: average 40.6 %, worst 68.7 %, none over. The `ondemand`
  governor sat at 1.9 GHz. At most 55 °C, `get_throttled` 0x0 throughout (flat out: 64 °C).
- The same with the clock held at 2.4 GHz (a busy loop on another core), 60 s each: at 128 worst 44.7 %, 49.4 %
  with reverb and chorus variants changing every 5 s; at 64 worst 96.6 % and 63.9 %.
- Dearest blocks: Overdrive Simper 2.7 %, Chorus Wide ITD 2.1 %, Overdrive Tube Screamer 2.0 %, Reverb
  Coupled rooms 1.5 %, each Limiter Clean about 1 %; bindings, analysis and mixing 3.8 %.

**On the V-mount battery** (2026-12-22, about 45 % charge). Zoom AMS-24 streaming silence both ways, Teensy plugged
in, real-time priority (SCHED_FIFO 80), clock held at 2.4 GHz, current rig, paced:

| Block | Run | Average | 99.9th | Worst | Latest start |
| --- | --- | --- | --- | --- | --- |
| 64 | 60 s | 32.9 % | 44.7 % | 51.6 % | 2 % |
| 64 | 60 s, variants every 5 s | 35.2 % | 53.8 % | 65.0 % | 77 % |
| 64 | 11.5 min | 34.3 % | 49.1 % | 64.9 % (repeats 40.3 %) | 104 % |
| 64 | 60 s, all four cores busy | 35.9 % | 47.3 % | 54.4 % | 5.5 % |
| 128 | 60 s, variants every 5 s | 31.9 % | 44.1 % | 50.6 % | 1.5 % |

- No callback over its deadline, no slowdown, 60 °C at most (67 °C with all cores busy).
- The battery gives 5 V at 3 A (`/proc/device-tree/chosen/power/max_current`), so USB is limited to 600 mA in all; the
  Zoom and Teensy stayed connected. `get_throttled` was 0x50000 from the start: one undervoltage about 7 s into the boot,
  2 s long, none in the tests. The input fell to 4.85 V, 4.78 V with all cores busy (the warning is near 4.63 V).
- **Outcome:** 13b skipped for now (the human: no need to optimize a lot; anything under RNBO's 256 is welcome). Plan
  13c on 128 samples; 64 is worth trying there.

**Not measured.** A full set's length on the battery, or a nearly empty one; the LEDs' load (not checked whether they were
lit); the rig playing through the Zoom, the gamepad (Bluetooth only, the human's plan) and MIDI (13c).

**Gotchas.**
- The Pi's checkout is `~/TubaRig` (`receive.denyCurrentBranch updateInstead`): `just push-pi` updates its files,
  and is refused if they were edited there. The take and rig copies are in `~/bench`, results in `~/bench/out`.
- At normal priority a paced callback often enough starts more than a whole 64-sample block late: 13c needs real-time
  priority. The `performance` governor resets to `ondemand` at every boot: the player's service must set it.
- The take's replay on today's Release build fires 2 graph actions near its end that the take didn't.
- `apt-daily` and `man-db` timers are active on the Pi: turn them off for gigs (13c).

## 13c: the headless player — 2026-12-22

**Built.** `tubarig-player` (`player/`, Linux only, built by `just build-linux`): loads a Performance (or `--rig` +
`--bindings`), plays it through the interface chosen by name, saves nothing. `scripts/install-player.sh` (sudo, on the
Pi) makes it a boot service; its rig and settings are in `~/.config/TubaRig/player.conf`.
- `shared/`: what the app and the player both use, moved out of `app/` (gamepad, MIDI, OSC, AI control, `RigSession`,
  `MeterBank`), plus `LiveInputs` (the callback's gamepad and MIDI side), `AutoGainPoll`, `ControlStatus`, `LoopbackProbe`.
- `player/AlsaDuplex` instead of YUP's ALSA device (why: `YUP_UPSTREAM.md`): real-time priority, 2 blocks of output
  buffered, xruns counted. When the interface goes, it tries again every second, and the rig carries on where it was.
- The main window's timer work, in `Player::timerCallback`: graph actions, Auto Gain's results, note-offs of deleted or
  stopped MIDI blocks, freeing old plans. Problems and a load line per minute go to the log (`journalctl -fu tubarig-player`).
- Both motors rumble for 0.35 s when sound and gamepad are both there (at boot, and after either comes back).
- AI control is on in the service: `ssh jbaylies@192.168.1.38 TubaRig/build-linux/tubarig-mcp` is an MCP server for the
  Pi's rig, so no tunnel is needed. Its edits are heard but lost at a restart.

**Measured** (48 kHz, current rig with its outputs sent nowhere, Zoom, wall power, nobody playing, no gamepad).

| Block | Load average | Worst | Xruns |
| --- | --- | --- | --- |
| 128, 1 min | 41.4 % | 47.1 % | 0 |
| 128, 3 min while all four cores compiled | 40 % | 62.3 % | 0 |
| 64, 1 min | 40.2 % | 45.8 % | 0 |

The 930 tests pass on both the Mac and the Pi.

**Checked with the human** (2026-12-22, service installed, Elite 2 over Bluetooth): metronome on 3-4 only and drums on both
outs, as wired; every button right, both sticks and triggers full range, both rumble motors; pad off for 10 s and the Zoom
unplugged for 10 s both came back by themselves, no xruns.

**Round trip** (cable, Zoom, 2 blocks buffered, 10 measurements each, all identical): 64 samples 341 = 7.10 ms, 128 samples
389 = 8.10 ms, 256 samples 623 = 12.98 ms. No xruns. 64 gains only 1 ms over 128: stay on 128.

**Cold boot:** 21 s from plugging in to the metronome (the human's stopwatch). The player was playing 6.7 s after the Linux
kernel started, so most of the rest is before it; what takes that time wasn't looked into.

**Playing:** three songs as live, with everything sounding right. The 15 minutes since that boot: average 30-34 %, worst 46.9 %, no
xruns, at most 56 C, no throttling.

**Still open:** the full hour of playing (the human put it off); the player on the V-mount battery.

**Gotchas.**
- A Performance written by hand needs `schemaVersion` 2: a v1 file's tempo is reset to 120 by the migration.
- The interface can only be opened once: stop the service before running the player by hand.
- Exit code 2 (wrong options, unreadable rig) isn't restarted by the service; everything else is.
- A Bluetooth pad on Linux reads full left / up on both sticks until its first report: `GamepadInput::hasReported`.
- Restart the service without sudo: `kill $(systemctl show -p MainPID --value tubarig-player)` (systemd starts it again).
- Paired from a shell with `bluetoothctl` (`agent`, `scan on`, `pair`, `trust`, `connect`); `tubarig-player --gamepad`
  names each press and rumbles on A (heavy motor) and B (light), beside the running service.
- Elite 2 paddles over Bluetooth on Linux: with no profile light lit they come as one unmapped key (0xf0, a bit per paddle) and
  the rig ignores them; with one light lit they are A/B/X/Y, as on the Mac. The profile button is between View and Menu.
- The current rig mutes the metronome and the drum pads while its drum looper plays: one press of B with nothing sounding
  records a silent loop, and the player seems dead. Double-tap B stops it, holding it for 1 s clears it.

## 13d: Export for player — 2026-12-22

**Built.** In the app, **Save > Export for player** makes a folder in `Application Support/TubaRig/exports` (shown in Finder)
with the rig, bindings, tempo, every sample they use (the factory's too) and the rigs its Graph Actions load. From the Mac,
`just send-rig` copies the newest one to the Pi and restarts the player with it.
- `engine/presets/PlayerExport.*`: the export, and which one is newest (by the time written inside, not the file dates). Paths in it are
  relative; `RigModel::resolveFiles` makes them absolute when a file is loaded, so the Mac app opens an exported performance too.
- The player's `PERFORMANCE` is now a folder (`~/rigs`): it plays the newest export that loads, and waits for one if there is none. A
  file or one export still works. It logs `MISSING SAMPLE`, refused newer files ("update this one") and rig channels the interface hasn't got.
- `~/.config/TubaRig/player.json` on the Pi moves channels: `{ "outputs": { "3": 1, "4": 2 }, "inputs": { "1": 2 } }` (from 1; 0 = nowhere;
  outputs that meet are summed; `engine/io/ChannelMap.h`). Not needed on the Zoom.
- `tubarig-render --export-player FOLDER --rig R [--bindings B] [--name N] [--bpm T]` exports from files; `--take DIR --performance P` replays a take
  with an export.
- Read-only overlay: left off (PLAN_PI §4).

**Checked.** 937 tests pass on the Mac and the Pi; `just rtsan` passes (`swap-test` not run: no DSP changed). SousaFX exported on the Mac plays on
the Pi unedited; the human then changed a binding, exported, ran `just send-rig` and played it there: it worked. The human's 115 s take, replayed through an export: identical to the take's own rig on the Mac, and on the Pi
at most -138 dBFS away from the Mac. On the Pi: a dropped-in export starts by itself, a newer file is refused, a missing sample and unmapped channels are logged.

**Gotchas.**
- An export takes the tempo showing: with `--no-audio` that is 120 whatever `tempo.json` says.
- The export's name is the performance's, else the rig's (what the last Load or Save called it).
- If the newest export is refused, the player plays the one before it: read what `just send-rig` prints.
- Old exports stay on both computers until someone deletes them (about 0.7 MB each with this rig).
- A `.tubaperf.json` directly in `~/rigs` isn't an export: it plays only when `PERFORMANCE` names it.

## 14a: signals for the visuals — 2026-12-22

**Built** (`PLAN_VFX.md` §4). Nothing lights up yet: these are the values 14b will send to the bell.
- **VFX Send** (Rig, I/O): `mod` (0..1 as it is) plus `audio` (its level: Floor, Top, Attack, Release), added up, limited to
  0..1. No outlet. Its meter is the value it sends. `VisualSource::getVisualValue()` reads it from any thread.
- **Stutter and both Loopers** carry modulation along with the sound: inlet `mod`, outlets `mod dry` and `mod wet`, read and written at
  the same positions as the audio (reverse, accel, overdub, undo). The memory is allocated by the compiler when `mod` is first wired (`ModLane`).
- **Mod Crossfade:** `curve` 1-8 (1 = as before) and a `mute` inlet (from a Noise Gate's `isGating`). **LooperState:** a `finished` trigger.
- `tubarig-render --take DIR [--rig R --bindings B] --sends OUT.csv` writes what each VFX Send sent, once per callback.
- The human's rig with it all wired: `build-visuals/SousaFX visuals.tubaperf.json` (not in git; made from the rig as it was at 17:28).
  A second Env Window ("visuals", no `gating`, Ceiling 100 %) has its own Target on the same control.

**Checked.** All tests pass (956; 958 with RTSan), and `rtsan`, `swap-test` and `replay-test`. Before and after this change, the 30 fixture rigs
and the human's take on their rig render bit for bit the same; so does the take with the new rig: the sends don't touch the sound.
In that take, bass follows the wobble while playing and goes on with the loop after it, and drum follows each hit.

**Pi.** The 956 tests pass there. The human's take, flat out at 128 samples (8 runs each, in turns): the current rig 32.0 % of the deadline
on average before this change and 32.3 % after it, with nothing wired; the new rig 33.2 %, worst 40 %, and 39 MB more memory. Left out
of those averages: twice, two runs in a row (the new build with the current rig, then with the new one) were about 3 points higher across all blocks,
worst 45 %. The old build's 8 runs never were; six more runs of the new build weren't either. Not explained.

**Try.** Quit TubaRig, `just run`, view Perform, Load perf..., the file above. In the Rig, watch the meters of the three VFX Sends: *bass* moves with the
wobble; loop it and stop playing: it goes on with the loop; Stutter on: it chops with the sound. *drum* jumps on each hit. *solo* follows how loud you
play. The sound should be the same as before.

**Gotchas.**
- An older build refuses this rig ("uses a port that doesn't exist"). The Pi has the new build since 2026-12-22; the player runs it from its next start.
- While you play over a loop, both wobbles add up in *bass*, so it sits near full more often. *solo* also shows quiet
  sounds below the noise gates. Both are wiring, to be judged on the bell (14e).
- A mute on the bass signal belongs before the Stutter and Looper; at the send it would darken a loop that plays on.
- A lane wired in the middle of a loop is silent (0) for what was recorded before.
- `ReplayOptions` / `ReplayResult` edited while a build runs gives a test binary with mixed layouts (nonsense replay failures): touch the header, build again.

## 14b: the visuals engine and the bell — 2026-12-22

**Built** (`PLAN_VFX.md` §3, §6). The app drives the LED bell over USB. There is no canvas yet (14c): visuals are files, `*.tubavfx.json`.
- `engine/visuals/`: the audio thread puts a snapshot every 128 samples into a queue (`VisualTap`); `VisualPlayer` turns them into 260 frames
  a second in stream time (no threads or clocks in it: tests and take replay use it directly); `Visuals` is the thread around it. While the
  audio stands still the show goes on by its own clock: the Rig's signals rest at 0, the Bindings' stay.
- Blocks: **From Rig** (a VFX Send), **From Bindings** (what the new **To Visuals** block in Bindings sends, by name), **LED Bell** (on, max
  brightness 66 %, mask, delay up to 500 ms, USB serial number), and the binding blocks that only shape, decide or read the engine (`canvasOf`).
- **Manual Look** is an addition to the plan: every bell parameter in one block, fixed or driven by a wire. Without it nothing could light up before 14d.
- `BellPort` finds the Teensy by its USB identity, looks again every second after an unplug, skips a frame when the port is full, names the program
  that has the port, and makes the bell dark at quit or when switched off. Perform shows its state under the rig's name (red when something is wrong).
- Never 4 with the angle mask is enforced where the bytes are made (`encodeBell`): 3.5-4.5 divisions become 3 or 5.
- Performances have schema 3, with the visuals if there are any; loading an older one clears the visuals. Exports carry them. The last ones are
  in `current.tubavfx.json`, with backups.
- `Load perf...` also takes a `.tubavfx.json` (only the visuals change); `--visuals FILE` too. `tubarig-render --take DIR --visuals V --bell OUT.csv` writes the frames of a take.

**Checked.** 974 tests pass (976 with RTSan), and `rtsan`, `swap-test` and `replay-test`. The 30 fixture rigs and the human's take render bit for bit as
before, the take also with visuals running; two replays of it give the same 29 958 frames. On the real Teensy: 1560 frames in 6 s, none skipped, at most
0.06 ms per frame. Nobody has looked at the LEDs yet, and the replug was tried with a simulated cable only.

**Try.** `just run`, your rig with the three VFX Sends, view Perform, Load perf..., `build-visuals/Bell follows the tuba.tubavfx.json`. The louder you play, the
further out the bell lights; the wobble makes the three arms wider and narrower; drums make it brighter. Unplug the bell's USB for a few seconds: Perform says so in
red, and it comes back by itself within about 2 s. Quit: dark. With Max's serial port open first, Perform says that Max has it.

**Gotchas.**
- A TubaRig from before today refuses a schema 3 Performance or export: the Pi needs the new build.
- Killed or crashed (not quit), the app leaves the bell lit until something sends a frame.
- From Rig names a VFX Send by its block id (`vfx send3`), not its name; the canvas will offer a menu.
- An edit of the visuals' sources recompiles the rig (it sounds the same). A fresh start (Rec, a replay) restarts the show, so a take's show repeats.
- Test the port only through `BellPort`'s finder argument: `Visuals` with a default `BellPort` lights the real bell.

## 14c: the Visuals canvas and the bell preview — 2026-12-22

**Built** (`PLAN_VFX.md` §5, §8).
- **View: visuals**, between bindings and perform: a third canvas with its own palette, edited like the Bindings (drag, wire, insert, undo, Tidy,
  live values, help). **Load vfx... / Save vfx...** there (`*.tubavfx.json`); Perform's Load takes only performances again.
- One editor for both canvases: `BindingEditor` and its settings panel work on a `BlockDocument` (`app/editor/BlockDocument.h`).
- From Rig's `node` is a menu of the VFX Sends, From Bindings' `name` a menu of the To Visuals blocks. A block whose source is missing is red. Right-click a
  From Rig: its VFX Send is shown in the Rig.
- **Preview** (`app/ui/BellPreview`): beside the canvas, and smaller in Perform once there are visuals. It draws the frames the bell gets, plugged in or not.
  `engine/visuals/BellRenderer` calculates the LEDs as the firmware does; `tests/fixtures/bell` holds 52 frames made by the firmware's own headers
  (`scripts/bell-reference.cpp`), and all match bit for bit on the Mac. Not drawn: the firmware's 40 W limit (a very bright bell is dimmer than the preview).
- LED Bell has `layout` (spiral, spokes), `strips`, `strip_leds`: where the preview puts the LEDs. Spokes always use the angle mask.
- The settings panel (Bindings too) scrolls, and its names get the room they need: Manual Look has more settings than fit.

**Checked.** 979 tests (981 with RTSan), the 26 RTSan renders, `swap-test`. `replay-test` failed once in 4 runs: *full-chain*'s in-app replay had 1289 dropouts (its
offline replay was exact); the next 3 runs passed; not explained further. `just canvas-fps`: 60 fps, also with `--view visuals`. By hand in a scratch copy: add, wire,
undo, menu, typing a value, scrolling. The human compared the preview with the bell: it almost matches, but was seen from
  behind (turning the other way); since then it is mirrored to the front view.

**Try.** `just run`, view Visuals, Load vfx..., `build-visuals/Bell follows the tuba.tubavfx.json`. Play: the preview should move as the bell does. Click ManualLook, set `divisions` to
5: both change at once; Cmd+Z takes it back. Set LED Bell's `layout` to spokes: only the preview changes places.

**Gotchas.**
- `view-state.txt` and `ui-zoom.txt` have more numbers now (visuals canvas last); older files still load.
- The firmware's LED map is the bell from behind: `BellPreview::paint` mirrors x for both layouts, `BellRenderer` keeps the firmware's coordinates.
- Split view stays Rig + Bindings; the AI tools don't see or edit the Visuals.
- `ControlRenderPool.CapAndCancel` fails under `nice` (also `nice just test-linux` on the Pi): run it alone, un-niced.
- `Visuals::programLock` is taken before `lock`, never after.

## 14d: Look, Scenes, Divisions, Palette — 2026-12-22

**Built** (`PLAN_VFX.md` §5, "As built in 14d"). Four blocks on the Visuals canvas (`engine/visuals/SceneBlocks.cpp`, `DrawRow.*`).
- **Look:** one picture. Each line has a mode and a value: `fixed 0.5`; `song` or `change` with a range `0.5..1` or a list `0.7, 0.8` (`inward*3` counts
  three times); `driven`, `mod_1`, `mod_2` with `0 > 1`. A list never gives the same entry twice running.
- **Scenes:** a table, slots down and looks across; click boxes to tick, a name to rename, `lock` to keep a look, `draw_again` for new ones. Blue = drawn for this song.
  Changes go through black (100 ms each way), signals glide over 700 ms.
- **Divisions:** never 4, skips the donut numbers, drifts in time with the bars. **Palette:** the colors. **LED Bell** has an `index_mask` inlet.
- For the human's rig, not in git: `build-visuals/Scenes for SousaFX.tubavfx.json`, an approximation of SousaVFX (its real rebuild is 14e).

**Checked.** 991 tests pass (993 with RTSan), the 26 RTSan renders and `replay-test` (`swap-test` not run: no DSP changed; 14d not yet on the Pi).
100 000 songs keep the rules and give all ten combinations; 600 000 random frames of Divisions never send 3.5-4.5 with the angle mask, and the block itself never goes
between 3 and 5. The human's 115 s take with that file: 18 pictures, each drum hit, bass and solo change as expected; two replays give the same frames. By hand in a scratch
copy: the menus, ticks, lock, Draw again, undo, and a fifth Look added by dragging, one wire and a tick. The human hasn't seen it on the bell yet.

**Pi.** 14c's build passes there, except `Link.StartStopSync`, which failed once while the Mac may have run its own Link tests; `Link.*` then passed 3 times alone.

**Try.** `just run`, view Perform, Load perf..., `build-visuals/SousaFX visuals.tubaperf.json`; view Visuals, Load vfx..., `build-visuals/Scenes for SousaFX.tubavfx.json`. Drum (while the drum loop isn't playing): the drum's look; hold a
note: the bass's; with the bass loop running: the solo's; 12 s of nothing: the idle look. When the drum loop finishes, new looks and colors come. A fifth Look: drag Look
from the palette, name it, wire it to `look_5` of Scenes, click Scenes and tick box 5 for a slot, untick the others there to get it every time that slot shows.

**Gotchas.**
- A Scenes slot takes part only when its `show` or `drive` is wired. A Look wired straight into the LED Bell is fully driven until its `drive` is wired.
- Visuals blocks tick under `TUBARIG_NONBLOCKING` too, though on their own thread: no allocation in `tick()` (RTSan found one).
- A wrong line (`fixed 0..1`) refuses the whole canvas: the old show runs on and the error is shown.
- Settings of kind `hidden` have no line and must be last in the block's list. New block memory: `BlockConfig::data` (visuals only).
- `ScenesTests` tick a compiled canvas by hand (`Canvas`): the quickest way to test a visuals block.
- Don't run `Link.*` on the Mac and the Pi at once: they hear each other.

## Flicker: finer rotation and gradient, in the firmware too — 2026-12-22

**Why.** The human saw LEDs flicker at slow speeds. Rotation and gradient were a byte each and stepped at different moments, so one brightened an LED and the
other dimmed it again; worst with the divisions pattern and both going the same way at like speeds (about 7 % of an LED's brightness, simulated).

**Built.**
- **Firmware** (`~/Documents/Max 8/Projects/sousaVFX-teensy/SousaVFX`, `76b1f2f`, pushed): `rotationLo` and `gradientOffsetLo` at the end of
  `VFXParams` (20 bytes; 18 still work, so Max and the Pi's old sender do too). Palette color, fades and brightness are now multiplied at 16 bits and rounded
  once: finer steps through FastLED's 8-bit `ColorFromPaletteExtended` still flickered. The divisions pattern no longer uses the frame before's angles.
- It answers a frame of the single byte `?` with `SousaVFX 20 <longest frame in us>`. `BellPort` asks when it connects and every 10 s; without an answer (old
  firmware) it sends 18 bytes and says so under the preview.
- `BellRenderer` does the same math, so the preview shows the new firmware. The fixture was made again from the new headers; all 52 frames match.

**Checked.** 993 tests (995 with RTSan). In the simulation (44 speed pairs, 4 patterns, 2 brightnesses) what is left of the up and down is what a perfect
picture has. The firmware compiles for the Teensy 3.2 (`arduino-cli`), and the old one on the real bell was recognised as old. The human uploaded it: the flicker is gone (at most 2.7 ms a frame, of 3.8).

**Try.** Upload the firmware (quit TubaRig first), `just run`: under the preview it says "LED bell connected, x ms a frame". It must stay under 3.8 ms, or frames are dropped.

**Gotchas.**
- Width, radius, curve and the fades are still a byte each: a slow signal on them can still step.
- A `BellBytes` test frame needs 20 values; `tubarig-render --bell` has two more columns.

## 14e: SousaVFX as a factory file — 2026-12-22

**Built.** `presets/factory/SousaVFX.tubavfx.json` (Load vfx... opens that folder now): the human's patch from Look, Scenes, Divisions and Palette blocks. What the
blocks lacked is in `PLAN_VFX.md` §5, "Added in 14e". The original patch, run as C++ outside Max (`scripts/sousavfx-reference`), was the reference; what it corrected is in §2.6.
- Not in git: `build-visuals/SousaVFX.tubaperf.json` (the human's rig as of 21:17, plus a To Visuals block `bass loop stutter` on `scale10`, and these
  visuals) and `build-visuals/Seam, new and old.tubavfx.json` (5 and 4.98 divisions in turns, 5 s each: with and without the ×256 fix).

**Checked.** Both given 50 made-up songs: same looks per slot, patterns, speeds, ranges, fades and colors. The human's 115 s take: once the drum level isn't smoothed twice
(README there), all 6 of our look changes come within 0.02 s of the original's; the original has 4 more (2.47 and 3.97 s, where tuba and drums start
together; 13.59 and 14.71 s, a short drum gap). 995 Debug tests and 997 with RTSan, 7 of each skipped (six `Link.*`: another Link app was on the network);
26 RTSan renders and `replay-test` pass (`swap-test` not run: no DSP changed). In a scratch copy: the panels and new menus. Not on the Pi. The human hasn't played it yet.

**Try.** `just run`, view Perform, Load perf..., `build-visuals/SousaVFX.tubaperf.json`, and play a set. First the seam: view Visuals, Load vfx..., the seam file.

**Gotchas.**
- The factory file names the human's blocks (`vfx send`, `looper2` ...). In a rig without them the sources are red, and From Bindings needs a To Visuals named `bass loop stutter`.
- For no seam at all: LED Bell `mask` index, and delete the wire into `index_mask`.
- The 14d demo's gradient and rotation numbers are bars per turn used as turns per bar: its colors run up to 16 times too fast.
- Block settings can't have two wires into one inlet, also triggers: join them with Logic `or` and Edge.

## 14f: the visuals on the Pi — 2026-12-22

**Built.** `tubarig-player` runs a performance's visuals and drives the bell (`oscserial` and RNBO aren't needed). `--no-visuals` leaves them out,
`--visuals FILE` goes with `--rig`. The log says when the bell comes and goes (trouble once it has lasted 1.5 s), which sources a rig hasn't got, and per minute
"bell 260.0 of 260.0 frames/s": sent of made. `tubarig-render --export-player` takes `--visuals`. No change to the service, so no sudo.
- Fixed on the way: on Linux the black frame at the end could be thrown away when the port closed (299 of 300 frames, about 1 in 8 runs of the test; 0 in 100 since).

**Measured** (the human's current rig, 128 samples, Zoom, wall power, nobody playing, a minute each).

| | Load average | Worst | Bell |
| --- | --- | --- | --- |
| without visuals | 32.4 % | 46.7 % | |
| with SousaVFX | 32.1 % | 35.6-44.7 % | 260.0 frames/s |
| with it, while the test suite kept all four cores busy | 38.7-40.7 % | 80.4 % | 259.9 frames/s |

No xruns in any of them. The visuals thread takes 0.4 % of one core, and no memory to speak of. The Teensy needs 2.8 ms a frame. 995 tests pass on the Mac and the Pi, 997 with RTSan.
The Pi plays an export of the human's rig, bindings and visuals as they were at 22:19 (`~/rigs/2026-12-22 22.19.02 SousaVFX`).

**Try.** Play an hour with the bell on; once, unplug the Teensy for 10 s and plug it in again. Then `ssh jbaylies@192.168.1.38 journalctl -u tubarig-player -o cat --since today`:
xruns should stay 0 and the bell near 260. Unplugged, it says so after 1.5 s; plugged in again, "LED bell connected".

**Not checked:** replugging the Teensy, unplugging the Zoom with the bell on, a cold boot with the bell, the V-mount battery, and that hour.

**Gotchas.**
- A visuals change made on the Mac reaches the Pi only through Export for player and `just send-rig`.
- `Link.StartStopSync` fails in about half its runs on the Pi (beat 1 comes a fifth of a beat late or not on its sample); it has nothing to do with the visuals. Not looked into.

## Five notes from the human — 2026-12-23

**Built.** One commit each.
- **Compare** shows its value after the op (`Compare > 0.1`), not while `b` is wired (`SettingSpec::unlessWired`).
- **Power off** makes the LED bell and its preview dark ("power is off"), frees the bell's port, and the show stands still until power is on.
- **Hover** no longer goes through other apps' windows (`PointerWindow_mac.mm`: the window a click would hit, of every app; overlays don't count).
- **EngineInput** lost `is_playing`: use GateState `open`. Old bindings and visuals (now schema v2) get a GateState on the first Noise Gate in the rig, and an Edge
  if its trigger was wired. The SousaVFX factory file, the human's current bindings and the three files in `build-visuals/` name the "solo" gate (`noise gate3`).
- **Env Follower** follows its inlet when it is wired, else the tuba; no Source. Rig schema v11: one set to Tuba loses the cords it ignored.

**Checked.** All tests pass on the Mac, also with RTSan, and the 26 RTSan renders, `swap-test` and `replay-test`. In a scratch copy: the Compare boxes, Power off and on, and
hovering over, beside and under a TextEdit window, and through Lunar's overlay. The real bell wasn't plugged in to the Mac: its going dark was tried with a simulated cable.
On the Pi all tests pass but `Link.StartStopSync` (as in 14f: passes and fails in turns), and the player runs the new build with last night's export, converted as it loads:
31.9 % average, no xruns, bell 260 frames/s. Found there: on Linux a port closed by us stayed locked (`TIOCEXCL`) while anything else had it open; fixed.

**Try.** `just run`: your pads should lock while you play as before; very soft notes (below the gate's -36 dB) no longer count as playing. Power: off darkens the bell.

**Gotchas.**
- In a rig without a Noise Gate, GateState reads closed: "not playing".
- A build from before today refuses files saved now. Takes whose bindings used `is_playing` no longer replay exactly.
- The bindings from before the conversion: `backups/before-gatestate-2026-12-23` in the app's folder.

## The takes folder, and the project on the NVMe — 2026-12-26

**Built.**
- The project lives in `/Volumes/Dev/TubaRig` (moved from `~/Documents`; `build*/` made again there, as CMake keeps absolute paths).
- **Takes window:** a Folder row with the takes folder, **Change folder...** and **Use default**. Saved as `takes_folder` in `capture.json`
  (`app/ui/CaptureSettings.h`); Rec, the Rec menu and the AI's `list_takes` follow it at once. Takes already recorded stay where they are.
- A chosen folder that is missing (its drive unplugged) isn't created or swapped for the default: Rec refuses, says why and opens the Takes window.

**Checked.** All tests on the Mac, also with RTSan (in parallel shards; `Layout.HundredBoxesAreQuick` missed its time limit once under that load, passes alone). In a scratch copy: choosing a
folder in the panel, the list following it, the saved setting. Not clicked: Use default, and Rec with real audio into a chosen folder.

**Try.** `just run`, right-click Rec, Takes..., Change folder..., pick `/Volumes/Dev/TubaRig_takes`, record a take.

**Gotchas.**
- macOS may ask once whether TubaRig may use files on a removable volume (`NSRemovableVolumesUsageDescription`).
- After a CMakeLists.txt change to `PLIST_ENTRIES`, run `just configure`: `just build` alone kept the old Info.plist.
- The folder panel has no New Folder button (YUP_UPSTREAM): make the folder in Finder first.

## Sampler: one pad, your own samples — 2026-12-26

**Built.** The four-pad Drum Sampler is now **Sampler** (Performance, `SamplerBlock`): one pad playing one sample; use as many as you need.
- Its **Sample** row: a built-in sound (kick, snare, clap, tom; synthesized), a WAV file, or a folder of WAV files. The outlet `kick` became `env`.
- **Randomize** (momentary) draws the folder's next sample as RNBO's `urn @norepeat 1 @autoclear 1` (`engine/dsp/Urn.h`): each once per round, and a round never
  starts with the one that ended the last. The first by name plays until then. In one block the draw comes before the hit, so one button wired to both plays a new
  sample each press. What sounds rings on; a held roll keeps its sample.
- A folder is loaded whole (not its subfolders), up to 256 files or 128 MB. The Inspector shows which one plays; "(!)" means some were left out or unreadable (point at the row), and the player logs it.
- TubaRig ships no samples: the Beat Thang WAVs and `factory:` paths are gone. Export for player copies whole folders.
- Rig schema v12, bindings v3: an old Drum Sampler becomes four Samplers (Kick, Snare, Clap, Tom) with its settings, cords and Targets.
- The human's current rig and the two performances in `build-visuals/` name the same four WAVs in `/Volumes/Dev/TubaRig_samples`; as they were: `backups/before-sampler-2026-12-26`.

**Checked.** All tests pass on the Mac, also with RTSan (`Link.StartStopSync` failed once in 3 full runs, then passed 3 times alone), and the 26 RTSan renders, `swap-test`
and `replay-test`. A 6 s take with Randomize on every beat, on the human's four folders, replays bit for bit. The human's 118 s take of 12-25, its WAVs named: the
converted rig is within -136 dBFS of the build before. All tests pass on the Pi too (a clean build takes
19 minutes while the player plays); its player runs the new build from its next start. Not checked: the Sample row and its menus on the screen, nor by ear.

**Try.** `just run`: four Samplers above the drum looper, sounding as before. Click one's Sample row, Folder of WAV files..., `/Volumes/Dev/TubaRig_samples/kick`. Click Randomize, then
Pad: another kick; 16 presses play all 16. In Bindings, LooperState `finished` into a Target on each Sampler's Randomize gives a new kit with each song.

**Gotchas.**
- The draw is seeded by the beat of each press, so a take's replay draws the same samples without anything new in the take.
- Rec, Power off and choosing another file or folder go back to the folder's first sample. Bypass keeps the one drawn.
- Takes, backups and presets from before today that use the factory samples get the built-in sounds, unless their files name the WAVs (`File` children of the Drum
  Sampler; a block that never had its samples changed names none).
- A Target or Graph Action on the old block's bypass or out trim now reaches only the Kick.
- A build from before today refuses files saved now.
- An unreadable sample always falls back to the built-in kick, whatever it was.

## Five UX notes: pointing things out, hold to learn, copy text — 2026-12-26

**Built.**
- **Right-click a Target:** its Rig block is shown as before, and its parameter's row in the Inspector is scrolled to, flashed and then stays filled in
  (other bound rows are only outlined) until a click in the panel or another block (`Inspector::showParam`).
- **Flash** (`app/ui/Flash.h`, every `Canvas::flash`): 2.4 s of a wide glow, a thick ring and three rings closing in from 80 px. Pulses at 1.7 a second (keep it under 3:
  photosensitivity). Reduce Motion: steady, no moving rings.
- **Hold Option** = Learn while held; the button says so, and it learns gamepad and MIDI controls too. The button still toggles. Only Option alone counts, not while a value is
  typed or a candidate is shown (`MainComponent::updateLearning`, 60 Hz).
- **Ports** light blue under the pointer on all three canvases, and so does the one a cord is dragged from.
- **Cmd+C** also puts the boxes' text on the system clipboard (`Drum Delay JB`), a line per block, from top to bottom. Cmd+V still pastes blocks.

**Checked.** All tests on the Mac (in parallel shards; `Link.*` and the timed ones alone). In a scratch copy of the human's rig, light and dark: each of the five; that Learn goes on and off
with Option was read in lldb, not seen on the button. Not run: `rtsan`, `swap-test` (nothing in the engine changed).

**Try.** `just run`, Split view: right-click a Target. Hold Option and click a parameter: a Target drops, Learn is off again when you let go. Select a block, Cmd+C, paste into a text editor.

**Gotchas.**
- A gamepad control moved while Option is held for something else drops its block (Cmd+Z in Bindings).
- A scratch copy of the app that includes `current.tubavfx.json` drives the real LED bell when it is plugged in: leave that file out.

## Collapsible sidebars and quick-focus keys — 2026-12-26

**Built.**
- **Sidebars:** each has a strip on its canvas side (`app/ui/SideTab.h`), shown only while pointed at when the sidebar is open; a click collapses it to that strip, or brings it back. Six, each remembered (`view-state.txt`): the three palettes,
  the side panel (Inspector / settings, shared by the single views), the controller column, and Split view's right column. The boxes stay where they are on the screen.
  Right-clicking a Target and Cmd+R open the side panel again if it is collapsed.
- **Quick-focus keys** (`engine/graph/FocusKeys.h`): select a block, **Cmd+K** (or right-click it), then a letter but C or T, or a digit; Delete for none, Esc or a click to leave it. The key shows on a
  cap at the box's left. Pressing it, from any view, shows the canvas the block is on, selects it, centres it if it was out of view and flashes it. One block per key over all three canvases.
  Saved with the block (`focus_key`), so it comes along with the rig, bindings or visuals file.
- **T (tap) and C (clear clips) work:** they compared `getTextCharacter()`, which is SDL's scancode (YUP_UPSTREAM). Plain keys also work with nothing focused (at launch, after Esc in a text box).

**Checked.** All tests on the Mac (in shards; `Link.*` and the timed ones alone), `canvas-fps`. In a scratch copy of the human's rig, light and dark: all of the above but the Visuals' keys, Delete and T's tempo
(`--no-audio` always shows 120). Not run: `rtsan`, `swap-test` (no DSP changed). Not on the Pi.

**Try.** `just run`: point at a sidebar's canvas side and click the strip. Select your drum looper, Cmd+K, D; go to Perform, press D.

**Gotchas.**
- An open sidebar's strip lies over the canvas's outer 10 px (the Inspector's, for the controller column): a click there collapses it.
- A build from before today refuses a Rig file with a quick-focus key (its schema knows no `focus_key`); exports for the player leave the Rig's out.
- `focus_key` is a property of a binding block that is not a setting: code that lists settings skips it (`BindingDescription::fromModel`, ControlHandler).
- Several blocks with one key (an undo, files loaded one by one): each press goes to the next. A pasted copy has no key.
- Right-clicking a Target still shows its Rig block: Cmd+K is the way to give a Target a key.
- New plain-key shortcuts go in `MainComponent::keyDown` through `characterOf`, and must be refused by `focuskeys::normalise`.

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
- TubaRig's app target omits YUP's optional `libpng` module (`YUP_IMAGE_FORMAT_PNG` is off), so `--snapshot` falls back to macOS ImageIO.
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
