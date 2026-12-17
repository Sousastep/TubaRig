// SPDX-License-Identifier: GPL-2.0-or-later
// The tidy layout (PLAN_AI_CONTROL.md §6, 11e-1): engine/graph/Layout and its model adapters.
#include "engine/graph/Layout.h"
#include "engine/graph/LayoutModels.h"
#include "engine/presets/Performance.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <random>
#include <string>
#include <vector>

using namespace tubarig;
using namespace tubarig::layout;

namespace
{
std::vector<Point> positionsOf (const Graph& g)
{
    std::vector<Point> p;
    for (const auto& n : g.nodes)
        p.push_back ({ n.x, n.y });
    return p;
}

Graph withPositions (Graph g, const std::vector<Point>& at)
{
    for (std::size_t i = 0; i < g.nodes.size(); ++i)
        g.nodes[i].x = at[i].x, g.nodes[i].y = at[i].y;
    return g;
}

int find (const Graph& g, const std::string& id)
{
    for (std::size_t i = 0; i < g.nodes.size(); ++i)
        if (g.nodes[i].id == id)
            return static_cast<int> (i);
    return -1;
}

/** Whether a side node can reach a non-side one through side nodes (else it's laid out in the
    rows, as Layout.cpp does). */
bool sideReachesMain (const Graph& g, int start)
{
    std::vector<int> stack { start };
    std::vector<bool> seen (g.nodes.size(), false);
    seen[static_cast<std::size_t> (start)] = true;
    while (! stack.empty())
    {
        const int n = stack.back();
        stack.pop_back();
        for (const auto& e : g.edges)
            if (e.from == n && ! seen[static_cast<std::size_t> (e.to)])
            {
                if (! g.nodes[static_cast<std::size_t> (e.to)].side)
                    return true;
                seen[static_cast<std::size_t> (e.to)] = true;
                stack.push_back (e.to);
            }
    }
    return false;
}

/** The checks every tidy layout must pass. */
void expectTidy (const Graph& g, const std::vector<Point>& at, const std::string& what)
{
    ASSERT_EQ (at.size(), g.nodes.size()) << what;
    EXPECT_EQ (overlaps (g, at, 1.0f), 0) << what;
    for (const auto& e : g.edges)
    {
        const auto &from = g.nodes[static_cast<std::size_t> (e.from)], &to = g.nodes[static_cast<std::size_t> (e.to)];
        const bool fromSide = from.side && sideReachesMain (g, e.from), toSide = to.side && sideReachesMain (g, e.to);
        if (! fromSide && ! toSide)  // cords between blocks in the rows run downward
            EXPECT_GT (at[static_cast<std::size_t> (e.to)].y, at[static_cast<std::size_t> (e.from)].y)
                << what << ": " << from.id << " -> " << to.id;
    }
    for (std::size_t i = 0; i < at.size(); ++i)
    {
        EXPECT_EQ (at[i].x, std::round (at[i].x)) << what;
        EXPECT_EQ (at[i].y, std::round (at[i].y)) << what;
    }
}

struct Named
{
    std::string name;
    Graph graph;
};

std::vector<Named> everyRigAndBindingSet()
{
    std::vector<Named> all;
    const yup::File fixtures (TUBARIG_FIXTURES_DIR);
    for (const auto& f : fixtures.getChildFile ("rigs").findChildFiles (yup::File::findFiles, false, "*.tubarig.json"))
    {
        RigModel m;
        EXPECT_TRUE (RigModel::loadFromFile (f, m).wasOk()) << f.getFileName();
        all.push_back ({ f.getFileName().toStdString(), rigGraph (m) });
    }
    for (const auto& f : fixtures.getChildFile ("bindings").findChildFiles (yup::File::findFiles, false, "*.tubabind.json"))
    {
        BindingModel m;
        EXPECT_TRUE (BindingModel::loadFromFile (f, m).wasOk()) << f.getFileName();
        all.push_back ({ f.getFileName().toStdString(), bindingGraph (m) });
    }
    for (const auto& f : yup::File (TUBARIG_FACTORY_DIR).findChildFiles (yup::File::findFiles, false, "*.tubaperf.json"))
    {
        Performance p;
        EXPECT_TRUE (Performance::loadFromFile (f, p).wasOk()) << f.getFileName();
        all.push_back ({ f.getFileName().toStdString() + " rig", rigGraph (p.rig) });
        all.push_back ({ f.getFileName().toStdString() + " bindings", bindingGraph (p.bindings) });
    }
    return all;
}

/** A copy with every box somewhere random in a 1200 x 900 area. */
Graph scrambled (Graph g, unsigned seed)
{
    std::mt19937 rng (seed);
    std::uniform_real_distribution<float> x (0.0f, 1200.0f), y (0.0f, 900.0f);
    for (auto& n : g.nodes)
        n.x = std::round (x (rng)), n.y = std::round (y (rng));
    return g;
}
} // namespace

