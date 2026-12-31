// SPDX-License-Identifier: GPL-2.0-or-later
// Headless checks of the UI's pure helpers: the saved window bounds, the inspector's typed
// values and the canvas's reveal-on-Learn pan.
#include "app/canvas/CopyText.h"
#include "app/canvas/CordGlide.h"
#include "app/ui/CaptureSettings.h"
#include "app/ui/Flash.h"
#include "app/ui/WindowBounds.h"
#include "engine/core/Params.h"
#include "engine/graph/Arrange.h"
#include "engine/graph/RigModel.h"
#include "engine/presets/PresetFiles.h"

#include <gtest/gtest.h>

namespace tubarig
{

using windowbounds::Bounds;

TEST (WindowBounds, JsonRoundTripAndRejects)
{
    const Bounds b { -1200, 40, 1440, 900 };
    const auto back = windowbounds::fromJson (windowbounds::toJson (b));
    ASSERT_TRUE (back.has_value());
    EXPECT_EQ (*back, b);

    EXPECT_FALSE (windowbounds::fromJson ("").has_value());
    EXPECT_FALSE (windowbounds::fromJson ("[1, 2, 3, 4]").has_value());
    EXPECT_FALSE (windowbounds::fromJson (R"({"x": 0, "y": 0, "width": 800})").has_value());
    EXPECT_FALSE (windowbounds::fromJson (R"({"x": 0, "y": 0, "width": "wide", "height": 600})").has_value());
    EXPECT_FALSE (windowbounds::fromJson (R"({"x": 0, "y": 0, "width": 0, "height": 600})").has_value());

    const auto dir = yup::File::createTempFile ("tubarig-bounds");
    dir.createDirectory();
    EXPECT_FALSE (windowbounds::load (dir).has_value());
    windowbounds::save (dir, b);
    ASSERT_TRUE (windowbounds::load (dir).has_value());
    EXPECT_EQ (*windowbounds::load (dir), b);
    dir.deleteRecursively();
}

TEST (CaptureSettings, TakesFolder)
{
    namespace cs = capturesettings;
    const auto dir = yup::File::createTempFile ("tubarig-capture");
    const auto chosen = yup::File::createTempFile ("tubarig-takes");

    // Nothing saved: the default folder, created when it's needed
    EXPECT_TRUE (cs::load (dir).recordHeard);
    EXPECT_EQ (cs::takesFolder (dir), dir.getChildFile ("takes"));
    EXPECT_EQ (cs::prepareTakesFolder (dir), "");
    EXPECT_TRUE (dir.getChildFile ("takes").isDirectory());

    // A file from before the setting, then a chosen folder: neither setting loses the other
    ASSERT_TRUE (cs::file (dir).replaceWithText (R"({"record_heard": false})"));
    auto s = cs::load (dir);
    EXPECT_FALSE (s.recordHeard);
    EXPECT_EQ (s.takesFolder, "");
    s.takesFolder = chosen.getFullPathName();
    ASSERT_TRUE (cs::save (dir, s));
    EXPECT_FALSE (cs::load (dir).recordHeard);
    EXPECT_EQ (cs::takesFolder (dir), chosen);

    // Missing (its drive is unplugged): said, not created, and not replaced by the default
    EXPECT_NE (cs::prepareTakesFolder (dir), "");
    EXPECT_FALSE (chosen.exists());
    EXPECT_EQ (cs::takesFolder (dir), chosen);
    chosen.createDirectory();
    EXPECT_EQ (cs::prepareTakesFolder (dir), "");
    ASSERT_TRUE (chosen.setReadOnly (true));
    EXPECT_NE (cs::prepareTakesFolder (dir), "");
    chosen.setReadOnly (false);

    // Back to the default; a relative path isn't one we use
    s.takesFolder = {};
    ASSERT_TRUE (cs::save (dir, s));
    EXPECT_EQ (cs::takesFolder (dir), dir.getChildFile ("takes"));
    ASSERT_TRUE (cs::file (dir).replaceWithText (R"({"takes_folder": "takes/here"})"));
    EXPECT_EQ (cs::takesFolder (dir), dir.getChildFile ("takes"));

    dir.deleteRecursively();
    chosen.deleteRecursively();
}

TEST (WindowBounds, FitsTheScreensThereAre)
{
    const Bounds primary { 0, 25, 1920, 1055 }, left { -1440, 0, 1440, 900 };

    // On screen: unchanged, on either display
    EXPECT_EQ (*windowbounds::fitToScreens ({ 100, 100, 1280, 760 }, { primary, left }), (Bounds { 100, 100, 1280, 760 }));
    EXPECT_EQ (*windowbounds::fitToScreens ({ -1300, 50, 1000, 700 }, { primary, left }), (Bounds { -1300, 50, 1000, 700 }));

    // Partly off the edge (or under the menu bar): moved fully onto the screen it overlaps most
    EXPECT_EQ (*windowbounds::fitToScreens ({ 1500, 0, 1280, 760 }, { primary }), (Bounds { 640, 25, 1280, 760 }));
    EXPECT_EQ (*windowbounds::fitToScreens ({ -200, 900, 800, 600 }, { primary, left }), (Bounds { 0, 480, 800, 600 }));

    // Its display unplugged: centred on the primary
    EXPECT_EQ (*windowbounds::fitToScreens ({ -1300, 50, 1000, 700 }, { primary }), (Bounds { 460, 202, 1000, 700 }));
    EXPECT_EQ (*windowbounds::fitToScreens ({ 9000, -500, 5000, 200 }, { primary }), (Bounds { 0, 352, 1920, windowbounds::minHeight }));

    // Too big: the screen's size; too small: the minimum
    EXPECT_EQ (*windowbounds::fitToScreens ({ 0, 0, 4000, 3000 }, { primary }), primary);
    EXPECT_EQ (*windowbounds::fitToScreens ({ 300, 300, 100, 50 }, { primary }),
               (Bounds { 300, 300, windowbounds::minWidth, windowbounds::minHeight }));

    // A screen smaller than the minimum: the screen
    const Bounds tiny { 0, 0, 500, 300 };
    EXPECT_EQ (*windowbounds::fitToScreens ({ 0, 0, 1280, 760 }, { tiny }), tiny);

    // Nothing to fit
    EXPECT_FALSE (windowbounds::fitToScreens ({ 0, 0, 0, 760 }, { primary }).has_value());
    EXPECT_FALSE (windowbounds::fitToScreens ({ 0, 0, 1280, 760 }, {}).has_value());
}

TEST (ParamTyping, NumbersUnitsChoicesAndClamping)
{
    const ParamSpec gain { "gain_db", "Gain", -60.0f, 24.0f, 0.0f, Taper::decibels, "dB" };
    EXPECT_FLOAT_EQ (*parseParamValue (gain, "-6"), -6.0f);
    EXPECT_FLOAT_EQ (*parseParamValue (gain, "  -6.5 dB "), -6.5f);
    EXPECT_FLOAT_EQ (*parseParamValue (gain, "100"), 24.0f);
    EXPECT_FLOAT_EQ (*parseParamValue (gain, "-1e9"), -60.0f);
    EXPECT_FALSE (parseParamValue (gain, "").has_value());
    EXPECT_FALSE (parseParamValue (gain, "loud").has_value());
    EXPECT_FALSE (parseParamValue (gain, "nan").has_value());
    EXPECT_FALSE (parseParamValue (gain, "inf").has_value());

    EXPECT_FALSE (parseParamValue (gain, "-inf").has_value());  // its minimum isn't silence

    // A level that is silent at its minimum: "-inf" is that minimum, and only the bottom reads as off
    const auto level = silentAtMin (gain);
    EXPECT_FLOAT_EQ (*parseParamValue (level, "-inf"), -60.0f);
    EXPECT_FLOAT_EQ (*parseParamValue (level, " -INF dB "), -60.0f);
    EXPECT_FLOAT_EQ (*parseParamValue (level, "-infinity"), -60.0f);
    EXPECT_FALSE (parseParamValue (level, "inf").has_value());
    EXPECT_TRUE (isOff (level, -60.0f));
    EXPECT_FALSE (isOff (level, -59.9f));
    EXPECT_FALSE (isOff (gain, -60.0f));

    const ParamSpec freq { "cutoff", "Cutoff", 20.0f, 20000.0f, 1000.0f, Taper::logarithmic, "Hz" };
    EXPECT_FLOAT_EQ (*parseParamValue (freq, "250Hz"), 250.0f);
    EXPECT_FLOAT_EQ (*parseParamValue (freq, "5"), 20.0f);

    const ParamSpec stages { "stages", "Stages", 1.0f, 3.0f, 1.0f, Taper::integer };
    EXPECT_FLOAT_EQ (*parseParamValue (stages, "2.4"), 2.0f);
    EXPECT_FLOAT_EQ (*parseParamValue (stages, "2.6"), 3.0f);
    EXPECT_FLOAT_EQ (*parseParamValue (stages, "9"), 3.0f);

    ParamSpec shape { "shape", "Shape", 0.0f, 5.0f, 0.0f, Taper::integer };
    shape.choices = "Sine|Tri|Saw Down|Saw Up|Square|S&H";
    EXPECT_FLOAT_EQ (*parseParamValue (shape, "square"), 4.0f);
    EXPECT_FLOAT_EQ (*parseParamValue (shape, "Saw Down"), 2.0f);
    EXPECT_FLOAT_EQ (*parseParamValue (shape, "S&H"), 5.0f);
    EXPECT_FLOAT_EQ (*parseParamValue (shape, "1"), 1.0f);
    EXPECT_FALSE (parseParamValue (shape, "Ramp").has_value());

    const ParamSpec bypass { "bypass", "Bypass", 0.0f, 1.0f, 0.0f, Taper::toggle };
    EXPECT_FLOAT_EQ (*parseParamValue (bypass, "on"), 1.0f);
    EXPECT_FLOAT_EQ (*parseParamValue (bypass, "OFF"), 0.0f);
    EXPECT_FLOAT_EQ (*parseParamValue (bypass, "0.7"), 1.0f);
}

TEST (Flash, PulsesSmoothlyThenEnds)
{
    EXPECT_FLOAT_EQ (flash::level (0.0, false), 1.0f);
    float last = 1.0f, lowest = 1.0f;
    for (double s = 0.0; s < flash::seconds; s += 0.01)
    {
        const float v = flash::level (s, false);
        EXPECT_NEAR (v, last, 0.05f) << s;  // no jump, also where the fade begins
        EXPECT_FLOAT_EQ (flash::level (s, true), 1.0f);
        EXPECT_LT (flash::ringDistance (s, true), 0.0f);  // Reduce Motion: nothing moves
        if (s < flash::pulsesEnd)
            lowest = std::min (lowest, v);
        last = v;
    }
    EXPECT_NEAR (lowest, 0.4f, 0.01f);
    EXPECT_NEAR (last, 0.0f, 0.01f);
    EXPECT_EQ (flash::level (flash::seconds, true), 0.0f);
    EXPECT_FLOAT_EQ (flash::ringDistance (0.0, false), 1.0f);
    EXPECT_LT (flash::ringDistance (flash::pulsesEnd, false), 0.0f);
    EXPECT_GT (flash::pulseSeconds, 1.0 / 3.0);  // under 3 pulses a second
}

TEST (CanvasReveal, PansJustEnough)
{
    const arrange::Box view { 0.0f, 0.0f, 800.0f, 600.0f };
    const auto shift = [&] (arrange::Box b) { return arrange::revealShift (b, view, 30.0f); };

    EXPECT_EQ (shift ({ 100.0f, 100.0f, 160.0f, 20.0f }), (arrange::Pos { 0.0f, 0.0f }));      // already visible
    EXPECT_EQ (shift ({ 900.0f, 100.0f, 160.0f, 20.0f }), (arrange::Pos { -290.0f, 0.0f }));   // off the right
    EXPECT_EQ (shift ({ -500.0f, 700.0f, 160.0f, 20.0f }), (arrange::Pos { 530.0f, -150.0f })); // off left and bottom
    EXPECT_EQ (shift ({ 10.0f, 590.0f, 160.0f, 20.0f }), (arrange::Pos { 20.0f, -40.0f }));    // within the margin
    EXPECT_EQ (shift ({ 100.0f, 100.0f, 2000.0f, 20.0f }), (arrange::Pos { -70.0f, 0.0f }));   // wider than the view: left edge at the margin
}

TEST (CanvasCordEnds, GoesToTheEndOutOfView)
{
    using arrange::CordEnd;
    const arrange::Box view { 0.0f, 0.0f, 800.0f, 600.0f };
    const auto end = [&] (arrange::Pos click, arrange::Pos from, arrange::Pos to) { return arrange::endToShow (click, from, to, view, 20.0f); };

    EXPECT_EQ (end ({ 400.0f, 300.0f }, { 100.0f, 100.0f }, { 700.0f, 500.0f }), CordEnd::none);  // both show
    // One shows: the other, wherever the click was
    EXPECT_EQ (end ({ 110.0f, 110.0f }, { 100.0f, 100.0f }, { 2000.0f, 900.0f }), CordEnd::to);
    EXPECT_EQ (end ({ 790.0f, 500.0f }, { 100.0f, 100.0f }, { 2000.0f, 900.0f }), CordEnd::to);
    EXPECT_EQ (end ({ 400.0f, 5.0f }, { 400.0f, -900.0f }, { 400.0f, 300.0f }), CordEnd::from);
    EXPECT_EQ (end ({ 400.0f, 300.0f }, { 400.0f, 100.0f }, { 400.0f, 595.0f }), CordEnd::to);    // a socket at the very edge: its box is cut off
    // Neither shows: the farther from the click
    EXPECT_EQ (end ({ 400.0f, 300.0f }, { 400.0f, -100.0f }, { 400.0f, 3000.0f }), CordEnd::to);
    EXPECT_EQ (end ({ 400.0f, 300.0f }, { 400.0f, -3000.0f }, { 400.0f, 700.0f }), CordEnd::from);
}

namespace
{
float distanceToRoute (const std::vector<CordPoint>& route, CordPoint p, float zoom)
{
    float best = 1.0e9f;
    for (std::size_t i = 1; i < route.size(); ++i)
    {
        const CordPoint a { route[i - 1].x * zoom, route[i - 1].y * zoom }, b { route[i].x * zoom, route[i].y * zoom };
        const float dx = b.x - a.x, dy = b.y - a.y;
        const float t = std::clamp (((p.x - a.x) * dx + (p.y - a.y) * dy) / (dx * dx + dy * dy), 0.0f, 1.0f);
        best = std::min (best, std::hypot (a.x + dx * t - p.x, a.y + dy * t - p.y));
    }
    return best;
}
} // namespace

TEST (CanvasCordGlide, FollowsTheCordToItsEnd)
{
    // Down, far along, down: a street of Underpass. Both ways, at two zooms
    const std::vector<CordPoint> route { { 100.0f, 100.0f }, { 100.0f, 900.0f }, { 2600.0f, 900.0f }, { 2600.0f, 1500.0f } };
    const CordPoint view { 800.0f, 600.0f };
    for (const float zoom : { 0.5f, 2.0f })
        for (const bool towardOutlet : { false, true })
        {
            const auto end = towardOutlet ? route.front() : route.back();
            // The click: 3 px beside the cord, 100 units from the end left behind
            const CordPoint on = towardOutlet ? CordPoint { 2600.0f, 1400.0f } : CordPoint { 100.0f, 200.0f };
            const CordPoint click { 650.0f, 450.0f }, lands { 500.0f, 540.0f };
            const CordPoint offset { click.x - 3.0f - on.x * zoom, click.y - on.y * zoom };
            CordGlide glide (route, click, towardOutlet, offset, zoom, view, lands);
            EXPECT_NEAR (glide.length(), 3800.0f * zoom, 1.0f);

            auto was = glide.step (0.0f);
            EXPECT_NEAR (was.x, offset.x, 0.01f);  // starts where the view is
            EXPECT_NEAR (was.y, offset.y, 0.01f);

            CordPoint lastMove { 0.0f, 0.0f };
            float hardest = 0.0f, fastest = 0.0f;
            int frames = 0;
            for (; ! glide.finished() && frames < 1000; ++frames)
            {
                const auto now = glide.step (1.0f / 60.0f);
                const CordPoint move { now.x - was.x, now.y - was.y };
                hardest = std::max (hardest, std::hypot (move.x - lastMove.x, move.y - lastMove.y));
                fastest = std::max (fastest, std::hypot (move.x, move.y));
                was = now;
                lastMove = move;
                // The cord stays in the view, at the place followed (a rounded corner is off it a little)
                const auto shown = glide.shownAt();
                EXPECT_TRUE (shown.x >= 0.0f && shown.x <= view.x && shown.y >= 0.0f && shown.y <= view.y);
                EXPECT_LT (distanceToRoute (route, { shown.x - now.x, shown.y - now.y }, zoom), CordGlide::corner * 0.4f);
            }
            EXPECT_LT (frames, 60 * 6);
            EXPECT_LT (hardest, fastest);  // it never turns or stops at once
            EXPECT_NEAR (end.x * zoom + was.x, lands.x, 0.01f);
            EXPECT_NEAR (end.y * zoom + was.y, lands.y, 0.01f);
        }
}

TEST (CanvasCordGlide, DegenerateCords)
{
    for (const auto& route : { std::vector<CordPoint> {}, std::vector<CordPoint> { { 5.0f, 5.0f } }, std::vector<CordPoint> { { 5.0f, 5.0f }, { 5.0f, 5.0f } } })
    {
        CordGlide glide (route, { 5.0f, 5.0f }, false, { 0.0f, 0.0f }, 1.0f, { 800.0f, 600.0f }, { 400.0f, 300.0f });
        const auto o = glide.step (1.0f / 60.0f);
        EXPECT_TRUE (std::isfinite (o.x) && std::isfinite (o.y));
        EXPECT_TRUE (glide.finished());
    }
}

TEST (CanvasCopyText, NamesAsMarkdownCode)
{
    EXPECT_EQ (copytext::markdown ({}), yup::String());
    EXPECT_EQ (copytext::markdown ({ "Drum Delay JB" }), yup::String ("`Drum Delay JB`"));
    EXPECT_EQ (copytext::markdown ({ "Delay JB", "Reverb Plate" }), yup::String ("\n```\nDelay JB\nReverb Plate\n```\n"));
}

TEST (CanvasEdgeScroll, MovesThePageTowardWhatThePointerNears)
{
    const arrange::Box view { 0.0f, 0.0f, 800.0f, 600.0f };
    arrange::EdgeScroll s;
    s.pointerAt ({ 400.0f, 300.0f }, view);

    const arrange::Pos still { 0.0f, 0.0f };
    EXPECT_EQ (s.velocity ({ 400.0f, 300.0f }, view), still);
    EXPECT_EQ (s.velocity ({ 800.0f - arrange::EdgeScroll::zone, 300.0f }, view), still);
    // One edge moves one axis, a corner both; what lies past the right edge comes in leftwards
    EXPECT_LT (s.velocity ({ 795.0f, 300.0f }, view).x, 0.0f);
    EXPECT_EQ (s.velocity ({ 795.0f, 300.0f }, view).y, 0.0f);
    EXPECT_GT (s.velocity ({ 5.0f, 300.0f }, view).x, 0.0f);
    EXPECT_GT (s.velocity ({ 400.0f, 5.0f }, view).y, 0.0f);
    EXPECT_LT (s.velocity ({ 5.0f, 595.0f }, view).y, 0.0f);
    EXPECT_GT (s.velocity ({ 5.0f, 595.0f }, view).x, 0.0f);
    // Faster further out, up to a limit
    EXPECT_LT (s.velocity ({ 810.0f, 300.0f }, view).x, s.velocity ({ 795.0f, 300.0f }, view).x);
    EXPECT_EQ (s.velocity ({ 5000.0f, 300.0f }, view).x, -arrange::EdgeScroll::maxSpeed);
}

TEST (CanvasEdgeScroll, APressInTheZoneWaitsUntilItGoesNearerTheEdge)
{
    const arrange::Box view { 0.0f, 0.0f, 800.0f, 600.0f };
    arrange::EdgeScroll s;
    s.pointerAt ({ 790.0f, 300.0f }, view);  // a box picked up 10 px from the edge
    EXPECT_EQ (s.velocity ({ 790.0f, 320.0f }, view).x, 0.0f);
    EXPECT_LT (s.velocity ({ 797.0f, 300.0f }, view).x, 0.0f);
    s.pointerAt ({ 700.0f, 300.0f }, view);  // moved away and back: the whole zone counts
    EXPECT_LT (s.velocity ({ 790.0f, 300.0f }, view).x, 0.0f);
}

TEST (PresetFiles, NamesOnDisk)
{
    using namespace presetfiles;
    EXPECT_EQ (nameOf (yup::File ("/x/Mix 1.5.tubarig.json")), yup::String ("Mix 1.5"));
    EXPECT_EQ (nameOf (yup::File ("/x/old.json")), yup::String ("old"));
    EXPECT_EQ (cleanName ("  a/b:c "), yup::String ("a-b-c"));
    EXPECT_EQ (cleanName (" ..hidden"), yup::String ("hidden"));
    EXPECT_TRUE (cleanName (" . ").isEmpty());
}

TEST (PresetFiles, ListsOneKindAndRenames)
{
    using presetfiles::Kind;
    const auto dir = yup::File::createTempFile ("presetfiles");
    const auto user = dir.getChildFile ("user"), factory = dir.getChildFile ("factory");
    EXPECT_TRUE (presetfiles::list (user, factory, Kind::rig).empty());  // no folder yet
    ASSERT_TRUE (user.createDirectory().wasOk() && factory.createDirectory().wasOk());

    RigModel model;
    model.addNode ("in", "Input", {}, 0.0f, 0.0f);
    for (const auto& file : { user.getChildFile ("Zed.tubarig.json"), user.getChildFile ("Mix 10.tubarig.json"), user.getChildFile ("Mix 2.tubarig.json"),
                              factory.getChildFile ("Able.tubarig.json"), user.getChildFile ("Other.tubabind.json") })
        ASSERT_TRUE (model.saveToFile (file).wasOk());

    const auto names = [&]
    {
        yup::StringArray result;
        for (const auto& e : presetfiles::list (user, factory, Kind::rig))
            result.add (e.name + (e.factory ? "*" : ""));
        return result.joinIntoString (", ");
    };
    EXPECT_EQ (names(), yup::String ("Mix 2, Mix 10, Zed, Able*"));

    // A rename never replaces another preset, and the file still loads, with its new name in it
    const auto zed = user.getChildFile ("Zed.tubarig.json");
    EXPECT_TRUE (presetfiles::rename (zed, "Mix 2", Kind::rig).isNotEmpty());
    EXPECT_TRUE (presetfiles::rename (zed, "", Kind::rig).isNotEmpty());
    EXPECT_TRUE (zed.existsAsFile());
    EXPECT_EQ (presetfiles::rename (zed, "Solo 1.5", Kind::rig), yup::String());
    EXPECT_EQ (names(), yup::String ("Mix 2, Mix 10, Solo 1.5, Able*"));
    RigModel loaded;
    ASSERT_TRUE (RigModel::loadFromFile (user.getChildFile ("Solo 1.5.tubarig.json"), loaded).wasOk());
    EXPECT_EQ (loaded.getTree().getProperty ("name").toString(), yup::String ("Solo 1.5"));
    EXPECT_EQ (loaded.getTree().getNumChildren(), 1);
    dir.deleteRecursively();
}

} // namespace tubarig
