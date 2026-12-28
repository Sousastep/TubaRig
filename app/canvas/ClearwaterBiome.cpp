// SPDX-License-Identifier: GPL-2.0-or-later
#include "ClearwaterBiome.h"
#include "app/canvas/Canvas.h"

namespace tubarig
{

using namespace living;
using Pt = yup::Point<float>;

const LivingLook& ClearwaterBiome::lookOf() noexcept
{
    static const LivingLook look {
        "clearwater.yui", "ClearwaterFace", CurveRouter::Mode::stream,
        BoxMetrics { 34.0f, 14.0f, 0.0f, 1.0f, 12.0f },
        BoxTypography { "Avenir Next", "Demi Bold", "Helvetica Neue", "Medium", 15.0f, false },
        9.0f, 10.0f, true,
        LivingLook::Shadow { 0x004c72u, 4.0f, 10.0f, 12.0f, 0.33f, 0.17f },
        LivingLook::Cable { 7.0f, 5.0f, 1.1f, 1.35f, 0x026ba1u, 0xdeffffu, 19.0f, 31.0f, 13.0f, 6.0, 0xffffffu, 0.5f },
        LivingLook::Motes { 85.0f, 12.0, 5.0f, 6.0, 1.1f, 2.0f, 5, 0.56f }
    };
    return look;
}

ClearwaterBiome::ClearwaterBiome() : LivingBiome (lookOf()) {}

namespace
{
/** One vertex of the staggered caustic net and the curves to its right and lower neighbours. Its
    position depends only on its own indices, so neighbours agree on it and the cells stay closed. */
Pt vertexOf (int i, int j, const Clock& clock)
{
    const float h = cellHash (i, j, 0);
    return { 112.0f * static_cast<float> (i) + 56.0f * static_cast<float> (positiveMod (j, 2)) + 13.0f * clock.sway (18.0, h),
             76.0f * static_cast<float> (j) + 10.0f * clock.sway (15.0, h + 0.25f) };
}

RouteCurve edgeOf (Pt from, Pt to, float bulge)
{
    const Pt d = to - from;
    const float len = std::max (0.001f, std::hypot (d.getX(), d.getY()));
    const Pt off = Pt (-d.getY(), d.getX()) * (bulge / len), c0 = from + d * 0.33f + off, c1 = from + d * 0.67f + off;
    return { { from.getX(), from.getY() }, { c0.getX(), c0.getY() }, { c1.getX(), c1.getY() }, { to.getX(), to.getY() } };
}

void addCurve (yup::Path& p, const Field& field, const RouteCurve& c)
{
    const auto c1 = field.f.project (c.c1), end = field.f.project (c.b);
    p.moveTo (field.f.project (c.a));
    p.cubicTo (field.f.project (c.c0), c1.getX(), c1.getY(), end.getX(), end.getY());
}
} // namespace

void ClearwaterBiome::paintFloor (const Field& field, const Clock& clock, const Tiers& tiers) const
{
    // Shallow water focusing the sun
    const auto& f = field.f;
    auto& g = f.g;
    const bool dark = isDark();
    const float z = f.zoom;
    const auto v = field.screen;

    // 0: one bright wash from the surface
    const float sunX = v.getX() + 0.32f * v.getWidth(), reach = 0.86f * std::max (v.getWidth(), v.getHeight());
    g.setFillColorGradient (yup::ColorGradient (rgb (0x6bffefu, dark ? 0.14f : 0.24f), sunX, v.getY(), rgb (0x6bffefu, 0.0f), sunX + reach, v.getY(), yup::ColorGradient::Radial));
    g.fillRect (v);
    if (tiers.f1 <= 0.0f)
        return;

    // 1: slanting sun shafts in pairs, and a deeper pool of colour
    const float glow = tiers.f1 * clock.glow;
    constexpr float slantX = 139.0f, slantY = 404.0f;
    const float slant = std::hypot (slantX, slantY);
    const Pt down (slantX / slant, slantY / slant), across (-down.getY(), down.getX());
    const auto shaft = [&] (Pt top, float widthScale, float alpha)
    {
        const Pt foot = top + down * slant;
        const float a = 11.0f * widthScale, b = 49.0f * widthScale;
        if (! field.sees (top.getX() + 0.5f * slantX, top.getY() + 0.5f * slantY, 0.5f * slant + 52.0f))
            return;
        // Both ends run out in a 28 u point, so neither shows as a square cut
        yup::Path beam;
        beam.moveTo (field.at (top - down * 28.0f));
        for (const auto p : { top + across * a, foot + across * b, foot + down * 28.0f, foot - across * b, top - across * a })
            beam.lineTo (field.at (p));
        beam.closeSubPath();
        const auto light = rgb (0xecffffu, alpha);
        const Pt from = field.at (foot - across * b), to = field.at (foot + across * b), peak = from + (to - from) * 0.43f;
        g.setFillColorGradient (yup::ColorGradient (yup::ColorGradient::Linear,
                                                    { yup::ColorGradient::ColorStop (light.withAlpha (0.0f), from.getX(), from.getY(), 0.0f),
                                                      yup::ColorGradient::ColorStop (light, peak.getX(), peak.getY(), 0.43f),
                                                      yup::ColorGradient::ColorStop (light.withAlpha (0.0f), to.getX(), to.getY(), 1.0f) }));
        g.fillPath (beam);
    };
    field.cells (448.0f, 400.0f, [&] (int i, int j, float ox, float oy)
    {
        if (field.sees (ox + 310.0f, oy + 290.0f, 104.0f))
            pool (g, field.at (ox + 310.0f, oy + 290.0f), 104.0f * z, rgb (0x00acceu, (dark ? 0.09f : 0.075f) * glow));
        const Pt top (ox + 92.0f + 32.0f * clock.sway (24.0, cellHash (i, j, 0)), oy - 24.0f);
        const float peak = (dark ? 0.095f : 0.22f) * glow;
        g.setFeather (12.0f * z);
        shaft (top, 1.0f, peak);
        shaft (top + Pt (77.0f, 0.0f), 0.38f, 0.55f * peak);
        g.setFeather (0.0f);
    });
    if (tiers.f2 <= 0.0f)
        return;

    // 2: the caustic net; each vertex draws only the edges to its right and below, so no edge is
    //    drawn twice. 3: light focused at every third vertex
    yup::Path net, streaks, stars;
    const int j0 = static_cast<int> (std::floor (field.y0 / 76.0f)) - 1, j1 = static_cast<int> (std::floor (field.y1 / 76.0f)) + 1;
    const int i0 = static_cast<int> (std::floor (field.x0 / 112.0f)) - 2, i1 = static_cast<int> (std::floor (field.x1 / 112.0f)) + 1;
    for (int j = j0; j <= j1; ++j)
        for (int i = i0; i <= i1; ++i)
        {
            const float h = cellHash (i, j, 0), bulge = 12.0f * clock.sway (12.0, h) + 6.0f;
            const Pt p = vertexOf (i, j, clock);
            const auto right = edgeOf (p, vertexOf (i + 1, j, clock), bulge);
            addCurve (net, field, right);
            addCurve (net, field, edgeOf (p, vertexOf (i, j + 1, clock), bulge));
            if (tiers.f3 <= 0.0f || positiveMod (i + 2 * j, 3) != 0 || ! field.sees (p.getX(), p.getY(), 40.0f))
                continue;
            pool (g, field.at (p), 9.0f * z, rgb (0xffffffu, (dark ? 0.27f : 0.42f) * (0.72f + 0.28f * clock.wave (9.0, h)) * tiers.f3));
            addCurve (streaks, field, right.part (0.0f, 0.22f));
            const auto along = right.direction (0.0f);
            addTurnedEllipse (stars, field.at (p), 1.6f * z, 0.5f * z, { along.x, along.y });
        }
    g.setStrokeCap (yup::StrokeCap::Round);
    g.setStrokeColor (rgb (dark ? 0x5ffaf5u : 0x068faau, (dark ? 0.13f : 0.10f) * tiers.f2));
    g.setStrokeWidth (field.line (2.4f));
    g.strokePath (net);
    g.setStrokeColor (rgb (0xffffffu, (dark ? 0.16f : 0.34f) * tiers.f2));
    g.setStrokeWidth (field.line (0.65f));
    g.strokePath (net);
    if (tiers.f3 > 0.0f)
    {
        const auto light = rgb (0xffffffu, (dark ? 0.32f : 0.50f) * tiers.f3);
        g.setStrokeColor (light);
        g.setStrokeWidth (field.line (1.05f));
        g.strokePath (streaks);
        g.setFillColor (light);
        g.fillPath (stars);
    }
    g.setStrokeCap (yup::StrokeCap::Butt);
}

void ClearwaterBiome::paintMotes (const BiomeFrame& f, std::span<const Mote> motes) const
{
    // Rising bubbles: hollow, with a catchlight close up
    AlphaBatch rims, lights;
    const float z = f.zoom;
    for (const auto& m : motes)
    {
        if (auto* p = rims.at (m.alpha))
            p->addCenteredEllipse (m.at, m.radius, m.radius);
        if (auto* p = lights.at (m.macro))
            p->addCenteredEllipse (m.at + Pt (-0.3f, -0.45f) * m.radius, 0.4f * z, 0.4f * z);
    }
    rims.stroke (f.g, 0xcaffffu, std::max (0.5f / std::max (0.5f, f.displayScale), 0.55f * z));
    lights.fill (f.g, 0xffffffu);
}

void ClearwaterBiome::paintFallbackOrnament (const BiomeFrame& f, yup::Rectangle<float> r) const
{
    // One drop hanging from the right foot
    const float z = f.zoom;
    const auto to = [&] (float x, float y) { return Pt (r.getRight() + (x - 12.0f) * z, r.getBottom() + (y - 1.0f) * z); };
    yup::Path drop;
    const auto arc = [&] (Pt c0, Pt c1, Pt end) { drop.cubicTo (c0, c1.getX(), c1.getY(), end.getX(), end.getY()); };
    drop.moveTo (to (-5.0f, 0.0f));
    arc (to (-1.1f, 0.0f), to (-2.1f, 3.2f), to (-2.8f, 5.0f));
    arc (to (-4.6f, 11.0f), to (4.3f, 11.0f), to (2.8f, 5.0f));
    arc (to (2.1f, 3.2f), to (1.1f, 0.0f), to (5.0f, 0.0f));
    drop.closeSubPath();
    f.g.setFillColor (rgb (isDark() ? 0x12dcedu : 0x00b9cdu));
    f.g.fillPath (drop);
}

void ClearwaterBiome::paintEdgeAccents (const BiomeFrame& f, const BoxPaintState& st, float h, const Clock& clock, const Tiers& tiers) const
{
    auto& g = f.g;
    const float z = f.zoom, W = st.bounds.getWidth() / z;
    // A streak sliding along the waterline
    {
        const float x = 0.5f * W + std::max (0.0f, 0.5f * W - 12.0f) * clock.sway (10.0, h), y = 1.8f;
        g.setFillColor (rgb (0xffffffu, 0.58f * clock.glow * tiers.f1 * accentRoom (f, st, x, y, 4.0f, 0.325f)));
        g.fillRoundedRect (st.bounds.getX() + (x - 4.0f) * z, st.bounds.getY() + (y - 0.325f) * z, 8.0f * z, 0.65f * z, 0.325f * z);
    }
    // A catchlight swimming in the larger drop
    if (tiers.f2 > 0.0f)
    {
        const float x = W - 12.0f + 0.8f * clock.sway (6.0, h), y = 39.0f + 0.6f * clock.sway (5.0, h);
        g.setFillColor (rgb (0xffffffu, 0.9f * tiers.f2 * accentRoom (f, st, x, y, 0.55f, 0.55f)));
        g.fillEllipse (st.bounds.getX() + (x - 0.55f) * z, st.bounds.getY() + (y - 0.55f) * z, 1.1f * z, 1.1f * z);
    }
}

void ClearwaterBiome::paintSocketGlint (const BiomeFrame& f, Pt c, bool input, float h, const Clock& clock, const Tiers& tiers) const
{
    // A white crescent on the bezel's shoulder; close up, an inlet's shimmers
    const float z = f.zoom, shimmer = input ? 0.22f * tiers.f3 * clock.wave (9.0, h + 0.5f) : 0.0f;
    yup::Path crescent;
    crescent.moveTo (c + Pt (-2.9f, -0.4f) * z);
    crescent.cubicTo (c + Pt (-2.7f, -2.0f) * z, c.getX() - 1.6f * z, c.getY() - 2.7f * z, c.getX() - 0.7f * z, c.getY() - 2.9f * z);
    f.g.setStrokeColor (rgb (0xffffffu, (0.78f + shimmer) * tiers.f2));
    f.g.setStrokeWidth (0.8f * z);
    f.g.strokePath (crescent);
}

void ClearwaterBiome::buildSprouts (const BiomeFrame& f, const Strand& strand, const Tiers& tiers) const
{
    // Foam lenses riding in the channel; close up, a slim wake along the other bank
    yup::Path foam, wakes;
    const float size = f.zoom * strand.scale;
    for (const auto& s : strand.sprouts)
    {
        const Pt at = f.project (s.at), along (s.tangent.x, s.tangent.y), sunward = Pt (-along.getY(), along.getX()) * strand.sun;
        addTurnedEllipse (foam, at, 2.5f * size, 0.65f * size, along);
        const Pt wake = at - sunward * (1.2f * size) + along * (1.0f * size);
        wakes.moveTo (wake - along * (1.5f * size));
        wakes.lineTo (wake + along * (1.5f * size));
    }
    emit (foam, rgb (0xdeffffu, 0.8f * tiers.f2), 0.0f, yup::StrokeCap::Butt, true);
    if (tiers.f3 > 0.0f)
        emit (wakes, rgb (0xdeffffu, 0.7f * tiers.f3), 0.45f * size, yup::StrokeCap::Round);
}

} // namespace tubarig
