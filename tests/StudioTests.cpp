// SPDX-License-Identifier: GPL-2.0-or-later
// PLAN_CAPTURE 12e: candidates (edits on a copy leave live untouched, diff, apply in one undo
// step), references (refuse a missing or changed file), the render pool's cap, compare's score,
// and render_candidates against tubarig-render run by hand.

#include "engine/analysis/mix/Compare.h"
#include "engine/bindings/BindingEdits.h"
#include "engine/capture/TakeFormat.h"
#include "engine/control/ControlHandler.h"
#include "engine/control/RenderPool.h"
#include "engine/control/Studio.h"
#include "engine/graph/Engine.h"
#include "engine/graph/RigEdits.h"

#include <gtest/gtest.h>

#include <chrono>
#include <cmath>
#include <thread>

using namespace tubarig;
using namespace tubarig::control;

namespace
{
struct TempDir
{
    TempDir()
        : dir (yup::File::getSpecialLocation (yup::File::tempDirectory)
                   .getChildFile ("tubarig-studio-" + yup::String::toHexString (yup::Random::getSystemRandom().nextInt64())))
    {
        dir.createDirectory();
    }
    ~TempDir() { dir.deleteRecursively(); }
    yup::File dir;
};

/** The live side: a rig and bindings, counting commits. */
struct LiveContext final : Context
{
    explicit LiveContext (Studio* s = nullptr) : studioPtr (s)
    {
        edits::addBlock (rigModel, "Input", {}, 0, 0);
        edits::addBlock (rigModel, "Filter", "JB LPF", 0, 50);
        edits::addBlock (rigModel, "Output", {}, 0, 100);
        edits::connect (rigModel, "input", 0, "filter", 0);
        edits::connect (rigModel, "filter", 0, "output", 0);
        bindingModel.addBlock ("lt", "AnalogTrigger");
        rigModel.getUndoManager().clear();
        bindingModel.getUndoManager().clear();
    }
    RigModel& rig() override { return rigModel; }
    BindingModel& bindings() override { return bindingModel; }
    yup::var status() const override { return object(); }
    std::vector<MeterInfo> meters() const override { return {}; }
    void committed (const EditReport&) override { ++commits; }
    Studio* studio() override { return studioPtr; }

    RigModel rigModel;
    BindingModel bindingModel;
    Studio* studioPtr = nullptr;
    int commits = 0;
};

yup::var args (std::initializer_list<std::pair<const char*, yup::var>> list)
{
    auto a = object();
    for (const auto& [k, v] : list)
        set (a, k, v);
    return a;
}

Reply call (Controller& c, Context& ctx, const char* tool, const yup::var& a = object())
{
    auto r = c.handle (tool, a, ctx);
    yup::var parsed;
    if (r.ok)
        EXPECT_TRUE (yup::JSON::parse (toJsonLine (r.result), parsed).wasOk()) << tool;
    return r;
}

std::string renderer()
{
    return yup::File::getSpecialLocation (yup::File::currentExecutableFile).getSiblingFile ("tubarig-render").getFullPathName().toStdString();
}

Studio::Paths pathsIn (const TempDir& tmp)
{
    Studio::Paths p;
    p.data = tmp.dir.getChildFile ("data");
    p.takes = tmp.dir.getChildFile ("takes");
    p.renderer = renderer();
    p.takes.createDirectory();
    return p;
}

/** A short take of the live rig: a tuba-ish tone with phrases, recorded through Engine::startTake. */
void recordTake (LiveContext& live, const yup::File& folder, double seconds, double f0, int numOutputs = 2)
{
    Engine engine;
    const double rate = 48000.0;
    const int block = 128;
    engine.prepare (rate, block);
    ASSERT_EQ (engine.setBindingsNow (BindingDescription::fromModel (live.bindings())), "");
    ASSERT_EQ (engine.setRigNow (RigDescription::fromModel (live.rig())), "");
    capture::TakeSettings s;
    s.folder = folder.getFullPathName().toStdString();
    s.rigJson = live.rig().toJsonString().toStdString();
    s.bindingsJson = live.bindings().toJsonString().toStdString();
    s.deviceInputs = 1;
    s.deviceOutputs = numOutputs;
    s.fadeOut = false;
    ASSERT_EQ (engine.startTake (s), "");
    std::vector<float> in (block);
    std::vector<std::vector<float>> out (static_cast<std::size_t> (numOutputs), std::vector<float> (block));
    double phase = 0.0;
    std::uint64_t pos = 0;
    ControllerState pad;
    auto midi = std::make_unique<MidiInputState>();
    for (int k = 0; k < static_cast<int> (seconds * rate) / block; ++k)
    {
        for (int i = 0; i < block; ++i)
        {
            const double t = static_cast<double> (pos + static_cast<std::uint64_t> (i)) / rate;
            const double env = std::fmod (t, 0.5) < 0.35 ? 0.3 : 0.0;  // eighth-note phrases at 120 BPM
            phase += f0 / rate;
            in[static_cast<std::size_t> (i)] = static_cast<float> (env * (std::sin (2.0 * M_PI * phase) + 0.3 * std::sin (4.0 * M_PI * phase)));
        }
        const float* ins[] = { in.data() };
        std::vector<float*> outs;
        for (auto& o : out)
            outs.push_back (o.data());
        engine.process (ins, 1, outs.data(), numOutputs, block, &pad, midi.get(), nullptr);
        pos += static_cast<std::uint64_t> (block);
    }
    const auto summary = engine.stopTake();
    ASSERT_EQ (summary.error, "");
    ASSERT_FALSE (summary.damaged);
}

/** A float32 mono WAV of a few seconds (a reference). */
void writeWav (const yup::File& f, double seconds, double f0)
{
    capture::WavWriter w;
    ASSERT_TRUE (w.open (f.getFullPathName().toStdString(), 1, 48000.0));
    std::vector<float> x (static_cast<std::size_t> (seconds * 48000.0));
    for (std::size_t i = 0; i < x.size(); ++i)
        x[i] = 0.2f * static_cast<float> (std::sin (2.0 * M_PI * f0 * static_cast<double> (i) / 48000.0));
    w.write (x.data(), x.size() * sizeof (float));
    w.close();
}

yup::var waitJob (Studio& studio, LiveContext& live, Controller& c, const Reply& started)
{
    EXPECT_TRUE (started.ok) << started.error;
    auto r = started;
    for (int i = 0; i < 60 && r.ok && static_cast<bool> (r.result.getProperty ("pending", false)); ++i)
    {
        studio.waitForJob (static_cast<int> (r.result["job"]), 10000);
        r = call (c, live, "get_job", args ({ { "job", r.result["job"] } }));
    }
    EXPECT_TRUE (r.ok) << r.error;
    EXPECT_FALSE (static_cast<bool> (r.result.getProperty ("pending", true)));
    return r.result;
}
} // namespace

