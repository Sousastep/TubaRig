// SPDX-License-Identifier: GPL-2.0-or-later
#include "DriftTest.h"

#include "engine/core/Subdivision.h"
#include "engine/graph/BlockRegistry.h"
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
/** A synced block (8d) run on its own for 5 minutes, block by block, with a TempoClock like
    the Engine's: the times its wave crosses 0.5 (interpolated) against the analytic times of
    the same phase. The error at the first crossing (a constant offset) is taken off; what
    remains must stay under a sample. LFO Classic: synced sine 1/4, rising through 0.5 at a
    quarter of each beat. Tremolo Classic: synced 1/4, depth 100 % on a constant input,
    falling through 0.5 at a quarter of each beat. LFO JB (kind 2): its default triangle at
    1/4, rising through 0.5 at 11/12 of each beat. */
struct SyncedResult
{
    double drift = 0.0, maxError = 0.0;
    long long crossings = 0;
};

SyncedResult runSynced (int kind, double sr, int block, double bpm)
{
    const bool tremolo = kind == 1;
    auto node = tremolo     ? tubarig::BlockRegistry::getInstance().create ("Tremolo", "Classic")
              : kind == 2 ? tubarig::BlockRegistry::getInstance().create ("LFO", "JB")
                            : tubarig::BlockRegistry::getInstance().create ("LFO", "Classic");
    SyncedResult r;
    if (node == nullptr)
    {
        r.maxError = 1.0e9;
        return r;
    }
    const auto set = [&node] (const char* id, float v) { node->setParam (node->findParam (id), v); };
    if (kind != 2)  // LFO JB is always synced (default 1/4)
        set ("sync", 1.0f);
    set ("subdiv", static_cast<float> (tubarig::subdivQuarter));
    if (tremolo)
        set ("depth", 100.0f);
    node->prepareNode (sr, block);
    tubarig::TempoClock clock;
    clock.setBpm (bpm);
    clock.prepare (sr);

    tubarig::ChannelBuffer in, out;
    in.allocate (1, block);
    out.allocate (2, block);
    std::fill_n (in.channel (0), block, 1.0f);
    tubarig::AnalysisContext analysis;
    tubarig::ControlPorts control;
    control.analysis = &analysis;
    tubarig::AudioPorts audio;
    audio.inputs[0] = &in;
    audio.numInputs = tremolo ? 1 : 0;
    audio.outputs[0] = &out;
    audio.numOutputs = 1;

    const auto total = static_cast<long long> (minutes * 60.0 * sr);
    const long double samplesPerBeat = 60.0L * static_cast<long double> (sr) / static_cast<long double> (bpm);
    double last = tremolo ? 1.0 : 0.0, firstError = 0.0;
    for (long long pos = 0; pos < total; pos += block)
    {
        const int n = static_cast<int> (std::min<long long> (block, total - pos));
        const auto tempo = clock.advance (n);
        control.tempo = &tempo;
        node->processNode (audio, control, n);
        const float* o = out.channel (0);
        for (int i = 0; i < n; ++i)
        {
            const double v = static_cast<double> (o[i]);
            const bool crossed = tremolo ? (last > 0.5 && v <= 0.5) : (last < 0.5 && v >= 0.5);
            if (crossed && pos + i > 0)
            {
                const double t = static_cast<double> (pos + i - 1) + (last - 0.5) / (last - v);
                const auto k = static_cast<long double> (r.crossings);
                const double expected = static_cast<double> ((k + 0.25L) * samplesPerBeat);
                const double error = t - expected;
                if (r.crossings == 0)
                    firstError = error;
                r.maxError = std::max (r.maxError, std::fabs (error - firstError));
                r.drift = std::fabs (error - firstError) / minutes;
                ++r.crossings;
            }
            last = v;
        }
    }
    return r;
}

/** Synced echoes (8e), run on their own for 5 minutes like runSynced(). Delay Digital (sync
    1/4, no feedback, mix 100): a click on every beat's first sample comes back exactly one
    beat (a fractional number of samples) later. Stutter (1/4, no band-pass, wet at 0 dB,
    engaged between beats 0.6 and 1): one click at beat 0.5 is in the first beat of the half
    note the buffer freezes at beat 2, and every grain (one per beat from beat 1) plays it
    half a beat in, on its `stutter` outlet, for the whole 5 minutes. Each echo's position is the
    centroid of the samples around it (the Delay's Hermite reads reproduce linear functions, so
    that is the exact fractional delay; the Stutter's fast cubic is within 0.1 sample of it),
    against the analytic time.
    Looper Overdub (8h2; 4 bars, quantize Free, recording from sample 0): a click at beat 0.5
    comes back every 16 beats (one loop) for the whole 5 minutes, on its `loop` outlet (its
    position is the beat grid, read with Hermite interpolation). */
