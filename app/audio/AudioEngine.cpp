// SPDX-License-Identifier: GPL-2.0-or-later
#include "AudioEngine.h"

#include <yup_audio_basics/yup_audio_basics.h>

#include <algorithm>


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
        enableRequiredChannels();
    }
    return error;
}

void AudioEngine::changeListenerCallback (yup::ChangeBroadcaster*)
{
    // A new device opens with its default outputs: switch the rig's pairs on there too
    auto* device = deviceManager.getCurrentAudioDevice();
    if (device != nullptr && device->getName() != enabledOnDevice)
        enableRequiredChannels();
    saveDeviceState();
}

std::vector<yup::String> AudioEngine::getOutputPairNames() const
{
    std::vector<yup::String> pairs;
    auto* device = deviceManager.getCurrentAudioDevice();
    if (device == nullptr)
        return pairs;
    const auto names = device->getOutputChannelNames();
    for (int first = 0; first + 1 < names.size(); first += 2)
    {
        auto text = yup::String (first + 1) + "-" + yup::String (first + 2);
        const auto a = names[first].trim(), b = names[first + 1].trim();
        const bool plain = a == yup::String (first + 1) || a == "Output " + yup::String (first + 1);  // no extra information
        if (a.isNotEmpty() && ! plain)
            text << "  " << a << " / " << b;
        pairs.push_back (text);
    }
    return pairs;
}

std::vector<yup::String> AudioEngine::getInputChannelNames() const
{
    std::vector<yup::String> channels;
    auto* device = deviceManager.getCurrentAudioDevice();
    if (device == nullptr)
        return channels;
    const auto names = device->getInputChannelNames();
    for (int ch = 0; ch < names.size(); ++ch)
    {
        auto text = yup::String (ch + 1);
        const auto a = names[ch].trim();
        const bool plain = a == yup::String (ch + 1) || a == "Input " + yup::String (ch + 1);  // no extra information
        if (a.isNotEmpty() && ! plain)
            text << "  " << a;
        channels.push_back (text);
    }
    return channels;
}

void AudioEngine::requireOutputPairs (std::vector<int> firstChannels)
{
    std::sort (firstChannels.begin(), firstChannels.end());
    firstChannels.erase (std::unique (firstChannels.begin(), firstChannels.end()), firstChannels.end());
    if (firstChannels == requiredPairs)
        return;
    requiredPairs = std::move (firstChannels);
    enableRequiredChannels();
}

void AudioEngine::requireInputChannels (std::vector<int> channels)
{
    std::sort (channels.begin(), channels.end());
    channels.erase (std::unique (channels.begin(), channels.end()), channels.end());
    if (channels == requiredInputs)
        return;
    requiredInputs = std::move (channels);
    enableRequiredChannels();
}

void AudioEngine::enableRequiredChannels()
{
    auto* device = deviceManager.getCurrentAudioDevice();
    if (device == nullptr)
        return;
    enabledOnDevice = device->getName();

    const auto wantedFrom = [] (const yup::BigInteger& active, int count, const std::vector<int>& required, int width)
    {
        auto wanted = active;
        for (const int first : required)
            for (int ch = first; ch < first + width; ++ch)
                if (ch >= 0 && ch < count)
                    wanted.setBit (ch);
        return wanted;
    };
    const auto outputs = wantedFrom (device->getActiveOutputChannels(), device->getOutputChannelNames().size(), requiredPairs, 2);
    const auto inputs = wantedFrom (device->getActiveInputChannels(), device->getInputChannelNames().size(), requiredInputs, 1);
    if (outputs == device->getActiveOutputChannels() && inputs == device->getActiveInputChannels())
        return;

    // The restart comes back through audioDeviceAboutToStart, which rebuilds the channel map
    auto setup = deviceManager.getAudioDeviceSetup();
    setup.useDefaultOutputChannels = false;
    setup.outputChannels = outputs;
    setup.useDefaultInputChannels = false;
    setup.inputChannels = inputs;
    deviceManager.setAudioDeviceSetup (setup, true);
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

    // Hardware channel -> packed callback index (see outputMap)
    const auto mapChannels = [] (const yup::BigInteger& active, int count, std::array<int, maxChannels>& map)
    {
        map.fill (-1);
        int packed = 0;
        for (int ch = 0; ch < std::min (count, maxChannels); ++ch)
            if (active[ch])
                map[static_cast<std::size_t> (ch)] = packed++;
        return std::min (count, maxChannels);
    };
    numHardwareInputs = mapChannels (device->getActiveInputChannels(), device->getInputChannelNames().size(), inputMap);
    numHardwareOutputs = mapChannels (device->getActiveOutputChannels(), device->getOutputChannelNames().size(), outputMap);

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

    // 2. MIDI input events -> MidiInputState (size 0: the device went away, its notes let go),
    //    listed in order for a take (PLAN_CAPTURE §2)
    MidiInBatch batch { midiBatch.data(), 0, 0 };
    if (auto* queues = midiQueues.load (std::memory_order_acquire))
        for (int slot = 0; slot < maxMidiInputs; ++slot)
            for (MidiInEvent e; (*queues)[static_cast<std::size_t> (slot)].pop (e);)
            {
                if (e.size == 0)
                    midiState->releaseDevice (slot);
                else
                    midiState->apply (slot, e);
                if (batch.count < static_cast<int> (midiBatch.size()))
                    midiBatch[static_cast<std::size_t> (batch.count++)] = { static_cast<std::uint8_t> (slot), e };
                else
                    ++batch.dropped;
            }

    // 3. Bindings, then the compiled Rig, on hardware-numbered channels (inactive ones are null:
    //    an Input reads silence, an Output on them sends nowhere)
    for (int ch = 0; ch < numHardwareInputs; ++ch)
    {
        const int packed = inputMap[static_cast<std::size_t> (ch)];
        hardwareIns[static_cast<std::size_t> (ch)] = packed >= 0 && packed < numInputChannels ? inputChannelData[packed] : nullptr;
    }
    for (int ch = 0; ch < numHardwareOutputs; ++ch)
    {
        const int packed = outputMap[static_cast<std::size_t> (ch)];
        hardwareOuts[static_cast<std::size_t> (ch)] = packed >= 0 && packed < numOutputChannels ? outputChannelData[packed] : nullptr;
    }
    engine.process (hardwareIns.data(), numHardwareInputs, hardwareOuts.data(), numHardwareOutputs, numSamples, &audioControllerState, midiState.get(), &batch);
}

} // namespace tubarig
