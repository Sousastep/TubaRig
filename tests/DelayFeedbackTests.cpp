// SPDX-License-Identifier: GPL-2.0-or-later
// The Delay family's shared feedback law (Delay JB's): Feedback 0..100 % on the patch's curve x
// Bar boost on every variant, the loops bounded at full boost, and the v9 migration of old rigs.
#include "NodeRunner.h"

#include "engine/dsp/DelayFeedback.h"
#include "engine/graph/RigDescription.h"
#include "engine/graph/RigModel.h"

#include <gtest/gtest.h>

#include <cmath>
#include <map>
#include <optional>
#include <string>
#include <vector>

using namespace tubarig;
using tubarig::test::NodeRunner;

namespace
{
constexpr double pi = 3.141592653589793;
constexpr double sr = 48000.0;
const char* const variants[] = { "JB", "Digital", "BBD", "Reverse", "Freq-shift spiral", "Dub" };

std::size_t at (double s) { return static_cast<std::size_t> (s * sr); }

std::vector<float> burst (double hz, double len, double total, double amp)
{
    std::vector<float> v (at (total));
    const auto n = at (len);
    for (std::size_t i = 0; i < n; ++i)
        v[i] = static_cast<float> (amp * (0.5 - 0.5 * std::cos (2.0 * pi * static_cast<double> (i) / static_cast<double> (n)))
                                   * std::sin (2.0 * pi * hz * static_cast<double> (i) / sr));
    return v;
}

double peak (const std::vector<float>& v, std::size_t from, std::size_t to)
{
    double p = 0.0;
    for (std::size_t i = from; i < std::min (to, v.size()); ++i)
        p = std::max (p, static_cast<double> (std::abs (v[i])));
    return p;
}

double db (double x) { return 20.0 * std::log10 (std::max (x, 1.0e-12)); }
} // namespace

// The curve and its inverse; every Delay variant has the same Feedback and Bar boost params
TEST (DelayFeedback, SharedCurveAndParams)
{
    for (double p = 0.0; p <= 100.0; p += 0.5)
        EXPECT_NEAR (delayfb::percentFor (delayfb::curve (p)), p, 1.0e-9) << p;
    EXPECT_EQ (delayfb::percentFor (1.5), 100.0);
    EXPECT_EQ (delayfb::percentFor (0.0), 0.0);
    EXPECT_NEAR (delayfb::loopGain (100.0, 9.0, 4.0, 2.0), 2.0, 1.0e-12);  // capped

    for (const char* v : variants)
    {
        SCOPED_TRACE (v);
        auto node = BlockRegistry::getInstance().create ("Delay", v);
        ASSERT_NE (node, nullptr);
        const auto& specs = node->getParamSpecs();
        const int f = node->findParam ("feedback"), b = node->findParam ("bar_boost_db");
        ASSERT_GE (f, 0);
        ASSERT_GE (b, 0);
        EXPECT_EQ (b, f + 1);
        const auto& fs = specs[static_cast<std::size_t> (f)];
        const auto& bs = specs[static_cast<std::size_t> (b)];
        EXPECT_EQ (fs.min, 0.0f);
        EXPECT_EQ (fs.max, 100.0f);
        EXPECT_STREQ (fs.role, "feedback");
        EXPECT_EQ (bs.min, 0.0f);
        EXPECT_EQ (bs.max, 9.0f);
        EXPECT_EQ (bs.def, 4.5f);
        EXPECT_STREQ (bs.role, "bar_boost");
    }
}

// At 100 % with Bar boost 9 dB every variant keeps going and stays bounded (a limiter, or BBD's
// clipping); with
// its loop filters open, Digital and the spiral (Shift 0) swell over the bars; at Bar boost 0
// Digital's repeats hold their level
TEST (DelayFeedback, FullBoostSwellsAndStaysBounded)
{
    for (const char* v : variants)
    {
        SCOPED_TRACE (v);
        // (Dub's ping-pong averages its two sides, whose diffusers delay them differently, on
        // every pass: a comb that eats a 330 Hz tone. Off, with no smear, so it can swell)
        std::vector<std::pair<const char*, float>> p { { "feedback", 100.0f }, { "bar_boost_db", 9.0f } };
        if (std::string (v) == "Dub")
            p.insert (p.end(), { { "smear", 0.0f }, { "pingpong", 0.0f } });
        NodeRunner r ("Delay", v, p, sr, 64, 2);
        const auto y = r.runWet (burst (330.0, 0.2, 8.0, 0.5));
        EXPECT_LT (peak (y, 0, y.size()), 1.5);
        EXPECT_GT (peak (y, at (6.0), y.size()), 0.05);  // still going
    }

    const auto level = [] (const char* v, std::vector<std::pair<const char*, float>> p, double from, double to)
    {
        p.push_back ({ "feedback", 100.0f });
        p.push_back ({ "time_ms", 250.0f });
        NodeRunner r ("Delay", v, p, sr, 64, 2);
        const auto y = r.runWet (burst (500.0, 0.05, 6.0, 0.02));
        return db (peak (y, at (from), at (to)));
    };
    const std::vector<std::pair<const char*, float>> digital { { "hp_hz", 20.0f }, { "lp_hz", 16000.0f } };
    const std::vector<std::pair<const char*, float>> spiral { { "shift_hz", 0.0f }, { "pingpong", 0.0f }, { "tone_hz", 16000.0f }, { "lowcut_hz", 20.0f } };
    // 4.5 dB per 2 s bar: about +9 dB from the 2nd second to the 4th (below the limiter)
    auto d = digital;
    d.push_back ({ "bar_boost_db", 4.5f });
    EXPECT_NEAR (level ("Digital", d, 4.0, 4.3) - level ("Digital", d, 0.2, 0.55), 4.5 * 3.8 / 2.0, 1.0);
    auto s = spiral;
    s.push_back ({ "bar_boost_db", 4.5f });
    EXPECT_GT (level ("Freq-shift spiral", s, 4.0, 4.3) - level ("Freq-shift spiral", s, 0.2, 0.55), 5.0);
    d.back().second = 0.0f;
    EXPECT_NEAR (level ("Digital", d, 4.0, 4.3) - level ("Digital", d, 0.2, 0.55), 0.0, 0.5);
}

