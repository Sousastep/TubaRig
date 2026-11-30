// SPDX-License-Identifier: GPL-2.0-or-later
#include "BlockMeterStrip.h"

#include <cmath>

namespace tubarig
{

namespace
{
constexpr int holdFrames = 90;  // 1.5 s at 60 Hz

float meterFill (float peak) noexcept
{
    const float db = peak > 1.0e-6f ? 20.0f * std::log10 (peak) : -120.0f;
    return std::clamp ((db + 60.0f) / 60.0f, 0.0f, 1.0f);
}

void decayInto (float reading, float& value, float& hold, int& holdCount) noexcept
{
    value = std::max (reading, value * 0.85f);
    if (reading >= hold) { hold = reading; holdCount = holdFrames; }
    else if (--holdCount <= 0) hold = value;
}
} // namespace

BlockMeterStrip::BlockMeterStrip (Engine& e)
    : engine (e)
{
}

void BlockMeterStrip::update()
{
    const auto views = engine.getNodes();

    bool changed = views.size() != rows.size();
    for (std::size_t i = 0; ! changed && i < views.size(); ++i)
        changed = views[i].node != rows[i].node;

    if (changed)
    {
        rows.clear();
        for (const auto& v : views)
            rows.push_back ({ v.id, v.node->getInfo().type, v.node });
    }

    for (auto& r : rows)
    {
        const auto in = r.node->getInputMeter().take();
        const auto out = r.node->getOutputMeter().take();
        decayInto (in.peak, r.in, r.inHold, r.inHoldFrames);
        decayInto (out.peak, r.out, r.outHold, r.outHoldFrames);
        r.clipped = in.clipped || out.clipped;
    }
}

void BlockMeterStrip::paint (yup::Graphics& g)
{
    const yup::Color ink (0xff000000), red (0xffd02020);
    const auto font = yup::ApplicationTheme::getGlobalTheme()->getDefaultFont().withHeight (11.0f);

    auto area = getLocalBounds().reduced (8.0f, 4.0f);
    const float w = rows.empty() ? 0.0f : std::min (160.0f, area.getWidth() / static_cast<float> (rows.size()));

    for (const auto& r : rows)
    {
        auto cell = area.removeFromLeft (w).reduced (4.0f, 0.0f);
        g.setFillColor (ink);
        g.fillFittedText (yup::String (r.id) + " (" + yup::String (r.type) + ")", font, cell.removeFromTop (14.0f), yup::Justification::centerLeft);

        for (const auto [value, hold] : { std::pair { r.in, r.inHold }, std::pair { r.out, r.outHold } })
        {
            auto bar = cell.removeFromTop (8.0f);
            cell.removeFromTop (3.0f);
            g.setFillColor (r.clipped ? red : ink);
            g.fillRect (bar.getX(), bar.getY(), bar.getWidth() * meterFill (value), bar.getHeight());
            g.fillRect (bar.getX() + bar.getWidth() * meterFill (hold) - 1.0f, bar.getY(), 1.0f, bar.getHeight());
            g.setStrokeWidth (1.0f);
            g.setStrokeColor (ink);
            g.strokeRect (bar);
        }
    }
}

void BlockMeterStrip::mouseDown (const yup::MouseEvent&)
{
    for (auto& r : rows)
    {
        r.node->getInputMeter().clearClip();
        r.node->getOutputMeter().clearClip();
    }
}

} // namespace tubarig
