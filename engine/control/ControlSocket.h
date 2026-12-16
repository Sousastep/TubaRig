// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/control/ControlProtocol.h"

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <vector>

namespace tubarig::control
{

/** Listens on 127.0.0.1 (a port the system picks) for tubarig-mcp: one request per
    connection, a line of JSON each way. Requests without the endpoint's token are refused.
    The dispatch callback runs on the server's own thread, one request at a time. */
class Server final : private yup::Thread
{
public:
    using Dispatch = std::function<Reply (const yup::String& tool, const yup::var& args)>;

    explicit Server (Dispatch dispatch);
    ~Server() override;

    /** Listens with a new token. False (and not running) if no socket could be opened. */
    bool start();
    void stop();
    bool isRunning() const noexcept { return running; }
    Endpoint getEndpoint() const { return endpoint; }
    int getRequestCount() const noexcept { return requests.load(); }

    /** The clients heard from (a heartbeat or a tool call) within the last withinMs, by name
        ("claude-code"; "AI client" when it gave none), one per tubarig-mcp process. Any thread. */
    std::vector<yup::String> getClients (int withinMs = 3 * heartbeatMs) const;

private:
    void run() override;
    void serve (yup::StreamingSocket& connection);

    Dispatch dispatch;
    std::unique_ptr<yup::StreamingSocket> listener;
    Endpoint endpoint;
    bool running = false;
    std::atomic<int> requests { 0 };

    struct Seen
    {
        yup::String name;
        double atMs = 0.0;
    };
    mutable std::mutex clientLock;  // never the audio thread: the server and the UI
    std::map<yup::String, Seen> clients;
};

/** Sends one request to a running app and waits for its reply (tubarig-mcp, tests). */
Reply call (const Endpoint& endpoint, const yup::String& tool, const yup::var& args, int timeoutMs = 15000, const Client& client = {});

/** Reads up to a newline (not included). Nothing on timeout, a closed socket, or a line
    over maxBytes. */
std::optional<yup::String> readLine (yup::StreamingSocket& socket, int timeoutMs, int maxBytes = 8 << 20);
bool writeLine (yup::StreamingSocket& socket, const yup::String& line);

} // namespace tubarig::control