// v9: old linear Feedback becomes the same gain on the curve (100 % at unity and above), Bar
// boost 0; Dub's old loop-gain normalisation moves into Out trim; JB is untouched
TEST (Presets, DelayFeedbackMigratesToTheCurve)
{
    const char* v8 = R"({ "schemaVersion": 8, "kind": "rig", "rig": { "type": "Rig", "properties": {}, "children": [
        { "type": "Node", "properties": { "id": "dig", "type": "Delay", "variant": "Digital" }, "children": [
            { "type": "Param", "properties": { "id": "feedback", "value": 120 } } ] },
        { "type": "Node", "properties": { "id": "bbd", "type": "Delay", "variant": "BBD" }, "children": [] },
        { "type": "Node", "properties": { "id": "rev", "type": "Delay", "variant": "Reverse" }, "children": [
            { "type": "Param", "properties": { "id": "feedback", "value": 25 } } ] },
        { "type": "Node", "properties": { "id": "spi", "type": "Delay", "variant": "Freq-shift spiral" }, "children": [] },
        { "type": "Node", "properties": { "id": "dub", "type": "Delay", "variant": "Dub" }, "children": [
            { "type": "Param", "properties": { "id": "feedback", "value": 90 } },
            { "type": "Param", "properties": { "id": "trim_out", "value": -2 } } ] },
        { "type": "Node", "properties": { "id": "jb", "type": "Delay", "variant": "JB" }, "children": [
            { "type": "Param", "properties": { "id": "feedback", "value": 70 } } ] } ] } })";
    RigModel m;
    ASSERT_TRUE (RigModel::fromJsonString (v8, m).wasOk());
    const auto desc = RigDescription::fromModel (m);
    const auto param = [&] (const char* node, const char* id) -> std::optional<float>
    {
        for (const auto& n : desc.nodes)
            if (n.id == node)
                for (const auto& [pid, value] : n.params)
                    if (pid == id)
                        return value;
        return std::nullopt;
    };
    EXPECT_FLOAT_EQ (*param ("dig", "feedback"), 100.0f);
    EXPECT_NEAR (*param ("bbd", "feedback"), delayfb::percentFor (0.55), 1.0e-3);
    EXPECT_NEAR (*param ("rev", "feedback"), delayfb::percentFor (0.25), 1.0e-3);
    EXPECT_NEAR (*param ("spi", "feedback"), delayfb::percentFor (0.70), 1.0e-3);
    EXPECT_NEAR (*param ("dub", "feedback"), delayfb::percentFor (0.90), 1.0e-3);
    for (const char* n : { "dig", "bbd", "rev", "spi", "dub" })
        EXPECT_EQ (*param (n, "bar_boost_db"), 0.0f) << n;
    EXPECT_NEAR (*param ("dub", "trim_out"), -2.0 + 20.0 * std::log10 (std::sqrt (1.0 - 0.81) / 0.8), 1.0e-3);
    EXPECT_FLOAT_EQ (*param ("jb", "feedback"), 70.0f);
    EXPECT_FALSE (param ("jb", "bar_boost_db").has_value());

    // The migrated Dub plays at its old level: steady repeats of a tone through both laws
    // (the old normalisation is 0.72 sqrt (1 - fb^2); the new level 0.576 x the trim)
    EXPECT_NEAR (0.576 * std::pow (10.0, (static_cast<double> (*param ("dub", "trim_out")) + 2.0) / 20.0), 0.72 * std::sqrt (1.0 - 0.81), 1.0e-4);
}
