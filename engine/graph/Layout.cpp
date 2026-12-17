// SPDX-License-Identifier: GPL-2.0-or-later
#include "Layout.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <queue>

namespace tubarig::layout
{

float boxWidth (std::size_t labelChars, int numInputs, int numOutputs)
{
    const float label = static_cast<float> (labelChars) * fontHeight * 0.62f;  // 0.6 em + slack
    const float ports = static_cast<float> (std::max (numInputs, numOutputs));
    return std::ceil (std::max ({ label + 16.0f, ports * (portWidth + 6.0f), 40.0f }));
}

float portX (float left, float width, int port, int count)
{
    if (count <= 1)
        return left + portWidth * 0.5f;
    const float span = width - portWidth;
    return left + portWidth * 0.5f + span * static_cast<float> (port) / static_cast<float> (count - 1);
}

namespace
{
using Index = std::size_t;

bool validEdge (const Graph& g, const Edge& e)
{
    const auto n = static_cast<int> (g.nodes.size());
    return e.from >= 0 && e.from < n && e.to >= 0 && e.to < n && e.from != e.to;
}

Index ix (int i) { return static_cast<Index> (i); }

float outletX (const Node& n, float left, int port) { return portX (left, n.w, port, n.numOutputs); }
float inletX (const Node& n, float left, int port) { return portX (left, n.w, port, n.numInputs); }

/** A box in a row while laying out: a real node or a placeholder for a long cord. */
struct Slot
{
    int node = -1;  // -1: placeholder
    float w = 10.0f;
    int layer = 0;
    float oldX = 0.0f;  // for the first order: the current centre
    float x = 0.0f;
    bool solid = false;  // a placeholder for a staircase (spaced as a box, not a thin lane)
    int stair = -1;      // which staircase, for a solid placeholder
};

/** A cord between two adjacent rows (after long cords are split). */
struct Link
{
    Index upper = 0, lower = 0;     // slots
    float upFrac = 0.5f, lowFrac = 0.5f;  // where the port sits along the box, 0..1
    float upOffset = 0.0f, lowOffset = 0.0f;  // the port's x from the box's left
    float weight = 1.0f;            // the main cord (outlet 0 -> inlet 0) pulls harder
};

float fraction (int port, int count) { return count <= 1 ? 0.0f : static_cast<float> (port) / static_cast<float> (count - 1); }

/** Weighted isotonic regression (pool adjacent violators): the nondecreasing y closest to t. */
std::vector<double> isotonic (const std::vector<double>& t, const std::vector<double>& w)
{
    struct Block
    {
        double sum, weight;
        std::size_t count;
    };
    std::vector<Block> blocks;
    for (std::size_t i = 0; i < t.size(); ++i)
    {
        blocks.push_back ({ t[i] * w[i], w[i], 1 });
        while (blocks.size() > 1)
        {
            auto& b = blocks[blocks.size() - 1];
            auto& a = blocks[blocks.size() - 2];
            if (a.sum / a.weight <= b.sum / b.weight)
                break;
            a.sum += b.sum;
            a.weight += b.weight;
            a.count += b.count;
            blocks.pop_back();
        }
    }
    std::vector<double> y;
    for (const auto& b : blocks)
        y.insert (y.end(), b.count, b.sum / b.weight);
    return y;
}

class ComponentLayout
{
public:
    ComponentLayout (const Graph& graph, const std::vector<int>& members, const Options& options)
        : g (graph), opt (options), nodes (members)
    {
        local.resize (g.nodes.size());
        isMember.assign (g.nodes.size(), false);
        for (const int n : nodes)
            isMember[ix (n)] = true;
        for (const auto& e : g.edges)
            if (validEdge (g, e) && isMember[ix (e.from)] && isMember[ix (e.to)])
                edges.push_back (e);
    }

    /** Positions (top-left) of the members, with the group's own origin. */
    std::vector<Point> run()
    {
        chooseMain();
        assignLayers();
        findStairs();
        buildSlots();
        orderRows();
        placeRows();
        placeSideNodes();
        return local;
    }

private:
    const Graph& g;
    const Options& opt;
    std::vector<int> nodes;
    std::vector<Edge> edges;
    std::vector<bool> isMember, isMain;
    std::vector<int> layer;
    std::vector<Slot> slots;
    std::vector<Link> links;
    std::vector<std::vector<Index>> inLinks, outLinks, linksBelow;  // per slot, per slot, per upper row
    std::vector<std::vector<Index>> rows;  // slots per layer, in order
    std::vector<Point> local;
    std::vector<bool> placed;

    /** Two or more blocks that feed nothing, fed only from one outlet (Targets from a
        SubdivMap): a staircase under it, as one would draw it in Max. Each sits a step lower and
        far enough left that every cord to the ones below passes left of it. In the rows it is one
        solid placeholder per row it covers. */
    struct Stair
    {
        int source = 0, port = 0;
        std::vector<int> members;   // top to bottom
        std::vector<float> left;    // each box's left, relative to the outlet's x
        float minLeft = 0.0f, width = 0.0f;
        std::vector<Index> chain;   // its placeholders, one per row
        Index sourceSlot = 0;
        float outletOffset = 0.0f;  // the outlet's x from the source's left
    };
    std::vector<Stair> stairs;
    std::vector<bool> inStair;
    static constexpr float stairPitch = 40.0f, stairClearance = 6.0f;

