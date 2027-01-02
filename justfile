# TubaRig build and verification gates (PLAN.md §7.1)

default:
    @just --list

# Configure the Xcode build in build/ (re-running is safe: patches apply idempotently)
configure:
    cmake --preset default

# One-time macOS setup: create & trust 'TubaRig Local Dev' in Keychain so Mic permission persists across rebuilds
setup-codesign:
    ./scripts/setup-codesign.sh

# Build app, CLI and tests (Debug), and the Release tubarig-render the agent's render pool runs
build: _configured
    cmake --build --preset default
    cmake --build --preset default --config Release --target tubarig-render
    ./scripts/codesign-app.sh build/Debug/TubaRig.app

# Launch the app
run: build
    open build/Debug/TubaRig.app

# Launch the app without starting CoreAudio (never prompts for Mic, even on an ad-hoc-signed/sandboxed build)
run-no-audio: build
    open build/Debug/TubaRig.app --args --no-audio

# Build the app optimised (Release, build/Release/TubaRig.app) and launch it: the effects
# use far less CPU than in the Debug build. Same signing, so the Microphone permission stays.
run-release: _configured
    cmake --build --preset default --config Release --target TubaRig
    ./scripts/codesign-app.sh build/Release/TubaRig.app
    open build/Release/TubaRig.app

# GoogleTest suite
test: build
    ctest --preset default

# The suite without its slowest tests (each >= 3 s in Debug), for
# iterating. Not a gate: run `just test` before calling a sub-step done. Extra args go to GoogleTest.
slow_tests := "ControlStudio.RenderCandidatesMatchTubarigRenderByHand:MixLoudness.Tech3341SinesAndGating:MixLoudness.Tech3342LoudnessRange:MixSpectrum.PinkIsFlatWhiteRisesThreeDbAnOctave:MixStereo.MonoWideAndInvertedNoise:MixMotion.AmToneModulationInBeats:MixMotion.ClickTrackTempoAndTransients:MixTexture.DecayOfKnownTime:Filter.PortedResCompAndBassSuck:Looper.MultiTapClearFromEveryStateAtAnyBlockSize:Presets.FactoryPresetsLoadAndPlay:TempoSync.BarLockedPortsFollowTheTempo:Reverb.VariantDecaysFollowTheSetting:Analysis.TrackerMatchesTheLabOnTubaRecordings"
test-quick *args: build
    ./build/Debug/tubarig-tests --gtest_brief=1 --gtest_filter='-{{slow_tests}}' {{args}}

