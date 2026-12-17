// SPDX-License-Identifier: GPL-2.0-or-later
#include "TakeFormat.h"

#include <yup_core/yup_core.h>

#include <algorithm>
#include <fstream>
#include <iterator>

namespace tubarig::capture
{

bool samePad (const ControllerState& a, const ControllerState& b) noexcept
{
    return a.connected == b.connected && a.deviceId == b.deviceId && a.lastTimestampNs == b.lastTimestampNs
        && a.buttons == b.buttons && std::memcmp (a.axes.data(), b.axes.data(), sizeof (float) * a.axes.size()) == 0;
}

void ByteWriter::putClock (const TempoClock::State& s) noexcept
{
    put (s.sampleRate);
    put (s.bpm);
    put (s.beatsPerBar);
    put (s.swing);
    put (static_cast<std::uint8_t> (s.playing));
    put (static_cast<std::uint8_t> (s.linkEnabled));
    put (static_cast<std::uint8_t> (s.linkActive));
    put (s.beatsPerSample);
    put (s.sampleCount);
    put (s.anchorSample);
    put (s.anchorBeat);
    put (s.lastPosition);
    put (s.generation);
    for (const auto t : s.taps)
        put (t);
    put (s.numTaps);
    put (s.runTaps);
    put (s.runFirstBeat);
    put (s.tapTimeoutSamples);
    put (s.tapTimeoutSeconds);
}

void ByteWriter::putPad (const ControllerState& p) noexcept
{
    put (static_cast<std::uint8_t> (p.connected));
    put (p.deviceId);
    put (p.lastTimestampNs);
    for (const auto a : p.axes)
        put (a);
    put (p.buttons);
}

std::vector<std::uint8_t> controlHeader (double sampleRate, int numDry, int numHeard)
{
    std::vector<std::uint8_t> bytes (64);
    ByteWriter w { bytes.data(), bytes.size() };
    w.put (controlMagic);
    w.put (controlVersion);
    w.put (sampleRate);
    w.put (static_cast<std::uint16_t> (numDry));
    w.put (static_cast<std::uint16_t> (numHeard));
    bytes.resize (w.size);
    return bytes;
}

namespace
{
struct ByteReader
{
    const std::uint8_t* data = nullptr;
    std::size_t size = 0, at = 0;
    bool failed = false;

    template <typename T>
    T get() noexcept
    {
        T value {};
        if (at + sizeof (T) > size)
        {
            failed = true;
            at = size;
            return value;
        }
        std::memcpy (&value, data + at, sizeof (T));
        at += sizeof (T);
        return value;
    }

    TempoClock::State getClock() noexcept
    {
        TempoClock::State s;
        s.sampleRate = get<double>();
        s.bpm = get<double>();
        s.beatsPerBar = get<std::int32_t>();
        s.swing = get<double>();
        s.playing = get<std::uint8_t>() != 0;
        s.linkEnabled = get<std::uint8_t>() != 0;
        s.linkActive = get<std::uint8_t>() != 0;
        s.beatsPerSample = get<double>();
        s.sampleCount = get<std::int64_t>();
        s.anchorSample = get<std::int64_t>();
        s.anchorBeat = get<double>();
        s.lastPosition = get<double>();
        s.generation = get<std::uint64_t>();
        for (auto& t : s.taps)
            t = get<std::int64_t>();
        s.numTaps = get<std::int32_t>();
        s.runTaps = get<std::int32_t>();
        s.runFirstBeat = get<double>();
        s.tapTimeoutSamples = get<std::int64_t>();
        s.tapTimeoutSeconds = get<double>();
        return s;
    }

