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
        "mossgrove.yui", "MossgroveFace", bundles::vines,
        BoxMetrics { 34.0f, 14.0f, 0.0f, 1.0f, 16.0f, 13.0f },  // ports inset: a trunk's bed meets the flat of the edge, not its corner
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

using ecology::Affine;

/** The Mossgrove ramp and its autumn (Light / Dark). */
struct MossColours
{
    std::uint32_t root, blade, sun, outline, fold, shed, tip;
};
MossColours mossColours (bool dark) noexcept
{
    if (dark)
        return { 0x397421u, 0x9ccb35u, 0xf2fa78u, 0x345711u, 0xf6ffa2u, 0xda8326u, 0xffdb64u };
    return { 0x285617u, 0x619a20u, 0xc9e746u, 0x254719u, 0xe6f77eu, 0xa85a19u, 0xe7a32bu };
}

/** a .. b by t, as a colour. */
yup::Color blend (std::uint32_t a, std::uint32_t b, float t, float alpha = 1.0f)
{
    const auto channel = [&] (unsigned shift)
    {
        const auto x = static_cast<float> ((a >> shift) & 0xffu), y = static_cast<float> ((b >> shift) & 0xffu);
        return static_cast<std::uint32_t> (std::lround (std::clamp (x + (y - x) * t, 0.0f, 255.0f)));
    };
    return rgb ((channel (16) << 16) | (channel (8) << 8) | channel (0), alpha);
}

/** A three-stop linear gradient from a to b. */
yup::ColorGradient ramp (CordPoint a, CordPoint b, yup::Color c0, yup::Color c1, yup::Color c2, float mid = 0.55f)
{
    using Stop = yup::ColorGradient::ColorStop;
    const CordPoint m { a.x + (b.x - a.x) * mid, a.y + (b.y - a.y) * mid };
    return yup::ColorGradient (yup::ColorGradient::Linear, { Stop (c0, a.x, a.y, 0.0f), Stop (c1, m.x, m.y, mid), Stop (c2, b.x, b.y, 1.0f) });
}

/** One blade B(10) under m, filled along its axis (root, middle, tip), with its sunlit fold and outline. */
void paintBlade (yup::Graphics& g, const Affine& m, yup::Color c0, yup::Color c1, yup::Color c2, yup::Color fold, yup::Color outline, float outlineWidth)
{
    const auto& book = ecology::shapes();
    yup::Path blade, crease;
    addShape (blade, book.blade, m);
    addShape (crease, book.fold, m);
    g.setFillColorGradient (ramp (m (0.0f, 0.0f), m (10.0f, -1.0f), c0, c1, c2));
    g.fillPath (blade);
    g.setFillColor (fold);
    g.fillPath (crease);
    g.setStrokeColor (outline);
    g.setStrokeWidth (outlineWidth);
    g.strokePath (blade);
}

/** The tiny woodland squirrel: side view, nose right, paws at y ~ 4. Step 7E: bounding to food,
    nibbling it from its forepaws, rising to sniff a box edge, tapping a vine. */
