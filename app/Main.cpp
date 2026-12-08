// SPDX-License-Identifier: GPL-2.0-or-later
//
// TubaRig app. Modes:
//   TubaRig [--rig FILE] [--bindings FILE] [--no-audio]
//                                   the app (a .tubarig.json / .tubabind.json; default: the last ones)
//   TubaRig --no-audio              open the UI without starting CoreAudio (never triggers macOS Mic prompt)
//   TubaRig --view bindings         start in the Binding editor (or --view perform)
//   TubaRig --gamepad-rate [secs]   measure gamepad event rate, idle and redrawing (just gamepad-rate)
//   TubaRig --canvas-fps [secs]     Rig editor frame rate with 20 boxes and meters (just canvas-fps)
//   TubaRig --latency [--device NAME] [--buffer N] [--rate HZ]
//                                   loopback round-trip latency (just latency)

#include "app/audio/AudioEngine.h"
#include "app/RigSession.h"
#include "app/audio/LatencyProbe.h"
#include "app/io/GamepadInput.h"
#include "app/editor/BindingEditor.h"
#include "app/editor/RigEditor.h"
#include "engine/graph/RigEdits.h"
#include "app/ui/GainStrip.h"
#include "app/ui/ActiveBindings.h"
#include "app/ui/GamepadView.h"
#include "app/ui/TextDraw.h"
#include "app/ui/WheelUnderPointer.h"
#include "app/ui/Theme.h"
#include "app/ui/TransportBar.h"

#include <yup_audio_gui/yup_audio_gui.h>
#include <yup_gui_widgets/yup_gui_widgets.h>
#include <yup_gui_dialogs/yup_gui_dialogs.h>

#include <algorithm>
#include <cstdio>
#include <memory>
#include <vector>

namespace tubarig
{

//==============================================================================
/** Gamepad event statistics for just gamepad-rate. Main thread only. */
struct GamepadRateStats
{
    std::uint64_t axisEvents = 0;
    std::uint64_t reports = 0;  // distinct SDL timestamps among axis events = controller updates seen
    std::uint64_t lastTimestamp = 0;
    std::uint64_t maxGapNs = 0;

    void add (const GamepadEvent& e)
    {
        if (e.kind != GamepadEvent::Kind::axis)
            return;

        ++axisEvents;

        if (e.timestampNs != lastTimestamp)
        {
            if (lastTimestamp != 0)
                maxGapNs = std::max (maxGapNs, e.timestampNs - lastTimestamp);
            ++reports;
            lastTimestamp = e.timestampNs;
        }
    }

    double rate (double seconds) const { return static_cast<double> (reports) / seconds; }

    double gapInPeriods (double seconds) const
    {
        return reports > 0 ? static_cast<double> (maxGapNs) / 1.0e9 * rate (seconds) : 0.0;
    }

