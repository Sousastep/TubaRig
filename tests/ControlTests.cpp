// SPDX-License-Identifier: GPL-2.0-or-later
// AI control (PLAN_AI_CONTROL.md, 11a): the read tools, the wire format, the MCP session and
// the loopback server.

#include "engine/bindings/BindingEdits.h"
#include "engine/control/ControlHandler.h"
#include "engine/control/ControlSocket.h"
#include "engine/control/Mcp.h"
#include "engine/graph/BlockRegistry.h"
#include "engine/graph/BoundParams.h"
#include "engine/graph/LayoutModels.h"
#include "engine/graph/RigEdits.h"
#include "engine/visuals/VisualBlocks.h"
#include "engine/visuals/VisualProgram.h"

#if TUBARIG_RUNS_SCRIPTS
 #include "scripting/YdspHost.h"
#endif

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

    RigModel& rig() override { return rigModel; }
    BindingModel& bindings() override { return bindingModel; }
    VisualModel* visualModel() override { return hasVisuals ? &visuals : nullptr; }
    std::string visualsError() const override { return error; }
    yup::var status() const override
    {
        auto r = object();
        set (r, "powered", true);
        return r;
    }
    std::vector<MeterInfo> meters() const override { return meterList; }
    std::vector<Engine::BoundParam> boundParams() const override { return bound; }
    void committed (const EditReport& r) override
    {
        ++commits;
        lastReport = r;
        if (r.canvas == EditCanvas::visuals && r.recompile)  // as RigSession does
        {
            BindingCompiler::State state;
            error = visuals::compile (BindingDescription::fromModel (visuals), visuals.getSeed(), state).error;
        }
    }

    std::vector<std::string> selection() const override { return selected; }

    std::vector<std::string> selected;
    std::vector<Engine::BoundParam> bound;
    int commits = 0;
    EditReport lastReport;
    VisualModel visuals;
    bool hasVisuals = true;
    std::string error;
};

yup::var args (std::initializer_list<std::pair<const char*, yup::var>> list)
{
    auto a = object();
    for (const auto& [k, v] : list)
        set (a, k, v);
    return a;
}

yup::var run (Context& c, const char* tool, const yup::var& a = object())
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
        EXPECT_EQ (findTool (t.name), &t);
        const auto reply = handle (t.name, object(), c);
        EXPECT_FALSE (reply.error.startsWith ("Unknown tool")) << t.name;
    }
    EXPECT_EQ (findTool ("rm_rf"), nullptr);
    EXPECT_FALSE (handle ("rm_rf", object(), c).ok);
}

