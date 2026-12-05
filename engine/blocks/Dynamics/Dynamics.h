// SPDX-License-Identifier: GPL-2.0-or-later
// Shared pieces of the Dynamics blocks (PLAN_EFFECTS 7d-7e).
#pragma once

#include "engine/core/EffectNode.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <vector>

namespace tubarig
{

/** Base of the Dynamics blocks: audio in, audio out, and a `gr` mod outlet carrying the gain
    reduction (0..1 over 0..24 dB), plus the UI's GR meter (takeGainReductionDb()).
    Detection is stereo-linked in every block (PLAN_EFFECTS §4 Dynamics): one gain for both
    channels, so the image never shifts. A block fills grBuffer (dB, >= 0) per sample in
    process() and calls publishGainReduction() at the end. */
class DynamicsBlock : public EffectNode
{
public:
    static constexpr float grModRangeDb = 24.0f;

    float takeGainReductionDb() noexcept override { return shownGr.exchange (0.0f, std::memory_order_relaxed); }

protected:
    static PortSpec grOutlet() { return PortSpec::modulation ("gr"); }

    void allocateGainReduction (int maxBlockSize) { grBuffer.assign (static_cast<std::size_t> (std::max (1, maxBlockSize)), 0.0f); }

    void publishGainReduction (AudioPorts& audio, int n) noexcept
    {
        float peak = 0.0f;
        float* mod = audio.numOutputs > 1 ? audio.outputs[1]->channel (0) : nullptr;
        for (int i = 0; i < n; ++i)
        {
            const float gr = std::max (0.0f, grBuffer[static_cast<std::size_t> (i)]);
            peak = std::max (peak, gr);
            if (mod != nullptr)
                mod[i] = std::min (1.0f, gr / grModRangeDb);
        }
        showGainReduction (peak);
    }

    /** For the meter only (a block that writes its own mod outlet, like the Gate). */
    void showGainReduction (float peakDb) noexcept
    {
        if (peakDb > shownGr.load (std::memory_order_relaxed))
            shownGr.store (peakDb, std::memory_order_relaxed);
    }

    /** Limiters' and clippers' reduction can jump within a sample; the `gr` outlet is a
        control signal, so it follows the reduction with a 1 ms attack and 50 ms release
        (conformance: a mod outlet moves at most 0.05 a sample). Runs over grBuffer in place. */
    void prepareGainReductionFollower (double sampleRate) noexcept
    {
        grAttack = 1.0 - std::exp (-1.0 / (0.001 * sampleRate));
        grRelease = 1.0 - std::exp (-1.0 / (0.05 * sampleRate));
        grFollow = 0.0;
    }
    void followGainReduction (int n) noexcept
    {
        for (int i = 0; i < n; ++i)
        {
            auto& g = grBuffer[static_cast<std::size_t> (i)];
            const double x = static_cast<double> (g);
            grFollow += (x > grFollow ? grAttack : grRelease) * (x - grFollow);
            g = static_cast<float> (grFollow);
        }
    }

    std::vector<float> grBuffer;
    double grFollow = 0.0, grAttack = 1.0, grRelease = 1.0;

private:
    std::atomic<float> shownGr { 0.0f };
};

namespace dynamics
{
inline double toDb (double x) noexcept { return 20.0 * std::log10 (std::max (x, 1.0e-9)); }
inline double fromDb (double db) noexcept { return std::pow (10.0, 0.05 * db); }
inline double coeff (double ms, double sampleRate) noexcept { return ms <= 0.0 ? 0.0 : std::exp (-1000.0 / (ms * sampleRate)); }

/** Static gain in dB (<= 0) of a downward compressor with a soft knee of width `knee` dB
    centred on the threshold (Giannoulis, Massberg & Reiss, JAES 2012, eq. 4). ratio >= 100
    counts as infinity. */
inline double compressGainDb (double x, double threshold, double ratio, double knee) noexcept
{
    const double slope = ratio >= 100.0 ? -1.0 : 1.0 / std::max (1.0, ratio) - 1.0;
    const double over = x - threshold;
    if (2.0 * over < -knee)
        return 0.0;
    if (knee > 0.0 && 2.0 * std::abs (over) <= knee)
    {
        const double u = over + 0.5 * knee;
        return slope * u * u / (2.0 * knee);
    }
    return slope * over;
}

/** Upward expansion above the threshold (Ableton's Expand: at 1:2 each dB over gives two
    out): the same knee, slope ratio - 1, capped at +maxDb. */
inline double expandGainDb (double x, double threshold, double ratio, double knee, double maxDb) noexcept
{
    const double slope = std::clamp (ratio, 1.0, 100.0) - 1.0;
    const double over = x - threshold;
    double g = 0.0;
    if (2.0 * over < -knee)
        g = 0.0;
    else if (knee > 0.0 && 2.0 * std::abs (over) <= knee)
        g = slope * (over + 0.5 * knee) * (over + 0.5 * knee) / (2.0 * knee);
    else
        g = slope * over;
    return std::min (g, maxDb);
}
} // namespace dynamics

} // namespace tubarig
