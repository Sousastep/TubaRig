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
