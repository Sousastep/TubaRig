// SPDX-License-Identifier: GPL-2.0-or-later
// Hover help: Time & space and Performance sections (see Descriptions.h).
#include "Descriptions.h"

namespace tubarig::descriptions
{

void addTimeAndSpace (std::vector<Block>& b)
{
    // Delay
    b.push_back ({ "Delay", "",
                   "", "",
                   { { "time_ms", "How long the echoes take to come back, in milliseconds (when Sync is off)." },
                     { "feedback", "How much of each echo comes back, in %: 0 = one echo, 100 = 0 dB plus Bar boost (the "
                                   "repeats swell into the loop's limiter)." },
                     { "bar_boost_db", "At 100 % Feedback, how many dB per bar the echoes swell. The same per bar at any "
                                       "echo length: short echoes get a little each, long ones more. 0 = they hold. Lower "
                                       "Feedback settings get the same boost, so they ring a little longer." },
                     { "lowcut_hz", "Thins the echoes below this frequency, in Hz, so they don't muddy the low end." },
                     { "tone_hz", "Darkens the echoes above this frequency, in Hz." },
                     { "delay_send", "How much of your sound goes into the delay, in dB (-inf = none). Turn it down and the "
                                     "echoes already going keep ringing. Your dry sound isn't affected." },
                     { "trim_out", "How loud the echoes are (\"wet\", out2), in dB. \"dry\" (out1) isn't affected." },
                     { "bypass", "Off: \"dry\" (out1) plays your sound; the echoes already going ring out." },
                     { "sync", "Free: Time is in milliseconds. Sync: the echo time locks to the toolbar tempo, using "
                               "Subdivision." },
                     { "subdiv", "The echo time when Sync is on: 1/4 = one beat, 1/8. = a dotted eighth." },
                     { "smooth_up_ms", "How long the echo time takes to glide shorter, in ms (Time, Subdivision, Sync or "
                                       "tempo changes). While it glides the echoes bend up in pitch, like tape." },
                     { "smooth_down_ms", "How long the echo time takes to glide longer, in ms (Time, Subdivision, Sync or "
                                         "tempo changes). While it glides the echoes bend down in pitch, like tape." } } });
    b.push_back ({ "Delay", "JB",
                   "A dub filter delay. The repeats pass a high-pass and a limiter every time round; at full Feedback they "
                   "swell by Bar boost each bar, whatever the length, into the limiter. Wire the D-pad's pressed gate to "
                   "Press: a tap changes the length on release with no pitch bend, a long press bends to it. Two outlets: "
                   "wire \"dry\" and \"wet\" onward.",
                   "Port of the human's SousaFX gp.filterdelaywrap (RNBO); written for TubaRig.",
                   { { "hp_hz", "Thins the repeats below this frequency, in Hz, every time round. Its resonance rises "
                                "a little as it goes up." },
                     { "filter_enable", "Off: only the fixed 40 Hz cut stays in the loop." },
                     { "limit_db", "The loudest the repeats may get, in dB: the limiter in the loop." },
                     { "freeze", "The echoes ring on forever at the level they had, whatever Feedback says. Feedback at "
                                 "100 % still makes them swell by Bar boost each bar. New sound still comes in "
                                 "through Delay send. Off: they fade over a few seconds." },
                     { "kill", "Turn it on to cut the echoes off (30 ms): the loop empties. It comes back when you "
                               "turn it off, or once the old echoes have gone round once. Made for a QuickRelease "
                               "binding on the feedback stick." },
                     { "press", "Wire the D-pad's pressed gate here. A length change while it is on waits: released "
                                "before Long press, the length crossfades (no pitch bend); held longer, it glides "
                                "(bends) using Smooth up / Smooth down." },
                     { "long_ms", "How long a press must be held to glide instead of crossfade, in ms." },
                     { "quick_ms", "How long a tap's crossfade to the new length takes, in ms." } } });
    b.push_back ({ "Delay", "Digital",
                   "A clean echo. At full Feedback, Bar boost swells the echoes into a limiter that keeps them safe, and Freeze "
                   "holds the echoes forever. Two outlets: wire \"dry\" and \"wet\" onward.",
                   "Written for TubaRig.",
                   { { "hp_hz", "Thins each repeat below this frequency, in Hz." },
                     { "lp_hz", "Darkens each repeat above this frequency, in Hz." },
                     { "limit_db", "The loudest the repeating echoes may get, in dB, so high feedback can't blow up." },
                     { "freeze", "Holds the current echoes forever and stops taking in new sound." } } });
    b.push_back ({ "Delay", "BBD",
                   "An analog bucket-brigade echo: longer echoes get darker and grittier. Full Feedback with Bar boost runs "
                   "away musically (Drive keeps it in check).",
                   "sousa_fx_generator dly_bbd_echo (rated 5, the human's own).",
                   { { "drive_db", "How hard the echoes hit the input, in dB: grit, and it keeps runaway feedback in check." },
                     { "clock_mod_hz", "How fast the clock wobbles, in Hz (chorus-like movement in the echoes)." },
                     { "clock_mod", "How much the clock wobbles, in %." },
                     { "hiss_db", "The chip's background hiss, in dB. -inf = off." } } });
    b.push_back ({ "Delay", "Reverse",
                   "Every echo plays backwards, like a tape reversed: swells that rise into each note.",
                   "sousa_fx_generator dly_reverse_echo (rated 5, the human's own).",
                   { { "slice_ms", "How long each reversed piece is, in milliseconds." },
                     { "swell", "How much each reversed piece swells in, in %." },
                     { "spread", "How wide the reversed echoes are in stereo, in %." } } });
    b.push_back ({ "Delay", "Freq-shift spiral",
                   "Each echo is shifted a few Hz further, so repeated notes spiral up or down out of tune.",
                   "sousa_fx_generator dly_freqshift_spiral (rated 5, the human's own).",
                   { { "shift_hz", "How far each repeat shifts, in Hz. - spirals down, + up." },
                     { "pingpong", "How much the echoes bounce between left and right, in %." } } });
    b.push_back ({ "Delay", "Dub",
                   "A dub tape echo: repeats get darker, thinner and smeared each time, and bounce side to side.",
                   "sousa_fx_generator dly_dub_echo (rated 4, the human's own).",
                   { { "smear", "How much each repeat is smeared (diffused), in %." },
                     { "pingpong", "How much the echoes bounce between left and right, in %." } } });
    b.push_back ({ "Granular", "Grain cloud",
                   "Chops the last moments into tiny grains and scatters them: shimmering clouds, backwards bits, octaves. "
                   "Two outlets: wire \"dry\" and \"wet\" onward.",
                   "sousa_fx_generator dly_grain_cloud (rated 5, the human's own).",
                   { { "time_ms", "How far back the grains are taken from, in milliseconds." },
                     { "grain_ms", "How long each grain is, in milliseconds." },
                     { "density_hz", "How many grains start per second." },
                     { "pitch_st", "Shifts the grains, in semitones: +12 = an octave up (shimmer)." },
                     { "detune_cents", "A random detune per grain, in cents." },
                     { "reverse", "The chance that a grain plays backwards, in %." },
                     { "feedback", "Feeds the cloud back into itself, in %." },
                     { "lowcut_hz", "Thins the grains below this frequency, in Hz." },
                     { "delay_send", "How much of your sound goes into the cloud, in dB (-inf = none). Turn it down and the "
                                     "cloud already going keeps sounding. Your dry sound isn't affected." },
                     { "trim_out", "How loud the cloud is (\"wet\", out2), in dB. \"dry\" (out1) isn't affected." },
                     { "bypass", "Off: \"dry\" (out1) plays your sound; the cloud already going rings out." } } });
    b.push_back ({ "Stutter", "",
                   "Repeats a slice of what you just played in time with the beat, like a DJ stutter. Two outlets: wire both "
                   "\"dry\" (left) and \"stutter\" (right) into the Output.",
                   "Port of the human's SousaFX jb.stutter (RNBO); written for TubaRig from its spec.",
                   { { "active", "On: the stutter starts at the next slice; off: it stops there. Best bound to a button." },
                     { "subdiv", "How long each repeat is, at the toolbar tempo: 1/8, 1/16, ..." },
                     { "reverse", "Plays each repeat backwards." },
                     { "accel", "Speeds the repeats up (+, rising to a buzz) or slows them down (-, an octave lower). Back to 0 "
                                "% locks onto the beat again." },
                     { "relock", "How the repeats land back on the beat after Accel. 0 to 50 % never overshoot: 0 % eases "
                                 "in gently, 50 % glides straight in fastest. Above 50 % they swing past the beat and back: "
                                 "70 % a little, 90 % keep swinging, 100 % never settle (wild)." },
                     { "autopan", "Moves the repeats between left and right, in %." },
                     { "dry_mode", "Gated: \"dry\" (out1) goes quiet while stuttering. Thru: it keeps playing." },
                     { "wet_db", "How loud the repeats are, in dB." },
                     { "window_ms", "The fade at each end of a repeat, in milliseconds. Shorter is choppier." },
                     { "bandpass", "Thins out very low and very high frequencies in the repeats." },
                     { "scatter", "Re-slices what you're playing now instead of freezing the slice." },
                     { "offset", "Moves the slices a little earlier in the bar, in % (100 % = 5 % of a bar earlier)." },
                     { "trim_out", "How loud the repeats are (\"stutter\", out2), in dB. \"dry\" (out1) isn't affected." },
                     { "accel_dip", "Turns the repeats down while they're short and fast, in %." },
                     { "staircase_latch", "Keeps stepping through the slice after Accel returns to 0 %." },
                     { "staircase", "With Accel up: each repeat starts a step further into the slice, in %." } } });

    // Reverb
    b.push_back ({ "Reverb", "",
                   "", "",
                   { { "mix", "How loud the reverb is against your sound." },
                     { "decay_s", "How long the reverb rings, in seconds." },
                     { "predelay_ms", "A short gap before the reverb starts, in milliseconds: keeps your notes clear." },
                     { "damp_hz", "Darkens the reverb above this frequency, in Hz." },
                     { "width", "How wide the reverb is in stereo, in %." },
                     { "lowcut_hz", "Keeps the reverb out of the lows below this frequency, in Hz, so it doesn't muddy." } } });
    b.push_back ({ "Reverb", "Plate",
                   "A smooth, bright plate reverb, the classic studio sound.",
                   "Dattorro, Effect Design Part 1 (JAES 1997) plate; from sousa_fx_generator rev_plate_dattorro rev. 3 "
                   "(rated 5, the human's own).",
                   { { "diffuse", "How dense and smooth the reverb is: lower is grainier." },
                     { "wobble_ms", "How much the reverb's delays wobble, in milliseconds: a slight chorus in the tail." },
                     { "wobble_hz", "How fast they wobble, in Hz." } } });
    b.push_back ({ "Reverb", "Freeverb",
                   "The classic free reverb: simple and roomy.",
                   "Freeverb by Jezar at Dreampoint (public domain), via yup::Reverb.", {} });
    b.push_back ({ "Reverb", "Spring",
                   "A guitar-amp spring reverb: drippy, boingy echoes. Move Spring while playing to shake it.",
                   "sousa_fx_generator rev_spring_dispersion_tank_v2 (rated 5, the human's own).",
                   { { "spring_ms", "The time between the spring's echoes, in milliseconds. Moving it bends the echoes." },
                     { "disperse", "How much each echo chirps downward like a drip, in %." },
                     { "elastic", "How springy the Spring knob is, in %: it overshoots and wobbles when you move it." },
                     { "whack", "How much moving the knob rattles the springs, in %." } } });
    b.push_back ({ "Reverb", "Room",
                   "A real room with walls: early reflections arrive at their true times. From a booth to a warehouse.",
                   "sousa_fx_generator rev_sdn_room (rated 5, the human's own): a scattering delay network.",
                   { { "decay_s", "How long the room rings, in seconds. Small rooms can't ring very long." },
                     { "room_m", "How big the room is, in metres: 3 m a booth, 20 m a warehouse." },
                     { "source_pos", "Where you stand in the room, in %." } } });
    b.push_back ({ "Reverb", "Velvet",
                   "A reverb made of sparse random clicks: smooth at high Grain, lo-fi crackle at low Grain.",
                   "sousa_fx_generator rev_velvet_grain (rated 5, the human's own).",
                   { { "grain_hz", "How many clicks per second make up the reverb: 1000 smooth, 60 crackly." } } });
    b.push_back ({ "Reverb", "Cloud",
                   "A huge, slowly swirling ambient reverb. Freeze holds it as a pad you can play over.",
                   "sousa_fx_generator rev_kron_cloud (rated 5, the human's own).",
                   { { "freeze", "Holds the reverb forever and stops taking in new sound." },
                     { "swirl_hz", "How fast the reverb swirls, in Hz." },
                     { "swirl", "How much it swirls, in %." },
                     { "size", "How big the space is (x)." } } });
    b.push_back ({ "Reverb", "Dark hall",
                   "A big, dark hall whose lows and highs die away fast, so the sub stays clean.",
                   "sousa_fx_generator rev_fdn4_dark_hall (rated 4, the human's own).",
                   { { "size_ms", "How big the hall is, in milliseconds of delay." },
                     { "motion", "How much the reverb slowly moves, in %." } } });
    b.push_back ({ "Reverb", "Coupled rooms",
                   "A small room that opens into a big dark hall: a short reverb, then a long second tail.",
                   "sousa_fx_generator rev_coupled_rooms (rated 4, the human's own).",
                   { { "decay_s", "How long the big hall rings, in seconds." },
                     { "small_decay_s", "How long the small room rings, in seconds." },
                     { "coupling", "How wide the door between them is, in %: 0 = the small room alone." },
                     { "diffusion", "How dense each room's reverb is, in %." } } });
    b.push_back ({ "Reverb", "Thick",
                   "A dense club reverb with a little saturation on its output.",
                   "Airwindows VerbThic (MIT), ported from the C++.",
                   { { "width", "0 % = the normal sound, 50 % = dual mono, 100 % = widest." },
                     { "derez", "Lowers the reverb's resolution: lower = darker and lo-fi." } } });
    b.push_back ({ "Reverb", "Tiny",
                   "A theatre-sized reverb, clean.",
                   "Airwindows VerbTiny (MIT), ported from the C++.",
                   { { "width", "0 % = the normal sound, 50 % = dual mono, 100 % = widest." },
                     { "derez", "Lowers the reverb's resolution: lower = darker and lo-fi." } } });
}

void addPerformance (std::vector<Block>& b)
{
    b.push_back ({ "Metronome", "",
                   "A click on the beat at the toolbar tempo, louder on beat 1. Wire it to an Output on your headphones (e.g. "
                   "3-4) so the audience doesn't hear it.",
                   "Written for TubaRig.",
                   { { "active", "Turns the click on or off. It only clicks while the transport plays." },
                     { "level_db", "How loud the click is, in dB. -inf = off." },
                     { "subdiv_click", "Adds softer ticks between the beats: eighths, triplets or sixteenths." },
                     { "accent_db", "How much louder beat 1 is, in dB." },
                     { "tone_hz", "The pitch of the click, in Hz." },
                     { "sub_db", "How loud the subdivision ticks are against the beat click, in dB. 0 dB = as loud." } } });

    b.push_back ({ "Sampler", "",
                   "Plays a sample of yours from a gamepad button, with tempo-synced rolls: one WAV file, or a folder of them "
                   "that Randomize picks from. The orange outlet \"env\" (out2) follows its level, to duck the tuba on each kick.",
                   "Written for TubaRig; Randomize works as RNBO's urn. The built-in sounds are synthesized, 808 style.",
                   { { "pad", "Plays the sample when pressed. Bind it to a gamepad button." },
                     { "level_db", "How loud the sample is, in dB. -inf = off." },
                     { "pan", "Where the sample sits left to right." },
                     { "tune", "Tunes the sample up or down, in semitones." },
                     { "roll", "While the pad is held, plays the sample again on every note of this length, in time. Off: "
                               "one hit per press. A D-pad through SubdivMap can pick it." },
                     { "mode", "Retrigger: a new hit cuts off the last one (tight rolls). Overlap: they ring on together, as "
                               "claps do." },
                     { "randomize", "Each press picks another sample of the folder at random: all of them once before any comes "
                                    "again. On the pad's own button: a new one every press." },
                     { "bypass", "Off: new hits are ignored; the ones already sounding ring out." },
                     { "file:sample", "What the pad plays: a built-in sound, your own WAV file, or a folder of WAV files (the "
                                      "first by name until you press Randomize)." } } });

    // Looper
    b.push_back ({ "Looper", "",
                   "", "",
                   { { "button", "The looper's one button: bind it to a gamepad button (press = on, release = off)." },
                     { "trim_in", "Turns the sound going into the looper down or up, in dB." },
                     { "trim_out", "How loud the loop is (\"loop\", out2), in dB. \"dry\" (out1) isn't affected." },
                     { "bypass", "Off: stops the loop (it finishes or fades); you keep hearing \"dry\" (out1)." } } });
    b.push_back ({ "Looper", "Dual-head",
                   "A one-button phrase looper: press to record, and after the set number of bars it plays back, keeping the "
                   "last note's ring. Tap once to stop, 2-4 times to clear.",
                   "Port of the human's SousaFX jb.looper; written for TubaRig from its spec (with four fixes).",
                   { { "button", "Press: start recording. Tap once while playing: stop after this pass. Tap 2-4 times: clear." },
                     { "looper_length", "How many bars the loop is, at the toolbar tempo. Set it before recording." } } });
    b.push_back ({ "Looper", "Overdub",
                   "A one-button looper with overdubs: record, play, layer on top, undo and redo. Locked to the beat; the first "
                   "loop can set the tempo.",
                   "Written for TubaRig.",
                   { { "button", "Tap: record, then play, then overdub / play. Double tap: stop. Hold 1 s: undo or redo the last "
                                 "layer (stopped: clear)." },
                     { "quantize", "When a press takes effect: right away (Free), on the next beat, or on the next bar." },
                     { "looper_length", "How many bars the loop is. Auto: the nearest whole bar to when you press again." },
                     { "overdub_fb", "How loud the old layers stay on each overdub pass, in %. 100 % keeps them all." },
                     { "loop_level_db", "How loud the loop plays back, in dB. -inf = off." } } });

    // RissetDrop
    b.push_back ({ "RissetDrop", "",
                   "The rhythmic Shepard tone: turn Drop on and the last loop you played seems to speed up (or slow down) "
                   "forever; turn it off and it eases back and lands on the beat. Wire both outlets onward.",
                   "Port of the human's RissetDrop plugin (MIT; after Risset, and Stowell, ICMC 2011).",
                   { { "drop", "On: grabs the last Loop and starts accelerating it. Off: eases back and lands on the beat. "
                               "Best bound to a button." },
                     { "rate", "How fast it accelerates, in octaves of tempo per bar. Negative slows down; 0 holds a steady "
                               "blend of tempos." },
                     { "ramp_beats", "How long the acceleration takes to fade in, and the shortest time the way back takes, "
                                     "in beats." },
                     { "loop", "How much of what you just played is looped, on the beat grid: 1/4 beat to 4 bars." },
                     { "voices", "How many copies of the loop play, each an octave of tempo apart (3 to 8). Takes effect at "
                                 "the next drop." },
                     { "focus", "How many voices you hear at once, in %: low is a wide wash of tempos, high a tight, clear "
                                "pulse." },
                     { "return_mode", "On grid: the way back lands in time with the beat. Free: it takes exactly Ramp, "
                                      "wherever that lands." },
                     { "mode", "Varispeed: the pitch follows the speed, like tape. Pitch lock: only the tempo changes "
                               "(grains)." },
                     { "capture", "Freeze: loops what you played before the drop. Live: the loop keeps updating with what "
                                  "you play, once per loop." },
                     { "dry_mode", "Thru: \"dry\" (out1) always plays your sound. Gated: it fades out while the drop plays "
                                   "(the original plugin's sound)." },
                     { "trim_out", "How loud the drop is (\"wet\", out2), in dB. \"dry\" (out1) isn't affected." },
                     { "bypass", "Off: releases the drop (it still lands on the beat), then \"wet\" (out2) goes quiet; \"dry\" "
                                 "(out1) plays your sound." } } });
}

} // namespace tubarig::descriptions
