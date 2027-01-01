// SPDX-License-Identifier: GPL-2.0-or-later
#include "VisualBlocks.h"

#include "engine/visuals/SceneBlocks.h"
#include "engine/visuals/VisualTap.h"

#include <algorithm>
#include <cmath>
#include <iterator>

namespace tubarig
{

namespace
{
using P = PortType;
using K = SettingSpec::Kind;

#define TUBARIG_BINDING_INFO(...)                        \
    const BindingBlockInfo& info() const override        \
    {                                                    \
        static const BindingBlockInfo i { __VA_ARGS__ }; \
        return i;                                        \
    }

template <typename T>
BindingRegistry::Entry entry()
{
    static const std::string type = T().info().type;
    return { type.c_str(), [] { return std::make_shared<T>(); } };
}

/** The index of `text` in "a|b|c"; -1 if it isn't there. */
int choiceIndex (const std::string& choices, const std::string& text)
{
    int index = 0;
    for (std::size_t from = 0;; ++index)
    {
        const auto to = choices.find ('|', from);
        if (choices.substr (from, to == std::string::npos ? to : to - from) == text)
            return index;
        if (to == std::string::npos)
            return -1;
        from = to + 1;
    }
}

//==============================================================================
/** Bindings canvas: hands a value, a gate and a trigger to the From Bindings blocks of the same
    name. Gate rises and triggers are counted, so the visuals miss none. */
class ToVisualsBlock final : public BindingBlock, public BindingVisualSource
{
public:
    TUBARIG_BINDING_INFO ("ToVisuals", { { "value", P::value }, { "gate", P::gate }, { "trigger", P::trigger } }, {},
                          { { "name", K::text, "", 0, "", true } },
                          "sends a value, gate or trigger to the visuals", "Rig")

    std::string configure (const BindingSettings& s, BlockConfig& c) const override
    {
        copyText (c.text, s.str ("name", ""));
        return {};
    }

    void tick (const BlockConfig&, const Signal* const* in, Signal*, const TickContext&) noexcept override
    {
        visual.value = in[0]->x;
        const bool on = in[1]->on();
        if (on && ! visual.gate)
            ++visual.gateRises;
        visual.gate = on;
        if (in[2]->on())
            ++visual.triggers;
    }

    const BindingVisual& getVisual() const noexcept override { return visual; }

private:
    BindingVisual visual;
};

//==============================================================================
/** The value a VFX Send in the Rig sends, 0..1. */
class FromRigBlock final : public BindingBlock
{
public:
    TUBARIG_BINDING_INFO ("FromRig", {}, { { "value", P::value } },
                          { { "node", K::node, "VFX Send", 0, "", true }, { "node_type", K::text } },
                          "a VFX Send's value, from the Rig", "Sources")

    std::string configure (const BindingSettings&, BlockConfig&) const override { return {}; }

    void tick (const BlockConfig& c, const Signal* const*, Signal* out, const TickContext& ctx) noexcept override
    {
        out[0].x = ctx.visuals != nullptr && c.source >= 0 ? ctx.visuals->slots[c.source].a : 0.0f;
    }
};

/** What the To Visuals block of the same name passes on. */
class FromBindingsBlock final : public BindingBlock
{
public:
    TUBARIG_BINDING_INFO ("FromBindings", {}, { { "value", P::value }, { "gate", P::gate }, { "trigger", P::trigger } },
                          { { "name", K::toVisuals, "", 0, "", true } },
                          "what a To Visuals block in the Bindings sends", "Sources")

    std::string configure (const BindingSettings&, BlockConfig&) const override { return {}; }

    void tick (const BlockConfig& c, const Signal* const*, Signal* out, const TickContext& ctx) noexcept override
    {
        const bool there = ctx.visuals != nullptr && c.source >= 0 && ctx.visuals->present[c.source];
        const auto slot = ctx.visuals != nullptr && c.source >= 0 ? ctx.visuals->slots[c.source] : VisualSlot {};
        const bool primed = there && known && key == c.sourceKey;
        out[0].x = slot.a;
        // A press shorter than a frame still opens the gate for one frame
        out[1].x = slot.b > 0.5f || (primed && cameSince (slot.c, rises)) ? 1.0f : 0.0f;
        out[2].x = primed && cameSince (slot.d, triggers) ? 1.0f : 0.0f;
        known = there;
        key = c.sourceKey;
        rises = slot.c;
        triggers = slot.d;
    }

private:
    /** Fewer than before: the counter started again, with a fresh block. */
    static bool cameSince (std::uint32_t now, std::uint32_t before) noexcept { return static_cast<std::int32_t> (now - before) > 0; }

