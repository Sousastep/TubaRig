// SPDX-License-Identifier: GPL-2.0-or-later
//
// TubaRig app. Modes:
//   TubaRig [--rig FILE] [--bindings FILE] [--visuals FILE] [--no-audio]
//                                   the app (a .tubarig.json / .tubabind.json / .tubavfx.json; default: the last ones)
//   TubaRig --no-audio              open the UI without starting CoreAudio (never triggers macOS Mic prompt)
//   TubaRig --view bindings         start in the Binding editor (or --view visuals, --view perform)
//   TubaRig --theme light|dark|hc [--biome pd|drafting|underpass|cut-paper|night-garden|loom|mecha-hud|cyberdeck|callout|black-tide|jellybean|ion-kiln|mossgrove|sporeglow|clearwater] [--split] [--zoom FACTOR] [--biome-gallery] [--size WIDTHxHEIGHT] [--snapshot FILE.png [--panels] [--select BLOCK] [--gamepad-demo idle|active|alternate|disconnected|replay|denied|elite2|standard]]
//                                   process-only appearance, optional 2x content capture and quit (--panels: with the
//                                   palette and the side panel; --select: this block selected; --gamepad-demo: made-up input in the gamepad display)
//   TubaRig --gamepad-rate [secs]   measure gamepad event rate, idle and redrawing (just gamepad-rate)
//   TubaRig --canvas-fps [secs] [--zoom-sweep]
//                                   shown patch, or a 20-box Rig with meters (just canvas-fps); the sweep zooms every frame
//   TubaRig --latency [--device NAME] [--buffer N] [--rate HZ]
//                                   loopback round-trip latency (just latency)

#include "app/audio/AudioEngine.h"
#include "shared/RigSession.h"
#include "app/plugins/PluginManager.h"
#include "app/audio/LatencyProbe.h"
#include "shared/io/AiControl.h"
#include "engine/control/Studio.h"
#include "shared/io/GamepadInput.h"
#include "shared/io/MidiDevices.h"
#include "shared/io/OscOutput.h"
#include "app/editor/BindingEditor.h"
#include "app/editor/RigEditor.h"
#include "app/ui/SideTab.h"
#include "engine/graph/RigEdits.h"
#include "app/ui/BellPreview.h"
#include "app/ui/GainStrip.h"
#include "app/ui/ActiveBindings.h"
#include "app/ui/CaptureSettings.h"
#include "app/ui/GamepadLayout.h"
#include "app/ui/GamepadView.h"
#include "app/ui/InputMonitoring.h"
#include "app/ui/MidiMonitorView.h"
#include "app/ui/MidiWindow.h"
#include "shared/AutoGainPoll.h"
#include "shared/ControlStatus.h"
#include "app/ui/PresetsWindow.h"
#include "app/ui/ScriptWindow.h"
#include "scripting/YdspHost.h"
#include "app/ui/TakesWindow.h"
#include "app/ui/PaneZoom.h"
#include "app/ui/TextDraw.h"
#include "app/ui/Theme.h"
#include "app/ui/Biome.h"
#include "app/ui/BiomeGalleryWindow.h"
#include "app/ui/ContentSize.h"
#include "app/ui/FloatAbove.h"
#include "app/ui/TransportBar.h"
#include "app/ui/WindowBounds.h"

#include <yup_audio_gui/yup_audio_gui.h>
#include <yup_gui_widgets/yup_gui_widgets.h>

#include <SDL3/SDL.h>

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <string>
#include <functional>
#include <map>
#include <set>
#include <memory>
#include <optional>
#include <utility>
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
/** A toolbar button in three parts: its left third steps back, its right third steps on (dim < and >
    mark them), and its middle does the button's own thing. */
class StepButton : public yup::TextButton
{
public:
    enum class Region { previous, middle, next };

    /** Where the press that caused this click landed. A click from the keyboard is the middle. */
    Region takeRegion() noexcept { return std::exchange (region, Region::middle); }

    void mouseDown (const yup::MouseEvent& e) override
    {
        const float x = e.getPosition().getX() / std::max (1.0f, getWidth());
        region = x < 1.0f / 3.0f ? Region::previous : x > 2.0f / 3.0f ? Region::next : Region::middle;
        yup::TextButton::mouseDown (e);
    }

protected:
    void paintButton (yup::Graphics& g) override
    {
        yup::TextButton::paintButton (g);
        g.setFillColor (tubarig::theme::colors.dim);
        const auto font = yup::ApplicationTheme::getGlobalTheme()->getDefaultFont().withHeight (11.0f);
        g.fillFittedText ("<", font, { 3.0f, 0.0f, 10.0f, getHeight() }, yup::Justification::centerLeft);
        g.fillFittedText (">", font, { getWidth() - 13.0f, 0.0f, 10.0f, getHeight() }, yup::Justification::centerRight);
    }

private:
    Region region = Region::middle;
};

/** The toolbar's View button: its sides step through the views (rig, bindings, visuals, perform),
    its middle toggles Split view (rig and bindings side by side). A blue bar under the button sits
    under the quarter of the view shown (under the first two in Split view). */
class ViewButton final : public StepButton
{
public:
    /** Quarters lit: rig 0, bindings 1, visuals 2, perform 3; split lights 0 and 1. */
    void setIndicator (int first, int count)
    {
        litFirst = first;
        litCount = count;
        repaint();
    }

protected:
    void paintButton (yup::Graphics& g) override
    {
        StepButton::paintButton (g);
        const float quarter = getWidth() / 4.0f;
        g.setFillColor (tubarig::theme::colors.blue);
        g.fillRect (quarter * static_cast<float> (litFirst) + 4.0f, getHeight() - 4.0f, quarter * static_cast<float> (litCount) - 8.0f, 3.0f);
    }

private:
    int litFirst = 0, litCount = 1;
};

//==============================================================================
/** Rec (PLAN_CAPTURE 12a): a click starts or stops a take; a right-click (or ctrl-click) opens
    its settings. Red while recording. */
class RecButton final : public yup::TextButton
{
public:
    std::function<void()> onMenu;

    void setRecording (bool recording)
    {
        if (recording == shownRecording)
            return;
        shownRecording = recording;
        updateColors();
    }

    /** Again after the theme or biome changed. */
    void updateColors()
    {
        const bool recording = shownRecording;
        const auto& colors = tubarig::theme::colors;
        setColor (yup::TextButton::Style::backgroundColorId, recording ? std::optional<yup::Color> (colors.red) : std::nullopt);
        setColor (yup::TextButton::Style::textColorId, recording ? std::optional<yup::Color> (colors.invertedInk) : std::nullopt);
        repaint();
    }

    void mouseDown (const yup::MouseEvent& e) override
    {
        if ((e.isRightButtonDown() || e.getModifiers().isControlDown()) && onMenu)
        {
            onMenu();
            return;
        }
        yup::TextButton::mouseDown (e);
    }

private:
    bool shownRecording = false;
};

