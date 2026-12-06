// SPDX-License-Identifier: GPL-2.0-or-later
#include "StutterBlock.h"

#include <algorithm>
#include <cmath>

namespace tubarig
{

namespace
{
constexpr double pi = 3.141592653589793;
constexpr double beatEps = 1.0e-9;  // the clock's tie rule: within 1e-9 beats lands on the sample
constexpr double maxRate = 4.0, minRate = 0.25;
constexpr double silentLevel = 1.0e-4;  // -80 dB: no more repeats

/** Raised cosine 0..1 over x in 0..1. */
double rc (double x) noexcept { return 0.5 - 0.5 * std::cos (pi * std::clamp (x, 0.0, 1.0)); }

std::int64_t pow2AtLeast (double n)
{
    std::int64_t size = 1;
    while (static_cast<double> (size) < n)
        size <<= 1;
    return size;
}
} // namespace

std::vector<ParamSpec> StutterBlock::paramSpecs() const
{
    constexpr auto none = SmoothMode::none;
    ParamSpec quant { "quantize", "Quantize", 0.0f, 2.0f, 1.0f, Taper::integer, "", none, 20.0f, "quantize" };
    quant.choices = "Immediate|Subdiv|Beat";
    return {
        { "active", "Active", 0.0f, 1.0f, 0.0f, Taper::toggle, "", none, 20.0f, "active" },
        tempo::subdivParam (5),  // 1/8
        quant,
        { "reverse", "Reverse", 0.0f, 1.0f, 0.0f, Taper::toggle, "", none, 20.0f, "reverse" },
        { "accel", "Accel", 0.5f, 2.0f, 1.0f, Taper::logarithmic, "x", none, 20.0f, "accel" },
        { "gate", "Gate", 10.0f, 100.0f, 100.0f, Taper::linear, "%", none, 20.0f, "gate" },
        { "decay", "Decay", 0.0f, 100.0f, 100.0f, Taper::linear, "%", none, 20.0f, "decay" },
        { "autopan", "Autopan", 0.0f, 100.0f, 0.0f, Taper::linear, "%", none, 20.0f, "width" },
        { "mix", "Mix", 0.0f, 100.0f, 100.0f, Taper::linear, "%", SmoothMode::linear, 20.0f, "mix" },
    };
}

float StutterBlock::tailEstimateSeconds() const
{
    // What sounds after a release (or a delete / bypass, which release it): the rest of the
    // playing repeat, then its 5 ms fade
    const auto t = tempoMemo.context();
    const double len = subdivisionSeconds (static_cast<int> (getParam (subdiv)), t.bpm, t.beatsPerBar);
    return static_cast<float> (std::min (12.0, len + 4.0 * fadeSeconds));
}

void StutterBlock::prepareCore()
{
    fadeLen = std::max (8.0, fadeSeconds * sr);
    // The outgoing repeat reads past the slice by 2 fades at up to 4x speed (and reversed,
    // before it by as much)
    margin = 2.0 * maxRate * fadeLen + 8.0;
    // A held slice (4 s and its margins) plus a tail of that much after a release, never
    // overwritten
    const auto size = pow2AtLeast (2.0 * (maxSliceSeconds * sr + 2.0 * margin) + 4096.0);
    ringL.assign (static_cast<std::size_t> (size), 0.0f);
    ringR.assign (static_cast<std::size_t> (size), 0.0f);
    mask = size - 1;
}

void StutterBlock::resetCore() noexcept
{
    std::fill (ringL.begin(), ringL.end(), 0.0f);
    std::fill (ringR.begin(), ringR.end(), 0.0f);
    written = freezeAt = 0;
    voices = {};
    current = -1;
    wasActive = pending = holding = false;
    captureBeat = t0 = sliceLen = 0.0;
    repeat = 0;
    rate = level = 1.0;
    holdRamp = 0.0;
}

void StutterBlock::beginBlock() noexcept
{
    tempoMemo.store (beats.tempo());

    // Bypass releases it (ring-out bypass then hears the tail end and stops)
    const bool on = getParam (active) >= 0.5f && getParam (numBlockParams() + bypass) < 0.5f;
    if (on && ! wasActive)
    {
        const double len = subdivisionBeats (static_cast<int> (getParam (subdiv)), beats.beatsPerBar());
        const int q = static_cast<int> (getParam (quantize));
        const double grid = q == toSubdiv ? len : (q == toBeat ? 1.0 : 0.0);
        captureBeat = grid > 0.0 ? std::ceil (beat / grid - beatEps) * grid : beat;
        pending = true;
    }
    else if (! on && wasActive)
    {
        pending = false;
        holding = false;  // the playing repeat finishes on its grid line; recording resumes
    }
    wasActive = on;
}

double StutterBlock::readRing (const std::vector<float>& ring, double pos) const noexcept
{
    // Only what is in the ring and not yet overwritten (a guard; the margins keep reads inside)
    const double newest = static_cast<double> (written - 1);
    if (pos > newest - 2.0 || pos < newest - static_cast<double> (mask) + 8.0)
        return 0.0;
    const double whole = std::floor (pos);
    const double t = pos - whole;
    const auto i = static_cast<std::int64_t> (whole);
    const auto at = [&] (std::int64_t k) { return static_cast<double> (ring[static_cast<std::size_t> (k & mask)]); };
    const double xm1 = at (i - 1), x0 = at (i), x1 = at (i + 1), x2 = at (i + 2);
    const double c1 = 0.5 * (x1 - xm1);
    const double c2 = xm1 - 2.5 * x0 + 2.0 * x1 - 0.5 * x2;
    const double c3 = 0.5 * (x2 - xm1) + 1.5 * (x0 - x1);
    return ((c3 * t + c2) * t + c1) * t + x0;
}

void StutterBlock::fadeOut (Voice& v, double offsetSamples) noexcept
{
    v.fadingOut = true;
    v.env = std::min (v.env, 1.0 - std::min (1.0, offsetSamples / fadeLen));
}

void StutterBlock::startVoice (double startBeat, double offsetSamples) noexcept
{
    if (current >= 0)
        fadeOut (voices[static_cast<std::size_t> (current)], offsetSamples);
    current = -1;
    if (level < silentLevel)
        return;

    // A free slot, else the quietest fading one
    std::size_t slot = 0;
    double quietest = 2.0;
    for (std::size_t k = 0; k < voices.size(); ++k)
    {
        const double e = voices[k].on ? voices[k].env : -1.0;
        if (e < quietest)
        {
            quietest = e;
            slot = k;
        }
    }

    auto& v = voices[slot];
    v = {};
    v.on = true;
    v.reverse = getParam (reverse) >= 0.5f;
    v.startBeat = startBeat;
    v.lenBeats = subdivisionBeats (static_cast<int> (getParam (subdiv)), beats.beatsPerBar());
    v.t0 = t0;
    v.sliceLen = sliceLen;
    v.rate = rate;
    v.c = offsetSamples * rate;
    v.phi = offsetSamples;
    v.env = std::min (1.0, offsetSamples / fadeLen);
    v.level = level;
    const double p = static_cast<double> (getParam (autopan)) * 0.01 * (repeat % 2 == 0 ? -1.0 : 1.0);
    v.panL = std::min (1.0, 1.0 - p);
    v.panR = std::min (1.0, 1.0 + p);
    current = static_cast<int> (slot);
}

void StutterBlock::tick (double xl, double xr, double, double& yl, double& yr) noexcept
{
    const double bps = std::max (beats.beatsPerSample(), 1.0e-12);

    // Record, unless a held slice (and its margin) is in
    if (! holding || written < freezeAt)
    {
        ringL[static_cast<std::size_t> (written & mask)] = static_cast<float> (xl);
        ringR[static_cast<std::size_t> (written & mask)] = static_cast<float> (xr);
        ++written;
    }

    if (pending && beat >= captureBeat - beatEps)
    {
        // Capture: the slice of `subdiv` ending at the capture point, which lies `delta`
        // samples before this one (always recording here: nothing is held)
        const double delta = std::max (0.0, (beat - captureBeat) / bps);
        t0 = static_cast<double> (written - 1) - delta;
        sliceLen = std::clamp (subdivisionBeats (static_cast<int> (getParam (subdiv)), beats.beatsPerBar()) / bps, 2.0 * fadeLen, maxSliceSeconds * sr);
        freezeAt = static_cast<std::int64_t> (std::ceil (t0 + margin)) + 4;
        pending = false;
        holding = true;
        repeat = 0;
        rate = level = 1.0;
        holdRamp = std::max (holdRamp, std::min (1.0, delta / fadeLen));
        startVoice (captureBeat, delta);
    }
    else if (current >= 0)
    {
        auto& v = voices[static_cast<std::size_t> (current)];
        const double end = v.startBeat + v.lenBeats;
        if (beat >= end - beatEps)
        {
            // A grid line: the next repeat (latching its settings), or after a release the end
            const double delta = std::max (0.0, (beat - end) / bps);
            if (holding)
            {
                ++repeat;
                rate = std::clamp (rate * static_cast<double> (getParam (accel)), minRate, maxRate);
                level *= std::clamp (static_cast<double> (getParam (decay)) * 0.01, 0.0, 1.0);
                startVoice (end, delta);
            }
            else
            {
                fadeOut (v, delta);
                current = -1;
            }
        }
    }

    // The repeats
    double wl = 0.0, wr = 0.0;
    const double gateShare = static_cast<double> (getParam (gate)) * 0.01;
    const double step = 1.0 / fadeLen;
    for (auto& v : voices)
    {
        if (! v.on)
            continue;
        double g = rc (v.env);
        if (gateShare < 0.999)
        {
            const double gateEnd = gateShare * v.lenBeats / bps;
            if (v.phi >= gateEnd)
                g *= 1.0 - rc ((v.phi - gateEnd) / fadeLen);
        }
        // Past the slice end: the audio that followed it for one fade, then a fade to silence
        const double run = fadeLen * v.rate;
        const double over = v.c - v.sliceLen - run;
        if (over > 0.0)
            g *= 1.0 - rc (over / run);
        if (g > 0.0)
        {
            const double pos = v.reverse ? v.t0 - v.c - 3.0 : v.t0 - v.sliceLen + v.c;
            const double s = g * v.level;
            wl += readRing (ringL, pos) * s * v.panL;
            wr += readRing (ringR, pos) * s * v.panR;
        }
        v.c += v.rate;
        v.phi += 1.0;
        if (v.fadingOut)
        {
            v.env -= step;
            if (v.env <= 0.0)
                v.on = false;
        }
        else
            v.env = std::min (1.0, v.env + step);
    }

    // Dry out while held (over the first repeat's fade in), back on release
    const double h = rc (holdRamp);
    const double m = static_cast<double> (next (mix)) * 0.01;
    yl = xl * (1.0 - m * h) + wl * m;
    yr = xr * (1.0 - m * h) + wr * m;
    holdRamp = holding ? std::min (1.0, holdRamp + step) : std::max (0.0, holdRamp - step);
}

} // namespace tubarig
