// SPDX-License-Identifier: GPL-2.0-or-later
// 14a (PLAN_VFX §4): the signals the visuals follow. VFX Send, the modulation lanes of the Stutter
// and both Loopers, Mod Crossfade's Curve and mute, LooperState's `finished`.
#include "engine/bindings/BindingProgram.h"
#include "engine/blocks/IO/VfxSendBlock.h"
#include "engine/blocks/Modulators/ModCrossfadeBlock.h"
#include "engine/graph/BlockRegistry.h"
#include "engine/graph/Engine.h"
#include "engine/graph/RigCompiler.h"
#include "engine/graph/RigEdits.h"
#include "engine/tempo/TempoClock.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <vector>

using namespace tubarig;

namespace
{
constexpr double pi = 3.141592653589793;
constexpr double sr = 48000.0;
/** A beat is exactly 16384 samples and a 4/4 bar 65536 at 48 kHz (LooperTests). */
constexpr double exactBpm = 175.78125;
constexpr std::int64_t exactBar = 65536;
using Params = std::vector<std::pair<const char*, float>>;

/** A never-repeating signal that stays within 0.1..0.9, so it is valid as audio and as modulation. */
float shape (std::int64_t s)
{
    const double t = static_cast<double> (s) / sr;
    return static_cast<float> (0.5 + 0.25 * std::sin (2.0 * pi * 7.3 * t) + 0.15 * std::sin (2.0 * pi * 41.9 * t + 1.0));
}

/** A Stutter or a Looper with the same signal on its audio and `mod` inlets, collecting all four outlets. */
struct LaneRun
{
    LaneRun (const char* type, const char* variant, Params params, int blockSize = 64, bool wired = true)
        : block (blockSize)
    {
        node = BlockRegistry::getInstance().create (type, variant);
        for (const auto& [id, v] : params)
            set (id, v);
        node->prepareNode (sr, block);
        if (wired)
            node->prepareInput (1);
        clock.prepare (sr);
        clock.setBpm (exactBpm);
        in.allocate (2, block);
        mod.allocate (1, block);
        for (int p = 0; p < 4; ++p)
            outs[p].allocate (p < 2 ? 2 : 1, block);
    }

    void set (const char* id, float v) { node->setParam (node->findParam (id), v); }
    LooperStatus status() { return dynamic_cast<LooperSource&> (*node).getLooperStatus(); }

    void runTo (std::int64_t to)
    {
        while (pos < to)
        {
            const int n = static_cast<int> (std::min<std::int64_t> (block, to - pos));
            for (int i = 0; i < n; ++i)
            {
                in.channel (0)[i] = in.channel (1)[i] = audioIn (pos + i);
                mod.channel (0)[i] = modIn (pos + i);
            }
            AudioPorts audio;
            audio.inputs[0] = &in;
            audio.inputs[1] = &mod;
            audio.connected[0] = audio.connected[1] = true;
            audio.numInputs = 2;
            for (int p = 0; p < 4; ++p)
                audio.outputs[p] = &outs[p];
            audio.numOutputs = 4;
            ControlPorts control;
            ctx = clock.advance (n);
            control.tempo = &ctx;
            node->processNode (audio, control, n);
            for (int p = 0; p < 4; ++p)
                out[p].insert (out[p].end(), outs[p].channel (0), outs[p].channel (0) + n);
            pos += n;
        }
    }

    void press (std::int64_t at, std::int64_t hold = 2400)
    {
        runTo (at);
        set ("button", 1.0f);
        runTo (at + hold);
        set ("button", 0.0f);
    }