    void print (const char* phase, double seconds) const
    {
        std::printf ("%-8s  %7.1f updates/s  (%llu axis events)  max gap %.1f ms (%.1f report periods)\n",
                     phase,
                     rate (seconds),
                     static_cast<unsigned long long> (axisEvents),
                     static_cast<double> (maxGapNs) / 1.0e6,
                     gapInPeriods (seconds));
        std::fflush (stdout);
    }
};

//==============================================================================
class MainComponent final : public yup::Component
    , private yup::Timer
{
public:
    MainComponent (AudioEngine& audioEngine, GamepadInput& gamepadInput, RigSession& rigSession)
        : audio (audioEngine)
        , gamepad (gamepadInput)
        , rig (rigSession)
        , meterBank (audioEngine.getEngine())
        , rigEditor (rigSession, audioEngine.getEngine(), meterBank)
        , bindingEditor (rigSession, audioEngine.getEngine())
        , gainStrip (rigSession, meterBank)
        , activeBindings (rigSession, audioEngine.getEngine())
        , gamepadView (gamepadInput.getState())
        , transportBar (audioEngine.getEngine())
    {
        addAndMakeVisible (transportBar);
        powerButton.onClick = [this] { togglePower(); };
        updatePowerButton();
        addAndMakeVisible (powerButton);

        viewButton.onClick = [this] { showView (view == View::rig ? View::bindings : view == View::bindings ? View::perform : View::rig); };
        addAndMakeVisible (viewButton);
        learnButton.onClick = [this] { setLearning (! bindingEditor.isLearning()); };
        addAndMakeVisible (learnButton);
        addChildComponent (bindingEditor);
        addChildComponent (activeBindings);
        bindingEditor.onLearned = [this] (const yup::String& what) { flash (what); };
        rigEditor.getInspector().outputPairNames = [this] { return audio.getOutputPairNames(); };
        rigEditor.getInspector().onParamClicked = [this] (const std::string& node, const std::string& param)
        {
            if (! bindingEditor.isLearning())
                return false;
            bindingEditor.learnTarget (node, param);
            return true;
        };
        updateViewButtons();

        settingsButton.setButtonText ("Audio...");
        settingsButton.onClick = [this] { showAudioSettings(); };
        addAndMakeVisible (settingsButton);

        loadButton.setButtonText ("Load rig...");
        loadButton.onClick = [this] { chooseRig(); };
        addAndMakeVisible (loadButton);

        saveButton.setButtonText ("Save rig...");
        saveButton.onClick = [this] { saveRig(); };
        addAndMakeVisible (saveButton);

        addAndMakeVisible (rigEditor);

        themeButton.onClick = [this]
        {
            tubarig::theme::setDark (! tubarig::theme::isDark());
            updateThemeButton();
            if (auto* top = getTopLevelComponent())
                top->repaint();
            repaint();
        };
        updateThemeButton();
        addAndMakeVisible (themeButton);

        addAndMakeVisible (gamepadView);
        addAndMakeVisible (gainStrip);

        gamepad.onActiveChanged = [this] { gamepadView.setControllerName (gamepad.getActiveName()); };
        gamepadView.setControllerName (gamepad.getActiveName());

        startTimerHz (60);
    }

    RigEditor& getRigEditor() noexcept { return rigEditor; }
    void showView (const yup::String& name)
    {
        if (name == "bindings")
            showView (View::bindings);
        else if (name == "perform")
            showView (View::perform);
    }

    /** Live redraw at 60 Hz on or off (off = idle phase of just gamepad-rate). */
    void setRedrawing (bool shouldRedraw) { redrawing = shouldRedraw; }

    void resized() override
    {
        auto area = getLocalBounds();
        auto toolbar = area.removeFromTop (toolbarHeight).reduced (8.0f, 6.0f);
        powerButton.setBounds (toolbar.removeFromLeft (90.0f));
        toolbar.removeFromLeft (8.0f);
        settingsButton.setBounds (toolbar.removeFromLeft (80.0f));
        toolbar.removeFromLeft (8.0f);
        loadButton.setBounds (toolbar.removeFromLeft (110.0f));
        toolbar.removeFromLeft (8.0f);
        saveButton.setBounds (toolbar.removeFromLeft (110.0f));
        toolbar.removeFromLeft (16.0f);
        viewButton.setBounds (toolbar.removeFromLeft (120.0f));
        toolbar.removeFromLeft (8.0f);
        learnButton.setBounds (toolbar.removeFromLeft (100.0f));
        toolbar.removeFromLeft (16.0f);
        transportBar.setBounds (toolbar.removeFromLeft (tubarig::TransportBar::preferredWidth));
        themeButton.setBounds (toolbar.removeFromRight (90.0f));
        auto right = area.removeFromRight (340.0f);
        if (view == View::perform)
        {
            // Perform view (PLAN.md §5): Active Bindings over a big Gain Strip; the controller on the right
            gainStrip.setBounds (area.removeFromBottom (std::max (230.0f, area.getHeight() * 0.5f)));
            activeBindings.setBounds (area);
            gamepadView.setBounds (right);
        }
        else
        {
            gainStrip.setBounds (right.removeFromBottom (230.0f));
            gamepadView.setBounds (right);
        }
        rigEditor.setBounds (area);
        bindingEditor.setBounds (area);
    }

    /** T taps the tempo (the canvas and the other views pass unused keys up to here). */
    bool keyDown (const yup::KeyPress& key, const yup::Point<float>&) override
    {
        const auto mods = key.getModifiers();
        if (mods.isCommandDown() || mods.isControlDown() || mods.isAltDown() || key.getTextCharacter() != U't')
            return false;
        transportBar.tap();
        return true;
    }

    void paint (yup::Graphics& g) override
    {
        const auto& colors = tubarig::theme::colors;
        g.setFillColor (colors.paper);
        g.fillAll();

        auto toolbar = getLocalBounds().removeFromTop (toolbarHeight).reduced (8.0f, 6.0f);
        toolbar.removeFromLeft (90.0f + 80.0f + 110.0f + 110.0f + 120.0f + 100.0f + 8.0f * 4.0f + 16.0f + 8.0f + 16.0f + tubarig::TransportBar::preferredWidth);
        toolbar.removeFromRight (90.0f + 8.0f);

        const auto font = yup::ApplicationTheme::getGlobalTheme()->getDefaultFont().withHeight (12.0f);
        g.setFillColor (colors.ink);
        auto status = (audio.getEngine().isPowered() ? yup::String() : yup::String ("POWER OFF   ")) + deviceStatus() + "   rig: " + rig.getName() + rigStatus();
        if (yup::Time::getMillisecondCounterHiRes() < flashUntil)
            status = flashText;
        tubarig::text::fillLines (g, status, font, toolbar, yup::Justification::centerLeft, 2);  // never a third line

        g.setStrokeWidth (1.0f);
        g.setStrokeColor (colors.ink);
        g.strokeLine (0.0f, toolbarHeight, getWidth(), toolbarHeight);
        g.strokeLine (getWidth() - 340.5f, toolbarHeight, getWidth() - 340.5f, getHeight());
    }

private:
    static constexpr float toolbarHeight = 40.0f;

    enum class View { rig, bindings, perform };

    void showView (View v)
    {
        view = v;
        rigEditor.setVisible (v == View::rig);
        bindingEditor.setVisible (v == View::bindings);
        activeBindings.setVisible (v == View::perform);
        updateViewButtons();
        resized();
        repaint();
    }

    void setLearning (bool learn)
    {
        bindingEditor.setLearning (learn);
        updateViewButtons();
    }

    void updateThemeButton() { themeButton.setButtonText (tubarig::theme::isDark() ? "Theme: dark" : "Theme: light"); }

    void updateViewButtons()
    {
        const char* what = view == View::rig ? "rig" : view == View::bindings ? "bind" : "perf";
        viewButton.setButtonText (view == View::rig ? "View: rig" : view == View::bindings ? "View: bindings" : "View: perform");
        learnButton.setButtonText (bindingEditor.isLearning() ? "Learn: ON" : "Learn: off");
        loadButton.setButtonText (yup::String ("Load ") + what + "...");
        saveButton.setButtonText (yup::String ("Save ") + what + "...");
    }

    void flash (const yup::String& text)
    {
        flashText = text;
        flashUntil = yup::Time::getMillisecondCounterHiRes() + 3000.0;
        repaint();
    }

    void togglePower()
    {
        // Off: edits only touch the model; on: one fresh compile, faded in (PLAN.md §5)
        auto& engine = audio.getEngine();
        engine.setPower (! engine.isPowered());
        updatePowerButton();
        repaint();
    }

    void updatePowerButton()
    {
        powerButton.setButtonText (audio.getEngine().isPowered() ? "Power: on" : "Power: off");
    }

    yup::String rigStatus() const
    {
        const auto error = audio.getEngine().getLastError();
        return error.empty() ? yup::String() : yup::String ("  (error: ") + error + ")";
    }

    void chooseRig()
    {
        const auto v = view;
        const auto documents = yup::File::getSpecialLocation (yup::File::userDocumentsDirectory);
        if (v == View::perform)
            chooser = yup::FileChooser::create ("Load a performance", RigSession::getFactoryDirectory(), "*.tubaperf.json");
        else if (v == View::bindings)
            chooser = yup::FileChooser::create ("Load bindings", documents, "*.tubabind.json");
        else
            chooser = yup::FileChooser::create ("Load a rig", documents, "*.json");
        chooser->browseForFileToOpen ([this, alive = SafePointer<yup::Component> (this), v] (bool success, const yup::Array<yup::File>& results)
        {
            if (alive == nullptr || ! success || results.isEmpty())
                return;  // window closed (e.g. quit) while the dialog was open
            const auto r = v == View::perform ? rig.loadPerformanceFile (results[0])
                         : v == View::bindings ? rig.loadBindingsFile (results[0])
                                               : rig.loadFile (results[0]);
            if (r.failed())
                flash (r.getErrorMessage());
            repaint();
        });
    }

    void saveRig()
    {
        const auto v = view;
        const yup::String ext = v == View::perform ? ".tubaperf.json" : v == View::bindings ? ".tubabind.json" : ".tubarig.json";
        const auto name = v == View::perform ? (rig.getPerformanceName().isNotEmpty() ? rig.getPerformanceName() : rig.getName())
                        : v == View::bindings ? rig.getBindings().getTree().getProperty (bids::name, "Bindings").toString()
                                              : rig.getName();
        chooser = yup::FileChooser::create (v == View::perform ? "Save the performance" : v == View::bindings ? "Save the bindings" : "Save the rig",
                                            yup::File::getSpecialLocation (yup::File::userDocumentsDirectory).getChildFile (name + ext), "*.json");
        chooser->browseForFileToSave ([this, alive = SafePointer<yup::Component> (this), v, ext] (bool success, const yup::Array<yup::File>& results)
        {
            if (alive == nullptr || ! success || results.isEmpty())
                return;  // window closed (e.g. quit) while the dialog was open
            auto file = results[0];
            if (! file.getFileName().endsWithIgnoreCase (ext))
                file = file.getSiblingFile (file.getFileNameWithoutExtension().upToFirstOccurrenceOf (".", false, false) + ext);
            const auto r = v == View::perform ? rig.savePerformanceAs (file) : v == View::bindings ? rig.saveBindingsAs (file) : rig.saveAs (file);
            if (r.failed())
                flash (r.getErrorMessage());
            repaint();
        }, true);
    }

    yup::String deviceStatus() const
    {
        if (! audio.isStarted())
            return "no audio (--no-audio)";

        auto* device = audio.getDeviceManager().getCurrentAudioDevice();
        if (device == nullptr)
            return "no audio device";

        return device->getName()
             + yup::String::formatted ("  %.0f Hz  %d samples", device->getCurrentSampleRate(), device->getCurrentBufferSizeSamples());
    }

    void timerCallback() override
    {
        gamepad.pollUi();
        transportBar.update();
        if (rig.getRevision() != outputsRevision)
        {
            // Switch on the device outputs the rig's Output blocks send to (an Output on 3-4)
            outputsRevision = rig.getRevision();
            if (audio.isStarted())
                audio.requireOutputPairs (rig.getOutputFirstChannels());
        }
        bindingEditor.learnFromGamepad (gamepad.getState());

        if (redrawing)
        {
            meterBank.update();
            if (rigEditor.isVisible())
                rigEditor.update();
            if (bindingEditor.isVisible())
                bindingEditor.update();
            if (activeBindings.isVisible())
                activeBindings.update();
            gainStrip.repaint();
        }
        GraphAction action;
        while (audio.getEngine().popGraphAction (action))
            rig.applyGraphAction (action);
        audio.getEngine().collectGarbage();

        if (redrawing)
            repaint();
    }

    void showAudioSettings()
    {
        if (! audio.isStarted())
            audio.start();

        if (settingsWindow == nullptr)
            settingsWindow = std::make_unique<yup::AudioDeviceManagerWindow> (audio.getDeviceManager());

        settingsWindow->setVisible (true);
        settingsWindow->toFront (true);
    }

    AudioEngine& audio;
    GamepadInput& gamepad;
    RigSession& rig;
    MeterBank meterBank;
    RigEditor rigEditor;
    BindingEditor bindingEditor;
    GainStrip gainStrip;
    ActiveBindings activeBindings;
    GamepadView gamepadView;
    tubarig::TransportBar transportBar;
    View view = View::rig;
    yup::TextButton powerButton, settingsButton, loadButton, saveButton, viewButton, learnButton, themeButton;
    yup::String flashText;
    double flashUntil = 0.0;
    yup::FileChooser::Ptr chooser;
    std::unique_ptr<yup::AudioDeviceManagerWindow> settingsWindow;
    bool redrawing = true;
    int outputsRevision = -1;
};

//==============================================================================
class MainWindow final : public yup::DocumentWindow
{
public:
    MainWindow (AudioEngine& audio, GamepadInput& gamepad, RigSession& rig)
        : yup::DocumentWindow (yup::ComponentNative::Options().withResizableWindow (true), tubarig::theme::colors.paper)
        , content (audio, gamepad, rig)
    {
        setTitle ("TubaRig");
        addAndMakeVisible (content);
        yup::Desktop::getInstance()->addInputFilter (&wheel);
    }

