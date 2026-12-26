// SPDX-License-Identifier: GPL-2.0-or-later
// Step 5c: Binding and Performance presets, Target fallback, factory presets.
#include "engine/graph/BoundParams.h"
#include "engine/graph/Engine.h"
#include "engine/graph/RigEdits.h"
#include "engine/presets/Performance.h"
#include "engine/core/Looper.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <chrono>
#include <set>
#include <thread>
#include <tuple>

using namespace tubarig;

namespace
{
constexpr double rate = 48000.0;
constexpr int block = 64;

yup::File fixture (const char* path) { return yup::File (TUBARIG_FIXTURES_DIR).getChildFile (path); }

/** Plays the engine over a low two-partial tone with this pad; returns output channel 0. */
std::vector<float> play (Engine& engine, const ControllerState& pad, double seconds)
{
    std::vector<float> out;
    float in[block], l[block], r[block];
    const float* ins[] = { in };
    float* outs[] = { l, r };
    static long t = 0;
    for (int b = 0; b < static_cast<int> (seconds * rate / block); ++b)
    {
        for (int i = 0; i < block; ++i, ++t)
        {
            const double s = static_cast<double> (t) / rate;
            in[i] = static_cast<float> (0.3 * std::sin (2.0 * 3.14159265358979 * 55.0 * s) + 0.15 * std::sin (2.0 * 3.14159265358979 * 330.0 * s));
        }
        engine.process (ins, 1, outs, 2, block, &pad);
        out.insert (out.end(), l, l + block);
    }
    return out;
}

float rmsDb (const std::vector<float>& x, std::size_t from)
{
    double s = 0.0;
    for (std::size_t i = from; i < x.size(); ++i)
        s += static_cast<double> (x[i]) * static_cast<double> (x[i]);
    return 10.0f * std::log10 (static_cast<float> (s / static_cast<double> (x.size() - from)) + 1.0e-20f);
}

bool finite (const std::vector<float>& x)
{
    return std::all_of (x.begin(), x.end(), [] (float v) { return std::isfinite (v); });
}
} // namespace

// Gate: a bindings preset round-trips identically (memory and file), and refuses a rig file
TEST (Presets, BindingsRoundTripIsIdentical)
{
    BindingModel a, b;
    ASSERT_TRUE (BindingModel::loadFromFile (fixture ("bindings/full_chain_demo.tubabind.json"), a).wasOk());
    {
        auto tree = a.getTree();
        auto tx = tree.beginTransaction();
        tx.setProperty (bids::name, yup::String (yup::CharPointer_UTF8 ("Dub \xc3\xa9t\xc3\xa9 \xe2\x99\xab")));
    }
    a.set ("smooth", "up_ms", 61.25);
    const auto first = a.toJsonString();
    ASSERT_TRUE (BindingModel::fromJsonString (first, b).wasOk());
    EXPECT_EQ (first, b.toJsonString());

    const auto file = yup::File::getSpecialLocation (yup::File::tempDirectory).getChildFile ("tubarig-test.tubabind.json");
    ASSERT_TRUE (b.saveToFile (file).wasOk());
    BindingModel c;
    ASSERT_TRUE (BindingModel::loadFromFile (file, c).wasOk());
    EXPECT_EQ (first, c.toJsonString());
    file.deleteFile();

    BindingModel wrong;
    const auto r = BindingModel::loadFromFile (fixture ("rigs/full_chain.tubarig.json"), wrong);
    EXPECT_TRUE (r.failed());  // an old rig file has no kind tag, but no "bindings" either
}

