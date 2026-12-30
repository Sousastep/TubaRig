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
        "clearwater.yui", "ClearwaterFace", bundles::river,
        BoxMetrics { 34.0f, 14.0f, 0.0f, 1.0f, 12.0f, 15.0f },  // ports inset: a trunk's bed meets the flat of the edge, not its corner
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

using ecology::Affine;

/** The water's and the koi's colours (Light / Dark). */
struct WaterColours
{
    std::uint32_t sea, deep, foam, contour;
    std::uint32_t pearl, coral, gold, koiContour, shadow;
    float shadowAlpha;
};
WaterColours waterColours (bool dark) noexcept
{
    if (dark)
        return { 0x12dcedu, 0x0579c5u, 0xbafffcu, 0x51e8ffu, 0xfffdf3u, 0xff7951u, 0xffd26au, 0x81f5ffu, 0x001825u, 0.36f };
    return { 0x00b9cdu, 0x0c94ccu, 0xeeffffu, 0x006387u, 0xfff9e9u, 0xdf4829u, 0xed9b21u, 0x075875u, 0x003b58u, 0.19f };
}

float hairline (const BiomeFrame& f, float width) noexcept { return std::max (0.5f / std::max (0.5f, f.displayScale), width * f.zoom); }

/** A drop's water: foam at its lower right through sea to deep, about `light` (screen px). */
yup::ColorGradient water (const WaterColours& c, CordPoint light, float radius, float alpha)
{
    using Stop = yup::ColorGradient::ColorStop;
    return yup::ColorGradient (yup::ColorGradient::Radial, { Stop (rgb (c.foam, alpha), light.x, light.y, 0.0f), Stop (rgb (c.sea, 0.78f * alpha), light.x + 0.55f * radius, light.y, 0.55f),
                                                            Stop (rgb (c.deep, 0.52f * alpha), light.x + radius, light.y, 1.0f) });
}

/** The upper half of an ellipse, left to right. */
void addUpperArc (yup::Path& p, yup::Point<float> c, float rx, float ry)
{
    constexpr float k = 0.5522848f;
    p.moveTo (c.getX() - rx, c.getY());
    p.cubicTo (c.getX() - rx, c.getY() - k * ry, c.getX() - k * rx, c.getY() - ry, c.getX(), c.getY() - ry);
    p.cubicTo (c.getX() + k * rx, c.getY() - ry, c.getX() + rx, c.getY() - k * ry, c.getX() + rx, c.getY());
}

/** The koi's body frame: stations along its bent spine (screen px). */
struct KoiFrame
{
    std::array<yup::Point<float>, 8> at {}, normal {}, aft {};
    float unit = 1.0f;

    KoiFrame (const BiomeFrame& f, const ecology::CritterPose& pose)
    {
        unit = pose.scale * f.zoom;
        for (std::size_t i = 0; i < at.size(); ++i)
            at[i] = f.project (pose.spine[i]);
        for (std::size_t i = 0; i < at.size(); ++i)
        {
            const auto a = at[i == 0 ? 0 : i - 1], b = at[i + 1 < at.size() ? i + 1 : i];
            auto d = a - b;
            const float len = std::hypot (d.getX(), d.getY());
            d = len > 1.0e-4f ? d / len : yup::Point<float> (1.0f, 0.0f);
            aft[i] = -d;
            normal[i] = { -d.getY(), d.getX() };
        }
    }
    /** (s, transverse) in drawing units to screen. */
    yup::Point<float> map (float s, float t) const
    {
        const auto& st = ecology::koiStations;
        std::size_t i = 0;
        while (i + 2 < st.size() && s > st[i + 1])
            ++i;
        const float span = st[i + 1] - st[i], u = span > 0.0f ? (s - st[i]) / span : 0.0f;
        const auto p = at[i] + (at[i + 1] - at[i]) * u;
        auto n = normal[i] + (normal[i + 1] - normal[i]) * std::clamp (u, 0.0f, 1.0f);
        const float len = std::hypot (n.getX(), n.getY());
        n = len > 1.0e-4f ? n / len : normal[i];
        // Past the last station the spine runs on straight
        const float beyond = std::max (0.0f, s - st.back());
        return p + aft.back() * (beyond * unit * (i + 2 >= st.size() ? 1.0f : 0.0f)) + n * (t * unit);
    }
    Affine frameAt (std::size_t i) const { return basis (at[i], aft[i] * unit, normal[i] * unit); }
};

