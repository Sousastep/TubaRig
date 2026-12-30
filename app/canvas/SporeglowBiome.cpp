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
        "sporeglow.yui", "SporeglowFace", bundles::mycelium,
        BoxMetrics { 34.0f, 15.0f, 0.5f, 1.0f, 17.0f, 17.0f },  // ports inset: a trunk's bed meets the flat of the edge, not its corner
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

using ecology::Affine;

/** The toadstools' and the moth's colours (Light / Dark). */
struct FungusColours
{
    std::uint32_t crown, rose, rim, stalkLight, stalkFoot, outline, lip, sporePink, sporeCyan;
    std::uint32_t mothCyan, mothRose, lavender, mothContour;
    float glow, aura;
};
FungusColours fungusColours (bool dark) noexcept
{
    if (dark)
        return { 0xffd8ebu, 0xff4caeu, 0xac1686u, 0xfff7e6u, 0xdb69c2u, 0xa62b78u, 0xfff4fdu, 0xff98dcu, 0x6efff2u,
                 0x5bfff7u, 0xff61cau, 0xebc6ffu, 0xffb9edu, 0.36f, 0.28f };
    return { 0xffe0f5u, 0xea328du, 0x8d176eu, 0xfff0dcu, 0xaa3d91u, 0x78175fu, 0xfff6e3u, 0xc02287u, 0x007f92u,
             0x007d91u, 0xc22886u, 0xad7bd3u, 0x532066u, 0.18f, 0.14f };
}

struct CapDraw
{
    Affine m;      // the lip centre C frame, screen px
    float half;    // a
    bool bell;
    float alpha;
};

/** Underside, gills, dome, lip and spots of one cap. `spotCount`: how many of the four (the tumble keeps two). */
void paintCap (const BiomeFrame& f, const CapDraw& cap, const FungusColours& c, const Tiers& tiers, int spotCount)
{
    auto& g = f.g;
    const auto& book = ecology::shapes();
    const auto& m = cap.m;
    const float unit = m.unit(), a = cap.half;
    if (unit < 0.02f)
        return;
    using Stop = yup::ColorGradient::ColorStop;
    // The luminous underside: cream at the centre to rose at the rim
    yup::Path under;
    addCircle (under, m * Affine::scaling (a, 1.65f));
    const auto centre = m (0.0f, 0.0f);
    g.setFillColorGradient (yup::ColorGradient (rgb (c.lip), centre.x, centre.y, rgb (c.rose), centre.x + a * unit, centre.y, yup::ColorGradient::Radial));
    g.fillPath (under);
    if (tiers.f3 > 0.0f)
    {
        yup::Path gills;
        for (const float k : { -0.83f, -0.50f, -0.18f, 0.18f, 0.50f, 0.83f })
        {
            gills.moveTo (point (m (0.0f, -0.55f)));
            gills.lineTo (point (m (a * k, 1.65f * std::sqrt (1.0f - k * k))));
        }
        g.setStrokeColor (rgb (c.outline, 0.8f * tiers.f3));
        g.setStrokeWidth (0.30f * unit);
        g.strokePath (gills);
    }
    // The dome, lit from its crown
    yup::Path dome, lip;
    addShape (dome, cap.bell ? book.bell : book.dome, m);
    addShape (lip, cap.bell ? book.bellLip : book.domeLip, m);
    const auto crown = m (-1.8f, -4.6f);
    const float r = 7.6f * unit;
    g.setFillColorGradient (yup::ColorGradient (yup::ColorGradient::Radial, { Stop (rgb (c.crown), crown.x, crown.y, 0.0f), Stop (rgb (c.rose), crown.x + 0.58f * r, crown.y, 0.58f),
                                                                             Stop (rgb (c.rim), crown.x + r, crown.y, 1.0f) }));
    g.fillPath (dome);
    g.setStrokeColor (rgb (c.outline));
    g.setStrokeWidth (std::max (0.5f / std::max (0.5f, f.displayScale), 0.4f * unit));
    g.strokePath (dome);
    g.setStrokeCap (yup::StrokeCap::Round);
    g.setStrokeColor (rgb (c.lip, 0.95f));
    g.setStrokeWidth (0.55f * unit);
    g.strokePath (lip);
    g.setStrokeCap (yup::StrokeCap::Butt);
    if (tiers.f2 > 0.0f)
    {
        static constexpr std::array<std::array<float, 3>, 4> spots { { { -2.8f, -3.1f, 0.8f }, { 0.3f, -4.7f, 0.7f }, { 2.2f, -2.8f, 0.66f }, { 0.0f, -2.0f, 0.38f } } };
        yup::Path dots;
        const float sx = cap.bell ? 0.57f : 1.0f, sr = cap.bell ? 0.75f : 1.0f;
        for (std::size_t k = 0; k < spots.size() && static_cast<int> (k) < spotCount; ++k)
            addCircle (dots, m * Affine::translation (spots[k][0] * sx, spots[k][1]) * Affine::scaling (spots[k][2] * sr));
        g.setFillColor (rgb (c.lip, 0.92f * tiers.f2));
        g.fillPath (dots);
    }
}

