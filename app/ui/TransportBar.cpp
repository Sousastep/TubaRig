// SPDX-License-Identifier: GPL-2.0-or-later
#include "TransportBar.h"

#include "app/ui/Theme.h"

#include <algorithm>
#include <cmath>

namespace tubarig
{

namespace
{
constexpr int signatureBeats[] = { 2, 3, 4, 5, 6, 7 };
}

yup::String TransportBar::timeSignatureName (int beatsPerBar)
{
    return yup::String (beatsPerBar) + "/4";
}

yup::String TransportBar::linkButtonText (bool enabled, int peers)
{
    return enabled ? "Link (" + yup::String (peers) + ")" : yup::String ("Link");
}

//==============================================================================
/** "120.0 BPM": drag vertically, double-click to type. */
class TransportBar::BpmReadout final : public yup::Component
{
public:
    explicit BpmReadout (TransportBar& o) : owner (o) {}

    void setBpm (double bpm) { shown = bpm; repaint(); }

    void paint (yup::Graphics& g) override
    {
        const auto& colors = theme::colors;
        auto r = getLocalBounds();
        g.setFillColor (theme::isHighContrast() ? colors.paper : colors.faint);
        g.fillRoundedRect (r, 3.0f);
        g.setStrokeColor (dragging ? colors.blue : (theme::isHighContrast() ? colors.ink : colors.grey));
        g.setStrokeWidth (1.0f);
        g.strokeRoundedRect (r.reduced (0.5f), 3.0f);
        g.setFillColor (colors.ink);
        const auto font = yup::ApplicationTheme::getGlobalTheme()->getDefaultFont().withHeight (13.0f);
        g.fillFittedText (yup::String (shown, 1) + " BPM", font, r.reduced (4.0f, 0.0f), yup::Justification::center);
    }

    void mouseDown (const yup::MouseEvent& e) override
    {
        dragging = true;
        startY = e.getScreenPosition().getY();
        startBpm = shown;
        repaint();
    }

    void mouseDrag (const yup::MouseEvent& e) override
    {
        const double dy = static_cast<double> (startY - e.getScreenPosition().getY());
        const double perPixel = e.getModifiers().isShiftDown() ? 0.1 : 0.5;
        const double bpm = std::clamp (std::round ((startBpm + dy * perPixel) * 10.0) / 10.0, minBpm, maxBpm);
        shown = bpm;
        owner.engine.setBpm (bpm);
        repaint();
    }

    void mouseUp (const yup::MouseEvent&) override
    {
        dragging = false;
        repaint();
    }

