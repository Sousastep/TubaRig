// SPDX-License-Identifier: GPL-2.0-or-later
#include "BellPreview.h"
#include "app/ui/TextDraw.h"
#include "app/ui/Theme.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace tubarig
{

namespace
{
/** An LED's 0..255 is linear light, a screen's isn't: without this, dim LEDs would look off. */
std::uint8_t toScreen (std::uint8_t linear)
{
    static const auto table = []
    {
        std::array<std::uint8_t, 256> t {};
        for (std::size_t i = 0; i < t.size(); ++i)
            t[i] = static_cast<std::uint8_t> (std::lround (255.0 * std::pow (static_cast<double> (i) / 255.0, 1.0 / 2.2)));
        return t;
    }();
    return table[linear];
}
} // namespace

BellPreview::BellPreview (RigSession& s)
    : session (s)
{
}

void BellPreview::readLayout()
{
    const auto& tree = session.getVisuals().getTree();
    yup::DataTree bell;
    for (int i = 0; i < tree.getNumChildren() && ! bell.isValid(); ++i)
        if (tree.getChild (i).getProperty (bids::type).toString() == "LedBell")
            bell = tree.getChild (i);
    const auto number = [&] (const char* key, int otherwise)
    {
        const auto text = bell.isValid() ? bell.getProperty (yup::Identifier (key)).toString() : yup::String();
        return text.isEmpty() ? otherwise : static_cast<int> (std::lround (std::clamp (text.getDoubleValue(), 0.0, 1000.0)));
    };
    const bool spokes = bell.isValid() && bell.getProperty ("layout").toString() == "spokes";
    const int strips = number ("strips", 8), leds = number ("strip_leds", 26);
    const auto key = spokes ? yup::String (strips) + " x " + yup::String (leds) : yup::String ("spiral");
    if (key == layoutKey)
        return;
    layoutKey = key;
    renderer = BellRenderer (spokes ? BellLayout::spokes (strips, leds) : BellLayout::spiral());
    shown.clear();
}

void BellPreview::update (double elapsedSeconds)
{
    if (session.getVisualsRevision() != shownRevision)
    {
        shownRevision = session.getVisualsRevision();
        readLayout();
    }
    const auto frame = session.getBellFrame();
    renderer.advance (frame.bytes, static_cast<float> (elapsedSeconds));

    const auto bell = session.getBellStatus();
    const auto& error = session.getVisualsError();
    const yup::String text = ! error.empty() ? yup::String (error)
                           : session.getVisuals().isEmpty() ? yup::String ("no visuals: drag blocks in, or Load vfx...")
                           : ! session.isPowered() ? yup::String ("power is off")
                           : ! frame.on ? yup::String ("no LED Bell, or it is off")
                                        : yup::String (bell.text);
    const bool isError = ! error.empty() || (frame.on && bell.state != BellPort::State::connected);
    if (text == caption && isError == captionIsError && renderer.getPixels() == shown)
        return;
    caption = text;
    captionIsError = isError;
    shown = renderer.getPixels();
    repaint();
}

void BellPreview::paint (yup::Graphics& g)
{
    const auto& colors = theme::colors;
    g.setFillColor (colors.surface);
    g.fillAll();

    auto area = getLocalBounds().reduced (8.0f, 4.0f);
    const auto font = yup::ApplicationTheme::getGlobalTheme()->getDefaultMonospaceFont().withHeight (10.0f);
    g.setFillColor (captionIsError ? colors.red : colors.dim);
    text::fillLine (g, caption, font, area.removeFromBottom (captionHeight), yup::Justification::center);

    const float size = std::min (area.getWidth(), area.getHeight());
    if (size < 8.0f)
        return;  // a very low window: only the caption
    const auto disc = area.withSizeKeepingCenter (size, size);
    g.setFillColor (colors.bell);  // dark in every theme, as the stage is
    g.fillEllipse (disc);

    const auto& layout = renderer.getLayout();
    const float dot = std::max (2.0f, 0.5f * size * 0.93f * layout.spacing * 0.8f), scale = 0.5f * size * 0.93f;
    // Seen from the front, as the audience does: the firmware's map is the view from behind, so x is
    // mirrored (the human compared it with the bell: its spokes turn counter-clockwise)
    for (std::size_t i = 0; i < shown.size() && i < layout.leds.size(); ++i)
    {
        const auto& led = layout.leds[i];
        const auto& p = shown[i];
        const bool dark = p.r == 0 && p.g == 0 && p.b == 0;
        g.setFillColor (dark ? colors.bellUnlit : yup::Color (toScreen (p.r), toScreen (p.g), toScreen (p.b)));
        const float d = dark ? dot * 0.5f : dot;
        g.fillEllipse (yup::Rectangle<float> (disc.getCenterX() - led.x * scale - d * 0.5f, disc.getCenterY() - led.y * scale - d * 0.5f, d, d));
    }
}

} // namespace tubarig
