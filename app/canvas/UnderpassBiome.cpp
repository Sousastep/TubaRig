// SPDX-License-Identifier: GPL-2.0-or-later
#include "UnderpassBiome.h"
#include "BiomePaint.h"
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
void UnderpassBiome::paintCords (const BiomeFrame& f, const CordGeometry& geo, const CordFeedback& fb) const
{
    auto& g = f.g;
    const auto& runs = geo.runs();
    const auto& wires = geo.cords();
    const float z = f.zoom, s = strokeScale (z);
    const float clearance = crossingClearance (z, f.highContrast);
    const float liftedClearance = std::max (clearance, 2.0f);
    // Shade bands where a cable dives under a face; a hard, clean interruption in High Contrast and
    // at overview (it reads sharper there). Behind a face the cable is simply hidden (HC: a 2 px gap).
    const bool shadeZoom = ! f.highContrast && z >= 0.75f;
    const float underPad = f.highContrast ? 2.0f : 0.75f;
    const auto& c = f.colors;

    // audio < control < mod (CordGeometry's order), then whatever is selected, pointed or dropped
    // on; each cord's width and crossing envelope once, for painting and clearance alike
    pass.prepare (geo, fb, s, Widths { audioWidth });
    const std::size_t n = pass.count;

    g.setStrokeCap (yup::StrokeCap::Butt);
    for (const auto i : pass.order)
    {
        const auto& run = runs[i];
        const auto& wire = wires[i];
        const float len = run.length * z;
        if (run.length <= 0.0f || len < 0.5f)
            continue;  // missing box, or both ports in one place
        const auto a = f.project (run.a), b = f.project (run.b);
        const auto u = (b - a) / len;
        const yup::Point<float> normal (-u.getY(), u.getX());

        const bool selected = static_cast<int> (i) == fb.selected, traced = static_cast<int> (i) == fb.traced;
        const bool hovered = contains (fb.hoverCords, i), allowed = hovered && contains (fb.dropCords, i);
        const bool strong = selected || traced || hovered;
        const float width = pass.width[i], env = pass.env[i];
        const auto base = wire.style == Style::mod ? c.mod : (wire.style == Style::audio ? c.audio : c.control);
        const auto colour = hovered ? (allowed ? c.selection : c.error)
                          : selected ? c.selection
                          : (wire.faded && ! traced ? c.faded : base);

        // The latency ticks' footprint (PD's: min (16z, len/2) before the inlet) is kept whole
        const auto ticks = ticksOf (len, z);

        // 1. Where it runs between faces (occlusions only, merged), and the shade bands at each
        //    end that meets a face: three bands over L = min (8s, run / 4), the same ramp diving
        //    in and coming out. Runs under 8 px, lifted cords and HC / overview: no bands.
        hidden.clear();
        const float pad = underPad / len;
        for (const auto& o : run.occlusions)
            hidden.push_back ({ o.enter - pad, o.exit + pad });
        CordGeometry::visibleSegments (hidden, runsUnder);  // merges `hidden` in place
        spans.clear();
        for (const auto r : runsUnder)
        {
            const float r0 = r.enter * len, r1 = r.exit * len, lr = r1 - r0;
            const bool fromFace = r.enter > eps, intoFace = r.exit < 1.0f - eps;
            if (! shadeZoom || strong || lr < 8.0f || ! (fromFace || intoFace))
            {
                spans.push_back ({ r0, r1, 0 });
                continue;
            }
            const float bandL = std::min (8.0f * s, 0.25f * lr), step = bandL / 3.0f;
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

        // 2. Under every cord painted above, the cable is clipped along that cord (a cut parallel
        //    to it); the bands run on through the crossing. Markers keep the old gaps (`visible`) so
        //    they never land on a crossing. Over a lower cord's latency ticks there is no cut: this
        //    cord is cased locally instead.
        casings.clear();
        clip.clear();
        for (const auto& cross : run.crossings)
        {
            if (cross.other >= n || runs[cross.other].length <= 0.0f)
                continue;
            if (pass.rank (geo, cross.other) < pass.rank (geo, i))
            {
                if (! strong && crossesTicks (geo, i, cross, z))
                {
                    const float half = std::min ((0.5f * pass.env[cross.other] + clearance) / std::max (std::abs (cross.sinAngle), 0.25f), 10.0f) / len;
                    casings.push_back ({ cross.t - half, cross.t + half });
                }
                continue;
            }
            if (wire.uncompensated && cross.t >= ticks.lo && cross.t <= ticks.hi)
                continue;  // the cord above is cased over the ticks instead
            const bool upperLifted = pass.lifted[cross.other] != 0;
            const float cutClearance = upperLifted ? liftedClearance : clearance;
            const float half = CordGeometry::halfGap (pass.env[cross.other], env, cutClearance, cross.sinAngle) / len;
            hidden.push_back ({ cross.t - half, cross.t + half });
            addUpperCrossingCutout (f, geo, cross.other, cross.otherT, pass.env[cross.other], env, cutClearance, cross.sinAngle, false, clip.cutouts);
        }
        CordGeometry::visibleSegments (hidden, visible);
        const auto& drawn = runsUnder;  // the strokes: box occlusions only
        if (drawn.empty())
            continue;
        buildCrossingMasks (crossingClipArea (f, geo, i), clip.cutouts, clip.masks);

        {
            const ScopedCrossingClip clipped (g, clip.masks);

            // 3. A lifted cord: a 2 px paper casing first, so it reads above whatever it meets
            if (strong)
            {
                strokes.clear();
                for (const auto v : drawn)
                    addRun (strokes, a, u, v.enter * len, v.exit * len, nullptr, 0);
                g.setStrokeColor (c.paper);
                g.setStrokeWidth (env + 2.0f * liftedClearance);
                g.strokePath (strokes);
            }
            else if (! casings.empty())
            {
                strokes.clear();
                for (const auto k : casings)
                    for (const auto v : drawn)
                        addRun (strokes, a, u, std::max (k.enter, v.enter) * len, std::min (k.exit, v.exit) * len, nullptr, 0);
                g.setStrokeColor (c.paper);
                g.setStrokeWidth (env + 2.0f * clearance);
                g.strokePath (strokes);
            }

            // 4. The cable, one path per shade level, dashes in phase with the outlet across every gap
            float pattern[4];
            const int count = patternOf (wire.style, s, f.nonColor, pattern);
            for (auto& p : levels)
                p.clear();
            std::size_t k = 0;
            for (const auto v : drawn)
            {
                const float v0 = v.enter * len, v1 = v.exit * len;
                while (k < spans.size() && spans[k].to <= v0)
                    ++k;
                for (std::size_t m = k; m < spans.size() && spans[m].from < v1; ++m)
                {
                    const float from = std::max (v0, spans[m].from), to = std::min (v1, spans[m].to);
                    auto& path = levels[static_cast<std::size_t> (spans[m].level)];
                    if (wire.style == Style::doubled)
                    {
                        const auto rail = normal * (1.5f * s);
                        addRun (path, a + rail, u, from, to, nullptr, 0);
                        addRun (path, a - rail, u, from, to, nullptr, 0);
                    }
                    else
                    {
                        addRun (path, a, u, from, to, pattern, count);
                    }
                }
            }
            g.setStrokeWidth (width);
            for (std::size_t level = 0; level < levels.size(); ++level)
            {
                if (levels[level].isEmpty())
                    continue;
                g.setStrokeColor (level == 0 ? colour : mix (colour, c.paper, 1.0f - bandBrightness (3 - static_cast<int> (level))));
                g.strokePath (levels[level]);
            }

            // 5. Plug sleeves, only where the cord really ends on a port (not where it passes under a
            //    face): a brighter, wider solid sleeve along its first and last min (6s, len / 5) px
            const bool atOutlet = drawn.front().enter <= eps, atInlet = drawn.back().exit >= 1.0f - eps;
            if (atOutlet || atInlet)
            {
                const float sleeve = std::min (6.0f * s, 0.2f * len);
                strokes.clear();
                for (const auto v : drawn)
                {
                    const float v0 = v.enter * len, v1 = v.exit * len;
                    if (atOutlet)
                        addRun (strokes, a, u, v0, std::min (v1, sleeve), nullptr, 0);
                    if (atInlet)
                        addRun (strokes, a, u, std::max (v0, len - sleeve), v1, nullptr, 0);
                }
                if (! strokes.isEmpty())
                {
                    g.setStrokeColor (strong ? colour : (wire.style == Style::mod ? c.mod : c.socket));
                    g.setStrokeWidth (env + 1.25f * s);
                    g.strokePath (strokes);
                }
            }
        }

        // Latency compensation off: PD's two ticks across the cord before the inlet
        if (wire.uncompensated)
        {
            g.setStrokeColor (colour);
            g.setStrokeWidth (std::max (1.0f, s));
            for (const float t : { -ticks.gap, ticks.gap })
            {
                const auto centre = b - u * (ticks.back + t);
                g.strokeLine (centre + normal * ticks.half, centre - normal * ticks.half);
            }
        }

        // Faded, without colour: a small hollow marker across long runs
        const float r = 2.5f * s;
        if (wire.faded && ! strong && f.nonColor && len > 120.0f)
            if (const auto at = nearestVisible (visible, len, 0.5f * len, 2.0f * r + 4.0f, r + 2.0f))
            {
                const auto mid = a + u * *at;
                g.setFillColor (c.paper);
                g.fillEllipse (mid.getX() - r, mid.getY() - r, 2.0f * r, 2.0f * r);
                g.setStrokeColor (colour);
                g.setStrokeWidth (1.0f);
                g.strokeEllipse (mid.getX() - r, mid.getY() - r, 2.0f * r, 2.0f * r);
            }

        // A box dragged over it: a check where the drop inserts, a cross where it can't, on the
        // visible stretch nearest the dragged box
        if (hovered)
            if (const auto at = nearestVisible (visible, len, dropTarget (fb, a, u, len), 4.0f, 5.0f * s))
            {
                g.setStrokeColor (colour);
                g.setStrokeWidth (1.5f);
                paintCheck (g, a + u * *at + normal * (7.0f * s), 3.5f * s, allowed);
            }
    }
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
    const float z = f.zoom, s = strokeScale (z);

    // The traced cord's two ends: a bright rim around each socket and a second, outer outline
    if (o.tracedEnds.has_value())
    {
        for (const auto p : { o.tracedEnds->from, o.tracedEnds->to })
        {
            const auto collar = collarOf (p, z, 1.0e6f, 0.0f).enlarged (1.5f);
            g.setStrokeColor (c.selection);
            g.setStrokeWidth (1.5f);
            g.strokeRoundedRect (collar, 2.0f);
            g.setStrokeColor (f.highContrast ? c.focus : c.socket);
            g.setStrokeWidth (1.0f);
            g.strokeRoundedRect (collar.enlarged (2.25f), 3.0f);
        }
    }

    if (o.hoverPort.has_value())
    {
        g.setFillColor (c.selection);
        g.fillRoundedRect (portArea (o.hoverPort->center, o.hoverPort->isInput, z), 1.5f * z);
    }

    if (o.wire.has_value())
    {
        if (o.wireSource.has_value())
        {
            g.setFillColor (c.selection);
            g.fillRoundedRect (portArea (o.wireSource->center, o.wireSource->isInput, z), 1.5f * z);
        }
        g.setStrokeColor (c.ink);
        g.setStrokeWidth (1.25f);
        g.strokeLine (o.wire->from, o.wire->to);
        if (o.wireTarget.has_value())
        {
            const auto area = portArea (o.wireTarget->center, o.wireTarget->isInput, z);
            g.setFillColor (o.validTarget ? c.valid : c.error);
            g.fillRoundedRect (area, 1.5f * z);
            // Not only by colour: a check or a cross beside the port, away from the box
            const float side = o.wireTarget->isInput ? -1.0f : 1.0f;
            g.setStrokeColor (o.validTarget ? c.valid : c.error);
            g.setStrokeWidth (1.5f);
            paintCheck (g, { area.getRight() + 6.0f * s, o.wireTarget->center.getY() + side * 6.0f * s }, 3.5f * s, o.validTarget);
        }
    }

    if (o.rubberBand.has_value())
    {
        const auto r = *o.rubberBand;
        yup::Path p;
        constexpr float on = 4.0f, off = 3.0f;
        const auto edge = [&] (yup::Point<float> a, yup::Point<float> b)
        {
            const float len = a.distanceTo (b);
            if (len > 0.0f)
            {
                const float pattern[] = { on, off };
                addRun (p, a, (b - a) / len, 0.0f, len, pattern, 2);
            }
        };
        edge (r.getTopLeft(), r.getTopRight());
        edge (r.getTopRight(), r.getBottomRight());
        edge (r.getBottomRight(), r.getBottomLeft());
        edge (r.getBottomLeft(), r.getTopLeft());
        g.setStrokeColor (c.selection);
        g.setStrokeWidth (1.0f);
        g.strokePath (p);
    }

    if (o.preview.has_value())
    {
        const auto r = *o.preview;
        const float radius = cornerRadius (z);
        g.setFillColor (c.face);
        g.fillRoundedRect (r, radius);
        g.setStrokeColor (c.faded);
        g.setStrokeWidth (1.0f);
        g.strokeRoundedRect (r.reduced (0.5f), std::max (0.0f, radius - 0.5f));
        if (o.previewLabel != nullptr)
        {
            g.setFillColor (c.detail);
            g.fillFittedText (*o.previewLabel, font.withHeight (Canvas::fontHeight * z), r.reduced (5.0f * z, 0.0f), yup::Justification::centerLeft);
        }
    }
}

yup::String UnderpassBiome::describe() const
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

void UnderpassBiome::resetStats()
{
    faces->resetStats();
    nativeFaces = 0;
}

} // namespace tubarig
