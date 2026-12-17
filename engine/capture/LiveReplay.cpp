// SPDX-License-Identifier: GPL-2.0-or-later
#include "LiveReplay.h"

#include "engine/graph/RigDescription.h"
#include "engine/graph/RigEdits.h"
#include "engine/graph/RigModel.h"

#include <yup_core/yup_core.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>

namespace tubarig::capture
{

LiveReplay::LiveReplay (std::shared_ptr<const LoadedTake> t, const ReplaySettings& s, double sampleRate, int maxDeviceBlock)
    : take (std::move (t))
    , settings (s)
    , feeder (take)
{
    const auto rate = sampleRate > 0.0 ? sampleRate : take->control.sampleRate;
    end = settings.to == 0 || settings.to > take->samples ? take->samples : settings.to;
    from = std::min (settings.from, end);
    const auto preRoll = static_cast<std::uint64_t> (std::max (0.0, settings.preRollSeconds) * rate);
    const std::size_t k0 = from == 0 ? 0 : take->callbackAt (from > preRoll ? from - preRoll : 0);
    startSample = take->startOf.empty() ? 0 : take->startOf[std::min (k0, take->startOf.size() - 1)];
    feeder.seek (k0);
    startClock = feeder.clockAt (k0);
    takeBase = feeder.firedBefore (k0);
    landed = takeBase;
    readPosition = startSample;
    shownPosition.store (startSample);

    chunkLimit = take->info.maxBlock > 0 ? take->info.maxBlock : 0;
    lead = static_cast<int> (std::lround (std::max (0.0, settings.leadSeconds) * rate));
    fade = std::max (1, static_cast<int> (std::lround (settings.fadeSeconds * rate)));
    maxWait = static_cast<int> (rate);  // a graph action's compile that takes a second lands late
    const int block = std::max (1, maxDeviceBlock);
    capacity = lead + 2 * block + block / 4 + std::max (1, take->maxN) + 64;
    fifo.assign (static_cast<std::size_t> (maxChannels) * static_cast<std::size_t> (capacity), 0.0f);
    scratch.assign (static_cast<std::size_t> (maxChannels) * static_cast<std::size_t> (std::max (1, take->maxN)), 0.0f);
    for (int ch = 0; ch < maxChannels; ++ch)
        scratchOut[static_cast<std::size_t> (ch)] = scratch.data() + static_cast<std::size_t> (ch) * static_cast<std::size_t> (std::max (1, take->maxN));
    heardOf.fill (-1);
    if (take->heard.has_value())
        for (std::size_t h = 0; h < take->info.heardChannels.size() && h < take->heard->channels.size(); ++h)
            if (const int hw = take->info.heardChannels[h]; hw >= 0 && hw < maxChannels)
                heardOf[static_cast<std::size_t> (hw)] = static_cast<int> (h);
    gainRig.assign (4096, 1.0f);
    gainHeard.assign (4096, 0.0f);
    wantHeard.store (settings.heard && take->heard.has_value());
    abPhase = wantHeard.load() ? 1.0 : 0.0;

    notes = take->warnings;
    if (startSample > 0)
        notes.push_back ("started from the pre-roll, not the take's start: close, not exact");
    if (take->info.maxBlock > 0 && block < take->info.maxBlock)
        notes.push_back ("the device's buffer (" + std::to_string (block) + ") is smaller than the take's (" + std::to_string (take->info.maxBlock) + ")");
    if (std::abs (rate - take->control.sampleRate) > 0.5)
        notes.push_back ("the device runs at another sample rate than the take");
    exactPossible = notes.empty();
}

void LiveReplay::publishPad (const ControllerState& pad) noexcept
{
    const auto s = padSeq.load (std::memory_order_relaxed);
    padSeq.store (s + 1, std::memory_order_relaxed);
    std::atomic_thread_fence (std::memory_order_release);
    std::memcpy (static_cast<void*> (&padCopy), &pad, sizeof (ControllerState));
    std::atomic_thread_fence (std::memory_order_release);
    padSeq.store (s + 2, std::memory_order_relaxed);
}

bool LiveReplay::readPad (ControllerState& pad) const noexcept
{
    for (int attempt = 0; attempt < 8; ++attempt)
    {
        const auto before = padSeq.load (std::memory_order_acquire);
        if (before == 0)
            return false;  // nothing yet
        if ((before & 1u) != 0)
            continue;
        std::memcpy (static_cast<void*> (&pad), &padCopy, sizeof (ControllerState));
        std::atomic_thread_fence (std::memory_order_acquire);
        if (padSeq.load (std::memory_order_relaxed) == before)
            return true;
    }
    return false;
}

//==============================================================================
namespace
{
/** Per block id: its variant and its bypass value (or the toggle that stands in for it). */
struct Switches
{
    std::string variant;
    std::string param;  // "bypass", or the block's own toggle (Metronome: active)
    float value = 0.0f;
};

std::map<std::string, Switches> switchesOf (const RigModel& model)
{
    std::map<std::string, Switches> out;
    for (const auto& node : RigDescription::fromModel (model).nodes)
    {
        Switches s;
        s.variant = node.variant;
        const auto* entry = findCatalogEntry (node.type, node.variant);
        s.param = entry != nullptr && ! entry->bypassParam.empty() ? entry->bypassParam : std::string ("bypass");
        if (entry != nullptr)
            for (const auto& spec : entry->params)
                if (s.param == spec.id)
                    s.value = spec.def;
        for (const auto& [id, v] : node.params)
            if (id == s.param)
                s.value = v;
        out[node.id] = s;
    }
    return out;
}
} // namespace

bool foldTakeGraphState (RigModel& model, const LoadedTake& take, std::size_t callback)
{
    RigModel start;
    if (RigModel::fromJsonString (yup::String (take.rigJson), start).failed())
        return false;
    const auto atStart = switchesOf (start);

    // The rigs the take's graph actions made, and which of them had landed before `callback`
    std::uint32_t newest = 0;
    const auto& calls = take.control.callbacks;
    for (std::size_t j = 0; j < callback && j < calls.size(); ++j)
        if (calls[j].graphLanded.has_value())
            newest = std::max (newest, *calls[j].graphLanded);
    std::map<std::string, Switches> at = atStart;
    std::map<std::string, bool> touched;  // blocks any action of the take switched
    for (const auto& [seq, json] : take.graphRigs)
    {
        RigModel rig;
        if (RigModel::fromJsonString (yup::String (json), rig).failed())
            continue;
        const auto switches = switchesOf (rig);
        for (const auto& [id, s] : switches)
        {
            const auto it = atStart.find (id);
            if (it == atStart.end() || it->second.variant != s.variant || it->second.value != s.value)
                touched[id] = true;
        }
        if (seq <= newest)
            at = switches;  // in seq order: the newest landed one wins
    }

    bool changed = false;
    const auto now = switchesOf (model);
    for (const auto& [id, yes] : touched)
    {
        const auto want = at.find (id);
        const auto have = now.find (id);
        if (! yes || want == at.end() || have == now.end())
            continue;
        if (have->second.variant != want->second.variant && ! want->second.variant.empty())
        {
            edits::setVariant (model, id, want->second.variant);
            changed = true;
        }
        if (have->second.value != want->second.value)
        {
            edits::setParam (model, id, want->second.param, want->second.value);
            changed = true;
        }
    }
    return changed;
}

std::string describeStatus (const ReplayStatus& s)
{
    if (! s.active)
        return "replay stopped";
    char text[160];
    if (! s.playing && s.verified == 0)
        return s.finished ? "replay ended" : "replay starting";
    if (s.start > 0)
        std::snprintf (text, sizeof (text), "replay from the pre-roll (close, not exact)");
    else if (s.diverged > 0)
        std::snprintf (text, sizeof (text), "replay differs from the take from %.3f s (%llu of %llu callbacks)", s.divergentSeconds,
                       static_cast<unsigned long long> (s.diverged), static_cast<unsigned long long> (s.verified));
    else if (s.exactPossible)
        std::snprintf (text, sizeof (text), "replay exact so far (%llu callbacks)", static_cast<unsigned long long> (s.verified));
    else
        std::snprintf (text, sizeof (text), "replay matches so far (%llu callbacks), not guaranteed", static_cast<unsigned long long> (s.verified));
    std::string out = text;
    if (s.underruns > 0)
        out += ", " + std::to_string (s.underruns) + " dropout(s)";
    if (s.lateLandings > 0)
        out += ", " + std::to_string (s.lateLandings) + " late graph action(s)";
    return out;
}

} // namespace tubarig::capture
