// SPDX-License-Identifier: GPL-2.0-or-later
#include "TakesWindow.h"

#include "app/ui/ContentSize.h"
#include "app/audio/AudioEngine.h"
#include "app/ui/CaptureSettings.h"
#include "app/ui/TextDraw.h"
#include "app/ui/Theme.h"
#include "engine/bindings/BindingEdits.h"
#include "engine/capture/ControlOverview.h"
#include "engine/graph/RigEdits.h"

#include <yup_gui_dialogs/yup_gui_dialogs.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <utility>

namespace tubarig
{

namespace
{
yup::String minutes (double seconds)
{
    seconds = std::max (0.0, seconds);
    const int whole = static_cast<int> (seconds);
    return yup::String (whole / 60) + ":" + yup::String (whole % 60).paddedLeft ('0', 2) + "." + yup::String (static_cast<int> ((seconds - whole) * 10.0));
}

std::uint64_t folderBytes (const yup::File& folder)
{
    std::uint64_t bytes = 0;
    for (const auto& f : folder.findChildFiles (yup::File::findFiles, true))
        bytes += static_cast<std::uint64_t> (f.getSize());
    return bytes;
}

/** Sets a text property of take.json. */
bool setTakeText (const yup::File& folder, const char* key, const yup::String& value)
{
    const auto file = folder.getChildFile ("take.json");
    yup::var doc;
    if (! file.existsAsFile() || yup::JSON::parse (file.loadFileAsString(), doc).failed() || doc.getDynamicObject() == nullptr)
        return false;
    doc.getDynamicObject()->setProperty (key, value);
    return file.replaceWithText (yup::JSON::toString (doc));
}

/** Loads off the main thread, so the window keeps drawing (a busy sign) while a take or a
    render loads (about a second for a long take). One job at a time, the latest wins: a job
    posted while another waits replaces it, and a finished job's result is dropped if another
    was posted (or cancel() called) since. A job returns what to do with its result, which
    poll() runs on the main thread. */
class Loader
{
public:
    using Apply = std::function<void()>;
    using Job = std::function<Apply()>;

    Loader() : thread ([this] { run(); }) {}

    ~Loader()
    {
        {
            const std::lock_guard<std::mutex> l (lock);
            quit = true;
        }
        wake.notify_one();
        thread.join();  // waits for a load under way (at most about a second)
    }

    void post (Job job)
    {
        {
            const std::lock_guard<std::mutex> l (lock);
            pending = std::move (job);
            pendingGeneration = ++generation;
            ready = nullptr;
        }
        wake.notify_one();
    }

    /** Drops a waiting job and any result not applied yet. */
    void cancel()
    {
        const std::lock_guard<std::mutex> l (lock);
        pending = nullptr;
        ready = nullptr;
        done = ++generation;
    }

    /** A job was posted whose result hasn't been applied (main thread). */
    bool isBusy() const
    {
        const std::lock_guard<std::mutex> l (lock);
        return done != generation;
    }

    /** Main thread: applies a finished job's result, if it's the latest. */
    void poll()
    {
        Apply apply;
        {
            const std::lock_guard<std::mutex> l (lock);
            if (ready == nullptr || readyGeneration != generation)
                return;
            apply = std::move (ready);
            ready = nullptr;
            done = generation;
        }
        apply();
    }

private:
    void run()
    {
        std::unique_lock<std::mutex> l (lock);
        for (;;)
        {
            wake.wait (l, [this] { return quit || pending != nullptr; });
            if (quit)
                return;
            auto job = std::move (pending);
            pending = nullptr;
            const auto g = pendingGeneration;
            l.unlock();
            auto apply = job();
            l.lock();
            if (g == generation)
            {
                ready = std::move (apply);
                readyGeneration = g;
            }
        }
    }

    mutable std::mutex lock;
    std::condition_variable wake;
    Job pending;
    Apply ready;
    std::uint64_t generation = 0, pendingGeneration = 0, readyGeneration = 0, done = 0;
    bool quit = false;
    std::thread thread;  // last: starts once the rest is built
};
} // namespace

//==============================================================================
class TakesWindow::Content final : public yup::Component
{
public:
    Content (Engine& e, RigSession& s, std::function<bool()> running, std::function<void (const yup::String&)> f)
        : engine (e)
        , session (s)
        , audioRunning (std::move (running))
        , flash (std::move (f))
    {
        nameEditor.setMultiLine (false);
        nameEditor.onReturnKey = [this] { rename(); };
        nameEditor.onFocusLost = [this] { rename(); };
        addAndMakeVisible (nameEditor);
        notesEditor.setMultiLine (true);
        notesEditor.onTextChange = [this] { notesDirty = true; };
        notesEditor.onFocusLost = [this] { saveNotes(); };
        addAndMakeVisible (notesEditor);

        const auto button = [this] (yup::TextButton& b, const char* text, std::function<void()> click)
        {
            b.setButtonText (text);
            b.onClick = std::move (click);
            addAndMakeVisible (b);
        };
        button (playButton, "Play", [this] { isReplaying() ? stop() : play(); });
        button (loopButton, "Loop: off", [this]
        {
            loop = ! loop;
            loopButton.setButtonText (loop ? "Loop: on" : "Loop: off");
        });
        button (preRollButton, "Pre-roll 4 s", [this]
        {
            static constexpr double choices[] = { 0.0, 1.0, 2.0, 4.0, 8.0 };
            std::size_t i = 0;
            while (i < std::size (choices) && choices[i] <= preRoll)
                ++i;
            preRoll = choices[i % std::size (choices)];
            preRollButton.setButtonText ("Pre-roll " + yup::String (static_cast<int> (preRoll)) + " s");
            repaint();
        });
        button (abButton, "A: the rig", [this]
        {
            wantHeard = ! wantHeard;
            engine.setReplayHeard (wantHeard);
            updateButtons();
        });
        button (bSourceButton, "B: as heard", [this] { cycleB(); });
        button (restoreRigButton, "Restore take's rig", [this] { restore (false); });
        button (restoreBindingsButton, "Restore take's bindings", [this] { restore (true); });
        button (deleteButton, "Delete (to Trash)", [this] { trash(); });
        button (revealButton, "Show in Finder", [this]
        {
            if (selected >= 0)
                rows[static_cast<std::size_t> (selected)].folder.revealToUser();
            else
                getTakesDirectory().revealToUser();
        });
        button (folderButton, "Change folder...", [this] { chooseFolder(); });
        button (defaultFolderButton, "Use default", [this] { setFolder ({}); });
        refresh();
    }

