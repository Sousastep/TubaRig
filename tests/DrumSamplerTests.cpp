// SPDX-License-Identifier: GPL-2.0-or-later
// 8i: the Drum Sampler.
#include "engine/blocks/Performance/DrumSamplerBlock.h"
#include "engine/graph/BlockRegistry.h"
#include "engine/graph/Engine.h"
#include "engine/graph/RigEdits.h"
#include "engine/graph/RigModel.h"
#include "engine/tempo/TempoClock.h"

#include <gtest/gtest.h>
#include <yup_core/yup_core.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <vector>

using namespace tubarig;

namespace
{
constexpr double pi = 3.141592653589793;

FileValues allBuiltin()
{
    return { { "pad1", "builtin:" }, { "pad2", "builtin:" }, { "pad3", "builtin:" }, { "pad4", "builtin:" } };
}

/** Writes a 16-bit PCM WAV (1 or 2 channels) into the temp folder; returns its path. */
std::string writeWav (const char* name, double rate, const std::vector<float>& left, const std::vector<float>& right = {})
{
    const int channels = right.empty() ? 1 : 2;
    const auto frames = static_cast<std::uint32_t> (left.size());
    yup::MemoryBlock data;
    const auto put32 = [&data] (std::uint32_t v) { data.append (&v, 4); };
    const auto put16 = [&data] (std::uint16_t v) { data.append (&v, 2); };
    const auto dataBytes = frames * static_cast<std::uint32_t> (channels) * 2u;
    data.append ("RIFF", 4);
    put32 (36u + dataBytes);
    data.append ("WAVEfmt ", 8);
    put32 (16u);
    put16 (1u);
    put16 (static_cast<std::uint16_t> (channels));
    put32 (static_cast<std::uint32_t> (rate));
    put32 (static_cast<std::uint32_t> (rate) * static_cast<std::uint32_t> (channels) * 2u);
    put16 (static_cast<std::uint16_t> (channels * 2));
    put16 (16u);
    data.append ("data", 4);
    put32 (dataBytes);
    for (std::uint32_t i = 0; i < frames; ++i)
        for (int ch = 0; ch < channels; ++ch)
        {
            const float v = (ch == 0 ? left : right)[i];
            put16 (static_cast<std::uint16_t> (static_cast<std::int16_t> (std::lround (std::clamp (v, -1.0f, 32767.0f / 32768.0f) * 32768.0f))));
        }
    const auto file = yup::File::getSpecialLocation (yup::File::tempDirectory).getChildFile (yup::String ("tubarig_test_") + name + ".wav");
    file.replaceWithData (data.getData(), data.getSize());
    return file.getFullPathName().toStdString();
}

/** A Drum Sampler run block by block, with its own tempo clock (120 BPM, playing from beat 0). */
struct Drums
{
    Drums (double rate, int blockSize, const FileValues& files = allBuiltin(), std::vector<std::pair<const char*, float>> params = {})
        : sr (rate)
        , block (blockSize)
    {
        node = BlockRegistry::getInstance().create ("Drum Sampler", "");
        for (const auto& [id, value] : params)
            set (id, value);
        node->setFiles (files);
        node->prepareNode (sr, block);
        clock.prepare (sr);
        out.allocate (2, block);
        kick.allocate (1, block);
    }

    DrumSamplerBlock& drums() { return static_cast<DrumSamplerBlock&> (*node); }
    void set (const char* id, float value)
    {
        const int i = node->findParam (id);
        ASSERT_GE (i, 0) << id;
        node->setParam (i, value);
    }

    /** Runs `total` samples; `before (pos)` is called before each block starting at `pos`. */
    void run (std::size_t total, const std::function<void (std::size_t)>& before = {})
    {
        left.assign (total, 0.0f);
        right.assign (total, 0.0f);
        kickOut.assign (total, 0.0f);
        for (std::size_t pos = 0; pos < total; pos += static_cast<std::size_t> (block))
        {
            if (before)
                before (pos);
            const int n = static_cast<int> (std::min<std::size_t> (static_cast<std::size_t> (block), total - pos));
            AudioPorts audio;
            audio.outputs[0] = &out;
            audio.outputs[1] = &kick;
            audio.numOutputs = 2;
            ControlPorts control;
            ctx = clock.advance (n);
            control.tempo = &ctx;
            node->processNode (audio, control, n);
            std::copy_n (out.channel (0), n, left.data() + pos);
            std::copy_n (out.channel (1), n, right.data() + pos);
            std::copy_n (kick.channel (0), n, kickOut.data() + pos);
        }
    }

