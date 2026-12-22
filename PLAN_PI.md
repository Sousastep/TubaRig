# TubaRig: headless on a Raspberry Pi 5 (milestone 13)

**Date:** 2026-12-21. From the human's request and the discussion that followed (in this file).
**Status:** 13a done 2026-12-22 (numbers in `PROGRESS.md`); 13b skipped for now; 13c done 2026-12-22, except the full hour of playing; 13d done 2026-12-22.

**Goal.** Build a rig on the Mac, copy its files to a Raspberry Pi 5, and play the same rig there
with no screen: audio interface and gamepad plugged in, sound soon after power-on.

## 1. Decisions and defaults

1. **The Mac is the editor, the Pi is a player.** No canvas, Inspector or Takes window on the Pi.
2. **Same files.** The Pi loads the same Performance (or Rig + Bindings) JSON. No export format,
   no Pi-only rig schema.
3. **Same engine.** Hot-swaps, variant changes from Graph Actions, tails and bindings all work.
4. **Measure first.** 13a decides whether any optimization is needed. Don't start 13b on a guess.
5. **No rig compiler** (§2), unless 13a shows that the graph itself is expensive.

## 2. Why not compile the rig to C++, as RNBO does?

RNBO exports C++ because Max doesn't run on a Pi. TubaRig's blocks are already C++ compiled ahead
of time; the rig file only says which ones run and how they connect. A compiler could remove
the graph's own overhead (visiting blocks, mixing their inputs) and perhaps merge some neighbours.

Measured 2026-12-21 on the Mac mini (M4), Release `tubarig-render`, the human's SousaFX rig (51
blocks, 101 binding blocks), 14 s of tuba plus a 60 s tail, no controller input, one run each:

| Block size | Time for 74 s of audio (including loading) | Against 1024 |
| --- | --- | --- |
| 16 | 6.09 s | +13 % |
| 64 | 5.49 s (~7 % of one core) | +2 % |
| 256 | 5.44 s | +1 % |
| 1024 | 5.40 s | |

- The per-callback overhead is about 2 % at 64 samples, so that is roughly what a compiler could
  remove. Merging blocks might add a little; that wasn't measured.
