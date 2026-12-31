// SPDX-License-Identifier: GPL-2.0-or-later
#include <algorithm>
#include <map>
#include "engine/bindings/BindingModel.h"
#include "engine/graph/BlockRegistry.h"
#include "engine/graph/RigDescription.h"
#include "engine/graph/RigEdits.h"
#include "engine/presets/BackupRing.h"

#include <gtest/gtest.h>

#include <optional>

using namespace tubarig;

namespace
{
float paramValue (const RigModel& m, const char* node, const char* param)
{
    const auto p = m.findNode (node).findChild ([&] (const yup::DataTree& c) { return c.getProperty (ids::id).toString() == param; });
    return static_cast<float> (static_cast<double> (p.getProperty (ids::value)));
}
} // namespace

// Step 4c gate: save -> load -> save is identical, in memory and through a file
TEST (Presets, SaveLoadRoundTripIsIdentical)
{
    RigModel m;
    {
        auto tree = m.getTree();
        auto tx = tree.beginTransaction();
        tx.setProperty (ids::name, yup::String (yup::CharPointer_UTF8 ("Grit + Plate \xe2\x9c\x93")));
    }
    edits::addBlock (m, "Input", {}, 0, 0);
    edits::addBlock (m, "Overdrive", "Tape", 12.5f, 80);
    edits::addBlock (m, "Reverb", "Freeverb", -40, 160.25f);
    edits::addBlock (m, "Output", {}, 0, 240);
    edits::connect (m, "input", 0, "overdrive", 0);
    edits::connect (m, "overdrive", 0, "reverb", 0);
    edits::connect (m, "reverb", 0, "output", 0);
    edits::connect (m, "input", 0, "output", 0);
    const float odd[] = { 0.1f, -24.333f, 1234.5678f, 1.0e-6f, 1.0f / 3.0f };
    const char* params[] = { "drive_db", "trim_out", "flutter_hz", "mix", "tilt" };
    for (int i = 0; i < 5; ++i)
        edits::setParam (m, "overdrive", params[i], odd[i]);
    edits::setParam (m, "reverb", "bypass", 1.0f);

    const auto first = m.toJsonString();
    RigModel loaded;
    ASSERT_TRUE (RigModel::fromJsonString (first, loaded).wasOk());
    EXPECT_EQ (loaded.toJsonString(), first);
    // (Numbers like 0.0 come back from JSON as ints, so compare two loaded trees)
    RigModel reloaded;
    ASSERT_TRUE (RigModel::fromJsonString (loaded.toJsonString(), reloaded).wasOk());
    EXPECT_TRUE (reloaded.getTree().isEquivalentTo (loaded.getTree()));
    for (int i = 0; i < 5; ++i)
        EXPECT_EQ (paramValue (loaded, "overdrive", params[i]), odd[i]) << params[i];  // floats exact

    const auto file = yup::File::createTempFile (".tubarig.json");
    ASSERT_TRUE (m.saveToFile (file).wasOk());
    RigModel fromFile;
    ASSERT_TRUE (RigModel::loadFromFile (file, fromFile).wasOk());
    EXPECT_EQ (fromFile.toJsonString(), first);
    file.deleteFile();
}

