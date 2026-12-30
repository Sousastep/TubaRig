// SPDX-License-Identifier: GPL-2.0-or-later
// The Sampler (8i, as the Drum Sampler): one pad, one sample or a folder of them.
#include "engine/blocks/Performance/SamplerBlock.h"
#include "engine/dsp/Urn.h"
#include "engine/bindings/BindingModel.h"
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

FileValues playing (const std::string& path) { return { { "sample", path } }; }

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

/** A Sampler run block by block, with its own tempo clock (120 BPM, playing from beat 0). */
struct Pad
{
    Pad (double rate, int blockSize, const FileValues& files = {}, std::vector<std::pair<const char*, float>> params = {})
        : sr (rate)
        , block (blockSize)
    {
        node = BlockRegistry::getInstance().create ("Sampler", "");
        for (const auto& [id, value] : params)
            set (id, value);
        node->setFiles (files);
        node->prepareNode (sr, block);
        clock.prepare (sr);
        out.allocate (2, block);
        env.allocate (1, block);
    }

    SamplerBlock& sampler() { return static_cast<SamplerBlock&> (*node); }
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
        envOut.assign (total, 0.0f);
        for (std::size_t pos = 0; pos < total; pos += static_cast<std::size_t> (block))
        {
            if (before)
                before (pos);
            const int n = static_cast<int> (std::min<std::size_t> (static_cast<std::size_t> (block), total - pos));
            AudioPorts audio;
            audio.outputs[0] = &out;
            audio.outputs[1] = &env;
            audio.numOutputs = 2;
            ControlPorts control;
            ctx = clock.advance (n);
            control.tempo = &ctx;
            node->processNode (audio, control, n);
            std::copy_n (out.channel (0), n, left.data() + pos);
            std::copy_n (out.channel (1), n, right.data() + pos);
            std::copy_n (env.channel (0), n, envOut.data() + pos);
        }
    }

    double sr;
    int block;
    EffectNodePtr node;
    TempoClock clock;
    TempoContext ctx;
    ChannelBuffer out, env;
    std::vector<float> left, right, envOut;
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

TEST (Sampler, RateAndTuneSetThePitch)
{
    // A 440 Hz sine recorded at 44.1 kHz, played at 48 kHz: still 440 Hz; +12 st = 880, -12 = 220
    std::vector<float> sine (22050);
    for (std::size_t i = 0; i < sine.size(); ++i)
        sine[i] = 0.5f * static_cast<float> (std::sin (2.0 * pi * 440.0 * static_cast<double> (i) / 44100.0));
    const auto path = writeWav ("sine440", 44100.0, sine);

    for (const auto& [tune, hz] : { std::pair { 0.0f, 440.0 }, { 12.0f, 880.0 }, { -12.0f, 220.0 }, { 7.0f, 440.0 * std::exp2 (7.0 / 12.0) } })
    {
        Pad d (48000.0, 64, playing (path), { { "tune", tune } });
        EXPECT_FALSE (d.sampler().isFileMissing (0));
        d.run (48000, [&d] (std::size_t pos) { d.set ("pad", pos == 0 ? 1.0f : 0.0f); });
        EXPECT_NEAR (frequency (d.left, 48000.0, 480, 9600), hz, hz * 0.001) << tune;
        // Length scales: 0.5 s at unity, 0.25 s an octave up, 1 s an octave down
        const double seconds = 0.5 / std::exp2 (static_cast<double> (tune) / 12.0);
        const auto end = static_cast<std::size_t> (seconds * 48000.0) + 2;
        EXPECT_GT (maxAbs (d.left, end - 200, end - 100), 0.1f) << tune;
        EXPECT_EQ (maxAbs (d.left, end + 4), 0.0f) << tune;
    }
}

