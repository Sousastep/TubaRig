// SPDX-License-Identifier: GPL-2.0-or-later
// tubarig-render --swap-test (PLAN_APPENDIX §A2): scripted swaps every 750 ms over the tuba
// fixtures and a sine sweep, through the same Engine the app runs.
//
//  The script (21 states) swaps variants, deletes and inserts blocks, rewires (reorders and a
//  series -> parallel split) and toggles bypass.
//
//  1. Clicks: per 10 ms frame, the peak of the second difference (a 2nd-order high-pass) of
//     the swapping render must stay within +3 dB of the no-swap renders of the rigs before
//     and after the swap (and of the rigs whose ring-out tails may still be sounding). The same script with fades off must trip it (detector check).
//  2. No NaN/Inf, and no block slower than its real-time budget.
//     TUBARIG_SWAP_VERBOSE=1 lists every frame over the margin.
//  3. Ring-out: after deleting or swapping a delay or reverb (or deleting a Stutter holding a
//     slice), the level of the next 200 ms
//     relative to the 200 ms before is within 3 dB of the same ratio with no swap (the
//     tail carries on as if nothing happened), and every tail retires by itself.

#include "SwapTest.h"

#include "engine/graph/Engine.h"
#include "engine/graph/RigEdits.h"

#include <yup_audio_formats/yup_audio_formats.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <vector>

namespace
{
using tubarig::RigDescription;
using Samples = std::vector<float>;

constexpr double sampleRate = 48000.0;
constexpr int swapInterval = 36000;  // 750 ms
constexpr int frame = 480;           // 10 ms
constexpr double marginDb = 3.0;
constexpr std::size_t tailSegments = 5;
constexpr float clickFloor = 1.0e-4f;  // second-difference peaks below this are inaudible

//==============================================================================
struct Chain
{
    bool gain = true, eq = true, delay = true, reverb = true, tape = false, freeverb = false;
    bool driveFirst = false;    // rewire: Overdrive before EQ
    bool reverbFirst = false;   // rewire: Reverb before Delay
    bool parallel = false;      // rewire: Delay and Reverb side by side instead of in series
    bool bypassDrive = false, bypassReverb = false;

