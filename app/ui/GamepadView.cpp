// SPDX-License-Identifier: GPL-2.0-or-later
#include "GamepadView.h"

#include "engine/bindings/Deadzone.h"

#include <cmath>

namespace tubarig
{

namespace
{
const yup::Color ink (0xff000000);
const yup::Color paper (0xffffffff);
const yup::Color grey (0xffb0b0b0);
} // namespace

GamepadView::GamepadView (const ControllerState& s)
    : state (s)
{
}

void GamepadView::setDeadzone (float newDeadzone)
{
    deadzone = newDeadzone;
    repaint();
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
    const auto size = std::min (area.getWidth(), area.getHeight() - 20.0f);
    const auto box = yup::Rectangle<float> (0.0f, 0.0f, size, size).withCenter (area.getCenter().translated (0.0f, -10.0f));
    const auto c = box.getCenter();
    const auto r = size * 0.5f;

    g.setStrokeWidth (1.0f);
    g.setStrokeColor (ink);
    g.strokeEllipse (box);

    // Deadzone circle
    g.setStrokeColor (grey);
    const auto dzr = r * deadzone;
    g.strokeEllipse (c.getX() - dzr, c.getY() - dzr, dzr * 2.0f, dzr * 2.0f);
    g.strokeLine (c.getX() - r, c.getY(), c.getX() + r, c.getY());
    g.strokeLine (c.getX(), c.getY() - r, c.getX(), c.getY() + r);

    // Raw position (hollow) and deadzone output (filled); up is positive
    const auto rawX = c.getX() + x * r;
    const auto rawY = c.getY() - y * r;
    g.setStrokeColor (ink);
    g.strokeEllipse (rawX - 5.0f, rawY - 5.0f, 10.0f, 10.0f);

    const auto out = scaledRadialDeadzone ({ x, y }, deadzone);
    const auto outX = c.getX() + out.x * r;
    const auto outY = c.getY() - out.y * r;
    g.setFillColor (pressed ? yup::Color (0xffd02020) : ink);
    g.fillEllipse (outX - 4.0f, outY - 4.0f, 8.0f, 8.0f);

    label (g, yup::String (text) + yup::String::formatted ("  %+.2f %+.2f", static_cast<double> (out.x), static_cast<double> (out.y)),
           yup::Rectangle<float> (area.getX(), box.getBottom() + 4.0f, area.getWidth(), 16.0f));
}

void GamepadView::paintTrigger (yup::Graphics& g, yup::Rectangle<float> area, float value, const char* text)
{
    const auto bar = area.reduced (0.0f, 0.0f, 0.0f, 18.0f);
    g.setFillColor (ink);
    g.fillRect (bar.getX(), bar.getBottom() - bar.getHeight() * value, bar.getWidth(), bar.getHeight() * value);
    g.setStrokeWidth (1.0f);
    g.setStrokeColor (ink);
    g.strokeRect (bar);
    label (g, yup::String (text) + yup::String::formatted (" %.2f", static_cast<double> (value)),
           yup::Rectangle<float> (area.getX() - 20.0f, bar.getBottom() + 2.0f, area.getWidth() + 40.0f, 16.0f));
}

void GamepadView::paintButton (yup::Graphics& g, yup::Rectangle<float> area, bool down, const char* text)
{
    g.setFillColor (down ? ink : paper);
    g.fillRect (area);
    g.setStrokeWidth (1.0f);
    g.setStrokeColor (ink);
    g.strokeRect (area);

    const auto font = yup::ApplicationTheme::getGlobalTheme()->getDefaultFont().withHeight (12.0f);
    g.setFillColor (down ? paper : ink);
    g.fillFittedText (text, font, area, yup::Justification::center);
}

void GamepadView::paintDpad (yup::Graphics& g, yup::Rectangle<float> area, int direction)
{
    const auto c = area.getCenter();
    const auto r = std::min (area.getWidth(), area.getHeight()) * 0.5f - 10.0f;

    g.setStrokeWidth (1.0f);
    g.setStrokeColor (ink);
    g.strokeEllipse (c.getX() - r, c.getY() - r, r * 2.0f, r * 2.0f);

    for (int d = 1; d <= 8; ++d)
    {
        const auto angle = static_cast<float> (d - 1) * (yup::MathConstants<float>::pi / 4.0f);
        const auto px = c.getX() + std::sin (angle) * r * 0.7f;
        const auto py = c.getY() - std::cos (angle) * r * 0.7f;
        const bool active = d == direction;
        g.setFillColor (active ? ink : paper);
        g.fillEllipse (px - 7.0f, py - 7.0f, 14.0f, 14.0f);
        g.setStrokeColor (ink);
        g.strokeEllipse (px - 7.0f, py - 7.0f, 14.0f, 14.0f);
    }

    label (g, "dpad " + yup::String (direction), yup::Rectangle<float> (area.getX(), area.getBottom() - 14.0f, area.getWidth(), 14.0f));
}

void GamepadView::paint (yup::Graphics& g)
{
    g.setFillColor (paper);
    g.fillAll();

    auto area = getLocalBounds().reduced (16.0f);

    label (g, state.connected ? controllerName : yup::String ("no gamepad: connect one over USB or Bluetooth"),
           area.removeFromTop (20.0f), 14.0f);

    if (! state.connected)
        return;

    area.removeFromTop (10.0f);

    using A = GamepadAxis;
    using B = GamepadButton;

    // Row 1: LT, left stick, D-pad, right stick, RT
    auto row = area.removeFromTop (std::min (260.0f, area.getHeight() * 0.6f));
    const auto unit = row.getWidth() / 10.0f;

    paintTrigger (g, row.removeFromLeft (unit).reduced (unit * 0.3f, 10.0f), state.axis (A::leftTrigger), "LT");
    paintStick (g, row.removeFromLeft (unit * 3.0f).reduced (10.0f), state.axis (A::leftX), state.axis (A::leftY), state.button (B::leftStick), "L");
    paintDpad (g, row.removeFromLeft (unit * 2.0f).reduced (10.0f), state.dpadDirection());
    auto rtArea = row.removeFromRight (unit);
    paintStick (g, row.reduced (10.0f), state.axis (A::rightX), state.axis (A::rightY), state.button (B::rightStick), "R");
    paintTrigger (g, rtArea.reduced (unit * 0.3f, 10.0f), state.axis (A::rightTrigger), "RT");

    // Row 2: buttons
    area.removeFromTop (16.0f);
    struct Item { B button; const char* text; };
    static constexpr Item items[] = {
        { B::leftShoulder, "LB" }, { B::rightShoulder, "RB" },
        { B::south, "A" }, { B::east, "B" }, { B::west, "X" }, { B::north, "Y" },
        { B::back, "View" }, { B::guide, "Xbox" }, { B::start, "Menu" }, { B::misc1, "Share" },
        { B::leftStick, "LS" }, { B::rightStick, "RS" },
        { B::leftPaddle1, "P3" }, { B::leftPaddle2, "P4" }, { B::rightPaddle1, "P1" }, { B::rightPaddle2, "P2" },
    };

    constexpr int numItems = static_cast<int> (std::size (items));
    const auto w = std::min (64.0f, (area.getWidth() - 4.0f * (numItems - 1)) / static_cast<float> (numItems));
    auto buttonRow = area.removeFromTop (28.0f);
    buttonRow = buttonRow.withSizeKeepingCenter (w * numItems + 4.0f * (numItems - 1), 28.0f);

    for (const auto& item : items)
    {
        paintButton (g, buttonRow.removeFromLeft (w), state.button (item.button), item.text);
        buttonRow.removeFromLeft (4.0f);
    }
}

} // namespace tubarig
