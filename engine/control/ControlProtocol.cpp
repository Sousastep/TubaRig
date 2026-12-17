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

        // Rig edits (11b): each is one undo step, shown on the Rig canvas as it happens
        { "add_block", "Add an effect block",
          "Adds an unconnected block to the Rig and returns its id. Normally leave out x / y: TubaRig places it "
          "from its cords as you wire it (connect, insert_on_cord): below its source, above its target, a "
          "modulator beside the block it drives, making room below. Until then it waits at the top right. "
          "x/y (canvas units, y grows downward) put it there and leave it; `near` (a block id) starts it below that "
          "block.",
          R"json({"type":"object","properties":{"type":{"type":"string","description":"Block type, as list_effect_blocks names it"},"variant":{"type":"string","description":"Variant; omit for the default"},"x":{"type":"number"},"y":{"type":"number"},"near":{"type":"string","description":"Place it below this block"}},"required":["type"],"additionalProperties":false})json",
          false },
        { "delete_blocks", "Delete blocks",
          "Deletes blocks and their cords, then closes each gap the way the editor does: whatever fed a deleted "
          "block is wired to whatever it fed (where the port kinds match and it wouldn't loop).",
          R"json({"type":"object","properties":{"ids":{"type":"array","items":{"type":"string"},"minItems":1}},"required":["ids"],"additionalProperties":false})json",
          false, true },
        { "connect", "Connect two blocks",
          "Adds a cord from an outlet to an inlet (ports count from 0). Audio outlets feed audio inlets, "
          "modulation outlets feed modulation inlets. Several cords into one inlet are mixed. Refused if it "
          "exists already or would make a loop.",
          R"json({"type":"object","properties":{"from":{"type":"string"},"from_port":{"type":"integer","minimum":0,"default":0},"to":{"type":"string"},"to_port":{"type":"integer","minimum":0,"default":0}},"required":["from","to"],"additionalProperties":false})json",
          false },
        { "disconnect", "Remove a cord",
          "Removes one cord: by its index (get_rig), or by its ends (from, to, and ports, default 0).",
          R"json({"type":"object","properties":{"index":{"type":"integer","minimum":0},"from":{"type":"string"},"from_port":{"type":"integer","minimum":0,"default":0},"to":{"type":"string"},"to_port":{"type":"integer","minimum":0,"default":0}},"additionalProperties":false})json",
          false, true },
        { "insert_on_cord", "Insert a block into a cord",
          "Puts an unconnected block (fresh from add_block) into an existing cord: source -> block -> target, as "
          "dropping a box on a cord does. A dry/wet block sends both outlets on. Name the cord by index or by "
          "its ends.",
          R"json({"type":"object","properties":{"id":{"type":"string","description":"The block to insert"},"index":{"type":"integer","minimum":0},"from":{"type":"string"},"from_port":{"type":"integer","minimum":0,"default":0},"to":{"type":"string"},"to_port":{"type":"integer","minimum":0,"default":0}},"required":["id"],"additionalProperties":false})json",
          false },
        { "set_param", "Set a parameter",
          "Sets a block's parameter: a number in its own units (clamped to its range), a choice by name, or "
          "true/false for a toggle (\"bypass\" too). For safety a decibel level rises at most 6 dB per call. A "
          "param a binding drives is overwritten by it (the reply says so).",
          R"json({"type":"object","properties":{"id":{"type":"string"},"param":{"type":"string"},"value":{"type":["number","string","boolean"]}},"required":["id","param","value"],"additionalProperties":false})json",
          false },
        { "set_variant", "Change a block's variant",
          "Swaps a block to another variant of its type (hot-swapped while playing). Params shared by role carry over.",
          R"json({"type":"object","properties":{"id":{"type":"string"},"variant":{"type":"string"}},"required":["id","variant"],"additionalProperties":false})json",
          false },
        { "move_blocks", "Move blocks",
          "Moves blocks on the Rig canvas (one undo step). Positions don't change the sound.",
          R"json({"type":"object","properties":{"moves":{"type":"array","minItems":1,"items":{"type":"object","properties":{"id":{"type":"string"},"x":{"type":"number"},"y":{"type":"number"}},"required":["id","x","y"],"additionalProperties":false}}},"required":["moves"],"additionalProperties":false})json",
          false },
        { "arrange", "Tidy a canvas",
          "Lays out the Rig or the Bindings canvas neatly (one undo step): rows top to bottom in signal order, "
          "cords running straight down where they can, modulators beside the block they drive. scope all (default): "
          "every block; touched: only the blocks the current (or last) batch added, wired or changed, the rest stay "
          "put; ids: only those listed. Use it after building instead of placing boxes with move_blocks.",
          R"json({"type":"object","properties":{"which":{"type":"string","enum":["rig","bindings"],"default":"rig"},"scope":{"type":"string","enum":["all","touched","ids"],"default":"all"},"ids":{"type":"array","items":{"type":"string"},"minItems":1}},"additionalProperties":false})json",
          false },
        { "undo", "Undo",
          "Undoes the last edits, yours or the user's (as cmd+Z in that editor), `steps` of them (default 1), in "
          "the Rig or the Bindings (`which`, default rig). Not inside a batch.",
          R"json({"type":"object","properties":{"steps":{"type":"integer","minimum":1,"maximum":50,"default":1},"which":{"type":"string","enum":["rig","bindings"],"default":"rig"}},"additionalProperties":false})json",
          false, true },

        // Binding edits (11c): each is one undo step, shown on the Bindings canvas as it happens
        { "add_binding_block", "Add a binding block",
          "Adds an unconnected binding block (a controller input, a shaper, logic, or a Target that moves a Rig "
          "parameter) and returns its id. Optional settings (key: value, as describe_binding_block lists). "
          "Placement as add_block: normally leave out x / y, and it is placed from its wires as you connect it. A "
          "Target needs settings node (a Rig block id), param (its param id) and usually mode.",
          R"json({"type":"object","properties":{"type":{"type":"string","description":"Binding block type, as list_binding_blocks names it"},"settings":{"type":"object","description":"Setting key: value"},"x":{"type":"number"},"y":{"type":"number"},"near":{"type":"string"}},"required":["type"],"additionalProperties":false})json",
          false },
        { "delete_binding_blocks", "Delete binding blocks",
          "Deletes binding blocks and their wires (as the editor does).",
          R"json({"type":"object","properties":{"ids":{"type":"array","items":{"type":"string"},"minItems":1}},"required":["ids"],"additionalProperties":false})json",
          false, true },
        { "connect_binding", "Wire two binding blocks",
          "Adds a wire from an outlet to an inlet; ports by number (from 0) or by name. An inlet takes one wire: "
          "a new one replaces the old (the reply says so). Types must connect: a Trigger can't feed a Value inlet "
          "directly (put a Toggle, Logic or Gate between). Refused if it would make a loop.",
          R"json({"type":"object","properties":{"from":{"type":"string"},"from_port":{"type":["integer","string"]},"to":{"type":"string"},"to_port":{"type":["integer","string"]}},"required":["from","to"],"additionalProperties":false})json",
          false },
        { "disconnect_binding", "Remove a wire",
          "Removes one binding wire: by its index (get_bindings), or by its ends (ports by number or name, default 0).",
          R"json({"type":"object","properties":{"index":{"type":"integer","minimum":0},"from":{"type":"string"},"from_port":{"type":["integer","string"]},"to":{"type":"string"},"to_port":{"type":["integer","string"]}},"additionalProperties":false})json",
          false, true },
        { "insert_on_wire", "Insert a block into a wire",
          "Puts an unconnected binding block (fresh from add_binding_block) into a wire: source -> block inlet 0, "
          "block outlet 0 -> target. E.g. a Scale or Curve between a stick and a Target.",
          R"json({"type":"object","properties":{"id":{"type":"string"},"index":{"type":"integer","minimum":0},"from":{"type":"string"},"from_port":{"type":["integer","string"]},"to":{"type":"string"},"to_port":{"type":["integer","string"]}},"required":["id"],"additionalProperties":false})json",
          false },
        { "set_binding_settings", "Change binding settings",
          "Sets one or more settings of a binding block in one step: choices by name, numbers, a Target's node "
          "and param (warned if they don't name a Rig block and param).",
          R"json({"type":"object","properties":{"id":{"type":"string"},"settings":{"type":"object","description":"Setting key: value"}},"required":["id","settings"],"additionalProperties":false})json",
          false },
        { "move_binding_blocks", "Move binding blocks",
          "Moves binding blocks on the Bindings canvas (one undo step).",
          R"json({"type":"object","properties":{"moves":{"type":"array","minItems":1,"items":{"type":"object","properties":{"id":{"type":"string"},"x":{"type":"number"},"y":{"type":"number"}},"required":["id","x","y"],"additionalProperties":false}}},"required":["moves"],"additionalProperties":false})json",
          false },
        { "begin_batch", "Begin a batch of edits",
          "Starts a group of edits (e.g. building a whole chain and its controls). Each edit still shows on its "
          "canvas as it happens; end_batch folds them into one undo step per editor (Rig, Bindings), so one cmd+Z "
          "in each takes the batch back.",
          R"json({"type":"object","properties":{"label":{"type":"string","description":"What the batch does, e.g. 'Add dub delay chain'"}},"additionalProperties":false})json",
          false },
        { "end_batch", "End the batch",
          "Ends the batch begin_batch started, folding its edits into one undo step.",
          noArgs, false },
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
    if (r.client.isNotEmpty())
        set (o, "client", r.client);
    if (r.clientName.isNotEmpty())
        set (o, "client_name", r.clientName);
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
    r.client = v.getProperty ("client", "").toString();
    r.clientName = v.getProperty ("client_name", "").toString();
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
