// SPDX-License-Identifier: GPL-2.0-or-later
#include "engine/bindings/BindingEdits.h"
#include "engine/graph/LayoutModels.h"
#include "engine/graph/RigDescription.h"
#include "engine/graph/RigEdits.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <functional>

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
    EXPECT_EQ (cordList (m), "input>delay delay>output delay>output ");  // its dry and its wet
    EXPECT_FALSE (edits::insertOnCord (m, d, 0));  // already wired

    const auto r = edits::addBlock (m, "Reverb", {}, 0, 150);
    EXPECT_EQ (r, "reverb");
    EXPECT_EQ (m.findNode ("reverb").getProperty (ids::variant).toString(), "Plate");  // first variant
    EXPECT_TRUE (edits::insertOnCord (m, r, cordIndex (m, "delay", "output")));
    EXPECT_FALSE (edits::canWire (m, "reverb", 0, "delay", 0));  // the editor's red port agrees
    EXPECT_TRUE (edits::canWire (m, "input", 0, "reverb", 0));
    EXPECT_FALSE (edits::connect (m, "reverb", 0, "delay", 0));  // would loop
    EXPECT_TRUE (edits::connect (m, "input", 0, "reverb", 0));   // parallel send

    // A variant change keeps the values of the same role, written into the rig (Plate's own
    // defaults too, where Freeverb's differ), in one undo step
    const auto valueOf = [&] (const char* id)
    {
        for (const auto& n : RigDescription::fromModel (m).nodes)
            for (const auto& [param, v] : n.params)
                if (n.id == "reverb" && param == id)
                    return v;
        return -1.0f;
    };
    edits::setParam (m, r, "decay_s", 0.8f);
    edits::setVariant (m, r, "Velvet");
    EXPECT_FLOAT_EQ (valueOf ("decay_s"), 0.8f);
    EXPECT_FLOAT_EQ (valueOf ("predelay_ms"), 20.0f);  // Plate's default; Velvet's is 10
    EXPECT_FLOAT_EQ (valueOf ("mix"), -1.0f);          // the same default: not written
    EXPECT_TRUE (m.getUndoManager().undo());
    EXPECT_EQ (m.findNode ("reverb").getProperty (ids::variant).toString(), "Plate");
    EXPECT_FLOAT_EQ (valueOf ("predelay_ms"), -1.0f);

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

    // The inspector lists params from the catalog: block-specific ones, then the common three
    const auto* delay = findCatalogEntry ("Delay", {});
    ASSERT_NE (delay, nullptr);
    ASSERT_GT (delay->params.size(), 3u);
    EXPECT_TRUE (std::any_of (delay->params.begin(), delay->params.end(), [] (const ParamSpec& p) { return std::string (p.id) == "feedback"; }));
    EXPECT_EQ (std::string (delay->params.back().id), "bypass");
}

// Step 4b gate: undo and redo of every edit type restore the rig exactly
TEST (RigEdits, UndoRedoEveryEditType)
{
    RigModel m;
    ASSERT_TRUE (RigModel::loadFromFile (yup::File (TUBARIG_FIXTURES_DIR).getChildFile ("rigs/full_chain.tubarig.json"), m).wasOk());
    m.getUndoManager().clear();
    edits::Clip clip;

    const std::vector<std::pair<const char*, std::function<void()>>> ops {
        { "add", [&] { edits::addBlock (m, "Gain", {}, 300, 40); } },
        { "insert on cord", [&] { EXPECT_TRUE (edits::insertOnCord (m, "gain2", cordIndex (m, "reverb", "out"))); } },
        { "connect", [&] { EXPECT_TRUE (edits::connect (m, "in", 0, "reverb", 0)); } },
        { "disconnect", [&] { edits::disconnect (m, cordIndex (m, "in", "reverb")); } },
        { "variant", [&] { edits::setVariant (m, "drive", "Tape"); } },
        { "move", [&] { edits::moveBlock (m, "eq", 120, 90); } },
        { "param (new)", [&] { edits::setParam (m, "gain", "trim_out", -6.0f); } },
        { "param (existing)", [&] { edits::setParam (m, "delay", "feedback", 70.0f); } },
        { "bypass", [&] { edits::setParam (m, "reverb", "bypass", 1.0f); } },
        { "delete (gap closing)", [&] { edits::deleteBlocks (m, { "delay", "gain2" }); } },
        { "paste", [&] { clip = edits::copyBlocks (m, { "eq", "drive" }); EXPECT_EQ (edits::pasteBlocks (m, clip, 200, 0).size(), 2u); } },
    };

    for (const auto& [name, op] : ops)
    {
        SCOPED_TRACE (name);
        const auto before = m.toJsonString();
        op();
        const auto after = m.toJsonString();
        ASSERT_NE (before, after);
        ASSERT_TRUE (m.getUndoManager().undo());
        EXPECT_EQ (m.toJsonString(), before);
        ASSERT_TRUE (m.getUndoManager().redo());
        EXPECT_EQ (m.toJsonString(), after);
        EXPECT_TRUE (m.validate().wasOk());
    }

    // ...and the whole history unwinds to the loaded rig
    const auto loaded = [] { RigModel f; RigModel::loadFromFile (yup::File (TUBARIG_FIXTURES_DIR).getChildFile ("rigs/full_chain.tubarig.json"), f); return f.toJsonString(); }();
    while (m.getUndoManager().canUndo())
        m.getUndoManager().undo();
    EXPECT_EQ (m.toJsonString(), loaded);
}

