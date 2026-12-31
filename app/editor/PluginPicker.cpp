// SPDX-License-Identifier: GPL-2.0-or-later
#include "PluginPicker.h"

#include "app/ui/TextDraw.h"
#include "app/ui/Theme.h"

#include <algorithm>
#include <cmath>

namespace tubarig
{

namespace
{
constexpr float rowHeight = 18.0f;
yup::Font listFont() { return yup::ApplicationTheme::getGlobalTheme()->getDefaultMonospaceFont().withHeight (11.0f); }
} // namespace

bool PluginPicker::SearchField::keyDown (const yup::KeyPress& key, const yup::Point<float>& position)
{
    if (key.getKey() == yup::KeyPress::upKey || key.getKey() == yup::KeyPress::downKey)
    {
        onArrow (key.getKey() == yup::KeyPress::upKey ? -1 : 1);
        return true;
    }
    return yup::TextEditor::keyDown (key, position);
}

PluginPicker::PluginPicker (PluginManager& p)
    : plugins (p)
{
    search.setMultiLine (false);
    search.onTextChange = [this] { refresh(); mark (search.getText().isEmpty() ? -1 : 0); };
    search.onReturnKey = [this] { chooseMarked(); };
    search.onEscapeKey = [this] { search.setText ({}); refresh(); };
    search.onArrow = [this] (int step) { mark (std::clamp (marked + step, 0, std::max (0, numRows() - 1))); };
    addAndMakeVisible (search);

    const auto button = [this] (yup::TextButton& b, const char* text, std::function<void()> click)
    {
        b.setButtonText (text);
        b.onClick = std::move (click);
        addAndMakeVisible (b);
    };
    button (openButton, "Open window", [this] { if (onOpenWindow) onOpenWindow(); });
    button (configureButton, "Configure", [this] { if (onConfigure) onConfigure(); });
    button (rescanButton, "Rescan", [this] { plugins.scan (true); });
    button (bothButton, "All", [this] { setFormat (""); });
    button (auButton, "AU", [this] { setFormat ("au"); });
    button (vst3Button, "VST3", [this] { setFormat ("vst3"); });
}

void PluginPicker::show (const std::string& ref)
{
    if (! plugins.hasScanned() && ! plugins.isScanning())
        plugins.scan (false);
    if (ref != current)
    {
        current = ref;
        showCurrent();
        repaint();
    }
    openButton.setEnabled (! current.empty());
    configureButton.setEnabled (! current.empty());
    if (plugins.getRevision() != shownRevision)
    {
        shownRevision = plugins.getRevision();
        rescanButton.setEnabled (! plugins.isScanning());
        refresh();
    }
}

void PluginPicker::clearSearch()
{
    message.clear();
    marked = -1;
    if (! search.getText().isEmpty())
        search.setText ({});  // refreshes
}

void PluginPicker::setConfiguring (bool on)
{
    if (on == configuring)
        return;
    configuring = on;
    message.clear();
    configureButton.setButtonText (on ? "Done" : "Configure");
    repaint();
}

void PluginPicker::say (const std::string& text)
{
    message = text;
    repaint();
}

void PluginPicker::setFormat (const char* f)
{
    format = f;
    refresh();
}

void PluginPicker::refresh()
{
    const auto typed = search.getText().toStdString();
    found = pluginlist::search (plugins.getPlugins(), typed, format);
    noneRow = typed.empty();
    marked = std::min (marked, numRows() - 1);
    scroll = 0;
    showCurrent();
    repaint();
}

void PluginPicker::showCurrent()
{
    if (! search.getText().isEmpty() || current.empty())
        return;
    for (int row = 0; row < numRows(); ++row)
        if (const auto* e = entryOf (row); e != nullptr && e->ref.toString() == current)
            scroll = std::max (0, row - visibleRows() / 2);  // paint() keeps it in the list
}

void PluginPicker::paintOverChildren (yup::Graphics& g)
{
    if (! search.getText().isEmpty() || search.hasKeyboardFocus())
        return;
    g.setFillColor (theme::colors.dim);
    text::fillLine (g, "search name, maker, kind", listFont(), search.getBounds().reduced (6.0f, 0.0f), yup::Justification::centerLeft);
}

int PluginPicker::visibleRows() const { return std::max (1, static_cast<int> ((listArea.getHeight() - 2.0f) / rowHeight)); }

const PluginEntry* PluginPicker::entryOf (int row) const
{
    const int i = row - (noneRow ? 1 : 0);
    return i >= 0 && i < static_cast<int> (found.size()) ? &plugins.getPlugins()[found[static_cast<std::size_t> (i)]] : nullptr;
}

int PluginPicker::rowAt (yup::Point<float> p) const
{
    if (! listArea.contains (p))
        return -1;
    const int row = scroll + static_cast<int> ((p.getY() - listArea.getY() - 1.0f) / rowHeight);
    return row < numRows() && row < scroll + visibleRows() ? row : -1;
}

void PluginPicker::mark (int row)
{
    marked = row < numRows() ? row : -1;
    message.clear();
    if (marked >= 0)
        scroll = std::clamp (scroll, std::max (0, marked - visibleRows() + 1), marked);
    repaint();
}

void PluginPicker::chooseMarked()
{
    if (marked < 0 || marked >= numRows() || onChoose == nullptr)
        return;
    const auto* e = entryOf (marked);
    onChoose (e != nullptr ? e->ref.toString() : std::string());
}

void PluginPicker::resized()
{
    auto area = getLocalBounds().reduced (10.0f, 4.0f);
    auto top = area.removeFromTop (22.0f);
    configureButton.setBounds (top.removeFromRight (std::min (84.0f, top.getWidth() * 0.45f)));
    top.removeFromRight (4.0f);
    openButton.setBounds (top);
    area.removeFromTop (6.0f);
    search.setBounds (area.removeFromTop (24.0f));
    area.removeFromTop (4.0f);
    auto row = area.removeFromTop (20.0f);
    for (auto* b : { &bothButton, &auButton, &vst3Button })
    {
        b->setBounds (row.removeFromLeft (44.0f));
        row.removeFromLeft (4.0f);
    }
    rescanButton.setBounds (row.removeFromRight (std::min (64.0f, row.getWidth())));
    area.removeFromTop (7.0f);
    statusArea = area.removeFromBottom (16.0f);
    listArea = area;
}

void PluginPicker::paint (yup::Graphics& g)
{
    const auto& c = theme::colors;
    const auto font = listFont();
    g.setFillColor (c.surface);
    g.fillAll();
    const auto& shownFormat = format.empty() ? bothButton : format == "au" ? auButton : vst3Button;
    const auto b = shownFormat.getBounds();
    g.setFillColor (c.blue);
    g.fillRect (b.getX(), b.getBottom() + 2.0f, b.getWidth(), 2.0f);
    if (configuring)
    {
        const auto on = configureButton.getBounds();
        g.fillRect (on.getX(), on.getBottom() + 1.0f, on.getWidth(), 2.0f);
    }

    g.setStrokeColor (c.grey);
    g.setStrokeWidth (1.0f);
    g.strokeRect (listArea);
    scroll = std::clamp (scroll, 0, std::max (0, numRows() - visibleRows()));
    for (int row = scroll; row < std::min (numRows(), scroll + visibleRows()); ++row)
    {
        yup::Rectangle<float> r (listArea.getX() + 1.0f, listArea.getY() + 1.0f + static_cast<float> (row - scroll) * rowHeight, listArea.getWidth() - 2.0f, rowHeight);
        const auto* e = entryOf (row);
        if (row == marked)
        {
            g.setFillColor (c.blue.withAlpha (0.25f));
            g.fillRect (r);
        }
        const bool runs = e != nullptr ? e->ref.toString() == current : current.empty();
        r = r.reduced (4.0f, 0.0f);
        if (runs)  // the block's plugin now
        {
            g.setFillColor (c.blue);
            g.fillRect (r.getX() - 4.0f, r.getY() + 2.0f, 3.0f, r.getHeight() - 4.0f);
        }
        if (e != nullptr)
        {
            // The name gets what it needs; the maker what is left
            const yup::String name (yup::String::fromUTF8 (e->ref.name.c_str()));
            const yup::String form (std::string (e->instrument ? "instrument " : "") + pluginlist::formatName (e->ref.format));
            g.setFillColor (c.dim);
            text::fillLine (g, form, font, r.removeFromRight (std::max (text::width (form, font), text::width ("VST3", font)) + 2.0f), yup::Justification::centerRight);
            r.removeFromRight (6.0f);
            const auto nameArea = r.removeFromLeft (std::min (r.getWidth(), text::width (name, font) + 4.0f));
            const auto maker = yup::String::fromUTF8 (e->ref.vendor.c_str());
            if (text::width (maker, font) + 10.0f <= r.getWidth())
                text::fillLine (g, maker, font, r, yup::Justification::centerRight);
            g.setFillColor (c.ink);
            text::fillLine (g, name, font, nameArea, yup::Justification::centerLeft);
        }
        else
        {
            g.setFillColor (c.dim);
            text::fillLine (g, "(no plugin)", font, r, yup::Justification::centerLeft);
        }
    }

    yup::String status;
    const int total = static_cast<int> (plugins.getPlugins().size());
    if (! message.empty())
        status = yup::String::fromUTF8 (message.c_str());
    else if (configuring)
        status = "Move a control in its window";
    else if (plugins.isScanning())
        status = total == 0 ? "Looking for plugins..." : "Looking for new plugins...";
    else if (found.empty() && total > 0)
        status = "Nothing matches";
    else
    {
        status << static_cast<int> (found.size()) << (found.size() == 1 ? " plugin" : " plugins");
        if (const auto bad = plugins.getFailed().size(); bad > 0)
            status << ", " << static_cast<int> (bad) << " unreadable";
    }
    g.setFillColor (! message.empty() ? c.red : configuring ? c.blue : c.dim);
    text::fillLine (g, status, font, statusArea, yup::Justification::centerLeft);
}

void PluginPicker::mouseDown (const yup::MouseEvent& e)
{
    if (const int row = rowAt (e.getPosition()); row >= 0)
        mark (row);
}

void PluginPicker::mouseDoubleClick (const yup::MouseEvent& e)
{
    if (const int row = rowAt (e.getPosition()); row >= 0)
    {
        mark (row);
        chooseMarked();
    }
}

bool PluginPicker::mouseWheel (const yup::MouseEvent& e, const yup::MouseWheelData& wheel)
{
    if (! listArea.contains (e.getPosition()))
        return false;
    scroll = std::clamp (scroll - static_cast<int> (std::round (wheel.getDeltaY() * 3.0f)), 0, std::max (0, numRows() - visibleRows()));
    repaint();
    return true;
}

} // namespace tubarig