    std::string key() const
    {
        return std::string (gain ? "G" : "-") + (eq ? "E" : "-") + (tape ? "T" : "S") + (delay ? "D" : "-")
             + (reverb ? (freeverb ? "F" : "P") : "-") + (driveFirst ? "1" : "0") + (reverbFirst ? "1" : "0")
             + (parallel ? "1" : "0") + (bypassDrive ? "b" : "-") + (bypassReverb ? "b" : "-");
    }
};

/** The scripted cycle: variant swaps, deletes, inserts, rewires and bypass toggles. */
std::vector<Chain> script()
{
    std::vector<Chain> s;
    Chain c;
    const auto add = [&] { s.push_back (c); };
    add();                                        // 0  full chain, Simper, Plate
    c.tape = true; add();                         // 1  Overdrive Simper -> Tape (crossfade)
    c.freeverb = true; add();                     // 2  Reverb Plate -> Freeverb (ring-out)
    c.delay = false; add();                       // 3  delete Delay (ring-out)
    c.eq = false; add();                          // 4  delete EQ (crossfade)
    c.delay = true; add();                        // 5  insert Delay
    c.eq = true; add();                           // 6  insert EQ
    c.reverb = false; add();                      // 7  delete Reverb (ring-out)
    c.reverb = true; c.freeverb = false; add();   // 8  insert Reverb (Plate)
    c.gain = false; add();                        // 9  delete Gain (instant)
    c.gain = true; add();                         // 10 insert Gain
    c.bypassReverb = true; add();                 // 11 bypass Reverb (rings out)
    c.bypassDrive = true; add();                  // 12 bypass Overdrive (crossfade to dry)
    c.bypassReverb = false; add();                // 13 un-bypass Reverb
    c.bypassDrive = false; add();                 // 14 un-bypass Overdrive
    c.reverbFirst = true; add();                  // 15 rewire: Reverb before Delay (rebuilds both)
    c.driveFirst = true; add();                   // 16 rewire: Overdrive before EQ
    c.driveFirst = false; add();                  // 17 rewire back
    c.reverbFirst = false; add();                 // 18 rewire back
    c.parallel = true; add();                     // 19 rewire: Delay and Reverb in parallel
    c.parallel = false; add();                    // 20 back in series; the cycle returns to 0 (Tape -> Simper)
    return s;
}

RigDescription::Node node (std::string id, std::string type, std::string variant, std::vector<std::pair<std::string, float>> params)
{
    return { std::move (id), std::move (type), std::move (variant), std::move (params) };
}

/** Each cord from a dry/wet block's dry outlet (0) gets its wet twin (outlet 1), as the
    editor wires them (edits::insertOnCord). */
void addWetCords (RigDescription& rig)
{
    const auto cordsNow = rig.cords;
    for (const auto& c : cordsNow)
        for (const auto& n : rig.nodes)
            if (n.id == c.from && c.fromPort == 0)
                if (const auto* e = tubarig::findCatalogEntry (n.type, n.variant); e != nullptr && e->dryWet)
                    rig.cords.push_back ({ c.from, c.to, 1, c.toPort });
}

RigDescription makeRig (const Chain& c)
{
    RigDescription rig;
    std::vector<RigDescription::Node> series;
    const auto eq = node ("eq", "EQ", "", { { "hp_on", 1.0f }, { "hp_hz", 30.0f }, { "b2_hz", 700.0f }, { "b2_gain_db", 3.0f } });
    const auto drive = node ("drive", "Overdrive", c.tape ? "Tape" : "Simper",
                             { { "drive_db", 3.0f }, { "tight_hz", 300.0f }, { "mix", 50.0f }, { "bypass", c.bypassDrive ? 1.0f : 0.0f } });
    const auto delay = node ("delay", "Delay", "Digital",
                             { { "time_ms", 375.0f }, { "feedback", 45.0f }, { "hp_hz", 150.0f }, { "lp_hz", 3500.0f }, { "trim_out", -4.437f } });
    const auto reverb = node ("reverb", "Reverb", c.freeverb ? "Freeverb" : "Plate",
                              { { "decay_s", 2.5f }, { "mix", 25.0f }, { "bypass", c.bypassReverb ? 1.0f : 0.0f } });

    series.push_back (node ("in", "Input", "", {}));
    if (c.gain)
        series.push_back (node ("gain", "Gain", "", { { "gain_db", -3.0f } }));
    if (c.driveFirst)
        series.push_back (drive);
    if (c.eq)
        series.push_back (eq);
    if (! c.driveFirst)
        series.push_back (drive);

    const auto out = node ("out", "Output", "", {});
    if (c.parallel && c.delay && c.reverb)
    {
        rig.nodes = series;
        for (std::size_t i = 0; i + 1 < series.size(); ++i)
            rig.cords.push_back ({ series[i].id, series[i + 1].id, 0, 0 });
        rig.nodes.push_back (delay);
        rig.nodes.push_back (reverb);
        rig.nodes.push_back (out);
        for (const char* fx : { "delay", "reverb" })
        {
            rig.cords.push_back ({ series.back().id, fx, 0, 0 });
            rig.cords.push_back ({ fx, "out", 0, 0 });
        }
        addWetCords (rig);
        return rig;
    }

    const auto addTime = [&] (bool isReverb) {
        if (isReverb ? c.reverb : c.delay)
            series.push_back (isReverb ? reverb : delay);
    };
    addTime (c.reverbFirst);
    addTime (! c.reverbFirst);
    series.push_back (out);
    rig.nodes = series;
    for (std::size_t i = 0; i + 1 < series.size(); ++i)
        rig.cords.push_back ({ series[i].id, series[i + 1].id, 0, 0 });
    addWetCords (rig);
    return rig;
}

//==============================================================================
struct Render
{
    Samples left, right;
    double worstLoad = 0.0;  // slowest block / its real-time budget
    bool finite = true;
    int ghostsLeft = 0;
    int hardFallbacks = 0;  // swaps that couldn't fade (swap links would loop)
};

struct Swap
{
    int at;  // sample
    RigDescription rig;
};

Render render (const Samples& in, int block, const RigDescription& first, const std::vector<Swap>& swaps, bool fades)
{
    tubarig::Engine engine;
    engine.setSwapFades (fades);
    engine.prepare (sampleRate, block);
    engine.setRigNow (first);

    Render r;
    const auto length = in.size();
    r.left.assign (length, 0.0f);
    r.right.assign (length, 0.0f);
    const double budget = static_cast<double> (block) / sampleRate;

    std::size_t next = 0;
    for (std::size_t pos = 0; pos < length; pos += static_cast<std::size_t> (block))
    {
        while (next < swaps.size() && static_cast<std::size_t> (swaps[next].at) <= pos)
        {
            engine.setRigNow (swaps[next++].rig);
            r.hardFallbacks += engine.getLastWarnings().find ("without fades") != std::string::npos ? 1 : 0;
        }

        const int n = static_cast<int> (std::min<std::size_t> (static_cast<std::size_t> (block), length - pos));
        const float* ins[1] = { in.data() + pos };
        float* outs[2] = { r.left.data() + pos, r.right.data() + pos };

        const auto t0 = std::chrono::steady_clock::now();
        engine.process (ins, 1, outs, 2, n);
        const std::chrono::duration<double> took = std::chrono::steady_clock::now() - t0;
        r.worstLoad = std::max (r.worstLoad, took.count() / budget);
    }

    for (std::size_t i = 0; i < length; ++i)
        r.finite = r.finite && std::isfinite (r.left[i]) && std::isfinite (r.right[i]);
    r.ghostsLeft = engine.getNumGhosts();
    return r;
}

/** Peak |x[i] - 2x[i-1] + x[i-2]| per frame, over both channels. */
std::vector<float> framePeaks (const Render& r)
{
    std::vector<float> peaks ((r.left.size() + frame - 1) / frame, 0.0f);
    for (const Samples* s : { &r.left, &r.right })
        for (std::size_t i = 2; i < s->size(); ++i)
        {
            const float d = std::abs ((*s)[i] - 2.0f * (*s)[i - 1] + (*s)[i - 2]);
            auto& p = peaks[i / frame];
            p = std::max (p, d);
        }
    return peaks;
}

double db (double x) { return 20.0 * std::log10 (std::max (x, 1.0e-12)); }

double rms (const Render& r, int from, int to)
{
    double s = 0.0;
    for (int i = from; i < to; ++i)
    {
        const auto l = static_cast<double> (r.left[static_cast<std::size_t> (i)]), rr = static_cast<double> (r.right[static_cast<std::size_t> (i)]);
        s += 0.5 * (l * l + rr * rr);
    }
    return std::sqrt (s / static_cast<double> (to - from));
}

bool loadWav (const char* path, Samples& out)
{
    yup::WaveAudioFormat wav;
    const auto file = yup::File::getCurrentWorkingDirectory().getChildFile (path);
    std::unique_ptr<yup::AudioFormatReader> reader (wav.createReaderFor (file.createInputStream().release()));
    if (reader == nullptr || reader->sampleRate != sampleRate)
        return false;
    out.assign (static_cast<std::size_t> (reader->lengthInSamples), 0.0f);
    float* ptrs[1] = { out.data() };
    reader->read (ptrs, 1, 0, static_cast<int> (reader->lengthInSamples));
    return true;
}

Samples sweep (double seconds, double f0, double f1, float amp)
{
    const auto n = static_cast<std::size_t> (seconds * sampleRate);
    const auto fade = static_cast<std::size_t> (0.02 * sampleRate);
    Samples s (n);
    const double k = std::log (f1 / f0);
    for (std::size_t i = 0; i < n; ++i)
    {
        const double t = static_cast<double> (i) / sampleRate;
        const double phase = 2.0 * 3.141592653589793 * f0 * seconds / k * (std::exp (t / seconds * k) - 1.0);
        const double env = std::min ({ 1.0, static_cast<double> (i) / static_cast<double> (fade), static_cast<double> (n - i) / static_cast<double> (fade) });
        s[i] = static_cast<float> (static_cast<double> (amp) * env * std::sin (phase));
    }
    return s;
}

//==============================================================================
struct ClickResult
{
    int badFrames = 0;
    double worstDb = -200.0;  // swap peak over baseline, worst frame
    int worstFrame = 0;
    double worstLoad = 0.0;
    bool finite = true;
    int hardFallbacks = 0;
};

struct State
{
    std::string key;
    RigDescription rig;
};

std::vector<State> swapScript()
{
    std::vector<State> states;
    for (const auto& c : script())
        states.push_back ({ c.key(), makeRig (c) });
    return states;
}

ClickResult clickTest (const Samples& in, int block, bool fades, int firstState, const std::vector<State>& cycle,
                       std::map<std::string, std::vector<float>>& baselines)
{
    const int length = static_cast<int> (in.size());

    std::vector<Swap> swaps;
    std::vector<int> stateAt { firstState };   // script state per segment
    std::vector<int> segmentStart { 0 };
    for (int k = 1; k * swapInterval < length; ++k)
    {
        const int at = (k * swapInterval + block - 1) / block * block;  // first block boundary at or after
        const int s = (firstState + k) % static_cast<int> (cycle.size());
        swaps.push_back ({ at, cycle[static_cast<std::size_t> (s)].rig });
        stateAt.push_back (s);
        segmentStart.push_back (at);
    }

    for (const int s : stateAt)
    {
        const auto& state = cycle[static_cast<std::size_t> (s)];
        if (baselines.count (state.key) == 0)
            baselines[state.key] = framePeaks (render (in, block, state.rig, {}, true));
    }

    const auto swapped = render (in, block, cycle[static_cast<std::size_t> (firstState)].rig, swaps, fades);
    const auto peaks = framePeaks (swapped);

    ClickResult res;
    res.worstLoad = swapped.worstLoad;
    res.finite = swapped.finite;
    res.hardFallbacks = swapped.hardFallbacks;

    std::size_t seg = 0;
    const int numFrames = static_cast<int> (peaks.size());
    for (int f = 0; f < numFrames; ++f)
    {
        while (seg + 1 < segmentStart.size() && segmentStart[seg + 1] < (f + 1) * frame)
            ++seg;

        float base = 0.0f;
        // The rigs before and after the swap, and the ones before them whose ring-out
        // tails may still sound (the reverb's 2.5 s RT60 x 1.5 spans five segments)
        for (std::size_t k = seg > tailSegments ? seg - tailSegments : 0; k <= seg; ++k)
        {
            const auto& b = baselines[cycle[static_cast<std::size_t> (stateAt[k])].key];
            for (int g = std::max (0, f - 1); g <= std::min (numFrames - 1, f + 1); ++g)
                base = std::max (base, b[static_cast<std::size_t> (g)]);
        }

        const float p = peaks[static_cast<std::size_t> (f)];
        if (p < clickFloor)
            continue;
        const double over = db (static_cast<double> (p)) - db (static_cast<double> (base));
        if (over > res.worstDb)
        {
            res.worstDb = over;
            res.worstFrame = f;
        }
        if (over > marginDb)
        {
            ++res.badFrames;
            if (std::getenv ("TUBARIG_SWAP_VERBOSE") != nullptr && fades)
                std::printf ("    frame %.2f s: %+.1f dB (peak %.2g, base %.2g), %d ms after swap to state %d\n", f * frame / sampleRate, over,
                             static_cast<double> (p), static_cast<double> (base), static_cast<int> ((f * frame - segmentStart[seg]) / 48), stateAt[seg]);
        }
    }
    return res;
}

//==============================================================================
struct RingCase
{
    const char* name;
    RigDescription before, after;
};

using Params = std::vector<std::pair<std::string, float>>;
struct Fx
{
    const char* type;
    const char* variant;
    Params params;
};

/** in -> fx... -> out */
RigDescription simpleRig (const std::vector<Fx>& fx)
{
    RigDescription rig;
    rig.nodes.push_back (node ("in", "Input", "", {}));
    for (const auto& f : fx)
        rig.nodes.push_back (node (std::string ("fx_") + f.type, f.type, f.variant, f.params));
    rig.nodes.push_back (node ("out", "Output", "", {}));
    for (std::size_t i = 0; i + 1 < rig.nodes.size(); ++i)
        rig.cords.push_back ({ rig.nodes[i].id, rig.nodes[i + 1].id, 0, 0 });
    addWetCords (rig);
    return rig;
}
} // namespace

