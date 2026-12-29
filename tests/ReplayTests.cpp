// SPDX-License-Identifier: GPL-2.0-or-later
// PLAN_CAPTURE 12b: a take starts from a fresh engine and replays offline bit for bit. The
// threaded version (background compiles racing the audio thread) is `just replay-test`.
#include "engine/bindings/BindingModel.h"
#include "engine/capture/LiveReplay.h"
#include "engine/capture/TakeReplay.h"
#include "engine/graph/Engine.h"
#include "engine/graph/GraphActionEdit.h"
#include "engine/graph/RigEdits.h"

#include <yup_core/yup_core.h>

#include <gtest/gtest.h>

#include <cmath>
#include <cstring>
#include <functional>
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

// A variant swap's new node takes a shared param from the rig's value, not the live value a
// binding happens to have written when the compile ran.
TEST (Replay, VariantSwapTakesTheRigsValue)
{
    Engine engine;
    engine.prepare (48000.0, 64);
    RigModel model;
    model.addNode ("in", "Input");
    model.addNode ("d", "Delay", "Digital");
    model.addNode ("out", "Output");
    model.connect ("in", 0, "d", 0);
    model.connect ("d", 0, "out", 0);
    model.setParam ("d", "feedback", 20.0f);
    ASSERT_EQ (engine.setRigNow (RigDescription::fromModel (model)), "");
    const auto digital = engine.getNodes()[1].node;
    digital->setParam (digital->findParam ("feedback"), 80.0f);  // as a Target would, any time

    edits::setVariant (model, "d", "JB");
    ASSERT_EQ (engine.setRigNow (RigDescription::fromModel (model)), "");
    const auto jb = engine.getNodes()[1].node;
    ASSERT_NE (jb, digital);
    EXPECT_EQ (jb->getParam (jb->findParam ("feedback")), 20.0f);
}

//==============================================================================
// In-app replay (PLAN_CAPTURE 12c): the live engine plays a take instead of the device.

namespace
{
/** A take of Performance p: a ringing delay first (the fresh start cuts it), then ~2.5 s of the
    scripted performance at callbacks of `block` and odd sizes, with a Rumble on button a. */
std::shared_ptr<capture::LoadedTake> recordTake (Performance& p, const TempDir& tmp, int block, RumbleQueue& rumble, int& rumbled)
{
    p.bindings.addBlock ("rumble", "Rumble");
    p.bindings.connect ("a", 0, "rumble", 0);
    EXPECT_EQ (p.engine.setBindingsNow (BindingDescription::fromModel (p.bindings)), "");
    p.engine.setRumbleQueue (&rumble);
    for (int k = 0; k < static_cast<int> (p.rate * 0.3) / block; ++k)
        p.run (block);
    auto settings = p.settings (tmp.take ("take"));
    settings.bindingsJson = p.bindings.toJsonString().toStdString();
    EXPECT_EQ (p.engine.startTake (settings), "");
    for (int k = 0; k < static_cast<int> (p.rate * 2.5) / block; ++k)
        p.run (k % 3 == 0 ? block : block / 2 + 1);
    const auto summary = p.engine.stopTake();
    EXPECT_GE (summary.graphActions, 3u);
    for (RumbleRequest r; rumble.pop (r);)
        ++rumbled;
    std::string error;
    auto take = capture::loadTake (settings.folder, error);
    EXPECT_EQ (error, "");
    return take;
}

/** The device, while a take replays: loud noise on the mic, a gamepad pressing everything and
    MIDI, none of which may reach the engine; the main thread applies the graph actions the
    bindings fire (compiled at once, as setRigNow). Returns the device's output, and per device
    callback where the take was before and after it. */
struct Device
{
    struct Callback
    {
        std::uint64_t before = 0, after = 0;
        std::vector<float> left;
    };

