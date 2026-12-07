// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "app/audio/AudioEngine.h"

#include <yup_audio_gui/yup_audio_gui.h>
#include <yup_gui_widgets/yup_gui_widgets.h>

#include <memory>

namespace tubarig
{

/** The Audio settings window: YUP's device panel, and below it the monitor bus routing
    (PLAN_TEMPO 8g): which outputs the monitor (the Metronome's click) goes to, the opt-in
    "Route monitor to main 1-2", and the monitor level. Saved in audio-device.xml by
    AudioEngine. Construct once and reuse; closing hides it. */
class AudioSettingsWindow final : public yup::DocumentWindow
{
public:
    explicit AudioSettingsWindow (AudioEngine& audio);
    ~AudioSettingsWindow() override;

    void resized() override;
    void userTriedToCloseWindow() override;

    /** The monitor section (also used by tests of the layout, none today). */
    class MonitorSection;

private:
    std::unique_ptr<yup::AudioDeviceManagerPanel> panel;
    yup::MidiDeviceListConnection midiDeviceListConnection;
    std::unique_ptr<MonitorSection> monitor;
};

} // namespace tubarig