    ~MainWindow() override { yup::Desktop::getInstance()->removeInputFilter (&wheel); }

    MainComponent& getContent() noexcept { return content; }

    void resized() override { content.setBounds (getLocalBounds()); }

    void userTriedToCloseWindow() override
    {
        yup::YUPApplication::getInstance()->systemRequestedQuit();
    }

private:
    tubarig::WheelUnderPointer wheel;
    MainComponent content;
};

//==============================================================================
/** Drives just gamepad-rate: get ready, idle phase, redraw phase, then quit. */
class GamepadRateRun final : private yup::Timer
{
public:
    GamepadRateRun (GamepadInput& g, MainComponent& c, int phaseSeconds)
        : gamepad (g)
        , content (c)
        , seconds (phaseSeconds)
    {
        gamepad.onEvent = [this] (const GamepadEvent& e)
        {
            if (phase == Phase::idle || phase == Phase::redraw)
                stats.add (e);
        };

        std::printf ("Keep moving BOTH sticks in circles for the whole test (%d s idle, then %d s redrawing).\n", seconds, seconds);
        std::printf ("Starting in 3 s...\n");
        std::fflush (stdout);

        content.setRedrawing (false);
        startTimer (3000);
    }

private:
    enum class Phase { ready, idle, redraw, done };

