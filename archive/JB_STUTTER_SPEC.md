# `jb.stutter` Behavioral Specification & TubaRig Implementation Plan

Extracted from `jb.stutter.rnbopat`, `jb.stutter.rnbopat.cpp`, and `description.json` (located alongside this spec in `stutter_port/`), and aligned with TubaRig's `EffectNode`, `TempoContext`, `Subdivision`, and test gates.

> [!IMPORTANT]
> **Repository / Licensing Hygiene for Implementation:**
> - `stutter_port/` sits at the repo root outside `engine/`, `app/`, `cli/`, and `tests/`, so CMake's `GLOB_RECURSE` will not compile `jb.stutter.rnbopat.cpp`.
> - **Do NOT commit `jb.stutter.rnbopat.cpp` to git:** TubaRig is `GPL-2.0-or-later`, whereas RNBO's generated `.cpp` carries Cycling '74's dual proprietary/GPLv3 export header. Hand-write the clean C++ port in `engine/blocks/Delay/StutterBlock.{h,cpp}` from `jb.stutter` (the author's own algorithm) under `GPL-2.0-or-later`, and remove or `.gitignore` `stutter_port/` before committing.

---

## 1. Approved TubaRig Design Decisions

1. **Replaces 8e `StutterBlock` (`Q1`):** This design **replaces** the 8e voice-spawning `StutterBlock` (`engine/blocks/Delay/StutterBlock.{h,cpp}`) as TubaRig's sole `Stutter` block (`type = "Stutter"`, `variant = ""`, `Time & space` palette category, `TailPolicy::ringOut`).
2. **Audio Inputs (`Q2`):** Single audio input port `{ "in", PortSpec::autoChannels }` (mono input duplicates to stereo `L = R` internally; stereo input uses channels `0` and `1`). SousaFX's wireless `r~ "#1 filterdelay L/R"` sum into `poke~` is **omitted for now** — document in `StutterBlock.h` that an auxiliary capture-only stereo inlet may be added later on request.
3. **Subdivisions & Half-Note Buffer (`Q3`):**
   - Uses TubaRig's standard 19-entry `Subdivision.h` table (`tempo::subdivParam`).
   - Maps `SubdivisionFamily` to staircase cycle lengths: `straight -> 8`, `triplet -> 6`, `dotted -> 4`, `quintuplet -> 5`.
   - Keeps the **strict half-note (`2` quarter-note beats) capture buffer** semantics (subdivisions longer than `1/2` clamp normalized buffer readout to `[0, 1]`, playing the half-note buffer). Preallocate the stereo buffer in `prepare(sr)` for the slowest supported tempo (`minBpm = 20.0` → half-note = `6.0 s` → `ceil(6.0 * sr) + 16` samples per channel; ~2.3 MB total at 96 kHz, zero audio-thread allocation).