//==============================================================================
class MainComponent final : public yup::Component
    , private yup::Timer
{
public:
    MainComponent (AudioEngine& audioEngine, GamepadInput& gamepadInput, MidiDevices& midiDevices, OscOutput& oscOutput, RigSession& rigSession, PluginManager& pluginManager, bool transientLayout)
        : audio (audioEngine)
        , gamepad (gamepadInput)
        , midi (midiDevices)
        , osc (oscOutput)
        , rig (rigSession)
        , plugins (pluginManager)
        , meterBank (audioEngine.getEngine())
        , rigEditor (rigSession, audioEngine.getEngine(), meterBank)
        , bindingsDocument (rigSession, audioEngine.getEngine())
        , bindingEditor (rigSession, bindingsDocument)
        , visualsDocument (rigSession)
        , visualsEditor (rigSession, visualsDocument)
        , bellPreview (rigSession)
        , gainStrip (rigSession, meterBank)
        , activeBindings (rigSession, audioEngine.getEngine())
        , gamepadView (gamepadInput.getState())
        , midiMonitor (midiDevices, oscOutput)
        , transportBar (audioEngine.getEngine())
    {
        rigEditor.getInspector().setPlugins (plugins);
        rigEditor.getInspector().onEditScript = [this] (const std::string& block, const std::optional<std::string>& text) { showScript (block, text); };
        addAndMakeVisible (transportBar);
        powerButton.onClick = [this] { togglePower(); };
        updatePowerButton();
        addAndMakeVisible (powerButton);

        viewButton.onClick = [this]
        {
            switch (viewButton.takeRegion())
            {
                case StepButton::Region::previous: showView (static_cast<View> ((static_cast<int> (view) + 3) % 4)); break;
                case StepButton::Region::next: showView (static_cast<View> ((static_cast<int> (view) + 1) % 4)); break;
                case StepButton::Region::middle: setSplit (! split); break;
            }
        };
        addAndMakeVisible (viewButton);
        learnButton.onClick = [this] { learnOn = ! learnOn; updateLearning(); };
        addAndMakeVisible (learnButton);
        aiButton.onClick = [this] { setAiControl (! aiControl.isEnabled()); };
        addAndMakeVisible (aiButton);
        setUpStudio();
        loadCaptureSettings();
        recButton.onClick = [this] { toggleRecording(); };
        recButton.onMenu = [this] { showRecMenu(); };
        updateRecButton();
        addAndMakeVisible (recButton);
        addChildComponent (bindingEditor);
        addChildComponent (visualsEditor);
        addChildComponent (activeBindings);
        addChildComponent (bellPreview);
        bindingEditor.onLearned = [this] (const yup::String& what) { flash (what); };
        const auto showRigBlock = [this] (const std::string& node, const std::string& param)
        {
            // Select the Target's block on the Rig canvas: in Split view (the Rig side becomes
            // active, so the Inspector shows it) if the Rig canvas isn't on screen. After the
            // click, as Split view reparents the side panels.
            yup::MessageManager::callAsync ([safe = yup::Component::SafePointer<MainComponent> (this), node, param]
            {
                if (safe == nullptr)
                    return;
                if (! safe->rig.getModel().findNode (yup::String (node)).isValid())
                {
                    safe->flash (yup::String ("no block ") + node + " in the rig");
                    return;
                }
                if (safe->view == View::visuals)
                    safe->showView (View::rig);  // the Visuals canvas isn't part of Split view
                else if (! safe->rigEditor.isShowing())
                    safe->setSplit (true);
                if (safe->split && safe->view != View::rig)
                    safe->setActiveSplitView (View::rig);
                if (! param.empty())
                    safe->openSidePanel();  // the parameter is marked there
                safe->rigEditor.select (node, param);
            });
        };
        bindingEditor.onShowRigBlock = showRigBlock;
        visualsEditor.onShowRigBlock = showRigBlock;
        // ToVisuals <-> FromBindings: the other canvas, with the blocks of that name. After the
        // click, as leaving Split view reparents the side panels.
        const auto showPaired = [this] (View where, const std::string& type, const std::string& name)
        {
            const auto& model = where == View::visuals ? static_cast<const BindingModel&> (rig.getVisuals()) : rig.getBindings();
            if (visuals::blocksNamed (model, type, name).empty())
                return false;
            yup::MessageManager::callAsync ([safe = yup::Component::SafePointer<MainComponent> (this), where, type, name]
            {
                if (safe == nullptr)
                    return;
                safe->showView (where);
                (where == View::visuals ? safe->visualsEditor : safe->bindingEditor).focusNamed (type, name);
            });
            return true;
        };
        bindingEditor.onShowPaired = [showPaired] (const std::string& type, const std::string& name) { return showPaired (View::visuals, type, name); };
        visualsEditor.onShowPaired = [showPaired] (const std::string& type, const std::string& name) { return showPaired (View::bindings, type, name); };
        // VFX Send -> the FromRig blocks that read it (a right-click there comes back)
        rigEditor.onShowFromRig = [this] (const std::string& id)
        {
            const auto readers = visuals::fromRigReading (rig.getVisuals(), rig.getModel(), id);
            if (readers.empty())
                return false;
            yup::MessageManager::callAsync ([safe = yup::Component::SafePointer<MainComponent> (this), readers]
            {
                if (safe == nullptr)
                    return;
                safe->showView (View::visuals);
                safe->visualsEditor.focusAll (readers);
            });
            return true;
        };
        rigEditor.onNeedPanel = [this] { openSidePanel(); };
        rigEditor.onTogglePalette = [this] { toggleSidebar (rigPaletteBar); };
        bindingEditor.onTogglePalette = [this] { toggleSidebar (bindingPaletteBar); };
        visualsEditor.onTogglePalette = [this] { toggleSidebar (visualsPaletteBar); };
        rigEditor.onTogglePanel = bindingEditor.onTogglePanel = visualsEditor.onTogglePanel = [this] { toggleSidebar (panelBar); };
        columnTab.onClick = [this] { toggleSidebar (split ? splitColumnBar : columnBar); };
        addAndMakeVisible (columnTab);
        rigEditor.onAskFocusKey = [this] (const std::string& id) { askFocusKey (View::rig, id); };
        bindingEditor.onAskFocusKey = [this] (const std::string& id) { askFocusKey (View::bindings, id); };
        visualsEditor.onAskFocusKey = [this] (const std::string& id) { askFocusKey (View::visuals, id); };
        rigEditor.onPaletteHelp = [this] (bool showing) { showPaletteHelpFor (View::rig, showing); };
        bindingEditor.onPaletteHelp = [this] (bool showing) { showPaletteHelpFor (View::bindings, showing); };
        rigEditor.getInspector().outputPairNames = [this] { return audio.getOutputPairNames(); };
        rigEditor.getInspector().inputChannelNames = [this] { return audio.getInputChannelNames(); };
        rigEditor.getInspector().onParamClicked = [this] (const std::string& node, const std::string& param, bool learn)
        {
            if (! bindingEditor.isLearning() && ! learn)
                return false;
            bindingEditor.learnTarget (node, param);  // Option-click: Learn for this one click
            return true;
        };
        rigEditor.getInspector().onBoundParamClicked = [this] (const std::string& node, const std::string& param)
        {
            // Show the Targets driving it: in Split view (the Rig side stays active) if the
            // Bindings canvas isn't on screen
            std::set<std::string> targets;
            for (const auto& b : rig.getBoundParams())
                if (b.node == node && b.param == param)
                    targets.insert (b.targets.begin(), b.targets.end());
            if (targets.empty())
                return;
            // After the click: Split view moves the Inspector to another parent
            yup::MessageManager::callAsync ([safe = yup::Component::SafePointer<MainComponent> (this), targets]
            {
                if (safe == nullptr)
                    return;
                if (! safe->bindingEditor.isShowing())
                    safe->setSplit (true);
                safe->bindingEditor.highlight (targets);
            });
        };
        updateViewButtons();

        settingsButton.setButtonText ("Audio...");
        settingsButton.onClick = [this] { showAudioSettings(); };
        addAndMakeVisible (settingsButton);
        midiButton.setButtonText ("MIDI...");
        midiButton.onClick = [this] { showMidiSettings(); };
        addAndMakeVisible (midiButton);

        // MIDI devices: Learn, the monitor, the bindings' device menus
        midi.onInput = [this] (const IoDevice& device, const MidiInEvent& e) { bindingEditor.learnFromMidi (device, e); };
        midi.onDevicesChanged = [this]
        {
            resized();
            midiMonitor.repaint();
            if (midiWindow != nullptr)
                midiWindow->refresh();
        };
        bindingEditor.getSettingsPanel().midiDevices = [this] (bool inputs) { return midi.getOpen (inputs); };

        presetsButton.setButtonText ("Presets...");
        presetsButton.onClick = [this] { showPresets(); };
        addAndMakeVisible (presetsButton);

        addAndMakeVisible (rigEditor);

        themeButton.onClick = [this]
        {
            tubarig::theme::cycleMode();
            refreshAppearance();
        };
        updateThemeButton();
        addAndMakeVisible (themeButton);

        biomeButton.onClick = [this]
        {
            switch (biomeButton.takeRegion())
            {
                case StepButton::Region::previous: activateBiome (biome::neighbour (biome::active(), -1)); break;
                case StepButton::Region::next: activateBiome (biome::neighbour (biome::active(), 1)); break;
                case StepButton::Region::middle: showBiomeMenu(); break;
            }
        };
        updateBiomeButton();
        addAndMakeVisible (biomeButton);
        biome::setChangeCallback ([this, alive = SafePointer<yup::Component> (this)]
        {
            if (alive == nullptr)
                return;
            updateBiomeButton();
            // refreshAppearance() also reaches here via biome::themeChanged().
            if (biomeGallery)
                biomeGallery->refresh();
            repaintAll();  // the panels and windows take the biome's colours too
        });

        tubarig::theme::startSystemObserver ([this, alive = SafePointer<yup::Component> (this)]
        {
            if (alive != nullptr)
                refreshAppearance();
        });

        addAndMakeVisible (gamepadView);
        addAndMakeVisible (midiMonitor);
        addAndMakeVisible (gainStrip);

        overflowButton.setButtonText (">>");
        overflowButton.onClick = [this] { showOverflowMenu(); };
        addChildComponent (overflowButton);

        persistZoom = ! transientLayout;
        if (persistZoom)
            loadZooms();

        gamepad.onActiveChanged = [this]
        {
            gamepadView.setControllerName (gamepad.getActiveName());
            gamepadView.setOptionalButtons (gamepadlayout::optionalButtonsFromMask (gamepad.getActiveButtons()));
            gamepadView.setInputMonitoringGranted (tubarig::checkInputMonitoring() == tubarig::InputMonitoringAccess::granted);
        };
        gamepadView.setControllerName (gamepad.getActiveName());
        gamepadView.setOptionalButtons (gamepadlayout::optionalButtonsFromMask (gamepad.getActiveButtons()));

        startTimerHz (60);
    }

    /** The canvas on screen (just canvas-fps; with --view visuals, that one). */
    Canvas& getShownCanvas() noexcept { return view == View::visuals ? visualsEditor.getCanvas() : view == View::bindings ? bindingEditor.getCanvas() : rigEditor.getCanvas(); }
    bool isShowingRig() const noexcept { return view == View::rig; }
    void showView (const yup::String& name)
    {
        if (name == "rig")
            showView (View::rig);
        else if (name == "bindings")
            showView (View::bindings);
        else if (name == "visuals")
            showView (View::visuals);
        else if (name == "perform")
            showView (View::perform);
    }

    void configureCanvases (bool startSplit, std::optional<float> scale, bool captureLayout)
    {
        if (startSplit)
            setSplit (true);
        if (captureLayout)
        {
            // Leave room for the patch at 1280x760, retaining the bell preview.
            collapsed[rigPaletteBar] = collapsed[bindingPaletteBar] = collapsed[visualsPaletteBar] = collapsed[panelBar] = true;
            applySidebars();
        }
        for (auto* canvas : { &rigEditor.getCanvas(), &bindingEditor.getCanvas(), &visualsEditor.getCanvas() })
        {
            if (! canvas->isShowing())
                continue;
            if (scale)
                canvas->setZoom (*scale);  // Canvas clamps to 0.25..4
            canvas->centreOnBoxes();
        }
    }

    /** Selects a block of the canvas on screen (--select). */
    void selectBlock (const std::string& id) { getShownCanvas().setSelection ({ id }); }

    /** Made-up input in the gamepad display (--gamepad-demo, snapshots only). False if its artwork is missing. */
    bool setGamepadDemo (const gamepadlayout::GamepadDemo& demo)
    {
        gamepadView.setDemo (demo);
        return gamepadView.hasAllArt();
    }

    void setInputMonitoringGranted (bool granted) { gamepadView.setInputMonitoringGranted (granted); }

    /** Live redraw on or off (off = idle phase of just gamepad-rate). On, the benchmarks
        (gamepad-rate's redraw phase, canvas-fps) repaint the whole window every frame;
        normally only what changed repaints. */
    void setRedrawing (bool shouldRedraw) { redrawing = shouldRedraw; forceRedraw = shouldRedraw; }

    void resized() override
    {
        auto area = getLocalBounds();
        layoutToolbar (area.removeFromTop (toolbarHeight).reduced (8.0f, 6.0f));

        // The right column: collapsed, only its strip stays (in Split view it holds the side panel)
        const bool columnShown = ! collapsed[split ? splitColumnBar : columnBar];
        auto right = area.removeFromRight (columnShown ? rightColumn : 0.0f);
        columnTab.setName (split ? "Inspector" : "Controller");
        columnTab.setCollapsed (! columnShown);
        columnTab.layout (area);
        gainStrip.setVisible (view == View::perform || columnShown);
        gamepadView.setVisible (! split && columnShown);
        midiMonitor.setVisible (! split && columnShown);
        updateBellPreview();
        updateSidePanel();
        const float strip = 230.0f;
        gainStrip.setWide (view == View::perform);
        rigEditor.setPaneZooms (zooms[palettePane], zooms[inspectorPane]);
        bindingEditor.setPaneZooms (zooms[palettePane], zooms[inspectorPane]);
        visualsEditor.setPaneZooms (zooms[palettePane], zooms[inspectorPane]);
        candidateBanner = {};
        if (! shownCandidate.empty() && (view == View::rig || view == View::bindings))
        {
            candidateBanner = area.removeFromTop (bannerHeight);
            auto b = candidateBanner.reduced (6.0f, 3.0f);
            candidateBackButton.setBounds (b.removeFromRight (110.0f));
            b.removeFromRight (6.0f);
            candidateApplyButton.setBounds (b.removeFromRight (90.0f));
        }
        candidateApplyButton.setVisible (! candidateBanner.isEmpty());
        candidateBackButton.setVisible (! candidateBanner.isEmpty());
        if (view == View::perform)
        {
            // Perform view (PLAN.md §5): Active Bindings over a big Gain Strip; the controller on the right
            const float z = zooms[performPane];
            zoom::setBounds (gainStrip, area.removeFromBottom (std::max (strip, area.getHeight() * 0.5f)), z);
            zoom::setBounds (activeBindings, area, z);
            if (bellPreview.isVisible())
                bellPreview.setBounds (right.removeFromBottom (std::min (240.0f, std::round (right.getHeight() * 0.4f))));
            layoutController (right);
        }
        else
        {
            zoom::setBounds (gainStrip, right.removeFromBottom (strip), 1.0f);
            if (split)
            {
                // Both side panels sit in the right column, one visible (updateSidePanel); the
                // controller view hides
                zoom::setBounds (rigEditor.getInspector(), right, zooms[inspectorPane]);
                zoom::setBounds (bindingEditor.getSettingsPanel(), right, zooms[inspectorPane]);
            }
            else
            {
                if (view == View::visuals)
                    bellPreview.setBounds (right.removeFromTop (gamepadlayout::bellHeight (right.getHeight(), midiMonitor.getPreferredHeight(), rightColumn + BellPreview::captionHeight)));
                layoutController (right);
            }
        }
        if (split)
        {
            auto left = area.removeFromLeft (std::round (area.getWidth() * 0.5f));
            rigEditor.setBounds (left);
            area.removeFromLeft (1.0f);  // the divider (paint)
            bindingEditor.setBounds (area);
        }
        else
        {
            rigEditor.setBounds (area);
            bindingEditor.setBounds (area);
            visualsEditor.setBounds (area);
        }
    }

    /** The gamepad view, with the MIDI monitor under it (at most half the column, and never so much that
        the gamepad's controls don't fit). */
    void layoutController (yup::Rectangle<float> r)
    {
        midiMonitor.setBounds (r.removeFromBottom (gamepadlayout::monitorHeight (r.getHeight(), midiMonitor.getPreferredHeight())));
        gamepadView.setBounds (r);
    }

    /** Zooms the pane under a point (this component's coordinates): +1 in, -1 out, 0 back to 100 %.
        Returns false if no pane is there. */
    bool zoomPaneAt (yup::Point<float> p, int direction)
    {
        const int pane = paneAt (p);
        if (pane < 0)
            return false;
        if (pane == rigCanvasPane || pane == bindingCanvasPane || pane == visualsCanvasPane)
        {
            auto& canvas = pane == rigCanvasPane ? rigEditor.getCanvas() : pane == bindingCanvasPane ? bindingEditor.getCanvas() : visualsEditor.getCanvas();
            if (direction == 0)
                canvas.setZoom (1.0f);
            else
                canvas.zoomBy (direction > 0 ? zoom::step : 1.0f / zoom::step, canvas.getLocalPoint (this, p));
            zooms[pane] = canvas.getZoom();
        }
        else
        {
            zooms[pane] = zoom::stepped (zooms[pane], direction);
            resized();
        }
        saveZooms();
        repaint();
        return true;
    }

    /** The letter (upper case), digit (the keypad's too) or sign on a key; 0 for any other key. From the
        key: KeyPress::getTextCharacter() is SDL's scancode in YUP's SDL windows (YUP_UPSTREAM). */
    static char32_t characterOf (const yup::KeyPress& key)
    {
        const int k = key.getKey();
        if (k >= yup::KeyPress::kp0Key && k <= yup::KeyPress::kp9Key)
            return U'0' + static_cast<char32_t> (k - yup::KeyPress::kp0Key);
        return k > ' ' && k < 127 ? static_cast<char32_t> (k) : U'\0';
    }

    /** A key press before anything else sees it: while a block waits for its quick-focus key, that key
        (Delete: none; Esc: leave it as it was). True if it was used. */
    bool takeFocusKey (const yup::KeyPress& key)
    {
        if (! awaitingKey)
            return false;
        const auto mods = key.getModifiers();
        const int k = key.getKey();
        const bool remove = k == yup::KeyPress::backspaceKey || k == yup::KeyPress::deleteKey;
        const char chosen = focuskeys::normalise (characterOf (key));
        if (mods.isCommandDown() || mods.isControlDown() || mods.isAltDown())
        {
            endFocusKey();
            return false;  // another shortcut
        }
        if (k == yup::KeyPress::escapeKey)
        {
            endFocusKey();
            flash ("Quick-focus key: no change");
        }
        else if (remove || chosen != 0)
        {
            const auto [v, id] = *awaitingKey;
            endFocusKey();
            if (! remove)
                for (const auto other : { View::rig, View::bindings, View::visuals })
                    if (other != v)
                        withEditor (other, [&] (auto& e) { e.setFocusKey ({}, chosen); });  // one block per key
            withEditor (v, [&, block = id] (auto& e) { e.setFocusKey (block, remove ? '\0' : chosen); });
            flash (remove ? yup::String ("Quick-focus key removed") : "Press " + yup::String (std::string (1, chosen)) + " to come back to this block");
        }
        else if (characterOf (key) != 0)
            flash ("Not that one: a letter but C or T, or a digit");
        return true;
    }

    /** Stops waiting for a quick-focus key (also on any click). */
    void endFocusKey()
    {
        if (! awaitingKey)
            return;
        withEditor (awaitingKey->first, [] (auto& e) { e.getCanvas().setAwaitingKey ({}); });
        awaitingKey.reset();
    }

    /** A mouse-down anywhere (before the component under it sees it): in Split view the editor
        clicked becomes the active one (its side panel shows, Presets... opens on its kind). */
    void noteMouseDown (yup::Point<float> p)
    {
        if (! split)
            return;
        const auto inside = [&] (yup::Component& c) { return c.isVisible() && c.getBounds().contains (p); };
        if (inside (rigEditor) && view != View::rig)
            setActiveSplitView (View::rig);
        else if (inside (bindingEditor) && view != View::bindings)
            setActiveSplitView (View::bindings);
    }

    /** A quick-focus key brings its block into view. T taps the tempo; C clears every red clip indicator (the Gain Strip's and the blocks'
        meters'). The canvas and the other views pass unused keys up to here. */
    bool keyDown (const yup::KeyPress& key, const yup::Point<float>&) override
    {
        const auto mods = key.getModifiers();
        const auto c = characterOf (key);
        if (mods.isCommandDown() && ! mods.isControlDown() && ! mods.isAltDown() && c == U'B')
        {
            showBiomeMenu();
            return true;
        }
        if (mods.isCommandDown() && ! mods.isControlDown() && ! mods.isAltDown() && ! mods.isShiftDown() && c == U'I' && view != View::perform)
        {
            toggleSidebar (split ? splitColumnBar : panelBar);  // the side panel (Perform has none)
            return true;
        }
        if (mods.isCommandDown() || mods.isControlDown() || mods.isAltDown())
            return false;
        if (c == U'T')
        {
            transportBar.tap();
            return true;
        }
        if (c == U'C')
        {
            clearClipIndicators();
            return true;
        }
        return focusByKey (focuskeys::normalise (c));
    }

    /** Auto Gain blocks: say when one starts listening, and write a finished calibration's Gain
        (and Calibrate off) into the rig, one undo step. */
    void pollAutoGains() { autoGains.poll (audio.getEngine(), rig, [this] (const yup::String& text) { flash (text); }); }

    void clearClipIndicators()
    {
        meterBank.clearLatches();
        gainStrip.repaint();
        rigEditor.repaint();
        flash ("Cleared the clip indicators");
    }

    void paint (yup::Graphics& g) override
    {
        const auto& colors = tubarig::theme::colors;
        g.setFillColor (colors.surface);
        g.fillAll();

        const auto font = yup::ApplicationTheme::getGlobalTheme()->getDefaultFont().withHeight (12.0f);
        if (! candidateBanner.isEmpty())
        {
            g.setFillColor (colors.focus.withAlpha (0.18f));
            g.fillRect (candidateBanner);
            g.setFillColor (colors.ink);
            auto text = candidateBanner.reduced (10.0f, 0.0f);
            text.removeFromRight (220.0f);
            tubarig::text::fillLine (g, "Candidate \"" + yup::String (shownCandidate) + "\" (read-only): ringed blocks are added or changed",
                                     font, text, yup::Justification::centerLeft);
        }
        if (! statusArea.isEmpty())
        {
            g.setFillColor (colors.ink);
            tubarig::text::fillLine (g, statusText(), font, statusArea, yup::Justification::centerLeft);
        }

        g.setStrokeWidth (1.0f);
        g.setStrokeColor (colors.line);
        g.strokeLine (0.0f, toolbarHeight, getWidth(), toolbarHeight);
        if (split && view != View::perform)
        {
            const float x = rigEditor.getRight() + 0.5f;
            g.strokeLine (x, toolbarHeight, x, getHeight());
        }
    }

    void paintOverChildren (yup::Graphics& g) override
    {
        // High Contrast: an accent bar under active toggles (their outlines come from the
        // theme palette's outline role, set in theme::apply)
        if (! tubarig::theme::isHighContrast())
            return;
        const auto& colors = tubarig::theme::colors;
        if (audio.getEngine().isPowered() && powerButton.isVisible())
        {
            g.setFillColor (colors.green);
            g.fillRect (powerButton.getBounds().reduced (6.0f, 0.0f).removeFromBottom (3.0f));
        }
        if (bindingEditor.isLearning() && learnButton.isVisible())
        {
            g.setFillColor (colors.blue);
            g.fillRect (learnButton.getBounds().reduced (6.0f, 0.0f).removeFromBottom (3.0f));
        }
        if (aiControl.isEnabled() && aiButton.isVisible())
        {
            g.setFillColor (aiClients.empty() ? colors.blue : colors.green);
            g.fillRect (aiButton.getBounds().reduced (6.0f, 0.0f).removeFromBottom (3.0f));
        }
    }

    BiomeGalleryWindow& openBiomeGallery (std::optional<yup::Size<int>> size = {})
    {
        if (! biomeGallery)
        {
            BiomeGalleryWindow::Callbacks callbacks;
            callbacks.choose = [this] (biome::Id id) { activateBiome (id); };
            callbacks.closed = [this]
            {
                if (auto* top = getTopLevelComponent())
                    top->toFront (true);
                if (getShownCanvas().isShowing())
                    getShownCanvas().takeKeyboardFocus();
            };
            biomeGallery = std::make_unique<BiomeGalleryWindow> (std::move (callbacks));
        }
        biomeGallery->open (size);
        return *biomeGallery;
    }

    ~MainComponent() override
    {
        biomeGallery.reset();  // destroy the native window without raising Main on quit
        biome::clearChangeCallback();
        tubarig::theme::stopSystemObserver();
        zooms[rigCanvasPane] = rigEditor.getCanvas().getZoom();
        zooms[bindingCanvasPane] = bindingEditor.getCanvas().getZoom();
        zooms[visualsCanvasPane] = visualsEditor.getCanvas().getZoom();
        saveZooms();
        if (viewStateRestored)
            saveViewState();
    }

    /** At launch: the view (rig, bindings, visuals, perform; split) and the canvases' scroll from
        view-state.txt; a canvas whose file came from the command line (--rig, --bindings, --visuals)
        centres instead. The benchmark modes don't call it, so they neither read nor write it. */
    void restoreViewState (bool keepRigCentred, bool keepBindingsCentred, bool keepVisualsCentred)
    {
        viewStateRestored = true;
        const auto t = yup::StringArray::fromTokens (viewStateFile().loadFileAsString(), true);
        if (keepVisualsCentred || t.size() < 8)
            visualsEditor.centreNextRebuild();  // no saved scroll yet: once its canvas has its size
        for (int i = 0; i < numSidebars && 8 + i < t.size(); ++i)
            collapsed[i] = t[8 + i] == "1";
        applySidebars();  // before the scroll: it moves the canvases
        if (t.size() < 6)
            return;
        if (! keepRigCentred)
            rigEditor.restoreCanvasOffset ({ t[2].getFloatValue(), t[3].getFloatValue() });
        if (! keepBindingsCentred)
            bindingEditor.restoreCanvasOffset ({ t[4].getFloatValue(), t[5].getFloatValue() });
        if (! keepVisualsCentred && t.size() >= 8)
            visualsEditor.restoreCanvasOffset ({ t[6].getFloatValue(), t[7].getFloatValue() });
        const auto v = t[0] == "bindings" ? View::bindings : t[0] == "visuals" ? View::visuals : t[0] == "perform" ? View::perform : View::rig;
        if (t[1] == "split" && (v == View::rig || v == View::bindings))
        {
            view = v;
            setSplit (true);
        }
        else
        {
            showView (v);
        }
    }

private:
    static constexpr float toolbarHeight = 40.0f, rightColumn = 340.0f;

    enum class View { rig, bindings, visuals, perform };

    // Per-pane zoom (Cmd+= / Cmd+- / Cmd+0 over a pane), saved in ui-zoom.txt
    enum Pane { palettePane, rigCanvasPane, bindingCanvasPane, performPane, inspectorPane, visualsCanvasPane, numPanes };
    float zooms[numPanes] = { 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f };

    // Collapsed sidebars, saved in view-state.txt. panelBar: the Inspector or settings beside a single
    // canvas; columnBar: the controller, bell and Gain Strip; splitColumnBar: Split view's right
    // column, which holds the side panel.
    enum Sidebar { rigPaletteBar, bindingPaletteBar, visualsPaletteBar, panelBar, columnBar, splitColumnBar, numSidebars };
    bool collapsed[numSidebars] = {};
    SideTab columnTab { "Controller", false };

    void applySidebars()
    {
        rigEditor.setCollapsed (collapsed[rigPaletteBar], collapsed[panelBar]);
        bindingEditor.setCollapsed (collapsed[bindingPaletteBar], collapsed[panelBar]);
        visualsEditor.setCollapsed (collapsed[visualsPaletteBar], collapsed[panelBar]);
        resized();
        repaint();
    }

    void toggleSidebar (Sidebar s)
    {
        collapsed[s] = ! collapsed[s];
        if (view != View::perform)
            getShownCanvas().takeKeyboardFocus();  // not a text box that is about to hide
        applySidebars();
    }

    /** Shows the side panel if it is collapsed: something in it is about to be pointed at. */
    void openSidePanel()
    {
        if (const auto s = split ? splitColumnBar : panelBar; collapsed[s])
            toggleSidebar (s);
    }

    // Quick-focus keys (engine/graph/FocusKeys.h)
    std::optional<std::pair<View, std::string>> awaitingKey;  // the block whose key is being chosen

    template <typename Function>
    void withEditor (View v, Function&& f)
    {
        if (v == View::rig)
            f (rigEditor);
        else
            f (v == View::visuals ? visualsEditor : bindingEditor);
    }

    void askFocusKey (View v, const std::string& id)
    {
        endFocusKey();
        awaitingKey = { v, id };
        withEditor (v, [&] (auto& e) { e.getCanvas().setAwaitingKey (id); });
        flash ("Press the block's quick-focus key: a letter (not C or T) or a digit; Delete for none");
    }

    /** Brings the block with this key into view, on whichever canvas it is. Several (after an undo, or
        files loaded one by one): in turns. False if there is none. */
    bool focusByKey (char key)
    {
        std::vector<std::pair<View, std::string>> found;
        for (const auto v : { View::rig, View::bindings, View::visuals })
            withEditor (v, [&] (auto& e) { for (const auto& id : e.blocksWithKey (key)) found.push_back ({ v, id }); });
        if (found.empty())
            return false;
        std::size_t next = 0;
        for (std::size_t i = 0; i < found.size(); ++i)
            if (found[i].first == view)
                withEditor (view, [&] (auto& e) { if (e.getCanvas().getSelection() == std::set<std::string> { found[i].second }) next = (i + 1) % found.size(); });
        const auto& [v, id] = found[next];
        if (split && v != View::visuals)
            setActiveSplitView (v);
        else if (view != v)
            showView (v);
        withEditor (v, [&, block = id] (auto& e) { e.focus (block); });
        return true;
    }

    static yup::File zoomFile() { return AudioEngine::getSettingsDirectory().getChildFile ("ui-zoom.txt"); }
    static yup::File viewStateFile() { return AudioEngine::getSettingsDirectory().getChildFile ("view-state.txt"); }
    bool viewStateRestored = false;
    bool persistZoom = true;

    /** "<view> <split|single> <rig x> <rig y> <bindings x> <bindings y> <visuals x> <visuals y> <collapsed 0|1, per Sidebar>" (canvas scroll offsets). */
    void saveViewState()
    {
        const auto r = rigEditor.getCanvas().getOffset(), b = bindingEditor.getCanvas().getOffset(), x = visualsEditor.getCanvas().getOffset();
        yup::String text;
        text << (view == View::bindings ? "bindings" : view == View::visuals ? "visuals" : view == View::perform ? "perform" : "rig") << " " << (split ? "split" : "single") << " "
             << yup::String (r.getX(), 1) << " " << yup::String (r.getY(), 1) << " " << yup::String (b.getX(), 1) << " "
             << yup::String (b.getY(), 1) << " " << yup::String (x.getX(), 1) << " " << yup::String (x.getY(), 1);
        for (const bool c : collapsed)
            text << (c ? " 1" : " 0");
        const auto file = viewStateFile();
        file.getParentDirectory().createDirectory();
        file.replaceWithText (text);
    }

    void loadZooms()
    {
        const auto tokens = yup::StringArray::fromTokens (zoomFile().loadFileAsString(), true);
        for (int i = 0; i < numPanes && i < tokens.size(); ++i)
        {
            const float z = tokens[i].getFloatValue();
            const bool canvas = i == rigCanvasPane || i == bindingCanvasPane || i == visualsCanvasPane;
            if (z > 0.0f)
                zooms[i] = std::clamp (z, canvas ? 0.25f : zoom::minZoom, canvas ? 4.0f : zoom::maxZoom);
        }
        rigEditor.getCanvas().setZoom (zooms[rigCanvasPane]);
        bindingEditor.getCanvas().setZoom (zooms[bindingCanvasPane]);
        visualsEditor.getCanvas().setZoom (zooms[visualsCanvasPane]);
    }

    void saveZooms() const
    {
        if (! persistZoom)
            return;
        yup::String text;
        for (const float z : zooms)
            text << yup::String (z, 3) << " ";
        const auto file = zoomFile();
        file.getParentDirectory().createDirectory();
        file.replaceWithText (text.trim());
    }

    /** The pane at a point (this component's coordinates), or -1. */
    int paneAt (yup::Point<float> p)
    {
        auto* c = findComponentAtForMouseEvent (p);
        for (; c != nullptr && c != this; c = c->getParentComponent())
        {
            if (c == &rigEditor.getPalette() || c == &bindingEditor.getPalette() || c == &visualsEditor.getPalette())
                return palettePane;
            if (c == &rigEditor.getCanvas())
                return rigCanvasPane;
            if (c == &bindingEditor.getCanvas())
                return bindingCanvasPane;
            if (c == &visualsEditor.getCanvas())
                return visualsCanvasPane;
            if (c == &rigEditor.getInspector() || c == &bindingEditor.getSettingsPanel() || c == &visualsEditor.getSettingsPanel())
                return inspectorPane;
            if (c == &activeBindings || (c == &gainStrip && view == View::perform))
                return performPane;
        }
        return -1;
    }

    void showView (View v)
    {
        const bool alone = v == View::perform || v == View::visuals;  // not part of Split view
        if (alone && split)
            leaveSplit();
        view = v;
        rigEditor.setVisible (v == View::rig || split);
        bindingEditor.setVisible (v == View::bindings || split);
        visualsEditor.setVisible (v == View::visuals);
        activeBindings.setVisible (v == View::perform);
        updateViewButtons();
        resized();
        repaint();
    }

    /** The bell's preview: beside the Visuals canvas, and in Perform once there are visuals. */
    void updateBellPreview() { bellPreview.setVisible (! collapsed[columnBar] && (view == View::visuals || (view == View::perform && ! rig.getVisuals().isEmpty()))); }

    /** Split view: shows the active editor's side panel, or the one whose palette (or, with
        nothing selected, canvas block) is pointed at. */
    void updateSidePanel()
    {
        if (! split)
            return;
        const auto shown = paletteHelpView.value_or (view);
        const bool open = ! collapsed[splitColumnBar];
        rigEditor.getInspector().setVisible (open && shown == View::rig);
        bindingEditor.getSettingsPanel().setVisible (open && shown == View::bindings);
    }

    /** Split view: pointing at a block in either palette or canvas shows its help, without making that editor active
        (not while a value is being typed in the other's panel: hiding it would drop the text). */
    void showPaletteHelpFor (View v, bool showing)
    {
        if (! split)
            return;
        if (showing)
        {
            const bool typing = v == View::rig ? bindingEditor.getSettingsPanel().isEditing()
                                               : rigEditor.getInspector().isEditing();
            if (typing)
                return;
            paletteHelpView = v;
        }
        else if (paletteHelpView == v)  // the other palette may already have taken over
            paletteHelpView.reset();
        updateSidePanel();
    }

    /** Split view: both canvases side by side, one side panel on the right (the active editor's;
        the other's while its palette is pointed at). */
    void setSplit (bool shouldSplit)
    {
        if (shouldSplit == split)
            return;
        if (! shouldSplit)
        {
            leaveSplit();
            showView (view);
            return;
        }
        split = true;
        if (view == View::perform || view == View::visuals)
            view = View::rig;
        rigEditor.setPanelExternal (true);
        bindingEditor.setPanelExternal (true);
        addChildComponent (rigEditor.getInspector());
        addChildComponent (bindingEditor.getSettingsPanel());
        showView (view);
    }

    void leaveSplit()
    {
        if (! split)
            return;
        split = false;
        paletteHelpView.reset();
        rigEditor.setPanelExternal (false);
        bindingEditor.setPanelExternal (false);
        rigEditor.getInspector().setVisible (true);
        bindingEditor.getSettingsPanel().setVisible (true);
    }

    void setActiveSplitView (View v)
    {
        view = v;
        updateSidePanel();
        updateViewButtons();
        resized();
        repaint();
    }

    //==============================================================================
    // The toolbar: items that don't fit go into the >> overflow menu, in this order
    // (status first, BPM last); Power, Presets, View, Learn and Play never hide.
    enum Hideable { hideStatus = 1, hideTheme = 2, hideBeats = 4, hideLink = 8, hideSignature = 16, hideAudio = 32, hideTap = 64, hideBpm = 128, hideAi = 256, hideRec = 512, hideBiome = 1024 };
    static constexpr int hideOrder[] = { hideStatus, hideBiome, hideTheme, hideAi, hideBeats, hideLink, hideSignature, hideAudio, hideTap, hideRec, hideBpm };

    static int transportMask (int hiddenMask)
    {
        int m = 0;
        if (hiddenMask & hideBeats) m |= TransportBar::beatsPart;
        if (hiddenMask & hideLink) m |= TransportBar::linkPart;
        if (hiddenMask & hideSignature) m |= TransportBar::signaturePart;
        if (hiddenMask & hideTap) m |= TransportBar::tapPart;
        if (hiddenMask & hideBpm) m |= TransportBar::bpmPart;
        return m;
    }

    yup::String statusText() const
    {
        if (yup::Time::getMillisecondCounterHiRes() < flashUntil)
            return flashText;
        return (audio.getEngine().isPowered() ? yup::String() : yup::String ("POWER OFF   ")) + deviceStatus() + "   rig: " + rig.getName() + rigStatus();
    }

    static constexpr float biomeWidth = 168.0f;

    void layoutToolbar (yup::Rectangle<float> bar)
    {
        const auto font = yup::ApplicationTheme::getGlobalTheme()->getDefaultFont().withHeight (12.0f);
        laidOutStatus = statusText();
        const float statusWidth = tubarig::text::width (laidOutStatus, font) + 4.0f;
        const auto needed = [&] (int mask)
        {
            float w = 90.0f + 8.0f + 110.0f + 16.0f + 120.0f + 16.0f
                    + tubarig::TransportBar::widthFor (transportMask (mask)) + 8.0f + 100.0f;
            if ((mask & hideAudio) == 0) w += 2.0f * (80.0f + 8.0f);
            if ((mask & hideStatus) == 0) w += 16.0f + statusWidth;
            if ((mask & hideBiome) == 0) w += 8.0f + biomeWidth;
            if ((mask & hideTheme) == 0) w += 8.0f + 90.0f;
            if ((mask & hideAi) == 0) w += 8.0f + 70.0f;
            if ((mask & hideRec) == 0) w += 8.0f + recWidth;
            if (mask != 0) w += 8.0f + 32.0f;
            return w;
        };
        hiddenItems = 0;
        for (const int item : hideOrder)
        {
            if (needed (hiddenItems) <= bar.getWidth())
                break;
            hiddenItems |= item;
        }

        powerButton.setBounds (bar.removeFromLeft (90.0f));
        bar.removeFromLeft (8.0f);
        settingsButton.setVisible ((hiddenItems & hideAudio) == 0);
        if (settingsButton.isVisible())
        {
            settingsButton.setBounds (bar.removeFromLeft (80.0f));
            bar.removeFromLeft (8.0f);
        }
        midiButton.setVisible (settingsButton.isVisible());
        if (midiButton.isVisible())
        {
            midiButton.setBounds (bar.removeFromLeft (80.0f));
            bar.removeFromLeft (8.0f);
        }
        presetsButton.setBounds (bar.removeFromLeft (110.0f));
        bar.removeFromLeft (16.0f);
        viewButton.setBounds (bar.removeFromLeft (120.0f));
        bar.removeFromLeft (16.0f);
        transportBar.setHiddenParts (transportMask (hiddenItems));
        transportBar.setBounds (bar.removeFromLeft (tubarig::TransportBar::widthFor (transportMask (hiddenItems))));
        recButton.setVisible ((hiddenItems & hideRec) == 0);
        if (recButton.isVisible())
        {
            bar.removeFromLeft (8.0f);
            recButton.setBounds (bar.removeFromLeft (recWidth));
        }

        overflowButton.setVisible (hiddenItems != 0);
        if (hiddenItems != 0)
        {
            overflowButton.setBounds (bar.removeFromRight (32.0f));
            bar.removeFromRight (8.0f);
        }
        biomeButton.setVisible ((hiddenItems & hideBiome) == 0);
        if (biomeButton.isVisible())
        {
            biomeButton.setBounds (bar.removeFromRight (biomeWidth));
            bar.removeFromRight (8.0f);
        }
        themeButton.setVisible ((hiddenItems & hideTheme) == 0);
        if (themeButton.isVisible())
        {
            themeButton.setBounds (bar.removeFromRight (90.0f));
            bar.removeFromRight (8.0f);
        }
        learnButton.setBounds (bar.removeFromRight (100.0f));  // right side, left of Theme
        bar.removeFromRight (8.0f);
        aiButton.setVisible ((hiddenItems & hideAi) == 0);
        if (aiButton.isVisible())
        {
            aiButton.setBounds (bar.removeFromRight (70.0f));
            bar.removeFromRight (8.0f);
        }
        statusArea = (hiddenItems & hideStatus) == 0 ? bar.withTrimmedLeft (16.0f) : yup::Rectangle<float>();
    }

    static constexpr int biomeGalleryId = 40;
    static constexpr int biomeFirst = 20; // overflow commands below 20, transport starts at 100

    void updateBiomeButton()
    {
        for (const auto& d : biome::descriptors())
            if (d.id == biome::active())
                biomeButton.setButtonText (yup::String ("Biome: ") + d.name);
    }

    static yup::PopupMenu::Ptr makeBiomeMenu (const yup::PopupMenu::Options& options = {})
    {
        auto menu = yup::PopupMenu::create (options);
        for (const auto& d : biome::descriptors())
            if (d.available)
                menu->addItem (d.name, biomeFirst + static_cast<int> (d.id), true, d.id == biome::active());
        menu->addSeparator();
        menu->addItem (yup::String::fromUTF8 ("Biome Gallery…"), biomeGalleryId);
        return menu;
    }

    void activateBiome (biome::Id id)
    {
        if (! biome::setActive (id))
            flash ("Could not save biome.json");
    }

    void chooseBiome (int chosen)
    {
        if (chosen == biomeGalleryId)
        {
            openBiomeGallery();
            return;
        }
        for (const auto& d : biome::descriptors())
            if (d.available && chosen == biomeFirst + static_cast<int> (d.id))
            {
                activateBiome (d.id);
                return;
            }
    }

    void showBiomeMenu()
    {
        const auto anchor = biomeButton.isVisible() ? biomeButton.getBounds() : overflowButton.getBounds();
        biomeMenu = makeBiomeMenu (yup::PopupMenu::Options().withParentComponent (this).withTargetArea (anchor));
        biomeMenu->show ([this, alive = SafePointer<yup::Component> (this)] (int chosen)
        {
            if (alive != nullptr)
                chooseBiome (chosen);
        });
    }

    void showOverflowMenu()
    {
        constexpr int statusId = 1, themeLightId = 2, themeDarkId = 3, themeHcId = 4, followContrastId = 5, audioId = 6, midiId = 7, aiId = 8, recId = 9, takesId = 10, transportFirst = 100;
        overflowMenu = yup::PopupMenu::create (yup::PopupMenu::Options().withParentComponent (this).withTargetArea (overflowButton.getBounds()));
        if (hiddenItems & hideStatus)
        {
            overflowMenu->addItem (statusText(), statusId, false);
            overflowMenu->addSeparator();
        }
        transportBar.addMenuItems (*overflowMenu, transportMask (hiddenItems), transportFirst);
        if (hiddenItems & hideRec)
        {
            overflowMenu->addItem (audio.getEngine().isRecording() ? "Stop recording (" + recText() + ")" : yup::String ("Record a take"), recId);
            overflowMenu->addItem ("Takes...", takesId);
        }
        if (hiddenItems & hideAudio)
        {
            overflowMenu->addItem ("Audio settings...", audioId);
            overflowMenu->addItem ("MIDI devices...", midiId);
        }
        if (hiddenItems & hideAi)
            overflowMenu->addItem (aiClients.empty() ? yup::String ("AI control (tubarig-mcp)")
                                                     : "AI control (" + yup::String (static_cast<int> (aiClients.size())) + " connected)",
                                   aiId, true, aiControl.isEnabled());
        if (hiddenItems & hideTheme)
        {
            const auto m = tubarig::theme::mode();
            auto themeSub = yup::PopupMenu::create();
            themeSub->addItem ("Light", themeLightId, true, m == tubarig::theme::Mode::light);
            themeSub->addItem ("Dark", themeDarkId, true, m == tubarig::theme::Mode::dark);
            themeSub->addItem ("High Contrast", themeHcId, true, m == tubarig::theme::Mode::highContrast);
            themeSub->addSeparator();
            themeSub->addItem ("Follow system Increase Contrast", followContrastId, true, tubarig::theme::followSystemContrast());
            overflowMenu->addSubMenu ("Theme", themeSub);
        }
        if (hiddenItems & hideBiome)
            overflowMenu->addSubMenu ("Biome", makeBiomeMenu());
        overflowMenu->show ([this, alive = SafePointer<yup::Component> (this)] (int chosen)
        {
            if (alive == nullptr)
                return;
            if (chosen == themeLightId)
            {
                tubarig::theme::setMode (tubarig::theme::Mode::light);
                refreshAppearance();
            }
            else if (chosen == themeDarkId)
            {
                tubarig::theme::setMode (tubarig::theme::Mode::dark);
                refreshAppearance();
            }
            else if (chosen == themeHcId)
            {
                tubarig::theme::setMode (tubarig::theme::Mode::highContrast);
                refreshAppearance();
            }
            else if (chosen == followContrastId)
            {
                tubarig::theme::setFollowSystemContrast (! tubarig::theme::followSystemContrast());
                refreshAppearance();
            }
            else if (chosen == audioId)
                showAudioSettings();
            else if (chosen == midiId)
                showMidiSettings();
            else if (chosen == aiId)
                setAiControl (! aiControl.isEnabled());
            else if (chosen == recId)
                toggleRecording();
            else if (chosen == takesId)
                showTakes();
            else if (chosen >= biomeFirst && chosen < transportFirst)
                chooseBiome (chosen);
            else if (chosen >= transportFirst)
                transportBar.handleMenuItem (chosen, transportFirst);
        });
    }

    void refreshAppearance()
    {
        biome::themeChanged();
        updateThemeButton();
        repaintAll();
    }

    void repaintAll()
    {
        recButton.updateColors();
        if (auto* top = getTopLevelComponent())
            top->repaint();
        for (yup::Component* window : { static_cast<yup::Component*> (takesWindow.get()), static_cast<yup::Component*> (presetsWindow.get()),
                                        static_cast<yup::Component*> (midiWindow.get()), static_cast<yup::Component*> (settingsWindow.get()) })
            if (window != nullptr)
                window->repaint();
        repaint();
    }

    /** The AI button reads "AI: live" while a client (a running tubarig-mcp) is connected; a
        client arriving or leaving shows in the status line. Checked 4 times a second. */
    void updateAiClients()
    {
        if (++aiCheckTicks < 15)
            return;
        aiCheckTicks = 0;
        auto names = aiControl.getClients();
        std::sort (names.begin(), names.end());
        if (names == aiClients)
            return;
        for (const auto& n : names)
            if (std::find (aiClients.begin(), aiClients.end(), n) == aiClients.end())
                flash ("AI client connected: " + n);
        for (const auto& n : aiClients)
            if (std::find (names.begin(), names.end(), n) == names.end())
                flash ("AI client disconnected: " + n);
        aiClients = std::move (names);
        updateViewButtons();
        repaint();  // the High Contrast accent bar under AI
    }

    /** AI control (PLAN_AI_CONTROL.md): tubarig-mcp can reach the app while it's on. */
    void setAiControl (bool on)
    {
        if (! aiControl.setEnabled (on))
            flash ("AI control couldn't start: " + aiControl.getError());
        else
            flash (on ? "AI control ON: an AI client with tubarig-mcp can now read and edit the rig"
                      : "AI control off");
        updateViewButtons();
        repaint();  // the High Contrast accent bar under AI
    }

    //==============================================================================
    // Takes (PLAN_CAPTURE 12a): Rec records the dry input, the controllers, MIDI and tempo, and
    // the rig and bindings it started with, into <the takes folder>/<time>/ (Takes window: Change folder...)

    static yup::File getTakesDirectory() { return TakesWindow::getTakesDirectory(); }

    void loadCaptureSettings() { recordHeard = capturesettings::load (AudioEngine::getSettingsDirectory()).recordHeard; }

    void saveCaptureSettings() const
    {
        const auto dir = AudioEngine::getSettingsDirectory();
        auto settings = capturesettings::load (dir);  // keeps the takes folder
        settings.recordHeard = recordHeard;
        capturesettings::save (dir, settings);
    }

    /** "1:23  45.6 MB" (yup::String (double, 0) is full precision, not none: always one decimal) */
    yup::String recText() const
    {
        const auto& engine = audio.getEngine();
        const int seconds = static_cast<int> (engine.getTakeSeconds());
        const double mb = static_cast<double> (engine.getTakeBytes()) / (1024.0 * 1024.0);
        return yup::String (seconds / 60) + ":" + yup::String (seconds % 60).paddedLeft ('0', 2) + "  "
             + yup::String (mb, 1) + " MB";
    }

    void updateRecButton()
    {
        auto& engine = audio.getEngine();
        const bool recording = engine.isRecording();
        const bool replaying = engine.isReplaying();
        auto text = recording ? "Rec " + recText() + (engine.isTakeDamaged() ? " !" : "") : yup::String ("Rec");
        if (replaying)
        {
            const int seconds = static_cast<int> (engine.getReplayStatus().seconds);
            text = "Replay " + yup::String (seconds / 60) + ":" + yup::String (seconds % 60).paddedLeft ('0', 2);
        }
        if (recButton.getButtonText() != text)
            recButton.setButtonText (text);
        recButton.setRecording (recording);
        if (recording != wasRecording)
            studio.setRecording (recording);
        if (wasRecording && ! recording)
        {
            reportTake (engine.getLastTake());  // power off, a device change or Stop ended it
            if (takesWindow != nullptr)
                takesWindow->refresh();
        }
        wasRecording = recording;
        wasReplaying = replaying;
    }

    void reportTake (const capture::TakeSummary& take)
    {
        if (take.folder.empty())
            return;
        const auto name = yup::File (yup::String (take.folder)).getFileName();
        const int seconds = static_cast<int> (take.seconds);
        auto text = "Take saved: " + name + "  (" + yup::String (seconds / 60) + ":" + yup::String (seconds % 60).paddedLeft ('0', 2)
                  + ", " + yup::String (static_cast<double> (take.bytes) / (1024.0 * 1024.0), 1) + " MB";
        if (take.manualEdits > 0)
            text << ", " << static_cast<int> (take.manualEdits) << " manual edit" << (take.manualEdits == 1 ? "" : "s") << " not replayed";
        text << ")";
        if (take.damaged)
            text << "  DAMAGED: " << take.damage;
        if (! take.error.empty())
            text << "  " << take.error;
        flash (text);
    }

    void toggleRecording()
    {
        auto& engine = audio.getEngine();
        if (engine.isReplaying())
        {
            flash ("A take is replaying: stop it in the Takes window to record");
            showTakes();
            return;
        }
        if (engine.isRecording())
        {
            // The take is saved; then as Rec, a fresh start: a loop or a tail would play on
            engine.stopTake();
            engine.restartFresh (true, [this] (const GraphAction& action) { rig.applyGraphAction (action); });
            midi.releaseAllNotes();  // the bindings that would have ended them are gone
            updateRecButton();
            return;
        }
        if (! audio.isStarted())
        {
            flash ("No audio: nothing to record (--no-audio)");
            return;
        }
        if (const auto problem = capturesettings::prepareTakesFolder (AudioEngine::getSettingsDirectory()); problem.isNotEmpty())
        {
            flash ("Not recording. " + problem);
            showTakes();  // where the folder can be changed
            return;
        }
        plugins.captureSettings();  // the take's rig has them
        studio.setRecording (true);  // renders stop: the live audio comes first
        capture::TakeSettings settings;
        auto folder = getTakesDirectory().getChildFile (yup::Time::getCurrentTime().formatted ("%Y-%m-%d %H-%M-%S"));
        for (int i = 2; folder.exists(); ++i)
            folder = getTakesDirectory().getChildFile (yup::Time::getCurrentTime().formatted ("%Y-%m-%d %H-%M-%S") + " " + yup::String (i));
        settings.folder = folder.getFullPathName().toStdString();
        settings.rigJson = rig.getModel().toJsonString().toStdString();
        settings.bindingsJson = rig.getBindings().toJsonString().toStdString();
        settings.deviceInputs = audio.getNumHardwareInputs();
        settings.deviceOutputs = audio.getNumHardwareOutputs();
        settings.recordHeard = recordHeard;
        // Graph actions fired before Rec and not applied yet: applied now, into the fresh start
        // (so none lands during the take), and the take's rig is the rig after them
        settings.applyGraphAction = [this] (const GraphAction& action) { rig.applyGraphAction (action); };
        settings.currentRigJson = [this] { return rig.getModel().toJsonString().toStdString(); };
        if (const auto error = engine.startTake (settings); ! error.empty())
            flash ("Couldn't record: " + yup::String (error));
        else
            flash ("Recording a take from a fresh start (tails, loops and latches cleared)"
                   + yup::String (recordHeard ? ": dry, controllers, heard" : ": dry, controllers"));
        updateRecButton();
    }

    void showRecMenu()
    {
        constexpr int heardId = 1, revealId = 2, takesId = 3;
        recMenu = yup::PopupMenu::create (yup::PopupMenu::Options().withParentComponent (this).withTargetArea (recButton.getBounds()));
        recMenu->addItem ("Takes... (replay, mix, restore)", takesId);
        recMenu->addItem ("Record what you hear too (heard.wav, doubles the size)", heardId, ! audio.getEngine().isRecording(), recordHeard);
        recMenu->addItem ("Show takes in Finder", revealId);
        recMenu->show ([this] (int chosen)
        {
            if (chosen == heardId)
            {
                recordHeard = ! recordHeard;
                saveCaptureSettings();
            }
            else if (chosen == revealId)
            {
                if (const auto problem = capturesettings::prepareTakesFolder (AudioEngine::getSettingsDirectory()); problem.isNotEmpty())
                    flash (problem);
                else
                    getTakesDirectory().revealToUser();
            }
            else if (chosen == takesId)
                showTakes();
        });
    }

    /** Learn is on while its button is, or while Option (alone) is held. */
    void updateLearning()
    {
        const auto mods = SDL_GetModState();  // cleared by SDL when our windows lose the keyboard
        const bool held = (mods & SDL_KMOD_ALT) != 0 && (mods & (SDL_KMOD_CTRL | SDL_KMOD_SHIFT | SDL_KMOD_GUI)) == 0
                       && shownCandidate.empty() && ! rigEditor.getInspector().isEditing() && ! bindingEditor.getSettingsPanel().isEditing();
        if ((learnOn || held) == bindingEditor.isLearning())
            return;
        bindingEditor.setLearning (learnOn || held);
        updateViewButtons();
        repaint();  // the High Contrast accent bar under Learn
    }

    void updateThemeButton()
    {
        switch (tubarig::theme::mode())
        {
            case tubarig::theme::Mode::light: themeButton.setButtonText ("Theme: light"); break;
            case tubarig::theme::Mode::dark: themeButton.setButtonText ("Theme: dark"); break;
            case tubarig::theme::Mode::highContrast: themeButton.setButtonText ("Theme: HC"); break;
        }
    }

    void updateViewButtons()
    {
        viewButton.setButtonText (split ? "View: split" : view == View::rig ? "View: rig" : view == View::bindings ? "View: bindings" : view == View::visuals ? "View: visuals" : "View: perform");
        if (split)
            viewButton.setIndicator (0, 2);
        else
            viewButton.setIndicator (static_cast<int> (view), 1);
        learnButton.setButtonText (bindingEditor.isLearning() ? "Learn: ON" : "Learn: off");
        aiButton.setButtonText (! aiControl.isEnabled() ? "AI: off" : aiClients.empty() ? "AI: ON" : "AI: live");
    }

    /** Says what became of the LED bell (found, unplugged, taken by Max), and why the visuals don't run. */
    void updateBell()
    {
        const auto bell = rig.getBellStatus();
        const auto text = rig.getVisualsError().empty() ? bell.text : rig.getVisualsError();
        if (text == bellText)
            return;
        bellText = text;
        if (! text.empty())
            flash (yup::String (text));
        activeBindings.repaint();
    }

    void flash (const yup::String& text)
    {
        flashText = text;
        flashUntil = yup::Time::getMillisecondCounterHiRes() + 3000.0;
        resized();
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
        updateAiClients();
        if (audio.getEngine().isRecording() || wasRecording || audio.getEngine().isReplaying() || wasReplaying)
            updateRecButton();
        if (takesWindow != nullptr)
        {
            takesWindow->update();
            keepAbove (*takesWindow, takesShown);
        }
        if (presetsWindow != nullptr)
        {
            presetsWindow->update();
            keepAbove (*presetsWindow, presetsShown);
        }
        if (scriptWindow != nullptr)
        {
            scriptWindow->update();
            keepAbove (*scriptWindow, scriptShown);
        }
        if (settingsWindow != nullptr)
            keepAbove (*settingsWindow, settingsShown);
        if (midiWindow != nullptr)
            keepAbove (*midiWindow, midiShown);
        updatePlugins();
        if (audio.getEngine().getReplayPad (replayPad))
        {
            gamepadView.setReplayed (&replayPad);
            if (gamepadView.isShowing())
                gamepadView.repaint();
        }
        else
        {
            gamepadView.setReplayed (nullptr);
        }
        // Nothing repaints unless it changed: with power off (meters empty) the window is
        // still, except what the gamepad, the clock or the user moves
        if (gamepad.pollUi() > 0 && gamepadView.isShowing())
            gamepadView.repaint();
        const auto oscEntries = osc.getMonitor().size();
        if ((midi.pollUi() + osc.pollUi()) > 0 && midiMonitor.isShowing())
            midiMonitor.repaint();
        if (osc.getMonitor().size() != oscEntries)
            resized();  // a new OSC destination: the monitor grows
        if (rig.getBindingRevision() != midiOwnersRevision)
        {
            // Notes a deleted MIDI Note Out block left sounding stop
            midiOwnersRevision = rig.getBindingRevision();
            midi.setLiveOwners (rig.getMidiOwners());
        }
        if (const bool powered = audio.getEngine().isPowered(); powered != wasPowered)
        {
            wasPowered = powered;
            updatePowerButton();  // the Takes window's Play turns the power on
            repaint();
            if (! powered)
                midi.releaseAllNotes();  // the bindings stop: nothing would end the notes
        }
        transportBar.update();
        rig.updateTempoMemory();
        if (statusText() != laidOutStatus)
        {
            resized();  // the status may now fit, or not
            repaint();
        }
        if (rig.getRevision() != outputsRevision)
        {
            // Switch on the device outputs the rig's Output blocks send to (an Output on 3-4)
            // and the inputs its Input blocks read
            outputsRevision = rig.getRevision();
            if (audio.isStarted())
            {
                audio.requireOutputPairs (rig.getOutputFirstChannels());
                audio.requireInputChannels (rig.getInputChannels());
            }
        }
        updateLearning();
        bindingEditor.learnFromGamepad (gamepad.getState());

        // Hover help on the canvases: only with nothing selected on any canvas in view
        const bool rigFree = ! rigEditor.isVisible() || rigEditor.getCanvas().getSelection().empty();
        const bool bindingsFree = ! bindingEditor.isVisible() || bindingEditor.getCanvas().getSelection().empty();
        rigEditor.updateHover (rigEditor.isVisible() && rigFree && bindingsFree);
        bindingEditor.updateHover (bindingEditor.isVisible() && rigFree && bindingsFree);
        visualsEditor.updateHover (visualsEditor.isVisible() && visualsEditor.getCanvas().getSelection().empty());

        GraphAction action;
        while (audio.getEngine().popGraphAction (action))
            rig.applyGraphAction (action);
        pollAutoGains();
        audio.getEngine().collectGarbage();
        updateBell();

        // Drawing follows the window's frames while the engine runs (or a benchmark forces it);
        // otherwise the window idles and this timer checks for changes 60 times a second
        frames.setActive (redrawing && isLive());
        if (! frames.isActive())
            drawUpdate (1.0 / 60.0);
    }

    /** Meters, analysis and binding values move only while the engine runs. */
    bool isLive() const { return (audio.isStarted() && audio.getEngine().isPowered()) || forceRedraw; }

    /** Everything that draws engine state: on each frame while live, else from the timer. */
    void drawUpdate (double elapsedSeconds)
    {
        if (! redrawing)
            return;
        const bool live = isLive();
        meterBank.update (elapsedSeconds);
        if (rigEditor.isVisible())
            rigEditor.update (live);
        if (bindingEditor.isVisible())
            bindingEditor.update (forceRedraw);
        if (visualsEditor.isVisible())
            visualsEditor.update (forceRedraw);
        if (view == View::perform && bellPreview.isVisible() == rig.getVisuals().isEmpty())
        {
            updateBellPreview();  // a performance with (or without) visuals was loaded
            resized();
        }
        if (bellPreview.isVisible())
            bellPreview.update (elapsedSeconds);
        if (activeBindings.isVisible())
            activeBindings.update();
        if (live || rig.getRevision() != gainStripRevision)
            gainStrip.repaint();
        gainStripRevision = rig.getRevision();

        if (forceRedraw)
            repaint();  // benchmarks: the whole window every frame
    }

    void showAudioSettings()
    {
        if (! audio.isStarted())
            audio.start();

        if (settingsWindow == nullptr)
            settingsWindow = std::make_unique<yup::AudioDeviceManagerWindow> (audio.getDeviceManager(), yup::ComponentNative::Options {}, false);  // MIDI has a window of its own

        settingsWindow->setVisible (true);
        settingsWindow->toFront (true);
        keepAbove (*settingsWindow, settingsShown);
    }

    void showTakes()
    {
        if (takesWindow == nullptr)
        {
            takesWindow = std::make_unique<TakesWindow> (audio.getEngine(), rig, [this] { return audio.isStarted(); },
                                                         [this] (const yup::String& text) { flash (text); });
            takesWindow->setRenderSource ([this] (const std::string& take) { return studio.rendersOf (take); });
            takesWindow->setOnFolderChanged ([this] { studio.setTakesFolder (getTakesDirectory()); });
        }
        takesWindow->refresh();
        takesWindow->setVisible (true);
        takesWindow->toFront (true);
        keepAbove (*takesWindow, takesShown);
    }

    /** Presets..., on the tab of the view in front. */
    void showPresets()
    {
        if (presetsWindow == nullptr)
            presetsWindow = std::make_unique<PresetsWindow> (rig, [this] (presetfiles::Kind kind)
            {
                // A newly loaded file is centred on screen (the saved scroll is for launch only)
                const bool all = kind == presetfiles::Kind::performance;
                if (all || kind == presetfiles::Kind::rig)
                    rigEditor.centreNextRebuild();
                if (all || kind == presetfiles::Kind::bindings)
                    bindingEditor.centreNextRebuild();
                if (all || kind == presetfiles::Kind::visuals)
                    visualsEditor.centreNextRebuild();
                repaint();
            });
        presetsWindow->open (view == View::perform    ? presetfiles::Kind::performance
                             : view == View::bindings ? presetfiles::Kind::bindings
                             : view == View::visuals  ? presetfiles::Kind::visuals
                                                      : presetfiles::Kind::rig);
        presetsWindow->setVisible (true);
        presetsWindow->toFront (true);
        keepAbove (*presetsWindow, presetsShown);
    }

    /** A Script block's text (nullopt), or this text for it. */
    void showScript (const std::string& block, const std::optional<std::string>& text)
    {
        if (scriptWindow == nullptr)
            scriptWindow = std::make_unique<ScriptWindow> (rig);
        scriptWindow->setVisible (true);
        scriptWindow->toFront (true);
        scriptWindow->open (block, text);
        keepAbove (*scriptWindow, scriptShown);
    }

    /** The plugins' settings and latency; their windows stay in front of this one, as Takes. */
    void updatePlugins()
    {
        plugins.update();
        auto* top = getTopLevelComponent();
        const auto* own = top != nullptr ? top->getNativeComponent() : nullptr;
        if (own == nullptr)
            return;
        if (std::exchange (pluginWindows, plugins.numWindows()) > plugins.numWindows())
            top->toFront (true);
        plugins.forEachWindow ([own] (yup::Component& window)
        {
            if (const auto* native = window.getNativeComponent())
                floatAbove (native->getNativeHandle(), own->getNativeHandle());
        });
    }

    /** The Takes, Presets, Script, Audio and MIDI windows stay in front of this one; it gets the keyboard
        back when one closes (macOS gives it to no window). `shown`: whether that one was open last time. */
    void keepAbove (yup::Component& window, bool& shown)
    {
        auto* top = getTopLevelComponent();
        if (std::exchange (shown, window.isVisible()) && ! shown && top != nullptr)
            top->toFront (true);
        const auto* own = top != nullptr ? top->getNativeComponent() : nullptr;
        const auto* native = window.getNativeComponent();
        if (own != nullptr && native != nullptr)
            floatAbove (native->getNativeHandle(), own->getNativeHandle());
    }

    void showMidiSettings()
    {
        if (midiWindow == nullptr)
            midiWindow = std::make_unique<MidiWindow> (midi);
        midiWindow->refresh();
        midiWindow->setVisible (true);
        midiWindow->toFront (true);
        keepAbove (*midiWindow, midiShown);
    }

    AudioEngine& audio;
    GamepadInput& gamepad;
    MidiDevices& midi;
    OscOutput& osc;
    RigSession& rig;
    PluginManager& plugins;
    std::size_t pluginWindows = 0;  // open last time
    std::string bellText;
    MeterBank meterBank;
    AutoGainPoll autoGains;
    RigEditor rigEditor;
    BindingsDocument bindingsDocument;
    BindingEditor bindingEditor;
    VisualsDocument visualsDocument;
    BindingEditor visualsEditor;  // the Visuals canvas (PLAN_VFX 14c)
    BellPreview bellPreview;
    GainStrip gainStrip;
    ActiveBindings activeBindings;
    GamepadView gamepadView;
    MidiMonitorView midiMonitor;
    tubarig::TransportBar transportBar;
    View view = View::rig;
    yup::TextButton powerButton, settingsButton, midiButton, presetsButton, learnButton, aiButton, themeButton, overflowButton;
    ViewButton viewButton;
    StepButton biomeButton;
    bool split = false;
    std::optional<View> paletteHelpView;  // Split view: the editor whose palette is pointed at
    int hiddenItems = 0;
    yup::Rectangle<float> statusArea;
    yup::String laidOutStatus;
    std::unique_ptr<BiomeGalleryWindow> biomeGallery;
    yup::PopupMenu::Ptr overflowMenu, biomeMenu;
    bool learnOn = false;  // the Learn button (holding Option turns it on too, updateLearning)
    yup::String flashText;
    double flashUntil = 0.0;
    std::unique_ptr<yup::AudioDeviceManagerWindow> settingsWindow;
    std::unique_ptr<MidiWindow> midiWindow;
    std::unique_ptr<TakesWindow> takesWindow;
    std::unique_ptr<PresetsWindow> presetsWindow;
    std::unique_ptr<ScriptWindow> scriptWindow;
    bool takesShown = false, presetsShown = false, scriptShown = false, settingsShown = false, midiShown = false;  // keepAbove
    ControllerState replayPad;  // the pad a replaying take plays (the gamepad view shows it)
    bool redrawing = true, forceRedraw = false;
    int gainStripRevision = -1;
    int outputsRevision = -1;
    int midiOwnersRevision = -1;
    bool wasPowered = true;

    /** What the AI control tools read (control::handle runs on this thread). */
    struct ControlContext final : public control::Context
    {
        explicit ControlContext (MainComponent& c) : owner (c) {}

        RigModel& rig() override { return owner.rig.getModelForEdit(); }
        control::Studio* studio() override { return &owner.studio; }

        std::vector<std::string> selection() const override
        {
            if (owner.rigEditor.isPreviewing())
                return {};  // the canvas shows a candidate
            const auto& sel = owner.rigEditor.getCanvas().getSelection();
            return { sel.begin(), sel.end() };
        }

        std::vector<Engine::BoundParam> boundParams() const override { return owner.rig.getBoundParams(); }

        void committed (const control::EditReport& report) override
        {
            if (report.canvas == control::EditCanvas::visuals)
            {
                owner.rig.commitVisuals (report.recompile);
                if (! owner.visualsEditor.isShowing())
                    owner.showView (View::visuals);  // not part of Split view
                owner.visualsEditor.highlight (report.blocks);
                return;
            }
            if (report.canvas == control::EditCanvas::bindings)
            {
                owner.rig.commitBindings (report.recompile);
                // Show the Bindings canvas (beside the rig in Split view), then the edit on it
                if (! owner.bindingEditor.isShowing())
                {
                    if (owner.view == View::rig)
                        owner.setSplit (true);
                    else
                        owner.showView (View::bindings);
                }
                owner.bindingEditor.highlight (report.blocks);
                return;
            }
            owner.rig.commit (report.recompile);
            // Show the Rig canvas (beside the bindings in Split view), then the edit on it
            if (! owner.rigEditor.isShowing())
            {
                if (owner.view == View::bindings)
                    owner.setSplit (true);
                else
                    owner.showView (View::rig);
            }
            owner.rigEditor.highlight (report.blocks);
        }
        BindingModel& bindings() override { return owner.rig.getBindingsForEdit(); }
        VisualModel* visualModel() override { return &owner.rig.getVisualsForEdit(); }
        std::string visualsError() const override { return owner.rig.getVisualsError(); }

        yup::var status() const override
        {
            auto r = control::engineStatus (owner.audio.getEngine(), owner.audio.isStarted(), owner.deviceStatus());
            if (! owner.bellText.empty())
                control::set (r, "led_bell", yup::String (owner.bellText));
            const char* views[] = { "rig", "bindings", "visuals", "perform" };
            control::set (r, "view", owner.split ? "split" : views[static_cast<int> (owner.view)]);
            return r;
        }

        std::vector<control::MeterInfo> meters() const override { return control::meterInfos (owner.meterBank); }

        MainComponent& owner;
    };
    std::vector<yup::String> aiClients;  // connected AI clients' names, sorted
    int aiCheckTicks = 0;
    RecButton recButton;
    static constexpr float recWidth = 130.0f;
    yup::PopupMenu::Ptr recMenu;
    bool recordHeard = true, wasRecording = false, wasReplaying = false;
    // Reference mixing (PLAN_CAPTURE 12e): candidates, references, renders; the banner over the
    // canvases while a candidate is shown read-only
    static control::Studio::Paths studioPaths()
    {
        control::Studio::Paths p;
        p.data = AudioEngine::getSettingsDirectory();
        p.takes = TakesWindow::getTakesDirectory();
        std::tie (p.renderer, p.rendererNote) = control::Studio::defaultRenderer();
        return p;
    }
    control::Studio studio { studioPaths() };
    std::string shownCandidate;
    yup::TextButton candidateApplyButton { "Apply..." }, candidateBackButton { "Back to live" };
    yup::Rectangle<float> candidateBanner;
    yup::NativeMessageBox::Ptr applyBox;
    static constexpr float bannerHeight = 30.0f;

    void setUpStudio()
    {
        studio.onShow = [this] (const std::string& name) { showCandidate (name); };
        studio.onCandidateChanged = [this] (const std::string& name)
        {
            if (name == shownCandidate)
                showCandidate (studio.find (name) != nullptr ? name : std::string());
        };
        studio.onApplyAsked = [this] (const std::string& name) { askApply (name); };
        studio.onPlay = [this] (const std::string& name, const std::string& take)
        {
            showTakes();
            takesWindow->showCandidateRender (take, name);
        };
        candidateApplyButton.onClick = [this] { askApply (shownCandidate); };
        candidateBackButton.onClick = [this] { showCandidate ({}); };
        addChildComponent (candidateApplyButton);
        addChildComponent (candidateBackButton);
    }

    /** A candidate read-only on both canvases (its added and changed blocks ringed); "" = live. */
    void showCandidate (const std::string& name)
    {
        auto* c = name.empty() ? nullptr : studio.find (name);
        shownCandidate = c != nullptr ? name : std::string();
        if (c == nullptr)
        {
            rigEditor.setPreview (nullptr);
            bindingEditor.setPreview (nullptr);
        }
        else
        {
            const auto d = control::diffModels (rig.getModel(), rig.getBindings(), c->rig, c->bindings);
            const auto ids = [] (const yup::var& list, bool objects)
            {
                std::set<std::string> out;
                if (const auto* a = list.getArray())
                    for (const auto& v : *a)
                        out.insert ((objects ? v["id"] : v).toString().toStdString());
                return out;
            };
            auto rigMarked = ids (d["rig"]["added"], true);
            for (const auto& id : ids (d["rig"]["changed"], true))
                rigMarked.insert (id);
            auto bindingsMarked = ids (d["bindings"]["added"], true);
            for (const auto& id : ids (d["bindings"]["changed"], true))
                bindingsMarked.insert (id);
            rigEditor.setPreview (&c->rig, rigMarked);
            bindingEditor.setPreview (&c->bindings, bindingsMarked, &c->rig);
            if (view == View::perform || view == View::visuals)
                showView (View::rig);
        }
        candidateApplyButton.setVisible (c != nullptr);
        candidateBackButton.setVisible (c != nullptr);
        resized();
        repaint();
    }

    /** Asks the human before a candidate goes live; yes: one undo step in each editor. */
    void askApply (const std::string& name)
    {
        auto* c = studio.find (name);
        if (c == nullptr)
            return;
        const auto d = control::diffModels (rig.getModel(), rig.getBindings(), c->rig, c->bindings);
        const auto count = [&] (const char* side, const char* key) { const auto* a = d[side][key].getArray(); return a != nullptr ? a->size() : 0; };
        yup::String message;
        message << "The live rig and bindings become candidate \"" << yup::String (name) << "\""
                << (c->notes.empty() ? yup::String() : yup::String (" (") + yup::String (c->notes) + ")") << ":\n"
                << count ("rig", "added") << " blocks added, " << count ("rig", "removed") << " removed, " << count ("rig", "changed")
                << " changed; " << count ("bindings", "added") + count ("bindings", "removed") + count ("bindings", "changed")
                << " binding blocks differ.\n\nCmd+Z in each editor takes it back.";
        applyBox = yup::NativeMessageBox::create (yup::NativeMessageBox::Options()
                                                      .withTitle ("Apply candidate?")
                                                      .withMessage (message)
                                                      .withButtons (yup::DialogWindow::ButtonSet::okCancel));
        applyBox->show ([this, name] (int button)
        {
            if (button != yup::DialogWindow::okButtonId)
                return;
            if (! studio.apply (name, rig.getModelForEdit(), rig.getBindingsForEdit()))
                return;
            rig.commit();
            rig.commitBindings();
            showCandidate ({});
            flash ("Applied candidate " + yup::String (name) + " (Cmd+Z in each editor takes it back)");
        });
    }

    ControlContext controlContext { *this };
    AiControl aiControl { controlContext };  // after everything it reads, so it stops first

    // Last, so it stops before anything it draws goes; inactive until the timer sees the engine run
    yup::FrameAttachment frames { *this, [this] (double elapsedSeconds) { drawUpdate (elapsedSeconds); }, false };
};