TEST (RigEdits, CopyPaste)
{
    RigModel m;
    edits::addBlock (m, "EQ", {}, 0, 0);
    edits::addBlock (m, "Delay", {}, 0, 50);
    edits::connect (m, "eq", 0, "delay", 0);
    edits::setParam (m, "delay", "time_ms", 250.0f);
    const auto pasted = edits::pasteBlocks (m, edits::copyBlocks (m, { "eq", "delay" }), 100, 0);
    ASSERT_EQ (pasted, (std::vector<std::string> { "eq2", "delay2" }));
    EXPECT_EQ (cordList (m), "eq>delay eq2>delay2 ");
    EXPECT_DOUBLE_EQ (static_cast<double> (m.findNode ("delay2").getProperty (ids::x)), 100.0);
    EXPECT_EQ (m.findNode ("delay2").getNumChildren(), 1);  // the time_ms param came along
}

TEST (RigEdits, ShiftDragExtractAndDropChecks)
{
    RigModel m;
    edits::addBlock (m, "Input", {}, 0, 0);
    edits::addBlock (m, "Output", {}, 0, 200);
    ASSERT_TRUE (edits::connect (m, "input", 0, "output", 0));
    const auto d = edits::addBlock (m, "Delay", {}, 0, 100);
    EXPECT_FALSE (edits::canExtract (m, d));  // no cords
    EXPECT_TRUE (edits::canInsertOnCord (m, d, 0));
    EXPECT_TRUE (edits::canInsertTypeOnCord (m, "Reverb", 0));
    EXPECT_FALSE (edits::canInsertTypeOnCord (m, "Output", 0));  // no outlet: the cord lights red
    ASSERT_TRUE (edits::insertOnCord (m, d, 0));
    EXPECT_FALSE (edits::canInsertOnCord (m, d, 0));  // wired already
    ASSERT_TRUE (edits::connect (m, "input", 0, "output", 0));  // a parallel dry path too

    const auto before = m.toJsonString();
    EXPECT_TRUE (edits::canExtract (m, d));
    ASSERT_TRUE (edits::extractBlock (m, d));
    EXPECT_EQ (cordList (m), "input>output ");  // joined, and no duplicate of the dry cord
    EXPECT_FALSE (edits::extractBlock (m, d));   // nothing left to pull out of
    ASSERT_TRUE (m.getUndoManager().undo());     // one undo step
    EXPECT_EQ (m.toJsonString(), before);
}