// Every committed fixture (schemaVersion 1) still loads, migrates to the current version, and then round-trips
TEST (Presets, OldFilesLoadAndMigrate)
{
    const auto files = yup::File (TUBARIG_FIXTURES_DIR).getChildFile ("rigs").findChildFiles (yup::File::findFiles, false, "*.tubarig.json");
    ASSERT_GE (files.size(), 5);
    for (const auto& f : files)
    {
        SCOPED_TRACE (f.getFileName().toStdString());
        yup::var raw;
        ASSERT_TRUE (yup::JSON::parse (f.loadFileAsString(), raw).wasOk());
        EXPECT_EQ (static_cast<int> (raw.getProperty ("schemaVersion", 0)), 1);

        RigModel m;
        ASSERT_TRUE (RigModel::loadFromFile (f, m).wasOk());
        // Content untouched, except DJ Filter Sweep's sign flip (v3; checked in DjFilterSweepMigrates)
        // and Filter SVF's new type (v4; checked in FilterSvfBecomesMultimode), and the dry/wet
        // outlets (v5; checked in DryWetOutletsMigrate), the doubled variant names (v6;
        // checked in DoubledVariantNamesMigrate) and LFO Classic's Retrigger (v7; checked in
        // LfoRetriggerAndMetronomeBypassMigrate) and the Drum Sampler's split (v12; checked in
        // Sampler.ADrumSamplerBecomesFourSamplers)
        const auto text = f.loadFileAsString();
        const bool dryWet = text.contains ("\"Delay\"") || text.contains ("\"Granular\"") || text.contains ("\"Octaver\"")
                         || text.contains ("\"Stutter\"") || text.contains ("\"Looper\"");
        const bool doubled = text.contains ("\"Noise Gate\"") || text.contains ("\"Env Follower\"") || text.contains ("\"Pitch Shifter\"")
                          || text.contains ("\"Bitcrusher\"");
        const bool retrigger = text.contains ("\"retrigger\"");
        const bool drums = text.contains ("\"Drum Sampler\"");
        if (! text.contains ("\"DJ Filter\"") && ! text.contains ("\"SVF\"") && ! dryWet && ! doubled && ! retrigger && ! drums)
            EXPECT_TRUE (m.getTree().isEquivalentTo (yup::DataTree::fromJson (raw.getProperty ("rig", {}))));

        const auto saved = m.toJsonString();
        yup::var v2;
        ASSERT_TRUE (yup::JSON::parse (saved, v2).wasOk());
        EXPECT_EQ (static_cast<int> (v2.getProperty ("schemaVersion", 0)), RigModel::schemaVersion);
        EXPECT_EQ (v2.getProperty ("kind", {}).toString(), "rig");

        RigModel again;
        ASSERT_TRUE (RigModel::fromJsonString (saved, again).wasOk());
        EXPECT_EQ (again.toJsonString(), saved);
    }
}

// v3: DJ Filter Sweep became low-pass left, high-pass right. A v2 rig keeps its sound: Sweep
// and Mod depth change sign on Sweep (or unset-variant, pinned to Sweep) nodes, Mod depth is
// written when it was at its default, and DJ Filter JB and other blocks are left alone.
TEST (Presets, DjFilterSweepMigrates)
{
    const char* v2 = R"({ "schemaVersion": 2, "kind": "rig", "rig": { "type": "Rig", "properties": {}, "children": [
        { "type": "Node", "properties": { "id": "a", "type": "DJ Filter", "variant": "Sweep" }, "children": [
            { "type": "Param", "properties": { "id": "sweep", "value": -20.0 } },
            { "type": "Param", "properties": { "id": "mod_depth", "value": -40.0 } },
            { "type": "Param", "properties": { "id": "resonance", "value": 60.0 } } ] },
        { "type": "Node", "properties": { "id": "b", "type": "DJ Filter", "variant": "" }, "children": [] },
        { "type": "Node", "properties": { "id": "c", "type": "DJ Filter", "variant": "JB" }, "children": [
            { "type": "Param", "properties": { "id": "sweep", "value": -30.0 } } ] },
        { "type": "Node", "properties": { "id": "d", "type": "Gain", "variant": "" }, "children": [
            { "type": "Param", "properties": { "id": "gain_db", "value": -6.0 } } ] } ] } })";
    RigModel m;
    ASSERT_TRUE (RigModel::fromJsonString (v2, m).wasOk());
    const auto paramIn = [] (const RigModel& model, const char* node, const char* id) -> yup::var
    {
        for (int i = 0; i < model.getTree().getNumChildren(); ++i)
        {
            const auto n = model.getTree().getChild (i);
            if (n.getProperty ("id").toString() != node)
                continue;
            for (int j = 0; j < n.getNumChildren(); ++j)
                if (n.getChild (j).getProperty ("id").toString() == id)
                    return n.getChild (j).getProperty ("value");
        }
        return {};
    };
    const auto param = [&] (const char* node, const char* id) { return paramIn (m, node, id); };
    EXPECT_DOUBLE_EQ (static_cast<double> (param ("a", "sweep")), 20.0);
    EXPECT_DOUBLE_EQ (static_cast<double> (param ("a", "mod_depth")), 40.0);
    EXPECT_DOUBLE_EQ (static_cast<double> (param ("a", "resonance")), 60.0);
    EXPECT_TRUE (param ("b", "sweep").isVoid());
    EXPECT_DOUBLE_EQ (static_cast<double> (param ("b", "mod_depth")), -50.0);
    for (int i = 0; i < m.getTree().getNumChildren(); ++i)
        if (m.getTree().getChild (i).getProperty ("id").toString() == "b")
            EXPECT_EQ (m.getTree().getChild (i).getProperty ("variant").toString(), "Sweep");  // pinned
    EXPECT_DOUBLE_EQ (static_cast<double> (param ("c", "sweep")), -30.0);
    EXPECT_TRUE (param ("c", "mod_depth").isVoid());
    EXPECT_DOUBLE_EQ (static_cast<double> (param ("d", "gain_db")), -6.0);

    // The filters fixture (v1) arrives flipped: its DJ Filter was at sweep -20, mod depth -40
    RigModel fixture;
    ASSERT_TRUE (RigModel::loadFromFile (yup::File (TUBARIG_FIXTURES_DIR).getChildFile ("rigs/filters.tubarig.json"), fixture).wasOk());
    EXPECT_DOUBLE_EQ (static_cast<double> (paramIn (fixture, "dj", "sweep")), 20.0);
    EXPECT_DOUBLE_EQ (static_cast<double> (paramIn (fixture, "dj", "mod_depth")), 40.0);
}

