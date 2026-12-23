// SPDX-License-Identifier: GPL-2.0-or-later
// 14b (PLAN_VFX): the visuals engine and the LED bell: snapshots, frames, the wire, the port.
#include "engine/bindings/BindingProgram.h"
#include "engine/capture/TakeReplay.h"
#include "engine/graph/Engine.h"
#include "engine/graph/RigEdits.h"
#include "engine/presets/Performance.h"
#include "engine/presets/PlayerExport.h"
#include "engine/visuals/BellPort.h"
#include "engine/visuals/VisualPlayer.h"
#include "engine/visuals/Visuals.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <fcntl.h>
#include <random>
#include <set>
#include <stdlib.h>
#include <termios.h>
#include <thread>
#include <unistd.h>

using namespace tubarig;

namespace
{
/** The firmware's own decoder (SousaVFX/serial_params.h). */
size_t cobsDecode (const uint8_t* src, size_t srcLen, uint8_t* dst, size_t dstMax)
{
    size_t readIdx = 0;
    size_t writeIdx = 0;
    while (readIdx < srcLen)
    {
        uint8_t code = src[readIdx++];
        if (code == 0 || readIdx + code - 1 > srcLen)
            return 0;
        for (uint8_t i = 1; i < code; i++)
        {
            if (writeIdx >= dstMax)
                return 0;
            dst[writeIdx++] = src[readIdx++];
        }
        if (code < 0xFF && readIdx < srcLen)
        {
            if (writeIdx >= dstMax)
                return 0;
            dst[writeIdx++] = 0;
        }
    }
    return writeIdx;
}

/** What is left of a frame without the low bytes. */
BellBytes coarse (BellBytes b)
{
    b[18] = b[19] = 0;
    return b;
}

/** What the firmware's recvCOBSFrames() makes of a stream of bytes. */
struct Firmware
{
    std::vector<uint8_t> encoded;
    std::vector<BellBytes> frames;
    int bad = 0, questions = 0;
    bool old = false;  // from before the low bytes: only 18 bytes are a frame, and it never answers

    void receive (const uint8_t* data, size_t n)
    {
        for (size_t i = 0; i < n; ++i)
        {
            if (data[i] != 0)
            {
                encoded.push_back (data[i]);
                continue;
            }
            BellBytes b {};
            const auto length = encoded.size() <= 21 ? cobsDecode (encoded.data(), encoded.size(), b.data(), b.size()) : 0;
            if (length == oldBellBytes || (length == b.size() && ! old))
                frames.push_back (b);
            else if (length == 1 && b[0] == '?')
                ++questions;
            else
                ++bad;
            encoded.clear();
        }
    }
};

enum Byte { brightness, radius, divisionHi, divisionLo, width, curve, rotation, fadeIn, fadeOut, peak, pattern, gradient, mask, hue, hueSpan, volume, volumeSwing, saturation, rotationLow, gradientLow };

double divisionsOf (const BellBytes& b) { return b[divisionHi] + b[divisionLo] / 256.0; }

constexpr double rate = 48000.0;

/** Input -> VFX Send (its level) and Output, bindings, and a Visuals canvas, played without threads. */
struct Show
{
    Show()
    {
        edits::addBlock (rig, "Input", {}, 0, 0);
        edits::addBlock (rig, "VFX Send", {}, 0, 50);
        edits::addBlock (rig, "Output", {}, 0, 100);
        edits::connect (rig, "input", 0, "vfx send", 0);
        edits::connect (rig, "input", 0, "output", 0);
    }

    void addBell()
    {
        visuals.addBlock ("look", "ManualLook");
        visuals.addBlock ("bell", "LedBell");
        visuals.connect ("look", 0, "bell", 0);
    }

    std::string start (int blockSize)
    {
        block = blockSize;
        engine.prepare (rate, block);
        engine.setBindingsNow (BindingDescription::fromModel (bindings));
        if (auto e = engine.setRigNow (RigDescription::fromModel (rig)); ! e.empty())
            return e;
        return applyVisuals();
    }

    std::string applyVisuals()
    {
        auto c = visuals::compile (BindingDescription::fromModel (visuals), visuals.getSeed(), state);
        if (c.program == nullptr)
            return c.error;
        c.program->layout = engine.setVisualSources (c.program->sources);
        std::this_thread::sleep_for (std::chrono::milliseconds (50));  // setVisualSources compiles on the worker
        player.setProgram (std::move (c.program));
        return {};
    }

