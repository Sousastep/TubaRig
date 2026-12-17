// SPDX-License-Identifier: GPL-2.0-or-later
#include "Analyse.h"

#include "RenderRig.h"
#include "engine/analysis/mix/MixFiles.h"
#include "engine/capture/TakeFeed.h"
#include "engine/capture/TakeReplay.h"

#include <yup_core/yup_core.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <map>

using namespace tubarig;

namespace
{
std::string fullPath (const std::string& relative)
{
    return yup::File::getCurrentWorkingDirectory().getChildFile (yup::String (relative)).getFullPathName().toStdString();
}

std::string nameOf (const std::string& path)
{
    return yup::File (yup::String (path)).getFileNameWithoutExtension().toStdString();
}

std::string dbOrDash (double v, const char* unit)
{
    if (! std::isfinite (v))
        return "-";
    char buffer[48];
    std::snprintf (buffer, sizeof (buffer), "%.1f%s", v, unit);
    return buffer;
}

void printSummary (const mix::Analysis& a)
{
    const auto& l = a.loudness;
    std::printf ("  %.2f s at %.0f Hz, %s%s\n", a.source.seconds, a.source.sampleRate, a.source.channels == 1 ? "mono" : "stereo",
                 std::isfinite (a.tempo.bpm) ? (", " + dbOrDash (a.tempo.bpm, " BPM") + " (" + a.tempo.source + ")").c_str() : "");
    std::printf ("  loudness  I %s  ST max %s  LRA %s  TP %s  PLR %s  crest %s\n", dbOrDash (l.integratedLufs, " LUFS").c_str(),
                 dbOrDash (l.shortTermMaxLufs, "").c_str(), dbOrDash (l.rangeLu, " LU").c_str(), dbOrDash (l.truePeakDbtp, " dBTP").c_str(),
                 dbOrDash (l.plrDb, " dB").c_str(), dbOrDash (l.crestDb, " dB").c_str());
    std::printf ("  spectrum  tilt %s/oct (low %s, high %s)\n", dbOrDash (a.spectrum.tiltDbPerOct, " dB").c_str(),
                 dbOrDash (a.spectrum.tiltLowDbPerOct, "").c_str(), dbOrDash (a.spectrum.tiltHighDbPerOct, "").c_str());
    std::printf ("  stereo    width %.2f  correlation %.2f  sub < 120 Hz: correlation %.2f, mono loss %s\n", a.stereo.overall.width,
                 a.stereo.overall.correlation, a.stereo.sub.correlation, dbOrDash (a.stereo.subMonoLossDb, " dB").c_str());
    const auto& t = a.texture;
    std::printf ("  texture   flatness %.3f  peaks/oct %.1f  f0 %s  sub-octave %s  upper harmonics %s  decay (%s, %d) RT60 %s, at 300 ms %s\n",
                 t.flatness, t.peaksPerOctave, dbOrDash (t.medianF0Hz, " Hz").c_str(), dbOrDash (t.subOctaveDb, " dB").c_str(),
                 dbOrDash (t.upperHarmonicsDb, " dB").c_str(), t.decay.method.c_str(), t.decay.count, dbOrDash (t.decay.rt60Seconds, " s").c_str(),
                 dbOrDash (t.decay.tail300msDb, " dB").c_str());
    std::printf ("  motion    transients %d (%s/s)", a.motion.transients, dbOrDash (a.motion.transientsPerSecond, "").c_str());
    for (const auto& p : a.motion.broadband.peaks)
        std::printf ("  %.2f Hz %s %.1f dB", p.hz, p.note.empty() ? "" : ("= " + p.note).c_str(), p.depthDb);
    std::printf ("\n");
}
} // namespace

namespace
{
/** The whole output, float32, interleaved in chunks. */
bool keepWav (const std::vector<std::vector<float>>& channels, double sampleRate, const std::string& path)
{
    yup::File (yup::String (path)).deleteFile();
    capture::WavWriter writer;
    if (channels.empty() || ! writer.open (path, static_cast<int> (channels.size()), sampleRate))
        return false;
    const std::size_t frames = channels.front().size(), chunk = 16384;
    std::vector<float> buffer;
    for (std::size_t start = 0; start < frames; start += chunk)
    {
        const auto end = std::min (frames, start + chunk);
        buffer.clear();
        for (auto i = start; i < end; ++i)
            for (const auto& c : channels)
                buffer.push_back (c[i]);
        if (! writer.write (buffer.data(), buffer.size() * sizeof (float)))
            return false;
    }
    writer.close();
    return true;
}
} // namespace

