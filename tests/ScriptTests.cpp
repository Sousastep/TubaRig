// SPDX-License-Identifier: GPL-2.0-or-later
// The Script block (YDSP). What compiles sources is only there on the Mac.
#include "engine/core/ScriptHost.h"
#include "engine/graph/BoundParams.h"
#include "engine/graph/Engine.h"
#include "engine/graph/LayoutModels.h"
#include "engine/graph/RigEdits.h"

#include <yup_core/yup_core.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

#if TUBARIG_RUNS_SCRIPTS
 #include "scripting/YdspHost.h"
#endif

using namespace tubarig;

namespace
{
/** A processor `P` with this in it, all its endpoints exposed. */
std::string wrap (const std::string& endpoints, const std::string& body, const std::string& exposed)
{
    return "declare name \"Test\";\nprocessor P {\n" + endpoints + "\n" + body + "\n}\ngraph G { node fx = P;\n" + exposed + "\n}\n";
}

const std::string gainScript = wrap ("input stream in; output stream out; input parameter float amount = 0.5 [[ name: \"Amount\", min: 0.0, max: 2.0 ]];",
                                     "process { out = in * amount; }", "input fx.in; output fx.out; input fx.amount;");

std::vector<float> sine (std::size_t n, float amp, double hz = 110.0, double rate = 48000.0)
{
    std::vector<float> v (n);
    for (std::size_t i = 0; i < n; ++i)
        v[i] = amp * static_cast<float> (std::sin (6.283185307179586 * hz * static_cast<double> (i) / rate));
    return v;
}

float peakOf (const std::vector<float>& v)
{
    float p = 0.0f;
    for (const float x : v)
        p = std::max (p, std::isfinite (x) ? std::abs (x) : 1.0e9f);
    return p;
}

RigDescription scriptRig (const std::string& source, std::vector<std::pair<std::string, float>> params = {})
{
    RigDescription d;
    RigDescription::Node in, script, out;
    in.id = "in";
    in.type = "Input";
    script.id = "s";
    script.type = "Script";
    script.script = source;
    script.params = std::move (params);
    out.id = "out";
    out.type = "Output";
    d.nodes = { in, script, out };
    d.cords = { { "in", "s" }, { "s", "out" } };
    return d;
}
} // namespace

TEST (Script, ItsNameIsReadWithoutACompiler)
{
    EXPECT_EQ (scripts::declared ("// declare name \"no\";\n/* declare name \"nor this\"; */ declare name \"A \\\"b\\\"\";", "name"), "A \"b\"");
    EXPECT_EQ (scripts::declared ("declare author \"x\"; processor name {}", "name"), "");
    RigModel m;
    const auto id = edits::addBlock (m, "Script", {}, 0, 0);
    EXPECT_EQ (layout::rigLabel (m.findNode (yup::String (id))), "Script");
    EXPECT_TRUE (edits::setScript (m, id, gainScript));
    EXPECT_EQ (layout::rigLabel (m.findNode (yup::String (id))), "Script Test");
}

TEST (Script, WithoutACompilerTheSoundPasses)
{
    ASSERT_EQ (ScriptHost::current(), nullptr);
    Engine e;
    e.prepare (48000.0, 64);
    ASSERT_EQ (e.setRigNow (scriptRig (gainScript, { { "amount", 0.25f } })), "");
    std::vector<float> in = sine (64, 0.25f, 750.0), left (64), right (64);  // one period per block
    const float* ins[] = { in.data() };
    float* outs[] = { left.data(), right.data() };
    for (int b = 0; b < 100; ++b)
        e.process (ins, 1, outs, 2, 64);
    EXPECT_NEAR (peakOf (left), 0.25f, 2.0e-3f);
    ASSERT_EQ (e.getPluginProblems().size(), 1u);
    EXPECT_EQ (e.getPluginProblems()[0], "Script block s (Test): no scripts run here");
    ASSERT_EQ (e.setRigNow (scriptRig ("")), "");
    EXPECT_TRUE (e.getPluginProblems().empty());  // none written yet

    // Its values stay in the rig, whatever they are
    RigModel m;
    const auto id = edits::addBlock (m, "Script", {}, 0, 0);
    edits::setScript (m, id, gainScript);
    edits::setParam (m, id, "amount", 0.25f);
    edits::setScript (m, id, gainScript + "\n");
    RigModel again;
    ASSERT_TRUE (RigModel::fromJsonString (m.toJsonString(), again).wasOk());
    EXPECT_EQ (edits::script (again, id), gainScript + "\n");
    EXPECT_NE (again.toJsonString().indexOf ("amount"), -1);
}

