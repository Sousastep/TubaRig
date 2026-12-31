// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <yup_audio_plugin_host/yup_audio_plugin_host.h>

namespace tubarig::scanworker
{

/** How the scanner starts this app again to look into VST3 files: a file that crashes or hangs takes
    that process down, not the rig. It only reads what a file says about its plugins and doesn't open
    them (no licence windows, and fast). */
yup::AudioPluginScanner::OutOfProcessOptions options();

/** At startup, before any window: true if this process is such a worker (it then only answers the
    scanner, and quits with it). */
bool start (const yup::String& commandLine);

} // namespace tubarig::scanworker
