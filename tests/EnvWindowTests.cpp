// SPDX-License-Identifier: GPL-2.0-or-later
// Env Window: the port of SousaFX's jb.crossfade position logic, and the Crossfade it drives
// (A Linear, B Equal power; plan: ~/Documents/JB_crossfade_port/TUBARIG_PORT_PLAN.md).
#include "engine/graph/BlockRegistry.h"
#include "engine/graph/Engine.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <complex>
#include <string>
#include <vector>

using namespace tubarig;

namespace
{
constexpr double pi = 3.141592653589793;

/** Runs an Env Window. `env` / `gate` feed its inlets (connected when given; `gateBuffer`
    feeds the gating inlet's buffer without connecting it). */
struct WindowRun
{
    std::vector<std::pair<const char*, float>> params;
    const std::vector<float>* env = nullptr;
    const std::vector<float>* gate = nullptr;
    const std::vector<float>* gateBuffer = nullptr;
    std::size_t length = 0;
    double sr = 48000.0;
    int block = 64;
    float analysisEnvelope = 0.0f;  // linear amplitude
};

std::vector<float> runWindow (const WindowRun& r)
{
    auto node = BlockRegistry::getInstance().create ("Env Window", "");
    EXPECT_NE (node, nullptr);
    for (const auto& [id, value] : r.params)
    {
        EXPECT_GE (node->findParam (id), 0) << id;
        node->setParam (node->findParam (id), value);
    }
    node->prepareNode (r.sr, r.block);
    ChannelBuffer envBuf, gateBuf, outBuf;
    envBuf.allocate (1, r.block);
    gateBuf.allocate (1, r.block);
    outBuf.allocate (1, r.block);
    AnalysisContext an;
    an.envelope = r.analysisEnvelope;
    ControlPorts control;
    control.analysis = &an;
    const auto* gateSource = r.gate != nullptr ? r.gate : r.gateBuffer;
    std::vector<float> out (r.length);
    for (std::size_t pos = 0; pos < r.length; pos += static_cast<std::size_t> (r.block))
    {
        const int n = static_cast<int> (std::min<std::size_t> (static_cast<std::size_t> (r.block), r.length - pos));
        envBuf.clear (n);
        gateBuf.clear (n);
        if (r.env != nullptr)
            std::copy_n (r.env->data() + pos, n, envBuf.channel (0));
        if (gateSource != nullptr)
            std::copy_n (gateSource->data() + pos, n, gateBuf.channel (0));
        AudioPorts audio;
        audio.inputs[0] = &envBuf;
        audio.inputs[1] = &gateBuf;
        audio.connected[0] = r.env != nullptr;
        audio.connected[1] = r.gate != nullptr;
        audio.numInputs = 2;
        audio.outputs[0] = &outBuf;
        audio.numOutputs = 1;
        node->processNode (audio, control, n);
        std::copy_n (outBuf.channel (0), n, out.data() + pos);
    }
    return out;
}

/** SousaFX's jb.crossfade, word for word in RNBO's semantics (slide, rampsmooth with its
    delta, scale's safediv, clip, clamp) and its 48 kHz sample counts. Its smoothers start on
    their targets (the port's one deviation at load). Returns the patch's position (1 = dry). */
struct PatchReference
{
    // Inputs as the patch has them: bipolar position, xfade_env_sens, enable transient helper
    double position = 0.0, sens = 0.5, helperEnable = 1.0;
    double loBase = 2.0, hiBase = 98.0;  // the flonums, in %
    double loSlid = 0.0, hiSlid = 0.0, helper = 0.0, rampPrev = 0.0, rampIndex = 0.0, rampInc = 0.0, deltaPrev = 0.0;

