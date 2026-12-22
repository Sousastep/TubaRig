// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/graph/Engine.h"

#include <map>
#include <string>
#include <vector>

namespace tubarig
{

/** The one reader of every block's MeterSlot (take() has a single consumer), shared by the
    Rig editor's box meters and the Gain Strip (PLAN_APPENDIX §A6). Main thread, 60 Hz.
    While the engine's power is off the readings freeze. */
class MeterBank
{
public:
    struct Meter
    {
        EffectNodePtr node;
        int latency = 0;
        float inPeak = 0.0f, outPeak = 0.0f;  // fast decay, for bars
        // The block's level for the Gain Strip: its output (its input if it has no output port)
        float levelRms = 0.0f;   // smoothed
        float levelHold = 0.0f;  // 1.5 s peak hold
        double holdUntil = 0.0;
        float grShare = -1.0f;  // dynamics blocks: gain reduction, 0..1 of the meter (24 dB, a Gate's range); -1 = none
        bool modulator = false;  // output 0 is a mod port, or a VFX Send: readings unsmoothed, never latched
        bool clipped = false;  // the slots' >= 0 dBFS latch
        bool hot = false;      // out peak > -1 dBFS, latched until clearLatches()
    };

    explicit MeterBank (Engine& e)
        : engine (e)
    {
    }

    /** Reads the slots once per frame; decays and smoothing follow the time since the last
        frame, so they look the same at any display rate. */
    void update (double elapsedSeconds);

    /** In signal order (the compiled plan's order). */
    const std::vector<std::string>& getOrder() const noexcept { return order; }
    const Meter* find (const std::string& id) const;

    void clearLatches();

private:
    Engine& engine;
    std::map<std::string, Meter> meters;
    std::vector<std::string> order;
};

} // namespace tubarig
