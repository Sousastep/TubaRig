// SPDX-License-Identifier: GPL-2.0-or-later
// MIDI binding blocks (PLAN_MIDI_OSC.md): MidiInputState, the input blocks, device resolution,
// and the blocks through Engine::process (RTSan in the rtsan build).

#include "engine/bindings/BindingEdits.h"
#include "engine/bindings/BindingModel.h"
#include "engine/bindings/BindingProgram.h"
#include "engine/graph/Engine.h"
#include "engine/graph/RigEdits.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <memory>
#include <thread>

using namespace tubarig;

namespace
{
using Settings = std::map<std::string, std::string>;

MidiInEvent cc (int ch, int n, int v) { return { static_cast<std::uint8_t> (0xb0 | (ch - 1)), static_cast<std::uint8_t> (n), static_cast<std::uint8_t> (v), 3 }; }
MidiInEvent on (int ch, int n, int v) { return { static_cast<std::uint8_t> (0x90 | (ch - 1)), static_cast<std::uint8_t> (n), static_cast<std::uint8_t> (v), 3 }; }
MidiInEvent off (int ch, int n) { return { static_cast<std::uint8_t> (0x80 | (ch - 1)), static_cast<std::uint8_t> (n), 0, 3 }; }

struct Harness
{
    Harness()
    {
        io.midiIn = { { "id-a", "SoftStep", 0 }, { "id-b", "SoftStep", 1 }, { "id-k", "Keys", 3 } };
        io.midiOut = { { "tubarig-virtual", "TubaRig", 0 }, { "id-synth", "Synth", 4 } };
    }

    void add (const std::string& id, const std::string& type, Settings settings = {})
    {
        d.blocks.push_back ({ id, type, {} });
        d.blocks.back().settings.values = std::move (settings);
    }

    BindingCompiler::Result compile()
    {
        auto r = BindingCompiler::compile (d, state, plan, &io);
        EXPECT_EQ (r.error, "");
        program = std::move (r.program);
        return r;
    }

    void wire (const std::string& from, int fromPort, const std::string& to, int toPort) { d.wires.push_back ({ from, to, fromPort, toPort }); }

    std::vector<MidiOutRequest> sent()
    {
        std::vector<MidiOutRequest> v;
        for (MidiOutRequest r; outQueue.pop (r);)
            v.push_back (r);
        return v;
    }

    void tick()
    {
        BindingEnvironment env;
        env.samples = 64;
        env.midi = midi.get();
        env.midiOut = &outQueue;
        program->tick (pad, 64.0f / 48000.0f, nullptr, env);
    }

    Signal out (const std::string& id, int port) const { return program->getOutput (id, port); }

    BindingDescription d;
    BindingCompiler::State state;
    RenderPlan plan;
    IoDirectory io;
    std::unique_ptr<BindingProgram> program;
    ControllerState pad;
    std::unique_ptr<MidiInputState> midi = std::make_unique<MidiInputState>();
    MidiOutQueue outQueue;
};
} // namespace