void paintSquirrel (const BiomeFrame& f, const Field& field, const ecology::CritterPose& pose, const critterfx::Act& a, const CordGeometry& geo,
                    const Tiers& tiers, bool dark, float fade, float m)
{
    auto& g = f.g;
    const float alpha = fade * pose.alpha;
    if (alpha <= 0.0f)
        return;
    const float k = pose.scale, sit = pose.rest, moving = 1.0f - pose.rest;
    const CordPoint at { pose.at.x, pose.at.y + pose.bob + 0.6f * sit };
    if (! field.sees (at.x, at.y, 22.0f * k))
        return;
    const auto& book = ecology::shapes();
    const std::uint32_t fur = dark ? 0xed803fu : 0xb54b21u, sunlit = dark ? 0xffb65eu : 0xe98843u, cream = dark ? 0xfff1ccu : 0xffe5b9u;
    const std::uint32_t contour = dark ? 0xffc987u : 0x602c1bu, eye = 0x26151bu;
    const float facing = std::abs (pose.facing) < 0.05f ? (pose.facing < 0.0f ? -0.05f : 0.05f) : pose.facing;
    const Affine M = toScreen (f, at) * Affine::scaling (facing * k, k);
    // Rising to a box edge about the planted rear paw; the head group nibbles, sniffs or looks up
    const float rise = a.box() ? a.W * m : 0.0f;
    const Affine B = M * Affine::translation (-2.4f, 3.7f) * Affine::scaling (1.0f, 1.0f + 0.32f * rise) * Affine::translation (2.4f, -3.7f);
    const float J = a.eating() ? a.J * a.We * m : 0.0f;
    CordPoint headOff { 0.9f * J, 0.65f * J };
    if (rise > 0.0f)
        headOff = { 0.8f * (0.5f + 0.5f * std::cos (tau * 6.0f * a.p)) * rise, -1.7f * rise };
    const Affine H = B * Affine::translation (headOff.x, headOff.y);
    const Affine tail = B * Affine::translation (-3.0f, 2.0f) * Affine::rotation (pose.tail + pose.flick + sit * 8.0f * degrees + 24.0f * degrees * rise)
                      * Affine::translation (3.0f, -2.0f);
    const float stride = std::sin (tau * pose.stride) * (a.sprinting() ? 1.5f : 0.85f) * moving;
    const float swept = a.sprinting() ? -17.0f * degrees * a.run * m : 0.0f;  // ears back on a sprint
    CordPoint front { 3.1f + stride, 3.45f };
    if (a.eating())
        front = { front.x + (7.3f - front.x) * a.We, front.y + (1.3f + 0.5f * J - front.y) * a.We };
    else if (rise > 0.0f)
        front = { front.x + (4.0f - front.x) * a.W, front.y + (1.0f - front.y) * a.W };

    const auto saved = g.saveState();
    g.setOpacity (g.getOpacity() * alpha);
    yup::Path tailPath, body, feet, belly, head, ears, cheek;
    addShape (tailPath, book.tail, tail);
    addCircle (body, B * Affine::translation (-0.6f, 0.45f) * Affine::scaling (4.5f, 3.35f));
    addCircle (body, B * Affine::translation (-2.6f, 1.45f) * Affine::scaling (2.5f, 2.35f));
    addCircle (feet, M * Affine::translation (-2.4f - stride, 3.7f) * Affine::scaling (1.6f, 0.64f));
    addCircle (feet, (a.eating() || rise > 0.0f ? B : M) * Affine::translation (front.x, front.y) * Affine::scaling (1.6f, 0.64f));
    addCircle (belly, B * Affine::translation (0.65f, 1.25f) * Affine::scaling (2.9f, 2.35f));
    addShape (head, book.head, H);
    addShape (ears, book.ear, H * Affine::translation (2.8f, -3.5f) * Affine::rotation (swept) * Affine::translation (-2.8f, 3.5f));
    addShape (ears, book.ear, H * Affine::translation (4.9f, -3.5f) * Affine::rotation (swept) * Affine::translation (-2.8f, 3.5f));
    addCircle (cheek, H * Affine::translation (5.6f, 0.0f) * Affine::scaling (1.77f, 0.83f * (1.0f + 0.32f * J)));

    // The silhouette: a doubled contour under the fills leaves its outer half
    const float line = std::max (0.5f / std::max (0.5f, f.displayScale), 0.55f * f.zoom);
    g.setStrokeJoin (yup::StrokeJoin::Round);
    g.setStrokeColor (rgb (contour));
    g.setStrokeWidth (2.0f * line);
    for (const auto* p : { &tailPath, &body, &feet, &head, &ears })
        g.strokePath (*p);

    const auto inner = tail (-4.0f, -4.0f), outer = tail (-11.0f, -6.0f);
    g.setFillColorGradient (yup::ColorGradient (rgb (fur), inner.x, inner.y, rgb (sunlit), outer.x, outer.y));
    g.fillPath (tailPath);
    yup::Path curl;
    addShape (curl, book.tailCurl, tail);
    g.setStrokeCap (yup::StrokeCap::Round);
    g.setStrokeColor (rgb (sunlit, 0.85f));
    g.setStrokeWidth (0.8f * k * f.zoom);
    g.strokePath (curl);
    if (tiers.f3 > 0.0f)
    {
        yup::Path stripes;
        addShape (stripes, book.tailStripes, tail);
        g.setStrokeColor (rgb (sunlit, tiers.f3));
        g.setStrokeWidth (0.55f * k * f.zoom);
        g.strokePath (stripes);
    }
    g.setFillColor (rgb (fur));
    g.fillPath (feet);
    g.fillPath (body);
    g.fillPath (ears);
    g.fillPath (head);
    g.setFillColor (rgb (cream));
    g.fillPath (belly);
    g.fillPath (cheek);
    // Eye, its glint and the nose
    const float unit = k * f.zoom;
    const auto e = H (5.35f, -1.94f), glint = H (5.13f, -2.17f), nose = H (8.35f, -0.69f);
    g.setFillColor (rgb (eye));
    g.fillEllipse (e.x - 0.86f * unit, e.y - 0.86f * unit, 1.72f * unit, 1.72f * unit);
    g.fillEllipse (nose.x - 0.44f * unit, nose.y - 0.44f * unit, 0.88f * unit, 0.88f * unit);
    g.setFillColor (rgb (0xffffffu));
    g.fillEllipse (glint.x - 0.26f * unit, glint.y - 0.26f * unit, 0.52f * unit, 0.52f * unit);
    if (tiers.f2 > 0.0f)
    {
        yup::Path whiskers;
        for (const auto end : { CordPoint { 9.0f, -0.15f }, CordPoint { 9.0f, 0.75f } })
        {
            whiskers.moveTo (point (H (7.0f, 0.0f)));
            whiskers.lineTo (point (H (end)));
        }
        g.setStrokeColor (rgb (contour, tiers.f2));
        g.setStrokeWidth (std::max (line * 0.5f, 0.26f * f.zoom));
        g.strokePath (whiskers);
    }
    // Tapping a vine: a foreleg reaching from the shoulder to the cable's edge, sliding along it
    if (a.cable() && a.W * a.b > 0.01f)
    {
        constexpr float c = ecology::inspectCableMargin;
        const float t = 1.5f * a.w;
        CordPoint target = critterfx::alongCable (geo, pose, t, c);
        target = { target.x + a.U.x * 1.2f * m * std::sin (tau * 3.0f * a.p), target.y + a.U.y * 1.2f * m * std::sin (tau * 3.0f * a.p) };
        const auto shoulder = point (B (3.5f, 1.5f)), tap = f.project (target);
        const float reach = a.b * a.W;
        const auto paw = shoulder + (tap - shoulder) * reach;
        yup::Path leg, pawPath;
        leg.moveTo (shoulder);
        leg.lineTo (paw);
        auto along = paw - shoulder;
        const float len = std::hypot (along.getX(), along.getY());
        along = len > 1.0e-3f ? along / len : yup::Point<float> (facing < 0.0f ? -1.0f : 1.0f, 0.0f);
        addTurnedEllipse (pawPath, paw, 1.4f * unit, 0.7f * unit, along);
        g.setStrokeCap (yup::StrokeCap::Round);
        g.setStrokeColor (rgb (contour, std::min (1.0f, 3.0f * reach)));
        g.setStrokeWidth (1.4f * unit + 2.0f * line);
        g.strokePath (leg);
        g.strokePath (pawPath);
        g.setStrokeColor (rgb (fur, std::min (1.0f, 3.0f * reach)));
        g.setStrokeWidth (1.4f * unit);
        g.strokePath (leg);
        g.setFillColor (rgb (fur, std::min (1.0f, 3.0f * reach)));
        g.fillPath (pawPath);
    }
    g.setStrokeCap (yup::StrokeCap::Butt);
    g.setStrokeJoin (yup::StrokeJoin::Miter);
}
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
    // Dew on the two hanging root curls (the leaves now light themselves)
    if (tiers.f2 <= 0.0f)
        return;
    auto& g = f.g;
    const float z = f.zoom, W = st.bounds.getWidth() / z;
    for (const bool left : { true, false })
    {
        const float p = left ? h : h + 0.43f;
        const float x = (left ? 12.0f : W - 12.0f) + 0.5f * clock.sway (10.0, p), y = 38.0f;
        g.setFillColor (rgb (0xfaff93u, 0.55f * tiers.f2 * accentRoom (f, st, x, y, 0.65f, 0.65f)));
        g.fillEllipse (st.bounds.getX() + (x - 0.65f) * z, st.bounds.getY() + (y - 0.65f) * z, 1.3f * z, 1.3f * z);
    }
}

