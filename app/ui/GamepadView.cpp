// SPDX-License-Identifier: GPL-2.0-or-later
#include "GamepadView.h"
#include "app/ui/TextDraw.h"
#include "app/ui/Theme.h"

#include <algorithm>

namespace tubarig
{

namespace gl = gamepadlayout;

namespace
{
const yup::Color &ink = theme::colors.ink, &surface = theme::colors.surface;

yup::Rectangle<float> toYup (gl::Rect r) { return { r.x, r.y, r.w, r.h }; }

yup::Font monospace (float height) { return yup::ApplicationTheme::getGlobalTheme()->getDefaultMonospaceFont().withHeight (height); }

/** A picture with its visible part in `area`. The tint multiplies: white artwork takes its colour. */
void drawIcon (yup::Graphics& g, const GamepadArt::Icon& icon, gl::Rect area, yup::Color tint)
{
    const auto target = gl::imagePlacement (icon.sourceBounds, area);
    if (! icon.isValid() || target.isEmpty())
        return;
    const auto saved = g.saveState();
    g.setTint (tint);
    g.drawImage (icon.image, toYup (target));
}

/** In place of a picture that didn't load: outlined with the label in it, or filled around it. */
void drawNativeButton (yup::Graphics& g, gl::Rect area, bool filled, yup::Color color, const char* label, bool round)
{
    const auto r = toYup (area).reduced (0.5f);
    g.setStrokeWidth (1.0f);
    g.setStrokeColor (color);
    g.setFillColor (filled ? color : surface);
    if (round)
    {
        g.fillEllipse (r);
        g.strokeEllipse (r);
    }
    else
    {
        g.fillRect (r);
        g.strokeRect (r);
    }
    g.setFillColor (filled ? surface : color);
    text::fillLine (g, label, monospace (std::min (area.h * 0.6f, 11.0f)), toYup (area), yup::Justification::center);
}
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

bool GamepadView::wantsNotice() const noexcept
{
    return demo ? (! demo->inputMonitoringGranted && ! demo->replay) : (! inputMonitoringGranted && replayed == nullptr);
}

void GamepadView::updateLayout()
{
    layout = gl::makeLayout (getWidth(), getHeight(), wantsNotice());
    headerWidth = -1.0f;  // measure it again
}

void GamepadView::setDemo (std::optional<gl::GamepadDemo> value)
{
    const bool before = wantsNotice();
    demo = value;
    if (wantsNotice() != before)
        updateLayout();
    repaint();
}

void GamepadView::setInputMonitoringGranted (bool granted)
{
    if (inputMonitoringGranted == granted)
        return;
    const bool before = wantsNotice();
    inputMonitoringGranted = granted;
    if (wantsNotice() != before)
        updateLayout();
    repaint();
}

void GamepadView::resized()
{
    updateLayout();
}

void GamepadView::updateFaceStyles()
{
    const auto surfaceArgb = surface.getARGB(), inkArgb = ink.getARGB();
    const bool monochrome = theme::isHighContrast() || theme::differentiateWithoutColor();
    if (facesStyled && surfaceArgb == styledSurface && inkArgb == styledInk && monochrome == styledMonochrome)
        return;
    facesStyled = true;
    styledSurface = surfaceArgb;
    styledInk = inkArgb;
    styledMonochrome = monochrome;
    for (std::size_t i = 0; i < gl::numFace; ++i)
        faceStyles[i] = gamepadcolors::faceStyle (gamepadcolors::faceOriginals[i], surfaceArgb, inkArgb, monochrome);
}

void GamepadView::paintHeader (yup::Graphics& g, const yup::String& text, bool shrinkToFit)
{
    const auto base = yup::ApplicationTheme::getGlobalTheme()->getDefaultFont();
    const float room = layout.header.w;
    if (text != headerSource || ! yup::approximatelyEqual (room, headerWidth))
    {
        headerSource = headerShown = text;
        headerWidth = room;
        headerFontHeight = layout.headerFontHeight;
        if (const float width = text::width (text, base.withHeight (headerFontHeight)); width > room)
        {
            if (shrinkToFit)
            {
                headerFontHeight *= 0.99f * room / width;
            }
            else
            {
                const auto font = base.withHeight (headerFontHeight);
                int length = text.length();
                while (length > 0 && text::width (headerShown, font) > room)
                    headerShown = text.substring (0, --length).trimEnd() + "...";
            }
        }
    }
    g.setFillColor (ink);
    text::fillLine (g, headerShown, base.withHeight (headerFontHeight), toYup (layout.header), yup::Justification::center);
}

void GamepadView::paintNotice (yup::Graphics& g, gl::Rect area)
{
    const auto base = yup::ApplicationTheme::getGlobalTheme()->getDefaultFont();
    const auto text = yup::String::fromUTF8 (gl::inputMonitoringNotice);
    float fontHeight = 11.0f;
    if (const float width = text::width (text, base.withHeight (fontHeight)); width > area.w && area.w > 0.0f)
        fontHeight *= 0.99f * area.w / width;
    g.setFillColor (theme::colors.dim);
    text::fillLine (g, text, base.withHeight (fontHeight), toYup (area), yup::Justification::center);
}

void GamepadView::paintTrigger (yup::Graphics& g, const gl::TriggerLayout& place, const GamepadArt::ButtonArt& pictures, float raw, const char* label)
{
    const float value = gl::triggerValue (raw);
    const auto picture = [&] (bool filled)
    {
        const auto& icon = filled ? pictures.filled : pictures.outline;
        if (icon.isValid())
            drawIcon (g, icon, place.icon, ink);
        else
            drawNativeButton (g, place.icon, filled, ink, label, false);
    };

    // The filled picture rises over the outline; the surface goes between them, or the outline's letters
    // would show through the filled one's
    if (value < 1.0f)
        picture (false);
    if (value > 0.0f)
    {
        const auto saved = g.saveState();
        const auto clip = toYup (gl::triggerArtFill (gl::visiblePlacement (gl::triggerArt, place.icon), value));
        g.setClipPath (clip);
        g.setFillColor (surface);
        g.fillRect (clip);
        picture (true);
    }

    g.setFillColor (ink);
    text::fillLine (g, yup::String::formatted ("%.2f", static_cast<double> (value)), monospace (layout.numberFontHeight), toYup (place.value),
                    yup::Justification::center);

    const float border = layout.scale;
    g.setFillColor (surface);
    g.fillRect (toYup (place.meter));
    if (value > 0.0f)
    {
        g.setFillColor (ink);
        g.fillRect (toYup (gl::triggerFill (gl::inset (place.meter, border), value)));
    }
    g.setStrokeWidth (border);
    g.setStrokeColor (ink);
    g.strokeRect (toYup (gl::inset (place.meter, border * 0.5f)));
}

void GamepadView::paintRing (yup::Graphics& g, const gl::StickLayout& stick, bool clicked)
{
    g.setStrokeColor (ink);
    g.setStrokeWidth (stick.strokeWidth);
    g.strokeEllipse (toYup (gl::inset (stick.ring, stick.strokeWidth * 0.5f)));
    if (clicked)
    {
        const float stroke = std::max (layout.scale, stick.strokeWidth * 0.55f);
        g.setStrokeWidth (stroke);
        g.strokeEllipse (toYup (gl::inset (stick.ring, stick.strokeWidth + stick.clearance + stroke * 0.5f)));
    }
}

void GamepadView::paintCap (yup::Graphics& g, const gl::StickLayout& stick, const GamepadArt::Icon& picture, float x, float y, bool clicked, const char* label)
{
    const auto cap = gl::stickCap (stick, x, y);
    if (! picture.isValid())
    {
        drawNativeButton (g, cap, ! clicked, ink, label, true);
        return;
    }
    if (clicked)
    {
        // Inverted: the letter in ink on the surface's colour. The ink ends under the picture's outer ring,
        // or its soft edge would show around it as a hairline
        g.setFillColor (ink);
        g.fillEllipse (toYup (gl::inset (cap, cap.w * 0.03f)));
    }
    drawIcon (g, picture, cap, clicked ? surface : ink);
}

void GamepadView::paintDpad (yup::Graphics& g, int direction)
{
    if (art.dpadBase.isValid())
        drawIcon (g, art.dpadBase, layout.dpad, ink);

    const auto mask = gl::dpadMask (direction);
    for (std::size_t i = 0; i < layout.dpadArms.size(); ++i)
    {
        const bool lit = (mask & (1u << i)) != 0u;
        const auto arm = toYup (layout.dpadArms[i]);
        if (! art.dpadBase.isValid() || (lit && ! art.dpadArms[i].isValid()))
        {
            g.setFillColor (lit ? ink : surface);
            g.fillRect (arm);
            g.setStrokeWidth (1.0f);
            g.setStrokeColor (ink);
            g.strokeRect (arm);
        }
        else if (lit)
        {
            // Each picture is the whole cross with one arm filled: take only that arm
            const auto saved = g.saveState();
            g.setClipPath (arm);
            drawIcon (g, art.dpadArms[i], layout.dpad, ink);
        }
    }
}

void GamepadView::paintButton (yup::Graphics& g, gl::Rect area, const GamepadArt::ButtonArt& pictures, bool down, yup::Color tint, const char* label,
                               Shape shape)
{
    const auto& icon = down ? pictures.filled : pictures.outline;
    if (icon.isValid())
        drawIcon (g, icon, area, tint);
    else
        drawNativeButton (g, area, down, tint, label, shape == Shape::round);
}

void GamepadView::paintPaddle (yup::Graphics& g, const gl::PaddleLayout& place, const GamepadArt::ButtonArt& pictures, bool down, const char* label)
{
    drawIcon (g, down ? pictures.filled : pictures.outline, place.icon, ink);  // its label stands in for a missing picture
    const auto area = toYup (place.label);
    if (down)
    {
        g.setFillColor (ink);
        g.fillRect (area.reduced (0.0f, layout.scale));
    }
    g.setFillColor (down ? surface : ink);
    text::fillLine (g, label, monospace (layout.paddleFontHeight), area, yup::Justification::center);
}

void GamepadView::paintCoordinates (yup::Graphics& g, gl::Rect area, const char* prefix, float x, float y)
{
    // The prefix is padded to two letters, so the digits stay put when a click makes L into LS
    g.setFillColor (ink);
    text::fillLine (g, yup::String::formatted ("%-2s %+.2f %+.2f", prefix, static_cast<double> (gl::shownValue (gl::stickValue (x))), static_cast<double> (gl::shownValue (gl::stickValue (y)))),
                    monospace (layout.numberFontHeight), toYup (area), yup::Justification::center);
}

void GamepadView::paint (yup::Graphics& g)
{
    const auto clipped = g.saveState();
    g.setClipPath (getLocalBounds());
    g.setFillColor (surface);
    g.fillAll();
    if (layout.scale <= 0.0f)
        return;

    const ControllerState& state = demo ? demo->state : replayed != nullptr ? *replayed : liveState;
    const bool replaying = demo ? demo->replay : replayed != nullptr;
    const auto name = demo ? yup::String (demo->name) : controllerName;
    paintHeader (g, yup::String::fromUTF8 (gl::headerText (replaying, state.connected, name.toRawUTF8())), replaying || ! state.connected);
    if (! state.connected)
    {
        if (wantsNotice())
        {
            const float top = layout.header.bottom() + 4.0f;
            const float avail = std::min (gl::noticeHeight, getHeight() - top);
            if (avail >= 10.0f)
                paintNotice (g, { layout.header.x, top, layout.header.w, avail });
        }
        return;
    }

    updateFaceStyles();

    using A = GamepadAxis;
    using B = GamepadButton;

    paintTrigger (g, layout.lt, art.lt, state.axis (A::leftTrigger), "LT");
    paintTrigger (g, layout.rt, art.rt, state.axis (A::rightTrigger), "RT");
    paintButton (g, layout.lb, art.lb, state.button (B::leftShoulder), ink, "LB", Shape::box);
    paintButton (g, layout.rb, art.rb, state.button (B::rightShoulder), ink, "RB", Shape::box);

    for (std::size_t i = 0; i < gl::numSystem; ++i)
        paintButton (g, layout.system[i], art.system[i], state.button (gl::systemButtons[i].button), ink, gl::systemButtons[i].label, Shape::round);

    const bool leftClicked = state.button (B::leftStick), rightClicked = state.button (B::rightStick);
    paintRing (g, layout.leftStick, leftClicked);
    paintRing (g, layout.rightStick, rightClicked);

    paintDpad (g, state.dpadDirection());

    for (std::size_t i = 0; i < gl::numFace; ++i)
    {
        const auto& style = faceStyles[i];
        paintButton (g, layout.face[i], style.originalArtwork ? art.face[i].original : art.face[i].monochrome, state.button (gl::faceButtons[i].button),
                     yup::Color (style.tintArgb), gl::faceButtons[i].label, Shape::round);
    }

    const float leftX = state.axis (A::leftX), leftY = state.axis (A::leftY), rightX = state.axis (A::rightX), rightY = state.axis (A::rightY);
    paintCap (g, layout.leftStick, art.leftCap, leftX, leftY, leftClicked, "L");
    paintCap (g, layout.rightStick, art.rightCap, rightX, rightY, rightClicked, "R");
    if (layout.showCoordinates)
    {
        paintCoordinates (g, layout.leftCoords, leftClicked ? "LS" : "L", leftX, leftY);
        paintCoordinates (g, layout.rightCoords, rightClicked ? "RS" : "R", rightX, rightY);
    }

    for (std::size_t i = 0; i < gl::numPaddles; ++i)
        paintPaddle (g, layout.paddles[i], art.paddles[i], state.button (gl::paddleButtons[i].button), gl::paddleButtons[i].label);

    if (! layout.notice.isEmpty())
        paintNotice (g, layout.notice);
}

} // namespace tubarig
