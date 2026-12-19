// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "app/io/GamepadInput.h"
#include "engine/graph/Engine.h"
#include "engine/io/ControllerState.h"
#include "engine/io/Midi.h"

#include <yup_audio_devices/yup_audio_devices.h>

#include <array>
#include <atomic>
#include <memory>
#include <vector>

namespace tubarig
{

/** The app's audio device side: opens the device, runs the Engine (the compiled Rig)
    in the device callback, and drains the gamepad queue into the audio thread's
    ControllerState each block (the binding engine reads it in Step 5). */
class AudioEngine final : private yup::AudioIODeviceCallback
    , private yup::ChangeListener
{
public:
    explicit AudioEngine (GamepadQueue& gamepadQueue);
    ~AudioEngine() override;

    /** Opens the saved device (or the default one) and starts audio. With pass-through,
        device changes are saved as they happen. Main thread. */
    yup::String start (bool withPassThrough = true);
    bool isStarted() const noexcept { return started; }

    /** Saves the current device setup. Main thread. */
    void saveDeviceState() const;

    /** The current device's output pairs for the Output block's selector: "1-2", "3-4", ...
        with the device's channel names when it has any ("3-4  Phones L / Phones R"). Empty
        without a device. Main thread. */
    std::vector<yup::String> getOutputPairNames() const;

    /** The current device's inputs for the Input block's selector, one per (mono) channel:
        "1", "2", ... with the device's channel names when it has any ("2  Mic 2"). Empty
        without a device. Main thread. */
    std::vector<yup::String> getInputChannelNames() const;

    /** The device outputs the rig's Output blocks send to (first channels of their pairs).
        Any of them the device has but hasn't switched on are switched on in the device setup,
        now and when a new device opens, so an Output on 3-4 sounds at once. Switching one off
        in the Audio settings panel afterwards is respected (until the rig or device changes).
        Main thread. */
    void requireOutputPairs (std::vector<int> firstChannels);

    /** The device inputs the rig's Input blocks read: switched on as requireOutputPairs does
        for outputs, so an Input on channel 3 hears it at once. Main thread. */
    void requireInputChannels (std::vector<int> channels);

    yup::AudioDeviceManager& getDeviceManager() noexcept { return deviceManager; }
    Engine& getEngine() noexcept { return engine; }

    /** The MIDI input queues, one per device slot (MidiDevices), drained each block into the
        MidiInputState the bindings read. Set before audio starts; null = no MIDI. */
    void setMidiQueues (std::array<MidiInQueue, maxMidiInputs>* queues) noexcept { midiQueues.store (queues, std::memory_order_release); }

    /** Number of gamepad events the audio thread has drained (for diagnostics). */
    std::uint64_t getGamepadEventsDrained() const noexcept { return eventsDrained.load (std::memory_order_relaxed); }

    static yup::File getSettingsDirectory();

    /** The device's input and output channel counts the engine is called with (hardware-
        numbered). Main thread, while audio runs. */
    int getNumHardwareInputs() const noexcept { return numHardwareInputs; }
    int getNumHardwareOutputs() const noexcept { return numHardwareOutputs; }

private:
    void audioDeviceIOCallbackWithContext (const float* const* inputChannelData,
                                           int numInputChannels,
                                           float* const* outputChannelData,
                                           int numOutputChannels,
                                           int numSamples,
                                           const yup::AudioIODeviceCallbackContext& context) override;
    void audioDeviceAboutToStart (yup::AudioIODevice* device) override;
    void audioDeviceStopped() override;
    void changeListenerCallback (yup::ChangeBroadcaster*) override;
    void enableRequiredChannels();

    Engine engine;  // before deviceManager: the device stops before the engine goes
    yup::AudioDeviceManager deviceManager;
    GamepadQueue& gamepadQueue;
    ControllerState audioControllerState;  // audio thread only
    std::atomic<std::array<MidiInQueue, maxMidiInputs>*> midiQueues { nullptr };
    std::unique_ptr<MidiInputState> midiState = std::make_unique<MidiInputState>();  // audio thread only
    std::array<MidiInRecord, 1024> midiBatch {};  // audio thread: this callback's events, as drained
    std::atomic<std::uint64_t> eventsDrained { 0 };
    bool started = false;

    // Output pairs and inputs the rig needs (main thread), and the device they were enabled on
    std::vector<int> requiredPairs, requiredInputs;
    yup::String enabledOnDevice;

    // The callback's channels are the device's active ones, packed; the engine addresses
    // hardware channels (Input `channel`, Output `first_channel`). Built in
    // audioDeviceAboutToStart (audio stopped): packed index per hardware channel, or -1.
    static constexpr int maxChannels = 64;
    std::array<int, maxChannels> inputMap {}, outputMap {};
    int numHardwareInputs = 0, numHardwareOutputs = 0;
    std::array<const float*, maxChannels> hardwareIns {};
    std::array<float*, maxChannels> hardwareOuts {};
};

} // namespace tubarig
