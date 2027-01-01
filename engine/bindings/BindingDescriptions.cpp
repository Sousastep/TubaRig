// SPDX-License-Identifier: GPL-2.0-or-later
#include "BindingDescriptions.h"

namespace tubarig::bdescriptions
{

const std::vector<Block>& all()
{
    static const std::vector<Block> t {
        // Gamepad
        { "Button", "One gamepad button. \"held\" (out1) is on while you hold it; \"press\" (out2) and \"release\" (out3) fire once when it goes down and up.",
          { { "button", "Which button: a b x y, the bumpers lb rb, the stick clicks ls rs, start, back, guide, share, the D-pad "
                        "arrows, or the Elite paddles p1 to p4." },
            { "out:held", "On (gate) while the button is held down." },
            { "out:press", "Fires once (trigger) when the button goes down." },
            { "out:release", "Fires once (trigger) when the button comes back up." } } },
        { "AnalogTrigger", "One of the analog triggers (LT or RT): how far it is squeezed, from 0 (resting) to 1 (all the way).",
          { { "side", "Which trigger: left (LT) or right (RT)." },
            { "out:value", "How far the trigger is squeezed, 0 to 1." } } },
        { "Stick", "One thumbstick, raw: x and y from -1 to 1, up and right positive. Usually followed by a Deadzone and a "
                   "SplitAxes.",
          { { "side", "Which stick: left or right." },
            { "out:xy", "The stick's position (x, y), each -1 to 1." } } },
        { "DPad", "The D-pad as one direction (0 released, 1 up, then clockwise to 8 up-left) and four arrow gates. It stops "
                  "a rolled diagonal from firing a stray arrow.",
          { { "diagonal_mode", "latch: a diagonal locks out single arrows until you let go of the pad. delay: the lock ends a "
                               "moment after you leave the diagonal. off: the raw pad." },
            { "cardinal_delay_ms", "How long a single arrow must be held alone before it counts, in ms. 0 = at once." },
            { "release_delay_ms", "delay mode: how long after leaving a diagonal single arrows count again, in ms." },
            { "out:direction", "The direction: 0 released, 1 up, 2 up-right, 3 right ... 8 up-left." },
            { "out:up", "On while up is pressed." },
            { "out:down", "On while down is pressed." },
            { "out:left", "On while left is pressed." },
            { "out:right", "On while right is pressed." },
            { "out:pressed", "On while any D-pad button is held." },
            { "out:press", "Fires when the direction changes to a new one." },
            { "out:release", "Fires when the last D-pad button lets go." } } },
        { "Deadzone", "Ignores small stick movements near the centre, so a resting stick reads 0, then rescales so full throw "
                      "still reaches 1.",
          { { "mode", "scaled_radial: a round deadzone, smooth outside it (best for most uses). radial: round, with a step "
                      "at its edge. axial: each axis on its own." },
            { "inner", "The deadzone's size, 0 to 1 of full throw. 0.15 hides most stick drift." },
            { "outer", "Where full output is reached, 0 to 1. Below 1 reaches the top before the stick's edge." },
            { "in:xy", "A stick's raw position." },
            { "out:xy", "The position with the deadzone removed, -1 to 1." },
            { "out:inDeadzone", "On while the stick rests inside the deadzone." } } },
        { "SplitAxes", "Splits a stick into separate values: x and y (-1 to 1), and each direction on its own (0 to 1).",
          { { "in:xy", "A stick position (after a Deadzone, usually)." },
            { "out:x", "Left-right, -1 (left) to 1 (right)." },
            { "out:y", "Down-up, -1 (down) to 1 (up)." },
            { "out:up", "How far the stick is pushed up, 0 to 1." },
            { "out:down", "How far it is pushed down, 0 to 1." },
            { "out:left", "How far it is pushed left, 0 to 1." },
            { "out:right", "How far it is pushed right, 0 to 1." } } },
        { "Polar", "Turns a stick into how far it is pushed, in any direction, and which way it points. Put a Deadzone "
                   "before it.",
          { { "hold_below", "Pushed less than this (0 to 1), \"angle\" (out2) keeps its last value, so letting go doesn't change it." },
            { "in:xy", "A stick position (after a Deadzone, usually)." },
            { "out:magnitude", "How far the stick is pushed, whichever way: 0 to 1." },
            { "out:angle", "Which way it points, clockwise from up: 0 up, 0.25 right, 0.5 down, 0.75 left. It jumps between "
                           "1 and 0 as the stick passes up." } } },
        { "Rumble", "Makes the controller rumble when its inlet goes on. Wire an Interval into it as a keep-alive, so the "
                    "controller doesn't switch itself off.",
          { { "low", "The low (big) motor's strength, in %." },
            { "high", "The high (small) motor's strength, in %." },
            { "duration_ms", "How long each rumble lasts, in ms." },
            { "pad", "active: the controller in use. all: every connected controller." },
            { "in:trigger", "Rumbles once each time this goes on (a trigger, or a button press)." } } },

        // Shape
        { "Scale", "Maps one range of numbers onto another: e.g. a stick's 0 to 1 onto a delay feedback of 45 to 110.",
          { { "in_min", "The input value that maps to out_min." },
            { "in_max", "The input value that maps to out_max." },
            { "out_min", "What in_min becomes." },
            { "out_max", "What in_max becomes. Smaller than out_min flips the direction." },
            { "clamp", "1: never go past out_min / out_max. 0: keep going beyond them." },
            { "in:in", "The value to rescale." },
            { "out:out", "The rescaled value." } } },
        { "Curve", "Bends a 0 to 1 value so it moves slowly at first and faster later (or the other way): finer control "
                   "where you need it.",
          { { "shape", "power: x to the Amount. exp and log: steep at one end. scurve: gentle at both ends. audio: like a "
                       "volume knob." },
            { "amount", "How strongly it bends (power: the exponent; 1 = straight)." },
            { "bipolar", "1: bends -1 to 1 the same way on both sides of 0 (for stick x and y). 0: 0 to 1 only." },
            { "in:in", "The value to bend, 0 to 1 (or -1 to 1 when bipolar)." },
            { "out:out", "The bent value." } } },
        { "Smooth", "Lets a value glide instead of jumping, with separate times for going up and coming down.",
          { { "up_ms", "How long it takes to rise, in ms (about two thirds of the way)." },
            { "down_ms", "How long it takes to fall, in ms. Longer = it eases back after you let go." },
            { "in:in", "The value to smooth." },
            { "out:out", "The smoothed value." } } },

        // Logic
        { "Toggle", "Each trigger flips it on or off: tap a button once for on, again for off.",
          { { "initial", "1: starts on. 0: starts off." },
            { "in:toggle", "Each trigger flips the state." },
            { "in:reset", "A trigger here sets it back to the initial state." },
            { "out:on", "On or off." } } },
        { "Latch", "Remembers: \"set\" (in1) turns it on, \"reset\" (in2) turns it off, and it stays that way in between. E.g. allow an effect "
                   "once LB is pressed, until LB is released and the stick is back at rest.",
          { { "initial", "1: starts on. 0: starts off." },
            { "in:set", "Turning on turns the latch on (a trigger, a button or any on/off signal)." },
            { "in:reset", "Turning on turns the latch off. If both turn on together, \"reset\" wins." },
            { "in:reset_when", "If wired, a reset waits until this is on. A new \"set\" (in1) cancels the wait." },
            { "out:on", "On or off." } } },
        { "ChangeWhen", "An on/off switch that may only change while \"when\" (in3) is on, and holds in between. E.g. hand a stick over to "
                        "another effect only while the stick is at rest. With \"off\" (in2) unwired, it simply follows \"on\" (in1) "
                        "both ways while \"when\" is on: \"off\" needs no Compare or Logic not.",
          { { "in:on", "Turns it on, while \"when\" (in3) is on. With \"off\" (in2) unwired it also turns it off, when this is off (0.5 or less)." },
            { "in:off", "Turns it off, while \"when\" (in3) is on. If both are on, \"off\" wins. Unwired: the opposite of \"on\" (in1). Wire it only "
                        "if \"off\" needs a signal of its own; while neither is on, it holds." },
            { "in:when", "It may change only while this is on. What \"on\" (in1) and \"off\" (in2) did meanwhile is forgotten: only "
                         "what they are when this comes on counts. Unwired = always." },
            { "out:on", "On or off." } } },
        { "AllNew", "Waits until everything has happened again: fires once all its wired inlets are on, each having come on since it "
                    "last fired. E.g. a new song once both loops have ended: last song's loops don't count.",
          { { "in:a", "Must have come on since the last time, and still be on." },
            { "in:b", "The same. Unwired inlets are ignored." },
            { "in:c", "The same. Unwired inlets are ignored." },
            { "in:d", "The same. Unwired inlets are ignored." },
            { "in:when", "Must be on too, but may have been on all along. If it comes on last, it fires then. Unwired = always." },
            { "out:out", "Fires once, then waits for all of them anew." } } },
        { "LongPress", "Tells a tap from a hold: one button, two actions.",
          { { "ms", "How long you must hold for a long press, in ms." },
            { "in:gate", "A Button's \"held\" output." },
            { "out:long", "Fires once the button has been held for ms." },
            { "out:short", "Fires when the button is released before ms." } } },
        { "MultiTap", "Counts quick taps, so one button can do several jobs: tap once, twice or three times, or hold it. "
                      "A single tap waits for the window to close, so it answers a little late.",
          { { "window_ms", "How long to wait for another tap, in ms, from each press." },
            { "max_taps", "The most taps to count, 1 to 16. Reaching it answers at once, so set it no higher than you need." },
            { "min_taps", "Fewer taps than this do nothing." },
            { "offset", "Added to the taps for \"count\" (out6): -1 makes one tap 0, two taps 1." },
            { "hold_ms", "Holding the first press this long is a hold, not a tap, in ms. 0 = no holds." },
            { "default_value", "What \"count\" (out6) starts at, and goes back to after a hold." },
            { "in:gate", "A Button's \"held\" output." },
            { "out:tap1", "Fires after one tap." },
            { "out:tap2", "Fires after two taps." },
            { "out:tap3", "Fires after three taps." },
            { "out:tap4", "Fires after four taps (needs max_taps 4 or more)." },
            { "out:hold", "Fires once the first press has been held for hold_ms." },
            { "out:count", "The last number of taps, plus offset. It stays until the next taps or a hold." },
            { "out:live", "The taps so far while you are tapping, else 0." },
            { "out:decided", "Fires each time \"count\" (out6) is set: after any number of taps from min_taps up, or a hold." } } },
        { "Edge", "Turns an on/off signal into triggers: one when it turns on, one when it turns off. E.g. a stick "
                  "pushed past halfway, or the tuba starting and stopping.",
          { { "in:in", "The on/off signal to watch (a Value counts as on above 0.5)." },
            { "out:rise", "Fires once on the tick the input turns on." },
            { "out:fall", "Fires once on the tick the input turns off." } } },
        { "QuickRelease", "Notices a control let go quickly, e.g. a stick snapping back to the middle, as opposed "
                          "to eased back. Wire \"released\" (out2) to Delay JB's Kill to cut the echoes off when you let go of "
                          "the feedback stick.",
          { { "drop", "How far the value must fall (0..1) within window_ms to count as quick." },
            { "window_ms", "The time the fall must happen in, in ms." },
            { "rearm", "The fall must end below this; \"released\" (out2) turns off again once the value rises above it." },
            { "in:value", "The value to watch, e.g. a stick axis (0..1)." },
            { "out:snap", "Fires once when the value is let go quickly." },
            { "out:released", "On from a quick release until the value rises above rearm again." } } },
        { "Logic", "Combines on/off signals: and (all on), or (any on), xor (an odd number on), not (flips \"a\", in1).",
          { { "op", "and, or, xor over the wired inlets; not flips \"a\" (in1)." },
            { "in:a", "An on/off input." },
            { "in:b", "An on/off input." },
            { "in:c", "An on/off input." },
            { "in:d", "An on/off input." },
            { "out:out", "The result, on or off." } } },
        { "Compare", "Turns a value into an on/off signal by comparing it: on while \"a\" (in1) is >=, >, ==, !=, <= or < \"b\" (in2). E.g. on "
                     "while a stick is past 0.7, or while a menu is on item 2.",
          { { "op", "How \"a\" (in1) is compared: >= at least, > above, == equal, != not equal, <= at most, < below." },
            { "value", "What \"a\" (in1) is compared with while \"b\" (in2) is unwired." },
            { "hysteresis", "Stops flicker near the limit (not for == and !=): once on, \"a\" (in1) must move back this much "
                            "past it to turn off. 0 = off." },
            { "tolerance", "== and != only: how close counts as equal." },
            { "in:a", "The value to test." },
            { "in:b", "What to compare it with. Wired, it replaces the value setting." },
            { "out:out", "On while the comparison is true." } } },
        { "Select", "Picks one of four values by \"index\" (in1): e.g. a Menu choosing between four fixed settings.",
          { { "offset", "Subtracted from the index first: offset 1 makes index 1 pick \"value 0\" (in2)." },
            { "in:index", "Which value to pick: 0 is \"value 0\" (in2), 3 is \"value 3\" (in5)." },
            { "in:value 0", "The value picked by index 0." },
            { "in:value 1", "The value picked by index 1." },
            { "in:value 2", "The value picked by index 2." },
            { "in:value 3", "The value picked by index 3." },
            { "out:out", "The picked value." } } },
        { "Menu", "A number you step through with \"next\" (in1) and \"prev\" (in2), like a preset menu: 0, 1, 2 ... items - 1.",
          { { "items", "How many choices. Names, if given, sets this by itself." },
            { "wrap", "1: after the last choice comes the first again. 0: it stops at the ends." },
            { "initial", "The choice it starts on, from 0." },
            { "names", "Optional names for the choices, separated by commas." },
            { "in:next", "Steps to the next choice." },
            { "in:prev", "Steps to the previous choice." },
            { "in:set", "Jumps to the choice at \"value\" (in4)." },
            { "in:value", "The choice \"set\" (in3) jumps to." },
            { "out:index", "The current choice, from 0." } } },
        { "Layer", "Gives a button or the D-pad several jobs with modifier buttons: e.g. hold Start and A does something else.",
          { { "on_switch", "When a modifier changes while \"in\" (in1) is held. zero: it moves to the new bank, the old one reads 0. hold: it moves, the "
                           "old one keeps its last value. press: it stays with the bank where the press began." },
            { "none_change", "on_switch press only: a press on \"none\" (out1), when the layer changes before you let go. keep: on until you let go. "
                             "latch: stays on afterwards; press again to turn it off. off: goes off at once." },
            { "a_change", "on_switch press only: the same for a press on \"a\" (out2). keep, latch or off." },
            { "b_change", "on_switch press only: the same for a press on \"b\" (out3). keep, latch or off." },
            { "ab_change", "on_switch press only: the same for a press on \"ab\" (out4). keep, latch or off." },
            { "in:in", "What to route: a Button's \"held\" output, or an index (a D-pad direction)." },
            { "in:mod_a", "Modifier A (a held button)." },
            { "in:mod_b", "Modifier B (a held button). Unwired: a two-way shift on A alone." },
            { "out:none", "What comes in while no modifier is held." },
            { "out:a", "What comes in while only A is held." },
            { "out:b", "What comes in while only B is held." },
            { "out:ab", "What comes in while A and B are both held." } } },
        { "ValueGate", "Lets a value through only while open: e.g. lock a control out while another button is held.",
          { { "when_closed", "ignore: keep the value, skip changes made while closed. hold: keep it, jump on reopen. default: "
                             "go to Default value. ramp: glide there." },
            { "default_value", "The value it goes to while closed (default and ramp)." },
            { "ramp_ms", "ramp: how long the glide to Default value takes, in ms." },
            { "in:in", "The value to pass on." },
            { "in:open", "On = open. Unwired = always open." },
            { "out:out", "The value." } } },

        // Rig
        { "Target", "Moves a Rig block's parameter: the end of most bindings. The parameter is outlined blue in the inspector "
                    "while bound.",
          { { "node", "Which Rig block to move." },
            { "param", "Which of its parameters." },
            { "mode", "absolute: the input in the parameter's own units. normalized: 0 to 1 across its range (-1 to 1 when a stick axis or bend feeds a parameter centred on 0, like a DJ "
                      "Filter's sweep). relative: the "
                      "input nudges it up or down." },
            { "combine", "When several Targets move the same parameter: last wins, or add, multiply, max, min, or priority." },
            { "priority", "With several Targets on one parameter, a higher priority always wins." },
            { "rate", "relative: how fast a full input moves it, in ranges per second." },
            { "node_type", "If the block is deleted, the first block of this type with the same parameter is used instead." },
            { "in:in", "The value to write." } } },
        { "GraphAction", "On a trigger, changes the rig itself: bypass a block, switch its variant, or load a preset.",
          { { "action", "bypass: on/off. variant: switch the block's variant. preset: load a saved rig." },
            { "node", "Which Rig block (bypass and variant)." },
            { "arg", "bypass: toggle, on or off. variant: next, prev or a name. preset: the preset's name." },
            { "in:trigger", "Does it once each time this fires." } } },
        { "GateState", "Tells whether a Noise Gate in the rig is open or closed: \"is the tuba playing\" by a threshold, hold and "
                       "release you set yourself, on the gate. While the gate is opening or closing, \"open\" (out1) and \"closed\" (out2) are both off.",
          { { "node", "Which Noise Gate block in the rig." },
            { "node_type", "If that block is gone, the first block of this type is used." },
            { "out:open", "On while the gate is fully open (or bypassed)." },
            { "out:closed", "On while the gate is fully closed." } } },
        { "DelayState", "Tells whether a Delay in the rig has sound in its feedback loop, and how loud. A note counts from the moment "
                        "it goes in, before its first echo, and in the gaps between echoes.",
          { { "node", "Which Delay block in the rig. Right-click this block to find it in the Rig." },
            { "node_type", "If that block is gone, the first block of this type is used." },
            { "threshold_db", "How loud the loop must be to count as sounding, in dB (-100 to 0). -54 is a barely audible echo." },
            { "out:sounding", "On while the loop's peak is over the threshold." },
            { "out:level", "The loop's peak: 0 at -60 dB or less, 1 at 0 dB." } } },

        // Tempo
        { "EngineInput", "Reads the engine: the tempo and beat, or the tuba analysis (level, pitch, onsets).",
          { { "signal", "tempo (BPM), beat_phase / bar_phase (0 to 1), beat / bar (counts), playing, envelope (your level, 0 "
                        "to 1), pitch_hz, pitch_conf, onset. playing is the transport (Play); for whether you are "
                        "playing the tuba, use GateState." },
            { "out:value", "The signal's value." },
            { "out:trigger", "Fires on the signal's event: each beat, bar or onset, or when playing turns on." } } },
        { "TapTempo", "Tap a button in time to set the tempo; the first tap of a run lands on beat 1.",
          { { "round_bpm", "1: round the tempo to a whole BPM. 0: keep the exact average." },
            { "timeout_s", "A pause this long, in seconds, starts a new run of taps." },
            { "max_taps", "How many of the latest taps are averaged (2 to 16)." },
            { "average", "mean: every interval between the taps counts. trimmed_mean: the shortest and longest quarter (at least "
                         "one of each) are left out, so one uneven tap doesn't move the tempo; needs 4 taps." },
            { "in:tap", "Each trigger is one tap." },
            { "out:bpm", "The tempo the taps set." },
            { "out:tapped", "Fires on each tap." } } },
        { "Subdivision", "Turns an index into a note length at the current tempo: in ms, Hz and beats.",
          { { "table", "Which note lengths the index steps through: all, or only straight, dotted, triplet or quintuplet." },
            { "offset", "Added to the index: offset 5 makes index 0 the sixth length." },
            { "in:index", "Which note length, from 0." },
            { "out:ms", "The length in milliseconds (wire it to a delay's time)." },
            { "out:hz", "The rate in Hz (one per note length)." },
            { "out:beats", "The length in beats (quarter notes)." },
            { "out:subdiv", "The note length as a subdivision choice, for a synced block's Subdivision." } } },
        { "SubdivMap", "Gives each D-pad direction a note length: press one to switch a synced effect to it.",
          { { "initial", "The note length before any press." },
            { "up", "The note length for up (none = ignore)." },
            { "up_right", "The note length for up-right (none = ignore)." },
            { "right", "The note length for right (none = ignore)." },
            { "down_right", "The note length for down-right (none = ignore)." },
            { "down", "The note length for down (none = ignore)." },
            { "down_left", "The note length for down-left (none = ignore)." },
            { "left", "The note length for left (none = ignore)." },
            { "up_left", "The note length for up-left (none = ignore)." },
            { "in:direction", "A D-pad direction (0 to 8)." },
            { "in:enable", "Off: presses are ignored. Unwired = on." },
            { "out:subdiv", "The chosen note length, for a synced block's Subdivision." },
            { "out:changed", "Fires when a press picks a length." },
            { "out:repeat_hold", "On while you hold the direction of the length already chosen (e.g. flip an LFO)." } } },
        { "Clock", "The engine's beat as triggers and phases: a trigger on every beat, bar or note length, with swing.",
          { { "subdiv", "The note length \"subdiv\" (out5) fires on." },
            { "swing", "Delays every second note, in %: 50 % is a triplet swing." },
            { "in:reset", "Makes this moment beat 1." },
            { "out:beat_phase", "Where it is in the beat, 0 to 1." },
            { "out:bar_phase", "Where it is in the bar, 0 to 1." },
            { "out:beat", "Fires on every beat." },
            { "out:bar", "Fires on every bar line." },
            { "out:subdiv", "Fires on every note of Subdivision (swung)." } } },
        { "ControlLFO", "A slow wave for bindings, 0 to 1: free in Hz or locked to the tempo. Wire it through Scale into a "
                        "Target.",
          { { "sync", "free: Rate in Hz. sync: locked to the tempo, at Subdivision." },
            { "sync_mode", "On a Subdivision change while synced. off: smooth. lock: jumps onto the beat. cycle: lands on the "
                           "beat at the next bar." },
            { "rate_hz", "Cycles per second when free." },
            { "subdiv", "The length of one cycle when synced." },
            { "shape", "sine, tri, saw_up, saw_down or square." },
            { "phase", "Shifts the wave, 0 to 1 of a cycle." },
            { "in:reset", "Restarts the wave from its start." },
            { "out:value", "The wave, 0 to 1." } } },
        { "Transport", "On a trigger, works the engine clock: tap tempo, play, stop, or put beat 1 here.",
          { { "action", "tap, play, stop, toggle_play, align_beat_1 (the next bar line starts now), or beats_per_bar (sets the time "
                        "signature's top number to \"value\" (in2))." },
            { "in:trigger", "Does the action each time this fires." },
            { "in:value", "beats_per_bar: the number of beats, 1 to 16 (a MultiTap's \"count\", say). Other actions ignore it." } } },
        { "LooperState", "Reads a Looper: what it is doing, where it is in the loop, when each loop starts, and when and how it ended.",
          { { "node", "Which Looper block in the rig. Right-click this block to find it in the Rig." },
            { "node_type", "If that block is gone, the first block of this type is used." },
            { "out:state", "0 stopped, 1 armed, 2 recording, 3 playing, 4 overdubbing, 5 stopping." },
            { "out:position", "Where it is in the loop, 0 to 1." },
            { "out:recording", "On while recording or overdubbing." },
            { "out:loop_start", "Fires when recording starts and at the top of each loop." },
            { "out:finished", "Fires when a loop you told to stop has played to its end. Clearing it doesn't fire this. A "
                              "Dual-head looper only: an Overdub looper stops at once." },
            { "out:ended", "On once the looper has stopped, finished or cleared, until you use it again. Off before its first use." },
            { "out:played_out", "As \"ended\" (out6), but only if the loop played to its end. Stays off after a clear. A Dual-head looper only." } } },

        // Utility
        { "Interval", "Fires every few seconds, whatever the tempo. Into a Rumble, it keeps a wireless controller awake.",
          { { "period_s", "How often it fires, in seconds (up to 600). 240 keeps most controllers awake." },
            { "start", "after_period: first fires one period in. immediately: also fires when it starts." },
            { "in:enable", "Off stops it. Unwired = on." },
            { "in:reset", "Restarts the count." },
            { "out:trigger", "Fires once every period." },
            { "out:phase", "How far through the period it is, 0 to 1." } } },
        // MIDI
        { "MidiCC", "One MIDI controller (CC) from a device: a knob, fader, pedal or pressure pad. Its value 0 to 1.",
          { { "device", "Which MIDI device it listens to (switch devices on with MIDI... in the toolbar). any: every device. Red while the device isn't on." },
            { "channel", "Which MIDI channel, ch1 to ch16, or omni for all of them." },
            { "cc", "The controller number, 0 to 127." },
            { "out:value", "The controller's value, 0 (0) to 1 (127)." },
            { "out:changed", "Fires whenever a message for this controller arrives." } } },
        { "MidiNote", "One MIDI note (or any note) from a device: a key or pad. Held while it is down, with its velocity.",
          { { "device", "Which MIDI device it listens to (switch devices on with MIDI... in the toolbar). any: every device. Red while the device isn't on." },
            { "channel", "Which MIDI channel, ch1 to ch16, or omni for all of them." },
            { "note", "The note number, 0 to 127 (60 = C3, middle C), or -1 for any note." },
            { "out:gate", "On while the note is held." },
            { "out:velocity", "How hard the note was struck, 0 to 1." },
            { "out:note", "The note number (with any note: the last one played)." },
            { "out:press", "Fires when the note goes down." },
            { "out:release", "Fires when the note lets go (any note: when the last held note lets go)." } } },
        { "MidiBend", "The pitch bend wheel or strip of a MIDI device: -1 (down) to 1 (up), 0 at rest.",
          { { "device", "Which MIDI device it listens to (switch devices on with MIDI... in the toolbar). any: every device. Red while the device isn't on." },
            { "channel", "Which MIDI channel, ch1 to ch16, or omni for all of them." },
            { "out:bend", "The bend, -1 to 1." } } },
        { "MidiProgram", "Program changes from a MIDI device (often a preset or bank button), as an index.",
          { { "device", "Which MIDI device it listens to (switch devices on with MIDI... in the toolbar). any: every device. Red while the device isn't on." },
            { "channel", "Which MIDI channel, ch1 to ch16, or omni for all of them." },
            { "out:program", "The last program number, as an index: 0 is program 1." },
            { "out:changed", "Fires on every program change." } } },
        { "MidiPressure", "Aftertouch from a MIDI device: how hard a key or pad is pressed after it goes down, 0 to 1.",
          { { "device", "Which MIDI device it listens to (switch devices on with MIDI... in the toolbar). any: every device. Red while the device isn't on." },
            { "channel", "Which MIDI channel, ch1 to ch16, or omni for all of them." },
            { "source", "channel: one pressure for the whole channel. poly: per note." },
            { "note", "poly: which note, 0 to 127, or -1 for the last note played." },
            { "out:value", "The pressure, 0 to 1." } } },
        { "MidiCCOut", "Sends a MIDI controller (CC) to other gear whenever its value changes.",
          { { "device", "Which MIDI output it sends to (switch outputs on with MIDI... in the toolbar). TubaRig is TubaRig's own virtual port, which other apps on this Mac can listen to. Red while the output isn't on." },
            { "channel", "Which MIDI channel it sends on, ch1 to ch16." },
            { "cc", "The controller number, 0 to 127." },
            { "in:value", "The value to send, 0 (sent as 0) to 1 (127)." } } },
        { "MidiNoteOut", "Plays a MIDI note on other gear while its gate is on. With note_in hz and EngineInput's pitch_hz, "
                         "the tuba plays a synth.",
          { { "device", "Which MIDI output it sends to (switch outputs on with MIDI... in the toolbar). TubaRig is TubaRig's own virtual port, which other apps on this Mac can listen to. Red while the output isn't on." },
            { "channel", "Which MIDI channel it sends on, ch1 to ch16." },
            { "note", "The note when \"note\" (in3) isn't wired, 0 to 127 (60 = C3)." },
            { "velocity", "The velocity when \"velocity\" (in2) isn't wired, 1 to 127." },
            { "note_in", "number: \"note\" (in3) is a note number. hz: it is a frequency (e.g. EngineInput pitch_hz), "
                          "rounded to the nearest note." },
            { "in:gate", "The note sounds while this is on." },
            { "in:velocity", "How hard to play it, 0 to 1." },
            { "in:note", "Which note (a number, or Hz with note_in hz). A new note while \"gate\" (in1) is on replays." } } },
        { "MidiProgramOut", "Sends a MIDI program change to other gear (e.g. to switch its preset).",
          { { "device", "Which MIDI output it sends to (switch outputs on with MIDI... in the toolbar). TubaRig is TubaRig's own virtual port, which other apps on this Mac can listen to. Red while the output isn't on." },
            { "channel", "Which MIDI channel it sends on, ch1 to ch16." },
            { "program", "The program when \"program\" (in2) isn't wired, 1 to 128." },
            { "in:trigger", "Sends when this goes on." },
            { "in:program", "Which program, as an index: 0 is program 1." } } },
        { "ToVisuals", "Hands a value, a gate or a trigger to the visuals (the LED bell): there it comes out of the From Bindings "
                       "block with the same name. Nothing in the sound changes.",
          { { "name", "What the visuals call it, e.g. solo. Give each To Visuals block its own name. Right-click this "
                      "block to find its FromBindings block in the Visuals." },
            { "in:value", "A value to pass on, usually 0 to 1." },
            { "in:gate", "On or off, passed on as a gate." },
            { "in:trigger", "Each firing is passed on once." } } },

        // The Visuals canvas's own (engine/visuals/VisualBlocks)
        { "FromRig", "What a VFX Send in the Rig sends, 0 to 1: how loud something is, or how open a filter is. Put a VFX Send "
                     "in the Rig first, then choose it here.",
          { { "node", "Which VFX Send. Right-click this block to find it in the Rig." },
            { "node_type", "Filled in by itself: if that VFX Send is gone, the first one in the rig is used." },
            { "out:value", "The VFX Send's value, 0 to 1. It rests at 0 while the audio is off." } } },
        { "FromBindings", "What a ToVisuals block on the Bindings canvas passes on, e.g. a button or a stick. The buttons "
                          "themselves are wired there.",
          { { "name", "Which ToVisuals block, by its name. Right-click this block to find it in the Bindings." },
            { "out:value", "Its value." },
            { "out:gate", "On while its gate is on (at least one frame, however short the press)." },
            { "out:trigger", "Fires once for each of its triggers." } } },
        { "ManualLook", "Every setting of the picture in one block. A setting stays as you type it until a wire goes into the "
                        "inlet of the same name: then the wire moves it. Wire \"look\" (out1) into the LED Bell.",
          { { "brightness", "How bright it is, 0 to 1. The LED Bell's max_brightness still limits it." },
            { "radius", "How far out from the middle it is lit: 0 is only the middle, 1 all the way to the rim." },
            { "width", "How much of each arm is lit: 0 nothing, 1 the arms touch." },
            { "curve", "Bends the arms into a swirl: 0 straight, -1 and 1 bent the most, each to its own side." },
            { "divisions", "How many arms. Whole numbers are clean; in between there is a seam. Around 4 it sends 3 or 5 "
                           "instead, as four bent arms look like a swastika." },
            { "rotation", "Turns the arms, in arms: 1 moves each arm to where the next one was, so it looks like 0." },
            { "gradient", "Moves the colors along: 1 is once through all of them, so it looks like 0." },
            { "hue", "The first color: 0 red, 0.25 yellow, 0.38 green, 0.63 blue, 0.75 purple, 1 red again." },
            { "rotation_speed", "Turns the arms by itself, in arms per bar at the tempo. Below 0: the other way." },
            { "gradient_speed", "Moves the colors by itself, in times through per bar. Below 0: the other way." },
            { "fade_in", "How bright each arm is at its first edge: 1 a hard edge, 0 it fades in from dark." },
            { "fade_out", "How bright each arm is at its other edge: 1 a hard edge, 0 it fades out to dark." },
            { "peak", "Where an arm is brightest, from its first edge (0) to its last (1). You only see it with a fade." },
            { "pattern", "Which way the colors run: along the arms, outward, around, or straight across. The preview only "
                         "hints at the last six, from rainbow on." },
            { "hue_span", "How many colors: 0 one color, 1 the whole rainbow, starting at hue." },
            { "volume", "How bright the colors themselves are, 0 to 1." },
            { "volume_swing", "Makes some of the colors brighter and others darker, 0 to 1." },
            { "saturation", "0 white, 1 full color." },
            { "in:brightness", "Moves the brightness, 0 to 1." },
            { "in:radius", "Moves the radius, 0 to 1." },
            { "in:width", "Moves the width, 0 to 1." },
            { "in:curve", "Moves the curve, -1 to 1 (0 straight)." },
            { "in:divisions", "Sets the number of arms." },
            { "in:rotation", "Turns the arms, on top of rotation_speed." },
            { "in:gradient", "Moves the colors, on top of gradient_speed." },
            { "in:hue", "Moves the first color, 0 to 1." },
            { "out:look", "The whole picture. Wire it into the LED Bell." } } },
        { "Look", "One picture for the bell with room for chance: each line stays fixed, is drawn at random, or is moved by a signal. "
                  "Wire \"look\" (out1) into a Scenes block, which says when it shows and gives it the signal.",
          { { "name", "What the Scenes table calls it, e.g. Radius." },
            { "brightness", "How bright, 0 to 1. The first box says where the value comes from. fixed takes one value; song and change take a "
                            "range (0.5..1) or a list (0.5, 1); driven and mod take from > to." },
            { "radius", "How far out from the middle it is lit: 0 only the middle, 1 all the way to the rim. driven 0 > 1 grows with the signal." },
            { "width", "How much of each arm is lit: 0 nothing, 1 the arms touch." },
            { "curve", "Bends the arms: 0 straight, -1 and 1 the most, each to its own side. driven 0 > -0.4, 0.4 bends one way, and the other way "
                       "the next time." },
            { "divisions", "How many arms, in whole numbers. A Divisions block on \"divisions\" (in4) comes first." },
            { "rotation_speed", "How fast the arms turn, in arms per bar. Below 0: the other way." },
            { "gradient_speed", "How fast the colors move, in times through per bar. Below 0: the other way." },
            { "fade_in", "How bright each arm is at its first edge: 1 a hard edge, 0 (or below) it fades in from dark." },
            { "fade_out", "How bright each arm is at its other edge: 1 a hard edge, 0 it fades out to dark. opposite: minus what fade_in was drawn, so "
                         "with change -0.75..0.75 there only one edge is ever bright." },
            { "peak", "Where an arm is brightest, from its first edge (0) to its last (1). You only see it with a fade." },
            { "pattern", "Which way the colors run. song and change take a list of names; divisions*3 counts three times. Names: divisions, outward, "
                         "inward, clockwise, counterclockwise, north, north_east ..." },
            { "direction", "as_set: the arms turn as rotation_speed says. with_divisions: the other way whenever their number went down." },
            { "in:drive", "Moves the driven lines, 0 to 1. Leave it unwired in a Scenes: the slot that shows this look gives it its signal." },
            { "in:mod_1", "Moves the lines set to mod_1, 0 to 1." },
            { "in:mod_2", "Moves the lines set to mod_2, 0 to 1." },
            { "in:divisions", "The number of arms, from a Divisions block." },
            { "in:change", "Draws everything anew. Only needed without a Scenes, which does it by itself." },
            { "out:look", "The picture. Wire it into Scenes, or straight into the LED Bell to see it alone." } } },
        { "Scenes", "Decides what the bell shows. Each slot (e.g. Drum, Bass, Solo) has one Look for the whole song, drawn from the ones ticked "
                    "for it. The slot whose \"show\" inlet fired last is on; changes go through black.",
          { { "slot_1", "A slot: click its name to change it. The boxes are the looks it may use: filled yes, empty no, blue the one drawn. lock "
                        "keeps that one in the next songs too." },
            { "slot_2", "The second slot: its name, the looks it may use, and its lock." },
            { "slot_3", "The third slot: its name, the looks it may use, and its lock." },
            { "slot_4", "The fourth slot: its name, the looks it may use, and its lock. A slot with nothing wired to it takes no part." },
            { "neighbors_differ", "yes: a slot never gets the look of the slot before it, nor the first slot the last one's of the song before." },
            { "draw_again", "Draws new looks for all slots that aren't locked, as a new song does." },
            { "fade_out_ms", "How long a change takes to go dark." },
            { "fade_in_ms", "How long it takes to come back." },
            { "idle_fade_ms", "How long it takes to go dark before the idle look, and to come back with it." },
            { "idle_dark_ms", "How long it stays dark before the idle look. A slot whose \"show\" inlet fires ends it at once." },
            { "glide_ms", "How long the light takes to pass from the old slot's signal to the new one's." },
            { "shape_glide_s", "How long the arms' soft edges (fade_in, fade_out, peak) take to reach the new look's, in seconds." },
            { "slot_1_pattern", "Which way the colors run while slot 1 shows. look: as its look says. fixed, song and change take names, as a "
                                "Look's pattern does, and come before it." },
            { "slot_2_pattern", "The same for slot 2." },
            { "slot_3_pattern", "The same for slot 3." },
            { "slot_4_pattern", "The same for slot 4." },
            { "slot_1_looks", "The looks ticked for slot 1." },
            { "slot_1_lock", "The look slot 1 is locked to." },
            { "slot_2_looks", "The looks ticked for slot 2." },
            { "slot_2_lock", "The look slot 2 is locked to." },
            { "slot_3_looks", "The looks ticked for slot 3." },
            { "slot_3_lock", "The look slot 3 is locked to." },
            { "slot_4_looks", "The looks ticked for slot 4." },
            { "slot_4_lock", "The look slot 4 is locked to." },
            { "in:new_song", "Draws the looks for a new song, e.g. from a LooperState's \"finished\", or an AllNew over two of them." },
            { "in:idle", "When it goes on, the idle look shows, until a slot's \"show\" inlet fires. With \"idle_look\" (in17) unwired, nothing happens." },
            { "in:show_1", "Brings slot 1 up." },
            { "in:drive_1", "Slot 1's signal, 0 to 1: moves the driven lines of its look." },
            { "in:show_2", "Brings slot 2 up." },
            { "in:drive_2", "Slot 2's signal, 0 to 1." },
            { "in:show_3", "Brings slot 3 up." },
            { "in:drive_3", "Slot 3's signal, 0 to 1." },
            { "in:show_4", "Brings slot 4 up." },
            { "in:drive_4", "Slot 4's signal, 0 to 1." },
            { "in:look_1", "Look number 1 of the table." },
            { "in:look_2", "Look number 2 of the table." },
            { "in:look_3", "Look number 3 of the table." },
            { "in:look_4", "Look number 4 of the table." },
            { "in:look_5", "Look number 5 of the table." },
            { "in:look_6", "Look number 6 of the table." },
            { "in:idle_look", "What shows while idle." },
            { "out:look", "What to show now. Wire it through a Palette into the LED Bell." },
            { "out:changed", "Fires in the dark moment of every change." },
            { "out:song", "Fires in the dark moment when a new song's looks take over (at once while idle). Wire it to a Palette's \"draw\"." },
            { "out:showing", "Which slot is on, 1 to 4; 0 is idle." } } },
        { "Divisions", "Picks how many arms: a whole number, at random, whenever a Look it is wired to comes up. Never 4 (bent, they look like a "
                       "swastika). It can drift to the next number, in time with the bars.",
          { { "range", "What it picks from: 1..6, or a list like 2, 3, 5..7. auto: 1 to 252, or what suits straight strips." },
            { "never", "Numbers it never shows nor passes: a drift turns around before them. 4 always counts. With the index mask nothing is "
                       "left out: there they are harmless." },
            { "skip", "Numbers it doesn't pick or rest on, but may glide past. auto: the ones that make a donut on the spiral bell (8, 13, 21 ...)." },
            { "drift", "on: it moves on to the next number, step by step. every_other: every second time it picks." },
            { "bars_per_step", "How many bars each step of the drift takes. Steps begin on the bar line. any: 1, 2, 4 or 8, drawn each time it picks." },
            { "in:pick", "Picks another number now." },
            { "out:divisions", "How many arms. Wire it into the \"divisions\" inlet of one or more Looks." } } },
        { "Palette", "Gives what passes through its colors: each value fixed, or drawn at random. The bell blends to new colors in about a second.",
          { { "hue", "The first color: 0 red, 0.25 yellow, 0.38 green, 0.63 blue, 0.75 purple. fixed takes a value; random a range (0..1) or a list." },
            { "hue_span", "How many colors: 0 one color, 1 the whole rainbow, starting at hue." },
            { "volume", "How bright the colors themselves are, 0 to 1." },
            { "volume_swing", "Makes some of the colors brighter and others darker, 0 to 1." },
            { "saturation", "0 white, 1 full color." },
            { "in:look", "The picture that gets the colors." },
            { "in:draw", "Draws the random ones anew, e.g. from Scenes' \"song\"." },
            { "out:look", "The same picture in these colors. Wire it into the LED Bell." } } },
        { "LedBell", "The bell on the USB port. What comes into \"look\" (in1) is what it shows; with nothing wired it is dark. It finds "
                     "the bell by itself, also after the cable was out.",
          { { "on", "off: the bell goes dark, and other programs (Max) can use its port." },
            { "max_brightness", "The brightest it may get, in %. Everything is scaled down to it." },
            { "mask", "How the arms are cut. angle: like a pie, with a seam unless divisions is whole. index: along the spiral, "
                      "never a seam, in moire patterns." },
            { "delay_ms", "Shows everything this much later, up to 500 ms, to line it up with the sound." },
            { "usb_serial", "Only with two bells plugged in: the USB serial number of the one to use. Empty: the first found." },
            { "layout", "Where the LEDs are. For now only the preview here follows it: spiral is the sousaphone bell, spokes "
                        "are straight strips from the middle to the rim." },
            { "strips", "spokes: how many strips." },
            { "strip_leds", "spokes: how many LEDs each strip has." },
            { "in:look", "What to show, from a Look, a Palette or a Scenes." },
            { "in:index_mask", "If wired, it decides instead of mask: on is index, off is angle. E.g. a Toggle that each new song flips." } } },

        // OSC
        { "OscSend", "Sends a value to another program as an OSC message over the network (UDP): e.g. to a program "
                     "driving LEDs.",
          { { "address", "The OSC address, starting with / (e.g. /leds/brightness)." },
            { "host", "The computer to send to: 127.0.0.1 is this Mac; or another computer's name or IP address." },
            { "port", "The UDP port the other program listens on, 1 to 65535." },
            { "arg_type", "float: the value as is. int: rounded to a whole number. bool: true above 0.5. none: no value, just "
                      "the address (a go message)." },
            { "mode", "change: sends whenever the value changes. trigger: only when \"send\" (in2) fires." },
            { "rate_hz", "change mode: at most this many messages a second (the last value always arrives). 0 = every change." },
            { "in:value", "The value to send." },
            { "in:send", "Sends now, whatever the mode." } } },
    };
    return t;
}

namespace
{
const Block* find (const std::string& type)
{
    for (const auto& b : all())
        if (type == b.type)
            return &b;
    return nullptr;
}

std::string textFor (const std::string& type, const std::string& id)
{
    if (const auto* b = find (type))
        for (const auto& t : b->texts)
            if (id == t.id)
                return t.text;
    return {};
}
} // namespace

std::string about (const std::string& type)
{
    const auto* b = find (type);
    return b != nullptr ? b->about : "";
}

std::string settingText (const std::string& type, const std::string& key) { return textFor (type, key); }

std::string portText (const std::string& type, bool input, const std::string& name)
{
    return textFor (type, (input ? "in:" : "out:") + name);
}

} // namespace tubarig::bdescriptions
