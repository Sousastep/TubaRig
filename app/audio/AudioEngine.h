// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "app/io/GamepadInput.h"
#include "engine/graph/Engine.h"
#include "engine/io/ControllerState.h"

#include <yup_audio_devices/yup_audio_devices.h>

#include <atomic>
#include <functional>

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

    /** Where the monitor bus (the Metronome) goes (PLAN_TEMPO 8g). A hardware/venue setting,
        saved in audio-device.xml with the device, never in a rig or performance. */
    struct MonitorSettings
    {
        static constexpr int automatic = -1, off = -2;
        /** automatic (outputs 3-4 when the device has at least 4, else muted), off, or the
            first (0-based, even) hardware output of a pair. */
        int outputs = automatic;
        /** "Route monitor to main 1-2": the explicit opt-in that sends the monitor to the main
            outputs (FOH hears it), whatever `outputs` says. */
        bool toMain = false;
        float levelDb = 0.0f;  // monitor level trim
    };
    static constexpr float minMonitorDb = -40.0f, maxMonitorDb = 12.0f;

    MonitorSettings getMonitorSettings() const noexcept { return monitor; }
    /** Applies (enabling the pair's device outputs if needed) and saves. Main thread. */
    void setMonitorSettings (const MonitorSettings& settings);
    /** The hardware outputs the monitor goes to now (0-based first of the pair), or -1 = muted. */
    int getMonitorHardwareOutput() const noexcept { return monitorHardware; }
    /** How the monitor is routed now, for the settings window ("outputs 3-4", "muted: ..."). */
    yup::String describeMonitorRouting() const;
    /** Hardware outputs of the current device (0 if none). */
    int getNumDeviceOutputs() const;
    /** Called on the main thread after the monitor routing changed (the device or a setting). */
    std::function<void()> onMonitorRoutingChanged;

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
    void changeListenerCallback (yup::ChangeBroadcaster*) override;
    /** Resolves `monitor` for the current device and tells the engine. enableOutputs: turn on
        the pair's device outputs if they're off (first open, device change, setting change);
        otherwise an output the user switched off just mutes the monitor. */
    void applyMonitorRouting (bool enableOutputs);
    int resolveMonitorHardware() const;

    Engine engine;  // before deviceManager: the device stops before the engine goes
    yup::AudioDeviceManager deviceManager;
    GamepadQueue& gamepadQueue;
    ControllerState audioControllerState;  // audio thread only
    std::atomic<std::uint64_t> eventsDrained { 0 };
    bool started = false;
    MonitorSettings monitor;
    int monitorHardware = -1;
    yup::String monitorDeviceName;  // the device the routing was last applied to
};

} // namespace tubarig
