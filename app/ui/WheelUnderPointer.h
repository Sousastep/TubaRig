// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <yup_gui/yup_gui.h>

namespace tubarig
{

/** Sends every mouse-wheel event to the component under the pointer (bubbling up to its
    parents until one takes it), as on every desktop. YUP sends the wheel to the last clicked
    or the keyboard-focused component first (YUP_UPSTREAM.md), so the canvas only scrolled
    after a click and the palette and inspector never did while the canvas had focus.
    Add with Desktop::addInputFilter; remove before it is destroyed. */
class WheelUnderPointer final : public yup::DesktopInputFilter
{
public:
    bool mouseWheelFiltered (yup::Component& root, const yup::MouseEvent& event, const yup::MouseWheelData& wheel) override
    {
        auto* target = root.findComponentAtForMouseEvent (event.getPosition());
        if (target == nullptr)
            return false;
        for (auto* c = target; c != nullptr; c = c->getParentComponent())
        {
            if (! c->isVisible() || ! c->isEnabled())
                continue;
            if (c->mouseWheel (event.withPosition (c->getLocalPoint (&root, event.getPosition())).withSourceComponent (c), wheel))
                break;
        }
        return true;  // handled here: never also sent to the focused component
    }
};

} // namespace tubarig
