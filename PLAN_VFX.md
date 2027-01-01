# TubaRig: visuals for an LED bell (milestone 14)

**Date:** 2026-12-21. From the human's request and answers, and a reading of SousaVFX and SousaFX.
**Status:** 14a-14d done; 14e built (the human prefers whole divisions, no seam setting needed) and 14f running on the Pi (2026-12-22). Open: the human's hour of playing with the bell, and a replug on the Pi.

**Goal.** TubaRig drives the human's LED sousaphone bell, doing what `SousaVFX.rnbopat` does today, but
built from a few blocks that are easy to read and change. It runs on the Mac and on the Raspberry
Pi 5 (milestone 13), so a gig needs less gear to carry: the Pi, the interface, the gamepad and the bell.

**Sources** (read only; never edit them from here), in `~/Documents/Max 8/Projects/`:
- `sousaVFX-teensy/SousaVFX/`: the Teensy firmware. `sousaVFX-teensy/SousaVFX-maxteensy/patchers/SousaVFX.rnbopat`: the logic.
- `SousaFX-rnbo/patchers/`: `jb.vfxenvouts`, `jb.stutterwrap`, `jb.stutter_quad`, `jb.looper_trio`, `timefxbypass`.
- `sousaFX-rpi-scripts/oscserial.cpp`: the Pi's current sender (this milestone replaces it).

## 1. Decisions

1. **A Visuals canvas**, beside Rig, Bindings and Perform. It uses the shared canvas framework.
2. **The Teensy calculates the pixels.** TubaRig sends the 18 parameter bytes (`VFXParams`) the
   firmware already expects. (Since 2026-12-22 the firmware also takes two more, the low bytes of rotation and gradient, against
   flicker; TubaRig asks it, and sends older firmware the 18.) The hardware is a **Teensy 3.2** (no
   floating-point unit), so don't give it more to calculate.
3. **The visuals run on their own thread**, about 260 times a second, never on the audio thread.
   A fault or a slow frame there can't glitch the sound.
4. **Mac and Pi from the same code.** Everything but the canvas lives in `engine/visuals/` and needs
   no GUI. Developed on the Mac; gigs are on the Pi.
5. **For LED bells, not all lighting** (§7). Built for the human's bell now, without anything that
   would shut out another player's.
6. **Today's look is the reference.** 14e reproduces SousaVFX (§2) before anything new is added.
   Differences are deliberate and listed in §5.

## 2. What SousaVFX does today

Worked out from the patch, so nobody has to read it again. In 14e the patch itself was run (`scripts/sousavfx-reference`), and what
reading had got wrong is corrected in 2.6.

### 2.1 Three slots, four looks

Three instruments ("slots") each have a control signal:

| Slot | Signal that drives it |
| --- | --- |
| Drum | drum envelope: 55 ms RMS, -44..-7 dB mapped to 0..1, smoothed 10 ms up / 200 ms down |
| Bass | the filter modulation, after the stutters and looper (§4) |
| Solo | the tuba envelope |

A change of slot glides from one signal to the other over 700 ms (sine-shaped).

A look is mostly "which one parameter follows the signal":

| Look | What follows the signal | When it isn't the driven one |
| --- | --- | --- |
| 1 Radius | 0..255 | full |
| 2 Width | from a small random minimum (0.1-6 %) up to full | random, 50-100 % |
| 3 Curve | from straight (0.5) to 0.3 or 0.7, alternating | random: one of 7 steps, 0.2-0.8 |
| 4 Brightness | 20..255 | full |

Everything is then scaled by a maximum brightness (66 %).

### 2.2 How the three looks are chosen for a song

This is the part the human finds hardest to change. The `uzi` / `random` / `switch` / `sel` loop does this:

1. Take the slots in order: Drum, Bass, Solo.
2. For each, pick a look at random from those the slot may use:

   | Slot | Radius | Width | Curve | Brightness |
   | --- | --- | --- | --- | --- |
   | Drum | yes | yes | | |
   | Bass | yes | yes | yes | |
   | Solo | yes | yes | | yes |

