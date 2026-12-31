// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "app/ui/ThemeData.h"
#include <algorithm>
#include <array>
#include <vector>

namespace tubarig::biome
{
enum class Id { pd, drafting, underpass, cutPaper, nightGarden, loom, mechaHud, cyberdeck, callout, blackTide, jellybean, ionKiln, mossgrove, sporeglow, clearwater };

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
    Descriptor { Id::loom, "loom", "Loom", true },
    Descriptor { Id::mechaHud, "mecha-hud", "Mecha HUD", true },
    Descriptor { Id::cyberdeck, "cyberdeck", "Cyberdeck", true },
    Descriptor { Id::callout, "callout", "Callout", true },
    Descriptor { Id::blackTide, "black-tide", "Black Tide", true },
    Descriptor { Id::jellybean, "jellybean", "Jellybean", true },
    Descriptor { Id::ionKiln, "ion-kiln", "Ion Kiln", true },
    Descriptor { Id::mossgrove, "mossgrove", "Mossgrove", true },
    Descriptor { Id::sporeglow, "sporeglow", "Sporeglow", true },
    Descriptor { Id::clearwater, "clearwater", "Clearwater", true }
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

/** The available biome `step` places on from `id` in registry order, wrapping round at the ends. */
inline constexpr Id neighbour (Id id, int step) noexcept
{
    constexpr int count = static_cast<int> (registry.size());
    int at = 0;
    for (int i = 0; i < count; ++i)
        if (registry[static_cast<std::size_t> (i)].id == id)
            at = i;
    const int direction = step < 0 ? count - 1 : 1;
    for (int left = step < 0 ? -step : step; left > 0; --left)
        do
            at = (at + direction) % count;
        while (! registry[static_cast<std::size_t> (at)].available);
    return registry[static_cast<std::size_t> (at)].id;
}

inline constexpr Id resolveAvailable (Id id) noexcept { return available (id) ? id : Id::pd; }

/** The biomes with translucent faces (step6-codex-glass-specs.md, and Clearwater): labels sit on a
    protected coat, and a covered cable shows through it. */
inline constexpr bool isGlass (Id id) noexcept
{
    return id == Id::blackTide || id == Id::jellybean || id == Id::ionKiln || id == Id::clearwater;
}

/** The three living biomes (step7-codex-living-specs.md): slow native motion on one clock and
    detail that emerges with the zoom. */
inline constexpr bool isLiving (Id id) noexcept
{
    return id == Id::mossgrove || id == Id::sporeglow || id == Id::clearwater;
}

/** In High Contrast: solid (never alpha-faded) flash feedback. */
inline constexpr bool solidHcFlashes (Id id) noexcept { return isGlass (id) || isLiving (id); }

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
        case Id::mechaHud:
            if (light)
                return { 0xffe8eee9u, 0xfff9fcf7u, 0xff112e29u, 0xff35544eu, 0xff41645cu,
                         0xff164339u, 0xff275873u, 0xff8c4215u, 0xff63766fu,
                         0xff005d58u, 0xff112e29u, 0xff9c2426u, 0xff11613du,
                         0xffd3dfd7u, 0xffc1d2cbu, 0xff16372eu, 0xff71847au,
                         0xff248647u, 0xffc89608u, 0xffc45a12u };
            return { 0xff0b181bu, 0xff12282au, 0xffe1fff1u, 0xffa2d6c7u, 0xff76b6aau,
                     0xffc2ffdfu, 0xff88cde9u, 0xffffb068u, 0xff819c97u,
                     0xff43f8cdu, 0xffe1fff1u, 0xffff9286u, 0xff6eeb95u,
                     0xff142527u, 0xff071315u, 0xffd5fff2u, 0xff638f87u,
                     0xff43ce86u, 0xfff2d762u, 0xfff69245u };
        case Id::cyberdeck:
            if (light)
                return { 0xffeeeaf1u, 0xfffffaffu, 0xff24152fu, 0xff574063u, 0xff553565u,
                         0xff34184bu, 0xff21577cu, 0xff922267u, 0xff786b80u,
                         0xff6522abu, 0xff24152fu, 0xffa31838u, 0xff166047u,
                         0xffded6e4u, 0xffcbbdd7u, 0xff301339u, 0xff87788du,
                         0xff239565u, 0xffd09e10u, 0xffe36c26u };
            return { 0xff130f1cu, 0xff251b32u, 0xfffff6ebu, 0xffd9b9deu, 0xffb197c0u,
                     0xffffd474u, 0xff70dbefu, 0xffff84c5u, 0xffa18ea9u,
                     0xffffe047u, 0xfffff6ebu, 0xffff8d98u, 0xff66edbcu,
                     0xff21172au, 0xff09070eu, 0xfffff0bdu, 0xff94789du,
                     0xff55dc9du, 0xffffda41u, 0xffff883fu };
        case Id::callout:
            if (light)
                return { 0xffe9f3fau, 0xffffffffu, 0xff0d2e50u, 0xff335773u, 0xff3c6a8eu,
                         0xff114975u, 0xff04617eu, 0xff7341a4u, 0xff647c90u,
                         0xff0050adu, 0xff0d2e50u, 0xffa22738u, 0xff006248u,
                         0xffd9e9f4u, 0xffc5dfefu, 0xff143858u, 0xff738899u,
                         0xff188c64u, 0xffd69d1eu, 0xffe4691du };
            return { 0xff071729u, 0xff102b43u, 0xfff0fbffu, 0xffb4d8f4u, 0xff70bde6u,
                     0xffc0e8ffu, 0xff63d9ffu, 0xffd3adffu, 0xff809fb7u,
                     0xff6cefffu, 0xfff0fbffu, 0xffff9da4u, 0xff73f4cbu,
                     0xff11263cu, 0xff061320u, 0xffe3faffu, 0xff789cb9u,
                     0xff45ddb2u, 0xffffd558u, 0xffff9258u };
        // build/biome-evidence/step6-codex-glass-specs.md "Color master" (opaque; the glass alpha
        // is applied only when painting)
        case Id::blackTide:
            if (light)
                return { 0xffe3eff2u, 0xfff4ffffu, 0xff092431u, 0xff294754u, 0xff326576u,
                         0xff006575u, 0xff3d5291u, 0xff7033a1u, 0xff586f80u,
                         0xff0053acu, 0xff092431u, 0xff961f42u, 0xff006344u,
                         0xffc7e0e6u, 0xffb5d4dau, 0xff063446u, 0xff698493u,
                         0xff269e68u, 0xffd5b522u, 0xffe57427u };
            return { 0xff050d19u, 0xff0c2030u, 0xfff1ffffu, 0xffbfe8f0u, 0xff6cb9cdu,
                     0xff54f6ebu, 0xff90baffu, 0xffcc97ffu, 0xff81a2bbu,
                     0xff60dfffu, 0xfff1ffffu, 0xffffa8bcu, 0xff75edc1u,
                     0xff102030u, 0xff020813u, 0xffd4fffau, 0xff617586u,
                     0xff43d78eu, 0xfff6cd4eu, 0xffff9041u };
        case Id::jellybean:
            if (light)
                return { 0xffffe9ddu, 0xfffff6efu, 0xff401030u, 0xff603055u, 0xff974664u,
                         0xffb30052u, 0xff893881u, 0xff155c69u, 0xff885665u,
                         0xff78209au, 0xff401030u, 0xff991433u, 0xff006142u,
                         0xfff6d3cbu, 0xffeec4c0u, 0xff6a204bu, 0xffa26874u,
                         0xff32b572u, 0xffedbd21u, 0xfff4762bu };
            return { 0xff220c26u, 0xff371331u, 0xfffff9edu, 0xffffd5e4u, 0xffed82b6u,
                     0xffff659bu, 0xffffb054u, 0xff73fadcu, 0xffc78aa5u,
                     0xffffd44fu, 0xfffff9edu, 0xffffaf9du, 0xff79f7bdu,
                     0xff35112cu, 0xff16091bu, 0xffffe7bdu, 0xff94607fu,
                     0xff67e9a6u, 0xfff4db41u, 0xffff8641u };
        case Id::ionKiln:
            if (light)
                return { 0xffecefe5u, 0xfff9ffebu, 0xff1a291au, 0xff354a30u, 0xff466736u,
                         0xff426600u, 0xff075a60u, 0xff964000u, 0xff63705cu,
                         0xff894100u, 0xff1a291au, 0xff99281cu, 0xff005c39u,
                         0xffd6dfcau, 0xffbdcebau, 0xff283e20u, 0xff718069u,
                         0xff59b337u, 0xffd9bb27u, 0xffed7625u };
            return { 0xff101612u, 0xff1b261bu, 0xfffbffe7u, 0xffd9efb7u, 0xffb8d17du,
                     0xffcaff40u, 0xff82e6cbu, 0xffffa545u, 0xff9dad91u,
                     0xffffc65eu, 0xfffbffe7u, 0xffffb29cu, 0xff8af6b9u,
                     0xff212c1eu, 0xff080e0bu, 0xffe4ffa7u, 0xff75836bu,
                     0xff94e443u, 0xfffadd42u, 0xffff8332u };
        // build/biome-evidence/step7-living/step7-codex-living-specs.md "PaletteHex and paletteFor"
        case Id::mossgrove:
            if (light)
                return { 0xffecf1cdu, 0xfffff3cbu, 0xff28200eu, 0xff514528u, 0xff704324u,
                         0xff14602bu, 0xff245664u, 0xff8e3042u, 0xff756647u,
                         0xff0049a0u, 0xff28200eu, 0xff961e29u, 0xff126230u,
                         0xffcfdb9eu, 0xffe8c786u, 0xff352610u, 0xff7a7845u,
                         0xff328635u, 0xffd39d14u, 0xffeb741bu };
            return { 0xff192411u, 0xff302011u, 0xfffff8d7u, 0xffe7d69fu, 0xffda974cu,
                     0xffbbec43u, 0xff64f1b6u, 0xffffb66bu, 0xffa59c72u,
                     0xff78dfffu, 0xfffff8d7u, 0xffff9a8cu, 0xff9ded72u,
                     0xff2b3916u, 0xff492909u, 0xfffff9a1u, 0xff817447u,
                     0xff83d841u, 0xffffdb37u, 0xffff8729u };
        case Id::sporeglow:
            if (light)
                return { 0xfff3e5ffu, 0xfffff5fdu, 0xff2e103du, 0xff5d346bu, 0xff893ba1u,
                         0xffa11371u, 0xff00636bu, 0xff4d32aau, 0xff816287u,
                         0xff4726b8u, 0xff2e103du, 0xff9b183fu, 0xff006253u,
                         0xffe5cbf9u, 0xffedc9efu, 0xff461351u, 0xff916990u,
                         0xff0aab91u, 0xffdfb33au, 0xfff9793au };
            return { 0xff1e0d32u, 0xff311245u, 0xfffff4ffu, 0xffe9c1ffu, 0xffed83ffu,
                     0xffff78cfu, 0xff66f1eeu, 0xffb89bffu, 0xffb58ec7u,
                     0xff61fff2u, 0xfffff4ffu, 0xffff9c9bu, 0xff8df9bfu,
                     0xff391850u, 0xff4c1b65u, 0xffffcdf7u, 0xff896497u,
                     0xff46e7bcu, 0xffffd255u, 0xffff8049u };
        case Id::clearwater:
            if (light)
                return { 0xffccf5f4u, 0xffefffffu, 0xff042744u, 0xff144369u, 0xff006387u,
                         0xff00657eu, 0xff164aabu, 0xff763384u, 0xff4b7488u,
                         0xff003d99u, 0xff042744u, 0xff901636u, 0xff005d40u,
                         0xff99e2ecu, 0xff91dfe7u, 0xff043f69u, 0xff487a91u,
                         0xff15a67cu, 0xffe2b824u, 0xfff5812fu };
            return { 0xff00334eu, 0xff00283bu, 0xfff5ffffu, 0xffbdf6ffu, 0xff51e8ffu,
                     0xff39fff1u, 0xff8ecaffu, 0xffffd77au, 0xff78afbfu,
                     0xfffff092u, 0xfff5ffffu, 0xffffbab9u, 0xff91ffd1u,
                     0xff004464u, 0xff004664u, 0xffebffffu, 0xff519eb9u,
                     0xff2adfbdu, 0xffffe34au, 0xffff9c43u };
        case Id::pd: break;
    }
    return paletteFor (Id::pd, mode);
}

