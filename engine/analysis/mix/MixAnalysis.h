// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <cmath>
#include <limits>
#include <map>
#include <string>
#include <vector>

/** Mix analysis (PLAN_CAPTURE §4, 12d): measurements of a stereo (or mono) recording, so that
    12e's tools can compare a render, or a take as heard, with a reference recording. Offline
    only: it allocates freely and is never called from the audio thread.

    Everything here is what `tubarig-render --analyse` writes as JSON (MixJson.h). The field
    comments below are the documentation of that JSON: its names are stable (schema
    "tubarig-mix-analysis", version 1); a change of meaning gets a new version.

    Conventions:
    - Levels in dB. "dBFS (sine)" means a full-scale sine reads 0 dB, so a band holding a
      -20 dBFS sine reads -20.
    - A value that doesn't exist (silence, no pitch, a mono file's side) is NaN here and null
      in the JSON.
    - Two channels are analysed: a file's first two (or `pair`), a mono file as both (it is
      what two speakers play: width 0, correlation 1, and `channels` says 1).
    - Frequency bands: 31 third-octaves (20 Hz..20 kHz, centres 1000 * 2^(k/3), edges 2^(1/6) away)
      for the spectrum; 10 octaves (31.5 Hz..16 kHz) for stereo and motion. Each band says how
      much of the tuba's range it covers (AGENTS rule 6: 30 Hz..2 kHz, transients to 8 kHz). */
namespace tubarig::mix
{

inline constexpr double nan = std::numeric_limits<double>::quiet_NaN();
inline constexpr int schemaVersion = 1;

/** A frequency band and how 12e's comparison weighs it. */
struct Band
{
    std::string name;  // the nominal centre: "20", "31.5", "1k", "12.5k"
    double centreHz = 0.0, loHz = 0.0, hiHz = 0.0;
    /** "core" (inside 30 Hz..2 kHz), "transient" (inside 2..8 kHz) or "outside". A band that
        straddles a boundary takes the class covering most of it (in octaves). */
    std::string tuba;
    /** Suggested weight for comparing two analyses: core 1, transient 0.5, outside 0.2. */
    double weight = 0.0;
    /** False when the band lies mostly past the file's Nyquist frequency (its values are null). */
    bool valid = true;
};

std::vector<Band> thirdOctaveBands (double sampleRate);
std::vector<Band> octaveBands (double sampleRate);

//==============================================================================
struct Source
{
    std::string kind;          // "take" (its heard.wav), "render" (a take or rig rendered here), "file"
    std::string path;          // the file or take folder analysed
    std::string label;         // a short name for pictures and comparisons (the file or take name)
    double fromSeconds = 0.0;  // the region, in seconds from the file's start
    double toSeconds = 0.0;
    double seconds = 0.0;      // its length
    double sampleRate = 0.0;
    int channels = 2;          // channels analysed as they were: 1 = a mono source (stereo reads width 0)
    int fileChannels = 2;      // channels in the file
    int firstChannel = 0;      // the first of the pair analysed
    std::string pitchSource;   // what the pitch was tracked on: "dry" (a take's dry.wav), "input"
                               // (a render's input), "mix" (the analysed audio itself)
};

struct Tempo
{
    double bpm = nan;          // beats per minute (null: none given and none detected)
    std::string source;        // "take" (take.json), "given" (--tempo / --bpm), "detected", "none"
    double confidence = nan;   // detected only: 0..1, the onset autocorrelation at the beat lag
    int beatsPerBar = 4;
};

/** ITU-R BS.1770-4 / EBU R128 (Tech 3341, 3342). */
struct Loudness
{
    double integratedLufs = nan;    // gated programme loudness
    double momentaryMaxLufs = nan;  // max of the 400 ms loudness (every 100 ms)
    double shortTermMaxLufs = nan;  // max of the 3 s loudness (every 100 ms)
    double rangeLu = nan;           // loudness range: 95th - 10th percentile of gated short-term
    double truePeakDbtp = nan;      // max of the 4x oversampled signal
    double samplePeakDbfs = nan;
    double rmsDbfs = nan;           // unweighted RMS (sine convention: a full-scale sine is 0) over the gated 400 ms blocks
    double crestDb = nan;           // sample peak over RMS (unweighted, gated blocks): a sine reads 3.01 dB
    double plrDb = nan;             // peak-to-loudness ratio: truePeakDbtp - integratedLufs

