// SPDX-License-Identifier: GPL-2.0-or-later
// 14c (PLAN_VFX): the bell's preview, compared with the firmware, and what the Visuals canvas needs.
#include "engine/bindings/BindingEdits.h"
#include "engine/graph/Engine.h"
#include "engine/graph/LayoutModels.h"
#include "engine/graph/RigEdits.h"
#include "engine/visuals/BellRenderer.h"
#include "engine/visuals/Visuals.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>

using namespace tubarig;

namespace
{
/** The spiral place of each LED in wiring order (SousaVFX/coordinate_maps.h); 0 = not on the bell. */
constexpr int swapindex[208] = {
    192, 171, 150, 129, 108, 87, 66, 45, 32, 53, 74, 95, 116, 137, 158, 179, 200, 187, 166, 145, 124, 103, 82, 61, 40, 0,
    189, 168, 147, 126, 105, 84, 63, 42, 29, 37, 58, 79, 100, 121, 142, 163, 184, 197, 176, 155, 134, 113, 92, 71, 50, 0,
    186, 165, 144, 123, 102, 81, 60, 39, 26, 34, 55, 76, 97, 118, 139, 160, 181, 194, 173, 152, 131, 110, 89, 68, 47, 0,
    190, 169, 148, 127, 106, 85, 64, 43, 35, 56, 77, 98, 119, 140, 161, 182, 195, 174, 153, 132, 111, 90, 69, 48, 27, 0,
    180, 159, 138, 117, 96, 75, 54, 33, 20, 15, 7, 2, 3, 11, 24, 19, 14, 22, 17, 25, 12, 4, 1, 6, 9, 0,
    193, 172, 151, 130, 109, 88, 67, 46, 38, 59, 80, 101, 122, 143, 164, 185, 198, 177, 156, 135, 114, 93, 72, 51, 30, 0,
    191, 170, 149, 128, 107, 86, 65, 44, 23, 10, 5, 8, 16, 29, 21, 13, 18, 31, 52, 73, 94, 115, 136, 157, 178, 199,
    188, 167, 146, 125, 104, 83, 62, 41, 28, 49, 70, 91, 112, 133, 154, 175, 196, 183, 162, 141, 120, 99, 78, 57, 36, 0
};
} // namespace

TEST (BellRenderer, DrawsWhatTheFirmwareDraws)
{
    // Made by scripts/bell-reference.cpp from the firmware's own headers: a line "frames byte0 .. byte19"
    // and the 208 LEDs after that many frames, in wiring order; each goes on from the one before
    std::ifstream file (TUBARIG_FIXTURES_DIR "/bell/firmware-frames.txt");
    ASSERT_TRUE (file.is_open());
    BellRenderer renderer;
    renderer.advance ({ 80, 255, 3, 0, 127, 127, 0, 255, 255, 127, 0, 0, 0, 0, 255, 230, 50, 240, 0, 0 }, 0.0f);  // as it boots
    std::string settings, pixels;
    int cases = 0, lit = 0;
    while (std::getline (file, settings) && std::getline (file, pixels))
    {
        std::istringstream in (settings);
        int frames = 0;
        in >> frames;
        BellBytes bytes {};
        for (auto& b : bytes)
        {
            int v = 0;
            in >> v;
            b = static_cast<std::uint8_t> (v);
        }
        for (int i = 0; i < frames; ++i)
            renderer.advance (bytes, 3846 * 1e-6f);
        int wrong = 0;
        for (std::size_t i = 0; i < 208; ++i)
        {
            if (swapindex[i] == 0)
                continue;
            const auto c = std::stoul (pixels.substr (i * 6, 6), nullptr, 16);
            const auto p = renderer.getPixels()[static_cast<std::size_t> (swapindex[i] - 1)];
            wrong += c != (static_cast<unsigned long> (p.r) << 16 | static_cast<unsigned long> (p.g) << 8 | p.b) ? 1 : 0;
            lit += c != 0 ? 1 : 0;
        }
        // One LED may fall just on the other side of an edge where a computer rounds differently
        EXPECT_LE (wrong, 1) << settings;
        ++cases;
    }
    EXPECT_EQ (cases, 52);
    EXPECT_GT (lit, 2000);
}