//==============================================================================
/** Sees input before the components do: Cmd+= / Cmd+- / Cmd+0 zoom the pane under the pointer
    (whatever has keyboard focus), and a mouse-down picks the active editor in Split view. */
class PaneInputFilter final : public yup::DesktopInputFilter
{
public:
    explicit PaneInputFilter (MainComponent& c) : content (c) {}

    bool keyDownFiltered (yup::Component& root, const yup::KeyPress& key, const yup::Point<float>& position) override
    {
        if (content.getTopLevelComponent() == &root && content.takeFocusKey (key))
            return true;
        const auto mods = key.getModifiers();
        if (! mods.isCommandDown() || mods.isAltDown() || mods.isControlDown())
            return false;
        const int k = key.getKey();
        const int direction = (k == yup::KeyPress::equalKey || k == yup::KeyPress::kpEqualKey || k == '+') ? 1
                            : k == yup::KeyPress::minusKey                                                  ? -1
                            : k == yup::KeyPress::number0Key                                                ? 0
                                                                                                            : 2;
        if (direction == 2)
            return false;
        return content.zoomPaneAt (content.getLocalPoint (&root, position), direction);
    }

    bool mouseEventFiltered (InputEventType type, yup::Component& root, const yup::MouseEvent& event) override
    {
        if (type == InputEventType::mouseDown)
        {
            content.endFocusKey();
            content.noteMouseDown (content.getLocalPoint (&root, event.getPosition()));
        }
        return false;  // the click goes on as usual
    }

private:
    MainComponent& content;
};

