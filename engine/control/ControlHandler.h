// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/bindings/BindingModel.h"
#include "engine/control/ControlProtocol.h"
#include "engine/graph/Engine.h"
#include "engine/graph/RigModel.h"

#include <array>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace tubarig::control
{

class Studio;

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

/** The canvases the tools edit. */
enum class EditCanvas { rig, bindings, visuals };
inline constexpr std::array editCanvases { EditCanvas::rig, EditCanvas::bindings, EditCanvas::visuals };

/** What an edit changed, for the app to commit and show. */
struct EditReport
{
    std::set<std::string> blocks;  // to reveal and flash (blocks added, changed or wired)
    bool recompile = true;         // false: positions only
    EditCanvas canvas = EditCanvas::rig;  // the one that changed
};

/** What the tools read and edit. The app implements it over its RigSession, Engine and
    MeterBank; tests over plain models. Main thread. */
class Context
{
public:
    virtual ~Context() = default;
    virtual RigModel& rig() = 0;
    virtual BindingModel& bindings() = 0;
    /** The Visuals canvas; nullptr where there is none (a candidate has only a rig and bindings). */
    virtual VisualModel* visualModel() { return nullptr; }
    /** Why the visuals, as last committed, don't run ("" = they do). */
    virtual std::string visualsError() const { return {}; }
    /** The app's part of `status` (power, audio, tempo, errors): an object. */
    virtual yup::var status() const = 0;
    /** In signal order. */
    virtual std::vector<MeterInfo> meters() const = 0;
    /** Params the bindings drive, with their live values. */
    virtual std::vector<Engine::BoundParam> boundParams() const { return {}; }
    /** The blocks selected on the Rig canvas ("this one"). */
    virtual std::vector<std::string> selection() const { return {}; }
    /** After every edit: save, recompile (if asked) and show it on its canvas. */
    virtual void committed (const EditReport&) {}
    /** Candidates, references, takes and renders (PLAN_CAPTURE 12e); nullptr where there are
        none (a candidate's own context, simple tests). */
    virtual Studio* studio() { return nullptr; }
};

/** What a candidate changes against another rig and bindings (diff_candidate): blocks added,
    removed, changed (variant, params from -> to, in their units or choice names), cords and
    wires added and removed, binding blocks' settings. Positions are only counted. */
yup::var diffModels (const RigModel& fromRig, const BindingModel& fromBindings, const RigModel& toRig, const BindingModel& toBindings);

/** How to write a script for the Script block (ScriptGuide.cpp). */
const char* scriptGuide();

/** Tools that take `target` ("live" or "candidate:<name>"): the reads of the rig and bindings
    and every edit but the Visuals'. */
bool takesTarget (const yup::String& tool);

/** Runs the tools (PLAN_AI_CONTROL.md). Keeps the state that spans calls: an open batch.
    Main thread. */
class Controller
{
public:
    Reply handle (const yup::String& tool, const yup::var& args, Context& context);

    /** AI control switched off: an open batch is left as separate undo steps. */
    void reset() noexcept
    {
        batch = {};
        agentPlaced = {};
    }
    bool inBatch() const noexcept { return batch.open; }

    /** The most a decibel param may rise in one set_param (a safety limit on loudness). */
    static constexpr float maxRiseDb = 6.0f;
    /** The limit above applies (the live rig); a candidate's Controller turns it off
        (PLAN_CAPTURE decision 10: nobody hears a candidate until it's rendered or applied). */
    bool limitRises = true;

private:
    /** One of something per canvas. */
    template <typename T>
    struct PerCanvas
    {
        std::array<T, editCanvases.size()> items {};
        T& operator[] (EditCanvas c) noexcept { return items[static_cast<std::size_t> (c)]; }
        const T& operator[] (EditCanvas c) const noexcept { return items[static_cast<std::size_t> (c)]; }
    };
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
        PerCanvas<Side> sides;
    };
    Batch batch;
    PerCanvas<std::set<std::string>> lastTouched;  // the last batch's, for arrange scope touched

    /** Blocks an agent added without x / y (11e-3), with where they were last put: they are
        placed again from their cords when an edit wires them, until the user moves one. */
    PerCanvas<std::map<std::string, std::pair<float, float>>> agentPlaced;

    Reply edit (const yup::String& tool, const yup::var& args, Context& context);
    /** The Bindings and the Visuals: the same blocks and wires. tool: by its Bindings name. */
    Reply editBlocks (const yup::String& tool, EditCanvas canvas, const yup::var& args, Context& context);
    void noteEdit (Context& context, const EditReport& report);
    void noticeHandEdits (Context& context);
    Reply endBatch (Context& context);
    Reply arrange (const yup::var& args, Context& context);

    /** Where a block added with no x / y and no `near` goes for now: the top row, right of every box. */
    std::pair<float, float> provisionalPlace (Context& context, EditCanvas canvas) const;
    /** After an edit wired `ends`: places the agent-placed ones among them from their cords (the
        rest stay; what has no room below moves down a row), folded into the edit's undo step
        (outside a batch: the model is put back to `startJson` and the end state replayed as one
        step named `label`). Returns the ids it moved. */
    std::vector<std::string> placeFromCords (Context& context, EditCanvas canvas, const std::set<std::string>& ends,
                                             const yup::String& startJson, const char* label);
};

/** One-shot reads and edits without batch state (tests, simple callers). */
Reply handle (const yup::String& tool, const yup::var& args, Context& context);

} // namespace tubarig::control
