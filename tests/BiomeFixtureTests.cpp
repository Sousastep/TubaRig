// SPDX-License-Identifier: GPL-2.0-or-later
#include "engine/graph/RigCompiler.h"
#include "engine/visuals/VisualProgram.h"

#include <gtest/gtest.h>

using namespace tubarig;

namespace
{
yup::String fixture (const char* name)
{
    return yup::File (TUBARIG_FIXTURES_DIR).getChildFile ("biomes").getChildFile (name).loadFileAsString();
}

RigCompiler::Result compileRig (const RigModel& rig)
{
    const auto description = RigDescription::fromModel (rig);
    for (const auto& node : description.nodes)
        for (const auto& file : node.files)
            EXPECT_EQ (file.second.find ("builtin:"), 0u) << node.id;
    RigCompiler::State state;
    return RigCompiler::compile (description, state, 48000.0, 64);
}
} // namespace

TEST (BiomeFixtures, DensePatchesResolveTogether)
{
    RigModel rig;
    BindingModel bindings;
    VisualModel visual;
    const auto r = RigModel::fromJsonString (fixture ("dense_rig.tubarig.json"), rig);
    ASSERT_TRUE (r.wasOk()) << r.getErrorMessage();
    const auto b = BindingModel::fromJsonString (fixture ("dense_bindings.tubabind.json"), bindings);
    ASSERT_TRUE (b.wasOk()) << b.getErrorMessage();
    const auto v = VisualModel::fromJsonString (fixture ("dense_visuals.tubavfx.json"), visual);
    ASSERT_TRUE (v.wasOk()) << v.getErrorMessage();

    const auto audio = compileRig (rig);
    ASSERT_NE (audio.plan, nullptr) << audio.error;
    EXPECT_EQ (audio.warnings, "");
    BindingCompiler::State controls, lights;
    const auto program = BindingCompiler::compile (BindingDescription::fromModel (bindings), controls, *audio.plan);
    ASSERT_NE (program.program, nullptr) << program.error;
    EXPECT_EQ (program.warnings, "");
    EXPECT_TRUE (program.unresolved.empty());
    const auto show = visuals::compile (BindingDescription::fromModel (visual), visual.getSeed(), lights);
    EXPECT_NE (show.program, nullptr) << show.error;
    EXPECT_TRUE (visuals::unresolved (visual, rig, bindings).empty());
}

TEST (BiomeFixtures, EdgeCasesCompile)
{
    RigModel rig;
    const auto loaded = RigModel::fromJsonString (fixture ("edge_cases.tubarig.json"), rig);
    ASSERT_TRUE (loaded.wasOk()) << loaded.getErrorMessage();
    const auto audio = compileRig (rig);
    EXPECT_NE (audio.plan, nullptr) << audio.error;
    EXPECT_EQ (audio.warnings, "");
}
