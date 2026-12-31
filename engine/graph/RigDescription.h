// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <string>
#include <utility>
#include <vector>

namespace tubarig
{

class RigModel;

/** A plain, thread-safe copy of a Rig, taken on the main thread and handed to the
    compiler's worker thread (DataTree itself is main-thread only). */
struct RigDescription
{
    struct Node
    {
        std::string id, type, variant;
        std::vector<std::pair<std::string, float>> params;
        std::vector<std::pair<std::string, std::string>> files {};  // File children: (id, path)
        std::string pluginState {};  // a Plugin block's: its plugin's settings (base64)
        std::string pluginControls {};  // and the parameters picked as its controls (PluginControls.h)
        std::string script {};  // a Script block's source
    };

    struct Cord
    {
        std::string from, to;
        int fromPort = 0, toPort = 0;
        /** Latency compensation (on by default): off, the cord gets no delay and its target
            doesn't wait for it (a sidechain fed straight from the input: the chain's latency
            becomes the detector's lookahead). */
        bool compensate = true;
    };

    std::vector<Node> nodes;
    std::vector<Cord> cords;

    static RigDescription fromModel (const RigModel& model);
};

} // namespace tubarig