/** A drawing in (s, transverse) units, each control point through the bent spine. */
void addMapped (yup::Path& p, const ecology::Shape& shape, const KoiFrame& k, const Affine& local)
{
    std::size_t j = 0;
    const auto map = [&] (CordPoint q) { const auto r = local (q); return k.map (r.x, r.y); };
    for (const auto op : shape.ops)
    {
        switch (op)
        {
            case ecology::Shape::Op::move: p.moveTo (map (shape.points[j++])); break;
            case ecology::Shape::Op::line: p.lineTo (map (shape.points[j++])); break;
            case ecology::Shape::Op::cubic:
            {
                const auto c0 = map (shape.points[j]), c1 = map (shape.points[j + 1]), end = map (shape.points[j + 2]);
                p.cubicTo (c0, c1.getX(), c1.getY(), end.getX(), end.getY());
                j += 3;
                break;
            }
            case ecology::Shape::Op::close: p.closeSubPath(); break;
        }
    }
}

/** The tiny sunlit koi: spine-bent pearl body, coral saddle, gold flank, fins and a forked tail. */
void paintKoi (const BiomeFrame& f, const Field& field, const ecology::CritterPose& pose, const critterfx::Act& act, const Tiers& tiers,
               const WaterColours& c, float fade, double t, float m, float glow)
{
    auto& g = f.g;
    const float alpha = fade * pose.alpha;
    if (alpha <= 0.0f)
        return;
    const auto mid = pose.spine[4];
    const auto saved = g.saveState();
    g.setOpacity (g.getOpacity() * alpha);
    // Each bite stirs one ring round the pellet (an overlay, under the koi)
    if (act.eating() && act.We > 0.002f && field.sees (act.food.x, act.food.y, 10.0f))
    {
        const auto tune = ecology::critterTuning (ecology::CritterKind::koi);
        const auto n = static_cast<float> (tune.bites);
        yup::Path rings;
        float ringAlpha = 0.0f;
        for (int i = 0; i < tune.bites; ++i)
        {
            const float ei = 0.12f + 0.72f * (static_cast<float> (i) + 0.5f) / n;
            const float u = (act.e - ei) * tune.eatSeconds / 0.5f;
            if (u <= 0.0f || u >= 1.0f)
                continue;
            const auto at = f.project (act.food);
            const float r = (2.0f + 6.0f * m * u) * f.zoom;
            rings.addCenteredEllipse (at, r, r);
            ringAlpha = std::max (ringAlpha, 0.48f * glow * envelope (u));
        }
        if (! rings.isEmpty())
        {
            g.setStrokeColor (rgb (c.foam, ringAlpha));
            g.setStrokeWidth (hairline (f, 0.5f));
            g.strokePath (rings);
        }
    }
    if (field.sees (mid.x, mid.y, 30.0f * pose.scale))
    {
        const auto& book = ecology::shapes();
        const KoiFrame k (f, pose);
        const float unit = k.unit;

        // The body: nose, down one flank, round the wrist and back up the other, as smooth cubics
        std::array<yup::Point<float>, 15> loop {};
        loop[0] = k.at[0];
        for (std::size_t i = 1; i < 8; ++i)
        {
            const float w = ecology::koiHalfWidths[i] * unit;
            loop[i] = k.at[i] + k.normal[i] * w;
            loop[15 - i] = k.at[i] - k.normal[i] * w;
        }
        yup::Path body;
        const std::size_t n = loop.size();
        body.moveTo (loop[0]);
        for (std::size_t i = 0; i < n; ++i)
        {
            const auto p0 = loop[(i + n - 1) % n], p1 = loop[i], p2 = loop[(i + 1) % n], p3 = loop[(i + 2) % n];
            const auto c0 = p1 + (p2 - p0) / 6.0f, c1 = p2 - (p3 - p1) / 6.0f;
            body.cubicTo (c0, c1.getX(), c1.getY(), p2.getX(), p2.getY());
        }
        body.closeSubPath();

        // Fins: pectorals mirrored across the spine, fluttering; twin tail lobes from the wrist
        yup::Path fins, tailFin, rays;
        for (const float side : { 1.0f, -1.0f })
        {
            const Affine local = Affine::scaling (1.0f, side) * Affine::translation (5.0f, 2.5f) * Affine::rotation (pose.fin) * Affine::translation (-5.0f, -2.5f);
            addMapped (fins, book.pectoral, k, local);
            if (tiers.f3 > 0.0f)
            {
                const RouteCurve outer { { 5.0f, 2.5f }, { 6.0f, 5.8f }, { 9.0f, 6.4f }, { 10.0f, 5.4f } };
                for (const float u : { 0.35f, 0.55f, 0.75f })
                {
                    const auto a = local ({ 5.0f, 2.5f }), b = local (outer.at (u));
                    rays.moveTo (k.map (a.x, a.y));
                    rays.lineTo (k.map (b.x, b.y));
                }
            }
            const Affine tail = k.frameAt (7) * Affine::rotation (pose.sweep) * Affine::scaling (1.0f, side);
            addShape (tailFin, book.tailLobe, tail);
            if (tiers.f3 > 0.0f)
                for (const auto end : { CordPoint { 3.4f, 2.4f }, CordPoint { 4.8f, 3.4f }, CordPoint { 5.6f, 3.9f } })
                {
                    rays.moveTo (point (tail (0.2f, 0.3f)));
                    rays.lineTo (point (tail (end.x * 0.75f, end.y * 0.75f)));
                }
        }

        // Its soft shadow on the bed below
        {
            const auto shadowSaved = g.saveState();
            g.addTransform (yup::AffineTransform::translation (1.4f * f.zoom, 2.2f * f.zoom));
            g.setFeather (1.6f * f.zoom);
            g.setFillColor (rgb (c.shadow, c.shadowAlpha));
            g.fillPath (body);
            g.fillPath (fins);
            g.fillPath (tailFin);
            g.setFeather (0.0f);
        }
        const auto root = k.map (6.0f, 0.0f), tip = k.map (10.0f, 5.0f);
        g.setFillColorGradient (yup::ColorGradient (rgb (c.gold, 0.62f), root.getX(), root.getY(), rgb (c.pearl, 0.62f), tip.getX(), tip.getY()));
        g.fillPath (fins);
        const auto wrist = k.at[7], fork = point (k.frameAt (7) (6.0f, 0.0f));
        g.setFillColorGradient (yup::ColorGradient (rgb (c.gold, 0.62f), wrist.getX(), wrist.getY(), rgb (c.pearl, 0.62f), fork.getX(), fork.getY()));
        g.fillPath (tailFin);
        g.setStrokeJoin (yup::StrokeJoin::Round);
        g.setStrokeColor (rgb (c.koiContour, 0.8f));
        g.setStrokeWidth (std::max (0.5f / std::max (0.5f, f.displayScale), 0.38f * unit));
        g.strokePath (fins);
        g.strokePath (tailFin);
        if (tiers.f3 > 0.0f)
        {
            g.setStrokeColor (rgb (c.gold, 0.7f * tiers.f3));
            g.setStrokeWidth (0.24f * unit);
            g.strokePath (rays);
        }

        g.setFillColor (rgb (c.pearl));
        g.fillPath (body);
        {
            // Markings carried by the bent body
            const auto inside = g.saveState();
            g.setClipPath (body);
            yup::Path coral;
            for (const auto& e : { std::array<float, 4> { 3.0f, -1.0f, 2.2f, 1.75f }, std::array<float, 4> { 8.6f, 0.8f, 3.25f, 2.6f }, std::array<float, 4> { 14.0f, -0.75f, 1.8f, 1.65f } })
                addCircle (coral, basis (k.map (e[0], e[1]), k.aft[std::min<std::size_t> (7, static_cast<std::size_t> (e[0] / 3.0f))] * unit,
                                         k.normal[std::min<std::size_t> (7, static_cast<std::size_t> (e[0] / 3.0f))] * unit) * Affine::scaling (e[2], e[3]));
            g.setFillColor (rgb (c.coral));
            g.fillPath (coral);
            yup::Path crescent;
            crescent.moveTo (k.map (3.0f, -1.95f));
            for (const float s : { 6.0f, 9.0f, 12.0f, 14.0f })
            {
                const float w = std::max (0.5f, 0.62f * (s < 6.5f ? 3.45f : (s < 10.5f ? 2.8f : 1.6f)));
                crescent.lineTo (k.map (s, -w - 0.6f));
            }
            g.setStrokeCap (yup::StrokeCap::Round);
            g.setStrokeColor (rgb (c.gold, 0.85f));
            g.setStrokeWidth (0.9f * unit);
            g.strokePath (crescent);
            if (tiers.f2 > 0.0f)
            {
                // Staggered scale arcs with a highlight travelling down the body
                AlphaBatch scales;
                for (int row = 0; row < 3; ++row)
                    for (float s = 6.0f + 0.8f * static_cast<float> (row % 2); s <= 14.0f; s += 1.6f)
                    {
                        const float across = (static_cast<float> (row) - 1.0f) * 1.1f;
                        const float travel = 0.5f + 0.5f * std::sin (tau * static_cast<float> (std::fmod (t * 0.8 - static_cast<double> (s) / 10.0, 1.0)));
                        if (auto* path = scales.at ((0.25f + 0.35f * travel) * tiers.f2))
                        {
                            const auto a = k.map (s, across - 0.8f), apex = k.map (s + 0.8f, across), b = k.map (s, across + 0.8f);
                            path->moveTo (a);
                            path->quadTo (b.getX(), b.getY(), apex.getX(), apex.getY());
                        }
                    }
                scales.stroke (g, 0xffffffu, 0.26f * unit);
            }
        }
        g.setStrokeColor (rgb (c.koiContour));
        g.setStrokeWidth (std::max (0.5f / std::max (0.5f, f.displayScale), 0.55f * f.zoom));
        g.strokePath (body);
        // Cute dark eyes with white glints
        for (const float side : { -1.0f, 1.0f })
        {
            const auto e = k.map (2.7f, 2.15f * side);
            g.setFillColor (rgb (0x112339u));
            g.fillEllipse (e.getX() - 0.64f * unit, e.getY() - 0.64f * unit, 1.28f * unit, 1.28f * unit);
            g.setFillColor (rgb (0xffffffu));
            g.fillEllipse (e.getX() - 0.36f * unit, e.getY() - 0.4f * unit, 0.42f * unit, 0.42f * unit);
        }
        // Eating: the mouth opens at the nose with each bite, dark inside a gold lip
        if (act.eating() && act.We > 0.002f)
        {
            const float J = act.J * m;
            yup::Path mouth;
            addTurnedEllipse (mouth, k.at[0], (0.32f + 0.65f * J) * unit, (0.65f + 0.6f * J) * unit, -k.aft[0]);
            g.setFillColor (rgb (0x112339u, act.We));
            g.fillPath (mouth);
            g.setStrokeColor (rgb (c.gold, act.We));
            g.setStrokeWidth (hairline (f, 0.35f * pose.scale));
            g.strokePath (mouth);
        }
        g.setStrokeCap (yup::StrokeCap::Butt);
        g.setStrokeJoin (yup::StrokeJoin::Miter);
    }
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
    // A streak sliding along the waterline (the drops below carry their own light)
    auto& g = f.g;
    const float z = f.zoom, W = st.bounds.getWidth() / z;
    const float x = 0.5f * W + std::max (0.0f, 0.5f * W - 12.0f) * clock.sway (10.0, h), y = 1.8f;
    g.setFillColor (rgb (0xffffffu, 0.58f * clock.glow * tiers.f1 * accentRoom (f, st, x, y, 4.0f, 0.325f)));
    g.fillRoundedRect (st.bounds.getX() + (x - 4.0f) * z, st.bounds.getY() + (y - 0.325f) * z, 8.0f * z, 0.65f * z, 0.325f * z);
}

