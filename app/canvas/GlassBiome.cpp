// SPDX-License-Identifier: GPL-2.0-or-later
#include "GlassBiome.h"
#include "Canvas.h"
#include "app/ui/Theme.h"

#include <algorithm>
#include <bit>
#include <cmath>

namespace tubarig
{

using namespace biomepaint;

namespace
{
using Pt = yup::Point<float>;
using Interval = CordGeometry::Interval;

/** Unit normals at each vertex of a route, square to the painted curve. */
void vertexNormals (const CordRoute& r, std::vector<Pt>& out)
{
    out.clear();
    for (const auto& p : r.points)
        out.push_back (Pt (-p.tangent.y, p.tangent.x));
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
    it, each vertex moved by its screen offset (none: the centreline). One continuous subpath per
    stretch: the cubics of RouteCurve.h, so there are no corners at any zoom. An offset that varies
    along the route passes the directions it leans to as well. */
struct Walk
{
    const CordRoute& r;
    const BiomeFrame& f;
    const std::vector<Pt>* offs = nullptr;
    const std::vector<Pt>* dirs = nullptr;

    CordPoint vertex (std::size_t k) const
    {
        const auto p = f.project (r.points[k].position);
        return offs != nullptr ? CordPoint { p.getX() + (*offs)[k].getX(), p.getY() + (*offs)[k].getY() } : CordPoint { p.getX(), p.getY() };
    }
    CordPoint direction (std::size_t k) const
    {
        return dirs != nullptr ? CordPoint { (*dirs)[k].getX(), (*dirs)[k].getY() } : r.points[k].tangent;
    }
    RouteCurve chord (std::size_t k) const { return RouteCurve::through (vertex (k), direction (k), vertex (k + 1), direction (k + 1)); }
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
    /** The outline of [d0, d1] with a half-width (screen px) that is a function of arc distance. */
    template <class HalfWidth>
    void ribbon (yup::Path& p, float d0, float d1, HalfWidth&& half) const
    {
        if (d1 <= d0 || r.points.size() < 2)
            return;
        struct Rib
        {
            CordPoint left, right, along;
        };
        Rib ribs[CurveRouter::maxSegments + 3];
        std::size_t n = 0;
        const auto add = [&] (float d)
        {
            const auto s = routeSample (r, d);
            const auto at = f.project (s.position);
            const float w = half (d), nx = -s.tangent.y * w, ny = s.tangent.x * w;
            if (n < std::size (ribs))
                ribs[n++] = { { at.getX() + nx, at.getY() + ny }, { at.getX() - nx, at.getY() - ny }, s.tangent };
        };
        const float skip = 0.02f * (d1 - d0) / static_cast<float> (r.points.size());
        add (d0);
        for (const auto& v : r.points)
            if (v.distance > d0 + skip && v.distance < d1 - skip)
                add (v.distance);
        add (d1);
        p.moveTo (ribs[0].left.x, ribs[0].left.y);
        for (std::size_t k = 1; k < n; ++k)
            addCurve (p, RouteCurve::through (ribs[k - 1].left, ribs[k - 1].along, ribs[k].left, ribs[k].along));
        p.lineTo (ribs[n - 1].right.x, ribs[n - 1].right.y);
        const auto back = [] (CordPoint v) { return CordPoint { -v.x, -v.y }; };
        for (std::size_t k = n - 1; k > 0; --k)
            addCurve (p, RouteCurve::through (ribs[k].right, back (ribs[k].along), ribs[k - 1].right, back (ribs[k - 1].along)));
        p.closeSubPath();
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

bool inside (const std::vector<Interval>& list, float t)
{
    return std::any_of (list.begin(), list.end(), [t] (Interval v) { return t >= v.enter && t <= v.exit; });
}

/** Glass dash patterns (logical px at unity, times s): dotted 1/4, dashed 6/4 and, without colour,
    modulation 7/3/1/3. Solid otherwise. */
int glassPattern (Style style, float s, bool patternMode, float* out)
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
} // namespace

//==============================================================================
GlassBiome::GlassBiome (const GlassLook& lookIn)
    : look (lookIn)
    , font (yup::ApplicationTheme::getGlobalTheme()->getDefaultFont())
    , router (lookIn.mode)
    , faces (YuiStampCache::shared (lookIn.resource, lookIn.drawing))
    , critter (lookIn.critter)
{
}

int GlassBiome::partBucket (float zoom) noexcept
{
    const int k = YuiStampCache::bucketIndex (zoom);
    return zoom > 1.8f ? k : std::min (k, 2);
}

yup::ThemePalette GlassBiome::paletteFor (const biome::BiomeColors& c, bool dark)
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
    // Keep in step with the lists at the top of black_tide.yui, jellybean.yui and ion_kiln.yui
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

void GlassBiome::syncAppearance (const BiomeFrame& f) const
{
    if (faces->getRevision() != biome::appearanceRevision())
        faces->setAppearance (biome::appearanceRevision(), paletteFor (f.colors, theme::mode() != theme::Mode::light));
}

bool GlassBiome::clearOfTicks (const CordGeometry& geo, int cord, float t, float zoom, float halfSpan)
{
    const auto& runs = geo.runs();
    const auto& wires = geo.cords();
    const auto i = static_cast<std::size_t> (cord);
    const float len = runs[i].length * zoom;
    if (len <= 0.0f)
        return false;
    const float h = halfSpan / len, margin = 8.0f * zoom / len;
    if (t - h < margin || t + h > 1.0f - margin)
        return false;
    if (! wires[i].uncompensated)
        return true;
    const auto ticks = ticksOf (len, zoom);
    return t + h < ticks.lo - 4.0f * zoom / len || t - h > ticks.hi + 4.0f * zoom / len;
}

//==============================================================================
void GlassBiome::paintSurface (const BiomeFrame& f, const CanvasViewport& view) const
{
    syncAppearance (f);
    viewport = view.bounds;
    critter.viewport = view.bounds;
    f.g.setFillColor (f.colors.paper);
    f.g.fillAll();
    if (! f.highContrast && ! f.visuals)
        paintFloor (f, view);
}

void GlassBiome::paintTiles (const BiomeFrame& f, const CanvasViewport& view, float period, yup::Color colour,
                             const std::function<void (yup::Graphics&, float)>& paint) const
{
    const float z = f.zoom;
    if (z < 0.5f)
        return;
    auto& g = f.g;
    // Keys of a tile never meet a face's in the drawing's cache
    const float zb = YuiStampCache::bucketFor (z), scale = YuiStampCache::scaleOf (g);
    const YuiStampCache::Key key { { YuiStampCache::tileKind, YuiStampCache::bucketIndex (z), 0,
                                     static_cast<std::int64_t> (std::lround (scale * 4.0f)), static_cast<std::int64_t> (colour.getARGB()) } };
    const auto tileOf = [&] (float screen, float offset) { return static_cast<int> (std::floor ((screen - offset) / (z * period))); };
    const int x0 = tileOf (view.bounds.getX(), f.offset.getX()), x1 = tileOf (view.bounds.getRight(), f.offset.getX());
    const int y0 = tileOf (view.bounds.getY(), f.offset.getY()), y1 = tileOf (view.bounds.getBottom(), f.offset.getY());
    const auto paintTile = [&] (yup::Graphics& tg)
    {
        tg.setFillColor (colour);
        paint (tg, zb);
    };
    for (int ty = y0; ty <= y1; ++ty)
        for (int tx = x0; tx <= x1; ++tx)
        {
            const yup::Rectangle<float> dest (static_cast<float> (tx) * period * z + f.offset.getX(), static_cast<float> (ty) * period * z + f.offset.getY(),
                                              period * z, period * z);
            faces->stampNative (g, key, { period * zb, period * zb }, 0.0f, dest, paintTile);
        }
}

namespace
{
/** FNV-style mixing of what a cached frame of cable or shadow ops depends on. */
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
} // namespace

//==============================================================================
void GlassBiome::paintBoxShadows (const BiomeFrame& f, std::span<const CordGeometry::Box> boxes) const
{
    if (f.highContrast || boxes.empty())
        return;
    auto& g = f.g;
    const bool dark = theme::mode() != theme::Mode::light;
    const float z = f.zoom;
    const int lod = lodOf (z);
    const auto colour = yup::Color (dark ? look.shadowDark : look.shadowLight);
    const auto saved = g.saveState();

    // Penumbra first (dropped at overview), then the cast; one feathered fill each for every box
    // on screen (the union of their footprints, so overlaps never double-darken). The two paths
    // are kept while the boxes, zoom and view stay put.
    Signature sig;
    sig.add (z); sig.add (f.offset.getX()); sig.add (f.offset.getY()); sig.add (viewport);
    for (const auto& b : boxes)
    {
        sig.add (b.bounds.x); sig.add (b.bounds.y); sig.add (b.bounds.width); sig.add (b.bounds.height);
    }
    if (sig.h != shadowSignature || shadowPaths.size() != 2)
    {
        shadowSignature = sig.h;
        shadowPaths.assign (2, yup::Path());
        shadowCounts = { 0, 0 };
        for (int layerIndex = 0; layerIndex < 2; ++layerIndex)
        {
            const auto& layer = layerIndex == 0 ? look.penumbra : look.cast;
            const bool cast = layerIndex == 1;
            const float feather = layer.feather * z;
            auto& path = shadowPaths[static_cast<std::size_t> (layerIndex)];
            for (const auto& b : boxes)
            {
                const yup::Rectangle<float> r (b.bounds.x * z + f.offset.getX(), b.bounds.y * z + f.offset.getY(), b.bounds.width * z, b.bounds.height * z);
                auto fp = cast ? r.reduced (1.0f * z) : r.enlarged (3.0f * z);
                fp = fp.translated (layer.dx * z, layer.dy * z);
                if (fp.getWidth() <= 0.0f || fp.getHeight() <= 0.0f || ! fp.enlarged (feather).intersects (viewport))
                    continue;
                path.addRoundedRectangle (fp, std::min (layer.radius * z, 0.5f * std::min (fp.getWidth(), fp.getHeight())));
                ++shadowCounts[static_cast<std::size_t> (layerIndex)];
            }
        }
    }
    for (int layerIndex = 0; layerIndex < 2; ++layerIndex)
    {
        const auto& layer = layerIndex == 0 ? look.penumbra : look.cast;
        const auto li = static_cast<std::size_t> (layerIndex);
        if ((layerIndex == 0 && lod == 0) || shadowCounts[li] == 0)
            continue;
        float alpha = dark ? layer.alphaDark : layer.alphaLight;
        if (f.visuals)
            alpha *= 0.5f;
        g.setFeather (layer.feather * z);
        g.setFillColor (colour.withAlpha (alpha));
        g.fillPath (shadowPaths[li]);
        shadowShapes += shadowCounts[li];
    }
    g.setFeather (0.0f);
}

//==============================================================================

void GlassBiome::emit (yup::Path& p, yup::Color colour, float width, yup::StrokeCap cap, bool fill) const
{
    if (p.isEmpty())
        return;
    ops.push_back ({ std::move (p), colour, width, cap, fill, emitGroup });
    p = yup::Path();
}

void GlassBiome::paintCords (const BiomeFrame& f, const CordGeometry& geo, const CordFeedback& fb) const
{
    auto& g = f.g;
    // The explorer lives under every cable; the time is never part of the cable cache's key
    critter.paint (f, geo);
    segments = geo.routeSegmentCount();
    crossings = geo.crossingCount();
    rebuildMs = geo.lastRebuildMs();

    // A steady frame (meters repainting, nothing moved) replays the paths it built last time:
    // rebuilding and re-tessellating every cable layer is most of a dense patch's cost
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
    for (const auto& run : geo.runs())
    {
        sig.add (run.length); sig.add (run.a.x); sig.add (run.a.y); sig.add (run.b.x); sig.add (run.b.y);
        sig.add (static_cast<int> (run.crossings.size())); sig.add (static_cast<int> (run.occlusions.size()));
        for (const auto& o : run.occlusions) { sig.add (o.enter); sig.add (o.exit); }
        for (const auto& cr : run.crossings) { sig.add (cr.t); sig.add (cr.otherT); }  // the crossing cuts follow both cables
    }
    if (sig.h != opsSignature || ops.empty() != geo.runs().empty())
    {
        opsSignature = sig.h;
        ops.clear();
        clipGroups.clear();
        buildCordOps (f, geo, fb);
        ++cordBuilds;
    }
    g.setStrokeJoin (yup::StrokeJoin::Round);
    // A crossed cable's layers run inside its crossing masks; the clip changes only where the
    // group does (uncrossed cables and every marker run unclipped)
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
    g.setStrokeJoin (yup::StrokeJoin::Miter);
}

void GlassBiome::buildCordOps (const BiomeFrame& f, const CordGeometry& geo, const CordFeedback& fb) const
{
    const auto& runs = geo.runs();
    const auto& wires = geo.cords();
    const auto& c = f.colors;
    const float z = f.zoom, s = strokeScale (z);
    const float px = 1.0f / std::max (0.5f, f.displayScale);
    const bool hc = f.highContrast, patternMode = hc || f.nonColor;
    const int lod = lodOf (z);
    const bool dark = theme::mode() != theme::Mode::light;
    const float clearance = hc ? 1.5f : (lod == 0 ? 1.0f : 1.5f);
    const auto jacketColour = hc ? c.paper : yup::Color (dark ? look.jacketDark : look.jacketLight);
    const auto butt = yup::StrokeCap::Butt;

    const float k = 0.62f;
    const Widths widths { look.jacket, k * look.jacket, k * look.jacket, std::max (1.0f, k * look.jacket - 1.5f), k * look.jacket };
    pass.prepare (geo, fb, s, widths);
    const std::size_t n = pass.count;

    for (const auto i : pass.order)
    {
        const auto& run = runs[i];
        const auto& wire = wires[i];
        const auto* route = geo.route (static_cast<int> (i));
        const float L = run.length, len = L * z;
        if (route == nullptr || route->points.size() < 2 || L <= 0.0f || len < 0.5f)
            continue;
        const auto& rb = route->bounds;
        const float haloPx = look.halo * s;
        const yup::Rectangle<float> screenBounds (rb.x * z + f.offset.getX() - haloPx, rb.y * z + f.offset.getY() - haloPx,
                                                  rb.width * z + 2.0f * haloPx, rb.height * z + 2.0f * haloPx);
        if (! screenBounds.intersects (viewport))
            continue;

        const int ci = static_cast<int> (i);
        const bool selected = ci == fb.selected, traced = ci == fb.traced;
        const bool hovered = contains (fb.hoverCords, i), allowed = hovered && contains (fb.dropCords, i);
        const bool strong = selected || traced || hovered;
        const bool faded = wire.faded && ! traced && ! selected;
        const bool audio = wire.style == Style::audio;
        const float family = audio ? 1.0f : k;
        // Clamp to the port pitch where several share a crowded box
        const float pitch = std::min (pass.ends[i].pitchOut, pass.ends[i].pitchIn) * z;
        const float pitchCap = std::max (1.0f, pitch - px);
        const float jacketW = std::min (pitchCap, std::max (px, look.jacket * s * family)) + (pass.width[i] - cordWidth (wire.style, s, widths));
        const float coreW = std::min (jacketW, std::max (1.0f, look.core * s * family));
        const float accentW = std::max (px, look.accent * s * family);
        const auto base = wire.style == Style::mod ? c.mod : (audio ? c.audio : c.control);
        const auto colour = hovered ? (allowed ? c.selection : c.error)
                          : selected ? c.selection
                          : (faded ? c.faded : base);
        const auto ticks = ticksOf (len, z);

        // Cables of one socket flow into each other there instead of cutting each other off
        const auto merges = [&] (const CordGeometry::Crossing& cross)
        {
            const auto& over = wires[cross.other];
            const bool sameOut = over.from == wire.from && over.fromPort == wire.fromPort, sameIn = over.to == wire.to && over.toPort == wire.toPort;
            return (sameOut && cross.t * L < 28.0f) || (sameIn && (1.0f - cross.t) * L < 28.0f) || ((sameOut || sameIn) && cross.sinAngle < 0.35f);
        };

        // Under every cable painted above, the layers are clipped along that cable's painted
        // curve (a cut parallel to it); markers, ticks and details still keep clear of those
        // crossings (`exposed`), the layers follow the boxes only (`strokeExposed`). High
        // Contrast also hides everything under a box.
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
            addUpperCrossingCutout (f, geo, cross.other, cross.otherT, pass.env[cross.other], pass.env[i], clearance, cross.sinAngle, true, clip.cutouts);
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
        CordGeometry::visibleSegments (clip.strokeHidden, clip.strokeVisible);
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
        int cordGroup = -1;
        if (! clip.cutouts.empty())
        {
            auto& masks = clipGroups.emplace_back();
            buildCrossingMasks (crossingClipArea (f, geo, i), clip.cutouts, masks);
            cordGroup = static_cast<int> (clipGroups.size()) - 1;
        }
        emitGroup = cordGroup;

        vertexNormals (*route, normals);
        const Walk centre { *route, f, nullptr };

        float pattern[4];
        const int count = glassPattern (wire.style, s, patternMode, pattern);
        const auto buildExposed = [&] (yup::Path& p, const Walk& w, bool dashed)
        {
            for (const auto v : strokeExposed)
                if ((v.exit - v.enter) * len >= 0.5f)
                    w.run (p, v.enter * L, v.exit * L, dashed ? pattern : nullptr, dashed ? count : 0);
        };
        yup::Path solid, dashed;
        buildExposed (solid, centre, false);
        if (count > 0)
            buildExposed (dashed, centre, true);
        const auto& line = count > 0 ? dashed : solid;
        const auto same = [] (const yup::Path& p) { return yup::Path (p); };  // shares the built path

        // 0. A lifted cable: a strong casing in its feedback colour (opaque in High Contrast)
        if (strong && ! solid.isEmpty())
        {
            auto p0 = same (solid);
            emit (p0, hc ? c.paper : c.paper.withAlpha (0.9f), jacketW + 4.0f, butt);
            auto p1 = same (solid);
            emit (p1, colour, jacketW + 2.0f, butt);
        }

        // 1. Halo (normal and close-up, never Visuals, High Contrast or a faded cable)
        if (lod >= 1 && ! hc && ! f.visuals && ! faded && ! solid.isEmpty())
        {
            // Two layers, so the light falls off instead of ending at an edge
            const float glow = std::max (jacketW, haloPx * family);
            auto outer = same (solid);
            emit (outer, colour.withAlpha (0.45f * look.haloAlpha), glow + 0.4f * haloPx * family, yup::StrokeCap::Round);
            auto inner = same (solid);
            emit (inner, colour.withAlpha (look.haloAlpha), 0.5f * (glow + jacketW), yup::StrokeCap::Round);
        }

        // 2. Jacket (High Contrast: a paper casing, so crossings stay apart)
        if (! line.isEmpty())
        {
            auto p = same (line);
            emit (p, faded ? jacketColour.withAlpha (0.5f) : jacketColour, hc ? coreW + 2.0f : jacketW, butt);
        }

        // 3. Core (doubled: two rails)
        if (wire.style == Style::doubled)
        {
            const float rail = std::min (1.5f * s, 0.5f * jacketW - 0.5f * px);
            offsets.resize (normals.size());
            yup::Path rails;
            for (const float sign : { 1.0f, -1.0f })
            {
                for (std::size_t v = 0; v < normals.size(); ++v)
                    offsets[v] = normals[v] * (sign * rail);
                buildExposed (rails, Walk { *route, f, &offsets }, false);
            }
            emit (rails, colour, std::max (1.0f, 0.38f * coreW), butt);
        }
        else if (count == 0 && ! hc && look.taper > 0.0f)
        {
            // Full at the outlet, fine at the inlet: the way the signal runs
            yup::Path body;
            const float taper = look.taper * std::clamp ((L - 40.0f) / 120.0f, 0.0f, 1.0f);
            for (const auto v : strokeExposed)
                if ((v.exit - v.enter) * len >= 0.5f)
                    centre.ribbon (body, v.enter * L, v.exit * L, [&] (float d)
                    {
                        const float t = d / L;
                        return 0.5f * std::min (jacketW, coreW * (1.0f + taper * (1.0f - 2.0f * t * t * (3.0f - 2.0f * t))));
                    });
            emit (body, colour, 0.0f, butt, true);
        }
        else if (! line.isEmpty())
        {
            auto p = same (line);
            emit (p, colour, hc ? (audio ? std::max (2.5f, coreW) : std::max (1.25f, coreW)) : coreW, butt);
        }

        // 4. Accent: Black Tide's pearl filament and Jellybean's highlight lean toward the light;
        //    Ion Kiln's paired rails sit either side of the bore (never at overview, in High
        //    Contrast, or on a faded, dashed or doubled cable)
        if (lod >= 1 && ! hc && ! faded && count == 0 && wire.style != Style::doubled)
        {
            offsets.resize (normals.size());
            yup::Path accent;
            const auto addAccent = [&] (float amount, bool towardLight)
            {
                for (std::size_t v = 0; v < normals.size(); ++v)
                {
                    const float lean = towardLight ? (normals[v].getX() * lightX + normals[v].getY() * lightY) : 1.0f;
                    offsets[v] = normals[v] * (amount * lean);
                }
                buildExposed (accent, Walk { *route, f, &offsets }, false);
            };
            if (look.mode == CurveRouter::Mode::pipe)
            {
                const float rail = std::min (1.5f * s * family, 0.5f * coreW);
                addAccent (rail, false);
                addAccent (-rail, false);
            }
            else if (look.mode == CurveRouter::Mode::rope)
                addAccent (std::min (0.5f * (coreW - accentW), 1.2f * s * family), true);
            else
                addAccent (std::min (0.6f * s * family, 0.5f * (coreW * (1.0f - look.taper) - accentW)), true);
            const auto accentColour = mix (colour, yup::Color (0xffffffffu), dark ? 0.72f : 0.85f);
            emit (accent, accentColour.withAlpha (look.mode == CurveRouter::Mode::pipe ? 0.7f : 0.85f), accentW, butt);
        }

        // 5. Under the glass: a dim continuation (no aura, feedback or ticks) in phase with the
        //    outlet; Black Tide's filament steps 1 u in x, as refracted,
        //    Ion Kiln keeps one off-axis amber rail
        if (! strokeCovered.empty())
        {
            yup::Path under;
            for (const auto v : strokeCovered)
                if ((v.exit - v.enter) * len >= 0.5f)
                    centre.run (under, v.enter * L, v.exit * L, count > 0 ? pattern : nullptr, count);
            emit (under, colour.withAlpha (look.underAlpha * (faded ? 0.6f : 1.0f)), std::max (1.0f, coreW * look.underWidth), butt);
            if (lod >= 1 && ! faded && look.mode != CurveRouter::Mode::rope)
            {
                yup::Path shift;
                const bool tide = look.mode == CurveRouter::Mode::liquidGlass;
                for (const auto v : strokeCovered)
                {
                    const float d0 = v.enter * L, d1 = v.exit * L;
                    if ((d1 - d0) * z < 2.0f)
                        continue;
                    offsets.resize (normals.size());
                    for (std::size_t vv = 0; vv < normals.size(); ++vv)
                        offsets[vv] = tide ? Pt (1.0f * z, 0.0f) : normals[vv] * (1.0f * z);
                    Walk { *route, f, &offsets }.span (shift, d0, d1);
                }
                emit (shift, tide ? mix (colour, yup::Color (0xffffffffu), 0.7f).withAlpha (0.55f) : c.mod.withAlpha (0.7f),
                      std::max (px, (tide ? look.accent : 0.7f) * s * family), butt);
            }
        }

        // Black Tide: two gossamer strands drift around a long free cable and join it at both ends
        if (lod >= 1 && ! hc && ! faded && ! f.visuals && audio && count == 0 && look.mode == CurveRouter::Mode::liquidGlass && L > 90.0f)
        {
            yup::Path strands;
            offsets.resize (normals.size());
            leans.resize (normals.size());
            const float reach = std::min (6.5f, 0.045f * L);
            for (const float side : { 1.0f, -1.0f })
            {
                const float wave = 6.2831853f / (side > 0.0f ? 132.0f : 171.0f);
                for (std::size_t v = 0; v < normals.size(); ++v)
                {
                    const float d = route->points[v].distance, free = std::sin (3.1415927f * d / L);
                    const float swing = std::sin (wave * d + side), env = side * reach * free * free;
                    const float off = env * (0.55f + 0.45f * swing);
                    const float slope = side * reach * 2.0f * free * std::cos (3.1415927f * d / L) * (3.1415927f / L) * (0.55f + 0.45f * swing)
                                      + env * 0.45f * wave * std::cos (wave * d + side);
                    offsets[v] = normals[v] * (off * z);
                    const Pt along (normals[v].getY(), -normals[v].getX());
                    const auto lean = along + normals[v] * slope;
                    leans[v] = lean / std::hypot (lean.getX(), lean.getY());
                }
                buildExposed (strands, Walk { *route, f, &offsets, &leans }, false);
            }
            emit (strands, colour.withAlpha (dark ? 0.42f : 0.5f), std::max (px, 0.55f * s), butt);
        }

        // 6. One crossing highlight on the upper cable, where it is exposed and clear of ports,
        //    ticks and occlusions
        if (lod >= 1 && ! hc && ! faded && ! f.visuals)
        {
            yup::Path glints;
            for (const auto& cross : run.crossings)
            {
                if (cross.other >= n || pass.rank (geo, cross.other) > pass.rank (geo, i) || merges (cross))
                    continue;
                const float half = 0.5f * look.glintLength * z;
                if (! inside (exposed, cross.t - half / len) || ! inside (exposed, cross.t + half / len) || ! clearOfTicks (geo, ci, cross.t, z, half))
                    continue;
                offsets.resize (normals.size());
                const float lift = look.mode == CurveRouter::Mode::rope ? std::min (0.3f * coreW, 1.0f * s) : 0.0f;
                for (std::size_t v = 0; v < normals.size(); ++v)
                    offsets[v] = normals[v] * (lift * (normals[v].getX() * lightX + normals[v].getY() * lightY));
                Walk { *route, f, &offsets }.span (glints, cross.t * L - half / z, cross.t * L + half / z);
            }
            emit (glints, yup::Color (0xffffffffu).withAlpha (dark ? 0.5f : 0.45f),
                  std::max (1.0f, (look.mode == CurveRouter::Mode::pipe ? 0.6f : 0.45f) * coreW),
                  look.mode == CurveRouter::Mode::pipe ? butt : yup::StrokeCap::Round);
        }

        // Ticks, markers and details are never clipped (they keep clear of crossings instead)
        emitGroup = -1;

        // 7. Latency compensation off: two ticks before the inlet, square to the painted curve;
        //    a hidden pair slides together to the nearest exposed stretch that fits
        if (wire.uncompensated)
        {
            float d1 = L - (ticks.back + ticks.gap) / z, d2 = L - (ticks.back - ticks.gap) / z;
            const float margin = (ticks.half * 0.5f + 1.0f) / z;
            const auto fits = [&] (float lo, float hi)
            {
                for (const auto v : exposed)
                    if (lo - margin >= v.enter * L && hi + margin <= v.exit * L)
                        return true;
                return false;
            };
            if (! fits (d1, d2))
            {
                float best = -1.0f, bestShift = 1.0e30f;
                const float pairLen = d2 - d1;
                for (const auto v : exposed)
                {
                    const float lo = v.enter * L + margin, hi = v.exit * L - margin - pairLen;
                    if (hi < lo)
                        continue;
                    const float at = std::clamp (d1, lo, hi);
                    if (std::abs (at - d1) < bestShift)
                    {
                        bestShift = std::abs (at - d1);
                        best = at;
                    }
                }
                if (best >= 0.0f)
                {
                    d2 = best + (d2 - d1);
                    d1 = best;
                }
            }
            yup::Path marks;
            for (const float d : { d1, d2 })
            {
                const auto sample = CurveRouter::tickSample (geo, ci, d);
                const Pt at = f.project (sample.position), normal (-sample.tangent.y, sample.tangent.x);
                marks.moveTo (at + normal * ticks.half);
                marks.lineTo (at - normal * ticks.half);
            }
            emit (marks, hc ? c.ink : colour, std::max (hc ? 1.5f : 1.0f, s), butt);
        }

        // 8. Markers: a thin control cable's hollow midpoint square and a faded slash (without
        //    colour), and the drop check or cross beside the visible point nearest the dragged box
        if (patternMode && len > 120.0f)
        {
            const float r = 2.5f * s;
            const bool square = wire.style == Style::control;
            if (square || (wire.faded && ! strong))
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
                        emit (edge, colour, hc ? 1.25f : 1.0f, butt);
                    }
                    if (wire.faded && ! strong)
                    {
                        const auto off = square ? t * (2.5f * r) : Pt {};
                        yup::Path slash;
                        slash.moveTo (m + off + nrm * (1.6f * r) - t * r);
                        slash.lineTo (m + off - nrm * (1.6f * r) + t * r);
                        emit (slash, colour, hc ? 1.5f : 1.25f, butt);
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
                for (std::size_t kk = 0; kk + 1 < route->points.size(); ++kk)
                {
                    const auto a = route->points[kk].position, b = route->points[kk + 1].position;
                    const float ax = b.x - a.x, ay = b.y - a.y, l2 = ax * ax + ay * ay;
                    const float t = l2 > 0.0f ? std::clamp (((p.getX() - a.x) * ax + (p.getY() - a.y) * ay) / l2, 0.0f, 1.0f) : 0.0f;
                    const float qx = a.x + ax * t - p.getX(), qy = a.y + ay * t - p.getY();
                    if (const float d2 = qx * qx + qy * qy; d2 < best)
                    {
                        best = d2;
                        target = std::lerp (route->points[kk].distance, route->points[kk + 1].distance, t) * z;
                    }
                }
            }
            if (const auto at = nearestVisible (exposed, len, target, 4.0f, 5.0f * s))
            {
                const auto sample = routeSample (*route, *at / z);
                const Pt normal (-sample.tangent.y, sample.tangent.x);
                yup::Path check;
                addCheck (check, f.project (sample.position) + normal * (7.0f * s + 0.5f * jacketW), 3.5f * s, allowed);
                emit (check, colour, 1.5f, butt);
            }
        }

        // 9. Detail on exposed solid audio
        if (lod >= look.detailLod && ! hc && ! f.visuals && ! faded && audio && count == 0)
            paintCableDetail (f, geo, ci, exposed, jacketW, coreW, s, colour);
    }
}

//==============================================================================
bool GlassBiome::stampBody (const BiomeFrame& f, const BoxPaintState& st, int lod) const
{
    auto& g = f.g;
    const auto r = st.bounds;
    const float z = f.zoom;
    const int kb = partBucket (z);
    const float zb = std::exp2 (static_cast<float> (kb) * 0.25f);
    const float scale = YuiStampCache::scaleOf (g);
    if (scale <= 0.0f)
        return false;
    const float H = look.metrics.height;
    const float m = 2.0f * zb + 1.0f / scale;  // 2 u body margin and one device pixel
    const auto snap = [scale] (float v) { return std::round (v * scale) / scale; };
    const auto snapUp = [scale] (float v) { return std::ceil (v * scale - 1.0e-3f) / scale; };
    const float s1 = snap (r.getX() + 18.0f * z);
    const float s2 = std::max (s1, snap (r.getRight() - 18.0f * z));
    const float compH = snapUp (H * zb + 2.0f * m);
    const float ky = z / zb;
    const int vlod = f.visuals ? std::min (lod, 1) : lod;
    const double pxProp = static_cast<double> (1.0f / std::max (0.5f, scale));

    for (int part = 1; part <= 3; ++part)
    {
        const bool end = part != 2;
        const float partW = end ? 18.0f : 8.0f;
        const float compW = snapUp (partW * zb + (end ? m : 0.0f));
        yup::Rectangle<float> dest;
        if (part == 1)
        {
            const float kx = (s1 - r.getX()) / (compW - m);
            dest = { r.getX() - m * kx, r.getY() - m * ky, compW * kx, compH * ky };
        }
        else if (part == 2)
        {
            if (s2 - s1 < 0.5f / scale)
                continue;
            dest = { s1, r.getY() - m * ky, s2 - s1, compH * ky };
        }
        else
        {
            const float kx = (r.getRight() - s2) / (compW - m);
            dest = { s2, r.getY() - m * ky, compW * kx, compH * ky };
        }
        const auto key = YuiStampCache::faceKey (partW, H, 0, 0, 0, 0, 0, 0, YuiStampCache::faceFlags (false, false, part, vlod, f.visuals), kb, scale);
        const bool ok = faces->stamp (g, key, { compW, compH }, 0.0f, dest, [&] (yup::Component& comp)
        {
            comp.setProperty ("z", static_cast<double> (zb));
            comp.setProperty ("px", pxProp);
            comp.setProperty ("part", part);
            comp.setProperty ("mx", static_cast<double> (end ? m : 0.0f));
            comp.setProperty ("my", static_cast<double> (m));
            comp.setProperty ("lod", vlod);
            comp.setProperty ("visuals", f.visuals);
            comp.setProperty ("highContrast", false);
            comp.setProperty ("nonColor", f.nonColor);
            comp.setProperty ("selected", false);
            comp.setProperty ("error", false);
            comp.setProperty ("marked", false);
            comp.setProperty ("awaitingKey", false);
            comp.setProperty ("numInputs", 0);
            comp.setProperty ("numOutputs", 0);
            comp.setProperty ("modInMask", 0);
            comp.setProperty ("modOutMask", 0);
            comp.setProperty ("connInMask", 0);
            comp.setProperty ("connOutMask", 0);
            comp.setProperty ("showLabel", false);
            comp.setProperty ("sheet", false);
        });
        if (! ok)
            return false;
        ++stampedParts;
    }
    return true;
}

void GlassBiome::paintBodyNative (const BiomeFrame& f, yup::Rectangle<float> r, const yup::Path& shape, int lod) const
{
    auto& g = f.g;
    const bool dark = theme::mode() != theme::Mode::light;
    const float skirt = skirtAlpha (dark), coat = coatAlpha (dark);
    // Thin transparent skirts, then the protected coat over the whole text band: together exactly
    // `coat` there (skirt + (1 - skirt) * a)
    g.setFillColor (f.colors.face.withAlpha (skirt));
    g.fillPath (shape);
    {
        const auto saved = g.saveState();
        g.setClipPath (shape);
        g.setFillColor (f.colors.face.withAlpha ((coat - skirt) / (1.0f - skirt)));
        g.fillRect (textBand (r, f.zoom));
    }
    paintOpticsNative (f, r, f.visuals ? std::min (lod, 1) : lod);
}

void GlassBiome::paintBox (const BiomeFrame& f, const BoxPaintState& st) const
{
    auto& g = f.g;
    const auto& c = f.colors;
    const auto r = st.bounds;
    const float z = f.zoom;
    const int lod = lodOf (z);
    const auto shape = silhouette (r, z, 0.0f);
    const float border = look.metrics.border;

    if (f.highContrast)
    {
        // Opaque, flat and geometric: no gradient, translucency, feather or shine
        ++nativeFaces;
        g.setFillColor (c.face);
        g.fillPath (shape);
        g.setStrokeColor (c.ink);
        g.setStrokeWidth (std::max (1.25f, std::min (border * z, 2.0f)));
        g.setStrokePosition (yup::StrokePosition::Inside);
        g.strokePath (shape);
        g.setStrokePosition (yup::StrokePosition::Center);
        if (lod >= 1 && ! f.visuals)
        {
            // A detail contour inside the rim
            g.setStrokeColor (c.detail);
            g.setStrokeWidth (1.25f);
            g.strokePath (silhouette (r, z, -2.5f * std::max (1.0f, z)));
        }
    }
    else
    {
        if (! (faces->isReady() && stampBody (f, st, lod)))
        {
            ++nativeFaces;
            paintBodyNative (f, r, shape, lod);
        }
        paintLiveOptics (f, r, f.visuals ? std::min (lod, 1) : lod);
        g.setStrokeColor (c.outline);
        g.setStrokeWidth (std::max (1.0f / std::max (0.5f, f.displayScale), std::min (border * z, border * 1.6f)));
        g.setStrokePosition (yup::StrokePosition::Inside);
        g.strokePath (shape);
        g.setStrokePosition (yup::StrokePosition::Center);
    }
    paintStates (f, st);
}

void GlassBiome::paintStates (const BiomeFrame& f, const BoxPaintState& st) const
{
    auto& g = f.g;
    const auto& c = f.colors;
    const auto r = st.bounds;
    const float z = f.zoom, u = std::max (1.0f, z);
    const bool hc = f.highContrast;
    const auto accent = hc ? c.ink : c.selection;

    // Selected: a second 1.5 u contour 1 u outside the rim, and two 4 u tabs at opposite corners
    if (st.selected)
    {
        const float w = 1.5f * u;
        g.setStrokeColor (accent);
        g.setStrokeWidth (w);
        g.strokePath (silhouette (r, z, 1.0f * u + 0.5f * w));
        const float o = 1.0f * u + w, tab = 4.0f * u;
        g.setFillColor (accent);
        g.fillRect (r.getX() - o - w * 0.5f, r.getY() - o - w * 1.5f, tab, w);
        g.fillRect (r.getRight() + o + w * 0.5f - tab, r.getBottom() + o + w * 0.5f, tab, w);
    }

    // Marked: twin 2 u index strokes inside the left pad
    if (st.marked)
    {
        const float h = r.getHeight();
        g.setFillColor (accent);
        for (const float x : { 5.0f, 8.0f })
            g.fillRect (r.getX() + x * z, r.getY() + 0.34f * h, std::max (1.0f, 1.0f * z), 0.32f * h);
    }

    // Error: a solid warning triangle with a cut-out exclamation, centred on the right edge pad
    if (st.box.error)
    {
        const float sz = 8.0f * z, cx = r.getRight() - 5.0f * z, cy = r.getCenterY();
        yup::Path tri;
        tri.moveTo (cx, cy - 0.5f * sz);
        tri.lineTo (cx + 0.55f * sz, cy + 0.45f * sz);
        tri.lineTo (cx - 0.55f * sz, cy + 0.45f * sz);
        tri.closeSubPath();
        g.setFillColor (hc ? c.ink : c.error);
        g.fillPath (tri);
        g.setFillColor (hc ? c.face : c.paper);
        const float bw = std::max (1.0f, 0.14f * sz);
        g.fillRect (cx - 0.5f * bw, cy - 0.22f * sz, bw, 0.36f * sz);
        g.fillRect (cx - 0.5f * bw, cy + 0.22f * sz, bw, bw);
    }
}

void GlassBiome::paintPorts (const BiomeFrame& f, const BoxPaintState& st, const BoxPorts& ports) const
{
    const float z = f.zoom, px = 1.0f / std::max (0.5f, f.displayScale);
    const float span = st.bounds.getWidth() - 2.0f * look.metrics.portInset * z;
    paintSocketBonds (f, st, ports);
    for (const bool input : { true, false })
    {
        const auto list = input ? ports.inputs : ports.outputs;
        const float pitch = list.size() <= 1 ? 1.0e6f : span / static_cast<float> (list.size() - 1);
        const float limit = std::max (px, 0.5f * (pitch - px));
        for (const auto& p : list)
            addSocket (f, p, input, limit, socketPaths);
    }
    auto& g = f.g;
    const auto& c = f.colors;
    const bool hc = f.highContrast;
    const float line = hc ? 1.25f : std::max (px, std::min (1.0f, 0.6f * z));
    const auto fill = [&] (yup::Path& p, yup::Color colour)
    {
        if (! p.isEmpty())
        {
            g.setFillColor (colour);
            g.fillPath (p);
            p = yup::Path();
        }
    };
    const auto stroke = [&] (yup::Path& p, yup::Color colour)
    {
        if (! p.isEmpty())
        {
            g.setStrokeColor (colour);
            g.setStrokeWidth (line);
            g.strokePath (p);
            p = yup::Path();
        }
    };
    auto& sp = socketPaths;
    fill (sp.base, hc ? c.face : c.recess);
    stroke (sp.rim, hc ? c.ink : c.outline);
    fill (sp.socketFill, hc ? c.ink : c.socket);
    stroke (sp.socketLine, hc ? c.ink : c.socket);
    fill (sp.modFill, hc ? c.ink : c.mod);
    stroke (sp.modLine, hc ? c.ink : c.mod);
    fill (sp.glint, yup::Color (0xffffffffu).withAlpha (0.8f));
}

void GlassBiome::paintKeyCap (const BiomeFrame& f, const KeyCapState& k) const
{
    auto& g = f.g;
    const auto& c = f.colors;
    const auto r = k.bounds;
    const auto shape = keyCapShape (r);
    const auto letter = yup::String (std::string (1, k.key));
    if (k.key == '?')
    {
        // Choosing a key: an outlined cap with "?" and a short double underline
        g.setFillColor (c.paper);
        g.fillPath (shape);
        g.setStrokeColor (f.highContrast ? c.ink : c.selection);
        g.setStrokeWidth (1.5f);
        g.strokePath (shape);
        g.setFillColor (c.ink);
        g.fillFittedText (letter, font.withHeight (10.0f * f.zoom), r.withTrimmedBottom (0.2f * r.getHeight()), yup::Justification::center);
        const float x0 = r.getCenterX() - 0.2f * r.getWidth(), x1 = r.getCenterX() + 0.2f * r.getWidth();
        g.setStrokeColor (c.ink);
        g.setStrokeWidth (std::max (1.0f, 0.06f * r.getHeight()));
        for (const float y : { 0.76f, 0.86f })
            g.strokeLine (x0, r.getY() + y * r.getHeight(), x1, r.getY() + y * r.getHeight());
        return;
    }
    g.setFillColor (c.ink);
    g.fillPath (shape);
    g.setFillColor (c.paper);
    g.fillFittedText (letter, font.withHeight (11.0f * f.zoom), r, yup::Justification::center);
}

void GlassBiome::paintOverlayFeedback (const BiomeFrame& f, const OverlayState& o) const
{
    // The traced cable's ends: a selection ring over a paper halo (opaque in High Contrast)
    const float s = strokeScale (f.zoom);
    paintOverlay (f, o, font, look.typography.height, look.keyRadius, [&] (Pt p)
    {
        auto& g = f.g;
        const float r = 4.5f * s;
        g.setStrokeColor (f.colors.paper);
        g.setStrokeWidth (3.5f);
        g.strokeEllipse (p.getX() - r, p.getY() - r, 2.0f * r, 2.0f * r);
        g.setStrokeColor (f.highContrast ? f.colors.ink : f.colors.selection);
        g.setStrokeWidth (1.75f);
        g.strokeEllipse (p.getX() - r, p.getY() - r, 2.0f * r, 2.0f * r);
    });
}

yup::String GlassBiome::describe() const
{
    const auto& st = faces->getStats();
    yup::String line;
    line << "yui=" << (faces->isReady() ? "ok" : "fallback") << " load=" << yup::String (faces->getLoadMs(), 1) << "ms"
         << " stamps: hits=" << yup::String (static_cast<yup::int64> (st.hits)) << " misses=" << yup::String (static_cast<yup::int64> (st.misses))
         << " entries=" << yup::String (static_cast<int> (st.entries)) << " mb=" << yup::String (static_cast<double> (st.bytes) / (1024.0 * 1024.0), 2)
         << " evicted=" << yup::String (static_cast<yup::int64> (st.evictions)) << " render=" << yup::String (st.renderMs, 1) << "ms"
         << " parts=" << yup::String (static_cast<yup::int64> (stampedParts))
         << " native-faces=" << yup::String (static_cast<yup::int64> (nativeFaces))
         << " shadows=" << yup::String (static_cast<yup::int64> (shadowShapes))
         << " cord-builds=" << yup::String (static_cast<yup::int64> (cordBuilds))
         << " routes: segments=" << yup::String (static_cast<yup::int64> (segments))
         << " crossings=" << yup::String (static_cast<yup::int64> (crossings)) << " rebuild=" << yup::String (rebuildMs, 2) << "ms";
    if (! faces->isReady())
        line << " (" << faces->getError() << ")";
    return line;
}

void GlassBiome::resetStats()
{
    faces->resetStats();
    nativeFaces = 0;
    stampedParts = 0;
    shadowShapes = 0;
    cordBuilds = 0;
}

} // namespace tubarig
