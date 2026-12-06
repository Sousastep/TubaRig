// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "app/io/GamepadInput.h"
#include "engine/graph/Engine.h"
#include "engine/io/ControllerState.h"

#include <yup_audio_devices/yup_audio_devices.h>

#include <atomic>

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

    yup::AudioDeviceManager& getDeviceManager() noexcept { return deviceManager; }
    Engine& getEngine() noexcept { return engine; }

    /** Number of gamepad events the audio thread has drained (for diagnostics). */
    std::uint64_t getGamepadEventsDrained() const noexcept { return eventsDrained.load (std::memory_order_relaxed); }

    static yup::File getSettingsDirectory();

private:
    void audioDeviceIOCallbackWithContext (const float* const* inputChannelData,
                                           int numInputChannels,
                                           float* const* outputChannelData,
                                           int numOutputChannels,
                                           int numSamples,
                                           const yup::AudioIODeviceCallbackContext& context) override;
    void audioDeviceAboutToStart (yup::AudioIODevice* device) override;
    void audioDeviceStopped() override;
    void changeListenerCallback (yup::ChangeBroadcaster*) override { saveDeviceState(); }

    Engine engine;  // before deviceManager: the device stops before the engine goes
    yup::AudioDeviceManager deviceManager;
    GamepadQueue& gamepadQueue;
    ControllerState audioControllerState;  // audio thread only
    std::atomic<std::uint64_t> eventsDrained { 0 };
    bool started = false;
};

} // namespace tubarig
