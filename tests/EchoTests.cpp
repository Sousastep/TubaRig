// SPDX-License-Identifier: GPL-2.0-or-later
// 7m: Delay variants (BBD, Reverse, Freq-shift spiral, Dub) and Granular (Grain cloud).
#include "NodeRunner.h"
#include "engine/dsp/TimeGlide.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

using namespace tubarig;
using tubarig::test::NodeRunner;

namespace
{
constexpr double pi = 3.141592653589793;
constexpr double sr = 48000.0;
using Params = std::vector<std::pair<const char*, float>>;

std::size_t at (double seconds) { return static_cast<std::size_t> (seconds * sr); }

std::vector<float> sine (double freq, double seconds, double amp)
{
    std::vector<float> v (at (seconds));
    for (std::size_t i = 0; i < v.size(); ++i)
        v[i] = static_cast<float> (amp * std::sin (2.0 * pi * freq * static_cast<double> (i) / sr));
    return v;
}

/** A tone burst of `len` seconds (Hann-shaped edges), then silence up to `total`. */
std::vector<float> burst (std::vector<double> freqs, double len, double total, double amp = 0.25)
{
    std::vector<float> v (at (total));
    const std::size_t n = at (len);
    for (std::size_t i = 0; i < n; ++i)
    {
        const double t = static_cast<double> (i) / sr;
        const double edge = std::min (1.0, std::min (t, len - t) / 0.005);
        double s = 0.0;
        for (const double f : freqs)
            s += std::sin (2.0 * pi * f * t);
        v[i] = static_cast<float> (amp * edge * s);
    }
    return v;
}

double levelAt (const std::vector<float>& v, double freq, std::size_t from, std::size_t to)
{
    const std::size_t n = to - from;
    double re = 0.0, im = 0.0, wsum = 0.0;
    for (std::size_t i = 0; i < n; ++i)
    {
        const double w = 0.5 - 0.5 * std::cos (2.0 * pi * static_cast<double> (i) / static_cast<double> (n));
        const double ph = 2.0 * pi * freq * static_cast<double> (i) / sr;
        re += w * static_cast<double> (v[from + i]) * std::cos (ph);
        im += w * static_cast<double> (v[from + i]) * std::sin (ph);
        wsum += w;
    }
    return 2.0 * std::sqrt (re * re + im * im) / wsum;
}

double db (double x) { return 20.0 * std::log10 (x + 1.0e-12); }

double rmsDb (const std::vector<float>& v, std::size_t from, std::size_t to)
{
    double s = 0.0;
    for (std::size_t i = from; i < to; ++i)
        s += static_cast<double> (v[i]) * static_cast<double> (v[i]);
    return 10.0 * std::log10 (s / static_cast<double> (to - from) + 1.0e-30);
}

/** Where the output first reaches half its peak magnitude (seconds). */
double firstArrival (const std::vector<float>& v, std::size_t from)
{
    float peak = 0.0f;
    for (std::size_t i = from; i < v.size(); ++i)
        peak = std::max (peak, std::abs (v[i]));
    for (std::size_t i = from; i < v.size(); ++i)
        if (std::abs (v[i]) >= 0.5f * peak)
            return static_cast<double> (i) / sr;
    return -1.0;
}
} // namespace

// BBD: the clock (and its tracking lowpasses) is 2048 / time, so a long echo is darker; the
// repeat arrives at the echo time
TEST (Delay, BbdDarkerWhenLonger)
{
    const auto levelWith = [] (float timeMs)
    {
        NodeRunner r ("Delay", "BBD", { { "time_ms", timeMs }, { "feedback", 0.0f }, { "clock_mod", 0.0f } }, sr, 64, 2);
        return db (levelAt (r.runWet (sine (3000.0, 2.0, 0.1)), 3000.0, at (1.0), at (2.0)));
    };
    EXPECT_LT (levelWith (600.0f), levelWith (100.0f) - 12.0);

    NodeRunner r ("Delay", "BBD", { { "feedback", 0.0f }, { "clock_mod", 0.0f } }, sr, 64, 2);
    EXPECT_NEAR (firstArrival (r.runWet (burst ({ 200.0 }, 0.05, 1.0)), 0), 0.3, 0.01);
}

