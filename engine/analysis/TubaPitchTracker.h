// SPDX-License-Identifier: GPL-2.0-or-later
// Port of tuba_freq_tracker_v3 (sousa_fx_generator: generated_fx/ai_pitch_tracker/
// tuba_freq_tracker_v3.txt and its line-for-line prototype tools/pitch_lab/proto.cpp; the
// human's own work). Same algorithm and tuned defaults; only the style and the memory
// layout (sized in prepare()) differ.
#pragma once

#include <algorithm>
#include <cmath>
#include <vector>

namespace tubarig
{

/** Low-latency tuba pitch tracker: lag-adaptive sliding NSDF (YIN / McLeod family).

    Each candidate lag t has its own window of window_periods * t samples (at least 5 ms)
    over a ~11 kHz decimated, 900 Hz low-passed signal, with two running sums updated
    recursively every decimated sample:
        d(t) = sum (x[n] - x[n-t])^2,   m(t) = sum (x[n]^2 + x[n-t]^2),   nsdf(t) = 1 - d/m
    Every `hop` decimated samples the first key maximum >= k * the best one (after the first
    negative-going crossing) gives the period, refined by a parabola. Post-processing is
    thin: moves under 1.5 semitones pass at once, bigger jumps must hold for confirm_ms,
    exact octaves for octave_ms; the pitch is held below the gate or the voicing threshold.

    Lab result (tools/pitch_lab, 149 labelled notes): to the note in 40 ms median (p90 88),
    96.4 % in-note accuracy, 0 octave errors.

    prepare() on a non-audio thread; tick() is real-time safe. */
class TubaPitchTracker
{
public:
    struct Settings
    {
        double minFreqHz = 27.0, maxFreqHz = 420.0;
        double gateDb = -48.0;       // below this level the pitch is held
        double voicing = 0.4;        // nsdf peak needed to accept a pitch
        double windowPeriods = 3.0;  // each lag's window, in periods of that lag
        double confirmMs = 10.0;     // a jump of >= 1.5 semitones must hold this long
        double octaveMs = 25.0;      // an exact octave jump must hold this long
        double smoothMs = 1.0;       // output glide in log frequency
    };

    void prepare (double sampleRate) { prepare (sampleRate, Settings {}); }

    void prepare (double sampleRate, const Settings& s)
    {
        settings = s;
        sr = sampleRate;
        decimation = std::max (1, static_cast<int> (std::floor (sr / 11025.0 + 0.5)));
        dsr = sr / decimation;
        confirmN = static_cast<int> (std::ceil (s.confirmMs * 0.001 * dsr / hopN));
        octaveN = static_cast<int> (std::ceil (s.octaveMs * 0.001 * dsr / hopN));
        minLag = std::max (2, static_cast<int> (std::floor (dsr / s.maxFreqHz)));
        maxLag = static_cast<int> (std::ceil (dsr / s.minFreqHz)) + 1;

        hp.highPass (hpHz, 0.707, sr);
        lp1.lowPass (lpHz, 0.54, sr);
        lp2.lowPass (lpHz, 1.31, sr);
        envCoeff = 1.0 - std::exp (-1.0 / (0.005 * sr));
        glideCoeff = s.smoothMs > 0.0 ? 1.0 - std::exp (-1.0 / (s.smoothMs * 0.001 * sr)) : 1.0;

        const int wmin = static_cast<int> (std::floor (wminMs * 0.001 * dsr));
        window.assign (static_cast<std::size_t> (maxLag + 2), 0);
        int longest = 0;
        for (int t = 1; t <= maxLag + 1; ++t)
        {
            const int w = std::max (wmin, static_cast<int> (std::floor (s.windowPeriods * t + 0.5)));
            window[static_cast<std::size_t> (t)] = w;
            longest = std::max (longest, w + t + 2);
        }
        bufSize = 1;
        while (bufSize < longest)
            bufSize <<= 1;
        buf.assign (static_cast<std::size_t> (bufSize), 0.0);
        dd.assign (static_cast<std::size_t> (maxLag + 2), 0.0);
        mm.assign (dd.size(), 0.0);
        ns.assign (dd.size(), 0.0);
        reset();
    }

