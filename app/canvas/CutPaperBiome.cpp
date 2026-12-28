// SPDX-License-Identifier: GPL-2.0-or-later
#include "CutPaperBiome.h"
#include "Canvas.h"
#include "DraftingBiome.h"
#include "app/ui/Theme.h"

#include <algorithm>
#include <cmath>

namespace tubarig
{

using namespace biomepaint;
using biome::PaperCategory;

biome::PaperCategory paperCategory (const CanvasBox& b)
{
    return biome::paperCategory (b.label, b.numInputs, b.numOutputs, b.modOutputs);
}

CutPaperBiome::CutPaperBiome()
    : faces (YuiStampCache::shared ("cut_paper.yui", "CutPaperFace"))
    , font (yup::ApplicationTheme::getGlobalTheme()->getDefaultMonospaceFont())
{
}

yup::ThemePalette CutPaperBiome::paletteFor (const biome::BiomeColors& c, theme::Mode mode)
{
    // Keep in step with the list at the top of cut_paper.yui
    auto p = DraftingBiome::paletteFor (c, mode != theme::Mode::light);
    p.setCustomColor ("catSource", yup::Color (biome::paperCategoryFill (PaperCategory::source, mode)));
    p.setCustomColor ("catTarget", yup::Color (biome::paperCategoryFill (PaperCategory::target, mode)));
    p.setCustomColor ("catModulator", yup::Color (biome::paperCategoryFill (PaperCategory::modulator, mode)));
    p.setCustomColor ("catIo", yup::Color (biome::paperCategoryFill (PaperCategory::io, mode)));
    return p;
}

void CutPaperBiome::syncAppearance (const BiomeFrame& f) const
{
    if (faces->getRevision() != biome::appearanceRevision())
        faces->setAppearance (biome::appearanceRevision(), paletteFor (f.colors, theme::mode()));
}

yup::Path CutPaperBiome::silhouette (PaperCategory cat, yup::Rectangle<float> r, float z)
{
    const float x0 = r.getX(), y0 = r.getY(), x1 = r.getRight(), y1 = r.getBottom();
    yup::Path p;
    if (cat == PaperCategory::io)
    {
        const float st = 2.5f * z, cy = r.getCenterY(), sy0 = cy - 3.0f * z, sy1 = cy + 3.0f * z;
        p.moveTo (x0, y0); p.lineTo (x1, y0); p.lineTo (x1, sy0); p.lineTo (x1 - st, sy0); p.lineTo (x1 - st, sy1); p.lineTo (x1, sy1);
        p.lineTo (x1, y1); p.lineTo (x0, y1); p.lineTo (x0, sy1); p.lineTo (x0 + st, sy1); p.lineTo (x0 + st, sy0); p.lineTo (x0, sy0);
        p.closeSubPath();
        return p;
    }
    const float d = cornerDepth (z, r.getHeight());
    const float dt = cat == PaperCategory::source || cat == PaperCategory::modulator ? d : 0.0f;
    const float db = cat == PaperCategory::target || cat == PaperCategory::modulator ? d : 0.0f;
    p.moveTo (x0 + dt, y0);
    p.lineTo (x1 - dt, y0);
    if (dt > 0.0f) p.lineTo (x1, y0 + dt);
    p.lineTo (x1, y1 - db);
    if (db > 0.0f) p.lineTo (x1 - db, y1);
    p.lineTo (x0 + db, y1);
    if (db > 0.0f) p.lineTo (x0, y1 - db);
    p.lineTo (x0, y0 + dt);
    p.closeSubPath();
    return p;
}

//==============================================================================
void CutPaperBiome::paintSurface (const BiomeFrame& f, const CanvasViewport&) const
{
    // Plain warm stock: the faces' second layer carries the collage
    syncAppearance (f);
    f.g.setFillColor (f.colors.paper);
    f.g.fillAll();
}

//==============================================================================
void CutPaperBiome::paintCords (const BiomeFrame& f, const CordGeometry& geo, const CordFeedback& fb) const
{
    auto& g = f.g;
    const auto& runs = geo.runs();
    const auto& wires = geo.cords();
    const float z = f.zoom, s = strokeScale (z);
    const auto& c = f.colors;
    pass.prepare (geo, fb, s, widths);
    const std::size_t n = pass.count;

    // Flat paper strips: butt ends, no shadow. Crossings: the upper strip's clean parallel edges
    // over a 1.5 px paper gap in the lower one, cut parallel to the upper strip (a paper casing
    // where it crosses latency ticks)
    g.setStrokeCap (yup::StrokeCap::Butt);
    for (const auto i : pass.order)
    {
        const auto& run = runs[i];
        const auto& wire = wires[i];
        const float len = run.length * z;
        if (run.length <= 0.0f || len < 0.5f)
            continue;
        const auto a = f.project (run.a), b = f.project (run.b);
        const auto u = (b - a) / len;
        const yup::Point<float> normal (-u.getY(), u.getX());

        const bool selected = static_cast<int> (i) == fb.selected, traced = static_cast<int> (i) == fb.traced;
        const bool hovered = contains (fb.hoverCords, i), allowed = hovered && contains (fb.dropCords, i);
        const bool strong = selected || traced || hovered;
        const float width = pass.width[i], env = pass.env[i];
        const auto base = wire.style == Style::mod ? c.mod : (wire.style == Style::audio ? c.audio : c.control);
        const auto colour = hovered ? (allowed ? c.selection : c.error) : selected ? c.selection : (wire.faded && ! traced ? c.faded : base);
        const auto ticks = ticksOf (len, z);

        // Strokes stop only at boxes; crossings are clipped along the strip above. Markers keep
        // the crossing gaps (`visible`) so they never land on one.
        hidden.clear();
        strokes.clear();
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
                if (! strong && crossesTicks (geo, i, cross, z))
                {
                    const float half = std::min ((0.5f * pass.env[cross.other] + crossingClearance) / std::max (std::abs (cross.sinAngle), 0.25f), 10.0f);
                    addRun (strokes, a, u, std::max (0.0f, cross.t * len - half), std::min (len, cross.t * len + half), nullptr, 0);
                }
                continue;
            }
            if (wire.uncompensated && cross.t >= ticks.lo && cross.t <= ticks.hi)
                continue;
            const float half = CordGeometry::halfGap (pass.env[cross.other], env, crossingClearance, cross.sinAngle) / len;
            hidden.push_back ({ cross.t - half, cross.t + half });
            addUpperCrossingCutout (f, geo, cross.other, cross.otherT, pass.env[cross.other], env, crossingClearance, cross.sinAngle, false, clip.cutouts);
        }
        CordGeometry::visibleSegments (hidden, visible);
        clip.finish (f, geo, i);
        const auto& drawn = clip.strokeVisible;
        if (drawn.empty())
            continue;

