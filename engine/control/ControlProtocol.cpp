// SPDX-License-Identifier: GPL-2.0-or-later
#include "engine/control/ControlProtocol.h"

#include <cmath>
#include <cstdio>
#include <random>
#include <string>

namespace tubarig::control
{

namespace
{
constexpr const char* noArgs = R"json({"type":"object","properties":{},"additionalProperties":false})json";
} // namespace

const std::vector<Tool>& tools()
{
    static const std::vector<Tool> all {
        { "status", "TubaRig status",
          "Overview of the running TubaRig: power, audio device, tempo, the rig's and bindings' names "
          "and sizes, and any compile error or unresolved binding Target. Call this first. TubaRig is a "
          "live effects rig for electronic tuba: a Rig (effect blocks joined by cords, shown on the Rig "
          "canvas) and Bindings (controller logic: gamepad, MIDI and tempo blocks joined by wires, that "
          "drive Rig parameters through Target blocks).",
          noArgs },
        { "list_effect_blocks", "List effect block types",
          "Every effect block type the Rig can hold, by palette category, with its variants and a one-line "
          "summary of each. Use describe_effect_block for a type's ports and parameters.",
          R"json({"type":"object","properties":{"category":{"type":"string","description":"Only this palette category (e.g. \"Dynamics\", \"EQ & filters\", \"Time & space\")"}},"additionalProperties":false})json" },
        { "describe_effect_block", "Describe an effect block",
          "One effect block type (and variant): what it does, its inlets and outlets (audio or modulation, "
          "with what each is for) and its parameters (id, range, default, unit, choices, help). Parameter "
          "ids are what bindings' Targets and get_rig use.",
          R"json({"type":"object","properties":{"type":{"type":"string","description":"Block type, as list_effect_blocks names it (e.g. \"Delay\")"},"variant":{"type":"string","description":"Variant name; omit for the type's default variant"}},"required":["type"],"additionalProperties":false})json" },
        { "get_rig", "Read the rig",
          "The current Rig: every block (id, type, variant, canvas position, every parameter's current "
          "value; choice parameters by name, toggles as true/false) and every cord (index, from block and "
          "outlet, to block and inlet; ports count from 0). Audio flows from Input blocks to Output blocks.",
          noArgs },
        { "list_binding_blocks", "List binding block types",
          "Every binding block type, by palette group (Gamepad, MIDI, OSC, Shape, Logic, Rig, Tempo, "
          "Utility), with a one-line summary. Use describe_binding_block for its ports and settings.",
          R"json({"type":"object","properties":{"group":{"type":"string","description":"Only this palette group (e.g. \"Gamepad\")"}},"additionalProperties":false})json" },
        { "describe_binding_block", "Describe a binding block",
          "One binding block type: what it does, its inlets and outlets (Value, Gate, Trigger, Index or "
          "Vec2) and its settings (choices, defaults, help).",
          R"json({"type":"object","properties":{"type":{"type":"string","description":"Binding block type, as list_binding_blocks names it (e.g. \"Button\")"}},"required":["type"],"additionalProperties":false})json" },
        { "get_bindings", "Read the bindings",
          "The current Bindings: every block (id, type, canvas position, settings, a short summary as shown "
          "on its box) and every wire (index, from block and outlet, to block and inlet, with port names).",
          noArgs },
        { "get_meters", "Read the meters",
          "Each Rig block's level right now, in signal order: output RMS and 1.5 s peak hold in dBFS, gain "
          "reduction for dynamics blocks (0..1 of the meter), whether it clipped, and modulators' current "
          "value. Readings only move while the audio runs and power is on.",
          noArgs },
    };
    return all;
}

const Tool* findTool (const yup::String& name)
{
    for (const auto& t : tools())
        if (name == t.name)
            return &t;
    return nullptr;
}

//==============================================================================
yup::var object()
{
    return yup::var (new yup::DynamicObject());
}

void set (yup::var& obj, const char* key, const yup::var& value)
{
    if (auto* o = obj.getDynamicObject())
        o->setProperty (yup::Identifier (key), value);
}

namespace
{
void writeString (std::string& out, const std::string& s)
{
    out += '"';
    for (const char ch : s)
    {
        const auto c = static_cast<unsigned char> (ch);
        switch (c)
        {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20)
                {
                    char hex[8];
                    std::snprintf (hex, sizeof (hex), "\\u%04x", c);
                    out += hex;
                }
                else
                    out += ch;  // UTF-8 passes through
        }
    }
    out += '"';
}

