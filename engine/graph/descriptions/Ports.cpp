// SPDX-License-Identifier: GPL-2.0-or-later
// Canvas tooltips for the Rig blocks' inlets and outlets (see Descriptions.h). Ports not listed
// here get a text for their kind: the main sound in or out, a modulation inlet or outlet.
#include "Descriptions.h"

namespace tubarig::descriptions
{

namespace
{
const Param grOut { "out:gr", "Gain reduction (orange, 0 to 1 over 0 to 24 dB): how hard it is turning the sound down right now. "
                              "Wire it into a Gain's \"mod\" to duck something else." };
const Param sidechainIn { "in:sidechain", "Sidechain (optional): what it listens to instead of its input. Unwired, it listens "
                                          "to its input. Right-click this cord to turn latency compensation off: lookahead." };
const Param laneIn { "in:mod", "Modulation to record with the sound (orange, 0 to 1), e.g. the wobble, so a light can follow "
                               "it when it comes back. It doesn't change the sound. Unwired: nothing." };
const Param modOut { "out:out", "The wave (orange, 0 to 1). Wire it into an orange inlet: a filter's \"cutoff\", a Gain's \"mod\", a "
                                "Crossfade's \"mix\"..." };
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
        { "VFX Send", "", "", "",
          { { "in:audio", "A sound whose level the light follows (Floor, Top, Attack, Release)." },
            { "in:mod", "A modulation signal (orange, 0 to 1) the light follows as it is." } } },
        { "Filter", "", "", "",
          { { "in:env", "Envelope (orange, 0 to 1), e.g. an Env Follower: what Env amount follows. Unwired, it follows the "
                        "tuba's playing level." } } },
        { "Pitch Tracker", "", "", "",
          { { "in:in", "The sound to track: wire the Input here, before any effects. Unwired, it tracks the Input by itself." },
            { "out:pitch", "The note (orange, 0 to 1 = C0 to C6), held between notes: wire it into a \"pitch\" inlet. In another "
                           "orange inlet, higher notes push further." } } },
        { "LFO", "", "", "", { modOut } },
        { "Env Follower", "", "", "",
          { { "in:side", "Sidechain: a sound to follow instead of your playing. Unwired, it follows the tuba." },
            { "out:out", "How loud it is (orange, 0 to 1): wire it into an orange inlet to follow the level." } } },
        { "Env Window", "", "", "",
          { { "in:env", "An envelope (orange, 0 to 1), e.g. an Env Follower: used instead of the tuba's playing level. "
                        "Unwired, it follows the tuba." },
            { "in:gating", "Wire a Noise Gate's \"isGating\" here (1 = gate shut): holds the output at 0 (dry) between notes, "
                           "so each note starts dry. Unwired: no helper." },
            { "out:out", "The fade position (orange, 0 = dry, 1 = wet): wire it into a Crossfade's \"mix\" inlet, Fade mode JB, "
                         "dry on A and wet on B." } } },
        { "Mod Crossfade", "", "", "",
          { { "in:a", "Modulator A (orange, 0 to 1): what comes out at Position 0 %." },
            { "in:b", "Modulator B (orange, 0 to 1): what comes out at Position 100 %." },
            { "in:pos", "Moves Position (orange, 0 to 1 added to it): e.g. an Env Follower or an LFO." },
            { "in:mute", "Turns the result down (orange, 1 = silent): wire a Noise Gate's \"isGating\" here to stop the "
                         "modulation when you stop playing." },
            { "out:out", "The blend of \"a\" and \"b\" (orange, 0 to 1): wire it into an orange inlet." } } },
        { "Plugin", "", "", "",
          { { "in:sidechain", "Sidechain (optional): the sound the plugin's own sidechain or external input hears. Often you must turn "
                              "that on in the plugin's window. A plugin without one ignores it; unwired, it hears silence." },
            { "in:pitch", "Pitch (optional): the note an instrument plays when Notes is Tuba, from a Pitch Tracker for example. Unwired, it follows the main Input." } } },
        { "Script", "", "", "",
          { { "in:sidechain", "Sidechain (optional): what a script hears as its input \"sidechain\". One without that input ignores it; "
                              "unwired, it hears silence." },
            { "in:mod", "Modulation (orange, 0 to 1): what a script hears as its input \"mod\". One without that input ignores it; "
                        "unwired, it is 0." },
            { "in:pitch", "Pitch (optional): the note a script hears as its input \"pitch\", in Hz, from a Pitch Tracker for example. "
                          "Unwired, it follows the main Input." } } },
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
          { { "out:dry", "Dry (left): your sound, untouched (Delay send doesn't change it). Wire it AND \"wet\" (out2) onward." },
            { "out:wet", "Wet (right): only the echoes, at Out trim. Wire it AND \"dry\" (out1) onward." } } },
        { "Granular", "", "", "",
          { { "out:dry", "Dry (left): your sound, untouched (Delay send doesn't change it). Wire it AND \"wet\" (out2) onward." },
            { "out:wet", "Wet (right): only the grain cloud, at Out trim. Wire it AND \"dry\" (out1) onward." } } },
        { "Octaver", "", "", "",
          { { "out:dry", "Dry (left): your sound at Dry thru (-inf = off). Wire it AND \"wet\" (out2) onward." },
            { "out:wet", "Wet (right): only the octave sound, none of your dry. Wire it AND \"dry\" (out1) onward." } } },
        { "Stutter", "", "", "",
          { { "out:dry", "Dry (left): your sound, turned off while the repeats play (Dry mode Gated), or always on (Thru). "
                         "Wire it AND \"stutter\" (out2) onward." },
            { "out:stutter", "Wet (second): only the repeats (silent while not stuttering). Wire it AND \"dry\" (out1) onward, "
                             "or you lose them." },
            laneIn,
            { "out:mod dry", "What comes in at \"mod\" (in2, orange), off while the repeats play if Dry mode is Gated. Wire it AND \"mod wet\" (out4) onward." },
            { "out:mod wet", "The modulation of the repeats (orange), fading with each one. Wire it AND \"mod dry\" (out3) onward, to a "
                             "Looper's \"mod fx\" or a VFX Send." } } },
        { "Looper", "", "", "",
          { { "in:fx", "Effects placed before the looper: a Stutter's or Delay's wet outlet, with its \"dry\" wired to \"in\" (in1). You "
                       "always hear them, but any still sounding when you press record stay out of the loop until they have "
                       "gone quiet." },
            { "in:mod fx", "The same for modulation (orange): a Stutter's \"mod wet\", with its \"mod dry\" wired to \"mod\" (in2)." },
            { "out:dry", "Dry (left): your live sound, with everything from \"in\" and \"fx\". Wire it AND \"loop\" (out2) onward." },
            { "out:loop", "Wet (second): only the loop playing back. Wire it AND \"dry\" (out1) onward." },
            laneIn,
            { "out:mod dry", "\"mod\" (in2) and \"mod fx\" (in4) together, untouched (orange). Wire it AND \"mod wet\" (out4) onward." },
            { "out:mod wet", "The modulation recorded with the loop (orange), playing back with it. Wire it AND \"mod dry\" (out3) onward, "
                             "to a Stutter's \"mod\" or a VFX Send." } } },
        { "RissetDrop", "", "", "",
          { { "out:dry", "Dry (left): your sound, untouched (Dry mode Thru), or faded out while the drop plays (Gated). "
                         "Wire it AND \"wet\" (out2) onward." },
            { "out:wet", "Wet (right): only the accelerating loop (silent until you drop). Wire it AND \"dry\" (out1) "
                         "onward." } } },
        { "Sampler", "", "", "",
          { { "out:out", "The sample, in stereo." },
            { "out:env", "The level of what plays (orange, 0 to 1): wire a kick's into a Gain's \"mod\" to duck the tuba on "
                         "each kick." } } },
        { "Metronome", "", "", "",
          { { "out:out", "The clicks. Wire them to an Output on your headphone pair (3-4), so the audience doesn't hear "
                         "them." } } },
    };
    return t;
}

} // namespace tubarig::descriptions
