// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/presets/PresetFiles.h"
#include "shared/RigSession.h"

#include <yup_gui_widgets/yup_gui_widgets.h>

#include <functional>
#include <memory>

namespace tubarig
{

/** The Presets... window: performance, rig, bindings and visuals presets, a tab each. Saves what is
    open now into the presets folder (Application Support/TubaRig/presets, where Graph Actions find
    theirs) or any file, lists that folder and the factory's presets, and loads, renames or deletes
    (to the Trash) one of them. Loading backs up what it replaces (RigSession). Main thread. */
class PresetsWindow final : public yup::DocumentWindow
{
public:
    PresetsWindow (RigSession& session, std::function<void (presetfiles::Kind)> loaded);
    ~PresetsWindow() override;

    /** Shows this kind's tab and re-reads the folders. */
    void open (presetfiles::Kind kind);

    /** Often, from the main window's timer: follows the name of what is open. */
    void update();

    void resized() override;
    void userTriedToCloseWindow() override { setVisible (false); }

private:
    class Content;
    std::unique_ptr<Content> content;
};

} // namespace tubarig
