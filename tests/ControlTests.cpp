// SPDX-License-Identifier: GPL-2.0-or-later
// AI control (PLAN_AI_CONTROL.md, 11a): the read tools, the wire format, the MCP session and
// the loopback server.

#include "engine/bindings/BindingEdits.h"
#include "engine/control/ControlHandler.h"
#include "engine/control/ControlSocket.h"
#include "engine/control/Mcp.h"
#include "engine/graph/BlockRegistry.h"
#include "engine/graph/RigEdits.h"

#include <gtest/gtest.h>

#include <set>

using namespace tubarig;
using namespace tubarig::control;

namespace
{
struct FakeContext final : Context
{
    RigModel rigModel;
    BindingModel bindingModel;
    std::vector<MeterInfo> meterList;

    const RigModel& rig() const override { return rigModel; }
    const BindingModel& bindings() const override { return bindingModel; }
    yup::var status() const override
    {
        auto r = object();
        set (r, "powered", true);
        return r;
    }
    std::vector<MeterInfo> meters() const override { return meterList; }
};

yup::var args (std::initializer_list<std::pair<const char*, yup::var>> list)
{
    auto a = object();
    for (const auto& [k, v] : list)
        set (a, k, v);
    return a;
}

yup::var run (const Context& c, const char* tool, const yup::var& a = object())
{
    const auto reply = handle (tool, a, c);
    EXPECT_TRUE (reply.ok) << tool << ": " << reply.error;
    // Whatever a tool returns must survive the wire
    yup::var parsed;
    EXPECT_TRUE (yup::JSON::parse (toJsonLine (reply.result), parsed).wasOk());
    return reply.result;
}

const yup::var* findById (const yup::var& list, const char* key, const yup::String& id)
{
    if (const auto* a = list.getArray())
        for (const auto& v : *a)
            if (v.getProperty (yup::Identifier (key), "").toString() == id)
                return &v;
    return nullptr;
}

yup::File fixture (const char* name)
{
    return yup::File (TUBARIG_FIXTURES_DIR).getChildFile (name);
}
} // namespace

TEST (Control, ToolsAreDescribedAndHandled)
{
    FakeContext c;
    std::set<std::string> names;
    ASSERT_FALSE (tools().empty());
    for (const auto& t : tools())
    {
        EXPECT_TRUE (names.insert (t.name).second) << t.name;
        EXPECT_GT (std::strlen (t.description), 40u) << t.name;
        yup::var schema;
        ASSERT_TRUE (yup::JSON::parse (yup::String (t.inputSchema), schema).wasOk()) << t.name;
        EXPECT_EQ (schema.getProperty ("type", "").toString(), yup::String ("object")) << t.name;
        EXPECT_TRUE (schema.getProperty ("properties", yup::var()).isObject()) << t.name;
        EXPECT_TRUE (t.readOnly) << t.name << ": 11a only reads";
        EXPECT_EQ (findTool (t.name), &t);
        const auto reply = handle (t.name, object(), c);
        EXPECT_FALSE (reply.error.startsWith ("Unknown tool")) << t.name;
    }
    EXPECT_EQ (findTool ("rm_rf"), nullptr);
    EXPECT_FALSE (handle ("rm_rf", object(), c).ok);
}