#if TUBARIG_RUNS_SCRIPTS

namespace
{
/** The compiler, for one test. */
struct Compiler
{
    Compiler() { ScriptHost::setCurrent (&host); }
    ~Compiler() { ScriptHost::setCurrent (nullptr); }
    YdspHost host;
};

/** Runs a script alone: `source` says each input's sample. */
struct Runner
{
    Runner (ScriptHost& host, const std::string& text, double rate = 48000.0, int maxBlock = 64)
        : info (host.describe (text))
        , instance (host.make (text))
        , sampleRate (rate)
    {
        for (const auto& p : info->params)
            values.push_back (p.def);
        values.push_back (0.0f);
        ok = instance != nullptr && instance->prepare (rate, maxBlock, values.data());
        analysis.pitchHz = 110.0f;
        analysis.envelope = 0.4f;
        tempo.beatsPerSample = tempo.bpm / (60.0 * rate);
    }

    void run (const std::vector<float>& left, const std::vector<float>& right, int n, const std::vector<float>* key = nullptr, const std::vector<float>* mod = nullptr)
    {
        out[0].assign (left.size(), 0.0f);
        out[1] = out[0];
        for (std::size_t i = 0; i < left.size(); i += static_cast<std::size_t> (n))
        {
            ScriptIO io;
            io.in[0] = left.data() + i;
            io.in[1] = right.data() + i;
            io.out[0] = out[0].data() + i;
            io.out[1] = out[1].data() + i;
            if (key != nullptr)
                io.sidechain[0] = io.sidechain[1] = key->data() + i;
            io.mod = mod != nullptr ? mod->data() + i : nullptr;
            io.values = values.data();
            io.analysis = &analysis;
            io.tempo = &tempo;
            io.numSamples = static_cast<int> (std::min (left.size() - i, static_cast<std::size_t> (n)));
            instance->process (io);
        }
    }

    std::shared_ptr<const ScriptInfo> info;
    std::unique_ptr<ScriptInstance> instance;
    double sampleRate;
    std::vector<float> values, out[2];
    AnalysisContext analysis;
    TempoContext tempo;
    bool ok = false;
};

std::vector<yup::File> examples()
{
    std::vector<yup::File> files;
    for (const auto& f : yup::File (TUBARIG_FACTORY_DIR).getSiblingFile ("scripts").findChildFiles (yup::File::findFiles, false, "*.ydsp"))
        files.push_back (f);
    return files;
}
} // namespace

TEST (Script, SaysWhereItIsWrong)
{
    YdspHost host;
    const auto info = host.describe ("processor P {\n    input stream in; output stream out;\n    process { out = in * wrong; }\n}\ngraph G { node fx = P; input fx.in; output fx.out; }");
    EXPECT_FALSE (info->ok);
    ASSERT_FALSE (info->problems.empty());
    EXPECT_EQ (info->problems[0].line, 3);
    EXPECT_NE (info->firstError().find ("line 3"), std::string::npos) << info->firstError();
    EXPECT_EQ (host.make ("nonsense"), nullptr);
    EXPECT_FALSE (host.describe ("")->ok);
}

TEST (Script, RefusesWhatABlockCantRun)
{
    YdspHost host;
    const auto why = [&host] (const std::string& source) { return host.describe (source)->firstError(); };
    EXPECT_NE (why (wrap ("input stream a, b, c; output stream out;", "process { out = a + b + c; }", "input fx.a; input fx.b; input fx.c; output fx.out;")).find ("sound inputs"), std::string::npos);
    EXPECT_NE (why (wrap ("input stream in; output stream a, b, c;", "process { a = in; b = in; c = in; }", "input fx.in; output fx.a; output fx.b; output fx.c;")).find ("one output"), std::string::npos);
    EXPECT_NE (why (wrap ("input stream in; output stream out; input parameter float bypass = 0.0 [[ min: 0.0, max: 1.0 ]];", "process { out = in * bypass; }",
                          "input fx.in; output fx.out; input fx.bypass;")).find ("bypass"), std::string::npos);
    // Files on this Mac aren't in the rig: only the standard library
    EXPECT_NE (why ("import Other as o;\n" + gainScript), "");
    EXPECT_EQ (why ("import std.math.Units as u;\n" + gainScript), "");
}

