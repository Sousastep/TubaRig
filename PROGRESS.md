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
