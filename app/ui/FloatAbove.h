// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

namespace tubarig
{

/** Keeps `window` in front of `main` (both NSWindow*), whichever is clicked, but not in front of
    other apps: it becomes main's child window, so it also moves, hides and goes full screen with
    it. Of several, the focused one is in front. Hiding a child window ends that, so call this
    often (the main window's timer): it does nothing when there is nothing to change. Not by SDL_SetWindowParent: SDL then
    shows a focused child again as it hides it, and destroys children with their parent. Does
    nothing off macOS. Main thread. */
void floatAbove (void* window, void* main);

} // namespace tubarig