void MossgroveBiome::paintBoxOrnaments (const BiomeFrame& f, const BoxPaintState& st, const Clock& clock, const Tiers& tiers) const
{
    const auto* entry = ecologyEntry (st);
    if (entry == nullptr || entry->sites->empty())
        return;
    auto& g = f.g;
    const auto& box = *entry->box;
    const float z = f.zoom, H = box.bounds.height;
    const auto screen = toScreen (f, { box.bounds.x, box.bounds.y });
    const auto& book = ecology::shapes();
    const auto c = mossColours (isDark());
    const float line = std::max (0.5f / std::max (0.5f, f.displayScale), 0.42f * z);

    std::array<yup::Path, 2> blades, fronds;  // top, bottom: each edge has its own light
    yup::Path folds, outlines, broadStems, pairStems, frondSun, ribs, veinsA, veinsB;
    AlphaBatch dew;
    g.setOpacity (g.getOpacity() * tiers.f1);
    for (const auto& site : *entry->sites)
    {
        if (! clearOfSockets (f, st, site))
            continue;
        const auto pose = ecology::poseMoss (site, H, clock.t, clock.motion, f.visuals);
        const auto edge = static_cast<std::size_t> (site.edge == ecology::Edge::top ? 0 : 1);
        const auto stem = screen * pose.stem;
        if (stem.unit() > 0.02f)
        {
            if (pose.frond)
            {
                addShape (fronds[edge], book.frond, stem);
                addShape (frondSun, book.frondSun, stem);
            }
            else
            {
                const bool pair = site.variant == ecology::variant::pair;
                addShape (pair ? pairStems : broadStems, pair ? book.stemPair : book.stemBroad, stem);
            }
        }
        for (int j = 0; j < pose.bladeCount; ++j)
        {
            const auto m = screen * pose.blades[static_cast<std::size_t> (j)];
            if (m.unit() < 0.05f)
                continue;
            if (j == 0 && ! pose.life.released && pose.life.warm > 0.0f)
            {
                // The one about to let go warms to autumn
                const float w = pose.life.warm;
                paintBlade (g, m, blend (c.root, c.shed, w), blend (c.blade, c.shed, w), blend (c.sun, c.tip, w), rgb (c.fold, 0.72f * (1.0f - 0.5f * w)), rgb (c.outline), line);
            }
            else
            {
                addShape (blades[edge], book.blade, m);
                addShape (folds, book.fold, m);
                addShape (outlines, book.blade, m);
            }
            if (tiers.f2 > 0.0f)
            {
                addShape (ribs, book.rib, m);
                addShape (veinsA, book.veinsNear, m);
            }
            if (tiers.f3 > 0.0f)
            {
                addShape (veinsB, book.veinsFar, m);
                if (auto* bead = dew.at (0.85f * tiers.f3 * (0.8f + 0.2f * clock.wave (10.0, site.seed))))
                {
                    const auto d = m (6.2f, -1.6f);
                    const float r = 0.46f * z * site.scale;
                    bead->addCenteredEllipse (d.x, d.y, r, r);
                }
            }
        }
    }

    g.setStrokeCap (yup::StrokeCap::Round);
    g.setStrokeJoin (yup::StrokeJoin::Round);
    g.setStrokeColor (rgb (c.root));
    g.setStrokeWidth (0.95f * 0.88f * z);
    g.strokePath (broadStems);
    g.setStrokeWidth (0.85f * 0.88f * z);
    g.strokePath (pairStems);
    for (std::size_t e = 0; e < 2; ++e)
    {
        if (blades[e].isEmpty() && fronds[e].isEmpty())
            continue;
        const float x = st.bounds.getCenterX();
        const float y0 = e == 0 ? screen (0.0f, 1.0f).y : screen (0.0f, H - 1.0f).y, y1 = e == 0 ? screen (0.0f, -12.0f).y : screen (0.0f, H + 14.0f).y;
        g.setFillColorGradient (ramp ({ x, y0 }, { x, y1 }, rgb (c.root), rgb (c.blade), rgb (c.sun)));
        g.fillPath (fronds[e]);
        g.fillPath (blades[e]);
    }
    g.setFillColor (rgb (c.fold, 0.72f));
    g.fillPath (folds);
    g.setStrokeColor (rgb (c.outline));
    g.setStrokeWidth (line);
    g.strokePath (outlines);
    g.strokePath (fronds[0]);
    g.strokePath (fronds[1]);
    g.setStrokeColor (rgb (c.sun, 0.8f));
    g.setStrokeWidth (0.45f * z);
    g.strokePath (frondSun);
    if (tiers.f2 > 0.0f)
    {
        g.setStrokeColor (rgb (c.outline, tiers.f2));
        g.setStrokeWidth (std::max (line * 0.8f, 0.46f * 0.85f * z));
        g.strokePath (ribs);
        g.setStrokeColor (rgb (c.fold, 0.9f * tiers.f2));
        g.setStrokeWidth (std::max (line * 0.6f, 0.30f * 0.85f * z));
        g.strokePath (veinsA);
    }
    if (tiers.f3 > 0.0f)
    {
        g.setStrokeColor (rgb (c.fold, 0.9f * tiers.f3));
        g.strokePath (veinsB);
        dew.fill (g, 0xfffde0u);
    }
    g.setStrokeCap (yup::StrokeCap::Butt);
    g.setStrokeJoin (yup::StrokeJoin::Miter);
}

