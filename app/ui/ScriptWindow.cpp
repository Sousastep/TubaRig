// SPDX-License-Identifier: GPL-2.0-or-later
#include "ScriptWindow.h"

#include "app/ui/ContentSize.h"
#include "app/ui/ScriptFiles.h"
#include "app/ui/TextDraw.h"
#include "app/ui/Theme.h"
#include "engine/core/ScriptHost.h"
#include "engine/graph/RigEdits.h"
#include "engine/presets/PresetFiles.h"

#include <yup_gui_code/yup_gui_code.h>
#include <yup_gui_dialogs/yup_gui_dialogs.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <utility>

namespace tubarig
{

namespace
{
/** Cmd+Return runs the script; YUP's editor would open a line. */
class Editor final : public yup::CodeEditor
{
public:
    std::function<void()> onRun;

    bool keyDown (const yup::KeyPress& key, const yup::Point<float>& position) override
    {
        if (key.getKey() == yup::KeyPress::enterKey && key.getModifiers().isCommandDown())
        {
            onRun();
            return true;
        }
        return yup::CodeEditor::keyDown (key, position);
    }
};

yup::CodeEditorScheme schemeNow()
{
    using Id = yup::CodeEditorScheme::ColorId;
    using Token = yup::SyntaxDefinition::TokenType;
    const auto& c = theme::colors;
    yup::CodeEditorScheme s;
    s.setColor (Id::background, c.paper);
    s.setColor (Id::text, c.ink);
    s.setColor (Id::caret, c.ink);
    s.setColor (Id::currentLine, c.surface);
    s.setColor (Id::gutterBackground, c.surface);
    s.setColor (Id::gutterText, c.dim);
    s.setColor (Id::selection, c.blue.withAlpha (0.3f));
    s.setColor (Id::searchHighlight, c.meterYellow.withAlpha (0.4f));
    s.setColor (Id::bracketMatch, c.blue.withAlpha (0.3f));
    s.setColor (Id::wordOccurrence, c.blue.withAlpha (0.12f));
    s.setColor (Id::indentGuide, c.faint);
    s.setColor (Id::errorLine, c.red.withAlpha (0.2f));
    s.setColor (Id::diagnosticError, c.red);
    s.setColor (Id::diagnosticWarning, c.meterOrange);
    for (const auto t : { Token::operator_, Token::identifier, Token::whitespace, Token::other })
        s.setColor (t, c.ink);
    for (const auto t : { Token::keyword, Token::type, Token::preprocessor })
        s.setColor (t, c.blue);
    // Finer kinds of word: a new scheme has colours for a dark page
    for (const char* scope : { "identifier.function", "identifier.builtin", "identifier.member", "identifier.constant", "type.class", "type.namespace" })
        s.setColor (yup::Identifier (scope), c.ink);
    for (const char* scope : { "keyword.control", "keyword.constant", "keyword.operator", "identifier.language", "type.event" })
        s.setColor (yup::Identifier (scope), c.blue);
    for (const char* scope : { "identifier.property", "comment.todo", "comment.link", "comment.doc.tag" })
        s.setColor (yup::Identifier (scope), c.dim);
    s.setColor (yup::Identifier ("string.escape"), c.mod);
    s.setColor (Token::comment, c.dim);
    s.setColor (Token::string, c.mod);
    s.setColor (Token::number, c.mod);
    return s;
}
} // namespace

class ScriptWindow::Content final : public yup::Component
{
public:
    explicit Content (RigSession& s)
        : session (s)
    {
        editor.setDocument (document);
        editor.setSyntaxDefinition (yup::StringRef ("ydsp"));
        editor.setFont (yup::ApplicationTheme::getGlobalTheme()->getDefaultMonospaceFont().withHeight (13.0f));
        editor.setMinimapVisible (false);
        editor.onRun = [this] { run(); };
        addAndMakeVisible (editor);
        runButton.setButtonText ("Run (Cmd+Return)");
        runButton.onClick = [this] { run(); };
        addAndMakeVisible (runButton);
        saveButton.setButtonText ("Save to file...");
        saveButton.onClick = [this] { save(); };
        addAndMakeVisible (saveButton);
        recolour();
    }

