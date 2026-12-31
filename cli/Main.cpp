// SPDX-License-Identifier: GPL-2.0-or-later
// tubarig-render: renders a Rig (.tubarig.json) over a WAV, offline, through the same
// Engine the app runs live. Prints each block's meters. The rig's plugins play too, on the Mac
// (OfflinePlugins.h).
//
//   tubarig-render --rig RIG.tubarig.json --in IN.wav --out OUT.wav [--block 64] [--tail 2] [--bpm 120]
//                  [--bindings B.tubabind.json]   (ticked every block; no gamepad: an idle pad)
//   tubarig-render --swap-test [--block 64]     (run from the repository root; SwapTest.cpp)
//   tubarig-render --drift-test                 (tempo clock drift; DriftTest.cpp)
//   tubarig-render --take DIR [--rig R --bindings B] [--from s --to s] [--out OUT.wav] [--presets DIR]
//                  (offline replay of a take, PLAN_CAPTURE 12b: renders it and says whether it
//                  nulls against what was heard; exit 0 = nulls, 3 = differs, 1 = error)
//                  (--performance P.tubaperf.json instead of --rig and --bindings)
//                  (--blocks OUT.json: every block's levels and gain reduction over the region,
//                  whichever rig it is: then exit 0 = measured)
//   tubarig-render --export-player FOLDER --rig R [--bindings B] [--visuals V] [--name NAME] [--bpm BPM]
//                  (the app's "Export for player", from files; PLAN_PI 13d)
//   tubarig-render --replay-test                (record and replay scripted takes; ReplayTest.cpp)
//   tubarig-render --analyse A.json (--in REF.wav|.aiff | --take DIR [--render]) [--from s --to s]
//                  [--tempo BPM] [--pair N] [--overlay OTHER.json] [--label NAME]
//                  (mix analysis, PLAN_CAPTURE 12d: JSON plus spectrogram, spectrum and envelope
//                  PNGs beside it; a render adds --analyse A.json to the --rig form)
//   tubarig-render --analyse-fixtures DIR       (every fixture rig rendered and analysed)
//   tubarig-render --bench (--take DIR [--rig R --bindings B] | --rig R [--bindings B] --in IN.wav |
//                  --performance P.tubaperf.json --in IN.wav) [--block 64] [--seconds 60] [--realtime]
//                  [--bpm BPM] [--swap ID,ID]  (callback times against the deadline, PLAN_PI 13a; Bench.h)
//   tubarig-render --describe-blocks OUT.json   (every block's ports, settings and help, for the manual)

#include "Analyse.h"
#include "Bench.h"
#include "DescribeBlocks.h"
#include "DriftTest.h"
#include "OfflinePlugins.h"
#include "RenderRig.h"
#include "ReplayTest.h"
#include "engine/capture/TakeReplay.h"
#include "SwapTest.h"
#include "engine/graph/Engine.h"
#include "engine/presets/PlayerExport.h"
#if TUBARIG_RUNS_SCRIPTS
 #include "scripting/YdspHost.h"
#endif

#include <yup_audio_formats/yup_audio_formats.h>

#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