TEST (Layout, BoxWidthMatchesTheCanvas)
{
    EXPECT_EQ (boxWidth (0, 0, 0), 40.0f);
    EXPECT_EQ (boxWidth (10, 1, 1), std::ceil (10.0f * 12.0f * 0.62f + 16.0f));  // 91
    EXPECT_EQ (boxWidth (1, 6, 2), 90.0f);  // six ports, 15 each
    EXPECT_EQ (portX (100.0f, 90.0f, 0, 3), 104.5f);
    EXPECT_EQ (portX (100.0f, 90.0f, 2, 3), 185.5f);
    EXPECT_EQ (portX (100.0f, 90.0f, 0, 1), 104.5f);

    RigModel m;
    ASSERT_TRUE (RigModel::loadFromFile (yup::File (TUBARIG_FIXTURES_DIR).getChildFile ("rigs/env_window.tubarig.json"), m).wasOk());
    const auto g = rigGraph (m);
    const auto& out = g.nodes[static_cast<std::size_t> (find (g, "out"))];
    EXPECT_EQ (rigLabel (m.findNode ("out")), "Output 1-2");
    EXPECT_EQ (out.w, boxWidth (10, 1, 0));
    EXPECT_EQ (rigLabel (m.findNode ("lpf")), "Filter JB LPF");
    for (const char* id : { "lfo", "win", "env", "modmix" })
        EXPECT_TRUE (g.nodes[static_cast<std::size_t> (find (g, id))].side) << id;
    for (const char* id : { "in", "gate", "drive", "lpf", "fade", "out" })
        EXPECT_FALSE (g.nodes[static_cast<std::size_t> (find (g, id))].side) << id;
}

// Every fixture rig and binding set, and every factory preset's, as saved and scrambled: no
// overlaps, cords in the rows run downward, no more crossings than the scrambled copy, and a
// second tidy changes nothing.
TEST (Layout, TidiesEveryRigAndBindingSet)
{
    const auto all = everyRigAndBindingSet();
    ASSERT_GT (all.size(), 30u);
    int savedCrossings = 0, tidyCrossings = 0;
    for (const auto& [name, graph] : all)
    {
        const auto at = tidy (graph);
        expectTidy (graph, at, name);
        EXPECT_EQ (tidy (withPositions (graph, at)), at) << name << ": tidy twice = once";
        savedCrossings += crossings (graph, positionsOf (graph));
        tidyCrossings += crossings (graph, at);

        for (unsigned seed : { 1u, 2u, 3u })
        {
            const auto mess = scrambled (graph, seed);
            const auto fixedUp = tidy (mess);
            expectTidy (mess, fixedUp, name + " scrambled");
            EXPECT_LE (crossings (mess, fixedUp), crossings (mess, positionsOf (mess))) << name << " scrambled " << seed;
        }
    }
    // Over the saved layouts as a whole, the tidy crosses fewer cords. (Not file by file: a few
    // script-written fixtures stack their boxes 40 units apart, where straight sidechain cords
    // happen not to cross; laid out in rows, 1-3 of them do.)
    EXPECT_LE (tidyCrossings, savedCrossings);
    std::cout << "crossings: saved " << savedCrossings << ", tidy " << tidyCrossings << "\n";
}

