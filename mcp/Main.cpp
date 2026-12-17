// SPDX-License-Identifier: GPL-2.0-or-later
// tubarig-mcp: a Model Context Protocol server (stdio) that lets an AI client (Claude Code,
// Claude Desktop, ...) read and edit the running TubaRig app (PLAN_AI_CONTROL.md). It finds the
// app through control.json in TubaRig's Application Support folder, written while the app's
// "AI" toolbar button is on. While it runs it sends the app a heartbeat, so the AI button can
// show that a client is connected.
//
//   claude mcp add tubarig -- /path/to/build/Debug/tubarig-mcp

#include "engine/control/ControlSocket.h"
#include "engine/control/Mcp.h"

#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>

namespace
{
using namespace tubarig::control;

std::optional<Endpoint> findApp()
{
    const auto file = endpointFile (appDataDirectory());
    return file.existsAsFile() ? endpointFromJson (file.loadFileAsString()) : std::nullopt;
}

/** This process's identity, shared by the request loop and the heartbeat thread. */
class Identity
{
public:
    Client get() const
    {
        const std::lock_guard<std::mutex> lock (mutex);
        return client;
    }
    void setName (const yup::String& name)
    {
        const std::lock_guard<std::mutex> lock (mutex);
        client.name = name;
    }

private:
    mutable std::mutex mutex;
    Client client { newToken().substring (0, 12), {} };
};
} // namespace

int main (int argc, char* argv[])
{
    for (int i = 1; i < argc; ++i)
        if (std::strcmp (argv[i], "--version") == 0)
        {
            std::printf ("tubarig-mcp 0.1.0 (control protocol %d)\n", protocolVersion);
            return 0;
        }

    Identity identity;
    McpSession session ([&identity] (const yup::String& tool, const yup::var& args)
    {
        const auto off = Reply::failure ("TubaRig isn't running, or AI control is off: ask the user to open TubaRig "
                                         "and click \"AI: off\" in its toolbar so it reads \"AI: ON\".");
        const auto endpoint = findApp();
        if (! endpoint)
            return off;
        auto reply = call (*endpoint, tool, args, 30000, identity.get());  // a render job waits up to 10 s in the app
        if (! reply.ok && reply.error == "can't reach TubaRig")
            return off;
        return reply;
    });

    // Heartbeat: tells the app a client is here for as long as this process runs
    std::mutex wakeLock;
    std::condition_variable wake;
    bool quitting = false;
    std::thread heartbeat ([&]
    {
        std::unique_lock<std::mutex> lock (wakeLock);
        while (! quitting)
        {
            lock.unlock();
            if (const auto endpoint = findApp())
                call (*endpoint, heartbeatTool, object(), 2000, identity.get());
            lock.lock();
            wake.wait_for (lock, std::chrono::milliseconds (heartbeatMs), [&] { return quitting; });
        }
    });

    std::string line;
    while (std::getline (std::cin, line))
    {
        if (line.empty() || line == "\r")
            continue;
        const auto out = session.handle (yup::String::fromUTF8 (line.data(), static_cast<int> (line.size())));
        identity.setName (session.getClientName());
        if (out.isNotEmpty())
        {
            const auto bytes = out.toStdString();
            std::fwrite (bytes.data(), 1, bytes.size(), stdout);
            std::fputc ('\n', stdout);
            std::fflush (stdout);
        }
    }

    {
        const std::lock_guard<std::mutex> lock (wakeLock);
        quitting = true;
    }
    wake.notify_all();
    heartbeat.join();
    if (const auto endpoint = findApp())
        call (*endpoint, goodbyeTool, object(), 1000, identity.get());
    return 0;
}
