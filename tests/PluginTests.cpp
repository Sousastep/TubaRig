// SPDX-License-Identifier: GPL-2.0-or-later
// The Plugin block with a stand-in host (the real one, app/plugins, needs the app and real plugins),
// its settings in the rig, the export for the player, and the picker's search.
#include "engine/bindings/BindingModel.h"
#include "engine/core/PluginHost.h"
#include "engine/core/PluginList.h"
#include "engine/dsp/SampleFile.h"
#include "engine/graph/BoundParams.h"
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
    void process (float* const* stereo, const float* const* key, int n, const TempoContext&, const PluginControlValues& controls, const PluginNotes& notes) noexcept override
    {
        for (int i = 0; i < notes.count && heard < 4096; ++i)
            midi[heard++] = notes.events[static_cast<std::size_t> (i)];
        given = controls;
        keyed = key != nullptr;
        if (keyed && useKey)
            for (int ch = 0; ch < 2; ++ch)
                std::copy_n (key[ch], n, stereo[ch]);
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

    bool isInstrument() const noexcept override { return instrument; }

    /** The notes since the last call: "+60 -60", with each other message as its status in hex. */
    std::string takeNotes()
    {
        std::string s;
        for (int i = 0; i < heard; ++i)
        {
            const auto& e = midi[i];
            const int type = e.status & 0xf0;
            const bool on = type == 0x90 && e.data2 > 0;
            s += (s.empty() ? "" : " ") + (type == 0x80 || type == 0x90 ? (on ? "+" : "-") + std::to_string (e.data1) : "cc" + std::to_string (e.data1) + "=" + std::to_string (e.data2));
        }
        heard = 0;
        return s;
    }

    bool instrument = false;
    MidiInEvent midi[4096];
    int heard = 0;
    float gain = 2.0f;
    int delay = 0;
    bool keyed = false, useKey = false;  // useKey: plays its sidechain instead
    PluginControlValues given;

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
        {
            const std::lock_guard<std::mutex> guard (lock);
            slots.push_back (s);
            ++loads;
        }
        if (offline)
            ready (-1.0f, 100);
    }
    void restart (const PluginSlotPtr&) override { ++restarts; }
    void controlsChanged (const PluginSlotPtr&) override { ++controlChanges; }
    void dispose (std::unique_ptr<PluginInstance>) override { ++disposed; }
    bool isOffline() const noexcept override { return offline; }

    PluginSlotPtr last()
    {
        const std::lock_guard<std::mutex> guard (lock);
        return slots.empty() ? nullptr : slots.back().lock();
    }

    void ready (float gain = 2.0f, int delay = 0, bool instrument = false)
    {
        const auto slot = last();
        ASSERT_NE (slot, nullptr);
        auto plugin = std::make_unique<FakePlugin>();
        plugin->gain = gain;
        plugin->delay = delay;
        plugin->instrument = instrument;
        slot->setLatency (delay);
        slot->publish (std::move (plugin));
    }

    bool offline = false;  // loads at once, as tubarig-render does
    std::atomic<int> loads { 0 }, restarts { 0 }, controlChanges { 0 }, disposed { 0 };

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

TEST (Plugin, OfflineItPlaysFromTheFirstSample)
{
    FakeHost host;
    host.offline = true;
    Engine e;
    e.prepare (48000.0, block);
    ASSERT_EQ (e.setRigNow (rig (doubler, true)), "");
    ASSERT_EQ (e.restartFresh (false), "");
    std::size_t t = 0;
    EXPECT_LT (peak (play (e, 100, t), 100 * block), 1.0e-5f);  // no dry sound first, and the direct path waits
    EXPECT_TRUE (e.getPluginProblems().empty());
}

TEST (Plugin, HearsItsSidechain)
{
    // Input -> Plugin -> Output, and Input -> Gain (-6 dB) -> the sidechain inlet
    auto wired = rig (doubler);
    RigDescription::Node gain;
    gain.id = "g";
    gain.type = "Gain";
    gain.params = { { "gain_db", -6.0206f } };
    wired.nodes.push_back (gain);
    wired.cords.push_back ({ "in", "g" });
    RigDescription::Cord key { "g", "p" };
    key.toPort = 1;
    wired.cords.push_back (key);

    FakeHost host;
    Engine e;
    e.prepare (48000.0, block);
    ASSERT_EQ (e.setRigNow (rig (doubler)), "");
    host.ready (1.0f);
    auto* plugin = dynamic_cast<FakePlugin*> (host.last()->getInstance());
    ASSERT_NE (plugin, nullptr);
    plugin->useKey = true;
    std::size_t t = 0;
    EXPECT_NEAR (peak (play (e, 100, t), 1000), 0.1f, 0.002f);
    EXPECT_FALSE (plugin->keyed);  // nothing there: the plugin gets silence, not the input
    ASSERT_EQ (e.setRigNow (wired), "");
    EXPECT_NEAR (peak (play (e, 200, t), 1000), 0.05f, 0.002f);
    EXPECT_TRUE (plugin->keyed);
    ASSERT_EQ (e.setRigNow (rig (doubler)), "");
    wired.nodes.pop_back();  // the Gain goes: only silence is left there, and then nothing
    wired.cords.resize (2);
    ASSERT_EQ (e.setRigNow (wired), "");
    play (e, 200, t);
    ASSERT_EQ (e.setRigNow (rig (doubler)), "");
    EXPECT_NEAR (peak (play (e, 100, t), 1000), 0.1f, 0.002f);
    EXPECT_FALSE (plugin->keyed);
    EXPECT_EQ (host.loads, 1);
}

