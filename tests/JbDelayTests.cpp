// SPDX-License-Identifier: GPL-2.0-or-later
// Delay JB (a port of the human's SousaFX gp.filterdelaywrap): echo timing through the in-loop
// lookahead, the feedback law and bar boost, the limiter, the loop filters, D-pad tap vs long
// press, Freeze and Kill; the QuickRelease binding block; the v8 migration.
#include "NodeRunner.h"

#include "engine/blocks/Delay/JbDelayBlock.h"
#include "engine/bindings/BindingProgram.h"
#include "engine/core/Subdivision.h"
#include "engine/graph/RigDescription.h"
#include "engine/graph/RigModel.h"
#include "engine/graph/RenderPlan.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#include <vector>

using namespace tubarig;
using tubarig::test::NodeRunner;

namespace
{
constexpr double pi = 3.141592653589793;
constexpr double sr = 48000.0;

std::size_t at (double seconds, double rate = sr) { return static_cast<std::size_t> (seconds * rate); }

std::vector<float> sine (double hz, double seconds, double amp = 0.25, double rate = sr)
{
    std::vector<float> v (at (seconds, rate));
    for (std::size_t i = 0; i < v.size(); ++i)
        v[i] = static_cast<float> (amp * std::sin (2.0 * pi * hz * static_cast<double> (i) / rate));
    return v;
}

/** A Hann-windowed tone burst of `len` seconds at `from`, in `total` seconds of silence. */
std::vector<float> toneBurst (double hz, double from, double len, double total, double amp)
{
    std::vector<float> v (at (total));
    const auto a = at (from), n = at (len);
    for (std::size_t i = 0; i < n; ++i)
    {
        const double w = 0.5 - 0.5 * std::cos (2.0 * pi * static_cast<double> (i) / static_cast<double> (n));
        v[a + i] = static_cast<float> (amp * w * std::sin (2.0 * pi * hz * static_cast<double> (i) / sr));
    }
    return v;
}

double rms (const std::vector<float>& v, std::size_t from, std::size_t to)
{
    to = std::min (to, v.size());
    double s = 0.0;
    for (std::size_t i = from; i < to; ++i)
        s += static_cast<double> (v[i]) * static_cast<double> (v[i]);
    return to > from ? std::sqrt (s / static_cast<double> (to - from)) : 0.0;
}

double peak (const std::vector<float>& v, std::size_t from, std::size_t to)
{
    to = std::min (to, v.size());
    double p = 0.0;
    for (std::size_t i = from; i < to; ++i)
        p = std::max (p, static_cast<double> (std::abs (v[i])));
    return p;
}

double db (double x) { return 20.0 * std::log10 (std::max (x, 1.0e-12)); }

double maxSecondDiff (const std::vector<float>& v, std::size_t from, std::size_t to)
{
    to = std::min (to, v.size());
    double m = 0.0;
    for (std::size_t i = std::max<std::size_t> (from, 2); i < to; ++i)
        m = std::max (m, std::abs (static_cast<double> (v[i]) - 2.0 * static_cast<double> (v[i - 1]) + static_cast<double> (v[i - 2])));
    return m;
}

/** Pitch from rising zero crossings, averaged over 8 periods: (time, Hz). */
std::vector<std::pair<double, double>> pitchTrack (const std::vector<float>& v)
{
    std::vector<double> c;
    for (std::size_t i = 1; i < v.size(); ++i)
        if (v[i - 1] < 0.0f && v[i] >= 0.0f)
            c.push_back ((static_cast<double> (i - 1) + static_cast<double> (v[i - 1]) / static_cast<double> (v[i - 1] - v[i])) / sr);
    std::vector<std::pair<double, double>> t;
    for (std::size_t k = 8; k < c.size(); ++k)
        t.push_back ({ c[k], 8.0 / (c[k] - c[k - 8]) });
    return t;
}

std::pair<double, double> pitchRange (const std::vector<std::pair<double, double>>& t, double from, double to)
{
    double lo = 1.0e9, hi = 0.0;
    for (const auto& [time, f] : t)
        if (time >= from && time < to)
            lo = std::min (lo, f), hi = std::max (hi, f);
    return { lo, hi };
}

JbDelayBlock& jb (NodeRunner& r) { return static_cast<JbDelayBlock&> (r.getNode()); }

/** Runs `seconds` of the input from `pos` on, appending the wet to `y`. */
void runOn (NodeRunner& r, const std::vector<float>& x, std::size_t& pos, double seconds, std::vector<float>& y)
{
    const auto end = std::min (x.size(), pos + at (seconds));
    const auto w = r.runWet ({ x.begin() + static_cast<std::ptrdiff_t> (pos), x.begin() + static_cast<std::ptrdiff_t> (end) });
    y.insert (y.end(), w.begin(), w.end());
    pos = end;
}
} // namespace

