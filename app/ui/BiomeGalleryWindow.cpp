// SPDX-License-Identifier: GPL-2.0-or-later
#include "BiomeGalleryWindow.h"

#include "app/ui/ContentSize.h"
#include "app/canvas/BlackTideBiome.h"
#include "app/canvas/Canvas.h"
#include "app/canvas/ClearwaterBiome.h"
#include "app/canvas/CurveRouter.h"
#include "app/canvas/LoomRouter.h"
#include "app/canvas/IonKilnBiome.h"
#include "app/canvas/JellybeanBiome.h"
#include "app/canvas/MossgroveBiome.h"
#include "app/canvas/SporeglowBiome.h"
#include "app/canvas/YuiStampCache.h"
#include "app/ui/BiomeGalleryLayout.h"
#include "app/ui/TextDraw.h"
#include "app/ui/Theme.h"

#include <TubaRigYui/TubaRigYui.h>

#include <array>
#include <cmath>
#include <cstdio>

namespace tubarig
{

namespace
{
constexpr int numCards = static_cast<int> (biome::registry.size());
constexpr int returnIndex = numCards, closeIndex = numCards + 1;  // focus stops after the cards

std::optional<yup::String> embedded (const yup::String& path)
{
    std::size_t size = 0;
    const auto* data = tubarig::TubaRigYui_find (path.toRawUTF8(), size);
    if (data == nullptr)
        return std::nullopt;
    return yup::String::fromUTF8 (reinterpret_cast<const char*> (data), static_cast<int> (size));
}

yup::ThemePalette chromePalette (theme::Mode mode)
{
    const auto h = gallery::chromeFor (mode);
    using yup::Color;
    yup::Color sources[] = { Color (h.paper), Color (h.selection), Color (h.ink) };
    yup::ThemePalette p (yup::Span<const yup::Color> (sources, 3),
                         mode == theme::Mode::light ? yup::ThemePalette::Mode::light : yup::ThemePalette::Mode::dark);
    using R = yup::ThemePalette::Role;
    p.setColor (R::background, Color (h.paper));
    p.setColor (R::surface, Color (h.surface));
    p.setColor (R::surfaceRaised, Color (h.surface));
    p.setColor (R::outline, Color (h.edge));
    p.setColor (R::text, Color (h.ink));
    p.setColor (R::textMuted, Color (h.detail));
    p.setColor (R::accent, Color (h.selection));
    p.setColor (R::onAccent, Color (h.onSelection));
    // Keep in step with the list at the top of biome_gallery.yui (a misspelt name reads transparent)
    p.setCustomColor ("paper", Color (h.paper));
    p.setCustomColor ("ink", Color (h.ink));
    p.setCustomColor ("detail", Color (h.detail));
    p.setCustomColor ("edge", Color (h.edge));
    p.setCustomColor ("selection", Color (h.selection));
    p.setCustomColor ("focus", Color (h.focus));
    p.setCustomColor ("onSelection", Color (h.onSelection));
    p.setCustomColor ("hover", Color (h.hover));
    return p;
}

/** The three chrome drawings, parsed once from the embedded document. Each component makes its
    own DrawingStyle from them (a style is bound to the component it was made for). */
struct Art
{
    bool tried = false;
    yup::DataTree panel, card, button;
    yup::String error;

    bool ready()
    {
        if (! tried)
            load();
        return error.isEmpty();
    }

    void load()
    {
        tried = true;
        const auto broken = YuiStampCache::breakMode();
        const yup::String resource = "biome_gallery.yui";
        auto text = embedded (broken == "missing" ? yup::String ("no-such-file.yui") : resource);
        if (! text.has_value())
        {
            error = "resource not found";
        }
        else
        {
            if (broken == "broken")
                *text = text->replace ("drawing GalleryPanel {", "drawing GalleryPanel { rect { bounds: ; ");
            else if (broken == "compile")
                *text = text->replace ("fill: palette.paper;", "fill: palette.paper.noSuchMethod ();");
            const auto parsed = yup::YuiParser::parse (*text, [] (const yup::String& p) { return embedded (p); }, resource);
            if (! parsed.wasOk())
                error = "parse failed: " + parsed.diagnostics.front().toString();
            for (int i = 0; error.isEmpty() && i < parsed.document.getNumChildren(); ++i)
            {
                auto c = parsed.document.getChild (i);
                if (c.getType() != yup::Identifier ("drawing"))
                    continue;
                const auto name = c.getProperty ("name").toString();
                if (name == "GalleryPanel")
                    panel = c;
                else if (name == "GalleryCard")
                    card = c;
                else if (name == "GalleryButton")
                    button = c;
            }
            if (error.isEmpty() && (! panel.isValid() || ! card.isValid() || ! button.isValid()))
                error = "a gallery drawing is missing";
        }
        if (! error.isEmpty())
            std::fprintf (stderr, "yui: biome_gallery.yui: %s (the gallery paints natively)\n", error.toRawUTF8());
    }

