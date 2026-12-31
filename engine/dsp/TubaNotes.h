// SPDX-License-Identifier: GPL-2.0-or-later
// The tuba as MIDI notes: which note an instrument plugin plays (the Plugin block).
#pragma once

#include "engine/core/Analysis.h"

#include <algorithm>
#include <cmath>

namespace tubarig
{

/** One note at a time from the pitch tracker. The tracker holds the last note's pitch between
    notes and glides through others on its way to a new one, so a note counts only once the pitch
    has stayed in place for a moment; vibrato (up to 0.65 semitone) doesn't change it. An attack on
    the same note plays it again. The times are tuned on the two recordings in tests/fixtures
    (TubaNotes.PlaysTheRecordedNotes). Real-time safe. */
class TubaNotes
{
public:
    static constexpr double holdMs = 25.0;
    static constexpr float minConfidence = 0.7f;
    static constexpr double stay = 0.65, drift = 0.3;  // semitones

    void prepare (double sampleRate) noexcept
    {
        hold = static_cast<int> (holdMs * 0.001 * sampleRate);
        reset();
    }

    void reset() noexcept
    {
        note = -1;
        stable = 0;
        attacked = playing = false;
    }

    /** What happened in this block: the note that ends, then the one that starts (-1 = none). */
    struct Change
    {
        int off = -1, on = -1, velocity = 0;
    };

    Change process (const AnalysisContext& a, int n) noexcept
    {
        Change c;
        if (! a.isPlaying)
        {
            c.off = note;
            reset();
            return c;
        }
        if (! playing || a.onset >= 0)
        {
            attacked = true;
            stable = 0;
        }
        playing = true;
        if (a.confidence < minConfidence || a.pitchHz <= 0.0f)
        {
            stable = 0;
            return c;
        }
        const double pitch = 69.0 + 12.0 * std::log2 (static_cast<double> (a.pitchHz) / 440.0);
        if (note >= 0 && ! attacked && std::abs (pitch - note) < stay)
        {
            stable = 0;
            return c;
        }
        if (stable == 0 || std::abs (pitch - steady) > drift)
        {
            steady = pitch;  // still on its way
            stable = 0;
        }
        stable += n;
        const int nearest = note >= 0 && std::abs (pitch - note) < stay ? note : static_cast<int> (std::lround (pitch));
        if (stable < hold || nearest < 0 || nearest > 127)
            return c;
        c.off = note;
        c.on = note = nearest;
        c.velocity = velocityOf (a.envelope);
        attacked = false;
        return c;
    }

    /** -48 dBFS (where the tuba starts to count as playing) and below: 1; 0 dBFS: 127. */
    static int velocityOf (float level) noexcept
    {
        const double db = 20.0 * std::log10 (std::max (1.0e-6, static_cast<double> (level)));
        return std::clamp (static_cast<int> (std::lround (127.0 * (db + 48.0) / 48.0)), 1, 127);
    }

private:
    int hold = 960, note = -1, stable = 0;
    double steady = 0.0;
    bool attacked = false, playing = false;
};

} // namespace tubarig