// A box dropped on several cords goes into all it can: their sources mix into its inlet, its
// outlet feeds every target; cords that would loop with the others are left (lit red).
TEST (RigEdits, InsertOnSeveralCords)
{
    RigModel m;
    for (const char* t : { "Input", "Gain", "EQ", "Output" })
        edits::addBlock (m, t, {}, 0, 0);
    ASSERT_TRUE (edits::connect (m, "input", 0, "gain", 0));
    ASSERT_TRUE (edits::connect (m, "gain", 0, "output", 0));
    ASSERT_TRUE (edits::connect (m, "input", 0, "eq", 0));
    ASSERT_TRUE (edits::connect (m, "eq", 0, "output", 0));
    const auto r = edits::addBlock (m, "Reverb", {}, 0, 0);

    // Two parallel cords into the same target: both
    const std::vector<int> both { cordIndex (m, "gain", "output"), cordIndex (m, "eq", "output") };
    EXPECT_EQ (edits::insertableCords (m, r, both), both);
    EXPECT_EQ (edits::insertableCordsForType (m, "Delay", both), both);
    // Two cords in series: only the first (the second would loop through the box)
    const std::vector<int> series { cordIndex (m, "input", "gain"), cordIndex (m, "gain", "output") };
    EXPECT_EQ (edits::insertableCords (m, r, series), std::vector<int> { series[0] });
    EXPECT_FALSE (edits::insertOnCords (m, r, series));
    EXPECT_EQ (edits::insertableCordsForType (m, "Output", both), std::vector<int> {});  // no outlet

    const auto before = m.toJsonString();
    ASSERT_TRUE (edits::insertOnCords (m, r, both));
    EXPECT_EQ (cordList (m), "input>gain input>eq gain>reverb reverb>output eq>reverb ");
    EXPECT_TRUE (edits::insertableCords (m, r, { 0 }).empty());  // wired now
    ASSERT_TRUE (m.getUndoManager().undo());  // one undo step
    EXPECT_EQ (m.toJsonString(), before);

    // A dry/wet block sends both outlets to every target, once each
    const auto d = edits::addBlock (m, "Delay", {}, 0, 0);
    ASSERT_TRUE (edits::insertOnCords (m, d, { cordIndex (m, "gain", "output"), cordIndex (m, "eq", "output") }));
    int toOutput = 0;
    for (const auto& c : edits::cords (m))
        toOutput += c.getProperty (ids::from).toString() == "delay" && c.getProperty (ids::to).toString() == "output" ? 1 : 0;
    EXPECT_EQ (toOutput, 2);
}

TEST (RigEdits, BlockNamesAreOnlyLabels)
{
    RigModel m;
    const auto a = edits::addBlock (m, "Delay", "JB", 0, 0), b = edits::addBlock (m, "Delay", "JB", 0, 60);
    ASSERT_TRUE (edits::connect (m, a, 0, b, 0));
    EXPECT_EQ (edits::nameOf (m, b), "");
    EXPECT_EQ (edits::spokenName (m, b), b);
    EXPECT_EQ (edits::spokenName (m, "gone"), "gone");

    EXPECT_TRUE (edits::setName (m, b, "  Drum\n"));
    EXPECT_FALSE (edits::setName (m, b, "Drum"));  // unchanged: no undo step
    EXPECT_FALSE (edits::setName (m, "gone", "Drum"));
    EXPECT_EQ (edits::nameOf (m, b), "Drum");
    EXPECT_EQ (edits::spokenName (m, b), "Drum Delay");
    EXPECT_EQ (edits::cords (m).size(), 1u);  // the id and its cords stay
    EXPECT_EQ (layout::rigLabel (m.findNode (yup::String (b))), "Drum Delay JB");

    // A Target says which block, what it is and the param
    BindingModel bindings;
    const auto t = bedits::addBlock (bindings, "Target", 0, 0);
    bedits::set (bindings, t, "node", yup::String (b));
    bedits::set (bindings, t, "param", "feedback");
    const auto target = bindings.findBlock (yup::String (t));
    EXPECT_EQ (bedits::summary (target, &m), "Drum Delay.feedback");
    EXPECT_EQ (bedits::summary (target), b + ".feedback");
    EXPECT_GT (layout::bindingGraph (bindings, &m).nodes[0].w, layout::bindingGraph (bindings).nodes[0].w);

    // A name that says the type isn't doubled
    EXPECT_TRUE (edits::setName (m, a, "solo delay"));
    EXPECT_EQ (edits::spokenName (m, a), "solo delay");
    EXPECT_EQ (layout::rigLabel (m.findNode (yup::String (a))), "solo delay JB");

    // Kept by a variant change, a copy and a file; too long is cut; undo and "" take it off
    edits::setVariant (m, b, "Digital");
    EXPECT_EQ (edits::nameOf (m, b), "Drum");
    const auto pasted = edits::pasteBlocks (m, edits::copyBlocks (m, { b }), 20, 20);
    ASSERT_EQ (pasted.size(), 1u);
    EXPECT_EQ (edits::nameOf (m, pasted[0]), "Drum");
    RigModel loaded;
    ASSERT_TRUE (RigModel::fromJsonString (m.toJsonString(), loaded).wasOk());
    EXPECT_EQ (edits::nameOf (loaded, b), "Drum");
    EXPECT_TRUE (edits::setName (m, b, std::string (100, 'x')));
    EXPECT_EQ (edits::nameOf (m, b).size(), static_cast<std::size_t> (edits::maxNameLength));
    EXPECT_TRUE (m.getUndoManager().undo());
    EXPECT_EQ (edits::nameOf (m, b), "Drum");
    EXPECT_TRUE (edits::setName (m, b, ""));
    EXPECT_FALSE (m.findNode (yup::String (b)).hasProperty (ids::name));

    // Letters outside ASCII count once in the box's width
    edits::setName (m, a, "abc");
    const auto plain = layout::rigGraph (m).nodes[0].w;
    edits::setName (m, a, "\xc3\xa9\xc3\xa9\xc3\xa9");
    EXPECT_EQ (layout::rigGraph (m).nodes[0].w, plain);
}