    std::function<float (std::int64_t)> audioIn = shape, modIn = shape;
    int block;
    EffectNodePtr node;
    TempoClock clock;
    TempoContext ctx;
    ChannelBuffer in, mod, outs[4];
    std::vector<float> out[4];  // dry, wet, mod dry, mod wet (left channels)
    std::int64_t pos = 0;
};

/** The lane came out exactly where and how the audio did, over [from, to). `limited`: the audio
    may pass 1 (overlapping passes, layers), the lane not. */
void expectAligned (const LaneRun& r, std::int64_t from, std::int64_t to, const char* what, float tolerance = 2.0e-6f)
{
    float peak = 0.0f;
    for (auto i = static_cast<std::size_t> (from); i < static_cast<std::size_t> (to); ++i)
    {
        ASSERT_NEAR (r.out[2][i], std::clamp (r.out[0][i], 0.0f, 1.0f), tolerance) << what << ", mod dry, sample " << i;
        ASSERT_NEAR (r.out[3][i], std::clamp (r.out[1][i], 0.0f, 1.0f), tolerance) << what << ", mod wet, sample " << i;
        peak = std::max (peak, r.out[3][i]);
    }
    EXPECT_GT (peak, 0.25f) << what << ": the wet lane is silent";
}

/** The Stutter's audio path without what the lane leaves out: no band-pass, dip or level. Its
    autopan at 0 % passes both sides at unity (within the smoothstep's rounding). */
const Params plainStutter { { "bandpass", 0.0f }, { "accel_dip", 0.0f }, { "wet_db", 0.0f }, { "active", 1.0f } };

Params with (Params p, const Params& more)
{
    for (const auto& m : more)
    {
        const auto it = std::find_if (p.begin(), p.end(), [&] (const auto& e) { return std::string (e.first) == m.first; });
        if (it != p.end())
            it->second = m.second;
        else
            p.push_back (m);
    }
    return p;
}
} // namespace

//==============================================================================
TEST (ModLane, PortsOfTheThreeBlocks)
{
    for (const auto& [type, variant] : { std::pair { "Stutter", "" }, { "Looper", "Dual-head" }, { "Looper", "Overdub" } })
    {
        SCOPED_TRACE (std::string (type) + " " + variant);
        const auto info = BlockRegistry::getInstance().create (type, variant)->info();
        const bool looper = std::string (type) == "Looper";
        ASSERT_EQ (info.inputs.size(), looper ? 4u : 2u);
        if (looper)
        {
            EXPECT_STREQ (info.inputs[2].name, "fx");
            EXPECT_EQ (info.inputs[2].kind, PortKind::audio);
            EXPECT_STREQ (info.inputs[3].name, "mod fx");
            EXPECT_EQ (info.inputs[3].kind, PortKind::mod);
        }
        EXPECT_STREQ (info.inputs[1].name, "mod");
        EXPECT_EQ (info.inputs[1].kind, PortKind::mod);
        ASSERT_EQ (info.outputs.size(), 4u);
        EXPECT_STREQ (info.outputs[2].name, "mod dry");
        EXPECT_STREQ (info.outputs[3].name, "mod wet");
        EXPECT_EQ (info.outputs[2].kind, PortKind::mod);
        EXPECT_EQ (info.outputs[3].kind, PortKind::mod);
        EXPECT_TRUE (info.modLane);
    }
}

TEST (ModLane, StutterFollowsTheAudioInEveryMove)
{
    const struct { const char* name; Params params; } cases[] = {
        { "plain", {} },
        { "reverse", { { "reverse", 1.0f } } },
        { "accel up", { { "accel", 60.0f } } },
        { "accel down, reversed", { { "accel", -70.0f }, { "reverse", 1.0f } } },
        { "staircase", { { "accel", 40.0f }, { "staircase", 100.0f } } },
        { "scatter", { { "scatter", 1.0f } } },
        { "offset, dry through", { { "offset", 60.0f }, { "dry_mode", 1.0f } } },
    };
    for (const auto& c : cases)
        for (const int block : { 64, 333 })
        {
            LaneRun r ("Stutter", "", with (plainStutter, c.params), block);
            r.runTo (3 * exactBar);
            expectAligned (r, 0, 3 * exactBar, c.name);
        }
}

// The band-pass, autopan, level and accel dip shape the sound only
TEST (ModLane, StutterLeavesTheSoundsShapingOut)
{
    LaneRun plain ("Stutter", "", with (plainStutter, { { "accel", 60.0f } }));
    LaneRun shaped ("Stutter", "", { { "active", 1.0f }, { "accel", 60.0f }, { "autopan", 100.0f }, { "wet_db", -12.0f }, { "accel_dip", 100.0f } });
    plain.runTo (2 * exactBar);
    shaped.runTo (2 * exactBar);
    EXPECT_EQ (plain.out[3], shaped.out[3]);
    EXPECT_NE (plain.out[1], shaped.out[1]);
}

