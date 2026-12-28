// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

// Painting along a routed cord, shared by the biomes on LoomRouter's paths (Loom, Mecha HUD,
// Cyberdeck, Callout): dashes and rails that follow the bends, and markers placed by arc length.

#include "app/canvas/BiomePaint.h"
#include "app/canvas/LoomRouter.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace tubarig::biomepaint
{
using RoutePt = yup::Point<float>;

/** Mitred unit normals (canvas units) at each vertex of a route, so a rail offset along them
    stays parallel through the bends. The mitre is limited to 2x. */
inline void vertexNormals (const CordRoute& r, std::vector<RoutePt>& out)
{
    const auto n = r.points.size();
    out.assign (n, RoutePt {});
    const auto segNormal = [&] (std::size_t k)
    {
        const auto a = r.points[k].position, b = r.points[k + 1].position;
        const float dx = b.x - a.x, dy = b.y - a.y, len = std::hypot (dx, dy);
        return len > 0.0f ? RoutePt (-dy / len, dx / len) : RoutePt {};
    };
    for (std::size_t j = 0; j < n; ++j)
    {
        const RoutePt before = j > 0 ? segNormal (j - 1) : RoutePt {}, after = j + 1 < n ? segNormal (j) : RoutePt {};
        RoutePt sum = before + after;
        const float len = std::hypot (sum.getX(), sum.getY());
        if (len <= 1.0e-6f)
        {
            out[j] = j + 1 < n ? after : before;
            continue;
        }
        sum = sum / len;
        const auto ref = j + 1 < n ? after : before;
        const float cosHalf = sum.getX() * ref.getX() + sum.getY() * ref.getY();
        out[j] = sum * (1.0f / std::max (0.5f, cosHalf));
    }
}

/** Walks a route in canvas units (arc length from the outlet) and emits screen-space paths along
    it, each vertex offset by `rail` canvas units along its mitred normal. */
struct RouteWalk
{
    const CordRoute& r;
    const std::vector<RoutePt>& normals;
    float rail;
    const BiomeFrame& f;

    std::size_t segmentAt (float d) const
    {
        const auto& pts = r.points;
        const auto it = std::upper_bound (pts.begin(), pts.end(), d, [] (float v, const RoutePoint& p) { return v < p.distance; });
        const auto k = static_cast<std::size_t> (std::max<std::ptrdiff_t> (0, (it - pts.begin()) - 1));
        return std::min (k, pts.size() - 2);
    }
    RoutePt vertex (std::size_t k) const { return f.project (r.points[k].position) + normals[k] * (rail * f.zoom); }
    RoutePt at (std::size_t k, float d) const
    {
        const float d0 = r.points[k].distance, d1 = r.points[k + 1].distance;
        const float t = d1 > d0 ? std::clamp ((d - d0) / (d1 - d0), 0.0f, 1.0f) : 0.0f;
        const auto a = vertex (k), b = vertex (k + 1);
        return a + (b - a) * t;
    }
    /** [d0, d1] as one continuous subpath through the route's own vertices. */
    void span (yup::Path& p, float d0, float d1) const
    {
        if (d1 <= d0 || r.points.size() < 2)
            return;
        auto k = segmentAt (d0);
        p.moveTo (at (k, d0));
        while (k + 2 < r.points.size() && r.points[k + 1].distance < d1)
        {
            ++k;
            p.lineTo (vertex (k));
        }
        p.lineTo (at (k, d1));
    }
    /** [d0, d1] (canvas units), dashed by `pattern` (screen px) in phase with the outlet. */
    void run (yup::Path& p, float d0, float d1, const float* pattern, int n) const
    {
        if (d1 <= d0)
            return;
        if (n == 0)
        {
            span (p, d0, d1);
            return;
        }
        float period = 0.0f;
        for (int k = 0; k < n; ++k)
            period += pattern[k];
        const float z = f.zoom;
        float m = std::fmod (d0 * z, period);
        int k = 0;
        while (m >= pattern[k])
        {
            m -= pattern[k];
            k = (k + 1) % n;
        }
        for (float pos = d0; pos < d1;)
        {
            const float end = std::min (d1, pos + (pattern[k] - m) / z);
            if (k % 2 == 0)
                span (p, pos, end);
            pos = end;
            m = 0.0f;
            k = (k + 1) % n;
        }
    }
};

/** The arc distance (canvas units) of the route point nearest `p` (canvas units). */
inline float nearestDistance (const CordRoute& r, RoutePt p)
{
    float best = 0.0f, bestD2 = 1.0e30f;
    for (std::size_t k = 0; k + 1 < r.points.size(); ++k)
    {
        const auto a = RoutePt (r.points[k].position.x, r.points[k].position.y), b = RoutePt (r.points[k + 1].position.x, r.points[k + 1].position.y);
        const auto ab = b - a;
        const float l2 = ab.getX() * ab.getX() + ab.getY() * ab.getY();
        const float t = l2 > 0.0f ? std::clamp (((p - a).getX() * ab.getX() + (p - a).getY() * ab.getY()) / l2, 0.0f, 1.0f) : 0.0f;
        const auto q = a + ab * t;
        const float d2 = (p - q).getX() * (p - q).getX() + (p - q).getY() * (p - q).getY();
        if (d2 < bestD2)
        {
            bestD2 = d2;
            best = std::lerp (r.points[k].distance, r.points[k + 1].distance, t);
        }
    }
    return best;
}

/** True when the upper strand's crossing lands in the lower strand's latency ticks (measured
    along the lower strand's route): the lower keeps its ticks whole, the upper gets a casing. */
inline bool crossesTicksRouted (const CordGeometry& geo, std::size_t upper, const CordGeometry::Crossing& cross, float z)
{
    const auto& runs = geo.runs();
    const auto& wires = geo.cords();
    const auto k = cross.other;
    if (k >= runs.size() || k >= wires.size() || ! wires[k].uncompensated || runs[k].length <= 0.0f)
        return false;
    const auto p = geo.sampleAtDistance (static_cast<int> (upper), cross.t * runs[upper].length).position;
    float tk = -1.0f, best = 1.0e30f;
    for (const auto& c : runs[k].crossings)
        if (c.other == upper)
        {
            const auto q = geo.sampleAtDistance (static_cast<int> (k), c.t * runs[k].length).position;
            if (const float d = std::hypot (q.x - p.x, q.y - p.y); d < best)
            {
                best = d;
                tk = c.t;
            }
        }
    const auto ticks = ticksOf (runs[k].length * z, z);
    return tk >= ticks.lo && tk <= ticks.hi;
}

/** The widest stroke (screen px) that keeps neighbouring lanes of a bundle apart. */
inline float laneCap (float zoom, float px) noexcept { return std::max (px, LoomRouter::lanePitch * zoom - px); }

/** A place on cord `i`, `px` screen px from its outlet: its centre, unit direction and normal. */
struct RoutePlace
{
    RoutePt at, along, normal;
};
inline RoutePlace placeOn (const BiomeFrame& f, const CordGeometry& geo, std::size_t i, float px)
{
    const auto sample = geo.sampleAtDistance (static_cast<int> (i), px / f.zoom);
    return { f.project (sample.position), { sample.tangent.x, sample.tangent.y }, { -sample.tangent.y, sample.tangent.x } };
}

/** paintCordMarkers for a routed cord: the faded marker (when `markFaded`) and the drop check. */
inline void paintRouteMarkers (const BiomeFrame& f, const CordGeometry& geo, const CordFeedback& fb, std::size_t i, const CordRoute& route,
                               const std::vector<Interval>& visible, float len, float s, yup::Color colour, bool markFaded, bool hovered, bool allowed)
{
    auto& g = f.g;
    const float r = 2.5f * s;
    if (markFaded && len > 120.0f)
        if (const auto d = nearestVisible (visible, len, 0.5f * len, 2.0f * r + 4.0f, r + 2.0f))
        {
            const auto m = placeOn (f, geo, i, *d).at;
            g.setFillColor (f.colors.paper);
            g.fillEllipse (m.getX() - r, m.getY() - r, 2.0f * r, 2.0f * r);
            g.setStrokeColor (colour);
            g.setStrokeWidth (f.highContrast ? 1.25f : 1.0f);
            g.strokeEllipse (m.getX() - r, m.getY() - r, 2.0f * r, 2.0f * r);
        }
    if (hovered)
    {
        const float target = fb.dropBox.has_value() ? nearestDistance (route, (fb.dropBox->getCenter() - f.offset) / f.zoom) * f.zoom : 0.5f * len;
        if (const auto d = nearestVisible (visible, len, target, 4.0f, 5.0f * s))
        {
            const auto p = placeOn (f, geo, i, *d);
            g.setStrokeColor (colour);
            g.setStrokeWidth (1.5f);
            paintCheck (g, p.at + p.normal * (7.0f * s), 3.5f * s, allowed);
        }
    }
}
} // namespace tubarig::biomepaint