int analyseAndWrite (mix::Input input, const std::string& jsonPath, const std::string& overlayPath, mix::Analysis* result)
{
    std::optional<mix::SpectrumSummary> overlay;
    if (! overlayPath.empty())
    {
        std::string error;
        overlay = mix::readSpectrum (fullPath (overlayPath), error);
        if (! overlay)
        {
            std::fprintf (stderr, "tubarig-render: %s\n", error.c_str());
            return 1;
        }
    }
    const auto started = std::chrono::steady_clock::now();
    auto analysis = mix::analyse (input);
    const double took = std::chrono::duration<double> (std::chrono::steady_clock::now() - started).count();
    std::string error;
    if (! mix::writeAnalysis (analysis, fullPath (jsonPath), overlay ? &*overlay : nullptr, error))
    {
        std::fprintf (stderr, "tubarig-render: %s\n", error.c_str());
        return 1;
    }
    std::printf ("analysed %s -> %s (%.1f s, %.0fx real time)\n", analysis.source.label.c_str(), jsonPath.c_str(), took,
                 took > 0.0 ? analysis.source.seconds / took : 0.0);
    printSummary (analysis);
    if (result != nullptr)
        *result = std::move (analysis);
    return 0;
}

int runAnalyse (const AnalyseArgs& args)
{
    mix::Input input;
    input.source.firstChannel = 2 * (args.pair - 1);
    if (args.pair < 1)
        return 2;

    if (! args.takePath.empty())
    {
        const auto folder = fullPath (args.takePath);
        const bool replay = args.render || ! args.rigPath.empty() || ! args.bindingsPath.empty();
        std::string error;
        const auto take = capture::loadTake (folder, error, ! replay);
        if (take == nullptr)
        {
            std::fprintf (stderr, "tubarig-render: %s\n", error.c_str());
            return 1;
        }
        std::vector<std::vector<float>> heard;
        if (replay)
        {
            capture::ReplayOptions options;
            const auto cwd = yup::File::getCurrentWorkingDirectory();
            if (! args.rigPath.empty())
                options.rigJson = cwd.getChildFile (yup::String (args.rigPath)).loadFileAsString().toStdString();
            if (! args.bindingsPath.empty())
                options.bindingsJson = cwd.getChildFile (yup::String (args.bindingsPath)).loadFileAsString().toStdString();
            options.presetDirectory = ! args.presets.empty() ? fullPath (args.presets)
                                                              : yup::File::getSpecialLocation (yup::File::userApplicationDataDirectory)
                                                                    .getChildFile ("Application Support/TubaRig/presets").getFullPathName().toStdString();
            options.keepOutput = true;
            auto result = capture::replayTake (folder, options);
            if (! result.error.empty())
            {
                std::fprintf (stderr, "tubarig-render: %s\n", result.error.c_str());
                return 1;
            }
            std::printf ("%s: %s\n", args.takePath.c_str(), capture::describeReplay (result).c_str());
            heard = std::move (result.heard);
            if (! args.keepPath.empty() && ! keepWav (heard, result.sampleRate, fullPath (args.keepPath)))
            {
                std::fprintf (stderr, "tubarig-render: can't write %s\n", args.keepPath.c_str());
                return 1;
            }
        }
        else
        {
            if (! take->heard)
            {
                std::fprintf (stderr, "tubarig-render: %s has no heard.wav; add --render to replay it\n", args.takePath.c_str());
                return 1;
            }
            heard = take->heard->channels;
        }
        const double sr = take->control.sampleRate;
        if (input.source.firstChannel >= static_cast<int> (heard.size()))
        {
            std::fprintf (stderr, "tubarig-render: the take has %zu heard channels\n", heard.size());
            return 1;
        }
        auto region = mix::cutRegion (heard, sr, args.from, args.to, input.source.firstChannel);
        input.sampleRate = sr;
        input.channels = std::move (region.channels);
        if (! take->dry.channels.empty())
        {
            auto dry = mix::cutRegion (take->dry.channels, take->dry.sampleRate, args.from, args.to, 0);
            input.dry = std::move (dry.channels.front());
            input.drySource = "dry";
        }
        input.bpm = args.bpm > 0.0 ? args.bpm : take->info.bpm;
        input.bpmSource = args.bpm > 0.0 ? "given" : "take";
        input.beatsPerBar = take->info.beatsPerBar;
        input.source.kind = replay ? "render" : "take";
        input.source.path = folder;
        input.source.label = args.label.empty() ? yup::File (yup::String (folder)).getFileName().toStdString() : args.label;
        input.source.fromSeconds = region.fromSeconds;
        input.source.toSeconds = region.toSeconds;
        input.source.fileChannels = region.fileChannels;
    }
    else
    {
        std::string error;
        auto region = mix::readAudioRegion (fullPath (args.inPath), args.from, args.to, input.source.firstChannel, error);
        if (! region)
        {
            std::fprintf (stderr, "tubarig-render: %s\n", error.c_str());
            return 1;
        }
        input.sampleRate = region->sampleRate;
        input.channels = std::move (region->channels);
        input.bpm = args.bpm;
        input.bpmSource = "given";
        input.source.kind = "file";
        input.source.path = fullPath (args.inPath);
        input.source.label = args.label.empty() ? nameOf (args.inPath) : args.label;
        input.source.fromSeconds = region->fromSeconds;
        input.source.toSeconds = region->toSeconds;
        input.source.fileChannels = region->fileChannels;
    }
    return analyseAndWrite (std::move (input), args.jsonPath, args.overlayPath);
}

