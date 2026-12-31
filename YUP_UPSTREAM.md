# YUP upstream log

YUP bugs, feature requests and local patches, for the human to pass on to the YUP
developer on Discord (PLAN.md §9.1). Agents add entries; the human decides what gets sent.

## SDL joystick subsystem is disabled
- Kind: patch
- Status: fixed upstream (YUP 825dbebe: `YUP_ENABLE_SDL_JOYSTICK` option, plus `YUP_ENABLE_SDL_HAPTIC`)
- Upstream? yes
- YUP commit: 660b93a6435f6d88e09ae696f6e1f285dca9dd98
- What happens / what we need: `cmake/yup_dependencies.cmake` forces `SDL_JOYSTICK OFF`, so the SDL3 gamepad API (`SDL_INIT_GAMEPAD`, `SDL_Gamepad`) is unavailable to apps that want game controllers. We need a way to turn it on without editing YUP.
- Our workaround: was `patches/yup/0001-enable-sdl-joystick.patch`; deleted in the 825dbebe bump. TubaRig now sets YUP's own option ON in `CMakeLists.txt`.
- Suggested message: Could YUP expose SDL's joystick/gamepad subsystem as a CMake option? Something like `YUP_ENABLE_SDL_JOYSTICK` (default OFF is fine) instead of forcing `SDL_JOYSTICK OFF` in yup_dependencies.cmake. Happy to send our 7-line patch as a PR.

## macOS main loop pumps SDL at most ~60 Hz
- Kind: bug
- Status: wontfix for now. The YUP dev says pumping more often on the message thread would compete with rendering, timers and input, so polling on an app thread is the lighter path. YUP's docs now describe exactly our approach (`SDL_HINT_AUTO_UPDATE_JOYSTICKS` = 0, `SDL_UpdateGamepads` on the thread that started the subsystem). The dev may add a configurable message-thread pump interval on a branch that needs testing on every platform (`dev/granular_message_pump` upstream, still not in main as of v3.0.0); nothing to adopt yet.
- Upstream? unsure (only matters to apps that read input SDL updates in the pump, like gamepads)
- YUP commit: 660b93a6435f6d88e09ae696f6e1f285dca9dd98
- What happens / what we need: `MessageManager::runDispatchLoop()` on macOS calls `runNSApplication (1000/60 ms)` before each `loopCallback()` (marked `// TODO`), and the SDL loop callback then sleeps 1 ms. SDL_PumpEvents therefore runs ≤ 60 Hz; we measured gamepad updates bunched at ~40 Hz with gaps up to 72 ms. Anything SDL timestamps at pump time inherits that jitter.
- Our workaround: none in YUP. TubaRig owns gamepads on its own thread (SDL_HINT_AUTO_UPDATE_JOYSTICKS=0, SDL_UpdateGamepads() every ~1 ms), which is now YUP's documented approach, so we keep it even if a pump-interval flag lands.
- Suggested message: On macOS the dispatch loop waits up to 16 ms in runNSApplication before each SDL pump (the 1000/60 TODO), so SDL input is pumped at ≤ 60 Hz. Would you consider pumping SDL more often, or waking the run loop when SDL has events? We worked around it with a gamepad poll thread.

## No Component::SafePointer
- Kind: missing feature
- Status: fixed upstream (YUP 825dbebe: `Component::SafePointer<T>`)
- Upstream? yes (small; JUCE users expect it)
- YUP commit: 660b93a6435f6d88e09ae696f6e1f285dca9dd98
- What happens / what we need: JUCE's `Component::SafePointer` (a component pointer that becomes null when the component is deleted) isn't in YUP. It's the usual guard for async callbacks such as `FileChooser`, whose macOS panel is non-modal (`beginWithCompletionHandler`), so the app can quit while it's open and the callback then runs on a deleted component.
- Our workaround: was a `yup::WeakReference<yup::Component>` capture; `app/Main.cpp` Load/Save dialogs now capture `SafePointer`.
- Suggested message: Would you add `Component::SafePointer<T>` (a typed wrapper over the existing `WeakReference<Component>`)? It's the idiom JUCE users reach for in FileChooser and callAsync callbacks.

## Mouse wheel events drop SDL's "flipped" direction
- Kind: missing feature
- Status: fixed upstream (YUP 825dbebe: `MouseWheelData::isReversed()`)
- Upstream? yes
- YUP commit: 660b93a6435f6d88e09ae696f6e1f285dca9dd98
- What happens / what we need: `yup_Windowing_sdl.cpp` builds `MouseWheelData` from `event->wheel.x/y` only and ignores `event->wheel.direction` (`SDL_MOUSEWHEEL_FLIPPED` when macOS natural scrolling is on). An app can't tell which way the user's system scrolls, so a canvas that should "follow the fingers" has to hard-code a direction.
- Our workaround: none needed after all. SDL's deltas already include the system's inversion (`isReversed()` only reports it), so fixed signs respect the setting; multiplying by the flag would invert twice. Our real bug was the horizontal sign: SDL negates macOS's horizontal delta but not the vertical one, so the axes need opposite signs (`Canvas::mouseWheel`). The flag is still useful to YUP users who need the physical direction; nothing to send.
- Suggested message: Could `MouseWheelData` carry SDL's wheel direction (an `isReversed()` like JUCE's), so apps can respect the system's natural-scrolling setting?

