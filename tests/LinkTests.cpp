// SPDX-License-Identifier: GPL-2.0-or-later
// PLAN_TEMPO 8f: Ableton Link (LinkBridge + TempoClock, and through the Engine).
//
// Tests that enable Link open a real (local) Link session. They first wait for discovery and
// skip if another Link app is on the network, so a test never changes a real session's tempo.
#include "engine/graph/Engine.h"
#include "engine/graph/RigModel.h"
#include "engine/tempo/LinkBridge.h"

#include <gtest/gtest.h>

#include <chrono>
#include <cmath>
#include <thread>
#include <vector>

namespace tubarig
{
namespace
{
yup::File fixture (const char* path) { return yup::File (TUBARIG_FIXTURES_DIR).getChildFile (path); }

void sleepMs (int ms) { std::this_thread::sleep_for (std::chrono::milliseconds (ms)); }

constexpr int discoveryMs = 600;

/** Waits until the bridge's commit thread has applied what the audio side sent (≤ 1 s). */
template <typename Pred>
bool waitFor (Pred pred)
{
    for (int i = 0; i < 200; ++i)
    {
        if (pred())
            return true;
        sleepMs (5);
    }
    return pred();
}

/** A bridge + clock driven from the test thread (as the audio thread), with sample-clock host
    time so a test can run faster than real time. */
struct Linked
{
    explicit Linked (double sampleRate = 48000.0, double bpm = 120.0)
        : rate (sampleRate), bridge (bpm)
    {
        bridge.prepare (sampleRate);
        bridge.setFreeRunningHostTime (true);
        clock.prepare (sampleRate);
        clock.setBpm (bpm);
    }

    /** Enables Link and waits for discovery: false if other peers are around. */
    bool enableAlone()
    {
        bridge.setEnabled (true);
        sleepMs (discoveryMs);
        return bridge.getNumPeers() == 0;
    }

    /** One device block: the bridge, then the clock moves on. */
    TempoContext block (int n, LinkBridge::Leads leads = {})
    {
        lastLinked = bridge.beginBlock (clock, n, leads);
        return clock.advance (n);
    }

    /** Until the commit thread has sent what this side changed to the session. */
    void settle() { EXPECT_TRUE (waitFor ([&] { return ! bridge.hasPendingCommit(); })); }

    double rate;
    LinkBridge bridge;
    TempoClock clock;
    bool lastLinked = false;
};

struct EngineRig
{
    explicit EngineRig (int blockSize = 64) : n (blockSize), in (static_cast<std::size_t> (blockSize), 0.0f), l (in.size()), r (in.size())
    {
        engine.prepare (48000.0, n);
        RigModel dry;
        EXPECT_TRUE (RigModel::loadFromFile (fixture ("rigs/dry.tubarig.json"), dry).wasOk());
        EXPECT_EQ (engine.setRigNow (RigDescription::fromModel (dry)), "");
    }

    void run (int blocks)
    {
        for (int b = 0; b < blocks; ++b)
        {
            const float* i[] = { in.data() };
            float* o[] = { l.data(), r.data() };
            engine.process (i, 1, o, 2, n);
        }
    }

    bool enableLinkAlone()
    {
        if (! engine.setLinkEnabled (true))
            return false;
        engine.getLinkBridge()->setFreeRunningHostTime (true);
        sleepMs (discoveryMs);
        return engine.getLinkPeers() == 0;
    }