# Engine, CLI and tests under RealtimeSanitizer (Ninja + Homebrew llvm, build-rtsan/)
rtsan:
    cmake --preset rtsan
    cmake --build --preset rtsan
    ctest --preset rtsan
    ./build-rtsan/tubarig-render --rig tests/fixtures/rigs/gain_chain.tubarig.json --in tests/fixtures/tuba_low_chromatic.wav --out build-rtsan/render-gain-chain.wav --block 64
    ./build-rtsan/tubarig-render --rig tests/fixtures/rigs/eq_overdrive.tubarig.json --in tests/fixtures/tuba_fmaj_scale_2oct.wav --out build-rtsan/render-eq-overdrive.wav --block 64
    ./build-rtsan/tubarig-render --rig tests/fixtures/rigs/pitch_tracker.tubarig.json --in tests/fixtures/tuba_low_chromatic.wav --out build-rtsan/render-pitch-tracker.wav --block 64
    ./build-rtsan/tubarig-render --rig tests/fixtures/rigs/pitch_tracking.tubarig.json --in tests/fixtures/tuba_fmaj_scale_2oct.wav --out build-rtsan/render-pitch-tracking.wav --block 64
    ./build-rtsan/tubarig-render --rig tests/fixtures/rigs/modulators.tubarig.json --in tests/fixtures/tuba_fmaj_scale_2oct.wav --out build-rtsan/render-modulators.wav --block 64
    ./build-rtsan/tubarig-render --rig tests/fixtures/rigs/filters.tubarig.json --in tests/fixtures/tuba_fmaj_scale_2oct.wav --out build-rtsan/render-filters.wav --block 64
    ./build-rtsan/tubarig-render --rig tests/fixtures/rigs/dynamics.tubarig.json --in tests/fixtures/tuba_fmaj_scale_2oct.wav --out build-rtsan/render-dynamics.wav --block 64
    ./build-rtsan/tubarig-render --rig tests/fixtures/rigs/limiters.tubarig.json --in tests/fixtures/tuba_fmaj_scale_2oct.wav --out build-rtsan/render-limiters.wav --block 64
    ./build-rtsan/tubarig-render --rig tests/fixtures/rigs/routing.tubarig.json --in tests/fixtures/tuba_fmaj_scale_2oct.wav --out build-rtsan/render-routing.wav --block 64
    ./build-rtsan/tubarig-render --rig tests/fixtures/rigs/env_window.tubarig.json --in tests/fixtures/tuba_fmaj_scale_2oct.wav --out build-rtsan/render-env-window.wav --block 64
    ./build-rtsan/tubarig-render --rig tests/fixtures/rigs/resonators.tubarig.json --in tests/fixtures/tuba_fmaj_scale_2oct.wav --out build-rtsan/render-resonators.wav --block 64
    ./build-rtsan/tubarig-render --rig tests/fixtures/rigs/pitch.tubarig.json --in tests/fixtures/tuba_fmaj_scale_2oct.wav --out build-rtsan/render-pitch.wav --block 64
    ./build-rtsan/tubarig-render --rig tests/fixtures/rigs/modulation.tubarig.json --in tests/fixtures/tuba_fmaj_scale_2oct.wav --out build-rtsan/render-modulation.wav --block 64
    ./build-rtsan/tubarig-render --rig tests/fixtures/rigs/flanger_phaser_rotary.tubarig.json --in tests/fixtures/tuba_fmaj_scale_2oct.wav --out build-rtsan/render-flanger_phaser_rotary.wav --block 64
    ./build-rtsan/tubarig-render --rig tests/fixtures/rigs/drive.tubarig.json --in tests/fixtures/tuba_fmaj_scale_2oct.wav --out build-rtsan/render-drive.wav --block 64
    ./build-rtsan/tubarig-render --rig tests/fixtures/rigs/fold_crush_cab.tubarig.json --in tests/fixtures/tuba_fmaj_scale_2oct.wav --out build-rtsan/render-fold_crush_cab.wav --block 64
    ./build-rtsan/tubarig-render --rig tests/fixtures/rigs/echoes.tubarig.json --in tests/fixtures/tuba_fmaj_scale_2oct.wav --out build-rtsan/render-echoes.wav --block 64 --tail 4
    ./build-rtsan/tubarig-render --rig tests/fixtures/rigs/reverbs.tubarig.json --in tests/fixtures/tuba_fmaj_scale_2oct.wav --out build-rtsan/render-reverbs.wav --block 64 --tail 6
    ./build-rtsan/tubarig-render --rig tests/fixtures/rigs/synths.tubarig.json --in tests/fixtures/tuba_fmaj_scale_2oct.wav --out build-rtsan/render-synths.wav --block 64
    ./build-rtsan/tubarig-render --rig tests/fixtures/rigs/tempo_sync.tubarig.json --in tests/fixtures/tuba_fmaj_scale_2oct.wav --out build-rtsan/render-tempo-sync.wav --block 64 --bpm 137
    ./build-rtsan/tubarig-render --rig tests/fixtures/rigs/stutter.tubarig.json --bindings tests/fixtures/bindings/stutter_bars.tubabind.json --in tests/fixtures/tuba_fmaj_scale_2oct.wav --out build-rtsan/render-stutter.wav --block 64 --tail 2 --bpm 137
    ./build-rtsan/tubarig-render --rig tests/fixtures/rigs/looper.tubarig.json --in tests/fixtures/tuba_fmaj_scale_2oct.wav --out build-rtsan/render-looper.wav --block 64 --tail 4 --bpm 137
    ./build-rtsan/tubarig-render --rig tests/fixtures/rigs/drum_sampler.tubarig.json --bindings tests/fixtures/bindings/drum_beats.tubabind.json --in tests/fixtures/tuba_fmaj_scale_2oct.wav --out build-rtsan/render-drums.wav --block 64 --tail 2 --bpm 137
    ./build-rtsan/tubarig-render --rig tests/fixtures/rigs/looper_overdub.tubarig.json --bindings tests/fixtures/bindings/looper_bars.tubabind.json --in tests/fixtures/tuba_fmaj_scale_2oct.wav --out build-rtsan/render-looper-overdub.wav --block 64 --tail 4 --bpm 137
    ./build-rtsan/tubarig-render --rig tests/fixtures/rigs/risset_drop.tubarig.json --bindings tests/fixtures/bindings/risset_bars.tubabind.json --in tests/fixtures/tuba_fmaj_scale_2oct.wav --out build-rtsan/render-risset-drop.wav --block 64 --tail 4 --bpm 137
    ./build-rtsan/tubarig-render --rig tests/fixtures/rigs/metronome.tubarig.json --in tests/fixtures/tuba_fmaj_scale_2oct.wav --out build-rtsan/render-metronome.wav --block 64 --bpm 137
    ./build-rtsan/tubarig-render --rig tests/fixtures/rigs/scripts.tubarig.json --in tests/fixtures/tuba_fmaj_scale_2oct.wav --out build-rtsan/render-scripts.wav --block 64 --tail 2 --bpm 137
    ./build-rtsan/tubarig-render --rig tests/fixtures/rigs/full_chain.tubarig.json --in tests/fixtures/tuba_fmaj_scale_2oct.wav --out build-rtsan/render-full-chain.wav --block 64 --tail 4 --bpm 137

