// SPDX-License-Identifier: GPL-2.0-or-later
//
// tubarig-player: a rig without a screen (PLAN_PI 13c), for a Raspberry Pi.
//
//   tubarig-player --performance PATH [--device NAME] [--rate 48000] [--block 128] [--periods 2] [--ai] [--no-visuals]
//   tubarig-player --rig FILE [--bindings FILE] [--visuals FILE] ...
//   tubarig-player --latency [--device NAME] ...   loopback cable, output 1 -> input 1
//   tubarig-player --gamepad                       names what is pressed; A and B try the two motors
//   tubarig-player --list                          the audio interfaces
//
// PATH: a performance file, a folder exported for the player, or a folder of those: then the
// newest that loads (PLAN_PI 13d). ~/.config/TubaRig/player.json can move channels (engine/io/ChannelMap.h).
//
// The performance's visuals run too, and drive the LED bell if there is one (PLAN_VFX 14f).
//
// It never writes the rig. Its log goes to stdout (journald under systemd). Exit codes: 0 stopped,
// 1 the latency test failed, 2 wrong options or an unreadable rig (restarting won't help).

#include "player/AlsaDuplex.h"
#include "engine/core/PluginHost.h"
#include "engine/graph/RigEdits.h"
#include "engine/io/ChannelMap.h"
#include "engine/presets/PlayerExport.h"
#include "shared/AutoGainPoll.h"
#include "shared/ControlStatus.h"
#include "shared/LiveInputs.h"
#include "shared/LoopbackProbe.h"
#include "shared/RigSession.h"
#include "shared/io/AiControl.h"
#include "shared/io/GamepadInput.h"
#include "shared/io/MidiDevices.h"
#include "shared/io/OscOutput.h"

#include <yup_events/yup_events.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <sys/mman.h>
#include <sys/resource.h>