TEST (ModLane, DualHeadLoopsTailsStopsAndClears)
{
    LaneRun r ("Looper", "Dual-head", { { "looper_length", 2.0f } }, 333);
    // Two bars and a tail of 0.6 bar: the tail of each pass overlaps the start of the next
    r.audioIn = r.modIn = [] (std::int64_t s) { return s < 1000 + 2 * exactBar + 40000 ? 0.8f * shape (s) : 0.0f; };
    r.press (1000);
    r.runTo (1000 + 7 * exactBar);
    ASSERT_EQ (r.status().state, LooperState::playing);
    expectAligned (r, 0, r.pos, "recording and playing");
    r.press (r.pos);  // one tap: stop when the pass is over
    r.runTo (r.pos + 4 * exactBar);
    ASSERT_EQ (r.status().state, LooperState::stopped);
    expectAligned (r, 0, r.pos, "stopping");

    // A hard cap (still playing at twice the length) and a clear: both fades are on the lane too
    r.audioIn = r.modIn = [] (std::int64_t s) { return 0.5f * shape (s); };
    const auto again = r.pos;
    r.press (again);
    r.runTo (again + 5 * exactBar);
    r.press (r.pos);
    r.press (r.pos + 2400);
    r.runTo (r.pos + 48000);
    ASSERT_EQ (r.status().state, LooperState::stopped);
    expectAligned (r, again, r.pos, "hard cap and clear");
}

TEST (ModLane, OverdubLayersUndoAndRedo)
{
    LaneRun r ("Looper", "Overdub", { { "looper_length", 1.0f }, { "quantize", 0.0f } }, 100);
    r.audioIn = r.modIn = [] (std::int64_t s) { return 0.3f * shape (s); };
    r.press (0);
    r.runTo (2 * exactBar + 5000);
    ASSERT_EQ (r.status().state, LooperState::playing);
    const auto original = std::vector<float> (r.out[3].begin() + exactBar + 5000, r.out[3].begin() + 2 * exactBar + 5000);

    r.press (r.pos);  // overdub for a bar
    r.runTo (3 * exactBar + 5000);
    r.press (r.pos);
    r.runTo (5 * exactBar + 5000);
    ASSERT_TRUE (r.status().canUndo);
    expectAligned (r, 0, r.pos, "overdub");
    const auto layered = std::vector<float> (r.out[3].end() - exactBar, r.out[3].end());
    EXPECT_NE (layered, original);

    r.press (r.pos, 60000);  // hold: undo
    r.runTo (8 * exactBar + 5000);
    ASSERT_TRUE (r.status().canRedo);
    r.press (r.pos, 60000);  // and redo
    r.runTo (11 * exactBar + 5000);
    expectAligned (r, 0, r.pos, "undo and redo");
    const auto barAt = [&] (std::int64_t bar) { return std::vector<float> (r.out[3].begin() + bar * exactBar + 5000, r.out[3].begin() + (bar + 1) * exactBar + 5000); };
    const auto undone = barAt (7), redone = barAt (10);
    for (std::size_t i = 0; i < original.size(); ++i)
    {
        ASSERT_NEAR (undone[i], original[i], 1.0e-5f) << i;
        ASSERT_NEAR (redone[i], layered[i], 1.0e-5f) << i;
    }
}

// Layers pile up in the sound; the lane stops at 1, and undo still brings the first one back
TEST (ModLane, OverdubStaysInRange)
{
    LaneRun r ("Looper", "Overdub", { { "looper_length", 1.0f }, { "quantize", 0.0f } }, 128);
    r.audioIn = r.modIn = [] (std::int64_t) { return 0.7f; };
    r.press (0);
    r.runTo (2 * exactBar);
    r.press (r.pos);
    r.runTo (5 * exactBar);
    EXPECT_GT (*std::max_element (r.out[1].begin(), r.out[1].end()), 1.3f);
    EXPECT_FLOAT_EQ (*std::max_element (r.out[3].begin(), r.out[3].end()), 1.0f);
}

