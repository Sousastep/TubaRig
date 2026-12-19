// SPDX-License-Identifier: GPL-2.0-or-later
// LFO JB (port of the human's JB_LFO + LFO_PLL): wave shaper and beat alignment, instant
// subdivision lock, Accel and the re-lock loop, phase and flip, swing, the output stage.
#include "NodeRunner.h"
#include "engine/blocks/Modulators/JbLfoBlock.h"

#include <gtest/gtest.h>

#include <cmath>
#include <memory>
#include <vector>

using namespace tubarig;
using tubarig::test::NodeRunner;

namespace
{
using J = JbLfoBlock;

double beatAt (std::size_t s, double bpm, double sr) { return static_cast<double> (s) * bpm / (60.0 * sr); }

/** The locked wave at sample s: the grid phase of a subdivision `L` beats long (+ offset). */
double gridWave (std::size_t s, double L, double bpm, double sr, double offset = 0.0, double shape = 0.0, double ts = 0.0, double pw = 0.0)
{
    return J::evalWave (tempo::frac (beatAt (s, bpm, sr) / L + offset), shape, ts, pw);
}

std::vector<float> silence (double seconds, double sr) { return std::vector<float> (static_cast<std::size_t> (seconds * sr)); }

float maxStep (const std::vector<float>& v, std::size_t from, std::size_t to)
{
    float m = 0.0f;
    for (std::size_t i = std::max<std::size_t> (from, 1); i < std::min (to, v.size()); ++i)
        m = std::max (m, std::abs (v[i] - v[i - 1]));
    return m;
}

J& jb (NodeRunner& r) { return dynamic_cast<J&> (r.getNode()); }

/** Rising crossings of 0.5 (interpolated), from sample `from`. */
std::vector<double> risingCrossings (const std::vector<float>& v, std::size_t from)
{
    std::vector<double> c;
    for (std::size_t i = std::max<std::size_t> (from, 1); i < v.size(); ++i)
        if (v[i - 1] < 0.5f && v[i] >= 0.5f)
            c.push_back (static_cast<double> (i - 1) + (0.5 - static_cast<double> (v[i - 1])) / static_cast<double> (v[i] - v[i - 1]));
    return c;
}
} // namespace

//==============================================================================
TEST (JbLfo, WaveShapesAndBeatAlignment)
{
    const auto peakPhase = [] (double s)
    {
        double best = 0.0, bestY = -1.0;
        for (int k = 0; k < 100000; ++k)
        {
            const double p = k / 100000.0;
            const double y = J::evalWave (p, s, 0.0, 0.0);
            if (y > bestY)
                bestY = y, best = p;
        }
        return best;
    };
    // Triangle family: the beat on the rising edge at 2/3, peaks where the spec puts them
    EXPECT_NEAR (J::evalWave (0.0, -1.0, 0.0, 0.0), 2.0 / 3.0, 1e-9);
    EXPECT_NEAR (peakPhase (-1.0), 0.05 / 3.0, 1e-4);
    EXPECT_NEAR (J::evalWave (0.0, 0.0, 0.0, 0.0), 2.0 / 3.0, 1e-9);
    EXPECT_NEAR (peakPhase (0.0), 1.0 / 6.0, 1e-4);
    // Rising saw: peaks on the beat, then drops over the next 5 % of the cycle
    EXPECT_NEAR (J::evalWave (0.0, 1.0, 0.0, 0.0), 1.0, 1e-9);
    EXPECT_NEAR (J::evalWave (0.025, 1.0, 0.0, 0.0), 0.5, 1e-9);
    EXPECT_NEAR (J::evalWave (0.05, 1.0, 0.0, 0.0), 0.0, 1e-9);
    EXPECT_GT (J::evalWave (0.9, 1.0, 0.0, 0.0), J::evalWave (0.5, 1.0, 0.0, 0.0));  // swelling into the beat

    // The beat stays on k(shape) for every Pow (and partial Tri-Square)
    for (const double s : { -1.0, -0.5, 0.0, 0.5, 1.0 })
        for (const double pw : { -1.0, -0.3, 0.0, 0.6, 1.0 })
            for (const double ts : { 0.0, 0.5 })
            {
                const double k = s <= 0.0 ? 2.0 / 3.0 : 2.0 / 3.0 + s / 3.0;
                EXPECT_NEAR (J::evalWave (0.0, s, ts, pw), k, 1e-9) << s << " " << pw << " " << ts;
                if (s < 1.0)  // (the rising saw peaks on the beat)
                    EXPECT_GT (J::evalWave (0.001, s, ts, pw), J::evalWave (0.0, s, ts, pw)) << "rising at the beat";
            }

    // Full square: low just before the beat, high just after, Pow sets the duty
    for (const double s : { -1.0, 0.0, 1.0 })
        for (const auto& [pw, duty] : { std::pair { 0.0, 0.5 }, { 1.0, 1.0 - std::pow (0.5, 0.25) }, { -1.0, 0.9375 } })
        {
            EXPECT_LT (J::evalWave (0.98, s, 1.0, pw), 0.05) << s << " " << pw;
            EXPECT_GT (J::evalWave (0.02, s, 1.0, pw), 0.95) << s << " " << pw;
            int high = 0;
            for (int k = 0; k < 100000; ++k)
                high += J::evalWave (k / 100000.0, s, 1.0, pw) > 0.5 ? 1 : 0;
            EXPECT_NEAR (high / 100000.0, duty, 0.01) << s << " " << pw;
        }

    // Always within 0..1
    for (int k = 0; k < 20000; ++k)
    {
        const double y = J::evalWave (k / 20000.0, std::sin (k * 0.37), 0.5 + 0.5 * std::sin (k * 0.11), std::sin (k * 0.23));
        EXPECT_GE (y, 0.0);
        EXPECT_LE (y, 1.0);
    }
}