    /** A style for `target`, or null (the caller paints natively). */
    yup::DrawingStyle::Ptr make (yup::Component& target, const yup::DataTree& tree)
    {
        if (! ready())
            return nullptr;
        yup::DataTreeDiagnostic diagnostic;
        auto made = yup::DrawingStyle::create (target, tree, nullptr, &diagnostic);
        if (made.failed())
        {
            if (error.isEmpty())
                std::fprintf (stderr, "yui: biome_gallery.yui: compile failed: %s (the gallery paints natively)\n", made.getErrorMessage().toRawUTF8());
            error = "compile failed: " + made.getErrorMessage();
            return nullptr;
        }
        return made.getReference();
    }
};

const yup::Font& uiFont()
{
    static const auto f = yup::ApplicationTheme::getGlobalTheme()->getDefaultFont();
    return f;
}

constexpr bool isHudBiome (biome::Id id) noexcept
{
    return id == biome::Id::mechaHud || id == biome::Id::cyberdeck || id == biome::Id::callout;
}

constexpr float previewBleed (biome::Id id) noexcept
{
    switch (id)
    {
        case biome::Id::mechaHud: return 10.0f;
        case biome::Id::cyberdeck: return 8.0f;
        case biome::Id::callout: return 12.0f;
        default: return 0.0f;
    }
}

/** A glass biome's constants (shadow recipes for the fit), else null. */
const GlassLook* glassLook (biome::Id id) noexcept
{
    switch (id)
    {
        case biome::Id::blackTide: return &BlackTideBiome::lookOf();
        case biome::Id::jellybean: return &JellybeanBiome::lookOf();
        case biome::Id::ionKiln: return &IonKilnBiome::lookOf();
        default: return nullptr;
    }
}

/** A living biome's constants (bleed, shadow and route mode for the fit), else null. */
const LivingLook* livingLook (biome::Id id) noexcept
{
    switch (id)
    {
        case biome::Id::mossgrove: return &MossgroveBiome::lookOf();
        case biome::Id::sporeglow: return &SporeglowBiome::lookOf();
        case biome::Id::clearwater: return &ClearwaterBiome::lookOf();
        default: return nullptr;
    }
}

/** The glass and living biomes' own compact patch (step6-codex-glass-specs.md, Gallery): a stick fanning to
    three lower inputs under a delay, an LFO whose modulation crosses the fan, a faded audio cord
    into the output's second inlet and empty paper below for the floating shadows. Widths are
    measured after the override; gutters are at least 20 u. */
void setGlassDemoPatch (Canvas& canvas, biome::Id id)
{
    std::vector<CanvasBox> boxes;
    const auto box = [&] (const char* boxId, const char* label, float x, float y, int in, int out, std::vector<bool> modIn = {}, std::vector<bool> modOut = {})
    {
        CanvasBox b;
        b.id = boxId;
        b.label = label;
        b.pos = { x, y };
        b.numInputs = in;
        b.numOutputs = out;
        b.modInputs = std::move (modIn);
        b.modOutputs = std::move (modOut);
        boxes.push_back (std::move (b));
    };
    box ("stick", "Stick", 0.0f, 0.0f, 0, 1);
    box ("lfo", "LFO JB", 190.0f, 16.0f, 1, 1, {}, { true });  // its inlet stays empty
    box ("delay", "Delay JB", 72.0f, 72.0f, 1, 1);             // its inlet stays empty
    box ("gain", "Gain", 0.0f, 146.0f, 1, 1);
    box ("ota", "Filter OTA", 110.0f, 146.0f, 2, 1, { false, true });
    box ("out", "Output", 228.0f, 146.0f, 2, 0);
    const auto width = [&] (std::size_t i) { return canvas.boxBounds (boxes[i]).getWidth(); };
    constexpr float gutter = 20.0f;
    boxes[4].pos.setX (std::max (110.0f, width (3) + gutter));
    boxes[5].pos.setX (std::max (228.0f, boxes[4].pos.getX() + width (4) + gutter));
    const float fanCentre = 0.5f * (boxes[5].pos.getX() + width (5));
    boxes[2].pos.setX (std::round (fanCentre - 0.5f * width (2)));
    boxes[1].pos.setX (std::max (boxes[1].pos.getX(), boxes[0].pos.getX() + width (0) + 2.0f * gutter));
    if (id == biome::Id::jellybean && width (3) + gutter <= boxes[2].pos.getX())
    {
        // A shallower span for the sagging ropes, where the measured clearance permits
        boxes[3].pos.setY (94.0f);
        boxes[0].pos.setX (std::min (66.0f, boxes[1].pos.getX() - width (0) - gutter));
    }

    std::vector<CanvasCord> cords;
    const auto cord = [&] (const char* from, int fp, const char* to, int tp, CordStyle style, bool faded = false)
    {
        CanvasCord c;
        c.from = from;
        c.fromPort = fp;
        c.to = to;
        c.toPort = tp;
        c.style = style;
        c.faded = faded;
        cords.push_back (std::move (c));
    };
    cord ("stick", 0, "gain", 0, CordStyle::control);
    cord ("stick", 0, "ota", 0, CordStyle::control);
    cord ("stick", 0, "out", 0, CordStyle::control);
    cord ("lfo", 0, "ota", 1, CordStyle::mod);
    cord ("delay", 0, "out", 1, CordStyle::audio, true);
    canvas.setContent (std::move (boxes), std::move (cords));
}

/** Fits a demo with curved cables: its boxes, its routes (by a temporary router, as the canvas
    will route them) with an 8 u margin, and whatever else `addBox (add, box)` says a box paints. */
template <class AddBox>
void fitRoutedDemo (Canvas& canvas, CordRouteProvider&& router, float w, float h, AddBox&& addBox)
{
    std::vector<CordGeometry::Box> gb;
    std::vector<CordGeometry::Cord> gc;
    for (const auto& b : canvas.getBoxes())
        gb.push_back (geometryBox (canvas, b));
    for (const auto& c : canvas.getCords())
        gc.push_back (geometryCord (c));
    if (gb.empty())
        return;
    std::vector<CordRoute> routes (gc.size());
    router.rebuild (gb, gc, routes);

    std::optional<yup::Rectangle<float>> all;
    const auto add = [&] (yup::Rectangle<float> r) { all = all.has_value() ? all->unionWith (r) : r; };
    for (const auto& b : gb)
    {
        const yup::Rectangle<float> r (b.bounds.x, b.bounds.y, b.bounds.width, b.bounds.height);
        add (r);
        addBox (add, r);
    }
    for (const auto& route : routes)
        if (! route.points.empty())
            add (yup::Rectangle<float> (route.bounds.x, route.bounds.y, route.bounds.width, route.bounds.height).enlarged (8.0f));
    const float z = std::clamp (std::min (w / all->getWidth(), h / all->getHeight()), 0.25f, 4.0f);
    canvas.setZoom (z);
    canvas.setOffset (yup::Point<float> (w * 0.5f, h * 0.5f) - all->getCenter() * z);
}

/** A glass box also casts two floor shadows (offset, spread, half the feather plus 4 u; at most
    64 u below the box). */
void fitGlassDemo (Canvas& canvas, const GlassLook& look, float w, float h)
{
    fitRoutedDemo (canvas, CurveRouter (look.mode), w, h, [&look] (const auto& add, yup::Rectangle<float> r)
    {
        for (const auto* layer : { &look.penumbra, &look.cast })
        {
            auto fp = (layer == &look.cast ? r.reduced (1.0f) : r.enlarged (3.0f)).translated (layer->dx, layer->dy).enlarged (0.5f * layer->feather + 4.0f);
            if (fp.getBottom() > r.getBottom() + 64.0f)
                fp.setHeight (r.getBottom() + 64.0f - fp.getY());
            add (fp);
        }
    });
}

/** A living box also grows into its bleed and casts one shadow. */
void fitLivingDemo (Canvas& canvas, const LivingLook& look, float w, float h)
{
    fitRoutedDemo (canvas, LoomRouter (look.bundling), w, h, [&look] (const auto& add, yup::Rectangle<float> r)
    {
        add (r.enlarged (look.metrics.bleed));
        add (r.reduced (1.0f).translated (look.shadow.dx, look.shadow.dy).enlarged (0.5f * look.shadow.feather + 4.0f));
    });
}

/** The compact demonstration patch every miniature draws (step3 spec §6.4): a source fanning out
    to three destinations from one outlet, a processor, a modulator whose cord crosses the fan, a
    long label that occludes passing cords, unconnected ports and a faded cord. Never the user's
    document; never the engine. For the 3 HUD biomes, derives a fresh spaced layout using the
    active preview biome's measured box widths. */
void setDemoPatch (Canvas& canvas, biome::Id id)
{
    if (glassLook (id) != nullptr || livingLook (id) != nullptr)
        return setGlassDemoPatch (canvas, id);
    std::vector<CanvasBox> boxes;
    const auto box = [&] (const char* boxId, const char* label, float x, float y, int in, int out, std::vector<bool> modIn = {}, std::vector<bool> modOut = {})
    {
        CanvasBox b;
        b.id = boxId;
        b.label = label;
        b.pos = { x, y };
        b.numInputs = in;
        b.numOutputs = out;
        b.modInputs = std::move (modIn);
        b.modOutputs = std::move (modOut);
        boxes.push_back (std::move (b));
    };
    box ("stick", "Stick", 0.0f, 0.0f, 0, 1);
    box ("lfo", "LFO JB", 262.0f, 0.0f, 1, 1, {}, { true });  // its inlet stays unconnected
    box ("long", "Solo Delay JB 1/8 dotted", 64.0f, 52.0f, 1, 1);  // unconnected inlet; occludes the fan
    box ("delay", "Target Delay.time", -6.0f, 116.0f, 1, 0);
    box ("filter", "Filter OTA", 150.0f, 116.0f, 2, 1, { false, true });
    box ("gain", "Target Gain.level", 272.0f, 116.0f, 1, 0);
    box ("out", "Output", 150.0f, 176.0f, 2, 0);

    if (isHudBiome (id))
    {
        // Row origins: 0, 64, 144, 224 u. Space the 3 target boxes by measured width + 24 u,
        // center the long occluder across the fan, keep Stick/LFO on row 0 and Output under Filter.
        const float delayX = -6.0f;
        const float delayW = canvas.boxBounds (boxes[3]).getWidth();
        const float filterX = delayX + delayW + 24.0f;
        const float filterW = canvas.boxBounds (boxes[4]).getWidth();
        const float gainX = filterX + filterW + 24.0f;
        const float gainW = canvas.boxBounds (boxes[5]).getWidth();
        const float fanCenter = 0.5f * (delayX + gainX + gainW);
        const float longW = canvas.boxBounds (boxes[2]).getWidth();

        boxes[0].pos = { 0.0f, 0.0f };
        boxes[1].pos = { gainX, 0.0f };
        boxes[2].pos = { std::round (fanCenter - longW * 0.5f), 64.0f };
        boxes[3].pos = { delayX, 144.0f };
        boxes[4].pos = { filterX, 144.0f };
        boxes[5].pos = { gainX, 144.0f };
        boxes[6].pos = { filterX, 224.0f };
    }

    std::vector<CanvasCord> cords;
    const auto cord = [&] (const char* from, int fp, const char* to, int tp, CordStyle style, bool faded = false)
    {
        CanvasCord c;
        c.from = from;
        c.fromPort = fp;
        c.to = to;
        c.toPort = tp;
        c.style = style;
        c.faded = faded;
        cords.push_back (std::move (c));
    };
    cord ("stick", 0, "delay", 0, CordStyle::control);
    cord ("stick", 0, "filter", 0, CordStyle::control);
    cord ("stick", 0, "gain", 0, CordStyle::control);
    cord ("lfo", 0, "filter", 1, CordStyle::mod);
    cord ("filter", 0, "out", 0, CordStyle::audio);
    cord ("long", 0, "out", 1, CordStyle::audio, true);
    canvas.setContent (std::move (boxes), std::move (cords));
}

/** Fits the demo patch into a w x h preview with a margin. */
void fitDemo (Canvas& canvas, biome::Id id, float w, float h)
{
    if (const auto* look = glassLook (id); look != nullptr)
        return fitGlassDemo (canvas, *look, w, h);
    if (const auto* look = livingLook (id); look != nullptr)
        return fitLivingDemo (canvas, *look, w, h);
    std::optional<yup::Rectangle<float>> all;
    for (const auto& b : canvas.getBoxes())
    {
        const auto r = canvas.boxBounds (b);
        all = all.has_value() ? all->unionWith (r) : r;
    }
    if (! all.has_value())
        return;
    const auto area = isHudBiome (id)
        ? all->enlarged (previewBleed (id) + 4.0f)
        : all->enlarged (10.0f, 8.0f);
    const float z = std::clamp (std::min (w / area.getWidth(), h / area.getHeight()), 0.25f, 4.0f);
    canvas.setZoom (z);
    canvas.setOffset (yup::Point<float> (w * 0.5f, h * 0.5f) - area.getCenter() * z);
}
} // namespace

//==============================================================================
class BiomeGalleryWindow::Content final : public yup::Component
{
public:
    explicit Content (BiomeGalleryWindow& w, Callbacks cb)
        : window (w)
        , callbacks (std::move (cb))
    {
        setWantsKeyboardFocus (true);
        setOpaque (true);
        setTitle ("Biomes");
        addAndMakeVisible (area);
        for (int i = 0; i < numCards; ++i)
        {
            cards[static_cast<std::size_t> (i)] = std::make_unique<Card> (*this, i);
            area.addAndMakeVisible (*cards[static_cast<std::size_t> (i)]);
        }
        returnButton = std::make_unique<Button> (*this, returnIndex, "Return to PD", false);
        closeButton = std::make_unique<Button> (*this, closeIndex, "Close", false);
        crossButton = std::make_unique<Button> (*this, -1, "Close", true);
        addAndMakeVisible (*returnButton);
        addAndMakeVisible (*closeButton);
        addAndMakeVisible (*crossButton);
        preview.setBiomeOverride (biome::Id::pd);  // never follows the active biome
        setDemoPatch (preview, biome::Id::pd);
        makeStyles();
        refresh();
    }

