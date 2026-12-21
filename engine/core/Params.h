// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <optional>
#include <string>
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
    bool offAtMin = false;          // the minimum means off (exact silence): shown as "-inf dB" (silentAtMin)
};

/** A level in dB whose minimum is exact silence, -inf dB (the block must make it so:
    dbToGainOrOff). */
constexpr ParamSpec silentAtMin (ParamSpec s) noexcept
{
    s.offAtMin = true;
    return s;
}

/** How near its minimum such a level counts as off (less than the Inspector can show). */
constexpr float offMarginDb = 0.05f;
constexpr bool isOff (const ParamSpec& s, float v) noexcept { return s.offAtMin && v <= s.min + offMarginDb; }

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

/** A value typed by the user (the inspector's right-click editor): a number (a trailing unit
    or other text after it is ignored: "-6 dB", "250ms"), or for a param with `choices` one of
    its names (case-insensitive). Clamped to the range; integer and toggle params are rounded.
    "-inf" is the minimum of a level that is silent there (offAtMin).
    Nothing if the text is neither. */
inline std::optional<float> parseParamValue (const ParamSpec& s, std::string_view text)
{
    while (! text.empty() && std::isspace (static_cast<unsigned char> (text.front())))
        text.remove_prefix (1);
    while (! text.empty() && std::isspace (static_cast<unsigned char> (text.back())))
        text.remove_suffix (1);
    if (text.empty())
        return std::nullopt;

    const auto lower = [] (std::string_view v)
    {
        std::string r (v);
        for (auto& c : r)
            c = static_cast<char> (std::tolower (static_cast<unsigned char> (c)));
        return r;
    };
    if (s.choices != nullptr)
    {
        const auto wanted = lower (text);
        std::string_view all (s.choices);
        for (int k = 0;; ++k)
        {
            const auto bar = all.find ('|');
            if (lower (all.substr (0, bar)) == wanted)
                return std::clamp (s.min + static_cast<float> (k), s.min, s.max);
            if (bar == std::string_view::npos)
                break;
            all.remove_prefix (bar + 1);
        }
    }
    if (s.taper == Taper::toggle)
    {
        if (const auto t = lower (text); t == "on" || t == "off")
            return t == "on" ? s.max : s.min;
    }

    const std::string str (text);
    char* end = nullptr;
    const float v = std::strtof (str.c_str(), &end);
    if (end != str.c_str() && s.offAtMin && std::isinf (v) && v < 0.0f)
        return s.min;
    if (end == str.c_str() || ! std::isfinite (v))
        return std::nullopt;
    float r = std::clamp (v, std::min (s.min, s.max), std::max (s.min, s.max));
    if (s.taper == Taper::integer)
        r = std::clamp (std::round (r), s.min, s.max);
    else if (s.taper == Taper::toggle)
        r = r >= 0.5f * (s.min + s.max) ? s.max : s.min;
    return r;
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

/** True for a parameter centred on 0 (min = -max, e.g. a DJ Filter's sweep, -100..100 %). A
    normalized binding Target maps a -1..1 input across such a parameter's whole range. */
inline bool isBipolar (const ParamSpec& s) noexcept
{
    return s.min < 0.0f && s.max > 0.0f && s.taper != Taper::logarithmic && std::abs (s.min + s.max) <= 1.0e-4f * (s.max - s.min);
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
/** The usual minimum of a level that is off (exact silence) there: Gain, Delay send, Octaver Dry
    thru, Mixer levels... Mark its ParamSpec with silentAtMin(). */
constexpr float offLevelDb = -60.0f;
inline float dbToGainOrOff (float db) noexcept { return db <= offLevelDb + offMarginDb ? 0.0f : std::pow (10.0f, db * 0.05f); }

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
