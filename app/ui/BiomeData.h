// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "app/ui/ThemeData.h"
#include <array>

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
    Descriptor { Id::underpass, "underpass", "Underpass", false },
    Descriptor { Id::cutPaper, "cut-paper", "Cut Paper", false },
    Descriptor { Id::nightGarden, "night-garden", "Night Garden", false },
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
    if (mode == theme::Mode::highContrast || (id != Id::drafting && id != Id::underpass))
        return { p.paper, p.surface, p.ink, p.dim, p.ink, p.ink, p.dim, p.mod, p.grey,
                 p.blue, p.focus, p.red, p.green, p.paper, p.paper, p.ink, p.light,
                 p.green, p.meterYellow, p.meterOrange };

    if (id == Id::drafting)
    {
        if (mode == theme::Mode::light)
            return { 0xfff4f6f5u, 0xffffffffu, 0xff17272eu, 0xff455d68u, 0xff354f5cu,
                     0xff234653u, 0xff405e69u, 0xffa44709u, 0xff627782u,
                     0xff0058b8u, 0xff17272eu, p.red, p.green,
                     0xffdde5e7u, 0xffdde5e7u, 0xff173944u, p.light, p.green, p.meterYellow, p.meterOrange };
        return { 0xff141b20u, 0xff1d272eu, 0xffe7f0f3u, 0xffabc0c9u, 0xffa2bbc7u,
                 0xffcadde5u, 0xffa8c4cfu, 0xffffae64u, 0xff899fa9u,
                 0xff73bfffu, 0xffe7f0f3u, p.red, p.green,
                 0xff233039u, 0xff233039u, 0xffe7f5fau, p.light, p.green, p.meterYellow, p.meterOrange };
    }
    if (mode == theme::Mode::light)
        return { 0xffe2e5e7u, 0xfff9fafbu, 0xff19232du, 0xff50606cu, 0xff586572u,
                 0xff344856u, 0xff485c6cu, 0xffa43e13u, 0xff61717eu,
                 0xff0057c0u, 0xff19232du, p.red, p.green,
                 0xffcdd3d8u, 0xffcdd3d8u, 0xff183a50u, p.light, p.green, p.meterYellow, p.meterOrange };
    return { 0xff15171bu, 0xff30343bu, 0xfff3f5f7u, 0xffbbc4cfu, 0xffadb8c5u,
             0xffc4d0dcu, 0xffaebfceu, 0xffffac68u, 0xff939fadu,
             0xff7bb9ffu, 0xfff3f5f7u, p.red, p.green,
             0xff20242au, 0xff20242au, 0xfff2f7ffu, p.light, p.green, p.meterYellow, p.meterOrange };
}
} // namespace tubarig::biome