// A chain with a modulator chain driving it: the rows run down; the Mod Crossfade sits right of
// the Filter on its row; the LFO and Env Follower above the Mod Crossfade, by its inlets.
TEST (Layout, ModulatorsGoBesideWhatTheyDrive)
{
    Graph g;
    auto add = [&g] (const char* id, int ins, int outs, bool side, float x, float y)
    {
        g.nodes.push_back ({ id, x, y, boxWidth (std::string (id).size(), ins, outs), ins, outs, side, false });
        return static_cast<int> (g.nodes.size() - 1);
    };
    const int in = add ("in", 0, 1, false, 0, 0);
    const int drive = add ("drive", 1, 1, false, 300, 500);
    const int filter = add ("filter", 2, 1, false, 20, 300);
    const int out = add ("out", 1, 0, false, 600, 40);
    const int lfo = add ("lfo", 0, 1, true, 900, 900);
    const int env = add ("env", 1, 1, true, 5, 700);
    const int mix = add ("modmix", 3, 1, true, 400, 100);
    g.edges = { { in, 0, drive, 0 }, { drive, 0, filter, 0 }, { filter, 0, out, 0 }, { lfo, 0, mix, 0 },
                { env, 0, mix, 1 }, { mix, 0, filter, 1 } };
    const auto at = tidy (g);
    expectTidy (g, at, "modulators");
    auto p = [&at] (int n) { return at[static_cast<std::size_t> (n)]; };
    // The main chain is a straight column (main cords vertical)
    EXPECT_EQ (p (drive).x, p (in).x);
    EXPECT_EQ (p (filter).x, p (in).x);
    EXPECT_EQ (p (out).x, p (in).x);
    EXPECT_EQ (p (drive).y, p (in).y + 70.0f);
    EXPECT_EQ (p (out).y, p (filter).y + 70.0f);
    // Mod Crossfade beside the Filter, its sources a row above it, LFO left of the Env Follower
    EXPECT_EQ (p (mix).y, p (filter).y);
    EXPECT_GE (p (mix).x, p (filter).x + g.nodes[static_cast<std::size_t> (filter)].w + 30.0f);
    EXPECT_EQ (p (lfo).y, p (mix).y - 70.0f);
    EXPECT_EQ (p (env).y, p (mix).y - 70.0f);
    EXPECT_LT (p (lfo).x, p (env).x);
}

// Sources join just above their first consumer; parallel branches keep their left-to-right
// order (whichever it was), as nothing is gained by swapping them.
TEST (Layout, SourcesJoinLateAndOrderIsKept)
{
    for (const bool bLeft : { true, false })
    {
        Graph g;
        auto add = [&g] (const char* id, int ins, int outs, float x, float y)
        {
            g.nodes.push_back ({ id, x, y, boxWidth (std::string (id).size(), ins, outs), ins, outs, false, false });
            return static_cast<int> (g.nodes.size() - 1);
        };
        const int a = add ("a", 0, 1, 0, 0);
        const int b = add ("b", 1, 1, bLeft ? 0.0f : 400.0f, 80);
        const int c = add ("c", 1, 1, bLeft ? 400.0f : 0.0f, 80);
        const int d = add ("d", 1, 1, 0, 200);
        const int e = add ("e", 1, 1, 0, 300);
        const int f = add ("f", 1, 0, 0, 400);
        const int click = add ("click", 0, 1, 500, 0);  // a Metronome: mixes in at f
        g.edges = { { a, 0, b, 0 }, { a, 0, c, 0 }, { b, 0, d, 0 }, { c, 0, d, 0 }, { d, 0, e, 0 }, { e, 0, f, 0 }, { click, 0, f, 0 } };
        const auto at = tidy (g);
        expectTidy (g, at, "branches");
        const auto& p = at;
        EXPECT_EQ (p[static_cast<std::size_t> (b)].x < p[static_cast<std::size_t> (c)].x, bLeft);
        EXPECT_EQ (p[static_cast<std::size_t> (click)].y, p[static_cast<std::size_t> (f)].y - 70.0f) << "joins where it mixes in";
        EXPECT_EQ (p[static_cast<std::size_t> (b)].y, p[static_cast<std::size_t> (c)].y);
        EXPECT_EQ (crossings (g, at), 0);
    }
}

