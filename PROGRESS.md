# TubaRig progress

One short entry per finished sub-step (PLAN.md §8). Entries 1a–8j (milestones 1–8, through
2026-12-07) are in `PROGRESS_HISTORY.md`: not loaded every session; grep it when you need how
something old was built or measured. When a milestone's entries here stop being current, move
them there too and fold their lasting gotchas into the list below.

## Standing gotchas

Collected from the entries in `PROGRESS_HISTORY.md`; still true as of 2026-12-13.

**Build and tools**
- After adding a source file or YUP module, the first Xcode build can miss it or fail on stale
  settings: build again (after a YUP module change, `just configure` first).
- `ld: warning: ignoring duplicate libraries: '-lobjc'` comes from YUP's link flags, not ours.
- Reading WAVs needs `yup::dr_libs` beside `yup_audio_formats` in a target's MODULES.
- RTSan: there's no public `ScopedSanitizeRealtime`; use `TUBARIG_NONBLOCKING`. A test's
  deliberate allocation must survive the optimiser (call `malloc` through a volatile pointer).
- In zsh, `$args` isn't word-split: use `${=args}` when scripting app flags.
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

**Bindings**
- A Trigger can't feed a Target (Value) directly: put a Logic `or` between, or use a Gate.
- Bindings tick once per device block, before the audio; analysis signals are one block late.
  A press shorter than a block is missed.
- `setBindings` queues a background recompile: a test that then calls `setRigNow` and reads
  params per block must let it land first (50 ms).
- Binding block state carries over recompiles while id and type stay.

**Presets and files**
- A new migration: `rig_vN_to_vN+1.cpp`, list it in `RigMigrations.cpp`, bump
  `RigModel::schemaVersion` (now 9), keep an old-version fixture (the fixtures stay v1 on
  purpose; the factory files v1/v2). Bindings have no migrations: a renamed param leaves user
  Targets red.
- JSON numbers come back as ints when whole, so a loaded DataTree isn't `isEquivalentTo` the one
  saved: compare JSON text, or two loaded trees.
- Loading a preset clears undo history; the backup ring (`backups/current.01…`) is the way back.
- Factory presets load from the source tree (`TUBARIG_FACTORY_DIR`, samples from
  `TUBARIG_SAMPLES_DIR`) until packaging; they were written by a script, not saved by the app.

**UI**
- `MeterSlot::take()` has one consumer, `MeterBank`; everything else shares its readings.
- New colours go in `theme::Colors` (every mode), never as literals.
- Box and palette widths assume JetBrains Mono's 0.6 em advance.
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