    std::vector<Callback> play (Performance& p, const std::vector<int>& sizes, int maxCallbacks, const std::function<void (int)>& each = {})
    {
        std::vector<Callback> out;
        std::uint32_t junk = 99u;
        ControllerState pad;
        pad.connected = true;
        pad.buttons = 0xffffffffu;  // everything held
        auto midi = std::make_unique<MidiInputState>();
        const MidiInRecord cc { 0, { 0xb0, 74, 3, 3 } };
        midi->apply (0, cc.event);
        for (int d = 0; d < maxCallbacks; ++d)
        {
            const auto status = p.engine.getReplayStatus();
            if (! status.active || status.finished || status.looping)
                break;
            if (each)
                each (d);
            const int n = sizes[static_cast<std::size_t> (d) % sizes.size()];
            std::vector<float> in (static_cast<std::size_t> (n)), l (static_cast<std::size_t> (n)), r (static_cast<std::size_t> (n));
            for (auto& x : in)
            {
                junk = junk * 1664525u + 1013904223u;
                x = static_cast<float> (static_cast<double> (junk >> 8) / 8388608.0 - 1.0);
            }
            const float* ins[] = { in.data() };
            float* outs[] = { l.data(), r.data() };
            const MidiInBatch batch { &cc, 1, 0 };
            Callback c;
            c.before = p.engine.getReplayStatus().position;
            p.engine.process (ins, 1, outs, 2, n, &pad, midi.get(), &batch);
            c.after = p.engine.getReplayStatus().position;
            c.left = std::move (l);
            out.push_back (std::move (c));
            for (GraphAction action; p.engine.popGraphAction (action);)
                if (applyGraphAction (p.model, action).commit)
                    EXPECT_EQ (p.engine.setRigNow (RigDescription::fromModel (p.model), action.seq), "");
        }
        return out;
    }
};
} // namespace

// Replay from the take's start with its own rig and bindings, through Engine::process at other
// device callback sizes, matches the take (and so offline replay) bit for bit, every recorded
// callback and every sample the device gets; the mic, the gamepad and MIDI in are ignored, the
// graph actions land on their recorded callbacks, rumble is muted.
TEST (LiveReplay, FromTheStartMatchesTheTakeBitForBit)
{
    for (const double rate : { 44100.0, 96000.0 })
        for (const int block : { 64, 333 })
        {
            TempDir tmp;
            Performance p (rate, block);
            RumbleQueue rumble;
            int rumbled = 0;
            const auto take = recordTake (p, tmp, block, rumble, rumbled);
            ASSERT_NE (take, nullptr);
            ASSERT_TRUE (take->heard.has_value());
            EXPECT_GT (rumbled, 0);

            // The take's own rig (its graph actions changed the model since)
            ASSERT_TRUE (RigModel::fromJsonString (yup::String (take->rigJson), p.model).wasOk());
            p.engine.setRig (RigDescription::fromModel (p.model));  // queued: the fresh start takes it
            ASSERT_EQ (p.engine.startReplay (take, {}), "");
            EXPECT_TRUE (p.engine.isReplaying());
            EXPECT_NE (p.engine.startTake (p.settings (tmp.take ("again"))), "") << "no recording while replaying";

            const std::vector<int> sizes = block == 64 ? std::vector<int> { 64, 17, 1, 50, 64 } : std::vector<int> { 100, 333, 7, 256 };
            Device device;
            const auto played = device.play (p, sizes, 1000000);
            const auto status = p.engine.getReplayStatus();
            EXPECT_TRUE (status.finished);
            EXPECT_EQ (status.position, take->samples);
            EXPECT_TRUE (status.exactPossible) << status.notes.size();
            EXPECT_EQ (status.verified, take->control.callbacks.size());
            EXPECT_EQ (status.diverged, 0u) << capture::describeStatus (status);
            EXPECT_EQ (status.lateLandings, 0u);
            EXPECT_EQ (status.underruns, 0u);

            // Every sample the device got is heard.wav's (silence while the lead filled)
            const auto& heard = take->heard->channels[0];
            std::uint64_t compared = 0, differing = 0;
            for (const auto& c : played)
            {
                ASSERT_LE (c.after - c.before, c.left.size());
                for (std::uint64_t i = 0; i < c.after - c.before; ++i, ++compared)
                    if (std::memcmp (&c.left[i], &heard[c.before + i], sizeof (float)) != 0)
                        ++differing;
                for (std::size_t i = c.after - c.before; i < c.left.size() && c.after < take->samples; ++i)
                    EXPECT_EQ (c.left[i], 0.0f) << "priming is silent";
            }
            EXPECT_EQ (compared, take->samples);
            EXPECT_EQ (differing, 0u);
            int rumbledOnReplay = 0;
            for (RumbleRequest r; rumble.pop (r);)
                ++rumbledOnReplay;
            EXPECT_EQ (rumbledOnReplay, 0) << "rumble is muted";

            // Live again afterwards: the mic reaches the engine
            p.engine.stopReplay();
            EXPECT_FALSE (p.engine.isReplaying());
            EXPECT_EQ (p.engine.startTake (p.settings (tmp.take ("again"))), "");
            p.engine.stopTake();
        }
}

