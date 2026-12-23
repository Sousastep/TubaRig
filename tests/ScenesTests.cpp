// SPDX-License-Identifier: GPL-2.0-or-later
// 14d (PLAN_VFX): Look, Scenes, Divisions and Palette, as compiled canvases played frame by frame.
#include "engine/bindings/BindingEdits.h"
#include "engine/visuals/DrawRow.h"
#include "engine/visuals/SceneBlocks.h"
#include "engine/visuals/VisualProgram.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

using namespace tubarig;

namespace
{
constexpr double fps = 260.0;

/** A Visuals canvas ticked by hand. Its inputs come from From Bindings blocks: set by name. */
struct Canvas
{
    std::string compile()
    {
        auto c = visuals::compile (BindingDescription::fromModel (model), seed, state);
        if (c.program != nullptr)
        {
            if (program != nullptr)
                c.program->mask = program->mask;  // as VisualPlayer does
            program = std::move (c.program);
            slots.assign (program->sources.size(), {});
        }
        return c.error;
    }

    /** From Bindings called `name`, its port 0 value, 1 gate, 2 trigger, into a block. */
    void feed (const std::string& name, int port, const std::string& to, int toPort)
    {
        if (! model.findBlock (yup::String (name)).isValid())
        {
            model.addBlock (yup::String (name), "FromBindings");
            model.set (yup::String (name), "name", yup::String (name));
        }
        model.connect (yup::String (name), port, yup::String (to), toPort);
    }

    void frame()
    {
        for (std::size_t i = 0; i < slots.size(); ++i)
        {
            const auto& in = inputs[program->sources[i].id];
            slots[i].a = in.value;
            slots[i].b = in.gate ? 1.0f : 0.0f;
            slots[i].d = in.triggers;
        }
        TempoContext tempo;
        tempo.bpm = bpm;
        tempo.playing = playing;
        tempo.beatAtBlockStart = beat;
        tempo.beatsPerSample = playing ? bpm / (60.0 * 48000.0) : 0.0;
        if (playing)
            beat += bpm / 60.0 / fps;
        bell = {};
        std::vector<char> there (slots.size() + 1, 1);
        const VisualTick visual { slots.data(), reinterpret_cast<const bool*> (there.data()), program->looks.data(), static_cast<int> (program->looks.size()), &bell, program->mask };
        BindingEnvironment env;
        env.tempo = &tempo;
        env.visuals = &visual;
        env.samples = 185;
        static const ControllerState noPad;
        program->blocks->tick (noPad, static_cast<float> (1.0 / fps), nullptr, env);
        program->mask = bell.mask;
        bytes = encodeBell (bell.look, bell.maximum, bell.mask);
    }
    void frames (int n)
    {
        for (int i = 0; i < n; ++i)
            frame();
    }
    void trigger (const std::string& name) { ++inputs[name].triggers; }
    Signal output (const char* id, int port) const { return program->blocks->getOutput (id, port); }
    scenes::Status status() const { return scenes::unpack (output ("scenes", 3)); }

