// SPDX-License-Identifier: GPL-2.0-or-later
#include "MechaHudBiome.h"
#include "Canvas.h"
#include "DraftingBiome.h"
#include "app/ui/Theme.h"

#include <algorithm>
#include <cmath>

namespace tubarig
{

using namespace biomepaint;

namespace
{
using Pt = yup::Point<float>;

Pt toPt (CordPoint p) noexcept { return { p.x, p.y }; }

/** Mitred unit normals (canvas units) at each vertex of a route, so a rail offset along them
    stays parallel through the bends. The mitre is limited to 2x. */
void vertexNormals (const CordRoute& r, std::vector<Pt>& out)
{
    const auto n = r.points.size();
    out.assign (n, Pt {});
    const auto segNormal = [&] (std::size_t k)
    {
        const auto a = r.points[k].position, b = r.points[k + 1].position;
        const float dx = b.x - a.x, dy = b.y - a.y, len = std::hypot (dx, dy);
        return len > 0.0f ? Pt (-dy / len, dx / len) : Pt {};
    };
    for (std::size_t j = 0; j < n; ++j)
    {
        const Pt before = j > 0 ? segNormal (j - 1) : Pt {}, after = j + 1 < n ? segNormal (j) : Pt {};
        Pt sum = before + after;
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
    const std::vector<Pt>& normals;
    float rail;
    const BiomeFrame& f;

    std::size_t segmentAt (float d) const
    {
        const auto& pts = r.points;
        const auto it = std::upper_bound (pts.begin(), pts.end(), d, [] (float v, const RoutePoint& p) { return v < p.distance; });
        const auto k = static_cast<std::size_t> (std::max<std::ptrdiff_t> (0, (it - pts.begin()) - 1));
        return std::min (k, pts.size() - 2);
    }
    Pt vertex (std::size_t k) const { return f.project (r.points[k].position) + normals[k] * (rail * f.zoom); }
    Pt at (std::size_t k, float d) const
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
float nearestDistance (const CordRoute& r, Pt p)
{
    float best = 0.0f, bestD2 = 1.0e30f;
    for (std::size_t k = 0; k + 1 < r.points.size(); ++k)
    {
        const auto a = toPt (r.points[k].position), b = toPt (r.points[k + 1].position);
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
bool crossesTicksRouted (const CordGeometry& geo, std::size_t upper, const CordGeometry::Crossing& cross, float z)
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
} // namespace

MechaHudBiome::MechaHudBiome()
    : faces (YuiStampCache::shared ("mecha_hud.yui", "MechaHudFace"))
    , font (yup::ApplicationTheme::getGlobalTheme()->getDefaultFont())
{
}

yup::ThemePalette MechaHudBiome::paletteFor (const biome::BiomeColors& c, bool dark)
{
    return DraftingBiome::paletteFor (c, dark);
}

void MechaHudBiome::syncAppearance (const BiomeFrame& f) const
{
    if (faces->getRevision() != biome::appearanceRevision())
        faces->setAppearance (biome::appearanceRevision(), paletteFor (f.colors, theme::mode() != theme::Mode::light));
}

//==============================================================================
void MechaHudBiome::paintSurface (const BiomeFrame& f, const CanvasViewport& view) const
{
    critter.viewport = view.bounds;  // before any early return
    syncAppearance (f);
    auto& g = f.g;
    g.setFillColor (f.colors.paper);
    g.fillAll();

    // Crisp instrument enamel / oxidized steel calibration field: sparse reticle ticks in the
    // background, collapsed completely into paper in High Contrast, overview, or Visuals.
    const float z = f.zoom;
    if (f.highContrast || f.visuals || z < 0.75f)
        return;

    constexpr float period = 160.0f, step = 40.0f, inset = 20.0f;
    const float zb = YuiStampCache::bucketFor (z);
    const int kb = YuiStampCache::bucketIndex (z);
    const float scale = YuiStampCache::scaleOf (g);
    const auto gridCol = mix (f.colors.paper, f.colors.grid, 0.85f);
    const auto tickCol = mix (f.colors.grid, f.colors.detail, 0.25f);
    const YuiStampCache::Key key { { YuiStampCache::tileKind, kb, 1, std::lround (scale * 4.0f), static_cast<std::int64_t> (gridCol.getARGB()) } };

    const auto toCanvas = [&] (float sx, float sy) { return Pt ((sx - f.offset.getX()) / z, (sy - f.offset.getY()) / z); };
    const auto lo = toCanvas (view.bounds.getX(), view.bounds.getY());
    const auto hi = toCanvas (view.bounds.getRight(), view.bounds.getBottom());
    const int x0 = static_cast<int> (std::floor ((lo.getX() + inset) / period));
    const int x1 = static_cast<int> (std::floor ((hi.getX() + inset) / period));
    const int y0 = static_cast<int> (std::floor ((lo.getY() + inset) / period));
    const int y1 = static_cast<int> (std::floor ((hi.getY() + inset) / period));
    const auto paintTile = [zb, gridCol, tickCol] (yup::Graphics& tg)
    {
        // Fine hairline grid every 160 u
        tg.setStrokeColor (gridCol);
        tg.setStrokeWidth (0.75f);
        yup::Path gp;
        const float p = period * zb, in = inset * zb;
        gp.moveTo (in, 0.0f);
        gp.lineTo (in, p);
        gp.moveTo (0.0f, in);
        gp.lineTo (p, in);
        tg.strokePath (gp);

        // Sparse calibration ticks at 40 u intervals
        tg.setStrokeColor (tickCol);
        tg.setStrokeWidth (0.75f);
        yup::Path tp;
        for (int i = 0; i < 4; ++i)
            for (int j = 0; j < 4; ++j)
            {
                const bool major = (i == 0 && j == 0);
                const float cx = (inset + step * static_cast<float> (i)) * zb;
                const float cy = (inset + step * static_cast<float> (j)) * zb;
                const float arm = major ? 3.5f : 1.25f;
                tp.moveTo (cx - arm, cy);
                tp.lineTo (cx + arm, cy);
                tp.moveTo (cx, cy - arm);
                tp.lineTo (cx, cy + arm);
            }
        tg.strokePath (tp);
    };
    for (int ty = y0; ty <= y1; ++ty)
        for (int tx = x0; tx <= x1; ++tx)
        {
            const float cx = static_cast<float> (tx) * period - inset;
            const float cy = static_cast<float> (ty) * period - inset;
            const yup::Rectangle<float> dest (cx * z + f.offset.getX(), cy * z + f.offset.getY(), period * z, period * z);
            faces->stampNative (g, key, { period * zb, period * zb }, 0.0f, dest, paintTile);
        }
}

//==============================================================================
void MechaHudBiome::paintCords (const BiomeFrame& f, const CordGeometry& geo, const CordFeedback& fb) const
{
    auto& g = f.g;
    critter.paint (f, geo);  // under every cable, even with none
    const auto& runs = geo.runs();
    const auto& wires = geo.cords();
    const float z = f.zoom, s = strokeScale (z);
    const float px = 1.0f / std::max (0.5f, f.displayScale);
    const float clearance = crossingClearance (z, f.highContrast);
    const float cap = laneCap (z, px);
    const auto& c = f.colors;

    segments = geo.routeSegmentCount();
    crossings = geo.crossingCount();
    rebuildMs = geo.lastRebuildMs();
    routes = 0;

    pass.prepare (geo, fb, s, widths);
    const std::size_t n = pass.count;

    g.setStrokeCap (yup::StrokeCap::Butt);
    g.setStrokeJoin (yup::StrokeJoin::Round);
    for (const auto i : pass.order)
    {
        const auto& run = runs[i];
        const auto& wire = wires[i];
        const auto* route = geo.route (static_cast<int> (i));
        const float L = run.length, len = L * z;
        if (route == nullptr || route->points.size() < 2 || L <= 0.0f || len < 0.5f)
            continue;
        routes += route->bundle >= 0 ? 1u : 0u;

        const bool selected = static_cast<int> (i) == fb.selected;
        const bool traced = static_cast<int> (i) == fb.traced;
        const bool hovered = contains (fb.hoverCords, i);
        const bool allowed = hovered && contains (fb.dropCords, i);
        const bool strong = selected || traced || hovered;
        const float width = std::min (pass.width[i], cap);
        const float env = pass.env[i];
        const auto base = wire.style == Style::mod ? c.mod : (wire.style == Style::audio ? c.audio : c.control);
        const auto colour = hovered ? (allowed ? c.selection : c.error)
                          : selected ? c.selection
                          : (wire.faded && ! traced ? c.faded : base);
        const auto ticks = ticksOf (len, z);

        // Gaps behind unrelated boxes; under every strand painted above, a local cut clipped along
        // that strand (parallel to it); markers keep clear of those crossings (`visible`)
        hidden.clear();
        casings.clear();
        clip.clear();
        const float pad = 1.5f / len;
        for (const auto& o : run.occlusions)
        {
            hidden.push_back ({ o.enter - pad, o.exit + pad });
            clip.strokeHidden.push_back ({ o.enter - pad, o.exit + pad });
        }
        for (const auto& cross : run.crossings)
        {
            if (cross.other >= n || runs[cross.other].length <= 0.0f)
                continue;
            if (pass.rank (geo, cross.other) < pass.rank (geo, i))
            {
                if (! strong && crossesTicksRouted (geo, i, cross, z))
                {
                    const float half = std::min ((0.5f * pass.env[cross.other] + clearance) / std::max (std::abs (cross.sinAngle), 0.25f), 10.0f) / len;
                    casings.push_back ({ cross.t - half, cross.t + half });
                }
                continue;
            }
            if (wire.uncompensated && cross.t >= ticks.lo && cross.t <= ticks.hi)
                continue;
            const float half = CordGeometry::halfGap (pass.env[cross.other], env, clearance, cross.sinAngle) / len;
            hidden.push_back ({ cross.t - half, cross.t + half });
            addUpperCrossingCutout (f, geo, cross.other, cross.otherT, pass.env[cross.other], env, clearance, cross.sinAngle, false, clip.cutouts);
        }
        CordGeometry::visibleSegments (hidden, visible);
        clip.finish (f, geo, i);
        const auto& drawn = clip.strokeVisible;
        if (drawn.empty())
            continue;

        vertexNormals (*route, normals);
        const RouteWalk centre { *route, normals, 0.0f, f };

        {
            const ScopedCrossingClip clipped (g, clip.masks);

            // Lifted strand: narrow paper casing (capped below lane pitch inside a harness);
            // otherwise local casings only over lower latency ticks.
            strokes.clear();
            float casingW = width + 2.0f * clearance;
            if (strong)
            {
                casingW = width + 2.0f * 1.75f;
                if (route->bundle >= 0)
                    casingW = std::min (casingW, std::max (width + px, LoomRouter::lanePitch * z));
                for (const auto v : drawn)
                    centre.run (strokes, v.enter * L, v.exit * L, nullptr, 0);
            }
            else
            {
                for (const auto k : casings)
                    for (const auto v : drawn)
                        centre.run (strokes, std::max (k.enter, v.enter) * L, std::min (k.exit, v.exit) * L, nullptr, 0);
            }
            if (! strokes.isEmpty())
            {
                g.setStrokeColor (c.paper);
                g.setStrokeWidth (casingW);
                g.strokePath (strokes);
            }

            // The harness strand itself, maintaining continuous arc-length dash phase across hidden runs
            float pattern[4];
            const int count = patternOf (wire.style, s, f.nonColor, pattern);
            strokes.clear();
            if (wire.style == Style::doubled)
            {
                const float rail = std::min (1.5f * s, std::max (0.5f * px, 0.5f * (cap - width))) / z;
                const RouteWalk plus { *route, normals, rail, f };
                const RouteWalk minus { *route, normals, -rail, f };
                for (const auto v : drawn)
                {
                    plus.run (strokes, v.enter * L, v.exit * L, nullptr, 0);
                    minus.run (strokes, v.enter * L, v.exit * L, nullptr, 0);
                }
            }
            else
            {
                for (const auto v : drawn)
                    centre.run (strokes, v.enter * L, v.exit * L, pattern, count);
            }
            g.setStrokeColor (colour);
            g.setStrokeWidth (width);
            g.strokePath (strokes);
        }

        // Latency compensation off: perpendicular ticks across the strand before its inlet
        if (wire.uncompensated)
        {
            g.setStrokeColor (colour);
            g.setStrokeWidth (std::max (1.0f, s));
            for (const float k : { -ticks.gap, ticks.gap })
            {
                const auto sample = geo.sampleAtDistance (static_cast<int> (i), L - (ticks.back + k) / z);
                const Pt at = f.project (sample.position), normal (-sample.tangent.y, sample.tangent.x);
                g.strokeLine (at + normal * ticks.half, at - normal * ticks.half);
            }
        }

        // Faded (nonColor): static hollow marker on the visible stretch nearest the middle
        const float r = 2.5f * s;
        if (wire.faded && ! strong && f.nonColor && len > 120.0f)
            if (const auto at = nearestVisible (visible, len, 0.5f * len, 2.0f * r + 4.0f, r + 2.0f))
            {
                const auto m = f.project (geo.sampleAtDistance (static_cast<int> (i), *at / z).position);
                g.setFillColor (c.paper);
                g.fillEllipse (m.getX() - r, m.getY() - r, 2.0f * r, 2.0f * r);
                g.setStrokeColor (colour);
                g.setStrokeWidth (1.0f);
                g.strokeEllipse (m.getX() - r, m.getY() - r, 2.0f * r, 2.0f * r);
            }

        // Box dragged over a strand: static check (allowed) or cross beside the nearest visible point
        if (hovered)
        {
            float target = 0.5f * len;
            if (fb.dropBox.has_value())
                target = nearestDistance (*route, (fb.dropBox->getCenter() - f.offset) / z) * z;
            if (const auto at = nearestVisible (visible, len, target, 4.0f, 5.0f * s))
            {
                const auto sample = geo.sampleAtDistance (static_cast<int> (i), *at / z);
                const Pt normal (-sample.tangent.y, sample.tangent.x);
                g.setStrokeColor (colour);
                g.setStrokeWidth (1.5f);
                paintCheck (g, f.project (sample.position) + normal * (7.0f * s), 3.5f * s, allowed);
            }
        }

        // Selected or traced in a harness: static departure chevron where it leaves the trunk
        if ((selected || traced) && route->bundle >= 0 && route->branchDistance > 0.0f && route->branchDistance < L)
        {
            const float ahead = std::min (6.0f, 0.5f * (L - route->branchDistance));
            const auto at = f.project (geo.sampleAtDistance (static_cast<int> (i), route->branchDistance).position);
            const auto dir = geo.sampleAtDistance (static_cast<int> (i), route->branchDistance + ahead).tangent;
            const Pt t (dir.x, dir.y), nrm (-dir.y, dir.x);
            const auto tip = at + t * (3.0f * s);
            yup::Path chevron;
            chevron.moveTo (tip - t * (3.5f * s) + nrm * (3.0f * s));
            chevron.lineTo (tip);
            chevron.lineTo (tip - t * (3.5f * s) - nrm * (3.0f * s));
            g.setStrokeColor (c.paper);
            g.setStrokeWidth (1.5f + 2.0f * px);
            g.strokePath (chevron);
            g.setStrokeColor (colour);
            g.setStrokeWidth (1.5f);
            g.strokePath (chevron);
        }
    }
    g.setStrokeJoin (yup::StrokeJoin::Miter);
}

//==============================================================================
void MechaHudBiome::paintBox (const BiomeFrame& f, const BoxPaintState& st) const
{
    lastStamped = false;
    if (st.ports != nullptr && masksFit (*st.ports) && faces->isReady())
    {
        const float z = f.zoom, zb = YuiStampCache::bucketFor (z);
        const int kb = YuiStampCache::bucketIndex (z), lod = lodOf (z);
        const float scale = YuiStampCache::scaleOf (f.g);
        const float canvasW = st.bounds.getWidth() / z, canvasH = st.bounds.getHeight() / z;
        const int connIn = maskOf (st.ports->inputs, true), connOut = maskOf (st.ports->outputs, true);
        const int modIn = maskOf (st.ports->inputs, false), modOut = maskOf (st.ports->outputs, false);
        const int stateBits = (st.marked ? 1 : 0) | (st.awaitingKey ? 2 : 0);
        const auto key = YuiStampCache::faceKey (canvasW, canvasH, st.box.numInputs, st.box.numOutputs, modIn, modOut, connIn, connOut,
                                                 YuiStampCache::faceFlags (st.selected, st.box.error, stateBits, lod, f.visuals), kb, scale);
        const float margin = std::ceil (10.0f * std::max (1.0f, zb) + 2.0f / std::max (0.5f, scale));
        lastStamped = faces->stamp (f.g, key, { canvasW * zb, canvasH * zb }, margin, st.bounds, [&] (yup::Component& comp)
        {
            comp.setProperty ("z", static_cast<double> (zb));
            comp.setProperty ("px", static_cast<double> (1.0f / std::max (0.5f, scale)));
            comp.setProperty ("selected", st.selected);
            comp.setProperty ("error", st.box.error);
            comp.setProperty ("marked", st.marked);
            comp.setProperty ("awaitingKey", st.awaitingKey);
            comp.setProperty ("highContrast", f.highContrast);
            comp.setProperty ("nonColor", f.nonColor);
            comp.setProperty ("visuals", f.visuals);
            comp.setProperty ("lod", lod);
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

void MechaHudBiome::paintPorts (const BiomeFrame& f, const BoxPaintState& st, const BoxPorts& ports) const
{
    if (! lastStamped)
        paintPortsNative (f, st, ports);
}

// Native fallback mirroring mecha_hud.yui (no YUI, missing/broken resource, or >30 ports)
void MechaHudBiome::paintFaceNative (const BiomeFrame& f, const BoxPaintState& st) const
{
    auto& g = f.g;
    const auto& c = f.colors;
    const auto r = st.bounds;
    const float z = f.zoom;
    const float px = 1.0f / std::max (0.5f, f.displayScale);
    const float x0 = r.getX(), y0 = r.getY(), w = r.getWidth(), h = r.getHeight();
    const float span = w - 9.0f * z;
    const int lod = lodOf (z);
    const float minContour = f.highContrast ? 1.25f : px;
    const float innerW = std::max (minContour, 1.0f * z);
    const float sightW = f.highContrast ? std::max (1.25f, 2.0f * z) : std::max (1.0f, 2.0f * z);
    const float railW = std::max (minContour, 1.0f * z);
    const float tickW = f.highContrast ? 1.25f : std::max (px, 0.85f * z);
    const auto sightColor = f.highContrast ? c.outline : (st.selected ? c.selection : (st.box.error ? c.error : c.outline));
    const auto stateColor = f.highContrast ? c.outline : c.selection;
    const auto markColor = f.highContrast ? c.outline : c.focus;
    const auto errColor = f.highContrast ? c.outline : c.error;

    // 1. Opaque face
    g.setFillColor (c.face);
    g.fillRect (r);

    // 2. Precision inner frame (1 u hairline inset 3 u)
    const float inset = 3.0f * z;
    if (w > 2.0f * inset && h > 2.0f * inset)
    {
        g.setStrokeColor (c.detail);
        g.setStrokeWidth (innerW);
        g.strokeRect (x0 + inset, y0 + inset, w - 2.0f * inset, h - 2.0f * inset);
    }

    // 3. Datum rails (lod >= 1 && !visuals), broken under every jack
    if (lod >= 1 && ! f.visuals)
    {
        g.setStrokeColor (c.detail);
        g.setStrokeWidth (railW);
        g.setStrokeCap (yup::StrokeCap::Butt);
        const auto drawRail = [&] (int count, float y)
        {
            const float gapHalf = count <= 1 ? 5.5f * z : std::min (5.5f * z, span / static_cast<float> (count - 1) * 0.5f);
            for (int i = 0; i <= count; ++i)
            {
                const float xPrev = i == 0 ? 0.0f
                                           : (count <= 1 ? 4.5f * z : 4.5f * z + span * static_cast<float> (i - 1) / static_cast<float> (count - 1)) + gapHalf;
                const float xNext = i == count ? w
                                               : (count <= 1 ? 4.5f * z : 4.5f * z + span * static_cast<float> (i) / static_cast<float> (count - 1)) - gapHalf;
                if (xNext - xPrev > px)
                    g.strokeLine (x0 + xPrev, y, x0 + xNext, y);
            }
        };
        drawRail (st.box.numInputs, y0 + 0.5f * railW);
        drawRail (st.box.numOutputs, y0 + h - 0.5f * railW);
    }

    // 4. Calibration vernier ticks (lod >= 2 && !visuals) on free top segments
    if (lod >= 2 && ! f.visuals)
    {
        const int tickCount = std::max (0, static_cast<int> ((w - 20.0f * z) / (6.0f * z)) + 1);
        const float inPitch = st.box.numInputs <= 1 ? w : span / static_cast<float> (st.box.numInputs - 1);
        g.setStrokeColor (c.detail);
        g.setStrokeWidth (tickW);
        g.setStrokeCap (yup::StrokeCap::Butt);
        for (int k = 0; k < tickCount; ++k)
        {
            const float tx = 10.0f * z + static_cast<float> (k) * 6.0f * z;
            if (tx > w - 10.0f * z)
                break;
            bool free = st.box.numInputs == 0;
            if (! free)
            {
                const int rawIdx = st.box.numInputs <= 1 ? 0 : static_cast<int> ((tx - 4.5f * z) / inPitch + 0.5f);
                const int idx = std::clamp (rawIdx, 0, st.box.numInputs - 1);
                const float nearX = 4.5f * z + (st.box.numInputs <= 1 ? 0.0f : inPitch * static_cast<float> (idx));
                free = std::abs (tx - nearX) > 6.0f * z;
            }
            if (free)
            {
                const float tickH = (k % 2 == 0) ? 4.0f * z : 2.0f * z;
                g.strokeLine (x0 + tx, y0, x0 + tx, y0 - tickH);
            }
        }
    }

    // 5. Four broken square sights (2 u weight, 8 u arms, gaps at sockets)
    const float so = 1.0f * z;
    const float armH = std::min (8.0f * z, w * 0.3f);
    const float armV = std::min (8.0f * z, h * 0.35f);
    const float nwH = st.box.numInputs >= 1 ? 0.0f : armH;
    const float neH = st.box.numInputs >= 2 ? 0.0f : armH;
    const float swH = st.box.numOutputs >= 1 ? 0.0f : armH;
    const float seH = st.box.numOutputs >= 2 ? 0.0f : armH;

    yup::Path sights;
    sights.moveTo (x0 - so, y0 - so + armV); sights.lineTo (x0 - so, y0 - so); sights.lineTo (x0 - so + nwH, y0 - so);
    sights.moveTo (x0 + w + so - neH, y0 - so); sights.lineTo (x0 + w + so, y0 - so); sights.lineTo (x0 + w + so, y0 - so + armV);
    sights.moveTo (x0 - so, y0 + h + so - armV); sights.lineTo (x0 - so, y0 + h + so); sights.lineTo (x0 - so + swH, y0 + h + so);
    sights.moveTo (x0 + w + so - seH, y0 + h + so); sights.lineTo (x0 + w + so, y0 + h + so); sights.lineTo (x0 + w + so, y0 + h + so - armV);
    g.setStrokeColor (sightColor);
    g.setStrokeWidth (sightW);
    g.setStrokeCap (yup::StrokeCap::Square);
    g.setStrokeJoin (yup::StrokeJoin::Miter);
    g.strokePath (sights);

    // 6. Selected: closes the four sights into a second ring
    if (st.selected)
    {
        g.setStrokeColor (stateColor);
        g.setStrokeWidth (sightW);
        g.strokeRect (x0 - so, y0 - so, w + 2.0f * so, h + 2.0f * so);
    }

    // 7. Marked: twin vertical index on the right
    if (st.marked)
    {
        const float idxW = std::max (minContour, 1.5f * z);
        const float idxH = std::min (8.0f * z, h * 0.45f);
        const float idxY = y0 + (h - idxH) * 0.5f;
        g.setFillColor (markColor);
        g.fillRect (x0 + w - 8.5f * z, idxY, idxW, idxH);
        g.fillRect (x0 + w - 5.5f * z, idxY, idxW, idxH);
    }

    // 8. Error: inset warning triangle on the left
    if (st.box.error)
    {
        const float triCx = x0 + 7.5f * z, triCy = y0 + h * 0.5f;
        const float triHw = 3.2f * z, triHh = 3.0f * z;
        yup::Path tri;
        tri.moveTo (triCx, triCy - triHh);
        tri.lineTo (triCx + triHw, triCy + triHh);
        tri.lineTo (triCx - triHw, triCy + triHh);
        tri.closeSubPath();
        g.setFillColor (errColor);
        g.fillPath (tri);
        g.setFillColor (c.face);
        g.fillRect (triCx - 0.55f * z, triCy - 1.1f * z, std::max (px, 1.1f * z), 2.1f * z);
        g.fillRect (triCx - 0.55f * z, triCy + 1.45f * z, std::max (px, 1.1f * z), std::max (px, 1.0f * z));
    }

    // 9. Awaiting key: open left jaws
    if (st.awaitingKey)
    {
        const float jawY = y0 + h * 0.5f, jawGap = 2.2f * z, jawSpan = 4.8f * z;
        const float jawW = f.highContrast ? 1.5f : std::max (1.25f, 1.5f * z);
        yup::Path jaws;
        jaws.moveTo (x0 - 2.0f * z, jawY - jawSpan); jaws.lineTo (x0 - so, jawY - jawGap); jaws.lineTo (x0 + 2.0f * z, jawY - jawGap);
        jaws.moveTo (x0 - 2.0f * z, jawY + jawSpan); jaws.lineTo (x0 - so, jawY + jawGap); jaws.lineTo (x0 + 2.0f * z, jawY + jawGap);
        g.setStrokeColor (stateColor);
        g.setStrokeWidth (jawW);
        g.setStrokeCap (yup::StrokeCap::Square);
        g.setStrokeJoin (yup::StrokeJoin::Miter);
        g.strokePath (jaws);
    }
    g.setStrokeCap (yup::StrokeCap::Butt);
}

void MechaHudBiome::paintPortsNative (const BiomeFrame& f, const BoxPaintState& st, const BoxPorts& ports) const
{
    auto& g = f.g;
    const auto& c = f.colors;
    const float z = f.zoom;
    const float px = 1.0f / std::max (0.5f, f.displayScale);
    const float span = st.bounds.getWidth() - Canvas::portWidth * z;
    const float sh = 4.0f * z;
    const float jackStroke = f.highContrast ? 1.25f : std::max (px, 0.85f * z);
    const float boreStroke = f.highContrast ? 1.25f : std::max (px, 0.8f * z);
    const auto saddleFill = f.highContrast ? c.face : c.recess;

    for (const bool input : { true, false })
    {
        const auto list = input ? ports.inputs : ports.outputs;
        const float pitch = list.size() <= 1 ? Canvas::portWidth * z : span / static_cast<float> (list.size() - 1);
        const float tw = std::max (px, std::min (Canvas::portWidth * z, pitch - px));
        const float chamfer = std::min (1.5f * z, tw * 0.25f);
        const float br = std::max (px, std::min (1.3f * z, tw * 0.22f));
        const float dh = std::max (px, std::min (1.75f * z, tw * 0.28f));

        for (const auto& p : list)
        {
            const float x = p.center.getX();
            const float yEdge = p.center.getY();
            const float cy = input ? yEdge + sh * 0.5f : yEdge - sh * 0.5f;
            const auto jCol = p.modulation ? (f.highContrast ? c.outline : c.mod) : (f.highContrast ? c.outline : c.socket);

            // Break innerFrame underneath the jack
            const float maskL = std::max (st.bounds.getX(), x - tw * 0.5f - 1.0f * z);
            const float maskR = std::min (st.bounds.getRight(), x + tw * 0.5f + 1.0f * z);
            g.setFillColor (c.face);
            if (input)
                g.fillRect (maskL, yEdge, std::max (0.0f, maskR - maskL), sh + 0.5f * z);
            else
                g.fillRect (maskL, yEdge - sh - 0.5f * z, std::max (0.0f, maskR - maskL), sh + 0.5f * z);

            // Clipped 9 x 4 u saddle housing
            yup::Path saddle;
            if (input)
            {
                saddle.moveTo (x - tw * 0.5f, yEdge);
                saddle.lineTo (x + tw * 0.5f, yEdge);
                saddle.lineTo (x + tw * 0.5f, yEdge + sh - chamfer);
                saddle.lineTo (x + tw * 0.5f - chamfer, yEdge + sh);
                saddle.lineTo (x - tw * 0.5f + chamfer, yEdge + sh);
                saddle.lineTo (x - tw * 0.5f, yEdge + sh - chamfer);
            }
            else
            {
                saddle.moveTo (x - tw * 0.5f, yEdge);
                saddle.lineTo (x + tw * 0.5f, yEdge);
                saddle.lineTo (x + tw * 0.5f, yEdge - sh + chamfer);
                saddle.lineTo (x + tw * 0.5f - chamfer, yEdge - sh);
                saddle.lineTo (x - tw * 0.5f + chamfer, yEdge - sh);
                saddle.lineTo (x - tw * 0.5f, yEdge - sh + chamfer);
            }
            saddle.closeSubPath();
            g.setFillColor (saddleFill);
            g.fillPath (saddle);
            g.setStrokeColor (jCol);
            g.setStrokeWidth (jackStroke);
            g.setStrokeJoin (yup::StrokeJoin::Miter);
            g.strokePath (saddle);

            if (p.modulation)
            {
                yup::Path d;
                d.moveTo (x, cy - dh); d.lineTo (x + dh, cy); d.lineTo (x, cy + dh); d.lineTo (x - dh, cy); d.closeSubPath();
                g.setFillColor (p.connected ? jCol : c.face);
                g.fillPath (d);
                if (! p.connected)
                {
                    g.setStrokeColor (jCol);
                    g.setStrokeWidth (boreStroke);
                    g.strokePath (d);
                }
            }
            else if (p.connected)
            {
                g.setFillColor (jCol);
                g.fillEllipse (x - br, cy - br, 2.0f * br, 2.0f * br);
            }
            else
            {
                g.setFillColor (c.face);
                g.fillEllipse (x - br, cy - br, 2.0f * br, 2.0f * br);
                g.setStrokeColor (jCol);
                g.setStrokeWidth (boreStroke);
                g.strokeEllipse (x - br, cy - br, 2.0f * br, 2.0f * br);
            }
        }
    }
}

void MechaHudBiome::paintKeyCap (const BiomeFrame& f, const KeyCapState& k) const
{
    auto& g = f.g;
    const auto& c = f.colors;
    const auto r = k.bounds;
    const float z = f.zoom;
    const float b = std::min (2.0f * z, r.getWidth() * 0.25f);
    yup::Path p;
    p.moveTo (r.getX() + b, r.getY()); p.lineTo (r.getRight() - b, r.getY()); p.lineTo (r.getRight(), r.getY() + b);
    p.lineTo (r.getRight(), r.getBottom() - b); p.lineTo (r.getRight() - b, r.getBottom()); p.lineTo (r.getX() + b, r.getBottom());
    p.lineTo (r.getX(), r.getBottom() - b); p.lineTo (r.getX(), r.getY() + b); p.closeSubPath();

    const bool awaiting = (k.key == '?');
    if (f.highContrast)
    {
        g.setFillColor (c.face);
        g.fillPath (p);
        g.setStrokeColor (c.outline);
        g.setStrokeWidth (1.25f);
        g.strokePath (p);
        g.setFillColor (c.ink);
    }
    else
    {
        g.setFillColor (awaiting ? c.selection : c.ink);
        g.fillPath (p);
        g.setFillColor (c.paper);
    }
    g.fillFittedText (yup::String (std::string (1, k.key)), font.withHeight (11.0f * z), r, yup::Justification::center);
}

void MechaHudBiome::paintOverlayFeedback (const BiomeFrame& f, const OverlayState& o) const
{
    const float s = strokeScale (f.zoom);
    paintOverlay (f, o, font, Canvas::fontHeight, 0.0f, [&] (Pt p)
    {
        auto& g = f.g;
        const float r = 3.5f * s;
        const yup::Rectangle<float> box (p.getX() - r, p.getY() - r, 2.0f * r, 2.0f * r);
        g.setStrokeColor (f.colors.paper);
        g.setStrokeWidth (3.0f);
        g.strokeRect (box);
        g.setStrokeColor (f.highContrast ? f.colors.outline : f.colors.selection);
        g.setStrokeWidth (1.5f);
        g.strokeRect (box);
    });
}

yup::String MechaHudBiome::describe() const
{
    const auto& st = faces->getStats();
    yup::String line;
    line << "yui=" << (faces->isReady() ? "ok" : "fallback") << " load=" << yup::String (faces->getLoadMs(), 1) << "ms"
         << " stamps: hits=" << yup::String (static_cast<yup::int64> (st.hits)) << " misses=" << yup::String (static_cast<yup::int64> (st.misses))
         << " entries=" << yup::String (static_cast<int> (st.entries)) << " mb=" << yup::String (static_cast<double> (st.bytes) / (1024.0 * 1024.0), 1)
         << " evicted=" << yup::String (static_cast<yup::int64> (st.evictions)) << " render=" << yup::String (st.renderMs, 1) << "ms"
         << " native-faces=" << yup::String (static_cast<yup::int64> (nativeFaces))
         << " routes: bundled=" << yup::String (static_cast<yup::int64> (routes)) << " segments=" << yup::String (static_cast<yup::int64> (segments))
         << " crossings=" << yup::String (static_cast<yup::int64> (crossings)) << " rebuild=" << yup::String (rebuildMs, 2) << "ms";
    if (! faces->isReady())
        line << " (" << faces->getError() << ")";
    return line;
}

void MechaHudBiome::resetStats()
{
    faces->resetStats();
    nativeFaces = 0;
}

} // namespace tubarig