    double sr;
    int block;
    EffectNodePtr node;
    TempoClock clock;
    TempoContext ctx;
    ChannelBuffer out, kick;
    std::vector<float> left, right, kickOut;
};

float maxAbs (const std::vector<float>& v, std::size_t from = 0, std::size_t to = SIZE_MAX)
{
    float m = 0.0f;
    for (std::size_t i = from; i < std::min (to, v.size()); ++i)
        m = std::max (m, std::abs (v[i]));
    return m;
}

/** Frequency from upward zero crossings (interpolated) over [from, to). */
double frequency (const std::vector<float>& v, double sr, std::size_t from, std::size_t to)
{
    double first = -1.0, last = -1.0;
    int count = 0;
    for (std::size_t i = from + 1; i < to; ++i)
        if (v[i - 1] < 0.0f && v[i] >= 0.0f)
        {
            const double t = static_cast<double> (i - 1) + static_cast<double> (v[i - 1] / (v[i - 1] - v[i]));
            if (first < 0.0)
                first = t;
            last = t;
            ++count;
        }
    return count > 1 ? sr * (count - 1) / (last - first) : 0.0;
}
} // namespace

TEST (DrumSampler, PortsParamsFilesAndCatalog)
{
    const auto* entry = findCatalogEntry ("Drum Sampler", "");
    ASSERT_NE (entry, nullptr);
    EXPECT_EQ (entry->category, "Performance");
    EXPECT_EQ (entry->numInputs, 0);
    ASSERT_EQ (entry->numOutputs, 2);
    EXPECT_EQ (entry->outputKinds[0], PortKind::audio);
    EXPECT_EQ (entry->outputKinds[1], PortKind::mod);
    EXPECT_EQ (entry->tailPolicy, TailPolicy::ringOut);
    ASSERT_EQ (entry->files.size(), 4u);
    EXPECT_STREQ (entry->files[0].def, "factory:beat_thang/kick1.wav");
    EXPECT_STREQ (entry->files[1].def, "factory:beat_thang/snare6.wav");
    EXPECT_STREQ (entry->files[2].def, "factory:beat_thang/clap5.wav");
    EXPECT_STREQ (entry->files[3].def, "factory:beat_thang/tom5.wav");
    for (const char* id : { "pad1", "pad1_level_db", "pad1_pan", "pad1_tune", "pad1_roll", "pad4", "pad4_roll" })
        EXPECT_TRUE (std::any_of (entry->params.begin(), entry->params.end(), [id] (const ParamSpec& s) { return std::string (s.id) == id; })) << id;
    const auto roll = std::find_if (entry->params.begin(), entry->params.end(), [] (const ParamSpec& s) { return std::string (s.id) == "pad2_roll"; });
    ASSERT_NE (roll, entry->params.end());
    EXPECT_STREQ (roll->choices, "Off|1/4|1/8|1/16|1/32|1/8T|1/16T");
}

TEST (DrumSampler, FactoryKitLoadsAndPlaysExactly)
{
    // The default files: the four Beat Thang samples (48 kHz stereo); at 48 kHz, tune 0, level
    // 0 dB and centre pan a hit is the sample itself, sample for sample
    Drums d (48000.0, 64, {});
    const std::size_t lengths[] = { 20275, 15008, 17450, 96000 };  // kick1 0.4224 s, snare6, clap5, tom5 2 s
    for (int p = 0; p < 4; ++p)
    {
        EXPECT_FALSE (d.drums().isFallback (p)) << p;
        const auto& s = d.drums().getSample (p);
        EXPECT_TRUE (s.isStereo());
        EXPECT_EQ (s.rate, 48000.0);
        EXPECT_NEAR (static_cast<double> (s.length()), static_cast<double> (lengths[p]), 2.0) << p;
    }

    d.run (24000, [&d] (std::size_t pos) { d.set ("pad1", pos == 0 ? 1.0f : 0.0f); });
    const auto& kick = d.drums().getSample (0);
    EXPECT_EQ (d.left[0], 0.0f);  // the 2-sample lead (the sample starts at a whole sample)
    EXPECT_EQ (d.left[1], 0.0f);
    for (int i = 0; i < kick.length(); ++i)
    {
        ASSERT_EQ (d.left[static_cast<std::size_t> (i) + 2], kick.left[static_cast<std::size_t> (i)]) << i;
        ASSERT_EQ (d.right[static_cast<std::size_t> (i) + 2], kick.right[static_cast<std::size_t> (i)]) << i;
    }
    EXPECT_EQ (maxAbs (d.left, static_cast<std::size_t> (kick.length()) + 4), 0.0f);
}