// Gate: a performance (rig + bindings + notes) round-trips identically; parts keep their kinds
TEST (Presets, PerformanceRoundTripIsIdentical)
{
    RigModel rig;
    BindingModel bindings;
    ASSERT_TRUE (RigModel::loadFromFile (fixture ("rigs/full_chain.tubarig.json"), rig).wasOk());  // v1: migrates on the way in
    ASSERT_TRUE (BindingModel::loadFromFile (fixture ("bindings/full_chain_demo.tubabind.json"), bindings).wasOk());
    const yup::String notes (yup::CharPointer_UTF8 ("Left stick up: feedback.\nRT \xe2\x86\x92 reverb, \"quoted\""));
    const auto first = Performance::toJsonString (rig, bindings, "Demo", notes);

    Performance p;
    ASSERT_TRUE (Performance::fromJsonString (first, p).wasOk());
    EXPECT_EQ (p.name, "Demo");
    EXPECT_EQ (p.notes, notes);
    EXPECT_EQ (p.rig.toJsonString(), rig.toJsonString());
    EXPECT_EQ (p.bindings.toJsonString(), bindings.toJsonString());
    EXPECT_EQ (first, p.toJsonString());

    const auto file = yup::File::getSpecialLocation (yup::File::tempDirectory).getChildFile ("tubarig-test.tubaperf.json");
    ASSERT_TRUE (file.replaceWithText (first));
    Performance q;
    ASSERT_TRUE (Performance::loadFromFile (file, q).wasOk());
    EXPECT_EQ (first, q.toJsonString());
    file.deleteFile();

    // A performance isn't a rig, and a rig isn't a performance
    RigModel notRig;
    EXPECT_TRUE (RigModel::fromJsonString (first, notRig).failed());
    Performance notPerf;
    EXPECT_TRUE (Performance::fromJsonString (rig.toJsonString(), notPerf).failed());
}

// §A7: a Target whose node id is gone resolves by node type + role tag; without a type it stays a no-op
TEST (Bindings, TargetFallsBackToNodeType)
{
    RigModel rig;
    edits::addBlock (rig, "Input", {}, 0, 0);
    edits::addBlock (rig, "Reverb", "Freeverb", 0, 50);
    edits::addBlock (rig, "Output", {}, 0, 100);
    edits::connect (rig, "input", 0, "reverb", 0);
    edits::connect (rig, "reverb", 0, "output", 0);
    // Rename the reverb, as a preset written for another rig would see it
    RigModel renamed;
    ASSERT_TRUE (RigModel::fromJsonString (rig.toJsonString().replace ("\"reverb\"", "\"room\""), renamed).wasOk());

    BindingModel b;
    b.addBlock ("one", "Button");
    b.set ("one", "button", "a");
    b.addBlock ("typed", "Target");
    b.set ("typed", "node", "verb");
    b.set ("typed", "param", "mix");
    b.set ("typed", "node_type", "Reverb");
    b.addBlock ("untyped", "Target");
    b.set ("untyped", "node", "verb");
    b.set ("untyped", "param", "decay_s");
    b.connect ("one", 0, "typed", 0);
    b.connect ("one", 0, "untyped", 0);

    Engine engine;
    engine.prepare (rate, block);
    engine.setBindings (BindingDescription::fromModel (b));
    std::this_thread::sleep_for (std::chrono::milliseconds (50));  // let its queued recompile land
    ASSERT_EQ (engine.setRigNow (RigDescription::fromModel (renamed)), "");
    EXPECT_EQ (engine.getBindingError(), "");
    EXPECT_EQ (engine.getUnresolvedTargets(), std::vector<std::string> { "untyped" });

    ControllerState pad;
    pad.buttons |= 1u << static_cast<unsigned> (GamepadButton::south);
    play (engine, pad, 0.05);
    const auto bound = engine.getBoundParams();
    ASSERT_EQ (bound.size(), 1u);
    EXPECT_EQ (bound[0].node, "room");
    EXPECT_EQ (bound[0].param, "mix");
    EXPECT_FLOAT_EQ (bound[0].value, 1.0f);  // absolute: the gate's 1
    EXPECT_EQ (bound[0].targets, std::vector<std::string> { "typed" });  // the unresolved one writes nothing
}

// The Inspector reveals the Target blocks behind a bound param: every Target that writes it,
// by block id, and no Target writing another param
TEST (Bindings, BoundParamsNameTheirTargets)
{
    RigModel rig;
    edits::addBlock (rig, "Input", {}, 0, 0);
    edits::addBlock (rig, "Reverb", "Freeverb", 0, 50);
    edits::addBlock (rig, "Output", {}, 0, 100);
    edits::connect (rig, "input", 0, "reverb", 0);
    edits::connect (rig, "reverb", 0, "output", 0);

    BindingModel b;
    b.addBlock ("btn", "Button");
    b.set ("btn", "button", "a");
    for (const char* id : { "mix_a", "mix_b", "decay" })
    {
        b.addBlock (id, "Target");
        b.set (id, "node", "reverb");
        b.set (id, "param", yup::String (id) == "decay" ? "decay_s" : "mix");
        b.connect ("btn", 0, id, 0);
    }

    Engine engine;
    engine.prepare (rate, block);
    engine.setBindings (BindingDescription::fromModel (b));
    std::this_thread::sleep_for (std::chrono::milliseconds (50));
    ASSERT_EQ (engine.setRigNow (RigDescription::fromModel (rig)), "");
    const auto bound = engine.getBoundParams();
    ASSERT_EQ (bound.size(), 2u);
    for (const auto& p : bound)
    {
        EXPECT_EQ (p.node, "reverb");
        if (p.param == "mix")
            EXPECT_EQ (std::set<std::string> (p.targets.begin(), p.targets.end()), (std::set<std::string> { "mix_a", "mix_b" }));  // in run order
        else
            EXPECT_EQ (p.targets, std::vector<std::string> { "decay" });
    }
}

