# Visuals for an LED bell

TubaRig can light a sousaphone bell full of LEDs, moved by your playing. This is for people who build their own: the bell is driven by a Teensy with the
SousaVFX firmware, plugged in over USB.

![The Visuals view with SousaVFX, and the preview of the bell](img/visuals.webp)

You don't need the bell to try it: the preview shows what it would do.

## Try it

1. Go to the Visuals view with the arrows on the **View** button.
2. **Presets...**, **Visuals**, load **SousaVFX**.

Some blocks turn red, as in the picture: they look for loopers and VFX Sends that aren't in your rig. Point them at yours, or delete them.

## How it works

- `VFX Send` in the **Rig** sends how loud something is, or how open a filter is. In Visuals it comes out of `FromRig`.
- `ToVisuals` in **Bindings** sends a button or a stick. In Visuals it comes out of `FromBindings`.
- `Look` is one picture. Each of its lines stays fixed, is drawn by chance, or is moved by a signal.
- `Scenes` decides which Look is showing, and draws new ones for a new song.
- `LedBell` sends it to the real bell.

The shaping and logic blocks from Bindings work here too. See the [Visuals blocks](reference/visuals.md).
