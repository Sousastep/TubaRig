// SPDX-License-Identifier: GPL-2.0-or-later
// tubarig-render --replay-test (PLAN_CAPTURE 12b): takes recorded the way the app records them,
// replayed offline, must null bit for bit.
//
//  Each scenario plays a fixture rig (and its bindings) as the app does: an audio thread runs
//  Engine::process callback after callback over the tuba fixtures, with a scripted gamepad
//  (buttons that bypass a block and switch a variant through GraphActions, a trigger and a
//  stick on Targets), MIDI (a CC on a Target, notes), and the main thread doing what the app's
//  does: Rec (a fresh restart with the fade-out), applying the graph actions the bindings fire
//  through the background compiler (setRig), tempo commands, and in one scenario Ableton Link.
//  The audio thread isn't paced, so background compiles overlap many callbacks (the race a
//  live take has, only more of it). Then replayTake() renders the take offline and compares.
//
//  A last scenario makes a manual edit during the take: replay must say so (no exactness).

#include "ReplayTest.h"

#include "engine/bindings/BindingModel.h"
#include "engine/capture/LiveReplay.h"
#include "engine/capture/TakeFeed.h"
#include "engine/capture/TakeReplay.h"
#include "engine/graph/Engine.h"
#include "engine/graph/GraphActionEdit.h"
#include "engine/graph/RigEdits.h"

