// SPDX-License-Identifier: GPL-2.0-or-later
// OSC out (PLAN_MIDI_OSC.md 10c): the encoder and the OSC Send binding block, ticked directly and
// through Engine::process (RTSan in the rtsan build).

#include "engine/bindings/BindingEdits.h"
#include "engine/bindings/BindingModel.h"
#include "engine/bindings/BindingProgram.h"
#include "engine/graph/Engine.h"
#include "engine/graph/RigEdits.h"
#include "engine/io/Osc.h"

#include <gtest/gtest.h>

#include <chrono>
#include <thread>
#include <vector>

using namespace tubarig;

namespace
{
OscOutRequest request (const std::string& address, OscOutRequest::Type type, float value)
{
    OscOutRequest r;
    copyText (r.address, address);
    r.type = type;
    r.value = value;
    return r;
}

std::vector<std::uint8_t> encode (const OscOutRequest& r)
{
    std::vector<std::uint8_t> out (256);
    out.resize (static_cast<std::size_t> (encodeOsc (r, out.data(), 256)));
    return out;
}

using Bytes = std::vector<std::uint8_t>;

struct Harness
{
    void add (const std::string& id, const std::string& type, std::map<std::string, std::string> settings = {})
    {
        d.blocks.push_back ({ id, type, {} });
        d.blocks.back().settings.values = std::move (settings);
    }
    void wire (const std::string& from, int fromPort, const std::string& to, int toPort) { d.wires.push_back ({ from, to, fromPort, toPort }); }
    void compile()
    {
        auto r = BindingCompiler::compile (d, state, plan);
        ASSERT_EQ (r.error, "");
        program = std::move (r.program);
    }
    /** One tick of dt seconds; returns what it sent. */
    std::vector<OscOutRequest> tick (float dt = 0.001f)
    {
        BindingEnvironment env;
        env.osc = &queue;
        program->tick (pad, dt, nullptr, env);
        std::vector<OscOutRequest> v;
        for (OscOutRequest r; queue.pop (r);)
            v.push_back (r);
        return v;
    }
    void trigger (float v) { pad.axes[static_cast<std::size_t> (GamepadAxis::rightTrigger)] = v; }

    BindingDescription d;
    BindingCompiler::State state;
    RenderPlan plan;
    std::unique_ptr<BindingProgram> program;
    ControllerState pad;
    OscOutQueue queue;
};
} // namespace

//==============================================================================
TEST (Osc, EncodesOsc10Messages)
{
    // "/a" padded to 4, ",f" padded to 4, 0.5f big-endian
    EXPECT_EQ (encode (request ("/a", OscOutRequest::Type::float32, 0.5f)),
               (Bytes { '/', 'a', 0, 0, ',', 'f', 0, 0, 0x3f, 0x00, 0x00, 0x00 }));
    // A 4-character address still gets 4 zero bytes
    EXPECT_EQ (encode (request ("/abc", OscOutRequest::Type::int32, -2.4f)),
               (Bytes { '/', 'a', 'b', 'c', 0, 0, 0, 0, ',', 'i', 0, 0, 0xff, 0xff, 0xff, 0xfe }));
    EXPECT_EQ (encode (request ("/led", OscOutRequest::Type::boolean, 1.0f)), (Bytes { '/', 'l', 'e', 'd', 0, 0, 0, 0, ',', 'T', 0, 0 }));
    EXPECT_EQ (encode (request ("/led", OscOutRequest::Type::boolean, 0.2f)), (Bytes { '/', 'l', 'e', 'd', 0, 0, 0, 0, ',', 'F', 0, 0 }));
    EXPECT_EQ (encode (request ("/go", OscOutRequest::Type::none, 0.0f)), (Bytes { '/', 'g', 'o', 0, ',', 0, 0, 0 }));
    // Refused: no leading slash, too small a buffer
    EXPECT_TRUE (encode (request ("a", OscOutRequest::Type::float32, 0.0f)).empty());
    std::uint8_t small[8];
    EXPECT_EQ (encodeOsc (request ("/a", OscOutRequest::Type::float32, 0.5f), small, 8), 0);

    EXPECT_EQ (describeOsc (request ("/a", OscOutRequest::Type::float32, 0.5f)), "/a 0.500");
    EXPECT_EQ (describeOsc (request ("/a", OscOutRequest::Type::int32, 3.6f)), "/a 4");
    EXPECT_EQ (describeOsc (request ("/a", OscOutRequest::Type::boolean, 1.0f)), "/a true");
    EXPECT_TRUE (isValidOscAddress ("/leds/1/brightness"));
    for (const char* bad : { "", "leds", "/has space", "/a*", "/a#", "/a,b" })
        EXPECT_FALSE (isValidOscAddress (bad)) << bad;
}

//==============================================================================
TEST (OscBindings, RegisteredDescribedAndRefusingBadSettings)
{
    const auto* info = bedits::infoForType ("OscSend");
    ASSERT_NE (info, nullptr);
    EXPECT_STREQ (info->group, "OSC");
    BindingModel m;
    m.addBlock ("o", "OscSend");
    EXPECT_EQ (bedits::summary (m.findBlock ("o")), "/tubarig/value 9000");

    for (const auto& [key, value] : std::vector<std::pair<std::string, std::string>> {
             { "address", "nope" }, { "address", "/a b" }, { "port", "0" }, { "port", "70000" }, { "arg_type", "string" }, { "mode", "x" } })
    {
        Harness h;
        h.add ("o", "OscSend", { { key, value } });
        EXPECT_NE (BindingCompiler::compile (h.d, h.state, h.plan).error, "") << key << " " << value;
    }
}

