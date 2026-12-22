// SPDX-License-Identifier: GPL-2.0-or-later
#include "LimiterBlocks.h"

#include <algorithm>
#include <cmath>

namespace tubarig
{

using namespace dynamics;

namespace
{
constexpr double pi = 3.14159265358979323846;
constexpr auto lin = SmoothMode::linear;
constexpr auto mul = SmoothMode::multiplicative;

double logCosh (double u) noexcept { return u + std::log1p (std::exp (-2.0 * u)) - 0.69314718055994531; }
} // namespace

//==============================================================================
BlockInfo CleanLimiter::info() const
{
    BlockInfo b;
    b.type = "Limiter";
    b.variant = "Clean";
    b.inputs = { mainInlet(), sidechainInlet() };
    b.outputs = { { "out", PortSpec::autoChannels }, grOutlet() };
    b.params = {
        { "gain_db", "Gain", -24.0f, 36.0f, 0.0f, Taper::linear, "dB", lin, 20.0f, "gain" },
        { "ceiling_db", "Ceiling", -24.0f, 0.0f, -0.3f, Taper::linear, "dB", lin, 20.0f, "ceiling" },
        { "maximize", "Maximize", 0.0f, 1.0f, 0.0f, Taper::toggle, "", lin, 20.0f, "maximize" },
        { "threshold_db", "Threshold (Maximize)", -36.0f, 0.0f, -6.0f, Taper::linear, "dB", lin, 20.0f, "limit_threshold" },
        { "release_ms", "Release", 1.0f, 3000.0f, 100.0f, Taper::logarithmic, "ms", mul, 20.0f, "release" },
        { "auto_release", "Auto release", 0.0f, 1.0f, 1.0f, Taper::toggle, "", lin, 20.0f, "auto_release" },
        { "lookahead", "Lookahead", 0.0f, 2.0f, 1.0f, Taper::integer, "", lin, 20.0f, "limit_lookahead" },
        { "link", "Link", 0.0f, 100.0f, 100.0f, Taper::linear, "%", lin, 20.0f, "link" },
        { "routing", "Routing", 0.0f, 1.0f, 0.0f, Taper::integer, "", lin, 20.0f, "routing" },
        { "ceiling_mode", "Ceiling mode", 0.0f, 2.0f, 0.0f, Taper::integer, "", lin, 20.0f, "ceiling_mode" },
    };
    b.params[lookahead].choices = "1.5 ms|3 ms|6 ms";
    b.params[routing].choices = "L/R|M/S";
    b.params[ceilingMode].choices = "Standard|Soft Clip|True Peak";
    b.tailPolicy = TailPolicy::crossfade;
    return b;
}

int CleanLimiter::lookaheadSamples (int choice) const noexcept
{
    const double ms = choice >= 2 ? 6.0 : (choice == 1 ? 3.0 : 1.5);
    return std::max (2, static_cast<int> (std::lround (ms * 0.001 * sr)));
}

void CleanLimiter::prepare (double sampleRate, int maxBlockSize)
{
    sr = sampleRate;
    allocateGainReduction (maxBlockSize);
    prepareGainReductionFollower (sr);
    const int maxWindow = lookaheadSamples (2);
    for (auto* r : { &ring[0], &ring[1], &keyRing[0], &keyRing[1] })
        r->assign (static_cast<std::size_t> (maxLatencySamples() + taps + 1), 0.0f);
    for (int j = 0; j < 2; ++j)
    {
        held[static_cast<std::size_t> (j)].prepare (maxWindow);
        smoothGain[static_cast<std::size_t> (j)].prepare (maxWindow);
    }

    // 4x interpolators for the true-peak detector: Hann-windowed sinc over 12 taps, centred
    // on the sample detectorDelay back; each phase normalised to unity gain at DC
    for (int p = 0; p < 3; ++p)
    {
        const double frac = 0.25 * (p + 1);
        double sum = 0.0;
        for (int k = 0; k < taps; ++k)
        {
            const double d = detectorDelay - k - frac;  // distance from the interpolated point
            const double sinc = std::sin (pi * d) / (pi * d);
            const double w = 0.5 + 0.5 * std::cos (pi * d / 6.5);
            phase[static_cast<std::size_t> (p)][static_cast<std::size_t> (k)] = sinc * w;
            sum += sinc * w;
        }
        for (auto& c : phase[static_cast<std::size_t> (p)])
            c /= sum;
    }

    fadeLength = std::max (1, static_cast<int> (0.02 * sr));
    for (auto* s : { &preSmooth, &ceilingSmooth, &postSmooth })
        s->prepare (sr, 20.0f);
    reset();
}

void CleanLimiter::restartWindows (int length) noexcept
{
    window = length;
    for (std::size_t j = 0; j < 2; ++j)
    {
        held[j].reset (length);
        smoothGain[j].reset (length, gain[j]);
    }
}

void CleanLimiter::reset() noexcept
{
    for (auto* r : { &ring[0], &ring[1], &keyRing[0], &keyRing[1] })
        std::fill (r->begin(), r->end(), 0.0f);
    ringPos = 0;
    tap = oldTap = latencySamples();
    fade = 0;
    env = envSlow = clipPrev = {};
    gain = { 1.0, 1.0 };
    grFollow = 0.0;
    restartWindows (lookaheadSamples (static_cast<int> (getParam (lookahead))));
    const bool maxi = getParam (maximize) >= 0.5f;
    preSmooth.reset (maxi ? -getParam (thresholdDb) : getParam (gainDb));
    ceilingSmooth.reset (maxi ? 0.0f : getParam (ceilingDb));
    postSmooth.reset (maxi ? getParam (gainDb) : 0.0f);
}

void CleanLimiter::process (AudioPorts& audio, ControlPorts&, int n) noexcept
{
    const auto& in = *audio.inputs[0];
    auto& out = *audio.outputs[0];
    const int numCh = std::min (2, out.getNumChannels());
    const int inCh = in.getNumChannels();
    const bool keyed = isKeyed (audio);
    const auto& key = keyInput (audio);
    const int keyCh = key.getNumChannels();
    const int detCh = keyed ? std::max (numCh, keyCh) : numCh;

    // Maximize: Threshold raises the input and the limit sits at 0 dBFS; Gain moves to the output
    const bool maxi = getParam (maximize) >= 0.5f;
    preSmooth.setTarget (maxi ? -getParam (thresholdDb) : getParam (gainDb));
    ceilingSmooth.setTarget (maxi ? 0.0f : getParam (ceilingDb));
    postSmooth.setTarget (maxi ? getParam (gainDb) : 0.0f);
    const int mode = std::clamp (static_cast<int> (getParam (ceilingMode)), 0, 2);
    const bool midSide = getParam (routing) >= 0.5f && numCh > 1;
    const double linkAmount = static_cast<double> (getParam (link)) * 0.01;
    const bool autoRel = getParam (autoRelease) >= 0.5f;
    const double release = coeff (static_cast<double> (getParam (releaseMs)), sr);
    const double fastRelease = coeff (30.0, sr), slowAttack = coeff (300.0, sr), slowRelease = coeff (1500.0, sr);

    // Lookahead change: new windows, and the audio taps crossfade over 20 ms
    const int wanted = latencySamples();
    if (wanted != tap && fade == 0)
    {
        oldTap = tap;
        tap = wanted;
        fade = fadeLength;
        restartWindows (lookaheadSamples (static_cast<int> (getParam (lookahead))));
    }
    const int size = static_cast<int> (ring[0].size());
    const auto at = [&] (int c, int back) { return static_cast<double> (ring[static_cast<std::size_t> (c)][static_cast<std::size_t> ((ringPos - back + size) % size)]); };
    // The detector reads the sidechain's ring when it is wired (with the same Gain)
    const auto det = [&] (int c, int back) {
        return keyed ? static_cast<double> (keyRing[static_cast<std::size_t> (c)][static_cast<std::size_t> ((ringPos - back + size) % size)]) : at (c, back);
    };

    for (int i = 0; i < n; ++i)
    {
        const double pre = fromDb (static_cast<double> (preSmooth.next()));
        const double ceilingDbNow = static_cast<double> (ceilingSmooth.next());
        const double post = fromDb (static_cast<double> (postSmooth.next()));
        const double c = fromDb (ceilingDbNow);
        const double limitDb = ceilingDbNow + (mode == softClip ? 3.0 : 0.0);

        for (int ch = 0; ch < 2; ++ch)
        {
            ring[static_cast<std::size_t> (ch)][static_cast<std::size_t> (ringPos)] =
                static_cast<float> (static_cast<double> (in.channel (std::min (ch, inCh - 1))[i]) * pre);
            if (keyed)
                keyRing[static_cast<std::size_t> (ch)][static_cast<std::size_t> (ringPos)] =
                    static_cast<float> (static_cast<double> (key.channel (std::min (ch, keyCh - 1))[i]) * pre);
        }

        // Detector: the sample detectorDelay back (and, for True Peak, the three points
        // between it and the next), as L/R or M/S levels
        double peakA = 0.0, peakB = 0.0;
        const auto measure = [&] (double l, double r) {
            if (midSide)
            {
                peakA = std::max (peakA, std::abs (0.5 * (l + r)));
                peakB = std::max (peakB, std::abs (0.5 * (l - r)));
            }
            else
            {
                peakA = std::max (peakA, std::abs (l));
                peakB = std::max (peakB, std::abs (r));
            }
        };
        const int second = detCh > 1 ? 1 : 0;
        measure (det (0, detectorDelay), det (second, detectorDelay));
        if (mode == truePeak)
            for (const auto& h : phase)
            {
                double l = 0.0, r = 0.0;
                for (int k = 0; k < taps; ++k)
                {
                    l += h[static_cast<std::size_t> (k)] * det (0, k);
                    r += h[static_cast<std::size_t> (k)] * det (second, k);
                }
                measure (l, r);
            }
        if (numCh < 2)
            peakB = peakA = std::max (peakA, peakB);  // a mono block keyed by a stereo sidechain hears both

        std::array<double, 2> need { std::max (0.0, toDb (peakA) - limitDb), std::max (0.0, toDb (peakB) - limitDb) };
        const double most = std::max (need[0], need[1]);
        for (auto& v : need)
            v += linkAmount * (most - v);

        // Per channel: the most reduction needed over the lookahead, released, then averaged
        // over the lookahead (each average is at most the gain its sample needs)
        for (std::size_t j = 0; j < 2; ++j)
        {
            const double h = held[j].push (need[j]);
            double e = 0.0;
            if (autoRel)
            {
                env[j] = h >= env[j] ? h : h + (env[j] - h) * fastRelease;
                envSlow[j] += (h > envSlow[j] ? 1.0 - slowAttack : 1.0 - slowRelease) * (h - envSlow[j]);
                e = std::max (env[j], 0.7 * envSlow[j]);
            }
            else
            {
                env[j] = h >= env[j] ? h : h + (env[j] - h) * release;
                e = env[j];
            }
            gain[j] = smoothGain[j].push (fromDb (-e));
        }

        // Audio: the delayed sample (crossfading taps after a lookahead change)
        double w = 1.0;
        if (fade > 0)
            w = 0.5 - 0.5 * std::cos (pi * (1.0 - static_cast<double> (fade) / fadeLength));
        std::array<double, 2> d {};
        for (int ch = 0; ch < numCh; ++ch)
        {
            d[static_cast<std::size_t> (ch)] = at (ch, tap);
            if (fade > 0)
                d[static_cast<std::size_t> (ch)] = at (ch, oldTap) * (1.0 - w) + d[static_cast<std::size_t> (ch)] * w;
        }
        std::array<double, 2> y {};
        if (midSide)
        {
            const double mid = 0.5 * (d[0] + d[1]) * gain[0], side = 0.5 * (d[0] - d[1]) * gain[1];
            y = { mid + side, mid - side };
        }
        else
            y = { d[0] * gain[0], d[1] * gain[1] };

        for (int ch = 0; ch < numCh; ++ch)
        {
            double v = y[static_cast<std::size_t> (ch)];
            if (mode == softClip)
            {
                // tanh above the knee (-6 dB under the ceiling), first-order ADAA
                const double k = 0.5 * c, wk = c - k;
                const auto f = [&] (double x) {
                    const double a = std::abs (x);
                    return a <= k ? x : std::copysign (k + wk * std::tanh ((a - k) / wk), x);
                };
                const auto big = [&] (double x) {
                    const double a = std::abs (x);
                    return a <= k ? 0.5 * x * x : 0.5 * k * k + k * (a - k) + wk * wk * logCosh ((a - k) / wk);
                };
                double& x0 = clipPrev[static_cast<std::size_t> (ch)];
                v = std::abs (v - x0) < 1.0e-5 ? f (0.5 * (v + x0)) : (big (v) - big (x0)) / (v - x0);
                x0 = y[static_cast<std::size_t> (ch)];
            }
            v = std::clamp (v, -c, c);  // safety
            out.channel (ch)[i] = static_cast<float> (v * post);
        }
        if (fade > 0)
            --fade;
        grBuffer[static_cast<std::size_t> (i)] = static_cast<float> (-toDb (numCh > 1 ? std::min (gain[0], gain[1]) : gain[0]));
        ringPos = (ringPos + 1) % size;
    }
    publishGainReduction (audio, n, true);
}

//==============================================================================
BlockInfo BrickwallLimiter::info() const
{
    BlockInfo b;
    b.type = "Limiter";
    b.variant = "Brickwall";
    b.inputs = { mainInlet(), sidechainInlet() };
    b.outputs = { { "out", PortSpec::autoChannels }, grOutlet() };
    b.params = {
        { "gain_db", "Gain", 0.0f, 20.0f, 5.0f, Taper::linear, "dB", lin, 20.0f, "gain" },
        { "ceiling_db", "Ceiling", -12.0f, 0.0f, -0.2f, Taper::linear, "dB", lin, 20.0f, "ceiling" },
    };
    b.tailPolicy = TailPolicy::crossfade;
    return b;
}

void BrickwallLimiter::prepare (double sampleRate, int maxBlockSize)
{
    sr = sampleRate;
    allocateGainReduction (maxBlockSize);
    prepareGainReductionFollower (sr);
    kA = std::pow (0.368, 1.0 / (sr * 0.0005));
    kX = 1.0 - std::pow (0.368, 1.0 / (sr * 0.5));
    kC = std::pow (0.368, 1.0 / (sr * 0.001));
    kE = 1.0 - std::pow (0.368, 1.0 / (sr * 0.0005));
    const double kk = 1.0 / std::tan (pi * 100.0 / sr);  // Filter1_LPFilter_Init (100 / srate)
    fa0 = fa1 = 1.0 / (1.0 + kk);
    fb1 = -(1.0 - kk) / (1.0 + kk);
    delaySize = std::max (1, static_cast<int> (std::floor (sr * 0.003 + 0.5)));
    for (auto& l : line)
        l.assign (static_cast<std::size_t> (delaySize), 0.0f);
    gainSmooth.prepare (sr, 20.0f);
    ceilingSmooth.prepare (sr, 20.0f);
    reset();
}

void BrickwallLimiter::reset() noexcept
{
    iA = iB = iX = iC = iD = iE = fx1 = fy1 = 0.0;
    kB = kA;
    kD = kC;
    for (auto& l : line)
        std::fill (l.begin(), l.end(), 0.0f);
    head = 0;
    grFollow = 0.0;
    gainSmooth.reset (getParam (gainDb));
    ceilingSmooth.reset (getParam (ceilingDb));
}

void BrickwallLimiter::process (AudioPorts& audio, ControlPorts&, int n) noexcept
{
    const auto& in = *audio.inputs[0];
    auto& out = *audio.outputs[0];
    const int numCh = std::min (2, out.getNumChannels());
    const int inCh = in.getNumChannels();
    const bool keyed = isKeyed (audio);
    const auto& key = keyInput (audio);
    const int keyCh = key.getNumChannels();
    const int detCh = keyed ? std::min (2, std::max (numCh, keyCh)) : numCh;
    gainSmooth.setTarget (getParam (gainDb));
    ceilingSmooth.setTarget (getParam (ceilingDb));
    constexpr double tiny = 1.0e-20;

    for (int i = 0; i < n; ++i)
    {
        const double t = fromDb (-static_cast<double> (gainSmooth.next()));
        const double master = fromDb (static_cast<double> (ceilingSmooth.next())) / t;
        std::array<double, 2> x {}, kx {};
        for (int ch = 0; ch < numCh; ++ch)
            x[static_cast<std::size_t> (ch)] = static_cast<double> (in.channel (std::min (ch, inCh - 1))[i]);
        for (int ch = 0; ch < detCh; ++ch)
            kx[static_cast<std::size_t> (ch)] = static_cast<double> (key.channel (std::min (ch, keyCh - 1))[i]);
        const auto level = [&] (const std::array<double, 2>& v) { return std::max (std::abs (v[0]), std::abs (v[1])); };

        // Passes 1-3 detect on the key (the input, or the sidechain carried through the same
        // gains); the audio gets their gains. Pass 4, the final clip, is on the audio.
        // Pass 1: release-held reduction, secondary release, 100 Hz attack filter
        const double i1 = std::max (1.0 - t / (level (kx) + tiny), tiny);
        iA = std::max (iA * kA, i1);
        iB = std::max (iB * kB, i1);
        if (iA >= iB)
            kB = 1.0;
        else
            kB += (kA - kB) * (iB - iA) / sr;
        iX += (iB - iX) * kX;
        iX = std::min (iX, iB);
        const double filtered = fa0 * iX + fa1 * fx1 + fb1 * fy1;
        fx1 = iX;
        fy1 = filtered;
        const double gr1 = 1.0 - filtered;
        std::array<double, 2> y { x[0] * gr1, x[1] * gr1 }, ky { kx[0] * gr1, kx[1] * gr1 };

        // Pass 2: cubic soft knee over the threshold
        double gr2 = 1.0;
        if (const double l2 = level (ky); l2 >= t)
        {
            const double i2 = 1.0 - t / l2;
            gr2 = 1.0 - i2 * i2 * i2;
            y = { y[0] * gr2, y[1] * gr2 };
            ky = { ky[0] * gr2, ky[1] * gr2 };
        }

        // Pass 3: 3 ms lookahead, program-dependent release
        std::array<double, 2> delayed {};
        for (std::size_t ch = 0; ch < 2; ++ch)
        {
            auto& slot = line[ch][static_cast<std::size_t> (head)];
            delayed[ch] = static_cast<double> (slot);
            slot = static_cast<float> (y[ch]);
        }
        head = (head + 1) % delaySize;
        const double i3 = std::max (1.0 - t / (level (ky) + tiny), tiny);
        iC = std::max (iC * kC, i3);
        iD = std::max (iD * kD, i3);
        if (iC >= iD)
            kD += (1.0 - kD) * 8000.0 / sr;
        else
            kD += (kC - kD) * (iD - iC) / sr;
        iE += (iD - iE) * kE;
        iE = std::min (iE, iD);
        const double gr3 = 1.0 - iE;
        delayed = { delayed[0] * gr3, delayed[1] * gr3 };

        // Pass 4: the final clip at the threshold, then makeup to the ceiling
        const double gr4 = 1.0 - std::max (1.0 - t / (level (delayed) + tiny), tiny);
        for (int ch = 0; ch < numCh; ++ch)
            out.channel (ch)[i] = static_cast<float> (delayed[static_cast<std::size_t> (ch)] * gr4 * master);
        grBuffer[static_cast<std::size_t> (i)] = static_cast<float> (-toDb (gr1 * gr2 * gr3 * gr4));
    }
    publishGainReduction (audio, n, true);
}

//==============================================================================
BlockInfo ModernLimiter::info() const
{
    BlockInfo b;
    b.type = "Limiter";
    b.variant = "Modern";
    b.inputs = { mainInlet(), sidechainInlet() };
    b.outputs = { { "out", PortSpec::autoChannels }, grOutlet() };
    b.params = {
        { "gain_db", "Input gain", -18.0f, 18.0f, 0.0f, Taper::linear, "dB", lin, 20.0f, "gain" },
        { "ceiling_db", "Threshold", -20.0f, 0.0f, -1.0f, Taper::linear, "dB", lin, 20.0f, "ceiling" },
    };
    b.tailPolicy = TailPolicy::crossfade;
    return b;
}

void ModernLimiter::Filter1::step99 (double seconds, double sampleRate) noexcept
{
    const double w0 = (0.732936 / seconds) / sampleRate * 2.0 * pi;
    const double kk = 1.0 / std::tan (w0 / 2.0);
    a0 = a1 = 1.0 / (1.0 + kk);
    b1 = -(1.0 - kk) / (1.0 + kk);
}

void ModernLimiter::prepare (double sampleRate, int maxBlockSize)
{
    allocateGainReduction (maxBlockSize);
    prepareGainReductionFollower (sampleRate);
    attack1.step99 (0.025, sampleRate);
    attack2 = attack1;
    release1.step99 (0.200, sampleRate);
    release2 = release1;
    slowAttack.step99 (0.150, sampleRate);
    slowRelease.step99 (1.5, sampleRate);
    lookaheadLength = std::max (2, static_cast<int> (std::floor (0.00018 * sampleRate + 0.5)));
    for (auto& l : line)
        l.assign (static_cast<std::size_t> (lookaheadLength - 1), 0.0f);
    minLine.assign (static_cast<std::size_t> (lookaheadLength), 1.0);
    average.prepare (lookaheadLength);
    gainSmooth.prepare (sampleRate, 20.0f);
    ceilingSmooth.prepare (sampleRate, 20.0f);
    reset();
}

void ModernLimiter::reset() noexcept
{
    for (auto* f : { &attack1, &attack2, &release1, &release2, &slowAttack, &slowRelease })
        f->reset (1.0);
    for (auto& l : line)
        std::fill (l.begin(), l.end(), 0.0f);
    std::fill (minLine.begin(), minLine.end(), 1.0);
    average.reset (lookaheadLength, 1.0);
    head = minHead = 0;
    grFollow = 0.0;
    gainSmooth.reset (getParam (gainDb));
    ceilingSmooth.reset (getParam (ceilingDb));
}

double ModernLimiter::slowGain (double gr) noexcept
{
    // S-shaped stage on gr^2: two attack poles, two release poles that only slow rises
    double g2 = attack2.tick (attack1.tick (gr * gr));
    g2 = g2 > release1.y1 ? release1.tick (g2) : release1.pass (g2);
    g2 = g2 > release2.y1 ? release2.tick (g2) : release2.pass (g2);
    // Exponential stage
    double g = slowAttack.tick (gr);
    g = g > slowRelease.y1 ? slowRelease.tick (g) : slowRelease.pass (g);
    return std::min (g, std::sqrt (std::max (g2, 0.0)));
}

void ModernLimiter::process (AudioPorts& audio, ControlPorts&, int n) noexcept
{
    const auto& in = *audio.inputs[0];
    auto& out = *audio.outputs[0];
    const int numCh = std::min (2, out.getNumChannels());
    const int inCh = in.getNumChannels();
    const bool keyed = isKeyed (audio);
    const auto& key = keyInput (audio);
    const int keyCh = key.getNumChannels();
    gainSmooth.setTarget (getParam (gainDb));
    ceilingSmooth.setTarget (getParam (ceilingDb));
    const int delaySize = lookaheadLength - 1;

    for (int i = 0; i < n; ++i)
    {
        const double g = fromDb (static_cast<double> (gainSmooth.next()));
        const double t = fromDb (static_cast<double> (ceilingSmooth.next()));
        std::array<double, 2> x {};
        double level = 0.0;
        for (int ch = 0; ch < numCh; ++ch)
        {
            x[static_cast<std::size_t> (ch)] = static_cast<double> (in.channel (std::min (ch, inCh - 1))[i]) * g;
            if (! keyed)
                level = std::max (level, std::abs (x[static_cast<std::size_t> (ch)]));
        }
        if (keyed)  // the sidechain, with the same Input gain
            for (int ch = 0; ch < std::min (2, std::max (numCh, keyCh)); ++ch)
                level = std::max (level, std::abs (static_cast<double> (key.channel (std::min (ch, keyCh - 1))[i]) * g));
        const double fast = level <= t ? 1.0 : t / level;
        double grx = std::min (fast, slowGain (fast));

        // Hold the smallest gain over the lookahead, then average over it
        minLine[static_cast<std::size_t> (minHead)] = grx;
        minHead = (minHead + 1) % lookaheadLength;
        grx = *std::min_element (minLine.begin(), minLine.end());
        grx = average.push (grx);

        for (int ch = 0; ch < numCh; ++ch)
        {
            auto& slot = line[static_cast<std::size_t> (ch)][static_cast<std::size_t> (head)];
            const double delayed = static_cast<double> (slot);
            slot = static_cast<float> (x[static_cast<std::size_t> (ch)]);
            out.channel (ch)[i] = static_cast<float> (delayed * grx);
        }
        head = (head + 1) % delaySize;
        grBuffer[static_cast<std::size_t> (i)] = static_cast<float> (-toDb (grx));
    }
    publishGainReduction (audio, n, true);
}

//==============================================================================
BlockInfo ClipperLimiter::info() const
{
    BlockInfo b;
    b.type = "Limiter";
    b.variant = "Clipper";
    b.inputs = { { "in", PortSpec::autoChannels } };
    b.outputs = { { "out", PortSpec::autoChannels }, grOutlet() };
    b.params = {
        { "gain_db", "Boost", 0.0f, 18.0f, 0.0f, Taper::linear, "dB", lin, 20.0f, "gain" },
        { "match_db", "Match", 0.0f, 18.0f, 0.0f, Taper::linear, "dB", lin, 20.0f, "match" },
        { "noise", "Noise", 0.0f, 1.0f, 0.7f, Taper::linear, "", lin, 20.0f, "clip_noise" },
        { "ceiling_db", "Ceiling", -24.0f, 0.0f, -0.56f, Taper::linear, "dB", lin, 20.0f, "ceiling" },
        { "mode", "Mode", 0.0f, 2.0f, 0.0f, Taper::integer, "", lin, 20.0f, "clip_mode" },
    };
    b.params[mode].choices = "Boost|Match|Clip Only";
    b.tailPolicy = TailPolicy::crossfade;
    return b;
}

void ClipperLimiter::prepareCore()
{
    spacing = std::clamp (static_cast<int> (std::floor (osRate / 44100.0)), 1, 16);
    for (auto* s : { &gainSmooth, &matchSmooth, &noiseSmooth, &ceilingSmooth })
        s->prepare (osRate * 0.5, 20.0f);
    followGr = true;
}

void ClipperLimiter::resetCore() noexcept
{
    ch = {};
    ch[0].fpd = 0x9E3779B9u;  // Airwindows seeds fpd randomly (>= 16386); fixed here, so renders repeat
    ch[1].fpd = 0x7F4A7C15u;
    gainSmooth.reset (getParam (gainDb));
    matchSmooth.reset (getParam (matchDb));
    noiseSmooth.reset (getParam (noise));
    ceilingSmooth.reset (getParam (ceilingDb));
    grFollow = 0.0;
    controlTick();
}

void ClipperLimiter::updateCore (int) noexcept
{
    gainSmooth.setTarget (getParam (gainDb));
    matchSmooth.setTarget (getParam (matchDb));
    noiseSmooth.setTarget (getParam (noise));
    ceilingSmooth.setTarget (getParam (ceilingDb));
    clipMode = std::clamp (static_cast<int> (getParam (mode)), 0, 2);
}

void ClipperLimiter::controlTick() noexcept
{
    inputGain = fromDb (static_cast<double> (gainSmooth.next()));
    match = fromDb (static_cast<double> (matchSmooth.next()));
    const double c = 1.0 - static_cast<double> (noiseSmooth.next());
    noiseLevel = 1.0 - c * c;
    ceiling = fromDb (static_cast<double> (ceilingSmooth.next()));  // the source's 1 - (1 - D)^2, in dB
}

double ClipperLimiter::clip (Channel& c, double x) const noexcept
{
    // ClipOnly3, as in ADClip9Proc.cpp
    double noise = 1.0 - ((static_cast<double> (c.fpd) / 4294967295.0) * (1.0 - noiseLevel));
    if (c.wasPos)
    {
        if (x < c.lastSample)
            c.lastSample = (noiseLevel * noise) + (x * (1.0 - noise));
        else
            c.lastSample = ceiling;
    }
    c.wasPos = false;
    if (x > noiseLevel)
    {
        c.wasPos = true;
        x = (noiseLevel * noise) + (c.lastSample * (1.0 - noise));
    }
    if (c.wasNeg)
    {
        if (x > c.lastSample)
            c.lastSample = (-noiseLevel * noise) + (x * (1.0 - noise));
        else
            c.lastSample = -ceiling;
    }
    c.wasNeg = false;
    if (x < -noiseLevel)
    {
        c.wasNeg = true;
        x = (-noiseLevel * noise) + (c.lastSample * (1.0 - noise));
    }
    const auto s2 = static_cast<std::size_t> (spacing * 2), s1 = static_cast<std::size_t> (spacing);
    c.slew[s2] = std::abs (c.lastSample - x);
    for (std::size_t k = s2; k > 0; --k)
        c.slew[k - 1] = c.slew[k];
    c.intermediate[s1] = x;
    x = c.lastSample;
    for (std::size_t k = s1; k > 0; --k)
        c.intermediate[k - 1] = c.intermediate[k];
    c.lastSample = c.intermediate[0];
    if (c.wasPos || c.wasNeg)
    {
        for (std::size_t k = s1; k > 0; --k)
            c.lastSample += c.intermediate[k];
        c.lastSample /= spacing;
    }
    double finalSlew = 0.0;
    for (std::size_t k = 0; k <= s2; ++k)
        finalSlew = std::max (finalSlew, c.slew[k]);
    const double postclip = ceiling / (1.0 + (finalSlew * 1.3986013));
    return std::clamp (x, -postclip, postclip);
}

double ClipperLimiter::tickCore (double& left, double& right) noexcept
{
    double* io[2] { &left, &right };
    const double in = clipMode == 1 ? match : inputGain;
    double over = 0.0;
    for (std::size_t k = 0; k < 2; ++k)
    {
        auto& c = ch[k];
        double x = *io[k] * in;
        if (std::abs (x) < 1.18e-23)
            x = c.fpd * 1.18e-17;
        over = std::max (over, std::abs (x));
        const double overshoot = c.lastDry;
        c.lastDry = x;
        x = clip (c, x);
        if (clipMode == 1)
            x /= match;
        else if (clipMode == 2)
            x = (x - overshoot) / inputGain;
        *io[k] = x;
    }
    // The source's dither generator (the dither itself is commented out; it drives the noise)
    auto& l = ch[0].fpd;
    auto& r = ch[1].fpd;
    l ^= l << 13; l ^= l >> 17; l ^= l << 5;
    r ^= r << 13; r ^= r >> 17; r ^= r << 5;
    if (l - r < 1073741824u || r - l < 1073741824u)
    {
        r ^= r << 13; r ^= r >> 17; r ^= r << 5;
    }
    return over > noiseLevel ? toDb (over / noiseLevel) : 0.0;
}

//==============================================================================
namespace
{
constexpr float minRangeDb = -80.0f;  // shut is silent
bool rangeIsOff (float db) noexcept { return db <= minRangeDb + offMarginDb; }
} // namespace

BlockInfo NoiseGate::info() const
{
    BlockInfo b;
    b.type = "Noise Gate";
        b.inputs = { mainInlet(), sidechainInlet() };
    b.outputs = { { "out", PortSpec::autoChannels }, PortSpec::modulation ("isGating") };
    b.params = {
        { "threshold_db", "Threshold", -80.0f, 0.0f, -45.0f, Taper::linear, "dB", lin, 20.0f, "threshold" },
        { "hysteresis_db", "Hysteresis", 0.0f, 24.0f, 6.0f, Taper::linear, "dB", lin, 20.0f, "hysteresis" },
        { "attack_ms", "Attack", 0.02f, 50.0f, 0.5f, Taper::logarithmic, "ms", mul, 20.0f, "attack" },
        { "hold_ms", "Hold", 0.0f, 1000.0f, 30.0f, Taper::linear, "ms", lin, 20.0f, "hold" },
        { "release_ms", "Release", 1.0f, 2000.0f, 150.0f, Taper::logarithmic, "ms", mul, 20.0f, "release" },
        silentAtMin ({ "range_db", "Range", minRangeDb, 0.0f, minRangeDb, Taper::linear, "dB", lin, 20.0f, "range" }),
    };
    b.tailPolicy = TailPolicy::crossfade;
    return b;
}

void NoiseGate::prepare (double sampleRate, int maxBlockSize)
{
    sr = sampleRate;
    allocateGainReduction (maxBlockSize);
    detectHold = static_cast<int> (0.025 * sr);
    detectDecay = coeff (5.0, sr);
    rangeSmooth.prepare (sr, 20.0f);
    silence.prepare (sr, 20.0f);
    reset();
}

void NoiseGate::reset() noexcept
{
    detector = 0.0;
    closed = 1.0;
    shownClosed.store (1.0f, std::memory_order_relaxed);
    open = false;
    detectLeft = holdLeft = 0;
    const bool off = rangeIsOff (getParam (rangeDb));
    rangeSmooth.reset (off ? minRangeDb : getParam (rangeDb));
    silence.reset (off ? 1.0f : 0.0f);
}

void NoiseGate::process (AudioPorts& audio, ControlPorts&, int n) noexcept
{
    const auto& in = *audio.inputs[0];
    auto& out = *audio.outputs[0];
    const int numCh = out.getNumChannels();
    const int inCh = in.getNumChannels();
    const auto& key = keyInput (audio);
    const int keyCh = key.getNumChannels();
    const int detCh = isKeyed (audio) ? keyCh : numCh;
    float* gating = audio.numOutputs > 1 ? audio.outputs[1]->channel (0) : nullptr;

    const double t = static_cast<double> (getParam (thresholdDb));
    const double openLevel = fromDb (t), closeLevel = fromDb (t - static_cast<double> (getParam (hysteresisDb)));
    const double opening = 1000.0 / (static_cast<double> (getParam (attackMs)) * sr);  // per sample, of the whole way
    const double closing = 1000.0 / (static_cast<double> (getParam (releaseMs)) * sr);
    const int holdSamples = static_cast<int> (static_cast<double> (getParam (holdMs)) * 0.001 * sr);
    const bool off = rangeIsOff (getParam (rangeDb));
    rangeSmooth.setTarget (off ? minRangeDb : getParam (rangeDb));
    silence.setTarget (off ? 1.0f : 0.0f);
    const double floorGain = fromDb (static_cast<double> (minRangeDb));
    float peak = 0.0f;

    for (int i = 0; i < n; ++i)
    {
        // Linked peak, held 25 ms (longer than half a cycle of the lowest notes), then 5 ms decay
        double level = 0.0;
        for (int ch = 0; ch < detCh; ++ch)
            level = std::max (level, static_cast<double> (std::abs (key.channel (std::min (ch, keyCh - 1))[i])));
        if (level >= detector)
        {
            detector = level;
            detectLeft = detectHold;
        }
        else if (detectLeft > 0)
            --detectLeft;
        else
            detector *= detectDecay;

        if (! open && detector > openLevel)
        {
            open = true;
            holdLeft = holdSamples;
        }
        if (open)
        {
            if (detector >= closeLevel)
                holdLeft = holdSamples;
            else if (holdLeft > 0)
                --holdLeft;
            else
                open = false;
        }
        closed = open ? std::max (0.0, closed - opening) : std::min (1.0, closed + closing);

        // A straight line in dB from 0 to the range (a fade that sounds even all the way down);
        // with Range at -inf the line runs to -80 dB and is shifted by that floor, so it ends at 0
        const double line = fromDb (static_cast<double> (rangeSmooth.next()) * closed);
        const double g = std::max (0.0, line - static_cast<double> (silence.next()) * floorGain * ((1.0 - line) / (1.0 - floorGain)));
        for (int ch = 0; ch < numCh; ++ch)
            out.channel (ch)[i] = static_cast<float> (static_cast<double> (in.channel (std::min (ch, inCh - 1))[i]) * g);
        if (gating != nullptr)
            gating[i] = static_cast<float> (closed);
        peak = std::max (peak, static_cast<float> (-toDb (line)));
    }
    shownClosed.store (static_cast<float> (closed), std::memory_order_relaxed);
    showGainReduction (peak);
}

float NoiseGate::getGateClosed() const noexcept
{
    // Bypassed, process() stops: what was last shown would stay for good
    return getParam (numBlockParams() + bypass) >= 0.5f ? 0.0f : shownClosed.load (std::memory_order_relaxed);
}

//==============================================================================
BlockInfo LdrTransientShaper::info() const
{
    BlockInfo b;
    b.type = "Transient Shaper";
    b.variant = "LDR";
    b.inputs = { mainInlet(), sidechainInlet() };
    b.outputs = { { "out", PortSpec::autoChannels }, grOutlet() };
    b.params = {
        { "amount", "Amount", 0.0f, 3.5f, 0.35f, Taper::linear, "", lin, 20.0f, "amount" },
        { "attack_ms", "Attack", 0.2f, 80.0f, 5.0f, Taper::logarithmic, "ms", mul, 20.0f, "attack" },
        { "release_ms", "Release", 5.0f, 500.0f, 85.0f, Taper::logarithmic, "ms", mul, 20.0f, "release" },
        { "macro_scale", "Macro window", 2.0f, 40.0f, 12.0f, Taper::logarithmic, "x", mul, 20.0f, "macro_scale" },
        { "max_boost_db", "Max change", 15.0f, 42.0f, 24.0f, Taper::linear, "dB", lin, 20.0f, "max_boost" },
        { "trim_db", "Trim", -12.0f, 12.0f, 0.0f, Taper::linear, "dB", lin, 20.0f, "makeup" },
        { "mix", "Mix", 0.0f, 100.0f, 100.0f, Taper::linear, "%", lin, 20.0f, "mix" },
    };
    b.tailPolicy = TailPolicy::crossfade;
    return b;
}

void LdrTransientShaper::prepareCore()
{
    amountSmooth.prepare (osRate * 0.5, 20.0f);
    trimSmooth.prepare (osRate * 0.5, 20.0f);
    followGr = true;
}

void LdrTransientShaper::resetCore() noexcept
{
    shortL = shortR = longL = longR = 1.0e-4;
    amountSmooth.reset (getParam (amount));
    trimSmooth.reset (getParam (trimDb));
    grFollow = 0.0;
    controlTick();
}

void LdrTransientShaper::updateCore (int) noexcept
{
    const double rate = std::max (osRate, 8000.0);
    const double up = std::clamp (static_cast<double> (getParam (attackMs)), 0.2, 80.0) * 0.001;
    const double down = std::clamp (static_cast<double> (getParam (releaseMs)), 5.0, 500.0) * 0.001;
    const double tauLong = std::clamp (static_cast<double> (getParam (macroScale)), 2.0, 40.0) * std::max (up, down);
    alphaUp = 1.0 - std::exp (-1.0 / (up * rate));
    alphaDown = 1.0 - std::exp (-1.0 / (down * rate));
    alphaLong = 1.0 - std::exp (-1.0 / (tauLong * rate));
    maxBoost = std::clamp (static_cast<double> (getParam (maxBoostDb)), 15.0, 42.0);
    amountSmooth.setTarget (getParam (amount));
    trimSmooth.setTarget (getParam (trimDb));
}

void LdrTransientShaper::controlTick() noexcept
{
    m = std::clamp (static_cast<double> (amountSmooth.next()), 0.0, 3.5);
    const double autoMakeup = std::clamp (2.2 * (1.0 - m), -6.0, 4.0);
    makeup = fromDb (autoMakeup + std::clamp (static_cast<double> (trimSmooth.next()), -12.0, 12.0));
}

double LdrTransientShaper::tickCore (double& left, double& right) noexcept
{
    const double dL = keyed ? keyLeft : left, dR = keyed ? keyRight : right;
    const double eL = dL * dL, eR = dR * dR;
    shortL += ((eL > shortL) ? alphaUp : alphaDown) * (eL - shortL);
    shortR += ((eR > shortR) ? alphaUp : alphaDown) * (eR - shortR);
    longL += alphaLong * (eL - longL);
    longR += alphaLong * (eR - longR);
    const double sh = 0.5 * (shortL + shortR), lg = 0.5 * (longL + longR);

    // g = L^((m - 1) / 2), faded out from -50 to -70 dBFS RMS (Eqs. 7, 12)
    constexpr double eps = 1.0e-9;
    const double rel = (sh + eps) / (lg + eps);
    const double gate = std::clamp ((lg - 1.0e-7) / 1.0e-5, 0.0, 1.0);
    const double mEff = 1.0 + gate * (m - 1.0);
    const double gainDb = std::clamp (0.5 * (mEff - 1.0) * 10.0 * std::log10 (std::max (rel, 1.0e-9)), -maxBoost, maxBoost);
    const double g = fromDb (gainDb) * makeup;

    const auto ceilingOf = [] (double y) {
        const double a = std::abs (y);
        return a <= 0.7 ? y : std::copysign (0.7 + 0.3 * std::tanh ((a - 0.7) / 0.3), y);
    };
    left = ceilingOf (left * g);
    right = ceilingOf (right * g);
    return std::max (0.0, -gainDb);
}

} // namespace tubarig