    /** level: the input's amplitude by time. */
    void play (double seconds, const std::function<float (double)>& level = [] (double) { return 0.0f; })
    {
        std::vector<float> in (static_cast<std::size_t> (block)), out (in.size());
        const float* ins[] = { in.data() };
        float* outs[] = { out.data() };
        for (const auto end = at + static_cast<std::int64_t> (seconds * rate); at < end;)
        {
            const int n = static_cast<int> (std::min<std::int64_t> (block, end - at));
            for (int i = 0; i < n; ++i)
            {
                const double t = static_cast<double> (at + i) / rate;
                in[static_cast<std::size_t> (i)] = level (t) * static_cast<float> (std::sin (2.0 * 3.14159265358979 * 110.0 * t));
            }
            engine.process (ins, 1, outs, 1, n, &pad);
            at += n;
            for (VisualSnapshot s; engine.getVisualQueue().pop (s);)
            {
                ++snapshots;
                player.push (s);
                while (player.isReady())
                    frames.push_back (player.step());
            }
        }
    }

    RigModel rig;
    BindingModel bindings;
    VisualModel visuals;
    Engine engine;
    BindingCompiler::State state;
    VisualPlayer player;
    ControllerState pad;
    std::vector<BellFrame> frames;
    int block = 64, snapshots = 0;
    std::int64_t at = 0;
};

/** A cable without a Teensy: what the port writes comes out of `far`. */
struct Pty
{
    Pty()
    {
        far = posix_openpt (O_RDWR | O_NOCTTY | O_NONBLOCK);
        grantpt (far);
        unlockpt (far);
        path = ptsname (far);
    }
    ~Pty() { unplug(); }
    void unplug()
    {
        if (far >= 0)
            close (far);
        far = -1;
    }
    void read (Firmware& firmware) const
    {
        uint8_t data[512];
        for (ssize_t n; (n = ::read (far, data, sizeof (data))) > 0;)
            firmware.receive (data, static_cast<size_t> (n));
    }

    int far = -1;
    std::string path;
};

double timed (const std::function<void()>& f)
{
    const auto start = std::chrono::steady_clock::now();
    f();
    return std::chrono::duration<double> (std::chrono::steady_clock::now() - start).count();
}

BellBytes someBytes (int i)
{
    BellState s;
    s.brightness = static_cast<float> (i % 100) * 0.01f;
    s.rotation = static_cast<float> (i % 7) / 7.0f;
    return encodeBell (s, 1.0f, BellMask::angle);
}
} // namespace

//==============================================================================
TEST (Bell, FramesDecodeWithTheFirmwaresDecoder)
{
    std::mt19937 random (1);
    Firmware firmware;
    std::vector<BellBytes> sent;
    for (int i = 0; i < 20000; ++i)
    {
        BellBytes b;
        for (auto& v : b)
            v = random() % 3 == 0 ? 0 : static_cast<std::uint8_t> (random());  // many zeros: COBS is about them
        if (i == 0)
            b.fill (0);
        if (i == 1)
            b.fill (255);
        std::array<std::uint8_t, maxBellFrame> frame;
        const auto n = frameBell (b, frame);
        ASSERT_EQ (n, maxBellFrame);
        ASSERT_EQ (std::count (frame.begin(), frame.end(), 0), 1);
        firmware.receive (frame.data(), n);
        sent.push_back (b);
    }
    EXPECT_EQ (firmware.bad, 0);
    EXPECT_EQ (firmware.frames, sent);
}