    struct Input
    {
        float value = 0.0f;
        bool gate = false;
        std::uint32_t triggers = 0;
    };
    VisualModel model;
    BindingCompiler::State state;
    std::unique_ptr<VisualProgram> program;
    std::map<std::string, Input> inputs;
    std::vector<VisualSlot> slots;
    BellOutput bell;
    BellBytes bytes {};
    std::uint64_t seed = 1;
    double bpm = 120.0, beat = 0.0;
    bool playing = false;
};

/** SousaVFX's four Looks and its table (PLAN_VFX §2.2): Drum, Bass, Solo. */
void addScenes (Canvas& c, bool withIdle = false)
{
    auto& m = c.model;
    m.addBlock ("scenes", "Scenes");
    const char* names[] = { "Radius", "Width", "Curve", "Brightness" };
    const char* rows[] = { "radius", "width", "curve", "brightness" };
    for (int i = 0; i < 4; ++i)
    {
        m.addBlock (names[i], "Look");
        m.set (names[i], "name", names[i]);
        m.set (names[i], "radius", "fixed 1");
        m.set (names[i], rows[i], "driven 0 > 1");
        m.set (names[i], "divisions", yup::String ("fixed ") + yup::String (i + 5));  // tells them apart
        m.connect (names[i], 0, "scenes", scenes::firstLook + i);
    }
    m.set ("scenes", "slot_1_looks", "1,2");
    m.set ("scenes", "slot_2_looks", "1,2,3");
    m.set ("scenes", "slot_3_looks", "1,2,4");
    for (int s = 0; s < 3; ++s)
    {
        const auto name = "slot" + std::to_string (s + 1);
        c.feed (name, 2, "scenes", scenes::firstSlot + 2 * s);
        c.feed (name, 0, "scenes", scenes::firstSlot + 2 * s + 1);
    }
    c.feed ("song", 2, "scenes", scenes::newSong);
    if (withIdle)
    {
        m.addBlock ("rest", "Look");
        m.set ("rest", "radius", "fixed 1");
        m.set ("rest", "divisions", "fixed 9");
        m.connect ("rest", 0, "scenes", scenes::idleLook);
        c.feed ("resting", 1, "scenes", scenes::idle);
    }
    m.addBlock ("bell", "LedBell");
    m.connect ("scenes", 0, "bell", 0);
}

void unwire (VisualModel& m, const char* to, int port)
{
    const auto all = bedits::wires (m);
    for (std::size_t i = 0; i < all.size(); ++i)
        if (all[i].getProperty (bids::to).toString() == to && static_cast<int> (all[i].getProperty (bids::toPort)) == port)
        {
            bedits::disconnect (m, static_cast<int> (i));
            return;
        }
}

double divisionsSent (const BellBytes& b) { return b[2] + b[3] / 256.0; }
} // namespace

//==============================================================================
TEST (DrawRows, AreReadAndDrawn)
{
    DrawRow r;
    const auto& width = lookRow (rowWidth);
    EXPECT_EQ (draw::parseRow ("fixed 0.5", width, r), "");
    EXPECT_FLOAT_EQ (r.from.places.at (0), 0.5f);
    EXPECT_EQ (draw::parseRow ("song 0.8..0.2", width, r), "");
    EXPECT_FLOAT_EQ (r.from.low, 0.2f);
    EXPECT_EQ (draw::parseRow ("driven 0.001..0.06 > 1", width, r), "");
    EXPECT_TRUE (r.from.range && r.isMoved());
    EXPECT_EQ (draw::parseRow ("change -0.4|0.4", width, r), "");
    EXPECT_EQ (r.from.places.size(), 2u);
    EXPECT_EQ (draw::parseRow ("change divisions*3, inward", lookRow (rowPattern), r), "");
    EXPECT_EQ (r.from.places, (std::vector<float> { 0, 0, 0, 2 }));
    for (const char* bad : { "", "fixed", "fixed x", "fixed 0..1", "driven 1", "song 0 > 1", "often 1", "fixed 1, 2", "change 1,,2", "fixed 1 > 2", "song a..b", "fixed nan", "change 1*0" })
        EXPECT_NE (draw::parseRow (bad, width, r), "") << bad;
    EXPECT_NE (draw::parseRow ("driven divisions > inward", lookRow (rowPattern), r), "") << "a pattern can't follow a signal";

    // Every standard row is right, and so is what changing its mode makes of it
    for (int i = 0; i < int { numLookRows } + int { numPaletteRows }; ++i)
    {
        const auto& spec = i < numLookRows ? lookRow (i) : paletteRow (i - numLookRows);
        EXPECT_EQ (draw::parseRow (spec.standard, spec, r), "") << spec.key;
        const std::string modes = spec.modes;
        for (std::size_t from = 0; from != std::string::npos;)
        {
            const auto to = modes.find ('|', from);
            const auto mode = modes.substr (from, to == std::string::npos ? to : to - from);
            const auto row = draw::withMode (spec.standard, mode, spec);
            EXPECT_EQ (draw::parseRow (row, spec, r), "") << spec.key << ": " << row;
            EXPECT_EQ (draw::modeOf (row), mode);
            from = to == std::string::npos ? to : to + 1;
        }
    }
    EXPECT_EQ (draw::withMode ("song 0.1..0.3", "change", width), "change 0.1..0.3");
    EXPECT_EQ (draw::withMode ("driven 0.2 > 1", "mod_1", width), "mod_1 0.2 > 1");

    // Two entries alternate; a range of whole numbers reaches both ends
    DrawRandom random;
    random.seed (3);
    DrawTerm t;
    ASSERT_EQ (draw::parseTerm ("-0.4, 0.4", width, t), "");
    int last = -1;
    float before = t.draw (random, last);
    for (int i = 0; i < 100; ++i)
    {
        const float now = t.draw (random, last);
        EXPECT_FLOAT_EQ (now, -before);
        before = now;
    }
    ASSERT_EQ (draw::parseTerm ("1..6", lookRow (rowDivisions), t), "");
    std::set<float> seen;
    for (int i = 0; i < 1000; ++i)
        seen.insert (t.draw (random, last));
    EXPECT_EQ (seen, (std::set<float> { 1, 2, 3, 4, 5, 6 }));
}

