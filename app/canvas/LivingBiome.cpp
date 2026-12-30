// SPDX-License-Identifier: GPL-2.0-or-later
#include "LivingBiome.h"
#include "BiomeCritters.h"
#include "Canvas.h"
#include "app/ui/Theme.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <optional>

namespace tubarig
{

using namespace biomepaint;

namespace living
{
float unitHash (std::string_view id) noexcept
{
    std::uint32_t h = 2166136261u;
    for (const char c : id)
        h = (h ^ static_cast<std::uint32_t> (static_cast<unsigned char> (c))) * 16777619u;
    // The top 24 bits are exact in a float, so this never rounds up to 1
    return static_cast<float> (h >> 8) / 16777216.0f;
}

float cellHash (int i, int j, int k) noexcept
{
    const double v = 0.754877666 * static_cast<double> (i) + 0.569840296 * static_cast<double> (j) + 0.618033989 * static_cast<double> (k) + 0.37;
    return std::min (static_cast<float> (v - std::floor (v)), 0.9999999f);
}

float smoothstep (float lo, float hi, float v) noexcept
{
    const float q = std::clamp ((v - lo) / (hi - lo), 0.0f, 1.0f);
    return q * q * (3.0f - 2.0f * q);
}

float envelope (float u) noexcept
{
    const float s = std::sin (0.5f * tau * u);
    return s * s;
}

float Clock::cycle (double period, float phase) const noexcept
{
    const double v = t / period + static_cast<double> (phase);
    return std::min (static_cast<float> (v - std::floor (v)), 0.9999999f);
}

float Clock::wave (double period, float phase) const noexcept { return std::sin (tau * cycle (period, phase)); }

Tiers Tiers::of (const BiomeFrame& f) noexcept
{
    const float z = f.zoom;
    const int cap = f.visuals ? 1 : 3;
    const int tier = z < 0.75f ? 0 : (z < 1.35f ? 1 : (z < 2.2f ? 2 : 3));
    Tiers r;
    r.low = r.high = std::min (tier, cap);
    if (f.highContrast)
        return r;
    const std::array<float, 3> rise { smoothstep (0.75f, 0.90f, z), smoothstep (1.35f, 1.55f, z), smoothstep (2.20f, 2.50f, z) };
    r.f1 = rise[0];
    r.f2 = f.visuals ? 0.0f : rise[1];
    r.f3 = f.visuals ? 0.0f : rise[2];
    if (tier >= 1 && tier <= cap && rise[static_cast<std::size_t> (tier - 1)] < 1.0f)
    {
        r.low = tier - 1;
        r.mix = rise[static_cast<std::size_t> (tier - 1)];
    }
    return r;
}

yup::Path* AlphaBatch::at (float alpha)
{
    const int step = static_cast<int> (std::lround (std::clamp (alpha, 0.0f, 1.0f) * steps));
    if (step <= 0)
        return nullptr;
    for (auto& layer : layers)
        if (layer.first == step)
            return &layer.second;
    return &layers.emplace_back (step, yup::Path()).second;
}

void AlphaBatch::fill (yup::Graphics& g, std::uint32_t hex)
{
    for (const auto& layer : layers)
    {
        g.setFillColor (rgb (hex, static_cast<float> (layer.first) / steps));
        g.fillPath (layer.second);
    }
}

void AlphaBatch::stroke (yup::Graphics& g, std::uint32_t hex, float width)
{
    g.setStrokeWidth (width);
    for (const auto& layer : layers)
    {
        g.setStrokeColor (rgb (hex, static_cast<float> (layer.first) / steps));
        g.strokePath (layer.second);
    }
}

void pool (yup::Graphics& g, yup::Point<float> c, float r, yup::Color colour)
{
    if (r <= 0.0f)
        return;
    g.setFillColorGradient (yup::ColorGradient (colour, c.getX(), c.getY(), colour.withAlpha (0.0f), c.getX() + r, c.getY(), yup::ColorGradient::Radial));
    g.fillEllipse (c.getX() - r, c.getY() - r, 2.0f * r, 2.0f * r);
}

void addTurnedEllipse (yup::Path& p, yup::Point<float> c, float a, float b, yup::Point<float> along)
{
    // Four cubic quarters: the usual 0.5523 handles
    constexpr float k = 0.5522848f;
    const yup::Point<float> across (-along.getY(), along.getX());
    const auto at = [&] (float x, float y) { return c + along * (x * a) + across * (y * b); };
    const auto arc = [&] (yup::Point<float> c0, yup::Point<float> c1, yup::Point<float> end) { p.cubicTo (c0, c1.getX(), c1.getY(), end.getX(), end.getY()); };
    p.moveTo (at (1.0f, 0.0f));
    arc (at (1.0f, k), at (k, 1.0f), at (0.0f, 1.0f));
    arc (at (-k, 1.0f), at (-1.0f, k), at (-1.0f, 0.0f));
    arc (at (-1.0f, -k), at (-k, -1.0f), at (0.0f, -1.0f));
    arc (at (k, -1.0f), at (1.0f, -k), at (1.0f, 0.0f));
    p.closeSubPath();
}

ecology::Affine toScreen (const BiomeFrame& f, CordPoint world) noexcept
{
    const auto at = f.project (world);
    return ecology::Affine::translation (at.getX(), at.getY()) * ecology::Affine::scaling (f.zoom);
}

ecology::Affine basis (yup::Point<float> origin, yup::Point<float> x, yup::Point<float> y) noexcept
{
    return { x.getX(), x.getY(), y.getX(), y.getY(), origin.getX(), origin.getY() };
}

void addShape (yup::Path& p, const ecology::Shape& shape, const ecology::Affine& m)
{
    std::size_t k = 0;
    for (const auto op : shape.ops)
    {
        switch (op)
        {
            case ecology::Shape::Op::move: p.moveTo (point (m (shape.points[k++]))); break;
            case ecology::Shape::Op::line: p.lineTo (point (m (shape.points[k++]))); break;
            case ecology::Shape::Op::cubic:
            {
                const auto c0 = m (shape.points[k]), c1 = m (shape.points[k + 1]), end = m (shape.points[k + 2]);
                p.cubicTo (c0.x, c0.y, c1.x, c1.y, end.x, end.y);
                k += 3;
                break;
            }
            case ecology::Shape::Op::close: p.closeSubPath(); break;
        }
    }
}

void addCircle (yup::Path& p, const ecology::Affine& m)
{
    constexpr float k = 0.5522848f;
    const auto at = [&] (float x, float y) { return point (m (x, y)); };
    const auto arc = [&] (yup::Point<float> c0, yup::Point<float> c1, yup::Point<float> end) { p.cubicTo (c0, c1.getX(), c1.getY(), end.getX(), end.getY()); };
    p.moveTo (at (1.0f, 0.0f));
    arc (at (1.0f, k), at (k, 1.0f), at (0.0f, 1.0f));
    arc (at (-k, 1.0f), at (-1.0f, k), at (-1.0f, 0.0f));
    arc (at (-1.0f, -k), at (-k, -1.0f), at (0.0f, -1.0f));
    arc (at (k, -1.0f), at (1.0f, -k), at (1.0f, 0.0f));
    p.closeSubPath();
}

Field::Field (const BiomeFrame& frame, yup::Rectangle<float> screenIn) noexcept
    : f (frame)
    , screen (screenIn)
    , x0 ((screenIn.getX() - frame.offset.getX()) / frame.zoom)
    , y0 ((screenIn.getY() - frame.offset.getY()) / frame.zoom)
    , x1 ((screenIn.getRight() - frame.offset.getX()) / frame.zoom)
    , y1 ((screenIn.getBottom() - frame.offset.getY()) / frame.zoom)
{
}
} // namespace living

using living::Clock;
using living::Tiers;

namespace
{
using Pt = yup::Point<float>;
using Interval = CordGeometry::Interval;

constexpr float others = 0.62f;         // control and modulation cables against audio's widths
constexpr float ornamentMargin = 12.0f; // canvas units an ornament keeps from ends, crossings, boxes and ticks

float strokeScale (float zoom) noexcept { return std::clamp (zoom, 1.0f, 1.6f); }
float pixel (const BiomeFrame& f) noexcept { return 1.0f / std::max (0.5f, f.displayScale); }

yup::Path roundedRect (yup::Rectangle<float> r, float radius)
{
    yup::Path p;
    p.addRoundedRectangle (r, std::clamp (radius, 0.0f, 0.5f * std::min (r.getWidth(), r.getHeight())));
    return p;
}

/** Adds a curve to a path that is already at its start. */
void addCurve (yup::Path& p, const RouteCurve& c)
{
    if (c.isStraight (0.001f))
        p.lineTo (c.b.x, c.b.y);
    else
        p.cubicTo (c.c0.x, c.c0.y, c.c1.x, c.c1.y, c.b.x, c.b.y);
}

/** Walks a route by arc length (canvas units from the outlet) and adds screen-space subpaths along
    it, one smooth cubic per chord, each vertex moved by its screen offset (none: the centreline). */
struct Walk
{
    const CordRoute& r;
    const BiomeFrame& f;
    const std::vector<Pt>* offs = nullptr;

