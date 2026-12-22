// SPDX-License-Identifier: GPL-2.0-or-later
// Limiter family, Noise Gate and Transient Shaper (PLAN_EFFECTS 7e).
#pragma once

#include "engine/blocks/Dynamics/CompressorBlocks.h"
#include "engine/core/Gate.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <vector>

namespace tubarig
{

namespace dynamics
{
/** Running maximum over the last `window` values (monotonic queue, O(1) amortised, no
    allocation after prepare()). */
class SlidingMax
{
public:
    void prepare (int maxWindow)
    {
        value.assign (static_cast<std::size_t> (maxWindow + 1), 0.0);
        stamp.assign (value.size(), 0);
    }
    void reset (int newWindow) noexcept
    {
        window = std::max (1, std::min (newWindow, static_cast<int> (value.size()) - 1));
        head = count = 0;
        now = 0;
    }
    double push (double x) noexcept
    {
        const int cap = static_cast<int> (value.size());
        while (count > 0 && value[idx (head + count - 1, cap)] <= x)
            --count;
        value[idx (head + count, cap)] = x;
        stamp[idx (head + count, cap)] = now;
        ++count;
        while (stamp[idx (head, cap)] <= now - window)
        {
            head = (head + 1) % cap;
            --count;
        }
        ++now;
        return value[idx (head, cap)];
    }

private:
    static std::size_t idx (int i, int cap) noexcept { return static_cast<std::size_t> (i % cap); }
    std::vector<double> value;
    std::vector<std::int64_t> stamp;
    int window = 1, head = 0, count = 0;
    std::int64_t now = 0;
};

/** Moving average over the last `length` values. */
class MovingAverage
{
public:
    void prepare (int maxLength) { line.assign (static_cast<std::size_t> (std::max (1, maxLength)), 0.0); }
    void reset (int newLength, double fill) noexcept
    {
        length = std::max (1, std::min (newLength, static_cast<int> (line.size())));
        std::fill (line.begin(), line.begin() + static_cast<std::ptrdiff_t> (length), fill);
        sum = fill * length;
        head = 0;
    }
    double push (double x) noexcept
    {
        auto& slot = line[static_cast<std::size_t> (head)];
        sum += x - slot;
        slot = x;
        head = (head + 1) % length;
        return sum / length;
    }

private:
    std::vector<double> line;
    double sum = 0.0;
    int length = 1, head = 0;
};
} // namespace dynamics

/** Limiter Clean: a transparent lookahead limiter modelled on the controls of Ableton Live
    12's Limiter (manual 29.24), written for TubaRig.
    - Gain (input) and Ceiling; Maximize: Threshold replaces Ceiling (the input is raised by
      -Threshold and limited at 0 dBFS) and Gain becomes the output gain.
    - Lookahead 1.5 / 3 / 6 ms: the gain ramps down over the lookahead (running max of the
      needed reduction, release, then a moving average as long as the lookahead, so the
      ceiling holds exactly). Latency = lookahead + 5 samples (the true-peak detector's).
    - Release 1 ms..3 s, or Auto (a 30 ms path and a slow one that charges over ~300 ms of
      sustained limiting and releases over 1.5 s; the larger wins).
    - Link 0..100 % between the two channels (default 100 %, PLAN_EFFECTS §4's stereo-linked
      rule), in L/R or M/S. In M/S the mid and the side are each held to the ceiling, so very
      wide material can reach the safety clip.
    - Ceiling mode: Standard (sample peaks), Soft Clip (limits 3 dB above the ceiling, then a
      tanh soft clip with antiderivative anti-aliasing, unity below -6 dB, asymptote at the
      ceiling), True Peak (detects 4x interpolated peaks, ITU-R BS.1770 style).
    - A final clip at the ceiling catches what the gain can't (a lookahead change). */
class CleanLimiter final : public DynamicsBlock
{
public:
    enum Param { gainDb, ceilingDb, maximize, thresholdDb, releaseMs, autoRelease, lookahead, link, routing, ceilingMode };
    enum CeilingMode { standard, softClip, truePeak };

    BlockInfo info() const override;
    void prepare (double sampleRate, int maxBlockSize) override;
    void process (AudioPorts& audio, ControlPorts& control, int numSamples) noexcept override;
    void reset() noexcept override;
    int latencySamples() const override { return detectorDelay + lookaheadSamples (static_cast<int> (getParam (lookahead))) - 1; }
    int latencySamplesWith (const float* values) const override { return detectorDelay + lookaheadSamples (static_cast<int> (values[lookahead])) - 1; }
    int maxLatencySamples() const override { return detectorDelay + lookaheadSamples (2) - 1; }

    static constexpr int detectorDelay = 6;  // the interpolator's centre (12 taps)

private:
    int lookaheadSamples (int choice) const noexcept;
    void restartWindows (int length) noexcept;