//==============================================================================
// Edits on a candidate change the copy only: no commit, nothing in live's undo history, no
// 6 dB limit, the same refusals; get_rig with the target reads it; it's saved on disk.
TEST (ControlCandidates, EditsLeaveLiveUntouched)
{
    TempDir tmp;
    Studio studio (pathsIn (tmp), 1);
    LiveContext live (&studio);
    Controller c;
    const auto liveRig = live.rig().toJsonString(), liveBindings = live.bindings().toJsonString();

    ASSERT_TRUE (call (c, live, "create_candidate", args ({ { "name", "brighter" } })).ok);
    EXPECT_FALSE (call (c, live, "create_candidate", args ({ { "name", "brighter" } })).ok) << "names are unique";
    EXPECT_FALSE (call (c, live, "create_candidate", args ({ { "name", "../x" } })).ok);

    const yup::var target ("candidate:brighter");
    auto r = call (c, live, "set_param", args ({ { "id", "filter" }, { "param", "trim_out" }, { "value", 12.0 }, { "target", target } }));
    ASSERT_TRUE (r.ok) << r.error;
    EXPECT_FALSE (r.result.hasProperty ("limited")) << "no 6 dB limit on a candidate";
    EXPECT_EQ (static_cast<double> (r.result["value"]), 12.0);
    r = call (c, live, "add_block", args ({ { "type", "Compressor" }, { "target", target } }));
    ASSERT_TRUE (r.ok) << r.error;
    const auto comp = r.result["id"].toString();
    ASSERT_TRUE (call (c, live, "insert_on_cord", args ({ { "id", comp }, { "from", "filter" }, { "to", "output" }, { "target", target } })).ok);
    ASSERT_TRUE (call (c, live, "add_binding_block", args ({ { "type", "Button" }, { "target", target } })).ok);

    // The same refusals as live
    auto bad = args ({ { "from", "nope" }, { "to", "output" } });
    const auto liveRefusal = call (c, live, "connect", bad);
    set (bad, "target", target);
    const auto candRefusal = call (c, live, "connect", bad);
    EXPECT_FALSE (liveRefusal.ok);
    EXPECT_FALSE (candRefusal.ok);
    EXPECT_EQ (liveRefusal.error, candRefusal.error);
    EXPECT_FALSE (call (c, live, "set_param", args ({ { "id", "filter" }, { "param", "trim_out" }, { "value", 0.0 }, { "target", "candidate:nope" } })).ok);
    EXPECT_FALSE (call (c, live, "list_takes", args ({ { "target", target } })).ok) << "a tool without target refuses one";

    // Live untouched
    EXPECT_EQ (live.rig().toJsonString(), liveRig);
    EXPECT_EQ (live.bindings().toJsonString(), liveBindings);
    EXPECT_EQ (live.commits, 0);
    EXPECT_FALSE (live.rig().getUndoManager().canUndo());

    // Reads with the target see the copy; saved on disk
    const auto rig = call (c, live, "get_rig", args ({ { "target", target } }));
    ASSERT_TRUE (rig.ok);
    EXPECT_TRUE (toJsonLine (rig.result).contains ("\"" + comp + "\""));
    EXPECT_FALSE (toJsonLine (call (c, live, "get_rig").result).contains ("\"" + comp + "\""));
    RigModel saved;
    ASSERT_TRUE (RigModel::loadFromFile (tmp.dir.getChildFile ("data/candidates/brighter/rig.tubarig.json"), saved).wasOk());
    EXPECT_TRUE (saved.findNode (comp).isValid());

    // Live set_param still limited
    r = call (c, live, "set_param", args ({ { "id", "filter" }, { "param", "trim_out" }, { "value", 12.0 } }));
    ASSERT_TRUE (r.ok);
    EXPECT_TRUE (r.result.hasProperty ("limited"));

    // Undo on the candidate undoes the candidate's edit only
    const auto before = live.rig().toJsonString();
    ASSERT_TRUE (call (c, live, "undo", args ({ { "which", "bindings" }, { "target", target } })).ok);
    EXPECT_EQ (live.rig().toJsonString(), before);
    EXPECT_EQ (studio.find ("brighter")->bindings.getTree().getNumChildren(), live.bindings().getTree().getNumChildren());

    // A fresh Studio on the same folder finds it; drop removes it
    {
        Studio again (pathsIn (tmp), 1);
        ASSERT_NE (again.find ("brighter"), nullptr);
        EXPECT_TRUE (again.find ("brighter")->rig.findNode (comp).isValid());
    }
    LiveContext live2 (&studio);
    ASSERT_TRUE (call (c, live2, "drop_candidate", args ({ { "name", "brighter" } })).ok);
    EXPECT_EQ (studio.find ("brighter"), nullptr);
    EXPECT_FALSE (tmp.dir.getChildFile ("data/candidates/brighter").exists());
}

