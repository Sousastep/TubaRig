// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace tubarig
{

/** Round-trip latency through a loopback cable, for the app (LatencyProbe) and the player. Sends
    a single-sample impulse on output 1 every 400 ms and finds it on input 1. The measured value
    is impulse-out to impulse-in, in samples, as Max's latency test does. */
class LoopbackProbe
{
public:
    static constexpr int maxMeasurements = 16;

    int getNumMeasurements() const noexcept { return count.load (std::memory_order_acquire); }
    int getMeasurement (int i) const noexcept { return results[static_cast<std::size_t> (i)]; }
    float getLastPeak() const noexcept { return lastPeak.load (std::memory_order_relaxed); }

    /** Before audio starts. */
    void prepare (double sampleRate) noexcept
    {
        period = static_cast<int> (sampleRate * 0.4);
        sampleClock = 0;
        emittedAt = -1;
        nextEmit = period;  // let the device settle first
    }

    /** Audio thread. Null channels are skipped. */
    void process (const float* const* ins, int numIns, float* const* outs, int numOuts, int numSamples) noexcept
    {
        for (int ch = 0; ch < numOuts; ++ch)
            if (outs[ch] != nullptr)
                std::memset (outs[ch], 0, sizeof (float) * static_cast<std::size_t> (numSamples));

        const float* in = numIns > 0 ? ins[0] : nullptr;
        float* out = numOuts > 0 ? outs[0] : nullptr;
        for (int i = 0; i < numSamples; ++i)
        {
            const auto now = sampleClock + i;
            if (in != nullptr && emittedAt >= 0)
            {
                const auto level = std::abs (in[i]);
                if (level > detectThreshold)
                {
                    lastPeak.store (level, std::memory_order_relaxed);
                    const auto n = count.load (std::memory_order_relaxed);
                    if (n < maxMeasurements)
                    {
                        results[static_cast<std::size_t> (n)] = static_cast<int> (now - emittedAt);
                        count.store (n + 1, std::memory_order_release);
                    }
                    emittedAt = -1;
                }
                else if (now - emittedAt > period / 2)
                {
                    emittedAt = -1;  // missed: give up on this impulse
                }
            }
            if (now == nextEmit && out != nullptr)
            {
                out[i] = impulseLevel;
                emittedAt = now;
                nextEmit += period;
            }
        }
        sampleClock += numSamples;
    }

private:
    static constexpr float impulseLevel = 0.5f, detectThreshold = 0.05f;

    // audio thread
    std::int64_t sampleClock = 0, emittedAt = -1, nextEmit = 0;
    int period = 19200;

    std::array<int, maxMeasurements> results {};
    std::atomic<int> count { 0 };
    std::atomic<float> lastPeak { 0.0f };
};

} // namespace tubarig
