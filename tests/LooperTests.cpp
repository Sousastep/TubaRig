// SPDX-License-Identifier: GPL-2.0-or-later
// The Looper block (jb.looper port, looper_port/JB_LOOPER_SPEC.md §8).
#include "NodeRunner.h"

#include "engine/blocks/Delay/LooperBlock.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

using namespace tubarig;
using tubarig::test::NodeRunner;

namespace
{
constexpr double pi = 3.141592653589793;
constexpr double sr = 48000.0;
using Params = std::vector<std::pair<const char*, float>>;

/** 2880000 / 2^14 BPM: a beat is exactly 16384 samples at 48 kHz, a 4/4 bar 65536, and every
    beat position and bar-phase step is exact in binary, so loop passes land on exact samples. */
constexpr double exactBpm = 175.78125;
constexpr std::size_t exactBar = 65536;
constexpr std::size_t fade = 960;     // 20 ms
constexpr std::size_t window = 19200; // 400 ms
constexpr std::size_t tapHold = 2400; // 50 ms

std::size_t at (double seconds) { return static_cast<std::size_t> (seconds * sr); }

/** A signal that is never exactly 0: a 110 Hz cosine plus an offset, over [from, to). */
std::vector<float> phrase (std::size_t length, std::size_t from, std::size_t to, double amp = 0.3, double freq = 110.0, double offset = 0.05)
{
    std::vector<float> v (length, 0.0f);
    for (std::size_t i = from; i < std::min (to, length); ++i)
        v[i] = static_cast<float> (amp * std::cos (2.0 * pi * freq * static_cast<double> (i) / sr) + offset);
    return v;
}

/** What the looper writes at buffer index m (1-based) of a recording that started at `press`:
    the input with the 20 ms fade-in. */
float recorded (const std::vector<float>& in, std::size_t press, std::size_t m)
{
    const auto g = static_cast<float> (static_cast<double> (std::min (m, fade)) / static_cast<double> (fade));
    return in[press + m - 1] * g;
}

struct Event
{
    std::size_t at;
    const char* id;  // nullptr: read the status here
    float value = 0.0f;
};

struct Run
{
    std::vector<float> loop, loopR, dry;
    std::vector<std::pair<std::size_t, LooperStatus>> status;

    LooperStatus statusAt (std::size_t s) const
    {
        for (const auto& [where, st] : status)
            if (where == s)
                return st;
        ADD_FAILURE() << "no status read at " << s;
        return {};
    }
};

LooperBlock& looperOf (NodeRunner& r) { return dynamic_cast<LooperBlock&> (r.get()); }

/** Runs `input`, applying each event from its sample on (the run is split there). A status
    read at sample s sees the block after samples 0..s-1. */
Run runLooper (NodeRunner& r, const std::vector<float>& input, std::vector<Event> events)
{
    std::stable_sort (events.begin(), events.end(), [] (const Event& a, const Event& b) { return a.at < b.at; });
    Run out;
    std::size_t from = 0;
    const auto part = [&] (std::size_t to)
    {
        to = std::min (to, input.size());
        if (to <= from)
            return;
        const std::vector<float> chunk (input.begin() + static_cast<long> (from), input.begin() + static_cast<long> (to));
        const auto l = r.runWet (chunk);  // the loop outlet (port 1); r.dry the dry (port 0)
        out.loop.insert (out.loop.end(), l.begin(), l.end());
        out.loopR.insert (out.loopR.end(), r.right.begin(), r.right.end());
        out.dry.insert (out.dry.end(), r.dry.begin(), r.dry.end());
        from = to;
    };
    for (const auto& e : events)
    {
        part (e.at);
        if (e.id == nullptr)
            out.status.push_back ({ e.at, looperOf (r).getLooperStatus() });
        else
            r.set (e.id, e.value);
    }
    part (input.size());
    return out;
}

void press (std::vector<Event>& ev, std::size_t s, std::size_t hold = tapHold)
{
    ev.push_back ({ s, "button", 1.0f });
    ev.push_back ({ s + hold, "button", 0.0f });
}

/** n taps from s (each held 50 ms, 50 ms apart). Returns the sample their group fires on. */
std::size_t taps (std::vector<Event>& ev, std::size_t s, int n)
{
    for (int k = 0; k < n; ++k)
        press (ev, s + static_cast<std::size_t> (k) * 2 * tapHold);
    return s + tapHold + window - 1;  // the window opens on the first release
}

void probe (std::vector<Event>& ev, std::size_t s) { ev.push_back ({ s, nullptr }); }

NodeRunner exactRunner (int block, Params params = { { "looper_length", 2.0f } })
{
    NodeRunner r ("Looper", "", std::move (params), sr, block, 2);
    r.tempoClock.setBpm (exactBpm);
    return r;
}

float maxAbs (const std::vector<float>& v, std::size_t from, std::size_t to)
{
    float m = 0.0f;
    for (std::size_t i = from; i < std::min (to, v.size()); ++i)
        m = std::max (m, std::abs (v[i]));
    return m;
}

double sharpest (const std::vector<float>& v, std::size_t from, std::size_t to)
{
    double m = 0.0;
    for (std::size_t i = std::max<std::size_t> (from, 2); i < std::min (to, v.size()); ++i)
        m = std::max (m, std::abs (static_cast<double> (v[i]) - 2.0 * static_cast<double> (v[i - 1]) + static_cast<double> (v[i - 2])));
    return m;
}

/** The largest |sample| within `half` of `expected`. */
long peakNear (const std::vector<float>& v, double expected, long half = 4)
{
    const auto c = static_cast<long> (std::lround (expected));
    long best = c;
    for (long i = c - half; i <= c + half; ++i)
        if (std::abs (v[static_cast<std::size_t> (i)]) > std::abs (v[static_cast<std::size_t> (best)]))
            best = i;
    return best;
}
} // namespace