// Gate: each factory preset loads and plays: compiles with every Target resolved, sounds, stays
// finite, and its controls move what they say
TEST (Presets, FactoryPresetsLoadAndPlay)
{
    const auto files = yup::File (TUBARIG_FACTORY_DIR).findChildFiles (yup::File::findFiles, false, "*.tubaperf.json");
    std::set<yup::String> names;
    for (const auto& f : files)
        names.insert (f.getFileNameWithoutExtension().upToFirstOccurrenceOf (".", false, false));
    EXPECT_EQ (names, (std::set<yup::String> { "Clean Tuba", "Dub + Looper Jam", "Dub Delay Solo", "Gain Stage", "Grit + Plate", "Synced Wobble", "Wobble Bass" }));

    for (const auto& file : files)
    {
        SCOPED_TRACE (file.getFileName().toStdString());
        Performance p;
        const auto loaded = Performance::loadFromFile (file, p);
        ASSERT_TRUE (loaded.wasOk()) << loaded.getErrorMessage();
        EXPECT_TRUE (p.notes.isNotEmpty());
        EXPECT_EQ (p.name + ".tubaperf.json", file.getFileName());

        Engine engine;
        engine.prepare (rate, block);
        engine.setBindings (BindingDescription::fromModel (p.bindings));
        std::this_thread::sleep_for (std::chrono::milliseconds (50));
        ASSERT_EQ (engine.setRigNow (RigDescription::fromModel (p.rig)), "");
        EXPECT_EQ (engine.getBindingError(), "");
        EXPECT_TRUE (engine.getUnresolvedTargets().empty());

        ControllerState rest;
        const auto idle = play (engine, rest, 1.5);
        const auto before = engine.getBoundParams();
        ASSERT_FALSE (before.empty());

        ControllerState pushed;
        pushed.axes[static_cast<std::size_t> (GamepadAxis::leftY)] = 1.0f;  // up
        pushed.axes[static_cast<std::size_t> (GamepadAxis::rightTrigger)] = 1.0f;
        const auto loud = play (engine, pushed, 1.5);
        const auto after = engine.getBoundParams();
        ASSERT_EQ (before.size(), after.size());
        int moved = 0;
        for (std::size_t i = 0; i < before.size(); ++i)
            moved += std::abs (after[i].normalized - before[i].normalized) > 0.05f ? 1 : 0;
        EXPECT_GE (moved, 2) << "left stick up and RT should each move a parameter";

        EXPECT_TRUE (finite (idle) && finite (loud));
        EXPECT_GT (rmsDb (idle, idle.size() / 2), -30.0f);
        EXPECT_GT (rmsDb (loud, loud.size() / 2), -30.0f);
        EXPECT_LT (rmsDb (loud, loud.size() / 2), 6.0f);
    }
}

namespace
{
ControllerState pressed (GamepadButton b)
{
    ControllerState s;
    s.buttons = 1u << static_cast<unsigned> (b);
    return s;
}

/** Loads a factory Performance into an engine (bindings, rig and its tempo defaults). */
void loadFactory (Engine& engine, const char* name, Performance& p)
{
    ASSERT_TRUE (Performance::loadFromFile (yup::File (TUBARIG_FACTORY_DIR).getChildFile (yup::String (name) + ".tubaperf.json"), p).wasOk());
    engine.prepare (rate, block);
    engine.applyTempoDefaults (p.tempo);
    engine.setBindings (BindingDescription::fromModel (p.bindings));
    std::this_thread::sleep_for (std::chrono::milliseconds (50));
    ASSERT_EQ (engine.setRigNow (RigDescription::fromModel (p.rig)), "");
    ASSERT_EQ (engine.getBindingError(), "");
    ASSERT_TRUE (engine.getUnresolvedTargets().empty());
}

template <class T>
T* findNode (const Engine& engine, const char* id)
{
    for (const auto& n : engine.getNodes())
        if (n.id == id)
            return dynamic_cast<T*> (n.node.get());
    return nullptr;
}

bool bound (const Engine& engine, const char* node, const char* param)
{
    for (const auto& b : engine.getBoundParams())
        if (b.node == node && b.param == param)
            return true;
    return false;
}
} // namespace

