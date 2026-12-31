// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <yup_gui/yup_gui.h>

namespace tubarig
{

/** Centres a window with room for `content` inside it: YUP's window sizes include the title bar. */
inline void centreWithContentSize (yup::DocumentWindow& window, yup::Size<int> content)
{
    if (const auto* native = window.getNativeComponent())
    {
        const auto margins = native->getFrameMargins();
        content = { content.getWidth() + margins.getHorizontal(), content.getHeight() + margins.getVertical() };
    }
    window.centreWithSize (content);
}

} // namespace tubarig
