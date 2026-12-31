// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numeric>
#include <vector>

namespace tubarig::arrange
{

/** A box on an editor canvas, in canvas units: top-left and size. */
struct Box
{
    float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
};

struct Pos
{
    float x = 0.0f, y = 0.0f;
    bool operator== (const Pos& o) const noexcept { return x == o.x && y == o.y; }
};

namespace detail
{
inline std::vector<Pos> unchanged (const std::vector<Box>& boxes)
{
    std::vector<Pos> p;
    for (const auto& b : boxes)
        p.push_back ({ b.x, b.y });
    return p;
}
} // namespace detail

/** Cmd+Y (as in Max): lines the boxes up on the axis that fits their layout. If their centres
    spread wider than tall they are a row: every box takes the topmost box's y. Otherwise a
    column: every box takes the leftmost box's x. Fewer than two boxes: unchanged. Returns the
    new top-left of each box, in the order given. */
inline std::vector<Pos> align (const std::vector<Box>& boxes)
{
    auto p = detail::unchanged (boxes);
    if (boxes.size() < 2)
        return p;
    float minCx = 1.0e30f, maxCx = -1.0e30f, minCy = 1.0e30f, maxCy = -1.0e30f, minX = 1.0e30f, minY = 1.0e30f;
    for (const auto& b : boxes)
    {
        minCx = std::min (minCx, b.x + b.w * 0.5f), maxCx = std::max (maxCx, b.x + b.w * 0.5f);
        minCy = std::min (minCy, b.y + b.h * 0.5f), maxCy = std::max (maxCy, b.y + b.h * 0.5f);
        minX = std::min (minX, b.x), minY = std::min (minY, b.y);
    }
    const bool row = maxCx - minCx >= maxCy - minCy;
    for (auto& q : p)
        (row ? q.y : q.x) = row ? minY : minX;
    return p;
}

/** Shift+Opt+Cmd+H / V (as in Max): spreads three or more boxes evenly along one axis. The
    first and last box along it (by centre) stay put; the boxes between are placed so the gaps
    between neighbouring edges are equal, so boxes of different widths look even. The other
    axis is untouched. Fewer than three boxes: unchanged. */
inline std::vector<Pos> distribute (const std::vector<Box>& boxes, bool horizontal)
{
    auto p = detail::unchanged (boxes);
    const std::size_t n = boxes.size();
    if (n < 3)
        return p;
    const auto start = [horizontal] (const Box& b) { return horizontal ? b.x : b.y; };
    const auto size = [horizontal] (const Box& b) { return horizontal ? b.w : b.h; };
    std::vector<std::size_t> order (n);
    std::iota (order.begin(), order.end(), std::size_t { 0 });
    std::stable_sort (order.begin(), order.end(), [&] (std::size_t a, std::size_t b)
                      { return start (boxes[a]) + size (boxes[a]) * 0.5f < start (boxes[b]) + size (boxes[b]) * 0.5f; });

    const auto& first = boxes[order.front()];
    const auto& last = boxes[order.back()];
    float total = 0.0f;
    for (const auto& b : boxes)
        total += size (b);
    const float gap = (start (last) + size (last) - start (first) - total) / static_cast<float> (n - 1);
    float at = start (first);
    for (std::size_t k = 0; k < n; ++k)
    {
        const std::size_t i = order[k];
        if (k > 0 && k + 1 < n)
            (horizontal ? p[i].x : p[i].y) = std::round (at);
        at += size (boxes[i]) + gap;
    }
    return p;
}

/** Ctrl+Shift+Opt+Cmd+H: spreads three or more boxes so that their left edges are the same distance
    apart, whatever their widths. The boxes with the leftmost and rightmost left edges stay put, and
    the order of the left edges is kept. Only x changes. Fewer than three boxes: unchanged. */
inline std::vector<Pos> distributeLeftEdges (const std::vector<Box>& boxes)
{
    auto p = detail::unchanged (boxes);
    const std::size_t n = boxes.size();
    if (n < 3)
        return p;
    std::vector<std::size_t> order (n);
    std::iota (order.begin(), order.end(), std::size_t { 0 });
    std::stable_sort (order.begin(), order.end(), [&] (std::size_t a, std::size_t b) { return boxes[a].x < boxes[b].x; });
    const float first = boxes[order.front()].x;
    const float step = (boxes[order.back()].x - first) / static_cast<float> (n - 1);
    for (std::size_t k = 1; k + 1 < n; ++k)
        p[order[k]].x = std::round (first + step * static_cast<float> (k));
    return p;
}

/** How far to pan a view (screen units) so that `area` (screen units, the same space as the
    view) shows with `margin` around it: zero per axis if it already does, else the smallest
    shift that brings it in. An area larger than the view (less the margins) puts its left / top
    edge at the margin. Learn uses it to show the block it dropped. */
inline Pos revealShift (const Box& area, const Box& view, float margin)
{
    const auto axis = [margin] (float pos, float size, float viewPos, float viewSize)
    {
        const float lo = viewPos + margin, hi = viewPos + viewSize - margin;
        if (size > hi - lo || pos < lo)
            return lo - pos;
        if (pos + size > hi)
            return hi - (pos + size);
        return 0.0f;
    };
    return { axis (area.x, area.w, view.x, view.w), axis (area.y, area.h, view.y, view.h) };
}

/** Cmd-click on a cable: which of its ends to scroll to. */
enum class CordEnd { none, from, to };

/** The end that isn't in view (a socket within `margin` of the view's edge counts as out: its box
    is cut off); the one farther from the click if neither is, none if both are. */
inline CordEnd endToShow (Pos click, Pos from, Pos to, const Box& view, float margin) noexcept
{
    const auto shows = [&] (Pos p)
    {
        return p.x >= view.x + margin && p.x <= view.x + view.w - margin && p.y >= view.y + margin && p.y <= view.y + view.h - margin;
    };
    const bool fromShows = shows (from), toShows = shows (to);
    if (fromShows != toShows)
        return fromShows ? CordEnd::to : CordEnd::from;
    if (fromShows)
        return CordEnd::none;
    const auto distance = [&] (Pos p) { return std::hypot (p.x - click.x, p.y - click.y); };
    return distance (from) > distance (to) ? CordEnd::from : CordEnd::to;
}

/** Scrolling a canvas while something is dragged to its edge (screen units). Each edge has a zone
    inside it where the page starts to move, faster the further the pointer goes, also past the
    edge. A drag that begins in a zone must first go nearer the edge than it began: picking up a
    box that lies there doesn't scroll. */
struct EdgeScroll
{
    static constexpr float zone = 32.0f, maxSpeed = 1200.0f;  // px, px per second (reached a zone's width past the edge)
    float left = 0.0f, top = 0.0f, right = 0.0f, bottom = 0.0f;  // how deep each zone is for this drag

    /** Where the pointer is: at the press, then on every move. */
    void pointerAt (Pos p, const Box& view) noexcept
    {
        const auto open = [] (float& depth, float distance) { depth = std::max (depth, std::min (zone, distance)); };
        open (left, p.x - view.x);
        open (top, p.y - view.y);
        open (right, view.x + view.w - p.x);
        open (bottom, view.y + view.h - p.y);
    }

    /** How fast the page moves under the view (px per second): left (negative) at the right edge. */
    Pos velocity (Pos p, const Box& view) const noexcept
    {
        const auto speed = [] (float depth, float distance)
        {
            const float t = std::clamp ((depth - distance) / (2.0f * zone), 0.0f, 1.0f);
            return maxSpeed * t * t;
        };
        return { speed (left, p.x - view.x) - speed (right, view.x + view.w - p.x),
                 speed (top, p.y - view.y) - speed (bottom, view.y + view.h - p.y) };
    }
};

} // namespace tubarig::arrange