//==============================================================================
// The patch's feedback curve, bar boost and filter Q
TEST (JbDelay, FeedbackCurveBarBoostAndQ)
{
    EXPECT_EQ (JbDelayBlock::feedbackCurve (0.0), 0.0);
    EXPECT_NEAR (JbDelayBlock::feedbackCurve (100.0), 1.0, 1.0e-12);
    EXPECT_NEAR (db (JbDelayBlock::feedbackCurve (50.0)), -6.0, 1.0e-9);
    EXPECT_NEAR (db (JbDelayBlock::feedbackCurve (100.0 / 12.0)), -11.0, 1.0e-9);  // where the quadratic starts
    EXPECT_NEAR (db (JbDelayBlock::feedbackCurve (100.0 / 24.0)), -40.0, 1.0e-9);  // half way down it: -11 - 116 / 4
    for (double p = 1.0; p <= 100.0; p += 1.0)
        EXPECT_GT (JbDelayBlock::feedbackCurve (p), JbDelayBlock::feedbackCurve (p - 1.0));

    EXPECT_NEAR (db (JbDelayBlock::barGain (4.5, 0.5, 2.0)), 4.5 / 4.0, 1.0e-9);  // a beat: a quarter of the boost
    EXPECT_NEAR (db (JbDelayBlock::barGain (4.5, 2.0, 2.0)), 4.5, 1.0e-9);
    EXPECT_EQ (JbDelayBlock::barGain (0.0, 0.3, 2.0), 1.0);

    EXPECT_NEAR (JbDelayBlock::hpQ (60.0), 0.70, 1.0e-12);
    EXPECT_NEAR (JbDelayBlock::hpQ (2100.0), 1.10, 1.0e-12);
    EXPECT_NEAR (JbDelayBlock::hpQ (1080.0), 0.90, 1.0e-12);

    // The default variant, its params
    auto node = BlockRegistry::getInstance().create ("Delay", "");
    ASSERT_NE (node, nullptr);
    EXPECT_STREQ (node->getInfo().variant, "JB");
    for (const char* id : { "time_ms", "feedback", "bar_boost_db", "hp_hz", "filter_enable", "limit_db", "freeze", "kill", "press",
                            "long_ms", "quick_ms", "delay_send", "sync", "subdiv", "smooth_up_ms", "smooth_down_ms" })
        EXPECT_GE (node->findParam (id), 0) << id;
    EXPECT_LT (node->findParam ("spread_ms"), 0);
    EXPECT_EQ (node->getInfo().inputs.size(), 1u);  // no mod inlet
}

// Synced repeats land on the subdivision (the 1st and 2nd), the 5 ms lookahead taken out of
// the read, at three rates and block sizes from 1 to 2048, at 137 BPM
TEST (JbDelay, RepeatsLandOnTheSubdivision)
{
    for (const double rate : { 44100.0, 48000.0, 96000.0 })
        for (const int block : { 1, 7, 333, 2048 })
            for (const int sub : { 4, 5, 15 })  // 1/4, 1/8, 1/16T
            {
                SCOPED_TRACE (std::to_string (rate) + " block " + std::to_string (block) + " subdiv " + std::to_string (sub));
                NodeRunner r ("Delay", "JB", { { "sync", 1.0f }, { "subdiv", static_cast<float> (sub) }, { "feedback", 50.0f } }, rate, block, 2);
                r.tempoClock.setBpm (137.0);
                const double period = subdivisionSeconds (sub, 137.0) * rate;
                std::vector<float> x (static_cast<std::size_t> (2.3 * period) + 200, 0.0f);
                const std::size_t t0 = 100;
                x[t0] = 0.5f;
                const auto y = r.runWet (x);
                for (const int k : { 1, 2 })
                {
                    const double expected = static_cast<double> (t0) + k * period;
                    const auto lo = static_cast<std::size_t> (expected) - 40, hi = static_cast<std::size_t> (expected) + 40;
                    std::size_t best = lo;
                    for (std::size_t i = lo; i < hi; ++i)
                        if (std::abs (y[i]) > std::abs (y[best]))
                            best = i;
                    EXPECT_NEAR (static_cast<double> (best), expected, 1.0) << "repeat " << k;
                    EXPECT_GT (std::abs (y[best]), 0.01);
                }
                EXPECT_LT (peak (y, 0, t0 + static_cast<std::size_t> (period) - 40), 1.0e-6);  // nothing before the first
            }
}

