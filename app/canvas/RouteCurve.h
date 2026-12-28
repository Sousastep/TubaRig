// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

// The smooth curve through a CordRoute's points. Picking, crossings and occlusions work on the
// chords; painting draws one cubic per chord, through the same points with the route's own tangents,
// so a cable has no corners at any zoom. A point without a tangent (Loom's and Mecha HUD's corners)
// joins straight. No yup_gui here.

#include "app/canvas/CordGeometry.h"

namespace tubarig
{
/** A cubic Bezier from a to b with control points c0 and c1. */
struct RouteCurve
{
    CordPoint a, c0, c1, b;

    /** Through a and b with unit tangents ta and tb: exact enough for an arc of a circle, a straight
        line when both follow the chord. */
    static RouteCurve through (CordPoint a, CordPoint ta, CordPoint b, CordPoint tb) noexcept
    {
        const float dx = b.x - a.x, dy = b.y - a.y;
        if ((ta.x == 0 && ta.y == 0) || (tb.x == 0 && tb.y == 0))
            return { a, { a.x + dx / 3, a.y + dy / 3 }, { b.x - dx / 3, b.y - dy / 3 }, b };
        // cos of half the angle the curve turns through
        const float half = std::sqrt (std::max (0.f, .5f * (1 + ta.x * tb.x + ta.y * tb.y)));
        const float handle = 2 * std::hypot (dx, dy) / (3 * (1 + half));
        return { a, { a.x + ta.x * handle, a.y + ta.y * handle }, { b.x - tb.x * handle, b.y - tb.y * handle }, b };
    }

    static CordPoint mix (CordPoint p, CordPoint q, float t) noexcept
    {
        return { p.x + (q.x - p.x) * t, p.y + (q.y - p.y) * t };
    }

    CordPoint at (float t) const noexcept
    {
        if (t <= 0)
            return a;
        if (t >= 1)
            return b;
        const float u = 1 - t, k0 = u * u * u, k1 = 3 * u * u * t, k2 = 3 * u * t * t, k3 = t * t * t;
        return { k0 * a.x + k1 * c0.x + k2 * c1.x + k3 * b.x, k0 * a.y + k1 * c0.y + k2 * c1.y + k3 * b.y };
    }

    /** The unit direction at t ({} for a point). */
    CordPoint direction (float t) const noexcept
    {
        const float u = 1 - t, k0 = u * u, k1 = 2 * u * t, k2 = t * t;
        const float x = k0 * (c0.x - a.x) + k1 * (c1.x - c0.x) + k2 * (b.x - c1.x);
        const float y = k0 * (c0.y - a.y) + k1 * (c1.y - c0.y) + k2 * (b.y - c1.y);
        const float len = std::hypot (x, y);
        return len > 0 ? CordPoint { x / len, y / len } : CordPoint {};
    }

    /** The part from t0 to t1. */
    RouteCurve part (float t0, float t1) const noexcept
    {
        auto r = *this;
        if (t1 < 1)
        {
            const auto p = mix (a, c0, t1), q = mix (c0, c1, t1), s = mix (c1, b, t1), pq = mix (p, q, t1), qs = mix (q, s, t1);
            r = { a, p, pq, mix (pq, qs, t1) };
        }
        if (t0 > 0)
        {
            const float t = t1 > 0 ? std::min (1.f, t0 / std::min (1.f, t1)) : 0.f;
            const auto p = mix (r.a, r.c0, t), q = mix (r.c0, r.c1, t), s = mix (r.c1, r.b, t), pq = mix (p, q, t), qs = mix (q, s, t);
            r = { mix (pq, qs, t), qs, s, r.b };
        }
        return r;
    }

    /** True when no control point is further than `tolerance` from the chord: a line will do. */
    bool isStraight (float tolerance) const noexcept
    {
        const float dx = b.x - a.x, dy = b.y - a.y, limit = tolerance * std::hypot (dx, dy);
        return std::abs ((c0.x - a.x) * dy - (c0.y - a.y) * dx) <= limit && std::abs ((c1.x - a.x) * dy - (c1.y - a.y) * dx) <= limit;
    }
};

/** Index of the chord holding arc distance d (the route has at least two points). */
inline std::size_t routeSegmentAt (const CordRoute& r, float d) noexcept
{
    const auto& pts = r.points;
    const auto it = std::upper_bound (pts.begin(), pts.end(), d, [] (float v, const RoutePoint& p) { return v < p.distance; });
    const auto k = static_cast<std::size_t> (std::max<std::ptrdiff_t> (0, (it - pts.begin()) - 1));
    return std::min (k, pts.size() - 2);
}

/** The painted curve over chord k. */
inline RouteCurve routeCurve (const CordRoute& r, std::size_t k) noexcept
{
    const auto &a = r.points[k], &b = r.points[k + 1];
    return RouteCurve::through (a.position, a.tangent, b.position, b.tangent);
}

/** The painted curve's position and direction at arc distance d. */
inline RouteSample routeSample (const CordRoute& r, float d) noexcept
{
    if (r.points.size() < 2)
        return { r.points.empty() ? CordPoint {} : r.points.front().position, {} };
    const auto k = routeSegmentAt (r, d);
    const float d0 = r.points[k].distance, d1 = r.points[k + 1].distance;
    const float t = d1 > d0 ? std::clamp ((d - d0) / (d1 - d0), 0.f, 1.f) : 0.f;
    const auto c = routeCurve (r, k);
    return { c.at (t), c.direction (t) };
}
} // namespace tubarig