    //==========================================================================
    void refresh()
    {
        const auto mode = theme::mode();
        const auto palette = chromePalette (mode);
        const bool hc = mode == theme::Mode::highContrast;
        const auto apply = [&] (yup::Component& c)
        {
            c.setPalette (palette);
            c.setProperty ("highContrast", hc);
        };
        apply (*this);
        setProperty ("themeName", yup::String (gallery::themeName (mode)));
        for (auto& c : cards)
        {
            apply (*c);
            c->update();
        }
        for (auto* b : { returnButton.get(), closeButton.get(), crossButton.get() })
        {
            apply (*b);
            b->update();
        }
        // Drop miniatures whose appearance is stale now; the visible ones render again when painted
        for (auto& t : thumbs)
            if (t.mode != mode || t.nonColor != theme::differentiateWithoutColor() || t.reduceMotion != theme::reduceMotion())
                t = {};
        window.setTitle ("Biomes");
        repaint();
    }

    void releasePreviews()
    {
        for (auto& t : thumbs)
            t = {};
    }

    void focusActive()
    {
        setFocusIndex (static_cast<int> (biome::active()));
        takeKeyboardFocus();
    }

    yup::String describe() const
    {
        return yup::String ("gallery: yui=") + (usingYui() ? "on" : "off (" + art.error + ")") + " columns=" + yup::String (layout.columns)
             + " card=" + yup::String (static_cast<int> (layout.cardWidth)) + "x" + yup::String (static_cast<int> (layout.cardHeight))
             + " miniatures=" + yup::String (renders) + " (" + yup::String (renderMs, 1) + " ms)";
    }

