// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/core/EffectNode.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace tubarig
{

class CompensationDelay;

/** Samples since a transition started. Advanced only by the audio thread; read anywhere. */
struct SwapClock
{
    std::atomic<std::int64_t> elapsed { 0 };

    std::int64_t now() const noexcept { return elapsed.load (std::memory_order_relaxed); }
    void advance (int n) noexcept { elapsed.store (now() + n, std::memory_order_relaxed); }
};

/** Fade curves, all on a raised-cosine time base s = (1 - cos (pi t)) / 2, so they start
    and end with zero slope (no corner for the click detector, or the ear, to catch).
    equalPower: sin/cos of s (for uncorrelated old/new signals); unitySum: s and 1 - s
    (old and new dry signals are the same, so they sum back to unity). */
enum class FadeShape { equalPowerIn, equalPowerOut, unitySumIn, unitySumOut };

/** A fade on one step or cord of a RenderPlan, timed by a SwapClock (PLAN_APPENDIX §A2). */
struct SwapEnvelope
{
    FadeShape shape = FadeShape::equalPowerIn;
    int length = 1;  // samples
    const SwapClock* clock = nullptr;

    bool active() const noexcept { return clock != nullptr; }
    bool fadesIn() const noexcept { return shape == FadeShape::equalPowerIn || shape == FadeShape::unitySumIn; }
    bool done() const noexcept { return clock->now() >= length; }

    /** Gain once the fade is over: 1 for fade-ins, 0 for fade-outs. */
    float finalGain() const noexcept { return fadesIn() ? 1.0f : 0.0f; }

    /** Gains for the next n samples (from the clock's current position). */
    void fill (float* gains, int n) const noexcept
    {
        const std::int64_t start = clock->now();
        const double inv = 1.0 / static_cast<double> (length);
        for (int i = 0; i < n; ++i)
        {
            const double t = std::min (1.0, static_cast<double> (start + i) * inv);
            const double s = 0.5 - 0.5 * std::cos (2.0 * halfPi * t);
            double g = 0.0;
            switch (shape)
            {
                case FadeShape::equalPowerIn:  g = std::sin (halfPi * s); break;
                case FadeShape::equalPowerOut: g = std::cos (halfPi * s); break;
                case FadeShape::unitySumIn:    g = s; break;
                case FadeShape::unitySumOut:   g = 1.0 - s; break;
            }
            gains[i] = static_cast<float> (g);
        }
    }

    static constexpr double halfPi = 1.5707963267948966;
};

/** Fade timings per tail policy (PLAN.md §6). */
struct SwapTimes
{
    static constexpr double crossfadeMs = 30.0;     // equal-power
    static constexpr double instantMs = 5.0;        // a short equal-power crossfade, so gains never jump
    static constexpr double ringOutInputMs = 20.0;  // unity-sum: the dry parts of old and new add back to 1
    static constexpr double retireFadeMs = 500.0;   // at the time cap
    static constexpr double quietFadeMs = 20.0;     // once below -80 dBFS (no step to zero)
    static constexpr double silenceHoldMs = 100.0;
    static constexpr double hardCapSeconds = 12.0;
    static constexpr float silenceMeanSquare = 1.0e-8f;  // -80 dBFS RMS
};

/** An outgoing node that keeps running after a swap or delete until its tail policy
    lets it go. Created by RigCompiler, carried from plan to plan until finished.
    Links to live blocks name them by id; each compile wires them to whatever has that id
    now (the replacement after a variant swap). Links between ghosts that went out together
    point at each other, keeping the old wiring. */
struct Ghost
{
    /** peer: the node at the other end went out in the same compile, so the old wiring
        between the two ghosts is kept (a rewire crossfades old subgraph -> new subgraph). */
    /** delay: the old cord's compensation delay, history and all. The ghost keeps it, so its
        input doesn't jump in time when it goes out (the new cord gets a fresh one). */
    struct InLink { std::string fromId; int fromPort = 0, toPort = 0; std::weak_ptr<Ghost> peer; bool hasPeer = false;
                    std::shared_ptr<CompensationDelay> delay; };
    struct OutLink { int fromPort = 0; std::string toId; int toPort = 0; std::weak_ptr<Ghost> peer; bool hasPeer = false;
                     std::shared_ptr<CompensationDelay> delay;
                     bool followed = false;  // its target went away later: stays with that ghost, never a new block of that id
    };

    EffectNodePtr node;
    std::string id;
    TailPolicy policy = TailPolicy::crossfade;
    std::vector<InLink> inputs;
    std::vector<OutLink> outputs;

    SwapClock clock;
    SwapEnvelope inEnv, outEnv;  // inactive unless the policy uses them
    std::int64_t capAt = 0;      // ringOut: start the retire fade here
    bool capPending = false;     // ringOut: capAt is set from the tail estimate on the first afterProcess
    double capSampleRate = 48000.0;
    int retireFadeLength = 1, quietFadeLength = 1, silenceHold = 1;

    // Audio thread only
    std::int64_t retireFadeStart = -1;
    int fadeLength = 1;
    int silentSamples = 0;

    std::atomic<bool> finished { false };

    /** Audio thread, after the node ran and its envelopes were applied. */
    void afterProcess (ChannelBuffer* const* outs, int numOuts, int n) noexcept
    {
        if (capPending)
        {
            capPending = false;
            const double capSeconds = std::min (static_cast<double> (node->tailEstimateSeconds()) * 1.5, SwapTimes::hardCapSeconds);
            capAt = std::max<std::int64_t> (inEnv.length, static_cast<std::int64_t> (capSeconds * capSampleRate));
        }
        const std::int64_t t0 = clock.now();
        double sum = 0.0;
        int count = 0;
        const int numHeard = node->getInfo().modLane ? 2 : numOuts;  // a modulation lane isn't sound
        for (int p = 0; p < numOuts; ++p)
        {
            auto& b = *outs[p];
            for (int ch = 0; ch < b.getNumChannels(); ++ch)
            {
                float* x = b.channel (ch);
                for (int i = 0; i < n; ++i)
                {
                    if (retireFadeStart >= 0)
                    {
                        const double u = std::min (1.0, static_cast<double> (t0 + i - retireFadeStart) / static_cast<double> (fadeLength));
                        x[i] *= static_cast<float> (0.5 + 0.5 * std::cos (2.0 * SwapEnvelope::halfPi * u));
                    }
                    if (p < numHeard)
                        sum += static_cast<double> (x[i]) * static_cast<double> (x[i]);
                }
                count += p < numHeard ? n : 0;
            }
        }

        const std::int64_t t1 = t0 + n;
        clock.advance (n);

        if (policy != TailPolicy::ringOut)
        {
            if (! outEnv.active() || t1 >= outEnv.length)
                finished.store (true, std::memory_order_relaxed);
            return;
        }

        const bool quiet = count == 0 || sum / static_cast<double> (count) < static_cast<double> (SwapTimes::silenceMeanSquare);
        silentSamples = quiet ? silentSamples + n : 0;

        const bool inputGone = ! inEnv.active() || t1 >= inEnv.length;
        if (retireFadeStart < 0 && ((inputGone && silentSamples >= silenceHold) || t1 >= capAt))
        {
            retireFadeStart = t1;
            fadeLength = t1 >= capAt ? retireFadeLength : quietFadeLength;
        }
        else if (retireFadeStart >= 0 && t1 >= retireFadeStart + fadeLength)
        {
            finished.store (true, std::memory_order_relaxed);
        }
    }
};

using GhostPtr = std::shared_ptr<Ghost>;

} // namespace tubarig