// `mod` unwired: no memory, silent outlets, and the audio is bit-identical to a wired block's
TEST (ModLane, UnwiredCostsNothingAndTheSoundIsTheSame)
{
    for (const auto& [type, variant] : { std::pair { "Stutter", "" }, { "Looper", "Dual-head" }, { "Looper", "Overdub" } })
    {
        SCOPED_TRACE (std::string (type) + " " + variant);
        const bool stutter = std::string (type) == "Stutter";
        const Params params = stutter ? Params { { "active", 1.0f }, { "accel", 30.0f } } : Params {};
        LaneRun wired (type, variant, params), unwired (type, variant, params, 64, false);
        if (! stutter)
            for (auto* r : { &wired, &unwired })
            {
                r->set ("looper_length", 2.0f);
                r->press (500);
            }
        wired.runTo (5 * exactBar);
        unwired.runTo (5 * exactBar);
        EXPECT_EQ (wired.out[0], unwired.out[0]);
        EXPECT_EQ (wired.out[1], unwired.out[1]);
        for (const int p : { 2, 3 })
            EXPECT_TRUE (std::all_of (unwired.out[p].begin(), unwired.out[p].end(), [] (float v) { return v == 0.0f; }));
        EXPECT_GT (*std::max_element (wired.out[3].begin(), wired.out[3].end()), 0.3f);
    }
}

// Recording with the inlet at 0 replaces the old loop's modulation
TEST (ModLane, ALoopRecordedWithoutModulationPlaysNone)
{
    LaneRun r ("Looper", "Dual-head", { { "looper_length", 2.0f } });
    r.press (0);
    r.runTo (5 * exactBar);
    r.press (r.pos);
    r.press (r.pos + 2400);  // two taps: clear
    r.runTo (r.pos + 48000);
    ASSERT_EQ (r.status().state, LooperState::stopped);
    r.modIn = [] (std::int64_t) { return 0.0f; };
    const auto again = static_cast<std::ptrdiff_t> (r.pos);
    r.press (r.pos);
    r.runTo (r.pos + 5 * exactBar);
    EXPECT_GT (*std::max_element (r.out[1].begin() + again, r.out[1].end()), 0.3f);
    EXPECT_EQ (*std::max_element (r.out[3].begin() + again, r.out[3].end()), 0.0f);
}

// Bypassed, the live modulation passes (as the dry does) and the recorded one is silent
TEST (ModLane, BypassPassesTheLiveModulation)
{
    for (const auto& [type, variant] : { std::pair { "Stutter", "" }, { "Looper", "Dual-head" }, { "Looper", "Overdub" } })
    {
        SCOPED_TRACE (std::string (type) + " " + variant);
        const bool stutter = std::string (type) == "Stutter";
        LaneRun r (type, variant, stutter ? Params { { "active", 1.0f }, { "bandpass", 0.0f } } : Params { { "looper_length", 2.0f } }, 64);
        if (! stutter)
            r.press (0);
        r.runTo (5 * exactBar);
        r.set ("bypass", 1.0f);
        r.runTo (12 * exactBar);
        for (auto i = static_cast<std::size_t> (11 * exactBar); i < r.out[2].size(); ++i)
        {
            ASSERT_NEAR (r.out[2][i], shape (static_cast<std::int64_t> (i)), 1.0e-6f) << i;
            ASSERT_EQ (r.out[3][i], 0.0f) << i;
        }
        // No step anywhere in the live signal: at most what the signal and a 20 ms fade can move
        for (auto i = static_cast<std::size_t> (5 * exactBar); i < r.out[2].size(); ++i)
            ASSERT_LT (std::abs (r.out[2][i] - r.out[2][i - 1]), 0.01f) << i;
    }
}

//==============================================================================
namespace
{
std::vector<float> runSend (VfxSendBlock& send, const std::vector<float>& audioIn, const std::vector<float>& modIn, int block)
{
    ChannelBuffer in, mod;
    in.allocate (1, block);
    mod.allocate (1, block);
    std::vector<float> out;
    for (std::size_t pos = 0; pos < audioIn.size(); pos += static_cast<std::size_t> (block))
    {
        const int n = static_cast<int> (std::min (static_cast<std::size_t> (block), audioIn.size() - pos));
        std::copy_n (audioIn.data() + pos, n, in.channel (0));
        std::copy_n (modIn.data() + pos, n, mod.channel (0));
        AudioPorts audio;
        audio.inputs[0] = &in;
        audio.inputs[1] = &mod;
        audio.numInputs = 2;
        ControlPorts control;
        send.processNode (audio, control, n);
        out.insert (out.end(), send.getVisualBlock(), send.getVisualBlock() + n);
        EXPECT_EQ (send.getVisualValue(), out.back());
    }
    return out;
}
} // namespace