// At 100 % the loop swells Bar boost dB per bar at any length (1/16 and 1/4 alike); at 0 dB of
// boost each repeat holds its level; the limiter in the loop holds the wet at its ceiling
TEST (JbDelay, BarBoostAndLimiter)
{
    const auto swellPerBar = [] (int sub, float boost)
    {
        NodeRunner r ("Delay", "JB", { { "sync", 1.0f }, { "subdiv", static_cast<float> (sub) }, { "feedback", 100.0f },
                                       { "bar_boost_db", boost }, { "filter_enable", 0.0f } },
                      sr, 64, 2);
        const double period = subdivisionSeconds (sub, 120.0);  // 120 BPM, 4/4: a 2 s bar
        const auto y = r.runWet (toneBurst (1000.0, 0.01, 0.02, 0.01 + period + 2.0 + 0.1, 0.01));
        const auto level = [&] (double t) { return peak (y, at (t - 0.005), at (t + 0.03)); };
        return db (level (0.01 + period + 2.0)) - db (level (0.01 + period));
    };
    EXPECT_NEAR (swellPerBar (4, 4.5f), 4.5, 0.4);  // 1/4: four repeats of 1.125 dB
    EXPECT_NEAR (swellPerBar (6, 4.5f), 4.5, 0.4);  // 1/16: sixteen of 0.28 dB
    EXPECT_NEAR (swellPerBar (4, 0.0f), 0.0, 0.3);
    EXPECT_NEAR (swellPerBar (6, 0.0f), 0.0, 0.4);

    for (const float limit : { -3.0f, -12.0f })
    {
        NodeRunner r ("Delay", "JB", { { "time_ms", 100.0f }, { "feedback", 100.0f }, { "bar_boost_db", 9.0f }, { "limit_db", limit } }, sr, 64, 2);
        const auto y = r.runWet (sine (220.0, 4.0, 2.0));
        const double ceiling = std::pow (10.0, static_cast<double> (limit) / 20.0);
        EXPECT_LE (peak (y, 0, y.size()), ceiling * 1.001) << limit;
        EXPECT_GT (peak (y, at (3.0), y.size()), ceiling * 0.9) << limit;
    }
}

// The loop high-pass: at 800 Hz it cuts 100 Hz far more than 1.5 kHz; Filter off leaves only the
// 40 Hz cut; switching it while ringing doesn't click
TEST (JbDelay, LoopFilters)
{
    const auto level = [] (double hz, float enable)
    {
        NodeRunner r ("Delay", "JB", { { "time_ms", 50.0f }, { "feedback", 0.0f }, { "hp_hz", 800.0f }, { "filter_enable", enable } }, sr, 64, 2);
        const auto y = r.runWet (sine (hz, 1.0));
        return db (rms (y, at (0.5), at (1.0)) / (0.25 / std::sqrt (2.0)));
    };
    EXPECT_LT (level (100.0, 1.0f), -30.0);
    EXPECT_NEAR (level (1500.0, 1.0f), 0.0, 2.0);
    EXPECT_NEAR (level (100.0, 0.0f), 0.0, 1.0);
    EXPECT_NEAR (level (1500.0, 0.0f), 0.0, 0.1);

    NodeRunner r ("Delay", "JB", { { "time_ms", 50.0f }, { "feedback", 0.0f }, { "hp_hz", 800.0f } }, sr, 64, 2);
    const auto x = sine (300.0, 2.0);
    std::vector<float> y;
    std::size_t pos = 0;
    runOn (r, x, pos, 0.7, y);
    r.set ("filter_enable", 0.0f);
    runOn (r, x, pos, 0.6, y);
    r.set ("filter_enable", 1.0f);
    runOn (r, x, pos, 0.7, y);
    const double steady = 0.25 * std::pow (2.0 * pi * 300.0 / sr, 2.0);
    EXPECT_LT (maxSecondDiff (y, at (0.3), y.size()), 1.2 * steady);
}

