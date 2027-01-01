// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

// AI control (PLAN_AI_CONTROL.md): the wire format between the running app and tubarig-mcp,
// and the tool list both sides share. yup_core only: tubarig-mcp compiles this file without
// the engine.

#include <yup_core/yup_core.h>

#include <optional>
#include <vector>

namespace tubarig::control
{

inline constexpr int protocolVersion = 1;

/** One tool an AI can call. inputSchema is JSON Schema text (an object schema). */
struct Tool
{
    const char* name;
    const char* title;
    const char* description;
    const char* inputSchema;
    bool readOnly = true;
    bool destructive = false;  // removes something (MCP destructiveHint); every edit is undoable
};

const std::vector<Tool>& tools();
const Tool* findTool (const yup::String& name);
/** The tools of the Visuals canvas: always the live one (a candidate has no visuals). */
bool isVisualTool (const yup::String& name);

/** Where a running app listens: written to control.json in TubaRig's Application Support
    folder (mode 0600) while AI control is on, removed when it goes off. */
struct Endpoint
{
    int port = 0;
    yup::String token;
};

yup::String toJson (const Endpoint& e);
std::optional<Endpoint> endpointFromJson (const yup::String& json);

/** ~/Library/Application Support/TubaRig on macOS (as AudioEngine's), else the user data dir. */
yup::File appDataDirectory();
yup::File endpointFile (const yup::File& appDataDir);

/** One request per connection: a line of JSON, answered by a line of JSON. */
struct Request
{
    yup::String token, tool;
    yup::var args;
    yup::String client, clientName;  // which tubarig-mcp (a random id per process) and its MCP client
};

/** Who is calling: one tubarig-mcp process (an id it picks) and the MCP client that started it
    ("claude-code", from initialize's clientInfo). */
struct Client
{
    yup::String id, name;
};

/** Not a tool: tubarig-mcp sends it every heartbeatMs while it runs, so the app can show that a
    client is connected (its MCP client keeps it running for the whole session). */
inline constexpr const char* heartbeatTool = "_heartbeat";
inline constexpr int heartbeatMs = 2000;
/** Sent once when tubarig-mcp exits (its MCP client ended the session). */
inline constexpr const char* goodbyeTool = "_goodbye";

struct Reply
{
    bool ok = false;
    yup::var result;
    yup::String error;

    static Reply success (yup::var r) { return { true, std::move (r), {} }; }
    static Reply failure (yup::String e) { return { false, {}, std::move (e) }; }
};

yup::String encode (const Request& r);
std::optional<Request> decodeRequest (const yup::String& line);
yup::String encode (const Reply& r);
Reply decodeReply (const yup::String& line);  // anything unreadable is a failure

/** 32 hex characters from the system's random source. */
yup::String newToken();
/** Compares without stopping at the first difference. */
bool tokensMatch (const yup::String& a, const yup::String& b) noexcept;

/** JSON on one line (no newlines inside, so it can be framed by them). Doubles are written
    to 6 significant digits (a float param's 0.3 reads 0.3). spaced: ", " and ": " (for an
    AI to read). */
yup::String toJsonLine (const yup::var& v, bool spaced = false);

/** Small helpers for building results. */
yup::var object();
void set (yup::var& obj, const char* key, const yup::var& value);

} // namespace tubarig::control
