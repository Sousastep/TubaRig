// SPDX-License-Identifier: GPL-2.0-or-later
// The Plugin block with a stand-in host (the real one, app/plugins, needs the app and real plugins),
// its settings in the rig, the export for the player, and the picker's search.
#include "engine/core/PluginHost.h"
#include "engine/core/PluginList.h"
#include "engine/dsp/SampleFile.h"
#include "engine/graph/Engine.h"
#include "engine/graph/RigEdits.h"
#include "engine/presets/PlayerExport.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>
#include <limits>
#include <string>
#include <thread>
#include <vector>

using namespace tubarig;

namespace
{
constexpr int block = 64;
const char* const doubler = "plugin:vst3|abc|Maker|Doubler|/Library/Audio/Plug-Ins/VST3/Doubler.vst3";

/** Multiplies by `gain`, `delay` samples late. */
class FakePlugin final : public PluginInstance
{
public:
    void process (float* const* stereo, int n, const TempoContext&) noexcept override
    {
        for (int i = 0; i < n; ++i)
        {
            for (int ch = 0; ch < 2; ++ch)
            {
                line[ch][at] = stereo[ch][i] * gain;
                stereo[ch][i] = line[ch][(at + 256 - delay) % 256];
            }
            at = (at + 1) % 256;
        }
    }

    float gain = 2.0f;
    int delay = 0;

private:
    float line[2][256] = {};
    int at = 0;
};

/** Does the jobs when the test says so, as the app's main thread would. */
class FakeHost final : public PluginHost
{
public:
    FakeHost() { setCurrent (this); }
    ~FakeHost() override { setCurrent (nullptr); }

    void load (const PluginSlotPtr& s) override
    {
        const std::lock_guard<std::mutex> guard (lock);
        slots.push_back (s);
        ++loads;
    }
    void restart (const PluginSlotPtr&) override { ++restarts; }
    void dispose (std::unique_ptr<PluginInstance>) override { ++disposed; }

    PluginSlotPtr last()
    {
        const std::lock_guard<std::mutex> guard (lock);
        return slots.empty() ? nullptr : slots.back().lock();
    }

    void ready (float gain = 2.0f, int delay = 0)
    {
        const auto slot = last();
        ASSERT_NE (slot, nullptr);
        auto plugin = std::make_unique<FakePlugin>();
        plugin->gain = gain;
        plugin->delay = delay;
        slot->setLatency (delay);
        slot->publish (std::move (plugin));
    }

    std::atomic<int> loads { 0 }, restarts { 0 }, disposed { 0 };

private:
    std::mutex lock;
    std::vector<std::weak_ptr<PluginSlot>> slots;
};

/** Input -> Plugin -> Output as a file. */
std::string rigJson (const std::string& plugin, const std::string& state = {})
{
    return R"({"schemaVersion":13,"rig":{"type":"Rig","properties":{"name":"t"},"children":[
        {"type":"Node","properties":{"id":"in","type":"Input"},"children":[]},
        {"type":"Node","properties":{"id":"p","type":"Plugin","plugin_state":")" + state + R"("},
         "children":[{"type":"File","properties":{"id":"plugin","path":")" + plugin + R"("}}]},
        {"type":"Node","properties":{"id":"out","type":"Output"},"children":[]},
        {"type":"Cord","properties":{"from":"in","fromPort":0,"to":"p","toPort":0}},
        {"type":"Cord","properties":{"from":"p","fromPort":0,"to":"out","toPort":0}}]}})";
}

/** The same, and Input -> Output beside it if `parallel`. */
RigDescription rig (const std::string& plugin, bool parallel = false, const std::string& state = {})
{
    RigDescription d;
    RigDescription::Node in, p, out;
    in.id = "in";
    in.type = "Input";
    in.params = { { "hpf_hz", 0.0f } };
    p.id = "p";
    p.type = "Plugin";
    if (! plugin.empty())
        p.files = { { "plugin", plugin } };
    p.pluginState = state;
    out.id = "out";
    out.type = "Output";
    d.nodes = { in, p, out };
    d.cords = { { "in", "p" }, { "p", "out" } };
    if (parallel)
        d.cords.push_back ({ "in", "out" });
    return d;
}

/** Runs `blocks` blocks of a sine; returns the left output. */
std::vector<float> play (Engine& e, int blocks, std::size_t& t)
{
    std::vector<float> all;
    float in[block], left[block], right[block];
    for (int b = 0; b < blocks; ++b)
    {
        for (float& x : in)
            x = 0.1f * static_cast<float> (std::sin (0.02 * static_cast<double> (t++)));
        const float* ins[] = { in };
        float* outs[] = { left, right };
        e.process (ins, 1, outs, 2, block);
        all.insert (all.end(), left, left + block);
    }
    return all;
}

float peak (const std::vector<float>& x, std::size_t last)
{
    float p = 0.0f;
    for (std::size_t i = x.size() - last; i < x.size(); ++i)
        p = std::max (p, std::abs (x[i]));
    return p;
}

