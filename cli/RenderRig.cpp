// SPDX-License-Identifier: GPL-2.0-or-later
#include "RenderRig.h"

#include "engine/bindings/BindingModel.h"
#include "engine/core/PluginHost.h"
#include "engine/graph/RigModel.h"

#include <yup_audio_formats/yup_audio_formats.h>

#include <algorithm>
#include <cstdio>

RenderResult renderRig (const RenderSettings& settings)
{
    RenderResult result;
    const auto cwd = yup::File::getCurrentWorkingDirectory();

    tubarig::RigModel rig;
    if (auto r = tubarig::RigModel::loadFromFile (cwd.getChildFile (yup::String (settings.rigPath)), rig); r.failed())
    {
        result.error = r.getErrorMessage().toStdString();
        return result;
    }

    yup::WaveAudioFormat wav;
    auto reader = wav.createReaderFor (cwd.getChildFile (yup::String (settings.inPath)).createInputStream().release());
    if (reader == nullptr)
    {
        result.error = "can't read " + settings.inPath + " as WAV";
        return result;
    }

    const double sampleRate = reader->sampleRate;
    result.sampleRate = sampleRate;
    const int inChannels = reader->numChannels;
    const auto inLength = static_cast<int> (reader->lengthInSamples);
    const int totalLength = inLength + static_cast<int> (settings.tailSeconds * sampleRate);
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
    result.in.assign (static_cast<std::size_t> (inChannels), std::vector<float> (static_cast<std::size_t> (totalLength), 0.0f));
    result.out.assign (static_cast<std::size_t> (outChannels), std::vector<float> (static_cast<std::size_t> (totalLength), 0.0f));
    {
        std::vector<float*> ptrs;
        for (auto& c : result.in)
            ptrs.push_back (c.data());
        reader->read (ptrs.data(), inChannels, 0, inLength);
    }

    result.engine = std::make_unique<tubarig::Engine>();
    auto& engine = *result.engine;
    engine.prepare (sampleRate, settings.block);
    if (! settings.bindingsPath.empty())
    {
        tubarig::BindingModel bindings;
        if (auto r = tubarig::BindingModel::loadFromFile (cwd.getChildFile (yup::String (settings.bindingsPath)), bindings); r.failed())
        {
            result.error = r.getErrorMessage().toStdString();
            return result;
        }
        engine.setBindings (tubarig::BindingDescription::fromModel (bindings));  // compiled with the rig below
    }
    if (const auto error = engine.setRigNow (description); ! error.empty())
    {
        result.error = "rig doesn't compile: " + error;
        return result;
    }
    if (const auto warnings = engine.getLastWarnings(); ! warnings.empty())
        std::fprintf (stderr, "tubarig-render: %s", warnings.c_str());
    if (! settings.bindingsPath.empty())
    {
        if (const auto error = engine.getBindingError(); ! error.empty())
        {
            result.error = "bindings don't compile: " + error;
            return result;
        }
        for (const auto& target : engine.getUnresolvedTargets())
            std::fprintf (stderr, "tubarig-render: unresolved binding target %s\n", target.c_str());
    }
    for (const auto& problem : engine.getPluginProblems())
        std::fprintf (stderr, "tubarig-render: %s\n", problem.c_str());
    engine.setBpm (settings.bpm);  // fixed tempo for the render; applied at the first block

    std::vector<const float*> inPtrs (static_cast<std::size_t> (inChannels));
    std::vector<float*> outPtrs (static_cast<std::size_t> (outChannels));

    // Tuba analysis: each note attack, with the pitch tracked 200 ms later
    double pendingAt = -1.0;
    for (int pos = 0; pos < totalLength; pos += settings.block)
    {
        const int n = std::min (settings.block, totalLength - pos);
        for (int ch = 0; ch < inChannels; ++ch)
            inPtrs[static_cast<std::size_t> (ch)] = result.in[static_cast<std::size_t> (ch)].data() + pos;
        for (int ch = 0; ch < outChannels; ++ch)
            outPtrs[static_cast<std::size_t> (ch)] = result.out[static_cast<std::size_t> (ch)].data() + pos;
        engine.process (inPtrs.data(), inChannels, outPtrs.data(), outChannels, n);

        const double now = (pos + n) / sampleRate;
        if (engine.getOnsetCount() != result.onsets)
        {
            result.onsets = engine.getOnsetCount();
            pendingAt = now;
        }
        if (pendingAt >= 0.0 && now - pendingAt >= 0.2)
        {
            result.notes.push_back ({ pendingAt, engine.getAnalysis().pitchHz });
            pendingAt = -1.0;
        }
        if (auto* host = tubarig::PluginHost::current())
            host->idle();
    }
    return result;
}