        {
            const ScopedCrossingClip clipped (g, clip.masks);

            // Lifted: a paper casing along it (a whole strip laid on top); else the local casings
            if (strong)
            {
                strokes.clear();
                for (const auto v : drawn)
                    addRun (strokes, a, u, v.enter * len, v.exit * len, nullptr, 0);
            }
            if (! strokes.isEmpty())
            {
                g.setStrokeColor (c.paper);
                g.setStrokeWidth (env + 2.0f * crossingClearance);
                g.strokePath (strokes);
            }

            float pattern[4];
            const int count = patternOf (wire.style, s, f.nonColor, pattern);
            strokes.clear();
            for (const auto v : drawn)
            {
                if (wire.style == Style::doubled)
                {
                    const auto rail = normal * (1.5f * s);
                    addRun (strokes, a + rail, u, v.enter * len, v.exit * len, nullptr, 0);
                    addRun (strokes, a - rail, u, v.enter * len, v.exit * len, nullptr, 0);
                }
                else
                {
                    addRun (strokes, a, u, v.enter * len, v.exit * len, pattern, count);
                }
            }
            g.setStrokeColor (colour);
            g.setStrokeWidth (width);
            g.strokePath (strokes);
        }

        if (wire.uncompensated)
        {
            g.setStrokeColor (colour);
            g.setStrokeWidth (std::max (1.0f, s));
            for (const float k : { -ticks.gap, ticks.gap })
            {
                const auto centre = b - u * (ticks.back + k);
                g.strokeLine (centre + normal * ticks.half, centre - normal * ticks.half);
            }
        }
        paintCordMarkers (f, fb, wire, visible, a, u, len, s, colour, strong, hovered, allowed);
    }
}

