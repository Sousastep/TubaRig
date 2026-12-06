// SPDX-License-Identifier: GPL-2.0-or-later
// 7n: Reverb variants (Spring, Room, Velvet, Cloud, Dark hall, Coupled rooms, Thick, Tiny).
#include "NodeRunner.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <random>
#include <vector>

using namespace tubarig;
using tubarig::test::NodeRunner;

namespace
{
constexpr double sr = 48000.0;
using Params = std::vector<std::pair<const char*, float>>;

std::size_t at (double seconds) { return static_cast<std::size_t> (seconds * sr); }

std::vector<float> noise (std::size_t n, float amp, unsigned seed)
{
    std::mt19937 rng (seed);
    std::uniform_real_distribution<float> dist (-amp, amp);
    std::vector<float> v (n);
    for (auto& x : v)
        x = dist (rng);
    return v;
}

double db (double x) { return 20.0 * std::log10 (std::max (x, 1.0e-12)); }

double rms (const std::vector<float>& v, std::size_t from, std::size_t to)
{
    double s = 0.0;
    for (std::size_t i = from; i < to; ++i)
        s += static_cast<double> (v[i]) * static_cast<double> (v[i]);
    return std::sqrt (s / static_cast<double> (to - from));
}

/** RT60 from Schroeder backward integration of both sides, fitted between -5 and -25 dB. */
double rt60 (const std::vector<float>& l, const std::vector<float>& r, double fromDb = -5.0, double toDb = -25.0)
{
    std::vector<double> edc (l.size());
    double acc = 0.0;
    for (std::size_t i = l.size(); i-- > 0;)
    {
        acc += static_cast<double> (l[i]) * static_cast<double> (l[i]) + static_cast<double> (r[i]) * static_cast<double> (r[i]);
        edc[i] = acc;
    }
    std::size_t a = 0, b = 0;
    for (std::size_t i = 0; i < edc.size(); ++i)
    {
        const double level = 10.0 * std::log10 (edc[i] / edc[0] + 1.0e-30);
        if (a == 0 && level <= fromDb)
            a = i;
        if (level <= toDb)
        {
            b = i;
            break;
        }
    }
    if (a == 0 || b <= a)
        return 0.0;
    return static_cast<double> (b - a) / sr * 60.0 / (fromDb - toDb);
}

/** The wet impulse response (mix 100, predelay 0) of `seconds`. */
struct Ir
{
    std::vector<float> l, r;
};
Ir impulse (const char* variant, Params p, double seconds)
{
    p.push_back ({ "mix", 100.0f });
    p.push_back ({ "predelay_ms", 0.0f });
    NodeRunner n ("Reverb", variant, p, sr, 128, 2);
    std::vector<float> in (at (seconds), 0.0f);
    in[0] = 1.0f;
    Ir ir;
    ir.l = n.run (in);
    ir.r = n.right;
    return ir;
}

std::vector<float> sine (double freq, double seconds, double amp)
{
    std::vector<float> v (at (seconds));
    for (std::size_t i = 0; i < v.size(); ++i)
        v[i] = static_cast<float> (amp * std::sin (2.0 * 3.141592653589793 * freq * static_cast<double> (i) / sr));
    return v;
}

/** Where |v| first reaches half its peak (seconds). */
double firstArrival (const std::vector<float>& v)
{
    float peak = 0.0f;
    for (const float x : v)
        peak = std::max (peak, std::abs (x));
    for (std::size_t i = 0; i < v.size(); ++i)
        if (std::abs (v[i]) >= 0.5f * peak)
            return static_cast<double> (i) / sr;
    return -1.0;
}

double kurtosis (const std::vector<float>& v, std::size_t from, std::size_t to)
{
    double m2 = 0.0, m4 = 0.0;
    for (std::size_t i = from; i < to; ++i)
    {
        const double x2 = static_cast<double> (v[i]) * static_cast<double> (v[i]);
        m2 += x2;
        m4 += x2 * x2;
    }
    const auto n = static_cast<double> (to - from);
    return (m4 / n) / ((m2 / n) * (m2 / n));
}

/** RMS of the first difference over the RMS: a brightness measure. */
double brightness (const std::vector<float>& v, std::size_t from, std::size_t to)
{
    double d = 0.0, s = 0.0;
    for (std::size_t i = from; i < to; ++i)
    {
        const double x = static_cast<double> (v[i]), dx = x - static_cast<double> (v[i - 1]);
        d += dx * dx;
        s += x * x;
    }
    return std::sqrt (d / s);
}
} // namespace

// Every variant whose decay is an RT60 measures within 30 % of it (Schroeder, -5..-25 dB;
// damping and low cut opened up)
TEST (Reverb, VariantDecaysFollowTheSetting)
{
    for (const char* v : { "Spring", "Velvet", "Cloud", "Dark hall", "Thick", "Tiny", "Room" })
        for (const float d : { 1.5f, 4.0f })
        {
            const std::string name (v);
            const float decay = name == "Room" ? d * 0.25f : d;  // a 6 m room reaches ~2 s
            Params p { { "decay_s", decay }, { "damp_hz", 8000.0f } };
            if (name != "Spring" && name != "Thick" && name != "Tiny")
                p.push_back ({ "lowcut_hz", 20.0f });
            const auto ir = impulse (v, p, static_cast<double> (decay) * 2.0 + 0.5);
            EXPECT_NEAR (rt60 (ir.l, ir.r), static_cast<double> (decay), 0.3 * static_cast<double> (decay)) << v << " decay " << decay;
        }
}

