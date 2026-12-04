// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "app/RigSession.h"
#include "app/ui/MeterBank.h"

#include <yup_gui_widgets/yup_gui_widgets.h>

#include <set>

namespace tubarig
{

/** The Gain Strip (PLAN_APPENDIX §A6): one thin vertical meter per block in signal order,
    the main path (the longest Input -> Output chain) by default, every block when "all" is
    on. Zones by RMS: green < -18 dBFS, yellow -18..-6, orange -6..-1; a red box latches
    above -1 dBFS peak until clicked. Between meters, each stage's gain change in dB. */
class GainStrip final : public yup::Component
{
public:
    GainStrip (RigSession& session, MeterBank& meters);

    void paint (yup::Graphics& g) override;
    void mouseDown (const yup::MouseEvent& e) override;

    /** The blocks on the longest Input -> Output path (exposed for tests). */
    static std::set<std::string> mainPath (const RigModel& model);

private:
    yup::Rectangle<float> toggleBounds() const;

    RigSession& session;
    MeterBank& meters;
    bool showAll = false;
    int pathRevision = -1;
    std::set<std::string> path;
};

} // namespace tubarig
