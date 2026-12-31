# Plugins and scripts

## Plugins

The `Plugin` block (in the list under Utility) runs an Audio Unit or VST3 installed on your Mac.

1. Drag in a `Plugin` and select it.
2. Type a few letters in the search field of the Inspector: a name, a maker, `vst3`, `reverb`...
3. Double-click one, then click **Open window**.

Its settings are saved with your rig.

### Control a plugin with your gamepad

1. Click **Configure**.
2. Move a control in the plugin's window. It appears as a row in the Inspector.
3. Click **Done**. Now [bind](bindings.md) that row like any other setting. It runs from 0 to 100 %.

You can pick up to 16.

### Instruments

Search for `instrument`: those are synths, and your tuba can play them. **Notes** chooses who plays:

- **Tuba**: the note you play. It follows about a fifteenth of a second behind you, so it is good for pads and slow lines, and late for fast ones.
- **MIDI**: a keyboard you switched on in **MIDI...**

You hear the instrument *instead of* what goes into the block. To play it under your own sound, leave its `in` empty and wire its outlet to the
Output, beside your horn.

### Sidechain

The second inlet feeds the plugin's own sidechain, for example a compressor that ducks when the drums play. Most plugins ignore it until you
switch on their *external sidechain*.

!!! warning
    A plugin that crashes takes TubaRig down with it. Try a new one at home, not on stage.

## Scripts

The `Script` block runs an effect written as text. You can change the text while you play.

1. Drag in a `Script` and select it.
2. Click its **Script** row and choose **Note Ring**: bells that follow your note.
3. Click the row again and choose **Edit...**
4. Change a number and press ++cmd+return++.

![The script editor with Note Ring](img/script.webp)

If the new text works, it takes over at once. If it has a mistake, the lines are marked and the old one plays on. Nothing you write can come out louder
than +6 dBFS. Still, turn your headphones down first.

**Starter** is the one to learn from: a volume and a tone control, with every line explained. Each `input parameter` in the text becomes a setting you can bind.

The language is YDSP, from [YUP](https://github.com/kunitoki/yup), the toolkit TubaRig is built on. Save your own with **Save to file...**; those in
`~/Library/Application Support/TubaRig/Scripts` show up in the menu.
