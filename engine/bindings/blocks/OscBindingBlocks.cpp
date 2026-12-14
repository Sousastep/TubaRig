// SPDX-License-Identifier: GPL-2.0-or-later
// OSC Send (PLAN_MIDI_OSC.md 10c): sends a value as an OSC message over UDP to a host and port of
// its own, through the app's OSC sender thread.
#include "OscBindingBlocks.h"

#include <algorithm>
#include <cmath>

namespace tubarig
{

namespace
{
using P = PortType;
using K = SettingSpec::Kind;

/** Sends `value` as /address <value> to host:port. mode change: whenever the value changes, at
    most rate_hz times a second (0 = every change), the last value always arriving; mode trigger:
    only on `send`. A `send` trigger always sends at once. arg_type float (the value), int (rounded),
    bool (T above 0.5, else F) or none (no argument, e.g. a "go" message). */
class OscSendBlock final : public BindingBlock
{
public:
    const BindingBlockInfo& info() const override
    {
        static const BindingBlockInfo i { "OscSend",
                                          { { "value", P::value }, { "send", P::trigger } },
                                          {},
                                          { { "address", K::text, "", 0.0f, "/tubarig/value", true },
                                            { "host", K::text, "", 0.0f, "127.0.0.1" },
                                            { "port", K::number, "", 9000.0f, "", true },
                                            { "arg_type", K::choice, "float|int|bool|none" },
                                            { "mode", K::choice, "change|trigger" },
                                            { "rate_hz", K::number, "", 60.0f } },
                                          "sends a value as an OSC message (UDP) to another program", "OSC" };
        return i;
    }

    std::string configure (const BindingSettings& s, BlockConfig& c) const override
    {
        const auto address = s.str ("address", "/tubarig/value"), host = s.str ("host", "127.0.0.1");
        if (! isValidOscAddress (address))
            return "address: '" + address + "' must start with / and have no spaces or # * , ? [ ] { }";
        if (host.empty() || host.size() >= c.text2.size())
            return "host: give a name or address (e.g. 127.0.0.1)";
        const float port = std::round (s.num ("port", 9000.0f));
        if (port < 1.0f || port > 65535.0f)
            return "port: 1 to 65535";
        copyText (c.text, address);
        copyText (c.text2, host);
        c.num[0] = port;
        const auto type = s.str ("arg_type", "float"), mode = s.str ("mode", "change");
        const char* types[] = { "float", "int", "bool", "none" };
        const auto t = std::find (std::begin (types), std::end (types), type);
        if (t == std::end (types))
            return "arg_type: unknown value '" + type + "'";
        if (mode != "change" && mode != "trigger")
            return "mode: unknown value '" + mode + "'";
        c.num[1] = static_cast<float> (t - std::begin (types));
        c.num[2] = mode == "trigger" ? 1.0f : 0.0f;
        c.num[3] = std::clamp (s.num ("rate_hz", 60.0f), 0.0f, 1000.0f);
        return {};
    }

    void tick (const BlockConfig& c, const Signal* const* in, Signal*, const TickContext& ctx) noexcept override
    {
        clock += static_cast<double> (ctx.dt);
        const float v = in[0]->x;
        const bool forced = in[1]->on();
        bool fire = forced;
        if (! fire && c.num[2] < 0.5f && (c.connected & 1u) != 0 && (! sentOnce || v != lastSent))
        {
            const double interval = c.num[3] > 0.0f ? 1.0 / static_cast<double> (c.num[3]) : 0.0;
            fire = clock - lastTime >= interval - 1.0e-9;
        }
        if (! fire)
            return;
        OscOutRequest r;
        r.address = c.text;
        r.host = c.text2;
        r.port = static_cast<std::uint16_t> (c.num[0]);
        r.type = static_cast<OscOutRequest::Type> (static_cast<int> (c.num[1]));
        r.value = v;
        ctx.sendOsc (r);
        lastSent = v;
        lastTime = clock;
        sentOnce = true;
    }

private:
    double clock = 0.0, lastTime = -1.0e9;
    float lastSent = 0.0f;
    bool sentOnce = false;
};

template <class T>
BindingRegistry::Entry entry()
{
    return { T().info().type, [] { return BindingBlockPtr (std::make_shared<T>()); } };
}
} // namespace

std::vector<BindingRegistry::Entry> oscBindingEntries()
{
    return { entry<OscSendBlock>() };
}

} // namespace tubarig
