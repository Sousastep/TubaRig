# Bindings and gamepad

The Bindings view decides what your hands do. It works like the Rig: blocks and wires. A control comes in at the top, and at the
bottom a **Target** moves a setting in the Rig.

![The Bindings view of Clean Tuba: the right trigger opens the reverb, the left stick makes it longer, and A switches it on and off](img/bindings.webp)

Use the arrows on the toolbar's **View** button to get there. Click its middle for **Split**: Rig and Bindings side by side.

![Split view: the Rig on the left, its bindings on the right](img/split.webp)

## Your first binding

Let the right trigger open a reverb.

1. Put a `Reverb` in your rig and select it. Go to Split view.
2. Click **Learn: off**, so it is on. (Or hold ++option++ for the next two steps.)
3. Squeeze the right trigger. An `AnalogTrigger` block appears in Bindings.
4. In the Inspector, click **Mix**. A `Target` for it appears.
5. Turn Learn off, and wire the AnalogTrigger to the Target.

Squeeze it while you play. The setting is blue now: the trigger owns it.

## Choosing the range

A Target made by Learn is **normalized**: 0 to 1 covers the setting's whole range. Often you want less, say 15 to 45 %.

1. Put a `Scale` between them (drop it on the wire). Set `out_min` to 15 and `out_max` to 45.
2. Set the Target's `mode` to **absolute**. Now it takes the setting's own units: %, Hz or dB.

Two more blocks for the same place:

- `Smooth` takes the jumps out.
- `Curve` makes the start of the movement gentle, or fast.

## Sticks

A stick gives two values at once and never rests exactly in the middle. So it needs two blocks before anything else:

`Stick` → `Deadzone` → `SplitAxes` → ...

`Deadzone` ignores the small wobble around the middle. `SplitAxes` gives you `up`, `down`, `left` and `right` on their own, each 0 to 1.

## Buttons

A `Button` has three outlets: `held` (on while you hold it), `press` and `release` (one pulse each).

| You want | Wire |
| --- | --- |
| On while you hold it | `held` → Target |
| Tap for on, tap for off | `press` → `Toggle` → Target |
| Switch a block on and off | `press` → `GraphAction` (bypass, toggle) |
| Tap does one thing, hold another | `held` → `LongPress`, then its `short` and `long` |
| Change a block's variant | `press` → `GraphAction` (variant, next) |

Dashed wires carry pulses. A pulse can't go straight into a Target: put a `Toggle` between, or use `held`.

## MIDI pedals and keyboards

1. Click **MIDI...** and switch your device on.
2. Turn **Learn** on and move the pedal or knob. A `MidiCC` block appears.
3. Wire it like a trigger.

`MidiNoteOut` plays another synth from your tuba, and `OscSend` talks to other programs over the network.

## Your playing as a control

You don't always need a hand. `EngineInput` gives you the note you play, how loud you are and where each note starts. `GateState` knows
whether you are playing. `ControlLFO` and `Clock` follow the beat.

## When something is red

A red Target points at a block or a setting that isn't in the Rig any more. Click it and change its `node` and `param`, or delete it.

Every block is explained in the [reference](reference/index.md#bindings).