// BBD at 110 % feedback self-oscillates, held by the input node's clipping
TEST (Delay, BbdSelfOscillationIsBounded)
{
    NodeRunner r ("Delay", "BBD", { { "feedback", 110.0f } }, sr, 64, 2);
    const auto y = r.runWet (burst ({ 200.0 }, 0.1, 6.0));
    EXPECT_LT (*std::max_element (y.begin(), y.end()), 2.0f);
    EXPECT_GT (rmsDb (y, at (5.5), at (6.0)), -40.0);
}

// Reverse: a struck (decaying) note comes back swelling in: its rise is longer than its fall
TEST (Delay, ReverseSwellsIn)
{
    std::vector<float> in (at (2.0));
    for (std::size_t i = 0; i < at (0.4); ++i)
    {
        const double t = static_cast<double> (i) / sr;
        in[i] = static_cast<float> (0.25 * std::min (1.0, t / 0.002) * std::exp (-t / 0.06) * std::sin (2.0 * pi * 440.0 * t));
    }
    NodeRunner r ("Delay", "Reverse", { { "feedback", 0.0f }, { "swell", 0.0f } }, sr, 64, 2);
    const auto y = r.runWet (in);
    std::vector<double> e;
    for (std::size_t i = 0; i + 240 <= y.size(); i += 240)
        e.push_back (rmsDb (y, i, i + 240));
    const auto peak = static_cast<std::size_t> (std::max_element (e.begin(), e.end()) - e.begin());
    std::size_t start = peak, end = peak;
    while (start > 0 && e[start - 1] > e[peak] - 20.0)
        --start;
    while (end + 1 < e.size() && e[end + 1] > e[peak] - 20.0)
        ++end;
    EXPECT_GT (peak - start, 2 * (end - peak));
}

// Freq-shift spiral: the first repeat is unshifted, each later one Shift Hz further
TEST (Delay, SpiralShiftsEachRepeat)
{
    NodeRunner r ("Delay", "Freq-shift spiral", { { "shift_hz", 50.0f }, { "pingpong", 0.0f }, { "feedback", 70.0f } }, sr, 64, 2);
    const auto y = r.runWet (burst ({ 440.0 }, 0.2, 1.2));
    const auto first = [&] (double f) { return db (levelAt (y, f, at (0.425), at (0.525))); };
    const auto second = [&] (double f) { return db (levelAt (y, f, at (0.80), at (0.90))); };
    EXPECT_GT (first (440.0), first (490.0) + 10.0);
    EXPECT_GT (second (490.0), second (440.0) + 10.0);
}

// Dub: repeats at the time, each one darker than the last (the tone lowpass in the loop)
TEST (Delay, DubRepeatsDarken)
{
    NodeRunner r ("Delay", "Dub", { { "pingpong", 0.0f }, { "smear", 0.0f }, { "feedback", 90.0f } }, sr, 64, 2);
    const auto y = r.runWet (burst ({ 300.0, 3000.0 }, 0.2, 1.4));
    EXPECT_NEAR (firstArrival (y, 0), 0.5, 0.01);
    const auto tilt = [&] (double from) { return db (levelAt (y, 3000.0, at (from), at (from + 0.15))) - db (levelAt (y, 300.0, at (from), at (from + 0.15))); };
    EXPECT_LT (tilt (1.025), tilt (0.525) - 3.0);
}

