// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "app/plugins/PluginManager.h"

#include <yup_gui_widgets/yup_gui_widgets.h>

#include <functional>
#include <string>
#include <vector>

namespace tubarig
{

/** The Inspector's list of installed plugins, for a Plugin block: type to search (every word, in the
    name, maker, category or format), show AU, VST3 or both. Double-click a plugin, or press Return
    for the marked one (the arrow keys mark another), to run it in the block. */
class PluginPicker final : public yup::Component
{
public:
    explicit PluginPicker (PluginManager& plugins);

    /** The block's plugin now, as in its file slot. The first call looks for plugins. */
    void show (const std::string& ref);
    /** Another block is shown: the whole list again. */
    void clearSearch();
    void startSearch() { search.takeKeyboardFocus(); }
    /** A line under the list, until the next click (why a window didn't open). */
    void say (const std::string& text);
    bool isTyping() const { return search.hasKeyboardFocus(); }

    std::function<void (const std::string& ref)> onChoose;  // "" = none
    std::function<void()> onOpenWindow;
    std::function<void()> onConfigure;  // the button: on or off
    /** Configure is on for the shown block. */
    void setConfiguring (bool on);

    static constexpr float minHeight = 240.0f;

    void resized() override;
    void paint (yup::Graphics& g) override;
    void paintOverChildren (yup::Graphics& g) override;
    void mouseDown (const yup::MouseEvent& e) override;
    void mouseDoubleClick (const yup::MouseEvent& e) override;
    bool mouseWheel (const yup::MouseEvent& e, const yup::MouseWheelData& wheel) override;

private:
    /** The arrow keys move the mark in the list. */
    struct SearchField final : public yup::TextEditor
    {
        std::function<void (int)> onArrow;
        bool keyDown (const yup::KeyPress& key, const yup::Point<float>& position) override;
    };

    void refresh();
    void showCurrent();  // scrolls to the block's plugin
    void mark (int row);
    void chooseMarked();
    void setFormat (const char* f);
    int numRows() const { return static_cast<int> (found.size()) + (noneRow ? 1 : 0); }
    int visibleRows() const;
    int rowAt (yup::Point<float> p) const;
    const PluginEntry* entryOf (int row) const;  // nullptr: the "none" row

    PluginManager& plugins;
    SearchField search;
    yup::TextButton openButton, configureButton, rescanButton, bothButton, auButton, vst3Button;
    yup::Rectangle<float> listArea, statusArea;
    std::string current, format, message;
    std::vector<std::size_t> found;
    bool configuring = false;
    bool noneRow = true;  // nothing typed: the first row takes the plugin out
    int marked = -1, scroll = 0, shownRevision = -1;
};

} // namespace tubarig
