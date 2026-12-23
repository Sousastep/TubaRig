// SPDX-License-Identifier: GPL-2.0-or-later
#include "SceneBlocks.h"

#include "engine/visuals/DrawRow.h"
#include "engine/visuals/VisualBlocks.h"

#include <algorithm>
#include <bitset>
#include <cmath>
#include <cstdio>
#include <numbers>

namespace tubarig
{

namespace
{
using P = PortType;
using K = SettingSpec::Kind;

template <typename T>
BindingRegistry::Entry entry()
{
    static const std::string type = T().info().type;
    return { type.c_str(), [] { return std::make_shared<T>(); } };
}

SettingSpec rowSetting (const DrawRowSpec& r) { return { r.key, K::row, r.modes, 0, r.standard }; }

struct RowsData final : BlockData
{
    std::vector<DrawRow> rows;
};

/** The rows of a Look or a Palette, as drawn. */
template <int count>
class DrawnRows
{
public:
    /** Draws every row at first, later the ones that were edited, and those `wanted` says. */
    template <typename Wanted>
    void update (const RowsData& data, std::uint64_t seed, Wanted&& wanted) noexcept
    {
        if (! seeded)
            random.seed (seed);
        seeded = true;
        for (std::size_t i = 0; i < static_cast<std::size_t> (count); ++i)
        {
            const auto& row = data.rows[i];
            const bool edited = seen[i] != row.text;  // all of them at first
            seen[i] = row.text;
            if (! edited && ! wanted (row.mode))
                continue;
            from[i] = row.from.draw (random, fromPlace[i]);
            to[i] = row.isMoved() ? row.to.draw (random, toPlace[i]) : from[i];
        }
    }

    std::array<float, static_cast<std::size_t> (count)> from {}, to {};
    DrawRandom random;

private:
    std::array<int, static_cast<std::size_t> (count)> fromPlace = filled(), toPlace = filled();
    static constexpr std::array<int, static_cast<std::size_t> (count)> filled()
    {
        std::array<int, static_cast<std::size_t> (count)> a {};
        a.fill (-1);
        return a;
    }
    std::array<std::uint64_t, static_cast<std::size_t> (count)> seen {};
    bool seeded = false;
};

template <typename RowOf>
std::string configureRows (const BindingSettings& s, BlockConfig& c, int count, RowOf&& rowOf)
{
    auto data = std::make_shared<RowsData>();
    for (int i = 0; i < count; ++i)
    {
        const DrawRowSpec& spec = rowOf (i);
        DrawRow row;
        if (auto e = draw::parseRow (s.str (spec.key, spec.standard), spec, row); ! e.empty())
            return e;
        data->rows.push_back (std::move (row));
    }
    c.data = std::move (data);
    return {};
}

double wrapped (double phase) noexcept { return phase - std::floor (phase); }

double barsIn (const TickContext& ctx) noexcept { return static_cast<double> (ctx.dt) * ctx.tempo.bpm / (60.0 * std::max (1.0, ctx.tempo.beatsPerBar)); }

//==============================================================================
/** One picture with room for chance (PLAN_VFX §5): each parameter is fixed, drawn (per song, or at every
    change to this Look), or moved by a signal. `drive` is the slot's that shows it (LookCue); a wire on
    the inlet comes first. Shown without a Scenes, an unwired drive is full on. */
class LookBlock final : public BindingBlock
{
public:
    enum Input { drive, mod1, mod2, divisions, change };

    const BindingBlockInfo& info() const override
    {
        static const BindingBlockInfo i = []
        {
            BindingBlockInfo b { "Look",
                                 { { "drive", P::value }, { "mod_1", P::value }, { "mod_2", P::value }, { "divisions", P::value }, { "change", P::trigger } },
                                 { { "look", P::look } },
                                 { { "name", K::text, "", 0, "", true } },
                                 "a picture: each part fixed, drawn at random, or moved by a signal", "Looks" };
            for (int r = 0; r < numLookRows; ++r)
                b.settings.push_back (rowSetting (lookRow (r)));
            b.settings.push_back ({ "direction", K::choice, "as_set|with_divisions" });
            return b;
        }();
        return i;
    }

    std::string configure (const BindingSettings& s, BlockConfig& c) const override
    {
        c.num[0] = s.str ("direction", "as_set") == "with_divisions" ? 1.0f : 0.0f;
        return configureRows (s, c, numLookRows, lookRow);
    }

