// SPDX-License-Identifier: GPL-2.0-or-later
#include "NightGardenBiome.h"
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

// A bud (night_garden.yui): tip `tip` px out of the edge at edgeY, rounded body `depth` px in.
// `out` is -1 for an inlet (the top edge, tip up), +1 for an outlet.
yup::Path budPath (float x, float edgeY, float out, float half, float z)
{
    const float tip = 1.5f * z, depth = 3.0f * z;
    const auto y = [&] (float inside) { return edgeY - out * inside; };  // inside > 0: into the face
    yup::Path p;
    p.moveTo (x, y (-tip));
    p.quadTo (x + half, y (0.9f * z), x + half, y (-0.3f * z));  // YUP: end first, then control
    p.cubicTo (x + half, y (2.3f * z), x + half * 0.55f, y (depth), x, y (depth));
    p.cubicTo (x - half * 0.55f, y (depth), x - half, y (2.3f * z), x - half, y (0.9f * z));
    p.quadTo (x, y (-tip), x - half, y (-0.3f * z));
    p.closeSubPath();
    return p;
}

yup::Path seedPath (float x, float edgeY, float out, float half, float z)
{
    const auto y = [&] (float inside) { return edgeY - out * inside; };
    yup::Path p;
    p.moveTo (x, y (-1.5f * z));
    p.lineTo (x + half * 0.85f, y (0.75f * z));
    p.lineTo (x, y (3.0f * z));
    p.lineTo (x - half * 0.85f, y (0.75f * z));
    p.closeSubPath();
    return p;
}
} // namespace

NightGardenBiome::NightGardenBiome()
    : faces (YuiStampCache::shared ("night_garden.yui", "NightGardenFace"))
    , font (yup::ApplicationTheme::getGlobalTheme()->getDefaultMonospaceFont())
{
}

yup::ThemePalette NightGardenBiome::paletteFor (const biome::BiomeColors& c, bool dark)
{
    // Keep in step with the list at the top of night_garden.yui
    return DraftingBiome::paletteFor (c, dark);
}

void NightGardenBiome::syncAppearance (const BiomeFrame& f) const
{
    if (faces->getRevision() != biome::appearanceRevision())
        faces->setAppearance (biome::appearanceRevision(), paletteFor (f.colors, theme::mode() != theme::Mode::light));
}

//==============================================================================
void NightGardenBiome::paintSurface (const BiomeFrame& f, const CanvasViewport& view) const
{
    syncAppearance (f);
    auto& g = f.g;
    g.setFillColor (f.colors.paper);
    g.fillAll();

    // A sparse cached tile (192 canvas units) of two tiny ink marks in the grid role, each within
    // 8 x 3 units. Not below 0.8, in High Contrast or on the Visuals canvas.
    const float z = f.zoom;
    if (f.highContrast || f.visuals || z < 0.8f)
        return;
    constexpr float period = 192.0f;
    const float zb = YuiStampCache::bucketFor (z);
    const int kb = YuiStampCache::bucketIndex (z);
    const float scale = YuiStampCache::scaleOf (g);
    const auto colour = f.colors.grid;
    const YuiStampCache::Key key { { YuiStampCache::tileKind, kb, 0, std::lround (scale * 4.0f), static_cast<std::int64_t> (colour.getARGB()) } };
    const auto paintTile = [zb, colour] (yup::Graphics& tg)
    {
        yup::Path p;
        // A curl and a small leaf stroke, kept well inside the tile
        p.moveTo (44.0f * zb, 62.0f * zb);
        p.quadTo (52.0f * zb, 60.0f * zb, 47.0f * zb, 59.0f * zb);
        p.moveTo (134.0f * zb, 144.0f * zb);
        p.quadTo (141.0f * zb, 141.5f * zb, 138.5f * zb, 145.0f * zb);
        tg.setStrokeColor (colour);
        tg.setStrokeWidth (std::max (0.75f, 0.8f * zb));
        tg.setStrokeCap (yup::StrokeCap::Round);
        tg.strokePath (p);
    };
    const auto toCanvas = [&] (float sx, float sy) { return yup::Point<float> ((sx - f.offset.getX()) / z, (sy - f.offset.getY()) / z); };
    const auto lo = toCanvas (view.bounds.getX(), view.bounds.getY());
    const auto hi = toCanvas (view.bounds.getRight(), view.bounds.getBottom());
    const int x0 = static_cast<int> (std::floor (lo.getX() / period)), x1 = static_cast<int> (std::floor (hi.getX() / period));
    const int y0 = static_cast<int> (std::floor (lo.getY() / period)), y1 = static_cast<int> (std::floor (hi.getY() / period));
    for (int ty = y0; ty <= y1; ++ty)
        for (int tx = x0; tx <= x1; ++tx)
        {
            const yup::Rectangle<float> dest (static_cast<float> (tx) * period * z + f.offset.getX(), static_cast<float> (ty) * period * z + f.offset.getY(),
                                              period * z, period * z);
            faces->stampNative (g, key, { period * zb, period * zb }, 0.0f, dest, paintTile);
        }
}

