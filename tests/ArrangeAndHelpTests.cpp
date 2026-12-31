// SPDX-License-Identifier: GPL-2.0-or-later
// QA pass B: align / distribute maths, grouped moves (one undo step), and the hover texts for
// binding blocks (settings panel) and every port of every block (canvas tooltips).
#include "engine/visuals/VisualBlocks.h"
#include "engine/bindings/BindingDescriptions.h"
#include "engine/bindings/BindingEdits.h"
#include "engine/graph/Arrange.h"
#include "engine/graph/RigEdits.h"
#include "engine/graph/descriptions/Descriptions.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <regex>

using namespace tubarig;

TEST (Arrange, AlignPicksTheAxisFromTheLayout)
{
    // A loose row: wider than tall, so every box takes the topmost y
    const std::vector<arrange::Box> row { { 0, 30, 40, 20 }, { 100, 10, 60, 20 }, { 220, 25, 30, 20 } };
    const auto r = arrange::align (row);
    for (std::size_t i = 0; i < row.size(); ++i)
    {
        EXPECT_EQ (r[i].x, row[i].x);
        EXPECT_EQ (r[i].y, 10.0f);
    }

    // A loose column: taller than wide, so every box takes the leftmost x
    const std::vector<arrange::Box> column { { 12, 0, 40, 20 }, { 5, 80, 90, 20 }, { 20, 170, 30, 20 } };
    const auto c = arrange::align (column);
    for (std::size_t i = 0; i < column.size(); ++i)
    {
        EXPECT_EQ (c[i].x, 5.0f);
        EXPECT_EQ (c[i].y, column[i].y);
    }

    // One box: nothing to do
    EXPECT_EQ (arrange::align ({ { 3, 4, 5, 6 } })[0], (arrange::Pos { 3, 4 }));
}

TEST (Arrange, DistributeEvensTheGapsBetweenEdges)
{
    // Different widths, given out of order: the outer boxes stay, the gaps become equal
    const std::vector<arrange::Box> boxes { { 300, 0, 50, 20 }, { 0, 5, 40, 20 }, { 70, 9, 100, 20 }, { 160, 3, 20, 20 } };
    const auto p = arrange::distribute (boxes, true);
    EXPECT_EQ (p[1].x, 0.0f);    // leftmost stays
    EXPECT_EQ (p[0].x, 300.0f);  // rightmost stays
    // Total span 350, widths 210: three gaps of 140 / 3
    const float gap = 140.0f / 3.0f;
    EXPECT_EQ (p[2].x, std::round (40.0f + gap));
    EXPECT_EQ (p[3].x, std::round (40.0f + gap + 100.0f + gap));
    for (std::size_t i = 0; i < boxes.size(); ++i)
        EXPECT_EQ (p[i].y, boxes[i].y);  // the other axis is untouched

    // Vertically the same, on y and heights
    const std::vector<arrange::Box> col { { 0, 0, 20, 20 }, { 5, 30, 20, 40 }, { 9, 200, 20, 20 } };
    const auto v = arrange::distribute (col, false);
    EXPECT_EQ (v[0].y, 0.0f);
    EXPECT_EQ (v[2].y, 200.0f);
    EXPECT_EQ (v[1].y, std::round (20.0f + (220.0f - 80.0f) / 2.0f));
    EXPECT_EQ (v[1].x, 5.0f);

    // Fewer than three: unchanged
    const std::vector<arrange::Box> two { { 0, 0, 10, 10 }, { 50, 0, 10, 10 } };
    EXPECT_EQ (arrange::distribute (two, true)[1], (arrange::Pos { 50, 0 }));
}

TEST (Arrange, DistributeLeftEdgesIgnoresWidths)
{
    // Out of order, and the widest box isn't the one with the rightmost left edge
    const std::vector<arrange::Box> boxes { { 300, 0, 20, 20 }, { 10, 5, 40, 20 }, { 250, 9, 400, 20 }, { 30, 3, 90, 20 } };
    const auto p = arrange::distributeLeftEdges (boxes);
    EXPECT_EQ (p[1].x, 10.0f);   // the outer left edges stay
    EXPECT_EQ (p[0].x, 300.0f);
    EXPECT_EQ (p[3].x, std::round (10.0f + 290.0f / 3.0f));
    EXPECT_EQ (p[2].x, std::round (10.0f + 580.0f / 3.0f));
    for (std::size_t i = 0; i < boxes.size(); ++i)
        EXPECT_EQ (p[i].y, boxes[i].y);

    const std::vector<arrange::Box> two { { 0, 0, 10, 10 }, { 50, 0, 10, 10 } };
    EXPECT_EQ (arrange::distributeLeftEdges (two)[1], (arrange::Pos { 50, 0 }));
}

