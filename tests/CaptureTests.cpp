// SPDX-License-Identifier: GPL-2.0-or-later
// PLAN_CAPTURE 12a: takes recorded headlessly through Engine::process read back exactly.
#include "engine/bindings/BindingModel.h"
#include "engine/capture/TakeFormat.h"
#include "engine/graph/Engine.h"
#include "engine/graph/RigEdits.h"
#include "engine/tempo/LinkBridge.h"
#include "engine/tempo/TempoClock.h"

#include <yup_core/yup_core.h>

#include <gtest/gtest.h>

#include <chrono>
#include <cmath>
#include <thread>

using namespace tubarig;

namespace
{
constexpr double rate = 48000.0;
constexpr int maxBlock = 512;

/** A folder for one test's takes, deleted afterwards. */
struct TempDir
{
    TempDir()
        : dir (yup::File::getSpecialLocation (yup::File::tempDirectory)
                   .getChildFile ("tubarig-capture-" + yup::String::toHexString (yup::Random::getSystemRandom().nextInt64())))
    {
        dir.createDirectory();
    }
    ~TempDir() { dir.deleteRecursively(); }
    std::string take (const char* name) const { return dir.getChildFile (name).getFullPathName().toStdString(); }
    yup::File dir;
};

/** Input -> Gain -> Output, with Button A -> GraphAction (bypass the gain). */
struct Rig
{
    Rig()
    {
        edits::addBlock (model, "Input", {}, 0, 0);
        edits::addBlock (model, "Gain", {}, 0, 50);
        edits::addBlock (model, "Output", {}, 0, 100);
        edits::connect (model, "input", 0, "gain", 0);
        edits::connect (model, "gain", 0, "output", 0);
        bindings.addBlock ("a", "Button");
        bindings.addBlock ("bypass", "GraphAction");
        bindings.set ("bypass", "node", "gain");
        bindings.connect ("a", 1, "bypass", 0);  // press -> bypass toggle
        engine.prepare (rate, maxBlock);
        engine.setBindings (BindingDescription::fromModel (bindings));
        std::this_thread::sleep_for (std::chrono::milliseconds (50));  // let the background compile land
        EXPECT_EQ (engine.setRigNow (RigDescription::fromModel (model)), "");
        EXPECT_EQ (engine.getBindingError(), "");
    }

    capture::TakeSettings settings (const std::string& folder) const
    {
        capture::TakeSettings s;
        s.folder = folder;
        s.name = "test take";
        s.rigJson = model.toJsonString().toStdString();
        s.bindingsJson = bindings.toJsonString().toStdString();
        s.deviceInputs = 1;
        s.deviceOutputs = 2;
        s.fadeOut = false;  // no audio thread to fade it
        return s;
    }

    /** One callback of n samples: deterministic input, returns what it sent out. */
    void run (int n, const MidiInBatch* batch = nullptr)
    {
        in.resize (static_cast<std::size_t> (n));
        l.assign (static_cast<std::size_t> (n), 0.0f);
        r.assign (static_cast<std::size_t> (n), 0.0f);
        for (auto& x : in)
        {
            noise = noise * 1664525u + 1013904223u;
            x = 0.25f * static_cast<float> (static_cast<double> (noise >> 8) / 8388608.0 - 1.0);
        }
        const float* ins[] = { in.data() };
        float* outs[] = { l.data(), r.data() };
        engine.process (ins, 1, outs, 2, n, &pad, &midi, batch);
    }

    void record()
    {
        dry.insert (dry.end(), in.begin(), in.end());
        heardL.insert (heardL.end(), l.begin(), l.end());
        heardR.insert (heardR.end(), r.begin(), r.end());
    }

