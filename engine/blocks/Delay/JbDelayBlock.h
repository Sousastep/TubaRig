// SPDX-License-Identifier: GPL-2.0-or-later
// Delay, variant JB: a port of the human's SousaFX gp.filterdelaywrap.rnbopat (Max/RNBO, the
// human's own work), after JB_delay_port/TUBARIG_PORT_PLAN.md and the human's answers to its
// review (2026-12-16): no spread and no mod inlet, D-pad tap vs long press decided in the block
// (`press`), Freeze latches on its rising edge, Kill empties the loop. Hand-written; no RNBO
// code.
#pragma once

#include "engine/core/DelaySource.h"
#include "engine/core/EffectNode.h"
#include "engine/dsp/DelayLine.h"
#include "engine/dsp/LoopLevel.h"
#include "engine/dsp/Svf.h"
#include "engine/dsp/TempoSync.h"
#include "engine/dsp/TimeGlide.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <vector>

namespace tubarig
{

/** Delay JB: a dub filter delay. Two outlets: port 0 `dry` (the input, untouched), port 1 `wet`
    (only the repeats; follows the input's width).

    The loop, per sample: the line is read at the echo time minus the limiter's 5 ms lookahead,
    through a fixed 40 Hz high-pass and a sweepable high-pass (`hp_hz`, 60..2100 Hz, its Q rising
    from 0.70 to 1.10 with the cutoff; `filter_enable` crossfades it in and out over 20 ms), Kill,
    then a stereo-linked lookahead peak limiter (`limit_db`). Its output is the wet, and comes back
    into the line x the feedback gain, so the k-th repeat lands exactly at k x the echo time.

    Feedback: the patch's curve, -12..0 dB with a quadratic fall to silence at 0 %, times the bar
    boost 10^(boost x period / bar / 20): at 100 % the loop swells `bar_boost_db` dB per bar at
    any echo length. It glides 75 ms each way (6075 ms down after Freeze).

    Echo-time changes (§3.4 of the plan): with `press` off they glide (TimeGlide, Smooth up /
    Smooth down). A change arriving while `press` is on (the D-pad's held gate) waits: released
    before `long_ms` it crossfades over `quick_ms` (no pitch bend); still held at `long_ms` it
    starts gliding then. A change during a crossfade waits for it to end (the newest wins).

    Freeze (the human's change to the patch, 2026-12-28): while on, the loop runs at unity gain
    whatever Feedback says, so the echoes ring on at the level they had, forever; only where
    Feedback x bar boost is above unity does it swell (into the limiter). After one more pass the
    filters and the DC block leave the loop and the read becomes a 32-tap sinc, so no pass loses
    anything. New input still comes in through the send. Turned off, Feedback takes over again,
    falling over 6075 ms until it arrives or the wet is under -54 dBFS (1.2 s follower). Kill
    clears it (only a new rising edge freezes again). Kill: its rising edge fades the loop out in 30 ms; it fades back in
    when the param goes off, or once a whole loop period has passed muted (the old tail is gone). */
class JbDelayBlock final : public EffectNode, public DelaySource
{
public:
    enum Param
    {
        timeMs,
        feedback,
        barBoostDb,
        hpHz,
        filterEnable,
        limitDb,
        freeze,
        kill,
        press,
        longMs,
        quickMs,
        delaySend,
        sync,
        subdiv,
        smoothUp,
        smoothDown
    };

    static constexpr double minTimeMs = 10.0, maxTimeMs = 2000.0;
    static constexpr double maxBufferMs = 4000.0;  // synced times (1 bar at 60 BPM)
    static constexpr double lookaheadMs = 5.0;
    static constexpr double hpMinHz = 60.0, hpMaxHz = 2100.0;

    /** The patch's feedback curve (0..100 %) as a gain, before the bar boost: 0 at 0 %. */
    static double feedbackCurve (double percent) noexcept;
    /** The bar boost for an echo period and a bar length (seconds). */
    static double barGain (double boostDb, double periodSeconds, double barSeconds) noexcept;
    /** The loop high-pass's Q at a cutoff. */
    static double hpQ (double hz) noexcept;

    BlockInfo info() const override;
    void prepare (double sampleRate, int maxBlockSize) override;
    void process (AudioPorts& audio, ControlPorts& control, int numSamples) noexcept override;
    void reset() noexcept override;
    float tailEstimateSeconds() const override;
    float getLoopLevel() const noexcept override { return isIdle() ? 0.0f : loopLevel.get(); }

    // For tests
    bool isFreezeLatched() const noexcept { return latched.load (std::memory_order_relaxed); }
    bool isKilled() const noexcept { return killing; }
    bool isCrossfading() const noexcept { return fading; }
    /** The echo time the read is heading to (the line lag + the lookahead), in samples. */
    double targetSamples() const noexcept { return applied + static_cast<double> (lookahead); }
    double currentLoopGain() const noexcept { return loopGain; }

private:
    struct Channel
    {
        SvfState hp40, hp;
        double dcX = 0.0, dcY = 0.0;
        std::vector<float> ring;  // the limiter's lookahead
    };

    double sr = 48000.0;
    int lookahead = 240;
    DelayLine line;
    std::array<Channel, maxPortChannels> ch {};
    SvfCoeffs hp40Coeffs, hpCoeffs;

    // Echo time (line lag, samples)
    TimeGlide glide;
    double glideTarget = 0.0, applied = 0.0;
    bool snapTime = true;
    bool fading = false;
    double fadeTo = 0.0;
    int fadePos = 0, fadeLen = 1;
    bool queued = false, queuedXfade = false;
    double queuedTarget = 0.0;
    // Press
    bool pressHeld = false, pressLong = false, hasPending = false;
    double pressSamples = 0.0, pending = 0.0;

    // Filter
    double logHz = 0.0, coeffLogHz = -1.0;
    LinearSmoother enableSmooth, sendSmooth, boostSmooth, limitSmooth;

    // Feedback, Freeze, Kill
    double fbGain = 0.0;    // what Feedback asks for, smoothed
    double loopGain = 0.0;  // what the loop gets: at least unity while frozen
    bool releasing = false;
    double freezePos = 0.0, cleanPos = 0.0, frozenSamples = 0.0;
    std::atomic<bool> latched { false };
    bool prevFreeze = false, prevKill = false, killing = false;
    double killPos = 1.0, mutedSamples = 0.0, maxLagMuted = 0.0;
    double wetEnv = 0.0;
    LoopLevel loopLevel;  // what is in the line (DelayState)

    // The frozen loop's read
    static constexpr int numSincTaps = 32;
    static constexpr double sincMinLag = 32.0;
    std::array<double, numSincTaps> sincTaps {};
    double sincLag = -1.0;
    int sincWhole = 0;

    // Limiter
    int ringPos = 0, wantHead = 0, wantSize = 0;
    std::int64_t wantCount = 0;
    std::vector<double> wantValue;  // the sliding minimum of the gain each sample needs (a monotonic queue)
    std::vector<std::int64_t> wantIndex;
    double envTarget = 1.0, s1 = 1.0, s2 = 1.0;
    double dcR = 0.9997, attack1 = 1.0, attack2 = 1.0, releaseMul = 1.0;

    tempo::TempoMemo tempoMemo;

    double effectiveMs (const TempoContext& t) const noexcept;
    void apply (double target, bool crossfade) noexcept;
    void start (double target, bool crossfade) noexcept;
    double pushWant (double want) noexcept;
    void thaw() noexcept;
    void setSinc (double lag) noexcept;
};

} // namespace tubarig