// v4: Filter SVF became its own type, Multimode Filter, and JB LPF the default Filter. A v3 rig's SVF
// (or unset-variant) Filter becomes a Multimode Filter with its id, params and cords; the other
// Filter variants stay Filters.
TEST (Presets, FilterSvfBecomesMultimode)
{
    const char* v3 = R"({ "schemaVersion": 3, "kind": "rig", "rig": { "type": "Rig", "properties": {}, "children": [
        { "type": "Node", "properties": { "id": "a", "type": "Filter", "variant": "SVF" }, "children": [
            { "type": "Param", "properties": { "id": "mode", "value": 2.0 } } ] },
        { "type": "Node", "properties": { "id": "b", "type": "Filter", "variant": "" }, "children": [] },
        { "type": "Node", "properties": { "id": "c", "type": "Filter", "variant": "OTA" }, "children": [] },
        { "type": "Cord", "properties": { "from": "a", "fromPort": 0, "to": "c", "toPort": 0 } } ] } })";
    RigModel m;
    ASSERT_TRUE (RigModel::fromJsonString (v3, m).wasOk());
    const auto d = RigDescription::fromModel (m);
    ASSERT_GE (d.nodes.size(), 3u);
    for (const auto& n : d.nodes)
    {
        if (n.id == "a" || n.id == "b")
        {
            EXPECT_EQ (n.type, "Multimode Filter");
            EXPECT_EQ (n.variant, "");
        }
        if (n.id == "a")
        {
            ASSERT_EQ (n.params.size(), 1u);
            EXPECT_EQ (n.params[0].first, "mode");
            EXPECT_FLOAT_EQ (n.params[0].second, 2.0f);
        }
        if (n.id == "c")
        {
            EXPECT_EQ (n.type, "Filter");
            EXPECT_EQ (n.variant, "OTA");
        }
    }
    EXPECT_EQ (d.cords.size(), 1u);
    // JB LPF is the default (first) Filter variant
    for (const auto& e : BlockRegistry::getInstance().getEntries())
        if (std::string (e.type) == "Filter")
        {
            EXPECT_STREQ (e.variant, "JB LPF");
            break;
        }

    // The fixtures (v1) arrive as Multimode Filters
    for (const char* file : { "rigs/filters.tubarig.json", "rigs/tempo_sync.tubarig.json" })
    {
        RigModel fixture;
        ASSERT_TRUE (RigModel::loadFromFile (yup::File (TUBARIG_FIXTURES_DIR).getChildFile (file), fixture).wasOk());
        int multimode = 0;
        for (const auto& n : RigDescription::fromModel (fixture).nodes)
            multimode += n.type == "Multimode Filter" ? 1 : 0;
        EXPECT_EQ (multimode, 1) << file;
    }
}