// D-pad tap vs long press (Press). Synced at 120 BPM, a 500 Hz tone, Smooth 2000 ms:
// - a change while Press is on waits; released before Long press (250 ms) it crossfades: no bend;
// - held longer, it glides from the Long press point (a bend);
// - a tap during a glide crossfades from where the glide is; a change during a crossfade waits.
// No clicks anywhere, at blocks 1, 64 and 333.
TEST (JbDelay, TapCrossfadesLongPressGlides)
{
    for (const int block : { 1, 64, 333 })
    {
        SCOPED_TRACE ("block " + std::to_string (block));
        const auto x = sine (500.0, 6.0);
        const double quarter = 0.5 * sr, eighth = 0.25 * sr, sixteenth = 0.125 * sr;
        const double steady = 0.25 * std::pow (2.0 * pi * 500.0 / sr, 2.0);

        // Tap: 1/4 -> 1/8 pressed for 100 ms
        {
            NodeRunner r ("Delay", "JB", { { "sync", 1.0f }, { "feedback", 0.0f }, { "smooth_up_ms", 2000.0f }, { "smooth_down_ms", 2000.0f } }, sr, block, 2);
            std::vector<float> y;
            std::size_t pos = 0;
            runOn (r, x, pos, 1.0, y);
            r.set ("press", 1.0f);
            r.set ("subdiv", 5.0f);
            runOn (r, x, pos, 0.1, y);
            EXPECT_NEAR (jb (r).targetSamples(), quarter, 1.0e-6);  // waiting
            EXPECT_FALSE (jb (r).isCrossfading());
            r.set ("press", 0.0f);
            runOn (r, x, pos, 0.01, y);
            EXPECT_TRUE (jb (r).isCrossfading());
            EXPECT_NEAR (jb (r).targetSamples(), eighth, 1.0e-6);
            runOn (r, x, pos, 1.5, y);
            EXPECT_FALSE (jb (r).isCrossfading());
            const auto [lo, hi] = pitchRange (pitchTrack (y), 0.6, 2.6);
            EXPECT_GT (lo, 500.0 * 0.995);  // never bent
            EXPECT_LT (hi, 500.0 * 1.005);
            EXPECT_LT (maxSecondDiff (y, at (0.6), y.size()), 1.2 * steady);
        }

        // Long press: 1/4 -> 1/8, held 600 ms: nothing moves for 250 ms, then it bends up
        {
            NodeRunner r ("Delay", "JB", { { "sync", 1.0f }, { "feedback", 0.0f }, { "smooth_up_ms", 2000.0f }, { "smooth_down_ms", 2000.0f } }, sr, block, 2);
            std::vector<float> y;
            std::size_t pos = 0;
            runOn (r, x, pos, 1.0, y);
            r.set ("press", 1.0f);
            r.set ("subdiv", 5.0f);
            runOn (r, x, pos, 0.24, y);
            EXPECT_NEAR (jb (r).targetSamples(), quarter, 1.0e-6);
            runOn (r, x, pos, 0.36, y);
            EXPECT_NEAR (jb (r).targetSamples(), eighth, 1.0e-6);
            r.set ("press", 0.0f);
            runOn (r, x, pos, 3.0, y);
            const auto track = pitchTrack (y);
            const auto before = pitchRange (track, 0.6, 1.24);
            EXPECT_LT (before.second, 500.0 * 1.005);
            EXPECT_GT (pitchRange (track, 1.25, 2.5).second, 500.0 * 1.05);  // the bend
            EXPECT_LT (pitchRange (track, 3.9, 4.6).second, 500.0 * 1.01);   // settled
            EXPECT_LT (maxSecondDiff (y, at (0.6), y.size()), 1.5 * steady * 1.3);
        }

        // A tap during a glide: the glide (no press) heads 1/4 -> 1/8; 300 ms in, a tap back to 1/4
        // crossfades from where the glide is, then holds still
        {
            NodeRunner r ("Delay", "JB", { { "sync", 1.0f }, { "feedback", 0.0f }, { "smooth_up_ms", 2000.0f }, { "smooth_down_ms", 2000.0f } }, sr, block, 2);
            std::vector<float> y;
            std::size_t pos = 0;
            runOn (r, x, pos, 1.0, y);
            r.set ("subdiv", 5.0f);
            runOn (r, x, pos, 0.3, y);
            r.set ("press", 1.0f);
            r.set ("subdiv", 4.0f);
            runOn (r, x, pos, 0.05, y);
            r.set ("press", 0.0f);
            runOn (r, x, pos, 0.01, y);
            EXPECT_TRUE (jb (r).isCrossfading());
            // ... and a second tap during that crossfade waits for it
            r.set ("press", 1.0f);
            r.set ("subdiv", 6.0f);
            runOn (r, x, pos, 0.05, y);
            r.set ("press", 0.0f);
            runOn (r, x, pos, 0.01, y);
            EXPECT_NEAR (jb (r).targetSamples(), sixteenth, 1.0e-6);
            runOn (r, x, pos, 1.0, y);
            EXPECT_FALSE (jb (r).isCrossfading());
            const auto [lo, hi] = pitchRange (pitchTrack (y), 1.7, 2.4);
            EXPECT_GT (lo, 500.0 * 0.995);
            EXPECT_LT (hi, 500.0 * 1.005);
            EXPECT_LT (maxSecondDiff (y, at (0.6), y.size()), 1.5 * steady * 1.3);
        }
    }
}

