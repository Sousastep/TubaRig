// SPDX-License-Identifier: GPL-2.0-or-later
#include "DelayBlock.h"
#include "EchoBlocks.h"

#include "engine/dsp/DelayFeedback.h"

#include <algorithm>
#include <cmath>

namespace tubarig
{

namespace
{
constexpr int sub = PassFilter::maxSub;
constexpr double minTimeMs = 1.0;  // >= sub + 3 samples at 44.1 kHz, so a sub-block never reads unwritten samples
} // namespace

BlockInfo DelayBlock::info() const
{
    constexpr auto lin = SmoothMode::linear;
    constexpr auto mul = SmoothMode::multiplicative;
    BlockInfo b;
    b.type = "Delay";
    b.variant = "Digital";
    b.inputs = { { "in", PortSpec::autoChannels } };
    b.outputs = { { "dry", PortSpec::autoChannels }, { "wet", PortSpec::autoChannels } };
    b.dryWetOutputs = true;
    b.params = {
        { "time_ms", "Time", static_cast<float> (minTimeMs), maxTimeMs, 375.0f, Taper::logarithmic, "ms", mul, 80.0f, "time" },
        delayfb::feedbackParam (34.0f),  // was 40 % linear (-8 dB)
        delayfb::barBoostParam(),
        { "hp_hz", "Feedback HP", 20.0f, 1000.0f, 80.0f, Taper::logarithmic, "Hz", mul, 20.0f, "hp" },
        { "lp_hz", "Feedback LP", 500.0f, 16000.0f, 5000.0f, Taper::logarithmic, "Hz", mul, 20.0f, "tone" },
        { "limit_db", "Feedback limit", -24.0f, 0.0f, -3.0f, Taper::linear, "dB", lin, 20.0f, "" },
        { "freeze", "Freeze", 0.0f, 1.0f, 0.0f, Taper::toggle, "", lin, 20.0f, "freeze" },
        delaySendParam(),
        tempo::syncParam(),
        tempo::subdivParam(),
        smoothUpParam(),
        smoothDownParam(),
    };
    b.tailPolicy = TailPolicy::ringOut;
    return b;
}

void DelayBlock::prepare (double sampleRate, int)
{
    sr = sampleRate;
    line.allocate (static_cast<int> (std::ceil (maxBufferMs * 0.001 * sr)) + sub + 8);
    timeGlide.snap (std::max (minTimeMs, static_cast<double> (getParam (timeMs))) * 0.001 * sr);
    hp.prepare (sr, yup::FilterMode::highpass);
    lp.prepare (sr, yup::FilterMode::lowpass);
    hp.setTarget (getParam (hpHz), 0.7071f, 0.0f);
    lp.setTarget (getParam (lpHz), 0.7071f, 0.0f);
    hp.snap();
    lp.snap();
    feedbackGain.prepare (sr, 20.0f);
    freezeAmount.prepare (sr, 20.0f);
    sendGain.prepare (sr, 20.0f);
    feedbackGain.reset (static_cast<float> (delayfb::loopGain (static_cast<double> (getParam (feedback)), static_cast<double> (getParam (barBoostDb)),
                                                              effectiveMs (noTempo) * 0.001, 2.0)));
    freezeAmount.reset (getParam (freeze) >= 0.5f ? 1.0f : 0.0f);
    sendGain.reset (dbToGainOrOff (getParam (delaySend)));
    limiterRelease = static_cast<float> (std::exp (-1.0 / (0.1 * sr)));  // 100 ms
    reset();
}

void DelayBlock::reset() noexcept
{
    line.clear();
    hp.reset();
    lp.reset();
    limiterEnv = 0.0f;
    loopLevel.reset();
    snapTime = true;  // the line is empty: start at the time, no glide
}

float DelayBlock::tailEstimateSeconds() const
{
    if (getParam (freeze) >= 0.5f)
        return 12.0f;
    const auto t = tempoMemo.context();
    const double period = effectiveMs (t) * 0.001;
    const auto g = static_cast<float> (std::min (0.999, delayfb::loopGain (static_cast<double> (getParam (feedback)), static_cast<double> (getParam (barBoostDb)),
                                                                        period, t.beatsPerBar * 60.0 / std::max (1.0, t.bpm))));
    const float repeats = g > 1.0e-4f ? 80.0f / (-20.0f * std::log10 (g)) : 1.0f;  // to -80 dB
    return std::min (12.0f, (repeats + 1.0f) * static_cast<float> (period));
}

double DelayBlock::effectiveMs (const TempoContext& t) const noexcept
{
    return tempo::syncedMs (getParam (sync) >= 0.5f, static_cast<double> (getParam (timeMs)), static_cast<int> (getParam (subdiv)), t, minTimeMs,
                            maxBufferMs);
}

void DelayBlock::process (AudioPorts& audio, ControlPorts& control, int n) noexcept
{
    const auto& in = *audio.inputs[0];
    auto& dryOut = *audio.outputs[0];
    auto& out = *audio.outputs[audio.numOutputs > 1 ? 1 : 0];  // the wet
    const int channels = out.getNumChannels();

    // The dry outlet is the input, untouched (delay_send acts only on what enters the delay)
    if (audio.numOutputs > 1)
        for (int ch = 0; ch < dryOut.getNumChannels(); ++ch)
            std::copy_n (in.channel (std::min (ch, in.getNumChannels() - 1)), n, dryOut.channel (ch));

    tempoMemo.store (*control.tempo);
    const double timeTarget = effectiveMs (*control.tempo) * 0.001 * sr;
    if (snapTime)
    {
        timeGlide.snap (timeTarget);
        snapTime = false;
    }
    timeGlide.setTimes (static_cast<double> (getParam (smoothUp)), static_cast<double> (getParam (smoothDown)), sr);
    hp.setTarget (getParam (hpHz), 0.7071f, 0.0f);
    lp.setTarget (getParam (lpHz), 0.7071f, 0.0f);
    const auto& tc = *control.tempo;
    const double bar = (tc.beatsPerBar > 0.0 ? tc.beatsPerBar : 4.0) * 60.0 / std::max (1.0, tc.bpm);
    feedbackGain.setTarget (static_cast<float> (delayfb::loopGain (static_cast<double> (getParam (feedback)), static_cast<double> (getParam (barBoostDb)),
                                                                   timeGlide.value() / sr, bar)));
    freezeAmount.setTarget (getParam (freeze) >= 0.5f ? 1.0f : 0.0f);
    sendGain.setTarget (dbToGainOrOff (getParam (delaySend)));
    const float ceiling = dbToGain (getParam (limitDb));

    for (int pos = 0; pos < n; pos += sub)
    {
        const int len = std::min (sub, n - pos);
        hp.advance (len);
        lp.advance (len);

        double times[sub];
        float fb[sub], frz[sub], snd[sub];
        for (int i = 0; i < len; ++i)
        {
            times[i] = timeGlide.next (timeTarget);
            fb[i] = feedbackGain.next();
            frz[i] = freezeAmount.next();
            snd[i] = sendGain.next();
        }

        // Read the delayed signal; everything read was written at least sub + 3 samples ago
        float wet[maxPortChannels][sub], loop[maxPortChannels][sub];
        for (int ch = 0; ch < channels; ++ch)
        {
            for (int i = 0; i < len; ++i)
                wet[ch][i] = loop[ch][i] = line.read (ch, i, times[i]);
            hp.process (ch, loop[ch], len);
            lp.process (ch, loop[ch], len);
        }

        for (int i = 0; i < len; ++i)
        {
            // Filters drop out of the loop while frozen, so the frozen sound holds its tone
            float peak = 0.0f;
            for (int ch = 0; ch < channels; ++ch)
            {
                float& v = loop[ch][i];
                v += (wet[ch][i] - v) * frz[i];
                peak = std::max (peak, std::abs (v));
            }

            // Linked peak limiter on what recirculates (after the feedback gain):
            // instant attack, 100 ms release
            const float fbGain = fb[i] + (1.0f - fb[i]) * frz[i];
            limiterEnv = std::max (peak * fbGain, limiterEnv * limiterRelease);
            const float loopGain = fbGain * (limiterEnv > ceiling ? ceiling / limiterEnv : 1.0f);
            const float inputGain = (1.0f - frz[i]) * snd[i];

            float linePeak = 0.0f;
            for (int ch = 0; ch < channels; ++ch)
            {
                const float x = in.channel (std::min (ch, in.getNumChannels() - 1))[pos + i];
                const float into = x * inputGain + loop[ch][i] * loopGain;
                line.write (ch, i, into);
                linePeak = std::max (linePeak, std::abs (into));
                out.channel (ch)[pos + i] = wet[ch][i];
            }
            loopLevel.add (static_cast<double> (linePeak), times[i]);
        }
        line.advance (len);
    }

    if (std::abs (limiterEnv) < 1.0e-20f)
        limiterEnv = 0.0f;
}

} // namespace tubarig