    ControllerState getPad() noexcept
    {
        ControllerState p;
        p.connected = get<std::uint8_t>() != 0;
        p.deviceId = get<std::uint32_t>();
        p.lastTimestampNs = get<std::uint64_t>();
        for (auto& a : p.axes)
            a = get<float>();
        p.buttons = get<std::uint32_t>();
        return p;
    }
};
} // namespace

std::optional<ControlFile> readControlFile (const std::string& path)
{
    std::ifstream in (path, std::ios::binary);
    if (! in)
        return std::nullopt;
    const std::vector<std::uint8_t> bytes ((std::istreambuf_iterator<char> (in)), std::istreambuf_iterator<char>());
    ByteReader r { bytes.data(), bytes.size() };
    if (r.get<std::uint32_t>() != controlMagic)
        return std::nullopt;
    ControlFile file;
    file.version = r.get<std::uint32_t>();
    if (file.version != controlVersion)
        return std::nullopt;
    file.sampleRate = r.get<double>();
    file.numDry = r.get<std::uint16_t>();
    file.numHeard = r.get<std::uint16_t>();
    if (r.failed)
        return std::nullopt;

    while (r.at < r.size)
    {
        CallbackRecord c;
        c.n = static_cast<int> (r.get<std::uint32_t>());
        const auto flags = r.get<std::uint16_t>();
        if (flags & hasStart)
        {
            StartState s;
            s.clock = r.getClock();
            s.fired = r.get<std::uint32_t>();
            s.graphLanded = r.get<std::uint32_t>();
            s.manualLanded = r.get<std::uint32_t>();
            c.start = s;
        }
        if (flags & hasMidiState)
        {
            const auto count = r.get<std::uint16_t>();
            for (int i = 0; i < count && ! r.failed; ++i)
            {
                const auto index = r.get<std::uint16_t>();
                const auto channel = r.get<MidiInputState::Channel>();
                if (index < MidiInputState::numSlots)
                    c.midiState.push_back ({ index, channel });
            }
        }
        if (flags & hasPad)
            c.pad = r.getPad();
        if (flags & hasMidi)
        {
            const int count = r.get<std::uint16_t>();
            for (int i = 0; i < count && ! r.failed; ++i)
            {
                MidiInRecord m;
                m.slot = r.get<std::uint8_t>();
                m.event.status = r.get<std::uint8_t>();
                m.event.data1 = r.get<std::uint8_t>();
                m.event.data2 = r.get<std::uint8_t>();
                m.event.size = r.get<std::uint8_t>();
                c.midi.push_back (m);
            }
        }
        if (flags & hasTempo)
        {
            const int count = r.get<std::uint8_t>();
            for (int i = 0; i < count && ! r.failed; ++i)
            {
                TempoCommand t;
                t.type = static_cast<TempoCommand::Type> (r.get<std::uint8_t>());
                t.value = r.get<double>();
                c.tempo.push_back (t);
            }
        }
        if (flags & hasLink)
        {
            const int count = r.get<std::uint8_t>();
            for (int i = 0; i < count && ! r.failed; ++i)
            {
                LinkChange l;
                l.at = r.get<std::int32_t>();
                l.clock = r.getClock();
                c.link.push_back (l);
            }
        }
        if (flags & hasFired)
            c.fired = r.get<std::uint32_t>();
        if (flags & hasGraph)
            c.graphLanded = r.get<std::uint32_t>();
        if (flags & hasManual)
            c.manualLanded = r.get<std::uint32_t>();
        c.beat = r.get<double>();
        c.hash = r.get<std::uint64_t>();
        if (r.failed)
        {
            file.truncated = true;
            break;
        }
        file.callbacks.push_back (std::move (c));
    }
    return file;
}

//==============================================================================
namespace
{
void putU32 (std::FILE* f, std::uint32_t v) { std::fwrite (&v, 4, 1, f); }
void putU16 (std::FILE* f, std::uint16_t v) { std::fwrite (&v, 2, 1, f); }

/** RIFF + fmt (IEEE float) + fact + data header: 58 bytes, sizes from dataBytes. */
void writeWavHeader (std::FILE* f, int channels, double sampleRate, std::uint64_t dataBytes)
{
    const auto data = static_cast<std::uint32_t> (std::min<std::uint64_t> (dataBytes, 0xffffffffull - 58));
    const auto ch = static_cast<std::uint16_t> (channels);
    const auto rate = static_cast<std::uint32_t> (std::lround (sampleRate));
    std::fwrite ("RIFF", 1, 4, f);
    putU32 (f, 50 + data);
    std::fwrite ("WAVE", 1, 4, f);
    std::fwrite ("fmt ", 1, 4, f);
    putU32 (f, 18);
    putU16 (f, 3);  // WAVE_FORMAT_IEEE_FLOAT
    putU16 (f, ch);
    putU32 (f, rate);
    putU32 (f, rate * ch * 4u);
    putU16 (f, static_cast<std::uint16_t> (ch * 4u));
    putU16 (f, 32);
    putU16 (f, 0);  // cbSize
    std::fwrite ("fact", 1, 4, f);
    putU32 (f, 4);
    putU32 (f, ch > 0 ? data / (ch * 4u) : 0u);
    std::fwrite ("data", 1, 4, f);
    putU32 (f, data);
}
} // namespace

bool WavWriter::open (const std::string& path, int channels, double sampleRate)
{
    close();
    file = std::fopen (path.c_str(), "wb");
    if (file == nullptr)
        return false;
    numChannels = channels;
    dataBytes = 0;
    rate = sampleRate;
    writeWavHeader (file, channels, sampleRate, 0);
    return true;
}

bool WavWriter::write (const void* interleaved, std::size_t bytes)
{
    if (file == nullptr)
        return false;
    const bool ok = std::fwrite (interleaved, 1, bytes, file) == bytes;
    dataBytes += bytes;
    return ok;
}

void WavWriter::close()
{
    if (file == nullptr)
        return;
    std::fflush (file);
    std::fseek (file, 0, SEEK_SET);
    writeWavHeader (file, numChannels, rate, dataBytes);
    std::fclose (file);
    file = nullptr;
}

std::optional<WavData> readWav (const std::string& path)
{
    std::ifstream in (path, std::ios::binary);
    if (! in)
        return std::nullopt;
    const std::vector<std::uint8_t> bytes ((std::istreambuf_iterator<char> (in)), std::istreambuf_iterator<char>());
    if (bytes.size() < 12 || std::memcmp (bytes.data(), "RIFF", 4) != 0 || std::memcmp (bytes.data() + 8, "WAVE", 4) != 0)
        return std::nullopt;

    int format = 0, channels = 0, bits = 0;
    double sampleRate = 0.0;
    std::size_t at = 12;
    while (at + 8 <= bytes.size())
    {
        std::uint32_t chunk = 0;
        std::memcpy (&chunk, bytes.data() + at + 4, 4);
        const auto* body = bytes.data() + at + 8;
        const std::size_t available = bytes.size() - (at + 8);
        if (std::memcmp (bytes.data() + at, "fmt ", 4) == 0 && chunk >= 16 && available >= 16)
        {
            std::uint16_t f = 0, c = 0, b = 0;
            std::uint32_t r = 0;
            std::memcpy (&f, body, 2);
            std::memcpy (&c, body + 2, 2);
            std::memcpy (&r, body + 4, 4);
            std::memcpy (&b, body + 14, 2);
            format = f;
            channels = c;
            sampleRate = r;
            bits = b;
            if (format == 0xfffe && chunk >= 40 && available >= 40)
            {
                std::memcpy (&f, body + 24, 2);  // extensible: the sub-format's tag
                format = f;
            }
        }
        else if (std::memcmp (bytes.data() + at, "data", 4) == 0)
        {
            if (channels <= 0 || (format != 1 && format != 3) || bits % 8 != 0 || bits == 0)
                return std::nullopt;
            const std::size_t size = std::min<std::size_t> (chunk, available);
            const std::size_t frameBytes = static_cast<std::size_t> (channels) * static_cast<std::size_t> (bits / 8);
            const std::size_t frames = size / frameBytes;
            WavData wav;
            wav.sampleRate = sampleRate;
            wav.channels.assign (static_cast<std::size_t> (channels), std::vector<float> (frames));
            for (std::size_t i = 0; i < frames; ++i)
                for (std::size_t ch = 0; ch < static_cast<std::size_t> (channels); ++ch)
                {
                    const auto* s = body + i * frameBytes + ch * static_cast<std::size_t> (bits / 8);
                    float v = 0.0f;
                    if (format == 3 && bits == 32)
                        std::memcpy (&v, s, 4);
                    else if (format == 1 && bits == 16)
                    {
                        std::int16_t x;
                        std::memcpy (&x, s, 2);
                        v = static_cast<float> (x) / 32768.0f;
                    }
                    else if (format == 1 && bits == 24)
                    {
                        const std::int32_t x = static_cast<std::int32_t> ((static_cast<std::uint32_t> (s[0]) << 8) | (static_cast<std::uint32_t> (s[1]) << 16)
                                                                          | (static_cast<std::uint32_t> (s[2]) << 24)) >> 8;
                        v = static_cast<float> (x) / 8388608.0f;
                    }
                    else if (format == 1 && bits == 32)
                    {
                        std::int32_t x;
                        std::memcpy (&x, s, 4);
                        v = static_cast<float> (static_cast<double> (x) / 2147483648.0);
                    }
                    else
                        return std::nullopt;
                    wav.channels[ch][i] = v;
                }
            return wav;
        }
        at += 8 + chunk + (chunk & 1u);
    }
    return std::nullopt;
}

//==============================================================================
std::optional<TakeInfo> readTakeInfo (const std::string& folder)
{
    const auto file = yup::File (yup::String (folder)).getChildFile ("take.json");
    if (! file.existsAsFile())
        return std::nullopt;
    yup::var doc;
    if (yup::JSON::parse (file.loadFileAsString(), doc).failed() || doc.getDynamicObject() == nullptr)
        return std::nullopt;

    const auto text = [&doc] (const char* key) { return doc.getProperty (key, "").toString().toStdString(); };
    const auto ints = [&doc] (const char* key)
    {
        std::vector<int> v;
        if (const auto* a = doc.getProperty (key, {}).getArray())
            for (const auto& x : *a)
                v.push_back (static_cast<int> (x));
        return v;
    };
    TakeInfo t;
    t.formatVersion = static_cast<int> (doc.getProperty ("format", 0));
    t.appVersion = text ("app_version");
    t.gitHash = text ("git_hash");
    t.build = text ("build");
    t.maxBlock = static_cast<int> (doc.getProperty ("max_block", 0));
    t.fresh = static_cast<bool> (doc.getProperty ("fresh", false));
    const auto devices = [&doc] (const char* key)
    {
        std::vector<IoDevice> v;
        if (const auto* a = doc.getProperty (key, {}).getArray())
            for (const auto& x : *a)
                v.push_back ({ x.getProperty ("identifier", "").toString().toStdString(), x.getProperty ("name", "").toString().toStdString(),
                               static_cast<int> (x.getProperty ("slot", -1)) });
        return v;
    };
    t.midiIn = devices ("midi_in");
    t.midiOut = devices ("midi_out");
    t.name = text ("name");
    t.notes = text ("notes");
    t.started = text ("started");
    t.sampleRate = static_cast<double> (doc.getProperty ("sample_rate", 0.0));
    t.dryChannels = ints ("dry_channels");
    t.heardChannels = ints ("heard_channels");
    t.deviceInputs = static_cast<int> (doc.getProperty ("device_inputs", 0));
    t.deviceOutputs = static_cast<int> (doc.getProperty ("device_outputs", 0));
    t.seconds = static_cast<double> (doc.getProperty ("seconds", 0.0));
    t.samples = static_cast<std::uint64_t> (static_cast<yup::int64> (doc.getProperty ("samples", 0)));
    t.callbacks = static_cast<std::uint64_t> (static_cast<yup::int64> (doc.getProperty ("callbacks", 0)));
    const auto tempo = doc.getProperty ("tempo", {});
    t.bpm = static_cast<double> (tempo.getProperty ("bpm", 0.0));
    t.beatsPerBar = static_cast<int> (tempo.getProperty ("beats_per_bar", 4));
    t.swing = static_cast<double> (tempo.getProperty ("swing", 0.0));
    t.playing = static_cast<bool> (tempo.getProperty ("playing", true));
    t.beat = static_cast<double> (tempo.getProperty ("beat", 0.0));
    t.link = static_cast<bool> (tempo.getProperty ("link", false));
    t.linkPeers = static_cast<int> (tempo.getProperty ("link_peers", 0));
    t.manualEdits = static_cast<std::uint32_t> (static_cast<int> (doc.getProperty ("manual_edits", 0)));
    t.graphActions = static_cast<std::uint32_t> (static_cast<int> (doc.getProperty ("graph_actions", 0)));
    t.dropped = static_cast<std::uint32_t> (static_cast<int> (doc.getProperty ("dropped", 0)));
    t.damaged = static_cast<bool> (doc.getProperty ("damaged", false));
    t.damage = text ("damage");
    t.heard = static_cast<bool> (doc.getProperty ("heard", false));
    t.complete = static_cast<bool> (doc.getProperty ("complete", false));
    return t;
}

} // namespace tubarig::capture