TEST (ControlCandidates, Diff)
{
    TempDir tmp;
    Studio studio (pathsIn (tmp), 1);
    LiveContext live (&studio);
    Controller c;
    ASSERT_TRUE (call (c, live, "create_candidate", args ({ { "name", "a" } })).ok);
    const yup::var target ("candidate:a");
    ASSERT_TRUE (call (c, live, "set_param", args ({ { "id", "filter" }, { "param", "trim_out" }, { "value", -3.0 }, { "target", target } })).ok);
    ASSERT_TRUE (call (c, live, "set_variant", args ({ { "id", "filter" }, { "variant", "OTA" }, { "target", target } })).ok);
    const auto add = call (c, live, "add_block", args ({ { "type", "Reverb" }, { "target", target } }));
    ASSERT_TRUE (call (c, live, "connect", args ({ { "from", "input" }, { "to", add.result["id"] }, { "target", target } })).ok);
    ASSERT_TRUE (call (c, live, "set_binding_settings", args ({ { "id", "lt" }, { "settings", args ({ { "side", "right" } }) }, { "target", target } })).ok);
    ASSERT_TRUE (call (c, live, "delete_blocks", args ({ { "ids", yup::Array<yup::var> { "output" } } })).ok);  // a live edit too

    const auto d = call (c, live, "diff_candidate", args ({ { "name", "a" } }));
    ASSERT_TRUE (d.ok) << d.error;
    const auto text = toJsonLine (d.result);
    const auto* added = d.result["rig"]["added"].getArray();
    ASSERT_NE (added, nullptr);
    ASSERT_EQ (added->size(), 2) << text;  // the reverb, and output (deleted live, still in the candidate)
    const auto* changed = d.result["rig"]["changed"].getArray();
    ASSERT_NE (changed, nullptr);
    ASSERT_EQ (changed->size(), 1) << text;
    const auto& filter = (*changed)[0];
    EXPECT_EQ (filter["id"].toString(), "filter");
    EXPECT_TRUE (filter["variant"].toString().contains ("OTA"));
    EXPECT_EQ (static_cast<double> (filter["params"]["trim_out"]["from"]), 0.0);
    EXPECT_EQ (static_cast<double> (filter["params"]["trim_out"]["to"]), -3.0);
    EXPECT_EQ (d.result["rig"]["cords_added"].getArray()->size(), 2) << text;  // input -> reverb, filter -> output
    ASSERT_EQ (d.result["bindings"]["changed"].getArray()->size(), 1) << text;
    EXPECT_TRUE (toJsonLine (d.result["bindings"]["changed"]).contains ("right"));

    // Against itself: nothing
    ASSERT_TRUE (call (c, live, "create_candidate", args ({ { "name", "b" }, { "from", "candidate:a" } })).ok);
    const auto same = call (c, live, "diff_candidate", args ({ { "name", "b" }, { "against", "candidate:a" } }));
    EXPECT_EQ (same.result["rig"]["added"].getArray()->size(), 0);
    EXPECT_EQ (same.result["rig"]["changed"].getArray()->size(), 0);
    EXPECT_EQ (same.result["bindings"]["changed"].getArray()->size(), 0);
}

// Apply: one undo step in each editor, and undo goes back to live exactly
TEST (ControlCandidates, ApplyIsOneUndoStepAndUndoesToLive)
{
    TempDir tmp;
    Studio studio (pathsIn (tmp), 1);
    LiveContext live (&studio);
    Controller c;
    ASSERT_TRUE (call (c, live, "create_candidate", args ({ { "name", "mix" } })).ok);
    const yup::var target ("candidate:mix");
    for (const auto& p : { "trim_out", "mix", "resonance" })
    {
        const auto r = call (c, live, "set_param", args ({ { "id", "filter" }, { "param", p }, { "value", 3.0 }, { "target", target } }));
        ASSERT_TRUE (r.ok) << p << ": " << r.error;
    }
    ASSERT_TRUE (call (c, live, "add_binding_block", args ({ { "type", "Button" }, { "target", target } })).ok);
    const auto liveRig = live.rig().toJsonString(), liveBindings = live.bindings().toJsonString();

    std::string asked;
    studio.onApplyAsked = [&] (const std::string& n) { asked = n; };
    ASSERT_TRUE (call (c, live, "apply_candidate", args ({ { "name", "mix" } })).ok);
    EXPECT_EQ (asked, "mix");
    EXPECT_EQ (live.rig().toJsonString(), liveRig) << "asking changes nothing";

    ASSERT_TRUE (studio.apply ("mix", live.rig(), live.bindings()));
    EXPECT_EQ (live.rig().toJsonString(), studio.find ("mix")->rig.toJsonString());
    EXPECT_EQ (live.bindings().toJsonString(), studio.find ("mix")->bindings.toJsonString());
    EXPECT_FALSE (studio.find ("mix")->applied.empty());
    ASSERT_TRUE (live.rig().getUndoManager().undo());
    ASSERT_TRUE (live.bindings().getUndoManager().undo());
    EXPECT_EQ (live.rig().toJsonString(), liveRig);
    EXPECT_EQ (live.bindings().toJsonString(), liveBindings);
    EXPECT_FALSE (live.rig().getUndoManager().canUndo());
    EXPECT_FALSE (live.bindings().getUndoManager().canUndo());
}

