// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "app/canvas/Canvas.h"

namespace tubarig
{

/** A column of block types beside a Canvas: drag one onto the canvas to add it (the canvas
    previews the drop and highlights the cord under it). Shared by both editors.

    Items sit in sections; a named section has a header that collapses it on click (an
    unnamed one has no header). Empty sections are hidden. The wheel scrolls a long list. */
class Palette final : public yup::Component
{
public:
    struct Item
    {
        std::string type;
        std::string variant;  // "" = the type's default
        std::string label;
    };

    struct Section
    {
        std::string name;  // "" = no header
        std::vector<Item> items;
        bool collapsed = false;
    };

    Palette (Canvas& canvas, yup::String title, std::vector<Section> sections);

    /** An item dropped on the canvas, at a point in the canvas's coordinates. */
    std::function<void (const Item& item, yup::Point<float> canvasScreen)> onDrop;

    /** The drop preview's label (the box as it will appear); unset = the item's label. */
    std::function<yup::String (const Item& item)> previewLabel;

    /** Of the cords a new block of this item touches, the ones it can be inserted into (blue). */
    std::function<std::vector<int> (const Item& item, const std::vector<int>& touched)> canDropOnCords;

    /** The item under the pointer changed, for the editors' hover help: the last item stays while
        the pointer is anywhere inside the palette (gaps, headers); nullptr once it leaves. */
    std::function<void (const Item* item)> onHover;

    /** Wide enough for the longest label, header and the title on one line. */
    float getPreferredWidth() const;

    void paint (yup::Graphics& g) override;
    void mouseDown (const yup::MouseEvent& e) override;
    void mouseDrag (const yup::MouseEvent& e) override;
    void mouseUp (const yup::MouseEvent& e) override;
    bool mouseWheel (const yup::MouseEvent& e, const yup::MouseWheelData& wheel) override;
    void mouseMove (const yup::MouseEvent& e) override;
    void mouseExit (const yup::MouseEvent& e) override;

private:
    struct Row
    {
        int section = 0, item = -1;  // item -1 = the section's header
        yup::Rectangle<float> bounds;
    };

    std::vector<Row> layoutRows() const;
    const Item* itemAt (yup::Point<float> p) const;
    void hoverAt (yup::Point<float> p);  // the item at p; elsewhere inside keeps the last one
    void setHovered (const Item* item);

    Canvas& canvas;
    yup::String title;
    std::vector<Section> sections;
    const Item* dragging = nullptr;
    const Item* hovered = nullptr;  // items never move (sections are fixed), so pointers stay valid
    float scroll = 0.0f;
};

} // namespace tubarig