    void tick (const BlockConfig& c, const Signal* const* in, Signal* out, const TickContext& ctx) noexcept override
    {
        out[0].x = static_cast<float> (c.look);
        if (ctx.visuals == nullptr || c.look < 0 || c.data == nullptr)
            return;
        auto& look = ctx.visuals->looks[c.look];
        const auto& data = static_cast<const RowsData&> (*c.data);

        // From the Scenes, a frame ago. After an edit it is missing for a moment: go on as before
        const auto& cue = look.cue;
        if (cue.given)
            given = 0, lastDrive = cue.drive;
        else if (++given > 4)
            lastDrive = 1.0f;
        const bool byWire = in[change]->on(), changed = byWire || cue.change, song = byWire || (cue.change && cue.song != lastSong);
        if (cue.change)
            lastSong = cue.song;
        rows.update (data, c.seed, [&] (DrawRow::Mode m) { return m == DrawRow::Mode::perSong ? song : m != DrawRow::Mode::fixed && changed; });
        // Four arms are never drawn (encodeBell wouldn't send them either)
        for (auto* v : { &rows.from[rowDivisions], &rows.to[rowDivisions] })
            if (! data.rows[rowDivisions].isMoved() && data.rows[rowDivisions].mode != DrawRow::Mode::fixed && *v == 4.0f)
                *v = rows.random.below (2) == 0 ? 3.0f : 5.0f;

        const auto wired = [&] (Input i) { return (c.connected & (1u << i)) != 0; };
        const float driven = wired (drive) ? in[drive]->x : lastDrive;
        const auto value = [&] (int r)
        {
            const auto i = static_cast<std::size_t> (r);
            const auto mode = data.rows[i].mode;
            if (! data.rows[i].isMoved())
                return rows.from[i];
            const float by = mode == DrawRow::Mode::driven ? driven : mode == DrawRow::Mode::mod1 ? in[mod1]->x : in[mod2]->x;
            return rows.from[i] + (rows.to[i] - rows.from[i]) * std::clamp (by, 0.0f, 1.0f);
        };
        const float arms = wired (divisions) ? in[divisions]->x : value (rowDivisions);
        if (arms != lastArms)
            forward = lastArms == 0.0f || arms > lastArms;
        lastArms = arms;
        const double bars = barsIn (ctx), way = c.num[0] > 0.5f && ! forward ? -1.0 : 1.0;
        turned = wrapped (turned + bars * way * static_cast<double> (value (rowRotationSpeed)));
        shifted = wrapped (shifted + bars * static_cast<double> (value (rowGradientSpeed)));
        auto& s = look.state;
        s = {};
        s.brightness = value (rowBrightness);
        s.radius = value (rowRadius);
        s.width = value (rowWidth);
        s.curve = value (rowCurve);
        s.divisions = arms;
        s.rotation = static_cast<float> (turned);
        s.gradient = static_cast<float> (shifted);
        const float fade = value (rowFadeIn);
        s.fadeIn = std::max (0.0f, fade);
        s.fadeOut = std::max (0.0f, data.rows[rowFadeOut].mode == DrawRow::Mode::opposite ? -fade : value (rowFadeOut));
        s.peak = value (rowPeak);
        s.pattern = static_cast<int> (value (rowPattern));
    }

private:
    DrawnRows<numLookRows> rows;
    float lastDrive = 1.0f, lastArms = 0.0f;
    bool forward = true;
    int given = 0;
    std::uint32_t lastSong = 0;
    double turned = 0.0, shifted = 0.0;
};

//==============================================================================
/** Gives what passes through its colors: five values, fixed or random, drawn at first and at `draw`. */
class PaletteBlock final : public BindingBlock
{
public:
    const BindingBlockInfo& info() const override
    {
        static const BindingBlockInfo i = []
        {
            BindingBlockInfo b { "Palette", { { "look", P::look }, { "draw", P::trigger } }, { { "look", P::look } }, {},
                                 "gives a look its colors, drawn at random", "Looks" };
            for (int r = 0; r < numPaletteRows; ++r)
                b.settings.push_back (rowSetting (paletteRow (r)));
            return b;
        }();
        return i;
    }

    std::string configure (const BindingSettings& s, BlockConfig& c) const override { return configureRows (s, c, numPaletteRows, paletteRow); }

