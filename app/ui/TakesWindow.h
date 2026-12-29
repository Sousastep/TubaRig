// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "shared/RigSession.h"
#include "engine/capture/LiveReplay.h"
#include "engine/graph/Engine.h"

#include <yup_gui_widgets/yup_gui_widgets.h>

#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace tubarig
{

/** The Takes... window (PLAN_CAPTURE 12c): the takes folder (Application Support/TubaRig/takes,
    or one chosen here), its takes with their length and size; rename, notes, delete to the Trash; Restore take's rig / bindings (one
    undo step each); and the replay strip: the dry waveform with the controller's moves under it, Play / Stop, a loop region with a
    muted pre-roll, A/B between heard.wav and the current rig. Replay runs through the live engine
    with the current rig and bindings (Engine::startReplay); edits made meanwhile are ordinary
    rig edits. Main thread. */
class TakesWindow final : public yup::DocumentWindow
{
public:
    TakesWindow (Engine& engine, RigSession& session, std::function<bool()> audioRunning, std::function<void (const yup::String&)> flash);
    ~TakesWindow() override;

    /** The chosen takes folder, else the default (CaptureSettings.h). */
    static yup::File getTakesDirectory();
    /** Another takes folder was chosen (after it was saved). */
    void setOnFolderChanged (std::function<void()> changed);

    /** Re-reads the takes folder (a new take, one deleted in Finder). */
    void refresh();

    /** 60 Hz, from the main window's timer: replay's position and status, the loop's next pass. */
    void update();

    /** A replay runs (the window may be hidden). */
    bool isReplaying() const;
    void stopReplay();

    /** Where the A/B's other B sources come from: a take's kept candidate renders (12e). */
    void setRenderSource (std::function<std::vector<std::pair<std::string, yup::File>> (const std::string& takeFolder)> rendersOf);
    /** Selects the take, with B on that candidate's render (show_candidate with a take). */
    void showCandidateRender (const std::string& takeFolder, const std::string& candidate);

    void resized() override;
    void userTriedToCloseWindow() override { setVisible (false); }

private:
    class Content;
    std::unique_ptr<Content> content;
};

} // namespace tubarig
