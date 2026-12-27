// SPDX-License-Identifier: GPL-2.0-or-later
#include "DraftingBiome.h"
#include "Canvas.h"
#include "app/ui/Theme.h"

#include <algorithm>
#include <cmath>

namespace tubarig
{

namespace
{
using Style = CordGeometry::Style;
using Interval = CordGeometry::Interval;

yup::Color mix (yup::Color a, yup::Color b, float t)
{
    const auto ch = [t] (std::uint32_t x, std::uint32_t y, int shift)
    {
        const float u = static_cast<float> ((x >> shift) & 0xffu), v = static_cast<float> ((y >> shift) & 0xffu);
        return static_cast<std::uint32_t> (std::lround (u + (v - u) * t)) << shift;
    };
    const auto x = a.getARGB(), y = b.getARGB();
    return yup::Color (0xff000000u | ch (x, y, 16) | ch (x, y, 8) | ch (x, y, 0));
}

int maskOf (std::span<const BoxPorts::Port> ports, bool connected)
{
    int mask = 0;
    for (std::size_t i = 0; i < ports.size() && i < 30; ++i)
        if (connected ? ports[i].connected : ports[i].modulation)
            mask |= 1 << i;
    return mask;
}

bool contains (std::span<const int> v, std::size_t i)
{
    return std::find (v.begin(), v.end(), static_cast<int> (i)) != v.end();
}

float cordWidth (Style style, float s)
{
    switch (style)
    {
        case Style::audio: return 2.0f * s;
        case Style::dotted: return 1.15f * s;
        case Style::mod: return 1.25f * s;
        case Style::control:
        case Style::dashed:
        case Style::doubled: return 1.0f * s;
    }
    return s;
}

// The full width a crossing has to clear (both rails of a doubled cord)
float envelope (Style style, float s) { return style == Style::doubled ? 3.0f * s + cordWidth (style, s) : cordWidth (style, s); }

// On/off lengths in screen px from the outlet; 0 entries: solid
int patternOf (Style style, float s, bool nonColor, float* out)
{
    switch (style)
    {
        case Style::dotted: out[0] = 2.0f * s; out[1] = 3.0f * s; return 2;
        case Style::dashed: out[0] = 6.0f * s; out[1] = 4.0f * s; return 2;
        case Style::mod:
            if (! nonColor)
                return 0;
            out[0] = 8.0f * s; out[1] = 3.0f * s; out[2] = 2.0f * s; out[3] = 3.0f * s;
            return 4;
        case Style::audio:
        case Style::control:
        case Style::doubled: return 0;
    }
    return 0;
}

// Adds [from, to] (px along the cord from its outlet `a`) to the path, dashed in phase with the outlet
void addRun (yup::Path& p, yup::Point<float> a, yup::Point<float> u, float from, float to, const float* pattern, int n)
{
    if (to <= from)
        return;
    if (n == 0)
    {
        p.moveTo (a + u * from);
        p.lineTo (a + u * to);
        return;
    }
    float period = 0.0f;
    for (int k = 0; k < n; ++k)
        period += pattern[k];
    float m = std::fmod (from, period);
    int k = 0;
    while (m >= pattern[k])
    {
        m -= pattern[k];
        k = (k + 1) % n;
    }
    for (float pos = from; pos < to;)
    {
        const float end = std::min (to, pos + pattern[k] - m);
        if (k % 2 == 0)
        {
            p.moveTo (a + u * pos);
            p.lineTo (a + u * end);
        }
        pos = end;
        m = 0.0f;
        k = (k + 1) % n;
    }
}

bool visibleAt (const std::vector<Interval>& visible, float t)
{
    return std::any_of (visible.begin(), visible.end(), [t] (Interval v) { return t >= v.enter && t <= v.exit; });
}

void paintCheck (yup::Graphics& g, yup::Point<float> c, float size, bool ok)
{
    yup::Path p;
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
    g.strokePath (p);
}

// A port's highlight area: PD's, squared (inlets hang into the box from its top edge, outlets up from its bottom)
yup::Rectangle<float> portArea (yup::Point<float> c, bool isInput, float z)
{
    const float w = (Canvas::portWidth + 4.0f) * z, h = (Canvas::portHeight + 3.0f) * z;
    const float y = isInput ? c.getY() - 1.5f * z : c.getY() - h + 1.5f * z;
    return { c.getX() - w * 0.5f, y, w, h };
}
} // namespace

std::unique_ptr<CanvasBiome> createCanvasBiome (biome::Id id)
{
    if (id == biome::Id::drafting)
        return std::make_unique<DraftingBiome>();
    return nullptr;  // PD, or not built yet
}

DraftingBiome::DraftingBiome()
    : faces (YuiStampCache::shared ("drafting.yui", "DraftingFace"))
    , font (yup::ApplicationTheme::getGlobalTheme()->getDefaultMonospaceFont())
{
}

yup::ThemePalette DraftingBiome::paletteFor (const biome::BiomeColors& c, bool dark)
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
    // Keep in step with the list at the top of drafting.yui (a misspelt name reads transparent)
    p.setCustomColor ("paper", c.paper);
    p.setCustomColor ("face", c.face);
    p.setCustomColor ("ink", c.ink);
    p.setCustomColor ("detail", c.detail);
    p.setCustomColor ("edge", c.outline);
    p.setCustomColor ("selection", c.selection);
    p.setCustomColor ("focus", c.focus);
    p.setCustomColor ("error", c.error);
    p.setCustomColor ("mod", c.mod);
    p.setCustomColor ("socket", c.socket);
    p.setCustomColor ("recess", c.recess);
    p.setCustomColor ("valid", c.valid);
    return p;
}

