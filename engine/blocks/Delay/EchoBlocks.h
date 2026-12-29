// SPDX-License-Identifier: GPL-2.0-or-later
// Delay variants and Granular (PLAN_EFFECTS 7m). Ports from sousa_fx_generator (the human's
// own work): ai_reverb_opus/dly_bbd_echo [5], dly_reverse_echo [5], dly_freqshift_spiral
// [5], dly_grain_cloud [5]; ai_reverb/dly_dub_echo [4].
#pragma once

#include "engine/blocks/StereoFxBlock.h"
#include "engine/core/DelaySource.h"
#include "engine/dsp/DelayFeedback.h"
#include "engine/dsp/LoopLevel.h"
#include "engine/dsp/TimeGlide.h"

#include <array>
#include <cstdint>
#include <vector>

namespace tubarig
{

/** What the 7m echoes share: StereoFxBlock's per-sample path (every param smoothed), ring-out
    tails, and two outlets: port 0 `dry` (the input, untouched) and port 1 `wet` (stereo, the
    sources' 100 % wet repeats). `delay_send` (-60 dB = off .. 0 dB, a linear-gain ramp) scales
    only what enters the delay, so the dry outlet never changes with it and turning it down
    lets the repeats already in the loop ring on. The sources' output gains are the common
    trim_out (the wet outlet's level). Modulated / filtered loops: latency isn't measurable by
    correlation.
    Tempo sync (8e): a variant with `sync` + `subdiv` params (role-tagged, so variant swaps
    keep them) takes its echo time from the subdivision at the engine tempo while synced; the
    time still glides like its knob (repitch).
    Smooth up / Smooth down (`smooth_up_ms`, `smooth_down_ms`, right after `subdiv`): every
    echo-time change (knob, Sync, Subdivision, tempo) goes through `timeGlide`, critically
    damped, settling in Smooth up when the time gets shorter, Smooth down when longer. */
class EchoBlock : public StereoFxBlock
{
protected:
    /** The index of the variant's `sync` param (its `subdiv`, `smooth_up_ms` and
        `smooth_down_ms` follow it), or -1. */
    virtual int syncParamIndex() const { return -1; }
    void beginBlock() noexcept override;
    /** The echo time (ms) the glide heads for: the knob (unsmoothed: timeGlide does it), or
        while synced the subdivision at the tempo; clamped to lo..hi. */
    double echoMs (int timeParam, double lo, double hi) noexcept;
    /** The same from the params and the last tempo seen (for tailEstimateSeconds()). */
    double echoMsNow (int timeParam, double lo, double hi) const noexcept;

    const char* familyName() const override { return "Delay"; }
    TailPolicy tailPolicy() const override { return TailPolicy::ringOut; }
    bool dryWetOutputs() const override { return true; }
    /** The index of the variant's `delay_send` param. */
    virtual int sendParam() const = 0;
    /** The wet (repeats only) for this sample from the sent input. Call next () once for each
        param but delay_send. */
    virtual void wet (double xl, double xr, double& wl, double& wr) noexcept = 0;
    void tick (double xl, double xr, double mod, double& yl, double& yr) noexcept override;

public:
    void reset() noexcept override;

protected:

    /** This sample's loop gain: Feedback on the family curve x Bar boost for an echo `period`
        (seconds) at the tempo's bar (delayfb::loopGain). Calls next() on both params. `passes`:
        how many periods back the variant still plays from its line (for loopLevelNow()). */
    double loopGainNow (int feedbackParam, int boostParam, double periodSeconds, double passes = 1.0) noexcept
    {
        loopGain = delayfb::loopGain (static_cast<double> (next (feedbackParam)), static_cast<double> (next (boostParam)), periodSeconds, barS);
        loopSamples = periodSeconds * passes * sr;
        return loopGain;
    }
    /** DelaySource::getLoopLevel() for the variants that call loopGainNow(): the sent input and
        the echoes going round again, before the loop's own filters. */
    float loopLevelNow() const noexcept { return isIdle() ? 0.0f : loopLevel.get(); }
    /** The same from the params and the last tempo seen (for tailEstimateSeconds()). */
    double loopGainForTail (int feedbackParam, int boostParam, double periodSeconds) const noexcept;

    /** Repeats to -80 dB at loop gain g, each `period` seconds, plus `extra` (12 s cap). */
    static float echoTail (double period, double g, double extra = 0.0);

    /** Synced variants' longest time (1 bar at 60 BPM); their buffers are sized for it. */
    static constexpr double maxSyncedMs = 4000.0;