void MossgroveBiome::paintBackgroundLife (const BiomeFrame& f, const CordGeometry& geo, const Field& field, const Clock& clock, const Tiers& tiers) const
{
    auto& g = f.g;
    const bool dark = isDark();
    // Its acorns, the squirrel's stars and crumbs, the squirrel; then the leaves fluttering down past it
    constexpr auto kind = ecology::CritterKind::squirrel;
    const auto* pose = stepCritter (f, geo, field, kind, tiers);
    paintCritterFoods (f, field, kind);
    if (pose != nullptr)
    {
        const std::uint32_t gold = dark ? 0xffe384u : 0xbf7812u;
        paintCritterParticles (f, field, kind, gold, gold, critterFade (f) * pose->alpha);
        paintSquirrel (f, field, *pose, critterAct (kind, clock), geo, tiers, dark, critterFade (f), clock.motion);
    }
    if (f.visuals || tiers.f1 <= 0.0f)
        return;
    const auto c = mossColours (dark);
    const auto& book = ecology::shapes();
    const auto canvas = toScreen (f, { 0.0f, 0.0f });
    const float line = std::max (0.5f / std::max (0.5f, f.displayScale), 0.42f * f.zoom);
    for (const auto& e : ecologySites().entries())
    {
        const auto& r = e.box->bounds;
        if (r.x + r.width < field.x0 - 60.0f || r.x > field.x1 + 60.0f || r.y > field.y1 + 20.0f || r.y + r.height + 520.0f < field.y0)
            continue;
        for (const auto& site : *e.sites)
        {
            Affine blade;
            ecology::LeafState life;
            if (! ecology::flyingLeaf (site, { r.x, r.y }, r.height, clock.t, clock.motion, field.y1, blade, life))
                continue;
            const auto centre = blade (5.0f, 0.0f);
            if (! field.sees (centre.x, centre.y, 14.0f))
                continue;
            const auto m = canvas * blade;
            const float a = life.alpha * tiers.f1;
            yup::Path stalk;
            addShape (stalk, book.flutterStalk, m);
            g.setStrokeCap (yup::StrokeCap::Round);
            g.setStrokeColor (rgb (c.shed, a));
            g.setStrokeWidth (0.48f * f.zoom * site.scale);
            g.strokePath (stalk);
            paintBlade (g, m, rgb (c.shed, a), blend (c.shed, c.tip, 0.5f, a), rgb (c.tip, a), rgb (c.fold, 0.5f * a), rgb (c.outline, a), line);
            if (tiers.f2 > 0.0f)
            {
                yup::Path rib;
                addShape (rib, book.rib, m);
                g.setStrokeColor (rgb (c.outline, 0.8f * a * tiers.f2));
                g.setStrokeWidth (0.4f * f.zoom);
                g.strokePath (rib);
            }
            g.setStrokeCap (yup::StrokeCap::Butt);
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
    // Close up only: a leaf on a curved petiole at each uncrowded seat, as long as its room allows
    // (5.5 u when hemmed in, 16-22 u in the open); with room to spare, a companion on a side stem
    if (tiers.f2 <= 0.0f)
        return;
    auto& g = f.g;
    const float z = f.zoom;
    const auto c = mossColours (isDark());
    const auto& book = ecology::shapes();
    const float spray = smoothstep (1.75f, 2.35f, z);
    yup::Path petioles, blades, folds, sideStems, companions, ribs, veins;
    for (const auto& strand : strands)
        for (const auto& s : strand.sprouts)
        {
            const float hSize = std::fmod (strand.phase * 7.31f + 0.618034f * static_cast<float> (s.index), 1.0f);
            const float p = strand.phase + 0.381966f * static_cast<float> (s.index);
            const float L = 5.5f + (16.0f + 6.0f * hSize - 5.5f) * smoothstep (12.0f, 38.0f, s.clearance);
            const Pt along (s.tangent.x, s.tangent.y), out = Pt (-along.getY(), along.getX()) * s.side;
            const Pt root = f.project (s.at) + out * (0.42f * strand.casing);
            const Pt dir = turned (along, s.side * (46.0f + 6.0f * clock.wave (15.0, p)) * degrees);
            // Local -y outward on either side; length in canvas units, width by the cable's family
            const Pt across = Pt (-dir.getY(), dir.getX()) * (-s.side);
            const Affine M = basis (root, dir * z, across * (z * strand.scale));
            addShape (petioles, book.petiole, M);
            const Affine leaf = M * Affine::translation (2.4f, 0.0f) * Affine::scaling (L / 10.0f);
            addShape (blades, book.blade, leaf);
            addShape (folds, book.fold, leaf);
            if (tiers.f3 > 0.0f)
            {
                addShape (ribs, book.rib, leaf);
                addShape (veins, book.veinsNear, leaf);
                addShape (veins, book.veinsFar, leaf);
            }
            if (s.clearance >= 24.0f && spray > 0.0f)
            {
                sideStems.moveTo (point (M (1.2f, -0.5f)));
                const auto c0 = M (2.0f, -0.4f), c1 = M (1.5f, -1.4f), end = M (2.0f, -2.0f);
                sideStems.cubicTo (c0.x, c0.y, c1.x, c1.y, end.x, end.y);
                if (z >= 1.8f)
                    addShape (companions, book.blade, M * Affine::translation (2.0f, -2.0f) * Affine::rotation (-(38.0f + 16.0f * spray) * degrees) * Affine::scaling (0.055f * L));
            }
        }
    if (blades.isEmpty())
        return;
    const float a = tiers.f2;
    g.setStrokeCap (yup::StrokeCap::Round);
    g.setStrokeColor (rgb (c.root, a));
    g.setStrokeWidth (0.78f * z);
    g.strokePath (petioles);
    g.setStrokeWidth (0.55f * z);
    g.setStrokeColor (rgb (c.root, a * spray));
    g.strokePath (sideStems);
    g.setFillColor (rgb (c.blade, a));
    g.fillPath (blades);
    g.setFillColor (rgb (c.blade, a * spray));
    g.fillPath (companions);
    g.setFillColor (rgb (c.sun, 0.72f * a));
    g.fillPath (folds);
    g.setStrokeColor (rgb (c.outline, a));
    g.setStrokeWidth (std::max (0.5f / std::max (0.5f, f.displayScale), 0.42f * z));
    g.strokePath (blades);
    g.setStrokeColor (rgb (c.outline, a * spray));
    g.strokePath (companions);
    if (tiers.f3 > 0.0f)
    {
        g.setStrokeColor (rgb (c.outline, tiers.f3));
        g.setStrokeWidth (0.46f * z);
        g.strokePath (ribs);
        g.setStrokeColor (rgb (c.fold, tiers.f3));
        g.setStrokeWidth (std::min (0.5f, 0.3f * z) );
        g.strokePath (veins);
    }
    g.setStrokeCap (yup::StrokeCap::Butt);
}

void MossgroveBiome::buildTrunk (const BiomeFrame& f, const Trunk& t, const Tiers& tiers, bool over) const
{
    // Vines climbing one trunk: bark under them, and withies tied round it
    const float z = f.zoom;
    const bool dark = isDark();
    if (! over)
    {
        auto bark = trunkBed (f, t, 3.5f), heart = trunkBed (f, t, 2.0f);
        emit (bark, rgb (dark ? 0x2a1a0cu : 0x7a5a35u), 0.0f, yup::StrokeCap::Butt, true);
        emit (heart, rgb (dark ? 0x4d3319u : 0xb08d5cu), 0.0f, yup::StrokeCap::Butt, true);
        return;
    }
    if (tiers.f1 <= 0.0f)
        return;
    yup::Path withy;
    for (float y = t.top + 9.0f;; y += 34.0f)
    {
        // Round the lanes that are still together here
        float left = 1.0e30f, right = -1.0e30f;
        for (const auto& lane : t.lanes)
            if (lane.fork.y > y + 5.0f)
            {
                left = std::min (left, lane.fork.x);
                right = std::max (right, lane.fork.x);
            }
        if (right <= left)
            break;
        if (std::any_of (t.busy.begin(), t.busy.end(), [y] (float at) { return std::abs (at - y) < 9.0f; }))
            continue;
        for (const float turn : { -1.6f, 1.6f })
        {
            const auto a = f.project ({ left - 6.5f, y + turn - 1.0f }), b = f.project ({ right + 6.5f, y + turn + 1.0f });
            withy.moveTo (a);
            withy.cubicTo (a.getX() + 3.0f * z, a.getY() + 2.4f * z, b.getX() - 3.0f * z, b.getY() + 2.4f * z, b.getX(), b.getY());
        }
    }
    auto light = withy;
    emit (withy, rgb (0x2c1a08u, tiers.f1), 3.2f * z, yup::StrokeCap::Round);
    emit (light, rgb (dark ? 0xc99a52u : 0xe2bd7cu, tiers.f1), 1.7f * z, yup::StrokeCap::Round);
}

} // namespace tubarig
