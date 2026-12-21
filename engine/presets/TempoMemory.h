// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/core/Tempo.h"

#include <yup_core/yup_core.h>

#include <optional>

namespace tubarig
{

/** The tempo kept between launches: BPM, beats per bar and swing in one small JSON file,
    { "bpm": 96.0, "beatsPerBar": 3, "swing": 0.2 }. Link and Play aren't kept (a launch never
    joins a session or starts the clock). Main thread. */
class TempoMemory
{
public:
    explicit TempoMemory (yup::File fileToUse) : file (std::move (fileToUse)) {}

    /** The saved tempo, clamped (Link off); nothing if there is no readable file. */
    std::optional<TempoDefaults> load();

    /** Call often with the engine's tempo: writes the file once a change has held for settleMs.
        Only a change counts, so an engine that never runs (no audio) can't overwrite the file
        with its initial 120. */
    void update (const TempoDefaults& now, double nowMs);

    /** Writes a change still settling (app quit). */
    void flush();

    static constexpr double settleMs = 1000.0;

private:
    static bool same (const TempoDefaults& a, const TempoDefaults& b) noexcept;

    yup::File file;
    std::optional<TempoDefaults> saved, seen;
    bool pending = false;
    double changedAt = 0.0;
};

} // namespace tubarig