//==============================================================================
TEST (Looper, PortsParamsAndRegistry)
{
    const auto node = BlockRegistry::getInstance().create ("Looper", "");
    ASSERT_NE (node, nullptr);
    const auto& info = node->getInfo();
    EXPECT_EQ (info.tailPolicy, TailPolicy::ringOut);
    EXPECT_FALSE (info.latencyMeasurable);
    ASSERT_EQ (info.outputs.size(), 4u);  // dry, loop, mod dry, mod wet
    EXPECT_STREQ (info.outputs[0].name, "dry");   // left
    EXPECT_STREQ (info.outputs[1].name, "loop");  // right
    EXPECT_TRUE (info.dryWetOutputs);
    EXPECT_EQ (info.outputs[0].channels, 2);
    EXPECT_EQ (node->getNumParams(), 2 + EffectNode::numCommonParams);
    const auto& len = node->getParamSpecs()[1];
    EXPECT_STREQ (len.id, "looper_length");
    EXPECT_EQ (len.min, 2.0f);
    EXPECT_EQ (len.max, 16.0f);
    EXPECT_EQ (len.def, 8.0f);
    EXPECT_EQ (node->latencySamples(), 0);
}

// Stopped: the down-stroke starts recording on its own sample (mid-bar), with a 20 ms fade-in;
// the loop plays back exactly one loop later, then every loop; the dry outlet is the input
TEST (Looper, InstantStartFadeInDryAndExactLoop)
{
    const std::size_t L = 2 * exactBar, p = 1000;
    const auto in = phrase (p + 4 * L, p, p + at (0.5));
    auto r = exactRunner (64);
    std::vector<Event> ev;
    press (ev, p);
    probe (ev, p);
    probe (ev, p + 1);
    probe (ev, p + L + 1);
    const auto out = runLooper (r, in, ev);

    EXPECT_EQ (out.statusAt (p).state, LooperState::stopped);
    const auto rec = out.statusAt (p + 1);
    EXPECT_EQ (rec.state, LooperState::recording);  // after the press sample itself
    EXPECT_NEAR (rec.recordProgress, 1.0 / static_cast<double> (L), 1.0e-9);
    // The input had stopped long before the loop end (gate closed): playing, head B on
    EXPECT_EQ (out.statusAt (p + L + 1).state, LooperState::playing);
    EXPECT_TRUE (out.statusAt (p + L + 1).headBActive);

    for (std::size_t i = 0; i < in.size(); ++i)
        ASSERT_EQ (out.dry[i], in[i]) << i;
    EXPECT_EQ (maxAbs (out.loop, 0, p + L), 0.0f);
    // Pass 1 (head B) and 2 (head A): the recording, sample for sample, from its first sample
    for (const std::size_t pass : { std::size_t { 1 }, std::size_t { 2 }, std::size_t { 3 } })
        for (std::size_t j = 0; j < L; ++j)
        {
            const float want = recorded (in, p, j + 1);
            ASSERT_EQ (out.loop[p + pass * L + j], want) << "pass " << pass << ", " << j;
            ASSERT_EQ (out.loopR[p + pass * L + j], want);
        }
    // The fade-in: 1/960 at the first sample, full after 20 ms
    EXPECT_FLOAT_EQ (out.loop[p + L], in[p] / 960.0f);
    EXPECT_FLOAT_EQ (out.loop[p + L + fade], in[p + fade]);
}

