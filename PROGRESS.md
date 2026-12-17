# TubaRig progress

One short entry per finished sub-step (PLAN.md §8). Everything through 2026-12-13
(milestones 1–10 and the batches between) and milestone 11 (11a–11e-3) is in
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
- New binding blocks need a palette section and their texts in
  `engine/bindings/BindingDescriptions.cpp` (every setting, inlet and outlet; the tests fail
  until they have them).

**Presets and files**
- A new migration: `rig_vN_to_vN+1.cpp`, list it in `RigMigrations.cpp`, bump
  `RigModel::schemaVersion` (now 9), keep an old-version fixture (the fixtures stay v1 on
  purpose; the factory files v1/v2). Bindings have no migrations: a renamed param leaves user
  Targets red.
  Known red after renames: Delay / Granular `mix` (now `delay_send`), Octave-up fuzz `mix` /
  Sideband growl `blend` (now `dry_db`), DJ Filter Sweep's `sweep` / `mod_depth` (sign flipped),
  and Graph Action variant names `Shifter` / `Pitch-hold crush` (now Two-tap / Pitch-hold).
- JSON numbers come back as ints when whole, so a loaded DataTree isn't `isEquivalentTo` the one
  saved: compare JSON text, or two loaded trees.
- Loading a preset clears undo history; the backup ring (`backups/current.01…`) is the way back.
- Factory presets load from the source tree (`TUBARIG_FACTORY_DIR`, samples from
  `TUBARIG_SAMPLES_DIR`) until packaging; they were written by a script, not saved by the app.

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
- Drawing engine state goes in `MainComponent::drawUpdate()`: per display frame (a
  `FrameAttachment`) while the engine runs, else from the 60 Hz timer. On macOS the frame call
  runs on YUP's render thread holding the message manager lock. Scale per-frame decays by its
  `elapsedSeconds` (as `MeterBank::update`). Non-drawing work stays in `timerCallback()`.

## Batch 6: palette hover without flashes, LFO phase retrigger, Metronome without bypass — 2026-12-14

Three notes from the human, with their answers (Retrigger Off|Every|Once; Classic keeps Onset and
Play start; the palette help stays until the pointer leaves the palette).

**Built.**
- **Palette hover help never flashes the hint:** `Palette::hoverAt()`: inside the palette the
  gaps between items, the section headers and the space below keep the last item's help up;
  only leaving the palette clears it. Both palettes (Rig and Bindings), the look unchanged.
- **LFO phase retrigger** (both variants, same ids and roles so a swap keeps them):
  - `retrigger` Off | **Every** | **Once** (Classic: then Onset | Play start, as before) and
    `retrig_grid` 1/4 | 1/2 | **Bar** (default), lines counted from each bar line (1/2 in 3/4:
    beats 1 and 3). `tempo::RetriggerGrid` (`engine/dsp/TempoSync.h`) finds the line's sample
    and exact beat from the block's BeatTracker, so it runs on while stopped.
  - Every: on each line, so a dotted Subdivision repeats the same pattern every span. Once: the
    first line after the param *becomes* Once (Off then Once to re-arm, e.g. a button x 2 into a
    Target); loaded or swapped in as Once, it isn't armed. A transport jump restarts an Every at
    the line at or before the new position.
  - Classic: a synced restart starts the phaser from the line's exact beat; free, the cycle
    starts from the part of a sample since the line. JB: the grid itself is counted from the line
    (`anchor`); on the grid it jumps there (de-clicked), re-locking it snaps, accelerating the
    cycle restarts and runs on. A transport jump puts the grid back on beat 0.
- **Metronome has no Bypass:** `BlockInfo::hasBypass = false`, `bypassParam = "active"`. The
  node keeps the param (indices unchanged) but EffectNode ignores it; the catalog leaves it out
  (inspector, Target menus) and `CatalogEntry::bypassParam` says what a GraphAction bypass sets
  instead (`RigSession::applyGraphAction`: bypass on = Active off).
- **Rig schema v7** (`rig_v6_to_v7.cpp`): LFO Classic's old Retrigger Onset/Play start move to
  3/4; Bar becomes Every + Bar grid, Beat Every + 1/4 grid (a beat is a quarter note); a bypassed
  Metronome becomes Active off. Wobble Bass and the fixtures migrate on load.

**Gates.** `just build` 0 warnings; `just test` pass (+7 `LfoRetrigger.*`: grid lines in 3/4
and 4/4; Classic Every with 1/8. on 1/4, 1/2 and Bar grids at blocks 1/64/333 (values before and
after each line, span-periodic, Off isn't); free-running restart on the line; Once (both
variants) fires on the next line only, re-arms through Off, not armed when loaded; JB Every
follows the restarted grid within 1e-4 at blocks 1/64/333, no step at the line; JB re-lock snapped
by a line; both variants share the params. + `Metronome.NoBypassActiveDoesIt`,
`Presets.LfoRetriggerAndMetronomeBypassMigrate`; Classic Bar/Beat tests moved to Every;
conformance switches a no-bypass source off with its own toggle). `just rtsan` clean (0 warnings),
`just swap-test` PASS (swap and edit at 32/64/128), `just canvas-fps 5 --no-audio` 60.0 fps (paint
1.09 ms). Not checked in the app: the palette hover sweep, the new inspector rows. Not heard yet.

**Try.** `just run`. Sweep the pointer down the effects palette: the help panel goes from block
to block with no "select one block" flash. LFO JB, Subdivision 1/8., into a filter: Retrigger
Every, Retrig grid 1/2: the dotted wobble now restarts every half note, the same each time.
Bind a button: Button (held) → Scale (0..1 to 0..2) → Target `lfo.retrigger` (absolute): each press restarts
it on the next line of the grid. The Metronome's inspector has no Bypass row; Active does it.

**Gotchas for next session.**
- A bindings file Target on LFO Classic's `retrigger` meant the old choices (1 Onset ... 4 Beat);
  now 1 = Every, 2 = Once (bindings have no migration). A Target on `metronome.bypass` goes red.
- The saw's wraps on dotted rates can fall exactly on a sample (e.g. 1/8. at 120 BPM / 48 kHz);
  rounding then moves a wrap by a sample from span to span (tests allow it).
- A block that should lose bypass: `hasBypass = false` and its own toggle in `bypassParam`.

## Batch 7: sidechain inlets, per-cord latency compensation, unsmoothed GR meters — 2026-12-15

