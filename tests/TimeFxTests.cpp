// SPDX-License-Identifier: GPL-2.0-or-later
// Delay and Reverb behaviour.
#include "NodeRunner.h"

#include <cmath>
#include <random>
#include <string>

using namespace tubarig;
using tubarig::test::NodeRunner;

namespace
{
std::vector<float> noise (int length, float amp, unsigned seed)
{
    std::mt19937 rng (seed);
    std::uniform_real_distribution<float> dist (-amp, amp);
    std::vector<float> v (static_cast<std::size_t> (length));
    for (auto& x : v)
        x = dist (rng);
    return v;
}

double rmsOf (const std::vector<float>& v, std::size_t from, std::size_t to)
{
    double s = 0.0;
    for (std::size_t i = from; i < to; ++i)
        s += static_cast<double> (v[i]) * static_cast<double> (v[i]);
    return std::sqrt (s / static_cast<double> (to - from));
}

double db (double x) { return 20.0 * std::log10 (std::max (x, 1.0e-12)); }

/** RT60 from Schroeder backward integration, fitted between -5 and -25 dB. */
double rt60 (const std::vector<float>& l, const std::vector<float>& r, double sr)
{
    std::vector<double> edc (l.size());
    double acc = 0.0;
    for (std::size_t i = l.size(); i-- > 0;)
    {
        acc += static_cast<double> (l[i]) * static_cast<double> (l[i]) + static_cast<double> (r[i]) * static_cast<double> (r[i]);
        edc[i] = acc;
    }
    std::size_t i5 = 0, i25 = 0;
    for (std::size_t i = 0; i < edc.size(); ++i)
    {
        const double level = 10.0 * std::log10 (edc[i] / edc[0]);
        if (i5 == 0 && level <= -5.0)
            i5 = i;
        if (level <= -25.0)
        {
            i25 = i;
            break;
        }
    }
    if (i5 == 0 || i25 <= i5)
        return 0.0;
    return 60.0 / 20.0 * static_cast<double> (i25 - i5) / sr;
}
} // namespace

//==============================================================================
TEST (Delay, EchoesAtTheSetTimeAndDecays)
{
    const double sr = 48000.0;
    NodeRunner d ("Delay", "Digital", { { "time_ms", 250.0f }, { "feedback", 50.0f }, { "bar_boost_db", 0.0f }, { "hp_hz", 20.0f }, { "lp_hz", 16000.0f } }, sr, 64);

    // A 10 ms Hann-windowed 500 Hz burst: inside the loop filters' passband
    std::vector<float> in (48000, 0.0f);
    for (int i = 0; i < 480; ++i)
        in[static_cast<std::size_t> (i)] = static_cast<float> (0.25 * (1.0 - std::cos (2.0 * 3.141592653589793 * i / 480.0))
                                                              * std::sin (2.0 * 3.141592653589793 * 500.0 * i / sr));
    const auto out = d.runWet (in);  // the echoes; d.dry is the input

    // Energy centroid and level of each echo (the direct sound on the dry outlet)
    auto echoIn = [&] (const std::vector<float>& v, std::size_t from, std::size_t to, double& centroid) {
        double e = 0.0, m = 0.0;
        for (std::size_t i = from; i < to; ++i)
        {
            const double p = static_cast<double> (v[i]) * static_cast<double> (v[i]);
            e += p;
            m += p * static_cast<double> (i);
        }
        centroid = m / e;
        return std::sqrt (e);
    };
    const auto echo = [&] (std::size_t from, std::size_t to, double& centroid) { return echoIn (out, from, to, centroid); };
    double c0 = 0, c1 = 0, c2 = 0;
    const double direct = echoIn (d.dry, 0, 2000, c0);
    EXPECT_LT (rmsOf (out, 0, 2000), 1.0e-9);  // no dry on the wet outlet
    const double first = echo (11000, 14000, c1);
    const double second = echo (23000, 26000, c2);
    EXPECT_NEAR (c1 - c0, 12000.0, 1.0);
    EXPECT_NEAR (c2 - c0, 24000.0, 2.0);
    EXPECT_NEAR (first / direct, 1.0, 0.02);   // unity wet (send 0 dB), unity dry
    EXPECT_NEAR (second / first, 0.5, 0.03);   // feedback 50 %
}

TEST (Delay, OverUnityFeedbackIsLimited)
{
    NodeRunner d ("Delay", "Digital", { { "time_ms", 40.0f }, { "feedback", 120.0f }, { "limit_db", -6.0f } }, 48000.0, 64);
    auto in = noise (4800, 0.5f, 3);
    in.resize (48000 * 4, 0.0f);
    const auto out = d.runWet (in);
    float peak = 0.0f;
    for (std::size_t i = 24000; i < out.size(); ++i)  // after the input and its first echoes
    {
        ASSERT_TRUE (std::isfinite (out[i]));
        peak = std::max (peak, std::abs (out[i]));
    }
    EXPECT_LT (peak, 0.505f);                            // the loop never exceeds the -6 dB ceiling
    EXPECT_GT (rmsOf (out, out.size() - 4800, out.size()), 0.05);  // still self-oscillating
}

