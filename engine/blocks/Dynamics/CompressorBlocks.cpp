// SPDX-License-Identifier: GPL-2.0-or-later
#include "CompressorBlocks.h"

#include <algorithm>
#include <cmath>

namespace tubarig
{

using namespace dynamics;

//==============================================================================
BlockInfo CleanCompressor::info() const
{
    BlockInfo b;
    b.type = "Compressor";
    b.variant = "Clean";
    b.inputs = { mainInlet(), sidechainInlet() };
    b.outputs = { { "out", PortSpec::autoChannels }, grOutlet() };
    const auto lin = SmoothMode::linear, mul = SmoothMode::multiplicative;
    b.params = {
        { "threshold_db", "Threshold", -60.0f, 0.0f, -20.0f, Taper::linear, "dB", lin, 20.0f, "threshold" },
        { "ratio", "Ratio", 1.0f, 100.0f, 4.0f, Taper::logarithmic, ":1", mul, 20.0f, "ratio" },
        { "attack_ms", "Attack", 0.01f, 1000.0f, 10.0f, Taper::logarithmic, "ms", mul, 20.0f, "attack" },
        { "release_ms", "Release", 1.0f, 3000.0f, 100.0f, Taper::logarithmic, "ms", mul, 20.0f, "release" },
        { "auto_release", "Auto release", 0.0f, 1.0f, 0.0f, Taper::toggle, "", lin, 20.0f, "auto_release" },
        { "knee_db", "Knee", 0.0f, 18.0f, 6.0f, Taper::linear, "dB", lin, 20.0f, "knee" },
        { "makeup_db", "Makeup", -24.0f, 24.0f, 0.0f, Taper::decibels, "dB", lin, 20.0f, "makeup" },
        { "auto_makeup", "Auto makeup", 0.0f, 1.0f, 0.0f, Taper::toggle, "", lin, 20.0f, "auto_makeup" },
        { "mix", "Mix", 0.0f, 100.0f, 100.0f, Taper::linear, "%", lin, 20.0f, "mix" },
        { "sc_hpf_hz", "SC high-pass", 10.0f, 500.0f, 10.0f, Taper::logarithmic, "Hz", mul, 20.0f, "sc_hpf" },
        { "lookahead", "Lookahead", 0.0f, 2.0f, 0.0f, Taper::integer, "", lin, 20.0f, "lookahead" },
        { "detect", "Detect", 0.0f, 2.0f, 0.0f, Taper::integer, "", lin, 20.0f, "detect" },
        { "envelope", "Envelope", 0.0f, 1.0f, 0.0f, Taper::integer, "", lin, 20.0f, "envelope" },
    };
    b.params[lookahead].choices = "0 ms|1 ms|10 ms";
    b.params[detect].choices = "Peak|RMS|Expand";
    b.params[envelope].choices = "Lin|Log";
    b.tailPolicy = TailPolicy::crossfade;
    return b;
}

int CleanCompressor::lookaheadSamples (int choice) const noexcept
{
    const double ms = choice >= 2 ? 10.0 : (choice == 1 ? 1.0 : 0.0);
    return static_cast<int> (std::lround (ms * 0.001 * sr));
}

void CleanCompressor::prepare (double sampleRate, int maxBlockSize)
{
    sr = sampleRate;
    allocateGainReduction (maxBlockSize);
    for (auto& r : ring)
        r.assign (static_cast<std::size_t> (lookaheadSamples (2) + 1), 0.0f);
    rmsCoeff = coeff (10.0, sr);
    ratioCoeff = coeff (20.0, sr);
    fadeLength = std::max (1, static_cast<int> (0.02 * sr));
    for (auto* s : { &thresholdSmooth, &kneeSmooth, &makeupSmooth, &mixSmooth })
        s->prepare (sr, 20.0f);
    reset();
}

void CleanCompressor::reset() noexcept
{
    for (auto& r : ring)
        std::fill (r.begin(), r.end(), 0.0f);
    for (auto& f : scFilter)
        f.reset();
    ringPos = 0;
    tap = oldTap = lookaheadSamples (static_cast<int> (getParam (lookahead)));
    fade = 0;
    gr = hold = holdSlow = smooth = meanSquare = 0.0;
    ratioLog = std::log (static_cast<double> (getParam (ratio)));
    thresholdSmooth.reset (getParam (threshold));
    kneeSmooth.reset (getParam (kneeDb));
    makeupSmooth.reset (getParam (makeupDb));
    mixSmooth.reset (getParam (mix) * 0.01f);
}

void CleanCompressor::process (AudioPorts& audio, ControlPorts&, int n) noexcept
{
    const auto& in = *audio.inputs[0];
    auto& out = *audio.outputs[0];
    const int numCh = out.getNumChannels();
    const int inCh = in.getNumChannels();
    const auto& key = keyInput (audio);
    const int keyCh = key.getNumChannels();
    const int detCh = isKeyed (audio) ? keyCh : numCh;

    thresholdSmooth.setTarget (getParam (threshold));
    kneeSmooth.setTarget (getParam (kneeDb));
    makeupSmooth.setTarget (getParam (makeupDb));
    mixSmooth.setTarget (getParam (mix) * 0.01f);
    const double ratioTarget = std::log (static_cast<double> (getParam (ratio)));
    const double attack = coeff (static_cast<double> (getParam (attackMs)), sr);
    const double releaseMsValue = static_cast<double> (getParam (releaseMs));
    const bool autoRel = getParam (autoRelease) >= 0.5f;
    const bool autoMake = getParam (autoMakeup) >= 0.5f;
    const bool logEnv = getParam (envelope) >= 0.5f;
    const int mode = std::clamp (static_cast<int> (getParam (detect)), 0, 2);
    const double slowAttack = coeff (1000.0, sr), slowRelease = coeff (1500.0, sr);
    SvfCoeffs hp;
    hp.set (std::min (static_cast<double> (getParam (scHpfHz)), 0.45 * sr), sr, 0.70710678);

    // Lookahead: the audio is read `tap` samples back; a change crossfades over 20 ms
    const int wanted = latencySamples();
    if (wanted != tap && fade == 0)
    {
        oldTap = tap;
        tap = wanted;
        fade = fadeLength;
    }
    const int size = static_cast<int> (ring[0].size());

    for (int i = 0; i < n; ++i)
    {
        // Detector, on the undelayed input or sidechain (that's what lookahead means)
        double level = 0.0;
        for (int ch = 0; ch < detCh; ++ch)
        {
            const double x = static_cast<double> (key.channel (std::min (ch, keyCh - 1))[i]);
            const double h = scFilter[static_cast<std::size_t> (ch)].tick (x, hp).hp;
            level = std::max (level, mode == rms ? h * h : std::abs (h));
        }
        if (mode == rms)
        {
            meanSquare = level + (meanSquare - level) * rmsCoeff;
            level = std::sqrt (meanSquare);
        }

        ratioLog += (ratioTarget - ratioLog) * (1.0 - ratioCoeff);
        const double r = std::exp (ratioLog);
        const double t = static_cast<double> (thresholdSmooth.next());
        const double k = static_cast<double> (kneeSmooth.next());
        const double xDb = toDb (level);
        const double target = mode == expand ? -expandGainDb (xDb, t, r, k, 12.0) : -compressGainDb (xDb, t, r, k);

        // Smoothing in dB, "smooth decoupled" (Giannoulis et al. §3.3): the reduction is
        // peak-held with the release, then smoothed with the attack, so a waveform's quiet
        // half-cycles don't drain it. Expansion runs the same on its magnitude.
        const double sign = mode == expand ? -1.0 : 1.0;
        const double want = std::max (0.0, sign * target);
        const auto rel = [&] (double ms) { return coeff (logEnv ? ms / (1.0 + hold / 6.0) : ms, sr); };
        if (autoRel)
        {
            const double r50 = rel (50.0);
            hold = std::max (want, r50 * hold + (1.0 - r50) * want);
            holdSlow += (hold > holdSlow ? 1.0 - slowAttack : 1.0 - slowRelease) * (hold - holdSlow);
        }
        else
        {
            const double rc = rel (releaseMsValue);
            hold = std::max (want, rc * hold + (1.0 - rc) * want);
            holdSlow = 0.0;
        }
        const double held = std::max (hold, 0.7 * holdSlow);
        smooth = attack * smooth + (1.0 - attack) * held;
        gr = sign * smooth;
        double makeup = static_cast<double> (makeupSmooth.next());
        if (autoMake && mode != expand)
            makeup += -0.5 * t * (1.0 - (r >= 100.0 ? 0.0 : 1.0 / r));
        const auto g = static_cast<float> (fromDb (makeup - gr));
        const float m = mixSmooth.next();
        grBuffer[static_cast<std::size_t> (i)] = static_cast<float> (gr);

        // Audio: write, read the delayed sample (crossfading taps after a lookahead change)
        float w = 1.0f;
        if (fade > 0)
            w = 0.5f - 0.5f * std::cos (3.14159265f * (1.0f - static_cast<float> (fade) / static_cast<float> (fadeLength)));
        for (int ch = 0; ch < numCh; ++ch)
        {
            auto& rg = ring[static_cast<std::size_t> (ch)];
            rg[static_cast<std::size_t> (ringPos)] = in.channel (std::min (ch, inCh - 1))[i];
            float d = rg[static_cast<std::size_t> ((ringPos - tap + size) % size)];
            if (fade > 0)
                d = rg[static_cast<std::size_t> ((ringPos - oldTap + size) % size)] * (1.0f - w) + d * w;
            out.channel (ch)[i] = d + (d * g - d) * m;
        }
        if (fade > 0)
            --fade;
        ringPos = (ringPos + 1) % size;
    }
    publishGainReduction (audio, n);
}

//==============================================================================
BlockInfo VcaCompressor::info() const
{
    BlockInfo b;
    b.type = "Compressor";
    b.variant = "VCA";
    b.inputs = { mainInlet(), sidechainInlet() };
    b.outputs = { { "out", PortSpec::autoChannels }, grOutlet() };
    const auto lin = SmoothMode::linear, mul = SmoothMode::multiplicative;
    b.params = {
        { "threshold_db", "Threshold", -36.0f, 0.0f, -18.0f, Taper::linear, "dB", lin, 20.0f, "threshold" },
        { "ratio", "Ratio", 2.0f, 10.0f, 4.0f, Taper::linear, ":1", lin, 20.0f, "ratio" },
        { "attack_ms", "Attack", 0.1f, 30.0f, 10.0f, Taper::logarithmic, "ms", mul, 20.0f, "attack" },
        { "release_ms", "Release", 50.0f, 1500.0f, 300.0f, Taper::logarithmic, "ms", mul, 20.0f, "release" },
        { "auto_release", "Auto release", 0.0f, 100.0f, 65.0f, Taper::linear, "%", lin, 20.0f, "auto_blend" },
        { "sc_hpf_hz", "SC high-pass", 20.0f, 350.0f, 85.0f, Taper::logarithmic, "Hz", mul, 20.0f, "sc_hpf" },
        { "harmonics", "VCA harmonics", 0.0f, 100.0f, 35.0f, Taper::linear, "%", lin, 20.0f, "harmonics" },
        { "mix", "Mix", 0.0f, 100.0f, 100.0f, Taper::linear, "%", lin, 20.0f, "mix" },
    };
    b.tailPolicy = TailPolicy::crossfade;
    return b;
}

double VcaCompressor::staticGainDb (double x, double t, double ratioValue) noexcept
{
    // Knee width narrows as the ratio rises from 2:1 (14 dB) to 10:1 (4 dB)
    const double r = std::clamp (ratioValue, 1.5, 20.0);
    const double knee = std::clamp (14.0 - 1.25 * (r - 2.0), 1.5, 14.0);
    return compressGainDb (x, t, r, knee);
}

void VcaCompressor::prepare (double sampleRate, int maxBlockSize)
{
    sr = sampleRate;
    allocateGainReduction (maxBlockSize);
    cvBuffer.assign (static_cast<std::size_t> (std::max (1, maxBlockSize)), 0.0f);
    yup::HalfbandOversamplerDesign design;
    design.filterType = yup::HalfbandFilterType::polyphaseIIR;
    os.prepare (sampleRate, maxPortChannels, maxBlockSize, design);
    latency = os.getLatencyInSamples();
    for (auto& r : dryRing)
        r.assign (static_cast<std::size_t> (latency + 1), 0.0f);
    for (auto* s : { &thresholdSmooth, &ratioSmooth, &harmonicsSmooth, &mixSmooth })
        s->prepare (sr, 20.0f);
    reset();
}

void VcaCompressor::reset() noexcept
{
    os.reset();
    for (auto& r : dryRing)
        std::fill (r.begin(), r.end(), 0.0f);
    scLow.fill (0.0);
    ringPos = 0;
    cvFast = cvSlow = 0.0;
    thresholdSmooth.reset (getParam (threshold));
    ratioSmooth.reset (getParam (ratio));
    harmonicsSmooth.reset (getParam (harmonics) * 0.01f);
    mixSmooth.reset (getParam (mix) * 0.01f);
}

void VcaCompressor::process (AudioPorts& audio, ControlPorts&, int n) noexcept
{
    const auto& in = *audio.inputs[0];
    auto& out = *audio.outputs[0];
    const int numCh = out.getNumChannels();
    const int inCh = in.getNumChannels();
    const auto& key = keyInput (audio);
    const int keyCh = key.getNumChannels();
    const int detCh = isKeyed (audio) ? keyCh : numCh;

    thresholdSmooth.setTarget (getParam (threshold));
    ratioSmooth.setTarget (getParam (ratio));
    harmonicsSmooth.setTarget (getParam (harmonics) * 0.01f);
    mixSmooth.setTarget (getParam (mix) * 0.01f);

    const double gSc = 1.0 - std::exp (-2.0 * 3.14159265358979323846 * static_cast<double> (getParam (scHpfHz)) / sr);
    const double alphaAtt = 1.0 - coeff (static_cast<double> (getParam (attackMs)), sr);
    const double alphaRelManual = 1.0 - coeff (static_cast<double> (getParam (releaseMs)), sr);
    const double alphaRelFast = 1.0 - coeff (75.0, sr), alphaRelSlow = 1.0 - coeff (1250.0, sr), alphaChargeSlow = 1.0 - coeff (180.0, sr);
    const double blend = static_cast<double> (getParam (autoRelease)) * 0.01;

    // Gain computer and ballistics at the base rate; the gained signal goes into the oversampler
    for (int i = 0; i < n; ++i)
    {
        double peakLevel = 0.0;
        for (int ch = 0; ch < detCh; ++ch)
        {
            const double x = static_cast<double> (key.channel (std::min (ch, keyCh - 1))[i]);
            auto& low = scLow[static_cast<std::size_t> (ch)];
            low += gSc * (x - low);
            peakLevel = std::max (peakLevel, std::abs (x - low));
        }
        const double t = static_cast<double> (thresholdSmooth.next());
        const double r = static_cast<double> (ratioSmooth.next());
        const double target = -staticGainDb (toDb (std::max (peakLevel, 1.0e-6)), t, r);

        if (target > cvFast)
            cvFast += alphaAtt * (target - cvFast);
        else
            cvFast += ((1.0 - blend) * alphaRelManual + blend * alphaRelFast) * (target - cvFast);
        cvSlow += (target > cvSlow ? alphaChargeSlow : alphaRelSlow) * (target - cvSlow);
        const double cv = (1.0 - blend) * cvFast + blend * std::max (cvFast, 0.68 * cvSlow);

        const double makeup = -0.48 * t * (1.0 - 1.0 / r);
        const auto gain = static_cast<float> (fromDb (makeup - cv));
        grBuffer[static_cast<std::size_t> (i)] = static_cast<float> (cv);
        cvBuffer[static_cast<std::size_t> (i)] = static_cast<float> (cv);
        for (int ch = 0; ch < numCh; ++ch)
            out.channel (ch)[i] = in.channel (std::min (ch, inCh - 1))[i] * gain;
    }

    // THAT 202 VCA harmonics, 2x oversampled
    os.upsample (out.channels(), numCh, n);
    float* osData[maxPortChannels] {};
    for (int ch = 0; ch < numCh; ++ch)
        osData[ch] = os.getOversampledChannelData (ch);
    for (int j = 0; j < 2 * n; ++j)
    {
        const double d = static_cast<double> (harmonicsSmooth.getCurrent());
        if (j % 2 == 1)
            harmonicsSmooth.next();
        if (d <= 0.0001)
            continue;
        const double mod = 1.0 + 0.04 * static_cast<double> (cvBuffer[static_cast<std::size_t> (j / 2)]);
        const double k2 = 0.045 * d * mod, k3 = 0.120 * d * mod;
        for (int ch = 0; ch < numCh; ++ch)
        {
            const double x = static_cast<double> (osData[ch][j]);
            osData[ch][j] = static_cast<float> (x + k2 * x * std::abs (x) - k3 * (x * x * x) / (1.0 + 0.4 * x * x));
        }
    }
    os.downsample (out.channels(), numCh, n);

    // Mix with the dry input, delayed by the oversampler's latency
    const int ringSize = latency + 1;
    for (int i = 0; i < n; ++i)
    {
        const float m = mixSmooth.next();
        const int readPos = (ringPos + 1) % ringSize;
        for (int ch = 0; ch < numCh; ++ch)
        {
            auto& rg = dryRing[static_cast<std::size_t> (ch)];
            rg[static_cast<std::size_t> (ringPos)] = in.channel (std::min (ch, inCh - 1))[i];
            const float dry = rg[static_cast<std::size_t> (readPos)];
            float* o = out.channel (ch);
            o[i] = dry + (o[i] - dry) * m;
        }
        ringPos = readPos;
    }
    publishGainReduction (audio, n);
}

} // namespace tubarig
