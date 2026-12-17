// SPDX-License-Identifier: GPL-2.0-or-later
#include "engine/analysis/mix/MixFiles.h"

#include "engine/analysis/mix/Plot.h"

#include <yup_audio_formats/yup_audio_formats.h>

#include <algorithm>

namespace tubarig::mix
{

AudioRegion cutRegion (const std::vector<std::vector<float>>& channels, double sampleRate, double from, double to, int firstChannel)
{
    AudioRegion r;
    r.sampleRate = sampleRate;
    r.fileChannels = static_cast<int> (channels.size());
    const std::size_t total = channels.empty() ? 0 : channels.front().size();
    r.fileSeconds = sampleRate > 0.0 ? static_cast<double> (total) / sampleRate : 0.0;
    const auto a = std::min (total, static_cast<std::size_t> (std::max (0.0, from) * sampleRate));
    const auto b = to < 0.0 ? total : std::clamp (static_cast<std::size_t> (to * sampleRate), a, total);
    r.fromSeconds = static_cast<double> (a) / sampleRate;
    r.toSeconds = static_cast<double> (b) / sampleRate;
    for (int c = firstChannel; c < std::min (r.fileChannels, firstChannel + 2); ++c)
    {
        const auto& src = channels[static_cast<std::size_t> (c)];
        r.channels.emplace_back (src.begin() + static_cast<long> (a), src.begin() + static_cast<long> (b));
    }
    return r;
}

std::optional<AudioRegion> readAudioRegion (const std::string& path, double from, double to, int firstChannel, std::string& error)
{
    const yup::File file { yup::String (path) };
    if (! file.existsAsFile())
    {
        error = "no such file: " + path;
        return std::nullopt;
    }
    std::unique_ptr<yup::AudioFormat> format;
    if (file.hasFileExtension ("wav;wave"))
        format = std::make_unique<yup::WaveAudioFormat>();
#if YUP_AUDIO_FORMAT_COREAUDIO
    else
        format = std::make_unique<yup::AppleCoreAudioFormat>();  // AIFF, CAF, M4A, MP3 ...
#endif
    std::unique_ptr<yup::AudioFormatReader> reader;
    if (format != nullptr)
        reader = format->createReaderFor (file.createInputStream().release());
    if (reader == nullptr)
    {
        error = "can't read " + path + " (WAV, or on macOS AIFF, CAF, M4A, MP3)";
        return std::nullopt;
    }

    AudioRegion r;
    r.sampleRate = reader->sampleRate;
    r.fileChannels = static_cast<int> (reader->numChannels);
    const auto total = static_cast<std::size_t> (std::max<yup::int64> (0, reader->lengthInSamples));
    r.fileSeconds = r.sampleRate > 0.0 ? static_cast<double> (total) / r.sampleRate : 0.0;
    if (firstChannel < 0 || firstChannel >= r.fileChannels)
    {
        error = path + " has " + std::to_string (r.fileChannels) + " channels";
        return std::nullopt;
    }
    const auto a = std::min (total, static_cast<std::size_t> (std::max (0.0, from) * r.sampleRate));
    const auto b = to < 0.0 ? total : std::clamp (static_cast<std::size_t> (to * r.sampleRate), a, total);
    if (b <= a)
    {
        error = "the region is empty (the file is " + std::to_string (r.fileSeconds) + " s)";
        return std::nullopt;
    }
    r.fromSeconds = static_cast<double> (a) / r.sampleRate;
    r.toSeconds = static_cast<double> (b) / r.sampleRate;

    // Read every channel (the readers' channel selection is for stereo only), keep the pair
    const int keep = std::min (2, r.fileChannels - firstChannel);
    r.channels.assign (static_cast<std::size_t> (keep), std::vector<float> (b - a));
    constexpr std::size_t chunk = 1 << 16;
    std::vector<std::vector<float>> scratch (static_cast<std::size_t> (r.fileChannels), std::vector<float> (chunk));
    std::vector<float*> ptrs;
    for (auto& s : scratch)
        ptrs.push_back (s.data());
    for (std::size_t pos = a; pos < b; pos += chunk)
    {
        const auto n = std::min (chunk, b - pos);
        if (! reader->read (ptrs.data(), r.fileChannels, static_cast<yup::int64> (pos), static_cast<int> (n)))
        {
            error = "read error in " + path;
            return std::nullopt;
        }
        for (int c = 0; c < keep; ++c)
            std::copy_n (scratch[static_cast<std::size_t> (firstChannel + c)].data(), n,
                         r.channels[static_cast<std::size_t> (c)].data() + (pos - a));
    }
    return r;
}

bool writeAnalysis (Analysis& analysis, const std::string& jsonPath, const SpectrumSummary* overlay, std::string& error)
{
    const yup::File json { yup::String (jsonPath) };
    if (! json.getParentDirectory().createDirectory())
    {
        error = "can't create " + json.getParentDirectory().getFullPathName().toStdString();
        return false;
    }
    auto stem = json.getFileName();
    if (stem.endsWithIgnoreCase (".json"))
        stem = stem.dropLastCharacters (5);
    auto sibling = [&] (const char* suffix) { return (stem + suffix).toStdString(); };
    analysis.pictures.spectrogramPng = sibling (".spectrogram.png");
    analysis.pictures.spectrumPng = sibling (".spectrum.png");
    analysis.pictures.envelopesPng = sibling (".envelopes.png");
    auto pathOf = [&] (const std::string& name) { return json.getSiblingFile (yup::String (name)).getFullPathName().toStdString(); };

    const auto mine = summarise (analysis);
    if (! drawSpectrogram (analysis).writePng (pathOf (analysis.pictures.spectrogramPng))
        || ! drawSpectrum (mine, analysis.thirdOctaves, overlay).writePng (pathOf (analysis.pictures.spectrumPng))
        || ! drawEnvelopes (analysis).writePng (pathOf (analysis.pictures.envelopesPng)))
    {
        error = "can't write the pictures beside " + jsonPath;
        return false;
    }
    json.deleteFile();
    if (! json.replaceWithText (yup::String (toJson (analysis))))
    {
        error = "can't write " + jsonPath;
        return false;
    }
    return true;
}

} // namespace tubarig::mix