    //==========================================================================
    void paint (yup::Graphics& g) override
    {
        if (panelStyle != nullptr)
        {
            panelStyle->paint (g, *yup::ApplicationTheme::getGlobalTheme(), *this);
            return;
        }
        // Native fallback: the same chrome, plainly
        const auto h = gallery::chromeFor (theme::mode());
        const float w = getWidth(), ht = getHeight();
        g.setFillColor (yup::Color (h.paper));
        g.fillAll();
        g.setFillColor (yup::Color (h.surface));
        g.fillRect (0.0f, 0.0f, w, gallery::headerHeight);
        g.fillRect (0.0f, ht - gallery::footerHeight, w, gallery::footerHeight);
        g.setStrokeColor (yup::Color (h.edge));
        g.setStrokeWidth (1.0f);
        g.strokeLine (0.0f, gallery::headerHeight - 0.5f, w, gallery::headerHeight - 0.5f);
        g.strokeLine (0.0f, ht - gallery::footerHeight + 0.5f, w, ht - gallery::footerHeight + 0.5f);
        const float right = crossButton->getX() - 8.0f;
        g.setFillColor (yup::Color (h.ink));
        text::fillLine (g, "Biomes", uiFont().withHeight (20.0f), { layout.pad, 14.0f, right - layout.pad - 120.0f, 26.0f }, yup::Justification::centerLeft);
        g.setFillColor (yup::Color (h.detail));
        text::fillLine (g, "Choose how your patch is drawn.", uiFont().withHeight (13.0f), { layout.pad, 42.0f, right - layout.pad - 120.0f, 18.0f }, yup::Justification::centerLeft);
        const yup::Rectangle<float> pill (right - 110.0f, 26.0f, 110.0f, 24.0f);
        g.setStrokeColor (yup::Color (theme::mode() == theme::Mode::highContrast ? h.ink : h.edge));
        g.strokeRoundedRect (pill.reduced (0.5f), 12.0f);
        g.setFillColor (yup::Color (h.ink));
        text::fillLine (g, gallery::themeName (theme::mode()), uiFont().withHeight (12.0f), pill, yup::Justification::center);
    }

