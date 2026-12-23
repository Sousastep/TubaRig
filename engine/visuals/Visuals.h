// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/visuals/BellPort.h"
#include "engine/visuals/VisualPlayer.h"

#include <atomic>
#include <condition_variable>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

namespace tubarig
{

class Engine;
class VisualModel;

/** Runs the Visuals canvas beside the engine (PLAN_VFX §3), on a thread of its own: it plays the
    engine's snapshots at the pace of the sound, and sends the frames to the bell. While the audio
    stands still the show goes on by its own clock; with the engine's power off the bell is dark. An empty canvas costs nothing: the thread sleeps
    and the engine makes no snapshots. */
class Visuals
{
public:
    /** port: null = no bell (tests, tools). The engine must outlive this. */
    Visuals (Engine& engine, std::unique_ptr<BellPort> port);
    ~Visuals();  // the bell goes dark

    /** Main thread. Returns the error ("" = ok); with one, what ran runs on. */
    std::string setModel (const VisualModel& model);

    BellPort::Status getBellStatus() const { return port != nullptr ? port->getStatus() : BellPort::Status {}; }
    /** Main thread: a block's button (Scenes: Draw again), at the next frame. */
    void press (const std::string& blockId);

    /** The last frame made, and how many there were (any thread). */
    BellFrame getLastFrame (std::uint64_t* count = nullptr) const;

    /** The blocks' live values and how often each went on, by block id (main thread, for the canvas). */
    std::map<std::string, std::vector<Signal>> getValues() const;
    std::map<std::string, std::vector<std::uint32_t>> getEdges() const;

private:
    void run();
    double secondsNow() const;

    Engine& engine;
    std::unique_ptr<BellPort> port;

    std::mutex lock;  // the hand-over, and the blocks' state
    std::condition_variable wake;
    std::unique_ptr<VisualProgram> next;
    bool hasNext = false, quit = false;
    std::vector<std::string> presses;
    BindingCompiler::State state;

    // Held while the running program is swapped, and while its values are read. Taken before `lock`, never after
    mutable std::mutex programLock;
    const VisualProgram* running = nullptr;

    mutable std::mutex shownLock;
    BellFrame shown;
    std::uint64_t frames = 0;

    std::thread thread;  // last: it uses all of the above
};

/** When to show what the engine sent: snapshots come in bursts, one per device callback, and are
    spread out again over the callback. Seconds in, engine samples out. */
class VisualPace
{
public:
    void arrived (const VisualSnapshot& newest, double now);
    /** The engine sample to show now. */
    double position (double now) const noexcept { return now * rate + offset; }
    void restart() noexcept { anchored = false; }

private:
    double rate = 48000.0, offset = 0.0;
    bool anchored = false;
};

} // namespace tubarig
