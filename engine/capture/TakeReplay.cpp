// SPDX-License-Identifier: GPL-2.0-or-later
#include "TakeReplay.h"

#include "engine/bindings/BindingModel.h"
#include "engine/capture/TakeFeed.h"
#include "engine/capture/TakeRecorder.h"
#include "engine/core/PluginHost.h"
#include "engine/core/VisualSource.h"
#include "engine/graph/Engine.h"
#include "engine/graph/GraphActionEdit.h"
#include "engine/graph/RigModel.h"

#include <yup_core/yup_core.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <memory>

namespace tubarig::capture
{

namespace
{
std::string seconds (double s)
{
    char text[32];
    std::snprintf (text, sizeof (text), "%.3f s", s);
    return text;
}
} // namespace

ReplayResult replayTake (const std::string& folder, const ReplayOptions& options)
{
    ReplayResult result;
    const auto take = loadTake (folder, result.error, options.keepOutput);
    if (take == nullptr)
        return result;
    const auto* info = &take->info;
    result.info = *info;

    // What could keep it from nulling, the engine being deterministic
    auto& warn = result.warnings;
    warn = take->warnings;
    if (! options.rigJson.empty())
        warn.push_back ("replayed with another rig");
    if (! options.bindingsJson.empty())
        warn.push_back ("replayed with other bindings");

    // The rig and bindings it starts from
    RigModel rig;
    if (auto r = RigModel::fromJsonString (yup::String (options.rigJson.empty() ? take->rigJson : options.rigJson), rig); r.failed())
    {
        result.error = "the rig doesn't load: " + r.getErrorMessage().toStdString();
        return result;
    }
    BindingModel bindings;
    const yup::String bindingsJson (options.bindingsJson.empty() ? take->bindingsJson : options.bindingsJson);
    if (bindingsJson.isNotEmpty())
        if (auto r = BindingModel::fromJsonString (bindingsJson, bindings); r.failed())
        {
            result.error = "the bindings don't load: " + r.getErrorMessage().toStdString();
            return result;
        }

    VisualModel visualModel;
    VisualPlayer player;
    if (! options.visualsJson.empty())
    {
        if (auto r = VisualModel::fromJsonString (yup::String (options.visualsJson), visualModel); r.failed())
        {
            result.error = "the visuals don't load: " + r.getErrorMessage().toStdString();
            return result;
        }
    }

    // A fresh Engine, prepared as the take's was, from the take's fresh start
    const double rate = take->control.sampleRate;
    const int maxBlock = info->maxBlock > 0 ? info->maxBlock : 512;
    if (info->maxBlock <= 0)
        warn.push_back ("the take doesn't say its block size; 512 assumed");
    result.sampleRate = rate;
    const auto engine = std::make_unique<Engine>();
    engine->prepare (rate, maxBlock);
    engine->setIoDirectory ({ info->midiIn, info->midiOut });
    engine->setBindingsNow (BindingDescription::fromModel (bindings));
    if (auto e = engine->setRigNow (RigDescription::fromModel (rig)); ! e.empty())
    {
        result.error = "the rig doesn't compile: " + e;
        return result;
    }
    if (! visualModel.isEmpty())
    {
        BindingCompiler::State state;
        auto compiled = visuals::compile (BindingDescription::fromModel (visualModel), visualModel.getSeed(), state);
        if (compiled.program == nullptr)
        {
            result.error = compiled.error;
            return result;
        }
        compiled.program->layout = engine->setVisualSources (compiled.program->sources);
        player.setProgram (std::move (compiled.program));
    }
    if (auto e = engine->restartFresh (false); ! e.empty())
    {
        result.error = "the rig doesn't compile: " + e;
        return result;
    }
    if (auto e = engine->getBindingError(); ! e.empty())
        warn.push_back ("the bindings don't compile: " + e);
    const auto notePlugins = [&engine, &warn]
    {
        const auto note = [&warn] (const std::string& w)
        {
            if (std::find (warn.begin(), warn.end(), w) == warn.end())
                warn.push_back (w);
        };
        for (const auto& p : engine->getPluginProblems())
            note (p);
        for (const auto& n : engine->getNodes())
            if (const auto slot = n.node->getPlugin(); slot != nullptr && slot->getStatus() == PluginSlot::Status::ready)
                note ("it runs plugins, which needn't sound exactly as they did live");
    };
    notePlugins();
    const auto& start = *take->control.callbacks.front().start;
    engine->setClockState (start.clock);
    TakeFeeder feeder (take);

    const int numOuts = take->numOuts;
    std::vector<std::vector<float>> outBuffers (static_cast<std::size_t> (numOuts), std::vector<float> (static_cast<std::size_t> (std::max (1, take->maxN))));
    std::vector<float*> outs (static_cast<std::size_t> (numOuts), nullptr);
    for (int ch = 0; ch < numOuts; ++ch)
        outs[static_cast<std::size_t> (ch)] = outBuffers[static_cast<std::size_t> (ch)].data();
    if (options.keepOutput)
        result.heard.assign (info->heardChannels.size(), std::vector<float> (static_cast<std::size_t> (take->samples), 0.0f));

    RigModel model;
    RigModel::fromJsonString (rig.toJsonString(), model);
    std::map<std::uint32_t, RigDescription> pending;  // live seq -> the rig after that action
    const std::uint32_t firedBefore = start.fired;
    std::uint32_t lastRecordedFired = start.fired;

    // Graph actions fired before the take (by the bindings the fresh start replaced) but applied
    // by the app during it: their rigs, as the app saved them. The app's model had them before
    // any action of the take, so the replay's model takes them in first (seq order)
    const auto savedRig = [&take] (std::uint32_t seq, RigModel& into)
    {
        for (const auto& [s, json] : take->graphRigs)
            if (s == seq)
                return RigModel::fromJsonString (yup::String (json), into).wasOk();
        return false;
    };
    BlockLevelMeter blockMeter (options.measureFrom, options.measureTo);
    std::uint32_t foldedBefore = 0;  // pre-take actions already in the replay's model
    const auto foldPreTake = [&]
    {
        for (auto seq = firedBefore; seq > foldedBefore; --seq)
            if (savedRig (seq, model))
                break;
        foldedBefore = firedBefore;
    };

    while (! feeder.done())
    {
        const auto* record = feeder.peek();
        if (record->n <= 0)
        {
            feeder.next();
            continue;
        }
        const std::size_t k = feeder.position();

        // A graph action's rig change landed here
        if (record->graphLanded.has_value())
        {
            const auto seq = *record->graphLanded;
            if (options.verbose)
                std::fprintf (stderr, "  callback %zu: graph action %u lands (fired before the take: %u; waiting:%s)\n", k, seq, firedBefore,
                              [&pending] { std::string w; for (const auto& p : pending) w += " " + std::to_string (p.first); return w; }().c_str());
            // The rig the replayed actions made; else (an action fired before the take, by the
            // bindings the fresh start replaced, or a preset not found) the one the app saved
            auto it = pending.upper_bound (seq);
            RigModel saved;
            if (it != pending.begin() && (--it)->first == seq)
            {
                engine->setRigNow (it->second, seq);
                ++result.graphLandings;
            }
            else if (seq <= firedBefore && savedRig (seq, saved))
            {
                engine->setRigNow (RigDescription::fromModel (saved), seq);
                ++result.graphLandings;
            }
            else
            {
                ++result.graphMissing;
            }
            pending.erase (pending.begin(), pending.upper_bound (seq));
            notePlugins();
        }

        // The callback, as recorded
        const auto& c = feeder.next();
        const int n = c.n;
        engine->processRecorded (c, outs.data(), numOuts);
        if (options.measureBlocks)
            blockMeter.read (*engine, static_cast<double> (c.at) / rate, n);

        // Compare with what the take heard
        const auto before = feeder.diverged;
        result.compared = true;
        if (! feeder.verify (c, outs.data(), numOuts) && options.verbose && before < 5)
            std::fprintf (stderr, "  callback %zu (%.4f s, n %d): output differs%s\n", k, static_cast<double> (c.at) / rate, n,
                          c.record->manualLanded.has_value() ? " (a manual edit landed)" : "");
        if (engine->getClockBeatPosition() != c.record->beat && result.firstBeatDivergent < 0)
            result.firstBeatDivergent = static_cast<long> (k);
        if (c.record->fired.has_value())
            lastRecordedFired = *c.record->fired;
        if (firedBefore + engine->getGraphActionsFired() != lastRecordedFired && result.firstFiredDivergent < 0)
        {
            result.firstFiredDivergent = static_cast<long> (k);
            if (options.verbose)
                std::fprintf (stderr, "  callback %zu: the take had fired %u graph actions, the replay %u\n", k, lastRecordedFired, firedBefore + engine->getGraphActionsFired());
        }
        if (options.keepOutput)
            for (std::size_t h = 0; h < info->heardChannels.size(); ++h)
            {
                const int hw = info->heardChannels[h];
                if (hw >= 0 && hw < numOuts)
                    std::copy (outs[static_cast<std::size_t> (hw)], outs[static_cast<std::size_t> (hw)] + n, result.heard[h].begin() + static_cast<std::ptrdiff_t> (c.at));
            }

        if (options.keepSends)
            for (const auto& v : engine->getNodes())
                if (const auto* source = dynamic_cast<const VisualSource*> (v.node.get()))
                    result.sends.push_back ({ static_cast<double> (c.at + static_cast<std::uint64_t> (n)) / rate, v.id, source->getVisualValue() });

        for (VisualSnapshot s; engine->getVisualQueue().pop (s);)
        {
            player.push (s);
            while (player.isReady())
            {
                const double at = (player.getNextSample() - static_cast<double> (start.clock.sampleCount)) / rate;
                result.frames.push_back ({ at, player.step() });
            }
        }

        // The graph actions the bindings fired: the main thread's work, done at once (their rig
        // changes wait for the callback the take says they landed on)
        for (GraphAction action; engine->popGraphAction (action);)
        {
            const auto seq = firedBefore + action.seq;
            if (foldedBefore < firedBefore)
                foldPreTake();
            const auto edit = applyGraphAction (model, action);
            if (! edit.presetName.empty())
            {
                RigModel preset;
                const auto file = yup::File (yup::String (options.presetDirectory)).getChildFile (yup::String (edit.presetName) + ".tubarig.json");
                if (options.presetDirectory.empty() || RigModel::loadFromFile (file, preset).failed()
                    || RigModel::fromJsonString (preset.toJsonString(), model).failed())
                {
                    warn.push_back ("preset '" + edit.presetName + "' (a graph action) isn't in " + options.presetDirectory);
                    continue;
                }
            }
            else if (! edit.commit)
            {
                continue;
            }
            pending[seq] = RigDescription::fromModel (model);
        }
        ++result.callbacks;
        if (auto* host = PluginHost::current())
            host->idle();
    }
    result.samples = take->samples;
    result.blocks = blockMeter.take();
    for (auto& b : result.blocks)
        if (const auto node = rig.findNode (yup::String (b.id)); node.isValid())
            b.name = node.getProperty (ids::name).toString().toStdString();
    result.callbacksDiverged = feeder.diverged;
    result.firstDivergent = feeder.firstDivergent;
    if (feeder.firstDivergent >= 0)
        result.divergentSeconds = static_cast<double> (take->startOf[static_cast<std::size_t> (feeder.firstDivergent)]) / rate;
    const auto& heardWav = take->heard;

    // heard.wav, sample by sample
    if (heardWav.has_value() && options.keepOutput)
    {
        result.heardCompared = true;
        for (std::size_t h = 0; h < result.heard.size() && h < heardWav->channels.size(); ++h)
        {
            const auto& a = result.heard[h];
            const auto& b = heardWav->channels[h];
            const auto len = std::min (a.size(), b.size());
            result.samplesDiffering += static_cast<std::uint64_t> (std::max (a.size(), b.size()) - len);
            for (std::size_t i = 0; i < len; ++i)
                if (std::memcmp (&a[i], &b[i], sizeof (float)) != 0)
                {
                    ++result.samplesDiffering;
                    result.maxDifference = std::max (result.maxDifference, std::abs (a[i] - b[i]));
                }
        }
    }

    if (result.graphMissing > 0)
        warn.push_back (std::to_string (result.graphMissing) + " graph-action rig change(s) the replay couldn't make");
    result.nulls = result.compared && result.callbacksDiverged == 0 && result.samplesDiffering == 0;
    result.exactExpected = warn.empty();
    return result;
}

std::string describeReplay (const ReplayResult& r)
{
    if (! r.error.empty())
        return "replay failed: " + r.error;
    std::string s = std::to_string (r.callbacks) + " callbacks, " + seconds (static_cast<double> (r.samples) / std::max (1.0, r.sampleRate));
    if (r.nulls)
        s += ": nulls (bit for bit)";
    else if (! r.compared)
        s += ": nothing to compare";
    else
    {
        s += ": DIVERGES at callback " + std::to_string (r.firstDivergent) + " (" + seconds (r.divergentSeconds) + "), "
             + std::to_string (r.callbacksDiverged) + " callbacks differ";
        if (r.heardCompared)
        {
            char text[64];
            std::snprintf (text, sizeof (text), ", %llu samples, max difference %.3g (%.1f dBFS)", static_cast<unsigned long long> (r.samplesDiffering),
                           static_cast<double> (r.maxDifference), r.maxDifference > 0.0f ? 20.0 * std::log10 (static_cast<double> (r.maxDifference)) : -999.0);
            s += text;
        }
        if (r.firstBeatDivergent >= 0)
            s += "; the clock diverges at callback " + std::to_string (r.firstBeatDivergent);
        if (r.firstFiredDivergent >= 0)
            s += "; graph actions diverge at callback " + std::to_string (r.firstFiredDivergent);
    }
    if (r.graphLandings > 0)
        s += "; " + std::to_string (r.graphLandings) + " graph-action rig change(s) replayed";
    for (const auto& w : r.warnings)
        s += "\n  note: " + w;
    if (! r.nulls && r.compared && r.exactExpected)
        s += "\n  nothing explains the difference: a determinism leak (PLAN_CAPTURE 12b)";
    return s;
}

} // namespace tubarig::capture
