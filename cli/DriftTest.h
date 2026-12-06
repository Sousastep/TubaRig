// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

/** tubarig-render --drift-test (PLAN_TEMPO §2 gate 2): 5 simulated minutes at 44.1 / 48 /
    96 kHz x blocks 1, 7, 64, 128, 333, 2048 x 97.3 / 123.456 / 137 BPM; the tempo clock
    (and, as later sub-steps land, every synced block) must stay within 1 sample per minute
    of the analytic t * bpm / 60. Returns the process exit code. */
int runDriftTest();
