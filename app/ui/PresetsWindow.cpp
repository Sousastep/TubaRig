// SPDX-License-Identifier: GPL-2.0-or-later
#include "PresetsWindow.h"

#include "app/ui/ContentSize.h"
#include "app/ui/TextDraw.h"
#include "app/ui/Theme.h"

#include <yup_gui_dialogs/yup_gui_dialogs.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>
#include <vector>

namespace tubarig
{

using presetfiles::Kind;

class PresetsWindow::Content final : public yup::Component
{
public:
    Content (RigSession& s, std::function<void (Kind)> l)
        : session (s)
        , loaded (std::move (l))
    {
        static constexpr const char* tabNames[] = { "Performance", "Rig", "Bindings", "Visuals" };
        for (std::size_t i = 0; i < tabs.size(); ++i)
            button (tabs[i], tabNames[i], [this, k = presetfiles::allKinds[i]] { show (k); });

        saveNameEditor.setMultiLine (false);
        saveNameEditor.onTextChange = [this] { disarm(); };
        saveNameEditor.onReturnKey = [this] { save(); };
        addAndMakeVisible (saveNameEditor);
        button (saveButton, "Save", [this] { save(); });
        button (saveFileButton, "Save to file...", [this] { saveToFile(); });

        nameEditor.setMultiLine (false);
        nameEditor.onReturnKey = [this] { rename(); };
        nameEditor.onFocusLost = [this] { rename(); };
        addAndMakeVisible (nameEditor);
        button (deleteButton, "Delete (to Trash)", [this] { trash(); });
        button (revealButton, "Show in Finder", [this] { reveal(); });

        button (loadButton, "Load", [this] { loadSelected(); });
        button (loadFileButton, "Load file...", [this] { loadFromFile(); });
        button (exportButton, "Export for player", [this] { exportForPlayer(); });
    }

    void show (Kind k)
    {
        rename();  // a name typed for the preset selected so far
        if (k != kind)
        {
            selected = yup::File();
            listScroll = 0;
        }
        kind = k;
        status.clear();
        const yup::String what (presetfiles::word (kind));
        loadButton.setButtonText ("Load " + what);
        loadFileButton.setButtonText ("Load " + what + " file...");
        shownName = currentName();
        saveNameEditor.setText (shownName, yup::dontSendNotification);
        disarm();
        refresh();
    }

    void update()
    {
        if (const auto name = currentName(); name != shownName)
        {
            shownName = name;
            saveNameEditor.setText (name, yup::dontSendNotification);
            disarm();
            repaint();
        }
    }

    // ==== Layout and drawing
    void resized() override
    {
        auto area = getLocalBounds().reduced (12.0f);
        const auto fromRight = [] (yup::Rectangle<float>& row, yup::Component& c, float width)
        {
            c.setBounds (row.removeFromRight (width));
            row.removeFromRight (6.0f);
        };
        auto tabRow = area.removeFromTop (26.0f);
        for (auto& tab : tabs)
        {
            tab.setBounds (tabRow.removeFromLeft (112.0f));
            tabRow.removeFromLeft (6.0f);
        }
        area.removeFromTop (14.0f);

        auto saveRow = area.removeFromTop (26.0f);
        saveLabel = saveRow.removeFromLeft (labelWidth);
        fromRight (saveRow, saveFileButton, 130.0f);
        fromRight (saveRow, saveButton, 150.0f);
        saveNameEditor.setBounds (saveRow);
        area.removeFromTop (10.0f);

        statusArea = area.removeFromBottom (18.0f);
        area.removeFromBottom (6.0f);
        auto loadRow = area.removeFromBottom (26.0f);
        loadButton.setBounds (loadRow.removeFromLeft (150.0f));
        loadRow.removeFromLeft (6.0f);
        loadFileButton.setBounds (loadRow.removeFromLeft (190.0f));
        fromRight (loadRow, exportButton, 150.0f);
        area.removeFromBottom (8.0f);
        notesArea = area.removeFromBottom (kind == Kind::performance ? 80.0f : 0.0f);
        area.removeFromBottom (6.0f);
        auto nameRow = area.removeFromBottom (26.0f);
        nameLabel = nameRow.removeFromLeft (labelWidth);
        fromRight (nameRow, revealButton, 130.0f);
        fromRight (nameRow, deleteButton, 150.0f);
        nameEditor.setBounds (nameRow);
        area.removeFromBottom (8.0f);
        listArea = area;
    }