    // For the pictures (not in the JSON): 400 ms and 3 s loudness every 100 ms; NaN below -70
    std::vector<float> momentary, shortTerm;
    double stepSeconds = 0.1;
};

struct Spectrum
{
    /** Per third-octave band, the long-term average level, dBFS (sine). */
    std::vector<double> levelDb;
    /** levelDb relative to the total of the valid bands (their powers sum to 0 dB): the shape,
        independent of loudness. */
    std::vector<double> relDb;
    /** Per band: 10th and 95th percentile of its short-term level (Hann frames of ~0.34 s
        every quarter frame, only frames within 20 dB of the average level), and their
        difference (how much that band moves). */
    std::vector<double> p10Db, p95Db, dynamicsDb;
    /** Least-squares slope of levelDb against log2 frequency, dB per octave: 31.5 Hz..16 kHz,
        31.5..500 Hz and 500 Hz..16 kHz. Pink noise reads 0, white noise +3. */
    double tiltDbPerOct = nan, tiltLowDbPerOct = nan, tiltHighDbPerOct = nan;
};

struct StereoBand
{
    double width = nan;        // side energy / (mid + side): 0 = mono, 0.5 = uncorrelated, 1 = out of phase
    double correlation = nan;  // L-R correlation of the band, -1..1
};

struct Stereo
{
    int channels = 2;               // 1: a mono source (width 0, correlation 1 everywhere)
    StereoBand overall;             // 20 Hz..20 kHz
    double sideToMidDb = nan;       // 10 log10 (side / mid) over 20 Hz..20 kHz (-inf for mono: null)
    std::vector<StereoBand> bands;  // per octave band
    /** Below 120 Hz (rule 6): correlation, width, and monoLossDb, the level change of (L+R)/2
        against the average of L and R: 0 dB in phase, -3 uncorrelated, very negative when
        out of phase (it cancels in mono). */
    double subCutoffHz = 120.0;
    StereoBand sub;
    double subMonoLossDb = nan;
};

struct Decay
{
    /** "note_ends": measured from the note ends of a dry signal (a take's dry, a render's
        input); "envelope": from where the analysed audio's own level falls after a held
        sound (a reference). */
    std::string method;
    int count = 0;                 // decays measured
    double rt60Seconds = nan;      // median: the time to fall 60 dB, extrapolated from the fall
                                   // from -5 to -25 dB (to -15 when it doesn't reach -25)
    double tail300msDb = nan;      // median: the level 300 ms after a note ends, re its level at the end
};

struct Texture
{
    /** Spectral flatness (geometric / arithmetic mean of the power spectrum, 30 Hz..8 kHz),
        averaged over non-silent frames: 0 = pure tones, ~0.56 = white noise. */
    double flatness = nan;
    double flatnessDb = nan;
    /** Spectral peaks (10 dB above the median of their third-octave) per octave, 30 Hz..8 kHz:
        more partials, more drive. */
    double peaksPerOctave = nan;
    /** Over frames with a steady tracked pitch: seconds of them, the median fundamental, the
        energy at f0/2 relative to f0 (sub-octave: an Octaver's sub reads near 0 dB, a plain
        tuba -30 or less), and harmonics 4..16 relative to 1..3 (brightness / drive). */
    double pitchedSeconds = 0.0;
    double medianF0Hz = nan;
    double subOctaveDb = nan;
    double upperHarmonicsDb = nan;
    Decay decay;
};

/** A modulation peak: a band's level moving periodically. */
struct ModPeak
{
    double hz = 0.0;           // modulation rate
    double beats = nan;        // its period in beats at the tempo
    std::string note;          // the nearest subdivision ("1/8", "1/8.", "1/4T", "1 bar"...) within 4 %, else ""
    double errorPercent = nan; // the rate's distance from that subdivision's
    double depthDb = 0.0;      // peak-to-peak of the level's sinusoidal component at that rate
};

struct MotionBand
{
    double centreHz = 0.0;     // octave centre (0 for broadband)
    std::vector<ModPeak> peaks;  // the strongest (up to 3), 0.2..20 Hz
    /** Depth (peak-to-peak dB) of the level's modulation at each subdivision's rate at the
        tempo (the strongest within 3 % of it), so analyses at different tempi compare by note
        value: keys "1 bar", "1/2", "1/4", "1/8", "1/16", "1/4.", "1/8.", "1/4T", "1/8T", "1/16T".
        Empty without a tempo. */
    std::map<std::string, double> depthAtDb;
};

struct Motion
{
    MotionBand broadband;           // 30 Hz..16 kHz
    std::vector<MotionBand> bands;  // per octave band
    int transients = 0;             // onsets found (spectral flux)
    double transientsPerSecond = nan;
    double transientsPerBeat = nan;
    std::vector<double> transientTimes;  // seconds from the region's start (pictures only)
};

/** What the pictures need beyond the numbers (not in the JSON). */
struct Pictures
{
    // Spectrogram: per frame, rows log-spaced from rowLoHz to rowHiHz, dBFS (sine) per row
    std::vector<std::vector<float>> spectrogram;
    double frameSeconds = 0.0;  // between frames
    double firstFrameSeconds = 0.0;  // the first frame's centre
    double rowLoHz = 20.0, rowHiHz = 20000.0;
    // Envelopes: per octave band, its level (dB) every envelopeStep seconds
    std::vector<std::vector<float>> bandEnvelopes;
    double envelopeStep = 0.005;