// Freeze: the echoes ring on at the level they had whatever Feedback says (the filters and the
// interpolation wear nothing down); off, they fade over seconds; Kill clears it
TEST (JbDelay, FreezeHoldsTheLevelForever)
{
    struct Case { double hz; float feedback, after; };
    for (const auto& c : { Case { 60.0, 80.0f, 0.0f }, { 60.0, 80.0f, 80.0f }, { 300.0, 50.0f, 0.0f }, { 8000.0, 80.0f, 0.0f } })
        for (const int block : { 64, 2048 })
        {
            SCOPED_TRACE (std::to_string (c.hz) + " Hz, after " + std::to_string (c.after) + ", block " + std::to_string (block));
            // An echo time between two samples, a filter that would eat 60 Hz, 280 passes
            NodeRunner r ("Delay", "JB", { { "time_ms", 214.29f }, { "feedback", c.feedback }, { "bar_boost_db", 0.0f }, { "hp_hz", 92.0f } }, sr, block, 2);
            const auto x = toneBurst (c.hz, 0.0, 0.2, 65.0, 0.25);
            std::vector<float> y;
            std::size_t pos = 0;
            runOn (r, x, pos, 0.5, y);
            r.set ("freeze", 1.0f);
            r.set ("feedback", c.after);
            runOn (r, x, pos, 61.5, y);
            EXPECT_TRUE (jb (r).isFreezeLatched());
            EXPECT_NEAR (jb (r).currentLoopGain(), 1.0, 1.0e-6);
            // Whole periods: the third and fourth pass against the last two
            const double p = 0.21429, early = db (rms (y, at (0.5 + 3 * p), at (0.5 + 5 * p)));
            EXPECT_GT (early, -50.0);
            EXPECT_NEAR (db (rms (y, at (0.5 + 280 * p), at (0.5 + 282 * p))), early, 0.1);
        }
}

// At 100 % it still swells by Bar boost per bar, into the limiter
TEST (JbDelay, FreezeSwellsAtFullFeedback)
{
    NodeRunner r ("Delay", "JB", { { "time_ms", 250.0f }, { "feedback", 60.0f }, { "bar_boost_db", 4.5f }, { "filter_enable", 0.0f } }, sr, 256, 2);
    const auto x = toneBurst (300.0, 0.0, 0.2, 40.0, 0.05);
    std::vector<float> y;
    std::size_t pos = 0;
    runOn (r, x, pos, 0.5, y);
    r.set ("freeze", 1.0f);
    runOn (r, x, pos, 4.0, y);
    const double held = db (rms (y, at (2.5), at (3.5)));
    EXPECT_NEAR (db (rms (y, at (3.5), at (4.5))), held, 0.05);  // 60 %: it holds
    r.set ("feedback", 100.0f);
    runOn (r, x, pos, 6.0, y);  // 120 BPM: a bar is 2 s
    EXPECT_NEAR (db (rms (y, at (8.0), at (9.0))) - db (rms (y, at (6.0), at (7.0))), 4.5, 0.2);
    runOn (r, x, pos, 20.0, y);
    EXPECT_LT (peak (y, at (20.0), y.size()), std::pow (10.0, -3.0 / 20.0) * 1.02);
    r.set ("feedback", 0.0f);
    runOn (r, x, pos, 2.0, y);
    const auto end = y.size();
    runOn (r, x, pos, 4.0, y);
    EXPECT_NEAR (db (rms (y, y.size() - at (1.0), y.size())), db (rms (y, end - at (1.0), end)), 0.1);  // holds there
}

