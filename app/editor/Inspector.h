// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "app/editor/PluginPicker.h"
#include "app/ui/Flash.h"
#include "app/ui/HelpText.h"
#include "shared/RigSession.h"
#include "engine/graph/RigEdits.h"

#include <yup_gui_dialogs/yup_gui_dialogs.h>
#include <yup_gui_widgets/yup_gui_widgets.h>

#include <functional>
#include <map>
#include <optional>
#include <utility>
#include <vector>

namespace tubarig
{

/** The inspector (PLAN.md §5): every parameter of the selected block, as Pd-style
    horizontal sliders. Drag a row left/right (shift: fine), double-click for the default,
    click a toggle, right-click (or ctrl-click) a number to type a value, Option-click a row to
    learn it (a Target, as with Learn on) (Return commits,
    clamped to the range; a choice param also takes its names). A drag is one undo step: it writes the live node at once for immediate
    sound, and the model, then commits (recompile, which reuses the node) on mouse-up.

    A parameter a binding Target drives is outlined in blue and shows the live node's value,
    so it moves while the Target controls it. The pointer can't change it (no drag, click,
    double-click or typing; the binding would overwrite it at once); its hover help still shows,
    and a click reveals and flashes its Targets on the Bindings canvas.

    An Output block's `first_channel` is a stereo-pair menu (1-2, 3-4, ... of the device, with
    its channel names; 1-2 to 15-16 without a device) instead of a slider; an Input block's
    `channel` is a menu of the device's (mono) input channels (1 to 16 without a device).

    The title is the block's name, or its id until it has one: click it (or Cmd+R on the canvas)
    to type a name, which its box, the Gain Strip, Targets and the AI's tools then show.

    A block's file slot (a Sampler's sample) follows its parameters as a menu row: the built-in
    sounds, a WAV file or a folder of them chosen from disk. A folder shows which of its samples
    plays now. A file that can't be read is shown in red (the block plays a built-in sound); its
    help panel says so, and which files of a folder were left out.

    A Plugin block has the list of installed plugins (PluginPicker) under its rows; its file slot
    shows the one it runs (red if it doesn't), and a click there opens the plugin's window. Its
    first rows are its controls, the plugin's parameters picked with Configure, shown in the plugin's
    own words; while Configure is on, the x at the end of one takes it out.

    A Script block's own params come first too; under its rows is its script: a click opens a menu to
    edit it (ScriptWindow) or to take another, one of the examples, of the user's or any file. Its name
    is red when it doesn't run.

    A Pitch Tracker's live values follow its parameters: the note it hears (and cents), its
    frequency, how sure it is and the level, dimmed while nothing plays.

    Hover help: a panel at the bottom (the rows scroll above it) shows what the hovered row
    does (its range and default too), or, over the header, what the block does and where its
    algorithm comes from. A block hovered in the palette takes the whole panel while the pointer
    is on it: its name, its whole description, its source, ports and parameters. The texts are CatalogEntry's (engine/graph/descriptions/). */
class Inspector final : public yup::Component
{
public:
    Inspector (RigSession& session, Engine& engine);

    /** "" shows nothing. Cheap to call every frame. */
    void show (const std::string& blockId);

    /** Points out one parameter of the shown block (a Target was right-clicked): scrolls to its row and
        flashes it; the row then stays marked until a click in the panel or another block. */
    void showParam (const std::string& paramId);

    /** A palette item under the pointer (nullptr: none): its description and source take
        the help panel while it's there. */
    void showPaletteHelp (const CatalogEntry* entry);

    /** A value or the name is being typed. */
    bool isEditing() const noexcept { return valueEditor.isOpen() || nameEditor.isOpen() || (picker != nullptr && picker->isVisible() && picker->isTyping()); }
    /** Once: the plugins a Plugin block can choose from. */
    void setPlugins (PluginManager& plugins);
    /** Types the shown block's name over its title. */
    void openNameEditor();
    /** Shows a candidate's values read-only (nullptr: the live rig again). */
    void setPreview (const RigModel* candidate)
    {
        preview = candidate;
        shownRevision = -1;
        placePicker();
        repaint();
    }

    /** After an edit is committed (the editor rebuilds). */
    std::function<void()> onCommitted;

    /** Learn: called when a parameter row is clicked; return true to take the click
        (a Target is dropped in the Binding editor) instead of editing. `learn` is true for an
        Option-click, which learns as if Learn were on. */
    std::function<bool (const std::string& blockId, const std::string& paramId, bool learn)> onParamClicked;

    /** A click on a bound (blue) row that Learn didn't take: show its Targets. */
    std::function<void (const std::string& blockId, const std::string& paramId)> onBoundParamClicked;

    /** The device's output pairs, as AudioEngine::getOutputPairNames() (empty: no device). */
    std::function<std::vector<yup::String>()> outputPairNames;
    /** The device's input channels, as AudioEngine::getInputChannelNames() (empty: no device). */
    std::function<std::vector<yup::String>()> inputChannelNames;

    /** Opens a Script block's text: the one it has, or this one, which didn't pass. */
    std::function<void (const std::string& blockId, const std::optional<std::string>& text)> onEditScript;

    /** "3-4" for first_channel 2. */
    static yup::String pairName (int firstChannel);