// The loop is looper_length bars at the tempo and metre, whatever the bar phase of the press,
// and stays on it pass after pass
TEST (Looper, FreePhaseStartExactBarsAcrossMetres)
{
    struct Case
    {
        double bpm;
        int beatsPerBar, bars, block;
    };
    for (const Case c : { Case { 137.0, 3, 2, 64 }, Case { 100.0, 5, 3, 333 }, Case { 180.0, 7, 2, 1 }, Case { 240.0, 4, 16, 512 } })
    {
        NodeRunner r ("Looper", "", { { "looper_length", static_cast<float> (c.bars) } }, sr, c.block, 2);
        r.tempoClock.setBpm (c.bpm);
        r.tempoClock.setBeatsPerBar (c.beatsPerBar);
        const double L = static_cast<double> (c.bars * c.beatsPerBar) * 60.0 / c.bpm * sr;
        const auto p = static_cast<std::size_t> (12345.0 + 0.37 * static_cast<double> (c.beatsPerBar) * 60.0 / c.bpm * sr);
        const std::size_t click = p + 5000;
        std::vector<float> in (static_cast<std::size_t> (static_cast<double> (p) + 3.2 * L), 0.0f);
        in[click] = 0.8f;
        std::vector<Event> ev;
        press (ev, p);
        const auto out = runLooper (r, in, ev);
        const std::string what = std::to_string (c.bpm) + " BPM " + std::to_string (c.beatsPerBar) + "/4, " + std::to_string (c.bars) + " bars";
        for (int pass = 1; pass <= 3 && static_cast<double> (click) + pass * L + 8.0 < static_cast<double> (in.size()); ++pass)
        {
            const double want = static_cast<double> (click) + pass * L;
            const long got = peakNear (out.loop, want);
            EXPECT_NEAR (static_cast<double> (got), want, 1.0) << what << ", pass " << pass;
            EXPECT_FLOAT_EQ (out.loop[static_cast<std::size_t> (got)], 0.8f) << what;
        }
    }
}

// 40 passes of a 2-bar loop at 300 BPM: every pass within a sample of the analytic time (no drift)
TEST (Looper, PassesDoNotDrift)
{
    NodeRunner r ("Looper", "", { { "looper_length", 2.0f } }, sr, 512, 2);
    r.tempoClock.setBpm (300.0);
    const double L = 8.0 * 60.0 / 300.0 * sr;  // 76800
    const std::size_t p = 3001, click = p + 4000;
    std::vector<float> in (static_cast<std::size_t> (static_cast<double> (p) + 41.0 * L), 0.0f);
    in[click] = 0.5f;
    std::vector<Event> ev;
    press (ev, p);
    const auto out = runLooper (r, in, ev);
    double worst = 0.0;
    for (int pass = 1; pass <= 40; ++pass)
    {
        const double want = static_cast<double> (click) + pass * L;
        worst = std::max (worst, std::abs (static_cast<double> (peakNear (out.loop, want)) - want));
    }
    EXPECT_LE (worst, 1.0);
}