    void mouseDoubleClick (const yup::MouseEvent&) override
    {
        dragging = false;
        editor.onCommit = [this] (const yup::String& text)
        {
            if (text.trim().isEmpty())
                return;
            shown = std::clamp (text.getDoubleValue(), minBpm, maxBpm);
            owner.engine.setBpm (shown);
            repaint();
        };
        editor.open (*this, yup::String (shown, 1), owner.getParentComponent());
    }

private:
    TransportBar& owner;
    yup::InPlaceTextEditor editor;
    double shown = defaultBpm, startBpm = defaultBpm;
    float startY = 0.0f;
    bool dragging = false;
};

//==============================================================================
TransportBar::TransportBar (Engine& e)
    : engine (e)
    , bpmReadout (std::make_unique<BpmReadout> (*this))
{
    playButton.onClick = [this] { engine.togglePlaying(); };
    tapButton.setButtonText ("Tap");
    tapButton.onClick = [this] { tap(); };
    signatureButton.onClick = [this] { chooseTimeSignature(); };
    linkButton.onClick = [this]
    {
        shown.linkEnabled = ! shown.linkEnabled;
        engine.setLinkEnabled (shown.linkEnabled);
        updateButtons();
        repaint();
    };
    addAndMakeVisible (playButton);
    addAndMakeVisible (*bpmReadout);
    addAndMakeVisible (tapButton);
    addAndMakeVisible (signatureButton);
    addChildComponent (linkButton);
    linkButton.setVisible (Engine::isLinkAvailable());
    shown = engine.getTempoSnapshot();
    updateButtons();
}

TransportBar::~TransportBar() = default;

void TransportBar::tap() { engine.tapTempo(); }

void TransportBar::updateButtons()
{
    playButton.setButtonText (shown.playing ? "Stop" : "Play");
    signatureButton.setButtonText (timeSignatureName (shown.beatsPerBar));
    linkButton.setButtonText (linkButtonText (shown.linkEnabled, shown.linkPeers));
    bpmReadout->setBpm (shown.bpm);
}

void TransportBar::update()
{
    const auto now = engine.getTempoSnapshot();
    const bool structural = now.playing != shown.playing || now.beatsPerBar != shown.beatsPerBar || now.bpm != shown.bpm
                            || now.linkEnabled != shown.linkEnabled || now.linkPeers != shown.linkPeers;
    shown = now;
    if (structural)
        updateButtons();
    repaint();
}

namespace
{
constexpr float playW = 52.0f, bpmW = 92.0f, tapW = 44.0f, signatureW = 46.0f, linkW = 66.0f, beatsW = 112.0f, gapW = 6.0f;
}

float TransportBar::widthFor (int mask)
{
    float w = playW;
    if ((mask & bpmPart) == 0)
        w += gapW + bpmW;
    if ((mask & tapPart) == 0)
        w += gapW + tapW;
    if ((mask & signaturePart) == 0)
        w += gapW + signatureW;
    if ((mask & linkPart) == 0 && Engine::isLinkAvailable())
        w += gapW + linkW;
    if ((mask & beatsPart) == 0)
        w += gapW + 2.0f + beatsW;
    return w;
}

void TransportBar::setHiddenParts (int mask)
{
    if (mask == hidden)
        return;
    hidden = mask;
    resized();
    repaint();
}

void TransportBar::resized()
{
    auto r = getLocalBounds();
    playButton.setBounds (r.removeFromLeft (playW));
    const auto place = [&] (yup::Component& c, int part, float w)
    {
        const bool show = (hidden & part) == 0 && (part != linkPart || Engine::isLinkAvailable());
        c.setVisible (show);
        if (show)
        {
            r.removeFromLeft (gapW);
            c.setBounds (r.removeFromLeft (w));
        }
    };
    place (*bpmReadout, bpmPart, bpmW);
    place (tapButton, tapPart, tapW);
    place (signatureButton, signaturePart, signatureW);
    place (linkButton, linkPart, linkW);
    if ((hidden & beatsPart) == 0)
    {
        r.removeFromLeft (gapW + 2.0f);
        indicatorArea = r;
    }
    else
        indicatorArea = {};
}

void TransportBar::addMenuItems (yup::PopupMenu& m, int mask, int firstId)
{
    if ((mask & bpmPart) != 0)
    {
        m.addItem ("Tempo: " + yup::String (shown.bpm, 1) + " BPM", firstId, false);
        m.addItem ("Tempo +1 BPM", firstId + 1);
        m.addItem ("Tempo -1 BPM", firstId + 2);
        m.addItem ("Tempo +10 BPM", firstId + 3);
        m.addItem ("Tempo -10 BPM", firstId + 4);
    }
    if ((mask & tapPart) != 0)
        m.addItem ("Tap tempo", firstId + 5, true, false, "T");
    if ((mask & signaturePart) != 0)
    {
        auto sub = yup::PopupMenu::create();
        for (std::size_t i = 0; i < std::size (signatureBeats); ++i)
            sub->addItem (timeSignatureName (signatureBeats[i]), firstId + 10 + static_cast<int> (i), true, signatureBeats[i] == shown.beatsPerBar);
        m.addSubMenu ("Time signature: " + timeSignatureName (shown.beatsPerBar), sub);
    }
    if ((mask & linkPart) != 0 && Engine::isLinkAvailable())
        m.addItem (linkButtonText (shown.linkEnabled, shown.linkPeers), firstId + 20, true, shown.linkEnabled);
    if ((mask & beatsPart) != 0 && shown.playing)
    {
        const int beats = std::clamp (shown.beatsPerBar, minBeatsPerBar, maxBeatsPerBar);
        m.addItem ("Beat " + yup::String (static_cast<int> (shown.barPhase * beats) % beats + 1) + " of " + yup::String (beats), firstId + 30, false);
    }
}

void TransportBar::handleMenuItem (int id, int firstId)
{
    const int k = id - firstId;
    if (k >= 1 && k <= 4)
    {
        const double steps[] = { 1.0, -1.0, 10.0, -10.0 };
        engine.setBpm (std::clamp (std::round ((shown.bpm + steps[k - 1]) * 10.0) / 10.0, minBpm, maxBpm));
    }
    else if (k == 5)
        tap();
    else if (k >= 10 && k < 10 + static_cast<int> (std::size (signatureBeats)))
    {
        const int beats = signatureBeats[static_cast<std::size_t> (k - 10)];
        engine.setBeatsPerBar (beats);
        shown.beatsPerBar = beats;
        updateButtons();
    }
    else if (k == 20)
        linkButton.onClick();
    repaint();
}

void TransportBar::paint (yup::Graphics& g)
{
    // One cell per beat of the bar: the current beat filled (beat 1 in the accent colour),
    // the rest outlined; nothing is lit while stopped
    const auto& colors = theme::colors;
    const int beats = std::clamp (shown.beatsPerBar, minBeatsPerBar, maxBeatsPerBar);
    if (indicatorArea.isEmpty())
        return;
    const float cell = std::min (indicatorArea.getHeight(), std::min (16.0f, indicatorArea.getWidth() / static_cast<float> (beats)));
    if (cell < 4.0f)
        return;
    const float gap = std::min (4.0f, cell * 0.25f);
    const float size = cell - gap;
    const float y = indicatorArea.getY() + (indicatorArea.getHeight() - size) * 0.5f;
    const int current = shown.playing ? static_cast<int> (shown.barPhase * beats) % beats : -1;
    for (int i = 0; i < beats; ++i)
    {
        const yup::Rectangle<float> box (indicatorArea.getX() + cell * static_cast<float> (i), y, size, size);
        const auto& colour = i == 0 ? colors.red : colors.ink;
        if (i == current)
        {
            g.setFillColor (colour);
            g.fillRect (box);
        }
        else
        {
            g.setStrokeColor (i == 0 ? colors.red : colors.grey);
            g.setStrokeWidth (1.0f);
            g.strokeRect (box.reduced (0.5f));
        }
    }
}

void TransportBar::paintOverChildren (yup::Graphics& g)
{
    // WORKAROUND(YUP_UPSTREAM): YUP's stock TextButton/ThemePalette has no native
    // high-contrast outline/pill mode yet. Draw crisp soothe3-style 1-px white borders
    // over visible transport buttons in High Contrast mode; remove once YUP adds native
    // high-contrast widget theming upstream.
    if (theme::isHighContrast())
    {
        g.setStrokeColor (theme::colors.ink);
        g.setStrokeWidth (1.0f);
        for (const auto* b : { &playButton, &tapButton, &signatureButton, &linkButton })
            if (b->isVisible())
                g.strokeRoundedRect (b->getBounds().reduced (0.5f), 4.0f);
    }

    // Link on: a blue bar under the button's label
    if (shown.linkEnabled && linkButton.isVisible())
    {
        g.setFillColor (theme::colors.blue);
        g.fillRect (linkButton.getBounds().reduced (6.0f, 0.0f).removeFromBottom (3.0f));
    }
}

void TransportBar::chooseTimeSignature()
{
    menu = yup::PopupMenu::create (yup::PopupMenu::Options().withParentComponent (getParentComponent()).withTargetArea (signatureButton.getBounds().translated (getX(), getY())));
    for (std::size_t i = 0; i < std::size (signatureBeats); ++i)
        menu->addItem (timeSignatureName (signatureBeats[i]), static_cast<int> (i) + 1, true, signatureBeats[i] == shown.beatsPerBar);
    menu->show ([this] (int chosen)
    {
        if (chosen > 0)
        {
            const int beats = signatureBeats[static_cast<std::size_t> (chosen - 1)];
            engine.setBeatsPerBar (beats);
            shown.beatsPerBar = beats;
            updateButtons();
            repaint();
        }
    });
}

} // namespace tubarig