    // ==== The list
    struct Row
    {
        yup::File folder;
        capture::TakeInfo info;
        bool readable = false;
        std::uint64_t bytes = 0;
    };

    // ==== The takes folder. Takes stay where they were recorded: only the list and Rec move.
    void chooseFolder()
    {
        chooser = yup::FileChooser::create ("Choose the folder for takes", getTakesDirectory().getParentDirectory());
        chooser->browseForDirectory ([this, alive = SafePointer<yup::Component> (this)] (bool success, const yup::Array<yup::File>& results)
        {
            if (alive != nullptr && success && ! results.isEmpty())
                setFolder (results[0]);
        });
    }

    /** File(): the default. */
    void setFolder (const yup::File& folder)
    {
        const auto dir = AudioEngine::getSettingsDirectory();
        auto settings = capturesettings::load (dir);
        const bool isDefault = folder == yup::File() || folder == capturesettings::defaultTakesFolder (dir);
        if (engine.isRecording())
            status = "Stop recording before changing the takes folder";
        else if (folder.getChildFile ("take.json").existsAsFile())
            status = "That's a take: choose the folder that holds the takes";
        else if (! isDefault && ! folder.hasWriteAccess())
            status = "Can't write to " + folder.getFullPathName();
        else
        {
            saveNotes();
            if (isReplaying())
                stop();
            settings.takesFolder = isDefault ? yup::String() : folder.getFullPathName();
            if (capturesettings::save (dir, settings))
                status.clear();
            else
                status = "Couldn't save the takes folder setting";
            listScroll = 0;
            refresh();
            if (onFolderChanged)
                onFolderChanged();
        }
        repaint();
    }

    std::function<void()> onFolderChanged;

    void refresh()
    {
        const auto settingsDir = AudioEngine::getSettingsDirectory();
        folderProblem = capturesettings::prepareTakesFolder (settingsDir);
        folderPath = getTakesDirectory().getFullPathName();
        defaultFolderButton.setEnabled (getTakesDirectory() != capturesettings::defaultTakesFolder (settingsDir));
        const auto keep = selected >= 0 ? rows[static_cast<std::size_t> (selected)].folder : yup::File();
        rows.clear();
        for (const auto& dir : getTakesDirectory().findChildFiles (yup::File::findDirectories, false))
        {
            Row r;
            r.folder = dir;
            if (const auto info = capture::readTakeInfo (dir.getFullPathName().toStdString()); info.has_value())
            {
                r.info = *info;
                r.readable = true;
            }
            r.bytes = folderBytes (dir);
            rows.push_back (std::move (r));
        }
        std::sort (rows.begin(), rows.end(), [] (const Row& a, const Row& b) { return a.folder.getFileName() > b.folder.getFileName(); });  // newest first
        selected = -1;
        for (std::size_t i = 0; i < rows.size(); ++i)
            if (rows[i].folder == keep)
                selected = static_cast<int> (i);
        if (selected < 0)
            loadSelected();
        updateButtons();
        repaint();
    }

    void select (int index)
    {
        if (index == selected)
            return;
        saveNotes();
        if (isReplaying())
            stop();
        selected = index;
        loadSelected();
        updateButtons();
        repaint();
    }

    /** Clears what was loaded and starts loading the selected take (Loader): the waveform and
        the buttons that need it come when it lands (applyLoad). */
    void loadSelected()
    {
        loaded.reset();
        playTake.reset();
        bSources.clear();
        bSource = 0;
        overview.clear();
        moves = {};
        from = to = 0;
        loadError.clear();
        pendingCandidate.clear();
        if (selected < 0)
        {
            loader.cancel();
            busyText.clear();
            nameEditor.setText ({}, yup::dontSendNotification);
            notesEditor.setText ({}, yup::dontSendNotification);
            return;
        }
        const auto& row = rows[static_cast<std::size_t> (selected)];
        nameEditor.setText (displayName (row), yup::dontSendNotification);
        notesEditor.setText (yup::String (row.info.notes), yup::dontSendNotification);
        notesDirty = false;
        busyText = "Loading the take";
        const auto folder = row.folder;
        loader.post ([this, folder]() -> Loader::Apply
        {
            // Off the main thread: only the folder and the loaded data are touched here
            auto result = std::make_shared<LoadResult>();
            result->take = capture::loadTake (folder.getFullPathName().toStdString(), result->error);
            if (result->take != nullptr)
            {
                result->overview = waveOverview (*result->take);
                result->moves = capture::controlOverview (result->take->control, samplesPerColumn (static_cast<std::size_t> (result->take->samples)));
            }
            return [this, folder, result] { applyLoad (folder, *result); };
        });
    }

    struct LoadResult
    {
        std::shared_ptr<capture::LoadedTake> take;
        std::string error;
        std::vector<std::pair<float, float>> overview;
        capture::ControlOverview moves;
    };

    /** The overviews have up to 2000 columns. */
    static std::size_t samplesPerColumn (std::size_t samples)
    {
        constexpr std::size_t buckets = 2000;
        return std::max<std::size_t> (1, (samples + buckets - 1) / buckets);
    }

