// SPDX-License-Identifier: GPL-2.0-or-later
#include "PortedFilters.h"

#include <algorithm>
#include <cmath>

namespace tubarig
{

namespace
{
constexpr double pi = 3.14159265358979323846;
double onePole (double ms, double sampleRate) { return 1.0 - std::exp (-1.0 / (ms * 0.001 * sampleRate)); }
double envNorm (double e) { return std::clamp ((20.0 * std::log10 (e + 1.0e-9) + 60.0) / 60.0, 0.0, 1.0); }

/** TPT one-pole lowpass, gg = g / (1 + g) (the sources' lp1). */
double lp1 (double& state, double x, double gg) noexcept
{
    const double v = (x - state) * gg;
    const double y = v + state;
    state = y + v;
    return y;
}
} // namespace

//==============================================================================
BlockInfo PortedFilterBlock::info() const
{
    BlockInfo b;
    b.type = "Filter";
    b.variant = variantName();
    b.inputs = { { "in", PortSpec::autoChannels }, PortSpec::modulation ("cutoff") };
    b.outputs = { { "out", 2 } };
    const auto lin = SmoothMode::linear, mul = SmoothMode::multiplicative;
    b.params = {
        { "cutoff_hz", "Cutoff", 20.0f, 20000.0f, 800.0f, Taper::logarithmic, "Hz", mul, 20.0f, "cutoff" },
        { "resonance", "Resonance", 0.0f, 100.0f, 20.0f, Taper::linear, "%", lin, 5.0f, "resonance" },
        { "drive_db", "Drive", 0.0f, 24.0f, defaultDriveDb(), Taper::linear, "dB", lin, 20.0f, "drive" },
        { "env_amount", "Env amount", -6.0f, 6.0f, 0.0f, Taper::linear, "oct", lin, 20.0f, "env_amount" },
        { "mod_depth", "Mod depth", -6.0f, 6.0f, 3.0f, Taper::linear, "oct", lin, 20.0f, "mod_depth" },
        { "mix", "Mix", 0.0f, 100.0f, 100.0f, Taper::linear, "%", lin, 20.0f, "mix" },
        { "width", "Width", 0.0f, 100.0f, 50.0f, Taper::linear, "%", lin, 20.0f, "width" },
    };
    for (auto& p : extraParams())
        b.params.push_back (p);
    b.tailPolicy = TailPolicy::crossfade;
    return b;
}

void PortedFilterBlock::prepare (double sampleRate, int maxBlockSize)
{
    sr = sampleRate;
    osRate = sr * oversampling;
    yup::HalfbandOversamplerDesign design;
    design.filterType = yup::HalfbandFilterType::polyphaseIIR;
    os.prepare (sampleRate, maxPortChannels, maxBlockSize, design);
    latency = os.getLatencyInSamples();
    controls.assign (static_cast<std::size_t> (std::max (1, maxBlockSize)), Control {});
    for (auto& ring : dryRing)
        ring.assign (static_cast<std::size_t> (latency + 1), 0.0f);
    cutoffCoeff = onePole (20.0, sr);
    resCoeff = onePole (5.0, sr);  // the sources smooth in4 over 5 ms
    for (auto* s : { &driveSmooth, &envSmooth, &modSmooth, &mixSmooth, &widthSmooth })
        s->prepare (sr, 20.0f);
    reset();
}

void PortedFilterBlock::reset() noexcept
{
    os.reset();
    for (auto& ring : dryRing)
        std::fill (ring.begin(), ring.end(), 0.0f);
    ringPos = 0;
    cutoffLog = std::log (static_cast<double> (getParam (cutoffHz)));
    resSm = static_cast<double> (getParam (resonance)) * 0.01;
    extraSm = numBlockParams() > firstExtra ? static_cast<double> (getParam (firstExtra)) : 0.0;
    driveSmooth.reset (getParam (drive));
    envSmooth.reset (getParam (envAmount));
    modSmooth.reset (getParam (modDepth));
    mixSmooth.reset (getParam (mix) * 0.01f);
    widthSmooth.reset (getParam (width) * 0.01f);
    lastEnv = 0.0;
    resetCore();
}

void PortedFilterBlock::process (AudioPorts& audio, ControlPorts& control, int n) noexcept
{
    const auto& in = *audio.inputs[0];
    auto& out = *audio.outputs[0];
    const float* mod = audio.numInputs > 1 ? audio.inputs[1]->channel (0) : nullptr;

    const double cutoffTarget = std::log (static_cast<double> (getParam (cutoffHz)));
    const double resTarget = static_cast<double> (getParam (resonance)) * 0.01;
    const bool hasExtra = numBlockParams() > firstExtra;
    const double extraTarget = hasExtra ? static_cast<double> (getParam (firstExtra)) : 0.0;
    driveSmooth.setTarget (getParam (drive));
    envSmooth.setTarget (getParam (envAmount));
    modSmooth.setTarget (getParam (modDepth));
    mixSmooth.setTarget (getParam (mix) * 0.01f);
    widthSmooth.setTarget (getParam (width) * 0.01f);

    const double env = envNorm (static_cast<double> (control.analysis->envelope));
    const double envStep = (env - lastEnv) / static_cast<double> (std::max (1, n));
    const double maxHz = 0.45 * sr;

    // Controls per base-rate sample
    for (int i = 0; i < n; ++i)
    {
        cutoffLog += (cutoffTarget - cutoffLog) * cutoffCoeff;
        resSm += (resTarget - resSm) * resCoeff;
        extraSm += (extraTarget - extraSm) * resCoeff;
        const double e = lastEnv + envStep * static_cast<double> (i + 1);
        const double mv = mod != nullptr ? static_cast<double> (std::clamp (mod[i], 0.0f, 1.0f)) : 0.0;
        const double octaves = static_cast<double> (envSmooth.next()) * e + static_cast<double> (modSmooth.next()) * mv;
        const double fc = std::clamp (std::exp (cutoffLog) * std::exp2 (octaves), 20.0, maxHz);
        auto& c = controls[static_cast<std::size_t> (i)];
        c.width = static_cast<double> (widthSmooth.next());
        c.g = std::tan (pi * fc / osRate);
        c.gSide = std::tan (pi * std::min (fc * std::exp2 (c.width), maxHz) / osRate);
        c.res = resSm;
        c.drive = std::pow (10.0, 0.05 * static_cast<double> (driveSmooth.next()));
        c.extra = extraSm;
    }
    lastEnv = env;

    // The filter, oversampled: L and R in place, the side copy on their mono sum
    const float* ins[2] = { in.channel (0), in.channel (1) };  // a mono buffer maps 1 -> 0
    os.upsample (ins, 2, n);
    float* l = os.getOversampledChannelData (0);
    float* r = os.getOversampledChannelData (1);
    for (int j = 0; j < n * oversampling; ++j)
    {
        const auto& c = controls[static_cast<std::size_t> (j / oversampling)];
        const double xl = static_cast<double> (l[j]), xr = static_cast<double> (r[j]);
        const double yl = tickCore (0, xl, c, c.g);
        const double yr = tickCore (1, xr, c, c.g);
        const double yd = tickCore (2, 0.5 * (xl + xr), c, c.gSide);
        const double side = c.width * (yd - 0.5 * (yl + yr));
        const double gain = makeup (c);
        l[j] = static_cast<float> ((yl + side) * gain);
        r[j] = static_cast<float> ((yr - side) * gain);
    }
    float* outs[2] = { out.channel (0), out.channel (1) };
    os.downsample (outs, 2, n);

    // Mix with the dry input, delayed by the oversampler's latency
    const int ringSize = latency + 1;
    const int inChannels = in.getNumChannels();
    for (int i = 0; i < n; ++i)
    {
        const float m = mixSmooth.next();
        const int readPos = (ringPos + 1) % ringSize;
        for (int ch = 0; ch < maxPortChannels; ++ch)
        {
            auto& ring = dryRing[static_cast<std::size_t> (ch)];
            ring[static_cast<std::size_t> (ringPos)] = in.channel (std::min (ch, inChannels - 1))[i];
            const float dry = ring[static_cast<std::size_t> (readPos)];
            float* o = out.channel (ch);
            o[i] = dry + (o[i] - dry) * m;
        }
        ringPos = readPos;
    }
}

//==============================================================================
std::vector<ParamSpec> DualSvfFilter::extraParams() const
{
    return { { "damping", "Damping", 0.2f, 1.2f, 0.7f, Taper::linear, "", SmoothMode::linear, 5.0f, "damping" } };
}

void DualSvfFilter::resetCore() noexcept
{
    ic1.fill (0.0);
    ic2.fill (0.0);
}

double DualSvfFilter::tickCore (int slot, double x, const Control& c, double g) noexcept
{
    const double r = std::clamp (c.extra, 0.2, 1.2);
    const double kd = 2.0 * r;
    const double kfb = 4.0 * r * r * c.res;  // self-oscillation exactly at res = 1
    const double a1 = 1.0 / (1.0 + g * (g + kd));
    const double a2 = g * a1;
    const double a3 = g * a2;
    const auto i0 = static_cast<std::size_t> (slot * 2), i1 = i0 + 1;

    // Each section is y = a3 x + s: solve the linear loop for the output, then saturate
    const double s1 = ic2[i0] * (1.0 - a3) + a2 * ic1[i0];
    const double s2 = ic2[i1] * (1.0 - a3) + a2 * ic1[i1];
    const double yEst = (a3 * a3 * x + a3 * s1 + s2) / (1.0 + kfb * a3 * a3);
    const double u = std::tanh (c.drive * (x - kfb * yEst)) / c.drive;

    const auto section = [&] (std::size_t i, double v)
    {
        const double v3 = v - ic2[i];
        const double v1 = a1 * ic1[i] + a2 * v3;
        const double v2 = ic2[i] + a2 * ic1[i] + a3 * v3;
        ic1[i] = 2.0 * v1 - ic1[i];
        ic2[i] = 2.0 * v2 - ic2[i];
        return v2;
    };
    return section (i1, section (i0, u));
}

double DualSvfFilter::makeup (const Control& c) const noexcept
{
    // Half the feedback's passband loss back; half the section peak off when r < 0.707
    const double r = std::clamp (c.extra, 0.2, 1.2);
    const double peakComp = r < 0.70710678 ? 2.0 * r * std::sqrt (1.0 - r * r) : 1.0;
    return std::sqrt (1.0 + 4.0 * r * r * c.res) * peakComp;
}

//==============================================================================
std::vector<ParamSpec> OtaFilter::extraParams() const
{
    return { { "shape", "Shape", 0.0f, 100.0f, 0.0f, Taper::linear, "%", SmoothMode::linear, 5.0f, "shape" } };
}

void OtaFilter::resetCore() noexcept { s.fill (0.0); }

namespace
{
/** Pole-mixing tap weights for shape 0..1: LP4 (0) -> LP2 (1/3) -> BP2 (2/3) -> HP2 (1). */
struct Taps
{
    double c0 = 0.0, c1 = 0.0, c2 = 0.0, c4 = 0.0, lpShare = 1.0;
};

Taps tapsFor (double shape) noexcept
{
    Taps t;
    const double m = std::clamp (shape, 0.0, 1.0) * 3.0;
    if (m < 1.0)
    {
        t.c2 = m;
        t.c4 = 1.0 - m;
    }
    else if (m < 2.0)
    {
        const double u = m - 1.0;
        t.c1 = 2.0 * u;
        t.c2 = 1.0 - 3.0 * u;
    }
    else
    {
        const double u = m - 2.0;
        t.c0 = u;
        t.c1 = 2.0 - 4.0 * u;
        t.c2 = -2.0 + 3.0 * u;
    }
    t.lpShare = std::clamp (1.0 - 0.5 * m, 0.0, 1.0);
    return t;
}
} // namespace

double OtaFilter::tickCore (int slot, double x, const Control& c, double g) noexcept
{
    const double gg = g / (1.0 + g);
    const double k = 4.0 * c.res;
    const auto b = static_cast<std::size_t> (slot * 4);
    const double h = 1.0 - gg;

    // y4 = gg^4 u + sum, from the four states: solve the loop, then saturate its input
    const double sum = gg * gg * gg * h * s[b] + gg * gg * h * s[b + 1] + gg * h * s[b + 2] + h * s[b + 3];
    const double g4 = gg * gg * gg * gg;
    const double y4Est = (g4 * x + sum) / (1.0 + k * g4);
    const double y0 = std::tanh (c.drive * (x - k * y4Est)) / c.drive;
    const double y1 = lp1 (s[b], y0, gg);
    const double y2 = lp1 (s[b + 1], y1, gg);
    const double y3 = lp1 (s[b + 2], y2, gg);
    const double y4 = lp1 (s[b + 3], y3, gg);
    const auto t = tapsFor (c.extra * 0.01);
    return t.c0 * y0 + t.c1 * y1 + t.c2 * y2 + t.c4 * y4;
}

double OtaFilter::makeup (const Control& c) const noexcept
{
    // LP4 gets half the feedback's passband loss back, LP2 a quarter, BP/HP none
    return std::pow (1.0 + 4.0 * c.res, 0.5 * tapsFor (c.extra * 0.01).lpShare);
}

//==============================================================================
void SallenKeyFilter::resetCore() noexcept { s.fill (0.0); }

double SallenKeyFilter::tickCore (int slot, double x, const Control& c, double g) noexcept
{
    const double gg = g / (1.0 + g);
    const double a = 2.05 * c.res;
    const auto i0 = static_cast<std::size_t> (slot * 2), i1 = i0 + 1;
    const double u = x * c.drive;

    // Each stage is y = gg in + (1 - gg) s: linear solve for x2, then the diode feedback
    const double s1 = (1.0 - gg) * s[i0];
    const double s2 = (1.0 - gg) * s[i1];
    const double x2Est = (s2 + gg * s1 - gg * gg * u) / (1.0 - a * gg * (1.0 - gg));
    const double fbDiode = a * (0.25 * x2Est + 0.75 * std::tanh (x2Est));
    const double x1 = lp1 (s[i0], -u - fbDiode, gg);
    const double x2 = lp1 (s[i1], x1 + fbDiode, gg);
    return -x2;
}

double SallenKeyFilter::makeup (const Control& c) const noexcept
{
    // The diodes cap the peak, so only a quarter-power makeup; and undo the drive
    const double q = 1.0 / std::max (2.0 - 2.05 * c.res, 0.05);
    return std::sqrt (std::sqrt (1.5 / (1.0 + std::min (q, 8.0)))) / c.drive;
}

} // namespace tubarig