    void targets (double& lo, double& hi) const
    {
        const double pp = std::clamp (position, 0.0, 1.0), pn = std::clamp (position, -1.0, 0.0);
        // scale 0. 1. 0. (100 - lo) and scale 0. -1. 0. -hi, into pak, list.sum, * 0.01
        const double up = pp * (100.0 - loBase), down = pn * hiBase;
        lo = (loBase + down + up) * 0.01;
        hi = (hiBase + down + up) * 0.01;
    }
    static double scaled (double x, double lo, double hi)
    {
        const double inscale = (hi - lo) != 0.0 ? 1.0 / (hi - lo) : 0.0;
        return std::clamp ((x - lo) * inscale, 0.063, 1.0);  // scale~ 0..1 then clamp~ 0.063 1
    }
    void start()
    {
        targets (loSlid, hiSlid);
        rampPrev = deltaPrev = scaled (0.0, loSlid, hiSlid);
    }
    double step (double envelope, double gating)
    {
        double lo = 0.0, hi = 0.0;
        targets (lo, hi);
        loSlid += (lo - loSlid) / 2400.0;  // slide~ 2400 2400
        hiSlid += (hi - hiSlid) / 2400.0;
        const double toHelper = std::clamp (gating * helperEnable, 0.0, 1.0) * hiSlid;
        helper += (toHelper > helper ? 1.0 : 1.0 / 12000.0) * (toHelper - helper);  // slide~ 0 12000
        const double sum = helper + envelope * sens * 2.0;
        const double x = std::clamp (sum, 0.0, hiSlid);
        const double y = scaled (x, loSlid, hiSlid);
        // rampsmooth~ 6000 6000 (125 ms at 48 kHz)
        const double n = 6000.0;
        if (y - deltaPrev != 0.0)
        {
            if (y > rampPrev)
            {
                rampIndex = n;
                rampInc = (y - rampPrev) / n;
            }
            else if (y < rampPrev)
            {
                rampIndex = n;
                rampInc = (y - rampPrev) / n;
            }
        }
        deltaPrev = y;
        if (rampIndex > 0.0)
        {
            rampPrev += rampInc;
            rampIndex -= 1.0;
        }
        else
            rampPrev = y;
        return rampPrev;
    }
};

/** Note-like envelopes (0..1) and the gate signal they give (1 = shut, a 5 ms slew). */
void testSignals (double sr, std::size_t length, std::vector<float>& env, std::vector<float>& gate)
{
    env.assign (length, 0.0f);
    gate.assign (length, 1.0f);
    double g = 1.0;
    const double slew = 1.0 / (0.005 * sr);
    for (std::size_t i = 0; i < length; ++i)
    {
        const double t = static_cast<double> (i) / sr;
        double e = 0.0;
        if (t >= 0.3 && t < 0.32)
            e = 0.9 * (t - 0.3) / 0.02;
        else if (t >= 0.32 && t < 1.3)
            e = 0.35 + 0.55 * std::exp (-(t - 0.32) / 0.3);
        else if (t >= 1.3 && t < 1.4)
            e = (0.35 + 0.55 * std::exp (-0.98 / 0.3)) * (1.4 - t) / 0.1;
        else if (t >= 1.7 && t < 2.6)
            e = 0.5 + 0.45 * std::sin (2.0 * pi * 1.3 * (t - 1.7));
        env[i] = static_cast<float> (e);
        const double target = e < 0.05 ? 1.0 : 0.0;
        g += std::clamp (target - g, -slew, slew);
        gate[i] = static_cast<float> (g);
    }
}

double settledMean (const std::vector<float>& v, std::size_t from)
{
    double s = 0.0;
    for (std::size_t i = from; i < v.size(); ++i)
        s += static_cast<double> (v[i]);
    return s / static_cast<double> (v.size() - from);
}
} // namespace

