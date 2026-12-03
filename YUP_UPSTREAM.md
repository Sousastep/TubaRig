# YUP upstream log

YUP bugs, feature requests and local patches, for the human to pass on to the YUP
developer on Discord (PLAN.md §9.1). Agents add entries; the human decides what gets sent.

## SDL joystick subsystem is disabled
- Kind: patch
- Status: new
- Upstream? yes
- YUP commit: 660b93a6435f6d88e09ae696f6e1f285dca9dd98
- What happens / what we need: `cmake/yup_dependencies.cmake` forces `SDL_JOYSTICK OFF`, so the SDL3 gamepad API (`SDL_INIT_GAMEPAD`, `SDL_Gamepad`) is unavailable to apps that want game controllers. We need a way to turn it on without editing YUP.
- Our workaround: `patches/yup/0001-enable-sdl-joystick.patch` adds `option (YUP_ENABLE_SDL_JOYSTICK ... OFF)`; TubaRig sets it ON. Default behaviour is unchanged.
- Suggested message: Could YUP expose SDL's joystick/gamepad subsystem as a CMake option? Something like `YUP_ENABLE_SDL_JOYSTICK` (default OFF is fine) instead of forcing `SDL_JOYSTICK OFF` in yup_dependencies.cmake. Happy to send our 7-line patch as a PR.

## macOS main loop pumps SDL at most ~60 Hz
- Kind: bug
- Status: new
- Upstream? unsure (only matters to apps that read input SDL updates in the pump, like gamepads)
- YUP commit: 660b93a6435f6d88e09ae696f6e1f285dca9dd98
- What happens / what we need: `MessageManager::runDispatchLoop()` on macOS calls `runNSApplication (1000/60 ms)` before each `loopCallback()` (marked `// TODO`), and the SDL loop callback then sleeps 1 ms. SDL_PumpEvents therefore runs ≤ 60 Hz; we measured gamepad updates bunched at ~40 Hz with gaps up to 72 ms. Anything SDL timestamps at pump time inherits that jitter.
- Our workaround: none in YUP. TubaRig owns gamepads on its own thread (SDL_HINT_AUTO_UPDATE_JOYSTICKS=0, SDL_UpdateGamepads() every ~1 ms).
- Suggested message: On macOS the dispatch loop waits up to 16 ms in runNSApplication before each SDL pump (the 1000/60 TODO), so SDL input is pumped at ≤ 60 Hz. Would you consider pumping SDL more often, or waking the run loop when SDL has events? We worked around it with a gamepad poll thread.

## No Component::SafePointer
- Kind: missing feature
- Status: new
- Upstream? yes (small; JUCE users expect it)
- YUP commit: 660b93a6435f6d88e09ae696f6e1f285dca9dd98
- What happens / what we need: JUCE's `Component::SafePointer` (a component pointer that becomes null when the component is deleted) isn't in YUP. It's the usual guard for async callbacks such as `FileChooser`, whose macOS panel is non-modal (`beginWithCompletionHandler`), so the app can quit while it's open and the callback then runs on a deleted component.
- Our workaround: capture `yup::WeakReference<yup::Component> (this)` in the callback and return if it's null (`app/Main.cpp`, Load/Save dialogs).
- Suggested message: Would you add `Component::SafePointer<T>` (a typed wrapper over the existing `WeakReference<Component>`)? It's the idiom JUCE users reach for in FileChooser and callAsync callbacks.

## Mouse wheel events drop SDL's "flipped" direction
- Kind: missing feature
- Status: new
- Upstream? yes
- YUP commit: 660b93a6435f6d88e09ae696f6e1f285dca9dd98
- What happens / what we need: `yup_Windowing_sdl.cpp` builds `MouseWheelData` from `event->wheel.x/y` only and ignores `event->wheel.direction` (`SDL_MOUSEWHEEL_FLIPPED` when macOS natural scrolling is on). An app can't tell which way the user's system scrolls, so a canvas that should "follow the fingers" has to hard-code a direction.
- Our workaround: the canvas negates both wheel axes, which is right with natural scrolling on (the macOS default) and backwards with it off.
- Suggested message: Could `MouseWheelData` carry SDL's wheel direction (an `isReversed()` like JUCE's), so apps can respect the system's natural-scrolling setting?
