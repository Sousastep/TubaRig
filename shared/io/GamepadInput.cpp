// SPDX-License-Identifier: GPL-2.0-or-later
#include "GamepadInput.h"

#include <algorithm>
#include <chrono>
#include <cmath>

namespace tubarig
{

namespace
{
float normaliseAxis (int axis, Sint16 raw) noexcept
{
    const auto a = static_cast<SDL_GamepadAxis> (axis);

    if (a == SDL_GAMEPAD_AXIS_LEFT_TRIGGER || a == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER)
        return std::clamp (static_cast<float> (raw) / 32767.0f, 0.0f, 1.0f);

    float v = std::clamp (static_cast<float> (raw) / 32767.0f, -1.0f, 1.0f);

    if (a == SDL_GAMEPAD_AXIS_LEFTY || a == SDL_GAMEPAD_AXIS_RIGHTY)
        v = -v;  // up is positive in TubaRig

    return v;
}
} // namespace

GamepadInput::GamepadInput (GamepadQueue& queue, RumbleQueue& rumble)
    : audioQueue (queue)
    , rumbleQueue (rumble)
{
    pendingDeviceEvents.reserve (16);
    thread = std::thread ([this] { run(); });
}

GamepadInput::~GamepadInput()
{
    stopRequested.store (true);
    if (thread.joinable())
        thread.join();
}

void GamepadInput::run()
{
    // Keep reading controllers while another app has focus (e.g. a DAW in front),
    // and keep the main-thread pump away from joysticks: this thread owns them.
    SDL_SetHint (SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    SDL_SetHint (SDL_HINT_AUTO_UPDATE_JOYSTICKS, "0");

    if (! SDL_InitSubSystem (SDL_INIT_GAMEPAD))
    {
        yup::Logger::outputDebugString ("TubaRig: SDL_INIT_GAMEPAD failed: " + yup::String (SDL_GetError()));
        return;
    }

    SDL_AddEventWatch (eventWatch, this);

    // Gamepads already connected
    int count = 0;
    if (auto* ids = SDL_GetGamepads (&count))
    {
        for (int i = 0; i < count; ++i)
            openGamepad (ids[i], SDL_GetTicksNS());
        SDL_free (ids);
    }

    while (! stopRequested.load (std::memory_order_relaxed))
    {
        SDL_UpdateGamepads();  // fires eventWatch on this thread

        // Hot-plug outside the watch: SDL holds its event lock during watches
        for (const auto& e : pendingDeviceEvents)
        {
            if (e.type == SDL_EVENT_GAMEPAD_ADDED)
                openGamepad (e.gdevice.which, e.gdevice.timestamp);
            else
                closeGamepad (e.gdevice.which, e.gdevice.timestamp);
        }
        pendingDeviceEvents.clear();

        for (RumbleRequest r; rumbleQueue.pop (r);)
            playRumble (r);
        for (RumbleRequest r; ownRumbles.pop (r);)
            playRumble (r);

        // 1 kHz while a gamepad is open (its reports come every 8 ms); with none, hot-plug
        // only needs a look every 10 ms, so the thread mostly sleeps
        std::this_thread::sleep_for (std::chrono::microseconds (open.empty() ? 10000 : 1000));
    }

    SDL_RemoveEventWatch (eventWatch, this);

    for (auto* pad : open)
        SDL_CloseGamepad (pad);
    open.clear();

    SDL_QuitSubSystem (SDL_INIT_GAMEPAD);
}

bool SDLCALL GamepadInput::eventWatch (void* userdata, SDL_Event* event)
{
    switch (event->type)
    {
        case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        case SDL_EVENT_GAMEPAD_BUTTON_UP:
        case SDL_EVENT_GAMEPAD_ADDED:
        case SDL_EVENT_GAMEPAD_REMOVED:
            static_cast<GamepadInput*> (userdata)->onSdlEvent (*event);
            break;
        default:
            break;  // window events etc. arrive here from the main thread; ignore
    }
    return true;
}

void GamepadInput::onSdlEvent (const SDL_Event& event)
{
    const auto active = activeId.load (std::memory_order_relaxed);

    switch (event.type)
    {
        case SDL_EVENT_GAMEPAD_ADDED:
        case SDL_EVENT_GAMEPAD_REMOVED:
            pendingDeviceEvents.push_back (event);
            return;

        case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        {
            if (event.gaxis.which != active || ! hasReported (event.gaxis.axis, event.gaxis.value))
                return;

            GamepadEvent e;
            e.kind = GamepadEvent::Kind::axis;
            e.deviceId = event.gaxis.which;
            e.timestampNs = event.gaxis.timestamp;
            e.index = static_cast<std::uint8_t> (event.gaxis.axis);
            e.value = normaliseAxis (event.gaxis.axis, event.gaxis.value);
            deliver (e);
            return;
        }

        case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        case SDL_EVENT_GAMEPAD_BUTTON_UP:
        {
            if (event.gbutton.which != active)
                return;

            GamepadEvent e;
            e.kind = event.gbutton.down ? GamepadEvent::Kind::buttonDown : GamepadEvent::Kind::buttonUp;
            e.deviceId = event.gbutton.which;
            e.timestampNs = event.gbutton.timestamp;
            e.index = event.gbutton.button;
            e.value = event.gbutton.down ? 1.0f : 0.0f;
            deliver (e);
            return;
        }

        default:
            return;
    }
}

void GamepadInput::openGamepad (SDL_JoystickID id, std::uint64_t timestampNs)
{
    const bool alreadyOpen = std::any_of (open.begin(), open.end(),
                                          [id] (SDL_Gamepad* p) { return SDL_GetGamepadID (p) == id; });
    if (alreadyOpen)
        return;

    if (auto* pad = SDL_OpenGamepad (id))
    {
        open.push_back (pad);

        if (activeId.load() == 0)
            activate (id, timestampNs);
    }
}

void GamepadInput::closeGamepad (SDL_JoystickID id, std::uint64_t timestampNs)
{
    const auto it = std::find_if (open.begin(), open.end(),
                                  [id] (SDL_Gamepad* p) { return SDL_GetGamepadID (p) == id; });
    if (it != open.end())
    {
        SDL_CloseGamepad (*it);
        open.erase (it);
    }

    if (id != activeId.load())
        return;

    GamepadEvent e;
    e.kind = GamepadEvent::Kind::removed;
    e.deviceId = id;
    e.timestampNs = timestampNs;
    activeButtons.store (0u, std::memory_order_release);
    deliver (e);
    activeId.store (0);

    if (! open.empty())
        activate (SDL_GetGamepadID (open.front()), timestampNs);
}

void GamepadInput::activate (SDL_JoystickID id, std::uint64_t timestampNs)
{
    auto* pad = SDL_GetGamepadFromID (id);
    std::uint32_t buttonsMask = 0;
    if (pad != nullptr)
    {
        const int limit = std::min (ControllerState::numButtons, static_cast<int> (SDL_GAMEPAD_BUTTON_COUNT));
        for (int b = 0; b < limit; ++b)
            if (SDL_GamepadHasButton (pad, static_cast<SDL_GamepadButton> (b)))
                buttonsMask |= 1u << static_cast<unsigned> (b);
    }

    activeButtons.store (buttonsMask, std::memory_order_release);
    activeId.store (id);

    GamepadEvent added;
    added.kind = GamepadEvent::Kind::added;
    added.deviceId = id;
    added.timestampNs = timestampNs;
    deliver (added);

    // Snapshot the current state, so a gamepad taking over mid-performance starts correct
    if (pad == nullptr)
        return;

    stickSeen = {};
    for (int a = 0; a < SDL_GAMEPAD_AXIS_COUNT; ++a)
    {
        const auto raw = SDL_GetGamepadAxis (pad, static_cast<SDL_GamepadAxis> (a));
        if (! hasReported (a, raw))
            continue;
        GamepadEvent e;
        e.kind = GamepadEvent::Kind::axis;
        e.deviceId = id;
        e.timestampNs = timestampNs;
        e.index = static_cast<std::uint8_t> (a);
        e.value = normaliseAxis (a, raw);
        deliver (e);
    }

    for (int b = 0; b < ControllerState::numButtons; ++b)
    {
        if (! SDL_GetGamepadButton (pad, static_cast<SDL_GamepadButton> (b)))
            continue;

        GamepadEvent e;
        e.kind = GamepadEvent::Kind::buttonDown;
        e.deviceId = id;
        e.timestampNs = timestampNs;
        e.index = static_cast<std::uint8_t> (b);
        e.value = 1.0f;
        deliver (e);
    }
}

bool GamepadInput::hasReported (int axis, Sint16 raw) noexcept
{
#if YUP_LINUX
    if (axis >= 0 && axis < static_cast<int> (stickSeen.size()))
    {
        auto& seen = stickSeen[static_cast<std::size_t> (axis)];
        seen = seen || raw != SDL_JOYSTICK_AXIS_MIN;
        return seen;
    }
#else
    (void) axis;
    (void) raw;
#endif
    return true;
}

void GamepadInput::playRumble (const RumbleRequest& r)
{
    const auto strength = [] (float v) { return static_cast<Uint16> (std::lround (std::clamp (v, 0.0f, 1.0f) * 65535.0f)); };
    const auto active = activeId.load();
    for (auto* pad : open)
        if (r.allPads || SDL_GetGamepadID (pad) == active)
            SDL_RumbleGamepad (pad, strength (r.low), strength (r.high), r.durationMs);  // false = no rumble motors: ignored
}

void GamepadInput::deliver (const GamepadEvent& e)
{
    // A full queue (audio stopped, UI stalled) drops events; a reconnect resyncs state
    audioQueue.push (e);
    uiQueue.push (e);
}

int GamepadInput::pollUi()
{
    int applied = 0;
    GamepadEvent e;

    while (uiQueue.pop (e))
    {
        uiState.apply (e);
        ++applied;

        if (onEvent)
            onEvent (e);

        if ((e.kind == GamepadEvent::Kind::added || e.kind == GamepadEvent::Kind::removed) && onActiveChanged)
            onActiveChanged();
    }

    return applied;
}

yup::String GamepadInput::getActiveName() const
{
    if (! uiState.connected)
        return {};

    if (const char* name = SDL_GetGamepadNameForID (uiState.deviceId))
        return yup::String::fromUTF8 (name);

    return "Gamepad";
}

} // namespace tubarig
