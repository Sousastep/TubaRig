// SPDX-License-Identifier: GPL-2.0-or-later
// 8g: the Metronome, wired to Output blocks like any source.
#include "NodeRunner.h"

#include "engine/blocks/Performance/MetronomeBlock.h"
#include "engine/graph/Engine.h"
#include "engine/graph/RigEdits.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace tubarig;
using tubarig::test::NodeRunner;

namespace
{
constexpr double pi = 3.141592653589793;
using Params = std::vector<std::pair<const char*, float>>;

double toDb (float v) { return 20.0 * std::log10 (std::max (static_cast<double> (v), 1.0e-12)); }

float maxAbs (const std::vector<float>& v, std::size_t from, std::size_t to)
{
    float m = 0.0f;
    for (std::size_t i = from; i < std::min (to, v.size()); ++i)
        m = std::max (m, std::abs (v[i]));
    return m;
}

/** Click onsets: the first sample above `threshold` after at least `gap` samples at or under it
    (0: exact silence between clicks). */
std::vector<std::size_t> onsets (const std::vector<float>& v, std::size_t gap = 16, float threshold = 0.0f)
{
    std::vector<std::size_t> out;
    std::size_t zeros = gap;
    for (std::size_t i = 0; i < v.size(); ++i)
    {
        if (std::abs (v[i]) <= threshold)
        {
            ++zeros;
            continue;
        }
        if (zeros >= gap)
            out.push_back (i);
        zeros = 0;
    }
    return out;
}

/** Input -> Output 1-2; with a Metronome, wired to its own Output on `clickOutputs`
    (first_channel), or left unwired when that is -1. */
RigDescription rig (bool withMetronome, Params metronomeParams = {}, int clickOutputs = 2)
{
    RigDescription r;
    r.nodes = { { "in", "Input", "", {} }, { "out", "Output", "", {} } };
    r.cords = { { "in", "out", 0, 0 } };
    if (withMetronome)
    {
        RigDescription::Node m { "metronome", "Metronome", "", {} };
        for (const auto& [id, value] : metronomeParams)
            m.params.push_back ({ id, value });
        r.nodes.push_back (m);
        if (clickOutputs >= 0)
        {
            r.nodes.push_back ({ "click", "Output", "", { { "first_channel", static_cast<float> (clickOutputs) } } });
            r.cords.push_back ({ "metronome", "click", 0, 0 });
        }
    }
    return r;
}

/** Runs the engine for `seconds` over a 55 Hz sine into input 0; returns every output channel. */
std::vector<std::vector<float>> render (Engine& engine, double sr, int block, double seconds, int numOutputs)
{
    const auto total = static_cast<std::size_t> (seconds * sr);
    std::vector<float> in (total);
    for (std::size_t i = 0; i < total; ++i)
        in[i] = 0.3f * static_cast<float> (std::sin (2.0 * pi * 55.0 * static_cast<double> (i) / sr));
    std::vector<std::vector<float>> out (static_cast<std::size_t> (numOutputs), std::vector<float> (total));
    std::vector<float*> outs (static_cast<std::size_t> (numOutputs));
    for (std::size_t pos = 0; pos < total; pos += static_cast<std::size_t> (block))
    {
        const int n = static_cast<int> (std::min<std::size_t> (static_cast<std::size_t> (block), total - pos));
        const float* ins[] = { in.data() + pos };
        for (std::size_t ch = 0; ch < outs.size(); ++ch)
            outs[ch] = out[ch].data() + pos;
        engine.process (ins, 1, outs.data(), numOutputs, n);
    }
    return out;
}
} // namespace