/** The tiny luna moth: head up, wings mirrored about x = 0. */
void paintMoth (const BiomeFrame& f, const Field& field, const ecology::CritterPose& pose, const critterfx::Act& act, const Tiers& tiers,
                const FungusColours& c, float fade, float glow)
{
    auto& g = f.g;
    const float alpha = fade * pose.alpha;
    if (alpha <= 0.0f)
        return;
    const float k = pose.scale;
    // Inspecting a box: a soft cyan pool cast on its edge (an overlay, under the moth)
    if (act.box() && act.W > 0.002f)
    {
        const CordPoint o = act.X (0.0f, 2.0f);
        if (field.sees (o.x, o.y, 6.0f))
        {
            const auto saved = g.saveState();
            g.setOpacity (g.getOpacity() * alpha);
            pool (g, f.project (o), 6.0f * f.zoom, rgb (c.mothCyan, 0.18f * glow * act.b * act.W));
        }
    }
    if (field.sees (pose.at.x, pose.at.y, 14.0f * k) || (act.eating() && field.sees (act.food.x, act.food.y, 6.0f)))
    {
        const auto& book = ecology::shapes();
        const Affine M = toScreen (f, pose.at) * Affine::rotation (pose.bank) * Affine::scaling (k);
        const float unit = k * f.zoom, line = std::max (0.5f / std::max (0.5f, f.displayScale), 0.55f * f.zoom);
        const auto saved = g.saveState();
        g.setOpacity (g.getOpacity() * alpha);
        const auto thorax = M (0.0f, 0.0f);
        // The thorax aura brightens on a sprint
        pool (g, point (thorax), 13.0f * unit, rgb (c.mothCyan, c.aura + (act.sprinting() ? 0.12f * glow * act.run : 0.0f)));
        // Drinking: a cyan proboscis from the head to the drop, a rose pulse running up it
        if (act.eating() && act.We > 0.002f)
        {
            const auto headAt = point (M (0.0f, -3.6f)), drop = f.project (act.food);
            const auto tip = headAt + (drop - headAt) * act.We;
            auto d = tip - headAt;
            const float len = std::hypot (d.getX(), d.getY());
            d = len > 1.0e-3f ? d / len : yup::Point<float> (0.0f, -1.0f);
            const auto ctrl = (headAt + tip) * 0.5f + yup::Point<float> (-d.getY(), d.getX()) * (1.3f * unit);
            yup::Path tube;
            tube.moveTo (headAt);
            tube.quadTo (tip.getX(), tip.getY(), ctrl.getX(), ctrl.getY());
            g.setStrokeCap (yup::StrokeCap::Round);
            g.setStrokeColor (rgb (c.mothCyan, act.We));
            g.setStrokeWidth (std::max (0.5f / std::max (0.5f, f.displayScale), 0.42f * unit));
            g.strokePath (tube);
            const float s = 1.0f - (act.q - std::floor (act.q)), r = 1.0f - s;
            const auto bead = headAt * (r * r) + ctrl * (2.0f * r * s) + tip * (s * s);  // s: 1 at the drop .. 0 at the head
            g.setFillColor (rgb (c.mothRose, act.We));
            g.fillEllipse (bead.getX() - 0.5f * unit, bead.getY() - 0.5f * unit, unit, unit);
            g.setStrokeCap (yup::StrokeCap::Butt);
        }

        struct Wing
        {
            Affine m;
            bool fore;
        };
        const std::array<Wing, 4> wings { { { M * Affine::scaling (pose.hind, 1.0f), false }, { M * Affine::scaling (-pose.hind, 1.0f), false },
                                            { M * Affine::scaling (pose.fore, 1.0f), true }, { M * Affine::scaling (-pose.fore, 1.0f), true } } };
        yup::Path body, tufts, headPath;
        addCircle (body, M * Affine::translation (0.0f, 1.2f) * Affine::scaling (0.94f, 3.35f));
        for (const auto t : { CordPoint { 0.0f, -1.0f }, CordPoint { 0.45f, -0.45f }, CordPoint { -0.45f, -0.45f } })
            addCircle (tufts, M * Affine::translation (t.x, t.y) * Affine::scaling (0.95f));
        addCircle (headPath, M * Affine::translation (0.0f, -2.45f) * Affine::scaling (1.24f));

        // Silhouette under everything
        g.setStrokeJoin (yup::StrokeJoin::Round);
        g.setStrokeColor (rgb (c.mothContour));
        g.setStrokeWidth (2.0f * line);
        for (const auto& w : wings)
        {
            yup::Path p;
            addShape (p, w.fore ? book.fore : book.hind, w.m);
            g.strokePath (p);
        }
        g.strokePath (body);
        g.strokePath (headPath);
        // Hind pair then fore pair: cyan to rose outward, reversed on the hind wings
        for (const auto& w : wings)
        {
            yup::Path p;
            addShape (p, w.fore ? book.fore : book.hind, w.m);
            const auto a = w.m (0.7f, 0.0f), b = w.fore ? w.m (10.0f, -5.0f) : w.m (5.0f, 9.0f);
            g.setFillColorGradient (yup::ColorGradient (rgb (w.fore ? c.mothCyan : c.mothRose), a.x, a.y, rgb (w.fore ? c.mothRose : c.mothCyan), b.x, b.y));
            g.fillPath (p);
            if (tiers.f2 > 0.0f && w.fore)
            {
                yup::Path spot, centre;
                addCircle (spot, w.m * Affine::translation (5.9f, -2.2f) * Affine::scaling (1.1f));
                addCircle (centre, w.m * Affine::translation (5.9f, -2.2f) * Affine::scaling (0.56f));
                g.setFillColor (rgb (0x492054u, tiers.f2));
                g.fillPath (spot);
                g.setFillColor (rgb (c.lip, tiers.f2));
                g.fillPath (centre);
            }
            if (tiers.f3 > 0.0f)
            {
                if (w.fore)
                {
                    yup::Path crescent;
                    crescent.moveTo (point (w.m (4.4f, -3.4f)));
                    const auto c0 = w.m (5.2f, -4.4f), c1 = w.m (6.8f, -4.3f), end = w.m (7.4f, -3.0f);
                    crescent.cubicTo (c0.x, c0.y, c1.x, c1.y, end.x, end.y);
                    g.setStrokeColor (rgb (c.mothCyan, tiers.f3));
                    g.setStrokeWidth (0.34f * unit);
                    g.strokePath (crescent);
                }
                else
                {
                    yup::Path ring;
                    addCircle (ring, w.m * Affine::translation (3.8f, 2.5f) * Affine::scaling (0.69f));
                    g.setFillColor (rgb (c.lip, 0.9f * tiers.f3));
                    g.fillPath (ring);
                    g.setStrokeColor (rgb (c.mothRose, tiers.f3));
                    g.setStrokeWidth (0.3f * unit);
                    g.strokePath (ring);
                }
            }
        }
        // Fuzzy lavender body, round head, plum eyes, feathery antennae
        g.setFillColor (rgb (c.lavender));
        g.fillPath (body);
        g.fillPath (tufts);
        g.fillPath (headPath);
        g.setFillColor (rgb (0x492054u));
        for (const float side : { -1.0f, 1.0f })
        {
            const auto e = M (0.72f * side, -2.8f);
            g.fillEllipse (e.x - 0.42f * unit, e.y - 0.42f * unit, 0.84f * unit, 0.84f * unit);
        }
        yup::Path feelers;
        for (const float side : { -1.0f, 1.0f })
        {
            const Affine m = M * Affine::scaling (side, 1.0f);
            addShape (feelers, book.feeler, m);
            const RouteCurve curve { { 0.45f, -3.0f }, { 1.0f, -4.0f }, { 2.5f, -5.0f }, { 3.0f, -5.6f } };
            for (const float t : { 0.38f, 0.62f, 0.86f })
            {
                const auto p = curve.at (t), d = curve.direction (t);
                for (const float across : { -1.0f, 1.0f })
                {
                    feelers.moveTo (point (m (p)));
                    feelers.lineTo (point (m (p.x + (d.y * across - d.x * 0.3f) * 0.7f, p.y + (-d.x * across - d.y * 0.3f) * 0.7f)));
                }
            }
        }
        g.setStrokeCap (yup::StrokeCap::Round);
        g.setStrokeColor (rgb (c.mothContour));
        g.setStrokeWidth (std::max (0.5f / std::max (0.5f, f.displayScale), 0.34f * unit));
        g.strokePath (feelers);
        g.setStrokeCap (yup::StrokeCap::Butt);
        g.setStrokeJoin (yup::StrokeJoin::Miter);
    }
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

void SporeglowBiome::paintEdgeAccents (const BiomeFrame&, const BoxPaintState&, float, const Clock&, const Tiers&) const
{
    // The fixed caps' pools of light are gone with the caps: each generated toadstool carries its own glow
}

void SporeglowBiome::paintBoxOrnaments (const BiomeFrame& f, const BoxPaintState& st, const Clock& clock, const Tiers& tiers) const
{
    const auto* entry = ecologyEntry (st);
    if (entry == nullptr || entry->sites->empty())
        return;
    auto& g = f.g;
    const auto& box = *entry->box;
    const float z = f.zoom, H = box.bounds.height;
    const auto screen = toScreen (f, { box.bounds.x, box.bounds.y });
    const auto c = fungusColours (isDark());
    const auto& book = ecology::shapes();
    g.setOpacity (g.getOpacity() * tiers.f1);

    yup::Path stalks;
    std::array<CapDraw, 16> caps {};
    std::size_t capCount = 0;
    for (const auto& site : *entry->sites)
    {
        if (! clearOfSockets (f, st, site))
            continue;
        const auto pose = ecology::poseSpore (site, H, clock.t, clock.motion, f.visuals);
        if (pose.life.grow < 0.02f)
            continue;
        // Glow first: a breathing rose pool under the cap
        const float breathe = 0.84f + 0.16f * std::sin (tau * static_cast<float> (std::fmod (clock.t / 8.0 + static_cast<double> (site.phase), 1.0)));
        const auto glowAt = screen (pose.glow);
        pool (g, point (glowAt), pose.glowRadius * z, rgb (c.rose, c.glow * breathe * clock.glow));
        addShape (stalks, pose.bell ? book.bellStalk : book.stalk, screen * pose.stalk);
        if (pose.baby)
            addShape (stalks, book.stalk, screen * pose.babyStalk);
        if (pose.capAttached && capCount < caps.size())
            caps[capCount++] = { screen * pose.cap, pose.half, pose.bell, 1.0f };
        if (pose.baby && capCount < caps.size())
            caps[capCount++] = { screen * pose.babyCap, 5.4f, false, 1.0f };
    }
    if (! stalks.isEmpty())
    {
        const float x = st.bounds.getCenterX(), top = screen (0.0f, -10.0f).y, foot = screen (0.0f, 0.5f).y;
        g.setFillColorGradient (yup::ColorGradient (rgb (c.stalkLight), x, top, rgb (c.stalkFoot), x, foot));
        g.fillPath (stalks);
        g.setStrokeColor (rgb (c.outline, 0.8f));
        g.setStrokeWidth (std::max (0.5f / std::max (0.5f, f.displayScale), 0.3f * z));
        g.strokePath (stalks);
    }
    for (std::size_t i = 0; i < capCount; ++i)
        paintCap (f, caps[i], c, tiers, 4);
}

void SporeglowBiome::paintBackgroundLife (const BiomeFrame& f, const CordGeometry& geo, const Field& field, const Clock& clock, const Tiers& tiers) const
{
    auto& g = f.g;
    const auto c = fungusColours (isDark());
    // Its nectar drops, the moth's dust, spores and stars, the moth; then caps tumbling to the floor
    constexpr auto kind = ecology::CritterKind::moth;
    const auto* pose = stepCritter (f, geo, field, kind, tiers);
    paintCritterFoods (f, field, kind);
    if (pose != nullptr)
    {
        paintCritterParticles (f, field, kind, c.sporePink, c.sporeCyan, critterFade (f) * pose->alpha);
        paintMoth (f, field, *pose, critterAct (kind, clock), tiers, c, critterFade (f), clock.glow);
    }
    if (f.visuals || tiers.f1 <= 0.0f)
        return;
    const auto canvas = toScreen (f, { 0.0f, 0.0f });
    std::array<AlphaBatch, 2> spores;
    for (const auto& e : ecologySites().entries())
    {
        const auto& r = e.box->bounds;
        if (r.x + r.width < field.x0 - 60.0f || r.x > field.x1 + 60.0f || r.y - 20.0f > field.y1 || r.y + 160.0f < field.y0)
            continue;
        for (const auto& site : *e.sites)
        {
            ecology::Affine cap;
            ecology::CapState life;
            if (ecology::tumblingCap (site, { r.x, r.y }, r.height, clock.t, clock.motion, cap, life))
            {
                const auto centre = cap (0.0f, -3.0f);
                if (field.sees (centre.x, centre.y, 12.0f))
                {
                    const auto m = canvas * cap;
                    const auto saved = g.saveState();
                    g.setOpacity (g.getOpacity() * life.alpha * tiers.f1);
                    pool (g, point (m (0.0f, 0.9f)), 5.0f * f.zoom * site.scale, rgb (c.rose, c.glow * clock.glow));
                    yup::Path stub;
                    addShape (stub, ecology::shapes().stub, m);
                    g.setFillColor (rgb (c.stalkLight));
                    g.fillPath (stub);
                    paintCap (f, { m, site.variant == ecology::variant::bell ? 4.5f : 5.4f, site.variant == ecology::variant::bell, 1.0f }, c, tiers, 2);
                }
            }
            std::array<ecology::Spore, 8> puff {};
            const int n = ecology::sporePuff (site, { r.x, r.y }, r.height, clock.t, clock.motion, puff);
            for (int k = 0; k < n; ++k)
            {
                const auto& sp = puff[static_cast<std::size_t> (k)];
                if (! field.sees (sp.at.x, sp.at.y, 2.0f))
                    continue;
                if (auto* p = spores[sp.cyan ? 1 : 0].at (sp.alpha * tiers.f1))
                {
                    const auto at = f.project (sp.at);
                    const float rr = sp.radius * f.zoom;
                    p->addCenteredEllipse (at, rr, rr);
                }
            }
        }
    }
    spores[0].fill (g, c.sporePink);
    spores[1].fill (g, c.sporeCyan);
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

void SporeglowBiome::buildTrunk (const BiomeFrame& f, const Trunk& t, const Tiers& tiers, bool over) const
{
    // A mycelial cord: hyphae in one glowing sheath, each budding off at a bright node
    const float z = f.zoom;
    const bool dark = isDark();
    if (! over)
    {
        auto glow = trunkBed (f, t, 6.5f), sheath = trunkBed (f, t, 2.2f);
        emit (glow, rgb (dark ? 0xff4caeu : 0xc02287u, dark ? 0.13f : 0.10f), 0.0f, yup::StrokeCap::Butt, true);
        emit (sheath, rgb (dark ? 0x7a2a8cu : 0xe9b4e0u, 0.6f), 0.0f, yup::StrokeCap::Butt, true);
        return;
    }
    if (tiers.f1 <= 0.0f)
        return;
    yup::Path halos, nodes, cores;
    for (const auto& lane : t.lanes)
    {
        if (lane.faded || std::any_of (t.busy.begin(), t.busy.end(), [&lane] (float at) { return std::abs (at - lane.fork.y) < 7.0f; }))
            continue;
        const auto c = f.project (lane.fork);
        halos.addCenteredEllipse (c, 5.2f * z, 6.4f * z);
        nodes.addCenteredEllipse (c, 2.9f * z, 4.0f * z);
        cores.addCenteredEllipse (c, 1.2f * z, 2.0f * z);
    }
    emit (halos, rgb (0xff61cau, 0.22f * tiers.f1), 0.0f, yup::StrokeCap::Butt, true);
    emit (nodes, t.colour.withAlpha (tiers.f1), 0.0f, yup::StrokeCap::Butt, true);
    emit (cores, rgb (0xfff3fcu, tiers.f1), 0.0f, yup::StrokeCap::Butt, true);
}

} // namespace tubarig
