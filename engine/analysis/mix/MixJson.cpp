// SPDX-License-Identifier: GPL-2.0-or-later
#include "engine/analysis/mix/MixJson.h"

#include <yup_core/yup_core.h>

#include <cstdio>

namespace tubarig::mix
{
namespace
{
/** A small pretty-printer: objects indented, number arrays on one line. */
class Writer
{
public:
    std::string text;

    void open (const char* key = nullptr) { item (key), text += "{", ++depth, first = true; }
    void close() { --depth, newline(), text += "}", first = false; }
    void number (const char* key, double v, int decimals = 2) { item (key), text += num (v, decimals); }
    void integer (const char* key, long v) { item (key), text += std::to_string (v); }
    void boolean (const char* key, bool v) { item (key), text += v ? "true" : "false"; }
    void string (const char* key, const std::string& v) { item (key), text += quote (v); }
    void numbers (const char* key, const std::vector<double>& v, int decimals = 2)
    {
        item (key);
        text += "[";
        for (std::size_t i = 0; i < v.size(); ++i)
            text += (i > 0 ? ", " : "") + num (v[i], decimals);
        text += "]";
    }
    void openArray (const char* key) { item (key), text += "[", ++depth, first = true; }
    void closeArray() { --depth, newline(), text += "]", first = false; }

private:
    int depth = 0;
    bool first = true;