namespace
{
/** One callback with these MIDI messages from device 0. */
void playMidi (Engine& e, const std::vector<MidiInEvent>& events)
{
    std::vector<MidiInRecord> records;
    for (const auto& event : events)
        records.push_back ({ 0, event });
    const MidiInBatch batch { records.data(), static_cast<int> (records.size()), 0 };
    std::vector<float> in (block, 0.0f), left (block), right (block);
    const float* ins[] = { in.data() };
    float* outs[] = { left.data(), right.data() };
    e.process (ins, 1, outs, 2, block, nullptr, nullptr, &batch);
}

RigDescription instrumentRig (float notes)
{
    auto d = rig (doubler);
    d.nodes[1].params = { { "notes", notes } };
    return d;
}

FakePlugin* startInstrument (Engine& e, FakeHost& host, const RigDescription& d)
{
    e.prepare (48000.0, block);
    EXPECT_EQ (e.setRigNow (d), "");
    host.ready (1.0f, 0, true);
    return dynamic_cast<FakePlugin*> (host.last()->getInstance());
}
} // namespace

TEST (PluginNotes, AnInstrumentPlaysTheTuba)
{
    // A2, then silence
    FakeHost host;
    Engine e;
    auto* plugin = startInstrument (e, host, instrumentRig (0.0f));
    ASSERT_NE (plugin, nullptr);
    std::size_t t = 0;
    const auto tone = [&] (float hz, float amp)
    {
        std::vector<float> in (block), left (block), right (block);
        const float* ins[] = { in.data() };
        float* outs[] = { left.data(), right.data() };
        for (int b = 0; b < 400; ++b)
        {
            for (auto& x : in)
                x = amp * static_cast<float> (std::sin (6.283185307 * static_cast<double> (hz) * static_cast<double> (t++) / 48000.0));
            e.process (ins, 1, outs, 2, block);
        }
    };
    tone (110.0f, 0.5f);
    EXPECT_EQ (plugin->takeNotes(), "+45");
    tone (110.0f, 0.0f);
    EXPECT_EQ (plugin->takeNotes(), "-45");
}

TEST (PluginNotes, AnInstrumentPlaysMidi)
{
    FakeHost host;
    Engine e;
    auto* plugin = startInstrument (e, host, instrumentRig (1.0f));
    ASSERT_NE (plugin, nullptr);
    playMidi (e, { { 0x90, 60, 100, 3 }, { 0x93, 64, 90, 3 }, { 0xc0, 5, 0, 2 }, { 0xb0, 64, 127, 3 } });
    EXPECT_EQ (plugin->takeNotes(), "+60 +64 cc64=127");  // a chord, the pedal, no program change
    playMidi (e, { { 0x90, 60, 0, 3 } });
    EXPECT_EQ (plugin->takeNotes(), "-60");

    // One channel only: what the others held is let go
    ASSERT_EQ (e.setRigNow (instrumentRig (2.0f)), "");
    playMidi (e, { { 0x91, 50, 100, 3 }, { 0x90, 51, 100, 3 } });
    EXPECT_EQ (plugin->takeNotes(), "cc64=0 cc0=64 -64 +51");
    // Its keyboard is unplugged
    playMidi (e, { { 0, 0, 0, 0 } });
    EXPECT_EQ (plugin->takeNotes(), "-51");

    // Bypassed, it lets go and plays nothing new
    playMidi (e, { { 0x90, 52, 100, 3 } });
    auto d = instrumentRig (2.0f);
    d.nodes[1].params.push_back ({ "bypass", 1.0f });
    ASSERT_EQ (e.setRigNow (d), "");
    playMidi (e, { { 0x90, 53, 100, 3 } });
    EXPECT_EQ (plugin->takeNotes(), "+52 -52");
    ASSERT_EQ (e.setRigNow (instrumentRig (2.0f)), "");
    playMidi (e, { { 0x90, 54, 100, 3 } });
    EXPECT_EQ (plugin->takeNotes(), "+54");

    // Deleted, too
    d = instrumentRig (2.0f);
    d.nodes.erase (d.nodes.begin() + 1);
    d.cords = { { "in", "out" } };
    ASSERT_EQ (e.setRigNow (d), "");
    playMidi (e, { { 0x90, 55, 100, 3 } });
    EXPECT_EQ (plugin->takeNotes(), "-54");
}

