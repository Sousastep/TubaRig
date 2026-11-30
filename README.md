# TubaRig

An open, approachable multieffects rig for electronic tuba and other low brass: plug in a
mic and a gamepad, build effect chains and gamepad bindings visually, and play.

**Status:** early development. See [PLAN.md](PLAN.md) for the design and [PROGRESS.md](PROGRESS.md)
for what works so far.

## Build (macOS)

Needs Xcode ≥ 15.2, CMake ≥ 3.31 and [just](https://github.com/casey/just).

```bash
git clone --recursive https://github.com/Sousastep/TubaRig.git
cd TubaRig
just build
just test
just run
```

## License

GPL-2.0-or-later. See [LICENSE](LICENSE).
