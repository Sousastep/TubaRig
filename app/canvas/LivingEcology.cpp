// SPDX-License-Identifier: GPL-2.0-or-later
#include "app/canvas/LivingEcology.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <numeric>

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
            const auto p = CordGeometry::port ({ box.id, local, box.numInputs, box.numOutputs }, k, input);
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
};

Traits traitsOf (CritterKind k) noexcept
{
    switch (k)
    {
        case CritterKind::moth: return { 14.0f, 26.0f, 26.0f, 8.0f, 18.0f, 22.0f, 20.0f, 11.5f };
        case CritterKind::koi: return { 12.0f, 22.0f, 42.0f, 0.0f, 20.0f, 26.0f, 24.0f, 14.0f };
        case CritterKind::squirrel: break;
    }
    return { 18.0f, 32.0f, 46.0f, 7.4f, 16.0f, 20.0f, 19.0f, 12.5f };
}

const char* nameOf (CritterKind k) noexcept
{
    switch (k)
    {
        case CritterKind::moth: return "luna-moth";
        case CritterKind::koi: return "koi";
        case CritterKind::squirrel: break;
    }
    return "squirrel";
}

constexpr float minuteLength = 60.0f;
constexpr double restIn = 1.0, restOut = 59.0;

/** The boxes near a region, each with room for a key cap on its left. */
std::vector<CordRect> obstaclesNear (const CordGeometry* geo, CordRect region)
{
    std::vector<CordRect> out;
    if (geo == nullptr)
        return out;
    for (const auto& b : geo->boxes())
    {
        if (! finite (b.bounds))
            continue;
        const CordRect r { b.bounds.x - 18.0f, b.bounds.y - 4.0f, b.bounds.width + 22.0f, b.bounds.height + 8.0f };
        if (rectsOverlap (r, inflate (region, 40.0f)))
            out.push_back (r);
    }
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

CordPoint basePos (const CritterPlan& plan, double tm) noexcept { return pathAt (plan, pathArcAt (plan, tm)); }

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

/** A dense closed Catmull-Rom through the control points, the home tangent fixed to `heading`, each
    span checked against the boxes (a span that strays is drawn straight; its chord was checked). */
void sampleLoop (CritterPlan& plan, const std::vector<CordPoint>& ctrl, float heading, const std::vector<CordRect>& rects, float pad,
                 std::vector<float>& ctrlArc)
{
    const std::size_t n = ctrl.size();
    plan.path.clear();
    plan.arc.clear();
    ctrlArc.assign (n + 1, 0.0f);
    if (n < 2)
    {
        plan.path.push_back (ctrl.empty() ? CordPoint {} : ctrl.front());
        plan.arc.push_back (0.0f);
        plan.length = 0.0f;
        return;
    }
    std::vector<CordPoint> m (n);
    for (std::size_t i = 0; i < n; ++i)
        m[i] = (ctrl[(i + 1) % n] - ctrl[(i + n - 1) % n]) * 0.5f;
    {
        const float k = 0.5f * (length (ctrl[1] - ctrl[0]) + length (ctrl[0] - ctrl[n - 1]));
        m[0] = CordPoint { std::cos (heading), std::sin (heading) } * k;
    }
    plan.path.push_back (ctrl[0]);
    plan.arc.push_back (0.0f);
    for (std::size_t i = 0; i < n; ++i)
    {
        const auto a = ctrl[i], b = ctrl[(i + 1) % n];
        const RouteCurve curve { a, a + m[i] * (1.0f / 3.0f), b - m[(i + 1) % n] * (1.0f / 3.0f), b };
        const float chord = length (b - a);
        const int steps = std::clamp (static_cast<int> (chord / 3.0f), 4, 48);
        bool clear = true;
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
                     CordPoint from, float h0, float h1, float h2, std::vector<CordPoint>& ctrl, std::vector<bool>& pause)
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
        if (! ok || pts.size() < 3 || ! segmentClear (from, pts.front(), rects, 0.8f * reach))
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

void buildPlan (CritterState& st, const CritterInput& in, long long minute, const EventSource& events)
{
    auto& plan = st.plan;
    plan = {};
    plan.start = static_cast<double> (minute) * static_cast<double> (minuteLength);
    const auto tr = traitsOf (in.kind);
    const float reach = critterReach (in.kind, st.scale);
    const auto id = std::string (nameOf (in.kind));
    const int mi = static_cast<int> (minute % 1000000);
    const auto h = [&] (int a) { return hashUnit (id, { mi, st.serial, a }); };
    const CordRect region { st.home.x - st.roam - 40.0f, st.home.y - st.roam - 40.0f, 2.0f * st.roam + 80.0f, 2.0f * st.roam + 80.0f };
    // Everything it may reach on a swoop or a dash, not only the region it strolls in
    const float far = 2.4f * st.roam + 60.0f;
    const auto rects = obstaclesNear (in.geo, { st.home.x - far, st.home.y - far, 2.0f * far, 2.0f * far });

    // 5-8 waypoints round home, each through clear space, one stretch along a cable
    std::vector<CordPoint> ctrl { st.home };
    std::vector<bool> pause { false };
    const int W = 5 + std::min (3, static_cast<int> (h (0) * 4.0f));
    const float theta0 = tau * h (1);
    const int cableAt = 1 + std::min (W - 1, static_cast<int> (h (2) * static_cast<float> (W)));
    bool cableDone = h (3) > 0.6f;
    CordPoint prev = st.home;
    std::vector<CordRect> nearby;
    if (in.geo != nullptr)
        for (const auto& b : in.geo->boxes())
            if (finite (b.bounds) && rectDistance (st.home, b.bounds) < 1.4f * st.roam)
                nearby.push_back (b.bounds);
    const int visitA = 1 + std::min (W - 1, static_cast<int> (h (8) * static_cast<float> (W))), visitB = h (9) < 0.5f ? 1 + (visitA + W / 2) % W : -1;
    for (int k = 1; k <= W; ++k)
    {
        if (! cableDone && k == cableAt)
        {
            cableDone = true;
            if (appendCableLeg (in, st, rects, tr, reach, prev, h (4), h (5), h (6), ctrl, pause))
            {
                prev = ctrl.back();
                continue;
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
        bool found = false;
        CordPoint best {};
        for (int ring = 0; ring <= 3 && ! found; ++ring)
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
                    if (clearanceAt (p, rects, 100.0f) < reach + 2.0f || ! segmentClear (prev, p, rects, 0.8f * reach))
                        continue;
                    bestD = d;
                    best = p;
                    found = true;
                }
        }
        if (found)
        {
            ctrl.push_back (best);
            pause.push_back (true);
            prev = best;
        }
    }
    while (ctrl.size() > 1 && ! segmentClear (ctrl.back(), st.home, rects, 0.8f * reach))
    {
        ctrl.pop_back();
        pause.pop_back();
    }
    if (ctrl.size() > 1)
        pause.back() = true;

    std::vector<float> ctrlArc;
    sampleLoop (plan, ctrl, st.homeHeading, rects, 0.7f * reach, ctrlArc);

    // The timeline: rest a second at each end, legs at a steady pace, the rest as pauses
    if (ctrl.size() > 1)
    {
        std::vector<float> stops { 0.0f };
        for (std::size_t i = 1; i < ctrl.size(); ++i)
            if (pause[i])
                stops.push_back (ctrlArc[i]);
        stops.push_back (plan.length);
        const std::size_t legs = stops.size() - 1;
        constexpr double ramp = 0.35;
        double v = static_cast<double> (tr.lo + (tr.hi - tr.lo) * h (7));
        const double budget = restOut - restIn;
        double travel = static_cast<double> (plan.length) / v + ramp * static_cast<double> (legs);
        if (travel > budget - 0.4 * static_cast<double> (legs - 1))
        {
            v = std::min (static_cast<double> (tr.hi) * 1.15, static_cast<double> (plan.length) / std::max (1.0, budget - ramp * static_cast<double> (legs) - 0.4 * static_cast<double> (legs - 1)));
            travel = static_cast<double> (plan.length) / v + ramp * static_cast<double> (legs);
        }
        const double spare = std::max (0.0, budget - travel);
        std::vector<double> weights (legs > 1 ? legs - 1 : 0);
        double wsum = 0.0;
        for (std::size_t k = 0; k < weights.size(); ++k)
            wsum += (weights[k] = 0.6 + 0.8 * static_cast<double> (h (40 + static_cast<int> (k))));
        double t = restIn;
        for (std::size_t j = 0; j < legs; ++j)
        {
            if (j > 0 && wsum > 0.0)
                t += spare * weights[j - 1] / wsum;
            const double T = static_cast<double> (stops[j + 1] - stops[j]) / v + ramp;
            plan.legs.push_back ({ t, t + T, stops[j], stops[j + 1] });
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
    }

    // Encounters with what the world sheds, 4-8 s apart, never in the rests at home
    if (! in.ornaments || ! events)
        return;
    std::vector<WorldEvent> found;
    events (plan.start, plan.start + static_cast<double> (minuteLength), region, found);
    double free = restIn + 0.5;
    int index = 0;
    const double longest = in.kind == CritterKind::moth ? 12.0 : 6.0;  // the longest swoop or dash to a target
    for (const auto& ev : found)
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
        if (e.tb > restOut - 0.5)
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
    for (int gy = y0; gy <= y1; ++gy)
        for (int gx = x0; gx <= x1; ++gx)
        {
            const CordPoint p { static_cast<float> (gx) * step, static_cast<float> (gy) * step };
            const float c = clearanceAt (p, rects, 96.0f);
            if (c < reach + 2.0f)
                continue;
            const float score = std::min (c, 80.0f) + (c >= 24.0f ? 20.0f : 0.0f) + (contains (central, p) ? 45.0f : 0.0f) + 6.0f * hashUnit (id, { gx, gy });
            if (score > best)
            {
                best = score;
                home = p;
                bestClear = c;
            }
        }
    if (best < 0.0f)
        return false;
    st.home = home;
    st.hasHome = true;
    ++st.serial;
    const float hh = hashUnit (id, { static_cast<int> (std::floor (home.x / 16.0f)), static_cast<int> (std::floor (home.y / 16.0f)), 1 });
    st.homeHeading = in.kind == CritterKind::koi ? tau * hh : (in.kind == CritterKind::moth ? -0.25f * tau + (hh - 0.5f) : (hh < 0.5f ? 0.0f : 0.5f * tau));
    st.area = inflate (v, -(reach + 2.0f));
    st.roam = std::clamp (0.3f * std::min (v.width, v.height), 80.0f, 220.0f);
    st.roam = std::min (st.roam, std::max (60.0f, 3.0f * bestClear));
    return true;
}

/** A spine nose first at the koi's stations (scaled), by arc length along where the nose has been. */
void koiSpine (CritterState& st, double tm, float scale, const CritterPlan& plan, float restStraight)
{
    auto& pose = st.pose;
    std::array<CordPoint, 64> trail {};
    std::array<float, 64> arc {};
    std::size_t n = 0;
    trail[n] = positionAt (plan, tm);
    arc[n++] = 0.0f;
    const float need = koiStations.back() * scale + 1.0f;
    for (int k = 1; k < 120 && n < trail.size(); ++k)
    {
        const double t = tm - static_cast<double> (k) / 30.0;
        if (t < 0.0)
            break;
        const auto p = positionAt (plan, t);
        const float d = length (p - trail[n - 1]);
        if (d < 0.6f * scale)
            continue;  // never pile samples up at a stop
        trail[n] = p;
        arc[n] = arc[n - 1] + d;
        ++n;
        if (arc[n - 1] >= need)
            break;
    }
    // Rest: straight back along the way it faces, or along its home heading
    CordPoint back = n >= 2 ? normalised (trail[n - 1] - trail[n - 2]) : CordPoint { -std::cos (st.homeHeading), -std::sin (st.homeHeading) };
    const CordPoint straightBack { -std::cos (st.homeHeading), -std::sin (st.homeHeading) };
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

    // The swimming wave across the spine, then bends limited so the flanks never cross
    const float t = static_cast<float> (std::fmod (st.lastT, 3600.0));
    std::array<CordPoint, 8> waved {};
    for (std::size_t i = 0; i < spine.size(); ++i)
    {
        const std::size_t a = i == 0 ? 0 : i - 1, b = i + 1 < spine.size() ? i + 1 : i;
        const auto dir = normalised (spine[a] - spine[b], { std::cos (st.homeHeading), std::sin (st.homeHeading) });
        const CordPoint normal { -dir.y, dir.x };
        const float s = koiStations[i];
        const float off = pose.wave * 1.55f * (s / 18.0f) * (s / 18.0f) * std::sin (tau * (t / 0.8f - s / 19.0f));
        waved[i] = spine[i] + normal * (off * scale);
    }
    pose.spine[0] = waved[0];
    CordPoint dir = normalised (waved[0] - waved[1], { std::cos (st.homeHeading), std::sin (st.homeHeading) });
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
} // namespace

float critterReach (CritterKind k, float scale) noexcept { return traitsOf (k).reach * scale; }

void updateCritter (CritterState& st, const CritterInput& inRaw, const EventSource& events)
{
    CritterInput in = inRaw;
    if (! std::isfinite (in.t))
        in.t = 0.0;
    auto& pose = st.pose;
    st.particleCount = 0;
    const auto tr = traitsOf (in.kind);
    if (! finite (in.view) || in.view.width <= 1.0f || in.view.height <= 1.0f || ! std::isfinite (in.zoom) || in.zoom <= 0.0f)
    {
        pose.visible = false;
        return;
    }
    const auto id = std::string (nameOf (in.kind));
    st.scale = (tr.sizeLo + (tr.sizeHi - tr.sizeLo) * hashUnit (id, { 3 })) / tr.nominal;
    const float reach = critterReach (in.kind, st.scale);
    const bool advancing = st.lastT >= 0.0 && in.t != st.lastT;
    if (in.t < st.fadeStart)
        st.fadeStart = -1.0e9;

    // Home: kept while it (or the animal) is in view and clear; else a new one, faded in if time runs
    bool rehome = ! st.hasHome;
    if (st.hasHome && in.signature != st.homeSignature)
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
        st.planMinute = LLONG_MIN;
    }
    st.homeSignature = in.signature;
    st.lastT = in.t;

    // This minute's plan
    const auto minute = static_cast<long long> (std::floor (in.t / static_cast<double> (minuteLength)));
    std::uint64_t key = 1469598103934665603ull;
    for (const std::uint64_t v : { static_cast<std::uint64_t> (minute), static_cast<std::uint64_t> (st.serial), in.signature, static_cast<std::uint64_t> (in.ornaments ? 1 : 0),
                                   static_cast<std::uint64_t> (static_cast<std::int64_t> (std::floor ((in.view.y + in.view.height) / 32.0f))) })
        key = (key ^ v) * 1099511628211ull;
    if (minute != st.planMinute || key != st.planKey)
    {
        st.planMinute = minute;
        st.planKey = key;
        buildPlan (st, in, minute, events);
    }
    const auto& plan = st.plan;
    const double tm = std::clamp (in.t - plan.start, 0.0, static_cast<double> (minuteLength));

    pose.visible = true;
    pose.scale = st.scale;
    pose.alpha = st.fadeStart > -1.0e8 ? smooth (0.0f, 0.8f, static_cast<float> (in.t - st.fadeStart)) : 1.0f;
    pose.at = positionAt (plan, tm);
    const double dt = 0.05;
    const double ta = tm >= dt ? tm - dt : tm, tb = tm >= dt ? tm : tm + dt;
    const CordPoint vel = (positionAt (plan, tb) - positionAt (plan, ta)) * static_cast<float> (1.0 / dt);
    pose.speed = finite (vel) ? length (vel) : 0.0f;
    pose.heading = pose.speed > 1.0f ? std::atan2 (vel.y, vel.x) : st.homeHeading;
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
            koiSpine (st, tm, st.scale, plan, settle);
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
    }
}

} // namespace tubarig::ecology