void ClearwaterBiome::paintBoxOrnaments (const BiomeFrame& f, const BoxPaintState& st, const Clock& clock, const Tiers& tiers) const
{
    const auto* entry = ecologyEntry (st);
    if (entry == nullptr || entry->sites->empty())
        return;
    auto& g = f.g;
    const auto& box = *entry->box;
    const float H = box.bounds.height;
    const auto screen = toScreen (f, { box.bounds.x, box.bounds.y });
    const auto c = waterColours (isDark());
    g.setOpacity (g.getOpacity() * tiers.f1);

    yup::Path contours, crescents, glints;
    AlphaBatch beads;
    ecology::Shape drop;
    for (const auto& site : *entry->sites)
    {
        if (! clearOfSockets (f, st, site))
            continue;
        const auto frame = screen * ecology::waterFrame (site, H);
        const float unit = frame.unit();
        if (site.variant == ecology::variant::micro)
        {
            // Condensation on the top shoulder: three round microbeads
            for (const auto& b : { ecology::Bead { { -2.2f, 1.0f }, 0.68f, 1.0f }, ecology::Bead { { 0.0f, 1.2f }, 1.0f, 1.0f }, ecology::Bead { { 1.9f, 0.9f }, 0.52f, 1.0f } })
            {
                if (auto* p = beads.at (0.9f))
                    addCircle (*p, frame * Affine::translation (b.at.x, b.at.y) * Affine::scaling (b.radius));
                const auto gl = frame (b.at.x + 0.3f * b.radius, b.at.y + 0.3f * b.radius);
                glints.addCenteredEllipse (gl.x, gl.y, 0.22f * unit, 0.22f * unit);
            }
            continue;
        }
        const auto d = ecology::evalDroplet (site, H, clock.t, f.visuals);
        float lensAlpha = 1.0f;
        if (d.phase == ecology::DropState::Phase::condense)
        {
            for (const auto& b : ecology::microBeads (d))
                if (b.radius > 0.01f)
                    if (auto* p = beads.at (0.9f * b.alpha))
                        addCircle (*p, frame * Affine::translation (b.at.x, b.at.y) * Affine::scaling (b.radius));
            lensAlpha = ecology::smooth (0.45f, 1.0f, d.v);
        }
        ecology::hangingDrop (d, drop);
        if (drop.empty() || lensAlpha <= 0.01f)
            continue;
        const float size = d.scale / std::max (0.05f, site.scale);
        yup::Path lens;
        addShape (lens, drop, frame);
        g.setFillColorGradient (water (c, frame (1.2f * size, 2.8f * size), 4.4f * size * unit, lensAlpha));
        g.fillPath (lens);
        addShape (contours, drop, frame);
        // The white crescent slides a little along the upper left; a foam glint on the right
        const float neck = d.phase == ecology::DropState::Phase::neck ? ecology::smooth (0.0f, 1.0f, d.v) : 0.0f;
        if (neck < 0.9f)
        {
            const float slide = 0.32f * std::sin (tau * ecology::cycle (clock.t, 6.0, site.seed));
            const auto local = Affine::translation (slide * size, 0.0f) * Affine::scaling (size * (1.0f - 0.5f * neck));
            const auto m = frame * local;
            crescents.moveTo (point (m (-2.5f, 0.45f)));
            const auto c0 = m (-2.5f, 1.5f), c1 = m (-1.9f, 2.3f), end = m (-1.0f, 2.6f);
            crescents.cubicTo (c0.x, c0.y, c1.x, c1.y, end.x, end.y);
            const auto gl = frame (1.6f * size, 1.5f * size + 2.0f * neck);
            glints.addCenteredEllipse (gl.x, gl.y, 0.38f * unit, 0.38f * unit);
        }
    }
    beads.fill (g, c.sea);
    g.setStrokeColor (rgb (c.contour));
    g.setStrokeWidth (hairline (f, 0.45f));
    g.strokePath (contours);
    g.setStrokeCap (yup::StrokeCap::Round);
    g.setStrokeColor (rgb (0xffffffu, 0.9f));
    g.setStrokeWidth (hairline (f, 0.55f));
    g.strokePath (crescents);
    g.setStrokeCap (yup::StrokeCap::Butt);
    g.setFillColor (rgb (c.foam));
    g.fillPath (glints);
}

