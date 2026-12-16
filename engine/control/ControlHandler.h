// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/bindings/BindingModel.h"
#include "engine/control/ControlProtocol.h"
#include "engine/graph/RigModel.h"

#include <string>
#include <vector>

namespace tubarig::control
{

/** One Rig block's meter, as the app's MeterBank reads it. */
struct MeterInfo
{
    std::string id;
    float level = 0.0f;  // output RMS (linear; its input if it has no output)
    float hold = 0.0f;   // 1.5 s peak hold (linear)
    float grShare = -1.0f;  // gain reduction, 0..1 of the meter; -1 = not a dynamics block
    bool clipped = false;
    bool modulator = false;
    float value = 0.0f;  // a modulator's current output
};

/** What the tools read. The app implements it over its RigSession, Engine and MeterBank;
    tests over plain models. */
class Context
{
public:
    virtual ~Context() = default;
    virtual const RigModel& rig() const = 0;
    virtual const BindingModel& bindings() const = 0;
    /** The app's part of `status` (power, audio, tempo, errors): an object. */
    virtual yup::var status() const = 0;
    /** In signal order. */
    virtual std::vector<MeterInfo> meters() const = 0;
};

/** Runs one tool. Main thread (it reads the models). */
Reply handle (const yup::String& tool, const yup::var& args, const Context& context);

} // namespace tubarig::control
