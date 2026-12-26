# TubaRig: tempo & performance plan (milestone 8)

The second major milestone after the mini-rig (PLAN_APPENDIX §A8, "Tempo & performance").
It gives TubaRig a sample-accurate tempo clock, Ableton Link sync, tempo binding blocks,
synced effects (including Stutter / Beat Repeat), a Metronome for the monitor outputs, a synced
Looper, and a 4-pad Drum Sampler.

**Status:** agreed 2026-12-06 (decisions in §7). Ready for 8a.

---

## 1. Architecture & design decisions

### 1.1 Where tempo state lives (`Engine`, audio thread, realtime-safe)

- **`TempoClock`** (`engine/tempo/TempoClock.h/.cpp`) is owned directly by `Engine`, right
  beside `TubaAnalyzer` (7b). It survives Rig/Binding recompiles and resets only on explicit
  transport commands or `prepare()`.
- **Audio-thread ownership:** only the audio thread mutates the live beat accumulator,
  tap-tempo history, and transport state inside `Engine::process()` (`TUBARIG_NONBLOCKING`).
  Zero heap allocation, zero locks, zero system-clock syscalls in the internal-clock path.
- **Double-precision phase accumulation (the `< 1 sample/min` drift gate):**
  - The clock maintains `double beatPosition` (continuous beats since transport start) and
    advances by `double beatsPerSample = bpm / (60.0 * sampleRate)` per sample (equivalently
    `beatAtBlockStart += chunk * beatsPerSample` at each chunk boundary).
  - Never accumulate `float` phase increments in individual effects: every synced block
    derives its phase from `beatAtBlockStart + i * beatsPerSample` in `double`, so parallel
    blocks (LFO, Tremolo, Delay, Stutter, Metronome, Looper) stay locked to **0.0 samples
    of relative drift** indefinitely across 44.1 / 48 / 96 kHz and block sizes 1–2048.
- **Cross-thread communication:**
  - **UI / Preset / App → Audio:** a lock-free `SpscQueue<TempoCommand, 64>` on `Engine`
    (`setBpm`, `setBeatsPerBar`, `setSwing`, `tap`, `play`, `stop`, `togglePlay`,
    `setLinkEnabled`, `alignBeatOne`). Drained at the start of `Engine::process()`.
  - **Bindings → Audio:** `TickContext` carries a pointer to an audio-thread-local command
    sink (or directly mutates `TempoClock` before the chunk loop) so a gamepad tap or
    transport trigger takes effect on **sample 0 of the very same audio block** (zero
    one-block lag).
  - **Audio → UI:** relaxed atomics on `Engine` (`getTempoSnapshot()`: `bpm`, `beatsPerBar`,
    `beatPhase`, `barPhase`, `playing`, `linkEnabled`, `linkPeers`, `beatCount`), matching
    `Engine::getAnalysis()`.
- **Chunking order in `Engine::process()`:**
  1. Drain UI `TempoCommandQueue`.
  2. If Link is enabled, capture Link's `SessionState` for this callback timestamp.
  3. Snapshot block-start `TempoContext` (spanning `n` samples) and tick `BindingProgram`
     once (passing `pad`, `analysis`, `tempo`, and the audio-thread tempo/transport sink).
  4. Apply any tap/transport commands emitted by bindings (committing to Link if enabled).
  5. Inside the `chunk <= plan.maxBlock` loop, advance `TempoClock` by `chunk` samples,
     producing a per-chunk `TempoContext` handed to `RenderPlan::process()`.
- **Power off:** while `Engine` is powered off and silent, `Engine::process()` returns early.
  When powered back on, internal clock resumes smoothly; if Link is enabled, the first
  callback re-captures Link's live session state immediately.

### 1.2 How blocks read beat phase (`TempoContext`, like 7b `AnalysisContext`)

- `engine/core/Tempo.h` defines `TempoContext` (parallel to `engine/core/Analysis.h`):

```cpp
struct TempoContext
{
    double bpm = 120.0;              // current tempo (20..300 BPM)
    double beatsPerBar = 4.0;        // time signature numerator (1..16, default 4)
    double beatAtBlockStart = 0.0;   // continuous beat position at sample 0 of this chunk
    double beatsPerSample = 0.0;     // bpm / (60.0 * sampleRate); 0 when stopped if transport-gated
    double swing = 0.0;              // 0..1 (0 = straight, 0.5 = triplet swing)
    bool playing = true;             // transport running
    bool linkActive = false;         // true when locked to an active Ableton Link session
    int beatSample = -1;             // sample offset [0, chunk) of a beat crossing, else -1
    int barSample = -1;              // sample offset [0, chunk) of a bar (beat 1) crossing, else -1
    std::uint64_t generation = 0;    // bumped on phase jumps (tap beat-1 align, transport restart)
};
```

- `ControlPorts` (`engine/core/EffectNode.h`) gains `const TempoContext* tempo = &noTempo;`
  (never null; `noTempo` is 120 BPM, 4/4, `playing = true`, matching the existing 2 s bar
  default in every Milestone-7 port).
- `StereoFxBlock` caches `TempoContext` in `process()` and computes per-sample
  `double beat = tempo.beatAtBlockStart + i * tempo.beatsPerSample` and
  `double barPhase = frac(beat / tempo.beatsPerBar)` so every subclass gets sample-accurate
  phase without boilerplate.
- `NodeRunner` (`tests/NodeRunner.h`) advances a deterministic `TempoClock` across blocks
  (default 120 BPM, 4/4; configurable by tests) so the conformance suite exercises every
  synced block cleanly.

### 1.3 Shared subdivision table (`engine/core/Subdivision.h`)

Used identically by Rig effect parameters (`ParamSpec::choices`) and the `Subdivision`
binding block (§A4 group G):

- **Entries (19 values, ordered longest → shortest within families or musical order):**
  - Straight: `4 bar` (16), `2 bar` (8), `1 bar` (4), `1/2` (2), `1/4` (1), `1/8` (0.5),
    `1/16` (0.25), `1/32` (0.125)
  - Dotted: `1/2.` (3), `1/4.` (1.5), `1/8.` (0.75), `1/16.` (0.375)
  - Triplet: `1/2T` (4/3), `1/4T` (2/3), `1/8T` (1/3), `1/16T` (1/6)
  - Quintuplet: `1/4Q` (4/5), `1/8Q` (2/5), `1/16Q` (1/5)
  *(Bar-relative entries scale with `beatsPerBar`; beat-relative entries are in quarter-note
  beats.)*
- Pure `constexpr` helpers: `subdivisionBeats(index, beatsPerBar)`, `subdivisionSeconds(...)`,
  `subdivisionMs(...)`, `subdivisionHz(...)`, `subdivisionChoiceString()`.

### 1.4 Existing effects to sync (audit of `engine/` & `PROGRESS.md`)

Every effect currently running on an internal 2 s bar or free Hz rate "until the tempo
milestone" is listed below with its sync plan. **Backwards-compatibility rule:** every
existing block whose new `sync` param defaults to `Free` keeps bit-for-bit behaviour on
existing tests and v1 presets; the five internal-2 s-bar ports stay identical at the default
120 BPM 4/4 (where 1 bar = 2.0 s) and now follow engine tempo automatically.

