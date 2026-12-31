// SPDX-License-Identifier: GPL-2.0-or-later
// Tuba analysis (PLAN_EFFECTS 7b): pitch tracker, envelope, isPlaying, onset, and the
// context reaching every block through the engine. Ground truth for the fixtures comes from
// sousa_fx_generator's pitch_lab (tests/fixtures/pitch/*.notes.json; times in seconds).
#include "engine/analysis/TubaAnalyzer.h"
#include "engine/dsp/TubaNotes.h"
#include "engine/graph/BlockRegistry.h"
#include "engine/graph/Engine.h"

#include <yup_audio_formats/yup_audio_formats.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <map>
#include <string>
#include <vector>

using namespace tubarig;

namespace
{
struct Note
{
    double on, stable, off, hz;
    bool attack;
};

std::vector<float> readFixture (const char* name)
{
    yup::WaveAudioFormat wav;
    auto reader = wav.createReaderFor (yup::File (TUBARIG_FIXTURES_DIR).getChildFile (name).createInputStream().release());
    EXPECT_NE (reader, nullptr);
    std::vector<float> x (static_cast<std::size_t> (reader->lengthInSamples));
    float* ptrs[] = { x.data() };
    reader->read (ptrs, 1, 0, static_cast<int> (x.size()));
    return x;
}

std::vector<Note> readNotes (const char* name)
{
    yup::var doc;
    EXPECT_TRUE (yup::JSON::parse (yup::File (TUBARIG_FIXTURES_DIR).getChildFile (name).loadFileAsString(), doc).wasOk());
    std::vector<Note> notes;
    if (const auto* list = doc.getProperty ("notes", {}).getArray())
        for (const auto& q : *list)
            notes.push_back ({ q["on"], q["stable"], q["off"], q["f"], q["kind"].toString() == "attack" });
    return notes;
}

/** Per sample: pitch; per block: the context. */
struct Trace
{
    std::vector<float> pitch;
    std::vector<int> onsets;           // sample positions
    std::vector<bool> playing;         // per sample (block resolution)
};

Trace analyse (const std::vector<float>& x, double sr, int block = 64)
{
    TubaAnalyzer a;
    a.prepare (sr);
    Trace t;
    t.pitch.resize (x.size());
    t.playing.resize (x.size());
    for (std::size_t pos = 0; pos < x.size(); pos += static_cast<std::size_t> (block))
    {
        const int n = static_cast<int> (std::min<std::size_t> (static_cast<std::size_t> (block), x.size() - pos));
        a.process (x.data() + pos, n);
        const auto& c = a.getContext();
        if (c.onset >= 0)
            t.onsets.push_back (static_cast<int> (pos) + c.onset);
        for (int i = 0; i < n; ++i)
        {
            t.pitch[pos + static_cast<std::size_t> (i)] = c.pitchHz;
            t.playing[pos + static_cast<std::size_t> (i)] = c.isPlaying;
        }
    }
    return t;
}

double cents (double hz, double ref) { return 1200.0 * std::log2 (std::max (hz, 1.0e-3) / ref); }

/** pitch_lab's scoring: time from the onset until the pitch stays within 50 cents for
    30 ms; in-note accuracy and octave errors over the stable part. */
struct Score
{
    std::vector<double> toNote;
    int notes = 0, failed = 0;
    double accuracy = 0.0, octave = 0.0;
};

Score score (const std::vector<float>& pitch, const std::vector<Note>& notes, double sr)
{
    Score s;
    const auto hold = static_cast<std::size_t> (0.03 * sr);
    for (const auto& q : notes)
    {
        const auto a = static_cast<std::size_t> (q.on * sr), b = std::min (pitch.size(), static_cast<std::size_t> (q.off * sr));
        const auto ok = [&] (std::size_t i) { return std::abs (cents (static_cast<double> (pitch[i]), q.hz)) < 50.0; };
        bool found = false;
        for (std::size_t i = a; i < b && ! found; ++i)
        {
            std::size_t j = i;
            while (j < b && j - i < hold && ok (j))
                ++j;
            if (j - i >= std::min (hold, b - i))
            {
                s.toNote.push_back (static_cast<double> (i - a) / sr);
                found = true;
            }
        }
        s.failed += found ? 0 : 1;
        std::size_t good = 0, octave = 0, total = 0;
        for (auto i = std::max (a, static_cast<std::size_t> (q.stable * sr)); i < b; ++i, ++total)
        {
            const double c = cents (static_cast<double> (pitch[i]), q.hz);
            good += std::abs (c) < 50.0 ? 1u : 0u;
            octave += std::abs (std::abs (c) - 1200.0) < 300.0 ? 1u : 0u;
        }
        if (total > 0)
        {
            s.accuracy += static_cast<double> (good) / static_cast<double> (total);
            s.octave += static_cast<double> (octave) / static_cast<double> (total);
        }
        ++s.notes;
    }
    s.accuracy /= std::max (1, s.notes);
    s.octave /= std::max (1, s.notes);
    std::sort (s.toNote.begin(), s.toNote.end());
    return s;
}

double percentile (const std::vector<double>& sorted, double p)
{
    return sorted.empty() ? 1.0e9 : sorted[std::min (sorted.size() - 1, static_cast<std::size_t> (p * static_cast<double> (sorted.size())))];
}

/** Both fixtures analysed once at 48 kHz (shared by the tests below). */
const Trace& fixtureTrace (const char* wav)
{
    static std::map<std::string, Trace> cache;
    auto it = cache.find (wav);
    if (it == cache.end())
        it = cache.emplace (wav, analyse (readFixture (wav), 48000.0)).first;
    return it->second;
}

const char* fixtures[][2] = { { "tuba_fmaj_scale_2oct.wav", "pitch/tuba_fmaj_scale_2oct.notes.json" },
                              { "tuba_low_chromatic.wav", "pitch/tuba_low_chromatic.notes.json" } };
} // namespace

