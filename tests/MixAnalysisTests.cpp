// SPDX-License-Identifier: GPL-2.0-or-later
// Mix analysis (PLAN_CAPTURE 12d) against signals with known answers: the EBU R128 test tones
// (Tech 3341 loudness, Tech 3342 loudness range, true peak between samples), pink and white
// noise tilt, an AM tone's modulation at its rate in beats, mono / wide / inverted noise, a
// decay of known time, a click track's tempo, and the JSON and PNG written.
#include "engine/analysis/mix/MixFiles.h"
#include "engine/analysis/mix/Plot.h"

#include <yup_core/yup_core.h>
#include <yup_dsp/yup_dsp.h>

#include <gtest/gtest.h>

#include <cmath>
#include <random>
#include <vector>

using namespace tubarig;

namespace
{
constexpr double pi = 3.14159265358979323846;

using Stereo = std::vector<std::vector<float>>;

/** A 1 kHz sine burst in both channels at a peak level, appended. */
void appendSine (Stereo& s, double sr, double seconds, double dbfs, double hz = 1000.0)
{
    if (s.empty())
        s.resize (2);
    const double amp = std::pow (10.0, dbfs / 20.0);
    const auto n = static_cast<std::size_t> (std::lround (seconds * sr));
    const auto start = s[0].size();
    for (auto& c : s)
        for (std::size_t i = 0; i < n; ++i)
            c.push_back (static_cast<float> (amp * std::sin (2.0 * pi * hz * static_cast<double> (start + i) / sr)));
}

double integrated (const Stereo& s, double sr)
{
    return mix::measureLoudness ({ s[0].data(), s[1].data() }, s[0].size(), sr).integratedLufs;
}

/** Gaussian noise with power density f^-alpha (alpha 1 = pink, 0 = white): shaped 65536-point
    blocks (YUP's FFT maximum), overlap-added with sine windows so the power stays even. */
std::vector<float> coloredNoise (std::size_t log2n, double alpha, unsigned seed, double rmsDb = -20.0)
{
    const std::size_t n = std::size_t (1) << log2n, block = 65536, hop = block / 2;
    yup::FFTProcessor<float> fft (static_cast<int> (block));
    fft.setScaling (yup::FFTProcessor<float>::FFTScaling::none);
    std::mt19937 rng (seed);
    std::normal_distribution<double> g;
    std::vector<float> spectrum (2 * block), chunk (block), out (n + block, 0.0f);
    for (std::size_t start = 0; start < n + hop; start += hop)
    {
        std::fill (spectrum.begin(), spectrum.end(), 0.0f);
        for (std::size_t k = 1; k < block / 2; ++k)
        {
            const double mag = std::pow (static_cast<double> (k), -alpha / 2.0);
            spectrum[2 * k] = static_cast<float> (mag * g (rng));
            spectrum[2 * k + 1] = static_cast<float> (mag * g (rng));
        }
        fft.performRealFFTInverse (spectrum.data(), chunk.data());
        for (std::size_t i = 0; i < block && start + i < out.size(); ++i)
            out[start + i] += static_cast<float> (std::sin (pi * (static_cast<double> (i) + 0.5) / static_cast<double> (block))) * chunk[i];
    }
    out.erase (out.begin(), out.begin() + static_cast<long> (hop));  // skip the half-faded start
    out.resize (n);
    double ms = 0.0;
    for (const float v : out)
        ms += static_cast<double> (v) * static_cast<double> (v);
    const double gain = std::pow (10.0, rmsDb / 20.0) / std::sqrt (ms / static_cast<double> (n));
    for (auto& v : out)
        v = static_cast<float> (static_cast<double> (v) * gain);
    return out;
}

mix::Analysis analyseStereo (Stereo s, double sr, double bpm = 0.0, std::vector<float> dry = {})
{
    mix::Input in;
    in.sampleRate = sr;
    in.channels = std::move (s);
    in.bpm = bpm;
    in.dry = std::move (dry);
    in.source.kind = "file";
    in.source.label = "test";
    return mix::analyse (in);
}
} // namespace