    bool snapTime = true;  // set by resetCore(): the first sample jumps to the time (no glide)
    TimeGlide timeGlide;   // the echo time (each variant's units); its times set per block

private:
    tempo::TempoMemo tempoMemo;
    double syncedMsNow = -1.0;  // this block's synced time, or -1 (free)
    double barS = 2.0;          // this block's bar, in seconds
    LinearSmoother sendGain;    // delay_send as a gain, ramped linearly (20 ms)
    double loopGain = 0.0, loopSamples = 1.0;  // this sample's
    LoopLevel loopLevel;
};

/** The delay_send param every Delay variant and Granular share (role `delay_send`, so a variant
    swap keeps it): -60 dB (off) .. 0 dB. */
ParamSpec delaySendParam();

/** Delay BBD (dly_bbd_echo [5]; Raffel & Smith DAFx-10, Gabrielli et al. DAFx-25): a
    4096-stage bucket brigade (2048 transfers per pass) clocked at 2048 / time, so long
    echoes are darker (4th-order anti-alias and reconstruction lowpasses track 0.42 x the
    clock) and grittier (the zero-order-hold aliasing kept on purpose). Synced times clamp
    to its 20..600 ms range (the bucket brigade's physical limit). NE570 compander
    around it, op-amp clipping at the input node (Drive) bounds self-oscillation above 100 %
    feedback; the clock wobbles (L/R in antiphase); bucket hiss breathes with the expander. */
class BbdDelay final : public EchoBlock, public DelaySource
{
public:
    enum Param { timeMs, feedback, barBoostDb, driveDb, clockModHz, clockMod, hissDb, lowcutHz, delaySend, sync, subdiv, smoothUp, smoothDown };

    float getLoopLevel() const noexcept override { return loopLevelNow(); }

protected:
    const char* variantName() const override { return "BBD"; }
    int syncParamIndex() const override { return sync; }
    std::vector<ParamSpec> paramSpecs() const override;
    int sendParam() const override { return delaySend; }
    float tailEstimateSeconds() const override;
    void resetCore() noexcept override;
    void wet (double xl, double xr, double& wl, double& wr) noexcept override;

private:
    struct Chan
    {
        std::array<float, 2048> bbd {};
        std::array<double, 4> ic1 {}, ic2 {};
        int head = 0;
        double clkPh = 0.0, held = 0.0, prevAa = 0.0, avgC = 0.0, avgE = 0.0, fb = 0.0, hpX = 0.0, hpY = 0.0;
    };
    std::array<Chan, 2> chans {};
    double timeS = 0.3, lfoPh = 0.0;
    std::uint32_t noise = 22222u;
};

/** Delay Reverse (dly_reverse_echo [5]; Kim & Smith DAFx-14/15, short-time time-reversal): a
    forward echo loop of one slice feeds two Hann read heads at 50 % overlap that sweep
    backwards through the last slice, so every repeat plays reversed. Swell ramps each slice
    up into its end; Spread offsets the right side's slice boundaries. Tone and low cut in
    the loop (low cut on the input too). */
class ReverseDelay final : public EchoBlock, public DelaySource
{
public:
    enum Param { sliceMs, feedback, barBoostDb, swell, spread, toneHz, lowcutHz, delaySend, sync, subdiv, smoothUp, smoothDown };

    float getLoopLevel() const noexcept override { return loopLevelNow(); }

protected:
    const char* variantName() const override { return "Reverse"; }
    int syncParamIndex() const override { return sync; }
    std::vector<ParamSpec> paramSpecs() const override;
    int sendParam() const override { return delaySend; }
    float tailEstimateSeconds() const override;
    void prepareCore() override;
    void resetCore() noexcept override;
    void wet (double xl, double xr, double& wl, double& wr) noexcept override;

private:
    std::vector<float> bufL, bufR;
    int mask = 0, wIdx = 0;
    double sliceS = 1.0, ph = 0.0, lpL = 0.0, lpR = 0.0, hxL = 0.0, hyL = 0.0, hxR = 0.0, hyR = 0.0;
    double ixL = 0.0, iyL = 0.0, ixR = 0.0, iyR = 0.0;
    delayfb::LoopLimiter limiter;
};

/** Delay Freq-shift spiral (dly_freqshift_spiral [5]; Wardle DAFx-98, Esqueda et al. DAFx-15):
    an echo with a single-sideband shifter on the way back into the loop, so each repeat
    moves by Shift Hz: harmonic notes spiral into inharmonic ones, rising or falling forever.
    Ping-pong cross-feeds the sides; tone and low cut in the loop. */
class SpiralDelay final : public EchoBlock, public DelaySource
{
public:
    enum Param { timeMs, feedback, barBoostDb, shiftHz, pingpong, toneHz, lowcutHz, delaySend, sync, subdiv, smoothUp, smoothDown };