TEST (OscBindings, ChangeModeSendsChangesAtMostRateHzWithTheLastValueArriving)
{
    Harness h;
    h.add ("t", "AnalogTrigger", { { "side", "right" } });
    h.add ("o", "OscSend", { { "address", "/leds/level" }, { "host", "10.0.0.7" }, { "port", "8000" }, { "rate_hz", "100" } });
    h.wire ("t", 0, "o", 0);
    h.compile();

    auto s = h.tick();  // the starting value goes out once
    ASSERT_EQ (s.size(), 1u);
    EXPECT_STREQ (s[0].address.data(), "/leds/level");
    EXPECT_STREQ (s[0].host.data(), "10.0.0.7");
    EXPECT_EQ (s[0].port, 8000);
    EXPECT_EQ (s[0].type, OscOutRequest::Type::float32);
    EXPECT_FLOAT_EQ (s[0].value, 0.0f);
    EXPECT_TRUE (h.tick().empty());  // unchanged

    // A fast sweep: at most one message per 10 ms, the last value arriving after it stops
    int sent = 0;
    float last = -1.0f;
    for (int k = 1; k <= 100; ++k)
    {
        h.trigger (static_cast<float> (k) / 100.0f);
        for (const auto& r : h.tick())
        {
            ++sent;
            last = r.value;
        }
    }
    EXPECT_GE (sent, 9);
    EXPECT_LE (sent, 11);
    for (int k = 0; k < 20; ++k)
        for (const auto& r : h.tick())
        {
            ++sent;
            last = r.value;
        }
    EXPECT_FLOAT_EQ (last, 1.0f);

    // rate 0: every change
    Harness g;
    g.add ("t", "AnalogTrigger", { { "side", "right" } });
    g.add ("o", "OscSend", { { "rate_hz", "0" }, { "arg_type", "int" } });
    g.wire ("t", 0, "o", 0);
    g.compile();
    g.tick();
    for (int k = 1; k <= 10; ++k)
    {
        g.trigger (static_cast<float> (k));
        const auto r = g.tick();
        ASSERT_EQ (r.size(), 1u);
        EXPECT_EQ (r[0].type, OscOutRequest::Type::int32);
    }
}

TEST (OscBindings, TriggerModeAndTheSendInlet)
{
    Harness h;
    h.add ("t", "AnalogTrigger", { { "side", "right" } });
    h.add ("b", "Button");
    h.add ("press", "Toggle");  // unused, keeps ids apart
    h.add ("o", "OscSend", { { "mode", "trigger" }, { "arg_type", "none" }, { "address", "/go" } });
    h.wire ("t", 0, "o", 0);
    h.wire ("b", 1, "o", 1);  // Button press (Trigger) -> send
    h.compile();
    h.trigger (0.7f);
    EXPECT_TRUE (h.tick().empty());  // trigger mode: changes don't send
    h.pad.buttons = 1u;
    auto s = h.tick();
    ASSERT_EQ (s.size(), 1u);
    EXPECT_STREQ (s[0].address.data(), "/go");
    EXPECT_EQ (s[0].type, OscOutRequest::Type::none);
    EXPECT_TRUE (h.tick().empty());  // held: one per press

    // No queue: dropped, never a crash
    h.pad.buttons = 0u;
    h.tick();
    h.pad.buttons = 1u;
    h.program->tick (h.pad, 0.001f, nullptr, {});
}

//==============================================================================
TEST (OscBindings, ThroughTheEngine)
{
    constexpr int block = 64;
    RigModel model;
    edits::addBlock (model, "Input", {}, 0, 0);
    edits::addBlock (model, "Output", {}, 0, 50);
    edits::connect (model, "input", 0, "output", 0);
    Engine engine;
    engine.prepare (48000.0, block);
    OscOutQueue queue;
    engine.setOscOutQueue (&queue);

    BindingModel b;
    b.addBlock ("interval", "Interval");
    b.set ("interval", "period_s", 0.1);
    b.addBlock ("o", "OscSend");
    b.set ("o", "mode", "trigger");
    b.set ("o", "address", "/tick");
    b.connect ("interval", 0, "o", 1);
    engine.setBindings (BindingDescription::fromModel (b));
    std::this_thread::sleep_for (std::chrono::milliseconds (50));
    ASSERT_EQ (engine.setRigNow (RigDescription::fromModel (model)), "");
    ASSERT_EQ (engine.getBindingError(), "");

    float in[block] {}, l[block], r[block];
    const float* ins[] = { in };
    float* outs[] = { l, r };
    for (int k = 0; k < 750; ++k)  // 1 s
        engine.process (ins, 1, outs, 2, block, nullptr);
    int count = 0;
    for (OscOutRequest req; queue.pop (req);)
    {
        ++count;
        EXPECT_STREQ (req.address.data(), "/tick");
        EXPECT_EQ (req.port, 9000);
    }
    EXPECT_EQ (count, 9);  // at 0.1 ... 0.9 s
    engine.setOscOutQueue (nullptr);
}
