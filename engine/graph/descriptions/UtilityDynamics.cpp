// SPDX-License-Identifier: GPL-2.0-or-later
// Hover help: Utility, Modulators and Dynamics sections (see Descriptions.h).
#include "Descriptions.h"

namespace tubarig::descriptions
{

namespace
{
// Blocks whose output is a modulation signal (orange), not audio
const Param modTrimOut { "trim_out", "Scales the control signal it sends (before it is kept within 0..1)." };
const Param modBypass { "bypass", "Turns the modulator off: its output fades to 0, so what it controls stays still." };
} // namespace

void addUtility (std::vector<Block>& b)
{
    b.push_back ({ "Input", "",
                   "Where your tuba comes in: one input of the audio interface. Its meter shows the raw signal, before any "
                   "effect. Removes DC and rumble.",
                   "Written for TubaRig.",
                   { { "channel", "Which input of the audio interface to use: one (mono) channel, 1, 2, ... with the "
                                  "device's channel names." },
                     { "hpf_hz", "Cuts rumble below this frequency, in Hz (stand noise, breath thumps). 0 = off. The lowest tuba "
                                 "notes are around 30-40 Hz." } } });
    b.push_back ({ "Output", "",
                   "Sends the sound to a pair of the audio interface's outputs (1-2 is usually the PA or speakers). Add more "
                   "Outputs for headphones, e.g. a metronome on 3-4.",
                   "Written for TubaRig.",
                   { { "first_channel", "Which pair of outputs this goes to: 1-2, 3-4, ... with the device's channel names." },
                     { "hpf_hz", "Cuts everything below this frequency, in Hz, to protect small speakers. 0 = off." },
                     { "trim_in", "The master volume of this output, in dB." },
                     { "trim_out", "Does nothing: an Output has no outlet. Use In trim as the master volume." } } });
    b.push_back ({ "Gain", "",
                   "Makes the sound louder or quieter. Its orange inlet \"mod\" (in2) turns it into a VCA: an LFO there makes tremolo, an "
                   "Env Follower makes ducking or swells.",
                   "Written for TubaRig.",
                   { { "gain_db", "How much louder (+) or quieter (-), in dB. +6 dB is about twice the level, -inf is silent." },
                     { "mod_db", "How far the orange inlet \"mod\" (in2) moves the gain, in dB, when the modulation is at full. -12 dB: "
                                 "the modulator dips the sound by up to 12 dB." } } });
    b.push_back ({ "Auto Gain", "",
                   "A gain you set by playing, so a touchy input knob doesn't change your level from day to day. Turn "
                   "Calibrate on and play as loud as you will: from your first note it listens for a few seconds, then "
                   "sets its Gain so your loudest playing lands on Target, and turns Calibrate off. Put it right after "
                   "the Input. It doesn't follow your playing afterwards: until the next calibration it's a plain gain.",
                   "Written for TubaRig.",
                   { { "gain_db", "The gain in dB. Calibrate sets it (one undo step); you can also set it by hand." },
                     { "calibrate", "On: listen for your loudest playing, then set Gain and turn off. Off early: use what "
                                    "it heard so far. Bound to a held button, it listens while you hold it." },
                     { "listen_s", "How long it listens, in seconds, counted from your first note." },
                     { "target_db", "Where your loudest playing lands, in dBFS (its loudest 100 ms RMS). -12 leaves room "
                                    "for peaks above it." } } });
    b.push_back ({ "Crossover", "",
                   "", "Linkwitz-Riley crossovers built from TPT state-variable filters (Zavalishin); written for TubaRig.",
                   { { "slope", "How sharply the bands split: 12, 24 or 48 dB per octave. Steeper keeps each band cleaner. The "
                                "bands always add back up to the full sound." },
                     { "bypass", "Off: the whole sound comes out of \"low\" (out1); the other outlets go silent." } } });
    b.push_back ({ "Crossover", "2-band",
                   "Splits the sound into a low band and a high band, each on its own outlet, so you can treat them "
                   "differently (e.g. drive only the highs) and mix them back.",
                   "", { { "freq_hz", "Where the lows end and the highs begin, in Hz. 80 Hz keeps the tuba's fundamental in the "
                                      "low band." } } });
    b.push_back ({ "Crossover", "3-band",
                   "Splits the sound into low, mid and high bands, each on its own outlet, to treat them separately and mix "
                   "them back.",
                   "", { { "freq_hz", "Where the low band ends and the mid band begins, in Hz." },
                         { "high_hz", "Where the mid band ends and the high band begins, in Hz." } } });

    std::vector<Param> mixer;
    static const char* const levels[] = { "How loud \"in 1\" is in the mix, in dB. -inf = off.",
                                          "How loud \"in 2\" is in the mix, in dB. -inf = off.",
                                          "How loud \"in 3\" is in the mix, in dB. -inf = off.",
                                          "How loud \"in 4\" is in the mix, in dB. -inf = off." };
    static const char* const pans[] = { "Where \"in 1\" sits left to right: -100 % left, 0 centre, +100 % right.",
                                        "Where \"in 2\" sits left to right: -100 % left, 0 centre, +100 % right.",
                                        "Where \"in 3\" sits left to right: -100 % left, 0 centre, +100 % right.",
                                        "Where \"in 4\" sits left to right: -100 % left, 0 centre, +100 % right." };
    static const char* const levelIds[] = { "level_1", "level_2", "level_3", "level_4" };
    static const char* const panIds[] = { "pan_1", "pan_2", "pan_3", "pan_4" };
    for (int k = 0; k < 4; ++k)
    {
        mixer.push_back ({ levelIds[k], levels[k] });
        mixer.push_back ({ panIds[k], pans[k] });
    }
    b.push_back ({ "Mixer", "",
                   "Mixes up to four sounds into one stereo output, each with its own level and pan. Use it to bring split or "
                   "parallel paths back together.",
                   "Written for TubaRig.", mixer });
    b.push_back ({ "Crossfade", "A/B",
                   "Fades between two sounds, A and B. Move it by hand, by how loud you play, or with a modulator on its "
                   "orange inlet \"mix\" (in3).",
                   "Written for TubaRig.",
                   { { "position", "0 % = only A, 100 % = only B, in between = a blend." },
                     { "env_amount", "How much your playing level moves the fade: + plays louder toward B, - toward A." },
                     { "mod_depth", "How far the orange inlet \"mix\" (in3) moves the fade. 100 %: the modulator can sweep all the way." },
                     { "fade_a", "How A fades out. Equal power (both sides): steady loudness in the middle. Linear (both): "
                                 "a straight blend, which dips in the middle for different sounds. Dry on A, wet on B (an "
                                 "Env Window): A Linear, B Equal power." },
                     { "fade_b", "How B fades in. Equal power: rises quickly, then levels off (-3 dB in the middle). Linear: "
                                 "a straight fade (-6 dB in the middle)." } } });
    b.push_back ({ "VFX Send", "",
                   "Sends a signal to the visuals (the LED bell), for a light to follow: a modulation signal as it is, or "
                   "how loud a sound is. It doesn't change what you hear. Name it (Cmd+R) for what it carries: bass, "
                   "drum, solo. Everything wired into it adds up.",
                   "Written for TubaRig; the level detector is SousaVFX's drum envelope.",
                   { { "active", "Off: it sends 0, so the light that follows it rests." },
                     { "floor_db", "The level at \"audio\" (in1), in dB, at which the light starts to move." },
                     { "top_db", "The level at \"audio\" (in1), in dB, that gives full light. Kept above Floor." },
                     { "attack_ms", "How fast the light follows a rising sound, in milliseconds (\"audio\", in1, only)." },
                     { "release_ms", "How slowly the light falls after a sound, in milliseconds (\"audio\", in1, only)." },
                     { "trim_in", "Turns \"audio\" (in1) down or up before its level is measured, in dB. Not \"mod\" (in2)." },
                     { "trim_out", "Does nothing: a VFX Send has no outlet." } } });
    b.push_back ({ "Plugin", "",
                   "Runs an effect or instrument (Audio Unit or VST3) installed on this Mac. Search the list below and double-click one, "
                   "then open its window. To bind its controls, press Configure and move them there. An instrument plays the notes of your "
                   "tuba or a MIDI keyboard: leave \"in\" (in1) unwired and wire its outlet beside your sound. The Raspberry Pi player skips it.",
                   "Whoever made the plugin; hosted with YUP.",
                   { { "bypass", "Turns the plugin off: you hear the sound as it came in. Echoes and reverb tails ring out; an instrument lets go of its notes." },
                     { "notes", "What an instrument plays (an effect gets no notes). Tuba: the note you play, one at a time; louder playing hits harder. "
                                "MIDI: every input switched on in the MIDI... window, or only one channel of them." },
                     { "file:plugin", "The plugin that runs here. Click to open its window; choose another in the list below." } } });
    b.push_back ({ "Script", "",
                   "Runs an effect written as text, in YDSP, YUP's language for sound. Click Script (below) to choose an example, open a "
                   "file or write your own. It is compiled at once, without restarting: press Cmd+Return in the editor, and it takes over "
                   "while you play. Its controls are the ones the text declares. The text is saved with the rig. The Raspberry Pi player "
                   "skips it.",
                   "Whoever wrote the script; compiled with YUP's YDSP.",
                   { { "bypass", "Turns the script off: you hear the sound as it came in. Echoes and reverb tails ring out." } } });
}

void addModulators (std::vector<Block>& b)
{
    b.push_back ({ "LFO", "",
                   "", "",
                   { { "smooth", "Smooths the wave's output. 25 %: only its jumps get a tiny 2.5 ms fade so they don't click; "
                                 "0 %: raw, jumps and all; up to 100 %: everything is rounded off (up to 40 ms)." },
                     { "subdiv", "The length of one wave cycle on the tempo: 1/4 = one beat, 1 bar = a whole bar." },
                     { "phase", "Where in its cycle the wave sits, in degrees (180 = half a cycle later)." },
                     { "retrig_grid", "Where Retrigger restarts the wave: every quarter note, every half note or every bar "
                                      "line, counted from each bar line." } } });
    b.push_back ({ "LFO", "Classic",
                   "A slow wave that moves other blocks: wire its orange outlet into an orange inlet (a filter's cutoff, a "
                   "Gain) for wobble, tremolo or sweeps. Can lock to the tempo.",
                   "Written for TubaRig.",
                   { { "rate_hz", "How fast the wave repeats, in cycles per second (Hz). 0.2 Hz is a slow sweep, 8 Hz a fast wobble." },
                     { "shape", "The wave's shape: smooth Sine, Tri(angle), ramps (Saw), on/off Square, or S&H: random steps." },
                     { "skew", "Leans the wave: at 50 % it is even; other values make the square's on-part longer or shorter "
                               "and the sine lopsided." },
                     { "phase", "Where in its cycle the wave starts, in degrees (180 = half a cycle later)." },
                     { "retrigger", "Restarts the wave. Every: on each Retrig grid line (a dotted rate then repeats each span). "
                                    "Once: on the next line after you pick Once (Off, then Once, to repeat). Onset: each "
                                    "tongued note. Play start: when you start." },
                     { "subdiv", "The length of one wave cycle when Sync is on: 1/4 = one beat, 1 bar = a whole bar." },
                     modTrimOut, modBypass } });
    b.push_back ({ "LFO", "JB",
                   "A tempo-locked wave from triangle to saw to square, with swing. Accel speeds it up or slows it down off "
                   "the beat; let go and it glides back onto the beat. Orange outlet into an orange inlet.",
                   "Ported from the human's SousaFX JB_LFO and LFO_PLL (RNBO); the re-lock loop and the swing are TubaRig's.",
                   { { "accel", "Pushes the wave off the tempo: up to +100 % it speeds up (to 12 cycles a second), down to "
                                "-100 % it slows (to one cycle in 8 s). Back at 0 % it glides back onto the beat." },
                     { "relock", "How it lands back on the beat after Accel. 0 to 50 % never overshoot: 0 % eases in "
                                 "gently, 50 % glides straight in fastest. Above 50 % it swings past the beat and back: "
                                 "70 % a little, 90 % keeps swinging, 100 % never settles (wild)." },
                     { "morph", "-100 %: a falling ramp; 0 %: a triangle; +100 %: a rising ramp that swells into the beat." },
                     { "tri_square", "Squares the wave off: 0 % is the plain shape, 100 % an on/off square." },
                     { "pow", "Bends the wave: + makes it stay low and peak briefly, - stays high. On a square it sets how "
                              "long it is on (16 % to 94 %)." },
                     { "phase_180", "Shifts the wave by half a cycle, with a quick glide so it doesn't click." },
                     { "retrigger", "Restarts the wave's grid. Every: on each Retrig grid line (a dotted Subdivision then "
                                    "repeats each span). Once: on the next line after you pick Once (Off, then Once, to "
                                    "repeat). Off: it follows beat 1." },
                     { "swing", "Swings the wave like swung notes: each Swing subdiv span is split long-short. 67 % is a triplet "
                                "swing, 100 % a hard 3:1." },
                     { "swing_subdiv", "The span that gets swung: 1/4 swings the two halves of each beat (swung 8ths)." },
                     modTrimOut, modBypass } });
    b.push_back ({ "Env Follower", "",
                   "Turns how loud you play into a control signal (orange outlet): play loud and it rises. Use it to open a "
                   "filter, duck a sound or swell an effect. Wire a sound into its inlet and it follows that instead.",
                   "Written for TubaRig.",
                   { { "attack_ms", "How fast it rises when you play louder, in milliseconds." },
                     { "release_ms", "How fast it falls when you play softer or stop, in milliseconds." },
                     { "gain_db", "Boosts the signal before it is used, in dB, so soft playing can still reach the top." },
                     { "curve", "0 %: follows the level directly. 100 %: follows it in dB, so soft playing moves it more." },
                     { "invert", "Flips it: playing louder makes the output go down." },
                     modTrimOut, modBypass } });
    b.push_back ({ "Env Window", "",
                   "Moves a Crossfade between dry and wet by how you play, as SousaFX did: each phrase starts dry, then follows "
                   "your playing into the wet sound; play louder and it leans back toward dry. Wire its outlet into a "
                   "Crossfade's \"mix\" (Fade mode JB, dry on A, wet on B) and a Noise Gate's \"isGating\" into \"gating\" (in2).",
                   "Ported from the human's SousaFX jb.crossfade (RNBO).",
                   { { "position", "Slides the window: + toward the wet sound (+100 %: wet all the time), - toward the dry "
                                   "(-100 %: dry all the time). 0 %: your playing level decides." },
                     { "env_sens", "How much your playing level counts. 50 % uses it as it is; more makes soft playing reach "
                                   "the dry end sooner." },
                     { "bottom", "The playing level (0 % = -60 dBFS, 100 % = 0 dBFS, times Env sens) at which the fade starts to "
                                 "leave the wet end (at Position 0 %)." },
                     { "top", "The playing level at which the fade reaches the dry end (at Position 0 %). Kept above Bottom." },
                     { "helper", "The transient helper: while the Noise Gate wired to gating is shut, the output is held at 0 "
                                 "(dry), so each note starts dry. 0 %: off. Nothing wired to \"gating\" (in2): no helper." },
                     { "helper_ms", "How slowly the helper lets go after a note starts, in milliseconds (a time constant)." },
                     { "smooth_ms", "Smooths the output, in milliseconds, so the fade never jumps." },
                     { "ceiling", "The most it goes toward the wet sound. 93.7 % keeps the dry at least 24 dB down underneath "
                                  "(SousaFX's floor); 100 % lets it go fully wet." },
                     modTrimOut, modBypass } });
    b.push_back ({ "Mod Crossfade", "",
                   "Blends two modulators into one: wire them into \"a\" (in1) and \"b\" (in2) and its outlet into an orange inlet. "
                   "Bind a held button to Position (normalized) to switch from one to the other while it's held.",
                   "Written for TubaRig.",
                   { { "position", "0 %: only \"a\". 100 %: only \"b\". In between, a straight blend of the two." },
                     { "glide_ms", "How long a move of Position takes to arrive (within 1 %), in milliseconds. It starts "
                                   "and ends gently, so a switch never jumps." },
                     { "curve", "1: a straight blend. Higher: b takes over early in the move, so a little Position already "
                                "shows b clearly. 6 is SousaFX's, for lights that show a wobble you barely hear." },
                     modTrimOut, modBypass } });
}

void addDynamics (std::vector<Block>& b)
{
    // Compressor
    b.push_back ({ "Compressor", "",
                   "", "",
                   { { "mix", "Blends the compressed sound with the untouched one (parallel compression). 100 % = only "
                              "compressed." } } });
    b.push_back ({ "Compressor", "Clean",
                   "Evens out loud and soft notes by turning down what goes over the threshold. Clean and transparent, with "
                   "the controls of Ableton Live's Compressor. Orange outlet \"gr\" (out2): how much it turns down.",
                   "Written for TubaRig, on the controls of Ableton Live 12's Compressor; soft knee after Giannoulis et al.",
                   { { "threshold_db", "The level, in dB, above which it starts turning the sound down. Lower = more compression." },
                     { "ratio", "How hard it squashes above the threshold. 4:1: 4 dB louder in gives 1 dB louder out. 100 = a "
                                "wall (limiting)." },
                     { "attack_ms", "How fast it grabs a loud note, in milliseconds. Slower lets the start of each note through "
                                    "(punchier)." },
                     { "release_ms", "How fast it lets go after a loud note, in milliseconds." },
                     { "auto_release", "Sets the release by itself: fast after short peaks, slow on long loud passages." },
                     { "knee_db", "How gently it starts compressing near the threshold, in dB. 0 = a sharp corner." },
                     { "makeup_db", "Turns the result up again, in dB, to make up for what it turned down." },
                     { "auto_makeup", "Sets the makeup gain for you." },
                     { "sc_hpf_hz", "Makes it ignore the lowest notes when deciding how much to compress, in Hz. 10 = off. Try "
                                    "80-150 Hz so low notes don't pump everything." },
                     { "lookahead", "Lets it see peaks coming, 1 or 10 ms early, so it catches them cleanly. Adds that much delay." },
                     { "detect", "Peak reacts to every peak. RMS reacts to average loudness (smoother). Expand makes loud notes "
                                 "even louder instead." },
                     { "envelope", "Lin or Log release. Log lets go faster after heavy compression (more natural)." } } });
    b.push_back ({ "Compressor", "VCA",
                   "A punchy bus compressor modelled on the SSL G384: glues the sound together, with automatic release and "
                   "makeup, and a little VCA colour.",
                   "sousa_fx_generator comp_ssl_g384_bus_vca (rated 5).",
                   { { "threshold_db", "The level, in dB, above which it starts turning the sound down." },
                     { "ratio", "How hard it squashes above the threshold: 2:1 gentle, 10:1 strong." },
                     { "attack_ms", "How fast it grabs a loud note, in milliseconds. 10-30 ms keeps the attack punchy." },
                     { "release_ms", "How fast it lets go, in milliseconds." },
                     { "auto_release", "How much of the automatic two-speed release to use, in %: more = fast after peaks, slow "
                                       "on long passages." },
                     { "sc_hpf_hz", "Makes it ignore lows below this frequency, in Hz, when deciding how much to compress." },
                     { "harmonics", "The VCA chip's colour (soft extra harmonics), in %." } } });
    b.push_back ({ "Compressor", "Vari-mu",
                   "A thick, slow tube limiter modelled on the Fairchild 670: smooths the sound and adds warmth. Its "
                   "orange outlet \"gr\" (out2) shows how much it turns down.",
                   "sousa_fx_generator comp_fairchild_6386_varimu (rated 5, the human's own).",
                   { { "drive_db", "How hard you push the input, in dB. More drive = more compression and tube warmth." },
                     { "ac_threshold", "How easily it starts compressing, in %. Higher = it compresses sooner." },
                     { "dc_knee", "The DC threshold (the knee), in %: how gently compression begins." },
                     { "time_constant", "The six speed settings of the original: 1 is fast (0.1 s release), 4 is slow (1.8 s); 5 and "
                                        "6 adapt to the music." },
                     { "harmonics", "The tubes' colour (extra harmonics), in %." } } });
    b.push_back ({ "Compressor", "Opto",
                   "A smooth levelling compressor modelled on the LA-2A: it reacts gently like a light-sensitive cell. "
                   "Very sensitive to tuba lows.",
                   "JClones CA2A (MIT).",
                   { { "peak_reduction", "How much it compresses, in %. Turn it up until the needle moves as you like." },
                     { "gain", "The output level, with the original's taper. 0 % is silent; around 40 % is close to unity." },
                     { "mode", "Compress is gentle; Limit squashes harder." },
                     { "r37", "A trimmer inside the original that changes how much it reacts to high frequencies, in %." },
                     { "opto_cell", "Classic is slow and smooth; Fast reacts and lets go quicker." } } });

    // Limiter
    b.push_back ({ "Limiter", "Clean",
                   "Stops the sound from ever going over the ceiling, so nothing clips; with Maximize it makes the sound "
                   "louder. Put it last, before the Output.",
                   "Written for TubaRig, on the controls of Ableton Live 12's Limiter.",
                   { { "gain_db", "Turns the sound up before limiting, in dB. More = louder and more squashed." },
                     { "ceiling_db", "The highest the output may go, in dBFS. -0.3 dB leaves a little room." },
                     { "maximize", "On: Threshold pushes the sound up into the limit, and Gain becomes the output level." },
                     { "threshold_db", "With Maximize on: how far down the limit starts, in dB. Lower = louder and denser." },
                     { "release_ms", "How fast it lets go after a peak, in milliseconds (when Auto release is off)." },
                     { "auto_release", "Sets the release by itself: fast after short peaks, slow on long loud passages." },
                     { "lookahead", "How early it sees peaks coming: 1.5, 3 or 6 ms. Longer is cleaner but adds delay." },
                     { "link", "How much the left and right sides are limited together, in %. 100 % keeps the stereo image steady." },
                     { "routing", "Limits left and right (L/R), or the middle and the sides (M/S)." },
                     { "ceiling_mode", "Standard holds the samples exactly. Soft Clip rounds peaks off. True Peak also catches "
                                       "peaks between samples." } } });
    b.push_back ({ "Limiter", "Brickwall",
                   "A classic freeware mastering limiter: makes the sound louder while holding it under the ceiling.",
                   "JClones Classic Master Limiter (MIT).",
                   { { "gain_db", "Turns the sound up into the limiter, in dB. More = louder and more squashed." },
                     { "ceiling_db", "The highest the output may go, in dBFS." } } });
    b.push_back ({ "Limiter", "Modern",
                   "A very fast, transparent limiter: catches peaks with almost no delay or colour.",
                   "JClones FabModern Limiter (MIT).",
                   { { "gain_db", "Turns the sound up before limiting, in dB." },
                     { "ceiling_db", "The highest the output may go, in dBFS." } } });
    b.push_back ({ "Limiter", "Clipper",
                   "Shaves off peaks by clipping them, adding grit when pushed. Put a Clean or Brickwall limiter after it for a "
                   "strict ceiling.",
                   "Airwindows ADClip9 (MIT), ported from the C++.",
                   { { "gain_db", "In Boost mode: how much to turn the sound up into the clipper, in dB." },
                     { "match_db", "In Match mode: turns up the input and back down after, in dB, to hear the clipping alone." },
                     { "noise", "Adds the original's tiny noise for smoother clipping (0 = none)." },
                     { "ceiling_db", "The level it clips at, in dBFS." },
                     { "mode", "Boost: louder and clipped. Match: same level, clipped. Clip Only: you hear just what is removed." } } });

    b.push_back ({ "Noise Gate", "",
                   "Silences the sound when you're not playing, removing room, breath and valve noise. Orange outlet \"isGating\" (out2): 1 when "
                   "the gate is shut. Its \"sidechain\" inlet (in2), wired straight from the Input with latency compensation off, opens "
                   "it ahead of a late place in the chain (lookahead).",
                   "Written for TubaRig.",
                   { { "threshold_db", "The level, in dB, above which the gate opens. Set it just above the noise." },
                     { "hysteresis_db", "How far below the threshold it must drop to close again, in dB, so it doesn't chatter." },
                     { "attack_ms", "How fast the gate opens, in milliseconds." },
                     { "hold_ms", "How long it stays open after the sound drops, in milliseconds." },
                     { "release_ms", "How fast it closes, in milliseconds. Longer lets notes fade naturally." },
                     { "range_db", "How much it turns the sound down when shut, in dB. -inf = silent; -20 just softens the noise." } } });
    b.push_back ({ "Transient Shaper", "LDR",
                   "Changes the attack of each note without a threshold: punchier tonguing, or smoother legato with more "
                   "sustain.",
                   "sousa_fx_generator comp_ldr_microdynamics_shaper (rated 4, the human's own).",
                   { { "amount", "1 = no change. Above 1: punchier attacks. Below 1: softer attacks and more sustain." },
                     { "attack_ms", "How fast it follows the start of a note, in milliseconds." },
                     { "release_ms", "How fast it follows a note's decay, in milliseconds." },
                     { "macro_scale", "How much longer the slow follower is than the fast one (x). Larger shapes longer attacks." },
                     { "max_boost_db", "The most it may turn a moment up or down, in dB." },
                     { "trim_db", "The output level, in dB." },
                     { "mix", "Blends the shaped sound with the untouched one. 100 % = only shaped." } } });
}

} // namespace tubarig::descriptions
