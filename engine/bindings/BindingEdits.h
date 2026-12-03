// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/bindings/BindingModel.h"

namespace tubarig::bedits
{

/** The Binding editor's operations on a BindingModel, one undo transaction each. */

std::string uniqueId (const BindingModel& model, const std::string& type);
std::string addBlock (BindingModel& model, const std::string& type, float x, float y);
void deleteBlocks (BindingModel& model, const std::vector<std::string>& ids);

/** Whether connect() would succeed (no change to the model): the editor colours ports with it. */
bool canWire (const BindingModel& model, const std::string& from, int fromPort, const std::string& to, int toPort);

/** False if a port doesn't exist, the types don't connect (§A3 coercions allowed), or it
    would make a loop. A wire already into that input is replaced. */
bool connect (BindingModel& model, const std::string& from, int fromPort, const std::string& to, int toPort);
void disconnect (BindingModel& model, int wireIndex);
void moveBlock (BindingModel& model, const std::string& id, float x, float y);
void set (BindingModel& model, const std::string& id, const std::string& key, const yup::var& value);
/** Several settings in one undo step. */
void set (BindingModel& model, const std::string& id, const std::vector<std::pair<std::string, yup::var>>& settings);

std::vector<yup::DataTree> wires (const BindingModel& model);
const BindingBlockInfo* infoFor (const BindingModel& model, const std::string& id);
const BindingBlockInfo* infoForType (const std::string& type);

/** "delay.feedback", "a", "scaled_radial": the settings marked inLabel, for the box. */
std::string summary (const yup::DataTree& block);

/** The type of a block's output port (for cord styles). */
PortType outputType (const BindingModel& model, const std::string& id, int port);

struct Clip
{
    std::vector<yup::DataTree> blocks, wires;
    bool empty() const noexcept { return blocks.empty(); }
};
Clip copyBlocks (const BindingModel& model, const std::vector<std::string>& ids);
std::vector<std::string> pasteBlocks (BindingModel& model, const Clip& clip, float dx, float dy);

} // namespace tubarig::bedits
