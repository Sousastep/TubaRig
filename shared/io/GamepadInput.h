// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/io/ControllerState.h"
#include "engine/io/Rumble.h"
#include "engine/io/SpscQueue.h"

#include <yup_core/yup_core.h>

#include <SDL3/SDL.h>

#include <array>
#include <atomic>
#include <functional>
#include <thread>
#include <vector>

namespace tubarig
{

using GamepadQueue = SpscQueue<GamepadEvent, 4096>;

/** SDL3 gamepad input on a dedicated poll thread (PLAN.md §3 fallback).

    YUP pumps SDL at the message loop's pace (about 60 Hz on macOS), too slow for smooth
    sticks, so, as YUP's docs recommend, a poll thread owns every SDL gamepad call: it initialises SDL_INIT_GAMEPAD, calls
    SDL_UpdateGamepads() about every millisecond (SDL_HINT_AUTO_UPDATE_JOYSTICKS is
    off, so the main pump never touches joysticks) and handles hot-plug. An event
    watch on that thread turns SDL events from the active gamepad into GamepadEvents
    with SDL timestamps and pushes them into two SPSC queues: one drained by the audio
    thread every block, one drained by the UI (pollUi(), main thread).

    Hot-plug: the first gamepad becomes active; when it disconnects, the next open one
    takes over, starting with a snapshot of its current state.

    Rumble (PLAN_APPENDIX §A12): the poll thread also drains `rumbleQueue` (filled by the
    Rumble binding block on the audio thread) and plays each request with SDL_RumbleGamepad,
    on the active gamepad or on every open one. */
class GamepadInput
{
public:
    GamepadInput (GamepadQueue& audioQueue, RumbleQueue& rumbleQueue);
    ~GamepadInput();

    /** Main thread: applies pending events to getState(). Returns the number applied. */
    int pollUi();

    /** Main thread: rumbles the active gamepad (the headless player's "ready"). */
    void rumble (const RumbleRequest& r) { ownRumbles.push (r); }

    /** Main thread only. */
    const ControllerState& getState() const noexcept { return uiState; }
    yup::String getActiveName() const;
    /** Main thread: bitmask of GamepadButtons the active controller reports via SDL_GamepadHasButton. */
    std::uint32_t getActiveButtons() const noexcept { return uiState.connected ? activeButtons.load (std::memory_order_acquire) : 0u; }

    /** Main thread: called from pollUi() for every event, in order. */
    std::function<void (const GamepadEvent&)> onEvent;

    /** Main thread: called from pollUi() when the active gamepad changes or is lost. */
    std::function<void()> onActiveChanged;

private:
    void run();
    static bool SDLCALL eventWatch (void* userdata, SDL_Event* event);
    void onSdlEvent (const SDL_Event& event);  // poll thread
    void openGamepad (SDL_JoystickID id, std::uint64_t timestampNs);
    void closeGamepad (SDL_JoystickID id, std::uint64_t timestampNs);
    void activate (SDL_JoystickID id, std::uint64_t timestampNs);
    /** False while a stick axis is where Linux puts it before a Bluetooth gamepad's first report:
        exactly the minimum (full left / up), though the stick is at rest. Poll thread. */
    bool hasReported (int axis, Sint16 raw) noexcept;
    void deliver (const GamepadEvent& e);
    void playRumble (const RumbleRequest& r);  // poll thread

    GamepadQueue& audioQueue;
    RumbleQueue& rumbleQueue;  // consumer: the poll thread
    RumbleQueue ownRumbles;    // main thread -> the poll thread
    GamepadQueue uiQueue;
    ControllerState uiState;  // main thread

    // poll thread
    std::vector<SDL_Gamepad*> open;
    std::vector<SDL_Event> pendingDeviceEvents;
    std::array<bool, 4> stickSeen {};  // of the active gamepad: hasReported
    std::atomic<SDL_JoystickID> activeId { 0 };
    std::atomic<std::uint32_t> activeButtons { 0 };

    std::atomic<bool> stopRequested { false };
    std::thread thread;
};

} // namespace tubarig