// References: kept by path and hash, never copied; a missing or changed file is refused
TEST (ControlReferences, RefuseAMissingOrChangedFile)
{
    TempDir tmp;
    Studio studio (pathsIn (tmp), 1);
    LiveContext live (&studio);
    Controller c;
    const auto wav = tmp.dir.getChildFile ("song.wav");
    writeWav (wav, 1.0, 110.0);
    EXPECT_FALSE (call (c, live, "add_reference", args ({ { "path", "relative.wav" } })).ok);
    EXPECT_FALSE (call (c, live, "add_reference", args ({ { "path", tmp.dir.getChildFile ("none.wav").getFullPathName() } })).ok);
    auto r = call (c, live, "add_reference", args ({ { "path", wav.getFullPathName() }, { "name", "song" }, { "from_s", 0.25 }, { "to_s", 0.75 } }));
    ASSERT_TRUE (r.ok) << r.error;
    EXPECT_EQ (r.result["sha256"].toString(), yup::SHA256 (wav).toHexString());
    EXPECT_EQ (tmp.dir.getChildFile ("data").findChildFiles (yup::File::findFiles, true, "*.wav", yup::File::FollowSymlinks::no).size(), 0) << "never copied";

    auto list = call (c, live, "list_references");
    ASSERT_EQ (list.result["references"].getArray()->size(), 1);
    EXPECT_TRUE (static_cast<bool> (list.result["references"][0]["ok"]));
    EXPECT_EQ (static_cast<double> (list.result["references"][0]["to_s"]), 0.75);

    writeWav (wav, 1.0, 220.0);  // same size, other contents
    list = call (c, live, "list_references");
    EXPECT_FALSE (static_cast<bool> (list.result["references"][0]["ok"]));
    EXPECT_TRUE (list.result["references"][0]["problem"].toString().contains ("changed"));
    r = call (c, live, "analyse_reference", args ({ { "name", "song" } }));
    EXPECT_FALSE (r.ok);
    EXPECT_TRUE (r.error.contains ("changed"));

    wav.deleteFile();
    r = call (c, live, "analyse_reference", args ({ { "name", "song" } }));
    EXPECT_FALSE (r.ok);
    EXPECT_TRUE (r.error.contains ("gone"));
    EXPECT_FALSE (call (c, live, "render_candidates", args ({ { "candidates", yup::Array<yup::var> { "live" } }, { "takes", yup::Array<yup::var> { "x" } },
                                                                 { "reference", "song" } }))
                      .ok);
}

// The pool runs at most its cap at once, at low priority; cancelAll kills what runs
TEST (ControlRenderPool, CapAndCancel)
{
    EXPECT_EQ (RenderPool::defaultCap(), std::max (1, yup::SystemStats::getNumCpus() / 2 - 1));
    {
        RenderPool pool (2);
        std::vector<int> ids;
        for (int i = 0; i < 6; ++i)
            ids.push_back (pool.submit ({ "/bin/sleep", "0.2" }));
        EXPECT_TRUE (pool.wait (ids, 20000));
        EXPECT_EQ (pool.peakRunning(), 2);
        for (const int id : ids)
            EXPECT_EQ (pool.status (id).state, RenderPool::State::done);
    }
    {
        RenderPool pool (1);
        // The child runs niced (ps reads the shell's own niceness)
        const int n = pool.submit ({ "/bin/sh", "-c", "/bin/ps -o nice= -p $$" });
        ASSERT_TRUE (pool.wait ({ n }, 10000));
        EXPECT_EQ (yup::String (pool.status (n).output).trim().getIntValue(), 10);

        const int a = pool.submit ({ "/bin/sleep", "30" }), b = pool.submit ({ "/bin/sleep", "30" });
        std::this_thread::sleep_for (std::chrono::milliseconds (200));
        EXPECT_EQ (pool.running(), 1);
        const auto t0 = std::chrono::steady_clock::now();
        pool.cancelAll();
        EXPECT_TRUE (pool.wait ({ a, b }, 5000));
        EXPECT_LT (std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count(), 2.0);
        EXPECT_EQ (pool.status (a).state, RenderPool::State::cancelled);
        EXPECT_EQ (pool.status (b).state, RenderPool::State::cancelled);
        pool.setPaused (true);
        const int c = pool.submit ({ "/bin/sleep", "0" });
        EXPECT_EQ (pool.status (c).state, RenderPool::State::cancelled);
        EXPECT_EQ (pool.status (999).state, RenderPool::State::failed);
    }
}