// A note ringing past the loop end is captured until the input stays under -60 dBFS (1 s
// release); the next pass plays that tail (head B) over the new pass's start (head A), summed
TEST (Looper, TailCaptureAndOverlappingHeads)
{
    const std::size_t L = 2 * exactBar, p = 777;
    const std::size_t end = p + L + L / 4;  // the phrase runs a quarter loop past the loop end
    const auto in = phrase (p + 4 * L, p, end);
    auto r = exactRunner (333);
    std::vector<Event> ev;
    press (ev, p);
    probe (ev, p + L + 1);
    probe (ev, end + 47000);
    probe (ev, end + 48001);
    const auto out = runLooper (r, in, ev);

    const auto mid = out.statusAt (p + L + 1);
    EXPECT_EQ (mid.state, LooperState::recording);  // still capturing the tail...
    EXPECT_TRUE (mid.headBActive);                  // ...while head B plays the top
    EXPECT_GT (mid.recordProgress, 1.0f);
    EXPECT_EQ (out.statusAt (end + 47000).state, LooperState::recording);
    EXPECT_EQ (out.statusAt (end + 48001).state, LooperState::playing);

    // Pass 2: head A plays the start while head B plays the captured tail
    const std::size_t k2 = p + 2 * L;
    for (std::size_t j = 0; j < L; ++j)
    {
        const float a = recorded (in, p, j + 1);
        const float b = recorded (in, p, L + 1 + j);
        ASSERT_EQ (out.loop[k2 + j], a + b) << j;
    }
    // ...and head B's tail is in pass 3 too, with no cut at the loop line
    EXPECT_EQ (out.loop[k2 + L + 10], recorded (in, p, 11) + recorded (in, p, L + 11));
    EXPECT_LT (sharpest (out.loop, k2 - 100, k2 + 100), 3.0 * sharpest (in, p + 1000, p + 2000));
}

// At twice the loop length recording stops with a 20 ms fade at the cut, and pass 3's head B
// starts from the top even though it finishes the recording on the sample before (Bug 2)
TEST (Looper, HardCapFadesAndPass3HasNoDropout)
{
    for (const int block : { 1, 64, 333 })
    {
        const std::size_t L = 2 * exactBar, p = 2048;
        const auto in = phrase (p + 4 * L, 0, p + 4 * L);  // never below the gate
        auto r = exactRunner (block);
        std::vector<Event> ev;
        press (ev, p);
        probe (ev, p + 2 * L - 1);
        probe (ev, p + 2 * L + 1);
        const auto out = runLooper (r, in, ev);
        EXPECT_EQ (out.statusAt (p + 2 * L - 1).state, LooperState::recording);
        EXPECT_EQ (out.statusAt (p + 2 * L + 1).state, LooperState::playing);

        const std::size_t recLen = 2 * L;
        const auto buf = [&] (std::size_t m)
        {
            float v = recorded (in, p, m);
            if (m + fade > recLen)  // the end fade: 0 at the last sample
                v *= static_cast<float> (static_cast<double> (recLen - m) / static_cast<double> (fade));
            return v;
        };
        const std::size_t k1 = p + L, k2 = p + 2 * L, k3 = p + 3 * L;
        // The end of head B's first play (its faded last 20 ms) under head A's pass 2
        for (std::size_t m = recLen - 2 * fade; m <= recLen; ++m)
        {
            const std::size_t s = k1 + m - 1;
            ASSERT_EQ (out.loop[s], buf (m - (k2 - k1)) + buf (m)) << "block " << block << ", m " << m;
        }
        // Pass 3: head A carries on, head B starts again from the top at once
        for (std::size_t j = 0; j < 5000; ++j)
            ASSERT_EQ (out.loop[k3 + j], buf (k3 - k2 + 1 + j) + buf (j + 1)) << "block " << block << ", pass 3 sample " << j;
        EXPECT_GT (std::abs (out.loop[k3 + fade]), 0.2f);
        // No click at the cut: the linear fades leave only slope corners (~ level / 960), where
        // a cut without the end fade steps by up to 0.35
        EXPECT_LT (sharpest (out.loop, k3 - 2000, k3 + 2000), 0.001) << "block " << block;
    }
}

