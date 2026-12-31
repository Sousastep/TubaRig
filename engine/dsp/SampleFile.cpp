// SPDX-License-Identifier: GPL-2.0-or-later
#include "SampleFile.h"

#include "engine/core/PluginHost.h"

#include <yup_audio_formats/yup_audio_formats.h>

#include <algorithm>
#include <cmath>
#include <memory>

namespace tubarig::samples
{

namespace
{
const std::string builtinPrefix = "builtin:";
} // namespace

bool isBuiltin (const std::string& path) { return path.rfind (builtinPrefix, 0) == 0; }

std::vector<std::string> listFolder (const std::string& folder)
{
    const yup::String path (folder);
    if (! yup::File::isAbsolutePath (path) || ! yup::File (path).isDirectory())
        return {};
    std::vector<yup::File> found;
    for (const auto& f : yup::File (path).findChildFiles (yup::File::findFiles, false))
        if (! f.getFileName().startsWithChar ('.') && f.hasFileExtension ("wav"))  // "._kick.wav": macOS's own, on some drives
            found.push_back (f);
    std::sort (found.begin(), found.end(), [] (const yup::File& a, const yup::File& b)
    {
        const int order = a.getFileName().compareNatural (b.getFileName());
        return order != 0 ? order < 0 : a.getFileName().compare (b.getFileName()) < 0;
    });
    std::vector<std::string> paths;
    for (const auto& f : found)
        paths.push_back (f.getFullPathName().toStdString());
    return paths;
}

bool load (const std::string& path, SampleBuffer& out, std::string& error)
{
    out = {};
    if (path.empty() || isBuiltin (path))
    {
        error = "no file";
        return false;
    }

    const yup::File file { yup::File::isAbsolutePath (yup::String (path)) ? yup::String (path) : yup::String() };
    if (! file.existsAsFile())
    {
        error = "not found: " + path;
        return false;
    }

    yup::WaveAudioFormat wav;
    std::unique_ptr<yup::AudioFormatReader> reader (wav.createReaderFor (file.createInputStream().release()));
    if (reader == nullptr || reader->sampleRate <= 0.0 || reader->numChannels < 1 || reader->lengthInSamples < 1)
    {
        error = "not a WAV file: " + path;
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
        error = "couldn't read " + path;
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
    if (path.empty() || isBuiltin (path))
        return path.size() > builtinPrefix.size() ? "built-in " + path.substr (builtinPrefix.size()) : "built-in";
    if (const auto plugin = PluginRef::parse (path))
        return plugin->name;
    const auto end = path.find_last_not_of ('/');
    const auto name = path.substr (0, end == std::string::npos ? path.size() : end + 1);
    const auto slash = name.find_last_of ("/:");
    return slash == std::string::npos ? name : name.substr (slash + 1);
}

} // namespace tubarig::samples