//==============================================================================
TEST (Midi, InputStateKeepsDevicesChannelsAndAggregates)
{
    auto s = std::make_unique<MidiInputState>();
    s->apply (0, cc (1, 7, 100));
    s->apply (1, cc (1, 7, 20));
    EXPECT_EQ (s->at (0, 0).cc[7], 100);
    EXPECT_EQ (s->at (1, 0).cc[7], 20);
    EXPECT_EQ (s->at (MidiInputState::anyDevice, 0).cc[7], 20);  // the last one wins
    EXPECT_EQ (s->at (0, MidiInputState::omni).cc[7], 100);
    EXPECT_EQ (s->at (1, 1).cc[7], 0);
    EXPECT_EQ (s->at (MidiInputState::anyDevice, MidiInputState::omni).ccCount[7], 2u);

    // Notes: held per device and channel; aggregates count every holder
    s->apply (0, on (1, 60, 90));
    s->apply (1, on (2, 60, 50));
    EXPECT_EQ (s->at (0, 0).held[60], 1);
    EXPECT_EQ (s->at (MidiInputState::anyDevice, MidiInputState::omni).held[60], 2);
    s->apply (0, on (1, 60, 70));  // retriggered without an off: still one holder
    EXPECT_EQ (s->at (MidiInputState::anyDevice, MidiInputState::omni).held[60], 2);
    EXPECT_EQ (s->at (0, 0).velocity[60], 70);
    s->apply (0, on (1, 60, 0));  // note on with velocity 0 = off
    EXPECT_EQ (s->at (0, 0).held[60], 0);
    EXPECT_EQ (s->at (MidiInputState::anyDevice, MidiInputState::omni).held[60], 1);
    s->apply (0, off (1, 60));  // an off for a note that isn't held changes nothing
    EXPECT_EQ (s->at (MidiInputState::anyDevice, MidiInputState::omni).held[60], 1);
    EXPECT_EQ (s->at (0, 0).noteOffCount[60], 1u);

    // All notes off, and a device going away
    s->apply (1, on (2, 62, 50));
    s->apply (1, cc (2, 123, 0));
    EXPECT_EQ (s->at (1, 1).heldNotes, 0u);
    EXPECT_EQ (s->at (MidiInputState::anyDevice, MidiInputState::omni).heldNotes, 0u);
    s->apply (3, on (5, 40, 100));
    s->releaseDevice (3);
    EXPECT_EQ (s->at (MidiInputState::anyDevice, 4).heldNotes, 0u);

    // Bend, pressure, program; clock and out-of-range slots ignored
    s->apply (0, { 0xe0, 0x7f, 0x7f, 3 });
    EXPECT_FLOAT_EQ (s->at (0, 0).bend, 1.0f);
    s->apply (0, { 0xe0, 0x00, 0x00, 3 });
    EXPECT_FLOAT_EQ (s->at (0, 0).bend, -1.0f);
    s->apply (0, { 0xe0, 0x00, 0x40, 3 });
    EXPECT_FLOAT_EQ (s->at (0, 0).bend, 0.0f);
    s->apply (0, { 0xd3, 77, 0, 2 });
    EXPECT_EQ (s->at (0, 3).pressure, 77);
    s->apply (0, { 0xc0, 5, 0, 2 });
    EXPECT_EQ (s->at (0, 0).program, 5);
    EXPECT_EQ (s->at (0, 0).programCount, 1u);
    s->apply (0, { 0xf8, 0, 0, 1 });
    s->apply (16, cc (1, 1, 1));
    s->apply (-1, cc (1, 1, 1));
    EXPECT_EQ (s->at (MidiInputState::anyDevice, 0).ccCount[1], 0u);
}

TEST (Midi, DescribesMessagesForTheMonitor)
{
    EXPECT_EQ (describeMidi (cc (1, 7, 64)), "ch1 CC 7 = 64");
    EXPECT_EQ (describeMidi (on (2, 60, 100)), "ch2 Note On C3 vel 100");
    EXPECT_EQ (describeMidi (on (2, 61, 0)), "ch2 Note Off C#3");
    EXPECT_EQ (describeMidi (off (16, 0)), "ch16 Note Off C-2");
    EXPECT_EQ (describeMidi ({ 0xc0, 0, 0, 2 }), "ch1 Program 1");
    EXPECT_EQ (describeMidi ({ 0xe0, 0, 0x40, 3 }), "ch1 Bend +0");
    EXPECT_EQ (midiOwner ("a"), midiOwner ("a"));
    EXPECT_NE (midiOwner ("a"), midiOwner ("b"));
}