    void newline()
    {
        text += "\n";
        text.append (static_cast<std::size_t> (depth) * 2, ' ');
    }
    void item (const char* key)
    {
        if (! first)
            text += ",";
        first = false;
        if (depth > 0)
            newline();
        if (key != nullptr)
            text += quote (key) + ": ";
    }
    static std::string num (double v, int decimals)
    {
        if (! std::isfinite (v))
            return "null";
        char buffer[64];
        std::snprintf (buffer, sizeof (buffer), "%.*f", decimals, v);
        std::string s = buffer;
        if (s.find ('.') != std::string::npos)
        {
            while (s.back() == '0')
                s.pop_back();
            if (s.back() == '.')
                s.pop_back();
        }
        return s == "-0" ? "0" : s;
    }
    static std::string quote (const std::string& s)
    {
        std::string out = "\"";
        for (const char c : s)
        {
            if (c == '"' || c == '\\')
                out += '\\', out += c;
            else if (static_cast<unsigned char> (c) < 0x20)
            {
                char buffer[8];
                std::snprintf (buffer, sizeof (buffer), "\\u%04x", static_cast<unsigned> (static_cast<unsigned char> (c)));
                out += buffer;
            }
            else
                out += c;
        }
        return out + "\"";
    }
};

void writeBands (Writer& w, const char* key, const std::vector<Band>& bands)
{
    w.openArray (key);
    for (const auto& b : bands)
    {
        w.open();
        w.string ("name", b.name);
        w.number ("centre_hz", b.centreHz, 1);
        w.number ("lo_hz", b.loHz, 1);
        w.number ("hi_hz", b.hiHz, 1);
        w.string ("tuba", b.tuba);
        w.number ("weight", b.weight, 2);
        w.boolean ("valid", b.valid);
        w.close();
    }
    w.closeArray();
}

void writeMotion (Writer& w, const MotionBand& m, bool withCentre)
{
    if (withCentre)
        w.number ("centre_hz", m.centreHz, 1);
    w.openArray ("peaks");
    for (const auto& p : m.peaks)
    {
        w.open();
        w.number ("hz", p.hz, 3);
        w.number ("beats", p.beats, 3);
        if (p.note.empty())
            w.number ("note", nan);
        else
            w.string ("note", p.note);
        w.number ("error_pct", p.errorPercent, 1);
        w.number ("depth_db", p.depthDb, 2);
        w.close();
    }
    w.closeArray();
    w.open ("depth_at_db");
    for (const auto& [name, depth] : m.depthAtDb)
        w.number (name.c_str(), depth, 2);
    w.close();
}
} // namespace

std::string toJson (const Analysis& a)
{
    Writer w;
    w.open();
    w.string ("schema", "tubarig-mix-analysis");
    w.integer ("version", schemaVersion);

    w.open ("source");
    w.string ("kind", a.source.kind);
    w.string ("path", a.source.path);
    w.string ("label", a.source.label);
    w.number ("from_s", a.source.fromSeconds, 3);
    w.number ("to_s", a.source.toSeconds, 3);
    w.number ("seconds", a.source.seconds, 3);
    w.number ("sample_rate", a.source.sampleRate, 0);
    w.integer ("channels", a.source.channels);
    w.integer ("file_channels", a.source.fileChannels);
    w.integer ("first_channel", a.source.firstChannel);
    w.string ("pitch_source", a.source.pitchSource);
    w.close();

    w.open ("tempo");
    w.number ("bpm", a.tempo.bpm, 2);
    w.string ("source", a.tempo.source);
    w.number ("confidence", a.tempo.confidence, 2);
    w.integer ("beats_per_bar", a.tempo.beatsPerBar);
    w.close();

    w.open ("bands");
    writeBands (w, "third_octave", a.thirdOctaves);
    writeBands (w, "octave", a.octaves);
    w.close();

    const auto& l = a.loudness;
    w.open ("loudness");
    w.number ("integrated_lufs", l.integratedLufs);
    w.number ("momentary_max_lufs", l.momentaryMaxLufs);
    w.number ("short_term_max_lufs", l.shortTermMaxLufs);
    w.number ("range_lu", l.rangeLu);
    w.number ("true_peak_dbtp", l.truePeakDbtp);
    w.number ("sample_peak_dbfs", l.samplePeakDbfs);
    w.number ("rms_dbfs", l.rmsDbfs);
    w.number ("crest_db", l.crestDb);
    w.number ("plr_db", l.plrDb);
    w.close();

    const auto& s = a.spectrum;
    w.open ("spectrum");
    w.numbers ("level_db", s.levelDb, 1);
    w.numbers ("rel_db", s.relDb, 1);
    w.numbers ("p10_db", s.p10Db, 1);
    w.numbers ("p95_db", s.p95Db, 1);
    w.numbers ("dynamics_db", s.dynamicsDb, 1);
    w.number ("tilt_db_per_oct", s.tiltDbPerOct);
    w.number ("tilt_low_db_per_oct", s.tiltLowDbPerOct);
    w.number ("tilt_high_db_per_oct", s.tiltHighDbPerOct);
    w.close();

    const auto& st = a.stereo;
    w.open ("stereo");
    w.integer ("channels", st.channels);
    w.number ("width", st.overall.width, 3);
    w.number ("correlation", st.overall.correlation, 3);
    w.number ("side_to_mid_db", st.sideToMidDb, 1);
    w.open ("bands");
    {
        std::vector<double> width, corr;
        for (const auto& b : st.bands)
            width.push_back (b.width), corr.push_back (b.correlation);
        w.numbers ("width", width, 3);
        w.numbers ("correlation", corr, 3);
    }
    w.close();
    w.open ("sub");
    w.number ("cutoff_hz", st.subCutoffHz, 0);
    w.number ("width", st.sub.width, 3);
    w.number ("correlation", st.sub.correlation, 3);
    w.number ("mono_loss_db", st.subMonoLossDb, 2);
    w.close();
    w.close();

    const auto& t = a.texture;
    w.open ("texture");
    w.number ("flatness", t.flatness, 3);
    w.number ("flatness_db", t.flatnessDb, 1);
    w.number ("peaks_per_octave", t.peaksPerOctave, 2);
    w.number ("pitched_s", t.pitchedSeconds, 1);
    w.number ("median_f0_hz", t.medianF0Hz, 1);
    w.number ("sub_octave_db", t.subOctaveDb, 1);
    w.number ("upper_harmonics_db", t.upperHarmonicsDb, 1);
    w.open ("decay");
    w.string ("method", t.decay.method);
    w.integer ("count", t.decay.count);
    w.number ("rt60_s", t.decay.rt60Seconds, 2);
    w.number ("tail_300ms_db", t.decay.tail300msDb, 1);
    w.close();
    w.close();

    w.open ("motion");
    w.open ("broadband");
    writeMotion (w, a.motion.broadband, false);
    w.close();
    w.openArray ("bands");
    for (const auto& b : a.motion.bands)
    {
        w.open();
        writeMotion (w, b, true);
        w.close();
    }
    w.closeArray();
    w.open ("transients");
    w.integer ("count", a.motion.transients);
    w.number ("per_second", a.motion.transientsPerSecond, 2);
    w.number ("per_beat", a.motion.transientsPerBeat, 2);
    w.close();
    w.close();

    w.open ("pictures");
    w.string ("spectrogram", a.pictures.spectrogramPng);
    w.string ("spectrum", a.pictures.spectrumPng);
    w.string ("envelopes", a.pictures.envelopesPng);
    w.close();

    w.close();
    return w.text + "\n";
}

SpectrumSummary summarise (const Analysis& a)
{
    SpectrumSummary s;
    s.label = a.source.label;
    s.integratedLufs = a.loudness.integratedLufs;
    s.tiltDbPerOct = a.spectrum.tiltDbPerOct;
    s.levelDb = a.spectrum.levelDb;
    s.p10Db = a.spectrum.p10Db;
    s.p95Db = a.spectrum.p95Db;
    return s;
}

std::optional<SpectrumSummary> readSpectrum (const std::string& jsonPath, std::string& error)
{
    yup::var doc;
    const yup::File file { yup::String (jsonPath) };
    if (! file.existsAsFile() || yup::JSON::parse (file.loadFileAsString(), doc).failed() || doc.getDynamicObject() == nullptr)
    {
        error = "can't read " + jsonPath + " as JSON";
        return std::nullopt;
    }
    if (doc["schema"].toString() != "tubarig-mix-analysis")
    {
        error = jsonPath + " isn't a TubaRig mix analysis";
        return std::nullopt;
    }
    auto numberOf = [] (const yup::var& v) { return v.isVoid() || v.isUndefined() ? nan : static_cast<double> (v); };
    auto numbersOf = [&] (const yup::var& v)
    {
        std::vector<double> out;
        if (const auto* array = v.getArray())
            for (const auto& x : *array)
                out.push_back (numberOf (x));
        return out;
    };
    SpectrumSummary s;
    s.label = doc["source"]["label"].toString().toStdString();
    s.integratedLufs = numberOf (doc["loudness"]["integrated_lufs"]);
    s.tiltDbPerOct = numberOf (doc["spectrum"]["tilt_db_per_oct"]);
    s.levelDb = numbersOf (doc["spectrum"]["level_db"]);
    s.p10Db = numbersOf (doc["spectrum"]["p10_db"]);
    s.p95Db = numbersOf (doc["spectrum"]["p95_db"]);
    if (s.levelDb.size() != 31)
    {
        error = jsonPath + " has no third-octave spectrum";
        return std::nullopt;
    }
    return s;
}

} // namespace tubarig::mix
