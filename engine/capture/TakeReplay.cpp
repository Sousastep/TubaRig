// SPDX-License-Identifier: GPL-2.0-or-later
#include "TakeReplay.h"

#include "engine/bindings/BindingModel.h"
#include "engine/capture/TakeRecorder.h"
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
/** Puts the clock where the take's Link put it, at the same points of each callback. */
class RecordedLink final : public ReplayClock
{
public:
    void beginCallback (const std::vector<LinkChange>* changes) noexcept
    {
        list = changes;
        next = 0;
    }

    void apply (std::int32_t at, TempoClock& clock) noexcept TUBARIG_NONBLOCKING override
    {
        while (list != nullptr && next < list->size() && (*list)[next].at == at)
            clock.setState ((*list)[next++].clock);
    }

    /** Changes the replay never reached (a callback ran fewer chunks than the take's). */
    std::size_t unapplied() const noexcept { return list != nullptr ? list->size() - next : 0; }

private:
    const std::vector<LinkChange>* list = nullptr;
    std::size_t next = 0;
};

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
    const auto info = readTakeInfo (folder);
    if (! info.has_value())
    {
        result.error = "no take.json in " + folder;
        return result;
    }
    result.info = *info;
    const auto control = readControlFile (folder + "/control.bin");
    if (! control.has_value())
    {
        result.error = "control.bin is missing or of another format version (" + std::to_string (info->formatVersion) + ")";
        return result;
    }
    const auto dry = readWav (folder + "/dry.wav");
    if (! dry.has_value())
    {
        result.error = "can't read dry.wav";
        return result;
    }
    const auto heardWav = info->heard ? readWav (folder + "/heard.wav") : std::nullopt;
    if (control->callbacks.empty() || ! control->callbacks.front().start.has_value())
    {
        result.error = "the take has no callbacks";
        return result;
    }

    // What could keep it from nulling, the engine being deterministic
    auto& warn = result.warnings;
    if (! info->fresh)
        warn.push_back ("the take started warm (recorded before takes restarted the engine): replay starts fresh");
    if (! info->complete || control->truncated)
        warn.push_back ("the take is incomplete (the app stopped while recording)");
    if (info->damaged)
        warn.push_back ("the take is damaged: " + info->damage);
    if (info->manualEdits > 0)
        warn.push_back (std::to_string (info->manualEdits) + " manual edit(s) during the take aren't replayed");
    if (! options.rigJson.empty())
        warn.push_back ("replayed with another rig");
    if (! options.bindingsJson.empty())
        warn.push_back ("replayed with other bindings");
    if (info->build != buildConfig())
        warn.push_back ("recorded by a " + (info->build.empty() ? std::string ("unknown") : info->build) + " build, replayed by a " + buildConfig() + " build");
    if (info->gitHash != gitHash())
        warn.push_back ("recorded by build " + info->gitHash + ", replayed by " + gitHash());

    // The rig and bindings it starts from
    const auto load = [&folder] (const std::string& override, const char* file)
    {
        return override.empty() ? yup::File (yup::String (folder)).getChildFile (file).loadFileAsString() : yup::String (override);
    };
    RigModel rig;
    if (auto r = RigModel::fromJsonString (load (options.rigJson, "rig.tubarig.json"), rig); r.failed())
    {
        result.error = "the rig doesn't load: " + r.getErrorMessage().toStdString();
        return result;
    }
    BindingModel bindings;
    const auto bindingsJson = load (options.bindingsJson, "bindings.tubabind.json");
    if (bindingsJson.isNotEmpty())
        if (auto r = BindingModel::fromJsonString (bindingsJson, bindings); r.failed())
        {
            result.error = "the bindings don't load: " + r.getErrorMessage().toStdString();
            return result;
        }

    // A fresh Engine, prepared as the take's was, from the take's fresh start
    const double rate = control->sampleRate;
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
    if (auto e = engine->restartFresh (false); ! e.empty())
    {
        result.error = "the rig doesn't compile: " + e;
        return result;
    }
    if (auto e = engine->getBindingError(); ! e.empty())
        warn.push_back ("the bindings don't compile: " + e);
    const auto& start = *control->callbacks.front().start;
    engine->setClockState (start.clock);
    RecordedLink link;
    engine->setReplayClock (&link);

    // Hardware channels as the take's device had them: the recorded dry ones, nothing on the rest
    const int numIns = std::max ({ info->deviceInputs, 1, info->dryChannels.empty() ? 0 : *std::max_element (info->dryChannels.begin(), info->dryChannels.end()) + 1 });
    const int numOuts = std::max ({ info->deviceOutputs, 2, info->heardChannels.empty() ? 0 : *std::max_element (info->heardChannels.begin(), info->heardChannels.end()) + 1 });
    std::vector<int> dryOf (static_cast<std::size_t> (numIns), -1);  // hardware channel -> dry.wav channel
    for (std::size_t c = 0; c < info->dryChannels.size() && c < dry->channels.size(); ++c)
        if (info->dryChannels[c] >= 0 && info->dryChannels[c] < numIns)
            dryOf[static_cast<std::size_t> (info->dryChannels[c])] = static_cast<int> (c);
    std::vector<const float*> ins (static_cast<std::size_t> (numIns), nullptr);
    std::vector<std::vector<float>> outBuffers (static_cast<std::size_t> (numOuts));
    std::vector<float*> outs (static_cast<std::size_t> (numOuts), nullptr);
    std::vector<float> silence;

    std::uint64_t totalSamples = 0;
    for (const auto& c : control->callbacks)
        totalSamples += static_cast<std::uint64_t> (std::max (0, c.n));
    if (options.keepOutput)
        result.heard.assign (info->heardChannels.size(), std::vector<float> (static_cast<std::size_t> (totalSamples), 0.0f));

    auto midi = std::make_unique<MidiInputState>();
    ControllerState pad;
    RigModel model;
    RigModel::fromJsonString (rig.toJsonString(), model);
    std::map<std::uint32_t, RigDescription> pending;  // live seq -> the rig after that action
    const std::uint32_t firedBefore = start.fired;
    std::uint32_t lastRecordedFired = start.fired;

    // Graph actions fired before the take (by the bindings the fresh start replaced) but applied
    // by the app during it: their rigs, as the app saved them. The app's model had them before
    // any action of the take, so the replay's model takes them in first (seq order)
    const auto savedRig = [&folder] (std::uint32_t seq, RigModel& into)
    {
        RigModel saved;
        const auto file = yup::File (yup::String (folder)).getChildFile ("graph/" + yup::String (static_cast<int> (seq)) + ".tubarig.json");
        return file.existsAsFile() && RigModel::loadFromFile (file, saved).wasOk() && RigModel::fromJsonString (saved.toJsonString(), into).wasOk();
    };
    std::uint32_t foldedBefore = 0;  // pre-take actions already in the replay's model
    const auto foldPreTake = [&]
    {
        for (auto seq = firedBefore; seq > foldedBefore; --seq)
            if (savedRig (seq, model))
                break;
        foldedBefore = firedBefore;
    };

    std::uint64_t at = 0;
    for (std::size_t k = 0; k < control->callbacks.size(); ++k)
    {
        const auto& c = control->callbacks[k];
        const int n = c.n;
        if (n <= 0)
            continue;

        // What entered the engine this callback
        if (c.pad.has_value())
            pad = *c.pad;
        MidiInBatch batch;
        if (k == 0)
        {
            for (const auto& [index, channel] : c.midiState)
                midi->slot (index) = channel;  // already includes this callback's events
        }
        else
        {
            for (const auto& e : c.midi)
                e.event.size == 0 ? midi->releaseDevice (e.slot) : midi->apply (e.slot, e.event);
        }
        batch.events = c.midi.data();
        batch.count = static_cast<int> (c.midi.size());
        for (const auto& t : c.tempo)
            engine->sendTempoCommand (t);
        link.beginCallback (&c.link);

        // A graph action's rig change landed here
        if (c.graphLanded.has_value())
        {
            const auto seq = *c.graphLanded;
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
        }

        // The audio
        if (silence.size() < static_cast<std::size_t> (n))
            silence.assign (static_cast<std::size_t> (n), 0.0f);
        for (int ch = 0; ch < numIns; ++ch)
        {
            const int d = dryOf[static_cast<std::size_t> (ch)];
            ins[static_cast<std::size_t> (ch)] = d >= 0 ? (at + static_cast<std::uint64_t> (n) <= dry->channels[static_cast<std::size_t> (d)].size()
                                                                ? dry->channels[static_cast<std::size_t> (d)].data() + at
                                                                : silence.data())
                                                        : nullptr;
        }
        for (int ch = 0; ch < numOuts; ++ch)
        {
            auto& b = outBuffers[static_cast<std::size_t> (ch)];
            if (b.size() < static_cast<std::size_t> (n))
                b.resize (static_cast<std::size_t> (n));
            outs[static_cast<std::size_t> (ch)] = b.data();
        }
        engine->process (ins.data(), numIns, outs.data(), numOuts, n, &pad, midi.get(), &batch);

        // Compare with what the take heard
        auto hash = hashSeed;
        for (const int hw : info->heardChannels)
            if (hw >= 0 && hw < numOuts)
                hash = hashSamples (hash, outs[static_cast<std::size_t> (hw)], n);
        result.compared = true;
        if (hash != c.hash)
        {
            if (options.verbose && result.callbacksDiverged < 5)
                std::fprintf (stderr, "  callback %zu (%.4f s, n %d): output differs%s\n", k, static_cast<double> (at) / rate, n,
                              c.manualLanded.has_value() ? " (a manual edit landed)" : "");
            ++result.callbacksDiverged;
            if (result.firstDivergent < 0)
            {
                result.firstDivergent = static_cast<long> (k);
                result.divergentSeconds = static_cast<double> (at) / rate;
            }
        }
        if (engine->getClockBeatPosition() != c.beat && result.firstBeatDivergent < 0)
            result.firstBeatDivergent = static_cast<long> (k);
        if (c.fired.has_value())
            lastRecordedFired = *c.fired;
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
                    std::copy (outs[static_cast<std::size_t> (hw)], outs[static_cast<std::size_t> (hw)] + n, result.heard[h].begin() + static_cast<std::ptrdiff_t> (at));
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
        at += static_cast<std::uint64_t> (n);
        ++result.callbacks;
    }
    result.samples = at;
    engine->setReplayClock (nullptr);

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
