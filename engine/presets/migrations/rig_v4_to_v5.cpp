// SPDX-License-Identifier: GPL-2.0-or-later
#include "RigMigrations.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <set>
#include <string>

namespace tubarig::presets
{

namespace
{
yup::DynamicObject* propertiesOf (const yup::var& tree) { return tree.getProperty ("properties", {}).getDynamicObject(); }

constexpr double offDb = -60.0;  // a Dry thru or Delay send at or below this is off
constexpr double trimMin = -24.0, trimMax = 24.0;

double toDb (double gain) { return gain > 0.0 ? 20.0 * std::log10 (gain) : offDb; }

/** A node's Param children. */
struct Params
{
    yup::var node;

    yup::Array<yup::var>* children()
    {
        auto* c = node.getProperty ("children", {}).getArray();
        if (c == nullptr)
        {
            node.getDynamicObject()->setProperty ("children", yup::Array<yup::var>());
            c = node.getProperty ("children", {}).getArray();
        }
        return c;
    }

    yup::DynamicObject* find (const char* id)
    {
        for (auto& child : *children())
            if (auto* p = propertiesOf (child); p != nullptr && child.getProperty ("type", {}).toString() == "Param" && p->getProperty ("id").toString() == id)
                return p;
        return nullptr;
    }

    double get (const char* id, double def)
    {
        auto* p = find (id);
        return p != nullptr ? static_cast<double> (p->getProperty ("value")) : def;
    }

    void set (const char* id, double value)
    {
        if (auto* p = find (id))
        {
            p->setProperty ("value", value);
            return;
        }
        auto param = std::make_unique<yup::DynamicObject>();
        auto pp = std::make_unique<yup::DynamicObject>();
        pp->setProperty ("id", id);
        pp->setProperty ("value", value);
        param->setProperty ("type", "Param");
        param->setProperty ("properties", yup::var (pp.release()));
        children()->add (yup::var (param.release()));
    }

    /** Sets `id` only if it moves (so untouched defaults stay unwritten). */
    void change (const char* id, double from, double to)
    {
        if (std::abs (to - from) > 1.0e-9)
            set (id, to);
    }