//==============================================================================
class MainWindow final : public yup::DocumentWindow
                       , private yup::Timer
{
public:
    MainWindow (AudioEngine& audio, GamepadInput& gamepad, MidiDevices& midi, OscOutput& osc, RigSession& rig, PluginManager& plugins, bool transientLayout)
        : yup::DocumentWindow (yup::ComponentNative::Options().withResizableWindow (true), tubarig::theme::colors.paper)
        , content (audio, gamepad, midi, osc, rig, plugins, transientLayout)
        , panes (content)
    {
        setTitle ("TubaRig");
        addAndMakeVisible (content);
        yup::Desktop::getInstance()->addInputFilter (&panes);
    }

    ~MainWindow() override
    {
        yup::Desktop::getInstance()->removeInputFilter (&panes);
    }

    MainComponent& getContent() noexcept { return content; }

    void resized() override
    {
        content.setBounds (getLocalBounds());
        noteBounds();
    }

    void moved() override { noteBounds(); }

    /** With nothing focused (at launch, after Esc in a text box) YUP sends keys to the window itself. */
    bool keyDown (const yup::KeyPress& key, const yup::Point<float>& position) override
    {
        if (content.keyDown (key, position) || yup::DocumentWindow::keyDown (key, position))
            return true;
        // YUP would move the focus: from the canvas to the Power button, where Space then turns the sound off
        return key.getKey() == yup::KeyPress::tabKey;
    }

    void userTriedToCloseWindow() override
    {
        yup::YUPApplication::getInstance()->systemRequestedQuit();
    }

    //==============================================================================
    // Window size and place across restarts (window-bounds.json in Application Support)

    /** The screens' work areas, the primary first. */
    static std::vector<windowbounds::Bounds> workAreas()
    {
        std::vector<windowbounds::Bounds> areas;
        for (const auto* screen : yup::Desktop::getInstance()->getScreens())
            if (screen != nullptr)
            {
                const auto& a = screen->workArea;
                const windowbounds::Bounds b { a.getX(), a.getY(), a.getWidth(), a.getHeight() };
                areas.insert (screen->isPrimary ? areas.begin() : areas.end(), b);
            }
        return areas;
    }

    /** Puts the window where it was last time (fitted to today's screens), else centred. Call
        once it is visible, so the title bar's size is known. */
    void restoreBounds()
    {
        if (const auto saved = windowbounds::load (AudioEngine::getSettingsDirectory()))
            if (const auto fitted = windowbounds::fitToScreens (*saved, workAreas()))
                setBounds (yup::Rectangle<float> (static_cast<float> (fitted->x), static_cast<float> (fitted->y),
                                                  static_cast<float> (fitted->w), static_cast<float> (fitted->h)));
        persistBounds = true;
        noteBounds();
    }

    /** Writes the last size and place now (on quit). */
    void saveBounds()
    {
        stopTimer();
        if (persistBounds && lastBounds)
            windowbounds::save (AudioEngine::getSettingsDirectory(), *lastBounds);
    }

private:
    /** The outer frame, title bar included; nothing while full screen (the windowed size
        and place are kept). */
    std::optional<windowbounds::Bounds> frameBounds() const
    {
        if (isFullScreen())
            return std::nullopt;
        const auto b = getBounds();
        return windowbounds::Bounds { yup::roundToInt (b.getX()), yup::roundToInt (b.getY()), yup::roundToInt (b.getWidth()), yup::roundToInt (b.getHeight()) };
    }

    void noteBounds()
    {
        if (! persistBounds)
            return;
        if (const auto b = frameBounds(); b && ! b->isEmpty())
        {
            lastBounds = b;
            startTimer (1000);  // saved a second after the last move or resize (and on quit)
        }
    }

    void timerCallback() override { saveBounds(); }

    MainComponent content;
    PaneInputFilter panes;
    bool persistBounds = false;  // off until restored, and in the benchmark modes
    std::optional<windowbounds::Bounds> lastBounds;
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
    CanvasFpsRun (RigSession& rigSession, MainComponent& c, int phaseSeconds, bool loadedPatch, bool sweepZoom = false)
        : content (c)
        , seconds (phaseSeconds)
    {
        if (sweepZoom)
        {
            // --zoom-sweep: the zoom changes every frame, as a Cmd+scroll does (0.6..1.6, 2 s period)
            sweep.emplace (c.getShownCanvas(), [this] (double)
            {
                const double t = yup::Time::getMillisecondCounterHiRes() * 0.001;
                content.getShownCanvas().setZoom (static_cast<float> (1.1 + 0.5 * std::sin (t * 3.14159265)));
            }, true);
        }
        rigSession.setAutoSave (false);
        if (! loadedPatch)
            loadChain (rigSession);
        else
            std::printf ("canvas-fps: loaded patch; settling...\n");
        content.setRedrawing (true);
        std::fflush (stdout);
        startTimer (1500);
    }

private:
    static void loadChain (RigSession& rigSession)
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

        rigSession.loadJson (m.toJsonString());
        std::printf ("canvas-fps: %zu boxes, %zu cords; settling...\n", chain.size(), chain.size() - 1);
    }

    void timerCallback() override
    {
        auto& canvas = content.getShownCanvas();
        if (! measuring)
        {
            canvas.resetPaintStats();
            canvas.resetBiomeStats();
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
        std::printf ("canvas-fps: %d boxes on screen, %.1f frames/s over %.1f s (every display frame requested); paint %.2f ms mean, %.2f ms max; longest gap %.1f ms; biome=%s theme=%s\n",
                     static_cast<int> (canvas.getBoxes().size()), fps, elapsed, meanMs, s.maxMs, s.maxGapMs,
                     biome::toString (biome::active()), theme::modeToString (theme::mode()));
        std::printf ("canvas-fps: zoom=%.2f%s %s\n", static_cast<double> (canvas.getZoom()), sweep.has_value() ? " (sweep 0.6..1.6)" : "",
                     canvas.describeBiome().toRawUTF8());
        sweep.reset();
        const bool pass = (canvas.getBoxes().size() >= 20 || ! content.isShowingRig()) && fps >= 59.0 && meanMs < 8.0;
        std::printf ("canvas-fps: %s\n", pass ? "PASS (>= 59 fps: every display frame painted, paint under half a 60 Hz frame)" : "FAIL");
        std::fflush (stdout);
        auto* app = yup::YUPApplication::getInstance();
        app->setApplicationReturnValue (pass ? 0 : 1);
        yup::MessageManager::callAsync ([app] { app->systemRequestedQuit(); });
    }

    std::optional<yup::FrameAttachment> sweep;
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
        if (tubarig::PluginManager::startAsScanWorker (commandLine))
            return;  // started by the plugin scan: no window, no rig

        auto args = yup::StringArray::fromTokens (commandLine, true);
        for (auto& a : args)
            a = a.unquoted();

        tubarig::theme::loadSaved();  // before any window paints
        tubarig::biome::loadSaved();

        const auto argValue = [&args] (const char* name) -> yup::String
        {
            const auto i = args.indexOf (name);
            return (i >= 0 && i + 1 < args.size()) ? args[i + 1] : yup::String();
        };

        if (args.contains ("--theme"))
        {
            const auto name = argValue ("--theme");
            const auto mode = tubarig::theme::modeFromString (name);
            if (mode == tubarig::theme::Mode::light && name != "light")
            {
                std::fprintf (stderr, "TubaRig: expected --theme light|dark|hc|highContrast\n");
                setApplicationReturnValue (1);
                systemRequestedQuit();
                return;
            }
            tubarig::theme::setTransientMode (mode);
            tubarig::biome::themeChanged();
        }
        if (args.contains ("--biome"))
        {
            const auto name = argValue ("--biome");
            const auto id = tubarig::biome::fromString (name);
            if (name != tubarig::biome::toString (id) || ! tubarig::biome::available (id))
                std::fprintf (stderr, "TubaRig: unknown or unavailable --biome '%s', using pd\n", name.toRawUTF8());
            tubarig::biome::setTransient (id);
        }

        snapshot = args.contains ("--snapshot");
        const bool showGallery = args.contains ("--biome-gallery");
        std::optional<yup::Size<int>> size;
        if (args.contains ("--size"))
        {
            const auto spec = argValue ("--size").toStdString();
            const auto* end = spec.data() + spec.size();
            int w = 0, h = 0;
            const auto width = std::from_chars (spec.data(), end, w);
            if (width.ec == std::errc{} && width.ptr != end && *width.ptr == 'x')
            {
                const auto height = std::from_chars (width.ptr + 1, end, h);
                if (height.ec == std::errc{} && height.ptr == end && w > 0 && h > 0)
                    size.emplace (w, h);
            }
            if (! size || (! showGallery && ! snapshot))
            {
                std::fprintf (stderr, "TubaRig: expected --size WIDTHxHEIGHT with --biome-gallery or --snapshot\n");
                setApplicationReturnValue (1);
                systemRequestedQuit();
                return;
            }
        }
        if (snapshot)
        {
            tubarig::biome::setTransient (tubarig::biome::active());
            tubarig::theme::setTransientMode (tubarig::theme::mode());
            tubarig::Canvas::freezeBiomeAnimation();  // a capture is always the resting picture
        }
        const bool benchmark = args.contains ("--canvas-fps");
        const bool loadedPatch = args.contains ("--rig") || args.contains ("--bindings") || args.contains ("--visuals");
        const bool transientLayout = snapshot || args.contains ("--zoom") || args.contains ("--split") || (benchmark && loadedPatch);

        if (snapshot && (! argValue ("--snapshot").endsWithIgnoreCase (".png") || benchmark
                         || args.contains ("--latency") || args.contains ("--gamepad-rate")))
        {
            std::fprintf (stderr, "TubaRig: --snapshot needs a .png path and a separate run from benchmarks\n");
            setApplicationReturnValue (1);
            systemRequestedQuit();
            return;
        }

        std::optional<tubarig::gamepadlayout::GamepadDemo> gamepadDemo;
        if (args.contains ("--gamepad-demo"))
        {
            gamepadDemo = tubarig::gamepadlayout::makeDemo (argValue ("--gamepad-demo").toStdString());
            if (! gamepadDemo || ! snapshot || showGallery || args.contains ("--split"))  // the last two don't show the gamepad
            {
                std::fprintf (stderr, "TubaRig: expected --gamepad-demo idle|active|alternate|disconnected|replay|denied|elite2|standard with --snapshot, without --split or --biome-gallery\n");
                setApplicationReturnValue (1);
                systemRequestedQuit();
                return;
            }
        }

        if (args.contains ("--latency"))
        {
            audio = std::make_unique<tubarig::AudioEngine> (gamepadQueue);
            audio->start (false);
            latencyRun = std::make_unique<tubarig::LatencyRun> (*audio, argValue ("--device"),
                                                                argValue ("--buffer").getIntValue(),
                                                                argValue ("--rate").getDoubleValue());
            return;
        }

        bool inputMonitoringGranted = true;
        if (! snapshot && ! benchmark && ! showGallery && ! args.contains ("--gamepad-rate"))
        {
            if (tubarig::checkInputMonitoring() == tubarig::InputMonitoringAccess::unknown)
                tubarig::requestInputMonitoring();
            inputMonitoringGranted = tubarig::checkInputMonitoring() == tubarig::InputMonitoringAccess::granted;
        }

        gamepad = std::make_unique<tubarig::GamepadInput> (gamepadQueue, rumbleQueue);
        audio = std::make_unique<tubarig::AudioEngine> (gamepadQueue);
        audio->getEngine().setRumbleQueue (&rumbleQueue);
        midi = std::make_unique<tubarig::MidiDevices> (audio->getEngine());
        audio->setMidiQueues (&midi->getAudioQueues());
        osc = std::make_unique<tubarig::OscOutput> (audio->getEngine());

        tubarig::ScriptHost::setCurrent (&scripts);  // before a rig with scripts loads
        rig = std::make_unique<tubarig::RigSession> (audio->getEngine());
        plugins = std::make_unique<tubarig::PluginManager>();
        plugins->attach (audio->getEngine(), *rig);
        tubarig::PluginHost::setCurrent (plugins.get());  // before a rig with plugins loads
        if (snapshot || benchmark)
            rig->setAutoSave (false);
        const auto loadFailed = [this, benchmark] (const yup::Result& result)
        {
            std::printf ("TubaRig: %s\n", result.getErrorMessage().toRawUTF8());
            if (! snapshot && ! benchmark)
                return false;
            setApplicationReturnValue (1);
            systemRequestedQuit();
            return true;
        };
        if (const auto rigPath = argValue ("--rig"); rigPath.isNotEmpty())
        {
            if (auto r = rig->loadFile (yup::File::getCurrentWorkingDirectory().getChildFile (rigPath)); r.failed())
            {
                if (loadFailed (r))
                    return;
                rig->loadStartupRig();
            }
        }
        else
        {
            rig->loadStartupRig();
        }

        if (const auto bindingsPath = argValue ("--bindings"); bindingsPath.isNotEmpty())
        {
            if (auto r = rig->loadBindingsFile (yup::File::getCurrentWorkingDirectory().getChildFile (bindingsPath)); r.failed() && loadFailed (r))
                return;
        }
        else
        {
            rig->loadStartupBindings();
        }
        rig->loadStartupTempo();

        // The LED bell (PLAN_VFX): it runs without audio too
        auto port = snapshot || (benchmark && loadedPatch) ? nullptr : std::make_unique<tubarig::BellPort>();
        visuals = std::make_unique<tubarig::Visuals> (audio->getEngine(), std::move (port));
        rig->setVisuals (visuals.get());
        if (const auto visualsPath = argValue ("--visuals"); visualsPath.isNotEmpty())
        {
            if (auto r = rig->loadVisualsFile (yup::File::getCurrentWorkingDirectory().getChildFile (visualsPath)); r.failed() && loadFailed (r))
                return;
        }
        else
        {
            rig->loadStartupVisuals();
        }

        if (! snapshot && ! args.contains ("--no-audio"))
        {
            const auto error = audio->start();
            if (error.isNotEmpty())
                yup::Logger::outputDebugString ("TubaRig: audio device error: " + error);
        }

        window = std::make_unique<tubarig::MainWindow> (*audio, *gamepad, *midi, *osc, *rig, *plugins, transientLayout);
        window->getContent().setInputMonitoringGranted (inputMonitoringGranted);
        const yup::Size<int> defaultSize (tubarig::windowbounds::defaultWidth, tubarig::windowbounds::defaultHeight);
        tubarig::centreWithContentSize (*window, showGallery ? defaultSize : size.value_or (defaultSize));
        window->setVisible (true);
        // The benchmark modes keep the default size and never touch the user's saved bounds
        if (! snapshot && ! benchmark && ! args.contains ("--gamepad-rate"))
        {
            window->restoreBounds();
            if (! transientLayout)
                window->getContent().restoreViewState (args.contains ("--rig"), args.contains ("--bindings"), args.contains ("--visuals"));
        }

        window->getContent().showView (argValue ("--view"));
        if (gamepadDemo && ! window->getContent().setGamepadDemo (*gamepadDemo))
        {
            setApplicationReturnValue (1);  // GamepadArt named what is missing
            systemRequestedQuit();
            return;
        }

        if (transientLayout)
        {
            std::optional<float> scale;
            if (args.contains ("--zoom"))
                scale = argValue ("--zoom").getFloatValue();
            window->getContent().configureCanvases (args.contains ("--split"), scale, (snapshot && ! args.contains ("--panels")) || benchmark);
        }
        if (const auto id = argValue ("--select"); snapshot && id.isNotEmpty())
            window->getContent().selectBlock (id.toStdString());

        auto* gallery = showGallery ? &window->getContent().openBiomeGallery (size) : nullptr;
        if (snapshot)
        {
            setApplicationReturnValue (1);  // also fail if closed before capture
            yup::Timer::callAfterDelay (gallery ? 800 : 450, [this, gallery, path = argValue ("--snapshot")]
            {
                auto& target = gallery ? gallery->getContent() : window->getContent();
                const bool ok = (! gallery || gallery->isVisible()) && writeSnapshot (target, path);
                if (gallery)
                    std::printf ("%s\n", gallery->describe().toRawUTF8());
                if (ok)
                    setApplicationReturnValue (0);
                else
                    std::fprintf (stderr, "snapshot: could not write %s\n", path.toRawUTF8());
                systemRequestedQuit();
            });
            return;
        }

        if (args.contains ("--gamepad-rate"))
        {
            const auto secs = argValue ("--gamepad-rate").getIntValue();
            rateRun = std::make_unique<tubarig::GamepadRateRun> (*gamepad, window->getContent(), secs >= 2 ? secs : 5);
        }

        if (benchmark)
        {
            const auto secs = argValue ("--canvas-fps").getIntValue();
            fpsRun = std::make_unique<tubarig::CanvasFpsRun> (*rig, window->getContent(), secs >= 2 ? secs : 5, loadedPatch, args.contains ("--zoom-sweep"));
        }
    }

    void shutdown() override
    {
        rateRun.reset();
        fpsRun.reset();

        // Neither a latency run nor --no-audio should overwrite the user's saved device state
        if (! snapshot && audio != nullptr && latencyRun == nullptr && audio->isStarted())
            audio->saveDeviceState();

        latencyRun.reset();

        if (! snapshot && rig != nullptr)
            rig->saveOnQuit();  // auto-save on quit, into the backup ring

        if (plugins != nullptr)
            plugins->detach();  // closes their windows

        if (! snapshot && window != nullptr)
            window->saveBounds();
        window.reset();
        if (rig != nullptr)
            rig->setVisuals (nullptr);
        visuals.reset();  // the bell goes dark; it reads the engine
        audio.reset();  // the audio callback stops reading the MIDI queues
        osc.reset();
        midi.reset();
        rig.reset();
        tubarig::ScriptHost::setCurrent (nullptr);
        tubarig::PluginHost::setCurrent (nullptr);
        plugins.reset();  // after the engine, which used them
        gamepad.reset();
    }