#include <yup_core/yup_core.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace
{
using namespace tubarig;

struct Scenario
{
    const char* name;
    const char* rig;       // tests/fixtures/rigs/<rig>.tubarig.json
    const char* bindings;  // tests/fixtures/bindings/<bindings>.tubabind.json, or nullptr
    double rate;
    int callback;          // samples per callback; 0 = varying sizes (up to 2048, chunked at 256)
    double bpm;
    bool link = false;
    bool manualEdit = false;
};

constexpr double preRollSeconds = 1.0, takeSeconds = 6.0;
constexpr int varying[] = { 64, 333, 17, 512, 1, 1024, 100, 256, 7, 2048, 128 };

/** A float param of the node that a Target can move audibly (not bypass, trims or choices). */
std::string pickParam (const RigModel& model, const std::string& node, int skip)
{
    const auto n = model.findNode (yup::String (node));
    if (! n.isValid())
        return {};
    const auto* entry = findCatalogEntry (n.getProperty (ids::type).toString().toStdString(), n.getProperty (ids::variant).toString().toStdString());
    if (entry == nullptr)
        return {};
    for (const auto& p : entry->params)
    {
        const std::string id (p.id);
        if (p.choices != nullptr || id == "bypass" || id == "trim_in" || id == "trim_out" || p.max - p.min <= 1.0f)
            continue;
        if (skip-- == 0)
            return id;
    }
    return {};
}

/** The effect blocks of the rig, in order (not Input or Output). */
std::vector<std::string> effectNodes (const RigModel& model)
{
    std::vector<std::string> list;
    for (const auto& node : RigDescription::fromModel (model).nodes)
        if (node.type != "Input" && node.type != "Output")
            list.push_back (node.id);
    return list;
}

/** The scripted performance's own bindings, added to the fixture's. */
void addPerformance (BindingModel& b, const RigModel& model)
{
    const auto nodes = effectNodes (model);
    if (nodes.empty())
        return;
    b.addBlock ("rt_a", "Button");
    b.set ("rt_a", "button", "a");
    b.addBlock ("rt_bypass", "GraphAction");
    b.set ("rt_bypass", "action", "bypass");
    b.set ("rt_bypass", "node", yup::String (nodes.back()));
    b.set ("rt_bypass", "arg", "toggle");
    b.connect ("rt_a", 1, "rt_bypass", 0);

    for (const auto& id : nodes)
        if (variantsOf (model.findNode (yup::String (id)).getProperty (ids::type).toString().toStdString()).size() > 1)
        {
            b.addBlock ("rt_b", "Button");
            b.set ("rt_b", "button", "b");
            b.addBlock ("rt_variant", "GraphAction");
            b.set ("rt_variant", "action", "variant");
            b.set ("rt_variant", "node", yup::String (id));
            b.set ("rt_variant", "arg", "next");
            b.connect ("rt_b", 1, "rt_variant", 0);
            break;
        }

    const auto& first = nodes.front();
    if (const auto p = pickParam (model, first, 0); ! p.empty())
    {
        b.addBlock ("rt_lt", "AnalogTrigger");
        b.set ("rt_lt", "side", "left");
        b.addBlock ("rt_t1", "Target");
        b.set ("rt_t1", "node", yup::String (first));
        b.set ("rt_t1", "param", yup::String (p));
        b.set ("rt_t1", "mode", "normalized");
        b.connect ("rt_lt", 0, "rt_t1", 0);
    }
    const auto& second = nodes.size() > 1 ? nodes[1] : first;
    if (const auto p = pickParam (model, second, second == first ? 1 : 0); ! p.empty())
    {
        b.addBlock ("rt_cc", "MidiCC");
        b.set ("rt_cc", "cc", 74);
        b.addBlock ("rt_t2", "Target");
        b.set ("rt_t2", "node", yup::String (second));
        b.set ("rt_t2", "param", yup::String (p));
        b.set ("rt_t2", "mode", "normalized");
        b.connect ("rt_cc", 0, "rt_t2", 0);
    }
}

/** The gamepad at time t (seconds since the audio started). */
ControllerState padAt (double t, std::uint64_t sample)
{
    ControllerState p;
    p.connected = true;
    p.deviceId = 3;
    p.lastTimestampNs = sample * 1000;
    const auto pulse = [t] (double period, double phase, double width) { return std::fmod (t + phase, period) < width; };
    if (pulse (1.7, 0.4, 0.06))
        p.buttons |= 1u << static_cast<unsigned> (GamepadButton::south);  // a: bypass toggle
    if (pulse (2.3, 1.1, 0.05))
        p.buttons |= 1u << static_cast<unsigned> (GamepadButton::east);   // b: next variant
    p.axes[static_cast<std::size_t> (GamepadAxis::leftTrigger)] = static_cast<float> (0.5 + 0.5 * std::sin (2.0 * 3.141592653589793 * 0.37 * t));
    p.axes[static_cast<std::size_t> (GamepadAxis::leftX)] = static_cast<float> (std::sin (1.3 * t));
    if (pulse (0.9, 0.0, 0.3))
        p.buttons |= 1u << static_cast<unsigned> (GamepadButton::rightShoulder);
    return p;
}

struct Outcome
{
    bool ok = false;
    std::string report;
};

Outcome run (const Scenario& s, const std::vector<float>& tuba, const yup::File& takes)
{
    Outcome outcome;
    const auto cwd = yup::File::getCurrentWorkingDirectory();
    RigModel model;
    if (auto r = RigModel::loadFromFile (cwd.getChildFile ("tests/fixtures/rigs").getChildFile (yup::String (s.rig) + ".tubarig.json"), model); r.failed())
    {
        outcome.report = "rig: " + r.getErrorMessage().toStdString();
        return outcome;
    }
    BindingModel bindings;
    if (s.bindings != nullptr)
        if (auto r = BindingModel::loadFromFile (cwd.getChildFile ("tests/fixtures/bindings").getChildFile (yup::String (s.bindings) + ".tubabind.json"), bindings); r.failed())
        {
            outcome.report = "bindings: " + r.getErrorMessage().toStdString();
            return outcome;
        }
    addPerformance (bindings, model);

    const int maxBlock = s.callback > 0 ? s.callback : 256;
    int numOuts = 2;
    for (const auto& node : RigDescription::fromModel (model).nodes)
        if (node.type == "Output")
            for (const auto& [id, value] : node.params)
                if (id == "first_channel")
                    numOuts = std::max (numOuts, static_cast<int> (value) + 2);

    Engine engine;
    engine.prepare (s.rate, maxBlock);
    engine.setIoDirectory ({ { { "replay-test-midi", "Replay Test MIDI", 0 } }, {} });
    if (auto e = engine.setBindingsNow (BindingDescription::fromModel (bindings)); ! e.empty())
    {
        outcome.report = "bindings don't compile: " + e;
        return outcome;
    }
    if (auto e = engine.setRigNow (RigDescription::fromModel (model)); ! e.empty())
    {
        outcome.report = "rig doesn't compile: " + e;
        return outcome;
    }
    engine.setBpm (s.bpm);
    std::string linkNote;
    if (s.link)
    {
        if (! Engine::isLinkAvailable() || ! engine.setLinkEnabled (true))
            linkNote = " (Link not built in: ran without)";
        else
        {
            engine.getLinkBridge()->setFreeRunningHostTime (true);
            std::this_thread::sleep_for (std::chrono::milliseconds (600));
            if (engine.getLinkPeers() != 0)
            {
                engine.setLinkEnabled (false);
                linkNote = " (another Link app is on the network: ran without Link)";
            }
        }
    }

    // The audio thread
    std::atomic<bool> stop { false };
    std::atomic<std::uint64_t> processed { 0 };
    std::thread audio ([&]
    {
        auto midi = std::make_unique<MidiInputState>();
        std::vector<float> in (2048), outBuf (static_cast<std::size_t> (numOuts) * 2048);
        std::vector<float*> outs (static_cast<std::size_t> (numOuts));
        std::vector<MidiInRecord> events;
        std::uint64_t pos = 0;
        for (std::size_t k = 0; ! stop.load (std::memory_order_relaxed); ++k)
        {
            const int n = s.callback > 0 ? s.callback : varying[k % std::size (varying)];
            for (int i = 0; i < n; ++i)
                in[static_cast<std::size_t> (i)] = tuba[static_cast<std::size_t> ((pos + static_cast<std::uint64_t> (i)) % tuba.size())];
            for (int ch = 0; ch < numOuts; ++ch)
                outs[static_cast<std::size_t> (ch)] = outBuf.data() + ch * 2048;
            const double t = static_cast<double> (pos) / s.rate;
            const auto pad = padAt (t, pos);

            // MIDI, as the device callbacks would have queued it: CC 74 sweeping, a note now and then
            events.clear();
            const auto crossed = [&] (double period) { return std::floor ((t + n / s.rate) / period) != std::floor (t / period); };
            if (crossed (0.11))
                events.push_back ({ 0, { 0xb0, 74, static_cast<std::uint8_t> (static_cast<int> (63.5 + 63.5 * std::sin (t))), 3 } });
            if (crossed (0.5))
                events.push_back ({ 0, { static_cast<std::uint8_t> ((static_cast<int> (t / 0.5) % 2) == 0 ? 0x90 : 0x80), 48, 100, 3 } });
            for (const auto& e : events)
                midi->apply (e.slot, e.event);
            const MidiInBatch batch { events.data(), static_cast<int> (events.size()), 0 };

            const float* ins[] = { in.data() };
            engine.process (ins, 1, outs.data(), numOuts, n, &pad, midi.get(), &batch);
            pos += static_cast<std::uint64_t> (n);
            processed.store (pos, std::memory_order_relaxed);
        }
    });

    const auto audioSeconds = [&] { return static_cast<double> (processed.load (std::memory_order_relaxed)) / s.rate; };
    const auto serviceMainThread = [&]
    {
        // What the app's timer does: apply the graph actions the bindings fired, in the
        // background compiler (setRig), tagged with their seq
        for (GraphAction action; engine.popGraphAction (action);)
            if (applyGraphAction (model, action).commit)
            {
                engine.setRig (RigDescription::fromModel (model), action.seq);
                if (engine.isRecording())
                    engine.saveTakeRig (action.seq, model.toJsonString().toStdString());
            }
        engine.collectGarbage();
    };
    while (audioSeconds() < preRollSeconds)
    {
        serviceMainThread();
        std::this_thread::sleep_for (std::chrono::milliseconds (2));
    }

    const auto folder = takes.getChildFile (s.name);
    capture::TakeSettings settings;
    settings.folder = folder.getFullPathName().toStdString();
    settings.name = s.name;
    settings.rigJson = model.toJsonString().toStdString();
    settings.bindingsJson = bindings.toJsonString().toStdString();
    settings.deviceInputs = 1;
    settings.deviceOutputs = numOuts;
    settings.ringSeconds = 30.0;  // the audio thread runs faster than real time
    const auto applyPending = [&] (const GraphAction& action)
    {
        if (applyGraphAction (model, action).commit)
            engine.setRig (RigDescription::fromModel (model), action.seq);
    };
    settings.applyGraphAction = applyPending;
    settings.currentRigJson = [&] { return model.toJsonString().toStdString(); };
    if (auto e = engine.startTake (settings); ! e.empty())
    {
        stop.store (true);
        audio.join();
        outcome.report = "take didn't start: " + e;
        return outcome;
    }
    const double started = audioSeconds();
    bool tempoSent = false, swingSent = false, edited = false;
    while (audioSeconds() - started < takeSeconds)
    {
        serviceMainThread();
        const double t = audioSeconds() - started;
        if (! tempoSent && t > 2.0)
            tempoSent = engine.setBpm (s.bpm + 7.0);
        if (! swingSent && t > 3.0)
            swingSent = engine.setSwing (0.3);
        if (s.manualEdit && ! edited && t > 2.5)
        {
            // A mouse edit: not replayed (the first block's Out trim, which nothing binds)
            edits::setParam (model, effectNodes (model).front(), "trim_out", -6.0f);
            engine.setRig (RigDescription::fromModel (model));
            edited = true;
        }
        std::this_thread::sleep_for (std::chrono::milliseconds (2));
    }
    const auto summary = engine.stopTake();
    stop.store (true);
    audio.join();

    // In-app replay (12c): the same live engine plays the take back from its start with the
    // take's rig, as the app does: an audio thread at other callback sizes (paced at 2x real
    // time, so background compiles race it as they do live) with junk on the mic, the gamepad
    // and MIDI, and the main thread applying the graph actions the bindings fire (setRig).
    // Every recorded callback must match the take's hash.
    std::string liveReport;
    bool liveOk = s.manualEdit;
    if (! s.manualEdit)
    {
        serviceMainThread();  // what the recording's last callbacks fired (applied, then replaced below)
        std::string error;
        const auto take = capture::loadTake (settings.folder, error, false);
        if (take == nullptr || RigModel::fromJsonString (yup::String (take->rigJson), model).failed())
            liveReport = "\n  in-app replay: can't load the take: " + error;
        else
        {
            engine.setRig (RigDescription::fromModel (model));
            if (auto e = engine.startReplay (take, {}); ! e.empty())
                liveReport = "\n  in-app replay didn't start: " + e;
            else
            {
                std::atomic<bool> liveStop { false };
                std::thread device ([&]
                {
                    const int sizes[] = { maxBlock, maxBlock / 2 + 3, 1, maxBlock - 1 };
                    std::vector<float> in (static_cast<std::size_t> (maxBlock)), outBuf (static_cast<std::size_t> (numOuts * maxBlock));
                    std::vector<float*> outs (static_cast<std::size_t> (numOuts));
                    for (int ch = 0; ch < numOuts; ++ch)
                        outs[static_cast<std::size_t> (ch)] = outBuf.data() + ch * maxBlock;
                    auto midi = std::make_unique<MidiInputState>();
                    ControllerState junkPad;
                    junkPad.connected = true;
                    junkPad.buttons = 0xffffffffu;
                    std::uint32_t junk = 5u;
                    const auto t0 = std::chrono::steady_clock::now();
                    std::uint64_t pos = 0;
                    for (std::size_t k = 0; ! liveStop.load (std::memory_order_relaxed); ++k)
                    {
                        const int n = std::max (1, sizes[k % std::size (sizes)]);
                        for (int i = 0; i < n; ++i)
                        {
                            junk = junk * 1664525u + 1013904223u;
                            in[static_cast<std::size_t> (i)] = static_cast<float> (static_cast<double> (junk >> 8) / 8388608.0 - 1.0);
                        }
                        const float* ins[] = { in.data() };
                        engine.process (ins, 1, outs.data(), numOuts, n, &junkPad, midi.get(), nullptr);
                        pos += static_cast<std::uint64_t> (n);
                        std::this_thread::sleep_until (t0 + std::chrono::duration<double> (static_cast<double> (pos) / s.rate / 2.0));
                    }
                });
                for (;;)
                {
                    serviceMainThread();
                    const auto st = engine.getReplayStatus();
                    if (! st.active || st.finished)
                        break;
                    std::this_thread::sleep_for (std::chrono::milliseconds (2));
                }
                const auto st = engine.getReplayStatus();
                liveStop.store (true);
                device.join();
                engine.stopReplay();
                liveOk = st.finished && st.diverged == 0 && st.lateLandings == 0 && st.verified == take->control.callbacks.size();
                liveReport = "\n  in-app: " + capture::describeStatus (st) + ", " + std::to_string (st.verified) + " of "
                           + std::to_string (take->control.callbacks.size()) + " callbacks checked";
            }
        }
    }
    if (s.link)
        engine.setLinkEnabled (false);

    // Replay it offline
    const auto t0 = std::chrono::steady_clock::now();
    capture::ReplayOptions options;
    options.keepOutput = true;
    const auto result = capture::replayTake (settings.folder, options);
    const double took = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();

    char head[256];
    std::snprintf (head, sizeof (head), "%-22s %5.1f kHz %-8s %5.1f s take, %u graph action(s), %u manual: ", s.name, s.rate / 1000.0,
                   s.callback > 0 ? std::to_string (s.callback).c_str() : "varying", summary.seconds, summary.graphActions, summary.manualEdits);
    char speed[64];
    std::snprintf (speed, sizeof (speed), " [replay %.1fx real time]", took > 0.0 ? summary.seconds / took : 0.0);
    outcome.report = std::string (head) + capture::describeReplay (result) + speed + linkNote;
    outcome.report += liveReport;
    if (s.manualEdit)
        outcome.ok = result.error.empty() && ! result.nulls && ! result.exactExpected && summary.manualEdits > 0;  // it differs, and replay says why
    else
        outcome.ok = result.error.empty() && result.nulls && result.exactExpected && ! summary.damaged && liveOk;
    if (outcome.ok)
        folder.deleteRecursively();
    else
        outcome.report += "\n  take kept: " + settings.folder;
    return outcome;
}
} // namespace