TEST (Sampler, LevelAndPan)
{
    std::vector<float> dc (4800, 0.5f);
    const auto mono = writeWav ("dc_mono", 48000.0, dc);
    const auto stereo = writeWav ("dc_stereo", 48000.0, dc, std::vector<float> (4800, -0.25f));
    const auto hit = [] (const std::string& file, float pan, float levelDb)
    {
        Pad d (48000.0, 64, playing (file), { { "pan", pan }, { "level_db", levelDb } });
        d.run (2400, [&d] (std::size_t pos) { d.set ("pad", pos == 0 ? 1.0f : 0.0f); });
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

TEST (Sampler, RollsLandOnTheGridAtEveryRateAndBlockSize)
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
            Pad d (sr, block, playing (path), { { "roll", 6.0f } });  // 1/16
            d.clock.setBpm (137.0);
            const double samplesPerBeat = sr * 60.0 / 137.0;
            const auto releaseAt = static_cast<std::size_t> (3.0 * samplesPerBeat);
            d.run (static_cast<std::size_t> (4.5 * samplesPerBeat), [&d, releaseAt] (std::size_t pos)
            {
                d.set ("pad", pos < releaseAt ? 1.0f : 0.0f);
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
                EXPECT_NEAR (centroids[static_cast<std::size_t> (k)], k * 0.25 * samplesPerBeat + SamplerBlock::lead, 1.0e-3) << sr << " " << block << " hit " << k;
        }
    }
}

TEST (Sampler, RollSkipsALineTooCloseToThePressAndRunsWhileStopped)
{
    std::vector<float> impulse (16, 0.0f);
    impulse[0] = 0.5f;
    const auto path = writeWav ("impulse48", 48000.0, impulse);
    // 120 BPM: a beat is 24000 samples, 1/8 = 12000. Press at sample 11000 (under half a step
    // before the 12000 line): that line is skipped, the next ones (24000, 36000) play
    Pad d (48000.0, 1000, playing (path), { { "roll", 5.0f } });
    d.run (40000, [&d] (std::size_t pos) { d.set ("pad", pos >= 11000 ? 1.0f : 0.0f); });
    std::vector<std::size_t> hits;
    for (std::size_t i = 0; i < d.left.size(); ++i)
        if (std::abs (d.left[i]) > 0.1f && (hits.empty() || i > hits.back() + 8))
            hits.push_back (i);
    EXPECT_EQ (hits, (std::vector<std::size_t> { 11002, 24002, 36002 }));

    // Stopped transport: the roll keeps the tempo (the tracker's beat runs on from the tempo,
    // so lines can land a hair off whole samples: the impulse's peak sample is counted)
    Pad s (48000.0, 1000, playing (path), { { "roll", 5.0f } });
    s.clock.stop();
    s.run (40000, [&s] (std::size_t pos) { s.set ("pad", pos >= 1000 ? 1.0f : 0.0f); });
    hits.clear();
    for (std::size_t i = 0; i < s.left.size(); ++i)
        if (std::abs (s.left[i]) > 0.1f && (hits.empty() || i > hits.back() + 8))
            hits.push_back (i);
    ASSERT_EQ (hits.size(), 4u);
    for (std::size_t k = 2; k < hits.size(); ++k)
        EXPECT_NEAR (static_cast<double> (hits[k] - hits[k - 1]), 12000.0, 1.0);
}

TEST (Sampler, EightVoicesTheOldestFadesOut)
{
    // A long constant sample: n voices sum to n x 0.1. The ninth hit fades the first out over
    // 2 ms, so the level returns to 0.8, with no step from the fading voice
    const auto path = writeWav ("dc_long", 48000.0, std::vector<float> (96000, 0.1f));
    Pad d (48000.0, 100, playing (path), { { "mode", static_cast<float> (SamplerBlock::overlap) } });
    d.run (20000, [&d] (std::size_t pos) { d.set ("pad", (pos / 100) % 2 == 0 && pos < 1800 ? 1.0f : 0.0f); });  // 9 presses, 200 samples apart
    const float unit = 3277.0f / 32768.0f;
    EXPECT_NEAR (d.left[1500], 8.0f * unit, 1.0e-5f);   // 8 voices
    EXPECT_NEAR (d.left[1602], 9.0f * unit, 0.01f);    // the 9th joins, the 1st is fading
    EXPECT_NEAR (d.left[1600 + 200], 8.0f * unit, 1.0e-5f);  // 2 ms later: 8 again
    float worstStep = 0.0f;
    for (std::size_t i = 1603; i < 1800; ++i)
        worstStep = std::max (worstStep, std::abs (d.left[i] - d.left[i - 1]));
    EXPECT_LT (worstStep, unit * 0.02f);  // a 96-sample raised cosine: < 1/48 of the voice per sample
}

TEST (Sampler, BypassIgnoresNewHitsAndReleaseStopsTheRoll)
{
    Pad bypassed (48000.0, 64, {}, { { "bypass", 1.0f } });
    bypassed.run (9600, [&bypassed] (std::size_t pos) { bypassed.set ("pad", pos == 0 ? 1.0f : 0.0f); });
    EXPECT_EQ (maxAbs (bypassed.left), 0.0f);

    // A held 1/4 roll: hits on beats 0 and 1 (24000 at 120 BPM); released before beat 2: none after
    std::vector<float> impulse (16, 0.0f);
    impulse[0] = 0.5f;
    const auto path = writeWav ("impulse_b", 48000.0, impulse);
    Pad d (48000.0, 64, playing (path), { { "roll", 4.0f } });
    d.run (96000, [&d] (std::size_t pos) { d.set ("pad", pos < 40000 ? 1.0f : 0.0f); });
    EXPECT_GT (maxAbs (d.left, 0, 20), 0.4f);
    EXPECT_GT (maxAbs (d.left, 24000, 24020), 0.4f);
    EXPECT_EQ (maxAbs (d.left, 24100), 0.0f);
}

TEST (Sampler, PortsParamsFileAndCatalog)
{
    const auto* entry = findCatalogEntry ("Sampler", "");
    ASSERT_NE (entry, nullptr);
    EXPECT_EQ (findCatalogEntry ("Drum Sampler", ""), nullptr);
    EXPECT_EQ (entry->category, "Performance");
    EXPECT_EQ (entry->numInputs, 0);
    ASSERT_EQ (entry->numOutputs, 2);
    EXPECT_EQ (entry->outputKinds[0], PortKind::audio);
    EXPECT_EQ (entry->outputKinds[1], PortKind::mod);
    EXPECT_EQ (entry->tailPolicy, TailPolicy::ringOut);
    ASSERT_EQ (entry->files.size(), 1u);
    EXPECT_STREQ (entry->files[0].def, "builtin:kick");
    EXPECT_TRUE (entry->files[0].folders);
    for (const char* id : { "pad", "level_db", "pan", "tune", "roll", "mode", "randomize" })
        EXPECT_TRUE (std::any_of (entry->params.begin(), entry->params.end(), [id] (const ParamSpec& s) { return std::string (s.id) == id; })) << id;
}

TEST (Sampler, PlaysAFileExactly)
{
    // At its own rate, tune 0, level 0 dB and centre pan a hit is the sample itself
    std::vector<float> l (3000), r (3000);
    for (std::size_t i = 0; i < l.size(); ++i)
    {
        l[i] = 0.5f * static_cast<float> (std::sin (0.03 * static_cast<double> (i)));
        r[i] = 0.4f * static_cast<float> (std::cos (0.05 * static_cast<double> (i)));
    }
    Pad d (48000.0, 64, playing (writeWav ("exact", 48000.0, l, r)));
    d.run (6000, [&d] (std::size_t pos) { d.set ("pad", pos == 0 ? 1.0f : 0.0f); });
    const auto& s = d.sampler().getSample (0);
    ASSERT_EQ (s.length(), 3000);
    ASSERT_TRUE (s.isStereo());
    EXPECT_EQ (d.sampler().currentFile (0), "");  // not a folder
    for (std::size_t i = 0; i < 3000; ++i)
    {
        ASSERT_EQ (d.left[i + 2], s.left[i]) << i;  // the 2-sample lead (the interpolator's first frames read before it)
        ASSERT_EQ (d.right[i + 2], s.right[i]) << i;
    }
    EXPECT_EQ (maxAbs (d.left, 3004), 0.0f);
}

TEST (Sampler, BuiltinSoundsAndMissingFiles)
{
    const std::pair<const char*, SamplerBlock::Builtin> sounds[] = {
        { "builtin:kick", SamplerBlock::kick }, { "builtin:snare", SamplerBlock::snare }, { "builtin:clap", SamplerBlock::clap },
        { "builtin:tom", SamplerBlock::tom }, { "builtin:", SamplerBlock::kick }, { "/no/such/hit.wav", SamplerBlock::kick },
        { "factory:beat_thang/kick1.wav", SamplerBlock::kick },
    };
    for (const auto& [path, sound] : sounds)
    {
        Pad d (44100.0, 64, playing (path));
        EXPECT_EQ (d.sampler().isFileMissing (0), std::string (path).rfind ("builtin:", 0) != 0) << path;
        const auto expected = SamplerBlock::builtinSample (sound, 44100.0);
        ASSERT_EQ (d.sampler().getNumSamples(), 1);
        EXPECT_EQ (d.sampler().getSample (0).left, expected.left) << path;
        EXPECT_EQ (expected.left.front(), 0.0f);  // starts and ends at 0 (no clicks)
        EXPECT_EQ (expected.left.back(), 0.0f);
        d.run (8820, [&d] (std::size_t pos) { d.set ("pad", pos == 0 ? 1.0f : 0.0f); });
        EXPECT_GT (maxAbs (d.left), 0.3f) << path;
        for (const float v : d.left)
            ASSERT_TRUE (std::isfinite (v));
    }
}

TEST (Sampler, RetriggerChokesTheLastHitOverlapLetsItRing)
{
    // A long constant sample. Retrigger: the second press (sample 1000) fades the first hit out
    // over 3 ms from the new hit's first sample, so one voice is left, with no step
    const auto path = writeWav ("dc_choke", 48000.0, std::vector<float> (96000, 0.1f));
    const float unit = 3277.0f / 32768.0f;
    const auto press = [] (Pad& d) { d.run (8000, [&d] (std::size_t pos) { d.set ("pad", pos == 0 || pos == 1000 ? 1.0f : 0.0f); }); };
    Pad choke (48000.0, 100, playing (path));
    press (choke);
    EXPECT_NEAR (choke.left[900], unit, 1.0e-5f);
    EXPECT_NEAR (choke.left[1001], unit, 1.0e-5f);  // the new hit's lead: the old one hasn't started fading
    EXPECT_NEAR (choke.left[1002 + 150], unit, 1.0e-5f);  // 3 ms later: one voice
    EXPECT_NEAR (choke.left[6000], unit, 1.0e-5f);
    float worst = 0.0f;  // after the new hit's onset (its interpolator lead-in), the fade is smooth
    for (std::size_t i = 1005; i < 1200; ++i)
        worst = std::max (worst, std::abs (choke.left[i] - choke.left[i - 1]));
    EXPECT_LT (worst, unit * 0.02f);

    Pad ring (48000.0, 100, playing (path), { { "mode", 1.0f } });
    press (ring);
    EXPECT_NEAR (ring.left[6000], 2.0f * unit, 1.0e-5f);

    // A 1/16 roll at odd block sizes: each hit chokes the last one from its own (mid-block) sample
    for (const int block : { 1, 7, 333 })
    {
        Pad roll (48000.0, block, playing (path), { { "roll", 6.0f } });
        roll.run (36000, [&roll] (std::size_t pos) { roll.set ("pad", pos < 30000 ? 1.0f : 0.0f); });
        EXPECT_LT (*std::max_element (roll.left.begin(), roll.left.end()), 2.01f * unit) << block;  // the new hit over the old one's fade, never more
        EXPECT_NEAR (roll.left[6000 + 2 + 200], unit, 1.0e-5f) << block;  // one voice between hits
    }
}

TEST (Sampler, EnvOutletPulsesOnHits)
{
    Pad d (48000.0, 64);
    d.run (48000, [&d] (std::size_t pos) { d.set ("pad", pos == 0 ? 1.0f : 0.0f); });
    EXPECT_NEAR (maxAbs (d.envOut), 1.0f, 0.02f);
    EXPECT_EQ (maxAbs (d.envOut, 27000), 0.0f);  // over with the sound
    for (const float v : d.envOut)
        ASSERT_TRUE (v >= 0.0f && v <= 1.0f);
    EXPECT_LT (std::max_element (d.envOut.begin(), d.envOut.end()) - d.envOut.begin(), 2400);
    EXPECT_LT (d.envOut[20000], 0.5f);

    Pad quiet (48000.0, 64, {}, { { "level_db", -6.0f } });  // the level scales it
    quiet.run (24000, [&quiet] (std::size_t pos) { quiet.set ("pad", pos == 0 ? 1.0f : 0.0f); });
    EXPECT_NEAR (maxAbs (quiet.envOut), dbToGain (-6.0f), 0.02f);
}

TEST (Urn, EveryIndexOnceASeriesAndNoRepeatAcrossSeries)
{
    for (const int size : { 1, 2, 3, 16, 100 })
    {
        Urn urn;
        urn.setSize (size);
        int last = -1;
        std::vector<int> firsts (static_cast<std::size_t> (size), 0);
        for (int series = 0; series < 2000; ++series)
        {
            std::vector<bool> seen (static_cast<std::size_t> (size), false);
            for (int i = 0; i < size; ++i)
            {
                const int k = urn.draw();
                ASSERT_TRUE (k >= 0 && k < size);
                ASSERT_FALSE (seen[static_cast<std::size_t> (k)]);
                seen[static_cast<std::size_t> (k)] = true;
                if (size > 1)
                    ASSERT_NE (k, last);
                if (i == 0)
                    ++firsts[static_cast<std::size_t> (k)];
                last = k;
            }
        }
        if (size == 16)  // every index starts a series about as often: 125 +- 5 sigma
            for (const int n : firsts)
                EXPECT_NEAR (n, 125, 55);
    }
    Urn empty;
    empty.setSize (0);
    EXPECT_EQ (empty.draw(), -1);
}

namespace
{
/** A folder of constant samples (0.01, 0.02 ...) named hit1.wav, hit2.wav ..., with things to ignore beside them. */
struct SampleFolder
{
    yup::File folder = yup::File::createTempFile ("samples");
    explicit SampleFolder (int count)
    {
        folder.createDirectory();
        for (int i = 1; i <= count; ++i)
            add ("hit" + yup::String (i) + (i == 2 ? ".WAV" : ".wav"), 0.01f * static_cast<float> (i));
        folder.getChildFile ("._hit1.wav").replaceWithText ("macOS's own");
        folder.getChildFile ("notes.txt").replaceWithText ("no");
        folder.getChildFile ("more").createDirectory();
        yup::File (yup::String (writeWav ("folder_sub", 48000.0, { 0.5f }))).copyFileTo (folder.getChildFile ("more/other.wav"));
    }
    ~SampleFolder() { folder.deleteRecursively(); }
    void add (const yup::String& name, float value)
    {
        yup::File (yup::String (writeWav ("folder_one", 48000.0, std::vector<float> (4800, value)))).copyFileTo (folder.getChildFile (name));
    }
    std::string path() const { return folder.getFullPathName().toStdString(); }
};
int hitAt (const Pad& d, std::size_t i) { return static_cast<int> (std::lround (d.left[i] * 100.0f)); }
} // namespace

TEST (Sampler, AFolderStartsAtItsFirstAndRandomizeDrawsWithoutRepeats)
{
    const SampleFolder f (12);
    const auto run = [&f] (int offset)
    {
        // Randomize and the pad on one button, every 1000 samples: each press plays the new sample
        Pad d (48000.0, 100, playing (f.path()));
        EXPECT_EQ (d.sampler().getNumSamples(), 12);
        EXPECT_EQ (d.sampler().currentFile (0), "hit1.wav");
        EXPECT_EQ (d.sampler().getSample (1).left[100], 655.0f / 32768.0f);  // hit2, not hit10: number order
        EXPECT_EQ (d.sampler().fileWarning (0), "");
        d.run (40000, [&d, offset] (std::size_t pos)
        {
            const auto p = static_cast<int> (pos) - offset;
            d.set ("pad", p % 1000 == 0 ? 1.0f : 0.0f);
            d.set ("randomize", p >= 1000 && p % 1000 == 0 ? 1.0f : 0.0f);
        });
        std::vector<int> hits;
        for (std::size_t i = static_cast<std::size_t> (offset) + 500; i < d.left.size(); i += 1000)
            hits.push_back (hitAt (d, i));
        return hits;
    };
    const auto a = run (0);
    EXPECT_EQ (a[0], 1);  // before the first draw: the first by name
    for (std::size_t series = 0; series < 3; ++series)
    {
        std::vector<int> drawn (a.begin() + 1 + static_cast<int> (series) * 12, a.begin() + 13 + static_cast<int> (series) * 12);
        std::sort (drawn.begin(), drawn.end());
        EXPECT_EQ (drawn, (std::vector<int> { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12 })) << series;
        if (series > 0)
            EXPECT_NE (a[series * 12], a[series * 12 + 1]);
    }
    EXPECT_EQ (run (0), a);    // the same presses draw the same (a take's replay)
    EXPECT_NE (run (300), a);  // other moments draw others
}

TEST (Sampler, RandomizeLeavesWhatSoundsAndRollsKeepTheSample)
{
    const SampleFolder f (6);
    Pad d (48000.0, 100, playing (f.path()));
    d.run (4000, [&d] (std::size_t pos)
    {
        d.set ("pad", pos == 0 ? 1.0f : 0.0f);
        d.set ("randomize", pos >= 1000 ? 1.0f : 0.0f);  // held: one draw
    });
    EXPECT_EQ (hitAt (d, 3900), 1);  // still the old one, to its end
    const auto now = d.sampler().getCurrent();
    EXPECT_EQ (d.sampler().currentFile (0), "hit" + std::to_string (now + 1) + ".wav");

    Pad roll (48000.0, 100, playing (f.path()), { { "roll", 7.0f } });
    roll.run (24000, [&roll] (std::size_t pos) { roll.set ("pad", 1.0f); roll.set ("randomize", pos == 0 ? 1.0f : 0.0f); });
    for (std::size_t i = 1500; i < 24000; i += 3000)
        EXPECT_EQ (hitAt (roll, i), hitAt (roll, 1500));

    // Coming back from bypass keeps the sample drawn
    Pad b (48000.0, 100, playing (f.path()));
    b.run (100, [&b] (std::size_t) { b.set ("randomize", 1.0f); });
    const auto drawn = b.sampler().getCurrent();
    b.set ("bypass", 1.0f);
    b.run (48000);
    b.set ("bypass", 0.0f);
    b.run (4800);
    EXPECT_EQ (b.sampler().getCurrent(), drawn);
}

TEST (Sampler, AFolderSaysWhatItLeftOut)
{
    SampleFolder f (3);
    f.folder.getChildFile ("hit0.wav").replaceWithText ("not audio");
    Pad d (48000.0, 64, playing (f.path()));
    EXPECT_FALSE (d.sampler().isFileMissing (0));
    EXPECT_EQ (d.sampler().getNumSamples(), 3);
    EXPECT_EQ (d.sampler().fileWarning (0), "1 unreadable");

    for (int i = 4; i <= samples::maxFolderFiles + 5; ++i)
        f.folder.getChildFile ("hit3.wav").copyFileTo (f.folder.getChildFile ("hit" + yup::String (i) + ".wav"));
    Pad many (48000.0, 64, playing (f.path()));
    EXPECT_EQ (many.sampler().getNumSamples(), samples::maxFolderFiles - 1);
    EXPECT_EQ (many.sampler().fileWarning (0), "only the first 256 of 262 loaded, 1 unreadable");

    const SampleFolder none (0);
    Pad empty (48000.0, 64, playing (none.path()));
    EXPECT_TRUE (empty.sampler().isFileMissing (0));
    EXPECT_EQ (empty.sampler().getNumSamples(), 1);  // the built-in kick
}

TEST (Sampler, FileRoundTripsUndoesAndMakesANewInstance)
{
    RigModel model;
    const auto id = edits::addBlock (model, "Sampler", "", 0.0f, 0.0f);
    EXPECT_EQ (edits::filePath (model, id, "sample"), "builtin:kick");
    const auto before = model.toJsonString();
    edits::setFile (model, id, "sample", "builtin:tom");
    edits::setFile (model, id, "sample", "/Users/someone/kick 2.wav");
    EXPECT_EQ (RigDescription::fromModel (model).nodes[0].files,
               (std::vector<std::pair<std::string, std::string>> { { "sample", "/Users/someone/kick 2.wav" } }));
    const auto json = model.toJsonString();
    RigModel loaded;
    ASSERT_TRUE (RigModel::fromJsonString (json, loaded).wasOk());
    EXPECT_EQ (loaded.toJsonString(), json);
    model.getUndoManager().undo();
    EXPECT_EQ (edits::filePath (model, id, "sample"), "builtin:tom");
    model.getUndoManager().undo();
    EXPECT_EQ (model.toJsonString(), before);

    // The compiler: the same file reuses the node (and the sample it drew), a new one makes a new instance
    Engine engine;
    engine.prepare (48000.0, 64);
    RigDescription rig;
    rig.nodes = { { "hit", "Sampler", "", {} } };
    ASSERT_EQ (engine.setRigNow (rig), "");
    const auto first = engine.getNodes().at (0).node;
    ASSERT_EQ (engine.setRigNow (rig), "");
    EXPECT_EQ (engine.getNodes().at (0).node, first);
    rig.nodes[0].files = { { "sample", "builtin:snare" } };
    ASSERT_EQ (engine.setRigNow (rig), "");
    EXPECT_NE (engine.getNodes().at (0).node, first);
}

// The D-pad's SubdivMap sends one index to every synced block: Roll must read it as they do
TEST (Sampler, RollPlaysTheLengthASubdivParamWouldAtEveryIndex)
{
    std::vector<float> impulse (16, 0.0f);
    impulse[0] = 0.5f;
    const auto path = writeWav ("impulse_c", 48000.0, impulse);
    for (int index = 0; index <= numSubdivisions; ++index)
    {
        const bool off = index == numSubdivisions;
        const double step = off ? 1.0 : subdivisionBeats (index) * 48000.0 * 60.0 / 240.0;
        Pad d (48000.0, 480, playing (path), { { "roll", static_cast<float> (index) } });
        d.clock.setBpm (240.0);
        d.run (off ? 48000 : static_cast<std::size_t> (2.5 * step), [&d] (std::size_t) { d.set ("pad", 1.0f); });
        std::vector<double> hits;
        for (std::size_t i = 0; i < d.left.size(); ++i)
            if (d.left[i] != 0.0f && (hits.empty() || static_cast<double> (i) - hits.back() > 100.0))
                hits.push_back (static_cast<double> (i));
        if (off)
        {
            EXPECT_EQ (hits.size(), 1u);
            continue;
        }
        ASSERT_GE (hits.size(), 3u) << subdivisions[index].name;
        EXPECT_NEAR (hits[1] - hits[0], step, 3.0) << subdivisions[index].name;
        EXPECT_NEAR (hits[2] - hits[0], 2.0 * step, 3.0) << subdivisions[index].name;
    }

    for (const auto& p : SamplerBlock().info().params)
        if (std::string (p.id) == "roll")
        {
            EXPECT_EQ (std::string (p.choices), std::string (subdivisionChoices) + "|Off");
            EXPECT_EQ (p.def, static_cast<float> (numSubdivisions));
        }
}

// Rig v13: a saved Roll keeps its length; other blocks and an unsaved Roll (Off) are untouched
TEST (Sampler, RollMigratesToTheSharedNoteLengths)
{
    const float expected[] = { 19.0f, 4.0f, 5.0f, 6.0f, 7.0f, 14.0f, 15.0f };
    for (int old = 0; old <= 6; ++old)
    {
        const auto v12 = yup::String (R"({ "schemaVersion": 12, "kind": "rig", "rig": { "type": "Rig", "properties": {}, "children": [
            { "type": "Node", "properties": { "id": "a", "type": "Sampler" }, "children": [
                { "type": "Param", "properties": { "id": "tune", "value": 3 } },
                { "type": "Param", "properties": { "id": "roll", "value": )") + yup::String (old) + R"( } } ] },
            { "type": "Node", "properties": { "id": "b", "type": "Sampler" }, "children": [] } ] } })";
        RigModel m;
        ASSERT_TRUE (RigModel::fromJsonString (v12, m).wasOk());
        const auto d = RigDescription::fromModel (m);
        ASSERT_EQ (d.nodes.size(), 2u);
        const std::vector<std::pair<std::string, float>> want { { "tune", 3.0f }, { "roll", expected[old] } };
        EXPECT_EQ (d.nodes[0].params, want) << old;
        EXPECT_TRUE (d.nodes[1].params.empty());
    }
}

