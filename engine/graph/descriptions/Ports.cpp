// SPDX-License-Identifier: GPL-2.0-or-later
// Canvas tooltips for the Rig blocks' inlets and outlets (see Descriptions.h). Ports not listed
// here get a text for their kind: the main sound in or out, a modulation inlet or outlet.
#include "Descriptions.h"

namespace tubarig::descriptions
{

namespace
{
const Param grOut { "out:gr", "Gain reduction (orange, 0 to 1 over 0 to 24 dB): how hard it is turning the sound down right now. "
                              "Wire it into a Gain's mod inlet to duck something else." };
const Param sidechainIn { "in:sidechain", "Sidechain (optional): what it listens to instead of its input. Unwired, it listens "
                                          "to its input. Right-click this cord to turn latency compensation off: lookahead." };
const Param modOut { "out:out", "The wave (orange, 0 to 1). Wire it into an orange inlet: a filter's cutoff, a Gain's mod, a "
                                "Crossfade's mix..." };
} // namespace

const std::vector<Block>& portEntries()
{
    static const std::vector<Block> t {
        { "Input", "", "", "", { { "out:out", "Your tuba from the interface input: wire it into the first effect." } } },
        { "Output", "", "", "", { { "in:in", "Whatever is wired here goes to this pair of device outputs." } } },
        { "Gain", "", "", "",
          { { "in:mod", "Modulation in (orange, 0 to 1): turns the level down or up by Mod depth. An LFO here makes tremolo, an "
                        "Env Follower ducking or swells." } } },
        { "Crossover", "", "", "",
          { { "out:low", "The low band: everything below Frequency." },
            { "out:mid", "The mid band: between Frequency and High frequency." },
            { "out:high", "The high band: everything above the (highest) split." } } },
        { "Mixer", "", "", "",
          { { "in:in 1", "Mixer inlet 1, with its own Level 1 and Pan 1." },
            { "in:in 2", "Mixer inlet 2, with its own Level 2 and Pan 2." },
            { "in:in 3", "Mixer inlet 3, with its own Level 3 and Pan 3." },
            { "in:in 4", "Mixer inlet 4, with its own Level 4 and Pan 4." },
            { "out:out", "All four inlets mixed, in stereo." } } },
        { "Crossfade", "", "", "",
          { { "in:a", "Sound A: what you hear at position 0 %." },
            { "in:b", "Sound B: what you hear at position 100 %." },
            { "in:mix", "Modulation in (orange, 0 to 1): moves the fade toward B by Mod depth." },
            { "out:out", "The blend of A and B, in stereo." } } },
        { "LFO", "", "", "", { modOut } },
        { "Env Follower", "", "", "",
          { { "in:side", "Sidechain: the sound to follow when Source is Sidechain (ignored when Source is Tuba)." },
            { "out:out", "How loud it is (orange, 0 to 1): wire it into an orange inlet to follow your playing." } } },
        { "Env Window", "", "", "",
          { { "in:env", "An envelope (orange, 0 to 1), e.g. an Env Follower: used instead of the tuba's playing level. "
                        "Unwired, it follows the tuba." },
            { "in:gating", "Wire a Noise Gate's isGating here (1 = gate shut): holds the output at 0 (dry) between notes, "
                           "so each note starts dry. Unwired: no helper." },
            { "out:out", "The fade position (orange, 0 = dry, 1 = wet): wire it into a Crossfade's mix inlet, Fade mode JB, "
                         "dry on A and wet on B." } } },
        { "Mod Crossfade", "", "", "",
          { { "in:a", "Modulator A (orange, 0 to 1): what comes out at Position 0 %." },
            { "in:b", "Modulator B (orange, 0 to 1): what comes out at Position 100 %." },
            { "in:pos", "Moves Position (orange, 0 to 1 added to it): e.g. an Env Follower or an LFO." },
            { "out:out", "The blend of a and b (orange, 0 to 1): wire it into an orange inlet." } } },
        { "Compressor", "", "", "", { sidechainIn, grOut } },
        { "Limiter", "", "", "", { sidechainIn, grOut } },
        { "Transient Shaper", "", "", "",
          { sidechainIn,
            { "out:gr", "How much it is cutting right now (orange, 0 to 1 over 0 to 24 dB). Only the cuts, not the boosts." } } },
        { "Noise Gate", "", "", "",
          { sidechainIn,
            { "out:isGating", "1 while the gate is shut, 0 while it is open (orange): wire it in for a \"when I stop "
                              "playing\" move." } } },
        { "Delay", "", "", "",
          { { "out:dry", "Dry (left): your sound, untouched (Delay send doesn't change it). Wire it AND the wet outlet onward." },
            { "out:wet", "Wet (right): only the echoes, at Out trim. Wire it AND the dry outlet onward." } } },
        { "Granular", "", "", "",
          { { "out:dry", "Dry (left): your sound, untouched (Delay send doesn't change it). Wire it AND the wet outlet onward." },
            { "out:wet", "Wet (right): only the grain cloud, at Out trim. Wire it AND the dry outlet onward." } } },
        { "Octaver", "", "", "",
          { { "out:dry", "Dry (left): your sound at Dry thru (-60 dB = off). Wire it AND the wet outlet onward." },
            { "out:wet", "Wet (right): only the octave sound, none of your dry. Wire it AND the dry outlet onward." } } },
        { "Stutter", "", "", "",
          { { "out:dry", "Dry (left): your sound, turned off while the repeats play (Dry mode Gated), or always on (Thru). "
                         "Wire it AND the stutter outlet onward." },
            { "out:stutter", "Wet (right): only the repeats (silent while not stuttering). Wire it AND the dry outlet onward, "
                             "or you lose them." } } },
        { "Looper", "", "", "",
          { { "out:dry", "Dry (left): your live sound, untouched. Wire it AND the loop outlet onward." },
            { "out:loop", "Wet (right): only the loop playing back. Wire it AND the dry outlet onward." } } },
        { "RissetDrop", "", "", "",
          { { "out:dry", "Dry (left): your sound, untouched (Dry mode Thru), or faded out while the drop plays (Gated). "
                         "Wire it AND the wet outlet onward." },
            { "out:wet", "Wet (right): only the accelerating loop (silent until you drop). Wire it AND the dry outlet "
                         "onward." } } },
        { "Drum Sampler", "", "", "",
          { { "out:out", "The drums, in stereo." },
            { "out:kick", "The kick drum's level (orange, 0 to 1): wire it into a Gain's mod inlet to duck the tuba on each "
                          "kick." } } },
        { "Metronome", "", "", "",
          { { "out:out", "The clicks. Wire them to an Output on your headphone pair (3-4), so the audience doesn't hear "
                         "them." } } },
    };
    return t;
}

} // namespace tubarig::descriptions
