// SPDX-License-Identifier: GPL-2.0-or-later
// Tidy layout for the Rig and Bindings canvases (PLAN_AI_CONTROL.md §6, 11e): a layered
// (Sugiyama-style) layout, top to bottom, port-aware. Pure C++: the adapters that build a Graph
// from the models are in LayoutModels.h.
#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace tubarig::layout
{

/** The canvas's box geometry (app/canvas/Canvas uses these, so layout and drawing agree). */
constexpr float boxHeight = 20.0f, portWidth = 9.0f, fontHeight = 12.0f;

/** A box's width: its label (JetBrains Mono's 0.6 em advance at 12 px, plus slack), its ports
    (15 units each), at least 40; whole units. `labelChars` counts the label as drawn: the type,
    and the variant or summary after a space. */
float boxWidth (std::size_t labelChars, int numInputs, int numOutputs);

/** The x of a port's centre on a box (Pd style: spread evenly, first at the left edge, last at
    the right; a single port at the left). */
float portX (float left, float width, int port, int count);

struct Node
{
    std::string id;
    float x = 0.0f, y = 0.0f, w = 40.0f;  // top-left and width, canvas units
    int numInputs = 0, numOutputs = 0;
    bool side = false;   // a modulator: placed beside the block it drives, not in the rows
    bool fixed = false;  // stays where it is (only the others are placed): see tidy()
    float readout = 0.0f;  // room taken right of the box (the Bindings canvas's live values)

    /** The width it takes in a row: the box and its readouts. */
    float span() const noexcept { return w + readout; }
};

struct Edge
{
    int from = 0, fromPort = 0, to = 0, toPort = 0;  // node indices and ports
};

struct Graph
{
    std::vector<Node> nodes;
    std::vector<Edge> edges;
};

struct Options
{
    float rowPitch = 70.0f;       // between rows' tops
    float gap = 30.0f;            // between boxes in a row
    float componentGap = 60.0f;   // between separate groups
    float wrapWidth = 1600.0f;    // a band of groups wraps past this width
    bool placeOnly = false;       // some fixed: place the others one by one (agent edits), never as a group
};

struct Point
{
    float x = 0.0f, y = 0.0f;
    bool operator== (const Point& o) const noexcept { return x == o.x && y == o.y; }
};

/** New top-left positions for every node, in the graph's order.
    - Nothing fixed: the whole layout. Each connected group is laid out on its own: rows by
      longest path (sources pulled down to just above their first consumer), side nodes in a
      column right of the block they drive (a chain of them stacked upward), the order in each
      row chosen for the fewest crossings (ties keep the current left-to-right order), x so the
      main cords (outlet 0 to inlet 0) run straight down. The largest group keeps its top-left;
      the others follow to its right in their current order, wrapping into bands.
    - Some fixed, two or more free (a selection): the free boxes are laid out as their own
      graph, as above (staircases and all; cords to fixed boxes don't count), from their
      top-left, then moved the shortest way clear of the fixed boxes if they land on one.
    - Some fixed and one free, or `placeOnly`: the free boxes are placed one by one from their
      cords: below their source, above their target, beside it for a side node; where a box has
      no room under its source, the boxes downstream of it move down a row. */
std::vector<Point> tidy (const Graph& graph, const Options& options = {});

/** How many pairs of cords cross, drawn as straight lines from outlet to inlet (pairs sharing a
    box don't count). For tests and for comparing layouts. */
int crossings (const Graph& graph, const std::vector<Point>& positions);

/** How many pairs of boxes overlap (or come closer than `margin`). */
int overlaps (const Graph& graph, const std::vector<Point>& positions, float margin = 0.0f);

} // namespace tubarig::layout