| Block / Variant | File | Current state | Milestone 8 sync plan |
|---|---|---|---|
| **LFO** (`Classic`) | `ModulatorBlocks.h/.cpp` | Free `rate_hz` (0.05–40 Hz) | Add `sync` (`Free\|Sync`, default Free), `subdiv`, and `sync_mode` (`Off\|Lock\|Cycle`, Max `rate~` semantics — see §1.4.1); add `Bar` and `Beat` to `retrigger`. Brings synced wobble to every `mod`-inlet block at once (Filter, DJ Filter, Formant, Comb, Gain, Crossfade, Overdrive, Distortion, Wavefolder, Bitcrusher, Freq Shifter, PD Shaper). |
| **Delay** (`Digital`, `Dub`, `BBD`, `Reverse`, `Freq-shift spiral`) | `DelayBlock.h/.cpp`, `EchoBlocks.h/.cpp` | Free `time_ms` / `slice_ms` (`Dub` explicitly marked *"free time until the tempo milestone"*) | Add role-tagged `sync` (`Free\|Sync`, default Free) + `subdiv` to all 5 variants (keep **Repitch-only** time changes). Synced time = `clamp(subdivisionMs, minMs, maxMs)`. Bump max buffer on `Digital`/`Dub`/`Reverse`/`Spiral` from 2 s to 4 s (covers 1 bar at 60 BPM); `BBD` stays capped at 600 ms. |
| **Tremolo** (`Classic`, `Harmonic 2-band`, `Harmonic 3-band`) | `TremoloBlocks.h/.cpp` | Free `rate_hz` (bar phasor dropped in 7j) | Add role-tagged `sync` (`Free\|Sync`, default Free) + `subdiv`; phase-lock LFO to `TempoContext` when synced. |
| **Octaver** (`Sideband growl`) | `PitchBlocks.h/.cpp` | `barMorph` + `morphDiv` on internal 2 s `freeBar` | Drive directly from `TempoContext` `barPhase` (identical at 120 BPM 4/4). |
| **Wavefolder** (`Buchla 259`) | `WavefolderBlocks.h/.cpp` | `wobble` on internal 0.5 Hz cycle (2 s bar) | Drive directly from `TempoContext` `barPhase`. |
| **Wavefolder** (`Liquid`) | `WavefolderBlocks.h/.cpp` | `barSwell` + `swellDiv` on internal 2 s `bar` | Drive directly from `TempoContext` `barPhase`. |
| **Tuba Synth** (`VPS orbit`) | `SynthBlocks.h/.cpp` | `orbitRate` (1/4–4 cycles/bar) on internal 2 s bar × 4 | Drive directly from continuous `beat / beatsPerBar * orbitRate` (no 4-bar wrap jump). |
| **PD Shaper** (`Quadrature Chebyshev`) | `SynthBlocks.h/.cpp` | `spinPct` (*"turns per half bar of internal 2 s bar"*) | Integrate spin phase at `spin * 2.0 * beatsPerSample / beatsPerBar` (exact turns per half-bar at any BPM; never jumps on tempo change). |
| **Phaser** (`Barberpole comb`) | `FlangerPhaserBlocks.h/.cpp` | `rate_hz` (*"cycles per bar on internal 2 s bar"*) | Add `sync` (`Free\|Sync`, default Free) + `subdiv` (signed direction preserved). |
| **Tuba Synth** (`Reese`) | `SynthBlocks.h/.cpp` | Free `motion_hz` (0.02–2 Hz, *"until the tempo milestone"*) | Add `sync` (`Free\|Sync`, default Free) + `subdiv`. |
| **Pitch Shifter** (`Microshift`, `Interval`, `Scale harmonizer`) | `PitchBlocks.h/.cpp` | Internal 0.13 Hz micro-detune drift | **Keep free** (subtle organic pitch drift sounds better unsynced; document in code comment). |
| **Chorus / Flanger / Allpass Phaser** | `ChorusBlocks`, `FlangerPhaserBlocks` | Free `rate_hz` | **Keep free-Hz** for now (§7). |

#### 1.4.1 LFO `sync_mode` (Max/MSP `rate~` semantics)

When an LFO (**LFO Classic** in 8d, **Control LFO** in 8c) is tempo-synced and its
`subdiv` changes live (e.g. a gamepad stick switching wobble rates mid-phrase), `sync_mode`
controls how phase alignment with the master beat/bar ramp is handled (implemented once in
`engine/dsp/TempoSync.h`):

- **`Off`** (default): adjusts the phase increment `beatsPerSample / subdivBeats` smoothly
  without ever jumping phase. Zero discontinuity on subdivision changes; steady-rate drift
  remains `< 1 sample/min` because the increment is computed in `double` from `TempoContext`.
- **`Lock`**: immediately computes and jumps to the exact in-phase position
  `frac(beat / subdivBeats + phaseOffset)` whenever `subdiv` changes (LFO Classic's ~1.5 ms
  output smoother prevents audio clicks).
- **`Cycle`**: changes speed immediately without jumping mid-cycle, then re-synchronises to
  exact phase at the next bar boundary (`barSample` / master bar wrap).

### 1.5 Binding blocks (PLAN_APPENDIX §A4 group G + Engine Input + Transport)

`BindingBlocks.cpp` currently has only the 16 mini-rig blocks (Step 5a). Milestone 8 adds
the tempo/engine-input family without waiting for the rest of the 44-block catalog:

- **Engine Input** (`A. Sources`): single source block with a `signal` choice setting:
  `tempo` (BPM), `beat_phase` (0..1), `bar_phase` (0..1), `beat` (Trigger), `bar` (Trigger),
  `playing` (Gate), plus the 7b tuba analysis (`envelope`, `is_playing` (removed 2026-12-23: GateState), `pitch_hz`,
  `pitch_conf`, `onset`) and (in 8h) `looper_state` (Index) and `looper_phase` (Value).
- **Tap Tempo** (`G. Tempo`): `tap` (Trigger) inlet → `bpm` (Value) & `tapped` (Trigger)
  outlets. Settings: `round_bpm` (bool, round to integer), `timeout_s` (default 2.0 s),
  `max_taps` (default 4, rolling average). Sends `TempoCommand::tap` to `Engine::TempoClock`
  (setting BPM and aligning beat 1) directly on the audio thread.
- **Subdivision** (`G. Tempo`): `index` (Index) inlet → `ms` (Value), `hz` (Value),
  `beats` (Value), `subdiv` (Index) outlets. Setting: `table` (`all|straight|dotted|triplet|quintuplet`),
  `offset` (int). Reads engine BPM from `TickContext::tempo`.
- **Clock** (`G. Tempo`): optional `reset` (Trigger) inlet → `beat_phase` (Value),
  `bar_phase` (Value), `beat` (Trigger), `bar` (Trigger), `subdiv` (Trigger) outlets.
  Settings: `subdiv` (for the subdivision trigger), `swing` (0–100 %, delays even-numbered
  subdivisions).
- **Control LFO** (`G. Tempo`): `reset` (Trigger) inlet → `value` (Value 0..1) outlet.
  Settings: `sync` (`free|sync`), `sync_mode` (`off|lock|cycle`), `rate_hz`, `subdiv`,
  `shape` (`sine|tri|saw_up|saw_down|square`), `phase` (0..1). Runs at block rate for
  driving binding targets.