void DraftingBiome::syncAppearance (const BiomeFrame& f) const
{
    if (faces->getRevision() != biome::appearanceRevision())
        faces->setAppearance (biome::appearanceRevision(), paletteFor (f.colors, theme::mode() != theme::Mode::light));
}

//==============================================================================
void DraftingBiome::paintSurface (const BiomeFrame& f, const CanvasViewport& view) const
{
    syncAppearance (f);
    auto& g = f.g;
    g.setFillColor (f.colors.paper);
    g.fillAll();

    // Registration crosses every 40 canvas units, every 4th larger. None in High Contrast, below
    // 0.6 or in the Visuals overview; no minor ones below 0.8 (nor in Visuals, kept quiet there)
    const float z = f.zoom;
    if (f.highContrast || z < 0.6f || (f.visuals && z < 0.75f))
        return;
    const bool minor = z >= 0.8f && ! f.visuals;

    // Drawn as cached tiles of 4 x 4 crosses (160 units), offset so no cross meets a tile edge
    constexpr float period = 160.0f, step = 40.0f, inset = 20.0f;
    const float zb = YuiStampCache::bucketFor (z);
    const int kb = YuiStampCache::bucketIndex (z);
    const float scale = YuiStampCache::scaleOf (g);
    const auto colour = mix (f.colors.grid, f.colors.detail, 0.35f);
    const YuiStampCache::Key key { { 2, kb, minor ? 1 : 0, std::lround (scale * 4.0f), static_cast<std::int64_t> (colour.getARGB()) } };

    const auto toCanvas = [&] (float sx, float sy) { return yup::Point<float> ((sx - f.offset.getX()) / z, (sy - f.offset.getY()) / z); };
    const auto lo = toCanvas (view.bounds.getX(), view.bounds.getY());
    const auto hi = toCanvas (view.bounds.getRight(), view.bounds.getBottom());
    const int x0 = static_cast<int> (std::floor ((lo.getX() + inset) / period)), x1 = static_cast<int> (std::floor ((hi.getX() + inset) / period));
    const int y0 = static_cast<int> (std::floor ((lo.getY() + inset) / period)), y1 = static_cast<int> (std::floor ((hi.getY() + inset) / period));
    const auto paintTile = [zb, minor, colour] (yup::Graphics& tg)
    {
        tg.setStrokeColor (colour);
        tg.setStrokeWidth (0.75f);
        yup::Path p;
        for (int i = 0; i < 4; ++i)
            for (int j = 0; j < 4; ++j)
            {
                const bool major = i == 0 && j == 0;
                if (! major && ! minor)
                    continue;
                const float cx = (inset + step * static_cast<float> (i)) * zb, cy = (inset + step * static_cast<float> (j)) * zb;
                const float arm = major ? 3.0f : 1.5f;
                p.moveTo (cx - arm, cy);
                p.lineTo (cx + arm, cy);
                p.moveTo (cx, cy - arm);
                p.lineTo (cx, cy + arm);
            }
        tg.strokePath (p);
    };
    for (int ty = y0; ty <= y1; ++ty)
        for (int tx = x0; tx <= x1; ++tx)
        {
            const float cx = static_cast<float> (tx) * period - inset, cy = static_cast<float> (ty) * period - inset;
            const yup::Rectangle<float> dest (cx * z + f.offset.getX(), cy * z + f.offset.getY(), period * z, period * z);
            faces->stampNative (g, key, { period * zb, period * zb }, 0.0f, dest, paintTile);
        }
}