TEST (JbDelay, FreezeOffFadesAndKillClears)
{
    NodeRunner r ("Delay", "JB", { { "time_ms", 200.0f }, { "feedback", 80.0f }, { "hp_hz", 60.0f } }, sr, 256, 2);
    const auto x = toneBurst (300.0, 0.0, 0.2, 40.0, 0.25);
    std::vector<float> y;
    std::size_t pos = 0;
    runOn (r, x, pos, 0.5, y);
    r.set ("freeze", 1.0f);
    r.set ("feedback", 0.0f);
    runOn (r, x, pos, 3.5, y);
    const double steady = maxSecondDiff (y, at (2.0), at (4.0));
    r.set ("freeze", 0.0f);
    runOn (r, x, pos, 10.0, y);
    EXPECT_FALSE (jb (r).isFreezeLatched());
    const double before = db (rms (y, at (3.0), at (4.0)));
    EXPECT_GT (db (rms (y, at (4.6), at (5.0))), before - 6.0);  // a fade, not a cut
    EXPECT_LT (db (rms (y, at (13.0), at (14.0))), before - 60.0);
    EXPECT_LT (maxSecondDiff (y, at (3.9), at (5.0)), steady * 1.1);

    // On again holds what is there; Kill clears it, and left on it doesn't come back
    r.set ("feedback", 80.0f);
    r.set ("freeze", 1.0f);
    runOn (r, x, pos, 0.01, y);
    EXPECT_TRUE (jb (r).isFreezeLatched());
    r.set ("kill", 1.0f);
    runOn (r, x, pos, 0.5, y);
    EXPECT_FALSE (jb (r).isFreezeLatched());
    r.set ("kill", 0.0f);
    runOn (r, x, pos, 0.1, y);
    EXPECT_FALSE (jb (r).isFreezeLatched());
    r.set ("freeze", 0.0f);
    runOn (r, x, pos, 0.01, y);
    r.set ("freeze", 1.0f);
    runOn (r, x, pos, 0.01, y);
    EXPECT_TRUE (jb (r).isFreezeLatched());
}

// Kill: the echoes stop within 30 ms (+ the 5 ms lookahead), smoothly; the old tail never comes
// back; it un-mutes on its own after one loop period, so new playing echoes again; left on it
// doesn't kill again, off and on does
TEST (JbDelay, KillCutsAndComesBack)
{
    for (const int block : { 1, 64, 2048 })
    {
        SCOPED_TRACE ("block " + std::to_string (block));
        NodeRunner r ("Delay", "JB", { { "time_ms", 300.0f }, { "feedback", 90.0f } }, sr, block, 2);
        auto x = toneBurst (220.0, 0.0, 0.25, 3.0, 0.25);
        const auto second = toneBurst (220.0, 0.0, 0.25, 1.0, 0.25);
        std::copy (second.begin(), second.begin() + static_cast<std::ptrdiff_t> (at (0.3)), x.begin() + static_cast<std::ptrdiff_t> (at (1.5)));
        std::vector<float> y;
        std::size_t pos = 0;
        runOn (r, x, pos, 0.6, y);
        EXPECT_GT (rms (y, at (0.3), at (0.6)), 0.01);
        r.set ("kill", 1.0f);
        runOn (r, x, pos, 0.01, y);
        EXPECT_TRUE (jb (r).isKilled());
        runOn (r, x, pos, 2.39, y);
        EXPECT_FALSE (jb (r).isKilled());  // back on its own
        EXPECT_LT (peak (y, at (0.6 + 0.036), at (1.5)), 1.0e-4);  // cut, and the old tail never returns
        EXPECT_GT (rms (y, at (1.8), at (2.05)), 0.01);           // new playing echoes again
        EXPECT_LT (maxSecondDiff (y, at (0.55), at (0.7)), maxSecondDiff (y, at (0.3), at (0.55)) * 1.5);

        // Still on: no second kill; off and on: killed again
        EXPECT_FALSE (jb (r).isKilled());
        r.set ("kill", 0.0f);
        r.runWet (std::vector<float> (64, 0.0f));
        r.set ("kill", 1.0f);
        r.runWet (std::vector<float> (64, 0.0f));
        EXPECT_TRUE (jb (r).isKilled());
    }
}