void write (std::string& out, const yup::var& v, bool spaced)
{
    if (v.isVoid() || v.isUndefined())
        out += "null";
    else if (v.isBool())
        out += static_cast<bool> (v) ? "true" : "false";
    else if (v.isInt() || v.isInt64())
        out += std::to_string (static_cast<yup::int64> (v));
    else if (v.isDouble())
    {
        const auto d = static_cast<double> (v);
        if (! std::isfinite (d))
            out += "null";
        else
        {
            char text[32];
            std::snprintf (text, sizeof (text), "%.6g", d);  // 0.3, not 0.30000001192092896
            out += text;
        }
    }
    else if (const auto* array = v.getArray())
    {
        out += '[';
        for (int i = 0; i < array->size(); ++i)
        {
            if (i > 0)
                out += spaced ? ", " : ",";
            write (out, array->getReference (i), spaced);
        }
        out += ']';
    }
    else if (auto* object = v.getDynamicObject())
    {
        out += '{';
        bool first = true;
        for (const auto& p : object->getProperties())
        {
            if (! first)
                out += spaced ? ", " : ",";
            first = false;
            writeString (out, p.name.toString().toStdString());
            out += spaced ? ": " : ":";
            write (out, p.value, spaced);
        }
        out += '}';
    }
    else
        writeString (out, v.toString().toStdString());
}
} // namespace

yup::String toJsonLine (const yup::var& v, bool spaced)
{
    std::string out;
    write (out, v, spaced);
    return yup::String::fromUTF8 (out.data(), static_cast<int> (out.size()));
}

yup::String toJson (const Endpoint& e)
{
    auto o = object();
    set (o, "protocol", protocolVersion);
    set (o, "port", e.port);
    set (o, "token", e.token);
    return yup::JSON::toString (o);
}

std::optional<Endpoint> endpointFromJson (const yup::String& json)
{
    yup::var v;
    if (yup::JSON::parse (json, v).failed() || ! v.isObject())
        return std::nullopt;
    Endpoint e;
    e.port = static_cast<int> (v.getProperty ("port", 0));
    e.token = v.getProperty ("token", "").toString();
    if (e.port <= 0 || e.port > 65535 || e.token.isEmpty())
        return std::nullopt;
    return e;
}

yup::File appDataDirectory()
{
    const auto base = yup::File::getSpecialLocation (yup::File::userApplicationDataDirectory);
#if YUP_MAC
    return base.getChildFile ("Application Support").getChildFile ("TubaRig");
#else
    return base.getChildFile ("TubaRig");
#endif
}

yup::File endpointFile (const yup::File& appDataDir)
{
    return appDataDir.getChildFile ("control.json");
}

//==============================================================================
yup::String encode (const Request& r)
{
    auto o = object();
    set (o, "token", r.token);
    set (o, "tool", r.tool);
    set (o, "args", r.args.isObject() ? r.args : object());
    return toJsonLine (o);
}

std::optional<Request> decodeRequest (const yup::String& line)
{
    yup::var v;
    if (yup::JSON::parse (line, v).failed() || ! v.isObject())
        return std::nullopt;
    Request r;
    r.token = v.getProperty ("token", "").toString();
    r.tool = v.getProperty ("tool", "").toString();
    r.args = v.getProperty ("args", yup::var());
    if (! r.args.isObject())
        r.args = object();
    if (r.tool.isEmpty())
        return std::nullopt;
    return r;
}

yup::String encode (const Reply& r)
{
    auto o = object();
    set (o, "ok", r.ok);
    if (r.ok)
        set (o, "result", r.result);
    else
        set (o, "error", r.error);
    return toJsonLine (o);
}

Reply decodeReply (const yup::String& line)
{
    yup::var v;
    if (yup::JSON::parse (line, v).failed() || ! v.isObject() || ! v.hasProperty ("ok"))
        return Reply::failure ("TubaRig sent an unreadable reply");
    if (static_cast<bool> (v.getProperty ("ok", false)))
        return Reply::success (v.getProperty ("result", yup::var()));
    return Reply::failure (v.getProperty ("error", "unknown error").toString());
}

//==============================================================================
yup::String newToken()
{
    std::random_device rd;  // arc4random on macOS
    yup::String s;
    for (int i = 0; i < 4; ++i)
        s << yup::String::toHexString (static_cast<int> (rd())).paddedLeft ('0', 8);
    return s;
}

bool tokensMatch (const yup::String& a, const yup::String& b) noexcept
{
    const auto sa = a.toStdString(), sb = b.toStdString();
    if (sa.size() != sb.size() || sa.empty())
        return false;
    unsigned char diff = 0;
    for (std::size_t i = 0; i < sa.size(); ++i)
        diff |= static_cast<unsigned char> (sa[i] ^ sb[i]);
    return diff == 0;
}

} // namespace tubarig::control