TEST (Control, WireFormatRoundTrips)
{
    const Request request { "abc", "describe_effect_block", args ({ { "type", "Delay" } }), {}, {} };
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
    EXPECT_EQ (s.getProperty ("can_edit", "").toString(), yup::String ("rig, bindings and visuals"));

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
        EXPECT_EQ (t.getProperty ("annotations", yup::var()).getProperty ("readOnlyHint", false), yup::var (findTool (t.getProperty ("name", "").toString())->readOnly));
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

//==============================================================================
// 11b: rig edits

namespace
{
Reply call (Controller& c, FakeContext& ctx, const char* tool, const yup::var& a = object())
{
    return c.handle (tool, a, ctx);
}

bool hasCord (const RigModel& m, const std::string& from, int fromPort, const std::string& to, int toPort)
{
    for (const auto& c : edits::cords (m))
        if (c.getProperty (ids::from).toString().toStdString() == from && static_cast<int> (c.getProperty (ids::fromPort)) == fromPort
            && c.getProperty (ids::to).toString().toStdString() == to && static_cast<int> (c.getProperty (ids::toPort)) == toPort)
            return true;
    return false;
}

float paramOf (const RigModel& m, const std::string& id, const std::string& param)
{
    const auto node = m.findNode (yup::String (id));
    for (int i = 0; i < node.getNumChildren(); ++i)
        if (node.getChild (i).getType() == ids::Param && node.getChild (i).getProperty (ids::id).toString().toStdString() == param)
            return static_cast<float> (static_cast<double> (node.getChild (i).getProperty (ids::value)));
    return -999.0f;
}
} // namespace

TEST (ControlEdits, AddInsertConnectAndDelete)
{
    FakeContext ctx;
    Controller c;
    ASSERT_TRUE (RigModel::loadFromFile (fixture ("rigs/gain_chain.tubarig.json"), ctx.rigModel).wasOk());

    auto r = call (c, ctx, "add_block", args ({ { "type", "Delay" }, { "near", "gain" } }));
    ASSERT_TRUE (r.ok) << r.error;
    const auto delay = r.result.getProperty ("id", "").toString().toStdString();
    EXPECT_EQ (delay, "delay");
    EXPECT_EQ (ctx.commits, 1);
    EXPECT_TRUE (ctx.lastReport.blocks.count (delay));
    EXPECT_TRUE (ctx.lastReport.recompile);
    EXPECT_EQ (r.result.getProperty ("outlets", yup::var()).size(), 2);  // dry and wet

    // Into the cord gain -> out: both outlets go on
    r = call (c, ctx, "insert_on_cord", args ({ { "id", yup::String (delay) }, { "from", "gain" }, { "to", "out" } }));
    ASSERT_TRUE (r.ok) << r.error;
    EXPECT_TRUE (hasCord (ctx.rigModel, "gain", 0, delay, 0));
    EXPECT_TRUE (hasCord (ctx.rigModel, delay, 0, "out", 0));
    EXPECT_TRUE (hasCord (ctx.rigModel, delay, 1, "out", 0));
    EXPECT_FALSE (hasCord (ctx.rigModel, "gain", 0, "out", 0));
    EXPECT_FALSE (call (c, ctx, "insert_on_cord", args ({ { "id", yup::String (delay) }, { "index", 0 } })).ok);  // has cords now

    // Refusals say why
    r = call (c, ctx, "connect", args ({ { "from", yup::String (delay) }, { "to", "gain" } }));
    EXPECT_FALSE (r.ok);
    EXPECT_TRUE (r.error.contains ("loop")) << r.error;
    r = call (c, ctx, "connect", args ({ { "from", "gain" }, { "to", yup::String (delay) } }));
    EXPECT_TRUE (r.error.contains ("exists")) << r.error;
    r = call (c, ctx, "connect", args ({ { "from", "gain" }, { "to", "nope" } }));
    EXPECT_TRUE (r.error.contains ("No block")) << r.error;
    r = call (c, ctx, "connect", args ({ { "from", "gain" }, { "from_port", 5 }, { "to", "out" } }));
    EXPECT_TRUE (r.error.contains ("outlet")) << r.error;
    r = call (c, ctx, "connect", args ({ { "from", "out" }, { "to", "gain" } }));
    EXPECT_TRUE (r.error.contains ("no outlets")) << r.error;
    const auto lfo = call (c, ctx, "add_block", args ({ { "type", "LFO" } })).result.getProperty ("id", "").toString().toStdString();
    r = call (c, ctx, "connect", args ({ { "from", yup::String (lfo) }, { "to", "out" } }));
    EXPECT_TRUE (r.error.contains ("Kinds differ")) << r.error;

    // A good one: the LFO into the Gain's modulation inlet
    const auto* gainEntry = findCatalogEntry ("Gain", "");
    int modInlet = -1;
    for (int i = 0; i < gainEntry->numInputs; ++i)
        if (gainEntry->inputKinds[static_cast<std::size_t> (i)] == PortKind::mod)
            modInlet = i;
    ASSERT_GE (modInlet, 0);
    r = call (c, ctx, "connect", args ({ { "from", yup::String (lfo) }, { "to", "gain" }, { "to_port", modInlet } }));
    ASSERT_TRUE (r.ok) << r.error;
    EXPECT_TRUE (hasCord (ctx.rigModel, lfo, 0, "gain", modInlet));

    // Disconnect by ends, then by a bad index
    r = call (c, ctx, "disconnect", args ({ { "from", yup::String (lfo) }, { "to", "gain" }, { "to_port", modInlet } }));
    ASSERT_TRUE (r.ok) << r.error;
    EXPECT_FALSE (hasCord (ctx.rigModel, lfo, 0, "gain", modInlet));
    EXPECT_FALSE (call (c, ctx, "disconnect", args ({ { "index", 99 } })).ok);

    // Delete closes the gap as the editor does
    r = call (c, ctx, "delete_blocks", args ({ { "ids", yup::Array<yup::var> { yup::var (yup::String (delay)) } } }));
    ASSERT_TRUE (r.ok) << r.error;
    EXPECT_FALSE (ctx.rigModel.findNode (yup::String (delay)).isValid());
    EXPECT_TRUE (hasCord (ctx.rigModel, "gain", 0, "out", 0));
    EXPECT_TRUE (ctx.lastReport.blocks.count ("gain") && ctx.lastReport.blocks.count ("out"));
    EXPECT_FALSE (call (c, ctx, "delete_blocks", args ({ { "ids", yup::Array<yup::var> { yup::var ("ghost") } } })).ok);

    // Unknown types get the describe errors
    r = call (c, ctx, "add_block", args ({ { "type", "delay" } }));
    EXPECT_FALSE (r.ok);
    EXPECT_TRUE (r.error.contains ("\"Delay\"")) << r.error;
}

TEST (ControlEdits, PlacementNeverStacksBoxes)
{
    FakeContext ctx;
    Controller c;
    ASSERT_TRUE (RigModel::loadFromFile (fixture ("rigs/gain_chain.tubarig.json"), ctx.rigModel).wasOk());
    std::vector<std::pair<double, double>> placed;
    for (int i = 0; i < 4; ++i)
    {
        const auto r = call (c, ctx, "add_block", args ({ { "type", "Gain" }, { "near", "gain" } }));
        ASSERT_TRUE (r.ok) << r.error;
        placed.push_back ({ static_cast<double> (r.result.getProperty ("x", 0)), static_cast<double> (r.result.getProperty ("y", 0)) });
    }
    const auto r = call (c, ctx, "add_block", args ({ { "type", "Gain" } }));  // waits at the top right (11e-3)
    placed.push_back ({ static_cast<double> (r.result.getProperty ("x", 0)), static_cast<double> (r.result.getProperty ("y", 0)) });
    for (std::size_t i = 0; i + 1 < placed.size(); ++i)
        EXPECT_GT (placed.back().first, placed[i].first + 100.0);
    EXPECT_EQ (placed.back().second, static_cast<double> (ctx.rigModel.findNode ("in").getProperty (ids::y)));
    const auto& tree = ctx.rigModel.getTree();
    for (int i = 0; i < tree.getNumChildren(); ++i)
        for (int j = i + 1; j < tree.getNumChildren(); ++j)
        {
            const auto a = tree.getChild (i), b = tree.getChild (j);
            if (a.getType() != ids::Node || b.getType() != ids::Node)
                continue;
            const bool overlap = std::abs (static_cast<double> (a.getProperty (ids::x)) - static_cast<double> (b.getProperty (ids::x))) < 150.0
                              && std::abs (static_cast<double> (a.getProperty (ids::y)) - static_cast<double> (b.getProperty (ids::y))) < 45.0;
            EXPECT_FALSE (overlap) << a.getProperty (ids::id).toString() << " / " << b.getProperty (ids::id).toString();
        }
    // Explicit coordinates are kept
    const auto at = call (c, ctx, "add_block", args ({ { "type", "Gain" }, { "x", 400 }, { "y", -50 } }));
    EXPECT_EQ (static_cast<double> (at.result.getProperty ("x", 0)), 400.0);
    EXPECT_EQ (static_cast<double> (at.result.getProperty ("y", 0)), -50.0);
    EXPECT_FALSE (call (c, ctx, "add_block", args ({ { "type", "Gain" }, { "near", "ghost" } })).ok);
}

TEST (ControlEdits, SetParamValuesAndSafety)
{
    FakeContext ctx;
    Controller c;
    ASSERT_TRUE (RigModel::loadFromFile (fixture ("rigs/gain_chain.tubarig.json"), ctx.rigModel).wasOk());

    // A level rises at most 6 dB per call; lowering is free
    auto r = call (c, ctx, "set_param", args ({ { "id", "gain" }, { "param", "gain_db" }, { "value", 12 } }));
    ASSERT_TRUE (r.ok) << r.error;
    EXPECT_FLOAT_EQ (paramOf (ctx.rigModel, "gain", "gain_db"), 0.0f);
    EXPECT_TRUE (r.result.hasProperty ("limited"));
    EXPECT_EQ (static_cast<double> (r.result.getProperty ("previous", 0)), -6.0);
    r = call (c, ctx, "set_param", args ({ { "id", "gain" }, { "param", "gain_db" }, { "value", "-30 dB" } }));
    ASSERT_TRUE (r.ok) << r.error;
    EXPECT_FLOAT_EQ (paramOf (ctx.rigModel, "gain", "gain_db"), -30.0f);
    EXPECT_FALSE (r.result.hasProperty ("limited"));

    // Toggles take true/false; a non-toggle refuses them
    r = call (c, ctx, "set_param", args ({ { "id", "gain" }, { "param", "bypass" }, { "value", true } }));
    ASSERT_TRUE (r.ok) << r.error;
    EXPECT_FLOAT_EQ (paramOf (ctx.rigModel, "gain", "bypass"), 1.0f);
    EXPECT_EQ (r.result.getProperty ("value", false), yup::var (true));
    EXPECT_FALSE (call (c, ctx, "set_param", args ({ { "id", "gain" }, { "param", "gain_db" }, { "value", true } })).ok);

    // Out of range clamps; unknown params list the real ones
    float gainMin = 0.0f;
    for (const auto& p : findCatalogEntry ("Gain", "")->params)
        if (std::string (p.id) == "gain_db")
            gainMin = p.min;
    r = call (c, ctx, "set_param", args ({ { "id", "gain" }, { "param", "gain_db" }, { "value", -1000 } }));
    ASSERT_TRUE (r.ok);
    EXPECT_FLOAT_EQ (paramOf (ctx.rigModel, "gain", "gain_db"), gainMin);
    EXPECT_EQ (r.result.getProperty ("value", 0).toString(), yup::String ("-inf"));  // silent there
    EXPECT_TRUE (call (c, ctx, "set_param", args ({ { "id", "gain" }, { "param", "gain_db" }, { "value", -40 } })).ok);
    r = call (c, ctx, "set_param", args ({ { "id", "gain" }, { "param", "gain_db" }, { "value", "-inf" } }));
    ASSERT_TRUE (r.ok) << r.error;
    EXPECT_FLOAT_EQ (paramOf (ctx.rigModel, "gain", "gain_db"), gainMin);
    r = call (c, ctx, "set_param", args ({ { "id", "gain" }, { "param", "volume" }, { "value", 1 } }));
    EXPECT_FALSE (r.ok);
    EXPECT_TRUE (r.error.contains ("gain_db")) << r.error;
    EXPECT_FALSE (call (c, ctx, "set_param", args ({ { "id", "ghost" }, { "param", "gain_db" }, { "value", 1 } })).ok);

    // A choice by name; a wrong name lists the choices
    const CatalogEntry* withChoice = nullptr;
    const ParamSpec* choice = nullptr;
    for (const auto& e : blockCatalog())
        for (const auto& p : e.params)
            if (choice == nullptr && p.choices != nullptr && p.taper == Taper::integer && p.max - p.min >= 1.0f)
            {
                withChoice = &e;
                choice = &p;
            }
    ASSERT_NE (choice, nullptr);
    const auto id = call (c, ctx, "add_block", args ({ { "type", yup::String (withChoice->type) }, { "variant", yup::String (withChoice->variant) } })).result.getProperty ("id", "").toString();
    const std::string all (choice->choices);
    const auto second = all.substr (all.find ('|') + 1, all.find ('|', all.find ('|') + 1) - all.find ('|') - 1);
    r = call (c, ctx, "set_param", args ({ { "id", id }, { "param", choice->id }, { "value", yup::String (second) } }));
    ASSERT_TRUE (r.ok) << r.error;
    EXPECT_FLOAT_EQ (paramOf (ctx.rigModel, id.toStdString(), choice->id), choice->min + 1.0f);
    r = call (c, ctx, "set_param", args ({ { "id", id }, { "param", choice->id }, { "value", "kazoo" } }));
    EXPECT_FALSE (r.ok);
    EXPECT_TRUE (r.error.contains ("choices")) << r.error;

    // A bound param: the reply warns, get_rig shows the live value and its Targets
    Engine::BoundParam b;
    b.node = "gain";
    b.param = "gain_db";
    b.value = -3.0f;
    b.targets = { "target7" };
    ctx.bound = { b };
    r = call (c, ctx, "set_param", args ({ { "id", "gain" }, { "param", "gain_db" }, { "value", -12 } }));
    ASSERT_TRUE (r.ok);
    EXPECT_TRUE (r.result.getProperty ("warning", "").toString().contains ("target7"));
    const auto rig = run (ctx, "get_rig");
    const auto* gain = findById (rig.getProperty ("blocks", yup::var()), "id", "gain");
    ASSERT_NE (gain, nullptr);
    const auto driven = gain->getProperty ("driven_by_bindings", yup::var()).getProperty ("gain_db", yup::var());
    EXPECT_EQ (static_cast<double> (driven.getProperty ("live_value", 0)), -3.0);
    EXPECT_EQ (driven.getProperty ("targets", yup::var())[0].toString(), yup::String ("target7"));
}

// set_params: all of them in one undo step, or none; the 6 dB limit counts the rises together
TEST (ControlEdits, APluginsControlsAreParams)
{
    FakeContext ctx;
    Controller c;
    const auto id = edits::addBlock (ctx.rigModel, "Plugin", "", 0.0f, 0.0f);
    const auto setTo = [&] (const char* param, float v) { return call (c, ctx, "set_param", args ({ { "id", yup::String (id) }, { "param", param }, { "value", v } })); };
    EXPECT_FALSE (setTo ("control1", 30.0f).ok);  // none picked yet
    ASSERT_TRUE (edits::addPluginControl (ctx.rigModel, id, { 0, "7", 0.5f, "Mix" }, 0.5f));
    const auto r = setTo ("control1", 30.0f);
    ASSERT_TRUE (r.ok) << r.error;
    EXPECT_FLOAT_EQ (paramOf (ctx.rigModel, id, "control1"), 30.0f);
    EXPECT_FALSE (setTo ("control2", 30.0f).ok);

    const auto rig = call (c, ctx, "get_rig", object());
    ASSERT_TRUE (rig.ok) << rig.error;
    EXPECT_TRUE (toJsonLine (rig.result).contains ("\"plugin_controls\"")) << toJsonLine (rig.result);
    EXPECT_TRUE (toJsonLine (rig.result).contains ("Mix"));

    // With the engine off too, only a control that is there is driven
    BindingModel b;
    ASSERT_TRUE (BindingModel::fromJsonString (yup::String (R"({"schemaVersion":4,"bindings":{"type":"Bindings","properties":{"name":"t"},"children":[
        {"type":"Block","properties":{"id":"a","type":"Target","node":")" + id + R"(","param":"control1","node_type":"Plugin"},"children":[]},
        {"type":"Block","properties":{"id":"b","type":"Target","node":")" + id + R"(","param":"control2","node_type":"Plugin"},"children":[]}]}})"), b).wasOk());
    const auto bound = boundParamsOf (ctx.rigModel, b);
    ASSERT_EQ (bound.size(), 1u);
    EXPECT_EQ (bound[0].name, "Mix");
}