    void paint (yup::Graphics& g) override
    {
        const auto& c = theme::colors;
        g.setFillColor (c.paper);
        g.fillAll();
        const auto theme = yup::ApplicationTheme::getGlobalTheme();
        const auto font = theme->getDefaultFont().withHeight (13.0f);
        const auto small = theme->getDefaultFont().withHeight (11.0f);

        for (std::size_t i = 0; i < tabs.size(); ++i)
            if (presetfiles::allKinds[i] == kind)
            {
                const auto b = tabs[i].getBounds();
                g.setFillColor (c.blue);
                g.fillRect (b.getX(), b.getBottom() + 3.0f, b.getWidth(), 3.0f);
            }

        g.setFillColor (c.dim);
        text::fillLine (g, "Save as", small, saveLabel, yup::Justification::centerLeft);
        text::fillLine (g, "Selected", small, nameLabel, yup::Justification::centerLeft);

        // The list
        g.setStrokeColor (c.grey);
        g.setStrokeWidth (1.0f);
        g.strokeRect (listArea);
        const int visible = visibleRows();
        clampScroll();
        if (rows.empty())
        {
            g.setFillColor (c.dim);
            text::fillLine (g, yup::String ("No ") + presetfiles::word (kind) + " presets yet: Save keeps what is open now as one", font,
                            listArea.reduced (8.0f, 2.0f).withHeight (rowHeight), yup::Justification::centerLeft);
        }
        for (int i = listScroll; i < static_cast<int> (rows.size()) && i < listScroll + visible; ++i)
        {
            const auto& r = rows[static_cast<std::size_t> (i)];
            const yup::Rectangle<float> row (listArea.getX() + 2.0f, listArea.getY() + 2.0f + static_cast<float> (i - listScroll) * rowHeight, listArea.getWidth() - 4.0f, rowHeight);
            if (r.entry.file == selected)
            {
                g.setFillColor (c.blue.withAlpha (0.25f));
                g.fillRect (row);
            }
            g.setFillColor (c.ink);
            text::fillLine (g, r.entry.name, font, row.withTrimmedLeft (6.0f).withWidth (row.getWidth() - 140.0f), yup::Justification::centerLeft);
            g.setFillColor (c.dim);
            text::fillLine (g, r.detail, small, row.withTrimmedRight (6.0f).withTrimmedLeft (row.getWidth() - 130.0f), yup::Justification::centerRight);
        }

        g.setFillColor (c.dim);
        if (kind == Kind::performance)
            text::fillLines (g, notes, small, notesArea, yup::Justification::topLeft, std::max (1, static_cast<int> (notesArea.getHeight() / text::lineHeight (small))));
        g.setFillColor (failed ? c.red : c.ink);
        text::fillLine (g, status, small, statusArea, yup::Justification::centerLeft);
    }

    void mouseDown (const yup::MouseEvent& e) override
    {
        if (const int i = rowAt (e.getPosition()); i >= 0)
            select (rows[static_cast<std::size_t> (i)].entry.file);
    }

    void mouseDoubleClick (const yup::MouseEvent& e) override
    {
        if (rowAt (e.getPosition()) >= 0)
            loadSelected();
    }

    bool mouseWheel (const yup::MouseEvent& e, const yup::MouseWheelData& wheel) override
    {
        if (! listArea.contains (e.getPosition()))
            return false;
        listScroll -= static_cast<int> (std::round (wheel.getDeltaY() * 3.0f));
        clampScroll();
        repaint();
        return true;
    }

private:
    static constexpr float rowHeight = 20.0f, labelWidth = 62.0f;

    struct Row
    {
        presetfiles::Entry entry;
        yup::String detail;
    };

    void button (yup::TextButton& b, const char* text, std::function<void()> click)
    {
        b.setButtonText (text);
        b.onClick = std::move (click);
        addAndMakeVisible (b);
    }

    void say (const yup::String& text, bool isProblem = false)
    {
        status = text;
        failed = isProblem;
        repaint();
    }

    /** What is open now, as Save would name it. */
    yup::String currentName() const
    {
        switch (kind)
        {
            case Kind::performance: return session.getPerformanceName().isNotEmpty() ? session.getPerformanceName() : session.getName();
            case Kind::rig: return session.getName();
            case Kind::bindings: return session.getBindings().getTree().getProperty (bids::name, "Bindings").toString();
            case Kind::visuals: break;
        }
        return session.getVisuals().getTree().getProperty (bids::name, "Visuals").toString();
    }

    // ==== The list
    int visibleRows() const { return std::max (1, static_cast<int> ((listArea.getHeight() - 4.0f) / rowHeight)); }
    void clampScroll() { listScroll = std::clamp (listScroll, 0, std::max (0, static_cast<int> (rows.size()) - visibleRows())); }