TEST (Control, WireFormatRoundTrips)
{
    const Request request { "abc", "describe_effect_block", args ({ { "type", "Delay" } }) };
    const auto line = encode (request);
    EXPECT_FALSE (line.containsChar ('\n'));
    const auto back = decodeRequest (line);
    ASSERT_TRUE (back.has_value());
    EXPECT_EQ (back->token, yup::String ("abc"));
    EXPECT_EQ (back->tool, yup::String ("describe_effect_block"));
    EXPECT_EQ (back->args.getProperty ("type", "").toString(), yup::String ("Delay"));
    EXPECT_FALSE (decodeRequest ("not json").has_value());
    EXPECT_FALSE (decodeRequest ("{\"token\":\"a\"}").has_value());  // no tool

    auto result = object();
    set (result, "text", "line one\nline two");
    const auto ok = decodeReply (encode (Reply::success (result)));
    EXPECT_TRUE (ok.ok);
    EXPECT_EQ (ok.result.getProperty ("text", "").toString(), yup::String ("line one\nline two"));
    EXPECT_FALSE (encode (Reply::success (result)).containsChar ('\n'));
    const auto bad = decodeReply (encode (Reply::failure ("nope")));
    EXPECT_FALSE (bad.ok);
    EXPECT_EQ (bad.error, yup::String ("nope"));
    EXPECT_FALSE (decodeReply ("garbage").ok);

    // The writer: escapes, UTF-8, short doubles, nesting; parsed back the same
    auto tricky = object();
    set (tricky, "text", yup::String::fromUTF8 ("say \"hi\"\\ \t\x01 caf\xc3\xa9"));
    set (tricky, "f", static_cast<double> (0.1f));
    set (tricky, "neg", -6.02);
    set (tricky, "i", 42);
    set (tricky, "nothing", yup::var());
    yup::Array<yup::var> list;
    list.add (true);
    list.add (object());
    set (tricky, "list", list);
    const auto json = toJsonLine (tricky);
    EXPECT_TRUE (json.contains ("\"f\":0.1,")) << json;
    EXPECT_TRUE (json.contains ("\"neg\":-6.02,")) << json;
    EXPECT_TRUE (json.contains ("\"nothing\":null")) << json;
    yup::var parsed;
    ASSERT_TRUE (yup::JSON::parse (json, parsed).wasOk()) << json;
    EXPECT_EQ (parsed.getProperty ("text", "").toString(), tricky.getProperty ("text", "").toString());
    EXPECT_EQ (static_cast<int> (parsed.getProperty ("i", 0)), 42);
    EXPECT_EQ (parsed.getProperty ("list", yup::var()).size(), 2);
    EXPECT_TRUE (toJsonLine (tricky, true).contains ("\"i\": 42, ")) << toJsonLine (tricky, true);

    const auto token = newToken();
    EXPECT_EQ (token.length(), 32);
    EXPECT_NE (token, newToken());
    EXPECT_TRUE (tokensMatch (token, token));
    EXPECT_FALSE (tokensMatch (token, newToken()));
    EXPECT_FALSE (tokensMatch ("", ""));
    EXPECT_FALSE (tokensMatch (token, token.substring (1)));

    const Endpoint e { 51234, token };
    const auto e2 = endpointFromJson (toJson (e));
    ASSERT_TRUE (e2.has_value());
    EXPECT_EQ (e2->port, 51234);
    EXPECT_EQ (e2->token, token);
    EXPECT_FALSE (endpointFromJson ("{\"port\":0,\"token\":\"x\"}").has_value());
    EXPECT_FALSE (endpointFromJson ("{\"port\":5000}").has_value());
    EXPECT_EQ (endpointFile (yup::File ("/tmp/x")).getFileName(), yup::String ("control.json"));
}

TEST (Control, ListsAndDescribesEveryEffectBlock)
{
    FakeContext c;
    const auto list = run (c, "list_effect_blocks");
    std::set<std::string> listed;
    const auto* categories = list.getProperty ("categories", yup::var()).getArray();
    ASSERT_NE (categories, nullptr);
    EXPECT_EQ (categories->size(), static_cast<int> (std::size (blockCategories)));
    for (const auto& cat : *categories)
        for (const auto& b : *cat.getProperty ("blocks", yup::var()).getArray())
        {
            listed.insert (b.getProperty ("type", "").toString().toStdString());
            EXPECT_TRUE (b.hasProperty ("summary") || b.hasProperty ("variants")) << b.getProperty ("type", "").toString();
        }
    for (const auto& e : blockCatalog())
    {
        EXPECT_TRUE (listed.count (e.type)) << e.type;
        const auto d = run (c, "describe_effect_block", args ({ { "type", yup::String (e.type) }, { "variant", yup::String (e.variant) } }));
        EXPECT_EQ (d.getProperty ("type", "").toString().toStdString(), e.type);
        EXPECT_EQ (d.getProperty ("description", "").toString().toStdString(), e.description);
        ASSERT_NE (d.getProperty ("params", yup::var()).getArray(), nullptr);
        EXPECT_EQ (d.getProperty ("params", yup::var()).getArray()->size(), static_cast<int> (e.params.size())) << e.type << " " << e.variant;
        EXPECT_EQ (d.getProperty ("inputs", yup::var()).getArray()->size(), e.numInputs);
        EXPECT_EQ (d.getProperty ("outputs", yup::var()).getArray()->size(), e.numOutputs);
        EXPECT_EQ (d.hasProperty ("dry_wet"), e.dryWet);
    }

    // One category, then names it doesn't know
    const auto dyn = run (c, "list_effect_blocks", args ({ { "category", "dynamics" } }));
    ASSERT_EQ (dyn.getProperty ("categories", yup::var()).getArray()->size(), 1);
    EXPECT_FALSE (handle ("list_effect_blocks", args ({ { "category", "Kazoo" } }), c).ok);

    const auto typo = handle ("describe_effect_block", args ({ { "type", "delay" } }), c);
    EXPECT_FALSE (typo.ok);
    EXPECT_TRUE (typo.error.contains ("\"Delay\"")) << typo.error;
    const auto badVariant = handle ("describe_effect_block", args ({ { "type", "Delay" }, { "variant", "Tape echo 9000" } }), c);
    EXPECT_FALSE (badVariant.ok);
    EXPECT_TRUE (badVariant.error.contains ("variants")) << badVariant.error;
    EXPECT_FALSE (handle ("describe_effect_block", object(), c).ok);  // no type
}

