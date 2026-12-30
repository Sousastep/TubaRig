// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

// Reference mixing for the agent (PLAN_CAPTURE §4-5, 12e): takes, references, candidates (named
// copies of the rig and bindings the agent edits instead of the live ones), offline renders in a
// pool of child processes, analyses and their comparison. The tools are Studio::handle's; the
// edit tools reach a candidate through onCandidate (`target: "candidate:<name>"`).

#include "engine/control/ControlHandler.h"
#include "engine/control/RenderPool.h"

#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace tubarig::control
{

/** A candidate: a rig and bindings the agent edits, saved in candidates/<name>/ (rig.tubarig.json,
    bindings.tubabind.json, candidate.json) so it outlives the app. */
struct Candidate
{
    std::string name, from, notes, created, applied;  // applied: when the human made it live
    RigModel rig;
    BindingModel bindings;
    yup::File folder;
    int revision = 0;  // bumped by every edit (the app's read-only view follows it)

    bool save() const;
};

class Studio
{
public:
    struct Paths
    {
        yup::File data;       // Application Support/TubaRig: candidates/, analyses/, references.json
        yup::File takes;      // the takes folder
        std::string renderer; // tubarig-render (absolute)
        std::string rendererNote;  // e.g. "the Release tubarig-render isn't built: renders use Debug"
        std::string presets;  // --presets for replays ("" = the CLI's default)
    };

    /** Release tubarig-render beside the build tree if it is there, else Debug (with a note). */
    static std::pair<std::string, std::string> defaultRenderer();
    /** 2 GB of kept render WAVs in all; the oldest go first (PLAN_CAPTURE §4, the human's answer). */
    static constexpr std::int64_t defaultWavCapBytes = std::int64_t (2) << 30;

    explicit Studio (Paths paths, int poolCap = RenderPool::defaultCap(), int niceness = 10);
    ~Studio();

    /** The tools Studio answers (list_takes ... apply_candidate, get_job). */
    static bool handles (const yup::String& tool);
    /** Main thread. `live` is the app's (or a test's) context: the live rig and bindings. */
    Reply handle (const yup::String& tool, const yup::var& args, Context& live);
    /** An edit tool (or get_rig / get_bindings) on a candidate (`target`: "candidate:<name>"). */
    Reply onCandidate (const yup::String& target, const yup::String& tool, const yup::var& args);

    /** Recording started (true): cancel every render and refuse new ones until it stops. */
    void setRecording (bool recording);

    /** Waits (any thread, never the message thread) until job `id` finished or timeoutMs. */
    bool waitForJob (int id, int timeoutMs) const;

    // ==== For the app
    Candidate* find (const std::string& name);
    std::vector<std::string> candidateNames();
    /** Makes it live: one undo step in each editor (edits::replaceAll / bedits::replaceAll), and
        records when. The caller commits both. False if there's no such candidate. */
    bool apply (const std::string& name, RigModel& liveRig, BindingModel& liveBindings);
    /** Kept renders of a take (the Takes window's A/B): candidate name -> render WAV. */
    std::vector<std::pair<std::string, yup::File>> rendersOf (const std::string& takeFolderName);

    /** show_candidate: name ("" = back to live). The app shows it read-only. */
    std::function<void (const std::string& name)> onShow;
    /** show_candidate with `take`: replay that take with A/B's B on the candidate's render. */
    std::function<void (const std::string& name, const std::string& take)> onPlay;
    /** apply_candidate: the app asks the human (a dialog), then calls apply(). */
    std::function<void (const std::string& name)> onApplyAsked;
    /** A candidate was edited, created or dropped (the app's view follows). Main thread. */
    std::function<void (const std::string& name)> onCandidateChanged;

    RenderPool& getPool() noexcept { return pool; }
    const Paths& getPaths() const noexcept { return paths; }
    /** The human chose another takes folder. Main thread. */
    void setTakesFolder (const yup::File& folder) { paths.takes = folder; }
    void setWavCap (std::int64_t bytes) noexcept { wavCap = bytes; }

    /** The analysis tubarig-render command line (tests compare against it run by hand). */
    struct RenderSpec
    {
        std::string takeFolder, rigPath, bindingsPath;  // rig/bindings empty: heard.wav
        bool render = false;
        double from = 0.0, to = -1.0, bpm = 0.0;
        std::string blocksPath;  // measure_blocks: --blocks instead of --analyse
        int pair = 1;  // the heard channels' pair analysed (--pair): outputPair()
        std::string label, jsonPath, keepWav, overlay;
    };
    std::vector<std::string> commandFor (const RenderSpec& spec) const;
    /** Which pair of a take's heard channels (its Output blocks' pairs, sorted) is device
        outputs `output` ("1-2", "3-4", ...; "" = 1-2, else the lowest the take has, noted).
        0 and problem set if the take has none such. */
    static int outputPair (const std::string& takeFolder, const std::string& output, std::string& problem, std::string& note);

private:
    struct CandidateSlot
    {
        std::unique_ptr<Candidate> candidate;
        std::unique_ptr<Controller> controller;
        std::unique_ptr<Context> context;
    };
    struct Output
    {
        std::string candidate, take, json, wav;  // candidate "" for a plain analysis
        int poolId = 0;
    };
    struct Task
    {
        std::string kind;  // analyse / render / measure
        std::vector<std::string> blocks;  // measure: only these (empty: all)
        std::vector<Output> outputs;
        std::string reference;  // its analysis JSON, for scores
        std::string referenceName;
        std::vector<std::string> notes;
        yup::var result;        // once finished and composed
    };

    void loadCandidates();
    CandidateSlot* slot (const std::string& name);
    std::string uniqueTakeFolder (const std::string& take, std::string& problem) const;
    std::string candidateFiles (const std::string& which, Context& live, const yup::File& into, std::string& problem);
    void enforceWavCap();
    Reply startTask (Task task);
    Reply jobResult (int id);

    Reply listTakes();
    Reply getTake (const yup::var& args);
    Reply addReference (const yup::var& args);
    Reply listReferences();
    Reply analyseTake (const yup::var& args, Context& live);
    Reply measureBlocks (const yup::var& args, Context& live);
    Reply measured (const Task& task, yup::var reply);
    Reply analyseReference (const yup::var& args);
    Reply compareTool (const yup::var& args);
    Reply createCandidate (const yup::var& args, Context& live);
    Reply listCandidates (Context& live);
    Reply diffCandidate (const yup::var& args, Context& live);
    Reply dropCandidate (const yup::var& args);
    Reply renderCandidates (const yup::var& args, Context& live);
    Reply showCandidate (const yup::var& args);
    Reply applyCandidate (const yup::var& args);

    Paths paths;
    RenderPool pool;
    std::map<std::string, CandidateSlot> candidates;
    bool loaded = false;
    mutable std::mutex taskLock;  // tasks: the message thread and waiters
    std::map<int, Task> tasks;
    int nextTask = 1;
    std::int64_t wavCap = defaultWavCapBytes;
    bool recording = false;
};

/** References (decision 9): a path, an optional region and tempo, a name and the file's
    SHA-256, kept in references.json; the file is never copied. */
struct Reference
{
    std::string name, path, sha256;
    double from = 0.0, to = -1.0, bpm = 0.0;
    std::int64_t bytes = 0;
};
std::vector<Reference> readReferences (const yup::File& dataDir);
/** "" if the file is there and unchanged; else why not. */
std::string checkReference (const Reference& r);

} // namespace tubarig::control