    void tick (const BlockConfig& c, const Signal* const* in, Signal* out, const TickContext& ctx) noexcept override
    {
        out[0].x = static_cast<float> (c.look);
        if (ctx.visuals == nullptr || c.look < 0 || c.data == nullptr)
            return;
        const bool now = in[1]->on();
        rows.update (static_cast<const RowsData&> (*c.data), c.seed, [now] (DrawRow::Mode m) { return now && m != DrawRow::Mode::fixed; });
        auto& look = ctx.visuals->looks[c.look];
        look.state = {};
        if ((c.connected & 1u) != 0)
        {
            auto& from = ctx.visuals->looks[in[0]->index()];
            look.state = from.state;
            from.cue = look.cue;  // before a Scenes: what it asks for is meant for the Look
        }
        else
        {
            look.state.brightness = 0.0f;
        }
        look.state.hue = rows.from[rowHue];
        look.state.hueSpan = rows.from[rowHueSpan];
        look.state.volume = rows.from[rowVolume];
        look.state.volumeSwing = rows.from[rowVolumeSwing];
        look.state.saturation = rows.from[rowSaturation];
    }

private:
    DrawnRows<numPaletteRows> rows;
};

//==============================================================================
constexpr int maxDivisions = 255;
constexpr const char* fibonacci = "8, 13, 21, 34, 55, 89, 144, 233";

struct DivisionsData final : BlockData
{
    std::bitset<maxDivisions + 1> range, never, skip;
    std::uint64_t text = 0;  // of the three
    int drift = 0;  // 0 off, 1 on, 2 every other pick
    double barsPerStep = 2.0;  // 0: any, drawn with each pick

    bool allowed (int n, bool angle) const { return n >= 1 && n <= maxDivisions && range[static_cast<std::size_t> (n)] && ! (angle && (never[static_cast<std::size_t> (n)] || skip[static_cast<std::size_t> (n)])); }
    bool isNever (int n) const { return n >= 1 && n <= maxDivisions && never[static_cast<std::size_t> (n)]; }
};

/** Picks how many arms (PLAN_VFX §2.5): whole numbers, at random, and lets them drift from one to the
    next. With the angle mask it stays off the Never numbers, half a step around them included: a drift
    turns around before one; and it neither picks nor rests on a Skip number. */
class DivisionsBlock final : public BindingBlock
{
public:
    const BindingBlockInfo& info() const override
    {
        static const BindingBlockInfo i { "Divisions", { { "pick", P::trigger } }, { { "divisions", P::value } },
                                          { { "range", K::text, "", 0, "auto", true }, { "never", K::text, "", 0, "4" }, { "skip", K::text, "", 0, "auto" },
                                            { "drift", K::choice, "off|on|every_other" }, { "bars_per_step", K::choice, "1|2|4|8|any", 0, "2" } },
                                          "how many arms: picked at random, never a swastika", "Looks" };
        return i;
    }

    std::string configure (const BindingSettings& s, BlockConfig& c) const override
    {
        auto d = std::make_shared<DivisionsData>();
        // The bell's LED Bell block decides what auto means (visuals::compile fills these in)
        const bool spokes = s.str (layoutKey, "spiral") == "spokes";
        const int strips = std::clamp (static_cast<int> (s.num (stripsKey, 8.0f)), 1, 64);
        auto range = s.str ("range", "auto"), skip = s.str ("skip", "auto");
        if (range == "auto")
            range = spokes ? "1.." + std::to_string (std::max (1, strips / 2)) + ", " + std::to_string (strips) : "1..252";
        if (skip == "auto")
            skip = spokes ? "none" : fibonacci;
        if (auto e = read (range, "range", d->range); ! e.empty())
            return e;
        if (auto e = read (s.str ("never", "4"), "never", d->never); ! e.empty())
            return e;
        if (auto e = read (skip, "skip", d->skip); ! e.empty())
            return e;
        d->never[4] = true;  // on every bell
        if (d->range.none())
            return "range: no number in it";
        const auto drift = s.str ("drift", "off"), bars = s.str ("bars_per_step", "2");
        d->drift = drift == "on" ? 1 : drift == "every_other" ? 2 : 0;
        if (d->drift == 0 && drift != "off")
            return "drift: off, on or every_other";
        d->barsPerStep = bars == "1" ? 1.0 : bars == "2" ? 2.0 : bars == "4" ? 4.0 : bars == "8" ? 8.0 : 0.0;
        if (d->barsPerStep == 0.0 && bars != "any")
            return "bars_per_step: 1, 2, 4, 8 or any";
        d->text = draw::textHash (d->range.to_string() + d->never.to_string() + d->skip.to_string());
        c.data = std::move (d);
        return {};
    }