    void resized() override
    {
        layout = gallery::layoutFor (getWidth());
        const float pad = layout.pad, m = gallery::focusMargin;
        area.setBounds ({ 0.0f, gallery::headerHeight, getWidth(), std::max (0.0f, getHeight() - gallery::headerHeight - gallery::footerHeight) });
        const float footerY = getHeight() - gallery::footerHeight + (gallery::footerHeight - 36.0f) * 0.5f;
        returnButton->setBounds ({ pad - m, footerY - m, 132.0f + 2.0f * m, 36.0f + 2.0f * m });
        closeButton->setBounds ({ getWidth() - pad - 104.0f - m, footerY - m, 104.0f + 2.0f * m, 36.0f + 2.0f * m });
        crossButton->setBounds ({ getWidth() - pad - 32.0f - m, 22.0f - m, 32.0f + 2.0f * m, 32.0f + 2.0f * m });
        setProperty ("pad", static_cast<double> (pad));
        setProperty ("pillRight", static_cast<double> (crossButton->getX() + m - 12.0f));
        for (auto& c : cards)
            c->setProperty ("previewHeight", static_cast<double> (layout.previewHeight));
        scrollTo (scroll);
    }

    //==========================================================================
    bool keyDown (const yup::KeyPress& key, const yup::Point<float>&) override
    {
        const int k = key.getKey();
        const auto mods = key.getModifiers();
        if (k == yup::KeyPress::escapeKey)
        {
            window.close();
            return true;
        }
        if (mods.isCommandDown() && (k == yup::KeyPress::textWKey || k == 'w' || k == 'W'))
        {
            window.close();
            return true;
        }
        if (k == yup::KeyPress::tabKey)
        {
            // grid (the last focused card) -> Return to PD -> Close -> grid
            const bool back = mods.isShiftDown();
            int next;
            if (focusIndex < numCards)
                next = back ? closeIndex : returnIndex;
            else if (focusIndex == returnIndex)
                next = back ? gridIndex : closeIndex;
            else
                next = back ? returnIndex : gridIndex;
            setFocusIndex (next);
            return true;
        }
        if (k == yup::KeyPress::enterKey || k == yup::KeyPress::kpEnterKey || k == yup::KeyPress::spaceKey)
        {
            activate (focusIndex);
            return true;
        }
        std::optional<gallery::Move> move;
        if (k == yup::KeyPress::leftKey) move = gallery::Move::left;
        else if (k == yup::KeyPress::rightKey) move = gallery::Move::right;
        else if (k == yup::KeyPress::upKey) move = gallery::Move::up;
        else if (k == yup::KeyPress::downKey) move = gallery::Move::down;
        else if (k == yup::KeyPress::homeKey) move = gallery::Move::home;
        else if (k == yup::KeyPress::endKey) move = gallery::Move::end;
        if (! move.has_value())
            return false;
        if (focusIndex >= numCards)
        {
            // On the footer: left and right step between its buttons, up goes back to the grid
            if (*move == gallery::Move::left || *move == gallery::Move::right)
                setFocusIndex (*move == gallery::Move::left ? returnIndex : closeIndex);
            else if (*move == gallery::Move::up)
                setFocusIndex (gridIndex);
            return true;
        }
        setFocusIndex (gallery::navigate (focusIndex, *move, layout.columns, numCards));
        return true;
    }

