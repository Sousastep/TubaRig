// SPDX-License-Identifier: GPL-2.0-or-later
#include "AudioSettingsWindow.h"

#include "app/ui/Theme.h"

#include <algorithm>
#include <cmath>

namespace tubarig
{

namespace
{
yup::Font uiFont (float height)
{
    return yup::ApplicationTheme::getGlobalTheme()->getDefaultFont().withHeight (height);
}

yup::String dbText (float db)
{
    return (db > 0.0f ? "+" : "") + yup::String (db, 1) + " dB";
}
} // namespace

/** The monitor routing controls under the device panel. */
class AudioSettingsWindow::MonitorSection final : public yup::Component
{
public:
    static constexpr float preferredHeight = 150.0f;

    explicit MonitorSection (AudioEngine& a)
        : audio (a)
        , level (*this)
    {
        outputsButton.onClick = [this] { chooseOutputs(); };
        mainButton.onClick = [this]
        {
            auto s = audio.getMonitorSettings();
            s.toMain = ! s.toMain;
            audio.setMonitorSettings (s);
        };
        addAndMakeVisible (outputsButton);
        addAndMakeVisible (mainButton);
        addAndMakeVisible (level);
        audio.onMonitorRoutingChanged = [this] { refresh(); };
        refresh();
    }

    ~MonitorSection() override { audio.onMonitorRoutingChanged = nullptr; }

    void refresh()
    {
        const auto s = audio.getMonitorSettings();
        outputsButton.setButtonText ("Outputs: " + outputsName (s.outputs));
        mainButton.setButtonText (yup::String ("Route monitor to main 1-2: ") + (s.toMain ? "on" : "off"));
        level.repaint();
        repaint();
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (16.0f, 8.0f);
        r.removeFromTop (24.0f);  // title
        auto row = r.removeFromTop (28.0f);
        outputsButton.setBounds (row.removeFromLeft (170.0f));
        row.removeFromLeft (8.0f);
        mainButton.setBounds (row.removeFromLeft (std::min (row.getWidth(), 280.0f)));
        r.removeFromTop (8.0f);
        row = r.removeFromTop (28.0f);
        levelLabelArea = row.removeFromLeft (60.0f);
        level.setBounds (row.removeFromLeft (110.0f));
        r.removeFromTop (8.0f);
        statusArea = r.removeFromTop (20.0f);
    }

    void paint (yup::Graphics& g) override
    {
        const auto& colors = theme::colors;
        g.setFillColor (colors.paper);
        g.fillAll();
        auto r = getLocalBounds().reduced (16.0f, 8.0f);
        g.setFillColor (colors.ink);
        g.fillFittedText ("Monitor bus (Metronome)", uiFont (14.0f), r.removeFromTop (20.0f), yup::Justification::centerLeft);
        g.fillFittedText ("Level", uiFont (13.0f), levelLabelArea, yup::Justification::centerLeft);
        const int hardware = audio.getMonitorHardwareOutput();
        g.setFillColor (hardware == 0 ? colors.red : colors.dim);  // red: FOH hears the click
        g.fillFittedText ("Now: " + audio.describeMonitorRouting(), uiFont (12.0f), statusArea, yup::Justification::centerLeft);
    }

private:
    /** The monitor level: drag up/down (shift = fine), double-click = 0 dB. */
    class LevelReadout final : public yup::Component
    {
    public:
        explicit LevelReadout (MonitorSection& o) : owner (o) {}

        void paint (yup::Graphics& g) override
        {
            const auto& colors = theme::colors;
            auto r = getLocalBounds();
            g.setFillColor (colors.faint);
            g.fillRoundedRect (r, 3.0f);
            g.setStrokeColor (dragging ? colors.blue : colors.grey);
            g.setStrokeWidth (1.0f);
            g.strokeRoundedRect (r.reduced (0.5f), 3.0f);
            g.setFillColor (colors.ink);
            g.fillFittedText (dbText (owner.audio.getMonitorSettings().levelDb), uiFont (13.0f), r.reduced (4.0f, 0.0f), yup::Justification::center);
        }

