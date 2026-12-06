// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "app/RigSession.h"

#include <yup_gui_widgets/yup_gui_widgets.h>

#include <functional>
#include <map>

namespace tubarig
{

/** The inspector (PLAN.md §5): every parameter of the selected block, as Pd-style
    horizontal sliders. Drag a row left/right (shift: fine), double-click for the default,
    click a toggle. A drag is one undo step: it writes the live node at once for immediate
    sound, and the model, then commits (recompile, which reuses the node) on mouse-up.

    A parameter a binding Target drives is outlined in blue and shows the live node's value,
    so it moves while the Target controls it. */
class Inspector final : public yup::Component
{
public:
    Inspector (RigSession& session, Engine& engine);

    /** "" shows nothing. Cheap to call every frame. */
    void show (const std::string& blockId);

    /** After an edit is committed (the editor rebuilds). */
    std::function<void()> onCommitted;

    /** Learn: called when a parameter row is clicked; return true to take the click
        (a Target is dropped in the Binding editor) instead of editing. */
    std::function<bool (const std::string& blockId, const std::string& paramId)> onParamClicked;

    void paint (yup::Graphics& g) override;
    void mouseDown (const yup::MouseEvent& e) override;
    void mouseDrag (const yup::MouseEvent& e) override;
    void mouseUp (const yup::MouseEvent& e) override;
    void mouseDoubleClick (const yup::MouseEvent& e) override;
    bool mouseWheel (const yup::MouseEvent& e, const yup::MouseWheelData& wheel) override;

private:
    const std::vector<ParamSpec>* specs() const;
    float valueOf (const ParamSpec& spec) const;
    void refreshBound();
    void write (const ParamSpec& spec, float value, bool newTransaction);
    int rowAt (yup::Point<float> p) const;
    yup::Rectangle<float> rowBounds (int row) const;

    RigSession& session;
    Engine& engine;
    std::string id;
    int shownRevision = -1;
    std::map<std::string, float> bound;  // param id -> the live value, for params a Target drives
    float scroll = 0.0f;

    int dragRow = -1;
    float dragStartX = 0.0f, dragStartNorm = 0.0f;
    bool dragged = false;
};

} // namespace tubarig