    void activate (int index)
    {
        if (index >= 0 && index < numCards)
            choose (biome::registry[static_cast<std::size_t> (index)].id);
        else if (index == returnIndex)
            choose (biome::Id::pd);
        else
            window.close();
    }

    void choose (biome::Id id)
    {
        if (callbacks.choose)
            callbacks.choose (id);  // the change callback calls refresh()
        else
            biome::setActive (id);
    }

    void setFocusIndex (int index)
    {
        focusIndex = index;
        if (index < numCards)
        {
            gridIndex = index;
            ensureVisible (index);
        }
        for (auto& c : cards)
            c->update();
        for (auto* b : { returnButton.get(), closeButton.get() })
            b->update();
    }

    //==========================================================================
    // The card area: clips and scrolls the cards; header and footer stay put
    class Area final : public yup::Component
    {
    public:
        explicit Area (Content& c) : owner (c) { setOpaque (false); }
        bool mouseWheel (const yup::MouseEvent&, const yup::MouseWheelData& wheel) override
        {
            owner.scrollTo (owner.scroll - wheel.getDeltaY() * 20.0f);
            return true;
        }

    private:
        Content& owner;
    };

    void scrollTo (float y)
    {
        const float maxScroll = std::max (0.0f, layout.contentHeight (numCards) - area.getHeight());
        scroll = std::clamp (y, 0.0f, maxScroll);
        const float m = gallery::focusMargin;
        for (int i = 0; i < numCards; ++i)
            cards[static_cast<std::size_t> (i)]->setBounds ({ layout.cardX (i) - m, layout.cardY (i) - scroll - m,
                                                             layout.cardWidth + 2.0f * m, layout.cardHeight + 2.0f * m });
        area.repaint();
    }

    void ensureVisible (int index)
    {
        const float top = layout.cardY (index) - gallery::focusMargin - 8.0f;
        const float bottom = layout.cardY (index) + layout.cardHeight + gallery::focusMargin + 8.0f;
        if (top < scroll)
            scrollTo (top);
        else if (bottom > scroll + area.getHeight())
            scrollTo (bottom - area.getHeight());
    }

    //==========================================================================
    // A card: YUI chrome, then its miniature in the preview well
    class Card final : public yup::Component
    {
    public:
        Card (Content& c, int i) : owner (c), index (i)
        {
            setOpaque (false);
            setWantsKeyboardFocus (false);
            const auto& d = biome::registry[static_cast<std::size_t> (i)];
            setProperty ("heading", yup::String (d.name));
            setProperty ("caption", yup::String (gallery::caption (d.id)));
        }

        void update()
        {
            const auto& d = biome::registry[static_cast<std::size_t> (index)];
            const bool active = biome::active() == d.id;
            const bool focused = owner.focusIndex == index;
            setProperty ("active", active);
            setProperty ("keyFocus", focused);
            setProperty ("pointed", pointed);
            // For assistive technology once YUP exposes it (PLAN_ACCESSIBILITY 9b–9e)
            setTitle (yup::String (d.name) + ", " + gallery::caption (d.id) + (active ? ", selected" : ""));
            repaint();
        }

        void paint (yup::Graphics& g) override
        {
            const auto well = yup::Rectangle<float> (6.0f, 6.0f, getWidth() - 12.0f, owner.layout.previewHeight);
            if (style != nullptr)
                style->paint (g, *yup::ApplicationTheme::getGlobalTheme(), *this);
            else
                paintNative (g, well);
            owner.paintMiniature (g, index, well);
        }

        void mouseEnter (const yup::MouseEvent&) override { pointed = true; update(); }
        void mouseExit (const yup::MouseEvent&) override { pointed = false; update(); }
        void mouseDown (const yup::MouseEvent&) override
        {
            owner.setFocusIndex (index);
            owner.takeKeyboardFocus();
            owner.activate (index);
        }
        bool mouseWheel (const yup::MouseEvent& e, const yup::MouseWheelData& wheel) override { return owner.area.mouseWheel (e, wheel); }

        yup::DrawingStyle::Ptr style;

