// SPDX-License-Identifier: GPL-2.0-or-later
// Mix analysis (PLAN_CAPTURE §4, 12d): spectrum, stereo, texture, motion. Loudness is in
// Loudness.cpp. Two STFT passes: long frames (~0.34 s, 1.5-3 Hz bins) for the spectrum, stereo,
// texture and the spectrogram; short frames (~43 ms every 5 ms) for envelopes, motion,
// transients and the tempo.
#include "engine/analysis/mix/MixAnalysis.h"

#include "engine/analysis/TubaAnalyzer.h"
#include "engine/core/Subdivision.h"

#include <yup_dsp/yup_dsp.h>

#include <algorithm>
#include <cstddef>
#include <numeric>

namespace tubarig::mix
{
namespace
{
constexpr double sineDb = 3.0102999566;  // a sine's peak over its RMS: "dBFS (sine)" adds it
constexpr double tubaLo = 30.0, tubaHi = 2000.0, transientHi = 8000.0;

std::size_t nextPow2 (double v)
{
    std::size_t n = 1;
    while (static_cast<double> (n) < v)
        n <<= 1;
    return n;
}

double median (std::vector<double> v)
{
    if (v.empty())
        return nan;
    std::sort (v.begin(), v.end());
    const auto m = v.size() / 2;
    return v.size() % 2 == 1 ? v[m] : 0.5 * (v[m - 1] + v[m]);
}

double percentile (std::vector<double> v, double p)
{
    if (v.empty())
        return nan;
    std::sort (v.begin(), v.end());
    const double r = p * static_cast<double> (v.size() - 1);
    const auto i = static_cast<std::size_t> (r);
    const double f = r - static_cast<double> (i);
    return i + 1 < v.size() ? v[i] * (1.0 - f) + v[i + 1] * f : v[i];
}

std::vector<float> hann (std::size_t n)
{
    std::vector<float> w (n);
    for (std::size_t i = 0; i < n; ++i)
        w[i] = static_cast<float> (0.5 - 0.5 * std::cos (2.0 * yup::MathConstants<double>::pi * static_cast<double> (i) / static_cast<double> (n)));
    return w;
}

Band makeBand (const char* name, double centre, double halfWidthOct, double nyquist)
{
    Band b;
    b.name = name;
    b.centreHz = centre;
    b.loHz = centre * std::pow (2.0, -halfWidthOct);
    b.hiHz = centre * std::pow (2.0, halfWidthOct);
    auto overlap = [&] (double lo, double hi) { return std::max (0.0, std::log2 (std::min (hi, b.hiHz) / std::max (lo, b.loHz))); };
    const double core = overlap (tubaLo, tubaHi), transient = overlap (tubaHi, transientHi);
    const double outside = 2.0 * halfWidthOct - core - transient;
    if (core >= transient && core >= outside)
        b.tuba = "core", b.weight = 1.0;
    else if (transient >= outside)
        b.tuba = "transient", b.weight = 0.5;
    else
        b.tuba = "outside", b.weight = 0.2;
    // Valid while most of it lies below Nyquist (a 44.1 kHz file still has its 16 kHz octave)
    b.valid = b.loHz < nyquist && b.hiHz <= 1.05 * nyquist;
    return b;
}

/** A band as FFT bins with the fraction of each bin inside it. */
struct BinWeights
{
    std::vector<std::pair<std::size_t, double>> bins;

    BinWeights() = default;
    BinWeights (double lo, double hi, double binHz, std::size_t numBins)
    {
        const auto first = static_cast<std::size_t> (std::max (1.0, std::floor (lo / binHz - 0.5)));
        for (std::size_t k = first; k < numBins && (static_cast<double> (k) - 0.5) * binHz < hi; ++k)
        {
            const double a = (static_cast<double> (k) - 0.5) * binHz, b = (static_cast<double> (k) + 0.5) * binHz;
            const double w = (std::min (b, hi) - std::max (a, lo)) / binHz;
            if (w > 0.0)
                bins.emplace_back (k, std::min (1.0, w));
        }
    }

    double sum (const std::vector<double>& p) const
    {
        double s = 0.0;
        for (const auto& [k, w] : bins)
            s += p[k] * w;
        return s;
    }
};

/** One windowed real FFT of a frame centred anywhere (zero outside the signal). */
class Stft
{
public:
    Stft (std::size_t size, double sampleRate) : n (size), fft (static_cast<int> (size)), window (hann (size)), frame (size), spectrum (2 * size)
    {
        fft.setScaling (yup::FFTProcessor<float>::FFTScaling::none);
        double s2 = 0.0;
        for (const float w : window)
            s2 += static_cast<double> (w) * static_cast<double> (w);
        // One-sided power per bin, so the bins of a band sum to its mean square (Parseval)
        powerScale = 2.0 / (static_cast<double> (n) * s2);
        binHz = sampleRate / static_cast<double> (n);
    }

    /** Spectrum of x[start .. start + n) (indices outside 0..length read 0), as re/im pairs. */
    const float* transform (const float* x, std::size_t length, long start)
    {
        for (std::size_t i = 0; i < n; ++i)
        {
            const long j = start + static_cast<long> (i);
            frame[i] = j >= 0 && static_cast<std::size_t> (j) < length ? x[j] * window[i] : 0.0f;
        }
        fft.performRealFFTForward (frame.data(), spectrum.data());
        return spectrum.data();
    }

