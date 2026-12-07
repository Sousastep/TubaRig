// SPDX-License-Identifier: GPL-2.0-or-later
#include "LinkBridge.h"

#if TUBARIG_ENABLE_LINK
 #include <ableton/Link.hpp>
#endif

#include <algorithm>
#include <chrono>
#include <cmath>
#include <optional>

namespace tubarig
{

void LinkBridge::Leads::note (TempoCommand::Type type) noexcept
{
    using T = TempoCommand::Type;
    switch (type)
    {
        case T::setBpm: tempo = true; break;
        case T::tap: tempo = phase = true; break;
        case T::setBeatPosition:
        case T::alignBeatOne: phase = true; break;
        case T::play:
        case T::stop:
        case T::togglePlay: transport = true; break;
        case T::setBeatsPerBar:
        case T::setSwing:
        case T::setLinkEnabled: break;
    }
}

#if TUBARIG_ENABLE_LINK

namespace
{
using Micros = std::chrono::microseconds;
using SessionState = ableton::Link::SessionState;

/** A silent re-anchor below this (2 ms of beats); a phase jump above. */
double jumpTolerance (double bpm) noexcept
{
    return bpm / 60.0 * 0.002;
}

/** The session's beat at a fractional host time (Link's times are whole microseconds). */
double beatAt (const SessionState& s, double micros, double quantum) noexcept
{
    const auto t = static_cast<std::int64_t> (std::llround (micros));
    return s.beatAtTime (Micros (t), quantum) + (micros - static_cast<double> (t)) * s.tempo() / 60.0e6;
}

double nearestBar (double beats, double quantum) noexcept
{
    return std::round (beats / quantum) * quantum;
}
} // namespace

struct LinkBridge::Impl
{
    explicit Impl (double bpm) : link (bpm) {}

    template <typename State>
    static void apply (State& s, const Intent& in)
    {
        const Micros t (in.hostMicros);
        if (in.tempo)
            s.setTempo (in.bpm, t);
        if (in.transport)
            s.setIsPlaying (in.playing, t);
        if (in.beatRequest)
            s.requestBeatAtTime (in.beat, t, in.quantum);
    }