namespace
{
/** The two tuba fixtures and a sine sweep, each followed by 1 s of silence. */
bool loadInputs (std::vector<std::pair<const char*, Samples>>& inputs)
{
    inputs.resize (3);
    inputs[0].first = "tuba_fmaj_scale_2oct";
    inputs[1].first = "tuba_low_chromatic";
    inputs[2].first = "sweep 30 Hz-2 kHz";
    if (! loadWav ("tests/fixtures/tuba_fmaj_scale_2oct.wav", inputs[0].second)
        || ! loadWav ("tests/fixtures/tuba_low_chromatic.wav", inputs[1].second))
    {
        std::fprintf (stderr, "swap-test: can't read the tuba fixtures (run from the repository root)\n");
        return false;
    }
    inputs[2].second = sweep (10.0, 30.0, 2000.0, 0.3f);
    for (auto& [name, s] : inputs)
        s.resize (s.size() + static_cast<std::size_t> (sampleRate), 0.0f);
    return true;
}

/** Clicks, NaN/Inf, load and hard fallbacks over a cycle of states; each input starts at a
    different point in the cycle, so together they cover it. */
bool clickSection (const std::vector<std::pair<const char*, Samples>>& inputs, const std::vector<State>& cycle, int block)
{
    bool pass = true;
    int hardBadFrames = 0;
    const int stride = static_cast<int> (cycle.size()) / static_cast<int> (inputs.size());
    for (std::size_t i = 0; i < inputs.size(); ++i)
    {
        const auto& [name, in] = inputs[i];
        const int first = static_cast<int> (i) * std::max (1, stride) % static_cast<int> (cycle.size());
        std::map<std::string, std::vector<float>> baselines;
        const auto r = clickTest (in, block, true, first, cycle, baselines);
        const bool ok = r.badFrames == 0 && r.finite && r.worstLoad < 1.0 && r.hardFallbacks == 0;
        pass = pass && ok;
        std::printf ("  %-22s clicks: %d frames over +%.0f dB (worst %+.2f dB at %.2f s)  finite: %s  worst block: %3.0f %% of budget  hard fallbacks: %d  %s\n",
                     name, r.badFrames, marginDb, r.worstDb, r.worstFrame * frame / sampleRate, r.finite ? "yes" : "NO",
                     r.worstLoad * 100.0, r.hardFallbacks, ok ? "ok" : "FAIL");

        const auto hard = clickTest (in, block, false, first, cycle, baselines);
        hardBadFrames += hard.badFrames;
        std::printf ("  %-22s   reference with hard swaps: %d frames over (worst %+.1f dB)\n", "", hard.badFrames, hard.worstDb);
    }
    if (hardBadFrames == 0)
    {
        std::printf ("  detector check FAIL: hard swaps raised no clicks\n");
        pass = false;
    }
    return pass;
}
} // namespace