void ClearwaterBiome::paintBackgroundLife (const BiomeFrame& f, const CordGeometry& geo, const Field& field, const Clock& clock, const Tiers& tiers) const
{
    auto& g = f.g;
    const auto c = waterColours (isDark());
    // Its pellets, the koi's bubbles and ripples, the koi; then falling drops and the rings they make
    constexpr auto kind = ecology::CritterKind::koi;
    const auto* pose = stepCritter (f, geo, field, kind, tiers);
    paintCritterFoods (f, field, kind);
    if (pose != nullptr)
    {
        paintCritterParticles (f, field, kind, c.foam, c.foam, critterFade (f) * pose->alpha);
        paintKoi (f, field, *pose, critterAct (kind, clock), tiers, c, critterFade (f), clock.t, clock.motion, clock.glow);
    }
    if (f.visuals || tiers.f1 <= 0.0f)
        return;
    const auto canvas = toScreen (f, { 0.0f, 0.0f });
    ecology::Shape shape;
    AlphaBatch rings, foam;
    for (const auto& e : ecologySites().entries())
    {
        const auto& r = e.box->bounds;
        if (r.x + r.width < field.x0 - 20.0f || r.x > field.x1 + 20.0f || r.y > field.y1 + 10.0f || r.y + r.height + 60.0f < field.y0)
            continue;
        for (const auto& site : *e.sites)
        {
            if (site.variant != ecology::variant::drop || site.fallRoom < 0.0f)
                continue;
            const auto d = ecology::evalDroplet (site, r.height, clock.t, false);
            if (d.phase == ecology::DropState::Phase::fall && d.fallAlpha > 0.0f)
            {
                const CordPoint at { r.x + d.centre.x, r.y + d.centre.y };
                if (! field.sees (at.x, at.y, 6.0f))
                    continue;
                const auto m = canvas * Affine::translation (at.x, at.y) * Affine::scaling (site.scale);
                ecology::fallingDrop (d.roundness, shape);
                yup::Path p;
                addShape (p, shape, m);
                const float a = d.fallAlpha * tiers.f1;
                g.setFillColorGradient (water (c, m (0.8f, 0.9f), 3.2f * m.unit(), a));
                g.fillPath (p);
                g.setStrokeColor (rgb (c.contour, a));
                g.setStrokeWidth (hairline (f, 0.45f));
                g.strokePath (p);
                const auto gl = m (-0.8f, -0.6f);
                g.setFillColor (rgb (0xffffffu, 0.9f * a));
                g.fillEllipse (gl.x - 0.38f * m.unit(), gl.y - 0.38f * m.unit(), 0.76f * m.unit(), 0.76f * m.unit());
            }
            else if (d.phase == ecology::DropState::Phase::splash)
            {
                const CordPoint at { r.x + d.impact.x, r.y + d.impact.y };
                if (! field.sees (at.x, at.y, 16.0f))
                    continue;
                const auto centre = f.project (at);
                for (std::size_t k = 0; k < 2; ++k)
                {
                    const float R = d.ringRadius[k] * f.zoom;
                    if (R <= 0.0f)
                        continue;
                    if (auto* p = rings.at (d.ringAlpha[k] * tiers.f1))
                        p->addCenteredEllipse (centre, R, 0.36f * R);
                    if (auto* p = foam.at (d.ringAlpha[k] * tiers.f1))
                        addUpperArc (*p, centre, R, 0.36f * R);
                }
            }
        }
    }
    rings.stroke (g, c.contour, hairline (f, 0.55f));
    foam.stroke (g, c.foam, hairline (f, 0.28f));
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

void ClearwaterBiome::buildTrunk (const BiomeFrame& f, const Trunk& t, const Tiers&, bool over) const
{
    // A river: currents side by side between two foam banks, parting into a delta
    if (over)
        return;
    const bool dark = isDark();
    auto bank = trunkBed (f, t, 4.2f), water = trunkBed (f, t, 3.0f);
    emit (bank, rgb (dark ? 0x8ff3ffu : 0xffffffu, dark ? 0.42f : 0.8f), 0.0f, yup::StrokeCap::Butt, true);
    emit (water, rgb (dark ? 0x04507du : 0x56c3e0u), 0.0f, yup::StrokeCap::Butt, true);
}

} // namespace tubarig
