// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "shared/RigSession.h"

#include <yup_gui_widgets/yup_gui_widgets.h>

#include <memory>
#include <optional>
#include <string>

namespace tubarig
{

/** The text of a Script block, to read and change. Run (Cmd+Return) compiles it and tries it out; if
    it is fit to play it goes into the rig, one undo step, and takes over while you play. If not, the
    old one plays on, and the window says what is wrong and where. Save keeps a copy as a file, for
    other rigs. It follows the rig (undo, the AI, another script chosen in the Inspector) as long as
    the text has no changes of its own. Main thread. */
class ScriptWindow final : public yup::DocumentWindow
{
public:
    explicit ScriptWindow (RigSession& session);
    ~ScriptWindow() override;

    /** Shows this block's script (the starter if it has none yet). `text`: this instead, as if it
        had been typed and Run pressed. Changes that weren't run are lost, unless it is the same block. */
    void open (const std::string& blockId, const std::optional<std::string>& text);

    /** Often, from the main window's timer: follows the rig and the theme. */
    void update();

    void resized() override;
    void userTriedToCloseWindow() override { setVisible (false); }

private:
    class Content;
    std::unique_ptr<Content> content;
};

} // namespace tubarig
