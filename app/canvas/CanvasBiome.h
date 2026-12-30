// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "app/canvas/CordGeometry.h"
#include "app/ui/Biome.h"
#include <array>
#include <memory>
#include <optional>
#include <span>

namespace tubarig
{
class Canvas;
struct CanvasBox;
struct CanvasCord;

// Canvas adapters for rebuild() and updateBoxes(). Keep original indices.
CordGeometry::Box geometryBox (const Canvas&, const CanvasBox&);
CordGeometry::Cord geometryCord (const CanvasCord&);

struct BoxMetrics
{
    float height = 20.0f, padX = 5.0f, labelDy = 0.0f;
    float border = 1.0f, bleed = 0.0f;
    float portInset = 4.5f;  // from the left and right edges to the first and last port's center
};

struct BoxTypography
{
    const char* family;
    const char* style;
    const char* alternateFamily;
    const char* alternateStyle;
    float height;
    bool monoFallback;
};

struct LabelRun
{
    yup::String text;
    float x = 0.0f, width = 0.0f;
};

struct BoxLayout
{
    BoxMetrics metrics;
    float width = 0.0f;
    LabelRun primary, type, variant;
};

// Borrowed for one paint only. Geometry is in canvas units. All paint bounds,
// feedback and port centers are in logical screen pixels.
struct BiomeFrame
{
    yup::Graphics& g;
    const biome::BiomeColors& colors;
    float zoom, displayScale;
    bool highContrast, nonColor, reduceMotion;
    yup::Point<float> offset {};
    bool visuals = false;
    /** The living biomes' clock: 0 .. 3600 s, sampled once per frame. 0 (the resting composition)
        with Reduce Motion, in High Contrast and in previews. */
    double timeSeconds = 0.0;

    yup::Point<float> project (CordGeometry::Vec2 p) const
    {
        return yup::Point<float> (p.x, p.y) * zoom + offset;
    }
};

struct CanvasViewport { yup::Rectangle<float> bounds; };

struct BoxPorts
{
    struct Port
    {
        yup::Point<float> center;
        bool connected, modulation;
    };
    std::span<const Port> inputs, outputs;
};

struct BoxPaintState
{
    const CanvasBox& box;
    yup::Rectangle<float> bounds;
    bool selected, marked, awaitingKey;
    const BoxPorts* ports = nullptr;  // so a biome may stamp face and terminals together
};

struct CordFeedback
{
    int selected = -1, traced = -1;
    std::span<const int> hoverCords {}, dropCords {};
    /** While hoverCords isn't empty: the screen rectangle of what is dragged over them (a box or a
        palette preview), so the drop marker can sit on the visible part nearest it. */
    std::optional<yup::Rectangle<float>> dropBox {};
};

struct KeyCapState
{
    const BoxPaintState& owner;
    yup::Rectangle<float> bounds;
    char key;
};

struct OverlayState
{
    struct Wire { yup::Point<float> from, to; };
    struct PortMark { yup::Point<float> center; bool isInput; };
    std::optional<Wire> wire;                  // a cord being dragged: port to pointer
    std::optional<PortMark> hoverPort, wireSource, wireTarget;
    bool validTarget = false;
    std::optional<Wire> tracedEnds;            // the selected or pointed cord's two ports
    std::optional<yup::Rectangle<float>> rubberBand, preview;
    const yup::String* previewLabel = nullptr;
    /** A routed biome's cord being dragged (canvas units, outlet to inlet), in place of `wire`'s
        straight line. Null without a router. */
    const CordRoute* wireRoute = nullptr;
};

/** Step 7E: where a biome's animal is and what food is still out, so a biome switch can hand
    them to the next biome's animal (canvas units). */
struct CritterSnapshot
{
    CordGeometry::Vec2 position {};
    float heading = 0.0f;
    std::array<CordGeometry::Vec2, 4> foods {};
    int foodCount = 0;
};

// Canvas owns ordering, text, flashes, hit tests, live extras and tooltips.
// Null renderer means PD. No geometry or stamp cache needed on that path.
class CanvasBiome
{
public:
    virtual ~CanvasBiome() = default;
    virtual CordRouteProvider* routeProvider() noexcept { return nullptr; }
    /** True when the picture changes with BiomeFrame::timeSeconds: the canvas then repaints about
        30 times a second while it shows and motion is allowed. */
    virtual bool isAnimated() const noexcept { return false; }
    virtual BoxMetrics boxMetrics() const noexcept { return {}; }
    virtual std::optional<BoxTypography> boxTypography() const noexcept { return std::nullopt; }
    virtual void paintSurface (const BiomeFrame&, const CanvasViewport&) const = 0;
    virtual void paintCords (const BiomeFrame&, const CordGeometry&, const CordFeedback&) const = 0;
    /** Once per ordinary (not High Contrast) frame, after every cord and before the first face: the
        soft floor shadows of all boxes (geometry in canvas units). Empty unless a biome floats. */
    virtual void paintBoxShadows (const BiomeFrame&, std::span<const CordGeometry::Box>) const {}
    virtual void paintBox (const BiomeFrame&, const BoxPaintState&) const = 0;
    virtual void paintPorts (const BiomeFrame&, const BoxPaintState&, const BoxPorts&) const = 0;
    virtual void paintKeyCap (const BiomeFrame&, const KeyCapState&) const = 0;
    virtual void paintOverlayFeedback (const BiomeFrame&, const OverlayState&) const = 0;
    /** One line for canvas-fps: stamp cache use, YUI state. */
    virtual yup::String describe() const { return {}; }
    /** Clears per-run counters (canvas-fps measures after a settle). */
    virtual void resetStats() {}

    // Step 7E: the animal, for biome-switch continuity, click-to-feed and the max-zoom follow
    /** Where the animal was last painted; nullopt without one, when it isn't out (hidden, High
        Contrast, zoom <= .55) or for a biome without animals. */
    virtual std::optional<CritterSnapshot> critterSnapshot() const noexcept { return std::nullopt; }
    /** Hands the animal (and the food still out) to this biome's animal before its first paint. */
    virtual void placeCritterAt (const CritterSnapshot&) {}
    /** Drops food at a canvas point at the biome clock's time; false when there is no animal. */
    virtual bool dropCritterFood (CordGeometry::Vec2 /*canvasPos*/, double /*timeSeconds*/) { return false; }
};

std::unique_ptr<CanvasBiome> createCanvasBiome (biome::Id id);
} // namespace tubarig