TEST (DrumSampler, MissingOrBuiltinFilesPlayTheSynthesizedKit)
{
    Drums d (44100.0, 64, { { "pad1", "/no/such/kick.wav" }, { "pad2", "builtin:" }, { "pad3", "factory:no_such.wav" } });
    EXPECT_TRUE (d.drums().isFallback (0));
    EXPECT_TRUE (d.drums().isFallback (1));
    EXPECT_TRUE (d.drums().isFallback (2));
    EXPECT_FALSE (d.drums().isFallback (3));  // the default tom
    EXPECT_TRUE (d.drums().isFileMissing (0));
    EXPECT_FALSE (d.drums().isFileMissing (1));  // built-in on purpose
    EXPECT_TRUE (d.drums().isFileMissing (2));
    EXPECT_FALSE (d.drums().isFileMissing (3));
    for (int p = 0; p < 3; ++p)
    {
        const auto expected = DrumSamplerBlock::builtinSample (p, 44100.0);
        EXPECT_EQ (d.drums().getSample (p).left, expected.left) << p;
        EXPECT_GT (maxAbs (expected.left), 0.5f);
        EXPECT_EQ (expected.left.front(), 0.0f);  // starts and ends at 0 (no clicks)
        EXPECT_EQ (expected.left.back(), 0.0f);
    }

    for (const char* pad : { "pad1", "pad2", "pad3", "pad4" })
    {
        Drums one (44100.0, 64, allBuiltin());
        one.run (8820, [&one, pad] (std::size_t pos) { one.set (pad, pos == 0 ? 1.0f : 0.0f); });
        EXPECT_GT (maxAbs (one.left), 0.3f) << pad;
        for (const float v : one.left)
            ASSERT_TRUE (std::isfinite (v));
    }
}

TEST (DrumSampler, RateAndTuneSetThePitch)
{
    // A 440 Hz sine recorded at 44.1 kHz, played at 48 kHz: still 440 Hz; +12 st = 880, -12 = 220
    std::vector<float> sine (22050);
    for (std::size_t i = 0; i < sine.size(); ++i)
        sine[i] = 0.5f * static_cast<float> (std::sin (2.0 * pi * 440.0 * static_cast<double> (i) / 44100.0));
    const auto path = writeWav ("sine440", 44100.0, sine);

    for (const auto& [tune, hz] : { std::pair { 0.0f, 440.0 }, { 12.0f, 880.0 }, { -12.0f, 220.0 }, { 7.0f, 440.0 * std::exp2 (7.0 / 12.0) } })
    {
        Drums d (48000.0, 64, { { "pad3", path } }, { { "pad3_tune", tune } });
        EXPECT_FALSE (d.drums().isFallback (2));
        d.run (48000, [&d] (std::size_t pos) { d.set ("pad3", pos == 0 ? 1.0f : 0.0f); });
        EXPECT_NEAR (frequency (d.left, 48000.0, 480, 9600), hz, hz * 0.001) << tune;
        // Length scales: 0.5 s at unity, 0.25 s an octave up, 1 s an octave down
        const double seconds = 0.5 / std::exp2 (static_cast<double> (tune) / 12.0);
        const auto end = static_cast<std::size_t> (seconds * 48000.0) + 2;
        EXPECT_GT (maxAbs (d.left, end - 200, end - 100), 0.1f) << tune;
        EXPECT_EQ (maxAbs (d.left, end + 4), 0.0f) << tune;
    }
}