    ~Content() override { editor.onRun = nullptr; }

    void open (const std::string& blockId, const std::optional<std::string>& given)
    {
        if (blockId != id)
        {
            id = blockId;
            take (edits::script (session.getModel(), id));
        }
        if (given)
        {
            setText (*given);
            run();
        }
        editor.takeKeyboardFocus();
        repaint();
    }

    void update()
    {
        if (paper != theme::colors.paper || ink != theme::colors.ink)
            recolour();
        if (id.empty() || session.getRevision() == revision)
            return;
        revision = session.getRevision();
        const bool there = session.getModel().findNode (yup::String (id)).isValid();
        if (there != runButton.isEnabled())
        {
            runButton.setEnabled (there);
            say (there ? "" : "The block is gone. The text is still here to save", ! there);
        }
        const auto now = edits::script (session.getModel(), id);
        if (! there || now == inRig)
            return;
        // Another one, not from here
        if (text() == shown)
            take (now);
        else
        {
            inRig = now;
            say ("The block has another script now. Run puts this one back", false);
        }
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced (10.0f);
        auto top = area.removeFromTop (26.0f);
        saveButton.setBounds (top.removeFromRight (130.0f));
        top.removeFromRight (6.0f);
        runButton.setBounds (top.removeFromRight (160.0f));
        top.removeFromRight (10.0f);
        titleArea = top;
        area.removeFromTop (8.0f);
        statusArea = area.removeFromBottom (36.0f);
        area.removeFromBottom (6.0f);
        editor.setBounds (area);
    }

    void paint (yup::Graphics& g) override
    {
        const auto& c = theme::colors;
        g.setFillColor (c.surface);
        g.fillAll();
        const auto font = yup::ApplicationTheme::getGlobalTheme()->getDefaultFont().withHeight (13.0f);
        const auto name = edits::nameOf (session.getModel(), id);
        g.setFillColor (c.ink);
        text::fillLine (g, yup::String (name.empty() ? "Script block " + id : name + "  (" + id + ")"), font, titleArea, yup::Justification::centerLeft);
        g.setFillColor (failed ? c.red : c.ink);
        text::fillLines (g, status, font.withHeight (12.0f), statusArea, yup::Justification::topLeft, 2);
        g.setStrokeColor (c.line);
        g.setStrokeWidth (1.0f);
        g.strokeRect (editor.getBounds().enlarged (0.5f));
    }

private:
    std::string text() const { return document.getText().toStdString(); }

    void setText (const std::string& t)
    {
        document.setText (yup::String::fromUTF8 (t.c_str()));
        editor.clearDiagnostics();
    }

    /** The rig's script, as the rig has it. */
    void take (const std::string& source)
    {
        inRig = source;
        revision = session.getRevision();
        if (source.empty())
        {
            setText (scriptfiles::exampleFolder().getChildFile ("Starter.ydsp").loadFileAsString().toStdString());
            say ("Nothing runs yet: this is a script to start from", false);
        }
        else
        {
            setText (source);
            say ({}, false);
            if (auto* host = ScriptHost::current())
                showProblems (*host->describe (source));
        }
        shown = text();
    }

    void run()
    {
        auto* host = ScriptHost::current();
        if (host == nullptr || ! runButton.isEnabled())
            return;
        const auto source = text();
        const auto info = host->describe (source);
        showProblems (*info);
        if (! info->ok)
            return;
        float load = 0.0f;
        if (const auto why = host->tryOut (source, &load); ! why.empty())
        {
            say ("Not run: " + yup::String::fromUTF8 (why.c_str()), true);
            return;
        }
        if (edits::setScript (session.getModelForEdit(), id, source))
            session.commit();
        inRig = shown = source;
        revision = session.getRevision();
        if (info->problems.empty())
            say ("Running. It takes " + yup::String (std::max (0.1f, load * 100.0f), 1) + " % of the time there is", false);
    }