// One tap while playing: the sounding pass finishes, no new pass starts, then stopped. Live
// input during stopping doesn't send it back to playing (Bug 3)
TEST (Looper, GracefulStopWithLiveInputNeverReverts)
{
    const std::size_t L = 2 * exactBar, p = 500;
    const std::size_t k2 = p + 2 * L, k3 = p + 3 * L;
    auto in = phrase (p + 5 * L, p, p + at (0.5));
    const auto live = phrase (in.size(), k2 + 5000, in.size(), 0.5, 220.0, 0.0);  // loud, from pass 2 on
    for (std::size_t i = 0; i < in.size(); ++i)
        in[i] += live[i];
    auto r = exactRunner (64);
    std::vector<Event> ev;
    press (ev, p);
    const std::size_t stopAt = taps (ev, k2 + 10000, 1);
    probe (ev, stopAt);
    probe (ev, stopAt + 1);
    for (std::size_t s = stopAt + 1000; s < k3; s += 20000)
        probe (ev, s);
    probe (ev, k3);
    probe (ev, k3 + 1);
    const auto out = runLooper (r, in, ev);

    EXPECT_EQ (out.statusAt (stopAt).state, LooperState::playing);
    EXPECT_EQ (out.statusAt (stopAt + 1).state, LooperState::stopping);
    for (std::size_t s = stopAt + 1000; s < k3; s += 20000)
        EXPECT_EQ (out.statusAt (s).state, LooperState::stopping) << s;
    EXPECT_EQ (out.statusAt (k3).state, LooperState::stopping);  // head A's last sample is k3 - 1
    EXPECT_EQ (out.statusAt (k3 + 1).state, LooperState::stopped);
    // Pass 2 played to its end; nothing after
    for (std::size_t j = 0; j < L; ++j)
        ASSERT_EQ (out.loop[k2 + j], recorded (in, p, j + 1)) << j;
    EXPECT_EQ (maxAbs (out.loop, k3, out.loop.size()), 0.0f);
    EXPECT_EQ (out.statusAt (k3 + 1).recordProgress, 0.0f);
}

// 2, 3 or 4 taps clear from recording, playing and stopping: a 20 ms fade, then stopped and
// ready at once; a new recording holds only new audio, at its own length
TEST (Looper, MultiTapClearFromEveryStateAtAnyBlockSize)
{
    enum From { recording, playing, stopping };
    for (const int block : { 1, 64, 333 })
        for (const From from : { recording, playing, stopping })
            for (const int n : { 2, 3, 4 })
            {
                const std::size_t L = 2 * exactBar, p = 500;
                // The first loop: an old phrase that rings a third of a loop past the loop end
                const std::size_t k1 = p + L;
                std::size_t tapsAt = from == recording ? p + 20000 : k1 + 4 * L / 5;  // playing: the tail is captured by then
                std::vector<Event> ev;
                press (ev, p);
                if (from == stopping)
                    tapsAt = taps (ev, tapsAt, 1) + 2000;
                const std::size_t c = taps (ev, tapsAt, n);
                const std::size_t p2 = c + fade + 3000;  // record again right after
                const std::size_t total = p2 + 3 * L;
                auto in = phrase (total, p, p + L + L / 3);
                const auto newer = phrase (total, p2, p2 + at (0.4), 0.2, 300.0, -0.03);
                for (std::size_t i = p2; i < total; ++i)
                    in[i] = newer[i];
                press (ev, p2);
                probe (ev, c);
                probe (ev, c + fade - 1);
                probe (ev, c + fade);
                probe (ev, p2 + 1);
                auto r = exactRunner (block);
                const auto out = runLooper (r, in, ev);
                const std::string what = "block " + std::to_string (block) + ", from " + std::to_string (from) + ", " + std::to_string (n) + " taps";

                EXPECT_EQ (out.statusAt (c).state, from == recording ? LooperState::recording : from == playing ? LooperState::playing : LooperState::stopping) << what;
                EXPECT_EQ (out.statusAt (c + fade - 1).state, out.statusAt (c).state) << what;  // still fading
                EXPECT_EQ (out.statusAt (c + fade).state, LooperState::stopped) << what;        // the fade's last sample was c + 959
                EXPECT_EQ (out.statusAt (p2 + 1).state, LooperState::recording) << what;
                if (from == recording)
                    EXPECT_EQ (maxAbs (out.loop, 0, p2 + L), 0.0f) << what;
                // The fade: never above the falling ramp, silent after it
                const float peak = maxAbs (in, p, p + L);
                for (std::size_t j = 0; j < fade; ++j)
                    ASSERT_LE (std::abs (out.loop[c + j]), 2.0f * peak * (1.0f - static_cast<float> (j + 1) / 960.0f) + 1.0e-6f) << what << ", " << j;
                EXPECT_EQ (maxAbs (out.loop, c + fade, p2 + L), 0.0f) << what;
                // The new loop: only the new phrase, one loop long, no stale old audio
                for (std::size_t j = 0; j < 2 * L; ++j)
                    ASSERT_EQ (out.loop[p2 + L + j], recorded (in, p2, (j % L) + 1)) << what << ", " << j;
            }
}

