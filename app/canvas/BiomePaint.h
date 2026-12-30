// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

// Small painting helpers shared by the non-PD canvas biomes (Drafting, Underpass, ...): opaque
// colour mixing, port masks for stamp keys, cord families' widths and dash patterns, dashing in
// phase with the outlet, the check / cross drop marker and a port's highlight area.

#include "app/canvas/CanvasBiome.h"
#include "app/canvas/RouteCurve.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <tuple>
#include <vector>

namespace tubarig::biomepaint
{
using Style = CordGeometry::Style;
using Interval = CordGeometry::Interval;

/** Opaque mix of a toward b by t (alpha ignored: biome colours are opaque). */
inline yup::Color mix (yup::Color a, yup::Color b, float t)
{
    const auto ch = [t] (std::uint32_t x, std::uint32_t y, int shift)
    {
        const float u = static_cast<float> ((x >> shift) & 0xffu), v = static_cast<float> ((y >> shift) & 0xffu);
        return static_cast<std::uint32_t> (std::lround (u + (v - u) * t)) << shift;
    };
    const auto x = a.getARGB(), y = b.getARGB();
    return yup::Color (0xff000000u | ch (x, y, 16) | ch (x, y, 8) | ch (x, y, 0));
}

/** How many ports a stamp's bit masks can describe. A box with more inlets or outlets than this
    is painted natively (masksFit), never stamped with its extra ports drawn empty. */
inline constexpr std::size_t maskCapacity = 30;

/** Bit i: port i is connected (or, with connected false, a modulation port). First 30 ports:
    check masksFit first. */
inline int maskOf (std::span<const BoxPorts::Port> ports, bool connected)
{
    int mask = 0;
    for (std::size_t i = 0; i < ports.size() && i < maskCapacity; ++i)
        if (connected ? ports[i].connected : ports[i].modulation)
            mask |= 1 << i;
    return mask;
}

inline bool masksFit (const BoxPorts& ports) noexcept
{
    return ports.inputs.size() <= maskCapacity && ports.outputs.size() <= maskCapacity;
}

inline bool contains (std::span<const int> v, std::size_t i)
{
    return std::find (v.begin(), v.end(), static_cast<int> (i)) != v.end();
}

/** A biome's cord widths per family, in units of the stroke scale s (doubled: per rail). */
struct Widths
{
    float audio = 2.0f, control = 1.0f, mod = 1.25f, doubled = 1.0f, dotted = 1.15f;
};

inline float cordWidth (Style style, float s, const Widths& w)
{
    switch (style)
    {
        case Style::audio: return w.audio * s;
        case Style::dotted: return w.dotted * s;
        case Style::mod: return w.mod * s;
        case Style::control:
        case Style::dashed: return w.control * s;
        case Style::doubled: return w.doubled * s;
    }
    return s;
}

/** The full width a crossing has to clear: both rails of a doubled cord (centres ±1.5s). */
inline float envelope (Style style, float s, const Widths& w)
{
    const float cw = cordWidth (style, s, w);
    return style == Style::doubled ? 3.0f * s + cw : cw;
}

/** Drafting's family widths in screen px for stroke scale s; audio is `audioWidth` s. */
inline float cordWidth (Style style, float s, float audioWidth = 2.0f)
{
    switch (style)
    {
        case Style::audio: return audioWidth * s;
        case Style::dotted: return 1.15f * s;
        case Style::mod: return 1.25f * s;
        case Style::control:
        case Style::dashed:
        case Style::doubled: return 1.0f * s;
    }
    return s;
}

/** The full width a crossing has to clear (both rails of a doubled cord, centres ±1.5s). */
inline float envelope (Style style, float s, float audioWidth = 2.0f)
{
    const float w = cordWidth (style, s, audioWidth);
    return style == Style::doubled ? 3.0f * s + w : w;
}

/** On/off lengths in screen px from the outlet; 0 entries: solid. */
inline int patternOf (Style style, float s, bool nonColor, float* out)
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

/** Adds [from, to] (px along the cord from its outlet `a`, unit direction u) to the path, dashed
    in phase with the outlet. */
inline void addRun (yup::Path& p, yup::Point<float> a, yup::Point<float> u, float from, float to, const float* pattern, int n)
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

/** The point (px from the outlet) nearest `target` inside a visible interval at least `minLen` px
    long, kept `margin` px in from its ends (an interval too short for the margin offers its
    middle). None if no interval is long enough. Markers that must not vanish behind a box. */
inline std::optional<float> nearestVisible (const std::vector<Interval>& visible, float len, float target, float minLen, float margin)
{
    std::optional<float> best;
    float bestDist = 0.0f;
    for (const auto v : visible)
    {
        const float lo = v.enter * len, hi = v.exit * len;
        if (hi - lo < minLen)
            continue;
        const float a = lo + margin, b = hi - margin;
        const float at = a <= b ? std::clamp (target, a, b) : 0.5f * (lo + hi);
        const float d = std::abs (at - target);
        if (! best.has_value() || d < bestDist)
        {
            best = at;
            bestDist = d;
        }
    }
    return best;
}

/** Where along a cord (px from the outlet `a`, unit direction u, length len) the drop marker aims:
    the dragged box's centre projected onto it, or the middle without one. */
inline float dropTarget (const CordFeedback& fb, yup::Point<float> a, yup::Point<float> u, float len)
{
    if (! fb.dropBox.has_value())
        return 0.5f * len;
    const auto d = fb.dropBox->getCenter() - a;
    return std::clamp (d.getX() * u.getX() + d.getY() * u.getY(), 0.0f, len);
}

/** PD's latency ticks: their footprint before the inlet in normalized t, for a cord len px long. */
struct Ticks
{
    float back, half, gap, lo, hi;
};
inline Ticks ticksOf (float len, float z)
{
    const float back = std::min (16.0f * z, 0.5f * len), half = 5.0f * z, gap = 2.5f * z;
    return { back, half, gap, 1.0f - (back + gap + half) / len, 1.0f - (back - gap - half) / len };
}

/** True when cord `upper`'s crossing `cross` lands inside the lower cord's latency ticks: the lower
    cord keeps no gap there (the ticks stay whole), so the upper one needs a local paper casing. */
inline bool crossesTicks (const CordGeometry& geo, std::size_t upper, const CordGeometry::Crossing& cross, float z)
{
    const auto& runs = geo.runs();
    const auto& wires = geo.cords();
    if (cross.other >= runs.size() || cross.other >= wires.size() || ! wires[cross.other].uncompensated)
        return false;
    const auto& ru = runs[upper];
    const auto& rk = runs[cross.other];
    if (rk.length <= 0.0f)
        return false;
    const float px = ru.a.x + (ru.b.x - ru.a.x) * cross.t, py = ru.a.y + (ru.b.y - ru.a.y) * cross.t;
    const float tk = ((px - rk.a.x) * (rk.b.x - rk.a.x) + (py - rk.a.y) * (rk.b.y - rk.a.y)) / (rk.length * rk.length);
    const auto ticks = ticksOf (rk.length * z, z);
    return tk >= ticks.lo && tk <= ticks.hi;
}

/** One paint's per-cord state, computed once and shared by painting and crossing clearance:
    which cords are lifted (selected, traced, dropped on), the paint order (lifted last), each
    cord's drawn width and the envelope its crossings must clear (P2: hover's +1 px and
    selection's +0.75 px both count), and the fan and port pitch at each end. */
struct CordPass
{
    struct End
    {
        int fanOut = 1, fanIn = 1;       // cords sharing this cord's outlet / inlet
        float pitchOut = 1.0e6f, pitchIn = 1.0e6f;  // that port's neighbour spacing, canvas units
    };
    std::vector<char> lifted;
    std::vector<CordGeometry::Index> order;
    std::vector<float> width, env;
    std::vector<End> ends;
    std::size_t count = 0;

