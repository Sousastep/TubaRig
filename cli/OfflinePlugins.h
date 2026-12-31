// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/core/PluginHost.h"

#include <memory>

/** The rig's plugins in tubarig-render: opened on the spot, on the main thread, which also runs the
    renders, so they play from the first sample. Nothing is set up until a rig has one. On the Mac
    only, and not in the RTSan build (plugins allocate as they please): elsewhere there is no host and
    a Plugin block passes its input through. */
class OfflinePlugins
{
public:
    /** offline: tells the plugins that nobody is waiting (best quality, no skipped background work);
        false measures them as they run live (--bench). Make it before any Engine, on the main thread. */
    explicit OfflinePlugins (bool offline);
    ~OfflinePlugins();

    /** Whether any plugin was opened. */
    bool used() const;

private:
    class Host;
    std::unique_ptr<Host> host;
};