    void tick (const BlockConfig& c, const Signal* const* in, Signal* out, const TickContext& ctx) noexcept override
    {
        if (c.data == nullptr)
            return;
        const auto& d = static_cast<const DivisionsData&> (*c.data);
        const bool angle = ctx.visuals == nullptr || ctx.visuals->mask == BellMask::angle;
        bool pick = in[0]->on() || lists != d.text;
        if (lists == 0)
            random.seed (c.seed);
        lists = d.text;
        if (ctx.visuals != nullptr)
            for (int i = 0; i < ctx.visuals->numLooks && i < 32 && ! pick; ++i)
                pick = (c.looks == 0 || (c.looks & (1u << i)) != 0) && ctx.visuals->looks[i].cue.change;
        // The mask changed under it: from where it is it might rest on, or pass, one it mustn't
        pick = pick || (angle && ! wasAngle && (! d.allowed (from, true) || ! d.allowed (to, true) || blocked (d, from, to)));
        wasAngle = angle;

        if (pick)
        {
            from = to = choose (d, angle);
            other = ! other;
            if (d.barsPerStep == 0.0)
                anyBars = static_cast<double> (1 << random.below (4));
        }
        const bool drifting = d.drift == 1 || (d.drift == 2 && ! other);
        const double bars = d.barsPerStep > 0.0 ? d.barsPerStep : anyBars;
        if (bars != lastBars)
        {
            wasPlaying = false;  // its lines are counted in other steps: the next one begins a drift
            phase = 0.0;
        }
        lastBars = bars;
        if (passedLine (ctx, bars))
        {
            from = to;
            to = drifting ? next (d, angle) : from;
        }
        const auto p = static_cast<float> (phase);
        // It lingers near the whole numbers, where the arms are clean, and hurries in between
        const float eased = angle ? std::clamp (p * p * p * (p * (p * 6.0f - 15.0f) + 10.0f), 0.0f, 1.0f) : p;
        out[0].x = static_cast<float> (from) + static_cast<float> (to - from) * eased;
    }

    static constexpr const char *layoutKey = "_layout", *stripsKey = "_strips";

private:
    static std::string read (const std::string& text, const char* key, std::bitset<maxDivisions + 1>& set)
    {
        if (text == "none" || text.find_first_not_of (' ') == std::string::npos)
            return {};
        static constexpr DrawRowSpec whole { "", "", "", "", "", "", true };
        for (std::size_t at = 0; at <= text.size();)
        {
            const auto comma = std::min (text.find (',', at), text.size());
            DrawTerm t;
            if (auto e = draw::parseTerm (text.substr (at, comma - at), whole, t); ! e.empty())
                return std::string (key) + ": " + e;
            const float low = t.range ? t.low : t.places.front(), high = t.range ? t.high : low;
            if (low < 1.0f || high > static_cast<float> (maxDivisions))
                return std::string (key) + ": numbers from 1 to 255";
            for (int n = static_cast<int> (low); n <= static_cast<int> (high); ++n)
                set[static_cast<std::size_t> (n)] = true;
            at = comma + 1;
        }
        return {};
    }

    int choose (const DivisionsData& d, bool angle) noexcept
    {
        int count = 0;
        for (int n = 1; n <= maxDivisions; ++n)
            count += d.allowed (n, angle) ? 1 : 0;
        if (count == 0)
            return 3;
        const bool repeat = count > 1 && d.allowed (to, angle);  // not the same one again
        int k = random.below (repeat ? count - 1 : count);
        for (int n = 1; n <= maxDivisions; ++n)
            if (d.allowed (n, angle) && ! (repeat && n == to) && k-- == 0)
                return n;
        return 3;
    }

    static bool blocked (const DivisionsData& d, int a, int b) noexcept
    {
        for (int n = std::min (a, b); n <= std::max (a, b); ++n)
            if (d.isNever (n))
                return true;
        return false;
    }

    /** The next number to drift to: on in its direction, else back; where it is if there is none. */
    int next (const DivisionsData& d, bool angle) noexcept
    {
        for (int tries = 0; tries < 2; ++tries, direction = -direction)
            for (int n = from + direction; n >= 1 && n <= maxDivisions && ! (angle && d.isNever (n)); n += direction)
                if (d.allowed (n, angle))
                    return n;
        return from;
    }