// 8j: the synced factory Performances are v2 with their tempo, and their buttons do what the notes say
TEST (Presets, SyncedFactoryPerformances)
{
    {
        SCOPED_TRACE ("Synced Wobble");
        Engine engine;
        Performance p;
        loadFactory (engine, "Synced Wobble", p);
        EXPECT_EQ (p.tempo.bpm, 140.0);
        for (auto [n, q] : { std::pair { "lfo", "subdiv" }, { "filter", "mod_depth" }, { "delay", "delay_send" }, { "stutter", "active" } })
            EXPECT_TRUE (bound (engine, n, q)) << n << "." << q;

        auto* lfo = findNode<EffectNode> (engine, "lfo");
        auto* stutter = findNode<EffectNode> (engine, "stutter");
        ASSERT_TRUE (lfo != nullptr && stutter != nullptr);
        play (engine, {}, 0.2);
        EXPECT_EQ (engine.getTempoSnapshot().bpm, 140.0);
        EXPECT_EQ (static_cast<int> (lfo->getParam (lfo->findParam ("subdiv"))), 4);  // rest: 1/4
        ControllerState half, full;
        half.axes[static_cast<std::size_t> (GamepadAxis::leftY)] = 0.6f;
        full.axes[static_cast<std::size_t> (GamepadAxis::leftY)] = 1.0f;
        play (engine, half, 0.1);
        EXPECT_EQ (static_cast<int> (lfo->getParam (lfo->findParam ("subdiv"))), 5);  // 1/8
        play (engine, full, 0.1);
        EXPECT_EQ (static_cast<int> (lfo->getParam (lfo->findParam ("subdiv"))), 6);  // 1/16

        play (engine, pressed (GamepadButton::rightShoulder), 0.1);
        EXPECT_EQ (stutter->getParam (stutter->findParam ("active")), 1.0f);
        play (engine, {}, 0.1);
        EXPECT_EQ (stutter->getParam (stutter->findParam ("active")), 0.0f);

        // Start taps the tempo: four taps 0.5 s apart = 120 BPM
        for (int t = 0; t < 4; ++t)
        {
            play (engine, pressed (GamepadButton::start), 0.05);
            play (engine, {}, 0.45);
        }
        EXPECT_NEAR (engine.getTempoSnapshot().bpm, 120.0, 0.5);
    }
    {
        SCOPED_TRACE ("Dub + Looper Jam");
        Engine engine;
        Performance p;
        loadFactory (engine, "Dub + Looper Jam", p);
        EXPECT_EQ (p.tempo.bpm, 90.0);
        for (auto [n, q] : { std::pair { "looper", "button" }, { "stutter", "active" }, { "delay", "feedback" }, { "delay", "delay_send" },
                             { "drums", "pad" }, { "drums snare", "pad" }, { "drums clap", "pad" }, { "drums tom", "pad" } })
            EXPECT_TRUE (bound (engine, n, q)) << n << "." << q;

        auto* looper = findNode<LooperSource> (engine, "looper");
        ASSERT_TRUE (looper != nullptr);
        play (engine, {}, 0.2);

        // The D-pad plays the Samplers: down = kick, up = snare, left = clap, right = tom
        for (auto [b, pad] : { std::pair { GamepadButton::dpadDown, "drums" }, { GamepadButton::dpadUp, "drums snare" },
                               { GamepadButton::dpadLeft, "drums clap" }, { GamepadButton::dpadRight, "drums tom" } })
        {
            auto* sampler = findNode<EffectNode> (engine, pad);
            ASSERT_NE (sampler, nullptr) << pad;
            play (engine, pressed (b), 0.05);
            EXPECT_EQ (sampler->getParam (sampler->findParam ("pad")), 1.0f) << pad;
            play (engine, {}, 0.05);
            EXPECT_EQ (sampler->getParam (sampler->findParam ("pad")), 0.0f) << pad;
        }

        // A is the looper's button: a tap arms or records (the transport may be playing: bar quantize)
        EXPECT_EQ (looper->getLooperStatus().state, LooperState::stopped);
        play (engine, pressed (GamepadButton::south), 0.05);
        play (engine, {}, 3.0);  // more than a bar at 90 BPM
        EXPECT_EQ (looper->getLooperStatus().state, LooperState::recording);
        play (engine, pressed (GamepadButton::south), 0.05);
        play (engine, {}, 3.0);
        EXPECT_TRUE (looper->getLooperStatus().hasLoop);
        EXPECT_EQ (looper->getLooperStatus().state, LooperState::playing);
    }
}