bool waitFor (const std::function<bool()>& done)
{
    for (int i = 0; i < 400 && ! done(); ++i)
        std::this_thread::sleep_for (std::chrono::milliseconds (5));
    return done();
}
} // namespace

TEST (Plugin, RefRoundTrip)
{
    const auto ref = PluginRef::parse (doubler);
    ASSERT_TRUE (ref.has_value());
    EXPECT_EQ (ref->format, "vst3");
    EXPECT_EQ (ref->identifier, "abc");
    EXPECT_EQ (ref->vendor, "Maker");
    EXPECT_EQ (ref->name, "Doubler");
    EXPECT_EQ (ref->path, "/Library/Audio/Plug-Ins/VST3/Doubler.vst3");
    EXPECT_EQ (ref->toString(), doubler);
    // A name with the separator in it can't shift the fields after it
    PluginRef odd { "au", "aufx/a/b", "A|B", "C|D", "" };
    const auto back = PluginRef::parse (odd.toString());
    ASSERT_TRUE (back.has_value());
    EXPECT_EQ (back->identifier, "aufx/a/b");
    EXPECT_EQ (back->path, "");
    EXPECT_FALSE (PluginRef::parse ("/some/file.wav").has_value());
    EXPECT_FALSE (PluginRef::parse ("").has_value());
    EXPECT_EQ (samples::displayName (doubler), "Doubler");
}

TEST (Plugin, PassesThroughWithoutAHost)
{
    std::size_t t = 0, u = 0;
    Engine with, without;
    ASSERT_EQ (with.setRigNow (rig (doubler)), "");
    ASSERT_EQ (without.setRigNow (rig ("")), "");
    with.prepare (48000.0, block);
    without.prepare (48000.0, block);
    const auto a = play (with, 100, t), b = play (without, 100, u);
    EXPECT_EQ (a, b);
    EXPECT_NEAR (peak (a, 1000), 0.1f, 0.002f);
}

TEST (Plugin, FadesInWhenLoaded)
{
    FakeHost host;
    Engine e;
    ASSERT_EQ (e.setRigNow (rig (doubler)), "");
    e.prepare (48000.0, block);
    std::size_t t = 0;
    EXPECT_NEAR (peak (play (e, 100, t), 1000), 0.1f, 0.002f);  // still loading: the sound passes
    host.ready();
    const auto y = play (e, 100, t);
    EXPECT_NEAR (peak (y, 1000), 0.2f, 0.004f);
    for (std::size_t i = 1; i < y.size(); ++i)
        ASSERT_LT (std::abs (y[i] - y[i - 1]), 0.006f) << i;  // no step
}

TEST (Plugin, BadSamplesStayOut)
{
    FakeHost host;
    Engine e;
    ASSERT_EQ (e.setRigNow (rig (doubler)), "");
    e.prepare (48000.0, block);
    host.ready (std::numeric_limits<float>::quiet_NaN());
    std::size_t t = 0;
    for (const float x : play (e, 50, t))
        ASSERT_TRUE (std::isfinite (x));
}

TEST (Plugin, TheOtherPathWaitsForItsLatency)
{
    FakeHost host;
    Engine e;
    ASSERT_EQ (e.setRigNow (rig (doubler, true)), "");
    e.prepare (48000.0, block);
    host.ready (-1.0f, 100);  // late and upside down: nulls against the direct path if that waits
    const auto before = e.getNodes();
    e.recompile();
    std::size_t t = 0;
    std::vector<float> y;
    ASSERT_TRUE (waitFor ([&]
    {
        y = play (e, 100, t);
        return peak (y, 1000) < 1.0e-5f;
    }));
    const auto after = e.getNodes();
    for (std::size_t i = 0; i < before.size(); ++i)
        EXPECT_EQ (before[i].node, after[i].node);
    EXPECT_EQ (host.loads, 1);
}

TEST (Plugin, AFreshStartKeepsIt)
{
    FakeHost host;
    Engine e;
    ASSERT_EQ (e.setRigNow (rig (doubler, false, "c2V0")), "");
    e.prepare (48000.0, block);
    const auto slot = host.last();
    ASSERT_NE (slot, nullptr);
    EXPECT_EQ (slot->getState(), "c2V0");
    host.ready();
    e.restartFresh (false);
    EXPECT_EQ (host.loads, 1);
    EXPECT_EQ (host.restarts, 1);
    EXPECT_EQ (host.last(), slot);
    // Another plugin in the block, though, is loaded and the first one goes
    ASSERT_EQ (e.setRigNow (rig ("plugin:au|x||Other|")), "");
    std::size_t t = 0;
    play (e, 50, t);
    EXPECT_EQ (host.loads, 2);
}

TEST (Plugin, TheHostGetsItBackWhenTheBlockGoes)
{
    FakeHost host;
    {
        Engine e;
        ASSERT_EQ (e.setRigNow (rig (doubler)), "");
        e.prepare (48000.0, block);
        host.ready();
        EXPECT_EQ (host.disposed, 0);
    }
    EXPECT_EQ (host.disposed, 1);
}

