// SPDX-License-Identifier: GPL-2.0-or-later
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

// Every committed fixture (schemaVersion 1) still loads, migrates to v2, and then round-trips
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
        EXPECT_TRUE (m.getTree().isEquivalentTo (yup::DataTree::fromJson (raw.getProperty ("rig", {}))));  // content untouched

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
