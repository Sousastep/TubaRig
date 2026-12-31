// SPDX-License-Identifier: GPL-2.0-or-later
// What the Script block needs from whoever compiles its source (YDSP, scripting/YdspHost.h). The
// engine itself knows no compiler: without a host (the Pi player) a Script block passes its input on.
#pragma once

#include "engine/core/Analysis.h"
#include "engine/core/Params.h"
#include "engine/core/Tempo.h"

#include <memory>
#include <string>
#include <vector>

namespace tubarig
{

/** Something the compiler says about a source; lines and columns count from 1 (0 = nowhere), the
    end is exclusive. */
struct ScriptProblem
{
    bool error = true;  // else a warning
    int line = 0, column = 0, endLine = 0, endColumn = 0;
    std::string message;

    /** "line 12: unknown name 'x'" */
    std::string toString() const;
};

/** What a source turned out to be. */
struct ScriptInfo
{
    std::vector<ScriptProblem> problems;
    bool ok = false;               // it compiles, and a Script block can run it
    std::string name;              // declare name "..."
    std::string description;       // declare description "..."
    std::vector<ParamSpec> params;  // the strings live for the program
    int latency = 0;
    int inputs = 0, outputs = 0;    // sound channels: 0, 1 or 2 in; 1 or 2 out
    bool usesSidechain = false, usesMod = false, usesPitch = false, usesEnv = false;

    /** The first error ("" = none), and how many more there are. */
    std::string firstError() const;
};

/** One chunk for a running script. */
struct ScriptIO
{
    const float* in[2] {};         // never null
    float* out[2] {};              // the same pointer twice for a mono block; may not be `in`
    int outChannels = 2;
    bool stereoIn = true;          // false: in[1] is in[0]
    const float* sidechain[2] {};  // null: unwired
    const float* mod = nullptr;    // null: unwired
    const float* values = nullptr;  // one per ScriptInfo::params, as set now
    const AnalysisContext* analysis = &noAnalysis;
    const TempoContext* tempo = &noTempo;
    int numSamples = 0;
};

/** One compiled script that runs. prepare() and destruction off the audio thread. */
class ScriptInstance
{
public:
    virtual ~ScriptInstance() = default;
    /** `values`: what the params start at. False: it can't run at this rate. */
    virtual bool prepare (double sampleRate, int maxBlock, const float* values) = 0;
    virtual void process (const ScriptIO& io) noexcept = 0;
    /** It put out something that is no number and was restarted, at least once. Any thread. */
    virtual bool hasBroken() const noexcept = 0;
};

/** Compiles sources. Any thread but the audio thread. */
class ScriptHost
{
public:
    virtual ~ScriptHost() = default;

    /** Compiles `source` (once: the answer is kept). */
    virtual std::shared_ptr<const ScriptInfo> describe (const std::string& source) = 0;

    /** nullptr if it doesn't compile. */
    virtual std::unique_ptr<ScriptInstance> make (const std::string& source) = 0;

    /** Runs a source for a moment before it goes into the rig: "" if it is fit to play, else why not
        (it takes too long, or puts out no numbers). load: the share of the time it needs, stereo. */
    virtual std::string tryOut (const std::string& source, float* load = nullptr) = 0;

    /** The one that Script blocks use, or nullptr. Set it before any rig loads. */
    static ScriptHost* current() noexcept;
    static void setCurrent (ScriptHost* host) noexcept;
};

namespace scripts
{
/** The string of a top-level `declare <key> "..."` in a source, without compiling it; "" = none. */
std::string declared (const std::string& source, const std::string& key);

/** Whether a param of a block of this type means the same in every block of the type. Not so a
    Script's own: a Target on one that is gone must not grab another script's. */
bool sharedByType (const std::string& type, const std::string& paramId);

/** `text`, kept for good (ParamSpec holds plain pointers). Any thread but the audio thread. */
const char* kept (const std::string& text);
} // namespace scripts

} // namespace tubarig
