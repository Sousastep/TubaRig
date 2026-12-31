// SPDX-License-Identifier: GPL-2.0-or-later
// What an AI needs to write a script for the Script block (get_script without an id). The example in it
// is compiled by the tests.
#include "engine/control/ControlHandler.h"

namespace tubarig::control
{

const char* scriptGuide()
{
    return R"guide(Scripts are written in YDSP, YUP's DSP language (Faust and Cmajor are close relatives). A text has one or more `processor`s and exactly one `graph`, which names what the block connects to.

THE BLOCK
- Sound inputs: one (mono: the script then runs once per channel, if it also has one output) or two (left, right). Outputs: one or two. All float.
- Further inputs by name, all optional: `sidechain` (or `sideL`, `sideR`) is the block's sidechain inlet; `mod` its orange inlet, 0 to 1; `pitch` the note played in Hz, 0 before the first one (or the pitch inlet's); `env` how loud the tuba is, 0 to 1. Unwired sidechain and mod are 0.
- `hostTempo` is the tempo in BPM (float (hostTempo)); `hostPpq` the position in quarter notes; `hostPlaying` whether it runs.
- Each `input parameter` becomes a param of the block, which bindings can drive. Not named trim_in, trim_out or bypass: the block has those, so no bypass of your own. TubaRig already moves every param smoothly over 20 ms, except choices, whole numbers and switches.
- No event inputs (no MIDI), no imports but the standard library (std.*), at most 48 params and 256 MB.
- The output is held at +6 dBFS. Aim for about the level that came in: the user is playing through it.
- `declare name "..."` shows on the block; `declare description "..."` in its help.

THE LANGUAGE
- `process { }` runs once per sample. `state` keeps values between samples, starting at 0; arrays have a fixed size: state float line[96000];
- Types: float, int, bool. A float needs a cast to become an int: int (x). `let x = ...;` is constant, `float x = ...;` can change.
- for i in 0..8 { } with fixed bounds only; if / else; no while, no recursion, no allocation. An index out of range reads 0; wrapIndex (i, n) wraps one.
- sampleRate, samplePeriod, pi. abs sqrt min max floor sin cos tan tanh exp log log10 pow clamp (x, lo, hi) lerp (a, b, t) select (condition, ifTrue, ifFalse) smooth (x, seconds).
- `x'` is x one sample ago; x @ 100 is x 100 samples ago (a fixed number).
- `in` and `out` may only be names of streams. Statements end with a semicolon.
- [[ name: "Shown", min: 0.0, max: 1.0, unit: "Hz" ]] describes a param; mid: puts a value at the middle of its slider; values: { "A", "B" } makes it a choice (min 0, max: number of values - 1).
- node fx = Name * 4; runs a processor at four times the sample rate: do that for distortion. Its latency is compensated.
- Guard against dividing by zero and against log or sqrt of less than zero. Feedback must stay below 1, or pass through tanh.

EXAMPLE (a resonant low-pass whose cutoff follows the note, opened by mod)
```ydsp
declare name "Note Filter";
declare description "A low-pass that stays a number of octaves above your note.";

processor Filter {
    input stream in, pitch, mod;
    output stream out;
    input parameter float octaves = 2.0 [[ name: "Above the note", min: 0.0, max: 6.0, unit: "oct" ]];
    input parameter float open = 2.0 [[ name: "Mod opens", min: 0.0, max: 5.0, unit: "oct" ]];
    input parameter float peak = 2.0 [[ name: "Resonance", min: 0.5, max: 10.0 ]];
    state float s1, s2, hz = 58.0;

    process {
        if (pitch > 20.0) { hz = hz + (pitch - hz) * (1.0 - exp (-samplePeriod / 0.02)); }
        float cutoff = clamp (hz * pow (2.0, octaves + open * mod), 20.0, 0.4 * sampleRate);
        float g = tan (pi * cutoff * samplePeriod);
        float k = 1.0 / peak;
        float a = 1.0 / (1.0 + g * (g + k));
        float v3 = in - s2;
        float band = a * (s1 + g * v3);
        float low = s2 + g * band;
        s1 = 2.0 * band - s1;
        s2 = 2.0 * low - s2;
        out = low;
    }
}

graph Main {
    node fx = Filter;
    input fx.in;
    input fx.pitch;
    input fx.mod;
    output fx.out;
    input fx.octaves;
    input fx.open;
    input fx.peak;
}
```
)guide";
}

} // namespace tubarig::control