TEST (Scenes, AHundredThousandSongsKeepTheRules)
{
    Canvas c;
    addScenes (c);
    ASSERT_EQ (c.compile(), "");
    c.frame();
    std::map<std::array<int, 4>, int> combinations;
    int before = c.status().drawn[2];
    for (int i = 0; i < 100000; ++i)
    {
        c.trigger ("song");
        c.frame();
        const auto d = c.status().drawn;
        ASSERT_TRUE (d[0] == 1 || d[0] == 2) << i;
        ASSERT_TRUE (d[1] >= 1 && d[1] <= 3) << i;
        ASSERT_TRUE (d[2] == 1 || d[2] == 2 || d[2] == 4) << i;
        ASSERT_EQ (d[3], 0) << "nothing is wired to slot 4";
        ASSERT_NE (d[0], d[1]) << i;
        ASSERT_NE (d[1], d[2]) << i;
        ASSERT_NE (d[0], before) << i;
        before = d[2];
        ++combinations[d];
    }
    EXPECT_EQ (combinations.size(), 10u);
    for (const auto& [d, n] : combinations)
        EXPECT_GT (n, 3000) << d[0] << d[1] << d[2];
}

TEST (Scenes, LocksTicksAndDrawAgain)
{
    Canvas c;
    addScenes (c);
    c.model.set ("scenes", "slot_2_lock", 1);
    ASSERT_EQ (c.compile(), "");
    for (int i = 0; i < 500; ++i)
    {
        c.trigger ("song");
        c.frame();
        const auto d = c.status().drawn;
        ASSERT_EQ (d[1], 1);
        ASSERT_EQ (d[0], 2) << "unlike the locked one after it";
        ASSERT_TRUE (d[2] == 2 || d[2] == 4);
    }
    // Unticking what a slot has gives it another; the others keep theirs
    c.model.set ("scenes", "slot_2_lock", 0);
    c.model.set ("scenes", "slot_2_looks", "3");
    const auto was = c.status().drawn;
    ASSERT_EQ (c.compile(), "");
    c.frame();
    EXPECT_EQ (c.status().drawn, (std::array<int, 4> { was[0], 3, was[2], 0 }));

    // Draw again: the button. Something else comes up now and then
    c.model.set ("scenes", "slot_2_looks", "1,2,3");
    ASSERT_EQ (c.compile(), "");
    std::set<std::array<int, 4>> seen;
    for (int i = 0; i < 200; ++i)
    {
        c.program->press ("scenes");
        c.frame();
        seen.insert (c.status().drawn);
    }
    EXPECT_EQ (seen.size(), 10u);

    // Impossible wishes don't leave a slot empty
    for (const char* k : { "slot_1_looks", "slot_2_looks", "slot_3_looks" })
        c.model.set ("scenes", k, "2");
    ASSERT_EQ (c.compile(), "");
    c.trigger ("song");
    c.frame();
    EXPECT_EQ (c.status().drawn, (std::array<int, 4> { 2, 2, 2, 0 }));
    c.model.set ("scenes", "slot_1_looks", "none");
    ASSERT_EQ (c.compile(), "");
    c.trigger ("song");
    c.frames (100);
    EXPECT_EQ (c.status().drawn, (std::array<int, 4> { 0, 2, 2, 0 }));
    EXPECT_GT (c.status().slot, 1) << "a slot without a look isn't shown";

    EXPECT_EQ (scenes::ticksText (scenes::ticksFrom ("4, 1")), "1,4");
    EXPECT_EQ (scenes::ticksText (0), "none");
    EXPECT_EQ (scenes::ticksFrom ("none"), 0u);
    for (int s = -1; s <= 4; ++s)
    {
        const scenes::Status in { s, { 6, 0, 5, 3 } };
        const auto back = scenes::unpack (scenes::pack (in));
        EXPECT_EQ (back.slot, s);
        EXPECT_EQ (back.drawn, in.drawn);
    }
}