    int rowAt (yup::Point<float> p) const
    {
        if (! listArea.contains (p) || p.getY() < listArea.getY() + 2.0f)
            return -1;
        const int shown = static_cast<int> ((p.getY() - listArea.getY() - 2.0f) / rowHeight);
        const int i = listScroll + shown;
        return shown < visibleRows() && i < static_cast<int> (rows.size()) ? i : -1;
    }

    const Row* selectedRow() const
    {
        for (const auto& r : rows)
            if (r.entry.file == selected)
                return &r;
        return nullptr;
    }

    void refresh()
    {
        rows.clear();
        for (auto& entry : presetfiles::list (RigSession::getPresetDirectory(), RigSession::getFactoryDirectory(), kind))
        {
            const auto detail = entry.factory ? yup::String ("factory") : entry.file.getLastModificationTime().formatted ("%Y-%m-%d %H:%M");
            rows.push_back ({ std::move (entry), detail });
        }
        disarm();
        showSelected();
        resized();  // the notes only have room on their tab
    }

    void select (yup::File file)  // a copy: rename() re-reads the rows
    {
        if (file == selected)
            return;
        rename();
        selected = file;
        status.clear();
        showSelected();
    }

    void showSelected()
    {
        const auto* row = selectedRow();
        if (row == nullptr)
            selected = yup::File();
        const bool own = row != nullptr && ! row->entry.factory;
        nameEditor.setText (row != nullptr ? row->entry.name : yup::String(), yup::dontSendNotification);
        nameEditor.setEnabled (own);
        deleteButton.setEnabled (own);
        loadButton.setEnabled (row != nullptr);
        notes.clear();
        yup::var doc;
        if (row != nullptr && kind == Kind::performance && yup::JSON::parse (row->entry.file.loadFileAsString(), doc).wasOk())
            notes = doc.getProperty ("performance", {}).getProperty ("notes", {}).toString();
        repaint();
    }

    void scrollToSelected()
    {
        for (int i = 0; i < static_cast<int> (rows.size()); ++i)
            if (rows[static_cast<std::size_t> (i)].entry.file == selected && (i < listScroll || i >= listScroll + visibleRows()))
                listScroll = i;
        clampScroll();
    }

    void rename()
    {
        const auto* row = selectedRow();
        if (row == nullptr || row->entry.factory)
            return;
        const auto name = presetfiles::cleanName (nameEditor.getText());
        const auto file = row->entry.file;
        if (name == row->entry.name)
            return;
        const auto problem = presetfiles::rename (file, name, kind);
        if (problem.isEmpty())
            selected = presetfiles::fileFor (file.getParentDirectory(), name, kind);
        refresh();  // the old name again if it failed
        scrollToSelected();
        say (problem.isEmpty() ? "Renamed to " + name : problem, problem.isNotEmpty());
    }

    void trash()
    {
        const auto* row = selectedRow();
        if (row == nullptr || row->entry.factory)
            return;
        const auto name = row->entry.name;
        const bool ok = row->entry.file.moveToTrash();
        refresh();
        say (ok ? "Moved " + name + " to the Trash" : "Couldn't move " + name + " to the Trash", ! ok);
    }

    void reveal()
    {
        if (const auto* row = selectedRow())
        {
            row->entry.file.revealToUser();
            return;
        }
        RigSession::getPresetDirectory().createDirectory();
        RigSession::getPresetDirectory().revealToUser();
    }

    // ==== Loading
    void loadSelected()
    {
        rename();  // a name still being typed
        if (const auto* row = selectedRow())
            load (row->entry.file, kind);
    }

    void loadFromFile()
    {
        const auto k = kind;
        chooser = yup::FileChooser::create (yup::String ("Load a ") + presetfiles::word (k) + " file", startFolder(), k == Kind::rig ? yup::String ("*.json") : yup::String ("*") + presetfiles::extension (k));
        chooser->browseForFileToOpen ([this, alive = SafePointer<yup::Component> (this), k] (bool success, const yup::Array<yup::File>& results)
        {
            if (alive != nullptr && success && ! results.isEmpty())  // else closed (e.g. quit) meanwhile
                load (results[0], k);
        });
    }

    void load (const yup::File& file, Kind k)
    {
        const auto r = k == Kind::performance ? session.loadPerformanceFile (file)
                     : k == Kind::rig         ? session.loadFile (file)
                     : k == Kind::bindings    ? session.loadBindingsFile (file)
                                              : session.loadVisualsFile (file);
        if (r.failed())
        {
            say (r.getErrorMessage(), true);
            return;
        }
        loaded (k);
        say (yup::String ("Loaded ") + presetfiles::word (k) + " " + presetfiles::nameOf (file));
    }

