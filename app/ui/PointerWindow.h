// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

namespace tubarig::pointer
{

/** False when another window, the app's own or another app's, is in front of `nativeWindow` (an NSWindow*) at
    the pointer. YUP's SDL windows each poll the global pointer and hover whatever is under it
    in their own content, so a window behind the Takes window kept setting its own cursor
    (the arrow) while the Takes window set the hand: the cursor flickered (YUP_UPSTREAM.md).
    Another app's window counts only if it is an ordinary one: overlays (screen
    dimmers and the like) don't. True off macOS, outside the window, or when it can't tell. Main thread. */
bool isFrontmostAtPointer (void* nativeWindow);

} // namespace tubarig::pointer