    /** Moves the phase on; true when a step begins (a bar line, every barsPerStep bars). While the
        transport stands still it goes on by the tempo. */
    bool passedLine (const TickContext& ctx, double bars) noexcept
    {
        double now = phase;
        bool line = false;
        if (ctx.tempo.playing)
        {
            const double at = ctx.tempo.beatAtBlockStart / std::max (1.0, ctx.tempo.beatsPerBar) / bars;
            now = wrapped (at);
            line = wasPlaying ? std::floor (at) != lastLine : now < phase;
            lastLine = std::floor (at);
        }
        else
        {
            now += barsIn (ctx) / bars;
            line = now >= 1.0;
            now = wrapped (now);
        }
        wasPlaying = ctx.tempo.playing;
        phase = now;
        return line;
    }

    DrawRandom random;
    std::uint64_t lists = 0;
    int from = 3, to = 3, direction = 1;
    bool other = false, wasAngle = true, wasPlaying = false;
    double phase = 0.0, lastLine = 0.0, anyBars = 2.0, lastBars = 0.0;
};

//==============================================================================
constexpr const char *slotKeys[] = { "slot_1", "slot_2", "slot_3", "slot_4" }, *looksKeys[] = { "slot_1_looks", "slot_2_looks", "slot_3_looks", "slot_4_looks" },
                     *lockKeys[] = { "slot_1_lock", "slot_2_lock", "slot_3_lock", "slot_4_lock" };

/** Which Look, and when (PLAN_VFX §2.2, §2.3). Every slot has a Look for the whole song, drawn from the
    ones ticked for it; `show` brings the slot up, through black. */
class ScenesBlock final : public BindingBlock
{
public:
    enum Num { fadeOutS, fadeInS, idleFadeS, idleDarkS, glideS, shapeGlideS, differ, ticks, locks = ticks + scenes::numSlots };
    static constexpr int numSlots = scenes::numSlots, numLooks = scenes::numLooks, idleInput = scenes::idleLook - scenes::firstLook;

    const BindingBlockInfo& info() const override
    {
        static const BindingBlockInfo i = []
        {
            BindingBlockInfo b { "Scenes",
                                 { { "new_song", P::trigger }, { "idle", P::gate }, { "show_1", P::trigger }, { "drive_1", P::value }, { "show_2", P::trigger }, { "drive_2", P::value },
                                   { "show_3", P::trigger }, { "drive_3", P::value }, { "show_4", P::trigger }, { "drive_4", P::value }, { "look_1", P::look }, { "look_2", P::look },
                                   { "look_3", P::look }, { "look_4", P::look }, { "look_5", P::look }, { "look_6", P::look }, { "idle_look", P::look } },
                                 { { "look", P::look }, { "changed", P::trigger }, { "song", P::trigger }, { "showing", P::index } },
                                 {}, "draws a Look for each slot, and shows the one that plays", "Looks" };
            for (const auto* key : slotKeys)
                b.settings.push_back ({ key, K::slot });
            b.settings.push_back ({ "neighbors_differ", K::choice, "yes|no" });
            b.settings.push_back ({ "draw_again", K::button });
            b.settings.push_back ({ "fade_out_ms", K::number, "", 100.0f });
            b.settings.push_back ({ "fade_in_ms", K::number, "", 100.0f });
            b.settings.push_back ({ "idle_fade_ms", K::number, "", 100.0f });
            b.settings.push_back ({ "idle_dark_ms", K::number, "", 0.0f });
            b.settings.push_back ({ "glide_ms", K::number, "", 700.0f });
            b.settings.push_back ({ "shape_glide_s", K::number, "", 3.0f });
            for (int s = 0; s < numSlots; ++s)
                b.settings.push_back (rowSetting (patternRow (s)));
            for (int s = 0; s < numSlots; ++s)
            {
                b.settings.push_back ({ looksKeys[s], K::hidden, "", 0, "all" });
                b.settings.push_back ({ lockKeys[s], K::hidden, "", 0, "0" });
            }
            return b;
        }();
        return i;
    }