    std::size_t rank (const CordGeometry& geo, std::size_t i) const { return geo.runs()[i].rank + (lifted[i] != 0 ? count : 0); }

    void prepare (const CordGeometry& geo, const CordFeedback& fb, float s, const Widths& w)
    {
        const auto& runs = geo.runs();
        const auto& wires = geo.cords();
        count = std::min (runs.size(), wires.size());
        lifted.assign (count, 0);
        width.assign (count, 0.0f);
        env.assign (count, 0.0f);
        for (std::size_t i = 0; i < count; ++i)
        {
            const bool sel = static_cast<int> (i) == fb.selected || static_cast<int> (i) == fb.traced;
            const bool hov = contains (fb.hoverCords, i);
            lifted[i] = sel || hov ? 1 : 0;
            const float bare = cordWidth (wires[i].style, s, w);
            width[i] = bare + (sel ? 0.75f : 0.0f) + (hov ? 1.0f : 0.0f);
            env[i] = envelope (wires[i].style, s, w) + (width[i] - bare);
        }
        order.clear();
        for (const auto i : geo.order())
            if (i < count && lifted[i] == 0)
                order.push_back (i);
        for (const auto i : geo.order())
            if (i < count && lifted[i] != 0)
                order.push_back (i);

        // Fans and pitches depend only on what rebuild() saw: recount them only after one
        if (&geo == endsOf && geo.rebuildCount() == endsRevision && ends.size() == count)
            return;
        endsOf = &geo;
        endsRevision = geo.rebuildCount();
        // Count per (from, fromPort) and (to, toPort) in sorted scratch copies
        ends.assign (count, {});
        const auto countFans = [&] (bool out)
        {
            scratch.resize (count);
            for (std::size_t i = 0; i < count; ++i)
                scratch[i] = i;
            const auto key = [&] (std::size_t i) { return out ? std::tie (wires[i].from, wires[i].fromPort) : std::tie (wires[i].to, wires[i].toPort); };
            std::sort (scratch.begin(), scratch.end(), [&] (std::size_t a, std::size_t b) { return key (a) < key (b); });
            for (std::size_t j = 0; j < count;)
            {
                std::size_t k = j + 1;
                while (k < count && key (scratch[k]) == key (scratch[j]))
                    ++k;
                for (std::size_t m = j; m < k; ++m)
                    (out ? ends[scratch[m]].fanOut : ends[scratch[m]].fanIn) = static_cast<int> (k - j);
                j = k;
            }
        };
        countFans (true);
        countFans (false);
        const auto& index = geo.boxIndices();
        const auto& boxes = geo.boxes();
        const auto pitchOf = [&] (const std::string& id, bool input)
        {
            const auto it = index.find (id);
            if (it == index.end() || it->second >= boxes.size())
                return 1.0e6f;
            const auto& b = boxes[it->second];
            const int n = input ? b.numInputs : b.numOutputs;
            return n <= 1 ? 1.0e6f : (b.bounds.width - 2.0f * b.portInset) / static_cast<float> (n - 1);
        };
        for (std::size_t i = 0; i < count; ++i)
        {
            ends[i].pitchOut = pitchOf (wires[i].from, false);
            ends[i].pitchIn = pitchOf (wires[i].to, true);
        }
    }

private:
    std::vector<std::size_t> scratch;
    const CordGeometry* endsOf = nullptr;
    std::size_t endsRevision = 0;
};

inline bool visibleAt (const std::vector<Interval>& visible, float t)
{
    return std::any_of (visible.begin(), visible.end(), [t] (Interval v) { return t >= v.enter && t <= v.exit; });
}

/** A check (ok) or a cross, centred on c: drop markers that don't rely on colour. */
inline void paintCheck (yup::Graphics& g, yup::Point<float> c, float size, bool ok)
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

/** A port's highlight area: PD's, squared (inlets hang into the box from its top edge, outlets up
    from its bottom). portWidth / portHeight are Canvas's (9 x 3 canvas units). */
inline yup::Rectangle<float> portArea (yup::Point<float> c, bool isInput, float z, float portWidth = 9.0f, float portHeight = 3.0f)
{
    const float w = (portWidth + 4.0f) * z, h = (portHeight + 3.0f) * z;
    const float y = isInput ? c.getY() - 1.5f * z : c.getY() - h + 1.5f * z;
    return { c.getX() - w * 0.5f, y, w, h };
}
/** The overlay every biome shares (hover / source / target port areas with a check or cross,
    the wire being dragged, the rubber band, the palette preview), with corners of `radius` px.
    The traced cord's ends are the biome's own: `tracedEnd (point)` paints one. */
template <class TracedEnd>
void paintOverlay (const BiomeFrame& f, const OverlayState& o, const yup::Font& font, float fontHeight, float radius, TracedEnd&& tracedEnd)
{
    auto& g = f.g;
    const auto& c = f.colors;
    const float z = f.zoom, s = std::clamp (z, 1.0f, 1.6f);
    const auto fill = [&] (yup::Rectangle<float> r)
    {
        if (radius > 0.0f)
            g.fillRoundedRect (r, radius);
        else
            g.fillRect (r);
    };
    if (o.tracedEnds.has_value())
        for (const auto p : { o.tracedEnds->from, o.tracedEnds->to })
            tracedEnd (p);
    if (o.hoverPort.has_value())
    {
        g.setFillColor (c.selection);
        fill (portArea (o.hoverPort->center, o.hoverPort->isInput, z));
    }
    if (o.wire.has_value())
    {
        if (o.wireSource.has_value())
        {
            g.setFillColor (c.selection);
            fill (portArea (o.wireSource->center, o.wireSource->isInput, z));
        }
        g.setStrokeColor (c.ink);
        g.setStrokeWidth (1.25f);
        if (o.wireRoute != nullptr && o.wireRoute->points.size() >= 2)
        {
            // A routed biome: the route it would take, outlet to inlet (the pointer stands in for
            // the end not yet on a port)
            yup::Path p;
            p.moveTo (f.project (o.wireRoute->points.front().position));
            for (std::size_t k = 0; k + 1 < o.wireRoute->points.size(); ++k)
            {
                const auto curve = routeCurve (*o.wireRoute, k);
                const auto end = f.project (curve.b);
                if (curve.isStraight (0.001f))
                    p.lineTo (end);
                else
                {
                    const auto c0 = f.project (curve.c0), c1 = f.project (curve.c1);
                    p.cubicTo (c0, c1.getX(), c1.getY(), end.getX(), end.getY());
                }
            }
            g.setStrokeJoin (yup::StrokeJoin::Round);
            g.strokePath (p);
            g.setStrokeJoin (yup::StrokeJoin::Miter);
        }
        else
            g.strokeLine (o.wire->from, o.wire->to);
        if (o.wireTarget.has_value())
        {
            const auto area = portArea (o.wireTarget->center, o.wireTarget->isInput, z);
            g.setFillColor (o.validTarget ? c.valid : c.error);
            fill (area);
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
        const float pattern[] = { 4.0f, 3.0f };
        const auto edge = [&] (yup::Point<float> a, yup::Point<float> b)
        {
            const float len = a.distanceTo (b);
            if (len > 0.0f)
                addRun (p, a, (b - a) / len, 0.0f, len, pattern, 2);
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
        fill (r);
        g.setStrokeColor (c.faded);
        g.setStrokeWidth (1.0f);
        if (radius > 0.0f)
            g.strokeRoundedRect (r.reduced (0.5f), std::max (0.0f, radius - 0.5f));
        else
            g.strokeRect (r.reduced (0.5f));
        if (o.previewLabel != nullptr)
        {
            g.setFillColor (c.detail);
            g.fillFittedText (*o.previewLabel, font.withHeight (fontHeight * z), r.reduced (5.0f * z, 0.0f), yup::Justification::centerLeft);
        }
    }
}

/** LOD from the actual zoom (never the bucket): 0 overview (< 0.75), 1 normal, 2 close-up (>= 1.45). */
inline int lodOf (float zoom) noexcept { return zoom < 0.75f ? 0 : (zoom >= 1.45f ? 2 : 1); }

/** The faded marker and the drop check every biome paints after a cord (P1 placement). */
inline void paintCordMarkers (const BiomeFrame& f, const CordFeedback& fb, const CordGeometry::Cord& wire, const std::vector<Interval>& visible,
                              yup::Point<float> a, yup::Point<float> u, float len, float s, yup::Color colour, bool strong, bool hovered, bool allowed)
{
    auto& g = f.g;
    const yup::Point<float> normal (-u.getY(), u.getX());
    const float r = 2.5f * s;
    if (wire.faded && ! strong && f.nonColor && len > 120.0f)
        if (const auto at = nearestVisible (visible, len, 0.5f * len, 2.0f * r + 4.0f, r + 2.0f))
        {
            const auto m = a + u * *at;
            g.setFillColor (f.colors.paper);
            g.fillEllipse (m.getX() - r, m.getY() - r, 2.0f * r, 2.0f * r);
            g.setStrokeColor (colour);
            g.setStrokeWidth (1.0f);
            g.strokeEllipse (m.getX() - r, m.getY() - r, 2.0f * r, 2.0f * r);
        }
    if (hovered)
        if (const auto at = nearestVisible (visible, len, dropTarget (fb, a, u, len), 4.0f, 5.0f * s))
        {
            g.setStrokeColor (colour);
            g.setStrokeWidth (1.5f);
            paintCheck (g, a + u * *at + normal * (7.0f * s), 3.5f * s, allowed);
        }
}
} // namespace tubarig::biomepaint