TEST (Scenes, AChangeGoesThroughBlack)
{
    Canvas c;
    addScenes (c, true);
    c.model.set ("scenes", "slot_1_looks", "1");
    c.model.set ("scenes", "slot_2_looks", "3");
    c.model.set ("scenes", "slot_3_looks", "2");
    ASSERT_EQ (c.compile(), "");
    for (const char* s : { "slot1", "slot2", "slot3" })
        c.inputs[s].value = 1.0f;
    c.frames (60);
    EXPECT_EQ (c.status().slot, 0) << "it starts with the idle look";
    EXPECT_FLOAT_EQ (c.bell.look.divisions, 9.0f);
    EXPECT_FLOAT_EQ (c.bell.look.brightness, 1.0f);

    const auto change = [&] (const char* what, float to)
    {
        const float from = c.bell.look.divisions;
        c.trigger (what);
        int darkened = 0, dark = 0, frames = 0;
        for (; frames < 80; ++frames)
        {
            c.frame();
            if (c.bell.look.divisions != from)
                break;
            ++darkened;
        }
        EXPECT_NEAR (darkened, 26, 2) << "100 ms to go dark";
        EXPECT_FLOAT_EQ (c.bell.look.brightness, 0.0f) << "the picture changes in the dark";
        while (c.bell.look.brightness == 0.0f && dark < 100)
        {
            EXPECT_FLOAT_EQ (c.bell.look.divisions, to);
            c.frame();
            ++dark;
        }
        EXPECT_GE (dark, 2) << "time for the new Look to draw";
        EXPECT_LE (dark, 8);
        c.frames (27);
        EXPECT_FLOAT_EQ (c.bell.look.brightness, 1.0f);
    };
    change ("slot1", 5.0f);
    change ("slot2", 7.0f);
    // Asked for again: nothing happens
    c.trigger ("slot2");
    for (int i = 0; i < 60; ++i)
    {
        c.frame();
        ASSERT_FLOAT_EQ (c.bell.look.brightness, 1.0f);
    }
    // Changing its mind halfway: it comes back without having been away
    c.trigger ("slot3");
    c.frames (10);
    c.trigger ("slot2");
    for (int i = 0; i < 60; ++i)
    {
        c.frame();
        ASSERT_FLOAT_EQ (c.bell.look.divisions, 7.0f);
        ASSERT_GT (c.bell.look.brightness, 0.4f);
    }
    // Idle, and out of it only by a slot
    c.inputs["resting"].gate = true;
    c.frames (80);
    EXPECT_EQ (c.status().slot, 0);
    c.inputs["resting"].gate = false;
    c.frames (80);
    EXPECT_EQ (c.status().slot, 0);
    c.inputs["resting"].gate = true;
    c.frames (80);
    c.trigger ("slot3");
    c.frames (80);
    EXPECT_EQ (c.status().slot, 3) << "a slot comes up although idle is still on";
}

