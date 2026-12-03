// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "app/canvas/Canvas.h"

namespace tubarig
{

/** A column of block types beside a Canvas: drag one onto the canvas to add it (the canvas
    previews the drop and highlights the cord under it). Shared by both editors. */
class Palette final : public yup::Component
{
public:
    Palette (Canvas& canvas, yup::String title, std::vector<std::string> types);

    /** A type dropped on the canvas, at a point in the canvas's coordinates. */
    std::function<void (const std::string& type, yup::Point<float> canvasScreen)> onDrop;

    /** The drop preview's label (the box as it will appear); unset = the type. */
    std::function<yup::String (const std::string& type)> previewLabel;

    /** Whether a new block of this type can be inserted into a cord (blue) or not (red). */
    std::function<bool (const std::string& type, int cord)> canDropOnCord;

    void paint (yup::Graphics& g) override;
    void mouseDown (const yup::MouseEvent& e) override;
    void mouseDrag (const yup::MouseEvent& e) override;
    void mouseUp (const yup::MouseEvent& e) override;

private:
    yup::Rectangle<float> rowBounds (int i) const;

    Canvas& canvas;
    yup::String title;
    std::vector<std::string> types;
    int dragging = -1;
};

} // namespace tubarig
