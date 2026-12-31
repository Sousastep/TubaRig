// SPDX-License-Identifier: GPL-2.0-or-later
#include "ScanWorker.h"

#include "app/plugins/HideFromDock.h"

#include <memory>
#include <utility>

namespace tubarig::scanworker
{

namespace
{
/** Stands in for a plugin that isn't opened: the worker opens every plugin it finds, to count its
    channels, which nobody needs here. */
class Unopened final : public yup::AudioPluginInstance
{
public:
    explicit Unopened (const yup::AudioPluginDescription& d)
        : yup::AudioPluginInstance (d, {})
    {
    }

    void prepareToPlay (const yup::AudioSpec&) override {}
    void releaseResources() override {}
    void processBlock (yup::AudioProcessContext<float>&) override {}
    int getCurrentPreset() const noexcept override { return 0; }
    void setCurrentPreset (int) noexcept override {}
    int getNumPresets() const override { return 0; }
    yup::String getPresetName (int) const override { return {}; }
    void setPresetName (int, yup::StringRef) override {}
    bool hasEditor() const override { return false; }
};

class ReadOnlyVst3 final : public yup::AudioPluginFormat
{
public:
    yup::AudioPluginFormatType getFormatType() const override { return vst3.getFormatType(); }
    yup::String getFormatName() const override { return vst3.getFormatName(); }
    yup::StringArray getFileExtensions() const override { return vst3.getFileExtensions(); }
    yup::FileSearchPath getDefaultSearchPaths() const override { return vst3.getDefaultSearchPaths(); }
    yup::ResultValue<std::vector<yup::AudioPluginDescription>> scanFile (const yup::File& file) override { return vst3.scanFile (file); }
    yup::ResultValue<std::unique_ptr<yup::AudioPluginInstance>> loadPlugin (const yup::AudioPluginDescription& d, const yup::AudioPluginHostContext&) override
    {
        return yup::makeResultValueOk (std::unique_ptr<yup::AudioPluginInstance> (std::make_unique<Unopened> (d)));
    }

private:
    yup::VST3Format vst3;
};
} // namespace

yup::AudioPluginScanner::OutOfProcessOptions options()
{
    yup::AudioPluginScanner::OutOfProcessOptions o;
    o.executable = yup::File::getSpecialLocation (yup::File::currentExecutableFile);
    o.timeoutMs = 30000;
    return o;
}

bool start (const yup::String& commandLine)
{
    static std::unique_ptr<yup::AudioPluginScannerWorker> running;
    auto worker = std::make_unique<yup::AudioPluginScannerWorker>();
    worker->addFormat (std::make_unique<ReadOnlyVst3>());
    if (! worker->initialiseFromCommandLine (commandLine))
        return false;
    hideFromDock();
    running = std::move (worker);
    return true;
}

} // namespace tubarig::scanworker