    void chooseMain()
    {
        isMain.assign (g.nodes.size(), false);
        bool anyMain = false;
        for (const int n : nodes)
            if (! g.nodes[ix (n)].side)
                isMain[ix (n)] = anyMain = true;
        if (! anyMain)
        {
            for (const int n : nodes)
                isMain[ix (n)] = true;
            return;
        }
        // A side node that can't reach a main one through side nodes joins the rows itself
        for (bool changed = true; changed;)
        {
            changed = false;
            for (const int n : nodes)
                if (! isMain[ix (n)] && ! reachesMain (n))
                    isMain[ix (n)] = changed = true;
        }
    }

    bool reachesMain (int start) const
    {
        std::vector<bool> seen (g.nodes.size(), false);
        std::vector<int> stack { start };
        seen[ix (start)] = true;
        while (! stack.empty())
        {
            const int n = stack.back();
            stack.pop_back();
            for (const auto& e : edges)
                if (e.from == n && ! seen[ix (e.to)])
                {
                    if (isMain[ix (e.to)])
                        return true;
                    seen[ix (e.to)] = true;
                    stack.push_back (e.to);
                }
        }
        return false;
    }

    bool mainEdge (const Edge& e) const { return isMain[ix (e.from)] && isMain[ix (e.to)]; }
    bool rowEdge (const Edge& e) const { return mainEdge (e) && ! inStair[ix (e.from)] && ! inStair[ix (e.to)]; }

    void findStairs()
    {
        inStair.assign (g.nodes.size(), false);
        auto isSink = [this] (int v) { return std::none_of (edges.begin(), edges.end(), [v] (const Edge& e) { return e.from == v; }); };
        auto inputs = [this] (int v) { return std::count_if (edges.begin(), edges.end(), [v] (const Edge& e) { return e.to == v; }); };
        for (const int u : nodes)
        {
            if (! isMain[ix (u)])
                continue;
            const auto& source = g.nodes[ix (u)];
            for (int p = 0; p < source.numOutputs; ++p)
            {
                Stair st;
                st.source = u;
                st.port = p;
                for (const auto& e : edges)
                    if (e.from == u && e.fromPort == p && isMain[ix (e.to)] && ! inStair[ix (e.to)] && isSink (e.to) && inputs (e.to) == 1
                        && std::find (st.members.begin(), st.members.end(), e.to) == st.members.end())
                        st.members.push_back (e.to);
                if (st.members.size() < 2)
                    continue;
                // Top to bottom as they are now
                std::stable_sort (st.members.begin(), st.members.end(), [this] (int a, int b)
                                  {
                                      const auto &na = g.nodes[ix (a)], &nb = g.nodes[ix (b)];
                                      return na.y != nb.y ? na.y < nb.y : na.x < nb.x;
                                  });
                // Each box's inlet as far right as it can be while every cord above it clears
                // the boxes above (a cord's x at a box's top is its rightmost point there)
                std::vector<float> inlet;
                for (std::size_t j = 0; j < st.members.size(); ++j)
                {
                    const auto& node = g.nodes[ix (st.members[j])];
                    int port = 0;
                    for (const auto& e : edges)
                        if (e.from == u && e.to == st.members[j])
                            port = e.toPort;
                    const float dy = stairTop (j);
                    float x = j == 0 ? 0.0f : inlet[j - 1];
                    for (std::size_t k = 0; k < j; ++k)
                        x = std::min (x, (st.left[k] - stairClearance) * dy / stairTop (k));
                    inlet.push_back (x);
                    st.left.push_back (x - inletX (node, 0.0f, port));
                }
                st.minLeft = *std::min_element (st.left.begin(), st.left.end());
                float right = st.minLeft;
                for (std::size_t j = 0; j < st.members.size(); ++j)
                    right = std::max (right, st.left[j] + g.nodes[ix (st.members[j])].span());
                st.width = right - st.minLeft;
                for (const int v : st.members)
                    inStair[ix (v)] = true;
                stairs.push_back (std::move (st));
            }
        }
    }

    /** A stair's top below the source's outlet (its bottom edge). */
    float stairTop (std::size_t j) const { return opt.rowPitch - boxHeight + stairPitch * static_cast<float> (j); }

