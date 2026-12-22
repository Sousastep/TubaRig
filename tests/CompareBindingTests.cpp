// SPDX-License-Identifier: GPL-2.0-or-later
// The Compare binding block: two values (or one and a typed number) in, an on/off signal out.

#include "engine/bindings/BindingEdits.h"
#include "engine/bindings/BindingProgram.h"
#include "engine/graph/Engine.h"

#include <gtest/gtest.h>

#include <string>
#include <vector>

using namespace tubarig;

namespace
{
using Settings = std::map<std::string, std::string>;

/** A Compare fed by the right trigger (a) and, if wired, the left one (b). */
struct Compare
{
    explicit Compare (Settings settings, bool wireB = false)
    {
        d.blocks.push_back ({ "rt", "AnalogTrigger", {} });
        d.blocks.back().settings.values = { { "side", "right" } };
        d.blocks.push_back ({ "lt", "AnalogTrigger", {} });
        d.blocks.back().settings.values = { { "side", "left" } };
        d.blocks.push_back ({ "cmp", "Compare", {} });
        d.wires.push_back ({ "rt", "cmp", 0, 0 });
        if (wireB)
            d.wires.push_back ({ "lt", "cmp", 0, 1 });
        set (std::move (settings));
    }

    void set (Settings settings)
    {
        d.blocks.back().settings.values = std::move (settings);
        auto r = BindingCompiler::compile (d, state, plan);
        EXPECT_EQ (r.error, "");
        program = std::move (r.program);
    }

    bool operator() (float a, float b = 0.0f)
    {
        pad.axes[static_cast<std::size_t> (GamepadAxis::rightTrigger)] = a;
        pad.axes[static_cast<std::size_t> (GamepadAxis::leftTrigger)] = b;
        BindingEnvironment env;
        env.samples = 64;
        program->tick (pad, 64.0f / 48000.0f, nullptr, env);
        return program->getOutput ("cmp", 0).on();
    }

    BindingDescription d;
    BindingCompiler::State state;
    RenderPlan plan;
    std::unique_ptr<BindingProgram> program;
    ControllerState pad;
};

struct Truth
{
    const char* op;
    bool below, equal, above;
};
const Truth truths[] = { { ">=", false, true, true },  { ">", false, false, true }, { "==", false, true, false },
                         { "!=", true, false, true },  { "<=", true, true, false }, { "<", true, false, false } };
} // namespace

TEST (CompareBinding, RegisteredInLogic)
{
    const auto* info = bedits::infoForType ("Compare");
    ASSERT_NE (info, nullptr);
    EXPECT_STREQ (info->group, "Logic");
    ASSERT_EQ (info->inputs.size(), 2u);
    EXPECT_EQ (info->inputs[0].type, PortType::value);
    EXPECT_EQ (info->inputs[1].type, PortType::value);
    ASSERT_EQ (info->outputs.size(), 1u);
    EXPECT_EQ (info->outputs[0].type, PortType::gate);

    BindingSettings s;
    s.values["op"] = "=>";
    BlockConfig c;
    EXPECT_NE (BindingRegistry::create ("Compare")->configure (s, c), "");
}

TEST (CompareBinding, EveryOpAgainstTheValueAndAgainstB)
{
    for (const auto& t : truths)
    {
        SCOPED_TRACE (t.op);
        Compare typed ({ { "op", t.op }, { "value", "0.25" } });
        EXPECT_EQ (typed (0.125f), t.below);
        EXPECT_EQ (typed (0.25f), t.equal);
        EXPECT_EQ (typed (0.75f), t.above);
        EXPECT_EQ (typed (0.125f), t.below);

        // Wired, b wins over the typed value
        Compare wired ({ { "op", t.op }, { "value", "0.9" } }, true);
        EXPECT_EQ (wired (0.5f, 0.75f), t.below);
        EXPECT_EQ (wired (0.5f, 0.5f), t.equal);
        EXPECT_EQ (wired (0.5f, 0.25f), t.above);
    }
}

TEST (CompareBinding, DefaultsToAtLeastOneHalf)
{
    Compare c ({});
    EXPECT_FALSE (c (0.49f));
    EXPECT_TRUE (c (0.5f));
    EXPECT_FALSE (c (0.49f));
}

TEST (CompareBinding, HysteresisHoldsItOnUntilWellPast)
{
    for (const char* op : { ">=", ">" })
    {
        SCOPED_TRACE (op);
        Compare c ({ { "op", op }, { "value", "0.5" }, { "hysteresis", "0.125" } });
        EXPECT_FALSE (c (0.45f));  // coming up it still takes the full value
        EXPECT_TRUE (c (0.55f));
        EXPECT_TRUE (c (0.45f));
        EXPECT_FALSE (c (0.3f));
        EXPECT_FALSE (c (0.45f));
    }
    for (const char* op : { "<=", "<" })
    {
        SCOPED_TRACE (op);
        Compare c ({ { "op", op }, { "value", "0.5" }, { "hysteresis", "0.125" } });
        EXPECT_FALSE (c (0.55f));
        EXPECT_TRUE (c (0.45f));
        EXPECT_TRUE (c (0.55f));
        EXPECT_FALSE (c (0.7f));
        EXPECT_FALSE (c (0.55f));
    }

    // A new op starts afresh; the same op keeps its state over a recompile
    Compare c ({ { "op", ">=" }, { "hysteresis", "0.125" } });
    EXPECT_TRUE (c (0.55f));
    c.set ({ { "op", ">=" }, { "hysteresis", "0.125" } });
    EXPECT_TRUE (c (0.45f));
    c.set ({ { "op", ">" }, { "hysteresis", "0.125" } });
    EXPECT_FALSE (c (0.45f));
}

TEST (CompareBinding, ToleranceIsHowCloseCountsAsEqual)
{
    Compare eq ({ { "op", "==" }, { "value", "0.5" }, { "tolerance", "0.1" } });
    EXPECT_TRUE (eq (0.45f));
    EXPECT_TRUE (eq (0.55f));
    EXPECT_FALSE (eq (0.35f));
    Compare ne ({ { "op", "!=" }, { "value", "0.5" }, { "tolerance", "0.1" } });
    EXPECT_FALSE (ne (0.45f));
    EXPECT_TRUE (ne (0.65f));

    // The default only absorbs rounding
    Compare plain ({ { "op", "==" }, { "value", "0.3" } });
    EXPECT_TRUE (plain (0.1f + 0.2f));
    EXPECT_FALSE (plain (0.301f));
}