TEST (ControlEdits, SetParamsIsAllOrNothing)
{
    FakeContext ctx;
    Controller c;
    ASSERT_TRUE (RigModel::loadFromFile (fixture ("rigs/gain_chain.tubarig.json"), ctx.rigModel).wasOk());
    ctx.rigModel.getUndoManager().clear();
    const auto before = ctx.rigModel.toJsonString();
    const auto p = [] (const char* id, const char* param, const yup::var& value) { return args ({ { "id", id }, { "param", param }, { "value", value } }); };
    const auto params = [] (std::initializer_list<yup::var> list)
    {
        yup::Array<yup::var> a;
        for (const auto& v : list)
            a.add (v);
        return yup::var (a);
    };

    // One bad entry (named by its place) and nothing changes
    for (const auto& bad : { p ("gain", "volume", 1), p ("ghost", "gain_db", 1), p ("gain", "gain_db", "loud"), p ("gain", "trim_out", -3) })
    {
        const auto r = call (c, ctx, "set_params", args ({ { "params", params ({ p ("gain", "trim_out", -2), bad }) } }));
        EXPECT_FALSE (r.ok) << toJsonLine (bad);
        EXPECT_TRUE (r.error.contains ("params[1]")) << r.error;
    }
    EXPECT_FALSE (call (c, ctx, "set_params", object()).ok);
    // Together 8 dB up: refused, though each alone would pass
    EXPECT_FALSE (call (c, ctx, "set_params", args ({ { "params", params ({ p ("gain", "gain_db", -2), p ("gain", "trim_out", 4) }) } })).ok);
    EXPECT_EQ (ctx.rigModel.toJsonString(), before);
    EXPECT_FALSE (ctx.rigModel.getUndoManager().canUndo());

    // Moving gain: 6 dB up in one place, down in another
    const auto cord = edits::cords (ctx.rigModel).front();
    auto edge = args ({ { "from", cord.getProperty (ids::from) }, { "from_port", cord.getProperty (ids::fromPort, 0) }, { "to", cord.getProperty (ids::to) }, { "to_port", cord.getProperty (ids::toPort, 0) } });
    EXPECT_FALSE (call (c, ctx, "set_params", args ({ { "params", params ({ p ("gain", "trim_out", -6) }) }, { "cords", params ({ edge }) } })).ok) << "latency_compensation is needed";
    set (edge, "latency_compensation", false);
    EXPECT_FALSE (call (c, ctx, "set_params", args ({ { "cords", params ({ edge, edge }) } })).ok);
    EXPECT_EQ (ctx.rigModel.toJsonString(), before);
    auto r = call (c, ctx, "set_params", args ({ { "params", params ({ p ("gain", "gain_db", 0), p ("gain", "trim_out", -6), p ("gain", "bypass", true) }) }, { "cords", params ({ edge }) } }));
    ASSERT_TRUE (r.ok) << r.error;
    EXPECT_FLOAT_EQ (paramOf (ctx.rigModel, "gain", "gain_db"), 0.0f);
    EXPECT_FLOAT_EQ (paramOf (ctx.rigModel, "gain", "trim_out"), -6.0f);
    EXPECT_FLOAT_EQ (paramOf (ctx.rigModel, "gain", "bypass"), 1.0f);
    EXPECT_FALSE (edits::compensates (edits::cords (ctx.rigModel).front()));
    EXPECT_EQ (r.result["params"].size(), 3);
    EXPECT_EQ (static_cast<double> (r.result["params"][0]["previous"]), -6.0);
    EXPECT_EQ (r.result["cords"][0]["previous"], yup::var (true));

    // One undo takes all of it back
    ASSERT_TRUE (ctx.rigModel.getUndoManager().undo());
    EXPECT_EQ (ctx.rigModel.toJsonString(), before);

    // On again removes the property: the rig saves as it was
    ASSERT_TRUE (call (c, ctx, "set_params", args ({ { "cords", params ({ edge }) } })).ok);
    set (edge, "latency_compensation", true);
    ASSERT_TRUE (call (c, ctx, "set_params", args ({ { "cords", params ({ edge }) } })).ok);
    EXPECT_EQ (ctx.rigModel.toJsonString(), before);

    // In a batch it is one step of it, and a candidate has no limit
    c.limitRises = false;
    ASSERT_TRUE (call (c, ctx, "begin_batch", object()).ok);
    ASSERT_TRUE (call (c, ctx, "set_params", args ({ { "params", params ({ p ("gain", "gain_db", 6), p ("gain", "trim_out", 6) }) } })).ok);
    ASSERT_TRUE (call (c, ctx, "set_param", p ("gain", "gain_db", 3)).ok);
    ASSERT_TRUE (call (c, ctx, "end_batch", object()).ok);
    ASSERT_TRUE (ctx.rigModel.getUndoManager().undo());
    EXPECT_EQ (ctx.rigModel.toJsonString(), before);
}

#if TUBARIG_RUNS_SCRIPTS
TEST (ControlEdits, WriteScript)
{
    YdspHost host;
    ScriptHost::setCurrent (&host);
    FakeContext ctx;
    Controller c;
    ASSERT_TRUE (RigModel::loadFromFile (fixture ("rigs/gain_chain.tubarig.json"), ctx.rigModel).wasOk());
    const auto id = call (c, ctx, "add_block", args ({ { "type", "Script" } })).result.getProperty ("id", "").toString();
    const auto before = ctx.rigModel.toJsonString();

    // The guide's example runs
    const auto guide = call (c, ctx, "get_script", object()).result.getProperty ("guide", "").toString();
    const auto example = guide.fromFirstOccurrenceOf ("```ydsp\n", false, false).upToFirstOccurrenceOf ("```", false, false);
    ASSERT_TRUE (example.isNotEmpty());
    auto r = call (c, ctx, "write_script", args ({ { "id", id }, { "source", example } }));
    ASSERT_TRUE (r.ok) << r.error;
    EXPECT_EQ (r.result["name"].toString(), "Note Filter");
    ASSERT_EQ (r.result["params"].size(), 3);
    EXPECT_FALSE (r.result.hasProperty ("warnings"));
    EXPECT_EQ (call (c, ctx, "get_script", args ({ { "id", id } })).result["source"].toString(), example);
    EXPECT_TRUE (call (c, ctx, "set_param", args ({ { "id", id }, { "param", "octaves" }, { "value", 3 } })).ok);

    // A bad one changes nothing, and says where
    const auto good = ctx.rigModel.toJsonString();
    r = call (c, ctx, "write_script", args ({ { "id", id }, { "source", example.replace ("out = low;", "out = lowww;") } }));
    EXPECT_FALSE (r.ok);
    EXPECT_TRUE (r.error.contains ("line 2")) << r.error;
    EXPECT_FALSE (call (c, ctx, "write_script", args ({ { "id", "gain" }, { "source", example } })).ok);
    EXPECT_EQ (ctx.rigModel.toJsonString(), good);

    ASSERT_TRUE (ctx.rigModel.getUndoManager().undo());
    ASSERT_TRUE (ctx.rigModel.getUndoManager().undo());
    EXPECT_EQ (ctx.rigModel.toJsonString(), before);
    ScriptHost::setCurrent (nullptr);
}
#endif

TEST (ControlEdits, VariantMoveAndUndo)
{
    FakeContext ctx;
    Controller c;
    ASSERT_TRUE (RigModel::loadFromFile (fixture ("rigs/gain_chain.tubarig.json"), ctx.rigModel).wasOk());
    const auto start = ctx.rigModel.toJsonString();
    const auto variants = variantsOf ("Delay");
    ASSERT_GE (variants.size(), 2u);

    const auto id = call (c, ctx, "add_block", args ({ { "type", "Delay" } })).result.getProperty ("id", "").toString();
    auto r = call (c, ctx, "set_variant", args ({ { "id", id }, { "variant", yup::String (variants[1]) } }));
    ASSERT_TRUE (r.ok) << r.error;
    EXPECT_EQ (ctx.rigModel.findNode (id).getProperty (ids::variant).toString().toStdString(), variants[1]);
    r = call (c, ctx, "set_variant", args ({ { "id", id }, { "variant", "Kazoo" } }));
    EXPECT_FALSE (r.ok);
    EXPECT_TRUE (r.error.contains (yup::String (variants[0]))) << r.error;

    yup::Array<yup::var> moves;
    auto m = object();
    set (m, "id", id);
    set (m, "x", 300);
    set (m, "y", 10);
    moves.add (m);
    r = call (c, ctx, "move_blocks", args ({ { "moves", moves } }));
    ASSERT_TRUE (r.ok) << r.error;
    EXPECT_FALSE (ctx.lastReport.recompile);
    EXPECT_EQ (static_cast<double> (ctx.rigModel.findNode (id).getProperty (ids::x)), 300.0);

    // Three steps back: the rig as it was
    r = call (c, ctx, "undo", args ({ { "steps", 3 } }));
    ASSERT_TRUE (r.ok) << r.error;
    EXPECT_EQ (static_cast<int> (r.result.getProperty ("undone", 0)), 3);
    EXPECT_EQ (ctx.rigModel.toJsonString(), start);
    r = call (c, ctx, "undo", object());
    EXPECT_EQ (static_cast<int> (r.result.getProperty ("undone", -1)), 0);
}

