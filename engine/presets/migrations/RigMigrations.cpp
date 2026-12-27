// SPDX-License-Identifier: GPL-2.0-or-later
#include "RigMigrations.h"

namespace tubarig::presets
{

const std::vector<Migration>& rigMigrations()
{
    static const std::vector<Migration> all {
        { 1, "tag the file with \"kind\": \"rig\"", rigV1ToV2 },
        { 2, "DJ Filter Sweep: low-pass left, high-pass right (flip Sweep and Mod depth)", rigV2ToV3 },
        { 3, "Filter SVF becomes its own type, Multimode Filter (JB LPF is the default Filter)", rigV3ToV4 },
        { 4, "dry outlet 0, wet outlet 1: Stutter and Looper swap; Delay, Granular and Octaver split (mix goes)", rigV4ToV5 },
        { 5, "drop variant names that repeat their type (Noise Gate, Env Follower; Pitch Shifter Two-tap, Bitcrusher Pitch-hold)", rigV5ToV6 },
        { 6, "LFO Classic Retrigger: Every/Once on a Retrig grid (Bar, Beat move there); Metronome bypass becomes Active off", rigV6ToV7 },
        { 7, "Delay JB is the default Delay: a Delay with no variant gets Digital", rigV7ToV8 },
        { 8, "every Delay takes JB's Feedback curve and Bar boost (old rigs: same gain, Bar boost 0; Dub's level into Out trim)", rigV8ToV9 },
        { 9, "Crossfade A/B: Fade mode becomes Fade A and Fade B (JB: A Linear, B Equal power)", rigV9ToV10 },
        { 10, "Env Follower: Source goes (a wired inlet is followed, else the tuba); cords one set to Tuba ignored go", rigV10ToV11 },
        { 11, "Drum Sampler becomes four Samplers (the factory samples are gone: the built-in sounds)", rigV11ToV12 },
        { 12, "Sampler Roll takes the shared note-length table (same lengths; Off is last)", rigV12ToV13 },
    };
    return all;
}

} // namespace tubarig::presets
