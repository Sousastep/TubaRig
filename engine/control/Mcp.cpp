// SPDX-License-Identifier: GPL-2.0-or-later
#include "engine/control/Mcp.h"

namespace tubarig::control
{

namespace
{
yup::String response (const yup::var& id, const yup::var& result)
{
    auto o = object();
    set (o, "jsonrpc", "2.0");
    set (o, "id", id);
    set (o, "result", result);
    return toJsonLine (o);
}

yup::String errorResponse (const yup::var& id, int code, const yup::String& message)
{
    auto e = object();
    set (e, "code", code);
    set (e, "message", message);
    auto o = object();
    set (o, "jsonrpc", "2.0");
    set (o, "id", id);
    set (o, "error", e);
    return toJsonLine (o);
}

yup::var textContent (const yup::String& text, bool isError)
{
    auto item = object();
    set (item, "type", "text");
    set (item, "text", text);
    yup::Array<yup::var> content;
    content.add (item);
    auto r = object();
    set (r, "content", content);
    set (r, "isError", isError);
    return r;
}
} // namespace

McpSession::McpSession (Forward f)
    : forward (std::move (f))
{
}

const char* McpSession::instructions()
{
    return "TubaRig is a live multi-effects rig for electronic tuba, running as a Mac app. These tools talk "
           "to the running app (its toolbar's \"AI\" button must be ON). Start with status, then get_rig "
           "and get_bindings for what is loaded, list_effect_blocks / describe_effect_block and "
           "list_binding_blocks / describe_binding_block for what is possible, and get_meters for levels. "
           "You can edit the Rig (add_block, connect, insert_on_cord, set_param, set_variant, write_script, move_blocks, "
           "delete_blocks, disconnect, undo): the user watches each step appear on the canvas and hears it "
           "at once, so build in a sensible order (blocks into the signal path, then parameters). Wrap a "
           "multi-step build in begin_batch / end_batch so one cmd+Z takes it back. Describe a block type "
           "before using its params or ports. Keep levels sane: the user may be playing through it. You can "
           "edit the Bindings too (add_binding_block, connect_binding, insert_on_wire, set_binding_settings, "
           "move_binding_blocks, delete_binding_blocks, disconnect_binding): a controller block (Button, Stick, "
           "AnalogTrigger, DPad, MidiCC, ...) through shapers (Deadzone, SplitAxes, Scale, Curve) into a Target "
           "that moves a Rig param. Leave out x / y when adding blocks: TubaRig places each new block from its "
           "cords as you wire it. If a build still looks untidy, call arrange (scope touched) on that canvas after "
           "end_batch, so the tidy is its own undo step; don't place boxes with move_blocks. "
           "The Visuals canvas (what an LED light in the tuba's bell shows) is edited the same way: get_visuals, list_visual_blocks / "
           "describe_visual_block, add_visual_block, connect_visual, insert_on_visual_wire, set_visual_settings, move_visual_blocks, "
           "delete_visual_blocks, disconnect_visual. A source (FromRig reads a VFX Send in the Rig, FromBindings a ToVisuals in the "
           "Bindings) moves a Look, which goes into the one LedBell, straight or through Scenes and a Palette. You don't see the bell: "
           "ask the user how it looks. Candidates have no visuals. "
           "The user may name Rig blocks (get_rig's name: \"Drum\", \"Solo\") and speak of them that way: match what they "
           "say to the names and types, call blocks by those names in your replies, and ask which one if several fit. "
           "\"This one\" is the block selected on the canvas (get_rig's selected). set_block_name names a block when "
           "they ask. Tuba content is mostly 30 Hz to 2 kHz.\n\n"
           "Mixing against a reference (the human records takes with Rec; you never start recording): "
           "(1) list_takes and list_references (add_reference registers a WAV/AIFF by path, with the region "
           "the human means, e.g. the drop); analyse_reference and analyse_take (as heard, or as \"live\"); read "
           "the PNGs they return as images, and compare the take against reference:<name>. "
           "(2) Explain the differences in musical terms: darker above 1 kHz, less sub, no pumping, a 1/8 "
           "synced wobble in the reference, a longer tail, more drive. The reference is a whole mix: weigh the "
           "tuba's range (the bands' weights) and say what you can't tell. "
           "(3) Mix: never change the live rig yourself. create_candidate copies it; edit the copy with the "
           "usual edit tools and target \"candidate:<name>\" (params only: EQ, dynamics, gains, sends). Make a "
           "few candidates, render_candidates them on every take the human chose (several takes, so the mix "
           "doesn't fit one performance) with reference set, and keep the best few by mean score; the score "
           "is a distance in dB, lower is closer, and its terms say where. measure_blocks shows every block's level, "
           "peak and gain reduction on a take: check it after moving gain between blocks, and to find what clips "
           "or works too hard. Modulation below ~1 Hz is usually "
           "phrase shape: compare depth by note value. "
           "(4) Suggest structure from the catalog (list_effect_blocks, describe_effect_block, the binding "
           "blocks): e.g. a sidechained compressor for pumping, LFO JB into a JB LPF for a synced wobble, an "
           "Octaver for sub, a Reverb for the tail. Build effect ideas as candidates and render them; judge "
           "binding ideas (which stick or button, through which shapers) by description, since the takes' "
           "controller moves weren't made for them. "
           "(5) Present each candidate: what changed (diff_candidate), its score against the reference on "
           "each take, its pictures, and what to listen for. show_candidate (with a take) lets the human A/B "
           "its render on replay; apply_candidate asks them to make it live (one undo step). Their ear "
           "decides: you get measurements and pictures, not sound.";
}

yup::String McpSession::handle (const yup::String& line)
{
    yup::var message;
    if (yup::JSON::parse (line, message).failed() || ! message.isObject())
        return errorResponse ({}, -32700, "Parse error");

    const auto method = message.getProperty ("method", "").toString();
    const bool isRequest = message.hasProperty ("id");
    const auto id = message.getProperty ("id", yup::var());
    if (method.isEmpty())
        return isRequest ? errorResponse (id, -32600, "Invalid Request") : yup::String();
    if (! isRequest)
        return {};  // notifications/initialized, notifications/cancelled, ...

    const auto params = message.getProperty ("params", yup::var());

    if (method == "initialize")
    {
        const auto asked = params.getProperty ("protocolVersion", "").toString();
        const auto info = params.getProperty ("clientInfo", yup::var());
        clientName = info.getProperty ("title", "").toString();
        if (clientName.isEmpty())
            clientName = info.getProperty ("name", "").toString();
        const bool known = asked == "2024-11-05" || asked == "2025-03-26" || asked == latestProtocol;
        auto capabilities = object();
        auto toolCaps = object();
        set (toolCaps, "listChanged", false);
        set (capabilities, "tools", toolCaps);
        auto serverInfo = object();
        set (serverInfo, "name", "tubarig");
        set (serverInfo, "title", "TubaRig");
        set (serverInfo, "version", "0.1.0");
        auto r = object();
        set (r, "protocolVersion", known ? asked : yup::String (latestProtocol));
        set (r, "capabilities", capabilities);
        set (r, "serverInfo", serverInfo);
        set (r, "instructions", instructions());
        return response (id, r);
    }

    if (method == "ping")
        return response (id, object());

    if (method == "tools/list")
    {
        yup::Array<yup::var> list;
        for (const auto& t : tools())
        {
            auto annotations = object();
            set (annotations, "title", t.title);
            set (annotations, "readOnlyHint", t.readOnly);
            if (! t.readOnly)
            {
                set (annotations, "destructiveHint", t.destructive);
                set (annotations, "idempotentHint", false);
            }
            set (annotations, "openWorldHint", false);
            auto tool = object();
            set (tool, "name", t.name);
            set (tool, "title", t.title);
            set (tool, "description", t.description);
            set (tool, "inputSchema", yup::JSON::parse (yup::String (t.inputSchema)));
            set (tool, "annotations", annotations);
            list.add (tool);
        }
        auto r = object();
        set (r, "tools", list);
        return response (id, r);
    }

    if (method == "tools/call")
    {
        const auto name = params.getProperty ("name", "").toString();
        if (findTool (name) == nullptr)
            return errorResponse (id, -32602, "Unknown tool: " + name);
        auto args = params.getProperty ("arguments", yup::var());
        if (! args.isObject())
            args = object();
        const auto reply = forward (name, args);
        if (reply.ok)
            return response (id, textContent (toJsonLine (reply.result, true), false));
        return response (id, textContent (reply.error, true));
    }

    return errorResponse (id, -32601, "Method not found: " + method);
}

} // namespace tubarig::control