TEST (Scenes, TheSlotsSignalMovesTheLook)
{
    Canvas c;
    addScenes (c);
    c.model.set ("scenes", "slot_1_looks", "1");
    c.model.set ("scenes", "slot_2_looks", "3");
    ASSERT_EQ (c.compile(), "");
    c.inputs["slot1"].value = 0.25f;
    c.inputs["slot2"].value = 1.0f;
    c.trigger ("slot1");
    c.frames (60);
    EXPECT_FLOAT_EQ (c.bell.look.radius, 0.25f);
    c.inputs["slot1"].value = 0.75f;
    c.frames (2);
    EXPECT_FLOAT_EQ (c.bell.look.radius, 0.75f) << "a frame later";

    // From one signal to the other in 700 ms, without a jump
    c.trigger ("slot2");
    c.frames (40);
    ASSERT_EQ (c.status().slot, 2);
    float before = c.bell.look.curve;
    EXPECT_LT (before, 0.85f);
    for (int i = 0; i < 160; ++i)
    {
        c.frame();
        EXPECT_GE (c.bell.look.curve, before - 1e-6f);
        EXPECT_LT (c.bell.look.curve - before, 0.01f);
        before = c.bell.look.curve;
    }
    EXPECT_FLOAT_EQ (before, 1.0f);

    // An edit while it shows doesn't blink
    c.model.set ("Curve", "width", "fixed 0.3");
    ASSERT_EQ (c.compile(), "");
    for (int i = 0; i < 5; ++i)
    {
        c.frame();
        EXPECT_FLOAT_EQ (c.bell.look.curve, 1.0f);
        EXPECT_FLOAT_EQ (c.bell.look.brightness, 1.0f);
        EXPECT_FLOAT_EQ (c.bell.look.width, 0.3f);
    }
}

TEST (Scenes, WhatIsDrawnWhen)
{
    Canvas c;
    addScenes (c);
    for (const char* n : { "Radius", "Curve" })
    {
        c.model.set (n, "fade_in", "song 0..1");
        c.model.set (n, "peak", "change 0..1");
    }
    c.model.set ("scenes", "shape_glide_s", 0);
    c.model.set ("scenes", "slot_1_looks", "1");
    c.model.set ("scenes", "slot_2_looks", "3");
    c.model.addBlock ("palette", "Palette");
    unwire (c.model, "bell", 0);
    c.model.connect ("scenes", 0, "palette", 0);
    c.model.connect ("scenes", 2, "palette", 1);
    c.model.connect ("palette", 0, "bell", 0);
    ASSERT_EQ (c.compile(), "");
    c.trigger ("slot1");
    c.frames (80);
    const auto a = c.bell.look;
    c.frames (300);
    EXPECT_EQ (c.bell.look.peak, a.peak) << "nothing is drawn while it shows";
    c.trigger ("slot2");
    c.frames (80);
    c.trigger ("slot1");
    c.frames (80);
    const auto b = c.bell.look;
    EXPECT_EQ (b.fadeIn, a.fadeIn) << "the song's";
    EXPECT_NE (b.peak, a.peak) << "drawn at each change";
    EXPECT_EQ (b.hue, a.hue);

    // A new song: the colors change in the dark, with the picture
    c.trigger ("song");
    float hue = c.bell.look.hue;
    int changes = 0;
    for (int i = 0; i < 80; ++i)
    {
        c.frame();
        if (c.bell.look.hue != hue)
        {
            ++changes;
            EXPECT_FLOAT_EQ (c.bell.look.brightness, 0.0f);
        }
        hue = c.bell.look.hue;
    }
    EXPECT_EQ (changes, 1);
    EXPECT_NE (c.bell.look.fadeIn, a.fadeIn);
    EXPECT_NE (c.bell.look.peak, b.peak);
}

