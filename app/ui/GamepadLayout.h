// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/io/ControllerState.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <initializer_list>
#include <optional>
#include <string_view>

/** Where everything in the gamepad display goes, and which control is which: numbers only (no YUP), so
    the headless tests check it. GamepadView draws it. All sizes are logical pixels; the design is 340
    wide and is scaled down in a narrower component. */
namespace tubarig::gamepadlayout
{

struct Point
{
    float x = 0.0f, y = 0.0f;
};

struct Rect
{
    float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;

    constexpr float right() const noexcept { return x + w; }
    constexpr float bottom() const noexcept { return y + h; }
    constexpr Point center() const noexcept { return { x + w * 0.5f, y + h * 0.5f }; }
    constexpr bool isEmpty() const noexcept { return ! (w > 0.0f && h > 0.0f); }
};

inline constexpr float designWidth = 340.0f;

// ==== Which control is which. These enums index the arrays in Layout, GamepadArt and below.

enum FaceIndex : std::size_t { faceY, faceX, faceB, faceA, numFace };
enum SystemIndex : std::size_t { systemView, systemGuide, systemMenu, systemShare, numSystem };
enum PaddleIndex : std::size_t { paddleP1, paddleP2, paddleP3, paddleP4, numPaddles };

struct ButtonMapping
{
    GamepadButton button;
    const char* label;
};

inline constexpr std::array<ButtonMapping, numFace> faceButtons { {
    { GamepadButton::north, "Y" },
    { GamepadButton::west, "X" },
    { GamepadButton::east, "B" },
    { GamepadButton::south, "A" },
} };

inline constexpr std::array<ButtonMapping, numSystem> systemButtons { {
    { GamepadButton::back, "View" },
    { GamepadButton::guide, "Xbox" },
    { GamepadButton::start, "Menu" },
    { GamepadButton::misc1, "Share" },
} };

/** Matches BindingBlocks.cpp, BindingEditor.cpp and SDL3: P1/P2 top row (right/left), P3/P4 bottom row (right/left). */
inline constexpr std::array<ButtonMapping, numPaddles> paddleButtons { {
    { GamepadButton::rightPaddle1, "P1" },
    { GamepadButton::leftPaddle1, "P2" },
    { GamepadButton::rightPaddle2, "P3" },
    { GamepadButton::leftPaddle2, "P4" },
} };

// ==== The artwork: 128 x 128 images with transparent margins. Layout rectangles are for what is
// visible, so each image is placed by the bounds of its visible pixels (measured from the PNGs).

inline constexpr float artSize = 128.0f;
inline constexpr Rect squareArt { 16.0f, 16.0f, 96.0f, 96.0f };      // face, View, Xbox, Menu, caps, D-pad
inline constexpr Rect triggerArt { 16.0f, 20.0f, 96.0f, 88.0f };     // LT, RT
inline constexpr Rect wideArt { 16.0f, 32.0f, 96.0f, 64.0f };        // LB, RB, Share
inline constexpr Rect upperPaddleArt { 16.0f, 44.0f, 96.0f, 40.0f }; // P1, P2
inline constexpr Rect lowerPaddleArt { 16.0f, 28.0f, 96.0f, 72.0f }; // P3, P4

/** Where the visible part of an image lands: centred in the target, its proportions kept. */
inline Rect visiblePlacement (Rect source, Rect target) noexcept
{
    if (source.isEmpty() || target.isEmpty())
        return {};
    const float scale = std::min (target.w / source.w, target.h / source.h);
    const auto c = target.center();
    return { c.x - source.w * scale * 0.5f, c.y - source.h * scale * 0.5f, source.w * scale, source.h * scale };
}

/** Where to draw the whole image, margins included, so that its visible part lands there. */
inline Rect imagePlacement (Rect source, Rect target) noexcept
{
    const auto visible = visiblePlacement (source, target);
    if (visible.isEmpty())
        return {};
    const float scale = visible.w / source.w;
    return { visible.x - source.x * scale, visible.y - source.y * scale, artSize * scale, artSize * scale };
}

// ==== Layout

enum class LayoutMode
{
    shortView,  // two shelves: below 168 px
    compact,    // like the controller, bumpers beside the triggers: below 220 px
    ergonomic,  // like the controller, triggers over bumpers: growing to full size at 380 px
    spacious    // full size with room around it: from 460 px
};

struct TriggerLayout
{
    Rect icon, value, meter;
};

struct StickLayout
{
    Rect ring;
    float capDiameter = 0.0f, strokeWidth = 0.0f;
    float clearance = 0.0f;  // kept free between the ring and the cap
};

struct PaddleLayout
{
    Rect slot, icon, label;
};

/** Bits of dpadMask(), and (as 0..3) the order of Layout::dpadArms. */
enum DpadArm : unsigned
{
    dpadArmUp = 1u,
    dpadArmRight = 2u,
    dpadArmDown = 4u,
    dpadArmLeft = 8u
};

struct Layout
{
    LayoutMode mode = LayoutMode::shortView;
    float scale = 0.0f;  // design units to pixels; 0: nothing to draw