    ableton::Link link;
    std::optional<SessionState> state;  // audio thread: this block's
    std::optional<SessionState> held;   // audio thread: the last state it changed, until committed
};

LinkBridge::LinkBridge (double initialBpm)
    : impl (std::make_unique<Impl> (std::clamp (initialBpm, minBpm, maxBpm)))
{
    impl->link.setNumPeersCallback ([this] (std::size_t peers) { numPeers.store (static_cast<int> (peers), std::memory_order_relaxed); });
    committer = std::thread ([this] { commitLoop(); });
}

LinkBridge::~LinkBridge()
{
    running.store (false, std::memory_order_relaxed);
    committer.join();
    impl->link.setNumPeersCallback ([] (std::size_t) {});
    impl->link.enable (false);
}

void LinkBridge::setEnabled (bool shouldEnable)
{
    if (shouldEnable && ! enabled.load (std::memory_order_relaxed))
        enabledAt.store (impl->link.clock().micros().count(), std::memory_order_relaxed);
    impl->link.enable (shouldEnable);
    enabled.store (shouldEnable, std::memory_order_release);
}

void LinkBridge::setStartStopSync (bool shouldSync)
{
    impl->link.enableStartStopSync (shouldSync);
    startStopSync.store (shouldSync, std::memory_order_release);
}

int LinkBridge::getNumPeers() const noexcept
{
    const int forced = peerOverride.load (std::memory_order_relaxed);
    return forced >= 0 ? forced : numPeers.load (std::memory_order_relaxed);
}

double LinkBridge::getSessionTempo() const
{
    return impl->link.captureAppSessionState().tempo();
}

bool LinkBridge::isSessionPlaying() const
{
    return impl->link.captureAppSessionState().isPlaying();
}

namespace
{
Micros hostTimeOr (const ableton::Link& link, double micros)
{
    return micros < 0.0 ? link.clock().micros() : Micros (static_cast<std::int64_t> (std::llround (micros)));
}
} // namespace

void LinkBridge::requestSessionTempo (double bpm, double atHostMicros)
{
    auto s = impl->link.captureAppSessionState();
    s.setTempo (bpm, hostTimeOr (impl->link, atHostMicros));
    impl->link.commitAppSessionState (s);
}

void LinkBridge::requestSessionPlaying (bool playing, double atHostMicros, double quantum)
{
    auto s = impl->link.captureAppSessionState();
    s.setIsPlaying (playing, hostTimeOr (impl->link, atHostMicros));
    if (playing)
        s.requestBeatAtStartPlayingTime (0.0, quantum);
    impl->link.commitAppSessionState (s);
}

void LinkBridge::commitLoop()
{
    while (running.load (std::memory_order_relaxed))
    {
        std::optional<SessionState> s;
        std::uint64_t last = 0;
        for (Intent in; intents.pop (in);)
        {
            if (! s)
                s.emplace (impl->link.captureAppSessionState());
            Impl::apply (*s, in);
            last = in.seq;
        }
        if (s)
        {
            impl->link.commitAppSessionState (*s);
            committedSeq.store (last, std::memory_order_release);
        }
        std::this_thread::sleep_for (std::chrono::milliseconds (1));
    }
}

//==============================================================================
double LinkBridge::blockHostMicros() noexcept
{
    // Sample-clock host time, pulled slowly toward Link's clock (callback jitter averages out;
    // a stall or a test running faster than real time re-bases it)
    const double fromSamples = static_cast<double> (samples) * microsPerSample;
    if (! baseValid)
    {
        baseMicros = static_cast<double> (impl->link.clock().micros().count()) - fromSamples;
        baseValid = true;
    }
    else if (! freeRunningHostTime.load (std::memory_order_relaxed))
    {
        const double error = static_cast<double> (impl->link.clock().micros().count()) - (baseMicros + fromSamples);
        if (std::abs (error) > 10000.0)
            baseMicros += error;
        else
            baseMicros += error * 0.001;
    }
    return baseMicros + fromSamples + outputLatencyMicros.load (std::memory_order_relaxed);
}

bool LinkBridge::beginBlock (TempoClock& clock, int n, Leads leads) noexcept TUBARIG_NONBLOCKING
{
    n = std::max (1, n);
    active = false;
    if (! enabled.load (std::memory_order_acquire))
    {
        if (locked)
        {
            locked = false;
            clock.setLinkActive (false);  // free-running again, from where it is
        }
        samples += n;
        return false;
    }

    if (! locked && impl->link.clock().micros().count() < enabledAt.load (std::memory_order_relaxed) + lockDelayMs * 1000)
    {
        samples += n;  // Link is still resetting its session: run free a moment longer
        return false;
    }

    hostMicros = blockHostMicros();
    blockSamples = n;
    if (hasPendingCommit() && impl->held && impl->link.clock().micros().count() < holdUntil)
        impl->state = *impl->held;
    else
        impl->state = impl->link.captureAudioSessionState();

    const double q = static_cast<double> (clock.getBeatsPerBar());
    if (! locked)
    {
        locked = true;
        clock.setLinkActive (true);
        wantPlaying = clock.isPlaying();
        lastLinkPlaying = impl->state->isPlaying();
        lockedQuantum = q;
        if (getNumPeers() == 0)
        {
            // Alone: the session takes TubaRig's tempo, phase (and transport), so locking
            // changes nothing audible
            offset = 0.0;
            leads.tempo = leads.phase = true;
            leads.transport = leads.transport || startStopSync.load (std::memory_order_relaxed);
        }
        else
        {
            offset = nearestBar (beatAt (*impl->state, hostMicros, q) - clock.getBeatPosition(), q);
        }
    }

    active = true;
    applyLeads (clock, leads);
    ledThisBlock = leads.any();
    follow (clock);
    samples += n;
    return true;
}

void LinkBridge::lead (TempoClock& clock, Leads leads) noexcept TUBARIG_NONBLOCKING
{
    if (! active || ! leads.any())
        return;
    applyLeads (clock, leads);
    ledThisBlock = true;
    follow (clock);
}

void LinkBridge::applyLeads (TempoClock& clock, Leads leads) noexcept
{
    if (! leads.any())
        return;
    const bool sync = startStopSync.load (std::memory_order_relaxed);
    Intent in;
    in.hostMicros = static_cast<std::int64_t> (std::llround (hostMicros));
    in.quantum = static_cast<double> (clock.getBeatsPerBar());
    if (leads.tempo)
    {
        in.tempo = true;
        in.bpm = clock.getBpm();
    }
    if (leads.transport)
    {
        wantPlaying = clock.isPlaying();
        if (sync)
        {
            in.transport = true;
            in.playing = wantPlaying;
        }
    }
    if (leads.phase || (leads.transport && clock.isPlaying()))
    {
        // The clock's beat at the (whole-microsecond) host time, in the session's numbering
        in.beatRequest = true;
        in.beat = clock.getBeatPosition() + offset
                  + (static_cast<double> (in.hostMicros) - hostMicros) * clock.getBpm() / 60.0e6;
    }
    if (! in.tempo && ! in.transport && ! in.beatRequest)
        return;

    Impl::apply (*impl->state, in);
    in.seq = ++nextSeq;
    impl->held = *impl->state;
    pendingSeq = in.seq;
    holdUntil = impl->link.clock().micros().count() + 250000;  // a stuck commit thread can't freeze the clock
    intents.push (in);  // full (32 changes within ~1 ms): dropped; the hold expires
}

void LinkBridge::follow (TempoClock& clock) noexcept
{
    const auto& s = *impl->state;
    const double q = static_cast<double> (clock.getBeatsPerBar());
    const double tempo = s.tempo();
    const double linkBeat = beatAt (s, hostMicros, q);

    if (q != lockedQuantum)
    {
        // A new metre: keep the beat as close as possible, on a bar line of the new quantum
        lockedQuantum = q;
        offset = nearestBar (linkBeat - clock.getBeatPosition(), q);
        if (clock.isPlaying() && linkBeat - offset < 0.0)
            offset -= q;
    }

    if (clock.isPlaying() && ! ledThisBlock && std::abs (linkBeat - offset - clock.getBeatPosition()) > 0.5 * q)
    {
        // The session's beat count moved (joined another session): keep ours, on its bar lines
        offset = nearestBar (linkBeat - clock.getBeatPosition(), q);
    }

    bool run = wantPlaying;
    if (startStopSync.load (std::memory_order_relaxed))
    {
        const bool linkPlaying = s.isPlaying();
        if (linkPlaying && ! lastLinkPlaying)
            offset = nearestBar (s.beatAtTime (s.timeForIsPlaying(), q), q);  // the start beat is our beat 0
        lastLinkPlaying = linkPlaying;
        run = linkPlaying;
    }

    const double beat = linkBeat - offset;
    const double blockBeats = static_cast<double> (blockSamples) * tempo / (60.0 * sampleRate);  // (tempo: near enough)
    if (beat + blockBeats < 0.0)
        run = false;  // counting in: start on the block that reaches beat 0
    // Link's beats advance at whole microseconds per beat
    const double rate = 60.0e6 / static_cast<double> (std::llround (60.0e6 / tempo));
    clock.follow (beat, tempo, rate, run, jumpTolerance (tempo));
}

void LinkBridge::setOutputLatencyMicros (double micros) noexcept
{
    if (std::isfinite (micros))
        outputLatencyMicros.store (std::max (0.0, micros), std::memory_order_relaxed);
}

void LinkBridge::prepare (double newSampleRate) noexcept
{
    sampleRate = newSampleRate > 0.0 ? newSampleRate : 48000.0;
    microsPerSample = 1.0e6 / sampleRate;
    samples = 0;
    baseValid = false;
    active = locked = false;
    pendingSeq = 0;
    impl->held.reset();
}

#else // TUBARIG_ENABLE_LINK: a stub that never syncs

struct LinkBridge::Impl
{
};

LinkBridge::LinkBridge (double) {}
LinkBridge::~LinkBridge() = default;
void LinkBridge::setEnabled (bool) {}
void LinkBridge::setStartStopSync (bool) {}
int LinkBridge::getNumPeers() const noexcept { return std::max (0, peerOverride.load (std::memory_order_relaxed)); }
double LinkBridge::getSessionTempo() const { return defaultBpm; }
bool LinkBridge::isSessionPlaying() const { return false; }
void LinkBridge::requestSessionTempo (double, double) {}
void LinkBridge::requestSessionPlaying (bool, double, double) {}
void LinkBridge::commitLoop() {}
double LinkBridge::blockHostMicros() noexcept { return 0.0; }
bool LinkBridge::beginBlock (TempoClock&, int, Leads) noexcept TUBARIG_NONBLOCKING { return false; }
void LinkBridge::lead (TempoClock&, Leads) noexcept TUBARIG_NONBLOCKING {}
void LinkBridge::applyLeads (TempoClock&, Leads) noexcept {}
void LinkBridge::follow (TempoClock&) noexcept {}
void LinkBridge::setOutputLatencyMicros (double) noexcept {}
void LinkBridge::prepare (double) noexcept {}

#endif

} // namespace tubarig