namespace tubarig::player
{

namespace
{
volatile std::sig_atomic_t stopAsked = 0;

void say (const yup::String& text)
{
    std::printf ("%s\n", text.toRawUTF8());
    std::fflush (stdout);
}

yup::String percent (double share) { return yup::String (share * 100.0, 1) + " %"; }

/** The whole program in memory, so the audio thread never waits for a page. Only without a limit
    on it (the service lifts it): under one, later allocations would fail instead. */
void lockMemory()
{
    rlimit limit {};
    if (getrlimit (RLIMIT_MEMLOCK, &limit) != 0 || limit.rlim_cur != RLIM_INFINITY)
        say ("memory not locked (LimitMEMLOCK=infinity allows it)");
    else if (mlockall (MCL_CURRENT | MCL_FUTURE) != 0)
        say ("memory not locked: " + yup::String (std::strerror (errno)));
}

yup::String temperature()
{
    const auto text = yup::File ("/sys/class/thermal/thermal_zone0/temp").loadFileAsString().trim();
    return text.isEmpty() ? yup::String() : ", " + yup::String (text.getIntValue() / 1000) + " C";
}

struct Options
{
    yup::File performance, rig, bindings, visuals;
    AlsaSettings audio;
    bool ai = false, latency = false, gamepad = false, runVisuals = true;
};
} // namespace

//==============================================================================
/** What the app's main window does between audio blocks, without the window: opens the interface
    (and opens it again after an unplug), applies the bindings' graph actions and Auto Gain's
    results, frees what the engine dropped, and says how it is going. */
class Player final : private yup::Timer,
                     private control::Context
{
public:
    explicit Player (const Options& o)
        : options (o)
        , gamepad (gamepadQueue, rumbleQueue)
        , midi (engine)
        , osc (engine)
        , visuals (engine, std::make_unique<BellPort>())
        , session (engine)
        , live (gamepadQueue)
        , audio ([this] (const float* const* ins, int numIns, float* const* outs, int numOuts, int n)
                 {
                     const yup::ScopedNoDenormals noDenormals;
                     (void) numIns;
                     (void) numOuts;
                     channels.run (ins, outs, n, [this, n] (const float* const* rigIns, int numRigIns, float* const* rigOuts, int numRigOuts)
                                   { live.process (engine, rigIns, numRigIns, rigOuts, numRigOuts, n); });
                 })
        , ai (*this)
        , meters_ (engine)
    {
        engine.setRumbleQueue (&rumbleQueue);
        live.setMidiQueues (&midi.getAudioQueues());
        session.setAutoSave (false);
        if (options.runVisuals)
            session.setVisuals (&visuals);
        gamepad.onActiveChanged = [this]
        {
            const auto name = gamepad.getActiveName();
            say (name.isEmpty() ? yup::String ("gamepad gone") : "gamepad: " + name);
            greeted = false;
        };
        midi.onDevicesChanged = [this] { sayMidi(); };
        sayMidi();
    }

    ~Player() override
    {
        stopTimer();
        ai.setEnabled (false);
        if (audio.isRunning())
        {
            engine.setPower (false);  // fades out
            for (int i = 0; i < 50 && ! engine.isSilent(); ++i)
                yup::Thread::sleep (5);
        }
        audio.close();
        midi.releaseAllNotes();
        engine.setRumbleQueue (nullptr);
        session.setVisuals (nullptr);
    }

    /** Loads the rig and starts. */
    yup::Result start()
    {
        loadChannelMap();
        if (options.performance == yup::File())
        {
            auto loaded = session.loadFile (options.rig);
            if (loaded.wasOk() && options.bindings != yup::File())
                loaded = session.loadBindingsFile (options.bindings);
            if (loaded.wasOk() && options.visuals != yup::File())
                loaded = session.loadVisualsFile (options.visuals);
            if (loaded.failed())
                return loaded;
            haveRig = true;
            say ("rig: " + session.getName());
        }
        else if (! options.performance.exists())
            return yup::Result::fail ("no such file or folder: " + options.performance.getFullPathName());
        else if (! loadPerformance() && ! options.performance.isDirectory())
            return yup::Result::fail ("nothing to play");

        if (options.ai)
            say (ai.setEnabled (true) ? yup::String ("AI control on (this machine only)") : "AI control: " + ai.getError());
        if (haveRig)
            openAudio();
        else
            say ("waiting for an export in " + options.performance.getFullPathName());
        startTimerHz (60);
        return yup::Result::ok();
    }

private:
    /** The newest export that loads (or the one file). Says why others didn't, once each. */
    bool loadPerformance()
    {
        nextLoad = yup::Time::getMillisecondCounterHiRes() + 2000.0;
        for (const auto& file : playerexport::candidates (options.performance))
        {
            if (const auto r = session.loadPerformanceFile (file); r.failed())
            {
                if (! refused.contains (file.getFullPathName()))
                    say (file.getFullPathName() + ": " + r.getErrorMessage());
                refused.addIfNotAlreadyThere (file.getFullPathName());
                continue;
            }
            if (const auto presets = file.getSiblingFile ("presets"); presets.isDirectory())
                session.setPresetDirectory (presets);
            say ("rig: " + session.getPerformanceName() + " (" + file.getFullPathName() + ")");
            haveRig = true;
            return true;
        }
        return false;
    }

    void loadChannelMap()
    {
        const auto file = control::appDataDirectory().getChildFile ("player.json");
        if (! file.existsAsFile())
            return;
        if (const auto r = ChannelMap::parse (file.loadFileAsString(), channels); r.failed())
            say ("player.json ignored: " + r.getErrorMessage());
        else
            say ("channels moved by player.json");
    }

    /** What the rig asks for that this interface hasn't got: heard as silence. */
    void checkChannels()
    {
        for (const int first : session.getOutputFirstChannels())
            for (int c = first; c < first + 2; ++c)
                if (channels.outputFor (c, audio.getNumOutputs()) < 0)
                    say ("the rig's output " + yup::String (c + 1) + " goes nowhere here (player.json can move it)");
        for (const int c : session.getInputChannels())
            if (channels.inputFor (c, audio.getNumInputs()) < 0)
                say ("the rig's input " + yup::String (c + 1) + " isn't here (player.json can move it)");
    }

    void openAudio()
    {
        const auto error = yup::String::fromUTF8 (audio.open (options.audio, [this]
                                                              {
                                                                  // After an unplug the rig goes on where it was: loops, latches and all
                                                                  if (! prepared)
                                                                      engine.prepare (options.audio.rate, options.audio.block);
                                                                  engine.setOutputLatencyMicros (1.0e6 * options.audio.block * options.audio.periods / options.audio.rate);  // for Link
                                                                  prepared = true;
                                                                  channels.prepare (audio.getNumInputs(), audio.getNumOutputs(), options.audio.block);
                                                              }).c_str());
        nextOpen = yup::Time::getMillisecondCounterHiRes() + 1000.0;
        greeted = false;
        if (error.isNotEmpty())
        {
            if (error != lastOpenError)  // once, not every second
                say ("waiting for audio: " + error);
            lastOpenError = error;
            return;
        }
        lastOpenError.clear();
        blocksAtOpen = audio.blocks.load();
        saidRunning = false;
    }

    yup::String describeAudio() const
    {
        return yup::String::fromUTF8 (audio.getName().c_str()) + ", " + yup::String (options.audio.rate) + " Hz, " + yup::String (options.audio.block)
             + " x " + yup::String (options.audio.periods) + ", " + yup::String (audio.getNumInputs()) + " in " + yup::String (audio.getNumOutputs()) + " out";
    }

    void sayMidi()
    {
        yup::StringArray names;
        for (const auto& d : midi.getOpen (true))
            names.add ("in " + yup::String (d.name));
        for (const auto& d : midi.getOpen (false))
            names.add ("out " + yup::String (d.name));
        const auto text = names.joinIntoString (", ");
        if (text != midiText)
            say ("MIDI: " + (text.isEmpty() ? yup::String ("none") : text));
        midiText = text;
    }

    void timerCallback() override
    {
        if (stopAsked != 0)
        {
            stopTimer();
            yup::MessageManager::getInstance()->stopDispatchLoop();
            return;
        }

        const double now = yup::Time::getMillisecondCounterHiRes();
        gamepad.pollUi();
        midi.pollUi();
        osc.pollUi();
        if (session.getBindingRevision() != ownersRevision)
        {
            ownersRevision = session.getBindingRevision();
            midi.setLiveOwners (session.getMidiOwners());
        }

        if (! haveRig)
        {
            live.drainWhileStopped();
            if (now < nextLoad || ! loadPerformance())
                return;
            openAudio();
        }

        const bool opened = prepared && lastOpenError.isEmpty() && ! closed;
        if (opened && ! audio.isRunning())
        {
            say ("audio lost: " + yup::String::fromUTF8 (audio.getLostReason().c_str()));
            audio.close();
            midi.releaseAllNotes();  // the bindings stand still: nothing would end them
            closed = true;
        }
        if (! audio.isRunning())
        {
            live.drainWhileStopped();
            if (now >= nextOpen)
            {
                closed = false;
                openAudio();
            }
        }
        else if (audio.blocks.load() > blocksAtOpen)
        {
            if (! saidRunning)
            {
                saidRunning = true;
                say ("playing: " + describeAudio());
                checkChannels();
                if (! audio.hasRealtimePriority())
                    say ("no real-time priority (LimitRTPRIO=95 allows it): expect dropouts");
                audio.takeLoad();
                describeBell (now);
                nextReport = now + 60000.0;
            }
            if (! greeted && gamepad.getState().connected)
            {
                greeted = true;
                gamepad.rumble ({ 0.6f, 0.6f, 350, false });  // ready: sound and gamepad
            }
        }

        GraphAction action;
        while (engine.popGraphAction (action))
            session.applyGraphAction (action);
        autoGains.poll (engine, session, [] (const yup::String& text) { say (text); });
        engine.collectGarbage();
        if (options.ai)
            meters_.update (1.0 / 60.0);
        sayBell (now);
        report (now);
    }

    /** The bell as it comes and goes. Trouble only once it lasts: a cable just plugged in takes a moment. */
    void sayBell (double now)
    {
        const auto bell = visuals.getBellStatus();
        if (bell.state != bellState)
        {
            bellState = bell.state;
            bellSince = now;
            bellSaid = false;
        }
        if (bellSaid || bell.text.empty() || (bell.state != BellPort::State::connected && now - bellSince < 1500.0))
            return;
        bellSaid = true;
        say (yup::String::fromUTF8 (bell.text.c_str()));
    }

    /** For the line per minute: frames the bell got a second, and the port or this computer had no room for. */
    yup::String describeBell (double now)
    {
        const auto bell = visuals.getBellStatus();
        std::uint64_t made = 0;
        visuals.getLastFrame (&made);
        yup::String text;
        if (bell.state == BellPort::State::connected && now > bellCountedAt && bellCountedAt > 0.0)
            text << ", bell " << yup::String (static_cast<double> (bell.sent - bellSent) * 1000.0 / (now - bellCountedAt), 1) << " of "
                 << yup::String (static_cast<double> (made - bellMade) * 1000.0 / (now - bellCountedAt), 1) << " frames/s";
        bellSent = bell.sent;
        bellMade = made;
        bellCountedAt = now;
        return text;
    }

    void report (double now)
    {
        // Looking every frame would cost for nothing
        if (now < nextCheck)
            return reportAudio (now);
        nextCheck = now + 500.0;
        yup::String problems;
        for (const auto& [what, text] : { std::pair { "rig: ", engine.getLastError() }, std::pair { "rig warning: ", engine.getLastWarnings() },
                                          std::pair { "bindings: ", engine.getBindingError() }, std::pair { "visuals: ", session.getVisualsError() } })
            if (! text.empty())
                problems << what << yup::String::fromUTF8 (text.c_str()) << "\n";
        for (const auto& id : engine.getUnresolvedTargets())
            problems << "bindings: Target " << yup::String (id) << " has nothing to move\n";
        if (options.runVisuals)
            for (const auto& id : session.getUnresolvedVisuals())
                problems << "visuals: " << yup::String (id) << " reads something this rig hasn't got\n";
        for (const auto& v : engine.getNodes())
            if (const auto why = v.node->scriptProblem(); ! why.empty())
                problems << "script skipped (they only run on the Mac): " << yup::String (edits::spokenName (session.getModel(), v.id)) << ": the sound passes through\n";
        for (const auto& v : engine.getNodes())
            if (const auto* entry = findCatalogEntry (v.node->getInfo().type, v.node->getInfo().variant))
                for (std::size_t i = 0; i < entry->files.size(); ++i)
                {
                    if (const auto warning = v.node->fileWarning (static_cast<int> (i)); ! warning.empty())
                        problems << "samples: " << yup::String (edits::spokenName (session.getModel(), v.id)) << ": " << yup::String (warning) << "\n";
                    const auto file = edits::filePath (session.getModel(), v.id, entry->files[i].id);
                    if (const auto plugin = PluginRef::parse (file))
                        problems << "plugin skipped (they only run on the Mac): " << yup::String (edits::spokenName (session.getModel(), v.id)) << ", "
                                 << yup::String (plugin->name) << ": the sound passes through\n";
                    else if (v.node->isFileMissing (static_cast<int> (i)))
                        problems << "MISSING SAMPLE: " << yup::String (edits::spokenName (session.getModel(), v.id)) << ", " << entry->files[i].name << ": "
                                 << yup::String (file) << "\n";
                }
        if (problems != lastProblems && problems.isNotEmpty())
            say (problems.trimEnd());
        lastProblems = problems;
        reportAudio (now);
    }

    void reportAudio (double now)
    {
        if (const auto x = audio.xruns.load(); x != lastXruns && now >= nextXrunLine)
        {
            say ("xrun: " + yup::String (static_cast<int> (x - lastXruns)) + " (" + yup::String (static_cast<int> (x)) + " since the start)");
            lastXruns = x;
            nextXrunLine = now + 1000.0;
        }
        if (saidRunning && audio.isRunning() && now >= nextReport)
        {
            const auto load = audio.takeLoad();
            say ("load " + percent (load.average) + ", worst " + percent (load.worst) + ", xruns " + yup::String (static_cast<int> (audio.xruns.load())) + temperature() + describeBell (now));
            nextReport = now + 60000.0;
        }
    }

    // ==== AI control (tubarig-mcp, over ssh): the rig as it plays; edits last until the player stops
    RigModel& rig() override { return session.getModelForEdit(); }
    BindingModel& bindings() override { return session.getBindingsForEdit(); }
    VisualModel* visualModel() override { return &session.getVisualsForEdit(); }
    std::string visualsError() const override { return session.getVisualsError(); }
    yup::var status() const override
    {
        auto r = control::engineStatus (engine, audio.isRunning(), audio.isRunning() ? describeAudio() : yup::String ("none"));
        control::set (r, "xruns", static_cast<int> (audio.xruns.load()));
        control::set (r, "gamepad", gamepad.getActiveName());
        control::set (r, "bell", yup::String::fromUTF8 (visuals.getBellStatus().text.c_str()));
        control::set (r, "player", "headless: edits are heard but not saved");
        return r;
    }
    std::vector<control::MeterInfo> meters() const override { return control::meterInfos (meters_); }
    std::vector<Engine::BoundParam> boundParams() const override { return session.getBoundParams(); }
    void committed (const control::EditReport& edit) override
    {
        if (edit.canvas == control::EditCanvas::visuals)
            session.commitVisuals (edit.recompile);
        else if (edit.canvas == control::EditCanvas::bindings)
            session.commitBindings (edit.recompile);
        else
            session.commit (edit.recompile);
    }

    Options options;
    GamepadQueue gamepadQueue;
    RumbleQueue rumbleQueue;
    mutable Engine engine;
    GamepadInput gamepad;
    MidiDevices midi;
    OscOutput osc;
    Visuals visuals;
    RigSession session;
    LiveInputs live;
    ChannelMap channels;
    AlsaDuplex audio;  // after all it uses: it stops first
    AiControl ai;
    MeterBank meters_;
    AutoGainPoll autoGains;

    bool haveRig = false, prepared = false, closed = false, saidRunning = false, greeted = false;
    double nextLoad = 0.0, nextCheck = 0.0, nextOpen = 0.0, nextReport = 0.0, nextXrunLine = 0.0;
    std::uint64_t blocksAtOpen = 0;
    std::uint32_t lastXruns = 0;
    int ownersRevision = -1;
    BellPort::State bellState = BellPort::State::off;
    bool bellSaid = false;
    double bellSince = 0.0, bellCountedAt = 0.0;
    std::uint64_t bellSent = 0, bellMade = 0;
    yup::StringArray refused;
    yup::String lastOpenError, lastProblems, midiText;
};

//==============================================================================
int measureLatency (const AlsaSettings& settings)
{
    LoopbackProbe probe;
    AlsaDuplex audio ([&probe] (const float* const* ins, int numIns, float* const* outs, int numOuts, int n)
                      { probe.process (ins, numIns, outs, numOuts, n); });
    if (const auto error = audio.open (settings, [&] { probe.prepare (settings.rate); }); ! error.empty())
    {
        std::printf ("latency: %s\n", error.c_str());
        return 2;
    }
    for (int i = 0; i < 120 && probe.getNumMeasurements() < 10 && stopAsked == 0 && audio.isRunning(); ++i)
        yup::Thread::sleep (100);
    audio.close();

    std::vector<int> values;
    for (int i = 0; i < probe.getNumMeasurements(); ++i)
        values.push_back (probe.getMeasurement (i));
    if (values.empty())
    {
        std::printf ("latency: no impulse came back. Check the loopback cable (output 1 -> input 1) and the input gain.\n");
        return 1;
    }
    std::sort (values.begin(), values.end());
    const int median = values[values.size() / 2];
    std::printf ("latency: %s, %d Hz, %d x %d: %zu measurements, min %d, median %d, max %d samples = %.2f ms round trip, xruns %u\n",
                 audio.getName().c_str(), settings.rate, settings.block, settings.periods, values.size(), values.front(), median, values.back(),
                 median * 1000.0 / settings.rate, audio.xruns.load());
    return 0;
}

/** Prints the gamepad's presses, and how far each axis went, until it is stopped. The service may
    keep running: both hear the gamepad. */
int watchGamepad()
{
    GamepadQueue unused;
    RumbleQueue noRumble;
    SDL_SetHint (SDL_HINT_NO_SIGNAL_HANDLERS, "1");
    GamepadInput gamepad (unused, noRumble);
    std::array<float, SDL_GAMEPAD_AXIS_COUNT> lowest {}, highest {};
    gamepad.onActiveChanged = [&] { say ("gamepad: " + (gamepad.getActiveName().isEmpty() ? yup::String ("none") : gamepad.getActiveName())); };
    gamepad.onEvent = [&] (const GamepadEvent& e)
    {
        if (e.kind == GamepadEvent::Kind::buttonDown)
        {
            const auto button = static_cast<SDL_GamepadButton> (e.index);
            const char* name = SDL_GetGamepadStringForButton (button);
            say ("pressed " + yup::String (name != nullptr ? name : "?") + " (" + yup::String (static_cast<int> (e.index)) + ")");
            if (button == SDL_GAMEPAD_BUTTON_SOUTH)
                gamepad.rumble ({ 0.8f, 0.0f, 400, false });
            if (button == SDL_GAMEPAD_BUTTON_EAST)
                gamepad.rumble ({ 0.0f, 0.8f, 400, false });
        }
        else if (e.kind == GamepadEvent::Kind::axis && e.index < lowest.size())
        {
            auto& low = lowest[e.index];
            auto& high = highest[e.index];
            const bool news = std::floor (e.value * 2.0f) < std::floor (low * 2.0f) || std::floor (e.value * 2.0f) > std::floor (high * 2.0f);
            low = std::min (low, e.value);
            high = std::max (high, e.value);
            if (news)
                say ("axis " + yup::String (SDL_GetGamepadStringForAxis (static_cast<SDL_GamepadAxis> (e.index))) + " " + yup::String (low, 2) + " to " + yup::String (high, 2));
        }
    };
    while (stopAsked == 0)
    {
        gamepad.pollUi();
        for (GamepadEvent e; unused.pop (e);)
        {
        }
        yup::Thread::sleep (5);
    }
    return 0;
}

int run (int argc, char** argv)
{
    yup::StringArray args;
    for (int i = 1; i < argc; ++i)
        args.add (yup::String::fromUTF8 (argv[i]));

    Options options;
    for (int i = 0; i < args.size(); ++i)
    {
        const auto& a = args[i];
        if (a == "--list")
        {
            std::printf ("%s", AlsaDuplex::listCards().c_str());
            return 0;
        }
        if (a == "--ai")
            options.ai = true;
        else if (a == "--no-visuals")
            options.runVisuals = false;
        else if (a == "--latency")
            options.latency = true;
        else if (a == "--gamepad")
            options.gamepad = true;
        else if (i + 1 < args.size())
        {
            const auto value = args[++i];
            const auto file = yup::File::getCurrentWorkingDirectory().getChildFile (value);
            if (a == "--performance")
                options.performance = file;
            else if (a == "--rig")
                options.rig = file;
            else if (a == "--bindings")
                options.bindings = file;
            else if (a == "--visuals")
                options.visuals = file;
            else if (a == "--device")
                options.audio.device = value.toStdString();
            else if (a == "--rate")
                options.audio.rate = value.getIntValue();
            else if (a == "--block")
                options.audio.block = value.getIntValue();
            else if (a == "--periods")
                options.audio.periods = value.getIntValue();
            else
            {
                say ("unknown option " + a);
                return 2;
            }
        }
        else
        {
            say ("unknown option, or one without its value: " + a);
            return 2;
        }
    }
    const auto& s = options.audio;
    if (s.rate < 8000 || s.rate > 192000 || s.block < 16 || s.block > 2048 || s.periods < 2 || s.periods > 16)
    {
        say ("--rate 8000..192000, --block 16..2048, --periods 2..16");
        return 2;
    }

    struct sigaction action {};
    action.sa_handler = [] (int) { stopAsked = 1; };
    sigaction (SIGINT, &action, nullptr);
    sigaction (SIGTERM, &action, nullptr);
    std::signal (SIGPIPE, SIG_IGN);

    if (options.latency)
        return measureLatency (s);
    if (options.gamepad)
        return watchGamepad();
    if (options.performance == yup::File() && options.rig == yup::File())
    {
        say ("tubarig-player --performance PATH [--device NAME] [--rate 48000] [--block 128] [--periods 2] [--ai]");
        return 2;
    }

    lockMemory();
    SDL_SetHint (SDL_HINT_NO_SIGNAL_HANDLERS, "1");
    const yup::ScopedYupInitialiser_GUI initialiser;
    yup::MessageManager::getInstance()->setCurrentThreadAsMessageThread();
    Player player (options);
    if (const auto r = player.start(); r.failed())
    {
        say (r.getErrorMessage());
        return 2;
    }
    yup::MessageManager::getInstance()->runDispatchLoop();
    say ("stopping");
    return 0;
}

} // namespace tubarig::player

int main (int argc, char** argv) { return tubarig::player::run (argc, argv); }
