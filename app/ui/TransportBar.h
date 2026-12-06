// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/graph/Engine.h"

#include <yup_gui_widgets/yup_gui_widgets.h>

namespace tubarig
{

/** The toolbar's transport strip (PLAN_TEMPO 8b): Play/Stop, the BPM readout (drag up or down,
    shift for tenths, double-click to type), Tap, the time signature (menu) and a beat/bar
    indicator that follows Engine::getTempoSnapshot() at 60 Hz (beat 1 is accented). Colours
    come from theme::colors, so it follows light and dark. Main thread.

    The time signature menu offers 2/4 3/4 4/4 5/4 6/8 7/8 and sets beatsPerBar to its
    numerator (2, 3, 4, 5, 6, 7): a beat is one counted pulse of the bar. */
class TransportBar final : public yup::Component
{
public:
    explicit TransportBar (Engine& engine);
    ~TransportBar() override;

    static constexpr float preferredWidth = 400.0f;

    /** Called at 60 Hz: refreshes the readouts and the indicator. */
    void update();

    /** Tap tempo (also the T key, see MainComponent). */
    void tap();

    void resized() override;
    void paint (yup::Graphics& g) override;

    /** "4/4" for 4 beats per bar, "6/8" for 6, "7/8" for 7, else "N/4". */
    static yup::String timeSignatureName (int beatsPerBar);

private:
    class BpmReadout;

    void chooseTimeSignature();
    void updateButtons();

    Engine& engine;
    TempoSnapshot shown;
    yup::TextButton playButton, tapButton, signatureButton;
    std::unique_ptr<BpmReadout> bpmReadout;
    yup::Rectangle<float> indicatorArea;
    yup::PopupMenu::Ptr menu;
};

} // namespace tubarig
