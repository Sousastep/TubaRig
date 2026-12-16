// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/control/ControlProtocol.h"

#include <functional>

namespace tubarig::control
{

/** tubarig-mcp's Model Context Protocol server (stdio transport: one JSON-RPC message per
    line). It answers initialize, ping and tools/list itself (so an MCP client sees the tools
    even before TubaRig is running) and hands tools/call to `forward` (the running app). */
class McpSession
{
public:
    using Forward = std::function<Reply (const yup::String& tool, const yup::var& args)>;

    explicit McpSession (Forward forward);

    /** One message from the client; the line to send back, or "" (a notification, or a
        response to something we never asked). */
    yup::String handle (const yup::String& line);

    /** The MCP client's name from initialize's clientInfo ("" until then). */
    const yup::String& getClientName() const noexcept { return clientName; }

    static constexpr const char* latestProtocol = "2025-06-18";
    static const char* instructions();

private:
    Forward forward;
    yup::String clientName;
};

} // namespace tubarig::control