    /** The dry waveform, as min/max per column. */
    static std::vector<std::pair<float, float>> waveOverview (const capture::LoadedTake& take)
    {
        std::vector<std::pair<float, float>> result;
        const auto& dry = take.dry.channels;
        if (dry.empty() || dry.front().empty())
            return result;
        const auto& x = dry.front();
        const std::size_t per = samplesPerColumn (x.size());
        for (std::size_t i = 0; i < x.size(); i += per)
        {
            float lo = 0.0f, hi = 0.0f;
            for (std::size_t j = i; j < std::min (x.size(), i + per); ++j)
            {
                lo = std::min (lo, x[j]);
                hi = std::max (hi, x[j]);
            }
            result.emplace_back (lo, hi);
        }
        return result;
    }

    /** Main thread: a take finished loading. */
    void applyLoad (const yup::File& folder, LoadResult& result)
    {
        busyText.clear();
        if (selected < 0 || rows[static_cast<std::size_t> (selected)].folder != folder)
            return;  // the list changed under it
        loaded = std::move (result.take);
        if (loaded == nullptr)
            loadError = yup::String (result.error);
        else
        {
            overview = std::move (result.overview);
            moves = std::move (result.moves);
            wantHeard = false;
            if (rendersOf)
                bSources = rendersOf (folder.getFileName().toStdString());
            if (! pendingCandidate.empty())
                pickCandidateRender (std::exchange (pendingCandidate, {}));
        }
        updateButtons();
        repaint();
    }

    // ==== B: heard.wav, or a candidate's offline render of this take (PLAN_CAPTURE 12e)
    yup::String bName() const
    {
        return bSource == 0 ? yup::String ("as heard") : yup::String (bSources[static_cast<std::size_t> (bSource - 1)].first);
    }

    /** B plays source k (0 heard.wav, else bSources[k - 1], read off the main thread). A
        playing replay restarts its pass. `then` runs once B is set. */
    void setB (int k, std::function<void()> then = {})
    {
        if (loaded == nullptr || k < 0 || k > static_cast<int> (bSources.size()))
            return;
        if (k == 0)
        {
            playTake.reset();
            useB (0, then);
            return;
        }
        busyText = "Loading candidate " + yup::String (bSources[static_cast<std::size_t> (k - 1)].first) + "'s render";
        const auto file = bSources[static_cast<std::size_t> (k - 1)].second;
        loader.post ([this, k, file, take = loaded, then]() -> Loader::Apply
        {
            const auto wav = capture::readWav (file.getFullPathName().toStdString());
            if (! wav || wav->channels.empty() || wav->sampleRate != take->control.sampleRate
                || (take->heard && wav->channels.size() != take->heard->channels.size()))
                return [this]
                {
                    busyText.clear();
                    status = "Can't use that render as B (its channels or rate differ from the take)";
                    updateButtons();
                    repaint();
                };
            auto copy = std::make_shared<capture::LoadedTake> (*take);
            copy->heard = *wav;
            for (auto& c : copy->heard->channels)
                c.resize (static_cast<std::size_t> (take->samples), 0.0f);
            return [this, k, copy, take, then]
            {
                busyText.clear();
                if (take != loaded)
                    return;
                playTake = copy;
                useB (k, then);
            };
        });
        updateButtons();
        repaint();
    }

    void useB (int k, const std::function<void()>& then)
    {
        bSource = k;
        if (isReplaying())
            startPass();
        if (then)
            then();
        updateButtons();
        repaint();
    }

    void cycleB() { setB ((bSource + 1) % (static_cast<int> (bSources.size()) + 1)); }

    /** show_candidate with a take: that take selected, B on the candidate's render (once the
        take has loaded). */
    void showCandidateRender (const std::string& takeFolder, const std::string& candidate)
    {
        refresh();
        for (std::size_t i = 0; i < rows.size(); ++i)
            if (rows[i].folder.getFileName().toStdString() == takeFolder)
                select (static_cast<int> (i));
        if (selected < 0 || rows[static_cast<std::size_t> (selected)].folder.getFileName().toStdString() != takeFolder)
            return;
        if (loaded == nullptr)
        {
            pendingCandidate = candidate;  // applyLoad picks it
            return;
        }
        bSources = rendersOf ? rendersOf (takeFolder) : decltype (bSources) {};
        pickCandidateRender (candidate);
    }

    void pickCandidateRender (const std::string& candidate)
    {
        for (std::size_t i = 0; i < bSources.size(); ++i)
            if (bSources[i].first == candidate)
                setB (static_cast<int> (i) + 1, [this, candidate]
                      { status = "B is candidate " + yup::String (candidate) + "'s offline render: press Play, then A/B"; });
        repaint();
    }

    std::function<std::vector<std::pair<std::string, yup::File>> (const std::string&)> rendersOf;

    static yup::String displayName (const Row& row)
    {
        // The folder is "<yyyy-mm-dd hh-mm-ss>[ name]"
        const auto file = row.folder.getFileName();
        return file.length() > 20 ? file.substring (20) : yup::String (row.info.name);
    }

    void rename()
    {
        if (selected < 0)
            return;
        auto& row = rows[static_cast<std::size_t> (selected)];
        const auto name = nameEditor.getText().trim().replaceCharacters ("/:\\", "---");
        if (name == displayName (row))
            return;
        const auto stamp = row.folder.getFileName().substring (0, 19);
        const auto target = row.folder.getSiblingFile (name.isEmpty() ? stamp : stamp + " " + name);
        if (target.exists())
        {
            status = "A take is already called that";
            repaint();
            return;
        }
        if (loaded != nullptr && isReplaying())
            stop();
        if (! row.folder.moveFileTo (target))
        {
            status = "Couldn't rename the take's folder";
            repaint();
            return;
        }
        setTakeText (target, "name", name);
        row.folder = target;
        refresh();
        loadSelected();
    }