//==============================================================================
TEST (EnvWindow, MatchesThePatch)
{
    constexpr double sr = 48000.0;
    const auto length = static_cast<std::size_t> (3.0 * sr);
    std::vector<float> env, gate;
    testSignals (sr, length, env, gate);

    const auto compare = [&] (float position, float sens, float helper, int block) {
        WindowRun r;
        r.params = { { "position", position }, { "env_sens", sens }, { "helper", helper } };
        r.env = &env;
        r.gate = &gate;
        r.length = length;
        r.block = block;
        const auto out = runWindow (r);

        PatchReference patch;
        patch.position = static_cast<double> (position) * 0.01;
        patch.sens = static_cast<double> (sens) * 0.01;
        patch.helperEnable = static_cast<double> (helper) * 0.01;
        patch.start();
        double worst = 0.0;
        for (std::size_t i = 0; i < length; ++i)
        {
            const double dry = patch.step (static_cast<double> (env[i]), static_cast<double> (gate[i]));
            worst = std::max (worst, std::abs (static_cast<double> (out[i]) - (1.0 - dry)));
        }
        EXPECT_LT (worst, 1.0e-6) << "position " << position << " sens " << sens << " helper " << helper << " block " << block;
    };
    for (const float position : { -100.0f, -50.0f, 0.0f, 50.0f, 100.0f })
        for (const float sens : { 0.0f, 50.0f, 100.0f })
            for (const float helper : { 0.0f, 100.0f })
                compare (position, sens, helper, 64);
    for (const int block : { 1, 7, 333, 2048 })
        compare (30.0f, 50.0f, 100.0f, block);
}

// Helper release, the window's glide and Smooth are times, the same at every rate
TEST (EnvWindow, TimesHoldAtEveryRate)
{
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
    {
        const auto at = [&] (double seconds) { return static_cast<std::size_t> (seconds * sr); };

        // Helper release: gate shut for 0.5 s, then open, envelope 0, Smooth 1 ms. The helper
        // falls as hi x exp (-t / 250 ms); the output (1 - (h - lo) / (hi - lo)) crosses 0.5
        // when exp (-t / tau) = 0.5 / 0.98: t = 0.6729 tau = 168.2 ms
        {
            const std::size_t length = at (1.2);
            std::vector<float> env (length, 0.0f), gate (length, 0.0f);
            std::fill (gate.begin(), gate.begin() + static_cast<std::ptrdiff_t> (at (0.5)), 1.0f);
            WindowRun r;
            r.params = { { "smooth_ms", 1.0f } };
            r.env = &env;
            r.gate = &gate;
            r.length = length;
            r.sr = sr;
            const auto out = runWindow (r);
            EXPECT_NEAR (out[at (0.49)], 0.0f, 1.0e-6f) << sr;
            std::size_t cross = at (0.5);
            while (cross < length && out[cross] < 0.5f)
                ++cross;
            const double ms = 1000.0 * static_cast<double> (cross - at (0.5)) / sr;
            EXPECT_NEAR (ms, -250.0 * std::log (0.5 / 0.98), 1.5) << sr;
        }

        // Window glide: Position -100 -> +100 % with the envelope at 0. The window's bottom goes
        // 1 - 1.96 exp (-t / 50 ms); the output (1 + lo / 0.96) crosses 0.5 at 50 ln (1.96 / 1.48)
        {
            const std::size_t first = at (0.3), length = at (0.6);
            std::vector<float> env (length, 0.0f);
            auto node = BlockRegistry::getInstance().create ("Env Window", "");
            node->setParam (node->findParam ("position"), -100.0f);
            node->setParam (node->findParam ("smooth_ms"), 1.0f);
            node->prepareNode (sr, 64);
            ChannelBuffer envBuf, gateBuf, outBuf;
            envBuf.allocate (1, 64);
            gateBuf.allocate (1, 64);
            outBuf.allocate (1, 64);
            std::vector<float> out (length);
            std::size_t start = 0;
            for (std::size_t pos = 0; pos < length; pos += 64)
            {
                if (pos >= first && start == 0)
                {
                    node->setParam (node->findParam ("position"), 100.0f);
                    start = pos;
                }
                const int n = static_cast<int> (std::min<std::size_t> (64, length - pos));
                envBuf.clear (n);
                gateBuf.clear (n);
                AudioPorts audio;
                audio.inputs[0] = &envBuf;
                audio.inputs[1] = &gateBuf;
                audio.connected[0] = true;
                audio.numInputs = 2;
                audio.outputs[0] = &outBuf;
                audio.numOutputs = 1;
                ControlPorts control;
                node->processNode (audio, control, n);
                std::copy_n (outBuf.channel (0), n, out.data() + pos);
            }
            EXPECT_NEAR (out[start - 1], 0.0f, 1.0e-6f) << sr;
            std::size_t cross = start;
            while (cross < length && out[cross] < 0.5f)
                ++cross;
            const double ms = 1000.0 * static_cast<double> (cross - start) / sr;
            EXPECT_NEAR (ms, 50.0 * std::log (1.96 / 1.48), 1.2) << sr;
            EXPECT_NEAR (out.back(), 0.937f, 1.0e-5f) << sr;
        }

        // Smooth: a step of the envelope 0 -> 0.5 at 0.3 s is a straight 125 ms line from the
        // ceiling (0.937) to 0.5
        {
            const std::size_t step = at (0.3), length = at (0.6);
            std::vector<float> env (length, 0.0f);
            std::fill (env.begin() + static_cast<std::ptrdiff_t> (step), env.end(), 0.5f);
            WindowRun r;
            r.env = &env;
            r.length = length;
            r.sr = sr;
            const auto out = runWindow (r);
            const double target = 1.0 - (0.5 - 0.02) / 0.96;
            EXPECT_NEAR (out[step - 1], 0.937f, 1.0e-5f) << sr;
            EXPECT_NEAR (static_cast<double> (out[step + at (0.0625)]), 0.5 * (0.937 + target), 0.003) << sr;
            EXPECT_GT (static_cast<double> (out[step + at (0.120)]), target + 1.0e-4) << sr;
            EXPECT_NEAR (static_cast<double> (out[step + at (0.126)]), target, 1.0e-6) << sr;
        }
    }
}