// ==== The panels around the canvas (sidebars, toolbar, Perform view, windows)

/** `amount` (0..1) of `b` in `a`, opaque. */
inline constexpr std::uint32_t mixed (std::uint32_t a, std::uint32_t b, double amount) noexcept
{
    std::uint32_t out = 0xff000000u;
    for (int shift = 0; shift <= 16; shift += 8)
    {
        const double from = (a >> shift) & 0xffu, to = (b >> shift) & 0xffu;
        out |= static_cast<std::uint32_t> (from + (to - from) * amount + 0.5) << shift;
    }
    return out;
}

/** The panels' colours for a biome: flat, on the colour of its boxes, so they stand apart from the
    canvas; text in its ink, borders in its quieter outline, one accent. PD and High Contrast keep
    the theme's own. */
inline constexpr theme::PaletteHex panelPalette (Id id, theme::Mode mode) noexcept
{
    auto t = theme::paletteFor (mode);
    if (mode == theme::Mode::highContrast || id == Id::pd)
        return t;
    const auto p = paletteFor (id, mode);
    t.paper = p.paper;
    t.surface = p.face;
    t.ink = p.ink;
    t.invertedInk = p.paper;
    t.dim = p.detail;
    t.grey = p.faded;
    t.light = p.idle;
    t.faint = mixed (p.face, p.ink, 0.10);
    t.fill = mixed (p.face, p.outline, 0.30);
    t.focus = p.selection;
    t.blue = p.selection;
    // Drafting and Underpass have the theme's red and green, too weak as text here: the other
    // biomes' shared ones instead
    const bool light = mode == theme::Mode::light, weak = id == Id::drafting || id == Id::underpass;
    t.red = ! weak ? p.error : light ? 0xffa12331u : 0xffff969cu;
    t.green = ! weak ? p.valid : light ? 0xff15673du : 0xff67d797u;
    t.mod = p.mod;
    t.meterYellow = p.meterYellow;
    t.meterOrange = p.meterOrange;
    t.line = p.outline;
    return t;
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