    bool known = false;
    std::uint32_t key = 0, rises = 0, triggers = 0;
};

//==============================================================================
/** Every bell parameter by hand: each fixed by its setting, the ones with an inlet driven by the
    wire on it instead. Rotation and gradient also turn by themselves, in turns per bar at the
    current tempo (also while the transport stands still). */
class ManualLookBlock final : public BindingBlock
{
public:
    enum Input { brightness, radius, width, curve, divisions, rotation, gradient, hue, numInputs };
    enum Setting { rotationSpeed = numInputs, gradientSpeed, fadeIn, fadeOut, peak, pattern, hueSpan, volume, volumeSwing, saturation, numSettings };

    TUBARIG_BINDING_INFO ("ManualLook",
                          { { "brightness", P::value }, { "radius", P::value }, { "width", P::value }, { "curve", P::value },
                            { "divisions", P::value }, { "rotation", P::value }, { "gradient", P::value }, { "hue", P::value } },
                          { { "look", P::look } },
                          { { "brightness", K::number, "", 1.0f }, { "radius", K::number, "", 1.0f }, { "width", K::number, "", 0.5f }, { "curve", K::number, "", 0.0f },
                            { "divisions", K::number, "", 3.0f }, { "rotation", K::number, "", 0.0f }, { "gradient", K::number, "", 0.0f }, { "hue", K::number, "", 0.0f },
                            { "rotation_speed", K::number, "", 0.0f }, { "gradient_speed", K::number, "", 0.0f }, { "fade_in", K::number, "", 1.0f }, { "fade_out", K::number, "", 1.0f },
                            { "peak", K::number, "", 0.5f }, { "pattern", K::choice, bellPatterns, 0, "", true }, { "hue_span", K::number, "", 1.0f }, { "volume", K::number, "", 0.9f },
                            { "volume_swing", K::number, "", 0.2f }, { "saturation", K::number, "", 0.94f } },
                          "every bell parameter, fixed or driven by a wire", "Looks")

    std::string configure (const BindingSettings& s, BlockConfig& c) const override
    {
        const auto& specs = info().settings;
        static_assert (numSettings <= std::tuple_size_v<decltype (c.num)>);
        for (std::size_t i = 0; i < specs.size(); ++i)
            c.num[i] = specs[i].kind == K::number ? s.num (specs[i].key, specs[i].def) : 0.0f;
        const auto name = s.str ("pattern", specs[pattern].defaultChoice());
        const int index = choiceIndex (bellPatterns, name);
        c.num[pattern] = static_cast<float> (std::max (0, index));
        return index < 0 ? "pattern: no '" + name + "'" : std::string();
    }

    void tick (const BlockConfig& c, const Signal* const* in, Signal* out, const TickContext& ctx) noexcept override
    {
        const double bars = static_cast<double> (ctx.dt) * ctx.tempo.bpm / (60.0 * std::max (1.0, ctx.tempo.beatsPerBar));
        turned = turn (turned, bars * static_cast<double> (c.num[rotationSpeed]));
        shifted = turn (shifted, bars * static_cast<double> (c.num[gradientSpeed]));
        out[0].x = static_cast<float> (c.look);
        if (ctx.visuals == nullptr || c.look < 0)
            return;
        const auto value = [&] (Input i) { return (c.connected & (1u << i)) != 0 ? in[i]->x : c.num[i]; };
        auto& s = ctx.visuals->looks[c.look].state;
        s.brightness = value (brightness);
        s.radius = value (radius);
        s.width = value (width);
        s.curve = value (curve);
        s.divisions = value (divisions);
        s.rotation = value (rotation) + static_cast<float> (turned);
        s.gradient = value (gradient) + static_cast<float> (shifted);
        s.hue = value (hue);
        s.fadeIn = c.num[fadeIn];
        s.fadeOut = c.num[fadeOut];
        s.peak = c.num[peak];
        s.pattern = static_cast<int> (c.num[pattern]);
        s.hueSpan = c.num[hueSpan];
        s.volume = c.num[volume];
        s.volumeSwing = c.num[volumeSwing];
        s.saturation = c.num[saturation];
    }

private:
    static double turn (double phase, double by) noexcept
    {
        const double p = phase + by;
        return p - std::floor (p);
    }
    double turned = 0.0, shifted = 0.0;
};

//==============================================================================
/** The connected bell. Without a Look it is dark. */
class LedBellBlock final : public BindingBlock
{
public:
    TUBARIG_BINDING_INFO ("LedBell", { { "look", P::look }, { "index_mask", P::gate } }, {},
                          { { "on", K::choice, "on|off", 0, "", true }, { "max_brightness", K::number, "", 66.0f }, { "mask", K::choice, "angle|index" },
                            { "delay_ms", K::number, "", 0.0f }, { "usb_serial", K::text }, { "layout", K::choice, "spiral|spokes" },
                            { "strips", K::number, "", 8.0f }, { "strip_leds", K::number, "", 26.0f } },
                          "the LED bell on a USB port", "Output")