TEST (Control, GetRigShowsBlocksParamsAndCords)
{
    FakeContext c;
    ASSERT_TRUE (RigModel::loadFromFile ((fixture ("rigs/gain_chain.tubarig.json")), c.rigModel).wasOk());

    // A block with a choice param, set to its second choice, and bypassed
    const CatalogEntry* withChoice = nullptr;
    const ParamSpec* choice = nullptr;
    for (const auto& e : blockCatalog())
    {
        for (const auto& p : e.params)
            if (p.choices != nullptr && p.taper == Taper::integer)
            {
                withChoice = &e;
                choice = &p;
                break;
            }
        if (withChoice != nullptr)
            break;
    }
    ASSERT_NE (choice, nullptr);
    const auto id = edits::addBlock (c.rigModel, withChoice->type, withChoice->variant, 200.0f, 40.0f);
    edits::setParam (c.rigModel, id, choice->id, choice->min + 1.0f);
    edits::setParam (c.rigModel, id, "bypass", 1.0f);

    const auto r = run (c, "get_rig");
    EXPECT_EQ (r.getProperty ("name", "").toString(), yup::String ("Gain chain"));
    const auto blocks = r.getProperty ("blocks", yup::var());
    ASSERT_EQ (blocks.getArray()->size(), 4);
    const auto* gain = findById (blocks, "id", "gain");
    ASSERT_NE (gain, nullptr);
    EXPECT_EQ (gain->getProperty ("type", "").toString(), yup::String ("Gain"));
    EXPECT_EQ (static_cast<double> (gain->getProperty ("y", 0)), 80.0);
    const auto gainParams = gain->getProperty ("params", yup::var());
    EXPECT_EQ (static_cast<double> (gainParams.getProperty ("gain_db", 0)), -6.0);
    EXPECT_EQ (gainParams.getProperty ("bypass", yup::var()), yup::var (false));  // a toggle, at its default
    // Every catalog param is listed, stored or not
    EXPECT_EQ (gainParams.getDynamicObject()->getProperties().size(), static_cast<int> (findCatalogEntry ("Gain", "")->params.size()));

    const auto* added = findById (blocks, "id", yup::String (id));
    ASSERT_NE (added, nullptr);
    const auto params = added->getProperty ("params", yup::var());
    const std::string all (choice->choices);
    const auto first = all.find ('|');
    const auto second = all.substr (first + 1, all.find ('|', first + 1) - first - 1);
    EXPECT_EQ (params.getProperty (yup::Identifier (choice->id), "").toString().toStdString(), second);
    EXPECT_EQ (params.getProperty ("bypass", yup::var()), yup::var (true));
    if (! withChoice->variant.empty())
        EXPECT_EQ (added->getProperty ("variant", "").toString().toStdString(), withChoice->variant);

    const auto cords = r.getProperty ("cords", yup::var());
    ASSERT_EQ (cords.getArray()->size(), 2);
    const auto& c0 = cords.getArray()->getReference (0);
    EXPECT_EQ (static_cast<int> (c0.getProperty ("index", -1)), 0);
    EXPECT_EQ (c0.getProperty ("from", "").toString(), yup::String ("in"));
    EXPECT_EQ (c0.getProperty ("to", "").toString(), yup::String ("gain"));
    EXPECT_EQ (static_cast<int> (c0.getProperty ("to_port", -1)), 0);
    EXPECT_FALSE (c0.hasProperty ("latency_compensation"));
    edits::setCompensation (c.rigModel, 1, false);
    const auto r2 = run (c, "get_rig");
    EXPECT_EQ (r2.getProperty ("cords", yup::var()).getArray()->getReference (1).getProperty ("latency_compensation", true), yup::var (false));

    // Floats read as their short form (0.3, not 0.300000012)
    edits::setParam (c.rigModel, "gain", "gain_db", 0.3f);
    EXPECT_TRUE (toJsonLine (run (c, "get_rig")).contains ("\"gain_db\":0.3,")) << toJsonLine (run (c, "get_rig"));
}