    CordPoint vertex (std::size_t k) const
    {
        const auto p = f.project (r.points[k].position);
        return offs != nullptr ? CordPoint { p.getX() + (*offs)[k].getX(), p.getY() + (*offs)[k].getY() } : CordPoint { p.getX(), p.getY() };
    }
    RouteCurve chord (std::size_t k) const { return RouteCurve::through (vertex (k), r.points[k].tangent, vertex (k + 1), r.points[k + 1].tangent); }
    float parameter (std::size_t k, float d) const
    {
        const float d0 = r.points[k].distance, d1 = r.points[k + 1].distance;
        return d1 > d0 ? std::clamp ((d - d0) / (d1 - d0), 0.0f, 1.0f) : 0.0f;
    }
    void span (yup::Path& p, float d0, float d1) const
    {
        if (d1 <= d0 || r.points.size() < 2)
            return;
        bool started = false;
        for (auto k = routeSegmentAt (r, d0); k + 1 < r.points.size() && r.points[k].distance < d1; ++k)
        {
            const float t0 = parameter (k, d0), t1 = parameter (k, d1);
            if (t1 <= t0)
                continue;
            const auto c = chord (k).part (t0, t1);
            if (! started)
                p.moveTo (c.a.x, c.a.y);
            started = true;
            addCurve (p, c);
        }
    }
    /** [d0, d1], dashed by `pattern` (screen px) in phase with the outlet. */
    void run (yup::Path& p, float d0, float d1, const float* pattern, int n) const
    {
        if (d1 <= d0)
            return;
        if (n == 0)
            return span (p, d0, d1);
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

/** A slim highlight lying along the route's painted curve, centred at arc distance d and `half` long
    each way, cut to [lo, hi] without changing shape. Distances: canvas units; width: screen px. */
void addGlint (yup::Path& p, const CordRoute& route, const BiomeFrame& f, float d, float half, float lo, float hi, float halfWidth)
{
    const float a = std::max (d - half, lo), b = std::min (d + half, hi);
    if (b - a < 0.25f)
        return;
    constexpr int n = 8;
    std::array<Pt, n + 1> left, right;
    for (int k = 0; k <= n; ++k)
    {
        const float s = a + (b - a) * static_cast<float> (k) / static_cast<float> (n), x = (s - d) / half;
        const float w = halfWidth * std::sqrt (std::max (0.0f, 1.0f - x * x));
        const auto sample = routeSample (route, s);
        const auto at = f.project (sample.position);
        const Pt normal (-sample.tangent.y * w, sample.tangent.x * w);
        left[static_cast<std::size_t> (k)] = at + normal;
        right[static_cast<std::size_t> (k)] = at - normal;
    }
    p.moveTo (left.front());
    for (std::size_t k = 1; k < left.size(); ++k)
        p.lineTo (left[k]);
    for (std::size_t k = right.size(); k > 0; --k)
        p.lineTo (right[k - 1]);
    p.closeSubPath();
}

/** Splits the visible stretches of a cable at its occlusions (sorted, merged): exposed and covered. */
void splitAtOcclusions (const std::vector<Interval>& visibleIn, const std::vector<Interval>& occ,
                        std::vector<Interval>& exposedOut, std::vector<Interval>& coveredOut)
{
    exposedOut.clear();
    coveredOut.clear();
    for (const auto v : visibleIn)
    {
        float cur = v.enter;
        for (const auto o : occ)
        {
            if (o.exit <= cur)
                continue;
            if (o.enter >= v.exit)
                break;
            if (o.enter > cur)
                exposedOut.push_back ({ cur, o.enter });
            const float hi = std::min (v.exit, o.exit);
            coveredOut.push_back ({ std::max (cur, o.enter), hi });
            cur = hi;
            if (cur >= v.exit)
                break;
        }
        if (cur < v.exit)
            exposedOut.push_back ({ cur, v.exit });
    }
}

/** The exposed stretches, each carried `reach` further under the opaque box that covers it. A box
    covers a cable by its rectangle; without this a cable passing a rounded corner would stop short
    of the body. */
void tuckUnder (const std::vector<Interval>& exposedIn, const std::vector<Interval>& coveredIn, float reach, std::vector<Interval>& out)
{
    out = exposedIn;
    for (const auto c : coveredIn)
    {
        if (c.exit - c.enter <= 2.0f * reach)
        {
            out.push_back (c);
            continue;
        }
        out.push_back ({ c.enter, c.enter + reach });
        out.push_back ({ c.exit - reach, c.exit });
    }
    std::sort (out.begin(), out.end(), [] (Interval a, Interval b) { return a.enter < b.enter; });
    std::size_t n = 0;
    for (const auto v : out)
    {
        if (n > 0 && v.enter <= out[n - 1].exit + 1.0e-6f)
            out[n - 1].exit = std::max (out[n - 1].exit, v.exit);
        else
            out[n++] = v;
    }
    out.resize (n);
}

/** Dash patterns (logical px at unity, times s): dotted 1/4, dashed 6/4 and, without colour,
    modulation 7/3/1/3. Solid otherwise. */
int dashPattern (Style style, float s, bool patternMode, float* out)
{
    switch (style)
    {
        case Style::dotted: out[0] = 1.0f * s; out[1] = 4.0f * s; return 2;
        case Style::dashed: out[0] = 6.0f * s; out[1] = 4.0f * s; return 2;
        case Style::mod:
            if (! patternMode)
                return 0;
            out[0] = 7.0f * s; out[1] = 3.0f * s; out[2] = 1.0f * s; out[3] = 3.0f * s;
            return 4;
        case Style::audio:
        case Style::control:
        case Style::doubled: return 0;
    }
    return 0;
}

/** FNV-style mixing of what a cached frame of cable or shadow paths depends on. */
struct Signature
{
    std::uint64_t h = 1469598103934665603ull;
    void add (std::uint64_t v) noexcept { h = (h ^ v) * 1099511628211ull; }
    void add (float v) noexcept { add (static_cast<std::uint64_t> (std::bit_cast<std::uint32_t> (v))); }
    void add (int v) noexcept { add (static_cast<std::uint64_t> (static_cast<std::uint32_t> (v))); }
    void add (bool v) noexcept { add (static_cast<std::uint64_t> (v ? 1u : 0u)); }
    void add (yup::Rectangle<float> r) noexcept { add (r.getX()); add (r.getY()); add (r.getWidth()); add (r.getHeight()); }
};

void addCheck (yup::Path& p, Pt c, float size, bool ok)
{
    if (ok)
    {
        p.moveTo (c.getX() - size, c.getY());
        p.lineTo (c.getX() - size * 0.3f, c.getY() + size * 0.7f);
        p.lineTo (c.getX() + size, c.getY() - size * 0.8f);
    }
    else
    {
        p.moveTo (c.getX() - size * 0.8f, c.getY() - size * 0.8f);
        p.lineTo (c.getX() + size * 0.8f, c.getY() + size * 0.8f);
        p.moveTo (c.getX() + size * 0.8f, c.getY() - size * 0.8f);
        p.lineTo (c.getX() - size * 0.8f, c.getY() + size * 0.8f);
    }
}

/** How much room (canvas units, capped) an ornament rooted at `root` has toward `out`: the nearest
    box (with its socket guards) or other cable casing ahead of it. Its own cable counts only away
    from where it is attached. */
float sproutClearance (const CordGeometry& geo, int cord, CordPoint root, CordPoint out, float distance)
{
    constexpr float cap = 54.0f, otherCasing = 3.0f, ownSpan = 30.0f;
    float room = cap;
    const auto ahead = [&] (CordPoint q) { return (q.x - root.x) * out.x + (q.y - root.y) * out.y > -1.0f; };
    for (const auto& b : geo.boxes())
    {
        const auto r = ecology::inflate (b.bounds, 4.0f);
        const float d = ecology::rectDistance (root, r);
        if (d >= room)
            continue;
        const CordPoint q { std::clamp (root.x, r.x, r.x + r.width), std::clamp (root.y, r.y, r.y + r.height) };
        if (d <= 0.0f || ahead (q))
            room = d;
    }
    const auto& wires = geo.cords();
    for (std::size_t i = 0; i < wires.size(); ++i)
    {
        const auto* route = geo.route (static_cast<int> (i));
        if (route == nullptr || route->points.size() < 2 || ecology::rectDistance (root, route->bounds) >= room + otherCasing)
            continue;
        const bool own = static_cast<int> (i) == cord;
        for (std::size_t k = 0; k + 1 < route->points.size(); ++k)
        {
            const auto& pa = route->points[k];
            const auto& pb = route->points[k + 1];
            if (own && std::abs (pa.distance - distance) < ownSpan && std::abs (pb.distance - distance) < ownSpan)
                continue;
            const CordPoint a = pa.position, b = pb.position;
            const float ax = b.x - a.x, ay = b.y - a.y, l2 = ax * ax + ay * ay;
            const float t = l2 > 0.0f ? std::clamp (((root.x - a.x) * ax + (root.y - a.y) * ay) / l2, 0.0f, 1.0f) : 0.0f;
            const CordPoint q { a.x + ax * t, a.y + ay * t };
            if (own && std::abs (std::lerp (pa.distance, pb.distance, t) - distance) < ownSpan)
                continue;
            const float d = std::hypot (q.x - root.x, q.y - root.y) - (own ? 0.0f : otherCasing);
            if (d < room && ahead (q))
                room = std::max (0.0f, d);
        }
    }
    return room;
}

/** A cable's stable name: its ends and ports. */
std::string wireId (const CordGeometry::Cord& w)
{
    return w.from + ":" + std::to_string (w.fromPort) + ">" + w.to + ":" + std::to_string (w.toPort);
}
} // namespace

//==============================================================================
LivingBiome::LivingBiome (const LivingLook& lookIn)
    : look (lookIn)
    , font (yup::ApplicationTheme::getGlobalTheme()->getDefaultFont())
    , router (lookIn.bundling)
    , faces (YuiStampCache::shared (lookIn.resource, lookIn.drawing))
{
}

bool LivingBiome::isDark() noexcept { return theme::mode() != theme::Mode::light; }

yup::ThemePalette LivingBiome::paletteFor (const biome::BiomeColors& c, bool dark)
{
    yup::Color sources[] = { c.paper, c.selection, c.ink };
    yup::ThemePalette p (yup::Span<const yup::Color> (sources, 3), dark ? yup::ThemePalette::Mode::dark : yup::ThemePalette::Mode::light);
    using R = yup::ThemePalette::Role;
    p.setColor (R::background, c.paper);
    p.setColor (R::surface, c.face);
    p.setColor (R::surfaceRaised, c.face);
    p.setColor (R::outline, c.outline);
    p.setColor (R::text, c.ink);
    p.setColor (R::textMuted, c.detail);
    p.setColor (R::accent, c.selection);
    p.setColor (R::onAccent, c.paper);
    // Keep in step with the lists at the top of mossgrove.yui, sporeglow.yui and clearwater.yui
    // (a misspelt name reads transparent)
    p.setCustomColor ("paper", c.paper);
    p.setCustomColor ("face", c.face);
    p.setCustomColor ("ink", c.ink);
    p.setCustomColor ("detail", c.detail);
    p.setCustomColor ("edge", c.outline);
    p.setCustomColor ("audio", c.audio);
    p.setCustomColor ("control", c.control);
    p.setCustomColor ("mod", c.mod);
    p.setCustomColor ("selection", c.selection);
    p.setCustomColor ("focus", c.focus);
    p.setCustomColor ("error", c.error);
    p.setCustomColor ("valid", c.valid);
    p.setCustomColor ("grid", c.grid);
    p.setCustomColor ("recess", c.recess);
    p.setCustomColor ("socket", c.socket);
    return p;
}

void LivingBiome::syncAppearance (const BiomeFrame& f) const
{
    if (faces->getRevision() != biome::appearanceRevision())
        faces->setAppearance (biome::appearanceRevision(), paletteFor (f.colors, isDark()));
}

//==============================================================================
void LivingBiome::paintSurface (const BiomeFrame& f, const CanvasViewport& view) const
{
    syncAppearance (f);
    viewport = view.bounds;
    auto& g = f.g;
    g.setFillColor (f.colors.paper);
    g.fillAll();
    if (f.highContrast || view.bounds.isEmpty())
        return;
    const auto saved = g.saveState();
    g.setClipPath (view.bounds);
    const living::Field field (f, view.bounds);
    const Clock clock (f);
    const auto tiers = Tiers::of (f);
    paintFloor (field, clock, tiers);
    g.setFeather (0.0f);
    if (! f.visuals && tiers.f1 > 0.0f)
        paintFreeMotes (field, clock, tiers);
}

void LivingBiome::paintFreeMotes (const living::Field& field, const Clock& clock, const Tiers& tiers) const
{
    // One per cell, then three, then five: each tier's newcomers fade in with it
    const auto& m = look.motes;
    const std::array<float, 5> weight { tiers.f1, tiers.f2, tiers.f2, tiers.f3, tiers.f3 };
    motes.clear();
    field.cells (192.0f, 160.0f, [&] (int i, int j, float ox, float oy)
    {
        const float h = living::cellHash (i, j, 0);
        for (int k = 0; k < 5; ++k)
        {
            const float w = weight[static_cast<std::size_t> (k)];
            if (w <= 0.0f)
                break;
            const float p = h + 0.381966f * static_cast<float> (k), u = clock.cycle (m.period, p);
            const float alpha = m.alpha * living::envelope (u) * w;
            const float x = ox + 24.0f + 144.0f * living::cellHash (i, j, 2 * k + 1) + m.sway * clock.wave (m.swayPeriod, p);
            const float y = oy + 108.0f + 40.0f * living::cellHash (i, j, 2 * k + 2) - m.rise * u;
            const float r = m.radius + m.radiusSpread * living::cellHash (i, j, k + m.radiusSeed);
            if (alpha < 0.01f || ! field.sees (x, y, 3.0f * r + 4.0f))
                continue;
            motes.push_back ({ field.at (x, y), r * field.f.zoom, alpha, alpha * tiers.f3, living::positiveMod (i + j + k, 2) != 0 });
        }
    });
    if (! motes.empty())
        paintMotes (field.f, motes);
}

//==============================================================================
void LivingBiome::paintBoxShadows (const BiomeFrame& f, std::span<const CordGeometry::Box> boxes) const
{
    if (f.highContrast || boxes.empty())
        return;
    auto& g = f.g;
    const float z = f.zoom, feather = look.shadow.feather * z;

    // One feathered fill for every box on screen: the union of their footprints, so overlaps never
    // darken twice
    Signature sig;
    sig.add (z); sig.add (f.offset.getX()); sig.add (f.offset.getY()); sig.add (viewport);
    for (const auto& b : boxes)
    {
        sig.add (b.bounds.x); sig.add (b.bounds.y); sig.add (b.bounds.width); sig.add (b.bounds.height);
    }
    if (sig.h != shadowSignature)
    {
        shadowSignature = sig.h;
        shadowPath = yup::Path();
        shadowCount = 0;
        for (const auto& b : boxes)
        {
            const auto at = f.project ({ b.bounds.x, b.bounds.y });
            const auto r = yup::Rectangle<float> (at.getX(), at.getY(), b.bounds.width * z, b.bounds.height * z).reduced (z).translated (look.shadow.dx * z, look.shadow.dy * z);
            if (r.getWidth() <= 0.0f || r.getHeight() <= 0.0f || ! r.enlarged (feather).intersects (viewport))
                continue;
            shadowPath.addRoundedRectangle (r, std::min (look.radius * z, 0.5f * std::min (r.getWidth(), r.getHeight())));
            ++shadowCount;
        }
    }
    if (shadowCount == 0)
        return;
    const auto saved = g.saveState();
    g.setFeather (feather);
    g.setFillColor (living::rgb (look.shadow.colour, (isDark() ? look.shadow.alphaDark : look.shadow.alphaLight) * (f.visuals ? 0.5f : 1.0f)));
    g.fillPath (shadowPath);
    g.setFeather (0.0f);
    shadowShapes += shadowCount;
}

//==============================================================================
void LivingBiome::emit (yup::Path& p, yup::Color colour, float width, yup::StrokeCap cap, bool fill) const
{
    if (p.isEmpty())
        return;
    ops.push_back ({ std::move (p), colour, width, cap, fill, emitClipGroup });
    p = yup::Path();
}

void LivingBiome::paintCords (const BiomeFrame& f, const CordGeometry& geo, const CordFeedback& fb) const
{
    auto& g = f.g;
    lastZoom = f.zoom;
    lastHC = f.highContrast;
    segments = geo.routeSegmentCount();
    crossings = geo.crossingCount();
    rebuildMs = geo.lastRebuildMs();
    const auto tiers = Tiers::of (f);
    siteTable.sync (world(), geo);
    if (siteTable.signature() != clearanceSignature)
    {
        clearanceSignature = siteTable.signature();
        clearances.clear();
    }

    // The static layers of a steady picture are replayed; the time isn't part of what they depend on
    Signature sig;
    sig.add (static_cast<std::uint64_t> (reinterpret_cast<std::uintptr_t> (&geo)));
    sig.add (static_cast<std::uint64_t> (geo.rebuildCount()));
    sig.add (f.zoom); sig.add (f.offset.getX()); sig.add (f.offset.getY()); sig.add (f.displayScale); sig.add (viewport);
    sig.add (f.highContrast); sig.add (f.nonColor); sig.add (f.visuals);
    sig.add (biome::appearanceRevision()); sig.add (static_cast<int> (theme::mode()));
    sig.add (fb.selected); sig.add (fb.traced);
    for (const int i : fb.hoverCords) sig.add (i);
    sig.add (-7);
    for (const int i : fb.dropCords) sig.add (i);
    if (fb.dropBox.has_value() && ! fb.hoverCords.empty()) sig.add (*fb.dropBox);
    for (const auto& b : geo.boxes())
    {
        sig.add (b.bounds.x); sig.add (b.bounds.y); sig.add (b.bounds.width);  // ornaments keep clear of boxes
    }
    for (const auto& run : geo.runs())
    {
        sig.add (run.length); sig.add (run.a.x); sig.add (run.a.y); sig.add (run.b.x); sig.add (run.b.y);
        sig.add (static_cast<int> (run.crossings.size())); sig.add (static_cast<int> (run.occlusions.size()));
        for (const auto& o : run.occlusions) { sig.add (o.enter); sig.add (o.exit); }
    }
    if (sig.h != opsSignature)
    {
        opsSignature = sig.h;
        ops.clear();
        strands.clear();
        clipGroups.clear();
        emitClipGroup = -1;
        buildCordOps (f, geo, fb, tiers);
        emitClipGroup = -1;
        ++cordBuilds;
    }
    // The animal and everything shed lives under the cables and the boxes
    if (! f.highContrast && ! viewport.isEmpty())
    {
        const auto saved = g.saveState();
        g.setClipPath (viewport);
        const living::Field field (f, viewport);
        paintBackgroundLife (f, geo, field, Clock (f), tiers);
        g.setFeather (0.0f);
    }
    g.setStrokeJoin (yup::StrokeJoin::Round);
    // A crossed cable's layers replay inside its masks: the clip changes only between cables
    std::optional<yup::Graphics::SavedState> clipped;
    int activeGroup = -1;
    for (const auto& op : ops)
    {
        if (op.clipGroup != activeGroup)
        {
            clipped.reset();
            activeGroup = op.clipGroup;
            if (activeGroup >= 0 && static_cast<std::size_t> (activeGroup) < clipGroups.size())
            {
                clipped.emplace (g.saveState());
                applyCrossingMasks (g, clipGroups[static_cast<std::size_t> (activeGroup)]);
            }
        }
        if (op.fill)
        {
            g.setFillColor (op.colour);
            g.fillPath (op.path);
        }
        else
        {
            g.setStrokeColor (op.colour);
            g.setStrokeWidth (op.width);
            g.setStrokeCap (op.cap);
            g.strokePath (op.path);
        }
    }
    clipped.reset();
    g.setStrokeCap (yup::StrokeCap::Butt);
    if (! f.highContrast && ! f.visuals && tiers.f2 > 0.0f && ! strands.empty())
    {
        // Above every cable: each mark keeps to where its own cable shows
        const Clock clock (f);
        paintSprouts (f, strands, clock, tiers);
        paintGlints (f, geo, clock, tiers);
    }
    g.setStrokeCap (yup::StrokeCap::Butt);
    g.setStrokeJoin (yup::StrokeJoin::Miter);
}

void LivingBiome::paintGlints (const BiomeFrame& f, const CordGeometry& geo, const Clock& clock, const Tiers& tiers) const
{
    const auto& cable = look.cable;
    living::AlphaBatch shared;
    for (const auto& strand : strands)
    {
        const auto* route = geo.route (strand.cord);
        if (route == nullptr || route->points.size() < 2 || strand.length < 44.0f)
            continue;
        // A crossed cable's glints run on through its crossings and vanish along the edge of the
        // cable above, inside the same masks as the cable itself
        const bool own = strand.clipGroup >= 0 && static_cast<std::size_t> (strand.clipGroup) < clipGroups.size();
        living::AlphaBatch mine;
        auto& batch = own ? mine : shared;
        const auto travel = [&] (float phase, float size, float strength)
        {
            const float u = clock.cycle (cable.glintPeriod, phase), alpha = 0.74f * living::envelope (u) * strength;
            auto* path = batch.at (alpha);
            if (path == nullptr)
                return;
            const float d = 10.0f + (strand.length - 20.0f) * u, half = 0.5f * cable.glintLength * size;
            for (const auto v : strand.flow)
                if (v.exit > d - half && v.enter < d + half)
                    addGlint (*path, *route, f, d, half, v.enter, v.exit, std::max (0.5f, 0.5f * cable.glintWidth * strand.signal * size));
        };
        travel (strand.phase, 1.0f, tiers.f2);
        if (look.glass && tiers.f3 > 0.0f)
            travel (strand.phase - 0.18f, 0.5f, tiers.f3);  // a second ripple follows the first
        if (own)
        {
            const ScopedCrossingClip clipped (f.g, clipGroups[static_cast<std::size_t> (strand.clipGroup)]);
            mine.fill (f.g, cable.glintColour);
        }
    }
    shared.fill (f.g, cable.glintColour);
}

void LivingBiome::growSprouts (const BiomeFrame& f, const CordGeometry& geo, int cord, bool crowded, Strand& strand) const
{
    if (crowded)
        return;
    const auto* route = geo.route (cord);
    const auto& run = geo.runs()[static_cast<std::size_t> (cord)];
    const float L = run.length;

    // Boxes near this cable; its own two are kept clear of by the end margins and this alike
    const auto& rb = route->bounds;
    std::vector<CordRect> near;
    for (const auto& b : geo.boxes())
        if (b.bounds.x < rb.x + rb.width + ornamentMargin && b.bounds.x + b.bounds.width > rb.x - ornamentMargin
            && b.bounds.y < rb.y + rb.height + ornamentMargin && b.bounds.y + b.bounds.height > rb.y - ornamentMargin)
            near.push_back (b.bounds);

    int n = 0;
    for (float d = look.cable.sproutFirst; d < L - ornamentMargin; d += look.cable.sproutStep, ++n)
    {
        if (d < ornamentMargin)
            continue;
        const bool open = std::any_of (strand.open.begin(), strand.open.end(), [d] (Interval v) { return d - 4.0f >= v.enter && d + 4.0f <= v.exit; });
        if (! open || std::any_of (run.crossings.begin(), run.crossings.end(), [d, L] (const CordGeometry::Crossing& c) { return std::abs (c.t * L - d) < ornamentMargin; }))
            continue;
        const auto s = routeSample (*route, d);
        const bool boxed = std::any_of (near.begin(), near.end(), [&s] (const CordRect& b)
        {
            return s.position.x > b.x - ornamentMargin && s.position.x < b.x + b.width + ornamentMargin
                && s.position.y > b.y - ornamentMargin && s.position.y < b.y + b.height + ornamentMargin;
        });
        if (boxed)
            continue;
        // On a trunk only the outer lanes grow, outwards; where the strands part they are still too close
        float side = n % 2 == 0 ? strand.sun : -strand.sun;
        if (route->bundle >= 0 && d < route->branchDistance + 2.0f * ornamentMargin)
        {
            if (d > route->branchDistance - 4.0f || (route->lane > 0 && route->lane < route->laneCount - 1))
                continue;
            side = route->lane == 0 ? 1.0f : -1.0f;
        }
        // The room it has to grow into, measured before culling so it never depends on the view
        const auto key = (static_cast<std::uint64_t> (static_cast<std::uint32_t> (cord)) << 20) | static_cast<std::uint64_t> (static_cast<std::uint32_t> (n) & 0xfffffu);
        float room = 16.0f;
        if (const auto found = clearances.find (key); found != clearances.end())
        {
            room = found->second;
        }
        else
        {
            const CordPoint out { -s.tangent.y * side, s.tangent.x * side };
            const float lift = 0.42f * strand.casing / std::max (0.05f, f.zoom);
            room = sproutClearance (geo, cord, { s.position.x + out.x * lift, s.position.y + out.y * lift }, out, d);
            clearances.emplace (key, room);
        }
        // An ornament off screen costs as much as one on it
        const auto at = f.project (s.position);
        if (viewport.enlarged (28.0f * f.zoom).contains (at))
        {
            Sprout sprout { s.position, s.tangent, d, side, n };
            sprout.clearance = room;
            strand.sprouts.push_back (sprout);
        }
    }
}

void LivingBiome::collectTrunks (const BiomeFrame& f, const CordGeometry& geo) const
{
    const auto& runs = geo.runs();
    std::map<int, std::vector<int>> bundles;
    for (std::size_t i = 0; i < runs.size(); ++i)
        if (const auto* route = geo.route (static_cast<int> (i)); route != nullptr && route->bundle >= 0 && route->points.size() > 2)
            bundles[route->bundle].push_back (static_cast<int> (i));
    const living::Field field (f, viewport);
    for (const auto& [bundle, cords] : bundles)
    {
        Trunk trunk;
        bool audio = false, seen = false;
        for (const int i : cords)
        {
            const auto& route = *geo.route (i);
            const auto& wire = geo.cords()[static_cast<std::size_t> (i)];
            const auto fork = routeSample (route, route.branchDistance).position;
            trunk.lanes.push_back ({ &route, fork, wire.faded });
            // The spread ends at the first corner below the socket's own stem
            for (const auto& p : route.points)
                if (p.distance > LoomRouter::escape + 0.5f && p.position.x == fork.x)
                {
                    trunk.top = p.position.y;
                    break;
                }
            for (const auto& cross : runs[static_cast<std::size_t> (i)].crossings)
                if (const auto* other = geo.route (static_cast<int> (cross.other)); other == nullptr || other->bundle != bundle)
                    trunk.busy.push_back (routeSample (route, cross.t * route.length).position.y);
            audio = audio || wire.style == Style::audio;
            const auto& b = route.bounds;
            seen = seen || (b.x < field.x1 + 20.0f && b.x + b.width > field.x0 - 20.0f && b.y < field.y1 + 20.0f && b.y + b.height > field.y0 - 20.0f);
        }
        if (! seen)
            continue;
        std::sort (trunk.lanes.begin(), trunk.lanes.end(), [] (const auto& a, const auto& b) { return a.route->lane < b.route->lane; });
        trunk.colour = audio ? f.colors.audio : f.colors.control;
        trunks.push_back (std::move (trunk));
    }
}

yup::Path LivingBiome::trunkBed (const BiomeFrame& f, const Trunk& trunk, float margin) const
{
    constexpr float runOut = 44.0f;
    const float wide = 0.5f * look.bundling.pitch + margin;
    yup::Path bed;
    std::vector<Pt> left, right;
    for (const auto& lane : trunk.lanes)
    {
        const auto& r = *lane.route;
        const float end = std::min (r.length, r.branchDistance + runOut);
        left.clear();
        right.clear();
        const float taper = r.branchDistance - 6.0f;
        for (float d = 0.0f;;)
        {
            const float out = living::smoothstep (taper, end, d);
            const auto at = routeSample (r, d);
            const Pt side = Pt (at.tangent.y, -at.tangent.x) * ((wide + (0.5f - wide) * out) * f.zoom), centre = f.project (at.position);
            left.push_back (centre - side);
            right.push_back (centre + side);
            if (d >= end)
                break;
            // Fine steps through the spread, none along the straight run, coarse ones out of it
            const bool spread = at.position.y < trunk.top;
            d = std::min (end, ! spread && d < taper ? taper : d + (spread ? 1.5f : 4.0f));
        }
        bed.moveTo (left.front());
        for (std::size_t k = 1; k < left.size(); ++k)
            bed.lineTo (left[k]);
        for (auto k = right.size(); k-- > 0;)
            bed.lineTo (right[k]);
        bed.close();
    }
    return bed;
}

void LivingBiome::buildCordOps (const BiomeFrame& f, const CordGeometry& geo, const CordFeedback& fb, const Tiers& tiers) const
{
    const auto& runs = geo.runs();
    const auto& wires = geo.cords();
    const auto& c = f.colors;
    const auto& cable = look.cable;
    const float z = f.zoom, s = strokeScale (z), px = pixel (f);
    const bool hc = f.highContrast, patternMode = hc || f.nonColor;
    constexpr float clearance = 1.5f;
    const auto casingColour = hc ? c.paper : living::rgb (cable.casingColour);
    const auto butt = yup::StrokeCap::Butt;

    const float otherCasing = others * cable.casing;
    const Widths widths { cable.casing, otherCasing, otherCasing, std::max (1.0f, otherCasing - 1.5f), otherCasing };
    pass.prepare (geo, fb, s, widths);
    const std::size_t n = pass.count;

    trunks.clear();
    if (! hc)
        collectTrunks (f, geo);
    for (const auto& trunk : trunks)
        buildTrunk (f, trunk, tiers, false);

    for (const auto i : pass.order)
    {
        const auto& run = runs[i];
        const auto& wire = wires[i];
        const int ci = static_cast<int> (i);
        const auto* route = geo.route (ci);
        const float L = run.length, len = L * z;
        if (route == nullptr || route->points.size() < 2 || L <= 0.0f || len < 0.5f)
            continue;
        const auto& rb = route->bounds;
        const float around = 28.0f * z + (cable.casing + 3.0f) * s;  // side branches, leaves and the halo
        const yup::Rectangle<float> screenBounds (rb.x * z + f.offset.getX() - around, rb.y * z + f.offset.getY() - around,
                                                  rb.width * z + 2.0f * around, rb.height * z + 2.0f * around);
        if (! screenBounds.intersects (viewport))
            continue;

        const bool selected = ci == fb.selected, traced = ci == fb.traced;
        const bool hovered = contains (fb.hoverCords, i), allowed = hovered && contains (fb.dropCords, i);
        const bool strong = selected || traced || hovered;
        const bool faded = wire.faded && ! strong;
        const bool audio = wire.style == Style::audio, doubled = wire.style == Style::doubled;
        const float family = audio ? 1.0f : others;
        // Clamp to the port pitch where several share a crowded box
        // and to the lanes of its bundle
        const float lanes = route->bundle >= 0 ? look.bundling.pitch : 1.0e6f;
        const float pitch = std::min ({ pass.ends[i].pitchOut, pass.ends[i].pitchIn, lanes }) * z;
        const float casingW = std::min (std::max (1.0f, pitch - px), std::max (px, cable.casing * s * family)) + (pass.width[i] - cordWidth (wire.style, s, widths));
        const float signalW = std::min (casingW, std::max (1.0f, cable.signal * s * family));
        const auto base = wire.style == Style::mod ? c.mod : (audio ? c.audio : c.control);
        // A faded cable: half opacity, or in High Contrast the solid faded tone; a slash either way
        const auto colour = hovered ? (allowed ? c.selection : c.error)
                          : selected ? c.selection
                          : (faded ? (hc ? c.faded : base.withAlpha (0.5f)) : base);

        // Cables of one socket flow into each other there instead of cutting each other off
        const auto merges = [&] (const CordGeometry::Crossing& cross)
        {
            const auto& over = wires[cross.other];
            const bool sameOut = over.from == wire.from && over.fromPort == wire.fromPort, sameIn = over.to == wire.to && over.toPort == wire.toPort;
            return (sameOut && cross.t * L < 28.0f) || (sameIn && (1.0f - cross.t) * L < 28.0f) || ((sameOut || sameIn) && cross.sinAngle < 0.35f);
        };

        // Under every cable painted above: the layers are clipped along that cable (cuts that follow
        // its curve), while ticks, markers and ornaments keep clear of the crossing (`hidden` gaps).
        // High Contrast also hides everything under a box
        emitClipGroup = -1;
        const auto ticks = ticksOf (len, z);
        const float lowerEnv = std::max (pass.env[i], casingW + 4.0f * s);  // halo and lifted casing too
        hidden.clear();
        clip.clear();
        for (const auto& cross : run.crossings)
        {
            if (cross.other >= n || runs[cross.other].length <= 0.0f || pass.rank (geo, cross.other) < pass.rank (geo, i))
                continue;
            if (wire.uncompensated && cross.t >= ticks.lo && cross.t <= ticks.hi)
                continue;
            if (merges (cross))
                continue;
            const float half = CordGeometry::halfGap (pass.env[cross.other], pass.env[i], clearance, cross.sinAngle) / len;
            hidden.push_back ({ cross.t - half, cross.t + half });
            addUpperCrossingCutout (f, geo, cross.other, cross.otherT, pass.env[cross.other], lowerEnv, clearance, cross.sinAngle, true, clip.cutouts);
        }
        if (hc)
        {
            const float pad = 1.5f / len;
            for (const auto& o : run.occlusions)
            {
                hidden.push_back ({ o.enter - pad, o.exit + pad });
                clip.strokeHidden.push_back ({ o.enter - pad, o.exit + pad });
            }
        }
        CordGeometry::visibleSegments (hidden, visible);
        clip.finish (f, geo, i);
        if (clip.strokeVisible.empty())
            continue;
        if (hc)
        {
            exposed = visible;
            covered.clear();
            strokeExposed = clip.strokeVisible;
            strokeCovered.clear();
        }
        else
        {
            splitAtOcclusions (visible, run.occlusions, exposed, covered);
            splitAtOcclusions (clip.strokeVisible, run.occlusions, strokeExposed, strokeCovered);
        }
        if (! hc && ! look.glass)
            tuckUnder (strokeExposed, strokeCovered, look.radius / L, drawn);
        else
            drawn = strokeExposed;
        int group = -1;
        if (! clip.masks.empty())
        {
            group = static_cast<int> (clipGroups.size());
            clipGroups.push_back (clip.masks);
        }
        emitClipGroup = group;  // the cable's own layers (0 .. 5)

        normals.clear();
        for (const auto& p : route->points)
            normals.push_back (Pt (-p.tangent.y, p.tangent.x));
        // The side facing the light at the outlet, kept all the way along
        const float sun = normals.front().getX() + normals.front().getY() <= 0.0f ? 1.0f : -1.0f;
        const Walk centre { *route, f };

        float pattern[4];
        const int count = dashPattern (wire.style, s, patternMode, pattern);
        const auto add = [&] (yup::Path& p, const Walk& w, const std::vector<Interval>& where, bool dashed)
        {
            for (const auto v : where)
                if ((v.exit - v.enter) * len >= 0.5f)
                    w.run (p, v.enter * L, v.exit * L, dashed ? pattern : nullptr, dashed ? count : 0);
        };
        yup::Path solid, dashed;
        add (solid, centre, drawn, false);
        if (count > 0)
            add (dashed, centre, drawn, true);
        const auto& line = count > 0 ? dashed : solid;
        const auto emitCopy = [&] (const yup::Path& p, yup::Color tone, float width, yup::StrokeCap cap)
        {
            auto copy = p;  // shares the built path
            emit (copy, tone, width, cap);
        };

        // 0. A lifted cable: a strong casing in its feedback colour
        if (strong)
        {
            emitCopy (solid, hc ? c.paper : c.paper.withAlpha (0.9f), casingW + 4.0f, butt);
            emitCopy (solid, colour, casingW + 2.0f, butt);
        }

        // 1. The signal's light on what is around it
        if (tiers.f1 > 0.0f && ! f.visuals && ! faded)
            emitCopy (solid, colour.withAlpha (0.12f * tiers.f1), casingW + 3.0f * s, yup::StrokeCap::Round);

        // 2. Casing (High Contrast: paper, so crossings stay apart), 3. signal (doubled: two rails)
        emitCopy (line, faded && ! hc ? casingColour.withAlpha (0.5f) : casingColour, hc ? signalW + 2.0f : casingW, butt);
        const auto shifted = [&] (yup::Path& p, float amount)
        {
            offsets.resize (normals.size());
            for (std::size_t v = 0; v < normals.size(); ++v)
                offsets[v] = normals[v] * amount;
            add (p, Walk { *route, f, &offsets }, drawn, false);
        };
        if (doubled)
        {
            const float rail = std::min (1.5f * s, 0.5f * casingW - 0.5f * px);
            yup::Path rails;
            shifted (rails, rail);
            shifted (rails, -rail);
            emit (rails, colour, std::max (1.0f, 0.38f * signalW), butt);
        }
        else
        {
            emitCopy (line, colour, hc ? std::max (audio ? 2.5f : 1.25f, signalW) : signalW, butt);
        }

        // 4. The sunward strand, inside the signal
        const bool plain = ! hc && ! faded && count == 0 && ! doubled;
        if (plain && tiers.f1 > 0.0f)
        {
            const float w = std::max (px, cable.strand * s * family);
            yup::Path strand;
            shifted (strand, sun * std::min (cable.strandOffset * s * family, std::max (0.0f, 0.5f * (signalW - w))));
            emit (strand, living::rgb (cable.strandColour, 0.9f * tiers.f1), w, butt);
        }

        // 5. Under Clearwater's coat: the signal alone, in phase with the outlet
        if (look.glass && ! strokeCovered.empty())
        {
            yup::Path under;
            add (under, centre, strokeCovered, count > 0);
            emit (under, colour.withAlpha (faded ? 0.29f : 0.58f), signalW, butt);
        }
        emitClipGroup = -1;  // ticks, ornaments and markers are never clipped

        // 6. Latency compensation off: two ticks before the inlet, square to the painted curve; a
        //    hidden pair slides together to the nearest exposed stretch that fits
        float tickLo = 1.0e30f, tickHi = 1.0e30f;
        if (wire.uncompensated)
        {
            float d1 = L - (ticks.back + ticks.gap) / z, d2 = L - (ticks.back - ticks.gap) / z;
            const float margin = (ticks.half * 0.5f + 1.0f) / z, pair = d2 - d1;
            float best = -1.0f, bestShift = 1.0e30f;
            for (const auto v : exposed)
            {
                const float lo = v.enter * L + margin, hi = v.exit * L - margin - pair;
                // An unhidden pair stays where it is, even close to the inlet
                const float at = d1 >= lo && d2 <= v.exit * L ? d1 : (hi >= lo ? std::clamp (d1, lo, hi) : -1.0f);
                if (at >= 0.0f && std::abs (at - d1) < bestShift)
                {
                    bestShift = std::abs (at - d1);
                    best = at;
                }
            }
            if (best >= 0.0f)
            {
                d1 = best;
                d2 = best + pair;
            }
            tickLo = d1;
            tickHi = d2;
            yup::Path marks;
            for (const float d : { d1, d2 })
            {
                const auto sample = routeSample (*route, d);
                const Pt at = f.project (sample.position), normal (-sample.tangent.y, sample.tangent.x);
                marks.moveTo (at + normal * ticks.half);
                marks.lineTo (at - normal * ticks.half);
            }
            emit (marks, hc ? c.ink : colour.withAlpha (1.0f), std::max (hc ? 1.5f : 1.0f, s), butt);
        }

        // 7. What grows and travels on it, from tier 2 (never on a faded, patterned or doubled cable)
        if (plain && ! f.visuals && tiers.f2 > 0.0f && L >= 44.0f)
        {
            Strand strand;
            strand.cord = ci;
            strand.phase = living::unitHash (wireId (wire));
            strand.length = L;
            strand.casing = casingW;
            strand.signal = signalW;
            strand.scale = audio ? 1.0f : 0.78f;
            strand.sun = sun;
            strand.colour = colour;
            strand.clipGroup = group;
            const float keep = ornamentMargin;
            const auto keepOff = [&] (const std::vector<Interval>& from, std::vector<Interval>& to)
            {
                for (const auto v : from)
                {
                    const float lo = std::max (v.enter * L, 4.0f), hi = std::min (v.exit * L, L - 4.0f);
                    if (const float before = std::min (hi, tickLo - keep); before > lo)
                        to.push_back ({ lo, before });
                    if (const float after = std::max (lo, tickHi + keep); after < hi && tickHi < L)
                        to.push_back ({ after, hi });
                }
            };
            keepOff (exposed, strand.open);
            keepOff (strokeExposed, strand.flow);
            const bool crowded = static_cast<float> (run.crossings.size()) * 40.0f > L || pass.ends[i].fanIn > 4;
            growSprouts (f, geo, ci, crowded, strand);
            buildSprouts (f, strand, tiers);
            strands.push_back (std::move (strand));
        }

        // 8. Markers: a thin control cable's hollow midpoint square (without colour), a faded
        //    cable's slash, and the drop check or cross beside the visible point nearest the box
        const bool square = patternMode && wire.style == Style::control, slashed = wire.faded && ! strong;
        if (len > 120.0f && (square || slashed))
        {
            const float r = 2.5f * s;
            if (const auto at = nearestVisible (exposed, len, 0.5f * len, 2.0f * r + 4.0f, r + 2.0f))
            {
                const auto sample = routeSample (*route, *at / z);
                const Pt m = f.project (sample.position), t (sample.tangent.x, sample.tangent.y), nrm (-t.getY(), t.getX());
                if (square)
                {
                    yup::Path box, edge;
                    box.addRectangle (m.getX() - r, m.getY() - r, 2.0f * r, 2.0f * r);
                    edge.addRectangle (m.getX() - r, m.getY() - r, 2.0f * r, 2.0f * r);
                    emit (box, c.paper, 0.0f, butt, true);
                    emit (edge, colour.withAlpha (1.0f), hc ? 1.25f : 1.0f, butt);
                }
                if (slashed)
                {
                    const auto off = square ? t * (2.5f * r) : Pt {};
                    yup::Path slash;
                    slash.moveTo (m + off + nrm * (1.6f * r) - t * r);
                    slash.lineTo (m + off - nrm * (1.6f * r) + t * r);
                    emit (slash, hc ? c.faded : base, hc ? 1.5f : 1.25f, butt);
                }
            }
        }
        if (hovered)
        {
            float target = 0.5f * len;
            if (fb.dropBox.has_value())
            {
                // The route point nearest the dragged box's centre
                const auto p = (fb.dropBox->getCenter() - f.offset) / z;
                float best = 1.0e30f;
                for (std::size_t k = 0; k + 1 < route->points.size(); ++k)
                {
                    const auto a = route->points[k].position, b = route->points[k + 1].position;
                    const float ax = b.x - a.x, ay = b.y - a.y, l2 = ax * ax + ay * ay;
                    const float t = l2 > 0.0f ? std::clamp (((p.getX() - a.x) * ax + (p.getY() - a.y) * ay) / l2, 0.0f, 1.0f) : 0.0f;
                    const float qx = a.x + ax * t - p.getX(), qy = a.y + ay * t - p.getY();
                    if (const float d2 = qx * qx + qy * qy; d2 < best)
                    {
                        best = d2;
                        target = std::lerp (route->points[k].distance, route->points[k + 1].distance, t) * z;
                    }
                }
            }
            if (const auto at = nearestVisible (exposed, len, target, 4.0f, 5.0f * s))
            {
                const auto sample = routeSample (*route, *at / z);
                const Pt normal (-sample.tangent.y, sample.tangent.x);
                yup::Path check;
                addCheck (check, f.project (sample.position) + normal * (7.0f * s + 0.5f * casingW), 3.5f * s, allowed);
                emit (check, colour, 1.5f, butt);
            }
        }
    }
    for (const auto& trunk : trunks)
        buildTrunk (f, trunk, tiers, true);
}

bool LivingBiome::stampBody (const BiomeFrame& f, yup::Rectangle<float> r, int lod, float opacity) const
{
    auto& g = f.g;
    const float scale = YuiStampCache::scaleOf (g);
    if (scale <= 0.0f)
        return false;
    const float z = f.zoom, zb = YuiStampCache::bucketFor (z), H = look.metrics.height;
    const int bucket = YuiStampCache::bucketIndex (z);
    const auto snap = [scale] (float v) { return std::round (v * scale) / scale; };
    const auto snapUp = [scale] (float v) { return std::ceil (v * scale - 1.0e-3f) / scale; };
    // The margins are inside the component, so the cache's own (one for both axes) stays 0: 2 u and a
    // pixel at the outer ends, the drawing's reach and a pixel above and below, where the height's
    // rounding is shared out
    const float mx = 2.0f * zb + 1.0f / scale;
    const float compH = snapUp (H * zb + 2.0f * (look.marginY * zb + 1.0f / scale));
    const float my = 0.5f * (compH - H * zb);
    const float ky = z / zb, top = r.getY() - my * ky, height = compH * ky;
    // The two seams, on physical pixels: the ends keep their art, the middle fills what is between
    const float s1 = snap (r.getX() + 18.0f * z), s2 = std::max (s1, snap (r.getRight() - 18.0f * z));

    const auto saved = g.saveState();
    g.setOpacity (g.getOpacity() * opacity);
    for (int part = 1; part <= 3; ++part)
    {
        const bool end = part != 2;
        const float partW = end ? 18.0f : 8.0f, partMx = end ? mx : 0.0f;
        const float compW = snapUp (partW * zb + partMx);
        yup::Rectangle<float> dest;
        if (part == 1)
        {
            const float kx = (s1 - r.getX()) / (compW - mx);
            dest = { r.getX() - mx * kx, top, compW * kx, height };
        }
        else if (part == 2)
        {
            if (s2 - s1 < 0.5f / scale)
                continue;
            dest = { s1, top, s2 - s1, height };
        }
        else
        {
            const float kx = (r.getRight() - s2) / (compW - mx);
            dest = { s2, top, compW * kx, height };
        }
        const auto key = YuiStampCache::faceKey (partW, H, 0, 0, 0, 0, 0, 0, YuiStampCache::faceFlags (false, false, part, lod, f.visuals), bucket, scale);
        const bool ok = faces->stamp (g, key, { compW, compH }, 0.0f, dest, [&] (yup::Component& comp)
        {
            comp.setProperty ("z", static_cast<double> (zb));
            comp.setProperty ("px", static_cast<double> (1.0f / scale));
            comp.setProperty ("part", part);
            comp.setProperty ("mx", static_cast<double> (partMx));
            comp.setProperty ("my", static_cast<double> (my));
            comp.setProperty ("lod", lod);
            comp.setProperty ("visuals", f.visuals);
            comp.setProperty ("highContrast", false);
            comp.setProperty ("nonColor", f.nonColor);
            for (const char* state : { "selected", "error", "marked", "awaitingKey", "showLabel", "sheet" })
                comp.setProperty (state, false);
            for (const char* mask : { "numInputs", "numOutputs", "modInMask", "modOutMask", "connInMask", "connOutMask" })
                comp.setProperty (mask, 0);
        });
        if (! ok)
            return false;
        ++stampedParts;
    }
    return true;
}

void LivingBiome::paintBodyNative (const BiomeFrame& f, yup::Rectangle<float> r, bool withOrnament) const
{
    auto& g = f.g;
    const float z = f.zoom;
    const auto shape = roundedRect (r, look.radius * z);
    if (! look.glass)
    {
        g.setFillColor (f.colors.face);
        g.fillPath (shape);
    }
    else
    {
        // A thin skirt, then the rest of the coat over the text band: together exactly `coat` there
        const float skirt = skirtAlpha (isDark()), coat = coatAlpha (isDark());
        g.setFillColor (f.colors.face.withAlpha (skirt));
        g.fillPath (shape);
        const auto saved = g.saveState();
        g.setClipPath (shape);
        g.setFillColor (f.colors.face.withAlpha ((coat - skirt) / (1.0f - skirt)));
        g.fillRect (r.getX() + 4.0f * z, r.getY() + 5.0f * z, std::max (0.0f, r.getWidth() - 8.0f * z), std::max (0.0f, r.getHeight() - 9.0f * z));
    }
    // Once the generated ornaments show, the fallback's fixed one would double them
    if (withOrnament)
        paintFallbackOrnament (f, r);
}

void LivingBiome::paintBox (const BiomeFrame& f, const BoxPaintState& st) const
{
    auto& g = f.g;
    const auto& c = f.colors;
    const auto r = st.bounds;
    const float z = f.zoom;
    // The furthest anything reaches from a body: its ornaments, state cues and key cap
    if (! r.enlarged (20.0f * std::max (1.0f, z)).intersects (viewport))
        return;
    const auto tiers = Tiers::of (f);
    const auto shape = roundedRect (r, look.radius * z);

    if (f.highContrast)
    {
        ++nativeFaces;
        const float rim = std::max (1.25f, z);
        g.setFillColor (c.face);
        g.fillPath (shape);
        g.setStrokeColor (c.ink);
        g.setStrokeWidth (rim);
        g.setStrokePosition (yup::StrokePosition::Inside);
        g.strokePath (shape);
        g.setStrokePosition (yup::StrokePosition::Center);
        if (tiers.high >= 1)
        {
            g.setStrokeColor (c.detail);
            g.strokePath (roundedRect (r.reduced (2.6f * z), (look.radius - 2.6f) * z));
        }
        paintStates (f, st);
        return;
    }

    bool stamped = faces->isReady();
    if (stamped && tiers.low != tiers.high && tiers.mix > 0.0f)
    {
        // Crossfade between two settled bodies with two source-over draws. Drawn plainly, the older
        // one at 1 - F and the newer at F, a translucent coat of coverage a would thin; at
        // (1 - F) / (1 - F a) under F the coverage is a at every F:
        //   1 - (1 - F a) (1 - p a) = a. An opaque body (a = 1) stays under the newer one whole.
        // (An exact mix would add premultiplied colours, but this renderer's additive blend adds no
        // coverage to a transparent target.)
        const float a = look.glass ? coatAlpha (isDark()) : 1.0f, F = tiers.mix;
        const float under = F < 1.0f ? (1.0f - F) / (1.0f - F * a) : 0.0f;
        stamped = stampBody (f, r, tiers.low, under) && stampBody (f, r, tiers.high, F);
    }
    else if (stamped)
    {
        stamped = stampBody (f, r, tiers.mix > 0.0f ? tiers.high : tiers.low, 1.0f);
    }
    if (! stamped)
    {
        ++nativeFaces;
        paintBodyNative (f, r, tiers.f1 <= 0.0f);
    }
    g.setStrokeColor (c.outline);
    g.setStrokeWidth (std::max (pixel (f), look.metrics.border * z));
    g.setStrokePosition (yup::StrokePosition::Inside);
    g.strokePath (shape);
    g.setStrokePosition (yup::StrokePosition::Center);
    // Sheen on the stamped material (curl dew, the waterline), then what grows on this body; states,
    // sockets and labels always paint over both
    if (tiers.f1 > 0.0f)
    {
        const Clock clock (f);
        if (stamped)
            paintEdgeAccents (f, st, living::unitHash (st.box.id), clock, tiers);
        const auto saved = g.saveState();
        paintBoxOrnaments (f, st, clock, tiers);
        g.setFeather (0.0f);
    }
    paintStates (f, st);
}

const ecology::SiteTable::Entry* LivingBiome::ecologyEntry (const BoxPaintState& st) const
{
    if (siteTable.geometry() == nullptr)
        return nullptr;
    return siteTable.find (st.box.id);
}

bool LivingBiome::clearOfSockets (const BiomeFrame& f, const BoxPaintState& st, const ecology::Site& site) const
{
    if (st.ports == nullptr)
        return true;
    const float z = std::max (1.0e-3f, f.zoom);
    for (const auto& list : { st.ports->inputs, st.ports->outputs })
        for (const auto& p : list)
        {
            const CordPoint local { (p.center.getX() - st.bounds.getX()) / z, (p.center.getY() - st.bounds.getY()) / z };
            if (ecology::rectDistance (local, site.ink) < ecology::portExclusion - 0.25f)
                return false;
        }
    return true;
}

const ecology::CritterPose* LivingBiome::stepCritter (const BiomeFrame& f, const CordGeometry& geo, const living::Field& field, ecology::CritterKind kind, const Tiers& tiers) const
{
    ecology::CritterInput in;
    in.kind = kind;
    in.t = f.timeSeconds;
    in.view = { field.x0, field.y0, field.x1 - field.x0, field.y1 - field.y0 };
    in.zoom = f.zoom;
    in.geo = &geo;
    in.signature = siteTable.signature();
    in.ornaments = tiers.f1 > 0.0f && ! f.visuals;  // Visuals: no ornament encounters
    const float bottom = field.y1, motion = Clock (f).motion;
    in.motion = motion;
    const auto w = world();
    ecology::updateCritter (critterState, in, [this, w, bottom, motion] (double from, double to, CordRect region, std::vector<ecology::WorldEvent>& out)
    {
        ecology::collectEvents (w, siteTable, from, to, region, bottom, motion, out);
    });
    return critterState.pose.visible ? &critterState.pose : nullptr;
}

std::optional<CritterSnapshot> LivingBiome::critterSnapshot() const noexcept
{
    // The animal is only stepped (and shown) outside High Contrast, above zoom .55
    if (lastHC || ! (lastZoom > 0.55f))
        return std::nullopt;
    return BiomeCritterLayer::snapshotOf (critterState);
}

void LivingBiome::placeCritterAt (const CritterSnapshot& snap) { BiomeCritterLayer::placeInto (critterState, snap); }

bool LivingBiome::dropCritterFood (CordGeometry::Vec2 canvasPos, double timeSeconds) { return ecology::dropCritterFood (critterState, canvasPos, timeSeconds); }

void LivingBiome::paintCritterFoods (const BiomeFrame& f, const living::Field& field, ecology::CritterKind kind) const
{
    const float fade = critterFade (f);
    if (f.highContrast || fade <= 0.002f)
        return;
    auto& g = f.g;
    const auto saved = g.saveState();
    g.setOpacity (g.getOpacity() * fade);
    const Clock clock (f);
    critterfx::paintFoods (f, field, critterState, kind, isDark(), clock.motion, clock.glow, critterScratch);
    g.setFeather (0.0f);
}

void LivingBiome::paintCritterParticles (const BiomeFrame& f, const living::Field& field, ecology::CritterKind kind, std::uint32_t tone0, std::uint32_t tone1, float alpha) const
{
    if (f.highContrast || alpha <= 0.002f)
        return;
    auto& g = f.g;
    const auto saved = g.saveState();
    g.setOpacity (g.getOpacity() * alpha);
    g.setStrokeCap (yup::StrokeCap::Round);
    critterfx::paintParticles (f, field, critterState, kind, isDark(), tone0, tone1, Clock (f).glow, critterScratch);
    g.setStrokeCap (yup::StrokeCap::Butt);
}

float LivingBiome::accentRoom (const BiomeFrame& f, const BoxPaintState& st, float x, float y, float halfW, float halfH) const
{
    const float z = f.zoom, W = st.bounds.getWidth() / z, H = look.metrics.height, padX = look.metrics.padX;
    if (x + halfW > padX && x - halfW < W - padX && y + halfH > 5.0f && y - halfH < 30.0f)
        return 0.0f;
    float nearest = 1.0e6f;
    const auto keepFrom = [&] (float left, float topEdge, float w, float h)
    {
        const float dx = std::max ({ 0.0f, left - (x + halfW), x - halfW - (left + w) });
        const float dy = std::max ({ 0.0f, topEdge - (y + halfH), y - halfH - (topEdge + h) });
        nearest = std::min (nearest, std::hypot (dx, dy));
    };
    if (st.ports != nullptr)
        for (const auto& list : { st.ports->inputs, st.ports->outputs })
            for (const auto& p : list)
                keepFrom ((p.center.getX() - st.bounds.getX()) / z, (p.center.getY() - st.bounds.getY()) / z, 0.0f, 0.0f);
    if (st.box.key != 0 || st.awaitingKey)
        keepFrom (-17.0f, 10.0f, 14.0f, 14.0f);
    if (st.box.error)
        keepFrom (W - 13.1f, 12.0f, 9.0f, 9.0f);
    if (st.selected)
    {
        keepFrom (-4.0f, -4.0f, 5.0f, 2.0f);
        keepFrom (W - 1.0f, H + 2.0f, 5.0f, 2.0f);
    }
    // Nothing within 4.5 u; a moving accent fades over the next 1 u instead of blinking out
    return living::smoothstep (4.5f, 5.5f, nearest);
}

void LivingBiome::paintStates (const BiomeFrame& f, const BoxPaintState& st) const
{
    auto& g = f.g;
    const auto& c = f.colors;
    const auto r = st.bounds;
    const float z = f.zoom, u = std::max (1.0f, z);  // state cues never shrink below unity
    const bool hc = f.highContrast;
    const auto accent = hc || f.nonColor ? c.ink : c.selection;

    // Selected: a second contour 2 u outside the body, and a 5 x 2 u tab at two opposite corners
    if (st.selected)
    {
        g.setStrokeColor (accent);
        g.setStrokeWidth (1.5f * u);
        g.strokePath (roundedRect (r.enlarged (2.0f * u), look.radius * z + 2.0f * u));
        g.setFillColor (accent);
        g.fillRect (r.getX() - 4.0f * u, r.getY() - 4.0f * u, 5.0f * u, 2.0f * u);
        g.fillRect (r.getRight() - 1.0f * u, r.getBottom() + 2.0f * u, 5.0f * u, 2.0f * u);
    }

    // Marked: twin index strokes inside the left pad
    if (st.marked)
    {
        g.setFillColor (accent);
        for (const float x : { 6.0f, 9.5f })
            g.fillRect (r.getX() + x * z, r.getY() + 12.0f * z, std::max (1.0f, 1.6f * z), 10.0f * z);
    }

    // Error: a solid warning triangle with a punched exclamation in the right pad
    if (st.box.error)
    {
        const float cx = r.getRight() - 8.6f * z, cy = r.getY() + 17.0f * z;
        yup::Path tri;
        tri.moveTo (cx, cy - 5.0f * z);
        tri.lineTo (cx + 4.5f * z, cy + 4.0f * z);
        tri.lineTo (cx - 4.5f * z, cy + 4.0f * z);
        tri.closeSubPath();
        g.setFillColor (hc ? c.ink : c.error);
        g.fillPath (tri);
        g.setFillColor (c.face);
        g.fillRect (cx - 0.65f * z, cy - 2.0f * z, 1.3f * z, 3.1f * z);
        g.fillEllipse (cx - 0.73f * z, cy + 1.82f * z, 1.46f * z, 1.46f * z);
    }
}

void LivingBiome::paintPorts (const BiomeFrame& f, const BoxPaintState& st, const BoxPorts& ports) const
{
    if (! st.bounds.enlarged (6.0f * f.zoom).intersects (viewport))
        return;
    auto& g = f.g;
    const auto& c = f.colors;
    const float z = f.zoom, px = pixel (f);
    const bool hc = f.highContrast, mono = hc || f.nonColor;
    const float rim = hc ? std::max (1.25f, z) : std::max (px, 0.6f * z);
    const auto tiers = Tiers::of (f);
    const float span = st.bounds.getWidth() - 2.0f * look.metrics.portInset * z;

    for (const bool input : { true, false })
    {
        const auto list = input ? ports.inputs : ports.outputs;
        if (list.empty())
            continue;
        // One row, batched by paint. On a crowded edge the bezel shrinks (its rim included) to the
        // pitch less a pixel, and the ornaments go first
        const float pitch = list.size() <= 1 ? 1.0e6f : span / static_cast<float> (list.size() - 1);
        const float bezel = std::max (px, std::min (3.6f * z, 0.5f * (pitch - rim - px)));
        const float bore = 0.55f * bezel, line = std::min (0.72f * bore, rim);
        yup::Path bezels, open, filled, filledMod, rings, ringsMod;
        const auto addBore = [bore] (yup::Path& p, const BoxPorts::Port& port)
        {
            const float x = port.center.getX(), y = port.center.getY(), d = 1.2f * bore;
            if (! port.modulation)
            {
                p.addCenteredEllipse (x, y, bore, bore);
                return;
            }
            p.moveTo (x, y - d);
            p.lineTo (x + d, y);
            p.lineTo (x, y + d);
            p.lineTo (x - d, y);
            p.closeSubPath();
        };
        for (const auto& p : list)
        {
            bezels.addCenteredEllipse (p.center, bezel, bezel);
            addBore (p.connected ? (p.modulation ? filledMod : filled) : open, p);
            addBore (p.modulation ? ringsMod : rings, p);
        }
        const auto fill = [&] (const yup::Path& p, yup::Color colour)
        {
            if (p.isEmpty())
                return;
            g.setFillColor (colour);
            g.fillPath (p);
        };
        const auto stroke = [&] (const yup::Path& p, yup::Color colour, float width)
        {
            if (p.isEmpty())
                return;
            g.setStrokeColor (colour);
            g.setStrokeWidth (width);
            g.strokePath (p);
        };
        const auto tone = mono ? c.ink : c.socket, modTone = mono ? c.ink : c.mod;
        fill (bezels, hc ? c.face : c.recess);
        stroke (bezels, hc ? c.ink : c.outline, rim);
        fill (open, c.face);
        fill (filled, tone);
        fill (filledMod, modTone);
        stroke (rings, tone, line);
        stroke (ringsMod, modTone, line);

        if (tiers.f2 <= 0.0f || pitch <= 9.0f * z)
            continue;
        const Clock clock (f);
        const float h = living::unitHash (st.box.id);
        yup::Path dots;
        for (const auto& p : list)
        {
            paintSocketGlint (f, p.center, input, h, clock, tiers);
            if (p.connected)
                dots.addCenteredEllipse (p.center.getX() + 0.8f * z, p.center.getY() + 0.75f * z, 0.42f * z, 0.42f * z);
        }
        if (tiers.f3 > 0.0f)
            fill (dots, c.face.withAlpha (tiers.f3));
    }
}

void LivingBiome::paintKeyCap (const BiomeFrame& f, const KeyCapState& k) const
{
    auto& g = f.g;
    const auto& c = f.colors;
    const auto r = k.bounds;
    const float u = r.getWidth() / 14.0f;  // the cap is 14 x 14 canvas units
    const auto letter = yup::String (std::string (1, k.key));
    if (k.key != '?')
    {
        g.setFillColor (c.ink);
        g.fillRoundedRect (r, 4.0f * u);
        g.setFillColor (c.paper);
        g.fillFittedText (letter, font.withHeight (11.0f * u), r, yup::Justification::center);
        return;
    }
    // Choosing a key: an outlined cap with a question mark and a double underline
    g.setFillColor (c.paper);
    g.fillRoundedRect (r, 4.0f * u);
    g.setStrokeColor (f.highContrast || f.nonColor ? c.ink : c.selection);
    g.setStrokeWidth (std::max (1.0f, 1.4f * u));
    g.strokeRoundedRect (r, 4.0f * u);
    g.setFillColor (c.ink);
    g.fillFittedText (letter, font.withHeight (12.0f * u), r.withTrimmedBottom (3.0f * u), yup::Justification::center);
    for (const float y : { 10.6f, 12.2f })
        g.fillRect (r.getX() + 4.0f * u, r.getY() + y * u, 6.0f * u, std::max (pixel (f), 0.8f * u));
}

void LivingBiome::paintOverlayFeedback (const BiomeFrame& f, const OverlayState& o) const
{
    // The traced cable's ends: a selection ring over a paper halo
    const float s = strokeScale (f.zoom);
    paintOverlay (f, o, font, look.typography.height, 4.0f, [&] (Pt p)
    {
        auto& g = f.g;
        const float r = 4.5f * s;
        g.setStrokeColor (f.colors.paper);
        g.setStrokeWidth (3.5f);
        g.strokeEllipse (p.getX() - r, p.getY() - r, 2.0f * r, 2.0f * r);
        g.setStrokeColor (f.highContrast || f.nonColor ? f.colors.ink : f.colors.selection);
        g.setStrokeWidth (1.75f);
        g.strokeEllipse (p.getX() - r, p.getY() - r, 2.0f * r, 2.0f * r);
    });
}

//==============================================================================
yup::String LivingBiome::describe() const
{
    const auto& st = faces->getStats();
    const auto whole = [] (std::int64_t v) { return yup::String (static_cast<yup::int64> (v)); };
    yup::String line;
    line << "yui=" << (faces->isReady() ? "ok" : "fallback") << " load=" << yup::String (faces->getLoadMs(), 1) << "ms"
         << " stamps: hits=" << whole (st.hits) << " misses=" << whole (st.misses) << " entries=" << yup::String (static_cast<int> (st.entries))
         << " mb=" << yup::String (static_cast<double> (st.bytes) / (1024.0 * 1024.0), 2) << " evicted=" << whole (st.evictions)
         << " render=" << yup::String (st.renderMs, 1) << "ms parts=" << whole (stampedParts) << " native-faces=" << whole (nativeFaces)
         << " shadows=" << whole (shadowShapes) << " motes=" << whole (static_cast<std::int64_t> (motes.size()))
         << " strands=" << whole (static_cast<std::int64_t> (strands.size())) << " cord-builds=" << whole (cordBuilds)
         << " routes: segments=" << whole (static_cast<std::int64_t> (segments)) << " crossings=" << whole (static_cast<std::int64_t> (crossings))
         << " rebuild=" << yup::String (rebuildMs, 2) << "ms";
    if (! faces->isReady())
        line << " (" << faces->getError() << ")";
    return line;
}

void LivingBiome::resetStats()
{
    faces->resetStats();
    nativeFaces = 0;
    stampedParts = 0;
    shadowShapes = 0;
    cordBuilds = 0;
}

} // namespace tubarig
