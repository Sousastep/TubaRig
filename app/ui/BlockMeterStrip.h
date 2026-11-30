// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/graph/Engine.h"

#include <yup_gui/yup_gui.h>

#include <vector>

namespace tubarig
{

/** One thin meter per block in signal order (a first cut of the Gain Strip, §A6):
    in and out peak bars with 1.5 s peak hold, clip latch in red (click to clear). */
class BlockMeterStrip final : public yup::Component
{
public:
    explicit BlockMeterStrip (Engine& engine);

    /** Main thread, 30–60 Hz: reads the meters. */
    void update();

    void paint (yup::Graphics& g) override;
    void mouseDown (const yup::MouseEvent& event) override;

private:
    struct Row
    {
        std::string id;
        std::string type;
        EffectNodePtr node;
        float in = 0.0f, out = 0.0f, inHold = 0.0f, outHold = 0.0f;
        int inHoldFrames = 0, outHoldFrames = 0;
        bool clipped = false;
    };

    Engine& engine;
    std::vector<Row> rows;
};

} // namespace tubarig
