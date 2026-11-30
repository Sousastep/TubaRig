# TubaRig progress

One short entry per finished sub-step (PLAN.md §8).

## 1a. Scaffold — 2026-11-30

**Built.** CMake project on YUP pinned at `660b93a` (submodule `third_party/yup`, hash in
`third_party/yup_version.txt`). Configure applies `patches/yup/*.patch` idempotently; patch
0001 adds `YUP_ENABLE_SDL_JOYSTICK` (SDL now reports joystick drivers hidapi, iokit, mfi).
Targets: `TubaRig` (empty white window), `tubarig-render` (stub CLI: `--version`),
`tubarig-tests` (GoogleTest: deadzone maths, fixture check, RTSan smoke test in the rtsan
build only). Presets `default` (Xcode, `build/`) and `rtsan` (Ninja + Homebrew clang 23,
`build-rtsan/`, no app). `justfile` has every §7.1 target; `swap-test`, `gamepad-rate` and
`latency` are stubs that exit 1. Fixtures: `tests/fixtures/tuba_fmaj_scale_2oct.wav` (14 s)
and `tuba_low_chromatic.wav` (15.5 s, lowest notes), 48 kHz 24-bit mono.

**Try.** `just test`, `just rtsan`, `just run` (opens an empty TubaRig window; nothing to hear yet).

**Gotchas for next session.**
- First `just configure` takes ~4 minutes (fetches SDL, GoogleTest, etc.).
- Reading WAVs needs `yup::dr_libs` in the target's MODULES next to `yup_audio_formats`.
- After adding modules, the first Xcode build can fail on stale settings; rebuild once.
- `ld: warning: ignoring duplicate libraries: '-lobjc'` comes from YUP's link flags, not our code.
- RTSan only checks functions marked `[[clang::nonblocking]]` (or under `__rtsan` scoped
  realtime). Mark the audio callback and `EffectNode::process` paths that way in 2a.
- `sousa_fx_generator/tuba_recs/` holds only scales (no staccato or loud passage), so the
  fixtures are scale segments.

## 1b. Audio and gamepad — 2026-11-30

**Built.** `app/audio/AudioEngine`: pass-through, first active input → outputs 1–2, input
meter, `ScopedNoDenormals`; device chosen in the "Audio settings" window
(`yup::AudioDeviceManagerWindow`) and saved on every change to
`~/Library/Application Support/TubaRig/audio-device.xml`. `app/io/GamepadInput`: SDL3 gamepads
on a **dedicated poll thread** (init, `SDL_UpdateGamepads()` every ~1 ms, hot-plug), pushing
timestamped `GamepadEvent`s into two SPSC queues (audio thread drains its one into a
`ControllerState` every block; UI drains the other at 60 Hz). `engine/io/`: `SpscQueue`,
`ControllerState` (sticks up/right positive, triggers 0..1, 8-way D-pad). `app/ui/GamepadView`:
sticks with live scaled-radial deadzone circle (slider in the toolbar), raw vs processed dot,
triggers, buttons, D-pad. `just gamepad-rate` and `just latency` work (app modes
`--gamepad-rate`, `--latency`).

**Gates.**
- `just gamepad-rate`: PASS under the revised gate. Xbox Elite 2: 125 Hz over USB (both the
  GameController and HIDAPI drivers), ~44 Hz over Bluetooth; idle = redrawing, max gap 2.1
  report periods. Plain Bluetooth and USB both work; USB↔Bluetooth hot-plug works.
- `just latency` on **RME MADIface Pro (79250639)**: 310 samples = **6.46 ms** at 48 kHz/64
  (driver reports 157 + 153 exactly; Max measured 311). Over the 6 ms gate; this is the
  interface's limit, accepted by the human, who keeps 48 kHz/64 as the default. For reference:
  48k/32 = 5.12 ms, 96k/64 = 4.90 ms, 96k/32 = 4.23 ms.

**Try.** `just run`, pick the MADIface in Audio settings, play: you should hear the dry mic on
outputs 1–2 and see the meter move. Move sticks: the filled dot stays at the centre inside the
grey deadzone circle and reaches the edge at full throw.

**Gotchas for next session.**
- YUP's macOS main loop pumps SDL at ≤ 60 Hz (YUP_UPSTREAM.md), hence the poll thread. Never
  call SDL gamepad functions from another thread; the poll thread is the only producer of both
  queues.
- macOS asks for **Input Monitoring** the first time a gamepad is unplugged/replugged (SDL's
  HID path); approving it quits the app. Run gamepad tests through the bundle (`open`, as `just
  gamepad-rate` does) so the app's own permission applies.
- Elite 2 paddles arrive as A/B/X/Y (controller firmware default profile), not as paddle buttons.
- `yup::File::userApplicationDataDirectory` is `~/Library` on macOS; add `Application Support`.
- In zsh, `$args` isn't word-split: use `${=args}` when scripting app flags.
- A new source file is picked up only on the second Xcode build after adding it (glob re-check).
