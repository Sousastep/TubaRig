// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <yup_audio_processors/yup_audio_processors.h>
#include <yup_gui/yup_gui.h>

#include <vector>

namespace tubarig
{

/** The window of a plugin that has none of its own (some of Apple's): its parameters as sliders.
    Drag to change, double-click for the default. */
class PluginParams final : public yup::Component
{
public:
    explicit PluginParams (yup::AudioProcessor& plugin);

    yup::Size<int> preferredSize() const;
    /** Repaints if the plugin moved something. */
    void refresh();

    void paint (yup::Graphics& g) override;
    void mouseDown (const yup::MouseEvent& e) override;
    void mouseDrag (const yup::MouseEvent& e) override;
    void mouseUp (const yup::MouseEvent& e) override;
    void mouseDoubleClick (const yup::MouseEvent& e) override;
    bool mouseWheel (const yup::MouseEvent& e, const yup::MouseWheelData& wheel) override;

private:
    yup::Rectangle<float> barOf (int row) const;
    int rowAt (yup::Point<float> p) const;
    void set (float x);

    std::vector<yup::AudioParameter::Ptr> params;
    std::vector<float> shown;
    float scroll = 0.0f;
    int dragged = -1;
};

} // namespace tubarig
