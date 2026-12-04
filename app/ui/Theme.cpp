// SPDX-License-Identifier: GPL-2.0-or-later
#include "Theme.h"

#include "app/audio/AudioEngine.h"

namespace tubarig::theme
{

namespace
{
const Colors lightColors {
    yup::Color (0xffffffff), yup::Color (0xff000000),
    yup::Color (0xff808080), yup::Color (0xff909090),
    yup::Color (0xffb0b0b0),
    yup::Color (0xffeeeeee), yup::Color (0xffd8d8d8),
    yup::Color (0xff0000ff), yup::Color (0xffd02020), yup::Color (0xff20a040),
    yup::Color (0xffe07000),
};

const Colors darkColors {
    yup::Color (0xff1c1c1e), yup::Color (0xffe6e6e6),
    yup::Color (0xff8c8c8c), yup::Color (0xff7a7a7a),
    yup::Color (0xff5a5a5a),
    yup::Color (0xff2a2a2c), yup::Color (0xff3e3e42),
    yup::Color (0xff5c9dff), yup::Color (0xffff5c5c), yup::Color (0xff3cc060),
    yup::Color (0xffffa040),
};

bool dark = false;

yup::File settingsFile() { return AudioEngine::getSettingsDirectory().getChildFile ("appearance.txt"); }

void apply()
{
    colors = dark ? darkColors : lightColors;

    // YUP's own widgets (toolbar buttons, menus, the audio settings window) from the same colours
    const yup::Color sources[] = { colors.paper, colors.ink, colors.blue };
    yup::ThemePalette palette (yup::Span<const yup::Color> (sources, 3), dark ? yup::ThemePalette::Mode::dark : yup::ThemePalette::Mode::light);
    if (auto theme = yup::ApplicationTheme::getGlobalTheme())
        theme->setPalette (palette);
}
} // namespace

Colors colors = lightColors;

bool isDark() noexcept { return dark; }

void setDark (bool shouldBeDark)
{
    dark = shouldBeDark;
    apply();

    const auto file = settingsFile();
    file.getParentDirectory().createDirectory();
    file.replaceWithText (dark ? "dark" : "light");
}

void loadSaved()
{
    dark = settingsFile().loadFileAsString().trim() == "dark";
    apply();
}

} // namespace tubarig::theme