    void saveNotes()
    {
        if (! notesDirty || selected < 0)
            return;
        notesDirty = false;
        auto& row = rows[static_cast<std::size_t> (selected)];
        if (setTakeText (row.folder, "notes", notesEditor.getText()))
            row.info.notes = notesEditor.getText().toStdString();
    }

    void trash()
    {
        if (selected < 0)
            return;
        if (isReplaying())
            stop();
        const auto folder = rows[static_cast<std::size_t> (selected)].folder;
        loaded.reset();
        playTake.reset();
        loader.cancel();
        busyText.clear();
        if (! folder.moveToTrash())
            status = "Couldn't move the take to the Trash";
        else
            flash ("Moved take " + folder.getFileName() + " to the Trash");
        selected = -1;
        refresh();
    }

    void restore (bool bindings)
    {
        if (selected < 0)
            return;
        const auto folder = rows[static_cast<std::size_t> (selected)].folder;
        if (bindings)
        {
            BindingModel model;
            if (auto r = BindingModel::loadFromFile (folder.getChildFile ("bindings.tubabind.json"), model); r.failed())
            {
                status = "The take's bindings don't load: " + r.getErrorMessage();
                repaint();
                return;
            }
            bedits::replaceAll (session.getBindingsForEdit(), model.getTree(), "Restore take's bindings");
            session.commitBindings();
            flash ("Restored the bindings the take started with (cmd+Z in the Bindings view undoes it)");
        }
        else
        {
            RigModel model;
            if (auto r = RigModel::loadFromFile (folder.getChildFile ("rig.tubarig.json"), model); r.failed())
            {
                status = "The take's rig doesn't load: " + r.getErrorMessage();
                repaint();
                return;
            }
            edits::replaceAll (session.getModelForEdit(), model.getTree(), "Restore take's rig");
            session.commit();
            flash ("Restored the rig the take started with (cmd+Z undoes it)");
        }
    }

    // ==== Replay
    bool isReplaying() const { return engine.isReplaying(); }

    void play()
    {
        if (loaded == nullptr)
            return;
        if (! audioRunning())
        {
            status = "No audio (--no-audio): nothing to replay through";
            repaint();
            return;
        }
        // Power off: Play turns it on (and off again when the take can't be replayed)
        const bool wasOff = ! engine.isPowered();
        if (wasOff)
            engine.setPower (true);
        startPass();
        if (wasOff && ! isReplaying())
            engine.setPower (false);
    }

    /** Starts the replay (or a loop's next pass): the take's bypass and variant switches as they
        were where it starts, then the engine's fresh start. */
    void startPass()
    {
        capture::ReplaySettings s;
        s.from = from;
        s.to = to;
        s.preRollSeconds = preRoll;
        s.loop = loop;
        s.heard = wantHeard;
        const auto rate = loaded->control.sampleRate;
        const auto preRollSamples = static_cast<std::uint64_t> (preRoll * rate);
        const std::size_t k0 = from == 0 ? 0 : loaded->callbackAt (from > preRollSamples ? from - preRollSamples : 0);
        if (capture::foldTakeGraphState (session.getModelForEdit(), *loaded, k0))
            session.commit();
        if (const auto e = engine.startReplay (playTake != nullptr ? playTake : loaded, s); ! e.empty())
            status = "Can't replay: " + yup::String (e);
        else
            status.clear();
        updateButtons();
        repaint();
    }

    void stop()
    {
        engine.stopReplay ([this] (const GraphAction& action) { session.applyGraphAction (action); });
        updateButtons();
        repaint();
    }

    void update()
    {
        loader.poll();
        if (loader.isBusy() && isShowing())
            repaint();  // the busy sign turns
        const auto st = engine.getReplayStatus();
        if (st.active && st.looping)
            startPass();  // the loop's next pass, from its pre-roll
        else if (st.active && st.finished)
            stop();
        if (st.active != shownActive || st.position != shownPosition || st.diverged != shownDiverged)
        {
            shownActive = st.active;
            shownPosition = st.position;
            shownDiverged = st.diverged;
            updateButtons();
            repaint();
        }
    }

    void updateButtons()
    {
        const bool have = loaded != nullptr;
        const bool playing = isReplaying();
        playButton.setButtonText (playing ? "Stop" : "Play");
        playButton.setEnabled (have || playing);
        const auto* take = playTake != nullptr ? playTake.get() : loaded.get();
        const bool heard = have && take->heard.has_value();
        abButton.setEnabled (heard);
        abButton.setButtonText (! heard ? "A/B: no heard.wav" : wantHeard ? "B: " + bName() : yup::String ("A: the rig"));
        bSourceButton.setVisible (have && ! bSources.empty());
        bSourceButton.setEnabled (! loader.isBusy());
        bSourceButton.setButtonText ("B source: " + bName());
        restoreRigButton.setEnabled (selected >= 0);
        restoreBindingsButton.setEnabled (selected >= 0);
        deleteButton.setEnabled (selected >= 0);
        nameEditor.setEnabled (selected >= 0);
        notesEditor.setEnabled (selected >= 0);
    }

