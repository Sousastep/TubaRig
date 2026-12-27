// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "app/ui/ThemeData.h"
#include <algorithm>
#include <array>
#include <vector>

namespace tubarig::biome
{
enum class Id { pd, drafting, underpass, cutPaper, nightGarden, loom };

struct Descriptor
{
    Id id;
    const char* key;
    const char* name;
    bool available;
};

inline constexpr std::array registry {
    Descriptor { Id::pd, "pd", "PD", true },
    Descriptor { Id::drafting, "drafting", "Drafting", true },
    Descriptor { Id::underpass, "underpass", "Underpass", true },
    Descriptor { Id::cutPaper, "cut-paper", "Cut Paper", true },
    Descriptor { Id::nightGarden, "night-garden", "Night Garden", true },
    Descriptor { Id::loom, "loom", "Loom", false }
};

inline constexpr const auto& descriptors() noexcept { return registry; }

inline constexpr const char* toString (Id id) noexcept
{
    for (const auto& d : descriptors())
        if (d.id == id)
            return d.key;
    return registry.front().key;
}

inline Id fromString (const yup::String& key) noexcept
{
    for (const auto& d : descriptors())
        if (key == d.key)
            return d.id;
    return Id::pd;
}

inline constexpr bool available (Id id) noexcept
{
    for (const auto& d : descriptors())
        if (d.id == id)
            return d.available;
    return false;
}

inline constexpr Id resolveAvailable (Id id) noexcept { return available (id) ? id : Id::pd; }

struct Settings
{
    static constexpr int currentSchemaVersion = 1;
    Id id = Id::pd;
};

inline yup::String settingsToJson (Settings settings)
{
    auto obj = std::make_unique<yup::DynamicObject>();
    obj->setProperty ("schemaVersion", Settings::currentSchemaVersion);
    obj->setProperty ("biome", yup::String (toString (resolveAvailable (settings.id))));
    return yup::JSON::toString (yup::var (obj.release()), false);
}

inline Settings settingsFromJson (const yup::String& text)
{
    // YUP accepts a valid prefix and trailing commas. Parse inside an array
    // so junk or another object after the settings cannot silently succeed.
    const auto trimmed = text.trim();
    if (! trimmed.endsWith ("}") || trimmed.dropLastCharacters (1).trimEnd().endsWith (","))
        return {};
    const auto parsed = yup::JSON::parse ("[" + trimmed + "]");
    if (! parsed.isArray() || parsed.size() != 1)
        return {};
    const auto* obj = parsed[0].getDynamicObject();
    if (obj == nullptr)
        return {};
    const auto& version = obj->getProperty ("schemaVersion");
    const auto& key = obj->getProperty ("biome");
    if (! version.isInt() || static_cast<int> (version) != Settings::currentSchemaVersion || ! key.isString())
        return {};
    return { resolveAvailable (fromString (key.toString())) };
}

inline Settings loadSettingsFromDir (const yup::File& dir)
{
    const auto file = dir.getChildFile ("biome.json");
    return file.existsAsFile() ? settingsFromJson (file.loadFileAsString()) : Settings {};
}

inline bool saveSettingsToDir (const yup::File& dir, Settings settings)
{
    return dir.createDirectory().wasOk() && dir.getChildFile ("biome.json").replaceWithText (settingsToJson (settings));
}

// Opaque ARGB. In HC grid and recess collapse into the paper. Keep all labels
// in ink/detail even when the surrounding selection or error geometry is accented.
struct PaletteHex
{
    std::uint32_t paper, face, ink, detail, outline;
    std::uint32_t audio, control, mod, faded;
    std::uint32_t selection, focus, error, valid;
    std::uint32_t grid, recess, socket, idle;
    std::uint32_t meterLow, meterYellow, meterOrange;
};

inline constexpr PaletteHex paletteFor (Id id, theme::Mode mode) noexcept
{
    const auto& p = theme::paletteFor (mode);
    if (mode == theme::Mode::highContrast || id == Id::pd)
        return { p.paper, p.surface, p.ink, p.dim, p.ink, p.ink, p.dim, p.mod, p.grey,
                 p.blue, p.focus, p.red, p.green, p.paper, p.paper, p.ink, p.light,
                 p.green, p.meterYellow, p.meterOrange };

    const bool light = mode == theme::Mode::light;
    switch (id)
    {
        case Id::drafting:
            if (light)
                return { 0xfff4f6f5u, 0xffffffffu, 0xff17272eu, 0xff455d68u, 0xff354f5cu,
                         0xff234653u, 0xff405e69u, 0xffa44709u, 0xff627782u,
                         0xff0058b8u, 0xff17272eu, p.red, p.green,
                         0xffdde5e7u, 0xffdde5e7u, 0xff173944u, p.light, p.green, p.meterYellow, p.meterOrange };
            return { 0xff141b20u, 0xff1d272eu, 0xffe7f0f3u, 0xffabc0c9u, 0xffa2bbc7u,
                     0xffcadde5u, 0xffa8c4cfu, 0xffffae64u, 0xff899fa9u,
                     0xff73bfffu, 0xffe7f0f3u, p.red, p.green,
                     0xff233039u, 0xff233039u, 0xffe7f5fau, p.light, p.green, p.meterYellow, p.meterOrange };
        case Id::underpass:
            if (light)
                return { 0xffe2e5e7u, 0xfff9fafbu, 0xff19232du, 0xff50606cu, 0xff586572u,
                         0xff344856u, 0xff485c6cu, 0xffa43e13u, 0xff61717eu,
                         0xff0057c0u, 0xff19232du, p.red, p.green,
                         0xffcdd3d8u, 0xffcdd3d8u, 0xff183a50u, p.light, p.green, p.meterYellow, p.meterOrange };
            return { 0xff15171bu, 0xff30343bu, 0xfff3f5f7u, 0xffbbc4cfu, 0xffadb8c5u,
                     0xffc4d0dcu, 0xffaebfceu, 0xffffac68u, 0xff939fadu,
                     0xff7bb9ffu, 0xfff3f5f7u, p.red, p.green,
                     0xff20242au, 0xff20242au, 0xfff2f7ffu, p.light, p.green, p.meterYellow, p.meterOrange };
        // build/biome-evidence/step3-codex-review-and-specs.md §2.1: focus is ink; error, valid, idle
        // and the meters are the spec's shared ordinary-theme values
        case Id::cutPaper:
            if (light)
                return { 0xfff5efe3u, 0xfffffbf1u, 0xff282422u, 0xff584c45u, 0xff685749u,
                         0xff383038u, 0xff475368u, 0xff993a1au, 0xff74675fu,
                         0xff004eaau, 0xff282422u, 0xffa12331u, 0xff15673du,
                         0xffe5dac6u, 0xffc9b99fu, 0xff352c28u, 0xffb0b0b0u, 0xff3aa845u, 0xffe0c020u, 0xffeb8a1eu };
            return { 0xff211f25u, 0xff343038u, 0xfffff8e9u, 0xffd9cdc2u, 0xffc9b9acu,
                     0xfff1dac2u, 0xffbcbfe5u, 0xffffad73u, 0xffa79996u,
                     0xff82ccffu, 0xfffff8e9u, 0xffff969cu, 0xff67d797u,
                     0xff302b32u, 0xff151419u, 0xfffff4dcu, 0xff5a5a5au, 0xff3cc060u, 0xffe0c020u, 0xffeb8a1eu };
        case Id::nightGarden:
            if (light)
                return { 0xfff2f3e6u, 0xfffcfdf3u, 0xff152f26u, 0xff395548u, 0xff41624du,
                         0xff174d38u, 0xff35566cu, 0xff8f3548u, 0xff647467u,
                         0xff0053abu, 0xff152f26u, 0xffa12331u, 0xff15673du,
                         0xffdce5d4u, 0xffcfdcc6u, 0xff153f30u, 0xffb0b0b0u, 0xff3aa845u, 0xffe0c020u, 0xffeb8a1eu };
            return { 0xff0d1b1bu, 0xff172e2bu, 0xffeafbf1u, 0xffb0d0beu, 0xff83ab99u,
                     0xff99e3beu, 0xff9fcad8u, 0xffffc083u, 0xff819d91u,
                     0xff8ccfffu, 0xffeafbf1u, 0xffff969cu, 0xff67d797u,
                     0xff172724u, 0xff102421u, 0xffc6f6d7u, 0xff5a5a5au, 0xff3cc060u, 0xffe0c020u, 0xffeb8a1eu };
        case Id::loom:
            if (light)
                return { 0xfff2f1f7u, 0xfffdfbffu, 0xff242238u, 0xff504b68u, 0xff605979u,
                         0xff333553u, 0xff454d76u, 0xff943c23u, 0xff716c85u,
                         0xff004fb2u, 0xff242238u, 0xffa12331u, 0xff15673du,
                         0xffe2dfedu, 0xffcecbddu, 0xff302c4bu, 0xffb0b0b0u, 0xff3aa845u, 0xffe0c020u, 0xffeb8a1eu };
            return { 0xff181725u, 0xff28273cu, 0xfff7f5ffu, 0xffc8c4e6u, 0xffb0aacau,
                     0xffe2dfffu, 0xffaec8efu, 0xffffac77u, 0xff9996b2u,
                     0xff74cbffu, 0xfff7f5ffu, 0xffff969cu, 0xff67d797u,
                     0xff252336u, 0xff11111fu, 0xfff2efffu, 0xff5a5a5au, 0xff3cc060u, 0xffe0c020u, 0xffeb8a1eu };
        case Id::pd: break;
    }
    return paletteFor (Id::pd, mode);
}

// ==== Cut Paper's block categories (step3-codex-review-and-specs.md §3.1, §3.2): a presentation
//      heuristic on what a canvas box shows (its type label and port counts), never its name,
//      variant, id or current connections. No engine catalog.
enum class PaperCategory { processor = 0, source = 1, target = 2, modulator = 3, io = 4 };

inline PaperCategory paperCategory (const yup::String& label, int numInputs, int numOutputs, const std::vector<bool>& modOutputs)
{
    if (label == "Input" || label == "Output")
        return PaperCategory::io;
    if (label == "Target")
        return PaperCategory::target;
    const auto n = static_cast<std::size_t> (std::max (0, numOutputs));
    const auto count = std::min (n, modOutputs.size());
    const bool allMod = n > 0 && count == n && std::all_of (modOutputs.begin(), modOutputs.begin() + static_cast<std::ptrdiff_t> (count), [] (bool m) { return m; });
    if (allMod)
        return PaperCategory::modulator;
    if (numOutputs == 0 && numInputs > 0)
        return PaperCategory::target;
    if (numInputs == 0 && numOutputs > 0)
        return PaperCategory::source;
    return PaperCategory::processor;
}

/** A category's face fill. High Contrast: the shared HC face for all five (the silhouette tells them
    apart); the processor fill is the biome's face. */
inline constexpr std::uint32_t paperCategoryFill (PaperCategory c, theme::Mode mode) noexcept
{
    if (mode == theme::Mode::highContrast)
        return 0xff0b131du;
    const bool light = mode == theme::Mode::light;
    switch (c)
    {
        case PaperCategory::processor: return light ? 0xfffffbf1u : 0xff343038u;
        case PaperCategory::source: return light ? 0xffd9edddu : 0xff243e34u;
        case PaperCategory::target: return light ? 0xfff8dfcfu : 0xff45312du;
        case PaperCategory::modulator: return light ? 0xffe5dff4u : 0xff38304bu;
        case PaperCategory::io: return light ? 0xffd9e8f3u : 0xff283a49u;
    }
    return light ? 0xfffffbf1u : 0xff343038u;
}
} // namespace tubarig::biome