    void assignLayers()
    {
        layer.assign (g.nodes.size(), 0);
        // Kahn's order over the main nodes, ties by the current position (top, then left)
        std::vector<int> indegree (g.nodes.size(), 0);
        for (const auto& e : edges)
            if (mainEdge (e))
                ++indegree[ix (e.to)];
        auto later = [this] (int a, int b)
        {
            const auto &na = g.nodes[ix (a)], &nb = g.nodes[ix (b)];
            return na.y != nb.y ? na.y > nb.y : (na.x != nb.x ? na.x > nb.x : a > b);
        };
        std::priority_queue<int, std::vector<int>, decltype (later)> ready (later);
        for (const int n : nodes)
            if (isMain[ix (n)] && indegree[ix (n)] == 0)
                ready.push (n);
        std::vector<int> order;
        while (! ready.empty())
        {
            const int n = ready.top();
            ready.pop();
            order.push_back (n);
            for (const auto& e : edges)
                if (e.from == n && mainEdge (e))
                {
                    layer[ix (e.to)] = std::max (layer[ix (e.to)], layer[ix (n)] + 1);
                    if (--indegree[ix (e.to)] == 0)
                        ready.push (e.to);
                }
        }
        // (The models refuse loops; were there one, its nodes keep layer 0 and stay in the rows.)
        for (const int n : nodes)
            if (isMain[ix (n)] && std::find (order.begin(), order.end(), n) == order.end())
                order.push_back (n);

        // Sources join just above their first consumer (a Metronome where it mixes in)
        for (const int n : order)
        {
            bool hasInput = false;
            int below = std::numeric_limits<int>::max();
            for (const auto& e : edges)
                if (mainEdge (e))
                {
                    if (e.to == n)
                        hasInput = true;
                    if (e.from == n)
                        below = std::min (below, layer[ix (e.to)]);
                }
            if (! hasInput && below != std::numeric_limits<int>::max())
                layer[ix (n)] = std::max (layer[ix (n)], below - 1);
        }
    }

    void buildSlots()
    {
        std::vector<Index> slotOf (g.nodes.size(), 0);
        int maxLayer = 0;
        for (const int n : nodes)
            if (isMain[ix (n)] && ! inStair[ix (n)])
            {
                const auto& node = g.nodes[ix (n)];
                slotOf[ix (n)] = slots.size();
                slots.push_back ({ n, node.span(), layer[ix (n)], node.x + node.w * 0.5f, 0.0f });
                maxLayer = std::max (maxLayer, layer[ix (n)]);
            }
        for (const auto& e : edges)
        {
            if (! rowEdge (e))
                continue;
            const auto& from = g.nodes[ix (e.from)];
            const auto& to = g.nodes[ix (e.to)];
            const float weight = e.fromPort == 0 && e.toPort == 0 ? 4.0f : 1.0f;
            Index upper = slotOf[ix (e.from)];
            float upFrac = fraction (e.fromPort, from.numOutputs), upOffset = outletX (from, 0.0f, e.fromPort);
            const int span = layer[ix (e.to)] - layer[ix (e.from)];
            const float x0 = from.x + upOffset, x1 = to.x + inletX (to, 0.0f, e.toPort);
            for (int k = 1; k < span; ++k)  // a placeholder in each row the cord crosses
            {
                const float t = static_cast<float> (k) / static_cast<float> (span);
                const Index d = slots.size();
                slots.push_back ({ -1, 10.0f, layer[ix (e.from)] + k, x0 + (x1 - x0) * t, 0.0f });
                links.push_back ({ upper, d, upFrac, 0.5f, upOffset, 5.0f, weight * 2.0f });
                upper = d;
                upFrac = 0.5f;
                upOffset = 5.0f;
            }
            links.push_back ({ upper, slotOf[ix (e.to)], upFrac, fraction (e.toPort, to.numInputs), upOffset,
                               inletX (to, 0.0f, e.toPort), span > 1 ? weight * 2.0f : weight });
        }
        for (auto& st : stairs)
        {
            // One solid placeholder in the row under its source; the rows below it start lower
            // (placeRows), so nothing else sits in the staircase's depth
            const int base = layer[ix (st.source)] + 1;
            const int count = 1;
            float oldX = 0.0f;
            for (const int v : st.members)
                oldX += g.nodes[ix (v)].x + g.nodes[ix (v)].w * 0.5f;
            oldX /= static_cast<float> (st.members.size());
            const auto& source = g.nodes[ix (st.source)];
            st.sourceSlot = slotOf[ix (st.source)];
            st.outletOffset = outletX (source, 0.0f, st.port);
            for (int m = 0; m < count; ++m)
            {
                const Index d = slots.size();
                slots.push_back ({ -1, st.width, base + m, oldX, 0.0f, true, static_cast<int> (&st - stairs.data()) });
                if (m == 0)
                    links.push_back ({ slotOf[ix (st.source)], d, fraction (st.port, source.numOutputs), 0.0f,
                                       outletX (source, 0.0f, st.port), -st.minLeft, 4.0f });
                else
                    links.push_back ({ st.chain.back(), d, 0.5f, 0.5f, 0.0f, 0.0f, 8.0f });
                st.chain.push_back (d);
            }
            maxLayer = std::max (maxLayer, base + count - 1);
        }
        rows.assign (static_cast<Index> (maxLayer) + 1, {});
        for (Index s = 0; s < slots.size(); ++s)
            rows[ix (slots[s].layer)].push_back (s);
        inLinks.assign (slots.size(), {});
        outLinks.assign (slots.size(), {});
        linksBelow.assign (rows.size(), {});
        for (Index l = 0; l < links.size(); ++l)
        {
            inLinks[links[l].lower].push_back (l);
            outLinks[links[l].upper].push_back (l);
            linksBelow[ix (slots[links[l].upper].layer)].push_back (l);
        }
        for (auto& row : rows)
            std::stable_sort (row.begin(), row.end(), [this] (Index a, Index b) { return slots[a].oldX < slots[b].oldX; });
    }