    // ==== Layout and drawing
    void resized() override
    {
        auto area = getLocalBounds().reduced (12.0f);
        auto folderRow = area.removeFromTop (26.0f);
        folderLabel = folderRow.removeFromLeft (50.0f);
        defaultFolderButton.setBounds (folderRow.removeFromRight (120.0f));
        folderRow.removeFromRight (6.0f);
        folderButton.setBounds (folderRow.removeFromRight (140.0f));
        folderRow.removeFromRight (6.0f);
        folderArea = folderRow;
        area.removeFromTop (6.0f);
        listArea = area.removeFromTop (std::max (90.0f, area.getHeight() * 0.3f));
        area.removeFromTop (8.0f);
        auto nameRow = area.removeFromTop (26.0f);
        nameLabel = nameRow.removeFromLeft (50.0f);
        revealButton.setBounds (nameRow.removeFromRight (120.0f));
        nameRow.removeFromRight (6.0f);
        deleteButton.setBounds (nameRow.removeFromRight (140.0f));
        nameRow.removeFromRight (6.0f);
        nameEditor.setBounds (nameRow);
        area.removeFromTop (6.0f);
        auto notesRow = area.removeFromTop (54.0f);
        notesLabel = notesRow.removeFromLeft (50.0f);
        notesEditor.setBounds (notesRow);
        area.removeFromTop (10.0f);
        statusArea = area.removeFromBottom (34.0f);
        area.removeFromBottom (6.0f);
        auto restoreRow = area.removeFromBottom (26.0f);
        restoreRigButton.setBounds (restoreRow.removeFromLeft (170.0f));
        restoreRow.removeFromLeft (6.0f);
        restoreBindingsButton.setBounds (restoreRow.removeFromLeft (200.0f));
        area.removeFromBottom (6.0f);
        auto controls = area.removeFromBottom (26.0f);
        playButton.setBounds (controls.removeFromLeft (80.0f));
        controls.removeFromLeft (6.0f);
        loopButton.setBounds (controls.removeFromLeft (90.0f));
        controls.removeFromLeft (6.0f);
        preRollButton.setBounds (controls.removeFromLeft (110.0f));
        controls.removeFromLeft (6.0f);
        abButton.setBounds (controls.removeFromLeft (150.0f));
        controls.removeFromLeft (6.0f);
        bSourceButton.setBounds (controls.removeFromLeft (std::min (240.0f, controls.getWidth())));
        area.removeFromBottom (6.0f);
        waveArea = area.withTrimmedTop (14.0f);
        waveLabel = area.withHeight (14.0f);
    }

