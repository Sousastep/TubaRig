// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <string_view>

namespace tubarig
{

/** How the UI maps a parameter's range (the audio side always sees plain values). */
enum class Taper { linear, logarithmic, decibels, integer, toggle };

/** How the block smooths the parameter (PLAN.md rule 2). */
enum class SmoothMode { none, linear, multiplicative };

/** Static description of one parameter. Strings are literals: specs live for the program. */
struct ParamSpec
{
    const char* id;        // stable, used by bindings and presets: "gain_db"
    const char* name;      // UI label
    float min, max, def;
    Taper taper = Taper::linear;
    const char* unit = "";
    SmoothMode smooth = SmoothMode::linear;
    float smoothMs = 20.0f;
    const char* role = "";  // role tag: variants of a family share values by role
    const char* choices = nullptr;  // integer params: "A|B|C", the names of min, min + 1, ...
    const char* description = "";   // what it does, for the inspector's hover help (else from BlockDescriptions)
};

/** The name of an integer param's value from its `choices`, or "" if it has none. */
inline std::string_view choiceName (const ParamSpec& s, float v) noexcept
{
    if (s.choices == nullptr)
        return {};
    std::string_view all (s.choices);
    for (int k = static_cast<int> (std::lround (v - s.min)); k > 0; --k)
    {
        const auto bar = all.find ('|');
        if (bar == std::string_view::npos)
            return {};
        all.remove_prefix (bar + 1);
    }
    return all.substr (0, all.find ('|'));
}

/** A parameter's live target value. Written by the UI or bindings, read by the audio thread. */
struct ParamState
{
    std::atomic<float> target { 0.0f };
};

/** A parameter value as a 0..1 position along its taper (log for logarithmic), and back.
    Used by the inspector and by normalized/relative binding targets. */
inline float toNormalized (const ParamSpec& s, float v) noexcept
{
    if (s.max <= s.min)
        return 0.0f;
    if (s.taper == Taper::logarithmic && s.min > 0.0f)
        return std::clamp (std::log (std::max (v, s.min) / s.min) / std::log (s.max / s.min), 0.0f, 1.0f);
    return std::clamp ((v - s.min) / (s.max - s.min), 0.0f, 1.0f);
}

inline float fromNormalized (const ParamSpec& s, float t) noexcept
{
    t = std::clamp (t, 0.0f, 1.0f);
    switch (s.taper)
    {
        case Taper::logarithmic: return s.min > 0.0f ? s.min * std::pow (s.max / s.min, t) : s.min + t * (s.max - s.min);
        case Taper::integer: return std::round (s.min + t * (s.max - s.min));
        case Taper::toggle: return t >= 0.5f ? s.max : s.min;
        case Taper::linear:
        case Taper::decibels: break;
    }
    return s.min + t * (s.max - s.min);
}

inline float dbToGain (float db) noexcept { return db <= -100.0f ? 0.0f : std::pow (10.0f, db * 0.05f); }
inline float gainToDb (float gain) noexcept { return gain <= 1.0e-5f ? -100.0f : 20.0f * std::log10 (gain); }

/** Linear ramp to a target over a fixed time. Real-time safe. */
class LinearSmoother
{
public:
    void prepare (double sampleRate, float timeMs) noexcept
    {
        rampSamples = std::max (1, static_cast<int> (sampleRate * static_cast<double> (timeMs) * 0.001));
    }

    void reset (float value) noexcept
    {
        current = targetValue = value;
        remaining = 0;
    }

    void setTarget (float value) noexcept
    {
        if (value == targetValue)
            return;
        targetValue = value;
        remaining = rampSamples;
        step = (targetValue - current) / static_cast<float> (rampSamples);
    }

    float next() noexcept
    {
        if (remaining <= 0)
            return current;
        current = (--remaining == 0) ? targetValue : current + step;
        return current;
    }

    bool isSmoothing() const noexcept { return remaining > 0; }
    float getCurrent() const noexcept { return current; }
    float getTarget() const noexcept { return targetValue; }

private:
    float current = 0.0f, targetValue = 0.0f, step = 0.0f;
    int rampSamples = 1, remaining = 0;
};

} // namespace tubarig
