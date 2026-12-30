// SPDX-License-Identifier: GPL-2.0-or-later
#include "UnderpassBiome.h"
#include "BiomePaint.h"
#include "Canvas.h"
#include "DraftingBiome.h"
#include "RoutePaint.h"
#include "app/ui/Theme.h"

#include <algorithm>
#include <cmath>

namespace tubarig
{

using namespace biomepaint;

namespace
{
constexpr float eps = 1.0e-4f;

// A collar's rectangle: 8z x 5z centred on the port anchor, narrowed to the pitch less a pixel
yup::Rectangle<float> collarOf (yup::Point<float> c, float z, float pitch, float px)
{
    const float w = std::max (px, std::min (8.0f * z, pitch - px)), h = 5.0f * z;
    return { c.getX() - w * 0.5f, c.getY() - h * 0.5f, w, h };
}
} // namespace

UnderpassBiome::UnderpassBiome()
    : faces (YuiStampCache::shared ("underpass.yui", "UnderpassFace"))
    , font (yup::ApplicationTheme::getGlobalTheme()->getDefaultMonospaceFont())
{
}

yup::ThemePalette UnderpassBiome::paletteFor (const biome::BiomeColors& c, bool dark)
{
    // Drafting's roles and custom colours, plus the light and shade the bevel and shadow use.
    // Keep in step with the list at the top of underpass.yui.
    auto p = DraftingBiome::paletteFor (c, dark);
    p.setCustomColor ("shadow", yup::Color (0xff000000u));
    p.setCustomColor ("highlight", yup::Color (0xffffffffu));
    return p;
}

void UnderpassBiome::syncAppearance (const BiomeFrame& f) const
{
    if (faces->getRevision() != biome::appearanceRevision())
        faces->setAppearance (biome::appearanceRevision(), paletteFor (f.colors, theme::mode() != theme::Mode::light));
}

//==============================================================================
void UnderpassBiome::paintSurface (const BiomeFrame& f, const CanvasViewport&) const
{
    // Matte, uninterrupted: the faces and their shadows carry the depth
    syncAppearance (f);
    f.g.setFillColor (f.colors.paper);
    f.g.fillAll();
}

//==============================================================================
void UnderpassBiome::layStreets (const BiomeFrame& f, const CordGeometry& geo) const
{
    const auto& runs = geo.runs();
    const auto& wires = geo.cords();
    const float z = f.zoom;
    // At overview a bridge would be a pixel high: the lower cable just stops short
    const float height = z < 0.75f ? 0.0f : bridgeHeight;

    streets.resize (pass.count);
    for (auto& street : streets)
    {
        street.bridges.clear();
        street.cuts.clear();
        street.nodes.clear();
        street.junctions.clear();
    }

    // Every crossing once. The more level cable goes over; two as steep keep the paint order.
    for (std::size_t i = 0; i < pass.count; ++i)
        for (const auto& cross : runs[i].crossings)
        {
            const auto j = cross.other;
            if (j <= i || j >= pass.count)
                continue;
            const auto *ri = geo.route (static_cast<int> (i)), *rj = geo.route (static_cast<int> (j));
            if (ri == nullptr || rj == nullptr)
                continue;
            const float di = cross.t * ri->length, dj = cross.otherT * rj->length;
            const auto ki = routeSegmentAt (*ri, di), kj = routeSegmentAt (*rj, dj);
            // Cables of one outlet or inlet meet at a junction, where they join
            const bool kin = (wires[i].from == wires[j].from && wires[i].fromPort == wires[j].fromPort)
                          || (wires[i].to == wires[j].to && wires[i].toPort == wires[j].toPort);
            const auto atCorner = [] (const CordRoute& r, std::size_t k, float d)
            { return std::min (d - r.points[k].distance, r.points[k + 1].distance - d) < 0.75f; };
            if (kin && (atCorner (*ri, ki, di) || atCorner (*rj, kj, dj)))
                continue;
            const auto levelness = [] (const CordRoute& r, std::size_t k)
            {
                const auto p = r.points[k].position, q = r.points[k + 1].position;
                return std::abs (q.x - p.x) / (r.points[k + 1].distance - r.points[k].distance);
            };
            const float li = levelness (*ri, ki), lj = levelness (*rj, kj);
            const bool over = std::abs (li - lj) > 0.1f ? li > lj : pass.rank (geo, i) > pass.rank (geo, j);
            const auto upper = over ? i : j, lower = over ? j : i;
            const auto& ru = over ? *ri : *rj;
            const auto ku = over ? ki : kj;
            const float du = over ? di : dj, dl = over ? dj : di;

            // The bridge: up, level across, down; all of it on the straight piece
            const float across = (0.5f * pass.env[lower] + 1.0f) / z, reach = across + bridgeRamp;
            const float room = std::min (du - ru.points[ku].distance, ru.points[ku + 1].distance - du);
            const float up = height * std::clamp ((room - across) / bridgeRamp, 0.0f, 1.0f) * (std::max (li, lj) > 0.99f ? 1.0f : 0.0f);
            if (up > 0.0f)
                streets[upper].bridges.push_back ({ du - std::min (room, reach), du + std::min (room, reach), up });
            streets[lower].cuts.push_back ({ dl, upper, up, cross.sinAngle });
        }

    for (std::size_t i = 0; i < pass.count; ++i)
    {
        const auto* r = geo.route (static_cast<int> (i));
        if (r == nullptr || r->points.size() < 2)
            continue;
        auto& street = streets[i];
        // Bridges that meet become one, over all they cross
        auto& bridges = street.bridges;
        std::sort (bridges.begin(), bridges.end(), [] (const Bridge& p, const Bridge& q) { return p.from < q.from; });
        std::size_t n = 0;
        for (const auto& b : bridges)
        {
            if (n > 0 && b.from < bridges[n - 1].to + 1.0f)
            {
                bridges[n - 1].to = std::max (bridges[n - 1].to, b.to);
                bridges[n - 1].height = std::min (bridges[n - 1].height, b.height);
            }
            else
                bridges[n++] = b;
        }
        bridges.resize (n);

        // The centre line in screen px: bends and ramps finely enough for the zoom
        const int steps = std::clamp (static_cast<int> (std::ceil (2.5f * z)), 3, 10);
        const auto lift = [&] (float d)
        {
            for (const auto& b : bridges)
                if (d > b.from && d < b.to)
                {
                    const float t = std::clamp (std::min (d - b.from, b.to - d) / std::min (bridgeRamp, 0.5f * (b.to - b.from)), 0.0f, 1.0f);
                    return b.height * t * t * (3.0f - 2.0f * t);
                }
            return 0.0f;
        };
        const auto add = [&] (float d, CordPoint p) { street.nodes.push_back ({ d, f.project ({ p.x, p.y - lift (d) }) }); };
        std::size_t b = 0;
        add (0.0f, r->points.front().position);
        for (std::size_t k = 0; k + 1 < r->points.size(); ++k)
        {
            const float d0 = r->points[k].distance, d1 = r->points[k + 1].distance;
            const auto curve = routeCurve (*r, k);
            if (! curve.isStraight (0.001f))
                for (int m = 1; m < steps; ++m)
                {
                    const float t = static_cast<float> (m) / static_cast<float> (steps);
                    add (std::lerp (d0, d1, t), curve.at (t));
                }
            for (; b < bridges.size() && bridges[b].from < d1; ++b)
            {
                const auto& bridge = bridges[b];
                const float ramp = std::min (bridgeRamp, 0.5f * (bridge.to - bridge.from));
                const auto at = [&] (float d) { add (d, RouteCurve::mix (curve.a, curve.b, (d - d0) / (d1 - d0))); };
                for (int m = 0; m <= steps; ++m)
                    at (bridge.from + ramp * static_cast<float> (m) / static_cast<float> (steps));
                for (int m = 0; m <= steps; ++m)
                    at (bridge.to - ramp + ramp * static_cast<float> (m) / static_cast<float> (steps));
            }
            add (d1, r->points[k + 1].position);
            // A corner without a tangent: the outlet's (or inlet's) cables part (or meet) here
            if (k + 2 < r->points.size() && r->points[k + 1].tangent.x == 0.0f && r->points[k + 1].tangent.y == 0.0f)
                street.junctions.push_back (d1);
        }
    }
}

void UnderpassBiome::Street::run (yup::Path& p, float from, float to, float rail, const float* pattern, int count, float z) const
{
    if (nodes.size() < 2 || to <= from)
        return;
    const auto after = [&] (float d)
    {
        const auto it = std::upper_bound (nodes.begin(), nodes.end(), d, [] (float v, const Node& n) { return v < n.d; });
        return std::clamp<std::size_t> (static_cast<std::size_t> (it - nodes.begin()), 1, nodes.size() - 1);
    };
    const auto normalOf = [&] (std::size_t k)  // of the piece that ends at node k
    {
        const auto d = nodes[k].at - nodes[k - 1].at;
        const float len = std::hypot (d.getX(), d.getY());
        return len > 0.0f ? yup::Point<float> (-d.getY() / len, d.getX() / len) : yup::Point<float>();
    };
    const auto place = [&] (std::size_t k, float d)
    {
        const auto &a = nodes[k - 1], &b = nodes[k];
        const float t = b.d > a.d ? std::clamp ((d - a.d) / (b.d - a.d), 0.0f, 1.0f) : 0.0f;
        const auto at = a.at + (b.at - a.at) * t;
        return rail == 0.0f ? at : at + normalOf (k) * rail;
    };
    const auto span = [&] (float d0, float d1)
    {
        auto k = after (d0);
        p.moveTo (place (k, d0));
        for (; k + 1 < nodes.size() && nodes[k].d < d1; ++k)
        {
            if (rail == 0.0f)
                p.lineTo (nodes[k].at);
            else
            {
                // Mitred, so both rails stay parallel round a corner
                const auto m = normalOf (k), n = normalOf (k + 1);
                const auto sum = m + n;
                const float square = sum.getX() * sum.getX() + sum.getY() * sum.getY();
                p.lineTo (nodes[k].at + (square > 0.5f ? sum * (2.0f * rail / square) : n * rail));
            }
        }
        p.lineTo (place (k, d1));
    };
    if (count == 0)
        return span (from, to);
    float period = 0.0f;
    for (int k = 0; k < count; ++k)
        period += pattern[k] / z;
    float m = std::fmod (from, period);
    int k = 0;
    while (m >= pattern[k] / z)
    {
        m -= pattern[k] / z;
        k = (k + 1) % count;
    }
    for (float pos = from; pos < to;)
    {
        const float end = std::min (to, pos + pattern[k] / z - m);
        if (k % 2 == 0)
            span (pos, end);
        if (! (end > pos))
            break;
        pos = end;
        m = 0.0f;
        k = (k + 1) % count;
    }
}

void UnderpassBiome::paintCords (const BiomeFrame& f, const CordGeometry& geo, const CordFeedback& fb) const
{
    auto& g = f.g;
    const auto& runs = geo.runs();
    const auto& wires = geo.cords();
    const float z = f.zoom, s = strokeScale (z);
    const float clearance = crossingClearance (z, f.highContrast);
    // Shade bands where a cable dives under a face or a bridge; a hard, clean interruption in High
    // Contrast and at overview (it reads sharper there). Behind a face the cable is simply hidden.
    const bool shadeZoom = ! f.highContrast && z >= 0.75f;
    const float underPad = f.highContrast ? 2.0f : 0.75f;
    const auto& c = f.colors;

    segments = geo.routeSegmentCount();
    crossings = geo.crossingCount();
    rebuildMs = geo.lastRebuildMs();

    pass.prepare (geo, fb, s, Widths { audioWidth });
    layStreets (f, geo);

    // audio < control < mod (CordGeometry's order), then whatever is selected, pointed or dropped
    // on. Faded ones first: a cable they share a street with is painted over them.
    order.clear();
    for (const bool faded : { true, false })
        for (const auto i : pass.order)
            if (pass.lifted[i] == 0 && wires[i].faded == faded)
                order.push_back (i);
    const auto plain = order.size();
    for (const auto i : pass.order)
        if (pass.lifted[i] != 0)
            order.push_back (i);

    // The bridges' shadows, down and to the right like the faces'
    const auto paintShadows = [&]
    {
        if (! shadeZoom)
            return;
        strokes.clear();
        for (const auto& street : streets)
            for (const auto& b : street.bridges)
            {
                const auto at = [&] (float d)
                {
                    const auto it = std::lower_bound (street.nodes.begin(), street.nodes.end(), d, [] (const Street::Node& n, float v) { return n.d < v; });
                    return it->at.getX();
                };
                const float y = std::lower_bound (street.nodes.begin(), street.nodes.end(), b.from, [] (const Street::Node& n, float v) { return n.d < v; })->at.getY();
                const float x0 = at (b.from), x1 = at (b.to), in = x1 > x0 ? 2.0f * z : -2.0f * z;
                strokes.moveTo (x0 + in + 0.75f * z, y + 1.25f * z);
                strokes.lineTo (x1 - in + 0.75f * z, y + 1.25f * z);
            }
        if (strokes.isEmpty())
            return;
        g.setStrokeColor (yup::Color (0xff000000u).withAlpha (theme::mode() != theme::Mode::light ? 0.50f : 0.13f));
        g.setStrokeWidth (audioWidth * s);
        g.strokePath (strokes);
    };

    g.setStrokeCap (yup::StrokeCap::Butt);
    g.setStrokeJoin (yup::StrokeJoin::Round);
    for (std::size_t position = 0; position <= order.size(); ++position)
    {
        if (position == plain)
            paintShadows();
        if (position == order.size())
            break;
        const auto i = order[position];
        const auto& run = runs[i];
        const auto& wire = wires[i];
        const auto& street = streets[i];
        const auto* route = geo.route (static_cast<int> (i));
        const float L = run.length, len = L * z;
        if (route == nullptr || street.nodes.size() < 2 || len < 0.5f)
            continue;  // missing box, or both ports in one place

        const bool selected = static_cast<int> (i) == fb.selected, traced = static_cast<int> (i) == fb.traced;
        const bool hovered = contains (fb.hoverCords, i), allowed = hovered && contains (fb.dropCords, i);
        const bool strong = selected || traced || hovered;
        const float width = pass.width[i], env = pass.env[i];
        const auto base = wire.style == Style::mod ? c.mod : (wire.style == Style::audio ? c.audio : c.control);
        const auto colour = hovered ? (allowed ? c.selection : c.error)
                          : selected ? c.selection
                          : (wire.faded && ! traced ? c.faded : base);

        // 1. Where it shows: not behind faces, nor under the cables that cross over it (a lifted
        //    cable lies on top of them). Every crossing is square, so a gap with butt ends is exact;
        //    under a bridge the gap is up where the bridge is.
        hidden.clear();
        const float pad = underPad / len;
        for (const auto& o : run.occlusions)
            hidden.push_back ({ o.enter - pad, o.exit + pad });
        if (! strong)
            for (const auto& cut : street.cuts)
            {
                const float half = CordGeometry::halfGap (pass.env[cut.upper], env, clearance, 1.0f) / (z * std::max (cut.sinAngle, 0.5f));
                const auto k = routeSegmentAt (*route, cut.d);
                const bool downwards = route->points[k + 1].position.y > route->points[k].position.y;
                const float d = cut.d + (downwards ? -cut.height : cut.height);
                hidden.push_back ({ (d - half) / L, (d + half) / L });
            }
        CordGeometry::visibleSegments (hidden, visible);
        if (visible.empty())
            continue;

        // 2. The shade at each end that meets a face or a bridge: three bands over L = min (8s, run / 4),
        //    the same ramp diving in and coming out. Runs under 8 px, lifted cords and HC / overview: none.
        spans.clear();
        for (const auto r : visible)
        {
            const float r0 = r.enter * L, r1 = r.exit * L, lr = r1 - r0;
            const bool fromFace = r.enter > eps, intoFace = r.exit < 1.0f - eps;
            if (! shadeZoom || strong || lr * z < 8.0f || ! (fromFace || intoFace))
            {
                spans.push_back ({ r0, r1, 0 });
                continue;
            }
            // The shade never reaches round a bend: the cable goes under where it is straight
            const auto &p0 = route->points[routeSegmentAt (*route, r0) + 1], &p1 = route->points[routeSegmentAt (*route, r1)];
            const float bandL = std::min ({ 8.0f * s / z, 0.25f * lr, fromFace ? p0.distance - r0 : lr, intoFace ? r1 - p1.distance : lr }), step = bandL / 3.0f;
            float p = r0;
            if (fromFace)
                for (int j = 0; j < 3; ++j, p += step)
                    spans.push_back ({ p, p + step, 3 - j });
            const float q = intoFace ? r1 - bandL : r1;
            spans.push_back ({ p, q, 0 });
            if (intoFace)
                for (int j = 0; j < 3; ++j)
                    spans.push_back ({ q + static_cast<float> (j) * step, q + static_cast<float> (j + 1) * step, j + 1 });
        }

        // 3. A lifted cord: a 2 px paper casing first, so it reads above whatever it meets
        if (strong)
        {
            strokes.clear();
            for (const auto v : visible)
                street.run (strokes, v.enter * L, v.exit * L, 0.0f, nullptr, 0, z);
            g.setStrokeColor (c.paper);
            g.setStrokeWidth (env + 2.0f * std::max (clearance, 2.0f));
            g.strokePath (strokes);
        }

        // 4. The cable, one path per shade level, dashes in phase with the outlet across every gap
        float pattern[4];
        const int count = patternOf (wire.style, s, f.nonColor, pattern);
        for (auto& p : levels)
            p.clear();
        for (const auto& span : spans)
        {
            auto& path = levels[static_cast<std::size_t> (span.level)];
            if (wire.style == Style::doubled)
            {
                street.run (path, span.from, span.to, 1.5f * s, nullptr, 0, z);
                street.run (path, span.from, span.to, -1.5f * s, nullptr, 0, z);
            }
            else
                street.run (path, span.from, span.to, 0.0f, pattern, count, z);
        }
        g.setStrokeWidth (width);
        for (std::size_t level = 0; level < levels.size(); ++level)
        {
            if (levels[level].isEmpty())
                continue;
            g.setStrokeColor (level == 0 ? colour : mix (colour, c.paper, 1.0f - bandBrightness (3 - static_cast<int> (level))));
            g.strokePath (levels[level]);
        }

        // 5. Junctions: a dot where the cables of one outlet part, or those of one inlet meet. Without
        //    one, two cables only cross.
        if (! street.junctions.empty())
        {
            const float r = 0.5f * env + (z < 0.75f ? 0.75f : 1.25f) * s;
            // On a street that isn't faded, a faded cable's junction isn't either
            const bool bright = ! strong && wire.faded && std::any_of (wires.begin(), wires.end(), [&] (const CordGeometry::Cord& other)
            {
                return ! other.faded && ((other.from == wire.from && other.fromPort == wire.fromPort) || (other.to == wire.to && other.toPort == wire.toPort));
            });
            g.setFillColor (bright ? base : colour);
            for (const float d : street.junctions)
                if (visibleAt (visible, d / L))
                {
                    const auto at = f.project (geo.sampleAtDistance (static_cast<int> (i), d).position);
                    g.fillEllipse (at.getX() - r, at.getY() - r, 2.0f * r, 2.0f * r);
                }
        }

        // 6. Plug sleeves, only where the cord really ends on a port (not where it passes under a
        //    face): a brighter, wider solid sleeve along its first and last min (6s, len / 5) px
        const bool atOutlet = visible.front().enter <= eps, atInlet = visible.back().exit >= 1.0f - eps;
        if (atOutlet || atInlet)
        {
            // never round the first or last bend
            const auto& pts = route->points;
            const float straight = pts.size() > 2 ? std::min (pts[1].distance, L - pts[pts.size() - 2].distance) : L;
            const float sleeve = std::min ({ 6.0f * s / z, 0.2f * L, 4.0f, std::max (3.0f, straight) });
            strokes.clear();
            if (atOutlet)
                street.run (strokes, 0.0f, std::min (visible.front().exit * L, sleeve), 0.0f, nullptr, 0, z);
            if (atInlet)
                street.run (strokes, std::max (visible.back().enter * L, L - sleeve), L, 0.0f, nullptr, 0, z);
            g.setStrokeColor (strong ? colour : (wire.style == Style::mod ? c.mod : c.socket));
            g.setStrokeWidth (env + 1.25f * s);
            g.strokePath (strokes);
        }

        // Latency compensation off: PD's two ticks across the cord before the inlet, on the last
        // straight piece with room for both
        if (wire.uncompensated)
        {
            const auto ticks = ticksOf (len, z);
            g.setStrokeColor (colour);
            g.setStrokeWidth (std::max (1.0f, s));
            float centre = len - ticks.back;
            const float room = ticks.gap + z;
            const auto& pts = route->points;
            for (std::size_t k = pts.size() - 1; k > 0; --k)
                if (const float lo = pts[k - 1].distance * z, hi = pts[k].distance * z; hi - lo >= 2.0f * room && lo + room <= len - ticks.back)
                {
                    centre = std::min (centre, hi - room);
                    break;
                }
            for (const float t : { -ticks.gap, ticks.gap })
            {
                const auto p = placeOn (f, geo, i, centre - t);
                g.strokeLine (p.at + p.normal * ticks.half, p.at - p.normal * ticks.half);
            }
        }

        // The faded marker (without colour), and where a dragged box would go in
        paintRouteMarkers (f, geo, fb, i, *route, visible, len, s, colour, wire.faded && ! strong && f.nonColor, hovered, allowed);
    }
    g.setStrokeJoin (yup::StrokeJoin::Miter);
}

//==============================================================================
void UnderpassBiome::paintBox (const BiomeFrame& f, const BoxPaintState& st) const
{
    lastStamped = false;
    if (st.ports != nullptr && masksFit (*st.ports) && faces->isReady())
    {
        const float z = f.zoom, zb = YuiStampCache::bucketFor (z);
        const int kb = YuiStampCache::bucketIndex (z);
        const float scale = YuiStampCache::scaleOf (f.g);
        const float canvasW = st.bounds.getWidth() / z, canvasH = st.bounds.getHeight() / z;
        const int connIn = maskOf (st.ports->inputs, true), connOut = maskOf (st.ports->outputs, true);
        const int modIn = maskOf (st.ports->inputs, false), modOut = maskOf (st.ports->outputs, false);
        const auto key = YuiStampCache::faceKey (canvasW, canvasH, st.box.numInputs, st.box.numOutputs, modIn, modOut, connIn, connOut,
                                                 YuiStampCache::faceFlags (st.selected, st.box.error), kb, scale);
        // Shadow (<= 2z), collars (2.5z out), brackets and the error badge (8.5 px up-left)
        const float margin = std::ceil (12.0f * std::max (1.0f, zb));
        lastStamped = faces->stamp (f.g, key, { canvasW * zb, canvasH * zb }, margin, st.bounds, [&] (yup::Component& comp)
        {
            comp.setProperty ("z", static_cast<double> (zb));
            comp.setProperty ("px", static_cast<double> (1.0f / std::max (0.5f, scale)));
            comp.setProperty ("selected", st.selected);
            comp.setProperty ("error", st.box.error);
            comp.setProperty ("highContrast", f.highContrast);
            comp.setProperty ("nonColor", f.nonColor);
            comp.setProperty ("numInputs", st.box.numInputs);
            comp.setProperty ("numOutputs", st.box.numOutputs);
            comp.setProperty ("modInMask", modIn);
            comp.setProperty ("modOutMask", modOut);
            comp.setProperty ("connInMask", connIn);
            comp.setProperty ("connOutMask", connOut);
        });
    }
    if (! lastStamped)
    {
        ++nativeFaces;
        paintFaceNative (f, st);
    }
}

void UnderpassBiome::paintPorts (const BiomeFrame& f, const BoxPaintState& st, const BoxPorts& ports) const
{
    if (! lastStamped)
        paintPortsNative (f, st, ports);
}

// The native copy of underpass.yui's face (used when YUI can't load or there is no GPU canvas)
void UnderpassBiome::paintFaceNative (const BiomeFrame& f, const BoxPaintState& st) const
{
    auto& g = f.g;
    const auto& c = f.colors;
    const auto r = st.bounds;
    const float z = f.zoom, s = std::max (1.0f, z);
    const bool hc = f.highContrast, dark = theme::mode() != theme::Mode::light;
    const float radius = cornerRadius (z);
    const float edgeW = hc ? 1.25f : (st.selected || st.box.error ? 1.5f : 1.0f);
    const yup::Color black (0xff000000u), white (0xffffffffu);

    if (! hc)
    {
        const float k = std::clamp (z, 0.55f, 1.4f);
        const auto shadow = [&] (float dx, float dy, float e, float alpha)
        {
            g.setFillColor (black.withAlpha (alpha));
            g.fillRoundedRect (r.getX() + dx - e, r.getY() + dy - e, r.getWidth() + 2.0f * e, r.getHeight() + 2.0f * e, radius + e);
        };
        if (z >= 0.75f)
        {
            const float cx = std::min (k, 2.0f * z - 1.0f), cy = std::min (2.0f * k, 2.0f * z - 1.0f);
            shadow (cx, cy, std::max (0.0f, std::min ({ 1.0f, cx, cy })), dark ? 0.20f : 0.09f);
        }
        const float kx = 0.5f * k, ky = std::min (k, 2.0f * z - 0.5f);
        shadow (kx, ky, std::max (0.0f, std::min ({ 0.5f, kx, ky })), dark ? 0.30f : 0.16f);
    }

    g.setFillColor (c.face);
    g.fillRoundedRect (r, radius);

    if (! hc && z >= 0.6f)
    {
        const float m = std::max (radius, edgeW), in = edgeW + 0.5f;
        g.setStrokeWidth (1.0f);
        g.setStrokeColor (white.withAlpha (dark ? 0.22f : 0.65f));
        g.strokeLine (r.getX() + m, r.getY() + in, r.getRight() - m, r.getY() + in);
        g.strokeLine (r.getX() + in, r.getY() + m, r.getX() + in, r.getBottom() - m);
        g.setStrokeColor (black.withAlpha (0.20f));
        g.strokeLine (r.getX() + m, r.getBottom() - in, r.getRight() - m, r.getBottom() - in);
    }

    g.setStrokeColor (st.selected ? c.selection : (st.box.error ? c.error : c.outline));
    g.setStrokeWidth (edgeW);
    g.strokeRoundedRect (r.reduced (edgeW * 0.5f), std::max (0.0f, radius - edgeW * 0.5f));

    const float inner = 2.5f * s;
    if (hc || st.box.error)
    {
        g.setStrokeColor (st.box.error ? c.error : c.detail);
        g.setStrokeWidth (hc ? (st.box.error ? 1.25f : 0.75f) : 1.0f);
        g.strokeRoundedRect (r.reduced (inner), std::max (0.0f, radius - inner));
    }
    if (st.box.error && (f.nonColor || hc))
    {
        const float badge = 7.0f * s;
        const yup::Rectangle<float> bb (r.getX() - badge - 1.5f * s, r.getY() - badge - 1.5f * s, badge, badge);
        g.setFillColor (c.error);
        g.fillRoundedRect (bb, 1.5f * s);
        g.setFillColor (c.face);
        g.fillRect (bb.getCenterX() - 0.75f * s, bb.getY() + 1.2f * s, 1.5f * s, badge * 0.38f);
        g.fillRect (bb.getCenterX() - 0.75f * s, bb.getBottom() - 2.4f * s, 1.5f * s, 1.4f * s);
    }
    if (st.selected)
    {
        if (hc)
        {
            g.setStrokeColor (c.focus);
            g.setStrokeWidth (1.0f);
            g.strokeRoundedRect (r.enlarged (1.0f), radius + 1.0f);
        }
        const float o = hc ? 3.0f : 2.0f, kk = 5.0f;
        const float x0 = r.getX() - o, y0 = r.getY() - o, x1 = r.getRight() + o, y1 = r.getBottom() + o;
        yup::Path p;
        p.moveTo (x0, y0 + kk); p.lineTo (x0, y0); p.lineTo (x0 + kk, y0);
        p.moveTo (x1 - kk, y0); p.lineTo (x1, y0); p.lineTo (x1, y0 + kk);
        p.moveTo (x1, y1 - kk); p.lineTo (x1, y1); p.lineTo (x1 - kk, y1);
        p.moveTo (x0 + kk, y1); p.lineTo (x0, y1); p.lineTo (x0, y1 - kk);
        g.setStrokeColor (c.selection);
        g.setStrokeWidth (1.5f);
        g.setStrokeCap (yup::StrokeCap::Square);
        g.strokePath (p);
        g.setStrokeCap (yup::StrokeCap::Butt);
    }
}

void UnderpassBiome::paintPortsNative (const BiomeFrame& f, const BoxPaintState& st, const BoxPorts& ports) const
{
    auto& g = f.g;
    const auto& c = f.colors;
    const float z = f.zoom, s = std::max (1.0f, z), px = 1.0f / std::max (0.5f, f.displayScale);
    const bool hc = f.highContrast, dark = theme::mode() != theme::Mode::light;
    const float span = st.bounds.getWidth() - Canvas::portWidth * z;
    const float rimW = hc ? 1.25f : std::max (px, std::min (1.0f, z));
    const auto rim = hc ? c.ink : c.outline;
    const auto well = hc ? c.paper : c.recess;
    const auto hole = hc ? c.paper : yup::Color (0xff000000u).withAlpha (dark ? 0.55f : 0.22f);
    for (const bool input : { true, false })
    {
        const auto list = input ? ports.inputs : ports.outputs;
        const float pitch = list.size() <= 1 ? Canvas::portWidth * z : span / static_cast<float> (list.size() - 1);
        for (const auto& p : list)
        {
            const auto collar = collarOf (p.center, z, pitch, px);
            const float jackIn = std::max (px, std::min (1.5f * s, collar.getWidth() * 0.25f));
            if (p.modulation)
            {
                const float d = std::max (px, std::min (6.0f * z, pitch - px)), rr = d * 0.5f;
                const auto ring = yup::Rectangle<float> (p.center.getX() - rr, p.center.getY() - rr, d, d);
                g.setFillColor (well);
                g.fillEllipse (ring);
                g.setStrokeColor (c.mod);
                g.setStrokeWidth (rimW);
                g.strokeEllipse (ring.reduced (rimW * 0.5f));
                const float ri = std::max (px, rr - jackIn);
                g.setFillColor (p.connected ? c.mod : hole);
                g.fillEllipse (p.center.getX() - ri, p.center.getY() - ri, 2.0f * ri, 2.0f * ri);
                if (f.nonColor || hc)
                {
                    g.setStrokeColor (p.connected ? c.paper : c.mod);
                    g.setStrokeWidth (std::max (px, 0.3f * d));
                    g.strokeLine (p.center, p.center + yup::Point<float> (0.0f, input ? -rr : rr));
                }
                continue;
            }
            const float cr = std::min (1.5f * z, collar.getWidth() * 0.5f);
            g.setFillColor (well);
            g.fillRoundedRect (collar, cr);
            g.setStrokeColor (rim);
            g.setStrokeWidth (rimW);
            g.strokeRoundedRect (collar.reduced (rimW * 0.5f), std::max (0.0f, cr - rimW * 0.5f));
            g.setFillColor (p.connected ? c.socket : hole);
            g.fillRoundedRect (collar.reduced (jackIn), std::min (z, collar.getWidth() * 0.25f));
        }
    }
}

void UnderpassBiome::paintKeyCap (const BiomeFrame& f, const KeyCapState& k) const
{
    // A small raised key: ink with a paper letter (the selection colour while choosing)
    auto& g = f.g;
    const float radius = cornerRadius (f.zoom);
    if (! f.highContrast)
    {
        g.setFillColor (yup::Color (0xff000000u).withAlpha (theme::mode() != theme::Mode::light ? 0.30f : 0.16f));
        g.fillRoundedRect (k.bounds.translated (0.5f * f.zoom, std::min (f.zoom, 1.5f)), radius);
    }
    g.setFillColor (k.key == '?' ? f.colors.selection : f.colors.ink);
    g.fillRoundedRect (k.bounds, radius);
    g.setFillColor (f.colors.paper);
    g.fillFittedText (yup::String (std::string (1, k.key)), font.withHeight (11.0f * f.zoom), k.bounds, yup::Justification::center);
}

void UnderpassBiome::paintOverlayFeedback (const BiomeFrame& f, const OverlayState& o) const
{
    auto& g = f.g;
    const auto& c = f.colors;
    const float z = f.zoom;

    // The traced cord's two ends: a bright rim around each socket and a second, outer outline
    paintOverlay (f, o, font, Canvas::fontHeight, std::min (1.5f * z, cornerRadius (z)), [&] (yup::Point<float> p)
    {
        const auto collar = collarOf (p, z, 1.0e6f, 0.0f).enlarged (1.5f);
        g.setStrokeColor (c.selection);
        g.setStrokeWidth (1.5f);
        g.strokeRoundedRect (collar, 2.0f);
        g.setStrokeColor (f.highContrast ? c.focus : c.socket);
        g.setStrokeWidth (1.0f);
        g.strokeRoundedRect (collar.enlarged (2.25f), 3.0f);
    });
}

yup::String UnderpassBiome::describe() const
{
    const auto& st = faces->getStats();
    yup::String line;
    line << "yui=" << (faces->isReady() ? "ok" : "fallback") << " load=" << yup::String (faces->getLoadMs(), 1) << "ms"
         << " stamps: hits=" << yup::String (static_cast<yup::int64> (st.hits)) << " misses=" << yup::String (static_cast<yup::int64> (st.misses))
         << " entries=" << yup::String (static_cast<int> (st.entries)) << " mb=" << yup::String (static_cast<double> (st.bytes) / (1024.0 * 1024.0), 1)
         << " evicted=" << yup::String (static_cast<yup::int64> (st.evictions)) << " render=" << yup::String (st.renderMs, 1) << "ms"
         << " native-faces=" << yup::String (static_cast<yup::int64> (nativeFaces))
         << " segments=" << yup::String (static_cast<int> (segments)) << " crossings=" << yup::String (static_cast<int> (crossings))
         << " rebuild=" << yup::String (rebuildMs, 2) << "ms";
    if (! faces->isReady())
        line << " (" << faces->getError() << ")";
    return line;
}

void UnderpassBiome::resetStats()
{
    faces->resetStats();
    nativeFaces = 0;
}

} // namespace tubarig