// Position slides the window; the ceiling; Top stays above Bottom
TEST (EnvWindow, WindowPositionAndCeiling)
{
    constexpr double sr = 48000.0;
    const auto length = static_cast<std::size_t> (1.0 * sr), settled = static_cast<std::size_t> (0.8 * sr);
    const auto level = [&] (std::vector<std::pair<const char*, float>> params, float e) {
        std::vector<float> env (length, e);
        WindowRun r;
        r.params = std::move (params);
        r.env = &env;
        r.length = length;
        return settledMean (runWindow (r), settled);
    };
    for (const float e : { 0.0f, 0.3f, 0.6f, 1.0f })
    {
        EXPECT_NEAR (level ({ { "position", -100.0f } }, e), 0.0, 1.0e-6) << e;      // always dry
        EXPECT_NEAR (level ({ { "position", 100.0f } }, e), 0.937, 1.0e-5) << e;     // always wet (the ceiling)
    }
    // Position 0: 0.02..0.98 maps straight onto wet..dry; above Top it is fully dry
    for (const double e : { 0.2, 0.5, 0.9 })
        EXPECT_NEAR (level ({}, static_cast<float> (e)), 1.0 - (e - 0.02) / 0.96, 1.0e-5) << e;
    EXPECT_NEAR (level ({}, 0.99f), 0.0, 1.0e-6);
    EXPECT_NEAR (level ({}, 0.0f), 0.937, 1.0e-5);
    EXPECT_NEAR (level ({ { "ceiling", 100.0f } }, 0.0f), 1.0, 1.0e-6);
    // Env sens 100 % doubles the envelope
    EXPECT_NEAR (level ({ { "env_sens", 100.0f } }, 0.25f), 1.0 - (0.5 - 0.02) / 0.96, 1.0e-5);
    // Position +50 %: the window is [0.51, 1.47]
    EXPECT_NEAR (level ({ { "position", 50.0f } }, 1.0f), 1.0 - (1.0 - 0.51) / 0.96, 1.0e-5);
    // Top below Bottom is held 1 % above it: [0.5, 0.51]
    EXPECT_NEAR (level ({ { "bottom", 50.0f }, { "top", 20.0f } }, 0.505f), 0.5, 1.0e-4);
}