    std::string configure (const BindingSettings& s, BlockConfig& c) const override
    {
        const int on = choiceIndex ("on|off", s.str ("on", "on")), mask = choiceIndex ("angle|index", s.str ("mask", "angle"));
        c.num[0] = on == 0 ? 1.0f : 0.0f;
        c.num[1] = std::clamp (s.num ("max_brightness", 66.0f), 0.0f, 100.0f) * 0.01f;
        c.num[2] = static_cast<float> (std::max (0, mask));
        c.num[4] = 0.0f;
        c.num[3] = std::clamp (s.num ("delay_ms", 0.0f), 0.0f, maxDelayMs);
        const int layout = choiceIndex ("spiral|spokes", s.str ("layout", "spiral"));
        if (layout == 1)
            c.num[2] = 0.0f, c.num[4] = 1.0f;  // counting from the center means nothing on straight strips (PLAN_VFX §7)
        if (on < 0)
            return "on: on or off";
        if (layout < 0)
            return "layout: spiral or spokes";
        return mask < 0 ? "mask: angle or index" : "";
    }

    void tick (const BlockConfig& c, const Signal* const* in, Signal*, const TickContext& ctx) noexcept override
    {
        if (ctx.visuals == nullptr || ctx.visuals->bell == nullptr)
            return;
        auto& bell = *ctx.visuals->bell;
        bell.on = c.num[0] > 0.5f;
        bell.maximum = c.num[1];
        const bool index = (c.connected & 2u) != 0 && c.num[4] < 0.5f ? in[1]->on() : c.num[2] > 0.5f;
        bell.mask = index ? BellMask::index : BellMask::angle;
        bell.delayMs = c.num[3];
        if ((c.connected & 1u) != 0)
            bell.look = ctx.visuals->looks[in[0]->index()].state;
        else
            bell.look.brightness = 0.0f;
    }

    static constexpr float maxDelayMs = 500.0f;
};

#undef TUBARIG_BINDING_INFO

/** On both canvases. */
constexpr const char* shared[] = { "Scale", "Curve", "Smooth", "Toggle", "Latch", "ChangeWhen", "AllNew", "LongPress", "MultiTap", "Edge", "QuickRelease", "Logic", "Compare", "Select", "Menu", "Layer",
                                   "ValueGate", "GateState", "EngineInput", "Subdivision", "Clock", "ControlLFO", "LooperState", "Interval" };
} // namespace

BlockCanvas canvasOf (const std::string& type)
{
    if (std::find (std::begin (shared), std::end (shared), type) != std::end (shared))
        return BlockCanvas::both;
    for (const auto& e : VisualRegistry::entries())
        if (type == e.type)
            return BlockCanvas::visuals;
    return BlockCanvas::bindings;
}

const std::vector<BindingRegistry::Entry>& VisualRegistry::entries()
{
    static const std::vector<BindingRegistry::Entry> all = []
    {
        std::vector<BindingRegistry::Entry> v { entry<FromRigBlock>(), entry<FromBindingsBlock>(), entry<LedBellBlock>(), entry<ManualLookBlock>() };
        const auto scenes = sceneEntries();
        v.insert (v.begin() + 2, scenes.begin(), scenes.end());
        for (const auto& e : BindingRegistry::entries())
            if (std::find (std::begin (shared), std::end (shared), std::string (e.type)) != std::end (shared))
                v.push_back (e);
        return v;
    }();
    return all;
}

BindingBlockPtr VisualRegistry::create (const std::string& type)
{
    for (const auto& e : entries())
        if (type == e.type)
            return e.create();
    return nullptr;
}

BindingRegistry::Entry toVisualsEntry() { return entry<ToVisualsBlock>(); }

} // namespace tubarig