    void timerCallback() override
    {
        switch (phase)
        {
            case Phase::ready:
                std::printf ("gamepad-rate: %s\n", gamepad.getActiveName().isEmpty() ? "NO GAMEPAD CONNECTED" : gamepad.getActiveName().toRawUTF8());
                if (const char* path = SDL_GetGamepadPathForID (gamepad.getState().deviceId))
                    std::printf ("gamepad-rate: SDL path %s\n", path);
                phase = Phase::idle;
                stats = {};
                std::printf ("idle phase (no redraws)...\n");
                std::fflush (stdout);
                startTimer (seconds * 1000);
                break;

            case Phase::idle:
                stats.print ("idle", seconds);
                idleStats = stats;
                phase = Phase::redraw;
                stats = {};
                content.setRedrawing (true);
                std::printf ("redraw phase (60 Hz)...\n");
                std::fflush (stdout);
                startTimer (seconds * 1000);
                break;

            case Phase::redraw:
            {
                stats.print ("redraw", seconds);

                // Gate (PLAN.md Step 1b): the controller's full report rate gets through,
                // whether or not the UI redraws
                const auto idleRate = idleStats.rate (seconds);
                const bool pass = idleRate > 0.0
                               && stats.rate (seconds) >= 0.95 * idleRate
                               && idleStats.gapInPeriods (seconds) <= 2.5
                               && stats.gapInPeriods (seconds) <= 2.5;
                std::printf ("gamepad-rate: %s\n", pass ? "PASS (full report rate, idle and redrawing)"
                                                         : "FAIL (redraw < 95% of idle, gaps > 2.5 periods, or no stick movement)");
                std::fflush (stdout);
                yup::YUPApplication::getInstance()->setApplicationReturnValue (pass ? 0 : 1);
                phase = Phase::done;
                stopTimer();
                gamepad.onEvent = nullptr;
                yup::MessageManager::callAsync ([] { yup::YUPApplication::getInstance()->systemRequestedQuit(); });
                break;
            }

            case Phase::done:
                break;
        }
    }