// compare: identical analyses score 0; a tilted copy scores its tilt
TEST (ControlCompare, ScoreTerms)
{
    yup::var doc;
    ASSERT_TRUE (yup::JSON::parse (R"json({"schema":"tubarig-mix-analysis","bands":{"third_octave":[{"name":"100","weight":1,"valid":true,"tuba":"core"},{"name":"5k","weight":0.5,"valid":true,"tuba":"transient"}],
        "octave":[{"weight":1,"valid":true}]},"spectrum":{"rel_db":[0,0],"dynamics_db":[10,10],"tilt_low_db_per_oct":1,"tilt_high_db_per_oct":-4},
        "loudness":{"range_lu":8,"plr_db":10},"stereo":{"channels":2,"width":0.3,"bands":{"width":[0.3]}},
        "motion":{"bands":[{"depth_at_db":{"1/8":6,"1/4":2}}]},"texture":{"decay":{"count":6,"tail_300ms_db":-20}}})json", doc).wasOk());
    const auto same = mix::compare (doc, doc);
    EXPECT_EQ (same.score, 0.0);
    EXPECT_TRUE (same.skipped.empty());

    yup::var other;
    ASSERT_TRUE (yup::JSON::parse (toJsonLine (doc), other).wasOk());
    auto* rel = other["spectrum"]["rel_db"].getArray();
    (*rel).set (1, 3.0);                                                          // +3 dB at 5k (weight 0.5)
    other["spectrum"].getDynamicObject()->setProperty ("tilt_high_db_per_oct", -3.0);  // +1 dB/oct
    other["loudness"].getDynamicObject()->setProperty ("range_lu", 10.0);          // +2 LU
    other["motion"]["bands"][0]["depth_at_db"].getDynamicObject()->setProperty ("1/8", 10.0);  // +4 dB at 1/8
    other["texture"]["decay"].getDynamicObject()->setProperty ("count", 3);        // too few note ends: no tail term
    const auto c = mix::compare (doc, other);
    EXPECT_NEAR (c.terms.spectrum, std::sqrt (0.5 * 9.0 / 1.5), 1e-9);
    EXPECT_NEAR (c.terms.tilt, 2.0, 1e-9);
    EXPECT_NEAR (c.terms.loudnessRange, 1.0, 1e-9);
    EXPECT_NEAR (c.terms.motion, 0.5 * std::sqrt (16.0 / 2.0), 1e-9);
    EXPECT_EQ (c.terms.tail, 0.0);
    EXPECT_EQ (c.skipped.size(), 1u);
    EXPECT_NEAR (c.score, c.terms.total(), 1e-12);
    EXPECT_EQ (static_cast<double> (mix::toVar (c)["deltas_b_minus_a"]["third_octave"][1]["rel_db"]), 3.0);
}

// render_candidates on two takes: the analyses equal tubarig-render run by hand with the same
// arguments, the WAVs are kept (and capped), scores rank by the mean
TEST (ControlStudio, RenderCandidatesMatchTubarigRenderByHand)
{
    TempDir tmp;
    auto paths = pathsIn (tmp);
    ASSERT_TRUE (yup::File (yup::String (paths.renderer)).existsAsFile()) << paths.renderer;
    Studio studio (paths, 2);
    LiveContext live (&studio);
    Controller c;
    recordTake (live, paths.takes.getChildFile ("2026-12-17 10-00-00"), 2.0, 55.0);
    recordTake (live, paths.takes.getChildFile ("2026-12-17 10-05-00 low"), 2.0, 41.2);

    auto takes = call (c, live, "list_takes");
    ASSERT_EQ (takes.result["takes"].getArray()->size(), 2);
    EXPECT_EQ (takes.result["takes"][0]["take"].toString(), "2026-12-17 10-05-00 low");  // newest first
    ASSERT_TRUE (call (c, live, "get_take", args ({ { "take", "low" } })).ok);

    const auto ref = tmp.dir.getChildFile ("ref.wav");
    writeWav (ref, 3.0, 55.0);
    ASSERT_TRUE (call (c, live, "add_reference", args ({ { "path", ref.getFullPathName() }, { "name", "ref" }, { "tempo_bpm", 120.0 } })).ok);
    const auto refAnalysis = waitJob (studio, live, c, call (c, live, "analyse_reference", args ({ { "name", "ref" } })));
    ASSERT_EQ (refAnalysis["analyses"].getArray()->size(), 1) << toJsonLine (refAnalysis);
    // Analysed once: the unchanged file's analysis is reused
    EXPECT_TRUE (static_cast<bool> (call (c, live, "analyse_reference", args ({ { "name", "ref" } })).result["cached"]));

    ASSERT_TRUE (call (c, live, "create_candidate", args ({ { "name", "darker" } })).ok);
    ASSERT_TRUE (call (c, live, "set_param", args ({ { "id", "filter" }, { "param", "cutoff_hz" }, { "value", 200.0 }, { "target", "candidate:darker" } })).ok);

    const auto result = waitJob (studio, live, c,
                                 call (c, live, "render_candidates", args ({ { "candidates", yup::Array<yup::var> { "darker", "live" } },
                                                                             { "takes", yup::Array<yup::var> { "10-00-00", "low" } },
                                                                             { "reference", "ref" } })));
    const auto* renders = result["renders"].getArray();
    ASSERT_NE (renders, nullptr) << toJsonLine (result);
    ASSERT_EQ (renders->size(), 4) << toJsonLine (result);
    ASSERT_EQ (result["ranking"].getArray()->size(), 2);
    EXPECT_LE (static_cast<double> (result["ranking"][0]["mean_score"]), static_cast<double> (result["ranking"][1]["mean_score"]));
    for (const auto& r : *renders)
    {
        EXPECT_TRUE (yup::File (r["wav"].toString()).existsAsFile());
        for (const char* p : { "spectrogram", "spectrum", "envelopes" })
            EXPECT_TRUE (yup::File (r["pictures"][p].toString()).existsAsFile()) << p;
    }
    const auto first = (*renders)[0];
    const auto wav = capture::readWav (first["wav"].toString().toStdString());
    ASSERT_TRUE (wav.has_value());
    EXPECT_EQ (wav->channels.front().size(), static_cast<std::size_t> (2.0 * 48000.0) / 128 * 128) << "the whole take, sample-aligned";
    EXPECT_EQ (studio.rendersOf ("2026-12-17 10-00-00").size(), 2u);

    // By hand: the same command line, another output
    Studio::RenderSpec spec;
    spec.takeFolder = paths.takes.getChildFile (first["take"].toString()).getFullPathName().toStdString();
    spec.render = true;
    const auto dir = yup::File (first["analysis"].toString()).getParentDirectory();
    spec.rigPath = dir.getChildFile ("rig.tubarig.json").getFullPathName().toStdString();
    spec.bindingsPath = dir.getChildFile ("bindings.tubabind.json").getFullPathName().toStdString();
    spec.label = first["candidate"].toString().toStdString() + " on " + first["take"].toString().toStdString();
    spec.jsonPath = tmp.dir.getChildFile ("byhand.json").getFullPathName().toStdString();
    yup::StringArray argv;
    for (const auto& a : studio.commandFor (spec))
        argv.add (yup::String (a));
    yup::ChildProcess child;
    ASSERT_TRUE (child.start (argv));
    child.readAllProcessOutput();
    ASSERT_EQ (child.getExitCode(), 0u);
    std::string error;
    auto mine = mix::readAnalysisJson (first["analysis"].toString().toStdString(), error);
    auto hand = mix::readAnalysisJson (spec.jsonPath, error);
    ASSERT_FALSE (hand.isVoid()) << error;
    for (auto* d : { &mine, &hand })
    {
        d->getDynamicObject()->removeProperty ("pictures");
        d->getDynamicObject()->removeProperty ("source");
    }
    EXPECT_EQ (toJsonLine (mine), toJsonLine (hand));

    // compare against the reference gives the render's score
    const auto cmp = call (c, live, "compare", args ({ { "a", first["analysis"] }, { "b", "reference:ref" } }));
    ASSERT_TRUE (cmp.ok) << cmp.error;
    EXPECT_EQ (static_cast<double> (cmp.result["score"]), static_cast<double> (first["against_reference"]["score"]));
    EXPECT_TRUE (yup::File (cmp.result["overlay"].toString()).existsAsFile());

    // The WAV cap: the oldest go first
    studio.setWavCap (static_cast<std::int64_t> (yup::File (first["wav"].toString()).getSize()) * 3 / 2);
    const auto again = waitJob (studio, live, c,
                                call (c, live, "render_candidates", args ({ { "candidates", yup::Array<yup::var> { "darker" } },
                                                                            { "takes", yup::Array<yup::var> { "low" } } })));
    int kept = 0;
    for (const auto& f : tmp.dir.getChildFile ("data").findChildFiles (yup::File::findFiles, true, "render.wav", yup::File::FollowSymlinks::no))
        kept += f.existsAsFile() ? 1 : 0;
    EXPECT_EQ (kept, 1);
    EXPECT_TRUE (yup::File (again["renders"][0]["wav"].toString()).existsAsFile()) << "the newest stays";

    // Recording cancels and refuses renders
    studio.setRecording (true);
    const auto refused = call (c, live, "render_candidates", args ({ { "candidates", yup::Array<yup::var> { "live" } }, { "takes", yup::Array<yup::var> { "low" } } }));
    EXPECT_FALSE (refused.ok);
    EXPECT_TRUE (refused.error.contains ("recording"));
    studio.setRecording (false);
}

