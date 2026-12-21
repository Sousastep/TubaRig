// SPDX-License-Identifier: GPL-2.0-or-later
#include "engine/presets/TempoMemory.h"

#include <algorithm>
#include <cmath>
#include <memory>

namespace tubarig
{

bool TempoMemory::same (const TempoDefaults& a, const TempoDefaults& b) noexcept
{
    return std::abs (a.bpm - b.bpm) < 1.0e-6 && a.beatsPerBar == b.beatsPerBar && std::abs (a.swing - b.swing) < 1.0e-6;
}

std::optional<TempoDefaults> TempoMemory::load()
{
    yup::var doc;
    if (! file.existsAsFile() || yup::JSON::parse (file.loadFileAsString(), doc).failed() || doc.getDynamicObject() == nullptr)
        return {};
    TempoDefaults t;
    t.bpm = std::clamp (static_cast<double> (doc.getProperty ("bpm", t.bpm)), minBpm, maxBpm);
    t.beatsPerBar = std::clamp (static_cast<int> (doc.getProperty ("beatsPerBar", t.beatsPerBar)), minBeatsPerBar, maxBeatsPerBar);
    t.swing = std::clamp (static_cast<double> (doc.getProperty ("swing", t.swing)), 0.0, 1.0);
    saved = t;
    return t;
}

void TempoMemory::update (const TempoDefaults& now, double nowMs)
{
    if (! seen.has_value())
    {
        seen = now;
        return;
    }
    if (! same (now, *seen))
    {
        seen = now;
        changedAt = nowMs;
        pending = true;
    }
    if (pending && nowMs - changedAt >= settleMs)
        flush();
}

void TempoMemory::flush()
{
    if (! pending)
        return;
    pending = false;
    if (saved.has_value() && same (*saved, *seen))
        return;
    auto o = std::make_unique<yup::DynamicObject>();
    o->setProperty ("bpm", seen->bpm);
    o->setProperty ("beatsPerBar", seen->beatsPerBar);
    o->setProperty ("swing", seen->swing);
    file.getParentDirectory().createDirectory();
    if (file.replaceWithText (yup::JSON::toString (yup::var (o.release()))))
        saved = seen;
}

} // namespace tubarig