// Separate groups: the biggest keeps its top-left, the others follow to its right in their old
// order, wrapping into a new band past the wrap width.
TEST (Layout, GroupsPackFromTheBiggestsCorner)
{
    Graph g;
    auto chain = [&g] (const std::string& name, int length, float x, float y)
    {
        for (int k = 0; k < length; ++k)
        {
            g.nodes.push_back ({ name + std::to_string (k), x, y + 100.0f * static_cast<float> (k), 60.0f, 1, 1, false, false });
            if (k > 0)
                g.edges.push_back ({ static_cast<int> (g.nodes.size()) - 2, 0, static_cast<int> (g.nodes.size()) - 1, 0 });
        }
    };
    chain ("main", 4, -300, -200);
    for (int k = 0; k < 30; ++k)
        chain ("c" + std::to_string (k), 2, 2000.0f - 50.0f * static_cast<float> (k), 0);
    const auto at = tidy (g);
    expectTidy (g, at, "groups");
    EXPECT_EQ (at[0].x, -300.0f);
    EXPECT_EQ (at[0].y, -200.0f);
    // Old left-to-right: c29 (leftmost) first, right after the main group
    const auto c29 = static_cast<std::size_t> (find (g, "c290"));
    EXPECT_EQ (at[c29].x, -300.0f + 60.0f + 60.0f);
    EXPECT_EQ (at[c29].y, -200.0f);
    float widest = 0.0f, lowest = 0.0f;
    for (std::size_t i = 0; i < at.size(); ++i)
        widest = std::max (widest, at[i].x + g.nodes[i].w), lowest = std::max (lowest, at[i].y);
    EXPECT_LE (widest + 300.0f, 1600.0f) << "wrapped";
    EXPECT_GT (lowest, 100.0f) << "a second band";
}

// Fixed boxes stay; a free one is placed from its cords, and what's below it moves down a row
// when there's no room.
TEST (Layout, FreeBoxesArePlacedAmongFixedOnes)
{
    Graph g;
    g.nodes = { { "in", 100, 0, 60, 0, 1, false, true },    { "drive", 100, 70, 60, 1, 1, false, true },
                { "out", 100, 140, 60, 1, 0, false, true }, { "eq", 900, 900, 60, 1, 1, false, false },
                { "lfo", -500, 0, 60, 0, 1, true, false },  { "stray", 0, 0, 60, 1, 1, false, false } };
    g.edges = { { 0, 0, 3, 0 }, { 3, 0, 1, 0 }, { 1, 0, 2, 0 }, { 4, 0, 1, 0 } };  // in -> eq -> drive -> out; lfo -> drive
    Options placeOnly;
    placeOnly.placeOnly = true;  // as agent edits will (11e-3): one by one, not as a group
    const auto at = tidy (g, placeOnly);
    EXPECT_EQ (at[0], (Point { 100, 0 }));
    EXPECT_EQ (at[3], (Point { 100, 70 })) << "eq under in";
    EXPECT_EQ (at[1], (Point { 100, 140 })) << "drive pushed down a row";
    EXPECT_EQ (at[2], (Point { 100, 210 })) << "and what follows it";
    EXPECT_EQ (at[4].y, at[1].y) << "the LFO beside the drive";
    EXPECT_GE (at[4].x, 100.0f + 60.0f + 30.0f);
    EXPECT_EQ (overlaps (g, at, 1.0f), 0);
    EXPECT_EQ (at[5].y, 0.0f) << "unconnected: top row";
    EXPECT_GE (at[5].x, 160.0f) << "right of everything";
}

