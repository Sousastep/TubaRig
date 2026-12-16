// SPDX-License-Identifier: GPL-2.0-or-later
// tubarig-mcp: a Model Context Protocol server (stdio) that lets an AI client (Claude Code,
// Claude Desktop, ...) read the running TubaRig app (PLAN_AI_CONTROL.md). It finds the app
// through control.json in TubaRig's Application Support folder, written while the app's
// "AI" toolbar button is on.
//
//   claude mcp add tubarig -- /path/to/build/Debug/tubarig-mcp

#include "engine/control/ControlSocket.h"
#include "engine/control/Mcp.h"

#include <cstdio>
#include <cstring>
#include <iostream>
#include <string>

int main (int argc, char* argv[])
{
    using namespace tubarig::control;

    for (int i = 1; i < argc; ++i)
        if (std::strcmp (argv[i], "--version") == 0)
        {
            std::printf ("tubarig-mcp 0.1.0 (control protocol %d)\n", protocolVersion);
            return 0;
        }

    McpSession session ([] (const yup::String& tool, const yup::var& args)
    {
        const auto file = endpointFile (appDataDirectory());
        const auto endpoint = file.existsAsFile() ? endpointFromJson (file.loadFileAsString()) : std::nullopt;
        const auto off = Reply::failure ("TubaRig isn't running, or AI control is off: ask the user to open TubaRig "
                                         "and click \"AI: off\" in its toolbar so it reads \"AI: ON\".");
        if (! endpoint)
            return off;
        auto reply = call (*endpoint, tool, args);
        if (! reply.ok && reply.error == "can't reach TubaRig")
            return off;
        return reply;
    });

    std::string line;
    while (std::getline (std::cin, line))
    {
        if (line.empty() || line == "\r")
            continue;
        const auto out = session.handle (yup::String::fromUTF8 (line.data(), static_cast<int> (line.size())));
        if (out.isNotEmpty())
        {
            const auto bytes = out.toStdString();
            std::fwrite (bytes.data(), 1, bytes.size(), stdout);
            std::fputc ('\n', stdout);
            std::fflush (stdout);
        }
    }
    return 0;
}
