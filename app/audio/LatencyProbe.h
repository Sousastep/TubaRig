// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "shared/LoopbackProbe.h"

#include <yup_audio_devices/yup_audio_devices.h>

namespace tubarig
{

/** The loopback latency test on YUP's audio device (just latency). */
class LatencyProbe final : private yup::AudioIODeviceCallback
{
public:
    explicit LatencyProbe (yup::AudioDeviceManager& m)
        : manager (m)
    {
        manager.addAudioCallback (this);
    }
    ~LatencyProbe() override { manager.removeAudioCallback (this); }

    int getNumMeasurements() const noexcept { return probe.getNumMeasurements(); }
    int getMeasurement (int i) const noexcept { return probe.getMeasurement (i); }

private:
    void audioDeviceIOCallbackWithContext (const float* const* ins, int numIns, float* const* outs, int numOuts, int n,
                                           const yup::AudioIODeviceCallbackContext&) override
    {
        probe.process (ins, numIns, outs, numOuts, n);
    }
    void audioDeviceAboutToStart (yup::AudioIODevice* device) override { probe.prepare (device->getCurrentSampleRate()); }
    void audioDeviceStopped() override {}

    yup::AudioDeviceManager& manager;
    LoopbackProbe probe;
};

} // namespace tubarig
