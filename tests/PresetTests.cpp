// SPDX-License-Identifier: GPL-2.0-or-later
#include "engine/graph/BlockRegistry.h"
#include "engine/graph/RigDescription.h"
#include "engine/graph/RigEdits.h"
#include "engine/presets/BackupRing.h"

#include <gtest/gtest.h>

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
        // and Filter SVF's new type (v4; checked in FilterSvfBecomesMultimode)
        if (! f.loadFileAsString().contains ("\"DJ Filter\"") && ! f.loadFileAsString().contains ("\"SVF\""))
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