// v5: every block with a dry and a wet has outlet 0 = dry, outlet 1 = wet. Stutter and Looper
// cords swap ports; each Delay / Granular / Octaver cord gets its wet twin (not twice); mix
// knobs become levels so the sum plays as before; a silent wet gets no wet cord
TEST (Presets, DryWetOutletsMigrate)
{
    const char* v4 = R"({ "schemaVersion": 4, "kind": "rig", "rig": { "type": "Rig", "properties": {}, "children": [
        { "type": "Node", "properties": { "id": "in", "type": "Input" }, "children": [] },
        { "type": "Node", "properties": { "id": "st", "type": "Stutter" }, "children": [] },
        { "type": "Node", "properties": { "id": "lp", "type": "Looper", "variant": "Overdub" }, "children": [] },
        { "type": "Node", "properties": { "id": "dl", "type": "Delay", "variant": "Digital" }, "children": [
            { "type": "Param", "properties": { "id": "mix", "value": 25.0 } },
            { "type": "Param", "properties": { "id": "feedback", "value": 50.0 } } ] },
        { "type": "Node", "properties": { "id": "dub", "type": "Delay", "variant": "Dub" }, "children": [] },
        { "type": "Node", "properties": { "id": "gc", "type": "Granular", "variant": "Grain cloud" }, "children": [
            { "type": "Param", "properties": { "id": "mix", "value": 3.0 } },
            { "type": "Param", "properties": { "id": "trim_out", "value": -10.0 } } ] },
        { "type": "Node", "properties": { "id": "off", "type": "Delay", "variant": "BBD" }, "children": [
            { "type": "Param", "properties": { "id": "mix", "value": 0.0 } } ] },
        { "type": "Node", "properties": { "id": "sub", "type": "Octaver", "variant": "Sub" }, "children": [
            { "type": "Param", "properties": { "id": "dry_db", "value": 4.0 } },
            { "type": "Param", "properties": { "id": "trim_out", "value": -6.0 } } ] },
        { "type": "Node", "properties": { "id": "fz", "type": "Octaver", "variant": "Octave-up fuzz" }, "children": [
            { "type": "Param", "properties": { "id": "mix", "value": 75.0 } } ] },
        { "type": "Node", "properties": { "id": "gr", "type": "Octaver", "variant": "Sideband growl" }, "children": [] },
        { "type": "Node", "properties": { "id": "out", "type": "Output" }, "children": [] },
        { "type": "Cord", "properties": { "from": "in", "fromPort": 0, "to": "st", "toPort": 0 } },
        { "type": "Cord", "properties": { "from": "st", "fromPort": 0, "to": "dl", "toPort": 0 } },
        { "type": "Cord", "properties": { "from": "st", "fromPort": 1, "to": "out", "toPort": 0 } },
        { "type": "Cord", "properties": { "from": "dl", "fromPort": 0, "to": "dub", "toPort": 0 } },
        { "type": "Cord", "properties": { "from": "dl", "fromPort": 1, "to": "dub", "toPort": 0 } },
        { "type": "Cord", "properties": { "from": "dub", "to": "gc", "toPort": 0 } },
        { "type": "Cord", "properties": { "from": "gc", "fromPort": 0, "to": "off", "toPort": 0 } },
        { "type": "Cord", "properties": { "from": "off", "fromPort": 0, "to": "sub", "toPort": 0 } },
        { "type": "Cord", "properties": { "from": "sub", "fromPort": 0, "to": "fz", "toPort": 0 } },
        { "type": "Cord", "properties": { "from": "fz", "fromPort": 0, "to": "gr", "toPort": 0 } },
        { "type": "Cord", "properties": { "from": "gr", "fromPort": 0, "to": "lp", "toPort": 0 } },
        { "type": "Cord", "properties": { "from": "lp", "fromPort": 0, "to": "out", "toPort": 0 } },
        { "type": "Cord", "properties": { "from": "lp", "fromPort": 1, "to": "out", "toPort": 0 } } ] } })";
    RigModel m;
    ASSERT_TRUE (RigModel::fromJsonString (v4, m).wasOk());
    const auto d = RigDescription::fromModel (m);

    const auto has = [&] (const char* from, int fromPort, const char* to)
    {
        int n = 0;
        for (const auto& c : d.cords)
            n += c.from == from && c.fromPort == fromPort && c.to == to && c.toPort == 0 ? 1 : 0;
        return n;
    };
    // Stutter and Looper: the ports swap
    EXPECT_EQ (has ("st", 1, "dl"), 1);
    EXPECT_EQ (has ("st", 0, "out"), 1);
    EXPECT_EQ (has ("st", 0, "dl") + has ("st", 1, "out"), 0);
    EXPECT_EQ (has ("lp", 0, "out"), 1);
    EXPECT_EQ (has ("lp", 1, "out"), 1);
    // Delay / Granular / Octaver: dry and wet to the same inlet, once each (dl had its wet already;
    // dub's cord had no fromPort, which means 0)
    for (const auto& [from, to] : { std::pair { "dl", "dub" }, std::pair { "dub", "gc" }, std::pair { "gc", "off" }, std::pair { "sub", "fz" },
                                    std::pair { "fz", "gr" }, std::pair { "gr", "lp" } })
    {
        EXPECT_EQ (has (from, 0, to), 1) << from;
        EXPECT_EQ (has (from, 1, to), 1) << from;
    }
    EXPECT_EQ (has ("off", 0, "sub"), 1);
    EXPECT_EQ (has ("off", 1, "sub"), 0);  // mix 0: its wet was silent
    EXPECT_EQ (d.cords.size(), 18u);

    const auto param = [&] (const char* node, const char* id) -> std::optional<float>
    {
        for (const auto& n : d.nodes)
            if (n.id == node)
                for (const auto& [pid, value] : n.params)
                    if (pid == id)
                        return value;
        return std::nullopt;
    };
    // mix -> the wet's level: 25 % = wet x 0.5 (-6.02 dB); the default 35 % (Dub) = x 0.7
    EXPECT_FALSE (param ("dl", "mix").has_value());
    EXPECT_NEAR (*param ("dl", "trim_out"), -6.0206f, 1.0e-3f);
    EXPECT_NEAR (*param ("dl", "feedback"), 49.8283f, 1.0e-3f);  // v9: 50 % linear on the feedback curve
    EXPECT_FALSE (param ("dl", "delay_send").has_value());
    EXPECT_NEAR (*param ("dub", "trim_out"), -3.0980f, 1.0e-3f);
    // Granular at 3 % (x 0.06, -24.4 dB) with a -10 dB trim: trim stops at -24, the rest is the send
    EXPECT_FLOAT_EQ (*param ("gc", "trim_out"), -24.0f);
    EXPECT_NEAR (*param ("gc", "delay_send"), -10.437f, 1.0e-3f);
    EXPECT_FALSE (param ("off", "mix").has_value());
    // Sub: the old trim moves into Dry thru (now at most 0 dB); the wet keeps it
    EXPECT_FLOAT_EQ (*param ("sub", "dry_db"), -2.0f);
    EXPECT_FLOAT_EQ (*param ("sub", "trim_out"), -6.0f);
    // Fuzz at 75 %: dry 0.25 (-12.04 dB), the fuzz 0.75 (-2.5 dB) on its Output
    EXPECT_FALSE (param ("fz", "mix").has_value());
    EXPECT_NEAR (*param ("fz", "dry_db"), -12.041f, 1.0e-3f);
    EXPECT_NEAR (*param ("fz", "output_db"), -2.4988f, 1.0e-3f);
    // Growl at its default Blend 80 %: dry 0.2 (-13.98 dB), the growl 0.8 (-1.94 dB)
    EXPECT_FALSE (param ("gr", "blend").has_value());
    EXPECT_NEAR (*param ("gr", "dry_db"), -13.979f, 1.0e-3f);
    EXPECT_NEAR (*param ("gr", "out_gain_db"), -1.9382f, 1.0e-3f);

    // Saved as v5, it loads unchanged (no second migration)
    const auto saved = m.toJsonString();
    RigModel again;
    ASSERT_TRUE (RigModel::fromJsonString (saved, again).wasOk());
    EXPECT_EQ (again.toJsonString(), saved);
    EXPECT_EQ (RigDescription::fromModel (again).cords.size(), 18u);

    // The fixtures (v1): the stutter rig's cords swap, the echoes rig gets its wet cords
    RigModel stutter, echoes;
    ASSERT_TRUE (RigModel::loadFromFile (yup::File (TUBARIG_FIXTURES_DIR).getChildFile ("rigs/stutter.tubarig.json"), stutter).wasOk());
    ASSERT_TRUE (RigModel::loadFromFile (yup::File (TUBARIG_FIXTURES_DIR).getChildFile ("rigs/echoes.tubarig.json"), echoes).wasOk());
    int stutterToDelay = -1, wetCords = 0;
    for (const auto& c : RigDescription::fromModel (stutter).cords)
        if (c.from == "stutter" && c.to == "delay")
            stutterToDelay = c.fromPort;
    for (const auto& c : RigDescription::fromModel (echoes).cords)
        wetCords += c.fromPort == 1 ? 1 : 0;
    EXPECT_EQ (stutterToDelay, 1);  // the stutter outlet fed the delay: now port 1
    EXPECT_EQ (wetCords, 6);        // its six echoes in series
}

