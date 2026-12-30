# TubaRig: Performance capture, replay and reference mixing (milestone 12)

**Date:** 2026-12-16. From PLAN_APPENDIX §A10 ("Performance capture and replay") and the
human's answers: **explicit record** (no always-on buffer); **replay never plays back mouse
edits** (TubaRig isn't performed with a mouse); the agent works from **reference recordings**,
and should both improve the mix and **suggest new effect blocks and effect / binding
configurations** from the reference and TubaRig's catalog.

**Goal.**
1. The human records a **take** while playing: dry mic audio, controller and MIDI input, tempo
   and transport, and the rig and bindings it started with.
2. They **replay** it through the live rig and adjust the mix (dynamics, EQ, levels) without
   having to play at the same time. Those edits are ordinary rig edits, so they carry straight
   back into live playing.
3. An **agent** renders the take **offline** (faster than real time, several candidates in
   parallel), measures the result against a **reference recording**, and proposes mix changes,
   new blocks and binding ideas. The human auditions them on replay and keeps or undoes them.

---

## 1. Decisions

1. **Record inputs, not results.** A take holds what enters the engine: the dry input
   channels, the controller state, MIDI input events, tempo commands and the Link timeline,
   and the graph actions the bindings fired. Replay feeds these back, so **the bindings run
   again**. A changed Scale range or Curve changes the performance, which makes replay useful
   for tuning bindings too. Param values produced by bindings are not recorded as automation.
2. **Mouse and AI edits are not replayed.** Edits made from the inspector, canvas or MCP during
   a take are left out of replay. The take lists how many there were (so the human knows replay
   won't match exactly) and replay says so. Controller-driven graph actions (bypass, variant
   swaps from a GraphAction block) are performance and **are** replayed.
3. **Replay uses the current rig and bindings** by default, so mix edits made after recording
   are heard. The take keeps the rig and bindings it started with; **Restore take's rig /
   bindings** loads them (one undo step each). Targets resolve by node id, as always.
4. **Two replays, two promises.**
   - **Offline replay** (`tubarig-render --take`) is exact. With the take's own rig and
     bindings it reproduces the heard output **bit for bit** (the null test, §4). It runs at
     the take's sample rate and the recorded size of every device callback.
   - **In-app replay** is for the ears. It runs through the live engine in real time,
     starts from the take's start or from a loop region after a muted **pre-roll** (default 4 s)
     so tails and envelopes settle. Exact for short-memory blocks (EQ, dynamics, drive). Long
     memories (delay feedback, Looper, RissetDrop history) are close, not exact.
5. **Explicit record.** A **Rec** toolbar button starts and stops a take. Nothing is captured
   while it is off. A take also ends at power off, an audio device change or a sample-rate
   change.
   **Rec restarts the engine fresh** (12b, the human's choice): the output fades out (50 ms),
   the rig and bindings are compiled into fresh nodes and binding blocks (tails, loops and
   latches cleared, the analyser reset) and the take starts on the callback that fades them in.
   The clock, the pad and the MIDI state carry on (the take records them). So every take starts
   from a state a fresh offline Engine can reproduce.
6. **Nothing on the audio thread but copying** (AGENTS rule 1). The audio thread writes into
   preallocated SPSC rings; a writer thread does all file I/O. A ring overflow drops data,
   counts it, and marks the take **damaged** (replay refuses exactness, says why).
7. **The recorder lives in the engine** (`engine/capture/`), so tests can capture and replay
   headlessly through `Engine::process`. The app only starts, stops and names takes.
8. **Disk space is tight** on this Mac. A take shows its size while recording; the Takes window
   shows sizes and deletes to the Trash; the heard-output track is a setting (§2).
9. **Reference recordings stay where they are.** A reference is a path plus a region and a
   content hash, never copied into the repo or Application Support. Only their analysis
   (numbers, small PNGs) is stored.
10. **The agent never changes the live rig without the human.** It edits **candidates**
    (copies of the rig and bindings held by the app), renders and compares them offline, then
    presents them. **Apply candidate** makes one live: one undo step, through the edit path of
    milestone 11. The live 6 dB-per-call limit applies to the live rig, not to candidates.
11. **No promise that the agent hears.** The agent gets measurements and pictures (spectra,
    spectrograms, envelopes), not audio. The human's ear decides, with replay A/B.

---

## 2. The take

A folder `<yyyy-mm-dd hh-mm-ss>[ name]/` in the takes folder: `Application Support/TubaRig/takes/`,
or the one chosen in the Takes window (`takes_folder` in `capture.json`):

| File | What |
|---|---|
| `take.json` | Format version, app version and git hash, sample rate, input channel map, start time, length, callback count, the tempo state at the start (BPM, metre, swing, playing, beat position, Link on and peers), manual edit count, dropped-data count, damaged flag, the human's name and notes. |
| `rig.tubarig.json`, `bindings.tubabind.json` | The rig and bindings at the start (current schema). |
| `dry.wav` | The input channels the rig's Input blocks read, float32 (exactly what the engine got). |
| `heard.wav` | The engine's output channels, float32. **Setting, default on**: it is the null-test reference and the "as heard" A/B. Off halves the size. |
| `control.bin` | One record per device callback (below). |

`control.bin`, per device callback, little-endian, versioned header:
- `n` (samples in this callback; CoreAudio can vary it);
- **controller state** when it changed (`ControllerState` is POD; a changed flag otherwise);
- **MIDI input events** drained this callback (`MidiInEvent`s with their slot, as the
  AudioEngine pushes them into `MidiInputState`), plus device release markers;
- **tempo commands** applied this callback (main thread → audio, `TempoCommand`), and when Link
  is on, the Link session state the clock consumed (BPM, beat at the callback's start, playing);
- **graph action landings**: when a snapshot published from a controller graph action takes
  effect, the action's sequence number (the nth action the bindings fired) and the callback
  index; manual edits that landed are counted, not stored;
- a **checksum record** every callback: the clock's beat position and a cheap hash of the
  output, so a diverging replay reports *where* it diverged.

Sizes at 48 kHz: mono dry ~11.5 MB/min, stereo heard ~23 MB/min, control a few hundred kB/min.

---

## 3. Replay

- **Offline:** `tubarig-render --take DIR [--rig R --bindings B] [--from s --to s]
  [--out OUT.wav] [--analyse ANALYSIS.json]`. The take's rig and bindings unless given. Renders
  callback by callback with the recorded `n`, feeds the controller state, MIDI and tempo, and
  applies each bindings-fired graph action with `setRigNow` at its recorded landing callback
  (matched by sequence number; one fired but never recorded, or recorded but never fired, is
  reported). Rumble, MIDI out and OSC out are dropped. Prints the first diverging callback if
  checksums differ and a heard track exists. A region render starts at the take's start (silent
  up to `--from`): state is never approximated offline.
- **In the app:** the live engine reads the take instead of the mic and the gamepad (both
  ignored for the engine while replay runs; the gamepad view shows the recorded pad), and the
  bindings see the recorded controller, MIDI and tempo. Graph actions run as live. MIDI out,
  OSC out and rumble are muted (a setting may unmute MIDI out). The human edits the rig as
  usual; bound params stay locked, as live.
- **A/B:** a toggle plays `heard.wav` (as recorded) or the current rig, switching on the same
  sample with a 20 ms crossfade.
- **As built (12c):** the take's callbacks run 80 ms ahead of the device into a FIFO, each at
  its recorded size, so a graph action's rig lands on its recorded callback (replay waits for its
  compile while the lead lasts); from the take's start with its own rig it matches the take bit
  for bit. A region starts from its pre-roll with the bypass and variant the take's graph actions
  had set by then (other edits stay); binding latches start fresh there.

---

## 4. Reference mixing and suggestions

**Analysis** (`engine/analysis/mix/`, pure C++ + `yup_dsp` FFT; shared by `tubarig-render` and
tests). For a render, a take's heard track or a reference region:
- loudness: integrated, short-term max, loudness range (ITU-R BS.1770 / EBU R128), true peak
  (4× oversampled), crest factor, peak-to-loudness ratio;
- spectrum: long-term average in 1/3 octaves (20 Hz–20 kHz), its tilt, and per-band dynamics
  (the 10th–95th percentile of short-term band level);
- stereo: width and correlation per band, sub-bass (< 120 Hz) mono-compatibility (rule 6);
- texture: spectral flatness / harmonic density (how driven it sounds), sub-octave energy
  relative to the tracked fundamental (TubaAnalyzer), decay after note ends (an RT-like
  estimate: how much reverb or delay);
- motion: the modulation spectrum of each band's envelope, with peaks expressed in beats at the
  take's or reference's tempo (a 1/8 wobble at 140 BPM, quarter-note pumping), and transient
  density.
- Pictures: a spectrogram, an average-spectrum overlay (render vs reference), envelopes. PNGs
  beside the analysis JSON; tools return their paths (an agent client reads them as images).

As built (12d, with the human's answers): the JSON is schema `tubarig-mix-analysis` v1, its
fields documented in `engine/analysis/mix/MixAnalysis.h` (meanings) and `MixJson.h` (layout). A
reference's tempo is given (`--tempo`) or else detected (70–180 BPM, with a confidence); a
region is in seconds (`--from` / `--to`); a mono source reads as two speakers play it (width 0,
correlation 1) with `channels: 1`; three 1200 × 600 PNGs beside the JSON (spectrogram, spectrum
— an overlay with `--overlay OTHER.json` — and envelopes).

A reference is a whole mix, usually with other instruments. The analysis says which bands the
tuba's own range covers (30 Hz–2 kHz, transients to ~8 kHz) and the comparison weights them; the
human picks the region (e.g. the drop). Stem separation is out of scope.

**Candidates** (in the app, `engine/control/`): named copies of the rig and bindings. The
existing edit tools take `target: "live"` (default) or `"candidate:<name>"`; on a candidate they
edit the copy (no engine commit, no canvas flash, no pacing), with the same refusals. A
candidate can be shown on the canvas read-only ("Show candidate"), diffed against live, applied
(one undo step per editor, `replaceAll`) or dropped.

**Agent workflow** (written into the MCP instructions):
1. `analyse_reference` and `analyse_take` (the take as heard, or with the current rig).
2. Explain the differences in musical terms (too dark above 1 kHz, less sub, no pumping, the
   reference's wobble is 1/8 synced, longer tail, more drive).
3. **Mix:** make candidates that change params only (EQ, dynamics, gains, sends), render them in
   parallel, score each against the reference, and keep the best few. Score across **every take
   the human selects**, not one, so the mix doesn't overfit one performance.
4. **Suggestions:** from the catalog (`list_effect_blocks`, `describe_effect_block`, binding
   blocks), propose structural changes the reference implies (a sidechained compressor for
   pumping, an LFO JB on a JB LPF for a synced wobble, an Octaver for sub, a Reverb for the
   tail) and binding configurations to perform them (which stick or button, through which
   shapers). Effect suggestions are built as candidates and rendered; **binding suggestions
   are judged by description**, because the take's recorded controller moves weren't made for
   them. Replaying the take shows what the recorded moves would now do.
5. Present: per candidate, what changed, the score against the reference, the pictures, and
   what the human should listen for. The human A/Bs in the app and applies one, or not.

**12e decisions (the human's answers, 2026-12-17).**
- **Score** (`compare`): a distance in dB, lower is better, always with its per-term breakdown:
  (1) spectral shape: the weighted RMS over third-octave bands of Δ`rel_db` (the bands' 1 / 0.5
  / 0.2 weights; integrated loudness is left out, it's a gain); (2) tilt below and above 500 Hz,
  |Δ| dB/oct × 2 each; (3) band dynamics, the weighted RMS of Δ(p95 − p10) × 0.5; (4) |ΔLRA| and
  |ΔPLR| × 0.5 each; (5) motion, the weighted RMS over octave bands of Δ`depth_at_db` at the
  subdivisions × 0.5; (6) the tail at 300 ms × 0.25, only when both sides have ≥ 5 note ends;
  (7) width per octave × 6 (weighted RMS), flagged when one side is mono. Across takes,
  candidates rank by the **mean**; the worst take is shown too.
- **Candidates are saved** in `Application Support/TubaRig/candidates/<name>/` (rig, bindings,
  meta, kept renders): they survive a restart or rebuild. `drop_candidate` deletes the folder.
- **Show candidate**: the canvases show it read-only with a banner (Apply… / Back to live),
  added and changed blocks ringed, the inspector locked. **Playing it**: on replay, A/B's B side
  can be the candidate's kept render (sample-aligned like heard.wav), so the live engine isn't
  touched.
- **Renders use a Release `tubarig-render`** (`just build` builds it; Debug with a note if it's
  missing). Measured on the human's 107 s take: Release renders at 17× real time and analyses
  at 50× (~13× together, one core); Debug 2.3×. The Release replay of the Debug-recorded take
  nulled bit for bit. Kept render WAVs are capped at **2 GB** in all, oldest evicted first, and
  deleted with their candidate.

**Rendering cost.** A Release `tubarig-render` should run a typical rig at about 2.5× real time on
one core (estimated from the live app's CPU; 12b measures it).
Renders are child processes of the app at low priority (`nice`), at most `max(1, cores / 2 − 1)`
at once, so live audio is never starved. A render is cancelled if the human starts recording.

---

## 5. Tools (MCP, through `tubarig-mcp` and the app)

| Tool | What |
|---|---|
| `list_takes` / `get_take` | Takes with length, size, tempo, damaged flag, manual edit count, notes. |
| `add_reference` / `list_references` | A WAV or AIFF path, an optional region and name. |
| `analyse_take` | A take as heard, or rendered with live or a candidate, whole or a region. |
| `measure_blocks` | Every Rig block's levels, peaks and gain reduction while a take replays (its own rig, live or a candidate). |
| `analyse_reference` | A reference region. |
| `compare` | Two analyses: per-band deltas, loudness, dynamics, width, motion, a score, an overlay PNG. |
| `create_candidate` / `list_candidates` / `diff_candidate` / `drop_candidate` | From live, the take's rig, or another candidate. |
| `render_candidates` | Several candidates × several takes in parallel → analyses (and WAVs kept for the human's A/B). |
| `show_candidate` | Shows a candidate read-only on the canvas, or plays it on replay. |
| `apply_candidate` | Asks the human (a dialog in the app) before making it live; one undo step. |

The edit tools gain `target`. Recording is never started by a tool (the human presses Rec).

As built (12e): one more tool, **`get_job`**. A tool call has ~15 s and the app answers one
request at a time, so renders and analyses run as jobs: `analyse_take`, `analyse_reference` and
`render_candidates` return their results if they finish within 10 s (the app waits on its server
thread, never the message thread), else `pending` and a job number for `get_job` (which waits up
to 10 s again). `get_rig` / `get_bindings` take `target` too.

---

## 6. Sub-steps

Run each in a fresh session (PLAN.md §8). **Opus** for 12a–12b and 12d (engine, determinism,
DSP measurement); **Sonnet** for 12c and the UI parts of 12e.

1. **12a. Capture format and recorder** (Opus). *Done 2026-12-17 (PROGRESS_HISTORY.md).* `engine/capture/`: the take writer (rings, the
   writer thread, the folder, `take.json`, WAVs, `control.bin`), the hooks in
   `Engine::process` (controller, tempo commands, Link state, graph-action landings, checksums)
   and in the AudioEngine (MIDI events as drained). `TUBARIG_NONBLOCKING` on everything the
   audio thread calls. A **Rec** button in the toolbar (red while recording, the elapsed time
   and size; overflows after Tap), Takes stored in Application Support.
   Gates: `just test` (a headless capture through `Engine::process` with a scripted pad
   trajectory, MIDI, tempo commands, a graph action and varying `n` writes a take that reads
   back exactly; an overflowing ring marks it damaged; start and stop at any callback),
   `just rtsan` clean with capture on, `just swap-test` PASS, `just canvas-fps` 60 fps.
2. **12b. Exact offline replay** (Opus). *Done 2026-12-17 (PROGRESS_HISTORY.md).* `tubarig-render --take`, the null test and
   divergence report. New `just replay-test`: captures scripted takes headlessly (the fixtures
   with stutter, LFO JB, Looper, RissetDrop, a GraphAction bypass, Link off and a simulated
   Link timeline, MIDI notes) at 44.1/48/96 kHz and callbacks of 64, 333 and varying sizes,
   replays each offline and requires **bit-identical** output. Fix every source of divergence
   it finds (expect: graph-action landing, background compile timing, any uninitialised state).
   Gates: `just replay-test` PASS, `just test`, `just rtsan`; the human records a real take with
   the gamepad and `tubarig-render --take` nulls it.
3. **12c. In-app replay** (Sonnet; Opus for the engine side). *Done 2026-12-17 (PROGRESS_HISTORY.md);
   the human mixed a take on replay and A/B'd it.* A **Takes...** window: list,
   rename, notes, delete to Trash, sizes; a replay strip (the dry waveform, play / stop, loop
   region, pre-roll, A/B heard vs now). The engine's input switch between mic and take and
   the bindings' controller / MIDI / tempo source; outputs muted as §3. Restore take's rig /
   bindings.
   Gates: `just test` (the input switch in `Engine::process`: replay from the start matches
   offline replay bit for bit with the take's rig; mic and gamepad ignored while replaying),
   `just rtsan`, `just swap-test`, `just canvas-fps`; the human mixes a take on replay.
4. **12d. Mix analysis** (Opus). *Done 2026-12-17 (PROGRESS_HISTORY.md).* `engine/analysis/mix/` and
   `tubarig-render --analyse`; the pictures.
   Gates: `just test` against known signals (EBU R128 test tones and their published
   loudness, a pink-noise tilt, a sine's true peak between samples, an AM tone's modulation
   peak at its rate in beats, mono vs wide noise, a decay of known time), and a render of each
   fixture rig analysed without error. `just rtsan` untouched (offline only).
5. **12e. Candidates and the agent tools** (Opus for candidates and parallel rendering, Sonnet
   for the dialogs and canvas view). *Done 2026-12-17 (PROGRESS_HISTORY.md); the human's live run
   with a real AI client passed.* §4–§5: candidates in `control::Controller`, `target` on
   the edit tools, the tools, the render pool, the apply dialog, the MCP instructions for the
   workflow.
   Gates: `just test` (`Control*`: edits on a candidate leave live untouched; diff; apply is one
   undo step and undoes to live; render_candidates on two takes gives the same analysis as
   `tubarig-render` run by hand; the pool's cap; references refuse a missing or changed file),
   `just rtsan`, `just swap-test`, `just canvas-fps`. Then a live run: the human gives a
   reference and two takes, and a real AI client proposes a mix candidate and one structural
   suggestion.

---

## 7. Out of scope (for now)

- Always-on capture (the human chose explicit record).
- Replaying mouse or AI edits as automation.
- Hearing by the agent (audio input to the model); stem separation of references.
- Editing a take (cutting, comping); exporting a take as a project for a DAW (the dry and heard
  WAVs are already usable there).
- Exact in-app replay from a loop region (offline is exact; in-app uses a pre-roll).

## 8. Risks

- **Determinism.** The null test is the guard. Background compiles, graph-action timing and Link
  are the likely problems; anything nondeterministic found goes in PROGRESS as a gotcha.
- **Takes as test fixtures:** a real take could replace the scripted fixture WAVs for some
  tests, but takes are big. Keep at most one short take in `tests/fixtures/`, if any.
- **Overfitting to a reference** that is a full mix: the weighting to the tuba's range and
  scoring across several takes are the defences; the human's ear is the final one.
