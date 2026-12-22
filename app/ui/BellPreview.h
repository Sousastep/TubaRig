// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/visuals/BellRenderer.h"
#include "shared/RigSession.h"

#include <yup_gui_widgets/yup_gui_widgets.h>

namespace tubarig
{

/** The LED bell as it should look now (PLAN_VFX §5), drawn from the frames the bell gets, whether or not
    one is plugged in: beside the Visuals canvas, and smaller in Perform. Where the LEDs are comes from
    the LED Bell block (layout, strips, strip_leds). A line under it says how the bell is doing. */
class BellPreview final : public yup::Component
{
public:
    explicit BellPreview (RigSession& session);

    /** Main thread, every frame while it shows. Repaints only when the picture changed. */
    void update (double elapsedSeconds);

    void paint (yup::Graphics& g) override;

    static constexpr float captionHeight = 18.0f;

private:
    void readLayout();

    RigSession& session;
    BellRenderer renderer;
    int shownRevision = -1;
    yup::String layoutKey, caption;
    bool captionIsError = false;
    std::vector<BellRenderer::Rgb> shown;
};

} // namespace tubarig
