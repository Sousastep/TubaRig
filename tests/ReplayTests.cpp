// SPDX-License-Identifier: GPL-2.0-or-later
// PLAN_CAPTURE 12b: a take starts from a fresh engine and replays offline bit for bit. The
// threaded version (background compiles racing the audio thread) is `just replay-test`.
#include "engine/bindings/BindingModel.h"
#include "engine/capture/TakeReplay.h"
#include "engine/graph/Engine.h"
#include "engine/graph/GraphActionEdit.h"
#include "engine/graph/RigEdits.h"

#include <yup_core/yup_core.h>

#include <gtest/gtest.h>

#include <cmath>
#include <memory>

using namespace tubarig;

namespace
{
struct TempDir
{
    TempDir()
        : dir (yup::File::getSpecialLocation (yup::File::tempDirectory)
                   .getChildFile ("tubarig-replay-" + yup::String::toHexString (yup::Random::getSystemRandom().nextInt64())))
    {
        dir.createDirectory();
    }
    ~TempDir() { dir.deleteRecursively(); }
    std::string take (const char* name) const { return dir.getChildFile (name).getFullPathName().toStdString(); }
    yup::File dir;
};

/** Input -> Delay (Digital) -> Output. A bypasses the delay, B switches its variant, LT moves
    its feedback, MIDI CC 74 its time: everything a take records, single-threaded. */
struct Performance
{
    explicit Performance (double sampleRate = 48000.0, int block = 256)
    {
        edits::addBlock (model, "Input", {}, 0, 0);
        edits::addBlock (model, "Delay", "Digital", 0, 50);
        edits::addBlock (model, "Output", {}, 0, 100);
        edits::connect (model, "input", 0, "delay", 0);
        edits::connect (model, "delay", 0, "output", 0);
        edits::connect (model, "delay", 1, "output", 0);
        edits::setParam (model, "delay", "feedback", 60.0f);
        bindings.addBlock ("a", "Button");
        bindings.addBlock ("bypass", "GraphAction");
        bindings.set ("bypass", "node", "delay");
        bindings.connect ("a", 1, "bypass", 0);
        bindings.addBlock ("b", "Button");
        bindings.set ("b", "button", "b");
        bindings.addBlock ("variant", "GraphAction");
        bindings.set ("variant", "action", "variant");
        bindings.set ("variant", "node", "delay");
        bindings.set ("variant", "arg", "next");
        bindings.connect ("b", 1, "variant", 0);
        bindings.addBlock ("lt", "AnalogTrigger");
        bindings.addBlock ("fb", "Target");
        bindings.set ("fb", "node", "delay");
        bindings.set ("fb", "param", "feedback");
        bindings.set ("fb", "mode", "normalized");
        bindings.connect ("lt", 0, "fb", 0);
        bindings.addBlock ("cc", "MidiCC");
        bindings.set ("cc", "cc", 74);
        bindings.addBlock ("time", "Target");
        bindings.set ("time", "node", "delay");
        bindings.set ("time", "param", "time_ms");
        bindings.set ("time", "mode", "normalized");
        bindings.connect ("cc", 0, "time", 0);

        engine.prepare (sampleRate, block);
        engine.setIoDirectory ({ { { "test-id", "Test MIDI", 0 } }, {} });
        EXPECT_EQ (engine.setBindingsNow (BindingDescription::fromModel (bindings)), "");
        EXPECT_EQ (engine.setRigNow (RigDescription::fromModel (model)), "");
        rate = sampleRate;
    }

    capture::TakeSettings settings (const std::string& folder) const
    {
        capture::TakeSettings s;
        s.folder = folder;
        s.rigJson = model.toJsonString().toStdString();
        s.bindingsJson = bindings.toJsonString().toStdString();
        s.deviceInputs = 1;
        s.deviceOutputs = 2;
        s.fadeOut = false;  // no audio thread to fade it
        return s;
    }

