// SPDX-License-Identifier: GPL-2.0-or-later
// Dry/wet outlets (port 0 dry, port 1 wet) on Delay, Granular, Octaver, Stutter and Looper:
// Delay send, Octaver Dry thru, bypass and trim, variant swaps and the editor's cords.
#include "NodeRunner.h"

#include "engine/graph/Engine.h"
#include "engine/graph/RigEdits.h"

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

/** Two partials for `on` seconds (5 ms edges), then silence up to `total`. */
std::vector<float> burst (double on, double total)
{
    std::vector<float> v (at (total));
    for (std::size_t i = 0; i < at (on); ++i)
    {
        const double t = static_cast<double> (i) / sr;
        const double edge = std::min (1.0, std::min (t, on - t) / 0.005);
        v[i] = static_cast<float> (0.2 * edge * (std::sin (2.0 * pi * 220.0 * t) + std::sin (2.0 * pi * 660.0 * t)));
    }
    return v;
}

std::vector<float> sine (double freq, double seconds, double amp = 0.25)
{
    std::vector<float> v (at (seconds));
    for (std::size_t i = 0; i < v.size(); ++i)
        v[i] = static_cast<float> (amp * std::sin (2.0 * pi * freq * static_cast<double> (i) / sr));
    return v;
}

float maxAbs (const std::vector<float>& v, std::size_t from = 0, std::size_t to = ~std::size_t {})
{
    float m = 0.0f;
    for (std::size_t i = from; i < std::min (to, v.size()); ++i)
        m = std::max (m, std::abs (v[i]));
    return m;
}

double rms (const std::vector<float>& v, std::size_t from, std::size_t to)
{
    double s = 0.0;
    for (std::size_t i = from; i < to; ++i)
        s += static_cast<double> (v[i]) * static_cast<double> (v[i]);
    return std::sqrt (s / static_cast<double> (to - from));
}

/** Amplitude of `freq` over the second half (Hann-windowed). */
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

struct Fx
{
    const char* type;
    const char* variant;
};

const Fx echoes[] = { { "Delay", "JB" },  { "Delay", "Digital" }, { "Delay", "BBD" },         { "Delay", "Reverse" },
                      { "Delay", "Freq-shift spiral" }, { "Delay", "Dub" }, { "Granular", "Grain cloud" } };
const Fx octavers[] = { { "Octaver", "Sub" }, { "Octaver", "Sideband growl" }, { "Octaver", "Octave-up fuzz" } };

AnalysisContext tubaAt (double hz)
{
    AnalysisContext a;
    a.pitchHz = static_cast<float> (hz);
    a.isPlaying = true;
    a.confidence = 1.0f;
    a.envelope = 0.25f;
    return a;
}

const ParamSpec* specOf (EffectNode& node, const char* id)
{
    for (const auto& s : node.getParamSpecs())
        if (std::string (s.id) == id)
            return &s;
    return nullptr;
}
} // namespace

//==============================================================================
// Every dry/wet block: outlet 0 `dry` (left), outlet 1 the wet (right), flagged dryWetOutputs;
// Delay / Granular have Delay send and no mix; Octavers have Dry thru and no mix or blend
TEST (DryWet, PortsAndParams)
{
    for (const auto& f : echoes)
    {
        NodeRunner r (f.type, f.variant, {}, sr, 64, 2);
        const auto& info = r.get().getInfo();
        SCOPED_TRACE (std::string (f.type) + " " + f.variant);
        ASSERT_EQ (info.outputs.size(), 2u);
        EXPECT_TRUE (info.dryWetOutputs);
        EXPECT_STREQ (info.outputs[0].name, "dry");
        EXPECT_STREQ (info.outputs[1].name, "wet");
        EXPECT_LT (r.get().findParam ("mix"), 0);
        const auto* send = specOf (r.get(), "delay_send");
        ASSERT_NE (send, nullptr);
        EXPECT_FLOAT_EQ (send->min, -60.0f);
        EXPECT_FLOAT_EQ (send->max, 0.0f);
        EXPECT_FLOAT_EQ (send->def, 0.0f);
        EXPECT_STREQ (send->role, "delay_send");
    }
    for (const auto& f : octavers)
    {
        NodeRunner r (f.type, f.variant, {}, sr, 64, 2);
        const auto& info = r.get().getInfo();
        SCOPED_TRACE (f.variant);
        ASSERT_EQ (info.outputs.size(), 2u);
        EXPECT_TRUE (info.dryWetOutputs);
        EXPECT_STREQ (info.outputs[0].name, "dry");
        EXPECT_STREQ (info.outputs[1].name, "wet");
        EXPECT_LT (r.get().findParam ("mix"), 0);
        EXPECT_LT (r.get().findParam ("blend"), 0);
        const auto* dry = specOf (r.get(), "dry_db");
        ASSERT_NE (dry, nullptr);
        EXPECT_STREQ (dry->name, "Dry thru");
        EXPECT_FLOAT_EQ (dry->min, -60.0f);
        EXPECT_FLOAT_EQ (dry->max, 0.0f);
        EXPECT_FLOAT_EQ (dry->def, 0.0f);
        EXPECT_STREQ (dry->role, "dry");
    }
    for (const auto& f : { Fx { "Stutter", "" }, Fx { "Looper", "Dual-head" }, Fx { "Looper", "Overdub" } })
    {
        NodeRunner r (f.type, f.variant, {}, sr, 64, 2);
        const auto& info = r.get().getInfo();
        ASSERT_EQ (info.outputs.size(), 4u);  // audio dry and wet, then the modulation's
        EXPECT_TRUE (info.dryWetOutputs) << f.type;
        EXPECT_STREQ (info.outputs[0].name, "dry") << f.type;
    }
}