    void reset() noexcept
    {
        hp.z1 = hp.z2 = lp1.z1 = lp1.z2 = lp2.z1 = lp2.z2 = 0.0;
        std::fill (buf.begin(), buf.end(), 0.0);
        std::fill (dd.begin(), dd.end(), 0.0);
        std::fill (mm.begin(), mm.end(), 0.0);
        std::fill (ns.begin(), ns.end(), 0.0);
        writePos = dec = hop = candCount = 0;
        env = f0 = outF = conf = rawF = peak = candF = 0.0;
    }

    /** One input sample; returns the glided pitch in Hz (0 until the first note). */
    double tick (double x) noexcept
    {
        analyse (x);
        if (f0 <= 0.0)
            return 0.0;
        if (outF <= 0.0)
            outF = f0;
        outF = std::exp2 (std::log2 (outF) + (std::log2 (f0) - std::log2 (outF)) * glideCoeff);
        return outF;
    }

    double getPitchHz() const noexcept { return outF; }
    double getConfidence() const noexcept { return conf; }  // nsdf peak while voiced, else 0..half
    double getMeanSquare() const noexcept { return env; }   // 5 ms mean square of the 22 Hz high-passed input
    double getLevelDb() const noexcept { return 10.0 * std::log10 (env + 1.0e-24); }
    const Settings& getSettings() const noexcept { return settings; }

private:
    struct Biquad  // RBJ, transposed direct form II
    {
        double b0 = 0, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;

        void lowPass (double f, double q, double rate)
        {
            const double w = 2.0 * pi * f / rate, c = std::cos (w), al = std::sin (w) / (2.0 * q), a0 = 1.0 + al;
            b0 = (1.0 - c) / 2.0 / a0;
            b1 = (1.0 - c) / a0;
            b2 = b0;
            a1 = -2.0 * c / a0;
            a2 = (1.0 - al) / a0;
        }

        void highPass (double f, double q, double rate)
        {
            const double w = 2.0 * pi * f / rate, c = std::cos (w), al = std::sin (w) / (2.0 * q), a0 = 1.0 + al;
            b0 = (1.0 + c) / 2.0 / a0;
            b1 = -(1.0 + c) / a0;
            b2 = b0;
            a1 = -2.0 * c / a0;
            a2 = (1.0 - al) / a0;
        }

        double next (double x) noexcept
        {
            const double y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            return y;
        }
    };

    void analyse (double x) noexcept
    {
        const double h = hp.next (x);
        const double e = lp2.next (lp1.next (h));
        env += (h * h - env) * envCoeff;
        if (++dec < decimation)
            return;
        dec = 0;

        // One decimated sample: slide every lag's sums by one
        const int mask = bufSize - 1;
        writePos = (writePos + 1) & mask;
        buf[static_cast<std::size_t> (writePos)] = e;
        const auto at = [&] (int back) { return buf[static_cast<std::size_t> ((writePos - back) & mask)]; };
        for (int t = 1; t <= maxLag + 1; ++t)
        {
            const int w = window[static_cast<std::size_t> (t)];
            const double xt = at (t), xo = at (w), xot = at (w + t);
            const double a = e - xt, b = xo - xot;
            dd[static_cast<std::size_t> (t)] += a * a - b * b;
            mm[static_cast<std::size_t> (t)] += e * e + xt * xt - xo * xo - xot * xot;
        }
        if (++hop < hopN)
            return;
        hop = 0;
        pickPitch();
    }

