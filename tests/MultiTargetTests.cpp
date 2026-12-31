// SPDX-License-Identifier: GPL-2.0-or-later
// Targets that write several parameters: the `also` setting, merging and splitting, labels.

#include "engine/bindings/BindingEdits.h"
#include "engine/bindings/BindingModel.h"
#include "engine/graph/BoundParams.h"
#include "engine/graph/Engine.h"
#include "engine/graph/RigEdits.h"

#include <gtest/gtest.h>

#include <chrono>
#include <thread>

using namespace tubarig;

namespace
{
constexpr double rate = 48000.0;
constexpr int block = 64;

/** Three Delays (two named) and a Gain, and an engine to run them. */
struct Rig
{
    Rig()
    {
        edits::addBlock (model, "Input", {}, 0, 0);
        for (const char* type : { "Delay", "Delay", "Delay", "Gain" })
            edits::addBlock (model, type, {}, 0, 50);
        edits::addBlock (model, "Output", {}, 0, 150);
        for (const char* id : { "delay", "delay2", "delay3", "gain" })
        {
            edits::connect (model, "input", 0, id, 0);
            edits::connect (model, id, 0, "output", 0);
        }
        edits::setName (model, "delay", "drum");
        edits::setName (model, "delay2", "solo");
        engine.prepare (rate, block);
    }
    void apply (const BindingModel& b)
    {
        engine.setBindings (BindingDescription::fromModel (b));
        std::this_thread::sleep_for (std::chrono::milliseconds (50));  // let its recompile land first
        ASSERT_EQ (engine.setRigNow (RigDescription::fromModel (model)), "");
    }
    void run (int blocks = 4)
    {
        float in[block] {}, l[block], r[block];
        const float* ins[] = { in };
        float* outs[] = { l, r };
        for (int i = 0; i < blocks; ++i)
            engine.process (ins, 1, outs, 2, block, &pad);
    }
    float param (const std::string& node, const char* id) const
    {
        for (const auto& n : engine.getNodes())
            if (n.id == node)
                return n.node->getParam (n.node->findParam (id));
        return -1.0f;
    }

    RigModel model;
    Engine engine;
    ControllerState pad;
};

void addTarget (BindingModel& m, const char* id, const char* node, const char* param, float y, const char* type = "Delay")
{
    m.addBlock (id, "Target", 0, y);
    m.set (id, "node", node);
    m.set (id, "param", param);
    m.set (id, "node_type", type);
    m.set (id, "mode", "normalized");
    m.connect ("trigger", 0, id, 0);
}

void threeTargets (BindingModel& m)
{
    m.addBlock ("trigger", "AnalogTrigger", 0, 0);
    addTarget (m, "t1", "delay", "feedback", 200);
    addTarget (m, "t2", "delay2", "feedback", 100);
    addTarget (m, "t3", "delay3", "feedback", 300);
    m.getUndoManager().clear();
}

std::string alsoOf (const BindingModel& m, const char* id) { return m.findBlock (id).getProperty ("also").toString().toStdString(); }
} // namespace

TEST (MultiTarget, AlsoReadsAndWrites)
{
    const auto p = parseAlso (" noise gate3.threshold_db (Noise Gate);delay.hp_hz ; nonsense; .x; odd.id.gain_db (Gain);");
    ASSERT_EQ (p.size(), 3u);
    EXPECT_EQ (p[0].node, "noise gate3");
    EXPECT_EQ (p[0].param, "threshold_db");
    EXPECT_EQ (p[0].type, "Noise Gate");
    EXPECT_EQ (p[1].type, "");
    EXPECT_EQ (p[2].node, "odd.id");
    EXPECT_EQ (alsoText (p), "noise gate3.threshold_db (Noise Gate); delay.hp_hz; odd.id.gain_db (Gain)");
    EXPECT_TRUE (parseAlso ("").empty());
}

TEST (MultiTarget, MergedWritesWhatTheThreeDid)
{
    Rig rig;
    BindingModel m;
    threeTargets (m);
    const auto trace = [&]
    {
        std::vector<float> v;
        for (const float x : { 0.0f, 0.3f, 1.0f, 0.55f })
        {
            rig.pad.axes[static_cast<std::size_t> (GamepadAxis::leftTrigger)] = x;
            rig.run();
            for (const char* d : { "delay", "delay2", "delay3" })
                v.push_back (rig.param (d, "feedback"));
        }
        return v;
    };
    rig.apply (m);
    const auto before = trace();
    EXPECT_NE (before[0], before[6]);

    // One box, where the topmost was; one undo step
    EXPECT_EQ (bedits::mergeTargets (m, { "t1", "t2", "t3" }), "t2");
    EXPECT_EQ (bedits::wires (m).size(), 1u);
    EXPECT_EQ (alsoOf (m, "t2"), "delay.feedback (Delay); delay3.feedback (Delay)");
    rig.apply (m);
    EXPECT_EQ (trace(), before);

    // The Inspector finds the box from any of its parameters; the editor sees one block
    const auto bound = rig.engine.getBoundParams();
    ASSERT_EQ (bound.size(), 3u);
    for (const auto& b : bound)
        EXPECT_EQ (b.targets, std::vector<std::string> { "t2" });
    const auto saved = boundParamsOf (rig.model, m);
    ASSERT_EQ (saved.size(), 3u);
    EXPECT_EQ (saved[2].node, "delay3");
    EXPECT_EQ (rig.engine.getBindingValues().size(), 2u);
    EXPECT_EQ (rig.engine.getBindingValues().at ("t2").size(), 1u);

    // Saved and loaded
    BindingModel loaded;
    ASSERT_TRUE (BindingModel::fromJsonString (m.toJsonString(), loaded).wasOk());
    EXPECT_EQ (alsoOf (loaded, "t2"), alsoOf (m, "t2"));

    ASSERT_TRUE (m.getUndoManager().undo());
    EXPECT_TRUE (m.findBlock ("t1").isValid() && m.findBlock ("t3").isValid());
    EXPECT_EQ (alsoOf (m, "t2"), "");
    EXPECT_EQ (bedits::wires (m).size(), 3u);
}