    private:
        void paintNative (yup::Graphics& g, yup::Rectangle<float> well) const
        {
            const auto h = gallery::chromeFor (theme::mode());
            const bool hc = theme::mode() == theme::Mode::highContrast;
            const bool active = biome::active() == biome::registry[static_cast<std::size_t> (index)].id;
            const auto card = getLocalBounds().reduced (gallery::focusMargin);
            g.setFillColor (yup::Color (pointed && ! hc ? h.hover : h.surface));
            g.fillRoundedRect (card, 6.0f);
            g.setFillColor (yup::Color (h.paper));
            g.fillRect (well);
            const float body = well.getBottom();
            g.setFillColor (yup::Color (h.ink));
            text::fillLine (g, biome::registry[static_cast<std::size_t> (index)].name, uiFont().withHeight (15.0f),
                            { 16.0f, body + 8.0f, card.getWidth() - 48.0f, 20.0f }, yup::Justification::centerLeft);
            g.setFillColor (yup::Color (h.detail));
            text::fillLine (g, gallery::caption (biome::registry[static_cast<std::size_t> (index)].id), uiFont().withHeight (12.0f),
                            { 16.0f, body + 30.0f, card.getWidth() - 24.0f, 18.0f }, yup::Justification::centerLeft);
            g.setStrokeColor (yup::Color (active ? h.selection : h.edge));
            g.setStrokeWidth (active ? 2.0f : (hc ? 1.5f : 1.0f));
            g.strokeRoundedRect (card.reduced (active ? 1.0f : 0.5f), 6.0f);
            if (active)
            {
                const yup::Point<float> mark (card.getRight() - 18.0f, body + 18.0f);
                g.setFillColor (yup::Color (h.selection));
                g.fillEllipse (mark.getX() - 9.0f, mark.getY() - 9.0f, 18.0f, 18.0f);
                yup::Path tick;
                tick.moveTo (mark.getX() - 4.5f, mark.getY() + 0.5f);
                tick.lineTo (mark.getX() - 1.2f, mark.getY() + 3.8f);
                tick.lineTo (mark.getX() + 4.8f, mark.getY() - 3.2f);
                g.setStrokeColor (yup::Color (h.onSelection));
                g.setStrokeWidth (2.0f);
                g.strokePath (tick);
            }
            if (owner.focusIndex == index)
            {
                g.setStrokeColor (yup::Color (h.focus));
                g.setStrokeWidth (2.0f);
                g.strokeRoundedRect (getLocalBounds().reduced (1.0f), 9.0f);
            }
        }

        Content& owner;
        int index;
        bool pointed = false;
    };

    //==========================================================================
    class Button final : public yup::Component
    {
    public:
        Button (Content& c, int i, const char* text, bool isIcon) : owner (c), index (i), label (text), icon (isIcon)
        {
            setOpaque (false);
            setWantsKeyboardFocus (false);
            setTitle (label);
            setProperty ("label", label);
            setProperty ("icon", icon);
        }

        void update()
        {
            setProperty ("keyFocus", index >= 0 && owner.focusIndex == index);
            setProperty ("pointed", pointed);
            setProperty ("down", down);
            repaint();
        }

        void paint (yup::Graphics& g) override
        {
            if (style != nullptr)
            {
                style->paint (g, *yup::ApplicationTheme::getGlobalTheme(), *this);
                return;
            }
            const auto h = gallery::chromeFor (theme::mode());
            const auto box = getLocalBounds().reduced (gallery::focusMargin);
            g.setFillColor (yup::Color (pointed || down ? h.hover : h.paper));
            g.fillRoundedRect (box, 5.0f);
            g.setStrokeColor (yup::Color (h.edge));
            g.setStrokeWidth (1.0f);
            g.strokeRoundedRect (box.reduced (0.5f), 5.0f);
            g.setFillColor (yup::Color (h.ink));
            g.setStrokeColor (yup::Color (h.ink));
            if (icon)
            {
                const auto c = box.getCenter();
                g.setStrokeWidth (1.5f);
                g.strokeLine (c.getX() - 5.0f, c.getY() - 5.0f, c.getX() + 5.0f, c.getY() + 5.0f);
                g.strokeLine (c.getX() + 5.0f, c.getY() - 5.0f, c.getX() - 5.0f, c.getY() + 5.0f);
            }
            else
            {
                text::fillLine (g, label, uiFont().withHeight (13.0f), box, yup::Justification::center);
            }
            if (index >= 0 && owner.focusIndex == index)
            {
                g.setStrokeColor (yup::Color (h.focus));
                g.setStrokeWidth (2.0f);
                g.strokeRoundedRect (getLocalBounds().reduced (1.0f), 8.0f);
            }
        }

        void mouseEnter (const yup::MouseEvent&) override { pointed = true; update(); }
        void mouseExit (const yup::MouseEvent&) override { pointed = false; down = false; update(); }
        void mouseDown (const yup::MouseEvent&) override
        {
            down = true;
            if (index >= 0)
                owner.setFocusIndex (index);
            owner.takeKeyboardFocus();
            update();
        }
        void mouseUp (const yup::MouseEvent& e) override
        {
            const bool click = down && getLocalBounds().contains (e.getPosition());
            down = false;
            update();
            if (click)
                owner.activate (index < 0 ? closeIndex : index);
        }

        yup::DrawingStyle::Ptr style;

    private:
        Content& owner;
        int index;
        yup::String label;
        bool icon, pointed = false, down = false;
    };

    //==========================================================================
    // Miniatures: rendered once per (biome, effective theme, DWC, Reduce Motion, size, display
    // scale) into a texture, then drawn as it is
    struct Thumb
    {
        yup::GpuCanvas::Ptr canvas;
        yup::GpuTexture::Ptr texture;
        theme::Mode mode = theme::Mode::light;
        bool nonColor = false, reduceMotion = false;
        int pw = 0, ph = 0;
    };