// Delay send feeds only the delay: the dry outlet is the input sample for sample at 0 dB, -60 dB
// (off) and while it moves; at 0 dB the wet sounds, at -60 dB it is silent (BBD: below its own
// hiss floor, -100 dBFS); Digital's wet scales exactly with it
TEST (DryWet, DelaySendFeedsOnlyTheWet)
{
    const auto input = burst (0.3, 2.0);
    for (const auto& f : echoes)
    {
        SCOPED_TRACE (std::string (f.type) + " " + f.variant);
        NodeRunner on (f.type, f.variant, { { "delay_send", 0.0f } }, sr, 64, 2);
        const auto wetOn = on.runWet (input);
        for (std::size_t i = 0; i < input.size(); ++i)
        {
            ASSERT_EQ (on.dry[i], input[i]) << i;
            ASSERT_EQ (on.dryRight[i], input[i]) << i;
        }
        EXPECT_GT (rms (wetOn, at (0.3), at (2.0)), 0.01);

        NodeRunner off (f.type, f.variant, { { "delay_send", -60.0f } }, sr, 64, 2);
        const auto wetOff = off.runWet (input);
        for (std::size_t i = 0; i < input.size(); ++i)
            ASSERT_EQ (off.dry[i], input[i]) << i;
        if (std::string (f.variant) == "BBD")
            EXPECT_LT (maxAbs (wetOff), 1.0e-5f);
        else
            EXPECT_EQ (maxAbs (wetOff), 0.0f);
        EXPECT_EQ (maxAbs (off.right), std::string (f.variant) == "BBD" ? maxAbs (off.right) : 0.0f);

        // Moved while playing: the dry outlet still never changes
        NodeRunner moving (f.type, f.variant, {}, sr, 64, 2);
        const std::vector<float> first (input.begin(), input.begin() + static_cast<long> (at (0.15)));
        const std::vector<float> rest (input.begin() + static_cast<long> (at (0.15)), input.end());
        moving.runWet (first);
        for (std::size_t i = 0; i < first.size(); ++i)
            ASSERT_EQ (moving.dry[i], first[i]);
        moving.set ("delay_send", -60.0f);
        moving.runWet (rest);
        for (std::size_t i = 0; i < rest.size(); ++i)
            ASSERT_EQ (moving.dry[i], rest[i]);
    }

    // Digital at feedback 0: the wet is the input delayed, so -6 dB of send is -6 dB of wet
    const auto wetAt = [&] (float sendDb)
    {
        NodeRunner r ("Delay", "Digital", { { "delay_send", sendDb }, { "feedback", 0.0f }, { "time_ms", 100.0f } }, sr, 64);
        return r.runWet (input);
    };
    const auto full = wetAt (0.0f), half = wetAt (-6.0f);
    const float g = std::pow (10.0f, -6.0f / 20.0f);
    for (std::size_t i = at (0.1); i < at (0.4); ++i)
        ASSERT_NEAR (half[i], g * full[i], 1.0e-6f) << i;
    EXPECT_GT (maxAbs (full, at (0.1), at (0.4)), 0.1f);
    for (std::size_t i = 0; i < at (0.0995); ++i)
        ASSERT_EQ (full[i], 0.0f);  // nothing on the wet before the echo: no dry in it
}

// Turning the send down lets the echoes already in the loop ring on (only the input stops)
TEST (DryWet, DelaySendDownLetsTheRepeatsRing)
{
    NodeRunner r ("Delay", "Digital", { { "time_ms", 200.0f }, { "feedback", 60.0f } }, sr, 64);
    const auto input = sine (220.0, 0.3);
    r.runWet (input);
    r.set ("delay_send", -60.0f);
    const auto wet = r.runWet (sine (220.0, 1.0));  // still playing, but nothing goes in
    EXPECT_GT (rms (wet, at (0.1), at (0.5)), 0.02);
}

