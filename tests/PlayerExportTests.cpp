// SPDX-License-Identifier: GPL-2.0-or-later
// "Export for player" and the player's channel map (PLAN_PI 13d)
#include "engine/dsp/SampleFile.h"
#include "engine/graph/RigEdits.h"
#include "engine/io/ChannelMap.h"
#include "engine/presets/PlayerExport.h"

#include <gtest/gtest.h>

using namespace tubarig;

namespace
{
/** A scratch folder, gone afterwards. */
struct Scratch
{
    yup::File folder = yup::File::createTempFile ("export");
    Scratch() { folder.createDirectory(); }
    ~Scratch() { folder.deleteRecursively(); }
};

yup::File factoryKick() { return yup::File (yup::String (samples::resolve ("factory:beat_thang/kick1.wav"))); }

const yup::Time when (2026, 11, 22, 17, 5, 9);  // months from 0
} // namespace

TEST (PlayerExport, TakesEverySampleAndWorksWhereverItIsCopied)
{
    Scratch s;
    // Two different files with one name, one used twice, one missing
    const auto a = s.folder.getChildFile ("a/Hit.wav"), b = s.folder.getChildFile ("b/hit.wav");
    ASSERT_TRUE (a.getParentDirectory().createDirectory().wasOk());
    ASSERT_TRUE (b.getParentDirectory().createDirectory().wasOk());
    ASSERT_TRUE (factoryKick().copyFileTo (a));
    ASSERT_TRUE (yup::File (yup::String (samples::resolve ("factory:beat_thang/snare6.wav"))).copyFileTo (b));

    Performance p;
    p.name = "Sousa/FX";
    p.tempo.bpm = 140.0;
    const auto first = edits::addBlock (p.rig, "Drum Sampler", {}, 0, 0), second = edits::addBlock (p.rig, "Drum Sampler", {}, 0, 80);
    edits::setFile (p.rig, first, "pad1", a.getFullPathName().toStdString());
    edits::setFile (p.rig, first, "pad2", b.getFullPathName().toStdString());
    edits::setFile (p.rig, first, "pad3", "/no/such/clap.wav");
    edits::setFile (p.rig, first, "pad4", "builtin:");
    edits::setFile (p.rig, second, "pad1", a.getFullPathName().toStdString());
    const auto before = p.rig.toJsonString();

    playerexport::Report report;
    const auto exports = s.folder.getChildFile ("exports");
    ASSERT_TRUE (playerexport::write (p, {}, exports, when, report).wasOk());
    EXPECT_EQ (p.rig.toJsonString(), before);  // the live rig keeps its own paths
    EXPECT_TRUE (report.folder.getFileName().startsWith ("2026-12-22 17.05.09 ")) << report.folder.getFileName();
    EXPECT_EQ (report.samples, 5);  // a, b, and the second sampler's factory snare, clap and tom
    ASSERT_EQ (report.missing.size(), 1u);
    EXPECT_NE (report.missing[0].find ("/no/such/clap.wav"), std::string::npos);

    // Copied elsewhere, the originals gone
    const auto moved = s.folder.getChildFile ("elsewhere");
    ASSERT_TRUE (report.folder.moveFileTo (moved));
    a.deleteFile();
    b.deleteFile();
    const auto files = playerexport::candidates (moved);
    ASSERT_EQ (files.size(), 1u);
    Performance loaded;
    ASSERT_TRUE (Performance::loadFromFile (files[0], loaded).wasOk());
    EXPECT_EQ (loaded.tempo.bpm, 140.0);
    const auto read = [&loaded] (const std::string& id, const char* slot)
    {
        SampleBuffer buffer;
        std::string error;
        EXPECT_TRUE (samples::load (edits::filePath (loaded.rig, id, slot), buffer, error)) << error;
        return buffer.length();
    };
    EXPECT_NE (read (first, "pad1"), read (first, "pad2"));  // the clashing names stayed two files
    EXPECT_EQ (read (first, "pad1"), read (second, "pad1"));
    EXPECT_GT (read (second, "pad4"), 0);
    for (const char* slot : { "pad1", "pad2", "pad3", "pad4" })
        EXPECT_TRUE (yup::String (edits::filePath (loaded.rig, second, slot)).startsWith (moved.getFullPathName())) << slot;
    EXPECT_EQ (edits::filePath (loaded.rig, first, "pad4"), "builtin:");
    EXPECT_EQ (edits::filePath (loaded.rig, first, "pad3"), "/no/such/clap.wav");  // the player's log names it

    // The file itself holds no path of this computer
    EXPECT_FALSE (files[0].loadFileAsString().contains (s.folder.getFullPathName()));
}

TEST (PlayerExport, TakesThePresetsOfGraphActions)
{
    Scratch s;
    const auto presets = s.folder.getChildFile ("mine");
    ASSERT_TRUE (presets.createDirectory().wasOk());
    RigModel other;
    const auto drums = edits::addBlock (other, "Drum Sampler", {}, 0, 0);
    ASSERT_TRUE (other.saveToFile (presets.getChildFile ("Dub.tubarig.json")).wasOk());

    Performance p;
    p.name = "Set";
    for (const char* name : { "Dub", "Gone" })
    {
        p.bindings.addBlock (name, "GraphAction");
        p.bindings.set (name, "action", "preset");
        p.bindings.set (name, "arg", name);
    }
    playerexport::Report report;
    ASSERT_TRUE (playerexport::write (p, presets, s.folder.getChildFile ("exports"), when, report).wasOk());
    EXPECT_EQ (report.samples, 4);
    EXPECT_EQ (report.missing, std::vector<std::string> { "preset Gone" });
    RigModel loaded;
    ASSERT_TRUE (RigModel::loadFromFile (report.folder.getChildFile ("presets/Dub.tubarig.json"), loaded).wasOk());
    SampleBuffer buffer;
    std::string error;
    EXPECT_TRUE (samples::load (edits::filePath (loaded, drums, "pad1"), buffer, error)) << error;
}

