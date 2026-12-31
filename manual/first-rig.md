# Your first rig

Ten minutes, from silence to a dub delay you play with a gamepad.

!!! warning "Protect your ears"
    Turn your speakers or headphones down before you start, and bring them up slowly. A mic near a speaker can howl.

## 1. Get sound in and out

1. Click **Audio...** in the toolbar and choose your interface for input and output. A smaller buffer means
   less delay between your horn and the sound; if it crackles, choose a bigger one.
2. Close the window, and check that the first button says **Power: on**.
3. You start with three blocks: `Input`, `Gain` and `Output`. Play. The bars in the **gain strip** (bottom right) should move.
4. Nothing? Click the `Input` block and look at **Device input** on the right: it must be the input your mic is plugged into.
5. Turn off *direct monitoring* on your interface, or you hear your dry horn beside TubaRig's sound.

**Set the level** with the knob on your interface: play as loud as you ever will, and turn it up until just below where its clip light comes on.

## 2. Load a preset

1. Click **Presets...** and stay on **Performance**. A Performance holds a rig and its bindings together.
2. Click **Dub Delay Solo**. Its notes say what each control does.
3. Click **Load performance**.

![The Presets window, with the notes of Dub Delay Solo](img/presets.webp)

Loading replaces the rig on the canvas. If you made something you like, save it here first.

## 3. Play it

Connect your gamepad. Then, while you play short notes with space between them:

| Do this | You hear |
| --- | --- |
| Squeeze the right trigger | More echo |
| Push the left stick up | Longer trails of echoes; all the way up they build |
| Push the right stick up | Brighter echoes |
| Hold LB | The echoes freeze and repeat |
| Tap A | The delay off, and on again |

No gamepad? Click the `Delay` block and drag **Out trim** and **Time** on the right. The blue settings belong to the gamepad.

## 4. Change something

1. Click the underlined word **Digital** on the Delay. It is the block's *variant*: another kind of delay. Try **Dub**.
2. Find **Overdrive** in the list on the left, drag it out, and drop it on the cord above the EQ. It is wired in for you.
3. Click it and drag **Drive**.
4. Don't like it? Press ++cmd+z++.

The sound changes while you play. Nothing has to stop.

## 5. Keep it

Click **Presets...**, type a name beside **Save as**, and click **Save performance**.

TubaRig also remembers what you had open when you quit, saved or not.

## Next

- [Building a rig](rig.md): cords, parallel paths and orange modulation.
- [Bindings and gamepad](bindings.md): decide yourself what the buttons do.
- The other presets, below.

## The factory presets

| Preset | What it is |
| --- | --- |
| **Clean Tuba** | Your natural sound with a little room. Right trigger: more room. |
| **Dub Delay Solo** | Dark tape-style echoes. |
| **Grit + Plate** | Warm overdrive into a plate reverb. Left stick up: more drive. |
| **Wobble Bass** | A filter that wobbles from each note you tongue. Left stick up: faster. Right trigger: deeper. |
| **Synced Wobble** | A wobble locked to the beat, with a stutter (hold RB) and a delay. Start taps the tempo. |
| **Dub + Looper Jam** | A dub delay, a looper on A and drums on the D-pad. |
| **Gain Stage** | Lows and highs compressed on their own, with drive on the highs only. |

Each one's notes in the Presets window list all its controls.
