// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "shared/RigSession.h"
#include "shared/MeterBank.h"

#include <yup_gui_widgets/yup_gui_widgets.h>

#include <set>

namespace tubarig
{

/** The Gain Strip (PLAN_APPENDIX §A6): one thin vertical meter per block in signal order.
    In the side column "main" is the Input and Output blocks; in Perform (setWide) it is the main
    path (the longest Input -> Output chain), squeezed to fit. "all" is every block; in the side
    column the meters keep a readable width and scroll sideways. Zones by RMS: green < -18 dBFS, yellow -18..-6, orange -6..-1; a red box latches
    at a 0 dBFS peak until clicked (or C in the main window clears them all). A modulator's
    meter is its 0..1 value, linear, in the solid mod colour (not an audio level). Block
    names (ids where unnamed) run diagonally under the meters. */
class GainStrip final : public yup::Component
{
public:
    GainStrip (RigSession& session, MeterBank& meters);

    void paint (yup::Graphics& g) override;
    void mouseDown (const yup::MouseEvent& e) override;
    bool mouseWheel (const yup::MouseEvent& e, const yup::MouseWheelData& wheel) override;

    /** Perform's big strip, or the small one of the side column. */
    void setWide (bool isWide);

    /** The blocks on the longest Input -> Output path (exposed for tests). */
    static std::set<std::string> mainPath (const RigModel& model);

    /** The rig's Input and Output blocks (exposed for tests). */
    static std::set<std::string> endBlocks (const RigModel& model);

private:
    yup::Rectangle<float> toggleBounds() const;

    RigSession& session;
    MeterBank& meters;
    bool showAll = false, wide = false;
    float scroll = 0.0f, maxScroll = 0.0f;  // the small strip, in pixels; paint() finds the end
    int pathRevision = -1;
    std::set<std::string> path;
};

} // namespace tubarig