// Holds of 400 ms or more are not taps; a single tap while recording is ignored
TEST (Looper, LongHoldsAndRecordingTapsAreIgnored)
{
    const std::size_t L = 2 * exactBar, p = 500;
    const auto in = phrase (p + 4 * L, p, p + at (0.5));
    auto r = exactRunner (64);
    std::vector<Event> ev;
    press (ev, p);
    taps (ev, p + 30000, 1);                 // a single tap while recording
    press (ev, p + L + 10000, at (0.45));    // a long hold while playing
    press (ev, p + L + 50000, at (0.40));    // exactly 400 ms
    probe (ev, p + L - 1);
    probe (ev, p + L + 50000 + at (0.4) + window + 10);
    const auto out = runLooper (r, in, ev);
    EXPECT_EQ (out.statusAt (p + L - 1).state, LooperState::recording);
    EXPECT_EQ (out.statusAt (p + L + 50000 + at (0.4) + window + 10).state, LooperState::playing);
    for (std::size_t j = 0; j < L; ++j)
        ASSERT_EQ (out.loop[p + 3 * L + j], recorded (in, p, j + 1));
}

// looper_length changes take effect only once stopped
TEST (Looper, LengthLatchesOnlyWhileStopped)
{
    const std::size_t bar = exactBar, p = 500;
    auto r = exactRunner (64);
    std::vector<Event> ev;
    press (ev, p);
    ev.push_back ({ p + 10000, "looper_length", 4.0f });  // while recording
    probe (ev, p + 20000);
    probe (ev, p + 2 * bar + 1);
    const std::size_t stopAt = taps (ev, p + 2 * bar + 30000, 1);
    // Head B (pass 1) ends at p + 4 bars: stopped
    probe (ev, p + 4 * bar + 1);
    const std::size_t p2 = p + 4 * bar + 5000;
    press (ev, p2);
    probe (ev, p2 + 1);
    std::vector<float> in (p2 + 10 * bar, 0.0f);
    in[p + 3000] = 0.7f;
    in[p2 + 3000] = 0.6f;
    const auto out = runLooper (r, in, ev);
    ASSERT_LT (stopAt, p + 3 * bar);

    EXPECT_EQ (out.statusAt (p + 20000).activeBars, 2);
    EXPECT_EQ (out.statusAt (p + 2 * bar + 1).state, LooperState::playing);  // looped at 2 bars
    EXPECT_EQ (out.statusAt (p + 2 * bar + 1).activeBars, 2);
    EXPECT_EQ (out.loop[p + 2 * bar + 3000], 0.7f);
    EXPECT_EQ (out.statusAt (p + 4 * bar + 1).state, LooperState::stopped);
    EXPECT_EQ (out.statusAt (p + 4 * bar + 1).activeBars, 4);
    EXPECT_EQ (out.statusAt (p2 + 1).activeBars, 4);
    // The new loop is 4 bars
    EXPECT_EQ (maxAbs (out.loop, p2, p2 + 4 * bar), 0.0f);
    EXPECT_EQ (out.loop[p2 + 4 * bar + 3000], 0.6f);
    EXPECT_EQ (out.loop[p2 + 8 * bar + 3000], 0.6f);
}