//==============================================================================
void CutPaperBiome::paintBox (const BiomeFrame& f, const BoxPaintState& st) const
{
    lastStamped = false;
    if (st.ports != nullptr && masksFit (*st.ports) && faces->isReady())
    {
        const float z = f.zoom, zb = YuiStampCache::bucketFor (z);
        const int kb = YuiStampCache::bucketIndex (z), lod = lodOf (z);
        const int category = static_cast<int> (paperCategory (st.box));
        const float scale = YuiStampCache::scaleOf (f.g);
        const float canvasW = st.bounds.getWidth() / z, canvasH = st.bounds.getHeight() / z;
        const int connIn = maskOf (st.ports->inputs, true), connOut = maskOf (st.ports->outputs, true);
        const int modIn = maskOf (st.ports->inputs, false), modOut = maskOf (st.ports->outputs, false);
        const auto key = YuiStampCache::faceKey (canvasW, canvasH, st.box.numInputs, st.box.numOutputs, modIn, modOut, connIn, connOut,
                                                 YuiStampCache::faceFlags (st.selected, st.box.error, category, lod, f.visuals), kb, scale);
        // Backing (<= 2z), HC lower edge, slots, brackets and the error badge (8.5 px up-left)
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
            comp.setProperty ("category", category);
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

void CutPaperBiome::paintPorts (const BiomeFrame& f, const BoxPaintState& st, const BoxPorts& ports) const
{
    if (! lastStamped)
        paintPortsNative (f, st, ports);
}

// The native copy of cut_paper.yui's face (no YUI, no GPU canvas, or more than 30 ports)
void CutPaperBiome::paintFaceNative (const BiomeFrame& f, const BoxPaintState& st) const
{
    auto& g = f.g;
    const auto& c = f.colors;
    const auto r = st.bounds;
    const float z = f.zoom, s = std::max (1.0f, z);
    const bool hc = f.highContrast;
    const int lod = lodOf (z);
    const auto cat = paperCategory (st.box);
    const auto fillColour = hc || f.visuals || cat == PaperCategory::processor ? c.face : yup::Color (biome::paperCategoryFill (cat, theme::mode()));
    const float edgeW = hc ? 1.25f : (st.selected || st.box.error ? 1.5f : 1.0f);
    const float db = cat == PaperCategory::target || cat == PaperCategory::modulator ? cornerDepth (z, r.getHeight()) : 0.0f;

    if (! hc && ! f.visuals && lod >= 1)
    {
        g.setFillColor (c.recess);
        g.fillPath (silhouette (cat, r.translated (1.5f * z, 2.0f * z), z));
    }
    g.setFillColor (fillColour);
    g.fillPath (silhouette (cat, r, z));
    g.setStrokeColor (st.selected ? c.selection : (st.box.error ? c.error : c.outline));
    g.setStrokeWidth (edgeW);
    g.strokePath (silhouette (cat, r.reduced (edgeW * 0.5f), z));

    if (! hc && lod >= 1)
    {
        const float strip = 1.25f * s;
        g.setFillColor (mix (fillColour, c.outline, 0.55f));
        g.fillRect (r.getX() + db + edgeW, r.getBottom() - edgeW - strip, r.getWidth() - 2.0f * (db + edgeW), strip);
        if (lod >= 2)
        {
            g.setStrokeColor (mix (fillColour, c.outline, 0.35f));
            g.setStrokeWidth (0.75f);
            g.strokeLine (r.getX() + 5.0f * z, r.getBottom() - 3.75f * z, r.getRight() - 5.0f * z, r.getBottom() - 3.75f * z);
        }
    }
    if (hc)
    {
        // A hard white lower edge 1 px of paper below the face, broken at each outlet
        const int outs = std::max (0, st.box.numOutputs);
        const float span = r.getWidth() - Canvas::portWidth * z, y = r.getBottom() + 1.625f;
        const auto outletX = [&] (int k) { return r.getX() + 4.5f * z + (outs <= 1 ? 0.0f : span * static_cast<float> (k) / static_cast<float> (outs - 1)); };
        const float gapHalf = outs <= 1 ? 5.5f * z : std::min (5.5f * z, 0.5f * span / static_cast<float> (outs - 1));
        g.setStrokeColor (c.ink);
        g.setStrokeWidth (1.25f);
        for (int k = 0; k <= outs; ++k)
        {
            const float x0 = k == 0 ? r.getX() + db : outletX (k - 1) + gapHalf;
            const float x1 = k == outs ? r.getRight() - db : outletX (k) - gapHalf;
            if (x1 - x0 > 1.0f)
                g.strokeLine (x0, y, x1, y);
        }
    }
    if (st.box.error)
    {
        g.setStrokeColor (c.error);
        g.setStrokeWidth (hc ? 1.25f : 1.0f);
        const float inner = 2.5f * s;
        g.strokeRect (r.reduced (std::max (inner, cornerDepth (z, r.getHeight()) * 0.6f + inner * 0.5f), inner));
        if (f.nonColor || hc)
        {
            const float badge = 7.0f * s;
            const yup::Rectangle<float> bb (r.getX() - badge - 1.5f * s, r.getY() - badge - 1.5f * s, badge, badge);
            g.setFillColor (c.error);
            g.fillRect (bb);
            g.setFillColor (c.face);
            g.fillRect (bb.getCenterX() - 0.75f * s, bb.getY() + 1.2f * s, 1.5f * s, badge * 0.38f);
            g.fillRect (bb.getCenterX() - 0.75f * s, bb.getBottom() - 2.4f * s, 1.5f * s, 1.4f * s);
        }
    }
    if (st.selected)
    {
        const float o = std::max (2.0f, 2.0f * z + 1.0f), k = 5.0f;
        const float x0 = r.getX() - o, y0 = r.getY() - o, x1 = r.getRight() + o, y1 = r.getBottom() + o;
        yup::Path p;
        p.moveTo (x0, y0 + k); p.lineTo (x0, y0); p.lineTo (x0 + k, y0);
        p.moveTo (x1 - k, y0); p.lineTo (x1, y0); p.lineTo (x1, y0 + k);
        p.moveTo (x1, y1 - k); p.lineTo (x1, y1); p.lineTo (x1 - k, y1);
        p.moveTo (x0 + k, y1); p.lineTo (x0, y1); p.lineTo (x0, y1 - k);
        g.setStrokeColor (c.selection);
        g.setStrokeWidth (1.5f);
        g.setStrokeCap (yup::StrokeCap::Square);
        g.strokePath (p);
        g.setStrokeCap (yup::StrokeCap::Butt);
    }
}

void CutPaperBiome::paintPortsNative (const BiomeFrame& f, const BoxPaintState& st, const BoxPorts& ports) const
{
    auto& g = f.g;
    const auto& c = f.colors;
    const float z = f.zoom, px = 1.0f / std::max (0.5f, f.displayScale);
    const float span = st.bounds.getWidth() - Canvas::portWidth * z, tabH = Canvas::portHeight * z;
    const float hollow = f.highContrast ? 1.25f : std::max (0.75f, std::min (1.0f, tabH * 0.34f));
    const auto cat = paperCategory (st.box);
    const auto fillColour = f.highContrast || f.visuals || cat == PaperCategory::processor ? c.face : yup::Color (biome::paperCategoryFill (cat, theme::mode()));
    const bool notched = lodOf (z) >= 1;
    for (const bool input : { true, false })
    {
        const auto list = input ? ports.inputs : ports.outputs;
        const float pitch = list.size() <= 1 ? Canvas::portWidth * z : span / static_cast<float> (list.size() - 1);
        const float tw = std::max (px, std::min (Canvas::portWidth * z, pitch - px));
        const float half = std::max (px, std::min (3.0f * z, (pitch - px) * 0.5f));
        const float nw = std::max (px, std::min (1.2f * z, tw * 0.2f));
        for (const auto& p : list)
        {
            const float x = p.center.getX();
            if (p.modulation)
            {
                const float cy = input ? p.center.getY() + 1.5f * z : p.center.getY() - 1.5f * z;
                yup::Path d;
                d.moveTo (x, cy - half); d.lineTo (x + half, cy); d.lineTo (x, cy + half); d.lineTo (x - half, cy); d.closeSubPath();
                g.setFillColor (p.connected ? c.mod : c.paper);
                g.fillPath (d);
                if (! p.connected)
                {
                    g.setStrokeColor (c.mod);
                    g.setStrokeWidth (hollow);
                    g.strokePath (d);
                }
                continue;
            }
            const yup::Rectangle<float> tab (x - tw * 0.5f, input ? p.center.getY() : p.center.getY() - tabH, tw, tabH);
            g.setFillColor (p.connected ? c.socket : c.paper);
            g.fillRect (tab);
            if (! p.connected)
            {
                g.setStrokeColor (c.socket);
                g.setStrokeWidth (hollow);
                g.strokeRect (tab.reduced (hollow * 0.5f));
            }
            else if (notched)
            {
                g.setFillColor (fillColour);
                g.fillRect (x - nw * 0.5f, input ? tab.getY() : tab.getBottom() - tabH * 0.5f, nw, tabH * 0.5f);
            }
        }
    }
}

void CutPaperBiome::paintKeyCap (const BiomeFrame& f, const KeyCapState& k) const
{
    // A small paper tab: ink with a paper letter, a clipped upper-right corner
    auto& g = f.g;
    const float d = std::min (3.0f * f.zoom, k.bounds.getWidth() * 0.3f);
    yup::Path p;
    p.moveTo (k.bounds.getX(), k.bounds.getY());
    p.lineTo (k.bounds.getRight() - d, k.bounds.getY());
    p.lineTo (k.bounds.getRight(), k.bounds.getY() + d);
    p.lineTo (k.bounds.getRight(), k.bounds.getBottom());
    p.lineTo (k.bounds.getX(), k.bounds.getBottom());
    p.closeSubPath();
    g.setFillColor (k.key == '?' ? f.colors.selection : f.colors.ink);
    g.fillPath (p);
    g.setFillColor (f.colors.paper);
    g.fillFittedText (yup::String (std::string (1, k.key)), font.withHeight (11.0f * f.zoom), k.bounds, yup::Justification::center);
}

void CutPaperBiome::paintOverlayFeedback (const BiomeFrame& f, const OverlayState& o) const
{
    // The traced cord's ends: small square brackets (two corners each) cut around the slot
    const float s = strokeScale (f.zoom);
    paintOverlay (f, o, font, Canvas::fontHeight, 0.0f, [&] (yup::Point<float> p)
    {
        auto& g = f.g;
        const float h = 4.0f * s, k = 2.5f * s;
        const float x0 = p.getX() - h, x1 = p.getX() + h, y0 = p.getY() - h, y1 = p.getY() + h;
        yup::Path b;
        b.moveTo (x0 + k, y0); b.lineTo (x0, y0); b.lineTo (x0, y1); b.lineTo (x0 + k, y1);
        b.moveTo (x1 - k, y0); b.lineTo (x1, y0); b.lineTo (x1, y1); b.lineTo (x1 - k, y1);
        g.setStrokeColor (f.colors.selection);
        g.setStrokeWidth (1.5f);
        g.setStrokeCap (yup::StrokeCap::Square);
        g.strokePath (b);
        g.setStrokeCap (yup::StrokeCap::Butt);
    });
}

yup::String CutPaperBiome::describe() const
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

void CutPaperBiome::resetStats()
{
    faces->resetStats();
    nativeFaces = 0;
}

} // namespace tubarig
