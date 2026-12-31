# Playing live

The Perform view shows what matters on stage, big and plain: the rig's name, every setting your controls move, and the levels.

![The Perform view: four controls with their values, and the meters](img/perform.webp)

Get there with the arrows on the **View** button. On the right is your gamepad: what you press lights up there.

## Reading the meters

- **Green** is fine.
- The **red light** on top means the sound hit the ceiling and may have distorted. It stays on until you press ++c++.
- Click **main** for **all**: a meter for every block, so you can see where it gets too loud.

Aim for your loudest notes to stay out of the red at `in`. If they don't, turn down the knob on your interface, not a block: a block can't repair a clipped input.

`Auto Gain` right after the Input sets a level for you. Turn on **Calibrate** and play as loud as you will.

## Before a gig

- [ ] Use the release version (`just run-release`).
- [ ] Choose the biggest buffer that still feels immediate. It leaves the most room before crackles.
- [ ] Put a `Limiter` last, before the Output.
- [ ] Load each preset once, and try every control in it.
- [ ] Turn direct monitoring off on the interface.
- [ ] macOS Settings, Game Controllers: switch off double-pressing the Share button, or it can start a screen recording.
- [ ] Turn off notifications, and keep the Mac on power.

## The gamepad on the horn

Velcro or cable ties hold a controller where your free hand rests. Over Bluetooth, a controller switches itself off when it isn't used for a
while. An `Interval` wired into a `Rumble` in Bindings keeps it awake.

## A click only you hear

Add a second `Output` for outputs 3-4 and wire a `Metronome` into it. Your headphones there get the click, and the audience on 1-2 doesn't.

## Without the Mac

An early version of a player without a screen runs on a Raspberry Pi 5, for a smaller stage setup. **Export for player** in the Presets window makes the
folder it plays. Plugins and scripts don't run there. The developer notes are in
[PLAN_PI.md](https://github.com/Sousastep/TubaRig/blob/main/PLAN_PI.md).
