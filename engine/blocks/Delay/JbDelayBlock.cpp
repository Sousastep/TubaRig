// SPDX-License-Identifier: GPL-2.0-or-later
#include "JbDelayBlock.h"
#include "EchoBlocks.h"

#include "engine/dsp/RnboHelpers.h"

#include <algorithm>
#include <cmath>

namespace tubarig
{

namespace
{
constexpr double pi = 3.14159265358979323846;
constexpr double fbRiseMs = 75.0, fbFallMs = 75.0, fbFrozenFallMs = 6075.0;
constexpr double frozenCap = 0.99, normalCap = 2.0;
constexpr double unlatchFeedback = 0.05;
constexpr double unlatchLevel = 0.0019952623149688794;  // -54 dBFS
constexpr double killMs = 30.0;
constexpr double cutoffGlideMs = 75.0;
constexpr double eps = 1.0e-6;  // samples: a target "changed"

/** The coefficient for a decay to -60 dB in `ms` (RNBO's t60). */
double t60Coeff (double ms, double sr) noexcept { return 1.0 - std::exp (std::log (0.001) / (ms * 0.001 * sr)); }

ParamSpec toggle (const char* id, const char* name, float def, const char* role = "")
{
    return { id, name, 0.0f, 1.0f, def, Taper::toggle, "", SmoothMode::none, 20.0f, role };
}
} // namespace

double JbDelayBlock::feedbackCurve (double percent) noexcept
{
    const double u = std::clamp (percent * 0.01, 0.0, 1.0);
    if (u <= 0.0)
        return 0.0;
    const double raw = -12.0 + 12.0 * u;  // scale 0 1 -12 0
    double db = raw;
    if (raw < -11.0)
    {
        // scale -11 -12 -11 -127 2: quadratic in dB down to -127 at 0 %
        const double norm = (-11.0 - raw);  // 0..1
        db = -11.0 - 116.0 * norm * norm;
    }
    return std::pow (10.0, db / 20.0);
}

double JbDelayBlock::barGain (double boostDb, double periodSeconds, double barSeconds) noexcept
{
    if (barSeconds <= 0.0)
        return 1.0;
    return std::pow (10.0, boostDb * (periodSeconds / barSeconds) / 20.0);
}

double JbDelayBlock::hpQ (double hz) noexcept
{
    return 0.70 + 0.40 * (std::clamp (hz, hpMinHz, hpMaxHz) - hpMinHz) / (hpMaxHz - hpMinHz);
}

BlockInfo JbDelayBlock::info() const
{
    constexpr auto lin = SmoothMode::linear;
    constexpr auto mul = SmoothMode::multiplicative;
    BlockInfo b;
    b.type = "Delay";
    b.variant = "JB";
    b.inputs = { { "in", PortSpec::autoChannels } };
    b.outputs = { { "dry", PortSpec::autoChannels }, { "wet", PortSpec::autoChannels } };
    b.dryWetOutputs = true;
    b.params = {
        { "time_ms", "Time", static_cast<float> (minTimeMs), static_cast<float> (maxTimeMs), 375.0f, Taper::logarithmic, "ms", mul, 20.0f, "time" },
        { "feedback", "Feedback", 0.0f, 100.0f, 50.0f, Taper::linear, "%", lin, 75.0f, "feedback" },
        { "bar_boost_db", "Bar boost", 0.0f, 9.0f, 4.5f, Taper::linear, "dB", lin, 20.0f, "" },
        { "hp_hz", "Filter cutoff", static_cast<float> (hpMinHz), static_cast<float> (hpMaxHz), 92.0f, Taper::logarithmic, "Hz", mul, 75.0f, "hp" },
        toggle ("filter_enable", "Filter", 1.0f),
        { "limit_db", "Feedback limit", -24.0f, 0.0f, -3.0f, Taper::linear, "dB", lin, 20.0f, "" },
        toggle ("freeze", "Freeze", 0.0f, "freeze"),
        toggle ("kill", "Kill", 0.0f),
        toggle ("press", "Press", 0.0f),
        { "long_ms", "Long press", 100.0f, 1000.0f, 250.0f, Taper::linear, "ms", SmoothMode::none, 20.0f, "" },
        { "quick_ms", "Quick fade", 20.0f, 500.0f, 120.0f, Taper::logarithmic, "ms", SmoothMode::none, 20.0f, "" },
        delaySendParam(),
        tempo::syncParam(),
        tempo::subdivParam(),
        smoothUpParam (defaultSmoothMs),
        smoothDownParam (defaultSmoothMs),
    };
    b.tailPolicy = TailPolicy::ringOut;
    b.latencyMeasurable = false;
    return b;
}

void JbDelayBlock::prepare (double sampleRate, int)
{
    sr = sampleRate;
    lookahead = std::max (1, static_cast<int> (std::lround (lookaheadMs * 0.001 * sr)));
    line.allocate (static_cast<int> (std::ceil (maxBufferMs * 0.001 * sr)) + 16);
    for (auto& c : ch)
        c.ring.assign (static_cast<std::size_t> (lookahead), 0.0f);
    wantValue.assign (static_cast<std::size_t> (lookahead + 1), 1.0);
    wantIndex.assign (static_cast<std::size_t> (lookahead + 1), 0);

    hp40Coeffs.set (40.0, sr, 0.5 * 0.99);  // svf~ 40 0.01: q 0.99, Q 1.01
    enableSmooth.prepare (sr, 20.0f);
    sendSmooth.prepare (sr, 20.0f);
    boostSmooth.prepare (sr, 20.0f);
    limitSmooth.prepare (sr, 20.0f);

    dcR = std::exp (-2.0 * pi * 2.3 / sr);
    attack1 = t60Coeff (1.0, sr);
    attack2 = t60Coeff (8.0, sr);
    releaseMul = std::pow (10.0, 3.0 / (0.2 * sr));  // 60 dB in 200 ms

    prevFreeze = getParam (freeze) >= 0.5f;  // loaded on: not armed (only an edge arms it)
    prevKill = getParam (kill) >= 0.5f;
    reset();
}

void JbDelayBlock::reset() noexcept
{
    line.clear();
    for (auto& c : ch)
    {
        c.hp40.reset();
        c.hp.reset();
        c.dcX = c.dcY = 0.0;
        std::fill (c.ring.begin(), c.ring.end(), 0.0f);
    }
    ringPos = 0;
    wantHead = wantSize = 0;
    wantCount = 0;
    envTarget = s1 = s2 = 1.0;  // the patch's limiter started at gain 0 (muting ~200 ms)

    logHz = std::log2 (std::clamp (static_cast<double> (getParam (hpHz)), hpMinHz, hpMaxHz));
    coeffLogHz = -1.0;
    enableSmooth.reset (getParam (filterEnable) >= 0.5f ? 1.0f : 0.0f);
    sendSmooth.reset (dbToGainOrOff (getParam (delaySend)));
    boostSmooth.reset (getParam (barBoostDb));
    limitSmooth.reset (getParam (limitDb));

    fbGain = -1.0;  // set to its target on the first block
    latched.store (false, std::memory_order_relaxed);
    killing = false;
    killPos = 1.0;
    mutedSamples = maxLagMuted = 0.0;
    wetEnv = 0.0;

    snapTime = true;
    fading = queued = false;
    pressHeld = pressLong = hasPending = false;
    pressSamples = 0.0;
}

double JbDelayBlock::effectiveMs (const TempoContext& t) const noexcept
{
    return tempo::syncedMs (getParam (sync) >= 0.5f, static_cast<double> (getParam (timeMs)), static_cast<int> (getParam (subdiv)), t, minTimeMs,
                            maxBufferMs);
}

float JbDelayBlock::tailEstimateSeconds() const
{
    if (getParam (freeze) >= 0.5f || isFreezeLatched())
        return 12.0f;
    const auto t = tempoMemo.context();
    const double period = effectiveMs (t) * 0.001;
    const double bar = t.bpm > 0.0 ? t.beatsPerBar * 60.0 / t.bpm : 2.0;
    const double g = std::min (0.999, feedbackCurve (static_cast<double> (getParam (feedback))) * barGain (static_cast<double> (getParam (barBoostDb)), period, bar));
    const double repeats = g > 1.0e-6 ? 80.0 / (-20.0 * std::log10 (g)) : 1.0;  // to -80 dB
    return static_cast<float> (std::min (12.0, (repeats + 1.0) * period + 0.35));
}

double JbDelayBlock::pushWant (double want) noexcept
{
    const int cap = lookahead + 1;
    const auto slot = [&] (int k) { return static_cast<std::size_t> ((wantHead + k) % cap); };
    while (wantSize > 0 && wantValue[slot (wantSize - 1)] >= want)
        --wantSize;
    wantValue[slot (wantSize)] = want;
    wantIndex[slot (wantSize)] = wantCount;
    ++wantSize;
    while (wantIndex[slot (0)] <= wantCount - cap)
    {
        wantHead = (wantHead + 1) % cap;
        --wantSize;
    }
    ++wantCount;
    return wantValue[slot (0)];
}

void JbDelayBlock::start (double target, bool crossfade) noexcept
{
    if (! crossfade)
    {
        glideTarget = target;
        return;
    }
    if (std::abs (target - glide.value()) < eps && std::abs (glideTarget - glide.value()) < eps)
        return;  // already there
    fading = true;
    fadeTo = target;
    fadePos = 0;
    fadeLen = std::max (1, static_cast<int> (std::lround (static_cast<double> (getParam (quickMs)) * 0.001 * sr)));
}

void JbDelayBlock::apply (double target, bool crossfade) noexcept
{
    applied = target;
    if (fading)
    {
        queued = true;
        queuedTarget = target;
        queuedXfade = crossfade;
        return;
    }
    start (target, crossfade);
}

void JbDelayBlock::process (AudioPorts& audio, ControlPorts& control, int n) noexcept
{
    const auto& in = *audio.inputs[0];
    auto& dryOut = *audio.outputs[0];
    auto& out = *audio.outputs[audio.numOutputs > 1 ? 1 : 0];  // the wet
    const int channels = out.getNumChannels();
    const int inChannels = in.getNumChannels();

    if (audio.numOutputs > 1)
        for (int c = 0; c < dryOut.getNumChannels(); ++c)
            std::copy_n (in.channel (std::min (c, inChannels - 1)), n, dryOut.channel (c));

    // --- Echo time: glide, or (a D-pad tap) crossfade on release
    tempoMemo.store (*control.tempo);
    const double lagTarget = effectiveMs (*control.tempo) * 0.001 * sr - static_cast<double> (lookahead);
    if (snapTime)
    {
        glide.snap (lagTarget);
        glideTarget = applied = lagTarget;
        snapTime = false;
    }
    glide.setTimes (static_cast<double> (getParam (smoothUp)), static_cast<double> (getParam (smoothDown)), sr);
    const bool pressOn = getParam (press) >= 0.5f;
    const bool differs = std::abs (lagTarget - applied) > eps;
    if (pressOn)
    {
        if (! pressHeld)
        {
            pressHeld = true;
            pressLong = hasPending = false;
            pressSamples = 0.0;
        }
        if (pressLong)
        {
            if (differs)
                apply (lagTarget, false);
        }
        else
        {
            hasPending = differs;
            pending = lagTarget;
            pressSamples += n;
            if (pressSamples >= static_cast<double> (getParam (longMs)) * 0.001 * sr)
            {
                pressLong = true;
                if (hasPending)
                    apply (pending, false);
                hasPending = false;
            }
        }
    }
    else
    {
        if (pressHeld)
        {
            if (hasPending && ! pressLong)
                apply (pending, true);
            pressHeld = pressLong = hasPending = false;
        }
        if (std::abs (lagTarget - applied) > eps)
            apply (lagTarget, false);
    }

    // --- Freeze and Kill edges
    const bool freezeOn = getParam (freeze) >= 0.5f, killOn = getParam (kill) >= 0.5f;
    if (killOn && ! prevKill)
    {
        killing = true;
        mutedSamples = maxLagMuted = 0.0;
        latched.store (false, std::memory_order_relaxed);
    }
    else if (! killOn && prevKill)
        killing = false;
    if (freezeOn && ! prevFreeze && ! killing)
        latched.store (true, std::memory_order_relaxed);
    prevFreeze = freezeOn;
    prevKill = killOn;
    bool frozen = latched.load (std::memory_order_relaxed);

    // --- Feedback target
    const auto& t = *control.tempo;
    const double bar = t.bpm > 0.0 ? (t.beatsPerBar > 0.0 ? t.beatsPerBar : 4.0) * 60.0 / t.bpm : 2.0;
    const double base = feedbackCurve (static_cast<double> (getParam (feedback)));
    boostSmooth.setTarget (getParam (barBoostDb));
    sendSmooth.setTarget (dbToGainOrOff (getParam (delaySend)));
    enableSmooth.setTarget (getParam (filterEnable) >= 0.5f ? 1.0f : 0.0f);
    limitSmooth.setTarget (getParam (limitDb));
    const double period = (glide.value() + static_cast<double> (lookahead)) / sr;
    const double boostNow = static_cast<double> (boostSmooth.getCurrent());
    if (fbGain < 0.0)
        fbGain = std::clamp (base * barGain (boostNow, period, bar), 0.0, frozen ? frozenCap : normalCap);
    const double fbUp = 1.0 / (fbRiseMs * 0.001 * sr), fbDown = 1.0 / (fbFallMs * 0.001 * sr);
    const double fbFrozenDown = 1.0 / (fbFrozenFallMs * 0.001 * sr);

    // --- Filter target (held while frozen)
    const double hpTargetLog = std::log2 (std::clamp (static_cast<double> (getParam (hpHz)), hpMinHz, hpMaxHz));
    const double cutoffK = 1.0 - std::exp (-1.0 / (cutoffGlideMs * 0.001 * sr));
    const double killStep = 1.0 / (killMs * 0.001 * sr);
    const double envRelease = std::exp (-1.0 / (1.2 * sr));
    const double lagFloor = 4.0;  // Hermite reads 2 ahead; the shortest lag is ~5 ms anyway

    for (int i = 0; i < n; ++i)
    {
        // Lags
        double lagA = glide.next (glideTarget), lagB = lagA, w = 0.0;
        if (fading)
        {
            lagB = fadeTo;
            w = 0.5 - 0.5 * std::cos (pi * static_cast<double> (fadePos) / static_cast<double> (fadeLen));
            if (++fadePos >= fadeLen)
            {
                fading = false;
                glide.snap (fadeTo);
                glideTarget = fadeTo;
                w = 1.0;
                if (queued)
                {
                    queued = false;
                    start (queuedTarget, queuedXfade);
                }
            }
        }
        lagA = std::max (lagFloor, lagA);
        lagB = std::max (lagFloor, lagB);

        // Filter coefficients
        if (! frozen)
        {
            logHz += (hpTargetLog - logHz) * cutoffK;
            if (std::abs (hpTargetLog - logHz) < 1.0e-7)
                logHz = hpTargetLog;
        }
        if (logHz != coeffLogHz)
        {
            const double hz = std::exp2 (logHz);
            hpCoeffs.set (hz, sr, 0.5 / hpQ (hz));
            coeffLogHz = logHz;
        }
        const double en = rnbo::smoothstep3 (static_cast<double> (enableSmooth.next()));

        // Kill
        if (killing)
        {
            killPos = std::max (0.0, killPos - killStep);
            if (killPos <= 0.0)
            {
                maxLagMuted = std::max (maxLagMuted, std::max (lagA, lagB));
                if (++mutedSamples > maxLagMuted + static_cast<double> (lookahead) + 4.0)
                    killing = false;  // the old tail has left the loop
            }
        }
        else
            killPos = std::min (1.0, killPos + killStep);
        const double kg = std::sin (0.5 * pi * rnbo::smoothstep3 (killPos));

        // Read, filter, kill, DC block, linked peak
        double pre[maxPortChannels];
        double peak = 0.0;
        for (int c = 0; c < channels; ++c)
        {
            auto& s = ch[static_cast<std::size_t> (c)];
            double r = static_cast<double> (line.read (c, i, lagA));
            if (lagB != lagA)
                r += (static_cast<double> (line.read (c, i, lagB)) - r) * w;
            const double a = s.hp40.tick (r, hp40Coeffs).hp;
            const double h = s.hp.tick (a, hpCoeffs).hp;
            const double x = (a + (h - a) * en) * kg;
            const double d = x - s.dcX + dcR * s.dcY;
            s.dcX = x;
            s.dcY = d;
            pre[c] = d;
            peak = std::max (peak, std::abs (d));
        }

        // Lookahead limiter: the target gain is the lowest any sample in the lookahead needs (a
        // sliding minimum, so it holds until the loudest has left), rising at most 60 dB / 200 ms;
        // two attack smoothers (t60 1 ms and 8 ms), the gain is the lower
        const double thr = static_cast<double> (dbToGain (limitSmooth.next()));
        const double want = peak > thr ? thr / peak : 1.0;
        const double windowMin = pushWant (want);
        envTarget = windowMin < envTarget ? windowMin : std::min (windowMin, envTarget * releaseMul);
        s1 += (envTarget - s1) * attack1;
        s2 += (envTarget - s2) * attack2;
        const double g = std::min (s1, s2);

        // Feedback gain
        const double boost = static_cast<double> (boostSmooth.next());
        const double cap = frozen ? frozenCap : normalCap;
        const double fbT = std::clamp (base * barGain (boost, (lagA + static_cast<double> (lookahead)) / sr, bar), 0.0, cap);
        // Frozen, it falls slowly, but never stays above the frozen cap (it comes down to it at the normal rate)
        fbGain += (fbT - fbGain) * (fbT > fbGain ? fbUp : (frozen && fbGain <= frozenCap ? fbFrozenDown : fbDown));
        const double send = static_cast<double> (sendSmooth.next());

        double wetPeak = 0.0;
        for (int c = 0; c < channels; ++c)
        {
            auto& s = ch[static_cast<std::size_t> (c)];
            const float delayed = s.ring[static_cast<std::size_t> (ringPos)];
            s.ring[static_cast<std::size_t> (ringPos)] = static_cast<float> (pre[c]);
            const double y = static_cast<double> (delayed) * g;
            const float x = in.channel (std::min (c, inChannels - 1))[i];
            line.write (c, i, static_cast<float> (static_cast<double> (x) * send + y * fbGain));
            out.channel (c)[i] = static_cast<float> (y);
            wetPeak = std::max (wetPeak, std::abs (y));
        }
        if (++ringPos >= lookahead)
            ringPos = 0;

        // Freeze lets go when the tail is spent
        wetEnv = std::max (wetPeak, wetEnv * envRelease);
        if (frozen && (fbGain < unlatchFeedback || wetEnv < unlatchLevel))
        {
            frozen = false;
            latched.store (false, std::memory_order_relaxed);
        }
    }
    line.advance (n);

    for (auto& s : ch)
    {
        if (std::abs (s.dcY) < 1.0e-20)
            s.dcY = 0.0;
        if (std::abs (s.dcX) < 1.0e-20)
            s.dcX = 0.0;
    }
}

} // namespace tubarig
