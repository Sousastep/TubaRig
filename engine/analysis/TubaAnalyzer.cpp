// SPDX-License-Identifier: GPL-2.0-or-later
#include "TubaAnalyzer.h"

#include <algorithm>
#include <cmath>

namespace tubarig
{

namespace
{
double onePole (double ms, double sampleRate) { return 1.0 - std::exp (-1.0 / (ms * 0.001 * sampleRate)); }
} // namespace

void TubaAnalyzer::prepare (double sampleRate)
{
    tracker.prepare (sampleRate);
    dcCoeff = std::exp (-2.0 * 3.14159265358979323846 * 10.0 / sampleRate);
    attackCoeff = onePole (5.0, sampleRate);
    releaseCoeff = onePole (250.0, sampleRate);
    averageCoeff = onePole (onsetAverageMs, sampleRate);
    fastAttack = onePole (onsetAttackMs, sampleRate);
    fastRelease = onePole (onsetReleaseMs, sampleRate);
    lockoutLength = std::max (1, static_cast<int> (onsetLockoutMs * 0.001 * sampleRate));
    hangLength = std::max (1, static_cast<int> (playingHangMs * 0.001 * sampleRate));
    reset();
    prepared = true;
}

void TubaAnalyzer::reset() noexcept
{
    tracker.reset();
    context = {};
    dcX = dcY = peak = fast = 0.0;
    averageDb = -120.0;
    armed = true;
    lockout = quiet = 0;
}

void TubaAnalyzer::process (const float* input, int n) noexcept
{
    context.onset = -1;
    if (! prepared)
        return;
    const double gate = tracker.getSettings().gateDb;
    for (int i = 0; i < n; ++i)
    {
        const double x = input != nullptr ? static_cast<double> (input[i]) : 0.0;
        tracker.tick (x);

        // Envelope: DC blocker, then a full-wave peak follower
        dcY = x - dcX + dcCoeff * dcY;
        dcX = x;
        const double rect = std::abs (dcY);
        peak += (rect - peak) * (rect > peak ? attackCoeff : releaseCoeff);

        // Playing: the tracker's level against its gate, with hysteresis and hang time
        const double level = tracker.getLevelDb();
        if (level > gate)
        {
            context.isPlaying = true;
            quiet = 0;
        }
        else if (level >= gate - playingOffBelowGateDb)
            quiet = 0;
        else if (context.isPlaying && ++quiet >= hangLength)
            context.isPlaying = false;

        // Onset: a fast peak follower (no ripple on pedal notes) jumps above its own slow
        // average, in dB
        fast += (rect - fast) * (rect > fast ? fastAttack : fastRelease);
        const double fastDb = 20.0 * std::log10 (fast + 1.0e-12);
        const double rise = fastDb - averageDb;
        averageDb += (std::max (fastDb, -120.0) - averageDb) * averageCoeff;
        if (lockout > 0)
            --lockout;
        if (armed && lockout == 0 && rise > onsetRiseDb && fastDb > gate + onsetAboveGateDb)
        {
            if (context.onset < 0)
                context.onset = i;
            armed = false;
            lockout = lockoutLength;
        }
        else if (! armed && rise < onsetSettleDb)
            armed = true;
    }
    context.pitchHz = static_cast<float> (tracker.getPitchHz());
    context.confidence = static_cast<float> (tracker.getConfidence());
    context.envelope = static_cast<float> (peak);
}

} // namespace tubarig
