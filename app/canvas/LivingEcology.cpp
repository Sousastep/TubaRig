// SPDX-License-Identifier: GPL-2.0-or-later
#include "app/canvas/LivingEcology.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <numeric>
#include <queue>

namespace tubarig::ecology
{

//==============================================================================
float smooth (float lo, float hi, float v) noexcept
{
    if (! (hi > lo))
        return v >= hi ? 1.0f : 0.0f;
    const float q = std::clamp ((v - lo) / (hi - lo), 0.0f, 1.0f);
    return q * q * (3.0f - 2.0f * q);
}

float bump (float q) noexcept
{
    const float s = std::sin (0.5f * tau * q);
    return s * s;
}

float cycle (double t, double period, float phase) noexcept
{
    const double v = (period > 0.0 && std::isfinite (t) ? t / period : 0.0) + static_cast<double> (phase);
    return std::clamp (static_cast<float> (v - std::floor (v)), 0.0f, 0.9999999f);
}

namespace
{
std::uint32_t fnvByte (std::uint32_t h, std::uint32_t byte) noexcept { return (h ^ (byte & 0xffu)) * 16777619u; }

std::uint32_t avalanche (std::uint32_t h) noexcept
{
    h ^= h >> 16;
    h *= 0x85ebca6bu;
    h ^= h >> 13;
    h *= 0xc2b2ae35u;
    h ^= h >> 16;
    return h;
}

/** fract (a + k * golden): a cheap second independent-looking sample from one hash. */
float spread (float a, int k) noexcept
{
    const float v = a + 0.618034f * static_cast<float> (k);
    return std::min (v - std::floor (v), 0.9999999f);
}

CordPoint operator+ (CordPoint a, CordPoint b) noexcept { return { a.x + b.x, a.y + b.y }; }
CordPoint operator- (CordPoint a, CordPoint b) noexcept { return { a.x - b.x, a.y - b.y }; }
CordPoint operator* (CordPoint a, float k) noexcept { return { a.x * k, a.y * k }; }
float length (CordPoint a) noexcept { return std::hypot (a.x, a.y); }
CordPoint lerp (CordPoint a, CordPoint b, float t) noexcept { return { a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t }; }
CordPoint normalised (CordPoint a, CordPoint fallback = { 1.0f, 0.0f }) noexcept
{
    const float l = length (a);
    return l > 1.0e-6f && std::isfinite (l) ? CordPoint { a.x / l, a.y / l } : fallback;
}
bool contains (CordRect r, CordPoint p) noexcept { return p.x >= r.x && p.x <= r.x + r.width && p.y >= r.y && p.y <= r.y + r.height; }
CordRect unite (CordRect a, CordRect b) noexcept
{
    if (a.width < 0.0f)
        return b;
    const float x0 = std::min (a.x, b.x), y0 = std::min (a.y, b.y);
    return { x0, y0, std::max (a.x + a.width, b.x + b.width) - x0, std::max (a.y + a.height, b.y + b.height) - y0 };
}
constexpr CordRect noRect { 0.0f, 0.0f, -1.0f, -1.0f };
} // namespace

float hashUnit (std::string_view id, std::initializer_list<int> attributes) noexcept
{
    std::uint32_t h = 2166136261u;
    for (const char ch : id)
        h = fnvByte (h, static_cast<std::uint32_t> (static_cast<unsigned char> (ch)));
    for (const int a : attributes)
    {
        h = fnvByte (h, static_cast<std::uint32_t> ('|'));
        const auto v = static_cast<std::uint32_t> (a);
        for (unsigned k = 0; k < 4; ++k)
            h = fnvByte (h, v >> (8u * k));
    }
    return static_cast<float> (avalanche (h) >> 8) / 16777216.0f;
}

bool finite (CordPoint p) noexcept { return std::isfinite (p.x) && std::isfinite (p.y); }
bool finite (CordRect r) noexcept { return std::isfinite (r.x) && std::isfinite (r.y) && std::isfinite (r.width) && std::isfinite (r.height); }

float rectDistance (CordPoint p, CordRect r) noexcept
{
    const float dx = std::max ({ 0.0f, r.x - p.x, p.x - (r.x + r.width) });
    const float dy = std::max ({ 0.0f, r.y - p.y, p.y - (r.y + r.height) });
    return std::hypot (dx, dy);
}

bool segmentHitsRect (CordPoint a, CordPoint b, CordRect r) noexcept
{
    // Liang-Barsky
    float enter = 0.0f, exit = 1.0f;
    const float dx = b.x - a.x, dy = b.y - a.y;
    const auto clip = [&] (float p, float q)
    {
        if (p == 0.0f)
            return q >= 0.0f;
        const float t = q / p;
        if (p < 0.0f)
            enter = std::max (enter, t);
        else
            exit = std::min (exit, t);
        return enter <= exit;
    };
    return clip (-dx, a.x - r.x) && clip (dx, r.x + r.width - a.x) && clip (-dy, a.y - r.y) && clip (dy, r.y + r.height - a.y);
}

bool rectsOverlap (CordRect a, CordRect b) noexcept
{
    return a.x < b.x + b.width && b.x < a.x + a.width && a.y < b.y + b.height && b.y < a.y + a.height;
}

CordRect inflate (CordRect r, float by) noexcept { return { r.x - by, r.y - by, r.width + 2.0f * by, r.height + 2.0f * by }; }

//==============================================================================
float Affine::unit() const noexcept { return std::sqrt (std::abs (determinant())); }

Affine Affine::rotation (float radians) noexcept
{
    const float c = std::cos (radians), s = std::sin (radians);
    return { c, s, -s, c, 0.0f, 0.0f };
}

CordRect Shape::bounds (const Affine& m) const noexcept
{
    if (points.empty())
        return {};
    float x0 = std::numeric_limits<float>::max(), y0 = x0, x1 = -x0, y1 = -x0;
    for (const auto p : points)
    {
        const auto q = m (p);
        x0 = std::min (x0, q.x);
        y0 = std::min (y0, q.y);
        x1 = std::max (x1, q.x);
        y1 = std::max (y1, q.y);
    }
    return { x0, y0, x1 - x0, y1 - y0 };
}

Shape parseShape (std::string_view s)
{
    Shape out;
    std::size_t i = 0;
    char command = 0;
    const auto skip = [&]
    {
        while (i < s.size() && (s[i] == ' ' || s[i] == ',' || s[i] == '\n' || s[i] == '\t' || s[i] == '\r'))
            ++i;
    };
    const auto digit = [&] (std::size_t k) { return k < s.size() && s[k] >= '0' && s[k] <= '9'; };
    const auto number = [&] (float& value)
    {
        skip();
        double sign = 1.0, v = 0.0;
        if (i < s.size() && (s[i] == '-' || s[i] == '+'))
            sign = s[i++] == '-' ? -1.0 : 1.0;
        bool any = false;
        while (digit (i))
        {
            v = v * 10.0 + static_cast<double> (s[i++] - '0');
            any = true;
        }
        if (i < s.size() && s[i] == '.')
        {
            ++i;
            double scale = 0.1;
            while (digit (i))
            {
                v += scale * static_cast<double> (s[i++] - '0');
                scale *= 0.1;
                any = true;
            }
        }
        if (any && i < s.size() && (s[i] == 'e' || s[i] == 'E') && (digit (i + 1) || ((i + 1 < s.size() && (s[i + 1] == '-' || s[i + 1] == '+')) && digit (i + 2))))
        {
            ++i;
            int esign = 1, e = 0;
            if (s[i] == '-' || s[i] == '+')
                esign = s[i++] == '-' ? -1 : 1;
            while (digit (i))
                e = e * 10 + (s[i++] - '0');
            v *= std::pow (10.0, static_cast<double> (esign * e));
        }
        value = static_cast<float> (sign * v);
        return any;
    };
    const auto point = [&] (CordPoint& p) { return number (p.x) && number (p.y); };

    for (;;)
    {
        skip();
        if (i >= s.size())
            break;
        const char ch = s[i];
        if ((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z'))
        {
            command = ch;
            ++i;
            if (command == 'Z' || command == 'z')
            {
                out.close();
                command = 0;
                continue;
            }
        }
        else if (command == 0)
        {
            break;
        }
        CordPoint a {}, b {}, c {};
        switch (command)
        {
            case 'M':
                if (! point (a))
                    return out;
                out.moveTo (a);
                command = 'L';
                break;
            case 'L':
                if (! point (a))
                    return out;
                out.lineTo (a);
                break;
            case 'C':
                if (! (point (a) && point (b) && point (c)))
                    return out;
                out.cubicTo (a, b, c);
                break;
            default:
                return out;
        }
    }
    return out;
}

const ShapeBook& shapes()
{
    static const ShapeBook book {
        // Mossgrove
        parseShape ("M0 0 C1 -3.8 6 -4.2 10 -1 C8 .1 9 1.1 7.4 1.7 C4 3.5 1 2.4 0 0 Z"),
        parseShape ("M7.4 1.7 C8 .3 8.7 -.3 10 -1 C8 .1 9 1.1 7.4 1.7 Z"),
        parseShape ("M0 0 C3 -.8 6 .3 9.5 -.9"),
        parseShape ("M2.3 -.3 L3.8 -2.3 M3.2 -.3 L4.7 1.8"),
        parseShape ("M5 -.3 L6.4 -2.2 M6 -.35 L7.2 1"),
        parseShape ("M0 1 C-1 0 0 -1 0 -2"),
        parseShape ("M0 1 C1 -1 -1 -2 0 -3"),
        parseShape ("M0 1 C-4 -4 3 -6 0 -11 C2 -7 -1 -4 1 1 Z"),
        parseShape ("M0 1 C-4 -4 3 -6 0 -11"),
        parseShape ("M-2 1 C-1 0 -1 0 0 0"),
        parseShape ("M0 0 C.7 -.8 1.4 -.8 2.4 0"),
        // Sporeglow
        parseShape ("M-2 1 C0 -3 -1 -5 -1.5 -8 L1 -8 C0 -4 2 -3 2 1 Z"),
        parseShape ("M-1.6 1 C2 -3 -2 -6 .6 -10 L2.5 -10 C.5 -6 3 -4 1.6 1 Z"),
        parseShape ("M-5.4 0 C-5.2 -3 -3.8 -6.1 -.9 -6.1 C2.8 -6.4 5.3 -2.7 5.4 0 C1.3 -1.5 -2.8 -1.3 -5.4 0 Z"),
        parseShape ("M5.4 0 C1.3 -1.5 -2.8 -1.3 -5.4 0"),
        parseShape ("M-4.5 0 C-2.5 -1.6 -3.2 -7 -.5 -7.2 C2.9 -7.5 2.1 -1.3 4.5 0 C2 -1 -2 -1 -4.5 0 Z"),
        parseShape ("M4.5 0 C2 -1 -2 -1 -4.5 0"),
        parseShape ("M-1.5 2.4 C-1.2 1.4 -1.3 .2 -1.6 -.9 L1.1 -.9 C.6 .5 .9 1.4 1.2 2.4 Z"),
        // Squirrel
        parseShape ("M-3 2 C-12 3 -12 -7 -7 -8 C-3 -9 -1 -5 -4 -4 C-6 -3 -7 -6 -8 -4 C-9 -1 -4 -2 -3 2 Z"),
        parseShape ("M-3 2 C-12 3 -12 -7 -7 -8 C-3 -9 -1 -5 -4 -4"),
        parseShape ("M2 -3 C1 -5 1.5 -6 2.1 -6.4 L3.7 -3.8 Z"),
        parseShape ("M1 -1 C1 -5 6 -5 7 -2 L8.6 -.7 C8 1.6 3 2 1 -1 Z"),
        parseShape ("M-9.6 -3.2 C-9.9 -5 -9 -6.4 -7.6 -6.9 M-8.4 -1.2 C-8.9 -3.2 -8.3 -4.6 -6.6 -5.4 M-6.4 -.4 C-7.2 -2 -6.9 -3.5 -5.6 -4.2"),
        // Luna moth
        parseShape ("M.6 0 C5 -1 8 1 6 4 C5 6 4 6 5 9 C2 8 1 5 .6 0 Z"),
        parseShape ("M.7 0 C2 -4 7 -6 10 -5 C10 -1 6 2 .7 1 Z"),
        parseShape ("M.45 -3 C1 -4 2.5 -5 3 -5.6"),
        // Koi
        parseShape ("M5 2.5 C6 5.8 9 6.4 10 5.4 C9 3.7 7 3 5 2.5 Z"),
        parseShape ("M0 0 L0 .73 C2 1 4 4.5 6 4 C5 2 4 .6 2.6 0 Z"),
    };
    return book;
}

//==============================================================================
// Seats

namespace
{
constexpr float edgeInset = 7.0f;
constexpr float siblingGap = 11.0f;

struct BladeSeat
{
    float x, y, length, angle, delay;  // angle in degrees
};

struct MossTemplate
{
    const Shape* stem;
    float stemWidth;
    bool frond;
    std::array<BladeSeat, 3> seats;
    int count;
};

MossTemplate mossTemplate (int v)
{
    const auto& b = shapes();
    switch (v)
    {
        case variant::pair: return { &b.stemPair, 0.85f, false, { { { 0.0f, -3.0f, 8.0f, -120.0f, 0.0f }, { 0.0f, -2.0f, 6.0f, -44.0f, 0.04f }, {} } }, 2 };
        case variant::frond: return { &b.frond, 0.0f, true, { { { -0.8f, -3.0f, 4.5f, -148.0f, 0.0f }, { 0.0f, -5.0f, 4.0f, -36.0f, 0.02f }, { 0.6f, -7.0f, 3.5f, -126.0f, 0.04f } } }, 3 };
        default: return { &b.stemBroad, 0.95f, false, { { { 0.0f, -2.0f, 11.0f, -68.0f, 0.0f }, {}, {} } }, 1 };
    }
}

Affine edgeFrame (const Site& s, float boxHeight) noexcept
{
    const bool top = s.edge == Edge::top;
    return Affine::translation (s.x, top ? 0.0f : boxHeight) * Affine::scaling (s.flip * s.scale, top ? s.scale : -s.scale);
}

constexpr double leafPeriods[] { 20.0, 24.0, 30.0 };
constexpr double fungusPeriods[] { 24.0, 30.0, 36.0 };
constexpr double waterPeriods[] { 12.0, 15.0, 18.0 };

double pickPeriod (const double (&periods)[3], float h) noexcept
{
    return periods[static_cast<std::size_t> (std::min (2, static_cast<int> (h * 3.0f)))];
}

int pickVariant (World w, Edge e, float h) noexcept
{
    float a = 0.5f, b = 0.4f;
    if (w == World::mossgrove && e == Edge::bottom)
    {
        a = 0.20f;
        b = 0.15f;
    }
    else if (w == World::sporeglow)
    {
        a = 0.50f;
        b = 0.28f;
    }
    else if (w == World::clearwater)
    {
        return variant::drop;
    }
    return h < a ? 0 : (h < a + b ? 1 : 2);
}

/** The blade frame of a Mossgrove seat's blade j at time t, at a point u of its life. */
Affine mossBlade (const Site& s, float boxHeight, int j, double t, float motion, const LeafState& life, bool still)
{
    const auto tpl = mossTemplate (s.variant);
    const auto& seat = tpl.seats[static_cast<std::size_t> (j)];
    const float sway = 4.0f * degrees * motion * std::sin (tau * cycle (t, 12.0, s.phase));
    const Affine root = edgeFrame (s, boxHeight) * Affine::rotation (sway + life.lean);
    const float gj = still ? 1.0f : smooth (seat.delay, 0.20f + seat.delay, life.u);
    const float unfurl = std::clamp (-90.0f - seat.angle, -15.0f, 15.0f) * (1.0f - gj);
    const float keep = life.released ? life.shrink : 1.0f;
    return root * Affine::translation (seat.x * life.grow * keep, seat.y * life.grow * keep) * Affine::rotation ((seat.angle + unfurl) * degrees)
         * Affine::scaling (seat.length / 10.0f * gj * keep);
}

/** The frames of a Sporeglow seat at a point of its life. */
SporePose sporeFrames (const Site& s, float boxHeight, double t, float motion, const CapState& life, bool still)
{
    SporePose p;
    p.life = life;
    const float sway = 3.0f * degrees * motion * std::sin (tau * cycle (t, 15.0, s.phase));
    const Affine lean = edgeFrame (s, boxHeight) * Affine::rotation (sway + life.lean);
    const float keep = life.released ? life.shrink : 1.0f;
    const Affine root = lean * Affine::scaling (life.grow);
    p.bell = s.variant == variant::bell;
    p.baby = s.variant == variant::baby;
    p.capAttached = ! life.released;
    if (p.bell)
    {
        p.stalk = root * Affine::scaling (keep);
        p.cap = root * Affine::translation (1.5f, -9.0f);
        p.half = 4.5f;
    }
    else if (p.baby)
    {
        const Affine parent = root * Affine::translation (-1.4f, 0.0f) * Affine::scaling (0.87f);
        p.stalk = parent * Affine::scaling (keep);
        p.cap = parent * Affine::translation (0.0f, -7.1f);
        const float babyGrow = still ? 1.0f : smooth (0.04f, 0.26f, life.u);
        p.babyStalk = lean * Affine::scaling (babyGrow * keep) * Affine::translation (3.4f, 0.3f) * Affine::rotation (12.0f * degrees) * Affine::scaling (0.43f);
        p.babyCap = p.babyStalk * Affine::translation (0.0f, -7.1f);
    }
    else
    {
        p.stalk = root * Affine::scaling (keep);
        p.cap = root * Affine::translation (0.0f, -7.1f);
    }
    p.glow = p.cap (0.0f, 0.9f);
    p.glowRadius = 6.0f * s.scale * life.grow * (life.released ? life.shrink : 1.0f);
    return p;
}
} // namespace

int siteBudget (float width) noexcept
{
    if (! (width > 0.0f))
        return 0;
    if (width < 70.0f)
        return 2;
    if (width < 130.0f)
        return 4;
    return 7;
}

CordRect siteEnvelope (World w, const Site& s, float boxHeight)
{
    const auto& book = shapes();
    CordRect r = noRect;
    if (w == World::clearwater)
    {
        if (s.variant == variant::micro)
            return { s.x - 3.2f * s.scale, -1.6f * s.scale, 6.4f * s.scale, 1.6f * s.scale + 1.6f };
        // The lens, the neck at its longest and the crescent
        return { s.x - 3.4f * s.scale, boxHeight - 1.0f, 6.8f * s.scale, 9.4f * s.scale };
    }
    // Both sway extremes, upright and leaning
    for (const float lean : { 0.0f, 9.0f })
        for (const float sway : { -1.0f, 1.0f })
        {
            const float angle = (lean + sway * (w == World::mossgrove ? 4.0f : 3.0f)) * degrees;
            if (w == World::mossgrove)
            {
                const auto tpl = mossTemplate (s.variant);
                const Affine root = edgeFrame (s, boxHeight) * Affine::rotation (angle);
                r = unite (r, tpl.stem->bounds (root));
                for (int j = 0; j < tpl.count; ++j)
                {
                    const auto& seat = tpl.seats[static_cast<std::size_t> (j)];
                    r = unite (r, book.blade.bounds (root * Affine::translation (seat.x, seat.y) * Affine::rotation (seat.angle * degrees) * Affine::scaling (seat.length / 10.0f)));
                }
            }
            else
            {
                CapState life;
                life.lean = angle;
                const auto p = sporeFrames (s, boxHeight, 0.0, 0.0f, life, true);
                r = unite (r, (p.bell ? book.bellStalk : book.stalk).bounds (p.stalk));
                r = unite (r, (p.bell ? book.bell : book.dome).bounds (p.cap));
                r = unite (r, CordRect { p.cap (0.0f, 0.0f).x - p.half * s.scale, p.cap (0.0f, 0.0f).y - 1.0f, 2.0f * p.half * s.scale, 2.8f * s.scale });
                if (p.baby)
                {
                    r = unite (r, book.stalk.bounds (p.babyStalk));
                    r = unite (r, book.dome.bounds (p.babyCap));
                }
            }
        }
    return inflate (r, 0.6f);
}

bool clearOfPorts (CordRect ink, const CordGeometry::Box& box) noexcept
{
    const CordRect local { 0.0f, 0.0f, box.bounds.width, box.bounds.height };
    for (const bool input : { true, false })
    {
        const int n = input ? box.numInputs : box.numOutputs;
        for (int k = 0; k < n; ++k)
        {
            const auto p = CordGeometry::port ({ box.id, local, box.numInputs, box.numOutputs, box.portInset }, k, input);
            if (rectDistance (p, ink) < portExclusion)
                return false;
        }
    }
    return true;
}

std::vector<Site> generateBoxSites (World w, const CordGeometry::Box& box)
{
    std::vector<Site> out;
    const float W = box.bounds.width, H = box.bounds.height;
    if (! finite (box.bounds) || W < 2.0f * edgeInset || H <= 0.0f)
        return out;
    const auto worldId = static_cast<int> (w);
    struct EdgePlan
    {
        Edge edge;
        float pitch;
    };
    std::vector<EdgePlan> edges;
    if (w == World::mossgrove)
        edges = { { Edge::top, 24.0f }, { Edge::bottom, 32.0f } };
    else if (w == World::sporeglow)
        edges = { { Edge::top, 27.0f } };
    else
        edges = { { Edge::bottom, 22.0f } };

    const CordRect tabs[] { { -4.0f, -4.0f, 5.0f, 2.0f }, { W - 1.0f, H + 2.0f, 5.0f, 2.0f } };
    const CordRect curls[] { { 9.0f, 34.0f, 7.0f, 9.0f }, { W - 16.0f, 34.0f, 7.0f, 9.0f } };
    const auto fits = [&] (const Site& s)
    {
        const auto& ink = s.ink;
        if (ink.y < 30.0f && ink.y + ink.height > 5.0f)
            return false;
        for (const auto& t : tabs)
            if (rectsOverlap (ink, t))
                return false;
        if (w == World::mossgrove && s.edge == Edge::bottom)
            for (const auto& c : curls)
                if (rectsOverlap (ink, c))
                    return false;
        if (! clearOfPorts (ink, box))
            return false;
        for (const auto& o : out)
            if (o.edge == s.edge && (std::abs (o.x - s.x) < siblingGap || rectsOverlap (o.ink, ink)))
                return false;
        return true;
    };

    for (const auto& plan : edges)
    {
        const int e = static_cast<int> (plan.edge);
        const float D = W - 2.0f * edgeInset;
        const int N = std::max (1, static_cast<int> (std::lround (D / plan.pitch)));
        std::vector<int> order (static_cast<std::size_t> (N));
        std::iota (order.begin(), order.end(), 0);
        std::sort (order.begin(), order.end(), [&] (int a, int b)
        {
            return hashUnit (box.id, { worldId, e, a, 0, 99 }) < hashUnit (box.id, { worldId, e, b, 0, 99 });
        });
        for (const int i : order)
            for (int attempt = 0; attempt < 3; ++attempt)
            {
                const auto h = [&] (int attribute) { return hashUnit (box.id, { worldId, e, i, attempt, attribute }); };
                Site s;
                s.edge = plan.edge;
                s.stratum = i;
                s.x = edgeInset + D * (static_cast<float> (i) + h (0)) / static_cast<float> (N);
                s.variant = pickVariant (w, plan.edge, h (1));
                s.scale = 0.76f + 0.24f * h (2);
                s.flip = h (3) < 0.5f ? -1.0f : 1.0f;
                s.sign = h (4) < 0.5f ? -1.0f : 1.0f;
                s.period = pickPeriod (w == World::mossgrove ? leafPeriods : (w == World::sporeglow ? fungusPeriods : waterPeriods), h (5));
                s.phase = 0.06f + (w == World::clearwater ? 0.70f : 0.66f) * h (6);
                s.seed = h (7);
                bool placed = false;
                for (const float shrinkBy : { 1.0f, 0.78f })
                {
                    s.scale *= shrinkBy;
                    s.ink = siteEnvelope (w, s, H);
                    if (fits (s))
                    {
                        out.push_back (s);
                        placed = true;
                        break;
                    }
                }
                if (placed)
                    break;
            }
    }

    // Clearwater: at most one top microcluster per four lower drops
    if (w == World::clearwater)
    {
        const int lower = static_cast<int> (out.size());
        for (int k = 0; k < lower / 4; ++k)
            for (int attempt = 0; attempt < 3; ++attempt)
            {
                const auto h = [&] (int attribute) { return hashUnit (box.id, { worldId, 0, 100 + k, attempt, attribute }); };
                Site s;
                s.edge = Edge::top;
                s.variant = variant::micro;
                s.stratum = 100 + k;
                s.x = edgeInset + (W - 2.0f * edgeInset) * h (0);
                s.scale = 0.76f + 0.24f * h (2);
                s.period = pickPeriod (waterPeriods, h (5));
                s.phase = 0.06f + 0.70f * h (6);
                s.seed = h (7);
                s.fallRoom = -1.0f;
                s.ink = siteEnvelope (w, s, H);
                if (fits (s))
                {
                    out.push_back (s);
                    break;
                }
            }
    }

    const auto budget = static_cast<std::size_t> (siteBudget (W));
    if (out.size() > budget)
    {
        std::sort (out.begin(), out.end(), [&] (const Site& a, const Site& b)
        {
            return hashUnit (box.id, { worldId, static_cast<int> (a.edge), a.stratum, 7 }) < hashUnit (box.id, { worldId, static_cast<int> (b.edge), b.stratum, 7 });
        });
        out.resize (budget);
    }
    std::sort (out.begin(), out.end(), [] (const Site& a, const Site& b)
    {
        return a.edge != b.edge ? a.edge < b.edge : a.x < b.x;
    });
    return out;
}

//==============================================================================
// Mossgrove

float leafFallDistance (float anchorY, float canvasBottom) noexcept
{
    const float d = canvasBottom + 18.0f - anchorY;
    return std::isfinite (d) ? std::clamp (d, 160.0f, 500.0f) : 160.0f;
}

LeafState evalLeaf (const Site& s, double t, float fallDistance, bool still) noexcept
{
    LeafState L;
    if (still)
        return L;
    const float u = cycle (t, s.period, s.phase);
    L.u = u;
    L.grow = smooth (0.0f, 0.20f, u);
    L.lean = 9.0f * degrees * smooth (0.72f, 0.80f, u);
    L.warm = smooth (0.72f, 0.80f, u);
    if (u < 0.80f)
        return L;
    L.released = true;
    L.shrink = 1.0f - smooth (0.80f, 0.94f, u);
    const float q = (u - 0.80f) / 0.20f;
    L.q = q;
    L.alpha = 1.0f - smooth (0.74f, 1.0f, q);
    L.releaseTime = t - static_cast<double> (u - 0.80f) * s.period;

    // A lively flutter down toward the bottom of the view: an S-sway side to side with the banking a
    // quarter swing out of phase, and the rib foreshortening as the leaf turns over
    const float fall = std::isfinite (fallDistance) ? std::clamp (fallDistance, 1.0f, 600.0f) : 160.0f;
    const float swings = std::clamp (std::round (fall / 110.0f), 2.0f, 5.0f);
    const float ramp = smooth (0.0f, 0.15f, q), phase = tau * swings * q;
    const float amplitude = 7.0f + 4.0f * s.seed;
    L.drift = { s.sign * (26.0f * q * std::sqrt (fall / 160.0f) + amplitude * std::sin (phase) * ramp),
                fall * (1.5f * q * q - 0.5f * q * q * q) + 2.0f * std::sin (3.0f * tau * q) * ramp };
    L.spin = s.sign * 38.0f * degrees * std::cos (phase) * ramp;
    L.foreshorten = 1.0f - 0.72f * (1.0f - std::abs (std::cos (phase))) * ramp;
    return L;
}

MossPose poseMoss (const Site& s, float boxHeight, double t, float motion, bool still)
{
    MossPose p;
    p.life = evalLeaf (s, t, 300.0f, still);
    const auto tpl = mossTemplate (s.variant);
    const float sway = 4.0f * degrees * motion * std::sin (tau * cycle (t, 12.0, s.phase));
    const float keep = p.life.released ? p.life.shrink : 1.0f;
    p.stem = edgeFrame (s, boxHeight) * Affine::rotation (sway + p.life.lean) * Affine::scaling (p.life.grow * keep);
    p.stemWidth = tpl.stemWidth;
    p.frond = tpl.frond;
    p.hasStem = true;
    for (int j = 0; j < tpl.count; ++j)
    {
        if (j == 0 && p.life.released)
            continue;  // the largest blade flies in the background now
        const auto k = static_cast<std::size_t> (p.bladeCount++);
        p.blades[k] = mossBlade (s, boxHeight, j, t, motion, p.life, still);
        p.lengths[k] = tpl.seats[static_cast<std::size_t> (j)].length;
    }
    return p;
}

bool flyingLeaf (const Site& s, CordPoint origin, float boxHeight, double t, float motion, float canvasBottom, Affine& blade, LeafState& life)
{
    const float anchorY = origin.y + (s.edge == Edge::top ? 0.0f : boxHeight);
    life = evalLeaf (s, t, leafFallDistance (anchorY, canvasBottom), false);
    if (! life.released || life.alpha <= 0.0f)
        return false;
    LeafState atRelease = life;
    atRelease.u = 0.80f;
    atRelease.grow = 1.0f;
    atRelease.lean = 9.0f * degrees;
    atRelease.released = false;
    const Affine m = mossBlade (s, boxHeight, 0, life.releaseTime, motion, atRelease, false);
    blade = Affine::translation (life.drift) * Affine::translation (origin) * m * Affine::translation (5.0f, 0.0f) * Affine::rotation (life.spin)
          * Affine::scaling (1.0f, life.foreshorten) * Affine::translation (-5.0f, 0.0f);
    return true;
}

//==============================================================================
// Sporeglow

CapState evalMushroom (const Site& s, double t, bool still) noexcept
{
    CapState c;
    if (still)
        return c;
    const float u = cycle (t, s.period, s.phase);
    c.u = u;
    c.grow = smooth (0.0f, 0.20f, u);
    c.lean = 9.0f * degrees * smooth (0.72f, 0.80f, u);
    if (u < 0.80f)
        return c;
    c.released = true;
    c.shrink = 1.0f - smooth (0.80f, 0.94f, u);
    const float q = (u - 0.80f) / 0.20f;
    c.q = q;
    c.alpha = 1.0f - smooth (0.55f, 0.80f, q);  // gone by u = .96
    c.releaseTime = t - static_cast<double> (u - 0.80f) * s.period;
    const float drop = 95.0f + 45.0f * s.seed;
    c.offset = { s.sign * (34.0f * q + 4.0f * std::sin (tau * q)), drop * q * q - 9.0f * std::sin (0.5f * tau * q) };
    c.roll = s.sign * 420.0f * degrees * q;
    c.squash = 0.55f + 0.45f * std::abs (std::cos (1.5f * tau * q));
    const float age = static_cast<float> (static_cast<double> (u - 0.80f) * s.period);
    c.sporeAge = age < 0.9f ? age : -1.0f;
    return c;
}

SporePose poseSpore (const Site& s, float boxHeight, double t, float motion, bool still)
{
    return sporeFrames (s, boxHeight, t, motion, evalMushroom (s, t, still), still);
}

CordPoint capCrown (bool bell) noexcept { return bell ? CordPoint { -0.4f, -7.3f } : CordPoint { -0.6f, -6.2f }; }

namespace
{
SporePose sporeAtRelease (const Site& s, float boxHeight, double releaseTime, float motion)
{
    CapState at;
    at.u = 0.80f;
    at.grow = 1.0f;
    at.lean = 9.0f * degrees;
    return sporeFrames (s, boxHeight, releaseTime, motion, at, false);
}
} // namespace

bool tumblingCap (const Site& s, CordPoint origin, float boxHeight, double t, float motion, Affine& cap, CapState& life)
{
    life = evalMushroom (s, t, false);
    if (! life.released || life.alpha <= 0.0f)
        return false;
    const auto rel = sporeAtRelease (s, boxHeight, life.releaseTime, motion);
    cap = Affine::translation (life.offset) * Affine::translation (origin) * rel.cap * Affine::rotation (life.roll) * Affine::scaling (1.0f, life.squash);
    return true;
}

int sporePuff (const Site& s, CordPoint origin, float boxHeight, double t, float motion, std::array<Spore, 8>& out)
{
    const auto life = evalMushroom (s, t, false);
    if (life.sporeAge < 0.0f)
        return 0;
    const auto rel = sporeAtRelease (s, boxHeight, life.releaseTime, motion);
    const CordPoint lip = origin + rel.cap (0.0f, 0.0f);
    const float v = life.sporeAge / 0.9f;
    int n = 0;
    for (int k = 0; k < 8; ++k)
    {
        const float h = spread (s.seed, k + 1);
        const float angle = tau * (static_cast<float> (k) / 8.0f + s.phase);
        const float travel = (6.0f + 5.0f * h) * v;
        out[static_cast<std::size_t> (n++)] = { lip + CordPoint { std::cos (angle) * travel, std::sin (angle) * travel - 8.0f * v },
                                                0.35f + 0.42f * h, 0.85f * bump (v), k % 2 == 1 };
    }
    return n;
}

//==============================================================================
// Clearwater

Affine waterFrame (const Site& s, float boxHeight) noexcept
{
    if (s.variant == variant::micro)
        return Affine::translation (s.x, 1.0f) * Affine::scaling (s.scale, -s.scale);
    return Affine::translation (s.x, boxHeight - 1.0f) * Affine::scaling (s.scale);
}

DropState evalDroplet (const Site& s, float boxHeight, double t, bool still) noexcept
{
    DropState d;
    d.drips = s.variant == variant::drop && s.fallRoom >= 0.0f;
    const float room = std::max (0.0f, std::min (34.0f, s.fallRoom));
    const float release = boxHeight - 1.0f + 5.7f * s.scale;
    d.impact = { s.x, release + room };
    d.centre = { s.x, release };
    if (still || s.variant == variant::micro)
    {
        d.phase = DropState::Phase::bead;
        d.u = 0.5f;
        d.v = 1.0f;
        d.scale = s.scale;
        return d;
    }
    const float u = cycle (t, s.period, s.phase);
    d.u = u;
    d.impactTime = t + static_cast<double> (0.93f - u) * s.period;
    if (u < 0.08f)
    {
        d.phase = DropState::Phase::condense;
        d.v = u / 0.08f;
        d.scale = 0.72f * s.scale;
    }
    else if (u < 0.80f || ! d.drips)
    {
        d.phase = DropState::Phase::bead;
        d.v = std::min (1.0f, (u - 0.08f) / 0.72f);
        d.scale = s.scale * (0.72f + 0.28f * smooth (0.0f, 1.0f, d.v));
    }
    else if (u < 0.85f)
    {
        d.phase = DropState::Phase::neck;
        d.v = (u - 0.80f) / 0.05f;
        d.scale = s.scale;
    }
    else if (u < 0.93f)
    {
        d.phase = DropState::Phase::fall;
        d.v = (u - 0.85f) / 0.08f;
        d.scale = s.scale;
        d.fall = room * d.v * d.v;
        d.roundness = smooth (0.0f, 0.35f, d.v);
        d.fallAlpha = 1.0f - smooth (0.94f, 1.0f, d.v);
        d.centre = { s.x, release + d.fall };
    }
    else
    {
        d.phase = DropState::Phase::splash;
        d.v = (u - 0.93f) / 0.07f;
        d.scale = s.scale;
        d.impactTime = t - static_cast<double> (u - 0.93f) * s.period;
        const float delays[] { 0.0f, 0.19f };
        for (std::size_t k = 0; k < 2; ++k)
        {
            if (d.v < delays[k])
                continue;
            const float w = (d.v - delays[k]) / (1.0f - delays[k]);
            d.ringRadius[k] = (1.0f + 12.0f * (2.0f * w - w * w)) * s.scale;
            d.ringAlpha[k] = 0.84f * (1.0f - w) * (1.0f - w);
        }
    }
    return d;
}

std::array<Bead, 3> microBeads (const DropState& d) noexcept
{
    std::array<Bead, 3> beads { { { { -2.2f, 1.0f }, 0.68f, 0.0f }, { { 0.0f, 1.2f }, 1.0f, 0.0f }, { { 1.9f, 0.9f }, 0.52f, 0.0f } } };
    if (d.phase != DropState::Phase::condense)
        return beads;
    const float grow = smooth (0.0f, 0.25f, d.v), pull = smooth (0.45f, 1.0f, d.v);
    for (auto& b : beads)
    {
        b.at = { b.at.x * (1.0f - 0.7f * pull), b.at.y + (1.4f - b.at.y) * pull };
        b.radius *= grow;
        b.alpha = 1.0f - pull;
    }
    return beads;
}

namespace
{
/** One cubic of four points split at t: the first half's points 1-3 and the second's 1-3. */
void splitCubic (const std::array<CordPoint, 4>& c, float t, std::array<CordPoint, 4>& a, std::array<CordPoint, 4>& b) noexcept
{
    const auto p = lerp (c[0], c[1], t), q = lerp (c[1], c[2], t), r = lerp (c[2], c[3], t);
    const auto pq = lerp (p, q, t), qr = lerp (q, r, t), m = lerp (pq, qr, t);
    a = { c[0], p, pq, m };
    b = { m, qr, r, c[3] };
}

/** The calm lens as three cubics (ten points): its single cubic split in thirds. */
std::array<CordPoint, 10> lensPoints() noexcept
{
    const std::array<CordPoint, 4> whole { { { -3.2f, 0.0f }, { -3.2f, 4.4f }, { 3.2f, 4.4f }, { 3.2f, 0.0f } } };
    std::array<CordPoint, 4> first {}, rest {}, second {}, third {};
    splitCubic (whole, 1.0f / 3.0f, first, rest);
    splitCubic (rest, 0.5f, second, third);
    return { first[0], first[1], first[2], first[3], second[1], second[2], second[3], third[1], third[2], third[3] };
}

constexpr std::array<CordPoint, 10> neckPoints { { { -1.3f, 0.0f }, { -0.1f, 2.0f }, { -0.3f, 2.3f }, { -1.9f, 4.4f }, { -4.2f, 9.1f },
                                                   { 4.2f, 9.1f }, { 1.9f, 4.4f }, { 0.3f, 2.3f }, { 0.1f, 2.0f }, { 1.3f, 0.0f } } };
} // namespace

void hangingDrop (const DropState& d, Shape& out)
{
    out.clear();
    if (d.phase == DropState::Phase::fall || d.phase == DropState::Phase::splash)
        return;
    static const auto lens = lensPoints();
    const float k = d.phase == DropState::Phase::neck ? smooth (0.0f, 1.0f, d.v) : 0.0f;
    // The bead's size relative to the site's
    const float size = d.phase == DropState::Phase::condense ? 0.72f : (d.phase == DropState::Phase::bead ? 0.72f + 0.28f * smooth (0.0f, 1.0f, d.v) : 1.0f);
    std::array<CordPoint, 10> p {};
    for (std::size_t i = 0; i < p.size(); ++i)
        p[i] = lerp (lens[i], neckPoints[i], k) * size;
    out.moveTo (p[0]);
    out.cubicTo (p[1], p[2], p[3]);
    out.cubicTo (p[4], p[5], p[6]);
    out.cubicTo (p[7], p[8], p[9]);
    out.close();
}

void fallingDrop (float roundness, Shape& out)
{
    out.clear();
    static const std::array<CordPoint, 10> pointed { { { 0.0f, -3.7f }, { -0.8f, -2.0f }, { -2.3f, -1.4f }, { -2.3f, 0.2f }, { -2.3f, 3.1f },
                                                       { 2.3f, 3.1f }, { 2.3f, 0.2f }, { 2.3f, -1.4f }, { 0.8f, -2.0f }, { 0.0f, -3.7f } } };
    // A circle of radius 2.2 as three 120 degree arcs from the top, the same way round
    static const std::array<CordPoint, 10> round = []
    {
        constexpr float r = 2.2f, k = 0.7698f * 2.2f;
        std::array<CordPoint, 10> c {};
        const auto at = [&] (float deg) { return CordPoint { r * std::cos (deg * degrees), r * std::sin (deg * degrees) }; };
        const auto dir = [&] (float deg) { return CordPoint { -std::sin (deg * degrees), std::cos (deg * degrees) }; };  // increasing angle
        const float a[] { -90.0f, -210.0f, -330.0f, -450.0f };
        c[0] = at (a[0]);
        for (std::size_t s = 0; s < 3; ++s)
        {
            const auto p0 = at (a[s]), p1 = at (a[s + 1]);
            c[1 + 3 * s] = p0 - dir (a[s]) * k;
            c[2 + 3 * s] = p1 + dir (a[s + 1]) * k;
            c[3 + 3 * s] = p1;
        }
        return c;
    }();
    std::array<CordPoint, 10> p {};
    for (std::size_t i = 0; i < p.size(); ++i)
        p[i] = lerp (pointed[i], round[i], std::clamp (roundness, 0.0f, 1.0f));
    out.moveTo (p[0]);
    out.cubicTo (p[1], p[2], p[3]);
    out.cubicTo (p[4], p[5], p[6]);
    out.cubicTo (p[7], p[8], p[9]);
    out.close();
}

float dropFallRoom (const Site& s, const CordGeometry::Box& owner, std::span<const CordGeometry::Box> boxes) noexcept
{
    if (s.variant != variant::drop)
        return -1.0f;
    const float x = owner.bounds.x + s.x, release = owner.bounds.y + owner.bounds.height - 1.0f + 5.7f * s.scale;
    const float halfW = 13.0f * s.scale + 1.5f, halfH = 4.7f * s.scale + 1.0f;
    float room = 34.0f;
    for (const auto& b : boxes)
    {
        if (b.id == owner.id || ! finite (b.bounds))
            continue;
        const auto& r = b.bounds;
        if (r.x > x + halfW || r.x + r.width < x - halfW || r.y + r.height < release - 3.0f)
            continue;
        if (r.y <= release + 3.0f)
            return -1.0f;
        room = std::min (room, r.y - release - halfH - 1.0f);
    }
    return room >= 8.0f ? room : -1.0f;
}

//==============================================================================
std::uint64_t geometrySignature (const CordGeometry& geo) noexcept
{
    std::uint64_t h = 1469598103934665603ull;
    const auto add = [&h] (std::uint64_t v) { h = (h ^ v) * 1099511628211ull; };
    const auto addF = [&add] (float v) { add (static_cast<std::uint64_t> (std::bit_cast<std::uint32_t> (v))); };
    add (static_cast<std::uint64_t> (geo.rebuildCount()));
    for (const auto& b : geo.boxes())
    {
        add (static_cast<std::uint64_t> (hashUnit (b.id, {}) * 16777216.0f));
        addF (b.bounds.x); addF (b.bounds.y); addF (b.bounds.width); addF (b.bounds.height);
        add (static_cast<std::uint64_t> (static_cast<std::uint32_t> (b.numInputs)));
        add (static_cast<std::uint64_t> (static_cast<std::uint32_t> (b.numOutputs)));
    }
    for (const auto& r : geo.runs())
    {
        addF (r.a.x); addF (r.a.y); addF (r.b.x); addF (r.b.y); addF (r.length);
    }
    return h;
}

void SiteTable::sync (World w, const CordGeometry& g)
{
    const bool worldChanged = w != world;
    world = w;
    geo = &g;
    const auto s = geometrySignature (g);
    const bool moved = s != sig;
    sig = s;
    const auto& boxes = g.boxes();
    if (worldChanged || cache.size() > 2 * boxes.size() + 64)
        cache.clear();
    list.clear();
    index.clear();
    list.reserve (boxes.size());
    for (const auto& b : boxes)
    {
        if (! finite (b.bounds))
            continue;
        auto& c = cache[b.id];
        if (c.width != b.bounds.width || c.height != b.bounds.height || c.inputs != b.numInputs || c.outputs != b.numOutputs)
        {
            c.width = b.bounds.width;
            c.height = b.bounds.height;
            c.inputs = b.numInputs;
            c.outputs = b.numOutputs;
            c.sites = generateBoxSites (w, b);
            if (w == World::clearwater)
                for (auto& site : c.sites)
                    site.fallRoom = dropFallRoom (site, b, boxes);
        }
        else if (moved && w == World::clearwater)
        {
            for (auto& site : c.sites)
                site.fallRoom = dropFallRoom (site, b, boxes);
        }
        index[b.id] = list.size();
        list.push_back ({ &b, &c.sites });
    }
}

const SiteTable::Entry* SiteTable::find (std::string_view id) const noexcept
{
    const auto it = index.find (std::string (id));
    return it == index.end() ? nullptr : &list[it->second];
}

//==============================================================================
// Events

CordPoint WorldEvent::position (double t) const noexcept
{
    const double at = std::clamp (t, start, std::max (start, end - 1.0e-3));
    switch (type)
    {
        case Type::leaf:
        {
            Affine blade;
            LeafState life;
            if (flyingLeaf (site, origin, boxHeight, at, motion, canvasBottom, blade, life))
                return blade (5.0f, 0.0f);
            return origin + CordPoint { site.x, site.edge == Edge::top ? 0.0f : boxHeight };
        }
        case Type::perch:
        {
            const auto p = poseSpore (site, boxHeight, at, motion, false);
            return origin + p.cap (capCrown (p.bell));
        }
        case Type::fall:
        {
            Affine cap;
            CapState life;
            if (tumblingCap (site, origin, boxHeight, at, motion, cap, life))
                return cap (0.0f, -3.0f);
            return origin + CordPoint { site.x, -7.0f };
        }
        case Type::splash:
        {
            const auto d = evalDroplet (site, boxHeight, start, false);
            return origin + d.impact;
        }
    }
    return origin;
}

void collectEvents (World w, const SiteTable& table, double from, double to, CordRect region, float canvasBottom, float motion,
                    std::vector<WorldEvent>& out)
{
    out.clear();
    if (! (to > from) || ! finite (region))
        return;
    for (const auto& e : table.entries())
    {
        const auto& r = e.box->bounds;
        const float reachDown = w == World::mossgrove ? 520.0f : (w == World::sporeglow ? 160.0f : 60.0f);
        if (r.x + r.width < region.x || r.x > region.x + region.width || r.y + r.height + reachDown < region.y || r.y - 20.0f > region.y + region.height)
            continue;
        for (const auto& s : *e.sites)
        {
            const auto occurrences = [&] (WorldEvent::Type type, float u0, float u1)
            {
                const double P = s.period, phase = static_cast<double> (s.phase);
                const double first = std::floor (from / P + phase - static_cast<double> (u1)) - 1.0;
                for (double n = first; n < first + 64.0; n += 1.0)
                {
                    const double t0 = (n + static_cast<double> (u0) - phase) * P, t1 = (n + static_cast<double> (u1) - phase) * P;
                    if (t0 >= to)
                        break;
                    if (t1 <= from)
                        continue;
                    WorldEvent ev;
                    ev.type = type;
                    ev.start = t0;
                    ev.end = t1;
                    ev.site = s;
                    ev.origin = { r.x, r.y };
                    ev.boxHeight = r.height;
                    ev.canvasBottom = canvasBottom;
                    ev.motion = motion;
                    out.push_back (ev);
                }
            };
            if (w == World::mossgrove)
            {
                occurrences (WorldEvent::Type::leaf, 0.80f, 1.0f);
            }
            else if (w == World::sporeglow)
            {
                occurrences (WorldEvent::Type::perch, 0.25f, 0.70f);
                occurrences (WorldEvent::Type::fall, 0.80f, 0.96f);
            }
            else if (s.variant == variant::drop && s.fallRoom >= 0.0f)
            {
                occurrences (WorldEvent::Type::splash, 0.93f, 1.0f);
            }
        }
    }
    std::sort (out.begin(), out.end(), [] (const WorldEvent& a, const WorldEvent& b)
    {
        return a.start != b.start ? a.start < b.start : a.site.x < b.site.x;
    });
}

//==============================================================================
// The animals

namespace
{
struct Traits
{
    float lo, hi, chase;   // stroll speeds and the fastest dash, u/s
    float lift;            // above a cable's centre while following it
    float sizeLo, sizeHi, nominal;
    float reach;           // drawing units from its position
    float dashLo;          // the slowest dash (the explorers' visit approach; chase is the fastest)
};

Traits traitsOf (CritterKind k) noexcept
{
    switch (k)
    {
        case CritterKind::moth: return { 14.0f, 26.0f, 26.0f, 8.0f, 18.0f, 22.0f, 20.0f, 11.5f, 26.0f };
        case CritterKind::koi: return { 12.0f, 22.0f, 42.0f, 0.0f, 20.0f, 26.0f, 24.0f, 14.0f, 42.0f };
        // The explorers (step7d-codex-critters-spec.md, Size and movement)
        case CritterKind::jellyfish: return { 10.0f, 16.0f, 24.0f, 11.0f, 20.0f, 23.0f, 21.0f, 14.0f, 18.0f };
        case CritterKind::guineaPig: return { 16.0f, 24.0f, 36.0f, 10.0f, 18.0f, 21.0f, 19.0f, 13.0f, 28.0f };
        case CritterKind::inchworm: return { 6.0f, 10.0f, 18.0f, 0.0f, 18.0f, 20.0f, 19.0f, 13.0f, 12.0f };
        case CritterKind::scoutRobot: return { 20.0f, 30.0f, 42.0f, 10.0f, 16.0f, 18.0f, 16.0f, 12.0f, 34.0f };
        case CritterKind::cyberLadybug: return { 18.0f, 28.0f, 40.0f, 10.0f, 17.0f, 20.0f, 18.0f, 13.0f, 32.0f };
        case CritterKind::surveyDrone: return { 12.0f, 20.0f, 32.0f, 12.0f, 17.0f, 20.0f, 18.0f, 12.0f, 24.0f };
        case CritterKind::squirrel: break;
    }
    return { 18.0f, 32.0f, 46.0f, 7.4f, 16.0f, 20.0f, 19.0f, 12.5f, 46.0f };
}

const char* nameOf (CritterKind k) noexcept
{
    switch (k)
    {
        case CritterKind::moth: return "luna-moth";
        case CritterKind::koi: return "koi";
        case CritterKind::jellyfish: return "jellyfish";
        case CritterKind::guineaPig: return "guineaPig";
        case CritterKind::inchworm: return "inchworm";
        case CritterKind::scoutRobot: return "scoutRobot";
        case CritterKind::cyberLadybug: return "cyberLadybug";
        case CritterKind::surveyDrone: return "surveyDrone";
        case CritterKind::squirrel: break;
    }
    return "squirrel";
}

/** The side views, mirrored in x by `facing`. */
bool sideMirrored (CritterKind k) noexcept { return k == CritterKind::squirrel || k == CritterKind::guineaPig || k == CritterKind::scoutRobot; }

/** A handed-over heading as this kind rests: the jellyfish crown up, side views left or right. */
float neutralHeading (CritterKind k, float h) noexcept
{
    if (! std::isfinite (h))
        h = 0.0f;
    if (k == CritterKind::jellyfish)
        return -0.25f * tau;
    if (sideMirrored (k))
        return std::cos (h) >= 0.0f ? 0.0f : 0.5f * tau;
    return h;
}

constexpr float minuteLength = 60.0f;
constexpr double restIn = 1.0, restOut = 59.0;

/** A box with room for a key cap on its left: what the animals keep clear of. */
CordRect paddedBox (CordRect b) noexcept { return { b.x - 18.0f, b.y - 4.0f, b.width + 22.0f, b.height + 8.0f }; }
bool sameRect (CordRect a, CordRect b) noexcept { return a.x == b.x && a.y == b.y && a.width == b.width && a.height == b.height; }

/** The boxes near a region (padded), into `out` (its capacity is kept). */
void collectObstacles (const CordGeometry* geo, CordRect region, std::vector<CordRect>& out)
{
    out.clear();
    if (geo == nullptr)
        return;
    for (const auto& b : geo->boxes())
    {
        if (! finite (b.bounds))
            continue;
        const CordRect r = paddedBox (b.bounds);
        if (rectsOverlap (r, inflate (region, 40.0f)))
            out.push_back (r);
    }
}

std::vector<CordRect> obstaclesNear (const CordGeometry* geo, CordRect region)
{
    std::vector<CordRect> out;
    collectObstacles (geo, region, out);
    return out;
}

float clearanceAt (CordPoint p, const std::vector<CordRect>& rects, float cap) noexcept
{
    float c = cap;
    for (const auto& r : rects)
        c = std::min (c, rectDistance (p, r));
    return c;
}

bool segmentClear (CordPoint a, CordPoint b, const std::vector<CordRect>& rects, float pad) noexcept
{
    for (const auto& r : rects)
        if (segmentHitsRect (a, b, inflate (r, pad)))
            return false;
    return true;
}

//------------------------------------------------------------------------------
// Step 7E inspections (spec §5): geometry shared by the plans and the poses

using Inspection = CritterPlan::Inspection;

bool inspectsBox (const Inspection* v) noexcept { return v != nullptr && v->type == CritterAction::inspectBox && v->boxIndex >= 0; }

/** A leg into or out of an inspection's viewpoint: the inspected box keeps the stand-off's swept
    clearance (.85 d) instead of the travel padding; every other box keeps the padding. Without
    inspections this is segmentClear. */
bool legClear (CordPoint a, CordPoint b, const std::vector<CordRect>& rects, float pad, const Inspection* ia, const Inspection* ib) noexcept
{
    for (const auto& r : rects)
    {
        if ((inspectsBox (ia) && sameRect (r, paddedBox (ia->box))) || (inspectsBox (ib) && sameRect (r, paddedBox (ib->box))))
            continue;
        if (segmentHitsRect (a, b, inflate (r, pad)))
            return false;
    }
    for (const auto* v : { ia, ib })
        if (inspectsBox (v) && segmentHitsRect (a, b, inflate (v->box, 0.85f * v->standOff)))
            return false;
    return true;
}

/** Y (t, n): a cable inspection's point t along the cable from T, n off it on its side. */
CordPoint alongCable (const Inspection& v, float t, float n) noexcept
{
    const float u = std::clamp (t + 9.0f, 0.0f, 18.0f);
    const auto i = static_cast<std::size_t> (std::min (17.0f, std::floor (u)));
    const float f = u - static_cast<float> (i);
    const CordPoint p = lerp (v.along[i], v.along[i + 1], f);
    const CordPoint nrm = normalised (lerp (v.normals[i], v.normals[i + 1], f), v.normals[9]);
    return p + nrm * n;
}

struct InspectPhase
{
    float p, W, b, w;  // through the hold; attention; h (3p); s (2p)
};

InspectPhase inspectPhase (const Inspection& v, double tm) noexcept
{
    const auto p = static_cast<float> (std::clamp ((tm - v.t0) / inspectionHold, 0.0, 1.0));
    return { p, smooth (0.0f, 0.15f, p) * (1.0f - smooth (0.82f, 1.0f, p)), 0.5f + 0.5f * std::cos (tau * 3.0f * p), std::sin (tau * 2.0f * p) };
}

/** The inspection held at minute time tm, or null. */
const Inspection* inspectionAt (const CritterPlan& plan, double tm) noexcept
{
    for (int i = 0; i < std::min (plan.inspectionCount, static_cast<int> (plan.inspections.size())); ++i)
    {
        const auto& v = plan.inspections[static_cast<std::size_t> (i)];
        if (v.t0 >= 0.0 && tm >= v.t0 && tm <= v.t1)
            return &v;
    }
    return nullptr;
}

/** The inspection whose viewpoint is p, or null. */
const Inspection* inspectionWithViewpoint (const std::array<Inspection, 2>& list, int count, CordPoint p) noexcept
{
    for (int i = 0; i < std::min (count, 2); ++i)
    {
        const auto& v = list[static_cast<std::size_t> (i)];
        if (v.viewpoint.x == p.x && v.viewpoint.y == p.y)
            return &v;
    }
    return nullptr;
}

/** Where an inspection moves the animal off its viewpoint (the moth's figure eight, the koi's
    approach, the drone's lateral hover, cable tracking), weighted by m W. */
CordPoint inspectOffset (const CritterPlan& plan, double tm) noexcept
{
    const auto* v = inspectionAt (plan, tm);
    if (v == nullptr)
        return {};
    const auto ph = inspectPhase (*v, tm);
    const float weight = plan.motion * ph.W;
    if (! (weight > 0.0f))
        return {};
    const bool box = v->type == CritterAction::inspectBox;
    const CordPoint N = box ? v->tangent : v->normals[9];
    const CordPoint L { -N.y, N.x };
    CordPoint want = v->viewpoint;
    switch (plan.kind)
    {
        case CritterKind::moth:
            want = box ? v->target + L * (4.0f * ph.w) + N * (16.0f + 1.8f * std::sin (tau * 4.0f * ph.p))
                       : alongCable (*v, 6.0f * ph.w, 14.0f - 3.0f * ph.b);
            break;
        case CritterKind::koi:
            want = box ? v->viewpoint - N * (12.0f * ph.b) : alongCable (*v, 6.0f * ph.w, 13.0f + 2.0f * std::sin (tau * 4.0f * ph.p));
            break;
        case CritterKind::surveyDrone:
            if (box)
                want = v->viewpoint + L * (5.0f * ph.w);
            break;
        case CritterKind::guineaPig:
            if (! box)
                want = alongCable (*v, 4.0f * ph.w, 11.0f - 2.0f * ph.b);
            break;
        case CritterKind::squirrel:
        case CritterKind::jellyfish:
        case CritterKind::inchworm:
        case CritterKind::scoutRobot:
        case CritterKind::cyberLadybug: break;
    }
    const CordPoint off = (want - v->viewpoint) * weight;
    return finite (off) ? off : CordPoint {};
}

/** A point along a polyline by arc length. */
CordPoint pointAlong (const std::vector<CordPoint>& path, const std::vector<float>& arc, float s) noexcept
{
    if (path.empty() || arc.size() != path.size())
        return {};
    if (path.size() == 1 || s <= 0.0f)
        return path.front();
    if (s >= arc.back())
        return path.back();
    const auto it = std::upper_bound (arc.begin(), arc.end(), s);
    const auto k = static_cast<std::size_t> (std::max<std::ptrdiff_t> (1, it - arc.begin()));
    const float a0 = arc[k - 1], a1 = arc[k];
    return lerp (path[k - 1], path[k], a1 > a0 ? (s - a0) / (a1 - a0) : 0.0f);
}

/** The polyline's direction at arc s (fallback for a point). */
CordPoint directionAlong (const std::vector<CordPoint>& path, const std::vector<float>& arc, float s, CordPoint fallback) noexcept
{
    if (path.size() < 2 || arc.size() != path.size())
        return fallback;
    const auto it = std::upper_bound (arc.begin(), arc.end(), s);
    auto k = static_cast<std::size_t> (std::clamp<std::ptrdiff_t> (it - arc.begin(), 1, static_cast<std::ptrdiff_t> (path.size()) - 1));
    while (k + 1 < path.size() && length (path[k] - path[k - 1]) < 1.0e-4f)
        ++k;
    return normalised (path[k] - path[k - 1], fallback);
}

float pathArcAt (const CritterPlan& plan, double tm) noexcept
{
    float s = 0.0f;
    for (const auto& leg : plan.legs)
    {
        if (tm < leg.t0)
            break;
        if (tm >= leg.t1)
        {
            s = leg.s1;
            continue;
        }
        // Constant speed between short ramps, with no jump in speed
        const double T = leg.t1 - leg.t0;
        const double ramp = std::min (0.35, 0.5 * T);
        const double x = tm - leg.t0;
        const double v = 1.0 / (T - ramp);
        double f = 0.0;
        if (x < ramp)
            f = 0.5 * v * x * x / ramp;
        else if (x > T - ramp)
            f = 1.0 - 0.5 * v * (T - x) * (T - x) / ramp;
        else
            f = v * (x - 0.5 * ramp);
        return leg.s0 + (leg.s1 - leg.s0) * static_cast<float> (std::clamp (f, 0.0, 1.0));
    }
    return s;
}

CordPoint pathAt (const CritterPlan& plan, float s) noexcept
{
    if (plan.path.empty())
        return {};
    if (plan.path.size() == 1 || s <= 0.0f)
        return plan.path.front();
    if (s >= plan.arc.back())
        return plan.path.back();
    const auto it = std::upper_bound (plan.arc.begin(), plan.arc.end(), s);
    const auto k = static_cast<std::size_t> (std::max<std::ptrdiff_t> (1, it - plan.arc.begin()));
    const float a0 = plan.arc[k - 1], a1 = plan.arc[k];
    return lerp (plan.path[k - 1], plan.path[k], a1 > a0 ? (s - a0) / (a1 - a0) : 0.0f);
}

/** The stroll's position at tm, an inspection's movement included (no encounter detours). */
CordPoint basePos (const CritterPlan& plan, double tm) noexcept { return pathAt (plan, pathArcAt (plan, tm)) + inspectOffset (plan, tm); }

/** Where an encounter wants the animal at minute time tm (its target plus the contact offset). */
CordPoint encounterTarget (const CritterPlan::Encounter& e, double tm, double start) noexcept
{
    // A boop stays where it happened: the animal lets a falling target go on without it
    const CordPoint p = e.event.position (start + std::min (tm, e.circle ? e.tl : e.tc));
    if (! e.circle)
        return p + e.offset;
    const double span = std::max (0.1, e.tl - e.tc);
    const float turn = static_cast<float> (std::clamp ((tm - e.tc) / span, 0.0, 1.0));
    const float a = e.phase + tau * turn;
    return p + CordPoint { 11.0f * std::cos (a), 11.0f * std::sin (a) };
}

float encounterWeight (const CritterPlan::Encounter& e, double tm) noexcept
{
    const auto t = static_cast<float> (tm);
    if (tm <= e.ta || tm >= e.tb)
        return 0.0f;
    if (tm < e.tc)
        return smooth (static_cast<float> (e.ta), static_cast<float> (e.tc), t);
    if (tm <= e.tl)
        return 1.0f;
    return 1.0f - smooth (static_cast<float> (e.tl), static_cast<float> (e.tb), t);
}

CordPoint positionAt (const CritterPlan& plan, double tm) noexcept
{
    CordPoint p = basePos (plan, tm);
    for (const auto& e : plan.encounters)
        if (const float w = encounterWeight (e, tm); w > 0.0f)
            p = lerp (p, encounterTarget (e, tm, plan.start), w);
    return p;
}

/** A dense Catmull-Rom from home through the control points to plan.end (home again, unless it is
    open), the tangents at both ends fixed to `heading` and plan.endHeading, each span checked against the boxes (a span that strays is drawn straight; its chord was checked). */
void sampleLoop (CritterPlan& plan, const std::vector<CordPoint>& ctrl, float heading, const std::vector<CordRect>& rects, float pad,
                 std::vector<float>& ctrlArc, bool straight = false)
{
    const std::size_t n = ctrl.size();
    const bool open = plan.open;
    plan.path.clear();
    plan.arc.clear();
    ctrlArc.assign (n + 1, 0.0f);
    if (n < (open ? 1u : 2u))
    {
        plan.path.push_back (ctrl.empty() ? CordPoint {} : ctrl.front());
        plan.arc.push_back (0.0f);
        plan.length = 0.0f;
        return;
    }
    auto nodes = ctrl;
    nodes.push_back (open ? plan.end : ctrl[0]);
    std::vector<CordPoint> m (n + 1);
    for (std::size_t i = 1; i < n; ++i)
        m[i] = (nodes[i + 1] - nodes[i - 1]) * 0.5f;
    {
        const float first = length (nodes[1] - nodes[0]), last = length (nodes[n] - nodes[n - 1]), both = 0.5f * (first + last);
        const float endHeading = open ? plan.endHeading : heading;
        m[0] = CordPoint { std::cos (heading), std::sin (heading) } * (open ? first : both);
        m[n] = CordPoint { std::cos (endHeading), std::sin (endHeading) } * (open ? last : both);
    }
    plan.path.push_back (ctrl[0]);
    plan.arc.push_back (0.0f);
    for (std::size_t i = 0; i < n; ++i)
    {
        const auto a = nodes[i], b = nodes[i + 1];
        const RouteCurve curve { a, a + m[i] * (1.0f / 3.0f), b - m[i + 1] * (1.0f / 3.0f), b };
        const float chord = length (b - a);
        const int steps = std::clamp (static_cast<int> (chord / 3.0f), 4, 48);
        bool clear = ! straight;
        for (int k = 1; k <= steps && clear; ++k)
        {
            const auto p0 = curve.at (static_cast<float> (k - 1) / static_cast<float> (steps)), p1 = curve.at (static_cast<float> (k) / static_cast<float> (steps));
            clear = segmentClear (p0, p1, rects, pad);
        }
        for (int k = 1; k <= steps; ++k)
        {
            const float t = static_cast<float> (k) / static_cast<float> (steps);
            const auto p = clear ? curve.at (t) : lerp (a, b, t);
            plan.arc.push_back (plan.arc.back() + length (p - plan.path.back()));
            plan.path.push_back (p);
        }
        ctrlArc[i + 1] = plan.arc.back();
    }
    plan.length = plan.arc.back();
}

/** A stretch of a clear cable the animal may follow, appended to `ctrl` (only its last point pauses). */
bool appendCableLeg (const CritterInput& in, const CritterState& st, const std::vector<CordRect>& rects, const Traits& tr, float reach,
                     CordPoint from, float fromPad, const Inspection* fromV, float h0, float h1, float h2, std::vector<CordPoint>& ctrl, std::vector<bool>& pause)
{
    if (in.geo == nullptr)
        return false;
    const auto& runs = in.geo->runs();
    const std::size_t count = runs.size();
    if (count == 0)
        return false;
    const auto first = static_cast<std::size_t> (h0 * static_cast<float> (count)) % count;
    const float lift = in.kind == CritterKind::squirrel ? tr.lift * st.scale + 1.0f : tr.lift;
    for (std::size_t k = 0; k < std::min<std::size_t> (count, 24); ++k)
    {
        const std::size_t i = (first + k) % count;
        const auto* route = in.geo->route (static_cast<int> (i));
        if (route == nullptr || route->points.size() < 2 || route->length < 60.0f)
            continue;
        const auto& b = route->bounds;
        if (rectDistance (st.home, b) > st.roam)
            continue;
        const float L = route->length;
        const float want = std::min (40.0f + 50.0f * h1, L - 30.0f);
        if (want < 30.0f)
            continue;
        const float d0 = 15.0f + (L - 30.0f - want) * h2;
        std::vector<CordPoint> pts;
        bool ok = true;
        for (float d = d0; d <= d0 + want + 0.01f && ok; d += 8.0f)
        {
            const auto sample = routeSample (*route, d);
            const CordPoint tangent = normalised (sample.tangent);
            CordPoint up { -tangent.y, tangent.x };
            if (up.y > 0.0f)
                up = up * -1.0f;
            if (in.kind == CritterKind::squirrel && std::abs (tangent.y) > 0.55f)
                ok = false;
            const auto& occ = runs[i].occlusions;
            const float t = d / L;
            for (const auto o : occ)
                if (t >= o.enter - 0.02f && t <= o.exit + 0.02f)
                    ok = false;
            const CordPoint p = sample.position + up * lift;
            if (! finite (p) || clearanceAt (p, rects, 100.0f) < reach + 1.0f || length (p - st.home) > st.roam * 1.2f)
                ok = false;
            pts.push_back (p);
        }
        if (! ok || pts.size() < 3 || ! legClear (from, pts.front(), rects, fromPad, fromV, nullptr))
            continue;
        for (std::size_t j = 0; j < pts.size(); ++j)
        {
            ctrl.push_back (pts[j]);
            pause.push_back (j + 1 == pts.size());
        }
        return true;
    }
    return false;
}

/** Spec §5: this minute's inspections, at most one box edge and one cable, in priority order (even
    plan minutes box first). Each viewpoint V lies in the strolling area, its target T in view,
    clear of every other box by `pad`, with clear legs from home (or the first viewpoint) and back
    home. Within a class: the nearest to home, ties by geometry index then sample order. */
int findInspections (const CritterInput& in, const CritterState& st, const std::vector<CordRect>& rects, float pad, float homePad, long long minute,
                     std::array<Inspection, 2>& out)
{
    if (in.geo == nullptr)
        return 0;
    const auto tune = critterTuning (in.kind);
    struct Candidate
    {
        int sub;
        float distance;
        int a, b;
        Inspection v;
    };
    std::vector<Candidate> boxes, cables;

    // V in the area and near home, T in view, V clear of every box but the inspected one
    const auto accept = [&] (const Inspection& v)
    {
        if (! finite (v.viewpoint) || ! finite (v.target) || ! contains (st.area, v.viewpoint) || ! contains (in.view, v.target))
            return false;
        const float distance = length (v.viewpoint - st.home);
        if (distance > 1.2f * st.roam || distance < 12.0f)
            return false;
        const bool box = v.type == CritterAction::inspectBox;
        const CordRect skip = box ? paddedBox (v.box) : CordRect {};
        float c = 100.0f;
        for (const auto& r : rects)
            if (! (box && sameRect (r, skip)))
                c = std::min (c, rectDistance (v.viewpoint, r));
        return c >= pad;
    };

    // Box edges: midpoints and 7 u in from either corner, top / right / bottom / left, clear of ports
    const auto& geoBoxes = in.geo->boxes();
    for (std::size_t i = 0; i < geoBoxes.size(); ++i)
    {
        const auto& bx = geoBoxes[i];
        const auto& r = bx.bounds;
        if (! finite (r) || r.width <= 0.0f || r.height <= 0.0f || rectDistance (st.home, r) > 1.4f * st.roam)
            continue;
        const CordPoint starts[] { { r.x, r.y }, { r.x + r.width, r.y }, { r.x + r.width, r.y + r.height }, { r.x, r.y + r.height } };
        const CordPoint along[] { { 1.0f, 0.0f }, { 0.0f, 1.0f }, { -1.0f, 0.0f }, { 0.0f, -1.0f } };
        const CordPoint normals[] { { 0.0f, -1.0f }, { 1.0f, 0.0f }, { 0.0f, 1.0f }, { -1.0f, 0.0f } };
        const float lengths[] { r.width, r.height, r.width, r.height };
        for (int e = 0; e < 4; ++e)
        {
            const auto ei = static_cast<std::size_t> (e);
            const float edge = lengths[ei];
            const float offsets[] { 0.5f * edge, 7.0f, edge - 7.0f };
            for (int s = 0; s < 3; ++s)
            {
                if (s > 0 && edge < 28.0f)
                    continue;  // a short edge has only its midpoint
                const CordPoint T = starts[ei] + along[ei] * offsets[static_cast<std::size_t> (s)];
                bool clearPorts = true;
                for (const bool input : { true, false })
                    for (int p = 0; p < (input ? bx.numInputs : bx.numOutputs) && clearPorts; ++p)
                        clearPorts = length (CordGeometry::port (bx, p, input) - T) >= portExclusion;
                if (! clearPorts)
                    continue;
                Inspection v;
                v.type = CritterAction::inspectBox;
                v.target = T;
                v.tangent = normals[ei];
                v.standOff = tune.boxStandOff;
                v.viewpoint = T + normals[ei] * v.standOff;
                v.boxIndex = static_cast<int> (i);
                v.box = r;
                if (! accept (v))
                    continue;
                // The squirrel and the pig would rather rise against a vertical side
                const bool vertical = e == 1 || e == 3;
                const int sub = (in.kind == CritterKind::squirrel || in.kind == CritterKind::guineaPig) && ! vertical ? 1 : 0;
                boxes.push_back ({ sub, length (v.viewpoint - st.home), static_cast<int> (i), e * 3 + s, v });
            }
        }
    }

    // Cables: crossings first (sampled on the upper run), then .5, .25, .75 of each visible interval
    const auto& runs = in.geo->runs();
    std::vector<CordGeometry::Interval> hidden, visible;
    const auto hiddenBetween = [] (const CordGeometry::Run& run, float t0, float t1)
    {
        for (const auto o : run.occlusions)
            if (t1 >= o.enter && t0 <= o.exit)
                return true;
        return false;
    };
    const auto considerCable = [&] (int sub, std::size_t cord, float dist, int order)
    {
        const auto& run = runs[cord];
        const float L = run.length;
        if (! std::isfinite (L) || ! std::isfinite (dist) || L <= 0.0f || dist - 9.0f < 8.0f || dist + 9.0f > L - 8.0f)
            return;
        if (hiddenBetween (run, (dist - 9.0f) / L, (dist + 9.0f) / L))
            return;
        const int ci = static_cast<int> (cord);
        const auto sample = in.geo->sampleAtDistance (ci, dist);
        if (! finite (sample.position) || ! finite (sample.tangent) || length (sample.tangent) < 0.5f)
            return;
        const CordPoint U = normalised (sample.tangent), N0 { -U.y, U.x };
        for (const float side : { 1.0f, -1.0f })
        {
            Inspection v;
            v.type = CritterAction::inspectCable;
            v.target = sample.position;
            v.tangent = U;
            v.standOff = tune.cableStandOff;
            v.viewpoint = sample.position + N0 * (side * v.standOff);
            v.cordIndex = ci;
            v.cordDist = dist;
            v.cordSide = side;
            if (! accept (v))
                continue;
            bool ok = true;
            for (std::size_t j = 0; j < v.along.size() && ok; ++j)
            {
                const auto q = in.geo->sampleAtDistance (ci, dist + static_cast<float> (j) - 9.0f);
                ok = finite (q.position) && finite (q.tangent) && length (q.tangent) >= 0.5f;
                if (ok)
                {
                    const CordPoint u = normalised (q.tangent);
                    v.along[j] = q.position;
                    v.normals[j] = CordPoint { -u.y, u.x } * side;
                }
            }
            if (ok)
                cables.push_back ({ sub, length (v.viewpoint - st.home), ci, order, v });
            return;
        }
    };
    for (std::size_t i = 0; i < runs.size(); ++i)
    {
        const auto& run = runs[i];
        if (! std::isfinite (run.length) || run.length < 34.0f)
            continue;
        const auto* route = in.geo->route (static_cast<int> (i));
        const CordRect bounds = route != nullptr ? route->bounds
                                                 : CordRect { std::min (run.a.x, run.b.x), std::min (run.a.y, run.b.y), std::abs (run.b.x - run.a.x), std::abs (run.b.y - run.a.y) };
        if (! finite (bounds) || rectDistance (st.home, bounds) > 1.2f * st.roam + 24.0f)
            continue;
        for (std::size_t c = 0; c < run.crossings.size(); ++c)
        {
            const auto& x = run.crossings[c];
            if (x.other <= i || x.other >= runs.size())
                continue;
            const auto& other = runs[x.other];
            if (hiddenBetween (run, x.t, x.t) || hiddenBetween (other, x.otherT, x.otherT))
                continue;
            const bool upperIsThis = run.rank > other.rank;
            const std::size_t cord = upperIsThis ? i : x.other;
            considerCable (0, cord, (upperIsThis ? x.t : x.otherT) * runs[cord].length, static_cast<int> (c));
        }
        hidden.assign (run.occlusions.begin(), run.occlusions.end());
        CordGeometry::visibleSegments (hidden, visible);
        for (std::size_t n = 0; n < visible.size(); ++n)
        {
            const float e0 = visible[n].enter, e1 = visible[n].exit;
            const float fractions[] { 0.5f, 0.25f, 0.75f };
            for (int f = 0; f < 3; ++f)
                considerCable (1, i, (e0 + fractions[f] * (e1 - e0)) * run.length, 1000 + static_cast<int> (n) * 3 + f);
        }
    }

    const auto order = [] (const Candidate& x, const Candidate& y)
    {
        if (x.sub != y.sub) return x.sub < y.sub;
        if (x.distance != y.distance) return x.distance < y.distance;
        if (x.a != y.a) return x.a < y.a;
        return x.b < y.b;
    };
    std::sort (boxes.begin(), boxes.end(), order);
    std::sort (cables.begin(), cables.end(), order);

    // The first candidate (of at most 48 tried) with a clear way there from `from` and back home
    const auto pick = [&] (const std::vector<Candidate>& list, CordPoint from, const Inspection* fromV) -> const Candidate*
    {
        const bool fromHome = fromV == nullptr;
        for (std::size_t i = 0; i < std::min<std::size_t> (48, list.size()); ++i)
        {
            const auto& c = list[i];
            if (! fromHome && length (c.v.viewpoint - from) < 12.0f)
                continue;
            if (legClear (from, c.v.viewpoint, rects, fromHome ? homePad : pad, fromV, &c.v) && legClear (c.v.viewpoint, st.home, rects, homePad, &c.v, nullptr))
                return &c;
        }
        return nullptr;
    };
    const bool boxFirst = ((minute % 2) + 2) % 2 == 0;
    const auto& primary = boxFirst ? boxes : cables;
    const auto& secondary = boxFirst ? cables : boxes;
    int count = 0;
    if (const auto* a = pick (primary, st.home, nullptr))
    {
        out[0] = a->v;
        count = 1;
        if (const auto* b = pick (secondary, a->v.viewpoint, &out[0]))
            out[static_cast<std::size_t> (count++)] = b->v;
    }
    else if (const auto* c = pick (secondary, st.home, nullptr))
    {
        out[0] = c->v;
        count = 1;
    }
    return count;
}

//------------------------------------------------------------------------------
// Ways round the boxes, and treks

/** A way from `from` to `to` clear of the rects by pad (by startPad next to `from`, by what there is
    next to `to`): the straight line, else the shortest over a grid with its corners cut. Appends the
    points after `from`, `to` last. False when there is none within 160 u of the two (and inside
    `within`, if both are). */
bool findWay (CordPoint from, CordPoint to, const std::vector<CordRect>& rects, float pad, float startPad, std::vector<CordPoint>& out, const CordRect* within = nullptr)
{
    if (! finite (from) || ! finite (to))
        return false;
    const float endPad = std::min (pad, std::max (0.0f, clearanceAt (to, rects, 100.0f) - 0.25f));
    if (segmentClear (from, to, rects, std::min (startPad, endPad)))
    {
        out.push_back (to);
        return true;
    }
    const CordRect area { std::min (from.x, to.x) - 160.0f, std::min (from.y, to.y) - 160.0f, std::abs (to.x - from.x) + 320.0f, std::abs (to.y - from.y) + 320.0f };
    const float step = std::max (12.0f, std::max (area.width, area.height) / 110.0f);
    const int nx = static_cast<int> (area.width / step) + 1, ny = static_cast<int> (area.height / step) + 1;
    const auto at = [&] (int x, int y) { return CordPoint { area.x + step * static_cast<float> (x), area.y + step * static_cast<float> (y) }; };
    const auto index = [&] (int x, int y) { return static_cast<std::size_t> (y * nx + x); };
    const std::size_t count = index (nx - 1, ny - 1) + 1;
    std::vector<char> blocked (count, 0);
    if (within != nullptr && contains (*within, from) && contains (*within, to))
        for (int y = 0; y < ny; ++y)
            for (int x = 0; x < nx; ++x)
                blocked[index (x, y)] = contains (*within, at (x, y)) ? 0 : 1;
    for (const auto& r : rects)
    {
        const CordRect g = inflate (r, pad);
        if (! rectsOverlap (g, area))
            continue;
        const auto cell = [&] (float v, int n) { return static_cast<int> (std::clamp (v, 0.0f, static_cast<float> (n - 1))); };
        const int x0 = cell (std::ceil ((g.x - area.x) / step), nx), x1 = cell (std::floor ((g.x + g.width - area.x) / step), nx);
        const int y0 = cell (std::ceil ((g.y - area.y) / step), ny), y1 = cell (std::floor ((g.y + g.height - area.y) / step), ny);
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x)
                blocked[index (x, y)] = 1;
    }

    // A*: `count` stands for the goal, reached from any free grid point with a clear line to it
    struct Open
    {
        float score, cost;
        std::size_t node;
        bool operator< (const Open& o) const noexcept { return score > o.score; }
    };
    constexpr float unreached = std::numeric_limits<float>::max();
    std::vector<float> cost (count + 1, unreached);
    std::vector<std::size_t> via (count + 1, count);
    std::priority_queue<Open> queue;
    const auto offer = [&] (std::size_t node, CordPoint p, float c, std::size_t previous)
    {
        if (c >= cost[node])
            return;
        cost[node] = c;
        via[node] = previous;
        queue.push ({ c + length (to - p), c, node });
    };
    const auto near = [&] (CordPoint p, float clear, const auto& use)
    {
        const int cx = static_cast<int> ((p.x - area.x) / step), cy = static_cast<int> ((p.y - area.y) / step);
        for (int y = std::max (0, cy - 4); y <= std::min (ny - 1, cy + 5); ++y)
            for (int x = std::max (0, cx - 4); x <= std::min (nx - 1, cx + 5); ++x)
                if (blocked[index (x, y)] == 0 && segmentClear (p, at (x, y), rects, clear))
                    use (index (x, y), at (x, y));
    };
    near (from, startPad, [&] (std::size_t node, CordPoint p) { offer (node, p, length (p - from), node); });
    std::vector<char> last (count, 0);
    near (to, endPad, [&] (std::size_t node, CordPoint) { last[node] = 1; });
    while (! queue.empty())
    {
        const auto top = queue.top();
        queue.pop();
        if (top.node == count)
            break;
        if (top.cost > cost[top.node])
            continue;
        const int x = static_cast<int> (top.node) % nx, y = static_cast<int> (top.node) / nx;
        const auto p = at (x, y);
        if (last[top.node] != 0)
            offer (count, to, top.cost + length (to - p), top.node);
        for (int dy = -1; dy <= 1; ++dy)
            for (int dx = -1; dx <= 1; ++dx)
            {
                const int qx = x + dx, qy = y + dy;
                if ((dx == 0 && dy == 0) || qx < 0 || qy < 0 || qx >= nx || qy >= ny || blocked[index (qx, qy)] != 0)
                    continue;
                if (dx != 0 && dy != 0 && (blocked[index (qx, y)] != 0 || blocked[index (x, qy)] != 0))
                    continue;
                offer (index (qx, qy), at (qx, qy), top.cost + step * (dx != 0 && dy != 0 ? 1.41421356f : 1.0f), top.node);
            }
    }
    if (! (cost[count] < unreached))
        return false;

    std::vector<CordPoint> points { to };
    for (std::size_t node = via[count];; node = via[node])
    {
        points.push_back (at (static_cast<int> (node) % nx, static_cast<int> (node) / nx));
        if (via[node] == node)
            break;
    }
    points.push_back (from);
    std::reverse (points.begin(), points.end());
    for (std::size_t i = 0; i + 1 < points.size();)
    {
        std::size_t k = points.size() - 1;
        for (; k > i + 1; --k)
            if (segmentClear (points[i], points[k], rects, std::min (i == 0 ? startPad : pad, k + 1 == points.size() ? endPad : pad)))
                break;
        out.push_back (points[k]);
        i = k;
    }
    return true;
}

/** The padded boxes as the boxes themselves. */
std::vector<CordRect> withoutPadding (std::vector<CordRect> rects)
{
    for (auto& r : rects)
        r = { r.x + 18.0f, r.y + 4.0f, r.width - 22.0f, r.height - 8.0f };
    return rects;
}

/** Where it may stroll: the view, or the whole patch (and the view) where the view follows it. */
CordRect strollArea (const CritterInput& in, float reach) noexcept
{
    CordRect area = inflate (in.view, -(reach + 2.0f));
    if (in.zoom >= followZoom && in.geo != nullptr)
        for (const auto& b : in.geo->boxes())
            if (finite (b.bounds))
                area = unite (area, inflate (b.bounds, 80.0f));
    return area;
}

/** A trek: a way of at most `most` u from `from` to a far spot of the strolling area, in short pieces
    (stop: where it pauses). Empty when there is nowhere to go. */
struct Trek
{
    std::vector<CordPoint> points;
    std::vector<bool> stop;
};

template <class Hash>
Trek findTrek (const CritterState& st, const std::vector<CordRect>& padded, const Inspection* fromV, CordPoint from, float pad, float fromPad, float most, const Hash& h)
{
    Trek trek;
    const auto& a = st.area;
    if (! (a.width > 0.0f) || ! (a.height > 0.0f))
        return trek;
    // The box it has just looked at may be left as close as it stood to it
    auto rects = padded;
    if (inspectsBox (fromV))
        for (auto& r : rects)
            if (sameRect (r, paddedBox (fromV->box)))
                r = inflate (fromV->box, 0.85f * fromV->standOff - pad);

    struct Goal
    {
        float score;
        CordPoint p;
    };
    std::vector<Goal> goals;
    for (int i = 0; i < 24; ++i)
    {
        CordPoint p { a.x + a.width * h (100 + i), a.y + a.height * h (130 + i) };
        if (const float d = length (p - from); d > most)
            p = from + (p - from) * (most / d);
        const float d = length (p - from);
        if (d < 60.0f || ! contains (a, p) || clearanceAt (p, padded, 100.0f) < pad + 1.0f)
            continue;
        goals.push_back ({ d + 0.6f * std::min (most, length (p - st.cameFrom)), p });
    }
    std::stable_sort (goals.begin(), goals.end(), [] (const Goal& x, const Goal& y) { return x.score > y.score; });
    std::vector<CordPoint> way;
    for (std::size_t i = 0; i < std::min<std::size_t> (3, goals.size()) && way.empty(); ++i)
        findWay (from, goals[i].p, rects, pad, fromPad, way, &a);
    if (way.empty() && ! goals.empty())
    {
        // It stands in a narrow gap or among boxes (it ate there): out close by them, or behind one
        const auto bare = withoutPadding (padded);
        const float bareFrom = std::clamp (clearanceAt (from, bare, 100.0f) - 0.25f, 0.0f, 1.0f);
        for (std::size_t i = 0; i < std::min<std::size_t> (3, goals.size()) && way.empty(); ++i)
            findWay (from, goals[i].p, bare, 1.0f, bareFrom, way, &a);
        if (way.empty())
            way.push_back (goals.front().p);
    }

    float gone = 0.0f, sinceStop = 0.0f, nextStop = 80.0f + 140.0f * h (160);
    CordPoint at = from;
    int stops = 0;
    for (const auto& to : way)
    {
        const float d = length (to - at);
        const int pieces = std::max (1, static_cast<int> (std::ceil (d / 40.0f)));
        for (int k = 1; k <= pieces && gone < most; ++k)
        {
            const float piece = d / static_cast<float> (pieces);
            gone += piece;
            sinceStop += piece;
            const bool stop = sinceStop >= nextStop;
            if (stop)
            {
                sinceStop = 0.0f;
                nextStop = 80.0f + 140.0f * h (161 + ++stops);
            }
            trek.points.push_back (lerp (at, to, static_cast<float> (k) / static_cast<float> (pieces)));
            trek.stop.push_back (stop);
        }
        at = to;
    }
    return trek;
}

/** How a trek's minute ends: facing the way it came in. */
float arrivalHeading (CritterKind kind, float homeHeading, CordPoint before, CordPoint end) noexcept
{
    if (kind == CritterKind::moth)
        return homeHeading;
    if (sideMirrored (kind) && std::abs (end.x - before.x) < 1.0f)
        return homeHeading;
    return neutralHeading (kind, std::atan2 (end.y - before.y, end.x - before.x));
}

void buildPlan (CritterState& st, const CritterInput& in, long long minute, double start, const EventSource& events)
{
    auto& plan = st.plan;
    plan = {};
    plan.start = start;
    plan.kind = in.kind;
    plan.motion = std::clamp (std::isfinite (in.motion) ? in.motion : 1.0f, 0.0f, 1.0f);
    const auto tr = traitsOf (in.kind);
    const float reach = critterReach (in.kind, st.scale);
    const auto id = std::string (nameOf (in.kind));
    const int mi = static_cast<int> (minute % 1000000);
    const auto h = [&] (int a) { return hashUnit (id, { mi, st.serial, a }); };
    plan.end = st.home;
    plan.endHeading = st.homeHeading;
    CordRect region { st.home.x - st.roam - 40.0f, st.home.y - st.roam - 40.0f, 2.0f * st.roam + 80.0f, 2.0f * st.roam + 80.0f };
    // Everything it may reach on a trek, a swoop or a dash, not only the region it strolls in
    const float trekMost = 30.0f * tr.hi;
    const float far = 2.4f * st.roam + 60.0f + trekMost;
    const auto rects = obstaclesNear (in.geo, { st.home.x - far, st.home.y - far, 2.0f * far, 2.0f * far });
    // A home closer to a box than the padding (seeded, or where a meal ended) may still be left
    const float legPad = 0.8f * reach;
    const float homePad = std::min (legPad, std::max (0.0f, clearanceAt (st.home, rects, 100.0f) - 0.25f));

    // Step 7E: up to two inspections take the first stops
    std::array<Inspection, 2> found {};
    const int nFound = findInspections (in, st, rects, legPad, homePad, minute, found);
    const auto inspectionOf = [&] (CordPoint p) { return inspectionWithViewpoint (found, nFound, p); };
    const auto padFrom = [&] (CordPoint p) { return p.x == st.home.x && p.y == st.home.y ? homePad : legPad; };

    // 5-8 waypoints round home, each through clear space, one stretch along a cable
    std::vector<CordPoint> ctrl { st.home };
    std::vector<bool> pause { false };
    std::vector<int> role { 0 };  // 1 the first inspection, 3 the second
    const int W = 5 + std::min (3, static_cast<int> (h (0) * 4.0f));
    const float theta0 = tau * h (1);
    const int cableAt = std::max (nFound + 1, 1 + std::min (W - 1, static_cast<int> (h (2) * static_cast<float> (W))));
    bool cableDone = h (3) > 0.6f;
    CordPoint prev = st.home;
    std::vector<CordRect> nearby;
    if (in.geo != nullptr)
        for (const auto& b : in.geo->boxes())
            if (finite (b.bounds) && rectDistance (st.home, b.bounds) < 1.4f * st.roam)
                nearby.push_back (b.bounds);
    // Most minutes are a trek to somewhere else, once it has looked at things here; the others
    // (never where the view follows it) a stroll round home, with calls on what the boxes shed
    const bool trekking = in.zoom >= followZoom || h (90) < 0.75f;
    const int visitA = 1 + std::min (W - 1, static_cast<int> (h (8) * static_cast<float> (W))), visitB = h (9) < 0.5f ? 1 + (visitA + W / 2) % W : -1;
    for (int k = 1; k <= W; ++k)
    {
        if (k <= nFound)
        {
            prev = found[static_cast<std::size_t> (k - 1)].viewpoint;
            ctrl.push_back (prev);
            pause.push_back (true);
            role.push_back (k == 1 ? 1 : 3);
            continue;
        }
        if (! cableDone && k == cableAt)
        {
            cableDone = true;
            if (appendCableLeg (in, st, rects, tr, reach, prev, padFrom (prev), inspectionOf (prev), h (4), h (5), h (6), ctrl, pause))
            {
                role.resize (ctrl.size(), 0);
                prev = ctrl.back();
                continue;
            }
        }
        if (trekking && k == nFound + 1)
        {
            // A cable near by is followed first, where there is one
            if (! cableDone && appendCableLeg (in, st, rects, tr, reach, prev, padFrom (prev), inspectionOf (prev), h (4), h (5), h (6), ctrl, pause))
            {
                role.resize (ctrl.size(), 0);
                prev = ctrl.back();
            }
            cableDone = true;
            const auto trek = findTrek (st, rects, inspectionOf (prev), prev, legPad, padFrom (prev), trekMost, h);
            if (! trek.points.empty())
            {
                ctrl.insert (ctrl.end(), trek.points.begin(), trek.points.end() - 1);
                pause.insert (pause.end(), trek.stop.begin(), trek.stop.end() - 1);
                role.resize (ctrl.size(), 0);
                plan.open = true;
                plan.end = trek.points.back();
                plan.endHeading = arrivalHeading (in.kind, st.homeHeading, ctrl.back(), plan.end);
                for (const auto& p : trek.points)
                    region = unite (region, { p.x - 60.0f, p.y - 60.0f, 120.0f, 120.0f });
                break;
            }
        }
        const float theta = theta0 + tau * (static_cast<float> (k) + 0.5f * (h (10 + k) - 0.5f)) / static_cast<float> (W + 1);
        const float r = st.roam * (0.4f + 0.6f * h (20 + k));
        CordPoint target = st.home + CordPoint { std::cos (theta), std::sin (theta) } * r;
        // One or two calls on a nearby box, where what it sheds can be met: above its caps for the
        // moth, below it for the squirrel's leaves and the koi's ripples
        const bool visiting = (k == visitA || k == visitB) && ! nearby.empty();
        if (visiting)
        {
            const auto& b = nearby[static_cast<std::size_t> (h (60 + k) * static_cast<float> (nearby.size())) % nearby.size()];
            target = in.kind == CritterKind::moth ? CordPoint { b.x + 0.5f * b.width, b.y - 24.0f } : CordPoint { b.x + 0.5f * b.width, b.y + b.height + 34.0f };
        }
        bool seen = false;
        CordPoint best {};
        for (int ring = 0; ring <= 3 && ! seen; ++ring)
        {
            float bestD = std::numeric_limits<float>::max();
            for (int gy = -ring; gy <= ring; ++gy)
                for (int gx = -ring; gx <= ring; ++gx)
                {
                    if (std::max (std::abs (gx), std::abs (gy)) != ring)
                        continue;
                    const CordPoint p { std::round (target.x / 16.0f + static_cast<float> (gx)) * 16.0f, std::round (target.y / 16.0f + static_cast<float> (gy)) * 16.0f };
                    const float d = length (p - target);
                    if (d >= bestD || length (p - st.home) > st.roam * (visiting ? 1.6f : 1.15f) || length (p - prev) < 12.0f || ! contains (st.area, p))
                        continue;
                    if (clearanceAt (p, rects, 100.0f) < reach + 2.0f || ! legClear (prev, p, rects, padFrom (prev), inspectionOf (prev), nullptr))
                        continue;
                    bestD = d;
                    best = p;
                    seen = true;
                }
        }
        if (seen)
        {
            ctrl.push_back (best);
            pause.push_back (true);
            role.push_back (0);
            prev = best;
        }
    }
    while (! plan.open && ctrl.size() > 1 && ! legClear (ctrl.back(), st.home, rects, homePad, inspectionOf (ctrl.back()), nullptr))
    {
        ctrl.pop_back();
        pause.pop_back();
        role.pop_back();
    }
    if (! plan.open && ctrl.size() > 1)
        pause.back() = true;

    std::vector<float> ctrlArc;
    sampleLoop (plan, ctrl, st.homeHeading, rects, 0.7f * reach, ctrlArc);

    // The timeline: rest a second at each end, legs at a steady pace, the rest as pauses (an
    // inspection's stop holds at least inspectionHold)
    if (ctrl.size() > 1 || plan.open)
    {
        std::vector<float> stops { 0.0f };
        std::vector<int> stopRole { 0 };
        for (std::size_t i = 1; i < ctrl.size(); ++i)
            if (pause[i])
            {
                stops.push_back (ctrlArc[i]);
                stopRole.push_back (role[i]);
            }
        stops.push_back (plan.length);
        stopRole.push_back (0);
        const std::size_t legs = stops.size() - 1;
        double held = 0.0;
        for (std::size_t j = 1; j < legs; ++j)
            held += stopRole[j] > 0 ? inspectionHold : 0.0;
        constexpr double ramp = 0.35;
        double v = static_cast<double> (tr.lo + (tr.hi - tr.lo) * h (7));
        const double budget = restOut - restIn;
        double travel = static_cast<double> (plan.length) / v + ramp * static_cast<double> (legs);
        if (travel > budget - held - 0.4 * static_cast<double> (legs - 1))
        {
            v = std::min (static_cast<double> (tr.hi) * 1.15, static_cast<double> (plan.length) / std::max (1.0, budget - held - ramp * static_cast<double> (legs) - 0.4 * static_cast<double> (legs - 1)));
            travel = static_cast<double> (plan.length) / v + ramp * static_cast<double> (legs);
        }
        const double spare = std::max (0.0, budget - held - travel);
        std::vector<double> weights (legs > 1 ? legs - 1 : 0);
        double wsum = 0.0;
        for (std::size_t k = 0; k < weights.size(); ++k)
            wsum += (weights[k] = 0.6 + 0.8 * static_cast<double> (h (40 + static_cast<int> (k))));
        double t = restIn;
        for (std::size_t j = 0; j < legs; ++j)
        {
            if (j > 0 && wsum > 0.0)
                t += spare * weights[j - 1] / wsum;
            if (j > 0 && stopRole[j] > 0)
                t += inspectionHold;
            const double T = static_cast<double> (stops[j + 1] - stops[j]) / v + ramp;
            plan.legs.push_back ({ t, t + T, stops[j], stops[j + 1], 0.0f, 0 });
            t += T;
        }
        if (t > restOut)
        {
            // Too far for one minute even at the fastest pace: squeeze it in
            const double k = budget / (t - restIn);
            for (auto& leg : plan.legs)
            {
                leg.t0 = restIn + (leg.t0 - restIn) * k;
                leg.t1 = restIn + (leg.t1 - restIn) * k;
            }
        }
        // The inspections that kept their whole hold
        for (std::size_t j = 0; j + 1 < plan.legs.size(); ++j)
        {
            const int r = stopRole[j + 1];
            if (r <= 0 || plan.inspectionCount >= 2)
                continue;
            const double t0 = plan.legs[j].t1;
            if (plan.legs[j + 1].t0 - t0 < inspectionHold - 1.0e-6)
                continue;
            auto& seat = plan.inspections[static_cast<std::size_t> (plan.inspectionCount++)];
            seat = found[r == 1 ? 0 : 1];
            seat.leg = static_cast<int> (j);
            seat.t0 = t0;
            seat.t1 = t0 + inspectionHold;
        }
    }

    // Encounters with what the world sheds, 4-8 s apart, never in the rests at home nor during an
    // inspection
    if (! in.ornaments || ! events)
        return;
    const auto duringInspection = [&plan] (double from, double to)
    {
        for (int i = 0; i < plan.inspectionCount; ++i)
        {
            const auto& v = plan.inspections[static_cast<std::size_t> (i)];
            if (from < v.t1 + 0.3 && to > v.t0 - 0.3)
                return true;
        }
        return false;
    };
    std::vector<WorldEvent> shed;
    events (plan.start, plan.start + static_cast<double> (minuteLength), region, shed);
    double free = restIn + 0.5;
    int index = 0;
    const double longest = in.kind == CritterKind::moth ? 12.0 : 6.0;  // the longest swoop or dash to a target
    for (const auto& ev : shed)
    {
        if (plan.encounters.size() >= 4)
            break;
        const bool wanted = (in.kind == CritterKind::squirrel && ev.type == WorldEvent::Type::leaf)
                         || (in.kind == CritterKind::moth && (ev.type == WorldEvent::Type::perch || ev.type == WorldEvent::Type::fall))
                         || (in.kind == CritterKind::koi && ev.type == WorldEvent::Type::splash);
        if (! wanted)
            continue;
        const float he = hashUnit (id, { mi, st.serial, 500 + index++ });
        const double span = ev.end - ev.start;
        CritterPlan::Encounter e { 0.0, 0.0, 0.0, 0.0, ev, {}, 0.0f, false };
        double tcAbs = ev.start, hold = 0.3;
        switch (ev.type)
        {
            case WorldEvent::Type::leaf: tcAbs = ev.start + 0.28 * span; hold = 0.38; break;
            case WorldEvent::Type::perch: hold = 0.8 + 0.8 * static_cast<double> (he); tcAbs = ev.start + std::max (0.2, 0.25 * (span - hold)); break;
            case WorldEvent::Type::fall: tcAbs = ev.start + 0.04 * span; hold = std::min (0.6 * span, static_cast<double> (tau * 11.0f / (0.8f * tr.hi))); e.circle = true; break;
            case WorldEvent::Type::splash: tcAbs = ev.start + 0.10; hold = 0.25; break;
        }
        if (tcAbs + hold > ev.end)
            continue;
        const double tc = tcAbs - plan.start;
        if (tc < free + 1.0 || tc + hold > restOut - 1.0)
            continue;
        const CordPoint at = ev.position (tcAbs);
        const CordPoint b0 = basePos (plan, tc - 1.2);
        const float facing = at.x >= b0.x ? 1.0f : -1.0f;
        switch (in.kind)
        {
            case CritterKind::squirrel: e.offset = CordPoint { -8.35f * facing, 0.69f } * st.scale; break;
            case CritterKind::moth: e.offset = CordPoint { 0.0f, -4.5f * st.scale }; break;
            case CritterKind::koi: e.offset = {}; break;
            case CritterKind::jellyfish:
            case CritterKind::guineaPig:
            case CritterKind::inchworm:
            case CritterKind::scoutRobot:
            case CritterKind::cyberLadybug:
            case CritterKind::surveyDrone: break;  // explorers have their own plans
        }
        if (e.circle)
        {
            const auto away = normalised (b0 - at, { 0.0f, -1.0f });
            e.phase = std::atan2 (away.y, away.x);
        }
        e.tc = tc;
        e.tl = tc + hold;
        e.ta = tc - 1.2;
        const CordPoint target = encounterTarget (e, tc, plan.start);
        float dist = 0.0f;
        for (int pass = 0; pass < 3; ++pass)
        {
            dist = length (target - basePos (plan, e.ta));
            e.ta = tc - std::clamp (1.5 * static_cast<double> (dist) / static_cast<double> (tr.chase), 0.8, longest);
        }
        dist = length (target - basePos (plan, e.ta));
        if (e.ta < free || 1.5 * static_cast<double> (dist) / (tc - e.ta) > 1.1 * static_cast<double> (tr.chase) || dist > 2.2f * st.roam)
            continue;
        const CordPoint letGo = encounterTarget (e, e.tl, plan.start);
        e.tb = e.tl + 1.2;
        for (int pass = 0; pass < 3; ++pass)
        {
            const float back = length (basePos (plan, e.tb) - letGo);
            e.tb = e.tl + std::clamp (1.5 * static_cast<double> (back) / (0.8 * static_cast<double> (tr.chase)), 0.8, longest + 0.5);
        }
        if (e.tb > restOut - 0.5 || duringInspection (e.ta, e.tb))
            continue;
        // The way there and back is clear, and the target is where the animal can be seen
        const auto base0 = basePos (plan, e.ta), base1 = basePos (plan, e.tb);
        bool ok = segmentClear (letGo, base1, rects, 0.45f * reach);
        if (ev.type == WorldEvent::Type::perch)
        {
            // Perched above its own box: it comes in from above, and no box may cover the thorax
            bool covered = false;
            for (const auto& r : rects)
                covered = covered || contains (r, target);
            ok = ok && ! covered;
        }
        else
        {
            ok = ok && segmentClear (base0, target, rects, 0.45f * reach)
                 && clearanceAt (at, rects, 100.0f) >= (ev.type == WorldEvent::Type::leaf ? 2.0f : 0.35f * reach);
        }
        if (! ok)
            continue;
        // The whole detour, as it will be drawn: clear of every box and never faster than a dash
        plan.encounters.push_back (e);
        constexpr int samples = 48;
        CordPoint last = positionAt (plan, e.ta);
        for (int k = 1; k <= samples && ok; ++k)
        {
            const double tk = e.ta + (e.tb - e.ta) * static_cast<double> (k) / samples;
            const CordPoint p = positionAt (plan, tk);
            const float step = length (p - last) / static_cast<float> ((e.tb - e.ta) / samples);
            const bool atTarget = tk >= e.tc - 0.05 && tk <= e.tl + 0.05;
            ok = finite (p) && step <= 1.2f * tr.chase && (atTarget && ev.type == WorldEvent::Type::perch ? true : clearanceAt (p, rects, 100.0f) > 0.25f * reach);
            last = p;
        }
        if (ok && e.circle)
            ok = length (ev.position (plan.start + e.tl) - ev.position (plan.start + e.tc)) <= 0.5f * tr.chase * static_cast<float> (hold);
        if (! ok)
        {
            plan.encounters.pop_back();
            continue;
        }
        free = e.tb + 4.0 + 4.0 * static_cast<double> (he);
    }
}

bool pickHome (CritterState& st, const CritterInput& in, float reach)
{
    const auto& v = in.view;
    const float inset = std::max (24.0f, reach + 2.0f);
    const CordRect inner { v.x + inset, v.y + inset, v.width - 2.0f * inset, v.height - 2.0f * inset };
    if (inner.width <= 0.0f || inner.height <= 0.0f)
        return false;
    const auto rects = obstaclesNear (in.geo, v);
    const float step = 16.0f * std::max (1.0f, std::ceil (std::max (inner.width, inner.height) / (16.0f * 48.0f)));
    const CordRect central { v.x + v.width / 6.0f, v.y + v.height / 6.0f, v.width * (2.0f / 3.0f), v.height * (2.0f / 3.0f) };
    const auto id = std::string (nameOf (in.kind));
    float best = -1.0f;
    CordPoint home {};
    float bestClear = 0.0f;
    const int x0 = static_cast<int> (std::ceil (inner.x / step)), x1 = static_cast<int> (std::floor ((inner.x + inner.width) / step));
    const int y0 = static_cast<int> (std::ceil (inner.y / step)), y1 = static_cast<int> (std::floor ((inner.y + inner.height) / step));
    if (x1 - x0 > 400 || y1 - y0 > 400)
        return false;
    // The explorers rank every box-clear point, then take the best of the first eight off every cable
    struct Spot
    {
        float score;
        CordPoint p;
        float clear;
    };
    const bool explorer = isExplorer (in.kind);
    std::vector<Spot> spots;
    for (int gy = y0; gy <= y1; ++gy)
        for (int gx = x0; gx <= x1; ++gx)
        {
            const CordPoint p { static_cast<float> (gx) * step, static_cast<float> (gy) * step };
            const float c = clearanceAt (p, rects, 96.0f);
            if (c < reach + 2.0f)
                continue;
            const float score = std::min (c, 80.0f) + (c >= 24.0f ? 20.0f : 0.0f) + (contains (central, p) ? 45.0f : 0.0f) + 6.0f * hashUnit (id, { gx, gy });
            if (explorer)
                spots.push_back ({ score, p, c });
            if (score > best)
            {
                best = score;
                home = p;
                bestClear = c;
            }
        }
    if (best < 0.0f)
        return false;
    if (explorer && in.geo != nullptr)
    {
        std::stable_sort (spots.begin(), spots.end(), [] (const Spot& a, const Spot& b) { return a.score > b.score; });
        for (std::size_t i = 0; i < std::min<std::size_t> (8, spots.size()); ++i)
            if (in.geo->nearestCord (spots[i].p, reach + 2.0f, 0.0f) < 0)
            {
                home = spots[i].p;
                bestClear = spots[i].clear;
                break;
            }
    }
    st.home = home;
    st.hasHome = true;
    ++st.serial;
    const float hh = hashUnit (id, { static_cast<int> (std::floor (home.x / 16.0f)), static_cast<int> (std::floor (home.y / 16.0f)), 1 });
    if (explorer)
        st.homeHeading = in.kind == CritterKind::jellyfish ? -0.25f * tau : 0.0f;  // crown up; the rest face +x
    else
        st.homeHeading = in.kind == CritterKind::koi ? tau * hh : (in.kind == CritterKind::moth ? -0.25f * tau + (hh - 0.5f) : (hh < 0.5f ? 0.0f : 0.5f * tau));
    st.area = strollArea (in, reach);
    st.cameFrom = st.home;
    st.roam = std::clamp (0.3f * std::min (v.width, v.height), 80.0f, 220.0f);
    st.roam = std::min (st.roam, std::max (60.0f, 3.0f * bestClear));
    return true;
}

/** Turns the koi's body from how it lay toward `spine` and lays that out again from the nose. After a
    gap in time (or at t = 0) it is simply there. */
void turnKoiBody (CritterState& st, std::array<CordPoint, 8>& spine, float scale, float restStraight) noexcept
{
    auto& body = st.koiBody;
    constexpr float maxBend = 0.6f;
    std::array<float, 7> want {};
    float last = 0.0f;
    for (std::size_t i = 0; i < want.size(); ++i)
    {
        const CordPoint d = spine[i] - spine[i + 1];
        last = want[i] = length (d) > 1.0e-3f ? std::atan2 (d.y, d.x) : last;
    }
    const double elapsed = std::remainder (st.now - body.t, 3600.0);
    const bool goesOn = body.valid && st.now != 0.0 && elapsed >= 0.0 && elapsed <= 0.5;
    const float speed = std::isfinite (st.pose.speed) ? st.pose.speed : 0.0f;
    if (! goesOn)
    {
        body.angle[0] = want[0];
        for (std::size_t i = 1; i < want.size(); ++i)
            body.angle[i] = body.angle[i - 1] + std::clamp (std::remainder (want[i] - want[i - 1], tau), -maxBend, maxBend);
        body.turn = 0.0f;
        body.valid = std::isfinite (body.angle.back());
    }
    else if (speed >= 8.0f || restStraight > 0.5f)
    {
        const auto dt = static_cast<float> (elapsed);
        const float most = (5.0f + 0.1f * speed) * dt, share = 1.0f - std::exp (-dt / 0.08f);
        const auto toward = [&] (float by) { return std::clamp (by * share, -most, most); };
        // The head: the short way round, but about half a turn away it goes on the way it began
        float by = std::remainder (want[0] - body.angle[0], tau);
        if (std::abs (by) > 2.4f && by * body.turn < 0.0f)
            by += body.turn * tau;
        body.turn = std::abs (by) > 0.05f ? (by > 0.0f ? 1.0f : -1.0f) : 0.0f;
        const auto before = body.angle;
        body.angle[0] += toward (by);
        float target = body.angle[0];
        for (std::size_t i = 1; i < want.size(); ++i)
        {
            float bend = std::remainder (want[i] - want[i - 1], tau);
            const float now = before[i] - before[i - 1];
            if (std::abs (bend) > 2.4f && bend * now < 0.0f)
                bend += now > 0.0f ? tau : -tau;
            target += std::clamp (bend, -maxBend, maxBend);
            body.angle[i] = std::clamp (body.angle[i] + toward (target - body.angle[i]), body.angle[i - 1] - maxBend, body.angle[i - 1] + maxBend);
        }
        // Kept small; the pieces go together
        const float turns = tau * std::round (body.angle[0] / tau);
        for (auto& a : body.angle)
            a -= turns;
    }
    body.t = st.now;
    for (std::size_t i = 1; i < spine.size(); ++i)
        spine[i] = spine[i - 1] - CordPoint { std::cos (body.angle[i - 1]), std::sin (body.angle[i - 1]) } * ((koiStations[i] - koiStations[i - 1]) * scale);
}

/** A spine nose first at the koi's stations (scaled), by arc length along where the nose has been
    (posAt (t) for tMin <= t <= tm). restStraight blends it to straight aft of restHeading; the wave
    adds waveAmp (s / 18)^2 sin (tau (waveQ - s / 19)) drawing units across it. The body turns to all
    that at a fish's pace (KoiBody), and keeps the way it lies while it hangs still. */
template <class PosAt>
void koiSpine (CritterState& st, double tm, double tMin, float scale, const PosAt& posAt, float restStraight, float restHeading, float waveAmp, float waveQ)
{
    auto& pose = st.pose;
    std::array<CordPoint, 64> trail {};
    std::array<float, 64> arc {};
    std::size_t n = 0;
    trail[n] = posAt (tm);
    arc[n++] = 0.0f;
    const float need = koiStations.back() * scale + 1.0f;
    for (int k = 1; k < 120 && n < trail.size(); ++k)
    {
        const double t = tm - static_cast<double> (k) / 30.0;
        if (t < tMin)
            break;
        const auto p = posAt (t);
        const float d = length (p - trail[n - 1]);
        if (d < 0.6f * scale)
            continue;  // never pile samples up at a stop
        trail[n] = p;
        arc[n] = arc[n - 1] + d;
        ++n;
        if (arc[n - 1] >= need)
            break;
    }
    // Rest: straight back along the way it faces, or along its rest heading
    CordPoint back = n >= 2 ? normalised (trail[n - 1] - trail[n - 2]) : CordPoint { -std::cos (restHeading), -std::sin (restHeading) };
    const CordPoint straightBack { -std::cos (restHeading), -std::sin (restHeading) };
    st.historyCount = 0;
    for (std::size_t i = 0; i < n && st.historyCount < static_cast<int> (st.history.size()); i += std::max<std::size_t> (1, n / st.history.size() + 1))
        st.history[static_cast<std::size_t> (st.historyCount++)] = trail[i];
    std::array<CordPoint, 8> spine {};
    for (std::size_t i = 0; i < spine.size(); ++i)
    {
        const float s = koiStations[i] * scale;
        if (n >= 2 && s <= arc[n - 1])
        {
            std::size_t k = 1;
            while (k < n && arc[k] < s)
                ++k;
            k = std::min (k, n - 1);
            const float a0 = arc[k - 1], a1 = arc[k];
            spine[i] = lerp (trail[k - 1], trail[k], a1 > a0 ? (s - a0) / (a1 - a0) : 0.0f);
        }
        else
        {
            spine[i] = trail[n - 1] + back * (s - arc[n - 1]);
        }
        // At the end of the minute, settle into the straight resting pose of the next one's start
        if (restStraight > 0.0f)
            spine[i] = lerp (spine[i], trail[0] + straightBack * s, restStraight);
    }

    turnKoiBody (st, spine, scale, restStraight);

    // The swimming wave across the spine, then bends limited so the flanks never cross
    std::array<CordPoint, 8> waved {};
    for (std::size_t i = 0; i < spine.size(); ++i)
    {
        const std::size_t a = i == 0 ? 0 : i - 1, b = i + 1 < spine.size() ? i + 1 : i;
        const auto dir = normalised (spine[a] - spine[b], { std::cos (restHeading), std::sin (restHeading) });
        const CordPoint normal { -dir.y, dir.x };
        const float s = koiStations[i];
        const float off = waveAmp * (s / 18.0f) * (s / 18.0f) * std::sin (tau * (waveQ - s / 19.0f));
        waved[i] = spine[i] + normal * (off * scale);
    }
    pose.spine[0] = waved[0];
    CordPoint dir = normalised (waved[0] - waved[1], { std::cos (restHeading), std::sin (restHeading) });
    for (std::size_t i = 1; i < waved.size(); ++i)
    {
        const float seg = (koiStations[i] - koiStations[i - 1]) * scale;
        const auto want = normalised (pose.spine[i - 1] - waved[i], dir);
        const float maxTurn = std::min (0.6f, seg / (1.25f * std::max (0.5f, koiHalfWidths[i] * scale)));
        float turn = std::atan2 (dir.x * want.y - dir.y * want.x, dir.x * want.x + dir.y * want.y);
        turn = std::clamp (turn, -maxTurn, maxTurn);
        const float c = std::cos (turn), sn = std::sin (turn);
        dir = { dir.x * c - dir.y * sn, dir.x * sn + dir.y * c };
        pose.spine[i] = pose.spine[i - 1] - dir * seg;
    }
}

void addParticle (CritterState& st, CordPoint at, float radius, float alpha, float angle, std::uint8_t tone)
{
    if (st.particleCount >= static_cast<int> (st.particles.size()) || alpha <= 0.002f || ! finite (at))
        return;
    st.particles[static_cast<std::size_t> (st.particleCount++)] = { at, radius, alpha, angle, tone };
}

//------------------------------------------------------------------------------
// The explorers (build/biome-evidence/step7d-critters/step7d-codex-critters-spec.md): one visit to a
// landmark (a crossing or a box corner), an optional stretch along a cable, ordinary open waypoints,
// gaits and gestures as pure functions of the plan and the clock.

constexpr double visitHold = 2.4, stopHold = 1.0, legRamp = 0.35;

/** B (x) = sin^2 (pi x) on [0, 1], zero outside. */
float bumpIn (float x) noexcept { return x > 0.0f && x < 1.0f ? bump (x) : 0.0f; }
float sin1 (float x) noexcept { return std::sin (tau * x); }
/** The signed shortest turn from one angle to another. */
float turnTo (float from, float to) noexcept { return std::remainder (to - from, tau); }
float angleOf (CordPoint v) noexcept { return std::atan2 (v.y, v.x); }
CordPoint unitAt (float a) noexcept { return { std::cos (a), std::sin (a) }; }
CordPoint rotated (CordPoint p, float a) noexcept
{
    const float c = std::cos (a), s = std::sin (a);
    return { c * p.x - s * p.y, s * p.x + c * p.y };
}
float clampAngle (float a, float limitDegrees) noexcept { return std::clamp (a, -limitDegrees * degrees, limitDegrees * degrees); }

/** The pig and the beetle gesture at a plain stop when no landmark can be visited. */
bool gesturesAnywhere (CritterKind k) noexcept { return k == CritterKind::guineaPig || k == CritterKind::cyberLadybug; }
bool sideView (CritterKind k) noexcept { return k == CritterKind::guineaPig || k == CritterKind::scoutRobot; }

/** The inchworm's reach -> arch -> pull: front and rear (local x from the cycle's starting midpoint). */
struct WormStep
{
    float front = 6.6f, rear = -6.6f, arch = 0.0f;
};

WormStep wormStep (float d, float q) noexcept
{
    WormStep w;
    w.front = 6.6f + 0.8f * smooth (0.0f, 0.20f, q) + (d - 0.8f) * smooth (0.62f, 1.0f, q);
    w.rear = -6.6f + d * smooth (0.20f, 0.62f, q);
    w.arch = std::clamp (std::max (0.0f, 13.2f - (w.front - w.rear)) / std::max (0.05f, d - 0.8f), 0.0f, 1.0f);
    return w;
}

/** An explorer's plan sampled at any minute time: where it is, which way it heads and faces. */
struct Explorer
{
    const CritterPlan& plan;
    CritterKind kind;
    float k, m, homeHeading;

    /** The leg under way at tm, or null. */
    const CritterPlan::Leg* legAt (double tm) const noexcept
    {
        for (const auto& leg : plan.legs)
            if (tm >= leg.t0 && tm < leg.t1)
                return &leg;
        return nullptr;
    }

    /** The inchworm's step at tm (rest when not under way). */
    WormStep worm (double tm) const noexcept
    {
        const auto* leg = legAt (tm);
        if (leg == nullptr || leg->cycles <= 0 || leg->period <= 0.0f)
            return {};
        const double P = static_cast<double> (leg->period), x = tm - leg->t0;
        const double c = std::clamp (std::floor (x / P), 0.0, static_cast<double> (leg->cycles - 1));
        const auto q = static_cast<float> (std::clamp ((x - c * P) / P, 0.0, 1.0));
        const float d = (leg->s1 - leg->s0) / static_cast<float> (leg->cycles) / std::max (1.0e-3f, k);
        return wormStep (d, q);
    }

    float arc (double tm) const noexcept
    {
        float s = 0.0f;
        for (const auto& leg : plan.legs)
        {
            if (tm < leg.t0)
                break;
            if (tm >= leg.t1)
            {
                s = leg.s1;
                continue;
            }
            const double T = leg.t1 - leg.t0;
            double x = tm - leg.t0;
            if (leg.cycles > 0 && leg.period > 0.0f)
            {
                // Whole reach-arch-pull cycles: the midpoint advances (F + rear) / 2 from each cycle's start
                const double P = static_cast<double> (leg.period);
                const double c = std::clamp (std::floor (x / P), 0.0, static_cast<double> (leg.cycles - 1));
                const auto q = static_cast<float> (std::clamp ((x - c * P) / P, 0.0, 1.0));
                const float step = (leg.s1 - leg.s0) / static_cast<float> (leg.cycles);
                const auto w = wormStep (step / std::max (1.0e-3f, k), q);
                return leg.s0 + step * static_cast<float> (c) + k * 0.5f * (w.front + w.rear);
            }
            if (kind == CritterKind::jellyfish && T > 0.0)
            {
                // Surge on each contraction; the leg's ends stay put
                const float q = cycle (plan.start + tm, 2.4, 0.0f);
                x += static_cast<double> (0.05f * m * 2.4f * bumpIn (static_cast<float> (x / T)) * sin1 (q - 0.30f));
                x = std::clamp (x, 0.0, T);
            }
            const double ramp = std::min (legRamp, 0.5 * T);
            const double v = 1.0 / std::max (1.0e-6, T - ramp);
            double f = 0.0;
            if (x < ramp)
                f = 0.5 * v * x * x / ramp;
            else if (x > T - ramp)
                f = 1.0 - 0.5 * v * (T - x) * (T - x) / ramp;
            else
                f = v * (x - 0.5 * ramp);
            return leg.s0 + (leg.s1 - leg.s0) * static_cast<float> (std::clamp (f, 0.0, 1.0));
        }
        return s;
    }

    CordPoint at (double tm) const noexcept { return pathAt (plan, arc (tm)) + inspectOffset (plan, tm); }

    CordPoint velocity (double tm) const noexcept
    {
        constexpr double dt = 0.05;
        const double ta = tm >= dt ? tm - dt : tm, tb = tm >= dt ? tm : tm + dt;
        return (at (tb) - at (ta)) * static_cast<float> (1.0 / dt);
    }

    /** M = 1 - rest: 0 still .. 1 under way. */
    float moving (double tm) const noexcept
    {
        const auto v = velocity (tm);
        return finite (v) ? smooth (0.6f, 6.0f, length (v)) : 0.0f;
    }

    /** The path's direction just before (or after) arc s. */
    float tangent (float s, bool after) const noexcept
    {
        const auto& p = plan.path;
        const auto& a = plan.arc;
        if (p.size() < 2 || a.size() != p.size())
            return homeHeading;
        const auto it = after ? std::upper_bound (a.begin(), a.end(), s) : std::lower_bound (a.begin(), a.end(), s);
        auto i = static_cast<std::size_t> (std::clamp<std::ptrdiff_t> (it - a.begin(), 1, static_cast<std::ptrdiff_t> (p.size()) - 1));
        // Step over any zero-length piece, the way it travels
        for (int guard = 0; guard < 8 && length (p[i] - p[i - 1]) < 1.0e-4f; ++guard)
        {
            if (after && i + 1 < p.size())
                ++i;
            else if (! after && i > 1)
                --i;
            else
                break;
        }
        const auto dv = p[i] - p[i - 1];
        return length (dv) < 1.0e-4f ? homeHeading : angleOf (dv);
    }

    /** Along the path while moving; the incoming direction held through a stop, turning to the
        departure over its last .35 s; easing from and to the home heading next to home. */
    float heading (double tm) const noexcept
    {
        const auto& legs = plan.legs;
        if (legs.empty())
            return homeHeading;
        for (std::size_t j = 0; j < legs.size(); ++j)
        {
            const auto& leg = legs[j];
            if (tm < leg.t0)
            {
                const float hold = j == 0 ? homeHeading : tangent (leg.s0, false);
                const float depart = tangent (leg.s0, true);
                const float w = smooth (static_cast<float> (leg.t0 - legRamp), static_cast<float> (leg.t0), static_cast<float> (tm));
                return hold + w * turnTo (hold, depart);
            }
            if (tm <= leg.t1)
            {
                const float s = arc (tm);
                return tangent (s, s < leg.s1 - 1.0e-3f);
            }
        }
        const auto& last = legs.back();
        const float incoming = tangent (last.s1, false);
        const float w = smooth (static_cast<float> (last.t1), static_cast<float> (last.t1 + legRamp), static_cast<float> (tm));
        return incoming + w * turnTo (incoming, plan.open ? plan.endHeading : homeHeading);
    }

    /** A side view's x mirror: the latest decisive sideways heading, easing through a turn. */
    float facing (double tm) const noexcept
    {
        const auto side = [&] (double at) { return std::cos (heading (at)); };
        float sign = std::cos (homeHeading) >= 0.0f ? 1.0f : -1.0f;
        double since = 10.0;
        for (int i = 0; i < 40; ++i)
        {
            const double at = tm - 0.12 * static_cast<double> (i);
            if (at < 0.0)
                break;
            if (const float c = side (at); std::abs (c) > 0.3f)
            {
                sign = c > 0.0f ? 1.0f : -1.0f;
                for (int j = 1; j <= 4; ++j)
                    if (const float cb = side (at - 0.06 * static_cast<double> (j)); std::abs (cb) > 0.3f && (cb > 0.0f) != (sign > 0.0f))
                    {
                        since = tm - at + 0.06 * static_cast<double> (j) - 0.03;
                        break;
                    }
                break;
            }
        }
        return sign * (0.2f + 0.8f * smooth (0.0f, 0.18f, static_cast<float> (since)));
    }

    /** a: seconds into the visit (or gesture) stop, -1 without one. */
    double visitAge (double tm) const noexcept { return plan.visitStart >= 0.0 ? tm - plan.visitStart : -1.0; }

    /** W: attention to the landmark, 0 outside the visit and at a gesture stop. */
    float attention (double tm) const noexcept
    {
        if (! plan.visitLandmark || plan.visitStart < 0.0)
            return 0.0f;
        const auto a = static_cast<float> (tm - plan.visitStart);
        if (a < 0.0f || a > static_cast<float> (visitHold))
            return 0.0f;
        return smooth (0.0f, 0.35f, a) * (1.0f - smooth (1.9f, 2.4f, a));
    }

    /** I: idle waves vanish at both ends of the minute. */
    static float idle (double tm) noexcept
    {
        const auto x = static_cast<float> (tm);
        return smooth (0.0f, 1.0f, x) * smooth (0.0f, 1.0f, minuteLength - x);
    }
};

/** Stores the explorer's spine (canvas positions): the jellyfish's thread stations, the inchworm's
    rings and nose. */
void fillSpine (CritterPose& pose, CritterKind kind, float k, float m, float q, float I, const WormStep& w, float mirrorY)
{
    if (kind == CritterKind::jellyfish)
    {
        for (std::size_t j = 0; j < pose.spine.size(); ++j)
        {
            const float r = static_cast<float> (j) / 7.0f;
            const CordPoint local { 1.0f - 12.0f * r, 1.05f * m * I * r * sin1 (q - 0.32f * r) };
            pose.spine[j] = pose.at + rotated (local * k, pose.heading + pose.bank);
        }
    }
    else if (kind == CritterKind::inchworm)
    {
        const float span = w.front - w.rear;
        for (std::size_t j = 0; j < 7; ++j)
        {
            const float r = static_cast<float> (j) / 6.0f, sr = std::sin (0.5f * tau * r);
            const CordPoint local { (r - 0.5f) * span, mirrorY * -5.2f * m * w.arch * sr * sr };
            pose.spine[j] = pose.at + rotated (local * k, pose.heading);
        }
        pose.spine[7] = pose.at + rotated (CordPoint { 0.5f * span + 3.0f, 0.0f } * k, pose.heading);  // nose: head + 3k (Step 7E)
    }
}

/** One analytical burst (N / life / radius / peak / drift) born at birthTm (minute seconds), its
    drift in canvas axes; rejected in the home rests or when its full drift would touch a box. */
void emitBurst (CritterState& st, double tm, double birthTm, CordPoint birth, float angle, int N, float life, float radius, float peak,
                CordPoint drift, float k, float m)
{
    const auto age = static_cast<float> (tm - birthTm);
    if (age <= 0.0f || age >= life || birthTm < restIn || birthTm > restOut || ! finite (birth) || N < 2)
        return;
    for (int i = 0; i < N; ++i)
    {
        const float b = 2.0f * static_cast<float> (i) / static_cast<float> (N - 1) - 1.0f;
        const CordPoint end = birth + CordPoint { b * drift.x, drift.y } * (k * m);
        for (const auto& r : st.plan.obstacles)
            if (segmentHitsRect (birth, end, inflate (r, k * radius)))
                return;
    }
    const float u = age / life;
    for (int i = 0; i < N; ++i)
    {
        const float b = 2.0f * static_cast<float> (i) / static_cast<float> (N - 1) - 1.0f;
        addParticle (st, birth + CordPoint { b * drift.x, drift.y } * (k * m * u), k * radius, peak * bumpIn (u), angle, static_cast<std::uint8_t> (i % 2));
    }
}

/** Spec §6: burst particle i of N drifts k m u (5 rot (tau i / N) - (0, 2)); age in seconds. */
void burstParticles (CritterState& st, double age, CordPoint birth, int N, float k, float m, float life = 0.36f)
{
    const auto u = static_cast<float> (age) / life;
    if (! (u > 0.0f && u < 1.0f) || ! finite (birth) || N < 1)
        return;
    for (int i = 0; i < N; ++i)
    {
        const CordPoint drift = unitAt (tau * static_cast<float> (i) / static_cast<float> (N)) * 5.0f - CordPoint { 0.0f, 2.0f };
        addParticle (st, birth + drift * (k * m * u), 0.58f * k, 0.78f * bumpIn (u), angleOf (drift), static_cast<std::uint8_t> (i % 2));
    }
}

/** Spec §5: an inspection's action fields, attention and orientation, before a gait fills spines
    (nothing outside an inspection's hold). */
void orientForInspection (CritterState& st, const CritterInput& in, double tm)
{
    auto& pose = st.pose;
    const auto* v = inspectionAt (st.plan, tm);
    if (v == nullptr || ! finite (pose.at))
        return;
    const auto ph = inspectPhase (*v, tm);
    const float m = st.plan.motion, W = ph.W;
    const bool box = v->type == CritterAction::inspectBox;
    pose.action = v->type;
    pose.actionPhase = ph.p;
    pose.actionAge = static_cast<float> (tm - v->t0);
    pose.actionDuration = static_cast<float> (inspectionHold);
    pose.actionTarget = v->target;
    pose.actionTangent = v->tangent;
    if (! box)
    {
        pose.actionCordIndex = v->cordIndex;
        pose.actionCordDist = v->cordDist;
        pose.actionCordSide = v->cordSide;
    }
    pose.attention = W;
    pose.scanPhase = -1.0f;  // the old landmark scans stay off while it inspects
    const CordPoint toT = v->target - pose.at;
    const float look = length (toT) > 1.0e-3f ? angleOf (toT) : pose.heading;
    pose.lookAngle = look;
    const CordPoint N = box ? v->tangent : v->normals[9];
    const auto turnBy = [&] (float want) { pose.heading += W * turnTo (pose.heading, want); };
    const auto faceToward = [&] (float sign)
    {
        const float f = pose.facing + W * (sign - pose.facing);
        pose.facing = std::abs (f) >= 0.2f ? f : (f < 0.0f || (f == 0.0f && sign < 0.0f) ? -0.2f : 0.2f);
    };
    const float towardT = std::abs (toT.x) > 0.5f ? (toT.x > 0.0f ? 1.0f : -1.0f) : (pose.facing < 0.0f ? -1.0f : 1.0f);
    const auto hc = [] (float x) { return 0.5f + 0.5f * std::cos (tau * x); };
    switch (in.kind)
    {
        case CritterKind::squirrel:
        case CritterKind::scoutRobot: faceToward (towardT); break;
        case CritterKind::guineaPig:
            if (box)
                faceToward (towardT);  // the cable loaf keeps the way it faces
            break;
        case CritterKind::moth:
        {
            // Local -y forward: at the target, or along the hypha leaning toward it
            const float want = (box ? look : angleOf (v->tangent) - 18.0f * degrees * m * ph.b * v->cordSide) + 0.25f * tau;
            pose.bank += W * turnTo (pose.bank, want);
            const float fore = box ? 0.73f + 0.22f * hc (9.0f * ph.p) : 0.54f + 0.46f * hc (9.6f * ph.p);
            const float hind = box ? 0.77f + 0.18f * hc (9.0f * ph.p - 0.12f) : 0.54f + 0.46f * hc (9.6f * ph.p - 0.12f);
            pose.fore += W * (fore - pose.fore);
            pose.hind += W * (hind - pose.hind);
            pose.perched = false;
            break;
        }
        case CritterKind::koi:
            if (! box)
            {
                pose.sweep += W * (26.0f * degrees * m * sin1 (4.0f * ph.p) - pose.sweep);
                pose.fin += W * (20.0f * degrees * m * sin1 (4.0f * ph.p) - pose.fin);
            }
            break;
        case CritterKind::jellyfish: turnBy (box ? angleOf (N * -1.0f) + 16.0f * degrees * m * ph.w : angleOf (N)); break;
        case CritterKind::inchworm:
        {
            if (box)
                turnBy (look);
            else
            {
                const float u = angleOf (v->tangent);
                turnBy (std::abs (turnTo (pose.heading, u)) <= 0.25f * tau ? u : u + 0.5f * tau);
            }
            pose.facing = std::cos (pose.heading) < 0.0f ? -1.0f : 1.0f;
            break;
        }
        case CritterKind::cyberLadybug: turnBy (box ? look : angleOf (v->tangent)); break;
        case CritterKind::surveyDrone: break;  // the orb stays upright; its iris tracks T (lookAngle)
    }
}

/** Spec §5: after the gait, an inspection's spine offsets and its particles (newest first). */
void finishInspection (CritterState& st, const CritterInput& in, double tm)
{
    auto& pose = st.pose;
    const auto* v = inspectionAt (st.plan, tm);
    if (v == nullptr || ! pose.visible)
        return;
    const auto ph = inspectPhase (*v, tm);
    const float m = st.plan.motion, k = st.scale, W = ph.W;
    const bool box = v->type == CritterAction::inspectBox;
    const CordPoint N = box ? v->tangent : v->normals[9];
    constexpr float c = inspectCableMargin;
    const auto tmOf = [v] (float p) { return v->t0 + static_cast<double> (p) * inspectionHold; };
    // Births at hold fractions, newest first
    const auto births = [&] (std::initializer_list<float> fractions, auto&& emit)
    {
        const float* list = fractions.begin();
        for (auto i = static_cast<std::ptrdiff_t> (fractions.size()) - 1; i >= 0; --i)
        {
            const float pb = list[i];
            const double age = tm - tmOf (pb);
            if (age > 0.0)
                emit (pb, age);
        }
    };
    switch (in.kind)
    {
        case CritterKind::squirrel:
        {
            const float face = pose.facing < 0.0f ? -1.0f : 1.0f;
            if (box)  // pollen stars from the nose
                births ({ 0.34f, 0.66f }, [&] (float pb, double age)
                        { burstParticles (st, age, positionAt (st.plan, tmOf (pb)) + CordPoint { face * 8.35f * k, -0.69f * k }, 3, k, m); });
            else      // flecks from the tapping paw
                births ({ 1.0f / 3.0f, 2.0f / 3.0f }, [&] (float pb, double age)
                        { burstParticles (st, age, alongCable (*v, 1.5f * std::sin (tau * 2.0f * pb), c), 3, k, m); });
            break;
        }
        case CritterKind::moth:
            if (! box)  // rose and cyan spores from the thorax
                births ({ 1.0f / 3.0f, 2.0f / 3.0f }, [&] (float pb, double age) { burstParticles (st, age, positionAt (st.plan, tmOf (pb)), 4, k, m); });
            break;
        case CritterKind::koi:
            if (box)  // ripples centred on T, out through +N
                births ({ 1.0f / 3.0f, 2.0f / 3.0f }, [&] (float, double age)
                {
                    const auto u = static_cast<float> (age / 0.5);
                    if (u < 1.0f)
                        addParticle (st, v->target, 2.0f + 6.0f * m * u, 0.48f * bumpIn (u), angleOf (N), 1);
                });
            else      // bubbles from the wrist, rising
                births ({ 0.25f, 0.5f, 0.75f }, [&] (float, double age)
                {
                    const auto u = static_cast<float> (age / 0.48);
                    if (u < 1.0f)
                        addParticle (st, pose.spine[7] + CordPoint { 0.0f, -5.0f * k * m * u }, 0.58f * k, 0.78f * bumpIn (u), -0.25f * tau, 0);
                });
            break;
        case CritterKind::jellyfish:
            if (! box)  // bio-sparkles along the cable
                births ({ 0.125f, 0.375f, 0.625f, 0.875f }, [&] (float pb, double age)
                {
                    const auto u = static_cast<float> (age / 0.36);
                    if (u < 1.0f)
                        addParticle (st, alongCable (*v, 5.0f * std::sin (tau * 2.0f * pb), c) + CordPoint { 0.0f, -2.0f * k * m * u }, 0.58f * k, 0.78f * bumpIn (u), 0.0f, 1);
                });
            break;
        case CritterKind::inchworm:
            if (! box)  // rings ripple across the cable
                for (std::size_t j = 0; j < 7; ++j)
                    pose.spine[j] = pose.spine[j] + N * (1.25f * k * m * W * sin1 (4.0f * ph.p - static_cast<float> (j) / 7.0f));
            break;
        case CritterKind::scoutRobot:
            if (! box)  // twin pips riding the cable out from T
            {
                const float f = 3.0f * ph.p - std::floor (3.0f * ph.p);
                for (int i = 0; i < 2; ++i)
                    addParticle (st, alongCable (*v, (i == 0 ? 8.0f : -8.0f) * f, c), 0.85f * k, W * bumpIn (f), angleOf (v->tangent), static_cast<std::uint8_t> (i));
            }
            break;
        case CritterKind::cyberLadybug:
            if (! box)  // four pixels running along the cable
                for (int i = 0; i < 4; ++i)
                {
                    const float x = 3.0f * ph.p + 0.25f * static_cast<float> (i), f = x - std::floor (x);
                    addParticle (st, alongCable (*v, 8.0f * f, c), 0.5f * k, W * bumpIn (f), angleOf (v->tangent), static_cast<std::uint8_t> (i % 2));
                }
            break;
        case CritterKind::guineaPig:
        case CritterKind::surveyDrone: break;  // overlays only (painted from the action fields)
    }
}

/** A stretch along a clear cable, routed or straight (sampled through geo.sampleAtDistance), lifted
    above it; appended to ctrl with only its last point a stop (role 2, interior points -1). */
bool appendExplorerCable (const CritterInput& in, const CritterState& st, const std::vector<CordRect>& rects, const Traits& tr, float pad,
                          CordPoint from, float fromPad, const Inspection* fromV, float h0, float h1, float h2, std::vector<CordPoint>& ctrl, std::vector<int>& role)
{
    if (in.geo == nullptr || tr.lift <= 0.0f)
        return false;
    const auto& runs = in.geo->runs();
    const std::size_t count = runs.size();
    if (count == 0)
        return false;
    const auto first = static_cast<std::size_t> (h0 * static_cast<float> (count)) % count;
    const float lift = tr.lift * st.scale;
    std::vector<CordPoint> pts;
    for (std::size_t n = 0; n < std::min<std::size_t> (count, 24); ++n)
    {
        const std::size_t i = (first + n) % count;
        const auto& run = runs[i];
        const auto* route = in.geo->route (static_cast<int> (i));
        const float L = route != nullptr ? route->length : run.length;
        if (! std::isfinite (L) || L < 60.0f)
            continue;
        const CordRect bounds = route != nullptr ? route->bounds
                                                 : CordRect { std::min (run.a.x, run.b.x), std::min (run.a.y, run.b.y), std::abs (run.b.x - run.a.x), std::abs (run.b.y - run.a.y) };
        if (! finite (bounds) || rectDistance (st.home, bounds) > st.roam)
            continue;
        const float want = std::min (40.0f + 50.0f * h1, L - 30.0f);
        if (want < 30.0f)
            continue;
        const float d0 = 15.0f + (L - 30.0f - want) * h2;
        pts.clear();
        bool ok = true;
        for (float d = d0; d <= d0 + want + 0.01f && ok; d += 8.0f)
        {
            const auto sample = in.geo->sampleAtDistance (static_cast<int> (i), d);
            if (! finite (sample.position) || ! finite (sample.tangent) || length (sample.tangent) < 0.5f)
            {
                ok = false;
                break;
            }
            const CordPoint tangent = normalised (sample.tangent);
            CordPoint up { -tangent.y, tangent.x };
            if (up.y > 0.0f)
                up = up * -1.0f;
            if (in.kind == CritterKind::guineaPig && std::abs (tangent.y) > 0.55f)
                ok = false;
            const float t = d / L;
            for (const auto o : run.occlusions)
                if (t >= o.enter - 0.02f && t <= o.exit + 0.02f)
                    ok = false;
            const CordPoint p = sample.position + up * lift;
            if (! finite (p) || ! contains (st.area, p) || clearanceAt (p, rects, 100.0f) < pad || length (p - st.home) > st.roam * 1.2f)
                ok = false;
            if (ok && ! pts.empty() && ! segmentClear (pts.back(), p, rects, pad))
                ok = false;
            pts.push_back (p);
        }
        if (! ok || pts.size() < 3 || ! legClear (from, pts.front(), rects, fromPad, fromV, nullptr))
            continue;
        for (std::size_t j = 0; j < pts.size(); ++j)
        {
            ctrl.push_back (pts[j]);
            role.push_back (j + 1 == pts.size() ? 2 : -1);
        }
        return true;
    }
    return false;
}

void buildExplorerPlan (CritterState& st, const CritterInput& in, long long minute, double start)
{
    auto& plan = st.plan;
    plan = {};
    plan.start = start;
    plan.kind = in.kind;
    plan.motion = std::clamp (std::isfinite (in.motion) ? in.motion : 1.0f, 0.0f, 1.0f);
    const auto tr = traitsOf (in.kind);
    const float k = st.scale;
    const float reach = critterReach (in.kind, k), pad = reach + 2.0f;
    const std::string_view id = nameOf (in.kind);
    const int mi = static_cast<int> (minute % 1000000);
    const auto h = [&] (int a) { return hashUnit (id, { mi, st.serial, a }); };
    plan.end = st.home;
    plan.endHeading = st.homeHeading;
    const float trekMost = 34.0f * tr.hi;
    const float far = 2.4f * st.roam + 60.0f + trekMost;
    plan.obstacles = obstaclesNear (in.geo, { st.home.x - far, st.home.y - far, 2.0f * far, 2.0f * far });
    const auto& rects = plan.obstacles;
    const bool worm = in.kind == CritterKind::inchworm;

    // A home closer to a box than the padding (seeded, or where a meal ended) may still be left
    const float homePad = std::min (pad, std::max (0.0f, clearanceAt (st.home, rects, 100.0f) - 0.25f));
    const auto padFrom = [&] (CordPoint p) { return p.x == st.home.x && p.y == st.home.y ? homePad : pad; };

    // Step 7E: the inspections (a box edge, a cable) take the first stops, in place of the old
    // landmark visit; then a cable stretch where it has one, then ordinary open waypoints.
    // Roles: 0 ordinary stop, 1 the first inspection, 3 the second, 2 the end of the cable stretch,
    // -1 along it (no stop)
    std::array<Inspection, 2> found {};
    const int nFound = findInspections (in, st, rects, pad, homePad, minute, found);
    const auto inspectionOf = [&] (CordPoint p) { return inspectionWithViewpoint (found, nFound, p); };
    std::vector<CordPoint> ctrl { st.home };
    std::vector<int> role { 0 };
    const int W = 5 + std::min (3, static_cast<int> (h (0) * 4.0f));
    const float theta0 = tau * h (1);
    CordPoint prev = st.home;
    bool trekked = false;
    for (int n = 1; n <= W; ++n)
    {
        if (n <= nFound)
        {
            prev = found[static_cast<std::size_t> (n - 1)].viewpoint;
            ctrl.push_back (prev);
            role.push_back (n == 1 ? 1 : 3);
            continue;
        }
        if (n == std::max (2, nFound + 1) && ! worm && appendExplorerCable (in, st, rects, tr, pad, prev, padFrom (prev), inspectionOf (prev), h (4), h (5), h (6), ctrl, role))
        {
            prev = ctrl.back();
            continue;
        }
        if (! trekked && n >= std::max (2, nFound + 1))
        {
            // The rest of most minutes is a trek to somewhere else (always where the view follows it)
            trekked = true;
            const auto trek = in.zoom >= followZoom || h (90) < 0.75f ? findTrek (st, rects, inspectionOf (prev), prev, pad, padFrom (prev), trekMost, h) : Trek {};
            if (! trek.points.empty())
            {
                for (std::size_t j = 0; j + 1 < trek.points.size(); ++j)
                {
                    ctrl.push_back (trek.points[j]);
                    role.push_back (trek.stop[j] ? 0 : -1);
                }
                plan.open = true;
                plan.end = trek.points.back();
                break;
            }
        }
        const float theta = theta0 + tau * (static_cast<float> (n) + 0.5f * (h (10 + n) - 0.5f)) / static_cast<float> (W + 1);
        const float r = st.roam * (0.4f + 0.6f * h (20 + n));
        const CordPoint target = st.home + unitAt (theta) * r;
        bool seen = false;
        CordPoint best {};
        for (int ring = 0; ring <= 3 && ! seen; ++ring)
        {
            float bestD = std::numeric_limits<float>::max();
            for (int gy = -ring; gy <= ring; ++gy)
                for (int gx = -ring; gx <= ring; ++gx)
                {
                    if (std::max (std::abs (gx), std::abs (gy)) != ring)
                        continue;
                    const CordPoint p { std::round (target.x / 16.0f + static_cast<float> (gx)) * 16.0f, std::round (target.y / 16.0f + static_cast<float> (gy)) * 16.0f };
                    const float d = length (p - target);
                    if (d >= bestD || length (p - st.home) > st.roam * 1.15f || length (p - prev) < 12.0f || ! contains (st.area, p))
                        continue;
                    if (clearanceAt (p, rects, 100.0f) < pad || ! legClear (prev, p, rects, padFrom (prev), inspectionOf (prev), nullptr))
                        continue;
                    bestD = d;
                    best = p;
                    seen = true;
                }
        }
        if (seen)
        {
            ctrl.push_back (best);
            role.push_back (0);
            prev = best;
        }
    }
    const auto closeLoop = [&]
    {
        if (plan.open)
            return;
        while (ctrl.size() > 1 && ! legClear (ctrl.back(), st.home, rects, homePad, inspectionOf (ctrl.back()), nullptr))
        {
            ctrl.pop_back();
            role.pop_back();
        }
        if (ctrl.size() > 1 && role.back() < 0)
            role.back() = 2;
    };
    closeLoop();

    // Fit the minute: legs at their own pace, 2.4 s at the visit (or gesture), 1 s at other stops.
    // What doesn't fit loses trailing waypoints; the minute is never compressed.
    std::vector<float> ctrlArc, stops;
    std::vector<int> stopRole;
    std::vector<double> durations, holds;
    std::vector<float> periods;
    std::vector<int> cycleCounts;
    for (;;)
    {
        plan.legs.clear();
        if (plan.open)
            plan.endHeading = arrivalHeading (in.kind, st.homeHeading, ctrl.back(), plan.end);
        sampleLoop (plan, ctrl, st.homeHeading, rects, pad, ctrlArc, worm);
        if ((ctrl.size() < 2 && ! plan.open) || plan.length <= 0.0f)
            break;
        stops.assign (1, 0.0f);
        stopRole.assign (1, 0);
        for (std::size_t i = 1; i < ctrl.size(); ++i)
            if (role[i] >= 0)
            {
                stops.push_back (ctrlArc[i]);
                stopRole.push_back (role[i]);
            }
        stops.push_back (plan.length);
        stopRole.push_back (0);
        const std::size_t legs = stops.size() - 1;
        // The inspections' stops; without one the pig and beetle gesture at their first ordinary stop
        int visitLeg = -1;
        bool inspecting = false;
        for (std::size_t j = 0; j + 1 < legs; ++j)
            inspecting = inspecting || stopRole[j + 1] == 1 || stopRole[j + 1] == 3;
        if (! inspecting && gesturesAnywhere (in.kind))
            for (std::size_t j = 0; j + 1 < legs; ++j)
                if (stopRole[j + 1] == 0)
                {
                    visitLeg = static_cast<int> (j);
                    break;
                }
        durations.assign (legs, 0.0);
        periods.assign (legs, 0.0f);
        cycleCounts.assign (legs, 0);
        holds.assign (legs, 0.0);
        bool feasible = true;
        double total = 0.0;
        for (std::size_t j = 0; j < legs; ++j)
        {
            const bool inspection = j + 1 < legs && (stopRole[j + 1] == 1 || stopRole[j + 1] == 3);
            const bool dash = inspection;  // a dash only on an inspection's approach
            const float lo = dash ? tr.dashLo : tr.lo, hi = dash ? tr.chase : tr.hi;
            const float v = lo + (hi - lo) * h (80 + static_cast<int> (j));
            const float L = stops[j + 1] - stops[j];
            if (worm)
            {
                const float P = dash ? 0.4f : 0.8f;
                const auto nLo = std::max (1.0f, std::ceil (L / (P * hi) - 1.0e-4f)), nHi = std::floor (L / (P * lo) + 1.0e-4f);
                if (! (L > 0.0f) || nLo > nHi)
                {
                    feasible = false;
                    break;
                }
                const float n = std::clamp (std::ceil (L / (P * v) - 0.5f), nLo, nHi);  // nearest, ties lower
                periods[j] = P;
                cycleCounts[j] = static_cast<int> (n);
                durations[j] = static_cast<double> (n * P);
            }
            else
            {
                durations[j] = static_cast<double> (L / v) + legRamp;
            }
            if (j + 1 < legs)
                holds[j] = inspection || static_cast<int> (j) == visitLeg ? visitHold : stopHold;
            total += durations[j] + holds[j];
        }
        if (feasible && total <= restOut - restIn)
        {
            const double spare = legs > 1 ? (restOut - restIn - total) / static_cast<double> (legs - 1) : 0.0;
            double t = restIn;
            for (std::size_t j = 0; j < legs; ++j)
            {
                plan.legs.push_back ({ t, t + durations[j], stops[j], stops[j + 1], periods[j], cycleCounts[j] });
                t += durations[j];
                if (j + 1 < legs)
                    t += holds[j] + spare;
            }
            if (visitLeg >= 0 && static_cast<std::size_t> (visitLeg) < plan.legs.size())
            {
                plan.visitLeg = visitLeg;
                plan.visitLandmark = false;
                plan.visitStart = plan.legs[static_cast<std::size_t> (visitLeg)].t1;
                plan.visitEnd = plan.visitStart + visitHold;
            }
            for (std::size_t j = 0; j + 1 < legs; ++j)
            {
                const int r = stopRole[j + 1];
                if ((r != 1 && r != 3) || plan.inspectionCount >= 2)
                    continue;
                auto& v = plan.inspections[static_cast<std::size_t> (plan.inspectionCount++)];
                v = found[r == 1 ? 0 : 1];
                v.leg = static_cast<int> (j);
                v.t0 = plan.legs[j].t1;
                v.t1 = v.t0 + visitHold;
            }
            break;
        }
        // Too long: drop the last waypoint and close the loop again (a trek ends there instead)
        if (plan.open)
        {
            if (ctrl.size() < 2)
                break;
            plan.end = ctrl.back();
        }
        ctrl.pop_back();
        role.pop_back();
        closeLoop();
    }
    plan.visitScan = false;  // the inspections replace the old landmark scans
    if (plan.legs.empty())
    {
        // Rests at home all minute
        plan.open = false;
        plan.end = st.home;
        plan.endHeading = st.homeHeading;
        plan.path.assign (1, st.home);
        plan.arc.assign (1, 0.0f);
        plan.length = 0.0f;
        plan.visitLeg = -1;
        plan.visitStart = plan.visitEnd = -1.0;
        plan.visitLandmark = plan.visitScan = false;
        plan.inspectionCount = 0;
    }
}

/** The explorer's pose and effects at minute time tm (the plan is this minute's). */
void poseExplorer (CritterState& st, const CritterInput& in, double tm)
{
    auto& pose = st.pose;
    const auto& plan = st.plan;
    const auto kind = in.kind;
    const float k = st.scale, m = std::clamp (std::isfinite (in.motion) ? in.motion : 1.0f, 0.0f, 1.0f);
    const Explorer ex { plan, kind, k, m, st.homeHeading };
    const double t = in.t;
    pose.perched = false;
    pose.flick = pose.tail = pose.fin = pose.sweep = pose.wave = 0.0f;
    pose.at = ex.at (tm);
    if (! finite (pose.at))
    {
        pose.visible = false;
        return;
    }
    const CordPoint vel = ex.velocity (tm);
    pose.speed = finite (vel) ? length (vel) : 0.0f;
    pose.rest = 1.0f - smooth (0.6f, 6.0f, pose.speed);
    const float M = 1.0f - pose.rest;
    pose.heading = ex.heading (tm);
    pose.facing = sideView (kind) ? ex.facing (tm) : (kind == CritterKind::inchworm && std::cos (pose.heading) < 0.0f ? -1.0f : 1.0f);
    pose.stride = 0.0f;
    pose.bob = pose.bank = 0.0f;
    const float I = Explorer::idle (tm);
    const double a = ex.visitAge (tm);
    const auto af = static_cast<float> (a);
    pose.attention = ex.attention (tm);
    const bool visiting = plan.visitLandmark && a >= 0.0 && a <= visitHold && finite (plan.visitTarget);
    pose.lookAngle = visiting && length (plan.visitTarget - pose.at) > 1.0e-3f ? angleOf (plan.visitTarget - pose.at) : pose.heading;
    orientForInspection (st, in, tm);  // Step 7E: turns it to what it inspects
    const float W = pose.attention;
    const float D = turnTo (pose.heading, pose.lookAngle);
    const bool scanning = plan.visitScan && plan.visitLandmark && plan.visitStart >= 0.0;

    switch (kind)
    {
        case CritterKind::jellyfish:
        {
            const float q = cycle (t, 2.4, 0.0f);
            pose.pulse = m * (M + 0.35f * I * pose.rest) * bumpIn (q / 0.60f);
            pose.bank = m * W * clampAngle (D, 25.0f);
            fillSpine (pose, kind, k, m, q, I, {}, 1.0f);
            // Plankton released at q = .30 while moving, from the pivot
            const double period = 2.4;
            const double birth = period * (std::floor (t / period - 0.30) + 0.30);
            const double birthTm = tm - (t - birth);
            if (birthTm >= 0.0 && ex.moving (birthTm) >= 0.5f)
                emitBurst (st, tm, birthTm, ex.at (birthTm), ex.heading (birthTm), 4, 0.85f, 0.48f, 0.34f, { 4.0f, -3.0f }, k, m);
            break;
        }
        case CritterKind::guineaPig:
        {
            pose.stride = cycle (t, 0.4, 0.0f);
            const float d = m * M * sin1 (pose.stride);
            pose.bob = -0.45f * std::abs (d);
            pose.hop = m * bumpIn ((af - 0.55f) / 0.48f);
            pose.bank = -9.0f * degrees * pose.hop;
            // Sugar from just above the lifted back at a = .79
            if (plan.visitStart >= 0.0)
            {
                const double birthTm = plan.visitStart + 0.79;
                const float hop = m * bumpIn ((0.79f - 0.55f) / 0.48f), bank = -9.0f * degrees * hop;
                const CordPoint lifted = rotated ({ -2.0f, -8.0f }, bank) + CordPoint { 0.0f, -3.8f * hop };
                const CordPoint birth = ex.at (birthTm) + CordPoint { ex.facing (birthTm) * lifted.x, lifted.y } * k;
                emitBurst (st, tm, birthTm, birth, bank, 5, 0.62f, 0.65f, 0.46f, { 5.0f, -3.0f }, k, m);
            }
            break;
        }
        case CritterKind::inchworm:
        {
            const auto w = ex.worm (tm);
            pose.arch = w.arch;
            pose.bank = m * W * clampAngle (D, 22.0f);
            fillSpine (pose, kind, k, m, 0.0f, I, w, pose.facing);
            // Amber shed from the tail at q = .62 of each cycle
            for (const auto& leg : plan.legs)
            {
                if (leg.cycles <= 0 || leg.period <= 0.0f || tm < leg.t0 || tm > leg.t1 + 0.6)
                    continue;
                const double P = static_cast<double> (leg.period);
                const double last = std::min (static_cast<double> (leg.cycles - 1), std::floor ((tm - leg.t0) / P - 0.62));
                for (double c = last; c >= std::max (0.0, last - 1.0); c -= 1.0)
                {
                    const double birthTm = leg.t0 + (c + 0.62) * P;
                    const float d = (leg.s1 - leg.s0) / static_cast<float> (leg.cycles) / std::max (1.0e-3f, k);
                    const float span = 14.0f - d;  // F - rear at q = .62
                    const CordPoint tail = ex.at (birthTm) + rotated ({ -0.5f * span * k, 0.0f }, ex.heading (birthTm));
                    emitBurst (st, tm, birthTm, tail, ex.heading (birthTm), 2, 0.55f, 0.42f, 0.30f, { 1.6f, -2.3f }, k, m);
                }
            }
            break;
        }
        case CritterKind::scoutRobot:
        {
            pose.stride = cycle (t, 0.30, 0.0f);
            const float d = m * M * sin1 (pose.stride);
            pose.bob = -0.55f * std::abs (d);
            pose.blink = I * bumpIn (cycle (t, 3.0, 0.0f) / 0.18f);
            if (scanning)
            {
                if (af >= 0.5f && af <= 1.7f)
                    pose.scanPhase = std::clamp ((af - 0.5f) / 1.2f, 0.0f, 1.0f);
                // Two dots ride the arc's ends outward
                const double birthTm = plan.visitStart + 0.5;
                const auto age = static_cast<float> (tm - birthTm);
                if (age > 0.0f && age < 1.2f)
                {
                    const float u = age / 1.2f;
                    const CordPoint centre = ex.at (birthTm);
                    const float look = angleOf (plan.visitTarget - centre), r = k * (8.0f + 9.0f * m * u);
                    for (int i = 0; i < 2; ++i)
                    {
                        const float angle = look + static_cast<float> (2 * i - 1) * 32.0f * degrees;
                        addParticle (st, centre + unitAt (angle) * r, k * 0.55f, 0.42f * bumpIn (u), angle, static_cast<std::uint8_t> (i));
                    }
                }
            }
            break;
        }
        case CritterKind::cyberLadybug:
        {
            pose.stride = cycle (t, 0.24, 0.0f);
            pose.bank = m * W * clampAngle (D, 18.0f);
            pose.wingOpen = m * (bumpIn ((af - 0.45f) / 0.30f) + 0.7f * bumpIn ((af - 0.75f) / 0.30f));
            if (plan.visitStart >= 0.0)
            {
                const double birthTm = plan.visitStart + 0.60;
                const float heading = ex.heading (birthTm);
                emitBurst (st, tm, birthTm, ex.at (birthTm) + rotated ({ -7.0f * k, 0.0f }, heading), 0.0f, 4, 0.5f, 0.48f, 0.48f, { 3.0f, -3.5f }, k, m);
            }
            break;
        }
        case CritterKind::surveyDrone:
        {
            pose.bob = 0.85f * m * I * sin1 (cycle (t, 3.0, 0.0f));
            pose.bank = 5.0f * degrees * m * I * sin1 (cycle (t, 3.0, -0.25f));
            if (scanning)
            {
                if (af >= 0.6f && af <= 2.1f)
                    pose.scanPhase = std::clamp ((af - 0.60f) / 1.5f, 0.0f, 1.0f);
                // Four ticks on the cardinal axes, riding out with the lock's radius
                const double birthTm = plan.visitStart + 0.60;
                const auto age = static_cast<float> (tm - birthTm);
                if (age > 0.0f && age < 1.5f)
                {
                    const float u = age / 1.5f, r = k * (10.0f + 7.0f * m * u);
                    const CordPoint centre = ex.at (birthTm);
                    for (int i = 0; i < 4; ++i)
                    {
                        const float angle = static_cast<float> (i) * 0.25f * tau;
                        addParticle (st, centre + unitAt (angle) * r, k * 0.45f, 0.38f * bumpIn (u), angle, static_cast<std::uint8_t> (i % 2));
                    }
                }
            }
            break;
        }
        case CritterKind::squirrel:
        case CritterKind::moth:
        case CritterKind::koi:
            break;
    }
    finishInspection (st, in, tm);
}

/** The still frame (t = 0): a fresh cable-free home for this kind, geometry, view and zoom, at rest. */
void stillExplorer (CritterState& st, const CritterInput& in, float reach)
{
    auto& pose = st.pose;
    std::uint64_t key = 1469598103934665603ull;
    for (const std::uint64_t v : { static_cast<std::uint64_t> (in.kind), in.signature, static_cast<std::uint64_t> (std::bit_cast<std::uint32_t> (in.view.x)),
                                   static_cast<std::uint64_t> (std::bit_cast<std::uint32_t> (in.view.y)), static_cast<std::uint64_t> (std::bit_cast<std::uint32_t> (in.view.width)),
                                   static_cast<std::uint64_t> (std::bit_cast<std::uint32_t> (in.view.height)), static_cast<std::uint64_t> (std::bit_cast<std::uint32_t> (in.zoom)),
                                   static_cast<std::uint64_t> (std::bit_cast<std::uint32_t> (st.scale)) })
        key = (key ^ v) * 1099511628211ull;
    // It keeps its spot while that is in view and clear, whatever moves elsewhere
    const auto stays = [&]
    {
        const float inset = reach + 2.0f;
        return st.still.found && contains (inflate (in.view, -inset), st.still.home)
            && clearanceAt (st.still.home, obstaclesNear (in.geo, { st.still.home.x, st.still.home.y, 0.0f, 0.0f }), 100.0f) >= inset;
    };
    if (! st.still.valid || (st.still.key != key && ! stays()))
    {
        CritterState fresh;
        fresh.scale = st.scale;
        st.still.found = pickHome (fresh, in, reach);
        st.still.home = fresh.home;
        st.still.heading = fresh.homeHeading;
        st.still.valid = true;
    }
    st.still.key = key;
    pose.visible = st.still.found;
    if (! pose.visible)
        return;
    pose.at = st.still.home;
    pose.scale = st.scale;
    pose.alpha = 1.0f;
    pose.rest = 1.0f;
    pose.facing = 1.0f;
    pose.speed = pose.stride = pose.bob = pose.bank = 0.0f;
    pose.flick = pose.tail = pose.fin = pose.sweep = pose.wave = 0.0f;
    pose.perched = false;
    pose.heading = pose.lookAngle = st.still.heading;
    fillSpine (pose, in.kind, st.scale, 1.0f, 0.0f, 0.0f, {}, 1.0f);
}

//------------------------------------------------------------------------------
// Step 7E (build/biome-evidence/step7e-critters-interactive/step7e-codex-spec.md): seeds, food,
// sprints and meals. Times are the wrapped biome clock (0 .. 3600 s): elapsed through wrapDelta.

/** to - from across the 3600 s wrap (the shorter way round). */
double wrapDelta (double from, double to) noexcept
{
    double d = to - from;
    if (d < -1800.0)
        d += 3600.0;
    else if (d > 1800.0)
        d -= 3600.0;
    return d;
}

/** The clock the minute plans run on: the time itself, or shifted so a seeded or fed animal starts
    a fresh minute (0) where it is. */
double planClock (const CritterState& st, double t) noexcept
{
    if (st.phaseOffset == 0.0)
        return t;
    double c = std::fmod (t + st.phaseOffset, 3600.0);
    if (c < 0.0)
        c += 3600.0;
    return c;
}

/** p moved out of any box (radially from its centre) until it is minClear from every one. */
CordPoint clearOfBoxes (const CordGeometry* geo, CordPoint p, float minClear) noexcept
{
    if (geo == nullptr || ! finite (p))
        return p;
    for (int iter = 0; iter < 16; ++iter)
    {
        const CordRect* worst = nullptr;
        float worstD = minClear;
        for (const auto& b : geo->boxes())
        {
            if (! finite (b.bounds))
                continue;
            if (const float d = rectDistance (p, b.bounds); d < worstD)
            {
                worstD = d;
                worst = &b.bounds;
            }
        }
        if (worst == nullptr)
            return p;
        const auto& r = *worst;
        const CordPoint centre { r.x + 0.5f * r.width, r.y + 0.5f * r.height };
        const CordPoint dir = normalised (p - centre, { 0.0f, -1.0f });
        float exit = 0.0f;
        if (worstD <= 0.0f)
        {
            // Inside: out along the ray from the centre
            const float tx = dir.x > 1.0e-6f ? (r.x + r.width - p.x) / dir.x : (dir.x < -1.0e-6f ? (r.x - p.x) / dir.x : 1.0e9f);
            const float ty = dir.y > 1.0e-6f ? (r.y + r.height - p.y) / dir.y : (dir.y < -1.0e-6f ? (r.y - p.y) / dir.y : 1.0e9f);
            exit = std::max (0.0f, std::min (tx, ty));
        }
        p = p + dir * (exit + minClear - std::max (0.0f, worstD) + 0.25f);
    }
    return p;
}

/** Clears the per-sample action fields and the explorers' joints. */
void resetTransient (CritterPose& pose) noexcept
{
    pose.pulse = pose.arch = pose.hop = pose.wingOpen = pose.lookAngle = pose.blink = pose.attention = 0.0f;
    pose.scanPhase = -1.0f;
    pose.action = CritterAction::roam;
    pose.actionPhase = pose.actionAge = pose.actionDuration = 0.0f;
    pose.actionTarget = {};
    pose.actionTangent = { 1.0f, 0.0f };
    pose.actionCordIndex = -1;
    pose.actionCordDist = 0.0f;
    pose.actionCordSide = 1.0f;
}

/** The calm resting pose at a point: neutral joints, wings .94, resting spines, no particles. */
void restAt (CritterState& st, const CritterInput& in, CordPoint at, float heading)
{
    auto& pose = st.pose;
    st.particleCount = 0;
    pose.visible = finite (at);
    if (! pose.visible)
        return;
    const float k = st.scale;
    pose.at = at;
    pose.scale = k;
    pose.alpha = pose.rest = 1.0f;
    pose.speed = pose.stride = pose.bob = pose.bank = 0.0f;
    pose.flick = pose.tail = pose.fin = pose.sweep = pose.wave = 0.0f;
    pose.fore = pose.hind = 0.94f;
    pose.perched = false;
    pose.heading = pose.lookAngle = heading;
    pose.facing = sideMirrored (in.kind) ? (std::cos (heading) >= 0.0f ? 1.0f : -1.0f) : 1.0f;
    if (in.kind == CritterKind::koi)
    {
        for (std::size_t i = 0; i < pose.spine.size(); ++i)
            pose.spine[i] = at - unitAt (heading) * (koiStations[i] * k);
        st.historyCount = 0;
    }
    else
    {
        fillSpine (pose, in.kind, k, 1.0f, 0.0f, 0.0f, {}, 1.0f);
    }
}

/** How far it goes from its present home. */
void settleRange (CritterState& st, const CritterInput& in, float reach)
{
    st.area = strollArea (in, reach);
    st.roam = std::clamp (0.3f * std::min (in.view.width, in.view.height), 80.0f, 220.0f);
    st.roam = std::min (st.roam, std::max (60.0f, 3.0f * clearanceAt (st.home, obstaclesNear (in.geo, { st.home.x - 96.0f, st.home.y - 96.0f, 192.0f, 192.0f }), 96.0f)));
}

/** Makes `at` home and starts a calm minute there (plan clock 0) without a fade. */
void settleHome (CritterState& st, const CritterInput& in, float reach, CordPoint at, float heading)
{
    st.home = at;
    st.homeHeading = heading;
    st.hasHome = true;
    st.fadeStart = -1.0e9;
    st.phaseOffset = -in.t;
    st.planMinute = LLONG_MIN;
    st.homeSignature = in.signature;
    st.cameFrom = at;
    settleRange (st, in, reach);
    ++st.serial;
}

/** The first live sample after a seed: home where it was handed over, the minute starting there. */
void consumeSeed (CritterState& st, const CritterInput& in, float reach)
{
    st.hasSeed = false;
    st.slip = {};
    st.koiBody.valid = false;
    st.feeding = st.feedRetarget = false;
    st.feedIndex = -1;
    settleHome (st, in, reach, clearOfBoxes (in.geo, st.seedPos, 1.0f), neutralHeading (in.kind, st.seedHeading));
}

float boxClearance (const CordGeometry* geo, CordPoint p) noexcept
{
    float c = 100.0f;
    if (geo != nullptr)
        for (const auto& b : geo->boxes())
            if (finite (b.bounds))
                c = std::min (c, rectDistance (p, b.bounds));
    return c;
}

/** New food is nudged clear of the boxes (4 u) once there is geometry. */
void settleFoods (CritterState& st, const CritterInput& in) noexcept
{
    for (auto& f : st.foods)
        if (f.active && ! f.settled && in.geo != nullptr)
        {
            // In a gap too narrow for that it stays where it was dropped
            if (const auto at = clearOfBoxes (in.geo, f.at, 4.0f); boxClearance (in.geo, at) >= 1.0f || boxClearance (in.geo, f.at) <= 0.0f)
                f.at = at;
            f.settled = true;
        }
}

bool anyFood (const CritterState& st) noexcept
{
    for (const auto& f : st.foods)
        if (f.active)
            return true;
    return false;
}

/** The whole sprint (seconds): trapezoidal, or the inchworm's whole cycles. */
double sprintSeconds (const CritterState& st) noexcept
{
    if (! (st.feedLength > 0.0f) || ! (st.feedSpeed > 0.0f))
        return 0.0;
    if (st.feedCycles > 0 && st.feedPeriod > 0.0f)
        return static_cast<double> (st.feedCycles) * static_cast<double> (st.feedPeriod);
    return static_cast<double> (st.feedLength / st.feedSpeed + st.feedRamp);
}

/** Distance along the sprint after x seconds. */
float feedArcAt (const CritterState& st, double x, float k) noexcept
{
    const float L = st.feedLength;
    const double T = sprintSeconds (st);
    if (! (L > 0.0f) || x <= 0.0)
        return 0.0f;
    if (x >= T)
        return L;
    if (st.feedCycles > 0 && st.feedPeriod > 0.0f)
    {
        const double P = static_cast<double> (st.feedPeriod);
        const double c = std::clamp (std::floor (x / P), 0.0, static_cast<double> (st.feedCycles - 1));
        const auto q = static_cast<float> (std::clamp ((x - c * P) / P, 0.0, 1.0));
        const float step = L / static_cast<float> (st.feedCycles);
        const auto w = wormStep (step / std::max (1.0e-3f, k), q);
        return std::clamp (step * static_cast<float> (c) + k * 0.5f * (w.front + w.rear), 0.0f, L);
    }
    const double r = static_cast<double> (st.feedRamp);
    double f = 0.0;
    if (r <= 0.0)
        f = x / T;
    else
    {
        const double v = 1.0 / std::max (1.0e-6, T - r);
        if (x < r)
            f = 0.5 * v * x * x / r;
        else if (x > T - r)
            f = 1.0 - 0.5 * v * (T - x) * (T - x) / r;
        else
            f = v * (x - 0.5 * r);
    }
    return L * static_cast<float> (std::clamp (f, 0.0, 1.0));
}

/** Where a sprint's trail particles are born (drawing units): side views as (x mirrored, y down),
    the rest along the travel and its clockwise perpendicular. */
CordPoint trailLocal (CritterKind k, float side) noexcept
{
    switch (k)
    {
        case CritterKind::squirrel: return { -4.5f, 4.5f };   // rear paw
        case CritterKind::moth: return { -7.0f, 4.0f * side }; // hind tips
        case CritterKind::koi: return { -18.0f, 0.0f };        // the wrist
        case CritterKind::jellyfish: return { 1.0f, 4.0f * side };
        case CritterKind::guineaPig: return { -5.0f, 4.5f };   // rear paw
        case CritterKind::inchworm: return { -6.6f, 0.0f };    // ring 0
        case CritterKind::scoutRobot: return { -5.0f, 6.0f };  // trailing skid
        case CritterKind::cyberLadybug: return { -7.0f, 2.0f * side };
        case CritterKind::surveyDrone: return { -6.0f, 3.0f * side };
    }
    return {};
}

/** Where it eats from (drawing units, as trailLocal), at rest. */
CordPoint intakeLocal (CritterKind k) noexcept
{
    switch (k)
    {
        case CritterKind::squirrel: return { 8.35f, -0.69f };
        case CritterKind::moth: return { 3.6f, 0.0f };
        case CritterKind::koi: return {};
        case CritterKind::jellyfish: return { 1.0f, 0.0f };
        case CritterKind::guineaPig: return { 9.0f, 1.2f };
        case CritterKind::inchworm: return { 9.2f, 0.0f };
        case CritterKind::scoutRobot: return { 5.0f, -1.5f };
        case CritterKind::cyberLadybug: return { 8.0f, 0.0f };
        case CritterKind::surveyDrone: return { 6.0f, 0.0f };
    }
    return {};
}

CordPoint onAnimal (CritterKind kind, CordPoint at, CordPoint dir, CordPoint local, float k) noexcept
{
    if (sideMirrored (kind))
        return at + CordPoint { (dir.x < 0.0f ? -1.0f : 1.0f) * local.x * k, local.y * k };
    return at + rotated (local * k, angleOf (dir));
}

/** Spec §6 trail: one particle per interval of the sprint, alternating sides, newest first. */
void emitTrail (CritterState& st, CritterKind kind, double x, float k, float m)
{
    const auto tune = critterTuning (kind);
    const double T = sprintSeconds (st), I = static_cast<double> (tune.trailInterval), life = static_cast<double> (tune.trailLife);
    if (! (T > 0.0) || ! (I > 0.0))
        return;
    const auto newest = static_cast<int> (std::floor (std::min (x, T) / I + 1.0e-9));
    for (int b = newest; b >= 1; --b)
    {
        const double xb = static_cast<double> (b) * I, age = x - xb;
        if (age >= life)
            break;
        if (age <= 0.0)
            continue;
        const auto u = static_cast<float> (age / life);
        const int i = b - 1;
        const float side = i % 2 == 0 ? 1.0f : -1.0f;
        const float sb = feedArcAt (st, xb, k);
        const CordPoint at = pointAlong (st.feedPath, st.feedArc, sb), D = directionAlong (st.feedPath, st.feedArc, sb, st.feedDir);
        const CordPoint perp { -D.y, D.x };
        const CordPoint dir = D * -3.0f + perp * (1.2f * side);
        addParticle (st, onAnimal (kind, at, D, trailLocal (kind, side), k) + dir * (k * m * u), 0.48f * k, 0.54f * bumpIn (u), angleOf (dir),
                     static_cast<std::uint8_t> (i % 2));
    }
}

/** The sprint's pose x seconds after it started (waiting at the stop once there). */
void poseSprint (CritterState& st, const CritterInput& in, double x, double arrive)
{
    auto& pose = st.pose;
    const auto kind = in.kind;
    const auto tune = critterTuning (kind);
    const float k = st.scale, m = std::clamp (std::isfinite (in.motion) ? in.motion : 1.0f, 0.0f, 1.0f);
    const double T = sprintSeconds (st);
    const double xs = std::clamp (x, 0.0, T);
    const float s = feedArcAt (st, xs, k);
    pose.at = pointAlong (st.feedPath, st.feedArc, s);
    const double x0 = std::max (0.0, xs - 0.02), x1 = std::min (T, xs + 0.02);
    pose.speed = x1 > x0 ? (feedArcAt (st, x1, k) - feedArcAt (st, x0, k)) / static_cast<float> (x1 - x0) : 0.0f;
    pose.rest = 1.0f - smooth (0.6f, 6.0f, pose.speed);
    const float run = std::clamp (pose.speed / std::max (1.0e-3f, st.feedSpeed), 0.0f, 1.0f), a = run * m;
    // Face the travel, easing to D over the last .15 s
    const float Dh = angleOf (st.feedDir);
    const float travel = angleOf (directionAlong (st.feedPath, st.feedArc, s, st.feedDir));
    const auto xf = static_cast<float> (xs), Tf = static_cast<float> (T);
    float h = st.feedHeading0 + smooth (0.0f, 0.12f, xf) * turnTo (st.feedHeading0, travel);
    h += smooth (Tf - 0.15f, Tf, xf) * turnTo (h, Dh);
    if (x >= T)
        h = Dh;
    pose.heading = pose.lookAngle = h;
    pose.facing = sideMirrored (kind) ? (std::cos (h) >= 0.0f ? 1.0f : -1.0f) : (kind == CritterKind::inchworm && std::cos (h) < 0.0f ? -1.0f : 1.0f);
    pose.stride = pose.bob = pose.bank = pose.flick = pose.tail = pose.fin = pose.sweep = pose.wave = 0.0f;
    pose.fore = pose.hind = 0.94f;
    pose.perched = false;
    const float P = kind == CritterKind::inchworm && st.feedCycles > 0 && st.feedPeriod > 0.0f ? st.feedPeriod : tune.period;
    const float q = xf / std::max (1.0e-3f, P), fq = q - std::floor (q);
    const auto hc = [] (float u) { return 0.5f + 0.5f * std::cos (tau * u); };
    switch (kind)
    {
        case CritterKind::squirrel:
            pose.stride = q;
            pose.bob = -1.9f * k * bumpIn (fq) * a;
            pose.tail = 16.0f * degrees * sin1 (q - 0.2f) * a;
            break;
        case CritterKind::moth:
            pose.fore = 0.94f + (0.32f + 0.68f * hc (q) - 0.94f) * a;
            pose.hind = 0.94f + (0.38f + 0.62f * hc (q - 0.14f) - 0.94f) * a;
            pose.bank = h + 0.25f * tau + 13.0f * degrees * sin1 (q / 3.0f) * a;  // local -y along the travel
            break;
        case CritterKind::koi:
        {
            pose.wave = run;
            pose.sweep = 31.0f * degrees * sin1 (q - 0.05f) * a;
            pose.fin = 20.0f * degrees * sin1 (2.0f * q) * a;
            const auto trail = [&st, k] (double t)
            {
                if (t >= 0.0)
                    return pointAlong (st.feedPath, st.feedArc, feedArcAt (st, t, k));
                return st.feedFromPlan ? positionAt (st.plan, st.feedPlanTm + t) : (st.feedPath.empty() ? CordPoint {} : st.feedPath.front());
            };
            const float brake = st.feedRamp > 0.0f ? smooth (Tf - st.feedRamp, Tf, xf) : (x >= T ? 1.0f : 0.0f);
            koiSpine (st, xs, st.feedFromPlan ? -st.feedPlanTm : 0.0, k, trail, brake, Dh, 2.35f * a, q);
            if (length (pose.spine[0] - pose.spine[1]) > 1.0e-4f)
                pose.heading = angleOf (pose.spine[0] - pose.spine[1]);
            break;
        }
        case CritterKind::jellyfish:
            pose.pulse = bumpIn (fq / 0.58f) * a;
            pose.bank = 9.0f * degrees * sin1 (q / 2.0f) * a;
            for (std::size_t j = 0; j < pose.spine.size(); ++j)
            {
                const float r = static_cast<float> (j) / 7.0f;
                const CordPoint local { 1.0f - 12.0f * r, 1.7f * r * sin1 (q - 0.42f * r) * a };
                pose.spine[j] = pose.at + rotated (local * k, pose.heading + pose.bank);
            }
            break;
        case CritterKind::guineaPig:
            pose.stride = fq;
            pose.hop = 0.56f * bumpIn (fq) * a;
            pose.bank = -8.0f * degrees * pose.hop;
            break;
        case CritterKind::inchworm:
        {
            WormStep w;
            if (st.feedCycles > 0 && st.feedPeriod > 0.0f && x < T)
            {
                const double Pd = static_cast<double> (st.feedPeriod);
                const double c = std::clamp (std::floor (xs / Pd), 0.0, static_cast<double> (st.feedCycles - 1));
                const auto qq = static_cast<float> (std::clamp ((xs - c * Pd) / Pd, 0.0, 1.0));
                w = wormStep (st.feedLength / static_cast<float> (st.feedCycles) / std::max (1.0e-3f, k), qq);
            }
            pose.arch = w.arch;
            pose.bank = 16.0f * degrees * sin1 (q) * m * (x < T ? 1.0f : 0.0f);  // its feelers
            fillSpine (pose, kind, k, m, 0.0f, 1.0f, w, pose.facing);
            break;
        }
        case CritterKind::scoutRobot:
            pose.stride = fq;
            pose.bob = -0.9f * std::abs (sin1 (q)) * a;
            pose.blink = hc (q) * run;
            break;
        case CritterKind::cyberLadybug:
            pose.stride = fq;
            pose.wingOpen = (0.45f + 0.4f * hc (q)) * a;
            break;
        case CritterKind::surveyDrone:
            pose.bob = 0.65f * sin1 (q) * a;
            pose.bank = 15.0f * degrees * sin1 (q) * a;
            pose.sweep = (0.8f + 0.25f * hc (q)) * run;  // fins swept back along the travel
            pose.lookAngle = Dh;                          // the iris locks to D
            break;
    }
    const auto& food = st.foods[static_cast<std::size_t> (st.feedIndex)];
    pose.action = CritterAction::sprintToFood;
    pose.actionPhase = T > 0.0 ? static_cast<float> (xs / T) : 1.0f;
    pose.actionAge = static_cast<float> (x);
    pose.actionDuration = static_cast<float> (arrive);
    pose.actionTarget = food.at;
    pose.actionTangent = st.feedDir;
    emitTrail (st, kind, x, k, m);
}

/** Spec §2 and §4: a food's centre at e through its meal: from where it landed toward the animal's
    intake by S (.08, .91, e); the jellyfish's tentacles pull it around the bell (8 k m B (s) across). */
CordPoint foodCentreAt (const CritterState& st, CritterKind kind, int index, float e, float m) noexcept
{
    const auto& food = st.foods[static_cast<std::size_t> (std::clamp (index, 0, CritterState::maxFood - 1))];
    if (! st.feeding || index != st.feedIndex || ! (e > 0.0f))
        return food.at;
    const float s = smooth (0.08f, 0.91f, std::min (e, 1.0f));
    const CordPoint intake = onAnimal (kind, st.feedStop, st.feedDir, intakeLocal (kind), st.scale);
    CordPoint c = lerp (food.at, intake, s);
    if (kind == CritterKind::jellyfish)
    {
        const CordPoint d = intake - food.at;
        const float len = length (d);
        if (len > 1.0e-3f)
            c = c + CordPoint { -d.y / len, d.x / len } * (8.0f * st.scale * m * bump (s));
    }
    return finite (c) ? c : food.at;
}

/** The meal at e = food.eaten (age seconds in), holding the stop's orientation. */
void poseEat (CritterState& st, const CritterInput& in, float e, double age, double sprintAge)
{
    auto& pose = st.pose;
    const auto kind = in.kind;
    const auto tune = critterTuning (kind);
    const float k = st.scale, m = std::clamp (std::isfinite (in.motion) ? in.motion : 1.0f, 0.0f, 1.0f);
    const float Dh = angleOf (st.feedDir);
    pose.at = st.feedStop;
    pose.speed = pose.stride = pose.bob = pose.bank = pose.flick = pose.tail = pose.fin = pose.sweep = pose.wave = 0.0f;
    pose.rest = 1.0f;
    pose.fore = pose.hind = 0.94f;
    pose.perched = false;
    pose.heading = pose.lookAngle = Dh;
    pose.facing = sideMirrored (kind) ? (st.feedDir.x < 0.0f ? -1.0f : 1.0f) : (kind == CritterKind::inchworm && std::cos (Dh) < 0.0f ? -1.0f : 1.0f);
    const float Wt = smooth (0.0f, 0.10f, e) * (1.0f - smooth (0.86f, 1.0f, e));
    const auto n = static_cast<float> (tune.bites);
    const float qb = n * (e - 0.12f) / 0.72f;
    const float J = qb >= 0.0f && qb < n ? bump (qb - std::floor (qb)) : 0.0f;
    const float a = m * Wt;
    switch (kind)
    {
        case CritterKind::squirrel: pose.flick = 17.0f * degrees * J * a; break;
        case CritterKind::moth:
            pose.fore = 0.94f + (0.63f + 0.14f * J - 0.94f) * Wt;
            pose.hind = 0.94f + (0.72f + 0.12f * J - 0.94f) * Wt;
            // Pointing along D, then upright again as the meal ends (the stroll's lean)
            pose.bank = std::remainder (Dh + 0.25f * tau, tau) * (1.0f - smooth (0.86f, 1.0f, e));
            pose.at = pose.at + st.feedDir * (0.85f * J * a * k);
            break;
        case CritterKind::koi:
        {
            pose.at = pose.at + st.feedDir * (1.6f * k * J * a);
            pose.fin = 23.0f * degrees * sin1 (qb) * a;
            const CordPoint nose = pose.at;
            koiSpine (st, 0.0, 0.0, k, [nose] (double) { return nose; }, 1.0f, Dh, 0.85f * a, qb);
            break;
        }
        case CritterKind::jellyfish:
            pose.pulse = J * a;
            fillSpine (pose, kind, k, m, 0.0f, 0.0f, {}, 1.0f);
            break;
        case CritterKind::inchworm: fillSpine (pose, kind, k, m, 0.0f, 0.0f, {}, pose.facing); break;
        case CritterKind::cyberLadybug: pose.wingOpen = (0.25f + 0.55f * J * m) * Wt; break;
        case CritterKind::guineaPig:
        case CritterKind::scoutRobot:
        case CritterKind::surveyDrone: break;  // gestures painted from the action fields
    }
    const auto& food = st.foods[static_cast<std::size_t> (st.feedIndex)];
    pose.action = CritterAction::eatFood;
    pose.actionPhase = e;
    pose.actionAge = static_cast<float> (age);
    pose.actionDuration = tune.eatSeconds;
    pose.actionTarget = food.at;
    pose.actionTangent = st.feedDir;
    // Bites' bursts from the moving food centre (newest first), then the sprint's fading trail
    for (int i = tune.bites - 1; i >= 0; --i)
    {
        const float ei = 0.12f + 0.72f * (static_cast<float> (i) + 0.5f) / n;
        const double since = static_cast<double> ((e - ei) * tune.eatSeconds);
        if (since >= 0.36)
            break;
        if (since > 0.0)
            burstParticles (st, since, foodCentreAt (st, kind, st.feedIndex, ei, m), tune.eatBurst, k, m);
    }
    emitTrail (st, kind, sprintAge, k, m);
}

/** Plans a sprint from `from` to the stand-off stop before food `index`: the direct bearing, then
    +-45, +-90, +-135 and 180 degrees off it (squirrel, pig and robot finish horizontally, nearer
    side first), round the boxes. In a narrow gap it goes close by them, and with no way at all
    straight there, behind them. False only when a point isn't finite. */
bool planFeed (CritterState& st, const CritterInput& in, CordPoint from, int index)
{
    const auto& food = st.foods[static_cast<std::size_t> (index)];
    const CordPoint F = food.at;
    if (! finite (F) || ! finite (from))
        return false;
    const auto tune = critterTuning (in.kind);
    const auto tr = traitsOf (in.kind);
    const float k = st.scale, reach = critterReach (in.kind, k);
    const float d = k * tune.standOff;
    const CordRect region { std::min (from.x, F.x) - 180.0f, std::min (from.y, F.y) - 180.0f, std::abs (F.x - from.x) + 360.0f, std::abs (F.y - from.y) + 360.0f };
    collectObstacles (in.geo, region, st.feedRects);
    const auto bare = withoutPadding (st.feedRects);
    const bool horizontal = sideMirrored (in.kind);

    std::array<CordPoint, 8> dirs {};
    std::size_t nd = 0;
    if (horizontal)
    {
        const float s = from.x <= F.x ? 1.0f : -1.0f;
        dirs[nd++] = { s, 0.0f };
        dirs[nd++] = { -s, 0.0f };
    }
    else
    {
        const float base = length (F - from) > 1.0e-3f ? angleOf (F - from) : st.pose.heading;
        for (const float o : { 0.0f, 45.0f, -45.0f, 90.0f, -90.0f, 135.0f, -135.0f, 180.0f })
            dirs[nd++] = unitAt (base + o * degrees);
    }

    std::vector<CordPoint> pts;
    CordPoint D {};
    st.feedLoose = false;
    const auto search = [&] (const std::vector<CordRect>& rects, float pad)
    {
        const float startPad = std::min (pad, std::max (0.0f, clearanceAt (from, rects, 100.0f) - 0.25f));
        int searches = 0;
        for (std::size_t di = 0; di < nd && searches < 3; ++di)
        {
            D = dirs[di];
            const CordPoint P = F - D * d;
            if (! finite (P) || clearanceAt (P, rects, 100.0f) < pad)
                continue;
            // The run-in along D (the direct bearing already arrives along it)
            const float dist = length (P - from);
            const bool direct = ! horizontal && di == 0;
            pts.assign (1, from);
            if (direct && segmentClear (from, P, rects, startPad))
            {
                pts.push_back (P);
                return true;
            }
            const float longest = std::clamp (0.5f * dist, 1.0f, 30.0f);
            for (const float runIn : { longest, std::min (longest, 6.0f) })
            {
                const CordPoint R = P - D * runIn;
                if (! segmentClear (R, P, rects, pad))
                    continue;
                if (dist <= 1.0f || findWay (from, R, rects, pad, startPad, pts))
                {
                    pts.push_back (P);
                    return true;
                }
                ++searches;
                break;
            }
        }
        return false;
    };
    if (! search (st.feedRects, 0.6f * reach))
    {
        st.feedLoose = true;
        if (! search (bare, 1.0f))
        {
            // Straight there, to the side with the most room
            float most = -1.0f;
            for (std::size_t di = 0; di < nd; ++di)
                if (const float c = clearanceAt (F - dirs[di] * d, bare, 100.0f); c > most)
                {
                    most = c;
                    D = dirs[di];
                }
            pts.assign ({ from, F - D * d });
        }
    }
    const std::size_t np = pts.size();

    st.feedPath.clear();
    st.feedArc.clear();
    for (std::size_t i = 0; i < np; ++i)
    {
        st.feedArc.push_back (st.feedPath.empty() ? 0.0f : st.feedArc.back() + length (pts[i] - st.feedPath.back()));
        st.feedPath.push_back (pts[i]);
    }
    st.feedLength = st.feedArc.back();
    st.feedDir = D;
    st.feedStop = pts[np - 1];
    st.feedSpeed = tune.dash * tr.chase;
    st.feedRamp = st.feedLength > 0.0f ? std::min (0.12f, st.feedLength / st.feedSpeed) : 0.0f;
    st.feedCycles = 0;
    st.feedPeriod = 0.0f;
    if (in.kind == CritterKind::inchworm && st.feedLength > 0.9f * k)
    {
        // Whole reach-arch-pull cycles at about the dash pace
        const auto n = std::max (1.0f, std::ceil (st.feedLength / (st.feedSpeed * tune.period)));
        st.feedCycles = static_cast<int> (n);
        st.feedPeriod = st.feedLength / (n * st.feedSpeed);
    }
    st.feedSignature = in.signature;
    return true;
}

/** Starts the sprint to the food nearest to `from`. False when no food is left. */
bool startFeed (CritterState& st, const CritterInput& in, CordPoint from, float heading)
{
    for (int attempt = 0; attempt < CritterState::maxFood; ++attempt)
    {
        int best = -1;
        float bestD = std::numeric_limits<float>::max();
        for (int i = 0; i < CritterState::maxFood; ++i)
        {
            const auto& f = st.foods[static_cast<std::size_t> (i)];
            if (f.active && length (f.at - from) < bestD)
            {
                bestD = length (f.at - from);
                best = i;
            }
        }
        if (best < 0)
            return false;
        auto& food = st.foods[static_cast<std::size_t> (best)];
        if (! planFeed (st, in, from, best))
        {
            food.active = false;
            continue;
        }
        st.feeding = true;
        st.feedRetarget = false;
        st.feedIndex = best;
        st.feedStart = in.t;
        st.feedHeading0 = heading;
        food.eaten = 0.0f;
        // Eating begins once it has arrived and the food has landed (.30 s after the drop)
        const double landing = food.dropTime < 0.0 ? 0.0 : 0.30 - wrapDelta (food.dropTime, in.t);
        const double arrive = std::max (sprintSeconds (st), landing);
        st.feedArrive = st.feedStart + arrive;
        st.feedEatEnd = st.feedArrive + static_cast<double> (critterTuning (in.kind).eatSeconds);
        return true;
    }
    return false;
}

enum class FeedStep : std::uint8_t { posed, finished, replan };

/** Whether a box now stands in what is left of the sprint (arc s on). */
bool sprintBlocked (CritterState& st, const CritterInput& in, float s)
{
    const CordPoint a = st.feedPath.empty() ? CordPoint {} : st.feedPath.front(), F = st.feedStop;
    collectObstacles (in.geo, { std::min (a.x, F.x) - 120.0f, std::min (a.y, F.y) - 120.0f, std::abs (F.x - a.x) + 240.0f, std::abs (F.y - a.y) + 240.0f }, st.feedRects);
    const float left = std::max (0.0f, st.feedLength - s);
    const int n = 1 + std::min (200, static_cast<int> (left / 6.0f));
    for (int i = 0; i <= n; ++i)
        if (clearanceAt (pointAlong (st.feedPath, st.feedArc, s + left * static_cast<float> (i) / static_cast<float> (n)), st.feedRects, 1.0f) <= 0.0f)
            return true;
    return false;
}

/** Poses the sprint or the meal at in.t. finished: the food is eaten (and cleared); replan: the
    food moved (its slot was reused) or the boxes did mid-sprint. The pose is valid either way. */
FeedStep poseFeed (CritterState& st, const CritterInput& in)
{
    auto& pose = st.pose;
    resetTransient (pose);
    st.particleCount = 0;
    pose.visible = true;
    pose.scale = st.scale;
    pose.alpha = st.fadeStart > -1.0e8 ? smooth (0.0f, 0.8f, static_cast<float> (in.t - st.fadeStart)) : 1.0f;
    if (st.feedIndex < 0 || st.feedIndex >= CritterState::maxFood)
        return FeedStep::replan;
    auto& food = st.foods[static_cast<std::size_t> (st.feedIndex)];
    const double x = std::max (0.0, wrapDelta (st.feedStart, in.t));
    const double arrive = st.feedArrive - st.feedStart, end = st.feedEatEnd - st.feedStart;
    if (x < arrive)
    {
        poseSprint (st, in, x, arrive);
        food.eaten = 0.0f;
        if (st.feedRetarget || ! food.active)
            return FeedStep::replan;
        if (in.signature != st.feedSignature && x < sprintSeconds (st))
        {
            if (! st.feedLoose && sprintBlocked (st, in, feedArcAt (st, x, st.scale)))
                return FeedStep::replan;
            st.feedSignature = in.signature;
        }
        return FeedStep::posed;
    }
    const float eatFor = std::max (1.0e-3f, critterTuning (in.kind).eatSeconds);
    if (st.feedRetarget || ! food.active)
    {
        poseEat (st, in, 1.0f, end - arrive, x);
        return FeedStep::replan;
    }
    if (x >= end)
    {
        poseEat (st, in, 1.0f, end - arrive, x);
        st.particleCount = 0;
        food.eaten = 1.0f;
        food.active = false;
        return FeedStep::finished;
    }
    const float e = std::clamp (static_cast<float> ((x - arrive) / static_cast<double> (eatFor)), 0.0f, 1.0f);
    food.eaten = e;
    poseEat (st, in, e, x - arrive, x);
    return FeedStep::posed;
}

/** The heading a sprint eases from: the moth's body axis (its bank less a quarter turn), a side
    view's mirror at rest, else its heading. */
float sprintStartHeading (const CritterState& st, CritterKind kind) noexcept
{
    const auto& pose = st.pose;
    if (kind == CritterKind::moth)
        return pose.bank - 0.25f * tau;
    if (sideMirrored (kind) && pose.rest > 0.5f)
        return pose.facing < 0.0f ? 0.5f * tau : 0.0f;
    return pose.heading;
}

/** Busy with food: true with the pose set; false once nothing is left (handed back to its stroll
    from exactly where it stands: the next roam sample starts there). */
bool feedLoop (CritterState& st, const CritterInput& in, float reach)
{
    for (int guard = 0; guard <= CritterState::maxFood; ++guard)
    {
        if (poseFeed (st, in) == FeedStep::posed)
        {
            st.lastT = in.t;
            return true;
        }
        // Eaten, moved or blocked: on to the nearest food from here
        const CordPoint at = st.pose.at;
        const float heading = sprintStartHeading (st, in.kind);
        st.feeding = st.feedRetarget = false;
        st.feedIndex = -1;
        if (! startFeed (st, in, at, heading))
            break;
        st.feedFromPlan = false;
    }
    st.feeding = st.feedRetarget = false;
    st.feedIndex = -1;
    const CordPoint ate = st.pose.at, home = clearOfBoxes (in.geo, ate, 1.0f);
    settleHome (st, in, reach, home, st.pose.heading);
    if (length (ate - home) > 0.01f)
    {
        // It ate behind a box: it glides out from there
        st.slip = { true, ate - home, {}, 0.0f, 0.0f };
        st.slip.spine.fill (ate - home);
    }
    st.lastT = in.t;
    return false;
}

//------------------------------------------------------------------------------
// Edits under way (a dragged box, its cables, new cords) and scrolling

int viewBottomStep (const CritterInput& in) noexcept { return static_cast<int> (std::floor ((in.view.y + in.view.height) / 32.0f)); }

/** p moved by the shortest way (at most 90 u) to where it is `clear` from every rect; false when
    there is no such place. */
bool makeWay (const std::vector<CordRect>& rects, CordPoint& p, float clear) noexcept
{
    const auto isClear = [&] (CordPoint q)
    {
        for (const auto& r : rects)
            if (contains (inflate (r, clear), q))
                return false;
        return true;
    };
    if (isClear (p))
        return true;
    float best = 90.0f;
    CordPoint to = p;
    for (const auto& r : rects)
    {
        const CordRect g = inflate (r, clear + 0.05f);
        for (const CordPoint q : { CordPoint { g.x, p.y }, CordPoint { g.x + g.width, p.y }, CordPoint { p.x, g.y }, CordPoint { p.x, g.y + g.height } })
            if (const float d = length (q - p); d < best && isClear (q))
            {
                best = d;
                to = q;
            }
    }
    const bool found = best < 90.0f;
    p = to;
    return found;
}

/** A calm minute from here, clear of the boxes; what that changes in the pose eases out (Slip).
    False when it is boxed in: it then needs another home. */
bool resettle (CritterState& st, const CritterInput& in, float reach, CordPoint from)
{
    if (! finite (from))
        return false;
    // With room to walk on from there if there is any
    const auto rects = obstaclesNear (in.geo, { from.x - 100.0f, from.y - 100.0f, 200.0f, 200.0f });
    if (! makeWay (rects, from, reach + 2.0f) && ! makeWay (rects, from, 1.0f))
        return false;
    const float heading = sideMirrored (in.kind) ? (st.pose.facing < 0.0f ? 0.5f * tau : 0.0f)
                        : in.kind == CritterKind::moth ? st.homeHeading : neutralHeading (in.kind, st.pose.heading);
    const double fade = st.fadeStart;
    settleHome (st, in, reach, from, heading);
    st.fadeStart = fade;
    st.resettled = true;
    return true;
}

/** The scene changed during a planned minute: what the plan still wanted to look at there and isn't
    there now is dropped. False when the animal is busy with such a thing. */
bool reviewPlan (CritterState& st, const CritterInput& in, double tm)
{
    auto& plan = st.plan;
    st.movedBoxes.clear();
    if (in.geo != nullptr)
        for (const auto& b : in.geo->boxes())
            if (finite (b.bounds) && std::none_of (st.planBoxes.begin(), st.planBoxes.end(), [&] (CordRect r) { return sameRect (r, b.bounds); }))
                st.movedBoxes.push_back (paddedBox (b.bounds));

    bool ok = true;
    int kept = 0;
    for (int i = 0; i < plan.inspectionCount; ++i)
    {
        const auto v = plan.inspections[static_cast<std::size_t> (i)];
        bool there = false;
        if (in.geo != nullptr && v.type == CritterAction::inspectBox)
            there = std::any_of (in.geo->boxes().begin(), in.geo->boxes().end(), [&] (const CordGeometry::Box& b) { return sameRect (b.bounds, v.box); });
        else if (in.geo != nullptr && v.cordIndex >= 0 && static_cast<std::size_t> (v.cordIndex) < in.geo->runs().size())
        {
            const auto s = in.geo->sampleAtDistance (v.cordIndex, v.cordDist);
            there = finite (s.position) && length (s.position - v.target) < 0.5f;
        }
        if (! there && tm >= v.t0 && tm <= v.t1)
            ok = false;
        if (there || tm >= v.t0)
            plan.inspections[static_cast<std::size_t> (kept++)] = v;
    }
    plan.inspectionCount = kept;

    // What a box sheds goes where the box goes, and leaves fall to the bottom of the view
    const bool scrolled = viewBottomStep (in) != st.planBottom;
    std::erase_if (plan.encounters, [&] (const CritterPlan::Encounter& e)
    {
        if (tm >= e.tb)
            return false;
        const bool there = in.ornaments && in.geo != nullptr && ! (scrolled && e.event.type == WorldEvent::Type::leaf)
                        && std::any_of (in.geo->boxes().begin(), in.geo->boxes().end(),
                                        [&] (const CordGeometry::Box& b) { return b.bounds.x == e.event.origin.x && b.bounds.y == e.event.origin.y; });
        if (there)
            return false;
        if (tm <= e.ta)
            return true;
        ok = false;
        return false;
    });
    return ok;
}

/** A moved box stands where the animal is or will be within a second. */
bool wayBlocked (const CritterState& st, double tm) noexcept
{
    for (int i = 0; i <= 8 && ! st.movedBoxes.empty(); ++i)
    {
        const CordPoint p = positionAt (st.plan, std::min (tm + 0.125 * static_cast<double> (i), static_cast<double> (minuteLength)));
        for (const auto& r : st.movedBoxes)
            if (contains (inflate (r, 0.5f), p))
                return true;
    }
    return false;
}

/** The ordinary minute: home, plan, stroll, encounters and inspections. */
void strollCritter (CritterState& st, const CritterInput& in, const EventSource& events, float reach)
{
    auto& pose = st.pose;
    const bool explorer = isExplorer (in.kind);
    const bool advancing = st.lastT >= 0.0 && in.t != st.lastT;
    if (in.t < st.fadeStart)
        st.fadeStart = -1.0e9;

    // The time in minutes, on the plan clock (the time shifted so a seeded, fed or resettled animal
    // starts a calm minute where it is); t = 0 is always the minute's start
    const bool live = in.t != 0.0;
    double clock = 0.0, intoMinute = 0.0;
    long long minute = 0;
    const auto readClock = [&]
    {
        clock = live ? planClock (st, in.t) : 0.0;
        minute = static_cast<long long> (std::floor (clock / static_cast<double> (minuteLength)));
        intoMinute = clock - static_cast<double> (minute) * static_cast<double> (minuteLength);
    };
    readClock();

    // A trek's minute is over: where it led is home now
    if (live && st.hasHome && st.planMinute != LLONG_MIN && minute != st.planMinute && st.plan.open)
    {
        st.cameFrom = st.home;
        st.home = st.plan.end;
        st.homeHeading = st.plan.endHeading;
        st.plan.open = false;
        settleRange (st, in, reach);
    }

    // Home: kept while it (or the animal) is in view and clear; else a new one, faded in if time runs.
    // Live, a box that comes near doesn't end it: the animal carries on, or makes way
    bool rehome = ! st.hasHome;
    if (st.hasHome && ! live && in.signature != st.homeSignature)
    {
        const auto rects = obstaclesNear (in.geo, { st.home.x - 4.0f, st.home.y - 4.0f, 8.0f, 8.0f });
        rehome = clearanceAt (st.home, rects, 100.0f) < reach + 2.0f;
    }
    if (st.hasHome && ! rehome)
    {
        const bool homeSeen = contains (in.view, st.home);
        const bool animalSeen = pose.visible && contains (inflate (in.view, reach), pose.at);
        rehome = ! homeSeen && ! animalSeen;
    }
    std::uint64_t scene = 1469598103934665603ull;
    for (const std::uint64_t v : { in.signature, static_cast<std::uint64_t> (in.ornaments ? 1 : 0), static_cast<std::uint64_t> (static_cast<std::int64_t> (viewBottomStep (in))) })
        scene = (scene ^ v) * 1099511628211ull;
    if (live && ! rehome)
    {
        if (minute == st.planMinute)
        {
            bool ok = true;
            if (scene != st.planScene)
                ok = reviewPlan (st, in, intoMinute);
            st.planScene = scene;
            if (! ok || wayBlocked (st, intoMinute))
                rehome = ! resettle (st, in, reach, pose.visible ? st.base : st.home);
        }
        else if (st.planMinute != LLONG_MIN && in.signature != st.homeSignature)
        {
            // A new minute starts from home: is that still free?
            if (clearanceAt (st.home, obstaclesNear (in.geo, { st.home.x, st.home.y, 0.0f, 0.0f }), 100.0f) < 1.0f)
                rehome = ! resettle (st, in, reach, st.home);
        }
        readClock();
    }
    if (rehome)
    {
        const bool had = st.hasHome;
        st.hasHome = false;
        if (! pickHome (st, in, reach))
        {
            pose.visible = false;
            st.lastT = in.t;
            st.homeSignature = in.signature;
            return;
        }
        st.fadeStart = had && advancing ? in.t : -1.0e9;
        st.koiBody.valid = false;
        st.planMinute = LLONG_MIN;
    }
    st.homeSignature = in.signature;
    st.lastT = in.t;

    // This minute's plan, kept through edits and scrolling (reviewed above) while time runs
    const double minuteStart = st.phaseOffset == 0.0 || in.t == 0.0 ? static_cast<double> (minute) * static_cast<double> (minuteLength) : in.t - intoMinute;
    std::uint64_t key = 1469598103934665603ull;
    for (const std::uint64_t v : { static_cast<std::uint64_t> (minute), static_cast<std::uint64_t> (st.serial), live ? 0 : scene })
        key = (key ^ v) * 1099511628211ull;
    if (minute != st.planMinute || key != st.planKey)
    {
        st.planMinute = minute;
        st.planKey = key;
        st.planScene = scene;
        st.planBottom = viewBottomStep (in);
        st.movedBoxes.clear();
        st.planBoxes.clear();
        if (in.geo != nullptr)
            for (const auto& b : in.geo->boxes())
                st.planBoxes.push_back (b.bounds);
        if (explorer)
            buildExplorerPlan (st, in, minute, minuteStart);
        else
            buildPlan (st, in, minute, minuteStart, events);
    }
    const auto& plan = st.plan;
    const double tm = std::clamp (intoMinute, 0.0, static_cast<double> (minuteLength));

    pose.visible = true;
    pose.scale = st.scale;
    pose.alpha = st.fadeStart > -1.0e8 ? smooth (0.0f, 0.8f, static_cast<float> (in.t - st.fadeStart)) : 1.0f;
    if (explorer)
    {
        poseExplorer (st, in, tm);
        return;
    }
    pose.at = positionAt (plan, tm);
    const double dt = 0.05;
    const double ta = tm >= dt ? tm - dt : tm, tb = tm >= dt ? tm : tm + dt;
    const CordPoint vel = (positionAt (plan, tb) - positionAt (plan, ta)) * static_cast<float> (1.0 / dt);
    pose.speed = finite (vel) ? length (vel) : 0.0f;
    pose.heading = pose.speed > 1.0f ? std::atan2 (vel.y, vel.x) : (plan.open && tm > 0.5 * restOut ? plan.endHeading : st.homeHeading);
    pose.rest = 1.0f - smooth (0.6f, 6.0f, pose.speed);
    pose.perched = false;
    pose.flick = 0.0f;
    const auto t = static_cast<float> (std::fmod (in.t, 3600.0));

    // Which way it faces: its latest clear sideways motion, easing through a turn
    const auto sideways = [&] (double at)
    {
        const double a0 = std::max (0.0, at - dt), a1 = a0 + dt;
        return (positionAt (plan, a1).x - positionAt (plan, a0).x) / static_cast<float> (dt);
    };
    float facing = std::cos (st.homeHeading) >= 0.0f ? 1.0f : -1.0f;
    double facingSince = 10.0;
    for (int k = 0; k < 40; ++k)
    {
        const double at = tm - 0.12 * static_cast<double> (k);
        if (at < 0.0)
            break;
        if (const float vx = sideways (at); std::abs (vx) > 3.0f)
        {
            facing = vx > 0.0f ? 1.0f : -1.0f;
            // When did it last face the other way?
            facingSince = 10.0;
            for (int j = 1; j <= 4; ++j)
                if (const float vb = sideways (at - 0.06 * static_cast<double> (j)); std::abs (vb) > 3.0f && (vb > 0.0f) != (facing > 0.0f))
                {
                    facingSince = tm - at + 0.06 * static_cast<double> (j) - 0.03;
                    break;
                }
            break;
        }
    }
    pose.facing = facing * (0.2f + 0.8f * smooth (0.0f, 0.18f, static_cast<float> (facingSince)));

    // How far it has gone this minute, for strides
    float odometer = pathArcAt (plan, tm);
    for (const auto& e : plan.encounters)
    {
        if (tm <= e.ta)
            continue;
        const float d = length (encounterTarget (e, e.tc, plan.start) - basePos (plan, e.ta));
        odometer += d * (smooth (static_cast<float> (e.ta), static_cast<float> (e.tc), static_cast<float> (tm))
                         + smooth (static_cast<float> (e.tl), static_cast<float> (e.tb), static_cast<float> (tm)));
    }
    pose.stride = odometer / 8.0f;
    const float moving = 1.0f - pose.rest;

    switch (in.kind)
    {
        case CritterKind::squirrel:
        {
            pose.bob = -1.1f * std::abs (std::sin (0.5f * tau * pose.stride)) * moving;
            pose.tail = 9.0f * degrees * std::sin (tau * (pose.stride - 0.25f)) * moving + pose.rest * 3.0f * degrees * std::sin (tau * t / 3.0f);
            for (const auto& e : plan.encounters)
            {
                const auto age = static_cast<float> (tm - e.tc);
                if (age < 0.0f || age > 0.6f)
                    continue;
                if (age < 0.38f)
                    pose.flick = 28.0f * degrees * bump (age / 0.38f);
                // Six gold sparks from the nose
                const CordPoint nose = encounterTarget (e, e.tc, plan.start) - e.offset;
                const float v = age / 0.55f;
                if (v >= 1.0f)
                    continue;
                for (int k = 0; k < 6; ++k)
                {
                    const float a = tau * static_cast<float> (k) / 6.0f + e.event.site.seed * tau;
                    addParticle (st, nose + CordPoint { std::cos (a), std::sin (a) } * (7.0f * v), k % 2 == 0 ? 0.55f : 0.9f, bump (v), a, static_cast<std::uint8_t> (k % 2));
                }
            }
            break;
        }
        case CritterKind::moth:
        {
            const float flap = 0.5f + 0.5f * std::cos (tau * 3.0f * t), flapHind = 0.5f + 0.5f * std::cos (tau * (3.0f * t - 0.10f));
            const float breathe = 0.02f * std::sin (tau * t / 2.4f);
            pose.fore = 0.94f + breathe + (0.48f + 0.52f * flap - 0.94f - breathe) * moving;
            pose.hind = 0.94f + breathe + (0.48f + 0.52f * flapHind - 0.94f - breathe) * moving;
            pose.bank = std::clamp (vel.x / 26.0f, -1.0f, 1.0f) * 22.0f * degrees * moving;
            for (const auto& e : plan.encounters)
            {
                if (! e.circle && tm >= e.tc && tm <= e.tl)
                {
                    // Perched: wings slowly folding, then opening for takeoff
                    const float hold = static_cast<float> (e.tl - e.tc), x = static_cast<float> (tm - e.tc);
                    const float fold = 0.94f - 0.26f * smooth (0.0f, 0.5f * hold, x) + 0.26f * smooth (hold - 0.25f, hold, x);
                    pose.perched = true;
                    pose.fore = fold + 0.03f * std::sin (tau * t / 1.2f);
                    pose.hind = fold + 0.03f * std::sin (tau * (t / 1.2f - 0.1f));
                    pose.bank = 0.0f;
                }
                if (e.circle)
                    continue;
                for (int k = 0; k < 5; ++k)
                {
                    const double te = e.tl + 0.08 * static_cast<double> (k);
                    const auto age = static_cast<float> (tm - te);
                    if (age < 0.0f || age >= 0.65f)
                        continue;
                    const float v = age / 0.65f;
                    addParticle (st, positionAt (plan, te) + CordPoint { 0.0f, -4.0f * v }, 0.6f, (1.0f - v) * smooth (0.0f, 0.08f, age), 0.0f, static_cast<std::uint8_t> (k % 2));
                }
            }
            break;
        }
        case CritterKind::koi:
        {
            pose.wave = 0.42f + 0.58f * moving;
            pose.fin = 13.0f * degrees * std::sin (tau * t / 0.5f);
            pose.sweep = 18.0f * degrees * std::sin (tau * (t / 0.8f - 18.0f / 19.0f - 0.1f)) * (0.5f + 0.5f * moving);
            const float settle = smooth (static_cast<float> (restOut) - 0.8f, static_cast<float> (restOut) + 0.8f, static_cast<float> (tm));
            // An inspection's to and fro carries the body along without turning it: it noses up to a
            // box, or lies along a cable, whichever way is nearer
            const auto* seen = inspectionAt (plan, tm);
            float along = plan.open && tm > 0.5 * restOut ? plan.endHeading : st.homeHeading;
            if (seen != nullptr)
            {
                along = angleOf (seen->type == CritterAction::inspectBox ? seen->tangent * -1.0f : seen->tangent);
                if (seen->type == CritterAction::inspectCable && std::abs (turnTo (st.koiBody.angle[0], along)) > 0.25f * tau)
                    along += 0.5f * tau;
            }
            const CordPoint sway = inspectOffset (plan, tm);
            koiSpine (st, tm, 0.0, st.scale, [&plan, sway] (double at) { return positionAt (plan, at) - inspectOffset (plan, at) + sway; },
                      seen != nullptr ? 1.0f : settle, along, pose.wave * 1.55f, t / 0.8f);
            pose.heading = std::atan2 (pose.spine[0].y - pose.spine[1].y, pose.spine[0].x - pose.spine[1].x);
            for (const auto& e : plan.encounters)
            {
                const int count = e.event.site.seed > 0.5f ? 3 : 2;
                const float radii[] { 0.58f, 0.86f, 1.08f };
                for (int k = 0; k < count; ++k)
                {
                    const double te = e.tc + 0.11 * static_cast<double> (k);
                    const auto age = static_cast<float> (tm - te);
                    if (age < 0.0f || age >= 1.2f)
                        continue;
                    const float v = age / 1.2f;
                    const CordPoint from = positionAt (plan, te);
                    const float side = (k % 2 == 0 ? 1.0f : -1.0f) * 1.5f * std::sin (0.5f * tau * v);
                    addParticle (st, from + CordPoint { side, -12.0f * v }, radii[k], (1.0f - smooth (0.55f, 1.0f, v)) * smooth (0.0f, 0.06f, age), 0.0f, 0);
                }
            }
            break;
        }
        case CritterKind::jellyfish:
        case CritterKind::guineaPig:
        case CritterKind::inchworm:
        case CritterKind::scoutRobot:
        case CritterKind::cyberLadybug:
        case CritterKind::surveyDrone: break;  // posed by poseExplorer
    }
    orientForInspection (st, in, tm);
    finishInspection (st, in, tm);
}

/** The stroll as drawn: a resettled animal eases from where it was to where it is now. */
void roamCritter (CritterState& st, const CritterInput& in, const EventSource& events, float reach)
{
    auto& pose = st.pose;
    auto& slip = st.slip;
    const auto before = pose;
    const double elapsed = st.lastT >= 0.0 ? wrapDelta (st.lastT, in.t) : 0.0;
    st.resettled = false;
    strollCritter (st, in, events, reach);
    st.base = pose.at;
    if (in.t == 0.0 || ! pose.visible || ! before.visible || st.fadeStart == in.t)
    {
        slip = {};
        return;
    }
    if (st.resettled)
    {
        slip.active = true;
        slip.at = before.at - pose.at;
        for (std::size_t i = 0; i < slip.spine.size(); ++i)
            slip.spine[i] = before.spine[i] - pose.spine[i];
        slip.heading = sideMirrored (in.kind) ? 0.0f : turnTo (pose.heading, before.heading);
        slip.bank = turnTo (pose.bank, before.bank);
    }
    if (! slip.active)
        return;
    float left = 1.0f;
    if (! st.resettled)
    {
        // Within about half a second, no faster than a hurried 240 u/s
        const auto dt = static_cast<float> (std::clamp (elapsed, 0.0, 1.0));
        left = std::max (std::exp (-dt / 0.2f), 1.0f - 240.0f * dt / std::max (1.0f, length (slip.at)));
    }
    slip.at = slip.at * left;
    slip.heading *= left;
    slip.bank *= left;
    float size = length (slip.at) + std::abs (slip.heading) + std::abs (slip.bank);
    for (auto& s : slip.spine)
    {
        s = s * left;
        size += length (s);
    }
    if (! (size > 0.02f))  // done (or not finite)
    {
        slip = {};
        return;
    }
    pose.at = pose.at + slip.at;
    for (std::size_t i = 0; i < slip.spine.size(); ++i)
        pose.spine[i] = pose.spine[i] + slip.spine[i];
    pose.heading += slip.heading;
    pose.lookAngle += slip.heading;
    pose.bank += slip.bank;
}

} // namespace

CritterTuning critterTuning (CritterKind k) noexcept
{
    // dash, d, P, eat s, bites, burst, trail interval, trail life, box d, cable d
    switch (k)
    {
        case CritterKind::moth: return { 1.85f, 7.0f, 0.16f, 2.55f, 3, 4, 0.04f, 0.38f, 16.0f, 14.0f };
        case CritterKind::koi: return { 1.55f, 3.0f, 0.32f, 2.25f, 3, 3, 0.06f, 0.48f, 15.0f, 13.0f };
        case CritterKind::jellyfish: return { 1.80f, 13.0f, 0.48f, 2.60f, 3, 4, 0.07f, 0.56f, 19.0f, 15.0f };
        case CritterKind::guineaPig: return { 1.60f, 12.0f, 0.19f, 2.30f, 7, 3, 0.06f, 0.33f, 18.0f, 11.0f };
        case CritterKind::inchworm: return { 1.75f, 12.0f, 0.21f, 2.50f, 4, 3, 0.05f, 0.34f, 15.0f, 10.0f };
        case CritterKind::scoutRobot: return { 1.55f, 14.0f, 0.16f, 2.40f, 3, 4, 0.045f, 0.27f, 20.0f, 16.0f };
        case CritterKind::cyberLadybug: return { 1.65f, 11.0f, 0.13f, 2.20f, 5, 4, 0.045f, 0.36f, 14.0f, 12.0f };
        case CritterKind::surveyDrone: return { 1.90f, 14.0f, 0.25f, 2.45f, 3, 5, 0.035f, 0.28f, 21.0f, 15.0f };
        case CritterKind::squirrel: break;
    }
    return { 1.55f, 11.0f, 0.17f, 2.40f, 6, 3, 0.055f, 0.32f, 16.0f, 12.0f };
}

float critterReach (CritterKind k, float scale) noexcept { return traitsOf (k).reach * scale; }

void updateCritter (CritterState& st, const CritterInput& inRaw, const EventSource& events)
{
    CritterInput in = inRaw;
    if (! std::isfinite (in.t))
        in.t = 0.0;
    if (in.t == 0.0 && st.lastT > 3590.0)
        in.t = 1.0e-6;  // the clock came round while it lives on: not the resting picture
    auto& pose = st.pose;
    st.now = in.t;
    st.particleCount = 0;
    resetTransient (pose);
    const bool explorer = isExplorer (in.kind);
    const auto tr = traitsOf (in.kind);
    if (! finite (in.view) || in.view.width <= 1.0f || in.view.height <= 1.0f || ! std::isfinite (in.zoom) || in.zoom <= 0.0f)
    {
        pose.visible = false;
        return;
    }
    const auto id = std::string (nameOf (in.kind));
    st.scale = (tr.sizeLo + (tr.sizeHi - tr.sizeLo) * hashUnit (id, { 3 })) / tr.nominal;
    const float reach = critterReach (in.kind, st.scale);
    if (in.t == 0.0)
    {
        // The resting composition (Reduce Motion, previews, snapshots): no food, no action. Seeded,
        // it rests where it was handed over; else explorers rest apart from the live state
        if (st.hasSeed)
            restAt (st, in, clearOfBoxes (in.geo, st.seedPos, 1.0f), neutralHeading (in.kind, st.seedHeading));
        else if (explorer)
            stillExplorer (st, in, reach);
        else
            roamCritter (st, in, events, reach);
        return;
    }

    if (st.hasSeed)
        consumeSeed (st, in, reach);
    settleFoods (st, in);
    // Food preempts everything
    if (st.feeding)
    {
        st.slip = {};
        if (feedLoop (st, in, reach))
            return;
    }
    roamCritter (st, in, events, reach);
    if (! pose.visible && anyFood (st))
    {
        // No room to live in this view, but there is food in it: it comes out beside that
        const auto food = std::find_if (st.foods.begin(), st.foods.end(), [&] (const auto& f) { return f.active && contains (in.view, f.at); });
        if (food != st.foods.end())
        {
            const float side = food->at.x > in.view.x + 0.5f * in.view.width ? -1.0f : 1.0f;
            settleHome (st, in, reach, clearOfBoxes (in.geo, food->at + CordPoint { side * 2.5f * reach, 0.0f }, 1.0f), neutralHeading (in.kind, side > 0.0f ? 0.5f * tau : 0.0f));
            st.fadeStart = in.t;
            roamCritter (st, in, events, reach);
        }
    }
    if (! st.feeding && pose.visible && anyFood (st))
    {
        // From exactly where its stroll has it now
        const double clock = planClock (st, in.t);
        const double planTm = std::clamp (clock - std::floor (clock / static_cast<double> (minuteLength)) * static_cast<double> (minuteLength), 0.0,
                                          static_cast<double> (minuteLength));
        if (startFeed (st, in, pose.at, sprintStartHeading (st, in.kind)))
        {
            st.feedFromPlan = in.kind == CritterKind::koi;
            st.feedPlanTm = planTm;
            st.slip = {};
            if (! feedLoop (st, in, reach))
                roamCritter (st, in, events, reach);
        }
    }
}

void seedCritter (CritterState& st, CordPoint pos, float heading) noexcept
{
    if (! finite (pos))
        return;
    st.hasSeed = true;
    st.seedPos = pos;
    st.seedHeading = std::isfinite (heading) ? heading : 0.0f;
    st.feeding = st.feedRetarget = false;
    st.feedIndex = -1;
}

bool dropCritterFood (CritterState& st, CordPoint pos, double timeSeconds) noexcept
{
    if (! finite (pos) || std::isnan (timeSeconds))
        return false;
    int slot = -1;
    for (int i = 0; i < CritterState::maxFood && slot < 0; ++i)
        if (! st.foods[static_cast<std::size_t> (i)].active)
            slot = i;
    if (slot < 0)
    {
        // All taken: the oldest drop gives way
        double oldest = -1.0;
        for (int i = 0; i < CritterState::maxFood; ++i)
        {
            const auto& f = st.foods[static_cast<std::size_t> (i)];
            const double age = f.dropTime < 0.0 || timeSeconds < 0.0 ? 1.0e6 : wrapDelta (f.dropTime, timeSeconds);
            if (age > oldest)
            {
                oldest = age;
                slot = i;
            }
        }
    }
    if (slot == st.feedIndex && st.feeding)
        st.feedRetarget = true;  // what it was after is gone: it re-plans from where it is
    auto& f = st.foods[static_cast<std::size_t> (slot)];
    f.active = true;
    f.at = pos;
    f.dropTime = timeSeconds;
    f.eaten = 0.0f;
    f.settled = false;
    return true;
}

float foodAge (const CritterState::FoodItem& f, double timeSeconds) noexcept
{
    if (f.dropTime < 0.0 || ! std::isfinite (timeSeconds))
        return 1.0e3f;
    return static_cast<float> (std::max (0.0, wrapDelta (f.dropTime, timeSeconds)));
}

CordPoint foodCentre (const CritterState& st, CritterKind kind, int index, float motion) noexcept
{
    if (index < 0 || index >= CritterState::maxFood)
        return {};
    const float m = std::clamp (std::isfinite (motion) ? motion : 1.0f, 0.0f, 1.0f);
    return foodCentreAt (st, kind, index, st.foods[static_cast<std::size_t> (index)].eaten, m);
}

CordPoint stepCriticallyDamped (CordPoint current, CordPoint target, CordPoint& vel, float omega, float dt) noexcept
{
    if (! finite (current) || ! finite (target))
    {
        vel = {};
        return finite (current) ? current : target;
    }
    if (! finite (vel))
        vel = {};
    if (! (dt > 0.0f) || ! std::isfinite (dt) || ! (omega > 0.0f) || ! std::isfinite (omega))
        return current;
    const CordPoint e = current - target;
    const float ex = std::exp (-omega * dt);
    const CordPoint tmp = vel + e * omega;
    const CordPoint newE = (e + tmp * dt) * ex;
    vel = (vel - tmp * (omega * dt)) * ex;
    return target + newE;
}

} // namespace tubarig::ecology
