// SPDX-License-Identifier: GPL-2.0-or-later
// Hover help: Drive and Sound design sections (see Descriptions.h).
#include "Descriptions.h"

namespace tubarig::descriptions
{

void addDrive (std::vector<Block>& b)
{
    // Overdrive: shared parameters
    b.push_back ({ "Overdrive", "",
                   "", "",
                   { { "drive_db", "How hard the sound is pushed into the distortion, in dB. More = more grit." },
                     { "emphasis_db", "Boosts the highs before the distortion and cuts them back after, in dB: + makes the "
                                      "grit brighter while low notes stay cleaner." },
                     { "mid_db", "Boosts or cuts the mids after the distortion, in dB." },
                     { "mid_hz", "The frequency Mid trim works on, in Hz." },
                     { "tone_hz", "Darkens the distortion above this frequency, in Hz." },
                     { "mix", "Blends the distortion with your clean sound. Lower keeps the tuba's body." },
                     { "mod_db", "How much the orange inlet \"drive\" (in2) adds to the drive, in dB. An Env Follower there makes drive "
                                 "that follows your playing." } } });
    b.push_back ({ "Overdrive", "Simper",
                   "A warm diode overdrive that stays about as loud as the clean tuba, with more bark on loud notes.",
                   "sousa_fx_generator simper_overdrive (rated 5).",
                   { { "gain_db", "The op-amp's gain into the diodes, in dB." },
                     { "tight_hz", "Cuts lows before the distortion, in Hz, so low notes stay tight instead of flubby." },
                     { "asym", "Makes the clipping uneven, in %, adding even harmonics (a tube-like warmth)." } } });
    b.push_back ({ "Overdrive", "Tape",
                   "A tape machine: soft saturation, a bump in the lows from the playback head, and gentle flutter.",
                   "Airwindows ToTape9 (MIT), ported from the C++.",
                   { { "drive_db", "How hard the sound hits the tape, in dB." },
                     { "tilt", "Tilts the tone toward the lows (-) or the highs (+), in %." },
                     { "shape", "Changes how the tape saturates, in %." },
                     { "flutter_ms", "How much the tape speed wobbles, in milliseconds. A little adds life; a lot sounds "
                                     "seasick." },
                     { "flutter_hz", "How fast the flutter wobbles, in Hz." },
                     { "bias", "The tape bias, in %: under-biased is grittier, over-biased is darker." },
                     { "head_bump", "How strong the playback head's low-end bump is, in %." },
                     { "head_hz", "Where the head bump sits, in Hz." },
                     { "clip_db", "How hard the sound hits the final soft clipper, in dB." } } });
    b.push_back ({ "Overdrive", "Triode",
                   "Tube preamp stages: hard notes make the next notes choke and bloom back, like a real amp.",
                   "sousa_fx_generator triode_bias_shift (rated 5, the human's own).",
                   { { "bias", "The tube's bias, from cold (0 %, spitty) to hot (100 %, smooth)." },
                     { "blocking_ms", "How long a hard note chokes the next ones, in milliseconds." },
                     { "stages", "How many tube stages in a row (1-3). More = more gain and saturation." } } });
    b.push_back ({ "Overdrive", "Transformer",
                   "An output transformer saturating: low notes break up first while high ones stay clean.",
                   "sousa_fx_generator transformer_flux_sat (rated 5, the human's own).",
                   { { "core_size", "The transformer's core size. Smaller saturates earlier." },
                     { "hysteresis", "How much the core 'remembers' (hysteresis), in %: more = a thicker, rounder breakup." },
                     { "primary_hz", "Below this frequency, in Hz, the transformer starts to thin out the lows." } } });
    b.push_back ({ "Overdrive", "Tube Screamer",
                   "The classic mid-hump overdrive: only the mids and highs are clipped, so the lows stay tight and clean.",
                   "sousa_fx_generator ts_feedback_diode_od (rated 4, the human's own).",
                   { { "bass_cut_hz", "Below this frequency, in Hz, the sound isn't clipped (it passes clean)." } } });
    b.push_back ({ "Overdrive", "Console",
                   "A mixing console's channel: subtle glue and colour, with a gentle built-in compressor.",
                   "JClones AC1 (MIT).",
                   { { "drive_db", "The input level into the console, in dB." },
                     { "level_drive_db", "How hard the level follower is driven, in dB." },
                     { "comp", "How much it compresses (1-10)." },
                     { "attack_ms", "How fast it reacts to loud notes, in milliseconds." },
                     { "release_ms", "How fast it lets go, in milliseconds." },
                     { "auto_gain", "Keeps the output level about the same as you change the settings." },
                     { "mode", "Two console models: AC1 and AC101." } } });
    b.push_back ({ "Overdrive", "Tape 2",
                   "Another tape machine, with six machine models, speed and tape type, and a level-dependent saturation.",
                   "JClones AC2 (MIT).",
                   { { "drive_db", "The input level into the tape, in dB." },
                     { "rolloff_hz", "The lowest frequency the machine passes, in Hz." },
                     { "bump", "How strong the low-end head bump is, in %." },
                     { "model", "Which tape machine is modelled." },
                     { "bias_db", "The tape bias, in dB: changes how it saturates." },
                     { "release_ms", "How fast the saturation recovers after loud notes, in milliseconds." },
                     { "speed", "Tape speed: 7.5, 15 or 30 inches per second. Faster is cleaner and brighter." },
                     { "eq", "Which tape EQ standard is used (IEC 1 or IEC 2)." },
                     { "tape", "Vintage or Modern tape formula." },
                     { "auto_gain", "Keeps the output level about the same as you change the settings." } } });

    // Distortion
    b.push_back ({ "Distortion", "",
                   "", "",
                   { { "drive_db", "How hard the sound is pushed into the distortion, in dB." },
                     { "mod_db", "How much the orange inlet \"drive\" (in2) adds to the drive, in dB." },
                     { "mix", "Blends the distortion with your clean sound." } } });
    b.push_back ({ "Distortion", "Rectifier sag",
                   "A tube power stage whose power supply droops on loud notes: spongy, compressing sustain.",
                   "sousa_fx_generator rectifier_sag (rated 5, the human's own).",
                   { { "sag", "How much the power supply droops on loud notes, in %." },
                     { "recovery_ms", "How fast the supply recovers, in milliseconds." } } });
    b.push_back ({ "Distortion", "RAT",
                   "The ProCo RAT pedal: a slow op-amp into hard-clipping diodes. Loud: trim the output.",
                   "sousa_fx_generator rat_slew_hardclip (rated 4, the human's own).",
                   { { "drive_db", "The RAT's Distortion knob, in dB." },
                     { "slew_v_us", "How fast the op-amp can move, in volts per microsecond. Lower = a softer, darker top." },
                     { "filter_hz", "The RAT's Filter knob: darkens the sound above this frequency, in Hz." } } });
    b.push_back ({ "Distortion", "High-gain amp",
                   "A metal amp: three gain stages and a bass / mid / treble stack. No speaker; add a Cab after it.",
                   "sousa_fx_generator highgain_cascade_amp (rated 4, the human's own).",
                   { { "drive_db", "The amp's gain, in dB." },
                     { "tight_hz", "Cuts lows before the gain stages, in Hz, so the distortion stays tight." },
                     { "bass_db", "The bass knob, in dB." },
                     { "mid_db", "The mid knob, in dB." },
                     { "treble_db", "The treble knob, in dB." } } });
    b.push_back ({ "Distortion", "Push-pull",
                   "A push-pull tube power amp; with low bias it gets the spitty, gated crossover distortion.",
                   "sousa_fx_generator pushpull_crossover (rated 4, the human's own).",
                   { { "bias", "The tubes' bias, in %. 0 % leaves a dead zone that spits and gates quiet sounds." },
                     { "mismatch", "How unequal the two tubes are, in %: adds even harmonics." },
                     { "neg_fb", "Negative feedback, in %: tightens and cleans up the amp." } } });
    b.push_back ({ "Distortion", "Heterodyne inverter",
                   "Distorts each of your note's first four harmonics on its own, and can flip or shift them: upside-down "
                   "harmonics.",
                   "sousa_fx_generator modal_heterodyne_inverter_dist (rated 5, the human's own).",
                   { { "drive_db", "How hard each harmonic is distorted, in dB." },
                     { "decay_ms", "How smoothly each harmonic is followed, in milliseconds." },
                     { "invert", "Flips the harmonics' order, in %: at 100 % the top ones become the bottom ones." },
                     { "shift_st", "Shifts the harmonics, in semitones." },
                     { "tilt", "Leans toward odd (-) or even (+) harmonics." } } });

    // Wavefolder
    b.push_back ({ "Wavefolder", "",
                   "", "",
                   { { "mix", "Blends the folded sound with your clean sound." } } });
    b.push_back ({ "Wavefolder", "Buchla 259",
                   "Folds the wave over on itself, like the Buchla 259 synth: rich, bright, singing harmonics. Loud: trim "
                   "the output.",
                   "sousa_fx_generator buchla259_parallel_wavefolder (rated 4, the human's own).",
                   { { "timbre_v", "How hard the wave is folded, in volts. More = brighter, more harmonics." },
                     { "mod_v", "How much the orange inlet \"fold\" (in2) adds to Timbre, in volts." },
                     { "symmetry_v", "Offsets the folding, in volts: adds even harmonics. Left and right move opposite ways." },
                     { "lowpass_hz", "Darkens the result above this frequency, in Hz." },
                     { "env_amount", "How much your playing level opens the folding, in %." },
                     { "wobble", "How much the symmetry wobbles in time with the bars, in %." } } });
    b.push_back ({ "Wavefolder", "Chebyshev",
                   "Morphs between a sine wavefolder and a shaper that adds chosen harmonics (Chebyshev polynomials).",
                   "sousa_fx_generator 12_adaa_chebyshev_wavefolder (rated 4, the human's own).",
                   { { "drive_db", "How hard the wave is folded, in dB." },
                     { "mod_db", "How much the orange inlet \"fold\" (in2) adds to the drive, in dB." },
                     { "fold_cheby", "0 % sine folder, 100 % Chebyshev shaper." },
                     { "asymmetry", "Makes it uneven, in %, adding even harmonics." },
                     { "sub_keep", "Keeps the lows below 95 Hz clean, in %." } } });
    b.push_back ({ "Wavefolder", "Liquid",
                   "Liquid bass: folds only the upper part of the sound, so the low end stays put. It swells in time with "
                   "the bars.",
                   "sousa_fx_generator adaa_fold_liquid (rated 4, the human's own).",
                   { { "drive_db", "How hard the upper band is folded, in dB." },
                     { "mod_db", "How much the orange inlet \"fold\" (in2) adds to the drive, in dB." },
                     { "bias", "Makes the folding uneven, in %, adding even harmonics." },
                     { "keytrack", "Eases the folding on high notes, in %, so they don't get harsh." },
                     { "bar_swell", "How much the folding swells in time with the bars, in %." },
                     { "swell_div", "How many swells per cycle." },
                     { "xover_hz", "Below this frequency, in Hz, the sound isn't folded." } } });

    b.push_back ({ "Bitcrusher", "Pitch-hold",
                   "Lo-fi crunch: fewer bits and a stepped sample rate locked to your note, so it stays in tune.",
                   "sousa_fx_generator bitcrush_pitch_hold (rated 4, the human's own).",
                   { { "bits", "How many bits are kept (1-16). Fewer = crunchier." },
                     { "mod_bits", "How many bits the orange inlet \"crush\" (in2) adds or removes." },
                     { "mix", "Blends the crushed sound with your clean sound." },
                     { "hold_hz", "The sample rate when Pitch lock is off, in Hz. Lower = more aliasing." },
                     { "pitch_ratio", "With Pitch lock on: the sample rate as a multiple of your note (x)." },
                     { "pitch_lock", "Locks the sample rate to your note, so the aliasing is in tune." } } });
    b.push_back ({ "Cab", "Speaker excursion",
                   "A guitar speaker cabinet: put it after a High-gain amp. Loud low notes push the cone until it flubs.",
                   "sousa_fx_generator cab_speaker_excursion (rated 5, the human's own).",
                   { { "resonance_hz", "The speaker's lowest resonance, in Hz." },
                     { "excursion_db", "How far loud notes push the cone, in dB. More = more flub on low notes." },
                     { "breakup_hz", "Where the cone starts to break up and roll off, in Hz." },
                     { "closed", "Closed back (100 %, more bass thump) or open back (0 %)." },
                     { "mic_hz", "How far off-axis the mic is: darkens above this frequency, in Hz." },
                     { "mix", "Blends the cab with the sound before it." } } });

    b.push_back ({ "PD Shaper", "Quadrature Chebyshev",
                   "Adds harmonics 2-6 to your sound and lets you set their balance and phase. Angle changes the waveshape at "
                   "the same brightness.",
                   "sousa_fx_generator quadrature_chebyshev_shaper (rated 5, the human's own).",
                   { { "drive_db", "How strong the upper harmonics are, in dB." },
                     { "even", "How much of the even harmonics (2, 4, 6), in %." },
                     { "odd", "How much of the odd harmonics (3, 5), in %." },
                     { "tilt", "Balances low against high harmonics, in %." },
                     { "angle_deg", "Rotates the harmonics' phases, in degrees: changes the waveshape, not the brightness." },
                     { "spin", "Keeps the angle turning, in time with the bars, for a swirl." },
                     { "spread", "Puts left and right a quarter turn apart, in %." },
                     { "mod_depth", "How far the orange inlet \"phase\" (in2) turns the angle, in half-turns (pi)." },
                     { "mix", "Blends the shaper with your clean sound." } } });
}

} // namespace tubarig::descriptions