TEST (Script, ParamsTakeTheirPlace)
{
    YdspHost host;
    const auto info = host.describe (wrap ("input stream in; output stream out;"
                                           "input parameter float hz = 500.0 [[ name: \"Cutoff\", min: 20.0, max: 8000.0, unit: \"Hz\" ]];"
                                           "input parameter float db = -6.0 [[ name: \"Level\", min: -40.0, max: 6.0, unit: \"dB\" ]];"
                                           "input parameter float mode = 1.0 [[ name: \"Mode\", min: 0.0, max: 2.0, values: { \"A\", \"B\", \"C\" } ]];"
                                           "input parameter int count = 3 [[ name: \"Count\", min: 1, max: 8 ]];",
                                           "process { out = in * (hz + db + mode + float (count)); }",
                                           "input fx.in; output fx.out; input fx.hz; input fx.db; input fx.mode; input fx.count;"));
    ASSERT_TRUE (info->ok) << info->firstError();
    ASSERT_EQ (info->params.size(), 4u);
    EXPECT_EQ (info->params[0].taper, Taper::logarithmic);
    EXPECT_STREQ (info->params[0].name, "Cutoff");
    EXPECT_FLOAT_EQ (info->params[0].def, 500.0f);
    EXPECT_EQ (info->params[1].taper, Taper::decibels);
    EXPECT_STREQ (info->params[2].choices, "A|B|C");
    EXPECT_EQ (info->params[3].taper, Taper::integer);
}

TEST (Script, InputsHearWhatTheyAreCalled)
{
    YdspHost host;
    Runner r (host, wrap ("input stream inL, inR, sidechain, mod, pitch, env; output stream outL, outR; input parameter float which = 0.0 [[ min: 0.0, max: 1.0, step: 1.0 ]];",
                          "process { outL = select (which < 0.5, inL, sidechain); outR = select (which < 0.5, mod, select (inR > 0.0, pitch * 0.001, env)); }",
                          "input fx.inL; input fx.inR; input fx.sidechain; input fx.mod; input fx.pitch; input fx.env; output fx.outL; output fx.outR; input fx.which;"));
    ASSERT_TRUE (r.ok) << r.info->firstError();
    EXPECT_TRUE (r.info->usesSidechain && r.info->usesMod && r.info->usesPitch && r.info->usesEnv);
    const std::vector<float> left (256, 0.1f), right (256, 0.2f), minus (256, -0.2f), key (256, 0.3f), mod (256, 0.4f);
    r.run (left, right, 64, &key, &mod);
    EXPECT_FLOAT_EQ (r.out[0][200], 0.1f);
    EXPECT_FLOAT_EQ (r.out[1][200], 0.4f);
    r.run (left, right, 64);  // unwired: silence
    EXPECT_FLOAT_EQ (r.out[1][200], 0.0f);
    r.values[0] = 1.0f;
    r.run (left, right, 64, &key, &mod);
    EXPECT_FLOAT_EQ (r.out[0][200], 0.3f);
    EXPECT_FLOAT_EQ (r.out[1][200], 0.11f);
    r.run (left, minus, 64, &key, &mod);
    EXPECT_FLOAT_EQ (r.out[1][200], 0.4f);
}

TEST (Script, OneChannelRunsTwice)
{
    YdspHost host;
    Runner r (host, wrap ("input stream in; output stream out; state float kept;", "process { kept = kept + in; out = kept * 0.001; }", "input fx.in; output fx.out;"));
    ASSERT_TRUE (r.ok);
    r.run (std::vector<float> (100, 1.0f), std::vector<float> (100, 2.0f), 32);
    EXPECT_NEAR (r.out[0][99], 0.1f, 1.0e-5f);
    EXPECT_NEAR (r.out[1][99], 0.2f, 1.0e-5f);
}

