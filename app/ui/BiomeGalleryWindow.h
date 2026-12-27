// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

// The Biome Gallery (PLAN_BIOMES §6 Step 4, build/biome-evidence/step3-codex-review-and-specs.md §6):
// an owned top-level window, never an overlay in the main window, so it sits above the editor's
// dividers and never blocks audio, MIDI or the gamepad. A live chooser: clicking a card (or
// Return / Space on it) makes that biome active at once and the window stays open for comparing;
// Return to PD activates PD; Escape or Close hides it and gives the keyboard back to the main window.
//
// YUI (app/ui/yui/biome_gallery.yui, embedded) draws the chrome: panel, header, theme pill,
// cards, checkmark, selection and focus outlines, buttons. If it can't load (TUBARIG_YUI_BREAK),
// the same chrome is painted natively. C++ owns layout, scrolling, keyboard, switching and the
// miniatures: one compact demonstration patch drawn by the real painters (PD's own path, or
// createCanvasBiome through a noninteractive Canvas::setBiomeOverride) into a texture per card,
// inside a YuiStampCache::PrivateScope, so the live canvases' stamp caches are never touched.

#include "app/ui/Biome.h"

#include <yup_gui_widgets/yup_gui_widgets.h>

#include <functional>
#include <memory>
#include <optional>

namespace tubarig
{

class BiomeGalleryWindow final : public yup::DocumentWindow
{
public:
    struct Callbacks
    {
        std::function<void (biome::Id)> choose;  // biome::setActive and its failure report
        std::function<void()> closed;            // the gallery hid: give the main window its focus back
    };

    explicit BiomeGalleryWindow (Callbacks callbacks);
    ~BiomeGalleryWindow() override;

    /** Shows it (sized for the screen, or `size`), focused on the active biome's card. */
    void open (std::optional<yup::Size<int>> size = {});
    /** The theme, accessibility options or active biome changed: recolour, re-render stale
        miniatures; selection, focus and scroll stay. */
    void refresh();
    /** Hides it and frees the miniatures' textures. */
    void close();

    /** What --snapshot captures with --biome-gallery. */
    yup::Component& getContent() noexcept;
    /** One line for logs and evidence: YUI state, columns, miniatures rendered and their time. */
    yup::String describe() const;

    void resized() override;
    bool keyDown (const yup::KeyPress& key, const yup::Point<float>& position) override;
    void userTriedToCloseWindow() override { close(); }

private:
    class Content;
    std::unique_ptr<Content> content;
};

} // namespace tubarig
