// SPDX-License-Identifier: GPL-2.0-or-later
#include "MossgroveBiome.h"
#include "app/canvas/Canvas.h"

#include <array>

namespace tubarig
{

using namespace living;
using Pt = yup::Point<float>;

const LivingLook& MossgroveBiome::lookOf() noexcept
{
    static const LivingLook look {
        "mossgrove.yui", "MossgroveFace", CurveRouter::Mode::vine,
        BoxMetrics { 34.0f, 14.0f, 0.0f, 1.0f, 16.0f },
        BoxTypography { "Georgia", "Bold", "Palatino", "Bold", 15.0f, false },
        6.0f, 14.0f, false,
        LivingLook::Shadow { 0x241804u, 3.0f, 7.0f, 7.0f, 0.42f, 0.21f },
        LivingLook::Cable { 6.2f, 4.4f, 1.25f, 1.1f, 0x254719u, 0xd4ed52u, 24.0f, 42.0f, 9.0f, 12.0, 0xeaff86u, 0.42f },
        LivingLook::Motes { 32.0f, 20.0, 6.0f, 10.0, 0.7f, 1.0f, 4, 0.44f }
    };
    return look;
}

MossgroveBiome::MossgroveBiome() : LivingBiome (lookOf()) {}

namespace
{
/** The unit direction `along` turned by an angle. */
Pt turned (Pt along, float angle)
{
    const float c = std::cos (angle), s = std::sin (angle);
    return { along.getX() * c - along.getY() * s, along.getX() * s + along.getY() * c };
}

/** A frame at `origin` with x along `along`; `flip` mirrors y. Canvas units in and out. */
struct Seat
{
    Pt origin, along;
    float flip;
    Pt at (float x, float y) const { return origin + along * x + Pt (-along.getY(), along.getX()) * (y * flip); }
};

constexpr float degrees = tau / 360.0f;
} // namespace

void MossgroveBiome::paintFloor (const Field& field, const Clock& clock, const Tiers& tiers) const
{
    // Sunlight through a break in the canopy
    const auto& f = field.f;
    auto& g = f.g;
    const bool dark = isDark();
    const float z = f.zoom;
    const auto v = field.screen;

    // 0: one warm wash from the upper left; the lower right stays in shade
    const float sunX = v.getX() + 0.28f * v.getWidth(), sunY = v.getY() + 0.12f * v.getHeight(), reach = 0.86f * std::max (v.getWidth(), v.getHeight());
    g.setFillColorGradient (yup::ColorGradient (rgb (0xffe781u, dark ? 0.095f : 0.19f), sunX, sunY, rgb (0xffe781u, 0.0f), sunX + reach, sunY, yup::ColorGradient::Radial));
    g.fillRect (v);
    if (tiers.f1 <= 0.0f)
        return;

    // 1: drifting pools of light and shade, with dapples in the light
    const float glow = tiers.f1 * clock.glow;
    yup::Path dapples;
    struct Break
    {
        Pt c;
        float h;
    };
    std::vector<Break> breaks;
    field.cells (384.0f, 320.0f, [&] (int i, int j, float ox, float oy)
    {
        const float h = cellHash (i, j, 0);
        const Pt c (ox + 100.0f + 180.0f * cellHash (i, j, 1) + 11.0f * clock.sway (20.0, h), oy + 86.0f + 148.0f * cellHash (i, j, 2) + 6.0f * clock.sway (15.0, h + 0.3f));
        breaks.push_back ({ c, h });
        const float light = 102.0f + 26.0f * cellHash (i, j, 3);
        if (field.sees (c.getX(), c.getY(), light))
            pool (g, field.at (c), light * z, rgb (0xeaff65u, (dark ? 0.065f : 0.10f) * glow));
        if (field.sees (c.getX() + 98.0f, c.getY() + 64.0f, 116.0f))
            pool (g, field.at (c.getX() + 98.0f, c.getY() + 64.0f), 116.0f * z, rgb (0x216126u, (dark ? 0.13f : 0.09f) * glow));
        static constexpr std::array<std::array<float, 4>, 3> spots { { { 48.0f, 19.0f, -28.0f, -12.0f }, { 29.0f, 14.0f, 14.0f, 9.0f }, { 16.0f, 9.0f, 42.0f, -20.0f } } };
        for (std::size_t k = 0; k < spots.size(); ++k)
        {
            const float x = c.getX() + spots[k][2] + 4.0f * clock.sway (12.0, h + static_cast<float> (k) / 3.0f), y = c.getY() + spots[k][3];
            if (field.sees (x, y, 32.0f))
                dapples.addCenteredEllipse (field.at (x, y), 0.5f * spots[k][0] * z, 0.5f * spots[k][1] * z);
        }
    });
    g.setFeather (6.0f * z);
    g.setFillColor (rgb (0xfff896u, (dark ? 0.105f : 0.22f) * glow));
    g.fillPath (dapples);
    g.setFeather (0.0f);
    if (tiers.f2 <= 0.0f)
        return;

    // 2: the shadow of a bent twig with three pairs of leaves; 3: their veins and dew
    yup::Path twigs, veins;
    std::array<yup::Path, 2> leaves;  // one per side: a mirrored pair would cut holes in one path
    AlphaBatch dew;
    for (const auto& b : breaks)
    {
        if (! field.sees (b.c.getX() + 90.0f, b.c.getY() + 15.0f, 75.0f))
            continue;
        const RouteCurve twig { { b.c.getX() + 66.0f, b.c.getY() + 46.0f }, { b.c.getX() + 100.0f, b.c.getY() + 29.0f },
                                { b.c.getX() + 84.0f, b.c.getY() + 6.0f }, { b.c.getX() + 113.0f, b.c.getY() - 16.0f } };
        const auto p0 = f.project (twig.a), p1 = f.project (twig.c0), p2 = f.project (twig.c1), p3 = f.project (twig.b);
        twigs.moveTo (p0);
        twigs.cubicTo (p1, p2.getX(), p2.getY(), p3.getX(), p3.getY());
        const float angle = (45.0f + 4.0f * clock.sway (18.0, b.h)) * degrees;
        for (int k = 1; k <= 3; ++k)
        {
            const auto at = twig.at (0.25f * static_cast<float> (k)), along = twig.direction (0.25f * static_cast<float> (k));
            for (const float side : { 1.0f, -1.0f })
            {
                const Seat seat { { at.x, at.y }, turned ({ along.x, along.y }, side * angle), side };
                const auto to = [&] (float x, float y) { return field.at (seat.at (x, y)); };
                const auto arc = [] (yup::Path& p, Pt c0, Pt c1, Pt end) { p.cubicTo (c0, c1.getX(), c1.getY(), end.getX(), end.getY()); };
                auto& leaf = leaves[side > 0.0f ? 0 : 1];
                leaf.moveTo (to (0.0f, 0.0f));
                arc (leaf, to (6.0f, -9.0f), to (17.0f, -8.0f), to (26.0f, 0.0f));
                arc (leaf, to (19.0f, 7.0f), to (8.0f, 9.0f), to (0.0f, 0.0f));
                leaf.closeSubPath();
                if (tiers.f3 <= 0.0f)
                    continue;
                veins.moveTo (to (0.0f, 0.0f));
                veins.lineTo (to (21.0f, 0.0f));
                float across = 1.0f;
                for (const float x : { 6.0f, 11.0f, 16.0f })
                {
                    veins.moveTo (to (x, 0.0f));
                    veins.lineTo (to (x + 2.8284f, across * 2.8284f));
                    across = -across;
                }
                if ((k == 1 && side > 0.0f) || (k == 3 && side < 0.0f))
                    if (auto* bead = dew.at ((dark ? 0.42f : 0.55f) * (0.75f + 0.25f * clock.wave (10.0, b.h)) * tiers.f3))
                        bead->addCenteredEllipse (to (26.0f, 0.0f), 0.8f * z, 0.8f * z);
            }
        }
    }
    g.setStrokeCap (yup::StrokeCap::Round);
    g.setStrokeColor (rgb (0x385b18u, (dark ? 0.22f : 0.11f) * tiers.f2));
    g.setStrokeWidth (field.line (2.5f));
    g.strokePath (twigs);
    g.setFillColor (rgb (0x347222u, (dark ? 0.17f : 0.10f) * tiers.f2));
    for (const auto& side : leaves)
        g.fillPath (side);
    if (tiers.f3 > 0.0f)
    {
        g.setStrokeColor (rgb (0xeaff86u, (dark ? 0.12f : 0.21f) * tiers.f3));
        g.setStrokeWidth (field.line (0.48f));
        g.strokePath (veins);
        dew.fill (g, 0xffdf72u);
    }
    g.setStrokeCap (yup::StrokeCap::Butt);
}

void MossgroveBiome::paintMotes (const BiomeFrame& f, std::span<const Mote> motes) const
{
    // Golden pollen; close up, each grain has a smaller companion
    AlphaBatch grains;
    const float z = f.zoom;
    for (const auto& m : motes)
    {
        if (auto* p = grains.at (m.alpha))
            p->addCenteredEllipse (m.at, m.radius, m.radius);
        if (auto* p = grains.at (m.macro))
            p->addCenteredEllipse (m.at + Pt (2.0f * z, 3.0f * z), 0.45f * m.radius, 0.45f * m.radius);
    }
    grains.fill (f.g, 0xffe384u);
}

void MossgroveBiome::paintFallbackOrnament (const BiomeFrame& f, yup::Rectangle<float> r) const
{
    // One roll of moss on the right shoulder
    const float z = f.zoom, x = r.getRight() - 17.0f * z, y = r.getY() - 1.6f * z;
    f.g.setFillColorGradient (yup::ColorGradient (rgb (isDark() ? 0xe3f863u : 0xb4db33u), x, y, rgb (isDark() ? 0x305419u : 0x4e851cu), x, y + 4.7f * z));
    f.g.fillRoundedRect (x, y, 13.0f * z, 4.7f * z, 2.35f * z);
}

void MossgroveBiome::paintEdgeAccents (const BiomeFrame& f, const BoxPaintState& st, float h, const Clock& clock, const Tiers& tiers) const
{
    auto& g = f.g;
    const float z = f.zoom, W = st.bounds.getWidth() / z;
    for (const bool left : { true, false })
    {
        const float p = left ? h : h + 0.43f;
        const auto place = [&] (float x) { return left ? x : W - x; };
        // Sun sliding over the shoulder leaf
        {
            const float x = place (11.0f + 1.2f * clock.sway (12.0, p)), y = -5.0f + 0.6f * clock.sway (9.0, p);
            const float alpha = (0.34f + 0.12f * clock.wave (15.0, p)) * clock.glow * tiers.f1 * accentRoom (f, st, x, y, 2.0f, 0.8f);
            g.setFillColor (rgb (0xfaff93u, alpha));
            g.fillEllipse (st.bounds.getX() + (x - 2.0f) * z, st.bounds.getY() + (y - 0.8f) * z, 4.0f * z, 1.6f * z);
        }
        // Dew on the hanging curl
        if (tiers.f2 > 0.0f)
        {
            const float x = place (12.0f + 0.5f * clock.sway (10.0, p)), y = 38.0f;
            g.setFillColor (rgb (0xfaff93u, 0.55f * tiers.f2 * accentRoom (f, st, x, y, 0.65f, 0.65f)));
            g.fillEllipse (st.bounds.getX() + (x - 0.65f) * z, st.bounds.getY() + (y - 0.65f) * z, 1.3f * z, 1.3f * z);
        }
    }
}

void MossgroveBiome::paintSocketGlint (const BiomeFrame& f, Pt c, bool, float h, const Clock& clock, const Tiers& tiers) const
{
    // A crescent of moss under the bezel
    const float z = f.zoom;
    yup::Path crescent;
    crescent.moveTo (c + Pt (-3.0f, 1.0f) * z);
    crescent.cubicTo (c + Pt (-2.0f, 3.0f) * z, c.getX(), c.getY() + 3.5f * z, c.getX() + 1.0f * z, c.getY() + 3.0f * z);
    f.g.setStrokeColor (rgb (0x99c739u, (0.85f + 0.10f * clock.wave (12.0, h)) * tiers.f2));
    f.g.setStrokeWidth (0.75f * z);
    f.g.strokePath (crescent);
}

void MossgroveBiome::paintSprouts (const BiomeFrame& f, std::span<const Strand> strands, const Clock& clock, const Tiers& tiers) const
{
    // Pointed 6 x 3 u leaves on alternate sides, each opening and closing by 6 degrees about its stalk
    auto& g = f.g;
    yup::Path leaves, veins;
    for (const auto& strand : strands)
        for (const auto& s : strand.sprouts)
        {
            const float size = f.zoom * strand.scale;
            const Pt along (s.tangent.x, s.tangent.y), out = Pt (-along.getY(), along.getX()) * s.side;
            const float open = (46.0f + 6.0f * clock.wave (15.0, strand.phase + 0.381966f * static_cast<float> (s.index))) * degrees;
            const Seat seat { f.project (s.at) + out * (0.42f * strand.casing), turned (along, s.side * open), 1.0f };
            const auto to = [&] (float x, float y) { return seat.at (x * size, y * size); };
            const auto arc = [&] (Pt c0, Pt c1, Pt end) { leaves.cubicTo (c0, c1.getX(), c1.getY(), end.getX(), end.getY()); };
            leaves.moveTo (to (0.0f, 0.0f));
            arc (to (1.4f, -2.1f), to (3.9f, -1.8f), to (6.0f, 0.0f));
            arc (to (3.9f, 1.8f), to (1.4f, 2.1f), to (0.0f, 0.0f));
            leaves.closeSubPath();
            if (tiers.f3 > 0.0f)
            {
                veins.moveTo (to (0.3f, 0.0f));
                veins.lineTo (to (5.2f, 0.0f));
            }
        }
    if (leaves.isEmpty())
        return;
    g.setFillColor (rgb (isDark() ? 0x9ccb35u : 0x6fa524u, tiers.f2));
    g.fillPath (leaves);
    if (! veins.isEmpty())
    {
        g.setStrokeColor (rgb (0x254719u, tiers.f3));
        g.setStrokeWidth (0.45f * f.zoom);
        g.strokePath (veins);
    }
}

} // namespace tubarig