TEST (Control, BindingBlocksAndGetBindings)
{
    FakeContext c;
    const auto list = run (c, "list_binding_blocks");
    std::set<std::string> listed;
    for (const auto& g : *list.getProperty ("groups", yup::var()).getArray())
        for (const auto& b : *g.getProperty ("blocks", yup::var()).getArray())
            listed.insert (b.getProperty ("type", "").toString().toStdString());
    for (const auto& e : BindingRegistry::entries())
    {
        EXPECT_TRUE (listed.count (e.type)) << e.type;
        const auto* info = bedits::infoForType (e.type);
        const auto d = run (c, "describe_binding_block", args ({ { "type", e.type } }));
        EXPECT_EQ (d.getProperty ("inputs", yup::var()).getArray()->size(), static_cast<int> (info->inputs.size()));
        EXPECT_EQ (d.getProperty ("outputs", yup::var()).getArray()->size(), static_cast<int> (info->outputs.size()));
        EXPECT_EQ (d.getProperty ("settings", yup::var()).getArray()->size(), static_cast<int> (info->settings.size()));
        EXPECT_FALSE (d.getProperty ("description", "").toString().isEmpty()) << e.type;
    }
    EXPECT_EQ (run (c, "list_binding_blocks", args ({ { "group", "gamepad" } })).getProperty ("groups", yup::var()).getArray()->size(), 1);
    EXPECT_FALSE (handle ("list_binding_blocks", args ({ { "group", "Kazoo" } }), c).ok);
    const auto typo = handle ("describe_binding_block", args ({ { "type", "button" } }), c);
    EXPECT_FALSE (typo.ok);
    EXPECT_TRUE (typo.error.contains ("\"Button\"")) << typo.error;

    ASSERT_TRUE (BindingModel::loadFromFile ((fixture ("bindings/stutter_bars.tubabind.json")), c.bindingModel).wasOk());
    const auto r = run (c, "get_bindings");
    EXPECT_EQ (r.getProperty ("name", "").toString(), yup::String ("Stutter every other bar"));
    const auto blocks = r.getProperty ("blocks", yup::var());
    ASSERT_EQ (blocks.getArray()->size(), 3);
    const auto* target = findById (blocks, "id", "active");
    ASSERT_NE (target, nullptr);
    EXPECT_EQ (target->getProperty ("type", "").toString(), yup::String ("Target"));
    const auto settings = target->getProperty ("settings", yup::var());
    EXPECT_EQ (settings.getProperty ("node", "").toString(), yup::String ("stutter"));
    EXPECT_EQ (settings.getProperty ("param", "").toString(), yup::String ("active"));
    EXPECT_FALSE (settings.hasProperty ("x"));
    EXPECT_FALSE (target->getProperty ("summary", "").toString().isEmpty());
    const auto wires = r.getProperty ("wires", yup::var());
    ASSERT_EQ (wires.getArray()->size(), 2);
    const auto& w0 = wires.getArray()->getReference (0);
    EXPECT_EQ (w0.getProperty ("from", "").toString(), yup::String ("clock"));
    EXPECT_EQ (static_cast<int> (w0.getProperty ("from_port", -1)), 3);
    EXPECT_EQ (w0.getProperty ("from_name", "").toString().toStdString(), bedits::infoForType ("Clock")->outputs[3].name);
    EXPECT_EQ (w0.getProperty ("to_name", "").toString().toStdString(), bedits::infoForType ("Toggle")->inputs[0].name);
}