TEST (Metronome, ClicksGoWhereTheirOutputBlockSends)
{
    constexpr double sr = 48000.0;
    constexpr int block = 64;

    // Reference: the same rig without a Metronome
    Engine plain;
    plain.prepare (sr, block);
    ASSERT_EQ (plain.setRigNow (rig (false)), "");
    const auto reference = render (plain, sr, block, 2.0, 4);

    // Metronome -> an Output on 3-4 (a monitor pair): mains bit-identical, clicks on 3-4 only
    Engine monitor;
    monitor.prepare (sr, block);
    ASSERT_EQ (monitor.setRigNow (rig (true)), "");
    const auto out = render (monitor, sr, block, 2.0, 4);
    EXPECT_EQ (out[0], reference[0]);
    EXPECT_EQ (out[1], reference[1]);
    EXPECT_EQ (maxAbs (reference[2], 0, reference[2].size()), 0.0f);
    EXPECT_GT (maxAbs (out[2], 0, out[2].size()), 0.1f);
    EXPECT_EQ (out[2], out[3]);  // mono outlet, duplicated by the Output block
    EXPECT_EQ (onsets (out[2], 480, 1.0e-3f).size(), 4u);  // beats 1-4 at 120 BPM in 2 s (the Output's DC blocker leaves a tiny tail)

    // Unwired: silent everywhere but the mains
    Engine unwired;
    unwired.prepare (sr, block);
    ASSERT_EQ (unwired.setRigNow (rig (true, {}, -1)), "");
    const auto unwiredOut = render (unwired, sr, block, 2.0, 4);
    EXPECT_EQ (unwiredOut[0], reference[0]);
    EXPECT_EQ (unwiredOut[1], reference[1]);
    EXPECT_EQ (maxAbs (unwiredOut[2], 0, unwiredOut[2].size()), 0.0f);

    // A 2-output device: the Output on 3-4 has nowhere to go, the mains are untouched
    Engine twoChannel;
    twoChannel.prepare (sr, block);
    ASSERT_EQ (twoChannel.setRigNow (rig (true)), "");
    const auto twoOut = render (twoChannel, sr, block, 2.0, 2);
    EXPECT_EQ (twoOut[0], reference[0]);
    EXPECT_EQ (twoOut[1], reference[1]);

    // Wired to an Output on 1-2 (on purpose), with trim_out -6 dB: mains = rig + click at -6 dB
    Engine toMain;
    toMain.prepare (sr, block);
    ASSERT_EQ (toMain.setRigNow (rig (true, { { "trim_out", -6.0f } }, 0)), "");
    const auto mainOut = render (toMain, sr, block, 2.0, 2);
    double worst = 0.0;
    for (std::size_t i = 0; i < mainOut[0].size(); ++i)
        worst = std::max (worst, std::abs (static_cast<double> (mainOut[0][i] - reference[0][i]) - 0.5011872 * static_cast<double> (out[2][i])));
    EXPECT_LT (worst, 1.0e-5);
}

TEST (Metronome, AccentIsLouderByAccentDb)
{
    constexpr double sr = 48000.0;
    const double beat = 0.5 * sr;  // 120 BPM
    const std::vector<float> silence (static_cast<std::size_t> (2.2 * sr));
    float accentAtZero = 0.0f;
    for (const double accent : { 0.0, 6.0, 12.0 })
    {
        NodeRunner r ("Metronome", "", { { "accent_db", static_cast<float> (accent) }, { "level_db", -12.0f } }, sr, 64);
        const auto m = r.run (silence);
        const float one = maxAbs (m, 0, static_cast<std::size_t> (0.2 * sr));
        const float two = maxAbs (m, static_cast<std::size_t> (beat), static_cast<std::size_t> (beat + 0.2 * sr));
        const float three = maxAbs (m, static_cast<std::size_t> (2.0 * beat), static_cast<std::size_t> (2.0 * beat + 0.2 * sr));
        const float five = maxAbs (m, static_cast<std::size_t> (4.0 * beat), static_cast<std::size_t> (4.0 * beat + 0.2 * sr));
        EXPECT_NEAR (toDb (one) - toDb (two), accent, 1.0) << accent;
        EXPECT_NEAR (toDb (two), toDb (three), 0.5);
        EXPECT_NEAR (toDb (five), toDb (one), 0.05);  // the next bar's beat 1
        EXPECT_NEAR (toDb (two), -12.0, 1.5);         // level_db sets the beat click's peak
        if (accent == 0.0)
            accentAtZero = one;
        else  // same click shape, scaled exactly
            EXPECT_NEAR (toDb (one) - toDb (accentAtZero), accent, 0.01);
    }
}

TEST (Metronome, SubdivisionsLandAtExactFractions)
{
    constexpr double bpm = 137.0;
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
        for (const int block : { 1, 7, 64, 333, 2048 })
            for (const int subdiv : { 0, 1, 2, 3 })
            {
                const int d = MetronomeBlock::divisionsFor[subdiv];
                // Sub level: the default (-6 dB) on 1/8, then -12 and 0 dB
                constexpr float subDbFor[] = { -6.0f, -6.0f, -12.0f, 0.0f };
                const float subDb = subDbFor[subdiv];
                std::vector<std::pair<const char*, float>> params { { "subdiv_click", static_cast<float> (subdiv) } };
                if (subdiv >= 2)
                    params.emplace_back ("sub_db", subDb);
                NodeRunner r ("Metronome", "", params, sr, block);
                r.tempoClock.setBpm (bpm);
                r.tempoClock.setBeatsPerBar (3);
                const double seconds = 3.0;
                const auto m = r.run (std::vector<float> (static_cast<std::size_t> (seconds * sr)));
                const auto found = onsets (m);
                const double samplesPerLine = 60.0 * sr / bpm / d;
                const auto lines = static_cast<std::size_t> (std::floor ((seconds * sr - 1.0) / samplesPerLine)) + 1;
                ASSERT_EQ (found.size(), lines) << sr << " Hz block " << block << " subdiv " << subdiv;

                float subPeak = 0.0f, beatPeak = 0.0f, accentPeak = 0.0f;
                for (std::size_t k = 0; k < found.size(); ++k)
                {
                    // The first nonzero sample comes right after the line's exact (fractional) time
                    const double expected = static_cast<double> (k) * samplesPerLine;
                    const double after = static_cast<double> (found[k]) - expected;
                    EXPECT_GT (after, -1.0e-6) << sr << " Hz block " << block << " subdiv " << subdiv << " line " << k;
                    EXPECT_LE (after, 1.0 + 1.0e-6) << sr << " Hz block " << block << " subdiv " << subdiv << " line " << k;

                    const float peak = maxAbs (m, found[k], found[k] + static_cast<std::size_t> (0.03 * sr));
                    if (k % static_cast<std::size_t> (d) != 0)
                        subPeak = std::max (subPeak, peak);
                    else if ((k / static_cast<std::size_t> (d)) % 3 == 0)
                        accentPeak = std::max (accentPeak, peak);
                    else
                        beatPeak = std::max (beatPeak, peak);
                }
                EXPECT_GT (accentPeak, beatPeak);
                if (d > 1)
                    EXPECT_NEAR (toDb (subPeak) - toDb (beatPeak), static_cast<double> (subDb), 1.5);
                for (const float x : m)
                    ASSERT_TRUE (std::isfinite (x));
            }
}