namespace tubarig
{
namespace
{
// v1 (what every factory file on disk still is): the payload has no "tempo"
yup::String v1Performance()
{
    return yup::File (TUBARIG_FACTORY_DIR).getChildFile ("Clean Tuba.tubaperf.json").loadFileAsString();
}
} // namespace

// 8b gate: a v1 Performance migrates to v2 with the engine defaults, and saves as v2
TEST (Presets, PerformanceV1MigratesToV2WithDefaultTempo)
{
    const auto v1 = v1Performance();
    yup::var doc;
    ASSERT_TRUE (yup::JSON::parse (v1, doc).wasOk());
    ASSERT_EQ (static_cast<int> (doc.getProperty ("schemaVersion", 0)), 1);
    ASSERT_TRUE (doc.getProperty ("performance", {}).getProperty ("tempo", {}).isVoid());

    Performance p;
    ASSERT_TRUE (Performance::fromJsonString (v1, p).wasOk());
    EXPECT_EQ (p.tempo, TempoDefaults {});
    EXPECT_EQ (p.tempo.bpm, 120.0);
    EXPECT_EQ (p.tempo.beatsPerBar, 4);
    EXPECT_EQ (p.tempo.swing, 0.0);
    EXPECT_FALSE (p.tempo.linkEnabled);

    // Its rig and bindings are untouched by the migration, and it saves as v2, then round-trips
    const auto saved = p.toJsonString();
    yup::var out;
    ASSERT_TRUE (yup::JSON::parse (saved, out).wasOk());
    EXPECT_EQ (static_cast<int> (out.getProperty ("schemaVersion", 0)), Performance::schemaVersion);
    EXPECT_FALSE (out.getProperty ("performance", {}).getProperty ("tempo", {}).isVoid());
    Performance again;
    ASSERT_TRUE (Performance::fromJsonString (saved, again).wasOk());
    EXPECT_EQ (again.rig.toJsonString(), p.rig.toJsonString());
    EXPECT_EQ (again.bindings.toJsonString(), p.bindings.toJsonString());
    EXPECT_EQ (saved, again.toJsonString());
}

// 8b gate: v2 tempo defaults round-trip byte for byte, in memory and through a file; bad values clamp
TEST (Presets, PerformanceV2TempoRoundTripIsIdentical)
{
    RigModel rig;
    BindingModel bindings;
    ASSERT_TRUE (RigModel::loadFromFile (fixture ("rigs/full_chain.tubarig.json"), rig).wasOk());
    ASSERT_TRUE (BindingModel::loadFromFile (fixture ("bindings/full_chain_demo.tubabind.json"), bindings).wasOk());
    const TempoDefaults tempo { 137.5, 7, 0.25, true };
    const auto first = Performance::toJsonString (rig, bindings, "Tempo", "notes", tempo);

    Performance p;
    ASSERT_TRUE (Performance::fromJsonString (first, p).wasOk());
    EXPECT_EQ (p.tempo, tempo);
    EXPECT_EQ (first, p.toJsonString());

    const auto file = yup::File::getSpecialLocation (yup::File::tempDirectory).getChildFile ("tubarig-test-tempo.tubaperf.json");
    ASSERT_TRUE (file.replaceWithText (first));
    Performance q;
    ASSERT_TRUE (Performance::loadFromFile (file, q).wasOk());
    EXPECT_EQ (q.tempo, tempo);
    EXPECT_EQ (first, q.toJsonString());
    file.deleteFile();

    // A hand-edited file can't put the clock out of range
    auto wild = first.replace ("137.5", "9000.0").replace ("\"beatsPerBar\": 7", "\"beatsPerBar\": 0");
    Performance w;
    ASSERT_TRUE (Performance::fromJsonString (wild, w).wasOk());
    EXPECT_EQ (w.tempo.bpm, maxBpm);
    EXPECT_EQ (w.tempo.beatsPerBar, minBeatsPerBar);
}

// 8b gate: the engine takes a Performance's tempo, and reports what it will save
TEST (Presets, EngineAppliesAndCapturesTempoDefaults)
{
    Engine engine;
    engine.prepare (48000.0, 64);
    RigModel dry;
    ASSERT_TRUE (RigModel::loadFromFile (fixture ("rigs/dry.tubarig.json"), dry).wasOk());
    ASSERT_EQ (engine.setRigNow (RigDescription::fromModel (dry)), "");
    std::vector<float> in (64, 0.0f), outL (64), outR (64);
    const auto runBlock = [&] {
        const float* i[] = { in.data() };
        float* o[] = { outL.data(), outR.data() };
        engine.process (i, 1, o, 2, 64);
    };
    runBlock();
    EXPECT_EQ (engine.captureTempoDefaults(), TempoDefaults {});

    const TempoDefaults tempo { 93.0, 3, 0.4, false };
    EXPECT_TRUE (engine.applyTempoDefaults (tempo));  // no Link peers: the BPM applies
    runBlock();
    EXPECT_EQ (engine.captureTempoDefaults(), tempo);
    // (Link enabled, alone or with peers: Link.PerformanceTempoWithPeers)
}
} // namespace tubarig