int runSwapTest (int block)
{
    std::printf ("swap-test at %d-sample blocks, %.0f Hz\n", block, sampleRate);
    bool pass = true;

    std::vector<std::pair<const char*, Samples>> inputs;
    if (! loadInputs (inputs))
        return 1;

    // 1-2. Clicks, NaN/Inf, load (the 21-state script: 0, 7 and 14 start the three inputs)
    pass = clickSection (inputs, swapScript(), block) && pass;

    // 3. Ring-out: tuba for 1.5 s (3.0-4.5 s of the F-major fixture), then silence; swap 250 ms into the silence
    // From 3.0 s: the fixture's first note starts at 3.2 s (its first 3 s are room noise at
    // -80..-95 dBFS, which is what the ring-out cases measured before 8e)
    const auto ringFrom = static_cast<long> (3.0 * sampleRate);
    Samples ringIn (inputs[0].second.begin() + ringFrom, inputs[0].second.begin() + ringFrom + static_cast<long> (1.5 * sampleRate));
    for (int i = 0; i < 480; ++i)
        ringIn[ringIn.size() - 1 - static_cast<std::size_t> (i)] *= static_cast<float> (i) / 480.0f;
    ringIn.resize (ringIn.size() + static_cast<std::size_t> (5.5 * sampleRate), 0.0f);
    const int swapAt = (static_cast<int> (1.75 * sampleRate) + block - 1) / block * block;
    const int window = static_cast<int> (0.2 * sampleRate);

    const Params plate { { "decay_s", 2.5f }, { "mix", 50.0f } };
    const Params echo { { "time_ms", 150.0f }, { "feedback", 60.0f } };
    const Fx reverb { "Reverb", "Plate", plate }, delay { "Delay", "Digital", echo };
    const RingCase cases[] = {
        { "delete Reverb", simpleRig ({ reverb }), simpleRig ({}) },
        { "delete Delay", simpleRig ({ delay }), simpleRig ({}) },
        { "delete Delay + Reverb", simpleRig ({ delay, reverb }), simpleRig ({}) },  // one ghost feeds the other
        { "delete Reverb after Delay", simpleRig ({ delay, reverb }), simpleRig ({ delay }) },  // the Delay's tail must not jump
        { "Reverb Plate->Freeverb", simpleRig ({ reverb }), simpleRig ({ { "Reverb", "Freeverb", plate } }) },
    };
    // Stutter: engaged on the tuba at 0.9 s (a param change on the same node, 1/4 at 120 BPM),
    // so it latches on the grain wrap at beat 2 (1 s), where the half-note buffer freezes; then
    // deleted while it repeats; the ghost keeps repeating, then retires by itself
    const int engageAt = static_cast<int> (0.9 * sampleRate) / block * block;
    const Fx stutterIdle { "Stutter", "", { { "subdiv", 4.0f } } };
    const Fx stutterHeld { "Stutter", "", { { "subdiv", 4.0f }, { "active", 1.0f } } };
    struct Run
    {
        const char* name;
        RigDescription first;
        std::vector<Swap> lead;  // swaps before the one tested
        RigDescription after;
    };
    std::vector<Run> runs;
    for (const auto& c : cases)
        runs.push_back ({ c.name, c.before, {}, c.after });
    runs.push_back ({ "delete held Stutter", simpleRig ({ stutterIdle }), { { engageAt, simpleRig ({ stutterHeld }) } }, simpleRig ({}) });

    for (const auto& c : runs)
    {
        auto swaps = c.lead;
        swaps.push_back ({ swapAt, c.after });
        const auto soft = render (ringIn, block, c.first, swaps, true);
        const auto hard = render (ringIn, block, c.first, swaps, false);
        const double before = rms (soft, swapAt - window, swapAt);
        const double ratio = rms (soft, swapAt, swapAt + window) / before;
        const double hardRatio = rms (hard, swapAt, swapAt + window) / before;
        const auto still = render (ringIn, block, c.first, c.lead, true);
        const double stillRatio = rms (still, swapAt, swapAt + window) / rms (still, swapAt - window, swapAt);
        // Clicks right at the swap, against both rigs played without swapping
        const auto afterStill = render (ringIn, block, c.after, {}, true);
        const auto pSoft = framePeaks (soft), pBefore = framePeaks (still), pAfter = framePeaks (afterStill);
        double worst = -200.0;
        for (int f = swapAt / frame - 1; f <= swapAt / frame + 5; ++f)
        {
            float base = 0.0f;
            for (int g = f - 1; g <= f + 1; ++g)
                base = std::max ({ base, pBefore[static_cast<std::size_t> (g)], pAfter[static_cast<std::size_t> (g)] });
            if (pSoft[static_cast<std::size_t> (f)] >= clickFloor)
                worst = std::max (worst, db (static_cast<double> (pSoft[static_cast<std::size_t> (f)])) - db (static_cast<double> (base)));
        }
        const bool ok = db (ratio) >= db (stillRatio) - marginDb && worst <= marginDb && soft.ghostsLeft == 0 && soft.finite;
        pass = pass && ok;
        std::printf ("  ring-out %-26s 200 ms after/before: %+.1f dB (no swap %+.1f dB, hard swap %+.1f dB)  click %+.1f dB  tails left: %d  %s\n",
                     c.name, db (ratio), db (stillRatio), db (hardRatio), worst, soft.ghostsLeft, ok ? "ok" : "FAIL");
    }

    std::printf ("swap-test: %s\n", pass ? "PASS" : "FAIL");
    return pass ? 0 : 1;
}