    RigModel model;
    BindingModel bindings;
    Engine engine;
    ControllerState pad;
    MidiInputState midi;
    std::uint32_t noise = 12345u;
    std::vector<float> in, l, r;
    std::vector<float> dry, heardL, heardR;
};

/** Puts a fresh clock where the take started and runs it on the recorded tempo commands and
    Link changes: how many callbacks end on a different beat than the engine's did. */
int clockMismatches (const capture::ControlFile& control)
{
    TempoClock clock;
    int bad = 0;
    for (const auto& c : control.callbacks)
    {
        if (c.start.has_value())
            clock.setState (c.start->clock);
        for (const auto& t : c.tempo)
            clock.apply (t);
        for (const auto& l : c.link)
            if (l.at == capture::linkAfterBegin)
                clock.setState (l.clock);
        clock.advance (c.n);
        bad += clock.getBeatPosition() != c.beat ? 1 : 0;
    }
    return bad;
}

bool sameBits (const std::vector<float>& a, const std::vector<float>& b)
{
    return a.size() == b.size() && (a.empty() || std::memcmp (a.data(), b.data(), a.size() * sizeof (float)) == 0);
}
} // namespace

// A scripted performance: a moving pad, MIDI, tempo commands from the UI, a graph action the
// bindings fire (and its rig change landing), a manual edit, and callbacks of varying size.
// Everything reads back exactly.
TEST (Capture, TakeReadsBackExactly)
{
    TempDir tmp;
    Rig rig;
    rig.run (64);  // before the take: not recorded
    rig.run (64);

    const auto folder = tmp.take ("2026-12-17 10-00-00 scripted");
    const auto startRigJson = rig.settings (folder).rigJson;
    ASSERT_EQ (rig.engine.startTake (rig.settings (folder)), "");
    EXPECT_TRUE (rig.engine.isRecording());

    const int sizes[] = { 64, 333, 17, 512, 1, 2048, 100 };
    std::vector<int> ns;
    std::vector<ControllerState> pads;
    std::vector<std::vector<MidiInRecord>> midis;
    std::vector<std::vector<TempoCommand>> tempos;
    int pressAt = -1, landedAt = -1, manualAt = -1;
    std::uint32_t seq = 0;
    for (int k = 0; k < 120; ++k)
    {
        // The pad: a slow stick and A held from callback 30 to 40
        rig.pad.connected = true;
        rig.pad.deviceId = 7;
        rig.pad.axes[0] = k % 10 < 5 ? 0.0f : static_cast<float> (std::sin (0.3 * k));
        if (k == 30)
        {
            rig.pad.buttons |= 1u;
            pressAt = k;
        }
        if (k == 40)
            rig.pad.buttons &= ~1u;
        pads.push_back (rig.pad);

        // MIDI: a note on and off, a CC sweep, a device release
        std::vector<MidiInRecord> events;
        if (k % 7 == 3)
            events.push_back ({ 2, { 0xb0, 74, static_cast<std::uint8_t> (k), 3 } });
        if (k == 11)
            events.push_back ({ 0, { 0x91, 60, 100, 3 } });
        if (k == 15)
            events.push_back ({ 0, { 0x81, 60, 0, 3 } });
        if (k == 50)
            events.push_back ({ 2, { 0, 0, 0, 0 } });
        for (const auto& e : events)
            e.event.size == 0 ? rig.midi.releaseDevice (e.slot) : rig.midi.apply (e.slot, e.event);
        midis.push_back (events);
        const MidiInBatch batch { events.data(), static_cast<int> (events.size()), 0 };

        // Tempo from the UI
        std::vector<TempoCommand> commands;
        if (k == 5)
            commands.push_back ({ TempoCommand::Type::setBpm, 137.0 });
        if (k == 20)
            commands.push_back ({ TempoCommand::Type::stop, 0.0 });
        if (k == 25)
        {
            commands.push_back ({ TempoCommand::Type::play, 0.0 });
            commands.push_back ({ TempoCommand::Type::setBeatsPerBar, 3.0 });
        }
        for (const auto& c : commands)
            rig.engine.sendTempoCommand (c);
        tempos.push_back (commands);

        const int n = sizes[k % 7];
        ns.push_back (n);
        rig.run (n, &batch);
        rig.record();

        // The main thread applies the graph action the bindings fired; its rig lands next callback
        GraphAction action;
        if (rig.engine.popGraphAction (action))
        {
            seq = action.seq;
            edits::setParam (rig.model, "gain", "bypass", 1.0f);
            ASSERT_EQ (rig.engine.setRigNow (RigDescription::fromModel (rig.model), action.seq), "");
            landedAt = k + 1;
        }
        if (k == 60)
        {
            edits::setParam (rig.model, "gain", "gain_db", -6.0f);  // a mouse edit
            ASSERT_EQ (rig.engine.setRigNow (RigDescription::fromModel (rig.model)), "");
            manualAt = k + 1;
        }
    }
    const auto summary = rig.engine.stopTake();
    EXPECT_FALSE (rig.engine.isRecording());
    rig.run (64);  // after the take: not recorded

    ASSERT_EQ (summary.error, "");
    EXPECT_EQ (summary.folder, folder);
    EXPECT_EQ (summary.callbacks, 120u);
    EXPECT_FALSE (summary.damaged) << summary.damage;
    EXPECT_EQ (summary.manualEdits, 1u);
    EXPECT_EQ (summary.graphActions, 1u);
    EXPECT_EQ (rig.engine.getLastTake().folder, folder);
    EXPECT_EQ (seq, 1u);
    ASSERT_EQ (pressAt, 30);
    ASSERT_EQ (landedAt, 31);

    // take.json
    const auto info = capture::readTakeInfo (folder);
    ASSERT_TRUE (info.has_value());
    EXPECT_EQ (info->formatVersion, capture::takeFormatVersion);
    EXPECT_TRUE (info->complete);
    EXPECT_EQ (info->name, "test take");
    EXPECT_EQ (info->sampleRate, rate);
    EXPECT_EQ (info->dryChannels, std::vector<int> ({ 0 }));
    EXPECT_EQ (info->heardChannels, std::vector<int> ({ 0, 1 }));
    EXPECT_EQ (info->callbacks, 120u);
    std::uint64_t total = 0;
    for (const int n : ns)
        total += static_cast<std::uint64_t> (n);
    EXPECT_EQ (info->samples, total);
    EXPECT_EQ (info->bpm, defaultBpm);  // the tempo when it started
    EXPECT_EQ (info->manualEdits, 1u);
    EXPECT_EQ (info->graphActions, 1u);
    EXPECT_FALSE (info->damaged);
    EXPECT_TRUE (info->heard);
    EXPECT_FALSE (info->gitHash.empty());
    EXPECT_EQ (yup::File (yup::String (folder)).getChildFile ("rig.tubarig.json").loadFileAsString().toStdString(), startRigJson);

    // control.bin
    const auto control = capture::readControlFile (folder + "/control.bin");
    ASSERT_TRUE (control.has_value());
    EXPECT_FALSE (control->truncated);
    EXPECT_EQ (control->sampleRate, rate);
    EXPECT_EQ (control->numDry, 1);
    EXPECT_EQ (control->numHeard, 2);
    ASSERT_EQ (control->callbacks.size(), 120u);

    ControllerState lastPad;
    std::uint64_t hashCheck = 0;
    std::size_t at = 0;
    for (std::size_t k = 0; k < control->callbacks.size(); ++k)
    {
        const auto& c = control->callbacks[k];
        EXPECT_EQ (c.n, ns[k]) << k;

        // The start state: the first record only, the clock as it was two callbacks in
        EXPECT_EQ (c.start.has_value(), k == 0);
        if (k == 0)
        {
            EXPECT_EQ (c.start->clock.sampleCount, 128);
            EXPECT_EQ (c.start->clock.bpm, defaultBpm);
            EXPECT_EQ (c.start->fired, 0u);
            EXPECT_EQ (c.start->graphLanded, 0u);
        }

        // The pad, whenever it changed
        if (k == 0 || ! capture::samePad (pads[k], pads[k - 1]))
        {
            ASSERT_TRUE (c.pad.has_value()) << k;
            EXPECT_TRUE (capture::samePad (*c.pad, pads[k])) << k;
        }
        else
            EXPECT_FALSE (c.pad.has_value()) << k;
        if (c.pad.has_value())
            lastPad = *c.pad;
        EXPECT_TRUE (capture::samePad (lastPad, pads[k])) << k;

        ASSERT_EQ (c.midi.size(), midis[k].size()) << k;
        for (std::size_t i = 0; i < c.midi.size(); ++i)
        {
            EXPECT_EQ (c.midi[i].slot, midis[k][i].slot);
            EXPECT_EQ (std::memcmp (&c.midi[i].event, &midis[k][i].event, sizeof (MidiInEvent)), 0);
        }
        ASSERT_EQ (c.tempo.size(), tempos[k].size()) << k;
        for (std::size_t i = 0; i < c.tempo.size(); ++i)
        {
            EXPECT_EQ (c.tempo[i].type, tempos[k][i].type);
            EXPECT_EQ (c.tempo[i].value, tempos[k][i].value);
        }
        EXPECT_TRUE (c.link.empty());

        // Graph actions: fired on the press, its rig landed the callback after; the manual edit counted
        EXPECT_EQ (c.fired.has_value(), k == 0 || static_cast<int> (k) == pressAt) << k;
        if (static_cast<int> (k) == pressAt)
            EXPECT_EQ (*c.fired, 1u);
        EXPECT_EQ (c.graphLanded.has_value(), static_cast<int> (k) == landedAt) << k;
        if (c.graphLanded.has_value())
            EXPECT_EQ (*c.graphLanded, 1u);
        EXPECT_EQ (c.manualLanded.has_value(), static_cast<int> (k) == manualAt) << k;

        // The checksum: a hash of what was heard
        auto h = capture::hashSeed;
        h = capture::hashSamples (h, rig.heardL.data() + at, c.n);
        h = capture::hashSamples (h, rig.heardR.data() + at, c.n);
        EXPECT_EQ (c.hash, h) << k;
        hashCheck += c.hash != h ? 1 : 0;
        at += static_cast<std::size_t> (c.n);
    }
    EXPECT_EQ (hashCheck, 0u);
    // The tempo: 137 BPM from callback 5, stopped (the beat held) from 20 to 25; a clock put
    // back at the start and fed the recorded commands lands on every recorded beat exactly
    EXPECT_EQ (control->callbacks[21].beat, control->callbacks[23].beat);
    EXPECT_GT (control->callbacks[30].beat, control->callbacks[26].beat);
    EXPECT_EQ (clockMismatches (*control), 0);

    // The audio, bit for bit
    const auto dry = capture::readWav (folder + "/dry.wav");
    ASSERT_TRUE (dry.has_value());
    EXPECT_EQ (dry->sampleRate, rate);
    ASSERT_EQ (dry->channels.size(), 1u);
    EXPECT_TRUE (sameBits (dry->channels[0], rig.dry));
    const auto heard = capture::readWav (folder + "/heard.wav");
    ASSERT_TRUE (heard.has_value());
    ASSERT_EQ (heard->channels.size(), 2u);
    EXPECT_TRUE (sameBits (heard->channels[0], rig.heardL));
    EXPECT_TRUE (sameBits (heard->channels[1], rig.heardR));
    EXPECT_TRUE (yup::File (yup::String (folder)).getChildFile ("bindings.tubabind.json").existsAsFile());
}

