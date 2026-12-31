// SPDX-License-Identifier: GPL-2.0-or-later
#include "HostedPlugin.h"

namespace tubarig
{

namespace
{
std::string toBase64 (const yup::MemoryBlock& data)
{
    return data.isEmpty() ? std::string() : yup::Base64::toBase64 (data.getData(), data.getSize()).toStdString();
}

yup::MemoryBlock fromBase64 (const std::string& text)
{
    yup::MemoryOutputStream out;
    yup::Base64::convertFromBase64 (out, yup::String (text));
    return out.getMemoryBlock();
}
} // namespace

std::string HostedPlugin::readSettings() const
{
    yup::MemoryBlock data;
    return plugin->saveStateIntoMemory (data).wasOk() ? toBase64 (data) : std::string();
}

void HostedPlugin::loadSettings (const std::string& settings)
{
    const auto data = fromBase64 (settings.empty() ? defaults : settings);
    if (! data.isEmpty())
        plugin->loadStateFromMemory (data);
    for (auto& c : links)
        c.lost.store (true, std::memory_order_release);  // the rig's values win
}

//==============================================================================
PluginRef PluginFormats::refOf (const yup::AudioPluginDescription& d)
{
    return { d.formatType == yup::AudioPluginFormatType::audioUnit ? "au" : "vst3", d.identifier.toStdString(), d.vendor.toStdString(), d.name.toStdString(),
             d.fileOrBundlePath.toStdString() };
}

yup::AudioPluginFormat& PluginFormats::formatFor (const PluginRef& ref)
{
    if (ref.format == "au")
        return audioUnits;
    return vst3;
}

yup::ResultValue<yup::AudioPluginDescription> PluginFormats::describe (const PluginRef& ref, const yup::StringArray& otherPaths)
{
    yup::StringArray paths { yup::String (ref.path) };
    for (const auto& path : otherPaths)
        paths.addIfNotAlreadyThere (path);
    for (const auto& path : paths)
    {
        const yup::File file { yup::File::isAbsolutePath (path) ? path : yup::String() };
        if (ref.format != "au" && ! file.exists())
            continue;
        auto found = formatFor (ref).scanFile (file);
        if (found.failed())
            continue;
        for (const auto& d : found.getReference())
            if (d.identifier == yup::String (ref.identifier))
                return yup::makeResultValueOk (yup::AudioPluginDescription (d));
    }
    return yup::makeResultValueFail ("It isn't installed on this Mac");
}

bool PluginFormats::open (PluginSlot& slot, const yup::StringArray& otherPaths, bool offline, const std::function<void()>& settle)
{
    const auto failed = [&slot] (const yup::String& why)
    {
        slot.fail (why.toStdString());
        return false;
    };
    const auto ref = PluginRef::parse (slot.ref);
    if (! ref || (ref->format != "au" && ref->format != "vst3"))
        return failed ("Not an AU or VST3 plugin");
    auto description = describe (*ref, otherPaths);
    if (description.failed())
        return failed (description.getErrorMessage());

    yup::AudioPluginHostContext context;
    context.sampleRate = static_cast<float> (slot.sampleRate);
    context.maxBlockSize = slot.maxBlock;
    context.isNonRealtime = offline;
    context.hostName = "TubaRig";
    context.hostVendor = "SousaStep";
    context.hostVersion = TUBARIG_VERSION;
    auto loaded = formatFor (*ref).loadPlugin (description.getReference(), context);
    if (loaded.failed())
        return failed ("It didn't open: " + loaded.getErrorMessage());

    auto hosted = std::make_unique<HostedPlugin> (std::move (loaded).getValue(), slot.sampleRate, slot.maxBlock);
    hosted->defaults = hosted->readSettings();
    if (const auto settings = slot.getState(); ! settings.empty())
        hosted->loadSettings (settings);
    if (settle)
        settle();
    slot.setLatency (hosted->latency());
    slot.enableControls (hosted->link (slot.getControls()));
    slot.publish (std::move (hosted));
    return true;
}

} // namespace tubarig