    void pickPitch() noexcept
    {
        const bool loud = 20.0 * std::log10 (std::sqrt (std::max (env, 0.0)) + 1.0e-12) > settings.gateDb;
        for (int t = 1; t <= maxLag + 1; ++t)
        {
            const auto i = static_cast<std::size_t> (t);
            ns[i] = mm[i] > 1.0e-12 ? 1.0 - dd[i] / mm[i] : 0.0;
        }

        // Key maxima: the max of each positive region after the first negative-going crossing
        constexpr int maxKeys = 64;
        int numKeys = 0, keyLag[maxKeys] {};
        double keyValue[maxKeys] {};
        bool seenNegative = false;
        double curMax = -2.0;
        int curLag = -1;
        for (int t = 1; t <= maxLag; ++t)
        {
            const double v = ns[static_cast<std::size_t> (t)];
            if (! seenNegative)
            {
                seenNegative = v < 0.0;
                continue;
            }
            if (v > 0.0)
            {
                if (v > curMax && t >= minLag)
                {
                    curMax = v;
                    curLag = t;
                }
            }
            else if (curLag > 0)
            {
                if (numKeys < maxKeys)
                {
                    keyLag[numKeys] = curLag;
                    keyValue[numKeys++] = curMax;
                }
                curMax = -2.0;
                curLag = -1;
            }
        }
        if (curLag > 0 && numKeys < maxKeys && curLag < maxLag)
        {
            keyLag[numKeys] = curLag;
            keyValue[numKeys++] = curMax;
        }

        double best = -1.0;
        for (int i = 0; i < numKeys; ++i)
            best = std::max (best, keyValue[i]);
        int lag = -1;
        double value = 0.0;
        for (int i = 0; i < numKeys; ++i)
            if (keyValue[i] >= k * best)
            {
                lag = keyLag[i];
                value = keyValue[i];
                break;
            }
        peak = value;

        if (lag > 1 && loud && value >= settings.voicing)
        {
            const double y1 = ns[static_cast<std::size_t> (lag - 1)], y2 = ns[static_cast<std::size_t> (lag)],
                         y3 = ns[static_cast<std::size_t> (lag + 1)];
            const double den = y1 - 2.0 * y2 + y3;
            const double shift = std::clamp (std::abs (den) > 1.0e-12 ? 0.5 * (y1 - y3) / den : 0.0, -0.5, 0.5);
            const double f = dsr / (lag + shift);
            rawF = f;
            if (f0 <= 0.0)
            {
                f0 = f;
                candCount = 0;
            }
            else
            {
                const double st = 12.0 * std::log2 (f / f0);
                if (std::abs (st) < jumpSt)
                {
                    f0 = f;
                    candCount = 0;
                }
                else
                {
                    if (candF > 0.0 && std::abs (12.0 * std::log2 (f / candF)) < candTol)
                        ++candCount;
                    else
                    {
                        candCount = 1;
                        candF = f;
                    }
                    const bool octave = std::abs (std::abs (st) - 12.0) < 0.6;
                    if (candCount >= (octave ? std::max (confirmN, octaveN) : confirmN))
                    {
                        f0 = f;
                        candCount = 0;
                    }
                }
            }
            conf = value;
        }
        else
        {
            conf = loud ? value * 0.5 : 0.0;
            candCount = 0;
        }
    }

    static constexpr double pi = 3.14159265358979323846;
    // Constants of the codebox
    static constexpr double k = 0.6;         // key-maximum fraction (McLeod)
    static constexpr double wminMs = 5.0;    // shortest window
    static constexpr double candTol = 0.35;  // a jump candidate must hold within this many semitones
    static constexpr double jumpSt = 1.5;    // moves below this pass without confirmation
    static constexpr double hpHz = 22.0, lpHz = 900.0;
    static constexpr int hopN = 4;

    Settings settings;
    double sr = 48000.0, dsr = 12000.0, envCoeff = 0.0, glideCoeff = 1.0;
    int decimation = 4, confirmN = 1, octaveN = 1, minLag = 2, maxLag = 2;
    Biquad hp, lp1, lp2;
    std::vector<double> buf, dd, mm, ns;
    std::vector<int> window;
    int bufSize = 1, writePos = 0, dec = 0, hop = 0, candCount = 0;
    double env = 0.0, f0 = 0.0, outF = 0.0, conf = 0.0, rawF = 0.0, peak = 0.0, candF = 0.0;
};

} // namespace tubarig
