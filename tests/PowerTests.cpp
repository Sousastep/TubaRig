// SPDX-License-Identifier: GPL-2.0-or-later
#include "engine/graph/Engine.h"
#include "engine/graph/RigEdits.h"
#include "shared/MeterBank.cpp"  // the test target has only the engine and the tests

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

using namespace tubarig;

namespace
{
constexpr double rate = 48000.0;
constexpr int block = 64;

/** Renders the engine block by block over a fixed test signal (low tuba-like partials). */
struct Renderer
{
    explicit Renderer (Engine& e)
        : engine (e)
    {
    }

    /** Appends n samples (rounded up to whole blocks) of output channel 0. */
    void render (int n, std::vector<float>& out)
    {
        float in[block], l[block], r[block];
        const float* ins[] = { in };
        float* outs[] = { l, r };
        for (int done = 0; done < n; done += block)
        {
            for (int i = 0; i < block; ++i, ++t)
            {
                const double s = static_cast<double> (t) / rate;
                in[i] = static_cast<float> (0.3 * std::sin (2.0 * 3.14159265358979 * 55.0 * s)
                                            + 0.15 * std::sin (2.0 * 3.14159265358979 * 330.0 * s));
            }
            engine.process (ins, 1, outs, 2, block);
            out.insert (out.end(), l, l + block);
        }
    }

    Engine& engine;
    long t = 0;
};

/** Per-10 ms-frame peak of the second difference (the swap-test click metric). */
std::vector<float> clickFrames (const std::vector<float>& x, std::size_t from, std::size_t to)
{
    constexpr std::size_t frame = 480;
    std::vector<float> frames;
    for (std::size_t f = from; f + frame <= to; f += frame)
    {
        float peak = 0.0f;
        for (std::size_t i = std::max<std::size_t> (f, 2); i < f + frame; ++i)
            peak = std::max (peak, std::abs (x[i] - 2.0f * x[i - 1] + x[i - 2]));
        frames.push_back (peak);
    }
    return frames;
}

float rms (const std::vector<float>& x, std::size_t from, std::size_t to)
{
    double s = 0.0;
    for (std::size_t i = from; i < to; ++i)
        s += static_cast<double> (x[i]) * static_cast<double> (x[i]);
    return static_cast<float> (std::sqrt (s / static_cast<double> (to - from)));
}

std::vector<std::string> nodeIds (const Engine& e)
{
    std::vector<std::string> v;
    for (const auto& n : e.getNodes())
        v.push_back (n.id);
    return v;
}

int cordInto (const RigModel& m, const char* to)
{
    const auto all = edits::cords (m);
    for (std::size_t i = 0; i < all.size(); ++i)
        if (all[i].getProperty (ids::to).toString() == to)
            return static_cast<int> (i);
    return -1;
}
} // namespace

// Step 4b gate: power off -> 50 edits -> power on gives no click and the expected chain
TEST (Power, OffFiftyEditsOn)
{
    RigModel m;
    ASSERT_TRUE (RigModel::loadFromFile (yup::File (TUBARIG_FIXTURES_DIR).getChildFile ("rigs/full_chain.tubarig.json"), m).wasOk());

    Engine engine;
    engine.prepare (rate, block);
    ASSERT_EQ (engine.setRigNow (RigDescription::fromModel (m)), "");
    Renderer r (engine);
    std::vector<float> out;
    r.render (static_cast<int> (rate), out);  // 1 s playing

    // Power off: fades out within 50 ms, then exact silence and nothing runs
    const auto before = engine.getNodes();
    engine.setPower (false);
    r.render (static_cast<int> (rate * 0.06), out);
    EXPECT_TRUE (engine.isSilent());
    const auto offStart = out.size();
    r.render (block, out);
    engine.collectGarbage();  // drops the plan, its ghosts and every node
    EXPECT_EQ (engine.getNumGhosts(), 0);

    // 50 edits, each handed to the engine as the editor does; nothing compiles
    for (int i = 0; i < 50; ++i)
    {
        switch (i % 5)
        {
            case 0: edits::insertOnCord (m, edits::addBlock (m, "Gain", {}, 0, 0), cordInto (m, "out")); break;
            case 1: edits::setVariant (m, "drive", i % 10 == 1 ? "Tape" : "Simper"); break;
            case 2: edits::setParam (m, "delay", "feedback", static_cast<float> (20 + i)); break;
            case 3:
                if (i % 10 == 3)
                    edits::setVariant (m, "reverb", m.findNode ("reverb").getProperty (ids::variant).toString() == "Plate" ? "Freeverb" : "Plate");
                else
                    edits::moveBlock (m, "eq", static_cast<float> (i), 0);
                break;
            default:
                if (i < 45)
                    edits::deleteBlocks (m, { edits::cords (m)[static_cast<std::size_t> (cordInto (m, "out"))].getProperty (ids::from).toString().toStdString() });
                break;
        }
        engine.setRig (RigDescription::fromModel (m));
        r.render (block, out);
    }
    EXPECT_TRUE (std::all_of (out.begin() + static_cast<long> (offStart), out.end(), [] (float v) { return v == 0.0f; }));
    EXPECT_EQ (engine.getNodes().size(), before.size());  // frozen: no compile happened

    // Power on: fresh nodes, expected chain, fade in
    const auto onAt = out.size();
    ASSERT_EQ (engine.setPower (true), "");
    r.render (static_cast<int> (rate * 2.0), out);

    Engine reference;
    reference.prepare (rate, block);
    ASSERT_EQ (reference.setRigNow (RigDescription::fromModel (m)), "");
    EXPECT_EQ (nodeIds (engine), nodeIds (reference));
    EXPECT_EQ (nodeIds (engine).size(), 8u);  // full chain + the last inserted Gain
    for (const auto& n : engine.getNodes())
        for (const auto& b : before)
            EXPECT_TRUE (n.node != b.node) << n.id << " was reused, not fresh";
    EXPECT_EQ (engine.getNumGhosts(), 0);

    // Reference: the final rig playing all along over the same input
    Renderer rr (reference);
    std::vector<float> ref;
    rr.render (static_cast<int> (out.size()), ref);

    const auto ours = clickFrames (out, onAt, out.size());
    const auto theirs = clickFrames (ref, onAt, out.size());
    const float worst = *std::max_element (ours.begin(), ours.end());
    const float baseline = *std::max_element (theirs.begin(), theirs.end());
    std::printf ("power-on worst frame %+.2f dB vs the rig playing all along\n", static_cast<double> (20.0f * std::log10 (worst / baseline)));
    EXPECT_LE (worst, baseline * 1.4125f) << "power-on click: " << 20.0f * std::log10 (worst / baseline) << " dB over baseline";

    // ...and after the fade it is that chain playing (within 3 dB; tails are still building)
    const auto from = out.size() - static_cast<std::size_t> (rate * 0.5);
    const float db = 20.0f * std::log10 (rms (out, from, out.size()) / rms (ref, from, ref.size()));
    EXPECT_LT (std::abs (db), 3.0f) << db;
}