//==============================================================================
TEST (MidiBindings, RegisteredDescribedAndLabelled)
{
    for (const char* type : { "MidiCC", "MidiNote", "MidiBend", "MidiProgram", "MidiPressure" })
    {
        const auto* info = bedits::infoForType (type);
        ASSERT_NE (info, nullptr) << type;
        EXPECT_STREQ (info->group, "MIDI");
        EXPECT_EQ (info->settings[0].kind, SettingSpec::Kind::midiIn);
    }
    BindingModel m;
    m.addBlock ("cc", "MidiCC");
    EXPECT_EQ (bedits::summary (m.findBlock ("cc")), "any omni 1");
    m.set ("cc", "device", "SoftStep");
    m.set ("cc", "channel", "ch2");
    m.set ("cc", "cc", 7);
    EXPECT_EQ (bedits::summary (m.findBlock ("cc")), "SoftStep ch2 7");

    Harness h;
    h.add ("bad", "MidiCC", { { "channel", "ch17" } });
    EXPECT_NE (BindingCompiler::compile (h.d, h.state, h.plan, &h.io).error, "");
}

TEST (MidiBindings, DevicesOnTheSameChannelStayApart)
{
    Harness h;
    // Two devices with the same name: the identifier picks one
    h.add ("a", "MidiCC", { { "device", "SoftStep" }, { "device_id", "id-a" }, { "channel", "ch1" }, { "cc", "7" } });
    h.add ("b", "MidiCC", { { "device", "SoftStep" }, { "device_id", "id-b" }, { "channel", "ch1" }, { "cc", "7" } });
    h.add ("k", "MidiCC", { { "device", "Keys" }, { "channel", "ch1" }, { "cc", "7" } });  // by name
    h.add ("any", "MidiCC", { { "cc", "7" } });
    h.add ("gone", "MidiCC", { { "device", "Unplugged" }, { "device_id", "id-x" } });
    const auto r = h.compile();
    ASSERT_EQ (r.unresolved, std::vector<std::string> { "gone" });

    h.midi->apply (0, cc (1, 7, 127));
    h.midi->apply (1, cc (1, 7, 0));
    h.midi->apply (3, cc (1, 7, 64));
    h.tick();
    EXPECT_FLOAT_EQ (h.out ("a", 0).x, 1.0f);
    EXPECT_FLOAT_EQ (h.out ("b", 0).x, 0.0f);
    EXPECT_NEAR (h.out ("k", 0).x, 64.0f / 127.0f, 1e-6);
    EXPECT_NEAR (h.out ("any", 0).x, 64.0f / 127.0f, 1e-6);
    EXPECT_FLOAT_EQ (h.out ("gone", 0).x, 0.0f);

    // The device arriving later resolves it on the next compile
    h.io.midiIn.push_back ({ "id-x", "Unplugged", 5 });
    EXPECT_TRUE (h.compile().unresolved.empty());
    // Without a directory, only "any" resolves
    EXPECT_EQ (BindingCompiler::compile (h.d, h.state, h.plan, nullptr).unresolved.size(), 4u);
}

TEST (MidiBindings, CCChangedFiresOncePerMessageNeverOnTheFirstLookOrAfterARecompile)
{
    Harness h;
    h.add ("c", "MidiCC", { { "cc", "7" } });
    h.midi->apply (0, cc (1, 7, 10));  // before the block existed
    h.compile();
    h.tick();
    EXPECT_FALSE (h.out ("c", 1).on());
    h.midi->apply (0, cc (1, 7, 10));  // the same value again still counts as a message
    h.tick();
    EXPECT_TRUE (h.out ("c", 1).on());
    h.tick();
    EXPECT_FALSE (h.out ("c", 1).on());
    h.compile();
    h.tick();
    EXPECT_FALSE (h.out ("c", 1).on());
    // Reading another controller starts fresh
    h.d.blocks[0].settings.values["cc"] = "8";
    h.midi->apply (0, cc (1, 8, 5));
    h.compile();
    h.tick();
    EXPECT_FALSE (h.out ("c", 1).on());
    EXPECT_NEAR (h.out ("c", 0).x, 5.0f / 127.0f, 1e-6);
}

