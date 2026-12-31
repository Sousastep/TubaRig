// SPDX-License-Identifier: GPL-2.0-or-later
#include "GamepadView.h"
#include "app/ui/Theme.h"

#include <cmath>

namespace tubarig
{

namespace
{
const yup::Color &ink = theme::colors.ink, &border = theme::colors.line, &paper = theme::colors.surface, &grey = theme::colors.light, &red = theme::colors.red;
} // namespace

GamepadView::GamepadView (const ControllerState& s)
    : liveState (s)
{
}

void GamepadView::setControllerName (const yup::String& name)
{
    controllerName = name;
    repaint();
}

void GamepadView::label (yup::Graphics& g, const yup::String& text, yup::Rectangle<float> area, float height)
{
    const auto font = yup::ApplicationTheme::getGlobalTheme()->getDefaultFont().withHeight (height);
    g.setFillColor (ink);
    g.fillFittedText (text, font, area, yup::Justification::center);
}

void GamepadView::paintStick (yup::Graphics& g, yup::Rectangle<float> area, float x, float y, bool pressed, const char* text)
{
    const auto size = std::min (area.getWidth(), area.getHeight() - 18.0f);
    const auto box = yup::Rectangle<float> (0.0f, 0.0f, size, size).withCenter ({ area.getCenterX(), area.getY() + size * 0.5f });
    const auto c = box.getCenter();
    const auto r = size * 0.5f;

    g.setStrokeWidth (1.0f);
    g.setStrokeColor (grey);
    g.strokeLine (c.getX() - r, c.getY(), c.getX() + r, c.getY());
    g.strokeLine (c.getX(), c.getY() - r, c.getX(), c.getY() + r);
    g.setStrokeColor (border);
    g.strokeEllipse (box);

    // Raw stick position (deadzones are binding blocks); up is positive; red while clicked
    g.setFillColor (pressed ? red : ink);
    g.fillEllipse (c.getX() + x * r - 5.0f, c.getY() - y * r - 5.0f, 10.0f, 10.0f);

    label (g, yup::String (text) + yup::String::formatted ("  %+.2f %+.2f", static_cast<double> (x), static_cast<double> (y)),
           yup::Rectangle<float> (area.getX(), box.getBottom() + 2.0f, area.getWidth(), 16.0f));
}

void GamepadView::paintTrigger (yup::Graphics& g, yup::Rectangle<float> area, float value, const char* text)
{
    // Horizontal bar over its label
    const auto bar = area.withHeight (14.0f);
    g.setFillColor (ink);
    g.fillRect (bar.getX(), bar.getY(), bar.getWidth() * value, bar.getHeight());
    g.setStrokeWidth (1.0f);
    g.setStrokeColor (border);
    g.strokeRect (bar);
    label (g, yup::String (text) + yup::String::formatted (" %.2f", static_cast<double> (value)),
           yup::Rectangle<float> (area.getX(), bar.getBottom() + 2.0f, area.getWidth(), 14.0f));
}

void GamepadView::paintButton (yup::Graphics& g, yup::Rectangle<float> area, bool down, const char* text)
{
    g.setFillColor (down ? ink : paper);
    g.fillRect (area);
    g.setStrokeWidth (1.0f);
    g.setStrokeColor (border);
    g.strokeRect (area);

    const auto font = yup::ApplicationTheme::getGlobalTheme()->getDefaultFont().withHeight (12.0f);
    g.setFillColor (down ? paper : ink);
    g.fillFittedText (text, font, area, yup::Justification::center);
}

void GamepadView::paintRoundButton (yup::Graphics& g, yup::Point<float> centre, float radius, bool down, const char* text)
{
    const yup::Rectangle<float> r (centre.getX() - radius, centre.getY() - radius, radius * 2.0f, radius * 2.0f);
    g.setFillColor (down ? ink : paper);
    g.fillEllipse (r);
    g.setStrokeWidth (1.0f);
    g.setStrokeColor (border);
    g.strokeEllipse (r);

    const auto font = yup::ApplicationTheme::getGlobalTheme()->getDefaultFont().withHeight (12.0f);
    g.setFillColor (down ? paper : ink);
    g.fillFittedText (text, font, r, yup::Justification::center);
}

void GamepadView::paintDpad (yup::Graphics& g, yup::Rectangle<float> area, int direction)
{
    // A cross of four arms around a centre square; a diagonal lights two arms
    const auto side = std::min (area.getWidth(), area.getHeight());
    const auto cell = std::floor (side / 3.0f);
    const auto c = area.getCenter();
    const auto at = [&] (float col, float row)
    { return yup::Rectangle<float> (c.getX() + (col - 1.5f) * cell, c.getY() + (row - 1.5f) * cell, cell, cell); };

    const bool up = direction == 8 || direction == 1 || direction == 2;
    const bool right = direction >= 2 && direction <= 4;
    const bool down = direction >= 4 && direction <= 6;
    const bool left = direction >= 6 && direction <= 8;

    const std::pair<yup::Rectangle<float>, bool> arms[] = {
        { at (1, 0), up }, { at (2, 1), right }, { at (1, 2), down }, { at (0, 1), left }, { at (1, 1), false },
    };
    g.setStrokeWidth (1.0f);
    for (const auto& [r, lit] : arms)
    {
        g.setFillColor (lit ? ink : paper);
        g.fillRect (r);
        g.setStrokeColor (border);
        g.strokeRect (r);
    }
}

void GamepadView::paint (yup::Graphics& g)
{
    const ControllerState& state = replayed != nullptr ? *replayed : liveState;
    g.setFillColor (paper);
    g.fillAll();

    auto area = getLocalBounds().reduced (12.0f);

    label (g, replayed != nullptr ? yup::String ("replaying a take: the recorded controller") : state.connected ? controllerName : yup::String ("no gamepad: connect one over USB or Bluetooth"),
           area.removeFromTop (20.0f), 14.0f);

    if (! state.connected)
        return;

    using A = GamepadAxis;
    using B = GamepadButton;
    constexpr float gap = 8.0f, buttonHeight = 24.0f;

    // Laid out like the controller, top to bottom. Fixed rows first; sticks and the
    // D-pad/face cluster share what's left.
    const float fixed = 6.0f + 32.0f + gap + gap + gap + buttonHeight + 6.0f + buttonHeight;
    const float flexible = std::max (120.0f, area.getHeight() - fixed);
    const float cluster = std::min (96.0f, flexible * 0.38f);
    const float stickBlock = std::min ({ (area.getWidth() - gap) * 0.5f + 18.0f, flexible - cluster, 190.0f });

    area.removeFromTop (6.0f);

    // Shoulders: LT bar, LB ... RB, RT bar
    {
        auto row = area.removeFromTop (32.0f);
        const float triggerW = std::min (80.0f, row.getWidth() * 0.26f), shoulderW = std::min (52.0f, row.getWidth() * 0.16f);
        paintTrigger (g, row.removeFromLeft (triggerW), state.axis (A::leftTrigger), "LT");
        paintTrigger (g, row.removeFromRight (triggerW), state.axis (A::rightTrigger), "RT");
        row.reduce (gap, 0.0f);
        paintButton (g, row.removeFromLeft (shoulderW).withHeight (buttonHeight), state.button (B::leftShoulder), "LB");
        paintButton (g, row.removeFromRight (shoulderW).withHeight (buttonHeight), state.button (B::rightShoulder), "RB");
    }
    area.removeFromTop (gap);

    // Sticks
    {
        auto row = area.removeFromTop (stickBlock);
        const float half = (row.getWidth() - gap) * 0.5f;
        paintStick (g, row.removeFromLeft (half), state.axis (A::leftX), state.axis (A::leftY), state.button (B::leftStick), "L");
        paintStick (g, row.removeFromRight (half), state.axis (A::rightX), state.axis (A::rightY), state.button (B::rightStick), "R");
    }
    area.removeFromTop (gap);

    // D-pad and face buttons
    {
        auto row = area.removeFromTop (cluster);
        const float half = (row.getWidth() - gap) * 0.5f;
        paintDpad (g, row.removeFromLeft (half), state.dpadDirection());

        const auto face = row.removeFromRight (half);
        const auto c = face.getCenter();
        const float step = cluster / 3.0f, radius = std::min (13.0f, step * 0.5f);
        paintRoundButton (g, c.translated (0.0f, -step), radius, state.button (B::north), "Y");
        paintRoundButton (g, c.translated (-step, 0.0f), radius, state.button (B::west), "X");
        paintRoundButton (g, c.translated (step, 0.0f), radius, state.button (B::east), "B");
        paintRoundButton (g, c.translated (0.0f, step), radius, state.button (B::south), "A");
    }
    area.removeFromTop (gap);

    // Small buttons in two even rows
    struct Item { B button; const char* text; };
    const auto paintRow = [&] (yup::Rectangle<float> row, std::initializer_list<Item> items)
    {
        const auto n = static_cast<float> (items.size());
        const float w = (row.getWidth() - 4.0f * (n - 1.0f)) / n;
        for (const auto& item : items)
        {
            paintButton (g, row.removeFromLeft (w), state.button (item.button), item.text);
            row.removeFromLeft (4.0f);
        }
    };
    paintRow (area.removeFromTop (buttonHeight), { { B::back, "View" }, { B::guide, "Xbox" }, { B::start, "Menu" }, { B::misc1, "Share" } });
    area.removeFromTop (6.0f);
    paintRow (area.removeFromTop (buttonHeight), { { B::leftStick, "LS" }, { B::rightStick, "RS" }, { B::leftPaddle1, "P3" },
                                                   { B::leftPaddle2, "P4" }, { B::rightPaddle1, "P1" }, { B::rightPaddle2, "P2" } });
}

} // namespace tubarig