TEST (BellRenderer, RotationAndGradientDontFight)
{
    // Both turning at the same speed: with the divisions pattern the colors stand still on the arms. Whole steps
    // alone (as before the low bytes) made LEDs go up and down
    const auto unrest = [] (bool low, float gradientSpeed)
    {
        BellRenderer renderer;
        BellState s;
        s.divisions = 5.0f;
        s.fadeIn = s.fadeOut = 0.0f;
        s.width = 0.8f;
        s.hueSpan = 0.6f;
        std::vector<int> before (200, -1), trend (200, 0);
        int turns = 0;
        for (int i = 0; i < 520; ++i)
        {
            s.rotation = static_cast<float> (i) * 0.25f / 260.0f;
            s.gradient = gradientSpeed * s.rotation;
            auto bytes = encodeBell (s, 0.66f, BellMask::angle);
            if (! low)
                bytes[18] = bytes[19] = 0;
            renderer.advance (bytes, 1.0f / 260.0f);
            for (std::size_t k = 0; k < before.size(); ++k)
            {
                const int now = renderer.getPixels()[k].r, way = before[k] < 0 || now == before[k] ? 0 : now > before[k] ? 1 : -1;
                turns += way != 0 && trend[k] == -way ? 1 : 0;
                trend[k] = way != 0 ? way : trend[k];
                before[k] = now;
            }
        }
        return turns;
    };
    // Over half a turn of an arm each LED turns up and down once or twice, as it should
    EXPECT_LT (unrest (true, 1.0f), 500);
    EXPECT_LT (unrest (true, 1.7f), unrest (false, 1.7f) / 2);
}

TEST (BellRenderer, SpokesAreStripsFromTheCenterOut)
{
    BellRenderer renderer (BellLayout::spokes (8, 20));
    const auto& leds = renderer.getLayout().leds;
    ASSERT_EQ (leds.size(), 160u);
    EXPECT_NEAR (leds[0].x, 0.0f, 1e-3f);
    EXPECT_GT (leds[19].y, leds[0].y);  // the first strip points up
    for (const auto& l : leds)
        EXPECT_LE (l.x * l.x + l.y * l.y, 1.001f);

    // 8 straight divisions light every strip alike; half the radius lights the inner half
    BellState s;
    s.divisions = 8.0f;
    s.radius = 0.5f;
    s.pattern = 1;
    s.rotation = 0.25f;  // the strips in the middle of the lit part, not on its edge
    renderer.advance (encodeBell (s, 1.0f, BellMask::angle), 0.0f);
    const auto& p = renderer.getPixels();
    for (std::size_t i = 0; i < p.size(); ++i)
        EXPECT_EQ (p[i], p[i % 20]) << i;
    EXPECT_NE (p[2], BellRenderer::Rgb {});
    EXPECT_EQ (p[19], BellRenderer::Rgb {});

    // Odd sizes don't break it
    EXPECT_EQ (BellLayout::spokes (0, 0).leds.size(), 2u);
}

TEST (VisualsCanvas, IsEditedLikeTheBindings)
{
    VisualModel m;
    const auto look = bedits::addBlock (m, "ManualLook", 0, 100), bell = bedits::addBlock (m, "LedBell", 0, 200), send = bedits::addBlock (m, "FromRig", 0, 0);
    ASSERT_FALSE (look.empty());
    ASSERT_FALSE (bell.empty());
    ASSERT_FALSE (send.empty());
    EXPECT_TRUE (bedits::connect (m, look, 0, bell, 0));
    EXPECT_TRUE (bedits::connect (m, send, 0, look, 1));
    EXPECT_FALSE (bedits::canWire (m, send, 0, bell, 0)) << "a value isn't a look";
    EXPECT_FALSE (bedits::canWire (m, look, 0, look, 0));

    // A Scale goes into the value's wire, not into the look's
    const auto scale = bedits::addBlock (m, "Scale", 0, 50);
    EXPECT_FALSE (bedits::canInsertOnCord (m, scale, 0));
    EXPECT_TRUE (bedits::insertOnCord (m, scale, 1));
    EXPECT_EQ (bedits::wires (m).size(), 3u);
    ASSERT_TRUE (m.getUndoManager().undo());
    EXPECT_EQ (bedits::wires (m).size(), 2u);

    EXPECT_FALSE (layout::tidyBindings (m, {}).empty());
    EXPECT_TRUE (m.validate().wasOk());
}

TEST (VisualsCanvas, BlocksThatReadNothingAreRed)
{
    RigModel rig;
    BindingModel bindings;
    VisualModel m;
    const auto send = edits::addBlock (rig, "VFX Send", {}, 0, 0), gain = edits::addBlock (rig, "Gain", {}, 0, 50);
    bindings.addBlock ("t", "ToVisuals");
    bindings.set ("t", "name", "solo");
    bindings.addBlock ("t2", "ToVisuals");
    EXPECT_EQ (visuals::toVisualsNames (bindings), std::vector<std::string> { "solo" });

    m.addBlock ("rig", "FromRig");
    m.addBlock ("bindings", "FromBindings");
    m.addBlock ("loop", "LooperState");
    m.addBlock ("scale", "Scale");
    using Ids = std::vector<std::string>;
    EXPECT_EQ (visuals::unresolved (m, rig, bindings), (Ids { "rig", "bindings", "loop" }));

    m.set ("rig", "node", yup::String (send));
    m.set ("bindings", "name", "solo");
    EXPECT_EQ (visuals::unresolved (m, rig, bindings), Ids { "loop" });
    m.set ("rig", "node", yup::String (gain));
    EXPECT_EQ (visuals::unresolved (m, rig, bindings), (Ids { "rig", "loop" })) << "not a VFX Send";
    m.set ("rig", "node", "gone");
    m.set ("rig", "node_type", "VFX Send");
    EXPECT_EQ (visuals::unresolved (m, rig, bindings), Ids { "loop" }) << "the first of its type, as the engine finds it";
    edits::deleteBlocks (rig, { send });
    EXPECT_EQ (visuals::unresolved (m, rig, bindings), (Ids { "rig", "loop" }));
}

