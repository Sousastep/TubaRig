// SPDX-License-Identifier: GPL-2.0-or-later
#include "AudioEngine.h"

#include <yup_audio_basics/yup_audio_basics.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace tubarig
{

namespace
{
float peakOf (const float* data, int n) noexcept
{
    float peak = 0.0f;
    for (int i = 0; i < n; ++i)
        peak = std::max (peak, std::abs (data[i]));
    return peak;
}

void storeMax (std::atomic<float>& slot, float value) noexcept
{
    auto current = slot.load (std::memory_order_relaxed);
    while (value > current && ! slot.compare_exchange_weak (current, value, std::memory_order_relaxed))
    {
    }
}
} // namespace

AudioEngine::AudioEngine (GamepadQueue& queue)
    : gamepadQueue (queue)
{
}

AudioEngine::~AudioEngine()
{
    deviceManager.removeChangeListener (this);
    deviceManager.removeAudioCallback (this);
    deviceManager.closeAudioDevice();
}

yup::File AudioEngine::getSettingsDirectory()
{
    // YUP's userApplicationDataDirectory is ~/Library on macOS (as in JUCE)
    const auto base = yup::File::getSpecialLocation (yup::File::userApplicationDataDirectory);
#if YUP_MAC
    return base.getChildFile ("Application Support").getChildFile ("TubaRig");
#else
    return base.getChildFile ("TubaRig");
#endif
}

yup::String AudioEngine::start (bool withPassThrough)
{
    const auto stateFile = getSettingsDirectory().getChildFile ("audio-device.xml");
    std::unique_ptr<yup::XmlElement> saved;
    if (stateFile.existsAsFile())
        saved = yup::parseXML (stateFile);

    // Mono mic in, stereo out by default; the device panel can change both
    auto error = deviceManager.initialise (1, 2, saved.get(), true);
    if (withPassThrough)
    {
        deviceManager.addAudioCallback (this);
        deviceManager.addChangeListener (this);  // save choices immediately, not only on quit
    }
    return error;
}

void AudioEngine::saveDeviceState() const
{
    if (auto xml = deviceManager.createStateXml())
    {
        const auto dir = getSettingsDirectory();
        dir.createDirectory();
        xml->writeTo (dir.getChildFile ("audio-device.xml"));
    }
}

void AudioEngine::audioDeviceAboutToStart (yup::AudioIODevice*)
{
    audioControllerState = {};
}

void AudioEngine::audioDeviceStopped()
{
}

void AudioEngine::audioDeviceIOCallbackWithContext (const float* const* inputChannelData,
                                                    int numInputChannels,
                                                    float* const* outputChannelData,
                                                    int numOutputChannels,
                                                    int numSamples,
                                                    const yup::AudioIODeviceCallbackContext&)
{
    const yup::ScopedNoDenormals noDenormals;

    // 1. Gamepad events -> ControllerState (bindings will read this in Step 5)
    GamepadEvent event;
    std::uint64_t drained = 0;
    while (gamepadQueue.pop (event))
    {
        audioControllerState.apply (event);
        ++drained;
    }
    if (drained > 0)
        eventsDrained.fetch_add (drained, std::memory_order_relaxed);

    // 2. Pass-through: first input to the first two outputs
    const float* mic = (numInputChannels > 0) ? inputChannelData[0] : nullptr;
    const auto bytes = sizeof (float) * static_cast<std::size_t> (numSamples);

    for (int ch = 0; ch < numOutputChannels; ++ch)
    {
        if (outputChannelData[ch] == nullptr)
            continue;

        if (mic != nullptr && ch < 2)
            std::memcpy (outputChannelData[ch], mic, bytes);
        else
            std::memset (outputChannelData[ch], 0, bytes);
    }

    // 3. Meters
    if (mic != nullptr)
    {
        const auto peak = peakOf (mic, numSamples);
        storeMax (inputPeak, peak);
        if (numOutputChannels > 0)
            storeMax (outputPeak, peak);
    }
}

} // namespace tubarig