TEST (Control, StatusAndMeters)
{
    FakeContext c;
    ASSERT_TRUE (RigModel::loadFromFile ((fixture ("rigs/gain_chain.tubarig.json")), c.rigModel).wasOk());
    c.meterList = { { "in", 0.5f, 1.0f, -1.0f, false, false, 0.0f },
                    { "comp", 0.1f, 0.2f, 0.25f, true, false, 0.0f },
                    { "lfo", 0.0f, 0.0f, -1.0f, false, true, 0.75f },
                    { "quiet", 0.0f, 0.0f, -1.0f, false, false, 0.0f } };

    const auto s = run (c, "status");
    EXPECT_EQ (s.getProperty ("powered", false), yup::var (true));  // the app's part
    EXPECT_EQ (static_cast<int> (s.getProperty ("rig", yup::var()).getProperty ("blocks", 0)), 3);
    EXPECT_EQ (static_cast<int> (s.getProperty ("rig", yup::var()).getProperty ("cords", 0)), 2);
    EXPECT_EQ (static_cast<int> (s.getProperty ("bindings", yup::var()).getProperty ("blocks", -1)), 0);
    EXPECT_EQ (s.getProperty ("can_edit", true), yup::var (false));

    const auto m = run (c, "get_meters").getProperty ("blocks", yup::var());
    ASSERT_EQ (m.getArray()->size(), 4);
    EXPECT_NEAR (static_cast<double> (m[0].getProperty ("level_db", 0)), -6.0, 0.05);
    EXPECT_EQ (static_cast<double> (m[0].getProperty ("hold_db", 1)), 0.0);
    EXPECT_FALSE (m[0].hasProperty ("gain_reduction"));
    EXPECT_EQ (static_cast<double> (m[1].getProperty ("gain_reduction", 0)), 0.25);
    EXPECT_EQ (m[1].getProperty ("clipped", false), yup::var (true));
    EXPECT_EQ (static_cast<double> (m[2].getProperty ("value", 0)), 0.75);
    EXPECT_FALSE (m[2].hasProperty ("level_db"));
    EXPECT_EQ (static_cast<double> (m[3].getProperty ("level_db", 0)), -120.0);
}

TEST (Control, McpSession)
{
    yup::String lastTool;
    yup::var lastArgs;
    McpSession session ([&] (const yup::String& tool, const yup::var& a)
    {
        lastTool = tool;
        lastArgs = a;
        if (tool == "get_meters")
            return Reply::failure ("TubaRig isn't running");
        auto r = object();
        set (r, "hello", "tuba");
        return Reply::success (r);
    });
    const auto ask = [&] (const char* json)
    {
        yup::var v;
        const auto out = session.handle (json);
        if (out.isNotEmpty())
        {
            EXPECT_FALSE (out.containsChar ('\n'));
            EXPECT_TRUE (yup::JSON::parse (out, v).wasOk()) << out;
            EXPECT_EQ (v.getProperty ("jsonrpc", "").toString(), yup::String ("2.0"));
        }
        return v;
    };

    auto init = ask (R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-03-26","capabilities":{},"clientInfo":{"name":"t","version":"1"}}})");
    EXPECT_EQ (static_cast<int> (init.getProperty ("id", 0)), 1);
    const auto result = init.getProperty ("result", yup::var());
    EXPECT_EQ (result.getProperty ("protocolVersion", "").toString(), yup::String ("2025-03-26"));
    EXPECT_TRUE (result.getProperty ("capabilities", yup::var()).hasProperty ("tools"));
    EXPECT_EQ (result.getProperty ("serverInfo", yup::var()).getProperty ("name", "").toString(), yup::String ("tubarig"));
    EXPECT_FALSE (result.getProperty ("instructions", "").toString().isEmpty());
    init = ask (R"({"jsonrpc":"2.0","id":"a","method":"initialize","params":{"protocolVersion":"1999-01-01"}})");
    EXPECT_EQ (init.getProperty ("id", "").toString(), yup::String ("a"));
    EXPECT_EQ (init.getProperty ("result", yup::var()).getProperty ("protocolVersion", "").toString(), yup::String (McpSession::latestProtocol));

    EXPECT_TRUE (session.handle (R"({"jsonrpc":"2.0","method":"notifications/initialized"})").isEmpty());
    EXPECT_TRUE (ask (R"({"jsonrpc":"2.0","id":2,"method":"ping"})").getProperty ("result", yup::var()).isObject());

    const auto list = ask (R"({"jsonrpc":"2.0","id":3,"method":"tools/list"})").getProperty ("result", yup::var()).getProperty ("tools", yup::var());
    ASSERT_NE (list.getArray(), nullptr);
    ASSERT_EQ (list.getArray()->size(), static_cast<int> (tools().size()));
    for (const auto& t : *list.getArray())
    {
        EXPECT_TRUE (t.getProperty ("inputSchema", yup::var()).isObject()) << t.getProperty ("name", "").toString();
        EXPECT_EQ (t.getProperty ("annotations", yup::var()).getProperty ("readOnlyHint", false), yup::var (true));
    }

    auto call = ask (R"({"jsonrpc":"2.0","id":4,"method":"tools/call","params":{"name":"describe_effect_block","arguments":{"type":"Delay"}}})");
    EXPECT_EQ (lastTool, yup::String ("describe_effect_block"));
    EXPECT_EQ (lastArgs.getProperty ("type", "").toString(), yup::String ("Delay"));
    auto content = call.getProperty ("result", yup::var()).getProperty ("content", yup::var());
    EXPECT_EQ (call.getProperty ("result", yup::var()).getProperty ("isError", true), yup::var (false));
    EXPECT_EQ (content[0].getProperty ("type", "").toString(), yup::String ("text"));
    EXPECT_TRUE (content[0].getProperty ("text", "").toString().contains ("tuba"));

    call = ask (R"({"jsonrpc":"2.0","id":5,"method":"tools/call","params":{"name":"get_meters"}})");
    EXPECT_EQ (call.getProperty ("result", yup::var()).getProperty ("isError", false), yup::var (true));
    EXPECT_TRUE (lastArgs.isObject());  // no arguments = {}

    lastTool = {};
    call = ask (R"({"jsonrpc":"2.0","id":6,"method":"tools/call","params":{"name":"delete_everything"}})");
    EXPECT_EQ (static_cast<int> (call.getProperty ("error", yup::var()).getProperty ("code", 0)), -32602);
    EXPECT_TRUE (lastTool.isEmpty());  // never reached the app

    EXPECT_EQ (static_cast<int> (ask (R"({"jsonrpc":"2.0","id":7,"method":"resources/list"})").getProperty ("error", yup::var()).getProperty ("code", 0)), -32601);
    EXPECT_EQ (static_cast<int> (ask ("{oops").getProperty ("error", yup::var()).getProperty ("code", 0)), -32700);
}