TEST (Scenes, ALookAloneAndAPaletteBefore)
{
    // Straight into the bell: driven parts are fully on without a wire, and follow one with it
    Canvas c;
    c.model.addBlock ("look", "Look");
    c.model.addBlock ("bell", "LedBell");
    c.model.connect ("look", 0, "bell", 0);
    ASSERT_EQ (c.compile(), "");
    c.frame();
    EXPECT_FLOAT_EQ (c.bell.look.radius, 1.0f);
    c.feed ("tuba", 0, "look", 0);
    ASSERT_EQ (c.compile(), "");
    c.inputs["tuba"].value = 0.4f;
    c.frame();
    EXPECT_FLOAT_EQ (c.bell.look.radius, 0.4f);

    // A Palette between a Look and the Scenes: the Look still hears the Scenes
    Canvas p;
    addScenes (p);
    p.model.set ("scenes", "slot_1_looks", "1");
    p.model.set ("Radius", "peak", "change 0..1");
    p.model.set ("scenes", "shape_glide_s", 0);
    p.model.addBlock ("palette", "Palette");
    unwire (p.model, "scenes", scenes::firstLook);
    p.model.connect ("Radius", 0, "palette", 0);
    p.model.connect ("palette", 0, "scenes", scenes::firstLook);
    ASSERT_EQ (p.compile(), "");
    p.inputs["slot1"].value = 0.3f;
    std::set<float> peaks;
    for (int i = 0; i < 6; ++i)
    {
        p.trigger (i % 2 == 0 ? "slot1" : "slot3");
        for (int k = 0; k < 300; ++k)
        {
            p.frame();
            if (i % 2 == 0 && p.bell.look.brightness > 0.0f && p.status().slot == 1)
                peaks.insert (p.bell.look.peak);
        }
        if (i % 2 == 0)
            EXPECT_FLOAT_EQ (p.bell.look.radius, 0.3f);
    }
    EXPECT_EQ (peaks.size(), 3u) << "one for each time it came up, drawn in the dark";
}

TEST (Scenes, AFifthLook)
{
    // Wire it in and tick it: nothing else
    Canvas c;
    addScenes (c);
    c.model.addBlock ("fifth", "Look");
    c.model.connect ("fifth", 0, "scenes", scenes::firstLook + 4);
    c.model.set ("scenes", "slot_1_looks", "1,2,5");
    ASSERT_EQ (c.compile(), "");
    int fifth = 0;
    for (int i = 0; i < 300; ++i)
    {
        c.trigger ("song");
        c.frame();
        fifth += c.status().drawn[0] == 5 ? 1 : 0;
        EXPECT_NE (c.status().drawn[1], 5);
        EXPECT_NE (c.status().drawn[2], 5);
    }
    EXPECT_GT (fifth, 50);
}