//==============================================================================
void NightGardenBiome::paintCords (const BiomeFrame& f, const CordGeometry& geo, const CordFeedback& fb) const
{
    auto& g = f.g;
    const auto& runs = geo.runs();
    const auto& wires = geo.cords();
    const float z = f.zoom, s = strokeScale (z);
    const float px = 1.0f / std::max (0.5f, f.displayScale);
    const bool glow = ! f.highContrast && ! f.visuals && theme::mode() == theme::Mode::dark;
    const auto& c = f.colors;
    pass.prepare (geo, fb, s, widths);
    const std::size_t n = pass.count;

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

        // Stems stop only at boxes; crossings are clipped along the stem above. Markers keep the
        // crossing gaps (`visible`) so they never land on one.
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

            // Casing (lifted: the whole stem; else only where it crosses latency ticks), butt-ended
            g.setStrokeCap (yup::StrokeCap::Butt);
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

            // Round caps on the visible stem runs
            g.setStrokeCap (yup::StrokeCap::Round);

            // Dark: the traced or selected stem gets one faint wider stroke (16 %, 1.75 px each side)
            if (glow && (selected || traced))
            {
                strokes.clear();
                for (const auto v : drawn)
                    addRun (strokes, a, u, v.enter * len, v.exit * len, nullptr, 0);
                g.setStrokeColor (c.selection.withAlpha (0.16f));
                g.setStrokeWidth (width + 3.5f);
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

            // Tapered flares where the stem really meets a socket: 2.6s at the socket (never wider than
            // the port pitch less a pixel) smoothing to the core over min (9z, 0.22 len); not on short
            // stems, doubled rails, or an end whose first stretch is cut by a box (a crossing clips it)
            const float flare = flareLength (z, len);
            if (wire.style != Style::doubled && len >= 16.0f && flare >= 2.0f)
            {
                flares.clear();
                const auto addFlare = [&] (yup::Point<float> from, yup::Point<float> dir, float pitch)
                {
                    const float baseW = std::max (width, std::min (2.6f * s, pitch * z - px));
                    if (baseW <= width + 0.05f)
                        return;
                    constexpr float ts[] = { 0.0f, 0.33f, 0.67f, 1.0f };
                    yup::Point<float> left[4], right[4];
                    for (int k = 0; k < 4; ++k)
                    {
                        const auto p = from + dir * (ts[k] * flare);
                        const float h = 0.5f * flareWidth (baseW, width, ts[k]);
                        left[k] = p + normal * h;
                        right[k] = p - normal * h;
                    }
                    flares.moveTo (left[0]);
                    for (int k = 1; k < 4; ++k)
                        flares.lineTo (left[k]);
                    for (int k = 3; k >= 0; --k)
                        flares.lineTo (right[k]);
                    flares.closeSubPath();
                };
                if (drawn.front().enter <= eps && drawn.front().exit * len >= flare)
                    addFlare (a, u, pass.ends[i].pitchOut);
                if (drawn.back().exit >= 1.0f - eps && (1.0f - drawn.back().enter) * len >= flare)
                    addFlare (b, u * -1.0f, pass.ends[i].pitchIn);
                if (! flares.isEmpty())
                {
                    g.setFillColor (colour);
                    g.fillPath (flares);
                }
            }
        }

        g.setStrokeCap (yup::StrokeCap::Butt);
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
    g.setStrokeCap (yup::StrokeCap::Butt);
}