3. If it is the same as the previous pick, pick again. So Bass differs from Drum and Solo differs
   from Bass, but Drum and Solo may match. The last pick is remembered between songs, so
   the new Drum look also differs from the old Solo look.

That is the whole rule. It allows ten combinations.

### 2.3 Which slot is showing

- **Drum:** the drums start while the drum looper is stopped or recording.
- **Bass:** the tuba starts while the bass looper is stopped or recording.
- **Solo:** the tuba starts while the bass looper is playing or stopping. (The patch's comment says
  the opposite of its wiring here; the wiring is what plays, and it makes musical sense.)
- **Solo**, from Bass: the solo control is on while the tuba plays.
- **Bass**, from Solo: the bass looper's stutter is on while the tuba is silent.
- **Idle:** nothing has played, looped or soloed for about 12 s.

A change dims to black over 100 ms, switches, and comes back over 100 ms.

### 2.4 What is re-rolled, and when

- **Per song** (and every 90 s while idle): the palette: hue base any, hue span 20-199, volume 200,
  volume swing 10-99, saturation 100-254. Per song only: the three looks, and the mask type flips between
  angle (has a seam) and index from center (seamless).
- **On every look change:** divisions, rotation speed (0.7, 0.8, 0.9, 1.1, 1.2, meant to include
  1.3), gradient speed (-4, -3, -2, -1.5, 1.5, 2, 3, 4), fade in / fade out (three shapes) and peak
  position (5-247), the last three gliding over 3 s; the pattern (Solo: any of the 13 palette patterns; Drum
  and Bass: divisions 3/9, outward 3/9, inward, clockwise, counter-clockwise 1/9 each); and the
  resting values of 2.1. `urn` avoids repeats.
- **New song** = the drum kit is randomized, which SousaFX does when the drum looper goes from
  stopping to cleared.
- **Idle:** full radius and brightness, no curve, the divisions pattern, angle mask, the width moving
  slowly with the main phasor, divisions drifting one step every 2 bars.

### 2.5 Divisions, and the gen~ patcher

Every look change picks a whole number of divisions: 1-252, or 1-6 for the Curve look. With the
angle mask it refuses 4 (a swastika) and 8, 13, 21, 34, 55, 89, 144, 233 (Fibonacci numbers, which make a
donut on a Fibonacci layout) and picks again.

On every other Width look, and while idle, the divisions **drift**. The `gen~` is only a counter
that waits for the bar line:
- Its input is a 0..1 ramp that takes 1, 2, 4 or 8 bars. It counts the ramp's wraps and outputs
  count + ramp: 0 → 1 → 2 and so on, smoothly.
- A reset doesn't act at once: it is remembered until the next wrap, so drifting starts and stops on
  the line. Stopping rounds to the nearest whole number.
- That number is added to the picked one (wrapping from 255 to 1). With the angle mask its fraction is
  then eased, so it lingers near whole numbers and moves quickly between them.

**Two faults**, probably the "a little broken" the human sees:

1. **Whole numbers aren't sent as whole numbers.** The patch multiplies by 255 and splits by 256;
   the firmware reads high + low / 256. So 4 arrives as 3.98, 100 as 99.61, **128 as 127.5**, and
   234, which is allowed, as 233.09: almost the forbidden 233. A fraction leaves a visible seam
   with the angle mask. The fix is to multiply by 256.
2. **The forbidden list only checks the picked number.** Drifting up from 1, 2 or 3 goes through 4
   and, because of the easing, lingers there.

### 2.6 What running it showed (14e)