// Recording starts on the callback after startTake() and ends with stopTake(), whatever came
// before or after, including a take of no callbacks at all.
TEST (Capture, StartAndStopAtAnyCallback)
{
    TempDir tmp;
    Rig rig;
    for (const int before : { 0, 1, 5 })
        for (const int length : { 0, 1, 3, 17 })
        {
            for (int k = 0; k < before; ++k)
                rig.run (64 + k);
            const auto folder = tmp.take (("take " + std::to_string (before) + " " + std::to_string (length)).c_str());
            auto settings = rig.settings (folder);
            settings.recordHeard = false;
            ASSERT_EQ (rig.engine.startTake (settings), "");
            rig.dry.clear();
            for (int k = 0; k < length; ++k)
            {
                rig.run (1 + 37 * k);
                rig.record();
            }
            const auto summary = rig.engine.stopTake();
            rig.run (64);
            EXPECT_EQ (summary.callbacks, static_cast<std::uint64_t> (length));
            EXPECT_FALSE (summary.heard);

            const auto control = capture::readControlFile (folder + "/control.bin");
            ASSERT_TRUE (control.has_value());
            ASSERT_EQ (control->callbacks.size(), static_cast<std::size_t> (length));
            for (int k = 0; k < length; ++k)
                EXPECT_EQ (control->callbacks[static_cast<std::size_t> (k)].n, 1 + 37 * k);
            const auto dry = capture::readWav (folder + "/dry.wav");
            ASSERT_TRUE (dry.has_value());
            EXPECT_TRUE (sameBits (dry->channels[0], rig.dry));
            EXPECT_FALSE (yup::File (yup::String (folder)).getChildFile ("heard.wav").exists());
            const auto info = capture::readTakeInfo (folder);
            ASSERT_TRUE (info.has_value());
            EXPECT_TRUE (info->complete);
            EXPECT_EQ (info->callbacks, static_cast<std::uint64_t> (length));
        }

    // Starting twice is refused; so is an existing folder
    const auto folder = tmp.take ("twice");
    ASSERT_EQ (rig.engine.startTake (rig.settings (folder)), "");
    EXPECT_NE (rig.engine.startTake (rig.settings (tmp.take ("other"))), "");
    rig.engine.stopTake();
    EXPECT_NE (rig.engine.startTake (rig.settings (folder)), "");
    EXPECT_FALSE (rig.engine.isRecording());
}