//==============================================================================
TEST (Analysis, TrackerMatchesTheLabOnTubaRecordings)
{
    // Both fixtures together (34 notes). The lab (149 notes, 44.1 kHz): 40 ms median to
    // the note, 96.4 % in-note, 0 octave errors. This port matches the prototype exactly
    // (0.0 cents over both fixtures, checked when it was ported).
    Score all;
    std::vector<double> toNote;
    for (const auto& [wav, truth] : fixtures)
    {
        const auto s = score (fixtureTrace (wav).pitch, readNotes (truth), 48000.0);
        toNote.insert (toNote.end(), s.toNote.begin(), s.toNote.end());
        all.notes += s.notes;
        all.failed += s.failed;
        all.accuracy += s.accuracy * s.notes;
        all.octave += s.octave * s.notes;
    }
    std::sort (toNote.begin(), toNote.end());
    const double median = percentile (toNote, 0.5), p90 = percentile (toNote, 0.9);
    const double accuracy = all.accuracy / all.notes, octave = all.octave / all.notes;
    std::printf ("  tracker: %d notes, to note median %.1f ms, p90 %.1f ms, in-note %.1f %%, octave %.2f %%, failed %d\n", all.notes,
                 median * 1000.0, p90 * 1000.0, accuracy * 100.0, octave * 100.0, all.failed);
    EXPECT_EQ (all.failed, 0);
    EXPECT_LT (median, 0.050);
    EXPECT_LT (p90, 0.120);
    EXPECT_GT (accuracy, 0.95);
    EXPECT_EQ (octave, 0.0);
}

