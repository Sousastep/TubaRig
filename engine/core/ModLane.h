// SPDX-License-Identifier: GPL-2.0-or-later
// A modulation signal recorded beside the audio by the blocks that hold time (Stutter, the
// Loopers; PLAN_VFX §4), so a light can follow the wobble that was recorded.
#pragma once

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <vector>

namespace tubarig
{

/** The lane's memory, allocated only once a cord feeds the block's `mod` inlet
    (EffectNode::prepareInput), which can be while the audio runs. It starts at 0 and stays
    until the next prepare(), so unwiring the inlet records 0 over it: a loop recorded unwired
    never plays an older loop's modulation. */
class ModLane
{
public:
    /** Non-audio thread, not running: the size it will have; keeps it allocated (cleared) if it was. */
    void prepare (std::size_t numSamples)
    {
        size = numSamples;
        const bool wired = data.load (std::memory_order_relaxed) != nullptr;
        data.store (nullptr, std::memory_order_relaxed);
        storage = {};
        if (wired)
            allocate();
    }

    /** Non-audio thread, any time after prepare(). */
    void allocate()
    {
        if (data.load (std::memory_order_relaxed) != nullptr || size == 0)
            return;
        storage.assign (size, 0.0f);
        data.store (storage.data(), std::memory_order_release);
    }

    /** Audio thread: the samples, or null while nothing was ever wired. */
    float* get() const noexcept { return data.load (std::memory_order_acquire); }

private:
    std::vector<float> storage;
    std::size_t size = 0;
    std::atomic<float*> data { nullptr };
};

/** The lane's range. */
inline float clampMod (float v) noexcept { return std::clamp (v, 0.0f, 1.0f); }

} // namespace tubarig
