// SPDX-License-Identifier: GPL-2.0-or-later
#include "VfxSendBlock.h"

#include <algorithm>
#include <cmath>

namespace tubarig
{

BlockInfo VfxSendBlock::info() const
{
    BlockInfo b;
    b.type = "VFX Send";
    b.inputs = { { "audio", PortSpec::autoChannels }, PortSpec::modulation ("mod") };
    b.params = {
        { "active", "Active", 0.0f, 1.0f, 1.0f, Taper::toggle, "", SmoothMode::linear, 20.0f, "active" },
        { "floor_db", "Floor", -80.0f, 0.0f, -44.0f, Taper::decibels, "dB", SmoothMode::none, 20.0f, "floor" },
        { "top_db", "Top", -80.0f, 0.0f, -7.0f, Taper::decibels, "dB", SmoothMode::none, 20.0f, "top" },
        { "attack_ms", "Attack", 0.1f, 500.0f, 10.0f, Taper::logarithmic, "ms", SmoothMode::none, 20.0f, "attack" },
        { "release_ms", "Release", 1.0f, 5000.0f, 200.0f, Taper::logarithmic, "ms", SmoothMode::none, 20.0f, "release" },
    };
    b.tailPolicy = TailPolicy::crossfade;
    b.modMeter = true;
    b.hasBypass = false;
    b.bypassParam = "active";
    return b;
}

void VfxSendBlock::prepare (double sampleRate, int maxBlockSize)
{
    sr = sampleRate;
    squares.assign (static_cast<std::size_t> (std::max (1L, std::lround (rmsSeconds * sr))), 0.0f);
    activeSmooth.prepare (sr, 20.0f);
    out.allocate (1, maxBlockSize);
    reset();
}

void VfxSendBlock::reset() noexcept
{
    std::fill (squares.begin(), squares.end(), 0.0f);
    squarePos = 0;
    sum = freshSum = 0.0;
    measureIn = 0;
    level = env = 0.0;
    activeSmooth.reset (getParam (active) >= 0.5f ? 1.0f : 0.0f);
    value.store (0.0f, std::memory_order_relaxed);
}

void VfxSendBlock::process (AudioPorts& audio, ControlPorts&, int n) noexcept
{
    activeSmooth.setTarget (getParam (active) >= 0.5f ? 1.0f : 0.0f);
    const double floorValue = static_cast<double> (getParam (floorDb));
    const double span = std::max (1.0, static_cast<double> (getParam (topDb)) - floorValue);  // Top stays above Floor
    const auto onePole = [this] (int p) { return 1.0 - std::exp (-1.0 / std::max (1.0, static_cast<double> (getParam (p)) * 0.001 * sr)); };
    const double up = onePole (attackMs), down = onePole (releaseMs);

    const ChannelBuffer& in = *audio.inputs[0];
    const float* l = in.channel (0);
    const float* r = in.channel (1);  // channel 0 again if mono
    const float* mod = audio.inputs[1]->channel (0);
    const double window = static_cast<double> (squares.size());

    float* o = out.channel (0);
    for (int i = 0; i < n; ++i)
    {
        const float x = std::max (std::abs (l[i]), std::abs (r[i]));
        const float square = x * x;
        sum += static_cast<double> (square) - static_cast<double> (squares[squarePos]);
        freshSum += static_cast<double> (square);
        squares[squarePos] = square;
        if (++squarePos == squares.size())
        {
            squarePos = 0;
            sum = freshSum;  // no rounding error builds up
            freshSum = 0.0;
        }
        if (--measureIn < 0)
        {
            measureIn = measureEvery - 1;
            const double db = 10.0 * std::log10 (std::max (sum, 0.0) / window + 1.0e-12);
            level = std::clamp ((db - floorValue) / span, 0.0, 1.0);
        }
        env += (level - env) * (level > env ? up : down);
        if (env < 1.0e-6)
            env = 0.0;  // (no denormals)
        o[i] = std::clamp (static_cast<float> (env) + mod[i], 0.0f, 1.0f) * activeSmooth.next();
    }
    getOutputMeter().add (out.channels(), 1, n);
    value.store (o[n - 1], std::memory_order_relaxed);
}

} // namespace tubarig