TEST (JbLfo, LockedToTheGridAtEveryRateAndBlockSize)
{
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
        for (const int block : { 1, 13, 64, 513 })
        {
            NodeRunner r ("LFO", "JB", { { "subdiv", 5.0f }, { "morph", 40.0f } }, sr, block);
            r.tempoClock.setBpm (137.0);
            const auto out = r.run (silence (1.5, sr));
            double worst = 0.0;
            for (std::size_t s = 0; s < out.size(); ++s)
                worst = std::max (worst, std::abs (static_cast<double> (out[s]) - gridWave (s, 0.5, 137.0, sr, 0.0, 0.4)));
            EXPECT_LT (worst, 1e-5) << sr << " " << block;
        }
}

TEST (JbLfo, SubdivChangeLocksAtOnceWithoutThePll)
{
    constexpr double sr = 48000.0, bpm = 120.0;
    NodeRunner r ("LFO", "JB", {}, sr, 64);
    r.tempoClock.setBpm (bpm);
    auto out = r.run (silence (1.0, sr));
    std::size_t change = out.size();
    for (const auto& [sub, L] : { std::pair { 5.0f, 0.5 }, { 6.0f, 0.25 }, { 4.0f, 1.0 } })
    {
        r.set ("subdiv", sub);
        const auto more = r.run (silence (0.7, sr));
        EXPECT_FALSE (jb (r).isUnlocked());
        out.insert (out.end(), more.begin(), more.end());
        // No step at the change; on the new grid exactly 2.5 ms later
        EXPECT_LT (maxStep (out, change - 2, change + 200), 0.03f) << sub;
        for (std::size_t s = change + 121; s < out.size(); s += 7)
            EXPECT_NEAR (out[s], gridWave (s, L, bpm, sr), 1e-5) << sub << " " << s;
        change = out.size();
    }
}