// A faded cord only looks different: saved, undone, pasted, and kept through insert and extract
TEST (RigEdits, FadedCords)
{
    RigModel m;
    m.addNode ("in", "Input");
    m.addNode ("g", "Gain");
    m.addNode ("out", "Output");
    m.connect ("in", 0, "g", 0);
    m.connect ("g", 0, "out", 0);
    const auto faded = [&m] (const char* from, const char* to)
    {
        for (const auto& c : edits::cords (m))
            if (c.getProperty (ids::from).toString() == from && c.getProperty (ids::to).toString() == to)
                return edits::isFaded (c);
        ADD_FAILURE() << "no cord " << from << " -> " << to;
        return false;
    };

    edits::setFaded (m, 1, true);
    EXPECT_FALSE (faded ("in", "g"));
    EXPECT_TRUE (faded ("g", "out"));
    RigModel loaded;
    ASSERT_TRUE (RigModel::fromJsonString (m.toJsonString(), loaded).wasOk());
    EXPECT_FALSE (edits::isFaded (edits::cords (loaded)[0]));
    EXPECT_TRUE (edits::isFaded (edits::cords (loaded)[1]));

    // One undo step each way; off writes nothing
    EXPECT_TRUE (m.getUndoManager().undo());
    EXPECT_FALSE (faded ("g", "out"));
    EXPECT_TRUE (m.getUndoManager().redo());
    EXPECT_TRUE (faded ("g", "out"));
    edits::setFaded (m, 1, false);
    EXPECT_EQ (m.toJsonString().indexOf ("faded"), -1);
    edits::setFaded (m, 1, true);

    // Inserted on: both halves; taken out again: one faded cord; undo restores
    const auto x = edits::addBlock (m, "Gain", {}, 0, 0);
    ASSERT_TRUE (edits::insertOnCord (m, x, 1));
    EXPECT_TRUE (faded ("g", x.c_str()));
    EXPECT_TRUE (faded (x.c_str(), "out"));
    ASSERT_TRUE (edits::extractBlock (m, x));
    EXPECT_TRUE (faded ("g", "out"));
    EXPECT_FALSE (faded ("in", "g"));
    EXPECT_TRUE (m.getUndoManager().undo());
    EXPECT_TRUE (faded ("g", x.c_str()));

    // Deleting a block between a plain and a faded cord leaves a plain one
    edits::deleteBlocks (m, { "g" });
    EXPECT_FALSE (faded ("in", x.c_str()));

    // Paste keeps it
    const auto pasted = edits::pasteBlocks (m, edits::copyBlocks (m, { x, "out" }), 10, 10);
    ASSERT_EQ (pasted.size(), 2u);
    EXPECT_TRUE (edits::isFaded (edits::cords (m).back()));
}