## Module split (YUP 8bc8feb9, "Refactor of the modules")
- Kind: patch
- Status: adopted (no action upstream)
- Upstream? no (note for us, not a request)
- YUP commit: 825dbebe31adee7edb45b6364842a30e1fef6ba6
- What happens / what we need: `yup_gui` is split into `yup_gui_widgets`, `yup_gui_dialogs`, `yup_gui_theme` and `yup_gui_code`; `yup_core` loses `yup_javascript` and `yup_yaml`; `yup_audio_mpe` leaves `yup_audio_basics`. `yup_gui_theme` no longer embeds the monospace font by default (it loads it from the system).
- Our workaround: the app target adds `yup_gui_widgets`, `yup_gui_theme` and `yup_gui_dialogs`; app headers include `yup_gui_widgets`; `YUP_EMBED_DEFAULT_THEME_TEXT_MONOSPACE_FONT=1` keeps JetBrains Mono, which the canvas layout depends on. The engine, CLI and tests needed no change.
- Suggested message: none needed.

## Mouse wheel goes to the focused component, not the one under the pointer
- Kind: bug
- Status: fixed upstream (YUP d138723b: `handleMouseWheel` now sends the wheel to the pressed component during a drag, else the component under the pointer, bubbling to parents in `Component::internalMouseWheel`)
- Upstream? yes
- YUP commit: 825dbebe31adee7edb45b6364842a30e1fef6ba6
- What happens / what we need: `SDLComponentNative::handleMouseWheel` sends the wheel to `lastComponentClicked`, else `lastComponentFocused`, else the component under the mouse. So a component that has keyboard focus takes every wheel event in the window: our canvas scrolled only after being clicked, and the palette beside it never scrolled while the canvas had focus. Desktop apps (and JUCE) send the wheel to the component under the pointer.
- Our workaround: was `app/ui/WheelUnderPointer.h`, a `DesktopInputFilter` that sent the wheel to the component under the pointer; deleted in the d138723b bump.
- Suggested message: Wheel events go to the last clicked or the focused component before the one under the pointer, so a focused view takes the wheel even when the pointer is over a different scrollable panel. Would you dispatch the wheel to the component under the pointer (bubbling to parents), as JUCE does? We use a DesktopInputFilter for now.