//==============================================================================
TEST (MixLoudness, Tech3341SinesAndGating)
{
    // EBU Tech 3341 cases 1-5 (stereo 1 kHz sines; levels in dBFS peak per channel)
    for (const double sr : { 48000.0, 44100.0, 96000.0 })
    {
        Stereo s;
        appendSine (s, sr, 20.0, -23.0);
        const auto l = mix::measureLoudness ({ s[0].data(), s[1].data() }, s[0].size(), sr);
        EXPECT_NEAR (l.integratedLufs, -23.0, 0.1) << sr;
        EXPECT_NEAR (l.momentaryMaxLufs, -23.0, 0.1) << sr;
        EXPECT_NEAR (l.shortTermMaxLufs, -23.0, 0.1) << sr;
        EXPECT_NEAR (l.truePeakDbtp, -23.0, 0.2) << sr;
        EXPECT_NEAR (l.plrDb, 0.0, 0.3) << sr;
        EXPECT_NEAR (l.crestDb, 3.01, 0.05) << sr;
        EXPECT_NEAR (l.rmsDbfs, -23.0, 0.05) << sr;  // sine convention
    }
    const double sr = 48000.0;
    {
        Stereo s;
        appendSine (s, sr, 20.0, -33.0);
        EXPECT_NEAR (integrated (s, sr), -33.0, 0.1);
    }
    {
        Stereo s;  // case 3: the relative gate drops the -36 dB parts
        appendSine (s, sr, 10.0, -36.0);
        appendSine (s, sr, 60.0, -23.0);
        appendSine (s, sr, 10.0, -36.0);
        EXPECT_NEAR (integrated (s, sr), -23.0, 0.1);
    }
    {
        Stereo s;  // case 4: the absolute gate drops -72
        appendSine (s, sr, 10.0, -72.0);
        appendSine (s, sr, 10.0, -36.0);
        appendSine (s, sr, 60.0, -23.0);
        appendSine (s, sr, 10.0, -36.0);
        appendSine (s, sr, 10.0, -72.0);
        EXPECT_NEAR (integrated (s, sr), -23.0, 0.1);
    }
    {
        Stereo s;  // case 5
        appendSine (s, sr, 20.0, -26.0);
        appendSine (s, sr, 20.1, -20.0);
        appendSine (s, sr, 20.0, -26.0);
        EXPECT_NEAR (integrated (s, sr), -23.0, 0.1);
    }
    {
        Stereo s;  // silence: no loudness
        s.assign (2, std::vector<float> (48000, 0.0f));
        EXPECT_TRUE (std::isnan (integrated (s, sr)));
    }
}

TEST (MixLoudness, Tech3342LoudnessRange)
{
    const double sr = 48000.0;
    struct Case
    {
        std::vector<double> levels;
        double lra;
    };
    for (const auto& c : { Case { { -20.0, -30.0 }, 10.0 }, Case { { -20.0, -15.0 }, 5.0 }, Case { { -40.0, -20.0 }, 20.0 },
                           Case { { -50.0, -35.0, -20.0, -35.0, -50.0 }, 15.0 } })
    {
        Stereo s;
        for (const double l : c.levels)
            appendSine (s, sr, 20.0, l);
        const auto l = mix::measureLoudness ({ s[0].data(), s[1].data() }, s[0].size(), sr);
        EXPECT_NEAR (l.rangeLu, c.lra, 1.0) << c.levels.front() << " " << c.levels[1];
    }
}

TEST (MixLoudness, TruePeakBetweenSamples)
{
    // Sines at fs/4, fs/6, fs/8 with phases that put the samples beside the crest: the sample
    // peak reads low, the true peak (Tech 3341 tolerance +0.2 / -0.4 dB) reads the crest
    struct Case
    {
        double divisor, phaseDeg, samplePeakDb;
    };
    for (const double sr : { 48000.0, 44100.0 })
        for (const auto& c : { Case { 4.0, 45.0, -9.03 }, Case { 6.0, 60.0, -7.27 }, Case { 8.0, 67.5, -6.71 } })
        {
            const double amp = 0.5;  // -6.02 dBFS
            std::vector<float> x (static_cast<std::size_t> (sr));
            // Faded in and out over 10 ms: an abrupt start would ring past the crest
            const double fade = 0.01 * sr;
            for (std::size_t i = 0; i < x.size(); ++i)
            {
                const double edge = std::min (static_cast<double> (i), static_cast<double> (x.size() - 1 - i));
                const double gain = edge < fade ? 0.5 - 0.5 * std::cos (pi * edge / fade) : 1.0;
                x[i] = static_cast<float> (gain * amp * std::sin (2.0 * pi * static_cast<double> (i) / c.divisor + c.phaseDeg * pi / 180.0));
            }
            const double tp = mix::truePeakDb ({ x.data() }, x.size(), sr);
            EXPECT_GT (tp, -6.02 - 0.4) << c.divisor;
            EXPECT_LT (tp, -6.02 + 0.2) << c.divisor;
            const auto l = mix::measureLoudness ({ x.data() }, x.size(), sr);
            EXPECT_NEAR (l.samplePeakDbfs, c.samplePeakDb, 0.05) << c.divisor;
        }
}