    void paint (yup::Graphics& g) override
    {
        const auto& c = theme::colors;
        g.setFillColor (c.paper);
        g.fillAll();
        const auto theme = yup::ApplicationTheme::getGlobalTheme();
        const auto font = theme->getDefaultFont().withHeight (13.0f);
        const auto small = theme->getDefaultFont().withHeight (11.0f);

        g.setFillColor (c.dim);
        text::fillLine (g, "Folder", small, folderLabel, yup::Justification::centerLeft);
        g.setFillColor (folderProblem.isEmpty() ? c.ink : c.red);
        text::fillLine (g, folderPath, small, folderArea, yup::Justification::centerLeft);

        // The list
        g.setStrokeColor (c.grey);
        g.setStrokeWidth (1.0f);
        g.strokeRect (listArea);
        hits.clear();
        const float rowH = 20.0f;
        const int visible = std::max (1, static_cast<int> ((listArea.getHeight() - 4.0f) / rowH));
        listScroll = std::clamp (listScroll, 0, std::max (0, static_cast<int> (rows.size()) - visible));
        if (rows.empty())
        {
            g.setFillColor (folderProblem.isEmpty() ? c.dim : c.red);
            text::fillLine (g, folderProblem.isEmpty() ? yup::String ("No takes here yet: press Rec in the main window to record one") : folderProblem, font, listArea.reduced (8.0f, 2.0f).withHeight (rowH), yup::Justification::centerLeft);
        }
        for (int i = listScroll; i < static_cast<int> (rows.size()) && i < listScroll + visible; ++i)
        {
            const auto& r = rows[static_cast<std::size_t> (i)];
            const yup::Rectangle<float> row (listArea.getX() + 2.0f, listArea.getY() + 2.0f + static_cast<float> (i - listScroll) * rowH, listArea.getWidth() - 4.0f, rowH);
            if (i == selected)
            {
                g.setFillColor (c.blue.withAlpha (0.25f));
                g.fillRect (row);
            }
            g.setFillColor (r.readable ? c.ink : c.grey);
            text::fillLine (g, r.folder.getFileName(), font, row.withTrimmedLeft (6.0f).withWidth (row.getWidth() * 0.55f), yup::Justification::centerLeft);
            yup::String right;
            if (r.readable)
                right << minutes (r.info.seconds) << "   " << yup::String (static_cast<double> (r.bytes) / (1024.0 * 1024.0), 1) << " MB"
                      << (r.info.heard ? "" : "   no heard") << (r.info.damaged ? "   DAMAGED" : "") << (r.info.complete ? "" : "   incomplete");
            else
                right << "not a take";
            g.setFillColor (r.info.damaged ? c.red : c.dim);
            text::fillLine (g, right, small, row.withTrimmedRight (6.0f).withTrimmedLeft (row.getWidth() * 0.55f), yup::Justification::centerRight);
            hits.push_back ({ row, i });
        }

        g.setFillColor (c.dim);
        text::fillLine (g, "Name", small, nameLabel, yup::Justification::centerLeft);
        text::fillLine (g, "Notes", small, notesLabel.withHeight (20.0f), yup::Justification::centerLeft);

        // The replay strip
        const auto st = engine.getReplayStatus();
        const double rate = loaded != nullptr && loaded->control.sampleRate > 0.0 ? loaded->control.sampleRate : 48000.0;
        const double total = loaded != nullptr ? static_cast<double> (loaded->samples) : 0.0;
        g.setFillColor (c.dim);
        yup::String head = "Dry input";
        if (loaded != nullptr)
        {
            head << "   " << minutes (total / rate);
            if (from > 0 || to > 0)
                head << "   region " << minutes (static_cast<double> (from) / rate) << " - " << minutes (static_cast<double> (to > 0 ? to : loaded->samples) / rate)
                     << " (right-click: all)";
            else
                head << "   click: play from there, drag: a region";
        }
        const auto lanes = moveLanes();
        const float legendWidth = paintLegend (g, lanes, small);
        g.setFillColor (c.dim);
        text::fillLine (g, head, small, waveLabel.withTrimmedRight (legendWidth), yup::Justification::centerLeft);
        g.setFillColor (c.surface);
        g.fillRect (waveArea);
        g.setStrokeColor (c.grey);
        g.strokeRect (waveArea);
        if (loaded == nullptr && loader.isBusy())
            paintBusy (g, waveArea.getCenter(), font, busyText);
        else if (loaded == nullptr)
        {
            g.setFillColor (c.dim);
            text::fillLine (g, selected < 0 ? yup::String ("Select a take") : "Can't load it: " + loadError, font, waveArea.reduced (8.0f), yup::Justification::center);
        }
        else if (total > 0.0)
        {
            const auto xAt = [&] (double sample) { return waveArea.getX() + static_cast<float> (sample / total) * waveArea.getWidth(); };
            // The region and its pre-roll
            const double end = static_cast<double> (to > 0 ? to : loaded->samples);
            if (from > 0)
            {
                const double pre = std::max (0.0, static_cast<double> (from) - preRoll * rate);
                g.setFillColor (c.grey.withAlpha (0.25f));
                g.fillRect (xAt (pre), waveArea.getY(), xAt (static_cast<double> (from)) - xAt (pre), waveArea.getHeight());
            }
            if (from > 0 || to > 0)
            {
                g.setFillColor (c.blue.withAlpha (0.18f));
                g.fillRect (xAt (static_cast<double> (from)), waveArea.getY(), xAt (end) - xAt (static_cast<double> (from)), waveArea.getHeight());
            }
            // The controller's moves, along the bottom
            const float laneHeight = lanes.empty() ? 0.0f : std::min (16.0f, waveArea.getHeight() * 0.45f / static_cast<float> (lanes.size()));
            auto wave = waveArea;
            auto laneArea = wave.removeFromBottom (laneHeight * static_cast<float> (lanes.size()));
            for (const auto& lane : lanes)
                paintLane (g, lane, laneArea.removeFromTop (laneHeight));
            // The waveform
            const float mid = wave.getCenterY(), half = wave.getHeight() * 0.5f - 2.0f;
            g.setFillColor (c.ink);
            const auto n = overview.size();
            const int columns = static_cast<int> (waveArea.getWidth());
            for (int x = 0; x < columns && n > 0; ++x)
            {
                const std::size_t a = static_cast<std::size_t> (x) * n / static_cast<std::size_t> (columns);
                const std::size_t b = std::max (a + 1, static_cast<std::size_t> (x + 1) * n / static_cast<std::size_t> (columns));
                float lo = 0.0f, hi = 0.0f;
                for (std::size_t i = a; i < b && i < n; ++i)
                {
                    lo = std::min (lo, overview[i].first);
                    hi = std::max (hi, overview[i].second);
                }
                const float top = mid - std::min (1.0f, hi) * half, bottom = mid - std::max (-1.0f, lo) * half;
                g.fillRect (waveArea.getX() + static_cast<float> (x), top, 1.0f, std::max (1.0f, bottom - top));
            }
            // Where the speakers are
            if (st.active && st.playing)
            {
                g.setFillColor (c.red);
                g.fillRect (xAt (static_cast<double> (st.position)) - 1.0f, waveArea.getY(), 2.0f, waveArea.getHeight());
            }
        }

        // Status
        yup::String line1, line2;
        if (loaded != nullptr && loader.isBusy())
        {
            paintBusy (g, { statusArea.getX() + 7.0f, statusArea.getY() + 8.0f }, small, {});
            g.setFillColor (c.ink);
            text::fillLine (g, busyText + "...", small, statusArea.withHeight (16.0f).withTrimmedLeft (20.0f), yup::Justification::centerLeft);
            return;
        }
        if (! status.isEmpty())
            line1 = status;
        else if (st.active)
        {
            line1 = yup::String (capture::describeStatus (st)) + "   " + minutes (st.seconds);
            if (! st.notes.empty())
                line2 = "Not exact: " + yup::String (st.notes.front());
            else
                line2 = "Edits you make now change the rig as usual; the bindings play the take's controller.";
        }
        else if (loaded != nullptr)
        {
            const auto& info = loaded->info;
            line1 << minutes (loaded->seconds()) << " at " << yup::String (loaded->control.sampleRate / 1000.0, 1) << " kHz, " << info.maxBlock
                  << "-sample callbacks, " << static_cast<int> (info.graphActions) << " graph action(s)" << (info.heard ? ", heard.wav" : ", no heard.wav");
            line2 = loaded->warnings.empty() ? yup::String ("Play replays it through the current rig and bindings; Restore puts back what it started with.")
                                             : "Replay won't be exact: " + yup::String (loaded->warnings.front());
        }
        g.setFillColor (c.ink);
        text::fillLine (g, line1, small, statusArea.withHeight (16.0f), yup::Justification::centerLeft);
        g.setFillColor (c.dim);
        text::fillLine (g, line2, small, statusArea.withTrimmedTop (17.0f), yup::Justification::centerLeft);
    }

    void mouseDown (const yup::MouseEvent& e) override
    {
        const auto p = e.getPosition();
        for (const auto& [area, i] : hits)
            if (area.contains (p))
            {
                select (i);
                return;
            }
        if (waveArea.contains (p) && loaded != nullptr && (e.isRightButtonDown() || e.getModifiers().isControlDown()))
        {
            clearRegion();  // right-click (or ctrl-click): the whole take again
            dragStart = -1;
        }
        else if (waveArea.contains (p) && loaded != nullptr)
        {
            dragStart = sampleAt (p.getX());
            dragging = false;
        }
        else
        {
            dragStart = -1;
        }
    }