## No way to add an Info.plist key without replacing the whole plist
- Kind: missing feature
- Status: fixed upstream (YUP d138723b, #311: `yup_standalone_app (... PLIST_ENTRIES key value ...)`, merged into YUP's template with `plutil -replace`)
- Upstream? yes (small)
- YUP commit: 825dbebe31adee7edb45b6364842a30e1fef6ba6
- What happens / what we need: `yup_standalone_app` on macOS fills `platforms/mac/ApplicationInfo.plist.in` with only `MICROPHONE_USAGE`; any other key (here `NSLocalNetworkUsageDescription`, for Ableton Link's local network prompt) needs `CUSTOM_PLIST`, which replaces the whole template, so the app must copy YUP's plist and keep it in step by hand.
- Our workaround: was `app/Info.plist` passed as `CUSTOM_PLIST`; deleted in the d138723b bump. `CMakeLists.txt` now passes `MICROPHONE_USAGE` and `PLIST_ENTRIES NSLocalNetworkUsageDescription "..."` (the built plist has the same keys and values as before).
- Suggested message: Could `yup_standalone_app` take extra plist entries (e.g. `PLIST_ENTRIES key value ...`, or a `LOCAL_NETWORK_USAGE` like `MICROPHONE_USAGE`) merged into YUP's template, instead of only a full `CUSTOM_PLIST`?

## No platform accessibility layer (NSAccessibility / UIA) in yup_gui
- Kind: feature request
- Status: open (still none in YUP 9397caf2; `ComponentNative::getNativeHandle()` is now documented as the NSWindow on macOS, which the planned overlay needs)
- Upstream? yes
- YUP commit: 825dbebe31adee7edb45b6364842a30e1fef6ba6
- What happens / what we need: `yup_gui` renders all components onto a single SDL3-backed native view and has no accessibility handler or platform bridge (`NSAccessibility` on macOS, UI Automation on Windows). VoiceOver and Accessibility Inspector see an opaque, empty window with no child elements, roles, labels, values, or actions — including stock widgets like `TextButton`, `PopupMenu`, and `AudioDeviceManagerWindow`.
- Our workaround: planned (`PLAN_ACCESSIBILITY.md` 9b–9c): a TubaRig-local semantic tree (`app/a11y/A11yTree`) bridged to AppKit via a transparent overlay `NSView` (`hitTest:` returning `nil`) attached to `NSWindow.contentView` via `Component::getNativeHandle()`.
- Suggested message: Are there plans to add an accessibility layer to `yup_gui` (like JUCE's `AccessibilityHandler` bridging to `NSAccessibility` on macOS and UIA on Windows)? Right now VoiceOver sees an empty canvas for all YUP windows and stock widgets; we're building a local `NSAccessibility` overlay bridge on `NSWindow.contentView` for our app in the meantime.

## Button / TextButton does not handle Space or Enter in keyDown()
- Kind: feature request
- Status: fixed upstream (YUP d138723b: `Button::keyDown` clicks on Space, Enter and keypad Enter while enabled and focused; ignored with Ctrl/Cmd/Alt)
- Upstream? yes
- YUP commit: 825dbebe31adee7edb45b6364842a30e1fef6ba6
- What happens / what we need: `yup::Button` and `yup::TextButton` in `yup_gui_widgets` do not override `keyDown()`, so a focused button cannot be activated with Space or Enter (unlike `Slider`, `ListBox`, and `TabBar`, which do override `keyDown()`).
- Our workaround: none needed (was only planned for 9d); 9d's `KeyNavigator` only has to move focus.
- Suggested message: `yup::Button` / `yup::TextButton` don't override `keyDown()`, so focused buttons can't be triggered with Space or Enter when navigating by keyboard. Could `Button::keyDown` trigger a click on Space/Return?

## PopupMenu has no keyboard navigation
- Kind: feature request
- Status: fixed upstream (YUP d138723b: a shown menu takes Up/Down, Enter/Space/keypad Enter, Left/Right for submenus and Escape; documented in `yup_PopupMenu.h`. Note: 825dbebe already had a `keyDown` with arrows and Enter, so this entry overstated the gap; d138723b added Space, fixed wrap-around scrolling and Left from a mouse-opened submenu.)
- Upstream? yes
- YUP commit: 825dbebe31adee7edb45b6364842a30e1fef6ba6
- What happens / what we need: `yup::PopupMenu` does not override `keyDown()`, so open popup menus are mouse-only — Up/Down cannot highlight items, Enter/Space cannot select, Left/Right cannot open/close submenus, and Escape cannot dismiss them.
- Our workaround: none needed (the planned `patches/yup/` patch is dropped).
- Suggested message: `yup::PopupMenu` doesn't handle keyboard navigation (Up/Down to move selection, Enter/Space to pick, Escape to dismiss, Left/Right for submenus). Would you accept a PR adding keyboard navigation to `PopupMenu`?

## High-contrast outlines on stock buttons
- Kind: note (no upstream request)
- Status: supported natively (already in YUP 825dbebe; adopted in the d138723b bump)
- Upstream? no
- YUP commit: d138723b07ba66edc5152fb3712aa33b97a53dec
- What happens / what we need: 9a drew 1-px white borders over the toolbar and transport `TextButton`s in High Contrast (`WORKAROUND(YUP_UPSTREAM)` overlays in `app/Main.cpp` and `app/ui/TransportBar.cpp`), assuming YUP had no outline mode. YUP's theme already strokes every `TextButton` with the palette's `outline` role (1 px, corner radius 4; `TextButton::Style::outlineColorId` per button).
- Our workaround: removed. `theme::apply()` sets `ThemePalette::Role::outline` to the ink (white) in High Contrast. The overlays that remain draw TubaRig's own accent bars (Power, Learn, Link), not workarounds.
- Suggested message: none needed.

## DocumentWindow bounds switch between frame and client area
- Kind: bug
- Status: fixed upstream (in YUP 9397caf2: `getBounds()` and `setBounds()` are both the outer frame, plus `ComponentNative::getFrameMargins()`)
- Upstream? yes
- YUP commit: d138723b
- What happens / what we need: on a decorated top-level window, `setBounds()` takes the outer frame (`SDLComponentNative::setBounds` subtracts `SDL_GetWindowBordersSize` before sizing and placing the SDL window) and `getBounds()` returns that frame afterwards; but once the user moves or resizes the window, `handleMoved`/`handleResized` store SDL's client-area position and size. So `getBounds()` means two things, and an app that saves `getBounds()` and restores it with `setBounds()` creeps by the title bar each restart. There's also no API for the frame margins, or for the `SDL_Window` behind a component.
- Our workaround: removed in the 9397caf2 bump (it read the frame from SDL). Window sizes now always include the title bar, so our windows are placed with `centreWithContentSize` (`app/ui/ContentSize.h`).
- Suggested message: `DocumentWindow::getBounds()` is the outer frame after `setBounds()` but the client area after the user moves/resizes the window (handleMoved/handleResized store SDL's client rect), so save/restore of window bounds drifts by the title bar. Could both be the same space (ideally the frame, as `setBounds` takes), or could there be `getFrameBounds()`/`setFrameBounds()`?

## No OSC module
- Kind: missing feature
- Status: open (still in YUP 9397caf2)
- Upstream? yes
- YUP commit: d138723b
- What happens / what we need: JUCE's `juce_osc` didn't come over, so there is no OSC encoder, decoder, sender or receiver.
- Our workaround: `engine/io/Osc.cpp` encodes OSC 1.0 messages (one argument or none, no bundles); `shared/io/OscOutput` sends them with `yup::DatagramSocket` (PLAN_MIDI_OSC.md 10c). OSC input isn't built.
- Suggested message: Is an OSC module (like juce_osc: OSCSender/OSCReceiver, messages and bundles) planned? We send OSC from TubaRig with our own encoder over DatagramSocket for now.

## Stock Audio settings window has its own MIDI section
- Kind: missing feature
- Status: fixed upstream (in YUP 9397caf2: `AudioDeviceManagerWindow (manager, options, showMidiSection)`)
- Upstream? yes
- YUP commit: d138723b
- What happens / what we need: `AudioDeviceManagerWindow` shows MIDI inputs (and an output) for the AudioDeviceManager's own MIDI callbacks. TubaRig opens MIDI devices itself (one callback per device, so bindings can tell devices on the same channel apart), so that section does nothing in TubaRig and may confuse users.
- Our workaround: none needed; TubaRig passes `false`.
- Suggested message: Could `AudioDeviceManagerPanel` take an option to hide its MIDI section, for apps that manage MIDI devices themselves?

## Frame callbacks (FrameAttachment) for drawing engine state
- Kind: note (no upstream request)
- Status: supported natively (in YUP since before d138723b; adopted in the v3.0.0 bump)
- Upstream? no
- YUP commit: cb65d96a (v3.0.0)
- What happens / what we need: TubaRig redrew meters, analysis and binding values from a 60 Hz `Timer` on `MainComponent`, so a repaint landed in the frame after the timer fired and the rate was fixed at 60 Hz. YUP 3 replaces `refreshDisplay` with `FrameAttachment`: a callback per frame of the window, run just before the frame collects its repaint areas; a window with no active attachment skips frames with nothing to paint.
- Our workaround: none any more. `MainComponent::drawUpdate()` runs from a `FrameAttachment` while the engine runs (or a benchmark forces redraws); otherwise the attachment is inactive and the timer calls it to check for changes. On macOS the callback runs on YUP's render thread holding the message manager lock. The timer keeps the work that isn't drawing (graph actions, MIDI, Learn, status).
- Suggested message: none needed.

## StreamingSocket::read leaves the socket non-blocking
- Kind: bug (surprising behaviour)
- Status: fixed upstream (in YUP 9397caf2: a non-blocking read no longer changes the socket's mode)
- Upstream? unsure (JUCE behaves the same way)
- YUP commit: cb65d96a (v3.0.0)
- What happens / what we need: `read (buf, n, false)` switches the socket to non-blocking mode and leaves it there (`SocketHelpers::readSocket`). A later `write()` is a plain `send()`, so a line bigger than the send buffer comes back short or -1 (EAGAIN) instead of blocking. A reply over ~200 kB to tubarig-mcp was cut off.
- Our workaround: removed in the 9397caf2 bump. `control::writeLine` still sends in small pieces, each after `waitUntilReady`, for another reason: `write()` now blocks, and a peer that stops reading must not hold the server thread for good.
- Suggested message: StreamingSocket::read with blockUntilSpecifiedAmountHasArrived = false sets O_NONBLOCK and never restores it, so write() can then return -1 on a full send buffer. Could read() restore the previous blocking state, or write() handle EAGAIN (or document it)?

## FFTProcessor stops at 65536 points
- Kind: missing feature
- Status: fixed upstream (in YUP 9397caf2: sizes up to 2^20)
- Upstream? unsure (offline analysis wants longer transforms; real-time code rarely does)
- YUP commit: cb65d96a (v3.0.0)
- What happens / what we need: `FFTProcessor::setSize` asserts `newSize <= 65536`. The mix analysis tests (PLAN_CAPTURE 12d) wanted one 2^20-point inverse FFT to synthesise exactly pink noise.
- Our workaround: removed in the 9397caf2 bump (the tests overlap-added 65536-point blocks).
- Suggested message: FFTProcessor asserts sizes above 65536. vDSP, PFFFT and Ooura handle larger powers of two; could the cap be lifted (or documented as a backend limit), for offline analysis and synthesis?

## No PNG writing without yup_graphics
- Kind: missing feature
- Status: fixed upstream (in YUP 9397caf2: `yup_image_formats`, a module without a renderer; PNG needs `yup::libpng` linked too)
- Upstream? unsure
- YUP commit: cb65d96a (v3.0.0)
- What happens / what we need: `PngImageFormatWriter` lives in `yup_graphics`, which depends on `yup_rhi`, `yup_shading`, Rive and HarfBuzz. TubaRig's engine and `tubarig-render` must stay free of the GUI stack, but the mix analysis (12d) writes PNG pictures (spectrogram, spectrum, envelopes) with axis text.
- Our workaround: the PNG encoder in `engine/analysis/mix/Plot.cpp` is gone, and so is the app's ImageIO fallback for `--snapshot`. Plot keeps its own small rasteriser and text atlas (`PlotFont.inc`): drawing still needs yup_graphics.
- Suggested message: Would a CPU-only image module (an `Image` pixel buffer plus PNG/JPEG encode and decode, no renderer) make sense, so command-line tools can write pictures without pulling in yup_graphics' GPU dependencies?

## No AIFF reader outside CoreAudio
- Kind: missing feature
- Status: open (still in YUP 9397caf2). Corrected: `AudioFormatManager` does exist (`yup_audio_formats`), and did when this was written
- Upstream? unsure
- YUP commit: cb65d96a (v3.0.0)
- What happens / what we need: `yup_audio_formats` has WAV, FLAC, MP3, Ogg, Opus and the platform formats, but no `AiffAudioFormat`. Reference recordings (12d) are often AIFF.
- Our workaround: `engine/analysis/mix/MixFiles.cpp` picks by extension: `WaveAudioFormat` for .wav, else `AppleCoreAudioFormat` (AIFF, CAF, M4A, MP3) on macOS. AIFF on other platforms isn't read.
- Suggested message: Is an AIFF reader planned?

## LoudnessFilter uses nominal K-weighting constants in float
- Kind: bug (small)
- Status: fixed upstream (in YUP 9397caf2: libebur128's prototypes, state in double)
- Upstream? unsure (a few hundredths of a dB)
- YUP commit: cb65d96a (v3.0.0)
- What happens / what we need: `yup::LoudnessFilter` designs BS.1770's K-weighting from rounded prototypes (shelf at 1681 Hz, high-pass 38 Hz at Q 0.5) and filters in float. EBU Tech 3341 conformance wants the standard's analog prototypes (1681.97 Hz, +3.9998 dB, Q 0.7072; 38.135 Hz, Q 0.5003, as libebur128 uses) and double-precision state for long programmes.
- Our workaround: removed in the 9397caf2 bump (`mix::KWeighting`); the Tech 3341/3342 cases pass with `yup::LoudnessFilter`.
- Suggested message: LoudnessFilter's coefficients come from rounded constants and it runs in float; would you take libebur128's exact prototype values and a double-state option, so meters built on it pass EBU Tech 3341?

## ChildProcess has no priority, working directory or non-blocking read
- Kind: missing feature
- Status: fixed upstream (in YUP 9397caf2: `ChildProcess::Options` with priority, working directory and environment, and `readAvailableOutput`)
- Upstream? unsure
- YUP commit: cb65d96a (v3.0.0)
- What happens / what we need: the agent's render pool (PLAN_CAPTURE 12e) runs `tubarig-render` children at low priority so live audio is never starved. `yup::ChildProcess::start` takes only arguments, an environment and stream flags: no niceness (or QoS class), no working directory, and `readProcessOutput` blocks until the child writes or exits, so each child needs a thread of its own.
- Our workaround: the `/usr/bin/nice` prefix is gone (`Priority::low`, also +10). The pool keeps a thread per slot that blocks on the output: simple, and nothing is gained by polling.
- Suggested message: Could `ChildProcess::start` take options (a priority/niceness, a working directory), and could there be a non-blocking `readAvailableOutput` (or a callback), so a pool of children can be driven from one thread?

## File::findChildFiles asserts when recursive with its default FollowSymlinks
- Kind: bug (API trap)
- Status: fixed upstream (in YUP 9397caf2: the default is `FollowSymlinks::noCycles`)
- Upstream? unsure (JUCE behaves the same)
- YUP commit: cb65d96a (v3.0.0)
- What happens / what we need: `findChildFiles (type, true)` defaults `followSymlinks` to `FollowSymlinks::yes`, and `RangedDirectoryIterator`'s constructor then asserts ("Following symbolic links can lead to deadlocks"). So the shortest recursive call always asserts in Debug. (Seen in 12e's render WAV cap and take sizes.)
- Our workaround: removed in the 9397caf2 bump. Studio's cap on render WAVs still passes `no` on purpose: it deletes what it finds.
- Suggested message: A recursive `findChildFiles` with its default arguments asserts. Could the default be `noCycles` when recursive (or the assertion dropped for that case)?

## Every window hovers the global pointer, even behind another window
- Kind: bug
- Status: fixed upstream (in YUP 9397caf2: the poll hovers only in the window that has SDL's mouse focus)
- Upstream? yes
- YUP commit: cb65d96a00b05d6e32658f72929b97a23a543024
- What happens / what we need: on desktop, `SDLComponentNative::timerCallback()` polls `SDL_GetGlobalMouseState`, converts it to its own window's coordinates and calls `handleMouseMoveOrDrag` whenever it changed, without checking that its window is the one under the pointer. With two app windows overlapping, the one behind also hovers whatever lies under the pointer in its own content and calls `Desktop::setMouseCursor` (global) on each move, so the cursor flips between the front window's (a button's hand) and the back window's (an arrow) many times a second.
- Our workaround: removed in the 9397caf2 bump (`app/ui/PointerWindow` and the filter's `mouseMove` branch).
- Suggested message: Each SDL window's timer polls the global mouse position and dispatches hover moves to its own components even when another app window is in front at that point, so two overlapping windows fight over the (global) cursor: it flickers between a button's hand in the front window and an arrow from the window behind. Could the poll skip windows that aren't frontmost at the pointer (e.g. `[NSWindow windowNumberAtPoint:belowWindowWithWindowNumber:]` on macOS, `WindowFromPoint` on Windows)?

## ALSA device: normal priority, hidden xruns, dead after an unplug
- Kind: bug
- Status: open; still in YUP 9397caf2
- Upstream? yes
- YUP commit: cb65d96a00b05d6e32658f72929b97a23a543024
- What happens / what we need: in `native/yup_ALSA_linux.cpp` (read, not all of it reproduced; Raspberry Pi 5, class-compliant USB interface): (1) `ALSAThread::open` calls `startThread (Priority::high)`, which is `SCHED_OTHER` on Linux, so any busy process delays the callback; `startRealtimeThread` isn't used. (2) The stop threshold is the ring's boundary and silence is filled in, so an underrun never returns `-EPIPE` and `getXRunCount()` stays 0. (3) Always 4 periods, so the output is buffered three blocks deep, with no way to ask for 2. (4) When the interface is unplugged, `run()` breaks on "Read failure" without `audioDeviceError` / `audioDeviceStopped`, and nothing tells the device manager. (5) The period size granted isn't checked against the one asked for.
- Our workaround: `player/AlsaDuplex` opens ALSA itself (`SCHED_FIFO`, linked streams, exact period and buffer sizes, xruns counted, a lost interface reported). The headless player doesn't use `AudioDeviceManager`.
- Suggested message: On Linux the ALSA thread runs at SCHED_OTHER; could it use `startRealtimeThread` (falling back when not permitted)? Also, with stop_threshold = boundary the xrun counter can't move, the 4 periods are fixed, and unplugging a USB interface ends the thread without telling the callback or the device manager. We wrote our own small duplex loop and are happy to share it.

## No serial port class
- Kind: missing feature
- Status: open; still in YUP 9397caf2
- Upstream? unsure
- YUP commit: cb65d96a00b05d6e32658f72929b97a23a543024
- What happens / what we need: TubaRig sends frames to a Teensy (an LED bell) over USB serial, about 260 a second, from a thread that must never block. YUP (like JUCE) has no serial port: no listing of ports with their USB vendor, product and serial numbers, no non-blocking write, no notice of an unplug.
- Our workaround: `engine/visuals/BellPort.cpp`: POSIX `open`/`write` with `O_NONBLOCK`, `termios`, and IOKit (macOS) or `/sys/class/tty` (Linux) to find the Teensy.
- Suggested message: Would a small SerialPort class fit in yup_core or a module of its own (list ports with their USB identity, open, non-blocking read and write, an error when unplugged)? Lighting and controller projects often need one.

## FileChooser::browseForDirectory can't make a new folder (macOS)
- Kind: missing feature
- Status: open; still in YUP 9397caf2
- Upstream? yes (one line)
- YUP commit: cb65d96a00b05d6e32658f72929b97a23a543024
- What happens / what we need: `yup_FileChooser_mac.mm` sets `setCanCreateDirectories:YES` on the save panel only, so the panel for choosing a directory has no New Folder button. Choosing a folder for recordings is a usual moment to make one.
- Our workaround: none; make the folder in Finder first (Takes window, Change folder...).
- Suggested message: Could `browseForDirectory` call `[panel setCanCreateDirectories:YES]` on macOS, as the save panel does, so people can make a new folder there?

## KeyPress::getTextCharacter() holds SDL's scancode, not a character
- Kind: bug
- Status: open; still in YUP 9397caf2
- Upstream? yes
- YUP commit: cb65d96a00b05d6e32658f72929b97a23a543024
- What happens / what we need: `toKeyPress` in `native/yup_WindowingUtilities_sdl.cpp` passes `static_cast<char32_t> (scancode)` as the KeyPress's text character, so `getTextCharacter()` for the T key is 23 (SDL_SCANCODE_T), not 't'. Our single-letter shortcuts (T, C) compared it with letters and never fired.
- Our workaround: `MainComponent::characterOf` (`app/Main.cpp`) reads `getKey()`, which is the upper-case letter or the digit.
- Suggested message: In the SDL windowing code, `toKeyPress` fills KeyPress's text character with the scancode, so `getTextCharacter()` never returns the typed character. Could it use the keycode (with shift applied), or 0 when there is no character?

## yup_yui_tool verify doesn't compile a drawing no component uses
- Kind: bug (or missing option)
- Status: open (found in the Biomes Step 1 YUI spike, `build/biome-evidence/step1-opus-yui.md`); still in YUP 9397caf2
- Upstream? yes
- YUP commit: cb65d96a00b05d6e32658f72929b97a23a543024
- What happens / what we need: `verify` (and `lint --strict`, and `yup_add_yui_resources (... VERIFY)`) on a file that only declares `drawing PatchFace { ... }` passes with an unknown symbol (`numInptus`) or an unknown method (`palette.rim.noSuchMethod ()`) inside it: only syntax errors are reported. The same file imported by a document whose components use the drawing reports both errors at the right line. Apps that paint a drawing from C++ (`DrawingStyle::create` on their own component) never have such a document, so VERIFY can't protect them.
- Our workaround: `app/ui/yui/face_sheet.yui` uses the drawing on a few `Component`s and is listed in the same `yup_add_yui_resources` call, so verify compiles it.
- Suggested message: `yup_yui_tool verify` only compiles drawings some component in the document uses, so a declarations-only file with a broken drawing verifies clean. Could verify compile every declared drawing (on a plain Component, as `render --drawing X --as Component` does)?

## yup_yui_tool render --drawing exits 0 when the drawing fails to compile
- Kind: bug
- Status: open (Biomes Step 1 YUI spike); still in YUP 9397caf2
- Upstream? yes
- YUP commit: cb65d96a00b05d6e32658f72929b97a23a543024
- What happens / what we need: `yup_yui_tool render broken.yui --drawing PatchFace --as Component --output x.png` prints `error: Component.drawing: ... Unknown symbol 'numInptus'` but writes an (empty) image and exits 0, so a script can't tell a preview failed.
- Our workaround: render the sheet document instead (its load errors do fail), or grep the tool's stderr.
- Suggested message: When `render --drawing --as` can't compile the drawing, could it exit 1 like a document that doesn't load?

## A misspelled custom palette colour is silently transparent
- Kind: missing feature
- Status: open (Biomes Step 1 YUI spike); still in YUP 9397caf2
- Upstream? unsure
- YUP commit: cb65d96a00b05d6e32658f72929b97a23a543024
- What happens / what we need: `palette.sockit` (for `socket`) compiles and paints transparent; neither verify nor `lint --strict` warns, even when every palette the document declares has `socket` and none has `sockit`. With custom colours carrying app semantics (mod, error, focus), a typo makes a state invisible.
- Our workaround: none; checked by eye in the rendered sheets.
- Suggested message: Could lint warn on `palette.<name>` when no palette of the document (or none registered by the host) declares that custom colour?

## Stamping one DrawingStyle on many rectangles thrashes its filter rasters
- Kind: missing feature
- Status: open (Biomes Step 1 YUI spike; measured); still in YUP 9397caf2
- Upstream? yes
- YUP commit: cb65d96a00b05d6e32658f72929b97a23a543024
- What happens / what we need: a canvas that paints many objects in one `paint()` (no child per object, as AudioGraphComponent and TubaRig's Canvas do) can reuse one proxy Component and its DrawingStyle per object. `DrawingStyle::paint` ends with `filterSources[i].trim (paintSerial)`, so each object's filtered layer replaces the previous one's raster: 14 858 rasters redrawn in 5 s for 50 boxes (one per box per frame), 15.1 ms mean paint against 6.2 ms with one proxy per box. One proxy + style per object keeps one raster each, but costs a Component and its property storage per object, and a continuous zoom still re-evaluates everything every frame.
- Our workaround: one proxy per box, or rendering faces once into `GpuCanvas` textures keyed by size/state/zoom (the spike's `cached` mode).
- Suggested message: Would you consider a way to paint a drawing for many instances from one style (keyed evaluation state / rasters, e.g. `paint (g, theme, component, instanceKey)`), or a documented helper that caches a drawing's picture per size and property set?

## Path::quadTo takes the end point first, cubicTo the control points first
- Kind: bug (API inconsistency, also in YUI `path ().quadTo`)
- Status: open (Biomes Step 3B); still in YUP 9397caf2
- Upstream? yes
- YUP commit: cb65d96a00b05d6e32658f72929b97a23a543024
- What happens / what we need: `Path::quadTo (x, y, x1, y1)` ends at (x, y) with control (x1, y1) (yup_Path.cpp), while `cubicTo (x, y, x1, y1, x2, y2)` takes both controls first and ends at (x2, y2), as SVG and JUCE do for both. The YUI path builder inherits this, so `quadTo (control, end)` written as in SVG draws a different curve without any warning (night_garden.yui's buds were drawn that way at first).
- Our workaround: night_garden.yui writes quadTo end-first, with a comment.
- Suggested message: Could `quadTo` take the control point first (like `cubicTo`, SVG's Q and JUCE's `quadraticTo`), or at least name/document the order clearly?

## Additive blending adds no coverage on a transparent layer
- Kind: missing feature
- Status: open (Biomes Step 7, living biomes); still in YUP 9397caf2
- Upstream? unsure
- YUP commit: cb65d96a00b05d6e32658f72929b97a23a543024
- What happens / what we need: crossfading two translucent pictures exactly means adding them premultiplied, `(1 - F) A + F B`, in a transparent layer. `BlendMode::Additive` adds no coverage to a transparent target, so the sum can't be built that way and a two-LOD crossfade can't be exact.
- Our workaround: `LivingBiome::paintBox` draws the two bodies source-over, the older at `(1 - F) / (1 - F a)` under the newer at `F`, which keeps a coat of coverage `a` from thinning; colours are only approximately mixed.
- Suggested message: Could there be a "plus lighter" blend that adds premultiplied RGBA, alpha included, so two layers can be crossfaded exactly inside a transparent target?

## The macOS save dialog ignores a starting file that doesn't exist yet
- Kind: bug
- Status: fixed upstream (in YUP 9397caf2)
- Upstream? yes
- YUP commit: cb65d96a00b05d6e32658f72929b97a23a543024
- What happens / what we need: `FileChooser::showPlatformDialog` (yup_gui_dialogs, macOS) sets the panel's folder and name only `if (startingFile.exists())`. For a save the starting file is usually new, so the dialog opens in the last used folder with "Untitled" as its name.
- Our workaround: none needed; "Save to file..." suggests the name ("Untitled" if there is none).
- Suggested message: On macOS, `FileChooser` in save mode drops the suggested folder and file name when the starting file doesn't exist yet, which is the normal case for a save. Could it use the parent folder and the file name whenever the parent exists?

## The VST3 scan leaves the vendor empty when only the factory names it
- Kind: bug
- Status: patched (`patches/yup/0001-vst3-scan-factory-vendor.patch`); still needed at YUP 9397caf2
- Upstream? yes
- YUP commit: cb65d96a00b05d6e32658f72929b97a23a543024
- What happens / what we need: `scanVST3` without a moduleinfo.json (yup_AudioPluginInstance_VST3.cpp) takes the vendor from `PClassInfo2::vendor` only, which many plugins leave empty (all of Arturia's and FabFilter's here), as the SDK allows: the factory's vendor applies then. The moduleinfo.json path already falls back.
- Our workaround: the patch reads `getFactoryInfo` and falls back to its vendor.
- Suggested message: Scanning a VST3 without a moduleinfo.json gives an empty vendor when the plugin only names it in PFactoryInfo. Could it fall back to the factory's vendor, as the moduleinfo.json path does?

## A VST3 editor attached before its window is shown can stay blank
- Kind: bug (or documentation)
- Status: open; still in YUP 9397caf2
- Upstream? unsure
- YUP commit: cb65d96a00b05d6e32658f72929b97a23a543024
- What happens / what we need: docs/audio/plugin-hosting.md and the audiograph example call `editor->attachedToNative()` in the window's constructor, before `setVisible (true)`. FabFilter Pro-Q 3 (VST3, macOS 15) then never draws: its window stays empty. Others (The Drop) don't mind.
- Our workaround: `PluginManager::Window::open()` shows the window first, then adds and attaches the editor.
- Suggested message: On macOS, FabFilter Pro-Q 3's VST3 editor stays blank when attached to a window that isn't shown yet, which is what the hosting docs' example does. Attaching after `setVisible (true)` works; could the docs and the audiograph example do that?

## The Audio Unit host ignores parameter changes given to processBlock
- Kind: bug
- Status: patched (`patches/yup/0002-au-parameter-automation.patch`); still needed at YUP 9397caf2
- Upstream? yes
- YUP commit: cb65d96a00b05d6e32658f72929b97a23a543024
- What happens / what we need: `AUInstance::processBlock` (yup_AudioPluginInstance_AU.mm) never reads `context.params`; the VST3 host does. The other way to move a parameter, setting its value with notification, ends in `AUParameterSet`, which takes locks: not for the audio thread.
- Our workaround: the patch calls `AudioUnitSetParameter` for each change before rendering, and tells the unit's window from a 30 Hz timer (`AUParameterListenerNotify`).
- Suggested message: Parameter changes in `AudioProcessContext::params` reach a VST3 plugin but not an Audio Unit, whose `processBlock` ignores them. Could it apply them with `AudioUnitSetParameter` before rendering, and notify the view's listeners from the message thread?

## The Audio Unit host has no sidechain
- Kind: missing feature
- Status: patched (`patches/yup/0003-au-sidechain.patch`); still needed at YUP 9397caf2
- Upstream? yes
- YUP commit: cb65d96a00b05d6e32658f72929b97a23a543024
- What happens / what we need: `AUInstance` makes one audio input bus and gives only input element 0 a format and a render callback, so an effect with a second input element (Eventide UltraChannel, soothe2) never hears a sidechain. The VST3 host takes it from `AudioProcessContext::inputs`.
- Our workaround: the patch adds an auxiliary bus for element 1 of an effect, gives it the element's own channel count and the same callback, and feeds it from `context.inputs[1]`.
- Suggested message: The Audio Unit host only connects input element 0, so sidechains can't be used, while the VST3 host maps every bus. Could it add a bus for each input element and read them from `AudioProcessContext::inputs`?

## YDSP: a compiled graph doesn't tell its streams' names or its metadata
- Kind: missing feature
- Status: open; worked around
- Upstream? unsure
- YUP commit: 9397caf2
- What happens / what we need: `YdspAudioGraph` gives the number and type of its input streams but not their names, and `declare name` / `description` aren't on the graph either, though `docs/audio/ydsp/language.md` §1.1 says they are surfaced through the compiler result. A host that feeds a sidechain or a pitch by name needs the first, one that lists patches the second.
- Our workaround: names from `YdspCompileOptions::onGraphAnalyzed` (`scripting/YdspHost.cpp`), the metadata by a small scan of the source (`scripts::declared`).
- Suggested message: Could `YdspAudioGraph` offer `getInputStreamName (int)` / `getOutputStreamName (int)` and the `declare` metadata, as it does for parameters?
