// SPDX-License-Identifier: GPL-2.0-or-later
#include "AutoGainPoll.h"

#include "engine/graph/RigEdits.h"

#include <cmath>

namespace tubarig
{

void AutoGainPoll::poll (Engine& engine, RigSession& rig, const std::function<void (const yup::String&)>& say)
{
    for (const auto& v : engine.getNodes())
    {
        auto* block = dynamic_cast<AutoGainBlock*> (v.node.get());
        if (block == nullptr)
            continue;
        const yup::String spoken (edits::spokenName (rig.getModel(), v.id));
        const auto state = block->getState();
        auto& shown = states[v.id];
        if (state == AutoGainBlock::State::listening && shown != state)
            say (spoken + ": listening - play as loud as you will ("
                   + yup::String (static_cast<int> (std::lround (block->getParam (AutoGainBlock::listenSeconds)))) + " s)");
        shown = state;

        float loudestDb = 0.0f;
        if (! block->takeResult (loudestDb) || ! rig.getModel().findNode (yup::String (v.id)).isValid())
            continue;
        auto& model = rig.getModelForEdit();
        model.getUndoManager().beginNewTransaction ("Calibrate " + yup::String (v.id));
        if (loudestDb < -200.0f)
            say (spoken + ": heard nothing, Gain unchanged");
        else
        {
            const float target = block->getParam (AutoGainBlock::targetDb);
            const float gainDb = AutoGainBlock::gainFor (loudestDb, target);
            edits::setParam (model, v.id, "gain_db", gainDb, false);
            say (spoken + ": your loudest was " + yup::String (loudestDb, 1) + " dBFS, Gain now "
                   + (gainDb >= 0.0f ? "+" : "") + yup::String (gainDb, 1) + " dB (cmd+Z undoes it)");
        }
        edits::setParam (model, v.id, "calibrate", 0.0f, false);
        rig.commit();
    }
}

} // namespace tubarig
