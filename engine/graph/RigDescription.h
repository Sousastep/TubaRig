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
    };

    struct Cord
    {
        std::string from, to;
        int fromPort = 0, toPort = 0;
    };

    std::vector<Node> nodes;
    std::vector<Cord> cords;

    static RigDescription fromModel (const RigModel& model);
};

} // namespace tubarig