SyncedResult runEchoes (int kind, double sr, int block, double bpm)
{
    const bool stutter = kind == 1, looper = kind == 2;
    auto node = stutter  ? tubarig::BlockRegistry::getInstance().create ("Stutter", "")
              : looper ? tubarig::BlockRegistry::getInstance().create ("Looper", "Overdub")
                       : tubarig::BlockRegistry::getInstance().create ("Delay", "Digital");
    SyncedResult r;
    if (node == nullptr)
    {
        r.maxError = 1.0e9;
        return r;
    }
    const auto set = [&node] (const char* id, float v) { node->setParam (node->findParam (id), v); };
    set ("subdiv", static_cast<float> (tubarig::subdivQuarter));
    if (stutter)
    {
        set ("wet_db", 0.0f);
        set ("bandpass", 0.0f);  // its phase would move the centroid
    }
    else if (looper)
    {
        set ("quantize", 0.0f);
        set ("looper_length", 3.0f);  // 4 bars
        set ("button", 1.0f);         // pressed on sample 0, released after the first block
    }
    else
    {
        set ("sync", 1.0f);
        set ("feedback", 0.0f);
        set ("mix", 100.0f);
    }
    node->prepareNode (sr, block);
    tubarig::TempoClock clock;
    clock.setBpm (bpm);
    clock.prepare (sr);

    tubarig::ChannelBuffer in, out, dryOut;
    in.allocate (1, block);
    out.allocate (stutter || looper ? 2 : 1, block);
    dryOut.allocate (2, block);
    tubarig::AnalysisContext analysis;
    tubarig::ControlPorts control;
    control.analysis = &analysis;
    tubarig::AudioPorts audio;
    audio.inputs[0] = &in;
    audio.numInputs = 1;
    audio.outputs[0] = &out;
    audio.numOutputs = 1;
    if (stutter || looper)
    {
        audio.outputs[1] = &dryOut;  // the Stutter's or Looper's `dry` outlet
        audio.numOutputs = 2;
    }

    const auto total = static_cast<long long> (minutes * 60.0 * sr);
    const long double samplesPerBeat = 60.0L * static_cast<long double> (sr) / static_cast<long double> (bpm);
    const long long stutterClick = static_cast<long long> (std::ceil (0.5L * samplesPerBeat));
    long long nextClick = stutter || looper ? stutterClick : analyticStart (1, bpm, sr);
    long long clickBeat = 1;  // Delay: the beat of nextClick
    long long echo = 0;       // the echo being looked for
    const auto expectedAt = [&] (long long k) -> long double
    {
        if (looper)
            return static_cast<long double> (stutterClick) + static_cast<long double> (k + 1) * 16.0L * samplesPerBeat;
        return stutter ? static_cast<long double> (stutterClick) + static_cast<long double> (k + 1) * samplesPerBeat
                       : static_cast<long double> (analyticStart (k + 1, bpm, sr)) + samplesPerBeat;
    };
    constexpr int half = 6;
    std::vector<float> history (64, 0.0f);  // the last 64 output samples, by absolute index & 63
    double firstError = 0.0;
    bool engaged = false;
    for (long long pos = 0; pos < total; pos += block)
    {
        const int n = static_cast<int> (std::min<long long> (block, total - pos));
        if (stutter && ! engaged && static_cast<long double> (pos) >= 0.6L * samplesPerBeat)
        {
            set ("active", 1.0f);
            engaged = true;
        }
        float* x = in.channel (0);
        std::fill_n (x, n, 0.0f);
        while (nextClick < pos + n)
        {
            if (nextClick >= pos)
                x[nextClick - pos] = 1.0f;
            if (stutter || looper)
                nextClick = total;
            else
                nextClick = analyticStart (++clickBeat, bpm, sr);
        }
        const auto tempo = clock.advance (n);
        control.tempo = &tempo;
        node->processNode (audio, control, n);
        if (looper && pos == 0)
            set ("button", 0.0f);
        const float* o = out.channel (0);
        for (int i = 0; i < n; ++i)
        {
            const long long s = pos + i;
            history[static_cast<std::size_t> (s & 63)] = o[i];
            const long double expected = expectedAt (echo);
            const auto centre = static_cast<long long> (std::llround (static_cast<double> (expected)));
            if (s == centre + half)
            {
                long double sum = 0.0L, weight = 0.0L;
                for (long long k = centre - half; k <= centre + half; ++k)
                {
                    const auto v = static_cast<long double> (history[static_cast<std::size_t> (k & 63)]);
                    sum += static_cast<long double> (k) * v;
                    weight += v;
                }
                const double error = weight != 0.0L ? static_cast<double> (sum / weight - expected) : 1.0e9;
                if (echo == 0)
                    firstError = error;
                r.maxError = std::max (r.maxError, std::fabs (error));
                r.drift = std::fabs (error - firstError) / minutes;
                ++r.crossings;
                ++echo;
            }
        }
    }
    return r;
}
/** The Metronome (8g) on its own for 5 minutes, clicks on the beats and 1/8 subdivisions,
    on its audio outlet. Each click's position is the energy centroid of its samples
    (its tone and envelope are evaluated at the click's exact fractional start, so the
    centroid moves with it), against the analytic time of its grid line. The first click of
    each kind (accent, beat, 1/8) gives that kind's constant centroid offset; what remains
    must stay under a sample. */