    std::string configure (const BindingSettings& s, BlockConfig& c) const override
    {
        const auto seconds = [&] (const char* key, float def, float scale) { return std::clamp (s.num (key, def) * scale, 0.0f, 60.0f); };
        c.num[fadeOutS] = seconds ("fade_out_ms", 100.0f, 0.001f);
        c.num[fadeInS] = seconds ("fade_in_ms", 100.0f, 0.001f);
        c.num[idleFadeS] = seconds ("idle_fade_ms", 100.0f, 0.001f);
        c.num[idleDarkS] = seconds ("idle_dark_ms", 0.0f, 0.001f);
        c.num[glideS] = seconds ("glide_ms", 700.0f, 0.001f);
        c.num[shapeGlideS] = seconds ("shape_glide_s", 3.0f, 1.0f);
        c.num[differ] = s.str ("neighbors_differ", "yes") == "no" ? 0.0f : 1.0f;
        for (int i = 0; i < numSlots; ++i)
        {
            c.num[static_cast<std::size_t> (ticks + i)] = static_cast<float> (scenes::ticksFrom (s.str (looksKeys[i], "all")));
            c.num[static_cast<std::size_t> (locks + i)] = std::clamp (std::round (s.num (lockKeys[i], 0.0f)), 0.0f, static_cast<float> (numLooks));
        }
        return configureRows (s, c, numSlots, patternRow);
    }

    void press() noexcept override { pressed = true; }

    void tick (const BlockConfig& c, const Signal* const* in, Signal* out, const TickContext& ctx) noexcept override
    {
        out[0].x = static_cast<float> (c.look);
        out[1].x = out[2].x = 0.0f;
        if (ctx.visuals == nullptr || c.look < 0 || c.data == nullptr)
            return;
        if (! started)
            random.seed (c.seed);
        auto* looks = ctx.visuals->looks;
        const auto wired = [&] (int input) { return (c.connected & (1u << input)) != 0; };

        // Every slot's Look
        const bool song = in[scenes::newSong]->on();
        if (song || pressed || ! started)
            drawAll (c);
        else
            keepAllowed (c);
        bool again = false, songNow = false;
        if (song)
        {
            ++songs;
            again = shown.slot > 0;
            songNow = shown.slot <= 0;  // nothing to hide it behind
            songPending = ! songNow;
        }
        redraw = redraw || again || (pressed && shown.slot > 0);
        pressed = false;

        // Who is to be seen: the last one asked for
        int asked = wanted;
        const bool idleNow = in[scenes::idle]->on();
        if (idleNow && ! wasIdle)
            asked = 0;
        wasIdle = idleNow;
        for (int s = 0; s < numSlots; ++s)
            if (in[scenes::firstSlot + 2 * s]->on())
                asked = s + 1;
        if (lookOf (c, asked) < 0)
            asked = lookOf (c, wanted) >= 0 ? wanted : firstWithLook (c);
        if (asked != wanted)
        {
            if (wanted <= 0 || asked <= 0)
                glide = 1.0f;  // from or to idle there is nothing to glide between
            else
            {
                glideFrom = glide < 1.0f ? -1 : wanted;
                heldDrive = drive;
                glide = 0.0f;
            }
            wanted = asked;
        }

        // The signal that moves the Look: the slot's, reached in a glide
        const auto driveOf = [&] (int slot) { return slot > 0 ? in[scenes::firstSlot + 2 * (slot - 1) + 1]->x : 0.0f; };
        glide = c.num[glideS] > 0.0f ? std::min (1.0f, glide + ctx.dt / c.num[glideS]) : 1.0f;
        const float to = driveOf (wanted), from = glideFrom > 0 ? driveOf (glideFrom) : heldDrive;
        drive = glide >= 1.0f ? to : from + (to - from) * (0.5f - 0.5f * std::cos (std::numbers::pi_v<float> * glide));

        // Through black to another Look
        const Shown target { wanted, lookOf (c, wanted) };
        const bool mustChange = redraw || ! (target == shown);
        bool changed = false;
        if (! started)
        {
            changed = true;
            started = true;
        }
        else if (black > 0 || (dark > 0.0f && ! mustChange))
        {
            level = 0.0f;
            black = std::max (0, black - 1);
            dark -= ctx.dt;
        }
        else if (mustChange)
        {
            const float s = c.num[target.slot == 0 ? idleFadeS : fadeOutS];
            level -= s > 0.0f ? ctx.dt / s : 1.0f;
            changed = level <= 0.0f;
        }
        else
        {
            const float s = c.num[shown.slot == 0 ? idleFadeS : fadeInS];
            level += s > 0.0f ? ctx.dt / s : 1.0f;
        }
        level = std::clamp (level, 0.0f, 1.0f);
        if (changed)
        {
            shown = target;
            redraw = false;
            black = blackFrames;
            dark = shown.slot == 0 ? c.num[idleDarkS] : 0.0f;
            songNow = songNow || songPending;
            songPending = false;
            level = 0.0f;
        }

        // What the Looks are told; they read it at the next frame
        for (int l = 0; l <= numLooks; ++l)
            if (wired (scenes::firstLook + l))
                looks[in[scenes::firstLook + l]->index()].cue = { true, false, drive, songs };
        auto& s = looks[c.look].state;
        s = {};
        s.brightness = 0.0f;
        if (shown.look >= 0 && wired (scenes::firstLook + shown.look))
        {
            auto& look = looks[in[scenes::firstLook + shown.look]->index()];
            look.cue.change = changed;
            s = look.state;
            // The slot may have its own way for the colors to run
            const auto& data = static_cast<const RowsData&> (*c.data);
            const bool newSong = songs != patternSongs;
            patternSongs = songs;
            patterns.update (data, c.seed + 1, [&] (DrawRow::Mode m) { return m == DrawRow::Mode::perSong ? newSong : m == DrawRow::Mode::everyChange && changed; });
            if (const auto i = static_cast<std::size_t> (shown.slot - 1); shown.slot > 0 && data.rows[i].mode != DrawRow::Mode::look)
                s.pattern = static_cast<int> (patterns.from[i]);
            s.brightness = std::clamp (s.brightness, 0.0f, 1.0f) * level;
            glideShape (s, changed, ctx.dt, c.num[shapeGlideS]);
        }
        out[1].x = changed ? 1.0f : 0.0f;
        out[2].x = songNow ? 1.0f : 0.0f;
        scenes::Status status;
        status.slot = shown.slot;
        for (int i = 0; i < numSlots; ++i)
            status.drawn[static_cast<std::size_t> (i)] = drawn[static_cast<std::size_t> (i)] + 1;
        out[3] = scenes::pack (status);
    }

private:
    struct Shown
    {
        int slot = -1, look = -1;  // look: from 0; idleInput = the idle look
        bool operator== (const Shown&) const = default;
    };
    /** Long enough for a new Look's draws to arrive, through a Palette or two before the Scenes. */
    static constexpr int blackFrames = 4;