TEST (JbLfo, AccelReachesFixedPeriodsWhateverTheTempo)
{
    for (const double bpm : { 90.0, 150.0 })
    {
        // +100 %: 84 ms cycles
        NodeRunner fast ("LFO", "JB", { { "accel", 100.0f } }, 48000.0, 64);
        fast.tempoClock.setBpm (bpm);
        const auto f = fast.run (silence (2.0, 48000.0));
        const auto cf = risingCrossings (f, 24000);
        ASSERT_GE (cf.size(), 10u);
        EXPECT_NEAR ((cf.back() - cf.front()) / static_cast<double> (cf.size() - 1), 0.084 * 48000.0, 2.0) << bpm;

        // -100 %: 8 s cycles
        NodeRunner slow ("LFO", "JB", { { "accel", -100.0f } }, 48000.0, 2048);
        slow.tempoClock.setBpm (bpm);
        const auto sl = slow.run (silence (19.0, 48000.0));
        const auto cs = risingCrossings (sl, 24000);
        ASSERT_GE (cs.size(), 2u) << bpm;
        EXPECT_NEAR (cs[1] - cs[0], 8.0 * 48000.0, 10.0) << bpm;
    }
    // The multiplier's ends and middle
    EXPECT_DOUBLE_EQ (J::accelMultiplier (0.0, 0.5), 1.0);
    EXPECT_NEAR (J::accelMultiplier (100.0, 0.5) * 0.5, 0.084, 1e-12);
    EXPECT_NEAR (J::accelMultiplier (-100.0, 0.5) * 0.5, 8.0, 1e-12);
    EXPECT_NEAR (J::accelMultiplier (50.0, 0.5), 0.168 + 0.832 * 0.25, 1e-12);
    EXPECT_NEAR (J::accelMultiplier (-50.0, 0.5), 1.0 + 15.0 * 0.0625, 1e-12);
    // A subdivision already faster than 84 ms (or slower than 8 s) never reverses
    EXPECT_DOUBLE_EQ (J::accelMultiplier (100.0, 0.05), 1.0);
    EXPECT_DOUBLE_EQ (J::accelMultiplier (-100.0, 16.0), 1.0);
}

namespace
{
/** Accel +50 % for 0.38 s at 120 BPM 1/4, then back to 0 %; the phase error per 64-sample
    block for `seconds` after the release. */
struct Relock
{
    std::vector<double> err;
    double releaseErr = 0.0, engageErr = 0.0;
    std::size_t samples = 0;  // run so far
    int lockedAtBlock = -1;
};

Relock runRelock (float relockPct, double seconds, NodeRunner** keep = nullptr, double accelSeconds = 0.38)
{
    static thread_local std::unique_ptr<NodeRunner> runner;
    runner = std::make_unique<NodeRunner> ("LFO", "JB", std::vector<std::pair<const char*, float>> { { "relock", relockPct } }, 48000.0, 64);
    auto& r = *runner;
    r.tempoClock.setBpm (120.0);
    r.run (silence (0.5, 48000.0));
    r.set ("accel", 50.0f);
    r.run (silence (accelSeconds, 48000.0));
    Relock result;
    result.releaseErr = jb (r).getPhaseError();
    r.set ("accel", 0.0f);
    const auto blocks = static_cast<int> (seconds * 48000.0 / 64.0);
    for (int k = 0; k < blocks; ++k)
    {
        r.run (std::vector<float> (64));
        result.err.push_back (jb (r).getPhaseError());
        if (result.lockedAtBlock < 0 && ! jb (r).isUnlocked())
            result.lockedAtBlock = k;
    }
    result.samples = static_cast<std::size_t> (0.5 * 48000.0) + static_cast<std::size_t> (accelSeconds * 48000.0) + result.err.size() * 64;
    // The error when the loop engages (after the 200 ms hold)
    result.engageErr = result.err.size() > 151 ? result.err[151] : 0.0;
    if (keep != nullptr)
        *keep = &r;
    return result;
}
} // namespace