// With the power off (nothing compiled) the models alone say the same: the same params, names
// and Targets, with the saved values
TEST (Bindings, BoundParamsFromTheModelsMatchTheEngine)
{
    RigModel rig;
    edits::addBlock (rig, "Input", {}, 0, 0);
    // Made in the opposite order to the signal: the type fallback takes the first in signal order
    const auto second = edits::addBlock (rig, "Reverb", "Freeverb", 0, 100);
    const auto first = edits::addBlock (rig, "Reverb", "Freeverb", 0, 50);
    edits::addBlock (rig, "Output", {}, 0, 150);
    ASSERT_TRUE (edits::connect (rig, "input", 0, first, 0));
    ASSERT_TRUE (edits::connect (rig, first, 0, second, 0));
    ASSERT_TRUE (edits::connect (rig, second, 0, "output", 0));
    edits::setParam (rig, second, "decay_s", 3.0f, true);

    BindingModel b;
    const auto target = [&b] (const char* id, const std::string& node, const char* param, const char* type)
    {
        b.addBlock (id, "Target");
        b.set (id, "node", yup::String (node));
        b.set (id, "param", param);
        b.set (id, "node_type", type);
    };
    target ("one", second, "mix", "");
    target ("two", second, "mix", "");
    target ("decay", second, "decay_s", "");
    target ("by_type", "gone", "mix", "Reverb");
    target ("lost", "gone", "mix", "");
    target ("no_param", second, "nonsense", "");

    Engine engine;
    engine.prepare (rate, block);
    engine.setBindings (BindingDescription::fromModel (b));
    std::this_thread::sleep_for (std::chrono::milliseconds (50));
    ASSERT_EQ (engine.setRigNow (RigDescription::fromModel (rig)), "");

    const auto sorted = [] (std::vector<Engine::BoundParam> v)
    {
        for (auto& p : v)
            std::sort (p.targets.begin(), p.targets.end());
        std::sort (v.begin(), v.end(), [] (const auto& x, const auto& y) { return std::tie (x.node, x.param) < std::tie (y.node, y.param); });
        return v;
    };
    const auto live = sorted (engine.getBoundParams()), off = sorted (boundParamsOf (rig, b));
    ASSERT_EQ (off.size(), 3u);
    ASSERT_EQ (live.size(), off.size());
    for (std::size_t i = 0; i < off.size(); ++i)
    {
        EXPECT_EQ (off[i].node, live[i].node);
        EXPECT_EQ (off[i].param, live[i].param);
        EXPECT_EQ (off[i].name, live[i].name);
        EXPECT_EQ (off[i].unit, live[i].unit);
        EXPECT_EQ (off[i].targets, live[i].targets);
        EXPECT_FLOAT_EQ (off[i].value, live[i].value);  // no block has run: still the saved values
        EXPECT_FLOAT_EQ (off[i].normalized, live[i].normalized);
    }
}