TEST (Plugin, AFailedOneSaysWhyAndPasses)
{
    FakeHost host;
    Engine e;
    ASSERT_EQ (e.setRigNow (rig (doubler)), "");
    e.prepare (48000.0, block);
    host.last()->fail ("It isn't installed on this Mac");
    std::size_t t = 0;
    EXPECT_NEAR (peak (play (e, 100, t), 1000), 0.1f, 0.002f);
    for (const auto& n : e.getNodes())
        if (n.id == "p")
        {
            EXPECT_TRUE (n.node->isFileMissing (0));
            EXPECT_EQ (n.node->fileWarning (0), "It isn't installed on this Mac");
        }
}

TEST (Plugin, SettingsLiveInTheRig)
{
    RigModel m;
    ASSERT_TRUE (RigModel::fromJsonString (yup::String (rigJson (doubler)), m).wasOk());
    EXPECT_TRUE (edits::setPluginState (m, "p", "QUJD"));
    EXPECT_FALSE (edits::setPluginState (m, "p", "QUJD"));
    RigModel again;
    ASSERT_TRUE (RigModel::fromJsonString (m.toJsonString(), again).wasOk());
    EXPECT_EQ (edits::pluginState (again, "p"), "QUJD");
    EXPECT_EQ (edits::filePath (again, "p", "plugin"), doubler);
    const auto d = RigDescription::fromModel (again);
    const auto node = std::find_if (d.nodes.begin(), d.nodes.end(), [] (const auto& n) { return n.id == "p"; });
    ASSERT_NE (node, d.nodes.end());
    EXPECT_EQ (node->pluginState, "QUJD");
    ASSERT_EQ (node->files.size(), 1u);
    EXPECT_EQ (node->files[0].second, doubler);
}

TEST (Plugin, AnotherPluginStartsWithItsOwnSettings)
{
    RigModel m;
    ASSERT_TRUE (RigModel::fromJsonString (yup::String (rigJson (doubler, "QUJD")), m).wasOk());
    edits::setFile (m, "p", "plugin", doubler);  // the same again
    EXPECT_EQ (edits::pluginState (m, "p"), "QUJD");
    edits::setFile (m, "p", "plugin", "plugin:au|x||Other|");
    EXPECT_EQ (edits::pluginState (m, "p"), "");
    ASSERT_TRUE (m.getUndoManager().undo());  // both in one step
    EXPECT_EQ (edits::filePath (m, "p", "plugin"), doubler);
    EXPECT_EQ (edits::pluginState (m, "p"), "QUJD");
}

TEST (Plugin, ThePlayersExportHasNoFileForIt)
{
    Performance p;
    ASSERT_TRUE (RigModel::fromJsonString (yup::String (rigJson (doubler)), p.rig).wasOk());
    const auto parent = yup::File::createTempFile ("plugin-export");
    parent.createDirectory();
    playerexport::Report report;
    ASSERT_TRUE (playerexport::write (p, {}, parent, yup::Time::getCurrentTime(), report).wasOk());
    EXPECT_TRUE (report.missing.empty());
    Performance back;
    ASSERT_TRUE (Performance::loadFromFile (playerexport::candidates (report.folder).at (0), back).wasOk());
    EXPECT_EQ (edits::filePath (back.rig, "p", "plugin"), doubler);
    parent.deleteRecursively();
}

TEST (PluginList, Search)
{
    const auto entry = [] (const char* format, const char* id, const char* vendor, const char* name, const char* category)
    { return PluginEntry { { format, id, vendor, name, "" }, category }; };
    std::vector<PluginEntry> list { entry ("vst3", "1", "Valhalla DSP", "ValhallaRoom", "Fx|Reverb"), entry ("au", "2", "Valhalla DSP", "ValhallaRoom", "Effect"),
                                    entry ("au", "3", "Apple", "AUDelay", "Effect"), entry ("vst3", "4", "Room Audio", "echo", "Fx|Delay"),
                                    entry ("vst3", "4", "Room Audio", "echo", "Fx|Delay") };
    pluginlist::sort (list);
    ASSERT_EQ (list.size(), 4u);  // the one found twice is listed once
    const auto names = [&] (const char* typed, const char* format)
    {
        std::string all;
        for (const auto i : pluginlist::search (list, typed, format))
            all += list[i].ref.name + "/" + list[i].ref.format + " ";
        return all;
    };
    EXPECT_EQ (names ("", ""), "AUDelay/au echo/vst3 ValhallaRoom/au ValhallaRoom/vst3 ");
    EXPECT_EQ (names ("", "au"), "AUDelay/au ValhallaRoom/au ");
    EXPECT_EQ (names ("room valh", ""), "ValhallaRoom/au ValhallaRoom/vst3 ");  // every word, in any order
    EXPECT_EQ (names ("REVERB", ""), "ValhallaRoom/vst3 ");
    EXPECT_EQ (names ("delay", ""), "AUDelay/au echo/vst3 ");
    EXPECT_EQ (names ("echo", "au"), "");
    EXPECT_EQ (names ("vst3 room", ""), "echo/vst3 ValhallaRoom/vst3 ");
}
