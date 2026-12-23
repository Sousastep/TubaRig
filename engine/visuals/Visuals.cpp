// SPDX-License-Identifier: GPL-2.0-or-later
#include "Visuals.h"

#include "engine/bindings/BindingModel.h"
#include "engine/graph/Engine.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <utility>

#if defined(__APPLE__)
#include <pthread.h>
#include <pthread/qos.h>
#elif defined(__linux__)
#include <pthread.h>
#endif

namespace tubarig
{

void VisualPace::arrived (const VisualSnapshot& newest, double now)
{
    const double newRate = newest.sampleRate > 0.0 ? newest.sampleRate : 48000.0;
    // What just arrived is played over the callback to come
    const double here = static_cast<double> (newest.sample) - newest.callback - newest.ahead - now * newRate;
    if (! anchored || newRate != rate || std::abs (here - offset) > 0.1 * newRate)
        offset = here;
    else
        offset += 0.05 * (here - offset);  // evens out when callbacks come
    rate = newRate;
    anchored = true;
}

Visuals::Visuals (Engine& e, std::unique_ptr<BellPort> bellPort)
    : engine (e)
    , port (std::move (bellPort))
    , thread ([this] { run(); })
{
}

Visuals::~Visuals()
{
    {
        const std::lock_guard<std::mutex> guard (lock);
        quit = true;
    }
    wake.notify_all();
    thread.join();
    engine.stopVisuals();
}

std::string Visuals::setModel (const VisualModel& model)
{
    const auto description = BindingDescription::fromModel (model);
    visuals::Compiled compiled;
    {
        const std::lock_guard<std::mutex> guard (lock);
        compiled = visuals::compile (description, model.getSeed(), state);
    }
    if (! compiled.error.empty())
        return compiled.error;
    if (compiled.program != nullptr)
        compiled.program->layout = engine.setVisualSources (compiled.program->sources);  // may wait for a compile: outside the lock
    else
        engine.stopVisuals();
    {
        const std::lock_guard<std::mutex> guard (lock);
        next = std::move (compiled.program);
        hasNext = true;
    }
    wake.notify_all();
    return {};
}

void Visuals::press (const std::string& blockId)
{
    const std::lock_guard<std::mutex> guard (lock);
    presses.push_back (blockId);
}

BellFrame Visuals::getLastFrame (std::uint64_t* count) const
{
    const std::lock_guard<std::mutex> guard (shownLock);
    if (count != nullptr)
        *count = frames;
    return shown;
}

std::map<std::string, std::vector<Signal>> Visuals::getValues() const
{
    const std::lock_guard<std::mutex> guard (programLock);
    if (running == nullptr)
        return {};
    return running->blocks->getValues();
}

std::map<std::string, std::vector<std::uint32_t>> Visuals::getEdges() const
{
    const std::lock_guard<std::mutex> guard (programLock);
    if (running == nullptr)
        return {};
    return running->blocks->getEdges();
}

double Visuals::secondsNow() const
{
    return std::chrono::duration<double> (std::chrono::steady_clock::now().time_since_epoch()).count();
}

void Visuals::run()
{
#if defined(__APPLE__)
    pthread_setname_np ("TubaRig visuals");
    pthread_set_qos_class_self_np (QOS_CLASS_USER_INITIATED, 0);  // far below the audio thread
#elif defined(__linux__)
    pthread_setname_np (pthread_self(), "visuals");  // no real-time priority, as the audio thread has
#endif
    constexpr double frameSeconds = 1.0 / VisualPlayer::framesPerSecond;
    constexpr double stalled = 0.25;  // no snapshots for this long: the audio has stopped

    VisualPlayer player;
    VisualPace pace;
    double lastArrival = -1.0e9, nextAlone = 0.0;
    player.rebuild = [this] (const VisualProgram& old)
    {
        // A take or replay starts: fresh blocks. A canvas edited just now is on its way: that one
        const std::lock_guard<std::mutex> guard (lock);
        const auto& source = next != nullptr ? *next : old;
        BindingCompiler::State fresh;
        auto made = visuals::compile (source.description, source.seed, fresh);
        made.program->layout = source.layout;
        state = std::move (fresh);
        if (next != nullptr)
        {
            next.reset();
            hasNext = false;
        }
        return std::move (made.program);
    };

    const auto isReady = [&]
    {
        const std::lock_guard<std::mutex> guard (programLock);  // it may rebuild the program
        const bool ready = player.isReady();
        running = player.getProgram();
        return ready;
    };

    for (;;)
    {
        std::unique_ptr<VisualProgram> fresh;
        bool swap = false;
        std::vector<std::string> pressed;
        {
            std::unique_lock<std::mutex> guard (lock);
            if (player.getProgram() == nullptr && ! hasNext && ! quit)
                wake.wait (guard, [this] { return hasNext || quit; });
            if (quit)
                break;
            swap = std::exchange (hasNext, false);
            if (swap)
                fresh = std::move (next);
            pressed.swap (presses);
        }
        if (swap)
        {
            if (player.getProgram() == nullptr)
                for (VisualSnapshot old; engine.getVisualQueue().pop (old);)
                {
                }
            const std::lock_guard<std::mutex> guard (programLock);
            player.setProgram (std::move (fresh));
            running = player.getProgram();
        }
        if (player.getProgram() == nullptr)
        {
            if (port != nullptr)
                port->release();
            const std::lock_guard<std::mutex> guard (shownLock);
            shown = {};
            continue;
        }

        if (! engine.isPowered())
        {
            // Power off: dark, and the show stands still until it is back on
            for (VisualSnapshot old; engine.getVisualQueue().pop (old);)
            {
            }
            {
                const std::lock_guard<std::mutex> guard (shownLock);
                shown = {};
            }
            if (port != nullptr && port->getStatus().state != BellPort::State::off)
                port->release();
            std::unique_lock<std::mutex> guard (lock);
            wake.wait_for (guard, std::chrono::milliseconds (10), [this] { return hasNext || quit; });
            continue;
        }

        for (const auto& id : pressed)
            player.getProgram()->press (id);
        const double now = secondsNow();
        bool came = false;
        VisualSnapshot newest;
        while (engine.getVisualQueue().pop (newest))
        {
            player.push (newest);
            came = true;
        }
        if (came)
        {
            if (now - lastArrival > stalled)
                pace.restart();
            pace.arrived (newest, now);
            lastArrival = now;
        }

        const BellFrame* frame = nullptr;
        std::uint64_t made = 0;
        double wait = frameSeconds;
        if (now - lastArrival <= stalled)
        {
            while (isReady())
            {
                const double early = (player.getNextSample() - pace.position (now)) / player.getSampleRate();
                if (early > 0.0)
                {
                    wait = std::min (early, frameSeconds);
                    break;
                }
                frame = &player.step();
                ++made;
            }
            nextAlone = now;
        }
        else
        {
            if (now - nextAlone > stalled)
                nextAlone = now;  // it slept (a laptop's lid)
            for (; nextAlone <= now; nextAlone += frameSeconds, ++made)
                frame = &player.stepAlone();
            wait = nextAlone - now;
        }

        if (frame != nullptr)
        {
            {
                const std::lock_guard<std::mutex> guard (shownLock);
                shown = *frame;
                frames += made;
            }
            if (port != nullptr)
            {
                if (frame->on)
                    port->send (frame->bytes, player.getProgram()->usbSerial, now);
                else if (port->getStatus().state != BellPort::State::off)
                    port->release();
            }
        }
        std::unique_lock<std::mutex> guard (lock);
        wake.wait_for (guard, std::chrono::duration<double> (std::max (0.0005, wait)), [this] { return hasNext || quit; });
    }
    {
        const std::lock_guard<std::mutex> guard (programLock);
        running = nullptr;
    }
    if (port != nullptr)
        port->release();
}

} // namespace tubarig