// Rig v12, bindings v3: the four-pad Drum Sampler became four Samplers
TEST (Sampler, ADrumSamplerBecomesFourSamplers)
{
    const yup::String v11 = R"({ "schemaVersion": 11, "kind": "rig", "rig": { "type": "Rig", "properties": {}, "children": [
        { "type": "Node", "properties": { "id": "gain", "type": "Gain" }, "children": [] },
        { "type": "Node", "properties": { "id": "drums", "type": "Drum Sampler", "variant": "", "x": 100, "y": 50, "name": "Live" }, "children": [
            { "type": "Param", "properties": { "id": "pad1_level_db", "value": -3 } },
            { "type": "Param", "properties": { "id": "pad2_mode", "value": 1 } },
            { "type": "Param", "properties": { "id": "pad4_roll", "value": 3 } },
            { "type": "Param", "properties": { "id": "trim_out", "value": -2 } },
            { "type": "File", "properties": { "id": "pad1", "path": "/mine/boom.wav" } },
            { "type": "File", "properties": { "id": "pad2", "path": "factory:beat_thang/snare6.wav" } } ] },
        { "type": "Node", "properties": { "id": "out", "type": "Output" }, "children": [] },
        { "type": "Cord", "properties": { "from": "drums", "fromPort": 0, "to": "out", "toPort": 0, "faded": true }, "children": [] },
        { "type": "Cord", "properties": { "from": "drums", "fromPort": 1, "to": "gain", "toPort": 1 }, "children": [] } ] } })";
    RigModel m;
    const auto r = RigModel::fromJsonString (v11, m);
    ASSERT_TRUE (r.wasOk()) << r.getErrorMessage().toRawUTF8();
    const auto d = RigDescription::fromModel (m);
    ASSERT_EQ (d.nodes.size(), 6u);
    const char* ids[] = { "drums", "drums snare", "drums clap", "drums tom" };
    const char* names[] = { "Live kick", "Live snare", "Live clap", "Live tom" };
    const char* files[] = { "/mine/boom.wav", "builtin:snare", "builtin:clap", "builtin:tom" };
    using Params = std::vector<std::pair<std::string, float>>;
    const Params params[] = { { { "level_db", -3.0f }, { "trim_out", -2.0f } }, { { "mode", 1.0f }, { "trim_out", -2.0f } },
                              { { "trim_out", -2.0f }, { "mode", 1.0f } }, { { "roll", 6.0f }, { "trim_out", -2.0f } } };
    for (std::size_t i = 0; i < 4; ++i)
    {
        const auto& n = d.nodes[i + 1];
        EXPECT_EQ (n.id, ids[i]);
        EXPECT_EQ (n.type, "Sampler");
        EXPECT_EQ (edits::nameOf (m, n.id), names[i]);
        EXPECT_EQ (edits::filePath (m, n.id, "sample"), files[i]);
        EXPECT_EQ (n.params, params[i]) << n.id;
    }
    ASSERT_EQ (d.cords.size(), 5u);
    for (std::size_t i = 0; i < 4; ++i)
    {
        EXPECT_EQ (d.cords[i].from, ids[i]);
        EXPECT_EQ (d.cords[i].to, "out");
    }
    EXPECT_EQ (d.cords[4].from, "drums");
    EXPECT_EQ (d.cords[4].fromPort, 1);
    Engine engine;
    engine.prepare (48000.0, 64);
    EXPECT_EQ (engine.setRigNow (d), "");

    const yup::String v2 = R"({ "schemaVersion": 2, "kind": "bindings", "bindings": { "type": "Bindings", "properties": {}, "children": [
        { "type": "Block", "properties": { "id": "a", "type": "Target", "node": "drums", "node_type": "Drum Sampler", "param": "pad1" }, "children": [] },
        { "type": "Block", "properties": { "id": "b", "type": "Target", "node": "drums", "param": "pad3_tune" }, "children": [] },
        { "type": "Block", "properties": { "id": "c", "type": "Target", "node": "drums", "node_type": "Drum Sampler", "param": "bypass" }, "children": [] },
        { "type": "Block", "properties": { "id": "d", "type": "Target", "node": "gain", "node_type": "Gain", "param": "gain_db" }, "children": [] } ] } })";
    BindingModel b;
    const auto rb = BindingModel::fromJsonString (v2, b);
    ASSERT_TRUE (rb.wasOk()) << rb.getErrorMessage().toRawUTF8();
    const auto target = [&b] (const char* id)
    {
        const auto block = b.findBlock (id);
        return (block.getProperty ("node").toString() + "." + block.getProperty ("param").toString() + " " + block.getProperty ("node_type").toString()).toStdString();
    };
    EXPECT_EQ (target ("a"), "drums.pad Sampler");
    EXPECT_EQ (target ("b"), "drums clap.tune Sampler");
    EXPECT_EQ (target ("c"), "drums.bypass Sampler");
    EXPECT_EQ (target ("d"), "gain.gain_db Gain");
}