TEST (ControlEdits, BatchIsOneUndoStep)
{
    FakeContext ctx;
    Controller c;
    ASSERT_TRUE (RigModel::loadFromFile (fixture ("rigs/gain_chain.tubarig.json"), ctx.rigModel).wasOk());
    const auto start = ctx.rigModel.toJsonString();

    EXPECT_FALSE (call (c, ctx, "end_batch", object()).ok);
    ASSERT_TRUE (call (c, ctx, "begin_batch", args ({ { "label", "Dub chain" } })).ok);
    EXPECT_FALSE (call (c, ctx, "begin_batch", object()).ok);
    const auto delay = call (c, ctx, "add_block", args ({ { "type", "Delay" }, { "near", "gain" } })).result.getProperty ("id", "").toString();
    ASSERT_TRUE (call (c, ctx, "insert_on_cord", args ({ { "id", delay }, { "from", "gain" }, { "to", "out" } })).ok);
    const auto reverb = call (c, ctx, "add_block", args ({ { "type", "Reverb" }, { "near", delay } })).result.getProperty ("id", "").toString();
    ASSERT_TRUE (call (c, ctx, "connect", args ({ { "from", delay }, { "from_port", 1 }, { "to", reverb } })).ok);
    ASSERT_TRUE (call (c, ctx, "connect", args ({ { "from", reverb }, { "to", "out" } })).ok);
    ASSERT_TRUE (call (c, ctx, "set_param", args ({ { "id", "gain" }, { "param", "gain_db" }, { "value", -10 } })).ok);
    EXPECT_FALSE (call (c, ctx, "undo", object()).ok);  // not inside a batch
    const auto built = ctx.rigModel.toJsonString();
    const int commitsBefore = ctx.commits;

    auto r = call (c, ctx, "end_batch", object());
    ASSERT_TRUE (r.ok) << r.error;
    EXPECT_EQ (r.result.getProperty ("rig", yup::var()).getProperty ("folded", false), yup::var (true));
    EXPECT_EQ (static_cast<int> (r.result.getProperty ("rig", yup::var()).getProperty ("steps", 0)), 6);
    EXPECT_EQ (static_cast<int> (r.result.getProperty ("bindings", yup::var()).getProperty ("steps", -1)), 0);
    EXPECT_EQ (ctx.commits, commitsBefore + 1);
    EXPECT_TRUE (ctx.lastReport.blocks.count (delay.toStdString()) && ctx.lastReport.blocks.count (reverb.toStdString()));
    EXPECT_EQ (ctx.rigModel.toJsonString(), built);  // the same rig, now one step
    ASSERT_TRUE (ctx.rigModel.getUndoManager().undo());
    EXPECT_EQ (ctx.rigModel.toJsonString(), start);
    ASSERT_TRUE (ctx.rigModel.getUndoManager().redo());
    EXPECT_EQ (ctx.rigModel.toJsonString(), built);

    // The user edits by hand mid-batch: the batch's steps stay separate, nothing is lost
    ASSERT_TRUE (call (c, ctx, "begin_batch", object()).ok);
    ASSERT_TRUE (call (c, ctx, "set_param", args ({ { "id", "gain" }, { "param", "gain_db" }, { "value", -20 } })).ok);
    edits::moveBlock (ctx.rigModel, "out", 0.0f, 400.0f);  // by hand
    ASSERT_TRUE (call (c, ctx, "set_param", args ({ { "id", "gain" }, { "param", "gain_db" }, { "value", -24 } })).ok);
    const auto mixed = ctx.rigModel.toJsonString();
    r = call (c, ctx, "end_batch", object());
    ASSERT_TRUE (r.ok);
    EXPECT_EQ (r.result.getProperty ("rig", yup::var()).getProperty ("folded", true), yup::var (false));
    EXPECT_EQ (ctx.rigModel.toJsonString(), mixed);
    EXPECT_FALSE (c.inBatch());

    // reset() (AI switched off) drops an open batch
    ASSERT_TRUE (call (c, ctx, "begin_batch", object()).ok);
    c.reset();
    EXPECT_FALSE (c.inBatch());
    EXPECT_FALSE (call (c, ctx, "end_batch", object()).ok);
}

//==============================================================================
// 11c: binding edits

namespace
{
bool hasWire (const BindingModel& m, const std::string& from, int fromPort, const std::string& to, int toPort)
{
    for (const auto& w : bedits::wires (m))
        if (w.getProperty (bids::from).toString().toStdString() == from && static_cast<int> (w.getProperty (bids::fromPort)) == fromPort
            && w.getProperty (bids::to).toString().toStdString() == to && static_cast<int> (w.getProperty (bids::toPort)) == toPort)
            return true;
    return false;
}

int portIndex (const std::string& type, bool input, const std::string& name)
{
    const auto* info = bedits::infoForType (type);
    const auto& list = input ? info->inputs : info->outputs;
    for (std::size_t i = 0; i < list.size(); ++i)
        if (name == list[i].name)
            return static_cast<int> (i);
    return -1;
}

yup::String idOf (const Reply& r)
{
    EXPECT_TRUE (r.ok) << r.error;
    return r.result.getProperty ("id", "").toString();
}
} // namespace

TEST (ControlBindings, BuildAStickToParamBinding)
{
    FakeContext ctx;
    Controller c;
    ASSERT_TRUE (RigModel::loadFromFile (fixture ("rigs/gain_chain.tubarig.json"), ctx.rigModel).wasOk());

    // Stick -> SplitAxes -> Target gain.gain_db, by port names
    const auto stick = idOf (call (c, ctx, "add_binding_block", args ({ { "type", "Stick" } })));
    EXPECT_EQ (ctx.lastReport.canvas, EditCanvas::bindings);
    auto settings = object();
    set (settings, "side", "RIGHT");  // choices are matched without case
    auto r = call (c, ctx, "set_binding_settings", args ({ { "id", stick }, { "settings", settings } }));
    ASSERT_TRUE (r.ok) << r.error;
    EXPECT_EQ (ctx.bindingModel.findBlock (stick).getProperty ("side").toString(), yup::String ("right"));

    const auto axes = idOf (call (c, ctx, "add_binding_block", args ({ { "type", "SplitAxes" }, { "near", stick } })));
    auto targetSettings = object();
    set (targetSettings, "node", "gain");
    set (targetSettings, "param", "gain_db");
    set (targetSettings, "mode", "absolute");
    r = call (c, ctx, "add_binding_block", args ({ { "type", "Target" }, { "near", axes }, { "settings", targetSettings } }));
    const auto target = idOf (r);
    EXPECT_FALSE (r.result.hasProperty ("warnings"));
    const auto t = ctx.bindingModel.findBlock (target);
    EXPECT_EQ (t.getProperty ("node").toString(), yup::String ("gain"));
    EXPECT_EQ (t.getProperty ("param").toString(), yup::String ("gain_db"));
    EXPECT_EQ (t.getProperty ("node_type").toString(), yup::String ("Gain"));  // the fallback, as the panel sets it

    r = call (c, ctx, "connect_binding", args ({ { "from", stick }, { "from_port", "xy" }, { "to", axes }, { "to_port", "xy" } }));
    ASSERT_TRUE (r.ok) << r.error;
    r = call (c, ctx, "connect_binding", args ({ { "from", axes }, { "from_port", "up" }, { "to", target } }));
    ASSERT_TRUE (r.ok) << r.error;
    EXPECT_TRUE (hasWire (ctx.bindingModel, stick.toStdString(), portIndex ("Stick", false, "xy"), axes.toStdString(), 0));
    EXPECT_TRUE (hasWire (ctx.bindingModel, axes.toStdString(), portIndex ("SplitAxes", false, "up"), target.toStdString(), 0));

    // A Scale into that wire, then its range
    const auto scale = idOf (call (c, ctx, "add_binding_block", args ({ { "type", "Scale" } })));
    r = call (c, ctx, "insert_on_wire", args ({ { "id", scale }, { "from", axes }, { "from_port", "up" }, { "to", target } }));
    ASSERT_TRUE (r.ok) << r.error;
    EXPECT_TRUE (hasWire (ctx.bindingModel, axes.toStdString(), portIndex ("SplitAxes", false, "up"), scale.toStdString(), 0));
    EXPECT_TRUE (hasWire (ctx.bindingModel, scale.toStdString(), 0, target.toStdString(), 0));
    auto range = object();
    set (range, "out_min", -24);
    set (range, "out_max", "-6");
    ASSERT_TRUE (call (c, ctx, "set_binding_settings", args ({ { "id", scale }, { "settings", range } })).ok);
    EXPECT_EQ (static_cast<double> (ctx.bindingModel.findBlock (scale).getProperty ("out_min")), -24.0);
    EXPECT_EQ (static_cast<double> (ctx.bindingModel.findBlock (scale).getProperty ("out_max")), -6.0);

    // get_bindings shows it all
    const auto b = run (ctx, "get_bindings");
    EXPECT_EQ (b.getProperty ("blocks", yup::var()).size(), 4);
    EXPECT_EQ (b.getProperty ("wires", yup::var()).size(), 3);

    // Disconnect by names, delete, undo the bindings
    r = call (c, ctx, "disconnect_binding", args ({ { "from", scale }, { "from_port", "out" }, { "to", target }, { "to_port", "in" } }));
    ASSERT_TRUE (r.ok) << r.error;
    EXPECT_FALSE (hasWire (ctx.bindingModel, scale.toStdString(), 0, target.toStdString(), 0));
    ASSERT_TRUE (call (c, ctx, "delete_binding_blocks", args ({ { "ids", yup::Array<yup::var> { yup::var (scale) } } })).ok);
    EXPECT_FALSE (ctx.bindingModel.findBlock (scale).isValid());
    r = call (c, ctx, "undo", args ({ { "which", "bindings" }, { "steps", 2 } }));
    ASSERT_TRUE (r.ok) << r.error;
    EXPECT_EQ (static_cast<int> (r.result.getProperty ("undone", 0)), 2);
    EXPECT_TRUE (hasWire (ctx.bindingModel, scale.toStdString(), 0, target.toStdString(), 0));
    EXPECT_EQ (ctx.lastReport.canvas, EditCanvas::bindings);
    EXPECT_FALSE (call (c, ctx, "undo", args ({ { "which", "both" } })).ok);
}

