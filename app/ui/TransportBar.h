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

    The Link button (8f) turns Ableton Link on and off: "Link" while off, "Link (N)" while on
    with N peers in the session (0 = alone), underlined in blue while on. Hidden when Link
    isn't built in.

    The time signature menu offers 2/4 3/4 4/4 5/4 6/4 7/4 and sets beatsPerBar to its
    numerator (2..7): a beat is one quarter note, the clock's beat. */
class TransportBar final : public yup::Component
{
public:
    explicit TransportBar (Engine& engine);
    ~TransportBar() override;

    static constexpr float preferredWidth = 444.0f;

    /** Parts the toolbar can hide when the window is narrow (Play/Stop never hides). The
        toolbar's overflow menu offers what they do (addMenuItems / handleMenuItem). */
    enum Part { bpmPart = 1, tapPart = 2, signaturePart = 4, linkPart = 8, beatsPart = 16 };
    void setHiddenParts (int mask);
    /** The width with these parts hidden. */
    static float widthFor (int hiddenMask);
    /** Menu items for the hidden parts, with ids from firstId (up to firstId + 49). */
    void addMenuItems (yup::PopupMenu& menu, int hiddenMask, int firstId);
    /** An id addMenuItems gave: does it. */
    void handleMenuItem (int id, int firstId);

    /** Called at 60 Hz: refreshes the readouts and the indicator. */
    void update();

    /** Tap tempo (also the T key, see MainComponent). */
    void tap();

    void resized() override;
    void paint (yup::Graphics& g) override;
    void paintOverChildren (yup::Graphics& g) override;

    /** "N/4" for N beats per bar. */
    static yup::String timeSignatureName (int beatsPerBar);
    /** "Link" (off) or "Link (N)" (on, N peers). */
    static yup::String linkButtonText (bool enabled, int peers);

private:
    class BpmReadout;

    void chooseTimeSignature();
    void updateButtons();

    Engine& engine;
    int hidden = 0;
    TempoSnapshot shown;
    yup::TextButton playButton, tapButton, signatureButton, linkButton;
    std::unique_ptr<BpmReadout> bpmReadout;
    yup::Rectangle<float> indicatorArea;
    yup::PopupMenu::Ptr menu;
};

} // namespace tubarig