// v6: variant names that repeated their type go (Noise Gate, Env Follower) or change (Pitch
// Shifter Two-tap, Bitcrusher Pitch-hold); other variants of those types stay.
TEST (Presets, DoubledVariantNamesMigrate)
{
    const char* v5 = R"({ "schemaVersion": 5, "kind": "rig", "rig": { "type": "Rig", "properties": {}, "children": [
        { "type": "Node", "properties": { "id": "g", "type": "Noise Gate", "variant": "Gate" }, "children": [] },
        { "type": "Node", "properties": { "id": "e", "type": "Env Follower", "variant": "Follower" }, "children": [] },
        { "type": "Node", "properties": { "id": "p", "type": "Pitch Shifter", "variant": "Shifter" }, "children": [] },
        { "type": "Node", "properties": { "id": "i", "type": "Pitch Shifter", "variant": "Interval" }, "children": [] },
        { "type": "Node", "properties": { "id": "b", "type": "Bitcrusher", "variant": "Pitch-hold crush" }, "children": [] } ] } })";
    RigModel m;
    ASSERT_TRUE (RigModel::fromJsonString (v5, m).wasOk());
    std::map<std::string, std::string> variants;
    for (const auto& n : RigDescription::fromModel (m).nodes)
        variants[n.id] = n.variant;
    EXPECT_EQ (variants["g"], "");
    EXPECT_EQ (variants["e"], "");
    EXPECT_EQ (variants["p"], "Two-tap");
    EXPECT_EQ (variants["i"], "Interval");
    EXPECT_EQ (variants["b"], "Pitch-hold");

}