# Raspberry Pi 5 (PLAN_PI 13a), run on the Pi: engine, CLI and tests in Release (build-linux/).
# `just jobs=2 build-linux` if compiling runs out of memory (4 GB takes 4)
jobs := "4"
build-linux:
    @test -f build-linux/CMakeCache.txt || cmake --preset linux-arm64
    cmake --build --preset linux-arm64 --parallel {{jobs}}

# The test suite on the Pi, in 4 processes; Link's tests alone afterwards (parallel ones find each other)
test-linux: build-linux
    #!/usr/bin/env bash
    fail=0; pids=()
    for i in 0 1 2 3; do
        GTEST_TOTAL_SHARDS=4 GTEST_SHARD_INDEX=$i ./build-linux/tubarig-tests --gtest_brief=1 --gtest_filter='-Link.*:{{linux_skip}}' & pids+=($!)
    done
    for p in "${pids[@]}"; do wait $p || fail=1; done
    ./build-linux/tubarig-tests --gtest_brief=1 --gtest_filter='Link.*' || fail=1
    exit $fail

# Tests that need macOS, skipped by name on the Pi
linux_skip := ""

# Callback times against the deadline, with the Pi's temperature, clock speed and throttling logged:
# `just bench-linux --take DIR --block 64 --seconds 60 --realtime` (cli/Bench.h). On the Pi
bench-linux *args:
    ./scripts/bench-pi.sh {{args}}

# Send the committed branch to the Pi's checkout (set up once: PROGRESS.md 13a). From the Mac
push-pi host="jbaylies@192.168.1.38":
    git push ssh://{{host}}/~/TubaRig HEAD:main

# Copy TubaRig's newest "Export for player" to the Pi and play it there: `just send-rig`, or a folder: `just send-rig "/path/to/export"`
send-rig folder="" host="jbaylies@192.168.1.38":
    ./scripts/send-rig.sh "{{host}}" "{{folder}}"