TEST (JbLfo, RelockDampingFromCriticalToUnstable)
{
    EXPECT_DOUBLE_EQ (J::relockDamping (0.0), 1.5);
    EXPECT_DOUBLE_EQ (J::relockDamping (50.0), 1.0);
    EXPECT_DOUBLE_EQ (J::relockDamping (70.0), 0.5);
    EXPECT_NEAR (J::relockDamping (90.0), 0.0, 1e-12);
    EXPECT_DOUBLE_EQ (J::relockDamping (100.0), -0.25);

    // 0 to 50 %: no overshoot, glides in without crossing the grid; 50 % (critically damped)
    // locks within 3 s, 0 % (overdamped) within 4.5 s
    double sign = 0.0;
    for (const float pct : { 0.0f, 25.0f, 40.0f, 50.0f })
    {
        const auto res = runRelock (pct, 6.0);
        ASSERT_GT (std::abs (res.engageErr), 0.1) << pct;
        ASSERT_GE (res.lockedAtBlock, 0) << pct;
        EXPECT_LT (res.lockedAtBlock * 64, (pct >= 50.0f ? 3.0 : 4.5) * 48000) << pct;
        EXPECT_GT (res.lockedAtBlock * 64, 9600) << pct;  // not before the 200 ms hold
        sign = res.engageErr > 0.0 ? 1.0 : -1.0;
        for (std::size_t k = 151; k < res.err.size(); ++k)
            EXPECT_GT (res.err[k] * sign, -0.003) << "overshoot at block " << k << ", " << pct << " %";
    }

    // 70 %: overshoots (crosses the grid by more than the snap), then locks
    const auto under = runRelock (70.0f, 8.0);
    ASSERT_GE (under.lockedAtBlock, 0);
    double overshoot = 0.0;
    for (std::size_t k = 151; k < under.err.size(); ++k)
        overshoot = std::max (overshoot, -under.err[k] * sign);
    EXPECT_GT (overshoot, 0.01);

    // 90 % (no damping) and 100 % (unstable): never settle
    for (const float pct : { 90.0f, 100.0f })
    {
        const auto wild = runRelock (pct, 10.0);
        EXPECT_LT (wild.lockedAtBlock, 0) << pct;
        double late = 0.0;
        for (std::size_t k = wild.err.size() - 1500; k < wild.err.size(); ++k)
            late = std::max (late, std::abs (wild.err[k]));
        EXPECT_GT (late, 0.02) << pct;
    }
}

TEST (JbLfo, AfterRelockSubdivChangesLockAtOnce)
{
    // Re-locked: a subdiv change is instant again
    NodeRunner* r = nullptr;
    const auto res = runRelock (0.0f, 4.0, &r);
    ASSERT_GE (res.lockedAtBlock, 0);
    r->set ("subdiv", 6.0f);
    const auto out = r->run (silence (0.5, 48000.0));
    EXPECT_FALSE (jb (*r).isUnlocked());
    const std::size_t base = res.samples;
    for (std::size_t s = 200; s < out.size(); s += 11)
        EXPECT_NEAR (out[s], gridWave (base + s, 0.25, 120.0, 48000.0), 1e-5) << s;

    // Still re-locking (90 %: never settles): a subdiv change snaps onto the new grid
    NodeRunner* w = nullptr;
    const auto wild = runRelock (90.0f, 1.5, &w);
    ASSERT_LT (wild.lockedAtBlock, 0);
    w->set ("subdiv", 5.0f);
    const auto snapped = w->run (silence (0.3, 48000.0));
    EXPECT_FALSE (jb (*w).isUnlocked());
    const std::size_t wbase = wild.samples;
    EXPECT_LT (maxStep (snapped, 1, 200), 0.03f);
    for (std::size_t s = 200; s < snapped.size(); s += 11)
        EXPECT_NEAR (snapped[s], gridWave (wbase + s, 0.5, 120.0, 48000.0), 1e-5) << s;
}

TEST (JbLfo, PhaseAndFlip)
{
    constexpr double sr = 48000.0;
    NodeRunner half ("LFO", "JB", { { "phase", 180.0f } }, sr, 64);
    const auto h = half.run (silence (1.0, sr));
    for (std::size_t s = 0; s < h.size(); s += 13)
        EXPECT_NEAR (h[s], gridWave (s, 1.0, 120.0, sr, 0.5), 1e-5) << s;

    NodeRunner flip ("LFO", "JB", {}, sr, 64);
    auto out = flip.run (silence (0.6, sr));
    const std::size_t change = out.size();
    flip.set ("phase_180", 1.0f);
    const auto more = flip.run (silence (0.6, sr));
    out.insert (out.end(), more.begin(), more.end());
    EXPECT_LT (maxStep (out, change - 2, change + 300), 0.06f);  // a 1 ms glide, no step
    for (std::size_t s = change + 240; s < out.size(); s += 7)  // 5 ms later: half a cycle on
        EXPECT_NEAR (out[s], gridWave (s, 1.0, 120.0, sr, 0.5), 1e-5) << s;
}