    int n;
    Engine engine;
    std::vector<float> in, l, r;
};

#define SKIP_UNLESS_LINK()                                    \
    if (! LinkBridge::available)                              \
        GTEST_SKIP() << "built without TUBARIG_ENABLE_LINK";
#define SKIP_IF_PEERS(alone)                                                         \
    if (! (alone))                                                                   \
        GTEST_SKIP() << "another Link app is on the network; not touching its session";
} // namespace

// Offline renders and the other tests never open a Link session
TEST (Link, NeverCreatedUnlessEnabled)
{
    EngineRig rig;
    rig.run (20);
    rig.engine.applyTempoDefaults ({ 100.0, 3, 0.0, false });
    rig.run (5);
    EXPECT_EQ (rig.engine.getLinkBridge(), nullptr);
    const auto t = rig.engine.getTempoSnapshot();
    EXPECT_FALSE (t.linkEnabled);
    EXPECT_EQ (t.linkPeers, 0);
    EXPECT_EQ (t.bpm, 100.0);

    TempoClock clock;
    clock.prepare (48000.0);
    EXPECT_FALSE (clock.advance (64).linkActive);
    EXPECT_FALSE (noTempo.linkActive);
}

TEST (Link, EnableDisable)
{
    SKIP_UNLESS_LINK();
    Linked k;
    k.block (64);
    EXPECT_FALSE (k.lastLinked);  // disabled: nothing happens
    SKIP_IF_PEERS (k.enableAlone());
    EXPECT_TRUE (k.bridge.isEnabled());

    const auto c = k.block (64);
    EXPECT_TRUE (k.lastLinked);
    EXPECT_TRUE (c.linkActive);
    EXPECT_TRUE (k.clock.isLinkActive());

    k.bridge.setEnabled (false);
    const double before = k.clock.getBeatPosition();
    const auto gen = k.clock.getGeneration();
    const auto d = k.block (64);
    EXPECT_FALSE (k.lastLinked);
    EXPECT_FALSE (d.linkActive);
    EXPECT_NEAR (d.beatAtBlockStart, before, 1e-9);  // free-running again from where it was
    EXPECT_EQ (k.clock.getGeneration(), gen);
}

// Locking alone hands TubaRig's tempo and phase to the session: nothing audible changes,
// and the beat stays continuous block after block at every rate and block size
TEST (Link, LockingAloneKeepsTheClockContinuous)
{
    SKIP_UNLESS_LINK();
    {
        Linked probe;
        SKIP_IF_PEERS (probe.enableAlone());
    }
    for (const double rate : { 44100.0, 48000.0, 96000.0 })
        for (const int n : { 1, 7, 64, 333, 2048 })
        {
            SCOPED_TRACE (testing::Message() << rate << " Hz, block " << n);
            Linked k (rate, 97.3);
            TempoClock reference;
            reference.prepare (rate);
            reference.setBpm (97.3);
            // Some way into the bar before Link is enabled
            const int lead = 12345;
            k.clock.advance (lead);
            reference.advance (lead);
            k.bridge.setEnabled (true);
            sleepMs (LinkBridge::lockDelayMs + 20);

            const auto gen = k.clock.getGeneration();
            const int total = static_cast<int> (rate * 6.0);  // 6 s
            std::vector<long> starts, startsRef;  // absolute samples of the beat starts
            double expectedStart = reference.getBeatPosition();
            for (int done = 0; done < total; done += n)
            {
                const auto c = k.block (n);
                const auto r = reference.advance (n);
                ASSERT_TRUE (k.lastLinked);
                EXPECT_NEAR (c.beatAtBlockStart, expectedStart, 1e-5);  // continuous block to block
                EXPECT_NEAR (c.beatAtBlockStart, r.beatAtBlockStart, 1e-4);  // and on the unlinked clock
                EXPECT_EQ (c.bpm, 97.3);
                if (c.beatSample >= 0)
                    starts.push_back (done + c.beatSample);
                if (r.beatSample >= 0)
                    startsRef.push_back (done + r.beatSample);
                expectedStart = c.beatAtBlockStart + n * c.beatsPerSample;
            }
            EXPECT_EQ (k.clock.getGeneration(), gen);  // no phase jumps
            ASSERT_EQ (starts.size(), startsRef.size());
            for (std::size_t i = 0; i < starts.size(); ++i)
                EXPECT_LE (std::abs (starts[i] - startsRef[i]), 1);  // Link counts whole µs per beat: ≤ 0.2 samples apart after 6 s
            EXPECT_TRUE (waitFor ([&] { return std::abs (k.bridge.getSessionTempo() - 97.3) < 1e-6; }));
        }
}

// A local tempo change reaches the session; the clock never flips back while it travels;
// a peer's tempo change reaches the clock without a phase jump
TEST (Link, TempoRoundTrip)
{
    SKIP_UNLESS_LINK();
    Linked k;
    SKIP_IF_PEERS (k.enableAlone());
    for (int b = 0; b < 50; ++b)
        k.block (64);

    k.clock.setBpm (133.0);
    LinkBridge::Leads leads;
    leads.tempo = true;
    k.block (64, leads);
    for (int b = 0; b < 200; ++b)
        EXPECT_EQ (k.block (64).bpm, 133.0);
    EXPECT_TRUE (waitFor ([&] { return std::abs (k.bridge.getSessionTempo() - 133.0) < 1e-9; }));
    for (int b = 0; b < 50; ++b)
        EXPECT_EQ (k.block (64).bpm, 133.0);

    // Another peer sets 88 BPM at the next block's host time
    const auto gen = k.clock.getGeneration();
    const double before = k.clock.getBeatPosition();
    k.bridge.requestSessionTempo (88.0, k.bridge.getNextBlockHostMicros());
    const auto c = k.block (64);
    EXPECT_NEAR (c.bpm, 88.0, 1e-9);
    EXPECT_NEAR (c.beatAtBlockStart, before, 1e-5);
    EXPECT_EQ (k.clock.getGeneration(), gen);
    EXPECT_NEAR (c.beatsPerSample * 60.0 * 48000.0, 88.0, 1e-3);

    // A tap run leads tempo and phase together
    LinkBridge::Leads tap;
    tap.tempo = tap.phase = true;
    for (int t = 0; t < 4; ++t)
    {
        k.clock.tap();
        k.block (64, tap);
        for (int b = 0; b < 449; ++b)  // 450 blocks of 64 = 0.6 s = 100 BPM
            k.block (64);
    }
    EXPECT_NEAR (k.clock.getBpm(), 100.0, 1e-9);
    EXPECT_TRUE (waitFor ([&] { return std::abs (k.bridge.getSessionTempo() - 100.0) < 1e-9; }));
}

TEST (Link, StartStopSync)
{
    SKIP_UNLESS_LINK();
    Linked k;
    k.bridge.setStartStopSync (true);
    SKIP_IF_PEERS (k.enableAlone());
    for (int b = 0; b < 20; ++b)
        k.block (64);
    // Locking alone with sync: the session takes TubaRig's transport (playing)
    EXPECT_TRUE (waitFor ([&] { return k.bridge.isSessionPlaying(); }));
    EXPECT_TRUE (k.clock.isPlaying());

    // A peer stops: the clock stops
    k.bridge.requestSessionPlaying (false, k.bridge.getNextBlockHostMicros());
    k.block (64);
    EXPECT_FALSE (k.clock.isPlaying());
    for (int b = 0; b < 20; ++b)
        EXPECT_FALSE (k.block (64).playing);

    // A peer starts: beat 1 (beat 0) starts on its own sample, then it plays on
    k.bridge.requestSessionPlaying (true, k.bridge.getNextBlockHostMicros());
    bool started = false;
    for (int b = 0; b < 2000 && ! started; ++b)
    {
        const auto c = k.block (64);
        if (c.playing)
        {
            started = true;
            EXPECT_GE (c.beatSample, 0);
            EXPECT_EQ (c.barSample, c.beatSample);
            EXPECT_LT (c.beatAtBlockStart, 1e-9);
        }
    }
    EXPECT_TRUE (started);
    EXPECT_TRUE (k.clock.isPlaying());

    // A local stop reaches the session; the clock stays stopped meanwhile
    k.clock.stop();
    LinkBridge::Leads stop;
    stop.transport = true;
    k.block (64, stop);
    for (int b = 0; b < 100; ++b)
        EXPECT_FALSE (k.block (64).playing);
    EXPECT_TRUE (waitFor ([&] { return ! k.bridge.isSessionPlaying(); }));

    // A local play (alone) starts on sample 0 as without Link, and reaches the session
    k.clock.play();
    LinkBridge::Leads play;
    play.transport = true;
    const auto c = k.block (64, play);
    EXPECT_TRUE (c.playing);
    EXPECT_EQ (c.beatSample, 0);
    EXPECT_NEAR (c.beatAtBlockStart, 0.0, 1e-6);
    EXPECT_TRUE (waitFor ([&] { return k.bridge.isSessionPlaying(); }));
}

// Without start/stop sync, the transport stays local while the tempo follows
TEST (Link, TransportStaysLocalWithoutSync)
{
    SKIP_UNLESS_LINK();
    Linked k;
    SKIP_IF_PEERS (k.enableAlone());
    for (int b = 0; b < 20; ++b)
        k.block (64);
    k.settle();
    k.bridge.requestSessionPlaying (false, k.bridge.getNextBlockHostMicros());
    for (int b = 0; b < 20; ++b)
        EXPECT_TRUE (k.block (64).playing);
    k.clock.stop();
    LinkBridge::Leads stop;
    stop.transport = true;
    k.block (64, stop);
    k.bridge.requestSessionTempo (140.0, k.bridge.getNextBlockHostMicros());
    const auto c = k.block (64);
    EXPECT_FALSE (c.playing);
    EXPECT_NEAR (c.bpm, 140.0, 1e-9);  // a stopped clock still follows the tempo
}

// Through the Engine: UI tempo commands lead the session, and a Performance's BPM (and Link
// setting) is skipped while Link has peers (PLAN_TEMPO §7 #6)
TEST (Link, EngineLeadsAndPerformanceTempoWithPeers)
{
    SKIP_UNLESS_LINK();
    EngineRig rig;
    rig.engine.setOutputLatencyMicros (6460.0);
    SKIP_IF_PEERS (rig.enableLinkAlone());
    rig.run (10);
    auto* link = rig.engine.getLinkBridge();
    ASSERT_NE (link, nullptr);
    EXPECT_TRUE (rig.engine.getTempoSnapshot().linkEnabled);

    rig.engine.setBpm (126.0);
    rig.run (10);
    EXPECT_EQ (rig.engine.getTempoSnapshot().bpm, 126.0);
    EXPECT_TRUE (waitFor ([&] { return std::abs (link->getSessionTempo() - 126.0) < 1e-9; }));

    // Alone: a Performance's BPM applies (and goes to the session)
    EXPECT_TRUE (rig.engine.applyTempoDefaults ({ 101.0, 4, 0.0, true }));
    rig.run (10);
    EXPECT_EQ (rig.engine.getTempoSnapshot().bpm, 101.0);

    // With a peer: the BPM and the Link setting stay, the rest applies
    link->setPeerCountOverride (1);
    EXPECT_EQ (rig.engine.getTempoSnapshot().linkPeers, 1);
    EXPECT_FALSE (rig.engine.applyTempoDefaults ({ 90.0, 3, 0.25, false }));
    rig.run (10);
    const auto t = rig.engine.getTempoSnapshot();
    EXPECT_EQ (t.bpm, 101.0);
    EXPECT_EQ (t.beatsPerBar, 3);
    EXPECT_EQ (t.swing, 0.25);
    EXPECT_TRUE (t.linkEnabled);
    EXPECT_TRUE (link->isEnabled());
    link->setPeerCountOverride (-1);

    rig.engine.setLinkEnabled (false);
    rig.run (5);
    EXPECT_FALSE (rig.engine.getTempoSnapshot().linkEnabled);
    EXPECT_EQ (rig.engine.getLinkPeers(), 0);
}

// The RTSan gate for Link (just rtsan builds Engine::process as [[clang::nonblocking]]):
// Engine::process with a live ableton::Link, real host time, start/stop sync, every local
// lead from the UI queue, metre changes, and session edits from another thread meanwhile.
// With other peers on the network it only follows (never leads their session).
TEST (Link, RealtimeSafeWithLiveLink)
{
    SKIP_UNLESS_LINK();
    EngineRig rig (128);
    rig.engine.setOutputLatencyMicros (3000.0);
    rig.engine.setLinkStartStopSync (true);
    ASSERT_TRUE (rig.engine.setLinkEnabled (true));
    sleepMs (discoveryMs);
    const bool alone = rig.engine.getLinkPeers() == 0;
    auto* link = rig.engine.getLinkBridge();

    std::atomic<bool> stop { false };
    std::thread peer ([&] {
        // Session edits as another peer would make them, while the audio side runs
        for (int i = 0; ! stop.load() && alone; ++i)
        {
            link->requestSessionTempo (110.0 + i % 20);
            if (i % 7 == 0)
                link->requestSessionPlaying (i % 14 == 0);
            sleepMs (3);
        }
    });

    for (int b = 0; b < 3000; ++b)
    {
        if (alone)
        {
            switch (b % 300)
            {
                case 10: rig.engine.setBpm (90.0 + b % 50); break;
                case 50: rig.engine.tapTempo(); break;
                case 60: rig.engine.tapTempo(); break;
                case 100: rig.engine.setPlaying (false); break;
                case 150: rig.engine.setPlaying (true); break;
                case 200: rig.engine.alignBeatOne(); break;
                case 250: rig.engine.setBeatsPerBar (3 + (b / 300) % 3); break;
                default: break;
            }
        }
        rig.run (1);
        if (b % 50 == 0)
            std::this_thread::yield();
    }
    stop.store (true);
    peer.join();
    const auto t = rig.engine.getTempoSnapshot();
    EXPECT_TRUE (t.linkEnabled);
    EXPECT_TRUE (std::isfinite (t.bpm));
    EXPECT_GE (t.bpm, minBpm);
    EXPECT_LE (t.bpm, maxBpm);
}

} // namespace tubarig
