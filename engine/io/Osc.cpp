// SPDX-License-Identifier: GPL-2.0-or-later
#include "Osc.h"

#include <cmath>
#include <cstdio>
#include <cstring>

namespace tubarig
{

int encodeOsc (const OscOutRequest& r, std::uint8_t* out, int capacity) noexcept
{
    int n = 0;
    const auto putString = [&] (const char* s) noexcept
    {
        const int len = static_cast<int> (::strnlen (s, 64));
        const int padded = (len / 4 + 1) * 4;  // at least one terminating zero
        if (n + padded > capacity)
            return false;
        std::memcpy (out + n, s, static_cast<std::size_t> (len));
        std::memset (out + n + len, 0, static_cast<std::size_t> (padded - len));
        n += padded;
        return true;
    };
    const auto putWord = [&] (std::uint32_t w) noexcept
    {
        if (n + 4 > capacity)
            return false;
        out[n] = static_cast<std::uint8_t> (w >> 24);
        out[n + 1] = static_cast<std::uint8_t> (w >> 16);
        out[n + 2] = static_cast<std::uint8_t> (w >> 8);
        out[n + 3] = static_cast<std::uint8_t> (w);
        n += 4;
        return true;
    };

    if (r.address[0] != '/' || ! putString (r.address.data()))
        return 0;
    switch (r.type)
    {
        case OscOutRequest::Type::float32:
        {
            std::uint32_t bits = 0;
            std::memcpy (&bits, &r.value, 4);
            return putString (",f") && putWord (bits) ? n : 0;
        }
        case OscOutRequest::Type::int32:
        {
            const auto v = static_cast<std::int32_t> (std::lround (r.value));
            return putString (",i") && putWord (static_cast<std::uint32_t> (v)) ? n : 0;
        }
        case OscOutRequest::Type::boolean: return putString (r.value > 0.5f ? ",T" : ",F") ? n : 0;
        case OscOutRequest::Type::none: return putString (",") ? n : 0;
    }
    return 0;
}

std::string describeOsc (const OscOutRequest& r)
{
    char text[128];
    switch (r.type)
    {
        case OscOutRequest::Type::float32: std::snprintf (text, sizeof (text), "%s %.3f", r.address.data(), static_cast<double> (r.value)); break;
        case OscOutRequest::Type::int32: std::snprintf (text, sizeof (text), "%s %ld", r.address.data(), std::lround (r.value)); break;
        case OscOutRequest::Type::boolean: std::snprintf (text, sizeof (text), "%s %s", r.address.data(), r.value > 0.5f ? "true" : "false"); break;
        case OscOutRequest::Type::none: std::snprintf (text, sizeof (text), "%s", r.address.data()); break;
    }
    return text;
}

bool isValidOscAddress (const std::string& a)
{
    if (a.empty() || a[0] != '/' || a.size() >= 64)
        return false;
    for (const char c : a)
        if (c <= ' ' || c > '~' || std::strchr ("#*,?[]{}", c) != nullptr)
            return false;
    return true;
}

} // namespace tubarig