//==============================================================================
void NightGardenBiome::paintBox (const BiomeFrame& f, const BoxPaintState& st) const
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
        // Bud tips and auras (1.5z, ~3z), brackets and the error badge (8.5 px up-left)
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

void NightGardenBiome::paintPorts (const BiomeFrame& f, const BoxPaintState& st, const BoxPorts& ports) const
{
    if (! lastStamped)
        paintPortsNative (f, st, ports);
}

// The native copy of night_garden.yui's face (no YUI, no GPU canvas, or more than 30 ports)
void NightGardenBiome::paintFaceNative (const BiomeFrame& f, const BoxPaintState& st) const
{
    auto& g = f.g;
    const auto& c = f.colors;
    const auto r = st.bounds;
    const float z = f.zoom, s = std::max (1.0f, z);
    const bool hc = f.highContrast;
    const float big = cornerBig (z, r.getHeight()), small = cornerSmall (z, r.getHeight());
    const float edgeW = hc ? 1.25f : (st.selected || st.box.error ? 1.5f : 1.0f);
    const auto label = [] (yup::Rectangle<float> b, float tl, float tr, float bl, float br)
    {
        yup::Path p;
        p.addRoundedRectangle (b, tl, tr, bl, br);
        return p;
    };
    g.setFillColor (c.face);
    g.fillPath (label (r, big, small, small, big));
    const float bi = std::max (0.0f, big - edgeW * 0.5f), si = std::max (0.0f, small - edgeW * 0.5f);
    g.setStrokeColor (st.selected ? c.selection : (st.box.error ? c.error : c.outline));
    g.setStrokeWidth (edgeW);
    g.strokePath (label (r.reduced (edgeW * 0.5f), bi, si, si, bi));

    if (lodOf (z) >= 2 && ! f.visuals)
    {
        const float w = r.getRight(), h = r.getBottom();
        yup::Path vein;
        vein.moveTo (w - 2.0f * z, h - 11.0f * z);
        vein.quadTo (w - 3.4f * z, h - 4.2f * z, w - 1.4f * z, h - 6.5f * z);
        g.setStrokeColor (hc ? c.detail : mix (c.face, c.outline, 0.6f));
        g.setStrokeWidth (0.75f);
        g.setStrokeCap (yup::StrokeCap::Round);
        g.strokePath (vein);
        g.setStrokeCap (yup::StrokeCap::Butt);
    }
    if (st.box.error)
    {
        const float inner = 2.5f * s, ri = std::max (0.0f, big - inner);
        g.setStrokeColor (c.error);
        g.setStrokeWidth (hc ? 1.25f : 1.0f);
        g.strokePath (label (r.reduced (inner), ri, 0.0f, 0.0f, ri));
        if (f.nonColor || hc)
        {
            const float badge = 7.0f * s;
            const yup::Rectangle<float> bb (r.getX() - badge - 1.5f * s, r.getY() - badge - 1.5f * s, badge, badge);
            g.setFillColor (c.error);
            g.fillRoundedRect (bb, 2.0f * s);
            g.setFillColor (c.face);
            g.fillRect (bb.getCenterX() - 0.75f * s, bb.getY() + 1.2f * s, 1.5f * s, badge * 0.38f);
            g.fillRect (bb.getCenterX() - 0.75f * s, bb.getBottom() - 2.4f * s, 1.5f * s, 1.4f * s);
        }
    }
    if (st.selected)
    {
        const float o = std::max (2.0f, 1.5f * z + 1.0f), k = 5.0f;
        const float x0 = r.getX() - o, y0 = r.getY() - o, x1 = r.getRight() + o, y1 = r.getBottom() + o;
        yup::Path p;
        p.moveTo (x0, y0 + k); p.lineTo (x0, y0); p.lineTo (x0 + k, y0);
        p.moveTo (x1 - k, y0); p.lineTo (x1, y0); p.lineTo (x1, y0 + k);
        p.moveTo (x1, y1 - k); p.lineTo (x1, y1); p.lineTo (x1 - k, y1);
        p.moveTo (x0 + k, y1); p.lineTo (x0, y1); p.lineTo (x0, y1 - k);
        g.setStrokeColor (c.selection);
        g.setStrokeWidth (1.5f);
        g.setStrokeCap (yup::StrokeCap::Round);
        g.strokePath (p);
        g.setStrokeCap (yup::StrokeCap::Butt);
    }
}

