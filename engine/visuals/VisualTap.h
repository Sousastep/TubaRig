// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/core/Realtime.h"
#include "engine/visuals/VisualSnapshot.h"

#include <memory>
#include <vector>

namespace tubarig
{

struct RenderPlan;
struct TempoContext;
class BindingProgram;
class VisualSource;
class LooperSource;
class GateSource;

/** What a To Visuals binding block passes on. Audio thread only: the bindings write it in their
    tick, the tap reads it after. */
struct BindingVisual
{
    float value = 0.0f;
    bool gate = false;
    std::uint32_t gateRises = 0, triggers = 0;
};

class BindingVisualSource
{
public:
    virtual ~BindingVisualSource() = default;
    virtual const BindingVisual& getVisual() const noexcept = 0;
};

/** The visuals' sources, resolved against one plan and its bindings (compiling thread) and
    published with them, so it only points at what is alive. */
class VisualTap
{
public:
    VisualTap (const std::vector<VisualSourceRef>& sources, std::uint32_t layout, const RenderPlan& plan, const BindingProgram* bindings);

    /** Audio thread, after each chunk of audio: pushes a snapshot for every multiple of
        VisualSnapshot::every in (start, start + samples]. */
    struct Chunk
    {
        std::uint64_t start = 0;  // the clock's sample count before it
        int samples = 0;
        int callback = 0, ahead = 0;
        std::uint32_t epoch = 0;
        double sampleRate = 48000.0;
        std::uint32_t onsets = 0;
    };
    void capture (VisualQueue& queue, const Chunk& chunk, const TempoContext& tempo, const AnalysisContext& analysis) const noexcept TUBARIG_NONBLOCKING;

private:
    struct Entry  // at most one is set; none: the source isn't there, its slot stays at rest
    {
        const VisualSource* send = nullptr;
        const BindingVisualSource* binding = nullptr;
        const LooperSource* looper = nullptr;
        const GateSource* gate = nullptr;
        bool isGate = false;
    };
    std::vector<Entry> entries;
    std::uint32_t layout;
};

} // namespace tubarig
