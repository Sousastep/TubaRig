// SPDX-License-Identifier: GPL-2.0-or-later
// Loudness (ITU-R BS.1770-4, EBU R128 / Tech 3341 / Tech 3342) and true peak.
#include "engine/analysis/mix/MixAnalysis.h"

#include <yup_dsp/yup_dsp.h>

#include <algorithm>
#include <numeric>

namespace tubarig::mix
{

namespace
{
double lufs (double power) { return power > 0.0 ? -0.691 + 10.0 * std::log10 (power) : -std::numeric_limits<double>::infinity(); }

double percentile (std::vector<double> v, double p)  // linear between ranks; v non-empty
{
    std::sort (v.begin(), v.end());
    const double r = p * static_cast<double> (v.size() - 1);
    const auto i = static_cast<std::size_t> (r);
    const double f = r - static_cast<double> (i);
    return i + 1 < v.size() ? v[i] * (1.0 - f) + v[i + 1] * f : v[i];
}
} // namespace

Loudness measureLoudness (const std::vector<const float*>& channels, std::size_t length, double sampleRate)
{
    Loudness out;
    const auto step = static_cast<std::size_t> (std::lround (sampleRate * 0.1));  // 100 ms
    if (channels.empty() || step == 0)
        return out;

    // K-weighted energy (summed over channels, each with weight 1: BS.1770 L/R/C) per 100 ms
    // step, and the unweighted energy alongside for the RMS
    const std::size_t steps = length / step;
    std::vector<double> kEnergy (steps, 0.0), rawEnergy (steps, 0.0);
    double peak = 0.0;
    for (const auto* channel : channels)
    {
        yup::LoudnessFilter k;
        k.prepare (sampleRate, 1);
        for (std::size_t i = 0; i < length; ++i)
        {
            const double x = static_cast<double> (channel[i]);
            const double y = static_cast<double> (k.processSample (channel[i]));
            peak = std::max (peak, std::abs (x));
            const auto s = i / step;
            if (s < steps)
            {
                kEnergy[s] += y * y;
                rawEnergy[s] += x * x;
            }
        }
    }
    out.samplePeakDbfs = peak > 0.0 ? 20.0 * std::log10 (peak) : nan;

    // Gating blocks: 400 ms (4 steps) every 100 ms; short-term: 3 s (30 steps) every 100 ms
    auto blockPower = [&] (const std::vector<double>& energy, std::size_t first, std::size_t count)
    {
        double e = 0.0;
        for (std::size_t s = first; s < first + count; ++s)
            e += energy[s];
        return e / static_cast<double> (count * step);
    };

    std::vector<double> mPower, sPower, mRaw;
    for (std::size_t s = 0; s + 4 <= steps; ++s)
    {
        mPower.push_back (blockPower (kEnergy, s, 4));
        mRaw.push_back (blockPower (rawEnergy, s, 4));
    }
    for (std::size_t s = 0; s + 30 <= steps; ++s)
        sPower.push_back (blockPower (kEnergy, s, 30));

    for (const double p : mPower)
        out.momentary.push_back (lufs (p) > -70.0 ? static_cast<float> (lufs (p)) : std::numeric_limits<float>::quiet_NaN());
    for (const double p : sPower)
        out.shortTerm.push_back (lufs (p) > -70.0 ? static_cast<float> (lufs (p)) : std::numeric_limits<float>::quiet_NaN());

    double mMax = -std::numeric_limits<double>::infinity(), sMax = mMax;
    for (const double p : mPower)
        mMax = std::max (mMax, lufs (p));
    for (const double p : sPower)
        sMax = std::max (sMax, lufs (p));
    out.momentaryMaxLufs = std::isfinite (mMax) ? mMax : nan;
    out.shortTermMaxLufs = std::isfinite (sMax) ? sMax : nan;

    // Integrated: absolute gate -70 LUFS, then relative gate 10 LU below the absolute-gated mean
    {
        double sum = 0.0;
        std::size_t n = 0;
        for (const double p : mPower)
            if (lufs (p) > -70.0)
            {
                sum += p;
                ++n;
            }
        if (n > 0)
        {
            const double relative = lufs (sum / static_cast<double> (n)) - 10.0;
            double gated = 0.0, raw = 0.0;
            std::size_t m = 0;
            for (std::size_t i = 0; i < mPower.size(); ++i)
                if (lufs (mPower[i]) > -70.0 && lufs (mPower[i]) > relative)
                {
                    gated += mPower[i];
                    raw += mRaw[i];
                    ++m;
                }
            if (m > 0)
            {
                out.integratedLufs = lufs (gated / static_cast<double> (m));
                // Unweighted: averaged over channels as the spectrum is (sine convention)
                const double meanSquare = raw / static_cast<double> (m) / static_cast<double> (channels.size());
                out.rmsDbfs = toDb (meanSquare) + 3.0103;
                if (std::isfinite (out.samplePeakDbfs) && meanSquare > 0.0)
                    out.crestDb = out.samplePeakDbfs - 10.0 * std::log10 (meanSquare);
            }
        }
    }

    // Loudness range (Tech 3342): short-term, absolute gate -70, relative gate -20 LU
    {
        double sum = 0.0;
        std::size_t n = 0;
        for (const double p : sPower)
            if (lufs (p) > -70.0)
            {
                sum += p;
                ++n;
            }
        if (n > 0)
        {
            const double relative = lufs (sum / static_cast<double> (n)) - 20.0;
            std::vector<double> gated;
            for (const double p : sPower)
                if (lufs (p) > -70.0 && lufs (p) > relative)
                    gated.push_back (lufs (p));
            if (! gated.empty())
                out.rangeLu = percentile (gated, 0.95) - percentile (gated, 0.10);
        }
    }

    out.truePeakDbtp = truePeakDb (channels, length, sampleRate);
    if (std::isfinite (out.truePeakDbtp) && std::isfinite (out.integratedLufs))
        out.plrDb = out.truePeakDbtp - out.integratedLufs;
    return out;
}

double truePeakDb (const std::vector<const float*>& channels, std::size_t length, double sampleRate)
{
    constexpr int block = 4096;
    yup::HalfbandOversampler<float, 4> os;
    os.prepare (sampleRate, 1, block);
    std::vector<float> chunk (block, 0.0f);
    double peak = 0.0;
    for (const auto* channel : channels)
    {
        os.reset();
        // The signal, then the filters' latency of silence so its last samples come out
        const std::size_t total = length + static_cast<std::size_t> (os.getLatencyInSamples()) + 64;
        for (std::size_t pos = 0; pos < total; pos += block)
        {
            const auto n = std::min<std::size_t> (block, total - pos);
            for (std::size_t i = 0; i < n; ++i)
                chunk[i] = pos + i < length ? channel[pos + i] : 0.0f;
            const float* in = chunk.data();
            os.upsample (&in, 1, static_cast<int> (n));
            const float* up = os.getOversampledChannelData (0);
            for (std::size_t i = 0; i < n * 4; ++i)
                peak = std::max (peak, static_cast<double> (std::abs (up[i])));
        }
    }
    return peak > 0.0 ? 20.0 * std::log10 (peak) : nan;
}

} // namespace tubarig::mix