- **Transport** (`I. Sinks`): `trigger` (Trigger) inlet (and optional `index` inlet for
  length/pad). Setting: `action` (`tap`, `play`, `stop`, `toggle_play`, `align_beat_1`;
  extended in 8h with `looper_rec_play`, `looper_stop`, `looper_clear`, `looper_undo`,
  `looper_length`, and in 8i with `drum_pad_1`..`drum_pad_4`).

### 1.6 Ableton Link integration & threading (§A10)

- **Dependency:** `https://github.com/Ableton/link` via `FetchContent` in `CMakeLists.txt`
  (pinned to a release tag, shallow clone, matching GoogleTest). Link is **GPLv2+**,
  compatible with TubaRig's `GPL-2.0-or-later` (PLAN.md §10). Add `--system-header-prefix=ableton/`
  and `--system-header-prefix=asio/` to `strict_warnings`. Guarded by CMake option
  `TUBARIG_ENABLE_LINK` (default `ON`; Link is never enabled in offline CLI renders or
  deterministic unit tests).
- **Threading model (`engine/tempo/LinkBridge.h/.cpp`):**
  - Link runs its own background discovery/UDP-multicast threads (`ableton::Link` instance
    owned by `Engine`, created/destroyed on non-audio threads).
  - **Main/UI thread only:** `enable(bool)`, `enableStartStopSync(bool)`, `numPeers()`,
    `isEnabled()`.
  - **Audio thread (`TUBARIG_NONBLOCKING`) only:** `captureAudioSessionState()` and
    `commitAudioSessionState(state)`, using `link.clock().micros()` + device output latency
    offset (passed from `AudioEngine::audioDeviceAboutToStart()`).
  - **Bidirectional sync:**
    - When Link is enabled and no local tap/edit happened this block, `TempoClock` captures
      the Link session state and derives `bpm = state.tempo()`, `beatAtBlockStart =
      state.beatAtTime(hostTime, quantum)` (with `quantum = beatsPerBar`), and `playing =
      state.isPlaying()` (when start/stop sync is enabled).
    - When the user taps tempo, drags BPM, or triggers Play/Stop (via UI or binding), the
      audio thread modifies the captured `SessionState` (`setTempo`, `requestBeatAtTime`,
      `setIsPlaying`) and calls `commitAudioSessionState()`.
  - **RTSan verification:** 8f includes an RTSan test that ticks `Engine::process()` with a
    real `ableton::Link` instance enabled (loopback/local, zero peers) to confirm
    `captureAudioSessionState()` / `commitAudioSessionState()` trigger zero RTSan violations.

### 1.7 Monitor bus & Performance blocks (§A5, §A8)

- **Monitor routing = normal Rig cords** (revised in 8g2, replacing 8g's hidden monitor bus):
  a monitor feed is an ordinary `Output` block whose `first_channel` points at the monitor pair
  (e.g. an `Output 3-4` for headphones), wired from whatever should be heard there. Nothing
  reaches any output unless a cord sends it, so a click can never leak to FOH by default, on 2-
  or multi-output interfaces alike; sending it to the mains is an explicit cord to the main
  `Output`. The routing is part of the Rig (it shows on the canvas), not a device setting.
  - The Inspector shows an `Output`'s `first_channel` as a stereo-pair menu (the device's
    `1-2`, `3-4`, … with channel names; `1-2`…`15-16` headless); the value stays 0, 2, 4, …
    (old Rig files load unchanged), and the box reads `Output 3-4`.
  - The engine addresses hardware channels: `AudioEngine` maps the callback's packed active
    channels to hardware numbers, and switches on the device outputs the Rig's `Output` blocks
    need (when the rig or the device changes, so switching one off in Audio settings is respected).
- **New palette section:** `"Performance"` added to `blockCategories[]` (`BlockRegistry.h`).
- **Metronome** (`Performance`, no inputs, one mono audio outlet — wired to an `Output` on the
  monitor pair, a Mixer or an effect chain like any source): synthesized woodblock/click (accented beat 1, unaccented beats 2..N, optional softer
  subdivision click: Off / 1/8 / 1/8T / 1/16), level dB, mute/active toggle, sample-accurate
  from `TempoContext::beatAtBlockStart` + `beatsPerSample` (zero drift).
- **Looper** (`Performance`, stereo in/out, `ringOut` tail policy):
  - Preallocated stereo ring + undo buffer in `prepare()` (**60 s** fixed cap at
    `sampleRate`, ≈46 MB per instance at 96 kHz, zero audio-thread allocation).
  - Quantized to bar boundary (or beat, configurable) on `TempoContext`: pressing
    Rec/Play arms recording/playback for the next boundary (with live armed/recording/
    overdubbing/playing status shown on the canvas box and exposed via `Engine Input`).
  - Length in bars (`1|2|4|8|16|Auto`): in `Auto` mode, the first recorded loop sets the
    bar count when Play/Stop is pressed (quantized to the nearest bar boundary, or setting
    Engine BPM from the recorded loop when transport was free/stopped and Link is off).
    Overdub feedback/decay (0–100 %), 10 ms raised-cosine crossfade at loop seam so loops
    never click, single-level undo of last overdub.
- (Since 2026-12-26 this is the one-pad **Sampler**, without factory samples: see `PROGRESS.md`.)
- **Drum Sampler** (`Performance`, stereo audio out + `kick` `mod` outlet for ducking):
  - 4 pads (**Kick**, **Snare**, **Clap**, **Tom**). Factory kit bundles the human's four
    BKE Beat Thang WAVs in `presets/samples/beat_thang/` (`kick1.wav`, `snare6.wav`,
    `clap5.wav`, `tom5.wav`, copied in 8i from `/Users/jbaylies/Documents/Max 8/Projects/SousaFX-rnbo/media/`).
    Each pad holds an immutable `std::shared_ptr<SampleBuffer>` loaded off-thread (with
    built-in synthesized 808-style fallback buffers when a path is empty/missing or in
    headless unit tests).
  - Per-pad level, pan, tune (±12 st), trigger/gate (bindable), and **subdivision retrigger**
    (beat-repeat roll synced to `TempoContext` while pad gate is held).

### 1.8 What the Performance file saves (`*.tubaperf.json`)

- Bump `Performance::schemaVersion` from `1` → `2`, adding `engine/presets/migrations/perf_v1_to_v2.cpp`
  (same pattern as `rig_v1_to_v2.cpp`). Existing v1 factory presets keep loading untouched.
- v2 adds a `"tempo"` object inside `"performance"`:
  ```json
  "tempo": {
    "bpm": 120.0,
    "beatsPerBar": 4,
    "swing": 0.0,
    "linkEnabled": false
  }
  ```
- **What is *not* saved in Performance:** live Looper audio buffers (performance state),
  monitor output channel assignment (hardware/device preference in `audio-device.xml`), and
  power state (always starts on).
- **What Rig JSON (`*.tubarig.json`) saves for new blocks:** normal parameters for Stutter,
  Metronome, Looper, Drum Sampler; Drum Sampler's 4 sample paths as `File { id, path }` node
  children (none = the factory kit; `builtin:` = the synthesized fallback; built in 8i).

---

## 2. Gates (every sub-step)

