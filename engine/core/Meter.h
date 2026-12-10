// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <atomic>
#include <cmath>

namespace tubarig
{

/** One meter point (PLAN_APPENDIX.md §A6). The audio thread accumulates peak and
    sum of squares each block; the UI takes them at 30–60 Hz. Lock-free. */
class MeterSlot
{
public:
    struct Reading
    {
        float peak = 0.0f;
        float rms = 0.0f;
        float last = 0.0f;     // channel 0's last sample (a modulator's current value)
        bool fresh = false;    // any samples since the previous take()
        bool clipped = false;  // latched until clearClip()
    };

    /** Audio thread. */
    void add (const float* const* channels, int numChannels, int n) noexcept
    {
        float peak = 0.0f;
        double sumSq = 0.0;
        for (int ch = 0; ch < numChannels; ++ch)
        {
            const float* d = channels[ch];
            for (int i = 0; i < n; ++i)
            {
                const float a = std::abs (d[i]);
                peak = a > peak ? a : peak;
                sumSq += static_cast<double> (d[i]) * static_cast<double> (d[i]);
            }
        }

        auto p = peakSince.load (std::memory_order_relaxed);
        while (peak > p && ! peakSince.compare_exchange_weak (p, peak, std::memory_order_relaxed)) {}

        auto s = sumSqSince.load (std::memory_order_relaxed);
        while (! sumSqSince.compare_exchange_weak (s, s + sumSq, std::memory_order_relaxed)) {}
        samplesSince.fetch_add (static_cast<unsigned> (n * numChannels), std::memory_order_relaxed);
        if (numChannels > 0 && n > 0)
            lastSample.store (channels[0][n - 1], std::memory_order_relaxed);

        if (peak >= 1.0f)
            clip.store (true, std::memory_order_relaxed);
    }

    /** UI thread: reading since the last take(). */
    Reading take() noexcept
    {
        Reading r;
        r.peak = peakSince.exchange (0.0f, std::memory_order_relaxed);
        const auto sumSq = sumSqSince.exchange (0.0, std::memory_order_relaxed);
        const auto count = samplesSince.exchange (0, std::memory_order_relaxed);
        r.rms = count > 0 ? static_cast<float> (std::sqrt (sumSq / count)) : 0.0f;
        r.last = lastSample.load (std::memory_order_relaxed);
        r.fresh = count > 0;
        r.clipped = clip.load (std::memory_order_relaxed);
        return r;
    }

    void clearClip() noexcept { clip.store (false, std::memory_order_relaxed); }

private:
    std::atomic<float> peakSince { 0.0f };
    std::atomic<double> sumSqSince { 0.0 };
    std::atomic<unsigned> samplesSince { 0 };
    std::atomic<float> lastSample { 0.0f };
    std::atomic<bool> clip { false };
};

} // namespace tubarig