- A 5 s profile put roughly a quarter of the render thread's time in math functions (`exp`,
  `exp10`, `log10`, `pow`, `sin`...), and a few percent in reading the clock around every block
  (the CPU guard's metering, `RenderPlan::process`).
- The price: every rig edit needs a rebuild for the Pi, and live variant changes need every
  variant compiled in.

**Guess, not measured:** a Pi 5 core is 3-5x slower than an M4 core, so SousaFX may average 20-40 %
of one core. The render was mostly a quiet tail, so real playing may cost more. What matters is
the slowest callback, not the average.

## 3. Sub-steps

**13a. Build and benchmark on the Pi** (Opus)
- A Linux arm64 preset (Ninja, Release, `TUBARIG_BUILD_APP=OFF`) for the engine, `tubarig-render`
  and tests, built on the Pi (Raspberry Pi OS Lite, 64-bit, Trixie: §4). YUP lists Linux as a
  regular CI target; log whatever fails on arm64 in `YUP_UPSTREAM.md`.
- `tubarig-render --bench`: runs a rig, bindings and WAV for a set time and reports the average, 99.9th
  percentile and worst callback as a share of its deadline, plus the most expensive blocks.
  With `--take` it uses the take's controller moves, so stutters, loops and variant
  changes are included.
- Run SousaFX and the factory presets at 48 kHz with 64, 128 and 256 samples, for at least 10
  minutes in the case the Pi will live in, watching for thermal throttling.
- Gates: `just test` passes on the Mac and the test suite on the Pi (tests that need macOS are
  skipped by name); the numbers are in `PROGRESS.md`. **Decision with the human:** worst callback
  under 50 % of the deadline at the chosen buffer size: skip 13b.

**13b. Optimize, only if 13a says so** (Opus). In this order, benchmarking after each:
1. **Compiler flags:** `-O3 -mcpu=cortex-a76`, then link-time optimization. No global `-ffast-math`
   (it breaks NaN checks and changes results).
2. **Cheaper math:** the blocks at the top of the benchmark first. Fast `exp` / `log` / `pow`
   approximations, or gain computers updated every few samples and interpolated. Helps the Mac too.
   Fewer clock reads: meter one callback in several.
3. **Skip silent paths:** a block whose input and tail are both silent stops processing (as a
   fully bypassed ring-out block already does), and wakes without a click.
4. **More cores:** run independent branches (SousaFX's bassline, drum and solo paths) on real-time
   worker threads. The most to gain and the most work: no locks on the audio thread, and results
   identical to the single-threaded render.
5. **A lighter variant** of a costly block (less oversampling), chosen by the human in the rig.
- Gates: `just test`, `just rtsan`, `just swap-test`, `just replay-test`; a step that changes the
  sound is measured and the human listens to it.

**13c. The headless player, `tubarig-player`** (Opus)
- A console app: ALSA audio (its own `player/AlsaDuplex`, not `yup_audio_devices`: `YUP_UPSTREAM.md`), the SDL gamepad poll thread, MIDI, OSC, Link.
  Reuse `AudioEngine`, `GamepadInput`, `MidiDevices`, `OscOutput` and `RigSession`: they live in `app/`
  but their headers need no `yup_gui`, so move what is shared rather than copying it.
- `tubarig-player --performance FILE [--device NAME] [--rate 48000] [--block 128] [--periods 2] [--ai]`. Auto-save off.
- Work the main window's timer does today (Graph Actions, Auto Gain's result) needs a home in the
  player: list it all before starting.
- A systemd service starts it at boot, restarts it if it fails, and sets `LimitRTPRIO=95` and
  `LimitMEMLOCK=infinity` itself: services bypass PAM, so the audio group's limits in
  `/etc/security/limits.d` never apply (learned in `sousaFX-rpi-scripts`). It waits for the interface and gamepad, and recovers when either is replugged.
- Choose the interface by name, not ALSA card number: the HDMI outputs are cards too, so the
  number moves (the SousaFX notes have it as 1 and as 3).
- Status without a screen: a log (journald), a rumble when the rig is ready, and the AI control socket over an
  SSH tunnel (it stays local-only).
- Gates: cold boot to sound measured; an hour of playing with no xruns; unplugging and replugging
  the gamepad and interface; both stereo outs of the Zoom AMS-24 carry
  the right mix (main 1-2, monitor 3-4); round-trip latency measured on it; Elite 2 buttons,
  paddles and rumble checked over USB and Bluetooth (they may differ from macOS).

**13d. Moving a rig over** (Sonnet)
- **Export for player...**: one folder with the Performance and every sample it uses. Samples are
  `factory:` names or absolute Mac paths today; the export copies the files and writes relative paths,
  which the loader learns to resolve (a missing sample is an error in the log, not silence).
- Copy with `scp` or a USB stick; the player loads the newest folder, or the one it is told to.
- **Channels:** rigs use hardware channel numbers. A small `player.json` on the Pi maps them to its
  interface (e.g. outputs 3-4 to 1-2 on a stereo one), so the rig file stays the same.
- A `schemaVersion` newer than the player is refused with "update the player".
- Gates: SousaFX exported on the Mac plays on the Pi unedited; a take replayed on both sounds the same.
  Don't expect a perfect null: the math libraries and compilers differ.

## 4. The Pi's system

**Raspberry Pi OS Lite, 64-bit, Trixie** (Debian 13). No desktop, maintained by Raspberry Pi, and
its CMake (3.31) meets our minimum; Bookworm's (3.25) doesn't. Start from the plain image: RNBO's
(`raspios-trixie-lite-64bit-rnbooscquery-...`) is built on the same one, but its runner would hold
the audio interface (on that image, `sudo service rnbooscquery stop` first).

**Kernel:** the standard one first. If 13a or 13c shows late callbacks that aren't our own CPU use,
try Raspberry Pi's real-time (PREEMPT_RT) kernel package.

**Setup notes**, mostly from the human's RNBO setup on a Pi:
`~/Documents/Max 8/Projects/sousaFX-rpi-scripts/.github/README.md` (read it before 13a and 13c; it
also covers ssh, sshfs and an Android hotspot).

- **Before the first `apt upgrade`:** "Processing triggers for man-db" takes ages on an SD card.
  Turn its automatic update off (from <https://askubuntu.com/a/1437819>; only the man page search
  index stops being refreshed):

  ```bash
  echo "set man-db/auto-update false" | sudo debconf-communicate; sudo dpkg-reconfigure man-db
  ```

- **[log2ram](https://github.com/azlux/log2ram):** keeps `/var/log` in RAM (128 MB by default) and
  copies it to the SD card daily and at a clean shutdown: fewer writes, less wear. Its README has a
  Trixie-specific apt pin, and advises capping journald (`SystemMaxUse=20M`). Pulling the plug loses
  the logs since the last copy, so leave it off while debugging crashes in 13c.
- **Pulling the plug on stage** can corrupt the card. Once the player is stable, turn on Raspberry Pi
  OS's read-only overlay (`raspi-config`); log2ram is then unnecessary, and exporting a new rig
  needs either the overlay off or a separate writable place for rigs. **Decided in 13d: leave it off.** The player
  writes nothing but its log, `just send-rig` syncs the card, and with the overlay every new rig would need two reboots.
  Better insurance is a spare card with a copy of this one. Look again if a card ever breaks.
- **Bluetooth pairing** without a desktop: `bluetoothctl`, then `pair`, `connect` and `trust` (trust
  lets the controller reconnect by itself). If it connects and drops in a loop, `remove` it and pair
  again.
- **Gamepad:** those scripts read evdev directly and found X and Y swapped (`BTN_WEST` is the
  physical north button), and Select / Start swapped at times. SDL's mapping should handle this;
  check every button in 13c. Rumble worked there through the kernel's force feedback.
- **Power** (the human's setup, 2026-12-22): one SmallRig VB99 Pro mini V-mount (99 Wh) runs everything.
  The Pi is on its USB-C; the LEDs are on its D-tap, through a Kondor Blue Spark (an AC inverter)
  and a 5 V 50 W adapter. It lasted a full 90-minute set with RNBO, though the Pi was probably underpowered.
  - The Pi 5 wants 5 V at 5 A. "100 W" USB-C means 20 V; at 5 V such ports usually give 3 A (this
    one does: measured in 13a). Without 5 A the Pi limits **all its USB ports together to 600 mA**, which
    the interface, Teensy and gamepad share.
  - In 13a, on this battery with everything plugged in and the CPU busy, record `vcgencmd get_throttled` (`0x0` =
    no trouble since boot) and `vcgencmd get_config usb_max_current_enable` (0 = the 600 mA limit). If the USB devices
    drop out, power the interface separately or use a real 5 V 5 A source. `usb_max_current_enable=1`
    lifts the limit but adds no power, so it isn't a fix by itself.
  - A slowed-down CPU looks like a slow engine: benchmark on the battery **and** on a 27 W supply.
- **Visuals:** the scripts' `oscserial` passes RNBO's OSC to the Teensy (sousaVFX). Milestone 14
  (`PLAN_VFX.md`) replaces it: `tubarig-player` will send to the Teensy itself (14f, after 13c).

## 5. Open questions for the human

1. ~~Which audio interface?~~ Answered 2026-12-21: the **Zoom AMS-24**. The human's RNBO setup sent
   the main mix and the monitor mix to its two separate stereo outs, as SousaFX does here (main on
   1-2, monitor with the metronome on 3-4), so no channel remapping should be needed.
2. What buffer size or latency is good enough on stage?
3. How should presets be switched on the Pi: one rig at boot, or a gamepad combination?
4. ~~Should the Pi run from a battery?~~ Answered 2026-12-22: yes, as with RNBO (§4, Power). Still open:
   the case and cooling.

## 6. Risks

| Risk | Default |
| --- | --- |
| The slowest callbacks miss the deadline though the average is fine | 13a reports the worst case and uses a real take; a larger buffer is the first remedy. |
| Memory: each RissetDrop holds ~32 MB at 48 kHz, and loopers and delays hold audio too | Report peak memory in 13a. |
| USB audio on Linux varies by interface | The Zoom AMS-24's two stereo outs were already used with RNBO; test them through YUP's ALSA code early in 13c. |
| SD card wear, or corruption when the power is pulled | log2ram, then the read-only overlay (§4). |
| Thermal throttling in a closed case | Active cooler; the 10-minute benchmark. |
| The Mac and Pi versions drift apart | One source tree; the schema check above. |