private:
    bool writeSnapshot (yup::Component& content, const yup::String& path)
    {
        auto* native = content.getNativeComponent();
        auto* context = native != nullptr ? native->getGraphicsContext() : nullptr;
        if (context == nullptr || path.isEmpty())
            return false;
        const auto image = content.snapshotToImage (*context, true, 2.0f);
        if (! image.isValid())
            return false;

        const auto file = yup::File::getCurrentWorkingDirectory().getChildFile (path);
        if (file.getParentDirectory().createDirectory().failed())
            return false;
        yup::TemporaryFile temp (file);
        {
            auto stream = temp.getFile().createOutputStream();
            if (stream == nullptr)
                return false;
            auto* out = stream.get();
            yup::PngImageFormatWriter writer (stream.release(), image.getPixelFormat());
            if (! writer.writeImage (image.getPixelData()))
                return false;
            out->flush();
            if (out->getStatus().failed())
                return false;
        } // close the writer-owned stream before replacing the destination
        if (! temp.overwriteTargetFileWithTemporary())
            return false;
        std::printf ("snapshot: wrote %s (%dx%d) biome=%s theme=%s\n", file.getFullPathName().toRawUTF8(),
                     image.getWidth(), image.getHeight(), tubarig::biome::toString (tubarig::biome::active()),
                     tubarig::theme::modeToString (tubarig::theme::mode()));
        return true;
    }

    bool snapshot = false;
    tubarig::GamepadQueue gamepadQueue;
    tubarig::RumbleQueue rumbleQueue;  // Rumble binding block -> gamepad poll thread
    std::unique_ptr<tubarig::GamepadInput> gamepad;
    std::unique_ptr<tubarig::AudioEngine> audio;
    std::unique_ptr<tubarig::MidiDevices> midi;
    std::unique_ptr<tubarig::OscOutput> osc;
    std::unique_ptr<tubarig::RigSession> rig;
    std::unique_ptr<tubarig::PluginManager> plugins;
    tubarig::YdspHost scripts;  // compiles the Script blocks; the engine uses it
    std::unique_ptr<tubarig::Visuals> visuals;
    std::unique_ptr<tubarig::MainWindow> window;
    std::unique_ptr<tubarig::GamepadRateRun> rateRun;
    std::unique_ptr<tubarig::CanvasFpsRun> fpsRun;
    std::unique_ptr<tubarig::LatencyRun> latencyRun;
};

START_YUP_APPLICATION (TubaRigApplication)