//==============================================================================
TEST (Divisions, NeverFourWithTheAngleMask)
{
    // Long random runs: ranges, drifts, picks, mask changes, transport and tempo changes, edits
    DrawRandom random;
    random.seed (14);
    const char* ranges[] = { "auto", "1..6", "2, 3, 5, 6", "3..5", "1..40", "4", "4, 9", "200..252" };
    const char *drifts[] = { "off", "on", "every_other" }, *bars[] = { "1", "2", "4", "8" };
    int moved = 0, wholes = 0;
    std::set<int> sent;
    for (int run = 0; run < 150; ++run)
    {
        Canvas c;
        c.seed = static_cast<std::uint64_t> (run);
        c.model.addBlock ("d", "Divisions");
        c.model.addBlock ("look", "Look");
        c.model.addBlock ("bell", "LedBell");
        c.model.connect ("d", 0, "look", 3);
        c.model.connect ("look", 0, "bell", 0);
        c.feed ("pick", 2, "d", 0);
        c.feed ("mask", 1, "bell", 1);
        const auto edit = [&]
        {
            c.model.set ("d", "range", ranges[random.below (8)]);
            c.model.set ("d", "drift", drifts[random.below (3)]);
            c.model.set ("d", "bars_per_step", bars[random.below (4)]);
            ASSERT_EQ (c.compile(), "");
        };
        edit();
        double before = 0.0;
        for (int i = 0; i < 4000; ++i)
        {
            if (random.below (400) == 0)
                c.trigger ("pick");
            if (random.below (500) == 0)
                c.inputs["mask"].gate = ! c.inputs["mask"].gate;
            if (random.below (700) == 0)
                c.playing = ! c.playing;
            if (random.below (900) == 0)
                c.bpm = 60.0 + 540.0 * static_cast<double> (random.unit());
            if (random.below (900) == 0)
                c.beat = 100.0 * static_cast<double> (random.unit());
            if (random.below (1500) == 0)
                edit();
            const bool angleBefore = c.program->mask == BellMask::angle;
            c.frame();
            const double d = divisionsSent (c.bytes);
            const bool angle = c.bytes[12] == 0;
            if (angle)
            {
                ASSERT_FALSE (d > 3.5 && d < 4.5) << "run " << run << " frame " << i;
                if (angleBefore)
                    ASSERT_FALSE (c.bell.look.divisions > 3.0f && c.bell.look.divisions < 5.0f) << "the block itself stays away from it: run " << run << " frame " << i;
            }
            moved += d != before && d != std::floor (d) ? 1 : 0;
            wholes += d == std::floor (d) ? 1 : 0;
            if (d == std::floor (d))
                sent.insert (static_cast<int> (d));
            before = d;
        }
    }
    EXPECT_GT (moved, 10000);
    EXPECT_GT (wholes, 100000);
    EXPECT_GT (sent.size(), 100u);
}

TEST (Divisions, PicksAreWholeAndDriftsKeepToTheBars)
{
    const std::set<int> donuts { 8, 13, 21, 34, 55, 89, 144, 233 };
    Canvas c;
    c.model.addBlock ("d", "Divisions");
    c.model.addBlock ("look", "Look");
    c.model.addBlock ("bell", "LedBell");
    c.model.connect ("d", 0, "look", 3);
    c.model.connect ("look", 0, "bell", 0);
    c.feed ("pick", 2, "d", 0);
    ASSERT_EQ (c.compile(), "");
    std::set<int> seen;
    for (int i = 0; i < 20000; ++i)
    {
        c.trigger ("pick");
        c.frame();
        ASSERT_EQ (c.bytes[3], 0) << "a whole number arrives as one";
        const int n = c.bytes[2];
        ASSERT_TRUE (n >= 1 && n <= 252 && n != 4 && donuts.count (n) == 0) << n;
        seen.insert (n);
    }
    EXPECT_EQ (seen.size(), 252u - 1u - donuts.size());

    // Drift from 5 up: 6, 7, over 8 to 9; it turns around at the end, and before 4
    c.model.set ("d", "range", "5..10");
    c.model.set ("d", "drift", "on");
    c.model.set ("d", "bars_per_step", "1");
    ASSERT_EQ (c.compile(), "");
    c.playing = true;
    c.bpm = 120.0;  // a bar is 2 s
    c.frame();
    std::vector<int> rests;
    double before = -1.0;
    for (int bar = 0; bar < 40; ++bar)
    {
        // To just after the next bar line
        const double line = (std::floor (c.beat / 4.0) + 1.0) * 4.0;
        while (c.beat <= line + 1e-9)
        {
            c.frame();
            const double d = static_cast<double> (c.bell.look.divisions);
            ASSERT_GE (d, 5.0);
            ASSERT_LE (d, 10.0);
            if (before >= 0.0)
                ASSERT_LT (std::abs (d - before), 0.03) << "it glides";
            before = d;
        }
        rests.push_back (static_cast<int> (std::lround (before)));
        ASSERT_NEAR (before, rests.back(), 0.01) << "on the bar line it is at a whole number";
    }
    for (const int r : rests)
        EXPECT_NE (r, 8);
    EXPECT_EQ (std::set<int> (rests.begin(), rests.end()), (std::set<int> { 5, 6, 7, 9, 10 }));

    // Every other pick
    c.model.set ("d", "drift", "every_other");
    c.playing = false;
    ASSERT_EQ (c.compile(), "");
    std::vector<bool> drifted;
    for (int i = 0; i < 8; ++i)
    {
        c.trigger ("pick");
        c.frame();
        const float at = c.bell.look.divisions;
        bool moves = false;
        for (int k = 0; k < 1100; ++k)
        {
            c.frame();
            moves = moves || c.bell.look.divisions != at;
        }
        drifted.push_back (moves);
    }
    for (std::size_t i = 1; i < drifted.size(); ++i)
        EXPECT_NE (drifted[i], drifted[i - 1]);
}

