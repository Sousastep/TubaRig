# Building a rig

The Rig is a drawing of your sound. Sound comes in at `Input`, flows down the cords through the blocks, and leaves at `Output`.

## Blocks and cords

- **Add a block:** drag it from the list on the left, or right-click the background and choose it there.
- **Wire it:** drag from an outlet (on a block's bottom edge) to an inlet (on a block's top edge).
- **Put it into a chain:** drop it on a cord.
- **Take it out of a chain:** hold ++shift++ and drag it away. The gap closes.
- **Delete:** select a block or a cord and press ++delete++.
- **Undo:** ++cmd+z++. Redo: ++shift+cmd+z++.

Point at a block, a port or a setting to read what it does.

## Settings

Click a block. Its settings are in the **Inspector** on the right.

- Drag a row to change it. Hold ++shift++ to go slowly.
- Right-click a row to type a number.
- Double-click a row to put it back where it started.
- A **blue** setting is moved by a [binding](bindings.md), so you can't drag it. Click it to see which one.

Almost every block has **In trim** and **Out trim** (its level going in and out) and **Bypass**.

## Variants

An underlined word on a block, like Delay *Digital* or Reverb *Plate*, is its variant: a different design for the
same job. Click the word to choose another. The settings they share keep their values.

## Parallel paths

One outlet can feed many inlets, and cords that meet in one inlet are added together. So you can split your sound, treat the copies
differently, and join them again:

![A Crossover splits the lows from the highs. The lows are compressed on the left, the highs are overdriven on the right, and a Mixer joins them](img/routing.webp)

This is the most useful trick for low brass. Distortion or a chorus on your whole sound can eat your low notes. Split them off
with a `Crossover`, and leave the lows alone.

TubaRig delays the faster path where it has to, so both arrive together.

## Two outlets: dry and wet

`Delay`, `Granular`, `Octaver`, `Stutter`, `Looper` and `RissetDrop` have separate outlets for your untouched sound (**dry**) and the effect
(**wet**). Wire **both** onward. With only the dry one wired, you hear no effect.

That way the echoes can go somewhere your dry sound doesn't: into their own reverb, for example.

## Orange cords: modulation

Orange ports don't carry sound. They carry movement: a value that turns another block's setting.

![An LFO's orange cord moves a filter: a wobble](img/wobble.webp)

- An `LFO` into a filter makes a **wobble**.
- An `Env Follower` into a filter makes an **auto-wah**: louder notes open it.
- A Compressor's `gr` outlet into a Gain's `mod` **ducks** something while you play.

The setting **Mod depth** on the receiving block says how far it moves.

## Tempo

The toolbar has **Play**, the tempo, **Tap** and the time signature. Drag the BPM up or down, or double-click to type it.

Blocks with a **Sync** setting follow it: a delay in dotted quarters, a wobble in eighths. They keep that speed even when the
transport is stopped.

**Link** shares the tempo with Ableton Live and other apps on the same network that have Ableton Link.

## Getting around

- Scroll to move, ++cmd++ + scroll to zoom.
- ++cmd+k++ on a selected block gives it a key. Press that key later to jump to it.
- ++cmd+r++ names a block. Useful with two Delays.
- ++shift+cmd+y++ tidies the layout.
- ++cmd+i++ hides or shows the Inspector.

All of them are under [Shortcuts](shortcuts.md).

## Saving

**Presets...** has four tabs. **Rig** saves the sound only, **Bindings** the controls only, **Visuals** the [LED bell](visuals.md), and
**Performance** the rig and its bindings together.

Loading a preset clears the undo history. TubaRig keeps copies of your last sessions in
`~/Library/Application Support/TubaRig/backups`, in case you loaded over something.
