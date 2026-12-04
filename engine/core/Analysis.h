// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

namespace tubarig
{

/** The engine-wide analysis of the tuba (PLAN_EFFECTS §6): computed once per audio block
    from the Input block's device channel, before the rig runs, and handed to every block in
    ControlPorts::analysis. Tempo and beat phase join it in the Tempo milestone. */
struct AnalysisContext
{
    float pitchHz = 0.0f;     // tracked fundamental, held between notes; 0 until the first note
    float confidence = 0.0f;  // periodicity 0..1 (0 while below the gate)
    float envelope = 0.0f;    // peak follower of the input, linear amplitude (5 ms attack, 250 ms release)
    bool isPlaying = false;   // level above the gate, with hysteresis and hang time
    int onset = -1;           // sample offset of a note attack within this block, else -1
};

/** No analysis (a node run outside the engine, e.g. by a test). */
inline constexpr AnalysisContext noAnalysis {};

} // namespace tubarig
