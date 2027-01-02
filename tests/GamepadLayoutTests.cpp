// SPDX-License-Identifier: GPL-2.0-or-later
// The gamepad display's geometry, mappings and colours (app/ui/GamepadLayout.h, GamepadColors.h)
#include "app/ui/GamepadColors.h"
#include "app/ui/GamepadLayout.h"

#include <bit>
#include <cmath>
#include <limits>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

namespace tubarig::gamepadlayout
{

namespace
{
constexpr float epsilon = 0.01f;
constexpr float nan = std::numeric_limits<float>::quiet_NaN(), infinity = std::numeric_limits<float>::infinity();

constexpr float widths[] { 240, 280, 320, 340, 400, 680 };
constexpr float heights[] { 1, 40, 83, 84, 85, 90, 100, 107, 108, 120, 140, 143, 144, 145, 160, 167, 168, 169, 171, 179, 180, 181, 200,
                            218, 219, 220, 221, 250, 278, 300, 339, 340, 341, 379, 380, 381, 382, 400, 459, 460, 480, 490, 539, 540, 541,
                            600, 612, 720, 1000 };

struct Named
{
    std::string name;
    Rect rect;
};

/** Everything that must stay clear of everything else. */
std::vector<Named> controlsOf (const Layout& l)
{
    std::vector<Named> out {
        { "header", l.header }, { "LT", l.lt }, { "RT", l.rt }, { "LB", l.lb }, { "RB", l.rb },
        { "left stick", l.leftStick.ring }, { "right stick", l.rightStick.ring }, { "D-pad", l.dpad },
    };
    for (std::size_t i = 0; i < numFace; ++i)
        out.push_back ({ faceButtons[i].label, l.face[i] });
    for (std::size_t i = 0; i < numSystem; ++i)
        out.push_back ({ systemButtons[i].label, l.system[i] });
    for (std::size_t i = 0; i < numPaddles; ++i)
        out.push_back ({ paddleButtons[i].label, l.paddles[i].slot });
    return out;
}

bool overlap (Rect a, Rect b)
{
    return std::min (a.right(), b.right()) - std::max (a.x, b.x) > epsilon && std::min (a.bottom(), b.bottom()) - std::max (a.y, b.y) > epsilon;
}

bool inside (Rect inner, Rect outer)
{
    return inner.x >= outer.x - epsilon && inner.y >= outer.y - epsilon && inner.right() <= outer.right() + epsilon && inner.bottom() <= outer.bottom() + epsilon;
}

/** Every size of the matrix, and every height from 84 to 1000 at the column's own width. */
template <typename Check>
void forEverySize (Check&& check)
{
    for (const float w : widths)
        for (const float h : heights)
            check (w, h);
    for (int h = 84; h <= 1000; ++h)
        check (designWidth, static_cast<float> (h));
}

/** The sizes laid out like the controller (all but the short ones). */
template <typename Check>
void forEveryControllerSize (Check&& check)
{
    forEverySize ([&check] (float w, float h)
    {
        const auto l = makeLayout (w, h);
        if (l.mode == LayoutMode::shortView)
            return;
        SCOPED_TRACE (std::to_string (w) + " x " + std::to_string (h));
        check (l, w);
    });
}

ControllerState withButtons (std::initializer_list<GamepadButton> pressed)
{
    ControllerState s;
    s.connected = true;
    for (const auto b : pressed)
        s.buttons |= 1u << static_cast<unsigned> (b);
    return s;
}

void expectNear (Rect a, Rect b)
{
    EXPECT_NEAR (a.x, b.x, epsilon);
    EXPECT_NEAR (a.y, b.y, epsilon);
    EXPECT_NEAR (a.w, b.w, epsilon);
    EXPECT_NEAR (a.h, b.h, epsilon);
}
} // namespace

// ==== Geometry

TEST (GamepadLayout, AllControlBoundsAreFinite)
{
    forEverySize ([] (float w, float h)
    {
        for (const auto& c : controlsOf (makeLayout (w, h)))
        {
            SCOPED_TRACE (c.name + " at " + std::to_string (w) + " x " + std::to_string (h));
            EXPECT_TRUE (std::isfinite (c.rect.x) && std::isfinite (c.rect.y));
            EXPECT_GT (c.rect.w, 0.0f);
            EXPECT_GT (c.rect.h, 0.0f);
        }
    });
}

TEST (GamepadLayout, VisibleControlsStayInsideComponent)
{
    forEverySize ([] (float w, float h)
    {
        for (const auto& c : controlsOf (makeLayout (w, h)))
            EXPECT_TRUE (inside (c.rect, { 0.0f, 0.0f, w, h })) << c.name << " at " << w << " x " << h;
    });
}

TEST (GamepadLayout, IndependentControlsDoNotOverlap)
{
    forEverySize ([] (float w, float h)
    {
        const auto controls = controlsOf (makeLayout (w, h));
        for (std::size_t i = 0; i < controls.size(); ++i)
            for (std::size_t j = i + 1; j < controls.size(); ++j)
                EXPECT_FALSE (overlap (controls[i].rect, controls[j].rect)) << controls[i].name << " and " << controls[j].name << " at " << w << " x " << h;
    });
}

TEST (GamepadLayout, ShortModeIncludesEveryControl)
{
    for (const float h : { 84.0f, 85.0f, 127.0f, 128.0f, 129.0f, 144.0f, 167.0f })
    {
        const auto l = makeLayout (designWidth, h);
        EXPECT_EQ (l.mode, LayoutMode::shortView);
        for (const auto& c : controlsOf (l))
            EXPECT_GE (std::min (c.rect.w, c.rect.h), 4.0f) << c.name << " at " << h;
    }
    // The tightest: the sizes of the design
    const auto l = makeLayout (designWidth, 84.0f);
    expectNear (l.leftStick.ring, { 8.0f, 38.5833f, 44.0f, 44.0f });
    expectNear (l.rightStick.ring, { 234.0f, 38.5833f, 44.0f, 44.0f });
    expectNear (l.dpad, { 65.0f, 43.5833f, 34.0f, 34.0f });
    expectNear (l.rb, { 266.0f, 19.0f, 24.0f, 16.0f });
    expectNear (l.paddles[paddleP4].slot, { 124.0f, 60.5833f, 44.0f, 19.0f });
    expectNear (l.face[faceA], { 303.0f, 68.5833f, 14.0f, 14.0f });
}

TEST (GamepadLayout, ModesAndSizesFollowTheHeight)
{
    const auto at = [] (float h) { return makeLayout (designWidth, h); };
    EXPECT_EQ (at (85).mode, LayoutMode::shortView);
    EXPECT_EQ (at (167).mode, LayoutMode::shortView);
    EXPECT_EQ (at (168).mode, LayoutMode::compact);
    EXPECT_EQ (at (171).mode, LayoutMode::compact);
    EXPECT_EQ (at (180).mode, LayoutMode::compact);
    EXPECT_EQ (at (219).mode, LayoutMode::compact);
    EXPECT_EQ (at (220).mode, LayoutMode::ergonomic);
    EXPECT_EQ (at (459).mode, LayoutMode::ergonomic);
    EXPECT_EQ (at (460).mode, LayoutMode::spacious);

    EXPECT_NEAR (at (168).leftStick.ring.w, 44.0f, epsilon);
    EXPECT_NEAR (at (220).leftStick.ring.w, 56.0f, epsilon);
    for (const float h : { 352.0f, 460.0f, 1000.0f })  // tall windows give room, not bigger controls
    {
        EXPECT_NEAR (at (h).leftStick.ring.w, 94.0f, epsilon);
        EXPECT_NEAR (at (h).rightStick.ring.w, 92.0f, epsilon);
        EXPECT_NEAR (at (h).face[faceA].w, 28.0f, epsilon);
    }
    EXPECT_NEAR (at (1000).lt.y - at (1000).header.bottom(), 6.0f, epsilon);
    EXPECT_NEAR (at (1000).paddles[paddleP1].slot.y, 287.0f, epsilon);

    // Wider than the column: the same size, in the middle
    EXPECT_NEAR (makeLayout (680, 400).leftStick.ring.w, 94.0f, epsilon);
    EXPECT_NEAR (makeLayout (680, 400).leftStick.ring.x, 9.0f + 170.0f, epsilon);
}

TEST (GamepadLayout, FaceDiamondPreservesXboxOrientation)
{
    forEverySize ([] (float w, float h)
    {
        const auto l = makeLayout (w, h);
        const auto y = l.face[faceY].center(), x = l.face[faceX].center(), b = l.face[faceB].center(), a = l.face[faceA].center();
        EXPECT_LT (y.y, x.y);
        EXPECT_GT (a.y, x.y);
        EXPECT_LT (x.x, y.x);
        EXPECT_GT (b.x, y.x);
        EXPECT_NEAR (y.x, a.x, epsilon);
        EXPECT_NEAR (x.y, b.y, epsilon);
    });
}

TEST (GamepadLayout, PaddleLabelsStayInsideTheirSlots)
{
    forEverySize ([] (float w, float h)
    {
        for (const auto& p : makeLayout (w, h).paddles)
        {
            EXPECT_TRUE (inside (p.label, p.slot)) << w << " x " << h;
            EXPECT_TRUE (inside (p.icon, p.slot)) << w << " x " << h;
            EXPECT_FALSE (overlap (p.label, p.icon)) << w << " x " << h;
        }
    });
}

TEST (GamepadLayout, PaddlesSitOnTheirOwnSide)
{
    forEverySize ([] (float w, float h)
    {
        const auto l = makeLayout (w, h);
        for (const auto left : { paddleP2, paddleP4 })
            for (const auto right : { paddleP1, paddleP3 })
                EXPECT_LT (l.paddles[left].slot.center().x, l.paddles[right].slot.center().x);
    });
}

// The front, from 168 px up: where things are on an Xbox controller

TEST (GamepadLayout, ShouldersClearUpperFace)
{
    forEveryControllerSize ([] (const Layout& l, float)
    {
        for (const auto& r : { l.lt, l.lb })
            EXPECT_LT (r.bottom(), l.leftStick.ring.y);
        for (const auto& r : { l.rt, l.rb })
            EXPECT_LT (r.bottom(), l.face[faceY].y);
    });
}

TEST (GamepadLayout, SystemClusterMatchesXbox)
{
    forEveryControllerSize ([] (const Layout& l, float w)
    {
        const auto guide = l.system[systemGuide].center(), view = l.system[systemView].center(),
                   menu = l.system[systemMenu].center(), share = l.system[systemShare].center();
        EXPECT_NEAR (guide.x, w * 0.5f, epsilon);
        EXPECT_NEAR (share.x, w * 0.5f, epsilon);
        EXPECT_NEAR (view.x + menu.x, w, epsilon);
        EXPECT_LT (view.x, menu.x);
        EXPECT_NEAR (view.y, menu.y, epsilon);
        EXPECT_LT (guide.y, view.y);
        EXPECT_GT (share.y, view.y);
    });
}

TEST (GamepadLayout, UpperFaceTierIsMirrored)
{
    forEveryControllerSize ([] (const Layout& l, float w)
    {
        const auto stick = l.leftStick.ring.center();
        EXPECT_NEAR (stick.y, l.face[faceX].center().y, epsilon);
        EXPECT_NEAR (stick.y, l.face[faceB].center().y, epsilon);
        EXPECT_NEAR (stick.x + l.face[faceY].center().x, w, epsilon);
    });
}

TEST (GamepadLayout, DpadIsEquidistantBetweenSticks)
{
    forEverySize ([] (float w, float h)
    {
        const auto l = makeLayout (w, h);
        const float designHeight = h / l.scale;
        const auto left = l.leftStick.ring.center(), pad = l.dpad.center(), right = l.rightStick.ring.center();
        EXPECT_NEAR (pad.y, right.y, epsilon) << w << " x " << h;
        EXPECT_LT (left.x, pad.x) << w << " x " << h;
        EXPECT_LT (pad.x, right.x) << w << " x " << h;
        EXPECT_LT (right.x, l.face[faceA].center().x) << w << " x " << h;

        const float distLeft = std::hypot (pad.x - left.x, pad.y - left.y);
        const float distRight = std::hypot (right.x - pad.x, right.y - pad.y);
        if (l.mode != LayoutMode::shortView || designHeight >= 128.0f)
            EXPECT_NEAR (distLeft, distRight, epsilon) << w << " x " << h;
    });
}

TEST (GamepadLayout, LowerTierSitsBelowUpperTier)
{
    forEveryControllerSize ([] (const Layout& l, float)
    {
        EXPECT_GT (l.dpad.center().y, l.leftStick.ring.center().y);
        EXPECT_GT (l.rightStick.ring.center().y, l.face[faceX].center().y);
    });
}

// The back, at every size

TEST (GamepadLayout, PaddlesFormMirroredPairs)
{
    forEverySize ([] (float w, float h)
    {
        SCOPED_TRACE (std::to_string (w) + " x " + std::to_string (h));
        const auto l = makeLayout (w, h);
        const std::pair<PaddleIndex, PaddleIndex> rows[] { { paddleP2, paddleP1 }, { paddleP4, paddleP3 } };
        for (const auto& [left, right] : rows)
        {
            const auto &a = l.paddles[left], &b = l.paddles[right];
            EXPECT_NEAR (a.slot.y, b.slot.y, epsilon);
            EXPECT_NEAR (a.slot.center().x + b.slot.center().x, w, epsilon);
            EXPECT_NEAR (a.icon.center().x + b.icon.center().x, w, epsilon);
            EXPECT_NEAR (a.icon.center().y, b.icon.center().y, epsilon);
        }
        EXPECT_LT (l.paddles[paddleP2].slot.bottom(), l.paddles[paddleP4].slot.y);
        EXPECT_LT (l.paddles[paddleP1].slot.bottom(), l.paddles[paddleP3].slot.y);
    });
}

TEST (GamepadLayout, PaddleLabelsAreOutboard)
{
    forEverySize ([] (float w, float h)
    {
        const auto l = makeLayout (w, h);
        for (const auto i : { paddleP2, paddleP4 })
            EXPECT_LT (l.paddles[i].label.right(), l.paddles[i].icon.x) << w << " x " << h;
        for (const auto i : { paddleP1, paddleP3 })
            EXPECT_LT (l.paddles[i].icon.right(), l.paddles[i].label.x) << w << " x " << h;
    });
}

TEST (GamepadLayout, PaddleStemsMeetAtCenter)
{
    forEverySize ([] (float w, float h)
    {
        const auto l = makeLayout (w, h);
        for (const auto i : { paddleP2, paddleP4 })
            EXPECT_NEAR (l.paddles[i].icon.right(), w * 0.5f - 2.0f * l.scale, epsilon) << w << " x " << h;
        for (const auto i : { paddleP1, paddleP3 })
            EXPECT_NEAR (l.paddles[i].icon.x, w * 0.5f + 2.0f * l.scale, epsilon) << w << " x " << h;
    });
}

TEST (GamepadLayout, PaddleArtworkPreservesProportions)
{
    forEverySize ([] (float w, float h)
    {
        const auto l = makeLayout (w, h);
        for (const auto i : { paddleP1, paddleP2 })
            EXPECT_NEAR (l.paddles[i].icon.h, l.paddles[i].icon.w * 40.0f / 96.0f, epsilon) << w << " x " << h;
        for (const auto i : { paddleP3, paddleP4 })
            EXPECT_NEAR (l.paddles[i].icon.h, l.paddles[i].icon.w * 72.0f / 96.0f, epsilon) << w << " x " << h;
        for (const auto& p : l.paddles)
            EXPECT_NEAR (p.icon.w, l.paddles[paddleP1].icon.w, epsilon) << w << " x " << h;
    });
}

TEST (GamepadLayout, PaddlesOccupyBottomSectionWhenPossible)
{
    forEverySize ([] (float w, float h)
    {
        const auto l = makeLayout (w, h);
        if (h / l.scale < 128.0f)
            return;
        const float faceBottom = std::max ({ l.leftStick.ring.bottom(), l.rightStick.ring.bottom(), l.dpad.bottom(), l.face[faceA].bottom() });
        for (const auto i : { paddleP1, paddleP2 })
            EXPECT_GT (l.paddles[i].slot.y, faceBottom) << w << " x " << h;
    });
}

TEST (GamepadLayout, OpticalIconPlacementPreservesAspectRatio)
{
    const Rect target { 10.0f, 20.0f, 38.0f, 30.0f };
    for (const auto source : { squareArt, triggerArt, wideArt, upperPaddleArt, lowerPaddleArt })
    {
        const auto visible = visiblePlacement (source, target), image = imagePlacement (source, target);
        EXPECT_NEAR (visible.w / visible.h, source.w / source.h, 0.001f);
        EXPECT_TRUE (inside (visible, target));
        EXPECT_TRUE (std::abs (visible.w - target.w) < epsilon || std::abs (visible.h - target.h) < epsilon);
        EXPECT_NEAR (visible.center().x, target.center().x, epsilon);
        EXPECT_NEAR (visible.center().y, target.center().y, epsilon);
        // The image's visible pixels land on the visible rectangle
        const float scale = image.w / artSize;
        EXPECT_NEAR (image.h, image.w, epsilon);
        expectNear ({ image.x + source.x * scale, image.y + source.y * scale, source.w * scale, source.h * scale }, visible);
    }
    EXPECT_TRUE (imagePlacement (squareArt, {}).isEmpty());
}

TEST (GamepadLayout, ExtremeSizesDoNotProduceNegativeGeometry)
{
    for (const float w : { -10.0f, 0.0f, 1.0f, 340.0f, 10000.0f, nan, infinity })
        for (const float h : { -10.0f, 0.0f, 1.0f, 84.0f, 10000.0f, nan, infinity })
        {
            const auto l = makeLayout (w, h);
            if (! (w > 0.0f && h > 0.0f && std::isfinite (w) && std::isfinite (h)))
                EXPECT_EQ (l.scale, 0.0f);
            for (const auto& c : controlsOf (l))
            {
                EXPECT_GE (c.rect.w, 0.0f);
                EXPECT_GE (c.rect.h, 0.0f);
            }
        }
}

// ==== Sticks

TEST (GamepadLayout, NeutralStickIsCentered)
{
    const auto stick = makeLayout (designWidth, 400).leftStick;
    const auto p = stickPosition (stick, 0.0f, 0.0f);
    EXPECT_FLOAT_EQ (p.x, stick.ring.center().x);
    EXPECT_FLOAT_EQ (p.y, stick.ring.center().y);
}

TEST (GamepadLayout, PositiveYMovesUp)
{
    const auto stick = makeLayout (designWidth, 400).leftStick;
    EXPECT_LT (stickPosition (stick, 0.0f, 0.5f).y, stick.ring.center().y);
    EXPECT_FLOAT_EQ (stickPosition (stick, 0.0f, 0.5f).x, stick.ring.center().x);
}

TEST (GamepadLayout, PositiveXMovesRight)
{
    const auto stick = makeLayout (designWidth, 400).rightStick;
    EXPECT_GT (stickPosition (stick, 0.5f, 0.0f).x, stick.ring.center().x);
    EXPECT_FLOAT_EQ (stickPosition (stick, 0.5f, 0.0f).y, stick.ring.center().y);
}

TEST (GamepadLayout, CardinalExtremesStayInsideRing)
{
    const Point inputs[] { { 0, 0 }, { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 }, { 1, 1 }, { 1, -1 }, { -1, 1 }, { -1, -1 },
                           { 0.4f, 0.3f }, { -0.48f, 0.62f }, { 0.70f, -0.26f }, { 2, -3 }, { nan, 0 }, { 0, infinity } };
    forEverySize ([&] (float w, float h)
    {
        const auto l = makeLayout (w, h);
        for (const auto& stick : { l.leftStick, l.rightStick })
            for (const auto in : inputs)
            {
                const auto p = stickPosition (stick, in.x, in.y), c = stick.ring.center();
                EXPECT_LE (std::hypot (p.x - c.x, p.y - c.y) + stick.capDiameter * 0.5f,
                           stick.ring.w * 0.5f - stick.strokeWidth - stick.clearance + epsilon)
                    << in.x << ", " << in.y << " at " << w << " x " << h;
            }
    });
}

TEST (GamepadLayout, DiagonalsClampRadially)
{
    const auto stick = makeLayout (designWidth, 400).leftStick;
    const auto c = stick.ring.center();
    const float reach = stickPosition (stick, 1.0f, 0.0f).x - c.x;
    EXPECT_GT (reach, 10.0f);
    for (const float sx : { 1.0f, -1.0f })
        for (const float sy : { 1.0f, -1.0f })
        {
            const auto p = stickPosition (stick, sx, sy);
            EXPECT_NEAR ((p.x - c.x) * sx, (c.y - p.y) * sy, epsilon);
            EXPECT_NEAR ((p.x - c.x) * sx, reach / std::sqrt (2.0f), epsilon);
        }
    // Inside the circle nothing is changed
    EXPECT_NEAR (stickPosition (stick, 0.4f, 0.3f).x - c.x, reach * 0.4f, epsilon);
}

TEST (GamepadLayout, ClickDoesNotChangeCapPosition)
{
    auto state = makeDemo ("active")->state;
    const auto before = state;
    const auto stick = makeLayout (designWidth, 400).leftStick;
    const auto cap = [&] { return stickCap (stick, state.axis (GamepadAxis::leftX), state.axis (GamepadAxis::leftY)); };
    const auto clicked = cap();
    EXPECT_EQ (state.axes, before.axes);  // showing it leaves the input alone
    EXPECT_EQ (state.buttons, before.buttons);
    state.buttons &= ~(1u << static_cast<unsigned> (GamepadButton::leftStick));
    expectNear (cap(), clicked);
}

TEST (GamepadLayout, NonFiniteStickValuesAreSafe)
{
    const auto stick = makeLayout (designWidth, 400).leftStick;
    for (const float bad : { nan, infinity, -infinity })
    {
        const auto p = stickPosition (stick, bad, bad);
        EXPECT_FLOAT_EQ (p.x, stick.ring.center().x);
        EXPECT_FLOAT_EQ (p.y, stick.ring.center().y);
        EXPECT_EQ (stickValue (bad), 0.0f);
    }
}

// ==== Triggers

TEST (GamepadLayout, TriggerValuesAreClamped)
{
    EXPECT_EQ (triggerValue (-1.0f), 0.0f);
    EXPECT_EQ (triggerValue (2.0f), 1.0f);
    EXPECT_EQ (triggerValue (0.35f), 0.35f);
    EXPECT_EQ (triggerValue (nan), 0.0f);
    EXPECT_EQ (triggerValue (infinity), 0.0f);
}

TEST (GamepadLayout, TriggerFillMatchesContinuousValue)
{
    const Rect picture { 8.0f, 32.0f, 38.0f, 34.83f };
    for (const float raw : { -1.0f, 0.0f, 0.01f, 0.25f, 0.35f, 0.5f, 0.78f, 0.99f, 1.0f, 2.0f, nan, infinity })
    {
        const float value = triggerValue (raw);
        const auto art = triggerArtFill (picture, raw);
        EXPECT_NEAR (art.h, picture.h * value, epsilon);
        EXPECT_NEAR (art.bottom(), picture.bottom(), epsilon);  // it rises from the bottom
    }
}

TEST (GamepadLayout, TriggerFillNeverExceedsInterior)
{
    forEverySize ([] (float w, float h)
    {
        const auto l = makeLayout (w, h);
        for (const auto& t : { l.lt, l.rt })
        {
            const auto picture = visiblePlacement (triggerArt, t);
            EXPECT_TRUE (inside (picture, t));
            for (const float raw : { 0.0f, 0.5f, 1.0f, 2.0f, infinity })
                EXPECT_TRUE (inside (triggerArtFill (picture, raw), picture));
        }
    });
}

TEST (GamepadLayout, TriggerEndpointsAreExact)
{
    const Rect r { 10.0f, 20.0f, 46.0f, 34.0f };
    EXPECT_EQ (triggerArtFill (r, 0.0f).h, 0.0f);
    EXPECT_EQ (triggerArtFill (r, 1.0f).h, r.h);
    EXPECT_EQ (triggerArtFill (r, 1.0f).y, r.y);
}

// ==== D-pad

TEST (GamepadLayout, DpadDirectionMasksMatchAllNineStates)
{
    const unsigned expected[] { 0, 1, 3, 2, 6, 4, 12, 8, 9 };
    for (int direction = 0; direction < 9; ++direction)
        EXPECT_EQ (dpadMask (direction), expected[direction]) << direction;
    for (const int invalid : { -1, 9, 100 })
        EXPECT_EQ (dpadMask (invalid), 0u);
}

TEST (GamepadLayout, DiagonalsHaveExactlyTwoAdjacentArms)
{
    for (const int direction : { 2, 4, 6, 8 })
    {
        const auto mask = dpadMask (direction);
        EXPECT_EQ (std::popcount (mask), 2);
        EXPECT_NE (mask, dpadArmUp | dpadArmDown);
        EXPECT_NE (mask, dpadArmLeft | dpadArmRight);
    }
}

TEST (GamepadLayout, OpposingButtonsCancelThroughControllerState)
{
    using B = GamepadButton;
    for (unsigned pressed = 0; pressed < 16; ++pressed)
    {
        ControllerState s;
        const B buttons[] { B::dpadUp, B::dpadRight, B::dpadDown, B::dpadLeft };  // in the mask's order
        for (unsigned i = 0; i < 4; ++i)
            if ((pressed >> i) & 1u)
                s.buttons |= 1u << static_cast<unsigned> (buttons[i]);

        auto expected = pressed;
        if ((pressed & (dpadArmUp | dpadArmDown)) == (dpadArmUp | dpadArmDown))
            expected &= ~(dpadArmUp | dpadArmDown);
        if ((pressed & (dpadArmLeft | dpadArmRight)) == (dpadArmLeft | dpadArmRight))
            expected &= ~(dpadArmLeft | dpadArmRight);
        EXPECT_EQ (dpadMask (s.dpadDirection()), expected) << "switches " << pressed;
    }
    EXPECT_EQ (dpadMask (withButtons ({ B::dpadUp, B::dpadRight }).dpadDirection()), 3u);
    EXPECT_EQ (dpadMask (withButtons ({ B::dpadUp, B::dpadDown }).dpadDirection()), 0u);
}

TEST (GamepadLayout, DpadArmClipsDoNotOverlap)
{
    forEverySize ([] (float w, float h)
    {
        const auto l = makeLayout (w, h);
        for (std::size_t i = 0; i < 4; ++i)
        {
            EXPECT_TRUE (inside (l.dpadArms[i], l.dpad));
            for (std::size_t j = i + 1; j < 4; ++j)
                EXPECT_FALSE (overlap (l.dpadArms[i], l.dpadArms[j]));
        }
    });
    const auto l = makeLayout (designWidth, 400);
    const auto c = l.dpad.center();
    EXPECT_LT (l.dpadArms[0].center().y, c.y);  // up, right, down, left
    EXPECT_GT (l.dpadArms[1].center().x, c.x);
    EXPECT_GT (l.dpadArms[2].center().y, c.y);
    EXPECT_LT (l.dpadArms[3].center().x, c.x);
}

// ==== Which button is which

TEST (GamepadLayout, FaceMappingMatchesXbox)
{
    EXPECT_EQ (faceButtons[faceY].button, GamepadButton::north);
    EXPECT_EQ (faceButtons[faceX].button, GamepadButton::west);
    EXPECT_EQ (faceButtons[faceB].button, GamepadButton::east);
    EXPECT_EQ (faceButtons[faceA].button, GamepadButton::south);
    EXPECT_STREQ (faceButtons[faceY].label, "Y");
    EXPECT_STREQ (faceButtons[faceX].label, "X");
    EXPECT_STREQ (faceButtons[faceB].label, "B");
    EXPECT_STREQ (faceButtons[faceA].label, "A");
}

TEST (GamepadLayout, SystemMappingIncludesShareAndGuide)
{
    EXPECT_EQ (systemButtons[systemView].button, GamepadButton::back);
    EXPECT_EQ (systemButtons[systemGuide].button, GamepadButton::guide);
    EXPECT_EQ (systemButtons[systemMenu].button, GamepadButton::start);
    EXPECT_EQ (systemButtons[systemShare].button, GamepadButton::misc1);
}

TEST (GamepadLayout, PaddleMappingMatchesBindings)
{
    EXPECT_EQ (paddleButtons[paddleP1].button, GamepadButton::rightPaddle1);
    EXPECT_EQ (paddleButtons[paddleP2].button, GamepadButton::leftPaddle1);
    EXPECT_EQ (paddleButtons[paddleP3].button, GamepadButton::rightPaddle2);
    EXPECT_EQ (paddleButtons[paddleP4].button, GamepadButton::leftPaddle2);
    EXPECT_STREQ (paddleButtons[paddleP1].label, "P1");
    EXPECT_STREQ (paddleButtons[paddleP2].label, "P2");
    EXPECT_STREQ (paddleButtons[paddleP3].label, "P3");
    EXPECT_STREQ (paddleButtons[paddleP4].label, "P4");
}

namespace
{
/** Every button the display shows, once per place it shows it. */
std::vector<GamepadButton> displayedButtons()
{
    using B = GamepadButton;
    std::vector<B> all { B::leftShoulder, B::rightShoulder, B::leftStick, B::rightStick, B::dpadUp, B::dpadDown, B::dpadLeft, B::dpadRight };
    for (const auto& m : faceButtons)
        all.push_back (m.button);
    for (const auto& m : systemButtons)
        all.push_back (m.button);
    for (const auto& m : paddleButtons)
        all.push_back (m.button);
    return all;
}
} // namespace

TEST (GamepadLayout, EveryDisplayedButtonHasOnePhysicalRepresentation)
{
    const auto all = displayedButtons();
    const std::set<GamepadButton> unique (all.begin(), all.end());
    EXPECT_EQ (all.size(), 20u);
    EXPECT_EQ (unique.size(), all.size());
    for (int i = 0; i <= static_cast<int> (GamepadButton::leftPaddle2); ++i)
        EXPECT_TRUE (unique.contains (static_cast<GamepadButton> (i))) << i;
}

// ==== The right column

namespace
{
constexpr float contentHeights[] { 400, 500, 600, 700, 760, 800, 900, 1080 };
constexpr float monitorHeights[] { 0, 108, 212, 316, 420 };
constexpr float aroundColumn = 40.0f + 230.0f, bellPreferred = 358.0f;  // toolbar and gain strip; 340 and the caption
} // namespace

TEST (GamepadLayout, VisualsAllocationPreservesControllerMinimum)
{
    for (const float content : contentHeights)
        for (const float preferred : monitorHeights)
        {
            const float available = content - aroundColumn;
            const float bell = bellHeight (available, preferred, bellPreferred);
            const float monitor = monitorHeight (available - bell, preferred);
            EXPECT_GE (available - bell - monitor, gamepadMinimum) << content << ", " << preferred;
            EXPECT_GE (bell, bellMinimum);
            EXPECT_LE (bell + monitor + gamepadMinimum, available + epsilon);
            EXPECT_GE (monitor, std::min (preferred, monitorMinimum));
        }

    // The lowest window: each at its least
    EXPECT_EQ (bellHeight (130.0f, 108.0f, bellPreferred), 26.0f);
    EXPECT_EQ (monitorHeight (104.0f, 108.0f), 20.0f);
}

TEST (GamepadLayout, MidiMonitorRemainsAtMostHalf)
{
    for (float remaining = 0.0f; remaining <= 1100.0f; remaining += 1.0f)
        for (const float preferred : monitorHeights)
        {
            const float h = monitorHeight (remaining, preferred);
            EXPECT_LE (h, std::round (remaining * 0.5f));
            EXPECT_LE (h, preferred);
            EXPECT_GE (h, 0.0f);
        }
}

TEST (GamepadLayout, SpaciousAllocationPreservesOriginalSizing)
{
    // From the default window up, what it was before the gamepad had a minimum
    for (const float content : { 760.0f, 800.0f, 900.0f, 1080.0f })
        for (const float preferred : monitorHeights)
        {
            const float available = content - aroundColumn;
            const float bell = bellHeight (available, preferred, bellPreferred);
            EXPECT_EQ (bell, std::min (bellPreferred, std::round (available * 0.65f)));
            const float remaining = available - bell;
            EXPECT_NEAR (monitorHeight (remaining, preferred), std::min (preferred, std::round (remaining * 0.5f)), 1.0f);
        }
}

TEST (GamepadLayout, SmallWindowAllocationCannotGoNegative)
{
    for (const float available : { -200.0f, 0.0f, 1.0f, 50.0f, 84.0f, 100.0f, 104.0f, 129.0f })
        for (const float preferred : monitorHeights)
        {
            const float bell = bellHeight (available, preferred, bellPreferred);
            const float monitor = monitorHeight (available - bell, preferred);
            EXPECT_GE (bell, 0.0f);
            EXPECT_GE (monitor, 0.0f);
            EXPECT_LE (bell + monitor, std::max (0.0f, available));
        }
}

// ==== Colours

namespace
{
constexpr theme::Mode modes[] { theme::Mode::light, theme::Mode::dark, theme::Mode::highContrast };
} // namespace

TEST (GamepadColors, EssentialArtworkMeetsContrast)
{
    EXPECT_EQ (biome::descriptors().size(), 15u);
    for (const auto& d : biome::descriptors())
        for (const auto mode : modes)
        {
            const auto p = biome::panelPalette (d.id, mode);
            EXPECT_GE (theme::contrastRatio (p.ink, p.surface), 7.0) << d.key << " " << theme::modeToString (mode);
        }
}

TEST (GamepadColors, FaceLettersMeetContrastForEveryBiome)
{
    for (const auto& d : biome::descriptors())
        for (const auto mode : modes)
            for (const bool monochrome : { false, true })
                for (const auto original : gamepadcolors::faceOriginals)
                {
                    const auto p = biome::panelPalette (d.id, mode);
                    const auto style = gamepadcolors::faceStyle (original, p.surface, p.ink, monochrome);
                    EXPECT_GE (theme::contrastRatio (style.originalArtwork ? original : style.tintArgb, p.surface), 4.5)
                        << d.key << " " << theme::modeToString (mode) << " " << std::hex << original;
                    if (style.originalArtwork)
                        EXPECT_EQ (style.tintArgb, 0xffffffffu);
                    EXPECT_EQ (style.tintArgb >> 24, 0xffu);
                }
}

TEST (GamepadColors, HighContrastUsesMonochrome)
{
    for (const auto& d : biome::descriptors())
        for (const auto original : gamepadcolors::faceOriginals)
        {
            const auto p = biome::panelPalette (d.id, theme::Mode::highContrast);
            const auto style = gamepadcolors::faceStyle (original, p.surface, p.ink, true);
            EXPECT_FALSE (style.originalArtwork);
            EXPECT_EQ (style.tintArgb, 0xffffffffu);
        }
}

TEST (GamepadColors, DifferentiateWithoutColorUsesMonochrome)
{
    for (const auto mode : { theme::Mode::light, theme::Mode::dark })
        for (const auto original : gamepadcolors::faceOriginals)
        {
            const auto& p = theme::paletteFor (mode);
            const auto style = gamepadcolors::faceStyle (original, p.surface, p.ink, true);
            EXPECT_FALSE (style.originalArtwork);
            EXPECT_EQ (style.tintArgb, p.ink);
        }
}

TEST (GamepadColors, OriginalColorRetainedWhenSufficient)
{
    const auto style = [] (FaceIndex i, const theme::PaletteHex& p) { return gamepadcolors::faceStyle (gamepadcolors::faceOriginals[i], p.surface, p.ink, false); };
    for (const auto i : { faceY, faceX, faceA })
        EXPECT_TRUE (style (i, theme::darkPalette).originalArtwork);
    EXPECT_FALSE (style (faceB, theme::darkPalette).originalArtwork);  // 4.38:1: a little lighter
    for (const auto i : { faceY, faceX, faceB, faceA })
    {
        const auto s = style (i, theme::lightPalette);
        EXPECT_FALSE (s.originalArtwork);
        EXPECT_NE (s.tintArgb, theme::lightPalette.ink);  // darker, but still its own colour
    }
}

// ==== --gamepad-demo

TEST (GamepadDemo, IdleIsConnectedAndNeutral)
{
    const auto demo = makeDemo ("idle");
    ASSERT_TRUE (demo.has_value());
    EXPECT_TRUE (demo->state.connected);
    EXPECT_FALSE (demo->replay);
    EXPECT_EQ (demo->state.buttons, 0u);
    for (const float axis : demo->state.axes)
        EXPECT_EQ (axis, 0.0f);
    EXPECT_STREQ (headerText (demo->replay, demo->state.connected, demo->name), "Xbox Elite Wireless Controller");
}

TEST (GamepadDemo, ActiveExercisesFirstControlSet)
{
    using B = GamepadButton;
    const auto demo = makeDemo ("active");
    ASSERT_TRUE (demo.has_value());
    const std::array<float, 6> axes { -0.48f, 0.62f, 0.70f, -0.26f, 0.35f, 0.78f };
    EXPECT_EQ (demo->state.axes, axes);
    EXPECT_EQ (demo->state.buttons, withButtons ({ B::leftShoulder, B::leftStick, B::dpadUp, B::dpadRight, B::north, B::south, B::back, B::misc1,
                                                   B::rightPaddle1, B::leftPaddle2 }).buttons);
    EXPECT_EQ (dpadMask (demo->state.dpadDirection()), dpadArmUp | dpadArmRight);
}

TEST (GamepadDemo, AlternateExercisesComplementaryControls)
{
    const auto active = makeDemo ("active"), alternate = makeDemo ("alternate");
    ASSERT_TRUE (active && alternate);
    const std::array<float, 6> axes { 1.0f, 1.0f, -1.0f, -1.0f, 1.0f, 0.0f };
    EXPECT_EQ (alternate->state.axes, axes);
    EXPECT_EQ (active->state.buttons & alternate->state.buttons, 0u);
    for (const auto b : displayedButtons())
        EXPECT_NE (active->state.button (b), alternate->state.button (b)) << static_cast<int> (b);
}

TEST (GamepadDemo, ReplayHasExactStatus)
{
    const auto demo = makeDemo ("replay");
    ASSERT_TRUE (demo.has_value());
    EXPECT_TRUE (demo->replay);
    EXPECT_EQ (demo->state.axes, makeDemo ("active")->state.axes);
    EXPECT_EQ (demo->state.buttons, makeDemo ("active")->state.buttons);
    EXPECT_STREQ (headerText (true, true, "pad"), "replaying a take: the recorded controller");
    EXPECT_STREQ (headerText (true, false, "pad"), "replaying a take: the recorded controller");
}

TEST (GamepadDemo, DisconnectedHasNoRetainedInput)
{
    const auto demo = makeDemo ("disconnected");
    ASSERT_TRUE (demo.has_value());
    EXPECT_FALSE (demo->state.connected);
    EXPECT_FALSE (demo->replay);
    EXPECT_EQ (demo->state.buttons, 0u);
    EXPECT_EQ (demo->state.axes, ControllerState {}.axes);
    EXPECT_STREQ (headerText (false, false, "pad"), "no gamepad: connect one over USB or Bluetooth");
}

TEST (GamepadDemo, DeniedShowsInputMonitoringNotice)
{
    const auto denied = makeDemo ("denied");
    ASSERT_TRUE (denied.has_value());
    EXPECT_TRUE (denied->state.connected);
    EXPECT_FALSE (denied->replay);
    EXPECT_FALSE (denied->inputMonitoringGranted);
    EXPECT_EQ (denied->state.axes, makeDemo ("active")->state.axes);
    EXPECT_EQ (denied->state.buttons, makeDemo ("active")->state.buttons);
    for (const char* name : { "idle", "active", "alternate", "replay", "disconnected", "elite2", "standard" })
        EXPECT_TRUE (makeDemo (name)->inputMonitoringGranted) << name;
}

TEST (GamepadDemo, Elite2AndStandardSetOptionalButtons)
{
    const auto elite = makeDemo ("elite2");
    ASSERT_TRUE (elite.has_value());
    EXPECT_FALSE (elite->optionalButtons.share);
    EXPECT_TRUE (elite->optionalButtons.anyPaddle());
    EXPECT_FALSE (elite->state.button (GamepadButton::misc1));
    EXPECT_TRUE (elite->state.button (GamepadButton::rightPaddle1));
    EXPECT_TRUE (elite->state.button (GamepadButton::leftPaddle2));

    const auto standard = makeDemo ("standard");
    ASSERT_TRUE (standard.has_value());
    EXPECT_TRUE (standard->optionalButtons.share);
    EXPECT_FALSE (standard->optionalButtons.anyPaddle());
    EXPECT_TRUE (standard->state.button (GamepadButton::misc1));
    for (const auto& p : paddleButtons)
        EXPECT_FALSE (standard->state.button (p.button));
    EXPECT_STREQ (standard->name, "Xbox Wireless Controller");
}

TEST (GamepadLayout, OptionalButtonsFromMaskMapsShareAndPaddles)
{
    const auto bit = [] (GamepadButton b) noexcept { return 1u << static_cast<unsigned> (b); };

    const auto none = optionalButtonsFromMask (0u);
    EXPECT_FALSE (none.share);
    EXPECT_FALSE (none.anyPaddle());

    const auto all = optionalButtonsFromMask (bit (GamepadButton::misc1) | bit (GamepadButton::rightPaddle1)
                                              | bit (GamepadButton::leftPaddle1) | bit (GamepadButton::rightPaddle2)
                                              | bit (GamepadButton::leftPaddle2));
    EXPECT_TRUE (all.share);
    EXPECT_EQ (all.paddles, (std::array<bool, numPaddles> { true, true, true, true }));

    const auto elite = optionalButtonsFromMask (bit (GamepadButton::rightPaddle1) | bit (GamepadButton::leftPaddle1)
                                                | bit (GamepadButton::rightPaddle2) | bit (GamepadButton::leftPaddle2));
    EXPECT_FALSE (elite.share);
    EXPECT_EQ (elite.paddles, (std::array<bool, numPaddles> { true, true, true, true }));

    const auto series = optionalButtonsFromMask (bit (GamepadButton::misc1));
    EXPECT_TRUE (series.share);
    EXPECT_FALSE (series.anyPaddle());

    const auto twoUpper = optionalButtonsFromMask (bit (GamepadButton::rightPaddle1) | bit (GamepadButton::leftPaddle1));
    EXPECT_FALSE (twoUpper.share);
    EXPECT_EQ (twoUpper.paddles, (std::array<bool, numPaddles> { true, true, false, false }));
}

TEST (GamepadLayout, OptionalButtonsHideShareAndPaddlesCleanly)
{
    const OptionalButtons configs[] {
        { false, { true, true, true, true } },    // Elite 2
        { true, { false, false, false, false } }, // Xbox Series X|S
        { false, { false, false, false, false } },// Xbox One / no optional buttons
        { true, { true, true, false, false } },   // upper 2 paddles only
        { false, { false, false, true, true } },  // lower 2 paddles only
    };
    const float testHeights[] { 84.0f, 102.0f, 127.0f, 128.0f, 167.0f, 168.0f, 219.0f, 220.0f, 352.0f, 550.0f, 1000.0f };

    for (const auto& opt : configs)
        for (const bool showNotice : { false, true })
            for (const float w : widths)
                for (const float h : testHeights)
                {
                    const auto l = makeLayout (w, h, showNotice, opt);
                    const Rect bounds { 0.0f, 0.0f, w, h };

                    EXPECT_EQ (l.system[systemShare].isEmpty(), ! opt.share) << w << " x " << h;
                    for (std::size_t i = 0; i < numPaddles; ++i)
                        EXPECT_EQ (l.paddles[i].slot.isEmpty(), ! opt.paddles[i]) << i << " at " << w << " x " << h;

                    std::vector<Named> visible;
                    for (const auto& c : controlsOf (l))
                        if (! c.rect.isEmpty())
                        {
                            EXPECT_TRUE (inside (c.rect, bounds)) << c.name << " at " << w << " x " << h;
                            visible.push_back (c);
                        }
                    for (std::size_t i = 0; i < visible.size(); ++i)
                        for (std::size_t j = i + 1; j < visible.size(); ++j)
                            EXPECT_FALSE (overlap (visible[i].rect, visible[j].rect)) << visible[i].name << " and " << visible[j].name << " at " << w << " x " << h;

                    if (! opt.share && l.mode == LayoutMode::shortView)
                        EXPECT_NEAR (l.system[systemGuide].center().x, w * 0.5f, epsilon) << w << " x " << h;

                    if (! opt.anyPaddle() && l.mode == LayoutMode::shortView)
                    {
                        const auto left = l.leftStick.ring.center(), pad = l.dpad.center(), right = l.rightStick.ring.center();
                        EXPECT_NEAR (std::hypot (pad.x - left.x, pad.y - left.y), std::hypot (right.x - pad.x, right.y - pad.y), epsilon)
                            << w << " x " << h;
                    }

                    if (showNotice && h >= gamepadMinimum + noticeHeight)
                    {
                        ASSERT_FALSE (l.notice.isEmpty()) << w << " x " << h;
                        EXPECT_TRUE (inside (l.notice, bounds)) << w << " x " << h;
                        for (const auto& c : visible)
                            EXPECT_FALSE (overlap (c.rect, l.notice)) << c.name << " overlaps notice at " << w << " x " << h;

                        float expectedBottom = std::max ({ l.leftStick.ring.bottom(), l.rightStick.ring.bottom(), l.dpad.bottom(), l.face[faceA].bottom() });
                        for (const auto& p : l.paddles)
                            if (! p.slot.isEmpty())
                                expectedBottom = std::max (expectedBottom, p.slot.bottom());
                        EXPECT_GE (l.notice.y, expectedBottom - epsilon) << w << " x " << h;
                        EXPECT_LE (l.notice.y, expectedBottom + 8.0f * l.scale + epsilon) << w << " x " << h;
                    }
                }
}

TEST (GamepadLayout, NoticeStaysInsideAndClearsControls)
{
    forEverySize ([] (float w, float h)
    {
        const auto l = makeLayout (w, h, true);
        if (h < gamepadMinimum + noticeHeight)
        {
            EXPECT_TRUE (l.notice.isEmpty()) << w << " x " << h;
            return;
        }
        EXPECT_FALSE (l.notice.isEmpty()) << w << " x " << h;
        EXPECT_TRUE (inside (l.notice, { 0.0f, 0.0f, w, h })) << w << " x " << h;
        const auto controls = controlsOf (l);
        for (const auto& c : controls)
        {
            EXPECT_TRUE (inside (c.rect, { 0.0f, 0.0f, w, h })) << c.name << " at " << w << " x " << h;
            EXPECT_FALSE (overlap (c.rect, l.notice)) << c.name << " overlaps notice at " << w << " x " << h;
        }
        for (std::size_t i = 0; i < controls.size(); ++i)
            for (std::size_t j = i + 1; j < controls.size(); ++j)
                EXPECT_FALSE (overlap (controls[i].rect, controls[j].rect)) << controls[i].name << " and " << controls[j].name << " at " << w << " x " << h;
        if (l.paddles[paddleP1].slot.y > l.leftStick.ring.bottom())
        {
            const float paddlesBottom = std::max (l.paddles[paddleP3].slot.bottom(), l.paddles[paddleP4].slot.bottom());
            EXPECT_GE (l.notice.y, paddlesBottom - epsilon) << w << " x " << h;
            EXPECT_LE (l.notice.y, paddlesBottom + 8.0f * l.scale + epsilon) << w << " x " << h;
        }
    });
}

TEST (GamepadDemo, UnknownNamesAreRefused)
{
    for (const char* name : { "", "Active", "on", "active " })
        EXPECT_FALSE (makeDemo (name).has_value()) << name;
}

} // namespace tubarig::gamepadlayout
