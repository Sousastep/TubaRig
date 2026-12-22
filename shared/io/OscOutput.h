// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "shared/io/MidiDevices.h"
#include "engine/graph/Engine.h"
#include "engine/io/Osc.h"

#include <yup_core/yup_core.h>

#include <atomic>
#include <thread>

namespace tubarig
{

/** OSC out (PLAN_MIDI_OSC.md 10c): a sender thread drains the OSC Send blocks' queue every
    2 ms, encodes each message (engine/io/Osc) and sends it with a yup::DatagramSocket to the
    block's host and port. The monitor shows one entry per destination ("OSC 127.0.0.1:9000")
    once something has been sent there. */
class OscOutput
{
public:
    explicit OscOutput (Engine& engine);
    ~OscOutput();

    /** Main thread: drains the sent-message log into the monitor. Returns how many arrived. */
    int pollUi();
    const std::vector<MidiDevices::MonitorDevice>& getMonitor() const noexcept { return monitor; }
    /** Messages that couldn't be sent (unknown host, network down). Any thread. */
    int getFailures() const noexcept { return failures.load (std::memory_order_relaxed); }

private:
    void run();

    Engine& engine;
    OscOutQueue queue;               // audio thread -> sender
    SpscQueue<OscOutRequest, 512> log;  // sender -> UI
    std::vector<MidiDevices::MonitorDevice> monitor;
    std::atomic<int> failures { 0 };
    std::atomic<bool> stop { false };
    std::thread thread;
};

} // namespace tubarig
