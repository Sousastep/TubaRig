// SPDX-License-Identifier: GPL-2.0-or-later
#include "DriftTest.h"

#include "engine/graph/Engine.h"
#include "engine/tempo/TempoClock.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

namespace
{
constexpr double minutes = 5.0;
constexpr double rates[] = { 44100.0, 48000.0, 96000.0 };
constexpr int blocks[] = { 1, 7, 64, 128, 333, 2048 };
constexpr double tempos[] = { 97.3, 123.456, 137.0 };

struct Result
{
    double maxErrorSamples = 0.0;  // largest |position - analytic| over the run, in samples
    double endErrorSamples = 0.0;  // at the end (drift = this / minutes)
    long long beats = 0, beatMisses = 0, barMisses = 0;
};

/** The analytic position (beats) at sample s, in long double. */
long double analyticBeat (long long s, double bpm, double sr)
{
    return static_cast<long double> (s) * static_cast<long double> (bpm) / (60.0L * static_cast<long double> (sr));
}

/** The first sample whose analytic position reaches beat k (ties within 1e-9 beats). */
long long analyticStart (long long k, double bpm, double sr)
{
    return static_cast<long long> (std::ceil ((static_cast<long double> (k) - 1e-9L) * 60.0L * static_cast<long double> (sr) / static_cast<long double> (bpm)));
}

/** TempoClock alone: every chunk's beatAtBlockStart and every beat/bar start against the
    analytic clock. */
Result runClock (double sr, int block, double bpm)
{
    tubarig::TempoClock clock;
    clock.setBpm (bpm);
    clock.setBeatsPerBar (4);
    clock.prepare (sr);

    Result r;
    const auto total = static_cast<long long> (minutes * 60.0 * sr);
    const double samplesPerBeat = 60.0 * sr / bpm;
    long long nextBeat = 0;
    for (long long pos = 0; pos < total; pos += block)
    {
        const int n = static_cast<int> (std::min<long long> (block, total - pos));
        const auto c = clock.advance (n);
        const auto err = std::fabs (static_cast<double> (static_cast<long double> (c.beatAtBlockStart) - analyticBeat (pos, bpm, sr))) * samplesPerBeat;
        r.maxErrorSamples = std::max (r.maxErrorSamples, err);
        r.endErrorSamples = err;

        // Every beat whose analytic start falls in this chunk must be reported there
        while (analyticStart (nextBeat, bpm, sr) < pos + n)
        {
            const long long expected = analyticStart (nextBeat, bpm, sr);
            if (c.beatSample < 0 || pos + c.beatSample != expected)
                ++r.beatMisses;
            const bool bar = nextBeat % 4 == 0;
            if (bar != (c.barSample >= 0) || (bar && pos + c.barSample != expected))
                ++r.barMisses;
            ++r.beats;
            ++nextBeat;
        }
    }
    return r;
}

/** The Engine path (commands through the queue, chunked device blocks): the snapshot's
    position after 5 minutes against the analytic one. */
double runEngine (double sr, int block, double bpm)
{
    tubarig::Engine engine;
    engine.prepare (sr, std::min (block, 512));
    tubarig::RigDescription rig;
    rig.nodes = { { "in", "Input", "", {} }, { "out", "Output", "", {} } };
    rig.cords = { { "in", "out", 0, 0 } };
    if (! engine.setRigNow (rig).empty())
        return 1.0e9;
    engine.setBpm (bpm);

    const auto total = static_cast<long long> (minutes * 60.0 * sr);
    std::vector<float> in (static_cast<std::size_t> (block), 0.0f), outL (in.size()), outR (in.size());
    const float* ins[] = { in.data() };
    float* outs[] = { outL.data(), outR.data() };
    for (long long pos = 0; pos < total; pos += block)
        engine.process (ins, 1, outs, 2, static_cast<int> (std::min<long long> (block, total - pos)));

    const auto t = engine.getTempoSnapshot();
    const long double position = static_cast<long double> (t.beatCount) + static_cast<long double> (t.beatPhase);
    return std::fabs (static_cast<double> (position - analyticBeat (total, bpm, sr))) * 60.0 * sr / bpm;
}
} // namespace

int runDriftTest()
{
    bool pass = true;
    double worstDrift = 0.0, worstMax = 0.0;
    long long misses = 0, beats = 0;

    std::printf ("drift-test: %.0f simulated minutes per case; limit 1 sample per minute\n", minutes);
    std::printf ("  TempoClock (position every chunk, every beat and bar start):\n");
    for (const double sr : rates)
        for (const double bpm : tempos)
        {
            std::printf ("    %6.0f Hz %8.3f BPM  blocks", sr, bpm);
            for (const int block : blocks)
            {
                const auto r = runClock (sr, block, bpm);
                const double drift = r.endErrorSamples / minutes;
                worstDrift = std::max (worstDrift, drift);
                worstMax = std::max (worstMax, r.maxErrorSamples);
                misses += r.beatMisses + r.barMisses;
                beats += r.beats;
                const bool ok = drift < 1.0 && r.maxErrorSamples < 1.0 && r.beatMisses == 0 && r.barMisses == 0;
                pass = pass && ok;
                std::printf (" %d:%s", block, ok ? "ok" : "FAIL");
                if (! ok)
                    std::printf ("(max %.3g smp, %lld/%lld beat/bar misses)", r.maxErrorSamples, r.beatMisses, r.barMisses);
            }
            std::printf ("\n");
        }
    std::printf ("    worst drift %.3g samples/min, worst error %.3g samples, %lld beat starts checked, %lld wrong\n",
                 worstDrift, worstMax, beats, misses);

    // The Engine at a few block sizes per rate (block 1 through the whole engine is slow)
    std::printf ("  Engine (queue, chunking, snapshot):\n");
    double worstEngine = 0.0;
    for (const double sr : rates)
        for (const int block : { 7, 64, 333, 2048 })
        {
            const double bpm = tempos[static_cast<std::size_t> (block) % 3];
            const double err = runEngine (sr, block, bpm);
            worstEngine = std::max (worstEngine, err);
            const bool ok = err / minutes < 1.0;
            pass = pass && ok;
            if (! ok)
                std::printf ("    FAIL %6.0f Hz block %d %.3f BPM: %.3g samples after %.0f min\n", sr, block, bpm, err, minutes);
        }
    std::printf ("    worst %.3g samples after %.0f min\n", worstEngine, minutes);

    std::printf ("drift-test: %s\n", pass ? "PASS" : "FAIL");
    return pass ? 0 : 1;
}