TEST (ControlBindings, RefusalsAndWarnings)
{
    FakeContext ctx;
    Controller c;
    ASSERT_TRUE (RigModel::loadFromFile (fixture ("rigs/gain_chain.tubarig.json"), ctx.rigModel).wasOk());
    auto badKey = object();
    set (badKey, "colour", "red");
    auto r = call (c, ctx, "add_binding_block", args ({ { "type", "Button" }, { "settings", badKey } }));
    EXPECT_FALSE (r.ok);
    EXPECT_TRUE (r.error.contains ("button")) << r.error;  // lists the real settings
    EXPECT_EQ (ctx.bindingModel.getTree().getNumChildren(), 0);  // nothing added
    auto badChoice = object();
    set (badChoice, "button", "kazoo");
    r = call (c, ctx, "add_binding_block", args ({ { "type", "Button" }, { "settings", badChoice } }));
    EXPECT_FALSE (r.ok);
    EXPECT_TRUE (r.error.contains ("choices")) << r.error;
    r = call (c, ctx, "add_binding_block", args ({ { "type", "button" } }));
    EXPECT_FALSE (r.ok);
    EXPECT_TRUE (r.error.contains ("\"Button\"")) << r.error;

    const auto button = idOf (call (c, ctx, "add_binding_block", args ({ { "type", "Button" } })));
    auto ghost = object();
    set (ghost, "node", "nowhere");
    set (ghost, "param", "gain_db");
    r = call (c, ctx, "add_binding_block", args ({ { "type", "Target" }, { "settings", ghost } }));
    const auto target = idOf (r);
    EXPECT_TRUE (r.result.getProperty ("warnings", yup::var())[0].toString().contains ("no block")) << toJsonLine (r.result);
    auto badParam = object();
    set (badParam, "node", "gain");
    set (badParam, "param", "volume");
    r = call (c, ctx, "set_binding_settings", args ({ { "id", target }, { "settings", badParam } }));
    ASSERT_TRUE (r.ok);
    EXPECT_TRUE (r.result.getProperty ("warnings", yup::var())[0].toString().contains ("no param")) << toJsonLine (r.result);

    // A Trigger can't feed a Value inlet; a held Gate can
    r = call (c, ctx, "connect_binding", args ({ { "from", button }, { "from_port", "press" }, { "to", target } }));
    EXPECT_FALSE (r.ok);
    EXPECT_TRUE (r.error.contains ("Types don't connect")) << r.error;
    r = call (c, ctx, "connect_binding", args ({ { "from", button }, { "from_port", "nope" }, { "to", target } }));
    EXPECT_FALSE (r.ok);
    EXPECT_TRUE (r.error.contains ("held")) << r.error;  // lists the outlets
    ASSERT_TRUE (call (c, ctx, "connect_binding", args ({ { "from", button }, { "from_port", "held" }, { "to", target } })).ok);
    EXPECT_FALSE (call (c, ctx, "connect_binding", args ({ { "from", button }, { "from_port", "held" }, { "to", target } })).ok);  // exists

    // A second source into the same inlet replaces the first
    const auto button2 = idOf (call (c, ctx, "add_binding_block", args ({ { "type", "Button" } })));
    r = call (c, ctx, "connect_binding", args ({ { "from", button2 }, { "from_port", "held" }, { "to", target } }));
    ASSERT_TRUE (r.ok) << r.error;
    EXPECT_TRUE (r.result.getProperty ("replaced", "").toString().contains (button)) << toJsonLine (r.result);
    EXPECT_EQ (bedits::wires (ctx.bindingModel).size(), 1u);

    // Loops are refused
    const auto s1 = idOf (call (c, ctx, "add_binding_block", args ({ { "type", "Scale" } })));
    const auto s2 = idOf (call (c, ctx, "add_binding_block", args ({ { "type", "Scale" } })));
    ASSERT_TRUE (call (c, ctx, "connect_binding", args ({ { "from", s1 }, { "to", s2 } })).ok);
    r = call (c, ctx, "connect_binding", args ({ { "from", s2 }, { "to", s1 } }));
    EXPECT_FALSE (r.ok);
    EXPECT_TRUE (r.error.contains ("loop")) << r.error;
    EXPECT_FALSE (call (c, ctx, "insert_on_wire", args ({ { "id", s1 }, { "index", 0 } })).ok);  // has wires
    EXPECT_FALSE (call (c, ctx, "disconnect_binding", args ({ { "index", 9 } })).ok);
    EXPECT_FALSE (call (c, ctx, "delete_binding_blocks", args ({ { "ids", yup::Array<yup::var> { yup::var ("ghost") } } })).ok);
}

TEST (ControlBindings, BatchFoldsEachEditor)
{
    FakeContext ctx;
    Controller c;
    ASSERT_TRUE (RigModel::loadFromFile (fixture ("rigs/gain_chain.tubarig.json"), ctx.rigModel).wasOk());
    const auto rigStart = ctx.rigModel.toJsonString(), bindingsStart = ctx.bindingModel.toJsonString();

    ASSERT_TRUE (call (c, ctx, "begin_batch", args ({ { "label", "Delay with a stick" } })).ok);
    const auto delay = idOf (call (c, ctx, "add_block", args ({ { "type", "Delay" } })));
    ASSERT_TRUE (call (c, ctx, "insert_on_cord", args ({ { "id", delay }, { "from", "gain" }, { "to", "out" } })).ok);
    const auto stick = idOf (call (c, ctx, "add_binding_block", args ({ { "type", "Stick" } })));
    const auto axes = idOf (call (c, ctx, "add_binding_block", args ({ { "type", "SplitAxes" } })));
    auto ts = object();
    set (ts, "node", delay);
    set (ts, "param", "delay_send");
    set (ts, "mode", "normalized");
    const auto target = idOf (call (c, ctx, "add_binding_block", args ({ { "type", "Target" }, { "settings", ts } })));
    ASSERT_TRUE (call (c, ctx, "connect_binding", args ({ { "from", stick }, { "to", axes } })).ok);
    ASSERT_TRUE (call (c, ctx, "connect_binding", args ({ { "from", axes }, { "from_port", "up" }, { "to", target } })).ok);
    const auto rigBuilt = ctx.rigModel.toJsonString(), bindingsBuilt = ctx.bindingModel.toJsonString();

    const auto r = call (c, ctx, "end_batch", object());
    ASSERT_TRUE (r.ok) << r.error;
    EXPECT_EQ (r.result.getProperty ("rig", yup::var()).getProperty ("folded", false), yup::var (true));
    EXPECT_EQ (r.result.getProperty ("bindings", yup::var()).getProperty ("folded", false), yup::var (true));
    EXPECT_EQ (static_cast<int> (r.result.getProperty ("bindings", yup::var()).getProperty ("steps", 0)), 5);
    EXPECT_EQ (ctx.rigModel.toJsonString(), rigBuilt);
    EXPECT_EQ (ctx.bindingModel.toJsonString(), bindingsBuilt);
    ASSERT_TRUE (ctx.bindingModel.getUndoManager().undo());
    EXPECT_EQ (ctx.bindingModel.toJsonString(), bindingsStart);
    ASSERT_TRUE (ctx.rigModel.getUndoManager().undo());
    EXPECT_EQ (ctx.rigModel.toJsonString(), rigStart);
}

// arrange (11e-2): tidies a canvas in one undo step; touched = the batch's blocks only
TEST (ControlEdits, ArrangeTidiesInOneUndoStep)
{
    FakeContext ctx;
    Controller c;
    ASSERT_TRUE (RigModel::loadFromFile (fixture ("rigs/gain_chain.tubarig.json"), ctx.rigModel).wasOk());
    const auto start = ctx.rigModel.toJsonString();
    EXPECT_FALSE (call (c, ctx, "arrange", args ({ { "scope", "touched" } })).ok) << "no batch yet";
    EXPECT_FALSE (call (c, ctx, "arrange", args ({ { "which", "canvas" } })).ok);
    EXPECT_FALSE (call (c, ctx, "arrange", args ({ { "scope", "some" } })).ok);
    yup::Array<yup::var> unknown;
    unknown.add ("nope");
    EXPECT_FALSE (call (c, ctx, "arrange", args ({ { "scope", "ids" }, { "ids", unknown } })).ok);
    EXPECT_EQ (ctx.rigModel.toJsonString(), start);

    // A batch builds and folds into one step; arrange is refused inside it, then tidies what
    // it touched as a step of its own
    ASSERT_TRUE (call (c, ctx, "begin_batch", object()).ok);
    const auto delay = idOf (call (c, ctx, "add_block", args ({ { "type", "Delay" }, { "x", 900 }, { "y", -400 } })));
    ASSERT_TRUE (call (c, ctx, "insert_on_cord", args ({ { "id", delay }, { "from", "gain" }, { "to", "out" } })).ok);
    const auto lfo = idOf (call (c, ctx, "add_block", args ({ { "type", "LFO" }, { "x", -700 }, { "y", 900 } })));
    ASSERT_TRUE (call (c, ctx, "connect", args ({ { "from", lfo }, { "to", "gain" }, { "to_port", 1 } })).ok);
    EXPECT_FALSE (call (c, ctx, "arrange", args ({ { "scope", "touched" } })).ok) << "not inside a batch";
    const auto built = ctx.rigModel.toJsonString();
    auto r = call (c, ctx, "end_batch", object());
    ASSERT_TRUE (r.ok) << r.error;
    EXPECT_EQ (r.result.getProperty ("rig", yup::var()).getProperty ("folded", false), yup::var (true));
    EXPECT_EQ (ctx.rigModel.toJsonString(), built);

    r = call (c, ctx, "arrange", args ({ { "scope", "touched" } }));
    ASSERT_TRUE (r.ok) << r.error;
    EXPECT_GE (static_cast<int> (r.result.getProperty ("moved", 0)), 2);
    EXPECT_FALSE (ctx.lastReport.recompile);
    EXPECT_TRUE (ctx.lastReport.blocks.count (delay.toStdString()) > 0);
    const auto g = layout::rigGraph (ctx.rigModel);
    std::vector<layout::Point> at;
    for (const auto& n : g.nodes)
        at.push_back ({ n.x, n.y });
    EXPECT_EQ (layout::overlaps (g, at, 1.0f), 0);
    const auto node = [&ctx] (const yup::String& id, const char* key)
    { return static_cast<float> (static_cast<double> (ctx.rigModel.findNode (id).getProperty (yup::Identifier (key), 0.0))); };
    EXPECT_GT (node (delay, "y"), node ("gain", "y")) << "below its source";
    EXPECT_LT (node (delay, "y"), node ("out", "y")) << "above its target (out pushed down if needed)";
    EXPECT_EQ (node (lfo, "y"), node ("gain", "y")) << "the LFO beside the block it drives";
    EXPECT_GT (node (lfo, "x"), node ("gain", "x"));
    const auto tidied = ctx.rigModel.toJsonString();
    ASSERT_TRUE (ctx.rigModel.getUndoManager().undo());
    EXPECT_EQ (ctx.rigModel.toJsonString(), built) << "one Cmd+Z takes back the tidy only";
    ASSERT_TRUE (ctx.rigModel.getUndoManager().undo());
    EXPECT_EQ (ctx.rigModel.toJsonString(), start) << "a second takes back the build";
    ASSERT_TRUE (ctx.rigModel.getUndoManager().redo());
    ASSERT_TRUE (ctx.rigModel.getUndoManager().redo());
    EXPECT_EQ (ctx.rigModel.toJsonString(), tidied);

    // all: everything, one undo step
    const auto beforeAll = ctx.rigModel.toJsonString();
    const int commits = ctx.commits;
    r = call (c, ctx, "arrange", object());
    ASSERT_TRUE (r.ok) << r.error;
    if (static_cast<int> (r.result.getProperty ("moved", 0)) > 0)
    {
        EXPECT_EQ (ctx.commits, commits + 1);
        ASSERT_TRUE (ctx.rigModel.getUndoManager().undo());
        EXPECT_EQ (ctx.rigModel.toJsonString(), beforeAll);
        ASSERT_TRUE (ctx.rigModel.getUndoManager().redo());
    }
    // Already tidy: nothing moves, no step, no commit
    const auto tidyJson = ctx.rigModel.toJsonString();
    const int commitsTidy = ctx.commits;
    r = call (c, ctx, "arrange", object());
    ASSERT_TRUE (r.ok) << r.error;
    EXPECT_EQ (static_cast<int> (r.result.getProperty ("moved", -1)), 0);
    EXPECT_EQ (ctx.commits, commitsTidy);
    EXPECT_EQ (ctx.rigModel.toJsonString(), tidyJson);

    // ids: only those listed move
    ASSERT_TRUE (call (c, ctx, "move_blocks", args ({ { "moves", [] {
                                                           yup::Array<yup::var> m;
                                                           auto o = object();
                                                           set (o, "id", "gain");
                                                           set (o, "x", 600);
                                                           set (o, "y", 600);
                                                           m.add (o);
                                                           return yup::var (m);
                                                       }() } })).ok);
    const float outX = node ("out", "x"), outY = node ("out", "y");
    yup::Array<yup::var> one;
    one.add ("gain");
    EXPECT_TRUE (call (c, ctx, "arrange", args ({ { "scope", "ids" }, { "ids", one } })).ok);
    EXPECT_LT (node ("gain", "y"), 600.0f) << "gain placed again from its cords";
    EXPECT_EQ (node ("out", "x"), outX) << "the rest stays put";
    EXPECT_EQ (node ("out", "y"), outY);
}