TEST (DrumSampler, LevelAndPan)
{
    std::vector<float> dc (4800, 0.5f);
    const auto mono = writeWav ("dc_mono", 48000.0, dc);
    const auto stereo = writeWav ("dc_stereo", 48000.0, dc, std::vector<float> (4800, -0.25f));
    const auto hit = [] (const std::string& file, float pan, float levelDb)
    {
        Drums d (48000.0, 64, { { "pad2", file } }, { { "pad2_pan", pan }, { "pad2_level_db", levelDb } });
        d.run (2400, [&d] (std::size_t pos) { d.set ("pad2", pos == 0 ? 1.0f : 0.0f); });
        return std::pair { d.left[1000], d.right[1000] };
    };
    const float x = 16384.0f / 32768.0f;  // 0.5 in 16 bits
    const float y = -8192.0f / 32768.0f;

    // Mono: equal power, unity in the centre, +3 dB at the edge
    auto [l, r] = hit (mono, 0.0f, 0.0f);
    EXPECT_NEAR (l, x, 1.0e-6f);
    EXPECT_NEAR (r, x, 1.0e-6f);
    std::tie (l, r) = hit (mono, -100.0f, 0.0f);
    EXPECT_NEAR (l, x * std::sqrt (2.0f), 1.0e-5f);
    EXPECT_NEAR (r, 0.0f, 1.0e-6f);
    std::tie (l, r) = hit (mono, 50.0f, 0.0f);
    EXPECT_NEAR (l * l + r * r, 2.0f * x * x, 1.0e-5f);
    EXPECT_GT (r, l);

    // Stereo: a balance
    std::tie (l, r) = hit (stereo, 0.0f, 0.0f);
    EXPECT_NEAR (l, x, 1.0e-6f);
    EXPECT_NEAR (r, y, 1.0e-6f);
    std::tie (l, r) = hit (stereo, 100.0f, 0.0f);
    EXPECT_NEAR (l, 0.0f, 1.0e-6f);
    EXPECT_NEAR (r, y, 1.0e-6f);
    std::tie (l, r) = hit (stereo, -50.0f, 0.0f);
    EXPECT_NEAR (l, x, 1.0e-6f);
    EXPECT_NEAR (r, 0.5f * y, 1.0e-6f);

    // Level: -6 dB, and -60 dB = off
    std::tie (l, r) = hit (mono, 0.0f, -6.0f);
    EXPECT_NEAR (l, x * dbToGain (-6.0f), 1.0e-5f);
    std::tie (l, r) = hit (mono, 0.0f, -60.0f);
    EXPECT_EQ (l, 0.0f);
}

TEST (DrumSampler, RollsLandOnTheGridAtEveryRateAndBlockSize)
{
    // An impulse sample: each hit's centroid is its exact (fractional) start (Catmull-Rom
    // reproduces linear functions). 137 BPM, 1/16 roll held for 3 beats, then released.
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
    {
        std::vector<float> impulse (16, 0.0f);
        impulse[0] = 0.5f;
        const auto path = writeWav ("impulse", sr, impulse);
        for (const int block : { 1, 7, 64, 333, 2048 })
        {
            Drums d (sr, block, { { "pad4", path } }, { { "pad4_roll", 3.0f } });  // 1/16
            d.clock.setBpm (137.0);
            const double samplesPerBeat = sr * 60.0 / 137.0;
            const auto releaseAt = static_cast<std::size_t> (3.0 * samplesPerBeat);
            d.run (static_cast<std::size_t> (4.5 * samplesPerBeat), [&d, releaseAt] (std::size_t pos)
            {
                d.set ("pad4", pos < releaseAt ? 1.0f : 0.0f);
            });

            // Hits: clusters of nonzero samples
            std::vector<double> centroids;
            double sum = 0.0, moment = 0.0;
            std::size_t zeros = 100;
            for (std::size_t i = 0; i < d.left.size(); ++i)
            {
                const auto v = static_cast<double> (d.left[i]);
                if (v == 0.0)
                {
                    if (++zeros == 8 && sum != 0.0)
                    {
                        centroids.push_back (moment / sum);
                        sum = moment = 0.0;
                    }
                    continue;
                }
                zeros = 0;
                sum += v;
                moment += v * static_cast<double> (i);
            }

            // The press (sample 0, = grid line 0), then every 1/16 line until the release
            const auto lastLine = static_cast<int> (std::ceil (static_cast<double> ((releaseAt + static_cast<std::size_t> (block) - 1) / static_cast<std::size_t> (block) * static_cast<std::size_t> (block)) / (samplesPerBeat * 0.25))) - 1;
            ASSERT_EQ (static_cast<int> (centroids.size()), lastLine + 1) << sr << " " << block;
            for (int k = 0; k < static_cast<int> (centroids.size()); ++k)
                EXPECT_NEAR (centroids[static_cast<std::size_t> (k)], k * 0.25 * samplesPerBeat + DrumSamplerBlock::lead, 1.0e-3) << sr << " " << block << " hit " << k;
        }
    }
}