TEST (MidiBindings, NotesHoldVelocityAndTapsInsideOneTick)
{
    Harness h;
    h.add ("n", "MidiNote", { { "device", "SoftStep" }, { "device_id", "id-a" }, { "channel", "ch1" }, { "note", "60" } });
    h.add ("any", "MidiNote", { { "channel", "ch1" } });
    h.compile();
    h.tick();

    h.midi->apply (0, on (1, 60, 127));
    h.tick();
    EXPECT_TRUE (h.out ("n", 0).on());
    EXPECT_FLOAT_EQ (h.out ("n", 1).x, 1.0f);
    EXPECT_EQ (h.out ("n", 2).index(), 60);
    EXPECT_TRUE (h.out ("n", 3).on());
    EXPECT_FALSE (h.out ("n", 4).on());
    h.tick();
    EXPECT_TRUE (h.out ("n", 0).on());
    EXPECT_FALSE (h.out ("n", 3).on());

    // A second note on another device: any note follows both
    h.midi->apply (3, on (1, 64, 40));
    h.tick();
    EXPECT_EQ (h.out ("any", 2).index(), 64);
    EXPECT_FALSE (h.out ("n", 3).on());
    h.midi->apply (0, off (1, 60));
    h.tick();
    EXPECT_FALSE (h.out ("n", 0).on());
    EXPECT_TRUE (h.out ("n", 4).on());
    EXPECT_TRUE (h.out ("any", 0).on());   // 64 still held
    EXPECT_FALSE (h.out ("any", 4).on());  // not the last one
    h.midi->apply (3, off (1, 64));
    h.tick();
    EXPECT_FALSE (h.out ("any", 0).on());
    EXPECT_TRUE (h.out ("any", 4).on());

    // Pressed and released between two ticks: press, release and the gate for one tick
    h.midi->apply (0, on (1, 60, 64));
    h.midi->apply (0, off (1, 60));
    h.tick();
    EXPECT_TRUE (h.out ("n", 0).on());
    EXPECT_TRUE (h.out ("n", 3).on());
    EXPECT_TRUE (h.out ("n", 4).on());
    h.tick();
    EXPECT_FALSE (h.out ("n", 0).on());
}

TEST (MidiBindings, BendProgramAndPressure)
{
    Harness h;
    h.add ("b", "MidiBend", { { "channel", "ch2" } });
    h.add ("p", "MidiProgram");
    h.add ("cp", "MidiPressure");
    h.add ("pp", "MidiPressure", { { "source", "poly" } });
    h.add ("pp62", "MidiPressure", { { "source", "poly" }, { "note", "62" } });
    h.compile();
    h.tick();

    h.midi->apply (0, { 0xe1, 0x00, 0x60, 3 });
    h.midi->apply (0, { 0xc4, 9, 0, 2 });
    h.midi->apply (0, { 0xd0, 127, 0, 2 });
    h.midi->apply (0, on (1, 64, 100));
    h.midi->apply (0, { 0xa0, 64, 50, 3 });
    h.midi->apply (0, { 0xa0, 62, 20, 3 });
    h.tick();
    EXPECT_NEAR (h.out ("b", 0).x, (0x60 * 128 - 8192) / 8191.0f, 1e-6);
    EXPECT_EQ (h.out ("p", 0).index(), 9);
    EXPECT_TRUE (h.out ("p", 1).on());
    EXPECT_FLOAT_EQ (h.out ("cp", 0).x, 1.0f);
    EXPECT_NEAR (h.out ("pp", 0).x, 50.0f / 127.0f, 1e-6);  // the last note played
    EXPECT_NEAR (h.out ("pp62", 0).x, 20.0f / 127.0f, 1e-6);
    h.tick();
    EXPECT_FALSE (h.out ("p", 1).on());

    // No MIDI at all: everything idle
    BindingEnvironment env;
    h.program->tick (h.pad, 0.001f, nullptr, env);
    EXPECT_FLOAT_EQ (h.out ("b", 0).x, 0.0f);
    EXPECT_FLOAT_EQ (h.out ("cp", 0).x, 0.0f);
}

