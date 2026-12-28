// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

// Crossing cuts that follow the cord above. Where a cord passes under another, the non-PD biomes
// used to stop it short with butt ends square to *itself*, so an oblique crossing left a lopsided,
// stair-stepped gap. Here the cord below keeps its whole stroke and is clipped instead: each cord
// above contributes a short band around its own centreline (straight, polyline or the painted
// curve), so the gap's edges run parallel to the cable on top at any angle.
//
// Per cord below: addUpperCrossingCutout() for every cord painted above it, buildCrossingMasks()
// once, then strokes inside saveState() + applyCrossingMasks(). Markers that must never be clipped
// (drop checks, faded markers, ticks) are painted outside the clip, on intervals that keep the old
// crossing gaps so they never land on a crossing.
//
// A mask is a rectangle enclosing the whole cord below with the bands as holes. The holes are
// wound against the rectangle *and* the path is even-odd, so either fill rule cuts them; bands
// whose bounds meet go into separate masks (one clip each, intersected), since two overlapping
// holes in one path would fill again.

#include "app/canvas/CanvasBiome.h"
#include "app/canvas/RouteCurve.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <span>
#include <vector>

namespace tubarig
{
struct CrossingCutout
{
    yup::Path contour;              // one closed outline, wound against buildCrossingMasks' rectangle
    yup::Rectangle<float> bounds;   // screen px
};

namespace crossingclip
{
using P = yup::Point<float>;

/** Twice the signed area (y down: > 0 runs clockwise on screen, like the masks' rectangle). */
inline float signedArea2 (std::span<const P> poly) noexcept
{
    float sum = 0.0f;
    for (std::size_t k = 0; k < poly.size(); ++k)
    {
        const auto& p = poly[k];
        const auto& q = poly[(k + 1) % poly.size()];
        sum += p.getX() * q.getY() - q.getX() * p.getY();
    }
    return sum;
}

/** The band ±h around the polyline `pts` (screen px, no repeated points) as one simple polygon
    with mitred joins, wound anticlockwise on screen. False when an offset side would fold back
    (a bend tighter than h, or a miter longer than 4 h): the caller lets Clipper outline it. */
inline bool ribbon (std::span<const P> pts, float h, std::vector<P>& poly)
{
    const std::size_t n = pts.size();
    if (n < 2)
        return false;
    std::vector<P> dirs (n - 1), offsets (n);
    for (std::size_t k = 0; k + 1 < n; ++k)
    {
        const auto d = pts[k + 1] - pts[k];
        const float len = std::hypot (d.getX(), d.getY());
        if (! (len > 0.0f))
            return false;
        dirs[k] = d / len;
    }
    const auto normalOf = [] (P d) { return P (-d.getY(), d.getX()); };
    offsets.front() = normalOf (dirs.front()) * h;
    offsets.back() = normalOf (dirs.back()) * h;
    for (std::size_t k = 1; k + 1 < n; ++k)
    {
        const auto m = normalOf (dirs[k - 1]) + normalOf (dirs[k]);
        const float ml = std::hypot (m.getX(), m.getY());
        if (! (ml > 1.0e-4f))
            return false;
        const auto unit = m / ml;
        const auto nk = normalOf (dirs[k]);
        const float cosHalf = unit.getX() * nk.getX() + unit.getY() * nk.getY();
        if (cosHalf < 0.25f)
            return false;
        offsets[k] = unit * (h / cosHalf);
    }
    // Neither side may run backwards along a segment (that's where the inner side folds)
    for (std::size_t k = 0; k + 1 < n; ++k)
    {
        const auto dl = (pts[k + 1] + offsets[k + 1]) - (pts[k] + offsets[k]);
        const auto dr = (pts[k + 1] - offsets[k + 1]) - (pts[k] - offsets[k]);
        const auto d = dirs[k];
        if (dl.getX() * d.getX() + dl.getY() * d.getY() <= 0.0f || dr.getX() * d.getX() + dr.getY() * d.getY() <= 0.0f)
            return false;
    }
    poly.clear();
    for (std::size_t k = 0; k < n; ++k)
        poly.push_back (pts[k] + offsets[k]);
    for (std::size_t k = n; k-- > 0;)
        poly.push_back (pts[k] - offsets[k]);
    if (signedArea2 (poly) > 0.0f)
        std::reverse (poly.begin(), poly.end());
    return true;
}

inline void push (std::span<const P> poly, std::vector<CrossingCutout>& out)
{
    if (poly.size() < 3)
        return;
    CrossingCutout c;
    c.contour.startNewSubPath (poly.front());
    for (std::size_t k = 1; k < poly.size(); ++k)
        c.contour.lineTo (poly[k]);
    c.contour.closeSubPath();
    c.bounds = c.contour.getBounds();
    if (! c.bounds.isEmpty())
        out.push_back (std::move (c));
}
} // namespace crossingclip

/** The band a cord above cuts out of a cord below at their crossing. `upperT` is the crossing's
    place on the upper cord (Crossing::otherT of the lower cord's record), widths in screen px:
    the band is the upper envelope plus `clearancePx` each side, and runs far enough along the upper
    cord to clear the lower envelope at this angle. `curvedRoute`: the upper cord is painted as
    RouteCurve's cubics (glass and living biomes), else as its chords (Loom, Mecha HUD). */
inline void addUpperCrossingCutout (const BiomeFrame& f, const CordGeometry& geo, std::size_t upperIndex, float upperT, float upperEnvPx,
                                    float lowerEnvPx, float clearancePx, float sinAngle, bool curvedRoute, std::vector<CrossingCutout>& outCutouts)
{
    using crossingclip::P;
    const auto& runs = geo.runs();
    if (upperIndex >= runs.size() || runs[upperIndex].length <= 0.0f)
        return;
    const float cutHalfW = 0.5f * upperEnvPx + clearancePx;
    if (! (cutHalfW > 0.0f))
        return;
    // Along the upper cord the lower one's stroke spans 0.5 lower / sin either side, and its
    // centreline stays inside the band for cutHalfW * cot more (shallow crossings)
    const float sine = std::max (std::abs (sinAngle), 0.18f);
    const float cosine = std::sqrt (std::max (0.0f, 1.0f - sine * sine));
    const float reachPx = std::clamp ((0.5f * lowerEnvPx + cutHalfW * cosine) / sine + 5.0f, 6.0f, 44.0f);

    thread_local std::vector<P> centre, poly;
    centre.clear();
    const auto& ru = runs[upperIndex];
    const CordRoute* r = geo.route (static_cast<int> (upperIndex));
    if (r == nullptr || r->points.size() < 2)
    {
        const auto a = f.project (ru.a), b = f.project (ru.b);
        const float lenU = a.distanceTo (b);
        if (! (lenU > 0.0f))
            return;
        const auto u = (b - a) / lenU;
        const float at = std::clamp (upperT, 0.0f, 1.0f) * lenU;
        const float d0 = std::max (0.0f, at - reachPx), d1 = std::min (lenU, at + reachPx);
        if (! (d1 > d0))
            return;
        centre.push_back (a + u * d0);
        centre.push_back (a + u * d1);
    }
    else
    {
        const float z = std::max (f.zoom, 1.0e-3f);
        const float total = r->length, at = std::clamp (upperT, 0.0f, 1.0f) * total, reach = reachPx / z;
        const float d0 = std::max (0.0f, at - reach), d1 = std::min (total, at + reach);
        if (! (d1 > d0))
            return;
        const auto add = [&] (CordPoint q)
        {
            const auto p = f.project (q);
            if (centre.empty() || centre.back().distanceTo (p) > 0.05f)
                centre.push_back (p);
        };
        const std::size_t k0 = routeSegmentAt (*r, d0), k1 = routeSegmentAt (*r, d1);
        for (std::size_t k = k0; k <= k1; ++k)
        {
            const auto& pa = r->points[k];
            const auto& pb = r->points[k + 1];
            const float span = pb.distance - pa.distance;
            if (! (span > 0.0f))
                continue;
            const float ta = std::clamp ((std::max (d0, pa.distance) - pa.distance) / span, 0.0f, 1.0f);
            const float tb = std::clamp ((std::min (d1, pb.distance) - pa.distance) / span, 0.0f, 1.0f);
            if (tb < ta)
                continue;
            const auto curve = routeCurve (*r, k);
            if (! curvedRoute || curve.isStraight (0.001f))
            {
                add (RouteCurve::mix (pa.position, pb.position, ta));
                add (RouteCurve::mix (pa.position, pb.position, tb));
                continue;
            }
            // Flattened finely in screen px (at most ~2.5 px chords), so the cut hugs the painted
            // curve at any zoom
            const float screenLen = span * (tb - ta) * z;
            const int steps = std::clamp (static_cast<int> (std::ceil (screenLen / 2.5f)), 1, 48);
            for (int j = 0; j <= steps; ++j)
                add (curve.at (ta + (tb - ta) * static_cast<float> (j) / static_cast<float> (steps)));
        }
        if (centre.size() < 2)
            return;
    }

    if (crossingclip::ribbon (centre, cutHalfW, poly))
    {
        crossingclip::push (poly, outCutouts);
        return;
    }
    // A bend tighter than the band: let Clipper outline the stroke (simple contours, clockwise),
    // then turn it against the masks' rectangle
    yup::Path sub;
    sub.startNewSubPath (centre.front());
    for (std::size_t k = 1; k < centre.size(); ++k)
        sub.lineTo (centre[k]);
    auto contour = sub.createStrokePolygon (2.0f * cutHalfW, yup::StrokeJoin::Round, yup::StrokeCap::Butt);
    if (contour.isEmpty())
        return;
    if (contour.isClockwise())
        contour = contour.reversed();
    CrossingCutout c { std::move (contour), {} };
    c.bounds = c.contour.getBounds();
    if (! c.bounds.isEmpty())
        outCutouts.push_back (std::move (c));
}

/** A rectangle enclosing all of cord `lower` as painted, with `marginPx` to spare (halos, rails,
    sway): the masks' outer edge, which must never cut the cord itself. */
inline yup::Rectangle<float> crossingClipArea (const BiomeFrame& f, const CordGeometry& geo, std::size_t lower, float marginPx = 64.0f)
{
    const auto& runs = geo.runs();
    if (lower >= runs.size())
        return {};
    if (const CordRoute* r = geo.route (static_cast<int> (lower)); r != nullptr && ! r->points.empty())
    {
        const auto p0 = f.project ({ r->bounds.x, r->bounds.y });
        const auto p1 = f.project ({ r->bounds.x + r->bounds.width, r->bounds.y + r->bounds.height });
        // Bounds may miss the curve's bulge between points: be generous
        return yup::Rectangle<float> (std::min (p0.getX(), p1.getX()), std::min (p0.getY(), p1.getY()),
                                      std::abs (p1.getX() - p0.getX()), std::abs (p1.getY() - p0.getY())).enlarged (marginPx);
    }
    const auto a = f.project (runs[lower].a), b = f.project (runs[lower].b);
    return yup::Rectangle<float> (std::min (a.getX(), b.getX()), std::min (a.getY(), b.getY()),
                                  std::abs (b.getX() - a.getX()), std::abs (b.getY() - a.getY())).enlarged (marginPx);
}

/** Groups `cutouts` so no two in a group have touching bounds (anti-aliased edges included), and
    makes one mask per group: `clipArea` with the group's bands as holes. Empty without cutouts. */
inline void buildCrossingMasks (yup::Rectangle<float> clipArea, std::span<const CrossingCutout> cutouts, std::vector<yup::Path>& outMasks)
{
    outMasks.clear();
    if (cutouts.empty())
        return;
    thread_local std::vector<std::vector<std::size_t>> groups;
    groups.clear();
    for (std::size_t k = 0; k < cutouts.size(); ++k)
    {
        const auto bk = cutouts[k].bounds.enlarged (1.5f);
        bool placed = false;
        for (auto& group : groups)
        {
            if (std::none_of (group.begin(), group.end(), [&] (std::size_t j) { return bk.intersects (cutouts[j].bounds.enlarged (1.5f)); }))
            {
                group.push_back (k);
                placed = true;
                break;
            }
        }
        if (! placed)
            groups.push_back ({ k });
    }
    // Every cutout must sit inside the rectangle, or its hole would fill instead
    auto area = clipArea;
    for (const auto& c : cutouts)
        area = area.unionWith (c.bounds.enlarged (2.0f));
    outMasks.reserve (groups.size());
    for (const auto& group : groups)
    {
        yup::Path mask;
        mask.setUsingNonZeroWinding (false);
        // Clockwise on screen (y down); the holes run the other way
        mask.startNewSubPath (area.getX(), area.getY());
        mask.lineTo (area.getRight(), area.getY());
        mask.lineTo (area.getRight(), area.getBottom());
        mask.lineTo (area.getX(), area.getBottom());
        mask.closeSubPath();
        for (const auto j : group)
            mask.appendPath (cutouts[j].contour);
        outMasks.push_back (std::move (mask));
    }
}

/** Intersects the clip with every mask (call inside a saveState()). */
inline void applyCrossingMasks (yup::Graphics& g, std::span<const yup::Path> masks)
{
    for (const auto& m : masks)
        g.setClipPath (m);
}

/** One painter's per-cord scratch (reused across cords): the stroke intervals (box occlusions
    only: crossings are clipped, not gapped), the bands of the cords above, and their masks. */
struct CrossingScratch
{
    std::vector<CordGeometry::Interval> strokeHidden, strokeVisible;
    std::vector<CrossingCutout> cutouts;
    std::vector<yup::Path> masks;

    void clear()
    {
        strokeHidden.clear();
        cutouts.clear();
        masks.clear();
    }

    /** strokeVisible from strokeHidden, and the masks for cord `lower` from the cutouts. */
    void finish (const BiomeFrame& f, const CordGeometry& geo, std::size_t lower)
    {
        CordGeometry::visibleSegments (strokeHidden, strokeVisible);
        buildCrossingMasks (crossingClipArea (f, geo, lower), cutouts, masks);
    }
};

/** Clips to `masks` while it lives, restoring the whole graphics state (colours, widths, caps)
    after; does nothing without masks. */
class ScopedCrossingClip
{
public:
    ScopedCrossingClip (yup::Graphics& g, std::span<const yup::Path> masks)
    {
        if (! masks.empty())
        {
            saved.emplace (g.saveState());
            applyCrossingMasks (g, masks);
        }
    }

private:
    std::optional<yup::Graphics::SavedState> saved;
};
} // namespace tubarig
