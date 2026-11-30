// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <yup_audio_devices/yup_audio_devices.h>

#include <array>
#include <atomic>

namespace tubarig
{

/** Round-trip latency through a loopback cable (just latency). Sends a single-sample
    impulse on output channel 1 every 400 ms and finds it on input channel 1. The
    measured value is impulse-out to impulse-in, in samples, as Max's latency test does. */
class LatencyProbe final : private yup::AudioIODeviceCallback
{
public:
    static constexpr int maxMeasurements = 16;

    explicit LatencyProbe (yup::AudioDeviceManager& manager);
    ~LatencyProbe() override;

    int getNumMeasurements() const noexcept { return count.load (std::memory_order_acquire); }
    int getMeasurement (int i) const noexcept { return results[static_cast<std::size_t> (i)]; }
    float getLastPeak() const noexcept { return lastPeak.load (std::memory_order_relaxed); }

private:
    void audioDeviceIOCallbackWithContext (const float* const* inputChannelData,
                                           int numInputChannels,
                                           float* const* outputChannelData,
                                           int numOutputChannels,
                                           int numSamples,
                                           const yup::AudioIODeviceCallbackContext& context) override;
    void audioDeviceAboutToStart (yup::AudioIODevice* device) override;
    void audioDeviceStopped() override {}

    yup::AudioDeviceManager& manager;

    // audio thread
    std::int64_t sampleClock = 0;
    std::int64_t emittedAt = -1;
    std::int64_t nextEmit = 0;
    int period = 19200;

    std::array<int, maxMeasurements> results {};
    std::atomic<int> count { 0 };
    std::atomic<float> lastPeak { 0.0f };
};

} // namespace tubarig
