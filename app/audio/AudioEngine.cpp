// SPDX-License-Identifier: GPL-2.0-or-later
#include "AudioEngine.h"

#include <yup_audio_basics/yup_audio_basics.h>

#include <algorithm>


namespace tubarig
{

namespace
{
const char* const monitorTag = "TUBARIG_MONITOR";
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
    started = true;

    const auto stateFile = getSettingsDirectory().getChildFile ("audio-device.xml");
    std::unique_ptr<yup::XmlElement> saved;
    if (stateFile.existsAsFile())
        saved = yup::parseXML (stateFile);

    // The monitor routing lives in the same file (a child the device manager ignores)
    if (saved != nullptr)
        if (auto* m = saved->getChildByName (monitorTag))
        {
            const auto outputs = m->getStringAttribute ("outputs", "auto");
            monitor.outputs = outputs == "auto" ? MonitorSettings::automatic
                            : outputs == "off"  ? MonitorSettings::off
                                                : std::max (0, outputs.getIntValue() / 2 * 2);
            monitor.toMain = m->getBoolAttribute ("toMain", false);
            monitor.levelDb = std::clamp (static_cast<float> (m->getDoubleAttribute ("levelDb", 0.0)), minMonitorDb, maxMonitorDb);
        }
    const bool hasDevice = saved != nullptr && saved->hasAttribute ("deviceType");

    // Mono mic in, stereo out by default; the device panel can change both
    auto error = deviceManager.initialise (1, 2, hasDevice ? saved.get() : nullptr, true);
    if (withPassThrough)
    {
        deviceManager.addAudioCallback (this);
        deviceManager.addChangeListener (this);  // save choices immediately, not only on quit
        applyMonitorRouting (true);
    }
    return error;
}

void AudioEngine::saveDeviceState() const
{
    auto xml = deviceManager.createStateXml();
    if (xml == nullptr)
        xml = std::make_unique<yup::XmlElement> ("DEVICESETUP");  // the monitor routing alone
    while (auto* old = xml->getChildByName (monitorTag))
        xml->removeChildElement (old, true);
    auto* m = xml->createNewChildElement (monitorTag);
    m->setAttribute ("outputs", monitor.outputs == MonitorSettings::automatic ? yup::String ("auto")
                              : monitor.outputs == MonitorSettings::off       ? yup::String ("off")
                                                                              : yup::String (monitor.outputs));
    m->setAttribute ("toMain", monitor.toMain);
    m->setAttribute ("levelDb", static_cast<double> (monitor.levelDb));

    const auto dir = getSettingsDirectory();
    dir.createDirectory();
    xml->writeTo (dir.getChildFile ("audio-device.xml"));
}

void AudioEngine::changeListenerCallback (yup::ChangeBroadcaster*)
{
    // A new device opens with its default outputs: switch the monitor pair on there too
    auto* device = deviceManager.getCurrentAudioDevice();
    const auto name = device != nullptr ? device->getName() : yup::String();
    applyMonitorRouting (name != monitorDeviceName);
    saveDeviceState();
}

void AudioEngine::setMonitorSettings (const MonitorSettings& settings)
{
    monitor = settings;
    monitor.levelDb = std::clamp (monitor.levelDb, minMonitorDb, maxMonitorDb);
    applyMonitorRouting (true);
    saveDeviceState();
}

int AudioEngine::getNumDeviceOutputs() const
{
    auto* device = deviceManager.getCurrentAudioDevice();
    return device != nullptr ? device->getOutputChannelNames().size() : 0;
}

int AudioEngine::resolveMonitorHardware() const
{
    const int outputs = getNumDeviceOutputs();
    if (outputs < 2)
        return -1;
    if (monitor.toMain)
        return 0;
    if (monitor.outputs == MonitorSettings::off)
        return -1;
    if (monitor.outputs == MonitorSettings::automatic)
        return outputs >= 4 ? 2 : -1;  // a 2-output device: muted, so the click never reaches FOH
    return monitor.outputs + 1 < outputs ? monitor.outputs : -1;
}

void AudioEngine::applyMonitorRouting (bool enableOutputs)
{
    engine.setMonitorLevelDb (monitor.levelDb);
    auto* device = deviceManager.getCurrentAudioDevice();
    monitorDeviceName = device != nullptr ? device->getName() : yup::String();
    int hardware = device != nullptr ? resolveMonitorHardware() : -1;

    if (hardware >= 0)
    {
        const auto active = device->getActiveOutputChannels();
        if (! active[hardware] || ! active[hardware + 1])
        {
            if (enableOutputs)
            {
                // Switch the pair's outputs on; the restart comes back here through the change listener
                auto setup = deviceManager.getAudioDeviceSetup();
                setup.useDefaultOutputChannels = false;
                setup.outputChannels = active;
                setup.outputChannels.setBit (hardware).setBit (hardware + 1);
                if (deviceManager.setAudioDeviceSetup (setup, true).isEmpty())
                {
                    applyMonitorRouting (false);
                    return;
                }
            }
            hardware = -1;  // switched off by the user (or couldn't be switched on): muted
        }
    }

    // The callback's outputs are the active ones, packed: index = active outputs below it
    int index = -1;
    if (hardware >= 0)
    {
        const auto active = device->getActiveOutputChannels();
        index = 0;
        for (int ch = 0; ch < hardware; ++ch)
            index += active[ch] ? 1 : 0;
    }
    monitorHardware = hardware;
    engine.setMonitorOutput (index);
    if (onMonitorRoutingChanged)
        onMonitorRoutingChanged();
}

yup::String AudioEngine::describeMonitorRouting() const
{
    const auto pair = [] (int first) { return "outputs " + yup::String (first + 1) + "-" + yup::String (first + 2); };
    if (monitorHardware >= 0)
        return (monitorHardware == 0 ? "main " : "") + pair (monitorHardware);

    const int outputs = getNumDeviceOutputs();
    if (outputs == 0)
        return "muted (no audio device)";
    if (monitor.outputs == MonitorSettings::off)
        return "muted (off)";
    if (monitor.outputs == MonitorSettings::automatic && outputs < 4)
        return "muted (" + yup::String (outputs) + "-output device; route to main 1-2 to hear it)";
    const int wanted = monitor.outputs == MonitorSettings::automatic ? 2 : monitor.outputs;
    if (wanted + 1 >= outputs)
        return "muted (the device has no " + pair (wanted) + ")";
    return "muted (" + pair (wanted) + " are switched off above)";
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