void NightGardenBiome::paintPortsNative (const BiomeFrame& f, const BoxPaintState& st, const BoxPorts& ports) const
{
    auto& g = f.g;
    const auto& c = f.colors;
    const float z = f.zoom, px = 1.0f / std::max (0.5f, f.displayScale);
    const float span = st.bounds.getWidth() - Canvas::portWidth * z;
    const float rimW = f.highContrast ? 1.25f : std::max (0.75f, std::min (1.0f, z * 0.9f));
    const bool aura = ! f.highContrast && ! f.visuals && theme::mode() == theme::Mode::dark && lodOf (z) >= 1;
    for (const bool input : { true, false })
    {
        const auto list = input ? ports.inputs : ports.outputs;
        const float pitch = list.size() <= 1 ? Canvas::portWidth * z : span / static_cast<float> (list.size() - 1);
        const float half = 0.5f * std::max (px, std::min (6.0f * z, pitch - px));
        const float out = input ? -1.0f : 1.0f;
        for (const auto& p : list)
        {
            const auto pigment = p.modulation ? c.mod : c.socket;
            if (aura && p.connected)
            {
                const float rr = half + 1.4f * z, cy = p.center.getY() - out * 0.6f * z;
                g.setFillColor (pigment.withAlpha (0.12f));
                g.fillEllipse (p.center.getX() - rr, cy - rr, 2.0f * rr, 2.0f * rr);
            }
            const auto shape = p.modulation ? seedPath (p.center.getX(), p.center.getY(), out, half, z)
                                            : budPath (p.center.getX(), p.center.getY(), out, half, z);
            g.setFillColor (p.connected ? pigment : c.face);
            g.fillPath (shape);
            g.setStrokeColor (pigment);
            g.setStrokeWidth (rimW);
            g.strokePath (shape);
        }
    }
}

void NightGardenBiome::paintKeyCap (const BiomeFrame& f, const KeyCapState& k) const
{
    // A small seed-pod label: the face's asymmetric corners in ink, a paper letter
    auto& g = f.g;
    const float big = std::min (3.0f * f.zoom, k.bounds.getHeight() * 0.5f), small = std::min (f.zoom, k.bounds.getHeight() * 0.5f);
    yup::Path p;
    p.addRoundedRectangle (k.bounds, big, small, small, big);
    g.setFillColor (k.key == '?' ? f.colors.selection : f.colors.ink);
    g.fillPath (p);
    g.setFillColor (f.colors.paper);
    g.fillFittedText (yup::String (std::string (1, k.key)), font.withHeight (11.0f * f.zoom), k.bounds, yup::Justification::center);
}

void NightGardenBiome::paintOverlayFeedback (const BiomeFrame& f, const OverlayState& o) const
{
    // The traced stem's ends: an open ring around each bud
    const float s = strokeScale (f.zoom);
    paintOverlay (f, o, font, Canvas::fontHeight, 1.5f * f.zoom, [&] (yup::Point<float> p)
    {
        const float rr = 4.5f * s;
        f.g.setStrokeColor (f.colors.selection);
        f.g.setStrokeWidth (1.5f);
        f.g.strokeEllipse (p.getX() - rr, p.getY() - rr, 2.0f * rr, 2.0f * rr);
    });
}

yup::String NightGardenBiome::describe() const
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

void NightGardenBiome::resetStats()
{
    faces->resetStats();
    nativeFaces = 0;
}

} // namespace tubarig
