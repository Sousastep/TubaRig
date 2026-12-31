# TubaRig agent rules

TubaRig is an open multieffects rig for electronic tuba and low brass, built on
[YUP](https://github.com/kunitoki/yup) + CMake. The plan is `PLAN.md` (core) and
`PLAN_APPENDIX.md` (read sections on demand). Recent progress and the standing gotchas are in
`PROGRESS.md`; older entries are in `PROGRESS_HISTORY.md` (not loaded; grep it on demand).

Work in sub-steps (PLAN.md §8). A sub-step is done when its gates pass, it has appended a
short entry to `PROGRESS.md` (what was built, what to try and what you should hear,
gotchas for the next session) and its work is committed. `PROGRESS.md` is loaded into every
session, so keep it small: when a milestone's entries stop being current, move them to
`PROGRESS_HISTORY.md` and fold their lasting gotchas into its Standing gotchas list.

## Rules (PLAN.md §9)

1. **Never on the audio thread:** `new`/`malloc`, container growth, `yup::String`/`std::string`, locks, file I/O, logging (use a lock-free ring), ObjC/Cocoa or SDL calls, or compiling anything (`yup_expression` included).
2. Smooth every parameter (linear for gains, one-pole multiplicative for frequencies). Smooth or crossfade delay-time changes.
3. Use `ScopedNoDenormals` in the top-level callback; add DC offset or flush in feedback paths.
4. Oversample nonlinear blocks (2–4×) or use ADAA.
5. Every block survives `prepare()` at 44.1, 48 and 96 kHz and block sizes 1–2048, including odd sizes.
6. Tuba content is mostly 30 Hz–2 kHz with transients to ~8 kHz. Watch sub-bass phase on parallel paths.
7. **Never assume a JUCE API exists in YUP.** Open the header or `third_party/yup/docs/` first. YUP is JUCE 7-based with American spelling (`Color`), `.to<float>()` conversions, a different `Graphics`, fonts from `ApplicationTheme`, and no `juce_dsp` (no compressor, limiter, gate, chorus, phaser or ladder classes).
8. `yup/AGENTS.md` governs only the vendored tree. In TubaRig, agents build and test with TubaRig's `justfile`/CMake.
9. Never edit `third_party/yup` directly. Use `patches/yup/`. Copy YUP code you want to evolve into TubaRig's tree.
10. Never bump the YUP submodule as part of another task. Upgrades are their own task and their own commit: bump (directly on `main` is fine; no separate branch needed), re-apply or drop patches, audit the workarounds in `YUP_UPSTREAM.md`, run all tests.
11. **Log every YUP bug, missing feature and patch in `YUP_UPSTREAM.md`** (PLAN.md §9.1). Don't contact the YUP developer yourself.
12. **Don't read `archive/` unless the human asks.** It holds superseded plans, the original prompt and the planning-interview answers, all already folded into the plan.
13. **Verify with `just` targets** (PLAN.md §7.1), not ad-hoc commands, and don't call a sub-step done until its gates pass.
14. `sousa_fx_generator` is at `/Volumes/Dev/sousa_fx_generator`, on the external NVMe (PLAN_APPENDIX.md §A1). If the drive isn't mounted, ask the human; never copy it to the internal disk (space there is tight).

## The manual

- The website for players is `manual/` + `mkdocs.yml` (MkDocs Material, versions with Mike on the `gh-pages`
  branch). `just docs` previews it, `just docs-check` builds it strictly (run it after changing the manual or a
  block's texts). `just docs-deploy` publishes it: only when the human asks.
- `manual/reference/` is generated from the app's own help texts (`tubarig-render --describe-blocks`, then
  `scripts/docs/reference.py`) and isn't in git: edit the texts in `engine/`. A new category or binding group needs
  its intro line there and its page in `mkdocs.yml`.
- When a sub-step changes what a player sees or does, update its page too. Write for a 14-year-old tubist: short,
  concrete, no developer words. `just docs-screenshots` retakes most pictures.

## Build notes

- `just configure` applies `patches/yup/*.patch` idempotently, then generates the Xcode project in `build/`.
- The YUP submodule shows as dirty after configure when patches are applied (three today: the VST3 maker names, parameter changes and the sidechain for Audio Units); `.gitmodules` sets `ignore = dirty`. Never commit inside it.
- The engine (`engine/`) is a source list compiled into each target, because YUP modules are INTERFACE libraries. It must not use `yup_gui` or its split-out modules.
- `shared/` holds what the app and the headless player (`player/`, Linux only, `just build-linux` on the Pi) both
  use: gamepad, MIDI, OSC, AI control, `RigSession`. No `yup_gui` there either.
- `hosting/` holds what the app and tubarig-render share to run AU and VST3 plugins (macOS only, not in the
  RTSan build). No `yup_gui` there either.
- `scripting/` holds the YDSP compiler for the Script block (`YdspHost`): the app, tubarig-render and the tests,
  RTSan build included, on the Mac only (`TUBARIG_RUNS_SCRIPTS`). The engine sees only `engine/core/ScriptHost.h`.
  Example scripts are in `presets/scripts/`; a test compiles each one.
- YUP's GUI is split: `yup_gui` (components, graphics glue), `yup_gui_widgets` (stock widgets: buttons, `InPlaceTextEditor`, popup menus), `yup_gui_dialogs` (`FileChooser`), `yup_gui_theme` (stock theme and fonts). App headers include `<yup_gui_widgets/yup_gui_widgets.h>`. The app embeds the theme's JetBrains Mono (`YUP_EMBED_DEFAULT_THEME_TEXT_MONOSPACE_FONT=1`), which the canvas depends on.
- Our sources build with strict warnings (`-Wall -Wextra -Wpedantic -Wshadow -Wconversion ...`); YUP and third-party headers are treated as system headers.
- `just rtsan` uses the `rtsan` preset (Ninja + Homebrew llvm, `build-rtsan/`) and builds only the engine, CLI and tests. Audio-thread entry points carry `TUBARIG_NONBLOCKING` (`engine/core/Realtime.h`, `[[clang::nonblocking]]` in that build), so RTSan checks everything they call at runtime. `Engine::process` has it; give it to any new audio-thread entry point.
- After adding a source file, the first Xcode build may not see it (glob re-check); build again.
- `just test-quick` runs the suite without its slowest tests (listed in the justfile's
  `slow_tests`, about half the time; extra args go to GoogleTest, e.g. `--gtest_filter=Filter.*`).
  It's for iterating, not a gate: run `just test` before calling a sub-step done.
- `just build` signs `build/Debug/TubaRig.app` via `scripts/codesign-app.sh` using the persistent `"TubaRig Local Dev"` Keychain certificate (created once with `just setup-codesign`) or an `"Apple Development:"` identity, preserving debug entitlements. That keeps the Designated Requirement stable across rebuilds so `just run` and `just canvas-fps` open with live mic audio and never re-trigger the macOS Microphone prompt.
- If Keychain is unreachable (e.g. a sandboxed build, where `codesign-app.sh` falls back to ad-hoc signing) or you only need to open/check the UI without audio, use `just run-no-audio` (`TubaRig --no-audio`, or `just canvas-fps 5 --no-audio`): it skips opening CoreAudio, never triggers a macOS Microphone prompt, and does not touch the user's saved `audio-device.xml`.