Three notes from the human, with their answers (no sidechain on the Clipper; the cord marker is
a break mark; new cords start compensated; the Gate's meter shows how closed it is).

**Built.**
- **Sidechain inlet** (port 1, `sidechain`) on every Dynamics block but Limiter Clipper: Compressor
  Clean, VCA, Vari-mu, Opto; Limiter Clean, Brickwall, Modern; Noise Gate; Transient Shaper LDR.
  - Unwired, nothing changes. Wired, only the detector hears it (linked: the louder channel; a
    mono block keyed in stereo hears both). Audio, Mix, bypass and the `gr` outlet are unchanged.
  - The key gets the same processing the input gets before detection: Clean's SC high-pass,
    VCA's, Opto's voicing, the limiters' Gain, the lookahead, the 2x upsampler (a second one,
    `keyOs`). Vari-mu (a feedback design) hears what its output would be if the key were the
    input. So **a key that is the block's own input sounds bit-identical to no key** (tested).
    In trim stays on the main input only.
  - `PortSpec::sidechain` / `sidechainInput()`; `AudioPorts::connected[p]` (a cord of the rig or
    a ghost link feeds it; a cord fading out doesn't count); `DynamicsBlock::isKeyed()`,
    `keyInput()`. A new cord into a sidechain inlet gets no swap fade (it would read as a level
    dip); removing one switches straight back to the input.
- **Latency compensation per cord** (Rig canvas): right-click a cord: "Latency compensation
  (adds 10.0 ms)", ticked by default. Off, the cord gets no delay and its target doesn't wait
  for it (`RigDescription::Cord::compensate`, compiler step 5/6). One undo step
  (`edits::setCompensation`); saved as `"compensate": false` only when off (no migration);
  paste keeps it. Drawn with a **break mark**, two short ticks across the cord 16 px before its
  inlet. `Engine::getCords()` gives the compiled delays.
- **GR meters unsmoothed:** the meter shows the most reduction since the last frame, with no
  decay (was ×0.85 a frame, ~330 ms to fall from 24 dB), held when no audio block arrived. The
  limiters', LDR's and Clipper's meters read the raw reduction; only the `gr` outlet keeps its
  1 ms / 50 ms follower (`publishGainReduction (audio, n, follow)`). The **Gate's meter** is how
  closed it is (full = its Range; `gainReductionMeterRangeDb()`), like its `isGating` outlet.
- Port tooltip for the sidechain inlet (all four types); the Gate's description says how to use
  it as lookahead. Fixtures `dynamics` and `limiters` gain sidechain cords from the Input (some
  uncompensated), rendered by `just rtsan`.

**Gates.** `just build` (0 warnings), `just test` pass (+9: `Sidechain.*` the catalog, keyed by
its own input = unwired within 1e-6 for all nine, a silent key keeps the gate shut and the others
from reducing, a loud key compresses a quiet input, unwiring returns to the input;
`CordCompensation.*` 0 vs 480 samples of delay, the main path sets the latency, the burst passes
the gate whole when the key is early and loses its start when not, a block fed only by an
uncompensated cord starts at 0, saved / loaded / undone / pasted; `GainReductionMeter.*` the
meter shows the raw step while the outlet follows, no-reading sentinel, the Gate's range),
`just rtsan` clean (0 warnings), `just swap-test` PASS (one earlier run failed on a single
181 %-of-budget block, timing jitter; three reruns clean), `just canvas-fps 5 --no-audio`
60.0 fps (paint 1.11 ms). Not checked in the app: the cord menu, the break mark, the meters.
Not heard yet.

**Try.** `just run`. Put a Noise Gate late in the chain (after a Clean Compressor with Lookahead
10 ms, or a Limiter), wire the Input also into the Gate's right inlet (`sidechain`), right-click
that cord and untick Latency compensation: a break mark appears, and the gate now opens before
each note reaches it, so attacks come through whole. Watch any compressor's or limiter's GR bar:
it now drops as fast as the gain comes back. The Gate's bar fills as it closes, all the way down.

**Gotchas for next session.**
- A limiter keyed by something quieter than its input no longer holds its ceiling (Modern went
  +1.9 dBFS in the limiters fixture); Clean and Brickwall still clip at it.
- The 2x blocks' key runs through its own upsampler: a key wired mid-stream starts it from
  silence (a few samples of transient in the detector).
- Inserting a block on an uncompensated cord, or extracting one, makes compensated cords
  (the flag isn't carried over).
- Vari-mu idles at about 0.3 dB of reduction on silence (its model), keyed or not.

## YUP bump to v3.0.0, drawing on frames — 2026-12-15

An upgrade task of its own (AGENTS rule 10). YUP `d138723b` → `v3.0.0` (`cb65d96a`). Only 5 commits:
almost all of 3.0 (YUI, the module split, `FrameAttachment`, the resizable divider, DataTree
batch transactions) was already in d138723b. New: a faster `NamedValueSet` (keeps insertion
order, so saved JSON is unchanged), `SHA256`, a YAML fix, version numbers, YUI tooling.
`patches/yup/` is still empty.

**Built.**
- The bump needed no source changes. No workaround became removable: the open entries in
  `YUP_UPSTREAM.md` (accessibility, the 60 Hz pump, frame vs client bounds, OSC, the Audio
  window's MIDI section) are all still open at v3.0.0 and say so. No new gaps found.
- **Drawing on frames** (the human's pick of the refactors YUP 3 offers): `MainComponent`'s
  meter, canvas, Bindings, Active Bindings and Gain Strip updates moved from the 60 Hz timer to
  `drawUpdate()`, run by a `yup::FrameAttachment` while the engine runs (or a benchmark forces
  redraws). The attachment is inactive otherwise, so an idle window skips frames, and the timer
  then calls `drawUpdate()` itself to catch changes. A repaint made in the frame call lands in
  that same frame (the timer's landed one frame later). The timer keeps graph actions, garbage,
  MIDI, Learn, power and status work.
- `MeterBank::update (elapsedSeconds)`: the peak decay (0.85 per 1/60 s) and the RMS smoothing
  now follow the time since the last frame, so meters fall at the same speed at any display rate.
- `canvas-fps` reports "every display frame requested" (it no longer requests 60 Hz itself).
- Not adopted (the human's call): `ResizableDivider` for Split view, `DataTree::BatchTransaction`
  for multi-block edits, YUI.

**Gates.** `just configure`, `just build` 0 warnings; `just test` pass (plain bump and with the
refactor); `just rtsan` clean; `just swap-test` PASS (32/64/128); `just canvas-fps 5 --no-audio`
60.0 fps (paint 1.02 ms mean, longest gap 18.5 ms) and `just canvas-fps 5` with live audio 60.0 fps
(paint 0.82 ms). CPU (`top`, Debug): idle `--no-audio` ~3.5 % (was ~3 %), live with audio 76 %
(was 75–110 %). Not checked by eye: the meters' fall speed.

**Try.** `just run`: everything should look and feel as before; meters fall as before.

**Gotchas for next session.**
- See the new UI standing gotcha: code that draws engine state goes in `drawUpdate()` and may
  run on the render thread (with the message manager lock held).

## Batch 8: bound params reveal their Targets, Option-click learn, Learn flash — 2026-12-15

Three notes from the human, with their answers (Option-click, not Shift: Shift-drag stays the
fine drag; Split view only for the reveal; a fading ring, held steady with Reduce Motion).

**Built.**
- **Flash** (`Canvas::flash`, `flashSeconds` 1.5): a 3-px ring in `theme::colors.focus` around
  the boxes, full for the first half second, then a raised-cosine fade (held full, then gone, with
  macOS Reduce Motion). It doesn't select. A `FrameAttachment` on the canvas repaints it each frame
  only while a flash runs.
- **Learn flashes what it drops:** `BindingEditor::add (…, learnt)`: every Learn drop (gamepad,
  MIDI, a clicked param) is revealed (when the canvas shows) and flashed via
  `BindingEditor::highlight (ids)`, which first rebuilds a canvas left stale while hidden.
- **Option-click an inspector row** learns it, as if Learn were on for that click: a Target
  drops (`Inspector::onParamClicked` gained `learn`, from `isAltDown`). It doesn't change the view;
  the status line says "learned node.param".
- **Click a blue (bound) row** (Learn off): `Inspector::onBoundParamClicked`; the main window
  switches to Split view if the Bindings canvas isn't showing (the Rig side stays active, the
  Inspector stays put), then pans to and flashes every Target writing that param. Deferred with
  `callAsync` (Split view reparents the Inspector during its own click).
- `Engine::BoundParam::targets`: the ids of the Target blocks that write each bound param (in run
  order; unresolved Targets write nothing).

**Gates.** `just build` 0 warnings; `just test` pass (+ `Bindings.BoundParamsNameTheirTargets`:
two Targets on Mix and one on Decay name exactly their blocks; the node-type fallback test checks
an unresolved Target isn't named); `just rtsan` clean; `just swap-test` PASS (32/64/128);
`just canvas-fps 5 --no-audio` 60.0 fps (paint 0.99 ms). Checked by the human in the app: a
blue param click opens Split view and flashes its Target, Option-click learns, Learn drops flash.
(The agent's own full-screen check was blocked by Lunar's overlay window; the canvas code has no
headless test, as the test target doesn't link `app/`.)

**Try.** `just run` (Rig view, Learn off). Click a blue param in the Inspector (e.g. Filter JB LPF
Cutoff): Split view opens and its Target(s) glow on the Bindings canvas, fading in 1.5 s.
Option-click any param: a Target drops (and glows when the Bindings canvas is on screen). Learn
on, press a gamepad button: its block appears with the same glow.

**Gotchas for next session.**
- Option-click and Learn-mode clicks take the click on mouse-down, so Option-drag doesn't drag.
- A flash started while the Bindings canvas is hidden has usually ended by the time it is shown.

## Stutter Re-lock — 2026-12-15

At the human's request: LFO JB's Re-lock on Stutter, driving its PLL the same way.

**Built.**
- `engine/dsp/Relock.h` (`relock::Loop`, `damping`, hold, speed limits, snap thresholds): LFO JB's
  2nd-order re-lock loop, moved out of `JbLfoBlock` (unchanged there) and shared.
- **Stutter `relock`** ("Re-lock", 0–100 %, default 40 %, role `relock`, after Accel): back at
  accel 0 % the grains run at the tempo's speed for 200 ms, then the loop (natural frequency half
  the grain rate, 0.2–2 Hz; 0.5x–2x speed) pulls them onto the grid: 0 % critically damped, 40 %
  a little overshoot, 80 % rings on, 100 % unstable. It replaces jb.stutter's tan() detector
  (whose 150 ms lags set the damping). The Stutter is a little slower to re-lock than before at
  the default (as LFO JB).
- Stutter's own differences from LFO JB (the grain read must not jump mid-grain):
  - The snap (within 0.002 grains and 1 % speed) waits until both the grain and the grid have
    crossed the next line, where the window is closed.
  - A subdivision change with accel at 0 % now lands on the new grid at its (muted) wrap,
    instead of gliding in through the loop (it also snaps while re-locking, as LFO JB).
  - Starting Accel from the loop starts from the loop's speed (no pitch step).
  - On the grid, the grain phase is now exactly the grid's.
- `StutterBlock::isUnlocked()`, `getPhaseError()` for tests; Re-lock's help text.

**Gates.** `just build` 0 warnings; `just test` pass (+ `Stutter.RelockDampingAsLfoJb`: 0 % glides
in without crossing the grid, locks after the hold and within 3.5 s, exactly on the grid after
the snap and no sharper than 3x a 110 Hz tone around it; 40 % overshoots, then locks; 80 % and
100 % never settle; a subdivision change at 80 % snaps; the old PLL test passes unchanged; JB LFO
tests unchanged); `just rtsan` clean; `just swap-test` PASS (32/64/128). Tested and approved by
the human in the app.

**Try.** `just run`, Stutter with Active on, push Accel up for a second and let go: at Re-lock
0 % the repeats glide straight back onto the beat; 40 % swing past it once; 80 % keep swaying;
100 % wobble wildly until you change the subdivision.

**Gotchas for next session.**
- Re-lock 80–100 % never snaps back; a subdivision change does (at its wrap).

## Edge binding block; stutter2 locked out while playing — 2026-12-15

At the human's request, after an AI-built lockout (through tubarig-mcp) left a gap.

**Built.**
- **Edge** (Logic, after LongPress; `EdgeBlock` in `BindingBlocks.cpp`): in `in` (Gate; a Value
  counts as on above 0.5), out `rise` / `fall` (Triggers, one tick each). The first tick only looks.
  There was no way to turn a Gate into a Trigger before (canConnect has no Gate → Trigger).
- The circuit it closes ("an effect may switch on only while the tuba isn't playing"), for
  stutter2 in the Synced Wobble bindings: `notplay` = Logic not (EngineInput is_playing);
  `open` = Logic or (notplay, Edge(stick).fall); ValueGate hold (in = stick, open); Target in =
  Logic and (stick, ValueGate). A release while playing re-reads the stick (0), so pressing again
  in the same phrase stays off; still held when playing stops, it comes on.

**Gates.** `just build` 0 warnings; `just test` pass (+3 `EdgeBinding.*`: registry and port
types; rise / fall one tick each, none on the first look, a Value input over 0.5; the lockout
circuit through every case above); `just rtsan` clean; `just canvas-fps 5 --no-audio` 60.0 fps
(paint 1.11 ms). Engine audio untouched, so swap-test wasn't run.

**Gotchas for next session.**
- `is_playing` drops between notes, so a short gap counts as not playing.

## Delay Smooth up / Smooth down — 2026-12-16

At the human's request, with their answers: the five Delay variants only (not Granular); "up"
is the time getting shorter (the pitch rises); critically damped, replacing the one-pole
glides; no crossfade, the shortest setting is 20 ms; every echo-time change uses it.

**Built.**
- `engine/dsp/TimeGlide.h`: `TimeGlide`, a critically damped glide (two equal one-poles in
  series: a step never overshoots) whose setting is its settle time, to within 1 % of the step
  (6.64 time constants). The direction picks the time: Smooth up while the target is shorter
  than where it is, Smooth down while longer. `smoothUpParam()` / `smoothDownParam()`.
- **Smooth up** (`smooth_up_ms`) and **Smooth down** (`smooth_down_ms`), 20–3000 ms (log),
  default 250 ms, roles `smooth_up` / `smooth_down` (a variant swap keeps them), right after
  `subdiv` on Digital, BBD, Reverse (its Slice), Freq-shift spiral and Dub. Read once per block.
- Every echo-time change goes through it: the Time knob, Sync, Subdivision, the tempo. The
  old glides are gone (Digital and Spiral 80 ms, BBD 150 ms, Reverse 100 ms one-poles, Dub's
  52 ms slew), and so is the 20 ms linear smoothing of the Time knob in front of them.
- Dub keeps its tape limit after the glide (the head never runs backwards or above double
  speed), so short settings on long jumps are followed as fast as the tape allows.
- No migration: old rigs get the defaults, so their glides change a little (250 ms to settle,
  in place of roughly 150–450 ms).

**Gates.** `just build` 0 warnings; `just test` pass (+2: `Delay.SmoothUpAndDownSetTheGlide`
(Digital free and synced 1/4 -> 1/8, BBD, Spiral, Dub, Smooth up 500 / down 2000 ms: a shorter
time bends the pitch up and a longer one down, settled within 1 % by 1.5x the setting, a longer
one still moving at 500 ms; all five have the params, range, default and roles);
`Delay.TimeGlideIsCriticallyDamped` (at 44.1/48/96 kHz x 20/250/3000 ms: 1 % left at the
setting, monotonic, no overshoot, the other direction slower)); `just rtsan` clean (0 warnings);
`just swap-test` PASS (32/64/128); `just drift-test` PASS. Not heard yet.

**Try.** `just run`, a Delay with Sync on and feedback 60 %. Switch Subdivision 1/4 -> 1/8: the
echoes bend up and settle in Smooth up's time; back to 1/4: they bend down over Smooth down.
Smooth up 250 ms with Smooth down 5000 ms: quick shorter, slow sinking longer.

**Follow-up (2026-12-16), after the human listened ("sounds quite good"):** the range is now
**250–10000 ms, linear** (was 20–3000 ms, log); the default stays 250 ms (now the minimum).
A rig saved with less than 250 ms reads 250. Tests updated (range, taper; the glide checked at
250 / 1000 / 10000 ms). `just test`, `just rtsan`, `just swap-test` pass.

**Gotchas for next session.**
- No crossfade: the shortest setting (250 ms) on a big jump is still a quick pitch sweep (a
  250 -> 125 ms jump peaks near 2x speed for a moment). The human chose that over a crossfade.
- A Target on `smooth_up_ms` / `smooth_down_ms` changes them per block; the glide in flight
  continues with the new time.

## Delay JB (the default Delay), QuickRelease — 2026-12-16

A port of the human's SousaFX `gp.filterdelaywrap` (RNBO), from
`~/Documents/JB_delay_port/TUBARIG_PORT_PLAN.md` as revised with the human (two review rounds:
no spread, no mod inlet, tap vs long press in the block, Freeze latch, Kill).

**Built.**
- **Delay JB** (`engine/blocks/Delay/JbDelayBlock`), **first in the Delay family: the default**.
  A per-sample loop: the line is read at the echo time minus the limiter's 5 ms lookahead, then a
  fixed 40 Hz high-pass, the `hp_hz` high-pass (60–2100 Hz, default 92, Q 0.70 → 1.10 with the
  cutoff, 75 ms log glide; `filter_enable` crossfades 20 ms), Kill, and a stereo-linked lookahead
  limiter (`limit_db`, sliding-minimum target, 1 ms / 8 ms attack, 60 dB per 200 ms release, a
  2.3 Hz DC block). Its output is the wet and comes back × feedback, so repeats land exactly on
  k × the time at any rate and block size.
  - **Feedback** 0–100 %: the patch's −12..0 dB curve with its quadratic fall to silence, ×
    **Bar boost** (0–9 dB, default 4.5): at 100 % the loop swells that much per bar at any length.
    Glides 75 ms each way.
  - **Press** (the D-pad's `pressed` gate) + **Long press** (250 ms) + **Quick fade** (120 ms): a
    length change while Press is on waits; released before Long press it crossfades (two taps, no
    bend); still held it glides from then (Smooth up / down, **default 2000 ms on JB**,
    `smoothUpParam (def)`). Press off: it glides, as the other Delays. A tap mid-glide crossfades
    from where the glide is; a change during a crossfade waits (newest wins).
  - **Freeze** (role `freeze`): its rising edge latches (loop gain capped 0.99, feedback falls
    over 6075 ms, cutoff held) until the feedback < 0.05 or the wet < −54 dBFS (1.2 s follower),
    or Kill. Left on it doesn't re-arm.
  - **Kill**: its rising edge fades the loop out in 30 ms (the tail is gone); back when it goes
    off, or by itself after one muted loop period (only new playing echoes then).
  - Fixed from the patch: block-size timing (`feedback~`), the 13 s `rampsmooth~` crawl, 48 kHz
    constants, the 1100 Hz startup cutoff, the unramped filter switch, the stuck quick-mute sum,
    the limiter starting muted.
- **QuickRelease** binding block (Logic, after Edge): `value` → `snap` (Trigger) and `released`
  (Gate) when the value falls ≥ `drop` (0.22) within `window_ms` (20) and ends below `rearm`
  (0.1); released until it rises above rearm. For Kill on the feedback stick.
- **Rig schema v8** (`rig_v7_to_v8.cpp`): a Delay with no variant gets Digital.
- Descriptions (JB and QuickRelease); the echoes fixture gains a JB (1/8, feedback 85 %) after Dub.

**Gates.** `just build` 0 warnings; `just test` pass (+8: `JbDelay.*` the curve, bar gain, Q,
default variant; repeats on 1/4, 1/8, 1/16T at 137 BPM within a sample at 44.1/48/96 kHz × blocks
1/7/333/2048; +4.5 dB per bar at 1/4 and 1/16, 0 dB holds, the limiter at −3 and −12 dB; filters
and a click-free toggle; tap (no bend, waits while held), long press (still for 250 ms, then
bends), tap mid-glide and a queued tap, at blocks 1/64/333; Freeze tail, cap, let-go, no re-arm,
Kill clears; Kill cut, no old tail, back by itself, re-kill; `QuickRelease.*`;
`Presets.UnsetDelayVariantStaysDigital`; JB in the DryWet and Smooth up/down tables, conformance);
`just rtsan` clean (echoes fixture renders JB); `just drift-test` PASS; `just swap-test` PASS (a
first run failed on one 140 %-of-budget block, timing jitter; the rerun's worst was 59 %). Not
heard, not seen in the app.

**Try.** `just run`, drop a **Delay** (now JB) after the Input. Bindings: DPad → SubdivMap →
Target `delay.subdiv`, DPad `pressed` → Target `delay.press` (Sync on). Tap a direction: the
echoes jump to the new length on release, no bend; hold one: after 250 ms they bend there over
~2 s. Right stick: SplitAxes `up` → Target `delay.feedback` (0..100) and → **QuickRelease**
`released` → Target `delay.kill`: flick the stick back and the echoes stop; ease it back and they
ring out. A button → Target `delay.freeze`: press while echoes ring, pull the feedback away, and
they hang on for seconds.

**Gotchas for next session.**
- A palette drop, `add_block` (AI) or `BlockRegistry::create ("Delay", "")` now gives JB; tests
  that relied on Digital's params must name it (BindingTests did).
- JB's wet is ~2 dB louder than SousaFX (its output volume defaulted to −2 dB; trim_out is 0).
- Feedback 100 % runs away into the limiter on purpose (+Bar boost per bar).
- Not done from the plan: an Engine-level test of the D-pad recipe (the params are tested
  directly), and Freeze holding the cutoff is tested only through the tail's level.

## Bar boost and the feedback curve on every Delay; Smooth 8000 / 3000 — 2026-12-16

At the human's request, after playing Delay JB, with their answers (JB's curve on all variants,
a limiter where a loop had none, Bar boost 4.5 for new blocks and 0 for old rigs).

**Built.**
- `engine/dsp/DelayFeedback.h` (`delayfb::`): JB's law for the whole family. `curve` (Feedback
  0..100 % → −12..0 dB, a quadratic fall to silence), `percentFor` (its inverse), `barGain`,
  `loopGain` (curve × bar boost, capped at 2), `feedbackParam`, `barBoostParam` (0–9 dB, default
  4.5, role **`bar_boost`**, JB's too), `LoopLimiter` (Digital's: instant attack, 100 ms release,
  −3 dBFS, no lookahead so the echo times don't move).
- **Digital, BBD, Reverse, Freq-shift spiral, Dub:** Feedback 0–100 % on the curve (defaults 34,
  57, 34, 74, 63: their old 40/55/40/70/60 % gains) and **Bar boost** after it, the period being
  each one's echo time (Reverse: the slice). Digital keeps its limiter, BBD its input clipping;
  **Reverse, Spiral and Dub get a LoopLimiter** on what recirculates. **Dub's wet is a fixed
  0.576** (its loop-gain normalisation broke at unity; 0.576 is the old level at 60 %).
  `EchoBlock::loopGainNow` / `loopGainForTail`; StereoFxBlock has 16 param smoothers (was 12:
  BBD now has 13 params).
- **Smooth up 8000 ms, Smooth down 3000 ms** by default on all six (`TimeGlide::defaultUpMs` /
  `defaultDownMs`). A Delay whose Smooth was never set takes them (no migration, as agreed).
- **Rig schema v9** (`rig_v8_to_v9.cpp`): the five variants' Feedback becomes the % with the same
  gain (unset: the old default; ≥ unity: 100 %), Bar boost 0, and Dub's Out trim takes
  20 log10 (sqrt (1 − fb²) / 0.8), so old rigs play as before (Digital over 100 % and BBD over
  100 % now hold at unity instead of running away). JB untouched.
- Feedback and Bar boost help moved to the Delay family's entry; Digital's and BBD's
  descriptions say Bar boost instead of "past 100 %".

**Gates.** `just build` 0 warnings; `just test` pass (+3: `DelayFeedback.SharedCurveAndParams`
(curve ↔ percentFor, every variant's Feedback 0–100 role feedback, Bar boost right after it, role
bar_boost); `DelayFeedback.FullBoostSwellsAndStaysBounded` (100 % + 9 dB: all six still going at
6 s and under 1.5; Digital swells 4.5 dB per 2 s bar within 1 dB, holds at 0 dB; Spiral at Shift
0 swells); `Presets.DelayFeedbackMigratesToTheCurve`; the Smooth default checks, Bindings,
DryWet migration, TimeFx and SyncedDelay tests updated for the new range and glide);
`just rtsan` clean; `just swap-test` PASS (32/64/128); `just drift-test` PASS. Not heard yet.

**Try.** `just run`, any Delay: Feedback 100 %, then Bar boost 0 (the repeats hold), 4.5 (they
build over a few bars into the limiter), 9 (fast). Short Subdivisions and long ones swell at the
same rate per bar. Switch variants: Feedback and Bar boost carry over.

**Gotchas for next session.**
- Your rig migrates on load (the Dub `delay`: Feedback 45 % → 42.2 %, Out trim +0.95 dB); the
  backup ring keeps the v8 file.
- Binding Targets on a Delay's `feedback` now drive the curve %, not a linear %; one written
  above 100 (factory presets' Scale ranges) clamps to 100. Bindings have no migration.
- Dub at its defaults hardly swells at some pitches: its ping-pong averages two sides that its
  diffusers delay differently (11.3 vs 13.1 ms), a comb in the loop. Ping-pong 0 / Smear 0 swells.
- Reverse's, Spiral's and Dub's new limiter only acts when what recirculates passes −3 dBFS.

## Env Window, Crossfade fade mode JB — 2026-12-16

A port of the human's SousaFX `jb.crossfade` (RNBO), from
`~/Documents/JB_crossfade_port/TUBARIG_PORT_PLAN.md` as revised with the human (name Env Window,
the tuba envelope, Equal power stays the default, no `isPlaying` fallback, dry on A / wet on B).

**Built.**
- **Env Window** (`engine/blocks/Modulators/EnvWindowBlock`, Modulators, after Env Follower; no
  variant): the patch's position logic, out 0 = dry (A) .. 1 = wet (B), i.e. 1 − the patch's
  position (the patch had wet on A).
  - Inlets (mod): `env` (wired: the envelope, clamped 0..1; unwired: the tuba envelope, −60..0 dBFS
    → 0..1, glided across the block) and `gating` (the Noise Gate's `isGating`, 1 = shut; unwired =
    no helper).
  - The envelope × 2 × **Env sens** (50 % = × 1) is clipped at the top of a window and mapped
    through it: **Bottom** 2 % .. **Top** 98 % (held ≥ Bottom + 1 %) at **Position** 0;
    + slides it toward wet (+100 %: always wet), − toward dry (−100 %: always dry). The window
    glides 50 ms (the patch's `slide~ 2400`).
  - **Transient helper** (0–100 %, default 100): while the gate is shut the output is held dry; a
    note starts dry and lets go with **Helper release** (250 ms time constant, the patch's
    `slide~ 0 12000`).
  - **Ceiling** 93.7 % (the patch's 0.063 floor: the dry stays ≥ −24 dB), then **Smooth** 125 ms
    (`rnbo::RampSmooth`: a one-pole while the input moves, a straight line once it stops).
  - Deviations: ms instead of 48 kHz sample counts; its smoothers start on their targets (RNBO's
    started at 0); Env sens and Helper smoothed 20 ms; the "envelope crossfade off" toggle is
    Position +100 %.
- **Crossfade A/B Fade mode JB** (`Equal power|Linear|JB`, Equal power still the default):
  A = 1 − p, B = √p (RNBO's `eqpower` is a square root, not cos/sin): at the middle A −6 dB,
  B −3 dB. A mode change now blends the laws on a **raised cosine** over 20 ms (was linear),
  from wherever the weights are.
- Descriptions and port tooltips; fixture `env_window.tubarig.json` (Input → Noise Gate → dry on
  A, Overdrive + JB LPF with an LFO on B, isGating → Env Window → the mix inlet), rendered by
  `just rtsan`.

**Gates.** `just build` 0 warnings; `just test` pass (+6 `EnvWindow.*`: the block equals 1 − a
word-for-word RNBO reference of the patch (slide, rampsmooth with its delta, scale's safediv,
48 kHz constants) within 1e-6 for Position −100/−50/0/50/100 % × Env sens 0/50/100 % × helper
0/100 %, and at blocks 1/7/333/2048; helper release, window glide and Smooth times at 44.1/48/96
kHz; window positions, ceiling, Env sens, Top below Bottom; helper hold and let-go, helper 0 %,
unwired gating ignores its buffer; tuba envelope unless `env` is wired; through `Engine::process`,
Noise Gate → Env Window → a JB Crossfade: silence dry only, a note starts dry, a quiet note settles
near its expected wet gain, a loud one nearer dry. + `Crossfade.FadeModeChangesAreSmooth` and JB
gains in `Crossfade.PositionEnvelopeAndMod`), `just rtsan` clean (fixture renders), `just
swap-test` PASS (32/64/128), `just canvas-fps 5 --no-audio` 60.0 fps (paint 1.10 ms). Not heard,
not seen in the app.

**Try.** `just run`. Input → Noise Gate, then two paths: the dry sound (e.g. a Pitch Shifter
detune) into the Crossfade's **a**, the wet (Overdrive + JB LPF with an LFO on its cutoff) into
**b**. Crossfade Fade mode **JB**. Drop an **Env Window** (Modulators), wire its outlet into the
Crossfade's orange inlet and the Noise Gate's `isGating` into its `gating` inlet. Play: each phrase
starts dry and swings into the filtered sound; louder leans back toward dry. Position up: more
filter; down: more dry. Bind it: left stick (Deadzone, SplitAxes / Scale) → Target
`env window.position` (the block id is the type in lower case) (−100..+100).

**Gotchas for next session.**
- Env Window's output is 0 = dry: wire dry to Crossfade **a**, wet to **b**. Leave the Crossfade's
  own Envelope at 0 % and Mod depth at 100 % (its defaults).
- A Fade mode change during a blend restarts the curve (a slope corner under the click floor).
- At load (or out of bypass) it starts from silence without a helper: wet up to the Ceiling, then
  the helper pulls it dry within ~125 ms if the gate is shut.

## Mod Crossfade; drum pads locked out while playing — 2026-12-16

At the human's request: RB to switch JB LPF's modulation from LFO JB to an Env Follower
(held, quick), and the Drum Sampler pads off while the tuba plays or the drum looper loops.

**Built.**
- **Mod Crossfade** (`engine/blocks/Modulators/ModCrossfadeBlock`, Modulators, after Env Window;
  no variant): orange inlets `a`, `b`, `pos`; out a × (1 − p) + b × p, kept within 0..1.
  **Position** 0–100 % (0 = a alone, 100 = b alone, exactly) plus the `pos` inlet, clamped, then
  **Glide** (5–2000 ms, log, default 50): critically damped (two one-poles, as `TimeGlide`), within
  1 % in Glide, no overshoot, no slope step, landing exactly. A straight blend only (no fade law:
  equal power would bulge a control signal). Bypass fades the output to 0, as other modulators.
- Descriptions, port tooltips; the `env_window` fixture's LFO now reaches the filter through a
  Mod Crossfade (Position 40 %) with an Env Follower on `b`.
- **Bindings (the human's Synced Wobble, through tubarig-mcp, not in the repo):** a ValueGate
  (closed → 0) on each of the four Drum Sampler pad wires (LB, RB, LT, RT), open = Logic not
  (Logic or (EngineInput is_playing, LooperState `looper` ≥ playing (Scale 2..3 → 0..1))).
  So recording a drum loop still works; playing it back, stopping it or playing tuba locks the
  pads. Earlier: left stick y → Scale (−100..100) → Target `env window.position`.

**Gates.** `just build` 0 warnings; `just test` pass (+6 `ModCrossfade.*`: placed after Env Window,
ports and defaults; ends exact and a straight middle, unwired = 0; glide within 1 % at Glide
(not two samples before), monotonic, exact landing, identical at blocks 1/7/64/333/2048 and a
mid-block switch, at 44.1/48/96 kHz × 5/50/500 ms; a 5 ms switch at 96 kHz under 0.01 per sample
with the second difference at the critically damped bound; the pos inlet adds and clamps; bypass
fades to 0; + conformance), `just rtsan` clean (env_window fixture renders it), `just swap-test`
PASS (32/64/128), `just canvas-fps 5 --no-audio` 60.0 fps (paint 0.72 ms). Not heard yet.

**Try.** Relaunch TubaRig (the new block needs the new build). Hold RB: the filter stops wobbling
and follows your playing; let go and the wobble is back, within 50 ms either way.

**Gotchas for next session.**
- `is_playing` drops between notes, so a pad can fire in a short gap.
- A pad held when the lock-out ends plays at once (ValueGate `default` jumps to the input).

## 12a. Capture: the take format and recorder, Rec — 2026-12-17

First sub-step of milestone 12 (`PLAN_CAPTURE.md`): explicit-record takes of what enters the
engine. Nothing replays them yet (12b).

**Built.**
- `engine/capture/`: `ByteRing` (lock-free SPSC bytes, all-or-nothing writes), `TakeFormat`
  (control.bin records, a float32 WAV writer and reader, `readControlFile`, `readTakeInfo`,
  `hashSamples`), `TakeRecorder` (audio-thread `begin` / `note*` / `finish` into preallocated
  buffers and three rings; a writer thread drains them every 10 ms; `start` / `stop` on the main
  thread with a Dekker hand-over, so a stop never waits for audio that isn't running).
- A take folder: `take.json` (format, app version, git hash, rate, dry/heard channel maps, device
  channel counts, length, callbacks, start tempo, manual edits, graph actions, dropped, damaged
  and why, complete), `rig.tubarig.json`, `bindings.tubabind.json`, `dry.wav` (the Input blocks'
  channels, raw), `heard.wav` (the Output blocks' pairs; a setting), `control.bin`.
- control.bin, per device callback: n; on the first, the clock's **whole state**
  (`TempoClock::State`, new `getState` / `setState`) and the engine's counters; the pad when it
  changed; MIDI events as drained; UI tempo commands as applied; every change Ableton Link made to
  the clock (after beginBlock, the bindings' lead, a chunk's blocks' lead); graph actions fired;
  rig changes landed; the beat after the callback and an FNV-1a hash of the heard channels.
- **Graph actions are numbered:** `GraphActionQueue` is now a class whose `push` stamps
  `GraphAction::seq`. `Engine::setRig` / `setRigNow` take that seq (0 = manual);
  `RigSession::applyGraphAction` passes it. Each `EngineSnapshot` carries the newest graph action
  and the count of manual changes (rig commits, binding edits, loads, AI) it includes, carried
  through the worker queue (`Engine::Origin`); the audio thread records which landed when.
- `Engine::process` gains `const MidiInBatch*` (the events drained this callback); AudioEngine
  lists them (1024 per callback). `Engine::startTake` (channels from the current rig when not
  given) / `stopTake` / `isRecording` / `getTakeSeconds` / `getTakeBytes` / `getLastTake`. Power
  off and `prepare()` (device or rate change) end a take.
- **Rec** toolbar button, right of the transport: red with `Rec m:ss  N MB` (and `!` once
  damaged) while recording; overflows after Tap (into `>>` as Record / Stop recording). The status
  line says where the take went, how long, its size, manual edits not replayed, damage.
  Right-click: record heard output (on by default, `capture.json`), Show takes in Finder. Takes go
  to `Application Support/TubaRig/takes/<yyyy-mm-dd hh-mm-ss>/`.
- CMake: `TUBARIG_VERSION`, `TUBARIG_GIT_HASH` (read at configure time) for take.json.

**Gates.** `just build` 0 warnings; `just test` pass (+5 `Capture.*`: a scripted take through
`Engine::process` (moving pad, MIDI incl. a device release, UI tempo commands, a Button ->
GraphAction bypass whose rig lands the next callback, a manual edit, callbacks 1..2048 samples)
reads back exactly: every n, pad change, MIDI event, tempo command, fired / landed counter, hash;
dry and heard bit-identical; a fresh clock fed the start state and commands lands on every
recorded beat; start / stop after 0/1/5 callbacks for 0/1/3/17 callbacks; refusals; tiny rings and
a sleeping writer mark it damaged (dry, heard, MIDI dropped) keeping whole callbacks only; power
off and prepare end it; with Link on alone, every Link change is recorded and a replayed clock
matches each beat), `just rtsan` clean (the capture tests run `Engine::process` recording under
RTSan), `just swap-test` PASS (32/64/128), `just canvas-fps 5 --no-audio` 60.0 fps (paint
1.10 ms). Live (full-screen control, with audio, the human's rig): Rec went red and counted, a
9.4 s take at 48 kHz / 64 samples: 7072 callbacks, control.bin 156 kB (~1 MB/min at 64-sample
callbacks), dry 1.8 MB, heard 3.6 MB, not damaged; the test take was trashed.

**Try.** `just run`, press **Rec**, play a phrase with the gamepad, press Rec again: the status
line names the take. Right-click Rec > Show takes in Finder: `dry.wav` and `heard.wav` open in any
editor.

**Gotchas for next session (12b).**
- A take starts from the engine's state at that moment (delay tails, LFO phases, binding block
  state, the analyser), which a fresh offline engine doesn't have: the null test needs a take
  that starts from known state (e.g. Rec power-cycling or recompiling fresh, or comparing after
  the history washes out). Decide that first.
- Replay order per callback: restore the start clock (first record), apply the UI tempo
  commands, set the Link clock states at their points, apply a landed graph action's rig before
  the callback, feed the pad and the MIDI (apply them to a MidiInputState) to `process`.
  Tempo commands from the bindings and blocks aren't recorded: they replay themselves.
- With Link on, almost every callback records a clock state (~150 bytes): ~7 MB/min at
  64-sample callbacks. Storing only the fields Link changes would cut it.
- `device_inputs` is the hardware channel count (64 on the MADIface); dry.wav holds only the
  Input blocks' channels, fixed at the start: an Input added on another channel mid-take isn't
  recorded.
- Mouse drags set params directly (no compile) until mouse-up: only the commit counts as an edit.
- `TUBARIG_GIT_HASH` is from the last `cmake` configure, not the last build.

## 12b. Capture: exact offline replay, fresh-start takes — 2026-12-17

Second sub-step of milestone 12 (`PLAN_CAPTURE.md`). The human chose **Rec restarts fresh**.

**Built.**
- **Rec restarts the engine fresh** (`Engine::restartFresh`, called by `startTake`): the output
  fades out (50 ms, `TakeSettings::fadeOut`), the newest rig asked for (a compile in progress
  finishes first, a queued one is taken) and the bindings are compiled into fresh nodes and fresh
  binding blocks, and the first callback that runs them (`EngineSnapshot::freshEpoch`) fades in
  with a reset analyser. The take begins on that callback (the recorder is *armed* until then).
  Tempo clock, pad and MIDI state carry on. Pressing Rec cuts tails, loops and latches.
- **Take format 2:** take.json gains `fresh`, `max_block`, `build` (Debug/Release), `midi_in` /
  `midi_out` (the IoDirectory); the first control record holds the MIDI input state (non-default
  channels). The app saves the rig every graph action makes during a take
  (`graph/<seq>.tubarig.json`, `Engine::saveTakeRig`). 12a takes (format 1) don't replay.
- **`capture::replayTake`** (`engine/capture/TakeReplay`): a fresh Engine prepared at the take's
  rate and block size, `setBindingsNow`, `setRigNow`, `restartFresh (false)`, the clock state set;
  then per callback the recorded n, dry audio, pad, MIDI (state first, then events), UI tempo
  commands, Link's clock changes at their points (`ReplayClock` hook) and graph actions: the
  replay's bindings fire them, `applyGraphAction` (moved from RigSession to
  `engine/graph/GraphActionEdit`) makes the rig, and it lands (`setRigNow`) on the callback the
  take recorded. Actions fired just before the take come from the saved rigs. It compares every
  callback's hash, the beat, the graph-action count and heard.wav, and lists what keeps a take
  from nulling (manual edits, damage, another build or rig, a warm format-1 take).
- **`tubarig-render --take DIR [--rig R] [--bindings B] [--from s --to s] [--out OUT.wav]
  [--presets DIR]`**: renders, reports, writes float32; exit 0 nulls, 3 differs, 1 error.
  `TUBARIG_REPLAY_VERBOSE=1` prints landings and the first differing callbacks.
- **`just replay-test`** (`cli/ReplayTest.cpp`, RTSan build): 11 scenarios recorded the way the
  app records (an unpaced audio thread, the main thread applying graph actions through the
  background compiler, Rec with its fade, tempo commands): full chain, Stutter, LFO JB tempo sync,
  Overdub Looper, RissetDrop, echoes, drums, Env Window with Ableton Link, filters, dynamics, at
  44.1/48/96 kHz, callbacks of 64, 333 and varying 1..2048; scripted pad (bypass and variant
  GraphActions, a trigger on a Target), MIDI CC on a Target and notes. Each must null; a
  manual-edit scenario must differ and say why.
- **Determinism leaks found and fixed:**
  1. **Compiles wrote a reused node's params at once**, so a change took effect whenever the
     background compile ran. Now they ride in `RenderPlan::paramWrites`, written by the audio
     thread when it first runs the plan (before the bindings tick). Latency that follows a param
     is asked with the new values (`EffectNode::latencySamplesWith`; Compressor and Limiter
     Clean). With the old behaviour 10 of 11 scenarios diverge.
  2. **A variant swap copied shared params from the old node's live value** (a Target's, at
     compile time): now from the values it was compiled with (`RigCompiler::State::values`).
  3. **A ring-out ghost's cap was read from its tail estimate at compile time**: now on the
     audio thread at its first callback (`Ghost::capPending`).
  4. **A rig queued or compiling when Rec was pressed landed inside the take**: the fresh start
     takes the newest one (`workerBusy` / `workerIdle`; `freshWanted` cuts a CPU-guard wait).
  5. **Graph actions fired just before the take** (old bindings) are applied during it: saved
     rigs, folded into the replay's model before its own actions.
  6. **A CPU-guard wait dropped the origin of a newer request it took** (12a): merged now.
  7. A MIDI device change recompiles the bindings: counted as a manual change now.

**Gates.** `just build` 0 warnings; `just test` pass (+3 `Replay.*`: a fresh take at 44.1/96 kHz
× 64/333 with graph actions, a Target, MIDI: the old delay tail is gone, take.json's new fields,
the MIDI state, replay nulls with every landing replayed, another rig differs and says so; params
land with the plan; a variant swap takes the compiled value; `Engine.ReusesNodesAcrossRecompiles`
now runs a block first); `just rtsan` clean (0 warnings); `just replay-test` PASS (11/11, three
runs in Debug, one in RTSan; replay 18–115× real time optimised, 2–8× Debug); `just swap-test`
PASS; `just canvas-fps 5 --no-audio` 60.0 fps (paint 1.11 ms). The human's own take with the gamepad (54 s,
40 536 callbacks, Debug) replayed by `tubarig-render --take`: nulls bit for bit.

**Try.** `just run`, press **Rec** (the sound dips for a moment: a fresh start), play with the
gamepad, press Rec again. Then, from the repository:
`TUBARIG_REPLAY_VERBOSE=1 build/Debug/tubarig-render --take "$HOME/Library/Application Support/TubaRig/takes/<the take>"`
should say `nulls (bit for bit)`. Use the build that recorded it (`just run` = Debug).

**Gotchas for next session (12c).**
- `setRigNow` no longer changes a reused node's params until a callback runs the plan: a test
  that reads them must `process` a block first.
- A block whose latency follows a param must override `latencySamplesWith` too.
- Anything that applies a GraphAction while a take records must call `Engine::saveTakeRig`.
- Replay must run in the build config that recorded (float results differ). There's no Release
  `tubarig-render` recipe yet for takes made with `just run-release`.
- In-app replay (12c) can start the same way: `restartFresh`, then feed the take; it nulls only
  from the take's start.

## 12c. Capture: in-app replay, the Takes window — 2026-12-17

Third sub-step of milestone 12 (`PLAN_CAPTURE.md`). The human's answers: bound params stay locked
(as live); edits during replay aren't counted anywhere; A/B is disabled without heard.wav; an
80 ms lead; a region's start gets the take's bypass/variant switches.

**Built.**
- **Shared feeding** (`engine/capture/TakeFeed`): `loadTake` (control.bin, dry.wav, heard.wav,
  the start rig/bindings and `graph/<seq>` rigs, into memory) and `TakeFeeder` (per recorded
  callback: n, dry inputs, pad, MIDI state and events, UI tempo commands, Link's clock changes;
  `verify` against the take's hash; `seek`, `clockAt` for regions). Offline replay now uses it
  and `Engine::processRecorded`; `ReplayClock` moved to TakeFormat.h, `setReplayClock` is gone.
- **In-app replay** (`engine/capture/LiveReplay`, `engine/graph/EngineReplay.cpp`):
  `Engine::startReplay (take, settings)` / `stopReplay` / `getReplayStatus` / `setReplayHeard` /
  `getReplayPad`. `Engine::process` is now a switch: replaying, the mic, gamepad and MIDI in
  are ignored and `processReplay` runs; otherwise `processCore` (the old body).
  - Start: fade out what plays (20 ms, the rig fed silence, bindings not ticking), drop graph
    actions not yet applied, `restartFresh (false)`; the take begins on the fresh start's first
    callback with the take's clock state.
  - The take's callbacks run into a FIFO 80 ms ahead of the device (silent while it fills, then
    up to 1.25 device blocks per callback), chunked at the take's block size. UI tempo
    commands are dropped, Link isn't touched, MIDI out / OSC out / rumble are muted.
  - **Graph actions run live** (the app applies them), and land on the recorded callback: while
    replaying, `setRig` with a graph seq goes into a non-merging `series` the worker compiles one
    at a time (not replacing one the audio thread hasn't taken up, unless the take landed a later
    one with it); a newer snapshot is **held** (`kept`, which `ReleasePool` respects) until its
    action's recorded landing; at a landing whose compile isn't published the replay waits (the
    lead plays meanwhile; after 1 s it lands late and says so).
  - A/B (raised-cosine 20 ms, sample-aligned with heard.wav), region gains (muted pre-roll,
    20 ms fades at `from` and `to`), stop fade, loop (waits silent at `to`, the app restarts it),
    per-callback hash check, the replayed pad for the gamepad view.
- **Takes recorded from now on have no pre-take landings:** `startTake` holds the bindings
  (no tick until the fresh start's first callback), applies actions fired before and not yet
  applied through `TakeSettings::applyGraphAction` (the app's `RigSession::applyGraphAction`),
  then reads the rig through `currentRigJson`. Before, an action fired within ~16 ms of Rec could
  land inside the take (offline replay covered it with the saved rigs; in-app replay doesn't).
- `capture::foldTakeGraphState`: sets the bypass/variant of the blocks the take's graph actions
  switch to their state where a replay starts (else the take's start); other params untouched.
- **Takes... window** (`app/ui/TakesWindow`; Rec's right-click menu, or the overflow menu): the
  takes, newest first, with length, size, no heard / DAMAGED / incomplete; Name (renames the
  folder `<stamp> name` and take.json), Notes (take.json), Delete (to Trash), Show in Finder;
  the dry waveform (click: play from there, drag: a region, double-click: all), Play/Stop, Loop,
  Pre-roll 0/1/2/4/8 s (default 4), A/B (disabled without heard.wav); Restore take's rig /
  bindings (`edits::replaceAll` / `bedits::replaceAll`, one undo step each); status (exact so
  far / differs from / not exact: why). While replaying, Rec reads "Replay m:ss" and opens the
  window; the gamepad view shows the recorded pad.

**Gates.** `just build` 0 warnings; `just test` pass (+3 `LiveReplay.*`: from the start with the
take's rig at 44.1/96 kHz × takes at 64/333 and device callbacks of other sizes (1–333), with
noise on the mic, every button held and MIDI in: every recorded callback's hash and every
device sample equal heard.wav, silence while priming, rumble muted, Rec refused while replaying
and live again after; A/B: an edited rig differs, B is heard.wav sample for sample after the
fade; a looping region is muted before `from`, ends at `to` and waits; the fold), `just rtsan`
clean, `just replay-test` PASS (11/11, three Debug runs and the RTSan one; each take is now also
replayed in-app on the same engine, audio thread at 2x real time with junk inputs and background
compiles: all exact), `just swap-test` PASS (one run failed on one 300 %-of-budget block at 32
samples, timing jitter; two reruns clean), `just canvas-fps 5 --no-audio` 60.0 fps (paint
1.10 ms). Seen in the app (`--no-audio`): the Takes window lists the human's take and draws its
waveform. Checked by the human in the app: mixed a take on replay and A/B'd it ("It works!").

**Try.** `just run`. Right-click **Rec > Takes...**, pick a take: Play. It fades out, starts fresh
and plays the take through the current rig (the gamepad view shows the recorded controller);
tweak EQ, dynamics, levels as usual. **A/B** flips to what you heard while recording and back.
Drag across the waveform for a region, Loop on: each pass starts 4 s early, muted. With the
take's own rig (Restore take's rig first) the status line should say "replay exact so far".

**Gotchas for next session (12d).**
- Replay is exact only from the take's start, with its rig and bindings, the device at the
  take's rate and a buffer no smaller than the take's, the same build config and a take
  recorded after this change (older takes' pre-take landings aren't replayed in-app).
- Knob edits during replay are heard 80 ms late (the lead).
- A take is held in memory while selected (control.bin records are ~600 bytes per callback:
  ~25 MB for a minute at 64 samples, plus the WAVs).
- `restartFresh (fadeOut)` now holds the bindings while it fades; graph actions not popped by
  then go to its `applyPending` or are dropped.
- While a replay is active, graph-action `setRig` calls queue one by one (`Engine::series`).
- `TUBARIG_REPLAY_TEST_ONLY=<name> just replay-test` runs one scenario.

## 12d. Capture: mix analysis — 2026-12-17

Fourth sub-step of milestone 12 (`PLAN_CAPTURE.md` §4). Measurement only: no candidates, tools
or UI (12e). The human's answers: a reference's tempo is given or else detected; regions in
seconds; a mono source reads width 0 (as two speakers play it) and says `channels: 1`; three
1200 x 600 PNGs per analysis.

**Built.**
- `engine/analysis/mix/` (offline only, shared by `tubarig-render` and the tests):
  - `Loudness.cpp`: BS.1770-4 / EBU R128 with its own double-precision K-weighting (libebur128's
    prototypes; YUP's `LoudnessFilter` uses rounded ones in float): integrated (both gates),
    momentary and short-term max, loudness range (Tech 3342), true peak (`yup::HalfbandOversampler`
    4x, linear phase), sample peak, gated RMS, crest, PLR.
  - `Analysis.cpp`: long STFT frames (~0.34 s, quarter hop) for the 31 third-octave levels, their
    shape (`rel_db`), 10th / 95th percentiles and spread, tilt (whole, below and above 500 Hz),
    stereo width / correlation per octave and below 120 Hz (mono loss), flatness, spectral peaks
    per octave, sub-octave and harmonics 4-16 against a steady tracked pitch (TubaAnalyzer on the
    dry: a take's dry.wav, a render's input, else the mix), and the spectrogram; short frames
    (~43 ms every 5 ms) for octave-band envelopes, their modulation spectra (Welch, 16-20 s
    segments, detrended; peaks with their period in beats and nearest subdivision, and the depth
    at 10 subdivision rates so different tempi compare by note value), spectral-flux transients,
    the tempo (onset autocorrelation, 70-180 BPM, refined on a multiple of the beat), and decay
    after note ends (RT60 from the -5..-25 dB fall, and the level 300 ms on).
  - `MixJson.cpp`: schema `tubarig-mix-analysis` v1; field meanings in `MixAnalysis.h`, layout in
    `MixJson.h`; NaN is null; every band array follows `bands` (each band says `tuba` core /
    transient / outside and a suggested `weight` 1 / 0.5 / 0.2 for 12e's comparison).
  - `Plot.cpp`: an RGB canvas, a PNG encoder on yup_core's zlib, text from a JetBrains Mono atlas
    (`PlotFont.inc`, generated by `scripts/make-plot-font.swift`): spectrogram (log frequency,
    80 dB range, the tuba's range marked), spectrum (each curve against its integrated loudness,
    10th-95th band, an overlay with a second analysis), envelopes (loudness and five band lanes,
    bar lines, transients).
  - `MixFiles.cpp`: reads WAV, or AIFF / CAF / M4A / MP3 through CoreAudio; regions; writes the
    JSON and `<stem>.spectrogram|spectrum|envelopes.png` beside it.
- `tubarig-render --analyse A.json` with `--in REF.wav|.aiff [--from s --to s] [--tempo BPM]`,
  `--take DIR` (heard.wav; `--render`, `--rig`, `--bindings` replay it instead), or after a
  `--rig ... --out` render; `--pair N`, `--overlay OTHER.json`, `--label`. Prints a summary and the
  speed. The render path moved into `cli/RenderRig.cpp` (shared).
- `just analyse-fixtures`: every rig in `tests/fixtures/rigs` rendered over its fixture recording
  (bindings, tail as `just rtsan`; 137 BPM) and analysed into `build/analyse-fixtures/`.
- YUP_UPSTREAM: FFTProcessor's 65536 cap, no PNG without yup_graphics, no AIFF reader or
  AudioFormatManager, LoudnessFilter's constants.

**Gates.** `just build` 0 warnings; `just test` pass (+9 `Mix*`: Tech 3341 cases 1-5 within
0.1 LU (case 1 at 44.1/48/96 kHz, with M/S max, PLR, crest 3.01 dB), Tech 3342 LRA 10/5/20/15
within 1 LU, true peak of fs/4, fs/6, fs/8 sines between samples within +0.2/-0.4 dB at 44.1/48
kHz; pink noise flat (tilt within 0.3 dB/oct, each band from 40 Hz within 1 dB) and white
+3 dB/oct at three rates, a -20 dBFS sine reads -20 in its band; mono / uncorrelated / inverted
noise and a mono file (width 0/0.5/1, correlation 1/0/-1, sub mono loss 0/-3/<-40); AM tones at
1/8, 1/8., 1/4, 1/8T found at their rate, named, 12 dB deep within 1.5; a 137 BPM click track
detected within 0.5 BPM, one transient per click; RT60 1.5 s found within 10 % from the dry's
note ends and from the envelope, tail at 300 ms, f0, sub-octave; JSON sections, nulls, the
overlay read back, PNG headers and inflated rows; all seven slow ones in `slow_tests`);
`just analyse-fixtures` PASS (30 rigs); `just rtsan` builds and passes (the analysis isn't run
there). Analysis runs at ~6x real time in Debug (TubaAnalyzer is most of it).

**The human's take** (`2026-12-17 16-03-25`, 107 s, heard.wav, 120 BPM from take.json):
I -14.6 LUFS, LRA 14.7 LU, TP -2.9 dBTP, PLR 11.8; tilt -4.5 dB/oct (+2.7 below 500 Hz, -6.2
above); width 0.00, correlation 0.99 (mono rig); f0 58.6 Hz, sub-octave -9.3 dB; 316 transients
(1.5 per beat); the strongest synced motion is 1/8 (4.00 Hz) in every band from 125 Hz up
(6-18 dB, deepest above 1 kHz), 1/4 close behind; decay from 13 note ends: RT60 0.4 s, -20.5 dB
at 300 ms. Pictures in `build/take-analysis/`.

**Try.** `build/Debug/tubarig-render --analyse /tmp/a.json --take "$HOME/Library/Application Support/TubaRig/takes/<take>"`,
then open the three PNGs beside it. A reference: `--analyse ref.json --in song.aiff --from 62 --to 94`
(add `--tempo 140` if you know it), and `--overlay ref.json` on the take's to see both spectra.

**Gotchas for next session (12e).**
- No Release `tubarig-render` recipe yet: §4's 2.5x render estimate and the analysis cost in
  Release are unmeasured. 12e's render pool wants one (`cmake --build --preset default --config
  Release --target tubarig-render`).
- Note ends come from the dry level against its own 95th percentile (on at -25 dB, off at -35),
  not TubaAnalyzer's -48 dBFS gate (the human's dry mic peaks near -50 dBFS RMS). Staccato notes
  that never fall 35 dB before the next don't count, so a busy take measures few decays.
- The modulation peaks below ~1 Hz are often the phrase shape, not an effect; `depth_at_db` at the
  tempo's subdivisions is the better thing to compare.
- Tempo detection prefers 70-180 BPM near 120: a half- or double-time reference reads as such;
  give `--tempo` when it matters. A take's tempo is its starting tempo (changes during the take
  aren't followed).
- yup::FFTProcessor asserts above 65536 points (the analysis uses at most 32768).
- Pictures are 50-460 kB each (three per analysis; a busy spectrogram is the biggest).

## 12e. Capture: candidates, references, the render pool and the agent tools — 2026-12-17

Fifth sub-step of milestone 12 (`PLAN_CAPTURE.md` §4–5). The human's answers (now in
PLAN_CAPTURE §4 "12e decisions"): the proposed score, ranked by the mean over takes with the
worst shown; candidates saved in Application Support; a read-only canvas view and A/B against
the candidate's render; a Release renderer with a 2 GB WAV cap.

**Built.**
- **Candidates** (`engine/control/Studio`): named copies of the rig and bindings in
  `Application Support/TubaRig/candidates/<name>/` (rig, bindings, candidate.json; survive restarts).
  Every edit tool, `get_rig` and `get_bindings` take `target: "live" | "candidate:<name>"`
  (injected into their schemas in `tools()`); a candidate has its own `Controller`
  (`limitRises = false`: no 6 dB limit) and `Context` (saves, no compile, no flash; AiControl
  doesn't pace it). Same code path, so the same refusals. `diffModels` (ControlHandler) diffs
  blocks / params (from -> to, units or choice names) / cords / binding settings / wires.
  `Studio::apply`: `edits::replaceAll` + `bedits::replaceAll`, one undo step each.
- **References**: `references.json` holds path, region, tempo, size, SHA-256 (`yup::SHA256`);
  never copied; a missing or changed file is refused (`checkReference`), re-adding accepts it.
- **Render pool** (`engine/control/RenderPool`): `yup::ChildProcess` workers, one thread per slot,
  at most `max(1, cores/2 - 1)` (4 on the mini), each child under `/usr/bin/nice -n 10`;
  `cancelAll` kills, `setPaused` refuses. Rec pauses and cancels it (`Studio::setRecording`).
- **Renderer**: `just build` also builds the Release `tubarig-render`; `Studio::defaultRenderer`
  uses `<build>/Release`, else Ninja's, else Debug with a note (`TUBARIG_BUILD_DIR`).
  `tubarig-render --analyse ... --take T --render --keep OUT.wav` keeps the whole replayed
  output, sample-aligned with heard.wav.
- **compare** (`engine/analysis/mix/Compare`): on the analysis JSON; score and terms exactly as
  decided; skipped terms say why (tail needs 5 note ends a side); a mono side is flagged;
  deltas b - a by third-octave, loudness, tilt, stereo, texture, motion (depth by note value,
  the largest per octave); `writeOverlayPng`.
- **Tools** (16): `list_takes`, `get_take`, `add_reference`, `list_references`,
  `analyse_take` (heard / live / candidate, region), `analyse_reference` (cached by hash),
  `compare` (a path or `reference:<name>`), `create_candidate` (from live, `take:<t>`,
  `candidate:<c>`), `list_candidates`, `diff_candidate`, `drop_candidate`, `render_candidates`
  (candidates × takes, scores vs a reference, ranking by mean, worst take), `get_job`,
  `show_candidate` (name, optional take), `apply_candidate`. Long jobs: see PLAN_CAPTURE §5's
  "As built" (`get_job`, 10 s waits on the server thread; tubarig-mcp's call timeout is 30 s).
  The MCP instructions describe the §4 workflow.
- **App**: the Studio lives in MainComponent. Show candidate: both canvases read-only
  (`Canvas::setReadOnly`: select, pan, zoom only; `setMarked` rings added / changed blocks;
  no meters or live values; Inspector locked on the candidate's values, binding settings
  hidden), a banner "Candidate "x" (read-only)" with **Apply...** and **Back to live**. Apply asks
  with a native OK/Cancel box (`yup::NativeMessageBox`), then commits both editors. With a take,
  the Takes window opens on it with **B source** cycling heard.wav and the kept renders (the
  replay restarts its pass when B changes).
- YUP_UPSTREAM: ChildProcess has no priority / working directory / non-blocking read;
  a recursive `findChildFiles` asserts with its default FollowSymlinks (fixed in TakesWindow's
  `folderBytes` too).

**Measured.** Release `tubarig-render` on the human's 107 s take: render 6.3 s (17× real time),
analysis of heard.wav 2.1 s (50×), render + analysis 8.1 s (13×) on one core; Debug renders at
2.3×. §4's 2.5× estimate was far too pessimistic. In the app, `render_candidates` with two
candidates on that take and a reference took 8.5 s wall (two children in parallel). The
Release replay of the Debug-recorded take **nulled bit for bit**.

**Gates.** `just build` 0 warnings; `just test` pass (+7: `ControlCandidates.*` edits on a
candidate leave live, its undo history and commits untouched, no 6 dB limit, identical refusal
text, a target on a non-target tool refused, saved and reloaded, dropped; diff of params,
variant, blocks, cords, binding settings; apply is one undo step per editor and undoes to live
exactly; `ControlReferences.*` never copied, changed and missing files refused by list,
analyse and render; `ControlRenderPool.CapAndCancel` cap 2 of 6, the child's niceness is 10,
cancel kills within 2 s, paused refuses; `ControlCompare.ScoreTerms` the terms by hand;
`ControlStudio.RenderCandidatesMatchTubarigRenderByHand` two recorded takes × (candidate, live):
the pool's analysis equals `tubarig-render` run by hand (JSON equal but source/pictures),
`compare` gives the same score, pictures and whole-take WAVs exist, ranking by mean, the WAV cap
keeps the newest, recording refuses — in `slow_tests`); `just rtsan` clean (0 warnings);
`just swap-test` PASS; `just canvas-fps 5 --no-audio` 60.0 fps (paint 1.12 ms). In the app
(`--no-audio`, tubarig-mcp over stdio, full-screen for the AI button): 42 tools, the take listed,
a reference added and analysed, a candidate made, edited, diffed, rendered with live, shown
(banner, Filter ringed, Takes window B source on it), the Apply dialog shown and cancelled, Back
to live; the test candidate, reference and renders were deleted afterwards.
**Not done: the live-run gate** (the human gives a reference and two takes; a real AI client
proposes a mix candidate and a structural suggestion). Milestone 12's entries move to
PROGRESS_HISTORY after it.

**Try.** Rebuild, quit and relaunch TubaRig, turn AI on, and **restart the Claude session** (it
keeps the old tubarig-mcp and its 26 tools). Then: "Here's a reference: /path/song.aiff, the drop
is 62–94 s. Use takes A and B; propose a mix candidate and one structural idea." Expect the
agent to analyse, compare, create and render candidates, then `show_candidate` with a take: the
canvases go read-only with a blue banner, the Takes window's **B source** names the candidate;
Play, A/B. **Apply...** asks first; Cmd+Z in each editor takes it back.

**Follow-up (2026-12-17), at the human's request: which output is measured.** A take's heard.wav
(and every replayed render) holds every Output block's pair, sorted by device output. Before,
analyses read the first pair whatever it was. Now `analyse_take` and `render_candidates` take
`output` ("1-2", default: the main mix; "3-4", ...), resolved per take against its
`heard_channels` (`Studio::outputPair`, passed as `--pair`): a metronome or monitor Output on
3-4 stays out of the analysis and the scores. A take with no Output on 1-2 falls back to its
lowest pair and says so (`notes`); an output the take didn't record is refused before anything
renders. `just test` pass (+ `ControlStudio.AnalysesMeasureTheMainOutputUnlessTold`: a take with
a low-passed main on 1-2 and the dry tone on 3-4; default and "1-2" are pair 1, "3-4" pair 2,
"5-6" refused naming the take's outputs, "2-3" refused; `--pair` only when not 1; the two
analyses differ as the outputs do), `just rtsan` clean. Audio and UI untouched (swap-test,
canvas-fps not rerun).

**Gotchas for next session.**
- A running Claude session must be restarted to see the new tools (standing gotcha).
- heard.wav and kept renders hold every Output's pair: a metronome Output on 3-4 doubles them.
- Kept render WAVs: ~41 MB per 107 s stereo take; 2 GB in all, oldest deleted first, across
  `candidates/*/renders` and `renders/live`. Analyses (`analyses/`) are small and never pruned.
- A candidate's `boundParams` aren't computed: set_param on a candidate doesn't warn that a
  binding drives the param.
- Changing B in the Takes window restarts the replay's pass from its start (the take is copied
  with the render as heard.wav; ~20 MB per minute of dry).
- The read-only view's rings are computed when shown; live edits meanwhile don't move them.
- Studio tools ignore `target`; any other tool given a non-live target refuses it.