- **Rotation and gradient numbers are bars per turn**, not turns per bar: 0.77-1.43 and 0.25-0.67 turns per bar. (`rate~` divides by them.)
- **The arms turn forward when their number went up** from the last look to this one, backward when it went down.
- **Fades:** one of fade in / fade out is always 0, the other anything up to 0.75.
- **Drift:** 1, 2, 4 or 8 bars per step, drawn at each pick; always upward. A drift can run on into the next look.
- **Idle:** out over 300 ms, 3 s of dark, back over 1 s. The mask is **index** (no seam), a step takes **4** bars, the width swings 25-86 % over 31 bars.
- **The mask doesn't flip per song.** The message that should toggle it arrives as a 0 and sets it: angle for good, from the first new song on.
- The drums count as playing until about 0.2 s after their envelope has fallen below 0.1.

## 3. The signal path

```
Rig (audio thread)          Bindings (audio thread)
  VFX Send "bass" ...         To Visuals "solo" ...
          \                     /
           lock-free queue of timed snapshots
                     |
       Visuals program (its own thread, ~260 Hz)
                     |
          18 values  ->  LED Bell output (serial)
                     ->  preview on the canvas
```

- The compiler lists every source the Visuals canvas uses. The audio thread copies their values into fixed-size
  snapshots (at least one per 128 samples, so a 1024 buffer still moves smoothly), each
  stamped with its sample time and the tempo clock. Queue full: drop, never wait.
- **Triggers are counted, not sampled**, so none is missed between two frames.
- The visuals advance in stream time, with a stored random seed, so replaying a take
  gives the same show. The visuals need no tuba and no LEDs to be worked on.
- With audio stopped, the thread keeps running on its own clock (idle still works).

### 3.1 How the Bindings canvas and the Visuals canvas connect

The human's question. Both of their ideas, split by what a block does:

- **Blocks that only read the engine are on both palettes:** Looper State, Gate State and Engine
  Input (tempo, pitch, is playing, onsets). "New song" is then wired where it is used.
- **Controllers stay in Bindings:** gamepad and MIDI. A **To Visuals** block there (a name; value, gate or trigger)
  appears in Visuals as **From Bindings**. So a button's meaning, with its layers and combos, is decided in one place.
- Shapers and logic (Scale, Curve, Smooth, Compare, Logic, Edge, Latch, Toggle...) are on both.
  Each block type is marked bindings, visuals or both.

**Looper State gets a `finished` trigger:** it fires when a loop goes from stopping to stopped, SousaFX's new
song signal. Clearing a loop with a double tap while it plays doesn't fire it. The Overdub looper has no
stopping state, so there the human wires another trigger.

The same trigger can drive the Randomize of a Sampler (since 2026-12-26), for a new kit with each song.

## 4. Modulation through stutters and loopers

The light should follow the wobble that was *recorded*, not the one being played now.

- **Stutter and both Loopers** get a modulation inlet `mod` and two outlets, `mod dry` and `mod wet`,
  after the audio ports and mirroring the audio outlets. The samples are written and read at the
  same positions as the audio, so reverse, acceleration and overlapping loop tails all match.
- As in SousaFX, the Stutter's grain window and on/off fade apply to it (the light dips between
  grains); the band-pass, autopan, level and accel dip don't.
- Overdub: a new layer adds to the lane, limited to 0..1. Undo and redo restore it with the audio.
- The lane skips the Delay between them: wire the Stutter's `mod wet` straight to the Looper's `mod`.
- Memory: a Dual-head looper's lane is 96 s, about 18 MB at 48 kHz; Overdub keeps several layers, so
  more. Allocated by the compiler the first time `mod` is wired (`ModLane`), never on the audio thread.
- Unwired, the blocks sound and cost exactly as before.

**VFX Send** (Rig, I/O): named like any block, with two inlets instead of a Detect setting, because an inlet takes
either audio or modulation cords: `mod` (0..1, used as it is) and `audio` (its envelope, with floor, top, attack and
release; the defaults are the drum envelope of 2.1). Everything wired adds up and is limited to 0..1. It has no
audio output and adds no latency.

### 4.1 The bass signal: a second Env Window

**Decided: a second Env Window on the canvas, not a change to the block.** It already does the job:

| Env Window setting | For the audio | For the visuals |
| --- | --- | --- |
| `gating` inlet | wired to the Noise Gate | unwired (no transient helper) |
| Ceiling | 93.7 % | 100 % |
| Everything else | | same |

