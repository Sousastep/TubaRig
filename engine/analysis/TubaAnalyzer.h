// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/analysis/TubaPitchTracker.h"
#include "engine/core/Analysis.h"

namespace tubarig
{

/** Fills an AnalysisContext from the tuba's raw input, sample by sample:
    - pitch and confidence: TubaPitchTracker (tuba_freq_tracker_v3);
    - envelope: full-wave peak follower, 5 ms attack / 250 ms release (the defaults of
      ai_tuba_env/peak_ar_follower, rated 4), after a 10 Hz DC blocker;
    - isPlaying: the tracker's 5 ms level above its gate (-48 dBFS); off once it has stayed
      6 dB below the gate for 100 ms;
    - onset: a note attack, when a fast peak follower (2 ms / 100 ms) jumps 9 dB above an
      80 ms average of itself (in dB) and is 15 dB above the gate (the valve or tongue click
      ~100 ms before the tone stays below that); re-armed once the jump has settled, at most
      every 60 ms. Re-tongued notes inside a phrase (a dip of < 9 dB) give no onset.

    prepare() on a non-audio thread; process() is real-time safe. */
class TubaAnalyzer
{
public:
    void prepare (double sampleRate);
    void reset() noexcept;

    /** One block of input (nullptr = silence). */
    void process (const float* input, int numSamples) noexcept;

    const AnalysisContext& getContext() const noexcept { return context; }
    const TubaPitchTracker& getTracker() const noexcept { return tracker; }

    // Tuning, from tuba_recs/ (tests/AnalysisTests.cpp)
    static constexpr double onsetRiseDb = 9.0, onsetSettleDb = 3.0, onsetAverageMs = 80.0, onsetLockoutMs = 60.0;
    static constexpr double onsetAttackMs = 2.0, onsetReleaseMs = 100.0;
    static constexpr double onsetAboveGateDb = 15.0;  // ignores the valve/tongue click before the tone
    static constexpr double playingHangMs = 100.0, playingOffBelowGateDb = 6.0;

private:
    TubaPitchTracker tracker;
    AnalysisContext context;
    double dcCoeff = 0.0, dcX = 0.0, dcY = 0.0;
    double attackCoeff = 0.0, releaseCoeff = 0.0, peak = 0.0;
    double averageCoeff = 0.0, averageDb = -120.0, fast = 0.0, fastAttack = 0.0, fastRelease = 0.0;
    bool armed = true, prepared = false;
    int lockout = 0, lockoutLength = 1, quiet = 0, hangLength = 1;
};

} // namespace tubarig
