// SPDX-License-Identifier: GPL-2.0-or-later
#include "engine/analysis/mix/Compare.h"

#include "engine/analysis/mix/MixJson.h"
#include "engine/analysis/mix/Plot.h"

#include <cmath>
#include <set>

namespace tubarig::mix
{

namespace
{
bool isNumber (const yup::var& v) { return v.isInt() || v.isInt64() || v.isDouble(); }
double num (const yup::var& v) { return isNumber (v) ? static_cast<double> (v) : std::nan (""); }

yup::var obj() { return yup::var (new yup::DynamicObject()); }
void put (yup::var& o, const char* key, const yup::var& v) { o.getDynamicObject()->setProperty (yup::Identifier (key), v); }
yup::var rounded (double v, double step = 0.01)
{
    return std::isfinite (v) ? yup::var (std::round (v / step) * step) : yup::var();
}

/** b − a, or NaN when either is missing. */
double delta (const yup::var& a, const yup::var& b) { return num (b) - num (a); }

/** Weighted RMS of the finite d's. Returns NaN when no weight is left. */
struct WeightedRms
{
    double sum = 0.0, weights = 0.0;
    void add (double d, double w)
    {
        if (std::isfinite (d) && w > 0.0)
        {
            sum += w * d * d;
            weights += w;
        }
    }
    double value() const { return weights > 0.0 ? std::sqrt (sum / weights) : std::nan (""); }
};

const yup::Array<yup::var>* arr (const yup::var& v) { return v.getArray(); }

/** The bands' weights, valid on both sides. */
std::vector<double> weightsOf (const yup::var& a, const yup::var& b, const char* which)
{
    std::vector<double> w;
    const auto* ba = arr (a["bands"][which]);
    const auto* bb = arr (b["bands"][which]);
    if (ba == nullptr || bb == nullptr)
        return w;
    for (int i = 0; i < std::min (ba->size(), bb->size()); ++i)
    {
        const auto& x = (*ba)[i];
        const auto& y = (*bb)[i];
        const bool valid = static_cast<bool> (x["valid"]) && static_cast<bool> (y["valid"]);
        w.push_back (valid ? num (x["weight"]) : 0.0);
    }
    return w;
}

/** Weighted RMS of b − a across two arrays by band. */
double bandRms (const yup::var& av, const yup::var& bv, const std::vector<double>& w)
{
    WeightedRms r;
    const auto* x = arr (av);
    const auto* y = arr (bv);
    if (x == nullptr || y == nullptr)
        return std::nan ("");
    for (std::size_t i = 0; i < w.size() && static_cast<int> (i) < std::min (x->size(), y->size()); ++i)
        r.add (num ((*y)[static_cast<int> (i)]) - num ((*x)[static_cast<int> (i)]), w[i]);
    return r.value();
}

void term (double& into, double value, double factor, const char* name, Comparison& c, const char* whyMissing)
{
    if (std::isfinite (value))
        into = value * factor;
    else
        c.skipped.push_back (std::string (name) + ": " + whyMissing);
}
} // namespace

yup::var readAnalysisJson (const std::string& path, std::string& error)
{
    yup::var doc;
    const yup::File file { yup::String (path) };
    if (! file.existsAsFile())
    {
        error = "no analysis at " + path;
        return {};
    }
    if (yup::JSON::parse (file.loadFileAsString(), doc).failed() || doc.getDynamicObject() == nullptr
        || doc["schema"].toString() != "tubarig-mix-analysis")
    {
        error = path + " isn't a TubaRig mix analysis";
        return {};
    }
    return doc;
}

Comparison compare (const yup::var& a, const yup::var& b)
{
    Comparison c;
    auto& t = c.terms;
    const auto third = weightsOf (a, b, "third_octave");
    const auto octave = weightsOf (a, b, "octave");

    // (1) Spectral shape, (3) band dynamics
    term (t.spectrum, bandRms (a["spectrum"]["rel_db"], b["spectrum"]["rel_db"], third), 1.0, "spectrum", c, "no third-octave spectrum");
    term (t.bandDynamics, bandRms (a["spectrum"]["dynamics_db"], b["spectrum"]["dynamics_db"], third), bandDynamicsFactor,
          "band_dynamics", c, "no band dynamics");

    // (2) Tilt below and above 500 Hz
    const double tiltLow = std::abs (delta (a["spectrum"]["tilt_low_db_per_oct"], b["spectrum"]["tilt_low_db_per_oct"]));
    const double tiltHigh = std::abs (delta (a["spectrum"]["tilt_high_db_per_oct"], b["spectrum"]["tilt_high_db_per_oct"]));
    const double tilt = std::isfinite (tiltLow) || std::isfinite (tiltHigh)
                            ? (std::isfinite (tiltLow) ? tiltLow : 0.0) + (std::isfinite (tiltHigh) ? tiltHigh : 0.0)
                            : std::nan ("");
    term (t.tilt, tilt, tiltFactor, "tilt", c, "no tilt");

    // (4) Loudness range and PLR
    term (t.loudnessRange, std::abs (delta (a["loudness"]["range_lu"], b["loudness"]["range_lu"])), loudnessRangeFactor, "loudness_range", c,
          "no loudness range (too short?)");
    term (t.plr, std::abs (delta (a["loudness"]["plr_db"], b["loudness"]["plr_db"])), plrFactor, "plr", c, "no PLR");

    // (5) Motion: depth at each subdivision, per octave band
    {
        WeightedRms r;
        const auto* ma = arr (a["motion"]["bands"]);
        const auto* mb = arr (b["motion"]["bands"]);
        if (ma != nullptr && mb != nullptr)
            for (std::size_t i = 0; i < octave.size() && static_cast<int> (i) < std::min (ma->size(), mb->size()); ++i)
            {
                const auto& da = (*ma)[static_cast<int> (i)]["depth_at_db"];
                const auto& db = (*mb)[static_cast<int> (i)]["depth_at_db"];
                if (auto* o = da.getDynamicObject())
                    for (const auto& p : o->getProperties())
                        r.add (num (db[p.name]) - num (p.value), octave[i]);
            }
        term (t.motion, r.value(), motionFactor, "motion", c, "no modulation depths (no tempo?)");
    }

    // (6) Tail at 300 ms, when both sides found enough note ends
    {
        const auto& xa = a["texture"]["decay"];
        const auto& xb = b["texture"]["decay"];
        const auto count = [] (const yup::var& v) { const double n = num (v); return std::isfinite (n) ? static_cast<int> (n) : 0; };
        const int na = count (xa["count"]), nb = count (xb["count"]);
        if (na >= minNoteEndsForTail && nb >= minNoteEndsForTail)
            term (t.tail, std::abs (delta (xa["tail_300ms_db"], xb["tail_300ms_db"])), tailFactor, "tail", c, "no tail level");
        else
            c.skipped.push_back ("tail: " + std::to_string (na) + " and " + std::to_string (nb) + " note ends (needs "
                                 + std::to_string (minNoteEndsForTail) + " on each side)");
    }

    // (7) Width per octave
    term (t.width, bandRms (a["stereo"]["bands"]["width"], b["stereo"]["bands"]["width"], octave), widthFactor, "width", c, "no stereo bands");
    const int ca = static_cast<int> (num (a["stereo"]["channels"]));
    const int cb = static_cast<int> (num (b["stereo"]["channels"]));
    if (ca == 1 || cb == 1)
        c.flags.push_back (std::string (ca == 1 ? "a" : "b") + " is mono: its width reads 0 (two speakers playing one signal)");
    else if (num (a["stereo"]["width"]) < 0.01 || num (b["stereo"]["width"]) < 0.01)
        c.flags.push_back (std::string (num (a["stereo"]["width"]) < 0.01 ? "a" : "b") + " is mono in effect (width 0): the width term is all one side");

    c.score = t.total();

    // Details
    auto d = obj();
    {
        auto bands = yup::var (yup::Array<yup::var>());
        const auto* names = arr (a["bands"]["third_octave"]);
        const auto* ra = arr (a["spectrum"]["rel_db"]);
        const auto* rb = arr (b["spectrum"]["rel_db"]);
        const auto* ya = arr (a["spectrum"]["dynamics_db"]);
        const auto* yb = arr (b["spectrum"]["dynamics_db"]);
        if (names != nullptr && ra != nullptr && rb != nullptr)
            for (int i = 0; i < names->size() && i < ra->size() && i < rb->size(); ++i)
            {
                if (static_cast<std::size_t> (i) >= third.size() || third[static_cast<std::size_t> (i)] <= 0.0)
                    continue;
                auto e = obj();
                put (e, "band", (*names)[i]["name"]);
                put (e, "tuba", (*names)[i]["tuba"]);
                put (e, "weight", (*names)[i]["weight"]);
                put (e, "rel_db", rounded (num ((*rb)[i]) - num ((*ra)[i]), 0.1));
                if (ya != nullptr && yb != nullptr && i < ya->size() && i < yb->size())
                    put (e, "dynamics_db", rounded (num ((*yb)[i]) - num ((*ya)[i]), 0.1));
                bands.append (e);
            }
        put (d, "third_octave", bands);
    }
    {
        auto l = obj();
        for (const char* k : { "integrated_lufs", "short_term_max_lufs", "range_lu", "true_peak_dbtp", "crest_db", "plr_db" })
            put (l, k, rounded (delta (a["loudness"][k], b["loudness"][k]), 0.1));
        put (d, "loudness", l);
    }
    {
        auto s = obj();
        for (const char* k : { "tilt_db_per_oct", "tilt_low_db_per_oct", "tilt_high_db_per_oct" })
            put (s, k, rounded (delta (a["spectrum"][k], b["spectrum"][k])));
        put (d, "tilt", s);
    }
    {
        auto w = obj();
        put (w, "width", rounded (delta (a["stereo"]["width"], b["stereo"]["width"])));
        put (w, "correlation", rounded (delta (a["stereo"]["correlation"], b["stereo"]["correlation"])));
        put (w, "sub_mono_loss_db", rounded (delta (a["stereo"]["sub"]["mono_loss_db"], b["stereo"]["sub"]["mono_loss_db"]), 0.1));
        auto per = yup::var (yup::Array<yup::var>());
        if (const auto* wa = arr (a["stereo"]["bands"]["width"]))
            if (const auto* wb = arr (b["stereo"]["bands"]["width"]))
                for (int i = 0; i < std::min (wa->size(), wb->size()); ++i)
                    per.append (rounded (num ((*wb)[i]) - num ((*wa)[i])));
        put (w, "by_octave", per);
        put (d, "stereo", w);
    }
    {
        auto x = obj();
        for (const char* k : { "flatness_db", "sub_octave_db", "upper_harmonics_db" })
            put (x, k, rounded (delta (a["texture"][k], b["texture"][k]), 0.1));
        put (x, "rt60_s", rounded (delta (a["texture"]["decay"]["rt60_s"], b["texture"]["decay"]["rt60_s"])));
        put (x, "tail_300ms_db", rounded (delta (a["texture"]["decay"]["tail_300ms_db"], b["texture"]["decay"]["tail_300ms_db"]), 0.1));
        put (d, "texture", x);
    }
    {
        auto m = obj();
        put (m, "transients_per_beat", rounded (delta (a["motion"]["transients"]["per_beat"], b["motion"]["transients"]["per_beat"])));
        // Broadband depth by subdivision, and per octave band the subdivision that differs most
        auto broad = obj();
        if (auto* o = a["motion"]["broadband"]["depth_at_db"].getDynamicObject())
            for (const auto& p : o->getProperties())
                put (broad, p.name.toString().toRawUTF8(), rounded (num (b["motion"]["broadband"]["depth_at_db"][p.name]) - num (p.value), 0.1));
        put (m, "broadband_depth_db", broad);
        auto most = yup::var (yup::Array<yup::var>());
        const auto* ma = arr (a["motion"]["bands"]);
        const auto* mb = arr (b["motion"]["bands"]);
        if (ma != nullptr && mb != nullptr)
            for (int i = 0; i < std::min (ma->size(), mb->size()); ++i)
            {
                double biggest = 0.0;
                yup::String which;
                if (auto* o = (*ma)[i]["depth_at_db"].getDynamicObject())
                    for (const auto& p : o->getProperties())
                    {
                        const double dd = num ((*mb)[i]["depth_at_db"][p.name]) - num (p.value);
                        if (std::isfinite (dd) && std::abs (dd) > std::abs (biggest))
                        {
                            biggest = dd;
                            which = p.name.toString();
                        }
                    }
                auto e = obj();
                put (e, "centre_hz", (*ma)[i]["centre_hz"]);
                put (e, "note", which);
                put (e, "depth_db", rounded (biggest, 0.1));
                most.append (e);
            }
        put (m, "largest_by_octave", most);
        put (m, "tempo_a", a["tempo"]["bpm"]);
        put (m, "tempo_b", b["tempo"]["bpm"]);
        put (d, "motion", m);
    }
    c.details = d;
    return c;
}

yup::var toVar (const Comparison& c)
{
    auto r = obj();
    put (r, "score", rounded (c.score));
    auto t = obj();
    put (t, "spectrum", rounded (c.terms.spectrum));
    put (t, "tilt", rounded (c.terms.tilt));
    put (t, "band_dynamics", rounded (c.terms.bandDynamics));
    put (t, "loudness_range", rounded (c.terms.loudnessRange));
    put (t, "plr", rounded (c.terms.plr));
    put (t, "motion", rounded (c.terms.motion));
    put (t, "tail", rounded (c.terms.tail));
    put (t, "width", rounded (c.terms.width));
    put (r, "terms", t);
    auto list = [] (const std::vector<std::string>& v)
    {
        auto a = yup::var (yup::Array<yup::var>());
        for (const auto& s : v)
            a.append (yup::String (s));
        return a;
    };
    if (! c.skipped.empty())
        put (r, "skipped", list (c.skipped));
    if (! c.flags.empty())
        put (r, "flags", list (c.flags));
    put (r, "deltas_b_minus_a", c.details);
    return r;
}

bool writeOverlayPng (const std::string& aJson, const std::string& bJson, const std::string& pngPath, std::string& error)
{
    const auto a = readSpectrum (aJson, error);
    if (! a)
        return false;
    const auto b = readSpectrum (bJson, error);
    if (! b)
        return false;
    const auto doc = readAnalysisJson (aJson, error);
    const double rate = num (doc["source"]["sample_rate"]);
    const auto bands = thirdOctaveBands (std::isfinite (rate) && rate > 0.0 ? rate : 48000.0);
    if (! drawSpectrum (*a, bands, &*b).writePng (pngPath))
    {
        error = "couldn't write " + pngPath;
        return false;
    }
    return true;
}

} // namespace tubarig::mix