TEST (PluginNotes, AnEffectGetsNone)
{
    FakeHost host;
    Engine e;
    e.prepare (48000.0, block);
    ASSERT_EQ (e.setRigNow (instrumentRig (1.0f)), "");
    host.ready();
    auto* plugin = dynamic_cast<FakePlugin*> (host.last()->getInstance());
    ASSERT_NE (plugin, nullptr);
    playMidi (e, { { 0x90, 60, 100, 3 } });
    EXPECT_EQ (plugin->takeNotes(), "");
}

TEST (Plugin, ProblemsAreNamed)
{
    Engine e;
    e.prepare (48000.0, block);
    ASSERT_EQ (e.setRigNow (rig (doubler)), "");
    ASSERT_EQ (e.getPluginProblems().size(), 1u);
    EXPECT_EQ (e.getPluginProblems()[0], "Plugin block p passes its input through: no plugins run here");
    ASSERT_EQ (e.setRigNow (rig ("")), "");
    EXPECT_TRUE (e.getPluginProblems().empty());  // none chosen
    FakeHost host;
    Engine f;
    f.prepare (48000.0, block);
    ASSERT_EQ (f.setRigNow (rig (doubler)), "");
    host.last()->fail ("Gone");
    ASSERT_EQ (f.getPluginProblems().size(), 1u);
    EXPECT_EQ (f.getPluginProblems()[0], "Plugin block p (Doubler) passes its input through: Gone");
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

TEST (PluginControls, TextRoundTrip)
{
    const std::vector<PluginControl> controls { { 0, "1234", 0.5f, "Band 1 Gain" }, { 3, "x", 0.0f, "Mix" } };
    EXPECT_EQ (plugincontrols::parse (plugincontrols::toString (controls)), controls);
    // Names with the separators in them, and lines that make no sense
    const auto odd = plugincontrols::parse (plugincontrols::toString ({ { 1, "a", 2.0f, "A|B\nC" } }) + "\n\nnonsense\n99|b|0|Out of range\n1|c|0|Slot twice\n2|a|0|Id twice\n4||0|No id");
    ASSERT_EQ (odd.size(), 1u);
    EXPECT_EQ (odd[0].name, "A B C");
    EXPECT_EQ (odd[0].def, 1.0f);
    EXPECT_EQ (plugincontrols::slotOf ("control1"), 0);
    EXPECT_EQ (plugincontrols::slotOf ("control16"), 15);
    EXPECT_EQ (plugincontrols::slotOf ("control17"), -1);
    EXPECT_EQ (plugincontrols::slotOf ("trim_in"), -1);
}

TEST (PluginControls, AddingAndRemovingAreUndoSteps)
{
    RigModel m;
    ASSERT_TRUE (RigModel::fromJsonString (yup::String (rigJson (doubler)), m).wasOk());
    const auto idsOf = [&]
    {
        std::string all;
        for (const auto& s : edits::paramsOf (m, "p"))
            all += std::string (s.id) + ":" + s.name + " ";
        return all;
    };
    EXPECT_EQ (idsOf(), "notes:Notes trim_in:In trim trim_out:Out trim bypass:Bypass ");
    EXPECT_TRUE (edits::addPluginControl (m, "p", { 2, "77", 0.25f, "Gain" }, 0.6f));
    EXPECT_FALSE (edits::addPluginControl (m, "p", { 2, "78", 0.0f, "Other" }, 0.0f));  // the slot is taken
    EXPECT_FALSE (edits::addPluginControl (m, "p", { 3, "77", 0.0f, "Again" }, 0.0f));  // the parameter has one
    EXPECT_EQ (idsOf(), "control3:Gain notes:Notes trim_in:In trim trim_out:Out trim bypass:Bypass ");
    EXPECT_FLOAT_EQ (edits::paramsOf (m, "p")[0].def, 25.0f);
    EXPECT_EQ (edits::spokenParam (m, "p", "control3"), "Gain");
    EXPECT_EQ (edits::spokenParam (m, "p", "trim_in"), "trim_in");

    RigModel again;  // as a file
    ASSERT_TRUE (RigModel::fromJsonString (m.toJsonString(), again).wasOk());
    EXPECT_EQ (edits::pluginControls (again, "p"), edits::pluginControls (m, "p"));
    const auto valueOf = [] (const RigModel& model)
    {
        for (const auto& n : RigDescription::fromModel (model).nodes)
            for (const auto& [id, v] : n.params)
                if (id == "control3")
                    return v;
        return -1.0f;
    };
    EXPECT_FLOAT_EQ (valueOf (again), 60.0f);

    EXPECT_TRUE (edits::followPluginControl (m, "p", 2, 0.7f));
    EXPECT_FLOAT_EQ (valueOf (m), 70.0f);
    EXPECT_TRUE (edits::removePluginControl (m, "p", 2));
    EXPECT_FALSE (edits::removePluginControl (m, "p", 2));
    EXPECT_FALSE (edits::followPluginControl (m, "p", 2, 0.1f));
    EXPECT_EQ (valueOf (m), -1.0f);
    ASSERT_TRUE (m.getUndoManager().undo());
    EXPECT_EQ (edits::spokenParam (m, "p", "control3"), "Gain");
    EXPECT_FLOAT_EQ (valueOf (m), 70.0f);

    edits::setFile (m, "p", "plugin", "plugin:au|x||Other|");  // another plugin has none of them
    EXPECT_TRUE (edits::pluginControls (m, "p").empty());
    EXPECT_EQ (valueOf (m), -1.0f);
    ASSERT_TRUE (m.getUndoManager().undo());
    EXPECT_EQ (edits::pluginControls (m, "p").size(), 1u);
    EXPECT_FLOAT_EQ (valueOf (m), 70.0f);
}

TEST (PluginControls, ReachThePluginOnceItsHostHasFoundThem)
{
    FakeHost host;
    Engine e;
    ASSERT_EQ (e.setRigNow (rig (doubler)), "");
    e.prepare (48000.0, block);
    host.ready();
    std::size_t t = 0;
    play (e, 10, t);
    const auto slot = host.last();
    const auto& given = static_cast<FakePlugin*> (slot->getInstance())->given;
    EXPECT_EQ (given.used, 0u);

    auto d = rig (doubler);
    d.nodes[1].pluginControls = plugincontrols::toString ({ { 1, "9", 0.0f, "Gain" } });
    d.nodes[1].params = { { "control2", 40.0f } };
    ASSERT_EQ (e.setRigNow (d), "");
    EXPECT_EQ (host.loads, 1);  // the same plugin goes on
    EXPECT_EQ (host.controlChanges, 1);
    ASSERT_EQ (slot->getControls().size(), 1u);
    play (e, 10, t);
    EXPECT_EQ (given.used, 0u);  // not found yet
    slot->enableControls (2u);
    play (e, 10, t);
    EXPECT_EQ (given.used, 2u);
    EXPECT_FLOAT_EQ (given.value[1], 0.4f);

    // The slot stands for another parameter: it rests until that is found
    d.nodes[1].pluginControls = plugincontrols::toString ({ { 1, "10", 0.0f, "Mix" } });
    ASSERT_EQ (e.setRigNow (d), "");
    play (e, 10, t);
    EXPECT_EQ (given.used, 0u);
    EXPECT_EQ (host.controlChanges, 2);
}

TEST (PluginControls, ATargetMovesAControlButNoOtherPluginsControl)
{
    FakeHost host;
    Engine e;
    auto d = rig (doubler);
    auto second = d.nodes[1];
    second.id = "q";
    second.pluginControls = plugincontrols::toString ({ { 0, "1", 0.0f, "Its own" } });
    d.nodes.push_back (second);
    d.nodes[1].pluginControls = plugincontrols::toString ({ { 0, "9", 0.0f, "Gain" } });
    d.nodes[1].params = { { "control1", 40.0f } };
    ASSERT_EQ (e.setRigNow (d), "");

    BindingModel b;
    ASSERT_TRUE (BindingModel::fromJsonString (R"({"schemaVersion":4,"bindings":{"type":"Bindings","properties":{"name":"t"},"children":[
        {"type":"Block","properties":{"id":"target1","type":"Target","node":"p","param":"control1","node_type":"Plugin"},"children":[]}]}})", b).wasOk());
    e.setBindings (BindingDescription::fromModel (b));
    e.prepare (48000.0, block);
    std::size_t t = 0;
    ASSERT_TRUE (waitFor ([&] { play (e, 2, t); return e.getBoundParams().size() == 1; }));
    EXPECT_EQ (e.getBoundParams()[0].node, "p");
    EXPECT_EQ (e.getBoundParams()[0].name, "Gain");

    // Without the control, the Target finds nothing, though the other Plugin has a control1
    d.nodes[1].pluginControls.clear();
    ASSERT_EQ (e.setRigNow (d), "");
    EXPECT_TRUE (e.getBoundParams().empty());
    EXPECT_EQ (e.getUnresolvedTargets().size(), 1u);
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
    list.push_back ({ { "au", "5", "Apple", "DLSMusicDevice", "" }, "", true });
    EXPECT_EQ (names ("instrument", ""), "DLSMusicDevice/au ");
}