/** Whether a cord (straight, outlet to inlet) passes through a box other than its own ends. */
bool cordHitsABox (const Graph& g, const std::vector<Point>& at, const Edge& e)
{
    const auto &f = g.nodes[static_cast<std::size_t> (e.from)], &t = g.nodes[static_cast<std::size_t> (e.to)];
    const Point a { portX (at[static_cast<std::size_t> (e.from)].x, f.w, e.fromPort, f.numOutputs), at[static_cast<std::size_t> (e.from)].y + boxHeight };
    const Point b { portX (at[static_cast<std::size_t> (e.to)].x, t.w, e.toPort, t.numInputs), at[static_cast<std::size_t> (e.to)].y };
    for (std::size_t i = 0; i < g.nodes.size(); ++i)
    {
        if (static_cast<int> (i) == e.from || static_cast<int> (i) == e.to)
            continue;
        for (int k = 1; k < 200; ++k)  // sample the cord
        {
            const float u = static_cast<float> (k) / 200.0f;
            const float x = a.x + (b.x - a.x) * u, y = a.y + (b.y - a.y) * u;
            if (x > at[i].x && x < at[i].x + g.nodes[i].span() && y > at[i].y && y < at[i].y + boxHeight)
                return true;
        }
    }
    return false;
}

// The human's D-pad bindings (Synced Wobble): SubdivMap's subdiv outlet feeds five Targets, which
// go in a staircase under it (each a step lower and further left, no cord through a box), not
// one wide row; the live readouts beside each box never overlap the next box.
namespace
{
void addDpadBindings (BindingModel& m)
{
    auto target = [&m] (const char* id, const char* node, const char* param, float x, float y)
    {
        m.addBlock (id, "Target", x, y);
        m.set (id, "node", node);
        m.set (id, "param", param);
    };
    m.addBlock ("dpad", "DPad", 50, 30);
    m.addBlock ("subdivmap", "SubdivMap", 52, 170);
    target ("press2", "delay2", "press", 130, 78);
    target ("press", "delay", "press", 102, 110);
    target ("phase", "lfo", "phase_180", 154, 233);
    target ("lfo", "lfo", "subdiv", 143, 292);
    target ("stutter", "stutter", "subdiv", 115, 333);
    target ("stutter2", "stutter2", "subdiv", 81, 374);
    target ("delay2", "delay2", "subdiv", 61, 415);
    target ("delay", "delay", "subdiv", 30, 455);
    m.connect ("dpad", 0, "subdivmap", 0);
    m.connect ("dpad", 5, "press2", 0);
    m.connect ("dpad", 5, "press", 0);
    m.connect ("subdivmap", 2, "phase", 0);
    for (const char* id : { "lfo", "stutter", "stutter2", "delay2", "delay" })
        m.connect ("subdivmap", 0, id, 0);
}
} // namespace

TEST (Layout, ManyTargetsFromOneOutletMakeAStaircase)
{
    BindingModel m;
    addDpadBindings (m);
    const auto g = bindingGraph (m);
    for (const auto& n : g.nodes)
        EXPECT_GT (n.readout, 0.0f) << n.id;
    const auto& dpad = g.nodes[static_cast<std::size_t> (find (g, "dpad"))];  // its direction (an index), then on/offs
    EXPECT_EQ (dpad.readout, 5.0f + (2.0f * 6.0f + 8.0f + 3.0f) + static_cast<float> (dpad.numOutputs - 1) * 17.0f);

    const auto at = tidy (g);
    expectTidy (g, at, "D-pad");
    EXPECT_EQ (tidy (withPositions (g, at)), at) << "tidy twice = once";
    auto p = [&] (const char* id) { return at[static_cast<std::size_t> (find (g, id))]; };
    const char* stair[] = { "lfo", "stutter", "stutter2", "delay2", "delay" };  // their order now, top to bottom
    for (int k = 1; k < 5; ++k)
    {
        EXPECT_EQ (p (stair[k]).y, p (stair[k - 1]).y + 40.0f) << stair[k];
        EXPECT_LT (p (stair[k]).x, p (stair[k - 1]).x) << stair[k];
    }
    EXPECT_GE (p ("lfo").y, p ("subdivmap").y + 70.0f);
    EXPECT_GT (p ("phase").x, p ("lfo").x) << "repeat_hold's Target stays right";
    for (const auto& e : g.edges)
        EXPECT_FALSE (cordHitsABox (g, at, e)) << g.nodes[static_cast<std::size_t> (e.from)].id << " -> "
                                                << g.nodes[static_cast<std::size_t> (e.to)].id;
    float left = 1.0e9f, right = -1.0e9f;
    for (std::size_t i = 0; i < at.size(); ++i)
        left = std::min (left, at[i].x), right = std::max (right, at[i].x + g.nodes[i].span());
    EXPECT_LT (right - left, 700.0f) << "narrow, not one wide row";
    EXPECT_EQ (crossings (g, at), 0);
}

