// SPDX-License-Identifier: GPL-2.0-or-later
// Quick-focus keys (engine/graph/FocusKeys.h)
#include "engine/bindings/BindingEdits.h"
#include "engine/graph/FocusKeys.h"
#include "engine/graph/RigEdits.h"
#include "engine/presets/PlayerExport.h"

#include <gtest/gtest.h>

using namespace tubarig;
using Ids = std::vector<std::string>;

TEST (FocusKeys, LettersAndDigitsButCAndT)
{
    EXPECT_EQ (focuskeys::normalise (U'd'), 'D');
    EXPECT_EQ (focuskeys::normalise (U'Z'), 'Z');
    EXPECT_EQ (focuskeys::normalise (U'0'), '0');
    for (const auto c : { U'c', U'C', U't', U'T', U' ', U'-', U'\0', U'\u00e9' })
        EXPECT_EQ (focuskeys::normalise (c), '\0');
}

TEST (FocusKeys, OneBlockPerKeyInOneUndoStep)
{
    RigModel m;
    m.addNode ("a", "Gain");
    m.addNode ("b", "Gain");
    const auto with = [&] (char key) { return focuskeys::blocksWith (m.getTree(), key); };
    const auto assign = [&] (const std::string& id, char key) { return focuskeys::assign (m.getTree(), m.getUndoManager(), id, key); };
    EXPECT_TRUE (assign ("a", 'D'));
    EXPECT_FALSE (assign ("a", 'D'));
    EXPECT_TRUE (assign ("b", 'D'));  // moves
    EXPECT_EQ (with ('D'), Ids { "b" });
    EXPECT_TRUE (m.getUndoManager().undo());
    EXPECT_EQ (with ('D'), Ids { "a" });
    EXPECT_TRUE (m.getUndoManager().redo());

    RigModel loaded;
    ASSERT_TRUE (RigModel::fromJsonString (m.toJsonString(), loaded).wasOk());
    EXPECT_EQ (focuskeys::blocksWith (loaded.getTree(), 'D'), Ids { "b" });

    // A digit survives the file as text
    EXPECT_TRUE (assign ("a", '7'));
    ASSERT_TRUE (RigModel::fromJsonString (m.toJsonString(), loaded).wasOk());
    EXPECT_EQ (focuskeys::blocksWith (loaded.getTree(), '7'), Ids { "a" });

    // A pasted copy has none
    edits::pasteBlocks (m, edits::copyBlocks (m, { "a", "b" }), 10, 10);
    EXPECT_EQ (with ('D'), Ids { "b" });

    // Taken away: nothing left in the file
    EXPECT_TRUE (assign ({}, 'D'));
    EXPECT_TRUE (assign ("a", 0));
    EXPECT_FALSE (m.toJsonString().contains ("focus_key"));
}

TEST (FocusKeys, NotABindingSetting)
{
    BindingModel m;
    m.addBlock ("t", "Toggle", 0, 0);
    EXPECT_TRUE (focuskeys::assign (m.getTree(), m.getUndoManager(), "t", 'J'));
    BindingModel loaded;
    ASSERT_TRUE (BindingModel::fromJsonString (m.toJsonString(), loaded).wasOk());
    EXPECT_EQ (focuskeys::blocksWith (loaded.getTree(), 'J'), Ids { "t" });
    EXPECT_EQ (BindingDescription::fromModel (loaded).blocks.at (0).settings.values.count ("focus_key"), 0u);
    const auto copies = bedits::pasteBlocks (m, bedits::copyBlocks (m, { "t" }), 10, 10);
    ASSERT_EQ (copies.size(), 1u);
    EXPECT_EQ (focuskeys::blocksWith (m.getTree(), 'J'), Ids { "t" });
}

TEST (FocusKeys, LeftOutOfAnExport)
{
    const auto parent = yup::File::createTempFile ("focuskeys");
    Performance p;
    p.name = "x";
    p.rig.addNode ("a", "Gain");
    focuskeys::assign (p.rig.getTree(), p.rig.getUndoManager(), "a", 'D');
    playerexport::Report report;
    ASSERT_TRUE (playerexport::write (p, {}, parent, yup::Time::getCurrentTime(), report).wasOk());
    Performance loaded;
    ASSERT_TRUE (Performance::loadFromFile (playerexport::candidates (report.folder).at (0), loaded).wasOk());
    EXPECT_TRUE (focuskeys::blocksWith (loaded.rig.getTree(), 'D').empty());
    EXPECT_EQ (focuskeys::blocksWith (p.rig.getTree(), 'D'), Ids { "a" });
    parent.deleteRecursively();
}