    void mouseDrag (const yup::MouseEvent& e) override
    {
        if (dragStart < 0 || loaded == nullptr)
            return;
        const auto now = sampleAt (e.getPosition().getX());
        if (! dragging && std::abs (static_cast<double> (now - dragStart)) < pixelSamples() * 4.0)
            return;
        dragging = true;
        from = static_cast<std::uint64_t> (std::min (now, dragStart));
        to = static_cast<std::uint64_t> (std::max (now, dragStart));
        repaint();
    }

    void mouseUp (const yup::MouseEvent& e) override
    {
        if (dragStart < 0 || loaded == nullptr)
            return;
        if (! dragging)
        {
            from = static_cast<std::uint64_t> (sampleAt (e.getPosition().getX()));  // play from here to the end
            to = 0;
        }
        dragStart = -1;
        if (isReplaying())
            startPass();  // jump there
        repaint();
    }

    /** No region: replay plays the whole take. */
    void clearRegion()
    {
        if (from == 0 && to == 0)
            return;
        from = to = 0;
        if (isReplaying())
            startPass();
        repaint();
    }

    bool mouseWheel (const yup::MouseEvent& e, const yup::MouseWheelData& wheel) override
    {
        if (! listArea.contains (e.getPosition()))
            return false;
        listScroll -= static_cast<int> (std::round (wheel.getDeltaY() * 3.0f));
        repaint();
        return true;
    }

private:
    // ==== The controller's moves (capture::ControlOverview): a lane for each kind that was used
    struct Lane
    {
        enum Kind
        {
            leftStick,
            rightStick,
            triggers,
            buttons,
            midi
        } kind;
        const char* name;
        yup::Color color;
    };

    std::vector<Lane> moveLanes() const
    {
        const auto& c = theme::colors;
        std::vector<Lane> lanes;
        if (moves.leftStick)
            lanes.push_back ({ Lane::leftStick, "left stick", c.blue });
        if (moves.rightStick)
            lanes.push_back ({ Lane::rightStick, "right stick", c.green });
        if (moves.triggers)
            lanes.push_back ({ Lane::triggers, "triggers", c.mod });
        if (moves.buttons)
            lanes.push_back ({ Lane::buttons, "buttons", c.ink });
        if (moves.midi)
            lanes.push_back ({ Lane::midi, "MIDI", c.dim });
        return lanes;
    }

    /** The lanes' names, top to bottom, at the right of the waveform's label. The width it took. */
    float paintLegend (yup::Graphics& g, const std::vector<Lane>& lanes, const yup::Font& font) const
    {
        auto area = waveLabel;
        for (auto lane = lanes.rbegin(); lane != lanes.rend(); ++lane)
        {
            g.setFillColor (theme::colors.dim);
            text::fillLine (g, lane->name, font, area.removeFromRight (text::width (lane->name, font) + 2.0f), yup::Justification::centerLeft);
            area.removeFromRight (4.0f);
            g.setFillColor (lane->color);
            const auto square = area.removeFromRight (7.0f);
            g.fillRect (square.getX(), square.getCenterY() - 3.5f, 7.0f, 7.0f);
            area.removeFromRight (9.0f);
        }
        return waveLabel.getWidth() - area.getWidth();
    }

    void paintLane (yup::Graphics& g, const Lane& lane, yup::Rectangle<float> area) const
    {
        const auto n = moves.columns.size();
        const int width = static_cast<int> (area.getWidth());
        if (n == 0 || width <= 0)
            return;
        g.setFillColor (theme::colors.grey.withAlpha (0.35f));
        g.fillRect (area.getX(), area.getY(), area.getWidth(), 1.0f);
        area = area.withTrimmedTop (2.0f).withTrimmedBottom (1.0f);
        g.setFillColor (lane.color);

        // rangeAt: what a column shows, 0 (bottom) to 1 (top), or lo > hi for nothing. Alike
        // neighbours (a stick at rest, a held button) are one rectangle
        const auto draw = [&] (auto rangeAt)
        {
            int start = 0;
            float top = 0.0f, bottom = 0.0f;
            const auto flush = [&] (int end)
            {
                if (bottom > top)
                    g.fillRect (area.getX() + static_cast<float> (start), top, static_cast<float> (end - start), bottom - top);
            };
            for (int x = 0; x < width; ++x)
            {
                const std::size_t a = static_cast<std::size_t> (x) * n / static_cast<std::size_t> (width);
                const std::size_t b = std::min (n, std::max (a + 1, static_cast<std::size_t> (x + 1) * n / static_cast<std::size_t> (width)));
                float lo = 2.0f, hi = -1.0f;
                for (std::size_t i = a; i < b; ++i)
                {
                    const auto [l, h] = rangeAt (moves.columns[i]);
                    lo = std::min (lo, l);
                    hi = std::max (hi, h);
                }
                float t = 0.0f, u = 0.0f;
                if (hi >= lo)
                {
                    // Half pixels, and at least a pixel high
                    const auto y = [&] (float v) { return area.getY() + std::round ((1.0f - std::clamp (v, 0.0f, 1.0f)) * (area.getHeight() - 1.0f) * 2.0f) * 0.5f; };
                    t = y (hi);
                    u = y (lo) + 1.0f;
                }
                if (x == 0 || t != top || u != bottom)
                {
                    flush (x);
                    start = x;
                    top = t;
                    bottom = u;
                }
            }
            flush (width);
        };
        using Column = capture::ControlOverview::Column;
        using Range = std::pair<float, float>;
        const auto drawAxis = [&] (GamepadAxis axis, bool bipolar)
        {
            draw ([a = static_cast<std::size_t> (axis), bipolar] (const Column& c)
                  { return bipolar ? Range { c.axes[a].lo * 0.5f + 0.5f, c.axes[a].hi * 0.5f + 0.5f } : Range { c.axes[a].lo, c.axes[a].hi }; });
        };
        switch (lane.kind)
        {
            case Lane::leftStick:
                drawAxis (GamepadAxis::leftX, true);
                drawAxis (GamepadAxis::leftY, true);
                break;
            case Lane::rightStick:
                drawAxis (GamepadAxis::rightX, true);
                drawAxis (GamepadAxis::rightY, true);
                break;
            case Lane::triggers:
                drawAxis (GamepadAxis::leftTrigger, false);
                drawAxis (GamepadAxis::rightTrigger, false);
                break;
            case Lane::buttons:  // higher with more held, so a tap shows over a held layer button
                draw ([] (const Column& c) { return c.buttons != 0 ? Range { 0.0f, static_cast<float> (std::popcount (c.buttons)) / 3.0f } : Range { 2.0f, -1.0f }; });
                break;
            case Lane::midi:
                draw ([] (const Column& c) { return c.midi ? Range { 0.2f, 0.8f } : Range { 2.0f, -1.0f }; });
                break;
        }
    }

