// SPDX-License-Identifier: GPL-2.0-or-later
#include "MidiMonitorView.h"

#include "app/ui/TextDraw.h"
#include "app/ui/Theme.h"

namespace tubarig
{

MidiMonitorView::MidiMonitorView (const MidiDevices& d)
    : devices (d)
{
}

float MidiMonitorView::getPreferredHeight() const
{
    const auto n = static_cast<float> (devices.getMonitor().size());
    return n == 0.0f ? 0.0f : n * (headerHeight + MidiDevices::monitorLines * lineHeight + gap) + 4.0f;
}

void MidiMonitorView::paint (yup::Graphics& g)
{
    const auto& c = theme::colors;
    g.setFillColor (c.surface);
    g.fillAll();
    g.setStrokeColor (c.light);
    g.setStrokeWidth (1.0f);
    g.strokeLine (0.0f, 0.5f, getWidth(), 0.5f);

    const auto t = yup::ApplicationTheme::getGlobalTheme();
    const auto nameFont = t->getDefaultFont().withHeight (12.0f);
    const auto lineFont = t->getDefaultMonospaceFont().withHeight (10.5f);
    float y = 6.0f;
    for (const auto& m : devices.getMonitor())
    {
        if (y >= getHeight())
            break;
        g.setFillColor (c.ink);
        text::fillLine (g, "MIDI  " + m.name, nameFont, { 10.0f, y, getWidth() - 20.0f, headerHeight }, yup::Justification::centerLeft);
        y += headerHeight;
        float ly = y;
        for (const auto& line : m.lines)
        {
            g.setFillColor (line.startsWith ("out") ? c.blue : c.dim);
            text::fillLine (g, line, lineFont, { 16.0f, ly, getWidth() - 26.0f, lineHeight }, yup::Justification::centerLeft);
            ly += lineHeight;
        }
        if (m.lines.empty())
        {
            g.setFillColor (c.grey);
            text::fillLine (g, "(nothing yet)", lineFont, { 16.0f, ly, getWidth() - 26.0f, lineHeight }, yup::Justification::centerLeft);
        }
        y += MidiDevices::monitorLines * lineHeight + gap;
    }
}

} // namespace tubarig
