// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/bindings/BindingModel.h"
#include "engine/control/ControlProtocol.h"
#include "engine/graph/Engine.h"
#include "engine/graph/RigModel.h"

#include <set>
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

/** What an edit changed, for the app to commit and show. */
struct EditReport
{
    std::set<std::string> blocks;  // to reveal and flash (blocks added, changed or wired)
    bool recompile = true;         // false: positions only
    bool bindings = false;         // the Bindings changed (else the Rig)
};

/** What the tools read and edit. The app implements it over its RigSession, Engine and
    MeterBank; tests over plain models. Main thread. */
class Context
{
public:
    virtual ~Context() = default;
    virtual RigModel& rig() = 0;
    virtual BindingModel& bindings() = 0;
    /** The app's part of `status` (power, audio, tempo, errors): an object. */
    virtual yup::var status() const = 0;
    /** In signal order. */
    virtual std::vector<MeterInfo> meters() const = 0;
    /** Params the bindings drive, with their live values. */
    virtual std::vector<Engine::BoundParam> boundParams() const { return {}; }
    /** After every edit: save, recompile (if asked) and show it on its canvas. */
    virtual void committed (const EditReport&) {}
};

/** Runs the tools (PLAN_AI_CONTROL.md). Keeps the state that spans calls: an open batch.
    Main thread. */
class Controller
{
public:
    Reply handle (const yup::String& tool, const yup::var& args, Context& context);

    /** AI control switched off: an open batch is left as separate undo steps. */
    void reset() noexcept { batch = {}; }
    bool inBatch() const noexcept { return batch.open; }

    /** The most a decibel param may rise in one set_param (a safety limit on loudness). */
    static constexpr float maxRiseDb = 6.0f;

private:
    /** One model's part of a batch. */
    struct Side
    {
        int aiSteps = 0;  // the batch's edits that changed it (one undo step each)
        yup::String startJson, lastJson;
        std::set<std::string> touched;
    };
    struct Batch
    {
        bool open = false;
        bool byHand = false;  // a model changed between the batch's edits
        std::string label;
        Side rig, bindings;
    };
    Batch batch;
    std::set<std::string> lastRigTouched, lastBindingsTouched;  // the last batch's, for arrange scope touched

    Reply edit (const yup::String& tool, const yup::var& args, Context& context);
    Reply editBindings (const yup::String& tool, const yup::var& args, Context& context);
    void noteEdit (Context& context, const EditReport& report);
    void noticeHandEdits (Context& context);
    Reply endBatch (Context& context);
    Reply arrange (const yup::var& args, Context& context);
};

/** One-shot reads and edits without batch state (tests, simple callers). */
Reply handle (const yup::String& tool, const yup::var& args, Context& context);

} // namespace tubarig::control