TEST (DrumSampler, RollSkipsALineTooCloseToThePressAndRunsWhileStopped)
{
    std::vector<float> impulse (16, 0.0f);
    impulse[0] = 0.5f;
    const auto path = writeWav ("impulse48", 48000.0, impulse);
    // 120 BPM: a beat is 24000 samples, 1/8 = 12000. Press at sample 11000 (under half a step
    // before the 12000 line): that line is skipped, the next ones (24000, 36000) play
    Drums d (48000.0, 1000, { { "pad1", path } }, { { "pad1_roll", 2.0f } });
    d.run (40000, [&d] (std::size_t pos) { d.set ("pad1", pos >= 11000 ? 1.0f : 0.0f); });
    std::vector<std::size_t> hits;
    for (std::size_t i = 0; i < d.left.size(); ++i)
        if (std::abs (d.left[i]) > 0.1f && (hits.empty() || i > hits.back() + 8))
            hits.push_back (i);
    EXPECT_EQ (hits, (std::vector<std::size_t> { 11002, 24002, 36002 }));

    // Stopped transport: the roll keeps the tempo (the tracker's beat runs on from the tempo,
    // so lines can land a hair off whole samples: the impulse's peak sample is counted)
    Drums s (48000.0, 1000, { { "pad1", path } }, { { "pad1_roll", 2.0f } });
    s.clock.stop();
    s.run (40000, [&s] (std::size_t pos) { s.set ("pad1", pos >= 1000 ? 1.0f : 0.0f); });
    hits.clear();
    for (std::size_t i = 0; i < s.left.size(); ++i)
        if (std::abs (s.left[i]) > 0.1f && (hits.empty() || i > hits.back() + 8))
            hits.push_back (i);
    ASSERT_EQ (hits.size(), 4u);
    for (std::size_t k = 2; k < hits.size(); ++k)
        EXPECT_NEAR (static_cast<double> (hits[k] - hits[k - 1]), 12000.0, 1.0);
}

TEST (DrumSampler, EightVoicesTheOldestFadesOut)
{
    // A long constant sample: n voices sum to n x 0.1. The ninth hit fades the first out over
    // 2 ms, so the level returns to 0.8, with no step from the fading voice
    const auto path = writeWav ("dc_long", 48000.0, std::vector<float> (96000, 0.1f));
    Drums d (48000.0, 100, { { "pad4", path } }, { { "pad4_mode", static_cast<float> (DrumSamplerBlock::overlap) } });
    d.run (20000, [&d] (std::size_t pos) { d.set ("pad4", (pos / 100) % 2 == 0 && pos < 1800 ? 1.0f : 0.0f); });  // 9 presses, 200 samples apart
    const float unit = 3277.0f / 32768.0f;
    EXPECT_NEAR (d.left[1500], 8.0f * unit, 1.0e-5f);   // 8 voices
    EXPECT_NEAR (d.left[1602], 9.0f * unit, 0.01f);    // the 9th joins, the 1st is fading
    EXPECT_NEAR (d.left[1600 + 200], 8.0f * unit, 1.0e-5f);  // 2 ms later: 8 again
    float worstStep = 0.0f;
    for (std::size_t i = 1603; i < 1800; ++i)
        worstStep = std::max (worstStep, std::abs (d.left[i] - d.left[i - 1]));
    EXPECT_LT (worstStep, unit * 0.02f);  // a 96-sample raised cosine: < 1/48 of the voice per sample
}