//==============================================================================
TEST (MixSpectrum, PinkIsFlatWhiteRisesThreeDbAnOctave)
{
    for (const double sr : { 48000.0, 44100.0, 96000.0 })
    {
        const auto pink = coloredNoise (sr > 50000.0 ? 20 : 19, 1.0, 1);
        const auto a = analyseStereo ({ pink, pink }, sr);
        EXPECT_NEAR (a.spectrum.tiltDbPerOct, 0.0, 0.3) << sr;
        EXPECT_NEAR (a.spectrum.tiltLowDbPerOct, 0.0, 0.5) << sr;
        EXPECT_NEAR (a.spectrum.tiltHighDbPerOct, 0.0, 0.5) << sr;
        // Every band from 40 Hz up holds the same power (within 1 dB of their mean)
        double sum = 0.0;
        int n = 0;
        for (std::size_t b = 0; b < a.thirdOctaves.size(); ++b)
            if (a.thirdOctaves[b].valid && a.thirdOctaves[b].centreHz > 38.0)
                sum += a.spectrum.levelDb[b], ++n;
        for (std::size_t b = 0; b < a.thirdOctaves.size(); ++b)
            if (a.thirdOctaves[b].valid && a.thirdOctaves[b].centreHz > 38.0)
                EXPECT_NEAR (a.spectrum.levelDb[b], sum / n, 1.0) << sr << " band " << a.thirdOctaves[b].name;
        // Steady noise barely moves per band
        EXPECT_LT (a.spectrum.dynamicsDb[17], 3.0) << sr;  // 1 kHz

        const auto white = coloredNoise (sr > 50000.0 ? 20 : 19, 0.0, 2);
        EXPECT_NEAR (analyseStereo ({ white, white }, sr).spectrum.tiltDbPerOct, 3.0, 0.3) << sr;
    }

    // A -20 dBFS sine reads -20 in its band (sine convention), its shape 0 dB
    Stereo s;
    appendSine (s, 48000.0, 5.0, -20.0);
    const auto a = analyseStereo (s, 48000.0);
    EXPECT_EQ (a.thirdOctaves[17].name, "1k");
    EXPECT_NEAR (a.spectrum.levelDb[17], -20.0, 0.3);
    EXPECT_NEAR (a.spectrum.relDb[17], 0.0, 0.3);
    EXPECT_EQ (a.thirdOctaves[17].tuba, "core");
    EXPECT_EQ (a.thirdOctaves[23].tuba, "transient");  // 4k
    EXPECT_EQ (a.thirdOctaves[29].tuba, "outside");    // 16k
    EXPECT_LT (a.texture.flatness, 0.01);
}

TEST (MixSpectrum, BandsAtEveryRate)
{
    // At 44.1 kHz the 20 kHz third-octave is mostly below Nyquist and counts; at 32 kHz the
    // 16 kHz one doesn't
    EXPECT_TRUE (mix::thirdOctaveBands (44100.0).back().valid);
    EXPECT_TRUE (mix::octaveBands (44100.0).back().valid);
    EXPECT_FALSE (mix::thirdOctaveBands (32000.0)[29].valid);
    EXPECT_TRUE (mix::thirdOctaveBands (32000.0)[28].valid);
    EXPECT_EQ (mix::thirdOctaveBands (48000.0).size(), 31u);
    EXPECT_EQ (mix::octaveBands (48000.0).size(), 10u);
}

