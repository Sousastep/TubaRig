// SPDX-License-Identifier: GPL-2.0-or-later
#include <yup_gui/yup_gui.h>

#include <memory>

namespace
{

class MainWindow final : public yup::DocumentWindow
{
public:
    MainWindow()
        : yup::DocumentWindow (yup::ComponentNative::Options(), yup::Color (0xffffffff))
    {
        setTitle ("TubaRig");
    }

    void userTriedToCloseWindow() override
    {
        yup::YUPApplication::getInstance()->systemRequestedQuit();
    }
};

} // namespace

class TubaRigApplication final : public yup::YUPApplication
{
public:
    yup::String getApplicationName() override { return "TubaRig"; }
    yup::String getApplicationVersion() override { return "0.1.0"; }

    void initialise (const yup::String&) override
    {
        window = std::make_unique<MainWindow>();
        window->centreWithSize ({ 1200, 800 });
        window->setVisible (true);
    }

    void shutdown() override
    {
        window.reset();
    }

private:
    std::unique_ptr<MainWindow> window;
};

START_YUP_APPLICATION (TubaRigApplication)
