// SPDX-License-Identifier: GPL-2.0-or-later
#include "AudioEngine.h"

#include <yup_audio_basics/yup_audio_basics.h>


namespace tubarig
{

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
    started = true;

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

void AudioEngine::audioDeviceAboutToStart (yup::AudioIODevice* device)
{
    audioControllerState = {};
    const double rate = device->getCurrentSampleRate();
    const int block = device->getCurrentBufferSizeSamples();
    engine.prepare (rate, block);

    // Ableton Link (8f): a block's first sample reaches the speakers one buffer after the
    // callback plus the device's own output latency
    if (rate > 0.0)
        engine.setOutputLatencyMicros (1.0e6 * static_cast<double> (block + device->getOutputLatencyInSamples()) / rate);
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

    // 1. Gamepad events -> ControllerState (the bindings read it)
    GamepadEvent event;
    std::uint64_t drained = 0;
    while (gamepadQueue.pop (event))
    {
        audioControllerState.apply (event);
        ++drained;
    }
    if (drained > 0)
        eventsDrained.fetch_add (drained, std::memory_order_relaxed);

    // 2. Bindings, then the compiled Rig
    engine.process (inputChannelData, numInputChannels, outputChannelData, numOutputChannels, numSamples, &audioControllerState);
}

} // namespace tubarig
