// SPDX-License-Identifier: GPL-2.0-or-later
// Auto Gain: calibrate a gain by playing your loudest.
#include "NodeRunner.h"
#include "engine/blocks/Gain/AutoGainBlock.h"

#include <gtest/gtest.h>

#include <cmath>
#include <vector>

using namespace tubarig;
using tubarig::test::NodeRunner;

namespace
{
constexpr double sr = 48000.0;

std::vector<float> tone (double seconds, double rmsDb, double hz = 55.0)
{
    std::vector<float> x (static_cast<std::size_t> (seconds * sr));
    const double amp = std::sqrt (2.0) * std::pow (10.0, rmsDb / 20.0);
    for (std::size_t i = 0; i < x.size(); ++i)
        x[i] = static_cast<float> (amp * std::sin (2.0 * 3.141592653589793 * hz * static_cast<double> (i) / sr));
    return x;
}

std::vector<float> join (std::vector<float> a, const std::vector<float>& b)
{
    a.insert (a.end(), b.begin(), b.end());
    return a;
}

AutoGainBlock& autoGain (NodeRunner& r) { return dynamic_cast<AutoGainBlock&> (r.getNode()); }
} // namespace

// From the first note it listens Listen seconds and reports the loudest 100 ms RMS: a quiet
// note, then a loud one; the silence before doesn't count, and it ends by itself
TEST (AutoGain, ListensFromTheFirstNoteForTheLoudest)
{
    NodeRunner r ("Auto Gain", "", { { "listen_s", 3.0f } }, sr, 64);
    auto& block = autoGain (r);
    r.set ("calibrate", 1.0f);
    r.run (std::vector<float> (static_cast<std::size_t> (2.0 * sr)));  // silence: still waiting
    EXPECT_EQ (block.getState(), AutoGainBlock::State::waiting);
    float loudest = 0.0f;
    EXPECT_FALSE (block.takeResult (loudest));

    r.run (join (tone (1.0, -30.0), tone (1.0, -18.0)));
    EXPECT_EQ (block.getState(), AutoGainBlock::State::listening);
    r.run (join (tone (0.5, -24.0), tone (1.0, -40.0)));  // past 3 s from the first note
    EXPECT_EQ (block.getState(), AutoGainBlock::State::done);
    ASSERT_TRUE (block.takeResult (loudest));
    EXPECT_NEAR (loudest, -18.0, 0.2);
    EXPECT_FALSE (block.takeResult (loudest));  // once

    // Off, then on again: a new calibration
    r.set ("calibrate", 0.0f);
    r.run (std::vector<float> (64));
    EXPECT_EQ (block.getState(), AutoGainBlock::State::idle);
    r.set ("calibrate", 1.0f);
    r.run (tone (3.5, -9.0));
    ASSERT_TRUE (block.takeResult (loudest));
    EXPECT_NEAR (loudest, -9.0, 0.2);
}

// Turned off early: what it heard so far; nothing heard: a result that says so
TEST (AutoGain, OffEarlyUsesWhatItHeard)
{
    NodeRunner r ("Auto Gain", "", {}, sr, 64);
    auto& block = autoGain (r);
    r.set ("calibrate", 1.0f);
    r.run (tone (1.0, -21.0));
    r.set ("calibrate", 0.0f);
    r.run (std::vector<float> (64));
    float loudest = 0.0f;
    ASSERT_TRUE (block.takeResult (loudest));
    EXPECT_NEAR (loudest, -21.0, 0.2);

    r.set ("calibrate", 1.0f);
    r.run (std::vector<float> (static_cast<std::size_t> (sr)));
    r.set ("calibrate", 0.0f);
    r.run (std::vector<float> (64));
    ASSERT_TRUE (block.takeResult (loudest));
    EXPECT_LT (loudest, -200.0f);
}

// The gain that puts the loudest on Target, within range; the block plays at its Gain
TEST (AutoGain, GainForTheTargetAndPlaysAtIt)
{
    EXPECT_FLOAT_EQ (AutoGainBlock::gainFor (-18.0f, -12.0f), 6.0f);
    EXPECT_FLOAT_EQ (AutoGainBlock::gainFor (-6.0f, -12.0f), -6.0f);
    EXPECT_FLOAT_EQ (AutoGainBlock::gainFor (-90.0f, -12.0f), AutoGainBlock::maxGainDb);
    EXPECT_FLOAT_EQ (AutoGainBlock::gainFor (6.0f, -36.0f), AutoGainBlock::minGainDb);

    NodeRunner r ("Auto Gain", "", { { "gain_db", 6.0f } }, sr, 64);
    const auto in = tone (0.5, -20.0);
    const auto out = r.run (in);
    for (std::size_t i = 4800; i < in.size(); i += 7)
        ASSERT_NEAR (out[i], in[i] * std::pow (10.0f, 6.0f / 20.0f), 1.0e-5f) << i;
}
