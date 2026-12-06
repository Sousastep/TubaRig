// SPDX-License-Identifier: GPL-2.0-or-later
#include "ReverbVariants.h"

#include <algorithm>
#include <cmath>

namespace tubarig
{

namespace
{
constexpr auto lin = SmoothMode::linear;
constexpr auto mul = SmoothMode::multiplicative;
constexpr double pi = 3.141592653589793;
constexpr double ln1000 = 6.907755278982137;  // ln (10^3): a gain of -60 dB

int pow2AtLeast (int n)
{
    int p = 1;
    while (p < n)
        p <<= 1;
    return p;
}

double rtGain (double seconds, double rt60) { return std::exp (-ln1000 * seconds / rt60); }

void widen (double& l, double& r, double w) noexcept
{
    const double mid = 0.5 * (l + r), side = 0.5 * (l - r) * w;
    l = mid + side;
    r = mid - side;
}

void setCommon (std::vector<ParamSpec>& c, int index, float min, float max, float def)
{
    c[static_cast<std::size_t> (index)].min = min;
    c[static_cast<std::size_t> (index)].max = max;
    c[static_cast<std::size_t> (index)].def = def;
}

void setDefault (std::vector<ParamSpec>& c, int index, float def) { c[static_cast<std::size_t> (index)].def = def; }

ParamSpec lowcutSpec (float max, float def)
{
    return { "lowcut_hz", "Low cut", 20.0f, max, def, Taper::logarithmic, "Hz", mul, 20.0f, "hp" };
}
} // namespace

namespace rvb
{
void Ring::allocate (int minLen)
{
    b.assign (static_cast<std::size_t> (pow2AtLeast (minLen)), 0.0f);
    mask = static_cast<int> (b.size()) - 1;
}

double Ring::cubic (int w, double d) const noexcept
{
    const double p = static_cast<double> (w) - d;
    const double fl = std::floor (p);
    const int i = static_cast<int> (fl);
    const double a = p - fl;
    const double pw = get (i - 1), x = get (i), y = get (i + 1), z = get (i + 2);
    const double f0 = z - y - pw + x, f1 = pw - x - f0, f2 = y - pw;
    return ((f0 * a + f1) * a + f2) * a + x;
}

double Ring::linear (int w, double d) const noexcept
{
    const double p = static_cast<double> (w) - d;
    const double fl = std::floor (p);
    const int i = static_cast<int> (fl);
    const double x = get (i);
    return x + (p - fl) * (get (i + 1) - x);
}

void Glide::setTime (double sr, double seconds) noexcept { a = 1.0 - std::exp (-1.0 / (seconds * sr)); }

double LowCut2::run (double x, double r) noexcept
{
    const double a = x - x1 + r * y1;
    x1 = x;
    y1 = a;
    const double y = a - x2 + r * y2;
    x2 = a;
    y2 = y;
    return y;
}
} // namespace rvb

//==============================================================================
// Spring
ParamSpec SpringReverb::decaySpec() const
{
    return { "decay_s", "Decay", 0.4f, 8.0f, 2.5f, Taper::logarithmic, "s", lin, 20.0f, "decay" };
}

void SpringReverb::adjustCommon (std::vector<ParamSpec>& c) const
{
    setCommon (c, dampHz, 800.0f, 12000.0f, 3500.0f);
    setDefault (c, predelayMs, 10.0f);
    setDefault (c, width, 70.0f);
}

std::vector<ParamSpec> SpringReverb::variantParams() const
{
    return {
        { "spring_ms", "Spring", 15.0f, 90.0f, 45.0f, Taper::linear, "ms", lin, 20.0f, "" },  // the spring's mass glides it
        { "disperse", "Dispersion", 0.0f, 100.0f, 60.0f, Taper::linear, "%", lin, 20.0f, "" },
        { "elastic", "Elastic", 0.0f, 100.0f, 60.0f, Taper::linear, "%", lin, 20.0f, "" },
        { "whack", "Whack", 0.0f, 100.0f, 35.0f, Taper::linear, "%", lin, 20.0f, "" },
    };
}

void SpringReverb::prepareCore (double sampleRate)
{
    sr = sampleRate;
    for (auto& c : ch)
        c.buf.allocate (static_cast<int> (0.103 * 1.037 * sr) + 16);
    dispSm.setTime (sr, 0.02);
    dampSm.setTime (sr, 0.02);
    cosWc = std::cos (2.0 * pi * 1000.0 / sr);
}

void SpringReverb::resetCore() noexcept
{
    for (std::size_t k = 0; k < 2; ++k)
    {
        auto& c = ch[k];
        c.buf.clear();
        c.apX.fill (0.0);
        c.apY.fill (0.0);
        c.lp = c.dcX = c.dcY = c.nPrev = 0.0;
        c.seed = k == 0 ? 0x1234567u : 0x7654321u;
    }
    wIdx = 0;
    springVel = whackEnv = 0.0;
    started = false;
}

void SpringReverb::updateCore() noexcept
{
    tgtMs = std::clamp (static_cast<double> (getParam (springMs)), 15.0, 90.0);
    dispT = std::clamp (static_cast<double> (getParam (disperse)) * 0.01, 0.0, 1.0);
    dampT = std::clamp (static_cast<double> (getParam (dampHz)), 200.0, sr * 0.45);
    decay = std::clamp (static_cast<double> (getParam (decayS)), 0.4, 8.0);
    el = std::clamp (static_cast<double> (getParam (elastic)) * 0.01, 0.0, 1.0);
    whackAmt = std::clamp (static_cast<double> (getParam (whack)) * 0.01, 0.0, 1.0);
    wid = std::clamp (static_cast<double> (getParam (width)) * 0.01, 0.0, 1.0);
}

double SpringReverb::noise (Chan& c) noexcept
{
    c.seed = c.seed * 1664525u + 1013904223u;
    return static_cast<double> (c.seed >> 8) * (2.0 / 16777216.0) - 1.0;
}

void SpringReverb::processCore (const float* inL, const float* inR, float* outL, float* outR, int n) noexcept
{
    const double tgtSamps = tgtMs * 0.001 * sr;
    if (! started)
    {
        started = true;
        springPos = tgtSamps;
        springVel = 0.0;
        prevTgtMs = tgtMs;
        dispSm.v = dispT;
        dampSm.v = dampT;
    }
    const double stopLo = 0.009 * sr, stopHi = 0.103 * sr;
    const double whDecay = std::exp (-1.0 / (0.03 * sr));
    const double dcPole = 1.0 - 2.0 * pi * 20.0 / sr;
    const double maxD = static_cast<double> (ch[1].buf.mask) - 8.0;
    const double f0 = 60.0 * std::exp (-3.2189 * el);  // 60 Hz .. 2.4 Hz
    const double w0 = std::min (2.0 * pi * f0 / sr, 0.5), zeta = 1.0 - 0.8 * el;

    for (int i = 0; i < n; ++i)
    {
        const double disp = dispSm.next (dispT), damp = dampSm.next (dampT);

        // The spring body: a damped mass pulled toward Spring (Elastic 0 = an instant jump);
        // the delay's velocity is a Doppler bend on every echo, capped so it never reverses
        if (el < 0.001)
        {
            springPos = tgtSamps;
            springVel = 0.0;
        }
        else
        {
            springVel = std::clamp (springVel + w0 * w0 * (tgtSamps - springPos) - 2.0 * zeta * w0 * springVel, -0.8, 0.8);
            springPos += springVel;
        }
        if (springPos < stopLo)
        {
            springPos = stopLo;
            springVel = std::max (springVel, 0.0);
        }
        if (springPos > stopHi)
        {
            springPos = stopHi;
            springVel = std::min (springVel, 0.0);
        }

        // Whack: a knob jump adds a ~30 ms burst, the spring's speed a rattle
        const double dTgt = tgtMs - prevTgtMs;
        prevTgtMs = tgtMs;
        whackEnv = std::min (whackEnv * whDecay + std::min (std::abs (dTgt) * 0.05, 1.0) * whackAmt, 1.0);
        const double exc = whackEnv + std::abs (springVel) * 0.5 * whackAmt;

        const double gLoop = std::clamp (rtGain (springPos / sr, decay), 0.0, 0.995);
        const double dampC = 1.0 - std::exp (-2.0 * pi * damp / sr);
        // Negative allpass coefficient: longest group delay at DC, the downward chirp
        const double gd = -0.85 * std::pow (std::max (disp, 0.0), 0.85);
        const double gdEff = std::clamp (gd * (1.0 + 0.5 * std::clamp (springVel, -0.8, 0.8)), -0.9, 0.0);
        const double loopComp = 12.0 * (1.0 - gd * gd) / (1.0 + 2.0 * gd * cosWc + gd * gd);
        const double dBase = springPos - loopComp;
        const double norm = std::sqrt (std::max (1.0 - gLoop * gLoop, 0.0001)) * std::pow (decay / 2.5, 0.15);

        double wet[2];
        const double in[2] = { static_cast<double> (inL[i]), static_cast<double> (inR[i]) };
        for (std::size_t k = 0; k < 2; ++k)
        {
            auto& c = ch[k];
            const double dly = std::clamp (k == 0 ? dBase : dBase * 1.037, 8.0, maxD);
            const double tap = c.buf.cubic (wIdx, dly);
            c.lp += dampC * (tap - c.lp);
            const double hp = c.lp - c.dcX + dcPole * c.dcY;
            c.dcX = c.lp;
            c.dcY = hp;
            const double rec = std::tanh (hp * 0.7) / 0.7;
            const double nz = noise (c);
            const double clang = (nz - c.nPrev) * exc * 0.25;
            c.nPrev = nz;

            double x = in[k] + rec * gLoop + clang;
            for (std::size_t s = 0; s < 12; ++s)
            {
                const double v = gdEff * (x - c.apY[s]) + c.apX[s];
                c.apX[s] = x;
                c.apY[s] = v;
                x = v;
            }
            c.buf.at (wIdx) = static_cast<float> (x);
            wet[k] = tap * norm;
        }
        ++wIdx;
        widen (wet[0], wet[1], wid);
        outL[i] = static_cast<float> (wet[0]);
        outR[i] = static_cast<float> (wet[1]);
    }
}

//==============================================================================
// Room
namespace
{
int lineIdx (int k, int j) { return k * 5 + (j > k ? j - 1 : j); }

double dist (double ax, double ay, double az, double bx, double by, double bz)
{
    return std::sqrt ((ax - bx) * (ax - bx) + (ay - by) * (ay - by) + (az - bz) * (az - bz));
}

// Sabine for the shoebox (length lx, width 0.8 lx, height 0.45 lx): T60 = 0.161 V / (S alpha)
constexpr double sabineK = 0.161 * 0.36 / 3.22;
} // namespace

ParamSpec RoomReverb::decaySpec() const
{
    return { "decay_s", "Decay", 0.1f, 4.0f, 0.35f, Taper::logarithmic, "s", lin, 20.0f, "decay" };
}

void RoomReverb::adjustCommon (std::vector<ParamSpec>& c) const
{
    setDefault (c, dampHz, 5000.0f);
    setDefault (c, predelayMs, 0.0f);
    setDefault (c, width, 80.0f);
}

std::vector<ParamSpec> RoomReverb::variantParams() const
{
    return {
        { "room_m", "Room", 2.0f, 30.0f, 6.0f, Taper::logarithmic, "m", lin, 20.0f, "size" },  // glided by the geometry
        { "source_pos", "Distance", 10.0f, 90.0f, 50.0f, Taper::linear, "%", lin, 20.0f, "" },
        lowcutSpec (600.0f, 120.0f),
    };
}

double RoomReverb::absorbFor (double room, double t60) noexcept
{
    return std::clamp (sabineK * room / t60, 0.05, 0.9);
}

float RoomReverb::tailEstimateSeconds() const
{
    const double room = std::clamp (static_cast<double> (getParam (roomM)), 2.0, 30.0);
    const double t = std::clamp (static_cast<double> (getParam (decayS)), 0.1, 4.0);
    return static_cast<float> (sabineK * room / absorbFor (room, t));  // what the clamped absorption gives
}

void RoomReverb::prepareCore (double sampleRate)
{
    sr = sampleRate;
    lineLen = pow2AtLeast (static_cast<int> (0.125 * sr) + 8);
    lineMask = lineLen - 1;
    lines.assign (static_cast<std::size_t> (48 * lineLen), 0.0f);
}

void RoomReverb::resetCore() noexcept
{
    std::fill (lines.begin(), lines.end(), 0.0f);
    inc.fill (0.0);
    wallLp.fill (0.0);
    cut = {};
    wIdx = ctr = 0;
    started = false;
}

void RoomReverb::updateCore() noexcept
{
    roomT = std::clamp (static_cast<double> (getParam (roomM)), 2.0, 30.0);
    posT = std::clamp (static_cast<double> (getParam (sourcePos)) * 0.01, 0.1, 0.9);
    widT = std::clamp (static_cast<double> (getParam (width)) * 0.01, 0.0, 1.0);
    decay = std::clamp (static_cast<double> (getParam (decayS)), 0.1, 4.0);
    wallHz = std::clamp (static_cast<double> (getParam (dampHz)), 100.0, sr * 0.45);
    lowcut = std::clamp (static_cast<double> (getParam (lowcutHz)), 10.0, sr * 0.45);
}

// Geometry -> delay lengths and gains (DAFx-24 §2.3.1-2.3.3)
void RoomReverb::geometry() noexcept
{
    const double lx = roomS, ly = 0.8 * lx, lz = 0.45 * lx;
    const double rx = 0.5 * lx, ry = 0.3 * ly, rz = 0.4 * lz;
    const double sx = 0.6 * lx, sy = ry + posS * 0.65 * ly, sz = 0.45 * lz;
    const double k343 = sr / 343.0, maxD = static_cast<double> (lineLen) - 4.0;
    const std::size_t one = 1;

    // Node k: the first-order reflection point on wall k (x0, xL, y0, yL, z0, zL)
    for (std::size_t k = 0; k < 6; ++k)
    {
        const std::size_t ax = k >> 1;
        const double w = (k & one) == one ? (ax == 0 ? lx : ax == 1 ? ly : lz) : 0.0;
        double ix = sx, iy = sy, iz = sz, t = 0.0;
        if (ax == 0)
        {
            ix = 2.0 * w - sx;
            t = (w - rx) / (ix - rx);
        }
        else if (ax == 1)
        {
            iy = 2.0 * w - sy;
            t = (w - ry) / (iy - ry);
        }
        else
        {
            iz = 2.0 * w - sz;
            t = (w - rz) / (iz - rz);
        }
        nx[k] = rx + t * (ix - rx);
        ny[k] = ry + t * (iy - ry);
        nz[k] = rz + t * (iz - rz);
    }

    const double half = 0.5 * widS * std::min (2.5, 0.4 * lx);  // two receivers spaced along x
    for (std::size_t k = 0; k < 6; ++k)
    {
        const double dS = std::max (dist (sx, sy, sz, nx[k], ny[k], nz[k]), 0.1);
        del[30 + k] = std::clamp (dS * k343, 2.0, maxD);
        gS[k] = 1.0 / dS;
        for (std::size_t j = 0; j < 6; ++j)
            if (j != k)
                del[static_cast<std::size_t> (lineIdx (static_cast<int> (k), static_cast<int> (j)))]
                    = std::clamp (dist (nx[k], ny[k], nz[k], nx[j], ny[j], nz[j]) * k343, 2.0, maxD);
        for (std::size_t m = 0; m < 2; ++m)
        {
            const double mx = m == 0 ? rx - half : rx + half;
            const double dR = dist (mx, ry, rz, nx[k], ny[k], nz[k]);
            del[36 + m * 6 + k] = std::clamp (dR * k343, 2.0, maxD);
            gR[m * 6 + k] = 1.0 / (1.0 + dR / dS);
        }
    }
    beta = std::sqrt (1.0 - absorbFor (roomS, decS));
}

double RoomReverb::read (int line, double d) const noexcept
{
    const double p = static_cast<double> (wIdx) - d;
    const double fl = std::floor (p);
    const int i = static_cast<int> (fl);
    const float* l = lines.data() + line * lineLen;
    const double x = static_cast<double> (l[i & lineMask]);
    return x + (p - fl) * (static_cast<double> (l[(i + 1) & lineMask]) - x);
}

void RoomReverb::processCore (const float* inL, const float* inR, float* outL, float* outR, int n) noexcept
{
    const double smC = 1.0 - std::exp (-32.0 / (0.15 * sr));
    if (! started)
    {
        started = true;
        roomS = roomT;
        posS = posT;
        widS = widT;
        decS = decay;
        geometry();
    }
    const double cutR = std::exp (-2.0 * pi * lowcut / sr);
    const double wallC = 1.0 - std::exp (-2.0 * pi * wallHz / sr);

    for (int i = 0; i < n; ++i)
    {
        if (++ctr >= 32)
        {
            ctr = 0;
            roomS += smC * (roomT - roomS);
            posS += smC * (posT - posS);
            widS += smC * (widT - widS);
            decS += smC * (decay - decS);
            geometry();
        }

        const double x = cut.run (0.5 * (static_cast<double> (inL[i]) + static_cast<double> (inR[i])), cutR);

        // Read every line before writing any; the wall filter commutes with the scattering
        for (std::size_t k = 0; k < 30; ++k)
        {
            wallLp[k] += wallC * (read (static_cast<int> (k), del[k]) - wallLp[k]);
            inc[k] = wallLp[k];
        }
        for (std::size_t k = 0; k < 6; ++k)
            srcIn[k] = read (static_cast<int> (30 + k), del[30 + k]);
        double l = 0.0, r = 0.0;
        for (std::size_t k = 0; k < 6; ++k)
        {
            l += read (static_cast<int> (36 + k), del[36 + k]);
            r += read (static_cast<int> (42 + k), del[42 + k]);
        }

        // Scattering at each wall node: p- = beta A p+, A = (2/K) 1 1^T - I
        const int w = wIdx & lineMask;
        for (int k = 0; k < 6; ++k)
        {
            const auto uk = static_cast<std::size_t> (k);
            const double halfSrc = 0.5 * srcIn[uk];
            double sum = 0.0;
            for (int j = 0; j < 6; ++j)
                if (j != k)
                    sum += inc[static_cast<std::size_t> (lineIdx (j, k))] + halfSrc;
            double pe = 0.0;
            for (int j = 0; j < 6; ++j)
                if (j != k)
                {
                    const double pm = beta * (0.4 * sum - (inc[static_cast<std::size_t> (lineIdx (j, k))] + halfSrc));
                    pe += pm;
                    lines[static_cast<std::size_t> (lineIdx (k, j) * lineLen + w)] = static_cast<float> (pm);
                }
            lines[static_cast<std::size_t> ((36 + k) * lineLen + w)] = static_cast<float> (0.4 * pe * gR[uk]);
            lines[static_cast<std::size_t> ((42 + k) * lineLen + w)] = static_cast<float> (0.4 * pe * gR[6 + uk]);
            lines[static_cast<std::size_t> ((30 + k) * lineLen + w)] = static_cast<float> (x * gS[uk]);
        }
        ++wIdx;
        outL[i] = static_cast<float> (1.5 * l);
        outR[i] = static_cast<float> (1.5 * r);
    }
}

//==============================================================================
// Velvet
ParamSpec VelvetReverb::decaySpec() const
{
    return { "decay_s", "Decay", 0.2f, 10.0f, 2.0f, Taper::logarithmic, "s", lin, 20.0f, "decay" };
}

void VelvetReverb::adjustCommon (std::vector<ParamSpec>& c) const
{
    setDefault (c, dampHz, 5000.0f);
    setDefault (c, predelayMs, 10.0f);
}

std::vector<ParamSpec> VelvetReverb::variantParams() const
{
    return {
        { "grain_hz", "Grain", 40.0f, 1200.0f, 400.0f, Taper::logarithmic, "/s", mul, 20.0f, "" },
        lowcutSpec (600.0f, 150.0f),
    };
}

void VelvetReverb::prepareCore (double sampleRate)
{
    sr = sampleRate;
    const double lens[4] = { 0.0971, 0.1129, 0.1277, 0.1399 };
    for (std::size_t b = 0; b < 4; ++b)
    {
        loopLen[b] = std::max (16, static_cast<int> (std::floor (lens[b] * sr)));
        loop[b].allocate (loopLen[b] + 1);
        grp[b].allocate (loopLen[b] + 1);
    }
    builtGrain = -1.0;
}

void VelvetReverb::resetCore() noexcept
{
    raw.fill (0.0f);
    for (std::size_t b = 0; b < 4; ++b)
    {
        loop[b].clear();
        grp[b].clear();
    }
    grpSum.fill (0.0);
    loopLp.fill (0.0);
    cut = {};
    rawIdx = gIdx = 0;
}

// DAFx-22 Paper 28 Eq. 1: pulse m inside grid cell m, signed, with a random width group
void VelvetReverb::build() noexcept
{
    for (std::size_t b = 0; b < 4; ++b)
    {
        const int lenS = loopLen[b];
        const int k = std::clamp (static_cast<int> (std::floor (grain * 0.25 * lenS / sr + 0.5)), 1, 32);
        tapCount[b] = k;
        double rng = 1234.0 + 7919.0 * static_cast<double> (b);
        const auto next = [&rng]
        {
            rng = std::fmod (rng * 16807.0, 2147483647.0);
            return rng / 2147483647.0;
        };
        const double td = static_cast<double> (lenS) / k, amp = 1.0 / std::sqrt (static_cast<double> (k));
        for (std::size_t m = 0; m < static_cast<std::size_t> (k); ++m)
        {
            const double r = next();
            tapPos[b][m] = std::clamp (static_cast<int> (std::floor (static_cast<double> (m) * td + r * (td - 1.0) + 0.5)), 0, lenS - 1);
            tapGain[b][m] = next() < 0.5 ? -amp : amp;
            tapGrp[b][m] = std::clamp (static_cast<int> (std::floor (next() * 4.0)), 0, 3);
        }
    }
    builtGrain = grain;
}

void VelvetReverb::updateCore() noexcept
{
    grain = std::clamp (static_cast<double> (getParam (grainHz)), 40.0, 1200.0);
    if (std::abs (grain - builtGrain) > 0.5)
        build();
    decay = std::clamp (static_cast<double> (getParam (decayS)), 0.2, 10.0);
    damp = std::clamp (static_cast<double> (getParam (dampHz)), 200.0, sr * 0.45);
    lowcut = std::clamp (static_cast<double> (getParam (lowcutHz)), 10.0, sr * 0.45);
    wid = std::clamp (static_cast<double> (getParam (width)) * 0.01, 0.0, 1.0);

    // A boxcar of width w has its -3 dB point near 0.443 sr / w: four widths up to the damping
    const double wMax = std::clamp (0.443 * sr / damp, 1.0, 120.0);
    for (std::size_t j = 0; j < 4; ++j)
    {
        grpW[j] = std::clamp (static_cast<int> (std::floor (wMax * static_cast<double> (j + 1) * 0.25 + 0.5)), 1, 120);
        grpAw[j] = std::pow (0.999, static_cast<double> (grpW[j]));
    }
    double gSum = 0.0;
    for (std::size_t b = 0; b < 4; ++b)
    {
        loopG[b] = rtGain (loopLen[b] / sr, decay);
        gSum += loopG[b];
    }
    const double gMean = 0.25 * gSum;
    norm = 1.4 * std::sqrt (std::max (1.0 - gMean * gMean, 0.0001));
    lpC = 1.0 - std::exp (-2.0 * pi * damp / sr);
    cutR = std::exp (-2.0 * pi * lowcut / sr);
}

void VelvetReverb::processCore (const float* inL, const float* inR, float* outL, float* outR, int n) noexcept
{
    constexpr double leak = 0.999;
    for (int i = 0; i < n; ++i)
    {
        const double hb = cut.run (0.5 * (static_cast<double> (inL[i]) + static_cast<double> (inR[i])), cutR);

        // Dark velvet noise: four pulse widths as leaky running sums
        raw[static_cast<std::size_t> (rawIdx)] = static_cast<float> (hb);
        for (std::size_t j = 0; j < 4; ++j)
        {
            const double old = static_cast<double> (raw[static_cast<std::size_t> ((rawIdx - grpW[j]) & 255)]);
            grpSum[j] = leak * grpSum[j] + hb - grpAw[j] * old;
            grp[j].at (gIdx) = static_cast<float> (grpSum[j] * (1.0 - leak) / (1.0 - grpAw[j]));
        }
        rawIdx = (rawIdx + 1) & 255;

        // Four EVN branches, each recirculating through its loss filter
        double br[4];
        for (std::size_t b = 0; b < 4; ++b)
        {
            double fir = 0.0;
            for (std::size_t m = 0; m < static_cast<std::size_t> (tapCount[b]); ++m)
                fir += tapGain[b][m] * grp[static_cast<std::size_t> (tapGrp[b][m])].get (gIdx - tapPos[b][m]);
            const double back = loop[b].get (gIdx - loopLen[b]);
            loopLp[b] += lpC * (back - loopLp[b]);
            br[b] = fir + loopG[b] * loopLp[b];
            loop[b].at (gIdx) = static_cast<float> (br[b]);
        }
        ++gIdx;

        // Orthogonal sign mixing (§3.3): two decorrelated outputs
        double l = 0.5 * (br[0] + br[1] - br[2] + br[3]) * norm;
        double r = 0.5 * (br[0] - br[1] + br[2] + br[3]) * norm;
        widen (l, r, wid);
        outL[i] = static_cast<float> (l);
        outR[i] = static_cast<float> (r);
    }
}

//==============================================================================
// Cloud
namespace
{
constexpr double cloudMs[16] = { 29.7, 37.1, 41.3, 43.7, 47.9, 53.3, 59.1, 61.7, 67.3, 71.9, 73.7, 79.1, 83.9, 89.3, 97.1, 101.3 };
}

ParamSpec CloudReverb::decaySpec() const
{
    return { "decay_s", "Decay", 1.0f, 60.0f, 12.0f, Taper::logarithmic, "s", lin, 20.0f, "decay" };
}

void CloudReverb::adjustCommon (std::vector<ParamSpec>& c) const
{
    setDefault (c, predelayMs, 40.0f);
}

std::vector<ParamSpec> CloudReverb::variantParams() const
{
    return {
        { "freeze", "Freeze", 0.0f, 1.0f, 0.0f, Taper::toggle, "", lin, 20.0f, "freeze" },
        { "swirl_hz", "Swirl rate", 0.01f, 5.0f, 0.3f, Taper::logarithmic, "Hz", mul, 20.0f, "" },
        { "swirl", "Swirl", 0.0f, 100.0f, 50.0f, Taper::linear, "%", lin, 20.0f, "" },
        lowcutSpec (600.0f, 120.0f),
        { "size", "Size", 0.5f, 2.0f, 1.0f, Taper::linear, "x", lin, 20.0f, "" },  // glided 50 ms
    };
}

float CloudReverb::tailEstimateSeconds() const
{
    return getParam (freeze) >= 0.5f ? 12.0f : std::min (getParam (decayS), 12.0f);
}

void CloudReverb::prepareCore (double sampleRate)
{
    sr = sampleRate;
    for (auto& l : lines)
        l.allocate (static_cast<int> (0.1013 * 2.0 * sr) + 8);
    sizeSm.setTime (sr, 0.05);
    frzSm.setTime (sr, 0.05);
}

void CloudReverb::resetCore() noexcept
{
    for (auto& l : lines)
        l.clear();
    lp.fill (0.0);
    cutL = cutR = {};
    wIdx = 0;
    modPh = 0.0;
    sizeSm.v = sizeT;
    frzSm.v = frzT;
}

void CloudReverb::updateCore() noexcept
{
    decay = std::clamp (static_cast<double> (getParam (decayS)), 1.0, 60.0);
    damp = std::clamp (static_cast<double> (getParam (dampHz)), 100.0, sr * 0.45);
    lowcut = std::clamp (static_cast<double> (getParam (lowcutHz)), 10.0, sr * 0.45);
    rate = std::clamp (static_cast<double> (getParam (swirlHz)), 0.01, 5.0);
    depth = std::clamp (static_cast<double> (getParam (swirl)) * 0.01, 0.0, 1.0);
    sizeT = std::clamp (static_cast<double> (getParam (size)), 0.5, 2.0);
    frzT = getParam (freeze) >= 0.5f ? 1.0 : 0.0;
    wid = std::clamp (static_cast<double> (getParam (width)) * 0.01, 0.0, 1.0);
}

void CloudReverb::processCore (const float* inL, const float* inR, float* outL, float* outR, int n) noexcept
{
    const double cutC = std::exp (-2.0 * pi * lowcut / sr);
    const double lpC = 1.0 - std::exp (-2.0 * pi * damp / sr);
    const double maxLen = static_cast<double> (lines[0].mask) - 4.0;

    // Loop gains for this block's size (the size glides slowly), and the level they imply
    std::array<double, 16> g {};
    double gSum = 0.0;
    for (std::size_t k = 0; k < 16; ++k)
    {
        g[k] = rtGain (cloudMs[k] * 0.001 * sizeSm.v, decay);
        gSum += g[k];
    }
    const double gMean = gSum / 16.0;
    const double norm = 0.8 * std::sqrt (std::max (1.0 - gMean * gMean, 0.0001));  // from the decay, so freezing keeps the level
    const double swing = depth * 0.7853982;

    for (int i = 0; i < n; ++i)
    {
        const double sz = sizeSm.next (sizeT), frz = frzSm.next (frzT);
        const double xl = cutL.run (static_cast<double> (inL[i]), cutC);
        const double xr = cutR.run (static_cast<double> (inR[i]), cutC);

        // Read, damp, decay (freeze: the lowpass opens to a wire, the gain goes to exactly 1)
        const double lpE = lpC + (1.0 - lpC) * frz;
        for (std::size_t k = 0; k < 16; ++k)
        {
            const double lenS = std::clamp (cloudMs[k] * 0.001 * sz * sr, 4.0, maxLen);
            rd[k] = lines[k].linear (wIdx, lenS);
            lp[k] += lpE * (rd[k] - lp[k]);
            vec[k] = lp[k] * (g[k] + (1.0 - g[k]) * frz);
        }

        // Kronecker feedback matrix: four rotation kernels, each swung by its own LFO phase
        modPh += rate / sr;
        modPh -= std::floor (modPh);
        for (std::size_t k = 0; k < 4; ++k)
        {
            const double th = 0.7853982 + swing * std::sin (2.0 * pi * modPh + 1.5707963 * static_cast<double> (k));
            const double c = std::cos (th), s = std::sin (th);
            const std::size_t bit = std::size_t (1) << k;
            for (std::size_t a = 0; a < 16; ++a)
                if ((a & bit) == 0)
                {
                    const std::size_t b = a | bit;
                    const double va = vec[a], vb = vec[b];
                    vec[a] = c * va + s * vb;
                    vec[b] = c * vb - s * va;
                }
        }

        // Inject (muted while frozen); even lines left, odd right, alternating signs out
        const double inG = 0.35 * (1.0 - frz);
        double l = 0.0, r = 0.0;
        for (std::size_t k = 0; k < 16; ++k)
        {
            const double sgnIn = (k & 2) != 0 ? -1.0 : 1.0;
            lines[k].at (wIdx) = static_cast<float> (vec[k] + inG * sgnIn * ((k & 1) != 0 ? xr : xl));
            const double sgnOut = (k & 4) != 0 ? -rd[k] : rd[k];
            ((k & 1) == 0 ? l : r) += sgnOut;
        }
        ++wIdx;
        l *= norm;
        r *= norm;
        widen (l, r, wid);
        outL[i] = static_cast<float> (l);
        outR[i] = static_cast<float> (r);
    }
}

//==============================================================================
// Dark hall
namespace
{
constexpr double hallRatio[4] = { 1.0, 1.31, 1.71, 2.13 };
constexpr int diffLens[2][4] = { { 142, 107, 379, 277 }, { 152, 115, 406, 297 } };  // at 29.761 kHz
constexpr double diffG[4] = { 0.75, 0.75, 0.625, 0.625 };

// One-pole lowpass coefficient whose gain at the damping frequency is exp (-kLoss len)
double dampCoef (double len, double cosW, double kLoss)
{
    const double m2 = std::exp (-2.0 * kLoss * len);
    const double a = (1.0 - m2 * cosW) / std::max (1.0 - m2, 1.0e-12);
    return a - std::sqrt (std::max (a * a - 1.0, 0.0));
}

// Same for the scaled DC blocker (1 + R) / 2 (1 - z^-1) / (1 - R z^-1)
double cutCoef (double len, double cosW, double kLoss)
{
    const double m2 = std::exp (-2.0 * kLoss * len);
    const double q = 0.5 * (1.0 - cosW);
    const double bq = (m2 * cosW + q) / std::max (m2 - q, 1.0e-12);
    return bq - std::sqrt (std::max (bq * bq - 1.0, 0.0));
}
} // namespace

ParamSpec DarkHallReverb::decaySpec() const
{
    return { "decay_s", "Decay", 1.0f, 20.0f, 6.0f, Taper::logarithmic, "s", lin, 20.0f, "decay" };
}

void DarkHallReverb::adjustCommon (std::vector<ParamSpec>& c) const
{
    setCommon (c, dampHz, 250.0f, 8000.0f, 1500.0f);
    setDefault (c, predelayMs, 30.0f);
}

std::vector<ParamSpec> DarkHallReverb::variantParams() const
{
    return {
        { "size_ms", "Size", 15.0f, 120.0f, 45.0f, Taper::linear, "ms", lin, 20.0f, "" },  // glided 100 ms
        lowcutSpec (500.0f, 80.0f),
        { "motion", "Motion", 0.0f, 100.0f, 30.0f, Taper::linear, "%", lin, 20.0f, "" },
    };
}

void DarkHallReverb::prepareCore (double sampleRate)
{
    sr = sampleRate;
    for (auto& l : lines)
        l.allocate (static_cast<int> (2.13 * 0.120 * sr) + 16);
    const double dsr = sr / 29761.0;
    for (std::size_t c = 0; c < 2; ++c)
        for (std::size_t s = 0; s < 4; ++s)
        {
            diffLen[c][s] = std::max (1, static_cast<int> (std::floor (diffLens[c][s] * dsr)));
            diff[c][s].allocate (diffLen[c][s] + 1);
        }
    sizeSm.setTime (sr, 0.1);
}

void DarkHallReverb::resetCore() noexcept
{
    for (auto& l : lines)
        l.clear();
    for (auto& c : diff)
        for (auto& d : c)
            d.clear();
    lp.fill (0.0);
    hx.fill (0.0);
    hy.fill (0.0);
    for (auto& c : icx)
        c.fill (0.0);
    for (auto& c : icy)
        c.fill (0.0);
    wIdx = dIdx = ctr = 0;
    modPh = 0.0;
    sizeSm.v = sizeT;
}

void DarkHallReverb::updateCore() noexcept
{
    sizeT = std::clamp (static_cast<double> (getParam (sizeMs)), 15.0, 120.0);
    decay = std::clamp (static_cast<double> (getParam (decayS)), 1.0, 20.0);
    damp = std::clamp (static_cast<double> (getParam (dampHz)), 50.0, sr * 0.45);
    lowcut = std::clamp (static_cast<double> (getParam (lowcutHz)), 10.0, sr * 0.45);
    mot = std::clamp (static_cast<double> (getParam (motion)) * 0.01, 0.0, 1.0);
    wid = std::clamp (static_cast<double> (getParam (width)) * 0.01, 0.0, 1.0);
}

void DarkHallReverb::processCore (const float* inL, const float* inR, float* outL, float* outR, int n) noexcept
{
    const double inCutC = std::exp (-2.0 * pi * lowcut / sr);
    const double dampCos = std::cos (2.0 * pi * damp / sr), cutCos = std::cos (2.0 * pi * lowcut / sr);
    const double kLoss = 5.181 / sr;  // an extra 45 dB per second at damp_hz and lowcut_hz
    const double modAmt = mot * 6.0, ms45 = 0.045 * sr;
    const double maxLen = static_cast<double> (lines[0].mask) - 4.0;

    for (int i = 0; i < n; ++i)
    {
        const double base = std::clamp (sizeSm.next (sizeT) * 0.001 * sr, 8.0, 15000.0);

        // Input diffusion (Dattorro's series allpasses) then a 12 dB/oct low cut, per side
        double xin[2] = { static_cast<double> (inL[i]), static_cast<double> (inR[i]) };
        for (std::size_t c = 0; c < 2; ++c)
        {
            double x = xin[c];
            for (std::size_t s = 0; s < 4; ++s)
            {
                const double z = diff[c][s].get (dIdx - diffLen[c][s]);
                const double a = z - diffG[s] * x;
                diff[c][s].at (dIdx) = static_cast<float> (x + diffG[s] * a);
                x = a;
            }
            for (std::size_t s = 0; s < 2; ++s)
            {
                const double h = inCutC * (icy[c][s] + x - icx[c][s]);
                icx[c][s] = x;
                icy[c][s] = h;
                x = h;
            }
            xin[c] = x;
        }
        ++dIdx;

        modPh += 0.37 / sr;
        modPh -= std::floor (modPh);
        std::array<double, 4> len {}, y {};
        for (std::size_t k = 0; k < 4; ++k)
        {
            len[k] = std::clamp (base * hallRatio[k] + modAmt * std::sin (2.0 * pi * modPh + 1.5707963 * static_cast<double> (k)), 8.0, maxLen);
            y[k] = lines[k].cubic (wIdx, len[k]);
        }

        // Loss filters (per second, not per pass) and per-line decay gains, every 32 samples
        if (ctr-- <= 0)
        {
            ctr = 31;
            for (std::size_t k = 0; k < 4; ++k)
            {
                b[k] = dampCoef (len[k], dampCos, kLoss);
                r[k] = cutCoef (len[k], cutCos, kLoss);
            }
        }
        std::array<double, 4> h {}, f {};
        double gSum = 0.0;
        for (std::size_t k = 0; k < 4; ++k)
        {
            lp[k] += (1.0 - b[k]) * (y[k] - lp[k]);
            h[k] = 0.5 * (1.0 + r[k]) * (lp[k] - hx[k]) + r[k] * hy[k];
            hx[k] = lp[k];
            hy[k] = h[k];
            const double g = std::clamp (rtGain (len[k] / sr, decay), 0.0, 0.9995);
            gSum += g;
            f[k] = h[k] * g;
        }

        // Unitary mixing (Hadamard / 2), inject, advance
        lines[0].at (wIdx) = static_cast<float> (0.5 * (f[0] + f[1] + f[2] + f[3]) + 0.5 * xin[0]);
        lines[1].at (wIdx) = static_cast<float> (0.5 * (f[0] - f[1] + f[2] - f[3]) + 0.5 * xin[1]);
        lines[2].at (wIdx) = static_cast<float> (0.5 * (f[0] + f[1] - f[2] - f[3]) + 0.5 * xin[0]);
        lines[3].at (wIdx) = static_cast<float> (0.5 * (f[0] - f[1] - f[2] + f[3]) + 0.5 * xin[1]);
        ++wIdx;

        // Two disjoint tap pairs after the loop filters; level from the mean loop gain
        const double gMean = 0.25 * gSum;
        const double normTrim = std::pow (decay / 6.0, 0.25) * std::pow (base / ms45, 0.12);
        const double norm = 2.35 * std::sqrt (std::max (1.0 - gMean * gMean, 0.0001)) * normTrim;
        double l = 0.7071068 * (h[0] + h[3]) * norm, rr = 0.7071068 * (h[1] + h[2]) * norm;
        widen (l, rr, wid);
        outL[i] = static_cast<float> (l);
        outR[i] = static_cast<float> (rr);
    }
}

//==============================================================================
// Coupled rooms
namespace
{
constexpr double smallS[4] = { 0.0113, 0.0137, 0.0171, 0.0199 };
constexpr double bigS[4] = { 0.0613, 0.0737, 0.0887, 0.1031 };
constexpr double apS[4] = { 0.0047, 0.0061, 0.0073, 0.0089 };
} // namespace

ParamSpec CoupledReverb::decaySpec() const
{
    return { "decay_s", "Hall decay", 1.0f, 20.0f, 6.0f, Taper::logarithmic, "s", lin, 20.0f, "decay" };
}

void CoupledReverb::adjustCommon (std::vector<ParamSpec>& c) const
{
    setCommon (c, dampHz, 300.0f, 12000.0f, 2000.0f);
    setDefault (c, predelayMs, 5.0f);
}

std::vector<ParamSpec> CoupledReverb::variantParams() const
{
    return {
        { "small_decay_s", "Room decay", 0.1f, 2.0f, 0.4f, Taper::logarithmic, "s", lin, 20.0f, "" },
        { "coupling", "Coupling", 0.0f, 100.0f, 35.0f, Taper::linear, "%", lin, 20.0f, "" },
        { "diffusion", "Diffusion", 0.0f, 100.0f, 100.0f, Taper::linear, "%", lin, 20.0f, "" },
        lowcutSpec (600.0f, 100.0f),
    };
}

void CoupledReverb::prepareCore (double sampleRate)
{
    sr = sampleRate;
    for (auto& l : lines)
        l.allocate (static_cast<int> (0.105 * sr) + 8);
    for (auto& a : ap)
        a.allocate (static_cast<int> (0.0089 * sr) + 2);
    cpl.setTime (sr, 0.02);
    dif.setTime (sr, 0.02);
}

void CoupledReverb::resetCore() noexcept
{
    for (auto& l : lines)
        l.clear();
    for (auto& a : ap)
        a.clear();
    lp.fill (0.0);
    cutL = cutR = {};
    wIdx = apIdx = 0;
    modPh = 0.0;
    cpl.v = cplT;
    dif.v = difT;
}

void CoupledReverb::updateCore() noexcept
{
    smallT = std::clamp (static_cast<double> (getParam (smallDecayS)), 0.1, 2.0);
    decay = std::clamp (static_cast<double> (getParam (decayS)), 1.0, 20.0);
    damp = std::clamp (static_cast<double> (getParam (dampHz)), 100.0, sr * 0.45);
    lowcut = std::clamp (static_cast<double> (getParam (lowcutHz)), 10.0, sr * 0.45);
    cplT = std::clamp (static_cast<double> (getParam (coupling)) * 0.01, 0.0, 1.0);
    difT = std::clamp (static_cast<double> (getParam (diffusion)) * 0.01, 0.0, 1.0);
    wid = std::clamp (static_cast<double> (getParam (width)) * 0.01, 0.0, 1.0);
}

void CoupledReverb::processCore (const float* inL, const float* inR, float* outL, float* outR, int n) noexcept
{
    const double cutC = std::exp (-2.0 * pi * lowcut / sr);
    const double smallC = 1.0 - std::exp (-2.0 * pi * std::min (9000.0, sr * 0.45) / sr);
    const double bigC = 1.0 - std::exp (-2.0 * pi * damp / sr);
    const double modS = 0.00008 * sr;
    std::array<int, 4> sLen {}, aLen {};
    std::array<double, 8> g {};
    double gS = 0.0;
    for (std::size_t k = 0; k < 4; ++k)
    {
        sLen[k] = static_cast<int> (std::floor (smallS[k] * sr));
        aLen[k] = std::clamp (static_cast<int> (std::floor (apS[k] * sr)), 1, ap[k].mask);
        g[k] = rtGain (sLen[k] / sr, smallT);
        g[4 + k] = rtGain ((bigS[k] * sr + aLen[k]) / sr, decay);  // the hall allpass is in the loop
        gS += 0.25 * g[k];
    }
    const double norm = 0.9 * std::sqrt (std::max (1.0 - gS * gS, 0.0001));

    for (int i = 0; i < n; ++i)
    {
        const double xl = cutL.run (static_cast<double> (inL[i]), cutC);
        const double xr = cutR.run (static_cast<double> (inR[i]), cutC);

        modPh += 0.23 / sr;
        modPh -= std::floor (modPh);
        std::array<double, 8> y {};
        for (std::size_t k = 0; k < 4; ++k)
        {
            y[k] = lines[k].get (wIdx - sLen[k]);
            y[4 + k] = lines[4 + k].linear (wIdx, bigS[k] * sr + modS * std::sin (2.0 * pi * modPh + 1.5707963 * static_cast<double> (k)));
        }

        // Hall line allpasses (g = 0.5), then the T60 filters
        std::array<double, 8> f {};
        for (std::size_t k = 0; k < 4; ++k)
        {
            const double v = ap[k].get (apIdx - aLen[k]);
            const double u = y[4 + k] + 0.5 * v;
            ap[k].at (apIdx) = static_cast<float> (u);
            const double z = v - 0.5 * u;
            lp[k] += smallC * (y[k] - lp[k]);
            lp[4 + k] += bigC * (z - lp[4 + k]);
        }
        ++apIdx;
        for (std::size_t k = 0; k < 8; ++k)
            f[k] = lp[k] * g[k];

        // Coupled orthonormal matrix (DAFx-20 Eq. 6): the 2x2 coupling, then R (x) R per room
        const double phi = cpl.next (cplT) * 0.7853982, theta = dif.next (difT) * 0.7853982;
        const double cp = std::cos (phi), sp = std::sin (phi), ct = std::cos (theta), st = std::sin (theta);
        std::array<double, 8> a {};
        for (std::size_t k = 0; k < 4; ++k)
        {
            a[k] = cp * f[k] + sp * f[4 + k];
            a[4 + k] = cp * f[4 + k] - sp * f[k];
        }
        std::array<double, 8> m {};
        for (std::size_t o = 0; o < 8; o += 4)
        {
            const double p0 = ct * a[o] + st * a[o + 1], p1 = ct * a[o + 1] - st * a[o];
            const double p2 = ct * a[o + 2] + st * a[o + 3], p3 = ct * a[o + 3] - st * a[o + 2];
            m[o] = ct * p0 + st * p2;
            m[o + 2] = ct * p2 - st * p0;
            m[o + 1] = ct * p1 + st * p3;
            m[o + 3] = ct * p3 - st * p1;
        }

        // Inject: the small room fully, the hall through the aperture
        const double in[8] = { xl, xr, xl, xr, sp * xl, sp * xr, sp * xr, sp * xl };
        for (std::size_t k = 0; k < 8; ++k)
            lines[k].at (wIdx) = static_cast<float> (m[k] + 0.5 * in[k]);
        ++wIdx;

        // Listen at the aperture: both rooms, even lines left, odd right
        double l = (y[0] + y[2] + y[4] + y[6]) * norm, r = (y[1] + y[3] + y[5] + y[7]) * norm;
        widen (l, r, wid);
        outL[i] = static_cast<float> (l);
        outR[i] = static_cast<float> (r);
    }
}

//==============================================================================
// Airwindows VerbThic / VerbTiny
namespace
{
constexpr int thicDelays[16] = { 1439, 3, 259, 578, 1562, 1152, 189, 3, 9, 101, 34, 638, 719, 1154, 38, 530 };
constexpr int tinyDelays[16] = { 136, 52, 53, 1261, 209, 473, 549, 29, 92, 1137, 1406, 994, 1314, 191, 1263, 103 };
// The left grid runs A-D, E-H, I-L, M-P; the right one D H L P, C G K O, B F J N, A E I M
constexpr std::array<std::array<int, 4>, 4> leftGroups { { { 0, 1, 2, 3 }, { 4, 5, 6, 7 }, { 8, 9, 10, 11 }, { 12, 13, 14, 15 } } };
constexpr std::array<std::array<int, 4>, 4> rightGroups { { { 3, 7, 11, 15 }, { 2, 6, 10, 14 }, { 1, 5, 9, 13 }, { 0, 4, 8, 12 } } };
// The sources' 100 % wet output sits ~8 dB over the dry tuba (the other reverbs ~3 dB under):
// -10 dB here, so a variant swap keeps the level
constexpr double wetTrim = 0.31622776601683794;
enum Bez { bezAL, bezAR, bezBL, bezBR, bezCL, bezCR, bezSampL, bezSampR, bezCycle };

// Purest saturation: sine with the correction series, clamped where it peaks
double purestSat (double x)
{
    x = std::clamp (x, -2.032610446872596, 2.032610446872596);
    const double xx = x * x;
    double t = x * xx;
    x -= t * 0.125;
    t *= xx;
    x += t * 0.0078125;
    t *= xx;
    x -= t * 0.000244140625;
    t *= xx;
    x += t * 0.000003814697265625;
    t *= xx;
    x -= t * 0.0000000298023223876953125;
    return x;
}

/** The Bezier undersampler's step (1 / fraction), trim, and how many samples one cycle takes. */
void bezStep (double derez, double& step, double& trim, int& period)
{
    const int fraction = static_cast<int> (1.0 / derez);
    step = 1.0 / fraction;
    trim = 1.0 - step * (static_cast<double> (fraction) / (fraction + 1.0));
    double c = 0.0;
    period = 0;
    while (c <= 1.0 && period < 20000)
    {
        c += step;
        ++period;
    }
}
} // namespace

AirwindowsVerb::AirwindowsVerb (bool isThick) : thick (isThick)
{
    for (std::size_t k = 0; k < 16; ++k)
        d[k] = thick ? thicDelays[k] : tinyDelays[k];
}

ParamSpec AirwindowsVerb::decaySpec() const
{
    return { "decay_s", "Decay", 1.0f, 20.0f, 4.5f, Taper::logarithmic, "s", lin, 20.0f, "decay" };
}

void AirwindowsVerb::adjustCommon (std::vector<ParamSpec>& c) const
{
    setDefault (c, dampHz, 12000.0f);
    setDefault (c, predelayMs, 0.0f);
    setDefault (c, width, 0.0f);  // the source's Wider 0
}

std::vector<ParamSpec> AirwindowsVerb::variantParams() const
{
    return { { "derez", "Derez", 0.0f, 1.0f, 1.0f, Taper::linear, "", lin, 20.0f, "" } };
}

void AirwindowsVerb::prepareCore (double sampleRate)
{
    sr = sampleRate;
    for (auto* s : { &left, &right })
        for (std::size_t k = 0; k < 16; ++k)
        {
            s->a[k].assign (static_cast<std::size_t> (d[k] + 1), 0.0);
            s->b[k].assign (static_cast<std::size_t> (d[k] + 1), 0.0);
        }
}

void AirwindowsVerb::resetCore() noexcept
{
    for (auto* s : { &left, &right })
    {
        for (std::size_t k = 0; k < 16; ++k)
        {
            std::fill (s->a[k].begin(), s->a[k].end(), 0.0);
            std::fill (s->b[k].begin(), s->b[k].end(), 0.0);
        }
        s->c.fill (0);
        s->f.fill (0.0);
        s->g.fill (0.0);
    }
    bez.fill (0.0);
    bezF.fill (0.0);
    bez[bezCycle] = 1.0;
    bezF[bezCycle] = 1.0;
}

void AirwindowsVerb::updateCore() noexcept
{
    const double overallscale = sr / 44100.0;
    const double derezB = std::clamp (static_cast<double> (getParam (derez)), 0.0, 1.0);
    int period = 1;
    bezStep (std::clamp (derezB * derezB / overallscale, 0.0001, 1.0), derezStep, bezTrim, period);

    // Damping -> the output filter's fraction (coarse steps; 1 is the source's Filter at 1)
    const double damp = std::clamp (static_cast<double> (getParam (dampHz)), 200.0, sr * 0.45);
    int unusedPeriod = 1;
    bezStep (1.0 / std::max (1.0, std::round (sr / (4.0 * damp))), freqStep, freqTrim, unusedPeriod);

    // Replace from the decay: each hop through one side's grid passes four stages of
    // 2 x orthogonal mixing (gain 16) times reg4n, over the grid's mean loop of
    // sum (d) / 4 + 4 reverb steps of `period` samples
    int sum = 0;
    for (const int x : d)
        sum += x;
    const double hopS = (sum / 4.0 + 4.0) * period / sr;
    const double decay = std::clamp (static_cast<double> (getParam (decayS)), 0.5, 60.0);
    const double gHop = std::clamp (rtGain (hopS, decay), 0.5, 0.999);
    reg4n = gHop / 16.0;
    attenuate = 1.0 - (2.0 * gHop - 1.0);  // 1 - (1 - (1 - A)^2), the source's input trim
    wider = std::clamp (static_cast<double> (getParam (width)) * 0.02, 0.0, 2.0);
}

void AirwindowsVerb::runSide (Side& s, const std::array<std::array<int, 4>, 4>& groups, double main, double dual,
                              const std::array<double, 4>& fbMain, double& outMain, double& outDual) noexcept
{
    const auto at = [] (std::vector<double>& v, int i) -> double& { return v[static_cast<std::size_t> (i)]; };
    std::array<double, 4> ha {}, hb {};
    for (std::size_t st = 0; st < 4; ++st)
    {
        const auto& gr = groups[st];
        for (std::size_t k = 0; k < 4; ++k)
        {
            const auto j = static_cast<std::size_t> (gr[k]);
            if (st == 0)
            {
                at (s.a[j], s.c[j]) = main + fbMain[k] * reg4n;
                at (s.b[j], s.c[j]) = dual + s.g[k] * reg4n;
            }
            else
            {
                at (s.a[j], s.c[j]) = 2.0 * ha[k] - (ha[0] + ha[1] + ha[2] + ha[3]);
                at (s.b[j], s.c[j]) = 2.0 * hb[k] - (hb[0] + hb[1] + hb[2] + hb[3]);
            }
        }
        for (std::size_t k = 0; k < 4; ++k)
        {
            const auto j = static_cast<std::size_t> (gr[k]);
            if (++s.c[j] > d[j])
                s.c[j] = 0;
        }
        std::array<double, 4> na {}, nb {};
        for (std::size_t k = 0; k < 4; ++k)
        {
            const auto j = static_cast<std::size_t> (gr[k]);
            na[k] = at (s.a[j], s.c[j]);
            nb[k] = at (s.b[j], s.c[j]);
        }
        ha = na;
        hb = nb;
    }
    const double sa = ha[0] + ha[1] + ha[2] + ha[3], sb = hb[0] + hb[1] + hb[2] + hb[3];
    for (std::size_t k = 0; k < 4; ++k)
    {
        s.f[k] = 2.0 * ha[k] - sa;
        s.g[k] = 2.0 * hb[k] - sb;
    }
    outMain = sa * 0.125;
    outDual = sb * 0.125;
}

void AirwindowsVerb::processCore (const float* inL, const float* inR, float* outL, float* outR, int n) noexcept
{
    for (int i = 0; i < n; ++i)
    {
        bez[bezCycle] += derezStep;
        bez[bezSampL] += static_cast<double> (inL[i]) * attenuate * derezStep;
        bez[bezSampR] += static_cast<double> (inR[i]) * attenuate * derezStep;
        if (bez[bezCycle] > 1.0)  // a reverb sample
        {
            bez[bezCycle] = 0.0;
            double mainL = 0.0, dualL = 0.0, mainR = 0.0, dualR = 0.0;
            runSide (left, leftGroups, bez[bezSampL], bez[bezSampR], right.f, mainL, dualL);
            runSide (right, rightGroups, bez[bezSampR], bez[bezSampL], left.f, mainR, dualR);

            double l = 0.0, r = 0.0;
            if (wider < 1.0)
            {
                l = dualR * wider + mainL * (1.0 - wider);
                r = dualL * wider + mainR * (1.0 - wider);
            }
            else
            {
                l = dualR * (2.0 - wider) + mainL * (wider - 1.0);
                r = dualL * (2.0 - wider) - mainR * (wider - 1.0);
            }
            if (thick)
            {
                l = purestSat (l);
                r = purestSat (r);
            }
            bez[bezCL] = bez[bezBL];
            bez[bezBL] = bez[bezAL];
            bez[bezAL] = l;
            bez[bezSampL] = 0.0;
            bez[bezCR] = bez[bezBR];
            bez[bezBR] = bez[bezAR];
            bez[bezAR] = r;
            bez[bezSampR] = 0.0;
        }
        double x = bez[bezCycle] * bezTrim;
        const double cbl = bez[bezCL] * (1.0 - x) + bez[bezBL] * x, cbr = bez[bezCR] * (1.0 - x) + bez[bezBR] * x;
        const double bal = bez[bezBL] * (1.0 - x) + bez[bezAL] * x, bar = bez[bezBR] * (1.0 - x) + bez[bezAR] * x;
        const double sl = (bez[bezBL] + cbl * (1.0 - x) + bal * x) * -0.25;
        const double sr2 = (bez[bezBR] + cbr * (1.0 - x) + bar * x) * -0.25;

        // The Bezier filter on the finished reverb
        bezF[bezCycle] += freqStep;
        bezF[bezSampL] += sl * freqStep;
        bezF[bezSampR] += sr2 * freqStep;
        if (bezF[bezCycle] > 1.0)
        {
            bezF[bezCycle] = 0.0;
            bezF[bezCL] = bezF[bezBL];
            bezF[bezBL] = bezF[bezAL];
            bezF[bezAL] = bezF[bezSampL];
            bezF[bezSampL] = 0.0;
            bezF[bezCR] = bezF[bezBR];
            bezF[bezBR] = bezF[bezAR];
            bezF[bezAR] = bezF[bezSampR];
            bezF[bezSampR] = 0.0;
        }
        x = bezF[bezCycle] * freqTrim;
        const double cblF = bezF[bezCL] * (1.0 - x) + bezF[bezBL] * x, balF = bezF[bezBL] * (1.0 - x) + bezF[bezAL] * x;
        const double cbrF = bezF[bezCR] * (1.0 - x) + bezF[bezBR] * x, barF = bezF[bezBR] * (1.0 - x) + bezF[bezAR] * x;
        outL[i] = static_cast<float> ((bezF[bezBL] + cblF * (1.0 - x) + balF * x) * 0.5 * wetTrim);
        outR[i] = static_cast<float> ((bezF[bezBR] + cbrF * (1.0 - x) + barF * x) * 0.5 * wetTrim);
    }
}

} // namespace tubarig