//==============================================================================
void DraftingBiome::paintCords (const BiomeFrame& f, const CordGeometry& geo, const CordFeedback& fb) const
{
    auto& g = f.g;
    const auto& runs = geo.runs();
    const auto& wires = geo.cords();
    const std::size_t n = std::min (runs.size(), wires.size());
    const float z = f.zoom, s = strokeScale (z);
    const float clearance = crossingClearance (z, f.highContrast);
    const auto& c = f.colors;

    // audio < control < mod (CordGeometry's order), then whatever is selected, pointed or dropped on
    lifted.assign (n, 0);
    for (std::size_t i = 0; i < n; ++i)
        lifted[i] = static_cast<int> (i) == fb.selected || static_cast<int> (i) == fb.traced || contains (fb.hoverCords, i) ? 1 : 0;
    paintOrder.clear();
    for (const auto i : geo.order())
        if (i < n && lifted[i] == 0)
            paintOrder.push_back (i);
    for (const auto i : geo.order())
        if (i < n && lifted[i] != 0)
            paintOrder.push_back (i);
    const auto rank = [&] (std::size_t i) { return runs[i].rank + (lifted[i] != 0 ? n : 0); };

    g.setStrokeCap (yup::StrokeCap::Butt);
    for (const auto i : paintOrder)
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
        const float width = cordWidth (wire.style, s) + (selected || traced ? 0.75f : 0.0f) + (hovered ? 1.0f : 0.0f);
        const float env = envelope (wire.style, s) + (width - cordWidth (wire.style, s));
        const auto base = wire.style == Style::mod ? c.mod : (wire.style == Style::audio ? c.audio : c.control);
        const auto colour = hovered ? (allowed ? c.selection : c.error)
                          : selected ? c.selection
                          : (wire.faded && ! traced ? c.faded : base);

        // The latency ticks' footprint (PD's: min (16z, len/2) before the inlet) is kept whole
        const float back = std::min (16.0f * z, 0.5f * len), tickHalf = 5.0f * z, tickGap = 2.5f * z;
        const float tickLo = 1.0f - (back + tickGap + tickHalf) / len, tickHi = 1.0f - (back - tickGap - tickHalf) / len;

        // Gaps: behind unrelated boxes (1.5 px either side), and under every cord painted above
        hidden.clear();
        const float pad = 1.5f / len;
        for (const auto& o : run.occlusions)
            hidden.push_back ({ o.enter - pad, o.exit + pad });
        for (const auto& cross : run.crossings)
        {
            if (cross.other >= n || rank (cross.other) <= rank (i) || runs[cross.other].length <= 0.0f)
                continue;
            if (wire.uncompensated && cross.t >= tickLo && cross.t <= tickHi)
                continue;  // the cord above is cased over it instead
            const auto& other = wires[cross.other];
            const float upper = envelope (other.style, s) + (lifted[cross.other] != 0 ? 0.75f : 0.0f);
            const float half = CordGeometry::halfGap (upper, env, clearance, cross.sinAngle) / len;
            hidden.push_back ({ cross.t - half, cross.t + half });
        }
        CordGeometry::visibleSegments (hidden, visible);
        if (visible.empty())
            continue;

        // A lifted cord gets a paper casing first, so it reads above whatever it meets
        if (strong)
        {
            strokes.clear();
            for (const auto v : visible)
                addRun (strokes, a, u, v.enter * len, v.exit * len, nullptr, 0);
            g.setStrokeColor (c.paper);
            g.setStrokeWidth (env + 2.0f * clearance);
            g.strokePath (strokes);
        }

        float pattern[4];
        const int count = patternOf (wire.style, s, f.nonColor, pattern);
        strokes.clear();
        for (const auto v : visible)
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

        // Terminal stems, only where the cord really ends on a port: 3z wide, up to 4z out
        const float stem = std::min (4.0f * z, 0.25f * len);
        g.setStrokeColor (strong ? colour : c.socket);
        g.setStrokeWidth (std::max (width, 3.0f * z));
        if (visible.front().enter <= 1.0e-4f)
            g.strokeLine (a, a + u * stem);
        if (visible.back().exit >= 1.0f - 1.0e-4f)
            g.strokeLine (b - u * stem, b);

        // Latency compensation off: PD's two ticks across the cord before the inlet
        if (wire.uncompensated)
        {
            g.setStrokeColor (colour);
            g.setStrokeWidth (std::max (1.0f, s));
            for (const float k : { -tickGap, tickGap })
            {
                const auto centre = b - u * (back + k);
                g.strokeLine (centre + normal * tickHalf, centre - normal * tickHalf);
            }
        }

        // Faded, without colour: a small hollow marker across long runs
        if (wire.faded && ! strong && f.nonColor && len > 120.0f && visibleAt (visible, 0.5f))
        {
            const auto m = a + u * (0.5f * len);
            const float r = 2.5f * s;
            g.setFillColor (c.paper);
            g.fillEllipse (m.getX() - r, m.getY() - r, 2.0f * r, 2.0f * r);
            g.setStrokeColor (colour);
            g.setStrokeWidth (1.0f);
            g.strokeEllipse (m.getX() - r, m.getY() - r, 2.0f * r, 2.0f * r);
        }

        // A box dragged over it: a check where the drop inserts, a cross where it can't
        if (hovered && visibleAt (visible, 0.5f))
        {
            const auto m = a + u * (0.5f * len) + normal * (7.0f * s);
            g.setStrokeColor (colour);
            g.setStrokeWidth (1.5f);
            paintCheck (g, m, 3.5f * s, allowed);
        }
    }
}