    std::size_t n;
    double powerScale = 1.0, binHz = 1.0;

private:
    yup::FFTProcessor<float> fft;
    std::vector<float> window, frame, spectrum;
};

double re (const float* s, std::size_t k) { return static_cast<double> (s[2 * k]); }
double im (const float* s, std::size_t k) { return static_cast<double> (s[2 * k + 1]); }

/** Least-squares slope of dB against log2 frequency between two centres. */
double tilt (const std::vector<Band>& bands, const std::vector<double>& levelDb, double lo, double hi)
{
    double sx = 0.0, sy = 0.0, sxx = 0.0, sxy = 0.0;
    int n = 0;
    for (std::size_t b = 0; b < bands.size(); ++b)
        if (bands[b].valid && bands[b].centreHz >= lo * 0.99 && bands[b].centreHz <= hi * 1.01 && std::isfinite (levelDb[b]) && levelDb[b] > -100.0)
        {
            const double x = std::log2 (bands[b].centreHz), y = levelDb[b];
            sx += x, sy += y, sxx += x * x, sxy += x * y;
            ++n;
        }
    if (n < 3)
        return nan;
    const double d = n * sxx - sx * sx;
    return d > 0.0 ? (n * sxy - sx * sy) / d : nan;
}

//==============================================================================
// Motion

struct ModSpectrum
{
    std::vector<double> amp;  // sinusoid amplitude (dB) at each rate
    double rateStep = 0.0;    // Hz between entries
    double resolution = 0.0;  // Hz: the main lobe's half width
};

/** The modulation spectrum of a level curve (dB, at frameRate): Welch, ~20 s Hann segments,
    each detrended, zero-padded 4x. amp is the amplitude of a sinusoid in the curve. */
ModSpectrum modulationSpectrum (const std::vector<double>& env, double frameRate)
{
    ModSpectrum out;
    const std::size_t count = env.size();
    if (count < 16)
        return out;
    const std::size_t segment = std::min (nextPow2 (frameRate * 16.0), count);
    const std::size_t padded = nextPow2 (static_cast<double> (segment)) * 4;
    const auto window = hann (segment);
    double windowSum = 0.0;
    for (const float w : window)
        windowSum += static_cast<double> (w);

    yup::FFTProcessor<float> fft (static_cast<int> (padded));
    fft.setScaling (yup::FFTProcessor<float>::FFTScaling::none);
    std::vector<float> frame (padded), spectrum (2 * padded);
    std::vector<double> power (padded / 2, 0.0);
    int segments = 0;
    const std::size_t hop = std::max<std::size_t> (1, segment / 2);
    for (std::size_t start = 0; start + segment <= count; start += hop)
    {
        // Remove the segment's line (a crescendo isn't a modulation)
        double sx = 0.0, sy = 0.0, sxx = 0.0, sxy = 0.0;
        for (std::size_t i = 0; i < segment; ++i)
        {
            const double x = static_cast<double> (i), y = env[start + i];
            sx += x, sy += y, sxx += x * x, sxy += x * y;
        }
        const double m = static_cast<double> (segment);
        const double d = m * sxx - sx * sx;
        const double slope = d > 0.0 ? (m * sxy - sx * sy) / d : 0.0;
        const double offset = (sy - slope * sx) / m;
        std::fill (frame.begin(), frame.end(), 0.0f);
        for (std::size_t i = 0; i < segment; ++i)
            frame[i] = static_cast<float> ((env[start + i] - offset - slope * static_cast<double> (i)) * static_cast<double> (window[i]));
        fft.performRealFFTForward (frame.data(), spectrum.data());
        for (std::size_t k = 0; k < padded / 2; ++k)
            power[k] += re (spectrum.data(), k) * re (spectrum.data(), k) + im (spectrum.data(), k) * im (spectrum.data(), k);
        ++segments;
        if (start + segment == count)
            break;
    }
    out.amp.resize (padded / 2);
    for (std::size_t k = 0; k < padded / 2; ++k)
        out.amp[k] = 2.0 * std::sqrt (power[k] / std::max (1, segments)) / windowSum;
    out.rateStep = frameRate / static_cast<double> (padded);
    out.resolution = 2.0 * frameRate / static_cast<double> (segment);
    return out;
}

struct GridEntry
{
    const char* name;
    int index;  // into the Subdivision table
};

/** The subdivisions depthAtDb reports (Subdivision.h names). */
constexpr GridEntry depthGrid[] = { { "1 bar", 2 }, { "1/2", 3 }, { "1/4", 4 }, { "1/8", 5 }, { "1/16", 6 },
                                    { "1/4.", 9 }, { "1/8.", 10 }, { "1/4T", 13 }, { "1/8T", 14 }, { "1/16T", 15 } };

std::vector<std::string> subdivisionNames()
{
    std::vector<std::string> names;
    std::string all = subdivisionChoices;
    std::size_t start = 0;
    for (std::size_t i = 0; i <= all.size(); ++i)
        if (i == all.size() || all[i] == '|')
        {
            names.push_back (all.substr (start, i - start));
            start = i + 1;
        }
    return names;
}

constexpr double minModHz = 0.2, maxModHz = 20.0;

MotionBand describeMotion (const std::vector<double>& env, double frameRate, const Tempo& tempo, double centreHz)
{
    MotionBand out;
    out.centreHz = centreHz;
    const auto spec = modulationSpectrum (env, frameRate);
    if (spec.amp.empty())
        return out;
    const double top = std::min (maxModHz, 0.45 * frameRate);
    auto ampAt = [&] (std::size_t k) { return k < spec.amp.size() ? spec.amp[k] : 0.0; };
    const auto lo = static_cast<std::size_t> (std::ceil (minModHz / spec.rateStep));
    const auto hi = std::min (spec.amp.size() - 1, static_cast<std::size_t> (top / spec.rateStep));

    // Peaks: local maxima above twice the median and within 20 dB of the strongest, 0.5 dB p-p
    // at least, one per main lobe
    std::vector<double> range;
    double strongest = 0.0;
    for (std::size_t k = lo; k <= hi; ++k)
    {
        range.push_back (spec.amp[k]);
        strongest = std::max (strongest, spec.amp[k]);
    }
    const double floorAmp = std::max ({ 2.0 * median (range), 0.1 * strongest, 0.25 });
    std::vector<std::pair<double, double>> candidates;  // amp, hz
    for (std::size_t k = std::max<std::size_t> (lo, 1); k <= hi; ++k)
        if (spec.amp[k] >= floorAmp && spec.amp[k] > ampAt (k - 1) && spec.amp[k] >= ampAt (k + 1))
        {
            const double a = ampAt (k - 1), b = spec.amp[k], c = ampAt (k + 1);
            const double den = a - 2.0 * b + c;
            const double shift = den < 0.0 ? 0.5 * (a - c) / den : 0.0;
            candidates.emplace_back (b - 0.25 * (a - c) * shift, (static_cast<double> (k) + shift) * spec.rateStep);
        }
    std::sort (candidates.begin(), candidates.end(), [] (const auto& x, const auto& y) { return x.first > y.first; });

    const bool hasTempo = std::isfinite (tempo.bpm) && tempo.bpm > 0.0;
    const double beatHz = hasTempo ? tempo.bpm / 60.0 : 0.0;
    static const auto names = subdivisionNames();
    for (const auto& [amp, hz] : candidates)
    {
        if (out.peaks.size() >= 3)
            break;
        if (std::any_of (out.peaks.begin(), out.peaks.end(), [&] (const ModPeak& p) { return std::abs (p.hz - hz) < spec.resolution; }))
            continue;
        ModPeak p;
        p.hz = hz;
        p.depthDb = 2.0 * amp;
        if (hasTempo)
        {
            p.beats = beatHz / hz;
            double best = 1.0e9;
            for (int i = 0; i < numSubdivisions; ++i)
            {
                const double beats = subdivisionBeats (i, tempo.beatsPerBar);
                const double error = std::abs (std::log (p.beats / beats));
                if (error < best)
                {
                    best = error;
                    p.errorPercent = (beats / p.beats - 1.0) * 100.0;  // the rate against the subdivision's
                    p.note = names[static_cast<std::size_t> (i)];
                }
            }
            if (std::abs (p.errorPercent) > 4.0)
                p.note.clear();
        }
        out.peaks.push_back (p);
    }

    if (hasTempo)
        for (const auto& entry : depthGrid)
        {
            const double rate = beatHz / subdivisionBeats (entry.index, tempo.beatsPerBar);
            if (rate < 0.15 || rate > top)
                continue;
            const auto a = static_cast<std::size_t> (std::floor (rate * 0.97 / spec.rateStep));
            const auto b = std::min (spec.amp.size() - 1, static_cast<std::size_t> (std::ceil (rate * 1.03 / spec.rateStep)));
            double amp = 0.0;
            for (std::size_t k = a; k <= b; ++k)
                amp = std::max (amp, spec.amp[k]);
            out.depthAtDb[entry.name] = 2.0 * amp;
        }
    return out;
}

/** A level curve with silence floored 60 dB under its 95th percentile. */
std::vector<double> flooredDb (const std::vector<double>& power)
{
    std::vector<double> db (power.size());
    std::vector<double> finite;
    for (std::size_t i = 0; i < power.size(); ++i)
    {
        db[i] = power[i] > 1.0e-20 ? 10.0 * std::log10 (power[i]) : -200.0;
        if (db[i] > -199.0)
            finite.push_back (db[i]);
    }
    const double floorDb = finite.empty() ? -200.0 : std::max (-140.0, percentile (finite, 0.95) - 60.0);
    for (auto& v : db)
        v = std::max (v, floorDb);
    return db;
}

//==============================================================================
// Decay

struct DecayFit
{
    double rt60 = nan, tail300 = nan;
};

/** From a start level at index s of a dB curve, fit the fall from -5 to -25 dB (or -15). */
DecayFit fitDecay (const std::vector<double>& env, std::size_t s, std::size_t limit, double frameRate)
{
    DecayFit fit;
    const double l0 = env[s];
    const auto tail = s + static_cast<std::size_t> (std::lround (0.3 * frameRate));
    if (tail < limit)
        fit.tail300 = env[tail] - l0;

    std::size_t a = 0, b5 = 0, b25 = 0, b15 = 0;
    double minSoFar = l0;
    for (std::size_t j = s; j < limit; ++j)
    {
        if (env[j] > minSoFar + 3.0)
            break;  // it rose again: something new started
        minSoFar = std::min (minSoFar, env[j]);
        if (a == 0 && env[j] <= l0 - 5.0)
            a = j;
        if (b15 == 0 && env[j] <= l0 - 15.0)
            b15 = j;
        if (env[j] <= l0 - 25.0)
        {
            b25 = j;
            break;
        }
    }
    b5 = b25 != 0 ? b25 : b15;
    if (a == 0 || b5 <= a + 2)
        return fit;
    double sx = 0.0, sy = 0.0, sxx = 0.0, sxy = 0.0;
    for (std::size_t j = a; j <= b5; ++j)
    {
        const double x = static_cast<double> (j) / frameRate, y = env[j];
        sx += x, sy += y, sxx += x * x, sxy += x * y;
    }
    const double m = static_cast<double> (b5 - a + 1);
    const double d = m * sxx - sx * sx;
    const double slope = d > 0.0 ? (m * sxy - sx * sy) / d : 0.0;
    if (slope < -1.0)
        fit.rt60 = -60.0 / slope;
    return fit;
}

} // namespace

//==============================================================================
std::vector<Band> thirdOctaveBands (double sampleRate)
{
    static const char* names[] = { "20", "25", "31.5", "40", "50", "63", "80", "100", "125", "160", "200", "250", "315", "400", "500", "630",
                                   "800", "1k", "1.25k", "1.6k", "2k", "2.5k", "3.15k", "4k", "5k", "6.3k", "8k", "10k", "12.5k", "16k", "20k" };
    std::vector<Band> bands;
    for (int k = -17; k <= 13; ++k)
        bands.push_back (makeBand (names[k + 17], 1000.0 * std::pow (2.0, k / 3.0), 1.0 / 6.0, sampleRate / 2.0));
    return bands;
}

std::vector<Band> octaveBands (double sampleRate)
{
    static const char* names[] = { "31.5", "63", "125", "250", "500", "1k", "2k", "4k", "8k", "16k" };
    std::vector<Band> bands;
    for (int k = -5; k <= 4; ++k)
        bands.push_back (makeBand (names[k + 5], 1000.0 * std::pow (2.0, static_cast<double> (k)), 0.5, sampleRate / 2.0));
    return bands;
}

double detectTempo (const std::vector<double>& novelty, double frameRate, double& confidence)
{
    confidence = nan;
    const std::size_t count = novelty.size();
    const auto maxLag = static_cast<std::size_t> (frameRate * 60.0 / 70.0 * 8.0) + 2;
    if (count < static_cast<std::size_t> (frameRate * 4.0))
        return nan;

    // Remove the local mean (1 s), keep what rises above it
    std::vector<double> x (count);
    {
        const auto half = static_cast<std::size_t> (frameRate * 0.5);
        std::vector<double> prefix (count + 1, 0.0);
        for (std::size_t i = 0; i < count; ++i)
            prefix[i + 1] = prefix[i] + novelty[i];
        for (std::size_t i = 0; i < count; ++i)
        {
            const auto a = i > half ? i - half : 0, b = std::min (count, i + half + 1);
            x[i] = std::max (0.0, novelty[i] - (prefix[b] - prefix[a]) / static_cast<double> (b - a));
        }
    }
    const auto lags = std::min (maxLag, count / 2);
    std::vector<double> r (lags + 1, 0.0);
    for (std::size_t l = 0; l <= lags; ++l)
    {
        double s = 0.0;
        for (std::size_t i = 0; i + l < count; ++i)
            s += x[i] * x[i + l];
        r[l] = s / static_cast<double> (count - l);
    }
    if (r[0] <= 0.0)
        return nan;
    for (auto& v : r)
        v /= r[0];
    auto at = [&] (double lag)
    {
        if (lag < 0.0 || lag >= static_cast<double> (lags))
            return 0.0;
        const auto i = static_cast<std::size_t> (lag);
        const double f = lag - static_cast<double> (i);
        return r[i] * (1.0 - f) + r[i + 1] * f;
    };

    // The beat lag with its double, weighed toward 120 BPM (half an octave either way)
    double best = -1.0, bestBpm = nan;
    for (double bpm = 70.0; bpm <= 180.0; bpm += 0.1)
    {
        const double lag = frameRate * 60.0 / bpm;
        const double prior = std::exp (-0.5 * std::pow (std::log2 (bpm / 120.0) / 0.5, 2.0));
        const double score = (at (lag) + 0.5 * at (2.0 * lag)) * (0.75 + 0.25 * prior);
        if (score > best)
        {
            best = score;
            bestBpm = bpm;
        }
    }
    if (! std::isfinite (bestBpm))
        return nan;
    confidence = std::clamp (at (frameRate * 60.0 / bestBpm), 0.0, 1.0);

    // Refine on the largest multiple of the lag that fits (finer than one frame)
    double multiple = 1.0;
    while (frameRate * 60.0 / bestBpm * multiple * 2.0 < static_cast<double> (lags) - 2.0 && multiple < 8.0)
        multiple *= 2.0;
    const double guess = frameRate * 60.0 / bestBpm * multiple;
    auto peak = static_cast<std::size_t> (std::lround (guess));
    const auto span = static_cast<std::size_t> (std::max (2.0, guess * 0.01));
    for (std::size_t l = peak > span ? peak - span : 1; l <= std::min (lags - 1, peak + span); ++l)
        if (r[l] > r[peak])
            peak = l;
    if (peak >= 1 && peak + 1 <= lags)
    {
        const double a = r[peak - 1], b = r[peak], c = r[peak + 1];
        const double den = a - 2.0 * b + c;
        const double shift = den < 0.0 ? std::clamp (0.5 * (a - c) / den, -0.5, 0.5) : 0.0;
        bestBpm = frameRate * 60.0 * multiple / (static_cast<double> (peak) + shift);
    }
    return bestBpm;
}

//==============================================================================
Analysis analyse (const Input& input)
{
    Analysis out;
    const double sr = input.sampleRate;
    out.source = input.source;
    out.source.sampleRate = sr;
    out.thirdOctaves = thirdOctaveBands (sr);
    out.octaves = octaveBands (sr);
    out.tempo.beatsPerBar = input.beatsPerBar;

    if (input.channels.empty() || input.channels.front().empty() || sr <= 0.0)
        return out;

    const bool mono = input.channels.size() < 2;
    const auto& left = input.channels[0];
    const auto& right = mono ? input.channels[0] : input.channels[1];
    const std::size_t length = std::min (left.size(), right.size());
    out.source.channels = mono ? 1 : 2;
    out.source.seconds = static_cast<double> (length) / sr;
    out.stereo.channels = out.source.channels;
    const double nyquist = sr / 2.0;
    const double topHz = std::min (20000.0 * std::pow (2.0, 1.0 / 6.0), nyquist);

    // ==== Loudness
    {
        // A mono source as two speakers play it (BS.1770 sums the channels: +3 dB over one)
        out.loudness = measureLoudness ({ left.data(), right.data() }, length, sr);
    }

    // ==== Short frames: envelopes, flux, pitch (every hop = ~5 ms)
    const auto hop = static_cast<std::size_t> (std::max (1L, std::lround (sr / 200.0)));
    const double frameRate = sr / static_cast<double> (hop);
    const std::size_t shortCount = (length + hop - 1) / hop;
    std::vector<std::vector<double>> bandPower (out.octaves.size(), std::vector<double> (shortCount, 0.0));
    std::vector<double> broadPower (shortCount, 0.0), flux (shortCount, 0.0);
    {
        Stft stft (nextPow2 (sr * 0.04), sr);
        const std::size_t bins = stft.n / 2;
        std::vector<BinWeights> octaveBins;
        for (const auto& b : out.octaves)
            octaveBins.emplace_back (b.loHz, std::min (b.hiHz, nyquist), stft.binHz, bins);
        const BinWeights broadBins (tubaLo, std::min (16000.0, nyquist), stft.binHz, bins);
        const auto fluxLo = static_cast<std::size_t> (std::ceil (tubaLo / stft.binHz));
        const auto fluxHi = std::min (bins - 1, static_cast<std::size_t> (transientHi / stft.binHz));
        std::vector<double> p (bins, 0.0);
        std::vector<std::vector<double>> history (2, std::vector<double> (bins, -200.0));
        std::vector<double> db (bins);
        for (std::size_t t = 0; t < shortCount; ++t)
        {
            const long start = static_cast<long> (t * hop) - static_cast<long> (stft.n / 2);
            std::fill (p.begin(), p.end(), 0.0);
            for (int c = 0; c < (mono ? 1 : 2); ++c)
            {
                const auto* s = stft.transform (c == 0 ? left.data() : right.data(), length, start);
                for (std::size_t k = 1; k < bins; ++k)
                    p[k] += (re (s, k) * re (s, k) + im (s, k) * im (s, k)) * stft.powerScale / (mono ? 1.0 : 2.0);
            }
            for (std::size_t b = 0; b < out.octaves.size(); ++b)
                bandPower[b][t] = octaveBins[b].sum (p);
            broadPower[t] = broadBins.sum (p);

            // Spectral flux: mean rise in dB against two frames back, bins within 60 dB of the top
            double maxDb = -200.0;
            for (std::size_t k = fluxLo; k <= fluxHi; ++k)
            {
                db[k] = p[k] > 1.0e-20 ? 10.0 * std::log10 (p[k]) : -200.0;
                maxDb = std::max (maxDb, db[k]);
            }
            double rise = 0.0;
            for (std::size_t k = fluxLo; k <= fluxHi; ++k)
                if (db[k] > maxDb - 60.0)
                    rise += std::max (0.0, db[k] - std::max (history[0][k], maxDb - 60.0));
            flux[t] = rise / static_cast<double> (fluxHi - fluxLo + 1);
            history[0].swap (history[1]);
            history[1] = db;
        }
    }

    // Pitch and notes, from the dry signal when there is one
    std::vector<float> pitchHz (shortCount, 0.0f), confidence (shortCount, 0.0f);
    std::vector<char> playing (shortCount, 0);
    std::vector<double> dryDb (shortCount, -200.0);  // the note signal's level per hop
    const bool hasDry = ! input.dry.empty();
    out.source.pitchSource = hasDry ? input.drySource : "mix";
    {
        std::vector<float> monoMix;
        if (! hasDry)
        {
            monoMix.resize (length);
            for (std::size_t i = 0; i < length; ++i)
                monoMix[i] = 0.5f * (left[i] + right[i]);
        }
        const auto& src = hasDry ? input.dry : monoMix;
        TubaAnalyzer analyzer;
        analyzer.prepare (sr);
        for (std::size_t t = 0; t < shortCount; ++t)
        {
            const auto a = t * hop;
            const auto n = std::min (hop, src.size() > a ? src.size() - a : 0);
            if (n > 0)
            {
                analyzer.process (src.data() + a, static_cast<int> (n));
                double e = 0.0;
                for (std::size_t i = 0; i < n; ++i)
                    e += static_cast<double> (src[a + i]) * static_cast<double> (src[a + i]);
                dryDb[t] = e > 0.0 ? 10.0 * std::log10 (e / static_cast<double> (n)) : -200.0;
            }
            else
                analyzer.process (nullptr, static_cast<int> (hop));
            const auto& ctx = analyzer.getContext();
            pitchHz[t] = ctx.pitchHz;
            confidence[t] = ctx.confidence;
            playing[t] = ctx.isPlaying ? 1 : 0;
        }
    }

    // ==== Tempo
    if (input.bpm > 0.0)
    {
        out.tempo.bpm = input.bpm;
        out.tempo.source = input.bpmSource;
    }
    else
    {
        double conf = nan;
        out.tempo.bpm = detectTempo (flux, frameRate, conf);
        out.tempo.confidence = conf;
        out.tempo.source = std::isfinite (out.tempo.bpm) ? "detected" : "none";
    }

    // ==== Long frames: spectrum, stereo, texture, spectrogram
    {
        Stft stft (nextPow2 (sr * 0.3), sr);
        const std::size_t bins = stft.n / 2;
        const std::size_t hopL = stft.n / 4;
        const std::size_t frames = length <= stft.n ? 1 : (length - stft.n) / hopL + 1;
        out.pictures.frameSeconds = static_cast<double> (hopL) / sr;
        out.pictures.firstFrameSeconds = static_cast<double> (stft.n / 2) / sr;

        std::vector<BinWeights> thirdBins, octaveBins;
        for (const auto& b : out.thirdOctaves)
            thirdBins.emplace_back (b.loHz, std::min (b.hiHz, nyquist), stft.binHz, bins);
        for (const auto& b : out.octaves)
            octaveBins.emplace_back (b.loHz, std::min (b.hiHz, nyquist), stft.binHz, bins);
        const BinWeights allBins (20.0 * std::pow (2.0, -1.0 / 6.0), topHz, stft.binHz, bins);
        const BinWeights subBins (20.0, out.stereo.subCutoffHz, stft.binHz, bins);
        const auto texLo = static_cast<std::size_t> (std::ceil (tubaLo / stft.binHz));
        const auto texHi = std::min (bins - 2, static_cast<std::size_t> (transientHi / stft.binHz));
        const double texOctaves = std::log2 (static_cast<double> (texHi) / static_cast<double> (texLo));

        // Spectrogram rows: log-spaced 20 Hz .. top
        constexpr int rows = 256;
        out.pictures.rowLoHz = 20.0;
        out.pictures.rowHiHz = std::min (20000.0, nyquist);
        std::vector<std::pair<double, double>> rowSpan (rows);
        for (int r = 0; r < rows; ++r)
        {
            const double ratio = out.pictures.rowHiHz / out.pictures.rowLoHz;
            rowSpan[static_cast<std::size_t> (r)] = { out.pictures.rowLoHz * std::pow (ratio, r / static_cast<double> (rows)),
                                                      out.pictures.rowLoHz * std::pow (ratio, (r + 1) / static_cast<double> (rows)) };
        }

        std::vector<double> thirdSum (out.thirdOctaves.size(), 0.0);
        std::vector<std::vector<double>> thirdFrames (out.thirdOctaves.size(), std::vector<double> (frames, 0.0));
        std::vector<double> frameTotal (frames, 0.0), frameFlatness (frames, nan), framePeaks (frames, 0.0);
        struct Cross
        {
            double ll = 0.0, rr = 0.0, lr = 0.0;
            void add (double a, double b, double c) { ll += a, rr += b, lr += c; }
        };
        std::vector<Cross> octaveCross (out.octaves.size());
        Cross allCross, subCross;
        // Pitch-led sums, per frame (kept only for active frames below)
        std::vector<double> frameF0 (frames, 0.0), frameSub (frames, 0.0), frameFund (frames, 0.0), frameLow (frames, 0.0), frameUpper (frames, 0.0);

        std::vector<double> pl (bins, 0.0), pr (bins, 0.0), lr (bins, 0.0), pm (bins, 0.0), logPrefix (bins + 1, 0.0);
        for (std::size_t f = 0; f < frames; ++f)
        {
            const long start = static_cast<long> (f * hopL);
            const auto* sl = stft.transform (left.data(), length, start);
            for (std::size_t k = 1; k < bins; ++k)
                pl[k] = (re (sl, k) * re (sl, k) + im (sl, k) * im (sl, k)) * stft.powerScale;
            if (mono)
            {
                pr = pl;
                lr = pl;
            }
            else
            {
                std::vector<double> lre (bins), lim (bins);
                for (std::size_t k = 1; k < bins; ++k)
                    lre[k] = re (sl, k), lim[k] = im (sl, k);
                const auto* sr2 = stft.transform (right.data(), length, start);
                for (std::size_t k = 1; k < bins; ++k)
                {
                    pr[k] = (re (sr2, k) * re (sr2, k) + im (sr2, k) * im (sr2, k)) * stft.powerScale;
                    lr[k] = (lre[k] * re (sr2, k) + lim[k] * im (sr2, k)) * stft.powerScale;
                }
            }
            for (std::size_t k = 1; k < bins; ++k)
                pm[k] = 0.5 * (pl[k] + pr[k]);

            for (std::size_t b = 0; b < thirdBins.size(); ++b)
            {
                const double v = thirdBins[b].sum (pm);
                thirdFrames[b][f] = v;
                thirdSum[b] += v;
            }
            frameTotal[f] = allBins.sum (pm);
            for (std::size_t b = 0; b < octaveBins.size(); ++b)
                octaveCross[b].add (octaveBins[b].sum (pl), octaveBins[b].sum (pr), octaveBins[b].sum (lr));
            allCross.add (allBins.sum (pl), allBins.sum (pr), allBins.sum (lr));
            subCross.add (subBins.sum (pl), subBins.sum (pr), subBins.sum (lr));

            // Spectrogram column
            {
                std::vector<float> column (rows);
                for (std::size_t r = 0; r < rows; ++r)
                {
                    const auto [lo, hi] = rowSpan[r];
                    const double a = lo / stft.binHz, b = hi / stft.binHz;
                    double v = 0.0;
                    if (std::floor (b) - std::ceil (a) >= 1.0)
                    {
                        // Several bins: their mean power
                        int n = 0;
                        for (auto k = static_cast<std::size_t> (std::ceil (a)); k <= static_cast<std::size_t> (std::floor (b)) && k < bins; ++k, ++n)
                            v += pm[k];
                        v /= std::max (1, n);
                    }
                    else
                    {
                        const double c = 0.5 * (a + b);
                        const auto k = std::min (bins - 2, static_cast<std::size_t> (c));
                        const double t = c - static_cast<double> (k);
                        v = pm[k] * (1.0 - t) + pm[k + 1] * t;
                    }
                    // A sine's power spreads over a Hann main lobe of ~1.5 bins: a bin reads it ~1.76 dB low
                    column[r] = static_cast<float> (v > 1.0e-20 ? 10.0 * std::log10 (v) + sineDb : -200.0);
                }
                out.pictures.spectrogram.push_back (std::move (column));
            }

            // Flatness and peaks, 30 Hz..8 kHz
            {
                double logSum = 0.0, linSum = 0.0, maxP = 0.0;
                for (std::size_t k = texLo; k <= texHi; ++k)
                {
                    logSum += std::log (pm[k] + 1.0e-30);
                    linSum += pm[k];
                    maxP = std::max (maxP, pm[k]);
                }
                const double n = static_cast<double> (texHi - texLo + 1);
                if (linSum > 0.0)
                    frameFlatness[f] = std::exp (logSum / n) / (linSum / n);
                for (std::size_t k = 1; k < bins; ++k)
                    logPrefix[k + 1] = logPrefix[k] + 10.0 * std::log10 (pm[k] + 1.0e-30);
                int peaks = 0;
                for (std::size_t k = texLo; k <= texHi; ++k)
                {
                    if (! (pm[k] > pm[k - 1] && pm[k] >= pm[k + 1]) || pm[k] < maxP * 1.0e-6)
                        continue;
                    // Against the mean dB of its third-octave (at least 8 bins either side)
                    const auto span = std::max<std::size_t> (8, static_cast<std::size_t> (static_cast<double> (k) * 0.12));
                    const auto a = std::max<std::size_t> (1, k > span ? k - span : 1), b = std::min (bins - 1, k + span);
                    const double localDb = (logPrefix[b + 1] - logPrefix[a]) / static_cast<double> (b + 1 - a);
                    if (10.0 * std::log10 (pm[k]) >= localDb + 10.0)
                        ++peaks;
                }
                framePeaks[f] = texOctaves > 0.0 ? peaks / texOctaves : 0.0;
            }

            // Pitch: a steady tracked note over the frame's middle half
            {
                const double centre = (static_cast<double> (start) + static_cast<double> (stft.n) / 2.0) / sr * frameRate;
                const double quarter = static_cast<double> (stft.n) / 4.0 / sr * frameRate;
                const auto c = static_cast<std::size_t> (std::lround (centre));
                bool steady = c < shortCount && playing[c] != 0 && confidence[c] >= 0.5f && pitchHz[c] > 20.0f;
                const double f0 = steady ? static_cast<double> (pitchHz[c]) : 0.0;
                for (auto t = static_cast<std::size_t> (std::max (0.0, centre - quarter)); steady && t <= static_cast<std::size_t> (centre + quarter) && t < shortCount; ++t)
                    steady = playing[t] != 0 && confidence[t] >= 0.5f && std::abs (static_cast<double> (pitchHz[t]) / f0 - 1.0) < 0.03;
                if (steady)
                {
                    auto around = [&] (double hz)
                    {
                        const double w = std::max (0.03 * hz, 1.5 * stft.binHz);
                        return BinWeights (hz - w, hz + w, stft.binHz, bins).sum (pm);
                    };
                    frameF0[f] = f0;
                    frameSub[f] = around (f0 / 2.0);
                    frameFund[f] = around (f0);
                    for (int h = 1; h <= 16; ++h)
                    {
                        const double hz = f0 * h;
                        if (hz > std::min (16000.0, 0.9 * nyquist))
                            break;
                        (h <= 3 ? frameLow[f] : frameUpper[f]) += around (hz);
                    }
                }
            }
        }

        // Long-term spectrum and its shape
        const auto count = static_cast<double> (frames);
        double validTotal = 0.0;
        for (std::size_t b = 0; b < thirdSum.size(); ++b)
            if (out.thirdOctaves[b].valid)
                validTotal += thirdSum[b] / count;
        for (std::size_t b = 0; b < thirdSum.size(); ++b)
        {
            const double p = thirdSum[b] / count;
            const bool ok = out.thirdOctaves[b].valid && p > 1.0e-20;
            out.spectrum.levelDb.push_back (ok ? 10.0 * std::log10 (p) + sineDb : nan);
            out.spectrum.relDb.push_back (ok && validTotal > 0.0 ? 10.0 * std::log10 (p / validTotal) : nan);
        }

        // Active frames: within 20 dB of the average level and above -70 dBFS
        double totalMean = 0.0;
        for (const double t : frameTotal)
            totalMean += t;
        totalMean /= count;
        const double gate = std::max (totalMean * 0.01, 1.0e-7);
        std::vector<std::size_t> active;
        for (std::size_t f = 0; f < frames; ++f)
            if (frameTotal[f] >= gate)
                active.push_back (f);

        for (std::size_t b = 0; b < thirdFrames.size(); ++b)
        {
            std::vector<double> levels;
            if (out.thirdOctaves[b].valid)
                for (const auto f : active)
                    levels.push_back (thirdFrames[b][f] > 1.0e-14 ? 10.0 * std::log10 (thirdFrames[b][f]) + sineDb : -140.0 + sineDb);
            const double p10 = levels.empty() ? nan : percentile (levels, 0.10);
            const double p95 = levels.empty() ? nan : percentile (levels, 0.95);
            out.spectrum.p10Db.push_back (p10);
            out.spectrum.p95Db.push_back (p95);
            out.spectrum.dynamicsDb.push_back (p95 - p10);
        }
        out.spectrum.tiltDbPerOct = tilt (out.thirdOctaves, out.spectrum.levelDb, 31.5, 16000.0);
        out.spectrum.tiltLowDbPerOct = tilt (out.thirdOctaves, out.spectrum.levelDb, 31.5, 500.0);
        out.spectrum.tiltHighDbPerOct = tilt (out.thirdOctaves, out.spectrum.levelDb, 500.0, 16000.0);

        // Stereo
        auto stereoOf = [&] (const Cross& c)
        {
            StereoBand s;
            if (c.ll + c.rr <= 1.0e-20)
                return s;
            const double mid = 0.25 * (c.ll + c.rr + 2.0 * c.lr), side = 0.25 * (c.ll + c.rr - 2.0 * c.lr);
            s.width = std::clamp (side / std::max (1.0e-30, mid + side), 0.0, 1.0);
            s.correlation = c.ll > 0.0 && c.rr > 0.0 ? std::clamp (c.lr / std::sqrt (c.ll * c.rr), -1.0, 1.0) : nan;
            return s;
        };
        out.stereo.overall = stereoOf (allCross);
        {
            const double mid = 0.25 * (allCross.ll + allCross.rr + 2.0 * allCross.lr), side = 0.25 * (allCross.ll + allCross.rr - 2.0 * allCross.lr);
            out.stereo.sideToMidDb = mid > 1.0e-20 && side > 1.0e-20 * mid ? 10.0 * std::log10 (side / mid) : nan;
        }
        for (std::size_t b = 0; b < octaveCross.size(); ++b)
            out.stereo.bands.push_back (out.octaves[b].valid ? stereoOf (octaveCross[b]) : StereoBand {});
        out.stereo.sub = stereoOf (subCross);
        if (subCross.ll + subCross.rr > 1.0e-20)
        {
            const double monoPower = 0.25 * (subCross.ll + subCross.rr + 2.0 * subCross.lr);
            const double average = 0.5 * (subCross.ll + subCross.rr);
            out.stereo.subMonoLossDb = monoPower > 1.0e-30 ? 10.0 * std::log10 (monoPower / average) : -120.0;
        }

        // Texture over active frames
        {
            double flat = 0.0, peaks = 0.0;
            int n = 0;
            for (const auto f : active)
                if (std::isfinite (frameFlatness[f]))
                {
                    flat += frameFlatness[f];
                    peaks += framePeaks[f];
                    ++n;
                }
            if (n > 0)
            {
                out.texture.flatness = flat / n;
                out.texture.flatnessDb = 10.0 * std::log10 (std::max (1.0e-12, out.texture.flatness));
                out.texture.peaksPerOctave = peaks / n;
            }
            double sub = 0.0, fund = 0.0, low = 0.0, upper = 0.0;
            std::vector<double> f0s;
            for (const auto f : active)
                if (frameF0[f] > 0.0)
                {
                    sub += frameSub[f], fund += frameFund[f], low += frameLow[f], upper += frameUpper[f];
                    f0s.push_back (frameF0[f]);
                }
            out.texture.pitchedSeconds = static_cast<double> (f0s.size()) * out.pictures.frameSeconds;
            if (! f0s.empty())
            {
                out.texture.medianF0Hz = median (f0s);
                out.texture.subOctaveDb = fund > 0.0 && sub > 0.0 ? 10.0 * std::log10 (sub / fund) : nan;
                out.texture.upperHarmonicsDb = low > 0.0 && upper > 0.0 ? 10.0 * std::log10 (upper / low) : nan;
            }
        }
    }

    // ==== Envelopes, motion and transients
    const auto broadDb = flooredDb (broadPower);
    for (std::size_t b = 0; b < out.octaves.size(); ++b)
    {
        const auto db = flooredDb (bandPower[b]);
        std::vector<float> env (db.size());
        for (std::size_t i = 0; i < db.size(); ++i)
            env[i] = static_cast<float> (db[i] + sineDb);
        out.pictures.bandEnvelopes.push_back (std::move (env));
        out.motion.bands.push_back (out.octaves[b].valid ? describeMotion (db, frameRate, out.tempo, out.octaves[b].centreHz) : MotionBand { out.octaves[b].centreHz, {}, {} });
    }
    out.pictures.envelopeStep = 1.0 / frameRate;
    out.motion.broadband = describeMotion (broadDb, frameRate, out.tempo, 0.0);

    // Transients: flux peaks over its local mean, 50 ms apart, not in silence
    {
        std::vector<double> loud;
        for (const double v : broadDb)
            loud.push_back (v);
        const double quiet = percentile (loud, 0.95) - 40.0;
        const auto half = static_cast<std::size_t> (frameRate * 0.15);
        const auto near = static_cast<std::size_t> (frameRate * 0.04);
        const auto spacing = static_cast<std::size_t> (frameRate * 0.05);
        std::vector<double> prefix (shortCount + 1, 0.0);
        for (std::size_t i = 0; i < shortCount; ++i)
            prefix[i + 1] = prefix[i] + flux[i];
        std::size_t last = 0;
        bool any = false;
        for (std::size_t t = 0; t < shortCount; ++t)
        {
            const auto a = t > half ? t - half : 0, b = std::min (shortCount, t + half + 1);
            const double mean = (prefix[b] - prefix[a]) / static_cast<double> (b - a);
            if (flux[t] < 1.5 * mean + 1.0 || broadDb[std::min (shortCount - 1, t + near)] < quiet)
                continue;
            bool isMax = true;
            for (std::size_t j = t > near ? t - near : 0; j <= std::min (shortCount - 1, t + near) && isMax; ++j)
                isMax = flux[j] < flux[t] || (flux[j] == flux[t] && j >= t);
            if (! isMax || (any && t - last < spacing))
                continue;
            out.motion.transientTimes.push_back (static_cast<double> (t) / frameRate);
            last = t;
            any = true;
        }
        out.motion.transients = static_cast<int> (out.motion.transientTimes.size());
        if (out.source.seconds > 0.0)
            out.motion.transientsPerSecond = out.motion.transients / out.source.seconds;
        if (std::isfinite (out.tempo.bpm) && out.tempo.bpm > 0.0 && std::isfinite (out.motion.transientsPerSecond))
            out.motion.transientsPerBeat = out.motion.transientsPerSecond * 60.0 / out.tempo.bpm;
    }

    // ==== Decay after note ends
    {
        // Broadband level, smoothed 20 ms (power)
        std::vector<double> env (shortCount);
        {
            const auto half = std::max<std::size_t> (1, static_cast<std::size_t> (frameRate * 0.01));
            std::vector<double> prefix (shortCount + 1, 0.0);
            for (std::size_t i = 0; i < shortCount; ++i)
                prefix[i + 1] = prefix[i] + broadPower[i];
            for (std::size_t i = 0; i < shortCount; ++i)
            {
                const auto a = i > half ? i - half : 0, b = std::min (shortCount, i + half + 1);
                const double p = (prefix[b] - prefix[a]) / static_cast<double> (b - a);
                env[i] = p > 1.0e-20 ? 10.0 * std::log10 (p) : -200.0;
            }
        }
        std::vector<double> finite;
        for (const double v : env)
            if (v > -199.0)
                finite.push_back (v);
        const double topDb = finite.empty() ? -200.0 : percentile (finite, 0.99);
        for (auto& v : env)
            v = std::max (v, topDb - 90.0);  // digital silence reads 90 dB down, not -inf
        const double floorDb = percentile (env, 0.05);  // silence included (at the 90 dB floor)
        const auto maxSpan = static_cast<std::size_t> (frameRate * 5.0);
        std::vector<double> rt60s, tails;
        auto add = [&] (const DecayFit& fit)
        {
            if (std::isfinite (fit.rt60))
                rt60s.push_back (fit.rt60);
            if (std::isfinite (fit.tail300))
                tails.push_back (fit.tail300);
        };

        if (hasDry)
        {
            out.texture.decay.method = "note_ends";
            // Notes from the dry level itself, against its own loud parts (a quiet mic never
            // crosses the tracker's fixed -48 dBFS gate): on 25 dB under its 95th percentile,
            // off 35 dB under. The note ended where the dry level was last within 6 dB of its
            // recent top.
            std::vector<double> loudDry;
            for (const double v : dryDb)
                if (v > -150.0)
                    loudDry.push_back (v);
            const double dryRef = loudDry.empty() ? 0.0 : percentile (loudDry, 0.95);
            std::vector<char> note (shortCount, 0);
            {
                const auto half = std::max<std::size_t> (1, static_cast<std::size_t> (frameRate * 0.01));
                bool on = false;
                for (std::size_t i = 0; i < shortCount; ++i)
                {
                    double level = -200.0;  // the loudest hop within 10 ms
                    for (std::size_t j = i > half ? i - half : 0; j <= std::min (shortCount - 1, i + half); ++j)
                        level = std::max (level, dryDb[j]);
                    on = on ? level >= dryRef - 35.0 : level > dryRef - 25.0;
                    note[i] = on ? 1 : 0;
                }
            }
            const auto lookBack = static_cast<std::size_t> (frameRate * 0.5);
            for (std::size_t t = 1; t < shortCount && ! loudDry.empty(); ++t)
            {
                if (! (note[t - 1] != 0 && note[t] == 0))
                    continue;
                auto end = t;
                double ref = -200.0;
                for (std::size_t j = end > lookBack ? end - lookBack : 0; j <= end; ++j)
                    ref = std::max (ref, dryDb[j]);
                while (end > 0 && dryDb[end] < ref - 6.0)
                    --end;
                ++end;
                std::size_t next = t;
                while (next < shortCount && note[next] == 0 && next - end < maxSpan)
                    ++next;
                if (env[end] < std::max (floorDb + 25.0, topDb - 40.0))
                    continue;
                add (fitDecay (env, end, next, frameRate));
            }
        }
        else
        {
            out.texture.decay.method = "envelope";
            // A held sound (within 3 dB for 150 ms) whose level then falls
            const auto hold = static_cast<std::size_t> (frameRate * 0.15);
            std::size_t t = hold;
            while (t + 2 < shortCount)
            {
                const double l0 = env[t];
                bool start = l0 >= std::max (floorDb + 25.0, topDb - 40.0) && env[t + 1] < l0 && env[t + 2] < env[t + 1];
                for (std::size_t j = t - hold; start && j < t; ++j)
                    start = env[j] <= l0 + 0.5 && env[j] >= l0 - 3.0;
                if (! start)
                {
                    ++t;
                    continue;
                }
                const auto limit = std::min (shortCount, t + maxSpan);
                const auto fit = fitDecay (env, t, limit, frameRate);
                if (! std::isfinite (fit.rt60))
                {
                    ++t;  // a ripple, not a decay
                    continue;
                }
                add (fit);
                // Skip past this fall
                std::size_t j = t + 1;
                double minSoFar = l0;
                while (j < limit && env[j] <= minSoFar + 3.0)
                    minSoFar = std::min (minSoFar, env[j++]);
                t = std::max (j, t + hold);
            }
        }
        out.texture.decay.count = static_cast<int> (rt60s.size());
        out.texture.decay.rt60Seconds = median (rt60s);
        out.texture.decay.tail300msDb = median (tails);
    }

    return out;
}

} // namespace tubarig::mix
