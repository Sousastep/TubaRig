// SPDX-License-Identifier: GPL-2.0-or-later
#include "TakeFeed.h"

#include "engine/capture/TakeRecorder.h"

#include <yup_core/yup_core.h>

#include <algorithm>

namespace tubarig::capture
{

std::size_t LoadedTake::callbackAt (std::uint64_t s) const noexcept
{
    if (startOf.empty())
        return 0;
    const auto it = std::upper_bound (startOf.begin(), startOf.end(), s);
    return it == startOf.begin() ? 0 : static_cast<std::size_t> (it - startOf.begin()) - 1;
}

std::shared_ptr<LoadedTake> loadTake (const std::string& folder, std::string& error, bool withHeard)
{
    auto take = std::make_shared<LoadedTake>();
    take->folder = folder;
    const auto info = readTakeInfo (folder);
    if (! info.has_value())
    {
        error = "no take.json in " + folder;
        return nullptr;
    }
    take->info = *info;
    auto control = readControlFile (folder + "/control.bin");
    if (! control.has_value())
    {
        error = "control.bin is missing or of another format version (" + std::to_string (info->formatVersion) + ")";
        return nullptr;
    }
    take->control = std::move (*control);
    auto dry = readWav (folder + "/dry.wav");
    if (! dry.has_value())
    {
        error = "can't read dry.wav";
        return nullptr;
    }
    take->dry = std::move (*dry);
    if (withHeard && info->heard)
        take->heard = readWav (folder + "/heard.wav");
    const yup::File dir { yup::String (folder) };
    take->rigJson = dir.getChildFile ("rig.tubarig.json").loadFileAsString().toStdString();
    take->bindingsJson = dir.getChildFile ("bindings.tubabind.json").loadFileAsString().toStdString();
    for (const auto& f : dir.getChildFile ("graph").findChildFiles (yup::File::findFiles, false, "*.tubarig.json"))
    {
        const auto seq = f.getFileName().upToFirstOccurrenceOf (".", false, false);
        if (seq.containsOnly ("0123456789") && seq.isNotEmpty())
            take->graphRigs.emplace_back (static_cast<std::uint32_t> (seq.getLargeIntValue()), f.loadFileAsString().toStdString());
    }
    std::sort (take->graphRigs.begin(), take->graphRigs.end(), [] (const auto& a, const auto& b) { return a.first < b.first; });
    if (take->control.callbacks.empty() || ! take->control.callbacks.front().start.has_value())
    {
        error = "the take has no callbacks";
        return nullptr;
    }

    auto& warn = take->warnings;
    if (! info->fresh)
        warn.push_back ("the take started warm (recorded before takes restarted the engine): replay starts fresh");
    if (! info->complete || take->control.truncated)
        warn.push_back ("the take is incomplete (the app stopped while recording)");
    if (info->damaged)
        warn.push_back ("the take is damaged: " + info->damage);
    if (info->manualEdits > 0)
        warn.push_back (std::to_string (info->manualEdits) + " manual edit(s) during the take aren't replayed");
    if (info->build != buildConfig())
        warn.push_back ("recorded by a " + (info->build.empty() ? std::string ("unknown") : info->build) + " build, replayed by a " + buildConfig() + " build");
    if (info->gitHash != gitHash())
        warn.push_back ("recorded by build " + info->gitHash + ", replayed by " + gitHash());

    const auto maxOf = [] (const std::vector<int>& v) { return v.empty() ? 0 : *std::max_element (v.begin(), v.end()) + 1; };
    take->numIns = std::max ({ info->deviceInputs, 1, maxOf (info->dryChannels) });
    take->numOuts = std::max ({ info->deviceOutputs, 2, maxOf (info->heardChannels) });
    take->dryOf.assign (static_cast<std::size_t> (take->numIns), -1);
    for (std::size_t c = 0; c < info->dryChannels.size() && c < take->dry.channels.size(); ++c)
        if (info->dryChannels[c] >= 0 && info->dryChannels[c] < take->numIns)
            take->dryOf[static_cast<std::size_t> (info->dryChannels[c])] = static_cast<int> (c);

    take->startOf.reserve (take->control.callbacks.size());
    for (const auto& c : take->control.callbacks)
    {
        take->startOf.push_back (take->samples);
        take->samples += static_cast<std::uint64_t> (std::max (0, c.n));
        take->maxN = std::max (take->maxN, c.n);
    }
    return take;
}

//==============================================================================
TakeFeeder::TakeFeeder (std::shared_ptr<const LoadedTake> t)
    : take (std::move (t))
{
    ins.assign (static_cast<std::size_t> (take->numIns), nullptr);
    silence.assign (static_cast<std::size_t> (std::max (1, take->maxN)), 0.0f);
    seek (0);
}

void TakeFeeder::seek (std::size_t to)
{
    const auto& calls = take->control.callbacks;
    k = std::min (to, calls.size());
    pad = {};
    midi = std::make_unique<MidiInputState>();
    for (std::size_t j = 0; j < k; ++j)
    {
        const auto& c = calls[j];
        if (c.pad.has_value())
            pad = *c.pad;
        if (j == 0)
            for (const auto& [index, channel] : c.midiState)
                midi->slot (index) = channel;  // already includes the first callback's events
        else
            for (const auto& e : c.midi)
                e.event.size == 0 ? midi->releaseDevice (e.slot) : midi->apply (e.slot, e.event);
    }
    verified = diverged = 0;
    firstDivergent = -1;
}

const TakeFeeder::Callback& TakeFeeder::next() noexcept
{
    const auto& c = take->control.callbacks[k];
    if (c.pad.has_value())
        pad = *c.pad;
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
    batch.dropped = 0;
    link.beginCallback (&c.link);

    const auto at = take->startOf[k];
    const int n = std::max (0, c.n);
    for (std::size_t ch = 0; ch < ins.size(); ++ch)
    {
        const int d = take->dryOf[ch];
        if (d < 0)
        {
            ins[ch] = nullptr;
            continue;
        }
        const auto& samples = take->dry.channels[static_cast<std::size_t> (d)];
        ins[ch] = at + static_cast<std::uint64_t> (n) <= samples.size() ? samples.data() + at : silence.data();
    }

    current.index = k;
    current.at = at;
    current.n = n;
    current.record = &c;
    current.inputs = ins.data();
    current.numInputs = static_cast<int> (ins.size());
    current.pad = &pad;
    current.midi = midi.get();
    current.midiEvents = &batch;
    current.tempo = c.tempo.data();
    current.numTempo = static_cast<int> (c.tempo.size());
    current.clock = &link;
    ++k;
    return current;
}

bool TakeFeeder::verify (const Callback& c, const float* const* outputs, int numOutputs) noexcept
{
    auto hash = hashSeed;
    for (const int hw : take->info.heardChannels)
        if (hw >= 0 && hw < numOutputs && outputs[hw] != nullptr)
            hash = hashSamples (hash, outputs[hw], c.n);
    ++verified;
    if (hash == c.record->hash)
        return true;
    ++diverged;
    if (firstDivergent < 0)
        firstDivergent = static_cast<long> (c.index);
    return false;
}

std::uint32_t TakeFeeder::firedBefore (std::size_t callback) const noexcept
{
    const auto& calls = take->control.callbacks;
    std::uint32_t fired = calls.front().start->fired;
    for (std::size_t j = 0; j < callback && j < calls.size(); ++j)
        if (calls[j].fired.has_value())
            fired = *calls[j].fired;
    return fired;
}

TempoClock::State TakeFeeder::clockAt (std::size_t callback) const
{
    const auto& calls = take->control.callbacks;
    TempoClock clock;
    clock.prepare (take->control.sampleRate);
    clock.setState (calls.front().start->clock);
    for (std::size_t j = 0; j < callback && j < calls.size(); ++j)
    {
        const auto& c = calls[j];
        for (const auto& t : c.tempo)
            clock.apply (t);
        for (const auto& l : c.link)
            if (l.at == linkAfterBegin)
                clock.setState (l.clock);
        clock.advance (std::max (0, c.n));
        for (const auto& l : c.link)
            if (l.at != linkAfterBegin)
                clock.setState (l.clock);  // later in the callback: approximately
    }
    auto state = clock.getState();
    if (callback > 0 && callback <= calls.size())
    {
        // Where the take's clock really was (a tap from the bindings, a looper's length)
        const double beat = calls[callback - 1].beat;
        const double off = beat - clock.getBeatPosition();
        if (off != 0.0)
        {
            state.anchorBeat += off;
            state.lastPosition = beat;
        }
    }
    return state;
}

} // namespace tubarig::capture
