// SPDX-License-Identifier: GPL-2.0-or-later
// Running AUv2 and VST3 effects for the Plugin block: shared by the app (app/plugins/PluginManager)
// and tubarig-render (cli/OfflinePlugins). macOS only.
#pragma once

#include "engine/core/PluginHost.h"

#include <yup_audio_plugin_host/yup_audio_plugin_host.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace tubarig
{

/** What a plugin asks about the tempo and the transport. */
class PlayHead final : public yup::AudioPlayHead
{
public:
    void set (const TempoContext& tempo, double sampleRate, std::int64_t position) noexcept
    {
        info.setBpm (tempo.bpm);
        info.setTimeSignature (TimeSignature { static_cast<int> (tempo.beatsPerBar), 4 });
        info.setPpqPosition (tempo.beatAtBlockStart);
        info.setPpqPositionOfLastBarStart (std::floor (tempo.beatAtBlockStart / tempo.beatsPerBar) * tempo.beatsPerBar);
        info.setIsPlaying (tempo.playing);
        info.setTimeInSamples (position);
        info.setTimeInSeconds (static_cast<double> (position) / sampleRate);
    }

    std::optional<PositionInfo> getPosition() const override { return info; }

private:
    PositionInfo info;
};

/** A plugin that runs. Main thread, but for process(). */
class HostedPlugin final : public PluginInstance
{
public:
    HostedPlugin (std::unique_ptr<yup::AudioPluginInstance> p, double rate, int maxBlock)
        : plugin (std::move (p))
        , sampleRate (rate)
        , block (maxBlock)
    {
        // As many channels as it uses; those after the first two stay silent (a sidechain)
        const auto& d = plugin->getDescription();
        const auto& layout = plugin->getBusLayout();
        channels = std::clamp (std::max ({ 2, d.numInputChannels, d.numOutputChannels, layout.getNumAudioInputChannels(), layout.getNumAudioOutputChannels() }), 2, maxChannels);
        outputs = std::max (d.numOutputChannels, layout.getNumAudioOutputChannels());
        spare.assign (static_cast<std::size_t> (std::max (0, channels - 2) * block), 0.0f);
        midi.ensureSize (2048);
        params.reserve (plugincontrols::count);
        for (const auto& param : plugin->getParameters())
            parameterList.push_back (param);
        prepare();
    }

    void prepare() { plugin->prepareToPlay (yup::AudioSpec (static_cast<float> (sampleRate), block)); }

    /** Audio thread. */
    void process (float* const* stereo, int n, const TempoContext& tempo, const PluginControlValues& controls) noexcept override
    {
        float* all[maxChannels] = { stereo[0], stereo[1] };
        for (int ch = 2; ch < channels; ++ch)
        {
            all[ch] = spare.data() + static_cast<std::ptrdiff_t> ((ch - 2) * block);
            std::fill_n (all[ch], n, 0.0f);
        }
        yup::AudioBuffer<float> buffer (all, channels, n);
        midi.clear();
        params.clear();
        for (int k = 0; k < plugincontrols::count; ++k)
        {
            // A control's value goes to the plugin when it changes, or when the plugin has lost it
            auto& c = links[k];
            const int index = c.index.load (std::memory_order_acquire);
            if ((controls.used & (1u << k)) == 0 || index < 0)
                continue;
            const float v = controls.value[k];
            c.wanted.store (v, std::memory_order_relaxed);
            if (! c.lost.exchange (false, std::memory_order_acq_rel) && c.sent.load (std::memory_order_relaxed) == v)
                continue;
            c.sent.store (v, std::memory_order_relaxed);
            parameterList[static_cast<std::size_t> (index)]->setNormalizedValue (v);
            params.addChange (index, v, 0);
        }
        playHead.set (tempo, sampleRate, position);
        position += n;
        yup::AudioProcessContext<float> context { buffer, midi, params, &playHead, {}, {}, nullptr };
        plugin->processBlock (context);
        if (outputs == 1)
            std::copy_n (stereo[0], n, stereo[1]);
    }

    int latency() { return plugin->getLatencySamples(); }

    /** Its settings, as base64. */
    std::string readSettings() const;

    /** "" = as it came. */
    void loadSettings (const std::string& settings);

    /** Main thread: finds the controls' parameters. Returns the slots that have one. A new one gets the
        block's value; but one just picked by moving it (`picked`: its value then) isn't sent back there. */
    unsigned link (const std::vector<PluginControl>& controls)
    {
        unsigned found = 0;
        for (int k = 0; k < plugincontrols::count; ++k)
        {
            int index = -1;
            for (const auto& c : controls)
                for (std::size_t i = 0; c.slot == k && index < 0 && i < parameterList.size(); ++i)
                    if (parameterList[i]->getID() == yup::String (c.id))
                        index = static_cast<int> (i);
            if (index != links[k].index.load (std::memory_order_relaxed))
            {
                auto& c = links[k];
                const auto pick = index >= 0 ? picked.find (static_cast<std::size_t> (index)) : picked.end();
                const bool handPicked = pick != picked.end();
                if (handPicked)
                {
                    c.sent.store (pick->second, std::memory_order_relaxed);
                    c.seen = pick->second;
                    c.seenAt = yup::Time::getMillisecondCounterHiRes() + 150.0;  // the new plan lands first
                    picked.erase (pick);
                }
                c.lost.store (! handPicked, std::memory_order_release);
                c.index.store (index, std::memory_order_release);
            }
            if (index >= 0)
                found |= 1u << k;
        }
        return found;
    }

    /** The control slot that moves parameter `index`, or -1. */
    int slotOf (std::size_t index) const
    {
        for (int k = 0; k < plugincontrols::count; ++k)
            if (links[k].index.load (std::memory_order_relaxed) == static_cast<int> (index))
                return k;
        return -1;
    }

    /** One control's parameter, as the audio thread and the main thread see it. */
    struct Link
    {
        std::atomic<int> index { -1 };
        std::atomic<float> sent { -1.0f }, wanted { -1.0f };  // the last value given to the plugin; the block's now
        std::atomic<bool> lost { true };                      // give it again
        // Main thread
        float seen = -1.0f;
        double seenAt = 0.0;
    };
    Link links[plugincontrols::count];
    std::map<std::size_t, float> picked;  // by parameter

    /** Changes when a parameter moves that isn't a control (those are saved with the block). */
    std::vector<float> paramValues() const
    {
        std::vector<float> values;
        for (std::size_t i = 0; i < parameterList.size(); ++i)
            values.push_back (parameterList[i]->isReadOnly() || slotOf (i) >= 0 ? 0.0f : parameterList[i]->getNormalizedValue());
        return values;
    }

    const std::vector<yup::AudioParameter::Ptr>& parameters() const noexcept { return parameterList; }

    static constexpr int maxChannels = 16;
    std::unique_ptr<yup::AudioPluginInstance> plugin;
    std::string defaults;  // its settings as it came

private:
    std::vector<yup::AudioParameter::Ptr> parameterList;
    double sampleRate;
    int block, channels = 2, outputs = 2;
    std::vector<float> spare;
    yup::MidiBuffer midi;
    yup::ParameterChangeBuffer params;
    PlayHead playHead;
    std::int64_t position = 0;
};

//==============================================================================
/** Finds and opens plugins. Main thread. */
class PluginFormats
{
public:
    /** Opens the slot's plugin with its settings and controls, and publishes it; or fails the slot.
        otherPaths: where a VST3 may be if not where the rig says. offline: for a render faster (or
        slower) than real time. settle, if any, runs before the plugin's latency is read. Returns
        whether it runs. */
    bool open (PluginSlot& slot, const yup::StringArray& otherPaths = {}, bool offline = false, const std::function<void()>& settle = {});

    static PluginRef refOf (const yup::AudioPluginDescription& description);

private:
    yup::ResultValue<yup::AudioPluginDescription> describe (const PluginRef& ref, const yup::StringArray& otherPaths);
    yup::AudioPluginFormat& formatFor (const PluginRef& ref);

    yup::VST3Format vst3;
    yup::AUFormat audioUnits;
};

} // namespace tubarig