SyncedResult runMetronome (double sr, int block, double bpm)
{
    auto node = tubarig::BlockRegistry::getInstance().create ("Metronome", "");
    SyncedResult r;
    if (node == nullptr)
    {
        r.maxError = 1.0e9;
        return r;
    }
    node->setParam (node->findParam ("subdiv_click"), 1.0f);  // 1/8
    node->setParam (node->findParam ("level_db"), 0.0f);
    node->prepareNode (sr, block);
    tubarig::TempoClock clock;
    clock.setBpm (bpm);
    clock.setBeatsPerBar (4);
    clock.prepare (sr);

    tubarig::ChannelBuffer out;
    out.allocate (1, block);
    tubarig::AnalysisContext analysis;
    tubarig::ControlPorts control;
    control.analysis = &analysis;
    tubarig::AudioPorts audio;
    audio.outputs[0] = &out;
    audio.numOutputs = 1;

    const auto total = static_cast<long long> (minutes * 60.0 * sr);
    const long double samplesPerLine = 30.0L * static_cast<long double> (sr) / static_cast<long double> (bpm);
    const auto window = static_cast<long long> (0.09 * sr);  // a click is at most 84 ms long
    constexpr long long mask = 16383;
    std::vector<float> history (static_cast<std::size_t> (mask + 1), 0.0f);
    double firstError[3] = {};
    bool seen[3] = {};
    long long line = 0;
    for (long long pos = 0; pos < total; pos += block)
    {
        const int n = static_cast<int> (std::min<long long> (block, total - pos));
        const auto tempo = clock.advance (n);
        control.tempo = &tempo;
        node->processNode (audio, control, n);
        const float* o = out.channel (0);
        for (int i = 0; i < n; ++i)
        {
            const long long s = pos + i;
            history[static_cast<std::size_t> (s & mask)] = o[i];
            const long double expected = static_cast<long double> (line) * samplesPerLine;
            const auto from = static_cast<long long> (std::floor (static_cast<double> (expected)));
            if (s != from + window)
                continue;
            long double sum = 0.0L, weight = 0.0L;
            for (long long k = from; k <= from + window; ++k)
            {
                const auto v = static_cast<long double> (history[static_cast<std::size_t> (k & mask)]);
                sum += static_cast<long double> (k) * v * v;
                weight += v * v;
            }
            const int kind = line % 2 != 0 ? 2 : ((line / 2) % 4 == 0 ? 0 : 1);
            const double error = weight != 0.0L ? static_cast<double> (sum / weight - expected) : 1.0e9;
            if (! seen[kind])
            {
                seen[kind] = true;
                firstError[kind] = error;
            }
            const double relative = std::fabs (error - firstError[kind]);
            r.maxError = std::max (r.maxError, relative);
            r.drift = std::max (r.drift, relative / minutes);
            ++r.crossings;
            ++line;
        }
    }
    return r;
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

    // Synced LFO Classic and Tremolo Classic (8d) at every rate and block size
    for (const int kind : { 0, 1, 2 })
    {
        const char* names[] = { "LFO Classic", "Tremolo Classic", "LFO JB" };
        std::printf ("  Synced %s (1/4; one crossing per beat):\n", names[kind]);
        double worst = 0.0, worstMaxSynced = 0.0;
        long long crossings = 0;
        for (const double sr : rates)
            for (const int block : blocks)
            {
                const double bpm = tempos[static_cast<std::size_t> (block) % 3];
                const auto r = runSynced (kind, sr, block, bpm);
                worst = std::max (worst, r.drift);
                worstMaxSynced = std::max (worstMaxSynced, r.maxError);
                crossings += r.crossings;
                const auto expected = static_cast<long long> (minutes * bpm) - 1;
                const bool ok = r.drift < 1.0 && r.maxError < 1.0 && r.crossings >= expected;
                pass = pass && ok;
                if (! ok)
                    std::printf ("    FAIL %6.0f Hz block %d %.3f BPM: drift %.3g smp/min, max %.3g smp, %lld crossings\n", sr, block, bpm, r.drift,
                                 r.maxError, r.crossings);
            }
        std::printf ("    worst drift %.3g samples/min, worst error %.3g samples, %lld crossings checked\n", worst, worstMaxSynced, crossings);
    }

    // Synced Delay Digital and Stutter (8e), Looper Overdub (8h2)
    for (const int kind : { 0, 1, 2 })
    {
        if (kind == 2)
            std::printf ("  Looper Overdub (4 bars; every pass's position):\n");
        else
            std::printf ("  Synced %s (1/4; every echo's position):\n", kind == 1 ? "Stutter" : "Delay Digital");
        double worst = 0.0, worstMaxEcho = 0.0;
        long long echoes = 0;
        for (const double sr : rates)
            for (const int block : blocks)
            {
                const double bpm = tempos[static_cast<std::size_t> (block) % 3];
                const auto r = runEchoes (kind, sr, block, bpm);
                worst = std::max (worst, r.drift);
                worstMaxEcho = std::max (worstMaxEcho, r.maxError);
                echoes += r.crossings;
                const auto expected = static_cast<long long> (minutes * bpm / (kind == 2 ? 16.0 : 1.0)) - 3;
                const bool ok = r.drift < 1.0 && r.maxError < 1.0 && r.crossings >= expected;
                pass = pass && ok;
                if (! ok)
                    std::printf ("    FAIL %6.0f Hz block %d %.3f BPM: drift %.3g smp/min, max %.3g smp, %lld echoes\n", sr, block, bpm, r.drift, r.maxError,
                                 r.crossings);
            }
        std::printf ("    worst drift %.3g samples/min, worst error %.3g samples, %lld echoes checked\n", worst, worstMaxEcho, echoes);
    }

    // Metronome (8g)
    {
        std::printf ("  Metronome (beats + 1/8; every click's position):\n");
        double worst = 0.0, worstMaxClick = 0.0;
        long long clicks = 0;
        for (const double sr : rates)
            for (const int block : blocks)
            {
                const double bpm = tempos[static_cast<std::size_t> (block) % 3];
                const auto r = runMetronome (sr, block, bpm);
                worst = std::max (worst, r.drift);
                worstMaxClick = std::max (worstMaxClick, r.maxError);
                clicks += r.crossings;
                const auto expected = static_cast<long long> (2.0 * minutes * bpm) - 1;
                const bool ok = r.drift < 1.0 && r.maxError < 1.0 && r.crossings >= expected;
                pass = pass && ok;
                if (! ok)
                    std::printf ("    FAIL %6.0f Hz block %d %.3f BPM: drift %.3g smp/min, max %.3g smp, %lld clicks\n", sr, block, bpm, r.drift, r.maxError,
                                 r.crossings);
            }
        std::printf ("    worst drift %.3g samples/min, worst error %.3g samples, %lld clicks checked\n", worst, worstMaxClick, clicks);
    }

    std::printf ("drift-test: %s\n", pass ? "PASS" : "FAIL");
    return pass ? 0 : 1;
}