TEST (Script, AParamMovesSmoothly)
{
    YdspHost host;
    Runner r (host, gainScript, 48000.0, 480);
    ASSERT_TRUE (r.ok);
    const std::vector<float> one (4800, 1.0f);
    r.run (one, one, 480);
    EXPECT_FLOAT_EQ (r.out[0][4799], 0.5f);
    r.values[0] = 1.5f;
    r.run (one, one, 480);
    float step = 0.0f;
    for (std::size_t i = 1; i < one.size(); ++i)
        step = std::max (step, std::abs (r.out[0][i] - r.out[0][i - 1]));
    EXPECT_LT (step, 0.01f);
    EXPECT_FLOAT_EQ (r.out[0][4799], 1.5f);
}

TEST (Script, NothingWildGetsOut)
{
    YdspHost host;
    // Far too loud: held at +6 dBFS
    Runner loud (host, wrap ("input stream in; output stream out;", "process { out = in * 1000.0; }", "input fx.in; output fx.out;"));
    ASSERT_TRUE (loud.ok);
    const auto tone = sine (9600, 0.5f);
    loud.run (tone, tone, 64);
    EXPECT_LE (peakOf (loud.out[0]), 2.001f);

    // No number: silence, then it starts afresh
    const auto source = wrap ("input stream in; output stream out; state float z;", "process { z = z + 0.000000001 / (in - 0.25); out = in + z; }", "input fx.in; output fx.out;");
    Runner broken (host, source);
    ASSERT_TRUE (broken.ok);
    std::vector<float> in (48000, 0.5f);
    in[1000] = 0.25f;
    broken.run (in, in, 64);
    EXPECT_LE (peakOf (broken.out[0]), 0.51f);
    EXPECT_FLOAT_EQ (broken.out[0][3000], 0.0f);
    EXPECT_NEAR (broken.out[0][47999], 0.5f, 1.0e-3f);
    EXPECT_TRUE (broken.instance->hasBroken());
}

TEST (Script, TryingOutFindsTheUnfit)
{
    YdspHost host;
    float load = -1.0f;
    EXPECT_EQ (host.tryOut (gainScript, &load), "");
    EXPECT_GE (load, 0.0f);
    EXPECT_LT (load, 0.2f);
    EXPECT_NE (host.tryOut (wrap ("input stream in; output stream out;", "process { out = log (in - 10.0); }", "input fx.in; output fx.out;")).find ("no number"), std::string::npos);
    EXPECT_NE (host.tryOut ("nonsense"), "");
}

TEST (Script, ExamplesRunAtEveryRateAndBlockSize)
{
    const auto files = examples();
    ASSERT_GE (files.size(), 6u);
    for (const auto& f : files)
    {
        SCOPED_TRACE (f.getFileName().toStdString());
        YdspHost host;
        const auto source = f.loadFileAsString().toStdString();
        const auto info = host.describe (source);
        ASSERT_TRUE (info->ok) << info->firstError();
        EXPECT_TRUE (info->problems.empty()) << info->problems[0].toString();  // no warnings either
        EXPECT_EQ (info->name, f.getFileNameWithoutExtension().toStdString());
        EXPECT_FALSE (info->description.empty());
        EXPECT_EQ (host.tryOut (source), "");
        for (const double rate : { 44100.0, 48000.0, 96000.0 })
            for (const int n : { 1, 37, 64, 2048 })
            {
                Runner r (host, source, rate, n);
                ASSERT_TRUE (r.ok);
                const auto tone = sine (static_cast<std::size_t> (n == 1 ? 2000 : 24000), 0.4f, 110.0, rate);
                r.run (tone, tone, n, &tone);
                EXPECT_LE (peakOf (r.out[0]), 1.5f) << rate << " " << n;
                EXPECT_GT (peakOf (r.out[0]), 0.01f) << rate << " " << n;
                EXPECT_FALSE (r.instance->hasBroken());
            }
    }
}

