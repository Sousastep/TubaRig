// SPDX-License-Identifier: GPL-2.0-or-later
#include "MidiWindow.h"

#include "app/ui/ContentSize.h"
#include "app/ui/TextDraw.h"
#include "app/ui/Theme.h"

namespace tubarig
{

class MidiWindow::List final : public yup::Component
{
public:
    explicit List (MidiDevices& d)
        : devices (d)
    {
        refresh();
    }

    void refresh()
    {
        rows = devices.getRows();
        repaint();
    }

    void paint (yup::Graphics& g) override
    {
        const auto& c = theme::colors;
        g.setFillColor (c.paper);
        g.fillAll();
        const auto t = yup::ApplicationTheme::getGlobalTheme();
        const auto font = t->getDefaultFont().withHeight (13.0f);
        const auto small = t->getDefaultFont().withHeight (11.0f);
        hits.clear();
        float y = 12.0f;
        for (const bool input : { true, false })
        {
            g.setFillColor (c.ink);
            text::fillLine (g, input ? "Inputs" : "Outputs", font.withHeight (14.0f), { 14.0f, y, getWidth() - 28.0f, 20.0f }, yup::Justification::centerLeft);
            y += 24.0f;
            bool any = false;
            for (std::size_t i = 0; i < rows.size(); ++i)
            {
                const auto& r = rows[i];
                if (r.input != input)
                    continue;
                any = true;
                const yup::Rectangle<float> row (14.0f, y, getWidth() - 28.0f, rowHeight);
                const auto box = yup::Rectangle<float> (row.getX() + 2.0f, row.getCenterY() - 7.0f, 14.0f, 14.0f);
                g.setStrokeColor (r.connected ? c.ink : c.grey);
                g.setStrokeWidth (1.0f);
                g.strokeRect (box);
                if (r.enabled)
                {
                    g.setFillColor (r.connected ? c.blue : c.grey);
                    g.fillRect (box.reduced (3.0f));
                }
                g.setFillColor (r.connected ? c.ink : c.grey);
                text::fillLine (g, r.name + (r.connected ? "" : "   (not connected)"), font, row.withTrimmedLeft (26.0f), yup::Justification::centerLeft);
                hits.push_back ({ row, i });
                y += rowHeight;
            }
            if (! any)
            {
                g.setFillColor (c.grey);
                text::fillLine (g, "none found", small, { 40.0f, y, getWidth() - 54.0f, rowHeight }, yup::Justification::centerLeft);
                y += rowHeight;
            }
            y += 12.0f;
        }
        g.setFillColor (c.dim);
        text::fillLines (g, "Switched-on devices show under the controller view and in the bindings' MIDI blocks. "
                            "Learn picks up whatever you move on them.",
                         small, { 14.0f, y, getWidth() - 28.0f, 40.0f }, yup::Justification::topLeft, 3);
    }

    void mouseDown (const yup::MouseEvent& e) override
    {
        for (const auto& [area, i] : hits)
            if (area.contains (e.getPosition()))
            {
                const auto r = rows[i];
                devices.setEnabled (r.input, r.identifier, r.name, ! r.enabled);
                refresh();
                return;
            }
    }

private:
    static constexpr float rowHeight = 24.0f;
    MidiDevices& devices;
    std::vector<MidiDevices::Row> rows;
    std::vector<std::pair<yup::Rectangle<float>, std::size_t>> hits;
};

MidiWindow::MidiWindow (MidiDevices& devices)
    : yup::DocumentWindow (yup::ComponentNative::Options().withResizableWindow (true), theme::colors.paper)
    , list (std::make_unique<List> (devices))
{
    setTitle ("MIDI Devices");
    addAndMakeVisible (*list);
    centreWithContentSize (*this, { 420, 460 });
}

MidiWindow::~MidiWindow() = default;

void MidiWindow::refresh() { list->refresh(); }

void MidiWindow::resized() { list->setBounds (getLocalBounds()); }

} // namespace tubarig