# Tempo drift gate (PLAN_TEMPO §2): 5 simulated minutes per rate/block/tempo, < 1 sample per minute
drift-test:
    cmake --preset rtsan
    cmake --build --preset rtsan --target tubarig-render
    ./build-rtsan/tubarig-render --drift-test

# Swap/click test at 32, 64 and 128 samples: optimised RTSan build, so timing is real and the swap path is checked for RT safety
swap-test:
    cmake --preset rtsan
    cmake --build --preset rtsan --target tubarig-render
    ./build-rtsan/tubarig-render --swap-test --block 32
    ./build-rtsan/tubarig-render --swap-test --block 64
    ./build-rtsan/tubarig-render --swap-test --block 128
    ./build-rtsan/tubarig-render --edit-test --block 32
    ./build-rtsan/tubarig-render --edit-test --block 64
    ./build-rtsan/tubarig-render --edit-test --block 128

# Exact replay (PLAN_CAPTURE 12b, 12c): scripted takes recorded as the app records them (an
# audio thread, background compiles, graph actions, MIDI, Link), replayed offline and through the
# live engine (in-app replay, at other callback sizes), must null bit for bit. Optimised RTSan
# build, so the capture and replay paths are checked for RT safety too.
# TUBARIG_REPLAY_TEST_ONLY=<scenario> runs one scenario
replay-test:
    cmake --preset rtsan
    cmake --build --preset rtsan --target tubarig-render
    ./build-rtsan/tubarig-render --replay-test

# Mix analysis (PLAN_CAPTURE 12d): every fixture rig rendered over a fixture recording and
# analysed, JSON and pictures in build/analyse-fixtures/ (Debug: about 6x real time)
analyse-fixtures: build
    ./build/Debug/tubarig-render --analyse-fixtures build/analyse-fixtures

# Rig editor canvas frame rate with 20 boxes and meters running (Step 4a gate)
canvas-fps seconds="5" flags="": build
    #!/usr/bin/env bash
    out="$(mktemp -t tubarig-fps)"
    open -W -n --stdout "$out" build/Debug/TubaRig.app --args --canvas-fps {{seconds}} {{flags}}
    cat "$out"
    grep -q "canvas-fps: PASS" "$out"

# Check the biome drawings (app/ui/yui/*.yui) with YUP's host yup_yui_tool, loaded as the app
# embeds them (the first run builds the tool into build/_yup_host_tools, ~2 min). Run it after
# any .yui change, beside just test.
yui-verify: _configured
    cmake --build --preset default --target TubaRigYuiCheck_verify
    build/_yup_host_tools/bin/yup_yui_tool lint app/ui/yui/drafting.yui app/ui/yui/underpass.yui app/ui/yui/cut_paper.yui app/ui/yui/night_garden.yui app/ui/yui/loom.yui app/ui/yui/mecha_hud.yui app/ui/yui/cyberdeck.yui app/ui/yui/callout.yui app/ui/yui/black_tide.yui app/ui/yui/jellybean.yui app/ui/yui/ion_kiln.yui app/ui/yui/biome_sheet.yui app/ui/yui/biome_gallery.yui app/ui/yui/mossgrove.yui app/ui/yui/sporeglow.yui app/ui/yui/clearwater.yui app/ui/yui/biome_sheet_living.yui

# Render the biome comparison sheet (every drawing, Light, Dark and High Contrast) with yup_yui_tool
yui-render out="build/biome-evidence/yui-sheet": yui-verify
    mkdir -p {{out}}
    build/_yup_host_tools/bin/yup_yui_tool render app/ui/yui/biome_sheet.yui --output {{out}}/biome_sheet_light.png --theme light
    build/_yup_host_tools/bin/yup_yui_tool render app/ui/yui/biome_sheet.yui --output {{out}}/biome_sheet_dark.png --theme dark
    build/_yup_host_tools/bin/yup_yui_tool render app/ui/yui/biome_sheet_living.yui --output {{out}}/biome_sheet_living_light.png --theme light
    build/_yup_host_tools/bin/yup_yui_tool render app/ui/yui/biome_sheet_living.yui --output {{out}}/biome_sheet_living_dark.png --theme dark
    build/_yup_host_tools/bin/yup_yui_tool render app/ui/yui/biome_gallery.yui --output {{out}}/biome_gallery_light.png --theme light
    build/_yup_host_tools/bin/yup_yui_tool render app/ui/yui/biome_gallery.yui --output {{out}}/biome_gallery_dark.png --theme dark

