// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "app/editor/BlockDocument.h"
#include "engine/visuals/SceneBlocks.h"

#include <yup_gui_widgets/yup_gui_widgets.h>

#include <functional>

namespace tubarig
{

/** The Binding editor's settings panel: the selected block's settings (click a value: a
    menu for choices, Rig blocks, parameters and action arguments; a text field for numbers
    and names), its ports with their types, and why it is red if it is. While a block is
    hovered in the palette, the panel shows that block type instead: what it does and its ports.

    Hover help, as in the Rig inspector: a panel at the bottom says what the hovered setting or
    port does, or, over the block's name, what the block does (engine/bindings/BindingDescriptions). */
class BindingSettingsPanel final : public yup::Component
{
public:
    BindingSettingsPanel (RigSession& session, BlockDocument& document);

    void show (const std::string& blockId);

    /** A block type hovered in the palette ("" = none). */
    void showPaletteHelp (const std::string& type);

    /** The block's live outputs: a Scenes block's table shows what it drew and who is on. */
    void showValues (const std::vector<Signal>& values);

    /** A value is being typed. */
    bool isEditing() const noexcept { return textEditor.isOpen(); }
    std::function<void()> onCommitted;
    /** The MIDI devices to offer for a device setting (inputs, or outputs). Set by the app. */
    std::function<std::vector<IoDevice> (bool inputs)> midiDevices;

    void paint (yup::Graphics& g) override;
    void resized() override;
    void mouseDown (const yup::MouseEvent& e) override;
    void mouseMove (const yup::MouseEvent& e) override;
    void mouseExit (const yup::MouseEvent& e) override;
    bool mouseWheel (const yup::MouseEvent& e, const yup::MouseWheelData& wheel) override;

private:
    yup::Rectangle<float> valueBounds (int row) const;
    /** A `row` setting's value has two cells: where it comes from, and the value. */
    static yup::Rectangle<float> modeCell (yup::Rectangle<float> value);
    static yup::Rectangle<float> textCell (yup::Rectangle<float> value);
    /** A line of the Scenes table: the slot's name, a box per look, the lock. Uses the whole width. */
    enum SlotCell { nameCell = -1, lockCell = scenes::numLooks };
    yup::Rectangle<float> slotCell (int row, int cell) const;
    void paintSlot (yup::Graphics& g, const yup::Font& font, int row);
    yup::String scenesText() const;  // which look has which number, and what was drawn
    void clickSlot (int row, yup::Point<float> at);
    void edit (int row, yup::Rectangle<float> area, const yup::String& text);
    std::string storedOr (const char* key, const char* otherwise) const;
    float headerHeight() const;  // the id, the type and the wrapped description; the settings start here
    float descriptionLines (const BindingBlockInfo& info) const;
    yup::String valueOf (const SettingSpec& spec) const;
    void choose (const SettingSpec& spec, yup::Rectangle<float> area);
    void set (const SettingSpec& spec, const yup::var& value);
    void paintPaletteHelp (yup::Graphics& g, const yup::Font& font, const BindingBlockInfo& info);
    float paintPorts (yup::Graphics& g, const yup::Font& font, const BindingBlockInfo& info, float y);

    float listBottom() const;  // the rows end here; the help panel is below
    void paintHelp (yup::Graphics& g, const yup::Font& font, const BindingBlockInfo* info);
    void setHover (int setting, int port, bool header);

    struct PortRow
    {
        yup::Rectangle<float> bounds;
        bool input = false;
        int index = 0;
    };
    std::vector<PortRow> portRows;  // laid out by paint(), for hover

    int hoverSetting = -1, hoverPort = -1;  // hoverPort indexes portRows
    bool hoverHeader = false;

    RigSession& session;
    BlockDocument& document;
    std::string id;
    std::string paletteType;  // hovered in the palette
    int shownRevision = -1, shownRigRevision = -1;
    yup::PopupMenu::Ptr menu;
    yup::InPlaceTextEditor textEditor;
    yup::Component editAnchor;
    int editRow = -1;
    scenes::Status sceneStatus;
    float scroll = 0.0f, contentHeight = 0.0f;  // the settings and ports scroll between the header and the help
    float laidOutWidth = 0.0f;  // the setting the text editor is open on
};

} // namespace tubarig