// Grain cloud: Pitch transposes every grain; a long cloud at maximum feedback stays bounded
TEST (Granular, GrainCloudPitchAndStability)
{
    NodeRunner up ("Granular", "Grain cloud", { { "pitch_st", 12.0f }, { "detune_cents", 0.0f }, { "reverse", 0.0f }, { "feedback", 0.0f } }, sr, 64, 2);
    const auto y = up.runWet (sine (440.0, 2.0, 0.25));
    EXPECT_GT (db (levelAt (y, 880.0, at (1.0), at (2.0))), db (levelAt (y, 440.0, at (1.0), at (2.0))) + 20.0);

    NodeRunner loud ("Granular", "Grain cloud", { { "feedback", 95.0f }, { "time_ms", 10.0f }, { "detune_cents", 0.0f } }, sr, 64, 2);
    const auto z = loud.runWet (sine (220.0, 6.0, 0.25));
    EXPECT_LT (*std::max_element (z.begin(), z.end()), 2.0f);
}

namespace
{
/** Pitch of a tone from its rising zero crossings: (time, Hz), averaged over 8 periods (the
    BBD's sample-and-hold jitters single crossings). */
std::vector<std::pair<double, double>> pitchTrack (const std::vector<float>& v)
{
    constexpr std::size_t span = 8;
    std::vector<double> crossings;
    for (std::size_t i = 1; i < v.size(); ++i)
        if (v[i - 1] < 0.0f && v[i] >= 0.0f)
            crossings.push_back ((static_cast<double> (i - 1) + static_cast<double> (v[i - 1]) / static_cast<double> (v[i - 1] - v[i])) / sr);
    std::vector<std::pair<double, double>> track;
    for (std::size_t k = span; k < crossings.size(); ++k)
        track.push_back ({ crossings[k], static_cast<double> (span) / (crossings[k] - crossings[k - span]) });
    return track;
}

/** The lowest and highest pitch in from..to seconds. */
std::pair<double, double> pitchRange (const std::vector<std::pair<double, double>>& track, double from, double to)
{
    double lo = 1.0e9, hi = 0.0;
    for (const auto& [t, f] : track)
        if (t >= from && t < to)
        {
            lo = std::min (lo, f);
            hi = std::max (hi, f);
        }
    return { lo, hi };
}
} // namespace