    void showProblems (const ScriptInfo& info)
    {
        std::vector<yup::CodeEditor::Diagnostic> marks;
        for (const auto& p : info.problems)
        {
            if (p.line <= 0)
                continue;
            yup::CodeEditor::Diagnostic d;
            d.line = p.line - 1;
            d.column = std::max (0, p.column - 1);
            d.endLine = std::max (p.line, p.endLine) - 1;
            d.endColumn = std::max (0, p.endColumn - 1);
            d.severity = p.error ? yup::CodeEditor::Diagnostic::Severity::error : yup::CodeEditor::Diagnostic::Severity::warning;
            d.message = yup::String::fromUTF8 (p.message.c_str());
            marks.push_back (std::move (d));
        }
        editor.setDiagnostics (std::move (marks));
        if (! info.ok)
            say ("Not run: " + yup::String::fromUTF8 (info.firstError().c_str()), true);
        else if (! info.problems.empty())
            say ("Running, but " + yup::String::fromUTF8 (info.problems.front().toString().c_str()), false);
    }

    void save()
    {
        const auto folder = scriptfiles::ownFolder();
        folder.createDirectory();
        auto name = presetfiles::cleanName (yup::String::fromUTF8 (scripts::declared (text(), "name").c_str()));
        if (name.isEmpty())
            name = "Untitled";
        chooser = yup::FileChooser::create ("Save the script", folder.getChildFile (name + ".ydsp"), "*.ydsp");
        chooser->browseForFileToSave ([this, alive = SafePointer<yup::Component> (this)] (bool success, const yup::Array<yup::File>& results)
        {
            if (alive == nullptr || ! success || results.isEmpty())
                return;
            const auto file = results[0].hasFileExtension ("ydsp") ? results[0] : results[0].getSiblingFile (results[0].getFileName() + ".ydsp");
            if (file != results[0] && file.exists())  // the dialog asked about another name
                return say (file.getFileName() + " is already there: give it another name", true);
            const bool ok = file.replaceWithText (document.getText());
            say ((ok ? "Saved " : "Couldn't save ") + file.getFullPathName(), ! ok);
        }, true);
    }

    void say (const yup::String& what, bool problem)
    {
        status = what;
        failed = problem;
        repaint();
    }

    void recolour()
    {
        paper = theme::colors.paper;
        ink = theme::colors.ink;
        editor.setScheme (schemeNow());
        repaint();
    }

    RigSession& session;
    std::string id;
    std::string inRig;  // the block's script, as last seen
    std::string shown;  // the text before any change
    int revision = -1;
    yup::CodeDocument document;  // before the editor, which reads it
    Editor editor;
    yup::TextButton runButton, saveButton;
    yup::FileChooser::Ptr chooser;
    yup::Rectangle<float> titleArea, statusArea;
    yup::String status;
    bool failed = false;
    yup::Color paper, ink;
};

//==============================================================================
ScriptWindow::ScriptWindow (RigSession& session)
    : yup::DocumentWindow (yup::ComponentNative::Options().withResizableWindow (true), theme::colors.paper)
    , content (std::make_unique<Content> (session))
{
    setTitle ("Script");
    addAndMakeVisible (*content);
    centreWithContentSize (*this, { 820, 640 });
}

ScriptWindow::~ScriptWindow() = default;

void ScriptWindow::open (const std::string& blockId, const std::optional<std::string>& text) { content->open (blockId, text); }

void ScriptWindow::update() { content->update(); }

void ScriptWindow::resized() { content->setBounds (getLocalBounds()); }

} // namespace tubarig