TEST (VisualsCanvas, ToVisualsAndFromBindingsFindEachOtherByName)
{
    BindingModel bindings;
    VisualModel m;
    bindings.addBlock ("t", "ToVisuals");
    bindings.set ("t", "name", "solo");
    bindings.addBlock ("t2", "ToVisuals");
    m.addBlock ("a", "FromBindings");
    m.set ("a", "name", "solo");
    m.addBlock ("b", "FromBindings");
    m.set ("b", "name", "solo");
    m.addBlock ("c", "FromBindings");
    m.set ("c", "name", "drop");

    EXPECT_EQ (visuals::pairedType ("ToVisuals"), "FromBindings");
    EXPECT_EQ (visuals::pairedType ("FromBindings"), "ToVisuals");
    EXPECT_EQ (visuals::pairedType ("Scale"), "");
    using Ids = std::vector<std::string>;
    EXPECT_EQ (visuals::blocksNamed (m, "FromBindings", "solo"), (Ids { "a", "b" }));
    EXPECT_EQ (visuals::blocksNamed (bindings, "ToVisuals", "solo"), Ids { "t" });
    EXPECT_TRUE (visuals::blocksNamed (bindings, "ToVisuals", "drop").empty());
}

TEST (VisualsCanvas, AVfxSendFindsTheFromRigsThatReadIt)
{
    RigModel rig;
    VisualModel m;
    const auto gain = edits::addBlock (rig, "Gain", {}, 0, 0);
    const auto first = edits::addBlock (rig, "VFX Send", {}, 0, 50), second = edits::addBlock (rig, "VFX Send", {}, 0, 100);
    for (const char* id : { "a", "b", "c", "unset" })
        m.addBlock (id, "FromRig");
    m.addBlock ("loop", "LooperState");
    m.set ("a", "node", yup::String (first));
    m.set ("b", "node", yup::String (second));
    m.set ("c", "node", yup::String (second));
    m.set ("loop", "node", yup::String (second));

    using Ids = std::vector<std::string>;
    EXPECT_EQ (visuals::fromRigReading (m, rig, first), Ids { "a" });
    EXPECT_EQ (visuals::fromRigReading (m, rig, second), (Ids { "b", "c" }));
    EXPECT_TRUE (visuals::fromRigReading (m, rig, gain).empty());

    m.set ("b", "node", "gone");
    m.set ("b", "node_type", "VFX Send");
    EXPECT_EQ (visuals::fromRigReading (m, rig, first), (Ids { "a", "b" })) << "its send is gone: the first one stands in";
}

TEST (VisualsCanvas, LiveValuesWhileProgramsChange)
{
    Engine engine;
    Visuals visuals (engine, nullptr);
    EXPECT_TRUE (visuals.getValues().empty());
    VisualModel m;
    m.addBlock ("clock", "Interval");
    m.set ("clock", "period_s", 0.02);
    m.addBlock ("scale", "Scale");
    m.set ("scale", "out_min", 0.25);
    ASSERT_EQ (visuals.setModel (m), "");
    std::this_thread::sleep_for (std::chrono::milliseconds (200));
    const auto values = visuals.getValues();
    ASSERT_EQ (values.count ("scale"), 1u);
    ASSERT_FALSE (values.at ("scale").empty());
    EXPECT_FLOAT_EQ (values.at ("scale")[0].x, 0.25f);
    ASSERT_EQ (visuals.getEdges().count ("clock"), 1u);
    EXPECT_GT (visuals.getEdges().at ("clock")[0], 0u);

    // Read as the canvas does, while the show is edited
    for (int i = 0; i < 100; ++i)
    {
        m.set ("scale", "out_min", 0.01 * i);
        ASSERT_EQ (visuals.setModel (m), "");
        for (int k = 0; k < 10; ++k)
            for (const auto& [id, v] : visuals.getValues())
                EXPECT_EQ (v.size(), id == "clock" ? 2u : 1u) << id;
        std::this_thread::sleep_for (std::chrono::milliseconds (1));
    }
    ASSERT_EQ (visuals.setModel (VisualModel()), "");
    std::this_thread::sleep_for (std::chrono::milliseconds (50));
    EXPECT_TRUE (visuals.getValues().empty());
}