TEST (VfxSend, SendsModulationAsItIsWithinRange)
{
    auto node = BlockRegistry::getInstance().create ("VFX Send", "");
    ASSERT_NE (node, nullptr);
    node->prepareNode (sr, 64);
    auto& send = dynamic_cast<VfxSendBlock&> (*node);
    const std::vector<float> silence (4800, 0.0f);
    std::vector<float> mod (4800);
    for (std::size_t i = 0; i < mod.size(); ++i)
        mod[i] = 1.4f * static_cast<float> (i) / 4800.0f;  // two cords that add up past 1
    const auto out = runSend (send, silence, mod, 64);
    for (std::size_t i = 0; i < out.size(); ++i)
        ASSERT_EQ (out[i], std::min (1.0f, mod[i])) << i;

    // Off: fades to 0 in 20 ms and stays there
    node->setParam (node->findParam ("active"), 0.0f);
    const auto off = runSend (send, silence, std::vector<float> (4800, 0.8f), 64);
    EXPECT_GT (off[100], 0.5f);
    EXPECT_EQ (off[1100], 0.0f);
}

// A sine's RMS (amplitude - 3 dB) maps from Floor..Top to 0..1, whatever the block size and rate
TEST (VfxSend, MeasuresTheLevelBetweenFloorAndTop)
{
    for (const double rate : { 44100.0, 48000.0, 96000.0 })
        for (const double rmsDb : { -60.0, -44.0, -25.5, -7.0, 0.0 })
        {
            const double amp = std::sqrt (2.0) * std::pow (10.0, rmsDb / 20.0);
            std::vector<float> sine (static_cast<std::size_t> (2.0 * rate));
            for (std::size_t i = 0; i < sine.size(); ++i)
                sine[i] = static_cast<float> (amp * std::sin (2.0 * pi * 1000.0 / 11.0 * static_cast<double> (i) / rate));  // 5 periods in 55 ms
            const std::vector<float> none (sine.size(), 0.0f);
            std::vector<float> first;
            for (const int block : { 64, 333, 1 })
            {
                auto node = BlockRegistry::getInstance().create ("VFX Send", "");
                node->prepareNode (rate, block);
                const auto out = runSend (dynamic_cast<VfxSendBlock&> (*node), sine, none, block);
                EXPECT_NEAR (static_cast<double> (out.back()), std::clamp ((rmsDb + 44.0) / 37.0, 0.0, 1.0), 0.005) << rate << " Hz, " << rmsDb << " dB";
                if (first.empty())
                    first = out;
                EXPECT_EQ (out, first) << "block " << block;
            }
        }
}

TEST (VfxSend, AttackAndRelease)
{
    std::vector<float> burst (144000, 0.0f);
    std::fill (burst.begin() + 4800, burst.begin() + 52800, 0.9f);  // full scale for 1 s
    auto node = BlockRegistry::getInstance().create ("VFX Send", "");
    node->prepareNode (sr, 64);
    const auto out = runSend (dynamic_cast<VfxSendBlock&> (*node), burst, std::vector<float> (burst.size(), 0.0f), 64);
    EXPECT_EQ (out[4799], 0.0f);
    EXPECT_GT (out[4800 + 4800], 0.95f);  // up within 100 ms (the 55 ms window, then 10 ms)
    EXPECT_GT (out[52800 + 4800], 0.5f);  // down slowly
    EXPECT_LT (out.back(), 0.01f);        // (a 200 ms one-pole, 1.9 s later)
}

