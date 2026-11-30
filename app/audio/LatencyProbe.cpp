// SPDX-License-Identifier: GPL-2.0-or-later
#include "LatencyProbe.h"

#include <cmath>
#include <cstring>

namespace tubarig
{

namespace
{
constexpr float impulseLevel = 0.5f;
constexpr float detectThreshold = 0.05f;
} // namespace

LatencyProbe::LatencyProbe (yup::AudioDeviceManager& m)
    : manager (m)
{
    manager.addAudioCallback (this);
}

LatencyProbe::~LatencyProbe()
{
    manager.removeAudioCallback (this);
}

void LatencyProbe::audioDeviceAboutToStart (yup::AudioIODevice* device)
{
    period = static_cast<int> (device->getCurrentSampleRate() * 0.4);
    sampleClock = 0;
    emittedAt = -1;
    nextEmit = period;  // let the device settle first
}

void LatencyProbe::audioDeviceIOCallbackWithContext (const float* const* inputChannelData,
                                                     int numInputChannels,
                                                     float* const* outputChannelData,
                                                     int numOutputChannels,
                                                     int numSamples,
                                                     const yup::AudioIODeviceCallbackContext&)
{
    const auto bytes = sizeof (float) * static_cast<std::size_t> (numSamples);
    for (int ch = 0; ch < numOutputChannels; ++ch)
        if (outputChannelData[ch] != nullptr)
            std::memset (outputChannelData[ch], 0, bytes);

    const float* in = (numInputChannels > 0) ? inputChannelData[0] : nullptr;
    float* out = (numOutputChannels > 0) ? outputChannelData[0] : nullptr;

    for (int i = 0; i < numSamples; ++i)
    {
        const auto now = sampleClock + i;

        if (in != nullptr && emittedAt >= 0)
        {
            const auto level = std::abs (in[i]);
            if (level > detectThreshold)
            {
                lastPeak.store (level, std::memory_order_relaxed);
                const auto n = count.load (std::memory_order_relaxed);
                if (n < maxMeasurements)
                {
                    results[static_cast<std::size_t> (n)] = static_cast<int> (now - emittedAt);
                    count.store (n + 1, std::memory_order_release);
                }
                emittedAt = -1;
            }
            else if (now - emittedAt > period / 2)
            {
                emittedAt = -1;  // missed: give up on this impulse
            }
        }

        if (now == nextEmit && out != nullptr)
        {
            out[i] = impulseLevel;
            emittedAt = now;
            nextEmit += period;
        }
    }

    sampleClock += numSamples;
}

} // namespace tubarig
