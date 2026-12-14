// SPDX-License-Identifier: GPL-2.0-or-later
#include "OscOutput.h"

#include <chrono>

namespace tubarig
{

OscOutput::OscOutput (Engine& e)
    : engine (e)
{
    engine.setOscOutQueue (&queue);
    thread = std::thread ([this] { run(); });
}

OscOutput::~OscOutput()
{
    engine.setOscOutQueue (nullptr);
    stop.store (true);
    if (thread.joinable())
        thread.join();
}

void OscOutput::run()
{
    yup::DatagramSocket socket (false);
    std::uint8_t packet[256];
    while (! stop.load (std::memory_order_relaxed))
    {
        for (OscOutRequest r; queue.pop (r);)
        {
            const int size = encodeOsc (r, packet, static_cast<int> (sizeof (packet)));
            if (size <= 0 || socket.write (yup::String (r.host.data()), r.port, packet, size) != size)
            {
                failures.fetch_add (1, std::memory_order_relaxed);
                continue;
            }
            log.push (r);
        }
        std::this_thread::sleep_for (std::chrono::milliseconds (2));
    }
}

int OscOutput::pollUi()
{
    int count = 0;
    for (OscOutRequest r; log.pop (r);)
    {
        ++count;
        const auto name = "OSC  " + yup::String (r.host.data()) + ":" + yup::String (static_cast<int> (r.port));
        auto it = std::find_if (monitor.begin(), monitor.end(), [&] (const auto& m) { return m.name == name; });
        if (it == monitor.end())
        {
            monitor.push_back ({ name, {} });
            it = monitor.end() - 1;
        }
        it->lines.push_back ("out  " + yup::String (describeOsc (r)));
        while (static_cast<int> (it->lines.size()) > MidiDevices::monitorLines)
            it->lines.pop_front();
    }
    return count;
}

} // namespace tubarig