    std::vector<float> positionsInRows() const
    {
        std::vector<float> at (slots.size(), 0.0f);
        for (const auto& row : rows)
            for (Index k = 0; k < row.size(); ++k)
                at[row[k]] = static_cast<float> (k);
        return at;
    }

    int countCrossings() const
    {
        const auto at = positionsInRows();
        int total = 0;
        for (const auto& between : linksBelow)
            for (Index a = 0; a < between.size(); ++a)
                for (Index b = a + 1; b < between.size(); ++b)
                {
                    const auto &la = links[between[a]], &lb = links[between[b]];
                    const float ua = at[la.upper] + la.upFrac * 0.5f, ub = at[lb.upper] + lb.upFrac * 0.5f;
                    const float da = at[la.lower] + la.lowFrac * 0.5f, db = at[lb.lower] + lb.lowFrac * 0.5f;
                    if ((ua - ub) * (da - db) < 0.0f)
                        ++total;
                }
        return total;
    }

    void sweep (bool down)
    {
        const Index count = rows.size();
        auto now = positionsInRows();
        std::vector<float> key (slots.size(), 0.0f);
        for (Index step = 1; step < count; ++step)
        {
            const Index r = down ? step : count - 1 - step;
            auto& row = rows[r];
            for (const Index s : row)
            {
                float sum = 0.0f, weight = 0.0f;
                for (const Index li : down ? inLinks[s] : outLinks[s])
                {
                    const auto& l = links[li];
                    sum += down ? now[l.upper] + l.upFrac * 0.5f : now[l.lower] + l.lowFrac * 0.5f;
                    weight += 1.0f;
                }
                key[s] = weight > 0.0f ? sum / weight : now[s] + 0.25f;
            }
            std::stable_sort (row.begin(), row.end(), [&key] (Index a, Index b) { return key[a] < key[b]; });
            for (Index k = 0; k < row.size(); ++k)
                now[row[k]] = static_cast<float> (k);
        }
    }

    void orderRows()
    {
        auto best = rows;
        int bestCount = countCrossings();
        // Up to 24 sweeps, stopping once four in a row haven't helped
        for (int i = 0, idle = 0; i < 24 && bestCount > 0 && idle < 4; ++i)
        {
            sweep (i % 2 == 0);
            const int c = countCrossings();
            if (c < bestCount)
                bestCount = c, best = rows, idle = 0;
            else
                ++idle;
        }
        rows = best;
    }

    void placeRows()
    {
        // Packed from the left first, then pulled toward straight cords
        for (const auto& row : rows)
        {
            float x = 0.0f;
            for (const Index s : row)
            {
                slots[s].x = x;
                x += slots[s].w + opt.gap;
            }
        }
        auto pass = [this] (int direction)  // +1 from above, -1 from below, 0 both
        {
            const auto count = static_cast<int> (rows.size());
            for (int step = 0; step < count; ++step)
            {
                const int r = direction < 0 ? count - 1 - step : step;
                alignRow (static_cast<Index> (r), direction);
            }
        };
        for (int i = 0; i < 4; ++i)
        {
            pass (1);
            pass (-1);
        }
        pass (0);
        pass (0);
        // Rows are rowPitch apart, plus the depth of any staircase in the row above
        std::vector<float> extra (rows.size(), 0.0f), rowTop (rows.size(), 0.0f);
        for (const auto& st : stairs)
        {
            const auto r = ix (slots[st.chain.front()].layer);
            extra[r] = std::max (extra[r], stairPitch * static_cast<float> (st.members.size() - 1));
        }
        for (Index r = 1; r < rows.size(); ++r)
            rowTop[r] = rowTop[r - 1] + opt.rowPitch + extra[r - 1];
        for (const auto& row : rows)
            for (const Index s : row)
                if (slots[s].node >= 0)
                    local[ix (slots[s].node)] = { std::round (slots[s].x), rowTop[ix (slots[s].layer)] };
        for (const auto& st : stairs)
        {
            const float x0 = local[ix (st.source)].x + st.outletOffset;  // the outlet's x
            const float top = rowTop[ix (slots[st.chain.front()].layer)];
            for (std::size_t j = 0; j < st.members.size(); ++j)
                local[ix (st.members[j])] = { std::round (x0 + st.left[j]), top + stairPitch * static_cast<float> (j) };
        }
    }

