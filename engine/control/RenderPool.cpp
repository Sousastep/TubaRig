// SPDX-License-Identifier: GPL-2.0-or-later
#include "engine/control/RenderPool.h"

#include <algorithm>
#include <chrono>

namespace tubarig::control
{

int RenderPool::defaultCap()
{
    return std::max (1, yup::SystemStats::getNumCpus() / 2 - 1);
}

RenderPool::RenderPool (int cap, int niceness)
    : slots (std::max (1, cap))
    , nice (niceness)
{
    for (int i = 0; i < slots; ++i)
        workers.emplace_back ([this] { work(); });
}

RenderPool::~RenderPool()
{
    cancelAll();
    {
        std::lock_guard<std::mutex> g (lock);
        quitting = true;
    }
    changed.notify_all();
    for (auto& w : workers)
        w.join();
}

int RenderPool::submit (std::vector<std::string> argv, std::function<void (int, const Status&)> finished)
{
    std::unique_lock<std::mutex> g (lock);
    const int id = nextId++;
    auto& job = jobs[id];
    job.argv = std::move (argv);
    job.finished = std::move (finished);
    if (paused)
    {
        job.status.state = State::cancelled;
        job.status.output = "cancelled: recording";
        const auto done = job.finished;
        const auto status = job.status;
        g.unlock();
        if (done)
            done (id, status);
        changed.notify_all();
        return id;
    }
    waiting.push_back (id);
    g.unlock();
    changed.notify_all();
    return id;
}

RenderPool::Status RenderPool::status (int id) const
{
    std::lock_guard<std::mutex> g (lock);
    const auto it = jobs.find (id);
    if (it == jobs.end())
    {
        Status s;
        s.state = State::failed;
        s.output = "no such job";
        return s;
    }
    return it->second.status;
}

bool RenderPool::wait (const std::vector<int>& ids, int timeoutMs) const
{
    std::unique_lock<std::mutex> g (lock);
    return changed.wait_for (g, std::chrono::milliseconds (std::max (0, timeoutMs)), [&]
    {
        for (const int id : ids)
            if (const auto it = jobs.find (id); it != jobs.end() && ! it->second.status.finished())
                return false;
        return true;
    });
}

void RenderPool::cancelAll()
{
    std::vector<std::pair<int, Job*>> dropped;
    {
        std::lock_guard<std::mutex> g (lock);
        for (const int id : waiting)
        {
            auto& job = jobs[id];
            job.status.state = State::cancelled;
            job.status.output = "cancelled";
            dropped.push_back ({ id, &job });
        }
        waiting.clear();
        for (auto& [id, job] : jobs)
            if (job.status.state == State::running && job.process != nullptr)
            {
                job.status.state = State::cancelled;  // the worker sees it when the child dies
                job.process->kill();
            }
    }
    for (auto& [id, job] : dropped)
        if (job->finished)
            job->finished (id, job->status);
    changed.notify_all();
}

void RenderPool::setPaused (bool p)
{
    std::lock_guard<std::mutex> g (lock);
    paused = p;
}

bool RenderPool::isPaused() const
{
    std::lock_guard<std::mutex> g (lock);
    return paused;
}

int RenderPool::running() const
{
    std::lock_guard<std::mutex> g (lock);
    return runningNow;
}

int RenderPool::queued() const
{
    std::lock_guard<std::mutex> g (lock);
    return static_cast<int> (waiting.size());
}

int RenderPool::peakRunning() const
{
    std::lock_guard<std::mutex> g (lock);
    return peak;
}

void RenderPool::work()
{
    for (;;)
    {
        int id = 0;
        std::vector<std::string> argv;
        auto process = std::make_shared<yup::ChildProcess>();
        {
            std::unique_lock<std::mutex> g (lock);
            changed.wait (g, [&] { return quitting || ! waiting.empty(); });
            if (quitting)
                return;
            id = waiting.front();
            waiting.pop_front();
            auto& job = jobs[id];
            job.status.state = State::running;
            job.process = process;
            argv = job.argv;
            peak = std::max (peak, ++runningNow);
        }

        // Low priority: nice execs the render in place (same pid, so kill() reaches it)
        yup::StringArray args;
        if (nice != 0)
        {
            args.add ("/usr/bin/nice");
            args.add ("-n");
            args.add (yup::String (nice));
        }
        for (const auto& a : argv)
            args.add (yup::String (a));

        const auto started = std::chrono::steady_clock::now();
        std::string output;
        int exitCode = -1;
        bool startedOk = false;
        {
            // A cancel between popping and starting: don't start
            std::lock_guard<std::mutex> g (lock);
            startedOk = jobs[id].status.state == State::running && process->start (args);
        }
        if (startedOk)
        {
            char buffer[4096];
            for (;;)
            {
                const int n = process->readProcessOutput (buffer, static_cast<int> (sizeof (buffer)));
                if (n <= 0)
                    break;
                output.append (buffer, static_cast<std::size_t> (n));
                if (output.size() > (64u << 10))
                    output.erase (0, output.size() - (48u << 10));
            }
            process->waitForProcessToFinish (60000);
            exitCode = static_cast<int> (process->getExitCode());
        }
        const double took = std::chrono::duration<double> (std::chrono::steady_clock::now() - started).count();

        // The callback runs before the job reads as finished, so a waiter sees its results
        std::function<void (int, const Status&)> finished;
        Status status;
        {
            std::lock_guard<std::mutex> g (lock);
            auto& job = jobs[id];
            job.process.reset();
            status = job.status;
            status.exitCode = exitCode;
            status.seconds = took;
            status.output = output;
            if (status.state != State::cancelled)
            {
                status.state = ! startedOk ? State::failed : exitCode == 0 ? State::done : State::failed;
                if (! startedOk)
                    status.output = "couldn't start " + (argv.empty() ? std::string ("(nothing)") : argv.front());
            }
            finished = job.finished;
        }
        if (finished)
            finished (id, status);
        {
            std::lock_guard<std::mutex> g (lock);
            jobs[id].status = status;
            --runningNow;
        }
        changed.notify_all();
    }
}

} // namespace tubarig::control
