// SPDX-License-Identifier: GPL-2.0-or-later
// Fundamental: written for TubaRig. Its phase lock follows tuba_freq_tracker_v3
// (sousa_fx_generator, the human's own work), section 5, with the changes in PhaseLock.h.
#pragma once

#include "engine/core/EffectNode.h"
#include "engine/dsp/PhaseLock.h"

namespace tubarig
{

/** Fundamental: brings the played note's fundamental up to a level by adding a sine at the
    same pitch, in phase with the one already there. For a close-miked tuba, whose fundamental
    drops ~34 dB from F3 to C#1.

    The pitch is the engine's (or the pitch inlet's); the phase and level of the fundamental
    are measured on this block's own input, so it adds up wherever it stands: every filter
    before it turns the phase, differently for each note. Put it in line, where the sound to
    fill is, not on a parallel branch.

    The sine's level is what is missing, Target - measured. It rises over Speed and falls in
    10 ms (so a wobble's peaks are never pushed over Target, whatever Speed), and is never
    - more than Max boost over the measured fundamental (so silence stays silent, whatever
      the player does: a muted bassline adds nothing), or
    - louder than the input itself (5 / 60 ms peak envelope): the sine ends with the note.
    Follow lowers Target for soft playing. Under Lowest note the sine fades out (over 3
    semitones), and with isPlaying (20 ms). It never turns a loud fundamental down. The sine
    is the same on both channels; without a pitch the input passes bit for bit. No latency. */
class FundamentalBlock final : public EffectNode
{
public:
    enum Param { targetDb, maxBoostDb, follow, speedMs, lowestHz };

    static constexpr double fullPlayingDb = -18.0;  // Follow: playing this loud (peak) gets all of Target

    BlockInfo info() const override;
    void prepare (double sampleRate, int maxBlockSize) override;
    void process (AudioPorts& audio, ControlPorts& control, int numSamples) noexcept override;
    void reset() noexcept override;

private:
    double sr = 48000.0;
    PhaseLock lock;
    LinearSmoother target, boost;
    double level = 0.0, env = 0.0, gain = 0.0, gate = 0.0;
    double attack = 0.0, release = 0.0, fall = 0.0, gateStep = 0.0;
};

} // namespace tubarig