    /** One callback: a burst of noise every 0.5 s (silence when `quiet`), the scripted pad and
        MIDI; then the main thread's graph actions, landing the callback after. */
    void run (int n, bool quiet = false)
    {
        in.assign (static_cast<std::size_t> (n), 0.0f);
        l.assign (static_cast<std::size_t> (n), 0.0f);
        r.assign (static_cast<std::size_t> (n), 0.0f);
        for (int i = 0; i < n; ++i)
        {
            noise = noise * 1664525u + 1013904223u;
            const bool burst = std::fmod (static_cast<double> (pos + static_cast<std::uint64_t> (i)) / rate, 0.5) < 0.05;
            in[static_cast<std::size_t> (i)] = quiet || ! burst ? 0.0f : 0.3f * static_cast<float> (static_cast<double> (noise >> 8) / 8388608.0 - 1.0);
        }
        const double t = static_cast<double> (pos) / rate;
        pad.connected = true;
        pad.buttons = 0;
        if (std::fmod (t, 0.7) < 0.03)
            pad.buttons |= 1u << static_cast<unsigned> (GamepadButton::south);
        if (std::fmod (t + 0.2, 1.1) < 0.03)
            pad.buttons |= 1u << static_cast<unsigned> (GamepadButton::east);
        pad.axes[static_cast<std::size_t> (GamepadAxis::leftTrigger)] = static_cast<float> (0.5 + 0.4 * std::sin (3.0 * t));
        events.clear();
        if (std::floor ((t + n / rate) / 0.13) != std::floor (t / 0.13))
            events.push_back ({ 0, { 0xb0, 74, static_cast<std::uint8_t> (static_cast<int> (64.0 + 60.0 * std::sin (t))), 3 } });
        for (const auto& e : events)
            midi->apply (e.slot, e.event);
        const MidiInBatch batch { events.data(), static_cast<int> (events.size()), 0 };
        const float* ins[] = { in.data() };
        float* outs[] = { l.data(), r.data() };
        engine.process (ins, 1, outs, 2, n, &pad, midi.get(), &batch);
        pos += static_cast<std::uint64_t> (n);

        for (GraphAction action; engine.popGraphAction (action);)
            if (applyGraphAction (model, action).commit)
            {
                EXPECT_EQ (engine.setRigNow (RigDescription::fromModel (model), action.seq), "");
                if (engine.isRecording())
                    engine.saveTakeRig (action.seq, model.toJsonString().toStdString());
                ++actions;
            }
    }

    RigModel model;
    BindingModel bindings;
    Engine engine;
    double rate = 48000.0;
    ControllerState pad;
    std::unique_ptr<MidiInputState> midi = std::make_unique<MidiInputState>();
    std::vector<MidiInRecord> events;
    std::uint32_t noise = 777u;
    std::uint64_t pos = 0;
    int actions = 0;
    std::vector<float> in, l, r;
};
} // namespace