// The transient helper: dry while the gate is shut, letting go when it opens
TEST (EnvWindow, HelperHoldsDryWhileTheGateIsShut)
{
    constexpr double sr = 48000.0;
    const auto at = [&] (double s) { return static_cast<std::size_t> (s * sr); };
    const std::size_t length = at (4.0);
    std::vector<float> env (length, 0.5f), gate (length, 0.0f), ones (length, 1.0f);
    std::fill (gate.begin(), gate.begin() + static_cast<std::ptrdiff_t> (at (1.0)), 1.0f);
    const double open = 1.0 - (0.5 - 0.02) / 0.96;  // 0.5

    WindowRun r;
    r.env = &env;
    r.gate = &gate;
    r.length = length;
    const auto helped = runWindow (r);
    EXPECT_NEAR (helped[at (0.9)], 0.0f, 1.0e-6f);                           // held dry
    EXPECT_LT (static_cast<double> (helped[at (1.1)]), 0.2);                // still letting go
    EXPECT_NEAR (static_cast<double> (helped.back()), open, 1.0e-4);        // then the envelope's place
    for (std::size_t i = at (1.0) + 1; i < length; ++i)
        ASSERT_GE (helped[i] + 1.0e-7f, helped[i - 1]);                     // rising steadily

    r.params = { { "helper", 0.0f } };
    const auto off = runWindow (r);
    EXPECT_NEAR (static_cast<double> (off[at (0.9)]), open, 1.0e-4);         // no helper at 0 %

    // Unwired gating: no helper, whatever its (engine-silenced) buffer holds
    r.params = {};
    r.gate = nullptr;
    r.gateBuffer = &ones;
    const auto unwired = runWindow (r);
    EXPECT_NEAR (static_cast<double> (unwired[at (0.9)]), open, 1.0e-4);
}

// Unwired, the envelope is the tuba's (-60..0 dBFS -> 0..1); wired, the inlet replaces it
TEST (EnvWindow, TubaEnvelopeUnlessTheInletIsWired)
{
    constexpr double sr = 48000.0;
    const auto length = static_cast<std::size_t> (1.0 * sr), settled = static_cast<std::size_t> (0.8 * sr);
    WindowRun r;
    r.length = length;
    r.analysisEnvelope = static_cast<float> (std::pow (10.0, -30.0 / 20.0));  // -30 dBFS = 0.5
    EXPECT_NEAR (settledMean (runWindow (r), settled), 1.0 - (0.5 - 0.02) / 0.96, 1.0e-5);
    std::vector<float> env (length, 0.2f);
    r.env = &env;
    EXPECT_NEAR (settledMean (runWindow (r), settled), 1.0 - (0.2 - 0.02) / 0.96, 1.0e-5);
}

//==============================================================================
namespace
{
RigDescription::Node rigNode (std::string id, std::string type, std::string variant = {}, std::vector<std::pair<std::string, float>> params = {})
{
    return { std::move (id), std::move (type), std::move (variant), std::move (params) };
}

/** Amplitude of a frequency over [from, to) seconds (Hann-windowed single-bin DFT). */
double amplitudeAt (const std::vector<float>& v, double hz, double from, double to, double sr)
{
    const auto a = static_cast<std::size_t> (from * sr), b = static_cast<std::size_t> (to * sr);
    std::complex<double> sum;
    double weights = 0.0;
    for (std::size_t i = a; i < b; ++i)
    {
        const double w = 0.5 - 0.5 * std::cos (2.0 * pi * static_cast<double> (i - a) / static_cast<double> (b - a));
        sum += w * static_cast<double> (v[i]) * std::polar (1.0, -2.0 * pi * hz * static_cast<double> (i) / sr);
        weights += w;
    }
    return 2.0 * std::abs (sum) / weights;
}
} // namespace