// A second Output (a metronome or monitor on 3-4) stays out of the analysis unless asked for
TEST (ControlStudio, AnalysesMeasureTheMainOutputUnlessTold)
{
    TempDir tmp;
    auto paths = pathsIn (tmp);
    Studio studio (paths, 2);
    LiveContext live (&studio);
    Controller c;
    const auto monitor = edits::addBlock (live.rig(), "Output", {}, 100, 100);
    edits::setParam (live.rig(), monitor, "first_channel", 2.0f);
    ASSERT_TRUE (edits::connect (live.rig(), "input", 0, monitor, 0));
    edits::setParam (live.rig(), "filter", "cutoff_hz", 150.0f);  // 1-2 dark, 3-4 the dry tone
    const auto folder = paths.takes.getChildFile ("2026-12-17 11-00-00");
    recordTake (live, folder, 2.0, 55.0, 4);
    const auto info = capture::readTakeInfo (folder.getFullPathName().toStdString());
    ASSERT_TRUE (info.has_value());
    ASSERT_EQ (info->heardChannels, (std::vector<int> { 0, 1, 2, 3 }));

    std::string problem, note;
    const auto f = folder.getFullPathName().toStdString();
    EXPECT_EQ (Studio::outputPair (f, "", problem, note), 1);
    EXPECT_EQ (Studio::outputPair (f, "1-2", problem, note), 1);
    EXPECT_EQ (Studio::outputPair (f, "3-4", problem, note), 2);
    EXPECT_TRUE (note.empty());
    EXPECT_EQ (Studio::outputPair (f, "5-6", problem, note), 0);
    EXPECT_TRUE (yup::String (problem).contains ("1-2, 3-4")) << problem;
    EXPECT_EQ (Studio::outputPair (f, "2-3", problem, note), 0);

    Studio::RenderSpec spec;
    spec.pair = 2;
    const auto argv = studio.commandFor (spec);
    EXPECT_NE (std::find (argv.begin(), argv.end(), "--pair"), argv.end());
    spec.pair = 1;
    const auto argv1 = studio.commandFor (spec);
    EXPECT_EQ (std::find (argv1.begin(), argv1.end(), "--pair"), argv1.end());

    const auto main = waitJob (studio, live, c, call (c, live, "analyse_take", args ({ { "take", "11-00-00" } })));
    const auto metro = waitJob (studio, live, c, call (c, live, "analyse_take", args ({ { "take", "11-00-00" }, { "output", "3-4" } })));
    ASSERT_EQ (main["analyses"].getArray()->size(), 1);
    ASSERT_EQ (metro["analyses"].getArray()->size(), 1);
    EXPECT_NE (main["analyses"][0]["analysis"].toString(), metro["analyses"][0]["analysis"].toString());
    // 1-2 is the low-passed main mix: far less level an octave up (the 110 Hz harmonic) than 3-4
    std::string error;
    const auto docMain = mix::readAnalysisJson (main["analyses"][0]["analysis"].toString().toStdString(), error);
    const auto docMetro = mix::readAnalysisJson (metro["analyses"][0]["analysis"].toString().toStdString(), error);
    const auto level = [] (const yup::var& doc, const char* band)
    {
        const auto& bands = doc["bands"]["third_octave"];
        for (int i = 0; i < bands.size(); ++i)
            if (bands[i]["name"].toString() == band)
                return static_cast<double> (doc["spectrum"]["level_db"][i]) - static_cast<double> (doc["spectrum"]["level_db"][i - 3]);
        return 0.0;
    };
    EXPECT_LT (level (docMain, "400"), level (docMetro, "400") - 6.0) << toJsonLine (main["analyses"][0]["summary"]);
    EXPECT_FALSE (call (c, live, "analyse_take", args ({ { "take", "11-00-00" }, { "output", "5-6" } })).ok);
    EXPECT_FALSE (call (c, live, "render_candidates", args ({ { "candidates", yup::Array<yup::var> { "live" } }, { "takes", yup::Array<yup::var> { "11-00-00" } },
                                                               { "output", "7-8" } }))
                      .ok);
}