// 11e-3: blocks an agent adds without x / y are placed from their cords as it wires them, in the
// same undo step; the rest stay (what has no room below moves down a row); one the user moved
// stays where they put it.
TEST (ControlEdits, AgentBlocksArePlacedFromTheirCords)
{
    FakeContext ctx;
    Controller c;
    ASSERT_TRUE (RigModel::loadFromFile (fixture ("rigs/gain_chain.tubarig.json"), ctx.rigModel).wasOk());
    const auto pos = [&ctx] (const yup::String& id)
    {
        const auto n = ctx.rigModel.findNode (id);
        return layout::Point { static_cast<float> (static_cast<double> (n.getProperty (ids::x))), static_cast<float> (static_cast<double> (n.getProperty (ids::y))) };
    };
    const auto inAt = pos ("in"), gainAt = pos ("gain"), outAt = pos ("out");

    // An Overdrive and a Filter into the chain, an LFO on the Filter: built in this order
    const auto drive = idOf (call (c, ctx, "add_block", args ({ { "type", "Overdrive" } })));
    EXPECT_EQ (pos (drive).y, inAt.y) << "waits at the top right";
    const auto before = ctx.rigModel.toJsonString();
    ASSERT_TRUE (call (c, ctx, "insert_on_cord", args ({ { "id", drive }, { "from", "gain" }, { "to", "out" } })).ok);
    EXPECT_GT (pos (drive).y, gainAt.y);
    EXPECT_LT (pos (drive).y, pos ("out").y);
    EXPECT_EQ (pos ("in"), inAt) << "the rest stays";
    EXPECT_EQ (pos ("gain"), gainAt);
    EXPECT_GE (pos ("out").y, outAt.y) << "out moves down only if it has to";
    // One undo step: the insert and its placement
    const auto inserted = ctx.rigModel.toJsonString();
    ASSERT_TRUE (ctx.rigModel.getUndoManager().undo());
    EXPECT_EQ (ctx.rigModel.toJsonString(), before);
    ASSERT_TRUE (ctx.rigModel.getUndoManager().redo());
    EXPECT_EQ (ctx.rigModel.toJsonString(), inserted);

    const auto filter = idOf (call (c, ctx, "add_block", args ({ { "type", "Filter" } })));
    ASSERT_TRUE (call (c, ctx, "insert_on_cord", args ({ { "id", filter }, { "from", drive }, { "to", "out" } })).ok);
    const auto lfo = idOf (call (c, ctx, "add_block", args ({ { "type", "LFO" } })));
    ASSERT_TRUE (call (c, ctx, "connect", args ({ { "from", lfo }, { "to", filter }, { "to_port", 1 } })).ok);
    EXPECT_GT (pos (filter).y, pos (drive).y);
    EXPECT_GT (pos ("out").y, pos (filter).y);
    EXPECT_EQ (pos (lfo).y, pos (filter).y) << "the LFO beside the Filter";
    EXPECT_GT (pos (lfo).x, pos (filter).x);
    const auto g = layout::rigGraph (ctx.rigModel);
    std::vector<layout::Point> at;
    for (const auto& n : g.nodes)
        at.push_back ({ n.x, n.y });
    EXPECT_EQ (layout::overlaps (g, at, 1.0f), 0);

    // The user moves the Filter: wiring it again leaves it there
    edits::moveBlocks (ctx.rigModel, { { filter.toStdString(), { 900.0f, 900.0f } } });
    ASSERT_TRUE (call (c, ctx, "connect", args ({ { "from", "in" }, { "to", filter } })).ok);
    EXPECT_EQ (pos (filter), (layout::Point { 900.0f, 900.0f }));
    // Given x / y: put there and left
    const auto fixedOne = idOf (call (c, ctx, "add_block", args ({ { "type", "Gain" }, { "x", -500 }, { "y", -500 } })));
    ASSERT_TRUE (call (c, ctx, "connect", args ({ { "from", "in" }, { "to", fixedOne } })).ok);
    EXPECT_EQ (pos (fixedOne), (layout::Point { -500.0f, -500.0f }));
}

TEST (ControlBindings, AgentBindingBlocksArePlacedFromTheirWires)
{
    FakeContext ctx;
    Controller c;
    ASSERT_TRUE (RigModel::loadFromFile (fixture ("rigs/gain_chain.tubarig.json"), ctx.rigModel).wasOk());
    const auto pos = [&ctx] (const yup::String& id)
    {
        const auto n = ctx.bindingModel.findBlock (id);
        return layout::Point { static_cast<float> (static_cast<double> (n.getProperty (bids::x))), static_cast<float> (static_cast<double> (n.getProperty (bids::y))) };
    };
    ASSERT_TRUE (call (c, ctx, "begin_batch", object()).ok);
    const auto stick = idOf (call (c, ctx, "add_binding_block", args ({ { "type", "Stick" } })));
    const auto axes = idOf (call (c, ctx, "add_binding_block", args ({ { "type", "SplitAxes" } })));
    auto ts = object();
    set (ts, "node", "gain");
    set (ts, "param", "gain_db");
    const auto target = idOf (call (c, ctx, "add_binding_block", args ({ { "type", "Target" }, { "settings", ts } })));
    ASSERT_TRUE (call (c, ctx, "connect_binding", args ({ { "from", stick }, { "to", axes } })).ok);
    ASSERT_TRUE (call (c, ctx, "connect_binding", args ({ { "from", axes }, { "from_port", "up" }, { "to", target } })).ok);
    const auto scale = idOf (call (c, ctx, "add_binding_block", args ({ { "type", "Scale" } })));
    ASSERT_TRUE (call (c, ctx, "insert_on_wire", args ({ { "id", scale }, { "from", axes }, { "from_port", "up" }, { "to", target } })).ok);
    ASSERT_TRUE (call (c, ctx, "end_batch", object()).ok);
    EXPECT_LT (pos (stick).y, pos (axes).y);
    EXPECT_LT (pos (axes).y, pos (scale).y);
    EXPECT_LT (pos (scale).y, pos (target).y);
    const auto g = layout::bindingGraph (ctx.bindingModel);
    std::vector<layout::Point> at;
    for (const auto& n : g.nodes)
        at.push_back ({ n.x, n.y });
    EXPECT_EQ (layout::overlaps (g, at, 1.0f), 0);
    ASSERT_TRUE (ctx.bindingModel.getUndoManager().undo());
    EXPECT_EQ (ctx.bindingModel.getTree().getNumChildren(), 0) << "the batch, placement included, is one step";
}

TEST (ControlBindings, ArrangeTheBindings)
{
    FakeContext ctx;
    Controller c;
    ASSERT_TRUE (RigModel::loadFromFile (fixture ("rigs/full_chain.tubarig.json"), ctx.rigModel).wasOk());
    ASSERT_TRUE (BindingModel::loadFromFile (fixture ("bindings/full_chain_demo.tubabind.json"), ctx.bindingModel).wasOk());
    const auto rigStart = ctx.rigModel.toJsonString(), start = ctx.bindingModel.toJsonString();
    // Scramble it first (one undo step), then tidy
    const auto g0 = layout::bindingGraph (ctx.bindingModel);
    std::vector<std::pair<std::string, std::pair<float, float>>> mess;
    for (std::size_t i = 0; i < g0.nodes.size(); ++i)
        mess.push_back ({ g0.nodes[i].id, { static_cast<float> ((i * 137) % 700), static_cast<float> ((i * 61) % 500) } });
    bedits::moveBlocks (ctx.bindingModel, mess);
    const auto messy = ctx.bindingModel.toJsonString();
    const auto r = call (c, ctx, "arrange", args ({ { "which", "bindings" } }));
    ASSERT_TRUE (r.ok) << r.error;
    EXPECT_GT (static_cast<int> (r.result.getProperty ("moved", 0)), 0);
    EXPECT_EQ (ctx.lastReport.canvas, EditCanvas::bindings);
    const auto g = layout::bindingGraph (ctx.bindingModel);
    std::vector<layout::Point> at;
    for (const auto& n : g.nodes)
        at.push_back ({ n.x, n.y });
    EXPECT_EQ (layout::overlaps (g, at, 1.0f), 0);
    for (const auto& e : g.edges)
        EXPECT_GT (at[static_cast<std::size_t> (e.to)].y, at[static_cast<std::size_t> (e.from)].y);
    EXPECT_EQ (ctx.rigModel.toJsonString(), rigStart) << "the Rig untouched";
    ASSERT_TRUE (ctx.bindingModel.getUndoManager().undo());
    EXPECT_EQ (ctx.bindingModel.toJsonString(), messy);
    (void) start;
}

