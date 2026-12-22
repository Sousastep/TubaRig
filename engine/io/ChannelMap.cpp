// SPDX-License-Identifier: GPL-2.0-or-later
#include "ChannelMap.h"

#include <algorithm>

namespace tubarig
{

namespace
{
constexpr int maxChannels = 64;  // Engine::maxDeviceChannels

int route (const std::map<int, int>& map, int rigChannel, int available)
{
    const auto it = map.find (rigChannel);
    const int channel = it != map.end() ? it->second : rigChannel;
    return channel >= 0 && channel < available ? channel : -1;
}

yup::Result read (const yup::var& root, const char* key, std::map<int, int>& map)
{
    const auto value = root.getProperty (key, {});
    if (value.isVoid())
        return yup::Result::ok();
    const auto* object = value.getDynamicObject();
    if (object == nullptr)
        return yup::Result::fail (yup::String ("\"") + key + "\" must be an object, e.g. { \"3\": 1, \"4\": 2 }");
    for (const auto& property : object->getProperties())
    {
        const auto from = property.name.toString();
        const bool number = property.value.isInt() || property.value.isInt64() || property.value.isDouble();
        const int to = number ? static_cast<int> (property.value) : -1;
        if (! from.containsOnly ("0123456789") || from.getIntValue() < 1 || from.getIntValue() > maxChannels || to < 0 || to > maxChannels)
            return yup::Result::fail (yup::String (key) + ": \"" + from + "\": " + property.value.toString() + " isn't a channel (from 1, or 0 for nowhere)");
        map[from.getIntValue() - 1] = to - 1;
    }
    return yup::Result::ok();
}
} // namespace

yup::Result ChannelMap::parse (const yup::String& json, ChannelMap& result)
{
    yup::var root;
    if (auto r = yup::JSON::parse (json, root); r.failed())
        return r;
    if (root.getDynamicObject() == nullptr)
        return yup::Result::fail ("not an object");
    ChannelMap map;
    if (auto r = read (root, "inputs", map.inputs); r.failed())
        return r;
    if (auto r = read (root, "outputs", map.outputs); r.failed())
        return r;
    result = std::move (map);
    return yup::Result::ok();
}

int ChannelMap::outputFor (int rigChannel, int numOuts) const { return route (outputs, rigChannel, numOuts); }
int ChannelMap::inputFor (int rigChannel, int numIns) const { return route (inputs, rigChannel, numIns); }

void ChannelMap::prepare (int numIns, int numOuts, int maxBlock)
{
    hardwareIns = numIns;
    hardwareOuts = numOuts;
    const auto count = [] (const std::map<int, int>& map, int channels)
    { return std::min (maxChannels, map.empty() ? channels : std::max (channels, map.rbegin()->first + 1)); };

    inputRoutes.clear();
    for (int c = 0; c < count (inputs, numIns); ++c)
        inputRoutes.push_back (inputFor (c, numIns));
    rigIns.assign (inputRoutes.size(), nullptr);

    outputRoutes.clear();
    for (int c = 0; c < count (outputs, numOuts); ++c)
        outputRoutes.push_back (outputFor (c, numOuts));
    buffers.assign (outputRoutes.size(), std::vector<float> (static_cast<std::size_t> (std::max (1, maxBlock))));
    rigOuts.clear();
    for (std::size_t c = 0; c < buffers.size(); ++c)
        rigOuts.push_back (outputRoutes[c] >= 0 ? buffers[c].data() : nullptr);
}

} // namespace tubarig
