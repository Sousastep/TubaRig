// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <functional>

namespace tubarig::a11y
{

/** Snapshot of OS-level accessibility display/assistive preferences. Main thread only. */
struct SystemPrefs
{
    bool increaseContrast = false;
    bool differentiateWithoutColor = false;
    bool reduceMotion = false;
    bool voiceOverEnabled = false;

    bool operator== (const SystemPrefs&) const = default;
};

/** Reads the current OS accessibility display preferences. Main thread only. */
SystemPrefs getSystemPrefs();

/** Starts observing OS accessibility display option changes (e.g. macOS Increase Contrast).
    Calls onChanged on the main thread when any value changes. Replaces any prior observer. */
void startObservingSystemPrefs (std::function<void (SystemPrefs)> onChanged);

/** Stops observing OS accessibility display option changes. Main thread only. */
void stopObservingSystemPrefs();

} // namespace tubarig::a11y
