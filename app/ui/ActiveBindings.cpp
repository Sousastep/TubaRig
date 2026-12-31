// SPDX-License-Identifier: GPL-2.0-or-later
#include "ActiveBindings.h"

#include "app/ui/TextDraw.h"
#include "app/ui/Theme.h"

#include "engine/bindings/BindingEdits.h"
#include "engine/graph/BoundParams.h"
#include "engine/graph/RigEdits.h"

#include <algorithm>
#include <cmath>

namespace tubarig
{

namespace
{
const yup::Color &ink = theme::colors.ink, &paper = theme::colors.paper, &dim = theme::colors.grey, &faint = theme::colors.faint, &red = theme::colors.red;
constexpr double holdMs = 1000.0;

yup::String format (const Engine::BoundParam& p)
{
    const auto v = p.off ? yup::String ("-inf") : std::abs (p.value) >= 100.0f ? yup::String (p.value, 0) : yup::String (p.value, 2);
    return yup::String (p.unit).isEmpty() ? v : v + " " + p.unit;
}
} // namespace

ActiveBindings::ActiveBindings (RigSession& s, Engine& e)
    : session (s)
    , engine (e)
{
}

void ActiveBindings::update()
{
    const auto now = yup::Time::getMillisecondCounterHiRes();
    auto bound = session.getBoundParams();
    std::vector<Row> next;
    next.reserve (bound.size());
    for (auto& p : bound)
    {
        Row row { std::move (p) };
        for (const auto& old : rows)
            if (old.param.node == row.param.node && old.param.param == row.param.param)
                row.movedAt = std::abs (old.param.normalized - row.param.normalized) > 1.0e-4f ? now : old.movedAt;
        next.push_back (std::move (row));
    }
    // Repaint only when a row changes, while one is highlighted (moving, then a second
    // after) and once as the last highlight goes out
    bool changed = next.size() != rows.size(), highlighted = false;
    for (std::size_t i = 0; i < next.size(); ++i)
    {
        highlighted = highlighted || now - next[i].movedAt < holdMs;
        changed = changed || next[i].param.node != rows[i].param.node || next[i].param.param != rows[i].param.param
               || next[i].param.value != rows[i].param.value;
    }
    rows = std::move (next);

    std::vector<std::string> nowMissing;
    for (const auto& id : engine.getUnresolvedTargets())
    {
        const auto block = session.getBindings().findBlock (yup::String (id));
        if (const auto settings = bedits::settingsOf (block); targetParams (settings).size() > 1)
        {
            for (const auto& p : missingParams (session.getModel(), settings))
                nowMissing.push_back (id + ": " + p.node + "." + p.param);
            continue;
        }
        // Power off: from the last compile, so skip one that has been fixed since
        if (std::any_of (rows.begin(), rows.end(), [&id] (const Row& r) { return std::find (r.param.targets.begin(), r.param.targets.end(), id) != r.param.targets.end(); }))
            continue;
        nowMissing.push_back (id + ": " + block.getProperty ("node").toString().toStdString() + "." + block.getProperty ("param").toString().toStdString());
    }
    changed = changed || nowMissing != missing || session.getRevision() != shownRevision || session.getBindingRevision() != shownBindingRevision;
    shownRevision = session.getRevision();
    shownBindingRevision = session.getBindingRevision();
    missing = std::move (nowMissing);
    if (changed || highlighted || wasHighlighted)
        repaint();
    wasHighlighted = highlighted;
}

void ActiveBindings::paint (yup::Graphics& g)
{
    g.setFillColor (paper);
    g.fillAll();

    const auto mono = yup::ApplicationTheme::getGlobalTheme()->getDefaultMonospaceFont().withHeight (12.0f);
    auto area = getLocalBounds().reduced (16.0f, 12.0f);

    const auto name = session.getPerformanceName();
    g.setFillColor (ink);
    g.fillFittedText (name.isNotEmpty() ? name : yup::String ("rig: ") + session.getName(), mono.withHeight (18.0f), area.removeFromTop (26.0f),
                      yup::Justification::centerLeft);
    // The LED bell: always here, since the toolbar has no room for it in a small window
    const auto bell = session.getBellStatus();
    if (const auto& error = session.getVisualsError(); ! error.empty() || ! bell.text.empty())
    {
        g.setFillColor (error.empty() && bell.state == BellPort::State::connected ? dim : theme::colors.red);
        text::fillLine (g, yup::String (error.empty() ? bell.text : error), mono, area.removeFromTop (18.0f), yup::Justification::centerLeft);
    }
    if (const auto notes = session.getPerformanceNotes(); notes.isNotEmpty())
    {
        g.setFillColor (dim);
        g.fillFittedText (notes, mono, area.removeFromTop (54.0f), yup::Justification::topLeft);
    }
    area.removeFromTop (10.0f);

    g.setFillColor (ink);
    g.fillFittedText ("active bindings", mono, area.removeFromTop (18.0f), yup::Justification::centerLeft);
    g.setStrokeColor (ink);
    g.setStrokeWidth (1.0f);
    g.strokeLine (area.getX(), area.getY() + 0.5f, area.getRight(), area.getY() + 0.5f);
    area.removeFromTop (6.0f);

    if (rows.empty() && missing.empty())
    {
        g.setFillColor (dim);
        g.fillFittedText ("no Targets in the bindings", mono, area.removeFromTop (20.0f), yup::Justification::centerLeft);
        return;
    }

    const auto now = yup::Time::getMillisecondCounterHiRes();
    const float rowH = 24.0f, labelW = std::min (260.0f, area.getWidth() * 0.45f), valueW = 110.0f;
    for (const auto& row : rows)
    {
        if (area.getHeight() < rowH)
            return;
        auto r = area.removeFromTop (rowH);
        const bool moving = now - row.movedAt < holdMs;
        g.setFillColor (moving ? ink : dim);
        g.fillFittedText (yup::String (edits::spokenName (session.getModel(), row.param.node)) + "." + row.param.param, mono, r.removeFromLeft (labelW), yup::Justification::centerLeft);
        g.fillFittedText (format (row.param), mono, r.removeFromRight (valueW), yup::Justification::centerRight);
        auto bar = r.reduced (8.0f, 7.0f);
        g.setFillColor (faint);
        g.fillRect (bar);
        g.setFillColor (moving ? ink : dim);
        g.fillRect (bar.withWidth (bar.getWidth() * std::clamp (row.param.normalized, 0.0f, 1.0f)));
    }
    for (const auto& m : missing)
    {
        if (area.getHeight() < rowH)
            return;
        g.setFillColor (red);
        g.fillFittedText (yup::String (m) + "  (not in the rig: does nothing)", mono, area.removeFromTop (rowH), yup::Justification::centerLeft);
    }
}

} // namespace tubarig