int runAnalyseFixtures (const std::string& outDir)
{
    // Per rig, what `just rtsan` renders it with (bindings, input, tail, tempo); others the
    // F major scale, a 2 s tail at 137 BPM
    struct Special
    {
        const char* bindings = "";
        const char* input = "tests/fixtures/tuba_fmaj_scale_2oct.wav";
        double tail = 2.0;
    };
    const std::map<std::string, Special> special {
        { "gain_chain", { "", "tests/fixtures/tuba_low_chromatic.wav", 2.0 } },
        { "pitch_tracker", { "", "tests/fixtures/tuba_low_chromatic.wav", 2.0 } },
        { "echoes", { "", "tests/fixtures/tuba_fmaj_scale_2oct.wav", 4.0 } },
        { "reverbs", { "", "tests/fixtures/tuba_fmaj_scale_2oct.wav", 6.0 } },
        { "stutter", { "tests/fixtures/bindings/stutter_bars.tubabind.json" } },
        { "looper", { "", "tests/fixtures/tuba_fmaj_scale_2oct.wav", 4.0 } },
        { "drum_sampler", { "tests/fixtures/bindings/drum_beats.tubabind.json" } },
        { "looper_overdub", { "tests/fixtures/bindings/looper_bars.tubabind.json", "tests/fixtures/tuba_fmaj_scale_2oct.wav", 4.0 } },
        { "risset_drop", { "tests/fixtures/bindings/risset_bars.tubabind.json", "tests/fixtures/tuba_fmaj_scale_2oct.wav", 4.0 } },
        { "full_chain", { "", "tests/fixtures/tuba_fmaj_scale_2oct.wav", 4.0 } },
    };

    const auto dir = yup::File::getCurrentWorkingDirectory().getChildFile ("tests/fixtures/rigs");
    auto rigs = dir.findChildFiles (yup::File::findFiles, false, "*.tubarig.json");
    rigs.sort();
    if (rigs.isEmpty())
    {
        std::fprintf (stderr, "tubarig-render: no rigs in tests/fixtures/rigs (run from the repository root)\n");
        return 1;
    }
    int failures = 0;
    for (const auto& rig : rigs)
    {
        const auto name = rig.getFileName().upToFirstOccurrenceOf (".", false, false).toStdString();
        const auto it = special.find (name);
        const Special s = it != special.end() ? it->second : Special {};
        RenderSettings settings;
        settings.rigPath = "tests/fixtures/rigs/" + rig.getFileName().toStdString();
        settings.bindingsPath = s.bindings;
        settings.inPath = s.input;
        settings.tailSeconds = s.tail;
        settings.bpm = 137.0;
        auto result = renderRig (settings);
        if (! result.error.empty())
        {
            std::fprintf (stderr, "%s: %s\n", name.c_str(), result.error.c_str());
            ++failures;
            continue;
        }
        mix::Input input;
        input.sampleRate = result.sampleRate;
        input.channels = { result.out[0], result.out[1] };
        input.dry = result.in[0];
        input.drySource = "input";
        input.bpm = settings.bpm;
        input.source.kind = "render";
        input.source.path = settings.rigPath;
        input.source.label = name;
        input.source.toSeconds = static_cast<double> (result.out[0].size()) / result.sampleRate;
        input.source.fileChannels = static_cast<int> (result.out.size());
        mix::Analysis analysis;
        if (analyseAndWrite (std::move (input), outDir + "/" + name + ".json", "", &analysis) != 0)
            ++failures;
        else if (! std::isfinite (analysis.loudness.integratedLufs) || ! std::isfinite (analysis.spectrum.tiltDbPerOct)
                 || ! std::isfinite (analysis.stereo.overall.correlation) || ! std::isfinite (analysis.texture.flatness))
        {
            std::fprintf (stderr, "%s: the analysis is missing basic measurements\n", name.c_str());
            ++failures;
        }
    }
    std::printf ("analyse-fixtures: %d rigs, %d failed: %s\n", rigs.size(), failures, failures == 0 ? "PASS" : "FAIL");
    return failures == 0 ? 0 : 1;
}