TEST (Script, RunsInTheRig)
{
    Compiler compiler;
    Engine e;
    e.prepare (48000.0, 64);
    // 750 Hz: one period per block
    std::vector<float> in = sine (64, 0.25f, 750.0), left (64), right (64);
    const float* ins[] = { in.data() };
    float* outs[] = { left.data(), right.data() };
    const auto settle = [&]
    {
        for (int b = 0; b < 400; ++b)
            e.process (ins, 1, outs, 2, 64);
        return peakOf (left);
    };
    ASSERT_EQ (e.setRigNow (scriptRig (gainScript)), "");
    EXPECT_NEAR (settle(), 0.125f, 2.0e-3f);
    EXPECT_TRUE (e.getPluginProblems().empty());
    // A value keeps the running script, another text swaps it
    const auto* node = e.getNodes()[1].node.get();
    ASSERT_EQ (e.setRigNow (scriptRig (gainScript, { { "amount", 1.0f } })), "");
    EXPECT_EQ (e.getNodes()[1].node.get(), node);
    EXPECT_NEAR (settle(), 0.25f, 2.0e-3f);
    auto twice = gainScript;
    twice.replace (twice.find ("in * amount"), 11, "in * amount * 2.0");
    ASSERT_EQ (e.setRigNow (scriptRig (twice, { { "amount", 1.0f } })), "");
    EXPECT_NE (e.getNodes()[1].node.get(), node);
    EXPECT_NEAR (settle(), 0.5f, 2.0e-3f);
    // One that doesn't compile lets the sound through, and is named
    ASSERT_EQ (e.setRigNow (scriptRig ("graph")), "");
    EXPECT_NEAR (settle(), 0.25f, 2.0e-3f);
    EXPECT_EQ (e.getPluginProblems().size(), 1u);
}

TEST (Script, ATargetNeverMovesAnotherScript)
{
    Compiler compiler;
    RigModel m;
    const auto a = edits::addBlock (m, "Script", {}, 0, 0), b = edits::addBlock (m, "Script", {}, 0, 100);
    edits::setScript (m, b, gainScript);
    BindingModel bindings;
    const auto target = [&] (const std::string& id, const std::string& node)
    { return R"({"type":"Block","properties":{"id":")" + id + R"(","type":"Target","node":")" + node + R"(","param":"amount","node_type":"Script"},"children":[]})"; };
    ASSERT_TRUE (BindingModel::fromJsonString (yup::String (R"({"schemaVersion":4,"bindings":{"type":"Bindings","properties":{},"children":[)" + target ("x", a) + "," + target ("y", b) + "]}}"), bindings).wasOk());
    const auto bound = boundParamsOf (m, bindings);
    ASSERT_EQ (bound.size(), 1u);  // a has no such param
    EXPECT_EQ (bound[0].node, b);
}

TEST (Script, ChangingItIsOneUndoStepAndDropsWhatIsGone)
{
    Compiler compiler;
    RigModel m;
    const auto id = edits::addBlock (m, "Script", {}, 0, 0);
    const auto has = [&] (const char* param)
    {
        const auto params = edits::paramsOf (m, id);
        return std::any_of (params.begin(), params.end(), [param] (const ParamSpec& p) { return std::strcmp (p.id, param) == 0; });
    };
    EXPECT_FALSE (has ("amount"));
    EXPECT_TRUE (has ("bypass"));
    EXPECT_TRUE (edits::setScript (m, id, gainScript));
    EXPECT_FALSE (edits::setScript (m, id, gainScript));
    EXPECT_TRUE (has ("amount"));
    edits::setParam (m, id, "amount", 1.5f);
    edits::setParam (m, id, "trim_out", -3.0f);
    auto other = gainScript;
    for (auto at = other.find ("amount"); at != std::string::npos; at = other.find ("amount", at))
        other.replace (at, 6, "volume");
    EXPECT_TRUE (edits::setScript (m, id, other));
    EXPECT_EQ (m.toJsonString().indexOf ("amount"), -1);
    EXPECT_NE (m.toJsonString().indexOf ("trim_out"), -1);
    m.getUndoManager().undo();
    EXPECT_EQ (edits::script (m, id), gainScript);
    EXPECT_NE (m.toJsonString().indexOf ("1.5"), -1);
}

#endif