// v11: Env Follower's Source goes; one that followed the tuba loses the cords it ignored.
TEST (Presets, EnvFollowerSourceMigrates)
{
    const auto follower = [] (const char* id, const char* params)
    {
        return yup::String (R"({ "type": "Node", "properties": { "id": ")") + id + R"(", "type": "Env Follower" }, "children": [ )" + params + " ] }, ";
    };
    const auto cord = [] (const char* to)
    { return yup::String (R"({ "type": "Cord", "properties": { "from": "in", "fromPort": 0, "to": ")") + to + R"(", "toPort": 0 }, "children": [] })"; };
    const yup::String v10 = yup::String (R"({ "schemaVersion": 10, "kind": "rig", "rig": { "type": "Rig", "properties": {}, "children": [
        { "type": "Node", "properties": { "id": "in", "type": "Input" }, "children": [] }, )")
                          + follower ("default", "")
                          + follower ("tuba", R"({ "type": "Param", "properties": { "id": "source", "value": 0 } })")
                          + follower ("side", R"({ "type": "Param", "properties": { "id": "source", "value": 1 } }, { "type": "Param", "properties": { "id": "gain_db", "value": 6 } })")
                          + cord ("default") + ", " + cord ("tuba") + ", " + cord ("side") + " ] } }";
    RigModel m;
    const auto r = RigModel::fromJsonString (v10, m);
    ASSERT_TRUE (r.wasOk()) << r.getErrorMessage().toRawUTF8();
    const auto d = RigDescription::fromModel (m);
    ASSERT_EQ (d.nodes.size(), 4u);
    for (const auto& n : d.nodes)
        for (const auto& p : n.params)
            EXPECT_NE (p.first, "source");
    ASSERT_EQ (d.cords.size(), 1u);
    EXPECT_EQ (d.cords[0].to, "side");
}

// v7: LFO Classic's Retrigger Off|Onset|Play start|Bar|Beat became Off|Every|Once|Onset|Play
// start with a Retrig grid; Metronome lost bypass (Active does it).
TEST (Presets, LfoRetriggerAndMetronomeBypassMigrate)
{
    const auto lfo = [] (const char* id, const char* variant, int retrigger)
    {
        return yup::String ("{ \"type\": \"Node\", \"properties\": { \"id\": \"") + id + "\", \"type\": \"LFO\", \"variant\": \"" + variant
             + "\" }, \"children\": [ { \"type\": \"Param\", \"properties\": { \"id\": \"retrigger\", \"value\": "
             + yup::String (retrigger) + " } } ] }";
    };
    const yup::String v6 = yup::String (R"({ "schemaVersion": 6, "kind": "rig", "rig": { "type": "Rig", "properties": {}, "children": [ )")
                         + lfo ("off", "Classic", 0) + ", " + lfo ("onset", "Classic", 1) + ", " + lfo ("play", "", 2) + ", "
                         + lfo ("bar", "Classic", 3) + ", " + lfo ("beat", "Classic", 4) + ", " + lfo ("jb", "JB", 1) + ", "
                         + R"({ "type": "Node", "properties": { "id": "none", "type": "LFO", "variant": "Classic" }, "children": [] },
        { "type": "Node", "properties": { "id": "m1", "type": "Metronome" }, "children": [
            { "type": "Param", "properties": { "id": "bypass", "value": 1 } } ] },
        { "type": "Node", "properties": { "id": "m2", "type": "Metronome" }, "children": [
            { "type": "Param", "properties": { "id": "bypass", "value": 0 } } ] } ] } })";
    RigModel m;
    ASSERT_TRUE (RigModel::fromJsonString (v6, m).wasOk());
    const auto param = [&] (const char* node, const char* id) -> yup::var
    {
        for (int i = 0; i < m.getTree().getNumChildren(); ++i)
        {
            const auto n = m.getTree().getChild (i);
            if (n.getProperty ("id").toString() != node)
                continue;
            for (int j = 0; j < n.getNumChildren(); ++j)
                if (n.getChild (j).getProperty ("id").toString() == id)
                    return n.getChild (j).getProperty ("value");
        }
        return {};
    };
    EXPECT_EQ (static_cast<int> (param ("off", "retrigger")), 0);
    EXPECT_EQ (static_cast<int> (param ("onset", "retrigger")), 3);
    EXPECT_EQ (static_cast<int> (param ("play", "retrigger")), 4);
    EXPECT_EQ (static_cast<int> (param ("bar", "retrigger")), 1);
    EXPECT_EQ (static_cast<int> (param ("bar", "retrig_grid")), 2);
    EXPECT_EQ (static_cast<int> (param ("beat", "retrigger")), 1);
    EXPECT_EQ (static_cast<int> (param ("beat", "retrig_grid")), 0);
    EXPECT_TRUE (param ("onset", "retrig_grid").isVoid());
    EXPECT_EQ (static_cast<int> (param ("jb", "retrigger")), 1);  // JB had no retrigger: untouched
    EXPECT_TRUE (param ("none", "retrigger").isVoid());
    EXPECT_EQ (static_cast<int> (param ("m1", "active")), 0);
    EXPECT_EQ (static_cast<int> (param ("m1", "bypass")), 0);
    EXPECT_TRUE (param ("m2", "active").isVoid());
}