4. **Two Stereo Audio Outputs — Not Summed Internally (`Q4`):**
   - `outputs = { { "stutter", 2 }, { "dry", 2 } }` (matching `jb.stutter`'s `out~ 1/2 = stutter L/R` and `out~ 3/4 = dry L/R`).
   - Derive `StutterBlock` directly from `EffectNode` (not `StereoFxBlock`, which assumes 1 output port and at most 12 parameters).
   - Port `0` (`"stutter"`) carries the wet stutter signal (`EffectNode` meters `outMeter`, applies `trim_out`, and measures `ringOut` `tailEnergy` on Port `0`).
   - Port `1` (`"dry"`) carries the dry signal: complementary-gated by $1 - e_{\text{wet}}$ when `dry_mode == Gated (0)`, or untouched unity dry when `dry_mode == Thru (1)`.
5. **Dedicated `wet_db` Parameter (`Q5`):** Keep `wet_db` (`-24..+3 dB`, default `-2 dB`), **removing** the original RNBO `clip~ 0 1` cap so `0..+3 dB` boosts up to `+3 dB` (`~1.4125×`).
6. **Rate-Independence, Non-4/4 Window Sizing & Direct `TempoContext` Lock (`Q6`):**
   - All 48 kHz sample counts in the RNBO patch (`rampsmooth~ 1000` → `20.833 ms`, `slide~ 480` → `10.0 ms`, Scatter `delay~ 512` → `10.667 ms`, and `96000`-sample buffer → `6.0 s` at `sr`) are converted to **sample-rate-independent time constants**.
   - Grain window ratio $r = W_{\text{ms}} / T_{\text{subdiv\_ms}}$ uses the true `TempoContext` subdivision duration $T_{\text{subdiv\_ms}} = \text{subdivBeats} \cdot \frac{60000}{\text{bpm}}$ so non-4/4 time signatures (`3/4`, `5/4`, `7/4`) window accurately.
   - Replaces RNBO's `metro 1000` stopped-phasor watchdog with `tempo::BeatTracker` (`TempoSync.h`), deriving master bar and half-note phase directly in `double` from `TempoContext` (`< 1 sample/min` drift gate).

---

## 2. Architecture & Signal Flow

```mermaid
flowchart TD
    Tempo["TempoContext / BeatTracker (double)"] --> BarPhasor["Offset Bar Phasor: frac(barPhase + 0.05 * offset)"]
    Tempo --> HalfPhasor["Offset Half-Note Phasor: frac((beat + offsetBeats) / 2)"]
    BarPhasor --> RefRate["Reference Subdiv Phasor (rate~ sync lock)"]
    HalfPhasor --> RecLogic["Write Counter & Beat 1/3 Freeze (or RC-505 Scatter)"]
    AudioIn["Audio In (mono->stereo or stereo)"] --> Poke["Half-Note Stereo Buffer (6 s preallocated)"]
    RecLogic --> Poke

    AccelIn["Accel (-100%..+100%, 0% = locked; forced 0% when Active == 0)"] --> AccelMap["Quadratic Speed Map + 35 ms Buzz Ceiling"]
    AccelIn --> PLLGate["200 ms Hold -> PLL Enable (when Accel == 0%)"]
    RefRate --> PLL["Tan(pi * err) Phase-Locked Loop"]
    PLLGate --> PLL
    AccelMap --> RateSum["Effective Rate Multiplier M_eff (150 ms linear smooth)"]
    PLL --> RateSum
    RateSum --> FreePhasor["Stutter Grain Phasor (rate~ sync off)"]

    FreePhasor --> Rev["Wrap-Latched Reverse (phi or 1 - phi)"]
    FreePhasor --> Stair["Wrap Counter -> Staircase Buffer Offset"]
    AccelIn --> Stair
    Rev --> BufIdx["Normalized Half-Note Read Position"]
    Stair --> BufIdx
    Poke --> Peek["4-Point Fast-Cubic Readout (peek~ interp 6)"]
    BufIdx --> Peek

    FreePhasor --> Win["Adaptive Trapezoid -> cos(pi/2 * smoothstep3)"]
    Peek --> ApplyWin["Grain De-Click Window"]
    Win --> ApplyWin
    ApplyWin --> BP["Chamberlin SVF Bandpass (48 Hz HP -> 12 kHz LP)"]
    BP --> Dip["Accel Volume Dip"]
    RateSum --> Dip
    Dip --> WetEnv["Wrap-Quantized Enable Envelope (smoothstep3, 20.83 ms)"]
    WetEnv --> Pan["2-Subdiv Smoothstep3 Equal-Power Autopanner"]
    FreePhasor --> Pan
    Pan --> Vol["Wet Level (-24..+3 dB -> 10 ms slide) -> Port 0: stutter (L/R)"]
    AudioIn --> DryGate["Dry Mode: Gated (1 - WetEnv) or Thru -> Port 1: dry (L/R)"]
```

---

## 3. TubaRig Block Interface & Parameter Specification

### 3.1 Ports & Metadata (`BlockInfo`)
- `type`: `"Stutter"`
- `variant`: `""`
- `inputs`: `{ { "in", PortSpec::autoChannels } }`
- `outputs`: `{ { "stutter", 2 }, { "dry", 2 } }`
- `tailPolicy`: `TailPolicy::ringOut`
- `latencyMeasurable`: `false` (`latencySamples() == 0`)

### 3.2 Parameters (`14` Block Parameters + `3` Common `EffectNode` Parameters)

| # | `id` | `name` | Range | Default | Taper / Unit | Choices | Role | Notes |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| 0 | `active` | `"Active"` | `0..1` | `0` | `toggle` | — | `"active"` | Engage stutter (quantized to grain wrap; released on `bypass`) |
| 1 | `subdiv` | `"Subdivision"` | `0..18` | `5` (`1/8`) | `integer` | `subdivisionChoices` | `"subdiv"` | Via `tempo::subdivParam(5)`; latched on grain wrap |
| 2 | `reverse` | `"Reverse"` | `0..1` | `0` | `toggle` | — | `"reverse"` | Latched on grain wrap |
| 3 | `accel` | `"Accel"` | `-100..100` | `0` | `linear`, `"%"` | — | `"accel"` | `0%` = grid-locked/PLL; `+100%` = fastest (~35 ms ceiling); `-100%` = `-1 oct` (`0.5×`). Forced to `0%` while `active == 0`. |
| 4 | `autopan` | `"Autopan"` | `0..100` | `0` | `linear`, `"%"` | — | `"width"` | 150 ms `rampsmooth`; 2-grain equal-power `smoothstep3` pan |
| 5 | `dry_mode` | `"Dry mode"` | `0..1` | `0` | `integer` | `"Gated\|Thru"` | `"dry_mode"` | Controls Port `1` (`dry`): `0` = `1 - wetEnv`, `1` = unity dry |
| 6 | `wet_db` | `"Wet level"` | `-24..3` | `-2` | `decibels`, `"dB"` | — | `"wet_level"` | `dbToGain` (unclipped up to `+3 dB`), 10 ms one-pole `slide` |
| 7 | `window_ms` | `"Window"` | `1..42` | `16` | `linear`, `"ms"` | — | `"window"` | Grain edge fade & subdiv-change mute ramp |
| 8 | `bandpass` | `"Bandpass"` | `0..1` | `1` | `toggle` | — | `"bandpass"` | `1` = 48 Hz–12 kHz Chamberlin SVF active (inverts RNBO's `bypass_stutter_bandpass` default `0`) |
| 9 | `scatter` | `"Scatter"` | `0..1` | `0` | `toggle` | — | `"scatter"` | Boss RC-505 live-reslicing mode (active when `accel == 0%`) |
| 10 | `offset` | `"Offset"` | `0..100` | `0` | `linear`, `"%"` | — | `"offset"` | Shifts bar/half-note phase forward by `0..5%` of a bar |
| 11 | `accel_dip` | `"Accel dip"` | `0..100` | `50` | `linear`, `"%"` | — | `"accel_dip"` | Attenuates wet level during positive `accel` ($M_{\text{eff}} < 1$) |
| 12 | `staircase_latch` | `"Stair latch"` | `0..1` | `0` | `toggle` | — | `"stair_latch"` | `0` = follows live `accel > 0`; `1` = latches peak `accel > 0` during hold |
| 13 | `staircase` | `"Staircase"` | `0..100` | `0` | `linear`, `"%"` | — | `"staircase"` | Per-grain step advance through half-note buffer |

*(Mapping `accel` $\in [-100, +100]\%$ to RNBO's `in 5` $a_{\text{raw}} \in [0, 1]$: $a_{\text{raw}} = 0.5 - 0.5 \cdot (\text{accel} / 100.0)$, so `+100%` [stick up/right] maps to $a_{\text{raw}} = 0.0$ [max speed-up], `0%` maps to $a_{\text{raw}} = 0.5$ [1× locked], and `-100%` [stick down/left] maps to $a_{\text{raw}} = 1.0$ [`-1 oct` half-speed].)*

---

## 4. Shared Mathematical Primitives

### 4.1 `smoothstep3` (`smootheststep`, 7th-Order Polynomial)
Zero 1st, 2nd, and 3rd derivatives at $x = 0$ and $x = 1$:

$$x_c = \text{clamp}(x, 0.0, 1.0)$$

$$\text{smoothstep}_3(x) = x_c^4 \Big(-20 x_c^3 + 70 x_c^2 - 84 x_c + 35\Big)$$

### 4.2 `RampSmooth` (RNBO `rampsmooth~` Semantics)
Stateful per-sample linear segment smoother (`upSamples`, `downSamples`):
- Whenever input $x[n] \neq x[n-1]$:
  - If $x[n] > y$: `remaining = max(1.0, upSamples)`, `inc = (x[n] - y) / remaining`.
  - Else if $x[n] < y$: `remaining = max(1.0, downSamples)`, `inc = (x[n] - y) / remaining`.
- Each sample:
  - If `remaining > 0`: `y += inc; remaining -= 1.0;` (clamp/snap to target when `remaining <= 0`).
  - Else: `y = x[n]`.
- **Rate-scaled durations:**
  - `150.0 ms` (`0.150 * sr` samples up & down) for the 4 modulation smoothers: PLL gate (`obj-9`), base accel multiplier (`obj-253`), effective rate multiplier (`obj-939`), and autopan depth (`obj-292`). *(Derived from RNBO's `loadmess 20 -> (1/20)*1000*3 = 150 ms`.)*
  - `20.8333 ms` (`(1000.0 / 48000.0) * sr` samples up & down) for the quantized enable crossfade (`obj-201`).
  - `up = 1` sample, `down = window_ms * 0.001 * sr` samples for the subdivision-change mute ramp (`obj-60`).

### 4.3 `Slide` (RNBO `slide~ 480 480` Semantics)
Per-sample one-pole smoother with time constant `10.0 ms` (`slideSamples = max(1.0, 0.010 * sr)`, matching `480` samples at 48 kHz), used on `wet_db` linear gain (`obj-321`) and staircase depth (`obj-285`):

$$y[n] = y[n-1] + \frac{x[n] - y[n-1]}{\text{slideSamples}}$$

---

## 5. Exact Per-Sample DSP Specification

### 5.1 Master Clock, Half-Note Buffer, Recording Freeze & RC-505 Scatter

1. **Exact `double` Phase from `BeatTracker`:**
   Call `beats.begin(*control.tempo, sr, numSamples)` at block start (`TempoSync.h`). At sample $i$:
   - Let $B = \text{beats.beatsPerBar()}$ (default `4.0`), $\text{bpm} = \max(20.0, \text{control.tempo->bpm})$, and $b[i] = \text{beats.beatAt}(i)$.
   - Phase offset in bars: $\Delta_{\text{bar}} = 0.05 \cdot (\text{offset\_pct} / 100.0) \in [0, 0.05]$, which equals $\Delta_{\text{beats}} = \Delta_{\text{bar}} \cdot B$ quarter-note beats.
   - Offset bar phasor:
     $$\phi_{\text{bar}}[i] = \text{frac}\left(\frac{b[i]}{B} + \Delta_{\text{bar}}\right) \in [0, 1)$$
   - Offset half-note phasor (`rate~ (2 / beatsPerBar) @sync lock` on $\phi_{\text{bar}}$, always 2 quarter-note beats per cycle):
     $$\phi_{\text{half}}[i] = \text{frac}\left(\frac{b[i] + \Delta_{\text{beats}}}{2.0}\right) \in [0, 1)$$
   - Active half-note buffer length in samples:
     $$L_{\text{half}} = \text{clamp}\left(\left\lfloor \frac{120.0}{\text{bpm}} \cdot f_s \right\rfloor,\ 2,\ L_{\text{alloc}}\right)$$

2. **Scatter Delay & Half-Note Write Counter (`obj-1185 -> obj-52 -> obj-1183 -> obj-350`):**
   - Raw half-note delta: $\delta_{\text{half}}[i] = \phi_{\text{half}}[i] - \phi_{\text{half}}[i-1]$ (is `< -0.5` on the single sample where a half-note wraps, i.e., beat 1 or beat 3 in 4/4).
   - `deltaDelayLine`: small preallocated fractional/integer ring buffer (max `ceil(0.020 * sr)` samples) with a `50 ms` linear crossfade when its delay time changes (matching RNBO `delay~ 512 512 @ramp 50`):
     - Target delay is `0` samples when `scatter == 0`, or `round((512.0 / 48000.0) * sr)` samples (`10.667 ms`, `512` at 48 kHz) when `scatter == 1`.
   - Delayed wrap gate: $g_{\text{wrap}}[i] = (\delta_{\text{half\_delayed}}[i] > -0.5) ? 1 : 0$ (`1` normally, `0` on the wrap sample, rising `0 -> 1` one sample after the wrap).
   - Write counter `writeIdx`:
     - If $g_{\text{wrap}}[i] == 0$: `writeIdx = 0`.
     - Else: `writeIdx += 1; if (writeIdx >= L_half) writeIdx = 0;`.

3. **Beat 1 / Beat 3 Freeze Latch & `poke~` (`obj-53 -> obj-59 -> obj-273 -> obj-4 -> poke~`):**
   - Effective enable gate: `on = (getParam(active) >= 0.5f) && (getParam(numBlockParams() + bypass) < 0.5f)`.
   - Effective raw accel input (gated to neutral while `!on`, per `obj-191`):
     $$a_{\text{raw}} = \text{on} \ ? \ \big(0.5 - 0.5 \cdot (\text{accel\_pct} / 100.0)\big) \ : \ 0.5$$
     $$a = \text{round}(a_{\text{raw}} \cdot 1000.0) \cdot 0.001$$
   - Scatter is allowed only when `a == 0.5` (`isNoAccel = (std::abs(a - 0.5) < 1e-6)`):
     $$f_{\text{req}} = \text{clamp}\big((\text{on} ? 1 : 0) - (\text{scatter} \cdot \text{isNoAccel}),\ 0,\ 1\big)$$
   - On the rising edge of $g_{\text{wrap}}$ (`prevWrapGate == 0 && g_wrap[i] == 1`, one sample after the half-note boundary):
     $$\text{latchedFreeze} \leftarrow f_{\text{req}}$$
   - **Buffer write (`poke~`):** If `latchedFreeze == 0` and `0 <= writeIdx < L_alloc`, write `bufL[writeIdx] = inL`, `bufR[writeIdx] = inR`. If `latchedFreeze == 1`, pause writing (buffer holds its captured half-note).

---

### 5.2 Subdivision Latch, Accel/Decel Curve & Phase-Locked Loop (PLL)

1. **Wrap-Latched Subdivision & Reference Locked Phasor (`obj-175`, `obj-968`):**
   - Let `subdivIdx = clampSubdivision(int(getParam(subdiv)))`, `reqBeats = subdivisionBeats(subdivIdx, B)`, and `reqS = reqBeats / B`.
   - On initial `reset()` OR whenever the stutter grain phasor wraps ($\Delta\phi_{\text{stutter}} < -0.5$):
     - Latch `activeSubdivIdx = subdivIdx`, `activeSubdivBeats = reqBeats`, and `activeS = reqS`.
     - If `activeS` changed on this sample, trigger `subdivMuteRamp` (`1.0 -> 0.0` over `window_ms`).
   - Reference locked subdivision phasor (`rate~ @sync lock` on $\phi_{\text{bar}}$ with multiplier `activeS`, equivalent to locking to the offset beat grid):
     $$\phi_{\text{ref}}[i] = \text{frac}\left(\frac{b[i] + \Delta_{\text{beats}}}{\text{activeSubdivBeats}}\right) \in [0, 1)$$

2. **Quadratic Accel / Decel Multiplier & 35 ms Buzz Ceiling (`obj-920..134`, `obj-253`):**
   - Let $S_{\text{whole}} = \text{activeSubdivBeats} / 4.0$ (subdivision as a fraction of a 4/4 whole note, matching SousaFX's 4/4 `main_subdiv`):
     $$M_{\text{fast}} = \frac{0.0175 \cdot (\text{bpm} / 120.0)}{S_{\text{whole}}} = \frac{35.0\text{ ms}}{T_{\text{subdiv\_ms}}}$$
     $$M_{\text{min}} = (S_{\text{whole}} < 0.0175) \ ? \ 0.8333333333333334 \ : \ M_{\text{fast}}$$
   - Base rate multiplier $M_{\text{base}}$:
     - If $|a - 0.5| < 10^{-6}$ (`accel == 0%`): $M_{\text{base}} = 1.0$.
     - Else if $a < 0.5$ (`accel > 0%`, speeding up):
       $$M_{\text{base}} = M_{\text{min}} + (2a)^2 \cdot (1.0 - M_{\text{min}})$$
     - Else ($a > 0.5$, `accel < 0%`, slowing down to `-1 oct`):
       $$M_{\text{base}} = 1.0 + (2a - 1.0)^2 \in (1.0, 2.0]$$
   - Smooth $M_{\text{base}}$ with `RampSmooth` (`150 ms` up/down) → $M_{\text{base\_smooth}}[i]$.

3. **Phase-Locked Loop (`obj-283..961`, `obj-966`):**
   - **200 ms PLL Re-Engage Timer (`obj-283 -> obj-281 -> obj-9`):**
     - Track `pllHoldSamples` (`0.200 * sr` samples):
     - While $|a - 0.5| \ge 10^{-6}$ (`accel != 0%`): `pllTarget = 0.0`, `pllTimer = 0` (timer cancelled).
     - When $a$ transitions to `0.5` (`accel == 0%`): start counting `pllTimer` up to `round(0.200 * sr)`; once reached, `pllTarget = 1.0`. (Initialize `pllTarget = 1.0` and smoothers to `1.0` in `reset()` so idle state starts locked.)
     - Smooth `pllTarget` with `RampSmooth` (`150 ms` up/down) → $g_{\text{pll}}[i] \in [0, 1]$.
   - **Steering Term & Free Stutter Phasor (`obj-918..939`, `obj-966`):**
     - Using previous sample's phase error $\Delta\phi_{\text{err}} = \phi_{\text{stutter}}[i-1] - \phi_{\text{ref}}[i-1]$:
       $$u_{\text{pll}}[i] = \text{clamp}\Big(-0.4 \cdot \tan\big(\pi \cdot (g_{\text{pll}}[i] \cdot \Delta\phi_{\text{err}} - 1.0)\big),\ -0.9,\ 0.9\Big)$$
     - Effective rate multiplier:
       $$M_{\text{eff}}[i] = \text{RampSmooth}_{150\text{ms}}\big(M_{\text{base\_smooth}}[i] - u_{\text{pll}}[i]\big)$$
     - Advance free grain phasor (`rate~ @sync off`):
       $$\Delta\phi_{\text{ref}} = \phi_{\text{ref}}[i] - \phi_{\text{ref}}[i-1] \quad (\text{wrapped to } [-0.5, 0.5] \text{ by } \pm 1.0)$$
       $$\phi_{\text{stutter}}[i] = \text{frac}\left(\phi_{\text{stutter}}[i-1] + \frac{\Delta\phi_{\text{ref}}}{\max(10^{-6}, M_{\text{eff}}[i])}\right)$$
     - Grain delta for downstream triggers: $\delta_{\text{stutter}}[i] = \phi_{\text{stutter}}[i] - \phi_{\text{stutter}}[i-1]$.

---

### 5.3 Staircase Scanner, Reverse, Cubic Readout & Grain Window

1. **Staircase Buffer Offset (`obj-244..325`, `obj-286..305`):**
   - Step cycle count $N$ from `subdivisions[activeSubdivIdx].family`:
     - `SubdivisionFamily::straight` → `8`
     - `SubdivisionFamily::triplet` → `6`
     - `SubdivisionFamily::dotted` → `4`
     - `SubdivisionFamily::quintuplet` → `5`
   - When `on` transitions `false -> true`: reset `stairPeak = 0.0`, enable step counter (`stairStep = 0`).
   - When `on` transitions `true -> false`: reset `stairPeak = 0.0`, `stairStep = 0`.
   - While `on`: on each grain wrap ($\delta_{\text{stutter}}[i] < 0$), increment `stairStep = (stairStep + 1) % N`.
   - Positive accel drive $a_{\text{up}} = \text{clamp}(1.0 - 2.0 \cdot a_{\text{raw}}, 0.0, 1.0)$ (`0..1` for `accel` `0%..+100%`, `0` for `accel <= 0%`):
     - Update `stairPeak = std::max(stairPeak, a_up)`.
     - $d_{\text{stair}} = (\text{staircase\_latch} \ge 0.5) \ ? \ \text{stairPeak} \ : \ a_{\text{up}}$.
   - Subdivision scan-range factor (`scale~ 0.03125 0.5 1 0` on whole-note-normalized subdivision $S_{\text{whole}} = \text{activeSubdivBeats} / 4.0$, matching 4/4 `main_subdiv`):
     $$w_{\text{sub}} = \text{clamp}\left(\frac{0.5 - S_{\text{whole}}}{0.5 - 0.03125},\ 0.0,\ 1.0\right)$$
   - Smoothed staircase depth $s_{\text{stair}}[i] = \text{Slide}_{10\text{ms}}\big(d_{\text{stair}} \cdot (\text{staircase\_pct} / 100.0)\big)$, giving normalized half-note offset:
     $$p_{\text{stair}}[i] = \text{stairStep} \cdot \text{clamp}\left(\frac{S_{\text{whole}}}{4.0},\ 0.0,\ 0.25\right) \cdot w_{\text{sub}} \cdot s_{\text{stair}}[i]$$

2. **Wrap-Latched Reverse & 4-Point Cubic Readout (`obj-34`, `obj-242`):**
   - On initial `reset()` or $\delta_{\text{stutter}}[i] < -0.5$: `revLatched = (getParam(reverse) >= 0.5f)`.
   - Directed grain phase: $\phi_{\text{dir}} = \text{revLatched} \ ? \ (1.0 - \phi_{\text{stutter}}[i]) \ : \ \phi_{\text{stutter}}[i]$.
   - Normalized half-note read position:
     $$p_{\text{buf}} = \text{clamp}\left(\phi_{\text{dir}} \cdot \frac{\text{activeSubdivBeats}}{2.0} + p_{\text{stair}}[i],\ 0.0,\ 1.0\right)$$
   - Sample position $\text{idx} = p_{\text{buf}} \cdot L_{\text{half}}$ (`0 <= idx <= L_half`), read per channel with RNBO's `fastcubicinterp` (`@interp 6`, wrapping indices on `[0, L_alloc - 1]` or clamping `[0, L_half - 1]`):
     - Let $k = \lfloor\text{idx}\rfloor$, $a = \text{idx} - k$, and samples $w, x, y, z$ at $k-1, k, k+1, k+2$ (wrapped modulo $L_{\text{half}}$):
       $$f_0 = z - y - w + x, \quad f_1 = w - x - f_0, \quad f_2 = y - w, \quad \text{sample} = ((f_0 a + f_1) a + f_2) a + x$$

3. **Adaptive Grain De-Click Window (`obj-182..30`):**
   - True subdivision duration $T_{\text{subdiv\_ms}} = \max(10^{-3},\ \text{activeSubdivBeats} \cdot \frac{60000.0}{\text{bpm}})$.
   - Ratio $r = W_{\text{ms}} / T_{\text{subdiv\_ms}}$, ramp fraction $u = \text{clamp}(r, 0.0, 0.5)$.
   - Symmetric trapezoid `trap`:
     $$\text{trap} = \begin{cases} \phi_{\text{stutter}} / u, & u > 0 \text{ and } \phi_{\text{stutter}} < u \\ 1.0 - \frac{\phi_{\text{stutter}} - (1.0 - u)}{u}, & u > 0 \text{ and } \phi_{\text{stutter}} > 1.0 - u \\ 1.0, & \text{otherwise} \end{cases}$$
   - Short-grain ceiling attenuation: $c = 1.0 - \text{clamp}(r - 0.5,\ 0.0,\ 0.7) \in [0.3, 1.0]$.
   - Mute value $m = \text{clamp}\big(\max(1.0 - c \cdot \text{trap},\ \text{subdivMuteRamp}[i]),\ 0.0,\ 1.0\big)$:
     $$w_{\text{grain}}[i] = \cos\left(\frac{\pi}{2} \cdot \text{smoothstep}_3(m)\right)$$

---

### 5.4 Bandpass, Accel Volume Dip, Quantized Enable, Autopanner & Dual Outputs

1. **Chamberlin SVF Bandpass (`bandpass >= 0.5f`, `obj-225..240`):**
   - Per channel (L and R), cascade **48 Hz Highpass** (`out = high`) → **12 kHz Lowpass** (`out = low`), with damping $d = 0.99$ and $f = \text{clamp}\big(\sin(2\pi \min(f_c, 0.25 f_s) / f_s),\ 0.001,\ 0.99\big)$:
     $$\begin{aligned}
     \text{low} &\mathrel{+}= f \cdot \text{band} \\
     \text{notch} &= x - d \cdot \text{band} \\
     \text{high} &= \text{notch} - \text{low} \\
     \text{band} &\mathrel{+}= f \cdot \text{high} - 0.0001 \cdot \text{band}^3
     \end{aligned}$$
   *(Run or bypass cleanly; optionally crossfade or keep filter state warm so toggling `bandpass` doesn't pop.)*

2. **Accel Volume Dip (`obj-222..61`):**
   $$g_{\text{dip}}[i] = 1.0 - 0.9 \cdot \left(\frac{\text{accel\_dip\_pct}}{100.0}\right) \cdot \big(1.0 - \text{clamp}(M_{\text{eff}}[i], 0.0, 1.0)\big)$$

3. **Grain-Quantized Enable Envelope (`obj-279..3`):**
   - Post-wrap trigger $g_{\text{en\_trig}}[i] = (\delta_{\text{stutter}}[i] > -0.5) ? 1 : 0$.
   - On rising edge (`prevEnTrig == 0 && g_en_trig[i] == 1`, one sample after grain wrap):
     $$\text{latchedEnable} \leftarrow (\text{on} ? 1.0 : 0.0)$$
   - Linear ramp over `20.8333 ms` (`(1000.0 / 48000.0) * sr` samples) shaped by `smoothstep3`:
     $$e_{\text{wet}}[i] = \text{smoothstep}_3\big(\text{RampSmooth}_{20.83\text{ms}}(\text{latchedEnable})\big), \qquad e_{\text{dry}}[i] = 1.0 - e_{\text{wet}}[i]$$

4. **2-Subdivision `smoothstep3` Equal-Power Autopanner (`obj-208..194`):**
   - Maintain $\phi_{\text{pan}}[i] \in [0, 1)$ at half the rate of $\phi_{\text{stutter}}$ (`rate~ 2 @sync lock`: advances by $0.5 \cdot \Delta\phi_{\text{stutter\_unwrapped}}$ each sample, locked so two consecutive grains span $[0, 0.5)$ and $[0.5, 1.0)$).
   - Smoothed depth $a_{\text{pan}}[i] = \text{RampSmooth}_{150\text{ms}}(\text{autopan\_pct} / 100.0)$:
     $$\text{lfo} = -\sin(2\pi \phi_{\text{pan}}[i])$$
     $$s = \text{smoothstep}_3\big(0.5 + 0.5 \cdot a_{\text{pan}}[i] \cdot \text{lfo}\big)$$
     $$g_{\text{pan},L} = \sqrt{2} \cdot \sin\left(\frac{\pi}{2} s\right), \qquad g_{\text{pan},R} = \sqrt{2} \cdot \cos\left(\frac{\pi}{2} s\right)$$

5. **Wet Output Gain & Dual Stereo Outputs:**
   - $g_{\text{wet}}[i] = \text{Slide}_{10\text{ms}}\big(10^{\text{wet\_db} / 20.0}\big)$ (unclipped above `0 dB` so `+3 dB` works).
   - **Output Port 0 (`stutter`, stereo):**
     $$\text{out}_0L[i] = y_{\text{bp},L}[i] \cdot g_{\text{dip}}[i] \cdot e_{\text{wet}}[i] \cdot g_{\text{pan},L} \cdot g_{\text{wet}}[i]$$
     $$\text{out}_0R[i] = y_{\text{bp},R}[i] \cdot g_{\text{dip}}[i] \cdot e_{\text{wet}}[i] \cdot g_{\text{pan},R} \cdot g_{\text{wet}}[i]$$
   - **Output Port 1 (`dry`, stereo):**
     - If `dry_mode == 0` (`Gated`): $\text{out}_1L[i] = \text{in}L[i] \cdot e_{\text{dry}}[i]$, $\text{out}_1R[i] = \text{in}R[i] \cdot e_{\text{dry}}[i]$.
     - If `dry_mode == 1` (`Thru`): $\text{out}_1L[i] = \text{in}L[i]$, $\text{out}_1R[i] = \text{in}R[i]$.

6. **`tailEstimateSeconds()`:**
   Store the last seen `TempoContext` in a `tempo::TempoMemo` during `process()`. Return:
   $$\min\big(12.0,\ \text{subdivisionSeconds}(\text{subdiv},\ \text{bpm},\ \text{beatsPerBar}) + 0.10\big)$$
   *(Ensures both `Conformance.RingOutTailsRetire` and `SwapTest`'s `"delete held Stutter"` ghost retirement pass cleanly.)*

---

## 6. TubaRig Touchpoints & Verification Checklist for Claude Opus

When replacing `StutterBlock`, update these exact call sites in `TubaRig`:

1. **`engine/blocks/Delay/StutterBlock.{h,cpp}`:**
   - Rewrite on `EffectNode` (2 stereo audio outputs: `stutter` and `dry`; 14 block parameters).
   - No changes needed in `engine/graph/BlockRegistry.cpp` (line 148 already registers `{ "Stutter", "", &make<StutterBlock>, space }`).
2. **`tests/ConformanceTests.cpp` (Automatic Check — Verify Behavior):**
   - `Runner::run` sums `outs[0] + outs[1]`.
   - When `active == 0` (default): `outs[0]` (`stutter`) is `0.0f` and `outs[1]` (`dry`) is `in`, so `outs[0] + outs[1] == in`.
   - When `bypass == 1`: `EffectNode::processNode` crossfades `outs[0]` to `dry` and fades `outs[1]` (`p >= 1`) to `0.0f`, so `outs[0] + outs[1] == dry` (`MixZeroAndBypassAreLatencyAlignedDry` passes!).
   - In `SurvivesParameterExtremes`: when all params jump to `max` (`active = 1`, `dry_mode = Thru`, `wet_db = +3 dB`, `staircase = 100%`), `outs[0] + outs[1]` stays well below `64.0f`.
3. **`cli/DriftTest.cpp` (`runEchoes(true, ...)` around line 185):**
   - Allocate a second output `ChannelBuffer` (`audio.outputs[1] = &dryOut; audio.numOutputs = 2;`) so `processNode` has both output buffers.
   - Remove `set("quantize", 2.0f)` (no `quantize` param); set `set("wet_db", 0.0f)` and `set("bandpass", 0.0f)` so the impulse centroid isn't shifted by SVF phase.
   - **Important half-note buffer detail:** `jb.stutter` always reads `[0, subdivSamples)` from the **beginning** of the half-note buffer (starting at beat `0`, `2`, `4`, ...). Place `stutterClick` inside beat `[0, 1)` (e.g., at `0.5 * samplesPerBeat`) and engage `active = 1.0f` around `0.6..0.8 * samplesPerBeat` (before beat `1.0` so the grain wrap at beat `1.0` latches `enable = 1`, and beat `2.0` freezes `poke~` keeping `[0, 2)` forever!). Then repeats of the `0.5`-beat click appear on `out` (Port 0) at `1.5, 2.5, 3.5, ...` beats for the entire 5-minute run with `< 1 sample/min` drift!
4. **`cli/SwapTest.cpp` (lines 471–483):**
   - Remove `{ "quantize", 0.0f }` from `stutterIdle` and `stutterHeld` (and note `engageAt = 1.0 s` is `2.0` beats at 120 BPM; ensure `active = 1` latches before `swapAt = 1.75 s` = `3.5` beats so `stutter` Port 0 is sounding across `[swapAt - window, swapAt + window]`).
5. **`tests/fixtures/rigs/stutter.tubarig.json`:**
   - Remove retired 8e params (`quantize`, `gate`, `decay`) from the `"stutter"` node.
   - Because `stutter` and `dry` are now separate stereo ports, add a cord from `"stutter"` `fromPort: 1` (`dry`) to `"out"` `toPort: 0` (alongside `"stutter"` `fromPort: 0` → `"delay"` → `"dub"` → `"out"`), so `just rtsan`'s offline render (`render-stutter.wav` with `stutter_bars.tubabind.json`) plays dry tuba on odd bars and gated stutter + dub echoes on even bars!
6. **`tests/StutterTests.cpp`:**
   - Keep `SyncedDelay.*` tests (lines 1–234) untouched; rewrite `Stutter.*` tests (lines 235–407) to test:
     - Dual stereo outputs (`Port 0 = stutter`, `Port 1 = dry`) in `Gated` vs. `Thru` modes and `wet_db` up to `+3 dB`;
     - Half-note capture & beat 1 / beat 3 recording freeze;
     - Wrap-quantized engage/release, `reverse`, and `subdiv` switching (`window_ms` de-click window);
     - Quadratic `accel` speed-up (to ~35 ms ceiling + `accel_dip` attenuation), decel (to `-1 oct`), idle `0%` gating, and **PLL phase re-lock** 200 ms after returning `accel` to `0%`;
     - **Scatter** live-reslicing mode (continues recording at `accel == 0%` with `10.67 ms` write-reset offset; inhibited when `accel != 0%`);
     - **Staircase** step scanning (`straight=8, triplet=6, dotted=4, quintuplet=5`, live vs. `staircase_latch` peak-hold);
     - 2-subdivision `smoothstep3` equal-power **Autopan** & 48 Hz–12 kHz **Bandpass** toggle;
     - Click-free transitions on a continuous 110 Hz sine.
7. **Run all TubaRig gates (`AGENTS.md` rule 13):**
   - `just test`
   - `just drift-test`
   - `just rtsan`
   - `just swap-test`
   - Append short summary entry to `PROGRESS.md`.