//==============================================================================
TEST (MixStereo, MonoWideAndInvertedNoise)
{
    const double sr = 48000.0;
    const auto a = coloredNoise (19, 1.0, 3), b = coloredNoise (19, 1.0, 4);
    {
        const auto r = analyseStereo ({ a, a }, sr);
        EXPECT_NEAR (r.stereo.overall.width, 0.0, 0.01);
        EXPECT_NEAR (r.stereo.overall.correlation, 1.0, 0.01);
        EXPECT_NEAR (r.stereo.subMonoLossDb, 0.0, 0.05);
        EXPECT_EQ (r.stereo.channels, 2);
        EXPECT_TRUE (std::isnan (r.stereo.sideToMidDb));
    }
    {
        const auto r = analyseStereo ({ a, b }, sr);
        EXPECT_NEAR (r.stereo.overall.width, 0.5, 0.05);
        EXPECT_NEAR (r.stereo.overall.correlation, 0.0, 0.1);
        EXPECT_NEAR (r.stereo.subMonoLossDb, -3.0, 1.0);
        for (std::size_t k = 1; k < r.stereo.bands.size(); ++k)
            EXPECT_NEAR (r.stereo.bands[k].correlation, 0.0, 0.2) << k;
    }
    {
        auto inverted = a;
        for (auto& v : inverted)
            v = -v;
        const auto r = analyseStereo ({ a, inverted }, sr);
        EXPECT_NEAR (r.stereo.overall.width, 1.0, 0.01);
        EXPECT_NEAR (r.stereo.overall.correlation, -1.0, 0.01);
        EXPECT_LT (r.stereo.subMonoLossDb, -40.0);
        EXPECT_NEAR (r.stereo.sub.correlation, -1.0, 0.01);
    }
    {
        // A mono file: as two speakers play it (the human's choice), and flagged
        const auto r = analyseStereo ({ a }, sr);
        EXPECT_EQ (r.stereo.channels, 1);
        EXPECT_EQ (r.source.channels, 1);
        EXPECT_NEAR (r.stereo.overall.width, 0.0, 1.0e-6);
        EXPECT_NEAR (r.stereo.overall.correlation, 1.0, 1.0e-6);
        EXPECT_NEAR (r.loudness.integratedLufs, analyseStereo ({ a, a }, sr).loudness.integratedLufs, 1.0e-6);
    }
}

//==============================================================================
TEST (MixMotion, AmToneModulationInBeats)
{
    const double sr = 48000.0;
    struct Case
    {
        double bpm, beats;
        const char* note;
    };
    for (const auto& c : { Case { 120.0, 0.5, "1/8" }, Case { 140.0, 0.75, "1/8." }, Case { 137.0, 1.0, "1/4" }, Case { 90.0, 1.0 / 3.0, "1/8T" } })
    {
        // A 220 Hz tone whose level swings +-6 dB (12 dB peak to peak) at the subdivision's rate
        const double rate = c.bpm / 60.0 / c.beats;
        std::vector<float> x (static_cast<std::size_t> (20.0 * sr));
        for (std::size_t i = 0; i < x.size(); ++i)
        {
            const double t = static_cast<double> (i) / sr;
            const double db = -20.0 + 6.0 * std::sin (2.0 * pi * rate * t);
            x[i] = static_cast<float> (std::pow (10.0, db / 20.0) * std::sin (2.0 * pi * 220.0 * t));
        }
        const auto a = analyseStereo ({ x, x }, sr, c.bpm);
        ASSERT_FALSE (a.motion.broadband.peaks.empty()) << c.note;
        const auto& p = a.motion.broadband.peaks.front();
        EXPECT_NEAR (p.hz, rate, 0.02 * rate) << c.note;
        EXPECT_NEAR (p.beats, c.beats, 0.02 * c.beats) << c.note;
        EXPECT_EQ (p.note, c.note);
        EXPECT_NEAR (p.depthDb, 12.0, 1.5) << c.note;
        EXPECT_NEAR (a.motion.broadband.depthAtDb.at (c.note), 12.0, 1.5) << c.note;
        EXPECT_LT (a.motion.broadband.depthAtDb.at ("1/2"), 1.0) << c.note;
        // The band holding the tone moves the same; a silent band doesn't report peaks
        EXPECT_NEAR (a.motion.bands[3].depthAtDb.at (c.note), 12.0, 1.5) << c.note;  // 250 Hz octave
        EXPECT_EQ (a.tempo.source, "given");
    }
}