        void mouseDown (const yup::MouseEvent& e) override
        {
            dragging = true;
            startY = e.getScreenPosition().getY();
            startDb = owner.audio.getMonitorSettings().levelDb;
            repaint();
        }

        void mouseDrag (const yup::MouseEvent& e) override
        {
            const float dy = startY - e.getScreenPosition().getY();
            const float step = e.getModifiers().isShiftDown() ? 0.05f : 0.25f;
            set (std::round ((startDb + dy * step) * 10.0f) / 10.0f);
        }

        void mouseUp (const yup::MouseEvent&) override
        {
            dragging = false;
            repaint();
        }

        void mouseDoubleClick (const yup::MouseEvent&) override { set (0.0f); }

    private:
        void set (float db)
        {
            auto s = owner.audio.getMonitorSettings();
            s.levelDb = std::clamp (db, AudioEngine::minMonitorDb, AudioEngine::maxMonitorDb);
            if (s.levelDb != owner.audio.getMonitorSettings().levelDb)
                owner.audio.setMonitorSettings (s);
            repaint();
        }

        MonitorSection& owner;
        bool dragging = false;
        float startY = 0.0f, startDb = 0.0f;
    };

    static yup::String outputsName (int outputs)
    {
        if (outputs == AudioEngine::MonitorSettings::automatic)
            return "Auto";
        if (outputs == AudioEngine::MonitorSettings::off)
            return "Off";
        return yup::String (outputs + 1) + "-" + yup::String (outputs + 2);
    }

    void chooseOutputs()
    {
        const auto s = audio.getMonitorSettings();
        menu = yup::PopupMenu::create (yup::PopupMenu::Options().withParentComponent (this).withTargetArea (outputsButton.getBounds()));
        menu->addItem ("Auto (3-4 if the device has them)", 1, true, s.outputs == AudioEngine::MonitorSettings::automatic);
        menu->addItem ("Off", 2, true, s.outputs == AudioEngine::MonitorSettings::off);
        const int outputs = audio.getNumDeviceOutputs();
        for (int first = 2; first + 1 < outputs; first += 2)
            menu->addItem ("Outputs " + outputsName (first), 3 + first, true, s.outputs == first);
        menu->show ([this] (int chosen)
        {
            if (chosen <= 0)
                return;
            auto next = audio.getMonitorSettings();
            next.outputs = chosen == 1 ? AudioEngine::MonitorSettings::automatic : chosen == 2 ? AudioEngine::MonitorSettings::off : chosen - 3;
            audio.setMonitorSettings (next);
        });
    }

    AudioEngine& audio;
    yup::TextButton outputsButton, mainButton;
    LevelReadout level;
    yup::Rectangle<float> levelLabelArea, statusArea;
    yup::PopupMenu::Ptr menu;
};

//==============================================================================
AudioSettingsWindow::AudioSettingsWindow (AudioEngine& audio)
    : yup::DocumentWindow (yup::ComponentNative::Options().withResizableWindow (true))
    , panel (std::make_unique<yup::AudioDeviceManagerPanel> (audio.getDeviceManager()))
    , monitor (std::make_unique<MonitorSection> (audio))
{
    setTitle ("Audio Settings");
    panel->onClose = [this] { setVisible (false); };
    addAndMakeVisible (*panel);
    addAndMakeVisible (*monitor);
    midiDeviceListConnection = panel->makeMidiDeviceListConnection();
    centreWithSize ({ 520, 680 + static_cast<int> (MonitorSection::preferredHeight) });
}

AudioSettingsWindow::~AudioSettingsWindow() = default;

void AudioSettingsWindow::resized()
{
    auto r = getLocalBounds();
    monitor->setBounds (r.removeFromBottom (MonitorSection::preferredHeight));
    panel->setBounds (r);
}

void AudioSettingsWindow::userTriedToCloseWindow()
{
    setVisible (false);
}

} // namespace tubarig