TEST (Arrange, MoveBlocksIsOneUndoStep)
{
    RigModel rig;
    const auto a = edits::addBlock (rig, "Gain", {}, 0.0f, 0.0f);
    const auto b = edits::addBlock (rig, "Gain", {}, 50.0f, 40.0f);
    const auto c = edits::addBlock (rig, "Gain", {}, 90.0f, 70.0f);
    const auto before = rig.toJsonString();
    edits::moveBlocks (rig, { { a, { 10.0f, 10.0f } }, { b, { 20.0f, 10.0f } }, { c, { 30.0f, 10.0f } } });
    const auto after = rig.toJsonString();
    EXPECT_NE (before, after);
    ASSERT_TRUE (rig.getUndoManager().undo());
    EXPECT_EQ (rig.toJsonString(), before);
    ASSERT_TRUE (rig.getUndoManager().redo());
    EXPECT_EQ (rig.toJsonString(), after);

    BindingModel bindings;
    const auto x = bedits::addBlock (bindings, "Button", 0.0f, 0.0f);
    const auto y = bedits::addBlock (bindings, "Toggle", 50.0f, 40.0f);
    const auto bBefore = bindings.toJsonString();
    bedits::moveBlocks (bindings, { { x, { 5.0f, 5.0f } }, { y, { 5.0f, 60.0f } } });
    EXPECT_NE (bindings.toJsonString(), bBefore);
    ASSERT_TRUE (bindings.getUndoManager().undo());
    EXPECT_EQ (bindings.toJsonString(), bBefore);
}

namespace
{
bool isAscii (const std::string& s)
{
    return std::all_of (s.begin(), s.end(), [] (char ch) { return static_cast<unsigned char> (ch) < 128; });
}
} // namespace

TEST (BindingDescriptions, EveryBlockSettingAndPortIsDescribed)
{
    // The settings panel's hover help and the canvas tooltips: every block, setting, inlet and
    // outlet has a text that fits the panel, in ASCII
    auto all = BindingRegistry::entries();
    for (const auto& e : VisualRegistry::entries())  // the Visuals canvas's
        if (canvasOf (e.type) == BlockCanvas::visuals)
            all.push_back (e);
    for (const auto& e : all)
    {
        const auto* info = bedits::infoForType (e.type);
        ASSERT_NE (info, nullptr);
        const std::string type = e.type;
        const auto about = bdescriptions::about (type);
        EXPECT_FALSE (about.empty()) << type << ": no description";
        EXPECT_LE (about.size(), 300u) << type;
        EXPECT_TRUE (isAscii (about)) << type;
        for (const auto& s : info->settings)
        {
            const auto t = bdescriptions::settingText (type, s.key);
            EXPECT_FALSE (t.empty()) << type << ": setting " << s.key << " has no description";
            EXPECT_LE (t.size(), 240u) << type << "." << s.key;
            EXPECT_TRUE (isAscii (t)) << type << "." << s.key;
        }
        for (const auto* ports : { &info->inputs, &info->outputs })
            for (const auto& p : *ports)
            {
                const auto t = bdescriptions::portText (type, ports == &info->inputs, p.name);
                EXPECT_FALSE (t.empty()) << type << ": port " << p.name << " has no description";
                EXPECT_LE (t.size(), 240u) << type << "." << p.name;
                EXPECT_TRUE (isAscii (t)) << type << "." << p.name;
            }
    }

    // Every text names a registered block and one of its settings or ports, so none goes stale
    for (const auto& b : bdescriptions::all())
    {
        const auto* info = bedits::infoForType (b.type);
        ASSERT_NE (info, nullptr) << "descriptions name an unknown binding block: " << b.type;
        for (const auto& t : b.texts)
        {
            const std::string id = t.id;
            bool known = false;
            if (id.rfind ("in:", 0) == 0)
                known = std::any_of (info->inputs.begin(), info->inputs.end(), [&] (const BindingPort& p) { return id.substr (3) == p.name; });
            else if (id.rfind ("out:", 0) == 0)
                known = std::any_of (info->outputs.begin(), info->outputs.end(), [&] (const BindingPort& p) { return id.substr (4) == p.name; });
            else
                known = std::any_of (info->settings.begin(), info->settings.end(), [&] (const SettingSpec& s) { return id == s.key; });
            EXPECT_TRUE (known) << b.type << ": describes an unknown setting or port " << id;
        }
    }
}

namespace
{
/** Every `"name" (in3)`, `"name" inlet (in3)` or `"name", out2` in a text must be that port of the block:
    ports count from 1 for people. Returns how many it found. */
int checkPortNumbers (const std::string& text, const std::vector<std::string>& ins, const std::vector<std::string>& outs, const std::string& where)
{
    static const std::regex numbered ("\"([^\"]+)\"(?: inlet| outlet)?,? \\(?(in|out)([0-9]+)\\b");
    int found = 0;
    for (std::sregex_iterator it (text.begin(), text.end(), numbered), end; it != end; ++it, ++found)
    {
        const auto& names = (*it)[2] == "in" ? ins : outs;
        const auto n = static_cast<std::size_t> (std::stoi ((*it)[3]));
        EXPECT_TRUE (n >= 1 && n <= names.size() && names[n - 1] == (*it)[1]) << where << ": " << it->str() << " in: " << text;
    }
    // Nothing numbered slips past the pattern above
    static const std::regex any ("\\b(in|out)[0-9]+(?=[,)])");
    EXPECT_EQ (found, std::distance (std::sregex_iterator (text.begin(), text.end(), any), std::sregex_iterator())) << where << ": " << text;
    return found;
}
} // namespace