//==============================================================================
TEST (MidiBindings, ThroughTheEngineAndDevicesArrivingLater)
{
    RigModel rig;
    edits::addBlock (rig, "Input", {}, 0, 0);
    edits::addBlock (rig, "Gain", {}, 0, 50);
    edits::addBlock (rig, "Output", {}, 0, 100);
    edits::connect (rig, "input", 0, "gain", 0);
    edits::connect (rig, "gain", 0, "output", 0);
    const std::string gain = "gain";

    BindingDescription b;
    b.blocks.push_back ({ "cc", "MidiCC", {} });
    b.blocks.back().settings.values = { { "device", "SoftStep" }, { "channel", "ch1" }, { "cc", "7" } };
    b.blocks.push_back ({ "note", "MidiNote", {} });
    b.blocks.push_back ({ "bend", "MidiBend", {} });
    b.blocks.push_back ({ "prog", "MidiProgram", {} });
    b.blocks.push_back ({ "press", "MidiPressure", {} });
    b.blocks.push_back ({ "t", "Target", {} });
    b.blocks.back().settings.values = { { "node", gain }, { "param", "gain_db" }, { "mode", "normalized" } };
    b.wires.push_back ({ "cc", "t", 0, 0 });
    b.blocks.push_back ({ "ccout", "MidiCCOut", {} });
    b.blocks.push_back ({ "nout", "MidiNoteOut", {} });
    b.blocks.push_back ({ "pout", "MidiProgramOut", {} });
    b.wires.push_back ({ "cc", "ccout", 0, 0 });
    b.wires.push_back ({ "cc", "nout", 0, 0 });
    b.wires.push_back ({ "cc", "pout", 0, 0 });

    Engine engine;
    MidiOutQueue sent;
    engine.setMidiOutQueue (&sent);
    engine.prepare (48000.0, 64);
    ASSERT_EQ (engine.setRigNow (RigDescription::fromModel (rig)), "");
    engine.setBindings (b);
    const auto settle = [] { std::this_thread::sleep_for (std::chrono::milliseconds (60)); };
    settle();
    EXPECT_EQ (engine.getUnresolvedTargets().size(), 4u);  // cc and the three outputs: no devices yet

    IoDirectory io;
    io.midiIn = { { "uid-1", "SoftStep", 2 } };
    io.midiOut = { { "tubarig-virtual", "TubaRig", 1 } };
    engine.setIoDirectory (io);
    settle();
    EXPECT_TRUE (engine.getUnresolvedTargets().empty());

    auto midi = std::make_unique<MidiInputState>();
    midi->apply (2, cc (1, 7, 127));
    std::vector<float> inL (64, 0.0f), outL (64), outR (64);
    const float* ins[] = { inL.data() };
    float* outs[] = { outL.data(), outR.data() };
    ControllerState pad;
    for (int k = 0; k < 10; ++k)
        engine.process (ins, 1, outs, 2, 64, &pad, midi.get());
    const auto values = engine.getBindingValues();
    ASSERT_TRUE (values.count ("cc"));
    EXPECT_FLOAT_EQ (values.at ("cc")[0].x, 1.0f);

    // CC 127 out, a note on and a program change, each once, on the virtual port
    std::vector<int> statuses;
    for (MidiOutRequest r; sent.pop (r);)
    {
        EXPECT_EQ (r.slot, 1);
        statuses.push_back (r.status);
    }
    ASSERT_EQ (statuses.size(), 3u);
    EXPECT_EQ (std::count (statuses.begin(), statuses.end(), 0xb0), 1);
    EXPECT_EQ (std::count (statuses.begin(), statuses.end(), 0x90), 1);
    EXPECT_EQ (std::count (statuses.begin(), statuses.end(), 0xc0), 1);
    engine.setMidiOutQueue (nullptr);
}