TEST (JbLfo, SwingSplitsEachSpanLongShort)
{
    EXPECT_DOUBLE_EQ (J::swingWarp (1.3, 1.0, 0.5), 1.3);
    EXPECT_NEAR (J::swingWarp (2.0 + 2.0 / 3.0, 1.0, 2.0 / 3.0), 2.5, 1e-12);
    EXPECT_NEAR (J::swingWarp (4.0 * 1.25, 4.0, 0.625), 4.0 * 1.2, 1e-12);

    // Swing 0 %: exactly the straight grid (checked in the lock tests); 50 % over 1/2 spans on
    // a 1/4 LFO: beat 2 of each span lands at beat 1.25, the span start stays on the grid
    constexpr double sr = 48000.0, spb = 24000.0;
    NodeRunner r ("LFO", "JB", { { "swing", 50.0f }, { "swing_subdiv", 1.0f } }, sr, 64);
    const auto out = r.run (silence (4.0, sr));
    for (const double beat : { 2.0, 4.0, 6.0 })
        EXPECT_NEAR (out[static_cast<std::size_t> (beat * spb)], 2.0 / 3.0, 1e-3) << beat;
    for (const double beat : { 1.25, 3.25, 5.25 })
        EXPECT_NEAR (out[static_cast<std::size_t> (beat * spb)], 2.0 / 3.0, 1e-3) << beat;
    EXPECT_GT (std::abs (out[static_cast<std::size_t> (spb)] - 2.0f / 3.0f), 0.1f);  // beat 1 isn't the LFO's beat any more
    for (std::size_t s = static_cast<std::size_t> (spb); s + 2 * static_cast<std::size_t> (spb) < out.size(); s += 101)
        EXPECT_NEAR (out[s], out[s + 2 * static_cast<std::size_t> (spb)], 1e-4) << s;  // periodic every 2 beats
}

TEST (JbLfo, SmoothZones)
{
    constexpr double sr = 48000.0;
    // 0 %: a subdiv change jumps on its own sample
    NodeRunner raw ("LFO", "JB", { { "smooth", 0.0f } }, sr, 64);
    raw.tempoClock.setBpm (100.0);
    auto out = raw.run (silence (0.31, sr));
    const std::size_t change = out.size();
    raw.set ("subdiv", 6.0f);
    const auto more = raw.run (silence (0.1, sr));
    out.insert (out.end(), more.begin(), more.end());
    for (std::size_t s = change; s < out.size(); ++s)
        EXPECT_NEAR (out[s], gridWave (s, 0.25, 100.0, sr), 1e-5) << s;
    EXPECT_GT (maxStep (out, change - 1, change + 1), 0.1f);

    // 100 %: a square's edges are slewed (10..90 % takes ~2.2 x 40 ms)
    NodeRunner slow ("LFO", "JB", { { "smooth", 100.0f }, { "tri_square", 100.0f } }, sr, 64);
    const auto sq = slow.run (silence (2.0, sr));
    std::size_t t10 = 0, t90 = 0;
    for (std::size_t s = static_cast<std::size_t> (sr * 0.9); s < sq.size(); ++s)
    {
        if (t10 == 0 && sq[s - 1] < 0.1f && sq[s] >= 0.1f)
            t10 = s;
        if (t10 != 0 && sq[s] >= 0.9f)
        {
            t90 = s;
            break;
        }
    }
    ASSERT_GT (t90, t10);
    EXPECT_NEAR (static_cast<double> (t90 - t10) / sr, 2.197 * 0.040, 0.01);
}