A second outlet would save a box but would hide these differences inside the block, and couldn't use its
own Smooth or window. The cost: if a control moves the first one's Position, add a second Target for this one.

SousaFX then blends the tuba envelope and the LFO by this position, with a steep curve, "so the visuals
distinctly display the wobble even when it's just barely audible". **Mod Crossfade gets a `Curve`** (1-8,
default 1 = today's behaviour) for that: A's share is (1 - position)^Curve and B gets the rest. With A = the
envelope, B = the LFO and Curve 6, it is SousaFX's formula. SousaFX also mutes the result while the main noise
gate is closed. **Decided in 14a:** Mod Crossfade has a `mute` inlet for it, wired from the Noise Gate's
`isGating`. It has to come before the Stutter and the Looper, as in SousaFX: at the VFX Send it would also darken a
loop that plays on after you stop.

## 5. The Visuals blocks

- **Look.** Every bell parameter in one panel: brightness, radius, width, curve, rotation, gradient speed,
  fades, peak, pattern. Each row is *Fixed*, *Random* (range or list, re-rolled *per song* or
  *every change*) or *Driven* (from, to). A Look has one `drive` signal, given to it by the slot
  that shows it, so the same Look works for drums or solo. Two more inlets, `mod 1` and `mod 2`, are for new
  ideas. Values are 0..1 or real units (divisions, turns per bar), never bytes.
- **Scenes.** The replacement for 2.2 and 2.3. Its panel is the table of 2.2: slots down, Looks
  across, a tick where a slot may use a Look, plus *Neighbors must differ*. Each slot has a `show` trigger and a `drive`
  inlet; `new_song` draws again; `idle` is a gate. It owns the dim-switch-return times and the 700 ms glide.
  The panel shows what was drawn, with **Draw again** and a lock per slot.
  Adding a Look means wiring it in and ticking boxes.
- **Divisions.** The replacement for 2.5. It has two lists: **Never** (4) and **Skip** (the Fibonacci
  numbers), with a range, and drift (off, on, or every other time; 1, 2, 4 or 8 bars per step).
  - *Never* holds at the output, whatever happened before: drift turns around before reaching the number
    (from 3 it goes back down), and nothing between 3.5 and 4.5 is ever sent.
  - *Skip* is never picked and never lingered on: a drift glides from 7 to 9 in one step.
  - Both apply with the angle mask only, as today.
  - The Skip list and the useful range come from the bell's **layout** (§7): the donut numbers belong to the
    human's spiral. Never 4 applies to every bell.
- **Palette.** The five palette values, each fixed or random, re-rolled by a trigger.
- **LED Bell** (output). The connected bell, maximum brightness (66 % default), mask type, on/off, and a
  delay in ms to line the light up with the sound.
- **Sources:** From Rig (a VFX Send), From Bindings, and the shared ones of 3.1.

The canvas needs one new cord type, `look`, from Look to Scenes.

**As built in 14d**, where it differs from the list above:
- A Look's row is one text, "mode value" (`engine/visuals/DrawRow.h`): `fixed`, `song`, `change` (once each time the Look comes up), `driven`,
  `mod_1`, `mod_2`. The driven ends may be drawn too (`0 > -0.4, 0.4`), as Curve needs.