TEST (Bell, ValuesBecomeTheFirmwaresBytes)
{
    // Its own boot values, from what they mean
    BellState s;
    auto b = encodeBell (s, 1.0f, BellMask::angle);
    EXPECT_EQ (b[brightness], 255);
    EXPECT_EQ (b[radius], 255);
    EXPECT_EQ (b[curve], 127);
    EXPECT_EQ (b[hueSpan], 255);
    EXPECT_EQ (b[saturation], 240);
    EXPECT_EQ (b[mask], 0);

    // Whole divisions arrive whole
    for (int d = 1; d <= 255; ++d)
    {
        s.divisions = static_cast<float> (d);
        b = encodeBell (s, 1.0f, BellMask::index);
        EXPECT_EQ (divisionsOf (b), d);
    }
    // Never near 4 with the angle mask; allowed without a seam
    for (int i = 0; i <= 65536; ++i)
    {
        s.divisions = static_cast<float> (i) / 256.0f;
        const auto d = divisionsOf (encodeBell (s, 1.0f, BellMask::angle));
        ASSERT_TRUE (d <= 3.5 || d >= 4.5) << s.divisions << " -> " << d;
    }
    s.divisions = 4.0f;
    EXPECT_EQ (divisionsOf (encodeBell (s, 1.0f, BellMask::index)), 4.0);

    // The maximum scales; phases wrap; nonsense stays in range
    s.brightness = 1.0f;
    s.rotation = 1.25f;
    s.gradient = -0.25f;
    s.radius = std::nanf ("");
    s.width = 7.0f;
    s.pattern = 99;
    b = encodeBell (s, 0.66f, BellMask::angle);
    EXPECT_EQ (b[brightness], 168);
    EXPECT_EQ (b[rotation], 64);
    EXPECT_EQ (b[gradient], 192);
    EXPECT_EQ (b[radius], 0);
    EXPECT_EQ (b[width], 255);
    EXPECT_LT (b[pattern], numBellPatterns);
    EXPECT_EQ (blackBell()[brightness], 0);
}

//==============================================================================
TEST (Visuals, BlocksAreMarkedForTheirCanvas)
{
    for (const char* t : { "Button", "Stick", "AnalogTrigger", "MidiCC", "MidiNoteOut", "OscSend", "Target", "GraphAction", "TapTempo", "Transport", "Rumble", "ToVisuals" })
    {
        EXPECT_EQ (canvasOf (t), BlockCanvas::bindings) << t;
        EXPECT_EQ (VisualRegistry::create (t), nullptr) << t;
        EXPECT_NE (BindingRegistry::create (t), nullptr) << t;
    }
    for (const char* t : { "Scale", "Curve", "Smooth", "Compare", "Logic", "Edge", "Latch", "Toggle", "LooperState", "GateState", "EngineInput" })
    {
        EXPECT_EQ (canvasOf (t), BlockCanvas::both) << t;
        EXPECT_NE (VisualRegistry::create (t), nullptr) << t;
    }
    for (const char* t : { "FromRig", "FromBindings", "Look", "Scenes", "Divisions", "Palette", "ManualLook", "LedBell" })
    {
        EXPECT_EQ (canvasOf (t), BlockCanvas::visuals) << t;
        EXPECT_EQ (BindingRegistry::create (t), nullptr) << t;
    }
    // Everything both registries list is one or the other
    for (const auto& e : BindingRegistry::entries())
        EXPECT_EQ (VisualRegistry::create (e.type) != nullptr, canvasOf (e.type) == BlockCanvas::both) << e.type;
}

TEST (Visuals, FileRoundTripAndErrors)
{
    Show s;
    s.addBell();
    s.visuals.addBlock ("bass", "FromRig");
    s.visuals.set ("bass", "node", "vfx send");
    s.visuals.connect ("bass", 0, "look", 1);
    const auto json = s.visuals.toJsonString();
    VisualModel again;
    ASSERT_TRUE (VisualModel::fromJsonString (json, again).wasOk());
    EXPECT_EQ (again.toJsonString(), json);
    EXPECT_EQ (again.getSeed(), 1u);

    // Each kind refuses the other's file, and the other's blocks
    BindingModel b;
    EXPECT_TRUE (BindingModel::fromJsonString (json, b).failed());
    EXPECT_TRUE (VisualModel::fromJsonString (BindingModel().toJsonString(), again).failed());
    EXPECT_TRUE (VisualModel::fromJsonString (json.replace ("LedBell", "Stick"), again).failed());

    const auto error = [] (VisualModel& m)
    {
        BindingCompiler::State state;
        return visuals::compile (BindingDescription::fromModel (m), 1, state).error;
    };
    EXPECT_EQ (error (s.visuals), "");
    s.visuals.addBlock ("bell2", "LedBell");
    EXPECT_NE (error (s.visuals).find ("only one LED Bell"), std::string::npos);
    s.visuals.removeBlock ("bell2");
    s.visuals.set ("look", "pattern", "stripes");
    EXPECT_NE (error (s.visuals).find ("stripes"), std::string::npos);
}