namespace
{
const char* argValue (int argc, char* argv[], const char* name, const char* fallback = nullptr)
{
    for (int i = 1; i + 1 < argc; ++i)
        if (std::strcmp (argv[i], name) == 0)
            return argv[i + 1];
    return fallback;
}

bool hasFlag (int argc, char* argv[], const char* name)
{
    for (int i = 1; i < argc; ++i)
        if (std::strcmp (argv[i], name) == 0)
            return true;
    return false;
}

int usage()
{
    std::fprintf (stderr, "usage: tubarig-render --rig RIG.tubarig.json --in IN.wav --out OUT.wav [--block 64] [--tail 2] [--bpm 120] [--bindings B.tubabind.json]\n"
                          "       tubarig-render --swap-test [--block 64]\n"
                          "       tubarig-render --edit-test [--block 64]\n"
                          "       tubarig-render --drift-test\n"
                          "       tubarig-render --describe-blocks OUT.json\n"
                          "       tubarig-render --take DIR [--rig R.tubarig.json] [--bindings B.tubabind.json] [--from s] [--to s] [--out OUT.wav] [--sends OUT.csv] [--visuals V.tubavfx.json] [--bell OUT.csv] [--blocks OUT.json] [--presets DIR]\n"
                          "       tubarig-render --export-player FOLDER --rig R.tubarig.json [--bindings B.tubabind.json] [--visuals V.tubavfx.json] [--name NAME] [--bpm BPM]\n"
                          "       tubarig-render --replay-test\n"
                          "       tubarig-render --analyse A.json (--in REF.wav|.aiff | --take DIR [--render] [--rig R] [--bindings B]) [--from s] [--to s] [--tempo BPM] [--pair N] [--overlay OTHER.json] [--label NAME]\n"
                          "       tubarig-render --rig RIG --in IN.wav --out OUT.wav ... --analyse A.json [--overlay OTHER.json]\n"
                          "       tubarig-render --analyse-fixtures DIR\n"
                          "       tubarig-render --bench (--take DIR [--rig R] [--bindings B] | --rig R [--bindings B] --in IN.wav | --performance P.tubaperf.json --in IN.wav) [--block 64] [--seconds 60] [--realtime] [--bpm BPM] [--swap ID,ID]\n"
                          "       tubarig-render --version\n");
    return 2;
}

double toDb (float v)
{
    return v > 1.0e-6f ? 20.0 * std::log10 (static_cast<double> (v)) : -120.0;
}

/** --take: offline replay (PLAN_CAPTURE §3). A region is still rendered from the take's start
    (state is never approximated); only the region is written. */
int renderTake (const char* take, const char* performancePath, const char* rigPath, const char* bindingsPath, const char* outPath, const char* sendsPath, const char* visualsPath, const char* bellPath, const char* blocksPath, const char* presets, double from, double to)
{
    const auto cwd = yup::File::getCurrentWorkingDirectory();
    tubarig::capture::ReplayOptions options;
    if (performancePath != nullptr)
    {
        tubarig::Performance p;
        if (const auto r = tubarig::Performance::loadFromFile (cwd.getChildFile (performancePath), p); r.failed())
        {
            std::fprintf (stderr, "tubarig-render: %s\n", r.getErrorMessage().toRawUTF8());
            return 1;
        }
        options.rigJson = p.rig.toJsonString().toStdString();
        options.bindingsJson = p.bindings.toJsonString().toStdString();
        if (bellPath != nullptr)
            options.visualsJson = p.visuals.toJsonString().toStdString();
    }
    if (visualsPath != nullptr)
        options.visualsJson = cwd.getChildFile (visualsPath).loadFileAsString().toStdString();
    if (rigPath != nullptr)
        options.rigJson = cwd.getChildFile (rigPath).loadFileAsString().toStdString();
    if (bindingsPath != nullptr)
        options.bindingsJson = cwd.getChildFile (bindingsPath).loadFileAsString().toStdString();
    options.presetDirectory = presets != nullptr ? cwd.getChildFile (presets).getFullPathName().toStdString()
                                                 : yup::File::getSpecialLocation (yup::File::userApplicationDataDirectory)
                                                       .getChildFile ("Application Support/TubaRig/presets").getFullPathName().toStdString();
    options.keepOutput = blocksPath == nullptr || outPath != nullptr;
    options.measureBlocks = blocksPath != nullptr;
    options.measureFrom = std::max (0.0, from);
    options.measureTo = to;
    options.keepSends = sendsPath != nullptr;
    options.verbose = std::getenv ("TUBARIG_REPLAY_VERBOSE") != nullptr;
    const auto folder = cwd.getChildFile (take).getFullPathName().toStdString();
    const auto result = tubarig::capture::replayTake (folder, options);
    std::printf ("%s: %s\n", take, tubarig::capture::describeReplay (result).c_str());
    if (! result.error.empty())
        return 1;

    if (sendsPath != nullptr)
    {
        // What the VFX Sends sent, once per callback
        std::string csv = "seconds,node,value\n";
        for (const auto& s : result.sends)
        {
            char line[160];
            std::snprintf (line, sizeof (line), "%.6f,%s,%.6f\n", s.seconds, s.node.c_str(), static_cast<double> (s.value));
            csv += line;
        }
        if (! cwd.getChildFile (sendsPath).replaceWithText (yup::String (csv)))
        {
            std::fprintf (stderr, "tubarig-render: can't write %s\n", sendsPath);
            return 1;
        }
    }

    if (blocksPath != nullptr)
    {
        // Every block's meters over the region
        const double end = static_cast<double> (result.samples) / result.sampleRate;
        auto doc = tubarig::capture::toVar (result.blocks);
        auto* o = doc.getDynamicObject();
        o->setProperty ("from_s", options.measureFrom);
        o->setProperty ("to_s", to < 0.0 ? end : std::min (to, end));
        o->setProperty ("same_as_recorded", result.nulls);
        yup::Array<yup::var> notes;
        for (const auto& w : result.warnings)
            notes.add (yup::String (w));
        o->setProperty ("notes", notes);
        if (result.blocks.empty())
        {
            std::fprintf (stderr, "tubarig-render: nothing to measure from %.2f s (the take is %.2f s long)\n", options.measureFrom, end);
            return 1;
        }
        if (! cwd.getChildFile (blocksPath).replaceWithText (yup::JSON::toString (doc)))
        {
            std::fprintf (stderr, "tubarig-render: can't write %s\n", blocksPath);
            return 1;
        }
        std::printf ("  measured %zu blocks -> %s\n", result.blocks.size(), blocksPath);
    }

    if (bellPath != nullptr)
    {
        // The LED bell's frames, one per line, in the order of VFXParams
        std::string csv = "seconds,on,brightness,radius,division_hi,division_lo,width,curve,rotation,fade_in,fade_out,peak,pattern,gradient,mask,hue,hue_span,volume,volume_swing,saturation,rotation_lo,gradient_lo\n";
        for (const auto& f : result.frames)
        {
            char start[48];
            std::snprintf (start, sizeof (start), "%.6f,%d", f.seconds, f.bell.on ? 1 : 0);
            csv += start;
            for (const auto b : f.bell.bytes)
                csv += "," + std::to_string (b);
            csv += "\n";
        }
        if (! cwd.getChildFile (bellPath).replaceWithText (yup::String (csv)))
        {
            std::fprintf (stderr, "tubarig-render: can't write %s\n", bellPath);
            return 1;
        }
    }

    if (outPath != nullptr)
    {
        const auto total = result.heard.empty() ? std::size_t (0) : result.heard.front().size();
        const auto first = std::min (total, static_cast<std::size_t> (std::max (0.0, from) * result.sampleRate));
        const auto last = to < 0.0 ? total : std::clamp (static_cast<std::size_t> (to * result.sampleRate), first, total);
        // float32, as the take's own WAVs: a null against heard.wav stays exact
        const auto outFile = cwd.getChildFile (outPath);
        outFile.deleteFile();
        tubarig::capture::WavWriter writer;
        if (! writer.open (outFile.getFullPathName().toStdString(), static_cast<int> (result.heard.size()), result.sampleRate))
        {
            std::fprintf (stderr, "tubarig-render: can't write %s\n", outPath);
            return 1;
        }
        std::vector<float> frames;
        frames.reserve ((last - first) * result.heard.size());
        for (auto i = first; i < last; ++i)
            for (const auto& channel : result.heard)
                frames.push_back (channel[i]);
        writer.write (frames.data(), frames.size() * sizeof (float));
        writer.close();
        std::printf ("  wrote %s: %.2f s from %.2f s\n", outPath, static_cast<double> (last - first) / result.sampleRate, static_cast<double> (first) / result.sampleRate);
    }
    return result.nulls || blocksPath != nullptr ? 0 : 3;  // --blocks measures other rigs too
}

/** --export-player: the app's "Export for player" from files. */
int exportPlayer (const char* parent, const char* rigPath, const char* bindingsPath, const char* visualsPath, const char* name, double bpm)
{
    if (rigPath == nullptr)
        return usage();
    const auto cwd = yup::File::getCurrentWorkingDirectory();
    tubarig::Performance p;
    p.name = yup::String::fromUTF8 (name);
    p.tempo.bpm = bpm;
    auto r = tubarig::RigModel::loadFromFile (cwd.getChildFile (rigPath), p.rig);
    if (r.wasOk() && bindingsPath != nullptr)
        r = tubarig::BindingModel::loadFromFile (cwd.getChildFile (bindingsPath), p.bindings);
    if (r.wasOk() && visualsPath != nullptr)
        r = tubarig::VisualModel::loadFromFile (cwd.getChildFile (visualsPath), p.visuals);
    tubarig::playerexport::Report report;
    if (r.wasOk())
        r = tubarig::playerexport::write (p, yup::File::getSpecialLocation (yup::File::userApplicationDataDirectory).getChildFile ("Application Support/TubaRig/presets"),
                                          cwd.getChildFile (parent), yup::Time::getCurrentTime(), report);
    if (r.failed())
    {
        std::fprintf (stderr, "tubarig-render: %s\n", r.getErrorMessage().toRawUTF8());
        return 1;
    }
    std::printf ("%s: %d samples\n", report.folder.getFullPathName().toRawUTF8(), report.samples);
    for (const auto& m : report.missing)
        std::printf ("  missing: %s\n", m.c_str());
    return report.missing.empty() ? 0 : 3;
}

int run (int argc, char* argv[])
{
    if (hasFlag (argc, argv, "--version"))
    {
        std::printf ("tubarig-render 0.1.0\n");
        return 0;
    }

    if (const char* parent = argValue (argc, argv, "--export-player"))
        return exportPlayer (parent, argValue (argc, argv, "--rig"), argValue (argc, argv, "--bindings"), argValue (argc, argv, "--visuals"), argValue (argc, argv, "--name", "Rig"),
                             std::atof (argValue (argc, argv, "--bpm", "120")));

    if (const char* path = argValue (argc, argv, "--describe-blocks"))
        return runDescribeBlocks (path);

    if (hasFlag (argc, argv, "--bench"))
    {
        BenchSettings bench;
        bench.takePath = argValue (argc, argv, "--take", "");
        bench.rigPath = argValue (argc, argv, "--rig", "");
        bench.bindingsPath = argValue (argc, argv, "--bindings", "");
        bench.performancePath = argValue (argc, argv, "--performance", "");
        bench.inPath = argValue (argc, argv, "--in", "");
        bench.block = std::atoi (argValue (argc, argv, "--block", "64"));
        bench.seconds = std::atof (argValue (argc, argv, "--seconds", "60"));
        bench.bpm = std::atof (argValue (argc, argv, "--bpm", "0"));
        bench.swapNodes = argValue (argc, argv, "--swap", "");
        bench.realtime = hasFlag (argc, argv, "--realtime");
        const bool hasRig = ! bench.rigPath.empty() || ! bench.performancePath.empty();
        if (bench.block < 1 || bench.seconds <= 0.0 || bench.takePath.empty() == bench.inPath.empty() || (bench.takePath.empty() && ! hasRig)
            || (! bench.performancePath.empty() && (! bench.rigPath.empty() || ! bench.bindingsPath.empty())))
            return usage();
        return runBench (bench);
    }

    if (hasFlag (argc, argv, "--drift-test"))
        return runDriftTest();

    if (hasFlag (argc, argv, "--replay-test"))
        return runReplayTest();

    if (const char* fixtures = argValue (argc, argv, "--analyse-fixtures"))
        return runAnalyseFixtures (fixtures);

    // --analyse without --rig: a reference file or a take
    const char* analysePath = argValue (argc, argv, "--analyse");
    if (analysePath != nullptr && (argValue (argc, argv, "--rig") == nullptr || argValue (argc, argv, "--take") != nullptr))
    {
        AnalyseArgs args;
        args.jsonPath = analysePath;
        args.inPath = argValue (argc, argv, "--in", "");
        args.takePath = argValue (argc, argv, "--take", "");
        args.rigPath = argValue (argc, argv, "--rig", "");
        args.bindingsPath = argValue (argc, argv, "--bindings", "");
        args.presets = argValue (argc, argv, "--presets", "");
        args.render = hasFlag (argc, argv, "--render");
        args.from = std::atof (argValue (argc, argv, "--from", "0"));
        args.to = std::atof (argValue (argc, argv, "--to", "-1"));
        args.bpm = std::atof (argValue (argc, argv, "--tempo", argValue (argc, argv, "--bpm", "0")));
        args.pair = std::atoi (argValue (argc, argv, "--pair", "1"));
        args.overlayPath = argValue (argc, argv, "--overlay", "");
        args.label = argValue (argc, argv, "--label", "");
        args.keepPath = argValue (argc, argv, "--keep", "");
        if (args.inPath.empty() == args.takePath.empty() || args.pair < 1 || args.bpm < 0.0)
            return usage();
        return runAnalyse (args);
    }

    if (const char* take = argValue (argc, argv, "--take"))
        return renderTake (take, argValue (argc, argv, "--performance"), argValue (argc, argv, "--rig"), argValue (argc, argv, "--bindings"), argValue (argc, argv, "--out"), argValue (argc, argv, "--sends"), argValue (argc, argv, "--visuals"), argValue (argc, argv, "--bell"), argValue (argc, argv, "--blocks"),
                           argValue (argc, argv, "--presets"), std::atof (argValue (argc, argv, "--from", "0")),
                           std::atof (argValue (argc, argv, "--to", "-1")));

    if (hasFlag (argc, argv, "--edit-test"))
        return runEditTest (std::atoi (argValue (argc, argv, "--block", "64")));

    if (hasFlag (argc, argv, "--swap-test"))
    {
        return runSwapTest (std::atoi (argValue (argc, argv, "--block", "64")));
    }

    const char* rigPath = argValue (argc, argv, "--rig");
    const char* inPath = argValue (argc, argv, "--in");
    const char* outPath = argValue (argc, argv, "--out");
    const int block = std::atoi (argValue (argc, argv, "--block", "64"));
    const double tailSeconds = std::atof (argValue (argc, argv, "--tail", "0"));
    const double bpm = std::atof (argValue (argc, argv, "--bpm", "120"));
    const char* bindingsPath = argValue (argc, argv, "--bindings");

    if (rigPath == nullptr || inPath == nullptr || outPath == nullptr || block < 1 || bpm < tubarig::minBpm || bpm > tubarig::maxBpm)
        return usage();

    const auto cwd = yup::File::getCurrentWorkingDirectory();
    RenderSettings settings;
    settings.rigPath = rigPath;
    settings.inPath = inPath;
    settings.bindingsPath = bindingsPath != nullptr ? bindingsPath : "";
    settings.block = block;
    settings.tailSeconds = tailSeconds;
    settings.bpm = bpm;
    auto rendered = renderRig (settings);
    if (! rendered.error.empty())
    {
        std::fprintf (stderr, "tubarig-render: %s\n", rendered.error.c_str());
        return 1;
    }
    const double sampleRate = rendered.sampleRate;
    const auto& out = rendered.out;
    const int outChannels = static_cast<int> (out.size());
    const int totalLength = static_cast<int> (out.front().size());
    auto& engine = *rendered.engine;

    // Write
    yup::WaveAudioFormat wav;
    const auto outFile = cwd.getChildFile (outPath);
    outFile.deleteFile();
    auto writer = wav.createWriterFor (outFile.createOutputStream().release(), sampleRate, outChannels, 24, {}, 0);
    if (writer == nullptr)
    {
        std::fprintf (stderr, "tubarig-render: can't write %s\n", outPath);
        return 1;
    }
    std::vector<const float*> writePtrs;
    for (const auto& channel : out)
        writePtrs.push_back (channel.data());
    writer->write (writePtrs.data(), totalLength);
    writer->flush();

    // Report
    std::printf ("rendered %s -> %s: %.2f s at %.0f Hz, %d-sample blocks, %g BPM\n", inPath, outPath,
                 totalLength / sampleRate, sampleRate, block, engine.getTempoSnapshot().bpm);
    for (const auto& view : engine.getNodes())
    {
        const auto inR = view.node->getInputMeter().take();
        const auto outR = view.node->getOutputMeter().take();
        std::printf ("  %-12s %-8s in peak %6.1f rms %6.1f   out peak %6.1f rms %6.1f dBFS   latency %d\n",
                     view.id.c_str(), view.node->getInfo().type,
                     toDb (inR.peak), toDb (inR.rms), toDb (outR.peak), toDb (outR.rms), view.latency);
    }
    std::printf ("  analysis: %u note onsets", rendered.onsets);
    for (const auto& [at, hz] : rendered.notes)
        std::printf ("%s %.2f s %.1f Hz", &at == &rendered.notes.front().first ? ":" : ",", at, static_cast<double> (hz));
    std::printf ("\n");

    // --analyse: the render's first pair, its notes found on the input
    if (analysePath != nullptr)
    {
        tubarig::mix::Input input;
        input.sampleRate = sampleRate;
        input.channels = { out[0], out[1] };
        input.dry = rendered.in.front();
        input.drySource = "input";
        input.bpm = bpm;
        input.source.kind = "render";
        input.source.path = cwd.getChildFile (outPath).getFullPathName().toStdString();
        input.source.label = cwd.getChildFile (outPath).getFileNameWithoutExtension().toStdString();
        input.source.toSeconds = totalLength / sampleRate;
        input.source.fileChannels = outChannels;
        return analyseAndWrite (std::move (input), analysePath, argValue (argc, argv, "--overlay", ""));
    }
    return 0;
}
} // namespace

int main (int argc, char* argv[])
{
#if TUBARIG_RUNS_SCRIPTS
    tubarig::YdspHost scripts;  // before any Engine, and after them all
    tubarig::ScriptHost::setCurrent (&scripts);
#endif
    const OfflinePlugins plugins (! hasFlag (argc, argv, "--bench"));
    const int code = run (argc, argv);
#if TUBARIG_RUNS_SCRIPTS
    tubarig::ScriptHost::setCurrent (nullptr);
#endif
    if (plugins.used())
    {
        // Everything is written. Some plugins crash while a program that hosted them exits
        std::fflush (nullptr);
        std::_Exit (code);
    }
    return code;
}
