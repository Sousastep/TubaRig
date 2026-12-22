// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "shared/RigSession.h"

#include <yup_gui_widgets/yup_gui_widgets.h>

namespace tubarig
{

/** The Perform view's Active Bindings list (PLAN.md §5): every Rig parameter the bindings
    drive, with its live value and a bar along its taper; a row turns black while the value is
    moving (and for a second after). Targets whose block isn't in the rig are listed in red.
    Above the list: the performance's name and notes. */
class ActiveBindings final : public yup::Component
{
public:
    ActiveBindings (RigSession& session, Engine& engine);

    /** Main thread, 60 Hz. */
    void update();

    void paint (yup::Graphics& g) override;

private:
    struct Row
    {
        Engine::BoundParam param;
        double movedAt = -1.0e9;
    };

    RigSession& session;
    Engine& engine;
    std::vector<Row> rows;
    std::vector<std::string> missing;  // "t3: delay.feedback"
    bool wasHighlighted = false;
    int shownRevision = -1, shownBindingRevision = -1;  // the name and notes change with a load
};

} // namespace tubarig
