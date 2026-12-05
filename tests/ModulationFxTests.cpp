// SPDX-License-Identifier: GPL-2.0-or-later
// 7j: Chorus (BBD clock matrix, Velvet ensemble, Juno, Supersaw animator, Wide ITD, TakeCare)
// and Tremolo (Harmonic 2-band, Harmonic 3-band, Classic).
#include "NodeRunner.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <random>
#include <vector>

using namespace tubarig;
using tubarig::test::NodeRunner;

namespace
{
constexpr double pi = 3.141592653589793;
constexpr double sr = 48000.0;
using Params = std::vector<std::pair<const char*, float>>;

std::vector<float> sine (double freq, double seconds, double amp = 0.25)
{
    std::vector<float> v (static_cast<std::size_t> (seconds * sr));
    for (std::size_t i = 0; i < v.size(); ++i)
        v[i] = static_cast<float> (amp * std::sin (2.0 * pi * freq * static_cast<double> (i) / sr));
    return v;
}

std::vector<float> noise (double seconds, float amp = 0.25f, unsigned seed = 3)
{
    std::mt19937 g (seed);
    std::uniform_real_distribution<float> u (-amp, amp);
    std::vector<float> v (static_cast<std::size_t> (seconds * sr));
    for (auto& x : v)
        x = u (g);
    return v;
}

/** Amplitude of the component at `freq` over the second half (Goertzel, Hann-windowed). */
double levelAt (const std::vector<float>& v, double freq)
{
    const std::size_t from = v.size() / 2, n = v.size() - from;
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

/** The lag (0..maxLag) at which `out` best matches `in` (cross-correlation over the second half). */
int bestLag (const std::vector<float>& out, const std::vector<float>& in, int maxLag)
{
    int best = 0;
    double bestC = -1.0e30;
    for (int lag = 0; lag <= maxLag; ++lag)
    {
        double c = 0.0;
        for (std::size_t i = out.size() / 2; i < out.size(); ++i)
            c += static_cast<double> (out[i]) * static_cast<double> (in[i - static_cast<std::size_t> (lag)]);
        if (c > bestC)
        {
            bestC = c;
            best = lag;
        }
    }
    return best;
}

double correlation (const std::vector<float>& a, const std::vector<float>& b, std::size_t from)
{
    double ab = 0.0, aa = 0.0, bb = 0.0;
    for (std::size_t i = from; i < a.size(); ++i)
    {
        ab += static_cast<double> (a[i]) * static_cast<double> (b[i]);
        aa += static_cast<double> (a[i]) * static_cast<double> (a[i]);
        bb += static_cast<double> (b[i]) * static_cast<double> (b[i]);
    }
    return ab / std::sqrt (aa * bb + 1.0e-30);
}

/** RMS per 10 ms frame. */
std::vector<double> envelope (const std::vector<float>& v)
{
    std::vector<double> e;
    for (std::size_t i = 0; i + 480 <= v.size(); i += 480)
        e.push_back (rmsDb (v, i, i + 480));
    return e;
}
} // namespace

// BBD: 256 buckets at the clock (14.2 ms at 18 kHz); a low clock folds images back (BBD aliasing)
TEST (Chorus, BbdBucketsAndClockImages)
{
    const Params still { { "depth", 0.0f }, { "feedback", 0.0f }, { "mix", 100.0f }, { "recon_hz", 18000.0f } };
    NodeRunner r ("Chorus", "BBD clock matrix", still, sr, 64, 2);
    const auto in = noise (0.5, 0.05f);
    EXPECT_NEAR (bestLag (r.run (in), in, 900), 256.0 / 18000.0 * sr, 5.0);  // + BLEP sample, ADAA, reconstruction

    // 1 kHz through a 6 kHz clock: the image at 6 - 1 = 5 kHz is there (a smooth delay has none)
    auto low = still;
    low.push_back ({ "clock_khz", 6.0f });
    NodeRunner c ("Chorus", "BBD clock matrix", low, sr, 64, 2);
    const auto out = c.run (sine (1000.0, 1.0, 0.1));
    EXPECT_GT (db (levelAt (out, 5000.0)), db (levelAt (out, 1000.0)) - 40.0);
    EXPECT_GT (db (levelAt (out, 1000.0)), db (0.1) - 3.0);
}

// Velvet: no comb notches through the tuba range (fundamentals within 4 dB, partials 6 dB; a comb would notch by 20 dB),
// and decorrelated L/R
TEST (Chorus, VelvetIsFlatAndWide)
{
    const Params wet { { "depth", 0.0f }, { "mix", 100.0f } };
    for (const double f : { 30.0, 40.0, 60.0, 80.0, 120.0, 160.0, 320.0, 640.0, 1280.0 })
    {
        NodeRunner r ("Chorus", "Velvet ensemble", wet, sr, 64, 2);
        const auto out = r.run (sine (f, 0.6));
        const double tol = f <= 160.0 ? 4.0 : 6.0;
        EXPECT_NEAR (db (levelAt (out, f)), db (0.25), tol) << f << " Hz left";
        EXPECT_NEAR (db (levelAt (r.right, f)), db (0.25), tol) << f << " Hz right";
    }
    NodeRunner r ("Chorus", "Velvet ensemble", wet, sr, 64, 2);
    const auto out = r.run (noise (1.0));
    EXPECT_LT (std::abs (correlation (out, r.right, 4800)), 0.3);
}

// Juno: the BBD delay sits at the set delay, and the LFO moves it (a sine spreads into sidebands)
TEST (Chorus, JunoDelayAndSweep)
{
    const Params still { { "depth", 0.0f }, { "mix", 100.0f }, { "compand", 0.0f }, { "warmth", 0.0f } };
    NodeRunner r ("Chorus", "Juno", still, sr, 64, 2);
    const auto in = noise (0.5, 0.05f);
    EXPECT_NEAR (bestLag (r.run (in), in, 400), 0.0036 * sr, 3.0);

    const auto tone = sine (2000.0, 2.0);
    NodeRunner fixed ("Chorus", "Juno", still, sr, 64, 2);
    NodeRunner swept ("Chorus", "Juno", { { "depth", 100.0f }, { "rate_hz", 5.0f }, { "mix", 100.0f } }, sr, 64, 2);
    EXPECT_GT (db (levelAt (fixed.run (tone), 2000.0)) - db (levelAt (swept.run (tone), 2000.0)), 3.0);
}

// Supersaw: the outer voices land at ±detune cents (the shifters' crossfades add ±1 Hz sidebands)
TEST (Chorus, SupersawVoicesDetune)
{
    NodeRunner r ("Chorus", "Supersaw animator", { { "detune", 45.0f }, { "depth", 0.0f }, { "voices", 100.0f }, { "width", 0.0f } }, sr, 64, 2);
    const auto out = r.run (sine (220.0, 4.0));
    const auto peak = [&out] (double centre)
    {
        double best = -300.0;
        for (double f = centre - 1.5; f <= centre + 1.5; f += 0.25)
            best = std::max (best, db (levelAt (out, f)));
        return best;
    };
    const double up = peak (220.0 * std::exp2 (45.0 / 1200.0)), down = peak (220.0 * std::exp2 (-45.0 / 1200.0));
    EXPECT_GT (up, db (0.25) - 20.0);
    EXPECT_GT (down, db (0.25) - 20.0);
    EXPECT_LT (peak (231.0), up - 20.0);  // nothing beyond the outer voices
    EXPECT_LT (peak (209.0), down - 20.0);
}

// Wide ITD: Split 100 % puts the reference (the input at the centre delay) on the left
TEST (Chorus, ItdReferenceAndSplit)
{
    NodeRunner r ("Chorus", "Wide ITD", { { "split", 100.0f }, { "center_ms", 2.0f } }, sr, 64, 2);
    const auto in = noise (0.5, 0.1f);
    const auto out = r.run (in);
    for (std::size_t i = 12000; i < in.size(); ++i)
        ASSERT_NEAR (out[i], in[i - 96], 1.0e-5f);  // 2 ms = 96 samples, an integer delay reads exactly
    EXPECT_LT (correlation (out, r.right, 12000), 0.99);  // the moving voice is on the right
}

// TakeCare: with no Regen a burst comes back from the matrix and stops; Regen keeps it going
TEST (Chorus, TakeCareRegen)
{
    auto burst = noise (6.0, 0.3f);
    std::fill (burst.begin() + 12000, burst.end(), 0.0f);
    NodeRunner dry ("Chorus", "TakeCare", { { "regen", 0.0f }, { "mix", 100.0f } }, sr, 64, 2);
    const auto a = dry.run (burst);
    EXPECT_GT (rmsDb (a, 0, 48000), -40.0);
    EXPECT_LT (rmsDb (a, 48000, 96000), -150.0);
    NodeRunner regen ("Chorus", "TakeCare", { { "regen", 50.0f }, { "mix", 100.0f } }, sr, 64, 2);
    const auto b = regen.run (burst);
    EXPECT_GT (rmsDb (b, 48000, 96000), -50.0);
    EXPECT_LT (rmsDb (b, 240000, 288000), -90.0);
}

// Classic: depth sets the dip; Spread 100 % is an autopan (the gains sum to one)
TEST (Tremolo, ClassicDepthAndAutopan)
{
    const std::vector<float> dc (48000, 0.5f);
    NodeRunner half ("Tremolo", "Classic", { { "depth", 50.0f }, { "rate_hz", 4.0f } }, sr, 64, 2);
    const auto h = half.run (dc);
    EXPECT_NEAR (*std::min_element (h.begin(), h.end()), 0.25f, 1.0e-3f);
    EXPECT_NEAR (*std::max_element (h.begin(), h.end()), 0.5f, 1.0e-3f);
    for (const float shape : { 0.0f, 50.0f, 100.0f })
    {
        NodeRunner pan ("Tremolo", "Classic", { { "depth", 100.0f }, { "width", 100.0f }, { "shape", shape } }, sr, 64, 2);
        const auto l = pan.run (dc);
        for (std::size_t i = 0; i < l.size(); ++i)
            ASSERT_NEAR (l[i] + pan.right[i], 0.5f, 1.0e-5f) << "shape " << shape;
        EXPECT_LT (*std::min_element (l.begin(), l.end()), 0.01f);
    }
}

// Harmonic 2-band: depth 0 is the input exactly; the bands either side of the split pump in antiphase
TEST (Tremolo, TwoBandPumpsLowAgainstHigh)
{
    const auto in = noise (0.3);
    NodeRunner flat ("Tremolo", "Harmonic 2-band", { { "depth", 0.0f } }, sr, 64, 2);
    const auto out = flat.run (in);
    for (std::size_t i = 0; i < in.size(); ++i)
        ASSERT_NEAR (out[i], in[i], 1.0e-6f);

    // f0 55 Hz x 3 -> split at 165 Hz: 40 Hz is low, 1.5 kHz high
    const Params p { { "depth", 100.0f }, { "rate_hz", 2.0f }, { "shape", 0.0f } };
    NodeRunner lowR ("Tremolo", "Harmonic 2-band", p, sr, 64, 2);
    NodeRunner highR ("Tremolo", "Harmonic 2-band", p, sr, 64, 2);
    const auto lo = envelope (lowR.run (sine (40.0, 2.0)));
    const auto hi = envelope (highR.run (sine (1500.0, 2.0)));
    std::vector<float> l, h;
    for (std::size_t i = 10; i < lo.size(); ++i)
    {
        l.push_back (static_cast<float> (lo[i]));
        h.push_back (static_cast<float> (hi[i]));
    }
    // The de-meaned envelopes are strongly anticorrelated
    const auto demean = [] (std::vector<float> v)
    {
        double m = 0.0;
        for (const float x : v)
            m += static_cast<double> (x);
        m /= static_cast<double> (v.size());
        for (float& x : v)
            x = static_cast<float> (static_cast<double> (x) - m);
        return v;
    };
    EXPECT_LT (correlation (demean (l), demean (h), 0), -0.8);
    EXPECT_GT (*std::max_element (h.begin(), h.end()) - *std::min_element (h.begin(), h.end()), 6.0f);
}

// Harmonic 3-band: flat magnitude at depth 0; the bands breathe out of phase (the colour rotates)
TEST (Tremolo, ThreeBandRotates)
{
    for (const double f : { 60.0, 300.0, 1500.0 })
    {
        NodeRunner flat ("Tremolo", "Harmonic 3-band", { { "depth", 0.0f } }, sr, 64, 2);
        EXPECT_NEAR (db (levelAt (flat.run (sine (f, 0.6)), f)), db (0.25), 0.1) << f << " Hz";
    }
    // f0 55: splits at 220 / 440 Hz. Low (60 Hz, no sub hold) and high (1.5 kHz) bands peak at different times
    const Params p { { "depth", 100.0f }, { "rate_hz", 2.0f }, { "rotation", 100.0f }, { "sub_hold", 0.0f } };
    NodeRunner lowR ("Tremolo", "Harmonic 3-band", p, sr, 64, 2);
    NodeRunner highR ("Tremolo", "Harmonic 3-band", p, sr, 64, 2);
    const auto lo = envelope (lowR.run (sine (60.0, 2.0)));
    const auto hi = envelope (highR.run (sine (1500.0, 2.0)));
    const auto peakAt = [] (const std::vector<double>& e) { return std::max_element (e.begin() + 50, e.begin() + 100) - e.begin(); };
    EXPECT_GT (std::abs (peakAt (lo) - peakAt (hi)), 10);  // 2 Hz: a third of a cycle is ~17 frames
    EXPECT_GT (*std::max_element (hi.begin() + 20, hi.end()) - *std::min_element (hi.begin() + 20, hi.end()), 6.0);
}