//==============================================================================
void DraftingBiome::paintBox (const BiomeFrame& f, const BoxPaintState& st) const
{
    lastStamped = false;
    if (st.ports != nullptr && faces->isReady())
    {
        const float z = f.zoom, zb = YuiStampCache::bucketFor (z);
        const int kb = YuiStampCache::bucketIndex (z);
        const float scale = YuiStampCache::scaleOf (f.g);
        const float canvasW = st.bounds.getWidth() / z, canvasH = st.bounds.getHeight() / z;
        const int connIn = maskOf (st.ports->inputs, true), connOut = maskOf (st.ports->outputs, true);
        const int modIn = maskOf (st.ports->inputs, false), modOut = maskOf (st.ports->outputs, false);
        const int flags = (st.selected ? 1 : 0) | (st.box.error ? 2 : 0);
        const YuiStampCache::Key key { { 1, std::lround (canvasW * 4.0f), std::lround (canvasH * 4.0f), st.box.numInputs, st.box.numOutputs,
                                         modIn, modOut, connIn, connOut, flags, kb, std::lround (scale * 4.0f) } };
        const float margin = std::ceil (12.0f * std::max (1.0f, zb));
        lastStamped = faces->stamp (f.g, key, { canvasW * zb, canvasH * zb }, margin, st.bounds, [&] (yup::Component& c)
        {
            c.setProperty ("z", zb);
            c.setProperty ("px", 1.0f / std::max (0.5f, scale));
            c.setProperty ("selected", st.selected);
            c.setProperty ("error", st.box.error);
            c.setProperty ("highContrast", f.highContrast);
            c.setProperty ("nonColor", f.nonColor);
            c.setProperty ("numInputs", st.box.numInputs);
            c.setProperty ("numOutputs", st.box.numOutputs);
            c.setProperty ("modInMask", modIn);
            c.setProperty ("modOutMask", modOut);
            c.setProperty ("connInMask", connIn);
            c.setProperty ("connOutMask", connOut);
        });
    }
    if (! lastStamped)
    {
        ++nativeFaces;
        paintFaceNative (f, st);
    }
}