    void resized() override { placePicker(); }
    void paint (yup::Graphics& g) override;
    void mouseDown (const yup::MouseEvent& e) override;
    void mouseDrag (const yup::MouseEvent& e) override;
    void mouseUp (const yup::MouseEvent& e) override;
    void mouseDoubleClick (const yup::MouseEvent& e) override;
    bool mouseWheel (const yup::MouseEvent& e, const yup::MouseWheelData& wheel) override;
    void mouseMove (const yup::MouseEvent& e) override;
    void mouseExit (const yup::MouseEvent& e) override;

private:
    const CatalogEntry* entry() const;
    const std::vector<ParamSpec>* specs() const;
    const std::vector<FileSlot>* fileSlots() const;
    void refreshControls();
    /** The x of a control's row (empty while there is none). */
    yup::Rectangle<float> removeArea (int row) const;
    yup::String textOf (const ParamSpec& spec, float v) const;
    yup::Rectangle<float> barOf (int row) const;
    float maxScroll() const;
    int numRows() const;
    std::shared_ptr<EffectNode> liveNode() const;
    void chooseFile (int slot, yup::Rectangle<float> area);
    float valueOf (const ParamSpec& spec) const;
    void refreshBound();
    void refreshReadout();
    float contentHeight() const;  // the rows and the live values
    void write (const ParamSpec& spec, float value, bool newTransaction);
    int rowAt (yup::Point<float> p) const;
    yup::Rectangle<float> rowBounds (int row) const;
    const std::vector<float>& rowTops() const;  // n + 1 offsets from the first row; a wrapped name makes its row taller
    enum class DeviceMenu { none, outputPair, inputChannel };
    DeviceMenu deviceMenuOf (const ParamSpec& spec) const;
    bool isDeviceMenu (const ParamSpec& spec) const { return deviceMenuOf (spec) != DeviceMenu::none; }
    yup::String deviceMenuText (DeviceMenu kind, int channel) const;
    void chooseDeviceChannel (const ParamSpec& spec, yup::Rectangle<float> area);
    float listBottom() const;  // the rows end here; the help panel is below
    void setHover (int row, bool header);
    bool isBound (const ParamSpec& spec) const { return bound.count (spec.id) != 0; }
    void openValueEditor (int row);
    bool isPlugin() const;  // a Plugin block is shown
    bool isScript() const;  // a Script block is shown: it has a row for the script after the others
    void chooseScript (yup::Rectangle<float> area);
    void useScript (const std::string& source);
    void paintScriptRow (yup::Graphics& g, const yup::Font& font) const;
    void setPath (const std::string& slot, const std::string& path);
    void openPluginWindow();
    void placePicker();
    HelpText hoverHelp() const;
    float helpTop (const HelpText& help, const yup::Font& font) const;
    void paintHelp (yup::Graphics& g, const yup::Font& font);
    void paintPaletteHelp (yup::Graphics& g, const yup::Font& font, const CatalogEntry& entry);

    RigSession& session;
    Engine& engine;
    const RigModel* preview = nullptr;  // a candidate shown read-only (12e)
    const RigModel& model() const { return preview != nullptr ? *preview : session.getModel(); }
    std::string id;
    int shownRevision = -1;
    std::map<std::string, float> bound;  // param id -> the live value, for params a Target drives
    /** A Pitch Tracker's live values: name, value. Empty for other blocks and in a candidate (it
        isn't playing). */
    struct Readout
    {
        std::vector<std::pair<yup::String, yup::String>> lines;
        bool playing = false;
        bool operator== (const Readout&) const = default;
    } readout;
    float scroll = 0.0f;
    int hoverRow = -1;         // the row under the pointer (-1: none)
    bool hoverHeader = false;  // the pointer is over the block's name
    const CatalogEntry* paletteEntry = nullptr;  // hovered in the palette (blockCatalog() is static)

    int dragRow = -1;
    float dragStartX = 0.0f, dragStartNorm = 0.0f;
    bool dragged = false;
    yup::PopupMenu::Ptr menu;
    yup::FileChooser::Ptr chooser;

    yup::InPlaceTextEditor valueEditor;  // right-click: type a value
    yup::Component editAnchor;
    std::string editParam;
    yup::InPlaceTextEditor nameEditor;  // a click on the title: the block's name
    yup::Component nameAnchor;

    PluginManager* plugins = nullptr;
    std::unique_ptr<PluginPicker> picker;  // shown for a Plugin block

    std::string markedParam;   // showParam: its row is marked
    double markedSince = 0.0;  // ms, getMillisecondCounterHiRes
    void clearMark();
    void paintMark (yup::Graphics& g, yup::Rectangle<float> row) const;

    std::vector<ParamSpec> ownSpecs;        // a Plugin's, its controls first, or a Script's
    std::string scriptProblem;       // a Script's, as last painted
    std::vector<yup::String> controlTexts;  // their values in the plugin's words
    mutable const std::vector<ParamSpec>* laidOut = nullptr;
    mutable std::vector<float> tops;

    // Last: repaints while a row flashes
    yup::FrameAttachment markFrames { *this, [this] (double) { tickMark(); }, false };
    void tickMark();
};

} // namespace tubarig
