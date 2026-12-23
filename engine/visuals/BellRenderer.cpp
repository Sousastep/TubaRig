// SPDX-License-Identifier: GPL-2.0-or-later
#include "BellRenderer.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace tubarig
{

namespace
{
using u8 = std::uint8_t;
using u16 = std::uint16_t;
using u32 = std::uint32_t;
using Rgb = BellRenderer::Rgb;

//==============================================================================
// From FastLED (https://github.com/FastLED/FastLED), as built for the Teensy 3.2:
// Copyright (c) 2013 FastLED, MIT License. Permission is hereby granted, free of charge, to any person
// obtaining a copy of this software and associated documentation files (the "Software"), to deal in the
// Software without restriction, including without limitation the rights to use, copy, modify, merge,
// publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the
// Software is furnished to do so, subject to the following conditions: The above copyright notice and
// this permission notice shall be included in all copies or substantial portions of the Software. THE
// SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED.

u8 scale8 (int v, int scale) noexcept { return static_cast<u8> ((v * (1 + scale)) >> 8); }
u8 scale8Video (int v, int scale) noexcept { return static_cast<u8> (((v * scale) >> 8) + (v != 0 && scale != 0 ? 1 : 0)); }

int sin16 (u16 theta) noexcept
{
    static constexpr int base[] = { 0, 6393, 12539, 18204, 23170, 27245, 30273, 32137 };
    static constexpr int slope[] = { 49, 48, 44, 38, 31, 23, 14, 4 };
    int offset = (theta & 0x3fff) >> 3;
    if ((theta & 0x4000) != 0)
        offset = 2047 - offset;
    const int section = offset / 256;
    const int y = slope[section] * ((offset & 255) / 2) + base[section];
    return (theta & 0x8000) != 0 ? -y : y;
}

/** hsv2rgb_rainbow */
Rgb rainbow (u8 hue, u8 sat, u8 val) noexcept
{
    const int offset8 = (hue & 0x1f) << 3;
    const int third = scale8 (offset8, 256 / 3), twoThirds = scale8 (offset8, (256 * 2) / 3);
    int r = 0, g = 0, b = 0;
    switch (hue >> 5)
    {
        case 0: r = 255 - third; g = third; break;
        case 1: r = 171; g = 85 + third; break;
        case 2: r = 171 - twoThirds; g = 170 + third; break;
        case 3: g = 255 - third; b = third; break;
        case 4: g = 171 - twoThirds; b = 85 + twoThirds; break;
        case 5: r = third; b = 255 - third; break;
        case 6: r = 85 + third; b = 171 - third; break;
        default: r = 170 + third; b = 85 - third; break;
    }
    if (sat == 0)
        r = g = b = 255;
    else if (sat != 255)
    {
        const int floor = scale8Video (255 - sat, 255 - sat), scale = 255 - floor;
        r = scale8 (r, scale) + floor;
        g = scale8 (g, scale) + floor;
        b = scale8 (b, scale) + floor;
    }
    if (val != 255)
    {
        const int scale = scale8Video (val, val);
        r = scale == 0 ? 0 : scale8 (r, scale);
        g = scale == 0 ? 0 : scale8 (g, scale);
        b = scale == 0 ? 0 : scale8 (b, scale);
    }
    return { static_cast<u8> (r), static_cast<u8> (g), static_cast<u8> (b) };
}

//==============================================================================
// From the firmware (SousaVFX/easing.h, palette_blend.h, pinwheel_mask.h)

u8 lerp8 (u8 a, u8 b, u8 frac) noexcept
{
    return static_cast<u8> (b > a ? a + scale8 (b - a, frac) : a - scale8 (a - b, frac));
}

/** smootherstep of 0..65535, as 0..65535 */
u32 ease (u32 x)
{
    static const auto table = []
    {
        std::array<u16, 257> t {};
        for (int i = 0; i <= 256; ++i)
        {
            const float at = static_cast<float> (i) / 256.0f, x2 = at * at, x4 = x2 * x2;
            const float inner = 35.0f - at * (84.0f - at * (70.0f - 20.0f * at));
            t[static_cast<std::size_t> (i)] = static_cast<u16> (65535.0f * std::clamp (x4 * inner, 0.0f, 1.0f) + 0.5f);
        }
        return t;
    }();
    const auto a = static_cast<u32> (table[x >> 8]), b = static_cast<u32> (table[(x >> 8) + 1]);
    return a + (((b - a) * (x & 255)) >> 8);
}

u32 times (u32 a, u32 b) noexcept { return (a * b + a) >> 16; }  // by 65535: unchanged

float unit (float v) noexcept { return std::clamp (v, 0.0f, 1.0f); }
float wrapTurns (float h) noexcept { return h - std::floor (h); }
float wrapTurnsSigned (float dh) noexcept { return dh - std::floor (dh + 0.5f); }

/** A hue between two of FastLED's 256. */
Rgb rainbow16 (u16 hue16, u8 sat, u8 val) noexcept
{
    const auto hue = static_cast<u8> (hue16 >> 8), frac = static_cast<u8> (hue16 & 255);
    const Rgb a = rainbow (hue, sat, val);
    if (frac == 0)
        return a;
    const Rgb b = rainbow (static_cast<u8> (hue + 1), sat, val);
    return { lerp8 (a.r, b.r, frac), lerp8 (a.g, b.g, frac), lerp8 (a.b, b.b, frac) };
}

/** Critically damped. */
float smoothDamp (float current, float target, float& velocity, float omega, float dt, float decay) noexcept
{
    const float change = current - target;
    const float temp = (velocity + omega * change) * dt;
    velocity = (velocity - omega * temp) * decay;
    return target + (change + temp) * decay;
}

constexpr float norm = 1.0f / 255.0f;

/** The bytes, in VFXParams order. */
enum Param { brightness, radiusCutoff, divisionHi, divisionLo, divisionWidth, divisionCurve, rotation, fadeIn, fadeOut,
             peakPos, pattern, gradientOffset, maskType, hueBase, hueSpan, volume, volumeSwing, saturation, rotationLow, gradientLow };

float degreesToRadians (float d) noexcept { return d * (std::numbers::pi_v<float> / 180.0f); }

void fillBytes (BellLayout::Led& led)
{
    led.angle8 = static_cast<u8> (std::lround (led.angle * (256.0f / 360.0f)));
    led.radius8 = static_cast<u8> (led.radius + 0.5f);
    led.x8 = static_cast<u8> (127.5f + 127.5f * led.x + 0.5f);
    led.y8 = static_cast<u8> (127.5f + 127.5f * led.y + 0.5f);
}
} // namespace

BellLayout BellLayout::spiral()
{
    constexpr int outermost = 200;
    const float phi = (1.0f + std::sqrt (5.0f)) / 2.0f;
    const float goldenAngle = 360.0f * (1.0f - 1.0f / phi);
    const float maxRoot = std::sqrt (static_cast<float> (outermost));
    BellLayout l;
    for (int n = 1; n <= outermost; ++n)
    {
        const float root = std::sqrt (static_cast<float> (n)), distance = root / maxRoot;
        Led led;
        led.index = n;
        led.angle = std::fmod (static_cast<float> (n) * goldenAngle, 360.0f);
        led.x = distance * std::cos (degreesToRadians (led.angle));
        led.y = distance * std::sin (degreesToRadians (led.angle));
        led.radius = std::max (0.0f, 255.0f * (root - 1.0f) / (maxRoot - 1.0f));
        fillBytes (led);
        l.leds.push_back (led);
    }
    l.spacing = 1.7f / maxRoot;
    return l;
}

BellLayout BellLayout::spokes (int strips, int ledsPerStrip)
{
    strips = std::clamp (strips, 1, 64);
    ledsPerStrip = std::clamp (ledsPerStrip, 2, 200);
    BellLayout l;
    constexpr float inner = 0.12f;  // the strips start a little way out
    for (int s = 0; s < strips; ++s)
        for (int i = 0; i < ledsPerStrip; ++i)
        {
            const float along = static_cast<float> (i) / static_cast<float> (ledsPerStrip - 1);
            const float distance = inner + (1.0f - inner) * along;
            Led led;
            led.index = i;
            led.angle = std::fmod (90.0f + 360.0f * static_cast<float> (s) / static_cast<float> (strips), 360.0f);
            led.x = distance * std::cos (degreesToRadians (led.angle));
            led.y = distance * std::sin (degreesToRadians (led.angle));
            led.radius = 255.0f * along;
            fillBytes (led);
            l.leds.push_back (led);
        }
    l.spacing = std::min (0.14f, (1.0f - inner) / static_cast<float> (ledsPerStrip - 1));
    return l;
}

BellRenderer::BellRenderer (BellLayout bellLayout)
    : layout (std::move (bellLayout))
    , pixels (layout.leds.size())
    , colors (layout.leds.size(), 0)
    , places (layout.leds.size(), 0)
{
}

void BellRenderer::advance (const BellBytes& bytes, float seconds)
{
    blendPalette ({ static_cast<float> (bytes[hueBase]) * (1.0f / 256.0f), static_cast<float> (bytes[hueSpan]) * norm, static_cast<float> (bytes[volume]) * norm,
                    static_cast<float> (bytes[volumeSwing]) * norm, static_cast<float> (bytes[saturation]) * norm },
                  std::clamp (seconds, 0.0f, 0.1f));

    findPlaces (bytes);
    const int offset = bytes[gradientOffset] * 256 + bytes[gradientLow];
    for (std::size_t i = 0; i < pixels.size(); ++i)
    {
        const auto& led = layout.leds[i];
        const int x = led.x8 * 256, y = led.y8 * 256;
        int at = 0;
        switch (bytes[pattern])
        {
            case 0: at = offset - places[i]; break;
            case 1: at = offset - led.radius8 * 256; break;
            case 2: at = offset + led.radius8 * 256; break;
            case 3: at = offset + led.angle8 * 256; break;
            case 4: at = offset - led.angle8 * 256; break;
            case 5: at = offset - y; break;
            case 6: at = offset - (x + y); break;
            case 7: at = offset - x; break;
            case 8: at = offset - x + y; break;
            case 9: at = offset + y; break;
            case 10: at = offset + x + y; break;
            case 11: at = offset + x; break;
            case 12: at = offset + x - y; break;
            default: at = offset + led.index * 256; break;
        }
        colors[i] = static_cast<u16> (at & 65535);
    }
    draw (bytes);
}

void BellRenderer::blendPalette (const Knobs& target, float dt)
{
    if (first)
    {
        first = false;
        settled = true;
        knobs = target;
        buildPalette();
        return;
    }
    if (settled && target == knobs)
        return;
    settled = false;

    constexpr float omega = 2.0f / 0.3f;
    const float x = omega * dt;
    const float decay = 1.0f / (1.0f + x + 0.48f * x * x + 0.235f * x * x * x);
    const float nearHue = knobs.hueBase + wrapTurnsSigned (target.hueBase - knobs.hueBase);  // the short way round
    knobs.hueBase = wrapTurns (smoothDamp (knobs.hueBase, nearHue, velocity.hueBase, omega, dt, decay));
    knobs.hueSpan = smoothDamp (knobs.hueSpan, target.hueSpan, velocity.hueSpan, omega, dt, decay);
    knobs.volume = smoothDamp (knobs.volume, target.volume, velocity.volume, omega, dt, decay);
    knobs.volumeSwing = smoothDamp (knobs.volumeSwing, target.volumeSwing, velocity.volumeSwing, omega, dt, decay);
    knobs.saturation = smoothDamp (knobs.saturation, target.saturation, velocity.saturation, omega, dt, decay);

    const float furthest = std::max ({ std::abs (wrapTurnsSigned (knobs.hueBase - target.hueBase)), std::abs (knobs.hueSpan - target.hueSpan),
                                       std::abs (knobs.volume - target.volume), std::abs (knobs.volumeSwing - target.volumeSwing),
                                       std::abs (knobs.saturation - target.saturation) });
    if (furthest < 0.0005f)
    {
        knobs = target;
        velocity = {};
        settled = true;
    }
    buildPalette();
}

void BellRenderer::buildPalette()
{
    const auto sat = static_cast<u8> (unit (knobs.saturation) * 255.0f + 0.5f);
    for (int i = 0; i < 16; ++i)
    {
        const float t = static_cast<float> (i) * (1.0f / 15.0f);
        const float swing = static_cast<float> (sin16 (static_cast<u16> (i * 4369))) * (1.0f / 32767.0f);
        const float value = unit (knobs.volume + knobs.volumeSwing * 0.5f * swing);
        const auto hue16 = static_cast<u16> (static_cast<std::int32_t> (wrapTurns (knobs.hueBase + knobs.hueSpan * t) * 65536.0f));
        palette[i] = rainbow16 (hue16, sat, static_cast<u8> (value * 255.0f + 0.5f));
    }
}

/** 4096 steps between each entry and the next, round and round. Color and brightness are rounded once, together:
    rounded one after the other they'd step at different moments, which flickers. */
BellRenderer::Rgb BellRenderer::fromPalette (std::uint16_t index, std::uint32_t scale) const
{
    const u32 toB = index & 4095, toA = 4096 - toB;
    const Rgb a = palette[index >> 12], b = palette[((index >> 12) + 1) & 15];
    const auto channel = [&] (u8 from, u8 to) { return static_cast<u8> ((((from * toA + to * toB) >> 4) * scale + (1u << 23)) >> 24); };
    return { channel (a.r, b.r), channel (a.g, b.g), channel (a.b, b.b) };
}

void BellRenderer::findPlaces (const BellBytes& bytes)
{
    const auto value = [&] (Param p) { return static_cast<float> (bytes[p]); };
    const float divisions = std::max (value (divisionHi) + value (divisionLo) / 256.0f, 1.0f / 256.0f);
    const float curve = (value (divisionCurve) * norm * 6.0f - 3.0f) * (1.0f / 360.0f);
    const float turned = (value (rotation) * 256.0f + value (rotationLow)) * (1.0f / 65536.0f);
    const float perDegree = (1.0f / 360.0f) * divisions, perIndex = (1.0f / 200.0f) * divisions;
    for (std::size_t i = 0; i < places.size(); ++i)
    {
        const auto& led = layout.leds[i];
        float phase = bytes[maskType] == 0 ? led.angle * perDegree : bytes[maskType] == 1 ? static_cast<float> (led.index) * perIndex : 0.0f;
        phase += turned + led.radius * curve;
        places[i] = static_cast<u16> (static_cast<std::int32_t> (phase * 65536.0f));
    }
}

void BellRenderer::draw (const BellBytes& bytes)
{
    const auto value = [&] (Param p) { return static_cast<float> (bytes[p]); };
    const float width = value (divisionWidth) * norm;
    const float peak = value (peakPos) * norm * width;
    const auto width16 = static_cast<u16> (width * 65535.0f), peak16 = static_cast<u16> (peak * 65535.0f);
    const float inScale = peak16 > 0 ? 65535.0f / static_cast<float> (peak16) : 0.0f;
    const float outScale = width16 > peak16 ? 65535.0f / (static_cast<float> (width16) - static_cast<float> (peak16)) : 0.0f;
    constexpr float radiusScale = 65535.0f / (0.08f * 255.0f);
    const u32 bright = bytes[brightness] * 257u, in = bytes[fadeIn] * 257u, out = bytes[fadeOut] * 257u;
    const auto along = [] (float x) { return x >= 65535.0f ? 65535u : x <= 0.0f ? 0u : static_cast<u32> (x); };

    for (std::size_t i = 0; i < pixels.size(); ++i)
    {
        const auto place = places[i];
        u32 lit = 0;
        if (place < width16)
            lit = place < peak16 ? in + times (65535u - in, ease (along (static_cast<float> (place) * inScale)))
                                 : 65535u - times (65535u - out, ease (along (static_cast<float> (place - peak16) * outScale)));
        const u32 inside = 65535u - ease (along ((layout.leds[i].radius - value (radiusCutoff)) * radiusScale));
        pixels[i] = fromPalette (colors[i], times (times (lit, bright), inside));
    }
}

} // namespace tubarig
