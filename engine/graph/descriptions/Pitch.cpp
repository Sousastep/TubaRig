// SPDX-License-Identifier: GPL-2.0-or-later
// Hover help: Pitch & synth section (see Descriptions.h).
#include "Descriptions.h"

namespace tubarig::descriptions
{

void addPitch (std::vector<Block>& b)
{
    b.push_back ({ "Pitch Tracker", "",
                   "Finds the note you play and sends it out as an orange signal for any \"pitch\" inlet. Select it "
                   "and the Inspector shows the note, how sure it is and your level. A square beside its box flashes on each "
                   "tongued note.",
                   "Port of tuba_freq_tracker_v3 from sousa_fx_generator pitch_lab (rated 5): a lag-adaptive sliding NSDF "
                   "(after McLeod & Wyvill).",
                   {} });

    // Octaver
    b.push_back ({ "Octaver", "",
                   "", "",
                   { { "dry_db", "Dry thru: how loud your own sound is on \"dry\" (out1), in dB (-inf = off). \"wet\" (out2) "
                                 "isn't affected." },
                     { "trim_out", "How loud the octave sound is (\"wet\", out2), in dB. \"dry\" (out1) isn't affected." },
                     { "bypass", "Off: \"dry\" (out1) plays your sound at full level and \"wet\" (out2) goes quiet." } } });
    b.push_back ({ "Octaver", "Sub",
                   "Synth notes one and two octaves below what you play (and a 12th above), following your pitch: huge sub "
                   "bass. Two outlets: your sound (\"dry\") and the synth (\"wet\").",
                   "Written for TubaRig (uses the tuba pitch tracker).",
                   { { "sub1_db", "Level of the note one octave down, in dB. -inf = off." },
                     { "sub2_db", "Level of the note two octaves down, in dB. -inf = off." },
                     { "twelfth_db", "Level of the note an octave and a fifth up (a 12th), in dB. -inf = off." },
                     { "shape", "0 % smooth sine, 100 % buzzy square (synth bass)." },
                     { "tone_hz", "Darkens the synth notes above this frequency, in Hz." },
                     { "glide_ms", "How long the synth notes slide to a new pitch, in milliseconds." } } });
    b.push_back ({ "Octaver", "Sideband growl",
                   "A growling sub and multiphonic effect: frequency modulation of your own sound adds sidebands below and "
                   "above. Two outlets: your sound (\"dry\") and the growl (\"wet\").",
                   "sousa_fx_generator sideband_sub_growl (rated 5, the human's own).",
                   { { "cm_ratio", "The ratio of the carrier to the modulator: sets which sideband notes appear." },
                     { "index", "How strong the modulation is: more = more sidebands and growl. Opens as you play louder." },
                     { "low_high", "-100 % only the lower sidebands (subs), +100 % only the upper ones." },
                     { "odd_even", "Leans toward odd (-) or even (+) sidebands: hollow or full." },
                     { "bar_morph", "How much the sound morphs in time with the bars, in %." },
                     { "morph_div", "How many morphs per bar." },
                     { "dry_db", "Dry thru: your own sound on \"dry\" (out1), in dB (-inf = off). It is phase-matched to the "
                                 "growl, so the two blend without hollowness." },
                     { "out_gain_db", "The growl's level (\"wet\", out2), in dB." } } });
    b.push_back ({ "Octaver", "Octave-up fuzz",
                   "A classic octave-up fuzz: rectifies the sound (an octave higher) and fuzzes it. Two outlets: your sound "
                   "(\"dry\") and the fuzz (\"wet\").",
                   "sousa_fx_generator octave_fwr_fuzz (rated 4, the human's own).",
                   { { "octave_pct", "0 % half-wave (keeps the note), 100 % full-wave (strong octave up)." },
                     { "track_ratio", "A lowpass follows your note at this multiple (x), to tame the fuzz." },
                     { "fixed_hz", "The pitch it assumes when it can't hear a note, in Hz." },
                     { "fuzz_db", "How much fuzz, in dB." },
                     { "output_db", "The fuzz's level (\"wet\", out2), in dB." } } });

    b.push_back ({ "Fundamental", "",
                   "Fills in the bottom of your note: measures its fundamental and adds a sine at the same pitch, in phase with "
                   "it, to bring it up to Target. Never louder than the sound itself, so it stops with the note. Put it in line, after the "
                   "filters and EQ.",
                   "Written for TubaRig; phase lock from tuba_freq_tracker_v3 (the human's own, rated 5).",
                   { { "target_db", "The level the fundamental is brought up to, in dB. One already louder is left alone." },
                     { "max_boost_db", "The most it may raise the fundamental, in dB. Lower is safer near loud speakers; too low and "
                                       "the lowest notes don't reach Target." },
                     { "follow", "How much Target follows your playing: 0 % = the same bottom however softly you play, 100 % = soft "
                                 "notes get as much less. Playing at -18 dB peak or louder gets all of it." },
                     { "speed_ms", "How fast the sine comes up when the bottom is weak, in ms (it always backs off in 10). Fast fills "
                                   "the dips of a wobble too, for a steady sub under it. Slow (500+) leaves the wobble in." },
                     { "lowest_hz", "Notes below this get no sine (it fades out over 3 semitones), in Hz. Raise it if your speakers "
                                    "can't play that low." } } });

    // Pitch Shifter
    b.push_back ({ "Pitch Shifter", "",
                   "", "",
                   { { "mix", "Blends the shifted voices with your sound. At 50 % both are heard about equally." },
                     { "width", "Spreads the voices left and right, in %." },
                     { "fallback_hz", "The pitch it assumes before it hears a note, in Hz." },
                     { "drift_cents", "A slow random detune of the voice, in cents, so it sounds less robotic." } } });
    b.push_back ({ "Pitch Shifter", "Microshift",
                   "A doubler: copies of your sound tuned a few cents up and down, for a wide, thick tone.",
                   "sousa_fx_generator harmonizer_minishift_doubler (rated 5, the human's own).",
                   { { "detune_cents", "How far each side is detuned, in cents (100 cents = a semitone)." },
                     { "pre_delay_ms", "Delays the copies a little, in milliseconds, for more width." },
                     { "motion", "How much the detune slowly breathes, in %." } } });
    b.push_back ({ "Pitch Shifter", "Interval",
                   "Adds a second voice a fixed interval above or below you: +7 = a fifth up, -12 = an octave down.",
                   "sousa_fx_generator harmonizer_psola_interval (rated 4, the human's own).",
                   { { "interval", "The interval, in semitones: +7 a fifth up, +12 an octave up, -12 an octave down." },
                     { "grain_smooth", "Smooths the joins between the small pieces it is made of, in %." } } });
    b.push_back ({ "Pitch Shifter", "Scale harmonizer",
                   "Adds one or two voices that stay in a key: thirds and fifths that follow the scale as you play.",
                   "sousa_fx_generator harmonizer_scale_degree (rated 4, the human's own).",
                   { { "key", "The key of the scale (the note it starts on)." },
                     { "mode", "The scale: Major, Minor, Dorian, Mixolydian or Harmonic minor." },
                     { "degree", "Voice 1, in scale steps above your note: 3rd = a third up in the key." },
                     { "degree2", "Voice 2, in scale steps above your note. Off = one voice only." },
                     { "glide_ms", "How long the voices slide to a new note, in milliseconds." },
                     { "tuning", "Equal: like a piano. Just: pure intervals that ring smoother." } } });
    b.push_back ({ "Pitch Shifter", "Two-tap",
                   "Shifts your whole sound up or down by up to two octaves.",
                   "Written for TubaRig (pitch-synchronous two-tap delay shifter).",
                   { { "semitones", "How far to shift, in semitones: +12 an octave up, -12 an octave down." },
                     { "fine_cents", "Fine tuning, in cents (100 cents = a semitone)." },
                     { "window_ms", "The size of the pieces it uses when it can't hear a pitch, in milliseconds." },
                     { "mix", "Blends the shifted sound with yours. 100 % = only shifted." } } });

    // Freq Shifter
    b.push_back ({ "Freq Shifter", "",
                   "", "",
                   { { "mix", "Blends the shifted sound with yours. 100 % = only shifted." },
                     { "mod_depth", "How far the orange inlet \"shift\" (in2) moves the shift, in Hz." } } });
    b.push_back ({ "Freq Shifter", "Bode SSB",
                   "Moves every frequency by the same number of Hz, so harmonics stop lining up: metallic, barber-pole, "
                   "inharmonic sounds.",
                   "sousa_fx_generator 11_bode_ssb_freq_shifter (rated 5, the human's own).",
                   { { "shift_hz", "How far to shift, in Hz. Small values (a few Hz) give a slow phasing swirl." },
                     { "f0_track", "How much the shift scales with the note you play, in %." },
                     { "up_down", "-100 % only shifted down, +100 % only up, 0 = both (split left and right)." } } });
    b.push_back ({ "Freq Shifter", "Space shift",
                   "A frequency shift tied to your note (a fraction of its pitch): bell-like, spacey bass.",
                   "sousa_fx_generator ssb_space_shift (rated 5, the human's own).",
                   { { "interval", "How far to shift, as a fraction of your note's pitch (f0)." },
                     { "direction", "Shift down or up. Up moves twice the fraction." },
                     { "glide", "How slowly the shift follows a new note, in %." },
                     { "feedback", "Feeds the shifted sound back in, in %, for more rings." },
                     { "out_gain_db", "The output level, in dB." } } });

    // Tuba Synth
    b.push_back ({ "Tuba Synth", "Reese",
                   "A Reese bass synth that plays your notes: three saw waves, two detuned by pure (5-limit) intervals, for "
                   "the wide dubstep shimmer.",
                   "sousa_fx_generator reese_liquid_5limit (rated 5, the human's own).",
                   { { "detune", "How far apart the saws are: it snaps to pure comma ratios (unison, 81/80, 128/125, 25/24, 16/15)." },
                     { "motion", "How much a slow wave darkens the tone and back, in %." },
                     { "motion_hz", "How fast that slow wave moves, in Hz (when Sync is off)." },
                     { "tone_hz", "Darkens the synth above this frequency, in Hz. 1500 = deep dubstep." },
                     { "glide_ms", "How long the synth slides to a new note, in milliseconds." },
                     { "stereo", "Spreads the detuned saws left and right, in %." },
                     { "mix", "Blends the synth with your tuba. 100 % = only the synth." },
                     { "subdiv", "The length of one motion cycle when Sync is on." } } });
    b.push_back ({ "Tuba Synth", "VPS orbit",
                   "A talking, liquid synth voice that plays your notes; its formant (vowel) circles around.",
                   "sousa_fx_generator vps_liquid_orbit (rated 5, the human's own): vector phaseshaping synthesis.",
                   { { "inflect_x", "Where the waveform bends sideways: changes the tone colour." },
                     { "inflect_y", "How high the formant (vowel peak) sits above the note: higher = brighter, more vocal." },
                     { "orbit", "How far the formant circles around, in %. 0 freezes the vowel." },
                     { "orbit_rate", "How many orbits per bar, at the toolbar tempo." },
                     { "lissajous", "The shape of the orbit's path: 1 a circle, more = loops." },
                     { "tone_hz", "Darkens the synth above this frequency, in Hz." },
                     { "mix", "Blends the synth with your tuba. 100 % = only the synth." } } });
}

} // namespace tubarig::descriptions