//==============================================================================
TEST (Visuals, TheBellFollowsTheTuba)
{
    Show s;
    s.addBell();
    s.visuals.addBlock ("tuba", "FromRig");
    s.visuals.set ("tuba", "node", "vfx send");
    s.visuals.connect ("tuba", 0, "look", 1);  // radius
    ASSERT_EQ (s.start (64), "");
    s.play (1.0);
    ASSERT_NEAR (static_cast<double> (s.frames.size()), 260.0, 2.0);
    EXPECT_NEAR (s.snapshots, 375, 1);
    EXPECT_TRUE (s.frames.back().on);
    EXPECT_EQ (s.frames.back().bytes[radius], 0);
    EXPECT_EQ (s.frames.back().bytes[brightness], 168);  // 66 %
    s.play (0.5, [] (double) { return 0.5f; });
    EXPECT_GT (s.frames.back().bytes[radius], 200);
    s.play (2.0);
    EXPECT_LT (s.frames.back().bytes[radius], 5);
}

TEST (Visuals, SameInputAndSeedGiveTheSameBytesAtAnyBlockSize)
{
    const auto run = [] (int block)
    {
        Show s;
        s.addBell();
        s.visuals.addBlock ("tuba", "FromRig");
        s.visuals.set ("tuba", "node", "vfx send");
        s.visuals.addBlock ("smooth", "Smooth");
        s.visuals.connect ("tuba", 0, "smooth", 0);
        s.visuals.connect ("smooth", 0, "look", 2);
        s.visuals.addBlock ("beat", "EngineInput");
        s.visuals.set ("beat", "signal", "beat");
        s.visuals.addBlock ("flip", "Toggle");
        s.visuals.connect ("beat", 1, "flip", 0);
        s.visuals.connect ("flip", 0, "look", 0);
        s.visuals.set ("look", "rotation_speed", "1.3");
        EXPECT_EQ (s.start (block), "");
        s.play (4.0, [] (double t) { return static_cast<float> (0.4 + 0.4 * std::sin (t * 3.0)); });
        std::vector<BellBytes> bytes;
        for (const auto& f : s.frames)
            bytes.push_back (f.bytes);
        return bytes;
    };
    const auto a = run (64);
    EXPECT_GT (std::set<BellBytes> (a.begin(), a.end()).size(), 500u);  // it moves
    EXPECT_EQ (a, run (64));
    // The same samples in 1024s: only what arrives per callback may differ, and nothing here does
    const auto big = run (1024);
    ASSERT_GE (big.size() + 6, a.size());
    for (std::size_t i = 0; i < std::min (a.size(), big.size()); ++i)
        ASSERT_EQ (a[i], big[i]) << "frame " << i;
}

TEST (Visuals, BeatsAreCountedOnceEach)
{
    Show s;
    s.addBell();
    s.visuals.addBlock ("beat", "EngineInput");
    s.visuals.set ("beat", "signal", "beat");
    s.visuals.addBlock ("flip", "Toggle");
    s.visuals.connect ("beat", 1, "flip", 0);
    s.visuals.connect ("flip", 0, "look", 0);
    ASSERT_EQ (s.start (128), "");
    s.play (20.0);  // 120 BPM: a beat is 24000 samples, on a frame's edge every time
    int changes = 0;
    for (std::size_t i = 1; i < s.frames.size(); ++i)
        changes += s.frames[i].bytes[brightness] != s.frames[i - 1].bytes[brightness] ? 1 : 0;
    EXPECT_NEAR (changes, 39, 1);
}

