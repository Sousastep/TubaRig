// SPDX-License-Identifier: GPL-2.0-or-later
// The Visuals canvas's blocks (PLAN_VFX §5): its own, and the binding blocks it shares.
#pragma once

#include "engine/bindings/BindingBlock.h"
#include "engine/visuals/BellState.h"
#include "engine/visuals/VisualSnapshot.h"

#include <string>
#include <vector>

namespace tubarig
{

/** What an LED Bell block asks for this frame. */
struct BellOutput
{
    bool on = false;  // false: the bell is dark and its port free for other programs
    float maximum = 0.66f;
    BellMask mask = BellMask::angle;
    float delayMs = 0.0f;
    BellState look;
};

/** What a Scenes block tells the Look it shows; read at the next frame. */
struct LookCue
{
    bool given = false;      // a Scenes block shows this look (or may)
    bool change = false;     // it comes up now, still in the dark: draw
    float drive = 0.0f;      // the signal of the slot that shows it
    std::uint32_t song = 0;  // which song: a new number = draw what lasts a song, too
};
struct VisualLook
{
    BellState state;
    LookCue cue;
};

/** One frame's inputs and outputs on the Visuals canvas (TickContext::visuals). Visuals thread. */
struct VisualTick
{
    const VisualSlot* slots = nullptr;    // by BlockConfig::source
    const bool* present = nullptr;        // false: the engine sends nothing for that source now
    VisualLook* looks = nullptr;          // by BlockConfig::look
    int numLooks = 0;
    BellOutput* bell = nullptr;           // the LED Bell's
    BellMask mask = BellMask::angle;      // how the frame before was cut
};

/** The canvases a binding block type is on. Controllers, MIDI, OSC and what changes the rig or the
    tempo stay in Bindings; what shapes, decides, or only reads the engine is on both (§3.1). */
enum class BlockCanvas { bindings, visuals, both };
BlockCanvas canvasOf (const std::string& type);

/** Every block type of the Visuals canvas: its own first, then the shared ones. */
class VisualRegistry
{
public:
    static const std::vector<BindingRegistry::Entry>& entries();
    static BindingBlockPtr create (const std::string& type);
};

/** To Visuals (Bindings canvas, listed by BindingRegistry). */
BindingRegistry::Entry toVisualsEntry();

} // namespace tubarig