TEST (Analysis, TrackerIsAccurateAtEveryRate)
{
    // Harmonic tones (tuba-like 1/n spectrum) from pedal F to the top of the range
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
        for (const double hz : { 29.0, 43.65, 87.3, 174.6, 349.2 })
        {
            std::vector<float> x (static_cast<std::size_t> (sr * 0.8));
            for (std::size_t i = 0; i < x.size(); ++i)
            {
                double v = 0.0;
                for (int h = 1; h * hz < 4000.0; ++h)
                    v += std::sin (2.0 * 3.141592653589793 * h * hz * static_cast<double> (i) / sr) / h;
                x[i] = static_cast<float> (0.2 * v);
            }
            TubaAnalyzer a;
            a.prepare (sr);
            a.process (x.data(), static_cast<int> (x.size()));
            EXPECT_NEAR (cents (static_cast<double> (a.getContext().pitchHz), hz), 0.0, 5.0) << sr << " Hz rate, " << hz << " Hz tone";
            EXPECT_GT (a.getContext().confidence, 0.8f) << sr << " " << hz;
            EXPECT_TRUE (a.getContext().isPlaying);
            EXPECT_NEAR (a.getContext().envelope, 0.2f * 1.7f, 0.25f);  // peak of the 1/n series ~1.7
        }
}

TEST (Analysis, OnsetsAndPlayingFollowTheNotes)
{
    int falseOnsets = 0;
    for (const auto& [wav, truth] : fixtures)
    {
        SCOPED_TRACE (wav);
        const double sr = 48000.0;
        const auto notes = readNotes (truth);
        const auto& t = fixtureTrace (wav);

        // Every separated attack (one after a gap of >= 0.3 s) gets exactly one onset within
        // 30 ms of the lab's energy onset (measured: within 20 ms)
        double previousOff = -1.0;
        for (const auto& q : notes)
        {
            if (q.attack && q.on - previousOff >= 0.3)
            {
                const auto hits = std::count_if (t.onsets.begin(), t.onsets.end(), [&] (int s)
                                                 { return s >= (q.on - 0.03) * sr && s <= (q.on + 0.03) * sr; });
                EXPECT_EQ (hits, 1) << "attack at " << q.on << " s";
            }
            previousOff = q.off;
        }
        // No onsets outside the notes (release noises, valve clicks)
        for (const int s : t.onsets)
            if (std::none_of (notes.begin(), notes.end(), [&] (const Note& q) { return s >= (q.on - 0.03) * sr && s <= q.off * sr; }))
                ++falseOnsets;

        // Playing through every note's stable part; not at the end of the take
        for (const auto& q : notes)
        {
            std::size_t on = 0, total = 0;
            for (auto i = static_cast<std::size_t> (q.stable * sr); i < static_cast<std::size_t> (q.off * sr); ++i, ++total)
                on += t.playing[i] ? 1u : 0u;
            EXPECT_GE (on, total * 98 / 100) << "note at " << q.on << " s";
        }
        EXPECT_FALSE (t.playing.back());
    }
    EXPECT_EQ (falseOnsets, 0);
}