TEST (MixMotion, ClickTrackTempoAndTransients)
{
    for (const double sr : { 48000.0, 44100.0 })
    {
        // Noise clicks (10 ms, decaying) on every beat at 137 BPM, accented on the bar, for 30 s
        const double bpm = 137.0;
        std::vector<float> x (static_cast<std::size_t> (30.0 * sr), 0.0f);
        std::mt19937 rng (5);
        std::uniform_real_distribution<float> u (-1.0f, 1.0f);
        int clicks = 0;
        for (int beat = 0;; ++beat)
        {
            const auto start = static_cast<std::size_t> (beat * 60.0 / bpm * sr);
            if (start + static_cast<std::size_t> (0.05 * sr) >= x.size())
                break;
            const double amp = beat % 4 == 0 ? 0.5 : 0.25;
            for (std::size_t i = 0; i < static_cast<std::size_t> (0.05 * sr); ++i)
                x[start + i] = static_cast<float> (amp * std::exp (-static_cast<double> (i) / (0.01 * sr))) * u (rng);
            ++clicks;
        }
        const auto a = analyseStereo ({ x, x }, sr);
        EXPECT_EQ (a.tempo.source, "detected");
        EXPECT_NEAR (a.tempo.bpm, bpm, 0.5) << sr;
        EXPECT_GT (a.tempo.confidence, 0.5) << sr;
        EXPECT_NEAR (a.motion.transients, clicks, 1) << sr;
        EXPECT_NEAR (a.motion.transientsPerBeat, 1.0, 0.05) << sr;
    }
}

//==============================================================================
TEST (MixTexture, DecayOfKnownTime)
{
    const double sr = 48000.0;
    // Four held notes (a 55 Hz tone with harmonics, 1 s), each followed by an exponential tail
    // of RT60 1.5 s on the wet side only; 5 s apart
    const double rt60 = 1.5;
    const std::size_t total = static_cast<std::size_t> (20.0 * sr);
    std::vector<float> dry (total, 0.0f), wet (total, 0.0f);
    for (int note = 0; note < 4; ++note)
    {
        const auto start = static_cast<std::size_t> ((0.5 + 5.0 * note) * sr);
        const auto held = static_cast<std::size_t> (1.0 * sr);
        for (std::size_t i = 0; i < static_cast<std::size_t> (4.5 * sr) && start + i < total; ++i)
        {
            const double t = static_cast<double> (i) / sr;
            double tone = 0.0;
            for (int h = 1; h <= 6; ++h)
                tone += std::sin (2.0 * pi * 55.0 * h * t) / h;
            tone *= 0.15 * std::min (1.0, t / 0.02);  // a 20 ms attack
            const double after = std::max (0.0, t - 1.0);
            const double tail = std::pow (10.0, -3.0 * after / rt60);  // -60 dB in rt60
            wet[start + i] = static_cast<float> (tone * tail);
            if (i < held)
                dry[start + i] = static_cast<float> (tone);
        }
    }
    {
        const auto a = analyseStereo ({ wet, wet }, sr, 120.0, dry);
        EXPECT_EQ (a.texture.decay.method, "note_ends");
        EXPECT_GE (a.texture.decay.count, 3);
        EXPECT_NEAR (a.texture.decay.rt60Seconds, rt60, 0.1 * rt60);
        EXPECT_NEAR (a.texture.decay.tail300msDb, -60.0 * 0.3 / rt60, 2.0);
        EXPECT_EQ (a.source.pitchSource, "dry");
        EXPECT_NEAR (a.texture.medianF0Hz, 55.0, 1.0);
        EXPECT_LT (a.texture.subOctaveDb, -30.0);  // no energy at 27.5 Hz
    }
    {
        const auto a = analyseStereo ({ wet, wet }, sr, 120.0);
        EXPECT_EQ (a.texture.decay.method, "envelope");
        EXPECT_GE (a.texture.decay.count, 3);
        EXPECT_NEAR (a.texture.decay.rt60Seconds, rt60, 0.1 * rt60);
    }
    {
        // Dry alone: the notes stop (an RT far shorter), and an added sub-octave shows
        auto withSub = dry;
        for (std::size_t i = 0; i < total; ++i)
            if (dry[i] != 0.0f)
                withSub[i] += static_cast<float> (0.1 * std::sin (2.0 * pi * 27.5 * static_cast<double> (i) / sr));
        const auto a = analyseStereo ({ withSub, withSub }, sr, 120.0, dry);
        EXPECT_LT (a.texture.decay.tail300msDb, -40.0);
        EXPECT_GT (a.texture.subOctaveDb, -10.0);
    }
}

