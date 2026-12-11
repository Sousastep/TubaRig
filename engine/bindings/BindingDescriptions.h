// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <string>
#include <vector>

namespace tubarig::bdescriptions
{

/** Hover help for the binding blocks: the settings panel (a block's name, each setting) and the
    canvas tooltips (each inlet and outlet). Kept out of the block code, like the Rig blocks'
    texts (engine/graph/descriptions/). The BindingDescriptions tests fail if a block, setting
    or port has no text, or a text names one that doesn't exist. ASCII, short, for a young
    tubist; the settings panel is ~33 characters wide. */
struct Text
{
    const char* id;  // a setting key, "in:<port>" or "out:<port>"
    const char* text;
};

struct Block
{
    const char* type;
    const char* about;  // what the block does, a few sentences
    std::vector<Text> texts;
};

const std::vector<Block>& all();

/** "" if none. */
std::string about (const std::string& type);
std::string settingText (const std::string& type, const std::string& key);
std::string portText (const std::string& type, bool input, const std::string& name);

} // namespace tubarig::bdescriptions
