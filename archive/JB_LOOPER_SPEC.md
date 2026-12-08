# `jb.looper` Behavioral Specification & TubaRig Implementation Plan

Extracted and cross-verified from `jb.looper.rnbopat`, `jb.looper.rnbopat.cpp`, and `description.json` (located alongside this spec in `looper_port/`), and aligned with TubaRig's `EffectNode`, `TempoContext`, `MeterBank`, `RigEditor` canvas, and test gates.

> [!IMPORTANT]
> **Repository / Licensing Hygiene for Implementation:**
> - `looper_port/` sits at the repo root outside `engine/`, `app/`, `cli/`, and `tests/`, so CMake's `GLOB_RECURSE` will not compile `jb.looper.rnbopat.cpp`.
> - **Do NOT commit `jb.looper.rnbopat.cpp` to git:** TubaRig is `GPL-2.0-or-later`, whereas RNBO's generated `.cpp` carries Cycling '74's dual proprietary/GPLv3 export header. Hand-write the clean C++ port in `engine/blocks/Delay/LooperBlock.{h,cpp}` from `jb.looper` (the author's own algorithm) under `GPL-2.0-or-later`, and remove or `.gitignore` `looper_port/` before committing.

---

## 1. Approved TubaRig Design Decisions

1. **New `LooperBlock` (`Q1`):**
   - Implemented as a new `EffectNode` block (`type = "Looper"`, `variant = ""`, `Time & space` palette category in `BlockRegistry`, `TailPolicy::ringOut`, `latencyMeasurable = false`).
   - **Audio Input:** `{ "in", PortSpec::autoChannels }` (mono input duplicates to stereo `L = R` internally; stereo input uses channels `0` and `1`).
   - **Two Stereo Audio Outputs — Not Summed Internally:**
     - `outputs = { { "loop", 2 }, { "dry", 2 } }` (matching `StutterBlock`'s dual-output pattern).
     - Port `0` (`"loop"`) carries the 100% wet summed loop playback `(Head A + Head B) * masterFadeGain` (`EffectNode` meters `outMeter`, applies `trim_out`, and measures `ringOut` tail silence on Port `0`).
     - Port `1` (`"dry"`) passes the unity dry input untouched (mono duplicated to stereo if mono in). Because recording and the `-60 dBFS` noise gate sample the input *before* output, live dry audio and loop playback remain cleanly separated.
2. **Single-Button Multi-Tap State Machine Inside the Block (`Q2`):**
   - Keeps `lm.tap_processor` inside `LooperBlock`, driven by a momentary `button` (`0..1`, `toggle`) parameter (`1` = pressed down, `0` = released up).
   - **Tap-hold threshold:** **`400 ms`** (matching exported `jb.looper.rnbopat.cpp`: button holds `< 400 ms` count as taps; holds `>= 400 ms` are ignored).
   - **Multi-tap grouping window:** **`400 ms`** from the release of the first tap in `State > 0` (`1 tap` $\to$ Graceful Stop; `2+ taps` $\to$ Immediate Fade & Clear).
   - In `State 0 (Stopped)`, recording begins **immediately on the `0 -> 1` down-stroke** with zero latency.
3. **Minimal Parameter List (`Q3`):**
   - Only **2 block parameters** (+ `3` common `EffectNode` parameters: `trim_in`, `trim_out`, `bypass`):
     - `button` (`0..1`, default `0`, `toggle`)
     - `looper_length` (`2..16` bars, default `8`, `integer`, unit `"bars"`, extended from RNBO's `4..16` down to `2..16` bars; latched only while `state == 0`).
   - Internal constants (`-60 dBFS` noise gate threshold, `1000 ms` noise gate release, `20 ms` record fade-in / clear fade-out) remain fixed inside the block.
4. **96-Second Preallocated Stereo Buffer (`Q4`):**
   - Preallocate `bufL` and `bufR` in `prepare(sr, maxBlock)` for **`96.0 s`** (`ceil(96.0 * sr) + 16` samples per channel; ~36.9 MB total at 48 kHz, ~73.7 MB at 96 kHz — fits 16 bars at 40 BPM per comment `obj-6`, zero audio-thread allocation).
5. **Direct `TempoContext` / `BeatTracker` Clock Lock (`Q5`):**
   - Derive the 1-bar master phasor $\phi_{\text{bar}}[i]$ directly in `double` from `tempo::BeatTracker` (`TempoSync.h`), preserving **free-phase instant record start** on button down-stroke while locking the $N_{\text{bars}}$ loop duration to the host tempo and current `beatsPerBar` (works accurately in 3/4, 4/4, 5/4, 7/4, etc.).
6. **Approved RNBO Bug Fixes & Cleanups (`Q6`):**
   - Fix all four RNBO bugs/quirks (detailed in Section 6):
     1. Scalar per-sample `L_rec` register (eliminates RNBO's `feedback~` `blockSize > 1` vector-lane clear bug);
     2. Reset a playback head's read index immediately on re-trigger + apply a `20 ms` recording end fade-out when truncated by the `2 × looper_length` hard cap (eliminates the Pass #3 Head B dropout and hard-cap clicks);
     3. Gate `stop_rec` state transition strictly to `state == 1` (eliminates the `Stopping -> Playing` revert);
     4. Gate head readout by `headActive && idx <= L_rec` (eliminates the 74.67-second background buffer scrubber and `1000 ms` post-clear mute hold).
7. **Canvas UI State & Progress Display (`Q7`):**
   - Expose lock-free atomic telemetry on `LooperBlock` (`LooperStatus`: state, active bar length, record progress `0..2`, Head A progress `0..2`, Head B progress `0..2`) and paint a compact Pure Data-style state indicator + dual-head / record progress bar right beside the `Looper` box in `RigEditor::paintMeters` (via `MeterBank::Meter::node`).

---

## 2. Architecture, State Machine & Signal Flow

### 2.1 Looper State Machine (`LooperState` $\in \{0, 1, 2, 3\}$)

```mermaid
stateDiagram-v2
    [*] --> Stopped_0 : prepare() / reset()
    Stopped_0 --> Recording_1 : button 0->1 (DOWN)\n[Immediate, 0 ms latency]\nLatch activeBars, reset ramp divider,\nrecActive = true, writeIdx = 0

    Recording_1 --> Playing_2 : Auto-Stop Recording (only while state == 1)\n(accum >= 1 && env < -60 dBFS)\nOR (accum >= 2, with 20 ms hard-cap fade-out)\n[Head B already playing since accum == 1]

    Playing_2 --> Stopping_3 : Single Tap (release + 400 ms window)\nOR bypass engaged\nplaybackTriggersEnabled = false\n(Active heads finish playing to L_rec)

    Stopping_3 --> Stopped_0 : Both Heads Finished\n(!headA.active && !headB.active && !triggers)\nClear L_rec, accum = 0,\nFlush pending looper_length

    Recording_1 --> Stopped_0 : 2+ Taps (400 ms window)\nStop rec, 20 ms fade-out,\nReset state & heads on fade completion
    Playing_2 --> Stopped_0 : 2+ Taps (400 ms window)\n20 ms fade-out,\nReset state & heads on fade completion
    Stopping_3 --> Stopped_0 : 2+ Taps (400 ms window)\n20 ms fade-out,\nReset state & heads on fade completion
```

### 2.2 DSP Signal Flow

```mermaid
flowchart TD
    Tempo["TempoContext / BeatTracker (double)"] --> BarPhasor["1-Bar Phasor: frac(beat / beatsPerBar)"]
    Btn["Param 0: button (0/1)"] --> Tap["TapProcessor\nState 0: instant on down (1)\nState >0: hold < 400 ms, 400 ms group window"]
    Len["Param 1: looper_length (2..16 bars)"] --> LenLatch["Idle-Only Latch (activeBars, updated in State 0)"]

    BarPhasor --> Div["Ramp Divider (jb.go.ramp.div.simple)\nwrap(delta, -0.5, 0.5) / activeBars -> wrap pulse"]
    LenLatch --> Div
    Tap -- "Start Record (State 0)" --> Div
    Div --> Accum["Loop Pass Counter (accum: 0, 1, 2, 3...)"]

    AudioIn["Audio In (mono->stereo or stereo)"] --> Env["max(|L|, |R|) -> RampSmooth (1-samp up, 1000 ms down)"]
    Env --> AutoStop["(accum >= 1 && env < -60 dBFS) || (accum >= 2)"]
    Accum --> AutoStop

    Tap -- "Start Record" --> Rec["Write Counter (1..L_rec) + 20 ms Start Fade-In\n(+ 20 ms End Fade-Out if hard-capped at accum == 2)"]
    AutoStop --> Rec
    AudioIn --> Rec
    Rec --> Buf["96 s Stereo Float32 Buffer (preallocated in prepare)"]

    Accum --> Parity["accum % 2"]
    Parity -- "odd (1, 3, 5...)" --> HeadB["Head B: reset idx=1, play 1..L_rec (1:1 interp none)"]
    Parity -- "even (2, 4, 6...)" --> HeadA["Head A: reset idx=1, play 1..L_rec (1:1 interp none)"]
    Buf --> HeadA
    Buf --> HeadB

    HeadA --> Sum["Stereo Sum (Head A + Head B)"]
    HeadB --> Sum
    Tap -- "2+ Taps Clear" --> Mute["Master Clear Fade (20 ms RampSmooth)"]
    Sum --> Out0["* Mute -> Port 0: loop (L/R)"]
    Mute --> Out0
    AudioIn --> Out1["Unity Dry -> Port 1: dry (L/R)"]
```

---

## 3. TubaRig Block Interface & Parameter Specification

### 3.1 Ports & Metadata (`BlockInfo`)
- `type`: `"Looper"`
- `variant`: `""`
- `inputs`: `{ { "in", PortSpec::autoChannels } }`
- `outputs`: `{ { "loop", 2 }, { "dry", 2 } }`
- `tailPolicy`: `TailPolicy::ringOut`
- `latencyMeasurable`: `false` (`latencySamples() == 0`)

### 3.2 Parameters (`2` Block Parameters + `3` Common `EffectNode` Parameters)

| # | `id` | `name` | Range | Default | Taper / Unit | Smooth | Role | Notes |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| 0 | `button` | `"Button"` | `0..1` | `0` | `toggle` | `SmoothMode::none` | `"button"` | Momentary footswitch (`1` = down, `0` = up). State `0`: starts recording immediately on `0 -> 1`. State `> 0`: taps held `< 400 ms` grouped over `400 ms` (`1` = graceful stop, `2+` = immediate fade & clear). |
| 1 | `looper_length` | `"Length"` | `2..16` | `8` | `integer`, `"bars"` | `SmoothMode::none` | `"length"` | Loop cycle length in bars (`2..16`). Latched immediately while `state == 0`; changes while active are queued and applied on return to `state == 0`. |

*(Common `EffectNode` parameters automatically appended: `trim_in`, `trim_out`, `bypass`.)*

### 3.3 Lock-Free Telemetry Snapshot (`LooperStatus`)

Exposed on `LooperBlock` for `RigEditor` (60 Hz UI read, written once per audio block on the audio thread with `std::memory_order_relaxed`):

```cpp
enum class LooperState : std::uint8_t
{
    stopped = 0,
    recording = 1,
    playing = 2,
    stopping = 3
};

struct LooperStatus
{
    LooperState state = LooperState::stopped;
    int activeBars = 8;          // currently latched loop length (2..16)
    float recordProgress = 0.0f; // writeIdx / predictedLoopSamples (0..1 main phrase, 1..2 tail)
    float headAProgress = 0.0f;  // headA.idx / predictedLoopSamples (0 when inactive)
    float headBProgress = 0.0f;  // headB.idx / predictedLoopSamples (0 when inactive)
    bool headAActive = false;
    bool headBActive = false;
};
```

*(Note: `predictedLoopSamples = activeBars * beatsPerBar * (60.0 / bpm) * sr`, matching RNBO's `obj-153..187` calculation `(240 / bpm) * sr * (beatsPerBar / 4) * activeBars`. Telemetry does **not** affect DSP.)*

---

## 4. Shared Mathematical Primitives & Tap Processor

### 4.1 `RampSmooth` (RNBO `rampsmooth~` Semantics)
Identical to `stutter::RampSmooth` in `engine/blocks/Delay/StutterBlock.h` (can be reused or placed in a small local `looper::RampSmooth` / shared DSP header):
- Whenever `x != last`:
  - `n = max(1.0, x > y ? upSamples : downSamples)`
  - `remaining = lround(n)`, `inc = (x - y) / remaining`, `last = x`
- Each sample:
  - If `remaining > 0`: `y = (--remaining > 0) ? (y + inc) : x`
  - Else: `y = x`
- **Used in two places:**
  1. **Noise gate peak envelope (`obj-132`):** `upSamples = 1.0`, `downSamples = 1.000 * sr` (`1000.0 ms`).
  2. **Master clear output fade (`obj-71`):** `upSamples = 0.020 * sr`, `downSamples = 0.020 * sr` (`20.0 ms`).

### 4.2 `TapProcessor` (`lm.tap_processor` Semantics, Sample-Clocked)
Sample-accurate C++ implementation of `lm.tap_processor` (`obj-247`) driven by `bool pressed = (getParam(button) >= 0.5f)` per sample (so timing is deterministic in offline renders, tests, and any block size, with zero wall-clock dependency):
- Constants (computed in `prepare(sr)`):
  - `tapHoldMaxSamples = lround(0.400 * sr)` (`400 ms` hold threshold, `Q2`)
  - `tapGroupWindowSamples = lround(0.400 * sr)` (`400 ms` multi-tap window)
- State:
  - `bool prevPressed = false`
  - `bool ignoreNextRelease = false` *(prevents the button-up from a State-0 instant start from entering the State-1 timer)*
  - `bool timingHold = false`
  - `std::int64_t holdSamples = 0`
  - `bool windowOpen = false`
  - `std::int64_t windowRemaining = 0`
  - `int tapCount = 0`
- Per-sample update (`step(bool pressed, LooperState state)` $\to$ `TapEvent { none, singleTap, multiTap }`):
  1. **Rising edge (`pressed && !prevPressed`):**
     - If `state == LooperState::stopped`:
       - `ignoreNextRelease = true`, `timingHold = false`, `windowOpen = false`, `tapCount = 0`
       - Return **`TapEvent::singleTap`** immediately (`0`-sample latency!).
     - Else (`state != stopped`):
       - `ignoreNextRelease = false`, `timingHold = true`, `holdSamples = 0`.
  2. **While held (`pressed && timingHold`):**
     - `holdSamples += 1`.
  3. **Falling edge (`!pressed && prevPressed`):**
     - If `ignoreNextRelease`:
       - `ignoreNextRelease = false` (discard release of State-0 start press).
     - Else if `timingHold`:
       - `timingHold = false`.
       - If `holdSamples < tapHoldMaxSamples` (`< 400 ms`):
         - `tapCount = std::min(4, tapCount + 1)`.
         - If `!windowOpen` (`onebang` armed):
           - `windowOpen = true`, `windowRemaining = tapGroupWindowSamples` (`400 ms` from first tap release; subsequent taps do *not* restart the window).
  4. **Window countdown (`windowOpen`):**
     - `windowRemaining -= 1`.
     - If `windowRemaining <= 0`:
       - `windowOpen = false`; `int k = tapCount; tapCount = 0;`
       - If `k == 1`: return **`TapEvent::singleTap`**.
       - If `k >= 2`: return **`TapEvent::multiTap`**.
  5. `prevPressed = pressed;`

- **Dispatching `TapEvent` directly on `state` (no parity counter needed):**
  - `TapEvent::singleTap`:
    - If `state == LooperState::stopped` (and not bypassed): **Start Record** (`stopped -> recording`).
    - Else if `state == LooperState::playing`: **Graceful Stop** (`playing -> stopping`, `playbackTriggersEnabled = false`).
    - Else (`recording` or `stopping`): **Ignored** (matching RNBO `gate obj-182` disallowing single-taps while recording or stopping).
  - `TapEvent::multiTap`:
    - In any active state (`recording`, `playing`, `stopping`): **Start Immediate Clear** (stop recording immediately, set `clearFadeTarget = 0.0` over `20 ms`, and finalize clear when the `20 ms` fade reaches `0.0`).

---

## 5. Exact Per-Sample DSP Specification

### 5.1 Preallocation & Rate-Independent Constants (`prepare(sr, maxBlock)`)
- `bufferSeconds = 96.0` (`Q4`) $\to$ `allocLen = static_cast<std::int64_t>(std::ceil(96.0 * sr)) + 16`.
- `bufL.assign(allocLen, 0.0f)`, `bufR.assign(allocLen, 0.0f)` (no audio-thread allocation).
- `fadeSamples = std::max<std::int64_t>(1, std::llround(0.020 * sr))` (`20.0 ms`, `960` at 48 kHz).
- `gateThresh = 0.001` (`-60.0 dBFS`, `std::pow(10.0, -60.0 / 20.0)`).
- `gateEnv.setTimes(1.0, 1.000 * sr)` (`1`-sample attack, `1000.0 ms` linear release).
- `masterFade.setTimes(0.020 * sr, 0.020 * sr)` (`20.0 ms` linear up/down).
- `armDelaySamples = std::max<std::int64_t>(1, std::llround(0.100 * sr))` (`100.0 ms`, `4800` at 48 kHz).

### 5.2 Master 1-Bar Phasor & $N_{\text{bars}}$ Slope Divider (`jb.go.ramp.div.simple.gendsp`)
At block start: `beats.begin(*control.tempo, sr, numSamples)` and `tempoMemo.update(*control.tempo)`.
At sample $i$:
1. **1-bar master phasor in `double`:**
   - $B = \max(1.0,\ \text{beats.beatsPerBar()})$, $b[i] = \text{beats.beatAt}(i)$.
   - $\phi_{\text{bar}}[i] = \text{frac}(b[i] / B) \in [0, 1)$.
   - Unwrapped bar slope (handle first sample after `reset()` by initializing `prevPhiBar = phiBar[0]`):
     $$d_{\text{bar}}[i] = \text{wrap}\big(\phi_{\text{bar}}[i] - \phi_{\text{bar}}[i-1],\ -0.5,\ 0.5\big)$$
   - *(Note: clamp negative transport seek jumps if needed, or follow `wrap(delta, -0.5, 0.5)` strictly. When the host transport is stopped, `beats.beatAt(i)` is constant so $d_{\text{bar}} = 0$.)*
2. **$N_{\text{bars}}$ Follower Ramp & Wrap Pulse (`gen_01_perform`):**
   - On `startRecord` sample (`rStart == true`): `phiLoop = 0.0`, `prevPhiLoop = 0.0`, `wrapPulse = false`.
   - Otherwise:
     $$d_{\text{loop}}[i] = \frac{d_{\text{bar}}[i]}{\text{activeBars}}$$
     $$\phi_{\text{loop}}[i] = \text{wrap}\big(\phi_{\text{loop}}[i-1] + d_{\text{loop}}[i],\ 0.0,\ 1.0\big)$$
     $$\text{wrapPulse} = \big(\phi_{\text{loop}}[i] - \phi_{\text{loop}}[i-1] \le -0.99\big)$$
3. **100 ms Arming & Loop-Pass Counter (`accum`):**
   - On `startRecord`: `armRemaining = armDelaySamples`, `accumEnabled = false`, `playbackTriggersEnabled = false`, `accum = 0`.
   - While `armRemaining > 0`: decrement `armRemaining`; when it reaches `0` (provided we didn't clear/stop in the meantime): `accumEnabled = true`, `playbackTriggersEnabled = true`.
   - On each sample while `accumEnabled && wrapPulse`: `accum += 1`.

### 5.3 Noise-Gate Envelope, Auto-Stop Recording & Buffer Capture
1. **Input stereo channels:** `inL = in0[i]`, `inR = (inChannels >= 2 ? in1[i] : in0[i])`.
2. **Stereo Peak Envelope:**
   $$y_{\text{env}}[i] = \text{gateEnv.process}\big(\max(|\text{in}_L|,\ |\text{in}_R|)\big)$$
3. **Auto-Stop Recording Condition (evaluated only while `state == LooperState::recording`):**
   - `belowGate = (y_env[i] < 0.001)` (`-60 dBFS`).
   - `naturalStop = (accum >= 1) && belowGate`
   - `hardCapStop = (accum >= 2)`
   - If `naturalStop || hardCapStop`:
     - If `hardCapStop` (and `writeIdx > 0` and not already silent): apply an **in-place retroactive `20 ms` linear fade-out** to the last `min(fadeSamples, writeIdx)` written samples of `bufL`/`bufR` ending at `writeIdx` (e.g., for $k = 0 \dots M-1$, scale `buf[writeIdx - k]` by $k / M$) so a loud note cut off by the $2 \times N_{\text{bars}}$ hard cap never clicks at `L_rec`!
     - `recActive = false`, `writeIdx = 0`, `state = LooperState::playing`.
4. **Recording Write (`while recActive`):**
   - Increment `writeIdx += 1`.
   - `L_rec = std::max(L_rec, writeIdx)` (capped at `allocLen - 1`).
   - Linear `20 ms` start fade-in:
     $$g_{\text{in}} = \frac{\min(\text{writeIdx},\ \text{fadeSamples})}{\text{fadeSamples}}$$
   - If `writeIdx < allocLen`:
     $$\text{buf}_L[\text{writeIdx}] = \text{in}_L \cdot g_{\text{in}}, \qquad \text{buf}_R[\text{writeIdx}] = \text{in}_R \cdot g_{\text{in}}$$

### 5.4 Dual Alternating Overlapping Playback Heads (`Head A` & `Head B`)
- On the exact sample `accum` increments (`accum > prevAccum`) AND `playbackTriggersEnabled`:
  - If `(accum % 2) == 1` (**odd: `1, 3, 5, ...`**): launch **Head B** (`headB.active = true`, `headB.idx = 0`).
  - If `(accum % 2) == 0` (**even: `2, 4, 6, ...`**): launch **Head A** (`headA.active = true`, `headA.idx = 0`).
  - *(Resetting `idx = 0` immediately on launch fixes Bug 2 so Pass #3 never drops out when `L_rec == 2 * L_loop`.)*
- For each head $H \in \{A, B\}$ on every sample:
  - If `H.active`:
    - `H.idx += 1`.
    - If `H.idx > L_rec` or `H.idx >= allocLen`:
      - `H.active = false`, `H.idx = 0`, `y_H_L = y_H_R = 0.0f`.
    - Else:
      - `y_H_L = bufL[H.idx]`, `y_H_R = bufR[H.idx]` (exact `1:1` non-interpolated readout, `@interp none`).
  - Else:
    - `y_H_L = y_H_R = 0.0f`.

### 5.5 Graceful Stop Completion, Immediate Clear Fade, Bypass & Dual Outputs
1. **Immediate Clear Fade (`clearing == true`):**
   - When multi-tap clear triggers: `recActive = false`, `writeIdx = 0`, `playbackTriggersEnabled = false`, `accumEnabled = false`, `clearing = true`, `clearFadeTarget = 0.0`.
   - `g_mute = masterFade.process(clearFadeTarget)`.
   - Once `clearing && g_mute <= 1e-6`:
     - Complete reset: `headA = {}`, `headB = {}`, `L_rec = 0`, `accum = 0`, `state = LooperState::stopped`, `clearing = false`, `clearFadeTarget = 1.0`, `masterFade.reset(1.0)` (instant re-arm while both heads are already `0.0`, eliminating RNBO's `1000 ms` dead mute hold).
2. **Graceful Stop Completion (`state == LooperState::stopping`):**
   - When `!headA.active && !headB.active && !playbackTriggersEnabled`:
     - Reset: `accumEnabled = false`, `accum = 0`, `L_rec = 0`, `state = LooperState::stopped`.
3. **Idle-Only `looper_length` Latch:**
   - Every sample (or at block start and on return to `stopped`):
     - `pendingBars = std::clamp(static_cast<int>(std::lround(getParam(looperLength))), 2, 16)`.
     - If `state == LooperState::stopped`: `activeBars = pendingBars`.
4. **Bypass Handling (`TailPolicy::ringOut`):**
   - Let `bypassed = (getParam(numBlockParams() + EffectNode::bypass) >= 0.5f)`.
   - When `bypassed` rises `false -> true`:
     - If `state == LooperState::recording`: trigger immediate clear (or stop recording & let active head finish).
     - If `state == LooperState::playing`: transition to `LooperState::stopping` (`playbackTriggersEnabled = false`) so the currently sounding pass rings out naturally and then goes silent (`< -80 dBFS`) for `EffectNode`'s ring-out bypass silence hold!
5. **Dual Stereo Outputs:**
   - **Port 0 (`loop`, stereo):**
     $$\text{out}_0L[i] = (y_{A,L} + y_{B,L}) \cdot g_{\text{mute}}, \qquad \text{out}_0R[i] = (y_{A,R} + y_{B,R}) \cdot g_{\text{mute}}$$
   - **Port 1 (`dry`, stereo):**
     $$\text{out}_1L[i] = \text{in}_L[i], \qquad \text{out}_1R[i] = \text{in}_R[i]$$
6. **`tailEstimateSeconds()`:**
   - Using `tempoMemo`:
     $$\text{barsSec} = \text{activeBars} \cdot \text{beatsPerBar} \cdot \frac{60.0}{\max(20.0,\ \text{bpm})}$$
     Return `static_cast<float>(std::clamp(barsSec + 0.10, 0.10, 12.0))` *(always satisfies `0.0f < tail <= 12.0f` for `Conformance.RingOutTailsRetire` and `SwapTest`)*.

---

## 6. Resolved RNBO Bugs & Quirks (Approved in `Q6`)

1. **Bug 1 (`feedback~` vector-size bug on `L_rec` at `blockSize > 1`):** Replaced RNBO's `maximum~` + vector-buffered `feedback~` (`obj-116`) with a true per-sample scalar `std::int64_t recordedLengthSamples` (`L_rec`), cleared atomically to `0` regardless of block size.
2. **Bug 2 (Head B dropout on Pass #3 at `2 × looper_length` hard cap):** Launching Head A or Head B immediately resets `idx = 0` and sets `active = true`, preventing the `L_rec == 2 * L_loop` self-stop race. Hard-capped recordings (`accum >= 2`) also get a `20 ms` retroactive end fade-out at `L_rec`.
3. **Bug 3 (`Stopping -> Playing` revert via un-gated `edge~ obj-183`):** `stop_rec` is evaluated strictly while `state == LooperState::recording`.
4. **Quirk 4 (74.67-second background scrubber & `1000 ms` post-clear mute):** Gating playback readout by `head.active && head.idx <= L_rec` removes the need for any background zero-scrubber (`0` CPU, `0` `memset`), and `masterFade` re-arms immediately once the `20 ms` clear fade-out finishes and both heads are inactive.

---

## 7. TubaRig Canvas UI Display Specification (`Q7`)

TubaRig paints per-block extras in `RigEditor::paintMeters(yup::Graphics& g, const CanvasBox& box, yup::Rectangle<float> r)` (`app/editor/RigEditor.cpp`), where `meters.find(box.id)` already provides `m->node` (`EffectNodePtr`), alongside the existing `Pitch Tracker` readout (`paintAnalysis`).

### 7.1 Telemetry Hook
- Add `LooperStatus getLooperStatus() const noexcept;` on `LooperBlock` (reading packed/relaxed `std::atomic` fields updated at the end of each `process()` call, zero locks).
- In `RigEditor::paintMeters`, if `box.label == "Looper"` and `m != nullptr`:
  - `if (const auto* looper = dynamic_cast<const LooperBlock*>(m->node.get()))` call `paintLooperStatus(g, r, looper->getLooperStatus(), xAfterMeters)`.

### 7.2 Visual Design (Pure Data Aesthetic, Matching `Theme.h` & `RigEditor.cpp`)
Drawn cleanly **to the right of the `Looper` box's in/out meter bars** (at `x = xAfterMeters + 4 * z`, vertically aligned with the `20 px * z` box height, scaling with `z = canvas.getZoom()`):
1. **State Badge / Dot + Label** (`11 px * z` monospace font):
   - `stopped`: dim/grey hollow square or `"STOP"` (alpha `0.45f`, `theme::colors.dim`)
   - `recording`: filled red dot (`theme::colors.red`) + `"REC"`
   - `playing`: filled green dot (`theme::colors.green`) + `"PLAY"`
   - `stopping`: amber/blue or outlined green dot (`theme::colors.blue`) + `"STOP..."`
2. **Compact Progress Bar(s)** (`~48 px * z` wide, stacked neatly beside the state tag, `1 px` `ink` border on `paper`/`faint` fill):
   - During `recording`: single horizontal progress fill in `theme::colors.red` for `min(1.0f, recordProgress)` (and when `recordProgress > 1.0f`, i.e., capturing the post-loop decay tail, a secondary thin tail bar or lighter red fill for `recordProgress - 1.0f` alongside Head B's active play bar!).
   - During `playing` / `stopping`: two thin stacked horizontal bars (top = **Head A**, bottom = **Head B**) filled in `theme::colors.green` (or `theme::colors.blue` while `stopping`) showing `clamp(headProgress, 0.0f, 1.0f)` (or tick mark at `0.5` / `1.0` showing main phrase vs. tail overlap!).
   - When `stopped`: empty outlined track showing `activeBars` (e.g., `"8b"`).

---

## 8. TubaRig Touchpoints & Verification Checklist

1. **`engine/blocks/Delay/LooperBlock.{h,cpp}` (New):**
   - Implement `LooperBlock final : public EffectNode` per Sections 3–6.
   - Zero audio-thread allocations (`96.0 s` stereo buffers allocated in `prepare()`).
2. **`engine/graph/BlockRegistry.cpp`:**
   - `#include "engine/blocks/Delay/LooperBlock.h"`
   - Register `{ "Looper", "", &make<LooperBlock>, space }` right beside `Stutter` (line ~149).
3. **`app/editor/RigEditor.{h,cpp}`:**
   - Add `void paintLooperStatus(yup::Graphics& g, yup::Rectangle<float> r, const LooperStatus& status, float xStart);` and invoke it from `paintMeters()` when `box.label == "Looper"`.
4. **`tests/LooperTests.cpp` (New):**
   - Unit tests covering:
     - Instant `0`-sample down-stroke record start from `State 0`, `20 ms` start fade-in, and `dry` Port 1 unity pass-through;
     - Free-phase start (mid-bar stomp) with exact $N_{\text{bars}}$ loop duration across `2..16` bars and non-4/4 time signatures (`3/4`, `5/4`);
     - Automatic post-loop decay tail capture (`N..2N` bars) stopping cleanly when stereo peak envelope drops below `-60 dBFS` after `1000 ms` release;
     - Seamless dual-head overlapping playback (`Head B` odd passes `1, 3, 5...`, `Head A` even passes `2, 4, 6...`) verifying tail + new-pass summation with zero cutoff;
     - `2 × looper_length` hard cap: `20 ms` retroactive end fade-out AND **no Pass #3 Head B dropout** (Bug 2 regression test);
     - Single-tap Graceful Stop (`State 2 -> 3 -> 0` after `400 ms` grouping window, letting active heads finish to `L_rec`) and no false `3 -> 2` revert when live audio is present during `Stopping` (Bug 3 regression test);
     - Multi-tap Immediate Clear (`2`, `3`, `4` taps within `400 ms`, `< 400 ms` hold threshold; long holds `>= 400 ms` ignored) from `Recording`, `Playing`, and `Stopping`, verifying `20 ms` click-free fade-out and instant readiness for a new loop without stale audio or `L_rec` corruption across block sizes `1, 64, 333` (Bug 1 & Quirk 4 regression tests);
     - Idle-only `looper_length` latching (changes during `Recording`/`Playing`/`Stopping` take effect only after returning to `Stopped`);
     - `LooperStatus` telemetry values across all 4 states.
5. **Automatic Conformance Verification (`tests/ConformanceTests.cpp`):**
   - `Catalog.CategoriesAndVariantOrder`, `SurvivesRatesAndBlockSizes`, `SurvivesParameterExtremes`, `MixZeroAndBypassAreLatencyAlignedDry`, `RingOutTailsRetire`.
6. **Run All TubaRig Gates (`AGENTS.md` rule 13):**
   - `just test`
   - `just drift-test`
   - `just rtsan`
   - `just swap-test`
   - Append summary entry to `PROGRESS.md`.