TEST (Visuals, TriggersFromTheBindingsAreCountedNotSampled)
{
    Show s;
    s.addBell();
    s.bindings.addBlock ("a", "Button");
    s.bindings.addBlock ("rt", "AnalogTrigger");
    s.bindings.set ("rt", "side", "right");
    s.bindings.addBlock ("send", "ToVisuals");
    s.bindings.set ("send", "name", "solo");
    s.bindings.connect ("rt", 0, "send", 0);
    s.bindings.connect ("a", 0, "send", 1);
    s.bindings.connect ("a", 1, "send", 2);
    s.visuals.addBlock ("solo", "FromBindings");
    s.visuals.set ("solo", "name", "solo");
    s.visuals.addBlock ("flip", "Toggle");
    s.visuals.connect ("solo", 0, "look", 1);
    s.visuals.connect ("solo", 1, "look", 2);
    s.visuals.connect ("solo", 2, "flip", 0);
    s.visuals.connect ("flip", 0, "look", 0);
    ASSERT_EQ (s.start (32), "");
    s.play (0.2);
    EXPECT_EQ (s.frames.back().bytes[brightness], 0);

    // Presses of one 32-sample callback, a quarter of a snapshot's distance
    int changes = 0, gates = 0;
    s.pad.axes[static_cast<std::size_t> (GamepadAxis::rightTrigger)] = 0.5f;
    for (int i = 0; i < 25; ++i)
    {
        const auto before = s.frames.size();
        s.pad.buttons = 1u << static_cast<unsigned> (GamepadButton::south);
        s.play (32 / rate);
        s.pad.buttons = 0;
        s.play (0.0301);
        for (auto k = before; k < s.frames.size(); ++k)
        {
            changes += s.frames[k].bytes[brightness] != s.frames[k - 1].bytes[brightness] ? 1 : 0;
            gates += s.frames[k].bytes[width] == 255 ? 1 : 0;
        }
    }
    EXPECT_EQ (changes, 25);
    EXPECT_EQ (gates, 25) << "a press shorter than a frame opens the gate for one";
    EXPECT_NEAR (s.frames.back().bytes[radius], 128, 1);
}

TEST (Visuals, AFreshStartRestartsTheShow)
{
    Show s;
    s.addBell();
    s.visuals.set ("look", "rotation_speed", "0.7");
    ASSERT_EQ (s.start (64), "");
    s.player.rebuild = [] (const VisualProgram& old)
    {
        BindingCompiler::State fresh;
        auto c = visuals::compile (old.description, old.seed, fresh);
        c.program->layout = old.layout;
        return std::move (c.program);
    };
    s.play (1.3);
    EXPECT_GT (s.frames.back().bytes[rotation], 20);
    ASSERT_EQ (s.engine.restartFresh (false), "");
    const auto before = s.frames.size();
    s.play (0.02);
    ASSERT_GT (s.frames.size(), before);
    EXPECT_LE (s.frames[before].bytes[rotation], 1);
}

TEST (Visuals, EditsAndLostBlocksDontDisturb)
{
    Show s;
    s.addBell();
    s.visuals.addBlock ("tuba", "FromRig");
    s.visuals.set ("tuba", "node", "vfx send");
    s.visuals.connect ("tuba", 0, "look", 1);
    ASSERT_EQ (s.start (64), "");
    const auto loud = [] (double) { return 0.7f; };
    s.play (0.5, loud);
    ASSERT_GT (s.frames.back().bytes[radius], 200);

    // A source more, ahead of it in the list: snapshots under way still follow the old one
    s.visuals.addBlock ("state", "LooperState");
    s.visuals.set ("state", "node", "gone");
    ASSERT_EQ (s.applyVisuals(), "");
    const auto edited = s.frames.size();
    s.play (0.5, loud);
    for (auto i = edited; i < s.frames.size(); ++i)
        ASSERT_GT (s.frames[i].bytes[radius], 200) << i;

    // The Rig loses its send: dark, no crash
    edits::deleteBlocks (s.rig, { "vfx send" });
    ASSERT_EQ (s.engine.setRigNow (RigDescription::fromModel (s.rig)), "");
    s.play (0.3, loud);
    EXPECT_EQ (s.frames.back().bytes[radius], 0);
}

TEST (Visuals, DelayMovesTheLightAndOffIsAtOnce)
{
    const auto firstLit = [] (const char* delay)
    {
        Show s;
        s.addBell();
        s.visuals.set ("bell", "delay_ms", delay);
        s.visuals.addBlock ("tuba", "FromRig");
        s.visuals.set ("tuba", "node", "vfx send");
        s.visuals.connect ("tuba", 0, "look", 1);
        EXPECT_EQ (s.start (64), "");
        s.play (1.0, [] (double t) { return t > 0.3 ? 0.7f : 0.0f; });
        for (std::size_t i = 0; i < s.frames.size(); ++i)
            if (s.frames[i].bytes[brightness] > 0 && s.frames[i].bytes[radius] > 50)
                return static_cast<int> (i);
        return -1;
    };
    const int now = firstLit ("0");
    ASSERT_GT (now, 0);
    EXPECT_EQ (firstLit ("100") - now, 26);

    Show s;
    s.addBell();
    s.visuals.set ("bell", "on", "off");
    ASSERT_EQ (s.start (64), "");
    s.play (0.1);
    EXPECT_FALSE (s.frames.back().on);
    EXPECT_EQ (s.frames.back().bytes[brightness], 0);
}

