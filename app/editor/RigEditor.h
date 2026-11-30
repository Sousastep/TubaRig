// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "app/RigSession.h"
#include "app/canvas/Canvas.h"

#include <map>

namespace tubarig
{

/** The Rig editor (PLAN.md §5, Step 4a): a palette of block types beside the Pd-style
    canvas. Drag a type onto the canvas to add it (onto a cord to insert it there); drag an
    unconnected box onto a cord to insert it; drag from an outlet to an inlet to connect;
    click a cord or box and press Delete (deleting a box closes the gap); click a box's
    underlined variant for the variant dropdown (a hot-swap). Right-click the background
    for an Add menu. Every edit goes through edits:: (engine/graph/RigEdits.h) and
    RigSession::commit(), so the engine crossfades it while playing. Thin in/out meter
    bars sit beside each box. */
class RigEditor final : public yup::Component
{
public:
    RigEditor (RigSession& session, Engine& engine);
    ~RigEditor() override;

    /** Main thread, 60 Hz: rebuilds the canvas if the rig changed, reads the meters. */
    void update();

    Canvas& getCanvas() noexcept { return canvas; }

    void resized() override;
    void paint (yup::Graphics& g) override;

private:
    class Palette;

    struct Meter
    {
        EffectNodePtr node;
        float in = 0.0f, out = 0.0f;
        bool clipped = false;
    };

    void rebuild();
    void commit();
    void dropFromPalette (const std::string& type, yup::Point<float> canvasScreen);
    void showVariantMenu (const std::string& id, yup::Rectangle<float> area);
    void showAddMenu (yup::Point<float> canvasPos, yup::Point<float> screen);
    void paintMeters (yup::Graphics& g, const CanvasBox& box, yup::Rectangle<float> r);

    RigSession& session;
    Engine& engine;
    Canvas canvas;
    std::unique_ptr<Palette> palette;
    int shownRevision = -1;
    std::map<std::string, Meter> meters;
    yup::PopupMenu::Ptr menu;
};

} // namespace tubarig