    float getLoopLevel() const noexcept override { return loopLevelNow(); }

protected:
    const char* variantName() const override { return "Freq-shift spiral"; }
    int syncParamIndex() const override { return sync; }
    std::vector<ParamSpec> paramSpecs() const override;
    int sendParam() const override { return delaySend; }
    float tailEstimateSeconds() const override;
    void prepareCore() override;
    void resetCore() noexcept override;
    void wet (double xl, double xr, double& wl, double& wr) noexcept override;

private:
    struct Hilbert
    {
        std::array<double, 4> reX {}, reY {}, imX {}, imY {};
        double shift (double x, double cosW, double sinW) noexcept;
    };
    std::vector<float> bufL, bufR;
    std::array<Hilbert, 2> hilbert {};
    int mask = 0, wIdx = 0;
    double timeS = 1.0, oscPh = 0.0, lpL = 0.0, lpR = 0.0, hxL = 0.0, hyL = 0.0, hxR = 0.0, hyR = 0.0;
    delayfb::LoopLimiter limiter;
};

/** Delay Dub (dly_dub_echo [4]; de Boer DAFx-01): repeats that darken (tone lowpass) and
    thin (low cut) on every pass, smeared by a diffusion allpass on the way back in, with
    ping-pong cross-feed (above 50 % a mono input alternates sides). The time glides like
    tape: TimeGlide, then the head never runs backwards or above double speed. Free time in ms, or synced to
    the tempo (the source's bar subdivisions). A peak limiter (-3 dBFS) on what recirculates lets
    100 % + Bar boost swell into it; the wet is a fixed level (the source normalised it by the
    loop gain, which breaks at unity). */
class DubDelay final : public EchoBlock, public DelaySource
{
public:
    enum Param { timeMs, feedback, barBoostDb, toneHz, lowcutHz, smear, pingpong, delaySend, sync, subdiv, smoothUp, smoothDown };

    float getLoopLevel() const noexcept override { return loopLevelNow(); }

protected:
    const char* variantName() const override { return "Dub"; }
    int syncParamIndex() const override { return sync; }
    std::vector<ParamSpec> paramSpecs() const override;
    int sendParam() const override { return delaySend; }
    float tailEstimateSeconds() const override;
    void prepareCore() override;
    void resetCore() noexcept override;
    void wet (double xl, double xr, double& wl, double& wr) noexcept override;

private:
    std::vector<float> dlyL, dlyR, apL, apR;
    int mask = 0, apMask = 0, wIdx = 0, apIdx = 0;
    double dSlew = 1.0, lpL = 0.0, lpR = 0.0, hxL = 0.0, hyL = 0.0, hxR = 0.0, hyR = 0.0;
    bool started = false;
    delayfb::LoopLimiter limiter;
};

/** Granular Grain cloud (dly_grain_cloud [5]; López DAFx-98, Sanganeria NIME-13): an
    asynchronous cloud of up to 16 Hann grains from the last Time ms (random offset, pan,
    detune; Reverse = the chance a grain plays backwards; Pitch transposes), fed back into
    its buffer. Output scaled by 1 / sqrt (overlap); the feedback by the window sum, so the
    loop gain never exceeds Feedback. Deterministic random (renders repeat). */
class GrainCloud final : public EchoBlock
{
public:
    enum Param { timeMs, grainMs, densityHz, pitchSt, detuneCents, reversePct, feedback, lowcutHz, delaySend };

protected:
    const char* familyName() const override { return "Granular"; }
    const char* variantName() const override { return "Grain cloud"; }
    std::vector<ParamSpec> paramSpecs() const override;
    int sendParam() const override { return delaySend; }
    float tailEstimateSeconds() const override;
    void prepareCore() override;
    void resetCore() noexcept override;
    void wet (double xl, double xr, double& wl, double& wr) noexcept override;

private:
    struct Voice
    {
        bool on = false;
        double pos = 0.0, inc = 1.0, age = 0.0, len = 1.0, panL = 0.0, panR = 0.0;
    };
    double nextRand() noexcept;
    std::vector<float> buf;
    std::array<Voice, 16> voices {};
    int mask = 0, wIdx = 0;
    double sched = 1.0, rng = 4242.0, fbL = 0.0, fbR = 0.0, hxA = 0.0, hyA = 0.0, hxB = 0.0, hyB = 0.0;
};

} // namespace tubarig