    void remove (const char* id)
    {
        auto* c = children();
        for (int i = c->size(); --i >= 0;)
            if (auto* p = propertiesOf (c->getReference (i)); p != nullptr && c->getReference (i).getProperty ("type", {}).toString() == "Param"
                                                                && p->getProperty ("id").toString() == id)
                c->remove (i);
    }
};

/** Puts `db` of extra wet gain into a level param clamped to lo..hi; what doesn't fit goes into
    trim_out (which now acts on the wet outlet only). */
void addWetGain (Params& p, const char* id, double def, double lo, double hi, double db)
{
    const double was = p.get (id, def);
    const double wanted = was + db;
    const double kept = std::clamp (wanted, lo, hi);
    p.change (id, was, kept);
    if (const double rest = wanted - kept; std::abs (rest) > 1.0e-9)
    {
        const double trim = p.get ("trim_out", 0.0);
        p.change ("trim_out", trim, std::clamp (trim + rest, trimMin, trimMax));
    }
}

/** Converts a dry/wet block's params; false if its wet is silent (then it gets no wet cord). */
bool convertParams (Params& p, const std::string& type, const std::string& variant)
{
    const double trim = p.get ("trim_out", 0.0);
    if (type == "Delay" || type == "Granular")
    {
        // mix (dry at unity up to 50 %, wet at unity from 50 %) becomes the wet outlet's level
        const double mix = std::clamp (p.get ("mix", type == "Granular" ? 50.0 : 35.0), 0.0, 100.0) * 0.01;
        p.remove ("mix");
        const double wet = std::min (1.0, 2.0 * mix);
        if (wet <= 0.0)
            return false;
        const double wanted = trim + toDb (wet);
        p.change ("trim_out", trim, std::max (trimMin, wanted));
        if (wanted < trimMin)
            p.set ("delay_send", std::max (offDb, wanted - trimMin));
        return true;
    }

    // Octaver: the dry outlet has no trim, so the old trim_out moves into Dry thru
    if (variant == "Sideband growl" || variant == "Octave-up fuzz")
    {
        const bool growl = variant == "Sideband growl";
        const char* amount = growl ? "blend" : "mix";
        const char* output = growl ? "out_gain_db" : "output_db";
        const double b = std::clamp (p.get (amount, growl ? 80.0 : 100.0), 0.0, 100.0) * 0.01;
        const double out = p.get (output, 0.0);
        p.remove (amount);
        p.set ("dry_db", b >= 1.0 ? offDb : std::clamp (toDb (1.0 - b) + out + trim, offDb, 0.0));
        if (b <= 0.0)
            return false;
        addWetGain (p, output, 0.0, growl ? -24.0 : -36.0, 12.0, toDb (b));
        return true;
    }

    // Sub (the default variant): the dry was already its own level, now -60..0 dB
    const double dry = p.get ("dry_db", 0.0);
    p.change ("dry_db", dry, dry <= offDb + 0.05 ? offDb : std::clamp (dry + trim, offDb, 0.0));
    return true;
}
} // namespace

// v5 gives every block with a dry and a wet the same two outlets: port 0 `dry` (left), port 1
// the wet (right).
// - Stutter and Looper (both variants) had them the other way round: their cords swap ports.
// - Delay (every variant), Granular and Octaver (every variant) had one outlet carrying dry +
//   wet. Each cord from it now comes from both outlets (to the same inlet), so the sum is what
//   played before. Their mix knobs go: Delay / Granular `mix` becomes the wet level (trim_out,
//   which now acts on the wet outlet only; below -24 dB the rest goes into the new Delay send);
//   Octave-up fuzz's `mix` and Sideband growl's `blend` become Dry thru and the wet's Output
//   level; old trims move into Dry thru (the dry outlet has no trim). A wet at zero gets no
//   wet cord. Exact for Octavers and for Delay / Granular mixes up to 50 % with no trim_out;
//   above 50 % the dry used to dip (to silence at 100 %) and now stays at unity.
yup::Result rigV4ToV5 (yup::DynamicObject& root)
{
    const auto rig = root.getProperty ("rig");  // missing: the reader reports it
    auto* children = rig.getProperty ("children", {}).getArray();
    if (children == nullptr)
        return yup::Result::ok();

    std::set<std::string> swapped, doubled, dryOnly;
    for (auto& node : *children)
    {
        auto* props = propertiesOf (node);
        if (props == nullptr || node.getProperty ("type", {}).toString() != "Node")
            continue;
        const auto id = props->getProperty ("id").toString().toStdString();
        const auto type = props->getProperty ("type").toString().toStdString();
        const auto variant = props->getProperty ("variant").toString().toStdString();
        if (type == "Stutter" || type == "Looper")
            swapped.insert (id);
        else if (type == "Delay" || type == "Granular" || type == "Octaver")
        {
            Params p { node };
            (convertParams (p, type, variant) ? doubled : dryOnly).insert (id);
        }
    }

    const auto fromPortOf = [] (yup::DynamicObject& c) { return c.hasProperty ("fromPort") ? static_cast<int> (c.getProperty ("fromPort")) : 0; };
    const auto exists = [&] (const yup::String& from, int fromPort, const yup::var& to, const yup::var& toPort)
    {
        for (auto& c : *children)
            if (auto* p = propertiesOf (c); p != nullptr && c.getProperty ("type", {}).toString() == "Cord" && p->getProperty ("from").toString() == from
                                            && fromPortOf (*p) == fromPort && p->getProperty ("to").toString() == to.toString()
                                            && static_cast<int> (p->getProperty ("toPort")) == static_cast<int> (toPort))
                return true;
        return false;
    };

    for (int i = 0; i < children->size(); ++i)
    {
        const auto cord = children->getReference (i);
        auto* p = propertiesOf (cord);
        if (p == nullptr || cord.getProperty ("type", {}).toString() != "Cord")
            continue;
        const auto from = p->getProperty ("from").toString();
        const int port = fromPortOf (*p);
        if (swapped.count (from.toStdString()) != 0 && (port == 0 || port == 1))
            p->setProperty ("fromPort", 1 - port);
        else if (doubled.count (from.toStdString()) != 0 && port == 0 && ! exists (from, 1, p->getProperty ("to"), p->getProperty ("toPort")))
        {
            auto wet = std::make_unique<yup::DynamicObject>();
            auto wp = std::make_unique<yup::DynamicObject>();
            wp->setProperty ("from", from);
            wp->setProperty ("fromPort", 1);
            wp->setProperty ("to", p->getProperty ("to"));
            wp->setProperty ("toPort", p->hasProperty ("toPort") ? p->getProperty ("toPort") : yup::var (0));
            wet->setProperty ("type", "Cord");
            wet->setProperty ("properties", yup::var (wp.release()));
            children->insert (++i, yup::var (wet.release()));
        }
    }
    return yup::Result::ok();
}

} // namespace tubarig::presets
