

I would like to keep track of how good AI is at building multieffect audio rigs. If it is good, then the rig shall essentially serve as a stepping-stone for young tubists to experiment with livetronica and controllerism in the same way I did with Controllermate and Ableton years ago.

I'm manually building my own multieffects rig for dubstep tuba, which you may read about via the following local repositories:

/Users/jbaylies/Documents/SousaFX-rnbo-docs
/Users/jbaylies/Documents/Max\ 8/Projects/SousaFX-rnbo
/Users/jbaylies/Documents/Max\ 8/Projects/sousa_fx_generator

Let's create a plan for AI to develop a general electronic tuba multieffects rig. You may write the plan as a md file.

The rig may be made using JUCE and xcode.

Gamepads may be connected via SDL2.

Thumbstick deadzones may utilize "scaled radial" https://github.com/Minimuino/thumbstick-deadzones

gamepad bindings to audio effect parameters may be made via a custom visual programming language, similar to this old app https://www.orderedbytes.com/controllermate/ which should allow bindings to be saved as user presets. What would a decent comprehensive but not overbearing set of function blocks be? smoothing, easing, tapers, scaling, menuing, etc. Read /Users/jbaylies/Documents/SousaFX-rnbo-docs/docs/bindings.md to get a sense of the complexity ceiling.

audio effects themselves may be created, connected, deleted, via another, or maybe the same, custom visual programming language, similar to this modern UI https://github.com/Cycling74/rnbo-runner-panel which should allow saving presets. What would a decent comprehensive but not overbearing set of audio effect blocks be? sousa_fx_generator may be of help here. Basic EQs would be needed as well, of course.

Ideally audio effects could be swapped while the audio engine is running, without causing crackles or disruptions, ideally with a quick smooth fade, which allows reverb and delay tails to fade out when the reverb or delay is swapped out.

The UI should have simple metering to show the overall gain stage structure at a glance.

VFX will not be a consideration, currently.

What else should the plan contain?