//==============================================================================
// tubarig-render --edit-test: the same click checks over a script of Rig editor operations
// (engine/graph/RigEdits.h, exactly what the canvas calls), applied one after another to
// full_chain.tubarig.json while it plays (PLAN.md Step 4a gate).
int runEditTest (int block)
{
    std::printf ("edit-test at %d-sample blocks, %.0f Hz\n", block, sampleRate);

    using namespace tubarig;
    RigModel model;
    if (auto r = RigModel::loadFromFile (yup::File::getCurrentWorkingDirectory().getChildFile ("tests/fixtures/rigs/full_chain.tubarig.json"), model); r.failed())
    {
        std::fprintf (stderr, "edit-test: %s\n", r.getErrorMessage().toRawUTF8());
        return 1;
    }

    std::vector<State> cycle;
    bool scriptOk = true;
    const auto step = [&] (const char* what, bool ok)
    {
        scriptOk = scriptOk && ok;
        cycle.push_back ({ std::to_string (cycle.size()), RigDescription::fromModel (model) });
        std::printf ("  %2zu %s%s\n", cycle.size() - 1, what, ok ? "" : "  (EDIT REFUSED)");
    };
    const auto cordIndex = [&] (const char* from, const char* to)
    {
        const auto all = edits::cords (model);
        for (std::size_t i = 0; i < all.size(); ++i)
            if (all[i].getProperty (ids::from).toString() == from && all[i].getProperty (ids::to).toString() == to)
                return static_cast<int> (i);
        return -1;
    };
    const auto paletteDrop = [&] (const char* type, const char* from, const char* to)
    {
        const auto id = edits::addBlock (model, type, {}, 120.0f, 0.0f);
        return ! id.empty() && edits::insertOnCord (model, id, cordIndex (from, to));
    };

    step ("full chain", true);
    edits::setVariant (model, "drive", "Tape");
    step ("variant dropdown: Overdrive Simper -> Tape", true);
    step ("palette drop: Delay onto the EQ -> Overdrive cord", paletteDrop ("Delay", "eq", "drive"));
    edits::deleteBlocks (model, { "reverb" });
    step ("delete Reverb (gap closes Delay -> Output)", cordIndex ("delay", "out") >= 0);
    step ("palette drop: Reverb onto the Delay -> Output cord", paletteDrop ("Reverb", "delay", "out"));
    step ("connect Gain -> Reverb (parallel send)", edits::connect (model, "gain", 0, "reverb", 0));
    edits::setVariant (model, "reverb", "Freeverb");
    step ("variant dropdown: Reverb Plate -> Freeverb", true);
    edits::deleteBlocks (model, { "eq", "delay2" });
    step ("multi-select delete EQ + Delay 2 (gap closes Gain -> Overdrive)", cordIndex ("gain", "drive") >= 0);
    edits::disconnect (model, cordIndex ("gain", "reverb"));
    step ("delete the Gain -> Reverb cord", true);
    {
        const auto id = edits::addBlock (model, "EQ", {}, 200.0f, 100.0f);
        step ("palette drop: EQ on empty canvas (unconnected)", ! id.empty());
        step ("drag the EQ box onto the Overdrive -> Delay cord", edits::insertOnCord (model, id, cordIndex ("drive", "delay")));
        step ("shift-drag the EQ out (Overdrive -> Delay rejoins)", edits::extractBlock (model, id) && cordIndex ("drive", "delay") >= 0);
        step ("drop the EQ back onto the Overdrive -> Delay cord", edits::insertOnCord (model, id, cordIndex ("drive", "delay")));
    }
    edits::deleteBlocks (model, { "delay" });
    step ("delete Delay (gap closes EQ -> Reverb)", cordIndex ("eq", "reverb") >= 0);
    step ("refused: connect Reverb -> Gain (would loop)", ! edits::connect (model, "reverb", 0, "gain", 0));
    edits::deleteBlocks (model, { "drive", "eq", "reverb" });
    step ("delete Overdrive + EQ + Reverb (Gain -> Output)", cordIndex ("gain", "out") >= 0);
    // The cycle then wraps back to the full chain (a rig load)

    if (! scriptOk)
    {
        std::printf ("edit-test: FAIL (an editor operation was refused)\n");
        return 1;
    }

    std::vector<std::pair<const char*, Samples>> inputs;
    if (! loadInputs (inputs))
        return 1;
    const bool pass = clickSection (inputs, cycle, block);
    std::printf ("edit-test: %s\n", pass ? "PASS" : "FAIL");
    return pass ? 0 : 1;
}