TEST (Divisions, FollowTheLayoutAndTheirLook)
{
    // Straight strips: 1, 2, 3 and 8; with a Look that a Scenes shows, a new one whenever it comes up
    Canvas c;
    addScenes (c);
    c.model.set ("bell", "layout", "spokes");
    c.model.addBlock ("d", "Divisions");
    c.model.connect ("d", 0, "Radius", 3);
    c.model.set ("scenes", "slot_1_looks", "1");
    c.model.set ("scenes", "slot_2_looks", "3");
    ASSERT_EQ (c.compile(), "");
    std::set<int> seen;
    c.frames (5);
    for (int i = 0; i < 60; ++i)
    {
        const float before = c.output ("d", 0).x;
        c.trigger ("slot2");
        c.frames (70);
        EXPECT_EQ (c.output ("d", 0).x, before) << "another Look came up";
        const float rested = c.output ("d", 0).x;
        c.trigger ("slot1");
        c.frames (70);
        EXPECT_NE (c.output ("d", 0).x, rested);
        seen.insert (static_cast<int> (c.bell.look.divisions));
    }
    EXPECT_EQ (seen, (std::set<int> { 1, 2, 3, 8 }));

    for (const auto& [key, bad] : std::map<std::string, const char*> { { "range", "0..5" }, { "never", "x" }, { "skip", "300" }, { "drift", "maybe" }, { "bars_per_step", "3" } })
    {
        c.model.set ("d", yup::String (key), bad);
        EXPECT_NE (c.compile().find (key), std::string::npos) << key;
        c.model.set ("d", yup::String (key), key == "drift" ? "off" : key == "bars_per_step" ? "2" : key == "never" ? "4" : "auto");
    }
    EXPECT_EQ (c.compile(), "");
}

TEST (Scenes, TheSameSeedGivesTheSameShow)
{
    const auto show = [] (std::uint64_t seed)
    {
        Canvas c;
        c.seed = seed;
        addScenes (c, true);
        c.model.set ("Radius", "peak", "change 0..1");
        c.model.addBlock ("d", "Divisions");
        c.model.set ("d", "drift", "on");
        for (const char* n : { "Radius", "Width", "Curve", "Brightness" })
        {
            c.model.connect ("d", 0, n, 3);
            c.model.set (n, "pattern", "change divisions*3, outward*3, inward");
        }
        EXPECT_EQ (c.compile(), "");
        std::vector<BellBytes> all;
        for (int i = 0; i < 3000; ++i)
        {
            if (i % 200 == 0)
                c.trigger (i % 600 == 0 ? "song" : i % 400 == 0 ? "slot1" : "slot2");
            c.inputs["slot1"].value = static_cast<float> (i % 50) / 50.0f;
            c.frame();
            all.push_back (c.bytes);
        }
        return all;
    };
    const auto a = show (5);
    EXPECT_EQ (a, show (5));
    EXPECT_NE (a, show (6));
}