1. `just test`: GoogleTest suite passes, including conformance tests for every new/modified
   block (44.1 / 48 / 96 kHz × block sizes 1, 7, 64, 333, 2048; finite; mix 0 & bypass
   aligned; mod sweeps click-free).
2. `just drift-test` (**new gate, added in 8a**): `tubarig-render --drift-test` runs 5
   simulated minutes at 44.1, 48, and 96 kHz × block sizes 1, 7, 64, 128, 333, 2048 at
   non-integer-sample-period tempos (e.g. 97.3, 123.456, 137 BPM). Asserts **< 1 sample per
   minute** drift against analytic `t * bpm / 60` for `TempoClock` and (as each sub-step
   lands) synced `LFO`, `Tremolo`, `Delay`, `Stutter`, `Metronome`, `Looper`, and `Clock`.
3. `just rtsan`: RealtimeSanitizer clean on all tests and CLI renders (including new tempo /
   stutter / metronome / looper / drum fixtures, and Link audio-thread calls in 8f).
4. `just swap-test`: swap and edit click tests PASS at 32 / 64 / 128 samples.
5. `just canvas-fps`: 60.0 fps with 20 boxes and meters running (for sub-steps that touch UI).
6. Human play-test (by ear for DSP/performance blocks), `PROGRESS.md` entry, commit.

---

## 3. Order of work (sub-steps 8a–8j)

| # | Sub-step | Model | Builds |
|---|---|---|---|
| **8a** | **Tempo core, TempoContext, Subdivision table, Drift gate** | Opus | `TempoContext` (`engine/core/Tempo.h`), `Subdivision` table (`engine/core/Subdivision.h`), `TempoClock` (`engine/tempo/TempoClock.h/.cpp`) owned by `Engine`, `ControlPorts::tempo`, UI `TempoCommandQueue` + atomic UI snapshot, `NodeRunner` tempo advance, `tubarig-render --bpm` & `--drift-test`, `just drift-test`. |
| **8b** | **Tempo toolbar & Performance v2** | Sonnet | Toolbar transport strip (BPM drag/edit, Tap button, beats/bar, Play/Stop, beat LED); `Performance` schemaVersion 1 → 2 (`perf_v1_to_v2.cpp`) saving `tempo` defaults; `RigSession` applies/saves Performance tempo. |
| **8c** | **Tempo binding blocks & Engine Input** | Opus | `TickContext` gets `tempo`, `analysis`, and audio-thread tempo command sink. New binding blocks: **Engine Input**, **Tap Tempo**, **Subdivision**, **Clock**, **Control LFO**, **Transport** sink. Settings panel & palette support in Binding editor. |
| **8d** | **Synced LFO, Tremolo & Milestone-7 bar-locked effects** | Opus | Shared `TempoSync` helper (`engine/dsp/TempoSync.h`) + `StereoFxBlock` sample-accurate `beat`/`barPhase`. Sync **LFO Classic**, **Tremolo** (all 3 variants), **Barberpole comb phaser**, **Reese**, and replace internal 2 s bars in **Sideband growl**, **Buchla 259**, **Liquid wavefolder**, **VPS orbit**, **Quadrature Chebyshev**. Extend `just drift-test` to LFO & Tremolo. |
| **8e** | **Synced Delay & Stutter / Beat Repeat** | Opus | Sync all 5 **Delay** variants (`Digital`, `Dub`, `BBD`, `Reverse`, `Freq-shift spiral`) with role-tagged `sync` + `subdiv` (4 s max buffer on non-BBD). New **Stutter** block (`Time & space`, `ringOut`): beat-synced capture/repeat, `active` gate, reverse, acceleration/pitch ramp, gate/decay, autopan, mix. Extend `just drift-test` to Delay & Stutter. |
| **8f** | **Ableton Link** | Opus | `FetchContent` `Ableton/link` (`TUBARIG_ENABLE_LINK`, GPLv2+); `LinkBridge` (`engine/tempo/LinkBridge.h/.cpp`); bidirectional audio-thread `captureAudioSessionState` / `commitAudioSessionState` with output-latency compensation; toolbar **Link** toggle + peer count; RTSan verification with live Link. |
| **8g** | **Monitor routing & Metronome** | Opus | Monitor feeds as normal cords into an `Output` on the monitor pair (Inspector stereo-pair menu, `Output 3-4` labels, hardware-numbered channels, needed device outputs switched on). New **Performance** palette section. **Metronome** block (mono audio out, accented beat 1, subdivision click, level, active). Extend `just drift-test` to Metronome. |
| **8h** | **Looper** | Opus | **Looper** block (`Performance`, `ringOut`): preallocated 60 s stereo loop + undo buffers, bar/beat quantized Rec/Play/Overdub/Stop/Clear/Undo, length in bars including `Auto`, overdub decay, 10 ms seam crossfade, canvas status/phase readout, `Engine Input` looper state/phase, **Transport** sink looper actions. Extend `just drift-test` to Looper. |
| **8h2** | **Overdub looper & LooperState** | Opus | `Looper` variants Dual-head (8h) + **Overdub** (one-button, quantize param, Auto length incl. BPM, overdub decay, undo/redo); loopers move to **Performance**; **LooperState** binding block. Planned 2026-12-07, after 8i. |
| **8i** | **Drum Sampler** | Opus | **Drum Sampler** block (`Performance`, stereo out + `kick` `mod` out): 4 pads (Kick/Snare/Clap/Tom), factory BKE Beat Thang WAV kit in `presets/samples/beat_thang/` + off-thread WAV loader + synthesized 808 fallback, per-pad level/pan/tune/trigger, **subdivision retrigger** (roll synced to `TempoContext`), **Transport** sink pad triggers, sample paths in Rig JSON. |
| **8j** | **Synced factory Performances & verification** | Sonnet | New synced factory Performances (e.g. **Synced Wobble**, **Dub + Looper Jam**), verify v1 factory presets migrate cleanly and sound identical, full gate sweep (`test`, `drift-test`, `rtsan`, `swap-test`, `canvas-fps`), human play-test. |

---

## 4. Sub-step details

### 8a. Tempo core, TempoContext, Subdivision table, Drift gate (Opus)

- **Built:**
  - `engine/core/Tempo.h`: `TempoContext`, `noTempo`, `TempoCommand`, `TempoCommandQueue`
    (`SpscQueue<TempoCommand, 64>`), `TempoSnapshot` (for UI polling).
  - `engine/core/Subdivision.h`: the 19-entry straight/dotted/triplet/quintuplet table,
    pure conversion helpers (`beats`, `seconds`, `ms`, `hz`), `ParamSpec::choices` string.
  - `engine/tempo/TempoClock.h/.cpp`: double-precision `beatPosition` accumulator,
    `beatsPerSample`, beat/bar crossing detection (exact sample offset within chunk),
    tap-tempo rolling average (2–4 taps, 2 s timeout, BPM clamp 20–300, beat-1 alignment),
    transport play/stop.
  - `Engine` owns `TempoClock`, drains `TempoCommandQueue` in `process()`, advances per
    chunk, passes `TempoContext` through `RenderPlan::process()` → `ControlPorts::tempo`,
    and exposes `setBpm()`, `setBeatsPerBar()`, `setSwing()`, `tapTempo()`, `setPlaying()`,
    `getTempoSnapshot()`.
  - `NodeRunner` (`tests/NodeRunner.h`) advances a `TempoClock` per block.
  - `cli/` gains `--bpm <N>` (fixed tempo for offline renders) and `--drift-test`.
  - `justfile` gains `just drift-test`.
