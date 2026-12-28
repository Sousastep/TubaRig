// SPDX-License-Identifier: GPL-2.0-or-later
#include "CyberdeckBiome.h"
#include "BiomePaint.h"
#include "CrossingClip.h"
#include "Canvas.h"
#include "RoutePaint.h"
#include "DraftingBiome.h"
#include "app/ui/Theme.h"

#include <algorithm>
#include <cmath>

namespace tubarig
{

using namespace biomepaint;

namespace
{
constexpr Widths cyberWidths { 2.5f, 1.25f, 1.25f, 1.25f, 1.25f };

/** Cyberdeck cord dash patterns (px from outlet): short paired dashes for mod, crisp distinct
    patterns for dotted/dashed; solid for audio, control and doubled rails. */
int cyberPatternOf (Style style, float s, bool nonColor, float* out) noexcept
{
    switch (style)
    {
        case Style::mod:
            out[0] = 4.0f * s;
            out[1] = 2.0f * s;
            out[2] = 4.0f * s;
            out[3] = (nonColor ? 6.0f : 5.0f) * s;
            return 4;
        case Style::dotted:
            out[0] = 2.0f * s;
            out[1] = 3.0f * s;
            return 2;
        case Style::dashed:
            out[0] = 7.0f * s;
            out[1] = 4.0f * s;
            return 2;
        case Style::audio:
        case Style::control:
        case Style::doubled:
            return 0;
    }
    return 0;
}

yup::Path armorPolygon (yup::Rectangle<float> r, float cutNE, float cutSW)
{
    yup::Path p;
    p.moveTo (r.getX(), r.getY());
    p.lineTo (r.getRight() - cutNE, r.getY());
    p.lineTo (r.getRight(), r.getY() + cutNE);
    p.lineTo (r.getRight(), r.getBottom());
    p.lineTo (r.getX() + cutSW, r.getBottom());
    p.lineTo (r.getX(), r.getBottom() - cutSW);
    p.closeSubPath();
    return p;
}
} // namespace

CyberdeckBiome::CyberdeckBiome()
    : faces (YuiStampCache::shared ("cyberdeck.yui", "CyberdeckFace"))
    , font (yup::ApplicationTheme::getGlobalTheme()->getDefaultMonospaceFont())
{
}

yup::ThemePalette CyberdeckBiome::paletteFor (const biome::BiomeColors& c, bool dark)
{
    return DraftingBiome::paletteFor (c, dark);
}

void CyberdeckBiome::syncAppearance (const BiomeFrame& f) const
{
    if (faces->getRevision() != biome::appearanceRevision())
        faces->setAppearance (biome::appearanceRevision(), paletteFor (f.colors, theme::mode() != theme::Mode::light));
}

//==============================================================================
void CyberdeckBiome::paintSurface (const BiomeFrame& f, const CanvasViewport& view) const
{
    critter.viewport = view.bounds;  // before any early return
    syncAppearance (f);
    auto& g = f.g;
    g.setFillColor (f.colors.paper);
    g.fillAll();

    // High Contrast collapses grid/recess into flat paper; overview and Visuals stay quiet too
    const float z = f.zoom;
    if (f.highContrast || f.visuals || z < 0.6f)
        return;

    // Subtle technical backing: tiled 64 u pitch with quiet angular ticks (every 2nd major)
    constexpr float period = 128.0f, step = 64.0f, inset = 32.0f;
    const float zb = YuiStampCache::bucketFor (z);
    const int kb = YuiStampCache::bucketIndex (z);
    const float scale = YuiStampCache::scaleOf (g);
    const auto colour = f.colors.grid;
    const YuiStampCache::Key key { { YuiStampCache::tileKind, kb, std::lround (scale * 4.0f), static_cast<std::int64_t> (colour.getARGB()) } };

    const auto toCanvas = [&] (float sx, float sy)
    {
        return yup::Point<float> ((sx - f.offset.getX()) / z, (sy - f.offset.getY()) / z);
    };
    const auto lo = toCanvas (view.bounds.getX(), view.bounds.getY());
    const auto hi = toCanvas (view.bounds.getRight(), view.bounds.getBottom());
    const int x0 = static_cast<int> (std::floor ((lo.getX() + inset) / period));
    const int x1 = static_cast<int> (std::floor ((hi.getX() + inset) / period));
    const int y0 = static_cast<int> (std::floor ((lo.getY() + inset) / period));
    const int y1 = static_cast<int> (std::floor ((hi.getY() + inset) / period));

    const auto paintTile = [zb, colour] (yup::Graphics& tg)
    {
        tg.setStrokeColor (colour);
        tg.setStrokeWidth (0.75f);
        yup::Path p;
        for (int i = 0; i < 2; ++i)
            for (int j = 0; j < 2; ++j)
            {
                const bool major = (i == 0 && j == 0);
                const float cx = (inset + step * static_cast<float> (i)) * zb;
                const float cy = (inset + step * static_cast<float> (j)) * zb;
                const float arm = major ? 3.0f : 1.5f;
                p.moveTo (cx - arm, cy);
                p.lineTo (cx + arm, cy);
                if (major)
                {
                    p.moveTo (cx, cy - arm);
                    p.lineTo (cx, cy + arm);
                }
            }
        tg.strokePath (p);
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
void CyberdeckBiome::paintCords (const BiomeFrame& f, const CordGeometry& geo, const CordFeedback& fb) const
{
    auto& g = f.g;
    critter.paint (f, geo);  // under every cable, even with none
    const auto& runs = geo.runs();
    const auto& wires = geo.cords();
    const float z = f.zoom, s = strokeScale (z);
    const float px = 1.0f / std::max (0.5f, f.displayScale);
    const float clearance = crossingClearance (z, f.highContrast);
    const auto& c = f.colors;

    pass.prepare (geo, fb, s, cyberWidths);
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

        const bool selected = static_cast<int> (i) == fb.selected;
        const bool traced = static_cast<int> (i) == fb.traced;
        const bool hovered = contains (fb.hoverCords, i);
        const bool allowed = hovered && contains (fb.dropCords, i);
        const bool strong = selected || traced || hovered;
        const float cap = route->bundle >= 0 ? laneCap (z, px) : 1.0e6f;  // parallel lanes never fuse
        const float width = std::min (pass.width[i], cap), env = pass.env[i];
        const auto base = wire.style == Style::mod ? c.mod : (wire.style == Style::audio ? c.audio : c.control);
        const auto colour = hovered ? (allowed ? c.selection : c.error)
                          : selected ? c.selection
                          : (wire.faded && ! traced ? c.faded : base);

        const auto ticks = ticksOf (len, z);

        // Gaps behind merged occlusions. Under cords painted above, the trace is clipped along
        // the upper trace (a cut parallel to it); markers keep clear of those crossings
        // (`visible`). A local 1 px paper edge only where this trace passes over a lower trace's
        // latency ticks (which keep no cut), so the grid shows through ordinary crossings.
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
                // Upper trace over a lower trace's ticks: local 1 px paper edge across them
                if (! strong && crossesTicksRouted (geo, i, cross, z))
                {
                    const float sinA = std::max (std::abs (cross.sinAngle), 0.25f);
                    const float half = std::min ((0.5f * pass.env[cross.other] + clearance) / sinA, 10.0f) / len;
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

            // 1. Paper edge casing (clipped to visible segments so occlusions always stop it cleanly)
            strokes.clear();
            if (strong)
            {
                for (const auto v : drawn)
                    centre.run (strokes, v.enter * L, v.exit * L, nullptr, 0);
                if (! strokes.isEmpty())
                {
                    g.setStrokeColor (c.paper);
                    // A lifted lane's casing stays inside its own lane, so its neighbours keep their edges
                    const float casing = env + 2.0f * std::max (1.5f, clearance);
                    g.setStrokeWidth (route->bundle >= 0 ? std::min (casing, std::max (width + px, LoomRouter::lanePitch * z)) : casing);
                    g.strokePath (strokes);
                }
            }
            else if (! casings.empty())
            {
                for (const auto k : casings)
                    for (const auto v : drawn)
                        centre.run (strokes, std::max (k.enter, v.enter) * L, std::min (k.exit, v.exit) * L, nullptr, 0);
                if (! strokes.isEmpty())
                {
                    g.setStrokeColor (c.paper);
                    g.setStrokeWidth (env + 2.0f * std::max (1.0f, px));
                    g.strokePath (strokes);
                }
            }

            // 2. Core trace (both rails of doubled cords stop at every occlusion; crossings clip them)
            float pattern[4];
            const int count = cyberPatternOf (wire.style, s, f.nonColor || f.highContrast, pattern);
            strokes.clear();
            for (const auto v : drawn)
            {
                if (wire.style == Style::doubled)
                {
                    const float rail = std::min (1.5f * s, std::max (0.5f * px, 0.5f * (cap - width))) / z;
                    RouteWalk { *route, normals, rail, f }.run (strokes, v.enter * L, v.exit * L, nullptr, 0);
                    RouteWalk { *route, normals, -rail, f }.run (strokes, v.enter * L, v.exit * L, nullptr, 0);
                }
                else
                {
                    centre.run (strokes, v.enter * L, v.exit * L, pattern, count);
                }
            }
            g.setStrokeColor (colour);
            g.setStrokeWidth (width);
            g.strokePath (strokes);
        }

        // 3. Traced cord: static 45-degree armor slash at the destination (reduceMotion-safe)
        if (traced && ! visible.empty() && visible.back().exit >= 1.0f - 1.0e-4f && len >= 10.0f)
        {
            const float back = std::min (6.0f * s, 0.25f * len);
            const auto end = placeOn (f, geo, i, len - back);
            const auto diag = (end.along + end.normal) * (0.70710678f * 4.5f * s);
            g.setStrokeColor (c.paper);
            g.setStrokeWidth (std::max (2.0f, 1.75f * s) + 2.0f * px);
            g.strokeLine (end.at - diag, end.at + diag);
            g.setStrokeColor (f.highContrast ? c.ink : c.selection);
            g.setStrokeWidth (std::max (1.5f, 1.5f * s));
            g.strokeLine (end.at - diag, end.at + diag);
        }

        // 4. Latency compensation off: two crisp ticks before the inlet
        if (wire.uncompensated)
        {
            g.setStrokeColor (colour);
            g.setStrokeWidth (std::max (1.0f, s));
            for (const float k : { -ticks.gap, ticks.gap })
            {
                const auto p = placeOn (f, geo, i, len - (ticks.back + k));
                g.strokeLine (p.at + p.normal * ticks.half, p.at - p.normal * ticks.half);
            }
        }

        // 5. Faded marker (nonColor) and drop check/cross
        paintRouteMarkers (f, geo, fb, i, *route, visible, len, s, colour, wire.faded && ! strong && f.nonColor, hovered, allowed);
    }
    g.setStrokeJoin (yup::StrokeJoin::Miter);
}

//==============================================================================
void CyberdeckBiome::paintBox (const BiomeFrame& f, const BoxPaintState& st) const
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
        const int hudBits = (st.marked ? 1 : 0) | (st.awaitingKey ? 2 : 0);
        const auto key = YuiStampCache::faceKey (canvasW, canvasH, st.box.numInputs, st.box.numOutputs, modIn, modOut, connIn, connOut,
                                                 YuiStampCache::faceFlags (st.selected, st.box.error, hudBits, lod, f.visuals), kb, scale);
        const float margin = std::ceil (8.0f * std::max (1.0f, zb) + 2.0f / std::max (0.5f, scale));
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

void CyberdeckBiome::paintPorts (const BiomeFrame& f, const BoxPaintState& st, const BoxPorts& ports) const
{
    if (! lastStamped)
        paintPortsNative (f, st, ports);
}

// Native fallback copy of cyberdeck.yui (used on missing/broken YUI, no GPU canvas, or > 30 ports)
void CyberdeckBiome::paintFaceNative (const BiomeFrame& f, const BoxPaintState& st) const
{
    auto& g = f.g;
    const auto& c = f.colors;
    const auto r = st.bounds;
    const float z = f.zoom, s = std::max (1.0f, z);
    const float px = 1.0f / std::max (0.5f, f.displayScale);
    const int lod = lodOf (z);
    const bool hc = f.highContrast;
    const float w = r.getWidth(), h = r.getHeight();
    const float x0 = r.getX(), y0 = r.getY(), x1 = r.getRight(), y1 = r.getBottom();
    const float cutNE = std::min (8.0f * z, std::min (w * 0.3f, h * 0.45f));
    const float cutSW = std::min (4.0f * z, std::min (w * 0.2f, h * 0.35f));
    const float borderW = hc ? std::max (1.25f, std::min (2.5f * z, 3.0f)) : std::max (1.0f, std::min (2.5f * z, 3.0f));
    const float thinW = hc ? 1.25f : std::max (px, std::min (1.25f, z));
    const auto edgeColor = hc ? c.ink : (st.selected ? c.selection : (st.box.error ? c.error : c.outline));
    const auto spineColor = hc ? c.detail : c.outline;
    const auto cueColor = hc ? c.ink : c.selection;
    const auto errColor = hc ? c.ink : c.error;
    const auto wellColor = hc ? c.paper : c.recess;

    // 1. Opaque recessed backing
    g.setFillColor (wellColor);
    g.fillRect (r);

    // 2. Armor face polygon
    const auto armor = armorPolygon (r, cutNE, cutSW);
    g.setFillColor (c.face);
    g.fillPath (armor);

    // 3. Jack bridge plates over corner cuts where needed
    const float bridgeH = 4.5f * z;
    if (st.box.numInputs >= 2)
    {
        const yup::Rectangle<float> br (x1 - cutNE - 1.0f * z, y0, cutNE + 1.0f * z, bridgeH);
        g.setFillColor (c.face);
        g.fillRect (br);
        g.setStrokeColor (edgeColor);
        g.setStrokeWidth (thinW);
        g.strokeRect (br.reduced (thinW * 0.5f));
    }
    if (st.box.numOutputs >= 1)
    {
        const yup::Rectangle<float> br (x0, y1 - bridgeH, cutSW + 5.0f * z, bridgeH);
        g.setFillColor (c.face);
        g.fillRect (br);
        g.setStrokeColor (edgeColor);
        g.setStrokeWidth (thinW);
        g.strokeRect (br.reduced (thinW * 0.5f));
    }

    // 4. Armor outer contour
    const float inset = borderW * 0.5f;
    g.setStrokeColor (edgeColor);
    g.setStrokeWidth (borderW);
    g.setStrokeJoin (yup::StrokeJoin::Miter);
    g.strokePath (armorPolygon (r.reduced (inset), std::max (0.0f, cutNE - inset * 0.586f), std::max (0.0f, cutSW - inset * 0.586f)));

    // 5. Stepped left spine (split when awaitingKey)
    const float spTop = y0 + 2.5f * z;
    const float spMid = y0 + h * 0.5f;
    const float spBot = y1 - std::max (cutSW, 2.5f * z);
    const float spX0 = x0 + borderW * 0.5f;
    const float spW1 = 6.0f * z, spW2 = 3.0f * z, splitGap = 2.5f * z;
    g.setFillColor (spineColor);
    if (! st.awaitingKey)
    {
        yup::Path sp;
        sp.moveTo (spX0, spTop);
        sp.lineTo (x0 + spW1, spTop);
        sp.lineTo (x0 + spW1, spMid);
        sp.lineTo (x0 + spW2, spMid);
        sp.lineTo (x0 + spW2, spBot);
        sp.lineTo (spX0, spBot);
        sp.closeSubPath();
        g.fillPath (sp);
    }
    else
    {
        g.fillRect (spX0, spTop, x0 + spW1 - spX0, std::max (0.0f, spMid - splitGap - spTop));
        g.fillRect (spX0, spMid + splitGap, x0 + spW2 - spX0, std::max (0.0f, spBot - (spMid + splitGap)));
        g.setStrokeColor (cueColor);
        g.setStrokeWidth (std::max (1.25f, 1.25f * z));
        g.strokeLine (spX0, spMid, x0 + spW1, spMid);
        g.setStrokeWidth (hc ? 1.5f : std::max (1.25f, 1.25f * z));
        g.strokeLine (x0 - 2.0f * z, spMid - 4.0f * z, x0 - 2.0f * z, spMid - 1.5f * z);
        g.strokeLine (x0 - 2.0f * z, spMid + 1.5f * z, x0 - 2.0f * z, spMid + 4.0f * z);
    }

    // 6. Status slots (3 transverse cuts; lod 0 merges unless marked; visuals hides idle slots)
    const float slX = x0 + 7.5f * z, slW = 4.0f * z, slH = 2.0f * z;
    const float slY0 = spMid - 5.5f * z, slY1 = spMid - 1.0f * z, slY2 = spMid + 3.5f * z;
    const auto slotStroke = hc ? c.detail : c.outline;
    if (! f.visuals && lod == 0 && ! st.marked)
    {
        const yup::Rectangle<float> merged (slX, slY0, slW, slY2 + slH - slY0);
        g.setFillColor (wellColor);
        g.fillRect (merged);
        g.setStrokeColor (slotStroke);
        g.setStrokeWidth (hc ? 1.25f : px);
        g.strokeRect (merged.reduced (0.5f * (hc ? 1.25f : px)));
    }
    else
    {
        const auto drawSlot = [&] (float sy, bool filled)
        {
            const yup::Rectangle<float> sr (slX, sy, slW, slH);
            g.setFillColor (filled ? cueColor : wellColor);
            g.fillRect (sr);
            if (hc && ! filled)
            {
                g.setStrokeColor (slotStroke);
                g.setStrokeWidth (1.0f);
                g.strokeRect (sr.reduced (0.5f));
            }
        };
        if (! f.visuals && lod >= 1)
        {
            drawSlot (slY0, false);
            drawSlot (slY1, st.marked);
            drawSlot (slY2, false);
        }
        else if (st.marked)
        {
            drawSlot (slY1, true);
        }
    }

    // 7. Lower rail
    const float railX0 = x0 + std::max (cutSW + 2.0f * z, 13.0f * z);
    const float railX1 = x1 - 12.0f * z;
    if (! f.visuals && lod >= 1 && railX1 - railX0 >= 6.0f * z)
    {
        g.setStrokeColor (c.detail);
        g.setStrokeWidth (hc ? 1.25f : std::max (px, 1.1f * z));
        g.strokeLine (railX0, y1 - 5.5f * z, railX1, y1 - 5.5f * z);
    }

    // 8. Top-right diagonal slash (45 degrees parallel to cutNE)
    const float slTopY = st.box.numInputs >= 2 ? std::max (bridgeH + 0.75f * z, 5.25f * z) : 2.25f * z;
    const float slOff = 2.75f * z;
    const float slStartX = x1 - cutNE - slOff + slTopY;
    const float slEndX = x1 - slOff;
    const float slEndY = y0 + cutNE;
    if (lod >= 1 && slEndX > slStartX && slEndY > y0 + slTopY)
    {
        g.setStrokeColor (c.detail);
        g.setStrokeWidth (hc ? 1.25f : std::max (px, 1.2f * z));
        g.strokeLine (slStartX, y0 + slTopY, slEndX, slEndY);
    }

    // 9. Close-zoom diagonal grooves (lod >= 2, not in Visuals)
    if (lod >= 2 && ! f.visuals && w >= 44.0f * z)
    {
        const float gx = x1 - 10.0f * z, gy = y1 - 5.5f * z;
        g.setStrokeColor (c.detail);
        g.setStrokeWidth (hc ? 1.25f : std::max (px, 1.0f));
        g.strokeLine (gx, gy, gx + 3.0f * z, gy - 3.0f * z);
        g.strokeLine (gx + 3.5f * z, gy, gx + 6.5f * z, gy - 3.0f * z);
    }

    // 10. Error: X cut into the right rail
    if (st.box.error)
    {
        const float errR = 3.0f * z, errCx = x1 - 6.5f * z, errCy = spMid;
        const yup::Rectangle<float> ew (errCx - errR - 0.75f * z, errCy - errR - 0.75f * z, 2.0f * errR + 1.5f * z, 2.0f * errR + 1.5f * z);
        const float ewStroke = hc ? 1.25f : std::max (px, 1.0f);
        g.setFillColor (wellColor);
        g.fillRect (ew);
        g.setStrokeColor (errColor);
        g.setStrokeWidth (ewStroke);
        g.strokeRect (ew.reduced (ewStroke * 0.5f));
        g.setStrokeWidth (hc ? 1.5f : std::max (1.25f, 1.35f * z));
        const float d = errR - 0.75f * z;
        g.strokeLine (errCx - d, errCy - d, errCx + d, errCy + d);
        g.strokeLine (errCx + d, errCy - d, errCx - d, errCy + d);
    }

    // 11. Selection: outside chamfered contour + parallel NE cut line
    if (st.selected)
    {
        const float selO = hc ? 2.5f : 2.0f;
        g.setStrokeColor (hc ? c.focus : c.selection);
        g.setStrokeWidth (1.5f);
        g.setStrokeJoin (yup::StrokeJoin::Miter);
        g.strokePath (armorPolygon (r.enlarged (selO), cutNE + selO * 0.586f, cutSW + selO * 0.586f));

        const float cutOff = selO + 2.5f * s;
        g.setStrokeColor (hc ? c.detail : c.selection);
        g.strokeLine (x1 - cutNE + cutOff * 0.414f, y0 - cutOff, x1 + cutOff, y0 + cutNE - cutOff * 0.414f);
    }
}

void CyberdeckBiome::paintPortsNative (const BiomeFrame& f, const BoxPaintState& st, const BoxPorts& ports) const
{
    auto& g = f.g;
    const auto& c = f.colors;
    const float z = f.zoom, px = 1.0f / std::max (0.5f, f.displayScale);
    const bool hc = f.highContrast;
    const float span = st.bounds.getWidth() - Canvas::portWidth * z;
    const float jackH = 4.0f * z;
    const float rimW = hc ? 1.25f : std::max (px, std::min (1.0f, z));
    const auto wellColor = hc ? c.paper : c.recess;
    const auto edgeColor = hc ? c.ink : (st.selected ? c.selection : (st.box.error ? c.error : c.outline));
    const auto pinColor = hc ? c.ink : c.socket;
    const auto modColor = hc ? c.ink : c.mod;

    for (const bool input : { true, false })
    {
        const auto list = input ? ports.inputs : ports.outputs;
        const float pitch = list.size() <= 1 ? Canvas::portWidth * z : span / static_cast<float> (list.size() - 1);
        const float jw = std::max (px, std::min (9.0f * z, pitch - px));
        const float pinS = std::max (px, std::min (2.4f * z, jw * 0.45f));
        const float dh = std::max (px, std::min (1.75f * z, (jw - px) * 0.32f));
        const float hollowW = hc ? std::max (1.0f, px) : std::max (px, std::min (1.0f, pinS * 0.35f));

        for (const auto& p : list)
        {
            const float x = p.center.getX();
            const float topY = input ? p.center.getY() : p.center.getY() - jackH;
            const float cy = topY + jackH * 0.5f;
            const yup::Rectangle<float> well (x - jw * 0.5f, topY, jw, jackH);

            g.setFillColor (wellColor);
            g.fillRect (well);
            g.setStrokeColor (p.modulation ? modColor : edgeColor);
            g.setStrokeWidth (rimW);
            g.strokeRect (well.reduced (rimW * 0.5f));

            if (p.modulation)
            {
                yup::Path d;
                d.moveTo (x, cy - dh);
                d.lineTo (x + dh, cy);
                d.lineTo (x, cy + dh);
                d.lineTo (x - dh, cy);
                d.closeSubPath();
                g.setFillColor (p.connected ? modColor : wellColor);
                g.fillPath (d);
                if (! p.connected)
                {
                    g.setStrokeColor (modColor);
                    g.setStrokeWidth (hollowW);
                    g.strokePath (d);
                }
            }
            else
            {
                const yup::Rectangle<float> pin (x - pinS * 0.5f, cy - pinS * 0.5f, pinS, pinS);
                g.setFillColor (p.connected ? pinColor : wellColor);
                g.fillRect (pin);
                if (! p.connected)
                {
                    g.setStrokeColor (pinColor);
                    g.setStrokeWidth (hollowW);
                    g.strokeRect (pin.reduced (hollowW * 0.5f));
                }
            }
        }
    }
}

void CyberdeckBiome::paintKeyCap (const BiomeFrame& f, const KeyCapState& k) const
{
    auto& g = f.g;
    const auto r = k.bounds;
    const float cutNE = std::min (3.0f * f.zoom, r.getWidth() * 0.3f);
    const float cutSW = std::min (2.0f * f.zoom, r.getWidth() * 0.2f);
    const auto fillCol = k.key == '?' ? (f.highContrast ? f.colors.ink : f.colors.selection) : f.colors.ink;
    g.setFillColor (fillCol);
    g.fillPath (armorPolygon (r, cutNE, cutSW));
    g.setFillColor (f.colors.paper);
    g.fillFittedText (yup::String (std::string (1, k.key)), font.withHeight (11.0f * f.zoom), r, yup::Justification::center);
}

void CyberdeckBiome::paintOverlayFeedback (const BiomeFrame& f, const OverlayState& o) const
{
    const float s = strokeScale (f.zoom);
    paintOverlay (f, o, font, 12.0f, 0.0f, [&] (yup::Point<float> p)
    {
        auto& g = f.g;
        const float h = 4.0f * s;
        g.setStrokeColor (f.colors.paper);
        g.setStrokeWidth (3.0f);
        g.strokeRect (p.getX() - h, p.getY() - h, 2.0f * h, 2.0f * h);
        g.setStrokeColor (f.highContrast ? f.colors.focus : f.colors.selection);
        g.setStrokeWidth (1.5f);
        g.strokeRect (p.getX() - h, p.getY() - h, 2.0f * h, 2.0f * h);
    });
}

yup::String CyberdeckBiome::describe() const
{
    const auto& st = faces->getStats();
    yup::String line;
    line << "yui=" << (faces->isReady() ? "ok" : "fallback") << " load=" << yup::String (faces->getLoadMs(), 1) << "ms"
         << " stamps: hits=" << yup::String (static_cast<yup::int64> (st.hits)) << " misses=" << yup::String (static_cast<yup::int64> (st.misses))
         << " entries=" << yup::String (static_cast<int> (st.entries)) << " mb=" << yup::String (static_cast<double> (st.bytes) / (1024.0 * 1024.0), 1)
         << " evicted=" << yup::String (static_cast<yup::int64> (st.evictions)) << " render=" << yup::String (st.renderMs, 1) << "ms"
         << " native-faces=" << yup::String (static_cast<yup::int64> (nativeFaces));
    if (! faces->isReady())
        line << " (" << faces->getError() << ")";
    return line;
}

void CyberdeckBiome::resetStats()
{
    faces->resetStats();
    nativeFaces = 0;
}

} // namespace tubarig
