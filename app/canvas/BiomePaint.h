// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

// Small painting helpers shared by the non-PD canvas biomes (Drafting, Underpass, ...): opaque
// colour mixing, port masks for stamp keys, cord families' widths and dash patterns, dashing in
// phase with the outlet, the check / cross drop marker and a port's highlight area.

#include "app/canvas/CanvasBiome.h"

#include <algorithm>
#include <cmath>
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

/** Bit i: port i is connected (or, with connected false, a modulation port). First 30 ports. */
inline int maskOf (std::span<const BoxPorts::Port> ports, bool connected)
{
    int mask = 0;
    for (std::size_t i = 0; i < ports.size() && i < 30; ++i)
        if (connected ? ports[i].connected : ports[i].modulation)
            mask |= 1 << i;
    return mask;
}

inline bool contains (std::span<const int> v, std::size_t i)
{
    return std::find (v.begin(), v.end(), static_cast<int> (i)) != v.end();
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
} // namespace tubarig::biomepaint