// A/B: B plays heard.wav from the same sample, after a 20 ms crossfade; with another rig, A
// differs. The region plays muted from its pre-roll, is heard from `from` and ends at `to`; a
// looping region waits at its end for the app to restart it.
TEST (LiveReplay, AbSwitchAndRegion)
{
    TempDir tmp;
    Performance p (48000.0, 64);
    RumbleQueue rumble;
    int rumbled = 0;
    const auto take = recordTake (p, tmp, 64, rumble, rumbled);
    ASSERT_NE (take, nullptr);
    const auto& heard = take->heard->channels[0];

    ASSERT_TRUE (RigModel::fromJsonString (yup::String (take->rigJson), p.model).wasOk());
    edits::setParam (p.model, "delay", "trim_in", -6.0f);  // a mix edit
    p.engine.setRig (RigDescription::fromModel (p.model));
    ASSERT_EQ (p.engine.startReplay (take, {}), "");
    Device device;
    const std::uint64_t switchAt = 48000;  // B from 1 s on
    bool switched = false;
    const auto played = device.play (p, { 64 }, 1000000, [&] (int)
    {
        if (! switched && p.engine.getReplayStatus().position >= switchAt)
        {
            p.engine.setReplayHeard (true);
            switched = true;
        }
    });
    ASSERT_TRUE (switched);
    EXPECT_TRUE (p.engine.getReplayStatus().heard);
    std::uint64_t sameBefore = 0, before = 0, sameAfter = 0, after = 0, switchedAt = 0;
    for (const auto& c : played)
        for (std::uint64_t i = 0; i < c.after - c.before; ++i)
        {
            const auto pos = c.before + i;
            const bool same = std::memcmp (&c.left[i], &heard[pos], sizeof (float)) == 0;
            if (switchedAt == 0 && pos >= switchAt && c.before >= switchAt)
                switchedAt = c.before;
            if (switchedAt == 0)
            {
                ++before;
                sameBefore += same && heard[pos] != 0.0f ? 1u : 0u;
            }
            else if (pos >= switchedAt + 960)
            {
                ++after;
                sameAfter += same ? 1u : 0u;
            }
        }
    EXPECT_GT (before, 0u);
    EXPECT_LT (sameBefore, before / 10) << "A is the edited rig";
    EXPECT_EQ (sameAfter, after) << "B is heard.wav, sample for sample";
    p.engine.stopReplay();

    // A region with a pre-roll, looping
    capture::ReplaySettings region;
    region.from = 36000;   // 0.75 s
    region.to = 72000;     // 1.5 s (the take is ~1.7 s)
    region.preRollSeconds = 0.5;
    region.loop = true;
    ASSERT_EQ (p.engine.startReplay (take, region), "");
    const auto loop = device.play (p, { 64 }, 1000000);
    const auto status = p.engine.getReplayStatus();
    EXPECT_TRUE (status.looping);
    EXPECT_EQ (status.position, 72000u);
    EXPECT_EQ (status.start, take->startOf[take->callbackAt (12000)]);
    float beforeFrom = 0.0f, inRegion = 0.0f;
    for (const auto& c : loop)
        for (std::uint64_t i = 0; i < c.after - c.before; ++i)
            (c.before + i < 36000 ? beforeFrom : inRegion) = std::max (c.before + i < 36000 ? beforeFrom : inRegion, std::abs (c.left[i]));
    EXPECT_EQ (beforeFrom, 0.0f) << "the pre-roll is muted";
    EXPECT_GT (inRegion, 0.01f);
    p.engine.stopReplay();
    EXPECT_FALSE (p.engine.isReplaying());
}