// measure_blocks: every block's own meters over a replay. The numbers match the take's signal,
// the default rig is the take's own, and a candidate shows where a moved gain went
TEST (ControlStudio, MeasureBlocksFollowsGainThroughTheRig)
{
    TempDir tmp;
    auto paths = pathsIn (tmp);
    ASSERT_TRUE (yup::File (yup::String (paths.renderer)).existsAsFile()) << paths.renderer;
    Studio studio (paths, 2);
    LiveContext live (&studio);
    Controller c;
    // input -> gain (named) -> compressor -> filter -> output
    const auto gain = edits::addBlock (live.rig(), "Gain", {}, 0, 20), comp = edits::addBlock (live.rig(), "Compressor", "Clean", 0, 30);
    ASSERT_TRUE (edits::insertOnCord (live.rig(), gain, 0));
    int toFilter = -1;
    const auto cords = edits::cords (live.rig());
    for (std::size_t i = 0; i < cords.size(); ++i)
        if (cords[i].getProperty (ids::to).toString() == "filter")
            toFilter = static_cast<int> (i);
    ASSERT_TRUE (edits::insertOnCord (live.rig(), comp, toFilter));
    edits::setName (live.rig(), gain, "boost");
    edits::setParam (live.rig(), comp, "threshold_db", -30.0f);
    recordTake (live, paths.takes.getChildFile ("2026-12-29 10-00-00"), 2.0, 55.0);

    const auto block = [] (const yup::var& r, const std::string& id)
    {
        if (const auto* list = r["blocks"].getArray())
            for (const auto& b : *list)
                if (b["id"].toString() == yup::String (id))
                    return b;
        return yup::var();
    };
    const auto has = [] (const yup::var& list, const std::string& id)
    {
        for (int i = 0; i < list.size(); ++i)
            if (list[i].toString() == yup::String (id))
                return true;
        return false;
    };

    // The live rig moves on; the take keeps its own
    edits::setParam (live.rig(), gain, "gain_db", -40.0f);
    const auto own = waitJob (studio, live, c, call (c, live, "measure_blocks", args ({ { "take", "10-00-00" } })));
    ASSERT_NE (own["blocks"].getArray(), nullptr) << toJsonLine (own);
    EXPECT_TRUE (static_cast<bool> (own["same_as_recorded"]));
    EXPECT_EQ (own["blocks"].size(), 5);
    EXPECT_EQ (own["over_0_db"].size(), 0);
    const auto g = block (own, gain);
    EXPECT_EQ (g["name"].toString(), "boost");
    // 0.3 (sin x + 0.3 sin 2x), on for 0.35 s of every 0.5 s
    double peak = 0.0;
    for (int i = 0; i < 10000; ++i)
        peak = std::max (peak, 0.3 * std::abs (std::sin (2.0 * M_PI * i / 10000.0) + 0.3 * std::sin (4.0 * M_PI * i / 10000.0)));
    const auto raw = block (own, "input");  // before its 20 Hz high-pass, which overshoots at the notes' edges
    EXPECT_NEAR (static_cast<double> (raw["in"]["peak_db"]), 20.0 * std::log10 (peak), 0.05);
    EXPECT_EQ (static_cast<double> (raw["out"]["peak_db"]), static_cast<double> (g["in"]["peak_db"]));
    EXPECT_NEAR (static_cast<double> (raw["in"]["rms_db"]), 10.0 * std::log10 (0.09 * (0.5 + 0.045) * 0.7), 0.3);
    const auto squeezed = block (own, comp)["gain_reduction"];
    EXPECT_GT (static_cast<double> (squeezed["max_db"]), 1.0) << toJsonLine (own);
    EXPECT_GT (static_cast<double> (squeezed["working_percent"]), 30.0);
    EXPECT_LE (static_cast<double> (squeezed["mean_db"]), static_cast<double> (squeezed["max_db"]));
    EXPECT_FALSE (g.hasProperty ("gain_reduction"));

    // As live: 40 dB down after the gain. Only the blocks asked for
    const auto quiet = waitJob (studio, live, c, call (c, live, "measure_blocks", args ({ { "take", "10-00-00" }, { "as", "live" }, { "blocks", yup::Array<yup::var> { yup::String (gain), "ghost" } } })));
    ASSERT_EQ (quiet["blocks"].size(), 1) << toJsonLine (quiet);
    EXPECT_FALSE (static_cast<bool> (quiet["same_as_recorded"]));
    EXPECT_EQ (quiet["not_in_that_rig"][0].toString(), "ghost");
    EXPECT_NEAR (static_cast<double> (quiet["blocks"][0]["out"]["peak_db"]), static_cast<double> (g["in"]["peak_db"]) - 40.0, 0.1);

    // A candidate that moves gain into the compressor's In trim: that block's input goes over
    ASSERT_TRUE (call (c, live, "create_candidate", args ({ { "name", "moved" }, { "from", "take:10-00-00" } })).ok);
    ASSERT_TRUE (call (c, live, "set_param", args ({ { "id", yup::String (comp) }, { "param", "trim_in" }, { "value", 12.0 }, { "target", "candidate:moved" } })).ok);
    const auto moved = waitJob (studio, live, c, call (c, live, "measure_blocks", args ({ { "take", "10-00-00" }, { "as", "candidate:moved" }, { "from_s", 1.0 }, { "to_s", 1.6 } })));
    EXPECT_TRUE (has (moved["over_0_db"], comp)) << toJsonLine (moved);
    EXPECT_FALSE (has (moved["over_0_db"], gain));
    const double over = static_cast<double> (block (moved, comp)["in"]["first_over_0_db_s"]);
    EXPECT_GE (over, 1.0);
    EXPECT_LT (over, 1.6);
    EXPECT_FALSE (block (moved, gain)["in"].hasProperty ("first_over_0_db_s"));

    EXPECT_FALSE (call (c, live, "measure_blocks", args ({ { "take", "10-00-00" }, { "as", "candidate:none" } })).ok);
    EXPECT_FALSE (call (c, live, "measure_blocks", args ({ { "take", "10-00-00" }, { "as", "moved" } })).ok) << "candidate: is needed";
    EXPECT_FALSE (call (c, live, "measure_blocks", args ({ { "take", "nope" } })).ok);
    EXPECT_FALSE (call (c, live, "measure_blocks", args ({ { "take", "10-00-00" }, { "from_s", 2.0 }, { "to_s", 1.0 } })).ok);
    const auto beyond = waitJob (studio, live, c, call (c, live, "measure_blocks", args ({ { "take", "10-00-00" }, { "from_s", 60.0 } })));
    EXPECT_EQ (beyond["failed"].size(), 1) << toJsonLine (beyond);
}

