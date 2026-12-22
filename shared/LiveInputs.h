// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/core/Realtime.h"
#include "engine/graph/Engine.h"
#include "engine/io/ControllerState.h"
#include "engine/io/Midi.h"
#include "shared/io/GamepadInput.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>

namespace tubarig
{

/** The live part of an audio callback, shared by the app (AudioEngine) and the headless player:
    drains the gamepad and MIDI queues into the audio thread's state, then runs the Engine. */
class LiveInputs
{
public:
    explicit LiveInputs (GamepadQueue& queue) : gamepadQueue (queue) {}

    /** One queue per MIDI device slot (MidiDevices). Set before audio starts; null = no MIDI. */
    void setMidiQueues (std::array<MidiInQueue, maxMidiInputs>* queues) noexcept { midiQueues.store (queues, std::memory_order_release); }

    /** While audio is stopped: forget the gamepad (the app does on a device change). */
    void resetController() noexcept { controller = {}; }

    /** Number of gamepad events the audio thread has drained (for diagnostics). */
    std::uint64_t getGamepadEventsDrained() const noexcept { return eventsDrained.load (std::memory_order_relaxed); }

    /** Audio thread. Channels are hardware-numbered; null = inactive. */
    void process (Engine& engine, const float* const* ins, int numIns, float* const* outs, int numOuts, int n) noexcept TUBARIG_NONBLOCKING
    {
        MidiInBatch batch { midiBatch.data(), 0, 0 };
        drain (batch);
        engine.process (ins, numIns, outs, numOuts, n, &controller, midiState.get(), &batch);
    }

    /** Main thread, only while no audio thread runs (the player's interface is unplugged): keeps up
        with the gamepad and MIDI, so no full queue drops a release and leaves a button held. */
    void drainWhileStopped() noexcept
    {
        MidiInBatch batch { midiBatch.data(), 0, 0 };
        drain (batch);
    }

private:
    void drain (MidiInBatch& batch) noexcept TUBARIG_NONBLOCKING
    {
        // Gamepad events -> ControllerState (the bindings read it)
        GamepadEvent event;
        std::uint64_t drained = 0;
        while (gamepadQueue.pop (event))
        {
            controller.apply (event);
            ++drained;
        }
        if (drained > 0)
            eventsDrained.fetch_add (drained, std::memory_order_relaxed);

        // MIDI input events -> MidiInputState (size 0: the device went away, its notes let go),
        // listed in order for a take (PLAN_CAPTURE §2)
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
    }

    GamepadQueue& gamepadQueue;
    ControllerState controller;  // audio thread only
    std::atomic<std::array<MidiInQueue, maxMidiInputs>*> midiQueues { nullptr };
    std::unique_ptr<MidiInputState> midiState = std::make_unique<MidiInputState>();  // audio thread only
    std::array<MidiInRecord, 1024> midiBatch {};  // audio thread: this callback's events, as drained
    std::atomic<std::uint64_t> eventsDrained { 0 };
};

} // namespace tubarig