TEST (DrumSampler, RetriggerChokesThePadsLastHitOverlapLetsItRing)
{
    // Defaults: Retrigger on kick, snare and tom, Overlap on the clap
    const auto* entry = findCatalogEntry ("Drum Sampler", "");
    ASSERT_NE (entry, nullptr);
    for (const auto& [id, def] : { std::pair { "pad1_mode", 0.0f }, { "pad2_mode", 0.0f }, { "pad3_mode", 1.0f }, { "pad4_mode", 0.0f } })
    {
        const auto spec = std::find_if (entry->params.begin(), entry->params.end(), [id] (const ParamSpec& p) { return std::string (p.id) == id; });
        ASSERT_NE (spec, entry->params.end()) << id;
        EXPECT_EQ (spec->def, def) << id;
        EXPECT_STREQ (spec->choices, "Retrigger|Overlap");
    }

    // A long constant sample. Retrigger: the second press (sample 1000) fades the first hit out
    // over 3 ms from the new hit's first sample, so one voice is left, with no step
    const auto path = writeWav ("dc_choke", 48000.0, std::vector<float> (96000, 0.1f));
    const float unit = 3277.0f / 32768.0f;
    const auto press = [] (Drums& d, const char* pad) { d.run (8000, [&d, pad] (std::size_t pos) { d.set (pad, pos == 0 || pos == 1000 ? 1.0f : 0.0f); }); };
    Drums kick (48000.0, 100, { { "pad1", path } });
    press (kick, "pad1");
    EXPECT_NEAR (kick.left[900], unit, 1.0e-5f);
    EXPECT_NEAR (kick.left[1001], unit, 1.0e-5f);  // the new hit's lead: the old one hasn't started fading
    EXPECT_NEAR (kick.left[1002 + 150], unit, 1.0e-5f);  // 3 ms later: one voice
    EXPECT_NEAR (kick.left[6000], unit, 1.0e-5f);
    float worst = 0.0f;  // after the new hit's onset (its interpolator lead-in), the fade is smooth
    for (std::size_t i = 1005; i < 1200; ++i)
        worst = std::max (worst, std::abs (kick.left[i] - kick.left[i - 1]));
    EXPECT_LT (worst, unit * 0.02f);

    // Overlap (the clap's default): both ring on
    Drums clap (48000.0, 100, { { "pad3", path } });
    press (clap, "pad3");
    EXPECT_NEAR (clap.left[6000], 2.0f * unit, 1.0e-5f);

    // Retrigger only chokes its own pad: a kick doesn't cut the snare
    Drums two (48000.0, 100, { { "pad1", path }, { "pad2", path } });
    two.run (8000, [&two] (std::size_t pos)
    {
        two.set ("pad2", pos == 0 ? 1.0f : 0.0f);
        two.set ("pad1", pos == 1000 ? 1.0f : 0.0f);
    });
    EXPECT_NEAR (two.left[6000], 2.0f * unit, 1.0e-5f);

    // A 1/16 roll at odd block sizes: each hit chokes the last one from its own (mid-block) sample
    for (const int block : { 1, 7, 333 })
    {
        Drums roll (48000.0, block, { { "pad4", path } }, { { "pad4_roll", 3.0f } });
        roll.run (36000, [&roll] (std::size_t pos) { roll.set ("pad4", pos < 30000 ? 1.0f : 0.0f); });
        float peak = 0.0f;
        for (const float v : roll.left)
            peak = std::max (peak, v);
        EXPECT_LT (peak, 2.01f * unit) << block;  // the new hit over the old one's fade, never more
        EXPECT_NEAR (roll.left[6000 + 2 + 200], unit, 1.0e-5f) << block;  // one voice between hits
    }
}

TEST (DrumSampler, KickOutletPulsesOnKickHitsOnly)
{
    Drums d (48000.0, 64, {});
    d.run (48000, [&d] (std::size_t pos)
    {
        d.set ("pad1", pos == 0 ? 1.0f : 0.0f);
        d.set ("pad2", pos == 24000 ? 1.0f : 0.0f);
    });
    EXPECT_NEAR (maxAbs (d.kickOut, 0, 24000), 1.0f, 0.02f);
    EXPECT_EQ (maxAbs (d.kickOut, 21000, 48000), 0.0f);  // the kick is over; the snare doesn't move it
    for (const float v : d.kickOut)
        ASSERT_TRUE (v >= 0.0f && v <= 1.0f);
    // Rises within a few ms of the hit, and falls after it
    const auto peakAt = static_cast<std::size_t> (std::max_element (d.kickOut.begin(), d.kickOut.end()) - d.kickOut.begin());
    EXPECT_LT (peakAt, 2400u);
    EXPECT_LT (d.kickOut[12000], 0.5f);

    // The kick's level scales it
    Drums quiet (48000.0, 64, {}, { { "pad1_level_db", -6.0f } });
    quiet.run (24000, [&quiet] (std::size_t pos) { quiet.set ("pad1", pos == 0 ? 1.0f : 0.0f); });
    EXPECT_NEAR (maxAbs (quiet.kickOut), dbToGain (-6.0f), 0.02f);
}

