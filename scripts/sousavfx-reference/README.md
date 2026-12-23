# The original SousaVFX, to compare with

`presets/factory/SousaVFX.tubavfx.json` rebuilds the human's `SousaVFX.rnbopat`. These scripts run the original
patch without Max and measure both. RNBO's generated C++ has Cycling '74's license: **never commit it** (work in a scratch folder).

1. Generate (needs Max with RNBO installed; the patch is only read):
   `RNBO_DIR=/Applications/Max.app/Contents/Resources/C74/packages/RNBO RNBO_APPSUPPORT_DIR=<scratch> node generate.js <SousaVFX.rnbopat> <scratch>/vfx.cpp`
2. Build, with X = `$RNBO_DIR/source/rnbo`:
   `clang++ -std=c++17 -O2 -w -I$X -I$X/common -I$X/src -I$X/src/3rdparty vfx.cpp run.cpp $X/RNBO.cpp -o run`
3. Signals: `python3 songs.py 2070 > songs.txt` (60 s of nothing, then 50 songs of 40 s at 120 BPM). A line is
   `t bar_phase bass tuba drum bass_loop playing drum_loop solo stutter new_song`; loops: 0 stopped, 1 recording, 2 playing, 3 stopping.
4. The original: `./run < songs.txt | grep -E '^[0-9]' > original.csv`
5. TubaRig: `TUBARIG_VFX_SCENARIO=songs.txt TUBARIG_VFX_OUT=ours.csv tubarig-tests --gtest_also_run_disabled_tests --gtest_filter='SousaVfx.DIS*'`
6. `python3 statistics.py original.csv`, and the same for `ours.csv`.

The original smooths its drum level itself (200 ms release). A VFX Send has done that already, so undo it
(level + 0.2 s x its slope while falling) before feeding the original a take's drum signal, or its drum looks start later.