int runReplayTest()
{
    const auto cwd = yup::File::getCurrentWorkingDirectory();
    const auto tubaFile = cwd.getChildFile ("tests/fixtures/tuba_fmaj_scale_2oct.wav");
    const auto wav = capture::readWav (tubaFile.getFullPathName().toStdString());
    if (! wav.has_value() || wav->channels.empty())
    {
        std::fprintf (stderr, "replay-test: run from the repository root (can't read %s)\n", tubaFile.getFullPathName().toRawUTF8());
        return 2;
    }
    const auto takes = yup::File::getSpecialLocation (yup::File::tempDirectory).getChildFile ("tubarig-replay-test");
    takes.deleteRecursively();
    takes.createDirectory();

    const Scenario scenarios[] = {
        { "full-chain", "full_chain", nullptr, 48000.0, 64, 120.0 },
        { "stutter", "stutter", "stutter_bars", 44100.0, 333, 137.0 },
        { "lfo-jb-tempo-sync", "tempo_sync", nullptr, 96000.0, 0, 137.0 },
        { "looper-overdub", "looper_overdub", "looper_bars", 48000.0, 0, 137.0 },
        { "risset-drop", "risset_drop", "risset_bars", 48000.0, 64, 137.0 },
        { "echoes", "echoes", nullptr, 44100.0, 64, 110.0 },
        { "drums", "drum_sampler", "drum_beats", 96000.0, 333, 137.0 },
        { "env-window-link", "env_window", nullptr, 48000.0, 333, 124.0, true },
        { "filters", "filters", nullptr, 96000.0, 64, 120.0 },
        { "dynamics", "dynamics", nullptr, 44100.0, 0, 120.0 },
        { "manual-edit", "gain_chain", nullptr, 48000.0, 64, 120.0, false, true },
    };

    int failures = 0;
    for (const auto& s : scenarios)
    {
        if (const char* only = std::getenv ("TUBARIG_REPLAY_TEST_ONLY"); only != nullptr && std::string (only) != s.name)
            continue;  // one scenario, by name
        const auto o = run (s, wav->channels.front(), takes);
        std::printf ("%s %s\n", o.ok ? "PASS" : "FAIL", o.report.c_str());
        std::fflush (stdout);
        failures += o.ok ? 0 : 1;
    }
    std::printf ("replay-test: %s (%d of %d scenarios failed)\n", failures == 0 ? "PASS" : "FAIL", failures, static_cast<int> (std::size (scenarios)));
    if (failures == 0)
        takes.deleteRecursively();
    return failures == 0 ? 0 : 1;
}