TEST (Presets, RefusesWhatItCannotRead)
{
    RigModel m;
    const auto fails = [&] (const char* json, const char* expect)
    {
        const auto r = RigModel::fromJsonString (json, m);
        EXPECT_TRUE (r.failed()) << json;
        EXPECT_TRUE (r.getErrorMessage().contains (expect)) << r.getErrorMessage();
    };
    fails (R"({ "rig": { "type": "Rig" } })", "missing schemaVersion");
    fails (R"({ "schemaVersion": 99, "kind": "rig", "rig": { "type": "Rig" } })", "newer TubaRig");
    fails (R"({ "schemaVersion": 2, "kind": "bindings", "bindings": {} })", "bindings preset, not a rig");
    fails (R"({ "schemaVersion": 2, "kind": "rig" })", "no \"rig\"");
    fails ("not json", "not valid JSON");
}

TEST (Presets, BackupRingKeepsTwentyNewestFirst)
{
    const auto dir = yup::File::createTempFile ("tubarig-backups");
    const auto source = yup::File::createTempFile (".tubarig.json");
    presets::BackupRing ring (dir, "current", ".tubarig.json");

    EXPECT_FALSE (ring.push (source));  // missing source
    for (int i = 1; i <= 25; ++i)
    {
        source.replaceWithText ("rig " + yup::String (i));
        EXPECT_TRUE (ring.push (source));
    }
    EXPECT_FALSE (ring.push (source));  // identical to the newest: skipped
    EXPECT_EQ (ring.getNumBackups(), 20);
    EXPECT_EQ (ring.getBackup (1).loadFileAsString(), "rig 25");
    EXPECT_EQ (ring.getBackup (20).loadFileAsString(), "rig 6");
    EXPECT_EQ (ring.getBackup (1).getFileName(), "current.01.tubarig.json");
    EXPECT_FALSE (ring.getBackup (21).existsAsFile());

    dir.deleteRecursively();
    source.deleteFile();
}

