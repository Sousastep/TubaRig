# TubaRig: MIDI and OSC (milestone 10)

**Date:** 2026-12-13. From the human's request and their answers to the review (in this file).
Milestone 9 (accessibility) is paused on YUP upstream; this milestone doesn't depend on it.

**Goal.** MIDI devices as binding sources and sinks, and OSC as a binding sink, so a tubist can
play TubaRig from a MIDI foot controller (day-one hardware: **Keith McMillen SoftStep2**) and
drive other gear (MIDI) or other programs (OSC: e.g. a program that drives WS2812B LEDs through a
Teensy) from the bindings.

## 1. Decisions (from the review)

1. **Bindings only.** MIDI and OSC feed and leave the Binding graph; nothing in the Rig reads MIDI.
   One exception since 2026-12-31: an instrument in a Plugin block can play the MIDI inputs (its Notes param).
2. **Devices are told apart.** Every MIDI block names its device (identifier + name) and a channel
   (1-16, or omni for inputs), so two devices sending on the same channel stay separate.
   Inputs also offer **any** device.
3. **MIDI in:** CC (7-bit), Note, Pitch bend, Program change, Channel and poly pressure. No relative
   encoders, NRPN or 14-bit CC (not needed yet). Clock and active sensing are ignored.
4. **MIDI out** is for controlling other gear: CC, Note, Program change, plus a virtual
   **"TubaRig"** output port (other apps on this Mac see it as a MIDI source). No MIDI clock in
   or out for now (Link covers tempo).
5. **MIDI... toolbar button** (beside Audio...): a window listing inputs and outputs, each with an
   on/off switch (plus the virtual port). Saved in `Application Support/TubaRig/midi-devices.json`,
   never in a rig or performance.
6. **Monitor:** every active, connected device appears below the gamepad view: its name and a text
   stream of its MIDI, incoming and outgoing. Hidden in Split view (like the gamepad view).
7. **Learn** drops MIDI input blocks: the first note, a CC that is moved (two different values,
   not just touched), a pitch bend pushed past a quarter, a program change, or pressure; tied to
   that device and channel. Clock and active sensing never count.
8. **OSC: send only**, over UDP, host and port per block (no global settings). OSC input waits
   until a user asks for it. YUP has no OSC module: TubaRig encodes OSC itself (`engine/io/Osc`)
   and sends with `yup::DatagramSocket` (logged in YUP_UPSTREAM.md).

## 2. Mechanism

- **MIDI in.** Each open input device gets a slot (0-15, stable for the session). Its CoreMIDI
  callback pushes 3-byte events into that slot's SPSC queues: one drained by the audio thread
  every block into `MidiInputState` (`engine/io/Midi.h`: per device and channel, plus "any device"
  and "omni" aggregates: CC values, held notes and velocities, bend, pressure, program, and event
  counters so a press and release inside one block still fire), one drained by the UI (monitor,
  Learn). `Engine::process` takes the state next to the pad.
- **Device resolution** happens when the bindings compile, like a Target's node: the app gives the
  Engine an `IoDirectory` (open devices: identifier, name, slot); a block's `device_id` matches
  first, then its `device` name. An unconnected device makes the block idle and red (unresolved);
  plugging it in recompiles the bindings.
- **MIDI out / OSC out** blocks push fixed-size requests into SPSC queues (audio thread
  producer, like Rumble); a sender thread in the app sends them (CoreMIDI / UDP) and feeds the
  monitor. MIDI notes a deleted Note Out block left sounding are released (the sender tracks
  held notes by block).

## 3. Sub-steps

- **10a. MIDI in:** device manager, MIDI... window, monitor, the five input blocks, Learn.
- **10b. MIDI out:** CC Out, Note Out, Program Out, the virtual port, outgoing lines in the monitor.
- **10c. OSC out:** OSC encoder, OSC Send block, sender.

Gates for each: `just test` (block behaviour, device resolution, counts across blocks of any
size), `just rtsan` (the blocks ticked through `Engine::process`), `just swap-test`,
`just canvas-fps`; the human checks with the SoftStep2 (10a, 10b) and their LED program (10c).

## 4. Deferred (the human's call, 2026-12-13)

- **OscSend with several values per message** (e.g. r, g, b): one value per OscSend is fine for
  now; build it only when someone asks.
- **OSC input**: waits until a user asks for it.