// Spring: with no dispersion the first echo arrives at exactly Spring ms (the allpass chain's
// delay is compensated); full dispersion smears it into a chirp (a lower, longer peak)
TEST (Reverb, SpringEchoSpacingAndChirp)
{
    const auto plain = impulse ("Spring", { { "disperse", 0.0f }, { "spring_ms", 45.0f } }, 0.2);
    EXPECT_NEAR (firstArrival (plain.l), 0.045, 0.0005);
    const auto chirp = impulse ("Spring", { { "disperse", 100.0f }, { "spring_ms", 45.0f } }, 0.2);
    const auto peak = [] (const std::vector<float>& v) { return static_cast<double> (*std::max_element (v.begin(), v.end())); };
    EXPECT_LT (db (peak (chirp.l)), db (peak (plain.l)) - 6.0);
}

// Room: the first reflections land at the geometry's times, so a bigger room starts later
TEST (Reverb, RoomSizeSetsTheFirstReflections)
{
    const auto small = impulse ("Room", { { "room_m", 3.0f }, { "lowcut_hz", 20.0f } }, 0.3);
    const auto big = impulse ("Room", { { "room_m", 20.0f }, { "lowcut_hz", 20.0f } }, 0.3);
    EXPECT_LT (firstArrival (small.l), 0.012);
    EXPECT_GT (firstArrival (big.l), 2.5 * firstArrival (small.l));
}

// Velvet: at low Grain the tail is sparse clicks (peaky), at high Grain smooth
TEST (Reverb, VelvetGrainSetsTheTexture)
{
    const auto crackle = impulse ("Velvet", { { "grain_hz", 40.0f }, { "lowcut_hz", 20.0f } }, 0.8);
    const auto smooth = impulse ("Velvet", { { "grain_hz", 1200.0f }, { "lowcut_hz", 20.0f } }, 0.8);
    EXPECT_GT (kurtosis (crackle.l, at (0.2), at (0.7)), 2.0 * kurtosis (smooth.l, at (0.2), at (0.7)));
}

// Cloud: Freeze holds the cloud (input muted) and releasing it lets it decay again. (The
// lines' linear interpolation, as in the source, slowly dulls the very top while frozen.)
TEST (Reverb, CloudFreezeHoldsAndReleases)
{
    NodeRunner n ("Reverb", "Cloud", { { "mix", 100.0f }, { "decay_s", 3.0f } }, sr, 128, 2);
    auto note = sine (220.0, 1.0, 0.2);
    const auto octave = sine (440.0, 1.0, 0.1);
    for (std::size_t i = 0; i < note.size(); ++i)
        note[i] += octave[i];
    n.run (note);
    n.set ("freeze", 1.0f);
    const auto held = n.run (noise (at (4.0), 0.3f, 4));  // new input must not get in
    EXPECT_GT (db (rms (held, at (0.5), at (1.0))), -40.0);
    EXPECT_NEAR (db (rms (held, at (3.5), at (4.0))), db (rms (held, at (0.5), at (1.0))), 1.0);
    n.set ("freeze", 0.0f);
    const auto released = n.run (std::vector<float> (at (3.0), 0.0f));
    EXPECT_LT (db (rms (released, at (2.5), at (3.0))), db (rms (held, at (3.5), at (4.0))) - 30.0);
}

// Dark hall: the tail is sub-free (low cut 80 Hz in and in every line) and dark (damping):
// band energies of the impulse response's tail, 0.3-1.3 s
TEST (Reverb, DarkHallTailIsSubFreeAndDark)
{
    const auto ir = impulse ("Dark hall", {}, 1.3);
    const auto band = [&ir] (double lo, double hi)
    {
        double e = 0.0;
        for (double f = lo; f <= hi; f += (hi - lo) / 15.0)
        {
            double re = 0.0, im = 0.0;
            for (std::size_t i = at (0.3); i < at (1.3); ++i)
            {
                const double ph = 2.0 * 3.141592653589793 * f * static_cast<double> (i) / sr;
                re += static_cast<double> (ir.l[i]) * std::cos (ph);
                im += static_cast<double> (ir.l[i]) * std::sin (ph);
            }
            e += re * re + im * im;
        }
        return 10.0 * std::log10 (e + 1.0e-30);
    };
    const double sub = band (25.0, 45.0), body = band (300.0, 500.0), top = band (4000.0, 6000.0);
    EXPECT_LT (sub, body - 15.0);
    EXPECT_LT (top, body - 15.0);
}

// Coupled rooms: the hall's slow second slope only exists with the aperture open
TEST (Reverb, CoupledRoomsDoubleSlope)
{
    const auto late = [] (float coupling)
    {
        const auto ir = impulse ("Coupled rooms", { { "coupling", coupling } }, 2.0);
        return db (rms (ir.l, at (1.5), at (2.0)));
    };
    EXPECT_GT (late (35.0f), late (0.0f) + 20.0);
}

// Thick / Tiny: Derez undersamples the grid (darker); both outputs are stereo
TEST (Reverb, AirwindowsDerezDarkens)
{
    for (const char* v : { "Thick", "Tiny" })
    {
        const auto run = [v] (float derez)
        {
            NodeRunner n ("Reverb", v, { { "mix", 100.0f }, { "derez", derez }, { "width", 50.0f } }, sr, 128, 2);
            const auto l = n.run (noise (at (2.0), 0.3f, 5));
            return brightness (l, at (1.0), at (2.0));
        };
        EXPECT_LT (run (0.3f), 0.5 * run (1.0f)) << v;
    }
}