TEST (Control, ServerAnswersOverLoopbackWithItsToken)
{
    std::atomic<int> calls { 0 };
    Server server ([&] (const yup::String& tool, const yup::var& a)
    {
        ++calls;
        auto r = object();
        set (r, "tool", tool);
        set (r, "echo", a.getProperty ("x", 0));
        return Reply::success (r);
    });
    ASSERT_TRUE (server.start());
    const auto endpoint = server.getEndpoint();
    EXPECT_GT (endpoint.port, 0);

    const auto reply = call (endpoint, "status", args ({ { "x", 42 } }), 5000);
    ASSERT_TRUE (reply.ok) << reply.error;
    EXPECT_EQ (reply.result.getProperty ("tool", "").toString(), yup::String ("status"));
    EXPECT_EQ (static_cast<int> (reply.result.getProperty ("echo", 0)), 42);

    Endpoint wrong = endpoint;
    wrong.token = newToken();
    const auto refused = call (wrong, "status", object(), 5000);
    EXPECT_FALSE (refused.ok);
    EXPECT_TRUE (refused.error.contains ("token"));
    EXPECT_EQ (calls.load(), 1);
    EXPECT_EQ (server.getRequestCount(), 1);

    // Restarting gives a new token: the old one is refused
    ASSERT_TRUE (server.start());
    const auto fresh = server.getEndpoint();
    EXPECT_NE (fresh.token, endpoint.token);
    EXPECT_TRUE (call (fresh, "status", object(), 5000).ok);
    Endpoint old = fresh;
    old.token = endpoint.token;
    EXPECT_FALSE (call (old, "status", object(), 5000).ok);

    server.stop();
    EXPECT_FALSE (server.isRunning());
    const auto gone = call (fresh, "status", object(), 2000);
    EXPECT_FALSE (gone.ok);
}

TEST (Control, LargeRepliesArriveWhole)
{
    yup::String big;
    for (int i = 0; i < 100000; ++i)
        big << "tuba ";  // 500 kB: more than a socket send buffer
    Server server ([&] (const yup::String&, const yup::var&)
    {
        auto r = object();
        set (r, "text", big);
        return Reply::success (r);
    });
    ASSERT_TRUE (server.start());
    const auto reply = call (server.getEndpoint(), "get_rig", object(), 5000);
    ASSERT_TRUE (reply.ok) << reply.error;
    EXPECT_EQ (reply.result.getProperty ("text", "").toString(), big);
}
