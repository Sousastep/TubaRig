// SPDX-License-Identifier: GPL-2.0-or-later
#include "ControlStatus.h"

#include <cmath>

namespace tubarig::control
{

yup::var engineStatus (Engine& engine, bool audioRunning, const yup::String& device)
{
    auto r = object();
    set (r, "powered", engine.isPowered());
    auto audioInfo = object();
    set (audioInfo, "running", audioRunning);
    set (audioInfo, "device", device);
    set (r, "audio", audioInfo);
    const auto tempo = engine.getTempoSnapshot();
    auto tempoInfo = object();
    set (tempoInfo, "bpm", std::round (tempo.bpm * 100.0) / 100.0);
    set (tempoInfo, "beats_per_bar", tempo.beatsPerBar);
    set (tempoInfo, "playing", tempo.playing);
    set (tempoInfo, "link", tempo.linkEnabled);
    set (r, "tempo", tempoInfo);
    if (const auto e = engine.getLastError(); ! e.empty())
        set (r, "rig_error", yup::String (e));
    if (const auto w = engine.getLastWarnings(); ! w.empty())
        set (r, "rig_warnings", yup::String (w));
    if (const auto e = engine.getBindingError(); ! e.empty())
        set (r, "bindings_error", yup::String (e));
    if (const auto u = engine.getUnresolvedTargets(); ! u.empty())
    {
        yup::Array<yup::var> list;
        for (const auto& id : u)
            list.add (yup::String (id));
        set (r, "unresolved_targets", list);
    }
    return r;
}

std::vector<MeterInfo> meterInfos (const MeterBank& bank)
{
    std::vector<MeterInfo> list;
    for (const auto& id : bank.getOrder())
    {
        const auto* m = bank.find (id);
        if (m == nullptr)
            continue;
        MeterInfo info;
        info.id = id;
        info.level = m->levelRms;
        info.hold = m->levelHold;
        info.grShare = m->grShare;
        info.clipped = m->clipped;
        info.modulator = m->modulator;
        info.value = m->outPeak;
        list.push_back (info);
    }
    return list;
}

} // namespace tubarig::control