//==============================================================================
// The AI button's "connected": heartbeats from each tubarig-mcp

TEST (Control, ServerTracksConnectedClients)
{
    std::atomic<int> dispatched { 0 };
    Server server ([&] (const yup::String&, const yup::var&)
    {
        ++dispatched;
        return Reply::success (true);
    });
    ASSERT_TRUE (server.start());
    const auto endpoint = server.getEndpoint();
    EXPECT_TRUE (server.getClients().empty());

    // A heartbeat names the client without reaching the tools
    ASSERT_TRUE (call (endpoint, heartbeatTool, object(), 2000, { "abc", "Claude Code" }).ok);
    EXPECT_EQ (dispatched.load(), 0);
    EXPECT_EQ (server.getRequestCount(), 0);
    auto clients = server.getClients();
    ASSERT_EQ (clients.size(), 1u);
    EXPECT_EQ (clients[0], yup::String ("Claude Code"));

    // A tool call counts too; a second process is a second client; no name reads "AI client"
    ASSERT_TRUE (call (endpoint, "status", object(), 2000, { "def", {} }).ok);
    EXPECT_EQ (dispatched.load(), 1);
    clients = server.getClients();
    ASSERT_EQ (clients.size(), 2u);
    EXPECT_TRUE (std::find (clients.begin(), clients.end(), yup::String ("AI client")) != clients.end());

    // A wrong token doesn't count
    Endpoint wrong = endpoint;
    wrong.token = newToken();
    call (wrong, heartbeatTool, object(), 2000, { "ghost", "Intruder" });
    EXPECT_EQ (server.getClients().size(), 2u);

    // Goodbye removes one at once; silence ages the rest out
    ASSERT_TRUE (call (endpoint, goodbyeTool, object(), 2000, { "def", {} }).ok);
    EXPECT_EQ (server.getClients().size(), 1u);
    yup::Thread::sleep (30);
    EXPECT_TRUE (server.getClients (10).empty());
    EXPECT_EQ (server.getClients().size(), 1u);

    // Stopping forgets them
    server.stop();
    EXPECT_TRUE (server.getClients().empty());
}

TEST (Control, McpSessionKeepsTheClientsName)
{
    McpSession session ([] (const yup::String&, const yup::var&) { return Reply::success (true); });
    EXPECT_TRUE (session.getClientName().isEmpty());
    session.handle (R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18","clientInfo":{"name":"claude-code","version":"2.0"}}})");
    EXPECT_EQ (session.getClientName(), yup::String ("claude-code"));
    session.handle (R"({"jsonrpc":"2.0","id":2,"method":"initialize","params":{"clientInfo":{"name":"x","title":"Claude Desktop"}}})");
    EXPECT_EQ (session.getClientName(), yup::String ("Claude Desktop"));  // the title when given

    // The client's id and name travel with each request
    const Request r { "t", "status", object(), "id42", "Claude Desktop" };
    const auto back = decodeRequest (encode (r));
    ASSERT_TRUE (back.has_value());
    EXPECT_EQ (back->client, yup::String ("id42"));
    EXPECT_EQ (back->clientName, yup::String ("Claude Desktop"));
}

TEST (ControlEdits, BlockNamesAndSelection)
{
    FakeContext c;
    const auto id = run (c, "add_block", args ({ { "type", "Delay" } })).getProperty ("id", "").toString();
    auto rig = run (c, "get_rig");
    EXPECT_FALSE (rig.hasProperty ("selected"));
    EXPECT_FALSE (findById (rig["blocks"], "id", id)->hasProperty ("name"));

    RigModel before;
    ASSERT_TRUE (RigModel::fromJsonString (c.rigModel.toJsonString(), before).wasOk());
    const int commits = c.commits;
    EXPECT_EQ (run (c, "set_block_name", args ({ { "id", id }, { "name", "Drum" } })).getProperty ("name", "").toString(), yup::String ("Drum"));
    EXPECT_EQ (c.commits, commits + 1);
    EXPECT_FALSE (c.lastReport.recompile);
    EXPECT_FALSE (handle ("set_block_name", args ({ { "id", "gone" }, { "name", "Drum" } }), c).ok);
    EXPECT_FALSE (handle ("set_block_name", args ({ { "id", id } }), c).ok);
    EXPECT_TRUE (takesTarget ("set_block_name"));

    c.selected = { id.toStdString() };
    rig = run (c, "get_rig");
    EXPECT_EQ (findById (rig["blocks"], "id", id)->getProperty ("name", "").toString(), yup::String ("Drum"));
    ASSERT_EQ (rig["selected"].size(), 1);
    EXPECT_EQ (rig["selected"][0].toString(), id);

    run (c, "add_binding_block", args ({ { "type", "Target" }, { "settings", args ({ { "node", id }, { "param", "feedback" } }) } }));
    const auto bindings = run (c, "get_bindings");
    EXPECT_EQ (bindings["blocks"][0]["summary"].toString(), yup::String ("Drum Delay.feedback"));
    EXPECT_EQ (bindings["blocks"][0]["settings"]["node"].toString(), id);  // still by id

    const auto diff = diffModels (before, c.bindingModel, c.rigModel, c.bindingModel);
    EXPECT_EQ (diff["rig"]["changed"][0]["name"]["to"].toString(), yup::String ("Drum"));
}

//==============================================================================
// The Visuals canvas: the Bindings' tools, on its own blocks

TEST (ControlVisuals, ListsAndDescribesEveryBlock)
{
    FakeContext c;
    std::set<std::string> listed;
    const auto list = run (c, "list_visual_blocks");
    for (const auto& g : *list.getProperty ("groups", yup::var()).getArray())
        for (const auto& b : *g.getProperty ("blocks", yup::var()).getArray())
            listed.insert (b.getProperty ("type", "").toString().toStdString());
    EXPECT_EQ (listed.size(), VisualRegistry::entries().size());
    for (const auto& e : VisualRegistry::entries())
    {
        EXPECT_TRUE (listed.count (e.type)) << e.type;
        const auto* info = bedits::infoForType (e.type);
        const auto d = run (c, "describe_visual_block", args ({ { "type", e.type } }));
        EXPECT_EQ (d.getProperty ("inputs", yup::var()).size(), static_cast<int> (info->inputs.size())) << e.type;
        ASSERT_EQ (d.getProperty ("settings", yup::var()).size(), static_cast<int> (info->settings.size())) << e.type;
        // A row's default must be a row the tools take, in one of the modes given
        for (const auto& s : *d.getProperty ("settings", yup::var()).getArray())
            if (s.getProperty ("kind", "").toString() == "row")
            {
                EXPECT_TRUE (d.hasProperty ("row_format")) << e.type;
                const auto mode = s.getProperty ("default", "").toString().upToFirstOccurrenceOf (" ", false, false);
                bool known = false;
                for (const auto& m : *s.getProperty ("modes", yup::var()).getArray())
                    known = known || m.toString() == mode;
                EXPECT_TRUE (known) << e.type << ": " << mode;
            }
    }
    // Each canvas has its own types
    EXPECT_FALSE (handle ("describe_visual_block", args ({ { "type", "Button" } }), c).ok);
    EXPECT_FALSE (handle ("describe_binding_block", args ({ { "type", "Look" } }), c).ok);
    EXPECT_FALSE (handle ("add_visual_block", args ({ { "type", "Target" } }), c).ok);
    const auto typo = handle ("describe_visual_block", args ({ { "type", "look" } }), c);
    EXPECT_TRUE (typo.error.contains ("\"Look\"")) << typo.error;
}