// A writer that can't keep up: the rings overflow, the data is dropped and counted, and the
// take says it is damaged (and why).
TEST (Capture, OverflowingRingMarksTheTakeDamaged)
{
    TempDir tmp;
    Rig rig;
    const auto folder = tmp.take ("overflow");
    auto settings = rig.settings (folder);
    settings.ringSeconds = 0.005;    // 240 frames
    settings.writerIntervalMs = 2000;  // the writer sleeps through it
    ASSERT_EQ (rig.engine.startTake (settings), "");
    for (int k = 0; k < 20; ++k)
        rig.run (64);
    EXPECT_TRUE (rig.engine.isTakeDamaged());
    const auto summary = rig.engine.stopTake();
    EXPECT_TRUE (summary.damaged);
    EXPECT_GT (summary.dropped, 0u);
    EXPECT_NE (summary.damage.find ("dry audio"), std::string::npos) << summary.damage;
    EXPECT_NE (summary.damage.find ("heard audio"), std::string::npos) << summary.damage;
    const auto info = capture::readTakeInfo (folder);
    ASSERT_TRUE (info.has_value());
    EXPECT_TRUE (info->damaged);
    EXPECT_GT (info->dropped, 0u);
    // What fitted is still there: whole callbacks, never a torn one
    const auto dry = capture::readWav (folder + "/dry.wav");
    ASSERT_TRUE (dry.has_value());
    EXPECT_EQ (dry->channels[0].size() % 64, 0u);
    EXPECT_LT (dry->channels[0].size(), 20u * 64u);

    // MIDI the audio thread couldn't list is damage too
    const auto folder2 = tmp.take ("midi dropped");
    ASSERT_EQ (rig.engine.startTake (rig.settings (folder2)), "");
    const MidiInBatch batch { nullptr, 0, 3 };
    rig.run (64, &batch);
    const auto summary2 = rig.engine.stopTake();
    EXPECT_TRUE (summary2.damaged);
    EXPECT_NE (summary2.damage.find ("MIDI"), std::string::npos);
}