    GamepadInput& gamepad;
    MainComponent& content;
    int seconds;
    Phase phase = Phase::ready;
    GamepadRateStats stats;
    GamepadRateStats idleStats;
};

//==============================================================================
/** Drives just canvas-fps (PLAN.md Step 4a gate): a 20-box rig playing with meters, the
    canvas redrawn at 60 Hz; counts the frames it actually paints. */
class CanvasFpsRun final : private yup::Timer
{
public:
    CanvasFpsRun (RigSession& rigSession, MainComponent& c, int phaseSeconds)
        : content (c)
        , seconds (phaseSeconds)
    {
        RigModel m;
        const char* types[] = { "Gain", "EQ", "Overdrive", "Gain", "EQ", "Delay", "Gain", "EQ", "Reverb" };
        std::vector<std::string> chain { edits::addBlock (m, "Input", {}, 0.0f, 0.0f) };
        for (int i = 0; i < 18; ++i)
        {
            const int slot = i + 1;
            const float x = slot < 10 ? 0.0f : 280.0f;
            const float y = static_cast<float> (slot < 10 ? slot : 19 - slot) * 56.0f;
            chain.push_back (edits::addBlock (m, types[i % 9], {}, x, y));
        }
        chain.push_back (edits::addBlock (m, "Output", {}, 280.0f, 0.0f));
        for (std::size_t i = 0; i + 1 < chain.size(); ++i)
            edits::connect (m, chain[i], 0, chain[i + 1], 0);

        rigSession.setAutoSave (false);  // never replace the user's current rig
        rigSession.loadJson (m.toJsonString());
        std::printf ("canvas-fps: %d boxes, %zu cords; settling...\n", static_cast<int> (chain.size()), chain.size() - 1);
        std::fflush (stdout);
        startTimer (1500);
    }

private:
    void timerCallback() override
    {
        auto& canvas = content.getRigEditor().getCanvas();
        if (! measuring)
        {
            canvas.resetPaintStats();
            start = yup::Time::getMillisecondCounterHiRes();
            measuring = true;
            startTimer (seconds * 1000);
            return;
        }

        stopTimer();
        const auto& s = canvas.getPaintStats();
        const double elapsed = (yup::Time::getMillisecondCounterHiRes() - start) / 1000.0;
        const double fps = s.frames / elapsed;
        const double meanMs = s.frames > 0 ? s.totalMs / s.frames : 0.0;
        std::printf ("canvas-fps: %d boxes on screen, %.1f frames/s over %.1f s (60 Hz requested); paint %.2f ms mean, %.2f ms max; longest gap %.1f ms\n",
                     static_cast<int> (canvas.getBoxes().size()), fps, elapsed, meanMs, s.maxMs, s.maxGapMs);
        const bool pass = canvas.getBoxes().size() >= 20 && fps >= 59.0 && meanMs < 8.0;
        std::printf ("canvas-fps: %s\n", pass ? "PASS (>= 60 fps: every 60 Hz frame painted, paint under half a frame)" : "FAIL");
        std::fflush (stdout);
        auto* app = yup::YUPApplication::getInstance();
        app->setApplicationReturnValue (pass ? 0 : 1);
        yup::MessageManager::callAsync ([app] { app->systemRequestedQuit(); });
    }