    Rect header;
    TriggerLayout lt, rt;
    Rect lb, rb;
    StickLayout leftStick, rightStick;
    Rect dpad;
    std::array<Rect, 4> dpadArms;               // up, right, down, left
    std::array<Rect, numFace> face;             // FaceIndex
    std::array<Rect, numSystem> system;         // SystemIndex
    std::array<PaddleLayout, numPaddles> paddles; // PaddleIndex
    Rect leftCoords, rightCoords;
    Rect notice;
    bool showCoordinates = false;

    float headerFontHeight = 0.0f, numberFontHeight = 0.0f, paddleFontHeight = 0.0f;
};

/** The D-pad's four arms in its square: the cross's corners are at 30 and 66 of the art's 96 pixels. */
inline std::array<Rect, 4> dpadArmClips (Rect pad) noexcept
{
    constexpr float a = 30.0f / 96.0f, b = 66.0f / 96.0f;
    const float d = pad.w;
    return { {
        { pad.x + a * d, pad.y, (b - a) * d, a * d },
        { pad.x + b * d, pad.y + a * d, (1.0f - b) * d, (b - a) * d },
        { pad.x + a * d, pad.y + b * d, (b - a) * d, (1.0f - b) * d },
        { pad.x, pad.y + a * d, a * d, (b - a) * d },
    } };
}

namespace detail
{
constexpr float lerp (float a, float b, float t) noexcept { return a + (b - a) * t; }

constexpr Rect square (float cx, float cy, float side) noexcept { return { cx - side * 0.5f, cy - side * 0.5f, side, side }; }
constexpr Rect mirrored (Rect r) noexcept { return { designWidth - r.x - r.w, r.y, r.w, r.h }; }

inline StickLayout stick (Rect ring) noexcept
{
    return { ring, std::clamp (0.39f * ring.w, 17.0f, 38.0f), std::clamp (ring.w / 30.0f, 1.5f, 3.25f), 1.5f };
}

/** The value over its meter, centred in the group. */
inline TriggerLayout trigger (Rect icon, Rect group, float valueHeight, float gap, float meterHeight) noexcept
{
    const float y = group.y + (group.h - valueHeight - gap - meterHeight) * 0.5f;
    return { icon, { group.x, y, group.w, valueHeight }, { group.x, y + valueHeight + gap, group.w, meterHeight } };
}

/** Y, X, B and A as on an Xbox controller. */
inline std::array<Rect, numFace> faceDiamond (Point c, float spacing, float diameter) noexcept
{
    return { {
        square (c.x, c.y - spacing, diameter),
        square (c.x - spacing, c.y, diameter),
        square (c.x + spacing, c.y, diameter),
        square (c.x, c.y + spacing, diameter),
    } };
}

/** The label on the outside (left hand: label, artwork; right hand: artwork, label), so the stems meet. */
inline PaddleLayout paddle (Rect slot, std::size_t index, float iconWidth, float fontHeight) noexcept
{
    constexpr float gap = 4.0f, labelWidth = 20.0f;
    const bool leftHand = index == paddleP2 || index == paddleP4;
    const auto art = index == paddleP1 || index == paddleP2 ? upperPaddleArt : lowerPaddleArt;
    const float iconHeight = iconWidth * art.h / art.w, labelHeight = std::min (slot.h, fontHeight + 6.0f);
    const float x = slot.x + (slot.w - iconWidth - gap - labelWidth) * 0.5f, cy = slot.center().y;
    const float iconX = leftHand ? x + labelWidth + gap : x, labelX = leftHand ? x : x + iconWidth + gap;
    return { slot, { iconX, cy - iconHeight * 0.5f, iconWidth, iconHeight }, { labelX, cy - labelHeight * 0.5f, labelWidth, labelHeight } };
}

/** The paddles as on the controller's back: two mirrored columns, 4 px between their stems. */
inline void placePaddles (Layout& l, float y, float iconWidth, float upperHeight, float lowerHeight, float rowGap) noexcept
{
    const float slotWidth = iconWidth + 24.0f;  // the label and its gap
    const Rect upperRight { 172.0f, y, slotWidth, upperHeight };
    const Rect lowerRight { 172.0f, y + upperHeight + rowGap, slotWidth, lowerHeight };
    const std::array<Rect, numPaddles> slots { { upperRight, mirrored (upperRight), lowerRight, mirrored (lowerRight) } };  // P1, P2, P3, P4
    for (std::size_t i = 0; i < numPaddles; ++i)
        l.paddles[i] = paddle (slots[i], i, iconWidth, l.paddleFontHeight);
}

/** Two shelves under the header, for the heights Visuals leaves (84 to 168). From 144 the paddles have
    their own place at the bottom; lower than that they share the second shelf. */
inline Layout shortLayout (float height) noexcept
{
    Layout l;
    l.mode = LayoutMode::shortView;
    const float u = std::clamp ((height - 84.0f) / 83.0f, 0.0f, 1.0f);
    l.header = { 6.0f, 0.0f, 328.0f, 16.0f + 4.0f * u };
    l.headerFontHeight = 11.0f;
    l.numberFontHeight = l.paddleFontHeight = 10.0f;

    const float up = 4.0f * u;
    constexpr float triggerHeight = 20.0f * 88.0f / 96.0f;
    l.lt = trigger ({ 6.0f, 17.0f + up, 20.0f, triggerHeight }, { 29.0f, 16.0f + up, 38.0f, 20.0f }, 13.0f, 1.0f, 4.0f);
    l.rt = trigger ({ 314.0f, 17.0f + up, 20.0f, triggerHeight }, { 273.0f, 16.0f + up, 38.0f, 20.0f }, 13.0f, 1.0f, 4.0f);
    l.lb = { 72.0f, 19.0f + up, 24.0f, 16.0f };
    l.rb = mirrored (l.lb);
    for (std::size_t i = 0; i < numSystem; ++i)
        l.system[i] = square (116.0f + 36.0f * static_cast<float> (i), 26.0f + up, 18.0f);

    const bool separatePaddles = height >= 144.0f;
    l.showCoordinates = height >= 108.0f;
    const float coordsY = height - (separatePaddles ? 56.0f : 18.0f);
    if (l.showCoordinates)
    {
        l.leftCoords = { 8.0f, coordsY, 158.0f, 16.0f };
        l.rightCoords = mirrored (l.leftCoords);
    }

    // The lower shelf is centred between the upper one and what is under it
    const float upperBottom = 36.0f + up, lowerLimit = l.showCoordinates ? coordsY : height;
    const float cy = (upperBottom + lowerLimit) * 0.5f;
    const float ring = 44.0f + up;
    l.leftStick = stick (square (separatePaddles ? 40.0f : 30.0f, cy, ring));
    l.rightStick = stick (square (separatePaddles ? 220.0f : 256.0f, cy, ring));
    l.dpad = square (separatePaddles ? 130.0f : 82.0f, cy, 34.0f);
    l.face = faceDiamond ({ separatePaddles ? 300.0f : 310.0f, cy }, 15.0f + 2.0f * u, 14.0f + 2.0f * u);

    placePaddles (l, separatePaddles ? height - 38.0f : cy - 20.0f, separatePaddles ? 24.0f : 20.0f, 17.0f, 19.0f, 2.0f);
    return l;
}

/** Laid out like an Xbox controller (168 and up): left stick and ABXY level, D-pad and right stick level
    below them and further in, the back's paddles at the bottom. */
inline Layout controllerLayout (float height) noexcept
{
    Layout l;
    l.mode = height < 220.0f ? LayoutMode::compact : height < 460.0f ? LayoutMode::ergonomic : LayoutMode::spacious;

    // Sizes are given at 168, 220 and 380; higher than that everything only moves down a little
    const float u = std::clamp ((height - 168.0f) / 52.0f, 0.0f, 1.0f);
    const float t = std::clamp ((height - 220.0f) / 160.0f, 0.0f, 1.0f);
    const float offset = std::clamp ((height - 380.0f) * 0.35f, 0.0f, 56.0f);
    const auto size = [=] (float a, float b, float c) noexcept { return height < 220.0f ? lerp (a, b, u) : lerp (b, c, t); };
    const auto down = [=] (float a, float b, float c) noexcept { return size (a, b, c) + offset; };

    l.header = { 8.0f, size (0.0f, 1.0f, 4.0f), 324.0f, size (16.0f, 18.0f, 22.0f) };
    l.headerFontHeight = size (11.0f, 12.0f, 14.0f);
    l.numberFontHeight = l.paddleFontHeight = size (10.0f, 10.5f, 12.0f);

    if (height < 220.0f)
    {
        // One shelf: trigger, bumper, value
        const float y = size (17.0f, 21.0f, 21.0f);
        const Rect icon { 8.0f, y, 20.0f, 20.0f * 88.0f / 96.0f }, group { 64.0f, y, 38.0f, 20.0f };
        l.lt = trigger (icon, group, 13.0f, 1.0f, 4.0f);
        l.rt = trigger (mirrored (icon), mirrored (group), 13.0f, 1.0f, 4.0f);
        l.lb = { 34.0f, y + 2.0f, 24.0f, 16.0f };
    }
    else
    {
        // The trigger over its bumper, both over the left stick (right: over ABXY)
        const float y = down (0.0f, 21.0f, 32.0f), w = size (0.0f, 24.0f, 38.0f), bumper = size (0.0f, 24.0f, 36.0f);
        const Rect icon { 56.0f - w * 0.5f, y, w, w * 88.0f / 96.0f }, group { 80.0f, y, 48.0f, size (0.0f, 22.0f, 34.0f) };
        const float valueHeight = size (0.0f, 14.0f, 16.0f), meterHeight = size (0.0f, 4.0f, 6.0f);
        l.lt = trigger (icon, group, valueHeight, 2.0f, meterHeight);
        l.rt = trigger (mirrored (icon), mirrored (group), valueHeight, 2.0f, meterHeight);
        l.lb = { 56.0f - bumper * 0.5f, down (0.0f, 46.0f, 71.0f), bumper, bumper * 2.0f / 3.0f };
    }
    l.rb = mirrored (l.lb);

    const float d = size (18.0f, 22.0f, 30.0f);
    l.system[systemGuide] = square (170.0f, down (26.0f, 32.0f, 47.0f), d);
    l.system[systemView] = square (size (134.0f, 132.0f, 130.0f), down (47.0f, 58.0f, 82.0f), d);
    l.system[systemMenu] = mirrored (l.system[systemView]);
    l.system[systemShare] = square (170.0f, down (68.0f, 84.0f, 117.0f), d);

    const float upperY = down (61.0f, 94.0f, 150.0f), lowerY = down (94.0f, 129.0f, 231.0f);
    const float leftDiameter = size (44.0f, 56.0f, 94.0f);
    const float dpadDiameter = size (34.0f, 40.0f, 56.0f);
    const float dy = lowerY - upperY;
    float dpadX = (210.0f * 210.0f - 56.0f * 56.0f - dy * dy) / (2.0f * (210.0f - 56.0f));
    if (upperY + leftDiameter * 0.5f > lowerY - dpadDiameter * 0.5f - 0.02f)
        dpadX = std::max (dpadX, 56.0f + (leftDiameter + dpadDiameter) * 0.5f + 0.5f);

    l.leftStick = stick (square (56.0f, upperY, leftDiameter));
    l.face = faceDiamond ({ 284.0f, upperY }, size (15.0f, 19.0f, 32.0f), size (14.0f, 17.0f, 28.0f));
    l.dpad = square (dpadX, lowerY, dpadDiameter);
    l.rightStick = stick (square (210.0f, lowerY, size (44.0f, 56.0f, 92.0f)));

    l.showCoordinates = true;
    l.leftCoords = { 8.0f, down (118.0f, 160.0f, 282.0f), 158.0f, size (16.0f, 17.0f, 22.0f) };
    l.rightCoords = mirrored (l.leftCoords);

    placePaddles (l, down (135.0f, 180.0f, 310.0f), size (20.0f, 24.0f, 48.0f), size (14.0f, 16.0f, 22.0f),
                  size (16.0f, 19.0f, 36.0f), size (2.0f, 2.0f, 3.0f));
    return l;
}

/** From design units to pixels. */
inline void place (Layout& l, float scale, float originX) noexcept
{
    const auto put = [scale, originX] (Rect& r) noexcept
    {
        if (! r.isEmpty())
            r = { originX + r.x * scale, r.y * scale, r.w * scale, r.h * scale };
    };
    put (l.header);
    for (auto* t : { &l.lt, &l.rt })
        for (auto* r : { &t->icon, &t->value, &t->meter })
            put (*r);
    put (l.lb);
    put (l.rb);
    for (auto* s : { &l.leftStick, &l.rightStick })
    {
        put (s->ring);
        s->capDiameter *= scale;
        s->strokeWidth *= scale;
        s->clearance *= scale;
    }
    put (l.dpad);
    for (auto& r : l.face)
        put (r);
    for (auto& r : l.system)
        put (r);
    for (auto& p : l.paddles)
        for (auto* r : { &p.slot, &p.icon, &p.label })
            put (*r);
    put (l.leftCoords);
    put (l.rightCoords);
    l.headerFontHeight *= scale;
    l.numberFontHeight *= scale;
    l.paddleFontHeight *= scale;
    l.dpadArms = dpadArmClips (l.dpad);
    l.scale = scale;
}
} // namespace detail

inline constexpr float gamepadMinimum = 84.0f;  // the short layout at its tightest
inline constexpr float noticeHeight = 18.0f;
inline constexpr const char* inputMonitoringNotice = "Input Monitoring off: allow TubaRig in System Settings for paddles";

/** The layout for a component of this size. Every control is always there; lower than 84 px the whole
    short layout shrinks. When showNotice is true and there is room, reserves a strip below the pad. */
inline Layout makeLayout (float width, float height, bool showNotice = false) noexcept
{
    if (! (width > 0.0f && height > 0.0f) || ! std::isfinite (width) || ! std::isfinite (height))
        return {};
    const bool reserveNotice = showNotice && height >= gamepadMinimum + noticeHeight;
    const float bodyHeight = reserveNotice ? height - noticeHeight : height;
    float scale = std::min (1.0f, width / designWidth);
    const float designHeight = bodyHeight / scale;
    if (designHeight < gamepadMinimum)
        scale = bodyHeight / gamepadMinimum;
    const float originX = (width - designWidth * scale) * 0.5f;
    auto l = designHeight < 168.0f ? detail::shortLayout (std::max (designHeight, gamepadMinimum)) : detail::controllerLayout (designHeight);
    detail::place (l, scale, originX);
    if (reserveNotice)
        l.notice = { originX + 8.0f * scale, bodyHeight, (designWidth - 16.0f) * scale, noticeHeight };
    return l;
}

// ==== Showing the input

/** An axis as shown in numbers: -1..1, nonsense is 0. */
inline float stickValue (float raw) noexcept { return std::isfinite (raw) ? std::clamp (raw, -1.0f, 1.0f) : 0.0f; }

/** Where the cap's centre goes (up is positive y). Both axes can be 1 at once: the cap stays in the ring. */
inline Point stickPosition (const StickLayout& stick, float rawX, float rawY) noexcept
{
    float x = stickValue (rawX), y = stickValue (rawY);
    if (const float magnitude = std::sqrt (x * x + y * y); magnitude > 1.0f)
    {
        x /= magnitude;
        y /= magnitude;
    }
    const float travel = std::max (0.0f, (stick.ring.w - stick.capDiameter) * 0.5f - stick.strokeWidth - stick.clearance);
    const auto c = stick.ring.center();
    return { c.x + x * travel, c.y - y * travel };
}

inline Rect stickCap (const StickLayout& stick, float x, float y) noexcept
{
    const auto c = stickPosition (stick, x, y);
    return detail::square (c.x, c.y, stick.capDiameter);
}

/** A trigger as shown: 0..1, nonsense is 0. */
inline float triggerValue (float raw) noexcept { return std::isfinite (raw) ? std::clamp (raw, 0.0f, 1.0f) : 0.0f; }

/** The filled part of a meter, from the left. */
inline Rect triggerFill (Rect interior, float raw) noexcept { return { interior.x, interior.y, interior.w * triggerValue (raw), interior.h }; }

/** The filled part of the trigger's picture, from the bottom. */
inline Rect triggerArtFill (Rect visible, float raw) noexcept
{
    const float h = visible.h * triggerValue (raw);
    return { visible.x, visible.bottom() - h, visible.w, h };
}

/** Inside a border of this width. */
inline Rect inset (Rect r, float border) noexcept
{
    return { r.x + border, r.y + border, std::max (0.0f, r.w - 2.0f * border), std::max (0.0f, r.h - 2.0f * border) };
}

/** The arms a ControllerState::dpadDirection() lights: a diagonal lights two. */
constexpr unsigned dpadMask (int direction) noexcept
{
    constexpr std::array<unsigned, 9> masks {
        0u, dpadArmUp, dpadArmUp | dpadArmRight, dpadArmRight, dpadArmDown | dpadArmRight,
        dpadArmDown, dpadArmDown | dpadArmLeft, dpadArmLeft, dpadArmUp | dpadArmLeft
    };
    return direction >= 0 && direction < static_cast<int> (masks.size()) ? masks[static_cast<std::size_t> (direction)] : 0u;
}

/** Rounded to the two digits shown, without "-0.00". */
inline float shownValue (float value) noexcept
{
    const float rounded = std::round (value * 100.0f) / 100.0f;
    return std::abs (rounded) < 0.005f ? 0.0f : rounded;
}

// ==== The right column: the bell (Visuals), the gamepad, the MIDI/OSC monitor

inline constexpr float monitorMinimum = 20.0f;
inline constexpr float bellMinimum = 26.0f;  // its caption only

/** The bell's height in Visuals: what it likes, but the gamepad keeps its minimum. */
inline float bellHeight (float available, float monitorPreferred, float bellPreferred) noexcept
{
    const float reserve = gamepadMinimum + (monitorPreferred > 0.0f ? monitorMinimum : 0.0f);
    return std::min ({ bellPreferred, std::round (std::max (0.0f, available) * 0.65f), std::max (0.0f, available - reserve) });
}

/** The monitor's height under the gamepad: at most half, and the gamepad keeps its minimum. */
inline float monitorHeight (float remaining, float monitorPreferred) noexcept
{
    return std::min ({ std::max (0.0f, monitorPreferred), std::round (std::max (0.0f, remaining) * 0.5f), std::max (0.0f, remaining - gamepadMinimum) });
}

// ==== Made-up input for snapshots (--gamepad-demo)

struct GamepadDemo
{
    ControllerState state;
    bool replay = false;
    bool inputMonitoringGranted = true;
    const char* name = "Xbox Elite Wireless Controller";
};

/** idle, active, alternate, disconnected, replay or denied; none for any other name. */
inline std::optional<GamepadDemo> makeDemo (std::string_view name) noexcept
{
    using A = GamepadAxis;
    using B = GamepadButton;
    GamepadDemo demo;
    auto& state = demo.state;
    const auto set = [&state] (A axis, float value) noexcept { state.axes[static_cast<std::size_t> (axis)] = value; };
    const auto press = [&state] (std::initializer_list<B> pressed) noexcept
    {
        for (const auto b : pressed)
            state.buttons |= 1u << static_cast<unsigned> (b);
    };

    if (name == "disconnected")
        return demo;
    state.connected = true;
    if (name == "idle")
        return demo;
    if (name == "active" || name == "replay" || name == "denied")
    {
        demo.replay = name == "replay";
        demo.inputMonitoringGranted = name != "denied";
        set (A::leftX, -0.48f);
        set (A::leftY, 0.62f);
        set (A::rightX, 0.70f);
        set (A::rightY, -0.26f);
        set (A::leftTrigger, 0.35f);
        set (A::rightTrigger, 0.78f);
        press ({ B::leftShoulder, B::leftStick, B::dpadUp, B::dpadRight, B::north, B::south, B::back, B::misc1, B::rightPaddle1, B::leftPaddle2 });
        return demo;
    }
    if (name == "alternate")
    {
        set (A::leftX, 1.0f);
        set (A::leftY, 1.0f);
        set (A::rightX, -1.0f);
        set (A::rightY, -1.0f);
        set (A::leftTrigger, 1.0f);
        press ({ B::rightShoulder, B::rightStick, B::dpadDown, B::dpadLeft, B::west, B::east, B::guide, B::start, B::rightPaddle2, B::leftPaddle1 });
        return demo;
    }
    return std::nullopt;
}

/** The line over the controller. */
inline const char* headerText (bool replaying, bool connected, const char* controllerName) noexcept
{
    return replaying ? "replaying a take: the recorded controller"
         : connected ? controllerName
                     : "no gamepad: connect one over USB or Bluetooth";
}

} // namespace tubarig::gamepadlayout