// Power off and a device change (prepare) end a take; nothing records while power is off.
TEST (Capture, PowerOffAndPrepareEndATake)
{
    TempDir tmp;
    Rig rig;
    ASSERT_EQ (rig.engine.startTake (rig.settings (tmp.take ("power"))), "");
    rig.run (64);
    rig.engine.setPower (false);
    EXPECT_FALSE (rig.engine.isRecording());
    EXPECT_EQ (rig.engine.getLastTake().folder, tmp.take ("power"));
    EXPECT_EQ (rig.engine.getLastTake().callbacks, 1u);
    EXPECT_NE (rig.engine.startTake (rig.settings (tmp.take ("off"))), "");
    rig.engine.setPower (true);

    ASSERT_EQ (rig.engine.startTake (rig.settings (tmp.take ("prepare"))), "");
    rig.run (64);
    rig.run (64);
    rig.engine.prepare (96000.0, 256);
    EXPECT_FALSE (rig.engine.isRecording());
    EXPECT_EQ (rig.engine.getLastTake().callbacks, 2u);
    const auto info = capture::readTakeInfo (tmp.take ("prepare"));
    ASSERT_TRUE (info.has_value());
    EXPECT_TRUE (info->complete);
}

// With Ableton Link on (alone on the network), a take records every change Link makes to the
// clock, and a clock replayed from the take matches the engine's beat at every callback.
TEST (Capture, LinkChangesToTheClockAreRecorded)
{
    if (! LinkBridge::available)
        GTEST_SKIP() << "built without TUBARIG_ENABLE_LINK";
    TempDir tmp;
    Rig rig;
    ASSERT_TRUE (rig.engine.setLinkEnabled (true));
    rig.engine.getLinkBridge()->setFreeRunningHostTime (true);
    std::this_thread::sleep_for (std::chrono::milliseconds (600));
    if (rig.engine.getLinkPeers() != 0)
        GTEST_SKIP() << "another Link app is on the network; not touching its session";
    for (int k = 0; k < 200; ++k)  // past Link's lock delay
        rig.run (64);

    const auto folder = tmp.take ("link");
    ASSERT_EQ (rig.engine.startTake (rig.settings (folder)), "");
    for (int k = 0; k < 400; ++k)
    {
        if (k == 50)
            rig.engine.setBpm (131.0);
        if (k == 150)
            rig.engine.alignBeatOne();
        if (k == 250)
            rig.engine.setPlaying (false);
        if (k == 300)
            rig.engine.setPlaying (true);
        rig.run (k % 3 == 0 ? 64 : 97);
    }
    const auto summary = rig.engine.stopTake();
    EXPECT_FALSE (summary.damaged) << summary.damage;
    rig.engine.setLinkEnabled (false);

    const auto control = capture::readControlFile (folder + "/control.bin");
    ASSERT_TRUE (control.has_value());
    ASSERT_EQ (control->callbacks.size(), 400u);
    ASSERT_TRUE (control->callbacks[0].start.has_value());
    EXPECT_TRUE (control->callbacks[0].start->clock.linkActive);
    int changes = 0;
    for (const auto& c : control->callbacks)
        changes += static_cast<int> (c.link.size());
    EXPECT_GT (changes, 0);
    EXPECT_EQ (clockMismatches (*control), 0);
    const auto info = capture::readTakeInfo (folder);
    ASSERT_TRUE (info.has_value());
    EXPECT_TRUE (info->link);
}