TEST (MultiTarget, SplitUndoesAMerge)
{
    Rig rig;
    BindingModel m;
    threeTargets (m);
    ASSERT_EQ (bedits::mergeTargets (m, { "t1", "t2", "t3" }), "t2");
    EXPECT_TRUE (bedits::splitTarget (m, "trigger").empty());
    const auto ids = bedits::splitTarget (m, "t2");
    ASSERT_EQ (ids.size(), 3u);
    EXPECT_EQ (bedits::wires (m).size(), 3u);
    EXPECT_TRUE (bedits::splitTarget (m, "t2").empty());  // one parameter now
    const auto third = m.findBlock (yup::String (ids[2]));
    EXPECT_EQ (third.getProperty ("node").toString(), "delay3");
    EXPECT_EQ (third.getProperty ("node_type").toString(), "Delay");
    EXPECT_EQ (third.getProperty ("mode").toString(), "normalized");
    EXPECT_FALSE (third.hasProperty ("also"));
    rig.apply (m);
    EXPECT_EQ (rig.engine.getBoundParams().size(), 3u);

    ASSERT_TRUE (m.getUndoManager().undo());
    EXPECT_EQ (bedits::wires (m).size(), 1u);
    EXPECT_NE (alsoOf (m, "t2"), "");
}

TEST (MultiTarget, MergesOnlyWhatActsAlike)
{
    BindingModel m;
    threeTargets (m);
    EXPECT_NE (bedits::mergeProblem (m, { "t1" }), "");
    EXPECT_NE (bedits::mergeProblem (m, { "t1", "trigger" }), "");
    m.set ("t1", "combine", "last");  // the default, said or not
    EXPECT_EQ (bedits::mergeProblem (m, { "t1", "t2" }), "");
    m.set ("t3", "mode", "absolute");
    EXPECT_NE (bedits::mergeProblem (m, { "t1", "t3" }), "");
    EXPECT_EQ (bedits::mergeTargets (m, { "t1", "t3" }), "");
    m.set ("t3", "mode", "normalized");
    m.addBlock ("other", "AnalogTrigger", 0, 0);
    ASSERT_TRUE (bedits::connect (m, "other", 0, "t3", 0));
    EXPECT_NE (bedits::mergeProblem (m, { "t1", "t3" }), "");
}

TEST (MultiTarget, TheLabelNamesEveryParameter)
{
    Rig rig;
    BindingModel m;
    threeTargets (m);
    bedits::mergeTargets (m, { "t1", "t2" });
    EXPECT_EQ (bedits::summary (m.findBlock ("t2")), "feedback: delay2, delay");
    EXPECT_EQ (bedits::summary (m.findBlock ("t2"), &rig.model), "feedback: solo, drum Delay");
    bedits::mergeTargets (m, { "t2", "t3" });
    EXPECT_EQ (bedits::summary (m.findBlock ("t2"), &rig.model), "feedback: solo Delay, drum Delay, delay3");  // one without a name
    addTarget (m, "t4", "gain", "gain_db", 400, "Gain");
    bedits::mergeTargets (m, { "t2", "t4" });
    EXPECT_EQ (bedits::summary (m.findBlock ("t2"), &rig.model), "solo Delay.feedback, drum Delay.feedback, delay3.feedback, gain.gain_db");
}

TEST (MultiTarget, OneMissingParameterLeavesTheOthersWorking)
{
    Rig rig;
    BindingModel m;
    m.addBlock ("trigger", "AnalogTrigger", 0, 0);
    addTarget (m, "t1", "delay", "feedback", 100);
    addTarget (m, "t2", "gone", "size", 200, "Reverb");
    ASSERT_EQ (bedits::mergeTargets (m, { "t1", "t2" }), "t1");
    rig.pad.axes[static_cast<std::size_t> (GamepadAxis::leftTrigger)] = 1.0f;
    rig.apply (m);
    rig.run();
    EXPECT_EQ (rig.engine.getUnresolvedTargets(), std::vector<std::string> { "t1" });
    ASSERT_EQ (rig.engine.getBoundParams().size(), 1u);
    EXPECT_GT (rig.engine.getBoundParams()[0].normalized, 0.9f);
    const auto missing = missingParams (rig.model, bedits::settingsOf (m.findBlock ("t1")));
    ASSERT_EQ (missing.size(), 1u);
    EXPECT_EQ (missing[0].node, "gone");
    EXPECT_EQ (bedits::summary (m.findBlock ("t1"), &rig.model), "drum Delay.feedback, gone.size (gone)");
}