TEST (Visuals, AloneTheShowGoesOn)
{
    Show s;
    s.addBell();
    s.visuals.set ("look", "rotation_speed", "1");
    ASSERT_EQ (s.start (64), "");
    s.play (0.5);
    const auto a = s.player.stepAlone().bytes[rotation];
    for (int i = 0; i < 65; ++i)
        s.player.stepAlone();
    const auto b = s.player.stepAlone().bytes[rotation];
    EXPECT_NEAR (static_cast<std::uint8_t> (b - a), 32, 2);  // 1/4 s of a 2 s bar
    // The engine comes back where it was: at once
    const auto before = s.frames.size();
    s.play (0.1);
    EXPECT_NEAR (static_cast<double> (s.frames.size() - before), 26.0, 2.0);
}

TEST (Visuals, PaceSpreadsACallbackOut)
{
    VisualPace pace;
    VisualSnapshot s;
    s.callback = 1024;
    double last = 0.0;
    for (int i = 1; i < 400; ++i)
    {
        const double jitter = 0.002 * ((i * 7) % 5) / 5.0;
        s.sample = static_cast<std::uint64_t> (i) * 1024;
        const double now = i * 1024 / rate + jitter;
        pace.arrived (s, now);
        const double p = pace.position (i * 1024 / rate + 0.003);
        if (i > 100)
        {
            EXPECT_NEAR (p - last, 1024.0, 12.0);       // steady although the callbacks aren't
            EXPECT_LT (p, static_cast<double> (s.sample));  // never ahead of what has arrived
        }
        last = p;
    }
}

//==============================================================================
TEST (BellPort, SendsDecodableFramesAndABlackOneAtTheEnd)
{
    Pty pty;
    Firmware firmware;
    {
        BellPort port ([&pty] { return std::vector<BellPort::Device> { { pty.path, "123" } }; });
        for (int i = 1; i < 300; ++i)
        {
            port.send (someBytes (i), "", i / 260.0);
            pty.read (firmware);
        }
        EXPECT_EQ (port.getStatus().state, BellPort::State::connected);
        EXPECT_EQ (port.getStatus().sent, 299u);
        std::thread reader ([&]
                            {
                                for (int i = 0; i < 100; ++i)
                                {
                                    pty.read (firmware);
                                    std::this_thread::sleep_for (std::chrono::milliseconds (1));
                                }
                            });
        port.release();
        reader.join();
        EXPECT_EQ (port.getStatus().state, BellPort::State::off);
    }
    pty.read (firmware);
    EXPECT_EQ (firmware.bad, 0);
    ASSERT_EQ (firmware.frames.size(), 300u);
    EXPECT_EQ (firmware.frames[10], coarse (someBytes (11)));
    EXPECT_EQ (firmware.frames.back(), blackBell());
}

TEST (BellPort, AsksWhatTheFirmwareTakes)
{
    // New firmware answers: from then on it gets the low bytes too
    Pty pty;
    Firmware firmware;
    BellPort port ([&pty] { return std::vector<BellPort::Device> { { pty.path, "" } }; });
    int answered = 0;
    for (int i = 0; i < 260 * 12; ++i)
    {
        port.send (someBytes (i), "", i / 260.0);
        pty.read (firmware);
        if (firmware.questions > answered)
        {
            ++answered;
            ASSERT_EQ (::write (pty.far, "SousaVFX 20 1900\n", 17), 17);
        }
    }
    EXPECT_EQ (firmware.bad, 0);
    EXPECT_EQ (firmware.questions, 3) << "at once, after 1 s, then every 10 s";
    EXPECT_EQ (firmware.frames.back(), someBytes (260 * 12 - 1));
    EXPECT_EQ (firmware.frames.size(), 260u * 12u);
    EXPECT_NE (port.getStatus().text.find ("1.9 ms"), std::string::npos) << port.getStatus().text;

    // Old firmware doesn't: it gets the frames it knows
    Pty oldPty;
    Firmware oldFirmware;
    oldFirmware.old = true;
    BellPort oldPort ([&oldPty] { return std::vector<BellPort::Device> { { oldPty.path, "" } }; });
    for (int i = 0; i < 260 * 12; ++i)
    {
        oldPort.send (someBytes (i), "", i / 260.0);
        oldPty.read (oldFirmware);
    }
    EXPECT_EQ (oldFirmware.bad, 0);
    EXPECT_EQ (oldFirmware.questions, 5);
    EXPECT_EQ (oldFirmware.frames.size(), 260u * 12u);
    EXPECT_NE (oldPort.getStatus().text.find ("old"), std::string::npos);
}

