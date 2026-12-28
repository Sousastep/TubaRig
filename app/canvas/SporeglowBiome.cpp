// SPDX-License-Identifier: GPL-2.0-or-later
#include "SporeglowBiome.h"
#include "app/canvas/Canvas.h"

#include <array>

namespace tubarig
{

using namespace living;
using Pt = yup::Point<float>;

const LivingLook& SporeglowBiome::lookOf() noexcept
{
    static const LivingLook look {
        "sporeglow.yui", "SporeglowFace", CurveRouter::Mode::hypha,
        BoxMetrics { 34.0f, 15.0f, 0.5f, 1.0f, 17.0f },
        BoxTypography { "Trebuchet MS", "Bold", "Gill Sans", "SemiBold", 16.0f, false },
        12.0f, 15.0f, false,
        LivingLook::Shadow { 0x20062eu, 2.0f, 9.0f, 10.0f, 0.46f, 0.20f },
        LivingLook::Cable { 5.4f, 3.4f, 0.9f, 0.0f, 0x622268u, 0xffcef8u, 22.0f, 36.0f, 6.0f, 8.0, 0xfff3fcu, 0.8f },
        LivingLook::Motes { 54.0f, 15.0, 8.0f, 12.0, 0.65f, 1.3f, 2, 0.55f }
    };
    return look;
}

SporeglowBiome::SporeglowBiome() : LivingBiome (lookOf()) {}

namespace
{
constexpr float degrees = tau / 360.0f;

Pt turned (Pt along, float angle)
{
    const float c = std::cos (angle), s = std::sin (angle);
    return { along.getX() * c - along.getY() * s, along.getX() * s + along.getY() * c };
}

/** A side branch: 4 u at 38 degrees to the cable, then two 2 u tips 24 degrees either side of it. */
struct Fork
{
    Pt root, joint, tipA, tipB;
};
Fork forkOf (Pt at, Pt along, float side, float casing, float size)
{
    const Pt stem = turned (along, side * 38.0f * degrees);
    Fork k;
    k.root = at + Pt (-along.getY(), along.getX()) * (side * 0.35f * casing);
    k.joint = k.root + stem * (4.0f * size);
    k.tipA = k.joint + turned (stem, 24.0f * degrees) * (2.0f * size);
    k.tipB = k.joint + turned (stem, -24.0f * degrees) * (2.0f * size);
    return k;
}

void addTips (yup::Path& p, const Fork& k)
{
    p.moveTo (k.tipA);
    p.lineTo (k.joint);
    p.lineTo (k.tipB);
}
} // namespace

void SporeglowBiome::paintFloor (const Field& field, const Clock& clock, const Tiers& tiers) const
{
    // Living mycelium, softer than the signal cables above it
    const auto& f = field.f;
    auto& g = f.g;
    const bool dark = isDark();
    const float z = f.zoom;
    const auto v = field.screen;

    // 0: one lilac wash from the lower right
    const float cx = v.getX() + 0.68f * v.getWidth(), cy = v.getY() + 0.72f * v.getHeight(), reach = 0.8f * std::max (v.getWidth(), v.getHeight());
    g.setFillColorGradient (yup::ColorGradient (rgb (0xa34aecu, dark ? 0.15f : 0.12f), cx, cy, rgb (0xa34aecu, 0.0f), cx + reach, cy, yup::ColorGradient::Radial));
    g.fillRect (v);
    if (tiers.f1 <= 0.0f)
        return;

    // 1: a breathing pink pool with a cool one beside it, and a ring of pale dots
    const float glow = tiers.f1 * clock.glow;
    struct Colony
    {
        Pt c;
        float h;
    };
    std::vector<Colony> colonies;
    yup::Path dots;
    field.cells (352.0f, 288.0f, [&] (int i, int j, float ox, float oy)
    {
        const float h = cellHash (i, j, 0);
        const Pt c (ox + 92.0f + 168.0f * cellHash (i, j, 1), oy + 74.0f + 136.0f * cellHash (i, j, 2));
        if (! field.sees (c.getX(), c.getY(), 136.0f))
            return;
        colonies.push_back ({ c, h });
        pool (g, field.at (c), (96.0f + 9.0f * clock.sway (12.0, h)) * z, rgb (0xfa41c6u, (dark ? 0.105f : 0.085f) * glow));
        pool (g, field.at (c + Pt (-64.0f, -41.0f)), 58.0f * z, rgb (0x2deee9u, (dark ? 0.065f : 0.06f) * glow));
        for (int k = 0; k < 5; ++k)
        {
            const float a = tau * (static_cast<float> (k) / 5.0f + h), d = 26.0f + 13.0f * cellHash (i, j, k + 5);
            dots.addCenteredEllipse (field.at (c + Pt (std::cos (a), std::sin (a)) * d), 3.0f * z, 1.5f * z);
        }
    });
    g.setFillColor (rgb (0xffb3efu, (dark ? 0.14f : 0.26f) * glow));
    g.fillPath (dots);
    if (tiers.f2 <= 0.0f)
        return;

    // 2: six forked branches turning slowly about each colony; 3: rings and pins at their tips
    yup::Path branches, hairs, rings, pins;
    for (const auto& colony : colonies)
        for (int k = 0; k < 6; ++k)
        {
            const float phase = colony.h + static_cast<float> (k) / 6.0f;
            const Pt along = turned ({ 1.0f, 0.0f }, tau * phase + 0.11f * clock.sway (24.0, phase)), across (-along.getY(), along.getX());
            const auto to = [&] (float x, float y) { return field.at (colony.c + along * x + across * y); };
            const auto arc = [] (yup::Path& p, Pt c0, Pt c1, Pt end) { p.cubicTo (c0, c1.getX(), c1.getY(), end.getX(), end.getY()); };
            branches.moveTo (to (0.0f, 0.0f));
            arc (branches, to (26.0f, -18.0f), to (38.0f, 22.0f), to (78.0f, 0.0f));
            const auto fork = [&] (yup::Path& p)
            {
                p.moveTo (to (78.0f, 0.0f));
                arc (p, to (90.0f, 0.0f), to (94.0f, -8.0f), to (102.0f, -15.0f));
                p.moveTo (to (78.0f, 0.0f));
                arc (p, to (90.0f, 0.0f), to (94.0f, 8.0f), to (111.0f, 11.0f));
            };
            fork (branches);
            if (k % 2 == 1)
                fork (hairs);
            if (tiers.f3 <= 0.0f)
                continue;
            const float ring = (2.2f + 0.45f * clock.sway (8.0, phase)) * z;
            const std::array<Pt, 2> tips { to (102.0f, -15.0f), to (111.0f, 11.0f) };
            for (std::size_t tip = 0; tip < tips.size(); ++tip)
            {
                if (! field.screen.enlarged (8.0f * z).contains (tips[tip]))
                    continue;
                if (tip == 0)
                    pool (g, tips[tip], 7.0f * z, rgb (dark ? 0xffbdedu : 0xe654a8u, (dark ? 0.12f : 0.09f) * tiers.f3));
                rings.addCenteredEllipse (tips[tip], ring, ring);
                pins.addCenteredEllipse (tips[tip], 0.65f * z, 0.65f * z);
            }
        }
    g.setStrokeCap (yup::StrokeCap::Round);
    g.setStrokeColor (rgb (dark ? 0xeb7bffu : 0x9947cbu, (dark ? 0.11f : 0.13f) * tiers.f2));
    g.setStrokeWidth (field.line (1.1f));
    g.strokePath (branches);
    g.setStrokeColor (rgb (0x2deee9u, (dark ? 0.16f : 0.12f) * tiers.f2));
    g.setStrokeWidth (field.line (0.48f));
    g.strokePath (hairs);
    if (tiers.f3 > 0.0f)
    {
        g.setStrokeColor (rgb (dark ? 0x72fff5u : 0x8866beu, (dark ? 0.23f : 0.20f) * tiers.f3));
        g.setStrokeWidth (field.line (0.45f));
        g.strokePath (rings);
        g.setFillColor (rgb (dark ? 0xffbdedu : 0xe654a8u, (dark ? 0.29f : 0.28f) * tiers.f3));
        g.fillPath (pins);
    }
    g.setStrokeCap (yup::StrokeCap::Butt);
}

void SporeglowBiome::paintMotes (const BiomeFrame& f, std::span<const Mote> motes) const
{
    // Spores, pink and cyan by turns; close up, each has a soft halo
    std::array<AlphaBatch, 2> spores;
    for (const auto& m : motes)
    {
        const auto hex = m.odd ? 0x6efff2u : 0xff98dcu;
        if (m.macro > 0.0f)
            pool (f.g, m.at, 3.0f * m.radius, rgb (hex, m.macro * 0.15f / lookOf().motes.alpha));
        if (auto* p = spores[m.odd ? 1 : 0].at (m.alpha))
            p->addCenteredEllipse (m.at, m.radius, m.radius);
    }
    spores[0].fill (f.g, 0xff98dcu);
    spores[1].fill (f.g, 0x6efff2u);
}

void SporeglowBiome::paintFallbackOrnament (const BiomeFrame& f, yup::Rectangle<float> r) const
{
    // One toadstool on the right shoulder
    auto& g = f.g;
    const float z = f.zoom;
    const auto to = [&] (float x, float y) { return Pt (r.getRight() - 12.0f * z + 0.74f * x * z, r.getY() + 0.74f * y * z); };
    const auto arc = [] (yup::Path& p, Pt c0, Pt c1, Pt end) { p.cubicTo (c0, c1.getX(), c1.getY(), end.getX(), end.getY()); };
    yup::Path stem, cap;
    stem.moveTo (to (-2.0f, 1.0f));
    arc (stem, to (0.0f, -4.0f), to (-1.0f, -4.0f), to (-1.6f, -8.0f));
    stem.lineTo (to (1.0f, -8.0f));
    arc (stem, to (0.0f, -4.0f), to (2.0f, -3.0f), to (2.0f, 1.0f));
    stem.closeSubPath();
    cap.moveTo (to (-5.4f, -7.1f));
    arc (cap, to (-5.2f, -10.0f), to (-3.8f, -13.2f), to (-0.9f, -13.2f));
    arc (cap, to (2.8f, -13.5f), to (5.3f, -9.8f), to (5.4f, -7.1f));
    arc (cap, to (1.3f, -8.6f), to (-2.8f, -8.4f), to (-5.4f, -7.1f));
    cap.closeSubPath();
    g.setFillColor (rgb (0xffd9e6u));
    g.fillPath (stem);
    g.setFillColor (rgb (0xff4caeu));
    g.fillPath (cap);
}

void SporeglowBiome::paintEdgeAccents (const BiomeFrame& f, const BoxPaintState& st, float h, const Clock& clock, const Tiers& tiers) const
{
    // Light welling out from under the two unequal caps
    auto& g = f.g;
    const float z = f.zoom, W = st.bounds.getWidth() / z;
    for (const bool left : { true, false })
    {
        const float p = left ? h : h + 0.43f, x = left ? 12.0f : W - 12.0f, y = left ? -8.0f : -6.0f;
        const float room = accentRoom (f, st, x, y, 1.0f, 1.0f);
        pool (g, st.bounds.getTopLeft() + Pt (x, y) * z, 5.6f * z, rgb (0xff64beu, (0.22f + 0.09f * clock.wave (8.0, p)) * clock.glow * tiers.f1 * room));
        if (tiers.f3 > 0.0f)
        {
            // The gills' reflection on the stalk, 3 u wide; the right cap is smaller
            const float size = left ? 1.0f : 0.74f, under = -5.4f * size;
            const float alpha = (0.22f + 0.12f * clock.wave (8.0, p + 0.5f)) * tiers.f3 * accentRoom (f, st, x, under, 1.5f * size, 0.45f * size);
            g.setFillColor (rgb (0xffe4eeu, alpha));
            g.fillEllipse (st.bounds.getX() + (x - 1.5f * size) * z, st.bounds.getY() + (under - 0.45f * size) * z, 3.0f * size * z, 0.9f * size * z);
        }
    }
}

void SporeglowBiome::paintSocketGlint (const BiomeFrame& f, Pt c, bool, float h, const Clock& clock, const Tiers& tiers) const
{
    // The cyan pore on the bezel's rim
    const float z = f.zoom, r = 0.63f * z;
    f.g.setFillColor (rgb (0x32e6edu, (0.78f + 0.22f * clock.wave (8.0, h + 0.25f)) * tiers.f2));
    f.g.fillEllipse (c.getX() - r, c.getY() - 3.1f * z - r, 2.0f * r, 2.0f * r);
}

void SporeglowBiome::buildSprouts (const BiomeFrame& f, const Strand& strand, const Tiers& tiers) const
{
    yup::Path branches, nodules;
    const float size = f.zoom * strand.scale;
    for (const auto& s : strand.sprouts)
    {
        const auto k = forkOf (f.project (s.at), { s.tangent.x, s.tangent.y }, s.side, strand.casing, size);
        branches.moveTo (k.root);
        branches.lineTo (k.joint);
        addTips (branches, k);
        nodules.addCenteredEllipse (k.joint, 0.7f * size, 0.7f * size);
    }
    emit (branches, strand.colour.withAlpha (0.85f * tiers.f2), 0.85f * size, yup::StrokeCap::Round);
    if (tiers.f3 > 0.0f)
        emit (nodules, rgb (0x6efff2u, tiers.f3), 0.0f, yup::StrokeCap::Butt, true);
}

void SporeglowBiome::paintSprouts (const BiomeFrame& f, std::span<const Strand> strands, const Clock& clock, const Tiers& tiers) const
{
    // The tips brighten in turn, away from the outlet
    AlphaBatch tips;
    for (const auto& strand : strands)
        for (const auto& s : strand.sprouts)
            if (auto* p = tips.at ((0.28f + 0.17f * clock.wave (8.0, strand.phase - s.distance / strand.length)) * tiers.f2))
                addTips (*p, forkOf (f.project (s.at), { s.tangent.x, s.tangent.y }, s.side, strand.casing, f.zoom * strand.scale));
    f.g.setStrokeCap (yup::StrokeCap::Round);
    tips.stroke (f.g, 0xffcef8u, 0.85f * f.zoom);
}

} // namespace tubarig
