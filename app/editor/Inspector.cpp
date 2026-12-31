// SPDX-License-Identifier: GPL-2.0-or-later
#include "Inspector.h"
#include "app/ui/PanelMenu.h"
#include "app/ui/ScriptFiles.h"
#include "app/ui/TextDraw.h"
#include "app/ui/Theme.h"

#include "engine/core/ScriptHost.h"
#include "engine/dsp/SampleFile.h"
#include "engine/graph/RigEdits.h"

#include <algorithm>
#include <cmath>
#include <string_view>

namespace tubarig
{

namespace
{
const yup::Color &ink = theme::colors.ink, &border = theme::colors.line, &surface = theme::colors.surface, &invertedInk = theme::colors.invertedInk, &fill = theme::colors.fill, &dim = theme::colors.dim,
                 &blue = theme::colors.blue;
constexpr float rowHeight = 20.0f, headerHeight = 44.0f, labelWidth = 92.0f;

yup::Font labelFont() { return yup::ApplicationTheme::getGlobalTheme()->getDefaultMonospaceFont().withHeight (11.0f); }

std::string prop (const yup::DataTree& t, const yup::Identifier& p) { return t.getProperty (p).toString().toStdString(); }

float toNorm (const ParamSpec& s, float v) { return toNormalized (s, v); }
float fromNorm (const ParamSpec& s, float t) { return fromNormalized (s, t); }

yup::String format (const ParamSpec& s, float v)
{
    if (s.taper == Taper::toggle)
        return v >= 0.5f ? "on" : "off";
    if (const auto name = choiceName (s, v); ! name.empty())
        return yup::String (name.data(), name.size());
    if (isOff (s, v))
        return yup::String ("-inf ") + s.unit;
    const float a = std::abs (v);
    const int decimals = s.taper == Taper::integer || a >= 100.0f ? 0 : (a >= 10.0f ? 1 : 2);
    return yup::String (v, decimals) + (*s.unit != 0 ? " " + yup::String (s.unit) : yup::String());
}

/** The value as the type-in editor opens with it: the choice's name, or the number without its unit. */
yup::String editText (const ParamSpec& s, float v)
{
    if (const auto name = choiceName (s, v); ! name.empty())
        return yup::String (name.data(), name.size());
    if (isOff (s, v))
        return "-inf";
    if (s.taper == Taper::integer)
        return yup::String (static_cast<int> (std::lround (v)));
    return yup::String (v, 4).trimCharactersAtEnd ("0").trimCharactersAtEnd (".");
}
} // namespace

Inspector::Inspector (RigSession& s, Engine& e)
    : session (s)
    , engine (e)
{
    addChildComponent (editAnchor);
    editAnchor.setWantsMouseEvents (false, false);  // only places the editor: clicks reach the rows
    addChildComponent (nameAnchor);
    nameAnchor.setWantsMouseEvents (false, false);
    nameEditor.onCommit = [this] (const yup::String& typed)
    {
        if (preview != nullptr || ! edits::setName (session.getModelForEdit(), id, typed.toStdString()))
            return;
        session.commit (false);  // a name doesn't change the sound
        repaint();
        if (onCommitted)
            onCommitted();
    };
    valueEditor.onCommit = [this] (const yup::String& typed)
    {
        const auto* sp = specs();
        if (sp == nullptr)
            return;
        for (const auto& spec : *sp)
            if (editParam == spec.id)
            {
                if (isBound (spec))
                    return;  // a binding took it while the editor was open
                if (const auto v = parseParamValue (spec, typed.toStdString()))
                {
                    write (spec, *v, true);
                    session.getModelForEdit().getUndoManager().beginNewTransaction();
                    session.commit();
                    if (onCommitted)
                        onCommitted();
                }
                return;
            }
    };
}

void Inspector::show (const std::string& blockId)
{
    if (blockId != id)
    {
        id = blockId;
        if (picker != nullptr)
            picker->clearSearch();
        valueEditor.close();
        nameEditor.close();
        scroll = 0.0f;
        dragRow = -1;
        hoverRow = -1;
        hoverHeader = false;
        clearMark();
        repaint();
    }
    else if (session.getRevision() != shownRevision)
    {
        repaint();
    }
    shownRevision = session.getRevision();
    refreshControls();
    refreshBound();
    refreshReadout();
    placePicker();
}

void Inspector::refreshControls()
{
    auto now = isPlugin() || isScript() ? edits::paramsOf (model(), id) : std::vector<ParamSpec>();
    const auto same = [] (const ParamSpec& a, const ParamSpec& b) { return a.id == b.id && a.name == b.name && a.def == b.def; };  // the names are kept for good
    if (! std::equal (now.begin(), now.end(), ownSpecs.begin(), ownSpecs.end(), same))
    {
        valueEditor.close();
        dragRow = -1;
        hoverRow = -1;
        ownSpecs = std::move (now);
        laidOut = nullptr;
        scroll = std::clamp (scroll, 0.0f, maxScroll());
        repaint();
    }
    if (isScript())
        if (const auto node = liveNode())
            if (auto problem = node->scriptProblem(); problem != scriptProblem)
            {
                scriptProblem = std::move (problem);
                repaint();
            }
    std::vector<yup::String> texts;
    if (plugins != nullptr && preview == nullptr)
        for (const auto& spec : ownSpecs)
            if (const int slot = plugincontrols::slotOf (spec.id); slot >= 0)
            {
                const auto live = bound.find (spec.id);
                const float v = live != bound.end() ? live->second : valueOf (spec);
                texts.push_back (yup::String::fromUTF8 (plugins->controlText (id, slot, v * 0.01f).c_str()));
            }
    if (texts != controlTexts)
    {
        controlTexts = std::move (texts);
        repaint();
    }
    if (picker != nullptr)
    {
        const bool configuring = preview == nullptr && plugins->isConfiguring (id);
        picker->setConfiguring (configuring);
        if (const auto problem = plugins->takeConfigureProblem(); ! problem.empty())
            picker->say (problem);
    }
}

yup::String Inspector::textOf (const ParamSpec& spec, float v) const
{
    // The controls are the first rows
    if (! ownSpecs.empty() && plugincontrols::slotOf (spec.id) >= 0)
        for (std::size_t i = 0; i < std::min (ownSpecs.size(), controlTexts.size()); ++i)
            if (ownSpecs[i].id == spec.id && controlTexts[i].isNotEmpty())
                return controlTexts[i];
    return format (spec, v);
}

yup::Rectangle<float> Inspector::barOf (int row) const
{
    // The bar keeps its height, centred in a row a wrapped name made taller
    const auto r = rowBounds (row);
    const float removeWidth = removeArea (row).isEmpty() ? 0.0f : rowHeight - 2.0f;
    return { labelWidth, r.getCenterY() - (rowHeight - 6.0f) * 0.5f, getWidth() - labelWidth - 10.0f - removeWidth, rowHeight - 6.0f };
}

yup::Rectangle<float> Inspector::removeArea (int row) const
{
    if (plugins == nullptr || preview != nullptr || row < 0 || row >= static_cast<int> (ownSpecs.size())
        || plugincontrols::slotOf (ownSpecs[static_cast<std::size_t> (row)].id) < 0 || ! plugins->isConfiguring (id))
        return {};
    const auto r = rowBounds (row);
    return { getWidth() - 10.0f - (rowHeight - 6.0f), r.getCenterY() - (rowHeight - 6.0f) * 0.5f, rowHeight - 6.0f, rowHeight - 6.0f };
}

float Inspector::maxScroll() const
{
    // A Plugin's list comes after the rows, never smaller than it needs
    const float list = picker != nullptr && preview == nullptr && isPlugin() ? 4.0f + PluginPicker::minHeight : 0.0f;
    return std::max (0.0f, contentHeight() + list - (listBottom() - headerHeight));
}

void Inspector::setPlugins (PluginManager& p)
{
    plugins = &p;
    picker = std::make_unique<PluginPicker> (p);
    addChildComponent (*picker);
    picker->onOpenWindow = [this] { openPluginWindow(); };
    picker->onConfigure = [this]
    {
        if (preview == nullptr)
            picker->say (plugins->configure (id, ! plugins->isConfiguring (id)));
        refreshControls();
        repaint();
    };
    picker->onChoose = [this] (const std::string& ref)
    {
        if (isPlugin() && preview == nullptr && ref != edits::filePath (model(), id, "plugin"))
            setPath ("plugin", ref);
    };
}

bool Inspector::isPlugin() const
{
    const auto node = model().findNode (yup::String (id));
    return node.isValid() && prop (node, ids::type) == "Plugin";
}

bool Inspector::isScript() const
{
    const auto node = model().findNode (yup::String (id));
    return node.isValid() && prop (node, ids::type) == "Script";
}

void Inspector::chooseScript (yup::Rectangle<float> area)
{
    constexpr int editItem = 1, fileItem = 2, firstFile = 10;
    const auto examples = scriptfiles::list (scriptfiles::exampleFolder()), own = scriptfiles::list (scriptfiles::ownFolder());
    menu = yup::PopupMenu::create (panelMenuOptions (*this, area));
    menu->addItem (edits::script (model(), id).empty() ? "Write one..." : "Edit...", editItem);
    int item = firstFile;
    for (const auto* files : { &examples, &own })
    {
        if (files->empty())
            continue;
        menu->addSeparator();
        for (const auto& f : *files)
            menu->addItem (f.getFileNameWithoutExtension(), item++);
    }
    menu->addSeparator();
    menu->addItem ("File...", fileItem);
    menu->show ([this, examples, own, block = id] (int chosen)
    {
        if (chosen == 0 || block != id)
            return;
        if (chosen == editItem && onEditScript)
            onEditScript (id, std::nullopt);
        if (const auto i = static_cast<std::size_t> (std::max (0, chosen - firstFile)); chosen >= firstFile && i < examples.size() + own.size())
            useScript ((i < examples.size() ? examples[i] : own[i - examples.size()]).loadFileAsString().toStdString());
        if (chosen != fileItem)
            return;
        chooser = yup::FileChooser::create ("Choose a script", scriptfiles::ownFolder().isDirectory() ? scriptfiles::ownFolder() : yup::File::getSpecialLocation (yup::File::userDocumentsDirectory), "*.ydsp");
        chooser->browseForFileToOpen ([this, block, alive = SafePointer<yup::Component> (this)] (bool success, const yup::Array<yup::File>& results)
        {
            if (alive != nullptr && success && ! results.isEmpty() && block == id)
                useScript (results[0].loadFileAsString().toStdString());
        });
    });
}

void Inspector::useScript (const std::string& source)
{
    auto* host = ScriptHost::current();
    if (host == nullptr || preview != nullptr)
        return;
    if (! host->tryOut (source).empty())
    {
        if (onEditScript)
            onEditScript (id, source);  // shows what is wrong; the old one plays on
        return;
    }
    if (! edits::setScript (session.getModelForEdit(), id, source))
        return;
    session.commit();
    refreshControls();
    if (onCommitted)
        onCommitted();
    repaint();
}

void Inspector::paintScriptRow (yup::Graphics& g, const yup::Font& font) const
{
    const auto r = rowBounds (static_cast<int> (specs()->size()));
    if (r.getBottom() < headerHeight || r.getY() > listBottom())
        return;
    g.setFillColor (ink);
    g.fillFittedText ("Script", font, { 10.0f, r.getY(), labelWidth - 12.0f, r.getHeight() }, yup::Justification::centerLeft);
    const auto bar = yup::Rectangle<float> (labelWidth, r.getCenterY() - (rowHeight - 6.0f) * 0.5f, getWidth() - labelWidth - 10.0f, rowHeight - 6.0f);
    auto inner = bar.reduced (4.0f, 0.0f);
    text::fillLine (g, "v", font, inner.removeFromRight (10.0f), yup::Justification::centerRight);
    const auto source = edits::script (model(), id);
    auto name = scripts::declared (source, "name");
    if (name.empty())
        name = source.empty() ? "choose one" : "without a name";
    const auto live = preview == nullptr ? liveNode() : nullptr;
    const bool problem = live != nullptr && live->getScript() == source && ! live->scriptProblem().empty();
    g.setFillColor (problem ? theme::colors.red : (source.empty() ? dim : ink));
    text::fillLine (g, yup::String::fromUTF8 (name.c_str()) + (problem ? " (!)" : ""), font, inner.withTrimmedRight (6.0f), yup::Justification::centerLeft);
    g.setStrokeColor (border);
    g.strokeRect (bar);
}

void Inspector::openPluginWindow()
{
    if (plugins != nullptr)
        picker->say (plugins->openWindow (id));
}

void Inspector::placePicker()
{
    if (picker == nullptr)
        return;
    // From the last row to the help, however tall that is now; with many controls, scroll down to it
    const float top = headerHeight + rowTops().back() + 4.0f - scroll;
    const float bottom = helpTop (hoverHelp(), labelFont());
    const bool wanted = preview == nullptr && paletteEntry == nullptr && isPlugin() && bottom - top >= 70.0f;
    if (picker->isVisible() != wanted)
        picker->setVisible (wanted);
    if (! wanted)
        return;
    if (const yup::Rectangle<float> area { 1.0f, top, getWidth() - 1.0f, bottom - top }; picker->getBounds() != area)
        picker->setBounds (area);
    picker->show (edits::filePath (model(), id, "plugin"));
}

void Inspector::showParam (const std::string& paramId)
{
    const auto* s = specs();
    if (s == nullptr)
        return;
    const auto it = std::find_if (s->begin(), s->end(), [&] (const ParamSpec& p) { return paramId == p.id; });
    if (it == s->end())
        return clearMark();
    const auto& t = rowTops();
    const auto row = static_cast<std::size_t> (it - s->begin());
    const float view = listBottom() - headerHeight;
    if (view > 0.0f && (t[row] < scroll || t[row + 1] > scroll + view))
    {
        valueEditor.close();  // its row scrolls away
        scroll = std::clamp ((t[row] + t[row + 1] - view) * 0.5f, 0.0f, maxScroll());
    }
    markedParam = paramId;
    markedSince = yup::Time::getMillisecondCounterHiRes();
    markFrames.setActive (true);
    repaint();
}

void Inspector::clearMark()
{
    if (markedParam.empty())
        return;
    markedParam.clear();
    markFrames.setActive (false);
    repaint();
}

void Inspector::tickMark()
{
    if (yup::Time::getMillisecondCounterHiRes() - markedSince >= flash::seconds * 1000.0)
        markFrames.setActive (false);
    repaint();
}

void Inspector::paintMark (yup::Graphics& g, yup::Rectangle<float> row) const
{
    // Bound rows are outlined in blue already: this fills the whole row, strongest while it flashes
    const float level = flash::level ((yup::Time::getMillisecondCounterHiRes() - markedSince) * 0.001, theme::reduceMotion());
    const auto r = row.reduced (3.0f, 0.0f);
    g.setFillColor (theme::colors.focus.withAlpha (0.2f + 0.35f * level));
    g.fillRect (r);
    g.setStrokeColor (theme::colors.focus);
    g.setStrokeWidth (2.0f);
    g.strokeRect (r.reduced (1.0f));
    g.setStrokeWidth (1.0f);
}

void Inspector::showPaletteHelp (const CatalogEntry* e)
{
    if (e != paletteEntry)
    {
        paletteEntry = e;
        placePicker();
        repaint();
    }
}

yup::String Inspector::pairName (int firstChannel)
{
    return yup::String (firstChannel + 1) + "-" + yup::String (firstChannel + 2);
}

Inspector::DeviceMenu Inspector::deviceMenuOf (const ParamSpec& spec) const
{
    const std::string_view p (spec.id);
    if (p != "first_channel" && p != "channel")
        return DeviceMenu::none;
    const auto node = model().findNode (yup::String (id));
    if (! node.isValid())
        return DeviceMenu::none;
    const auto type = prop (node, ids::type);
    if (p == "first_channel" && type == "Output")
        return DeviceMenu::outputPair;
    if (p == "channel" && type == "Input")
        return DeviceMenu::inputChannel;
    return DeviceMenu::none;
}

yup::String Inspector::deviceMenuText (DeviceMenu kind, int channel) const
{
    if (kind == DeviceMenu::inputChannel)
    {
        if (inputChannelNames)
            if (const auto names = inputChannelNames(); channel >= 0 && static_cast<std::size_t> (channel) < names.size())
                return names[static_cast<std::size_t> (channel)];
        return yup::String (channel + 1);
    }
    if (outputPairNames && channel % 2 == 0)
    {
        const auto names = outputPairNames();
        if (const auto k = static_cast<std::size_t> (channel / 2); k < names.size())
            return names[k];
    }
    return pairName (channel);
}

void Inspector::chooseDeviceChannel (const ParamSpec& spec, yup::Rectangle<float> area)
{
    // Output: stereo pairs, the value their first channel (0, 2, 4, ...). Input: mono channels
    const auto kind = deviceMenuOf (spec);
    const bool input = kind == DeviceMenu::inputChannel;
    const int step = input ? 1 : 2;
    auto names = input ? (inputChannelNames ? inputChannelNames() : std::vector<yup::String>())
                       : (outputPairNames ? outputPairNames() : std::vector<yup::String>());
    if (names.empty())  // no device (--no-audio): the usual channels
        for (int ch = 0; ch < 16; ch += step)
            names.push_back (input ? yup::String (ch + 1) : pairName (ch));
    const int current = static_cast<int> (std::lround (valueOf (spec)));

    menu = yup::PopupMenu::create (panelMenuOptions (*this, area));
    for (std::size_t k = 0; k < names.size(); ++k)
        menu->addItem (names[k], static_cast<int> (k) + 1, true, current == static_cast<int> (k) * step);
    if (current % step != 0 || current / step >= static_cast<int> (names.size()))  // an odd or out-of-range channel from a file
        menu->addItem ((input ? yup::String (current + 1) : pairName (current)) + " (not on this device)", 1000, false, true);
    const std::string specId = spec.id;
    menu->show ([this, specId, step] (int chosen)
    {
        const auto* s = specs();
        if (chosen <= 0 || chosen >= 1000 || s == nullptr)
            return;
        for (const auto& sp : *s)
            if (specId == sp.id)
            {
                write (sp, static_cast<float> ((chosen - 1) * step), true);
                session.commit();
                if (onCommitted)
                    onCommitted();
            }
    });
}

void Inspector::refreshBound()
{
    std::map<std::string, float> now;
    if (! id.empty() && preview == nullptr)
        for (const auto& b : session.getBoundParams())
            if (b.node == id)
                now[b.param] = b.value;
    if (now != bound)
    {
        bound = std::move (now);
        repaint();
    }
}

void Inspector::refreshReadout()
{
    Readout now;
    if (const auto* e = preview == nullptr ? entry() : nullptr; e != nullptr && e->type == "Pitch Tracker")
    {
        // Of the sound wired into it, else the engine's analysis of the tuba
        auto a = engine.getAnalysis();
        auto onsets = engine.getOnsetCount();
        if (const auto node = liveNode())
            node->readAnalysis (a, onsets);

        yup::String note ("-"), hz ("-");
        if (a.pitchHz > 0.0f)
        {
            static const char* names[] = { "C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" };
            const double midi = 69.0 + 12.0 * std::log2 (static_cast<double> (a.pitchHz) / 440.0);
            const int nearest = static_cast<int> (std::lround (midi));
            const int cents = static_cast<int> (std::lround ((midi - nearest) * 100.0));
            note = yup::String (names[((nearest % 12) + 12) % 12]) + yup::String (nearest / 12 - 1) + (cents >= 0 ? " +" : " ") + yup::String (cents) + "c";
            hz = yup::String (a.pitchHz, 1) + " Hz";
        }
        const float envDb = a.envelope > 1.0e-6f ? 20.0f * std::log10 (a.envelope) : -120.0f;
        now.lines = { { "Note", note }, { "Frequency", hz }, { "Confidence", yup::String (a.confidence, 2) },
                      { "Envelope", yup::String (std::max (envDb, -99.0f), 0) + " dB" } };
        now.playing = a.isPlaying;
    }
    if (now != readout)
    {
        readout = std::move (now);
        repaint();
    }
}

float Inspector::contentHeight() const
{
    return (specs() != nullptr ? rowTops().back() : 0.0f) + static_cast<float> (readout.lines.size()) * rowHeight;
}

const CatalogEntry* Inspector::entry() const
{
    const auto node = model().findNode (yup::String (id));
    return node.isValid() ? findCatalogEntry (prop (node, ids::type), prop (node, ids::variant)) : nullptr;
}

const std::vector<ParamSpec>* Inspector::specs() const
{
    const auto* e = entry();
    if (e != nullptr && ! ownSpecs.empty() && (isPlugin() || isScript()))
        return &ownSpecs;
    return e != nullptr ? &e->params : nullptr;
}

const std::vector<FileSlot>* Inspector::fileSlots() const
{
    const auto* e = entry();
    return e != nullptr && ! e->files.empty() ? &e->files : nullptr;
}

int Inspector::numRows() const
{
    const auto* s = specs();
    const auto* f = fileSlots();
    return (s != nullptr ? static_cast<int> (s->size()) : 0) + (f != nullptr ? static_cast<int> (f->size()) : 0) + (isScript() ? 1 : 0);
}

EffectNodePtr Inspector::liveNode() const
{
    for (const auto& n : engine.getNodes())
        if (n.id == id)
            return n.node;
    return nullptr;
}

void Inspector::setPath (const std::string& slot, const std::string& path)
{
    edits::setFile (session.getModelForEdit(), id, slot, path);
    session.commit();
    if (onCommitted)
        onCommitted();
    repaint();
}

void Inspector::chooseFile (int slot, yup::Rectangle<float> area)
{
    const auto* f = fileSlots();
    if (f == nullptr || slot < 0 || slot >= static_cast<int> (f->size()))
        return;
    const auto& fileSlot = (*f)[static_cast<std::size_t> (slot)];
    const std::string slotId = fileSlot.id;
    const auto current = edits::filePath (model(), id, slotId);

    const auto apply = [this, slotId] (const std::string& path) { setPath (slotId, path); };

    constexpr int fileItem = 1, folderItem = 2, firstBuiltin = 10;
    yup::StringArray builtins;
    builtins.addTokens (fileSlot.builtins, "|", {});
    menu = yup::PopupMenu::create (panelMenuOptions (*this, area));
    for (int i = 0; i < builtins.size(); ++i)
        menu->addItem ("Built-in " + builtins[i], firstBuiltin + i, true, current == "builtin:" + builtins[i].toStdString());
    const bool custom = ! current.empty() && ! samples::isBuiltin (current);
    const yup::File now { custom && yup::File::isAbsolutePath (yup::String (current)) ? yup::String (current) : yup::String() };
    const bool isFolder = custom && now.isDirectory();
    const auto name = yup::String (samples::displayName (current));
    menu->addItem (custom && ! isFolder ? "WAV file: " + name + "..." : yup::String ("WAV file..."), fileItem, true, custom && ! isFolder);
    if (fileSlot.folders)
        menu->addItem (isFolder ? "Folder: " + name + "..." : yup::String ("Folder of WAV files..."), folderItem, true, isFolder);
    menu->show ([this, apply, builtins, custom, now, isFolder] (int chosen)
    {
        if (chosen >= firstBuiltin && chosen < firstBuiltin + builtins.size())
        {
            apply ("builtin:" + builtins[chosen - firstBuiltin].toStdString());
            return;
        }
        if (chosen != fileItem && chosen != folderItem)
            return;
        const auto start = ! custom ? yup::File::getSpecialLocation (yup::File::userMusicDirectory)
                         : isFolder ? now
                                    : now.getParentDirectory();
        const auto done = [apply, alive = SafePointer<yup::Component> (this)] (bool success, const yup::Array<yup::File>& results)
        {
            if (alive == nullptr || ! success || results.isEmpty())
                return;
            apply (results[0].getFullPathName().toStdString());
        };
        chooser = yup::FileChooser::create (chosen == fileItem ? "Choose a sample (WAV)" : "Choose a folder of samples (WAV)", start, chosen == fileItem ? "*.wav" : "");
        if (chosen == fileItem)
            chooser->browseForFileToOpen (done);
        else
            chooser->browseForDirectory (done);
    });
}

float Inspector::valueOf (const ParamSpec& spec) const
{
    const auto node = model().findNode (yup::String (id));
    const auto p = node.findChild ([&] (const yup::DataTree& c)
    {
        return c.getType() == ids::Param && c.getProperty (ids::id).toString() == spec.id;
    });
    return p.isValid() ? static_cast<float> (static_cast<double> (p.getProperty (ids::value))) : spec.def;
}

void Inspector::write (const ParamSpec& spec, float value, bool newTransaction)
{
    edits::setParam (session.getModelForEdit(), id, spec.id, value, newTransaction);
    // Sound now; the commit on mouse-up recompiles (reusing this node) and saves
    if (engine.isPowered())
        for (const auto& n : engine.getNodes())
            if (n.id == id)
                if (const int i = n.node->findParam (spec.id); i >= 0)
                    n.node->setParam (i, value);
    repaint();
}

const std::vector<float>& Inspector::rowTops() const
{
    const auto* s = specs();
    if (s != laidOut || tops.empty())
    {
        laidOut = s;
        tops.assign (1, 0.0f);
        if (s != nullptr)
        {
            const auto font = labelFont();
            const float line = text::lineHeight (font);
            const auto add = [&] (const char* name)
            {
                const int lines = text::numLines (yup::String (name), font, labelWidth - 12.0f);
                tops.push_back (tops.back() + (lines > 1 ? std::max (rowHeight, static_cast<float> (lines) * line + 8.0f) : rowHeight));
            };
            for (const auto& spec : *s)
                add (spec.name);
            if (const auto* f = fileSlots())
                for (const auto& slot : *f)
                    add (slot.name);
            if (isScript())
                add ("Script");
        }
    }
    return tops;
}

yup::Rectangle<float> Inspector::rowBounds (int row) const
{
    const auto& t = rowTops();
    const auto k = static_cast<std::size_t> (std::clamp (row, 0, static_cast<int> (t.size()) - 1));
    const float h = k + 1 < t.size() ? t[k + 1] - t[k] : rowHeight;
    return { 0.0f, headerHeight + t[k] - scroll, getWidth(), h };
}

int Inspector::rowAt (yup::Point<float> p) const
{
    const auto* s = specs();
    if (s == nullptr || p.getY() < headerHeight || p.getY() >= listBottom())
        return -1;
    const auto& t = rowTops();
    const float y = p.getY() - headerHeight + scroll;
    const auto it = std::upper_bound (t.begin(), t.end(), y);
    const int row = static_cast<int> (it - t.begin()) - 1;
    return row >= 0 && row < numRows() ? row : -1;
}

void Inspector::paint (yup::Graphics& g)
{
    g.setFillColor (surface);
    g.fillAll();
    g.setStrokeColor (border);
    g.setStrokeWidth (1.0f);
    g.strokeLine (0.5f, 0.0f, 0.5f, getHeight());

    const auto font = labelFont();
    if (paletteEntry != nullptr)
    {
        paintPaletteHelp (g, font, *paletteEntry);
        return;
    }
    const auto* s = specs();
    g.setFillColor (ink);
    if (s == nullptr)
    {
        g.fillFittedText ("select one block", font, { 10.0f, 6.0f, getWidth() - 20.0f, 18.0f }, yup::Justification::centerLeft);
        paintHelp (g, font);  // palette hover help works with nothing selected too
        return;
    }

    for (std::size_t i = 0; i < s->size(); ++i)
    {
        const auto r = rowBounds (static_cast<int> (i));
        if (r.getBottom() < headerHeight || r.getY() > listBottom())
            continue;
        const auto& spec = (*s)[i];
        const auto live = bound.find (spec.id);
        const bool isBound = live != bound.end();
        const float v = isBound ? live->second : valueOf (spec);
        if (markedParam == spec.id)
            paintMark (g, r);

        g.setFillColor (isBound ? blue : ink);
        const float labelX = isBound && theme::differentiateWithoutColor() ? 16.0f : 10.0f;
        if (isBound && theme::differentiateWithoutColor())
            g.fillEllipse (8.0f, r.getCenterY() - 2.5f, 5.0f, 5.0f);
        g.fillFittedText (yup::String (spec.name), font, { labelX, r.getY(), labelWidth - labelX - 2.0f, r.getHeight() }, yup::Justification::centerLeft);

        auto bar = barOf (static_cast<int> (i));
        if (const auto x = removeArea (static_cast<int> (i)); ! x.isEmpty())
        {
            g.setStrokeColor (theme::colors.red);
            g.strokeLine (x.getX() + 3.0f, x.getY() + 3.0f, x.getRight() - 3.0f, x.getBottom() - 3.0f);
            g.strokeLine (x.getRight() - 3.0f, x.getY() + 3.0f, x.getX() + 3.0f, x.getBottom() - 3.0f);
        }
        if (spec.taper == Taper::toggle)
            bar = bar.withWidth (rowHeight - 6.0f);
        if (const auto kind = deviceMenuOf (spec); kind != DeviceMenu::none)
        {
            // A menu, not a slider: the pair or channel (and the device's names), clipped (the menu shows it all)
            g.setFillColor (ink);
            auto inner = bar.reduced (4.0f, 0.0f);
            text::fillLine (g, "v", font, inner.removeFromRight (10.0f), yup::Justification::centerRight);
            text::fillLine (g, deviceMenuText (kind, static_cast<int> (std::lround (v))), font, inner.withTrimmedRight (6.0f), yup::Justification::centerLeft);
            g.setStrokeColor (isBound ? blue : border);
            g.strokeRect (bar);
            continue;
        }
        const float t = std::clamp (toNorm (spec, v), 0.0f, 1.0f);
        g.setFillColor (fill);
        if (spec.taper == Taper::toggle)
        {
            if (v >= 0.5f)
            {
                if (theme::isHighContrast())
                {
                    g.setFillColor (ink);
                    g.fillRect (bar);
                    g.setStrokeColor (invertedInk);
                }
                else
                {
                    g.setStrokeColor (ink);
                }
                g.strokeLine (bar.getX() + 2.0f, bar.getY() + 2.0f, bar.getRight() - 2.0f, bar.getBottom() - 2.0f);
                g.strokeLine (bar.getRight() - 2.0f, bar.getY() + 2.0f, bar.getX() + 2.0f, bar.getBottom() - 2.0f);
            }
        }
        else
        {
            g.fillRect (bar.withWidth (bar.getWidth() * t));
            g.setStrokeColor (ink);
            g.strokeLine (bar.getX() + bar.getWidth() * t, bar.getY(), bar.getX() + bar.getWidth() * t, bar.getBottom());
            g.setFillColor (isBound || static_cast<int> (i) == dragRow ? ink : (std::abs (v - spec.def) > 1.0e-6f ? ink : dim));
            text::fillLine (g, textOf (spec, v), font, bar.reduced (4.0f, 0.0f), yup::Justification::centerRight);
        }
        if (isBound)
        {
            g.setStrokeColor (blue);
            g.setStrokeWidth (2.0f);
            g.strokeRect (bar.reduced (-1.0f));
            g.setStrokeWidth (1.0f);
        }
        else
        {
            g.setStrokeColor (border);
            g.strokeRect (bar);
        }
    }

    // File slots: a menu row each (the sample's file name; red if it can't be read)
    if (const auto* f = fileSlots())
        for (std::size_t k = 0; k < f->size(); ++k)
        {
            const auto r = rowBounds (static_cast<int> (s->size() + k));
            if (r.getBottom() < headerHeight || r.getY() > listBottom())
                continue;
            const auto& slot = (*f)[k];
            const auto path = edits::filePath (model(), id, slot.id);
            const auto live = liveNode();
            const bool plugin = isPlugin();
            const bool missing = plugin ? live != nullptr && live->isFileMissing (static_cast<int> (k))
                               : ! path.empty() && ! samples::isBuiltin (path)
                              && ((live != nullptr && live->isFileMissing (static_cast<int> (k))) || ! yup::File::isAbsolutePath (yup::String (path))
                                  || ! yup::File (yup::String (path)).exists());
            g.setFillColor (ink);
            g.fillFittedText (yup::String (slot.name), font, { 10.0f, r.getY(), labelWidth - 12.0f, r.getHeight() }, yup::Justification::centerLeft);
            const auto bar = yup::Rectangle<float> (labelWidth, r.getCenterY() - (rowHeight - 6.0f) * 0.5f, getWidth() - labelWidth - 10.0f, rowHeight - 6.0f);
            auto inner = bar.reduced (4.0f, 0.0f);
            if (! plugin)
                text::fillLine (g, "v", font, inner.removeFromRight (10.0f), yup::Justification::centerRight);
            auto name = plugin && path.empty() ? yup::String ("choose below") : yup::String::fromUTF8 (samples::displayName (path).c_str());
            const auto playing = live != nullptr ? live->currentFile (static_cast<int> (k)) : std::string();
            const bool partly = live != nullptr && ! live->fileWarning (static_cast<int> (k)).empty();
            if (missing)
                name << (plugin ? " (doesn't run)" : " (missing)");
            else if (! playing.empty())
                name << ": " << yup::String (playing) << (partly ? " (!)" : "");
            g.setFillColor (missing || partly ? theme::colors.red : (path == slot.def ? dim : ink));
            text::fillLine (g, name, font, inner.withTrimmedRight (6.0f), yup::Justification::centerLeft);
            g.setStrokeColor (border);
            g.strokeRect (bar);
        }

    if (isScript())
        paintScriptRow (g, font);

    // Live values, after the rows
    float y = headerHeight + rowTops().back() - scroll;
    for (const auto& [name, value] : readout.lines)
    {
        const yup::Rectangle<float> r { 10.0f, y, getWidth() - 20.0f, rowHeight };
        y += rowHeight;
        if (r.getY() < headerHeight || r.getY() > listBottom())
            continue;
        g.setFillColor (ink);
        text::fillLine (g, name, font, r.withWidth (labelWidth - 12.0f), yup::Justification::centerLeft);
        g.setFillColor (readout.playing ? ink : dim);
        text::fillLine (g, value, font, r.withTrimmedLeft (labelWidth - 10.0f), yup::Justification::centerLeft);
    }

    // The header last: rows scroll under it
    g.setFillColor (surface);
    g.fillRect (1.0f, 0.0f, getWidth() - 1.0f, headerHeight);
    g.setFillColor (ink);
    const auto node = model().findNode (yup::String (id));
    const auto blockName = edits::nameOf (model(), id);
    auto titleArea = yup::Rectangle<float> (10.0f, 4.0f, getWidth() - 20.0f, 18.0f);
    if (hoverHeader && preview == nullptr)
    {
        const yup::String hint (blockName.empty() ? "click to name" : "click to rename");
        g.setFillColor (dim);
        text::fillLine (g, hint, font, titleArea.removeFromRight (text::width (hint, font) + 2.0f), yup::Justification::centerRight);
        titleArea.removeFromRight (6.0f);
        g.setFillColor (ink);
    }
    text::fillLine (g, yup::String (blockName.empty() ? id : blockName), font.withHeight (12.0f), titleArea, yup::Justification::centerLeft);
    g.setFillColor (dim);
    text::fillLine (g, yup::String (prop (node, ids::type) + " " + prop (node, ids::variant) + (blockName.empty() ? std::string() : "  (" + id + ")")), font,
                    { 10.0f, 22.0f, getWidth() - 20.0f, 16.0f }, yup::Justification::centerLeft);
    paintHelp (g, font);
}

float Inspector::listBottom() const
{
    // The help panel: about a third of the height, enough for ~6-13 lines (a longer text covers some rows)
    return getHeight() - std::clamp (getHeight() * 0.3f, 96.0f, 180.0f);
}

void Inspector::setHover (int row, bool header)
{
    if (row != hoverRow || header != hoverHeader)
    {
        hoverRow = row;
        hoverHeader = header;
        placePicker();
        repaint();
    }
}

void Inspector::paintPaletteHelp (yup::Graphics& g, const yup::Font& font, const CatalogEntry& b)
{
    // The block as it would arrive, over the whole panel (as the Bindings panel does): its
    // name, what it does (all of it), where it comes from, its ports and its parameters
    const float width = getWidth() - 20.0f;
    const float line = text::lineHeight (font);
    float y = 4.0f;
    const auto paragraph = [&] (const yup::String& t, const yup::Color& color)
    {
        if (t.isEmpty() || y >= getHeight())
            return;
        const int lines = std::min (text::numLines (t, font, width), std::max (1, static_cast<int> ((getHeight() - y - 4.0f) / line)));
        g.setFillColor (color);
        text::fillLines (g, t, font, { 10.0f, y, width, static_cast<float> (lines) * line }, yup::Justification::topLeft, lines);
        y += static_cast<float> (lines) * line + 8.0f;
    };
    g.setFillColor (ink);
    text::fillLine (g, yup::String (b.type + (b.variant.empty() ? "" : " " + b.variant)), font.withHeight (12.0f), { 10.0f, y, width, 18.0f },
                    yup::Justification::centerLeft);
    y += 24.0f;
    paragraph (yup::String (b.description), ink);
    paragraph ("Source: " + yup::String (b.sources), dim);

    const auto names = [] (const std::vector<std::string>& list)
    {
        yup::String t;
        for (const auto& n : list)
            t << (t.isEmpty() ? "" : ", ") << n;
        return t;
    };
    if (! b.inputNames.empty())
        paragraph ("Inlets: " + names (b.inputNames), dim);
    if (! b.outputNames.empty())
        paragraph ("Outlets: " + names (b.outputNames), dim);
    std::vector<std::string> params;
    for (const auto& p : b.params)
        if (std::string_view (p.id) != "trim_in" && std::string_view (p.id) != "trim_out" && std::string_view (p.id) != "bypass")
            params.push_back (p.name);
    if (! params.empty())
        paragraph ("Parameters: " + names (params), dim);
}

HelpText Inspector::hoverHelp() const
{
    const auto* e = entry();
    const auto* s = specs();
    const auto* f = fileSlots();
    const int numParams = s != nullptr ? static_cast<int> (s->size()) : 0;

    HelpText help;
    if (e != nullptr && hoverHeader)
    {
        const auto* b = e;
        help.title = yup::String (b->type + (b->variant.empty() ? "" : " " + b->variant));
        help.body = yup::String (b->description);
        help.sources = "Source: " + yup::String (b->sources);
    }
    else if (s != nullptr && hoverRow >= 0 && hoverRow < numParams)
    {
        const auto& spec = (*s)[static_cast<std::size_t> (hoverRow)];
        help.title = spec.name;
        if (spec.taper != Taper::toggle && spec.choices == nullptr && ! isDeviceMenu (spec) && ! isBound (spec))
            help.detail = format (spec, spec.min) + " to " + format (spec, spec.max) + ", default " + format (spec, spec.def);
        if (plugincontrols::slotOf (spec.id) >= 0)
            help.detail = "Now " + textOf (spec, valueOf (spec)) + ". " + help.detail;
        if (isBound (spec))
            help.detail = "Driven by a binding (edit the binding to change it)";
        help.body = yup::String (spec.description);
    }
    else if (f != nullptr && hoverRow >= numParams && hoverRow - numParams < static_cast<int> (f->size()))
    {
        const auto& slot = (*f)[static_cast<std::size_t> (hoverRow - numParams)];
        help.title = slot.name;
        help.body = yup::String (slot.description);
        if (const auto node = liveNode())
        {
            const int k = hoverRow - numParams;
            if (isPlugin())
                help.detail = yup::String::fromUTF8 (node->fileWarning (k).c_str());
            else if (node->isFileMissing (k))
                help.detail = "Can't be read (no WAV there): plays the built-in sound";
            else if (const auto warning = node->fileWarning (k); ! warning.empty())
                help.detail = "This folder: " + yup::String (warning);
        }
    }

    else if (hoverRow == numParams && isScript())
    {
        const auto source = edits::script (model(), id);
        help.title = "Script";
        help.body = yup::String::fromUTF8 (scripts::declared (source, "description").c_str());
        if (help.body.isEmpty())
            help.body = "What this block runs. Click to edit it or to choose another.";
        if (const auto node = liveNode())
            help.detail = yup::String::fromUTF8 (node->scriptProblem().c_str());
    }

    return help;
}

float Inspector::helpTop (const HelpText& help, const yup::Font& font) const
{
    if (help.title.isEmpty() || valueEditor.isOpen())
        return listBottom();
    // The row pointed at stays in view
    return help.top (font, getLocalBounds(), listBottom(), hoverHeader ? headerHeight : rowBounds (hoverRow).getBottom());
}

void Inspector::paintHelp (yup::Graphics& g, const yup::Font& font)
{
    const auto* e = entry();
    const auto help = hoverHelp();
    const auto panelFrom = [this] (float top) { return yup::Rectangle<float> (0.0f, top, getWidth(), getHeight() - top); };
    if (help.title.isEmpty())
    {
        const auto panel = panelFrom (listBottom());
        const auto area = HelpText::textArea (panel);
        HelpText::paintPanel (g, panel, surface);
        g.setFillColor (dim);
        text::fillLines (g, e != nullptr ? "Point at a parameter, or at the block's name, to see what it does."
                                         : "Point at a block (in the palette or on the canvas) to see what it does, or select one for its parameters.",
                         font, area, yup::Justification::topLeft, std::max (1, static_cast<int> (area.getHeight() / text::lineHeight (font))));
        return;
    }

    const float top = helpTop (help, font);
    HelpText::paintPanel (g, panelFrom (top), surface);
    help.paint (g, font, panelFrom (top));
}

void Inspector::mouseMove (const yup::MouseEvent& e)
{
    const auto p = e.getPosition();
    setHover (rowAt (p), specs() != nullptr && p.getY() < headerHeight);
}

void Inspector::mouseExit (const yup::MouseEvent&)
{
    setHover (-1, false);
}

void Inspector::mouseDown (const yup::MouseEvent& e)
{
    clearMark();
    if (preview != nullptr)  // a candidate shown read-only
    {
        dragRow = -1;
        return;
    }
    dragRow = rowAt (e.getPosition());
    dragged = false;
    const auto* s = specs();
    if (s != nullptr && e.getPosition().getY() < headerHeight)
    {
        openNameEditor();
        return;
    }
    if (dragRow < 0 || s == nullptr)
        return;
    if (dragRow >= static_cast<int> (s->size()))  // a file slot
    {
        const auto r = rowBounds (dragRow);
        const int slot = dragRow - static_cast<int> (s->size());
        dragRow = -1;
        if (isScript())
        {
            chooseScript ({ labelWidth, r.getY(), getWidth() - labelWidth - 10.0f, r.getHeight() });
            return;
        }
        if (isPlugin())
        {
            if (picker == nullptr)
                return;
            if (edits::filePath (model(), id, "plugin").empty())
                picker->startSearch();
            else
                openPluginWindow();
            return;
        }
        chooseFile (slot, { labelWidth, r.getY(), getWidth() - labelWidth - 10.0f, r.getHeight() });
        return;
    }
    const auto& spec = (*s)[static_cast<std::size_t> (dragRow)];
    if (removeArea (dragRow).contains (e.getPosition()))
    {
        dragRow = -1;
        if (edits::removePluginControl (session.getModelForEdit(), id, plugincontrols::slotOf (spec.id)))
        {
            session.commit();
            refreshControls();
            if (onCommitted)
                onCommitted();
        }
        return;
    }
    if (e.isRightButtonDown() || e.getModifiers().isControlDown())
    {
        const int row = dragRow;
        dragRow = -1;
        if (! isBound (spec))
            openValueEditor (row);
        return;
    }
    // Learn (or Option-click): drops a Target, doesn't edit (also on a bound param)
    if (onParamClicked && onParamClicked (id, spec.id, e.getModifiers().isAltDown()))
    {
        dragRow = -1;
        return;
    }
    if (isBound (spec))  // the binding owns it: show who drives it
    {
        dragRow = -1;
        if (onBoundParamClicked)
            onBoundParamClicked (id, spec.id);
        return;
    }
    if (isDeviceMenu (spec))
    {
        const auto r = rowBounds (dragRow);
        dragRow = -1;
        chooseDeviceChannel (spec, { labelWidth, r.getY(), getWidth() - labelWidth - 10.0f, r.getHeight() });
        return;
    }
    if (spec.taper == Taper::toggle)
    {
        write (spec, valueOf (spec) >= 0.5f ? spec.min : spec.max, true);
        session.commit();
        dragRow = -1;
        if (onCommitted)
            onCommitted();
        return;
    }
    dragStartX = e.getPosition().getX();
    dragStartNorm = toNorm (spec, valueOf (spec));
    session.getModelForEdit().getUndoManager().beginNewTransaction (yup::String ("Change ") + spec.name);
}

void Inspector::mouseDrag (const yup::MouseEvent& e)
{
    const auto* s = specs();
    if (dragRow < 0 || s == nullptr)
        return;
    const auto& spec = (*s)[static_cast<std::size_t> (dragRow)];
    if (isBound (spec))
        return;  // became bound mid-drag: mouse-up commits what was done
    const float width = std::max (40.0f, barOf (dragRow).getWidth());
    const float scale = e.getModifiers().isShiftDown() ? 0.1f : 1.0f;
    const float v = fromNorm (spec, dragStartNorm + (e.getPosition().getX() - dragStartX) / width * scale);
    if (std::abs (v - valueOf (spec)) > 0.0f)
    {
        write (spec, v, false);
        dragged = true;
    }
}

void Inspector::mouseUp (const yup::MouseEvent&)
{
    if (dragRow >= 0 && dragged)
    {
        session.getModelForEdit().getUndoManager().beginNewTransaction();  // closes this drag's step
        session.commit();
        if (onCommitted)
            onCommitted();
    }
    dragRow = -1;
    repaint();
}

void Inspector::mouseDoubleClick (const yup::MouseEvent& e)
{
    if (preview != nullptr)
        return;
    const auto* s = specs();
    const int row = rowAt (e.getPosition());
    if (s == nullptr || row < 0 || row >= static_cast<int> (s->size()))
        return;
    const auto& spec = (*s)[static_cast<std::size_t> (row)];
    if (spec.taper == Taper::toggle || isDeviceMenu (spec) || isBound (spec) || valueOf (spec) == spec.def)
        return;
    write (spec, spec.def, true);
    session.commit();
    if (onCommitted)
        onCommitted();
}

void Inspector::openNameEditor()
{
    if (preview != nullptr || specs() == nullptr)
        return;
    valueEditor.close();
    nameAnchor.setBounds ({ 6.0f, 3.0f, getWidth() - 12.0f, 20.0f });
    nameAnchor.setVisible (true);
    nameEditor.open (nameAnchor, yup::String (edits::nameOf (model(), id)), this);
}

void Inspector::openValueEditor (int row)
{
    const auto* s = specs();
    if (s == nullptr || row < 0 || row >= static_cast<int> (s->size()))
        return;
    const auto& spec = (*s)[static_cast<std::size_t> (row)];
    if (spec.taper == Taper::toggle || isDeviceMenu (spec) || isBound (spec))
        return;  // a click or a menu does these
    const auto r = rowBounds (row);
    editAnchor.setBounds ({ labelWidth, r.getCenterY() - (rowHeight - 2.0f) * 0.5f, getWidth() - labelWidth - 10.0f, rowHeight - 2.0f });
    editAnchor.setVisible (true);
    editParam = spec.id;
    valueEditor.open (editAnchor, editText (spec, valueOf (spec)), this);
}

bool Inspector::mouseWheel (const yup::MouseEvent& e, const yup::MouseWheelData& wheel)
{
    valueEditor.close();  // its row scrolls away
    scroll = std::clamp (scroll - wheel.getDeltaY() * 20.0f, 0.0f, maxScroll());
    placePicker();
    setHover (rowAt (e.getPosition()), hoverHeader);  // the row now under the pointer
    repaint();
    return true;
}

} // namespace tubarig