// In a rig: no outlet, no effect on the sound, and the compiler allocates a wired lane
TEST (VfxSend, FollowsALaneThroughARig)
{
    RigDescription plain;
    plain.nodes = { { "in", "Input", "", {}, {} }, { "stutter", "Stutter", "", { { "active", 1.0f } }, {} }, { "out", "Output", "", {}, {} } };
    plain.cords = { { "in", "stutter", 0, 0 }, { "stutter", "out", 0, 0 }, { "stutter", "out", 1, 0 } };
    auto wired = plain;
    wired.nodes.push_back ({ "lfo", "LFO", "Classic", {}, {} });
    wired.nodes.push_back ({ "bass", "VFX Send", "", {}, {} });
    wired.cords.push_back ({ "lfo", "stutter", 0, 1 });
    wired.cords.push_back ({ "stutter", "bass", 2, 1 });
    wired.cords.push_back ({ "stutter", "bass", 3, 1 });

    std::vector<float> heard[2];
    float top = 0.0f;
    for (const bool lane : { false, true })
    {
        RigCompiler compiler;
        RigCompiler::State state;
        auto result = compiler.compile (lane ? wired : plain, state, sr, 64);
        ASSERT_NE (result.plan, nullptr) << result.error;
        TempoClock clock;
        clock.prepare (sr);
        std::vector<float> input (64), left (64), right (64);
        for (std::int64_t pos = 0; pos < 192000; pos += 64)
        {
            for (int i = 0; i < 64; ++i)
                input[static_cast<std::size_t> (i)] = 0.3f * static_cast<float> (std::sin (0.02 * static_cast<double> (pos + i)));
            std::fill (left.begin(), left.end(), 0.0f);
            std::fill (right.begin(), right.end(), 0.0f);
            const float* ins[] = { input.data() };
            float* outs[] = { left.data(), right.data() };
            DeviceIO device { ins, 1, outs, 2 };
            const auto tempo = clock.advance (64);
            result.plan->process (device, 64, noAnalysis, tempo);
            heard[lane ? 1 : 0].insert (heard[lane ? 1 : 0].end(), left.begin(), left.end());
            if (lane && pos > 96000)
                top = std::max (top, dynamic_cast<const VisualSource&> (*state.nodes.at ("bass")).getVisualValue());
        }
    }
    EXPECT_EQ (heard[0], heard[1]);
    EXPECT_GT (top, 0.5f);
}

//==============================================================================
namespace
{
std::vector<float> runBlend (float position, float curve, const std::vector<float>& a, const std::vector<float>& b, const std::vector<float>* mute)
{
    auto node = BlockRegistry::getInstance().create ("Mod Crossfade", "");
    node->setParam (node->findParam ("position"), position);
    node->setParam (node->findParam ("curve"), curve);
    const int n = static_cast<int> (a.size());
    node->prepareNode (sr, n);
    ChannelBuffer ins[4], out;
    AudioPorts audio;
    const std::vector<float>* sources[] = { &a, &b, nullptr, mute };
    for (int p = 0; p < 4; ++p)
    {
        ins[p].allocate (1, n);
        if (sources[p] != nullptr)
            std::copy_n (sources[p]->data(), n, ins[p].channel (0));
        audio.connected[p] = sources[p] != nullptr;
        audio.inputs[p] = &ins[p];
    }
    audio.numInputs = 4;
    out.allocate (1, n);
    audio.outputs[0] = &out;
    audio.numOutputs = 1;
    ControlPorts control;
    node->processNode (audio, control, n);
    return { out.channel (0), out.channel (0) + n };
}
} // namespace

TEST (ModCrossfadeCurve, SharesFollowTheCurveAndOneIsTheStraightBlend)
{
    const std::vector<float> ones (64, 1.0f), zeros (64, 0.0f), a (64, 0.8f), b (64, 0.3f);
    for (const float curve : { 1.0f, 2.0f, 6.0f, 8.0f })
        for (const float position : { 0.0f, 10.0f, 50.0f, 100.0f })
        {
            const double share = std::pow (1.0 - static_cast<double> (position) * 0.01, static_cast<double> (curve));
            EXPECT_NEAR (static_cast<double> (runBlend (position, curve, ones, zeros, nullptr).back()), share, 1.0e-6) << position << " %, curve " << curve;
            EXPECT_NEAR (static_cast<double> (runBlend (position, curve, a, b, nullptr).back()), 0.8 * share + 0.3 * (1.0 - share), 1.0e-6);
        }
    const double p = static_cast<double> (37.0f) * 0.01, av = static_cast<double> (0.8f), bv = static_cast<double> (0.3f);
    EXPECT_EQ (runBlend (37.0f, 1.0f, a, b, nullptr).back(), static_cast<float> (av + (bv - av) * p));  // to the bit
}