TEST (BellPort, AStalledPortNeverBlocks)
{
    Pty pty;
    BellPort port ([&pty] { return std::vector<BellPort::Device> { { pty.path, "" } }; });
    port.send (someBytes (0), "", 0.0);  // connects: looking who has the port takes a while (the show has no bell yet)
    double worst = 0.0;
    for (int i = 0; i < 2000; ++i)  // nobody reads; under 2 s of it, so it stays connected
        worst = std::max (worst, timed ([&] { port.send (someBytes (i), "", i * 0.0005); }));
    EXPECT_LT (worst, 0.05);
    auto status = port.getStatus();
    EXPECT_GT (status.skipped, 500u);
    EXPECT_EQ (status.state, BellPort::State::connected);

    // It reads again: whole frames only, so the next good one shows
    Firmware firmware;
    for (int i = 0; i < 50; ++i)
    {
        pty.read (firmware);
        port.send (someBytes (i), "", 1.0 + i * 0.001);
    }
    pty.read (firmware);
    EXPECT_EQ (firmware.bad, 0);
    EXPECT_EQ (firmware.frames.back(), coarse (someBytes (49)));

    // Stalled for good: it says so, and leaving doesn't hang either
    for (int i = 0; i < 2000; ++i)
        worst = std::max (worst, timed ([&] { port.send (someBytes (i), "", 2.0 + i * 0.0015); }));
    EXPECT_LT (worst, 0.05);
    EXPECT_NE (port.getStatus().sent, status.sent);
    EXPECT_LT (timed ([&] { port.release(); }), 0.5);
}

TEST (BellPort, ReplugReconnectsByItself)
{
    auto pty = std::make_unique<Pty>();
    bool plugged = true;
    int looks = 0;
    BellPort port ([&]
                   {
                       ++looks;
                       return plugged ? std::vector<BellPort::Device> { { pty->path, "4059080" } } : std::vector<BellPort::Device> {};
                   });
    double now = 0.0, worst = 0.0;
    const auto run = [&] (double seconds)
    {
        Firmware f;
        for (const double end = now + seconds; now < end; now += 1.0 / 260.0)
        {
            worst = std::max (worst, timed ([&] { port.send (someBytes (static_cast<int> (now * 260.0)), "4059080", now); }));
            if (plugged)
                pty->read (f);
        }
        return f.frames.size();
    };
    EXPECT_GT (run (0.5), 100u);
    pty->unplug();
    plugged = false;
    looks = 0;
    run (3.0);
    EXPECT_EQ (port.getStatus().state, BellPort::State::searching);
    EXPECT_LE (looks, 3);
    pty = std::make_unique<Pty>();
    plugged = true;
    EXPECT_GT (run (2.0), 200u);
    EXPECT_EQ (port.getStatus().state, BellPort::State::connected);
    EXPECT_LT (worst, 0.1);

    // Another serial number is another Teensy
    port.send (someBytes (1), "999", now);
    EXPECT_NE (port.getStatus().text.find ("999"), std::string::npos);
}

