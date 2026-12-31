# Troubleshooting

## No sound

Go down the line:

1. Does the first button say **Power: on**?
2. Does `in` move in the gain strip when you play?
    - **No:** in **Audio...**, is your interface chosen? Then click the `Input` block: is **Device input** the one your mic is in?
    - Still no: macOS Settings, Privacy & Security, **Microphone**. TubaRig must be on.
3. Does `out` move?
    - **No:** follow the cords from Input to Output. One is missing, or a block has its level all the way down.
    - **Yes:** click `Output`. Do its **Device outputs** match where your speakers are plugged in?

## I hear no echo, loop or octave

Those blocks have two outlets, **dry** and **wet**. Wire [both](rig.md#two-outlets-dry-and-wet).

## Crackles

- Use `just run-release`, not `just run`.
- Choose a bigger buffer in **Audio...**
- Take out blocks you don't use, and look at your plugins first.

## It feels late

Choose a smaller buffer in **Audio...** Some blocks and plugins add delay of their own, pitch shifters above all.

## I hear myself twice

Turn off direct monitoring on your interface.

## The gamepad does nothing

- The panel on the right names the gamepad when it sees one. If it says "no gamepad", connect it again.
- Bindings only run with the power on.
- After you replug it, macOS may ask for **Input Monitoring**. Allow it and open TubaRig again.
- Are there bindings at all? A rig preset has none. A *Performance* has both.

## A setting won't move

It is blue: a binding owns it. Click it to see which one.

## A red block

- In **Bindings** or **Visuals**: it points at something that isn't in your rig.
- A red **Plugin**: it isn't installed, or didn't start. Your sound passes through.

## A MIDI device does nothing

Switch it on in **MIDI...** Each device is off until you do.

## My rig is gone

Did you load a preset over it? Look in `~/Library/Application Support/TubaRig/backups` for the last sessions. Load one with **Presets...**, **Load ... file...**

## The build stops with an error

- Try the same command once more. The first build after an update sometimes misses a new file.
- Run `just configure`, then build again.
- Did you clone without `--recursive`? This gets the missing parts:

```bash
git submodule update --init --recursive
```

Still stuck? Ask on [Discord](https://discord.gg/JkSQzfZUdT) or open an
[issue](https://github.com/Sousastep/TubaRig/issues), with what you did and what it said.
