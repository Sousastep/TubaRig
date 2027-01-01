// SPDX-License-Identifier: GPL-2.0-or-later
// The tempo binding blocks (PLAN_TEMPO §1.5, 8c). They read the engine's clock over the device
// block (TickContext::tempo, before the bindings' own commands) and the last block's tuba
// analysis (TickContext::analysis); TapTempo and Transport send commands that the Engine
// applies before the block's audio, so they take effect on its sample 0.
#include "TempoBindingBlocks.h"

#include "engine/core/Subdivision.h"
#include "engine/dsp/TempoSync.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace tubarig
{

namespace
{
using P = PortType;
using K = SettingSpec::Kind;

constexpr double twoPi = 6.283185307179586476925286766559;

/** An event at beat e starts on the first sample whose position is >= e - tieBeats (as in
    TempoClock), so events that fall exactly on a sample start there. */
constexpr double tieBeats = 1.0e-9;

double frac (double x) noexcept { return x - std::floor (x); }

int choice (const BindingSettings& s, const char* key, std::initializer_list<const char*> names, const char* fallback, std::string& error)
{
    const auto v = s.str (key, fallback);
    int i = 0;
    for (const auto* n : names)
    {
        if (v == n)
            return i;
        ++i;
    }
    error = std::string (key) + ": unknown value '" + v + "'";
    return 0;
}

int subdivisionSetting (const BindingSettings& s, const char* key, const char* fallback, std::string& error)
{
    const auto v = s.str (key, fallback);
    for (int i = 0; i < numSubdivisions; ++i)
        if (v == subdivisions[i].name)
            return i;
    error = std::string (key) + ": unknown subdivision '" + v + "'";
    return 0;
}

/** Whether an event of a grid starts within a tick: lo and hi are the positions of the sample
    before the tick and of its last sample. The events are at k * period and k * period + offB
    (0 < offB <= period). */
bool eventIn (double lo, double hi, double period, double offB) noexcept
{
    const double x = lo + tieBeats, y = hi + tieBeats;
    const double base = std::floor (x / period) * period;
    for (const double e : { base, base + offB, base + period })
        if (e > x)
            return e <= y;
    return false;
}

#define TUBARIG_BINDING_INFO(...)                 \
    const BindingBlockInfo& info() const override \
    {                                             \
        static const BindingBlockInfo i { __VA_ARGS__ }; \
        return i;                                 \
    }

//==============================================================================
/** One engine signal, chosen by `signal`: out `value` (its number) and `trigger` (its event).
    tempo (BPM); beat_phase / bar_phase (0..1 at the block start; trigger on each beat / bar);
    beat / bar (triggers, value 1 on them); playing (transport Gate; trigger on play);
    envelope (tuba level over -60..0 dBFS -> 0..1); pitch_hz; pitch_conf (0..1); onset (trigger on each tongued attack). The analysis
    signals are the previous device block's (the bindings run before the block's audio). */
class EngineInputBlock final : public BindingBlock
{
public:
    enum Source { tempo, beatPhase, barPhase, beat, bar, playing, envelope, pitchHz, pitchConf, onset };

    TUBARIG_BINDING_INFO ("EngineInput", {}, { { "value", P::value }, { "trigger", P::trigger } },
                          { { "signal", K::choice, "tempo|beat_phase|bar_phase|beat|bar|playing|envelope|pitch_hz|pitch_conf|onset", 0, "", true } },
                          "the engine's tempo or tuba analysis: its value, and a trigger on its event", "Tempo")

    std::string configure (const BindingSettings& s, BlockConfig& c) const override
    {
        std::string e;
        c.num[0] = static_cast<float> (choice (s, "signal",
                                               { "tempo", "beat_phase", "bar_phase", "beat", "bar", "playing", "envelope", "pitch_hz", "pitch_conf", "onset" },
                                               "tempo", e));
        return e;
    }

    void tick (const BlockConfig& c, const Signal* const*, Signal* out, const TickContext& ctx) noexcept override
    {
        const auto& t = ctx.tempo;
        const auto& a = ctx.analysis;
        double v = 0.0;
        bool fire = false;
        switch (static_cast<int> (c.num[0]))
        {
            case tempo: v = t.bpm; break;
            case beatPhase:
                v = frac (t.beatAtBlockStart);
                fire = t.beatSample >= 0;
                break;
            case barPhase:
                v = frac (t.beatAtBlockStart / t.beatsPerBar);
                fire = t.barSample >= 0;
                break;
            case beat:
                fire = t.beatSample >= 0;
                v = fire ? 1.0 : 0.0;
                break;
            case bar:
                fire = t.barSample >= 0;
                v = fire ? 1.0 : 0.0;
                break;
            case playing: v = t.playing ? 1.0 : 0.0; break;
            case envelope:
            {
                const double db = 20.0 * std::log10 (std::max (static_cast<double> (a.envelope), 1.0e-6));
                v = std::clamp ((db + 60.0) / 60.0, 0.0, 1.0);
                break;
            }
            case pitchHz: v = static_cast<double> (a.pitchHz); break;
            case pitchConf: v = static_cast<double> (a.confidence); break;
            default:
                fire = a.onset >= 0;
                v = fire ? 1.0 : 0.0;
                break;
        }

        // A gate fires on its rising edge (not on the first tick: that's no event)
        const int src = static_cast<int> (c.num[0]);
        if (src == playing)
        {
            const bool on = v > 0.5;
            fire = started && on && ! wasOn;
            wasOn = on;
        }
        started = true;
        out[0].x = static_cast<float> (v);
        out[1].x = fire ? 1.0f : 0.0f;
    }

private:
    bool wasOn = false, started = false;
};

//==============================================================================
/** Taps set the engine tempo: two or more taps within `timeout_s` give the average interval of
    the last `max_taps` (2..16, default 4), or their trimmed mean if `average` is trimmed_mean
    (as in SousaFX's jb.tap_tempo: the shortest and longest quarter of the intervals, at least one
    of each, are left out; one or two intervals are averaged as they are), rounded to a whole BPM if `round_bpm`, clamped to
    20..300. Like the toolbar's Tap, the run's first tap becomes the nearest bar line and each
    tap since the next beat, so the taps set beat 1. Out `bpm` (the engine tempo; the new one on
    the tick of a tap) and `tapped` (every tap). Taps are timed to the device block. */
class TapTempoBlock final : public BindingBlock
{
public:
    static constexpr int maxTaps = 16;

    TUBARIG_BINDING_INFO ("TapTempo", { { "tap", P::trigger } }, { { "bpm", P::value }, { "tapped", P::trigger } },
                          { { "round_bpm", K::number, "", 0.0f }, { "timeout_s", K::number, "", 2.0f }, { "max_taps", K::number, "", 4.0f },
                            { "average", K::choice, "mean|trimmed_mean" } },
                          "taps set the engine tempo (average of the last max_taps) and beat 1", "Tempo")

    std::string configure (const BindingSettings& s, BlockConfig& c) const override
    {
        c.num[0] = s.num ("round_bpm", 0.0f) > 0.5f ? 1.0f : 0.0f;
        c.num[1] = std::clamp (s.num ("timeout_s", 2.0f), 0.1f, 10.0f);
        c.num[2] = std::clamp (std::round (s.num ("max_taps", 4.0f)), 2.0f, static_cast<float> (maxTaps));
        std::string e;
        c.num[3] = static_cast<float> (choice (s, "average", { "mean", "trimmed_mean" }, "mean", e));
        return e;
    }

    void tick (const BlockConfig& c, const Signal* const* in, Signal* out, const TickContext& ctx) noexcept override
    {
        double newBpm = 0.0;
        out[1].x = 0.0f;
        if (in[0]->on())
        {
            out[1].x = 1.0f;
            const double now = ctx.time;
            if (count == 0 || now - times[static_cast<std::size_t> (count - 1)] > static_cast<double> (c.num[1]))
            {
                // A new run: its first tap is the nearest bar line
                count = runTaps = 0;
                const double bar = ctx.tempo.beatsPerBar;
                runFirstBeat = std::max (0.0, std::round (ctx.tempo.beatAtBlockStart / bar) * bar);
            }
            const int keep = static_cast<int> (c.num[2]);
            if (count >= keep)
            {
                const int drop = count - keep + 1;
                std::copy (times.begin() + drop, times.begin() + count, times.begin());
                count -= drop;
            }
            times[static_cast<std::size_t> (count++)] = now;
            ++runTaps;

            const double interval = averageInterval (c.num[3] > 0.5f);
            if (interval > 0.0)
            {
                newBpm = 60.0 / interval;
                if (c.num[0] > 0.5f)
                    newBpm = std::round (newBpm);
                newBpm = std::clamp (newBpm, minBpm, maxBpm);
                ctx.sendTempo ({ TempoCommand::Type::setBpm, newBpm });
                ctx.sendTempo ({ TempoCommand::Type::setBeatPosition, runFirstBeat + static_cast<double> (runTaps - 1) });
            }
        }
        out[0].x = static_cast<float> (newBpm > 0.0 ? newBpm : ctx.tempo.bpm);
    }

private:
    /** Seconds between the kept taps; 0 with fewer than two. */
    double averageInterval (bool trimmed) const noexcept
    {
        const int intervals = count - 1;
        if (intervals < 1)
            return 0.0;
        if (! trimmed || intervals < 3)
            return (times[static_cast<std::size_t> (count - 1)] - times[0]) / static_cast<double> (intervals);

        std::array<double, maxTaps> sorted {};
        for (std::size_t i = 0; i < static_cast<std::size_t> (intervals); ++i)
            sorted[i] = times[i + 1] - times[i];
        std::sort (sorted.begin(), sorted.begin() + intervals);
        const int trim = std::max (1, intervals / 4);
        double sum = 0.0;
        for (int i = trim; i < intervals - trim; ++i)
            sum += sorted[static_cast<std::size_t> (i)];
        return sum / static_cast<double> (intervals - 2 * trim);
    }

    std::array<double, maxTaps> times {};
    int count = 0, runTaps = 0;
    double runFirstBeat = 0.0;
};

//==============================================================================
/** Index into a note-length table -> its length at the engine tempo: `ms`, `hz` (repeats per
    second), `beats` (quarter notes), and `subdiv` (its index in the full table, the value a
    synced param's `subdiv` takes). `table`: all (the 19 entries, PLAN_TEMPO §1.3), straight,
    dotted, triplet, quintuplet (longest first). `offset` is added to the index; out of range
    clamps to the table. */
class SubdivisionBlock final : public BindingBlock
{
public:
    TUBARIG_BINDING_INFO ("Subdivision", { { "index", P::index } }, { { "ms", P::value }, { "hz", P::value }, { "beats", P::value }, { "subdiv", P::index } },
                          { { "table", K::choice, "all|straight|dotted|triplet|quintuplet", 0, "", true }, { "offset", K::number, "", 0.0f } },
                          "an index into a note-length table -> ms, Hz and beats at the engine tempo", "Tempo")

    std::string configure (const BindingSettings& s, BlockConfig& c) const override
    {
        std::string e;
        c.num[0] = static_cast<float> (choice (s, "table", { "all", "straight", "dotted", "triplet", "quintuplet" }, "all", e));
        c.num[1] = std::round (s.num ("offset", 0.0f));
        return e;
    }

    void tick (const BlockConfig& c, const Signal* const* in, Signal* out, const TickContext& ctx) noexcept override
    {
        const int sub = subdivisionInTable (static_cast<int> (c.num[0]), in[0]->index() + static_cast<int> (c.num[1]));
        const auto& t = ctx.tempo;
        out[0].x = static_cast<float> (subdivisionMs (sub, t.bpm, t.beatsPerBar));
        out[1].x = static_cast<float> (subdivisionHz (sub, t.bpm, t.beatsPerBar));
        out[2].x = static_cast<float> (subdivisionBeats (sub, t.beatsPerBar));
        out[3].x = static_cast<float> (sub);
    }
};

//==============================================================================
/** "none|4 bar|2 bar|...": a direction's choices (built once, off the audio thread). */
const char* subdivOrNoneChoices()
{
    static const std::string all = std::string ("none|") + subdivisionChoices;
    return all.c_str();
}

/** An 8-way direction (Index 0 released, 1 up, clockwise to 8 up-left; e.g. DPad.direction) ->
    a latched index into the subdivision table (the `subdiv` a synced parameter takes), from
    jb.dpad_subdiv. Each direction names a note length or none (ignored); `initial` is the
    output before the first press. `changed` fires when a mapped direction is newly pressed;
    `repeat_hold` is on while holding a direction that picked the length already selected
    (for LFO JB's 180 Flip), off on release or another press. `enable` (unwired = on): while
    off, presses are ignored, not deferred (the patch's lock-out while the tuba or a stutter
    plays); a direction still held when it turns back on doesn't fire. */
class SubdivMapBlock final : public BindingBlock
{
public:
    TUBARIG_BINDING_INFO ("SubdivMap", { { "direction", P::index }, { "enable", P::gate } },
                          { { "subdiv", P::index }, { "changed", P::trigger }, { "repeat_hold", P::gate } },
                          { { "initial", K::choice, subdivisionChoices, 0, "1/8", true },
                            { "up", K::choice, subdivOrNoneChoices(), 0, "1/4" },
                            { "up_right", K::choice, subdivOrNoneChoices(), 0, "1/4." },
                            { "right", K::choice, subdivOrNoneChoices(), 0, "1/8T" },
                            { "down_right", K::choice, subdivOrNoneChoices(), 0, "1/16T" },
                            { "down", K::choice, subdivOrNoneChoices(), 0, "1/16" },
                            { "down_left", K::choice, subdivOrNoneChoices(), 0, "1/32" },
                            { "left", K::choice, subdivOrNoneChoices(), 0, "1/8" },
                            { "up_left", K::choice, subdivOrNoneChoices(), 0, "1/8." } },
                          "8 directions -> note lengths, latched; repeat_hold while re-pressing the current one", "Tempo")

    std::string configure (const BindingSettings& s, BlockConfig& c) const override
    {
        std::string e;
        c.num[0] = static_cast<float> (subdivisionSetting (s, "initial", "1/8", e));
        const auto& specs = info().settings;
        for (int d = 1; d <= 8; ++d)
        {
            const auto& spec = specs[static_cast<std::size_t> (d)];
            const auto v = s.str (spec.key, spec.defText);
            c.num[static_cast<std::size_t> (d)] = v == "none" ? -1.0f : static_cast<float> (subdivisionSetting (s, spec.key, spec.defText, e));
        }
        return e;
    }

    void tick (const BlockConfig& c, const Signal* const* in, Signal* out, const TickContext&) noexcept override
    {
        if (! started)
            current = static_cast<int> (c.num[0]), started = true;
        const bool enabled = (c.connected & 2u) == 0 || in[1]->on();
        const int dir = in[0]->index();
        bool fired = false;
        if (dir >= 1 && dir <= 8)
        {
            if (dir != prevDir)
            {
                const int mapped = static_cast<int> (c.num[static_cast<std::size_t> (dir)]);
                if (! enabled || mapped < 0)
                    repeatHold = false;
                else
                {
                    repeatHold = mapped == current;
                    current = mapped;
                    fired = true;
                }
            }
        }
        else
            repeatHold = false;
        prevDir = dir;
        out[0].x = static_cast<float> (current);
        out[1].x = fired ? 1.0f : 0.0f;
        out[2].x = repeatHold ? 1.0f : 0.0f;
    }

private:
    int current = 0, prevDir = 0;
    bool started = false, repeatHold = false;
};

//==============================================================================
/** The engine's beat as a binding clock: out `beat_phase`, `bar_phase` (0..1 at the block
    start), `beat`, `bar` and `subdiv` triggers (`subdiv`: every note of that length; `swing`
    0..100 % delays every second one by swing x 2/3 of a note, so 50 % is triplet swing). A
    trigger fires on the tick whose block holds the event's first sample (at most one per
    tick per output). A `reset` trigger makes the block start the clock's beat 0 (its phases
    and triggers count from there) until the next reset or transport jump (play, tap, align). */
class ClockBlock final : public BindingBlock
{
public:
    TUBARIG_BINDING_INFO ("Clock", { { "reset", P::trigger } },
                          { { "beat_phase", P::value }, { "bar_phase", P::value }, { "beat", P::trigger }, { "bar", P::trigger }, { "subdiv", P::trigger } },
                          { { "subdiv", K::choice, subdivisionChoices, 0, "1/8", true }, { "swing", K::number, "", 0.0f } },
                          "the engine's beat: phases, beat and bar triggers, a swung subdivision trigger", "Tempo")

    std::string configure (const BindingSettings& s, BlockConfig& c) const override
    {
        std::string e;
        c.num[0] = static_cast<float> (subdivisionSetting (s, "subdiv", "1/8", e));
        c.num[1] = std::clamp (s.num ("swing", 0.0f), 0.0f, 100.0f) * 0.01f;
        return e;
    }

    void tick (const BlockConfig& c, const Signal* const* in, Signal* out, const TickContext& ctx) noexcept override
    {
        const auto& t = ctx.tempo;
        const bool reset = in[0]->on();
        const bool jumped = started && t.generation != generation;
        if (reset)
            origin = t.beatAtBlockStart;
        else if (jumped)
            origin = 0.0;

        const double b0 = t.beatAtBlockStart - origin;
        out[0].x = static_cast<float> (frac (b0));
        out[1].x = static_cast<float> (frac (b0 / t.beatsPerBar));
        out[2].x = out[3].x = out[4].x = 0.0f;

        const double bps = t.beatsPerSample;
        const bool running = t.playing && bps > 0.0 && ctx.samples > 0;
        if (running)
        {
            // (lo, hi]: the sample before this tick to its last sample. Contiguous ticks reuse
            // the last tick's hi, so no event is seen twice or missed between them
            const double hiAbs = t.beatAtBlockStart + static_cast<double> (ctx.samples - 1) * bps;
            const bool continuous = started && wasRunning && ! reset && ! jumped;
            const double lo = (continuous ? lastHi : t.beatAtBlockStart - bps) - origin;
            const double hi = hiAbs - origin;
            const double L = subdivisionBeats (static_cast<int> (c.num[0]), t.beatsPerBar);
            out[2].x = eventIn (lo, hi, 1.0, 1.0) ? 1.0f : 0.0f;
            out[3].x = eventIn (lo, hi, t.beatsPerBar, t.beatsPerBar) ? 1.0f : 0.0f;
            out[4].x = eventIn (lo, hi, 2.0 * L, L * (1.0 + static_cast<double> (c.num[1]) * 2.0 / 3.0)) ? 1.0f : 0.0f;
            lastHi = hiAbs;
        }
        wasRunning = running;
        generation = t.generation;
        started = true;
    }

private:
    double origin = 0.0, lastHi = 0.0;
    std::uint64_t generation = 0;
    bool started = false, wasRunning = false;
};

//==============================================================================
/** A 0..1 LFO for bindings, block rate. `sync` free: `rate_hz`; sync: one cycle per `subdiv`
    of the engine tempo, its phase taken from the clock's beat position (so it follows tempo
    changes and stays locked; it holds while the transport is stopped). `sync_mode` (Max's
    rate~, PLAN_TEMPO §1.4.1) for a live subdiv change: off = the rate changes, the phase
    carries on (no jump); lock = jumps to the in-phase position at once; cycle = like off,
    then jumps in phase at the next bar line. `shape` sine (0 at phase 0), tri, saw_up,
    saw_down, square; `phase` 0..1 offset. A `reset` trigger restarts the cycle (synced: from
    that block, until the next reset or transport jump). */
class ControlLfoBlock final : public BindingBlock
{
public:
    enum Mode { off, lock, cycle };

    TUBARIG_BINDING_INFO ("ControlLFO", { { "reset", P::trigger } }, { { "value", P::value } },
                          { { "sync", K::choice, "free|sync", 0, "", true }, { "sync_mode", K::choice, "off|lock|cycle" }, { "rate_hz", K::number, "", 1.0f },
                            { "subdiv", K::choice, subdivisionChoices, 0, "1/4" }, { "shape", K::choice, "sine|tri|saw_up|saw_down|square", 0, "", true },
                            { "phase", K::number, "", 0.0f } },
                          "a 0..1 LFO for bindings, free in Hz or synced to the tempo", "Tempo")

    std::string configure (const BindingSettings& s, BlockConfig& c) const override
    {
        std::string e;
        c.num[0] = static_cast<float> (choice (s, "sync", { "free", "sync" }, "free", e));
        c.num[1] = static_cast<float> (choice (s, "sync_mode", { "off", "lock", "cycle" }, "off", e));
        c.num[2] = std::clamp (s.num ("rate_hz", 1.0f), 0.001f, 100.0f);
        c.num[3] = static_cast<float> (subdivisionSetting (s, "subdiv", "1/4", e));
        c.num[4] = static_cast<float> (choice (s, "shape", { "sine", "tri", "saw_up", "saw_down", "square" }, "sine", e));
        const float ph = s.num ("phase", 0.0f);
        c.num[5] = ph - std::floor (ph);
        return e;
    }

    static double wave (int shape, double p) noexcept
    {
        switch (shape)
        {
            case 0: return 0.5 - 0.5 * std::cos (twoPi * p);
            case 1: return 1.0 - std::abs (2.0 * p - 1.0);
            case 2: return p;
            case 3: return 1.0 - p;
            default: return p < 0.5 ? 1.0 : 0.0;
        }
    }

    void tick (const BlockConfig& c, const Signal* const* in, Signal* out, const TickContext& ctx) noexcept override
    {
        const bool reset = in[0]->on();
        double cyclePos = 0.0;
        if (c.num[0] < 0.5f)
        {
            if (reset)
                freePhase = 0.0;
            cyclePos = freePhase;
            freePhase = frac (freePhase + static_cast<double> (c.num[2]) * static_cast<double> (ctx.dt));
            synced = false;
        }
        else
        {
            const auto& t = ctx.tempo;
            const double L = subdivisionBeats (static_cast<int> (c.num[3]), t.beatsPerBar);
            // A (re)start: in phase from this block (reset) or from the clock's beat 0
            phaser.begin (t.beatAtBlockStart, L, static_cast<int> (c.num[1]), t.barSample, t.generation, reset || ! synced,
                          reset ? t.beatAtBlockStart : 0.0);
            phaser.advance (0);
            cyclePos = phaser.position (t.beatAtBlockStart);
            synced = true;
        }
        out[0].x = static_cast<float> (wave (static_cast<int> (c.num[4]), frac (cyclePos + static_cast<double> (c.num[5]))));
    }

private:
    double freePhase = 0.0;
    tempo::SyncedPhase phaser;
    bool synced = false;
};

//==============================================================================
/** On a trigger, a transport command for the engine clock, on sample 0 of this block:
    `action` tap (the toolbar's Tap), play (from bar 1 if stopped), stop, toggle_play,
    align_beat_1 (the next bar line starts now). */
class TransportBlock final : public BindingBlock
{
public:
    TUBARIG_BINDING_INFO ("Transport", { { "trigger", P::trigger }, { "value", P::index } }, {},
                          { { "action", K::choice, "tap|play|stop|toggle_play|align_beat_1|beats_per_bar", 0, "", true } },
                          "on a trigger: tap, play, stop, align beat 1 or set the beats per bar on the engine clock", "Tempo")

    std::string configure (const BindingSettings& s, BlockConfig& c) const override
    {
        std::string e;
        static constexpr TempoCommand::Type types[] = { TempoCommand::Type::tap, TempoCommand::Type::play, TempoCommand::Type::stop,
                                                        TempoCommand::Type::togglePlay, TempoCommand::Type::alignBeatOne, TempoCommand::Type::setBeatsPerBar };
        c.num[0] = static_cast<float> (types[choice (s, "action", { "tap", "play", "stop", "toggle_play", "align_beat_1", "beats_per_bar" }, "tap", e)]);
        return e;
    }

    void tick (const BlockConfig& c, const Signal* const* in, Signal*, const TickContext& ctx) noexcept override
    {
        if (! in[0]->on())
            return;
        const auto type = static_cast<TempoCommand::Type> (static_cast<int> (c.num[0]));
        const int value = in[1]->index();
        if (type == TempoCommand::Type::setBeatsPerBar && (value < minBeatsPerBar || value > maxBeatsPerBar))
            return;  // unwired reads 0
        ctx.sendTempo ({ type, static_cast<double> (value) });
    }
};

//==============================================================================
/** A Looper's state (either variant), chosen by `node` (a Rig block id; `node_type` is the
    fallback, as for Target): `state` (Index: 0 stopped, 1 armed, 2 recording, 3 playing,
    4 overdubbing, 5 stopping), `position` (0..1 in the loop), `recording` (Gate: recording or
    overdubbing), `loop_start` (Trigger: each record start and each new pass), `finished`
    (Trigger: a loop told to stop has played out, stopping -> stopped; a clear doesn't fire it,
    and the Overdub looper, which has no stopping state, never does), `ended` (Gate: on once the
    looper has stopped after use, finished or cleared, until it is used again) and `played_out`
    (Gate: `ended`, but only if it finished). Read once per device block (the Looper's state as of
    the last block). Without an engine to read, what ended is forgotten. */
class LooperStateBlock final : public BindingBlock
{
public:
    TUBARIG_BINDING_INFO ("LooperState", {}, { { "state", P::index }, { "position", P::value }, { "recording", P::gate }, { "loop_start", P::trigger }, { "finished", P::trigger },
                                               { "ended", P::gate }, { "played_out", P::gate } },
                          { { "node", K::node, "Looper", 0, "", true }, { "node_type", K::text } },
                          "a Looper's state, its position in the loop, recording, triggers on each loop start and when it has finished, and whether it has ended", "Tempo")

    std::string configure (const BindingSettings&, BlockConfig&) const override { return {}; }

    void tick (const BlockConfig& c, const Signal* const*, Signal* out, const TickContext& ctx) noexcept override
    {
        if (! ctx.live)
        {
            for (int i = 0; i < 7; ++i)
                out[i] = {};
            primed = used = ended = playedOut = false;
            return;
        }
        const LooperStatus s = c.looper != nullptr ? c.looper->getLooperStatus() : LooperStatus {};
        out[0].x = static_cast<float> (static_cast<int> (s.state));
        out[1].x = s.position;
        out[2].x = s.state == LooperState::recording || s.state == LooperState::overdubbing ? 1.0f : 0.0f;
        out[3].x = primed && c.looper == looper && cameSince (s.loopStarts, lastStarts) ? 1.0f : 0.0f;
        out[4].x = primed && c.looper == looper && cameSince (s.finishes, lastFinishes) ? 1.0f : 0.0f;
        // The count and the state are two atomics: the count may be seen a block before or after the stop
        if (s.state != LooperState::stopped)
        {
            used = true;
            ended = false;
            if (s.state != LooperState::stopping)
                playedOut = false;
        }
        else if (used)
        {
            used = false;
            ended = true;
        }
        if (out[4].on())
            playedOut = true;
        out[5].x = ended ? 1.0f : 0.0f;
        out[6].x = ended && playedOut ? 1.0f : 0.0f;
        lastStarts = s.loopStarts;
        lastFinishes = s.finishes;
        looper = c.looper;
        primed = true;
    }

private:
    /** More than last time (fewer: the counter started again, with a fresh Looper). */
    static bool cameSince (std::uint32_t now, std::uint32_t before) noexcept { return static_cast<std::int32_t> (now - before) > 0; }

    const LooperSource* looper = nullptr;  // what lastStarts was read from (a new program may point elsewhere)
    std::uint32_t lastStarts = 0, lastFinishes = 0;
    bool primed = false;
    bool used = false, ended = false, playedOut = false;  // kept when the looper pointer changes: every Visuals edit does that
};

#undef TUBARIG_BINDING_INFO

template <class T>
BindingRegistry::Entry entry()
{
    return { T().info().type, [] { return BindingBlockPtr (std::make_shared<T>()); } };
}
} // namespace

int subdivisionInTable (int table, int index) noexcept
{
    if (table <= 0 || table > 4)
        return clampSubdivision (index);
    const auto family = static_cast<SubdivisionFamily> (table - 1);
    int size = 0;
    for (const auto& s : subdivisions)
        size += s.family == family ? 1 : 0;
    index = std::clamp (index, 0, size - 1);
    for (int i = 0; i < numSubdivisions; ++i)
        if (subdivisions[i].family == family && index-- == 0)
            return i;
    return subdivQuarter;
}

std::vector<BindingRegistry::Entry> tempoBindingEntries()
{
    return { entry<EngineInputBlock>(), entry<TapTempoBlock>(), entry<SubdivisionBlock>(), entry<SubdivMapBlock>(),
             entry<ClockBlock>(), entry<ControlLfoBlock>(), entry<TransportBlock>(), entry<LooperStateBlock>() };
}

} // namespace tubarig
