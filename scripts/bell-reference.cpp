// SPDX-License-Identifier: GPL-2.0-or-later
// Runs the bell firmware's own headers on this computer and prints the pixels it would show: how
// tests/fixtures/bell/firmware-frames.txt was made (FastLED 3.10.10; not part of any build).
//   FL=~/Documents/Arduino/libraries/FastLED/src; FW=<sousaVFX-teensy>/SousaVFX
//   F="-std=c++17 -O1 -w -DFASTLED_STUB_IMPL -DARDUINO=10819 -I$FL -I$FL/platforms/stub"
//   clang++ $F -I"$FW" -DDEG_TO_RAD=0.017453292519943295 -c scripts/bell-reference.cpp -o ref.o
//   for b in "" fl/ platforms/ third_party/: echo '#include "<b>_build.cpp.hpp"' > x.cpp; clang++ $F -c x.cpp
//   clang++ -Wl,-dead_strip -Wl,-undefined,dynamic_lookup *.o -o ref
//   cut -d' ' -f1-21 firmware-frames.txt | sed -n 'p;n' | ./ref     (any argument: prints swapindex)
#include <FastLED.h>
#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <vector>
struct { int available() { return 0; } int read() { return 0; } int availableForWrite() { return 0; } void write (const char*, int) {} void send_now() {} } FakeSerial;
#define sniprintf snprintf
#define Serial FakeSerial
#ifndef ARRAY_SIZE
#define ARRAY_SIZE(A) (sizeof(A) / sizeof((A)[0]))
#endif
#include "coordinate_maps.h"
#include "easing.h"
#include "serial_params.h"
#include "palette_blend.h"
#include "patterns.h"
#include "pinwheel_mask.h"
#undef Serial
int main (int argc, char** argv)
{
    buildSmootherstepLUT(); buildCoordinateMaps(); initPalette();
    unsigned long t = 1000000; previousBlendMicros = t;
    int b[20], n;
    if (argc > 1) { for (int i = 0; i < NUM_LEDS; ++i) printf ("%d%s", swapindex[i], i % 26 == 25 ? ",\n" : ", "); return 0; }
    // Each line: how many frames, then the 20 bytes. Prints the line and the last frame's pixels
    while (scanf ("%d", &n) == 1)
    {
        uint8_t* p = reinterpret_cast<uint8_t*> (&params);
        printf ("%d", n);
        for (int i = 0; i < 20; ++i) { if (scanf ("%d", &b[i]) != 1) return 1; p[i] = uint8_t (b[i]); printf (" %d", b[i]); }
        for (int k = 0; k < n; ++k)
        {
            t += 3846;
            params.pattern %= patternCount;
            updatePaletteBlend (t);
            gradientOffsetInt = params.gradientOffset;
            gradientOffset16 = (params.gradientOffset << 8) | params.gradientOffsetLo;
            updateDivisionPhases();
            patterns[params.pattern]();
            applyPinwheelMask();
        }
        printf ("\n");
        for (int i = 0; i < NUM_LEDS; ++i) printf ("%02x%02x%02x", leds[i].r, leds[i].g, leds[i].b);
        printf ("\n");
    }
}
