// SPDX-License-Identifier: GPL-2.0-or-later
#include "engine/graph/RigEdits.h"

#include <gtest/gtest.h>

using namespace tubarig;

namespace
{
std::string cordList (const RigModel& m)
{
    std::string s;
    for (const auto& c : edits::cords (m))
        s += c.getProperty (ids::from).toString().toStdString() + ">" + c.getProperty (ids::to).toString().toStdString() + " ";
    return s;
}

int cordIndex (const RigModel& m, const char* from, const char* to)
{
    const auto all = edits::cords (m);
    for (std::size_t i = 0; i < all.size(); ++i)
        if (all[i].getProperty (ids::from).toString() == from && all[i].getProperty (ids::to).toString() == to)
            return static_cast<int> (i);
    return -1;
}
} // namespace

TEST (RigEdits, EditorOperations)
{
    RigModel m;
    EXPECT_EQ (edits::addBlock (m, "Input", {}, 0, 0), "input");
    EXPECT_EQ (edits::addBlock (m, "Output", {}, 0, 200), "output");
    EXPECT_TRUE (edits::connect (m, "input", 0, "output", 0));
    EXPECT_FALSE (edits::connect (m, "input", 0, "output", 0));  // already there
    EXPECT_FALSE (edits::connect (m, "output", 0, "input", 0));  // Output has no outlet
    EXPECT_EQ (edits::addBlock (m, "Nope", {}, 0, 0), "");

    // Palette drop on a cord: add + insert
    const auto d = edits::addBlock (m, "Delay", {}, 0, 100);
    EXPECT_TRUE (edits::insertOnCord (m, d, cordIndex (m, "input", "output")));
    EXPECT_EQ (cordList (m), "input>delay delay>output ");
    EXPECT_FALSE (edits::insertOnCord (m, d, 0));  // already wired

    const auto r = edits::addBlock (m, "Reverb", {}, 0, 150);
    EXPECT_EQ (r, "reverb");
    EXPECT_EQ (m.findNode ("reverb").getProperty (ids::variant).toString(), "Plate");  // first variant
    EXPECT_TRUE (edits::insertOnCord (m, r, cordIndex (m, "delay", "output")));
    EXPECT_FALSE (edits::connect (m, "reverb", 0, "delay", 0));  // would loop
    EXPECT_TRUE (edits::connect (m, "input", 0, "reverb", 0));   // parallel send

    edits::setVariant (m, r, "Freeverb");
    EXPECT_EQ (m.findNode ("reverb").getProperty (ids::variant).toString(), "Freeverb");
    edits::setVariant (m, r, "Nope");
    EXPECT_EQ (m.findNode ("reverb").getProperty (ids::variant).toString(), "Freeverb");

    // Deleting a chain of two closes the gap once, without duplicating the parallel send
    edits::deleteBlocks (m, { "delay", "reverb" });
    EXPECT_EQ (cordList (m), "input>output ");
    EXPECT_FALSE (m.findNode ("delay").isValid());
    EXPECT_EQ (edits::uniqueId (m, "Delay"), "delay");

    edits::addBlock (m, "Gain", {}, 0, 0);
    EXPECT_EQ (edits::uniqueId (m, "Gain"), "gain2");
    EXPECT_TRUE (m.validate().wasOk());
}
