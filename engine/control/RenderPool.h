// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <yup_core/yup_core.h>

#include <condition_variable>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace tubarig::control
{

/** Offline renders for the agent (PLAN_CAPTURE §4, 12e): child processes (tubarig-render) at
    low priority (`nice`), at most cap() at once, so the live audio is never starved. A worker
    thread per slot starts a child (yup::ChildProcess), collects its output and exit code.
    cancelAll() kills what runs and drops what waits (the human started recording).
    Not the audio thread: any other thread. */
class RenderPool
{
public:
    /** max(1, cores / 2 - 1) (PLAN_CAPTURE §4). */
    static int defaultCap();

    /** cap: the most children at once. niceness: added to the children's (0 = as this process). */
    explicit RenderPool (int cap = defaultCap(), int niceness = 10);
    ~RenderPool();  // cancels everything and waits for the workers

    enum class State { queued, running, done, failed, cancelled };
    struct Status
    {
        State state = State::queued;
        int exitCode = -1;
        std::string output;   // stdout and stderr, at most 64 kB (the end is kept)
        double seconds = 0.0; // how long it ran
        bool finished() const noexcept { return state == State::done || state == State::failed || state == State::cancelled; }
    };

    /** Queues a command (argv[0] an absolute path). Returns its id. `finished` runs on the
        worker thread once it's done, failed (non-zero exit) or cancelled. */
    int submit (std::vector<std::string> argv, std::function<void (int id, const Status&)> finished = {});

    Status status (int id) const;
    /** Waits until all of them finished, or timeoutMs. True if they all did. */
    bool wait (const std::vector<int>& ids, int timeoutMs) const;
    /** Kills every running child and cancels every queued job. */
    void cancelAll();
    /** Refuses (cancels at once) everything submitted while paused; cancelAll() first. */
    void setPaused (bool paused);
    bool isPaused() const;

    int cap() const noexcept { return slots; }
    int running() const;
    int queued() const;
    /** The most children that ran at once since construction (tests). */
    int peakRunning() const;

private:
    struct Job
    {
        std::vector<std::string> argv;
        std::function<void (int, const Status&)> finished;
        Status status;
        std::shared_ptr<yup::ChildProcess> process;  // while running
    };
    void work();

    const int slots, nice;
    mutable std::mutex lock;
    mutable std::condition_variable changed;
    std::map<int, Job> jobs;
    std::deque<int> waiting;
    int nextId = 1, runningNow = 0, peak = 0;
    bool paused = false, quitting = false;
    std::vector<std::thread> workers;
};

} // namespace tubarig::control
