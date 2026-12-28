// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

// Step 7D (build/biome-evidence/step7d-critters/step7d-codex-critters-spec.md): one small background
// explorer per canvas for the glass and HUD biomes (Black Tide's moon jellyfish, Jellybean's guinea
// pig, Ion Kiln's inchworm, Mecha HUD's scout robot, Cyberdeck's ladybug, Callout's survey drone).
//
// The animal lives in ecology::updateCritter (pure, GUI-free); this layer feeds it the frame's clock
// and view and paints it natively, behind every cable and box: shadow, then effects (particles and
// scans), then the animal. No stamp, cable cache entry or timer of its own: a renderer keeps one
// layer, records the viewport in paintSurface and calls paint() first thing in paintCords.

#include "app/canvas/CanvasBiome.h"
#include "app/canvas/LivingEcology.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>

namespace tubarig
{
namespace living
{
struct Field;
}

/** Step 7E (build/biome-evidence/step7e-critters-interactive/step7e-codex-spec.md): what all nine
    animals share: the food they're given, the particle glyphs of their actions, and the numbers a
    painter needs about the action under way. */
namespace critterfx
{
/** Reused paths: one is cleared on each use, so steady frames allocate nothing. */
struct Scratch
{
    std::array<yup::Path, 6> paths;
    yup::Path& operator[] (std::size_t i)
    {
        auto& p = paths[std::min (i, paths.size() - 1)];
        p.clear();
        return p;
    }
};

/** A food's opaque sRGB colours (spec §2): body B, accent C, rim T, highlight H, shadow SH. */
struct FoodPalette
{
    std::uint32_t body, accent, rim, highlight, shadow;
};
FoodPalette foodPalette (ecology::CritterKind, bool dark) noexcept;

/** The action under way, as its painters read it. */
struct Act
{
    ecology::CritterAction type = ecology::CritterAction::roam;
    float run = 0.0f;                 // sprint: how much running articulation shows (0 .. 1)
    float q = 0.0f;                   // sprint: gait cycles x / P; eating: n (e - .12) / .72
    float e = 0.0f, We = 0.0f, J = 0.0f;  // eating: food.eaten, its W, the bite
    CordPoint food {};                // eating: the moving food centre (canvas units)
    float p = 0.0f, W = 0.0f, b = 0.0f, w = 0.0f;  // inspecting: through the hold, W, h (3p), s (2p)
    CordPoint T {}, U { 1.0f, 0.0f }, N { 0.0f, -1.0f }, L { 1.0f, 0.0f };

    bool sprinting() const noexcept { return type == ecology::CritterAction::sprintToFood; }
    bool eating() const noexcept { return type == ecology::CritterAction::eatFood; }
    bool box() const noexcept { return type == ecology::CritterAction::inspectBox; }
    bool cable() const noexcept { return type == ecology::CritterAction::inspectCable; }
    /** X (t, n) = T + t L + n N: a box inspection's edge frame. */
    CordPoint X (float t, float n) const noexcept { return { T.x + t * L.x + n * N.x, T.y + t * L.y + n * N.y }; }
};
Act actOf (const ecology::CritterState&, ecology::CritterKind, float motion) noexcept;

/** Y (t, n): t along the inspected cable from T, n off it on the animal's side (canvas units). */
CordPoint alongCable (const CordGeometry&, const ecology::CritterPose&, float t, float n) noexcept;

/** Every queued food: shadow, glow, drop bounce, meal stages. Nothing at t = 0 or in High Contrast.
    The zoom fade is the caller's (graphics opacity); not the animal's own fade. */
void paintFoods (const BiomeFrame&, const living::Field&, const ecology::CritterState&, ecology::CritterKind, bool dark, float motion, float glow, Scratch&);

/** The animal's particles, each glyph chosen by its action and kind (trail, bite burst, inspection
    marks, ripples). tone0 / tone1: the biome's effect pair or living sparks. */
void paintParticles (const BiomeFrame&, const living::Field&, const ecology::CritterState&, ecology::CritterKind, bool dark, std::uint32_t tone0,
                     std::uint32_t tone1, float glow, Scratch&);
} // namespace critterfx

class BiomeCritterLayer
{
public:
    explicit BiomeCritterLayer (ecology::CritterKind kindIn) noexcept : kind (kindIn) {}

    /** The visible canvas (screen px): record it in paintSurface, before any early return. */
    yup::Rectangle<float> viewport;

    /** Moves the explorer to the frame's time and paints it, clipped to the viewport, restoring the
        graphics state. Nothing in High Contrast, for an empty view or at zoom <= .55. */
    void paint (const BiomeFrame&, const CordGeometry&);

    ecology::CritterKind critterKind() const noexcept { return kind; }
    const ecology::CritterState& state() const noexcept { return st; }

    // Step 7E: what the renderers forward from CanvasBiome
    /** The animal as last painted (only while it shows: not in High Contrast, nor at zoom <= .55). */
    std::optional<CritterSnapshot> snapshot() const noexcept;
    /** Seeds the animal at the handed-over point and queues the food still out (already landed). */
    void placeAt (const CritterSnapshot&);
    /** Queues food at a canvas point. */
    bool dropFood (CordGeometry::Vec2 canvasPos, double timeSeconds);

    /** Shared by the living biomes (their own CritterState). */
    static std::optional<CritterSnapshot> snapshotOf (const ecology::CritterState&) noexcept;
    static void placeInto (ecology::CritterState&, const CritterSnapshot&);

    struct Palette
    {
        std::uint32_t body, secondary, contour, eye, glow, highlight, shadow, effect0, effect1;
    };
    /** The spec's colour table (opaque sRGB, Dark / Light). */
    static Palette paletteOf (ecology::CritterKind, bool dark) noexcept;

private:
    struct Ctx;

    yup::Path& scratch (std::size_t i);
    void paintShadow (const Ctx&);
    void paintEffects (const Ctx&);
    void paintOverlays (const Ctx&);
    void paintJellyfish (const Ctx&);
    void paintGuineaPig (const Ctx&);
    void paintInchworm (const Ctx&);
    void paintScoutRobot (const Ctx&);
    void paintCyberLadybug (const Ctx&);
    void paintSurveyDrone (const Ctx&);

    ecology::CritterKind kind;
    ecology::CritterState st;
    std::array<yup::Path, 14> paths;  // reused every frame
    critterfx::Scratch shared;        // the food and particle painters' paths
    float lastZoom = 0.0f;            // of the last paint() (the snapshot's eligibility)
    bool lastHighContrast = false;
};

} // namespace tubarig