// For a day a Target could move several params (`also`): each becomes a Target of its own on load
TEST (BindingMigration, AGroupedTargetBecomesOneTargetEach)
{
    const yup::String v3 = R"({ "schemaVersion": 3, "kind": "bindings", "bindings": { "type": "Bindings", "properties": {}, "children": [
        { "type": "Block", "properties": { "id": "stick", "type": "Stick", "x": 0, "y": 0 }, "children": [] },
        { "type": "Block", "properties": { "id": "target2", "type": "Target", "node": "gain", "param": "gain_db", "x": 5, "y": 6 }, "children": [] },
        { "type": "Block", "properties": { "id": "target", "type": "Target", "node": "delay2", "node_type": "Delay", "param": "hp_hz", "mode": "absolute",
          "focus_key": "a", "x": 10, "y": 100, "also": "delay3.hp_hz (Delay); my.delay.lp_hz; ; nonsense" }, "children": [] },
        { "type": "Wire", "properties": { "from": "stick", "fromPort": 1, "to": "target", "toPort": 0 }, "children": [] } ] } })";
    BindingModel m;
    const auto r = BindingModel::fromJsonString (v3, m);
    ASSERT_TRUE (r.wasOk()) << r.getErrorMessage().toRawUTF8();

    const auto d = BindingDescription::fromModel (m);
    ASSERT_EQ (d.blocks.size(), 5u);
    const auto text = [&m] (const char* id, const char* property) { return m.findBlock (id).getProperty (property).toString().toStdString(); };
    for (const char* id : { "target", "target3", "target4" })
    {
        ASSERT_TRUE (m.findBlock (id).isValid()) << id;
        EXPECT_FALSE (m.findBlock (id).hasProperty ("also")) << id;
        EXPECT_EQ (text (id, "mode"), "absolute") << id;
        EXPECT_EQ (std::count_if (d.wires.begin(), d.wires.end(), [id] (const auto& w)
                                  { return w.from == "stick" && w.fromPort == 1 && w.to == id && w.toPort == 0; }), 1) << id;
    }
    EXPECT_EQ (d.wires.size(), 3u);
    EXPECT_EQ (text ("target", "node") + "." + text ("target", "param"), "delay2.hp_hz");
    EXPECT_EQ (text ("target3", "node") + "." + text ("target3", "param") + " " + text ("target3", "node_type"), "delay3.hp_hz Delay");
    EXPECT_EQ (text ("target4", "node") + "." + text ("target4", "param") + " " + text ("target4", "node_type"), "my.delay.lp_hz ");
    EXPECT_EQ (static_cast<int> (m.findBlock ("target4").getProperty ("y")), 190);
    EXPECT_TRUE (m.findBlock ("target").hasProperty ("focus_key"));
    EXPECT_FALSE (m.findBlock ("target3").hasProperty ("focus_key"));
}
