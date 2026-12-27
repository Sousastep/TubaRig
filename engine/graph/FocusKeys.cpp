// SPDX-License-Identifier: GPL-2.0-or-later
#include "FocusKeys.h"

namespace tubarig::focuskeys
{

namespace
{
std::string idOf (const yup::DataTree& block) { return block.getProperty ("id", "").toString().toStdString(); }

void write (yup::DataTree block, yup::UndoManager* undo, char key)
{
    auto t = block.beginTransaction (undo);
    if (key == 0)
        t.removeProperty (property);
    else
        t.setProperty (property, yup::String (std::string (1, key)));
}
} // namespace

char normalise (char32_t c) noexcept
{
    if (c >= U'a' && c <= U'z')
        c -= U'a' - U'A';
    const bool usable = (c >= U'0' && c <= U'9') || (c >= U'A' && c <= U'Z' && c != U'C' && c != U'T');
    return usable ? static_cast<char> (c) : '\0';
}

char keyOf (const yup::DataTree& block)
{
    const auto text = block.getProperty (property, "").toString().toStdString();
    return text.size() == 1 ? normalise (static_cast<unsigned char> (text[0])) : '\0';
}

std::vector<std::string> blocksWith (const yup::DataTree& root, char key)
{
    std::vector<std::string> ids;
    for (int i = 0; key != 0 && i < root.getNumChildren(); ++i)
        if (const auto c = root.getChild (i); keyOf (c) == key)
            ids.push_back (idOf (c));
    return ids;
}

bool assign (yup::DataTree root, yup::UndoManager& undo, const std::string& id, char key)
{
    std::vector<std::pair<yup::DataTree, char>> changes;
    for (int i = 0; i < root.getNumChildren(); ++i)
    {
        const auto c = root.getChild (i);
        const auto has = keyOf (c);
        if (! id.empty() && idOf (c) == id)
        {
            if (has != key)
                changes.push_back ({ c, key });
        }
        else if (key != 0 && has == key)
            changes.push_back ({ c, '\0' });
    }
    if (changes.empty())
        return false;
    yup::UndoManager::ScopedTransaction t (undo, "Quick-focus key");
    for (const auto& [block, k] : changes)
        write (block, &undo, k);
    return true;
}

void removeAll (yup::DataTree root)
{
    for (int i = 0; i < root.getNumChildren(); ++i)
        if (const auto c = root.getChild (i); c.hasProperty (property))
            write (c, nullptr, '\0');
}

} // namespace tubarig::focuskeys