- `drive` and "you come up now" reach a Look from the Scenes behind it, not by a wire (that would be a loop), one frame late.
- Scenes has 4 slots and 6 looks, plus an `idle_look` inlet, and outlets `changed`, `song` (for Palette's `draw` and the mask Toggle) and
  `showing`. The dim after `idle` waits for the human's own LongPress: `idle` is just a gate.
- Divisions picks by itself when a Look it is wired to comes up. A Look's own random `divisions` never draws 4 either.
- LED Bell has an `index_mask` gate inlet, so a Toggle can flip the mask each song (2.4).

**Deliberate changes from SousaVFX:** the two faults of 2.5, rotation speed 1.3 becomes reachable (`urn 5`
draws from a list of six), and Scenes draws from the allowed Looks directly instead of retrying (same odds).
"Playback playing" (CC 81) is dropped: the patch receives it but nothing uses it.

**Added in 14e** for the rebuild: `opposite` for a Look's `fade_out`, a Look's `direction` (`with_divisions`), `bars_per_step: any`, Scenes'
`slot_N_pattern` (Solo's 13 patterns) and `idle_fade_ms` / `idle_dark_ms`. More deliberate changes in the factory file: the mask does flip each
song, as the patch meant to; a drift may turn around, belongs to the Width look only, and never enters Curve's 1-6; each look compares its number with
its own last one for the direction; playing ends the idle dark at once; idle's width swings by seconds, not bars.

**Preview** (built in 14c: right column of the Visuals view, and at its bottom in Perform; the layout is a setting of
the LED Bell block). A drawing of the bell on the canvas and, smaller, in Perform. It needs TubaRig to calculate the pixels
too: port the firmware's palette, 13 palette patterns and pinwheel mask to
`engine/visuals/BellRenderer`. It is a guide; the bell is the truth for color and brightness.

## 6. The bell's connection

- USB serial, one COBS frame per tick ending in 0, the 18 bytes in `VFXParams` order. Plain POSIX calls work on macOS and Linux
  (YUP has no serial port class: log it in `YUP_UPSTREAM.md`).
- Find the Teensy by its USB identity, not its port name, so the Pi doesn't depend on `/dev/ttyACM0`.
  Reconnect by itself when it is replugged. Never block: a full port skips the frame.
- Only one program can use the port: say so plainly if Max has it.
- The firmware draws only when a frame arrives, so the LEDs **freeze on the last picture** when frames stop. Send a black
  frame on quit and when the output is switched off. After a crash they stay lit; a timeout in the firmware
  would fix that, but it is the human's to add.
- The LED power limit stays in the firmware.

## 7. How general?

**Recommendation: any LED bell, but not any lighting system.** Bells have the same shape and the same job, so
Looks, Scenes and Divisions carry over. Stage lighting (DMX fixtures, video) needs different ideas, and
designing for it now would make the blocks vaguer for everyone.

What it costs now is three habits: Looks never contain bytes, LED counts or Teensy details; the LED positions are data
(a layout), not code; and the output is one replaceable block.

**The first other bell** (an interested player's, 2026-12-22): **8 straight strips from the center to the
edge.** What that changes:
- The layout is two numbers and a direction: strips, LEDs per strip, and whether each runs outward or back. So a
  layout is either *Spokes* (those settings) or *Table* (a position per LED, as the human's).
- Only 8 angles exist, so high division counts just repeat low ones (9 looks like 1), and with no curve 8 lights every
  strip alike. The useful range is small: about 1-4 plus 8, minus 4. Curve, radius and width carry the show.
- "Index from center" means nothing on spokes; that layout offers the angle mask only.
- So Looks give divisions as a choice from the layout's range, not as a fixed number that suits one bell.

14c's preview draws both layouts, which tests this early without that bell.

When another player wants in (14g), there are two routes:
1. They run the human's firmware with their own LED counts and wiring table.
2. TubaRig sends finished pixels, using the preview's renderer and their layout, to a controller they
   already have (e.g. WLED over the network). The renderer will exist by then, so this is a small step.

Anyone with other lights can already use the OSC Send binding block.

## 8. Sub-steps

**14a. Signals from the Rig** (Opus)
- VFX Send, the modulation lanes (§4), Mod Crossfade's Curve, Looper State's `finished`.
- Add the second Env Window and the sends to a copy of the human's rig; they apply it.
- Gates: `just test` (a lane fed with a copy of the audio comes out sample-aligned with it, in reverse, accel, and
  overdub and undo), `just rtsan`, `just swap-test`, `just replay-test`; unwired blocks sound bit-identical.

**14b. The visuals engine and the bell** (Opus)
- Snapshot queue, thread, program and compiler (reusing the binding blocks' `tick`), To Visuals / From Bindings, From Rig, the LED Bell output,
  a visuals file (`*.tubavfx.json`), and visuals inside Performances (schema 3; older files get none).
- Gates: `just test` (frames decode with the firmware's own decoder; the same seed and input give the same bytes; a
  stalled or unplugged port never blocks), `just rtsan`. The human sees the bell follow the tuba, and replugs it.

**14c. The canvas and the preview** (Opus)
- The Visuals view and palette, live values, undo, help texts, BellRenderer and its preview.
- Gates: `just test` (renderer frames against ones made by the firmware's headers), `just canvas-fps`. The human compares preview and bell.

**14d. Look, Scenes, Divisions, Palette** (Opus)
- Gates: `just test`: 100 000 draws keep the Scenes rules and give all ten combinations; long random
  runs of Divisions **never** send 3.5-4.5 with the angle mask, whatever the drift, range or mask
  change; whole divisions are sent as whole numbers. The human adds a fifth Look without help.

**14e. SousaVFX as a factory file** (Opus)
- Rebuild §2 from the blocks. Feed the same recorded signals to it and to the Max patch, and compare the parameters.
- Gate: the human plays a set with it. Compare divisions with and without the ×256 fix on the bell first: if they
  prefer the seam, keep it as a setting.

**14f. On the Pi** (Opus; after 13c)
- `tubarig-player` runs the visuals and the bell; `oscserial` and RNBO are no longer needed.
- Gates: an hour of playing with the bell on: no xruns, a steady frame rate, replugging the Teensy
  recovers; the CPU cost is in `PROGRESS.md`.

**14g. Other players' bells** (when one asks; §7).

AI control tools for the Visuals canvas: built 2027-01-01 (`PLAN_AI_CONTROL.md` §3).

Later, if asked: more patterns; the standalone unit
(`sousaVFX-teensy/standalone-hardware-plan.md`), which could reuse `engine/visuals/`.

**Order with milestone 13:** 14a-14e need only the Mac, and 13a-13c don't need the visuals, so either can come
first. 13a should be run early in any case: it says whether the Pi can carry the rig at all.

## 9. Open questions for the human

1. ~~How is the Pi powered at gigs?~~ Answered 2026-12-22: the same V-mount runs the Pi and the LEDs
   (PLAN_PI.md §4, Power). The human plans to replace the LEDs' inverter and adapter with a buck converter; see below.
2. ~~What layout does the other player's bell have?~~ 8 strips, center to edge (§7). Still open: how many LEDs per
   strip, which type, and what controller. The controller decides 14g's route.
3. What went wrong with the Teensy 4.0? Not needed here, but worth a line in the firmware's README.

**Notes for the buck converter** (D-tap to 5 V, replacing the inverter and adapter):
- The firmware limits the LEDs to 40 W, 8 A at 5 V: use one rated 10 A or more, and fuse the D-tap side.
- Set and measure 5.0-5.2 V before connecting the LEDs.
- It isn't isolated, as the adapter probably is, so the LEDs and the Pi then share the battery's ground.
  Keep the LED ground wire thick and secure: if it comes loose, the LED current may return through the
  Teensy's USB and the Pi. Listen for new noise in the audio.
- Don't run the Pi from the same converter: the LEDs' surges could dip its 5 V.

## 10. Risks

| Risk | Default |
| --- | --- |
| The new blocks become as tangled as the patch | Scenes and Divisions show their rules as tables and lists; 14d's gate is the human adding a Look unaided. |
| A swastika appears on stage | Enforced at the output, tested with long random runs (14d). |
| Visuals take CPU from the audio on the Pi | Lower thread priority than audio; measured in 14f; the frame rate can drop. |
| The look changes when faults are fixed | Compared on the bell in 14e, with the old behaviour available. |
| §2 misreads the patch somewhere | 14e compares parameters against the running Max patch. |
| Light and sound don't line up | The LED Bell's delay setting. |
