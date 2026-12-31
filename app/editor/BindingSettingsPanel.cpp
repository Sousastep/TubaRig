// SPDX-License-Identifier: GPL-2.0-or-later
#include "BindingSettingsPanel.h"
#include "app/ui/HelpText.h"
#include "app/ui/TextDraw.h"
#include "app/ui/Theme.h"

#include "engine/bindings/BindingDescriptions.h"
#include "engine/bindings/BindingEdits.h"
#include "engine/graph/BoundParams.h"
#include "engine/graph/RigEdits.h"
#include "engine/visuals/DrawRow.h"

#include <algorithm>
#include <cmath>

namespace tubarig
{

namespace
{
const yup::Color &ink = theme::colors.ink, &paper = theme::colors.surface, &dim = theme::colors.dim, &red = theme::colors.red;
constexpr float rowHeight = 20.0f, descriptionTop = 40.0f;

yup::Font panelFont() { return yup::ApplicationTheme::getGlobalTheme()->getDefaultMonospaceFont().withHeight (11.0f); }
yup::Font descriptionFont() { return panelFont().withHeight (10.0f); }

std::vector<std::string> split (const char* choices)
{
    std::vector<std::string> v;
    std::string cur;
    for (const char* c = choices; *c != 0; ++c)
    {
        if (*c == '|')
            v.push_back (cur), cur.clear();
        else
            cur += *c;
    }
    if (! cur.empty())
        v.push_back (cur);
    return v;
}

std::string prop (const yup::DataTree& t, const char* key) { return t.getProperty (yup::Identifier (key)).toString().toStdString(); }

/** The settings with a line of their own; the hidden ones come last. */
std::size_t numRows (const BindingBlockInfo& info)
{
    return static_cast<std::size_t> (std::count_if (info.settings.begin(), info.settings.end(), [] (const SettingSpec& s) { return s.kind != SettingSpec::Kind::hidden; }));
}

const DrawRowSpec* rowSpecOf (const SettingSpec& spec)
{
    for (int i = 0; i < numLookRows; ++i)
        if (std::string (spec.key) == lookRow (i).key)
            return &lookRow (i);
    for (int i = 0; i < numPaletteRows; ++i)
        if (std::string (spec.key) == paletteRow (i).key)
            return &paletteRow (i);
    for (int i = 0; i < numPatternRows; ++i)
        if (std::string (spec.key) == patternRow (i).key)
            return &patternRow (i);
    return nullptr;
}

const char* modeText (const std::string& mode)
{
    if (mode == "fixed") return "fixed: this value";
    if (mode == "song") return "song: drawn once a song";
    if (mode == "change") return "change: drawn when it comes up";
    if (mode == "opposite") return "opposite: minus what fade_in is";
    if (mode == "look") return "look: as the look says";
    if (mode == "driven") return "driven: by the slot's signal";
    if (mode == "mod_1") return "mod_1: by that inlet";
    if (mode == "mod_2") return "mod_2: by that inlet";
    return "random: drawn at each draw";
}

/** Why a block with a `node` setting is red: "no delay.feedback in the rig" (a Target), or the
    block it reads isn't chosen or isn't there. */
yup::String unresolvedText (const yup::DataTree& block, const RigModel& rig)
{
    const auto node = prop (block, "node"), type = block.getProperty (bids::type).toString().toStdString();
    if (type == "FromBindings")
    {
        const auto name = prop (block, "name");
        return name.empty() ? yup::String ("choose a To Visuals block (name)") : yup::String ("no To Visuals named ") + name + " in the bindings";
    }
    if (type == "GateState" || type == "LooperState" || type == "DelayState" || type == "FromRig")
    {
        const char* what = type == "GateState" ? "Noise Gate" : type == "FromRig" ? "VFX Send" : type == "DelayState" ? "Delay" : "Looper";
        return node.empty() ? yup::String ("choose a ") + what + " (node)" : yup::String ("no ") + what + " " + node + " in the rig";
    }
    const auto settings = bedits::settingsOf (block);
    if (const auto missing = missingParams (rig, settings); type == "Target" && targetParams (settings).size() > 1 && ! missing.empty())
    {
        yup::String names;
        for (const auto& m : missing)
            names << (names.isEmpty() ? "" : ", ") << yup::String (m.node) << "." << yup::String (m.param);
        return "not in the rig: " + names;
    }
    return yup::String ("no ") + node + "." + prop (block, "param") + " in the rig: does nothing";
}
} // namespace

BindingSettingsPanel::BindingSettingsPanel (RigSession& s, BlockDocument& d)
    : session (s)
    , document (d)
{
    addChildComponent (editAnchor);
    editAnchor.setWantsMouseEvents (false, false);  // only places the editor: clicks reach the rows
    textEditor.onCommit = [this] (const yup::String& text)
    {
        const auto* info = bedits::infoFor (document.get(), id);
        const int row = editRow;
        if (info == nullptr || row < 0 || row >= static_cast<int> (info->settings.size()))
            return;
        const auto& spec = info->settings[static_cast<std::size_t> (row)];
        if (spec.kind == SettingSpec::Kind::number)
            set (spec, text.trim().isEmpty() ? yup::var() : yup::var (text.getDoubleValue()));
        else if (spec.kind == SettingSpec::Kind::row)
            set (spec, text.trim().isEmpty() ? yup::var (yup::String (spec.defText)) : yup::var (yup::String (draw::modeOf (storedOr (spec.key, spec.defText))) + " " + text.trim()));
        else
            set (spec, text.trim());
        editAnchor.setVisible (false);
    };
}

void BindingSettingsPanel::show (const std::string& blockId)
{
    if (blockId != id || document.getRevision() != shownRevision || session.getRevision() != shownRigRevision)
    {
        if (blockId != id)
        {
            textEditor.close();
            hoverSetting = hoverPort = -1;
            hoverHeader = false;
            scroll = 0.0f;
        }
        id = blockId;
        shownRevision = document.getRevision();
        shownRigRevision = session.getRevision();  // a Target's block may have a new name
        repaint();
    }
}

float BindingSettingsPanel::descriptionLines (const BindingBlockInfo& info) const
{
    const yup::String d (info.description);
    return d.isEmpty() ? 0.0f : static_cast<float> (std::min (text::numLines (d, descriptionFont(), std::max (20.0f, getWidth() - 20.0f)), 6));
}

float BindingSettingsPanel::headerHeight() const
{
    // The id, the type, then the description wrapped on as many lines as it needs (at most 6):
    // the settings start below it, so nothing overlaps whatever the panel's width
    const auto* info = bedits::infoFor (document.get(), id);
    const float lines = info != nullptr ? descriptionLines (*info) : 0.0f;
    return descriptionTop + lines * text::lineHeight (descriptionFont()) + 8.0f;
}

yup::Rectangle<float> BindingSettingsPanel::valueBounds (int row) const
{
    // The names take what the longest needs (JetBrains Mono: 0.6 em a character), at most half
    std::size_t longest = 0;
    if (const auto* info = bedits::infoFor (document.get(), id))
        for (const auto& spec : info->settings)
            if (spec.kind != SettingSpec::Kind::hidden && spec.kind != SettingSpec::Kind::slot)
                longest = std::max (longest, std::string (spec.key).size());
    const float keyWidth = std::clamp (static_cast<float> (longest) * 11.0f * 0.6f + 18.0f, 80.0f, std::max (80.0f, getWidth() * 0.5f));
    return { keyWidth, headerHeight() + static_cast<float> (row) * rowHeight + 2.0f - scroll, getWidth() - keyWidth - 10.0f, rowHeight - 4.0f };
}

yup::Rectangle<float> BindingSettingsPanel::modeCell (yup::Rectangle<float> r) { return r.withWidth (std::min (50.0f, std::round (r.getWidth() * 0.45f))); }
yup::Rectangle<float> BindingSettingsPanel::textCell (yup::Rectangle<float> r) { return r.withTrimmedLeft (modeCell (r).getWidth() + 3.0f); }

yup::Rectangle<float> BindingSettingsPanel::slotCell (int row, int cell) const
{
    constexpr float tick = 18.0f, lock = 36.0f;
    const auto r = valueBounds (row);
    const float right = getWidth() - 10.0f, ticks = right - lock - 4.0f - tick * static_cast<float> (scenes::numLooks);
    if (cell == nameCell)
        return { 10.0f, r.getY(), ticks - 14.0f, r.getHeight() };
    if (cell == lockCell)
        return { right - lock, r.getY(), lock, r.getHeight() };
    return { ticks + tick * static_cast<float> (cell), r.getY(), tick - 2.0f, r.getHeight() };
}

std::string BindingSettingsPanel::storedOr (const char* key, const char* otherwise) const
{
    const auto v = prop (document.get().findBlock (yup::String (id)), key);
    return v.empty() ? std::string (otherwise) : v;
}

void BindingSettingsPanel::paintSlot (yup::Graphics& g, const yup::Font& font, int row)
{
    const auto& colors = theme::colors;
    const std::string key = "slot_" + std::to_string (row + 1);
    const auto ticks = scenes::ticksFrom (storedOr ((key + "_looks").c_str(), "all"));
    const int lock = std::atoi (storedOr ((key + "_lock").c_str(), "0").c_str()), drawn = sceneStatus.drawn[static_cast<std::size_t> (row)];
    const bool showing = sceneStatus.slot == row + 1;
    const auto name = storedOr (key.c_str(), "");
    const auto box = [&] (yup::Rectangle<float> r, const yup::String& label, bool filled, yup::Color with, bool faint)
    {
        if (filled)
        {
            g.setFillColor (with);
            g.fillRect (r);
        }
        g.setStrokeColor (faint ? dim : ink);
        g.strokeRect (r);
        g.setFillColor (filled ? colors.invertedInk : faint ? dim : ink);
        text::fillLine (g, label, font, r, yup::Justification::center);
    };
    const auto n = slotCell (row, nameCell);
    g.setStrokeColor (showing ? colors.blue : ink);
    g.strokeRect (n);
    g.setFillColor (showing ? colors.blue : name.empty() ? dim : ink);
    text::fillLine (g, name.empty() ? yup::String ("Slot ") + yup::String (row + 1) : yup::String (name), font, n.reduced (4.0f, 0.0f), yup::Justification::centerLeft);
    for (int l = 0; l < scenes::numLooks; ++l)
    {
        const bool ticked = ((ticks >> l) & 1u) != 0;
        box (slotCell (row, l), ticked ? yup::String (l + 1) : yup::String(), ticked, drawn == l + 1 ? colors.blue : colors.grey, ! ticked);
    }
    box (slotCell (row, lockCell), "lock", lock > 0, ink, lock == 0);
}

yup::String BindingSettingsPanel::scenesText() const
{
    const auto& model = document.get();
    std::vector<yup::String> names (static_cast<std::size_t> (scenes::numLooks) + 1);
    for (const auto& w : bedits::wires (model))
    {
        const int port = static_cast<int> (w.getProperty (bids::toPort));
        if (w.getProperty (bids::to).toString() != yup::String (id) || port < scenes::firstLook || port > scenes::idleLook)
            continue;
        const auto from = w.getProperty (bids::from).toString();
        const auto name = prop (model.findBlock (from), "name");
        names[static_cast<std::size_t> (port - scenes::firstLook)] = name.empty() ? from : yup::String (name);
    }
    yup::String looks, drawn;
    for (int l = 0; l < scenes::numLooks; ++l)
        if (const auto& n = names[static_cast<std::size_t> (l)]; n.isNotEmpty())
            looks << (looks.isEmpty() ? "Looks: " : ", ") << yup::String (l + 1) << " " << n;
    for (int s = 0; s < scenes::numSlots; ++s)
        if (const int d = sceneStatus.drawn[static_cast<std::size_t> (s)]; d > 0)
        {
            const std::string key = "slot_" + std::to_string (s + 1);
            drawn << (drawn.isEmpty() ? "This song: " : ", ") << yup::String (storedOr (key.c_str(), ("Slot " + std::to_string (s + 1)).c_str())) << " "
                  << names[static_cast<std::size_t> (d - 1)];
        }
    if (looks.isEmpty())
        looks = "Wire a Look into look_1, look_2 ... and it gets a number here.";
    return drawn.isEmpty() ? looks : looks + ". " + drawn + (sceneStatus.slot == 0 ? ". Now: idle." : ". Now on: blue.");
}

void BindingSettingsPanel::showValues (const std::vector<Signal>& values)
{
    if (values.size() < 4)
        return;
    const auto* info = bedits::infoFor (document.get(), id);
    if (info == nullptr || std::string (info->type) != "Scenes")
        return;
    const auto now = scenes::unpack (values[3]);
    if (now.slot != sceneStatus.slot || now.drawn != sceneStatus.drawn)
    {
        sceneStatus = now;
        repaint();
    }
}

void BindingSettingsPanel::clickSlot (int row, yup::Point<float> at)
{
    const std::string key = "slot_" + std::to_string (row + 1), looksKey = key + "_looks", lockKey = key + "_lock";
    if (slotCell (row, nameCell).contains (at))
    {
        edit (row, slotCell (row, nameCell), yup::String (storedOr (key.c_str(), "")));
        return;
    }
    yup::String changed, value;
    if (slotCell (row, lockCell).contains (at))
    {
        changed = yup::String (lockKey);
        const int drawn = sceneStatus.drawn[static_cast<std::size_t> (row)];
        value = storedOr (lockKey.c_str(), "0") != "0" ? yup::String ("0") : yup::String (drawn);
    }
    for (int l = 0; l < scenes::numLooks; ++l)
        if (slotCell (row, l).contains (at))
        {
            changed = yup::String (looksKey);
            value = yup::String (scenes::ticksText (scenes::ticksFrom (storedOr (looksKey.c_str(), "all")) ^ (1u << l)));
        }
    if (changed.isEmpty())
        return;
    bedits::set (document.getForEdit(), id, changed.toStdString().c_str(), value);
    document.commit();
    if (onCommitted)
        onCommitted();
    repaint();
}

void BindingSettingsPanel::edit (int row, yup::Rectangle<float> area, const yup::String& text)
{
    editRow = row;
    editAnchor.setBounds (area);
    editAnchor.setVisible (true);
    textEditor.open (editAnchor, text, this);
}

yup::String BindingSettingsPanel::valueOf (const SettingSpec& spec) const
{
    const auto v = prop (document.get().findBlock (yup::String (id)), spec.key);
    return yup::String (v);
}

void BindingSettingsPanel::paint (yup::Graphics& g)
{
    g.setFillColor (paper);
    g.fillAll();
    g.setStrokeColor (ink);
    g.setStrokeWidth (1.0f);
    g.strokeLine (0.5f, 0.0f, 0.5f, getHeight());

    const auto font = panelFont();
    portRows.clear();
    if (const auto* hovered = paletteType.empty() ? nullptr : bedits::infoForType (paletteType))
    {
        paintPaletteHelp (g, font, *hovered);
        return;
    }
    const auto block = document.get().findBlock (yup::String (id));
    const auto* info = bedits::infoFor (document.get(), id);
    g.setFillColor (ink);
    if (info == nullptr)
    {
        g.fillFittedText ("select one block", font, { 10.0f, 6.0f, getWidth() - 20.0f, 18.0f }, yup::Justification::centerLeft);
        paintHelp (g, font, nullptr);
        return;
    }

    const float top = headerHeight();
    const auto rowCount = numRows (*info);
    for (std::size_t i = 0; i < rowCount; ++i)
    {
        const auto& spec = info->settings[i];
        const auto r = valueBounds (static_cast<int> (i));
        if (r.getY() >= listBottom())
            break;  // under the help panel
        if (r.getBottom() <= top)
            continue;  // scrolled under the header
        if (spec.kind == SettingSpec::Kind::slot)
        {
            paintSlot (g, font, static_cast<int> (i));
            continue;
        }
        g.setFillColor (ink);
        text::fillLine (g, yup::String (spec.key), font, { 10.0f, r.getY(), r.getX() - 12.0f, r.getHeight() }, yup::Justification::centerLeft);
        auto v = valueOf (spec);
        bool isDefault = v.isEmpty();
        if (isDefault)
        {
            if (spec.kind == SettingSpec::Kind::choice)
                v = yup::String (spec.defaultChoice());
            else if (spec.kind == SettingSpec::Kind::number)
                v = yup::String (spec.def, 2).trimCharactersAtEnd ("0").trimCharactersAtEnd (".");
            else if (spec.kind == SettingSpec::Kind::midiIn || spec.kind == SettingSpec::Kind::midiOut)
                v = yup::String (spec.defText);
            else if (spec.kind == SettingSpec::Kind::row)
                v = yup::String (spec.defText);
            else if (spec.kind == SettingSpec::Kind::button)
                v = "click";
            else
                v = spec.kind == SettingSpec::Kind::text ? yup::String (spec.defText) : "(choose)";
        }
        else if (spec.kind == SettingSpec::Kind::node)
            v = yup::String (edits::spokenName (session.getModel(), v.toStdString()));
        g.setStrokeColor (ink);
        if (spec.kind == SettingSpec::Kind::row)
        {
            const auto m = modeCell (r), t = textCell (r);
            g.strokeRect (m);
            g.strokeRect (t);
            g.setFillColor (isDefault ? dim : ink);
            text::fillLine (g, yup::String (draw::modeOf (v.toStdString())), font, m.reduced (3.0f, 0.0f), yup::Justification::centerLeft);
            text::fillLine (g, yup::String (draw::valueOf (v.toStdString())), font, t.reduced (4.0f, 0.0f), yup::Justification::centerLeft);
            continue;
        }
        g.strokeRect (r);
        g.setFillColor (isDefault && spec.kind != SettingSpec::Kind::button ? dim : ink);
        text::fillLine (g, v, font, r.reduced (4.0f, 0.0f), yup::Justification::centerLeft);
    }

    // Ports, so wiring is easy to read
    float below = top + static_cast<float> (rowCount) * rowHeight + 12.0f - scroll;
    if (std::string (info->type) == "Scenes")
    {
        const auto t = scenesText();
        const int lines = std::min (text::numLines (t, font, getWidth() - 20.0f), 8);
        const float h = static_cast<float> (lines) * text::lineHeight (font);
        g.setFillColor (ink);
        text::fillLines (g, t, font, { 10.0f, below, getWidth() - 20.0f, h }, yup::Justification::topLeft, lines);
        below += h + 10.0f;
    }
    if (const auto params = targetParams (bedits::settingsOf (block)); std::string (info->type) == "Target" && params.size() > 1)
    {
        // The other parameters it moves, one a line
        g.setFillColor (dim);
        text::fillLine (g, "also moves", font, { 10.0f, below, getWidth() - 20.0f, 14.0f }, yup::Justification::centerLeft);
        below += 14.0f;
        g.setFillColor (ink);
        for (std::size_t i = 1; i < params.size(); ++i, below += 14.0f)
            text::fillLine (g, yup::String (edits::spokenName (session.getModel(), params[i].node) + "." + params[i].param), font,
                            { 18.0f, below, getWidth() - 28.0f, 14.0f }, yup::Justification::centerLeft);
        below += 8.0f;
    }
    const float y = paintPorts (g, font, *info, below);

    const auto unresolved = document.getUnresolved();
    if (std::find (unresolved.begin(), unresolved.end(), id) != unresolved.end())
    {
        g.setFillColor (red);
        const bool midi = std::any_of (info->settings.begin(), info->settings.end(), [] (const SettingSpec& sp)
                                       { return sp.kind == SettingSpec::Kind::midiIn || sp.kind == SettingSpec::Kind::midiOut; });
        text::fillLine (g, midi ? yup::String ("MIDI device ") + prop (block, "device") + " isn't on: does nothing"
                                : unresolvedText (block, session.getModel()), font,
                          { 10.0f, y + 4.0f, getWidth() - 20.0f, 16.0f }, yup::Justification::centerLeft);
    }

    // The header and the help panel cover what is scrolled under them
    g.setFillColor (paper);
    g.fillRect (yup::Rectangle<float> (1.0f, 0.0f, getWidth() - 1.0f, top - 2.0f));
    g.setFillColor (ink);
    text::fillLine (g, yup::String (id), font.withHeight (12.0f), { 10.0f, 4.0f, getWidth() - 20.0f, 18.0f }, yup::Justification::centerLeft);
    g.setFillColor (dim);
    text::fillLine (g, yup::String (info->type), font, { 10.0f, 22.0f, getWidth() - 20.0f, 16.0f }, yup::Justification::centerLeft);
    if (const int lines = static_cast<int> (descriptionLines (*info)); lines > 0)
        text::fillLines (g, yup::String (info->description), descriptionFont(),
                         { 10.0f, descriptionTop, getWidth() - 20.0f, static_cast<float> (lines) * text::lineHeight (descriptionFont()) },
                         yup::Justification::topLeft, lines);
    contentHeight = y + scroll - top + 24.0f;
    paintHelp (g, font, info);
}

bool BindingSettingsPanel::mouseWheel (const yup::MouseEvent&, const yup::MouseWheelData& wheel)
{
    if (! paletteType.empty())
        return false;
    const float to = std::clamp (scroll - wheel.getDeltaY() * 20.0f, 0.0f, std::max (0.0f, contentHeight - (listBottom() - headerHeight())));
    if (to != scroll)
    {
        textEditor.close();  // its row scrolls away
        scroll = to;
        setHover (-1, -1, false);
        repaint();
    }
    return true;
}

void BindingSettingsPanel::resized()
{
    // The rows move when the description wraps differently
    if (std::abs (getWidth() - laidOutWidth) > 0.5f)
        textEditor.close();
    scroll = 0.0f;
    laidOutWidth = getWidth();
}

float BindingSettingsPanel::listBottom() const
{
    // The help panel: about a third of the height, as in the Rig inspector
    return getHeight() - std::clamp (getHeight() * 0.3f, 96.0f, 180.0f);
}

void BindingSettingsPanel::setHover (int setting, int port, bool header)
{
    if (setting != hoverSetting || port != hoverPort || header != hoverHeader)
    {
        hoverSetting = setting;
        hoverPort = port;
        hoverHeader = header;
        repaint();
    }
}

void BindingSettingsPanel::mouseMove (const yup::MouseEvent& e)
{
    const auto p = e.getPosition();
    const auto* info = paletteType.empty() ? bedits::infoFor (document.get(), id) : nullptr;
    if (info == nullptr || p.getY() >= listBottom())
    {
        setHover (-1, -1, false);
        return;
    }
    int setting = -1, port = -1;
    const bool inHeader = p.getY() < headerHeight() - 4.0f;
    for (std::size_t i = 0; i < numRows (*info); ++i)
        if (const auto r = valueBounds (static_cast<int> (i)); p.getY() >= r.getY() - 2.0f && p.getY() < r.getBottom() + 2.0f)
            setting = static_cast<int> (i);
    for (std::size_t i = 0; i < portRows.size(); ++i)
        if (portRows[i].bounds.contains (p))
            port = static_cast<int> (i);
    if (inHeader)
        setting = port = -1;  // the rows scroll under it
    setHover (setting, port, inHeader);
}

void BindingSettingsPanel::mouseExit (const yup::MouseEvent&)
{
    setHover (-1, -1, false);
}

void BindingSettingsPanel::paintHelp (yup::Graphics& g, const yup::Font& font, const BindingBlockInfo* info)
{
    HelpText help;
    float highest = headerHeight();
    if (info != nullptr && hoverHeader)
    {
        help.title = info->type;
        help.body = yup::String (bdescriptions::about (info->type));
    }
    else if (info != nullptr && hoverSetting >= 0 && hoverSetting < static_cast<int> (info->settings.size()))
    {
        const auto& spec = info->settings[static_cast<std::size_t> (hoverSetting)];
        highest = valueBounds (hoverSetting).getBottom() + 2.0f;  // what is pointed at stays in view
        help.title = spec.key;
        if (spec.kind == SettingSpec::Kind::number)
            help.detail = "default " + yup::String (spec.def, 2).trimCharactersAtEnd ("0").trimCharactersAtEnd (".");
        else if (spec.kind == SettingSpec::Kind::choice)
            help.detail = "default " + yup::String (spec.defaultChoice());
        else if (spec.kind == SettingSpec::Kind::row)
            help.detail = "default " + yup::String (spec.defText);
        help.body = yup::String (bdescriptions::settingText (info->type, spec.key));
        if (spec.kind == SettingSpec::Kind::row)  // a list is often too long for its box
            help.body = "Now: " + yup::String (storedOr (spec.key, spec.defText)) + ". " + help.body;
    }
    else if (info != nullptr && hoverPort >= 0 && hoverPort < static_cast<int> (portRows.size()))
    {
        const auto& row = portRows[static_cast<std::size_t> (hoverPort)];
        highest = row.bounds.getBottom();
        const auto& ports = row.input ? info->inputs : info->outputs;
        if (row.index < static_cast<int> (ports.size()))
        {
            const auto& p = ports[static_cast<std::size_t> (row.index)];
            help.title = yup::String (row.input ? "inlet " : "outlet ") + yup::String (row.index + 1) + ": " + p.name;
            help.detail = toString (p.type);
            help.body = yup::String (bdescriptions::portText (info->type, row.input, p.name));
        }
    }

    const auto panelFrom = [this] (float top) { return yup::Rectangle<float> (0.0f, top, getWidth(), getHeight() - top); };
    if (help.title.isEmpty())
    {
        const auto panel = panelFrom (listBottom());
        const auto area = HelpText::textArea (panel);
        HelpText::paintPanel (g, panel, paper);
        g.setFillColor (dim);
        text::fillLines (g, info != nullptr ? "Point at a setting, a port, or the block's name to see what it does."
                                            : "Point at a block (in the palette or on the canvas) to see what it does, or select one for its settings.",
                         font, area, yup::Justification::topLeft, std::max (1, static_cast<int> (area.getHeight() / text::lineHeight (font))));
        return;
    }

    const float top = textEditor.isOpen() ? listBottom() : help.top (font, getLocalBounds(), listBottom(), highest);
    HelpText::paintPanel (g, panelFrom (top), paper);
    help.paint (g, font, panelFrom (top));
}

void BindingSettingsPanel::showPaletteHelp (const std::string& type)
{
    if (type != paletteType)
    {
        paletteType = type;
        repaint();
    }
}

float BindingSettingsPanel::paintPorts (yup::Graphics& g, const yup::Font& font, const BindingBlockInfo& info, float y)
{
    const auto ports = [&] (const char* title, const std::vector<BindingPort>& list)
    {
        if (list.empty())
            return;
        g.setFillColor (dim);
        text::fillLine (g, yup::String (title), font, { 10.0f, y, getWidth() - 20.0f, 14.0f }, yup::Justification::centerLeft);
        y += 14.0f;
        for (std::size_t i = 0; i < list.size(); ++i, y += 14.0f)
        {
            portRows.push_back ({ { 10.0f, y, getWidth() - 20.0f, 14.0f }, &list == &info.inputs, static_cast<int> (i) });
            text::fillLine (g, yup::String (static_cast<int> (i)) + "  " + list[i].name + "  " + toString (list[i].type), font,
                              { 18.0f, y, getWidth() - 28.0f, 14.0f }, yup::Justification::centerLeft);
        }
        y += 6.0f;
    };
    ports ("inlets", info.inputs);
    ports ("outlets", info.outputs);
    return y;
}

void BindingSettingsPanel::paintPaletteHelp (yup::Graphics& g, const yup::Font& font, const BindingBlockInfo& info)
{
    // The block as it would arrive: its type, what it does (wrapped), its ports
    const float width = getWidth() - 20.0f;
    g.setFillColor (ink);
    text::fillLine (g, yup::String (info.type), font.withHeight (12.0f), { 10.0f, 4.0f, width, 18.0f }, yup::Justification::centerLeft);
    float y = 26.0f;
    const auto about = bdescriptions::about (info.type);
    const yup::String description (about.empty() ? info.description : about.c_str());
    if (description.isNotEmpty())
    {
        const int lines = std::min (text::numLines (description, font, width), 8);
        const float h = static_cast<float> (lines) * text::lineHeight (font);
        text::fillLines (g, description, font, { 10.0f, y, width, h }, yup::Justification::topLeft, lines);
        y += h;
    }
    paintPorts (g, font, info, y + 10.0f);
}

void BindingSettingsPanel::mouseDown (const yup::MouseEvent& e)
{
    const auto* info = bedits::infoFor (document.get(), id);
    if (info == nullptr || e.getPosition().getY() >= listBottom() || e.getPosition().getY() < headerHeight() - 4.0f)
        return;
    for (std::size_t i = 0; i < numRows (*info); ++i)
    {
        const auto r = valueBounds (static_cast<int> (i));
        const auto& spec = info->settings[i];
        const yup::Rectangle<float> wide (10.0f, r.getY(), r.getRight() - 10.0f, r.getHeight());  // room for a menu or a list
        if (spec.kind == SettingSpec::Kind::slot)
        {
            if (e.getPosition().getY() >= r.getY() && e.getPosition().getY() <= r.getBottom())
            {
                clickSlot (static_cast<int> (i), e.getPosition());
                return;
            }
            continue;
        }
        if (! r.contains (e.getPosition()))
            continue;
        if (spec.kind == SettingSpec::Kind::button)
        {
            document.press (id);
            return;
        }
        if (spec.kind == SettingSpec::Kind::row && textCell (r).contains (e.getPosition()))
        {
            edit (static_cast<int> (i), wide, yup::String (draw::valueOf (storedOr (spec.key, spec.defText))));
            return;
        }
        if (spec.kind == SettingSpec::Kind::number || spec.kind == SettingSpec::Kind::text)
        {
            auto v = valueOf (spec);
            if (v.isEmpty() && spec.kind == SettingSpec::Kind::number)
                v = yup::String (spec.def);
            edit (static_cast<int> (i), r, v);
        }
        else
        {
            choose (spec, spec.kind == SettingSpec::Kind::row ? wide : r);
        }
        return;
    }
}

void BindingSettingsPanel::choose (const SettingSpec& spec, yup::Rectangle<float> area)
{
    std::vector<std::pair<std::string, std::string>> items;  // value, label
    const auto block = document.get().findBlock (yup::String (id));
    const auto& rig = session.getModel().getTree();
    const auto rigNode = session.getModel().findNode (yup::String (prop (block, "node")));
    switch (spec.kind)
    {
        case SettingSpec::Kind::choice:
            for (const auto& c : split (spec.choices))
                items.push_back ({ c, c });
            break;
        case SettingSpec::Kind::row:
            // The row with each mode, its value kept where it fits
            if (const auto* row = rowSpecOf (spec))
                for (const auto& m : split (spec.choices))
                    items.push_back ({ draw::withMode (storedOr (spec.key, spec.defText), m, *row), modeText (m) });
            break;
        case SettingSpec::Kind::node:
            for (int i = 0; i < rig.getNumChildren(); ++i)
                if (rig.getChild (i).getType() == ids::Node
                    && (spec.choices[0] == 0 || rig.getChild (i).getProperty (ids::type).toString() == spec.choices))
                {
                    const auto nid = rig.getChild (i).getProperty (ids::id).toString().toStdString();
                    const auto spoken = edits::spokenName (session.getModel(), nid);
                    items.push_back ({ nid, spoken + "  (" + (spoken != nid ? nid : rig.getChild (i).getProperty (ids::type).toString().toStdString()) + ")" });
                }
            break;
        case SettingSpec::Kind::toVisuals:
            for (const auto& name : visuals::toVisualsNames (session.getBindings()))
                items.push_back ({ name, name });
            if (items.empty())
                items.push_back ({ "", "(name a ToVisuals block in Bindings)" });
            break;
        case SettingSpec::Kind::param:
            if (const auto* entry = rigNode.isValid() ? findCatalogEntry (rigNode.getProperty (ids::type).toString().toStdString(),
                                                                          rigNode.getProperty (ids::variant).toString().toStdString())
                                                      : nullptr)
                for (const auto& p : entry->params)
                    items.push_back ({ p.id, std::string (p.id) + "  " + p.name });
            break;
        case SettingSpec::Kind::arg:
        {
            const auto action = prop (block, "action");
            if (action.empty() || action == "bypass")
                items = { { "toggle", "toggle" }, { "on", "on" }, { "off", "off" } };
            else if (action == "variant")
            {
                items = { { "next", "next" }, { "prev", "prev" } };
                if (rigNode.isValid())
                    for (const auto& v : variantsOf (rigNode.getProperty (ids::type).toString().toStdString()))
                        items.push_back ({ v, v });
            }
            else
            {
                for (const auto& f : RigSession::getPresetDirectory().findChildFiles (yup::File::findFiles, false, "*.tubarig.json"))
                {
                    const auto name = f.getFileName().upToFirstOccurrenceOf (".tubarig.json", false, true).toStdString();
                    items.push_back ({ name, name });
                }
            }
            break;
        }
        case SettingSpec::Kind::midiIn:
        case SettingSpec::Kind::midiOut:
        {
            const bool input = spec.kind == SettingSpec::Kind::midiIn;
            if (input)
                items.push_back ({ "any", "any device" });
            if (midiDevices)
                for (const auto& d : midiDevices (input))
                    items.push_back ({ "\x01" + d.identifier + "\x01" + d.name, d.name });
            const auto current = prop (block, spec.key);
            if (! current.empty() && current != "any"
                && std::none_of (items.begin(), items.end(), [&] (const auto& i) { return i.second == current; }))
                items.push_back ({ "\x01" + prop (block, "device_id") + "\x01" + current, current + "  (not on)" });
            if (items.empty())
                items.push_back ({ "", "(switch a device on with MIDI...)" });
            break;
        }
        case SettingSpec::Kind::number:
        case SettingSpec::Kind::slot:
        case SettingSpec::Kind::button:
        case SettingSpec::Kind::hidden:
        case SettingSpec::Kind::text: break;
    }
    if (items.empty())
        return;

    const auto current = spec.kind == SettingSpec::Kind::row ? storedOr (spec.key, spec.defText) : valueOf (spec).toStdString();
    menu = yup::PopupMenu::create (yup::PopupMenu::Options().withParentComponent (this).withTargetArea (area));
    for (std::size_t i = 0; i < items.size(); ++i)
        menu->addItem (yup::String (items[i].second), static_cast<int> (i) + 1, true, items[i].first == current || (! current.empty() && items[i].second == current));
    menu->show ([this, spec, items] (int chosen)
    {
        if (chosen > 0 && ! items[static_cast<std::size_t> (chosen - 1)].first.empty())
            set (spec, yup::String (items[static_cast<std::size_t> (chosen - 1)].first));
    });
}

void BindingSettingsPanel::set (const SettingSpec& spec, const yup::var& value)
{
    if (spec.kind == SettingSpec::Kind::midiIn || spec.kind == SettingSpec::Kind::midiOut)
    {
        // A device: "any", or "\x01<identifier>\x01<name>" from the menu; the name is shown and
        // matched when the identifier isn't open (same model, another unit)
        const auto v = value.toString();
        if (v.isEmpty())
            return;
        const bool chosen = v.startsWithChar (1);
        const auto identifier = chosen ? v.fromFirstOccurrenceOf ("\x01", false, false).upToFirstOccurrenceOf ("\x01", false, false) : yup::String();
        const auto name = chosen ? v.fromLastOccurrenceOf ("\x01", false, false) : v;
        bedits::set (document.getForEdit(), id, { { spec.key, name }, { "device_id", identifier } });
    }
    else if (spec.kind == SettingSpec::Kind::node)
    {
        // Record the node's type too, so the Target can fall back to it (§A7)
        const auto node = session.getModel().findNode (value.toString());
        bedits::set (document.getForEdit(), id,
                     { { spec.key, value }, { "node_type", node.isValid() ? node.getProperty (ids::type) : yup::var ("") } });
    }
    else
    {
        bedits::set (document.getForEdit(), id, spec.key, value);
    }
    document.commit();
    if (onCommitted)
        onCommitted();
    repaint();
}

} // namespace tubarig
