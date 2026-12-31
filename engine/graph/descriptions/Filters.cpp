// SPDX-License-Identifier: GPL-2.0-or-later
// Hover help: EQ & filters section (see Descriptions.h).
#include "Descriptions.h"

namespace tubarig::descriptions
{

void addFilters (std::vector<Block>& b)
{
    b.push_back ({ "EQ", "",
                   "Shapes the tone: cut rumble, boost or cut lows, mids and highs. A high-pass, low shelf, three bells, high "
                   "shelf and low-pass.",
                   "RBJ Audio EQ Cookbook biquads (yup_dsp), with smoothed controls; written for TubaRig.",
                   { { "hp_on", "Switches on the high-pass filter, which removes everything below HP freq." },
                     { "hp_hz", "The high-pass frequency, in Hz: below it the sound is cut. 30-40 Hz removes rumble only." },
                     { "hp_24db", "Makes the high-pass steeper: 24 instead of 12 dB per octave." },
                     { "ls_hz", "Where the low shelf works, in Hz: it boosts or cuts everything below this." },
                     { "ls_gain_db", "How much the low shelf boosts (+) or cuts (-) the lows, in dB." },
                     { "ls_q", "The shape of the low shelf's corner: higher makes a small bump at the edge." },
                     { "b1_hz", "The centre of bell 1, in Hz. 200-300 Hz is where a tuba gets muddy." },
                     { "b1_gain_db", "How much bell 1 boosts (+) or cuts (-) around its frequency, in dB." },
                     { "b1_q", "How narrow bell 1 is. Low Q = broad and gentle, high Q = a narrow spike or notch." },
                     { "b2_hz", "The centre of bell 2, in Hz. 700-1000 Hz adds bark and presence." },
                     { "b2_gain_db", "How much bell 2 boosts (+) or cuts (-) around its frequency, in dB." },
                     { "b2_q", "How narrow bell 2 is. Low Q = broad and gentle, high Q = a narrow spike or notch." },
                     { "b3_hz", "The centre of bell 3, in Hz. 2-3 kHz adds edge and clarity." },
                     { "b3_gain_db", "How much bell 3 boosts (+) or cuts (-) around its frequency, in dB." },
                     { "b3_q", "How narrow bell 3 is. Low Q = broad and gentle, high Q = a narrow spike or notch." },
                     { "hs_hz", "Where the high shelf works, in Hz: it boosts or cuts everything above this." },
                     { "hs_gain_db", "How much the high shelf boosts (+) or cuts (-) the highs, in dB." },
                     { "hs_q", "The shape of the high shelf's corner: higher makes a small bump at the edge." },
                     { "lp_on", "Switches on the low-pass filter, which removes everything above LP freq." },
                     { "lp_hz", "The low-pass frequency, in Hz: above it the sound is cut (darker)." },
                     { "lp_24db", "Makes the low-pass steeper: 24 instead of 12 dB per octave." } } });

    // Filter
    b.push_back ({ "Filter", "",
                   "", "",
                   { { "cutoff_hz", "Where the filter starts cutting, in Hz. Sweep it to hear the classic wah-like filter move." },
                     { "pitch_track", "Blends the cutoff from the Cutoff knob (0 %) to the note you play plus Track offset (100 %), so "
                                      "every note gets the same tone. Between: it follows partly, e.g. 50 % = half as far." },
                     { "track_offset", "With Pitch track up: how far above (+) or below (-) your note the cutoff sits, in octaves. "
                                       "0 = on the note, 1 = the 2nd harmonic, 1.58 = the 3rd, 2 = the 4th." },
                     { "glide_ms", "With Pitch track up: how long the cutoff takes to slide to a new note, in milliseconds. 20 = "
                                   "quick, 100 and more = a slow acid-bass slide." },
                     { "resonance", "Boosts the sound right at the cutoff, in %: higher = a sharper, whistling, vocal peak." },
                     { "drive_db", "Pushes the sound into the filter harder, in dB, for grit. Quiet notes stay clean." },
                     { "env_amount", "How far your playing level moves the cutoff, in octaves. + opens it when you play loud. Wire an "
                                     "Env Follower into \"env\" (in3) to use that instead." },
                     { "mod_depth", "How far the orange inlet \"cutoff\" (in2) moves the cutoff, in octaves. Wire an LFO there for a wobble." },
                     { "mix", "Blends the filtered sound with the untouched one. 100 % = only filtered." },
                     { "width", "Spreads the filter in stereo (a second copy tuned higher on the sides), in %. Mono stays the "
                                "plain filter." },
                     { "bass_suck", "Tames resonance on low cutoffs, in %: as the cutoff falls from 400 to 100 Hz the peak eases "
                                    "away, so low notes don't boom. 0 % = full resonance everywhere." },
                     { "res_comp", "What resonance does to the level, in %. 0 % = the lows stay put and the peak grows; 100 % = "
                                   "the peak stays at 0 dB and the lows drop (the classic ladder bass loss)." },
                     { "comp_source", "Which resonance Res comp follows, in %. 0 %: after Bass suck, so the lows come back "
                                      "up on low cutoffs. 100 %: before it, so the level stays put. Between: a blend." } } });
    b.push_back ({ "Filter", "Dual-SVF",
                   "A rounder, more vocal low-pass: two filter sections in one saturating loop, like Octave's CAT synth.",
                   "sousa_fx_generator lp_cat_dual_svf_ladder (rated 5, the human's own).",
                   { { "damping", "How damped the two sections are. Lower = more vocal and resonant; 1.06 is the original CAT." } } });
    b.push_back ({ "Filter", "OTA",
                   "A four-pole synth filter whose Shape morphs from a steep low-pass to band-pass and high-pass.",
                   "sousa_fx_generator lp_pole_mixing_ota (rated 5, the human's own).",
                   { { "shape", "Morphs the filter type: 0 % steep low-pass (LP4), then LP2, BP2, and 100 % high-pass (HP2)." } } });
    b.push_back ({ "Filter", "Sallen-Key",
                   "A screaming 12 dB filter modelled on the Korg35 / MS-20: past 80 % resonance with drive up, it screams.",
                   "sousa_fx_generator lp_korg35_sallen_key (rated 4, the human's own).", {} });
    b.push_back ({ "Filter", "JB LPF",
                   "A smooth 24 dB low-pass inspired by the Moog MF-101S, voiced for low brass: the resonance backs off on "
                   "low cutoffs (Bass suck) and its peak can be held at 0 dB (Res comp).",
                   "jb.lpf.gendsp (Max gen~, the human's own): two Cytomic SVF stages in series; ported for TubaRig.", {} });
    b.push_back ({ "Multimode Filter", "",
                   "A clean synth filter: low-pass, band-pass, high-pass or notch, with resonance. Patch an LFO into its "
                   "orange inlet \"cutoff\" (in2) for wobble bass.",
                   "TPT (zero-delay-feedback) state-variable filter after Zavalishin, The Art of VA Filter Design; written "
                   "for TubaRig.",
                   { { "cutoff_hz", "Where the filter starts cutting, in Hz. Sweep it to hear the classic wah-like filter move." },
                     { "resonance", "Boosts the sound right at the cutoff, in %: higher = a sharper, whistling, vocal peak." },
                     { "drive_db", "Pushes the sound into the filter harder, in dB, for grit. Quiet notes stay clean." },
                     { "env_amount", "How far your playing level moves the cutoff, in octaves. + opens it when you play loud." },
                     { "mod_depth", "How far the orange inlet \"cutoff\" (in2) moves the cutoff, in octaves. Wire an LFO there for a wobble." },
                     { "mix", "Blends the filtered sound with the untouched one. 100 % = only filtered." },
                     { "mode", "LP keeps the lows (darker), BP keeps a band, HP keeps the highs (thinner), Notch removes a band." },
                     { "slope", "12 dB is gentle, 24 dB cuts twice as steeply." } } });
    b.push_back ({ "DJ Filter", "",
                   "", "",
                   { { "mod_depth", "How far the orange inlet \"sweep\" (in2) moves the sweep, in %. + pushes toward the high-pass, - toward "
                                    "the low-pass." } } });
    b.push_back ({ "DJ Filter", "Sweep",
                   "One knob filter, like a DJ mixer: turn left to darken the sound, right to thin it out, the middle is "
                   "untouched.",
                   "Written for TubaRig.",
                   { { "sweep", "Left (-): a low-pass that darkens, down to 80 Hz. Right (+): a high-pass that thins, up to "
                                "5 kHz. The middle 5 % is dry." },
                     { "resonance", "Adds a peak at the filter's edge, in %, for a sharper sweep." } } });
    b.push_back ({ "DJ Filter", "JB",
                   "One knob DJ filter voiced for tuba: left darkens, right thins, the middle is untouched. The resonance "
                   "builds as you turn, more on the high-pass side.",
                   "jb.filtersweepstereo.rnbopat (Max/RNBO, the human's own): parallel TPT SVF low-pass and high-pass; "
                   "ported for TubaRig.",
                   { { "sweep", "Left (-): a low-pass from 5.2 kHz down to 20 Hz. Right (+): a high-pass from 20 Hz up to "
                                "5.2 kHz. The middle 2 % is dry; the filter fades in by 20 %." },
                     { "resonance", "How much the resonance builds as you sweep, in %. 0 % = none, 50 % = the original patch, "
                                    "100 % = extra bite." },
                     { "bass_suck", "Eases the low-pass resonance away as its cutoff falls from 400 to 100 Hz, so low notes "
                                    "don't boom, in %." } } });
    b.push_back ({ "Phase Rotator", "",
                   "Turns the phase across the spectrum without changing loudness (a 2nd-order allpass). Evens out "
                   "lopsided brass waveforms before drive or limiting, so peaks drop and they clip more evenly.",
                   "phaserotate_gendsp.txt (Max gen~, the human's own): a Cytomic SVF allpass; ported for TubaRig.",
                   { { "freq_hz", "Where the phase flips 180 degrees, in Hz. 220 Hz suits low brass." },
                     { "q", "How sharp the phase turn is (0.5-20.5). Low Q spreads it over many octaves; high Q gathers it "
                            "close around Freq." } } });

    // Formant
    b.push_back ({ "Formant", "",
                   "", "",
                   { { "vowel", "Which vowel it says: 0 % U (oo), 50 % O (oh), 100 % I (ee)." },
                     { "shift_st", "Moves all the vowel's peaks up or down, in semitones: smaller or bigger 'mouth'." },
                     { "resonance", "How strong and narrow the vowel peaks are, in %." },
                     { "env_amount", "How much your playing level moves the vowel, in %: + opens toward I when you play loud." },
                     { "mod_depth", "How far the orange inlet \"vowel\" (in2) moves the vowel, in %. An LFO there makes the 'yoi' wobble." },
                     { "mix", "Blends the vowel sound with the untouched one. 100 % = only filtered." },
                     { "width", "Spreads the sound in stereo, in %." } } });
    b.push_back ({ "Formant", "Cascade",
                   "Makes the tuba talk: vowel filters (U-O-I) like a mouth shape. Five resonators in series; smooth and full.",
                   "sousa_fx_generator yoi_cascade_formants (rated 5, the human's own).", {} });
    b.push_back ({ "Formant", "Parallel",
                   "Vowel filters (U-O-I) in parallel: vocal and nasal, the dubstep 'yoi'. Louder than its input; trim the "
                   "output.",
                   "sousa_fx_generator yoi_parallel_formants (rated 4, the human's own).", {} });
    b.push_back ({ "Formant", "Peaking",
                   "Vowel boosts (U-O-I) on top of the full sound, so the tuba keeps its body.",
                   "sousa_fx_generator yoi_peaking_formants (rated 4, the human's own).",
                   { { "max_boost_db", "How much the vowel peaks can boost at full resonance, in dB." } } });
    b.push_back ({ "Formant", "Wah",
                   "A Crybaby wah pedal with its saturating inductor. Move the pedal, or let Auto-wah follow your attacks.",
                   "sousa_fx_generator filter_crybaby_fasel_inductor_wah (rated 4, the human's own).",
                   { { "pedal", "The pedal position: 0 % heel (dark), 100 % toe (bright)." },
                     { "core_sat", "How much the inductor saturates, in %: more = a growlier, less polite wah." },
                     { "q_trim", "Scales the sharpness of the wah peak (x). Higher = more vocal." },
                     { "env_sens", "Auto-wah: how much your attacks move the pedal. Negative moves it the other way." },
                     { "drive_db", "How hard the wah's transistor is driven, in dB." },
                     { "pitch_track", "How much the wah follows the note you play (x). 0 = it ignores the pitch." } } });

    // Comb
    b.push_back ({ "Comb", "",
                   "", "",
                   { { "tune_hz", "The note the comb rings at, in Hz. Set it to the note you play for a singing resonance." },
                     { "feedback", "How long it rings, in %. High values sing on after the note." },
                     { "mod_depth", "How far the orange inlet \"tune\" (in2) moves the tuning, in octaves." },
                     { "mix", "Blends the comb with the untouched sound. 100 % = only the comb." },
                     { "width", "Spreads the sound in stereo, in %." } } });
    b.push_back ({ "Comb", "Scream",
                   "A very short echo that rings at a pitch, with distortion in its loop: at high feedback it screams on by "
                   "itself.",
                   "sousa_fx_generator comb_tanh_scream (rated 5, the human's own).",
                   { { "polarity", "+ rings at all harmonics; - flips the loop for hollow, odd harmonics (an octave lower)." },
                     { "drive_db", "How hard the loop's distortion is driven, in dB." } } });
    b.push_back ({ "Comb", "Pitch-tracked",
                   "A ringing comb that follows the notes you play: a resonance an octave up, or a sub ring below.",
                   "sousa_fx_generator 09_pitch_tracked_comb_resonator (rated 5, the human's own).",
                   { { "ratio", "The ring's pitch as a multiple of your note: 2 = an octave up, 0.5 = an octave down." },
                     { "feedback", "How long it rings, in %. Negative flips the loop for a hollow sound." },
                     { "damping", "How dark the ringing is, in %: 100 % is darkest." },
                     { "detune", "Detunes left and right a little for a wider sound, in %." },
                     { "mod_depth", "How far the orange inlet \"tune\" (in2) moves the tuning, in octaves." } } });
    b.push_back ({ "Comb", "Allpass",
                   "A chain of allpass filters in a loop: metallic, bell-like ringing.",
                   "sousa_fx_generator comb_allpass_cascade (rated 4, the human's own).",
                   { { "stages", "How many allpass filters are in the loop (2-16). More = more metallic." } } });
    b.push_back ({ "Comb", "Lowpass loop",
                   "A comb with a darkening filter in its loop: a plucked-string resonance (Karplus-Strong).",
                   "sousa_fx_generator comb_lowpass_loop (rated 4, the human's own).",
                   { { "damping", "How fast the ringing gets darker, in %: like a softer string." } } });
}

} // namespace tubarig::descriptions
