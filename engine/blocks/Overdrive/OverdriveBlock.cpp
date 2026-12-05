// SPDX-License-Identifier: GPL-2.0-or-later
#include "OverdriveBlock.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace tubarig
{

namespace
{
constexpr auto lin = SmoothMode::linear;
constexpr auto mul = SmoothMode::multiplicative;
constexpr double pi = 3.141592653589793;
} // namespace

BlockInfo OverdriveBlock::info() const
{
    BlockInfo b;
    b.type = "Overdrive";
    b.variant = variantName();
    b.inputs = { { "in", PortSpec::autoChannels }, PortSpec::modulation ("drive") };
    b.outputs = { { "out", PortSpec::autoChannels } };
    b.params = {
        driveSpec(),
        { "emphasis_db", "Pre-emphasis", -12.0f, 12.0f, 0.0f, Taper::linear, "dB", lin, 20.0f, "emphasis" },
        { "mid_db", "Mid trim", -12.0f, 12.0f, 0.0f, Taper::linear, "dB", lin, 20.0f, "mid" },
        { "mid_hz", "Mid freq", 200.0f, 3000.0f, 800.0f, Taper::logarithmic, "Hz", mul, 20.0f, "mid_hz" },
        { "tone_hz", "Tone", 500.0f, 20000.0f, toneDefaultHz(), Taper::logarithmic, "Hz", mul, 20.0f, "tone" },
        { "mix", "Mix", 0.0f, 100.0f, 100.0f, Taper::linear, "%", lin, 20.0f, "mix" },
        { "mod_db", "Mod depth", -24.0f, 24.0f, 12.0f, Taper::linear, "dB", lin, 20.0f, "mod_depth" },
    };
    for (auto& p : variantParams())
        b.params.push_back (p);
    b.tailPolicy = TailPolicy::crossfade;
    b.latencyMeasurable = latencyMeasurable();
    return b;
}

void OverdriveBlock::prepare (double sampleRate, int maxBlockSize)
{
    yup::HalfbandOversamplerDesign design;
    design.filterType = yup::HalfbandFilterType::polyphaseIIR;
    os.prepare (sampleRate, maxPortChannels, maxBlockSize, design);
    latency = os.getLatencyInSamples() + coreLatency (sampleRate);

    osRate = sampleRate * oversampling;
    toneK = 1.0 - std::exp (-1.0 / (0.02 * osRate));

    preEmphasis.prepare (sampleRate, yup::FilterMode::highshelf);
    deEmphasis.prepare (sampleRate, yup::FilterMode::highshelf);
    midBand.prepare (sampleRate, yup::FilterMode::peak);
    mixSmoother.prepare (sampleRate, 20.0f);
    mixSmoother.reset (getParam (mix) * 0.01f);

    for (auto& ring : dryRing)
        ring.assign (static_cast<std::size_t> (latency + 1), 0.0f);
    modGain.assign (static_cast<std::size_t> (maxBlockSize * oversampling), 1.0f);
    modDbSmoother.prepare (sampleRate, 20.0f);

    prepareCore (osRate);

    // Start every smoother at its value
    const float emph = getParam (emphasisDb);
    preEmphasis.setTarget (emphasisHz, 0.7071f, emph);
    deEmphasis.setTarget (emphasisHz, 0.7071f, -emph);
    midBand.setTarget (getParam (midHz), 0.7f, getParam (midDb));
    preEmphasis.snap();
    deEmphasis.snap();
    midBand.snap();
    const double g = std::tan (pi * std::min (static_cast<double> (getParam (toneHz)), osRate * 0.45) / osRate);
    toneG = toneTarget = g / (1.0 + g);
    updateCore (oversampling);
    reset();
}

void OverdriveBlock::reset() noexcept
{
    os.reset();
    preEmphasis.reset();
    deEmphasis.reset();
    midBand.reset();
    for (int ch = 0; ch < maxPortChannels; ++ch)
    {
        toneZ[ch] = 0.0;
        std::fill (dryRing[ch].begin(), dryRing[ch].end(), 0.0f);
    }
    ringPos = 0;
    lastModDb = 0.0;
    modDbSmoother.reset (getParam (modDb));
    resetCore();
}

void OverdriveBlock::process (AudioPorts& audio, ControlPorts&, int n) noexcept
{
    const auto& in = *audio.inputs[0];
    const float* mod = audio.numInputs > 1 ? audio.inputs[1]->channel (0) : nullptr;
    auto& out = *audio.outputs[0];
    const int channels = out.getNumChannels();
    const int nOs = n * oversampling;

    for (int ch = 0; ch < channels; ++ch)
        std::memcpy (out.channel (ch), in.channel (ch), sizeof (float) * static_cast<std::size_t> (n));

    // Targets, once per block
    const float emph = getParam (emphasisDb);
    preEmphasis.setTarget (emphasisHz, 0.7071f, emph);
    deEmphasis.setTarget (emphasisHz, 0.7071f, -emph);
    midBand.setTarget (getParam (midHz), 0.7f, getParam (midDb));
    mixSmoother.setTarget (getParam (mix) * 0.01f);
    {
        const double g = std::tan (pi * std::min (static_cast<double> (getParam (toneHz)), osRate * 0.45) / osRate);
        toneTarget = g / (1.0 + g);
    }
    updateCore (nOs);

    // The drive mod: dB per base-rate sample, interpolated across its oversampled samples
    modDbSmoother.setTarget (getParam (modDb));
    for (int i = 0; i < n; ++i)
    {
        const float depth = modDbSmoother.next();
        const double m = mod != nullptr ? static_cast<double> (std::clamp (mod[i], 0.0f, 1.0f)) : 0.0;
        const double target = static_cast<double> (depth) * m;
        for (int k = 0; k < oversampling; ++k)
        {
            const double d = lastModDb + (target - lastModDb) * static_cast<double> (k + 1) / oversampling;
            modGain[static_cast<std::size_t> (i * oversampling + k)] = d == 0.0 ? 1.0f : static_cast<float> (std::exp (d * 0.11512925464970229));
        }
        lastModDb = target;
    }
    driveMod = modGain.data();

    // Pre-emphasis at the base rate, in control sub-blocks
    for (int pos = 0; pos < n; pos += PassFilter::maxSub)
    {
        const int len = std::min (PassFilter::maxSub, n - pos);
        preEmphasis.advance (len);
        for (int ch = 0; ch < channels; ++ch)
            preEmphasis.process (ch, out.channel (ch) + pos, len);
    }

    // Nonlinear core and tone, oversampled
    os.upsample (out.channels(), channels, n);
    float* osData[maxPortChannels] {};
    for (int ch = 0; ch < channels; ++ch)
        osData[ch] = os.getOversampledChannelData (ch);
    processCore (osData, channels, nOs);
    for (int i = 0; i < nOs; ++i)
    {
        toneG += (toneTarget - toneG) * toneK;
        for (int ch = 0; ch < channels; ++ch)
        {
            const double x = static_cast<double> (osData[ch][i]);
            const double v = (x - toneZ[ch]) * toneG;
            const double y = v + toneZ[ch];
            toneZ[ch] = y + v;
            osData[ch][i] = static_cast<float> (y);
        }
    }
    os.downsample (out.channels(), channels, n);

    // De-emphasis and mid trim at the base rate
    for (int pos = 0; pos < n; pos += PassFilter::maxSub)
    {
        const int len = std::min (PassFilter::maxSub, n - pos);
        deEmphasis.advance (len);
        midBand.advance (len);
        for (int ch = 0; ch < channels; ++ch)
        {
            deEmphasis.process (ch, out.channel (ch) + pos, len);
            midBand.process (ch, out.channel (ch) + pos, len);
        }
    }

    // Mix with the dry input, delayed by the oversampler's latency
    const int ringSize = latency + 1;
    for (int i = 0; i < n; ++i)
    {
        const float m = mixSmoother.next();
        const int readPos = (ringPos + 1) % ringSize;  // oldest = latency samples ago
        for (int ch = 0; ch < channels; ++ch)
        {
            auto& ring = dryRing[ch];
            ring[static_cast<std::size_t> (ringPos)] = in.channel (ch)[i];
            const float dry = ring[static_cast<std::size_t> (readPos)];
            float& o = out.channel (ch)[i];
            o = dry + (o - dry) * m;
        }
        ringPos = readPos;
    }
}

//==============================================================================
ParamSpec SimperOverdrive::driveSpec() const
{
    return { "drive_db", "Drive", -24.0f, 36.0f, 0.0f, Taper::linear, "dB", lin, 20.0f, "drive" };
}

std::vector<ParamSpec> SimperOverdrive::variantParams() const
{
    return {
        { "gain_db", "Op-amp gain", 0.0f, 40.0f, 20.0f, Taper::linear, "dB", lin, 20.0f, "" },
        { "tight_hz", "Tight", 10.0f, 1000.0f, 130.0f, Taper::logarithmic, "Hz", mul, 20.0f, "" },
        { "asym", "Asymmetry", 0.0f, 100.0f, 0.0f, Taper::linear, "%", lin, 20.0f, "" },
    };
}

void SimperOverdrive::updateCore (int) noexcept
{
    core.setParams (static_cast<double> (getParam (driveDb)), static_cast<double> (getParam (gainDb)),
                   static_cast<double> (getParam (tightHz)), static_cast<double> (getParam (asym)));
}

void SimperOverdrive::processCore (float* const* ch, int numCh, int n) noexcept
{
    // Mod drive goes in like drive_db, and comes out through a makeup as Simper's level match does
    for (int c = 0; c < numCh; ++c)
        for (int i = 0; i < n; ++i)
            ch[c][i] *= driveMod[i];
    core.process (ch, numCh, n);
    for (int c = 0; c < numCh; ++c)
        for (int i = 0; i < n; ++i)
            ch[c][i] /= driveMod[i];
}

//==============================================================================
ParamSpec TapeOverdrive::driveSpec() const
{
    return { "drive_db", "Input", -24.0f, 12.0f, 0.0f, Taper::linear, "dB", lin, 20.0f, "drive" };
}

std::vector<ParamSpec> TapeOverdrive::variantParams() const
{
    return {
        { "tilt", "Tilt", -100.0f, 100.0f, 0.0f, Taper::linear, "%", lin, 20.0f, "" },
        { "shape", "Shape", -100.0f, 100.0f, 0.0f, Taper::linear, "%", lin, 20.0f, "" },
        { "flutter_ms", "Flutter", 0.0f, 10.0f, 0.0177f, Taper::logarithmic, "ms", lin, 20.0f, "" },
        { "flutter_hz", "Flutter speed", 0.01f, 140.0f, 17.6f, Taper::logarithmic, "Hz", mul, 20.0f, "" },
        { "bias", "Bias", -100.0f, 100.0f, 0.0f, Taper::linear, "%", lin, 20.0f, "" },
        { "head_bump", "Head bump", 0.0f, 100.0f, 50.0f, Taper::linear, "%", lin, 20.0f, "" },
        { "head_hz", "Head bump freq", 25.0f, 200.0f, 68.75f, Taper::logarithmic, "Hz", mul, 20.0f, "" },
        { "clip_db", "Into clipper", -24.0f, 6.0f, 0.0f, Taper::linear, "dB", lin, 20.0f, "" },
    };
}

void TapeOverdrive::updateCore (int numOversampled) noexcept
{
    TapeCore::Params p;
    p.inputDb = static_cast<double> (getParam (driveDb));
    p.tiltPct = static_cast<double> (getParam (tilt));
    p.shapePct = static_cast<double> (getParam (shape));
    p.flutterMs = static_cast<double> (getParam (flutterMs));
    p.flutterHz = static_cast<double> (getParam (flutterHz));
    p.biasPct = static_cast<double> (getParam (biasPct));
    p.headBumpPct = static_cast<double> (getParam (headBump));
    p.headHz = static_cast<double> (getParam (headHz));
    p.outputDb = static_cast<double> (getParam (clipDb));
    core.setParams (p, numOversampled);
}

void TapeOverdrive::processCore (float* const* ch, int numCh, int n) noexcept
{
    for (int c = 0; c < numCh; ++c)
        for (int i = 0; i < n; ++i)
            ch[c][i] *= driveMod[i];
    core.process (ch, numCh, n);
}

} // namespace tubarig