    // ==== Saving
    /** The Save button asks before it replaces a preset: a second press does it. */
    void disarm()
    {
        armed = false;
        saveButton.setButtonText (yup::String ("Save ") + presetfiles::word (kind));
    }

    void save()
    {
        const auto name = presetfiles::cleanName (saveNameEditor.getText());
        if (name.isEmpty())
        {
            say ("A preset needs a name", true);
            return;
        }
        const auto folder = RigSession::getPresetDirectory();
        const auto file = presetfiles::fileFor (folder, name, kind);
        if (file.exists() && ! armed)
        {
            armed = true;
            saveButton.setButtonText ("Replace it");
            say ("There is already a preset called " + name + ": press again to replace it");
            return;
        }
        if (folder.createDirectory().failed())
        {
            say ("Can't make the folder " + folder.getFullPathName(), true);
            return;
        }
        if (! saveTo (file, kind))
            return;
        selected = file;
        refresh();
        scrollToSelected();
    }

    void saveToFile()
    {
        const auto k = kind;
        yup::String name (presetfiles::cleanName (saveNameEditor.getText()));
        if (name.isEmpty())
            name = "Untitled";
        chooser = yup::FileChooser::create (yup::String ("Save the ") + presetfiles::word (k),
                                            startFolder().getChildFile (name + presetfiles::extension (k)), "*.json");
        chooser->browseForFileToSave ([this, alive = SafePointer<yup::Component> (this), k] (bool success, const yup::Array<yup::File>& results)
        {
            if (alive == nullptr || ! success || results.isEmpty())
                return;
            auto file = results[0];
            if (const yup::String ext (presetfiles::extension (k)); ! file.getFileName().endsWithIgnoreCase (ext))
            {
                file = file.getSiblingFile (presetfiles::nameOf (file) + ext);
                if (file.exists())  // the dialog asked about another name
                {
                    say (file.getFileName() + " is already there: give it another name", true);
                    return;
                }
            }
            if (saveTo (file, k))
                refresh();
        }, true);
    }

    bool saveTo (const yup::File& file, Kind k)
    {
        const auto r = k == Kind::performance ? session.savePerformanceAs (file)
                     : k == Kind::rig         ? session.saveAs (file)
                     : k == Kind::bindings    ? session.saveBindingsAs (file)
                                              : session.saveVisualsAs (file);
        disarm();
        say (r.failed() ? r.getErrorMessage() : "Saved " + file.getFullPathName(), r.failed());
        return r.wasOk();
    }

    /** Where the file dialogs start. */
    static yup::File startFolder() { return yup::File::getSpecialLocation (yup::File::userDocumentsDirectory); }

    /** A folder for the headless player (PLAN_PI 13d), shown in Finder. */
    void exportForPlayer()
    {
        playerexport::Report report;
        if (const auto r = session.exportForPlayer (report); r.failed())
        {
            say ("Export failed: " + r.getErrorMessage(), true);
            return;
        }
        yup::String text = "Exported the rig, bindings and " + yup::String (report.samples) + " samples";
        if (! report.missing.empty())
            text << ". MISSING: " << yup::String (report.missing.front())
                 << (report.missing.size() > 1 ? " and " + yup::String (static_cast<int> (report.missing.size()) - 1) + " more" : yup::String());
        say (text, ! report.missing.empty());
        report.folder.revealToUser();
    }

    RigSession& session;
    std::function<void (Kind)> loaded;
    Kind kind = Kind::rig;
    std::vector<Row> rows;
    yup::File selected;  // File(): none
    int listScroll = 0;
    yup::String status, notes, shownName;
    bool failed = false, armed = false;
    yup::FileChooser::Ptr chooser;

    std::array<yup::TextButton, std::size (presetfiles::allKinds)> tabs;
    yup::TextEditor saveNameEditor, nameEditor;
    yup::TextButton saveButton, saveFileButton, deleteButton, revealButton, loadButton, loadFileButton, exportButton;
    yup::Rectangle<float> saveLabel, listArea, nameLabel, notesArea, statusArea;
};

//==============================================================================
PresetsWindow::PresetsWindow (RigSession& session, std::function<void (Kind)> loaded)
    : yup::DocumentWindow (yup::ComponentNative::Options().withResizableWindow (true), theme::colors.paper)
    , content (std::make_unique<Content> (session, std::move (loaded)))
{
    setTitle ("Presets");
    addAndMakeVisible (*content);
    centreWithContentSize (*this, { 640, 520 });
}

PresetsWindow::~PresetsWindow() = default;

void PresetsWindow::open (Kind kind) { content->show (kind); }

void PresetsWindow::update() { content->update(); }

void PresetsWindow::resized() { content->setBounds (getLocalBounds()); }

} // namespace tubarig