//==============================================================================
TEST (MidiBindings, OutputBlocksRegisteredDescribedAndResolved)
{
    for (const char* type : { "MidiCCOut", "MidiNoteOut", "MidiProgramOut" })
    {
        const auto* info = bedits::infoForType (type);
        ASSERT_NE (info, nullptr) << type;
        EXPECT_STREQ (info->group, "MIDI");
        EXPECT_EQ (info->settings[0].kind, SettingSpec::Kind::midiOut);
    }
    BindingModel m;
    m.addBlock ("o", "MidiCCOut");
    EXPECT_EQ (bedits::summary (m.findBlock ("o")), "TubaRig ch1 1");

    Harness h;
    h.add ("v", "MidiCCOut");                                     // the virtual port, by default
    h.add ("s", "MidiCCOut", { { "device", "Synth" } });
    h.add ("x", "MidiCCOut", { { "device", "Gone" } });
    h.add ("omni", "MidiCCOut", { { "channel", "omni" } });      // outputs have no omni
    EXPECT_NE (BindingCompiler::compile (h.d, h.state, h.plan, &h.io).error, "");
    h.d.blocks.pop_back();
    EXPECT_EQ (h.compile().unresolved, std::vector<std::string> { "x" });
}

TEST (MidiBindings, CCOutSendsOnceAtStartThenOnEachChange)
{
    Harness h;
    h.add ("t", "AnalogTrigger", { { "side", "right" } });
    h.add ("o", "MidiCCOut", { { "device", "Synth" }, { "channel", "ch3" }, { "cc", "74" } });
    h.add ("unwired", "MidiCCOut");
    h.wire ("t", 0, "o", 0);
    h.compile();
    h.tick();
    auto s = h.sent();
    ASSERT_EQ (s.size(), 1u);
    EXPECT_EQ (s[0].slot, 4);
    EXPECT_EQ (s[0].status, 0xb2);
    EXPECT_EQ (s[0].data1, 74);
    EXPECT_EQ (s[0].data2, 0);
    EXPECT_EQ (s[0].size, 3);
    EXPECT_EQ (s[0].owner, midiOwner ("o"));
    h.tick();
    EXPECT_TRUE (h.sent().empty());
    h.pad.axes[static_cast<std::size_t> (GamepadAxis::rightTrigger)] = 0.5f;
    h.tick();
    s = h.sent();
    ASSERT_EQ (s.size(), 1u);
    EXPECT_EQ (s[0].data2, 64);
    h.pad.axes[static_cast<std::size_t> (GamepadAxis::rightTrigger)] = 0.501f;  // the same 7-bit value
    h.tick();
    EXPECT_TRUE (h.sent().empty());
    h.pad.axes[static_cast<std::size_t> (GamepadAxis::rightTrigger)] = 1.0f;
    h.tick();
    s = h.sent();
    ASSERT_EQ (s.size(), 1u);
    EXPECT_EQ (s[0].data2, 127);
}