# Gamepad update rate, idle and redrawing; keep both sticks moving (runs via the app bundle for its permissions)
gamepad-rate seconds="5": build
    #!/usr/bin/env bash
    out="$(mktemp -t tubarig-rate)"
    open -W -n --stdout "$out" build/Debug/TubaRig.app --args --gamepad-rate {{seconds}}
    cat "$out"
    grep -q "gamepad-rate: PASS" "$out"

# A picture of the app with made-up gamepad input, in build/gamepad-evidence/: `just gamepad-snapshot visuals light pd alternate 1280x520`
# (demo: idle, active, alternate, disconnected, replay, denied, elite2, standard)
gamepad-snapshot view="perform" theme="dark" biome="pd" demo="active" size="1280x760": build
    build/Debug/TubaRig.app/Contents/MacOS/TubaRig --snapshot "build/gamepad-evidence/{{view}}-{{theme}}-{{biome}}-{{demo}}-{{size}}.png" --panels --view "{{view}}" --theme "{{theme}}" --biome "{{biome}}" --gamepad-demo "{{demo}}" --size "{{size}}"

# Round-trip latency through a loopback cable (output 1 -> input 1); device "" = the saved one
latency device="" buffer="64" rate="": build
    build/Debug/TubaRig.app/Contents/MacOS/TubaRig --latency --device "{{device}}" --buffer {{buffer}} --rate "{{rate}}"

# The manual (manual/, MkDocs Material): build the block reference and open a live preview on http://127.0.0.1:8000
docs: _docs-reference
    NO_MKDOCS_2_WARNING=1 build-docs/venv/bin/mkdocs serve --open

# Build the manual into build-docs/site, failing on any broken link. Run it after changing the manual or a block's texts
docs-check: _docs-reference
    NO_MKDOCS_2_WARNING=1 build-docs/venv/bin/mkdocs build --strict --quiet

# Publish the manual to the gh-pages branch, live at once: `just docs-deploy` for "dev" (what is on
# main now), `just docs-deploy 1.0 latest` for a release, which then becomes what visitors see first
docs-deploy version="dev" alias="": docs-check
    #!/usr/bin/env bash
    set -euo pipefail
    git diff --quiet HEAD -- manual mkdocs.yml scripts/docs engine || { echo "Commit the manual's changes first"; exit 1; }
    export PATH="$PWD/build-docs/venv/bin:$PATH"
    git fetch origin gh-pages:gh-pages 2>/dev/null || echo "No gh-pages branch yet: making it"
    mike deploy --update-aliases {{version}} {{alias}}
    if [[ -n "{{alias}}" ]]; then mike set-default {{alias}}
    elif ! git cat-file -e gh-pages:index.html 2>/dev/null; then mike set-default {{version}}; fi
    git push origin gh-pages

# Retake the manual's screenshots after the app's looks change
docs-screenshots: build
    scripts/docs/screenshots.sh

# MkDocs in its own venv, and manual/reference/ from the app's own help texts
_docs-reference: _configured
    @test -x build-docs/venv/bin/mkdocs || python3 -m venv build-docs/venv
    @build-docs/venv/bin/pip install --quiet --disable-pip-version-check -r scripts/docs/requirements.txt
    cmake --build --preset default --target tubarig-render -- -quiet
    ./build/Debug/tubarig-render --describe-blocks build-docs/blocks.json
    python3 scripts/docs/reference.py build-docs/blocks.json manual/reference

_configured:
    @test -f build/CMakeCache.txt || cmake --preset default
