// SPDX-License-Identifier: GPL-2.0-or-later
#include "engine/control/ControlSocket.h"

#include <algorithm>
#include <string>

namespace tubarig::control
{

std::optional<yup::String> readLine (yup::StreamingSocket& socket, int timeoutMs, int maxBytes)
{
    std::string bytes;
    const auto deadline = yup::Time::getMillisecondCounter() + static_cast<yup::uint32> (timeoutMs);
    char buffer[4096];
    for (;;)
    {
        const auto now = yup::Time::getMillisecondCounter();
        if (now >= deadline)
            return std::nullopt;
        const int ready = socket.waitUntilReady (true, static_cast<int> (std::min<yup::uint32> (deadline - now, 100)));
        if (ready < 0)
            return std::nullopt;
        if (ready == 0)
            continue;
        const int n = socket.read (buffer, static_cast<int> (sizeof (buffer)), false);
        if (n <= 0)
            return std::nullopt;  // closed
        const auto searchFrom = bytes.size();
        bytes.append (buffer, static_cast<std::size_t> (n));
        if (const auto nl = bytes.find ('\n', searchFrom); nl != std::string::npos)
        {
            bytes.resize (nl);
            return yup::String::fromUTF8 (bytes.data(), static_cast<int> (bytes.size()));
        }
        if (static_cast<int> (bytes.size()) > maxBytes)
            return std::nullopt;
    }
}

bool writeLine (yup::StreamingSocket& socket, const yup::String& line)
{
    // readLine() leaves the socket non-blocking (YUP's read does), so a big line fills the
    // send buffer: wait until it drains
    const std::string bytes = line.toStdString() + "\n";
    std::size_t sent = 0;
    const auto deadline = yup::Time::getMillisecondCounter() + 15000u;
    while (sent < bytes.size())
    {
        const int n = socket.write (bytes.data() + sent, static_cast<int> (bytes.size() - sent));
        if (n > 0)
        {
            sent += static_cast<std::size_t> (n);
            continue;
        }
        if (yup::Time::getMillisecondCounter() >= deadline || socket.waitUntilReady (false, 100) < 0)
            return false;
    }
    return true;
}

//==============================================================================
Server::Server (Dispatch d)
    : yup::Thread ("TubaRig AI control")
    , dispatch (std::move (d))
{
}

Server::~Server()
{
    stop();
}

bool Server::start()
{
    stop();
    listener = std::make_unique<yup::StreamingSocket>();
    if (! listener->createListener (0, "127.0.0.1") || listener->getBoundPort() <= 0)
    {
        listener.reset();
        return false;
    }
    endpoint.port = listener->getBoundPort();
    endpoint.token = newToken();
    running = true;
    startThread();
    return true;
}

void Server::stop()
{
    if (! running)
        return;
    stopThread (20000);  // a request in flight waits for its dispatch (at most its timeout)
    listener.reset();
    running = false;
    endpoint = {};
    const std::lock_guard<std::mutex> lock (clientLock);
    clients.clear();
}

void Server::run()
{
    while (! threadShouldExit())
    {
        if (listener->waitUntilReady (true, 100) <= 0)
            continue;
        std::unique_ptr<yup::StreamingSocket> connection (listener->waitForNextConnection());
        if (connection != nullptr)
            serve (*connection);
    }
}

void Server::serve (yup::StreamingSocket& connection)
{
    const auto line = readLine (connection, 5000);
    if (! line)
        return;
    const auto request = decodeRequest (*line);
    Reply reply;
    if (! request)
        reply = Reply::failure ("not a TubaRig control request");
    else if (! tokensMatch (request->token, endpoint.token))
        reply = Reply::failure ("wrong token: AI control was restarted; try again");
    else
    {
        if (request->client.isNotEmpty())
        {
            const std::lock_guard<std::mutex> lock (clientLock);
            if (request->tool == goodbyeTool)
                clients.erase (request->client);
            else
                clients[request->client] = { request->clientName.isNotEmpty() ? request->clientName : yup::String ("AI client"),
                                             yup::Time::getMillisecondCounterHiRes() };
        }
        if (request->tool == heartbeatTool || request->tool == goodbyeTool)
            reply = Reply::success (true);
        else
        {
            ++requests;
            reply = dispatch (request->tool, request->args);
            // A long call (a render job waited for) held its heartbeats up: it was there all along
            if (request->client.isNotEmpty())
            {
                const std::lock_guard<std::mutex> lock (clientLock);
                if (const auto it = clients.find (request->client); it != clients.end())
                    it->second.atMs = yup::Time::getMillisecondCounterHiRes();
            }
        }
    }
    writeLine (connection, encode (reply));
}

//==============================================================================
std::vector<yup::String> Server::getClients (int withinMs) const
{
    const auto now = yup::Time::getMillisecondCounterHiRes();
    std::vector<yup::String> names;
    const std::lock_guard<std::mutex> lock (clientLock);
    for (const auto& [id, seen] : clients)
        if (now - seen.atMs <= static_cast<double> (withinMs))
            names.push_back (seen.name);
    return names;
}

Reply call (const Endpoint& endpoint, const yup::String& tool, const yup::var& args, int timeoutMs, const Client& client)
{
    yup::StreamingSocket socket;
    if (! socket.connect ("127.0.0.1", endpoint.port, 2000))
        return Reply::failure ("can't reach TubaRig");
    if (! writeLine (socket, encode (Request { endpoint.token, tool, args, client.id, client.name })))
        return Reply::failure ("lost the connection to TubaRig");
    const auto line = readLine (socket, timeoutMs);
    if (! line)
        return Reply::failure ("TubaRig didn't answer in time");
    return decodeReply (*line);
}

} // namespace tubarig::control