    static constexpr int taps = 12;
    double sr = 48000.0;
    std::array<std::array<double, taps>, 3> phase {};  // 1/4, 2/4, 3/4 interpolators
    std::array<std::vector<float>, 2> ring, keyRing;
    std::array<dynamics::SlidingMax, 2> held;
    std::array<dynamics::MovingAverage, 2> smoothGain;
    std::array<double, 2> env {}, envSlow {}, gain { 1.0, 1.0 }, clipPrev {};
    int ringPos = 0, window = 1, tap = 0, oldTap = 0, fade = 0, fadeLength = 1;
    LinearSmoother preSmooth, ceilingSmooth, postSmooth;
};

/** Limiter Brickwall: JClones Classic Master Limiter (MIT, github.com/JClones/JSFXClones), a
    clone of a 2000s freeware mastering limiter: four passes (a release-held reduction with a
    100 Hz attack filter, a cubic soft knee, a 3 ms lookahead pass with program-dependent
    release, and a final clip at the threshold), then makeup to the ceiling. Stereo-linked
    (PLAN_EFFECTS §4): every pass detects max(|L|, |R|) and both channels get its gain (the
    source runs two independent limiters). The source's Threshold is the Gain here (-dB, the
    same law: limiting at T then makeup 1/T equals +T dB into a limit at 0 dB); its fixed
    -0.2 dB ceiling became a parameter. Runs at the base rate as the source does: the
    reduction is a control signal and the final clip only catches residual overshoot, which
    oversampling's downsampler would let back over the ceiling. */
class BrickwallLimiter final : public DynamicsBlock
{
public:
    enum Param { gainDb, ceilingDb };

    BlockInfo info() const override;
    void prepare (double sampleRate, int maxBlockSize) override;
    void process (AudioPorts& audio, ControlPorts& control, int numSamples) noexcept override;
    void reset() noexcept override;
    int latencySamples() const override { return delaySize; }

private:
    double sr = 48000.0, kA = 0, kB = 0, kC = 0, kD = 0, kX = 0, kE = 0, fa0 = 0, fa1 = 0, fb1 = 0;
    double iA = 0, iB = 0, iX = 0, iC = 0, iD = 0, iE = 0, fx1 = 0, fy1 = 0;
    std::array<std::vector<float>, 2> line;
    int delaySize = 1, head = 0;
    LinearSmoother gainSmooth, ceilingSmooth;
};

/** Limiter Modern: JClones FabModern Limiter (MIT), a clone of a modern transparent limiter:
    a 0.18 ms lookahead, the needed gain held over the lookahead and averaged over it (exact
    ceiling), with a two-stage slow gain (S-shaped 25/200 ms and exponential 150 ms/1.5 s)
    under it. The source's fast gain is per channel and its slow gain linked; here both are
    linked (PLAN_EFFECTS §4). Input Gain and Threshold (= the ceiling: the source adds no
    makeup) as in the source. */
class ModernLimiter final : public DynamicsBlock
{
public:
    enum Param { gainDb, ceilingDb };

    BlockInfo info() const override;
    void prepare (double sampleRate, int maxBlockSize) override;
    void process (AudioPorts& audio, ControlPorts& control, int numSamples) noexcept override;
    void reset() noexcept override;
    int latencySamples() const override { return lookaheadLength - 1; }

private:
    struct Filter1
    {
        double a0 = 1, a1 = 0, b1 = 0, x1 = 0, y1 = 0;
        void step99 (double seconds, double sampleRate) noexcept;
        double tick (double x) noexcept
        {
            const double y = a0 * x + a1 * x1 + b1 * y1;
            x1 = x;
            y1 = y;
            return y;
        }
        double pass (double x) noexcept { return x1 = y1 = x; }
        void reset (double v) noexcept { x1 = y1 = v; }
    };
    double slowGain (double gr) noexcept;

    Filter1 attack1, attack2, release1, release2, slowAttack, slowRelease;
    std::array<std::vector<float>, 2> line;  // delay_x
    std::vector<double> minLine;              // delay_min
    dynamics::MovingAverage average;
    int lookaheadLength = 9, head = 0, minHead = 0;
    LinearSmoother gainSmooth, ceilingSmooth;
};

/** Limiter Clipper: Airwindows ADClip9 (MIT, Chris Johnson), ported from the original C++:
    ClipOnly3's slew-aware clipper (a clipped sample is replaced by a blend toward the
    ceiling with a little noise, softened over one 44.1 kHz sample's worth of samples, then
    clipped at a ceiling lowered by the recent slew). Modes Boost / Match (boost in, the same
    cut out) / Clip Only (hear what's removed). The source's "one 44.1 kHz sample" delay line
    copies its newest sample through every slot, so the clipper delays by one sample at any
    rate (kept as is; Clip Only's previous-dry subtraction relies on it). Run 2x oversampled like the 2b Tape port
    (`spacing` follows the oversampled rate); the downsampler can ring up to ~0.3 dB over the
    ceiling on hard clipping, so a Clean or Brickwall limiter after it is the true ceiling. A clipper shapes each channel's waveform, so it
    isn't stereo-linked (identical on a mono tuba). */
class ClipperLimiter final : public OversampledCompressor
{
public:
    enum Param { gainDb, matchDb, noise, ceilingDb, mode };

