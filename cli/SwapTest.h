// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

/** tubarig-render --swap-test [--block N]. Returns the process exit code. */
int runSwapTest (int block);

/** tubarig-render --edit-test [--block N]: the swap test's click checks over a script of
    Rig editor operations (Step 4a). */
int runEditTest (int block);
