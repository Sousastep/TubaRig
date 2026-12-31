# Installing

There is no download yet. You build TubaRig from its source code: a few commands in Terminal, and
some waiting the first time.

## What you need

**To play**

- A Mac.
- An audio interface with a microphone input. Clip a mic into the bell, and listen on headphones, in-ears or speakers.
- A gamepad, if you want your hands to control the sound. An Xbox controller is what TubaRig is tested with. USB and Bluetooth both work.

**To build**

- [Xcode](https://developer.apple.com/xcode/) 15.2 or newer. Open it once, so it can finish installing.
- [Homebrew](https://brew.sh), to get the next two:

```bash
brew install cmake just
```

CMake must be 3.31 or newer.

## Build it

Get the code. `--recursive` matters: it fetches the parts TubaRig is built on.

```bash
git clone --recursive https://github.com/Sousastep/TubaRig.git
```

```bash
cd TubaRig
```

Do this once. It makes a certificate on your Mac, so macOS remembers that TubaRig may use the
microphone instead of asking after every build:

```bash
just setup-codesign
```

Then build and open the app:

```bash
just run-release
```

!!! tip "Use `just run-release` for playing"
    `just run` builds a version for developers, which needs many times more computing power. A big rig
    can crackle in it and run easily in the release version.

macOS asks whether TubaRig may use the **microphone**. Say yes: that is how it hears your interface.

If you plug a gamepad in again later, macOS may ask for **Input Monitoring** too. Allowing it closes the app;
open it again.

## Update it

```bash
git pull --recurse-submodules
```

```bash
just configure
```

```bash
just run-release
```

Your rigs are safe: they are kept in `~/Library/Application Support/TubaRig`, not in the code's folder.

Next: [your first rig](first-rig.md).