// LooperStatus in all four states
TEST (Looper, StatusAcrossStates)
{
    const std::size_t L = 2 * exactBar, p = 500;
    const auto in = phrase (p + 5 * L, p, p + L + L / 4);
    auto r = exactRunner (64, { { "looper_length", 2.0f } });
    std::vector<Event> ev;
    probe (ev, 100);
    press (ev, p);
    probe (ev, p + L / 2);
    probe (ev, p + L + L / 8);
    probe (ev, p + 2 * L + L / 4);
    const std::size_t stopAt = taps (ev, p + 3 * L + L / 2, 1);
    probe (ev, stopAt + 1);
    probe (ev, p + 6 * L);
    std::vector<float> longer = in;
    longer.resize (p + 6 * L + 10, 0.0f);
    const auto out = runLooper (r, longer, ev);

    const auto idle = out.statusAt (100);
    EXPECT_EQ (idle.state, LooperState::stopped);
    EXPECT_EQ (idle.activeBars, 2);
    EXPECT_FALSE (idle.headAActive || idle.headBActive);

    const auto rec = out.statusAt (p + L / 2);
    EXPECT_EQ (rec.state, LooperState::recording);
    EXPECT_NEAR (rec.recordProgress, 0.5f, 1.0e-4f);
    EXPECT_FALSE (rec.headBActive);

    const auto tail = out.statusAt (p + L + L / 8);
    EXPECT_EQ (tail.state, LooperState::recording);
    EXPECT_NEAR (tail.recordProgress, 1.125f, 1.0e-4f);
    EXPECT_TRUE (tail.headBActive);
    EXPECT_NEAR (tail.headBProgress, 0.125f, 1.0e-4f);

    const auto play = out.statusAt (p + 2 * L + L / 4);
    EXPECT_EQ (play.state, LooperState::playing);
    EXPECT_EQ (play.recordProgress, 0.0f);
    EXPECT_TRUE (play.headAActive);
    EXPECT_NEAR (play.headAProgress, 0.25f, 1.0e-4f);
    EXPECT_TRUE (play.headBActive);  // still in the tail: past the loop, under 2
    EXPECT_GT (play.headBProgress, 1.0f);

    EXPECT_EQ (out.statusAt (stopAt + 1).state, LooperState::stopping);
    const auto done = out.statusAt (p + 6 * L);
    EXPECT_EQ (done.state, LooperState::stopped);
    EXPECT_FALSE (done.headAActive || done.headBActive);
    EXPECT_EQ (done.headAProgress, 0.0f);
}

// Ring-out bypass: playing -> stopping (the sounding pass rings out; nothing new starts). The
// node stops running once its output has been silent for 100 ms, so un-bypassing a looper
// that is still stopping clears it (20 ms fade). The first pass of a recording is cleared;
// nothing records while bypassed
TEST (Looper, BypassRingsOutOrClears)
{
    const std::size_t L = 2 * exactBar, p = 500;
    {
        const auto in = phrase (p + 4 * L, p, p + at (0.5));
        auto r = exactRunner (64);
        std::vector<Event> ev;
        press (ev, p);
        ev.push_back ({ p + L + 1000, "bypass", 1.0f });
        probe (ev, p + L + 1001);
        const std::size_t back = p + L + at (1.5);
        ev.push_back ({ back, "bypass", 0.0f });
        probe (ev, back);
        probe (ev, back + fade);
        const auto out = runLooper (r, in, ev);
        EXPECT_EQ (out.statusAt (p + L + 1001).state, LooperState::stopping);
        EXPECT_EQ (out.statusAt (back).state, LooperState::stopping);
        EXPECT_EQ (out.statusAt (back + fade).state, LooperState::stopped);
        // Head B's pass rings out (the input is silent then, so port 0 is the loop alone)
        for (std::size_t j = 2000; j < at (0.5); ++j)
            ASSERT_EQ (out.loop[p + L + j], recorded (in, p, j + 1)) << j;
        // No new pass
        EXPECT_EQ (maxAbs (out.loop, p + 2 * L, out.loop.size()), 0.0f);
    }
    {
        const auto in = phrase (p + 3 * L, p, p + 3 * L);
        auto r = exactRunner (64);
        std::vector<Event> ev;
        press (ev, p);
        ev.push_back ({ p + 30000, "bypass", 1.0f });
        probe (ev, p + 30000 + fade);
        press (ev, p + 60000);  // ignored while bypassed
        probe (ev, p + 60001);
        const auto out = runLooper (r, in, ev);
        EXPECT_EQ (out.statusAt (p + 30000 + fade).state, LooperState::stopped);
        EXPECT_EQ (out.statusAt (p + 60001).state, LooperState::stopped);
        EXPECT_EQ (maxAbs (out.loop, 0, p + 30000), 0.0f);  // bypassed, port 0 carries the dry
    }
}