TEST (DrumSampler, BypassIgnoresNewHitsAndReleaseStopsTheRoll)
{
    Drums bypassed (48000.0, 64, allBuiltin(), { { "bypass", 1.0f } });
    bypassed.run (9600, [&bypassed] (std::size_t pos) { bypassed.set ("pad2", pos == 0 ? 1.0f : 0.0f); });
    EXPECT_EQ (maxAbs (bypassed.left), 0.0f);

    // A held 1/4 roll: hits on beats 0 and 1 (24000 at 120 BPM); released before beat 2: none after
    std::vector<float> impulse (16, 0.0f);
    impulse[0] = 0.5f;
    const auto path = writeWav ("impulse_b", 48000.0, impulse);
    Drums d (48000.0, 64, { { "pad3", path } }, { { "pad3_roll", 1.0f } });
    d.run (96000, [&d] (std::size_t pos) { d.set ("pad3", pos < 40000 ? 1.0f : 0.0f); });
    EXPECT_GT (maxAbs (d.left, 0, 20), 0.4f);
    EXPECT_GT (maxAbs (d.left, 24000, 24020), 0.4f);
    EXPECT_EQ (maxAbs (d.left, 24100), 0.0f);
}

TEST (DrumSampler, FilesRoundTripUndoAndMakeANewInstance)
{
    RigModel model;
    const auto id = edits::addBlock (model, "Drum Sampler", "", 0.0f, 0.0f);
    EXPECT_EQ (edits::filePath (model, id, "pad1"), "factory:beat_thang/kick1.wav");
    const auto before = model.toJsonString();

    edits::setFile (model, id, "pad1", "builtin:");
    EXPECT_EQ (edits::filePath (model, id, "pad1"), "builtin:");
    edits::setFile (model, id, "pad1", "/Users/someone/kick 2.wav");
    EXPECT_EQ (edits::filePath (model, id, "pad1"), "/Users/someone/kick 2.wav");
    EXPECT_EQ (RigDescription::fromModel (model).nodes[0].files,
               (std::vector<std::pair<std::string, std::string>> { { "pad1", "/Users/someone/kick 2.wav" } }));

    // Save -> load -> save is identical, and the path comes back
    const auto json = model.toJsonString();
    RigModel loaded;
    ASSERT_TRUE (RigModel::fromJsonString (json, loaded).wasOk());
    EXPECT_EQ (loaded.toJsonString(), json);
    EXPECT_EQ (edits::filePath (loaded, id, "pad1"), "/Users/someone/kick 2.wav");

    // Each change is one undo step
    model.getUndoManager().undo();
    EXPECT_EQ (edits::filePath (model, id, "pad1"), "builtin:");
    model.getUndoManager().undo();
    EXPECT_EQ (model.toJsonString(), before);

    // The compiler: same files reuse the node, a new file makes a new instance
    Engine engine;
    engine.prepare (48000.0, 64);
    RigDescription rig;
    rig.nodes = { { "drums", "Drum Sampler", "", {} } };
    rig.nodes[0].files = { { "pad2", "builtin:" } };
    ASSERT_EQ (engine.setRigNow (rig), "");
    const auto first = engine.getNodes().at (0).node;
    EXPECT_EQ (first->getFiles(), (FileValues { { "pad1", "factory:beat_thang/kick1.wav" }, { "pad2", "builtin:" },
                                                { "pad3", "factory:beat_thang/clap5.wav" }, { "pad4", "factory:beat_thang/tom5.wav" } }));
    ASSERT_EQ (engine.setRigNow (rig), "");
    EXPECT_EQ (engine.getNodes().at (0).node, first);
    rig.nodes[0].files = { { "pad2", "builtin:" }, { "pad4", "builtin:" } };
    ASSERT_EQ (engine.setRigNow (rig), "");
    EXPECT_NE (engine.getNodes().at (0).node, first);
    EXPECT_TRUE (static_cast<DrumSamplerBlock&> (*engine.getNodes().at (0).node).isFallback (3));
}
