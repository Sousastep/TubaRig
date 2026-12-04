// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "app/RigSession.h"

#include <yup_gui_widgets/yup_gui_widgets.h>

#include <functional>

namespace tubarig
{

/** The Binding editor's settings panel: the selected block's settings (click a value: a
    menu for choices, Rig blocks, parameters and action arguments; a text field for numbers
    and names), its ports with their types, and why it is red if it is. */
class BindingSettingsPanel final : public yup::Component
{
public:
    BindingSettingsPanel (RigSession& session, Engine& engine);

    void show (const std::string& blockId);
    std::function<void()> onCommitted;

    void paint (yup::Graphics& g) override;
    void mouseDown (const yup::MouseEvent& e) override;

private:
    yup::Rectangle<float> valueBounds (int row) const;
    yup::String valueOf (const SettingSpec& spec) const;
    void choose (const SettingSpec& spec, yup::Rectangle<float> area);
    void set (const SettingSpec& spec, const yup::var& value);

    RigSession& session;
    Engine& engine;
    std::string id;
    int shownRevision = -1;
    yup::PopupMenu::Ptr menu;
    yup::InPlaceTextEditor textEditor;
    yup::Component editAnchor;
};

} // namespace tubarig