    void paintMiniature (yup::Graphics& g, int index, yup::Rectangle<float> well)
    {
        if (well.getWidth() < 8.0f || well.getHeight() < 8.0f)
            return;
        const float scale = YuiStampCache::scaleOf (g);
        const int pw = static_cast<int> (std::ceil (well.getWidth() * scale)), ph = static_cast<int> (std::ceil (well.getHeight() * scale));
        auto& t = thumbs[static_cast<std::size_t> (index)];
        const auto mode = theme::mode();
        const bool dwc = theme::differentiateWithoutColor(), still = theme::reduceMotion();
        if (t.texture == nullptr || t.pw != pw || t.ph != ph || t.mode != mode || t.nonColor != dwc || t.reduceMotion != still)
        {
            t = {};
            const double t0 = yup::Time::getMillisecondCounterHiRes();
            const auto id = biome::registry[static_cast<std::size_t> (index)].id;
            if (pw <= 0 || ph <= 0 || pw > 8192 || ph > 8192)
                return;
            auto canvas = yup::GpuCanvas::create (g.getGraphicsContext(), pw, ph);
            if (canvas == nullptr)
                return;
            {
                // Private stamp caches: made with the renderer and gone with it below
                YuiStampCache::PrivateScope scope;
                preview.setSize ({ well.getWidth(), well.getHeight() });
                preview.setBiomeOverride (id);
                setDemoPatch (preview, id);
                fitDemo (preview, id, well.getWidth(), well.getHeight());
                auto& cg = canvas->beginDraw ({}, scale);
                preview.paint (cg);
                t.texture = canvas->asTexture();
                preview.setBiomeOverride (biome::Id::pd);
            }
            t.canvas = canvas;
            t.mode = mode;
            t.nonColor = dwc;
            t.reduceMotion = still;
            t.pw = pw;
            t.ph = ph;
            ++renders;
            renderMs += yup::Time::getMillisecondCounterHiRes() - t0;
        }
        if (t.texture != nullptr)
            g.drawTexture (t.texture, well);
    }

    bool usingYui() const noexcept { return panelStyle != nullptr; }

    BiomeGalleryWindow& window;
    Callbacks callbacks;
    Art art;
    yup::DrawingStyle::Ptr panelStyle;
    Area area { *this };
    std::array<std::unique_ptr<Card>, numCards> cards;
    std::unique_ptr<Button> returnButton, closeButton, crossButton;
    Canvas preview;  // noninteractive, never shown: draws the miniatures
    std::array<Thumb, numCards> thumbs;
    gallery::Layout layout = gallery::layoutFor (1040.0f);
    float scroll = 0.0f;
    int focusIndex = 0, gridIndex = 0;
    int renders = 0;
    double renderMs = 0.0;

private:
    void makeStyles()
    {
        panelStyle = art.make (*this, art.panel);
        if (panelStyle == nullptr)
            return;  // all native: never half YUI, half native
        for (auto& c : cards)
            c->style = art.make (*c, art.card);
        for (auto* b : { returnButton.get(), closeButton.get(), crossButton.get() })
            b->style = art.make (*b, art.button);
        bool all = true;
        for (auto& c : cards)
            all = all && c->style != nullptr;
        for (auto* b : { returnButton.get(), closeButton.get(), crossButton.get() })
            all = all && b->style != nullptr;
        if (! all)
        {
            panelStyle = nullptr;
            for (auto& c : cards)
                c->style = nullptr;
            for (auto* b : { returnButton.get(), closeButton.get(), crossButton.get() })
                b->style = nullptr;
        }
    }
};

//==============================================================================
BiomeGalleryWindow::BiomeGalleryWindow (Callbacks callbacks)
    : yup::DocumentWindow (yup::ComponentNative::Options().withResizableWindow (true), theme::colors.paper)
{
    setTitle ("Biomes");
    content = std::make_unique<Content> (*this, std::move (callbacks));
    addAndMakeVisible (*content);
}

BiomeGalleryWindow::~BiomeGalleryWindow() = default;

yup::Component& BiomeGalleryWindow::getContent() noexcept { return *content; }

yup::String BiomeGalleryWindow::describe() const { return content->describe(); }

void BiomeGalleryWindow::open (std::optional<yup::Size<int>> size)
{
    if (! isVisible())
    {
        if (! size.has_value())
        {
            int availW = 1280, availH = 800;
            for (const auto* screen : yup::Desktop::getInstance()->getScreens())
                if (screen != nullptr && screen->isPrimary)
                {
                    availW = screen->workArea.getWidth();
                    availH = screen->workArea.getHeight();
                }
            const auto [w, h] = gallery::windowSizeFor (availW, availH);
            size = yup::Size<int> (w, h);
        }
        centreWithContentSize (*this, *size);
    }
    content->refresh();
    setVisible (true);
    toFront (true);
    content->focusActive();
}

void BiomeGalleryWindow::refresh()
{
    if (isVisible())
        content->refresh();
}

void BiomeGalleryWindow::close()
{
    if (! isVisible())
        return;
    setVisible (false);
    content->releasePreviews();
    if (content->callbacks.closed)
        content->callbacks.closed();
}

void BiomeGalleryWindow::resized() { content->setBounds (getLocalBounds()); }

bool BiomeGalleryWindow::keyDown (const yup::KeyPress& key, const yup::Point<float>& position)
{
    return content->keyDown (key, position) || yup::DocumentWindow::keyDown (key, position);
}

} // namespace tubarig
