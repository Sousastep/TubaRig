// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace tubarig::player
{

struct AlsaSettings
{
    std::string device;  // part of the card's name or id ("AMS-24"); "" = the first card with inputs and outputs
    int rate = 48000, block = 128;
    int periods = 2;     // of output buffered: more survives longer interruptions, each adds a block of latency
};

/** An audio interface, input and output together, straight on ALSA (PLAN_PI 13c).

    Not YUP's ALSA device: that one runs at normal priority, buffers four blocks, never reports an
    xrun (its stop threshold hides them) and stays dead after an unplug (YUP_UPSTREAM.md). This one
    has a SCHED_FIFO thread, linked streams, counts and recovers from xruns, and says when the
    interface has gone, so the player can open it again.

    open() and close() on the main thread; `process` on the audio thread, with every hardware
    channel (none is null). */
class AlsaDuplex
{
public:
    using Process = std::function<void (const float* const* ins, int numIns, float* const* outs, int numOuts, int n)>;

    explicit AlsaDuplex (Process process);
    ~AlsaDuplex();

    /** "" = running. `prepare` is called once the interface accepted the settings, before the first block. */
    std::string open (const AlsaSettings& settings, const std::function<void()>& prepare);
    void close();

    /** False once the interface has gone (close() it, then open() again) or before open(). */
    bool isRunning() const noexcept { return thread.joinable() && ! lost.load (std::memory_order_acquire); }
    /** Why it stopped ("" if it didn't). After isRunning() turned false. */
    std::string getLostReason() const;

    const std::string& getName() const noexcept { return name; }
    int getNumInputs() const noexcept { return numIns; }
    int getNumOutputs() const noexcept { return numOuts; }
    bool hasRealtimePriority() const noexcept { return realtime.load(); }

    // ==== Since the start (any thread)
    std::atomic<std::uint64_t> blocks { 0 };
    std::atomic<std::uint32_t> xruns { 0 };
    /** Time spent in a block (reading done to output written), as a share of its length. */
    struct Load
    {
        double average = 0.0, worst = 0.0;
    };
    /** Since the last call. Main thread. */
    Load takeLoad();

    /** The cards with their inputs and outputs, one line each. */
    static std::string listCards();

private:
    struct Stream;
    void run();
    int restart();  // both streams from silence; 0 or an ALSA error

    Process process;
    AlsaSettings settings;
    std::string name;
    int numIns = 0, numOuts = 0;
    std::unique_ptr<Stream> in, out;
    std::vector<std::vector<float>> inBuffers, outBuffers;
    std::vector<const float*> inPointers;
    std::vector<float*> outPointers;
    std::thread thread;
    std::atomic<bool> stop { false }, lost { false }, realtime { false };
    std::atomic<int> lostError { 0 };
    std::atomic<std::uint64_t> loadNs { 0 }, loadBlocks { 0 }, worstNs { 0 };
};

} // namespace tubarig::player