void DraftingBiome::paintPorts (const BiomeFrame& f, const BoxPaintState& st, const BoxPorts& ports) const
{
    if (! lastStamped)
        paintPortsNative (f, st, ports);
}

// The native copy of drafting.yui's face (used when YUI can't load or there is no GPU canvas)
void DraftingBiome::paintFaceNative (const BiomeFrame& f, const BoxPaintState& st) const
{
    auto& g = f.g;
    const auto& c = f.colors;
    const auto r = st.bounds;
    const float s = std::max (1.0f, f.zoom);
    const float lineW = f.highContrast ? 1.25f : 1.0f;
    const float edgeW = st.selected || st.box.error ? 1.5f : lineW;
    g.setFillColor (c.face);
    g.fillRect (r);
    g.setStrokeColor (st.selected ? c.selection : (st.box.error ? c.error : c.outline));
    g.setStrokeWidth (edgeW);
    g.strokeRect (r.reduced (edgeW * 0.5f));
    if (! f.highContrast && f.zoom >= 0.75f)
    {
        const float m = 2.5f * s, arm = 3.0f * s;
        yup::Path p;
        p.moveTo (r.getX() + m, r.getY() + m + arm);
        p.lineTo (r.getX() + m, r.getY() + m);
        p.lineTo (r.getX() + m + arm, r.getY() + m);
        p.moveTo (r.getRight() - m - arm, r.getBottom() - m);
        p.lineTo (r.getRight() - m, r.getBottom() - m);
        p.lineTo (r.getRight() - m, r.getBottom() - m - arm);
        g.setStrokeColor (c.detail);
        g.setStrokeWidth (0.75f);
        g.strokePath (p);
    }
    if (st.box.error)
    {
        g.setStrokeColor (c.error);
        g.setStrokeWidth (1.0f);
        g.strokeRect (r.reduced (2.5f * s));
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
        const float o = 2.0f, k = 5.0f;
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

void DraftingBiome::paintPortsNative (const BiomeFrame& f, const BoxPaintState& st, const BoxPorts& ports) const
{
    auto& g = f.g;
    const auto& c = f.colors;
    const float z = f.zoom, px = 1.0f / std::max (0.5f, f.displayScale);
    const float span = st.bounds.getWidth() - Canvas::portWidth * z, tabH = Canvas::portHeight * z;
    const float hollow = std::max (0.75f, std::min (1.0f, tabH * 0.34f));
    for (const bool input : { true, false })
    {
        const auto list = input ? ports.inputs : ports.outputs;
        const float pitch = list.size() <= 1 ? Canvas::portWidth * z : span / static_cast<float> (list.size() - 1);
        const float tw = std::max (px, std::min (Canvas::portWidth * z, pitch - px));
        const float half = std::max (px, std::min (3.0f * z, (pitch - px) * 0.5f));
        for (const auto& p : list)
        {
            const float x = p.center.getX();
            if (p.modulation)
            {
                const float cy = input ? p.center.getY() + 1.5f * z : p.center.getY() - 1.5f * z;
                const auto diamond = [&] (float h)
                {
                    yup::Path d;
                    d.moveTo (x, cy - h); d.lineTo (x + h, cy); d.lineTo (x, cy + h); d.lineTo (x - h, cy); d.closeSubPath();
                    return d;
                };
                g.setFillColor (c.mod);
                g.fillPath (diamond (half));
                if (! p.connected)
                {
                    g.setFillColor (c.face);
                    g.fillPath (diamond (half * 0.45f));
                }
                continue;
            }
            const yup::Rectangle<float> tab (x - tw * 0.5f, input ? p.center.getY() : p.center.getY() - tabH, tw, tabH);
            g.setFillColor (p.connected ? c.socket : c.face);
            g.fillRect (tab);
            if (! p.connected)
            {
                g.setStrokeColor (c.socket);
                g.setStrokeWidth (hollow);
                g.strokeRect (tab.reduced (hollow * 0.5f));
            }
        }
    }
}

void DraftingBiome::paintKeyCap (const BiomeFrame& f, const KeyCapState& k) const
{
    // Square, as the terminals: ink with a paper letter, the selection colour while choosing
    auto& g = f.g;
    g.setFillColor (k.key == '?' ? f.colors.selection : f.colors.ink);
    g.fillRect (k.bounds);
    g.setFillColor (f.colors.paper);
    g.fillFittedText (yup::String (std::string (1, k.key)), font.withHeight (11.0f * f.zoom), k.bounds, yup::Justification::center);
}

void DraftingBiome::paintOverlayFeedback (const BiomeFrame& f, const OverlayState& o) const
{
    auto& g = f.g;
    const auto& c = f.colors;
    const float z = f.zoom, s = strokeScale (z);

    // The traced cord's two ends: open squares on its ports
    if (o.tracedEnds.has_value())
    {
        const float h = 3.5f * s;
        g.setStrokeColor (c.selection);
        g.setStrokeWidth (1.5f);
        for (const auto p : { o.tracedEnds->from, o.tracedEnds->to })
            g.strokeRect (p.getX() - h, p.getY() - h, 2.0f * h, 2.0f * h);
    }

    if (o.hoverPort.has_value())
    {
        g.setFillColor (c.selection);
        g.fillRect (portArea (o.hoverPort->center, o.hoverPort->isInput, z));
    }

    if (o.wire.has_value())
    {
        if (o.wireSource.has_value())
        {
            g.setFillColor (c.selection);
            g.fillRect (portArea (o.wireSource->center, o.wireSource->isInput, z));
        }
        g.setStrokeColor (c.ink);
        g.setStrokeWidth (1.25f);
        g.strokeLine (o.wire->from, o.wire->to);
        if (o.wireTarget.has_value())
        {
            const auto area = portArea (o.wireTarget->center, o.wireTarget->isInput, z);
            g.setFillColor (o.validTarget ? c.valid : c.error);
            g.fillRect (area);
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
        g.setFillColor (c.face);
        g.fillRect (r);
        g.setStrokeColor (c.faded);
        g.setStrokeWidth (1.0f);
        g.strokeRect (r.reduced (0.5f));
        if (o.previewLabel != nullptr)
        {
            g.setFillColor (c.detail);
            g.fillFittedText (*o.previewLabel, font.withHeight (Canvas::fontHeight * z), r.reduced (5.0f * z, 0.0f), yup::Justification::centerLeft);
        }
    }
}

yup::String DraftingBiome::describe() const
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

void DraftingBiome::resetStats()
{
    faces->resetStats();
    nativeFaces = 0;
}

} // namespace tubarig