TEST (MidiBindings, NoteOutPlaysWhileTheGateIsOnAndFollowsTheNote)
{
    // MIDI thru: any note in -> Note Out to the synth
    Harness h;
    h.add ("in", "MidiNote", { { "device", "Keys" } });
    h.add ("o", "MidiNoteOut", { { "device", "Synth" }, { "channel", "ch2" } });
    h.wire ("in", 0, "o", 0);
    h.wire ("in", 1, "o", 1);
    h.wire ("in", 2, "o", 2);
    h.compile();
    h.tick();
    EXPECT_TRUE (h.sent().empty());

    h.midi->apply (3, on (1, 60, 127));
    h.tick();
    auto s = h.sent();
    ASSERT_EQ (s.size(), 1u);
    EXPECT_EQ (s[0].status, 0x91);
    EXPECT_EQ (s[0].data1, 60);
    EXPECT_EQ (s[0].data2, 127);
    h.tick();
    EXPECT_TRUE (h.sent().empty());

    // Legato to another note: off then on
    h.midi->apply (3, on (1, 64, 64));
    h.tick();
    s = h.sent();
    ASSERT_EQ (s.size(), 2u);
    EXPECT_EQ (s[0].status, 0x81);
    EXPECT_EQ (s[0].data1, 60);
    EXPECT_EQ (s[1].status, 0x91);
    EXPECT_EQ (s[1].data1, 64);
    EXPECT_EQ (s[1].data2, 64);

    h.midi->apply (3, off (1, 60));
    h.midi->apply (3, off (1, 64));
    h.tick();
    s = h.sent();
    ASSERT_EQ (s.size(), 1u);
    EXPECT_EQ (s[0].status, 0x81);
    EXPECT_EQ (s[0].data1, 64);

    // Unwired note and velocity: the settings
    Harness g;
    g.add ("b", "Button");
    g.add ("o", "MidiNoteOut", { { "note", "48" }, { "velocity", "90" } });
    g.wire ("b", 0, "o", 0);
    g.compile();
    g.pad.buttons = 1u;
    g.tick();
    s = g.sent();
    ASSERT_EQ (s.size(), 1u);
    EXPECT_EQ (s[0].slot, 0);
    EXPECT_EQ (s[0].status, 0x90);
    EXPECT_EQ (s[0].data1, 48);
    EXPECT_EQ (s[0].data2, 90);
    g.pad.buttons = 0u;
    g.tick();
    s = g.sent();
    ASSERT_EQ (s.size(), 1u);
    EXPECT_EQ (s[0].status, 0x80);
}

TEST (MidiBindings, NoteOutInHzPlaysTheNearestNote)
{
    // A constant frequency into the note inlet: EngineInput's pitch_hz in the app
    for (const auto& [hz, note] : std::vector<std::pair<float, int>> { { 440.0f, 69 }, { 55.0f, 33 }, { 43.65f, 29 } })
    {
        Harness g;
        g.add ("b", "Button");
        g.add ("o", "MidiNoteOut", { { "note_in", "hz" } });
        g.wire ("b", 0, "o", 0);
        g.compile();
        const auto ctl = BindingRegistry::create ("MidiNoteOut");
        BlockConfig c;
        ASSERT_EQ (ctl->configure (g.d.blocks[1].settings, c), "");
        c.device = 0;
        c.connected = 1u | 4u;
        Signal gate { 1.0f, 0.0f }, vel {}, freq { hz, 0.0f };
        const Signal* in[] = { &gate, &vel, &freq };
        MidiOutQueue q;
        const TickContext ctx { g.pad, 0.001f, nullptr, nullptr, noTempo, noAnalysis, nullptr, 0.0, 64, nullptr, nullptr, &q };
        ctl->tick (c, in, nullptr, ctx);
        MidiOutRequest r;
        ASSERT_TRUE (q.pop (r));
        EXPECT_EQ (r.data1, note) << hz;
        // No pitch (0 Hz): the note stops
        freq.x = 0.0f;
        ctl->tick (c, in, nullptr, ctx);
        ASSERT_TRUE (q.pop (r));
        EXPECT_EQ (r.status & 0xf0, 0x80);
    }
}

TEST (MidiBindings, ProgramOutSendsOnEachPress)
{
    Harness h;
    h.add ("b", "Button");
    h.add ("o", "MidiProgramOut", { { "device", "Synth" }, { "program", "5" } });
    h.wire ("b", 0, "o", 0);
    h.compile();
    h.tick();
    EXPECT_TRUE (h.sent().empty());
    for (int press = 0; press < 2; ++press)
    {
        h.pad.buttons = 1u;
        h.tick();
        h.tick();
        auto s = h.sent();
        ASSERT_EQ (s.size(), 1u);
        EXPECT_EQ (s[0].status, 0xc0);
        EXPECT_EQ (s[0].data1, 4);  // program 5
        EXPECT_EQ (s[0].size, 2);
        h.pad.buttons = 0u;
        h.tick();
    }
}
