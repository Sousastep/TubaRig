// SPDX-License-Identifier: GPL-2.0-or-later
// Hover help: Modulation section (see Descriptions.h).
#include "Descriptions.h"

namespace tubarig::descriptions
{

void addModulation (std::vector<Block>& b)
{
    // Chorus
    b.push_back ({ "Chorus", "",
                   "", "",
                   { { "rate_hz", "How fast the chorus moves, in Hz." },
                     { "depth", "How much the chorus moves, in %: more = a deeper wobble." },
                     { "mix", "Blends the chorus with your sound. 50 % is the classic chorus." },
                     { "width", "How wide the stereo spread is, in %." } } });
    b.push_back ({ "Chorus", "BBD clock matrix",
                   "A gritty analog chorus like an Electric Mistress: a real bucket-brigade chip with its clock swept, "
                   "including its own aliasing.",
                   "sousa_fx_generator chorus_bbd_blep_clock_matrix (rated 5, the human's own).",
                   { { "clock_khz", "The chip's clock speed, in kHz. Lower = longer delay and gritty aliasing (try 6-8 kHz)." },
                     { "curve", "The shape of the clock's sweep (an RC curve), in %." },
                     { "feedback", "Feeds the chorus back into itself, in %, for a hollow flanger-like sound." },
                     { "recon_hz", "The filter after the chip, in Hz: lower = darker, smoother." } } });
    b.push_back ({ "Chorus", "Velvet ensemble",
                   "A wide, still ensemble with no sweep: sparse random echoes (velvet noise) make each side different.",
                   "sousa_fx_generator chorus_velvet_noise_ensemble (rated 5, the human's own).",
                   { { "rate_hz", "How fast the echoes shimmer, in Hz." },
                     { "depth", "How much the echoes shimmer, in %." },
                     { "length_ms", "How long the cloud of echoes lasts, in milliseconds." },
                     { "concentration", "How many echoes come early, in %: more = tighter, less = more diffuse." },
                     { "decay_db", "How much quieter the last echoes are than the first, in dB." },
                     { "width", "How different left and right are, in %." } } });
    b.push_back ({ "Chorus", "Juno",
                   "The classic lush synth chorus of the Roland Juno: bucket-brigade delays swept by triangle waves.",
                   "sousa_fx_generator chorus_bbd_compander_juno (rated 4, the human's own).",
                   { { "delay_ms", "The base delay, in milliseconds." },
                     { "mode", "Morphs from Juno mode I to mode I+II, in % (I+II is faster and deeper)." },
                     { "compand", "How much of the chip's compander colour (and its breathing), in %." },
                     { "warmth", "How much the circuit saturates, in %." } } });
    b.push_back ({ "Chorus", "Supersaw animator",
                   "Seven copies of your tuba, detuned like a JP-8000 supersaw, with a moving pulse-width on the middle one.",
                   "sousa_fx_generator chorus_supersaw_waveform_animator (rated 5, the human's own).",
                   { { "rate_hz", "How fast the voices move, in Hz." },
                     { "detune", "How far the outer voices are detuned, in cents. 30+ is a big supersaw." },
                     { "window_ms", "The size of the pieces the detuned copies are made of, in milliseconds." },
                     { "depth", "How much the middle voice's pulse-width moves, in %." },
                     { "width", "How far the voices spread left and right, in %." },
                     { "voices", "How loud the side voices are against the middle, in %. There is no separate dry mix." } } });
    b.push_back ({ "Chorus", "Wide ITD",
                   "A very wide chorus that plays with the tiny time differences between your ears. Best on headphones.",
                   "sousa_fx_generator chorus_psychoacoustic_hyperbolic_itd (rated 4, the human's own).",
                   { { "depth", "How far the copies move in time (the zone), in %." },
                     { "coupling", "How much the depth follows the rate, in %, keeping the movement in the ears' useful range." },
                     { "center_ms", "The centre delay, in milliseconds." },
                     { "width", "How far apart the left and right copies move, in %." },
                     { "blend", "Blends the moving copies with a steady one, in %." },
                     { "split", "100 %: the steady copy left and the moving one right." } } });

    // Tremolo
    b.push_back ({ "Tremolo", "",
                   "", "",
                   { { "rate_hz", "How fast it pulses, in Hz (when Sync is off)." },
                     { "depth", "How deep the pulses are, in %." },
                     { "subdiv", "The length of one pulse when Sync is on: 1/8 = two pulses per beat." } } });
    b.push_back ({ "Tremolo", "Classic",
                   "Pulses the volume up and down. Spread turns it into an autopan, moving the sound left and right.",
                   "Written for TubaRig.",
                   { { "shape", "0 % smooth sine, 50 % triangle, 100 % choppy square." },
                     { "width", "0 % = tremolo. 100 % = autopan: the sound moves between left and right." } } });
    b.push_back ({ "Tremolo", "Harmonic 2-band",
                   "A harmonic tremolo: the low and high parts of your note pump in turn, while the level stays. Follows your "
                   "pitch.",
                   "sousa_fx_generator harmonic_two_band_tremolo (rated 5, the human's own).",
                   { { "shape", "0 % smooth sine, 100 % choppy square." },
                     { "width", "Spreads the two bands left and right, in %." },
                     { "split", "Where low and high split, as a multiple of your note's pitch (f0)." } } });
    b.push_back ({ "Tremolo", "Harmonic 3-band",
                   "Three bands of your note's harmonics pulse in a rotation, so the colour moves while the level stays. "
                   "Follows your pitch.",
                   "sousa_fx_generator harmonic_triband_tremolo (rated 4, the human's own).",
                   { { "rotation", "How much the three bands take turns, in %." },
                     { "low_split", "Where low and mid split, as a multiple of your note's pitch (f0)." },
                     { "high_split", "Where mid and high split, as a multiple of your note's pitch (f0)." },
                     { "sub_hold", "Keeps the lowest band steady, in %, so the bass doesn't pulse." } } });

    // Flanger
    b.push_back ({ "Flanger", "",
                   "", "",
                   { { "feedback", "Feeds the sound back into itself, in %: stronger, more metallic notches. +/- change the "
                                   "colour." },
                     { "tone_hz", "Darkens the feedback above this frequency, in Hz." },
                     { "width", "How different left and right are, in %." } } });
    b.push_back ({ "Flanger", "Through-zero",
                   "The jet-plane flanger: two copies sweep past each other, so the effect passes right through zero.",
                   "sousa_fx_generator flanger_through_zero_jet (rated 5, the human's own).",
                   { { "sweep_ms", "How far the copies sweep apart, in milliseconds." },
                     { "rate_hz", "How fast it sweeps, in Hz." } } });
    b.push_back ({ "Flanger", "SSB",
                   "A flanger whose notches march steadily up or down, never turning back.",
                   "sousa_fx_generator flanger_ssb_shift (rated 5, the human's own).",
                   { { "shift_hz", "How fast the notches march, in Hz." },
                     { "direction", "Whether the notches march down or up." },
                     { "delay_ms", "The delay, in milliseconds: sets how close together the notches are." } } });
    b.push_back ({ "Flanger", "Barberpole",
                   "An endless flanger that seems to rise (or fall) forever, like a barber's pole.",
                   "sousa_fx_generator barberpole_comb_ssb_flanger (rated 4, the human's own).",
                   { { "rate_hz", "How fast it rises, in Hz. Negative values fall instead." },
                     { "center_ms", "The centre delay, in milliseconds." },
                     { "mode", "Blends two ways of making it endless: 0 % crossfaded sweeps, 100 % frequency shifting." },
                     { "warp", "Bends the notch spacing, in %." },
                     { "width", "Makes left and right move against each other, in %." } } });

    // Phaser
    b.push_back ({ "Phaser", "",
                   "", "",
                   { { "rate_hz", "How fast it sweeps, in Hz." },
                     { "feedback", "Feeds the sound back in, in %: deeper, more resonant notches." } } });
    b.push_back ({ "Phaser", "Allpass",
                   "The classic swirling phaser: notches sweep up and down through the sound.",
                   "sousa_fx_generator phaser_allpass_feedback (rated 5, the human's own).",
                   { { "notches", "How many notches (2-8). More = a deeper swirl." },
                     { "center_hz", "The middle of the sweep, in Hz." },
                     { "depth_oct", "How far the notches sweep, in octaves." },
                     { "width", "Offsets the left and right sweeps, in %." } } });
    b.push_back ({ "Phaser", "Harmonic-tracked",
                   "Notches that sit on chosen harmonics of the note you play, and follow your notes.",
                   "sousa_fx_generator phaser_harmonic_track (rated 5, the human's own).",
                   { { "lowest_partial", "The first harmonic to notch (1 = the note itself, 2 = an octave up)." },
                     { "partial_step", "Notch every harmonic (1), every other one (2), ..." },
                     { "notches", "How many harmonics to notch." },
                     { "notch_width", "How wide each notch is, as a fraction of your note's pitch." },
                     { "glide_ms", "How long the notches take to follow a new note, in milliseconds." },
                     { "depth_oct", "How far the notches slowly wobble, in octaves." } } });
    b.push_back ({ "Phaser", "Barberpole comb",
                   "Endless phasing in key: comb peaks on your note climb or fall forever. Its tail rings after you stop.",
                   "sousa_fx_generator barberpole_comb_phaser (rated 5, the human's own).",
                   { { "rate_hz", "How fast the peaks climb, in Hz. Negative values fall." },
                     { "comb_ratio", "The comb's length, in periods of your note." },
                     { "warp", "Bends the peak spacing, in %." },
                     { "width", "Spreads left and right, in %." },
                     { "mix", "Blends the effect with your sound." },
                     { "output_db", "The effect's level, in dB." },
                     { "subdiv", "The length of one climb when Sync is on." } } });

    // Rotary
    b.push_back ({ "Rotary", "",
                   "", "",
                   { { "vibrato", "0 % chorus (mixed with the dry sound), 100 % vibrato (only the pitch wobble)." } } });
    b.push_back ({ "Rotary", "Leslie",
                   "A spinning Leslie speaker: a horn and a drum rotate, with Doppler wobble. Speed goes from slow chorale to "
                   "fast tremolo, and spins up like a real motor.",
                   "sousa_fx_generator chorus_leslie_doppler_sdf (rated 5, the human's own).",
                   { { "speed", "How fast the rotors spin: 0 % slow chorale, 100 % fast tremolo. They speed up and slow down "
                                "gradually." },
                     { "depth", "How much pitch wobble the spinning horn adds, in %." },
                     { "dispersion", "How much the cabinet smears the sound, in %." },
                     { "am_depth", "How much the volume pulses as the rotors turn, in %." },
                     { "growl_db", "How much the amplifier growls, in dB." },
                     { "width", "How wide the cabinet sounds, in %." },
                     { "mix", "Blends the Leslie with your sound." } } });
    b.push_back ({ "Rotary", "Univibe",
                   "The throbbing Univibe of 60s guitar: a lamp and light cells sweep four phase stages.",
                   "sousa_fx_generator chorus_univibe_optical_throb (rated 5, the human's own).",
                   { { "rate_hz", "How fast it throbs, in Hz." },
                     { "depth", "How deep the throb is, in %." },
                     { "throb", "How much it sounds like the real circuit (uneven stages), in %." },
                     { "grit", "How much each stage distorts, in %." },
                     { "width", "Offsets left and right, in %." } } });
    b.push_back ({ "Rotary", "Scanner",
                   "The Hammond organ's scanner chorus and vibrato (C1-C3, V1-V3).",
                   "sousa_fx_generator chorus_hammond_scanner_lc (rated 4, the human's own).",
                   { { "scan_depth", "Depth from 1 to 3, like the Hammond's settings 1, 2 and 3." },
                     { "rate_hz", "How fast the scanner spins, in Hz." },
                     { "cutoff_hz", "How bright the scanner's delay line is, in Hz." },
                     { "ripple", "How uneven the delay line is, in %." },
                     { "width", "Offsets left and right, in %." } } });
}

} // namespace tubarig::descriptions
