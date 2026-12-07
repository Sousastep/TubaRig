// SPDX-License-Identifier: GPL-2.0-or-later
// tubarig-render: renders a Rig (.tubarig.json) over a WAV, offline, through the same
// Engine the app runs live. Prints each block's meters.
//
//   tubarig-render --rig RIG.tubarig.json --in IN.wav --out OUT.wav [--block 64] [--tail 2] [--bpm 120]
//                  [--bindings B.tubabind.json]   (ticked every block; no gamepad: an idle pad)
//   tubarig-render --swap-test [--block 64]     (run from the repository root; SwapTest.cpp)
//   tubarig-render --drift-test                 (tempo clock drift; DriftTest.cpp)

#include "DriftTest.h"
#include "SwapTest.h"
#include "engine/bindings/BindingModel.h"
#include "engine/graph/Engine.h"
#include "engine/graph/RigModel.h"

#include <yup_audio_formats/yup_audio_formats.h>

#include <cstdio>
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
                          "       tubarig-render --version\n");
    return 2;
}

double toDb (float v)
{
    return v > 1.0e-6f ? 20.0 * std::log10 (static_cast<double> (v)) : -120.0;
}
} // namespace

int main (int argc, char* argv[])
{
    if (hasFlag (argc, argv, "--version"))
    {
        std::printf ("tubarig-render 0.1.0\n");
        return 0;
    }

    if (hasFlag (argc, argv, "--drift-test"))
        return runDriftTest();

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

    tubarig::RigModel rig;
    if (auto r = tubarig::RigModel::loadFromFile (cwd.getChildFile (rigPath), rig); r.failed())
    {
        std::fprintf (stderr, "tubarig-render: %s\n", r.getErrorMessage().toRawUTF8());
        return 1;
    }

    yup::WaveAudioFormat wav;
    const auto inFile = cwd.getChildFile (inPath);
    auto reader = wav.createReaderFor (inFile.createInputStream().release());
    if (reader == nullptr)
    {
        std::fprintf (stderr, "tubarig-render: can't read %s as WAV\n", inPath);
        return 1;
    }

    const double sampleRate = reader->sampleRate;
    const int inChannels = reader->numChannels;
    const auto inLength = static_cast<int> (reader->lengthInSamples);
    const int totalLength = inLength + static_cast<int> (tailSeconds * sampleRate);
    // Stereo, or as many channels as the rig's Output blocks reach (an Output on 3-4 for a
    // Metronome makes a 4-channel file)
    const auto description = tubarig::RigDescription::fromModel (rig);
    int outChannels = 2;
    for (const auto& node : description.nodes)
        if (node.type == "Output")
            for (const auto& [id, value] : node.params)
                if (id == "first_channel")
                    outChannels = std::max (outChannels, static_cast<int> (value) + 2);

    // Whole file in memory: fixtures are short
    std::vector<std::vector<float>> in (static_cast<std::size_t> (inChannels), std::vector<float> (static_cast<std::size_t> (totalLength), 0.0f));
    std::vector<std::vector<float>> out (static_cast<std::size_t> (outChannels), std::vector<float> (static_cast<std::size_t> (totalLength), 0.0f));
    {
        std::vector<float*> ptrs;
        for (auto& c : in)
            ptrs.push_back (c.data());
        reader->read (ptrs.data(), inChannels, 0, inLength);
    }

    tubarig::Engine engine;
    engine.prepare (sampleRate, block);
    if (bindingsPath != nullptr)
    {
        tubarig::BindingModel bindings;
        if (auto r = tubarig::BindingModel::loadFromFile (cwd.getChildFile (bindingsPath), bindings); r.failed())
        {
            std::fprintf (stderr, "tubarig-render: %s\n", r.getErrorMessage().toRawUTF8());
            return 1;
        }
        engine.setBindings (tubarig::BindingDescription::fromModel (bindings));  // compiled with the rig below
    }
    if (const auto error = engine.setRigNow (description); ! error.empty())
    {
        std::fprintf (stderr, "tubarig-render: rig doesn't compile: %s\n", error.c_str());
        return 1;
    }
    if (const auto warnings = engine.getLastWarnings(); ! warnings.empty())
        std::fprintf (stderr, "tubarig-render: %s", warnings.c_str());
    if (bindingsPath != nullptr)
    {
        if (const auto error = engine.getBindingError(); ! error.empty())
        {
            std::fprintf (stderr, "tubarig-render: bindings don't compile: %s\n", error.c_str());
            return 1;
        }
        for (const auto& target : engine.getUnresolvedTargets())
            std::fprintf (stderr, "tubarig-render: unresolved binding target %s\n", target.c_str());
    }
    engine.setBpm (bpm);  // fixed tempo for the render; applied at the first block

    std::vector<const float*> inPtrs (static_cast<std::size_t> (inChannels));
    std::vector<float*> outPtrs (static_cast<std::size_t> (outChannels));

    // Tuba analysis: each note attack, with the pitch tracked 200 ms later
    std::vector<std::pair<double, float>> notes;
    unsigned onsets = 0;
    double pendingAt = -1.0;

    for (int pos = 0; pos < totalLength; pos += block)
    {
        const int n = std::min (block, totalLength - pos);
        for (int ch = 0; ch < inChannels; ++ch)
            inPtrs[static_cast<std::size_t> (ch)] = in[static_cast<std::size_t> (ch)].data() + pos;
        for (int ch = 0; ch < outChannels; ++ch)
            outPtrs[static_cast<std::size_t> (ch)] = out[static_cast<std::size_t> (ch)].data() + pos;
        engine.process (inPtrs.data(), inChannels, outPtrs.data(), outChannels, n);

        const double now = (pos + n) / sampleRate;
        if (engine.getOnsetCount() != onsets)
        {
            onsets = engine.getOnsetCount();
            pendingAt = now;
        }
        if (pendingAt >= 0.0 && now - pendingAt >= 0.2)
        {
            notes.push_back ({ pendingAt, engine.getAnalysis().pitchHz });
            pendingAt = -1.0;
        }
    }

    // Write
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
    std::printf ("  analysis: %u note onsets", onsets);
    for (const auto& [at, hz] : notes)
        std::printf ("%s %.2f s %.1f Hz", &at == &notes.front().first ? ":" : ",", at, static_cast<double> (hz));
    std::printf ("\n");

    return 0;
}
