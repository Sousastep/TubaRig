// SPDX-License-Identifier: GPL-2.0-or-later
// Looper: a port of the human's SousaFX `jb.looper` (RNBO), written for TubaRig from its
// behavioural spec (looper_port/JB_LOOPER_SPEC.md; the RNBO export itself is not used or included).
#pragma once

#include "engine/blocks/Delay/StutterBlock.h"  // stutter::RampSmooth (RNBO rampsmooth~)
#include "engine/core/EffectNode.h"
#include "engine/core/Looper.h"
#include "engine/core/ModLane.h"
#include "engine/dsp/LoopFxGuard.h"
#include "engine/dsp/TempoSync.h"

#include <atomic>
#include <cstdint>
#include <vector>

namespace tubarig
{

namespace looper
{
/** lm.tap_processor, clocked by samples (deterministic at any block size). */
class TapProcessor
{
public:
    enum class Event
    {
        none,
        start,      // a down-stroke while stopped: recording starts on this sample
        singleTap,  // one tap (held < 400 ms), 400 ms after its release
        multiTap    // 2..4 taps whose first was released < 400 ms before the window closed
    };

    void prepare (double sampleRate) noexcept;
    void reset() noexcept;
    Event step (bool pressed, LooperState state) noexcept;

private:
    std::int64_t holdMax = 1, window = 1;
    bool prevPressed = false, ignoreNextRelease = false, timingHold = false, windowOpen = false;
    std::int64_t holdSamples = 0, windowRemaining = 0;
    int tapCount = 0;
};
} // namespace looper

/** Looper, variant Dual-head: SousaFX's `jb.looper`, a one-button free-start looper whose loop length is locked
    to the tempo.

    - Stopped: pressing `button` starts recording on that very sample (wherever the bar is).
    - Recording: the loop is `looper_length` bars at the engine's tempo and metre, counted
      from the press. When it has run once, a playback head (B) starts at the top while
      recording carries on to capture the decay of the last note: recording stops when the
      input has stayed below -60 dBFS (1 s release on its peak envelope), or at twice the
      loop length (with a 20 ms fade at the cut).
    - Playing: two heads take turns at each loop start (B on odd passes, A on even), each
      playing the whole recording, so the captured tail of one pass overlaps the start of the
      next.
    - One tap (held < 400 ms; taps are grouped over 400 ms from the first release) while
      playing: stop gracefully (the sounding passes finish, then stopped). Two to four taps in
      any active state: clear (the loop fades out over 20 ms, then stopped, ready at once).
      A single tap while recording or stopping is ignored, as are holds of 400 ms or more.
    - `looper_length` (2..16 bars) is latched only while stopped.
    - Bypass (ring-out): while playing it stops gracefully; while recording the tail it stops
      recording (20 ms fade) and stops gracefully; while recording the first pass it clears.
      The node stops running once its output has been quiet for 100 ms (EffectNode's ring-out
      bypass), so un-bypassing a looper that is still stopping clears it (20 ms fade).

    Two stereo outputs, not summed: port 0 `dry` (the input, untouched) and port 1 `loop`
    (the heads, 100 % wet). The loop clock is the engine's tempo per sample
    (tempo::BeatTracker), so the loop never drifts from the beat grid's tempo.

    Modulation lane (PLAN_VFX §4): what `mod` carries is recorded, faded and played with the
    audio, by the same heads: `mod dry` is the inlet, `mod wet` the loop's (overlapping passes
    add up, limited to 0..1). Its 96 s are allocated only once `mod` is wired.

    Effects on inlets of their own (SousaFX's timefxbypass): what comes in at `fx` (the wet of a
    Stutter or a Delay before the looper) and `mod fx` passes to the dry outlets like the input, but
    is recorded only once it has been silent since the press (LoopFxGuard.h), so a stutter or
    echoes from before the loop don't get into its beginning.

    Fixes over the RNBO patch (spec §6): the recorded length is a per-sample scalar (no
    block-size-dependent clear); a head re-launches from the top at once (no Pass 3 dropout
    when the recording is exactly twice the loop) and a hard-capped recording gets an end
    fade; the record stop is evaluated only while recording (no Stopping -> Playing revert);
    heads read only up to the recorded length, so nothing scrubs the buffer and a clear is
    ready again as soon as its 20 ms fade ends.

    A TubaRig refinement: only the down-stroke itself starts a recording. A single tap whose
    400 ms window closes after a graceful stop has finished is ignored, not a new recording. */
class LooperBlock final : public EffectNode, public LooperSource
{
public:
    enum Param { button, looperLength };

    static constexpr double bufferSeconds = 96.0;  // 16 bars at 40 BPM in 4/4
    static constexpr double fadeSeconds = 0.020;   // record fade-in, hard-cap fade-out, clear
    static constexpr double armSeconds = 0.100;    // after a start, before loop passes count
    static constexpr double gateRelease = 1.0;     // s, the noise gate's peak envelope release
    static constexpr double gateThreshold = 0.001; // -60 dBFS
    static constexpr int minBars = 2, maxBars = 16;

    BlockInfo info() const override;
    void prepare (double sampleRate, int maxBlockSize) override;
    void process (AudioPorts& audio, ControlPorts& control, int numSamples) noexcept override;
    void reset() noexcept override;
    float tailEstimateSeconds() const override;
    void prepareInput (int port) override;

    /** Lock-free (relaxed atomics), any thread. */
    LooperStatus getLooperStatus() const noexcept override;

private:
    struct Head
    {
        bool active = false;
        std::int64_t idx = 0;
    };

    void startRecord() noexcept;
    void startClear() noexcept;
    void finishRecording (bool fadeEnd) noexcept;
    void fadeRecordingEnd() noexcept;
    void toStopped() noexcept;
    int pendingBars() const noexcept;
    void publish (double loopSamples) noexcept;

    double sr = 48000.0;
    std::vector<float> bufL, bufR;  // 96 s, preallocated; index 0 is never written
    ModLane lane;                   // the same positions
    std::int64_t allocLen = 2;
    std::int64_t fadeSamples = 1, armDelay = 1;

    looper::TapProcessor taps;
    stutter::RampSmooth gateEnv, masterFade;
    LoopFxGuard fxGuard;

    LooperState state = LooperState::stopped;
    int activeBars = 8;
    bool recActive = false, bufferFull = false;
    std::int64_t writeIdx = 0, recLength = 0;  // recLength: L_rec
    Head headA, headB;

    // The loop clock
    bool started = false;
    double prevPhiBar = 0.0, phiLoop = 0.0;
    std::int64_t armRemaining = 0;
    bool accumEnabled = false, triggersEnabled = false;
    int accum = 0;

    bool clearing = false;
    bool prevBypassed = false;

    tempo::BeatTracker beats;
    tempo::TempoMemo tempoMemo;

    std::atomic<int> stState { 0 }, stBars { 8 };
    std::atomic<float> stRec { 0.0f }, stHeadA { 0.0f }, stHeadB { 0.0f };
    std::atomic<bool> stActiveA { false }, stActiveB { false };
    std::atomic<float> stPosition { 0.0f };
    std::atomic<std::uint32_t> stLoopStarts { 0 };
    std::atomic<std::uint32_t> stFinishes { 0 };
    std::uint32_t loopStarts = 0, finishes = 0;  // audio thread
};

} // namespace tubarig
