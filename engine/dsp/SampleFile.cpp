// SPDX-License-Identifier: GPL-2.0-or-later
#include "SampleFile.h"

#include <yup_audio_formats/yup_audio_formats.h>

#include <algorithm>
#include <cmath>
#include <memory>

namespace tubarig::samples
{

namespace
{
const std::string factoryPrefix = "factory:";
const std::string builtinPrefix = "builtin:";
} // namespace

std::string factoryRoot()
{
#ifdef TUBARIG_SAMPLES_DIR
    return TUBARIG_SAMPLES_DIR;
#else
    return {};
#endif
}

std::string resolve (const std::string& path)
{
    if (path.rfind (factoryPrefix, 0) == 0)
        return factoryRoot() + "/" + path.substr (factoryPrefix.size());
    return path;
}

bool load (const std::string& path, SampleBuffer& out, std::string& error)
{
    out = {};
    if (path.empty() || path.rfind (builtinPrefix, 0) == 0)
    {
        error = "no file";
        return false;
    }

    const auto full = resolve (path);
    const yup::File file { yup::String (full) };
    if (! yup::File::isAbsolutePath (yup::String (full)) || ! file.existsAsFile())
    {
        error = "not found: " + full;
        return false;
    }

    yup::WaveAudioFormat wav;
    std::unique_ptr<yup::AudioFormatReader> reader (wav.createReaderFor (file.createInputStream().release()));
    if (reader == nullptr || reader->sampleRate <= 0.0 || reader->numChannels < 1 || reader->lengthInSamples < 1)
    {
        error = "not a WAV file: " + full;
        return false;
    }

    const auto maxLength = static_cast<std::int64_t> (maxSeconds * reader->sampleRate);
    const auto length = static_cast<int> (std::min<std::int64_t> (reader->lengthInSamples, maxLength));
    const bool stereo = reader->numChannels >= 2;
    out.rate = reader->sampleRate;
    out.left.assign (static_cast<std::size_t> (length), 0.0f);
    if (stereo)
        out.right.assign (static_cast<std::size_t> (length), 0.0f);
    float* channels[] = { out.left.data(), stereo ? out.right.data() : nullptr };
    if (! reader->read (channels, stereo ? 2 : 1, 0, length))
    {
        out = {};
        error = "couldn't read " + full;
        return false;
    }

    if (reader->lengthInSamples > maxLength)  // cut: fade the end
    {
        const int fade = std::min (length, static_cast<int> (0.005 * out.rate) + 1);
        for (int i = 0; i < fade; ++i)
        {
            const float g = static_cast<float> (i) / static_cast<float> (fade);
            const auto k = static_cast<std::size_t> (length - 1 - i);
            out.left[k] *= g;
            if (stereo)
                out.right[k] *= g;
        }
    }
    return true;
}

std::string displayName (const std::string& path)
{
    if (path.empty() || path.rfind (builtinPrefix, 0) == 0)
        return "built-in";
    const auto slash = path.find_last_of ("/:");
    return slash == std::string::npos ? path : path.substr (slash + 1);
}

} // namespace tubarig::samples
