# TubaRig progress history

Entries 1a–8j (2026-11-30 to 2026-12-07), then everything from 2026-12-08 to 2026-12-13 (the
JB filters and LFO, D-pad subdivisions, QA passes A and B, the YUP bump to d138723b, UX batch 2,
Batches 3–5, and milestones 9 and 10: High Contrast, MIDI and OSC), milestone 11 (11a–11e-3,
AI control and tidy layout, 2026-12-15 to 2026-12-16), then Batches 6–8 and the other
2026-12-14 to 12-16 entries (sidechains, the YUP v3.0.0 bump, Stutter Re-lock, Edge, the Delay
JB family work, Env Window, Mod Crossfade) and milestone 12 (12a–12e, capture, replay, mix
analysis and candidates, 2026-12-17), the rest of December up to 2026-12-26 (the Pi, the visuals),
and 2026-12-26 to 12-30 (the Biomes, pitch cords, SousaFX's layers, delay holds, Fundamental,
critters, Underpass's streets, Presets), moved out of `PROGRESS.md` so they aren't loaded into
every session. Read on demand (grep for a block, a sub-step or a gotcha). Their gotchas that
still apply are collected under **Standing gotchas** in `PROGRESS.md`.

## 1a. Scaffold — 2026-11-30

**Built.** CMake project on YUP pinned at `660b93a` (submodule `third_party/yup`, hash in
`third_party/yup_version.txt`). Configure applies `patches/yup/*.patch` idempotently; patch
0001 adds `YUP_ENABLE_SDL_JOYSTICK` (SDL now reports joystick drivers hidapi, iokit, mfi).
Targets: `TubaRig` (empty white window), `tubarig-render` (stub CLI: `--version`),
`tubarig-tests` (GoogleTest: deadzone maths, fixture check, RTSan smoke test in the rtsan
build only). Presets `default` (Xcode, `build/`) and `rtsan` (Ninja + Homebrew clang 23,
`build-rtsan/`, no app). `justfile` has every §7.1 target; `swap-test`, `gamepad-rate` and
`latency` are stubs that exit 1. Fixtures: `tests/fixtures/tuba_fmaj_scale_2oct.wav` (14 s)
and `tuba_low_chromatic.wav` (15.5 s, lowest notes), 48 kHz 24-bit mono.

**Try.** `just test`, `just rtsan`, `just run` (opens an empty TubaRig window; nothing to hear yet).

**Gotchas for next session.**
- First `just configure` takes ~4 minutes (fetches SDL, GoogleTest, etc.).
- Reading WAVs needs `yup::dr_libs` in the target's MODULES next to `yup_audio_formats`.
- After adding modules, the first Xcode build can fail on stale settings; rebuild once.
- `ld: warning: ignoring duplicate libraries: '-lobjc'` comes from YUP's link flags, not our code.
- RTSan only checks functions marked `[[clang::nonblocking]]` (or under `__rtsan` scoped
  realtime). Mark the audio callback and `EffectNode::process` paths that way in 2a.
- `sousa_fx_generator/tuba_recs/` holds only scales (no staccato or loud passage), so the
  fixtures are scale segments.

## 1b. Audio and gamepad — 2026-11-30

**Built.** `app/audio/AudioEngine`: pass-through, first active input → outputs 1–2, input
meter, `ScopedNoDenormals`; device chosen in the "Audio settings" window
(`yup::AudioDeviceManagerWindow`) and saved on every change to
`~/Library/Application Support/TubaRig/audio-device.xml`. `app/io/GamepadInput`: SDL3 gamepads
on a **dedicated poll thread** (init, `SDL_UpdateGamepads()` every ~1 ms, hot-plug), pushing
timestamped `GamepadEvent`s into two SPSC queues (audio thread drains its one into a
`ControllerState` every block; UI drains the other at 60 Hz). `engine/io/`: `SpscQueue`,
`ControllerState` (sticks up/right positive, triggers 0..1, 8-way D-pad). `app/ui/GamepadView`:
sticks with live scaled-radial deadzone circle (slider in the toolbar), raw vs processed dot,
triggers, buttons, D-pad. `just gamepad-rate` and `just latency` work (app modes
`--gamepad-rate`, `--latency`).

**Gates.**
- `just gamepad-rate`: PASS under the revised gate. Xbox Elite 2: 125 Hz over USB (both the
  GameController and HIDAPI drivers), ~44 Hz over Bluetooth; idle = redrawing, max gap 2.1
  report periods. Plain Bluetooth and USB both work; USB↔Bluetooth hot-plug works.
- `just latency` on **RME MADIface Pro (79250639)**: 310 samples = **6.46 ms** at 48 kHz/64
  (driver reports 157 + 153 exactly; Max measured 311). Over the 6 ms gate; this is the
  interface's limit, accepted by the human, who keeps 48 kHz/64 as the default. For reference:
  48k/32 = 5.12 ms, 96k/64 = 4.90 ms, 96k/32 = 4.23 ms.

**Try.** `just run`, pick the MADIface in Audio settings, play: you should hear the dry mic on
outputs 1–2 and see the meter move. Move sticks: the filled dot stays at the centre inside the
grey deadzone circle and reaches the edge at full throw.

**Gotchas for next session.**
- YUP's macOS main loop pumps SDL at ≤ 60 Hz (YUP_UPSTREAM.md), hence the poll thread. Never
  call SDL gamepad functions from another thread; the poll thread is the only producer of both
  queues.
- macOS asks for **Input Monitoring** the first time a gamepad is unplugged/replugged (SDL's
  HID path); approving it quits the app. Run gamepad tests through the bundle (`open`, as `just
  gamepad-rate` does) so the app's own permission applies.
- Elite 2 paddles arrive as A/B/X/Y (controller firmware default profile), not as paddle buttons.
- `yup::File::userApplicationDataDirectory` is `~/Library` on macOS; add `Application Support`.
- In zsh, `$args` isn't word-split: use `${=args}` when scripting app flags.
- A new source file is picked up only on the second Xcode build after adding it (glob re-check).

## 2a. Engine core — 2026-11-30

**Built.**
- `engine/core/`: `EffectNode` (per PLAN §3) with atomic params that survive recompiles,
  common `trim_in`/`trim_out`/`bypass` (smoothed linear crossfade to dry) and in/out
  `MeterSlot`s (peak, RMS, clip latch); `ParamSpec`, `LinearSmoother`, `ChannelBuffer`.
- `engine/graph/`: `RigModel` (DataTree + schema; `*.tubarig.json` =
  `{ schemaVersion: 1, rig: <DataTree JSON> }`; Node/Param/Cord children); `RigDescription`
  (plain copy for the worker thread); `BlockRegistry`; `RigCompiler` (node reuse by id+type,
  Kahn topological order with cycle detection, auto channel widths, mono↔stereo mixing at the
  wire, latency compensation with per-cord delays, every buffer preallocated); `RenderPlan`;
  `Engine` (compile worker, single atomic `EngineSnapshot*`, verify-after-store acquire,
  `ReleasePool` frees retired snapshots off the audio thread; chunks device blocks to maxBlock).
- Blocks: Input (device channel, DC block, HPF 20 Hz default; input meter = raw device signal),
  Output (two device channels from `first_channel`, DC block, optional HPF; input trim = master),
  Gain.
- `tubarig-render --rig R --in IN.wav --out OUT.wav [--block N] [--tail S]` prints per-block meters.
- App: plays the current rig live (last session's `current.tubarig.json` in Application Support,
  else Input → Gain → Output); "Load rig..." button and `--rig FILE`; per-block meter strip
  (click clears clip latches).

**Gates.** `just test`: 18 tests (model round trip and rejection, gain accuracy, compile
errors, node reuse, latency-compensated parallel paths, 44.1/48/96 kHz × blocks 1–2048, 300
publishes while an audio thread runs, meters). `just rtsan`: clean, including the CLI render of
the tuba fixture, and two death tests proving RTSan catches an allocation inside a block run
through `Engine::process`. Heard live by the human: loading `gain_chain.tubarig.json` while
playing drops 6 dB with no click.

**Try.** `just run`, play, watch the meter strip; Load rig → `tests/fixtures/rigs/gain_chain.tubarig.json`.

**Gotchas for next session.**
- Click-free rig loads today come only from node reuse (same id and type → same instance,
  params smoothed). A changed type or new id swaps hard until SwapManager (3a).
- RTSan: this clang has no public `ScopedSanitizeRealtime`; use `TUBARIG_NONBLOCKING`. Test
  allocations must survive the optimiser (call `malloc` through a volatile pointer).
- Rig param values the model doesn't mention reset to defaults on recompile; bindings (Step 5)
  must re-assert their targets each block.
- `MeterSlot::take()` has one consumer: the UI strip (or the CLI report), not both.
- The Output block has no output port, so its `trim_out`/`bypass` do nothing; use its input trim.

## 2b. EQ and Overdrive — 2026-11-30

**Built.**
- `engine/dsp/RbjBand.h`: one yup_dsp RBJ biquad (TDF-II, double state) per channel with
  smoothed freq/Q (one-pole on the log) and gain (one-pole, dB), redesigned per 16-sample
  sub-block only while moving; 0 dB bells/shelves are skipped. `PassFilter`: Butterworth
  HP/LP, 12 or 24 dB/oct, on/off and slope are 20 ms crossfades.
- `EQ` block: HP, low shelf, 3 bells, high shelf, LP (21 params).
- `Overdrive` family, variants `Simper` and `Tape`, sharing: pre-emphasis high shelf
  (800 Hz, `emphasis_db`) → 4× polyphase-IIR halfband oversampling (yup_dsp) → core → tone
  LP → down → exact inverse de-emphasis → mid trim bell → mix with latency-aligned dry.
  Common params `drive_db, emphasis_db, mid_db, mid_hz, tone_hz, mix` (role-tagged); level is
  `trim_out`. Latency 5 samples at 48 kHz, reported, so parallel paths line up.
  - Simper: from `sousa_fx_generator` simper_overdrive (rated 5): diode feedback solved by
    bracketed Newton, op-amp rails, level matching to the −12 dBFS/200 Hz reference.
    Extras `gain_db, tight_hz, asym`.
  - Tape: Airwindows ToTape9 (MIT, rated 5), ported from the original C++, per channel.
    Extras `tilt, shape, flutter_ms, flutter_hz, bias, head_bump, head_hz, clip_db`.
- `EffectNode` bypass now delays its dry copy by `latencySamples()`, so bypassing a latent
  block stays time-aligned.
- Rig fixture `tests/fixtures/rigs/eq_overdrive.tubarig.json` (EQ → Simper → Tape, plus a
  parallel −12 dB dry path), rendered by `just rtsan`.

**Gates.** `just test`: 24 tests; EQ vs the analytic curve (analog prototypes bilinear-mapped,
computed independently of yup's designer) within ±0.1 dB for 4 settings × 15 freqs × 44.1/48/96
kHz; EQ flat by default and HP toggle click-free; Overdrive mix 0 = dry delayed by exactly
the reported latency; Simper level-matched (±1.5 dB at 0/12/24 dB drive) and distorting;
Tape THD rises with drive; both survive 44.1/48/96 × blocks 1–2048. `just rtsan`: clean,
including the new rig render. CPU: 14 s of audio through EQ + both overdrives in 0.5 s
(RelWithDebInfo), ~4 % of a core. Heard live by the human on the eq_overdrive rig: sounds good.

**Try.** `just run`, Load rig → `tests/fixtures/rigs/eq_overdrive.tubarig.json`: a 700 Hz lift,
Simper at 70 % mix into Tape with slight flutter, under a quiet clean path. Expect warm grit
that stays about as loud as the dry tuba, more bark on loud notes.

**Gotchas for next session.**
- ToTape9's knobs depend on sample rate through `overallscale`; at 4× oversampling it runs at
  ~4.35 (ClipOnly spacing 4). Its flutter buffer is sized in `prepare()` for 10 ms.
- The app has no parameter UI yet; tweak params in the rig JSON and reload.
- Changing a node's variant (Simper ↔ Tape) on the same id builds a new instance, so it swaps
  hard until SwapManager (3a); param values carry over only through the rig file.

## 2c. Delay and Reverb — 2026-11-30

**Built.**
- `engine/dsp/DelayLine.h`: power-of-two buffer, Hermite cubic read; shared mix law (dry at
  unity up to 50 %, wet reaches unity at 50 %).
- `Delay` (variant `Digital`, tail `ringOut`): `time_ms` 1–2000 (one-pole glide ~80 ms,
  repitches), `feedback` 0–120 %, HP/LP (RbjBand) and a linked peak limiter in the loop
  (`limit_db` caps what recirculates, after the feedback gain), `freeze` (input muted,
  feedback 100 %, filters out of the loop; 20 ms crossfades), `mix`. Processed in 16-sample
  sub-blocks; min time 1 ms guarantees reads never touch unwritten samples.
- `Reverb` family (tail `ringOut`, stereo out): shared predelay (slew-limited, click-free) and
  mix; common `mix, decay_s, predelay_ms, damp_hz, width`.
  - `Plate`: Dattorro (DAFx-99 Table 1 taps), from `sousa_fx_generator` rev_plate_dattorro
    rev. 3 (rated 5); true RT60 decay; extras `diffuse, wobble_ms, wobble_hz`.
  - `Freeverb`: `yup::Reverb`; decay_s mapped to comb feedback (0.6–10 s), damp_hz to damping.
- Rig fixture `tests/fixtures/rigs/full_chain.tubarig.json` (Gain → EQ → Simper → Delay →
  Plate), rendered with a 4 s tail by `just rtsan`. Test helper `tests/NodeRunner.h`.

**Gates.** `just test`: 30 tests (echo timing ±1 sample and 50 % repeat ratio; 120 % feedback
bounded by the limiter and still ringing; freeze holds within 1 dB and decays after release;
reverb RT60 within 30 % for both variants at 1.5 and 4 s; mix 0 = dry exactly, mix 100
stereo; all three at 44.1/48/96 × blocks 1–2048). `just rtsan`: clean. Heard live by the
human on the full chain: sounds good. CPU: 18 s rendered in 0.4 s (~2 % of a core).

**Try.** `just run`, Load rig → `tests/fixtures/rigs/full_chain.tubarig.json`. Swap
`"variant": "Plate"` for `"Freeverb"` in the file to compare.

**Gotchas for next session.**
- Freeze keeps the loop limiter active, so frozen material louder than `limit_db` is held at it.
- Freeverb's decay mapping assumes its mean comb length (31.2 ms); damping only bites above
  ~7 kHz at 48 kHz (yup::Reverb caps it at 0.4).
- Variant changes and deletions still swap hard; ring-out arrives with SwapManager (3a).
  `tailEstimateSeconds()` is implemented for Delay (repeats to −80 dB, 12 s cap) and Reverb (decay_s).

## 3a. Tail policies — 2026-11-30

**Built.**
- `engine/graph/Swap.h`: `SwapClock`, `SwapEnvelope` (equal-power or unity-sum fades on a
  raised-cosine time base, so no slope corners), `Ghost` (an outgoing node that keeps
  running, with its own clock and retire logic).
- `RigCompiler` now diffs against the previous compile (`RigCompiler::State`, owned by the
  Engine):
  - A replaced (variant/type change) or deleted node becomes a **Ghost**, wired by id to
    whatever has those ids now. `crossfade`: output equal-power out over 30 ms. `ringOut`:
    what live blocks feed it fades over 20 ms (unity-sum), output stays at unity; retires
    when RMS < −80 dBFS for 100 ms, or fades over 500 ms from min(tailEstimate × 1.5, 12 s).
    `instant`: a 5 ms equal-power crossfade (so gains never jump). Ghost→ghost links pass
    at unity, so deleting a delay and a reverb together rings out as a chain.
  - New nodes fade in with the outgoing node's policy (else their own); cords that appear
    or vanish between kept nodes (the gap a delete closes, the cord an insert replaces)
    fade with the policy of the block next to them.
  - Unnamed params on a replacement of the same family copy over **by role tag**.
  - Compensation delays are shared across compiles while the cord and delay stay, so
    recompiles no longer zero parallel-path delay lines (that was a small click before);
    a changed delay crossfades old into new.
- `Engine`: `setRig()` waits (≤ 250 ms) for the live plan's fade-ins before publishing the
  next one; `setSwapFades(false)` for hard-swap references; `getNumGhosts()`.
- `tubarig-render --swap-test --block N` (`cli/SwapTest.cpp`): an 11-state script over the
  full chain (Overdrive Simper↔Tape, Reverb Plate↔Freeverb, delete/insert of Delay, EQ,
  Reverb, Gain) every 750 ms over both tuba fixtures and a 30 Hz–2 kHz sweep; ring-out cases.
- Fixture rigs `full_chain_swapped.tubarig.json` (Tape, Freeverb, no Delay) and
  `dry.tubarig.json` (Input → Gain → Output).

**Gates.** `just swap-test` (built in the optimised RTSan tree, so the swap path is also
RT-checked) PASS at 32/64/128: 0 frames over the no-swap baseline + 3 dB (worst +1.6 dB);
the same script with hard swaps trips 20–211 frames (up to +77 dB), proving the detector;
finite; worst block 9 % of budget. Ring-out: after deleting Reverb / Delay / both, or Plate→
Freeverb, the next 200 ms are within 2 dB of the no-swap tail (hard swaps: −25 to −50 dB);
every tail retires by itself. `just test`: 31 tests. `just rtsan`: clean. Heard live by the
human loading full_chain → full_chain_swapped → dry → full_chain while playing: sounds good.

**Try.** `just run` on `full_chain.tubarig.json`, play and hold a note, then Load rig →
`full_chain_swapped.tubarig.json` (drive changes character, delay echoes and plate tail
keep ringing under the new Freeverb), → `dry.tubarig.json` (all effects go; echoes and
reverb ring out naturally), → back to `full_chain` (effects fade in). No clicks anywhere.

**Gotchas for next session.**
- Click metric: per-10 ms-frame peak of the 2nd difference vs the max of no-swap renders of
  the rigs before/after the swap **and the five before** (ghost tails still sound there).
  Linear fades failed it (a slope corner on a 41 Hz sine reads +30 dB); keep fades smooth.
- Ghosts never change port widths of live nodes; ports, latency and compensation come from
  the rig's own cords. A ghost's latency is not compensated (comb for ≤ 30 ms at most).
- Swaps from an empty rig don't fade (first load plays immediately).
- Rewiring between kept nodes gets a plain 30 ms crossfade per cord here; the full subgraph
  crossfade, bypass via the same path and the CPU guard are 3b.
- If ghost links would form a cycle, the swap falls back to hard (with a warning).

## 3b. Rewiring and bypass — 2026-11-30

**Built.**
- **Rewiring.** Cords added or removed between kept blocks crossfade (from 3a). A reorder
  (a → b becomes b → a) would loop old cords into new ones; the compiler now finds the
  kept blocks on such a loop whose inputs changed and **rebuilds** them as fresh instances
  (retrying the compile; state untouched until it succeeds). The old instances ghost out on
  the **old wiring** (ghosts that went out together link to each other, `Ghost::*Link::peer`),
  the new ones fade in on the new — old subgraph → new subgraph. A ring-out ghost feeding a
  short crossfade ghost also feeds the replacement, so tails survive. If a ghost's target
  later disappears it follows it into that block's ghost.
- **Bypass** (in `EffectNode`) follows the tail policy, with S-curve unity-sum fades against
  the latency-aligned dry: crossfade/instant → wet→dry over 30 ms, process() stops when fully
  bypassed and the block is `reset()` before it fades back in; ringOut → input fades out over
  20 ms while dry fades in and the tail keeps ringing, then (silent 100 ms + 20 ms fade)
  process() stops.
- Retiring a tail on silence now fades its last 20 ms (ghosts and ring-out bypass) instead of
  stepping to zero from −80 dBFS.
- **CPU guard.** Every node's process time is metered on the audio thread (EMA, ns/sample;
  `steady_clock`). `Engine` projects load = live blocks + live ghosts + new instances (costed
  by type/variant, else what they replace); over `setCpuBudget()` (default 70 %) `setRig()`
  waits for tails to retire (≤ 13 s, newest request wins), `setRigNow()` warns.
- Swap-test script grows to 21 states: + bypass toggles (Reverb, Overdrive), reorders
  (Reverb↔Delay, Overdrive↔EQ) and a series → parallel split; each input starts at a
  different point in the cycle. Fails on any hard fallback. Ring-out cases + "delete Reverb
  after Delay", each with a click check at the swap. Fixtures `full_chain_reordered` and
  `full_chain_bypassed` (all four effects bypassed).

**Gates.** `just swap-test` PASS at 32/64/128: 0 frames over baseline + 3 dB (worst
+1.6 dB), 0 hard fallbacks, hard-swap reference 20–323 frames over; worst block ≤ 8 % of
budget (one 58 % outlier at 128, OS jitter). `just test`: 35 tests (+ ring-out bypass,
reorder rebuild, CPU guard queueing, bypass toggled by a rig reload). `just rtsan`: clean. Heard live by
the human: no clicks on any load, and the all-bypassed rig drops the effects.

**Try.** `just run` on `full_chain`, play, then Load rig → `full_chain_reordered` (Overdrive
before EQ, Reverb before Delay: echoes of a reverb now; the old order's tails ring out),
→ `full_chain_bypassed` (EQ, drive, delay and reverb all bypassed: the echoes and reverb
stop taking input and ring out, then it is the dry tuba), → `full_chain`. No clicks.

**Gotchas for next session.**
- The 1e-4 click floor equals −80 dBFS: anything that "stops" at that level must still fade.
- Series rebuilds fade each block (sin × sin), so a reordered chain dips ~3 dB for 30 ms.
- The CPU guard's costs come from Debug builds when running `just run`; numbers are high
  there. The guard only waits while ghosts exist (waiting can't help otherwise).
- Bypass is a param, not a recompile: bindings (Step 5) can toggle it directly.
- Bypassing a ring-out block doesn't silence it at once (its tail rings, by design), and the
  mini-rig's drive is mild: the first bypass fixture (drive + reverb only) sounded unbypassed
  to the human. The engine was verified correct; the fixture now bypasses everything.

## 4a. Canvas and Rig editor — 2026-11-30

**Built.**
- `app/canvas/Canvas`: the shared editor canvas in the Pd look (§5). White page, 1-px black
  boxes with a JetBrains Mono label (`type variant`), inlets on top and outlets on the bottom
  edge, straight cords (2 px audio, 1 px control), blue selection. Zoom/pan maths, port and
  cord hit tests and the wire-drag state machine adapted from YUP's `AudioGraphComponent`
  (ISC), decoupled from `AudioGraphModel`. One component paints everything (no child per box).
  Click/shift-click/rubber-band select, drag boxes, drag outlet→inlet (or onto a box) to
  connect, click a cord to select it, Delete/Backspace, Esc, two-finger scroll pans,
  cmd+scroll zooms, space or middle-drag pans.
- `engine/graph/RigEdits`: the editor's operations on `RigModel` (one undo transaction each):
  `addBlock` (unique ids `delay`, `delay2`…), `deleteBlocks` (closes the gap: every
  surviving block that fed a deleted chain is wired to every block it fed, unless already
  wired or looping), `insertOnCord`, `connect` (refuses duplicates, bad ports, loops),
  `disconnect`, `setVariant`, `moveBlock`; `blockCatalog()` (ports, policy per variant).
- `app/editor/RigEditor`: palette of block types (drag onto the canvas; onto a cord to insert),
  drag an unconnected box onto a cord to insert it, click the underlined variant for the
  variant dropdown (hot-swap), right-click background for an Add menu, thin in/out peak bars
  beside each box. Every edit → `RigSession::commit()` (recompile + save current.tubarig.json;
  moves only save). Replaces the meter strip in the main window (gamepad view on the right).
- **Swap fix found by the edit test:** a block that goes out (ghost) now keeps the old cord's
  compensation delay on its input (and output) links. Before, replacing a ring-out block fed
  by two latency-mismatched paths made its input jump by the compensation (5 samples behind
  Overdrive) at the swap: +9.6 dB on the sweep.

**Gates.** `just swap-test` now also runs `tubarig-render --edit-test` (14 editor operations
on `full_chain` via `edits::` — variant dropdowns, palette drops onto cords, delete with gap
closing, multi-delete, parallel send connect/disconnect, drag a box onto a cord, a refused
loop — each 750 ms apart, same click/finite/load/fallback checks): PASS at 32/64/128, worst
+1.6 dB (+3.00 dB once at 128, see gotchas), hard-swap reference trips. `just canvas-fps`
(new): 20 boxes, 60.0 frames/s at 60 Hz with audio and meters running, paint 1.2 ms mean in
Debug. `just test`: 36 (+ RigEdits). `just rtsan`: clean. Heard live by the human editing while
playing (variant dropdown, palette inserts, deletes, cords): sounds good.

**Try.** `just run` (on `full_chain`), play, then: click `Simper` on the Overdrive box →
Tape (drive changes, no click); drag `Delay` from the palette onto a cord (echoes fade in);
click the Reverb box, Delete (tail rings out, the gap closes); drag from Gain's outlet to the
Reverb inlet for a parallel send; click a cord and Delete it.

**Gotchas for next session.**
- `MeterSlot::take()` has one consumer, now the Rig editor. `app/ui/BlockMeterStrip` is no
  longer shown; the Gain Strip (4b/5c) must share readings with the editor, not take() too.
- Every edit is already an undo transaction on `RigModel::getUndoManager()`; 4b only needs to
  wire undo/redo keys and call `RigSession::commit()` after undo().
- Removing a dry cord while a chain fades in (Gain→Output → full chain) is an equal-power
  crossfade of correlated dry signals: a +3 dB, 30 ms bump. It sits exactly at the click
  margin at 128 (deterministic). A unity-sum fade for cords replaced by an insert would fix it.
- Box widths assume a 0.6 em monospace advance; changing the font means changing `labelWidth`.
- `RigSession::setAutoSave (false)` for test modes, so they never replace the user's rig.

## 4b. Inspector, undo, Gain Strip, power button — 2026-11-30

**Built.**
- **Power button** (toolbar, `Engine::setPower`). Off: the output fades out over 50 ms, then
  `Engine::process` outputs silence and acquires nothing; `setRig()`/`setRigNow()`/`prepare()`
  only store the rig; `collectGarbage()` drops the plan with every ghost and node. On: one
  compile into fresh nodes (empty delay lines and reverbs), raised-cosine fade-in over 50 ms
  applied to **both the device inputs and the outputs** (fading only the output let fresh
  delays/reverbs see the input start mid-waveform; the echo replayed that step at full level,
  +28 dB). The app starts on; power isn't saved. Toolbar shows "POWER OFF" while off.
- **Undo/redo**: cmd+Z, shift+cmd+Z, cmd+Y → `UndoManager::undo/redo` + `RigSession::commit()`.
  **Copy/cut/paste** (cmd+C/X/V; pastes offset 20 px each time, pasted blocks selected) and
  cmd+A, via new `edits::copyBlocks/pasteBlocks` (params and inner cords come along, fresh ids).
- **Inspector** (`app/editor/Inspector`, right of the canvas): every parameter of the single
  selected block as Pd-style sliders (log/dB/integer/toggle tapers from `ParamSpec`, now in
  `CatalogEntry::params`). Drag (shift = fine), double-click = default, click toggles (bypass).
  A drag writes the live node immediately and the model in one undo transaction, then commits
  on mouse-up (`edits::setParam (…, newTransaction)`).
- **MeterBank** (`app/ui/MeterBank`): the single `MeterSlot::take()` reader, shared by the
  canvas box meters and the **Gain Strip** (`app/ui/GainStrip`, bottom right): one meter per
  block in signal order, main path (longest Input → Output chain) or "all", RMS bar in zones
  (green/yellow/orange), 1.5 s peak-hold tick, red box latched above −1 dBFS (click clears),
  ±dB stage deltas. Meters freeze while power is off. `BlockMeterStrip` removed.
- `--rig` with a bad path now falls back to the startup rig instead of an empty one.

**Gates.** `just test`: 40 (+ `RigEdits.UndoRedoEveryEditType` — add, insert, connect,
disconnect, variant, move, param new/existing, bypass, delete with gap closing, paste: each
undo restores the JSON exactly, redo re-applies, whole history unwinds to the loaded file;
`RigEdits.CopyPaste`; `Power.OffFiftyEditsOn` — full chain playing, power off (exact silence,
no compile, 0 ghosts), 50 edits through `edits::` + `setRig`, power on: node list equals a
fresh compile of the final rig, every node a fresh instance, worst click frame **+0.21 dB**
vs the final rig playing all along (gate +3 dB), level within 3 dB after 1.5 s;
`Power.IdempotentAndStoresRig`). `just rtsan`: clean. `just swap-test`: swap and edit PASS
at 32/64/128 (worst +1.6 dB). `just canvas-fps`: 60.0 fps, paint 1.0 ms mean. Heard and used live by the human: sounds
good; inspector parameters work (after the catalog fix).

**Try.** `just run`, play. Click the Delay box: the inspector shows its params; drag
Feedback (echoes change at once), cmd+Z (back), shift+cmd+Z. Toggle Bypass on Reverb.
Select Overdrive + Delay, cmd+C, cmd+V, wire the copy in. Watch the Gain Strip's deltas
(EQ/drive gain) and hit the red box with a loud note, click to clear. Press **Power: on** →
off (fades out, silence), make lots of edits (instant, no DSP), Power on: the new chain
fades in over 50 ms with no burst of old echoes.

**Gotchas for next session.**
- `setPower (true)` compiles on the calling (main) thread and may wait up to 200 ms for the
  off-fade if audio isn't running.
- While off, compile errors only appear at power on (`setPower` returns the error).
- Inspector values come from the model (Param child else default); a param a binding moves
  (Step 5) won't show there unless the inspector also reads the live node.
- `UndoManager` groups actions into transactions on a 500 ms timer too; a slow inspector drag
  with pauses can split into several undo steps.
- The Gain Strip's "main path" picks the longest chain; per-path toggles (§A6) are just
  main/all for now. Delta labels compare smoothed RMS of consecutive shown blocks.
- `--rig` (and Load rig) replace `current.tubarig.json`, as before; backups arrive in 4c.
- Nodes made with a registry entry's raw `create()` have no params until `initialise()`;
  use `BlockRegistry::create()`. (The catalog missed this at first: the inspector showed
  only the block name, found by the human.)

## 4c. Rig presets — 2026-11-30

**Built.**
- `engine/presets/PresetFile`: shared reader/writer for every preset kind (Bindings and
  Performance join in 5c). Files are `{ "schemaVersion": N, "kind": "<kind>", "<kind>": … }`.
  `read()` refuses newer versions and other kinds ("this is a bindings preset, not a rig"),
  then runs migrations step by step on the parsed JSON, before it becomes a DataTree.
- `engine/presets/migrations/`: one file per step plus a list (`RigMigrations.cpp`). Rig
  schemaVersion is now **2**; `rig_v1_to_v2.cpp` adds the `"kind": "rig"` tag (v1 files were
  always rigs). The fixtures stay at v1 on purpose, so the tests keep proving old files load.
- `engine/presets/BackupRing`: 20 numbered backups, `backups/current.01.tubarig.json` newest;
  skips a copy identical to the newest. `RigSession` backs up `current.tubarig.json` at
  startup (the last session's rig), before every preset load (Load rig, `--rig`), and on quit
  (after saving). Edits still save `current.tubarig.json` on every commit.
- **Save rig...** button: saves a `.tubarig.json` anywhere and names the rig after the file.
- A failed preset load no longer touches the current rig or the backups.

**Gates.** `just test`: 44 (+ `Presets.SaveLoadRoundTripIsIdentical` — a rig with Unicode
name, variants, fractional positions and awkward float params: save → load → save is
byte-identical in memory and through a file, floats exact; `Presets.OldFilesLoadAndMigrate` —
every fixture is v1, loads with its content untouched, saves as v2 with the kind tag and then
round-trips identically; `Presets.RefusesWhatItCannotRead`; `Presets.BackupRingKeepsTwentyNewestFirst`).
`just rtsan`: clean. `just swap-test`: swap and edit PASS at 32/64/128 (fixtures load via
the migration). Checked live: launch + quit leaves the previous v1 rig as `current.02` and
the session's v2 rig as `current.01`. Checked by the human: Save rig, then a load, left the
saved rig as `current.01`; backups work well. (`~/Library` is hidden in Finder: use
shift+cmd+G. A "Backups..." button is deferred to a later UX pass, by the human's choice.)

**Try.** `just run`, edit, **Save rig...** → `~/Documents/My Rig.tubarig.json` (the toolbar
shows "rig: My Rig"). Load rig → a fixture, then look in `~/Library/Application Support/
TubaRig/backups/`: the rig you had is `current.01.tubarig.json`; load it back to undo the load.

**Gotchas for next session.**
- Numbers come back from JSON as ints when whole (`0`, not `0.0`), so a loaded DataTree is
  not `isEquivalentTo` the in-memory one it came from; compare JSON text, or two loaded trees.
- A new migration: add `rig_vN_to_vN+1.cpp`, list it in `RigMigrations.cpp`, bump
  `RigModel::schemaVersion`, and keep a vN fixture. Bindings (5a/5c) gets its own `Kind` and list.
- Backups go by content, not time: relaunching without changes adds none.
- Loading a preset clears undo history (as before); the backup ring is the way back.

## 5a. Binding engine, headless — 2026-11-30

**Built.**
- `engine/bindings/BindingModel`: DataTree `Bindings { Block { id, type, x, y, <settings> },
  Wire { from, fromPort, to, toPort } }`, saved as `*.tubabind.json` through the 4c preset
  reader (`"kind": "bindings"`, schemaVersion 1); `BindingDescription` is the plain copy
  for the compiling thread. Settings are the block's other properties (strings or numbers).
- `engine/bindings/BindingBlock.h`: port types Value/Gate/Trigger/Index/Vec2 (one `Signal
  {x, y}` carries all; the §A3 coercions are allowed, anything else is a compile error),
  `BindingBlock` (const `configure()` on the compiling thread, `tick()` on the audio thread),
  `GraphAction` (trivially copyable), combine modes.
- 16 blocks (`engine/bindings/blocks/BindingBlocks.cpp`, every §4.2 row): Button,
  AnalogTrigger, Stick, DPad; Deadzone (scaled_radial default, radial, axial; inner/outer;
  `inDeadzone`), SplitAxes; Toggle, LongPress; Logic (and/or/xor/not over wired inputs),
  Select; Scale, Curve (power/exp/log/scurve/audio, bipolar); Smooth (up/down ms); Menu
  (next/prev/set, wrap, names); Target (absolute/normalized/relative; combine
  last/add/multiply/max/min/priority — a higher `priority` always wins, equal ones combine);
  GraphAction (bypass toggle/on/off, variant next/prev/name, preset name).
- `BindingCompiler` / `BindingProgram`: checks ports, types and one wire per input; Kahn
  order (a loop is an error; no Previous block yet); resolves each Target's `node.param` to a
  parameter slot in **that snapshot's** plan (live nodes only, never ghosts); unresolved →
  no-op + warning + `Engine::getUnresolvedTargets()`. **State carry-over:** block instances
  are shared by successive programs while id and type stay (only the audio thread touches
  state; config is per program), so latches, menus and smoothing survive any recompile.
- `Engine`: `EngineSnapshot { plan, bindings }`; `setBindings()` recompiles the current rig
  with the new bindings (nodes reused); `process (…, const ControllerState* pad)` ticks the
  bindings once per device block before the plan, then writes combined params (clamped);
  graph actions go audio → main through an SPSC queue (`popGraphAction()`).
- App: `AudioEngine` passes its ControllerState; the main timer applies graph actions as
  Rig edits (`RigSession::applyGraphAction`: bypass/variant via `edits::`, preset loads
  `Application Support/TubaRig/presets/<name>.tubarig.json`). Bindings load from
  `current.tubabind.json` or `--bindings FILE` (which becomes current).
- Fixture `tests/fixtures/bindings/full_chain_demo.tubabind.json` for `full_chain`.
- Fixed on the way: `presets::read` checks the kind before the version (a rig file loaded
  as bindings said "newer TubaRig"); the engine's "recompile current" request reads the rig
  at compile time (queuing a copy could publish an empty rig over a `setRigNow`).

**Gates.** `just test`: 54 (+10 Bindings: stick → deadzone → split → curve → smooth →
scale → delay feedback (the 5b scenario, headless); buttons/toggle/long press/graph actions
(one request per gesture); menu/select/logic/D-pad and add-combine; target modes (log-taper
normalized, relative accumulation, priority over order); state survives a bindings + rig
recompile, a type change starts fresh; **deleting the targeted node makes the binding a
no-op** (unresolved reported, the ghost isn't written, re-adding the node re-resolves);
compile errors (type mismatch, loop, bad settings) leave the rig playing; determinism;
model round trip + deadzone modes; the demo fixture resolves). 20 repeats of the
Bindings/Engine/Power tests: no failures. `just rtsan`: clean with every block type ticked
through `Engine::process`. `just swap-test`: PASS ×6. Played live by the human with the
demo bindings on `full_chain`: feels good.

**Try.** `just run` (on `full_chain`; the demo bindings are already current, or pass
`--bindings tests/fixtures/bindings/full_chain_demo.tubabind.json`), play and:
- push the **left stick up**: delay feedback rises from 45 % to 110 % (squared curve,
  smoothed) — long, building echoes; let go and it eases back;
- squeeze the **right trigger**: reverb mix 25 → 80 %;
- **tap A**: reverb bypass toggles (tail rings out / fades in); **hold A** 0.4 s: Overdrive
  switches Simper ↔ Tape;
- **hold LB**: delay freeze (the echoes hold until you release).

**Gotchas for next session.**
- A wired Target writes every tick, so the inspector can't move a bound parameter (the
  binding re-asserts it); that's the intended "bound" behavior but may surprise.
- Bindings tick once per device block (64 samples ≈ 1.3 ms): a press shorter than one block
  is missed (the pad reports every 8 ms, so it can't happen with the Elite 2).
- A bindings-only change recompiles the rig too (no swaps, nodes reused) — cheap, but it
  goes through the transition wait like any setRig.
- `Engine::process` gained a `pad` argument (defaults to null = idle pad).
- The CLI's sample-vector alias was renamed `Samples` (it clashed with `tubarig::Signal`).
- Binding state is kept across power off/on and device restarts (it's controller state).
- Variant swaps by a Graph Action go into the rig's undo history.

## 5b. Binding editor — 2026-11-30

**Built.**
- `app/editor/BindingEditor` on the shared canvas: palette of the 16 binding blocks,
  boxes labelled `type` + key settings (`Button a`, `Target delay.feedback`), cords by port
  type — Value/Gate thin, **Trigger dotted, Index dashed, Vec2 double** — a Target whose
  node/param isn't in the rig is **red**. **Live number boxes** beside every block (values;
  filled squares for Gates/Triggers; sinks show their input), read from a lock-free monitor
  in the live `BindingProgram` (`Engine::getBindingValues()`, under the compile lock so the
  snapshot can't be retired). Status line: compile error, Learn hint, or unresolved count.
- `app/editor/BindingSettingsPanel` (right): each setting from the block's new
  `SettingSpec`s — menus for choices, Rig blocks, a block's parameters (from the catalog) and
  Graph Action arguments (toggle/on/off, next/prev/variants, preset files); typed numbers
  and names (`yup::InPlaceTextEditor`); inlets/outlets with their types; why a box is red.
- `engine/bindings/BindingEdits` (`bedits::`): add, delete, connect (type check with the §A3
  coercions, loop check, a new wire into a used inlet replaces it), disconnect, move, set,
  copy/paste, `summary()`; each one undo transaction. Keys as in the Rig editor.
- **Learn** (toolbar "Learn"): move a gamepad control → its Source block drops (Button with
  its name, D-pad, Stick/AnalogTrigger with its side; waits for all controls to rest between
  learns); in the Rig view, click a parameter in the inspector → a **normalized** Target for
  it drops (the click doesn't edit while learning). Sources line up along the top, targets
  along the bottom; each learn is one undo step.
- Toolbar: **View: rig / bindings**; Load/Save follow the view (`.tubabind.json`);
  bindings join the backup ring and the save on quit. `--view bindings` starts there.
- Shared `app/canvas/Palette` (both editors); `CanvasCord::style`, `CanvasBox::error`.
- Taper maths (`toNormalized`/`fromNormalized`) moved to `engine/core/Params.h`.
- Demo fixture respaced into top-to-bottom chains.

**Gates.** `just test`: 57 (+ `BindingEdits.OperationsAndUndo` — every editor operation
undoes and redoes exactly; `BindingEdits.RefusalsLabelsAndStyles` — type/loop/port refusals,
labels, port types, every block describes itself; `Bindings.LiveValuesForNumberBoxes`).
`just rtsan`: clean. `just swap-test`: PASS ×6. `just canvas-fps`: PASS. **Human gate
passed:** the human built "left stick Y → delay feedback, with deadzone, curve and
smoothing" in under 2 minutes.

**Try.** `just run`, **View: rig**, select the Delay box, **Learn: on**, push the left
stick up (a `Stick left` drops), click **Feedback** in the inspector (a `Target
delay.feedback` drops), **Learn: off**, **View: bindings**. Drag Deadzone, SplitAxes, Curve
and Smooth from the palette; wire Stick → Deadzone → SplitAxes (outlet 2, `up`) → Curve →
Smooth → Target. Push the stick: the number boxes move and the echoes build.

**Gotchas for next session.**
- macOS re-asks for the microphone after every rebuild (the app's signature changes).
- A fresh program's number boxes read 0 until its first tick (one audio block).
- `BindingSettings` (engine, a block's settings map) vs `BindingSettingsPanel` (UI).
- The inspector only shows Rig parameters; binding settings live in the settings panel.

## 5c. Perform view and presets — 2026-11-30

**Built.**
- `engine/presets/Performance`: `*.tubaperf.json` = `{ "schemaVersion": 1, "kind":
  "performance", "performance": { name, notes, rig: <whole rig preset>, bindings: <whole
  bindings preset> } }`. The rig and bindings are embedded as complete documents, so each runs
  its own migrations. `RigSession::loadPerformanceFile` (backs up first, replaces rig and
  bindings, both through the hot-swap path) / `savePerformanceAs`.
- **Target fallback** (§A7): a Target resolves by `node.param`; if that node is gone, by its
  new `node_type` setting + role tag (the first live block of that type, in signal order, whose
  param id or role matches). Learn and the settings panel's node menu fill `node_type`. (Not
  `type`: that's the block's own type property.)
- **Perform view** (View button cycles rig → bindings → perform; `--view perform`): the
  performance name and notes, an **Active Bindings** list (`app/ui/ActiveBindings`: every
  Rig parameter a Target drives, live value + a bar along its taper, black while moving and for
  a second after; Targets not in the rig in red), the Gain Strip enlarged below, the controller
  view on the right. `Engine::getBoundParams()` reads it from the live program.
- Load/Save follow the view: `Load perf...` opens in the factory folder.
- **Factory presets** in `presets/factory/` (one controller layout: left stick up = the main
  move, RT = the wet amount, tap A = on/off of the signature effect):
  - **Clean Tuba**: EQ (HP 35, −2 dB at 250, +2 dB at 2.5 k) → Plate 15 %. RT: reverb mix
    15–45 %; left stick up: decay 1.8–6 s; tap A: reverb on/off.
  - **Dub Delay Solo**: EQ → Delay 430 ms (dark loop, 250 Hz–2.5 kHz) → Plate. Left stick up:
    feedback 55–112 %; right stick up: brighter repeats (LP 2.5–7 kHz); RT: delay mix 35–75 %;
    hold LB: freeze; tap A: delay on/off.
  - **Grit + Plate**: Gain → EQ (+3 dB at 700) → Simper 12 dB, 80 % → Plate. Left stick up:
    drive 12–30 dB; RT: plate 25–70 %; tap A: drive on/off, hold A: Simper ↔ Tape; tap B:
    plate on/off.

**Gates.** `just test`: 61 (+ `Presets.BindingsRoundTripIsIdentical`,
`Presets.PerformanceRoundTripIsIdentical` (Unicode notes; parts equal their sources; kinds
refuse each other), `Bindings.TargetFallsBackToNodeType`, `Presets.FactoryPresetsLoadAndPlay`
(each factory preset compiles with every Target resolved, plays above −30 dBFS RMS and below
+6, stays finite, and left stick up + RT move at least two parameters)). `just rtsan`: clean
(the factory presets tick under RTSan too); 5 repeats of Bindings/Presets/Power under RTSan
pass. `just swap-test`: PASS ×6. `just canvas-fps`: 60.0 fps. Played live by the human: all
three factory presets sound good and play right.

**Try.** `just run`, **View** until "View: perform", **Load perf...** → `Dub Delay Solo`.
Play; push the left stick up: the `delay.feedback` row turns black and its bar climbs, the
echoes build; squeeze RT for more echo; hold LB to freeze. Load `Grit + Plate` and `Clean
Tuba` the same way; their notes sit at the top of the view.

**Gotchas for next session.**
- Factory presets load from the source tree (`TUBARIG_FACTORY_DIR`) until packaging puts them
  in the bundle (young-tubist release).
- The factory files were generated by a script, not saved by the app, so their formatting
  differs from what TubaRig writes (content round-trips; the test compares models, not text).
- Graph Action "preset" still loads `presets/<name>.tubarig.json` (rigs only), not performances.
- Loading a rig or bindings file alone clears the performance name; notes are only edited in
  the file for now (UX pass).
- Test gotcha: `setBindings` queues a background recompile; tests that then `setRigNow` and
  read params per block must let it land first (50 ms), or it can publish mid-trace
  (`Bindings.Deterministic` flaked under RTSan; fixed in the helper).

## 6a. UX pass: canvas interaction — 2026-12-03

The first UX pass after the mini-rig, from the human's notes after playing it (two sub-steps:
6a interaction, 6b look). Both editors share the canvas, so each change covers Rig and Bindings.

**Built.**
- **Two-finger scroll follows the fingers** (both axes reversed in `Canvas::mouseWheel`).
- **Scroll limits:** the boxes' bounding box plus a 60 px (screen) margin. Content that fits
  can move until it touches a view edge; larger content until its far edge meets the view's.
  The limit is recomputed from the boxes each time, so moving a box outward extends it. A view
  already outside (after deleting boxes or zooming) can come back but not go further out, so
  nothing jumps. Applies to scrolling and space/middle-drag panning; cmd+scroll zoom doesn't clamp.
- **Insert on cord by outline:** a dragged unconnected box, or a palette drag preview,
  highlights the cord its outline touches (nearest the centre if several); mouse-up inserts.
  The palette preview is now the size of the real box (label `type variant` in the Rig view), and
  the drop uses the highlighted cord (`Canvas::getDropCord()`), so what's lit is what happens.
  Only editors that insert on cords (`onDroppedOnCord` set: the Rig view) highlight; the
  Bindings view used to light wires it then didn't insert into.
- **Green/red target port while dragging a cord:** `Canvas::canConnect` asks the editor;
  `edits::canWire` / `bedits::canWire` are the check-only halves of `connect()` (which now
  call them), so the colour always matches what mouse-up does (Rig: duplicate, loop, ports;
  Bindings: port types with §A3 coercions, loop; a wire into a used input replaces it: green).

**Gates.** `just test` (+ canWire agrees with connect in both editors' refusal tests),
`just rtsan` clean, `just swap-test` PASS (swap and edit at 32/64/128), `just canvas-fps`
60.0 fps, paint 1.0 ms mean.

**Try.** `just run`. Two-finger scroll: the page moves with your fingers and stops a little
past the furthest box. Drag a box near the edge, then scroll further out. Drag `Delay` from
the palette so its outline just grazes a cord: the cord lights blue; let go to insert. Drag a
cord from Reverb's outlet to Input (red: it would loop) and to Output (green).

**Gotchas for next session.**
- YUP drops SDL's natural-scrolling flag (YUP_UPSTREAM), so the scroll direction is
  hard-coded for natural scrolling on.
- Dragging a box doesn't auto-scroll at the view's edge; drop it, scroll, drag again.

## 6b. UX pass: look — 2026-12-03

**Built.**
- **Theme: light / dark** (toolbar, right). `app/ui/Theme` holds one colour set; every file's
  colour constants are now references into it (`const yup::Color& ink = theme::colors.ink`),
  so a switch recolours the whole app on the next repaint. It also sets YUP's
  `ThemePalette` (light or dark, built from page/ink/blue), so the toolbar buttons, menus
  and the Audio settings window follow; in light mode the buttons are now light, not YUP's
  default dark. Saved in `Application Support/TubaRig/appearance.txt` (`light`/`dark`),
  applied at startup before any window paints. Meter zone colours are the same in both.
  PLAN §5 notes dark mode as the human's choice.
- **Gamepad view laid out like the controller:** LT/RT as horizontal bars with LB/RB
  between, two large sticks, a D-pad cross (diagonals light two arms; no overlap) beside a
  Y/X/B/A diamond, then View/Xbox/Menu/Share and LS/RS/P3/P4/P1/P2 in two even rows (labels
  no longer squashed). Sticks show the raw position only (red while clicked); deadzones
  are Deadzone binding blocks.
- **Toolbar deadzone slider removed** (and `GamepadView::setDeadzone`).

**Gates.** `just test`, `just rtsan` clean, `just canvas-fps` 60.0 fps (paint 1.2 ms mean).
Not yet looked at by the human: both themes and the new gamepad layout (no screenshots taken
this session).

**Try.** `just run`, click **Theme: light** → dark and back; quit and relaunch (the choice
stays). Open Audio... in each theme. With the Elite 2 connected, press the D-pad diagonals,
the face buttons and the paddles; each lights its own shape.

**Gotchas for next session.**
- New colours go in `theme::Colors` (both sets), never as literals in a file.
- YUP derives widget colours from the palette (WCAG contrast rules), so buttons may not match
  the canvas exactly; override roles with `ThemePalette::setColor` if needed.
- The canvas colours update on repaint only; anything cached in a texture would need a
  repaint hook (nothing is today).

## 6c. UX pass: drops and shift-drag — 2026-12-03

From the human's notes after trying 6a/6b.

**Built.**
- **Insert on wire in the Bindings view** (box drag and palette drop): `bedits::insertOnCord`
  checks the types at both ends (§A3 coercions): the wire's source → the block's inlet 0, its
  outlet 0 → the wire's target. Palette drops are now centred on the drop point, like the preview.
- **Red cord when a drop can't insert** (both views): the cord a dragged box or palette
  preview touches lights blue if mouse-up inserts there, red if not (already wired, no
  inlet/outlet, or wrong types). `canInsertOnCord` / `canInsertTypeOnCord` in `edits::` and
  `bedits::` are the check-only halves; a box's own cords never count as touched.
- **Shift-drag out of a cord** (as in Max), both views: shift-press a box and drag; once it
  moves past the drag threshold, if all its cords are on inlet 0 / outlet 0 it comes out
  (`extractBlock`, one undo step) and what fed it is wired straight to what it fed (Rig:
  skipping duplicates; Bindings: where the types connect). The box keeps following the mouse
  (the canvas keeps dragged boxes in place across `setContent`), so it can be dropped
  straight into another cord. Otherwise shift behaves as before (a shift-click without a
  drag toggles the box in the selection, now on mouse-up).

**Gates.** `just test` (+ `RigEdits.ShiftDragExtractAndDropChecks`,
`BindingEdits.InsertOnWireAndExtract`), `just rtsan` clean, `just swap-test` PASS (swap and
edit at 32/64/128), `just canvas-fps` PASS. Checked in the app: Bindings palette drop of
Smooth onto AnalogTrigger → Smooth lights blue and inserts; Stick (no inlet) lights red and
drops unconnected. Shift-drag couldn't be driven from automation (it doesn't carry modifiers
on a held mouse-down); the human checks it.

**Try.** Bindings view: drag `Smooth` onto a Value wire (blue, inserts), `Stick` onto it (red).
Shift-drag the Smooth box out of AnalogTrigger → Smooth → Scale: AnalogTrigger rejoins Scale.
Rig view: shift-drag Delay out of the chain (echoes fade out, the chain closes), drop it
onto another cord.

**Gotchas for next session.**
- Extract isn't in `just swap-test`'s edit script. Adding two steps moved the script's wrap
  (Gain → Output, then the full chain as a rig load) onto a near-silent moment of the F-major
  fixture at 32-sample blocks: a −78.5 dBFS second-difference blip (1.5 dB above the
  −80 dBFS floor) reads +7 dB against the quiet baseline and fails. It happens with no-op steps
  too, so it isn't extract. Unity-sum fades for inserts did not change it. Worth a look in an
  engine session (new chain's fresh delay/reverb/tape starting under near-silence?).
- Extract's audio path is the same cord fades as a delete closing a gap (already in the edit script).

## YUP bump to 825dbebe — 2026-12-04

An upgrade task of its own (AGENTS rule 10), on branch `yup-bump`. YUP 660b93a → `825dbebe`
(15 commits, including the module refactor).

**Changed.**
- **Patch 0001 deleted:** YUP now has `YUP_ENABLE_SDL_JOYSTICK` itself (TubaRig sets it ON).
  `patches/yup/` is empty (kept with `.gitkeep`); the configure-time patch loop stays.
- **`Component::SafePointer`** replaces the `WeakReference<Component>` capture in the
  Load/Save dialog callbacks (`app/Main.cpp`).
- **Canvas scroll direction fixed** (found by the human, compared against Max): the axes
  need opposite signs (SDL negates macOS's horizontal delta but not the vertical one); now
  `offset += (-x, +y)`. The human tests through Synergy (MacBook trackpad driving the mini),
  which may have confused earlier checks; compare against Max when in doubt. `MouseWheelData::isReversed()` is *not* used: SDL's deltas already include the
  natural-scrolling inversion, so fixed signs respect the system setting and the flag would
  invert twice. (The Inspector's list scroll is unchanged.)
- **Module split:** the app adds `yup_gui_widgets`, `yup_gui_theme`, `yup_gui_dialogs`; app
  headers include `<yup_gui_widgets/yup_gui_widgets.h>` (Main.cpp also `yup_gui_dialogs`).
  The new theme loads its monospace font from the system unless told otherwise, so the app sets
  `YUP_EMBED_DEFAULT_THEME_TEXT_MONOSPACE_FONT=1` (the canvas is laid out for JetBrains Mono).
  Engine, CLI and tests needed nothing.
- **Gamepad poll thread kept:** the YUP dev declined faster pumping on the message thread and
  documented our approach (auto-update off, `SDL_UpdateGamepads` on the thread that started
  the subsystem) as the recommended one. Comment updated.
- YUP_UPSTREAM.md: three entries `fixed upstream`, the 60 Hz pump `wontfix for now`, plus a
  note on the module split.

**Gates.** `just build` clean (no warnings in our sources), `just test` pass, `just rtsan`
clean, `just swap-test` PASS (swap and edit at 32/64/128), `just canvas-fps` 60.0 fps, paint
1.04 ms mean. Not run: `just gamepad-rate` (needs the Elite 2 plugged in). Not yet looked at
by the human: fonts and button colours in both themes after the theme module moved.

**Try.** `just run`: the canvas labels should still be JetBrains Mono and boxes fit their
labels; toolbar buttons and the Audio settings window look as before in light and dark.
Two-finger scroll on the canvas follows the fingers in both directions; with natural scrolling
off (System Settings → Trackpad) it should scroll the conventional way (not yet checked). Load/Save dialogs work as before.

**Gotchas for next session.**
- After a YUP module change, the first Xcode build fails on stale settings; `just configure`
  then build again.
- Wheel deltas: never multiply by `isReversed()` to "respect" natural scrolling; the values
  already do.
- A new stock widget or dialog may live in a split module: check `third_party/yup/modules/`
  before assuming it's in `yup_gui`.

## 7a. Library scaffolding — 2026-12-04

First sub-step of the effect library (PLAN_EFFECTS.md).

**Built.**
- `BlockRegistry::Entry` gains `category` (one of `blockCategories`: Utility, Modulators,
  Dynamics, EQ & filters, Pitch & synth, Modulation, Drive, Time & space, Sound design) and
  `experimental`; `CatalogEntry` carries both. Convention: a type's variants are listed
  together, the default first, experimental ones last.
- **Palette sections** (`app/canvas/Palette`): items grouped in sections with a `- name` /
  `+ name` header that collapses on click; empty sections hidden; the wheel scrolls a long
  list. The Rig palette has one section per category (one row per type) and an
  **Experimental** section (collapsed; one row per experimental variant, which drops as that
  variant). The right-click Add menu has one submenu per section. Bindings keep one
  unnamed section.
- **Block conformance test** (`tests/ConformanceTests.cpp`), parameterized over every
  registered block with audio in and out (`Blocks/Conformance.*/<Type>_<Variant>`): survives
  44.1/48/96 × blocks 1, 7, 64, 333, 2048 (and stereo in); every block param at min then
  max; mix 0 and bypass equal the latency-aligned dry (mono and stereo in); the wet path's
  cross-correlation peak sits at the reported latency ±1 (48 and 96 kHz; ring-out blocks
  exempt); ring-out tails fall below −80 dBFS within 1.5× `tailEstimateSeconds()`. Plus
  `Catalog.CategoriesAndVariantOrder`. New blocks are covered by registering them.
- `engine/dsp/PORTING.md`: codebox~ → C++ notes for the ports.
- **Found by the conformance test: Tape under-reported its latency** (5 samples; the wet
  path is at 7: Dubly, TapeHack2's box averages and the default flutter's mean offset).
  `OverdriveBlock::coreLatency()`; Tape adds `round(0.04 ms × rate)`.
- **Found by the edit test: a ghost's tail jumped into a new block that took the id of the
  block it had followed into a ghost** (delete Delay, then Reverb: the Delay ghost feeds the
  Reverb ghost; loading a rig with a new `reverb` moved the tail to it in one sample, a
  step in both reverbs' inputs). `Ghost::OutLink::followed` keeps such links with the ghost.
  This was the real cause of the "+3 dB at 128" wrap in 4a's gotchas and the near-silence
  wrap failure in 6c (not correlated equal-power fades: unity-sum cord fades changed nothing
  and were not kept). The edit script now includes 6c's shift-drag extract and re-insert.

**Gates.** `just test` (+ 36 conformance tests over Gain, EQ, both Overdrives, Delay, both
Reverbs, + the catalog test), `just rtsan` clean, `just swap-test` PASS (swap and edit at
32/64/128; edit worst +0.66 / +1.67 dB, was +3.00 at 128), `just canvas-fps` 60.0 fps.
Seen in the app: the sections render (Utility, EQ & filters, Drive, Time & space).
Not checked: header collapse/expand and wheel scrolling (automation clicks don't reach the
window while it's in the background); the human checks.

**Try.** `just run`: the palette shows `- Utility`, `- EQ & filters`, `- Drive`,
`- Time & space`; click a header to collapse it (`+`), again to expand. Right-click the
canvas: Add → a section → a block. Overdrive Tape sounds the same (2 samples later, now
compensated on parallel paths).

**Gotchas for next session.**
- Section names must fit 120 px at 12 px monospace (~14 characters); "I/O & utility" didn't.
- The Experimental section is empty until a port is rated below 3; it stays hidden until then.
- The latency check uses default params with mix 100: a block whose latency changes with a
  param must report it from `prepare()` (latency is read at compile time), so keep such
  delays inside the effect (exempt them as ring-out) or report a fixed value.
- 7b next: `tuba_freq_tracker_v3` is rated 5, every `ai_tuba_env` follower 4 (2026-12-04).

## 7b. Tuba analysis — 2026-12-04

**Built.**
- `engine/analysis/TubaPitchTracker.h`: port of `tuba_freq_tracker_v3` (pitch_lab
  `proto.cpp`), lag-adaptive sliding NSDF. **Port check: 0.0 cents** against the prototype
  over both fixtures, sample by sample (proto built from the share, run at 48 kHz).
- `engine/analysis/TubaAnalyzer`: tracker + envelope (full-wave peak follower 5/250 ms,
  `peak_ar_follower`'s defaults) + `isPlaying` (tracker level above −48 dBFS; off after
  100 ms 6 dB below) + `onset` (fast peak follower 9 dB above its 80 ms dB average and 15 dB
  above the gate).
- `AnalysisContext` (`engine/core/Analysis.h`: pitchHz, confidence, envelope, isPlaying,
  onset offset) reaches every block as `ControlPorts::analysis` (never null; `noAnalysis`
  outside the engine). The Engine analyses the raw device channel of the first Input block
  (`RenderPlan::analysisInput`), per chunk, before the rig; `getAnalysis()` /
  `getOnsetCount()` for the UI. Power off = no analysis.
- **Pitch Tracker** block (Pitch & synth; no ports, no params): its box shows note ± cents,
  Hz, confidence, envelope dB (grey when not playing) and a square that flashes on each onset.
  Fixture rig `pitch_tracker.tubarig.json` (rendered by `just rtsan`).
- `tubarig-render` prints the onsets with the pitch 200 ms later.
- Truth for the fixtures from pitch_lab in `tests/fixtures/pitch/` (fmaj = `asc_desc_01`
  whole; chromatic = `descending01` from 46.0 s).

**Gates.** `just test` (+4 Analysis tests): fixtures (34 notes) to the note in **27 ms
median, p90 79 ms, in-note 95.3 %, 0 octave errors, 0 failed** (lab: 40 ms / 88 / 96.4 % /
0 on 149 notes at 44.1 kHz); harmonic tones 29–349 Hz within ±5 cents at 44.1/48/96 kHz;
every separated attack gets one onset within 30 ms of the lab's onset (measured ≤ 20 ms),
no onsets outside notes; playing ≥ 98 % of every stable part; the engine analyses the Input
block's channel (channel 1 here) and blocks see it. `just rtsan` clean (analysis runs inside
`Engine::process`), `just swap-test` PASS, `just canvas-fps` PASS. CPU: 15.5 s rendered in
0.12 s with the analysis (< 1 % of a core). Not checked: the Pitch Tracker box in the app.

**Try.** `just run`, Load rig → `tests/fixtures/rigs/pitch_tracker.tubarig.json`, play: under
the Pitch Tracker box the note and Hz follow you (`F1 +3c 43.8 Hz`), the text is black while
playing and grey after, the square flashes on each tongued attack (not on slurs).
`./build-rtsan/tubarig-render --rig tests/fixtures/rigs/pitch_tracker.tubarig.json --in
tests/fixtures/tuba_low_chromatic.wav --out /tmp/x.wav` lists 5 onsets at 46.6/43.2/41.2/
39.0/36.9 Hz.

**Gotchas for next session.**
- Onsets are energy attacks: a re-tongued note inside a phrase whose level dips < 9 dB, or
  any slur, gives none. A pitch-change onset could join later if LFO retrigger needs it.
- A valve/tongue click ~100 ms before the tone (around −46 dBFS) is why onsets need 15 dB
  over the gate; very soft playing (below −33 dBFS peaks) gives no onsets.
- The analysis is per block (block-rate context, onset as a sample offset); an effect that
  wants audio-rate pitch must glide it itself.
- Tracker settings are the codebox defaults (min 27 Hz, max 420 Hz, gate −48 dB); no UI.
- Analysis state survives recompiles (it's the Engine's), restarts only on `prepare()`.

## 7c. Modulation cords and Modulators — 2026-12-04

**Built.**
- **`PortKind::mod`** (`engine/core/EffectNode.h`, `PortSpec::modulation ("name")`): mono,
  unipolar 0..1, audio-rate. Audio ports come first, so port 0 stays the audio path. The
  compiler refuses audio↔mod cords ("connects audio and modulation ports"), also for ghost
  links. Fan-in sums, unconnected inlets read 0, compensation and swap fades work as for audio
  cords (same code path). A block whose output 0 is mod has no dry: bypassed it fades to 0, and
  its output is clamped to 0..1 after trims.
- `edits::` checks kinds: `canWire`/`connect`, insert on cord (inlet 0 and outlet 0 must match
  the cord's kind), and the gaps that delete and shift-drag extract close (only where kinds
  match). `CatalogEntry::inputKinds/outputKinds`.
- **Rig canvas:** mod ports and mod cords are drawn in the theme's `mod` colour (orange), mod
  cords thin (1 px). (Hollow tabs were tried first: at 3 px tall they vanished into the box border.) A wire dropped on a box
  goes to the first port it may connect to (an LFO wire onto Gain finds its mod inlet).
- **Modulators** palette section (`engine/blocks/Modulators/`):
  - **LFO Classic** (no inputs, mod out): rate 0.05–40 Hz; Sine, Tri, Saw Down, Saw Up,
    Square, S&H; skew warps the phase (pulse width, lopsided sine/tri); depth, floor
    (`offset`), phase; retrigger Off / Onset / Play start (7b analysis); env_scale (depth
    follows the tuba envelope over −60..0 dBFS). Output smoothed ~1.5 ms (square, S&H and
    retriggers never click).
  - **Env Follower Follower**: source Tuba (7b envelope, glided across each block) or
    Sidechain (audio `side` inlet, full-wave); attack, release, gain, curve (linear → dB over
    60 dB), invert. Mod out.
- **Gain gets a `mod` inlet** and `mod_db` (−60..+24 dB, role `mod_depth`): gain in dB +
  mod_db × mod. A VCA, so modulators can be heard before 7g's filter (LFO → tremolo, Env
  Follower → ducking/swell).
- `ParamSpec::choices` ("Sine|Tri|..."), shown by the inspector for integer params
  (`choiceName`).
- Conformance test generalised: a buffer per port, modulators included (no audio in), mod
  outlets in 0..1 and ≤ 0.05/sample at defaults, mod inlets at 0 and 1 at the param extremes,
  **mod inlet sweep click-free** (second difference within +6 dB of mod held at 0 or 1, mod
  depth at max and min), bypassed modulators output exact 0; mix/latency only for an audio
  port-0 path. Test names are sanitised (spaces).
- Fixture rig `modulators.tubarig.json` (LFO 5 Hz onset-retriggered → tremolo Gain −12 dB,
  Env Follower → ducking Gain −6 dB), rendered by `just rtsan`.

**Gates.** `just test` (+6: LFO shapes/skew, rate at 44.1/48/96 ±0.2 %, depth/floor, S&H;
retrigger on onset and play start, env_scale; follower levels/curve/invert/gain/attack,
sidechain; engine routing, unconnected = 0, fan-in sum, delete fades with no step; kinds never
mix in compiler and edits, delete closes only the audio gap; + conformance for LFO, Env
Follower and Gain's mod inlet), `just rtsan` clean (modulators rig rendered), `just swap-test`
PASS (swap and edit at 32/64/128, worst +1.79 dB), `just canvas-fps` 60.0 fps (paint 0.97 ms).
Not checked in the app: the orange ports and cords, the wire-onto-box port choice, the Shape
names in the inspector, and how the modulators sound (the human plays them).

**Try.** `just run`, Load rig → `tests/fixtures/rigs/modulators.tubarig.json`, play: a 5 Hz
tremolo that restarts on each tongued note, and loud notes ducked a little. Click the LFO:
change Shape (Square = chop, S&H = random steps), Skew, Rate. Or build it: drag `LFO` from
**Modulators**, drag its orange outlet onto a Gain box (lands on the orange mod inlet, thin orange cord),
set the Gain's **Mod depth** to −24 dB. An LFO wire onto an audio inlet shows red.

**Gotchas for next session.**
- A new mod destination: put mod inlets after the audio ones, give it a bipolar
  `mod_depth`-role param (the conformance sweep sets those to max and min), clamp what it reads
  (fan-in can sum above 1).
- Env Follower on Tuba can't be faster than the analysis envelope (5 ms / 250 ms); use the
  sidechain for snappier release.
- The modulators' trims and meters: trim_in does nothing on a mod-out block (no dry/audio
  input path); trim_out scales the mod before the 0..1 clamp.
- Mod edits aren't in `just swap-test`'s edit script; `Modulation.CordsRouteSumAndFade`
  covers the fade on delete.

## 7g. Filter, DJ Filter, Wobble Bass — 2026-12-04

Moved ahead of 7d–7f (PLAN_EFFECTS §6 allows it; 7d–7e wait on ratings). The ported Filter
variants split off as **7g2** (Dual-SVF ladder, OTA, Sallen-Key).

**Built.**
- `engine/dsp/Svf.h`: TPT (zero-delay-feedback) SVF after Zavalishin, the structure of yup's
  `VAStateVariableFilter`, split into shared coefficients and per-channel state so an
  audio-rate cutoff costs one `tan()` per sample for both channels.
- **Filter SVF** (EQ & filters; in + `cutoff` mod inlet): LP/BP/HP/Notch, 12 or 24 dB/oct
  (24 = a 4-pole Butterworth at resonance 0); cutoff 20 Hz–20 kHz; resonance 0–100 % (Q 0.71 →
  ~24, never self-oscillates); `drive_db` 0–36 (tanh with ADAA before the filter, divided back
  by its gain: quiet notes keep their level, loud ones squash; fades in over the first 6 dB so
  0 dB is exactly clean); `env_amount` and `mod_depth` in octaves (±6; mod_depth defaults to
  +3, so a patched LFO wobbles at once); mix. Mode and slope crossfade over 20 ms.
- **DJ Filter Sweep** (in + `sweep` mod inlet): one bipolar `sweep`: left a highpass rising
  10 Hz → 5.1 kHz, right a lowpass falling 20 kHz → 78 Hz (exponential), the middle 5 % exactly
  dry with a raised-cosine fade into the filter; resonance; `mod_depth` (±100 %, adds to sweep).
- **Wobble Bass** factory performance (`presets/factory/`): LFO (2.5 Hz sine, onset
  retrigger, env_scale 40 %) → Filter (24 dB LP 160 Hz, res 55 %, drive 9 dB, 3 oct). Left
  stick up: wobble rate 1.5–8 Hz; RT: depth 2–5 octaves; tap A: filter on/off.
- Conformance: the latency check puts `cutoff`-role params at max (a filter's group delay
  isn't latency). `NodeRunner` can feed a mod inlet and an analysis context.
- Fixture rig `filters.tubarig.json` (Wobble Bass rig + DJ Filter swept by an Env Follower),
  rendered by `just rtsan`.

**Gates.** `just test` (+4: Filter vs the bilinear-mapped analog prototype within 0.1 dB, every
mode, 12/24 dB, resonance 0/70 %, 44.1/48/96 kHz; mod and envelope move the cutoff by exact
octaves, mod clamped at 1; drive clean at 0 dB, harmonics and squash at 24 dB, unity at
−66 dBFS; DJ dead zone bit-exact dry, edges filter, mid-sweep −3 dB at 1250 Hz, mod adds to
sweep; + conformance for both, + Wobble Bass in the factory preset gate), `just rtsan` clean
(filters rig rendered), `just swap-test` PASS (swap and edit at 32/64/128), `just canvas-fps`
60.0 fps (paint 0.95 ms). Not heard yet: the human plays Wobble Bass, the Filter and DJ Filter.

**Try.** `just run`, **View: perform**, **Load perf...** → `Wobble Bass`. Play tongued notes:
each restarts the wobble; push the left stick up for faster wobble, squeeze RT for deeper.
In the Rig view, drop a **DJ Filter** on a cord and drag its Sweep left (thins out) and right
(darkens); patch an Env Follower into its orange inlet for an auto-sweep that follows you.

**Gotchas for next session.**
- Filter variants of 7g2 share SVF's role tags (`cutoff`, `resonance`, `drive`, `env_amount`,
  `mod_depth`, `mix`); their mod inlet is input 1 like SVF's.
- The 24 dB slope's second stage is fed the first stage's output in each mode (weights
  applied in between), so BP24 and Notch24 are two cascaded stages, not Butterworth designs.
- Envelope → cutoff uses the analysis envelope in dB over −60..0 dBFS (same mapping as LFO
  env_scale), so typical playing (−30..−10 dBFS) moves 50–83 % of env_amount.

## 7g2. Filter ports — 2026-12-04

**Built.** Three Filter variants ported from `sousa_fx_generator/generated_fx/ai_resonant_filters/`
(the human's own; `engine/blocks/Filter/PortedFilters`), on Filter SVF's role-tagged params
(cutoff, resonance, drive, env_amount, mod_depth, mix) and its `cutoff` mod inlet, plus the
sources' `width` (a copy tuned up to +1 octave on the mono sum, added as side: stereo out, mono
sum = the plain filter). The saturating loops run **2x oversampled** (yup polyphase IIR
halfband, latency 4 samples at 48 kHz, reported; the dry inside `mix` is delayed to match).
The sources' in3 (cutoff) / in4 (resonance) became params; `freq_offset_st` is the cutoff.
- **Dual-SVF** (`lp_cat_dual_svf_ladder` [5]): Octave CAT 24 dB, two TPT SVF sections in one
  saturated feedback loop; extra `damping` (0.2–1.2, 1.064 = CAT). Drive 0–24 dB, default 6.
- **OTA** (`lp_pole_mixing_ota` [5]): 4 one-poles + feedback, pole mixing; extra `shape`
  0–100 % = LP4 → LP2 → BP2 → HP2. Default drive 3 dB.
- **Sallen-Key** (`lp_korg35_sallen_key` [4]): Korg35 / MS-20 12 dB, diode-limited resonance
  (self-oscillates above ~98 %, bounded). Default drive 9 dB.
- Conformance: the mod sweep's reference is now the mod held at 0, 0.1 … 1 (a resonant filter
  is loudest with its cutoff on the test sine mid-sweep); the latency check sets `resonance`
  to 0 and lets filters lag by up to one extra sample per 48 kHz (a 4-pole lowpass at 20 kHz
  still has ~2 samples of group delay at 96 kHz; never early).
- Fixture `filters.tubarig.json` gains Dual-SVF → OTA (LFO on its inlet) → Sallen-Key.

**Gates.** `just test` (+5: each variant matches its linearised analog loop, bilinear at 2x,
within 0.2 dB at −66 dBFS (Dual-SVF: res 0/60 %, damping 0.5/1.064; OTA: all four shapes, res
0/60 %; Sallen-Key: res 0/70 %); Sallen-Key at full resonance and drive stays bounded; width
cancels exactly in mono for all three; SVF → Dual-SVF under a kept Delay (mono → stereo) has no
step; + conformance for all three), `just rtsan` clean (all three rendered through the engine;
the 7-block filters rig renders 14 s in 0.34 s), `just swap-test` PASS (swap and edit at
32/64/128), `just canvas-fps` 60.0 fps (paint 0.92 ms; one of four runs exited 1 without its
report line, the three after passed; not reproduced). No RNBO-harness comparison (optional).
Not heard yet: the human rates each port (default palette vs Experimental).

**Try.** `just run`, select the Wobble Bass rig's Filter and switch its variant (click `SVF`):
Dual-SVF (rounder, vocal at low damping), OTA (sweep Shape from LP4 to HP2), Sallen-Key (turn
Resonance past 80 % with Drive up: the MS-20 scream). Width spreads them in stereo.

**Gotchas for next session.**
- The ported variants output stereo; SVF follows its input. A variant swap changes the
  downstream width (handled: kept blocks widen without a step, tested).
- Ported drive is 0–24 dB, SVF's 0–36; a role copy from SVF clamps.
- Controls are computed per base-rate sample and held for both oversampled samples.

**UX notes from the human for the UX pass (2026-12-04).**
1. Palette ("blocks") text wraps over the UI ("Pitch & synth", "Pitch Tracker"): make the
   palette wide enough that nothing wraps.
2. Modulator block meters: little or no smoothing (show exactly what the modulator does), and
   no red clip latch (they're modulators). Audio block meters keep both.
3. A parameter a binding Target drives should be highlighted/outlined in the Rig view's
   inspector, and visibly move while the Target controls it.

## 7d. Compressor — 2026-12-04

The dynamics sources are now rated (`comp_ssl_g384_bus_vca` [5], `comp_fairchild_6386_varimu`
[5], JClones `CA2A` [5]); the human also asked for a **Clean** compressor and limiter modelled
on Ableton Live 12's (the limiter comes with 7e).

**Built.**
- `engine/blocks/Dynamics/Dynamics.h`: `DynamicsBlock` base (audio in/out + a `gr` mod outlet,
  0..1 over 0..24 dB of reduction; `takeGainReductionDb()` for the UI), Giannoulis soft-knee
  compress / upward-expand gain computers. Every variant is stereo-linked (one gain).
- **GR meter:** a third, mod-coloured bar beside dynamics boxes, growing down from the top
  over 0..24 dB (`MeterBank::Meter::grDb`).
- `EffectNode`: a block's latency may follow a parameter (`maxLatencySamples()` sizes the
  bypass dry ring, the read follows `latencySamples()`; the compiler re-reads it each compile).
- **Compressor Clean** (default variant; scratch, Ableton's controls): threshold, ratio
  1..100 (100 = ∞), attack 0.01 ms–1 s, release 1 ms–3 s, Auto release (a 50 ms path and a
  slow one that charges over ~1 s and releases over 1.5 s at 70 %), knee 0–18 dB, makeup ±24
  dB + Auto makeup (half the static reduction at 0 dBFS), mix, sidechain high-pass (12 dB/oct,
  10 Hz = off), lookahead 0/1/10 ms (latency follows; a change crossfades the audio taps),
  Detect Peak / RMS (10 ms) / Expand (upward above the threshold, ≤ +12 dB, as Ableton's
  manual describes 1:2), Envelope Lin / Log (Log: release / (1 + GR / 6 dB)). The reduction is
  peak-held with the release then smoothed with the attack, so low notes' quiet half-cycles
  don't drain it. Not built: Ableton's external sidechain (a Ducker comes with sidechain inputs).
- **Compressor VCA** (`comp_ssl_g384_bus_vca`): SSL G384 bus comp — 1st-order sidechain HPF,
  ratio-dependent knee, two-pole AUTO release blend, automatic makeup, THAT 202 harmonics
  (odd; both of the source's terms are odd functions) 2x oversampled. Its input/output gains
  are the trims.
- **Compressor Vari-mu** (`comp_fairchild_6386_varimu`, the human's): Fairchild 670 feedback
  limiter — class-B sidechain (AC threshold, DC threshold = knee), three-capacitor time
  constants 1–6, push-pull 6386 harmonics; whole core 2x oversampled; **stereo-linked** (one
  sidechain from the larger output), so the source's L/R ↔ Lateral/Vertical crossfade is
  dropped (same for a mono tuba).
- **Compressor Opto** (JClones `CA2A`, MIT): LA-2A — sidechain shelves + R37 peak, RMS+peak
  detector, log soft-knee law, four-stage opto envelope (Classic/Fast cell), 43 Hz +30 dB
  shelf on the compressed sidechain, asymmetric tube saturation; core 2x oversampled; Peak
  Reduction and Gain keep the hardware tapers (Gain 0 % is silence, as in the source's
  formula; its paraminfo says unity, which is wrong); mix added.
- Fixture `dynamics.tubarig.json` (Clean → VCA → Vari-mu → Opto, Clean's `gr` ducking a Gain).

**Gates.** `just test` (+6: Clean static curve within 0.15 dB — ratios, ∞, soft knee, Expand,
RMS, Auto makeup; attack reaches 63 % in one attack time, lookahead 10 ms = 480 samples and
catches the step, Log releases faster than Lin, auto release drops a spike and holds sustained
compression; VCA static curve + makeup within 0.25 dB at 2/4/10:1, auto release holds after
sustain, harmonics; sidechain HPF spares a 35 Hz note in Clean and VCA; Vari-mu limits (12 dB
in → < 6 dB out), DC/AC thresholds and time constants bite; Opto peak reduction / mode / cell
/ gain taper; + conformance for all four), `just rtsan` clean (dynamics rig rendered, 14 s in
0.51 s), `just swap-test` PASS (32/64/128), `just canvas-fps` 60.0 fps (paint 0.91 ms).
Not heard yet: the human rates each variant. Not seen yet: the GR bar in the app.

**Try.** `just run`, drop a **Compressor** (Dynamics) after Input. Clean: threshold −30,
ratio 4, attack 10, release 100; play loud and soft: the orange bar beside the box shows the
reduction; turn on Auto makeup. Switch the variant: VCA (glue, auto release), Vari-mu (thick,
slow), Opto (smooth levelling; raise Peak Reduction). Patch its orange `gr` outlet into a Gain's
mod inlet with Mod depth −12 dB for a ducking effect.

**Gotchas for next session.**
- Clean's lookahead latency is re-read at each compile: an inspector change recompiles on
  mouse-up; a binding moving `lookahead` would misalign parallel paths until the next compile.
- Role tags are shared only where units match (threshold/ratio/attack/release/sc_hpf between
  Clean and VCA, mix, harmonics); Vari-mu's and Opto's controls don't map.
- The Opto's 43 Hz +30 dB sidechain shelf makes it very sensitive to tuba lows (by design).
- 7e next: Limiter (Clean + Brickwall/Modern/Clipper), Gate, Transient Shaper.

## 7e. Limiter, Noise Gate, Transient Shaper — 2026-12-04

**Built** (`engine/blocks/Dynamics/LimiterBlocks`).
- **Limiter Clean** is the default variant. Written for TubaRig on the controls of Ableton Live 12's Limiter.
  - Gain and Ceiling (default −0.3 dB).
  - Maximize: Threshold raises the input into a limit at 0 dBFS, and Gain becomes the output gain.
  - Lookahead 1.5 / 3 / 6 ms (default 3). The reported latency is the lookahead + 5 samples (the true-peak detector's centre). A change crossfades the audio taps, as in Clean Compressor.
  - Release 1 ms–3 s, or Auto (default on): a 30 ms path, plus a slow one that charges over ~300 ms and releases over 1.5 s.
  - Link 0–100 %, default 100 % (the stereo-linked rule). Routing L/R or M/S.
  - Ceiling mode:
    - Standard (exact sample peak);
    - Soft Clip: limits 3 dB above the ceiling, then a tanh clip with ADAA, unity below −6 dB;
    - True Peak: 4× interpolated detection.
  - How it works: the needed reduction is held over the lookahead, released, then averaged over the lookahead, so the ceiling holds exactly. A final safety clip catches anything left.
  - Ableton's manual gives no ranges, defaults or algorithm, so all of these are my choices.
- **Limiter Brickwall** (JClones Classic Master Limiter, MIT): four passes with a 3 ms lookahead.
  - Stereo-linked: every pass detects max(|L|, |R|). The source runs two independent limiters.
  - Its Threshold became Gain (0–20 dB, default 5), the same law.
  - Its fixed −0.2 dB ceiling is a parameter.
- **Limiter Modern** (JClones FabModern Limiter, MIT): 0.18 ms lookahead, min-hold plus moving average (exact ceiling), and the two-stage slow gain. The fast gain is linked too. Input gain, and Threshold (= the ceiling).
- Brickwall and Modern run at the base rate, as the sources do. Their reduction is a control signal, and a downsampler would ring back over the ceiling.
- **Limiter Clipper** (Airwindows ADClip9, MIT; ported from the C++): Boost / Match / Clip Only, Noise and Ceiling.
  - Runs 2× oversampled (rule 4), with the source's `spacing` following that rate.
  - The source's "one 44.1 kHz sample" delay line copies its newest sample through every slot, so it delays by 1 sample at any rate. Kept, because Clip Only depends on it.
  - Per channel: a clipper shapes each waveform, so it isn't linked.
  - Airwindows seeds its noise randomly; here the seeds are fixed, so renders repeat.
- **Noise Gate Gate** (written for TubaRig): threshold, hysteresis, attack, hold, release, range, and the `isGating` mod outlet (0 open .. 1 shut).
  - Linked peak detection, held 25 ms so the quiet half-cycles of low notes don't chatter it.
  - Attack and release are straight lines in dB to the range. A one-pole release took ~9 time constants to reach −80 dB.
- **Transient Shaper LDR** (`comp_ldr_microdynamics_shaper` [4], the human's own): amount m (< 1 flattens attacks and lifts the sustain, 1 = bypass, > 1 adds punch), attack, release, macro window, max change, trim, mix.
  - Linked (the source's link fixed at 100 %).
  - 2× oversampled for its soft ceiling.
  - Its `gr` outlet carries the cuts only.
- Shared changes:
  - `DynamicsBlock` gained a GR follower (1 ms attack / 50 ms release) for limiters' `gr` outlets.
  - `OversampledCompressor` gained `coreLatency()` and blocks with no mix.
  - `NodeRunner` captures output port 1 (`modOut`).
  - The conformance latency search reaches the reported latency (lookahead limiters reach ~300 samples).
- Fixture `limiters.tubarig.json`: Gate → LDR → Clipper → Modern → Brickwall → Clean (True Peak, M/S, 6 ms), with the Gate's `isGating` ducking a Gain. Rendered by `just rtsan`.

**Gates.**
- `just test`: +6 tests, + conformance for all six blocks.
  - Ceilings hold on sharp +12 dB onsets: Clean at each lookahead, Brickwall, Modern exactly; Clipper within 0.35 dB.
  - Clean's latency is right for each lookahead. GR reaches the meter and the outlet.
  - Under the ceiling, Clean and Modern are an exact delay (≤ 1e-6).
  - Gain laws: Brickwall makeup, Modern input gain, Clean Maximize.
  - Fixed release fast vs slow. Auto release is fast after a burst and slow after sustained limiting.
  - True Peak holds a fs/4 sine whose samples sit 3 dB under its peak (Standard doesn't).
  - Soft Clip is unity at −10 dBFS and never over the ceiling.
  - Clipper modes: Boost, Match, Clip Only (silent under the clip point).
  - Gate: opens at unity, shuts the noise by > 60 dB before and after the note, isGating 0 / 1, hysteresis both ways, no chatter on a 30 Hz note with hold 0.
  - LDR: amount 1 = bypass; 0.35 flattens attack against sustain; 2.0 sharpens it.
- `just rtsan` clean (limiters rig rendered).
- `just swap-test` PASS (32/64/128).
- `just canvas-fps` 60.0 fps (paint 0.94 ms).
- Not heard yet: the human rates each variant.

**Try.** `just run`, then drop a **Limiter** (Dynamics) last before Output.
- Clean: raise Gain to +12 and play loud. The orange bar shows the reduction and nothing passes −0.3 dBFS.
- Turn on Maximize and lower Threshold for loudness. Try Soft Clip and True Peak.
- Switch the variant: Brickwall (the old freeware sound), Modern (very fast, transparent), Clipper (Boost +6 dB for grit; Clip Only to hear what it removes).
- **Noise Gate** after Input: play, stop, and listen to the room/valve noise disappear. Patch `isGating` into something for a "when I stop" modulation.
- **Transient Shaper**: Amount 2 for punchier tonguing, 0.3 for smooth legato sustain.

**Gotchas for next session.**
- Clean Limiter's latency follows its lookahead (recompiled on mouse-up, as with Clean Compressor). Right after a lookahead change, the windows restart and the safety clip may act for one lookahead.
- In M/S, the mid and side are each held to the ceiling. Wide stereo can reach the safety clip; a mono tuba never does.
- Clipper's ceiling can be exceeded ~0.3 dB by the 2× downsampler on hard clipping; put a Clean or Brickwall after it for a true ceiling.
- The Gate has no sidechain filter or lookahead (not asked). Its 25 ms detector hold adds ~25 ms to every close, on top of Hold.
- 7f next: Crossover, Mixer, Crossfade, then the gain-stage factory rig.

## 7f. Routing: Crossover, Mixer, Crossfade; Gain Stage — 2026-12-04

**Built** (`engine/blocks/Routing/RoutingBlocks`, Utility section; all written for TubaRig).
- **Crossover 2-band / 3-band** (one output per band, low first, each as wide as the input):
  - Frequency 20 Hz–5 kHz, default 80 Hz (SousaFX's split). 3-band: low/mid 80 Hz, mid/high 800 Hz.
  - Slope 12 / 24 / 48 dB: Linkwitz-Riley LR2 / LR4 / LR8, built from the TPT SVF (`Svf.h`).
  - The bands always sum to an allpass. LR2's high band is inverted. In 3-band, the low band goes through the upper split's allpass.
  - A slope change crossfades over 20 ms. Frequencies glide.
  - yup's `LinkwitzRileyFilter` wasn't used: its designer cascades `order / 2` biquads with poles for the full order, and it reallocates when the frequency changes.
- **Mixer**: four inputs, each with level (−60 dB = off, to +12) and pan, summed to stereo out.
  - A mono input pans equal-power with unity in the centre (+3 dB at the edge). A stereo input pans as a balance.
  - Unconnected inputs are silent.
- **Crossfade A/B**: between `a` and `b`, stereo out. **Fade mode** (added after the human's request): Equal power (default) or Linear, a 20 ms blend between the laws on a change.
  - The position is the manual setting, plus the tuba envelope (7b) × Envelope, plus the `mix` mod inlet × Mod depth (±100 %, default 100), clamped to 0–100 %.
- **Engine:**
  - A bypassed block's further audio outputs fade to silence, so a bypassed crossover passes the dry signal on its low output only. Before, its upper bands kept playing.
  - The conformance runner sums all audio outputs (a crossover's sum is an allpass, so the dry/latency checks apply).
  - `NodeRunner` captures every output port (`extra`, `modOut()`).
- **Gain Stage** factory performance (the SousaFX gain-stage chain):
  - Chain: Limiter Modern (−6 dB, takes the top off attacks) → Crossover 80 Hz.
    - Lows: Compressor Clean.
    - Highs: Simper overdrive → Compressor VCA.
    - Then Mixer → Compressor Clean (final) → Limiter Clean (−1 dBFS, 1.5 ms).
  - Total latency 94 samples (2 ms). Two Clean limiters at 3 ms would have been 235 samples, so the first is Modern and the last uses 1.5 ms.
  - Controls: left stick up: drive on the highs (6–30 dB). RT: highs level (−12 to +3 dB). Tap A: drive on/off.
- Fixture `routing.tubarig.json` (3-band 48 dB → low to the Mixer; mid/high through a Crossfade swept by an LFO and the envelope), rendered by `just rtsan`.

**Gates.**
- `just test`: +4 tests, + conformance for all four blocks, + Gain Stage in the factory preset gate.
  - Both crossovers, all three slopes: the bands sum flat within 0.02 dB from 30 Hz to 12 kHz, and each band is −6.02 dB at its crossover.
  - Two octaves up, the low band is down by the analog LR magnitudes (24.6 / 48.2 / 96.3 dB).
  - Bypass: low output = dry exactly, high output = 0.
  - Mixer levels, pan law and off.
  - Crossfade A, B, middle (equal power), mod inlet, envelope at 0 and −60 dBFS.
- `just rtsan` clean.
- `just swap-test` PASS (32/64/128).
- `just canvas-fps` 60.0 fps (paint 0.93 ms).
- Rendered offline: Gain Stage on the F-major fixture is +5.6 dB RMS with peaks held.
- Not heard yet: the human plays Gain Stage and the routing blocks.

**Try.** `just run`, **View: perform**, **Load perf...** → `Gain Stage`.
- Play low notes: they stay clean and even, while the highs growl.
- Push the left stick up for more growl on top; squeeze RT to bring the driven highs forward. Tap A: drive off.
- In the Rig view, select the Crossover and sweep its Frequency: the split moves.
- Build your own: Crossover → two different effects → Mixer. Or Crossfade between a dry path and an effect, with an LFO on its orange `mix` inlet.

**Gotchas for next session.**
- A crossover's bands must be summed by blocks with no extra latency (or the compiler's compensation), or the sum stops being flat. The Gain Stage's highs path (Overdrive 5 samples, VCA 4) is compensated on the Mixer's input.
- The variant swap 2-band ↔ 3-band drops cords on the `high` port of the 3-band (port 2).
- Mixer and Crossfade always output stereo, so everything after them is stereo.
- Next in PLAN_EFFECTS: 7h (Formant / Vowel, Comb). Also logged: the UX pass (7g2 notes) and the Ducker (sidechain inputs).

## 7h. Formant / Vowel, Comb — 2026-12-04

**Built** (`engine/blocks/Filter/Resonators`, EQ & filters). Eight ports from sousa_fx_generator, the human's own. All have stereo out, mix, and one `mod` inlet: `vowel` on Formant, `tune` on Comb.
- `ResonatorBlock` base:
  - Controls are computed per base-rate sample; the core runs per core-rate sample.
  - Variants with a nonlinearity in the loop run 2× oversampled (rule 4; latency 4 samples at 48 kHz, reported). The linear variants run at the base rate.
- **Formant** shared params: vowel 0–100 % along U → O → I (default O), formant shift ±12 st, resonance, envelope (the tuba's level moves the vowel), mod depth (±100 %, default 50), mix, width.
  - The sources took the vowel as a frequency on in3; here it is the position itself.
  - **Cascade** (`yoi_cascade_formants` [5], default): five TPT lowpass resonators in series, unity at DC.
  - **Parallel** (`yoi_parallel_formants` [4]): F1–F3 bandpasses, the dubstep "yoi".
  - **Peaking** (`yoi_peaking_formants` [4]): three RBJ bells on the full signal. Max boost 6–24 dB; resonance 0 is flat.
  - **Wah** (`filter_crybaby_fasel_inductor_wah` [4]): Crybaby RLC loop with a saturating Fasel inductor.
    - Controls: pedal (role `vowel`, so it is moved by the mod inlet × mod depth, which replaces the source's in4 in Hz), auto-wah, pitch track, Q1 drive, inductor saturation, Q trim, mix (default 95 %).
    - Pitch comes from the 7b tracker while the tuba plays, otherwise from the source's zero-crossing fallback.
    - The source steps its loop twice per sample; here the whole core runs 2× oversampled, one step per sample.
- **Comb** shared params: tune 20 Hz–2 kHz (default 600, the source's), feedback (the sources' in4), mod depth ±4 octaves (default +2), mix, width.
  - **Scream** (`comb_tanh_scream` [5], default): tanh in the loop, polarity (odd harmonics when negative), loop drive. 2×.
  - **Lowpass loop** (`comb_lowpass_loop` [4]): Karplus-Strong damping.
  - **Allpass** (`comb_allpass_cascade` [4]): 2–16 allpass stages in a feedback loop.
  - **Pitch-tracked** (`09_pitch_tracked_comb_resonator` [5]): ratio 0.5–16 × the tuba's pitch (7b tracker, else zero-crossing fallback).
    - Feedback ±98 %. Damping is shown as 1 − the source's damp_bright, so 100 % is dark, as in Lowpass loop.
    - Stereo detune, mod depth ±2 octaves, mix added. 2×.
- **Changed from the sources:**
  - Scream and Lowpass loop read the loop delay with Hermite interpolation, not an integer tap through a Thiran allpass. With the tune moving at audio rate (a mod cord), the tap steps and the allpass state no longer fits its coefficient. That clicked: up to 30× the sharpest held output in the conformance sweep.
  - Pitch-tracked's mod depth is ±2 octaves. At ±4, the Doppler of a 4-octave sweep in a quarter second read +7 dB over the sweep limit.
- **Conformance:**
  - The latency check sets `feedback`-role params to 0 (a comb with no feedback is its dry path).
  - It skips `vowel`-role blocks: a formant filter is all phase, so there is no latency to measure. The base's latency is the oversampler's, as with the 7g2 ports.
- Fixture `resonators.tubarig.json` (all eight in series, one LFO on five mod inlets), rendered by `just rtsan`. 14 s renders in 0.6 s.

**Gates.**
- `just test`: +5 tests, + conformance for all eight.
  - The vowel moves the formants. With Cascade, Parallel and Peaking at resonance 70 %, I's F2 at 2290 Hz is > 6 dB over 1600 Hz at vowel 100 %, and U's F2 at 870 Hz at vowel 0 %.
  - Cascade's low end is at its makeup.
  - Peaking: flat at resonance 0; +12 dB at O's F1 at 100 %.
  - The mod inlet adds to the vowel exactly. Width cancels exactly in mono.
  - Wah: heel favours 330 Hz, toe 2.2 kHz.
  - Lowpass loop and Scream resonate within 1 Hz of their tune (and 2× it). Scream at negative polarity keeps the odd harmonics.
  - Scream at full feedback sings on, bounded under 1.
  - Allpass with no feedback is exactly dry.
  - Pitch-tracked locks within 1 Hz to 2 × 55 Hz and 2 × 41.2 Hz.
- `just rtsan` clean.
- `just swap-test` PASS.
- `just canvas-fps` PASS.
- Also this session: Crossfade got **Fade mode** (Equal power | Linear), at the human's request.
- Not heard yet: the human rates each variant.

**Try.** `just run`, then drop a **Formant** after Input and sweep Vowel (U → O → I).
- Patch an LFO into its orange `vowel` inlet for the yoi wobble.
- Set Envelope +50 % so loud notes open the vowel.
- Switch the variant: Parallel (vocal, nasal), Peaking (keeps the tuba's body), Wah (pedal; Auto-wah follows your attack).
- **Comb**: Scream at feedback 90 %, tune to the note you play, then 100 % for a self-sustaining scream.
- Pitch-tracked follows your notes (ratio 2 = an octave up, 0.5 = a sub ring). Allpass is metallic. Lowpass loop is a plucked-string resonance.

**Gotchas for next session.**
- The source makeups make Parallel and Wah louder than their input on tuba (+2 to +6 dB RMS in the fixture). Trim the output if needed.
- Formant and Comb share role tags `mix`, `width`, `mod_depth`, `feedback` and `vowel`. Comb mod depth is in octaves and Formant mod depth in %, so a cross-family copy never happens (role copies are within a family only).
- Next in PLAN_EFFECTS: 7i (Octaver / Sub, Pitch Shifter, Freq Shifter).

## 7i. Octaver, Pitch Shifter, Freq Shifter — 2026-12-04

**Built** (`engine/blocks/Pitch/PitchBlocks`, Pitch & synth section). Nine variants: seven ports of the human's sources and two written for TubaRig. All have stereo out and read the 7b pitch (held between notes).
- **Engine/test:** `BlockInfo::latencyMeasurable`. False for blocks whose wet path isn't a filtered copy of the input: the formants (replacing 7h's role hack) and all 7i blocks. The conformance latency check skips them.
- **Octaver**
  - **Sub** (scratch, default): one phase at f0/4 drives sine-to-square oscillators at −1 and −2 octaves and the 12th (f0 × 3), phase-locked.
    - Tone lowpass, glide, and the dry level. Levels at −60 dB are off.
    - The synth follows the input's own envelope (5 / 60 ms) and fades with isPlaying (20 ms).
  - **Sideband growl** (`sideband_sub_growl` [5]): split-sideband PM of the analytic horn.
    - Controls: C:M ratio, index (opened by the envelope), lower/upper, odd/even, bar morph on an internal 2 s bar (until the tempo milestone), output.
    - Its dry is the Hilbert real branch, so the dry/wet param is `blend`, not `mix`.
  - **Octave-up fuzz** (`octave_fwr_fuzz` [4]): a pitch-tracked lowpass, half- to full-wave rectifier, then ADAA tanh fuzz.
- **Pitch Shifter**
  - Microshift, Interval and Scale harmonizer share a `PsolaEngine` port of the sources' grain engine.
  - **Microshift** (`harmonizer_minishift_doubler` [5], default): ±detune cents per side, breathing on the internal 0.13 Hz drift. Pre-delay, width, mix.
  - **Interval** (`harmonizer_psola_interval` [4]): ±12 st, drift, width, grain smooth.
  - **Scale harmonizer** (`harmonizer_scale_degree` [4]): key, mode (5 modes), two voices by scale steps (voice 2 can be off), just or equal tuning, glide.
  - **Shifter** (scratch, ±24 st + fine): a two-tap delay shifter.
    - Pitch-synchronous once the tuba has a pitch: the window snaps to an even number of periods (glides 50 ms on a note change).
    - Without that, a plain 40 ms window put sidebands at ±25 Hz around every partial (measured: 440 Hz itself vanished, energy at 420 / 470).
- **Freq Shifter** (orange `shift` mod inlet, mod depth in Hz)
  - **Bode SSB** (`11_bode_ssb_freq_shifter` [5]): cubic-tapered shift ±500 Hz, pitch scaling, down / split / up.
  - **Space shift** (`ssb_space_shift` [5]): shift = f0/4 … 3f0/4. As in the source, up moves twice the fraction. Glide, tanh feedback.
- **Mix behaviour:** every Pitch Shifter and Freq Shifter crossfades dry → wet linearly, as the sources do, so at 50 % an unrelated voice sums ~3 dB down. Rule 2: every param is smoothed (20 ms) in the shared base.
- Fixture `pitch.tubarig.json` (all nine in series, an LFO on both shifters), rendered by `just rtsan`. 14 s renders in 0.35 s.
- Fixed in passing: four `-Wdouble-promotion` warnings in `AnalysisTests.cpp` that only the rtsan clang reports.

**Gates.**
- `just test`: +6 tests, + conformance for all nine.
  - Sub: −1 / −2 octaves and the 12th at the input's level (±1.5 dB), silent when not playing.
  - Growl: index 0 = the allpassed dry; at index 3 the upper odd sideband (165 Hz) is present and the lower one (55 Hz) is 30 dB under it.
  - Fuzz: full-wave puts the energy an octave up; half-wave keeps the fundamental.
  - Interval +7 and +5 land within 0.5 Hz. Microshift's sides land at ±12 cents (±0.3 Hz). Scale harmonizer in C: a just major third above C and a minor third above D.
  - Shifter: ±12 st, no tap-rate sidebands, and no comb at 0 st.
  - Bode: up / down 28 Hz (the taper) with > 25 dB sideband rejection; the mod inlet adds its Hz.
  - Space shift: up 2 × f0/2, down f0/2.
- `just rtsan` clean.
- `just swap-test` PASS.
- `just canvas-fps` 60.0 fps (paint 0.94 ms).
- Not heard yet.

**Try.** `just run`.
- **Octaver** Sub after Input: a sub octave under your notes. Add −2 octaves or the 12th; Shape toward square for synth bass.
- Switch to Sideband growl (try Lower/upper −100 for sub multiphonics, and Bar morph) or Octave-up fuzz.
- **Pitch Shifter**: Microshift for width, Interval +7 for fifths, Scale harmonizer (set the Key) for diatonic thirds and fifths. Shifter ±12 for octaves.
- **Freq Shifter** Bode SSB for barber-pole width; Space shift for bell-like space bass. Patch an LFO into `shift`.

**Gotchas for next session.**
- **Downward PSOLA intervals (fixed after the first commit, at the human's request).** The sources made Interval and Scale harmonizer grains 2 × max(period, hop) long and always divided by the window sum. Going down, a grain held several periods and the division filled the gaps back in, so a steady tone kept its pitch (at −12 it was the identity).
  - Now the grains are two periods (TD-PSOLA), and the engine divides by the window sum only where it exceeds 1. Upward is unchanged; going down, the gaps between grains make the longer period.
  - Measured on an 8-harmonic 110 Hz tone: −5 st puts 82.4 Hz at −24 dB with 110 Hz gone (−91 dB). At −12 the new 55 Hz fundamental sits 6 dB under the kept 110 Hz partial (the tone's spectral envelope has nothing below 110), and the voice is ~6 dB quieter (the gaps).
  - Tests: −12 and −5 on a harmonic tone; all gates pass.
- The Hilbert pair's coefficients are fixed, so its quadrature band starts an octave higher at 96 kHz: the lowest tuba fundamentals shift less cleanly there.
- Sideband growl's bar and the PSOLA drifts run on internal clocks until the tempo milestone.
- Next in PLAN_EFFECTS: 7j (Chorus, Tremolo).

## 7j. Chorus, Tremolo — 2026-12-04

**Built** (`engine/blocks/Modulation/`, Modulation section). Eight variants: seven ports and Tremolo Classic, written for TubaRig. (TakeCare was ported too, then removed at the human's request, see below.) All have stereo out and keep their own internal modulators (no mod inlets, per PLAN_EFFECTS §6).
- **Shared base:** 7i's `PitchFxBlock` became `StereoFxBlock` (`engine/blocks/StereoFxBlock`).
  - It adds a block-rate `envelope`, plus per-variant tail policy and `latencyMeasurable`.
  - The pitch blocks are unchanged.
- **Chorus**, all from the human's `ai_chorus` sources:
  - **BBD clock matrix** (`chorus_bbd_blep_clock_matrix` [5], default): a real 256-bucket chain per side, clocked at F_CLK(t), with a PolyBLEP residual on every step.
    - Low clocks give the BBD's own foldback images.
    - EHX astable clock: RC curve, L/R in antiphase.
    - Feedback through the chain's tanh input (ADAA here), reconstruction lowpass, mix.
  - **Velvet ensemble** (`chorus_velvet_noise_ensemble` [5]): 16-tap velvet-noise decorrelator per side. Log-packed taps in four decaying segments, each shimmering on quadrature LFOs. Width = L/R sequence difference.
  - **Juno** (`chorus_bbd_compander_juno` [4]): MN3007-style BBD swept by triangle LFOs.
    - Mode morphs Juno I → I+II.
    - NE570 compander, clock-tracking AA/reconstruction filters, MOSFET saturation (ADAA here).
  - **Supersaw animator** (`chorus_supersaw_waveform_animator` [5]): seven-voice unison of the tuba itself.
    - Four delay-line shifters at ±detune/3 and ±detune cents, plus two swept voices.
    - Hutchins comparator PWM on the centre voice (the source's tanh comparators, ADAA here).
    - No dry/wet: Side voices sets the blend (its id isn't `mix`, because 0 % isn't the dry).
  - **Wide ITD** (`chorus_psychoacoustic_hyperbolic_itd` [4]): taps that lead and lag a reference delayed by the centre time.
    - Depth follows Martens & Marui's useful-depth hyperbola (Rate coupling).
    - Split puts the reference left and the moving voice right.
    - Its dry is the delayed reference, so the dry/wet param is `blend`, not `mix`.
- **Tremolo**
  - **Classic** (scratch, default; moved to the top at the human's request): rate, depth, Shape (sine → triangle → soft square), Spread (100 % = autopan, gains sum to one).
  - **Harmonic 2-band** (`harmonic_two_band_tremolo` [5]): split at 2–8 × the tracked pitch (two one-poles, exact complement). The bands pump in antiphase. Depth 0 = the input exactly.
  - **Harmonic 3-band** (`harmonic_triband_tremolo` [4]): two LR4 crossovers at multiples of the pitch. Three LFO phases rotate the colour up the harmonics at constant level; Sub hold spares the lows.
  - Both harmonic tremolos use the 7b pitch, held between notes (55 Hz before the first).
- **Not ported from the sources:**
  - the bar-phasor inlets (tempo milestone; LFOs run on Rate);
  - the optional in3 envelope pushes (BBD, Velvet, ITD; left at 0);
  - the tremolos' transient-click out3 and out_gain_db (use `trim_out`).
- Fixture `modulation.tubarig.json` (all eight in series), rendered by `just rtsan`.

**Gates.**
- `just test`: +8 tests, + conformance for all eight.
  - BBD: wet lag = 256 buckets / 18 kHz (±5 samples); a 1 kHz tone through a 6 kHz clock shows the 5 kHz image.
  - Velvet: no comb (30–160 Hz within 4 dB, partials within 6 dB); L/R correlation of noise < 0.3.
  - Juno: delay at 3.6 ms; the sweep spreads a 2 kHz tone (> 3 dB off its line).
  - Supersaw: voices at ±45 cents, nothing beyond.
  - ITD: Split 100 % left = the input delayed exactly by the centre time.
  - Classic: depth 50 % dips to half; autopan sums to one for every shape.
  - 2-band: depth 0 exact; low and high bands anticorrelated (< −0.8), > 6 dB swing.
  - 3-band: flat within 0.1 dB at depth 0; low and high bands peak at different times.
- `just rtsan` clean.
- `just swap-test` PASS (32/64/128).
- `just canvas-fps` 60.0 fps (paint 0.93 ms).
- Not heard yet.

**Try.** `just run`, then drop a **Chorus** (Modulation) after Input.
- BBD clock matrix: lower the BBD clock to 6–8 kHz for gritty foldback; raise Feedback for the Electric Mistress hollowness.
- Switch variants: Velvet ensemble (wide, no sweep), Juno (classic lush), Supersaw animator (Detune 30+ for a JP-8000 tuba), Wide ITD (Split 100 % on headphones).
- **Tremolo** Classic with Spread 100 %: autopan. Harmonic 2-band: the note pumps low ↔ high, following your pitch. Harmonic 3-band: the colour rotates while the level stays.

**Gotchas for next session.**
- **TakeCare removed (human's call, after playing):** it took about a second to load (18 lines of 32k samples allocated and cleared per instance) and is more of a reverb than a chorus, and there are plenty of reverbs coming in 7n. It stays out; the port is in commit a021ada if ever wanted.
- The harmonic tremolos raise peaks (the pumping band reaches 1 + depth): about +3 dB on the fixture.
- Chorus latency isn't reported (the modulated delay is the effect; the dry inside mix is undelayed), so `latencyMeasurable` is false for every Chorus. The tremolos are measurable at 0.
- Role tags: Chorus variants share rate (Hz), depth, mix, width. Tremolo variants share rate, depth, shape, width.
- Next in PLAN_EFFECTS: 7k (Flanger, Phaser, Rotary / Vibe).

## 7k. Flanger, Phaser, Rotary / Vibe — 2026-12-04

**Built** (`engine/blocks/Modulation/FlangerPhaserBlocks`, `RotaryBlocks`, Modulation section). Nine ports of the human's sources. All have stereo out and keep their own internal sweeps (no mod inlets, PLAN_EFFECTS §6). The small DSP pieces 7j and 7k share (cubic ring, one-pole, first-order allpass, ADAA tanh) moved to `ModulationDsp.h`.
- **Flanger**
  - **Through-zero** (`flanger_through_zero_jet` [5], default): two taps swept apart from one centre and averaged. At the sweep's ends they meet, so the comb passes through zero with no dry path. Damped feedback; the default −90 % is the jet. Stereo offset.
  - **SSB** (`flanger_ssb_shift` [5]): a fixed delay whose copy is frequency-shifted one way (the IIR Hilbert pair), against a dispersion-matched dry. The notches march steadily up or down (Direction) at the shift rate.
  - **Barberpole** (`barberpole_comb_ssb_flanger` [4]): an endless comb; negative Rate falls.
    - Mode blends the dual-sawtooth flanger (each reset hidden by a crossfade) into the SSB + allpass-warped engine.
    - The centre leans toward the tuba's half period once there is a pitch.
    - Input tanh with ADAA.
- **Phaser**
  - **Allpass** (`phaser_allpass_feedback` [5], default): 2–8 notches from 4–16 first-order allpasses swept ± depth/2 octaves, with feedback; the output is (dry + chain) / 2.
  - **Harmonic-tracked** (`phaser_harmonic_track` [5]): notches on chosen partials of the played note (lowest, step, count, width × f0), gliding with the pitch, with a slow wobble.
  - **Barberpole comb** (`barberpole_comb_phaser` [5]): a comb at Comb ratio × the tuba's period with an SSB shift inside its loop, so the peaks climb or fall forever, in key.
    - The loop's own phase delay at f0 is subtracted analytically.
    - Tuning holds while the horn is silent (isPlaying), so the tail rings on the last note.
    - Ring-out tail policy (estimate from loop time and feedback).
- **Rotary**
  - **Leslie** (`chorus_leslie_doppler_sdf` [5], default):
    - growl (ADAA), level-matched at −12 dBFS;
    - 800 Hz crossover;
    - horn as two opposite Doppler taps plus a 4-stage spectral delay; bass drum as a 3-stage one;
    - directional AM, cabinet cross-mix;
    - Speed from chorale 0.85 Hz to tremolo 6.2 Hz, with motor inertia (horn ~0.8 s, drum ~2.5 s).
  - **Univibe** (`chorus_univibe_optical_throb` [5]): four staggered phase stages swept by the lamp/LDR light curve. Throb shades them from ideal allpasses to the measured stages. Grit is per-stage saturation (ADAA). Chorus ↔ Vibrato.
  - **Scanner** (`chorus_hammond_scanner_lc` [4]): Hammond scanner vibrato. An 18-section LC line box read by the rotor sweeping across its taps. Depth 1–3 runs continuously over the V1/V2/V3 tap tables. Chorus ↔ Vibrato.
- **Changed from the sources:**
  - Rates are in Hz everywhere. Barberpole comb's cycles per bar became `rate_hz` (±4 Hz; the default 1 Hz = its 2 cycles on the internal 2 s bar).
  - Barberpole comb's −4.5 dB output gain now applies to the wet only, so mix 0 is the exact dry.
  - Bar phasors, the in3 envelope/throw inputs and the 0 dB out-gain params are dropped (use `trim_out`; bindings can throw the Leslie's Speed).
  - SSB's quadrature trim is fixed at 1.
- Fixture `flanger_phaser_rotary.tubarig.json` (all nine in series), rendered by `just rtsan`. 14 s renders in 0.6 s.

**Gates.**
- `just test`: +9 tests, + conformance for all nine.
  - Through-zero: the full tone at the sweep's ends, < −30 dB in the null.
  - SSB: f + 6 Hz at −6 dB; the other sideband > 25 dB down; Direction flips it.
  - Barberpole: the comb moves up for positive rate, down for negative (> 25 dB).
  - Allpass: exactly 2 and 4 notches, unity at the centre.
  - Harmonic-tracked: partials 2–4 of 55 and 110 Hz notched > 20 dB; f0 and partial 6 pass.
  - Barberpole comb: with no shift, comb peaks fall on the note (> 10 dB over between-peaks) at 110 and 82.4 Hz.
  - Leslie: fast-rotor sidebands at ± 6.2 Hz, > 15 dB over the slow rotor's.
  - Univibe: Chorus throbs > 6 dB; ideal-stage Vibrato < 1.5 dB.
  - Scanner: Vibrato sidebands at the scanner rate; Chorus throbs.
- `just rtsan` clean.
- `just swap-test` PASS (32/64/128).
- `just canvas-fps` 60.0 fps (paint 0.93 ms).
- Not heard yet.

**Try.** `just run`, then drop a **Flanger** (Modulation) after Input.
- Through-zero: the jet sweep; raise Rate, try Feedback +90 vs −90.
- SSB: notches marching up; flip Direction.
- Barberpole: endless rise; negative Rate falls.
- **Phaser**: Allpass (classic; Notches 8 and Feedback up for a deep swirl), Harmonic-tracked (notches that follow your notes), Barberpole comb (endless in-key phasing; the tail rings after you stop).
- **Rotary**: Leslie (Speed 25 % chorale → 100 % tremolo and hear it spin up), Univibe (throb; Vibrato 100 % for pitch wobble), Scanner (Hammond chorus C3; Vibrato 100 % for V3).

**Gotchas for next session.**
- Several sources come out quieter than their input on the tuba fixture (RMS): Barberpole flanger −6 dB, Allpass phaser −3.7, Univibe −3, Harmonic-tracked −2.8 (it notches partials), SSB −2.9. Leslie is +2.5 (growl). Trim if needed.
- Integer params (Notches, partials, Direction) step when changed, so moving one while playing can click (as in the sources).
- Barberpole flanger's Stereo counter jumps from offset to mirrored when it crosses 50 % (the source's switch).
- Next in PLAN_EFFECTS: 7l (Drive: Overdrive variants, Distortion, Wavefolder, Bitcrusher, Cab).

## 7l1. Overdrive variants, Distortion — 2026-12-04

7l split in two (PLAN_EFFECTS allows it): 7l1 here, 7l2 (Wavefolder, Bitcrusher, Cab) next.

**Built.** Ten ports in the Drive section, plus a `drive` mod inlet on every Overdrive and Distortion.
- **Overdrive `drive` mod inlet** (all seven variants, Simper and Tape included): `mod_db` (−24..+24 dB, default +12, role `mod_depth`) × the mod adds to the drive at audio rate.
  - The base turns it into a gain per oversampled sample, interpolated between base-rate samples. It is exactly 1 with nothing patched, so unpatched blocks are unchanged.
  - Each core applies it where its own drive acts. Simper: into the diodes and back out through a makeup, as its level match does. The others: on the input gain.
  - A variant can set the common Tone's default (`toneDefaultHz`).
- **Overdrive** (`engine/blocks/Overdrive/OverdriveVariants`), new variants after Simper and Tape. Each runs as a 4× core inside the shared emphasis / tone / mid / mix path. The sources' mix is the common mix; their output gain is `trim_out`.
  - **Triode** (`triode_bias_shift` [5]): 1–3 cascaded 12AX7 stages with grid conduction. A hard note charges the coupling cap and chokes the next notes, recovering over Blocking. Bias runs cold to hot. Cutoff ceiling at −6 dBFS.
  - **Transformer** (`transformer_flux_sat` [5]): output-transformer core saturation with hysteresis (implicit Euler, 4 Newton steps). Low notes saturate first. Below saturation it is a high-pass at Primary.
  - **Tube Screamer** (`ts_feedback_diode_od` [4]): only the gain branch (above Bass cut) is clipped (ADAA tanh); the clean signal always passes. The source's tone is the common Tone, default 6 kHz as in the source.
  - **Console** (JClones `AC1` [4], MIT): a level follower rides a soft-knee gain curve (Comp, Attack, Release, Level drive, Mode AC1 / AC101, Auto gain). Always stereo-linked.
  - **Tape 2** (JClones `AC2` [4], MIT): machine Model filters (Rolloff, Bump), a level-dependent saturation curve (Bias, Release; Speed and Tape set its knee), and a level-driven dynamic shelf (EQ IEC 1 / 2). Auto gain. Filters are designed at the 4× rate and redesigned once per block while they glide.
- **Distortion** (`engine/blocks/Drive/DistortionBlocks`, new family). Built on ResonatorBlock (7h): audio in + `drive` mod inlet, stereo out, core 2× oversampled, latency reported.
  - Common params: drive_db (each variant keeps its source's range), mod_db (as above), mix. Output gains are `trim_out`.
  - **Rectifier sag** (`rectifier_sag` [5]): a power stage on a B+ rail that droops with the plate current and recovers. The sustain compresses and clips harder; one supply for both sides.
  - **RAT** (`rat_slew_hardclip` [4]): a slow op amp (GBW, rails, slew limit) into hard diodes (ADAA hard clip), then the Filter knob.
  - **High-gain amp** (`highgain_cascade_amp` [4]): tight high-pass, three biased ADAA tanh stages, bass / mid / treble stack. No cab.
  - **Push-pull** (`pushpull_crossover` [4]): class B / AB pentode pair. Low Bias leaves a crossover dead band, Mismatch adds even harmonics, negative feedback tightens.
  - **Heterodyne inverter** (`modal_heterodyne_inverter_dist` [5]): the first four harmonics of the played note (7b pitch, else a zero-crossing fallback) are each heterodyned to DC, smoothed (Decay), distorted on their own and re-modulated (Shift, Invert, Odd/even). Real part left, imaginary right. Mix default 85 % (the source's).
- **Changed from the sources:**
  - Push-pull's one-sample feedback loop now runs at the 2× rate (the loop is half as long in time).
  - Console's auto gain also compensates the mod's extra input gain; Tape 2's likewise.
  - Heterodyne's `in3` pitch is the 7b tracker.
- Conformance: Triode, Transformer, Tube Screamer, RAT and High-gain amp report `latencyMeasurable` false. Their fixed lowpasses (Miller 10 kHz, leakage 8 kHz, 6 kHz tone/branch, RAT's GBW and filter, the amp's 5–8 kHz stages) lag the wet path by 2–15 samples of group delay. The oversampler's latency is still checked through Simper, Tape, Console, Tape 2, Rectifier sag and Push-pull.
- Fixture `drive.tubarig.json` (the ten new variants in series, an LFO on three drive inlets), rendered by `just rtsan`. 14 s renders in 1.2 s.

**Gates.**
- `just test`: +10 tests, + conformance for all ten.
  - Every Overdrive and Distortion: the mod at 1 × +24 dB raises THD by > 3 dB; a patched inlet at 0 is bit-identical to unpatched.
  - Triode: after a hard note a quiet one is choked by > 6 dB at Blocking 100 ms, < 2 dB at 5 ms.
  - Transformer: 55 Hz distorts > 3 dB more than 110 Hz; small signals at unity (±0.5 dB).
  - Tube Screamer: 1 kHz distorts > 10 dB more than 50 Hz; drive 0 = the input (±0.1 dB).
  - Console: quiet at unity (±0.5 dB), 0 dBFS pulled down > 2 dB.
  - Tape 2: 12 Hz > 6 dB under 300 Hz; 300 Hz at unity (±1 dB).
  - Rectifier sag: a sustained note drops > 1.5 dB at sag 100 %, < 0.3 dB at 0 %.
  - RAT: level within 2 dB from 30 to 60 dB of drive, peaks < 0.55.
  - High-gain amp: 2nd harmonic present (−40 dB; a symmetric clip is < −100); treble ±12 moves 5 kHz > 15 dB.
  - Push-pull: bias 0 gates a small signal > 20 dB vs bias 50; mismatch 0 has no 2nd harmonic (< −60 dB), 40 % does (> −40).
  - Heterodyne: Shift +12 moves 110 Hz to 220 Hz, Invert 100 % to 440 Hz (> 20 dB).
- `just rtsan` clean.
- `just swap-test` PASS (32/64/128).
- `just canvas-fps` 60.0 fps (paint 0.94 ms).
- Not heard yet.

**Try.** `just run`, then drop an **Overdrive** after Input and switch its variant.
- Triode: Stages 2–3 and hit a loud note; hear the choke and the bloom back (Blocking sets how long).
- Transformer: low notes break up, high ones stay clean; Core size smaller = earlier.
- Tube Screamer: the classic mid-hump; lows stay tight (Bass cut).
- Console: subtle glue; Comp 10 with a fast Attack for grit. Tape 2: try the Models and Bump.
- **Distortion**: Rectifier sag (spongy, compressing sustain), RAT (lower Slew for a softer top, Filter for darkness), High-gain amp (metal; chain a Cab when 7l2 lands), Push-pull (Bias 0 for the spitty crossover), Heterodyne inverter (Invert 100 % for upside-down harmonics, Shift for pitch).
- Patch an **LFO** or **Env Follower** into any of them (orange `drive` inlet): drive that pulses or follows your playing.

**Gotchas for next session.**
- **Levels (tuba fixture, −28 dB RMS in, defaults):** RAT +17.6 dB, High-gain amp +14.9, Tube Screamer +8.8, Rectifier sag +8.3, Triode +7.6, Push-pull +6.6, Heterodyne +4.2 (Simper +4.6 for comparison). Transformer, Console, Tape 2 within ±1.3 dB. These are the sources' levels; use `trim_out` (±24 dB).
- The Overdrive's mod inlet is port 1; the Distortion family's too (ResonatorBlock).
- Role tags: Overdrive variants share drive (dB, ranges differ: a copy clamps), mix, mod_depth, tone; Console and Tape 2 share release and auto_gain. Distortion shares drive, mod_depth, mix.
- Integer params (Stages, Model, Speed, EQ, Tape, Mode) step when changed.
- Next: 7l2 (Wavefolder: Buchla 259, Chebyshev, Liquid; Bitcrusher: Pitch-hold crush; Cab: Speaker excursion), each with a mod inlet on fold / crush per PLAN_EFFECTS.

## 7l2. Wavefolder, Bitcrusher, Cab — 2026-12-04

**Built** (`engine/blocks/Drive/WavefolderBlocks`, Drive section). Five ports of the human's sources.
- **Shared base:** 7l1's `DistortionBlock` became `DriveFxBlock`. It now takes a per-variant mod depth (`modSpec`, in the drive's own unit) and family / inlet names.
  - ResonatorBlock (7h) gained an optional mod inlet (nullptr = none) and `coreLatency()` (added to the oversampler's; the dry inside mix follows).
- **Wavefolder** (`fold` mod inlet, 2× oversampled, every folder ADAA as in the sources):
  - **Buchla 259** (`buchla259_parallel_wavefolder` [4], default): five parallel folding cells at the 259's thresholds, then the summing amp's lowpass.
    - Timbre is the drive in volts (0.2–10 V); Mod depth is in volts too (±10, default +3).
    - Envelope adds the input's own level × 5 V.
    - Symmetry offsets L and R oppositely; Wobble sweeps it on an internal 0.5 Hz cycle (the source's bar, until the tempo milestone).
  - **Chebyshev** (`12_adaa_chebyshev_wavefolder` [4]): a Lockhart sine folder morphed (Fold / Cheby) into a weighted T1..T5 Chebyshev shaper. Asymmetry (opposite on L/R), Sub keep (clean lows under 95 Hz). Mix added (the source had none).
  - **Liquid** (`adaa_fold_liquid` [4]): a sine folder on the band above a one-pole crossover; the lows are untouched.
    - The drive follows the input's level and eases off on high notes (Key track, 7b pitch; 55 Hz before the first note).
    - It swells over an internal 2 s bar (Swell, Swells per cycle).
    - The common mix is exactly the source's high-band blend (lows + blend × (folded − high) = dry + mix × (wet − dry)).
- **Bitcrusher Pitch-hold crush** (`bitcrush_pitch_hold` [4]): requantize to Bits (mid-tread: silence stays silence), held by a clock at Pitch ratio × the 7b pitch, so every alias is a harmonic. Free rate when Pitch lock is off or before the first note.
  - Steps land at their sub-sample time with a two-sample polyBLEP; 1 sample of latency (reported). Base rate: the aliasing is the effect.
  - The `crush` mod inlet × Mod depth (bits, ±15, default −8) replaces the source's bar sweep (which needed a bar phasor).
- **Cab Speaker excursion** (`cab_speaker_excursion` [5]): a nonlinear cone (force factor falls and suspension stiffens with excursion), open/closed box, cone breakup peak and rolloff, off-axis mic lowpass. 2× oversampled. No mod inlet (PLAN_EFFECTS lists drive / fold / crush). An IR loader comes later.
- `latencyMeasurable` false for Buchla 259 (its lowpass), Bitcrusher (a hold lags by half its period) and Cab (all filters). Chebyshev and Liquid pass the latency check.
- The sources' bar inputs, in3/in5 envelope inputs and output gains are dropped (internal clocks and followers; `trim_out`).
- Fixture `fold_crush_cab.tubarig.json` (the five in series, an LFO on the fold/crush inlets), rendered by `just rtsan`. 14 s renders in 0.37 s.

**Gates.**
- `just test`: +6 tests, + conformance for all five.
  - The three wavefolders and the bitcrusher: the mod inlet at 1 raises THD by > 3 dB; patched at 0 is bit-identical to unpatched.
  - Buchla: no 2nd harmonic at Symmetry 0 (< −60 dB), present at 1 V (> −30).
  - Chebyshev (folder side): no 2nd harmonic at Asymmetry 0, present at 30 %.
  - Liquid: 880 Hz folds (THD > −20 dB); 30 Hz has > 10 dB less THD.
  - Bitcrusher: locked to 16 × 110 Hz the alias sits on harmonic 15 (1650 Hz) with nothing at 1590 (< −60 dB); a free 1700 Hz clock puts it at 1590; silence in = exact silence.
  - Cab: loud 80 Hz compressed > 3 dB against quiet, 1 kHz linear within 1 dB; a closed back's resonance at 140 Hz is > 6 dB over the open back's.
- `just rtsan` clean.
- `just swap-test` PASS (32/64/128).
- `just canvas-fps` 60.0 fps (paint 0.94 ms).
- Not heard yet.

**Try.** `just run`.
- Drop a **Wavefolder** after Input. Buchla 259: raise Timbre and play louder (Envelope opens it), try Symmetry for even harmonics. Chebyshev: sweep Fold / Cheby. Liquid: liquid bass, the low end stays put; Key track tames high notes.
- **Bitcrusher**: Bits 4 with Pitch lock on: crunchy but in tune; turn Pitch lock off and set Free rate to hear inharmonic aliasing.
- **Cab** after a Distortion High-gain amp: the classic amp + cab. Excursion up for loud low notes to flub; Closed back 0 for an open-back cab.
- Patch an LFO into the orange `fold` / `crush` inlets.

**Gotchas for next session.**
- **Levels (tuba fixture, −28 dB RMS in, defaults):** Buchla 259 +11.5 dB (peaks near 0 dBFS), Chebyshev +11.2, Liquid +5.5, Cab +2.2, Bitcrusher 0. Use `trim_out`.
- Within the Wavefolder family, Buchla's mod depth is in volts and the others' in dB, but all share the `mod_depth` role, so a variant swap copies the number across units (3 V → 3 dB). Harmless, but worth knowing.
- Liquid's swell and Buchla's wobble run on internal clocks until the tempo milestone.
- Next in PLAN_EFFECTS: 7m (Delay variants, Granular).

## 7m. Delay variants, Granular — 2026-12-04

**Built** (`engine/blocks/Delay/EchoBlocks`, Time & space section). Five ports of the human's sources.
- **Shared base:** `EchoBlock` on StereoFxBlock's per-sample path (every param smoothed), stereo out, ring-out tails.
  - The sources are 100 % wet; the dry joins through Digital's mix law (dry at unity up to 50 %, wet at unity from 50 %), default mix 35 % like Digital (Grain cloud 50 %).
  - Tail estimates: repeats to −80 dB at the loop gain, 12 s cap. Shared role tags with Digital: time, feedback (%), tone, hp (low cut), mix.
  - The sources' output gains are `trim_out`.
- **Delay** (new variants after Digital):
  - **BBD** (`dly_bbd_echo` [5]): a 4096-stage bucket brigade clocked at 2048 / time, so long echoes are darker (anti-alias and reconstruction lowpasses track the clock) and grittier (the hold aliasing kept). NE570 compander; Drive clips the input node, which holds self-oscillation above 100 % feedback. Clock wobble (L/R antiphase) and bucket hiss. 20–600 ms.
  - **Reverse** (`dly_reverse_echo` [5]): a forward echo loop of one Slice feeds two Hann heads sweeping backwards (short-time time-reversal), so every repeat plays reversed. Swell, Spread, tone and low cut. 50–2000 ms.
  - **Freq-shift spiral** (`dly_freqshift_spiral` [5]): an SSB frequency shifter on the way back into the loop, so each repeat moves Shift Hz further (±200 Hz): harmonic notes spiral away. Ping-pong, tone, low cut. 10–2000 ms.
  - **Dub** (`dly_dub_echo` [4]): repeats that darken and thin on every pass, smeared by a diffusion allpass, ping-pong cross-feed. The time glides like tape (never backwards, at most double speed). The output is normalised by the loop gain.
- **Granular Grain cloud** (`dly_grain_cloud` [5]): up to 16 Hann grains from the last Time ms (random offset, pan, detune; Reverse = the chance of a backwards grain; Pitch −24..+12 st), fed back into its buffer. The loop gain never exceeds Feedback. Deterministic random, so renders repeat.
- **Changed from the sources:**
  - Dub's time is free in ms (20–2000, default 500 = the source's 1/4 on its 2 s bar) until the tempo milestone; its slew is the source's 0.0004 per sample at 48 kHz made rate-independent.
  - BBD's clock modulation params are `clock_mod_hz` / `clock_mod` (not `mod_depth`, which means a mod inlet's depth here).
  - Buffers are sized from the sample rate in `prepare()` (the sources' fixed 524288 samples), so the full ranges work at 96 kHz.
- Fixture `echoes.tubarig.json` (the five in series), rendered by `just rtsan` with a 4 s tail; 18 s renders in 0.28 s.

**Gates.**
- `just test`: +6 tests, + conformance for all five (ring-out tails retire within the estimates).
  - BBD: 3 kHz is > 12 dB darker at 600 ms than at 100 ms; the repeat arrives at 300 ms (±10 ms); at 110 % feedback it sings on, bounded under 2.
  - Reverse: a struck note's echo rises more than twice as long as it falls.
  - Spiral: the first repeat at 440 Hz, the second at 490 Hz (shift +50, > 10 dB).
  - Dub: the repeat arrives at 500 ms; the second repeat's 3 kHz / 300 Hz balance is > 3 dB darker than the first's.
  - Grain cloud: Pitch +12 puts 880 Hz > 20 dB over 440; feedback 95 % at 10 ms stays under 2 for 6 s.
- `just rtsan` clean.
- `just swap-test` PASS (32/64/128).
- `just canvas-fps` 60.0 fps (paint 0.94 ms).
- Not heard yet.

**Try.** `just run`, then select the Delay box and switch its variant.
- BBD: Time 500+ for dark, gritty echoes; Feedback past 100 % for runaway that stays musical.
- Reverse: Slice 600, play phrases; Swell 100 % for violin-like swells.
- Freq-shift spiral: Shift −12 (the default) for a falling spiral; +30 for rising, Feedback 90 %.
- Dub: Feedback 80 %, Smear 50 %, Ping-pong 100 %.
- **Granular** (Time & space): Grain cloud at Pitch +12 for a shimmer, Reverse 60 %, Density 40.

**Gotchas for next session.**
- Every echo is stereo out (Digital follows its input), so the chain after it widens.
- Changing Slice / Time glides (pitch bends while it moves), as in the sources.
- Grain cloud's grains are picked at onset: moving Time, Grain, Pitch only affects new grains.
- Next in PLAN_EFFECTS: 7n (Reverb variants: Spring, Room, Velvet, Cloud, Dark hall, Coupled rooms, Thick, Tiny).

## 7n. Reverb variants — 2026-12-06

**Built** (`engine/blocks/Reverb/ReverbVariants`, Time & space section). Eight new Reverb variants after Plate and Freeverb: six ports of the human's sources and two Airwindows ports (MIT, ported from the C++).
- **Shared base:** they all run inside the existing `ReverbBlock`.
  - Its predelay (glides, never clicks) replaces the sources' own; its mix law replaces their 100 % wet output; their output gains are `trim_out`.
  - Common params mix, decay_s, predelay_ms, damp_hz, width. A new `adjustCommon` hook lets a variant set their ranges and defaults (e.g. Dark hall's Damping is 250–8000 Hz, default 1500, as in its source).
  - Params are read per block and glided per sample where a jump would click.
- **Spring** (`rev_spring_dispersion_tank_v2` [5]): one tank per side whose loop holds 12 first-order allpasses, so every echo chirps downward like a drip.
  - The spring has mass: moving Spring glides, overshoots and bends the echoes' pitch (Elastic); moving it also rattles the tank (Whack).
  - Loop delay compensated, so Spring is the true echo spacing. Dispersion 0 = a plain comb.
- **Room** (`rev_sdn_room` [5]): a shoebox room as a scattering delay network. One node per wall at its first-reflection point, so early reflections land at their true times.
  - Decay sets the walls' absorption through Sabine's formula for the room size (the source's absorb, clamped to 0.05–0.9). So a 6 m room tops out near 2.2 s; bigger rooms go longer. The tail estimate follows the clamp.
  - Damping = the wall lowpass; Width = the spacing of the two omni receivers; Distance = the source's position.
- **Velvet** (`rev_velvet_grain` [5]): four velvet-noise branches (sparse signed clicks, 97–140 ms) recirculating through lowpass loops, sign-mixed into decorrelated sides. Each click has a random width (dark velvet noise). Low Grain turns the tail into crackle.
- **Cloud** (`rev_kron_cloud` [5]): a 16-line FDN whose feedback matrix is four 2×2 rotations (Kronecker), swung by a slow LFO (Swirl), so resonances move without pitch wobble.
  - Freeze: lossless loop, input muted.
  - Size scales the lines (glides 50 ms). Decay 1–60 s, default 12 s.
- **Dark hall** (`rev_fdn4_dark_hall` [4]): Dattorro input diffusers, a 12 dB/oct low cut, four Hadamard-mixed lines (1 : 1.31 : 1.71 : 2.13 × Size).
  - A per-second-calibrated lowpass and DC blocker in every line: at Damping and at Low cut the tail dies an extra 45 dB/s, whatever the size.
  - Motion = the slow line wobble.
- **Coupled rooms** (`rev_coupled_rooms` [4]): a grouped FDN, a tight small room (Room decay) spilling through an aperture (Coupling) into a big dark hall (decay_s = Hall decay, Damping). This gives the double-slope decay. Diffusion = the mixing angle inside each room.
- **Thick / Tiny** (Airwindows `VerbThic` / `VerbTiny`): two cross-coupled 4×4 Householder grids per side (main and dual-mono), undersampled by Airwindows' Bezier reconstruction and Bezier-filtered after. Thick is a 358-seat club grid with purest-sine output saturation; Tiny is a 436-seat theatre grid without it.
- **Changed from the sources:**
  - Room: Decay replaces absorb (Sabine).
  - Thick / Tiny:
    - Replace is solved from decay_s (each hop through a grid has gain 16 × reg4n, over the grid's mean loop of sum(d)/4 + 4 steps, measured at the actual undersampling period). Long decays take in less input, as in the source.
    - Filter is set from Damping: the Bezier filter's fraction is round(sr / (4 × damp)), so it moves in coarse steps.
    - Wider = Width × 2 (width default 0 = the source's default).
    - Their wet is trimmed **−10 dB**: the sources' wet sits ~8 dB over the dry tuba, the other reverbs ~3 dB under, and a variant swap would jump ~11 dB.
    - The 32-bit float dither and its denormal guard are dropped.
  - Cloud and Coupled rooms gained the common width (M/S); the sources have none.
  - Parameter ids avoid `mod_depth` (Cloud's `swirl` / `swirl_hz`, Dark hall's `motion`), which here means a mod inlet's depth.
- Not ported: Ultralight2 (unrated, experimental, on request).
- Fixture `reverbs.tubarig.json` (the eight in series at mix 25 %, Cloud at 4 s), rendered by `just rtsan` with a 6 s tail. 20 s renders in 0.7 s.

**Gates.**
- `just test`: +7 tests, + conformance for all eight.
  - RT60 within 30 % of decay_s at 1.5 and 4 s for Spring, Velvet, Cloud, Dark hall, Thick, Tiny (measured 10–20 % short with damping at 8 kHz; Thick/Tiny ~10 % long), Room at 0.375 and 1 s.
  - Spring: with Dispersion 0 the first echo arrives at 45.0 ms (±0.5); full dispersion lowers the peak > 6 dB (the chirp).
  - Room: first reflection < 12 ms in a 3 m room, > 2.5× later in a 20 m one.
  - Velvet: tail kurtosis at Grain 40 > 2× that at 1200.
  - Cloud: frozen, the held level stays within 1 dB over 3 s while new input is ignored; released, it falls > 30 dB in 3 s.
  - Dark hall: in the tail, 25–45 Hz and 4–6 kHz are > 15 dB under 300–500 Hz.
  - Coupled rooms: at 1.5–2 s, coupling 35 % is > 20 dB over coupling 0.
  - Thick / Tiny: Derez 0.3 halves the brightness.
- `just rtsan` clean.
- `just swap-test` PASS (32/64/128).
- `just canvas-fps` 60.0 fps (paint 0.94 ms).
- Not heard yet.

**Try.** `just run`, select a Reverb box (Plate by default) and switch its variant.
- Spring: Dispersion up for the drip; move Spring while playing for the boing (Elastic 100 % wobbles, Whack rattles).
- Room: Room 3 m for a booth, 20 m for a warehouse; Decay short for punch without wash.
- Velvet: Grain 60 for lo-fi crackle, 1000 for smooth.
- Cloud: Decay 20 s+, hold a note and turn on Freeze, play over the pad; Swirl rate 2 Hz for shimmer.
- Dark hall: big and dark, the sub stays dry; raise Low cut to 200 Hz to keep the tail out of the low end entirely.
- Coupled rooms: Coupling 0 = the small room alone, 50 % brings in the hall's second slope.
- Thick / Tiny: Width 50 % (dual mono) or 100 % (widest); Derez 0.4 for a dark, lo-fi tail.

**Gotchas for next session.**
- **Wet levels on the tuba fixture (−29.6 dB RMS in, mix 100):** Velvet −28.9, Spring −30.1, Dark hall −32.7, Cloud −33.0, Room −33.6, Coupled −34.0, Thick/Tiny ~−31 after their −10 dB trim (Plate −32.4, Freeverb −27.5 for comparison).
- Cloud's lines read with linear interpolation (as in the source), so a frozen cloud slowly dulls its very top; the tuba range holds.
- Cloud's tail estimate is capped at 12 s (the swap engine's cap); longer decays fade out at the cap after a delete.
- Velvet's Grain rebuilds the click tables (block rate), which can tick while a tail rings (as in the source).
- Spring's Elastic 0 makes Spring jump (the source's "instant" mode): moving it then clicks by design (with Whack).
- Room's geometry glides over ~150 ms, so moving Room bends the reflections (Doppler), as in the source.
- Thick/Tiny's undersampling follows Airwindows' rate scaling (one reverb step per 2 samples at 44.1/48 kHz, per 3 at 96 kHz), so their grid is ~8 % shorter at 48 kHz than at 44.1; the decay mapping accounts for it.
- Next in PLAN_EFFECTS: 7o (Tuba Synth, PD Shaper).

## 7o. Tuba Synth, PD Shaper — 2026-12-06

The last planned sub-step of milestone 7: the three sound-design variants on the human's list (PLAN_EFFECTS §6). (`engine/blocks/Synth/SynthBlocks`; Tuba Synth in Pitch & synth, PD Shaper opens the Sound design section.) All three are on StereoFxBlock: every param smoothed, stereo out, base rate.
- **StereoFxBlock** now also reads the 7b pitch confidence (`confidence`).
- **Tuba Synth Reese** (`reese_liquid_5limit` [5]): three polyBLEP saws on the tuba's pitch (held between notes; 55 Hz before the first).
  - The core is at f0; two voices sit at a 5-limit comma ratio r and r². Detune snaps to unison, 81/80, 128/125, 25/24 or 16/15, so the beating is a just comma beat, never an equal-tempered detune.
  - Stereo fans the two detuned voices apart. Motion dips the two-pole Tone on a slow sine. Glide.
  - The voice breathes with the horn (its own 3 / 80 ms follower). Mix crossfades dry → voice (default 100 %, as in the source).
- **Tuba Synth VPS orbit** (`vps_liquid_orbit` [5]): vector phaseshaping of a phase ramp at the tuba's pitch.
  - p = (Inflection x, Inflection y): (0.5, 0.5) is the plain fundamental; y > 1 grows a formant near (2y − 1) f0, with non-integral y by the paper's two-oscillator crossfade.
  - p orbits a Lissajous path (Orbit, Lissajous ratio), Orbit rate 1/4–4 cycles per bar of an internal 2 s bar.
  - Low pitch confidence (7b, glided 5 ms) fades the voice back to the fundamental. Own gate; Mix.
- **PD Shaper Quadrature Chebyshev** (`quadrature_chebyshev_shaper` [5]): the analytic tuba (the 7i IIR Hilbert pair, after the source's warm 450 Hz pre-emphasis) on the unit circle.
  - Harmonics 2–6 come from Chebyshev polynomials of the first kind (cos kθ) and second kind (sin kθ), so amplitudes (Even, Odd, High-order tilt, Drive) and phases (Angle: φ_k = k × Angle) are set apart.
  - Spin rotates the harmonics' phases (a barberpole swirl). Spread puts L/R in quadrature.
  - The orange **`phase` mod inlet** × Mod depth (in π, ±2, default +1) turns the angle (the source's in3).
  - Level is restored from the analytic magnitude; DC blocker; tanh out.
- **Changed from the sources:**
  - The phase-locked tuba phasor inputs (in5) don't exist here: the synths run their own phase at f0.
  - Bar phasors → internal clocks until the tempo milestone. Reese's free 0.12 Hz LFO became `motion_hz` (0.02–2 Hz).
  - VPS's orbit-per-bar snapping became an integer menu (`1/4|1/2|1|2|3|4`).
  - Quadrature Chebyshev:
    - Angle is in degrees.
    - Spin is fixed at the documented "turns per half bar" (1 Hz × Spin on the 2 s bar; the source's own fallback ran at half that).
    - Mix added.
    - It runs at the base rate: the Hilbert pair's coefficients are tuned for 44.1/48 kHz, and 2× would move its band an octave up, out of the tuba's low notes.
- Fixture `synths.tubarig.json` (Reese 50 % → VPS 50 % → PD Shaper 70 %, an LFO on its `phase` inlet), rendered by `just rtsan`. 14 s renders in 0.23 s.

**Gates.**
- `just test`: +4 tests, + conformance for all three.
  - Reese: unison = one saw at 110 Hz (2nd harmonic within 9 dB, nothing at the comma); Detune 70 puts voices at 110 × 25/24 and × (25/24)², > 15 dB over the gaps; silence in = silence out.
  - VPS: (0.5, 0.5) with no orbit is a pure fundamental (harmonics < −40 dB); y = 3 makes 5 f0 within 6 dB of the fundamental; confidence 0 returns to the fundamental.
  - Quadrature Chebyshev: Even 0 leaves the odd harmonics (H2, H4 > 25 dB under H3), Odd 0 the even ones; Angle −90° keeps every harmonic's level within 1.5 dB; the `phase` inlet at 1 × depth 0.5 equals Angle + 90° sample for sample.
- `just rtsan` clean.
- `just swap-test` PASS (32/64/128).
- `just canvas-fps` PASS.
- Not heard yet.

**Try.** `just run`.
- Drop a **Tuba Synth** after Input. Reese: Detune 70 for the wide Reese shimmer, Tone 1500 for deep dubstep, Mix 50 to keep the horn under it.
- VPS orbit: the talking, liquid formant follows your notes; Orbit 0 freezes the vowel, Inflection y sets it; Orbit rate 4 for faster vowel motion.
- **PD Shaper** (Sound design section): sweep Angle and hear the waveshape change at the same brightness; Spin for a swirl; Drive for upper harmonics; patch an LFO or Env Follower into its orange `phase` inlet.

**Gotchas for next session.**
- **Levels matched to the dry tuba (after 7o, at the human's request):** the sources' voices sat well off the horn (Reese +8.9 dB, VPS orbit +12.6, Quadrature Chebyshev −3.8 RMS against their input), so their wet is trimmed −9, −12.5 and +3.5 dB (the shaper's after its tanh). At mix 100 on the two fixtures they now land within ±1.7 dB of their input (Reese −1.7 / +1.0, VPS −1.5 / +0.9, shaper 0.0 / −0.6).
- The synth voices' gates follow the input's own level (not the 7b isPlaying), as in the sources; they also open on non-tuba sound at the input.
- VPS and the Reese saws run at the base rate (as in the sources); VPS's corner can alias faintly on high notes with large Inflection y (the tone lowpass doesn't remove aliasing).
- Changing VPS's Orbit rate or Lissajous ratio jumps the orbit position (integer params, as in the source).
- **Milestone 7's planned sub-steps are all built.** Still logged: the UX pass (7g2's three notes), the Ducker (sidechain inputs), and the "later, on request" variants in PLAN_EFFECTS §4.

## UX pass: palette width, modulator meters, bound params — 2026-12-06

The three notes the human logged after 7g2 (2026-12-04).

**Built.**
- **Palette never wraps:** `Palette::getPreferredWidth()` measures the title, every section
  header and every item label (JetBrains Mono, 0.6 em at 12 px, plus the row insets), and both
  editors size the palette with it (was a fixed 120 / 140 px). The Rig palette is now ~150 px
  ("Transient Shaper" is the longest label); it grows by itself if a longer name is added.
- **Modulator meters** (`MeterBank::Meter::modulator`: output 0 is a mod port, e.g. LFO, Env
  Follower): no peak decay, no RMS smoothing, no peak-hold tick, never red (no clip latch, no
  hot latch). On the canvas their output bar is drawn **linearly** (0..1, the mod value
  itself) in the mod colour, instead of the audio bars' 60 dB scale; their input bar (Env
  Follower's sidechain) stays an audio meter. In the Gain Strip ("all") they get no stage
  delta. Audio blocks are unchanged.
- **Bound params in the inspector:** a parameter a binding Target writes (from
  `Engine::getBoundParams()`, refreshed every frame for the selected block) has a blue label
  and a 2 px blue outline, and shows the live node's value, so the bar and number move while
  the Target drives it. Unbound rows still show the rig's value.

**Gates.** `just test`, `just rtsan` clean, `just swap-test` PASS (32/64/128), `just
canvas-fps` PASS. Seen in the app: the palette is wide enough, nothing wraps. Not checked in
the app (automation clicks don't reach the window in the background, and `--no-audio` has no
meters or bindings ticking): the modulator meters and the blue bound rows; the human checks.

**Try.** `just run`, Load rig → `tests/fixtures/rigs/modulators.tubarig.json`: the LFO's
orange bar rises and falls with the wave (fast, no decay tail), never turns red. View: perform,
Load perf... → `Dub Delay Solo`, View: rig, select the Delay box: Feedback, Freeze, the loop lowpass and Mix are outlined
blue; push the left stick up and the Feedback bar climbs.

**Gotchas for next session.**
- Dragging a bound parameter in the inspector writes the rig, but the Target re-asserts its
  value every block, so the row snaps back to the live value (as before, now visible).
- `getBoundParams()` takes the compile lock and allocates; fine at 60 Hz on the main thread
  (Active Bindings does the same).
- The palette width is an estimate of the font's advance; a different font needs a new 0.6.

## UX pass: wheel under the pointer — 2026-12-06

Two more notes from the human: the canvas only scrolled after a click on it, and the palette
couldn't be scrolled when its sections are taller than the window.

**Built.** Both had one cause: YUP sends wheel events to the last clicked or the keyboard-focused
component before the one under the pointer (YUP_UPSTREAM.md), and the canvas takes keyboard
focus, so it took every wheel event, including those over the palette (whose wheel scrolling
from 7a was never reached). `app/ui/WheelUnderPointer.h`, a `DesktopInputFilter` added by the
main window, now sends each wheel event to the component under the pointer (bubbling up to its
parents until one takes it). So the canvas scrolls (and cmd+scroll zooms) without a click, the
palette scrolls when it's taller than the window (clamped to its content), and the inspector's
long lists too. Directions unchanged.

**Gates.** `just test`, `just rtsan` clean, `just swap-test` PASS, `just canvas-fps` PASS. Not
checked in the app: automation's scroll events don't reach the window (nothing moved for
the filter or before it); the human checks.

**Try.** `just run`, don't click anything: two-finger scroll over the canvas (it pans), over the
palette with every section expanded (it scrolls to the last item and stops), over the inspector
of a block with many params (Plate), and over the canvas again (it pans, no click needed).

**Gotchas for next session.**
- Every wheel event in the main window goes through the filter, so a new scrollable component
  only needs `mouseWheel` returning true; nothing needs focus.
- Popup menus and the Audio settings window are other windows: the filter only sees them if they
  share the Desktop; it consults whatever is under the pointer in that window, as YUP would.

## 8a. Tempo core, TempoContext, Subdivision table, drift gate — 2026-12-06

First sub-step of milestone 8 (PLAN_TEMPO.md). No block reads the tempo yet (8d); nothing to hear.

**Built.**
- `engine/core/Tempo.h`: `TempoContext` (PLAN_TEMPO §1.2), `noTempo` (120 BPM, 4/4, playing:
  the Milestone-7 ports' 2 s bar), `TempoCommand` + `TempoCommandQueue` (SPSC, 64),
  `TempoSnapshot`. `ControlPorts::tempo` (never null) reaches every block, ghosts included.
- `engine/core/Subdivision.h`: the 19-entry table (straight, dotted, triplet, quintuplet;
  4/2/1 bar scale with beatsPerBar), constexpr `subdivisionBeats/Seconds/Ms/Hz`,
  `subdivisionChoices` for `ParamSpec::choices`, `subdivQuarter` (index 4).
- `engine/tempo/TempoClock`: the position is `anchorBeat + (s - anchorSample) × beatsPerSample`
  from the integer sample counter, re-anchored only on tempo/phase changes, so nothing
  accumulates (stricter than the plan's per-chunk accumulator, same result). Beat k starts at
  the first sample whose position reaches k (ties within 1e-9 beats land on their sample);
  `beatSample`/`barSample` are exact at any block size, never twice across a tempo change.
  Play restarts at beat 0 with beat 1 on sample 0; stop freezes the position
  (`beatsPerSample` 0, no beats). Tap: 2–4 taps rolling average, 2 s timeout (settable),
  clamp 20–300; the run's first tap becomes the nearest bar line and each tap since the next
  beat. `alignBeatOne` jumps to the next bar line. Phase jumps bump `generation`.
- `Engine` owns the clock: drains the queue at the top of `process()` (also while off),
  advances per chunk, passes the context through `RenderPlan::process()`. Main-thread setters
  `setBpm`, `setBeatsPerBar`, `setSwing`, `tapTempo`, `setPlaying`, `togglePlaying`,
  `alignBeatOne`; `getTempoSnapshot()` (relaxed atomics, like `getAnalysis()`). The clock
  survives recompiles; power off pauses it; `prepare()` resets the position, keeps the tempo.
- `NodeRunner` advances a `TempoClock` per block (`runner.tempoClock`, `runner.lastTempo`).
- `tubarig-render --bpm N` (the full-chain render in `just rtsan` uses 137) and
  `--drift-test` (`cli/DriftTest.cpp`); `just drift-test` (optimised rtsan tree).

**Gates.** `just test` (+12: subdivision table at 60/120/137 BPM in 3/4 and 4/4 and the
choices string; beat/bar starts equal the analytic ones at 44.1/48/96 kHz × 97.3/137/300 BPM ×
blocks 1/7/64/333/2048; continuity across tempo changes; no double beat when the tempo jumps
60↔300 every 7 samples; stop/play/toggle; align; taps (average, rolling window, timeout,
alignment, clamp); snapshot; the Engine's queue, recompile survival, power off, prepare;
NodeRunner). `just drift-test` PASS: worst drift 1e-9 samples/min, worst error 5e-9 samples,
32 220 beat starts checked, 0 wrong; through the Engine 3e-9 samples after 5 min.
`just rtsan` clean. `just swap-test` PASS (swap and edit at 32/64/128).

**Try.** `./build-rtsan/tubarig-render --drift-test`; renders now print their tempo
(`--bpm 137`).

**Gotchas for next session.**
- While stopped, `beatsPerSample` is 0 and the position is frozen: a synced block that should
  keep moving while stopped must use `bpm` itself. Outside the engine `noTempo` has
  `beatsPerSample` 0 while playing: use `TempoContext::beatsPerSampleAt (sampleRate)`.
- Only the first beat/bar start in a chunk is reported (one per chunk is guaranteed up to
  ~8800-sample chunks at 300 BPM; maxBlock is far below).
- UI taps go through the queue, so they land on the next device block start (≤ 1.3 ms
  late at 64). 8c's binding taps will apply on the audio thread directly.
- `setLinkEnabled` only sets the snapshot flag until 8f. Bindings don't see the tempo yet (8c).
- Changing beatsPerBar keeps the beat position, so the bar phase may jump.

## 8b. Tempo toolbar & Performance v2 — 2026-12-06

**Built.**
- `app/ui/TransportBar` in the toolbar (after Learn): **Play/Stop** (`Engine::togglePlaying`), the
  **BPM** readout (drag up/down: 0.5 BPM per pixel, shift = 0.1; double-click types a value
  with `InPlaceTextEditor`; 20–300), **Tap** (also the **T** key: `MainComponent::keyDown`
  receives it when the focused view doesn't take it), a **time signature** menu (2/4 3/4 4/4 5/4
  6/4 7/4 → `beatsPerBar` 2–7) and one cell per beat of the bar (current beat filled, beat 1 red,
  nothing lit while stopped). All read `Engine::getTempoSnapshot()` at 60 Hz; colours from
  `theme::colors`, so both themes work.
- **Performance schemaVersion 2**: `"tempo": { bpm, beatsPerBar, swing, linkEnabled }` inside
  `"performance"`. `TempoDefaults` lives in `engine/core/Tempo.h`. `perf_v1_to_v2.cpp` +
  `PerformanceMigrations.h/.cpp` give a v1 file the defaults (120 BPM, 4/4, 0, off); the five factory
  presets stay v1 on disk on purpose. Loading clamps out-of-range values.
- `Engine::applyTempoDefaults()` / `captureTempoDefaults()` / `setLinkEnabled()`. `RigSession`
  applies a loaded Performance's tempo and saves the engine's current tempo. When Link is
  enabled with ≥ 1 peer the saved BPM is skipped (the rest still applies).

**Gates.** `just test` (+3: v1 migrates to v2 with the defaults and saves as v2; v2 tempo
round-trips byte for byte in memory and via a file, wild values clamp; the engine applies and
captures tempo defaults), `just drift-test` PASS, `just rtsan` clean, `just swap-test` PASS
(swap and edit at 32/64/128), `just canvas-fps` 60.0 fps (paint 0.93 ms). Not seen in the app (no
screenshot taken): the strip's layout and look in both themes, the drag, the menu and the T key.

**Try.** `just run`: drag the BPM number up and down; double-click it, type 90, Return; press
Tap four times (or T); pick 3/4 from the menu: the cells change and beat 1 stays red; Stop
freezes the cells, Play restarts at beat 1. View: perform, Load perf... → any factory preset:
the tempo returns to 120 BPM 4/4 (v1 files carry the defaults). Save perf... after setting 100
BPM, then load another preset and reload yours: 100 BPM comes back.

**Gotchas for next session.**
- The Link skip can't be exercised yet: `linkPeers` is always 0 until 8f (the test covers Link
  enabled alone). 8f must publish the peer count into the snapshot.
- Loading any preset (even v1) resets the tempo to the file's; there's no "keep my tempo" option.
- With `--no-audio` the engine never drains its command queue, so the strip doesn't change.
- The toolbar's status text shrinks by 416 px; a narrow window truncates it.
- The menu offers only x/4 signatures (6/4 and 7/4 instead of 6/8 and 7/8, at the human's
  request); a beat is always a quarter note.

## 8c. Tempo binding blocks & Engine Input — 2026-12-06

**Built.**
- `TickContext` gains `tempo` (the clock over the whole device block, `TempoClock::peek (n)`),
  `analysis` (the previous device block's 7b analysis; `onset` set if any chunk had one),
  `tempoSink` (`TempoCommandSink`, fixed 32), `time` (s since `prepare()`) and `samples`.
  `BindingProgram::tick` takes them as a `BindingEnvironment` (defaults = no engine). The Engine
  applies the sink's commands to its clock right after the tick, before the chunk loop, so a
  tap or transport trigger takes effect on **sample 0 of the same block**.
- `TempoClock::peek (n)` (advance without moving) and `setBeatPosition (beat)` (a phase jump;
  new `TempoCommand::Type::setBeatPosition`).
- Six blocks (`engine/bindings/blocks/TempoBindingBlocks`, palette section **Tempo**):
  - **EngineInput**: `signal` tempo | beat_phase | bar_phase | beat | bar | playing | envelope |
    is_playing | pitch_hz | pitch_conf | onset. Outlets `value` and `trigger` (port types are
    fixed per block type, so one outlet couldn't be both): beat/bar/onset fire, beat_phase and
    bar_phase fire on each beat/bar, the gates (playing, is_playing) fire on their rising edge.
    `envelope` is the tuba level over −60..0 dBFS → 0..1 (as LFO env_scale).
  - **TapTempo**: `tap` → `bpm`, `tapped`; `round_bpm`, `timeout_s` 2, `max_taps` 4 (2–16). Its
    own tap history (so its settings apply), then `setBpm` + `setBeatPosition`: the run's first
    tap is the nearest bar line, each tap since the next beat (as the toolbar's Tap).
  - **Subdivision**: `index` → `ms`, `hz`, `beats`, `subdiv` (the full-table index, for 8d's
    synced params); `table` all | straight | dotted | triplet | quintuplet, `offset`; clamps.
  - **Clock**: `reset` → `beat_phase`, `bar_phase`, `beat`, `bar`, `subdiv` triggers; `subdiv`
    (default 1/8), `swing` 0–100 % (every second note late by swing × 2/3 of a note: 50 % =
    triplet). A trigger fires on the tick whose block holds the event's first sample (the
    clock's tie rule); contiguous ticks share their boundary, so nothing is missed or doubled.
    `reset` makes that block beat 0 until the next reset or transport jump.
  - **ControlLFO**: `reset` → `value` 0..1; `sync` free | sync, `sync_mode` off | lock | cycle
    (rate~, §1.4.1), `rate_hz`, `subdiv` (1/4), `shape` sine | tri | saw_up | saw_down | square,
    `phase`. Synced phase = beat position / subdiv length + an offset that only off/cycle keep
    after a subdiv change (no accumulation); cycle clears it on the first block starting at or
    after the next bar line.
  - **Transport** (sink): `action` tap | play | stop | toggle_play | align_beat_1.
- Choice settings can default to something other than their first choice (`SettingSpec::defText`,
  `defaultChoice()`; used by the settings panel and box labels). `BindingBlockInfo::group`
  names a palette section; the right-click Add menu puts named groups in submenus.

**Gates.** `just test` (+10 `TempoBindings`: registry/defaults/refusals; EngineInput on tempo
and analysis; TapTempo exact 100 BPM, 99.778 vs rounded 100, max_taps 2 vs 4, timeout, beat 3 on
sample 0 of the 4th tap and bar 1 one beat later; Subdivision all five tables with offsets and
clamping; Clock beat/bar/swung-1/8 triggers matched one-to-one to the analytic first samples at
44.1/48/96 kHz × blocks 1/7/64/333/2048 × swing 0/50 % at 137 BPM; Clock phases, reset and a
mid-run recompile; ControlLFO locked through a tempo change, then off/lock/cycle on a live
1/4 → 1/8 change; free LFO, shapes, reset, phase survives recompile, synced holds while stopped;
Transport actions on sample 0; all six through `Engine::process`: taps → 100 BPM, Subdivision →
delay time 250 → 300 ms, ControlLFO → gain, EngineInput pitch 55 Hz, Transport stops on the
pressing block's sample 0), `just drift-test` PASS, `just rtsan` clean (the Engine test ticks all
six under RTSan), `just swap-test` PASS (32/64/128), `just canvas-fps` 60.1 fps (paint 0.93 ms).
Not seen in the app: the Tempo palette section, the Add submenu and the settings panel defaults.

**Try.** `just run`, **View: bindings**. From **Tempo**: drop a **Subdivision** (table
straight, offset 5 = 1/8) and wire `ms` into a Target on `delay.time_ms` (absolute): the echo
follows the toolbar BPM. Drop **Button a** → **TapTempo** and tap A in time: the BPM readout
and the beat cells follow. **Button x** → **Transport** (toggle_play) starts/stops the clock.
**ControlLFO** (sync, 1/8, saw_down) → Scale → Target `gain.gain_db` for a synced pump.

**Gotchas for next session.**
- The bindings see the clock *before* their own commands: on the tapping tick TapTempo's `bpm`
  outlet shows the new tempo, but every other block still sees the old one until the next tick.
- Analysis signals are one device block late (the bindings run before the block's audio).
- Triggers are once per tick: notes shorter than a device block (e.g. 1/32 at 300 BPM with
  2048-sample blocks) coalesce.
- Synced ControlLFO and Clock phases freeze while the transport is stopped. The Clock's swing
  is its own setting; the engine's `swing` (TempoContext) is still unused.
- A Button → Transport/TapTempo press needs a released tick between presses (Button's press
  trigger is edge-detected), which matters in tests that press on consecutive blocks.
- 8d reuses ControlLFO's sync_mode logic for LFO Classic via `engine/dsp/TempoSync.h`; move it
  there rather than duplicating.

## 8d. Synced LFO, Tremolo & bar-locked effects — 2026-12-06

**Built.**
- `engine/dsp/TempoSync.h`:
  - `BeatTracker`: a block's beat position per sample. While the transport runs it is the
    clock's (`beatAtBlockStart + i × beatsPerSample`, never accumulated). While stopped, or
    outside the engine, it runs on at the tempo from where it was, so tempo-locked motion
    never freezes. When the clock runs again, the clock's position takes over (a jump).
  - `SyncedPhase`: Max `rate~` sync modes (§1.4.1). Cycle position = (beat − origin) / L + delta.
    - Off keeps the phase on a live subdiv change.
    - Lock jumps in phase at once.
    - Cycle jumps in phase on the bar line's own sample.
    - `restart (beat)` makes that beat phase 0 (retriggers stay tempo-locked).
    - A transport jump (generation) re-anchors at beat 0.
  - `rateHz()` and the role-tagged param specs `syncParam()` (Free|Sync, default Free),
    `subdivParam()` and `syncModeParam()`.
  - The 8c ControlLFO binding now uses `SyncedPhase` (same behaviour, its tests unchanged).
- `StereoFxBlock` and `ResonatorBlock` (so DriveFxBlock) expose `beat`, `barPhase` and `beats`
  per (base-rate) sample.
- **LFO Classic**:
  - New `sync`, `subdiv` (default 1/4), `sync_mode` (Off|Lock|Cycle, default Off).
  - Retrigger gains Bar and Beat: they restart on the clock's lines, synced or free.
  - Synced S&H draws a new value on each cycle.
- **Tremolo** (all three variants): `sync` + `subdiv` (default 1/8), shared `TremoloSync`.
  Synced, the LFO's peak (full level) sits on the grid; a subdiv change keeps the phase.
- **Bar-locked ports now on the engine tempo** (the internal 2 s bars are gone):
  - Sideband growl's bar morph, Buchla 259's wobble and Liquid's swell use `barPhase`.
  - VPS orbit uses the continuous `beat / beatsPerBar × rate`, so it no longer wraps at 4 bars.
  - Quadrature Chebyshev's spin integrates `spin × 2 × beatsPerSample / beatsPerBar`.
- **Barberpole comb**: `sync` + `subdiv` (default 1/2 = its 1 Hz at 120 BPM). Synced, only
  the shift's rate is synced, in Rate's sign; the SSB phase stays integrated.
- **Reese**: `sync` + `subdiv` (default 4 bar ≈ its 0.12 Hz). Synced, the motion LFO is
  phase-locked to the beat (Off mode).
- Kept free-Hz: Chorus, Flanger, Allpass Phaser and the PSOLA micro-drifts (§7 #3).
- Fixture `tempo_sync.tubarig.json`, rendered by `just rtsan` at `--bpm 137`:
  - Tremolo 1/8 → Filter SVF, with an LFO on its cutoff (1/8, Cycle, Bar retrigger);
  - → Barberpole comb (1 bar) → Reese (1 bar) → Sideband growl → Liquid.
- `just drift-test` adds synced LFO Classic and Tremolo Classic (1/4) at 3 rates × 6 block
  sizes for 5 minutes each. Every quarter-beat crossing of 0.5 is checked against the
  analytic time.

**Gates.**
- `just test`: +7 `TempoSync` tests.
  - `SyncedPhase`'s three modes and its restarts.
  - The LFO at 137 BPM 1/8 wraps on the grid (±0.05 sample after the smoother's constant lag)
    at 44.1/48/96 kHz × blocks 1/7/64/333/2048.
  - Off/Lock/Cycle on a live 1/4 → 1/8 change: the raw phase matches each mode's expectation
    within 0.015, and Off and Cycle don't jump.
  - Bar and Beat retriggers.
  - Synced Tremolo: full level on every beat and silence half way at 137 BPM. In all three
    variants, 1/4 at 120 BPM = 1/8 at 60 BPM (and ≠ 1/8 at 120).
  - The 5 bar-locked ports, Barberpole comb and Reese: a 2 s bar at 60 BPM 2/4 = 120 BPM 4/4 =
    180 BPM 6/4, so the rate scales with BPM; a 4 s bar (60 BPM 4/4) differs.
  - With Free (the default), LFO, Tremolos, Barberpole comb and Reese don't change with the tempo.
  - Conformance passes for every modified block (new params at min/max included).
- `just drift-test` PASS: synced LFO worst drift 1.2e-4 samples/min, Tremolo 3.4e-5
  (interpolation noise), 11 133 crossings each.
- `just rtsan` clean. `just swap-test` PASS (32/64/128).
- **Prior 120 BPM output**, checked with a render before and after on the F-major fixture:
  - Quadrature Chebyshev is bit-identical.
  - Sideband growl, VPS orbit, Buchla 259 and Liquid differ by −92 / −71 / −67 / −80 dB residual.
  - The cause: the old counters stepped before use, a 1–2-sample phase lead. With the phase
    shifted back by one sample, growl and VPS match to −156 / −134 dB.
- Not heard yet.

**Try.** `just run`, then:
- Drop an **LFO** onto a Filter's orange inlet, Sync: Sync, Subdivision 1/8: the wobble locks
  to the toolbar BPM. Drag the BPM and it follows.
- Switch Subdivision 1/8 ↔ 1/16 while playing, in each Sync mode:
  - Off: smooth, but drifts off the grid;
  - Lock: jumps onto the grid;
  - Cycle: lands back on the grid at the next bar.
- **Tremolo** Sync on (1/8): the pulses fall on the beat cells.
- Load `tests/fixtures/rigs/tempo_sync.tubarig.json` and change the tempo: everything moves
  with it, including Liquid's swell and the growl's morph.

**Gotchas for next session.**
- Synced blocks keep moving at the tempo while the transport is stopped, unlike the 8c
  ControlLFO/Clock bindings, which hold. On Play the clock restarts at beat 0, and synced
  phases jump to it. The LFO's 1.5 ms smoother covers the jump; a tremolo can step there.
- Switching Sync Free ↔ Sync jumps the phase (no crossfade), and so does Lock mode.
- `sync`/`subdiv` read `getParam` once per block (integer params, not smoothed).
- Barberpole comb's synced rate is frequency-only: its SSB shift has no beat phase to lock.
- 8e reuses `tempo::syncParam()`/`subdivParam()` and `rateHz()` for the Delay variants
  (roles `sync`, `subdiv`).

## 8e. Synced Delay & Stutter — 2026-12-06

**Built.**
- **Delay sync, all five variants** (Digital, BBD, Reverse, Freq-shift spiral, Dub): role-tagged
  `sync` (Free|Sync, default Free) + `subdiv` (default 1/4), appended after the existing params.
  - Synced, the time is `subdivisionMs` at the engine tempo, clamped to the variant's range. Tempo
    and subdiv changes glide through each variant's own time glide (Repitch only, §7 #2).
  - Buffers now 4 s on Digital, Dub, Reverse (8 s: two slices) and Freq-shift spiral, so 1 bar
    works down to 60 BPM. The Time knobs keep their old ranges. BBD clamps to its 600 ms.
  - `tailEstimateSeconds()` uses the synced period at the last tempo the block ran at
    (`tempo::TempoMemo`, relaxed atomics, since the compile thread reads it).
  - Every variant now starts at its time after `reset()` instead of gliding in from the prepare value
    (identical for Free).
  - Shared code: `tempo::syncedMs()` and `TempoMemo` (`TempoSync.h`); `EchoBlock::echoMs()` /
    `echoMsNow()` and `syncParamIndex()` for the 7m variants.
- **Stutter** (`engine/blocks/Delay/StutterBlock`, Time & space, ring-out; written for TubaRig):
  - Records all the time into a preallocated stereo ring (≥ 2 × (4 s + margins)).
  - `active` on: the slice of `subdiv` that *ends* at the capture point repeats from there, one
    repeat per subdiv on the beat grid. `quantize` Immediate (engage point), Subdiv or Beat (next line).
  - While held the ring stops recording once the slice and a 40 ms margin are in, so nothing
    overwrites it. It records again on release.
  - Each repeat is a voice reading the slice at a sub-sample position derived from the beat
    position, so repeats stay locked to the TempoContext (no accumulation).
  - Repeats meet in 5 ms raised-cosine unity-sum crossfades. The outgoing repeat plays on into the
    audio that followed the slice, so a constant-tempo repeat is seamless. The dry fades out over
    the same 5 ms as the first repeat fades in.
  - Latched per repeat (never clicks): `reverse`, the length (`subdiv`), the rate (× `accel`,
    0.5–2×, per repeat, clamped 0.25–4×: a pitch ramp), the level (× `decay` per repeat: 100 %
    holds, 0 % plays one repeat) and the pan (`autopan` alternates L/R). Content that runs out (fast
    rates, slices > 4 s) fades over 5 ms and leaves silence until the next repeat.
  - `gate` (10–100 %) shuts each repeat after that share (5 ms fade). `mix` (default 100 %) blends
    the repeats with the dry while held.
  - Release: the playing repeat finishes on its grid line, with the dry back at once. Bypass counts
    as a release (so a ring-out bypass ends). The tail estimate is the rest of one repeat, so a
    deleted Stutter (ghost) plays ~1.5 repeats, then fades.
- `tubarig-render --bindings FILE` (bindings ticked every block, idle pad).
- Fixtures: `stutter.tubarig.json` (Stutter 1/16, gate 75 %, decay 85 %, autopan 60 % → synced
  Digital 1/4. → synced Dub 1 bar) with `bindings/stutter_bars.tubabind.json` (Clock bar →
  Toggle → `stutter.active`: engages every other bar). Rendered by `just rtsan` at 137 BPM.
- **Swap-test ring-out section fixed:** it used the F-major fixture's first 1.5 s, which is room noise
  (−80..−95 dBFS; the first note is at 3.2 s). So every ring-out case measured near-silence (and the
  new Stutter case retired on silence). It now uses 3.0–4.5 s. All cases pass with real tails (soft
  = no-swap ratio within 0.2 dB; hard swaps −40 dB). New case: delete a held Stutter (engaged on the
  tuba by a param change, then deleted).

**Gates.**
- `just test`: +15 tests (`SyncedDelay.*`, `Stutter.*`), + conformance for Stutter (the five Delay
  variants' new params are covered by their existing conformance runs).
  - At 120 BPM 1/8 every synced variant is sample for sample its free self at 250 ms.
  - Digital, Dub, Spiral echoes land on 1/4 and 1/8 at 137 BPM and 1 bar at 60 BPM (4 s) within 1 sample.
  - BBD at 1/8 arrives on time (±10 ms), and 1/2 at 137 BPM clamps to 600 ms.
  - A tempo change settles on the new time. Tail estimates follow the tempo. All five survive
    44.1/48/96 × blocks 1/7/333/2048 at 4 bar (clamped).
  - Stutter: repeats on the grid at 137 BPM (< 0.05 sample); Immediate repeats the last slice;
    reverse flips it; gate 50 % is silent in each repeat's second half; decay 50 % halves each
    repeat; accel 2× halves the content offset per repeat; autopan alternates hard L/R; release plays
    to the grid line, then exact silence, within the tail estimate. Engage, crossfades, a
    reverse/subdiv change and release on a running 110 Hz sine stay within 6× the dry's second difference.
- `just drift-test` PASS: synced Delay Digital worst drift 3e-10 samples/min (error 1e-7), Stutter
  6e-9 samples/min (error 3e-8), ~11 100 echoes each, 3 rates × 6 block sizes × 3 tempos.
- `just rtsan` clean (stutter render included). `just swap-test` PASS (32/64/128, run twice).
- Not run: `just canvas-fps` (no UI change beyond the palette entry). Not heard yet.

**Try.** `just run`.
- Select the Delay box, set **Sync: Sync**, Subdivision 1/4. — the echoes follow the toolbar BPM; drag
  the BPM and the time glides with it. Switch the variant (Dub, Spiral, BBD, Reverse): sync and
  subdivision carry over.
- Drop a **Stutter** (Time & space) after Input. Play, click **Active**: on the next 1/8 line the
  last 1/8 repeats in time; click again to release. Try Quantize Immediate, Reverse, Gate 50 %,
  Accel 1.5 (rising), Decay 70 % (fading roll), Autopan 100 %.
- Bind it: View: bindings, Learn a Button → **Target** `stutter.active` (absolute) for
  hold-to-stutter, or Button → Toggle → Target to latch.
- Offline: `just rtsan` writes `build-rtsan/render-stutter.wav` (stutters every other bar).

**Gotchas for next session.**
- Stutter's `subdiv` change while held applies at the next repeat. A longer repeat than the
  captured slice plays the slice then silence; switching to a longer note off its grid line drifts
  off that grid (still on the shorter one).
- The engage/release is block-rate (the param is read once per block), so Immediate captures at
  the block start. Bindings are block-rate too.
- A Stutter held with decay 100 % never goes quiet. If deleted, its ghost retires by the
  time cap (1.5 repeats + 500 ms fade). If bypassed, it releases.
- Re-engaging right after a release can capture across the ring's gap (it doesn't record while held).
- Digital's `snapTime` happens in `reset()`: a bypass fade-back starts at the current time.
- The tail estimates read the tempo of the last processed block; a node that hasn't run yet
  assumes 120 BPM 4/4.
- Next: 8f (Ableton Link).

## 8f. Ableton Link — 2026-12-06

**Built.**
- **CMake:** `option (TUBARIG_ENABLE_LINK ... ON)`. Fetches `Ableton/link` at tag `Link-4.1.1`
  (shallow, its Asio submodule only; never `add_subdirectory`'d) and builds `Ableton::Link`
  with Link's own `ConfigureAbletonLink()`. It's linked to all three targets, and
  `ableton/` and `asio/` are system-header prefixes. `app/Info.plist` (YUP's plist plus
  `NSLocalNetworkUsageDescription`) is passed as `CUSTOM_PLIST` (YUP_UPSTREAM.md).
- **`engine/tempo/LinkBridge`** wraps `ableton::Link`, with a no-op stub when the option is OFF
  (`LinkBridge::available`).
  - The Engine creates it on the first `setLinkEnabled (true)`. Offline renders and the
    other tests never open a session (tested).
  - Non-audio threads: `setEnabled`, `setStartStopSync`, `getNumPeers` (from Link's peer
    callback), `setOutputLatencyMicros`, `prepare`.
  - Audio thread (`TUBARIG_NONBLOCKING`): `beginBlock (clock, n, leads)` after the UI's tempo
    commands, and `lead (clock, leads)` after the bindings' commands.
  - Each block it captures the session at the host time the block's first sample reaches the
    speakers. That host time is a sample-clock time, pulled slowly toward Link's clock
    (re-based after a > 10 ms jump), plus the output latency.
  - It applies this block's local changes to the captured state, then the clock follows it:
    tempo, beat, and the transport with start/stop sync.
  - Local changes (`Leads`): BPM and tap send tempo; tap, align and setBeatPosition send phase
    (`requestBeatAtTime`); Play/Stop send transport (start/stop sync only).
  - Our beat = Link's beat − an offset of whole bars, so beat 1 is the session's bar line.
    The offset is fixed when Link locks, re-chosen on a metre change, and re-chosen when the
    session's beat count jumps (joining another session).
  - Locking alone sends TubaRig's tempo, phase and transport to the session, so turning Link
    on changes nothing audible. Locking with peers only follows. Locking waits 100 ms after
    an enable: Link resets its session on its own thread, and a commit before that was lost
    (found by the tests).
  - A local Play under Link waits, stopped, for the session's next bar line; then beat 1
    starts on its own sample. Alone it starts on sample 0, as before.
- **No `commitAudioSessionState()` on the audio thread.** It wakes a Link thread with
  `pthread_cond_signal`, which RTSan reports (checked with a probe against Link 4.1.1).
  - Instead, the audio thread sends what it changed (a trivially copyable `Intent`) through
    a lock-free queue to the bridge's commit thread. That thread polls every 1 ms, replays
    the intent on `captureAppSessionState()` and commits with `commitAppSessionState()`.
  - Until the commit lands, the audio thread uses its own modified state, so the clock never
    flips back. The hold has a 250 ms wall-clock safety limit.
  - `captureAudioSessionState()` is RTSan-clean and runs every block.
- **`TempoClock::follow (beat, bpm, rateBpm, run, jumpBeats)`**, which takes the beat from
  outside.
  - Under 2 ms of error: a silent re-anchor (no generation bump, no repeated beat start).
    Under 5e-6 beats: ignored as rounding noise, since Link keeps beats in micro-beats and
    times in whole µs.
  - Larger: a phase jump. It can also start, with a count-in below 0, and stop.
  - It runs at Link's actual rate (whole µs per beat). `setLinkActive()` sets
    `TempoContext::linkActive`.
- **Engine:** `setLinkEnabled` (creates the bridge, prepares it before the audio thread sees
  it), `setLinkStartStopSync` (off by default), `getLinkPeers`, `setOutputLatencyMicros`,
  `getLinkBridge`. `TempoSnapshot::linkPeers` is live.
  - While powered off with Link on, the clock keeps Link's time.
  - `applyTempoDefaults` skips the Performance's BPM *and* its Link setting while Link has
    ≥ 1 peer (RigSession's Load perf goes through it). It is no longer `noexcept`.
- **AudioEngine** passes (buffer + device output latency) / rate in µs on each device start.
- **Toolbar** Link button after the time signature: "Link" while off, "Link (N)" while on with
  N peers (0 = alone), and a blue bar under it while on. Hidden when Link isn't built.
  `TransportBar::preferredWidth` 400 → 472.

**Gates.**
- `just test`: +8 `Link.*` tests (PresetTests' Link-alone case moved here).
  - Never created unless enabled.
  - Enable/disable: the clock is free-running again from where it was, with no jump.
  - Locking alone at 44.1/48/96 kHz × blocks 1/7/64/333/2048 for 6 s at 97.3 BPM:
    continuous within 1e-5 beats block to block; within 1e-4 of an unlinked clock; no
    generation bumps; every beat start within 1 sample of the unlinked clock's.
  - Tempo round trip: a local 133 reaches the session and never flips back meanwhile. A
    peer's 88 arrives without a phase jump. A tap run sets 100 in both.
  - Start/stop sync: a peer's stop and start (beat 0 on its own sample); a local stop and play.
  - Without sync the transport stays local and the tempo still follows.
  - Through the Engine: UI BPM reaches the session. A Performance's BPM applies alone, and is
    skipped with a peer (`setPeerCountOverride`), where the Link setting also stays.
  - Link tests wait 600 ms for discovery and skip if another Link app is on the network, so
    they never retune a real session. (They are not skipped here.)
- `just rtsan`: clean, including `Link.RealtimeSafeWithLiveLink`, under RTSan's
  nonblocking `Engine::process`. It runs 3000 blocks with a live, enabled `ableton::Link`,
  real host time, start/stop sync, every UI lead (BPM, taps, Play/Stop, align, metre
  changes), and session edits from another thread meanwhile.
- `just drift-test` PASS (Link off: unchanged). `just swap-test` PASS (32/64/128).
- `just canvas-fps` 60.0 fps (paint 0.95 ms).
- Seen in the app: the Link button in the toolbar.
- **Human gate passed (2026-12-07):** the human checked Link with Live; it works very well.

**Try.** `just run`, then click **Link**: it reads "Link (0)", underlined.
- Open Ableton Live (or any Link app) with Link on, on this Mac or the LAN. The button reads
  "Link (1)" and TubaRig takes Live's tempo; the beat cells line up with Live's bar.
- Drag the BPM or tap in TubaRig: Live follows. Change Live's tempo: TubaRig follows.
- A synced Delay or Tremolo stays on Live's grid.
- Press Stop, then Play in TubaRig: it waits for the session's next bar, then starts on beat 1.
- Load a Performance while Live is connected: the tempo stays Live's.

**Gotchas for next session.**
- Start/stop sync is off by default and there is no UI for it yet (UX pass);
  `Engine::setLinkStartStopSync (true)` turns it on.
- A local commit reaches peers ~1 ms after the block it was made in (the commit thread).
  The local audio is right from sample 0.
- During a count-in under Link the clock reports stopped, so the toolbar shows "Play".
- Link's beat length is whole microseconds, so a linked clock runs ~1e-6 slower or faster
  than its nominal BPM (7.6e-7 at 97.3). The drift gate covers the internal clock only.
- The toolbar's status text has 72 px less; at the default window width it's squeezed to
  nothing (widen the window).
- Turning Link on alone sends TubaRig's tempo to a new session. Link merges sessions on
  discovery, so it shouldn't retune an existing band session, but this hasn't been tried
  with Live yet.
- The first Xcode build after adding Link failed to link (stale glob); building again worked.
- Next: 8g (Monitor bus & Metronome).

## 8g. Monitor bus & Metronome — 2026-12-06

**Built.**
- **Monitor bus:** `DeviceIO::monitor`, a stereo `ChannelBuffer` owned by the Engine
  (allocated in `prepare()`), cleared every chunk and handed to every block. After
  `RenderPlan::process()` the Engine sums it into device outputs `[first, first + 1]` when
  routed (`Engine::setMonitorOutput (first)`, default −1 = muted) and both exist, through a
  20 ms-smoothed level trim (`setMonitorLevelDb`). It's summed before the power fade, so power
  off fades the click too. Blocks fading in or out on a swap write it through a plan scratch
  buffer (`RenderPlan::monitorScratch`) with their swap envelope applied, so deleting a
  Metronome mid-click fades it (instant policy, 5 ms) like any output.
- **Audio settings** (`app/ui/AudioSettingsWindow`, replaces YUP's stock window): YUP's device
  panel, plus a Monitor section: **Outputs** Auto | Off | 3–4 | 5–6 …, the opt-in **Route
  monitor to main 1–2** (on = FOH hears the click; the status line turns red), **Level**
  (drag, shift = fine, double-click = 0 dB; −40..+12 dB) and a "Now: …" line with the
  resolved routing or why it is muted. `AudioEngine::MonitorSettings`, saved as a
  `TUBARIG_MONITOR` child of `audio-device.xml` (never in a rig or performance).
  - Auto = outputs 3–4 when the device has ≥ 4 outputs, **muted** on a 2-output device
    (PLAN_TEMPO §7 #1).
  - The device opens with outputs 1–2 only (`initialise (1, 2)`), so on first open, a device
    change or a setting change, AudioEngine switches the pair's outputs on in the device setup.
    An output the user switches off afterwards in the panel just mutes the monitor (no fight).
  - Engine indices are into the callback's packed active outputs (counted from the active mask).
- **Performance** palette section (`blockCategories[9]`).
- **Metronome** (`engine/blocks/Performance/MetronomeBlock`, no ports, instant): synthesized
  clicks on the monitor bus only, never the mains.
  - Accent on beat 1 (a fifth above Tone, `accent_db` louder), beats 2..N at `tone_hz`, and
    `subdiv_click` Off | 1/8 | 1/8T | 1/16: a softer (−12 dB), shorter tick an octave up.
  - Each click: sine + an inharmonic 2.76× partial (woodblock) + a high-passed noise burst,
    0.3 ms raised-cosine attack, 12 ms decay (6 ms for ticks), a smooth taper to exact zero.
  - Each grid line's exact fractional sample time comes from `beatAtBlockStart + i ×
    beatsPerSample` (re-found after a transport jump, tap/align or a subdivision change); the
    tone and envelope are evaluated from that fractional start, so clicks never drift.
  - Clicks only while the transport plays (Play restarts with beat 1 on sample 0). `active`
    off stops new clicks (the ringing one finishes); bypass also fades the level over 20 ms.
    Level = `level_db` (−60..0, default −6) + trim_out, smoothed. The box's output meter shows
    the click.
- `tubarig-render --monitor` routes the monitor bus to outputs 1–2 (as the opt-in does), so the
  rendered file has the clicks. Fixture `metronome.tubarig.json` (Input → Gain → Output and a
  Metronome with 1/8 ticks), rendered by `just rtsan` at 137 BPM.
- `NodeRunner` gives blocks a monitor bus (`monitorOut`, `monitorRight`).

**Gates.**
- `just test`: +5 `Metronome.*` tests, + `Catalog` (Performance section).
  - Monitor routed to outputs 3–4: the mains are **bit-identical** to the same rig without a
    Metronome, and the clicks are on 3–4 only (4 beats in 2 s). Muted by default: nothing but
    the mains. Routed past a 2-output device's channels: muted. Routed to main 1–2 at −6 dB:
    mains = rig + 0.501 × monitor (< 1e-5).
  - Beat 1 is louder than beat 2 by `accent_db` (0/6/12) within 1 dB; the same click at accent
    6 vs 0 is exactly 6 dB (±0.01); beat 2 peaks at `level_db` (±1.5 dB); L = R.
  - Every grid line (beats, 1/8, 1/8T, 1/16 at 137 BPM in 3/4) at 44.1/48/96 kHz × blocks
    1/7/64/333/2048: the click's first nonzero sample is within (0, 1] sample after the
    line's exact fractional time, none missing or extra; accent > beat; ticks −12 dB (±1.5).
  - Silent while stopped (Play: first click at sample ≤ 1), inactive or bypassed; turned off
    mid-click, that click finishes and no more follow.
  - Deleting a Metronome mid-click through the engine fades the click over 5 ms, no step.
- `just drift-test` PASS. Metronome (beats + 1/8 at 3 rates × 6 block sizes × 3 tempos, 5 min):
  worst 0.034 samples/min, worst error 0.17 samples (each click's energy centroid against its
  analytic time, relative to the first click of its kind), 22 254 clicks. The residual is the
  noise burst (generated on the sample grid), not drift.
- `just rtsan` clean (metronome render included). `just swap-test` PASS (swap and edit at
  32/64/128). `just canvas-fps` 60.1 fps (paint 0.97 ms).
- Not heard yet; the new Audio settings section not looked at by the human.

**Try.** `just run`, click **Audio...**: under the device panel, **Monitor bus (Metronome)**
reads "Now: outputs 3-4" on the MADIface. Drop a **Metronome** (Performance section) anywhere
on the canvas (no cords). With headphones on outputs 3–4 you hear the click; the PA outputs
(1–2) don't. Set Subdivision 1/8 for ticks, Accent up for a stronger beat 1, Tone to taste.
Drag the BPM or tap: the click follows. On a 2-output interface it says "muted"; turn on
**Route monitor to main 1-2** to hear it there (the line turns red: the audience hears it too).

**Gotchas for next session.**
- The first app launch after 8g switched the MADIface's outputs 3–4 on in `audio-device.xml`
  (`audioDeviceOutChans="1111"`); that's the Auto default. Switching them off in the panel
  mutes the monitor; changing the Monitor setting turns them on again.
- The engine's monitor index is into the callback's packed active outputs; AudioEngine maps
  hardware channels to it. The Output block's `first_channel` still assumes outputs 1..N are all
  active (unchanged).
- The Metronome has no swing (TempoContext::swing is unused) and clicks only while playing,
  unlike the 8d synced effects, which run on while stopped.
- A block writing the monitor gets its swap fade there only for `outEnv` (crossfade/instant
  policies); a ring-out block's ghost retire fade isn't applied to monitor writes (none do yet).
- The Looper (8h) and Drum Sampler (8i) go in the Performance section.
- Next: 8h (Looper).

## 8g2. Monitor routing through cords — 2026-12-06

Refactor of 8g at the human's request: no hidden monitor bus; monitor feeds are normal Rig
cords into an `Output` block on the monitor pair. PLAN_TEMPO §1.7, §4 8g and §7 #1 updated.

**Changed.**
- **Removed:** `DeviceIO::monitor`, `RenderPlan::monitorScratch`, `Engine::setMonitorOutput` /
  `setMonitorLevelDb`, `AudioEngine::MonitorSettings` (`TUBARIG_MONITOR` in
  `audio-device.xml`), `tubarig-render --monitor`, `NodeRunner`'s monitor bus and
  `AudioSettingsWindow` (back to YUP's stock `AudioDeviceManagerWindow`). The engine, render
  plan and CLI main are as before 8g.
- **Metronome** has a mono audio outlet `out`: wire it to an `Output` on the monitor pair (or a
  Mixer, or effects). Unwired, it's silent. Clicks, params, timing and drift are unchanged;
  trim_out and bypass are now EffectNode's (bypassed = silence after a 30 ms fade).
- **Output pairs.** The Inspector shows an `Output`'s `first_channel` as a menu of the device's
  pairs (`1-2`, `3-4`, … plus the channel names when they say more than the number; `1-2` to
  `15-16` without a device). The value is still 0, 2, 4, …, so old rigs load unchanged; an odd
  value from a file shows as its pair, marked "not on this device" in the menu. Output boxes
  read `Output 1-2`, `Output 3-4`, … on the canvas.
- **Hardware channel numbers.** The engine now gets hardware-numbered channels: `AudioEngine`
  maps the callback's packed active channels (built in `audioDeviceAboutToStart`), and inactive
  channels are null (an Input reads silence, an Output sends nowhere). Before, an Output on
  3–4 with outputs 1, 2, 5, 6 active would have played on 5–6.
- **Needed outputs switched on.** The main window passes the rig's Output pairs
  (`RigSession::getOutputFirstChannels()`) to `AudioEngine::requireOutputPairs()` whenever the
  rig changes; pairs the device has but hasn't switched on are added to the device setup. It's
  redone when a new device opens, not on other Audio settings changes, so switching an output off
  in the panel sticks (until the rig or device changes).
- `tubarig-render` writes as many channels as the rig's Outputs reach (the metronome fixture,
  Metronome → `Output 3-4`, renders a 4-channel file with the clicks on 3–4).
- Conformance covers sources (no inputs, an audio outlet): the Metronome passes rates/blocks and
  parameter extremes, and bypassed it outputs exact silence.

**Gates.** `just test` (Metronome tests rewritten: wired to an `Output 3-4`, outputs 1–2 are
bit-identical to the rig without it and the 4 clicks are on 3–4 only; unwired, silent; on a
2-output device the mains are untouched; wired to the main Output with trim_out −6 dB, mains =
rig + 0.501 × click; accent, exact-fraction subdivisions at 3 rates × 5 block sizes, stopped /
inactive / bypassed, delete mid-click fades; + Metronome conformance), `just drift-test` PASS
(Metronome worst 0.034 samples/min, 0.17 samples), `just rtsan` clean (metronome render: a
4-channel file, clicks on 3–4), `just swap-test` PASS (32/64/128), `just canvas-fps` 60.0 fps
(paint 0.93 ms). Not heard yet.

**Try.** `just run`. Drop a **Metronome** (Performance) and an **Output** next to it; select the
Output and pick **3-4** in the inspector's Device outputs menu (the box now reads `Output 3-4`);
wire Metronome → that Output. Headphones on 3–4 hear the click; the PA on 1–2 doesn't. On a
2-output interface, wire the Metronome to the main Output instead (it's then on purpose).

**Gotchas for next session.**
- Your `audio-device.xml` still has 8g's `TUBARIG_MONITOR` child; it's ignored (delete it or leave it).
- The 8g launch switched the MADIface's outputs 3–4 on; they stay on (now only needed by an
  Output on 3–4).
- An Output box's width at palette-drop time doesn't count its `1-2` sub-label (it's laid out
  right on the next rebuild).
- Not checked in the app: the pair menu, the box labels and outputs switching on by
  themselves (automation clicks don't reach the window).

## UX pass: text that wraps — 2026-12-06

Three notes from the human.

**Built.**
- `app/ui/TextDraw.h` (`text::fillLines`, `fillLine`, `numLines`, `lineHeight`):
  `fillFittedText` wraps at the rect's width and draws every line, even outside the rect.
  These lay the text out top-aligned, show at most N lines placed by the justification, and
  clip to them.
- **Output's Device outputs row** never wraps: the pair name (with the device's channel names)
  is clipped on one line, and the `v` stays at the row's right edge. The menu shows the full names.
- **Inspector rows grow when a parameter name wraps:** a name wider than the label column
  makes its row tall enough for its lines (+ 8 px), with the bar kept at its height and
  centred. Clicks, drags, the pair menu and wheel scrolling follow the row heights
  (`Inspector::rowTops()`, cached per block type).
- **Toolbar status** ("POWER OFF  MADIface Pro 48000 Hz 64 samples  rig: …") wraps to at most
  two lines, then clips (it became a vertical column of letters when squeezed).

**Gates.** `just test` pass, `just canvas-fps` 60.0 fps (paint 1.02 ms). App-only change (engine
untouched), so rtsan/swap/drift not rerun. Seen in the app: the squeezed toolbar status now
stops at two lines. Checked with full-screen control on the MADIface: the Device outputs row
reads `3-4  Phones 3 / Ph v` on one line, its wrapped name ("Device / outputs") gets a taller
row without overlap, and clicking the row opens the menu with the full names.

**Try.** `just run`, select an `Output` on a device with long channel names: one line, clipped.
Select a block with long parameter names (e.g. Compressor Clean, Limiter Clean): wrapped
names get taller rows that don't overlap. Narrow the window: the toolbar status stays within
two lines.

**Gotchas for next session.**
- Use `text::fillLine`/`fillLines` wherever a label must stay in its box; plain
  `fillFittedText` spills downward when it wraps.

## Stutter: jb.stutter port — 2026-12-07

Replaces 8e's Stutter with a port of the human's SousaFX `jb.stutter` (RNBO), written for
TubaRig (GPL-2.0-or-later) from the behavioural spec the human supplied. The RNBO export
(Cycling '74 licence) was only used to cross-check operators and is not in the repo.

**Built** (`engine/blocks/Delay/StutterBlock`, Time & space, ring-out, on `EffectNode`).
- **Two stereo outlets, not summed:** `stutter` (port 0, the wet) and `dry` (port 1): the
  input gated off while the stutter sounds (`dry_mode` Gated, default) or untouched (Thru).
  Wire both into a Mixer or an Output; port 0 alone is wet only.
- **Half-note buffer:** the input is written into a stereo buffer one half note long (6 s
  preallocated: a half note at 20 BPM), restarted on every half-note line. Engaged, the next
  half-note line freezes it. A grain phasor at one cycle per `subdiv` (default 1/8) reads the
  first `subdiv` of the held half note (longer ones read all of it), with RNBO's fast cubic.
- **Latched at the grain wrap:** `active` (the wet fades in/out over 20.8 ms there), `reverse`,
  `subdiv` (with a mute over the window on a change). Bypass releases it.
- **Accel** (−100..+100 %, forced to 0 while idle): quadratic map, +100 % = 35 ms grains (the
  buzz ceiling), −100 % = twice the subdivision (an octave down); `accel_dip` lowers the wet
  while grains are short. 200 ms after it returns to 0 % a PLL (−0.4 tan(π(err − 1))) pulls the
  grains back onto the beat grid.
- **Scatter** (RC-505 style, only at accel 0 %): never freezes; the write restarts 10.67 ms
  after each half-note line (a delay of the half-note phase delta, 50 ms crossfade on toggle),
  so grains re-slice the live input.
- **Staircase:** with positive accel (or its peak, `staircase_latch`), each grain starts a step
  further into the half note, cycling over 8 / 6 / 4 / 5 steps (straight / triplet / dotted /
  quintuplet).
- **Per grain:** trapezoid → cos(π/2 · smoothstep3) window over `window_ms` (ceiling on short
  grains); 48 Hz–12 kHz Chamberlin band-pass (`bandpass`, on by default); equal-power
  smoothstep3 autopan over two grains; `wet_db` −24..+3 dB (unclipped); `offset` moves the
  phases up to 5 % of a bar later.
- All the RNBO sample counts are times (150 ms ramps, 20.8 ms enable, 10 ms slides, 200 ms PLL
  hold, 10.67 ms scatter); phases come from `tempo::BeatTracker` per sample (never accumulated).
- **TubaRig additions:** the dry-mode and band-pass toggles crossfade with an S-curve (20 ms);
  a grain that would read past the half note's end (1 bar etc., or the staircase) fades over
  the window there instead of holding the last sample; the 35 ms map is capped at 1× for very
  short subdivisions at fast tempi; the read uses the exact (fractional) half-note length.
- Touchpoints: `just drift-test` (click at beat 0.5, engaged before beat 1, wet 0 dB, no
  band-pass, `dry` outlet wired), `just swap-test`'s "delete held Stutter" (engaged at 0.9 s,
  no `quantize`), fixture `stutter.tubarig.json` (8e params gone; `dry` → Output, so the render
  plays the dry tuba on odd bars and gated stutter + echoes on even bars).

**Gates.**
- `just test`: 13 `Stutter.*` tests (the 6 `SyncedDelay.*` unchanged) + conformance.
  - Ports/params; idle: wet exactly 0, `dry` = input in both modes.
  - 137 BPM 1/4: a click at beat 0.5 repeats on the grid in 10 grains (centroid ±0.25 sample,
    sum 1 ± 0.01); a click after the freeze never plays; Gated drops it from `dry`.
  - wet_db +3 / −6 dB exact (±0.002); Gated `dry` exactly 0 while held, Thru bit-identical.
  - Engage / release at the wrap (nothing before it; silent 20.8 ms after the wrap after
    release); tail estimate covers it. Reverse and subdiv latched at the wrap; the window
    shape (cos(π/4) at half the window, 8 and 16 ms).
  - Accel +100 %: 28.6 grains/s (35 ms), dip 100 % → 0.163×; −100 %: 440 Hz → 220 Hz.
  - PLL: off the grid while accelerating, back on it (window closed on every beat line) after;
    accel set while idle is ignored.
  - Scatter: a click at beat 2.5 replays 512 samples early in the next two grains, then is
    overwritten; frozen (no replay) with accel or without scatter.
  - Staircase: steps of S/4 · w_sub, cycles of 8/6/4/5 (1/8, 1/8T, 1/8., 1/8Q), latched peak;
    unlatched they vanish at accel 0.
  - Autopan: L² + R² equal to centred at every sample, sides alternate per grain.
  - Band-pass: 20 Hz < −12 dB, 1 kHz flat.
  - Click-free on a 110 Hz sine (both outlets summed): engage, scatter on/off, reverse +
    1/16, autopan, band-pass off, Thru and back, release: within 3× the dry's second difference
    (worst 1.7×).
- `just rtsan` clean (stutter render included).
- `just drift-test` PASS: Stutter worst drift 0.039 samples/min, worst error 0.096 samples
  (the fast cubic's constant bias), 11 103 echoes.
- `just swap-test` PASS (swap and edit at 32/64/128); "delete held Stutter": +11.5 dB after/before,
  same as no swap, no click, the ghost retires.
- Not heard yet; not seen in the app.

**Try.** `just run`, drop a **Stutter** after Input, wire its `stutter` and `dry` outlets both
into the Output (or a Mixer). Click **Active** while playing: the next grain repeats the first
1/8 of the last half note on the grid. Push **Accel** to +100 % (a buzz rising in pitch), −100 %
(an octave down), back to 0 % (it locks back onto the beat). Try Reverse, Autopan 100 %,
Scatter (live re-slicing), and Staircase with Accel up. Offline: `just rtsan` writes
`build-rtsan/render-stutter.wav` (dry on odd bars, stutter + echoes on even bars).

**Gotchas for next session.**
- Port 0 alone is wet only: a rig that cords just `stutter` → Output loses the dry tuba (the
  swap test's simple rig does exactly that).
- Scatter + Reverse: reversed grains over the live buffer cross its write head once per grain
  (a step), as in the source.
- The staircase only moves with positive accel (or its latched peak); the first audible grain
  is step 1 (the counter advances on the wrap that enables it), as in the spec.
- A deleted, engaged Stutter keeps repeating its frozen half note until the ghost's time cap
  (1.5 × (2 × subdiv + 0.1 s), then a 500 ms fade).

## Stutter follow-up: staircase check, rate-independent band-pass — 2026-12-07

From the human's listening notes.

**Checked: Staircase and Stair latch.** They work as in the source, where the staircase depth is
`staircase_amount` x the *upward* accel (RNBO: `accel → clip 0 0.5 → − 0.5 → × −2 → gate →
sig~ | peak`, × `param staircase_amount`; Stair latch is the source's `staircase_enable`, which
picks `peak`). So with Accel at 0 % or below they do nothing, which is what the human heard. To
hear them: Staircase 100 %, push Accel up (live: the grains scan the half note while it's up), or
also Stair latch on, push Accel up once and release it (the grains lock back onto the grid and
keep stepping, 1/8: 25 ms of the half note further per grain at 120 BPM, over 8 grains). New test
`Stutter.StaircaseFollowsAccelHeldUp` (accel +50 % held, unlatched: the furthest step reads
7 × 0.025 × 0.5 of the half note further in).

**Changed: the band-pass is the same at every rate.** The source's Chamberlin SVFs use
sin (2π fc / fs) clamped to 0.99, so its 12 kHz lowpass barely acted at 48 kHz (−0.5 dB at
20 kHz) and was a gentle rolloff at 96 kHz (−3 dB near 18 kHz). Both filters are now TPT SVFs
(`engine/dsp/Svf.h`): a 48 Hz highpass at the source's damping (0.99), and a lowpass fitted to
the source's 96 kHz response (16.75 kHz, damping 0.64: within 0.4 dB of it to 20 kHz at 96 kHz).
At 48 kHz: −0.2 dB at 14 kHz, −4.5 at 18 kHz, −11 at 20 kHz (bilinear warping near Nyquist).

**Gates.** `just test` (`Stutter.BandpassIsTheSameAtEveryRate`: at 44.1/48/96 kHz, 20 Hz
< −12 dB, 1 kHz ±0.3 dB, 14 kHz −0.5 ± 1 dB, 18 kHz −4 ± 2 dB; off: all flat), `just rtsan`,
`just drift-test` PASS (Stutter unchanged: 0.039 samples/min, 0.096 samples), `just swap-test`
PASS (swap and edit at 32/64/128; deleting a held Stutter matches no swap). Not heard yet.

## 8h. Looper: jb.looper port — 2026-12-07

The looper portion of the plan (PLAN_TEMPO 8h), built as a port of the human's SousaFX
`jb.looper` from the approved spec `looper_port/JB_LOOPER_SPEC.md` (written for TubaRig,
GPL-2.0-or-later; the RNBO export in `looper_port/` was not used and stays untracked). PLAN_TEMPO
§8h notes what of its original design isn't built.

**Built** (`engine/blocks/Delay/LooperBlock`, Time & space, ring-out).
- **Two stereo outlets, not summed:** `loop` (port 0, the heads, 100 % wet) and `dry` (port 1,
  the input untouched). Wire both into the Output or a Mixer.
- **One button** (`button`, a momentary toggle; sample-clocked tap processor):
  - Stopped: the down-stroke starts recording on its own sample, wherever the bar is (20 ms
    fade-in).
  - Taps (held < 400 ms; grouped over 400 ms from the first release): 1 while playing = graceful
    stop (the sounding passes finish, no new pass starts); 2–4 in any active state = clear (20 ms
    fade, then stopped and ready at once). A single tap while recording or stopping, and holds
    of 400 ms or more, are ignored. A single tap whose window closes after a stop has finished
    doesn't start a recording (only the down-stroke does; a TubaRig refinement).
- **Loop length:** `looper_length` 2–16 bars (default 8) at the engine's tempo and metre,
  counted from the press (a 1-bar phasor from `tempo::BeatTracker`, its wrapped slope divided by
  the bars). Latched only while stopped.
- **Tail capture:** after one loop, head B starts at the top while recording carries on; it
  stops when the input's peak envelope (1 s linear release) is below −60 dBFS, or at twice the
  loop with a retroactive 20 ms end fade.
- **Two heads** alternate at each loop start (B odd passes, A even), each playing the whole
  recording 1:1, so a pass's tail overlaps the next pass's start.
- **The four RNBO fixes** (spec §6): scalar recorded length; a head re-launches from the top at
  once (no Pass 3 dropout) + the hard-cap end fade; the record stop only while recording (no
  Stopping → Playing revert); heads read only up to the recorded length (no buffer scrubbing, a
  clear is ready after its 20 ms fade).
- **96 s stereo buffer** allocated in `prepare()`; nothing is cleared on the audio thread
  (`reset()` doesn't touch the buffer: heads never read past what this recording wrote). If a
  recording outgrows the buffer it gets an end fade and stops writing.
- **Bypass** (ring-out): playing → stopping; recording the tail → stop recording (end fade) and
  stopping; recording the first pass → clear. EffectNode stops running a ring-out node 100 ms
  after its output goes quiet, so un-bypassing a looper that is still stopping clears it.
- `getLooperStatus()` (relaxed atomics, written once per block): state, bars, record progress
  and each head's progress in loop lengths (0..1 phrase, 1..2 tail). `tailEstimateSeconds()` =
  one loop + 0.1 s (≤ 12 s).
- **Canvas:** beside the Looper box's meters (`RigEditor::paintLooperStatus`): a state dot and tag
  (grey hollow `STOP`, red `REC`, green `PLAY`, blue `STOP...`) and two stacked bars: recording
  (red) over its tail (light red, with head B's position as a green tick); head A over head B
  (green, blue while stopping; the tail part lighter); stopped: an empty track with the bars (`8b`).
- Fixture `looper.tubarig.json` (button held from the start, 2 bars at 137 BPM: the fmaj scale
  hard-caps at 7 s and loops), rendered by `just rtsan`.

**Gates.**
- `just test`: +12 `Looper.*` tests, + conformance.
  - Ports/params. Instant start (status recording after the press sample), the fade-in exact,
    `dry` = input, passes 1–3 equal the recording sample for sample, starting exactly one loop
    after the press (a tempo where a beat is 16384 samples, so passes are exact).
  - Free-phase start: 137 BPM 3/4 2 bars, 100 BPM 5/4 3 bars, 180 BPM 7/4 2 bars, 240 BPM 16
    bars, blocks 1/64/333/512: passes within a sample. 40 passes at 300 BPM: within a sample.
  - Tail capture: still recording a quarter loop past the end with head B playing, stops
    ~1 s after the note; pass 2 = head A's start + head B's tail, exactly summed.
  - Hard cap at blocks 1/64/333: the end fade exact, pass 3 = head A + head B from the top
    (no dropout), no click (second difference < 0.001).
  - Graceful stop with loud live input during stopping: stays stopping, then stopped on the
    sample head A ends, no further pass.
  - Clear with 2/3/4 taps from recording, playing and stopping at blocks 1/64/333: under the
    falling 20 ms ramp, stopped on its last sample, a new recording right after holds only the
    new phrase at its own length. Long holds (450 and 400 ms) and a tap while recording ignored.
  - Length latched only while stopped. Status in all four states. Bypass rings out or clears.
- `just rtsan` clean (looper render included). `just drift-test` PASS (unchanged).
- `just swap-test` PASS (swap and edit at 32/64/128). `just canvas-fps` 60.0 fps (paint 1.24 ms).
- Not heard yet; the canvas readout not seen in the app.

**Try.** `just run`, drop a **Looper** (Time & space) after Input; wire `loop` and `dry` both
into the Output. Set Length 2 (bars), turn on **Button** (that's the press: recording starts at
once), turn it off again. Play a phrase; after 2 bars it plays back while the last note's decay is
still captured; the box shows `REC`, then `PLAY` with two bars filling in turn. Click Button on
and off once: `STOP...`, the pass finishes. Twice quickly while playing: it fades out at once.
Better bound to a gamepad button: Bindings view, Button → Target `looper.button` (absolute).

**Gotchas for next session.**
- `button` is a momentary: a binding must write 1 while held and 0 on release (a Target on a
  Button block does). Clicking it in the inspector is a press, and a second click the release.
- Port 0 alone is wet only (as with Stutter); a rig that cords only `loop` loses the dry tuba.
- A loop longer than 96 s (16 bars below 40 BPM in 4/4) gets cut at the buffer's end with a fade.
- `Engine Input` looper state/phase and Transport looper actions from the original 8h plan aren't
  built (PLAN_TEMPO §8h note).

## 8i. Drum Sampler — 2026-12-07

Also this session: the human's answers on the looper follow-ups are in PLAN_TEMPO §7 #8–#13
and the new sub-step **8h2** (Overdub looper variant, both loopers to Performance, LooperState
binding block), planned after 8i. The 8f Link human gate passed (checked with Live).

**Built.**
- **File slots** (engine-wide, for blocks that load files): `BlockInfo::files` (`FileSlot { id,
  name, def }`), stored in the Rig as `File { id, path }` children of a Node (schema updated;
  `RigModel::setFile`, `edits::setFile` (one undo step) / `edits::filePath`,
  `RigDescription::Node::files`, `CatalogEntry::files`). A path is `factory:<path>` (under
  `presets/samples/`, `TUBARIG_SAMPLES_DIR` until packaging), `builtin:` or absolute. The
  compiler reuses a node only while its files are unchanged; a new file makes a new instance,
  loaded in `prepare()` on the compile thread and swapped in like any replaced block (its old
  hits ring out). `EffectNode::isFileMissing (slot)`.
- `engine/dsp/SampleFile`: WAV loader (yup `WaveAudioFormat`, any rate, first two channels,
  30 s cap with a 5 ms end fade). The engine now links `yup_audio_formats` + `dr_libs` (all
  three targets).
- **Drum Sampler** (`engine/blocks/Performance/DrumSamplerBlock`, Performance, ring-out):
  - Four pads, Kick / Snare / Clap / Tom. Factory kit = the human's Beat Thang samples, copied
    to `presets/samples/beat_thang/` (`kick1`, `snare6`, `clap5`, `tom5`; 48 kHz stereo).
  - Per pad: `padN` (momentary: a press plays at once; drive it with a Target, like
    `looper.button`), `padN_level_db` (−60 = off .. +6, smoothed), `padN_pan` (latched per hit;
    mono: equal power, unity centre; stereo: balance), `padN_tune` (±12 st, latched per hit),
    `padN_roll` (Off, 1/4, 1/8, 1/16, 1/32, 1/8T, 1/16T: while held, a hit on every grid line of
    the engine's beat, at its exact fractional sample; a line less than half a step after the
    press is skipped; rolls keep the tempo while the transport is stopped).
  - Playback at file rate × 2^(tune/12) / rate, Catmull-Rom cubic; hits sound 2 samples after
    their time so the interpolator's lead-in plays too (each hit's centroid is then exact; not
    reported as latency).
  - 8 voices; a ninth hit fades the oldest over 2 ms (12 slots, so fading voices never cut).
  - Outlets: `out` (stereo) and `kick` (mod): the kick sample's own envelope (1 ms / 60 ms,
    peak 1) × the kick's level (≤ 1), for ducking.
  - A file that can't be read (or `builtin:`) plays a synthesized 808-style sound.
  - Bypass ignores new hits; sounding ones ring out.
- **Inspector:** a block's file slots follow its parameters as menu rows (Factory: kick1.wav /
  Built-in sound / File... with a WAV chooser). A named file that is missing or unreadable shows
  in red with "(missing)".
- Fixtures: `drum_sampler.tubarig.json` (tuba → Gain ducked by the kick outlet; drums into the
  Output; snare on the built-in sound) and `bindings/drum_beats.tubabind.json` (Clock: kick on
  every beat, clap on every bar, a 1/16 tom roll held every other bar), rendered by `just rtsan`.

**Gates.**
- `just test`: +11 `DrumSampler.*` tests, + conformance.
  - Catalog: Performance, no inputs, audio + mod out, ring-out, four file slots with the factory
    defaults, roll choices.
  - Factory kit loads (stereo, 48 kHz, right lengths); at 48 kHz a hit is the sample itself,
    sample for sample (after the 2-sample lead), and nothing after.
  - Missing / `builtin:` / bad `factory:` paths play the synthesized kit (starts and ends at 0),
    `isFileMissing` only for named files.
  - A 44.1 kHz 440 Hz WAV played at 48 kHz: 440 Hz; tune ±12 / +7: 880 / 220 / 659 Hz (±0.1 %),
    and the length scales.
  - Pan and level laws (mono and stereo, −6 dB, −60 = off).
  - 1/16 rolls at 137 BPM, 44.1/48/96 kHz × blocks 1/7/64/333/2048: every hit's centroid on its
    grid line (+ lead) within 1e-3 sample, none missing or extra after the release.
  - A line too close to the press is skipped; rolls while stopped keep 12000-sample spacing.
  - Nine hits: the oldest fades over 2 ms (worst step < 1/48 of a voice).
  - Kick outlet: ~1 on a kick, scaled by its level, 0 on other pads, within 0..1.
  - Bypass ignores presses; releasing a roll stops it.
  - Files: set/undo, JSON round trip byte-identical, same files reuse the node, a new file makes
    a new instance.
- `just rtsan` clean (drum render included: Drum Sampler peaks −3.7 dBFS in the fixture).
- `just drift-test` PASS (unchanged). `just swap-test` PASS (swap and edit at 32/64/128).
- `just canvas-fps` 60.0 fps (paint 1.01 ms).
- Not heard yet; the Inspector's sample rows not seen in the app (checking them would have
  replaced the current rig).

**Try.** `just run`, drop a **Drum Sampler** (Performance) and wire `out` to the Output.
- In the inspector, click **Kick** (on), click again (off): a kick. Set **Tom roll** 1/16 and
  hold Tom on: a roll at the toolbar BPM; drag the BPM.
- Wire its orange `kick` outlet into a Gain's mod inlet (Mod depth −9 dB) on the tuba path:
  the tuba ducks on each kick.
- **Kick sample** row → File... → any WAV; Built-in sound for the synthesized 808 kit.
- Bind it: Bindings view, Button → Target `drums.pad1` (absolute) per pad. Offline: `just
  rtsan` writes `build-rtsan/render-drums.wav` (kick every beat, clap every bar, tom rolls).

**Gotchas for next session.**
- A Trigger can't feed a Target (Value) directly; put a Logic `or` between (the fixture does),
  or use a Button (a Gate).
- Pads are read once per block: a press lands on the block start, not mid-block; a press
  shorter than a block is missed (as with every param binding).
- A new sample file recompiles into a new instance: the pad params carry over (they're in the
  rig), sounding hits ring out on the old one.
- Hits are 2 samples late on purpose (interpolator lead); not reported as latency.
- Absolute user sample paths make rigs non-portable; there is no "collect samples" yet.
- Next: 8h2 (Overdub looper, loopers to Performance, LooperState), then 8j. 8h2's one-button
  scheme in PLAN_TEMPO is a proposal awaiting the human's OK.

## 8h2. Overdub looper, loopers to Performance, LooperState — 2026-12-07

From the human's decisions (PLAN_TEMPO §7 #8–#13); the one-button scheme was confirmed by the human.

**Built.**
- **Looper variants:** `Dual-head` (the 8h jb.looper port, first = default, so rigs saved with
  no variant load it) and **`Overdub`**; both in the **Performance** section, both with `loop` +
  `dry` outlets (a variant swap keeps the cords; the recording doesn't carry over).
- `engine/core/Looper.h`: `LooperState` (0 stopped, 1 armed, 2 recording, 3 playing,
  4 overdubbing, 5 stopping), `LooperStatus` (+ position, loopStarts, hasLoop, canUndo/canRedo)
  and the `LooperSource` interface both variants implement. Dual-head now reports its position
  and loop starts too.
- **Looper Overdub** (`engine/blocks/Performance/OverdubLooperBlock`, ring-out):
  - Params: `button` (momentary), `quantize` Free | Beat | Bar (default Bar), `looper_length`
    Auto | 1 | 2 | 4 | 8 | 16 bars (default Auto), `overdub_fb` (old layers' level per overdub
    pass, default 100 %), `loop_level_db`.
  - One button: empty → record; recording → close and play (Auto); playing ↔ overdubbing;
    stopped with a loop → play from the top. Double tap → stop (20 ms fade, loop kept). Hold 1 s →
    undo / redo the last layer (an unfinished one is discarded) while playing, clear while
    stopped or recording. A press acts at once at its quantize line; a double tap or hold
    first undoes that press's own action (cancels a pending one).
  - Quantize applies while the transport plays or Link is on; stopped, a press acts on its
    own sample. A fixed length closes by itself; a press while recording then overdubs once it
    closes.
  - Auto: the nearest whole bar (≥ 1) on the grid (if that line has passed, it closes at once
    and plays from where the grid is). Transport stopped and Link off: the recording sets the
    BPM (the bar count nearest the current tempo, 20–300) and starts the transport with beat 1
    at the loop start. Blocks can now send tempo commands: `ControlPorts::tempoSink`, applied
    by the Engine after the chunk (live nodes only, never ghosts).
  - Locked to the beat grid: position = frac((beat − start) / loop beats) × loop samples, Hermite
    reads, so it never drifts and follows tempo changes by varispeed; a clock jump crossfades
    10 ms. The 10 ms recorded after the close are crossfaded into the loop's start (seam).
  - Overdub: old × feedback + input where the head passes (10 ms punch fades). The layer is
    written into a third buffer as the head passes (a per-sample layer stamp says which buffer
    holds each sample), then the head copies the rest and the layer commits: no copies or
    clears on the audio thread. Three 60 s stereo buffers (loop, undo, layer): ~69 MB at
    48 kHz, ~138 MB at 96 kHz; undo/redo swap loop and undo with a 10 ms crossfade.
- **LooperState** binding block (Tempo section): `node` (+ `node_type` fallback) picks a Looper;
  outlets `state` (Index), `position` (0..1), `recording` (Gate: recording or overdubbing),
  `loop_start` (Trigger: record start and each pass). Unresolved = reads stopped (reported like
  a Target). Works for both variants. A Target on `looper.button` drives either looper.
- **Canvas:** the readout follows the variant: Overdub shows STOP / ARM / REC / PLAY / DUB, the
  recording's bar (Auto) or length progress, the loop position (red while overdubbing),
  "undo"/"redo" when available, the bar count or "empty" while stopped.
- Fixtures: `looper_overdub.tubarig.json` + `bindings/looper_bars.tubabind.json` (a press every
  bar: record, close, overdub, punch out…; LooperState drives a Gain), rendered by `just rtsan`.
- `just drift-test` gains **Looper Overdub** (4 bars, a click repeated every pass for 5 min).

**Gates.**
- `just test`: +10 tests (`LooperVariants`, `OverdubLooper.*`, `LooperStateBinding`), + conformance.
  - Variants: Dual-head is the default, both in Performance, same ports.
  - Bar-quantized 1-bar loop: armed, records bar 1, plays from bar 2, every pass equals the
    recording (< 2e-5) outside the seam; no steps.
  - Seam: a tone that doesn't fit the loop wraps with no larger second difference than elsewhere.
  - Overdub at 50 % feedback: next pass = 0.5 × old + new; layer commits; hold = undo (plain loop
    again), hold = redo (layered again); no steps anywhere.
  - Double tap cancels the pending punch-in and stops (silent within 20 ms, loop kept); a press
    plays from the top on the next bar; hold while stopped clears.
  - Auto on the grid: 2.1 bars → 2 bars at once, 2.7 bars → waits for 3; plays on the grid.
  - Auto stopped at 100 BPM: 2.479 s → 1 bar at 96.81 BPM, transport playing with beat 0 at the
    close, loop on that grid.
  - 137 BPM, blocks 1/7/64/333/2048: a click comes back 8 beats later within 1e-3 sample.
  - Bypass stops and keeps the loop. LooperState: states, position, recording gate, one
    trigger per loop start, either variant, unresolved = stopped.
- `just rtsan` clean (Overdub looper render with LooperState included). `just drift-test` PASS:
  Looper Overdub worst drift 5e-9 samples/min, worst error 1.5e-7 samples, 684 passes.
- `just swap-test` PASS (32/64/128). `just canvas-fps` PASS.
- Not heard yet; the Overdub canvas readout and the LooperState box not seen in the app.

**Try.** `just run`, drop a **Looper** (Performance) after Input, click its variant → Overdub;
wire `loop` and `dry` to the Output. Press Play in the toolbar (quantize waits for bar lines).
Bind a gamepad button: Bindings view, Button → Target `looper.button` (absolute). Tap: ARM, then
REC on the next bar; tap: it closes on the nearest bar and plays; tap: DUB (play over it); tap:
back to PLAY; hold 1 s: undo (hold again: redo); double tap: stop; tap: plays from the top on
the next bar; double tap, then hold: clear. With the transport stopped and Auto, the first loop
sets the tempo and starts the transport. A **LooperState** block (Tempo section) reads it for
other bindings (e.g. `recording` → a Target that lights or ducks something).

**Gotchas for next session.**
- The press is read once per device block (as every param binding); its action lands on the
  quantize line or the block start.
- Revert on double tap / hold: with quantize Free, a punch-in that already started is discarded
  (its layer, not the previous ones: undo survives, the layer has its own buffer).
- A tempo change while a loop plays varispeeds it (pitch moves); overdubbing during a tempo
  change can drop or skip input samples at the write head.
- Layer stamps are 8-bit ids: more than ~250 discarded layers in a row without a commit could
  alias an old stamp (not reachable in normal use).
- 8j next: synced factory Performances (the Dub + Looper Jam layout should use the one-button
  loopers and the Drum Sampler pads).

## UX pass: Inspector descriptions — 2026-12-07

The human wants help while performing and learning: what each parameter does, and what each
effect is and where it comes from, without leaving the rig.

**Built.**
- **Data in the engine.** `ParamSpec::description`, `FileSlot::description`, and
  `BlockInfo::description` / `sources` (all defaulted, so existing specs compile unchanged).
  `CatalogEntry` carries `description` and `sources`, and its ParamSpec / FileSlot copies get
  their descriptions filled in by `blockCatalog()`. The common params (In trim, Out trim,
  Bypass) have theirs inline in `EffectNode.cpp`.
- **The words** live in `engine/graph/descriptions/` (one file per group of palette sections:
  `UtilityDynamics`, `Filters`, `Pitch`, `Modulation`, `Drive`, `TimePerformance`;
  `Descriptions.cpp` holds the lookup), not in the DSP files, so they read and edit as one text.
  Each entry is (type, variant): a variant's own entry, then the type's shared entry (variant
  "", for params all its variants share, e.g. every Overdrive's Drive / Pre-emphasis / Tone),
  then the spec's inline text, then a `*` entry (Sync, Subdivision, Sync mode). File slots are
  `file:<slot>` ids. Blocks whose output is a mod signal, sources with no input (Metronome, Drum
  Sampler) and the Pitch Tracker override the common params' texts where they mean something else.
- **Content:** all 101 blocks / variants and every parameter (~740 plus the common ones),
  written for a young tubist: short, concrete, with units. Sources from PROGRESS / PLAN_EFFECTS:
  the `sousa_fx_generator` name and rating, Airwindows / JClones (MIT), papers (Dattorro,
  Zavalishin, McLeod NSDF, RBJ cookbook), or "Written for TubaRig".
- **Inspector help panel** (`app/editor/Inspector`): the bottom ~30 % of the inspector
  (96–180 px), under a rule; the parameter rows scroll above it. Hovering a row shows its name,
  its range and default (numeric params), and its description; hovering a file-slot row its
  description; hovering the header (block name / type + variant) the block's description and
  its "Source:" line (dim). Nothing hovered: a one-line hint. Text wraps and clips to the
  panel with `text::fillLines`; colours from `theme::colors`. `mouseMove` / `mouseExit`
  (YUP's `Component` has both); the hovered row updates after a wheel scroll too.

**Gates.** `just test` (+ `Catalog.EveryBlockIsDescribed`: every block, variant, param and file
slot has a description and every block has sources, within panel-friendly lengths (param ≤ 240
characters, description + sources ≤ 420); and every description entry names a registered
block and only parameters it has, so renamed params can't leave stale text), `just rtsan`
clean, `just swap-test` PASS (swap and edit at 32/64/128), `just canvas-fps` 60.0 fps (paint
1.00 ms mean). Seen in the app (full-screen control, `--no-audio`): the panel under the Delay's
rows shows the hint, then Feedback's range, default and text on hover, and the Delay Digital
description with its dim "Source:" line over the header. Not checked: the light theme, file-slot
rows, very long texts at the panel's minimum height.

**Try.** `just run`, select a block (e.g. the Delay): point at **Feedback**: the panel at the
bottom says what it does, with its range and default. Point at the block's name at the top:
what the effect does and where its algorithm comes from. Point at a Drum Sampler's sample rows.
Try both themes.

**Gotchas for next session.**
- **A new block or param needs its text** in `engine/graph/descriptions/` (or inline in its
  spec); `Catalog.EveryBlockIsDescribed` fails until it has one.
- Keep texts short: the inspector is 240 px wide (~33 characters a line); the panel shows
  ~6–13 lines and clips the rest.
- `BlockInfo::description` / `sources` set by a block win over the table; the table wins over a
  ParamSpec's inline description (so a family can say what a common param means for it).

## 8j. Synced factory Performances & verification — 2026-12-07

The last sub-step of milestone 8 (PLAN_TEMPO). Two new factory Performances, the first saved as
v2 (with their `tempo`); the five v1 factory files are unchanged on disk.

**Built.**
- **Synced Wobble** (140 BPM): Input → Filter SVF (24 dB LP 160 Hz, res 55 %, drive 9 dB) ← LFO
  Classic (Sync, 1/8, Sync mode Lock) → Stutter (1/16, autopan 40 %, both outlets) → Delay Dub
  (Sync, 1/4., feedback 45 %, mix 25 %) → Output.
  - Left stick up steps the wobble 1/4 → 1/8 → 1/16 (a Scale onto the LFO's `subdiv`; Lock puts
    each change on the grid). RT: wobble depth 2–5 octaves. Right stick up: echo mix 25–60 %.
  - Hold RB: stutter. Tap A: filter on/off. Tap B: delay on/off.
  - Start or D-pad up: tap tempo (Transport `tap`). View: play/stop.
- **Dub + Looper Jam** (90 BPM): Input → Gain → EQ (HP 40, +2 dB at 700) → Stutter → Delay Dub
  (Sync, 1/4., feedback 55 %, mix 30 %) → Plate (2.5 s, 18 %) → Looper Overdub (loop + dry) →
  Output; a Drum Sampler beside it straight into the Output (drums aren't looped; pads at −4/−6 dB,
  tom roll 1/16).
  - A: the looper's one button (tap record / close / overdub / play, double tap stop, hold undo or
    clear). D-pad down kick, up snare, left clap, right tom (rolls while held).
  - Hold LB: stutter. Left stick up: dub feedback 45–92 %. RT: echo mix 30–70 %. Tap B: plate
    on/off. Start: tap tempo. View: play/stop.
- Differences from the plan's sketch (PLAN_TEMPO 8j note): the Jam uses the one-button Overdub
  looper (no separate Stop/Clear buttons, §7 #10), so B toggles the plate; the Subdivision binding
  block isn't used for the wobble (its inlet is an Index, a stick is a Value).
- The files were written by a script (not saved by the app), like the 5c ones.

**Gates.** All in one clean pass: `just test` (+ `Presets.SyncedFactoryPerformances`: both load
with their tempo and every Target resolved; the left stick lands the LFO on 1/4, 1/8, 1/16; RB
holds the stutter; four Start taps 0.5 s apart give 120 BPM; the D-pad drives pads 1–4; A records
on the next bar and a second A closes the loop and plays; `Presets.FactoryPresetsLoadAndPlay` now
covers all seven, the five v1 files migrating as before), `just rtsan` clean (the factory
presets tick under RTSan), `just drift-test` PASS, `just swap-test` PASS (swap and edit at
32/64/128), `just canvas-fps` 60.0 fps (paint 1.01 ms). **Not yet done: the human play-test** with
tuba, Xbox controller and Link.

**Try.** `just run`, View: perform, Load perf... → **Synced Wobble**: play low notes, push the
left stick up in steps, hold RB for stutters, tap Start in time to set the tempo (or turn on Link
with Live). Then **Dub + Looper Jam**: tap a beat on the D-pad, tap A to record a phrase on the
next bar, tap A again to close it, tap A to overdub, hold LB for stutters, push the left stick up
for dub throws.

**Gotchas for next session.**
- Loading either preset sets the toolbar tempo (140 / 90 BPM) unless Link has peers.
- The Jam's looper quantizes to the bar while the transport plays; stopped, its first loop sets
  the tempo (Auto) and starts the transport.
- Milestone 8's planned sub-steps are all built; what's left is the human play-test.

## Filter JB LPF — 2026-12-08

A port of the human's `jb.lpf.gendsp` (Max gen~), from the spec in
`~/Documents/LPF_port/TUBARIG_PORT_SPEC.md`, with the human's changes (below).

**Built** (`engine/blocks/Filter/JbLpfFilter`, EQ & filters, after Sallen-Key).
- **Filter JB LPF:** a 4-pole (24 dB/oct) lowpass made of two identical Cytomic (TPT) SVF
  stages in series, inspired by the Moog MF-101S. It is linear, so it runs at the base rate:
  no oversampler, no latency. Mono or stereo (follows its input).
- Cutoff 6 Hz–9.7 kHz (log), moved in octaves by `env_amount` × tuba envelope + `mod_depth` ×
  the `cutoff` mod inlet, as the other Filter variants. The source's raw-knob taper
  (`pow (1.93, 10 (x − 1)) × 9694 + 6`) is kept as `mf101sCutoffHz()` for reference.
- **Changed from the spec, at the human's request:**
  - **Resonance curve:** Q = 0.7071 × (6 / 0.7071)^(res^2.2), not linear to Q 20.5. It is fitted
    so its resonant peak above the passband follows the other Filter variants (SVF 24 dB,
    Dual-SVF, OTA, Sallen-Key, linear models) up to 90 %, within about 1.5 dB RMS: 20 % ≈ Q 0.75,
    50 % ≈ 1.13, 80 % ≈ 2.6, 100 % = Q 6 (31 dB of peak over the lows). The default is 20 %, like
    the others.
  - **Bass suck** (`bass_suck`, 0–100 %, default 100 %): the source's low-cutoff roll-off as a
    parameter. As the cutoff falls from 400 to 100 Hz the resonance eases down to Butterworth
    (7th-degree smoothstep); the param scales how much of the excess Q goes. 0 % = full
    resonance at every cutoff.
  - **Res comp** (`res_comp`, 0–100 %, default 100 %): each stage is scaled by
    min (1, 1/Q)^comp. 100 % = the source: the peak at the cutoff stays at 0 dB and the lows drop
    by 1/Q² (−31 dB at Q 6). 0 % = the lows stay at unity and the peak rises instead. In
    between, a straight blend in dB.
  - Both new params have role tags (`bass_suck`, `res_comp`) and shared help text in the Filter
    family's entry: the next sub-step adds them to Dual-SVF, OTA and Sallen-Key.
- `latencyMeasurable` false: at the 9.7 kHz cap a 4-pole lowpass still lags ~4.5 samples at
  96 kHz (group delay). Mix 0 and bypass are exactly the undelayed dry (conformance).
- Spec slip: its reference point `norm01 = 0.5 → 367.91 Hz` is really 368.007 Hz.
- Fixture `filters.tubarig.json` gains a JB LPF (300 Hz, resonance 75 %, the LFO on its
  inlet) after Sallen-Key, rendered by `just rtsan`.

**Gates.**
- `just test`: +5 tests, + conformance for JB LPF.
  - The curve: 0 % = Q 0.7071, 100 % = 6, rising; the MF-101S taper's three points.
  - Matches the bilinear-mapped prototype (rc^comp / (s² + s/Q + 1))² within 0.2 dB at
    44.1/48/96 kHz, cutoff 500 / 2000 Hz, resonance 0/25/75/100 %, comp 0/50/100 %.
  - Res comp at Q 6: full comp holds the cutoff at 0 dB (±0.25) with the lows below −30 dB; no
    comp keeps the lows at unity and the peak at +31.1 dB; 50 % is half way.
  - Bass suck at resonance 100 %: at 100 Hz full suck is Butterworth (−6.02 dB at the cutoff,
    flat at 24 Hz); at 250 Hz half the excess Q goes; from 400 Hz nothing changes; 0 % keeps full
    resonance at 100 Hz; 50 % removes half.
  - Mod +2 oct moves 500 Hz to 2 kHz; envelope × −1 oct to 250 Hz; stereo channels alike.
- `just rtsan` clean (filters render with JB LPF). `just swap-test` PASS (32/64/128).
- Not heard yet.

**Try.** `just run`, select a Filter box and switch its variant to **JB LPF**. Sweep Cutoff with
Resonance 80 %: a smooth, vocal sweep whose peak never jumps out. Pull Cutoff under 400 Hz: the
resonance fades away (Bass suck 100 %); set Bass suck 0 % to hear it boom. Res comp 0 % keeps
the low end full and lets the peak sing; 100 % gives the classic ladder bass loss.

**Gotchas for next session.**
- With Res comp 100 % and high resonance the block gets much quieter (the lows drop by 1/Q²):
  trim with `trim_out`, or lower Res comp.
- Swapping SVF → JB LPF copies Resonance by role; the curves line up, so the amount of
  resonance stays roughly the same (not the level: see Res comp).
- Next: Bass suck and Res comp on Dual-SVF, OTA and Sallen-Key (pure dB blend, one default).

**Tried (2026-12-17):** tried in the app and confirmed by the human.

## Bass suck and Res comp on Dual-SVF, OTA, Sallen-Key — 2026-12-08

At the human's request: JB LPF's two new controls on the three ported lowpass variants.

**Built.**
- `engine/blocks/Filter/LowpassShaping.h` (shared with JB LPF): `smootheststep`,
  `bassSuck (fc, suck)` (the share of resonance to remove: 0 at ≥ 400 Hz, 1 at ≤ 100 Hz) and
  `resCompDb (passbandLossDb, peakDb, comp)`.
- `PortedFilterBlock` gains `bass_suck` (default 0 %) and `res_comp` (default 25 %), role-tagged
  like JB LPF's and placed before each variant's own param (`firstExtra` moved).
  - **Bass suck** scales the resonance (the feedback amount) by 1 − bassSuck (fc, suck), where fc
    is the moving cutoff (envelope and mod included).
  - **Res comp** replaces each variant's fixed makeup with an output gain from its linear loop:
    0 % puts the passband back at unity, 100 % puts the highest point of the response at 0 dB,
    a straight dB blend between (the human's choice: one meaning on every filter).
    - Dual-SVF: passband loss 1 + 4r²·res; peak from a table over resonance × damping.
    - OTA: the LP4 loop's loss and peak, scaled by the shape's lowpass share (LP4 all, LP2 half,
      BP/HP none, as its old makeup).
    - Sallen-Key: no passband loss; peak of 1 / (s² + (2 − a)s + 1). Still divides out the drive.
  - The peaks have no closed form: `LoopPeaks` tabulates them once at static initialisation
    (log scan + golden-section refine; 129 resonance points, 21 damping points for Dual-SVF),
    interpolated on the audio thread. Res comp never cuts more than 30 dB (`peakCapDb`: the peak
    runs to infinity at self-oscillation, and the saturators bound the real one).
- **Default 25 % is the nearest single value to the old makeups** (the human chose one default
  over reproducing them exactly): across resonance 0–95 % and damping 0.7 / 1.064, within 1.7 dB
  RMS, 3.2 dB at worst (Dual-SVF at damping 0.7, high resonance). So existing rigs with these
  filters change level by that much; the filters fixture moved by +0.9 (Dual-SVF), +1.1 (OTA)
  and +0.4 dB (Sallen-Key). No factory preset uses them.

**Gates.**
- `just test`: the three linear-loop tests now expect the Res comp gain (Dual-SVF at comp
  0/25/100 %, OTA and Sallen-Key at the default), computed independently by a dense scan; +
  `Filter.PortedResCompAndBassSuck` (each variant at resonance 70 %: comp 0 % = unity at fc / 16,
  comp 100 % = highest point at 0 dB ±0.3 with the lows down > 3 dB; bass suck 100 % at a 100 Hz
  cutoff = resonance 0, no effect at 400 Hz, 0 % changes nothing). Conformance passes for all
  three with the new params at their extremes.
- `just rtsan` clean (filters render). `just swap-test` PASS (32/64/128).
- Not heard yet.

**Try.** `just run`, select a Filter, variant Dual-SVF / OTA / Sallen-Key, Resonance 70 %:
sweep **Res comp** 0 → 100 % (full lows and a loud peak → peak held at 0 dB, thin lows). Set
Cutoff under 400 Hz with **Bass suck** 100 %: the resonance backs off as the cutoff falls.

**Gotchas for next session.**
- The saturating variants are compensated from their *linear* loop: driven hard, the real peak
  is lower, so Res comp 100 % then sounds a little quiet.
- OTA's BP/HP shapes get no Res comp (no DC passband), as before.
- `peakDb()` needs a stable loop: Sallen-Key's table caps above a = 1.995 (resonance ≈ 97 %).

**Tried (2026-12-17):** tried in the app and confirmed by the human.

## Comp source (pre/post Bass suck) — 2026-12-08

At the human's request, after listening: a toggle for which resonance Res comp follows, on
JB LPF, Dual-SVF, OTA and Sallen-Key.

**Built.**
- `comp_source` ("Comp source", `Post-suck|Pre-suck`, default Post-suck, role `comp_source`;
  after `res_comp` in each variant).
  - **Post-suck** (as before, and as jb.lpf.gendsp): Res comp reads the resonance Bass suck leaves,
    so on low cutoffs the compensation eases off with the resonance and the lows come back up
    (up to +31 dB for JB LPF at resonance 100 %, Res comp 100 %, cutoff ≤ 100 Hz).
  - **Pre-suck:** Res comp reads the user's resonance, so the level stays put through 400 → 100 Hz;
    Bass suck then only removes the peak.
  - The filter itself always runs on the post-suck resonance.
- A change blends over 20 ms, in log gain, on a raised-cosine S-curve (`lowpass::sCurve`): a
  plain linear blend left a slope corner on a 30 dB level change (found by the new test).
  JB LPF blends the per-stage scaling; the ported base (`PortedFilterBlock::compGain`) blends
  the variant's makeup at the two resonances (one call when the toggle is at rest, or when
  Bass suck isn't acting).

**Gates.** `just test` (+ `Filter.CompSourcePreOrPostSuck`: at a 100 Hz cutoff with full suck
and Res comp, Post-suck = the unresonant filter at unity, Pre-suck = that minus the full
resonance's compensation (JB LPF −31.1 dB; the ported variants their resonance-70 % peak, by
dense scan), no difference from 400 Hz up; `Filter.CompSourceChangeIsSmooth`: flipping it on a
40 Hz tone (JB LPF, Dual-SVF) stays within 2× the steady second difference; conformance with the
new param at both ends), `just rtsan` clean, `just swap-test` PASS (32/64/128). Not heard yet.

**Try.** JB LPF, Resonance 90 %, Res comp 100 %, Bass suck 100 %. Sweep Cutoff from 600 Hz down
to 80 Hz: on Post-suck the sound gets louder and fuller as the resonance fades; switch to
Pre-suck and sweep again: the level stays about the same, only the peak melts away.

**Gotchas for next session.**
- Pre-suck at high resonance and Res comp keeps the low end quiet on low cutoffs (that is the
  point); trim with `trim_out` if needed.

**Tried (2026-12-17):** tried in the app and confirmed by the human.

## Comp source as a crossfade — 2026-12-08

At the human's request, after listening: `comp_source` is now a 0–100 % crossfade instead of
a Post-suck / Pre-suck toggle, on JB LPF, Dual-SVF, OTA and Sallen-Key.

**Changed.**
- `comp_source` ("Comp source", 0–100 %, default 0 %, linear, role `comp_source`): 0 % = Res
  comp follows the resonance after Bass suck (as before), 100 % = before it, and in between a
  straight crossfade in dB of the two compensation gains (JB LPF: of each stage's
  min (1, 1/Q)^comp; the ported variants: of the makeup at the two resonances).
- Smoothing: the 20 ms linear smoother is followed by a 5 ms one-pole (`lowpass::CornerRounder`,
  replacing the toggle's raised-cosine `sCurve`), so a jump of the whole range still glides
  without a slope corner. It lands exactly on its target, so at 0 % the ported variants compute
  one makeup per sample, not two.
- A rig saved with the old toggle on Pre-suck (value 1) now reads 1 %.

**Gates (a short round, at the human's request: the long full-suite runs were skipped).**
`just build` clean; the Filter, DJ Filter, filter conformance and Catalog tests pass (48) in
the Debug build and in the RTSan build (`Filter.CompSourceCrossfadesPreAndPostSuck` now also
checks 25 % and 50 % land a quarter and half way in dB; the 0 → 100 % jump test passes);
the filters fixture renders under RTSan. Not run this round: the full `just test` and
`just rtsan` suites, `just swap-test`. Not heard yet.

**Try.** JB LPF, Resonance 90 %, Res comp 100 %, Bass suck 100 %, Cutoff 100 Hz: sweep Comp
source 0 → 100 %: the low end goes from full level to about −23 dB, smoothly.

**Gotchas for next session.**
- Run the full `just test` / `just rtsan` / `just swap-test` once before the next sub-step is
  called done (skipped this round).

**Tried (2026-12-17):** tried in the app and confirmed by the human.

## just test-quick — 2026-12-08

At the human's request: a faster test run for iterating.

**Built.** `just test-quick [args]`: builds, then runs `tubarig-tests` without the seven slowest
tests (each ≥ 3 s in Debug; the justfile's `slow_tests`): `Stutter.BandpassIsTheSameAtEveryRate`
(104 s alone; since fixed, see below, and dropped from the list), `Filter.PortedResCompAndBassSuck`, `Looper.MultiTapClearFromEveryStateAtAnyBlockSize`,
`Presets.FactoryPresetsLoadAndPlay`, `TempoSync.BarLockedPortsFollowTheTempo`,
`Reverb.VariantDecaysFollowTheSetting`, `Analysis.TrackerMatchesTheLabOnTubaRecordings`. Extra args go
to GoogleTest. Measured: 1 min 52 s with the build (the full suite 3 min 58 s); 645 pass, 212
skipped as usual (RTSan-only and ring-out exemptions). Not a gate: `just test` still decides a
sub-step (AGENTS.md, CLAUDE.md).

**Gotchas for next session.**
- `Stutter.BandpassIsTheSameAtEveryRate` is 44 % of the full suite: 24 Stutter runs of 3.5 s
  each. Shorter runs (the measuring window is beats 4.5–5.5) would cut `just test` a lot.
- The 51 s of conformance tests stay in the quick run (many short tests, the block contract).
- A newly slow test isn't excluded until it's added to `slow_tests`.

**Follow-up: the Stutter band-pass test, 104 s → 0.2 s.** It wasn't slow Stutter code: the test
set `beat = 30 × rate` (30 s, a bar at 2 BPM, where 120 BPM is rate / 2), so each of its 24 runs
rendered 210 s of audio and engaged and measured far from the clock's grid. Rewritten: one run
per rate and band-pass setting (6, not 24) at 300 BPM with the four tones summed, each read by a
single-bin DFT over one beat in the middle of a grain (a whole number of cycles of every tone),
same expectations (and 14 kHz now also checked with the band-pass off). It's out of `slow_tests`;
`just test` now takes 2 min 16 s with the build (was 3 min 58 s); `just test-quick` is unchanged (it already skipped this test).
Gates: `just test` passes (the full suite, run again after the short round); Stutter tests pass
under RTSan too.

**Tried (2026-12-17):** tried in the app and confirmed by the human.

## Phase Rotator — 2026-12-08

A port of the human's `phaserotate_gendsp.txt` (Max gen~), from the spec in
`~/Documents/phase_rotator_port/TUBARIG_PORT_SPEC.md`, without its mod inlet, Mod depth and Mix
and with no stages control (the human's call).

**Built** (`engine/blocks/Filter/PhaseRotatorBlock`, EQ & filters, after DJ Filter; a type with
no variant, like EQ).
- A 2nd-order Cytomic (TPT) SVF allpass: unity level at every frequency, the phase turning from
  0° at DC through −180° at Freq to −360° at Nyquist. Linear: base rate, no latency. Mono or
  stereo (follows its input, one state per channel).
- **Freq** 10 Hz–20 kHz (log, default 220 Hz), kept under 0.49 × the sample rate (the source's
  clip to Nyquist overflowed `tan()` there). **Q** 0.5–20.5 (log, default 3.7 = the source's
  in3 0.16), shown as Q rather than the source's 0–1 knob. Both glide in log space (20 ms one-pole).
- The output is the source's `lp + hp − r·bp`, written as `x − 2·r·v1` (r = 1/Q, the Cytomic k:
  not `Svf.h`'s 1/(2Q)).
- `latencyMeasurable` false (group delay, not latency); bypass is the undelayed dry.
- Fixture `filters.tubarig.json` gains a Phase Rotator (180 Hz, Q 2) between JB LPF and the
  Output, rendered by `just rtsan`.

**Gates.**
- `just test`: +5 tests, + conformance.
  - Unity magnitude within 0.05 dB at 44.1/48/96 kHz × Freq 80/220/1500 × Q 0.5/1/3.7/20.5 ×
    40 Hz–5 kHz.
  - Phase matches the bilinear-mapped (s² − s/Q + 1)/(s² + s/Q + 1) within 0.5° (Q 0.5 and
    3.7, 55–880 Hz); −180° at Freq.
  - Sample for sample (< 1e-5) against the gen~ equations word for word, impulse + sawtooth,
    220 Hz Q 3.7 and 1 kHz Q 10.5, at three rates and 333-sample blocks.
  - Stereo channels are independent (each equals a mono run of it alone); identical L/R give
    identical outputs.
  - A Freq/Q jump glides: second difference ≤ 4× the steady tone's (measured 2.3×: the tone's
    phase turning a full cycle in the glide bends its pitch up for a moment).
- `just rtsan` clean (filters render with the rotator). `just swap-test` PASS (32/64/128).
- Not heard yet.

**Try.** `just run`, drop a **Phase Rotator** (EQ & filters) before an Overdrive, Distortion or
Limiter. It sounds the same on its own; watch the meters: tuba peaks often drop a dB or more at
Freq 150–300 Hz, Q 1–4, so the drive after it clips more evenly. Bypass it to compare.

**Gotchas for next session.**
- On its own it should be inaudible (allpass); its effect shows in what comes after (drive,
  limiting) or summed with a dry path (a notch at Freq: a Mixer with the dry gives a one-stage
  phaser).
- Moving Freq or Q quickly bends the pitch for a moment (the phase moving), not a click.

**Tried (2026-12-17):** tried in the app and confirmed by the human.

## UX pass: palette hover help — 2026-12-08

At the human's request: pointing at a block in the palette says what it is.

**Built.**
- `Palette::onHover` (the item under the pointer, nullptr when none): set on mouse move, after
  a wheel scroll and after a drop; cleared on mouse exit, except while an item is being dragged
  out onto the canvas.
- **Rig view:** `Inspector::showPaletteHelp (entry)`. While a palette item is hovered, the
  Inspector's help panel shows that block's (or experimental variant's) name, description and
  source, the same text as hovering the block's name in the inspector. This also works with
  nothing selected: the help panel is now drawn under "select one block" too, with the hint
  "Point at a block in the palette to see what it does, or select one for its parameters."
- **Bindings view:** `BindingSettingsPanel::showPaletteHelp (type)`. While a palette item is
  hovered, the settings panel shows that block type instead of the selection: its name, its
  one-line description (wrapped, at most 8 lines), and its inlets and outlets with their types.
  The port list is now `paintPorts()`, shared with the normal view.

**Gates.** `just build` clean, `just test` pass, `just canvas-fps` 60.0 fps (paint 1.01 ms).
App-only change (engine untouched), so rtsan/swap/drift weren't run. Checked in the app
(full-screen control, `--no-audio`): hovering Compressor shows "Compressor Clean" with its text
and source in the help panel; moving onto the canvas brings back the hint; in the Bindings view,
hovering Deadzone shows its description and ports in the settings panel.

**Try.** `just run` and move the pointer down the palette: the bottom of the inspector says what
each block is and where it comes from. View: bindings, do the same: the right panel shows each
binding block's description and ports.

**Gotchas for next session.**
- Palette hover help uses the same catalog texts as the inspector (`engine/graph/descriptions/`),
  so a new block's description shows in both places.

**Tried (2026-12-17):** tried in the app and confirmed by the human.

## Interval and Rumble binding blocks — 2026-12-08

At the human's request: a controller keep-alive from binding blocks (many controllers switch
off after ~15 minutes without input). Planned in PLAN_APPENDIX §A12 (and §A4: Interval added,
the old "Haptics, later" row is now Rumble).

**Built** (`engine/bindings/blocks/UtilityBindingBlocks`, new **Utility** section of the
Bindings palette).
- **Interval** (in `enable` Gate, `reset` Trigger; out `trigger`, `phase` 0..1): a trigger every
  `period_s` (0.1–600 s, default 240) of wall-clock time, on the first tick starting at or after
  each period (within a microsecond). Time is the engine's sample clock (`TickContext::time`),
  else the ticks' dt; a clock restart (device `prepare()`) keeps the count. It ignores the tempo
  and runs while the transport is stopped. `start` after_period (default) or immediately (also
  fires when it starts, is reset or enabled). Unwired `enable` = on; off stops and clears the
  count. The count survives recompiles.
- **Rumble** (in `trigger`, a Gate inlet: a Trigger or a held button both wire, one rumble per
  rising edge): `low` / `high` motor 0–100 % (default 25 / 0), `duration_ms` 10–5000 (default
  80), `pad` active (default) or all.
- **Path:** `RumbleRequest` / `RumbleQueue` (`engine/io/Rumble.h`, SPSC, 63 slots, full = drop).
  `Engine::setRumbleQueue()` (atomic pointer, read each block into `BindingEnvironment::rumble`);
  the main app owns the queue; `GamepadInput`'s poll thread drains it every ~1 ms and calls
  `SDL_RumbleGamepad` (joystick rumble: no `SDL_HAPTIC` needed).
- A number setting shown on a box (`inLabel`) now shows its default when unset (`Interval 240`,
  `Rumble 25`); no other block has one.
- No factory keep-alive binding (the human's choice); the young-tubist docs are to mention the
  recipe (PLAN_APPENDIX §A8).

**Gates.** `just test` (+6 `UtilityBindings.*`: registry, defaults, clamping and refusals;
Interval exact at 44.1/48/96 kHz × blocks 1/7/64/333/2048 × periods 0.1/1.5/2.3 s, and 600 s
three times at blocks 64 and 2048, plus out-of-range clamping to 600; phase, start immediately,
enable off/on, reset, a clock restart, the dt fallback; count across a recompile and a period
change; Rumble one request per press with its settings, full queue drops, no queue is fine;
Interval → Rumble through `Engine::process`: 10 requests in 1 s, none once unset), `just rtsan`
clean (the engine test ticks both under RTSan), `just swap-test` PASS. Felt by the human on the
Elite 2: it rumbles over **Bluetooth, not over USB**. Accepted: the keep-alive is only needed
unplugged.

**Try.** `just run`, View: bindings. From **Utility** drop an **Interval** and a **Rumble**,
wire Interval's `trigger` → Rumble. Set Interval's `period_s` to 2 for a test: the controller
buzzes softly every 2 s. For the keep-alive, 240 s (the default) is plenty. Or Button → Rumble
to feel it on demand.

**Gotchas for next session.**
- Bindings only tick while the audio runs and power is on: no keep-alive with Power off,
  `--no-audio` or a stopped device.
- Rumble support depends on the controller and connection (SDL returns false if it can't; the
  request is ignored). The Elite 2 rumbles over Bluetooth only; over USB nothing happens (not
  investigated: SDL's wired Xbox path on macOS). Worth a look if wired rumble is ever wanted.

**Tried (2026-12-17):** tried in the app and confirmed by the human.

## LFO JB, LFO Classic cleanup — 2026-12-10

A port of the human's SousaFX `JB_LFO` + `LFO_PLL` (RNBO), from the spec in
`~/Documents/JB_LFO_port/TUBARIG_PORT_SPEC.md`, with the human's answers to the review
(re-lock damping control, 0.5x–2x correction, snap rules, Classic de-clicks its own jumps, a
better swing welcome).

**Built.**
- **LFO JB** (`engine/blocks/Modulators/JbLfoBlock`, Modulators, after Classic): always
  tempo-synced, raw 0..1 out, no inputs.
  - **Wave:** Shape (id `morph`, so a Classic ↔ JB swap doesn't carry Classic's `shape` enum
    over): falling saw → triangle → rising saw (rise R = 0.5 + 0.45 s). Pow (exponent
    2^(2 pow)) curves it before Tri-Square (clip gain 1 / max(0.01, 1 − ts)). A closed-form
    offset puts the beat on the rising edge at 2/3 (Shape ≤ 0), rising to the peak at +100 %,
    for every Shape / Tri-Square / Pow; on the square, Pow is the duty (93.75 / 50 / 15.9 %).
    `evalWave()` is static for tests.
  - **Accel** −100..+100 %: the cycle goes toward 84 ms / 8 s whatever the tempo (quadratic /
    quartic, 75 ms ramp). At 0 % the phase is the grid: a Subdivision change lands at once
    (de-clicked).
  - **Re-lock** (new, at the human's request): back at 0 %, the speed ramps back (75 ms),
    holds 200 ms, then a 2nd-order loop pulls the phase onto the grid. Re-lock is its damping:
    0 % critically damped (ζ 1), 40 % default (ζ 0.5, some overshoot), 80 % ζ 0 (rings on),
    100 % ζ −0.25 (unstable: grows to the speed limit and wobbles around the grid forever).
    Correction limited to 0.5x–2x speed; natural frequency half the LFO rate (0.2–2 Hz).
    Snaps onto the grid within 0.002 cycles and 1 % speed; a Subdivision change while
    re-locking snaps at once. This replaces LFO_PLL's tan() detector and fixed 75 ms in-loop
    lag (whose damping depended on the LFO rate, ~0.4 at 12 Hz).
  - **Phase** 0..360° (20 ms glide), **180° Flip** (1 ms smoothstep3 glide).
  - **Swing (redesigned):** a drum-machine swing of time: each Swing subdiv span (1 bar, 1/2,
    1/4 (default), 1/8) is split long-short, its middle moved from 50 % to 50 + 25 × swing %
    (66.7 % = triplet, 100 % = 3:1); the span start stays on the grid. It warps the beat the
    LFO follows (before the PLL), so it swings in time whatever the LFO rate. JB_LFO's
    |sin| warp (an amount in LFO cycles, plus a 0.03 offset that moved the beat) is gone.
- **Shared output stage** (`LfoOutputStage.h`, both variants; `smooth` 0..100 %, default 25 %):
  no continuous smoothing at 25 %; a 2.5 ms smoothstep3 de-click on triggers (JB: Subdivision,
  Swing subdiv, Flip, a snap, a transport jump; Classic: subdiv/sync/sync mode/shape changes,
  retriggers, S&H draws) and on any raw step over 0.05 (square edges, saw wraps, Lock/Cycle
  snaps); 0 % raw; above 25 % a one-pole slew up to 40 ms at 100 %.
- **LFO Classic:** `depth`, `offset` (Floor) and `env_scale` removed (destinations have mod
  depth), `smooth` added, the always-on 1.5 ms smoother replaced by the output stage. Old rigs'
  values for the removed params are ignored (no migration). `env_scale` left the filters
  fixture and Wobble Bass (its wobble no longer follows playing; factory presets are to be
  remade before the first release).
- `engine/dsp/RnboHelpers.h`: `smoothstep3`, `RampSmooth`, `Slide` (moved out of Stutter;
  `stutter::` names are aliases now).
- Descriptions: an `LFO` family entry (Smooth, Subdivision, Phase) and every JB param.
- `just drift-test` gains LFO JB; fixture `tempo_sync.tubarig.json` gains an LFO JB (1/8,
  shape 60 %, tri-square 40 %, pow −30 %, swing 50 %, flipped) on the filter's mod inlet.
- `NodeRunner::getNode()` for tests that read a block's state.

**Gates.**
- `just test`: +9 `JbLfo.*`, + `Modulators.LfoClassicSmooth`; Classic tests reworked
  (raw square and S&H; retrigger; fan-in now two slow squares trimmed −6.02 dB); conformance
  for JB.
  - Wave: beat levels and peak phases as the spec (2/3; peaks at 0.0167 / 0.1667 / on the
    beat); beat at k for 5 shapes × 5 pows × 2 tri-squares; square edges at the beat and
    duties within 1 %; bounded.
  - Locked to the grid within 1e-5 at 44.1/48/96 kHz × blocks 1/13/64/513 (137 BPM).
  - Subdivision 1/4 → 1/8 → 1/16 → 1/4: no step, exact grid 2.5 ms later, PLL never engaged.
  - Accel ±100 %: 84 ms and 8 s periods at 90 and 150 BPM.
  - Re-lock: 0 % locks in ~1.25 s (after the hold) without crossing the grid; 40 %
    overshoots, then locks; 80 % and 100 % never settle (still > 0.02 cycles off at 10 s).
    After a re-lock a subdiv change is instant; during one it snaps.
  - Phase 180° exact; Flip glides without a step and lands half a cycle on.
  - Swing 50 % over 1/2 spans: the LFO's beat 2 at real beat 1.25, periodic every 2 beats.
  - Smooth: 0 % jumps on its sample; 100 % square edges 10–90 % in 2.2 × 40 ms. Classic: an
    unsmoothed sine (no lag), square edge ≤ 0.025/sample at 25 %, raw at 0 %.
- `just rtsan` clean (tempo_sync render with LFO JB). `just drift-test` PASS (LFO JB worst
  7.6e-5 samples/min, 0.00094 samples, 11 121 crossings). `just swap-test` PASS (32/64/128).
- Not heard yet.

**Try.** `just run`, drop an **LFO** (Modulators), switch its variant to **JB** and wire it
into a Filter's orange inlet.
- Sweep Shape −100 → +100 %, then Tri-Square up and Pow for pulse width.
- Push **Accel** up (it races to a buzz) or down (a slow sweep), let go: it glides back onto
  the beat. Try Re-lock 0 % (glides straight in), 40 %, 80 % (keeps swinging), 100 % (wild).
- Swing 67 % with Swing subdiv 1/4 and Subdivision 1/8: the wobble swings like swung 8ths.
- Bind a stick to Accel (Target `lfo.accel`, absolute, −100..100) for throws off the grid.

**Gotchas for next session.**
- Classic at the default Smooth 25 % is no longer smoothed between jumps: a 40 Hz sine with
  a steep skew can trigger the jump de-click every cycle (it then rounds the steep part).
- Re-lock 80–100 % never snaps back; a Subdivision change (or a transport jump) does.
- JB keeps moving at the tempo while the transport is stopped (as 8d's synced blocks).
- Swing's speed changes at the span's start and middle (slope corners, not steps).

**Follow-up (2026-12-10), from the human's first look:**
- **"180° Flip" showed as "180Â°".** The UI makes `yup::String` from catalog text as ASCII, so
  the UTF-8 degree sign became two characters. Renamed **180 Flip**; new test
  `Catalog.TextIsAscii` keeps every shown catalog text (types, variants, categories, names,
  units, choices, descriptions, sources, file slots) ASCII. It was the only non-ASCII one.
- **LFO JB's meter "glitching".** Not reproduced in the engine: the human's own rig (JB 1/8)
  run through `Engine::process`, its output meter read every block, changes by at most the
  wave's own slope (0.011 per 64 samples). The canvas bar showed the *peak* since the last
  frame: a fast triangle's falling slope showed one frame late and its troughs cut off, and a
  frame with no audio block would read 0. Modulator bars now show the **current value** (the
  last sample, `MeterSlot::Reading::last`), held when no block arrived. Not checked by eye.

**Tried (2026-12-17):** tried in the app and confirmed by the human.

## DJ Filter JB, Sweep flipped to Pioneer direction — 2026-12-10

A port of the human's `jb.filtersweepstereo.rnbopat` (Max/RNBO), from the spec in
`~/Documents/JB_filtersweep_port/TUBARIG_PORT_SPEC.md`, with the human's answers to the review
(resonance mapping, and Sweep flipped to match).

**Built.**
- **DJ Filter JB** (`engine/blocks/Filter/JbDjFilter`, EQ & filters, after Sweep): one bipolar
  knob, **left (-) low-pass, right (+) high-pass** (Pioneer DJM), 12 dB/oct TPT SVFs.
  - Cutoffs on the patch's curve (MIDI 15.49..111.82, exponent 1.069; RNBO `scale` is
    `pow (norm, exp)`, checked in RNBO's `scale.js`): low-pass 5.2 kHz -> 20 Hz, high-pass
    20 Hz -> 5.2 kHz; 283.8 Hz at +/-50 % (the spec's "~300").
  - Centre +/-2 % is the input bit for bit; the filter fades in to +/-20 % on a complementary C3
    smoothstep (flat passband; the patch's equal-power fade bumped it +3 dB). Only the branch in
    use runs; the other is reset (under a zero wet gain), so nothing stale crosses the centre.
  - **Resonance (changed from the spec):** RNBO's `svf~` (`svf.js`) maps its resonance to
    damping q = clip (((1 - res) x 1.2)^2, 0.001, 0.99), Q = 1/q, so the patch's curves are Q 1.01
    at the centre, 1.59 at full low-pass, 2.78 at full high-pass (the spec's r = 0.707 (1 - res)
    gave 0.79 / 1.07 / 1.41). Now Q = 0.7071 x (Q_patch / 0.7071)^(2 x resonance): 0 %
    Butterworth, **50 % (default) the patch exactly**, 100 % its square, capped at Q 7.07.
  - **Bass suck** (low-pass only, default 100 %): scales that exponent by 1 - the shared
    400 -> 100 Hz roll-off (`lowpass::bassSuck`), so full suck at a low cutoff is Butterworth
    (the patch eased to Q 1.01).
  - `sweep` mod inlet x Mod depth (+/-100 %, default 50) added at audio rate; the knob glides
    through a 20 ms one-pole that lands exactly (so 0 % returns to the bit-exact bypass).
  - Not ported: svf~'s tiny cubic band-state saturation (-band^3 x 1e-4), the 50 ms/100 ms
    control smoothing.
- **DJ Filter Sweep flipped** to the same direction (left low-pass 20 kHz -> 78 Hz, right
  high-pass 10 Hz -> 5.1 kHz), at the human's request. Both variants share the `sweep`,
  `resonance` and `mod_depth` roles, so a variant swap keeps the direction.
- **Rig schema v3** (`rig_v2_to_v3.cpp`): on every DJ Filter whose variant is Sweep (or unset),
  Sweep and Mod depth change sign; Mod depth is written as -50 when it was at its default.
  Older rigs (the filters fixture, your `current.tubarig.json`) sound as before. Performances
  run it on their embedded rig.
- Descriptions: a DJ Filter family entry (Mod depth), Sweep's text flipped, JB's own.
- Fixture `filters.tubarig.json` gains a DJ Filter JB after the Phase Rotator (sweep -15 %, the
  LFO at +30 % moving it across the centre); the fixture stays v1.

**Gates.**
- `just test`: +6 `JbDjFilter.*`, `Presets.DjFilterSweepMigrates`, the Sweep test mirrored,
  + conformance for JB.
  - Curves at the reference points; patch Q values; effectiveQ at 0/50/100 % and full suck.
  - Centre (0, +/-1.5, 2 %) bit-exact at 44.1/48/96 kHz at resonance 100 %; -100 %: 1 kHz
    < -60 dB; +100 %: 300 Hz < -45 dB; +/-50 % at resonance 0: -3.01 +/- 0.15 dB at the cutoff;
    default resonance: full high-pass +8.87 dB at its cutoff, low-pass at -60 % (no suck) the
    patch's Q, within 0.15 dB.
  - Crossfade flat within 0.15 dB at +/-5, 11, 15 %.
  - Bass suck: -70 % at resonance 100 % peaks at the expected Q with suck 0, Butterworth with
    100 %; no effect above 400 Hz or on the high-pass.
  - Mod inlet = the knob; stereo channels independent.
  - Knob -100 -> +100 % over 2 s, and the mod across the centre and back, on a 200 Hz tone:
    second difference under 1.5x the tone's (resonance 0 and 50 %).
  - Migration: Sweep/Mod depth flipped on Sweep and unset nodes, -50 written, JB and other
    blocks untouched; the fixture arrives flipped.
- `just rtsan` clean (filters render with both DJ Filters). `just swap-test` PASS (32/64/128).
- Not heard yet.

**Try.** `just run`, select the DJ Filter box (or drop one) and pick **JB**. Turn Sweep left:
the tuba darkens down to a rumble; right: it thins to a whistle, the resonance biting harder
as you go. Resonance 0 % for a clean sweep, 100 % for DJ bite. Low cutoffs stay tight with
Bass suck 100 %; set it to 0 % to hear them boom. Patch an LFO into its orange inlet for an
auto-sweep across the centre. The Sweep variant now turns the same way.

**Gotchas for next session.**
- A binding Target on a Sweep variant's `sweep` (or `mod_depth`) isn't migrated: bindings don't
  know the node's variant. Re-check any such binding (none in the factory presets or the
  current bindings).
- Loading your current rig migrates its DJ Filter (it gets Mod depth -50); the backup ring keeps
  the v2 file.
- Resonance 100 % on the full high-pass caps at Q 7.07 (+17 dB at the cutoff): loud.

**Follow-up (2026-12-10), after the human listened ("sounds good"):** **JB is now the default
DJ Filter variant** (first in the registry), Sweep second. The v3 migration also pins an unset
variant to `Sweep` (an unset variant now means JB); the app always writes the variant, so this
only matters for hand-written files. `just test`, `just rtsan` pass; `just swap-test` PASS (one
earlier run failed on a single 109 %-of-budget block in the edit test at 128, timing jitter in
a script without a DJ Filter; the rerun's worst block was 23 %).

**Tried (2026-12-17):** tried in the app and confirmed by the human.

## D-pad subdivisions: DPad anti-ghosting, Layer, ValueGate, SubdivMap — 2026-12-10

Ports of the human's `jb.diagonally` and `jb.dpad_subdiv` (RNBO), from the spec in
`~/Documents/JB_dpad_subdiv/dpad_subdiv_binding_spec.md`, with the human's answers to the review.

**Built.**
- `BlockConfig::num` is 16 floats (was 8).
- **DPad** (upgraded; ports 0–4 unchanged): new outlets `pressed` (any raw D-pad button held),
  `press` (Trigger when `direction` changes to non-zero) and `release` (the last button lets go).
  - `diagonal_mode` **latch** (default): a diagonal commits at once and locks the cardinals out until
    the whole D-pad is released, so rolling off a diagonal never fires its other cardinal.
    **delay**: the lock-out ends `release_delay_ms` (60) after leaving the diagonal, then a held
    cardinal commits at once. **off**: the raw pad, as before (a diagonal also raises two gates).
  - `cardinal_delay_ms` (0–100, **default 0**, the human's call): how long a cardinal must be held
    alone before it commits. jb.diagonally used 6 ms, but the Elite 2 reports every 8 ms over USB
    (~23 ms over Bluetooth), so a diagonal's second switch can't arrive within 6 ms of the first in a
    separate report; 6 ms only added latency. Kept to experiment with (useful values > 8 ms).
- **Layer** (core palette): an Index to `none` / `a` / `b` / `ab` by two held modifier Gates
  (unwired `mod_b` = a two-way shift). `on_switch` zero (default: banks you left read 0, so nothing
  stays pressed) or hold. A direction held while pressing a modifier moves to the new bank at once.
- **ValueGate** (core palette; the spec's "Gate", renamed so it isn't confused with the Gate port
  type): passes `in` while `open` is high or unwired. Closed: **ignore** (default, the human's
  addition: the output keeps its value and only follows changes made while open, so a change made
  while closed never lands on reopen), hold (jumps to the input on reopen), default, ramp (linear
  over `ramp_ms`, cancelled by a reopen).
- **SubdivMap** (Tempo): 8 directions → a latched index into the subdivision table (a synced
  param's `subdiv`). Each direction is a length or `none`; defaults are jb.dpad_subdiv's primary
  layout (initial 1/8; up 1/4, up-right 1/4., right 1/8T, down-right 1/16T, down 1/16, down-left
  1/32, left 1/8, up-left 1/8.). Out: `subdiv`, `changed` (a mapped direction newly pressed),
  `repeat_hold` (held while re-pressing the length already selected: wire it to LFO JB's
  `phase_180` for the patch's "offset 180° while a repeated subdiv is held").
  - **Deviation from the spec: an `enable` Gate inlet** (unwired = on). While off, presses are
    ignored, not deferred; a direction still held when it turns back on doesn't fire. This is the
    patch's `gate` before the filter's mapping ("when tuba or any stutter is playing, disallow filter
    subdiv changes"). A ValueGate after a shared SubdivMap can't do it: a length picked during the
    lock-out, then picked again after, isn't a change, so it would never land. So the filter gets its
    own SubdivMap with `enable` = Logic not (Logic or (EngineInput is_playing, the stutter button)).
    (A ValueGate's Value output can't feed SubdivMap's Index inlet either.)
- PLAN_APPENDIX §A4 rows updated.

**Gates.** `just test` (+11 `DpadSubdiv.*`: registry, defaults, refusals, summaries; DPad off =
the raw pad with press/release; latch: solo cardinal on its tick, diagonal at once with no cardinal
gates, lock-out for 267 ms after rolling off until full release, opposite buttons cancel; a 10 ms
cardinal delay swallows a cardinal followed 5 ms later by its diagonal and commits a solo one on the
8th tick, once; delay mode reopens on the tick that reaches `release_delay_ms` without the extra
cardinal delay; the lock-out survives a recompile; Layer in zero and hold modes and as a two-way
shift; ValueGate's four modes, ramp timing, ramp 0, reopening mid-ramp; SubdivMap's 8 directions,
`changed` for one tick, latch on release, `none`, `repeat_hold` (also on the first press when it
equals `initial`), enable ignore-not-defer, recompile survival; through `Engine::process`: DPad →
Layer (LB) → main/shifted/filter SubdivMaps → LFO JB `subdiv` and `phase_180`, the filter bank and
a ValueGate locked out by x), `just rtsan` clean (the engine test ticks all four under RTSan),
`just swap-test` PASS (32/64/128), `just canvas-fps` 60.0 fps (paint 1.00 ms). Not checked in the
app: the new boxes and SubdivMap's nine settings in the settings panel. Not played yet.

**Try.** `just run`, View: bindings. DPad → Layer (`mod_a` from Button lb) → `none` → **SubdivMap**
→ Target `lfo.subdiv` (absolute), and SubdivMap `repeat_hold` → Target `lfo.phase_180` (an LFO JB
in the rig). Press D-pad directions: the wobble's note length follows; press the current one again
and hold: the LFO flips 180° until you let go. Roll a diagonal off to one side: nothing fires until
you release. Hold LB for a second SubdivMap on the `a` outlet (set its directions to 1/4T, 1/4Q, …).

**Gotchas for next session.**
- Existing bindings with a DPad now get latch (accepted: factory presets get remade before
  release). In the Dub + Looper Jam, pressing two drum pads at once is now a diagonal and plays
  neither; set its DPad to `off` if that matters before the remake.
- Ticks are one device block (1.33 ms at 64), so the delays are rounded up to whole ticks.
- ValueGate `ignore` on a continuous input jumps to the input on its first move after reopening.
- Out of scope (spec): the Timer block (`*_subdiv_timer`), Start+Select song playback, and
  jb.dpad_subdiv's phase reset on dotted/slow-triplet lengths (LFO JB and Stutter already lock to
  the grid on a subdivision change).

**Tried (2026-12-17):** tried in the app and confirmed by the human.

## QA pass A: Multimode Filter, Metronome, Drum Sampler, binding palette, blinks — 2026-12-11

From `PLAN_QA_A.md` (now in `archive/`), with the human's answers to the review.

**Built.**
- **Multimode Filter** (EQ & filters): Filter SVF is now a type of its own (`SvfFilterBlock`,
  no variant), as the only filter with LP/BP/HP/Notch. **JB LPF is the default Filter**, then
  Dual-SVF, OTA, Sallen-Key.
  - **Rig schema v4** (`rig_v3_to_v4.cpp`): every Filter whose variant is SVF or unset becomes a
    Multimode Filter with the same id, params and cords. The fixtures (v1) and the Wobble Bass /
    Synced Wobble factory files migrate on load; their Targets' `node_type` fallback now says
    `Multimode Filter`.
  - A variant swap SVF ↔ JB LPF is no longer possible (delete and insert instead).
- **In trim hidden where it does nothing:** blocks with no audio port-0 input (Metronome, Drum
  Sampler, both LFOs, Env Follower, Pitch Tracker) leave `trim_in` out of the catalog, so the
  inspector and Target menus don't show it. The node keeps the param (saved rigs unchanged).
- **Metronome Sub level** (`sub_db`, −24..0 dB, default −6; was a fixed −12 dB): the human
  couldn't hear the subdivision ticks. The ticks themselves worked.
- **Drum Sampler voice mode** (`padN_mode`, Retrigger | Overlap; Overlap on the clap, Retrigger
  on the rest): Retrigger fades the pad's sounding hits over 3 ms, starting on the new hit's own
  (mid-block, fractional) sample, so rolls no longer pile up. Only the pad's own hits are cut.
- **Binding palette sections:** every block now names one. **Gamepad** (Button, AnalogTrigger,
  Stick, DPad, Deadzone, SplitAxes, Rumble, moved from Utility), **Shape** (Scale, Curve, Smooth),
  **Logic** (Toggle, LongPress, Logic, Select, Menu, Layer, ValueGate), **Rig** (Target,
  GraphAction), then Tempo and Utility (Interval). The right-click Add menu has the same submenus.
- **Activity squares hold 100 ms:** the binding monitor counts each value's rising edges
  (`BindingProgram::monitorEdges`, audio thread, relaxed atomics); `Engine::getBindingEdges()`;
  the Bindings editor lights a Gate/Trigger square for 100 ms whenever the count changes, so a
  one-tick Trigger (1.3 ms) always shows. A count back at 0 (recompile) doesn't blink.

**Gates.** `just test` pass (+ `Presets.FilterSvfBecomesMultimode`,
`DrumSampler.RetriggerChokesThePadsLastHitOverlapLetsItRing` (defaults; choke from the new hit's
sample, smooth; overlap rings; other pads untouched; 1/16 rolls at blocks 1/7/333 never exceed two
voices), Metronome sub levels −6/−12/0 dB, binding groups for every block, edge counts in
`Bindings.LiveValuesForNumberBoxes`), `just rtsan` clean, `just swap-test` PASS (swap and edit at
32/64/128), `just canvas-fps` 60.0 fps (paint 0.83 ms). Seen in the app (`--no-audio`): the
Bindings palette's sections (Gamepad with Rumble, Shape, Logic, Rig, Tempo) and Multimode Filter
in the Rig palette. Not checked in the app: the blink hold (needs audio and a gamepad), the new
inspector rows (background clicks don't reach the window). Not heard yet.

**Try.** `just run`. Metronome with Subdivision 1/16, Sub level 0 dB: the ticks are as loud as
the beats. Drum Sampler: Tom roll 1/16, hold Tom: a tight roll; set Tom mode Overlap to hear the
old pile-up. View: bindings: tap a button wired to a Toggle and watch its `press` square flash.

**Gotchas for next session.**
- A user bindings file whose Target uses `node_type: Filter` as a fallback for an SVF node now
  falls back to JB LPF-type nodes; the node id still resolves first, so it only matters if the
  node was deleted.
- `trim_in` is filtered in `blockCatalog()` by the same rule `EffectNode::processNode` uses;
  a block that later gains an audio input 0 shows it again automatically.

**Tried (2026-12-17):** tried in the app and confirmed by the human.

## QA pass B: views, toolbar, zoom, arrange, hover help — 2026-12-11

From `PLAN_QA_B.md` (now in `archive/`), with the human's answers. Item 5 (tighter space
between the blocks and the canvas edge) is **not done**, at the human's request: it gets its own
review. What was found about it: the scroll margin has been 60 px since 6a; the big empty
space comes from `Canvas::centreOnBoxes()` centring a small rig on load and from the scroll
limit letting a rig that fits slide to either edge.

**Built.**
- **View button** (`ViewButton` in `app/Main.cpp`): its left third goes to the previous view,
  its right third to the next (rig, bindings, perform), its middle toggles **Split view**. A blue
  bar sits under the third of the view shown (under the first two in Split); dim `<` and `>`
  mark the sides. The label reads `View: split` in Split view.
- **Split view:** the Rig editor on the left, the Bindings editor on the right (each with its
  palette), a divider between. The editor last clicked is the active one: its side panel (the
  Inspector, or the binding settings) moves into the right column above the Gain Strip (the
  controller view hides), and Load/Save follow it. Choosing Perform leaves Split view. Editors
  have `setPanelExternal()`; the main window reparents the panels and gives them back.
- **Toolbar overflow:** nothing is squeezed any more. Items that don't fit move into a `>>`
  menu at the right end, in this order: status text, Theme, beat cells, Link, time signature,
  Audio..., Tap, BPM (Power, Load, Save, View, Learn and Play never hide). The menu offers what
  they did: the status as a line, Tempo +1 / -1 / +10 / -10 BPM, Tap tempo, a Time signature
  submenu, Link, the current beat, Audio settings..., Theme. The status text now shows on one
  line, whole, or goes into the menu; the toolbar re-lays out when it changes.
  `TransportBar::setHiddenParts` / `widthFor` / `addMenuItems` / `handleMenuItem`.
- **Gain Strip labels** run diagonally (45 degrees, reading up to the right, ending under their
  meter), so long block ids show whole. The label area is as tall as the longest id needs (at
  most 90 px); the meters start further right when the first labels need the room.
  `text::width()` added to `TextDraw.h`.
- **Per-pane zoom** (`app/ui/PaneZoom.h`): Cmd+= / Cmd+- (Cmd+0 resets) zoom whatever pane is
  under the pointer, each independently: the palettes (both share one), the Rig canvas, the
  Bindings canvas, the Perform view (Active Bindings and its big Gain Strip), the Inspector
  (and the binding settings panel). Steps of 12 %, 50-200 % for panels; canvases use their own
  zoom (as Cmd+scroll, 25-400 %, about the pointer). Panels zoom through YUP Component
  transforms, so their clicks and wheel follow. A `PaneInputFilter` (a `DesktopInputFilter`)
  sees the keys before the focused component. Saved in `Application Support/TubaRig/ui-zoom.txt`.
  `Canvas::zoomBy` / `setZoom`; `centreOnBoxes()` keeps the zoom.
- **Align / Distribute** (both editors, as in Max): **Cmd+Y** aligns the selection (a row takes
  the topmost box's y, a column the leftmost box's x, by how the centres spread);
  **Shift+Opt+Cmd+H / V** spreads 3+ boxes evenly (the outer boxes stay, equal gaps between
  edges). Maths in `engine/graph/Arrange.h`. **Cmd+Y is no longer Redo** (Shift+Cmd+Z is).
  Moves go through the new `edits::moveBlocks` / `bedits::moveBlocks`: one undo step, so
  dragging a multi-selection is now one undo step too (it was one per box).
- **Binding settings hover help** (`BindingSettingsPanel`): a help panel at the bottom, as in
  the Rig inspector: hovering the block's name shows what it does, a setting its default and
  description, a port its type and description. Texts in `engine/bindings/BindingDescriptions`
  (every block, setting, inlet and outlet); the palette hover help uses them too.
- **Port tooltips on both canvases:** rest the pointer on any inlet or outlet for 0.5 s: a box
  shows `inlet N: name (type)` and what it is for. Rig ports: `CatalogEntry::inputNames /
  outputNames / inputHelp / outputHelp`, from `engine/graph/descriptions/Ports.cpp` (specific
  texts: Input, Output, Gain's mod, Crossover bands, Mixer, Crossfade, LFO, Env Follower,
  gain-reduction outlets, the Gate's isGating, Stutter, Looper, Drum Sampler, Metronome) or a
  text for the port's kind. Binding ports: `bdescriptions::portText`. `Canvas::portHelp`.
- The Bindings view's status line no longer wraps (it's narrow in Split view).

**Gates.** `just test` (+5: `Arrange.*` align picks the axis, distribute evens the gaps,
`moveBlocks` is one undo step in both models; `BindingDescriptions.EveryBlockSettingAndPortIsDescribed`;
`Catalog.EveryPortHasATooltip`, every port of every block has an ASCII tooltip and the table
names only real ports), `just rtsan` clean, `just swap-test` PASS, `just canvas-fps` 60.0 fps
(paint 0.93 ms). Seen in the app (full-screen control): Split view with the panel in the right
column, the View button's bar, palette and inspector zoom, a canvas port tooltip, the binding
settings help (setting and block name), the overflow menu wide and narrow (Audio, Tap, time
signature, Link, beat cells and Theme collapse; BPM stays), Cmd+Y and Shift+Opt+Cmd+V on the
bindings then Cmd+Z (one step each; the saved bindings unchanged after), the diagonal Gain Strip
labels on 20 meters. Not checked in the app: the Perform view's zoom, Distribute H, popup menus
opened from a zoomed panel (their placement), the light theme.

**Try.** `just run`. Click the middle of **View**: Split view; click a block on either side and
the right column shows its panel. Point at the palette and press Cmd+= twice, Cmd+0 to reset.
Rest the pointer on an outlet. Select three blocks: Cmd+Y, then Shift+Opt+Cmd+H. Narrow the
window: toolbar items move into `>>`.

**Gotchas for next session.**
- Popup menus opened from a zoomed panel (Inspector pair/file menus, binding settings menus)
  are placed by YUP from the panel's target area; if they land off at 150 %+, convert the area
  with `getRelativeArea` to an unzoomed parent.
- In Split view the Inspector and settings panel are children of the main component, not of
  their editors; `setPanelExternal (false)` hands them back (leaving Split does it).
- The Gain Strip's stage deltas still crowd at very narrow slots (as before).
- A new Rig block with a second audio port or a mod outlet should get a line in
  `descriptions/Ports.cpp`; new binding blocks need their texts in `BindingDescriptions.cpp`
  (the tests fail until they have them).

**Tried (2026-12-17):** tried in the app and confirmed by the human.

## 9a. High-contrast theme (soothe3) and system display prefs — 2026-12-12

**Built.**
- `app/ui/ThemeData.h` (pure C++ + `yup_core`, shared by app and headless tests): `Mode` (`light`, `dark`, `highContrast`), `PaletteHex` with the `soothe3`-matched High Contrast palette (`#070c12` canvas, `#0b131d` panels, `#ffffff` ink/borders, `#070c12` inverted pill ink, `#b8c4d0` dim, `#7d8994` grey, `#1fa4ff` blue, `#ff3b5c` red, `#18c964` green, `#c06eff` violet mod, `#ffd60a`/`#ff9500` meter zones), WCAG 2.1 `relativeLuminance` / `contrastRatio`, and `accessibility.json` persistence (migrating legacy `appearance.txt` on first load).
- `app/a11y/SystemPrefs.h`, `app/a11y/SystemPrefs_mac.mm`, `app/a11y/SystemPrefs_stub.cpp`, plus `app/*.mm` ARC glob in `CMakeLists.txt`: reads and observes macOS `NSWorkspace` (`Increase Contrast`, `Differentiate Without Color`, `Reduce Motion`, `isVoiceOverEnabled`) live on the main thread.
- `app/ui/Theme.h` / `app/ui/Theme.cpp`: expanded `theme::Colors` (`surface`, `invertedInk`, `focus`, `meterYellow`, `meterOrange`); `Mode::highContrast`; `cycleMode()` (`Light -> Dark -> High Contrast`); `followSystemContrast` (auto-switches to High Contrast when macOS Increase Contrast is on); live system observer.
- UI updates: removed hardcoded meter zone colors in `app/ui/GainStrip.cpp` (now bound to `theme::colors`); panel backgrounds (`Palette`, `Inspector`, `BindingSettingsPanel`, `GamepadView`, `GainStrip`, toolbar) use `theme::colors.surface` for subtle depth against `paper`; `Differentiate Without Color` cues (rounded modulation ports and dashed modulation cords in `Canvas`, `! ` prefix and double border on error boxes, bound-param dot in `Inspector`, `!` and border on latched clip boxes in `GainStrip`, inverted white toggle checkboxes in High Contrast); toolbar `Theme` button cycles `Theme: light` / `Theme: dark` / `Theme: HC` (with full submenu + `Follow system Increase Contrast` in the `>>` overflow menu).
- Temporary `WORKAROUND(YUP_UPSTREAM)` in `MainComponent::paintOverChildren` and `TransportBar::paintOverChildren`: crisp 1-px `#ffffff` borders on toolbar/transport buttons and active-toggle indicator bars in High Contrast mode until YUP adds native high-contrast widget theming upstream.
- Logged YUP accessibility & keyboard gaps in `YUP_UPSTREAM.md`; `PLAN_ACCESSIBILITY.md` 9b–9e deferred until upstream YUP support lands.

**Gates.** `just build` clean (0 warnings, signed `'TubaRig Local Dev'`), `just test` PASS (+3 `Accessibility.*` tests: WCAG AAA/AA contrast ratios, `effectiveMode` with system Increase Contrast, `accessibility.json` round-trip & `appearance.txt` migration), `just rtsan` PASS, `just canvas-fps 5 --no-audio` PASS (60.0 fps, 1.07 ms mean paint).

**Try.** `just run-no-audio` (or `just run`): click `Theme: light` -> `Theme: dark` -> `Theme: HC` to see the `soothe3`-matched High Contrast mode (deep navy canvas, crisp white borders, vivid blue/red/green/violet accents, rounded mod ports + dashed mod cords). Toggle macOS System Settings -> Accessibility -> Display -> Increase Contrast or Differentiate without color while TubaRig is open to see live updates.

**Gotchas for next session.**
- `9b`–`9e` in `PLAN_ACCESSIBILITY.md` are intentionally paused waiting on `YUP_UPSTREAM.md` (`NSAccessibility`, `Button::keyDown`, `PopupMenu::keyDown`); when those land, revisit and remove the `WORKAROUND(YUP_UPSTREAM)` button-border overlays in `app/Main.cpp` and `app/ui/TransportBar.cpp`.
- Adding `.mm` files to `app/` requires a second Xcode build (`just build`) the first time so CMake's `CONFIGURE_DEPENDS` glob updates the Xcode project.

## YUP bump to d138723b — 2026-12-13

An upgrade task of its own (AGENTS rule 10, now: its own commit, directly on `main` is fine).
YUP `825dbebe` → `d138723b` (15 commits: plist entries, Button/PopupMenu keyboard, wheel dispatch,
YDSP/FFT speedups, cmajor, Linux fixes). `patches/yup/` is still empty.

**Built.**
- **Wheel under the pointer is native:** YUP now sends the wheel to the pressed component during
  a drag, else the one under the pointer (bubbling to parents). `app/ui/WheelUnderPointer.h` and
  its input filter in `MainWindow` are deleted.
- **Plist entries are native:** `app/Info.plist` (`CUSTOM_PLIST`) is deleted; `CMakeLists.txt`
  passes `MICROPHONE_USAGE` and `PLIST_ENTRIES NSLocalNetworkUsageDescription …`. The built
  `Info.plist` has the same three keys and values as before (microphone, local network, category).
- **High-contrast button borders are native:** the `WORKAROUND(YUP_UPSTREAM)` overlays in
  `app/Main.cpp` and `app/ui/TransportBar.cpp` are gone. YUP's theme already strokes every
  `TextButton` with the palette's `outline` role, so `theme::apply()` sets it to the ink (white)
  in High Contrast. TubaRig's accent bars (Power, Learn, Link) stay.
- YUP's new `Button::keyDown` (Space/Enter) and the improved `PopupMenu` keyboard navigation mean
  9d needs no button handler and no PopupMenu patch (`PLAN_ACCESSIBILITY.md` updated).
  NSAccessibility is still missing upstream.
- `YUP_UPSTREAM.md`: wheel, plist, Button and PopupMenu entries are `fixed upstream (d138723b)`.
  There's a new note on the native high-contrast outline. The accessibility layer and the 60 Hz
  pump stay open (`dev/granular_message_pump` exists upstream, but not in main).
- Fixed in passing: a `-Wmissing-field-initializers` warning on `CatalogEntry` that only the
  RTSan clang reported (from QA pass B).

**Gates.** `just configure`, `just build` (0 warnings), `just test` pass, `just rtsan` clean
(0 warnings), `just canvas-fps 5 --no-audio` 60.0 fps (paint 1.08 ms mean). Not checked in the
app: wheel scrolling over the canvas, palette and inspector without a click; High Contrast button
outlines.

**Try.** `just run`, don't click anything: two-finger scroll over the canvas, the palette and
the inspector (each scrolls). Theme: HC: toolbar and transport buttons have white 1-px outlines,
as before. Link's local network prompt still appears on first use.

**Gotchas for next session.**
- During a mouse drag, the wheel now goes to the pressed component (YUP), not the one under the
  pointer as with our old filter.
- A focused `TextButton` now clicks on Space/Enter: a key handler that wants Space (e.g. a future
  transport shortcut) must not leave a toolbar button focused.
- More Info.plist keys: add `key value` pairs to `PLIST_ENTRIES`; don't bring back `CUSTOM_PLIST`.

**Tried (2026-12-17):** tried in the app and confirmed by the human.

## UX batch 2: type-in values, bound params locked, window bounds — 2026-12-13

Seven notes from the human.

**Built.**
- **Right-click a number to type it** (Inspector; ctrl-click too): an `InPlaceTextEditor` over
  the row's bar, opened with the value (no unit; a choice param's name). Return commits as one
  undo step and recompiles; Escape cancels. `parseParamValue()` (`engine/core/Params.h`) takes a
  number with anything after it ignored (`-6 dB`, `250Hz`), a choice name (case-insensitive) or
  on/off for toggles; clamped to the range, integers rounded; anything else does nothing.
  Toggles and the Output pair menu don't open it (a click does them).
- **Bound params are locked:** a parameter a binding Target drives can't be dragged, clicked,
  double-clicked or typed into (a binding that takes it mid-drag stops the drag, and an open
  editor's commit is dropped). Hover help still shows, with "Driven by a binding" as its detail
  line. Learn can still drop a Target on it (that doesn't change the value).
- **Binding settings panel header:** the description wraps (up to 6 lines) and the settings
  start below it (`headerHeight()` follows the text and the panel's width), so id, type,
  description, settings, ports and the help box never overlap. Setting keys, values, port rows
  and the "not in the rig" line are clipped to one line. The text editor remembers the row it
  opened on (it used to work it back out from the fixed header height); a click in the help
  panel no longer opens a setting under it.
- **Window size and place persist:** `window-bounds.json` in Application Support (outer frame,
  screen points), written a second after the last move or resize and on quit; restored at
  startup after the window shows. `windowbounds::fitToScreens()` (`app/ui/WindowBounds.h`)
  keeps it on the screen it overlaps most, moved fully onto that screen's work area and sized
  between 640 x 400 and the screen; a window on an unplugged display is centred on the primary.
  Not saved while full screen or minimised. `--canvas-fps` and `--gamepad-rate` keep the default
  centred 1280 x 760 and never write the file. The frame comes from SDL, not `getBounds()`
  (YUP mixes frame and client area: YUP_UPSTREAM.md).
- **Gain Strip:** the dB stage deltas are gone; the meters reach down into their space.
- **Learn reveals what it drops:** in Split view (or whenever the Bindings canvas shows), a
  learnt block outside the visible part pans the canvas just enough to show it with a 30 px
  margin (`Canvas::reveal`, `arrange::revealShift`), at any zoom. Manual panning is untouched.
- The Rig palette's title is **effects** (was "blocks").

**Gates.** `just build` (twice, 0 warnings in our sources), `just test` (+4: `WindowBounds.*`
JSON round trip and rejects, fitting to one or two screens, off-screen, too big/small;
`ParamTyping.*`; `CanvasReveal.*`), `just rtsan` clean, `just canvas-fps 5 --no-audio` 60.0 fps
(paint 1.08 ms) and no bounds file written. Checked live: three launches keep the same bounds
(no drift); a seeded 200,150 1100 x 700 restores and resaves exactly; a seeded off-screen
5000 x 200 lands on the primary at full width x 400. Not checked in the app (automation can't
click or move YUP windows here): the type-in editor, the locked bound rows, the wrapped binding
header, the Learn pan, the Gain Strip without deltas.

**Try.** `just run`. Right-click Delay's Feedback, type 80, Return (cmd+Z undoes it). With the
Dub Delay Solo bindings, try dragging the blue Feedback row: nothing moves; hover still explains
it. Select a binding block with a long description in a narrow panel: it wraps above the
settings. Split view + Learn: push a stick while the bindings canvas is scrolled away: it pans to
the new Stick. Move and resize the window, quit, relaunch: it comes back there.

**Gotchas for next session.**
- `frameBounds()` reads the SDL window on macOS only (it matches the Cocoa window pointer);
  elsewhere it falls back to `getBounds()`, which can drift by the title bar.
- The window is placed after it shows, so a restored window may flash centred for a frame.
- A wrapped binding description longer than 6 lines is clipped (the help panel shows it whole).

**Tried (2026-12-17):** tried in the app and confirmed by the human.

## Batch 3: dry/wet outlets, Delay send, Dry thru, Stutter offset — 2026-12-13

**Built.**
- **One outlet layout for every block with a dry and a wet:** port 0 `dry` (left), port 1 the
  wet (right), not summed. `BlockInfo::dryWetOutputs` tells `EffectNode` about it: trim_out
  acts on the wet outlet only (the dry is untouched) and only the wet is metered. Bypassed, the dry
  outlet passes the latency-aligned input; the wet fades out (crossfade policies) or keeps
  ringing on what it holds, then stops (ring-out).
  - **Stutter** and **Looper** (Dual-head, Overdub): outlets swapped (`dry`, then `stutter` / `loop`).
  - **Delay** (Digital, BBD, Reverse, Freq-shift spiral, Dub) and **Granular** (Grain cloud):
    `dry` (the input, untouched) and `wet` (the repeats only). Digital's wet follows its input's
    width; the others are stereo.
  - **Octaver** (Sub, Sideband growl, Octave-up fuzz): `dry` and `wet` (the octave voice only).
    `StereoFxBlock` gained the layout (`dryWetOutputs()`, a per-sample `dryTick()`); the
    Octavers share an `OctaverBlock` base.
- **Delay send** (`delay_send`, -60 dB = off .. 0 dB, default 0, role `delay_send`) on all five
  Delay variants and Granular, replacing `mix`. It scales only what enters the delay, as a
  linear-gain ramp (20 ms). Turning it down lets the repeats already in the loop ring on.
  `dbToGainOrOff()` / `offLevelDb` in `Params.h` hold the "-60 dB means off" convention.
- **Dry thru** (`dry_db`, -60 dB = off .. 0 dB, default 0, role `dry`) on all three Octavers.
  It scales the dry outlet only. Fuzz's `mix` and Sideband growl's `blend` are gone.
  - Sideband growl's dry outlet is its Hilbert real branch (the horn through the same allpass
    as the wet, one sample late), so the two outlets summed never phase. Its wet is the
    phase-modulated horn: at Index 0 that is the allpassed horn, as at the source's Blend 100 %.
  - Sub's old Dry (-60..+6 dB) is now this param (-60..0 dB).
- **Stutter offset plays the slices earlier:** the grain clock runs up to 5 % of a bar ahead
  of the beat while the half-note capture stays on it.
  - Measured first: before, the offset moved both clocks, so only the cuts moved earlier. The
    material stayed on the grid, so each attack came later after its cut (the "later" the
    human heard).
  - Now the cut and the material move together: at 100 % in 4/4 a click recorded at beat 0.5
    repeats at k + 0.3, the window closes at k - 0.2, and the attack stays at the start of
    each repeat.
- **Editor:** dropping a dry/wet block on a cord wires both outlets to the cord's target
  (`edits::insertOnCord`; `CatalogEntry::dryWet`). Shift-drag extract accepts the wet cord too.
- **Rig schema v5** (`rig_v4_to_v5.cpp`):
  - Stutter / Looper cords swap `fromPort` 0 <-> 1.
  - Each Delay / Granular / Octaver cord from port 0 gets its port-1 twin to the same inlet
    (never twice; none when the old wet was silent).
  - The old knobs become levels, so dry + wet plays as before:
    - Delay / Granular `mix` (default 35 / 50 % when unset) becomes the wet's level in
      trim_out; below -24 dB, the rest goes into Delay send.
    - Fuzz `mix` and Growl `blend` become Dry thru and the wet's Output level.
    - Old trims move into Dry thru (the dry outlet has no trim now).
  - Exact for the Octavers, and for Delay / Granular mixes up to 50 % without trim_out. Above
    50 % the dry used to dip; it now stays at unity.
- **Hover help and tooltips:** every dry/wet outlet says "Dry (left)" / "Wet (right)" and to
  wire both. Delay send, Dry thru, the wet-only Out trim and the bypass behaviour are described
  per family. Offset now reads "earlier".
- **Factory presets:** Dub Delay Solo, Dub + Looper Jam and Synced Wobble bound a stick or
  trigger to `delay.mix`. Those Targets now drive `delay_send` (-12..0 dB, Scale blocks
  updated), and their notes say so. Their embedded rigs migrate on load.
- `just swap-test` wires both outlets of dry/wet blocks (`addWetCords`, like the editor) and its
  full-chain Delay keeps its old echo level (trim_out -4.4 dB for the old mix 30 %).
  `just drift-test` reads the Delay's wet outlet.
- Tests: `NodeRunner::runWet()` (the wet outlet, `dry` / `dryRight` beside it).

**Gates.**
- `just build` (twice, for the new files): 0 warnings.
- `just test` passes. New tests:
  - `DryWet.*` (7): ports and params of every dry/wet block. Delay send on all five Delays and
    Granular: the dry is bit-identical to the input at 0 / -60 dB and while it moves; the wet is
    silent at -60 (BBD under 1e-5, its hiss); Digital's wet scales exactly at -6 dB, with no dry
    in it. Turning the send down lets the repeats ring. Trim acts on the wet only. Bypass puts the
    input on the dry and silences the wet. A ring-out bypass keeps the tail on the wet, then stops.
    Octaver Dry thru: -60 = exact silence, -6 dB exact (Growl at its allpassed level within
    0.1 dB), and the wet is identical at every Dry thru. Variant swaps keep Delay send and Dry thru.
    Insert-on-cord wires both outlets, and extract still works.
  - `Presets.DryWetOutletsMigrate`: the swaps, wet twins (none duplicated, none for a silent
    wet, a missing fromPort read as 0), every mix / blend / trim conversion, the v5 round trip,
    and the stutter / echoes fixtures.
  - `Stutter.OffsetPlaysTheSlicesEarlier` (offset 0 / 50 / 100 %: clicks at k + 0.5 - shift
    within 0.25 sample, cuts at k - shift) and `Stutter.BypassedDryIsTheInputWetIsSilent`.
  - Updated: Echo, Stutter, Looper, Overdub, TimeFx, PitchFx, TempoSync, Bindings, RigEdits and
    Perform tests read the outlets the new way. The tooltip test checks every dry/wet outlet
    says Dry (left) / Wet (right).
- `just rtsan` clean (0 warnings; fixtures and factory presets rendered and ticked).
- `just swap-test` PASS (swap and edit at 32/64/128; ring-out deletes match no-swap,
  "delete held Stutter" +11.6 dB as before).
- `just canvas-fps 5 --no-audio` 60.0 fps (paint 1.13 ms).
- `just drift-test` PASS (Delay Digital, Stutter and Looper unchanged).
- Not heard yet, and not seen in the app: the two-cord inserts and the new outlet order on the canvas.

**Try.** `just run`, drop a **Delay** on a cord: two cords leave it (dry left, wet right). Turn
**Delay send** down while playing: your sound stays, the echoes already going ring out, no new
ones start. **Octaver**: Dry thru -60 = only the octave voice; wire only the wet outlet to an
Output for a separate synth feed. **Stutter**: Offset 100 % with Active on: each repeat now
starts a little before the beat with its attack right at the cut.

**Gotchas for next session.**
- A bindings file (yours, not a factory one) with a Target on a Delay's / Granular's `mix`, or
  on Octave-up fuzz `mix` / Sideband growl `blend`, now shows red (unresolved). Retarget it
  (e.g. `delay_send`). Bindings have no migration for it.
- Out trim on a dry/wet block is the wet's level only: the dry outlet of a Delay can't be
  turned down on the block (use a Gain or Mixer after it); the Octaver has Dry thru.
- A dry/wet block with only its dry outlet wired plays no effect. The editor wires both on
  insert; hand-made cords and old one-cord rigs (migrated) are the cases to watch.
- The meters (canvas, Gain Strip) of dry/wet blocks show the wet outlet.

**Tried (2026-12-17):** tried in the app and confirmed by the human.

## Batch 4: RissetDrop — 2026-12-13

A port of the human's RissetDrop plugin (github.com/jbaylies/RissetDrop, MIT): the Risset
eternal accelerando, the rhythmic Shepard tone. Cloned to `/tmp`, ported, the clone removed.

**Built** (`engine/blocks/Performance/`, Performance section, right after Looper).
- `RissetEngine` / `RissetHistory`: the plugin's `source/dsp` engine and mipmapped history
  buffer, kept as close to the source as possible (MIT headers kept). Changes:
  - namespace `tubarig::risset`; no UI telemetry (TripleBuffer) and no Mix: `process()` returns
    the voices and the dry -> wet fade separately;
  - `reset()` doesn't zero the 2 x 21 s history on the audio thread: `HistoryBuffer::restart()`
    makes reads before it silent, per mipmap level past its filters' reach;
  - `remainingSeconds()` for the tail estimate.
  - Checked against the original compiled from the clone: **bit-identical output** over 25 s
    of a riff with drops, a re-engage, ±rate, Varispeed and Pitch lock, Freeze and Live capture,
    48 and 96 kHz, 256- and 117-sample blocks. The source's own harness passed 28/28.
- **RissetDrop** block (`RissetDropBlock`, ring-out, zero latency):
  - Two outlets (Batch 3): port 0 `dry`, the input untouched (**Dry mode** Thru, default) or
    faded out under the drop (Gated: dry + wet = the plugin at Mix 100 %); port 1 `wet`, stereo,
    only the voices (exactly 0 while idle). Out trim and the meter act on the wet only.
  - Params: Drop, Rate (−4..+4 oct/bar, default +1), Ramp (0.25–32 beats, 4), Loop (1/4 beat …
    4 bars, default 1 bar), Voices (3–8, 5), Focus (35 %), Return (On grid | Free), Mode
    (Varispeed | Pitch lock), Capture (Freeze | Live), Dry mode (Thru | Gated). The engine smooths
    Rate (two 40 ms one-poles), Focus and Mode (20 ms); the rest is read at a drop or release.
  - Tempo, metre and position from the engine's clock (`tempo::BeatTracker`, so the grid runs on
    at the tempo while the transport is stopped); the plugin's Host/Manual tempo params are gone.
  - Loop's bar choices are bars of the current metre (the plugin's "1 bar" was always 4 beats).
  - Bypass releases the drop (the return still plans its landing), then the ring-out bypass stops
    the block once the wet is silent. Tail estimate: 0.05 s idle; the remaining return + landing;
    while dropping, ramp + max (3 loops, 3 s) (capped at 12 s, so a deleted ghost plays about one
    return's length, then fades).
  - Dropped on a cord, the editor wires both outlets onward (the existing `dryWet` path).
- Descriptions and port tooltips (`TimePerformance.cpp`, `Ports.cpp`).
- Fixture `risset_drop.tubarig.json` (Live + Gated, and an 8-voice Pitch lock / Free / −1 oct/bar
  one in parallel) with `bindings/risset_bars.tubabind.json` (drop toggles every bar), rendered
  by `just rtsan` at 137 BPM.

**Gates.** `just build` (twice; 0 warnings in our sources), `just test` (+12 `RissetDrop.*` and
conformance: catalog/registry place/ports/defaults/loop lengths; dry = input exactly and wet
exactly 0 idle, sounding, then exactly 0 after landing at 44.1/48/96 kHz × blocks 1/7/333/2048;
Gated engage seamless (dry + wet = input within 2e-3 on a loop-periodic tone) and an on-grid
landing within 1e-3 samples; the ladder an octave apart in Varispeed (100/400 Hz from a 200 Hz
tone), gone in Pitch lock; Rate in oct/bar at 90 and 140 BPM, both signs; Return Free = Ramp; Live
refreshes once per loop, Freeze never; mono in gives L = R; bypass releases then silence; reset
forgets the history; tail estimate covers the return; insert on cord wires both outlets),
`just rtsan` clean (fixture rendered), `just swap-test` PASS (swap and edit at 32/64/128),
`just canvas-fps 5 --no-audio` 60.0 fps (paint 1.12 ms). Not heard yet; not seen in the app.

**Try.** `just run`, drop a **RissetDrop** (Performance) on the cord after Input: two cords
leave it. Play a riff in time with the toolbar tempo, turn **Drop** on: the last bar keeps
accelerating forever; turn it off on (or a little before) a downbeat: it eases back and lands in
time. Dry mode Gated replaces your live sound during the drop. Rate −1 for an endless slowdown;
Pitch lock keeps the pitch; Capture Live lets new playing come through. Bind it: Button →
Target `rissetdrop.drop` (absolute).

**Gotchas for next session.**
- **Upstream finding (the original does the same, so not changed here):** with Return On grid,
  the return often *doesn't* land on the grid at fast rates. Each landing target's allowed return
  length is only 1.5–2 × |Δ| / speed (the speed cap below, the monotonic limit above), so the
  landing error sweeps a small part of the loop and a zero crossing exists only for some bar
  phases of the drop. E.g. Rate 2 oct/bar, Ramp 2 beats, Loop 1 bar, held 7.8 s at 120 BPM:
  aligned only when the drop starts on beat 4 of a bar (the harness's `voices_*` timing), not
  on beats 1–3. Worth a look in the RissetDrop repo (widen the window, or allow a slower sweep).
- Each instance holds ~32 MB of history at 48 kHz (~64 MB at 96 kHz), allocated in prepare().
- Drop is read once per block (as every binding-driven param).

**Follow-up (2026-12-13): new RissetDrop defaults**, at the human's choice: Rate 0.1 oct/bar
(was +1), Ramp 4 beats (unchanged), Loop 2 bars (was 1 bar), Voices 4 (was 5), Focus 16 %
(was 35 %), Capture Live (was Freeze), Dry mode Gated (was Thru). So a fresh RissetDrop
replaces the live sound during a drop and keeps re-capturing it. Tests that relied on the old
defaults now set them explicitly. `just build`, `just test`, `just rtsan` pass.

**Tried (2026-12-17):** tried in the app and confirmed by the human.

## Batch 5: tooltips, multi-cable drops, view memory, doubled names, idle CPU — 2026-12-13

Seven notes from the human, with their answers (multi-cable drops mix the sources and feed
every target; the canvas scroll is restored at launch only; all doubled names; a Release run).

**Built.**
- **Port tooltips while dragging a cable:** resting on a port while dragging a cord shows its
  tooltip (not the port the cord starts from).
- **Tooltips clear the pointer:** placed from the pointer as well as the port: below an outlet,
  at least 26 px under the pointer's tip (the arrow hangs ~20 px down and right of it), above
  an inlet; flipped at the view's edges, beside the arrow if neither fits.
- **Multi-cable drops (both views):** a dragged box or palette preview lights every cable its
  outline touches: blue where mouse-up inserts it, red where not. Release inserts into all the
  blue ones in one undo step (`edits::insertableCords` / `insertOnCords`, `bedits::` the same;
  `Canvas::onDroppedOnCords`, `canDropOnCords`, `getDropCords`).
  - Rig: each cable's source feeds inlet 0 (they mix), outlet 0 (and a dry/wet block's outlet
    1) feeds each target, no duplicates. Chosen greedily, nearest the box's centre first; a
    cable that would loop with those already chosen (two cables in series) stays red.
  - Bindings: an inlet takes one wire, so only wires from the same outlet as the nearest go
    blue (that source feeds inlet 0, outlet 0 feeds every target).
- **The view and canvas scroll persist:** `view-state.txt` in Application Support (view, split
  or single, both canvases' offsets), written on quit, restored at launch; zoom was already in
  `ui-zoom.txt`. `--rig` / `--bindings` centre their canvas instead, and a file loaded with
  Load... centres its canvas when it is next shown (`centreNextRebuild()`); `--view` still
  overrides the saved view. The benchmark modes neither read nor write it.
- **Learn** sits on the right of the toolbar, left of Theme (left of `>>` when Theme overflows).
- **Doubled names gone** (rig schema **v6**, `rig_v5_to_v6.cpp`): `Noise Gate` and `Env
  Follower` have no variant (were `Gate`, `Follower`); Pitch Shifter `Shifter` is now
  **Two-tap**; Bitcrusher `Pitch-hold crush` is now **Pitch-hold**. Old rigs (and the
  Performances' embedded rigs) migrate on load.
- **Idle CPU:** the main window no longer repaints itself whole 60 times a second.
  - The canvases repaint every frame only while the engine runs (power on and audio started),
    else when something changes. The Bindings canvas repaints when a value moves or a square
    blinks; Active Bindings when a row changes or is highlighted; the Gain Strip while live or
    when the rig changes; the transport strip when the lit beat cell or a readout changes; the
    gamepad view on gamepad events. Port tooltips use a one-shot timer.
  - The gamepad thread sleeps 10 ms between polls while no gamepad is open (1 ms with one).
  - The benchmarks (`canvas-fps`, `gamepad-rate`'s redraw phase) still repaint everything
    every frame (`setRedrawing (true)`), as the worst case.
- **`just run-release`:** builds the app in Release (`build/Release/TubaRig.app`), signs it as
  `just build` does (same identity, so the Microphone permission stays) and opens it.

**Gates.** `just build` (0 warnings), `just test` pass (+ `RigEdits.InsertOnSeveralCords`:
parallel cords both, series cords only the first, no outlet none, one undo step, a dry/wet
block's two outlets to every target once; `BindingEdits.InsertOnSeveralWires`: same-outlet
wires only, one undo step; `Presets.DoubledVariantNamesMigrate`), `just rtsan` clean (0
warnings), `just swap-test` PASS (swap and edit at 32/64/128), `just canvas-fps 5 --no-audio`
59.6 fps PASS (paint 1.22 ms). CPU, Debug build, `--no-audio` (static, like power off), measured
with `top`: **~3 %** of a core idle, against ~35 % for the same app repainting the whole window
every frame (`--canvas-fps`, its 20-box rig: the old behaviour). Checked by the human in the
app: tooltips while dragging and their placement, multi-cable drops (parallel and series), the
view and scroll restored after a relaunch, Learn left of Theme. Playing live: `just run-release`
under 40 % of one core, `just run` (Debug) 75-110 %.

**Try.** `just run`. Drag a cable from an outlet and rest on an inlet: its tooltip shows, clear
of the pointer. Build two parallel paths into one Output and drag a Reverb across both cables:
both light blue; drop: both paths feed the Reverb, which feeds the Output (Cmd+Z undoes it in one
step). Drag a box across two cables in series: the second lights red. Switch to Split view, scroll
both canvases, quit, relaunch: same view, same place. Power off: Activity Monitor shows TubaRig
near idle. `just run-release` for playing.

**Gotchas for next session.**
- Anything that paints engine state must now repaint itself (or be covered by the editors'
  `live` repaint): the main window no longer repaints everything each frame.
- `view-state.txt` holds screen offsets: a much smaller window at the next launch can leave the
  boxes off screen (scroll back; the clamp lets the view return).
- A bindings file Target whose `node_type` fallback named a variant isn't affected (fallbacks use
  the type), but a Graph Action `variant name` naming `Shifter` or `Pitch-hold crush` now
  finds nothing (none in the factory presets).

**Tried (2026-12-17):** tried in the app and confirmed by the human.

## 10a. MIDI in: devices, MIDI... window, monitor, input blocks, Learn — 2026-12-13

First sub-step of milestone 10 (`PLAN_MIDI_OSC.md`, from the human's answers: inputs CC, notes,
bend, program, pressure; no relative encoders, NRPN or 14-bit; no MIDI clock; bindings only).

**Built.**
- `engine/io/Midi.h/.cpp`: `MidiInEvent`, `MidiInQueue` (SPSC), `IoDirectory` (open devices:
  identifier, name, slot; `find` matches the identifier, then the name), `MidiInputState`: per
  device slot (16) and channel, plus an **any device** slot and an **omni** channel that every
  event also updates: CC values and counts, held notes (aggregates count holders), velocities,
  note on/off counts, bend (-1..1), channel and poly pressure, program and its count. All notes
  off / all sound off release a channel; `releaseDevice()`. Clock, sysex and active sensing are
  ignored. `describeMidi()` for the monitor ("ch1 CC 7 = 64", "ch2 Note On C3 vel 100": middle C
  is C3). `midiOwner()` (FNV-1a of a block id, for 10b).
- Binding blocks, palette section **MIDI** (after Gamepad; `engine/bindings/blocks/MidiBindingBlocks`):
  **MidiCC** (value 0..1, `changed`), **MidiNote** (note or any: gate, velocity, note, press,
  release; a tap inside one tick still gives press, release and one tick of gate; any note's
  release fires when the last note lets go), **MidiBend**, **MidiProgram** (index 0 = program 1,
  `changed`), **MidiPressure** (channel or poly; poly note -1 = the last note). Every block has
  `device` (a new `SettingSpec::Kind::midiIn`: "any" by default; stores `device` and `device_id`)
  and `channel` (omni, ch1..ch16). Triggers come from the event counters (never on the first
  look, a recompile or a change of what it reads).
- The compiler resolves device settings against the Engine's `IoDirectory` (identifier first,
  then name; "any" always resolves). A device that isn't on makes the block idle and **red**
  (unresolved, like a Target); `Engine::setIoDirectory()` recompiles the bindings, so plugging
  the device in turns it back on. `BlockConfig::device`, `owner`; `BindingEnvironment::midi`;
  `Engine::process (…, pad, midi)`.
- App: `app/io/MidiDevices` opens each switched-on, connected input with its own callback (a
  CoreMIDI thread) and a slot kept for the session; the callback pushes into the slot's audio
  queue (AudioEngine drains it into its `MidiInputState` every block) and UI queue (monitor,
  Learn). A device that goes away (or is switched off) sends a "released" marker, so its notes
  let go. Hot-plug via `MidiDeviceListConnection`. Saved in `midi-devices.json`.
- **MIDI...** toolbar button beside Audio... (both go into `>>` together): `app/ui/MidiWindow`,
  one row per input with an on/off box; devices switched on but not connected stay listed, greyed.
- **Monitor** (`app/ui/MidiMonitorView`) under the gamepad view (at most half the column): each
  open device's name and its last 6 messages. Hidden in Split view, like the gamepad view.
- **Learn** (`BindingEditor::learnFromMidi`): a note, a CC that moves (two different values), a
  bend past a quarter, a program change or pressure drops its block with that device, identifier
  and channel; each control once per Learn.
- Settings panel: a device menu ("any device", the open devices, the current one marked
  "(not on)" when it isn't); a red MIDI block says "MIDI device X isn't on".

**Gates.** `just test` (+8 `Midi.*` / `MidiBindings.*`: the state's devices, channels and
aggregates, velocity-0 note-ons, all notes off, device release, bend extremes, ignored clock and
bad slots; monitor text; registry, labels, a bad channel refused; two devices with the same name
on the same channel told apart by identifier, a third by name, any, an unplugged one red and
resolved when it appears; CC `changed` once per message, not on the first look or a recompile;
notes held, velocity, any note, taps inside a tick; bend, program, pressure, no MIDI = idle; all
five through `Engine::process` with `setIoDirectory` resolving), `just rtsan` clean (that engine
test runs under RTSan), `just swap-test` PASS, `just canvas-fps 5 --no-audio` 60.1 fps (paint
1.25 ms). Not checked with hardware (no MIDI device connected this session): the human checks
with the SoftStep2.

**Try.** `just run`, plug in the SoftStep2, click **MIDI...** and tick it: it appears under the
controller view, and pressing keys shows their messages there. View: bindings, Learn on, press a
SoftStep key (a note or CC, depending on its preset): a MidiNote / MidiCC block drops for that
device and channel; wire it to a Target.

**Gotchas for next session.**
- YUP's stock Audio settings window has a MIDI inputs section of its own (AudioDeviceManager's);
  TubaRig doesn't use it. Switch devices on in MIDI... instead.
- A message reaches the bindings on the next device block (≤ 1.3 ms at 64 samples).
- MIDI input slots are kept for the session; more than 16 different inputs switched on in one
  session reuse closed slots.

## 10b. MIDI out: CC Out, Note Out, Program Out, the virtual port — 2026-12-13

**Built.**
- Binding blocks (MIDI section): **MidiCCOut** (in `value` 0..1 → 0..127; sends once when it
  starts, so the gear matches, then on each 7-bit change; nothing while unwired),
  **MidiNoteOut** (in `gate`, `velocity`, `note`; note-on while the gate is on and the note is
  playable, note-off when it goes off, a new note while on = off then on; unwired inlets use the
  `note` and `velocity` settings; `note_in` hz reads the note inlet as a frequency, rounded to the
  nearest note, so EngineInput `pitch_hz` plays a synth from the tuba; 0 Hz stops the note),
  **MidiProgramOut** (on each rising edge of `trigger`: the `program` inlet as an index, or the
  setting 1..128). Each has `device` (new `SettingSpec::Kind::midiOut`, default **TubaRig**) and
  `channel` (ch1..ch16; no omni). An output that isn't on makes the block red, as for inputs.
- `MidiOutRequest` / `MidiOutQueue` (audio thread → sender), `TickContext::sendMidi`,
  `Engine::setMidiOutQueue`, `BindingEnvironment::midiOut`; requests carry the block's `owner`.
- `MidiDevices` gains outputs: switched on in MIDI... (an Outputs section) and saved in
  `midi-devices.json`; a sender thread (1 ms) drains the queue and sends with
  `MidiOutput::sendMessageNow`, logging each message for the monitor ("out  ch1 CC 74 = 64", in
  blue; an input and output of the same name share one monitor entry). It keeps the notes it
  started: a deleted Note Out block's notes stop (the main window posts the live block ids on every
  bindings change), as do an output's when it is switched off, and all of them at power off.
- **Virtual output "TubaRig"** (`MidiOutput::createNewDevice`), on by default, listed first under
  Outputs: other apps on this Mac see it as a MIDI source. TubaRig never lists it as one of its
  own inputs (no feedback loop).

**Gates.** `just test` (+5: output blocks registered, described, labelled `TubaRig ch1 1`, no
omni, an unknown output red; CC Out once at start, then only on 7-bit changes, with its slot,
status, owner; Note Out as MIDI thru from a MidiNote (on, legato off+on, off), settings when
unwired; hz → nearest note (440 → 69, 55 → 33, 43.65 → 29) and 0 Hz stops; Program Out once per
press, 2 bytes; all three through `Engine::process`, each once on the virtual port), `just rtsan`
clean (the engine test with the output blocks), `just canvas-fps` PASS. Not checked with hardware
or another app: the human checks the virtual port (e.g. in Live) and an output device.

**Try.** `just run`, MIDI...: **TubaRig** is ticked under Outputs. In Live, set a MIDI track's input
to TubaRig. View: bindings: Button a → **MidiNoteOut** (note 48): pressing A plays C2 in Live; the
monitor shows `out  ch1 Note On C2 vel 100`. For the tuba as a synth: **EngineInput** (signal
`is_playing`) → Note Out gate and EngineInput (`pitch_hz`) → its note inlet, `note_in` hz.

**Gotchas for next session.**
- Note Out follows the tracked pitch note by note; a glide becomes a run of notes (no pitch bend out).
- Power off releases sounding notes, but a Note Out whose gate stays on doesn't resend at power on.
- Unplugging an output with notes sounding can't send their offs (the device is gone).

## 10c. OSC out — 2026-12-13

OSC input waits until a user asks for it (the human's call); this is send only, for e.g. the
human's program that drives WS2812B LEDs through a Teensy.

**Built.**
- `engine/io/Osc.h/.cpp`: YUP has no OSC module (YUP_UPSTREAM.md), so TubaRig encodes OSC 1.0
  messages itself: address and type tags padded to 4 bytes, big-endian float32 / int32 (rounded),
  boolean as the T/F tag, or no argument. No bundles. `OscOutRequest` / `OscOutQueue` (address,
  host, port, type, value; trivially copyable), `describeOsc`, `isValidOscAddress`.
- **OscSend** binding block (palette section **OSC**): in `value`, `send` (Trigger); settings
  `address` (default /tubarig/value), `host` (127.0.0.1), `port` (9000), `arg_type`
  (float | int | bool | none), `mode` (change: sends whenever the value changes, at most `rate_hz`
  times a second, default 60, 0 = every change, the last value always arriving; trigger: only on
  `send`), and `send` always sends at once. Bad addresses, ports and choices are compile errors.
- `Engine::setOscOutQueue`, `BindingEnvironment::osc`, `TickContext::sendOsc`.
- App: `app/io/OscOutput`, a sender thread (2 ms) that encodes and sends each message with a
  `yup::DatagramSocket`; the monitor under the gamepad view gets one entry per destination
  ("OSC  127.0.0.1:9000") once something has been sent there, with the sent messages.
- The settings panel shows a text setting's default (dim) when it isn't set.
- YUP_UPSTREAM.md: no OSC module; the stock Audio settings window's MIDI section does nothing in
  TubaRig.

**Gates.** `just test` (+5 `Osc.*` / `OscBindings.*`: exact bytes for float, int, T, F and no
argument, a 4-character address getting 4 zero bytes, refusals; registry, label, bad settings
refused; change mode: once at start, nothing while unchanged, 9-11 messages over a 100 ms sweep at
100 Hz with the final value arriving, every change at rate 0; trigger mode and the send inlet, one
per press; through `Engine::process`, an Interval sending 9 messages in 1 s), `just rtsan` clean,
`just swap-test` PASS (32/64/128), `just canvas-fps 5 --no-audio` PASS. Seen in the app (full-screen
control, `--no-audio`): the MIDI... button, the MIDI and OSC palette sections, the MIDI Devices
window (two USB MIDI Device ports as inputs and outputs, TubaRig virtual ticked), ticking an input
adds it to the monitor under the controller view ("(nothing yet)"); unticked again after. Not
checked: real MIDI traffic, OSC reaching another program (the human checks with the SoftStep2 and
their LED program).

**Try.** `just run`, View: bindings. Drop an **OscSend** (OSC), set its address (e.g.
/leds/brightness) and port to what your LED program listens on; wire AnalogTrigger right → its
`value`. Squeeze RT: the monitor shows `OSC  127.0.0.1:9000` with the values going out.
For one-shot messages: `arg_type` none, `mode` trigger, Button press → `send`.

**Gotchas for next session.**
- One argument per message. Several values (e.g. r, g, b) need several OscSend blocks, or a
  multi-argument block later.
- A host name is resolved on the sender thread for each message; an unknown host only counts a
  failure (`OscOutput::getFailures()`, not shown in the UI yet).
- OSC Send ticks with the bindings: nothing is sent with power off or `--no-audio`.

**Fix (2026-12-13), found by the human:** choosing OscSend's Type turned the block into a block of
type "float" (or int, bool, none): binding settings are stored as properties of the block's tree,
beside its own `id`, `type`, `x`, `y`, so a setting named `type` overwrote the block's type, the
bindings stopped compiling and every live value on the canvas went blank. The setting is now
**`arg_type`** (same choices). New test `OscBindings.SettingsNeverOverwriteTheBlocksOwnProperties`:
no block's setting may be named id, type, x or y, and setting arg_type through the editor keeps the
block an OscSend. Checked by the human: MIDI works, and after the fix all four arg_types (float,
int, bool, none) reach Max.

## 11a. AI control: the control server, read tools, tubarig-mcp — 2026-12-15

First sub-step of milestone 11 (`PLAN_AI_CONTROL.md`, the plan the human approved: an AI client
edits the rig through the editor's own edit functions, live on the canvas). This one only reads.

**Built.**
- `engine/control/` (yup_core only, apart from the handler):
  - `ControlProtocol`: the tool list (name, title, description, JSON Schema) shared by app and
    bridge; `control.json` (port, token); the wire format (one request per connection, a JSON
    line each way); tokens (128-bit, `std::random_device`, constant-time compare); a JSON
    writer that writes doubles to 6 significant digits (YUP's writes a float's 32.5162 as
    32.516199999999998).
  - `ControlSocket`: `Server` (a thread on 127.0.0.1, an ephemeral port, refuses a wrong token),
    `call()` (the client), `readLine` / `writeLine`.
  - `Mcp`: `McpSession`, the MCP stdio server: initialize (protocol 2024-11-05, 2025-03-26,
    2025-06-18; instructions about TubaRig), ping, tools/list (answered without the app),
    tools/call (forwarded; app errors come back as `isError` text, unknown tools as -32602).
  - `ControlHandler`: the eight read tools over a `Context` (rig, bindings, the app's status,
    meters). `status`; `list_effect_blocks` / `describe_effect_block` (from `blockCatalog()`:
    variants, ports with their tooltips, params with ranges, units, choices, help; a near miss
    suggests the right name); `get_rig` (every param's current value, choices by name, toggles
    as bools, cords with indices); `list_binding_blocks` / `describe_binding_block`;
    `get_bindings` (settings, summaries, wires with port names); `get_meters`.
- **`tubarig-mcp`** (`mcp/Main.cpp`, its own target, no engine): reads `control.json` per call;
  when the app isn't reachable every tool says to open TubaRig and turn AI on.
- App: `app/io/AiControl` (starts/stops the server, writes `control.json` owner-only, runs each
  request on the message thread and gives up if the app is closing or the toggle goes off);
  **AI: off / AI: ON** toolbar button left of Learn (hides third, after status and Theme, into
  `>>` as "AI control (tubarig-mcp)"), a status line flash, a High Contrast accent bar. Off at
  every launch; a benchmark instance never touches another instance's `control.json`.

**Gates.** `just build` 0 warnings; `just test` pass (+10 `Control.*`: every tool described,
schema-valid and handled; wire format and JSON writer round trips (escapes, UTF-8, 0.1f reads
0.1); every catalog type and variant listed and described with its params and ports; near-miss
names; `get_rig` on the gain chain plus a choice/bypass block and an uncompensated cord;
every binding type described; `get_bindings` on the stutter fixture; status and meters; the MCP
session (versions, notifications, tools/list, forwarding, unknown tool/method, parse error); the
loopback server (token refused, a restart's new token, stopped = unreachable); a 500 kB reply
arrives whole); `just rtsan` clean; `just swap-test` PASS; `just canvas-fps 5 --no-audio` 60.1 fps
(paint 1.14 ms). Checked live (full-screen control, `--no-audio`): AI: ON writes `control.json`
(-rw-------), `tubarig-mcp` read status, the Synced Wobble rig and bindings, a Filter's
description and the meters; AI: off and quitting remove the file. Not tried from a real AI
client (Claude Code / Desktop) yet.

**Try.** Once: `claude mcp add tubarig -- /Users/jbaylies/Documents/TubaRig/build/Debug/tubarig-mcp`.
`just run`, click **AI: off** (it reads **AI: ON**), then ask Claude "what's in my TubaRig rig?"
or "which blocks could make a dub siren?".

**Gotchas for next session.**
- YUP's `StreamingSocket::read (…, false)` leaves the socket non-blocking: big writes need
  `control::writeLine` (YUP_UPSTREAM.md).
- Tools run on the message thread: a tool must stay quick (reading models), or the UI stalls.
- Meters read nothing without audio (`--no-audio`, power off); `get_meters` says why.
- A new tool needs its entry in `tools()` and a branch in `handle()`; the tests fail otherwise.
- Next: 11b, the rig edit tools with reveal, flash and pacing.

## 11b. AI control: live rig edits — 2026-12-15

**Built.**
- Eleven edit tools in `control::Controller` (`engine/control/ControlHandler`), each through
  the editor's own `edits::` function and one undo step: `add_block` (x/y, `near` a block, or
  below the lowest; never on top of a box), `delete_blocks` (closes gaps as the editor does),
  `connect` / `disconnect` (by index or ends), `insert_on_cord`, `set_param` (number, choice
  name, true/false; clamped), `set_variant`, `move_blocks`, `undo` (steps), `begin_batch` /
  `end_batch`. Refusals say why (no such block or param with the real ids listed, port ranges,
  kinds differ, exists, would loop, a block with no outlets, wrong variant with the real ones).
- **Batches are one undo step:** `end_batch` undoes the batch's own steps and, if that lands
  exactly on the rig it started from, replays the end state as one step
  (`edits::replaceAll`). Steps are counted by rig snapshots, not YUP's transaction count (its
  500 ms grouping timer adds empty transactions). A rig also edited by hand in between keeps
  separate steps.
- **Safety:** a decibel param (not thresholds) rises at most 6 dB per call (`limited` in the
  reply); `set_param` on a param a binding drives warns, naming the Target.
- `get_rig` gains `driven_by_bindings` per block: live value and Target ids
  (`Engine::getBoundParams`), so the AI no longer mistakes saved values for live ones.
- App: each edit commits (`RigSession::commit`, recompiling unless only positions moved),
  shows the Rig canvas if hidden (Split view from Bindings), and `RigEditor::highlight` pans to
  and flashes the blocks touched. Edits are paced 150 ms apart on the server thread
  (`AiControl::editPaceMs`). Turning AI off drops an open batch.
- The MCP instructions explain the edit workflow; edit tools carry readOnly/destructive hints.

**Gates.** `just build` 0 warnings; `just test` pass (+5 `ControlEdits.*`: add / insert (dry
and wet both onward) / connect refusals / mod cord / disconnect / delete closing the gap;
placement never stacks boxes; set_param units, text, toggles, clamping, the 6 dB limit, choice
names, bound-param warning and `driven_by_bindings`; variant, move (no recompile), undo 3
steps back to the original; a 6-step batch folds to one step that undoes to the original and
redoes to the build, a batch with a hand edit doesn't fold and loses nothing); `just rtsan`
clean; `just swap-test` PASS; `just canvas-fps 5 --no-audio` 60.0 fps (paint 1.14 ms). Live
(full-screen control, `--no-audio`, the human's Synced Wobble rig): a batch put a Chorus and a
Phaser between the last Limiter and the Output, set the Phaser's notches, was refused a cord
out of the Output, was limited +6 dB on a trim; each step panned and flashed on the canvas;
the batch folded; one `undo` put back the rig file byte for byte. Not tried from a real AI
client yet.

**Try.** `just run`, AI: ON. Ask Claude: "add a phaser and a reverb before my output, phaser
slow and deep". Watch the boxes arrive; cmd+Z takes the whole build back.

**Gotchas for next session.**
- Placement only avoids overlaps: an inserted block can land beside or below its target, so
  cords may run upward. The AI can `move_blocks`; a smarter layout is a later polish.
- Each edit saves `current.tubarig.json` and recompiles, as a mouse edit does.
- A batch longer than the undo history (100 steps) can't fold (the undo runs out); it stays
  as separate steps.
- Next: 11c, binding edits (blocks, wires, settings, Targets).

## 11c. AI control: live binding edits — 2026-12-15

**Built.**
- Seven binding tools in `control::Controller::editBindings`, each through `bedits::` and one
  undo step: `add_binding_block` (with settings, placed like `add_block`), `delete_binding_blocks`,
  `connect_binding` / `disconnect_binding` (ports by number or by name), `insert_on_wire`,
  `set_binding_settings` (several in one step), `move_binding_blocks`. `undo` takes
  `which: rig | bindings`.
- Settings are checked against the block's SettingSpecs before anything changes: unknown keys
  list the real ones, choices are matched without case and stored in their own spelling,
  numbers accept "-6". Setting a Target's `node` also sets `node_type` (as the settings panel
  does); a node or param the rig doesn't have is a warning, not a refusal. A MIDI device is set
  by name (`device_id` cleared).
- Wire refusals say why: no such port (the ports listed with types), types don't connect (a
  Trigger into a Value suggests a Toggle, Logic or Gate), would loop, exists. A new wire into a
  used inlet replaces the old one, and the reply says so. Replies note that bindings compile in
  the background (status shows `bindings_error` / `unresolved_targets`).
- **Batches span both editors:** each model is tracked by snapshot and folds into one step in
  its own editor (`bedits::replaceAll`). Folding now undoes until the model is back at the
  batch's start (an edit can be two undo steps, e.g. a block added with settings).
- App: binding edits commit with `RigSession::commitBindings`, show the Bindings canvas (Split
  view from the Rig view, else the Bindings view) and flash there (`BindingEditor::highlight`).

**Gates.** `just build` 0 warnings; `just test` pass (+3 `ControlBindings.*`: Stick ->
SplitAxes -> Target by port names, case-free choices, `node_type` set, a Scale inserted into
the wire and its range set, get_bindings, disconnect by names, delete, undo 2 in the bindings;
refusals (bad key or choice adds nothing, wrong type name, unknown outlet lists them, Trigger
into Value, exists, loop, wired block into a wire) and warnings (no such rig block or param);
an inlet's wire replaced; a batch over both editors folds to one step each and undoes to the
start); `just rtsan` clean; `just swap-test` PASS; `just canvas-fps 5 --no-audio` 60.0 fps
(paint 1.14 ms). Live (full-screen control, `--no-audio`, Synced Wobble): a batch added Button y
-> Toggle -> Target stutter.active (a direct Trigger -> Target refused with the hint), each
block flashed on the Bindings canvas, the batch folded to one step, one `undo` put both files
back byte for byte. Not tried from a real AI client yet.

**Try.** `just run`, AI: ON, ask Claude: "make the Y button toggle the stutter" or "put a
deadzone and a curve on the left stick before the filter cutoff".

**Gotchas for next session.**
- Binding errors arrive after the background compile: the edit reply can't include them; the AI
  has to call `status`.
- Two Targets on one param both write it (combine `last` by default): the AI isn't warned.
- Milestone 11 is done. 11d (AI-written DSP blocks) is **deferred until the human asks**; the
  investigation is in PLAN_AI_CONTROL.md §5: use YDSP (`yup_dsp_jit`, compiled at runtime), not
  `yup_cmajor` (build time only); needs the macOS allow-jit entitlement.

## AI button shows connected clients — 2026-12-15

At the human's request.

**Built.**
- `tubarig-mcp` picks a random client id and keeps the MCP client's name from `initialize`
  (`clientInfo.title`, else `name`, e.g. "claude-code"); every request carries both. A heartbeat
  thread sends `_heartbeat` every 2 s while the process runs (its MCP client keeps it running for
  the whole session), and `_goodbye` when stdin closes. Neither reaches the tools.
- `control::Server::getClients()`: the clients heard from (with the right token) in the last 6 s;
  goodbye removes one at once, stop() forgets them.
- **AI button:** `AI: off` / `AI: ON` (listening, nobody connected) / **`AI: live`** (a client is
  connected); the status line says "AI client connected: claude-code" / "disconnected"; the High
  Contrast bar under it turns green while live; the `>>` menu item says how many are connected.
  Checked 4 times a second from the 60 Hz timer.

**Gates.** `just build` 0 warnings; `just test` pass (+2: `Control.ServerTracksConnectedClients`
(heartbeat names a client without dispatching, a tool call counts, two processes are two, no name
reads "AI client", a wrong token doesn't count, goodbye removes, silence ages out, stop forgets);
`Control.McpSessionKeepsTheClientsName` (name, title preferred, carried on the wire)); `just rtsan`
clean; `just swap-test` PASS; `just canvas-fps 5 --no-audio` 60.0 fps (paint 0.75 ms). Not seen in
the app: the human's TubaRig was running with audio, so it wasn't restarted.

**Try.** Restart TubaRig (the running one has the old code), turn AI on: `AI: ON`. Open a new
Claude Code session in the TubaRig folder (it starts the new `tubarig-mcp`): within 2 s the
button reads `AI: live` and the status line names the client. End the session: back to `AI: ON`.

**Gotchas for next session.**
- Claude sessions started before this build still run the old `tubarig-mcp` (no heartbeat), so
  they work but don't show as live until restarted.
- A crashed bridge can't say goodbye: it drops off after 6 s.

## 11e-1. Tidy layout: the layout core — 2026-12-16

First sub-step of 11e (`PLAN_AI_CONTROL.md` §6, the human's answers: incremental placement for
agent edits, a tidy command for the human too, top-to-bottom rows with modulators beside them).
Nothing calls it yet: 11e-2 adds the `arrange` tool and Shift+Cmd+Y, 11e-3 agent placement.

**Built.**
- `engine/graph/Layout.h/.cpp` (pure C++): `layout::tidy (graph)` returns a top-left per box.
  - Nothing fixed: each connected group on its own. Rows by longest path; a source is pulled
    down to just above its first consumer. Side nodes (modulators) leave the rows: beside the
    block they drive, on its row; their own sources a row above them, by the inlet they feed.
    Long cords get a placeholder in each row they cross. Order in each row: barycentre sweeps on
    port positions (up to 24, stopping after 4 that don't help), the fewest crossings kept; ties
    keep the current left-to-right order. x: per row, the closest positions to where the cords
    pull them (the main cord, outlet 0 -> inlet 0, pulls 4x) with boxes 30 apart (weighted
    isotonic regression, so it's exact), 10 passes. Rows 70 apart. The largest group keeps its
    top-left; the others follow in reading order, wrapping past 1600 units.
  - Some fixed: only the others are placed, sources first: below their source, above their
    target, beside it for a side node, at the nearest free x; with no room under the source,
    what it feeds (and what follows) moves down a row.
  - `crossings()` (cords as straight lines, as drawn) and `overlaps()` for tests.
- `layout::boxWidth` / `portX`: the canvas's box geometry, now shared (`Canvas::boxBounds` calls
  it; `Canvas::labelWidth` is gone). Same widths as before.
- `engine/graph/LayoutModels.h/.cpp`: `rigGraph` (a block with no audio outlet and a mod outlet
  is a side node), `bindingGraph`, `rigLabel` (as the canvas draws it: "Output 1-2", "Filter JB
  LPF"), `movesFor` (for `moveBlocks`, one undo step).

**Gates.** `just build` 0 warnings; `just test` pass (+7 `Layout.*`: box widths and side flags
from the env_window fixture; every fixture rig and binding set and every factory preset's, as
saved and scrambled three ways: no overlaps, every cord between rows runs downward, whole units,
tidy twice = once, no more crossings than the scrambled copy, and fewer over all the saved
layouts (12 -> 8); modulators beside the Filter with the LFO and Env Follower above the Mod
Crossfade, the chain a straight column; a Metronome joins where it mixes in; parallel branches
keep their order either way; groups pack from the biggest's corner and wrap; fixed boxes stay,
a free one goes between and pushes what follows down a row; 100 random boxes in ~3 ms Debug),
`just rtsan` clean, `just swap-test` PASS (32/64/128), `just canvas-fps 5 --no-audio` 60.0 fps
(paint 0.98 ms). Nothing to try in the app yet.

**Gotchas for next session.**
- Not file by file: dynamics, limiters and filters fixtures gain 1-3 crossings when tidied
  (their scripted boxes are stacked 40 units apart, where straight sidechain cords miss).
- Placeholders keep lanes in the row order, but cords are straight lines: a long cord still
  runs where the straight line goes.
- A side node that reaches no block in the rows (an LFO feeding only another unconnected
  modulator) is laid out in the rows itself.

## 11e-2. Tidy layout: the arrange tool, Shift+Cmd+Y and Tidy layout — 2026-12-16

**Built.**
- `layout::tidyRig` / `tidyBindings` (`LayoutModels`): tidy every block, or only some (the rest
  stay put), in one undo step; nothing moved = no step.
- **MCP `arrange`** (`which` rig | bindings, `scope` all | touched | ids, `ids`): `touched` is the
  open batch's blocks (added, wired or changed), else the last batch's; inside a batch it folds
  with the rest. Reports `moved`; "Already tidy" moves nothing and commits nothing. Reveals and
  flashes the moved boxes as other edits do. The MCP instructions now say: leave out x / y, then
  `arrange` (scope touched) after a build, not `move_blocks`.
- **Both editors:** **Shift+Cmd+Y** (Cmd+Y still aligns) and **Tidy layout** at the top of the
  canvas's right-click menu: the selection when 2+ boxes are selected (the rest stay put), else
  everything. One undo step.
- Fixed-box mode: a modulator's cord no longer sets a box's row (an LFO beside Gain pushed it
  down a row when Gain was tidied alone).

**Gates.** `just build` 0 warnings; `just test` pass (+2: `ControlEdits.ArrangeTidiesInOneUndoStep`
(refusals: touched with no batch, bad which / scope, unknown ids; a batch adds a Delay far away
and an LFO, arranges what it touched: Delay between Gain and Out, LFO beside Gain, no overlaps,
positions only; the batch still folds to one step; after it, touched = the last batch; all is
one undo step; a second all moves nothing and commits nothing; ids moves only Gain);
`ControlBindings.ArrangeTheBindings` (a scrambled full_chain_demo: no overlaps, every wire
downward, the Rig untouched, one undo step)), `just rtsan` clean, `just swap-test` PASS,
`just canvas-fps 5 --no-audio` 60.0 fps (paint 1.11 ms). Not checked in the app: Shift+Cmd+Y,
the menu item, arrange from a real client.

**Try.** `just run`, right-click the Rig canvas: **Tidy layout** (Cmd+Z puts it back). Select a
few boxes and press Shift+Cmd+Y: only they move. Same on the Bindings canvas. Restart your Claude
session (new tool list), then ask it to "tidy my bindings".

**Gotchas for next session.**
- A whole-canvas tidy rearranges a hand layout (undoable). On big Bindings sets, try a selection.
- Agent edits still place boxes the old way until 11e-3; `arrange` touched cleans up after.

**Follow-up (2026-12-16), after the human tried Tidy layout on their D-pad bindings** (a
SubdivMap feeding five Targets came out as one 1400-unit row, readouts overlapped):
- **Readouts:** a Bindings box now takes the room of the live values drawn right of it
  (`layout::Node::readout`, from `readoutWidth` in LayoutModels, mirroring
  `BindingEditor::paintValues`: an on/off 14 + 3, an index 2 characters, a value 5, an x/y pair
  11, at 6 units a character + 8, starting 5 from the box). Change both together.
- **Staircases:** two or more blocks that feed nothing (Targets), fed only from one outlet, hang
  in a staircase under it, as drawn in Max: 40 units a step, each inlet as far right as it can be
  while every cord to the ones below passes left of it; kept in their current top-to-bottom
  order. In the rows the staircase is one solid placeholder held under its outlet; the next row
  starts below its last step. A Target fed from another outlet (repeat_hold's) stays beside it.
- Gates: `just test` pass (+ `Layout.ManyTargetsFromOneOutletMakeAStaircase`: the human's D-pad
  set: every box has its readout; five Targets 40 apart, each further left; no cord through a
  box; no crossings; under 700 units wide; tidy twice = once; the other Layout and arrange tests
  unchanged), `just rtsan` clean, `just swap-test` PASS, `just canvas-fps` 60.0 fps. Not seen in
  the app (checked as a drawing from the layout's numbers).

**Follow-up 2 (2026-12-16): a selection is tidied as a group.** The human selected their D-pad
group and pressed Tidy: it still came out as one wide row, because a selection (some boxes
fixed) used the one-by-one placement meant for agent edits. Now, with two or more free boxes, the
free boxes are laid out as their own graph (staircases and all; cords to fixed boxes ignored)
from their old top-left, then moved the shortest way (right, down, left or up, 10-unit steps)
until no box lands on a fixed one and no cord of theirs passes through one. One free box, or
`Options::placeOnly` (for 11e-3's agent edits), still places them one by one. The `arrange`
tool's `touched` / `ids` scopes get the same. Gates: `just test` pass (+
`Layout.SelectionIsTidiedAsAGroup`: the D-pad group among fixed blocks, one right where the
staircase would go: the fixed stay put, no overlaps, the staircase, no cord through a box; through
`tidyBindings`, one undo step), `just rtsan` clean, `just swap-test` PASS, `just canvas-fps` 60.0
fps. Run on a copy of the human's current bindings with their D-pad group selected: the staircase,
at the group's old top-left. Not seen in the app.

## 11e-3. Tidy layout: agent edits place their blocks — 2026-12-16

Last sub-step of 11e (`PLAN_AI_CONTROL.md` §6).

**Built.**
- `add_block` / `add_binding_block` without x / y: the block waits at the top row, right of every
  box (`Controller::provisionalPlace`), and is **agent-placed** (`near` too: it starts below that
  block; only x / y opt out). The Controller remembers where it put each one.
- `connect`, `insert_on_cord`, `connect_binding`, `insert_on_wire`: the agent-placed blocks among
  the edit's ends are placed from their cords (`layout::tidy` with `placeOnly`: the rest fixed):
  below the source, above the target, between both for an insert, a modulator beside the block it
  drives; with no room below, what follows moves down a row. Moved boxes are revealed and flashed
  with the edit.
- One undo step: outside a batch the edit and its placement are folded (undo both, replay the end
  state with `replaceAll`); a batch folds them with the rest.
- A block the user has moved since (its position isn't where the Controller left it), or that's
  gone, is forgotten: never moved again except by `arrange`. AI off forgets them all.
- Tool texts: add_block / add_binding_block say to leave out x / y; the MCP instructions say
  TubaRig places blocks as they're wired, with `arrange` (scope touched) if a build still looks
  untidy, never `move_blocks`.

**Gates.** `just build` 0 warnings; `just test` pass (+2: `ControlEdits.AgentBlocksArePlacedFromTheirCords`
(an Overdrive waits at the top right, then inserted between Gain and Out lands between them, the
rest still, Out lower only if needed; the insert and its placement are one undo step; a Filter
inserted after it and an LFO wired to it: the chain runs down, the LFO beside the Filter, no
overlaps; a Filter the user moved stays put when wired again; a block given x / y stays there);
`ControlBindings.AgentBindingBlocksArePlacedFromTheirWires` (Stick -> SplitAxes -> Scale (inserted)
-> Target in a batch: in order down the canvas, no overlaps, one undo step);
`ControlEdits.PlacementNeverStacksBoxes` updated for the top-right wait), `just rtsan` clean,
`just swap-test` PASS, `just canvas-fps 5 --no-audio` 60.0 fps (paint 1.12 ms). Not run live with
a real AI client (TubaRig wasn't running; the planned live check is the human's).

**Try.** `just run`, AI: ON, start a new Claude session (new tool texts), ask it to "add a phaser
and a reverb before my output, with an LFO on the phaser": each box should land in the chain, the
LFO beside the Phaser, without the agent moving anything.

**Gotchas for next session.**
- Placement only moves the agent's own unmoved blocks; the user's boxes move only when one has no
  room below its source (down a row, with what follows).
- The provisional top-right spot is wherever the canvas's right edge is: a wide canvas puts it
  far off screen until it's wired (the canvas reveals it).
- Milestone 11e is done.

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
**Live-run gate passed** (2026-12-17): the human tested it in a fresh Claude session, a real AI
client working from a reference and takes, and called it a success.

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