// A region's start gets the bypass and variant the take's graph actions had set by then; blocks
// the take never switched keep the mix's settings.
TEST (LiveReplay, RegionStartFoldsTheTakesSwitches)
{
    TempDir tmp;
    Performance p (48000.0, 64);
    RumbleQueue rumble;
    int rumbled = 0;
    const auto take = recordTake (p, tmp, 64, rumble, rumbled);
    ASSERT_NE (take, nullptr);
    ASSERT_FALSE (take->graphRigs.empty());

    // The take's state at its last landing, and the start's
    std::size_t lastLanding = 0;
    std::uint32_t lastSeq = 0;
    for (std::size_t k = 0; k < take->control.callbacks.size(); ++k)
        if (take->control.callbacks[k].graphLanded.has_value())
        {
            lastLanding = k;
            lastSeq = *take->control.callbacks[k].graphLanded;
        }
    ASSERT_GT (lastSeq, 0u);
    RigModel model;
    ASSERT_TRUE (RigModel::fromJsonString (yup::String (take->rigJson), model).wasOk());
    edits::setParam (model, "delay", "trim_out", -3.0f);  // a mix edit stays
    capture::foldTakeGraphState (model, *take, lastLanding + 1);
    RigModel want;
    for (const auto& [seq, json] : take->graphRigs)
        if (seq == lastSeq)
            ASSERT_TRUE (RigModel::fromJsonString (yup::String (json), want).wasOk());
    const auto node = [] (const RigModel& m) { for (auto& n : RigDescription::fromModel (m).nodes) if (n.id == "delay") return n; return RigDescription::Node {}; };
    const auto param = [] (const RigDescription::Node& n, const char* id) { for (auto& [pid, v] : n.params) if (pid == id) return v; return 0.0f; };
    EXPECT_EQ (node (model).variant, node (want).variant);
    EXPECT_EQ (param (node (model), "bypass"), param (node (want), "bypass"));
    EXPECT_EQ (param (node (model), "trim_out"), -3.0f);

    // At the start: the take's starting switches
    capture::foldTakeGraphState (model, *take, 0);
    RigModel start;
    ASSERT_TRUE (RigModel::fromJsonString (yup::String (take->rigJson), start).wasOk());
    EXPECT_EQ (node (model).variant, node (start).variant);
    EXPECT_EQ (param (node (model), "bypass"), param (node (start), "bypass"));
    EXPECT_EQ (param (node (model), "trim_out"), -3.0f);
}

// The Takes window's Play with the power off: refused as it is, exact once the power is turned on
// just before it.
TEST (LiveReplay, PlaysExactlyRightAfterPowerOn)
{
    TempDir tmp;
    Performance p (48000.0, 64);
    RumbleQueue rumble;
    int rumbled = 0;
    const auto take = recordTake (p, tmp, 64, rumble, rumbled);
    ASSERT_NE (take, nullptr);
    p.engine.setPower (false);
    ASSERT_TRUE (RigModel::fromJsonString (yup::String (take->rigJson), p.model).wasOk());
    p.engine.setRig (RigDescription::fromModel (p.model));
    EXPECT_NE (p.engine.startReplay (take, {}), "");
    EXPECT_FALSE (p.engine.isReplaying());

    EXPECT_EQ (p.engine.setPower (true), "");
    ASSERT_EQ (p.engine.startReplay (take, {}), "");
    Device device;
    device.play (p, { 64 }, 1000000);
    const auto status = p.engine.getReplayStatus();
    EXPECT_TRUE (status.finished);
    EXPECT_EQ (status.verified, take->control.callbacks.size());
    EXPECT_EQ (status.diverged, 0u) << capture::describeStatus (status);
    p.engine.stopReplay();
    EXPECT_TRUE (p.engine.isPowered());
}

// Stopping a replay clears what the take left ringing (loops, tails), whether it was stopped on
// the way or had reached its end: the engine is live again, and silent until something is played.
TEST (LiveReplay, StoppingClearsWhatTheTakeLeftRinging)
{
    TempDir tmp;
    Performance p (48000.0, 64);
    RumbleQueue rumble;
    int rumbled = 0;
    const auto take = recordTake (p, tmp, 64, rumble, rumbled);
    ASSERT_NE (take, nullptr);
    for (const bool toTheEnd : { false, true })
    {
        // The take's rig, its delay ringing on for long after
        ASSERT_TRUE (RigModel::fromJsonString (yup::String (take->rigJson), p.model).wasOk());
        p.engine.setRig (RigDescription::fromModel (p.model));
        ASSERT_EQ (p.engine.startReplay (take, {}), "");
        Device device;
        const auto played = device.play (p, { 64 }, toTheEnd ? 1000000 : 900);
        float loudest = 0.0f;
        for (const auto& c : played)
            for (const float x : c.left)
                loudest = std::max (loudest, std::abs (x));
        EXPECT_GT (loudest, 0.01f);
        EXPECT_EQ (p.engine.getReplayStatus().finished, toTheEnd);

        const auto peak = [&] (int callbacks, bool quiet)
        {
            float x = 0.0f;
            for (int k = 0; k < callbacks; ++k)
            {
                p.run (64, quiet);
                for (const float v : p.l)
                    x = std::max (x, std::abs (v));
            }
            return x;
        };
        if (toTheEnd)
            EXPECT_EQ (peak (50, true), 0.0f) << "silent until it is stopped";
        p.engine.stopReplay();
        EXPECT_FALSE (p.engine.isReplaying());
        EXPECT_LT (peak (1500, true), 1.0e-6f) << "2 s of silence in: nothing rings (a delay variant's own noise is far below)";
        EXPECT_GT (peak (1500, false), 0.01f) << "live again";
    }
}