    static unsigned wiredLooks (const BlockConfig& c) noexcept { return (c.connected >> scenes::firstLook) & ((1u << numLooks) - 1u); }
    static unsigned allowed (const BlockConfig& c, int slot) noexcept
    {
        // A slot nothing is wired to takes no part
        const bool used = ((c.connected >> (scenes::firstSlot + 2 * slot)) & 3u) != 0;
        return used ? static_cast<unsigned> (c.num[static_cast<std::size_t> (ticks + slot)]) & wiredLooks (c) : 0u;
    }
    /** From 0; -1 = not locked. A lock on a look that isn't there or isn't ticked doesn't hold. */
    static int lockOf (const BlockConfig& c, int slot) noexcept
    {
        const int l = static_cast<int> (c.num[static_cast<std::size_t> (locks + slot)]) - 1;
        return l >= 0 && (allowed (c, slot) & (1u << l)) != 0 ? l : -1;
    }

    int pickFrom (unsigned from) noexcept
    {
        int count = 0;
        for (int l = 0; l < numLooks; ++l)
            count += (from >> l) & 1u ? 1 : 0;
        int k = random.below (count);
        for (int l = 0; l < numLooks; ++l)
            if (((from >> l) & 1u) != 0 && k-- == 0)
                return l;
        return -1;
    }
    static unsigned bit (int look) noexcept { return look >= 0 ? 1u << look : 0u; }

    /** A look for one slot, unlike its neighbors' where that is possible. If it can be unlike only one: `after`
        when `before` is only the song before's. */
    int choose (const BlockConfig& c, int slot, int before, int after, bool newSong) noexcept
    {
        const auto all = allowed (c, slot);
        if (const int l = lockOf (c, slot); l >= 0)
            return l;
        if (c.num[differ] > 0.5f)
        {
            if (const auto best = all & ~bit (before) & ~bit (after); best != 0)
                return pickFrom (best);
            if (const auto good = all & ~bit (newSong ? after : before); good != 0)
                return pickFrom (good);
        }
        return pickFrom (all);
    }

    int nextSlot (const BlockConfig& c, int slot) const noexcept
    {
        for (int s = slot + 1; s < numSlots; ++s)
            if (allowed (c, s) != 0)
                return s;
        return -1;
    }

    /** In order, each unlike the one before; the first unlike the last of the song before. */
    void drawAll (const BlockConfig& c) noexcept
    {
        bool first = true;
        for (int s = 0; s < numSlots; ++s)
        {
            auto& d = drawn[static_cast<std::size_t> (s)];
            d = -1;
            if (allowed (c, s) == 0)
                continue;
            const int after = nextSlot (c, s);
            d = choose (c, s, last, after >= 0 ? lockOf (c, after) : -1, first);
            last = d;
            first = false;
        }
    }

