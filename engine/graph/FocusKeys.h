// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <yup_data_model/yup_data_model.h>

#include <string>
#include <vector>

/** Quick-focus keys: a key that brings a block into view. Saved as the `focus_key` property of a Rig
    Node or a Bindings / Visuals Block ("D"; none: no property). Only the editors use it: it isn't a
    binding setting, and an export for the player leaves the Rig's out. Main thread only. */
namespace tubarig::focuskeys
{

inline const yup::Identifier property ("focus_key");

/** The keys that can be given: 0 to 9 and the letters but C (clears the clip indicators) and T (taps
    the tempo). Upper case; 0 for any other character. */
char normalise (char32_t character) noexcept;

/** A block's key, or 0. */
char keyOf (const yup::DataTree& block);

/** The ids of the blocks directly in `root` that have this key. */
std::vector<std::string> blocksWith (const yup::DataTree& root, char key);

/** Gives `id` this key (0: none) and takes it from the other blocks in `root`: one undo step. An
    empty id only takes it away. False if nothing changed. */
bool assign (yup::DataTree root, yup::UndoManager& undo, const std::string& id, char key);

/** Takes every key away, without undo (a copy to be exported). */
void removeAll (yup::DataTree root);

} // namespace tubarig::focuskeys
