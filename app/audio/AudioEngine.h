// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "app/io/GamepadInput.h"
#include "engine/io/ControllerState.h"

#include <yup_audio_devices/yup_audio_devices.h>

#include <atomic>

namespace tubarig
{

/** Step 1b audio: low-latency pass-through. The first active input (the tuba mic)
    goes to the first two active outputs; other outputs are silent. Each block also
    drains the gamepad queue into the audio thread's ControllerState, the path the
    binding engine will use in Step 5. */
class AudioEngine final : private yup::AudioIODeviceCallback
    , private yup::ChangeListener
{
public:
    explicit AudioEngine (GamepadQueue& gamepadQueue);
    ~AudioEngine() override;

    /** Opens the saved device (or the default one) and starts audio. With pass-through,
        device changes are saved as they happen. Main thread. */
    yup::String start (bool withPassThrough = true);

    /** Saves the current device setup. Main thread. */
    void saveDeviceState() const;

    yup::AudioDeviceManager& getDeviceManager() noexcept { return deviceManager; }

    /** Peak level of the input since the last call, 0..1+. Any thread. */
    float takeInputPeak() noexcept { return inputPeak.exchange (0.0f, std::memory_order_relaxed); }
    float takeOutputPeak() noexcept { return outputPeak.exchange (0.0f, std::memory_order_relaxed); }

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

    yup::AudioDeviceManager deviceManager;
    GamepadQueue& gamepadQueue;
    ControllerState audioControllerState;  // audio thread only

    std::atomic<float> inputPeak { 0.0f };
    std::atomic<float> outputPeak { 0.0f };
    std::atomic<std::uint64_t> eventsDrained { 0 };
};

} // namespace tubarig