TEST (ControlVisuals, BuildALookInOneBatch)
{
    FakeContext ctx;
    Controller c;
    ASSERT_TRUE (RigModel::loadFromFile (fixture ("rigs/gain_chain.tubarig.json"), ctx.rigModel).wasOk());
    const auto send = edits::addBlock (ctx.rigModel, "VFX Send", {}, 300, 0);
    const auto rigStart = ctx.rigModel.toJsonString(), bindingsStart = ctx.bindingModel.toJsonString(), start = ctx.visuals.toJsonString();

    ASSERT_TRUE (call (c, ctx, "begin_batch", args ({ { "label", "A look" } })).ok);
    auto r = call (c, ctx, "add_visual_block", args ({ { "type", "FromRig" }, { "settings", args ({ { "node", yup::String (send) } }) } }));
    const auto source = idOf (r);
    EXPECT_FALSE (r.result.hasProperty ("warnings")) << toJsonLine (r.result);
    EXPECT_EQ (ctx.lastReport.canvas, EditCanvas::visuals);
    EXPECT_EQ (ctx.visuals.findBlock (source).getProperty ("node_type").toString(), yup::String ("VFX Send"));
    const auto look = idOf (call (c, ctx, "add_visual_block", args ({ { "type", "Look" }, { "settings", args ({ { "name", "Radius" }, { "width", "song 0.2..0.8" } }) } })));
    const auto bell = idOf (call (c, ctx, "add_visual_block", args ({ { "type", "LedBell" } })));
    ASSERT_TRUE (call (c, ctx, "connect_visual", args ({ { "from", source }, { "to", look }, { "to_port", "drive" } })).ok);
    ASSERT_TRUE (call (c, ctx, "connect_visual", args ({ { "from", look }, { "from_port", "look" }, { "to", bell } })).ok);
    const auto smooth = idOf (call (c, ctx, "add_visual_block", args ({ { "type", "Smooth" } })));
    ASSERT_TRUE (call (c, ctx, "insert_on_visual_wire", args ({ { "id", smooth }, { "from", source }, { "to", look } })).ok);
    EXPECT_TRUE (hasWire (ctx.visuals, source.toStdString(), 0, smooth.toStdString(), 0));
    EXPECT_TRUE (hasWire (ctx.visuals, smooth.toStdString(), 0, look.toStdString(), 0));
    EXPECT_EQ (ctx.error, "");
    const auto built = ctx.visuals.toJsonString();

    r = call (c, ctx, "end_batch", object());
    ASSERT_TRUE (r.ok) << r.error;
    EXPECT_EQ (r.result.getProperty ("visuals", yup::var()).getProperty ("folded", false), yup::var (true)) << toJsonLine (r.result);
    EXPECT_EQ (static_cast<int> (r.result.getProperty ("bindings", yup::var()).getProperty ("steps", -1)), 0);
    EXPECT_EQ (ctx.visuals.toJsonString(), built);
    EXPECT_EQ (ctx.rigModel.toJsonString(), rigStart);
    EXPECT_EQ (ctx.bindingModel.toJsonString(), bindingsStart);

    // Placed from its wires, top to bottom; then a mess, tidied in one undo step
    const auto y = [&ctx] (const yup::String& id) { return static_cast<double> (ctx.visuals.findBlock (id).getProperty (bids::y)); };
    EXPECT_LT (y (source), y (smooth));
    EXPECT_LT (y (smooth), y (look));
    EXPECT_LT (y (look), y (bell));
    yup::Array<yup::var> moves;
    moves.add (args ({ { "id", bell }, { "x", -40 }, { "y", -300 } }));
    ASSERT_TRUE (call (c, ctx, "move_visual_blocks", args ({ { "moves", moves } })).ok);
    EXPECT_FALSE (ctx.lastReport.recompile);
    const auto messy = ctx.visuals.toJsonString();
    r = call (c, ctx, "arrange", args ({ { "which", "visuals" }, { "scope", "touched" } }));
    ASSERT_TRUE (r.ok) << r.error;
    EXPECT_LT (y (look), y (bell));
    EXPECT_EQ (ctx.lastReport.canvas, EditCanvas::visuals);
    ASSERT_TRUE (call (c, ctx, "undo", args ({ { "which", "visuals" } })).ok);
    EXPECT_EQ (ctx.visuals.toJsonString(), messy);
    ASSERT_TRUE (call (c, ctx, "undo", args ({ { "which", "visuals" } })).ok);

    // What get_visuals and status show
    const auto shown = run (ctx, "get_visuals");
    EXPECT_EQ (shown.getProperty ("blocks", yup::var()).size(), 4);
    EXPECT_EQ (shown.getProperty ("wires", yup::var()).size(), 3);
    const auto* l = findById (shown.getProperty ("blocks", yup::var()), "id", look);
    ASSERT_NE (l, nullptr);
    EXPECT_EQ (l->getProperty ("settings", yup::var()).getProperty ("width", "").toString(), yup::String ("song 0.2..0.8"));
    const auto s = run (ctx, "status");
    EXPECT_EQ (static_cast<int> (s.getProperty ("visuals", yup::var()).getProperty ("blocks", 0)), 4);
    EXPECT_FALSE (s.hasProperty ("unresolved_visuals"));
    EXPECT_FALSE (s.hasProperty ("visuals_error"));

    // A wire and a block taken out, then the batch itself: one step
    ASSERT_TRUE (call (c, ctx, "disconnect_visual", args ({ { "from", look }, { "to", bell } })).ok);
    ASSERT_TRUE (call (c, ctx, "delete_visual_blocks", args ({ { "ids", yup::Array<yup::var> { yup::var (smooth) } } })).ok);
    EXPECT_FALSE (ctx.visuals.findBlock (smooth).isValid());
    ASSERT_TRUE (call (c, ctx, "undo", args ({ { "which", "visuals" }, { "steps", 2 } })).ok);
    EXPECT_EQ (ctx.visuals.toJsonString(), built);
    ASSERT_TRUE (call (c, ctx, "undo", args ({ { "which", "visuals" } })).ok);
    EXPECT_EQ (ctx.visuals.toJsonString(), start);
}

TEST (ControlVisuals, RefusalsAndWarnings)
{
    FakeContext ctx;
    Controller c;
    ASSERT_TRUE (RigModel::loadFromFile (fixture ("rigs/gain_chain.tubarig.json"), ctx.rigModel).wasOk());
    const auto scenes = idOf (call (c, ctx, "add_visual_block", args ({ { "type", "Scenes" } })));
    const auto look = idOf (call (c, ctx, "add_visual_block", args ({ { "type", "Look" } })));
    const auto set1 = [&] (const yup::String& id, const char* key, const yup::var& value)
    { return call (c, ctx, "set_visual_settings", args ({ { "id", id }, { "settings", args ({ { key, value } }) } })); };

    // Rows, a slot's looks and lock: refused with what they take, and nothing changes
    const auto before = ctx.visuals.toJsonString();
    for (const char* bad : { "0.5", "fixed 0.2..0.8", "driven 0.5", "random 0..1", "fixed red" })
        EXPECT_FALSE (set1 (look, "width", bad).ok) << bad;
    EXPECT_TRUE (set1 (look, "width", "wobble 1").error.contains ("driven")) << "names the modes";
    EXPECT_FALSE (set1 (look, "pattern", "fixed plaid").ok);
    EXPECT_FALSE (set1 (scenes, "slot_1_looks", "kazoo").ok);
    EXPECT_FALSE (set1 (scenes, "slot_1_looks", "1,7").ok);
    EXPECT_FALSE (set1 (scenes, "slot_1_lock", 7).ok);
    EXPECT_TRUE (set1 (scenes, "draw_again", true).error.contains ("button"));
    EXPECT_EQ (ctx.visuals.toJsonString(), before);
    for (const char* good : { "fixed 0.5", "change 0.1, 0.5*2", "driven 0 > 1", "mod_1 1 > 0" })
        EXPECT_TRUE (set1 (look, "width", good).ok) << good;
    EXPECT_TRUE (set1 (scenes, "slot_1", "Drum").ok);
    EXPECT_TRUE (set1 (scenes, "slot_1_looks", "3, 1").ok);
    EXPECT_EQ (ctx.visuals.findBlock (scenes).getProperty ("slot_1_looks").toString(), yup::String ("1,3"));
    EXPECT_TRUE (set1 (scenes, "slot_1_lock", 3).ok);

    // Sources that aren't there
    auto r = call (c, ctx, "add_visual_block", args ({ { "type", "FromRig" }, { "settings", args ({ { "node", "gain" } }) } }));
    const auto fromRig = idOf (r);
    EXPECT_TRUE (r.result.getProperty ("warnings", yup::var())[0].toString().contains ("VFX Send")) << toJsonLine (r.result);
    ctx.bindingModel.addBlock ("tv", "ToVisuals");
    ctx.bindingModel.set ("tv", "name", "solo");
    r = call (c, ctx, "add_visual_block", args ({ { "type", "FromBindings" }, { "settings", args ({ { "name", "bass" } }) } }));
    const auto fromBindings = idOf (r);
    EXPECT_TRUE (r.result.getProperty ("warnings", yup::var())[0].toString().contains ("\"solo\"")) << toJsonLine (r.result);
    EXPECT_EQ (run (ctx, "status").getProperty ("unresolved_visuals", yup::var()).size(), 2);
    r = set1 (fromBindings, "name", "solo");
    EXPECT_FALSE (r.result.hasProperty ("warnings")) << toJsonLine (r.result);

    // Types: a picture isn't a number; a gate needs an Edge to be a trigger
    EXPECT_FALSE (call (c, ctx, "connect_visual", args ({ { "from", look }, { "to", scenes }, { "to_port", "drive_1" } })).ok);
    r = call (c, ctx, "connect_visual", args ({ { "from", fromBindings }, { "from_port", "gate" }, { "to", scenes }, { "to_port", "show_1" } }));
    EXPECT_TRUE (r.error.contains ("Edge")) << r.error;
    EXPECT_TRUE (call (c, ctx, "connect_visual", args ({ { "from", "nobody" }, { "to", look } })).error.contains ("get_visuals"));

    // What the compiler refuses is in the reply and in status
    ASSERT_TRUE (call (c, ctx, "add_visual_block", args ({ { "type", "LedBell" } })).ok);
    r = call (c, ctx, "add_visual_block", args ({ { "type", "LedBell" } }));
    EXPECT_TRUE (r.result.getProperty ("visuals_error", "").toString().contains ("one LED Bell")) << toJsonLine (r.result);
    EXPECT_TRUE (run (ctx, "status").hasProperty ("visuals_error"));
    ASSERT_TRUE (call (c, ctx, "delete_visual_blocks", args ({ { "ids", yup::Array<yup::var> { yup::var (idOf (r)) } } })).ok);
    EXPECT_FALSE (run (ctx, "status").hasProperty ("visuals_error"));

    // Candidates have no visuals: no target in the schemas, none taken, and no crash without the canvas
    for (const auto& t : tools())
        if (isVisualTool (t.name))
        {
            EXPECT_FALSE (takesTarget (t.name)) << t.name;
            EXPECT_FALSE (yup::String (t.inputSchema).contains ("\"target\"")) << t.name;
        }
    EXPECT_TRUE (isVisualTool ("get_visuals"));
    EXPECT_FALSE (isVisualTool ("get_bindings"));
    EXPECT_FALSE (call (c, ctx, "get_visuals", args ({ { "target", "candidate:x" } })).ok);
    ctx.hasVisuals = false;
    EXPECT_FALSE (call (c, ctx, "get_visuals").ok);
    EXPECT_FALSE (call (c, ctx, "add_visual_block", args ({ { "type", "Look" } })).ok);
    EXPECT_FALSE (call (c, ctx, "arrange", args ({ { "which", "visuals" } })).ok);
    EXPECT_FALSE (call (c, ctx, "undo", args ({ { "which", "visuals" } })).ok);
    ASSERT_TRUE (call (c, ctx, "begin_batch").ok);
    EXPECT_FALSE (call (c, ctx, "end_batch").result.hasProperty ("visuals"));
    (void) fromRig;
}
