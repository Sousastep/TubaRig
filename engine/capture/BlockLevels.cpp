// SPDX-License-Identifier: GPL-2.0-or-later
#include "BlockLevels.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace tubarig::capture
{

namespace
{
constexpr double workingDb = 0.5;
constexpr double redLight = 0.891;  // -1 dBFS: where the Gain Strip's light comes on (MeterBank)

yup::var tenth (double v) { return std::round (v * 10.0) / 10.0; }

yup::var decibels (double linear)
{
    // Two decimals: 0 dBFS and the ceilings just under it must not blur
    return linear > 1.0e-6 ? yup::var (std::round (2000.0 * std::log10 (linear)) / 100.0) : yup::var();
}

void add (BlockLevels::Meter& m, const MeterSlot::Reading& r, double seconds, int n)
{
    if (! r.fresh)
        return;
    const double peak = static_cast<double> (r.peak);
    if (peak > m.peak || m.samples == 0)
    {
        m.peak = peak;
        m.peakAt = seconds;
    }
    if (peak >= 1.0 && m.firstOver < 0.0)
        m.firstOver = seconds;
    m.sumSq += static_cast<double> (r.rms) * static_cast<double> (r.rms) * n;
    m.samples += static_cast<std::uint64_t> (n);
}

yup::var meterVar (const BlockLevels::Meter& m)
{
    auto v = yup::var (new yup::DynamicObject());
    auto* o = v.getDynamicObject();
    o->setProperty ("peak_db", decibels (m.peak));
    o->setProperty ("rms_db", decibels (m.rms()));
    if (m.peak > 1.0e-6)
        o->setProperty ("peak_at_s", tenth (m.peakAt));
    if (m.firstOver >= 0.0)
        o->setProperty ("first_over_0_db_s", tenth (m.firstOver));
    return v;
}
} // namespace

double BlockLevels::Meter::rms() const
{
    return samples > 0 ? std::sqrt (sumSq / static_cast<double> (samples)) : 0.0;
}

void BlockLevelMeter::read (const Engine& engine, double seconds, int n)
{
    const bool counts = seconds >= regionFrom && (regionTo < 0.0 || seconds < regionTo);
    for (const auto& view : engine.getNodes())
    {
        // Outside the region too: taking a reading is what starts the next one
        auto& node = *view.node;
        const auto in = node.getInputMeter().take();
        const auto out = node.getOutputMeter().take();
        const double reduction = static_cast<double> (node.takeGainReductionDb());
        if (! counts)
            continue;

        const auto [it, added] = index.try_emplace (view.id, blocks.size());
        if (added)
            blocks.emplace_back();
        auto& b = blocks[it->second];
        const auto& info = node.getInfo();
        if (added)
        {
            b.id = view.id;
            b.type = info.type;
        }
        if (const std::string variant = info.variant; ! variant.empty() && std::find (b.variants.begin(), b.variants.end(), variant) == b.variants.end())
            b.variants.push_back (variant);
        b.modulator = info.modMeter || (! info.outputs.empty() && info.outputs[0].kind == PortKind::mod);
        add (b.in, in, seconds, n);
        add (b.out, out, seconds, n);
        if (reduction >= 0.0)
        {
            const auto samples = static_cast<std::uint64_t> (n);
            b.dynamics = true;
            b.maxReductionDb = std::max (b.maxReductionDb, reduction);
            b.reductionSum += reduction * n;
            b.reductionSamples += samples;
            b.workingSamples += reduction >= workingDb ? samples : 0;
        }
    }
}

std::vector<BlockLevels> BlockLevelMeter::take()
{
    index.clear();
    return std::exchange (blocks, {});
}

yup::var toVar (const std::vector<BlockLevels>& blocks)
{
    yup::Array<yup::var> list, over, red;
    for (const auto& b : blocks)
    {
        auto v = yup::var (new yup::DynamicObject());
        auto* o = v.getDynamicObject();
        o->setProperty ("id", yup::String (b.id));
        if (! b.name.empty())
            o->setProperty ("name", yup::String (b.name));
        o->setProperty ("type", yup::String (b.type));
        if (! b.variants.empty())
        {
            yup::String all;
            for (const auto& variant : b.variants)
                all += (all.isEmpty() ? "" : " -> ") + yup::String (variant);
            o->setProperty ("variant", all);
        }
        if (b.in.samples > 0)
            o->setProperty ("in", meterVar (b.in));
        if (b.modulator)
        {
            if (b.out.samples > 0)
                o->setProperty ("highest_value", std::round (b.out.peak * 1000.0) / 1000.0);
        }
        else if (b.out.samples > 0)
        {
            o->setProperty ("out", meterVar (b.out));
        }
        if (b.dynamics)
        {
            auto g = yup::var (new yup::DynamicObject());
            auto* r = g.getDynamicObject();
            const double samples = static_cast<double> (std::max<std::uint64_t> (1, b.reductionSamples));
            r->setProperty ("max_db", tenth (b.maxReductionDb));
            r->setProperty ("mean_db", tenth (b.reductionSum / samples));
            r->setProperty ("working_percent", tenth (100.0 * static_cast<double> (b.workingSamples) / samples));
            o->setProperty ("gain_reduction", g);
        }
        list.add (v);

        const double peak = b.modulator ? b.in.peak : std::max (b.in.peak, b.out.peak);
        if (peak >= 1.0)
            over.add (yup::String (b.id));
        if (peak > redLight)
            red.add (yup::String (b.id));
    }
    auto result = yup::var (new yup::DynamicObject());
    auto* o = result.getDynamicObject();
    o->setProperty ("over_0_db", over);
    o->setProperty ("red_light", red);
    o->setProperty ("blocks", list);
    return result;
}

} // namespace tubarig::capture