TEST (TubaNotes, PlaysTheRecordedNotes)
{
    // What an instrument plugin gets from both fixtures, against their true notes
    int notes = 0, right = 0, missed = 0, extra = 0;
    std::vector<double> late;
    for (const int block : { 64, 512 })
        for (const auto& [wav, truth] : fixtures)
        {
            const double sr = 48000.0;
            const auto x = readFixture (wav);
            TubaAnalyzer a;
            a.prepare (sr);
            TubaNotes tuba;
            tuba.prepare (sr);
            struct Played { double at; int note; };
            std::vector<Played> played;
            int sounding = -1;
            for (std::size_t pos = 0; pos < x.size(); pos += static_cast<std::size_t> (block))
            {
                const int n = static_cast<int> (std::min<std::size_t> (static_cast<std::size_t> (block), x.size() - pos));
                a.process (x.data() + pos, n);
                const auto c = tuba.process (a.getContext(), n);
                EXPECT_EQ (c.off >= 0 ? c.off : sounding, sounding);  // only what sounds ends
                if (c.off >= 0)
                    sounding = -1;
                if (c.on >= 0)
                {
                    EXPECT_EQ (sounding, -1);
                    sounding = c.on;
                    played.push_back ({ static_cast<double> (pos) / sr, c.on });
                }
            }
            EXPECT_EQ (sounding, -1);
            const auto list = readNotes (truth);
            std::vector<bool> used (played.size());
            for (const auto& q : list)
            {
                const int wanted = static_cast<int> (std::lround (69.0 + 12.0 * std::log2 (q.hz / 440.0)));
                ++notes;
                bool found = false;
                for (std::size_t i = 0; i < played.size() && ! found; ++i)
                    if (! used[i] && played[i].note == wanted && played[i].at >= q.on - 0.02 && played[i].at <= q.off)
                    {
                        found = used[i] = true;
                        late.push_back (played[i].at - q.on);
                    }
                (found ? right : missed) += 1;
            }
            for (std::size_t i = 0; i < played.size(); ++i)
                extra += used[i] ? 0 : 1;
        }
    std::sort (late.begin(), late.end());
    std::printf ("  tuba notes: %d, right %d, missed %d, extra %d, late median %.0f ms, p90 %.0f ms\n", notes, right, missed, extra,
                 percentile (late, 0.5) * 1000.0, percentile (late, 0.9) * 1000.0);
    // Measured: 66 of 68, 5 extra (neighbours of a slurred note), 61 and 129 ms
    EXPECT_GE (right, 64);
    EXPECT_LE (extra, 8);
    EXPECT_LT (percentile (late, 0.5), 0.080);
}

namespace
{
std::atomic<float> probeSeen { 0.0f };

/** Reads the analysis a block gets in ControlPorts. */
class AnalysisProbe final : public EffectNode
{
public:
    BlockInfo info() const override
    {
        BlockInfo b;
        b.type = "TestAnalysisProbe";
        b.inputs = { { "in" } };
        b.outputs = { { "out" } };
        return b;
    }
    void prepare (double, int) override {}
    void reset() noexcept override {}
    void process (AudioPorts& audio, ControlPorts& control, int n) noexcept override
    {
        probeSeen.store (control.analysis->pitchHz, std::memory_order_relaxed);
        std::copy_n (audio.inputs[0]->channel (0), n, audio.outputs[0]->channel (0));
    }
};
} // namespace

TEST (Analysis, EngineAnalysesTheInputChannelAndHandsItToBlocks)
{
    BlockRegistry::getInstance().add ({ "TestAnalysisProbe", "", [] { return EffectNodePtr (std::make_shared<AnalysisProbe>()); } });
    Engine engine;
    engine.prepare (48000.0, 64);
    RigDescription rig;
    rig.nodes = { { "in", "Input", "", { { "channel", 1.0f } } }, { "probe", "TestAnalysisProbe", "", {} }, { "out", "Output", "", {} } };
    rig.cords = { { "in", "probe", 0, 0 }, { "probe", "out", 0, 0 } };
    ASSERT_EQ (engine.setRigNow (rig), "");

    // The tuba on device channel 1, silence on channel 0: the analysis follows the Input block
    const auto x = readFixture ("tuba_low_chromatic.wav");
    std::vector<float> silence (64, 0.0f), outL (64), outR (64);
    float pitchAt2s = 0.0f;
    for (std::size_t pos = 0; pos + 64 <= x.size(); pos += 64)
    {
        const float* in[] = { silence.data(), x.data() + pos };
        float* out[] = { outL.data(), outR.data() };
        engine.process (in, 2, out, 2, 64);
        if (pos == 96000)
            pitchAt2s = engine.getAnalysis().pitchHz;
    }
    EXPECT_NEAR (cents (static_cast<double> (pitchAt2s), 46.3), 0.0, 50.0);  // the first note (lab: 46.3 Hz)
    EXPECT_EQ (probeSeen.load(), engine.getAnalysis().pitchHz);
    EXPECT_EQ (engine.getOnsetCount(), 5u);  // five attacked notes
}
