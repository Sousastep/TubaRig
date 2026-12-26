// SPDX-License-Identifier: GPL-2.0-or-later
#include "RigMigrations.h"

#include <memory>

namespace tubarig::presets
{

namespace
{
yup::DynamicObject* propertiesOf (const yup::var& tree) { return tree.getProperty ("properties", {}).getDynamicObject(); }

yup::var object (const char* type, std::initializer_list<std::pair<const char*, yup::var>> properties)
{
    auto p = std::make_unique<yup::DynamicObject>();
    for (const auto& [key, value] : properties)
        p->setProperty (key, value);
    auto o = std::make_unique<yup::DynamicObject>();
    o->setProperty ("type", type);
    o->setProperty ("properties", yup::var (p.release()));
    o->setProperty ("children", yup::Array<yup::var>());
    return yup::var (o.release());
}
} // namespace

const char* drumSamplerPadSuffix (int pad)
{
    static const char* const suffixes[] = { "", " snare", " clap", " tom" };
    return suffixes[pad];
}

// v12: the four-pad Drum Sampler becomes four Samplers. The kick keeps the block's id (and its
// `kick` outlet, now `env`); the others get the id with their pad's name after it, which is how the
// bindings' own migration (v2 to v3) finds them. The factory samples are gone from TubaRig: a pad
// on one plays the built-in sound of its kind.
yup::Result rigV11ToV12 (yup::DynamicObject& root)
{
    auto* children = root.getProperty ("rig").getProperty ("children", {}).getArray();
    if (children == nullptr)
        return yup::Result::ok();

    static const char* const names[] = { "Kick", "Snare", "Clap", "Tom" };
    static const char* const sounds[] = { "builtin:kick", "builtin:snare", "builtin:clap", "builtin:tom" };
    yup::StringArray split;
    yup::Array<yup::var> out;
    for (const auto& child : *children)
    {
        const auto* props = propertiesOf (child);
        if (props == nullptr || child.getProperty ("type", {}).toString() != "Node" || props->getProperty ("type").toString() != "Drum Sampler")
        {
            out.add (child);
            continue;
        }
        const auto id = props->getProperty ("id").toString(), name = props->getProperty ("name").toString();
        split.add (id);
        for (int pad = 0; pad < 4; ++pad)
        {
            auto node = object ("Node", { { "id", id + drumSamplerPadSuffix (pad) },
                                          { "type", "Sampler" },
                                          { "variant", "" },
                                          { "x", static_cast<double> (props->getProperty ("x")) + 130.0 * pad },
                                          { "y", static_cast<double> (props->getProperty ("y")) },
                                          { "name", name.isEmpty() ? yup::String (names[pad]) : name + " " + yup::String (names[pad]).toLowerCase() } });
            auto* kept = node.getProperty ("children", {}).getArray();
            const auto own = "pad" + yup::String (pad + 1);
            yup::String sample = sounds[pad];
            bool modeSet = false;
            if (const auto* values = child.getProperty ("children", {}).getArray())
                for (const auto& v : *values)
                {
                    const auto* p = propertiesOf (v);
                    if (p == nullptr)
                        continue;
                    const auto key = p->getProperty ("id").toString();
                    if (v.getProperty ("type", {}).toString() == "File")
                    {
                        const auto path = p->getProperty ("path").toString();
                        if (key == own && path.isNotEmpty() && ! path.startsWith ("builtin:") && ! path.startsWith ("factory:"))
                            sample = path;
                    }
                    else if (key == own || key.startsWith (own + "_"))
                    {
                        const auto newKey = key == own ? yup::String ("pad") : key.substring (own.length() + 1);
                        modeSet = modeSet || newKey == "mode";
                        kept->add (object ("Param", { { "id", newKey }, { "value", p->getProperty ("value") } }));
                    }
                    else if (! key.startsWith ("pad"))  // trims and bypass: each of them
                        kept->add (object ("Param", { { "id", key }, { "value", p->getProperty ("value") } }));
                }
            if (pad == 2 && ! modeSet)  // the clap's default was Overlap
                kept->add (object ("Param", { { "id", "mode" }, { "value", 1.0 } }));
            kept->add (object ("File", { { "id", "sample" }, { "path", sample } }));
            out.add (node);
        }
    }

    // What the drums were wired to, each of them is; the kick outlet stays the kick's
    children->clear();
    for (const auto& child : out)
    {
        children->add (child);
        const auto* props = propertiesOf (child);
        if (props == nullptr || child.getProperty ("type", {}).toString() != "Cord" || static_cast<int> (props->getProperty ("fromPort")) != 0
            || ! split.contains (props->getProperty ("from").toString()))
            continue;
        for (int pad = 1; pad < 4; ++pad)
        {
            auto cord = child.clone();
            propertiesOf (cord)->setProperty ("from", props->getProperty ("from").toString() + drumSamplerPadSuffix (pad));
            children->add (cord);
        }
    }
    return yup::Result::ok();
}

} // namespace tubarig::presets