    BlockInfo info() const override;

private:
    struct Channel
    {
        double lastSample = 0.0, lastDry = 0.0;
        bool wasPos = false, wasNeg = false;
        std::array<double, 17> intermediate {};
        std::array<double, 33> slew {};
        std::uint32_t fpd = 1;
    };

    void prepareCore() override;
    void resetCore() noexcept override;
    void updateCore (int numSamples) noexcept override;
    void controlTick() noexcept override;
    double tickCore (double& left, double& right) noexcept override;
    int mixParam() const noexcept override { return -1; }
        double clip (Channel& c, double x) const noexcept;

    std::array<Channel, 2> ch;
    int spacing = 2, clipMode = 0;
    double inputGain = 1.0, match = 1.0, noiseLevel = 0.91, ceiling = 0.9375;
    LinearSmoother gainSmooth, matchSmooth, noiseSmooth, ceilingSmooth;
};

/** Noise Gate: written for TubaRig. Detection is a linked peak (max(|L|, |R|)) held for
    25 ms, so the quiet half-cycles of the lowest notes don't chatter it. Opens above the
    threshold, closes below threshold - hysteresis once the hold has run out; attack is the
    time to open, release the time to close, each a straight line in dB between 0 and the
    range (how far it closes; -80 dB = shut). The `gating` mod
    outlet is how closed it is (0 open .. 1 closed), and so is its GR meter. A wired
    sidechain inlet is what it listens to. */
class NoiseGate final : public DynamicsBlock, public GateSource
{
public:
    enum Param { thresholdDb, hysteresisDb, attackMs, holdMs, releaseMs, rangeDb };

    BlockInfo info() const override;
    /** A full meter is fully closed: the meter shows how closed the gate is, like `gating`. */
    float gainReductionMeterRangeDb() const noexcept override { return std::max (0.01f, -getParam (rangeDb)); }
    void prepare (double sampleRate, int maxBlockSize) override;
    void process (AudioPorts& audio, ControlPorts& control, int numSamples) noexcept override;
    void reset() noexcept override;
    float getGateClosed() const noexcept override;

private:
    std::atomic<float> shownClosed { 1.0f };  // `closed` after the last block, for getGateClosed()
    double sr = 48000.0, detector = 0.0, closed = 1.0, detectDecay = 0.0;
    int detectHold = 0, detectLeft = 0, holdLeft = 0;
    bool open = false;
    LinearSmoother rangeSmooth;
    LinearSmoother silence;  // 1 with Range at its minimum: the closed gate reaches 0, not -80 dB
};

/** Transient Shaper LDR: the level-independent relative-level microdynamics processor,
    ported from sousa_fx_generator comp_ldr_microdynamics_shaper (the human's own;
    Nercessian, McClellan & Lukin, DAFx-2022, §3, Eqs. 7-12): gain = (short-term energy /
    long-term energy)^((m - 1) / 2), so it has no threshold. Amount m below 1 flattens the
    attacks and pulls up the sustain, 1 is bypass, above 1 adds punch. Automatic makeup
    (2.2 dB x (1 - m)) plus trim, then a soft ceiling (unity below -3 dBFS, never over
    0 dBFS); 2x oversampled for that ceiling (rule 4). Stereo-linked (the source's link fixed
    at 100 %, PLAN_EFFECTS §4). The `gr` outlet carries the cuts only. */
class LdrTransientShaper final : public OversampledCompressor
{
public:
    enum Param { amount, attackMs, releaseMs, macroScale, maxBoostDb, trimDb, mix };

    BlockInfo info() const override;

private:
    void prepareCore() override;
    void resetCore() noexcept override;
    void updateCore (int numSamples) noexcept override;
    void controlTick() noexcept override;
    double tickCore (double& left, double& right) noexcept override;
    int mixParam() const noexcept override { return mix; }

    double shortL = 1e-4, shortR = 1e-4, longL = 1e-4, longR = 1e-4;
    double alphaUp = 0, alphaDown = 0, alphaLong = 0, maxBoost = 24.0, m = 0.35, makeup = 1.0;
    LinearSmoother amountSmooth, trimSmooth;
};

} // namespace tubarig
