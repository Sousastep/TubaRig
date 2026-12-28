// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <yup_core/yup_core.h>

#include <vector>

namespace tubarig::copytext
{

/** Block names as Markdown code, for pasting into notes and chats: one in backticks; several, a
    line each, in a fenced block that starts on a line of its own. */
inline yup::String markdown (const std::vector<yup::String>& names)
{
    if (names.empty())
        return {};
    if (names.size() == 1)
        return "`" + names.front() + "`";
    yup::String t ("\n```\n");
    for (const auto& n : names)
        t << n << "\n";
    return t << "```\n";
}

} // namespace tubarig::copytext