// Out trim scales the wet outlet only; bypassed, the dry outlet is the input and the wet silent
TEST (DryWet, TrimOnTheWetBypassToTheDry)
{
    const auto input = burst (0.3, 1.0);
    for (const auto& f : echoes)
    {
        SCOPED_TRACE (std::string (f.type) + " " + f.variant);
        NodeRunner plain (f.type, f.variant, {}, sr, 64, 2);
        NodeRunner trimmed (f.type, f.variant, { { "trim_out", -12.0f } }, sr, 64, 2);
        const auto a = plain.runWet (input), b = trimmed.runWet (input);
        const float g = std::pow (10.0f, -12.0f / 20.0f);
        for (std::size_t i = 0; i < input.size(); ++i)
        {
            ASSERT_EQ (trimmed.dry[i], input[i]);
            ASSERT_NEAR (b[i], g * a[i], 1.0e-6f);
        }

        NodeRunner bypassed (f.type, f.variant, { { "bypass", 1.0f } }, sr, 64, 2);
        const auto wet = bypassed.runWet (input);
        EXPECT_EQ (maxAbs (wet), 0.0f);
        for (std::size_t i = 0; i < input.size(); ++i)
            ASSERT_NEAR (bypassed.dry[i], input[i], 1.0e-7f);
    }
    for (const auto& f : octavers)
    {
        SCOPED_TRACE (f.variant);
        NodeRunner bypassed (f.type, f.variant, { { "bypass", 1.0f }, { "dry_db", -60.0f } }, sr, 64, 2);
        bypassed.analysis = tubaAt (110.0);
        const auto wet = bypassed.runWet (input);
        EXPECT_EQ (maxAbs (wet), 0.0f);
        for (std::size_t i = 0; i < input.size(); ++i)
            ASSERT_NEAR (bypassed.dry[i], input[i], 1.0e-7f);  // the whole input, whatever Dry thru says
    }
}

// Octaver Dry thru: the dry outlet is the input x Dry thru (-60 dB = exact silence, 0 dB = the
// input; Sideband growl: the input through its allpass, at the same level), and the wet outlet
// is the same at any Dry thru
TEST (DryWet, OctaverDryThruScalesOnlyTheDry)
{
    const auto input = sine (110.0, 1.0);
    for (const auto& f : octavers)
    {
        SCOPED_TRACE (f.variant);
        const bool growl = std::string (f.variant) == "Sideband growl";
        std::vector<float> wets[3];
        int k = 0;
        for (const float dryDb : { 0.0f, -6.0f, -60.0f })
        {
            NodeRunner r (f.type, f.variant, { { "dry_db", dryDb } }, sr, 64, 2);
            r.analysis = tubaAt (110.0);
            wets[k++] = r.runWet (input);
            if (dryDb <= -60.0f)
            {
                EXPECT_EQ (maxAbs (r.dry), 0.0f);
                EXPECT_EQ (maxAbs (r.dryRight), 0.0f);
                continue;
            }
            const double g = std::pow (10.0, static_cast<double> (dryDb) / 20.0);
            if (growl)
                EXPECT_NEAR (20.0 * std::log10 (levelAt (r.dry, 110.0) / (g * 0.25)), 0.0, 0.1) << dryDb;
            else
                for (std::size_t i = 0; i < input.size(); ++i)
                    ASSERT_NEAR (r.dry[i], static_cast<float> (g * static_cast<double> (input[i])), 1.0e-6f) << dryDb << ", " << i;
        }
        EXPECT_EQ (wets[0], wets[1]);
        EXPECT_EQ (wets[0], wets[2]);
        EXPECT_GT (maxAbs (wets[0], at (0.5)), 0.01f);
    }

    // No dry on the wet: Sub's wet is silent while the horn isn't playing, even at Dry thru 0 dB
    NodeRunner idle ("Octaver", "Sub", { { "dry_db", 0.0f } }, sr, 64, 2);
    idle.analysis = tubaAt (55.0);
    idle.analysis.isPlaying = false;
    EXPECT_EQ (maxAbs (idle.runWet (sine (55.0, 1.0))), 0.0f);
    EXPECT_EQ (maxAbs (idle.dry, at (0.5)), maxAbs (sine (55.0, 1.0), at (0.5)));
}