    /** The busy sign: eight dots turning around `centre` (still, with Reduce Motion), and
        `label` beside it if any. */
    void paintBusy (yup::Graphics& g, yup::Point<float> centre, const yup::Font& font, const yup::String& label) const
    {
        const auto& c = theme::colors;
        float x = centre.getX();
        if (label.isNotEmpty())
        {
            const float w = text::width (label + "...", font) + 26.0f;
            x -= w * 0.5f - 7.0f;
            g.setFillColor (c.ink);
            text::fillLine (g, label + "...", font, { x + 13.0f, centre.getY() - 9.0f, w, 18.0f }, yup::Justification::centerLeft);
        }
        constexpr int dots = 8;
        const double turn = theme::reduceMotion() ? 0.0 : yup::Time::getMillisecondCounterHiRes() * 0.001 * 1.25;
        const int lead = static_cast<int> (std::floor (turn * dots)) % dots;
        for (int i = 0; i < dots; ++i)
        {
            const float a = 6.2831853f * static_cast<float> (i) / dots;
            const int behind = (lead - i + dots) % dots;
            g.setFillColor (c.ink.withAlpha (1.0f - 0.11f * static_cast<float> (behind)));
            g.fillEllipse (x + 5.5f * std::sin (a) - 1.5f, centre.getY() - 5.5f * std::cos (a) - 1.5f, 3.0f, 3.0f);
        }
    }

    std::int64_t sampleAt (float x) const
    {
        const double t = std::clamp (static_cast<double> ((x - waveArea.getX()) / std::max (1.0f, waveArea.getWidth())), 0.0, 1.0);
        return static_cast<std::int64_t> (t * static_cast<double> (loaded->samples));
    }
    double pixelSamples() const { return static_cast<double> (loaded->samples) / static_cast<double> (std::max (1.0f, waveArea.getWidth())); }

    Engine& engine;
    RigSession& session;
    std::function<bool()> audioRunning;
    std::function<void (const yup::String&)> flash;

    std::vector<Row> rows;
    int selected = -1, listScroll = 0;
    std::vector<std::pair<yup::Rectangle<float>, int>> hits;
    std::shared_ptr<capture::LoadedTake> loaded;
    std::shared_ptr<capture::LoadedTake> playTake;  // loaded with B swapped for a render (else null)
    std::vector<std::pair<std::string, yup::File>> bSources;  // candidate renders of this take
    int bSource = 0;
    yup::String loadError, status;
    yup::String folderPath, folderProblem;  // the takes folder; why it can't be used ("" if it can)
    yup::FileChooser::Ptr chooser;
    yup::String busyText;          // what the Loader is doing
    std::string pendingCandidate;  // show_candidate's B, once the take has loaded
    std::vector<std::pair<float, float>> overview;
    capture::ControlOverview moves;  // drawn under it
    std::uint64_t from = 0, to = 0;
    bool loop = false, wantHeard = false, notesDirty = false, dragging = false;
    double preRoll = 4.0;
    std::int64_t dragStart = -1;
    bool shownActive = false;
    std::uint64_t shownPosition = 0, shownDiverged = 0;

    yup::TextEditor nameEditor, notesEditor;
    yup::TextButton playButton, loopButton, preRollButton, abButton, bSourceButton, restoreRigButton, restoreBindingsButton, deleteButton, revealButton, folderButton, defaultFolderButton;
    yup::Rectangle<float> folderLabel, folderArea, listArea, nameLabel, notesLabel, waveArea, waveLabel, statusArea;
    Loader loader;  // last: its thread stops (destroyed first) before the rest goes
};

//==============================================================================
TakesWindow::TakesWindow (Engine& engine, RigSession& session, std::function<bool()> audioRunning, std::function<void (const yup::String&)> flash)
    : yup::DocumentWindow (yup::ComponentNative::Options().withResizableWindow (true), theme::colors.paper)
    , content (std::make_unique<Content> (engine, session, std::move (audioRunning), std::move (flash)))
{
    setTitle ("Takes");
    addAndMakeVisible (*content);
    centreWithContentSize (*this, { 760, 632 });
}

TakesWindow::~TakesWindow() = default;

yup::File TakesWindow::getTakesDirectory() { return capturesettings::takesFolder (AudioEngine::getSettingsDirectory()); }

void TakesWindow::setOnFolderChanged (std::function<void()> changed) { content->onFolderChanged = std::move (changed); }

void TakesWindow::refresh() { content->refresh(); }

void TakesWindow::update() { content->update(); }

bool TakesWindow::isReplaying() const { return content->isReplaying(); }

void TakesWindow::stopReplay() { content->stop(); }

void TakesWindow::setRenderSource (std::function<std::vector<std::pair<std::string, yup::File>> (const std::string&)> rendersOf)
{
    content->rendersOf = std::move (rendersOf);
}

void TakesWindow::showCandidateRender (const std::string& takeFolder, const std::string& candidate)
{
    content->showCandidateRender (takeFolder, candidate);
}

void TakesWindow::resized() { content->setBounds (getLocalBounds()); }

} // namespace tubarig
