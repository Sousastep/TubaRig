// SPDX-License-Identifier: GPL-2.0-or-later
#include "engine/control/Studio.h"

#include "engine/analysis/mix/Compare.h"
#include "engine/bindings/BindingEdits.h"
#include "engine/capture/TakeFormat.h"
#include "engine/graph/RigEdits.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cmath>
#include <set>

namespace tubarig::control
{

namespace
{
using yup::var;

std::string text (const var& args, const char* key) { return args.getProperty (key, var()).toString().toStdString(); }

double numberArg (const var& args, const char* key, double fallback)
{
    const auto v = args.getProperty (key, var());
    return v.isInt() || v.isInt64() || v.isDouble() ? static_cast<double> (v) : fallback;
}

var strings (const std::vector<std::string>& list)
{
    yup::Array<var> a;
    for (const auto& s : list)
        a.add (yup::String (s));
    return a;
}

std::vector<std::string> stringList (const var& v)
{
    std::vector<std::string> out;
    if (const auto* a = v.getArray())
        for (const auto& x : *a)
            out.push_back (x.toString().toStdString());
    else if (v.isString() && v.toString().isNotEmpty())
        out.push_back (v.toString().toStdString());
    return out;
}

var rounded (double v, double step = 0.01) { return std::isfinite (v) ? var (std::round (v / step) * step) : var(); }

/** Letters, digits, space, - _ . only, 1..40 characters: it names a folder. */
bool validName (const std::string& name)
{
    if (name.empty() || name.size() > 40 || name.front() == '.' || name.front() == ' ')
        return false;
    for (const char c : name)
        if (! (std::isalnum (static_cast<unsigned char> (c)) || c == ' ' || c == '-' || c == '_' || c == '.'))
            return false;
    return true;
}

/** For file names: anything but letters, digits, - _ . becomes -. */
std::string slug (const std::string& s)
{
    std::string out;
    for (const char c : s)
        out += std::isalnum (static_cast<unsigned char> (c)) || c == '-' || c == '_' || c == '.' ? c : '-';
    return out;
}

std::string regionSuffix (double from, double to)
{
    if (from <= 0.0 && to < 0.0)
        return {};
    char b[64];
    if (to >= 0.0)
        std::snprintf (b, sizeof (b), "_%.1f-%.1f", from, to);
    else
        std::snprintf (b, sizeof (b), "_%.1f-end", from);
    return b;
}

std::string now() { return yup::Time::getCurrentTime().toISO8601 (true).toStdString(); }

/** Pictures beside an analysis JSON, as absolute paths. */
var picturesOf (const std::string& jsonPath, const var& doc)
{
    auto p = object();
    const auto dir = yup::File (yup::String (jsonPath)).getParentDirectory();
    for (const char* k : { "spectrogram", "spectrum", "envelopes" })
        if (const auto name = doc["pictures"][k].toString(); name.isNotEmpty())
            set (p, k, dir.getChildFile (name).getFullPathName());
    return p;
}

/** A few headline numbers of an analysis, for the agent to read before the pictures. */
var summaryOf (const var& doc)
{
    auto s = object();
    set (s, "label", doc["source"]["label"]);
    set (s, "seconds", doc["source"]["seconds"]);
    set (s, "tempo_bpm", doc["tempo"]["bpm"]);
    set (s, "integrated_lufs", doc["loudness"]["integrated_lufs"]);
    set (s, "loudness_range_lu", doc["loudness"]["range_lu"]);
    set (s, "true_peak_dbtp", doc["loudness"]["true_peak_dbtp"]);
    set (s, "plr_db", doc["loudness"]["plr_db"]);
    set (s, "tilt_low_db_per_oct", doc["spectrum"]["tilt_low_db_per_oct"]);
    set (s, "tilt_high_db_per_oct", doc["spectrum"]["tilt_high_db_per_oct"]);
    set (s, "width", doc["stereo"]["width"]);
    set (s, "channels", doc["stereo"]["channels"]);
    set (s, "median_f0_hz", doc["texture"]["median_f0_hz"]);
    set (s, "sub_octave_db", doc["texture"]["sub_octave_db"]);
    set (s, "flatness_db", doc["texture"]["flatness_db"]);
    set (s, "decay", doc["texture"]["decay"]);
    set (s, "transients_per_beat", doc["motion"]["transients"]["per_beat"]);
    if (const auto* peaks = doc["motion"]["broadband"]["peaks"].getArray(); peaks != nullptr && ! peaks->isEmpty())
        set (s, "strongest_motion", peaks->getFirst());
    return s;
}

/** The candidate's own context: its models; edits save it, nothing is compiled or flashed. */
class CandidateContext final : public Context
{
public:
    CandidateContext (Candidate& c, std::function<void()> changed) : candidate (c), onChanged (std::move (changed)) {}
    RigModel& rig() override { return candidate.rig; }
    BindingModel& bindings() override { return candidate.bindings; }
    var status() const override
    {
        auto r = object();
        set (r, "candidate", yup::String (candidate.name));
        return r;
    }
    std::vector<MeterInfo> meters() const override { return {}; }
    void committed (const EditReport&) override
    {
        ++candidate.revision;
        candidate.save();
        if (onChanged)
            onChanged();
    }

private:
    Candidate& candidate;
    std::function<void()> onChanged;
};

constexpr const char* rigFile = "rig.tubarig.json";
constexpr const char* bindingsFile = "bindings.tubabind.json";
} // namespace

//==============================================================================
bool Candidate::save() const
{
    folder.createDirectory();
    auto meta = object();
    set (meta, "name", yup::String (name));
    set (meta, "from", yup::String (from));
    set (meta, "notes", yup::String (notes));
    set (meta, "created", yup::String (created));
    if (! applied.empty())
        set (meta, "applied", yup::String (applied));
    return rig.saveToFile (folder.getChildFile (rigFile)).wasOk() && bindings.saveToFile (folder.getChildFile (bindingsFile)).wasOk()
        && folder.getChildFile ("candidate.json").replaceWithText (toJsonLine (meta, true));
}

//==============================================================================
std::vector<Reference> readReferences (const yup::File& dataDir)
{
    std::vector<Reference> out;
    var doc;
    if (yup::JSON::parse (dataDir.getChildFile ("references.json").loadFileAsString(), doc).failed())
        return out;
    if (const auto* list = doc["references"].getArray())
        for (const auto& e : *list)
        {
            Reference r;
            r.name = e["name"].toString().toStdString();
            r.path = e["path"].toString().toStdString();
            r.sha256 = e["sha256"].toString().toStdString();
            r.from = numberArg (e, "from_s", 0.0);
            r.to = numberArg (e, "to_s", -1.0);
            r.bpm = numberArg (e, "tempo_bpm", 0.0);
            r.bytes = static_cast<std::int64_t> (numberArg (e, "bytes", 0.0));
            out.push_back (r);
        }
    return out;
}

namespace
{
bool writeReferences (const yup::File& dataDir, const std::vector<Reference>& refs)
{
    yup::Array<var> list;
    for (const auto& r : refs)
    {
        auto e = object();
        set (e, "name", yup::String (r.name));
        set (e, "path", yup::String (r.path));
        set (e, "sha256", yup::String (r.sha256));
        set (e, "bytes", static_cast<yup::int64> (r.bytes));
        set (e, "from_s", r.from);
        if (r.to >= 0.0)
            set (e, "to_s", r.to);
        if (r.bpm > 0.0)
            set (e, "tempo_bpm", r.bpm);
        list.add (e);
    }
    auto doc = object();
    set (doc, "references", list);
    dataDir.createDirectory();
    return dataDir.getChildFile ("references.json").replaceWithText (toJsonLine (doc, true));
}

var referenceVar (const Reference& r)
{
    auto e = object();
    set (e, "name", yup::String (r.name));
    set (e, "path", yup::String (r.path));
    set (e, "from_s", r.from);
    if (r.to >= 0.0)
        set (e, "to_s", r.to);
    if (r.bpm > 0.0)
        set (e, "tempo_bpm", r.bpm);
    set (e, "sha256", yup::String (r.sha256));
    return e;
}
} // namespace

std::string checkReference (const Reference& r)
{
    const yup::File f { yup::String (r.path) };
    if (! f.existsAsFile())
        return "the file is gone: " + r.path + " (add_reference it again where it is now)";
    if (f.getSize() != r.bytes || yup::SHA256 (f).toHexString().toStdString() != r.sha256)
        return "the file changed since it was added: " + r.path + " (add_reference it again to accept the new contents)";
    return {};
}

//==============================================================================
std::pair<std::string, std::string> Studio::defaultRenderer()
{
#ifdef TUBARIG_BUILD_DIR
    const yup::File build { TUBARIG_BUILD_DIR };
    const auto release = build.getChildFile ("Release/tubarig-render");
    if (release.existsAsFile())
        return { release.getFullPathName().toStdString(), {} };
    if (const auto ninja = build.getChildFile ("tubarig-render"); ninja.existsAsFile())  // the rtsan build (Ninja)
        return { ninja.getFullPathName().toStdString(), {} };
    const auto debug = build.getChildFile ("Debug/tubarig-render");
    if (debug.existsAsFile())
        return { debug.getFullPathName().toStdString(),
                 "The Release tubarig-render isn't built (just build builds it): renders use the Debug one, about 7x slower." };
    return { {}, "No tubarig-render in " + build.getFullPathName().toStdString() + ": run just build." };
#else
    return { {}, "No build tree known: renders are unavailable." };
#endif
}

Studio::Studio (Paths p, int poolCap)
    : paths (std::move (p))
    , pool (poolCap)
{
}

Studio::~Studio() = default;

bool Studio::handles (const yup::String& tool)
{
    static const std::set<yup::String> mine { "list_takes", "get_take", "add_reference", "list_references", "analyse_take", "measure_blocks",
                                              "analyse_reference", "compare", "create_candidate", "list_candidates", "diff_candidate",
                                              "drop_candidate", "render_candidates", "get_job", "show_candidate", "apply_candidate" };
    return mine.count (tool) != 0;
}

void Studio::setRecording (bool r)
{
    recording = r;
    pool.setPaused (r);
    if (r)
        pool.cancelAll();
}

bool Studio::waitForJob (int id, int timeoutMs) const
{
    std::vector<int> ids;
    {
        std::lock_guard<std::mutex> g (taskLock);
        const auto it = tasks.find (id);
        if (it == tasks.end())
            return true;
        for (const auto& o : it->second.outputs)
            ids.push_back (o.poolId);
    }
    return pool.wait (ids, timeoutMs);
}

//==============================================================================
void Studio::loadCandidates()
{
    if (loaded)
        return;
    loaded = true;
    const auto dir = paths.data.getChildFile ("candidates");
    if (! dir.isDirectory())
        return;
    for (const auto& f : dir.findChildFiles (yup::File::findDirectories, false))
    {
        auto c = std::make_unique<Candidate>();
        c->folder = f;
        c->name = f.getFileName().toStdString();
        var meta;
        if (yup::JSON::parse (f.getChildFile ("candidate.json").loadFileAsString(), meta).wasOk())
        {
            c->from = meta["from"].toString().toStdString();
            c->notes = meta["notes"].toString().toStdString();
            c->created = meta["created"].toString().toStdString();
            c->applied = meta["applied"].toString().toStdString();
        }
        if (RigModel::loadFromFile (f.getChildFile (rigFile), c->rig).failed()
            || BindingModel::loadFromFile (f.getChildFile (bindingsFile), c->bindings).failed())
            continue;
        c->rig.getUndoManager().clear();
        c->bindings.getUndoManager().clear();
        const auto name = c->name;
        CandidateSlot s;
        s.candidate = std::move (c);
        candidates[name] = std::move (s);
    }
    for (auto& [name, s] : candidates)
    {
        s.controller = std::make_unique<Controller>();
        s.controller->limitRises = false;
        const auto n = name;
        s.context = std::make_unique<CandidateContext> (*s.candidate, [this, n] { if (onCandidateChanged) onCandidateChanged (n); });
    }
}

Studio::CandidateSlot* Studio::slot (const std::string& name)
{
    loadCandidates();
    const auto it = candidates.find (name);
    return it != candidates.end() ? &it->second : nullptr;
}

Candidate* Studio::find (const std::string& name)
{
    auto* s = slot (name);
    return s != nullptr ? s->candidate.get() : nullptr;
}

std::vector<std::string> Studio::candidateNames()
{
    loadCandidates();
    std::vector<std::string> names;
    for (const auto& [n, s] : candidates)
        names.push_back (n);
    return names;
}

bool Studio::apply (const std::string& name, RigModel& liveRig, BindingModel& liveBindings)
{
    auto* c = find (name);
    if (c == nullptr)
        return false;
    edits::replaceAll (liveRig, c->rig.getTree().clone(), "Apply candidate " + name);
    bedits::replaceAll (liveBindings, c->bindings.getTree().clone(), "Apply candidate " + name);
    c->applied = now();
    c->save();
    return true;
}

std::vector<std::pair<std::string, yup::File>> Studio::rendersOf (const std::string& takeFolderName)
{
    std::vector<std::pair<std::string, yup::File>> out;
    const auto dir = paths.data.getChildFile ("candidates");
    for (const auto& name : candidateNames())
    {
        const auto wav = dir.getChildFile (yup::String (name)).getChildFile ("renders").getChildFile (yup::String (slug (takeFolderName))).getChildFile ("render.wav");
        if (wav.existsAsFile())
            out.push_back ({ name, wav });
    }
    const auto live = paths.data.getChildFile ("renders/live").getChildFile (yup::String (slug (takeFolderName))).getChildFile ("render.wav");
    if (live.existsAsFile())
        out.push_back ({ "live (as rendered)", live });
    return out;
}

Reply Studio::onCandidate (const yup::String& target, const yup::String& tool, const yup::var& args)
{
    if (! target.startsWith ("candidate:"))
        return Reply::failure ("target: \"live\" or \"candidate:<name>\".");
    const auto name = target.fromFirstOccurrenceOf ("candidate:", false, false).toStdString();
    auto* s = slot (name);
    if (s == nullptr)
        return Reply::failure (yup::String ("No candidate \"" + name + "\" (list_candidates; create_candidate makes one)."));
    // The same tool, without target, on the copy
    auto stripped = var (new yup::DynamicObject());
    if (auto* o = args.getDynamicObject())
        for (const auto& p : o->getProperties())
            if (p.name.toString() != "target")
                stripped.getDynamicObject()->setProperty (p.name, p.value);
    auto reply = s->controller->handle (tool, stripped, *s->context);
    if (reply.ok && reply.result.getDynamicObject() != nullptr)
        set (reply.result, "target", target);
    return reply;
}

//==============================================================================
std::string Studio::uniqueTakeFolder (const std::string& take, std::string& problem) const
{
    if (take.empty())
    {
        problem = "Name a take (list_takes).";
        return {};
    }
    std::vector<std::string> matches;
    if (! paths.takes.isDirectory())
    {
        problem = "No takes yet (the human records them with Rec).";
        return {};
    }
    for (const auto& f : paths.takes.findChildFiles (yup::File::findDirectories, false))
    {
        const auto name = f.getFileName().toStdString();
        if (name == take)
            return f.getFullPathName().toStdString();
        if (name.rfind (take, 0) == 0 || name.find (take) != std::string::npos)
            matches.push_back (f.getFullPathName().toStdString());
    }
    if (matches.size() == 1)
        return matches.front();
    problem = matches.empty() ? "No take \"" + take + "\" (list_takes)." : "\"" + take + "\" matches several takes: give its whole name.";
    return {};
}

std::vector<std::string> Studio::commandFor (const RenderSpec& spec) const
{
    std::vector<std::string> a { paths.renderer };
    if (spec.blocksPath.empty())
        a.insert (a.end(), { "--analyse", spec.jsonPath, "--take", spec.takeFolder });
    else
        a.insert (a.end(), { "--take", spec.takeFolder, "--blocks", spec.blocksPath });
    if (spec.render && spec.blocksPath.empty())
        a.push_back ("--render");
    if (! spec.rigPath.empty())
        a.insert (a.end(), { "--rig", spec.rigPath });
    if (! spec.bindingsPath.empty())
        a.insert (a.end(), { "--bindings", spec.bindingsPath });
    if (spec.from > 0.0)
        a.insert (a.end(), { "--from", std::to_string (spec.from) });
    if (spec.to >= 0.0)
        a.insert (a.end(), { "--to", std::to_string (spec.to) });
    if (spec.bpm > 0.0)
        a.insert (a.end(), { "--tempo", std::to_string (spec.bpm) });
    if (! spec.label.empty())
        a.insert (a.end(), { "--label", spec.label });
    if (! spec.keepWav.empty())
        a.insert (a.end(), { "--keep", spec.keepWav });
    if (! spec.overlay.empty())
        a.insert (a.end(), { "--overlay", spec.overlay });
    if (spec.pair != 1)
        a.insert (a.end(), { "--pair", std::to_string (spec.pair) });
    if (! paths.presets.empty() && spec.render)
        a.insert (a.end(), { "--presets", paths.presets });
    return a;
}

/** Writes the rig and bindings a render uses into `into` (a snapshot: later edits don't reach a
    render in flight). which: "live" or a candidate's name. Returns its label, or "" (problem). */
std::string Studio::candidateFiles (const std::string& which, Context& live, const yup::File& into, std::string& problem)
{
    into.createDirectory();
    const auto rig = into.getChildFile (rigFile), bindings = into.getChildFile (bindingsFile);
    if (which == "live")
    {
        if (live.rig().saveToFile (rig).failed() || live.bindings().saveToFile (bindings).failed())
            problem = "couldn't write the live rig into " + into.getFullPathName().toStdString();
        return problem.empty() ? "live" : std::string();
    }
    auto* c = find (which);
    if (c == nullptr)
    {
        problem = "No candidate \"" + which + "\" (list_candidates).";
        return {};
    }
    if (c->rig.saveToFile (rig).failed() || c->bindings.saveToFile (bindings).failed())
        problem = "couldn't write " + into.getFullPathName().toStdString();
    return problem.empty() ? which : std::string();
}

void Studio::enforceWavCap()
{
    std::vector<yup::File> wavs;
    for (const auto& root : { paths.data.getChildFile ("candidates"), paths.data.getChildFile ("renders") })
        if (root.isDirectory())
            for (const auto& f : root.findChildFiles (yup::File::findFiles, true, "render.wav", yup::File::FollowSymlinks::no))  // deletes: only in here
                wavs.push_back (f);
    std::sort (wavs.begin(), wavs.end(), [] (const yup::File& a, const yup::File& b) { return a.getLastModificationTime() < b.getLastModificationTime(); });
    std::int64_t total = 0;
    for (const auto& f : wavs)
        total += f.getSize();
    for (const auto& f : wavs)
    {
        if (total <= wavCap)
            break;
        total -= f.getSize();
        f.deleteFile();
    }
}

Reply Studio::startTask (Task task)
{
    if (recording)
        return Reply::failure ("TubaRig is recording a take: renders wait until Rec stops (and recording cancelled any that ran).");
    if (paths.renderer.empty())
        return Reply::failure (yup::String (paths.rendererNote));
    int id = 0;
    {
        std::lock_guard<std::mutex> g (taskLock);
        id = nextTask++;
        tasks[id] = task;
    }
    return jobResult (id);
}

/** What a render said about plugins and scripts it couldn't run (Engine::getPluginProblems). */
static std::vector<std::string> pluginNotes (const std::string& output)
{
    std::vector<std::string> notes;
    for (const auto& line : yup::StringArray::fromLines (yup::String::fromUTF8 (output.c_str())))
        if (const auto text = line.fromFirstOccurrenceOf ("note: ", false, false); text.startsWith ("Plugin block ") || text.startsWith ("Script block "))
            notes.push_back (text.toStdString());
    return notes;
}

Reply Studio::jobResult (int id)
{
    Task task;
    {
        std::lock_guard<std::mutex> g (taskLock);
        const auto it = tasks.find (id);
        if (it == tasks.end())
            return Reply::failure (yup::String ("No job " + std::to_string (id) + "."));
        task = it->second;
    }
    if (! task.result.isVoid())
        return Reply::success (task.result);

    auto r = object();
    set (r, "job", id);
    int done = 0, failed = 0, cancelled = 0;
    yup::Array<var> failures;
    for (const auto& o : task.outputs)
    {
        const auto s = pool.status (o.poolId);
        if (s.state == RenderPool::State::done)
            ++done;
        else if (s.state == RenderPool::State::failed)
        {
            ++failed;
            auto e = object();
            set (e, "candidate", yup::String (o.candidate));
            set (e, "take", yup::String (o.take));
            auto out = s.output;
            if (out.size() > 600)
                out = "..." + out.substr (out.size() - 600);
            set (e, "output", yup::String (out));
            failures.add (e);
        }
        else if (s.state == RenderPool::State::cancelled)
            ++cancelled;
    }
    const int total = static_cast<int> (task.outputs.size());
    if (done + failed + cancelled < total)
    {
        set (r, "pending", true);
        set (r, "finished", done + failed + cancelled);
        set (r, "of", total);
        set (r, "running", pool.running());
        set (r, "note", "Still rendering: call get_job with this job (it waits up to 10 s for it).");
        return Reply::success (r);
    }
    set (r, "pending", false);
    if (! task.notes.empty())
        set (r, "notes", strings (task.notes));
    if (cancelled > 0)
        set (r, "cancelled", cancelled);
    if (! failures.isEmpty())
        set (r, "failed", failures);
    if (! paths.rendererNote.empty())
        set (r, "renderer_note", yup::String (paths.rendererNote));

    if (task.kind == "measure")
    {
        auto reply = measured (task, r);
        if (reply.ok)
        {
            std::lock_guard<std::mutex> g (taskLock);
            tasks[id].result = reply.result;
        }
        return reply;
    }

    // Compose: each output's analysis (and its score against the reference)
    std::string error;
    const auto reference = task.reference.empty() ? var() : mix::readAnalysisJson (task.reference, error);
    std::map<std::string, std::vector<std::pair<std::string, double>>> scores;  // candidate -> (take, score)
    yup::Array<var> results;
    for (const auto& o : task.outputs)
    {
        if (pool.status (o.poolId).state != RenderPool::State::done)
            continue;
        std::string e;
        const auto doc = mix::readAnalysisJson (o.json, e);
        if (doc.isVoid())
            continue;
        auto x = object();
        if (! o.candidate.empty())
            set (x, "candidate", yup::String (o.candidate));
        set (x, "take", yup::String (o.take));
        set (x, "analysis", yup::String (o.json));
        set (x, "pictures", picturesOf (o.json, doc));
        if (! o.wav.empty())
            set (x, "wav", yup::String (o.wav));
        set (x, "summary", summaryOf (doc));
        if (const auto notes = pluginNotes (pool.status (o.poolId).output); ! notes.empty())
            set (x, "notes", strings (notes));
        if (! reference.isVoid())
        {
            const auto c = mix::compare (doc, reference);
            auto cmp = object();
            set (cmp, "score", rounded (c.score));
            set (cmp, "terms", mix::toVar (c)["terms"]);
            if (! c.flags.empty())
                set (cmp, "flags", strings (c.flags));
            set (x, "against_reference", cmp);
            scores[o.candidate].push_back ({ o.take, c.score });
        }
        results.add (x);
    }
    set (r, task.kind == "render" ? "renders" : "analyses", results);
    if (! reference.isVoid() && task.kind == "render")
    {
        // Rank by the mean over the takes; show the worst too (the human's answer)
        std::vector<std::pair<double, var>> ranked;
        for (const auto& [cand, list] : scores)
        {
            double sum = 0.0;
            std::pair<std::string, double> worst { "", -1.0 };
            for (const auto& [take, s] : list)
            {
                sum += s;
                if (s > worst.second)
                    worst = { take, s };
            }
            const double mean = sum / static_cast<double> (list.size());
            auto e = object();
            set (e, "candidate", yup::String (cand));
            set (e, "mean_score", rounded (mean));
            set (e, "worst_take", yup::String (worst.first));
            set (e, "worst_score", rounded (worst.second));
            set (e, "takes", static_cast<int> (list.size()));
            ranked.push_back ({ mean, e });
        }
        std::sort (ranked.begin(), ranked.end(), [] (const auto& a, const auto& b) { return a.first < b.first; });
        yup::Array<var> ranking;
        for (const auto& [m, e] : ranked)
            ranking.add (e);
        set (r, "ranking", ranking);
        set (r, "reference", yup::String (task.referenceName));
        set (r, "score_note", "Lower is closer to the reference (a distance in dB). Ranked by the mean over the takes.");
    }
    if (task.kind == "render")
        set (r, "listen", "The human can A/B each render against the live rig on replay: show_candidate with name and take.");
    {
        std::lock_guard<std::mutex> g (taskLock);
        tasks[id].result = r;
    }
    return Reply::success (r);
}

//==============================================================================
Reply Studio::handle (const yup::String& tool, const yup::var& args, Context& live)
{
    if (tool == "list_takes")
        return listTakes();
    if (tool == "get_take")
        return getTake (args);
    if (tool == "add_reference")
        return addReference (args);
    if (tool == "list_references")
        return listReferences();
    if (tool == "analyse_take")
        return analyseTake (args, live);
    if (tool == "measure_blocks")
        return measureBlocks (args, live);
    if (tool == "analyse_reference")
        return analyseReference (args);
    if (tool == "compare")
        return compareTool (args);
    if (tool == "create_candidate")
        return createCandidate (args, live);
    if (tool == "list_candidates")
        return listCandidates (live);
    if (tool == "diff_candidate")
        return diffCandidate (args, live);
    if (tool == "drop_candidate")
        return dropCandidate (args);
    if (tool == "render_candidates")
        return renderCandidates (args, live);
    if (tool == "get_job")
        return jobResult (static_cast<int> (numberArg (args, "job", 0.0)));
    if (tool == "show_candidate")
        return showCandidate (args);
    if (tool == "apply_candidate")
        return applyCandidate (args);
    return Reply::failure ("Unknown tool: " + tool);
}

//==============================================================================
Reply Studio::listTakes()
{
    if (! paths.takes.isDirectory())
        paths.takes.createDirectory();
    if (! paths.takes.isDirectory())
        return Reply::failure ("The takes folder isn't there (is its drive connected?): " + paths.takes.getFullPathName());
    auto folders = paths.takes.findChildFiles (yup::File::findDirectories, false);
    std::sort (folders.begin(), folders.end(), [] (const yup::File& a, const yup::File& b) { return a.getFileName() > b.getFileName(); });
    yup::Array<var> list;
    for (const auto& f : folders)
    {
        const auto info = capture::readTakeInfo (f.getFullPathName().toStdString());
        if (! info)
            continue;
        auto e = object();
        set (e, "take", f.getFileName());
        if (! info->name.empty())
            set (e, "name", yup::String (info->name));
        set (e, "seconds", rounded (info->seconds, 0.1));
        std::int64_t bytes = 0;
        for (const auto& file : f.findChildFiles (yup::File::findFiles, true))
            bytes += file.getSize();
        set (e, "megabytes", rounded (static_cast<double> (bytes) / 1.0e6, 0.1));
        set (e, "tempo_bpm", info->bpm);
        set (e, "sample_rate", info->sampleRate);
        set (e, "heard", info->heard);
        if (info->damaged)
            set (e, "damaged", yup::String (info->damage.empty() ? "yes" : info->damage));
        if (! info->complete)
            set (e, "complete", false);
        set (e, "manual_edits", static_cast<int> (info->manualEdits));
        set (e, "build", yup::String (info->build));
        if (! info->notes.empty())
            set (e, "notes", yup::String (info->notes));
        list.add (e);
    }
    auto r = object();
    set (r, "takes", list);
    set (r, "folder", paths.takes.getFullPathName());
    return Reply::success (r);
}

Reply Studio::getTake (const var& args)
{
    std::string problem;
    const auto folder = uniqueTakeFolder (text (args, "take"), problem);
    if (folder.empty())
        return Reply::failure (yup::String (problem));
    const auto info = capture::readTakeInfo (folder);
    if (! info)
        return Reply::failure (yup::String ("Can't read " + folder + "/take.json."));
    auto r = object();
    const yup::File dir { yup::String (folder) };
    set (r, "take", dir.getFileName());
    set (r, "folder", yup::String (folder));
    set (r, "name", yup::String (info->name));
    set (r, "notes", yup::String (info->notes));
    set (r, "started", yup::String (info->started));
    set (r, "seconds", rounded (info->seconds, 0.01));
    set (r, "sample_rate", info->sampleRate);
    set (r, "max_block", info->maxBlock);
    set (r, "tempo_bpm", info->bpm);
    set (r, "beats_per_bar", info->beatsPerBar);
    set (r, "link", info->link);
    set (r, "fresh", info->fresh);
    set (r, "heard", info->heard);
    set (r, "damaged", info->damaged);
    if (! info->damage.empty())
        set (r, "damage", yup::String (info->damage));
    set (r, "manual_edits", static_cast<int> (info->manualEdits));
    set (r, "graph_actions", static_cast<int> (info->graphActions));
    set (r, "build", yup::String (info->build));
    set (r, "git", yup::String (info->gitHash));
    // Its rig and bindings at the start, in brief
    RigModel rig;
    if (RigModel::loadFromFile (dir.getChildFile (rigFile), rig).wasOk())
    {
        yup::Array<var> blocks;
        for (int i = 0; i < rig.getTree().getNumChildren(); ++i)
            if (const auto n = rig.getTree().getChild (i); n.getType() == ids::Node)
                blocks.add (n.getProperty (ids::id).toString() + " (" + n.getProperty (ids::type).toString()
                            + (n.hasProperty (ids::variant) ? " " + n.getProperty (ids::variant).toString() : yup::String()) + ")");
        set (r, "rig_name", rig.getTree().getProperty (ids::name));
        set (r, "rig_blocks", blocks);
    }
    set (r, "note", "Replay uses the current rig unless told otherwise; create_candidate from \"take:<take>\" copies the take's own rig and bindings.");
    return Reply::success (r);
}

//==============================================================================
Reply Studio::addReference (const var& args)
{
    const auto path = text (args, "path");
    const yup::File f = yup::File::isAbsolutePath (yup::String (path)) ? yup::File (yup::String (path)) : yup::File();
    if (path.empty() || f == yup::File())
        return Reply::failure ("Give the reference's absolute path.");
    if (! f.existsAsFile())
        return Reply::failure (yup::String ("No file at " + path + "."));
    const auto ext = f.getFileExtension().toLowerCase();
    if (ext != ".wav" && ext != ".aif" && ext != ".aiff" && ext != ".caf" && ext != ".m4a" && ext != ".mp3")
        return Reply::failure ("A reference is a WAV or AIFF (also CAF, M4A, MP3).");
    Reference ref;
    ref.path = f.getFullPathName().toStdString();
    ref.name = text (args, "name");
    if (ref.name.empty())
        ref.name = f.getFileNameWithoutExtension().toStdString();
    if (! validName (ref.name))
        return Reply::failure ("A name is 1-40 letters, digits, spaces, - _ or .");
    ref.from = std::max (0.0, numberArg (args, "from_s", 0.0));
    ref.to = numberArg (args, "to_s", -1.0);
    if (ref.to >= 0.0 && ref.to <= ref.from)
        return Reply::failure ("to_s must be after from_s.");
    ref.bpm = numberArg (args, "tempo_bpm", 0.0);
    ref.bytes = f.getSize();
    ref.sha256 = yup::SHA256 (f).toHexString().toStdString();
    auto refs = readReferences (paths.data);
    bool replaced = false;
    for (auto& r : refs)
        if (r.name == ref.name)
        {
            r = ref;
            replaced = true;
        }
    if (! replaced)
        refs.push_back (ref);
    if (! writeReferences (paths.data, refs))
        return Reply::failure ("Couldn't write references.json.");
    auto r = referenceVar (ref);
    set (r, replaced ? "replaced" : "added", true);
    set (r, "note", "Only the path, region and hash are kept: the file stays where it is.");
    return Reply::success (r);
}

Reply Studio::listReferences()
{
    yup::Array<var> list;
    for (const auto& ref : readReferences (paths.data))
    {
        auto e = referenceVar (ref);
        const auto problem = checkReference (ref);
        set (e, "ok", problem.empty());
        if (! problem.empty())
            set (e, "problem", yup::String (problem));
        list.add (e);
    }
    auto r = object();
    set (r, "references", list);
    return Reply::success (r);
}

Reply Studio::analyseReference (const var& args)
{
    const auto name = text (args, "name");
    const auto refs = readReferences (paths.data);
    const auto it = std::find_if (refs.begin(), refs.end(), [&] (const Reference& r) { return r.name == name; });
    if (it == refs.end())
        return Reply::failure (yup::String ("No reference \"" + name + "\" (list_references; add_reference adds one)."));
    if (const auto problem = checkReference (*it); ! problem.empty())
        return Reply::failure (yup::String (problem));
    const auto dir = paths.data.getChildFile ("analyses");
    dir.createDirectory();
    const auto json = dir.getChildFile (yup::String ("ref-" + slug (name) + "-" + it->sha256.substr (0, 8) + regionSuffix (it->from, it->to) + ".json"));
    // The reference is unchanged (hash): an earlier analysis of it stands
    if (json.existsAsFile() && ! static_cast<bool> (args.getProperty ("again", false)))
    {
        std::string e;
        const auto doc = mix::readAnalysisJson (json.getFullPathName().toStdString(), e);
        if (! doc.isVoid())
        {
            auto r = object();
            set (r, "pending", false);
            set (r, "analysis", json.getFullPathName());
            set (r, "pictures", picturesOf (json.getFullPathName().toStdString(), doc));
            set (r, "summary", summaryOf (doc));
            set (r, "cached", true);
            return Reply::success (r);
        }
    }
    std::vector<std::string> a { paths.renderer, "--analyse", json.getFullPathName().toStdString(), "--in", it->path, "--label", name };
    if (it->from > 0.0)
        a.insert (a.end(), { "--from", std::to_string (it->from) });
    if (it->to >= 0.0)
        a.insert (a.end(), { "--to", std::to_string (it->to) });
    const double bpm = numberArg (args, "tempo_bpm", it->bpm);
    if (bpm > 0.0)
        a.insert (a.end(), { "--tempo", std::to_string (bpm) });
    if (recording || paths.renderer.empty())
        return startTask ({});  // its refusal
    Task task;
    task.kind = "analyse";
    Output o;
    o.take = "reference:" + name;
    o.json = json.getFullPathName().toStdString();
    o.poolId = pool.submit (a);
    task.outputs.push_back (o);
    return startTask (task);
}

int Studio::outputPair (const std::string& takeFolder, const std::string& output, std::string& problem, std::string& note)
{
    const auto info = capture::readTakeInfo (takeFolder);
    const auto take = yup::File (yup::String (takeFolder)).getFileName().toStdString();
    if (! info)
    {
        problem = "Can't read " + take + "'s take.json.";
        return 0;
    }
    // Its heard channels: the Output blocks' pairs (hardware channels from 0), sorted
    std::vector<int> hw = info->heardChannels;
    if (hw.empty())
        hw = { 0, 1 };
    const auto name = [] (int first) { return std::to_string (first + 1) + "-" + std::to_string (first + 2); };
    std::string have;
    for (std::size_t i = 0; i + 1 < hw.size(); i += 2)
        have += (have.empty() ? "" : ", ") + name (hw[i]);
    int first = 0;
    if (! output.empty())
    {
        const auto v = yup::String (output);
        const int a = v.upToFirstOccurrenceOf ("-", false, false).trim().getIntValue();
        const int b = v.containsChar ('-') ? v.fromFirstOccurrenceOf ("-", false, false).trim().getIntValue() : a + 1;
        if (a < 1 || a % 2 == 0 || b != a + 1)
        {
            problem = "output: a pair of device outputs as an Output block names it (\"1-2\", \"3-4\", ...).";
            return 0;
        }
        first = a - 1;
    }
    for (std::size_t i = 0; i + 1 < hw.size(); i += 2)
        if (hw[i] == first)
            return static_cast<int> (i / 2) + 1;
    if (output.empty())
    {
        note = take + " has no Output on 1-2: analysed " + name (hw.front()) + " (its outputs: " + have + ")";
        return 1;
    }
    problem = take + " recorded no Output on " + name (first) + " (its outputs: " + have + ").";
    return 0;
}

Reply Studio::analyseTake (const var& args, Context& live)
{
    std::string problem;
    const auto folder = uniqueTakeFolder (text (args, "take"), problem);
    if (folder.empty())
        return Reply::failure (yup::String (problem));
    const auto takeName = yup::File (yup::String (folder)).getFileName().toStdString();
    auto as = text (args, "as");
    if (as.empty())
        as = "heard";
    const double from = std::max (0.0, numberArg (args, "from_s", 0.0)), to = numberArg (args, "to_s", -1.0);
    const auto dir = paths.data.getChildFile ("analyses");
    dir.createDirectory();

    RenderSpec spec;
    spec.takeFolder = folder;
    spec.from = from;
    spec.to = to;
    spec.bpm = numberArg (args, "tempo_bpm", 0.0);
    std::string pairNote;
    const auto output = text (args, "output");
    spec.pair = outputPair (folder, output, problem, pairNote);
    if (spec.pair == 0)
        return Reply::failure (yup::String (problem));
    const auto outSuffix = output.empty() || output == "1-2" ? std::string() : "_out" + slug (output);
    std::string who = "heard";
    if (as == "heard")
    {
        const auto info = capture::readTakeInfo (folder);
        if (info && ! info->heard)
            return Reply::failure ("That take has no heard.wav: analyse it as \"live\" (rendered with the current rig).");
    }
    else
    {
        who = as.rfind ("candidate:", 0) == 0 ? as.substr (10) : as;
        if (who != "live" && find (who) == nullptr)
            return Reply::failure (yup::String ("as: \"heard\", \"live\" or \"candidate:<name>\" (no candidate \"" + who + "\")."));
        const auto snap = dir.getChildFile (yup::String ("rigs-" + slug (who) + "-" + std::to_string (yup::Time::currentTimeMillis())));
        if (candidateFiles (who, live, snap, problem).empty())
            return Reply::failure (yup::String (problem));
        spec.render = true;
        spec.rigPath = snap.getChildFile (rigFile).getFullPathName().toStdString();
        spec.bindingsPath = snap.getChildFile (bindingsFile).getFullPathName().toStdString();
    }
    spec.label = takeName + (who == "heard" ? std::string() : " (" + who + ")");
    spec.jsonPath = dir.getChildFile (yup::String ("take-" + slug (takeName) + "-" + slug (who) + regionSuffix (from, to) + outSuffix + ".json"))
                        .getFullPathName().toStdString();
    if (recording || paths.renderer.empty())
        return startTask ({});
    Task task;
    task.kind = "analyse";
    if (! pairNote.empty())
        task.notes.push_back (pairNote);
    Output o;
    o.take = takeName;
    o.json = spec.jsonPath;
    o.poolId = pool.submit (commandFor (spec));
    task.outputs.push_back (o);
    return startTask (task);
}

Reply Studio::measureBlocks (const var& args, Context& live)
{
    std::string problem;
    const auto folder = uniqueTakeFolder (text (args, "take"), problem);
    if (folder.empty())
        return Reply::failure (yup::String (problem));
    const auto takeName = yup::File (yup::String (folder)).getFileName().toStdString();
    auto who = text (args, "as");
    if (who.empty())
        who = "take";
    const bool isCandidate = who.rfind ("candidate:", 0) == 0;
    if (isCandidate)
        who = who.substr (10);
    if (isCandidate ? find (who) == nullptr : who != "take" && who != "live")
        return Reply::failure (yup::String ("as: \"take\", \"live\" or \"candidate:<name>\" (no candidate \"" + who + "\")."));
    RenderSpec spec;
    spec.takeFolder = folder;
    spec.render = true;
    spec.from = std::max (0.0, numberArg (args, "from_s", 0.0));
    spec.to = numberArg (args, "to_s", -1.0);
    if (spec.to >= 0.0 && spec.to <= spec.from)
        return Reply::failure ("to_s must be after from_s.");
    if (recording || paths.renderer.empty())
        return startTask ({});  // its refusal

    const auto dir = paths.data.getChildFile ("analyses");
    dir.createDirectory();
    if (isCandidate || who == "live")
    {
        const auto snap = dir.getChildFile (yup::String ("rigs-" + slug (who) + "-" + std::to_string (yup::Time::currentTimeMillis())));
        if (candidateFiles (who, live, snap, problem).empty())
            return Reply::failure (yup::String (problem));
        spec.rigPath = snap.getChildFile (rigFile).getFullPathName().toStdString();
        spec.bindingsPath = snap.getChildFile (bindingsFile).getFullPathName().toStdString();
    }
    spec.blocksPath = dir.getChildFile (yup::String ("blocks-" + slug (takeName) + "-" + (isCandidate ? "candidate-" : "") + slug (who) + regionSuffix (spec.from, spec.to) + ".json"))
                          .getFullPathName().toStdString();
    Task task;
    task.kind = "measure";
    task.blocks = stringList (args.getProperty ("blocks", var()));
    Output o;
    o.candidate = (isCandidate ? "candidate:" : "") + who;
    o.take = takeName;
    o.json = spec.blocksPath;
    o.poolId = pool.submit (commandFor (spec));
    task.outputs.push_back (o);
    return startTask (task);
}

/** A finished measure_blocks: the file's contents, with only the blocks asked for. */
Reply Studio::measured (const Task& task, var reply)
{
    const auto& o = task.outputs.front();
    set (reply, "take", yup::String (o.take));
    set (reply, "as", yup::String (o.candidate));
    if (pool.status (o.poolId).state != RenderPool::State::done)
        return Reply::success (reply);
    var doc;
    if (yup::JSON::parse (yup::File (yup::String (o.json)).loadFileAsString(), doc).failed() || doc["blocks"].getArray() == nullptr)
        return Reply::failure (yup::String ("Can't read the measurements in " + o.json + "."));
    set (reply, "file", yup::String (o.json));
    for (const char* key : { "from_s", "to_s", "same_as_recorded", "notes", "over_0_db" })
        set (reply, key, doc[key]);
    yup::Array<var> blocks;
    std::set<std::string> missing (task.blocks.begin(), task.blocks.end());
    for (const auto& b : *doc["blocks"].getArray())
    {
        const auto id = b["id"].toString().toStdString();
        if (task.blocks.empty() || missing.erase (id) > 0)
            blocks.add (b);
    }
    set (reply, "blocks", blocks);
    if (! missing.empty())
        set (reply, "not_in_that_rig", strings ({ missing.begin(), missing.end() }));
    return Reply::success (reply);
}

Reply Studio::compareTool (const var& args)
{
    // An analysis path, or reference:<name> (its latest analysis)
    auto resolve = [&] (const std::string& what, std::string& error) -> std::string
    {
        if (what.rfind ("reference:", 0) == 0)
        {
            const auto name = what.substr (10);
            const auto refs = readReferences (paths.data);
            const auto it = std::find_if (refs.begin(), refs.end(), [&] (const Reference& r) { return r.name == name; });
            if (it == refs.end())
            {
                error = "No reference \"" + name + "\".";
                return {};
            }
            if (const auto problem = checkReference (*it); ! problem.empty())
            {
                error = problem;
                return {};
            }
            const auto f = paths.data.getChildFile ("analyses").getChildFile (
                yup::String ("ref-" + slug (name) + "-" + it->sha256.substr (0, 8) + regionSuffix (it->from, it->to) + ".json"));
            if (! f.existsAsFile())
            {
                error = "Reference \"" + name + "\" isn't analysed yet: analyse_reference first.";
                return {};
            }
            return f.getFullPathName().toStdString();
        }
        return what;
    };
    std::string error;
    const auto pa = resolve (text (args, "a"), error);
    if (pa.empty())
        return Reply::failure (yup::String (error.empty() ? "Give a (an analysis path)." : error));
    const auto pb = resolve (text (args, "b"), error);
    if (pb.empty())
        return Reply::failure (yup::String (error.empty() ? "Give b (an analysis path, or reference:<name>)." : error));
    const auto a = mix::readAnalysisJson (pa, error);
    if (a.isVoid())
        return Reply::failure (yup::String (error));
    const auto b = mix::readAnalysisJson (pb, error);
    if (b.isVoid())
        return Reply::failure (yup::String (error));
    auto r = mix::toVar (mix::compare (a, b));
    const auto stem = [] (const std::string& p) { return yup::File (yup::String (p)).getFileNameWithoutExtension().toStdString(); };
    const auto png = paths.data.getChildFile ("analyses").getChildFile (yup::String ("compare-" + stem (pa) + "-vs-" + stem (pb) + ".png"));
    if (mix::writeOverlayPng (pa, pb, png.getFullPathName().toStdString(), error))
        set (r, "overlay", png.getFullPathName());
    else
        set (r, "overlay_error", yup::String (error));
    set (r, "a", yup::String (pa));
    set (r, "b", yup::String (pb));
    set (r, "note", "Deltas are b - a (how far a would move to match b). Score: lower is closer; see terms. The overlay PNG shows both spectra, each against its own loudness.");
    return Reply::success (r);
}

//==============================================================================
Reply Studio::createCandidate (const var& args, Context& live)
{
    const auto name = text (args, "name");
    if (! validName (name) || name == "live")
        return Reply::failure ("A candidate's name is 1-40 letters, digits, spaces, - _ or . (not \"live\").");
    if (slot (name) != nullptr)
        return Reply::failure (yup::String ("There's a candidate \"" + name + "\" already (drop_candidate it, or pick another name)."));
    auto from = text (args, "from");
    if (from.empty())
        from = "live";
    auto c = std::make_unique<Candidate>();
    c->name = name;
    c->from = from;
    c->notes = text (args, "notes");
    c->created = now();
    c->folder = paths.data.getChildFile ("candidates").getChildFile (yup::String (name));
    yup::String rigJson, bindingsJson;
    if (from == "live")
    {
        rigJson = live.rig().toJsonString();
        bindingsJson = live.bindings().toJsonString();
    }
    else if (from.rfind ("take:", 0) == 0)
    {
        std::string problem;
        const auto folder = uniqueTakeFolder (from.substr (5), problem);
        if (folder.empty())
            return Reply::failure (yup::String (problem));
        const yup::File dir { yup::String (folder) };
        rigJson = dir.getChildFile (rigFile).loadFileAsString();
        bindingsJson = dir.getChildFile (bindingsFile).loadFileAsString();
    }
    else if (from.rfind ("candidate:", 0) == 0)
    {
        auto* other = find (from.substr (10));
        if (other == nullptr)
            return Reply::failure (yup::String ("No candidate \"" + from.substr (10) + "\"."));
        rigJson = other->rig.toJsonString();
        bindingsJson = other->bindings.toJsonString();
    }
    else
        return Reply::failure ("from: \"live\", \"take:<take>\" or \"candidate:<name>\".");
    if (const auto r = RigModel::fromJsonString (rigJson, c->rig); r.failed())
        return Reply::failure ("Couldn't read that rig: " + r.getErrorMessage());
    if (const auto r = BindingModel::fromJsonString (bindingsJson, c->bindings); r.failed())
        return Reply::failure ("Couldn't read those bindings: " + r.getErrorMessage());
    c->rig.getUndoManager().clear();
    c->bindings.getUndoManager().clear();
    if (! c->save())
        return Reply::failure (yup::String ("Couldn't write " + c->folder.getFullPathName().toStdString() + "."));
    CandidateSlot s;
    s.candidate = std::move (c);
    s.controller = std::make_unique<Controller>();
    s.controller->limitRises = false;
    s.context = std::make_unique<CandidateContext> (*s.candidate, [this, name] { if (onCandidateChanged) onCandidateChanged (name); });
    candidates[name] = std::move (s);
    if (onCandidateChanged)
        onCandidateChanged (name);
    auto r = object();
    set (r, "candidate", yup::String (name));
    set (r, "from", yup::String (from));
    set (r, "target", yup::String ("candidate:" + name));
    set (r, "note", "Edit it with the edit tools and target \"candidate:" + yup::String (name)
                        + "\" (nothing is heard or compiled; the 6 dB rise limit doesn't apply). get_rig / get_bindings read it with the same target.");
    return Reply::success (r);
}

Reply Studio::listCandidates (Context& live)
{
    yup::Array<var> list;
    for (const auto& name : candidateNames())
    {
        auto* c = find (name);
        auto e = object();
        set (e, "name", yup::String (name));
        set (e, "from", yup::String (c->from));
        set (e, "created", yup::String (c->created));
        if (! c->notes.empty())
            set (e, "notes", yup::String (c->notes));
        if (! c->applied.empty())
            set (e, "applied", yup::String (c->applied));
        const auto d = diffModels (live.rig(), live.bindings(), c->rig, c->bindings);
        auto count = [&] (const char* side, const char* key) { const auto* a = d[side][key].getArray(); return a != nullptr ? a->size() : 0; };
        set (e, "vs_live", yup::String (std::to_string (count ("rig", "added")) + " added, " + std::to_string (count ("rig", "removed")) + " removed, "
                                        + std::to_string (count ("rig", "changed")) + " changed blocks; "
                                        + std::to_string (count ("bindings", "added") + count ("bindings", "removed") + count ("bindings", "changed"))
                                        + " binding blocks differ"));
        yup::Array<var> renders;
        if (const auto dir = c->folder.getChildFile ("renders"); dir.isDirectory())
            for (const auto& f : dir.findChildFiles (yup::File::findDirectories, false))
                renders.add (f.getFileName());
        set (e, "rendered_takes", renders);
        list.add (e);
    }
    auto r = object();
    set (r, "candidates", list);
    return Reply::success (r);
}

Reply Studio::diffCandidate (const var& args, Context& live)
{
    const auto name = text (args, "name");
    auto* c = find (name);
    if (c == nullptr)
        return Reply::failure (yup::String ("No candidate \"" + name + "\" (list_candidates)."));
    auto against = text (args, "against");
    if (against.empty() || against == "live")
    {
        auto r = diffModels (live.rig(), live.bindings(), c->rig, c->bindings);
        set (r, "against", "live");
        return Reply::success (r);
    }
    auto* other = find (against.rfind ("candidate:", 0) == 0 ? against.substr (10) : against);
    if (other == nullptr)
        return Reply::failure (yup::String ("against: \"live\" or \"candidate:<name>\"."));
    auto r = diffModels (other->rig, other->bindings, c->rig, c->bindings);
    set (r, "against", yup::String (against));
    return Reply::success (r);
}

Reply Studio::dropCandidate (const var& args)
{
    const auto name = text (args, "name");
    auto* s = slot (name);
    if (s == nullptr)
        return Reply::failure (yup::String ("No candidate \"" + name + "\"."));
    const auto folder = s->candidate->folder;
    candidates.erase (name);
    folder.deleteRecursively();
    if (onCandidateChanged)
        onCandidateChanged (name);
    auto r = object();
    set (r, "dropped", yup::String (name));
    return Reply::success (r);
}

Reply Studio::renderCandidates (const var& args, Context& live)
{
    auto names = stringList (args.getProperty ("candidates", var()));
    const auto takes = stringList (args.getProperty ("takes", var()));
    if (names.empty() || takes.empty())
        return Reply::failure ("Give candidates (names, or \"live\") and takes (list_takes).");
    for (auto& n : names)
        if (n.rfind ("candidate:", 0) == 0)
            n = n.substr (10);
    std::string problem;
    std::vector<std::string> folders;
    for (const auto& t : takes)
    {
        const auto f = uniqueTakeFolder (t, problem);
        if (f.empty())
            return Reply::failure (yup::String (problem));
        folders.push_back (f);
    }
    Task task;
    task.kind = "render";
    // Scores against a reference's analysis, if one is named
    if (const auto ref = text (args, "reference"); ! ref.empty())
    {
        const auto refs = readReferences (paths.data);
        const auto it = std::find_if (refs.begin(), refs.end(), [&] (const Reference& r) { return r.name == ref; });
        if (it == refs.end())
            return Reply::failure (yup::String ("No reference \"" + ref + "\"."));
        if (const auto p = checkReference (*it); ! p.empty())
            return Reply::failure (yup::String (p));
        const auto f = paths.data.getChildFile ("analyses").getChildFile (
            yup::String ("ref-" + slug (ref) + "-" + it->sha256.substr (0, 8) + regionSuffix (it->from, it->to) + ".json"));
        if (! f.existsAsFile())
            return Reply::failure (yup::String ("Reference \"" + ref + "\" isn't analysed yet: analyse_reference first."));
        task.reference = f.getFullPathName().toStdString();
        task.referenceName = ref;
    }
    if (recording)
        return startTask ({});
    if (paths.renderer.empty())
        return Reply::failure (yup::String (paths.rendererNote));
    const double from = std::max (0.0, numberArg (args, "from_s", 0.0)), to = numberArg (args, "to_s", -1.0);
    // The output analysed on each take, checked before anything is rendered
    std::map<std::string, int> pairs;
    for (const auto& folder : folders)
    {
        std::string note;
        pairs[folder] = outputPair (folder, text (args, "output"), problem, note);
        if (pairs[folder] == 0)
            return Reply::failure (yup::String (problem));
        if (! note.empty())
            task.notes.push_back (note);
    }
    for (const auto& name : names)
    {
        const auto base = name == "live" ? paths.data.getChildFile ("renders/live")
                                         : paths.data.getChildFile ("candidates").getChildFile (yup::String (name)).getChildFile ("renders");
        if (name != "live" && find (name) == nullptr)
            return Reply::failure (yup::String ("No candidate \"" + name + "\" (list_candidates)."));
        for (const auto& folder : folders)
        {
            const auto takeName = yup::File (yup::String (folder)).getFileName().toStdString();
            const auto dir = base.getChildFile (yup::String (slug (takeName)));
            dir.deleteRecursively();
            if (candidateFiles (name, live, dir, problem).empty())
                return Reply::failure (yup::String (problem));
            RenderSpec spec;
            spec.takeFolder = folder;
            spec.render = true;
            spec.rigPath = dir.getChildFile (rigFile).getFullPathName().toStdString();
            spec.bindingsPath = dir.getChildFile (bindingsFile).getFullPathName().toStdString();
            spec.from = from;
            spec.to = to;
            spec.label = name + " on " + takeName;
            spec.pair = pairs[folder];
            spec.jsonPath = dir.getChildFile ("render.json").getFullPathName().toStdString();
            spec.keepWav = dir.getChildFile ("render.wav").getFullPathName().toStdString();
            spec.overlay = task.reference;
            Output o;
            o.candidate = name;
            o.take = takeName;
            o.json = spec.jsonPath;
            o.wav = spec.keepWav;
            o.poolId = pool.submit (commandFor (spec), [this] (int, const RenderPool::Status&) { enforceWavCap(); });
            task.outputs.push_back (o);
        }
    }
    auto reply = startTask (task);
    if (reply.ok)
        set (reply.result, "parallel", pool.cap());
    return reply;
}

Reply Studio::showCandidate (const var& args)
{
    auto name = text (args, "name");
    if (name.rfind ("candidate:", 0) == 0)
        name = name.substr (10);
    auto r = object();
    if (name.empty() || name == "live")
    {
        if (onShow)
            onShow ({});
        set (r, "showing", "live");
        return Reply::success (r);
    }
    if (find (name) == nullptr)
        return Reply::failure (yup::String ("No candidate \"" + name + "\"."));
    if (onShow)
        onShow (name);
    set (r, "showing", yup::String (name));
    set (r, "note", "TubaRig shows it read-only (Rig and Bindings canvases) with Apply... and Back to live.");
    if (const auto take = text (args, "take"); ! take.empty())
    {
        std::string problem;
        const auto folder = uniqueTakeFolder (take, problem);
        if (folder.empty())
            return Reply::failure (yup::String (problem));
        const auto takeName = yup::File (yup::String (folder)).getFileName().toStdString();
        bool rendered = false;
        for (const auto& [cand, wav] : rendersOf (takeName))
            rendered = rendered || cand == name;
        if (! rendered)
            return Reply::failure (yup::String ("\"" + name + "\" has no render of " + takeName + ": render_candidates first."));
        if (onPlay)
            onPlay (name, takeName);
        set (r, "playing", yup::String (takeName));
        set (r, "note", "The Takes window replays it through the live rig; its A/B button flips to this candidate's render. The human presses Play.");
    }
    return Reply::success (r);
}

Reply Studio::applyCandidate (const var& args)
{
    auto name = text (args, "name");
    if (name.rfind ("candidate:", 0) == 0)
        name = name.substr (10);
    if (find (name) == nullptr)
        return Reply::failure (yup::String ("No candidate \"" + name + "\"."));
    if (! onApplyAsked)
        return Reply::failure ("Nobody here to ask: a candidate is applied only by the human, in TubaRig.");
    onApplyAsked (name);
    auto r = object();
    set (r, "asked", yup::String (name));
    set (r, "note", "TubaRig asks the human now. If they accept, the live rig and bindings become the candidate (one undo step "
                    "in each editor); list_candidates then shows when it was applied.");
    return Reply::success (r);
}

} // namespace tubarig::control