//==============================================================================
TEST (MixFiles, JsonAndPicturesAreWritten)
{
    const double sr = 48000.0;
    const auto pink = coloredNoise (18, 1.0, 6);
    auto a = analyseStereo ({ pink, coloredNoise (18, 1.0, 7) }, sr, 120.0);
    a.source.label = "pink";

    const auto dir = yup::File::createTempFile ("mixanalysis");
    dir.createDirectory();
    const auto json = dir.getChildFile ("pink.json").getFullPathName().toStdString();
    std::string error;
    ASSERT_TRUE (mix::writeAnalysis (a, json, nullptr, error)) << error;
    EXPECT_EQ (a.pictures.spectrumPng, "pink.spectrum.png");

    // The JSON parses, carries the schema and every section, and nulls what doesn't exist
    yup::var doc;
    ASSERT_TRUE (yup::JSON::parse (yup::File (yup::String (json)).loadFileAsString(), doc).wasOk());
    EXPECT_EQ (doc["schema"].toString(), "tubarig-mix-analysis");
    EXPECT_EQ (static_cast<int> (doc["version"]), mix::schemaVersion);
    for (const char* section : { "source", "tempo", "bands", "loudness", "spectrum", "stereo", "texture", "motion", "pictures" })
        EXPECT_TRUE (doc.hasProperty (section)) << section;
    EXPECT_EQ (doc["spectrum"]["level_db"].size(), 31);
    EXPECT_EQ (doc["bands"]["octave"].size(), 10);
    EXPECT_TRUE (doc["texture"]["median_f0_hz"].isVoid());  // noise has no pitch: null
    EXPECT_NEAR (static_cast<double> (doc["loudness"]["integrated_lufs"]), a.loudness.integratedLufs, 0.01);
    EXPECT_EQ (doc["pictures"]["envelopes"].toString(), "pink.envelopes.png");

    // An overlay reads the other analysis back
    const auto other = mix::readSpectrum (json, error);
    ASSERT_TRUE (other.has_value()) << error;
    EXPECT_EQ (other->label, "pink");
    EXPECT_NEAR (other->levelDb[17], a.spectrum.levelDb[17], 0.06);
    EXPECT_TRUE (mix::writeAnalysis (a, dir.getChildFile ("again.json").getFullPathName().toStdString(), &*other, error)) << error;

    // Each PNG: the signature, 1200 x 600 RGB, and rows that inflate to the right size
    for (const char* name : { "pink.spectrogram.png", "pink.spectrum.png", "pink.envelopes.png", "again.spectrum.png" })
    {
        yup::MemoryBlock data;
        ASSERT_TRUE (dir.getChildFile (name).loadFileAsData (data)) << name;
        const auto* p = static_cast<const std::uint8_t*> (data.getData());
        ASSERT_GT (data.getSize(), 64u);
        EXPECT_EQ (p[1], 'P');
        EXPECT_EQ (std::string (reinterpret_cast<const char*> (p + 12), 4), "IHDR");
        const auto be = [p] (std::size_t at) { return (std::uint32_t (p[at]) << 24) | (std::uint32_t (p[at + 1]) << 16) | (std::uint32_t (p[at + 2]) << 8) | p[at + 3]; };
        EXPECT_EQ (be (16), static_cast<std::uint32_t> (mix::pictureWidth));
        EXPECT_EQ (be (20), static_cast<std::uint32_t> (mix::pictureHeight));
        const auto idatLength = be (33);
        EXPECT_EQ (std::string (reinterpret_cast<const char*> (p + 37), 4), "IDAT");
        yup::MemoryInputStream compressed (p + 41, idatLength, false);
        yup::GZIPDecompressorInputStream inflate (compressed);
        yup::MemoryBlock rows;
        inflate.readIntoMemoryBlock (rows);
        EXPECT_EQ (rows.getSize(), static_cast<std::size_t> (mix::pictureHeight * (1 + 3 * mix::pictureWidth))) << name;
    }
    dir.deleteRecursively();
}