// Smooth up / Smooth down: a shorter echo time glides in Smooth up (the pitch bends up), a longer
// one in Smooth down (the pitch bends down), critically damped: settled (pitch within 1 %) by
// 1.5 x its setting, still moving well before. Free time on five variants, a Subdivision change
// on Digital and JB. Reverse (no steady pitch to read) only has the params.
TEST (Delay, SmoothUpAndDownSetTheGlide)
{
    constexpr double f0 = 500.0, change = 1.0;
    struct Case
    {
        const char* variant;
        std::vector<std::pair<const char*, float>> params;
        const char* moves;  // the param changed at `change`
        float shorter, longer;
    };
    const std::vector<Case> cases = {
        { "Digital", { { "feedback", 0.0f } }, "time_ms", 200.0f, 400.0f },
        { "Digital", { { "feedback", 0.0f }, { "sync", 1.0f } }, "subdiv", 5.0f, 4.0f },  // 1/8 = 250 ms, 1/4 = 500 ms at 120 BPM
        { "BBD", { { "feedback", 0.0f }, { "clock_mod", 0.0f }, { "hiss_db", -90.0f } }, "time_ms", 200.0f, 400.0f },
        { "Freq-shift spiral", { { "feedback", 0.0f }, { "shift_hz", 0.0f }, { "pingpong", 0.0f } }, "time_ms", 200.0f, 400.0f },
        { "Dub", { { "feedback", 0.0f }, { "smear", 0.0f }, { "pingpong", 0.0f } }, "time_ms", 200.0f, 400.0f },
        { "JB", { { "feedback", 0.0f } }, "time_ms", 200.0f, 400.0f },
        { "JB", { { "feedback", 0.0f }, { "sync", 1.0f } }, "subdiv", 5.0f, 4.0f },  // Press off: it glides
    };
    constexpr double up = 500.0, down = 2000.0;
    for (const auto& c : cases)
    {
        for (const bool shorten : { true, false })
        {
            auto params = c.params;
            params.push_back ({ c.moves, shorten ? c.longer : c.shorter });
            params.push_back ({ "smooth_up_ms", static_cast<float> (up) });
            params.push_back ({ "smooth_down_ms", static_cast<float> (down) });
            NodeRunner r ("Delay", c.variant, params, sr, 64, 2);
            const auto x = sine (f0, change + 4.0, 0.25);
            auto y = r.runWet ({ x.begin(), x.begin() + static_cast<std::ptrdiff_t> (at (change)) });
            r.set (c.moves, shorten ? c.shorter : c.longer);
            const auto rest = r.runWet ({ x.begin() + static_cast<std::ptrdiff_t> (at (change)), x.end() });
            y.insert (y.end(), rest.begin(), rest.end());

            const auto track = pitchTrack (y);
            const double settle = shorten ? up : down;
            SCOPED_TRACE (std::string (c.variant) + " " + c.moves + (shorten ? " shorter" : " longer"));
            const auto [loBefore, hiBefore] = pitchRange (track, 0.5, change);
            EXPECT_NEAR (loBefore, f0, f0 * 0.01);
            EXPECT_NEAR (hiBefore, f0, f0 * 0.01);
            const auto [lo, hi] = pitchRange (track, change, change + 0.3 * settle * 0.001);
            if (shorten)
            {
                EXPECT_GT (hi, f0 * 1.3);  // bends up
                EXPECT_GT (lo, f0 * 0.99);
            }
            else
            {
                EXPECT_LT (lo, f0 * 0.85);  // bends down
                EXPECT_LT (hi, f0 * 1.01);
            }
            // Still moving at the other direction's settle time when it is the slow one
            if (! shorten)
                EXPECT_LT (pitchRange (track, change + up * 0.001, change + up * 0.001 + 0.05).first, f0 * 0.95);
            const auto [loAfter, hiAfter] = pitchRange (track, change + 1.5 * settle * 0.001, change + 4.0);
            EXPECT_NEAR (loAfter, f0, f0 * 0.01);
            EXPECT_NEAR (hiAfter, f0, f0 * 0.01);
        }
    }

    for (const char* v : { "JB", "Digital", "BBD", "Reverse", "Freq-shift spiral", "Dub" })
    {
        auto node = BlockRegistry::getInstance().create ("Delay", v);
        ASSERT_NE (node, nullptr) << v;
        for (const char* id : { "smooth_up_ms", "smooth_down_ms" })
        {
            const int i = node->findParam (id);
            ASSERT_GE (i, 0) << v << " " << id;
            const auto& s = node->getParamSpecs()[static_cast<std::size_t> (i)];
            EXPECT_EQ (s.min, 250.0f);
            EXPECT_EQ (s.max, 10000.0f);
            EXPECT_EQ (s.taper, Taper::linear);
            EXPECT_EQ (s.def, std::string (v) == "JB" ? 2000.0f : 250.0f);  // JB: a gradual long-press bend
            EXPECT_STREQ (s.role, id[7] == 'u' ? "smooth_up" : "smooth_down");
        }
    }
}

// The glide itself: a step settles within 1 % at its setting, never overshoots, and the
// direction picks the time (shorter = up)
TEST (Delay, TimeGlideIsCriticallyDamped)
{
    for (const double rate : { 44100.0, 48000.0, 96000.0 })
        for (const double ms : { 250.0, 1000.0, 10000.0 })
        {
            TimeGlide g;
            g.setTimes (ms, ms * 2.0, rate);
            g.snap (100.0);
            const int n = static_cast<int> (std::lround (ms * 0.001 * rate));
            double v = 100.0, prev = 100.0;
            for (int i = 0; i < n; ++i)
            {
                v = g.next (0.0);
                EXPECT_LE (v, prev);
                EXPECT_GE (v, 0.0);
                prev = v;
            }
            EXPECT_NEAR (v, 1.0, 0.02);  // 1 % of the step left
            if (ms * 2.0 > TimeGlide::maxMs)
                continue;

            TimeGlide d;
            d.setTimes (ms, ms * 2.0, rate);
            d.snap (0.0);
            for (int i = 0; i < n; ++i)
                v = d.next (100.0);
            EXPECT_LT (v, 90.0);  // longer: the slower Smooth down
        }
}