TEST (PlayerExport, CandidatesAreNewestFirstAndFinished)
{
    Scratch s;
    Performance p;
    playerexport::Report oldest, newest, half, hidden;
    p.name = "z old";
    ASSERT_TRUE (playerexport::write (p, {}, s.folder, when, oldest).wasOk());
    p.name = "a new";
    ASSERT_TRUE (playerexport::write (p, {}, s.folder, when + yup::RelativeTime::hours (1.0), newest).wasOk());
    ASSERT_TRUE (playerexport::write (p, {}, s.folder, when + yup::RelativeTime::hours (2.0), half).wasOk());
    half.folder.getChildFile ("export.json").deleteFile();
    ASSERT_TRUE (playerexport::write (p, {}, s.folder, when + yup::RelativeTime::hours (3.0), hidden).wasOk());
    ASSERT_TRUE (hidden.folder.moveFileTo (s.folder.getChildFile (".incoming")));

    // The names don't matter, only the time inside
    ASSERT_TRUE (oldest.folder.moveFileTo (s.folder.getChildFile ("zzz")));
    const auto found = playerexport::candidates (s.folder);
    ASSERT_EQ (found.size(), 2u);
    EXPECT_EQ (found[0].getParentDirectory(), newest.folder);
    EXPECT_EQ (found[1].getParentDirectory().getFileName(), "zzz");

    // A second export in the same second gets its own folder
    playerexport::Report again;
    ASSERT_TRUE (playerexport::write (p, {}, s.folder, when + yup::RelativeTime::hours (1.0), again).wasOk());
    EXPECT_NE (again.folder, newest.folder);
}

TEST (PlayerExport, NewerSchemaIsRefused)
{
    Scratch s;
    const auto file = s.folder.getChildFile ("p.tubaperf.json");
    Performance p;
    ASSERT_TRUE (file.replaceWithText (p.toJsonString().replace ("\"schemaVersion\": " + yup::String (RigModel::schemaVersion), "\"schemaVersion\": 999")));
    Performance loaded;
    const auto r = Performance::loadFromFile (file, loaded);
    ASSERT_TRUE (r.failed());
    EXPECT_TRUE (r.getErrorMessage().contains ("update this one")) << r.getErrorMessage();
}

TEST (ChannelMap, MovesAndSumsChannels)
{
    ChannelMap map;
    ASSERT_TRUE (ChannelMap::parse (R"({ "outputs": { "3": 1, "4": 2, "2": 0 }, "inputs": { "1": 2 } })", map).wasOk());
    EXPECT_EQ (map.outputFor (0, 2), 0);
    EXPECT_EQ (map.outputFor (1, 2), -1);
    EXPECT_EQ (map.outputFor (2, 2), 0);
    EXPECT_EQ (map.outputFor (4, 2), -1);  // not named, not there
    EXPECT_EQ (map.inputFor (0, 2), 1);

    map.prepare (2, 2, 4);
    const float in1[] = { 0.1f, 0.1f }, in2[] = { 0.2f, 0.2f };
    const float* ins[] = { in1, in2 };
    float out1[] = { 9.0f, 9.0f }, out2[] = { 9.0f, 9.0f };
    float* outs[] = { out1, out2 };
    map.run (ins, outs, 2, [] (const float* const* rigIns, int numIns, float* const* rigOuts, int numOuts)
             {
                 ASSERT_EQ (numIns, 2);
                 ASSERT_EQ (numOuts, 4);
                 EXPECT_EQ (rigIns[0][0], 0.2f);
                 EXPECT_EQ (rigOuts[1], nullptr);
                 for (int i = 0; i < 2; ++i)
                 {
                     rigOuts[0][i] = 1.0f;
                     rigOuts[2][i] = 0.5f;
                     rigOuts[3][i] = 0.25f;
                 }
             });
    EXPECT_EQ (out1[1], 1.5f);
    EXPECT_EQ (out2[1], 0.25f);
}

TEST (ChannelMap, WithoutAMapNothingIsTouched)
{
    ChannelMap map;
    ASSERT_TRUE (ChannelMap::parse ("{}", map).wasOk());
    map.prepare (1, 1, 1);
    float sample = 0.5f;
    const float* ins[] = { &sample };
    float* outs[] = { &sample };
    map.run (ins, outs, 1, [&] (const float* const* i, int, float* const* o, int) { EXPECT_TRUE (i == ins && o == outs); });
    EXPECT_EQ (sample, 0.5f);
}

TEST (ChannelMap, SaysWhatIsWrong)
{
    ChannelMap map;
    for (const char* bad : { "[]", "{", R"({ "outputs": [1] })", R"({ "outputs": { "0": 1 } })", R"({ "outputs": { "1": -1 } })", R"({ "inputs": { "one": 1 } })", R"({ "inputs": { "1": "2" } })" })
        EXPECT_TRUE (ChannelMap::parse (bad, map).failed()) << bad;
    EXPECT_TRUE (map.isEmpty());
}