    MainComponent& content;
    int seconds;
    bool measuring = false;
    double start = 0.0;
};

//==============================================================================
/** Drives just latency: configure the device, collect measurements, print, quit. */
class LatencyRun final : private yup::Timer
{
public:
    LatencyRun (AudioEngine& audioEngine, const yup::String& deviceName, int bufferSize, double sampleRate)
        : audio (audioEngine)
    {
        auto& dm = audio.getDeviceManager();
        auto setup = dm.getAudioDeviceSetup();

        if (deviceName.isNotEmpty())
            setup.inputDeviceName = setup.outputDeviceName = deviceName;
        if (bufferSize > 0)
            setup.bufferSize = bufferSize;
        if (sampleRate > 0.0)
            setup.sampleRate = sampleRate;

        setup.useDefaultInputChannels = false;
        setup.useDefaultOutputChannels = false;
        setup.inputChannels.clear();
        setup.inputChannels.setBit (0);
        setup.outputChannels.clear();
        setup.outputChannels.setBit (0);

        const auto error = dm.setAudioDeviceSetup (setup, false);  // not saved as the chosen device
        if (error.isNotEmpty() || dm.getCurrentAudioDevice() == nullptr)
        {
            std::printf ("latency: could not open the device: %s\n", error.toRawUTF8());
            finish (2);
            return;
        }

        auto* device = dm.getCurrentAudioDevice();
        std::printf ("latency: %s, %.0f Hz, %d samples. Loopback: output 1 -> input 1.\n",
                     device->getName().toRawUTF8(), device->getCurrentSampleRate(), device->getCurrentBufferSizeSamples());

        yup::String rates, sizes;
        for (auto r : device->getAvailableSampleRates())
            rates << yup::String (r, 0) << " ";
        for (auto b : device->getAvailableBufferSizes())
            sizes << b << " ";
        std::printf ("latency: device offers rates [ %s] and buffers [ %s]\n", rates.toRawUTF8(), sizes.toRawUTF8());

        if ((bufferSize > 0 && device->getCurrentBufferSizeSamples() != bufferSize)
            || (sampleRate > 0.0 && std::abs (device->getCurrentSampleRate() - sampleRate) > 0.5))
            std::printf ("latency: WARNING: the device did not accept the requested buffer/rate\n");

        std::fflush (stdout);

        probe = std::make_unique<LatencyProbe> (dm);
        startTime = yup::Time::getMillisecondCounterHiRes();
        startTimer (100);
    }

private:
    void timerCallback() override
    {
        if (auto* d = audio.getDeviceManager().getCurrentAudioDevice(); d != nullptr && d->getCurrentBufferSizeSamples() != lastBufferSize)
        {
            if (lastBufferSize != 0)
                std::printf ("latency: WARNING: buffer changed %d -> %d after %.0f ms\n", lastBufferSize,
                             d->getCurrentBufferSizeSamples(), yup::Time::getMillisecondCounterHiRes() - startTime);
            lastBufferSize = d->getCurrentBufferSizeSamples();
        }

        const auto n = probe->getNumMeasurements();
        const bool timedOut = yup::Time::getMillisecondCounterHiRes() - startTime > 12000.0;

        if (n < 10 && ! timedOut)
            return;

        stopTimer();

        auto* device = audio.getDeviceManager().getCurrentAudioDevice();
        if (n == 0 || device == nullptr)
        {
            std::printf ("latency: no impulse came back. Check the loopback cable (output 1 -> input 1) and the input gain.\n");
            finish (1);
            return;
        }

        std::vector<int> values;
        for (int i = 0; i < n; ++i)
            values.push_back (probe->getMeasurement (i));
        std::sort (values.begin(), values.end());

        const auto sr = device->getCurrentSampleRate();
        const auto median = values[values.size() / 2];
        const auto ms = median * 1000.0 / sr;

        std::printf ("latency: %d measurements, min %d, median %d, max %d samples\n", n, values.front(), median, values.back());
        std::printf ("latency: round trip %d samples = %.2f ms at %.0f Hz, %d-sample buffer (driver reports in %d + out %d)\n",
                     median, ms, sr, device->getCurrentBufferSizeSamples(),
                     device->getInputLatencyInSamples(), device->getOutputLatencyInSamples());
        std::printf ("latency: %s\n", ms < 6.0 ? "PASS (< 6 ms)" : "FAIL (>= 6 ms)");
        finish (ms < 6.0 ? 0 : 1);
    }