    /** After an edit: a slot whose look is gone, unticked or locked to another gets a new one; the others keep theirs. */
    void keepAllowed (const BlockConfig& c) noexcept
    {
        int before = -1;
        for (int s = 0; s < numSlots; ++s)
        {
            auto& d = drawn[static_cast<std::size_t> (s)];
            const auto all = allowed (c, s);
            const int lock = lockOf (c, s);
            if (all == 0)
                d = -1;
            else if (lock >= 0)
                d = lock;
            else if (d < 0 || (all & bit (d)) == 0)
            {
                const int after = nextSlot (c, s);
                d = choose (c, s, before, after >= 0 ? drawn[static_cast<std::size_t> (after)] : -1, false);
            }
            before = d >= 0 ? d : before;
        }
        last = before >= 0 ? before : last;
    }

    int lookOf (const BlockConfig& c, int slot) const noexcept
    {
        if (slot == 0)
            return (c.connected & (1u << scenes::idleLook)) != 0 ? idleInput : -1;
        return slot > 0 ? drawn[static_cast<std::size_t> (slot - 1)] : -1;
    }
    int firstWithLook (const BlockConfig& c) const noexcept
    {
        for (int s = 0; s <= numSlots; ++s)
            if (lookOf (c, s) >= 0)
                return s;
        return -1;
    }

    /** The arms' fades reach a new Look's slowly. */
    void glideShape (BellState& s, bool changed, float dt, float seconds) noexcept
    {
        if (changed)
        {
            shapeFrom = shape;
            shapeAt = hasShape ? 0.0f : 1.0f;
            hasShape = true;
        }
        shapeAt = seconds > 0.0f ? std::min (1.0f, shapeAt + dt / seconds) : 1.0f;
        const std::array<float, 3> to { s.fadeIn, s.fadeOut, s.peak };
        for (std::size_t i = 0; i < to.size(); ++i)
            shape[i] = shapeAt >= 1.0f ? to[i] : shapeFrom[i] + (to[i] - shapeFrom[i]) * shapeAt;
        s.fadeIn = shape[0];
        s.fadeOut = shape[1];
        s.peak = shape[2];
    }

    DrawRandom random;
    DrawnRows<numPatternRows> patterns;
    static_assert (numPatternRows == numSlots);
    std::uint32_t patternSongs = 0;
    std::array<int, static_cast<std::size_t> (numSlots)> drawn { -1, -1, -1, -1 };
    int last = -1;
    Shown shown;
    int wanted = -1, black = 0, glideFrom = -1;
    float level = 0.0f, dark = 0.0f, glide = 1.0f, drive = 0.0f, heldDrive = 0.0f, shapeAt = 1.0f;
    std::array<float, 3> shape {}, shapeFrom {};
    std::uint32_t songs = 1;
    bool started = false, wasIdle = false, redraw = false, songPending = false, pressed = false, hasShape = false;
};
} // namespace

std::vector<BindingRegistry::Entry> sceneEntries()
{
    return { entry<LookBlock>(), entry<ScenesBlock>(), entry<DivisionsBlock>(), entry<PaletteBlock>() };
}

namespace scenes
{

unsigned ticksFrom (const std::string& text)
{
    if (text.empty() || text == "all")
        return (1u << numLooks) - 1u;
    unsigned ticks = 0;
    for (const char ch : text)
        if (ch >= '1' && ch < '1' + numLooks)
            ticks |= 1u << (ch - '1');
    return ticks;
}

std::string ticksText (unsigned ticks)
{
    std::string text;
    for (int l = 0; l < numLooks; ++l)
        if (((ticks >> l) & 1u) != 0)
            text += (text.empty() ? "" : ",") + std::to_string (l + 1);
    return text.empty() ? "none" : text;
}

Signal pack (const Status& status) noexcept
{
    int all = 0;
    for (const int d : status.drawn)
        all = all * (numLooks + 1) + d;
    return { static_cast<float> (status.slot), static_cast<float> (all) };
}

Status unpack (Signal signal) noexcept
{
    Status status;
    status.slot = signal.index();
    int all = static_cast<int> (signal.y);
    for (auto it = status.drawn.rbegin(); it != status.drawn.rend(); ++it, all /= numLooks + 1)
        *it = all % (numLooks + 1);
    return status;
}

} // namespace scenes

} // namespace tubarig
