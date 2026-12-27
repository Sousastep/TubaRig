// SPDX-License-Identifier: GPL-2.0-or-later
#include "Descriptions.h"

namespace tubarig::descriptions
{

const std::vector<Block>& all()
{
    static const std::vector<Block> t = []
    {
        std::vector<Block> b;
        addUtility (b);
        addModulators (b);
        addDynamics (b);
        addFilters (b);
        addPitch (b);
        addModulation (b);
        addDrive (b);
        addTimeAndSpace (b);
        addPerformance (b);

        // Parameters several families share, when a family doesn't say more
        b.push_back ({ "*", "", "", "",
                       { { "sync", "Free: the speed is set in Hz. Sync: it locks to the toolbar tempo, using Subdivision." },
                         { "subdiv", "The note length it locks to when Sync is on: 1/4 = one beat, 1 bar = a whole bar. A dot (.) is "
                                     "1.5 times longer, T = triplet, Q = quintuplet." },
                         { "sync_mode", "What happens when you change Subdivision while synced. Off: smooth, but may drift off the "
                                        "beat. Lock: jumps onto the beat at once. Cycle: lands on the beat at the next bar." } } });
        return b;
    }();
    return t;
}

namespace
{
const Block* find (const std::string& type, const std::string& variant)
{
    for (const auto& b : all())
        if (type == b.type && variant == b.variant)
            return &b;
    return nullptr;
}

const char* paramIn (const Block* b, const std::string& id)
{
    if (b != nullptr)
        for (const auto& p : b->params)
            if (id == p.id)
                return p.text;
    return nullptr;
}

std::string text (const std::string& type, const std::string& variant, const char* Block::*field)
{
    if (const auto* own = find (type, variant); own != nullptr && *(own->*field) != 0)
        return own->*field;
    if (const auto* shared = find (type, ""); shared != nullptr)
        return shared->*field;
    return {};
}
} // namespace

std::string blockDescription (const std::string& type, const std::string& variant)
{
    return text (type, variant, &Block::description);
}

std::string blockSources (const std::string& type, const std::string& variant)
{
    return text (type, variant, &Block::sources);
}

const char* paramText (const std::string& type, const std::string& variant, const std::string& id, const char* inlineText)
{
    if (const auto* t = paramIn (find (type, variant), id))
        return t;
    if (! variant.empty())
        if (const auto* t = paramIn (find (type, ""), id))
            return t;
    if (inlineText != nullptr && *inlineText != 0)
        return inlineText;
    if (const auto* t = paramIn (find ("*", ""), id))
        return t;
    return "";
}

std::string portText (const std::string& type, const std::string& variant, bool input, int index, const std::string& name, bool mod)
{
    const auto key = std::string (input ? "in:" : "out:") + name;
    const auto findPort = [] (const std::string& t, const std::string& v) -> const Block*
    {
        for (const auto& b : portEntries())
            if (t == b.type && v == b.variant)
                return &b;
        return nullptr;
    };
    if (const auto* t = paramIn (findPort (type, variant), key))
        return t;
    if (! variant.empty())
        if (const auto* t = paramIn (findPort (type, ""), key))
            return t;
    if (mod && input && name == "pitch")
        return "The note to follow (orange): wire a Pitch Tracker here. Unwired, it follows the tuba's note by itself.";
    if (mod && input)
        return "Modulation in (0 to 1): wire an LFO, Env Follower or another orange outlet here to move " + name
             + ". Mod depth sets how far.";
    if (mod)
        return "Modulation out (0 to 1): wire it into an orange inlet to move another block's setting.";
    if (input)
        return index == 0 ? "The sound coming in, to be processed." : "Another sound coming in (" + name + ").";
    return index == 0 ? "The processed sound: wire it to the next block, a Mixer or an Output."
                      : "Another sound going out (" + name + ").";
}

} // namespace tubarig::descriptions