// The human's case: the D-pad group selected among other blocks and tidied. It's laid out as its
// own graph (the staircase, not one wide row), clear of the boxes around it, which stay put.
TEST (Layout, SelectionIsTidiedAsAGroup)
{
    BindingModel m;
    addDpadBindings (m);
    m.addBlock ("stick", "Stick", 600, 0);  // others nearby, not selected
    m.addBlock ("axes", "SplitAxes", 600, 70);
    m.addBlock ("button", "Button", 60, 260);  // right where the staircase would go
    m.connect ("stick", 0, "axes", 0);
    auto g = bindingGraph (m);
    std::vector<Point> before;
    for (auto& n : g.nodes)
    {
        n.fixed = n.id == "stick" || n.id == "axes" || n.id == "button";
        before.push_back ({ n.x, n.y });
    }
    const auto at = tidy (g);
    for (std::size_t i = 0; i < at.size(); ++i)
        if (g.nodes[i].fixed)
            EXPECT_EQ (at[i], before[i]) << g.nodes[i].id << " stays put";
    EXPECT_EQ (overlaps (g, at, 1.0f), 0);
    auto p = [&] (const char* id) { return at[static_cast<std::size_t> (find (g, id))]; };
    const char* stair[] = { "lfo", "stutter", "stutter2", "delay2", "delay" };
    for (int k = 1; k < 5; ++k)
    {
        EXPECT_EQ (p (stair[k]).y, p (stair[k - 1]).y + 40.0f) << stair[k];
        EXPECT_LT (p (stair[k]).x, p (stair[k - 1]).x) << stair[k];
    }
    for (const auto& e : g.edges)
        EXPECT_FALSE (cordHitsABox (g, at, e)) << g.nodes[static_cast<std::size_t> (e.from)].id << " -> "
                                                << g.nodes[static_cast<std::size_t> (e.to)].id;

    // Through the model, as the editor's selection tidy does: one undo step, the others untouched
    const auto moved = tidyBindings (m, { "dpad", "subdivmap", "press2", "press", "phase", "lfo", "stutter", "stutter2", "delay2", "delay" });
    EXPECT_FALSE (moved.empty());
    EXPECT_EQ (std::find (moved.begin(), moved.end(), "button"), moved.end());
    EXPECT_TRUE (m.getUndoManager().undo());
}

// 100 boxes (a random layered DAG) in under 5 ms (Debug).
TEST (Layout, HundredBoxesAreQuick)
{
    std::mt19937 rng (7);
    Graph g;
    for (int i = 0; i < 100; ++i)
        g.nodes.push_back ({ "n" + std::to_string (i), static_cast<float> (rng() % 1500), static_cast<float> (rng() % 1500),
                             60.0f + static_cast<float> (rng() % 80), 2, 2, i % 9 == 8, false });
    for (int i = 1; i < 100; ++i)
        for (int k = 0; k < 2; ++k)
        {
            const int from = static_cast<int> (rng() % static_cast<unsigned> (i));
            g.edges.push_back ({ from, static_cast<int> (rng() % 2), i, static_cast<int> (rng() % 2) });
        }
    const auto start = std::chrono::steady_clock::now();
    const auto at = tidy (g);
    const auto ms = std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - start).count();
    expectTidy (g, at, "random 100");
    EXPECT_LT (ms, 5.0);
    std::cout << "100 boxes: " << ms << " ms\n";
}