TEST (ModCrossfadeCurve, MuteTurnsTheResultDown)
{
    const std::vector<float> a (64, 0.8f), b (64, 0.3f), shut (64, 1.0f), half (64, 0.5f), open (64, 0.0f);
    EXPECT_EQ (runBlend (0.0f, 1.0f, a, b, &shut).back(), 0.0f);
    EXPECT_FLOAT_EQ (runBlend (0.0f, 1.0f, a, b, &half).back(), 0.4f);
    EXPECT_EQ (runBlend (0.0f, 1.0f, a, b, &open), runBlend (0.0f, 1.0f, a, b, nullptr));
}

//==============================================================================
// `finished` fires once when a stop has played out; a clear, even during a stop, doesn't fire it
TEST (LooperStateFinished, FiresWhenAStopHasPlayedOut)
{
    LaneRun r ("Looper", "Dual-head", { { "looper_length", 2.0f } });
    const auto state = BindingRegistry::create ("LooperState");
    ASSERT_NE (state, nullptr);
    ASSERT_EQ (state->info().outputs.size(), 7u);
    EXPECT_STREQ (state->info().outputs[4].name, "finished");
    EXPECT_EQ (state->info().outputs[4].type, PortType::trigger);
    BlockConfig config;
    config.looper = dynamic_cast<const LooperSource*> (r.node.get());
    ControllerState pad;
    const TickContext ctx { pad, 0.001f, nullptr, nullptr, noTempo, noAnalysis, nullptr, 0.0, 64, nullptr };
    Signal out[7];
    int fired = 0;
    std::int64_t firedAt = -1;
    const auto watchTo = [&] (std::int64_t to)
    {
        while (r.pos < to)
        {
            r.runTo (std::min<std::int64_t> (to, r.pos + 64));
            state->tick (config, nullptr, out, ctx);
            if (out[4].on())
            {
                ++fired;
                firedAt = r.pos;
                EXPECT_EQ (r.status().state, LooperState::stopped);
            }
        }
    };
    const auto tap = [&]
    {
        r.set ("button", 1.0f);
        watchTo (r.pos + 2400);
        r.set ("button", 0.0f);
        watchTo (r.pos + 2400);
    };

    r.audioIn = [] (std::int64_t s) { return s < 2 * exactBar ? shape (s) : 0.0f; };
    watchTo (64);
    tap();
    watchTo (5 * exactBar);
    EXPECT_EQ (fired, 0);
    EXPECT_FALSE (out[5].on());
    tap();  // stop
    watchTo (r.pos + 24000);
    ASSERT_EQ (r.status().state, LooperState::stopping);
    EXPECT_EQ (fired, 0);
    watchTo (r.pos + 3 * exactBar);
    EXPECT_EQ (fired, 1);
    EXPECT_GT (firedAt, 5 * exactBar + 24000);
    EXPECT_TRUE (out[5].on());  // ended
    EXPECT_TRUE (out[6].on());  // played_out

    for (const bool stopFirst : { false, true })
    {
        r.audioIn = shape;
        tap();
        watchTo (r.pos + 5 * exactBar);
        ASSERT_EQ (r.status().state, LooperState::playing);
        EXPECT_FALSE (out[5].on());
        EXPECT_FALSE (out[6].on());
        if (stopFirst)
        {
            tap();
            watchTo (r.pos + 24000);
            ASSERT_EQ (r.status().state, LooperState::stopping);
        }
        tap();
        tap();  // two taps: clear
        watchTo (r.pos + 48000);
        ASSERT_EQ (r.status().state, LooperState::stopped);
        EXPECT_EQ (fired, 1) << (stopFirst ? "cleared while stopping" : "cleared while playing");
        EXPECT_TRUE (out[5].on());
        EXPECT_FALSE (out[6].on());
    }
}