// Turning power on twice or off twice is harmless; setRigNow while off only stores the rig
TEST (Power, IdempotentAndStoresRig)
{
    RigModel m;
    edits::addBlock (m, "Input", {}, 0, 0);
    edits::addBlock (m, "Output", {}, 0, 100);
    edits::connect (m, "input", 0, "output", 0);

    Engine engine;
    engine.prepare (rate, block);
    EXPECT_EQ (engine.setPower (true), "");
    engine.setPower (false);
    engine.setPower (false);
    EXPECT_EQ (engine.setRigNow (RigDescription::fromModel (m)), "");
    EXPECT_TRUE (engine.getNodes().empty());
    EXPECT_EQ (engine.setPower (true), "");  // audio not running: waits for the fade, gives up, compiles
    EXPECT_EQ (nodeIds (engine), (std::vector<std::string> { "input", "output" }));
}

// Power off empties every meter, a modulator's held value included; the clip lights stay.
TEST (Power, OffEmptiesTheMetersButNotTheClipLights)
{
    RigModel model;
    const auto input = edits::addBlock (model, "Input", "", 0.0f, 0.0f);
    const auto lfo = edits::addBlock (model, "LFO", "", 0.0f, 100.0f);
    const auto output = edits::addBlock (model, "Output", "", 0.0f, 200.0f);
    ASSERT_TRUE (edits::connect (model, input, 0, output, 0));

    Engine engine;
    engine.prepare (rate, block);
    ASSERT_EQ (engine.setRigNow (RigDescription::fromModel (model)), "");
    MeterBank meters (engine);
    std::vector<float> loud (block, 1.2f), l (block), r (block);
    for (std::size_t i = 0; i < loud.size(); ++i)
        loud[i] = i % 32 < 16 ? 1.2f : -1.2f;
    const float* ins[] = { loud.data() };
    float* outs[] = { l.data(), r.data() };
    float held = 0.0f;
    for (int i = 0; i < 2000 && (held < 0.2f || meters.find (input)->outPeak < 1.0f); ++i)
    {
        engine.process (ins, 1, outs, 2, block);
        meters.update (1.0 / 60.0);
        ASSERT_NE (meters.find (lfo), nullptr);
        held = meters.find (lfo)->outPeak;
    }
    ASSERT_GE (held, 0.2f);
    ASSERT_GT (meters.find (input)->outPeak, 1.0f);
    ASSERT_TRUE (meters.find (input)->clipped);

    engine.setPower (false);
    meters.update (1.0 / 60.0);
    for (const auto& id : { input, lfo, output })
    {
        const auto* m = meters.find (id);
        ASSERT_NE (m, nullptr) << id;
        EXPECT_EQ (m->inPeak, 0.0f) << id;
        EXPECT_EQ (m->outPeak, 0.0f) << id;
        EXPECT_EQ (m->levelRms, 0.0f) << id;
        EXPECT_EQ (m->levelHold, 0.0f) << id;
        EXPECT_LE (m->grShare, 0.0f) << id;
    }
    EXPECT_TRUE (meters.find (input)->clipped);
    meters.clearLatches();
    EXPECT_FALSE (meters.find (input)->clipped);
}
