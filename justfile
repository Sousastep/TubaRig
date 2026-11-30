# TubaRig build and verification gates (PLAN.md §7.1)

default:
    @just --list

# Configure the Xcode build in build/ (re-running is safe: patches apply idempotently)
configure:
    cmake --preset default

# Build app, CLI and tests (Debug)
build: _configured
    cmake --build --preset default

# Launch the app
run: build
    open "$(find build -path '*Debug/TubaRig.app' -maxdepth 4 | head -1)"

# GoogleTest suite
test: build
    ctest --preset default

# Engine, CLI and tests under RealtimeSanitizer (Ninja + Homebrew llvm, build-rtsan/)
rtsan:
    cmake --preset rtsan
    cmake --build --preset rtsan
    ctest --preset rtsan
    ./build-rtsan/tubarig-render --version

# Swap/click test at 32, 64 and 128 samples (Step 3a)
swap-test: build
    @echo "swap-test: not implemented yet (Step 3a)" >&2; exit 1

# Gamepad event rate, idle and redrawing; needs a controller (Step 1b)
gamepad-rate: build
    @echo "gamepad-rate: not implemented yet (Step 1b)" >&2; exit 1

# Round-trip latency through a loopback cable (Step 1b)
latency: build
    @echo "latency: not implemented yet (Step 1b)" >&2; exit 1

_configured:
    @test -f build/CMakeCache.txt || cmake --preset default
