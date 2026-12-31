// SPDX-License-Identifier: GPL-2.0-or-later
#include "Bench.h"

#include "engine/bindings/BindingModel.h"
#include "engine/core/PluginHost.h"
#include "engine/capture/TakeFeed.h"
#include "engine/graph/Engine.h"
#include "engine/graph/GraphActionEdit.h"
#include "engine/graph/RigModel.h"
#include "engine/presets/Performance.h"

#include <yup_audio_formats/yup_audio_formats.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <map>
#include <memory>
#include <numeric>
#include <thread>
#include <vector>

#if ! defined(_WIN32)
 #include <pthread.h>
 #include <sched.h>
 #include <sys/resource.h>
#endif

namespace
{
using Clock = std::chrono::steady_clock;

/** Callbacks in the first half second of a pass are reported apart (fresh memory, cold caches). */
constexpr double settleSeconds = 0.5;

double peakMemoryMb()
{
#if defined(_WIN32)
    return 0.0;
#else
    rusage usage {};
    getrusage (RUSAGE_SELF, &usage);
 #if defined(__APPLE__)
    return static_cast<double> (usage.ru_maxrss) / (1024.0 * 1024.0);  // bytes
 #else
    return static_cast<double> (usage.ru_maxrss) / 1024.0;  // KB
 #endif
#endif
}

/** Real-time priority, as an audio thread has; false if the user may not have it. */
bool askForRealtimePriority()
{
#if defined(__linux__)
    sched_param param {};
    param.sched_priority = 80;
    return pthread_setschedparam (pthread_self(), SCHED_FIFO, &param) == 0;
#else
    return false;
#endif
}

double percentile (std::vector<float> values, double p)
{
    if (values.empty())
        return 0.0;
    const auto k = std::min (values.size() - 1, static_cast<std::size_t> (p * static_cast<double> (values.size())));
    std::nth_element (values.begin(), values.begin() + static_cast<std::ptrdiff_t> (k), values.end());
    return static_cast<double> (values[k]);
}

double mean (const std::vector<float>& values)
{
    return values.empty() ? 0.0 : std::accumulate (values.begin(), values.end(), 0.0) / static_cast<double> (values.size());
}

struct NodeCost
{
    std::string label;
    double total = 0.0, worst = 0.0, inWorstCallback = 0.0;  // ns
};

bool readWav (const std::string& path, std::vector<std::vector<float>>& channels, double& rate)
{
    const auto file = yup::File::getCurrentWorkingDirectory().getChildFile (yup::String (path));
    auto stream = file.createInputStream();
    if (stream == nullptr)
        return false;
    yup::WaveAudioFormat wav;
    auto reader = wav.createReaderFor (stream.release());
    if (reader == nullptr)
        return false;
    rate = reader->sampleRate;
    channels.assign (static_cast<std::size_t> (reader->numChannels), std::vector<float> (static_cast<std::size_t> (reader->lengthInSamples)));
    std::vector<float*> pointers;
    for (auto& c : channels)
        pointers.push_back (c.data());
    return reader->read (pointers.data(), reader->numChannels, 0, static_cast<int> (reader->lengthInSamples));
}
} // namespace