TEST (Delay, FreezeHoldsAndReleases)
{
    const double sr = 48000.0;
    NodeRunner d ("Delay", "Digital", { { "time_ms", 300.0f }, { "feedback", 30.0f } }, sr, 64);
    d.runWet (noise (24000, 0.3f, 4));  // fill the line
    d.set ("freeze", 1.0f);
    const auto wet = d.runWet (noise (96000, 0.3f, 5));  // new input must not get in
    const double early = rmsOf (wet, 24000, 48000), late = rmsOf (wet, 72000, 96000);
    EXPECT_GT (early, 0.05);
    EXPECT_NEAR (db (late), db (early), 1.0);  // held, not decaying

    d.set ("freeze", 0.0f);
    const auto released = d.runWet (std::vector<float> (96000, 0.0f));
    EXPECT_LT (db (rmsOf (released, 72000, 96000)), db (early) - 30.0);  // feedback 30 % decays fast
}

//==============================================================================
TEST (Reverb, DecayMatchesSetting)
{
    const double sr = 48000.0;
    for (const char* variant : { "Plate", "Freeverb" })
        for (const float decay : { 1.5f, 4.0f })
        {
            NodeRunner r ("Reverb", variant, { { "mix", 50.0f }, { "decay_s", decay }, { "predelay_ms", 0.0f }, { "damp_hz", 16000.0f } }, sr, 128, 2);
            std::vector<float> in (static_cast<std::size_t> (sr * static_cast<double> (decay) * 1.5), 0.0f);
            in[0] = 1.0f;
            auto l = r.run (in);
            auto rr = r.right;
            l[0] -= 1.0f;  // remove the dry impulse
            rr[0] -= 1.0f;
            const double measured = rt60 (l, rr, sr);
            EXPECT_NEAR (measured, static_cast<double> (decay), static_cast<double> (decay) * 0.3) << variant << " decay " << decay;
        }
}

TEST (Reverb, MonoInStereoOutAndMixZeroIsDry)
{
    for (const char* variant : { "Plate", "Freeverb" })
    {
        NodeRunner r ("Reverb", variant, { { "mix", 0.0f } }, 48000.0, 64, 2);
        const auto in = noise (9600, 0.5f, 6);
        const auto l = r.run (in);
        for (std::size_t i = 0; i < in.size(); ++i)
        {
            ASSERT_EQ (l[i], in[i]) << variant;
            ASSERT_EQ (r.right[i], in[i]) << variant;
        }

        // Fully wet: the two sides differ (it is stereo) and there is a tail
        r.set ("mix", 100.0f);
        const auto wetL = r.run (in);
        double diff = 0.0;
        for (std::size_t i = 4800; i < wetL.size(); ++i)
            diff += std::abs (static_cast<double> (wetL[i] - r.right[i]));
        EXPECT_GT (diff, 1.0) << variant;
    }
}

TEST (TimeFx, SurviveRatesAndOddBlockSizes)
{
    const auto loud = noise (12000, 1.0f, 7);
    for (const char* type : { "Delay", "Reverb:Plate", "Reverb:Freeverb" })
        for (const double sr : { 44100.0, 48000.0, 96000.0 })
            for (const int block : { 1, 7, 64, 333, 2048 })
            {
                const std::string t (type);
                const auto colon = t.find (':');
                const std::string name = t.substr (0, colon);
                const std::string variant = colon == std::string::npos ? "Digital" : t.substr (colon + 1);
                std::vector<std::pair<const char*, float>> params;
                if (name == "Delay")
                    params = { { "time_ms", 1.0f }, { "feedback", 120.0f } };  // shortest time, over-unity
                NodeRunner fx (name.c_str(), variant.c_str(), params, sr, block, 2);
                const auto out = fx.get().getInfo().dryWetOutputs ? fx.runWet (loud) : fx.run (loud);
                for (std::size_t i = 0; i < out.size(); ++i)
                    ASSERT_TRUE (std::isfinite (out[i]) && std::abs (out[i]) < 8.0f && std::isfinite (fx.right[i]))
                        << type << " " << sr << " " << block;
            }
}

TEST (TimeFx, BypassRingsOutThenStops)
{
    NodeRunner r ("Reverb", "Plate", { { "mix", 50.0f }, { "decay_s", 1.0f } }, 48000.0, 64, 2);
    r.run (noise (24000, 0.3f, 8));
    r.set ("bypass", 1.0f);
    const auto in = noise (48000 * 3, 0.3f, 9);
    const auto out = r.run (in);

    // 100 ms in: dry passes at unity and the tail still sounds on top of it
    std::vector<float> tail (out.size());
    for (std::size_t i = 0; i < out.size(); ++i)
        tail[i] = out[i] - in[i];
    EXPECT_GT (rmsOf (tail, 4800, 9600), 0.01);
    // Seconds later the tail is gone and the block has stopped: output is exactly the dry input
    for (std::size_t i = out.size() - 4800; i < out.size(); ++i)
        ASSERT_EQ (out[i], in[i]);
}