// Rec restarts the engine fresh: the delay's tail from before the take is gone, the take starts
// from silence, and offline replay nulls it bit for bit, graph actions, bindings, MIDI and all.
TEST (Replay, FreshTakeNullsOffline)
{
    for (const double rate : { 44100.0, 96000.0 })
        for (const int block : { 64, 333 })
        {
            TempDir tmp;
            Performance p (rate, block);
            for (int k = 0; k < static_cast<int> (rate * 0.6) / block; ++k)
                p.run (block);  // the delay is ringing
            const auto folder = tmp.take ("take");
            ASSERT_EQ (p.engine.startTake (p.settings (folder)), "");
            float heardWhileQuiet = 0.0f;
            for (int k = 0; k < static_cast<int> (rate * 0.1) / block; ++k)
            {
                p.run (block, true);  // silence in: a fresh delay says nothing
                for (const float x : p.l)
                    heardWhileQuiet = std::max (heardWhileQuiet, std::abs (x));
            }
            EXPECT_EQ (heardWhileQuiet, 0.0f) << "the tail from before the take carried on";
            for (int k = 0; k < static_cast<int> (rate * 3.0) / block; ++k)
                p.run (k % 3 == 0 ? block : block / 2 + 1);
            const auto summary = p.engine.stopTake();
            ASSERT_EQ (summary.error, "");
            EXPECT_FALSE (summary.damaged) << summary.damage;
            EXPECT_GE (summary.graphActions, 4u);
            EXPECT_EQ (summary.manualEdits, 0u);

            const auto info = capture::readTakeInfo (folder);
            ASSERT_TRUE (info.has_value());
            EXPECT_TRUE (info->fresh);
            EXPECT_EQ (info->maxBlock, block);
            EXPECT_EQ (info->build, std::string (capture::buildConfig()));
            ASSERT_EQ (info->midiIn.size(), 1u);
            EXPECT_EQ (info->midiIn[0].name, "Test MIDI");
            const auto control = capture::readControlFile (folder + "/control.bin");
            ASSERT_TRUE (control.has_value());
            EXPECT_FALSE (control->callbacks.front().midiState.empty());  // CC 74 was moved before the take

            const auto result = capture::replayTake (folder);
            EXPECT_EQ (result.error, "");
            EXPECT_TRUE (result.exactExpected) << capture::describeReplay (result);
            EXPECT_TRUE (result.nulls) << capture::describeReplay (result);
            EXPECT_TRUE (result.heardCompared);
            EXPECT_EQ (result.graphMissing, 0);
            EXPECT_EQ (result.graphLandings, static_cast<int> (summary.graphActions));

            // With another rig it renders, says so and doesn't null
            auto other = p.model.toJsonString().toStdString();
            RigModel changed;
            ASSERT_TRUE (RigModel::fromJsonString (yup::String (other), changed).wasOk());
            edits::setParam (changed, "delay", "trim_out", -6.0f);
            capture::ReplayOptions options;
            options.rigJson = changed.toJsonString().toStdString();
            const auto withOther = capture::replayTake (folder, options);
            EXPECT_EQ (withOther.error, "");
            EXPECT_FALSE (withOther.exactExpected);
            EXPECT_FALSE (withOther.nulls);
        }
}

// A reused node's new param values land on the callback its plan does, not when the compile
// ran (a background compile overlaps many callbacks).
TEST (Replay, ParamChangesLandWithThePlan)
{
    Performance p;
    p.run (256);
    const auto node = p.engine.getNodes()[1].node;
    const int trim = node->findParam ("trim_out");
    edits::setParam (p.model, "delay", "trim_out", -12.0f);
    ASSERT_EQ (p.engine.setRigNow (RigDescription::fromModel (p.model)), "");
    EXPECT_EQ (node->getParam (trim), 0.0f);  // compiled, not landed
    p.run (256);
    EXPECT_EQ (node->getParam (trim), -12.0f);
}

// A variant swap's new node takes a shared param from the value the old one was compiled with,
// not the live value a binding happens to have written when the compile ran.
TEST (Replay, VariantSwapTakesTheCompiledValue)
{
    Engine engine;
    engine.prepare (48000.0, 64);
    RigDescription rig;
    rig.nodes = { { "in", "Input", "", {} }, { "d", "Delay", "Digital", { { "feedback", 20.0f } } }, { "out", "Output", "", {} } };
    rig.cords = { { "in", "d", 0, 0 }, { "d", "out", 0, 0 } };
    ASSERT_EQ (engine.setRigNow (rig), "");
    const auto digital = engine.getNodes()[1].node;
    digital->setParam (digital->findParam ("feedback"), 80.0f);  // as a Target would, any time

    rig.nodes[1] = { "d", "Delay", "JB", {} };  // feedback not given: by role from Digital
    ASSERT_EQ (engine.setRigNow (rig), "");
    const auto jb = engine.getNodes()[1].node;
    ASSERT_NE (jb, digital);
    EXPECT_EQ (jb->getParam (jb->findParam ("feedback")), 20.0f);
}