    void finish (int code)
    {
        std::fflush (stdout);
        probe.reset();
        auto* app = yup::YUPApplication::getInstance();
        app->setApplicationReturnValue (code);
        yup::MessageManager::callAsync ([app] { app->systemRequestedQuit(); });
    }

    AudioEngine& audio;
    std::unique_ptr<LatencyProbe> probe;
    double startTime = 0.0;
    int lastBufferSize = 0;
};

} // namespace tubarig

//==============================================================================
class TubaRigApplication final : public yup::YUPApplication
{
public:
    yup::String getApplicationName() override { return "TubaRig"; }
    yup::String getApplicationVersion() override { return "0.1.0"; }

    void initialise (const yup::String& commandLine) override
    {
        auto args = yup::StringArray::fromTokens (commandLine, true);
        for (auto& a : args)
            a = a.unquoted();

        tubarig::theme::loadSaved();  // before any window paints

        const auto argValue = [&args] (const char* name) -> yup::String
        {
            const auto i = args.indexOf (name);
            return (i >= 0 && i + 1 < args.size()) ? args[i + 1] : yup::String();
        };

        if (args.contains ("--latency"))
        {
            audio = std::make_unique<tubarig::AudioEngine> (gamepadQueue);
            audio->start (false);
            latencyRun = std::make_unique<tubarig::LatencyRun> (*audio, argValue ("--device"),
                                                                argValue ("--buffer").getIntValue(),
                                                                argValue ("--rate").getDoubleValue());
            return;
        }

        gamepad = std::make_unique<tubarig::GamepadInput> (gamepadQueue, rumbleQueue);
        audio = std::make_unique<tubarig::AudioEngine> (gamepadQueue);
        audio->getEngine().setRumbleQueue (&rumbleQueue);

        rig = std::make_unique<tubarig::RigSession> (audio->getEngine());
        if (const auto rigPath = argValue ("--rig"); rigPath.isNotEmpty())
        {
            if (auto r = rig->loadFile (yup::File::getCurrentWorkingDirectory().getChildFile (rigPath)); r.failed())
            {
                std::printf ("TubaRig: %s\n", r.getErrorMessage().toRawUTF8());
                rig->loadStartupRig();
            }
        }
        else
        {
            rig->loadStartupRig();
        }

        if (const auto bindingsPath = argValue ("--bindings"); bindingsPath.isNotEmpty())
        {
            if (auto r = rig->loadBindingsFile (yup::File::getCurrentWorkingDirectory().getChildFile (bindingsPath)); r.failed())
                std::printf ("TubaRig: %s\n", r.getErrorMessage().toRawUTF8());
        }
        else
        {
            rig->loadStartupBindings();
        }

        if (! args.contains ("--no-audio"))
        {
            const auto error = audio->start();
            if (error.isNotEmpty())
                yup::Logger::outputDebugString ("TubaRig: audio device error: " + error);
        }

        window = std::make_unique<tubarig::MainWindow> (*audio, *gamepad, *rig);
        window->centreWithSize ({ 1280, 760 });
        window->setVisible (true);

        window->getContent().showView (argValue ("--view"));

        if (args.contains ("--gamepad-rate"))
        {
            const auto secs = argValue ("--gamepad-rate").getIntValue();
            rateRun = std::make_unique<tubarig::GamepadRateRun> (*gamepad, window->getContent(), secs >= 2 ? secs : 5);
        }

        if (args.contains ("--canvas-fps"))
        {
            const auto secs = argValue ("--canvas-fps").getIntValue();
            fpsRun = std::make_unique<tubarig::CanvasFpsRun> (*rig, window->getContent(), secs >= 2 ? secs : 5);
        }
    }

    void shutdown() override
    {
        rateRun.reset();
        fpsRun.reset();

        // Neither a latency run nor --no-audio should overwrite the user's saved device state
        if (audio != nullptr && latencyRun == nullptr && audio->isStarted())
            audio->saveDeviceState();

        latencyRun.reset();

        if (rig != nullptr)
            rig->saveOnQuit();  // auto-save on quit, into the backup ring

        window.reset();
        audio.reset();
        rig.reset();
        gamepad.reset();
    }

private:
    tubarig::GamepadQueue gamepadQueue;
    tubarig::RumbleQueue rumbleQueue;  // Rumble binding block -> gamepad poll thread
    std::unique_ptr<tubarig::GamepadInput> gamepad;
    std::unique_ptr<tubarig::AudioEngine> audio;
    std::unique_ptr<tubarig::RigSession> rig;
    std::unique_ptr<tubarig::MainWindow> window;
    std::unique_ptr<tubarig::GamepadRateRun> rateRun;
    std::unique_ptr<tubarig::CanvasFpsRun> fpsRun;
    std::unique_ptr<tubarig::LatencyRun> latencyRun;
};

START_YUP_APPLICATION (TubaRigApplication)