// The renders' own process runs the rig's plugins (cli/OfflinePlugins), here one every Mac has; one it
// can't run is named in the reply
TEST (ControlStudio, RendersHearPlugins)
{
    TempDir tmp;
    auto paths = pathsIn (tmp);
    ASSERT_TRUE (yup::File (yup::String (paths.renderer)).existsAsFile()) << paths.renderer;
    Studio studio (paths, 2);
    LiveContext live (&studio);
    Controller c;
    const auto id = edits::addBlock (live.rig(), "Plugin", {}, 0, 20);
    ASSERT_TRUE (edits::insertOnCord (live.rig(), id, 0));
    edits::setFile (live.rig(), id, "plugin", "plugin:au|aufx/dely/appl|Apple|AUDelay|");
    PluginControl mix;
    mix.id = "0";
    mix.name = "Dry/Wet Mix";
    ASSERT_TRUE (edits::addPluginControl (live.rig(), id, mix, 1.0f));  // only the echoes, 1 s late
    recordTake (live, paths.takes.getChildFile ("2026-12-31 10-00-00"), 2.0, 220.0);  // no plugins in this process: dry

    const auto level = [&id] (const yup::var& r)
    {
        for (const auto& b : *r["blocks"].getArray())
            if (b["id"].toString() == yup::String (id))
                return b["out"]["peak_db"].isVoid() ? -200.0 : static_cast<double> (b["out"]["peak_db"]);  // nothing: silent
        return 1000.0;
    };
    const auto before = waitJob (studio, live, c, call (c, live, "measure_blocks", args ({ { "take", "10-00-00" }, { "to_s", 0.9 } })));
    const auto after = waitJob (studio, live, c, call (c, live, "measure_blocks", args ({ { "take", "10-00-00" }, { "from_s", 1.0 } })));
    ASSERT_NE (before["blocks"].getArray(), nullptr) << toJsonLine (before);
    ASSERT_NE (after["blocks"].getArray(), nullptr) << toJsonLine (after);
    EXPECT_GT (level (after), -20.0);
    ASSERT_EQ (before["notes"].size(), 1) << toJsonLine (before);
#if TUBARIG_RENDER_HOSTS_PLUGINS
    EXPECT_LT (level (before), -60.0) << "the echoes only, from the first sample";
    EXPECT_TRUE (before["notes"][0].toString().startsWith ("it runs plugins"));
#else
    EXPECT_GT (level (before), -20.0) << toJsonLine (before);
    EXPECT_TRUE (before["notes"][0].toString().endsWith ("no plugins run here")) << toJsonLine (before);
#endif

    // A plugin that isn't installed
    edits::setFile (live.rig(), id, "plugin", "plugin:au|aufx/none/none|Nobody|Nothing|");
    ASSERT_TRUE (call (c, live, "create_candidate", args ({ { "name", "gone" } })).ok);
    const auto r = waitJob (studio, live, c, call (c, live, "render_candidates", args ({ { "candidates", yup::Array<yup::var> { "gone" } }, { "takes", yup::Array<yup::var> { "10-00-00" } } })));
    ASSERT_EQ (r["renders"].size(), 1) << toJsonLine (r);
    ASSERT_EQ (r["renders"][0]["notes"].size(), 1) << toJsonLine (r);
    EXPECT_TRUE (r["renders"][0]["notes"][0].toString().startsWith ("Plugin block " + yup::String (id)));
}