    // Written by `tubarig-render --analyse`: the PNG paths, relative to the JSON's folder
    std::string spectrogramPng, spectrumPng, envelopesPng;
};

struct Analysis
{
    Source source;
    Tempo tempo;
    std::vector<Band> thirdOctaves, octaves;
    Loudness loudness;
    Spectrum spectrum;
    Stereo stereo;
    Texture texture;
    Motion motion;
    Pictures pictures;
};

//==============================================================================
struct Input
{
    double sampleRate = 48000.0;
    /** One or two channels of the region (more are ignored). */
    std::vector<std::vector<float>> channels;
    /** A mono signal, aligned with `channels`, to find notes in: the tuba alone (a take's dry,
        a render's input). Empty: the analysed audio is used (its decay then by envelope). */
    std::vector<float> dry;
    std::string drySource = "dry";
    /** The tempo; 0 = detect it. */
    double bpm = 0.0;
    std::string bpmSource = "given";
    int beatsPerBar = 4;
    Source source;  // kind, path, label, region; filled in further by analyse()
};

Analysis analyse (const Input& input);

//==============================================================================
// The measurements, also used alone by the tests

/** ITU-R BS.1770-4 K-weighting, at any rate (the standard's analog prototypes as used by
    libebur128: shelf 1681.97 Hz +4 dB, high-pass 38.14 Hz), in double precision. */
class KWeighting
{
public:
    explicit KWeighting (double sampleRate);
    double process (double x) noexcept;

private:
    double b[2][3] {}, a[2][3] {};
    double z[2][2] {};
};

Loudness measureLoudness (const std::vector<const float*>& channels, std::size_t length, double sampleRate);

/** Max |x| of the 4x oversampled signal (yup::HalfbandOversampler, linear phase), dBTP. */
double truePeakDb (const std::vector<const float*>& channels, std::size_t length, double sampleRate);

/** Tempo from a 200 Hz onset-strength curve: 70..180 BPM. Returns bpm, sets confidence. */
double detectTempo (const std::vector<double>& novelty, double frameRate, double& confidence);

inline double toDb (double power) { return power > 1.0e-30 ? 10.0 * std::log10 (power) : nan; }

} // namespace tubarig::mix
