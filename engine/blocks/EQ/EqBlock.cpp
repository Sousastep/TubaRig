// SPDX-License-Identifier: GPL-2.0-or-later
#include "EqBlock.h"

#include <cstring>

namespace tubarig
{

BlockInfo EqBlock::info() const
{
    constexpr auto lin = SmoothMode::linear;
    constexpr auto mul = SmoothMode::multiplicative;
    BlockInfo b;
    b.type = "EQ";
    b.inputs = { { "in", PortSpec::autoChannels } };
    b.outputs = { { "out", PortSpec::autoChannels } };
    b.params = {
        { "hp_on", "High-pass", 0.0f, 1.0f, 0.0f, Taper::toggle, "", lin, 20.0f, "" },
        { "hp_hz", "HP freq", 20.0f, 1000.0f, 40.0f, Taper::logarithmic, "Hz", mul, 20.0f, "" },
        { "hp_24db", "HP 24 dB/oct", 0.0f, 1.0f, 0.0f, Taper::toggle, "", lin, 20.0f, "" },
        { "ls_hz", "Low shelf freq", 20.0f, 1000.0f, 100.0f, Taper::logarithmic, "Hz", mul, 20.0f, "" },
        { "ls_gain_db", "Low shelf", -18.0f, 18.0f, 0.0f, Taper::linear, "dB", lin, 20.0f, "" },
        { "ls_q", "Low shelf Q", 0.3f, 2.0f, 0.7071f, Taper::logarithmic, "", mul, 20.0f, "" },
        { "b1_hz", "Bell 1 freq", 30.0f, 10000.0f, 200.0f, Taper::logarithmic, "Hz", mul, 20.0f, "" },
        { "b1_gain_db", "Bell 1", -18.0f, 18.0f, 0.0f, Taper::linear, "dB", lin, 20.0f, "" },
        { "b1_q", "Bell 1 Q", 0.2f, 12.0f, 1.0f, Taper::logarithmic, "", mul, 20.0f, "" },
        { "b2_hz", "Bell 2 freq", 30.0f, 10000.0f, 800.0f, Taper::logarithmic, "Hz", mul, 20.0f, "" },
        { "b2_gain_db", "Bell 2", -18.0f, 18.0f, 0.0f, Taper::linear, "dB", lin, 20.0f, "" },
        { "b2_q", "Bell 2 Q", 0.2f, 12.0f, 1.0f, Taper::logarithmic, "", mul, 20.0f, "" },
        { "b3_hz", "Bell 3 freq", 30.0f, 10000.0f, 2500.0f, Taper::logarithmic, "Hz", mul, 20.0f, "" },
        { "b3_gain_db", "Bell 3", -18.0f, 18.0f, 0.0f, Taper::linear, "dB", lin, 20.0f, "" },
        { "b3_q", "Bell 3 Q", 0.2f, 12.0f, 1.0f, Taper::logarithmic, "", mul, 20.0f, "" },
        { "hs_hz", "High shelf freq", 500.0f, 16000.0f, 5000.0f, Taper::logarithmic, "Hz", mul, 20.0f, "" },
        { "hs_gain_db", "High shelf", -18.0f, 18.0f, 0.0f, Taper::linear, "dB", lin, 20.0f, "" },
        { "hs_q", "High shelf Q", 0.3f, 2.0f, 0.7071f, Taper::logarithmic, "", mul, 20.0f, "" },
        { "lp_on", "Low-pass", 0.0f, 1.0f, 0.0f, Taper::toggle, "", lin, 20.0f, "" },
        { "lp_hz", "LP freq", 500.0f, 20000.0f, 12000.0f, Taper::logarithmic, "Hz", mul, 20.0f, "" },
        { "lp_24db", "LP 24 dB/oct", 0.0f, 1.0f, 0.0f, Taper::toggle, "", lin, 20.0f, "" },
    };
    b.tailPolicy = TailPolicy::crossfade;
    return b;
}

void EqBlock::prepare (double sampleRate, int)
{
    hp.prepare (sampleRate, true);
    lp.prepare (sampleRate, false);
    bands[0].prepare (sampleRate, yup::FilterMode::lowshelf);
    for (int i = 1; i <= 3; ++i)
        bands[i].prepare (sampleRate, yup::FilterMode::peak);
    bands[4].prepare (sampleRate, yup::FilterMode::highshelf);

    readTargets();
    hp.snap();
    lp.snap();
    for (auto& band : bands)
        band.snap();
}

void EqBlock::reset() noexcept
{
    hp.reset();
    lp.reset();
    for (auto& band : bands)
        band.reset();
}

void EqBlock::readTargets() noexcept
{
    hp.setTarget (getParam (hpOn) >= 0.5f, getParam (hpHz), getParam (hp24) >= 0.5f);
    lp.setTarget (getParam (lpOn) >= 0.5f, getParam (lpHz), getParam (lp24) >= 0.5f);
    for (int i = 0; i < numBands; ++i)
    {
        const int p = lsHz + 3 * i;
        bands[i].setTarget (getParam (p), getParam (p + 2), getParam (p + 1));
    }
}

void EqBlock::process (AudioPorts& audio, ControlPorts&, int n) noexcept
{
    const auto& in = *audio.inputs[0];
    auto& out = *audio.outputs[0];
    const int channels = out.getNumChannels();

    for (int ch = 0; ch < channels; ++ch)
        std::memcpy (out.channel (ch), in.channel (ch), sizeof (float) * static_cast<std::size_t> (n));

    readTargets();

    for (int pos = 0; pos < n; pos += PassFilter::maxSub)
    {
        const int len = std::min (PassFilter::maxSub, n - pos);
        hp.advance (len);
        lp.advance (len);
        for (auto& band : bands)
            band.advance (len);

        for (int ch = 0; ch < channels; ++ch)
        {
            float* d = out.channel (ch) + pos;
            hp.process (ch, d, len);
            for (auto& band : bands)
                band.process (ch, d, len);
            lp.process (ch, d, len);
        }
    }
}

} // namespace tubarig