    void alignRow (Index r, int direction)
    {
        const auto& row = rows[r];
        if (row.empty())
            return;
        std::vector<double> target, weight, offset;
        double c = 0.0;
        for (Index k = 0; k < row.size(); ++k)
        {
            const Index s = row[k];
            if (k > 0)
            {
                const Index prev = row[k - 1];
                const bool placeholder = (slots[prev].node < 0 && ! slots[prev].solid) || (slots[s].node < 0 && ! slots[s].solid);
                c += static_cast<double> (slots[prev].w + (placeholder ? opt.gap * 0.5f : opt.gap));
            }
            double sum = 0.0, w = 0.0;
            if (direction >= 0)
                for (const Index li : inLinks[s])
                {
                    const auto& l = links[li];
                    sum += static_cast<double> (l.weight * (slots[l.upper].x + l.upOffset - l.lowOffset));
                    w += static_cast<double> (l.weight);
                }
            if (direction <= 0)
                for (const Index li : outLinks[s])
                {
                    const auto& l = links[li];
                    sum += static_cast<double> (l.weight * (slots[l.lower].x + l.lowOffset - l.upOffset));
                    w += static_cast<double> (l.weight);
                }
            double desired = w > 0.0 ? sum / w : static_cast<double> (slots[s].x);
            if (slots[s].stair >= 0)
            {
                // A staircase hangs from its outlet: its geometry is exact only there
                const auto& st = stairs[ix (slots[s].stair)];
                desired = static_cast<double> (slots[st.sourceSlot].x + st.outletOffset + st.minLeft);
                w = 1.0e4;
            }
            target.push_back (desired - c);
            weight.push_back (w > 0.0 ? w : 0.5);
            offset.push_back (c);
        }
        const auto y = isotonic (target, weight);
        for (Index k = 0; k < row.size(); ++k)
            slots[row[k]].x = static_cast<float> (y[k] + offset[k]);
    }

    float slideRight (int n, float x, float y) const
    {
        for (int guard = 0; guard < 200; ++guard)
        {
            float next = x;
            const float w = g.nodes[ix (n)].span();
            for (const int m : nodes)
                if (m != n && placed[ix (m)])
                {
                    const auto& p = local[ix (m)];
                    const float mw = g.nodes[ix (m)].span();
                    if (std::abs (p.y - y) < boxHeight + 10.0f && x < p.x + mw + opt.gap && p.x < x + w + opt.gap)
                        next = std::max (next, p.x + mw + opt.gap);
                }
            if (next == x)
                return x;
            x = next;
        }
        return x;
    }