// The SousaFX rig: Input -> Noise Gate (dry, on A), a wet sound on B, isGating -> Env Window ->
// the Crossfade (A Linear, B Equal power). Between notes only the dry; a note starts dry and moves into the wet; a
// loud note stays nearer the dry
TEST (EnvWindow, DrivesAJbCrossfadeFromTheNoiseGate)
{
    constexpr double sr = 48000.0;
    const auto length = static_cast<std::size_t> (4.8 * sr);
    std::vector<float> tuba (length), wet (length);
    for (std::size_t i = 0; i < length; ++i)
    {
        const double t = static_cast<double> (i) / sr;
        const auto note = [&] (double start, double end, double amp) {
            if (t < start || t >= end)
                return 0.0;
            const double fade = std::min ({ 1.0, (t - start) / 0.01, (end - t) / 0.01 });
            return amp * fade * std::sin (2.0 * pi * 55.0 * t);
        };
        tuba[i] = static_cast<float> (note (0.8, 2.0, 0.03) + note (2.8, 4.0, 0.5));
        wet[i] = static_cast<float> (0.5 * std::sin (2.0 * pi * 1000.0 * t));
    }

    RigDescription rig;
    rig.nodes = { rigNode ("in", "Input", {}, { { "hpf_hz", 0.0f } }),
                  rigNode ("gate", "Noise Gate"),
                  rigNode ("wet", "Input", {}, { { "hpf_hz", 0.0f }, { "channel", 1.0f } }),
                  rigNode ("win", "Env Window"),
                  rigNode ("fade", "Crossfade", "A/B", { { "fade_a", 1.0f } }),
                  rigNode ("out", "Output") };
    rig.cords = { { "in", "gate", 0, 0 }, { "gate", "fade", 0, 0 }, { "wet", "fade", 0, 1 },
                  { "gate", "win", 1, 1 }, { "win", "fade", 0, 2 }, { "fade", "out", 0, 0 } };
    Engine engine;
    engine.prepare (sr, 64);
    ASSERT_EQ (engine.setRigNow (rig), "");
    std::vector<float> outL (length), outR (length);
    for (std::size_t pos = 0; pos < length; pos += 64)
    {
        const int n = static_cast<int> (std::min<std::size_t> (64, length - pos));
        const float* in[] = { tuba.data() + pos, wet.data() + pos };
        float* out[] = { outL.data() + pos, outR.data() + pos };
        engine.process (in, 2, out, 2, n);
    }
    // The wet's gain is sin (q x 90 degrees) (B Equal power): read it from the 1 kHz tone (amplitude 0.5)
    const auto wetGain = [&] (double from, double to) { return amplitudeAt (outL, 1000.0, from, to, sr) / 0.5; };
    EXPECT_LT (wetGain (0.5, 0.8), 0.01);   // silence: dry only
    EXPECT_LT (wetGain (0.8, 0.85), 0.3);   // a note starts dry
    // A quiet note (-30.5 dBFS: about 0.49 on the 0..1 scale) settles near q = 0.51
    const double quiet = wetGain (1.6, 1.95);
    EXPECT_NEAR (quiet, std::sin (0.5 * pi * (1.0 - (0.4916 - 0.02) / 0.96)), 0.08);
    EXPECT_LT (wetGain (2.5, 2.8), 0.01);   // silence again
    // A loud one (-6 dBFS: about 0.90) stays nearer the dry
    const double loud = wetGain (3.6, 3.95);
    EXPECT_NEAR (loud, std::sin (0.5 * pi * (1.0 - (0.8997 - 0.02) / 0.96)), 0.08);
    EXPECT_LT (loud, quiet - 0.2);
}