int runBench (const BenchSettings& settings)
{
    const auto fail = [] (const std::string& why)
    {
        std::fprintf (stderr, "tubarig-render --bench: %s\n", why.c_str());
        return 1;
    };
    const auto cwd = yup::File::getCurrentWorkingDirectory();

    // ==== What plays: the take, or a WAV
    std::shared_ptr<tubarig::capture::LoadedTake> take;
    std::vector<std::vector<float>> wav;
    std::vector<const std::vector<float>*> inputs;  // hardware input -> audio (null = none)
    double rate = 0.0;
    std::size_t length = 0;
    if (! settings.takePath.empty())
    {
        std::string error;
        take = tubarig::capture::loadTake (cwd.getChildFile (yup::String (settings.takePath)).getFullPathName().toStdString(), error, false);
        if (take == nullptr)
            return fail (error);
        rate = take->control.sampleRate;
        length = static_cast<std::size_t> (take->samples);
        for (const int d : take->dryOf)
            inputs.push_back (d >= 0 ? &take->dry.channels[static_cast<std::size_t> (d)] : nullptr);
    }
    else
    {
        if (! readWav (settings.inPath, wav, rate) || wav.empty())
            return fail ("can't read " + settings.inPath);
        length = wav.front().size();
        for (const auto& c : wav)
            inputs.push_back (&c);
    }
    const auto block = static_cast<std::size_t> (settings.block);
    const std::size_t perPass = std::min (length, static_cast<std::size_t> (settings.seconds * rate)) / block;  // whole callbacks only
    if (perPass == 0)
        return fail ("the input (or --seconds) is shorter than a block");

    // ==== The rig and bindings
    tubarig::RigModel rig;
    tubarig::BindingModel bindings;
    double bpm = settings.bpm > 0.0 ? settings.bpm : tubarig::defaultBpm;
    auto loaded = yup::Result::ok();
    if (! settings.performancePath.empty())
    {
        tubarig::Performance performance;
        loaded = tubarig::Performance::loadFromFile (cwd.getChildFile (yup::String (settings.performancePath)), performance);
        if (loaded.wasOk())
        {
            tubarig::RigModel::fromJsonString (performance.rig.toJsonString(), rig);
            tubarig::BindingModel::fromJsonString (performance.bindings.toJsonString(), bindings);
            if (settings.bpm <= 0.0)
                bpm = performance.tempo.bpm;
        }
    }
    else
    {
        loaded = settings.rigPath.empty() ? tubarig::RigModel::fromJsonString (yup::String (take->rigJson), rig)
                                          : tubarig::RigModel::loadFromFile (cwd.getChildFile (yup::String (settings.rigPath)), rig);
        if (loaded.wasOk() && ! settings.bindingsPath.empty())
            loaded = tubarig::BindingModel::loadFromFile (cwd.getChildFile (yup::String (settings.bindingsPath)), bindings);
        else if (loaded.wasOk() && take != nullptr && ! take->bindingsJson.empty())
            loaded = tubarig::BindingModel::fromJsonString (yup::String (take->bindingsJson), bindings);
    }
    if (loaded.failed())
        return fail (loaded.getErrorMessage().toStdString());

    const auto description = tubarig::RigDescription::fromModel (rig);
    auto engine = std::make_unique<tubarig::Engine>();
    engine->prepare (rate, settings.block);
    engine->setBindingsNow (tubarig::BindingDescription::fromModel (bindings));
    if (const auto e = engine->setRigNow (description); ! e.empty())
        return fail ("the rig doesn't compile: " + e);
    if (const auto e = engine->getBindingError(); ! e.empty())
        return fail ("the bindings don't compile: " + e);
    if (const auto w = engine->getLastWarnings(); ! w.empty())
        std::fprintf (stderr, "tubarig-render --bench: %s", w.c_str());
    for (const auto& problem : engine->getPluginProblems())
        std::fprintf (stderr, "tubarig-render --bench: %s\n", problem.c_str());

    std::vector<std::vector<float>> outs (8, std::vector<float> (block));
    std::vector<float*> outPointers;
    for (auto& o : outs)
        outPointers.push_back (o.data());
    std::vector<const float*> inPointers (inputs.size(), nullptr);

    // --swap: variant changes on a timer
    std::vector<tubarig::GraphAction> swaps;
    const auto swapEvery = std::max<std::size_t> (1, static_cast<std::size_t> (5.0 * rate) / block);
    for (const auto& id : yup::StringArray::fromTokens (yup::String (settings.swapNodes), ",", ""))
    {
        if (! rig.findNode (id).isValid())
            return fail ("no block '" + id.toStdString() + "' to swap");
        tubarig::GraphAction action;
        action.kind = tubarig::GraphAction::Kind::variant;
        std::snprintf (action.node.data(), action.node.size(), "%s", id.toRawUTF8());
        std::snprintf (action.arg.data(), action.arg.size(), "next");
        swaps.push_back (action);
    }

    // ==== Run
    const auto passes = static_cast<std::size_t> (std::max (1.0, std::ceil (settings.seconds * rate / static_cast<double> (perPass * block) - 0.01)));
    const auto settle = std::min (perPass, static_cast<std::size_t> (settleSeconds * rate / static_cast<double> (block)));
    const double deadlineNs = 1.0e9 * static_cast<double> (block) / rate;
    std::vector<float> all;                                  // every settled callback, as a share of the deadline
    std::vector<float> least (perPass, 1.0e9f);              // per callback, over the passes
    std::vector<float> late;                                 // --realtime: how late each callback started
    all.reserve (passes * perPass);
    late.reserve (settings.realtime ? passes * perPass : 0);
    double startWorst = 0.0, worst = 0.0, otherTotal = 0.0, otherInWorst = 0.0;
    std::size_t worstPass = 0, worstCallback = 0, overruns = 0, graphActions = 0;
    std::size_t repeatable = perPass;  // callbacks from here on differ between passes (rig changes land when compiled)
    std::map<std::string, NodeCost> costs;  // by block id
    double audioNs = 0.0;

    const bool priority = settings.realtime && askForRealtimePriority();
    const auto began = Clock::now();
    for (std::size_t pass = 0; pass < passes; ++pass)
    {
        if (pass > 0 && graphActions > 0)
            if (const auto e = engine->setRigNow (description); ! e.empty())
                return fail (e);
        if (const auto e = engine->restartFresh (false); ! e.empty())
            return fail (e);
        std::unique_ptr<tubarig::capture::TakeFeeder> feeder;
        std::vector<tubarig::TempoCommand> tempo;
        tempo.reserve (64);
        tubarig::ControllerState pad;
        const auto idleMidi = std::make_unique<tubarig::MidiInputState>();
        if (take != nullptr)
        {
            engine->setClockState (take->control.callbacks.front().start->clock);
            feeder = std::make_unique<tubarig::capture::TakeFeeder> (take);
        }
        else
        {
            tubarig::TempoClock::State state;
            state.sampleRate = rate;
            state.bpm = bpm;
            state.beatsPerSample = bpm / 60.0 / rate;
            engine->setClockState (state);
        }
        auto model = std::make_unique<tubarig::RigModel>();
        tubarig::RigModel::fromJsonString (rig.toJsonString(), *model);

        // The nodes and what they had cost so far
        auto nodes = engine->getNodes();
        std::vector<double> before (nodes.size(), 0.0), spent (nodes.size(), 0.0);
        std::vector<NodeCost*> costOf;
        const auto readNodes = [&]
        {
            nodes = engine->getNodes();
            before.assign (nodes.size(), 0.0);
            spent.assign (nodes.size(), 0.0);
            costOf.clear();
            for (std::size_t i = 0; i < nodes.size(); ++i)
            {
                before[i] = nodes[i].node->getTotalCostNs();
                auto& cost = costs[nodes[i].id];
                const auto& info = nodes[i].node->getInfo();
                cost.label = nodes[i].id + " (" + info.type + (std::string (info.variant).empty() ? "" : std::string (" ") + info.variant) + ")";
                costOf.push_back (&cost);
            }
        };
        readNodes();

        const auto passBegan = Clock::now() + std::chrono::milliseconds (5);
        for (std::size_t k = 0; k < perPass; ++k)
        {
            const auto at = k * block;
            tubarig::capture::TakeFeeder::Callback c;
            tempo.clear();
            if (feeder != nullptr)
            {
                // Everything the take recorded up to this callback's last sample
                while (! feeder->done() && feeder->samplePosition() < at + block)
                {
                    const auto& recorded = feeder->next();
                    pad = *recorded.pad;
                    c.midi = recorded.midi;
                    c.midiEvents = recorded.midiEvents;  // (of the last one, when several are joined)
                    tempo.insert (tempo.end(), recorded.tempo, recorded.tempo + recorded.numTempo);
                }
            }
            if (c.midi == nullptr)
                c.midi = idleMidi.get();
            for (std::size_t ch = 0; ch < inputs.size(); ++ch)
                inPointers[ch] = inputs[ch] != nullptr && at + block <= inputs[ch]->size() ? inputs[ch]->data() + at : nullptr;
            c.index = k;
            c.at = at;
            c.n = settings.block;
            c.inputs = inPointers.data();
            c.numInputs = static_cast<int> (inPointers.size());
            c.pad = &pad;
            c.tempo = tempo.data();
            c.numTempo = static_cast<int> (tempo.size());

            if (settings.realtime)
            {
                const auto due = passBegan + std::chrono::nanoseconds (static_cast<std::int64_t> (static_cast<double> (k) * deadlineNs));
                std::this_thread::sleep_until (due);
                late.push_back (static_cast<float> (std::chrono::duration<double, std::nano> (Clock::now() - due).count() / deadlineNs));
            }

            const auto t0 = Clock::now();
            engine->processRecorded (c, outPointers.data(), static_cast<int> (outPointers.size()));
            const double ns = std::chrono::duration<double, std::nano> (Clock::now() - t0).count();

            const double share = ns / deadlineNs;
            double inNodes = 0.0;
            for (std::size_t i = 0; i < nodes.size(); ++i)
            {
                const double now = nodes[i].node->getTotalCostNs();
                spent[i] = now - before[i];
                before[i] = now;
                inNodes += spent[i];
            }
            if (k < settle)
            {
                startWorst = std::max (startWorst, share);
            }
            else
            {
                all.push_back (static_cast<float> (share));
                least[k] = std::min (least[k], static_cast<float> (share));
                audioNs += deadlineNs;
                otherTotal += ns - inNodes;
                overruns += share > 1.0 ? 1 : 0;
                for (std::size_t i = 0; i < nodes.size(); ++i)
                {
                    costOf[i]->total += spent[i];
                    costOf[i]->worst = std::max (costOf[i]->worst, spent[i]);
                }
                if (share > worst)
                {
                    worst = share;
                    worstPass = pass;
                    worstCallback = k;
                    otherInWorst = ns - inNodes;
                    for (auto& [id, cost] : costs)
                        cost.inWorstCallback = 0.0;
                    for (std::size_t i = 0; i < nodes.size(); ++i)
                        costOf[i]->inWorstCallback = spent[i];
                }
            }

            // The bindings' graph actions: compiled in the background, as the app does
            bool changed = false;
            const auto apply = [&] (const tubarig::GraphAction& action)
            {
                ++graphActions;
                changed = tubarig::applyGraphAction (*model, action).commit || changed;
            };
            for (tubarig::GraphAction action; engine->popGraphAction (action);)
                apply (action);
            if (! swaps.empty() && (k + 1) % swapEvery == 0)
                for (const auto& action : swaps)
                    apply (action);
            if (changed)
            {
                repeatable = std::min (repeatable, k);
                engine->setRig (tubarig::RigDescription::fromModel (*model));
            }
            if (auto* host = tubarig::PluginHost::current(); host != nullptr && host->idle())
                engine->recompile();
            if (changed || (graphActions > 0 && k % 256 == 0))
                readNodes();
        }
    }
    const double wall = std::chrono::duration<double> (Clock::now() - began).count();

    // ==== Report
    const std::vector<float> settled (least.begin() + static_cast<std::ptrdiff_t> (settle), least.begin() + static_cast<std::ptrdiff_t> (std::max (settle, repeatable)));
    const auto worstRepeatable = std::max_element (settled.begin(), settled.end());
    const double callbackSeconds = static_cast<double> (block) / rate;
    const auto pct = [] (double share) { return 100.0 * share; };
    std::printf ("bench: %zu-sample callbacks at %.0f Hz (deadline %.3f ms), %zu x %.1f s = %.1f s of audio, %s, %.1f s\n", block, rate, deadlineNs * 1.0e-6,
                 passes, static_cast<double> (perPass) * callbackSeconds, static_cast<double> (passes * perPass) * callbackSeconds,
                 settings.realtime ? (priority ? "paced in real time (real-time priority)" : "paced in real time (normal priority)") : "flat out", wall);
    std::printf ("  share of the deadline: average %.1f %%, 99th %.1f %%, 99.9th %.1f %%, 99.99th %.1f %%, worst %.1f %% (at %.2f s, pass %zu)\n", pct (mean (all)),
                 pct (percentile (all, 0.99)), pct (percentile (all, 0.999)), pct (percentile (all, 0.9999)), pct (worst),
                 static_cast<double> (worstCallback) * callbackSeconds, worstPass + 1);
    if (passes > 1 && worstRepeatable != settled.end())
        std::printf ("  without interruptions (each callback's best of %zu passes, up to %.1f s): average %.1f %%, 99.9th %.1f %%, worst %.1f %% (at %.2f s)\n", passes,
                     static_cast<double> (std::max (settle, repeatable)) * callbackSeconds,
                     pct (mean (settled)), pct (percentile (settled, 0.999)), pct (static_cast<double> (*worstRepeatable)),
                     static_cast<double> (static_cast<std::size_t> (worstRepeatable - settled.begin()) + settle) * callbackSeconds);
    std::printf ("  over the deadline: %zu of %zu callbacks; the first %.1f s of a pass: worst %.1f %%\n", overruns, all.size(), settleSeconds, pct (startWorst));
    if (settings.realtime)
        std::printf ("  callbacks started late by: average %.1f %%, 99.9th %.1f %%, worst %.1f %% of the deadline\n", pct (mean (late)), pct (percentile (late, 0.999)),
                     pct (static_cast<double> (*std::max_element (late.begin(), late.end()))));
    if (graphActions > 0)
        std::printf ("  %zu graph actions (compiled in the background; outgoing blocks count as everything else)\n", graphActions);
    std::printf ("  peak memory %.0f MB (with the input and the timings)\n", peakMemoryMb());

    std::vector<NodeCost> sorted;
    for (const auto& [id, cost] : costs)
        sorted.push_back (cost);
    std::sort (sorted.begin(), sorted.end(), [] (const NodeCost& a, const NodeCost& b) { return a.total > b.total; });
    std::printf ("  %-44s %8s %8s %14s   (%% of the deadline; %zu blocks)\n", "most expensive blocks", "average", "worst", "in the worst", sorted.size());
    for (std::size_t i = 0; i < std::min<std::size_t> (12, sorted.size()); ++i)
        std::printf ("  %-44s %8.2f %8.2f %14.2f\n", sorted[i].label.c_str(), 100.0 * sorted[i].total / audioNs, 100.0 * sorted[i].worst / deadlineNs,
                     100.0 * sorted[i].inWorstCallback / deadlineNs);
    std::printf ("  %-44s %8.2f %8s %14.2f\n", "everything else (bindings, analysis, mixing)", 100.0 * otherTotal / audioNs, "", 100.0 * otherInWorst / deadlineNs);
    return 0;
}