    void placeSideNodes()
    {
        placed.assign (g.nodes.size(), false);
        for (const int n : nodes)
            placed[ix (n)] = isMain[ix (n)];
        // Each side node goes by the first cord out of it to a placed box: beside a main one,
        // above a side one; repeated until all are placed (they all reach a main box)
        for (bool progress = true; progress;)
        {
            progress = false;
            for (const int n : nodes)
            {
                if (placed[ix (n)])
                    continue;
                for (const auto& e : edges)
                {
                    if (e.from != n || ! placed[ix (e.to)])
                        continue;
                    const auto& target = g.nodes[ix (e.to)];
                    const auto& at = local[ix (e.to)];
                    float x = 0.0f, y = 0.0f;
                    if (isMain[ix (e.to)])
                    {
                        x = at.x + target.span() + opt.gap;
                        y = at.y;
                    }
                    else
                    {
                        x = inletX (target, at.x, e.toPort) - outletX (g.nodes[ix (n)], 0.0f, e.fromPort);
                        y = at.y - opt.rowPitch;
                    }
                    local[ix (n)] = { std::round (slideRight (n, x, y)), y };
                    placed[ix (n)] = progress = true;
                    break;
                }
            }
        }
    }
};

struct Bounds
{
    float left = 0.0f, top = 0.0f, right = 0.0f, bottom = 0.0f;
};

Bounds boundsOf (const Graph& g, const std::vector<int>& members, const std::vector<Point>& at)
{
    Bounds b { std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::lowest(),
               std::numeric_limits<float>::lowest() };
    for (const int n : members)
    {
        const auto& p = at[ix (n)];
        b.left = std::min (b.left, p.x);
        b.top = std::min (b.top, p.y);
        b.right = std::max (b.right, p.x + g.nodes[ix (n)].span());
        b.bottom = std::max (b.bottom, p.y + boxHeight);
    }
    return b;
}

std::vector<Point> current (const Graph& g)
{
    std::vector<Point> p;
    for (const auto& n : g.nodes)
        p.push_back ({ n.x, n.y });
    return p;
}

std::vector<Point> tidyAll (const Graph& g, const Options& opt)
{
    // Connected groups
    std::vector<int> parent (g.nodes.size());
    std::iota (parent.begin(), parent.end(), 0);
    auto find = [&parent] (int a)
    {
        while (parent[ix (a)] != a)
            a = parent[ix (a)] = parent[ix (parent[ix (a)])];
        return a;
    };
    for (const auto& e : g.edges)
        if (validEdge (g, e))
            parent[ix (find (e.from))] = find (e.to);
    std::vector<std::vector<int>> groups;
    std::vector<int> groupOf (g.nodes.size(), -1);
    for (int n = 0; n < static_cast<int> (g.nodes.size()); ++n)
    {
        const int root = find (n);
        if (groupOf[ix (root)] < 0)
        {
            groupOf[ix (root)] = static_cast<int> (groups.size());
            groups.emplace_back();
        }
        groups[ix (groupOf[ix (root)])].push_back (n);
    }
    if (groups.empty())
        return {};

    const auto old = current (g);
    // The largest group anchors the layout at its current top-left; the rest follow in their
    // current left-to-right order
    std::vector<Index> order (groups.size());
    std::iota (order.begin(), order.end(), Index { 0 });
    const Index main = *std::max_element (order.begin(), order.end(), [&groups] (Index a, Index b)
                                          { return groups[a].size() < groups[b].size(); });
    // Reading order: groups whose tops are within a row of each other form a band, left to right
    std::vector<Bounds> was;
    for (const auto& group : groups)
        was.push_back (boundsOf (g, group, old));
    std::stable_sort (order.begin(), order.end(), [&was] (Index a, Index b) { return was[a].top < was[b].top; });
    std::vector<float> band (groups.size(), 0.0f);
    float bandStart = 0.0f;
    for (Index k = 0; k < order.size(); ++k)
    {
        if (k == 0 || was[order[k]].top > bandStart + opt.rowPitch)
            bandStart = was[order[k]].top;
        band[order[k]] = bandStart;
    }
    std::stable_sort (order.begin(), order.end(), [&] (Index a, Index b)
                      {
                          if ((a == main) != (b == main))
                              return a == main;
                          if (band[a] != band[b])
                              return band[a] < band[b];
                          return was[a].left < was[b].left;
                      });
    const auto anchor = boundsOf (g, groups[main], old);

    std::vector<Point> out (g.nodes.size());
    float cursorX = anchor.left, bandTop = anchor.top, bandBottom = anchor.top;
    for (const Index gi : order)
    {
        auto at = ComponentLayout (g, groups[gi], opt).run();
        const auto b = boundsOf (g, groups[gi], at);
        const float w = b.right - b.left, h = b.bottom - b.top;
        if (cursorX > anchor.left && cursorX + w - anchor.left > opt.wrapWidth)
        {
            cursorX = anchor.left;
            bandTop = bandBottom + opt.rowPitch;
        }
        for (const int n : groups[gi])
            out[ix (n)] = { std::round (at[ix (n)].x - b.left + cursorX), std::round (at[ix (n)].y - b.top + bandTop) };
        cursorX += w + opt.componentGap;
        bandBottom = std::max (bandBottom, bandTop + h);
    }
    return out;
}

/** Fixed nodes stay; the others are placed one at a time from their cords. */
std::vector<Point> placeFree (const Graph& g, const Options& opt)
{
    auto at = current (g);
    const auto count = g.nodes.size();
    std::vector<bool> placed (count, false);
    for (Index n = 0; n < count; ++n)
        placed[n] = g.nodes[n].fixed;

    std::vector<Edge> edges;
    for (const auto& e : g.edges)
        if (validEdge (g, e))
            edges.push_back (e);

    auto overlapsAt = [&] (int n, float x, float y)
    {
        const float w = g.nodes[ix (n)].span();
        for (Index m = 0; m < count; ++m)
            if (static_cast<int> (m) != n && placed[m])
                if (std::abs (at[m].y - y) < boxHeight + 10.0f && x < at[m].x + g.nodes[m].span() + opt.gap && at[m].x < x + w + opt.gap)
                    return true;
        return false;
    };
    auto nearestFree = [&] (int n, float desired, float y)
    {
        if (! overlapsAt (n, desired, y))
            return desired;
        const float w = g.nodes[ix (n)].span();
        float best = desired, bestDistance = std::numeric_limits<float>::max();
        for (Index m = 0; m < count; ++m)
            if (static_cast<int> (m) != n && placed[m] && std::abs (at[m].y - y) < boxHeight + 10.0f)
                for (const float candidate : { at[m].x + g.nodes[m].span() + opt.gap, at[m].x - opt.gap - w })
                    if (! overlapsAt (n, candidate, y) && std::abs (candidate - desired) < bestDistance)
                        best = candidate, bestDistance = std::abs (candidate - desired);
        return best;
    };

    // Free nodes in an order where sources come before what they feed
    std::vector<int> pending;
    for (Index n = 0; n < count; ++n)
        if (! placed[n])
            pending.push_back (static_cast<int> (n));
    while (! pending.empty())
    {
        auto pick = pending.begin();
        for (auto it = pending.begin(); it != pending.end(); ++it)
        {
            const bool waits = std::any_of (edges.begin(), edges.end(), [&] (const Edge& e)
                                            { return e.to == *it && ! placed[ix (e.from)] && ! g.nodes[ix (e.from)].side
                                                  && std::find (pending.begin(), pending.end(), e.from) != pending.end(); });
            if (! waits)
            {
                pick = it;
                break;
            }
        }
        const int n = *pick;
        pending.erase (pick);
        const auto& node = g.nodes[ix (n)];

        // A side node: beside (or above) the first placed box it drives
        bool done = false;
        if (node.side)
            for (const auto& e : edges)
                if (e.from == n && placed[ix (e.to)])
                {
                    const auto& target = g.nodes[ix (e.to)];
                    float x = 0.0f, y = at[ix (e.to)].y;
                    if (target.side)
                    {
                        x = inletX (target, at[ix (e.to)].x, e.toPort) - outletX (node, 0.0f, e.fromPort);
                        y -= opt.rowPitch;
                    }
                    else
                        x = at[ix (e.to)].x + target.span() + opt.gap;
                    while (overlapsAt (n, x, y))
                        x += 10.0f;
                    at[ix (n)] = { std::round (x), y };
                    done = true;
                    break;
                }
        if (done)
        {
            placed[ix (n)] = true;
            continue;
        }

        float sum = 0.0f, weight = 0.0f, y = 0.0f;
        bool fromAbove = false, fromBelow = false;
        float above = std::numeric_limits<float>::lowest(), below = std::numeric_limits<float>::max();
        for (const auto& e : edges)
        {
            // Modulators sit beside what they drive: they don't set a box's row
            if ((e.to == n && g.nodes[ix (e.from)].side) || (e.from == n && g.nodes[ix (e.to)].side))
                continue;
            const float w = e.fromPort == 0 && e.toPort == 0 ? 4.0f : 1.0f;
            if (e.to == n && placed[ix (e.from)])
            {
                const auto& src = g.nodes[ix (e.from)];
                sum += w * (outletX (src, at[ix (e.from)].x, e.fromPort) - inletX (node, 0.0f, e.toPort));
                weight += w;
                above = std::max (above, at[ix (e.from)].y);
                fromAbove = true;
            }
            if (e.from == n && placed[ix (e.to)])
            {
                const auto& dst = g.nodes[ix (e.to)];
                sum += w * (inletX (dst, at[ix (e.to)].x, e.toPort) - outletX (node, 0.0f, e.fromPort));
                weight += w;
                below = std::min (below, at[ix (e.to)].y);
                fromBelow = true;
            }
        }
        float x = node.x;
        if (fromAbove)
            y = above + opt.rowPitch;
        else if (fromBelow)
            y = below - opt.rowPitch;
        else
        {
            // Nothing placed to go by: top row, right of everything
            float right = std::numeric_limits<float>::lowest(), top = std::numeric_limits<float>::max();
            for (Index m = 0; m < count; ++m)
                if (placed[m])
                    right = std::max (right, at[m].x + g.nodes[m].span()), top = std::min (top, at[m].y);
            if (right > std::numeric_limits<float>::lowest())
                x = right + opt.componentGap, y = top;
            else
                y = node.y;
        }
        // No room under its source: what it feeds (and what follows) moves down a row
        if (fromAbove && fromBelow && below < y + opt.rowPitch)
        {
            const float shift = y + opt.rowPitch - below;
            std::vector<bool> moved (count, false);
            std::vector<int> stack { n };
            while (! stack.empty())
            {
                const int m = stack.back();
                stack.pop_back();
                for (const auto& e : edges)
                    if (e.from == m && e.to != n && ! moved[ix (e.to)] && at[ix (e.to)].y >= y - 0.5f * opt.rowPitch)
                    {
                        moved[ix (e.to)] = true;
                        at[ix (e.to)].y += shift;
                        stack.push_back (e.to);
                    }
            }
        }
        if (weight > 0.0f)
            x = sum / weight;
        x = nearestFree (n, x, y);
        at[ix (n)] = { std::round (x), y };
        placed[ix (n)] = true;
    }
    return at;
}

/** Proper intersection of two segments (touching ends don't count). */
bool segmentsCross (Point a, Point b, Point c, Point d)
{
    auto orient = [] (Point p, Point q, Point r)
    {
        const double v = static_cast<double> (q.x - p.x) * static_cast<double> (r.y - p.y)
                       - static_cast<double> (q.y - p.y) * static_cast<double> (r.x - p.x);
        return v > 1.0e-6 ? 1 : (v < -1.0e-6 ? -1 : 0);
    };
    const int o1 = orient (a, b, c), o2 = orient (a, b, d), o3 = orient (c, d, a), o4 = orient (c, d, b);
    return o1 * o2 < 0 && o3 * o4 < 0;
}
} // namespace

namespace
{
/** A selection: the free boxes laid out as their own graph, then moved clear of the fixed ones. */
std::vector<Point> tidyGroup (const Graph& g, const Options& opt)
{
    Graph sub;
    std::vector<int> subOf (g.nodes.size(), -1);
    std::vector<Index> original;
    for (Index n = 0; n < g.nodes.size(); ++n)
        if (! g.nodes[n].fixed)
        {
            subOf[n] = static_cast<int> (sub.nodes.size());
            original.push_back (n);
            sub.nodes.push_back (g.nodes[n]);
        }
    for (const auto& e : g.edges)
        if (validEdge (g, e) && subOf[ix (e.from)] >= 0 && subOf[ix (e.to)] >= 0)
            sub.edges.push_back ({ subOf[ix (e.from)], e.fromPort, subOf[ix (e.to)], e.toPort });
    const auto laid = tidyAll (sub, opt);

    auto out = current (g);
    const float margin = opt.gap * 0.5f;
    // Clear = no box on a fixed box, and no cord of the group through one
    auto cordThrough = [] (Point a, Point b, float left, float top, float right, float bottom)
    {
        auto inside = [&] (Point q) { return q.x > left && q.x < right && q.y > top && q.y < bottom; };
        if (inside (a) || inside (b))
            return true;
        const Point c[] = { { left, top }, { right, top }, { right, bottom }, { left, bottom } };
        for (int k = 0; k < 4; ++k)
            if (segmentsCross (a, b, c[k], c[(k + 1) % 4]))
                return true;
        return false;
    };
    auto clearAt = [&] (float dx, float dy)
    {
        for (Index k = 0; k < original.size(); ++k)
        {
            const float x = laid[k].x + dx, y = laid[k].y + dy, w = sub.nodes[k].span();
            for (Index m = 0; m < g.nodes.size(); ++m)
                if (g.nodes[m].fixed && x < out[m].x + g.nodes[m].span() + margin && out[m].x < x + w + margin
                    && y < out[m].y + boxHeight + margin && out[m].y < y + boxHeight + margin)
                    return false;
        }
        for (const auto& e : sub.edges)
        {
            const auto &f = sub.nodes[ix (e.from)], &t = sub.nodes[ix (e.to)];
            const Point a { outletX (f, laid[ix (e.from)].x + dx, e.fromPort), laid[ix (e.from)].y + dy + boxHeight };
            const Point b { inletX (t, laid[ix (e.to)].x + dx, e.toPort), laid[ix (e.to)].y + dy };
            for (Index m = 0; m < g.nodes.size(); ++m)
                if (g.nodes[m].fixed && cordThrough (a, b, out[m].x, out[m].y, out[m].x + g.nodes[m].span(), out[m].y + boxHeight))
                    return false;
        }
        return true;
    };
    float dx = 0.0f, dy = 0.0f;
    if (! clearAt (0.0f, 0.0f))
        for (float d = 10.0f; d < 5000.0f; d += 10.0f)
        {
            if (clearAt (d, 0.0f)) { dx = d; break; }
            if (clearAt (0.0f, d)) { dy = d; break; }
            if (clearAt (-d, 0.0f)) { dx = -d; break; }
            if (clearAt (0.0f, -d)) { dy = -d; break; }
        }
    for (Index k = 0; k < original.size(); ++k)
        out[original[k]] = { laid[k].x + dx, laid[k].y + dy };
    return out;
}
} // namespace

std::vector<Point> tidy (const Graph& graph, const Options& options)
{
    const auto fixed = std::count_if (graph.nodes.begin(), graph.nodes.end(), [] (const Node& n) { return n.fixed; });
    if (fixed == 0)
        return tidyAll (graph, options);
    const auto free = static_cast<long> (graph.nodes.size()) - fixed;
    return options.placeOnly || free <= 1 ? placeFree (graph, options) : tidyGroup (graph, options);
}

int crossings (const Graph& graph, const std::vector<Point>& at)
{
    struct Segment
    {
        int from, to;
        Point a, b;
    };
    std::vector<Segment> segs;
    for (const auto& e : graph.edges)
    {
        if (! validEdge (graph, e))
            continue;
        const auto &f = graph.nodes[ix (e.from)], &t = graph.nodes[ix (e.to)];
        segs.push_back ({ e.from, e.to, { outletX (f, at[ix (e.from)].x, e.fromPort), at[ix (e.from)].y + boxHeight },
                          { inletX (t, at[ix (e.to)].x, e.toPort), at[ix (e.to)].y } });
    }
    int total = 0;
    for (Index i = 0; i < segs.size(); ++i)
        for (Index j = i + 1; j < segs.size(); ++j)
        {
            const auto &s = segs[i], &q = segs[j];
            if (s.from == q.from || s.from == q.to || s.to == q.from || s.to == q.to)
                continue;
            if (segmentsCross (s.a, s.b, q.a, q.b))
                ++total;
        }
    return total;
}

int overlaps (const Graph& graph, const std::vector<Point>& at, float margin)
{
    int total = 0;
    for (Index i = 0; i < graph.nodes.size(); ++i)
        for (Index j = i + 1; j < graph.nodes.size(); ++j)
        {
            const auto &a = at[i], &b = at[j];
            if (a.x < b.x + graph.nodes[j].span() + margin && b.x < a.x + graph.nodes[i].span() + margin && a.y < b.y + boxHeight + margin
                && b.y < a.y + boxHeight + margin)
                ++total;
        }
    return total;
}

} // namespace tubarig::layout