//==============================================================================
TEST (Visuals, TheThreadFollowsTheEngineAndLeavesTheBellDark)
{
    Pty pty;
    Firmware firmware;
    Show s;
    s.addBell();
    s.visuals.addBlock ("tuba", "FromRig");
    s.visuals.set ("tuba", "node", "vfx send");
    s.visuals.connect ("tuba", 0, "look", 1);
    s.engine.prepare (rate, 256);
    ASSERT_EQ (s.engine.setRigNow (RigDescription::fromModel (s.rig)), "");
    std::atomic<bool> reading { true };
    std::thread reader ([&]
                        {
                            while (reading)
                            {
                                pty.read (firmware);
                                std::this_thread::sleep_for (std::chrono::milliseconds (1));
                            }
                        });
    {
        Visuals visuals (s.engine, std::make_unique<BellPort> ([&pty] { return std::vector<BellPort::Device> { { pty.path, "" } }; }));
        std::this_thread::sleep_for (std::chrono::milliseconds (30));
        std::uint64_t count = 1;
        visuals.getLastFrame (&count);
        EXPECT_EQ (count, 0u) << "an empty canvas runs nothing";
        ASSERT_EQ (visuals.setModel (s.visuals), "");

        std::vector<float> in (256), out (256);
        for (std::size_t i = 0; i < in.size(); ++i)
            in[i] = 0.7f * static_cast<float> (std::sin (static_cast<double> (i) * 2.0 * 3.14159265358979 / 256.0));
        const float* ins[] = { in.data() };
        float* outs[] = { out.data() };
        auto next = std::chrono::steady_clock::now();
        for (int i = 0; i < 188; ++i)  // 1 s, as a device would call
        {
            s.engine.process (ins, 1, outs, 1, 256);
            next += std::chrono::microseconds (5333);
            std::this_thread::sleep_until (next);
        }
        visuals.getLastFrame (&count);
        EXPECT_GT (count, 150u);
        EXPECT_LT (count, 330u);
        EXPECT_GT (visuals.getLastFrame().bytes[radius], 200);

        // The audio stops: the Rig's light goes out, the frames go on
        std::this_thread::sleep_for (std::chrono::milliseconds (600));
        const auto before = count;
        EXPECT_EQ (visuals.getLastFrame (&count).bytes[radius], 0);
        EXPECT_GT (count, before + 50);
        EXPECT_EQ (visuals.getBellStatus().state, BellPort::State::connected);

        // Power off: dark, the port free, no more frames; on again: it goes on
        s.engine.setPower (false);
        std::this_thread::sleep_for (std::chrono::milliseconds (300));
        EXPECT_FALSE (visuals.getLastFrame (&count).on);
        EXPECT_EQ (visuals.getLastFrame().bytes, blackBell());
        EXPECT_EQ (visuals.getBellStatus().state, BellPort::State::off);
        std::this_thread::sleep_for (std::chrono::milliseconds (100));
        auto later = count;
        visuals.getLastFrame (&later);
        EXPECT_EQ (later, count);
        s.engine.setPower (true);
        std::this_thread::sleep_for (std::chrono::milliseconds (300));
        EXPECT_TRUE (visuals.getLastFrame (&later).on);
        EXPECT_GT (later, count);
        EXPECT_EQ (visuals.getBellStatus().state, BellPort::State::connected);
    }
    std::this_thread::sleep_for (std::chrono::milliseconds (20));
    reading = false;
    reader.join();
    EXPECT_EQ (firmware.bad, 0);
    ASSERT_GT (firmware.frames.size(), 200u);
    EXPECT_EQ (firmware.frames.back(), blackBell());
}

//==============================================================================
TEST (Visuals, PerformancesAndExportsCarryThem)
{
    Show s;
    s.addBell();
    Performance p;
    p.name = "Lit";
    RigModel::fromJsonString (s.rig.toJsonString(), p.rig);
    VisualModel::fromJsonString (s.visuals.toJsonString(), p.visuals);
    Performance again;
    ASSERT_TRUE (Performance::fromJsonString (p.toJsonString(), again).wasOk());
    EXPECT_EQ (again.visuals.toJsonString(), p.visuals.toJsonString());
    EXPECT_EQ (again.toJsonString(), p.toJsonString());

    // A v2 file has none, and loading it into a lit one leaves it unlit
    auto v2 = Performance::toJsonString (s.rig, s.bindings, "Old", {});
    EXPECT_FALSE (v2.contains ("visuals"));
    v2 = v2.replaceFirstOccurrenceOf ("\"schemaVersion\": 3", "\"schemaVersion\": 2");
    ASSERT_TRUE (v2.contains ("\"schemaVersion\": 2"));
    ASSERT_TRUE (Performance::fromJsonString (v2, again).wasOk());
    EXPECT_TRUE (again.visuals.isEmpty());

    const auto folder = yup::File::getSpecialLocation (yup::File::tempDirectory).getNonexistentChildFile ("tubarig-visuals", {}, false);
    playerexport::Report report;
    ASSERT_TRUE (playerexport::write (p, {}, folder, yup::Time::getCurrentTime(), report).wasOk());
    Performance exported;
    ASSERT_TRUE (Performance::loadFromFile (playerexport::candidates (folder).front(), exported).wasOk());
    EXPECT_EQ (exported.visuals.toJsonString(), p.visuals.toJsonString());
    folder.deleteRecursively();
}