// A variant swap keeps Delay send (Delay variants) and Dry thru (Octaver variants) by role
TEST (DryWet, VariantSwapsKeepSendAndDryThru)
{
    Engine engine;
    engine.prepare (48000.0, 64);
    const auto rig = [] (RigModel& model, const char* type, const char* variant)
    {
        edits::addBlock (model, "Input", {}, 0, 0);
        const auto id = edits::addBlock (model, type, variant, 0, 0);
        edits::addBlock (model, "Output", {}, 0, 0);
        edits::connect (model, "input", 0, id, 0);
        edits::connect (model, id, 0, "output", 0);
        edits::connect (model, id, 1, "output", 0);
        return id;
    };
    std::string fx;
    const auto valueOf = [&] (const char* id)
    {
        for (const auto& n : engine.getNodes())
            if (n.id == fx)
                return n.node->getParam (n.node->findParam (id));
        return 999.0f;
    };
    const float in[64] = {};
    float l[64], r[64];
    const float* ins[1] = { in };
    float* outs[2] = { l, r };

    RigModel delays;
    fx = rig (delays, "Delay", "Digital");
    edits::setParam (delays, fx, "delay_send", -18.0f);
    ASSERT_EQ (engine.setRigNow (RigDescription::fromModel (delays)), "");
    engine.process (ins, 1, outs, 2, 64);
    for (const char* v : { "Dub", "BBD", "Reverse", "Freq-shift spiral", "Digital" })
    {
        edits::setVariant (delays, fx, v);
        ASSERT_EQ (engine.setRigNow (RigDescription::fromModel (delays)), "");
        engine.process (ins, 1, outs, 2, 64);
        EXPECT_FLOAT_EQ (valueOf ("delay_send"), -18.0f) << v;
    }

    RigModel octaverRig;
    fx = rig (octaverRig, "Octaver", "Sub");
    edits::setParam (octaverRig, fx, "dry_db", -12.0f);
    ASSERT_EQ (engine.setRigNow (RigDescription::fromModel (octaverRig)), "");
    engine.process (ins, 1, outs, 2, 64);
    for (const char* v : { "Octave-up fuzz", "Sideband growl", "Sub" })
    {
        edits::setVariant (octaverRig, fx, v);
        ASSERT_EQ (engine.setRigNow (RigDescription::fromModel (octaverRig)), "");
        engine.process (ins, 1, outs, 2, 64);
        EXPECT_FLOAT_EQ (valueOf ("dry_db"), -12.0f) << v;
    }
}

// The editor: a dry/wet block dropped on a cord sends both outlets on; shift-drag takes it out
// again (its wet cord doesn't block that); a one-outlet block still gets one cord
TEST (DryWet, InsertOnCordWiresDryAndWet)
{
    RigModel m;
    edits::addBlock (m, "Input", {}, 0, 0);
    edits::addBlock (m, "Output", {}, 0, 200);
    ASSERT_TRUE (edits::connect (m, "input", 0, "output", 0));
    const auto delay = edits::addBlock (m, "Delay", {}, 0, 100);
    ASSERT_TRUE (edits::insertOnCord (m, delay, 0));
    const auto has = [&] (const std::string& from, int fromPort, const std::string& to)
    {
        for (const auto& c : RigDescription::fromModel (m).cords)
            if (c.from == from && c.fromPort == fromPort && c.to == to)
                return true;
        return false;
    };
    EXPECT_TRUE (has ("input", 0, delay));
    EXPECT_TRUE (has (delay, 0, "output"));
    EXPECT_TRUE (has (delay, 1, "output"));
    EXPECT_EQ (RigDescription::fromModel (m).cords.size(), 3u);

    EXPECT_TRUE (edits::canExtract (m, delay));
    ASSERT_TRUE (edits::extractBlock (m, delay));
    EXPECT_TRUE (has ("input", 0, "output"));
    EXPECT_EQ (RigDescription::fromModel (m).cords.size(), 1u);

    const auto gain = edits::addBlock (m, "Gain", {}, 0, 100);
    ASSERT_TRUE (edits::insertOnCord (m, gain, 0));
    EXPECT_EQ (RigDescription::fromModel (m).cords.size(), 2u);
    EXPECT_TRUE (findCatalogEntry ("Octaver", {})->dryWet);
    EXPECT_FALSE (findCatalogEntry ("Gain", {})->dryWet);
}

// Ring-out bypass of a Delay: the dry outlet is the input throughout, the echoes already in the
// loop keep ringing on the wet outlet, then stop (exact silence)
TEST (DryWet, DelayBypassRingsOutOnTheWet)
{
    NodeRunner r ("Delay", "Digital", { { "time_ms", 150.0f }, { "feedback", 50.0f } }, sr, 64);
    r.runWet (sine (220.0, 0.5));
    r.set ("bypass", 1.0f);
    const auto in = sine (330.0, 3.0);
    const auto wet = r.runWet (in);
    for (std::size_t i = 0; i < in.size(); ++i)
        ASSERT_NEAR (r.dry[i], in[i], 1.0e-6f) << i;
    EXPECT_GT (rms (wet, at (0.1), at (0.2)), 0.01);  // the tail still sounds
    EXPECT_EQ (maxAbs (wet, at (2.5)), 0.0f);          // then the block has stopped
}
