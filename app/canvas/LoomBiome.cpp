// SPDX-License-Identifier: GPL-2.0-or-later
#include "LoomBiome.h"
#include "Canvas.h"
#include "RoutePaint.h"
#include "DraftingBiome.h"
#include "app/ui/Theme.h"

#include <algorithm>
#include <cmath>
#include <set>

namespace tubarig
{

using namespace biomepaint;

namespace
{
using Pt = yup::Point<float>;

} // namespace

LoomBiome::LoomBiome()
    : faces (YuiStampCache::shared ("loom.yui", "LoomFace"))
    , font (yup::ApplicationTheme::getGlobalTheme()->getDefaultMonospaceFont())
{
}

yup::ThemePalette LoomBiome::paletteFor (const biome::BiomeColors& c, bool dark)
{
    return DraftingBiome::paletteFor (c, dark);  // the same custom colour names (loom.yui's list)
}

void LoomBiome::syncAppearance (const BiomeFrame& f) const
{
    if (faces->getRevision() != biome::appearanceRevision())
        faces->setAppearance (biome::appearanceRevision(), paletteFor (f.colors, theme::mode() != theme::Mode::light));
}

//==============================================================================
void LoomBiome::paintSurface (const BiomeFrame& f, const CanvasViewport&) const
{
    // Plain, quiet paper so the parallel strands carry the picture (Visuals too: no field)
    syncAppearance (f);
    f.g.setFillColor (f.colors.paper);
    f.g.fillAll();
}

//==============================================================================
void LoomBiome::paintCords (const BiomeFrame& f, const CordGeometry& geo, const CordFeedback& fb) const
{
    auto& g = f.g;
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

    // audio < control < mod, then the lifted strands (selected, traced, dropped on) last, so a
    // traced strand reads above the ribbon it belongs to, still under every box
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
            continue;  // missing box, or both ports in one place
        routes += route->bundle >= 0 ? 1u : 0u;

        const bool selected = static_cast<int> (i) == fb.selected, traced = static_cast<int> (i) == fb.traced;
        const bool hovered = contains (fb.hoverCords, i), allowed = hovered && contains (fb.dropCords, i);
        const bool strong = selected || traced || hovered;
        const float width = std::min (pass.width[i], cap), env = pass.env[i];
        const auto base = wire.style == Style::mod ? c.mod : (wire.style == Style::audio ? c.audio : c.control);
        const auto colour = hovered ? (allowed ? c.selection : c.error)
                          : selected ? c.selection
                          : (wire.faded && ! traced ? c.faded : base);
        const auto ticks = ticksOf (len, z);

        // Gaps: behind unrelated boxes; under every strand painted above, a local cut clipped
        // along that strand (parallel to it); markers keep clear of those crossings (`visible`).
        // Never a casing along a ribbon: parallel lanes don't cross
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

            // A lifted strand: a paper casing 1.75 px either side, no wider than half the lane pitch
            // in a ribbon (its neighbours' cores stay whole); else local casings over latency ticks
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

            // The thread itself, dashed in phase with the outlet along the whole route
            float pattern[4];
            const int count = patternOf (wire.style, s, f.nonColor, pattern);
            strokes.clear();
            if (wire.style == Style::doubled)
            {
                const float rail = std::min (1.5f * s, std::max (0.5f * px, 0.5f * (cap - width))) / z;
                const RouteWalk plus { *route, normals, rail, f }, minus { *route, normals, -rail, f };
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

        // Latency compensation off: two ticks across the strand before its inlet, square to the
        // route where they sit (it may be bending there)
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

        // Faded (without colour): a hollow marker on the visible stretch nearest the middle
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

        // A box dragged over it: a check (inserts) or a cross, beside the visible point nearest it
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

        // Selected or traced in a ribbon: an open chevron where it leaves the ribbon, pointing
        // the way it goes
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
void LoomBiome::paintBox (const BiomeFrame& f, const BoxPaintState& st) const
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
        const auto key = YuiStampCache::faceKey (canvasW, canvasH, st.box.numInputs, st.box.numOutputs, modIn, modOut, connIn, connOut,
                                                 YuiStampCache::faceFlags (st.selected, st.box.error, 0, lod, f.visuals), kb, scale);
        const float margin = std::ceil (12.0f * std::max (1.0f, zb));
        lastStamped = faces->stamp (f.g, key, { canvasW * zb, canvasH * zb }, margin, st.bounds, [&] (yup::Component& comp)
        {
            comp.setProperty ("z", static_cast<double> (zb));
            comp.setProperty ("px", static_cast<double> (1.0f / std::max (0.5f, scale)));
            comp.setProperty ("selected", st.selected);
            comp.setProperty ("error", st.box.error);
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

void LoomBiome::paintPorts (const BiomeFrame& f, const BoxPaintState& st, const BoxPorts& ports) const
{
    if (! lastStamped)
        paintPortsNative (f, st, ports);
}

// The native copy of loom.yui's face (no YUI, no GPU canvas, or more than 30 ports)
void LoomBiome::paintFaceNative (const BiomeFrame& f, const BoxPaintState& st) const
{
    auto& g = f.g;
    const auto& c = f.colors;
    const auto r = st.bounds;
    const float z = f.zoom, s = std::max (1.0f, z);
    const float w = r.getWidth(), h = r.getHeight(), bv = std::min (2.0f * z, 0.25f * h);
    const float edgeW = f.highContrast ? 1.25f : (st.selected || st.box.error ? 1.5f : 1.0f);
    const auto shape = [&] (float inset, float b)
    {
        const float x0 = r.getX() + inset, y0 = r.getY() + inset, x1 = r.getRight() - inset, y1 = r.getBottom() - inset;
        yup::Path p;
        p.moveTo (x0 + b, y0); p.lineTo (x1 - b, y0); p.lineTo (x1, y0 + b); p.lineTo (x1, y1 - b);
        p.lineTo (x1 - b, y1); p.lineTo (x0 + b, y1); p.lineTo (x0, y1 - b); p.lineTo (x0, y0 + b);
        p.closeSubPath();
        return p;
    };
    g.setFillColor (c.face);
    g.fillPath (shape (0.0f, bv));
    g.setStrokeColor (st.selected ? c.selection : (st.box.error ? c.error : c.outline));
    g.setStrokeWidth (edgeW);
    g.setStrokeJoin (yup::StrokeJoin::Miter);
    g.strokePath (shape (edgeW * 0.5f, std::max (0.0f, bv - edgeW * 0.2071f)));

    if (lodOf (z) >= 1 && ! f.visuals)
    {
        const float barW = f.highContrast ? 1.0f : std::clamp (0.6f * z, 0.75f, 1.25f), cy = r.getCenterY();
        g.setStrokeColor (c.detail);
        g.setStrokeWidth (barW);
        g.strokeLine (r.getX() + 1.25f * z + edgeW * 0.5f, cy, r.getX() + 3.25f * z, cy);
        g.strokeLine (r.getRight() - 3.25f * z, cy, r.getRight() - 1.25f * z - edgeW * 0.5f, cy);
    }
    if (st.box.error)
    {
        const float inner = 2.5f * s;
        g.setStrokeColor (c.error);
        g.setStrokeWidth (f.highContrast ? 1.25f : 1.0f);
        g.strokeRect (r.getX() + inner + bv * 0.5f, r.getY() + inner, w - 2.0f * inner - bv, h - 2.0f * inner);
        if (f.nonColor || f.highContrast)
        {
            const float badge = 7.0f * s;
            const yup::Rectangle<float> b (r.getX() - badge - 1.5f * s, r.getY() - badge - 1.5f * s, badge, badge);
            g.setFillColor (c.error);
            g.fillRect (b);
            g.setFillColor (c.face);
            g.fillRect (b.getCenterX() - 0.75f * s, b.getY() + 1.2f * s, 1.5f * s, badge * 0.38f);
            g.fillRect (b.getCenterX() - 0.75f * s, b.getBottom() - 2.4f * s, 1.5f * s, 1.4f * s);
        }
    }
    if (st.selected)
    {
        const float o = 2.0f;
        g.setStrokeColor (c.selection);
        g.setStrokeWidth (1.5f);
        g.strokePath (shape (-o, bv - o * 0.414f));
    }
}

void LoomBiome::paintPortsNative (const BiomeFrame& f, const BoxPaintState& st, const BoxPorts& ports) const
{
    auto& g = f.g;
    const auto& c = f.colors;
    const float z = f.zoom, px = 1.0f / std::max (0.5f, f.displayScale);
    const float span = st.bounds.getWidth() - Canvas::portWidth * z, tabH = Canvas::portHeight * z;
    const float hollow = f.highContrast ? 1.25f : std::max (0.75f, std::min (1.0f, tabH * 0.34f));
    for (const bool input : { true, false })
    {
        const auto list = input ? ports.inputs : ports.outputs;
        const float pitch = list.size() <= 1 ? Canvas::portWidth * z : span / static_cast<float> (list.size() - 1);
        const float tw = std::max (px, std::min (Canvas::portWidth * z, pitch - px));
        const float half = std::max (px, std::min (3.0f * z, (pitch - px) * 0.5f));
        const float er = std::min (tabH, tw) * 0.5f;
        for (const auto& p : list)
        {
            const float x = p.center.getX();
            if (p.modulation)
            {
                const float cy = input ? p.center.getY() + 1.5f * z : p.center.getY() - 1.5f * z;
                yup::Path d;
                d.moveTo (x, cy - half); d.lineTo (x + half, cy); d.lineTo (x, cy + half); d.lineTo (x - half, cy); d.closeSubPath();
                g.setFillColor (p.connected ? c.mod : c.face);
                g.fillPath (d);
                if (! p.connected)
                {
                    g.setStrokeColor (c.mod);
                    g.setStrokeWidth (hollow);
                    g.strokePath (d);
                }
                continue;
            }
            const yup::Rectangle<float> eye (x - tw * 0.5f, input ? p.center.getY() : p.center.getY() - tabH, tw, tabH);
            g.setFillColor (p.connected ? c.socket : c.face);
            g.fillRoundedRect (eye, er);
            if (! p.connected)
            {
                g.setStrokeColor (c.socket);
                g.setStrokeWidth (hollow);
                g.strokeRoundedRect (eye.reduced (hollow * 0.5f), std::max (0.0f, er - hollow * 0.5f));
            }
        }
    }
}

void LoomBiome::paintKeyCap (const BiomeFrame& f, const KeyCapState& k) const
{
    // A small shuttle: ink with a paper letter, bevelled corners, the selection colour while choosing
    auto& g = f.g;
    const auto r = k.bounds;
    const float b = std::min (2.0f * f.zoom, r.getWidth() * 0.25f);
    yup::Path p;
    p.moveTo (r.getX() + b, r.getY()); p.lineTo (r.getRight() - b, r.getY()); p.lineTo (r.getRight(), r.getY() + b);
    p.lineTo (r.getRight(), r.getBottom() - b); p.lineTo (r.getRight() - b, r.getBottom()); p.lineTo (r.getX() + b, r.getBottom());
    p.lineTo (r.getX(), r.getBottom() - b); p.lineTo (r.getX(), r.getY() + b); p.closeSubPath();
    g.setFillColor (k.key == '?' ? f.colors.selection : f.colors.ink);
    g.fillPath (p);
    g.setFillColor (f.colors.paper);
    g.fillFittedText (yup::String (std::string (1, k.key)), font.withHeight (11.0f * f.zoom), r, yup::Justification::center);
}

void LoomBiome::paintOverlayFeedback (const BiomeFrame& f, const OverlayState& o) const
{
    // The traced strand's ends: bright rings over a paper halo on its two eyelets
    const float s = strokeScale (f.zoom);
    paintOverlay (f, o, font, Canvas::fontHeight, 0.0f, [&] (Pt p)
    {
        auto& g = f.g;
        const float r = 3.5f * s;
        g.setStrokeColor (f.colors.paper);
        g.setStrokeWidth (3.0f);
        g.strokeEllipse (p.getX() - r, p.getY() - r, 2.0f * r, 2.0f * r);
        g.setStrokeColor (f.colors.selection);
        g.setStrokeWidth (1.5f);
        g.strokeEllipse (p.getX() - r, p.getY() - r, 2.0f * r, 2.0f * r);
    });
}

yup::String LoomBiome::describe() const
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

void LoomBiome::resetStats()
{
    faces->resetStats();
    nativeFaces = 0;
}

} // namespace tubarig