TEST (Metronome, SilentWhenStoppedOrInactive)
{
    constexpr double sr = 48000.0;
    const std::vector<float> silence (static_cast<std::size_t> (1.5 * sr));

    NodeRunner stopped ("Metronome", "", {}, sr, 64);
    stopped.tempoClock.stop();
    EXPECT_EQ (maxAbs (stopped.run (silence), 0, silence.size()), 0.0f);
    stopped.tempoClock.play();  // restarts at beat 1, on sample 0 of the next block
    const auto played = stopped.run (silence);
    ASSERT_FALSE (onsets (played).empty());
    EXPECT_LE (onsets (played)[0], 1u);

    NodeRunner inactive ("Metronome", "", { { "active", 0.0f } }, sr, 64);
    EXPECT_EQ (maxAbs (inactive.run (silence), 0, silence.size()), 0.0f);

    // Turned off mid-click: that click rings out, no new ones
    NodeRunner off ("Metronome", "", {}, sr, 64);
    off.run (std::vector<float> (static_cast<std::size_t> (0.01 * sr)));
    off.set ("active", 0.0f);
    const auto offOut = off.run (silence);
    EXPECT_GT (maxAbs (offOut, 0, static_cast<std::size_t> (0.02 * sr)), 0.0f);
    EXPECT_EQ (maxAbs (offOut, static_cast<std::size_t> (0.1 * sr), silence.size()), 0.0f);

}

// Active does what bypass did: the catalog leaves bypass out (inspector, Target menus), the
// node ignores a stray bypass value (a hand-written file), and a GraphAction bypass is
// pointed at Active
TEST (Metronome, NoBypassActiveDoesIt)
{
    const auto* entry = findCatalogEntry ("Metronome", "");
    ASSERT_NE (entry, nullptr);
    for (const auto& p : entry->params)
        EXPECT_STRNE (p.id, "bypass");
    EXPECT_EQ (entry->bypassParam, "active");
    const auto* gain = findCatalogEntry ("Gain", "");
    ASSERT_NE (gain, nullptr);
    EXPECT_TRUE (gain->bypassParam.empty());

    constexpr double sr = 48000.0;
    NodeRunner bypassed ("Metronome", "", { { "bypass", 1.0f } }, sr, 64);
    const auto out = bypassed.run (std::vector<float> (static_cast<std::size_t> (1.5 * sr)));
    EXPECT_GT (maxAbs (out, 0, out.size()), 0.05f);
}

TEST (Metronome, DeletedMetronomeFades)
{
    constexpr double sr = 48000.0;
    constexpr int block = 32;
    Engine engine;
    engine.prepare (sr, block);
    ASSERT_EQ (engine.setRigNow (rig (true, { { "level_db", 0.0f } })), "");

    // 3 ms into the first click, delete it (and its Output): the click fades over the instant policy's 5 ms
    auto before = render (engine, sr, block, 0.003, 4);
    ASSERT_GT (maxAbs (before[2], 0, before[2].size()), 0.05f);
    ASSERT_EQ (engine.setRigNow (rig (false)), "");
    auto after = render (engine, sr, block, 0.1, 4);
    EXPECT_GT (maxAbs (after[2], 0, static_cast<std::size_t> (0.002 * sr)), 0.01f);
    EXPECT_EQ (maxAbs (after[2], static_cast<std::size_t> (0.01 * sr), after[2].size()), 0.0f);
    // No step at the swap: the first sample continues the click
    EXPECT_LT (std::abs (after[2][0] - before[2].back()), 0.2f);
}