TEST (Descriptions, PortNumbersCountFromOneAndAreRight)
{
    int found = 0;
    for (const auto& b : bdescriptions::all())
    {
        const auto* info = bedits::infoForType (b.type);
        ASSERT_NE (info, nullptr);
        std::vector<std::string> ins, outs;
        for (const auto& p : info->inputs) ins.push_back (p.name);
        for (const auto& p : info->outputs) outs.push_back (p.name);
        found += checkPortNumbers (b.about, ins, outs, b.type);
        for (const auto& t : b.texts)
            found += checkPortNumbers (t.text, ins, outs, std::string (b.type) + "." + t.id);
    }
    EXPECT_GT (found, 40);

    found = 0;
    for (const auto& e : blockCatalog())
    {
        const auto where = e.type + " " + e.variant;
        const std::vector<std::string> ins (e.inputNames.begin(), e.inputNames.end()), outs (e.outputNames.begin(), e.outputNames.end());
        found += checkPortNumbers (e.description, ins, outs, where);
        for (const auto& s : e.params)
            found += checkPortNumbers (descriptions::paramText (e.type, e.variant, s.id, nullptr), ins, outs, where + "." + s.id);
        for (const auto* list : { &e.inputHelp, &e.outputHelp })
            for (const auto& t : *list)
                found += checkPortNumbers (t, ins, outs, where);
    }
    EXPECT_GT (found, 40);
}

TEST (Catalog, EveryPortHasATooltip)
{
    for (const auto& e : blockCatalog())
    {
        const auto name = e.type + " " + e.variant;
        ASSERT_EQ (e.inputHelp.size(), static_cast<std::size_t> (e.numInputs)) << name;
        ASSERT_EQ (e.outputHelp.size(), static_cast<std::size_t> (e.numOutputs)) << name;
        ASSERT_EQ (e.inputNames.size(), static_cast<std::size_t> (e.numInputs)) << name;
        for (const auto* list : { &e.inputHelp, &e.outputHelp })
            for (const auto& t : *list)
            {
                EXPECT_FALSE (t.empty()) << name;
                EXPECT_LE (t.size(), 240u) << name << ": " << t;
                EXPECT_TRUE (isAscii (t)) << name << ": " << t;
            }
    }

    // The port table names real blocks and ports (in some variant, for a shared entry)
    for (const auto& d : descriptions::portEntries())
    {
        std::vector<const CatalogEntry*> matches;
        for (const auto& e : blockCatalog())
            if (e.type == d.type && (std::string (d.variant).empty() || e.variant == d.variant))
                matches.push_back (&e);
        ASSERT_FALSE (matches.empty()) << "port texts name an unknown block: " << d.type;
        for (const auto& p : d.params)
        {
            const std::string id = p.id;
            const bool input = id.rfind ("in:", 0) == 0;
            ASSERT_TRUE (input || id.rfind ("out:", 0) == 0) << d.type << ": " << id;
            const auto port = id.substr (input ? 3 : 4);
            const bool known = std::any_of (matches.begin(), matches.end(), [&] (const CatalogEntry* e)
            {
                const auto& names = input ? e->inputNames : e->outputNames;
                return std::find (names.begin(), names.end(), port) != names.end();
            });
            EXPECT_TRUE (known) << d.type << ": describes an unknown port " << id;
        }
    }

    // A specific text wins over the generic one
    const auto* gain = findCatalogEntry ("Gain", "");
    ASSERT_NE (gain, nullptr);
    EXPECT_NE (gain->inputHelp[1].find ("tremolo"), std::string::npos);
    const auto* stutter = findCatalogEntry ("Stutter", "");
    ASSERT_NE (stutter, nullptr);
    EXPECT_NE (stutter->outputHelp[0].find ("Gated"), std::string::npos);  // the dry outlet (port 0)
    // Every dry/wet block says which outlet is the dry (left) and which the wet (right)
    for (const auto& e : blockCatalog())
        if (e.dryWet)
        {
            EXPECT_NE (e.outputHelp[0].find ("Dry (left)"), std::string::npos) << e.type << " " << e.variant;
            EXPECT_NE (e.outputHelp[1].find (e.numOutputs > 2 ? "Wet (second)" : "Wet (right)"), std::string::npos) << e.type << " " << e.variant;
        }
}