//==============================================================================
// QuickRelease: a value let go fast (a drop of 0.22 within 20 ms, ending below 0.1) snaps and
// stays released until it rises above 0.1; easing it back never snaps. Ticks of 64 samples and
// of 2048 (longer than the window).
TEST (QuickRelease, SnapsOnAFastLetGoOnly)
{
    for (const int block : { 64, 2048 })
    {
        SCOPED_TRACE ("block " + std::to_string (block));
        BindingDescription d;
        d.blocks.push_back ({ "rt", "AnalogTrigger", {} });
        d.blocks.back().settings.values = { { "side", "right" } };
        d.blocks.push_back ({ "qr", "QuickRelease", {} });
        d.wires.push_back ({ "rt", "qr", 0, 0 });
        BindingCompiler::State state;
        RenderPlan plan;
        auto c = BindingCompiler::compile (d, state, plan);
        ASSERT_EQ (c.error, "");
        auto program = std::move (c.program);
        ControllerState pad;
        std::int64_t samples = 0;
        int snaps = 0;
        const auto tick = [&] (float v)
        {
            pad.axes[static_cast<std::size_t> (GamepadAxis::rightTrigger)] = v;
            BindingEnvironment env;
            env.time = static_cast<double> (samples) / sr;
            env.samples = block;
            program->tick (pad, static_cast<float> (block / sr), nullptr, env);
            samples += block;
            snaps += program->getOutput ("qr", 0).on() ? 1 : 0;
            return program->getOutput ("qr", 1).on();
        };
        const double dt = block / sr;
        const auto hold = [&] (float v, double seconds)
        {
            bool released = false;
            for (double t = 0.0; t < seconds; t += dt)
                released = tick (v);
            return released;
        };

        // Pushed, then let go at once
        EXPECT_FALSE (hold (0.9f, 0.2));
        EXPECT_TRUE (hold (0.0f, 0.1));
        EXPECT_EQ (snaps, 1);
        EXPECT_TRUE (hold (0.05f, 0.1));  // still below rearm
        EXPECT_FALSE (hold (0.5f, 0.1));  // pushed again
        EXPECT_EQ (snaps, 1);

        // Eased back over 300 ms: no snap
        for (int k = 0; k <= 30; ++k)
            hold (0.5f - 0.5f * static_cast<float> (k) / 30.0f, 0.01);
        EXPECT_FALSE (hold (0.0f, 0.1));
        EXPECT_EQ (snaps, 1);

        // A quick release that stops above rearm: no snap
        hold (0.9f, 0.2);
        EXPECT_FALSE (hold (0.3f, 0.1));
        EXPECT_EQ (snaps, 1);
    }
}

// v8: Delay JB is the default; a Delay saved with no variant was Digital and stays Digital
TEST (Presets, UnsetDelayVariantStaysDigital)
{
    const char* v7 = R"({ "schemaVersion": 7, "kind": "rig", "rig": { "type": "Rig", "properties": {}, "children": [
        { "type": "Node", "properties": { "id": "a", "type": "Delay" }, "children": [] },
        { "type": "Node", "properties": { "id": "b", "type": "Delay", "variant": "Dub" }, "children": [] },
        { "type": "Node", "properties": { "id": "c", "type": "Delay", "variant": "JB" }, "children": [] },
        { "type": "Node", "properties": { "id": "f", "type": "Multimode Filter" }, "children": [] } ] } })";
    RigModel m;
    ASSERT_TRUE (RigModel::fromJsonString (v7, m).wasOk());
    std::map<std::string, std::string> variants;
    for (const auto& n : RigDescription::fromModel (m).nodes)
        variants[n.id] = n.variant;
    EXPECT_EQ (variants["a"], "Digital");
    EXPECT_EQ (variants["b"], "Dub");
    EXPECT_EQ (variants["c"], "JB");
    EXPECT_EQ (variants["f"], "");
}