- **Tests & gates:**
  - Unit tests: `Subdivision` table math (straight/dotted/triplet/quintuplet at 60/120/137
    BPM, 3/4 and 4/4); `TempoClock` tap averaging, timeout reset, beat-1 align, play/stop;
    exact `beatSample`/`barSample` offsets across odd block sizes.
  - `just drift-test`: 5 simulated minutes at 44.1 / 48 / 96 kHz × block sizes 1, 7, 64,
    128, 333, 2048 at 97.3, 123.456, 137 BPM → drift **< 1 sample/min** (expect < 0.01).
  - `just test`, `just rtsan`, `just swap-test`.

### 8b. Tempo toolbar & Performance v2 (Sonnet)

- **Built:**
  - Toolbar transport controls (`app/Main.cpp` or `app/ui/TransportBar.h/.cpp`): BPM numeric
    readout (drag up/down or double-click `InPlaceTextEditor`), **Tap** button (and keyboard
    shortcut), time-signature selector (`2/4`, `3/4`, `4/4`, `5/4`, `6/4`, `7/4` — sets
    `beatsPerBar`), **Play/Stop** toggle, and a small beat/bar indicator (accented on beat 1)
    updated at 60 Hz from `Engine::getTempoSnapshot()`. Uses `theme::colors` (light & dark).
  - `Performance` (`engine/presets/Performance.h/.cpp`): bump `schemaVersion` 1 → 2; add
    `TempoDefaults { double bpm = 120.0; int beatsPerBar = 4; double swing = 0.0; bool
    linkEnabled = false; }`; add `engine/presets/migrations/perf_v1_to_v2.cpp` +
    `PerformanceMigrations.h/.cpp`.
  - `RigSession`: loading a Performance applies its `TempoDefaults` to `Engine` (ignoring
    the saved BPM when Ableton Link is enabled with ≥ 1 peer connected, so TubaRig stays
    locked to the band's tempo); saving captures current engine tempo defaults.
- **Tests & gates:**
  - `just test`: v1 Performance fixtures migrate cleanly to v2 with 120 BPM / 4/4 defaults;
    v2 Performance save/load round-trip is byte-identical.
  - `just rtsan`, `just swap-test`, `just canvas-fps`.

### 8c. Tempo binding blocks & Engine Input (Opus)

- **Built:**
  - `TickContext` (`engine/bindings/BindingBlock.h`) gains `const TempoContext& tempo`,
    `const AnalysisContext& analysis`, and `TempoCommandSink*` (direct audio-thread tap &
    transport commands executed before the chunk loop in `Engine::process()`).
  - Six new binding blocks in `engine/bindings/blocks/BindingBlocks.cpp`:
    1. **Engine Input**: `signal` choice (`tempo`, `beat_phase`, `bar_phase`, `beat`, `bar`,
       `playing`, `envelope`, `is_playing`, `pitch_hz`, `pitch_conf`, `onset`).
    2. **Tap Tempo**: `tap` Trigger → `bpm` Value, `tapped` Trigger; settings `round_bpm`,
       `timeout_s`, `max_taps`.
    3. **Subdivision**: `index` Index → `ms`, `hz`, `beats` Values, `subdiv` Index; settings
       `table`, `offset`.
    4. **Clock**: optional `reset` Trigger → `beat_phase`, `bar_phase` Values, `beat`, `bar`,
       `subdiv` Triggers; settings `subdiv`, `swing`.
    5. **Control LFO**: optional `reset` Trigger → `value` Value (0..1); settings `sync`,
       `sync_mode` (`off|lock|cycle`), `rate_hz`, `subdiv`, `shape`, `phase`.
    6. **Transport**: `trigger` Trigger → `action` (`tap`, `play`, `stop`, `toggle_play`,
       `align_beat_1`).
  - `BindingSettingsPanel` & `BindingEditor` palette expose the new blocks with clean labels.
- **Tests & gates:**
  - `just test`: Tap Tempo computes exact BPM (with & without integer rounding) and aligns
    beat 1; Subdivision outputs exact ms/Hz/beats for all 4 tables; Clock swing delays even
    subdivisions accurately and fires zero missed/double triggers across block sizes 1–2048;
    Engine Input reads live tempo & 7b analysis; Control LFO stays locked in sync mode;
    all state survives bindings recompiles.
  - `just rtsan` (ticking all 6 new blocks through `Engine::process()`), `just swap-test`,
    `just canvas-fps`.

### 8d. Synced LFO, Tremolo & Milestone-7 bar-locked effects (Opus)

- **Built:**
  - `engine/dsp/TempoSync.h`: shared helper for synced phase with Max `rate~` `sync_mode`
    (`Off` continuous increment, `Lock` immediate phase jump, `Cycle` bar-boundary resync)
    and synced frequency (`rateHz(sync, freeHz, subdiv, tempo)`).
  - `StereoFxBlock` (`engine/blocks/StereoFxBlock.h/.cpp`): caches `TempoContext` per block
    and exposes per-sample `beat` and `barPhase` to subclasses.
  - **LFO Classic**: adds `sync` (`Free|Sync`, default Free), `subdiv` (default `1/4`),
    `sync_mode` (`Off|Lock|Cycle`, default `Off`), and `Bar` / `Beat` retrigger modes. In
    `Off` mode, changing `subdiv` adjusts rate smoothly without phase jump; in `Lock` mode,
    phase snaps immediately to `frac(beat / subdivBeats + phaseOffset)`; in `Cycle` mode,
    phase resyncs at the next bar boundary. Onset/Play retrigger records a phase offset from
    `beat` so it stays tempo-locked after retrigger.
  - **Tremolo** (`Classic`, `Harmonic 2-band`, `Harmonic 3-band`): add role-tagged `sync`
    (default Free) + `subdiv`, phase-locked to `TempoContext` when synced.
  - **Internal 2 s bar ports** switched to `TempoContext`:
    - `Octaver / Sideband growl` (`barPhase`)
    - `Wavefolder / Buchla 259` (`barPhase`)
    - `Wavefolder / Liquid` (`barPhase`)
    - `Tuba Synth / VPS orbit` (continuous `beat / beatsPerBar * orbitRate`)
    - `PD Shaper / Quadrature Chebyshev` (rate-scaled spin per half-bar)
  - **Phaser / Barberpole comb** & **Tuba Synth / Reese**: add `sync` (default Free) +
    `subdiv`.
  - Fixture `tests/fixtures/rigs/tempo_sync.tubarig.json` rendered by `just rtsan`.
- **Tests & gates:**
  - `just test`: synced LFO at 137 BPM `1/8` completes exact cycles; all three `sync_mode`
    behaviours (`Off` continuous, `Lock` immediate snap, `Cycle` resync on next bar) verified
    on live `subdiv` changes; synced Tremolo peaks land on beat grid; Sideband growl / Buchla
    / Liquid / VPS / Quadrature Chebyshev change rate proportionally between 60 and 180 BPM
    and match prior 120 BPM output; conformance passes for every modified block.
  - `just drift-test`: synced LFO & Tremolo stay **< 1 sample/min** over 5 simulated minutes.
  - `just rtsan`, `just swap-test`.

### 8e. Synced Delay & Stutter / Beat Repeat (Opus)

- **Built:**
  - **Delay** (`Digital`, `Dub`, `BBD`, `Reverse`, `Freq-shift spiral`): add role-tagged
    `sync` (`Free|Sync`, default Free) + `subdiv` (default `1/4`). Bump max delay buffer to
    4.0 s on `Digital`, `Dub`, `Reverse`, `Spiral` (still preallocated in `prepare()`, so
    `1 bar` works down to 60 BPM); `BBD` clamps synced time to its physical 600 ms ceiling.
    `tailEstimateSeconds()` uses the effective synced period.
  - **Stutter** (`engine/blocks/Delay/StutterBlock.h/.cpp`, `Time & space` section, `ringOut`
    tail policy):
    - Continuously records incoming stereo audio into a preallocated 4 s ring buffer.
    - When `active` (0/1 toggle, bindable to gamepad button/trigger) engages: captures one
      slice of length `subdiv` (optionally quantized to next subdivision or immediate),
      repeats it locked to `TempoContext` with raised-cosine slice crossfades (5 ms, click-free).
    - Params: `active` (toggle), `subdiv`, `quantize` (`Immediate|Subdiv|Beat`), `reverse`
      (toggle), `accel` (rate multiplier per repeat, e.g. 0.5×–2×), `gate` (slice duty cycle
      10–100 %), `decay` (per-repeat feedback 0–100 %), `autopan` (0–100 %, alternates L/R),
      `mix`.
  - Fixture `tests/fixtures/rigs/stutter.tubarig.json` rendered by `just rtsan`.
- **Tests & gates:**
  - `just test`: synced Delay (all 5 variants) places echoes at exact `subdivisionMs(bpm)`
    (±1 sample on Digital/Dub/Spiral); Stutter repeats at exact subdivision spacing, reverse
    flips slice, gate silences tail of slice, `active` off lets tail ring out and retire;
    conformance passes for Stutter and all 5 Delay variants.
  - `just drift-test`: synced Digital Delay & Stutter stay **< 1 sample/min** over 5 minutes.
  - `just rtsan`, `just swap-test` (including Stutter `ringOut` retirement).

### 8f. Ableton Link (Opus)

- **Built:**
  - `CMakeLists.txt`: `option(TUBARIG_ENABLE_LINK "Build Ableton Link support" ON)`,
    `FetchContent` of `Ableton/link` (pinned release tag), header-only target linked to
    engine targets with system-header warning suppression.
  - `engine/tempo/LinkBridge.h/.cpp`: thin wrapper around `ableton::Link` (with a no-op stub
    when `TUBARIG_ENABLE_LINK` is OFF).
    - Non-audio thread: `setEnabled(bool)`, `setStartStopSync(bool)`, `getNumPeers()`,
      `setOutputLatencyMicros(double)`.
    - Audio thread (`TUBARIG_NONBLOCKING`): `captureAndAdvance(TempoClock&, int numSamples,
      double sampleRate)` and `commitCommand(const TempoCommand&, ...)`.
  - `AudioEngine::audioDeviceAboutToStart()` passes the interface's output latency in
    microseconds to `Engine` for phase alignment with external Link peers.
  - Toolbar (`app/ui/TransportBar`): **Link** toggle button showing live peer count
    (`Link` / `Link (1)` / `Link (2)`).
- **Tests & gates:**
  - `just test`: LinkBridge unit tests (enable/disable, tempo commit round-trip, beat phase
    continuity across blocks, start/stop sync, offline CLI renders ignore Link).
  - `just rtsan`: `Engine::process()` with a live `ableton::Link` enabled runs cleanly under
    RealtimeSanitizer (zero allocations/locks on the audio thread).
  - `just swap-test`, `just canvas-fps`.
  - **Human gate:** enable Link in TubaRig and Ableton Live (or another Link app) on the
    same machine/LAN; changing tempo or tapping in either app syncs the other and beats align.

### 8g. Monitor routing & Metronome (Opus; revised as 8g2)

- **Built:**
  - Monitor routing through normal cords (§1.7): the Inspector's stereo-pair menu for `Output`
    blocks (`first_channel` 0, 2, 4, … unchanged in Rig JSON), `Output 3-4` box labels,
    hardware-numbered channels in `AudioEngine` (packed active channels mapped) and the device
    outputs the Rig's `Output` blocks need switched on automatically. (8g first built a hidden
    `DeviceIO::monitor` bus routed from Audio settings; 8g2 removed it.)
  - `BlockRegistry`: add `"Performance"` to `blockCategories[]`.
  - **Metronome** (`engine/blocks/Performance/MetronomeBlock.h/.cpp`, `Performance` section,
    no inputs, mono audio outlet `out`, `TailPolicy::instant`):
    - Synthesized transient clicks (short pitched sine + filtered noise burst: high accent
      on beat 1, mid on beats 2..N, soft tick on optional subdivisions `Off|1/8|1/8T|1/16`),
      zero external audio files.
    - Params: `active` (toggle), `level_db` (−60..0 dB), `subdiv_click` (`Off|1/8|1/8T|1/16`),
      `accent_db` (0..+12 dB), `tone_hz` (600–2400 Hz).
    - Triggered at exact sample offsets from `TempoContext` (`beatAtBlockStart` + `i * beatsPerSample`).
  - Fixture `tests/fixtures/rigs/metronome.tubarig.json` (Metronome → `Output 3-4`) rendered by
    `just rtsan` (the CLI writes as many channels as the rig's Outputs reach).
- **Tests & gates:**
  - `just test`: a Metronome wired to an `Output 3-4` leaves outputs 1–2 **bit-identical** and
    clicks only on 3–4; unwired it is silent; beat-1 peak is louder than beat-2 peak by
    `accent_db`; subdivision clicks land at exact fractions; survives 44.1 / 48 / 96 kHz ×
    blocks 1–2048; conformance (sources: no inputs, audio out; bypassed = silence).
  - `just drift-test`: Metronome click peaks stay **< 1 sample/min** over 5 minutes.
  - `just rtsan`, `just swap-test`, `just canvas-fps`.

### 8h. Looper (Opus)

> **Done 2026-12-07, by a different design (the human's call):** the Looper is a port of
> SousaFX's `jb.looper`, following the approved spec in `looper_port/JB_LOOPER_SPEC.md` (kept
> out of git), not the design below: one `button` (instant free-phase record, tap = graceful
> stop, 2+ taps = clear), `looper_length` 2–16 bars locked to the tempo, automatic tail capture,
> two alternating heads, 96 s buffer, `loop` + `dry` outlets, in **Time & space**
> (`engine/blocks/Delay/LooperBlock`), canvas state/progress readout. Not built from the list
> below: quantized Rec/Play, overdub/decay, undo, `Auto` length, `Engine Input`
> `looper_state`/`looper_phase`, Transport looper actions, a Looper line in `just drift-test`
> (unit tests check 40 passes stay within a sample instead). See PROGRESS.md.
> The human's later decisions (§7 #8–#13) replace the list below with **8h2**.

- **Built:**
  - **Looper** (`engine/blocks/Performance/LooperBlock.h/.cpp`, `Performance` section,
    stereo in/out, `TailPolicy::ringOut`):
    - Preallocated stereo `loopBuffer` and `undoBuffer` in `prepare()` (fixed max duration,
      default 60 s at `sampleRate`, zero audio-thread allocation).
    - State machine: `Stopped`, `ArmedRec`, `Recording`, `Playing`, `Overdubbing`,
      `ArmedStop`. Transitions quantize to `TempoContext` bar boundary (or beat, via
      `quantize` param: `Bar|Beat|Free`).
    - Params: `bars` (`1|2|4|8|16|Auto`), `quantize` (`Bar|Beat|Free`), `overdub_fb`
      (0–100 % decay per pass), `dry_mix` (pass-through dry, default 100 %), `loop_level_db`
      (−60..+6 dB), `rec_play` / `stop` / `clear` / `undo` trigger params (also controllable
      from Inspector).
    - 10 ms raised-cosine crossfade across the loop wrap seam (zero clicks on loop repeat
      or overdub punch-in/out).
    - Publishes lock-free `LooperStatus` (`state`, `phase` 0..1, `bars`) to `Engine`, so
      **Engine Input** exposes `looper_state` & `looper_phase` and the Rig canvas box draws
      a compact status + progress bar (like `Pitch Tracker`).
  - **Transport** binding sink gains `looper_rec_play`, `looper_stop`, `looper_clear`,
    `looper_undo`, `looper_length` (Index → bars).
  - Fixture `tests/fixtures/rigs/looper.tubarig.json` rendered by `just rtsan`.
- **Tests & gates:**
  - `just test`: quantized record starts on exact bar boundary, loops seamlessly (click
    detector < +3 dB at wrap seam), overdub sums & decays by `overdub_fb`, undo restores
    prior layer cleanly, clear fades to silence, `Engine Input` reads live `looper_state`
    and `looper_phase`, conformance passes.
  - `just drift-test`: 4-bar loop stays within **< 1 sample/min** of `TempoClock` over 5 min.
  - `just rtsan`, `just swap-test`, `just canvas-fps`.

### 8h2. Overdub looper, loopers to Performance, LooperState binding (Opus)

Planned 2026-12-07 (§7 #8–#13). Built after 8i, before 8j.

> **Done 2026-12-07** (PROGRESS.md). The one-button scheme below was confirmed by the human.
> Details settled while building: with a fixed length the loop closes by itself, so a press
> while recording makes it overdub once it closes; quantize applies only while the transport
> plays or Link is on; a double tap while recording closes at the last whole bar and stops;
> three 60 s buffers (loop, undo, the layer being written) so an overdub never touches undo.

- **Variants.** `Looper` gets two variants: **Dual-head** (the 8h jb.looper port, default, so
  rigs saved with no variant load unchanged) and **Overdub**. Both keep the `loop` (port 0) and
  `dry` (port 1) outlets, so a variant swap keeps the cords; the recording itself doesn't carry
  over (a swap is a new instance). Both move to the **Performance** section.
- **Overdub** (one playback head, `ringOut`): 60 s stereo loop buffer + one undo layer,
  preallocated in `prepare()`; 10 ms crossfade at the loop seam and at every punch in/out.
  - Params: `button` (momentary, as Dual-head), `quantize` (`Free|Beat|Bar`, default `Bar`:
    when a press takes effect), `looper_length` (`Auto|1|2|4|8|16` bars, default `Auto`),
    `overdub_fb` (0–100 %, the old layers' level on each overdub pass, default 100 %),
    `loop_level_db` (−60..+6 dB).
  - **One-button scheme (confirmed by the human, 2026-12-07):**
    a press acts at once (at the next quantize line); if it turns out to be the first of a
    double tap or a hold, its action is reverted and the gesture's action is taken instead.
    - Empty: press = record. Recording: press = close the loop and play. Playing: press =
      overdub. Overdubbing: press = play. Stopped with a loop: press = play from the top.
    - Double tap (< 400 ms) in any active state = stop (20 ms fade; the loop is kept).
    - Hold ≥ 1 s: playing/overdubbing = undo the last overdub layer (hold again = redo);
      stopped = clear.
  - **Auto length:** the press that closes the first loop sets the bar count (the nearest
    whole bar while the transport plays or Link is on). With the transport stopped and Link
    off, it sets the BPM instead: the bar count whose BPM is nearest the current one (within
    20–300), then starts the transport with beat 1 at the loop start.
- **`LooperState` binding block** (Tempo section, a source): `node` setting picks a Looper by
  id (with `node_type` fallback, as Target). Outlets: `state` (Index: 0 stopped, 1 armed,
  2 recording, 3 playing, 4 overdubbing, 5 stopping), `position` (Value 0..1 in the loop),
  `recording` (Gate: recording or overdubbing), `loop_start` (Trigger). Works for both
  variants. No Transport looper actions: a Target on `looper.button` drives either looper.
- Gates: §2 (drift-test gains an Overdub line: a 4-bar loop < 1 sample/min over 5 min).

### 8i. Drum Sampler (Opus)

> **Done 2026-12-07** (PROGRESS.md). Differences from the list below: samples play at file
> rate × 2^(tune/12) (no resample on load); the paths are `File` children of the node, and a
> changed file makes a new instance (a normal swap) instead of an atomic buffer swap; pads are
> params driven by Targets (no Transport pad actions, §7 #12).

- **Built:**
  - **Drum Sampler** (`engine/blocks/Performance/DrumSamplerBlock.h/.cpp`, `Performance`
    section, stereo audio out + `kick` `mod` outlet for sidechain ducking, `TailPolicy::ringOut`):
    - 4 pads: **Kick**, **Snare**, **Clap**, **Tom** (8-voice polyphony with gentle 2 ms
      voice-steal fade so rapid rolls never click).
    - **Factory kit** (`presets/samples/beat_thang/`, copied in 8i from the human's BKE Beat
      Thang samples in `/Users/jbaylies/Documents/Max 8/Projects/SousaFX-rnbo/media/`):
      - Pad 1 (Kick): `kick1.wav` (`media/kick/kick1.wav`)
      - Pad 2 (Snare): `snare6.wav` (`media/snare/snare6.wav`)
      - Pad 3 (Clap): `clap5.wav` (`media/clap/clap5.wav`)
      - Pad 4 (Tom): `tom5.wav` (`media/tom/tom5.wav`)
    - Off-thread WAV loader (`yup_audio_formats` + `yup::dr_libs`, resampled to `sampleRate`
      on load, swapped via compile/atomic) plus built-in synthesized 808-style fallback
      buffers generated in `prepare()` when a pad path is empty/missing or in headless tests.
    - Per-pad params: `level_db`, `pan`, `tune_st` (±12 st, cubic-interpolated playback),
      `retrigger` (`Off|1/4|1/8|1/16|1/32|1/8T|1/16T` — beat-repeat roll synced to
      `TempoContext` while pad gate is held), plus pad trigger gates.
    - Pads are momentary `pad1`..`pad4` params (gate: press plays, held = roll), driven by a
      Target like `looper.button`; no Transport pad actions (§7 #12).
    - Rig JSON stores optional `pad1_file`..`pad4_file` node properties; Inspector adds a
      file picker row for sample pads.
  - Fixture `tests/fixtures/rigs/drum_sampler.tubarig.json` rendered by `just rtsan`.
- **Tests & gates:**
  - `just test`: each pad triggers cleanly with synthesized fallback and with a loaded WAV;
    retrigger at `1/16` fires exact rolls locked to `TempoContext`; `kick` `mod` outlet
    pulses 0..1 on kick hits; tune ±12 st shifts pitch; Rig JSON round-trips sample paths;
    conformance passes.
  - `just rtsan`, `just swap-test`, `just canvas-fps`.

### 8j. Synced factory Performances & end-to-end verification (Sonnet)

> **Done 2026-12-07** (PROGRESS.md). Differences from the list below: Dub + Looper Jam uses the
> one-button Overdub looper on A (stop = double tap, clear = hold; §7 #10), so B toggles the
> plate; a Stutter sits before the delay so the echoes repeat the stutters. The pads are D-pad
> Targets (down kick, up snare, left clap, right tom). Synced Wobble's left stick steps the
> LFO's subdivision through a Scale onto its `subdiv` param (the Subdivision block's inlet is an
> Index, which a stick's Value can't feed); Start and D-pad up tap through Transport `tap`.

- **Built:**
  - New factory Performances in `presets/factory/` (v2 schema, Xbox controller layout
    consistent with 5c):
    - **Synced Wobble**: Tempo-synced LFO → Filter SVF + synced Dub Delay + Stutter on RB;
      D-pad / Start tap tempo; left stick up switches wobble subdivision (`Subdivision` block).
    - **Dub + Looper Jam**: Gain → EQ → synced Dub Delay → Plate → Looper + Drum Sampler
      pads on D-pad; A = Looper Rec/Play, B = Stop, hold B = Clear, LB = Stutter, Start = Tap.
  - Verify all existing factory presets (`Clean Tuba`, `Dub Delay Solo`, `Grit + Plate`,
    `Wobble Bass`, `Gain Stage`) still load, migrate cleanly, and pass
    `Presets.FactoryPresetsLoadAndPlay`.
- **Tests & gates:**
  - `just test`, `just drift-test`, `just rtsan`, `just swap-test`, `just canvas-fps` all
    green in one clean run.
  - Human play-test with tuba + Xbox controller + Ableton Link.

---

## 5. Touchpoints & gotchas for implementing agents

- **RTSan + CMake:** `build-rtsan/` builds only engine, CLI and tests (no app). Keep all
  tempo, Link, Looper, Metronome, and Drum Sampler DSP in `engine/` with `TUBARIG_NONBLOCKING`
  on audio-thread entry points; never pull `yup_gui` into `engine/`.
- **Strict warnings:** add `--system-header-prefix=ableton/` and `--system-header-prefix=asio/`
  in `CMakeLists.txt` when Link is added in 8f.
- **No audio-thread file I/O:** Drum Sampler WAV loading must happen on the worker/main
  thread (during `prepare()` or compile), never inside `process()`.
- **MeterBank & canvas:** `Metronome` is a source (no inputs, an audio outlet), and
  `Looper` / `Pitch Tracker` draw live status text on their box — follow `Pitch Tracker`'s
  pattern in `RigEditor` rather than inventing a second polling path.
- **Role tags on Delay & Tremolo:** give `sync` and `subdiv` consistent role tags (`"sync"`,
  `"subdiv"`) across all Delay variants and all Tremolo variants so hot-swapping variants
  preserves sync settings and bindings.
- **Existing tests stay green by default:** `sync` defaults to `Free` on every previously
  free-running block; `noTempo` defaults to 120 BPM 4/4 (2.0 s bar) so the 5 internal-2 s-bar
  ports remain identical at default tempo.

---

## 6. Reference files

- `PLAN.md` §3, §7–§9; `PLAN_APPENDIX.md` §A3–§A5, §A7, §A8, §A10
- `engine/core/Analysis.h`, `engine/core/EffectNode.h`, `engine/graph/Engine.h/.cpp`,
  `engine/graph/RenderPlan.h/.cpp`
- `engine/bindings/BindingBlock.h`, `engine/bindings/blocks/BindingBlocks.cpp`
- `engine/presets/Performance.h/.cpp`, `engine/presets/migrations/RigMigrations.h`
- `engine/blocks/IO/IOBlocks.h/.cpp`, `engine/blocks/StereoFxBlock.h/.cpp`

---

## 7. Decisions (the human, 2026-12-06)

1. **Monitor routing (revised in 8g2):** no hidden monitor bus; the Metronome (and any monitor
   feed) is wired with normal cords to an `Output` block on the monitor pair (e.g. `3-4`). It
   reaches no output unless wired, so it is safe for FOH on any interface; sending it to the
   mains (e.g. on a 2-output device) is an explicit cord to the main `Output`.
2. **Delay time-change mode:** keep **Repitch-only** for now (no `time_mode` selector in 8e).
3. **Chorus / Flanger / Allpass Phaser:** stay **free-Hz** for now (only `Barberpole comb`
   phaser gains sync from its internal 2 s bar).
4. **Looper cap & Auto length:** **60 s** fixed stereo cap (~46 MB per instance at 96 kHz);
   **Auto** length (first recorded loop sets the bar count) is included in **8h**.
5. **Drum Sampler factory kit:** bundle the four human-sampled BKE Beat Thang WAVs in
   `presets/samples/beat_thang/` (copied in 8i from `/Users/jbaylies/Documents/Max 8/Projects/SousaFX-rnbo/media/`):
   `kick/kick1.wav`, `snare/snare6.wav`, `clap/clap5.wav`, `tom/tom5.wav`. Keep synthesized
   fallback buffers for empty paths / headless tests.
6. **Performance tempo when Link is active:** when loading a `.tubaperf.json` while
   **Ableton Link** is enabled with ≥ 1 peer connected, ignore the Performance's saved BPM
   by default so TubaRig stays locked to the band's tempo.
7. **LFO `sync_mode` (`rate~` semantics):** synced LFOs (**LFO Classic** and **Control LFO**)
   expose `sync_mode` with Max/MSP `rate~`'s three modes: `Off` (default, continuous
   no-jump rate change), `Lock` (immediate phase snap on subdivision change), and `Cycle`
   (change speed immediately, resync phase on next bar boundary).

## 7b. Decisions (the human, 2026-12-07)

8. **Link human gate (8f):** checked with Live; it works very well.
9. **Overdub looper:** a variant of `Looper` (Dual-head + Overdub), not a separate type.
10. **Section:** both loopers sit in **Performance**, not Time & space (Stutter stays there).
11. **Controls:** the Overdub looper has a one-button scheme; either looper may grow a
    multi-button scheme later if a user asks. Its start is set by a `quantize` param
    (`Free|Beat|Bar`). Auto length sets the BPM when the transport is stopped and Link is off.
12. **LooperState binding block** as specified in 8h2 (no Transport looper actions); the same
    reasoning drops the Transport drum-pad actions (pads are params driven by Targets).
13. **Drum Sampler:** the four Beat Thang samples (kick1, snare6, clap5, tom5) and the
    planned roll choices (`Off|1/4|1/8|1/16|1/32|1/8T|1/16T`).
