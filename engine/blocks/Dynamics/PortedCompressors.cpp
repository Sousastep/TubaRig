// SPDX-License-Identifier: GPL-2.0-or-later
#include "CompressorBlocks.h"

#include <algorithm>
#include <cmath>

namespace tubarig
{

namespace
{
constexpr double pi = 3.14159265358979323846;
}

//==============================================================================
void OversampledCompressor::prepare (double sampleRate, int maxBlockSize)
{
    osRate = sampleRate * 2.0;
    allocateGainReduction (maxBlockSize);
    prepareGainReductionFollower (sampleRate);
    yup::HalfbandOversamplerDesign design;
    design.filterType = yup::HalfbandFilterType::polyphaseIIR;
    os.prepare (sampleRate, maxPortChannels, maxBlockSize, design);
    keyOs.prepare (sampleRate, maxPortChannels, maxBlockSize, design);
    prepareCore();
    latency = os.getLatencyInSamples() + coreLatency();
    for (auto& r : dryRing)
        r.assign (static_cast<std::size_t> (latency + 1), 0.0f);
    mixSmooth.prepare (sampleRate, 20.0f);
    reset();
}

void OversampledCompressor::reset() noexcept
{
    os.reset();
    keyOs.reset();
    wasKeyed = false;
    for (auto& r : dryRing)
        std::fill (r.begin(), r.end(), 0.0f);
    ringPos = 0;
    mixSmooth.reset (mixValue());
    resetCore();
}

void OversampledCompressor::process (AudioPorts& audio, ControlPorts&, int n) noexcept
{
    const auto& in = *audio.inputs[0];
    auto& out = *audio.outputs[0];
    const int numCh = out.getNumChannels();
    mixSmooth.setTarget (mixValue());
    updateCore (n);

    const float* ins[maxPortChannels] { in.channel (0), in.channel (1) };  // mono maps 1 -> 0
    os.upsample (ins, numCh, n);
    float* l = os.getOversampledChannelData (0);
    float* r = numCh > 1 ? os.getOversampledChannelData (1) : nullptr;

    // The sidechain, upsampled alongside (its filter starts clean each time it is wired)
    keyed = isKeyed (audio);
    const float* kl = nullptr;
    const float* kr = nullptr;
    if (keyed)
    {
        if (! wasKeyed)
            keyOs.reset();
        const auto& key = *audio.inputs[1];
        const int keyCh = std::max (numCh, key.getNumChannels());
        const float* keys[maxPortChannels] { key.channel (0), key.channel (1) };
        keyOs.upsample (keys, keyCh, n);
        kl = keyOs.getOversampledChannelData (0);
        kr = keyCh > 1 ? keyOs.getOversampledChannelData (1) : nullptr;
    }
    wasKeyed = keyed;

    for (int i = 0; i < n; ++i)
    {
        controlTick();
        double gr = 0.0;
        for (int k = 0; k < 2; ++k)
        {
            const int j = 2 * i + k;
            double left = static_cast<double> (l[j]);
            double right = r != nullptr ? static_cast<double> (r[j]) : left;
            if (kl != nullptr)
            {
                keyLeft = static_cast<double> (kl[j]);
                keyRight = kr != nullptr ? static_cast<double> (kr[j]) : keyLeft;
            }
            gr = std::max (gr, tickCore (left, right));
            l[j] = static_cast<float> (left);
            if (r != nullptr)
                r[j] = static_cast<float> (right);
        }
        grBuffer[static_cast<std::size_t> (i)] = static_cast<float> (gr);
    }
    os.downsample (out.channels(), numCh, n);

    // Mix with the dry input, delayed by the oversampler's latency
    const int ringSize = latency + 1;
    const int inCh = in.getNumChannels();
    for (int i = 0; i < n; ++i)
    {
        const float m = mixSmooth.next();
        const int readPos = (ringPos + 1) % ringSize;
        for (int ch = 0; ch < numCh; ++ch)
        {
            auto& rg = dryRing[static_cast<std::size_t> (ch)];
            rg[static_cast<std::size_t> (ringPos)] = in.channel (std::min (ch, inCh - 1))[i];
            const float dry = rg[static_cast<std::size_t> (readPos)];
            float* o = out.channel (ch);
            o[i] = dry + (o[i] - dry) * m;
        }
        ringPos = readPos;
    }
    publishGainReduction (audio, n, followGr);
}

//==============================================================================
BlockInfo VariMuCompressor::info() const
{
    BlockInfo b;
    b.type = "Compressor";
    b.variant = "Vari-mu";
    b.inputs = { mainInlet(), sidechainInlet() };
    b.outputs = { { "out", PortSpec::autoChannels }, grOutlet() };
    const auto lin = SmoothMode::linear;
    b.params = {
        { "drive_db", "Drive", 0.0f, 24.0f, 8.0f, Taper::linear, "dB", lin, 20.0f, "drive" },
        { "ac_threshold", "AC threshold", 0.0f, 100.0f, 55.0f, Taper::linear, "%", lin, 20.0f, "ac_threshold" },
        { "dc_knee", "DC threshold", 0.0f, 100.0f, 25.0f, Taper::linear, "%", lin, 20.0f, "dc_knee" },
        { "time_constant", "Time constant", 1.0f, 6.0f, 5.0f, Taper::integer, "", lin, 20.0f, "time_constant" },
        { "harmonics", "Tube harmonics", 0.0f, 100.0f, 50.0f, Taper::linear, "%", lin, 20.0f, "harmonics" },
        { "mix", "Mix", 0.0f, 100.0f, 100.0f, Taper::linear, "%", lin, 20.0f, "mix" },
    };
    b.params[timeConstant].choices = "1: 0.1 s|2: 0.3 s|3: 0.9 s|4: 1.8 s|5: auto|6: auto 2";
    b.tailPolicy = TailPolicy::crossfade;
    return b;
}

void VariMuCompressor::resetCore() noexcept
{
    vct = vcu = vcv = yPrevL = yPrevR = kPrevL = kPrevR = 0.0;
    hf.fill (0.0);
    dcX.fill (0.0);
    dcY.fill (0.0);
    const double sr = osRate * 0.5;
    for (auto* s : { &driveSmooth, &thresholdSmooth, &kneeSmooth, &harmonicsSmooth })
        s->prepare (sr, 20.0f);
    driveSmooth.reset (getParam (driveDb));
    thresholdSmooth.reset (getParam (threshold) * 0.01f);
    kneeSmooth.reset (getParam (knee) * 0.01f);
    harmonicsSmooth.reset (getParam (harmonics) * 0.01f);
    gHf = 1.0 - std::exp (-2.0 * pi * 16500.0 / osRate);
    dcPole = std::exp (-2.0 * pi * 6.1 / osRate);  // the source's 0.9992 at 48 kHz
    updateCore (1);
    controlTick();
}

void VariMuCompressor::updateCore (int) noexcept
{
    driveSmooth.setTarget (getParam (driveDb));
    thresholdSmooth.setTarget (getParam (threshold) * 0.01f);
    kneeSmooth.setTarget (getParam (knee) * 0.01f);
    harmonicsSmooth.setTarget (getParam (harmonics) * 0.01f);

    // The 670's six time-constant positions (Raffensperger Table 3)
    position = std::clamp (static_cast<int> (std::lround (getParam (timeConstant))), 1, 6);
    static constexpr double ct[6] = { 2.0, 2.0, 4.0, 8.0, 4.0, 2.0 };
    static constexpr double rel[6] = { 0.104, 0.300, 0.880, 1.760, 0.450, 0.250 };
    const double c = ct[position - 1];
    tauRelFast = rel[position - 1];
    chargeScale = 2800.0 / c;
    gcu = position >= 5 ? 1.0 / (0.10 * c) : 0.0;
    gcv = position >= 6 ? 1.0 / (0.10 * c) : 0.0;
}

void VariMuCompressor::controlTick() noexcept
{
    const double phiAc = static_cast<double> (thresholdSmooth.next());
    const double phiDc = static_cast<double> (kneeSmooth.next());
    inGain = std::pow (10.0, 0.05 * static_cast<double> (driveSmooth.next()));
    phiDcPrime = 1.2 + 9.5 * phiDc;
    scScale = (1.5 + 22.0 * std::pow (phiAc, 1.25)) * (1.0 + 0.55 * phiDc);
    outComp = (1.0 + 0.55 * phiAc) / std::pow (inGain, 0.45 + 0.35 * (1.0 - phiAc));
    harm = static_cast<double> (harmonicsSmooth.next());
}

namespace
{
/** Raffensperger Eq. 10: the class-B sidechain crossover stage. */
double stage1 (double vpot, double phiDcPrime) noexcept
{
    const double a = std::clamp (vpot - phiDcPrime, -40.0, 40.0);
    const double b = std::clamp (-vpot - phiDcPrime, -40.0, 40.0);
    return std::log1p (std::exp (a)) - std::log1p (std::exp (b));
}

/** Eqs. 10-14: sidechain voltage to the germanium diode bridge's charging current. */
double sidechainCurrent (double fb, double scScale, double phiDcPrime, double vct) noexcept
{
    const double v3 = std::clamp (8.4 * stage1 (fb * scScale, phiDcPrime), -100.0, 100.0);
    const double diff = std::abs (v3) - vct;
    return std::clamp (0.008 * std::log1p (std::exp (std::clamp (4.0 * diff - 1.2, -20.0, 30.0))), 0.0, 0.5);
}

double varimuGain (double vsc) noexcept { return std::pow (1.0 + 0.14 * vsc + 0.008 * vsc * vsc, -1.35); }

/** The push-pull 6386 stage: remote-cutoff gain, odd harmonics rising with reduction. */
double varimuAmp (double x, double gain, double harm) noexcept
{
    const double depth = std::clamp (1.0 - gain, 0.0, 1.0);
    const double drive = 1.0 + harm * (0.45 + 1.85 * depth);
    const double sat = std::tanh (x * gain * drive) / drive;
    const double k3 = harm * (0.08 + 0.22 * depth);
    return std::tanh (sat + k3 * sat * sat * sat);
}
} // namespace

double VariMuCompressor::tickCore (double& left, double& right) noexcept
{
    const double dt = 1.0 / osRate;
    // One sidechain for both channels, from the larger output (stereo-linked). Keyed, it
    // hears what the output would be if the key were the input: the same feedback loop,
    // so a key that is the input changes nothing
    const double fb = std::abs (kPrevL) >= std::abs (kPrevR) ? kPrevL : kPrevR;
    const double i = sidechainCurrent (fb, scScale, phiDcPrime, vct);
    const double dct = i * chargeScale - vct / tauRelFast - gcu * (vct - vcu) - gcv * (vct - vcv);
    vct = std::clamp (vct + dt * dct, 0.0, 60.0);
    const double dcu = position >= 5 ? (vct - vcu) / 0.80 : -vcu / 1.50;
    vcu = std::clamp (vcu + dt * dcu, 0.0, 60.0);
    const double dcv = position >= 6 ? (vct - vcv) / 2.00 : -vcv / 3.00;
    vcv = std::clamp (vcv + dt * dcv, 0.0, 60.0);

    const double g = varimuGain (vct);
    yPrevL = varimuAmp (left * inGain, g, harm);
    yPrevR = varimuAmp (right * inGain, g, harm);
    kPrevL = keyed ? varimuAmp (keyLeft * inGain, g, harm) : yPrevL;
    kPrevR = keyed ? varimuAmp (keyRight * inGain, g, harm) : yPrevR;

    // Output transformer: gentle HF roll-off and DC block, then the level compensation
    double* ys[2] = { &left, &right };
    const double y[2] = { yPrevL, yPrevR };
    for (std::size_t ch = 0; ch < 2; ++ch)
    {
        hf[ch] += gHf * (y[ch] - hf[ch]);
        const double p = hf[ch] * outComp;
        dcY[ch] = p - dcX[ch] + dcPole * dcY[ch];
        dcX[ch] = p;
        *ys[ch] = dcY[ch];
    }
    return -20.0 * std::log10 (g);
}

//==============================================================================
BlockInfo OptoCompressor::info() const
{
    BlockInfo b;
    b.type = "Compressor";
    b.variant = "Opto";
    b.inputs = { mainInlet(), sidechainInlet() };
    b.outputs = { { "out", PortSpec::autoChannels }, grOutlet() };
    const auto lin = SmoothMode::linear;
    b.params = {
        { "peak_reduction", "Peak reduction", 0.0f, 100.0f, 50.0f, Taper::linear, "%", lin, 20.0f, "peak_reduction" },
        { "gain", "Gain", 0.0f, 100.0f, 40.0f, Taper::linear, "%", lin, 20.0f, "opto_gain" },
        { "mode", "Mode", 0.0f, 1.0f, 0.0f, Taper::integer, "", lin, 20.0f, "opto_mode" },
        { "r37", "R37", 0.0f, 100.0f, 50.0f, Taper::linear, "%", lin, 20.0f, "r37" },
        { "opto_cell", "Opto cell", 0.0f, 1.0f, 1.0f, Taper::integer, "", lin, 20.0f, "opto_cell" },
        { "mix", "Mix", 0.0f, 100.0f, 100.0f, Taper::linear, "%", lin, 20.0f, "mix" },
    };
    b.params[mode].choices = "Compress|Limit";
    b.params[optoCell].choices = "Classic|Fast";
    b.tailPolicy = TailPolicy::crossfade;
    return b;
}

double OptoCompressor::f1k (double ms) const noexcept
{
    // 1 - 0.05^(1 / (rate x ms / 1000)); 0 ms is its limit, 1
    return ms <= 0.0 ? 1.0 : 1.0 - std::pow (0.05, 1.0 / (osRate * ms * 0.001));
}

namespace
{
struct Coeffs
{
    double a0, a1, a2, b1, b2;
};

Coeffs lowShelfCoeffs (double fk, double gainDb, double q) noexcept
{
    const double w0 = fk * 2.0 * pi, sw = std::sin (w0), cw = std::cos (w0);
    const double g1 = std::pow (10.0, gainDb / 20.0), g0 = g1 - 1.0;
    const double g2 = (g1 * g1 + 1.0) / q - (g1 - 1.0) * (g1 - 1.0);
    const double ss = std::sqrt (std::max (g2, 0.0)) * sw;
    const double x1 = g1 + 1.0 + g0 * cw, x2 = g1 + 1.0 - g0 * cw, x3 = g0 - (g1 + 1.0) * cw;
    const double b1 = ((g1 + 1.0) * cw + g0) * -2.0 / (ss + x1);
    const double b2 = (x1 - ss) / (ss + x1);
    return { (x2 + ss) * g1 / (ss + x1), x3 * (g1 * 2.0) / (ss + x1), (x2 - ss) * g1 / (ss + x1), -b1, -b2 };
}

Coeffs highShelfCoeffs (double fk, double gainDb, double q) noexcept
{
    const double w0 = fk * 2.0 * pi, sw = std::sin (w0), cw = std::cos (w0);
    const double g1 = std::pow (10.0, gainDb / 20.0), g0 = g1 - 1.0;
    const double g2 = (g1 * g1 + 1.0) / q - (g1 - 1.0) * (g1 - 1.0);
    const double ss = std::sqrt (std::max (g2, 0.0)) * sw;
    const double x1 = g1 + 1.0 - g0 * cw, x2 = g1 + 1.0 + g0 * cw, x3 = g0 + (g1 + 1.0) * cw;
    const double b1 = (g0 - (g1 + 1.0) * cw) * 2.0 / (ss + x1);
    const double b2 = (x1 - ss) / (ss + x1);
    return { (x2 + ss) * g1 / (ss + x1), x3 * (g1 * -2.0) / (ss + x1), (x2 - ss) * g1 / (ss + x1), -b1, -b2 };
}

Coeffs peakCoeffs (double fk, double gainDb) noexcept
{
    const double w0 = fk * 2.0 * pi, sw = std::sin (w0), cw = std::cos (w0);
    const double g1 = std::pow (10.0, gainDb / 20.0);
    const double x1 = ((fk * 2.0 + 1.0) * 0.187 / (1.0 - fk * 2.0) + 0.81) * sw / 0.42;
    const double x2 = x1 / g1, x3 = x1 * g1;
    const double b1 = cw * -2.0 / (x2 + 1.0), b2 = (1.0 - x2) / (x2 + 1.0);
    return { (x3 + 1.0) / (x2 + 1.0), cw * -2.0 / (x2 + 1.0), (1.0 - x3) / (x2 + 1.0), -b1, -b2 };
}

/** Asymmetric tube saturation: a 1.3-power curve on the positive half, gentler below. */
double saturate (double x) noexcept { return x >= 0.0 ? x / (std::pow (x * 0.05, 1.3) + 1.0) : x / (1.0 - x * 0.005); }
} // namespace

void OptoCompressor::designFilters (double r47) noexcept
{
    const auto set = [] (std::array<Biquad, 2>& bq, const Coeffs& c)
    {
        for (auto& b : bq)
        {
            b.a0 = c.a0;
            b.a1 = c.a1;
            b.a2 = c.a2;
            b.b1 = c.b1;
            b.b2 = c.b2;
        }
    };
    set (lowShelf, lowShelfCoeffs (10.0 / osRate, -9.0, 0.5));
    set (highShelf, highShelfCoeffs (std::min (17000.0, 0.45 * osRate) / osRate, -6.0, 0.3));
    set (peak, peakCoeffs (220.0 / osRate, r47 * -13.0 * 0.5));
    set (bumpShelf, lowShelfCoeffs (43.0 / osRate, 30.0, 0.6));
    r47Shown = r47;
}

void OptoCompressor::prepareCore()
{
    rmsK = f1k (36.0);
    atkK = f1k (0.0);
    relK = f1k (20.0);
    lvlAtk = f1k (0.0);
    lvlRel = f1k (20.0);
    l1A = f1k (35000.0);
    l1R = f1k (9000.0);
    l2A = f1k (1400.0);
    l2R = f1k (900.0);
    l3A = f1k (1100.0);
    l3R = f1k (12000.0);
    l4R = f1k (70.0);
    dynA = f1k (15.0);
    dynR = f1k (2.0);
}

void OptoCompressor::resetCore() noexcept
{
    for (auto* bq : { &lowShelf, &highShelf, &peak, &bumpShelf })
        for (auto& b : *bq)
            b.clear();
    rmsL = rmsR = grFilter = scLevel = bLevel = dyn = 0.0;
    gr1 = gr2 = gr3 = gr4 = 1.0;
    prSmooth = static_cast<double> (getParam (peakReduction)) * 0.01;
    designFilters (1.0 - static_cast<double> (getParam (r37)) * 0.01);
    updateCore (1);
    outGain = outGainTarget;
    outStep = 0.0;
}

void OptoCompressor::updateCore (int n) noexcept
{
    // Peak reduction moves the whole gain law: glide it per block (~20 ms)
    const double pr = static_cast<double> (getParam (peakReduction)) * 0.01;
    prSmooth += (pr - prSmooth) * (1.0 - std::exp (-static_cast<double> (n) / (0.02 * osRate * 0.5)));
    grA = (prSmooth * 1.03 - 0.03) * -49.0;
    thrDb = grA + 47.0;
    thrLin = std::pow (10.0, thrDb / 20.0);
    grB = std::pow (2.0, 1.0 - prSmooth) + 1.2;
    grC = std::log10 (grB);
    grD = std::pow (10.0, grA / 20.0);
    prK = prSmooth;

    const bool limit = getParam (mode) >= 0.5f;
    ratioLaw = limit ? 1.3 : 1.2;
    logRatio = std::log10 (ratioLaw);
    expo = limit ? 0.94 : 0.79;
    classic = getParam (optoCell) < 0.5f;

    const double r47 = 1.0 - static_cast<double> (getParam (r37)) * 0.01;
    if (std::abs (r47 - r47Shown) > 1.0e-4)
        designFilters (r47);

    // The hardware's gain taper, ramped across the block
    const double g = static_cast<double> (getParam (gain)) * 0.01;
    outGainTarget = std::pow ((std::pow (24.0, g) - 1.0) / 23.0, 1.35) * 24.0;
    outStep = (outGainTarget - outGain) / static_cast<double> (2 * std::max (1, n));
}

double OptoCompressor::gainReductionStage (double input) noexcept
{
    if (input < gr1)
        gr1 += (input - gr1) * l1A;
    else
        gr1 += (input - gr1) * l1R;
    gr1 = std::max (gr1, 0.7);

    if (input < gr2)
        gr2 += (input - gr2) * l2A;
    else
        gr2 += (std::min (input, gr1) - gr2) * l2R;
    gr2 = std::max (gr2, 0.4);

    if (input < gr4)
        gr3 += (input - gr3) * l3A;
    else
        gr3 += (input - gr3) * l3R;

    double sv = (gr3 - 0.5) * 2.0;
    double maxGr = input * 12.0;
    if (! classic)
    {
        sv /= 5.5;
        maxGr = input * 6.0;
        dyn = 0.9;
    }
    const double dynAtk = f1k (70.0 * std::max (0.3, sv));
    if (input < gr4)
    {
        if (input + 0.0001 < gr4)
            dyn += (1.0 - dyn) * dynA;
        gr4 += (input - gr4) * dynAtk * dyn;
        if (gr4 >= maxGr)
            gr4 = maxGr;
    }
    else
    {
        dyn += (0.0 - dyn) * dynR;
        gr4 += (std::min (input, gr2) - gr4) * l4R;
    }
    return gr4;
}

double OptoCompressor::tickCore (double& left, double& right) noexcept
{
    const double inL = left, inR = right;
    double scL = peak[0].tick (highShelf[0].tick (lowShelf[0].tick (keyed ? keyLeft : inL)));
    double scR = peak[1].tick (highShelf[1].tick (lowShelf[1].tick (keyed ? keyRight : inR)));

    rmsL += (scL * scL - rmsL) * rmsK;
    rmsR += (scR * scR - rmsR) * rmsK;
    const double lvL = std::sqrt (rmsL) * 0.25 + std::abs (scL) * 0.75;
    const double lvR = std::sqrt (rmsR) * 0.25 + std::abs (scR) * 0.75;
    const double lvMax = std::max ({ lvL, lvR, 1.0e-10 });

    const double lvDb = 20.0 * std::log10 (lvMax) - grA;
    const double valueDb = std::log10 (std::pow (grB, lvDb) + 1.0) / grC + grA;
    const double grLevel = (std::pow (10.0, valueDb / 20.0) - grD) / lvMax;
    grFilter += (grLevel - grFilter) * (grLevel > grFilter ? atkK : relK);

    scL *= grFilter;
    scR *= grFilter;
    const double bL = bumpShelf[0].tick (scL);
    const double bR = bumpShelf[1].tick (scR);
    const double lvSc = std::max ({ std::abs (scL), std::abs (scR), 1.0e-10 });
    const double lvB = std::max ({ std::abs (bL), std::abs (bR), 1.0e-10 });
    scLevel += (lvSc - scLevel) * (lvSc > scLevel ? lvlAtk : lvlRel);
    bLevel += (lvB - bLevel) * (lvB > bLevel ? lvlAtk : lvlRel);

    const double v1 = 20.0 * std::log10 (std::max (bLevel, 1.0e-30));
    const double v2 = std::log10 (std::pow (ratioLaw, v1 - thrDb) + 1.0);
    const double v3 = std::pow (10.0, (v2 / logRatio + thrDb) / 20.0);
    const double v4 = thrLin / v3 * scLevel;
    const double v5 = std::pow (grD / (grD + v4), expo);
    const double gr = gainReductionStage (v5);

    const double gainScale = prK * prK * 14.0 + 1.0;
    const double dX1 = saturate (inL) - inL, dX2 = saturate (inR) - inR;
    const double y1 = inL * gr * gainScale, y2 = inR * gr * gainScale;
    const double dY1 = saturate (y1) - y1, dY2 = saturate (y2) - y2;
    const double dGr = std::max ((1.0 - std::pow (gr * 0.98, 0.1)) * 18.0, 0.0);

    outGain += outStep;
    left = ((dY1 * 0.5 + dX1 * 0.5) * dGr + inL) * gr * outGain;
    right = ((dY2 * 0.5 + dX2 * 0.5) * dGr + inR) * gr * outGain;
    return std::max (0.0, -20.0 * std::log10 (std::max (gr, 1.0e-6)));
}

} // namespace tubarig
