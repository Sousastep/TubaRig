// SPDX-License-Identifier: GPL-2.0-or-later
#include "EchoBlocks.h"

#include "engine/dsp/DelayLine.h"

#include <algorithm>
#include <cmath>

namespace tubarig
{

namespace
{
constexpr auto lin = SmoothMode::linear;
constexpr auto mul = SmoothMode::multiplicative;
constexpr double pi = 3.141592653589793;
constexpr double dubWetLevel = 0.576;

constexpr float minHissDb = -90.0f;  // off
double dbToGain (double db) { return std::exp (db * 0.11512925464970229); }
double modWrap (double x) { return x - std::floor (x); }
double glide (double seconds, double rate) { return 1.0 - std::exp (-1.0 / (seconds * rate)); }
double onePoleA (double hz, double rate) { return 1.0 - std::exp (-2.0 * pi * std::clamp (hz, 10.0, rate * 0.45) / rate); }
double dcPole (double hz, double rate) { return std::exp (-2.0 * pi * std::clamp (hz, 10.0, rate * 0.45) / rate); }

int pow2AtLeast (double n)
{
    int size = 1;
    while (static_cast<double> (size) < n)
        size <<= 1;
    return size;
}

/** Linear read `delay` samples behind the write index. */
double readLinear (const std::vector<float>& b, int mask, int w, double delay)
{
    const double rp = static_cast<double> (w) - delay + static_cast<double> (mask + 1);
    const double fl = std::floor (rp);
    const int i = static_cast<int> (fl);
    const double t = rp - fl;
    const double a = static_cast<double> (b[static_cast<std::size_t> (i & mask)]);
    const double c = static_cast<double> (b[static_cast<std::size_t> ((i + 1) & mask)]);
    return a + t * (c - a);
}

/** RNBO's cubicinterp. */
double cubic (double a, double w, double x, double y, double z)
{
    const double a2 = a * a;
    const double f0 = z - y - w + x;
    const double f1 = w - x - f0;
    const double f2 = y - w;
    return f0 * a * a2 + f1 * a2 + f2 * a + x;
}
} // namespace

//==============================================================================
ParamSpec delaySendParam()
{
    return silentAtMin ({ "delay_send", "Delay send", offLevelDb, 0.0f, 0.0f, Taper::decibels, "dB", lin, 20.0f, "delay_send" });
}

void EchoBlock::tick (double xl, double xr, double, double& yl, double& yr) noexcept
{
    const auto g = static_cast<double> (sendGain.next());
    wet (xl * g, xr * g, yl, yr);
    loopLevel.add (std::max (std::max (std::abs (xl), std::abs (xr)) * g, std::max (std::abs (yl), std::abs (yr)) * loopGain), loopSamples);
}

void EchoBlock::reset() noexcept
{
    StereoFxBlock::reset();
    loopLevel.reset();
    sendGain.prepare (sr, 20.0f);
    sendGain.reset (dbToGainOrOff (getParam (sendParam())));
}

void EchoBlock::beginBlock() noexcept
{
    sendGain.setTarget (dbToGainOrOff (getParam (sendParam())));
    const auto& t = beats.tempo();
    tempoMemo.store (t);
    const int s = syncParamIndex();
    barS = beats.beatsPerBar() * 60.0 / std::max (1.0, t.bpm);
    syncedMsNow = s >= 0 && getParam (s) >= 0.5f ? subdivisionMs (static_cast<int> (getParam (s + 1)), t.bpm, beats.beatsPerBar()) : -1.0;
    if (s >= 0)
        timeGlide.setTimes (static_cast<double> (getParam (s + 2)), static_cast<double> (getParam (s + 3)), sr);
}

double EchoBlock::echoMs (int timeParam, double lo, double hi) noexcept
{
    const double knob = static_cast<double> (getParam (timeParam));
    return std::clamp (syncedMsNow >= 0.0 ? syncedMsNow : knob, lo, hi);
}

double EchoBlock::echoMsNow (int timeParam, double lo, double hi) const noexcept
{
    const int s = syncParamIndex();
    const bool synced = s >= 0 && getParam (s) >= 0.5f;
    return tempo::syncedMs (synced, static_cast<double> (getParam (timeParam)), synced ? static_cast<int> (getParam (s + 1)) : 0, tempoMemo.context(), lo, hi);
}

double EchoBlock::loopGainForTail (int feedbackParam, int boostParam, double periodSeconds) const noexcept
{
    const auto t = tempoMemo.context();
    return delayfb::loopGain (static_cast<double> (getParam (feedbackParam)), static_cast<double> (getParam (boostParam)), periodSeconds,
                              t.beatsPerBar * 60.0 / std::max (1.0, t.bpm));
}

float EchoBlock::echoTail (double period, double g, double extra)
{
    if (g >= 0.999)
        return 12.0f;
    const double repeats = g > 1.0e-4 ? 80.0 / (-20.0 * std::log10 (g)) : 1.0;
    return static_cast<float> (std::min (12.0, (repeats + 1.0) * period + extra));
}

//==============================================================================
std::vector<ParamSpec> BbdDelay::paramSpecs() const
{
    return {
        { "time_ms", "Time", 20.0f, 600.0f, 300.0f, Taper::logarithmic, "ms", mul, 20.0f, "time" },
        delayfb::feedbackParam (57.0f),  // was 55 % linear
        delayfb::barBoostParam(),
        { "drive_db", "Drive", 0.0f, 24.0f, 6.0f, Taper::linear, "dB", lin, 20.0f, "drive" },
        { "clock_mod_hz", "Clock mod rate", 0.1f, 8.0f, 0.6f, Taper::logarithmic, "Hz", mul, 20.0f, "" },
        { "clock_mod", "Clock mod", 0.0f, 100.0f, 20.0f, Taper::linear, "%", lin, 20.0f, "" },
        silentAtMin ({ "hiss_db", "Hiss", minHissDb, -40.0f, -70.0f, Taper::linear, "dB", lin, 20.0f, "" }),
        { "lowcut_hz", "Low cut", 20.0f, 600.0f, 80.0f, Taper::logarithmic, "Hz", mul, 20.0f, "hp" },
        delaySendParam(),
        tempo::syncParam(),
        tempo::subdivParam(),
        smoothUpParam(),
        smoothDownParam(),
    };
}

float BbdDelay::tailEstimateSeconds() const
{
    const double period = echoMsNow (timeMs, 20.0, 600.0) * 0.001;
    return echoTail (period, loopGainForTail (feedback, barBoostDb, period), 0.2);
}

void BbdDelay::resetCore() noexcept
{
    chans = {};
    timeS = std::clamp (static_cast<double> (getParam (timeMs)), 20.0, 600.0) * 0.001;
    snapTime = true;
    lfoPh = 0.0;
    noise = 22222u;
}

void BbdDelay::wet (double xl, double xr, double& wl, double& wr) noexcept
{
    // The echo time glides (Smooth up / down); synced, it is the subdivision clamped to the
    // brigade's 600 ms
    const double target = echoMs (timeMs, 20.0, 600.0) * 0.001;
    if (snapTime)
    {
        timeGlide.snap (target);
        snapTime = false;
    }
    timeS = timeGlide.next (target);
    lfoPh = modWrap (lfoPh + static_cast<double> (next (clockModHz)) / sr);
    const double depth = static_cast<double> (next (clockMod)) * 0.01 * 0.03;
    const double drv = dbToGain (static_cast<double> (next (driveDb)));
    const double fbG = loopGainNow (feedback, barBoostDb, timeS);  // past 1, the input node's clipping bounds it
    const double cutR = dcPole (static_cast<double> (next (lowcutHz)), sr);
    const float hissLevel = next (hissDb);
    const double hissA = hissLevel <= minHissDb + offMarginDb ? 0.0 : dbToGain (static_cast<double> (hissLevel));
    const double avgA = glide (0.01, sr);
    constexpr double ref = 0.25;

    for (std::size_t c = 0; c < 2; ++c)
    {
        auto& ch = chans[c];
        // Clock: L and R wobble in opposite phase; the lowpasses track it (0.42 x f_clk)
        const double fclk = 2048.0 / (timeS * (1.0 + depth * std::sin (2.0 * pi * lfoPh + pi * static_cast<double> (c))));
        const double inc = std::min (fclk / sr, 4.0);
        const double g = std::tan (pi * std::clamp (0.42 * fclk, 200.0, std::min (14000.0, sr * 0.45)) / sr);
        const double a1 = 1.0 / (1.0 + g * (g + 1.4142136)), a2 = g * a1, a3 = g * a2;
        const auto svf = [&] (std::size_t i, double x)
        {
            const double v3 = x - ch.ic2[i];
            const double v1 = a1 * ch.ic1[i] + a2 * v3;
            const double v2 = ch.ic2[i] + a2 * ch.ic1[i] + a3 * v3;
            ch.ic1[i] = 2.0 * v1 - ch.ic1[i];
            ch.ic2[i] = 2.0 * v2 - ch.ic2[i];
            return v2;
        };

        // Input node: dry in + feedback, op-amp clipping set by drive; low cut
        const double node = std::tanh (drv * ((c == 0 ? xl : xr) + fbG * ch.fb)) / drv;
        const double hp = node - ch.hpX + cutR * ch.hpY;
        ch.hpX = node;
        ch.hpY = hp;

        // Compressor (gain inversely proportional to the averaged output, at most +26 dB)
        const double y = hp * ref / std::max (ch.avgC, 0.0125);
        ch.avgC += avgA * (std::abs (y) - ch.avgC);
        const double aa = svf (0, svf (1, y));

        // The buckets advance on each clock tick inside this sample (input interpolated at the tick)
        ch.clkPh += inc;
        for (int guard = 0; ch.clkPh >= 1.0 && guard < 5; ++guard)
        {
            ch.clkPh -= 1.0;
            const double back = std::clamp (ch.clkPh / inc, 0.0, 1.0);
            const double v = aa - back * (aa - ch.prevAa);
            auto& bucket = ch.bbd[static_cast<std::size_t> (ch.head)];
            ch.held = static_cast<double> (bucket);
            noise = noise * 1664525u + 1013904223u;
            const double white = static_cast<double> (noise >> 8) * (2.0 / 16777216.0) - 1.0;
            bucket = static_cast<float> (std::tanh (v) + hissA * white);  // a bucket holds at most ~1
            ch.head = (ch.head + 1) & 2047;
        }
        ch.prevAa = aa;

        // Reconstruction lowpass on the held output, then the expander
        const double rc = svf (2, svf (3, ch.held));
        ch.avgE += avgA * (std::abs (rc) - ch.avgE);
        ch.fb = rc * ch.avgE / ref;
    }
    wl = chans[0].fb;
    wr = chans[1].fb;
}

//==============================================================================
std::vector<ParamSpec> ReverseDelay::paramSpecs() const
{
    return {
        { "slice_ms", "Slice", 50.0f, 2000.0f, 400.0f, Taper::logarithmic, "ms", mul, 20.0f, "time" },
        delayfb::feedbackParam (34.0f),  // was 40 % linear
        delayfb::barBoostParam(),
        { "swell", "Swell", 0.0f, 100.0f, 50.0f, Taper::linear, "%", lin, 20.0f, "" },
        { "spread", "Spread", 0.0f, 100.0f, 50.0f, Taper::linear, "%", lin, 20.0f, "width" },
        { "tone_hz", "Tone", 500.0f, 16000.0f, 4000.0f, Taper::logarithmic, "Hz", mul, 20.0f, "tone" },
        { "lowcut_hz", "Low cut", 20.0f, 600.0f, 100.0f, Taper::logarithmic, "Hz", mul, 20.0f, "hp" },
        delaySendParam(),
        tempo::syncParam(),
        tempo::subdivParam(),
        smoothUpParam(),
        smoothDownParam(),
    };
}

float ReverseDelay::tailEstimateSeconds() const
{
    const double slice = echoMsNow (sliceMs, 50.0, maxSyncedMs) * 0.001;
    return echoTail (slice, loopGainForTail (feedback, barBoostDb, slice), 2.0 * slice);
}

void ReverseDelay::prepareCore()
{
    // A slice needs two slices of history (synced slices reach 4 s)
    const int size = pow2AtLeast (2.0 * maxSyncedMs * 0.001 * sr + 8.0);
    bufL.assign (static_cast<std::size_t> (size), 0.0f);
    bufR.assign (static_cast<std::size_t> (size), 0.0f);
    mask = size - 1;
}

void ReverseDelay::resetCore() noexcept
{
    limiter.prepare (sr);
    limiter.reset();
    std::fill (bufL.begin(), bufL.end(), 0.0f);
    std::fill (bufR.begin(), bufR.end(), 0.0f);
    wIdx = 0;
    sliceS = std::clamp (static_cast<double> (getParam (sliceMs)) * 0.001 * sr, 64.0, static_cast<double> (mask) * 0.5 - 4.0);
    snapTime = true;
    ph = lpL = lpR = hxL = hyL = hxR = hyR = ixL = iyL = ixR = iyR = 0.0;
}

void ReverseDelay::wet (double xl, double xr, double& wl, double& wr) noexcept
{
    // Slice length glides (Smooth up / down), so a change never clicks
    const double target = std::clamp (echoMs (sliceMs, 50.0, maxSyncedMs) * 0.001 * sr, 64.0, static_cast<double> (mask) * 0.5 - 4.0);
    if (snapTime)
    {
        timeGlide.snap (target);
        snapTime = false;
    }
    sliceS = timeGlide.next (target);
    const double n = sliceS;
    const double fb = loopGainNow (feedback, barBoostDb, n / sr, 2.0);
    const double sw = std::clamp (static_cast<double> (next (swell)) * 0.01, 0.0, 1.0);
    const double offR = 0.25 * std::clamp (static_cast<double> (next (spread)) * 0.01, 0.0, 1.0);
    const double toneC = onePoleA (static_cast<double> (next (toneHz)), sr);
    const double cutR = dcPole (static_cast<double> (next (lowcutHz)), sr);

    // Forward echo loop: z[n] = x[n] + fb * filt (z[n - slice])
    const double backL = readLinear (bufL, mask, wIdx, n), backR = readLinear (bufR, mask, wIdx, n);
    lpL += toneC * (backL - lpL);
    lpR += toneC * (backR - lpR);
    const double fL = lpL - hxL + cutR * hyL;
    hxL = lpL;
    hyL = fL;
    const double fR = lpR - hxR + cutR * hyR;
    hxR = lpR;
    hyR = fR;
    const double inL = xl - ixL + cutR * iyL;
    ixL = xl;
    iyL = inL;
    const double inR = xr - ixR + cutR * iyR;
    ixR = xr;
    iyR = inR;
    const double fbL = fb * limiter.gain (fb * std::max (std::abs (fL), std::abs (fR)));
    bufL[static_cast<std::size_t> (wIdx)] = static_cast<float> (inL + fbL * fL);
    bufR[static_cast<std::size_t> (wIdx)] = static_cast<float> (inR + fbL * fR);

    // Short-time time reversal: two Hann heads at 50 % overlap; a head at frame phase u plays
    // the sample recorded 2 u N + 1 ago, sweeping backwards while the writer moves forward
    ph = modWrap (ph + 1.0 / n);
    double outL = 0.0, outR = 0.0;
    for (int h = 0; h < 2; ++h)
    {
        const auto head = [&] (const std::vector<float>& b, double u)
        {
            const double s = readLinear (b, mask, wIdx, 2.0 * u * n + 1.0);
            const double win = 0.5 - 0.5 * std::cos (2.0 * pi * u);
            return s * win * ((1.0 - sw) + sw * 2.5 * u * std::sqrt (u));
        };
        outL += head (bufL, modWrap (ph + 0.5 * h));
        outR += head (bufR, modWrap (ph + 0.5 * h + offR));
    }
    wIdx = (wIdx + 1) & mask;
    wl = outL;
    wr = outR;
}

//==============================================================================
double SpiralDelay::Hilbert::shift (double x, double cosW, double sinW) noexcept
{
    static constexpr std::array<double, 4> cR { 0.4794008656, 0.8762184935, 0.9765975895, 0.9974992559 };
    static constexpr std::array<double, 4> cI { 0.1617584983, 0.7330289323, 0.9453497003, 0.9905991567 };
    double re = x, im = x;
    for (std::size_t k = 0; k < 4; ++k)
    {
        const double tr = cR[k] * (re + reY[k]) - reX[k];
        reX[k] = re;
        reY[k] = tr;
        re = tr;
        const double ti = cI[k] * (im + imY[k]) - imX[k];
        imX[k] = im;
        imY[k] = ti;
        im = ti;
    }
    // This coefficient order gives the negative Hilbert: negate
    return re * cosW + im * sinW;
}

std::vector<ParamSpec> SpiralDelay::paramSpecs() const
{
    return {
        { "time_ms", "Time", 10.0f, 2000.0f, 375.0f, Taper::logarithmic, "ms", mul, 20.0f, "time" },
        delayfb::feedbackParam (74.0f),  // was 70 % linear
        delayfb::barBoostParam(),
        { "shift_hz", "Shift", -200.0f, 200.0f, -12.0f, Taper::linear, "Hz", lin, 20.0f, "" },
        { "pingpong", "Ping-pong", 0.0f, 100.0f, 100.0f, Taper::linear, "%", lin, 20.0f, "pingpong" },
        { "tone_hz", "Tone", 500.0f, 16000.0f, 6000.0f, Taper::logarithmic, "Hz", mul, 20.0f, "tone" },
        { "lowcut_hz", "Low cut", 20.0f, 600.0f, 80.0f, Taper::logarithmic, "Hz", mul, 20.0f, "hp" },
        delaySendParam(),
        tempo::syncParam(),
        tempo::subdivParam(),
        smoothUpParam(),
        smoothDownParam(),
    };
}

float SpiralDelay::tailEstimateSeconds() const
{
    const double period = echoMsNow (timeMs, 10.0, maxSyncedMs) * 0.001;
    return echoTail (period, loopGainForTail (feedback, barBoostDb, period), 0.2);
}

void SpiralDelay::prepareCore()
{
    const int size = pow2AtLeast (maxSyncedMs * 0.001 * sr + 8.0);
    bufL.assign (static_cast<std::size_t> (size), 0.0f);
    bufR.assign (static_cast<std::size_t> (size), 0.0f);
    mask = size - 1;
}

void SpiralDelay::resetCore() noexcept
{
    limiter.prepare (sr);
    limiter.reset();
    std::fill (bufL.begin(), bufL.end(), 0.0f);
    std::fill (bufR.begin(), bufR.end(), 0.0f);
    hilbert = {};
    wIdx = 0;
    timeS = std::clamp (static_cast<double> (getParam (timeMs)) * 0.001 * sr, 2.0, static_cast<double> (mask) - 4.0);
    snapTime = true;
    oscPh = lpL = lpR = hxL = hyL = hxR = hyR = 0.0;
}

void SpiralDelay::wet (double xl, double xr, double& wl, double& wr) noexcept
{
    // Echo time glides (Smooth up / down, tape-like)
    const double target = std::clamp (echoMs (timeMs, 10.0, maxSyncedMs) * 0.001 * sr, 2.0, static_cast<double> (mask) - 4.0);
    if (snapTime)
    {
        timeGlide.snap (target);
        snapTime = false;
    }
    timeS = timeGlide.next (target);
    const double dL = readLinear (bufL, mask, wIdx, timeS), dR = readLinear (bufR, mask, wIdx, timeS);
    const double fbRaw = loopGainNow (feedback, barBoostDb, timeS / sr);
    const double shift = static_cast<double> (next (shiftHz));
    const double pp = std::clamp (static_cast<double> (next (pingpong)) * 0.01, 0.0, 1.0);
    const double toneC = onePoleA (static_cast<double> (next (toneHz)), sr);
    const double cutR = dcPole (static_cast<double> (next (lowcutHz)), sr);

    // Loop filters
    lpL += toneC * (dL - lpL);
    lpR += toneC * (dR - lpR);
    const double fL = lpL - hxL + cutR * hyL;
    hxL = lpL;
    hyL = fL;
    const double fR = lpR - hxR + cutR * hyR;
    hxR = lpR;
    hyR = fR;

    // SSB shift on the way back in: the first repeat is unshifted, each later one a step further
    oscPh = modWrap (oscPh + shift / sr);
    const double cosW = std::cos (2.0 * pi * oscPh), sinW = std::sin (2.0 * pi * oscPh);
    const double sL = hilbert[0].shift (fL, cosW, sinW);
    const double sR = hilbert[1].shift (fR, cosW, sinW);

    // Feedback with ping-pong cross-feed, limited at -3 dBFS
    const double backL = (1.0 - pp) * sL + pp * sR, backR = (1.0 - pp) * sR + pp * sL;
    const double fb = fbRaw * limiter.gain (fbRaw * std::max (std::abs (backL), std::abs (backR)));
    const double mid = 0.5 * (xl + xr);
    bufL[static_cast<std::size_t> (wIdx)] = static_cast<float> (xl * (1.0 - pp) + mid * pp + fb * backL);
    bufR[static_cast<std::size_t> (wIdx)] = static_cast<float> (xr * (1.0 - pp) + fb * backR);
    wIdx = (wIdx + 1) & mask;
    wl = dL;
    wr = dR;
}

//==============================================================================
std::vector<ParamSpec> DubDelay::paramSpecs() const
{
    return {
        { "time_ms", "Time", 20.0f, 2000.0f, 500.0f, Taper::logarithmic, "ms", mul, 20.0f, "time" },
        delayfb::feedbackParam (63.0f),  // was 60 % linear
        delayfb::barBoostParam(),
        { "tone_hz", "Tone", 300.0f, 12000.0f, 2200.0f, Taper::logarithmic, "Hz", mul, 20.0f, "tone" },
        { "lowcut_hz", "Low cut", 20.0f, 400.0f, 120.0f, Taper::logarithmic, "Hz", mul, 20.0f, "hp" },
        { "smear", "Smear", 0.0f, 100.0f, 25.0f, Taper::linear, "%", lin, 20.0f, "" },
        { "pingpong", "Ping-pong", 0.0f, 100.0f, 50.0f, Taper::linear, "%", lin, 20.0f, "pingpong" },
        delaySendParam(),
        tempo::syncParam(),
        tempo::subdivParam(),
        smoothUpParam(),
        smoothDownParam(),
    };
}

float DubDelay::tailEstimateSeconds() const
{
    const double period = echoMsNow (timeMs, 20.0, maxSyncedMs) * 0.001;
    return echoTail (period, loopGainForTail (feedback, barBoostDb, period), 0.2);
}

void DubDelay::prepareCore()
{
    const int size = pow2AtLeast (maxSyncedMs * 0.001 * sr + 8.0);
    dlyL.assign (static_cast<std::size_t> (size), 0.0f);
    dlyR.assign (static_cast<std::size_t> (size), 0.0f);
    mask = size - 1;
    const int apSize = pow2AtLeast (0.014 * sr + 4.0);
    apL.assign (static_cast<std::size_t> (apSize), 0.0f);
    apR.assign (static_cast<std::size_t> (apSize), 0.0f);
    apMask = apSize - 1;
}

void DubDelay::resetCore() noexcept
{
    limiter.prepare (sr);
    limiter.reset();
    for (auto* b : { &dlyL, &dlyR, &apL, &apR })
        std::fill (b->begin(), b->end(), 0.0f);
    wIdx = apIdx = 0;
    started = false;
    lpL = lpR = hxL = hyL = hxR = hyR = 0.0;
}

void DubDelay::wet (double xl, double xr, double& wl, double& wr) noexcept
{
    // The read point glides (Smooth up / down) like tape, and never runs backwards or above
    // double speed (a glide faster than that is followed as fast as the tape allows)
    const double target = std::clamp (echoMs (timeMs, 20.0, maxSyncedMs) * 0.001 * sr, 4.0, static_cast<double> (mask) - 4.0);
    if (! started)
    {
        timeGlide.snap (target);
        dSlew = target;
        started = true;
    }
    dSlew += std::clamp (timeGlide.next (target) - dSlew, -1.0, 1.0);
    const auto tap = [&] (const std::vector<float>& b)
    {
        const double rd = static_cast<double> (wIdx) - dSlew + static_cast<double> (mask + 1);
        const double fl = std::floor (rd);
        const int i = static_cast<int> (fl);
        const auto at = [&] (int k) { return static_cast<double> (b[static_cast<std::size_t> (k & mask)]); };
        return cubic (rd - fl, at (i - 1), at (i), at (i + 1), at (i + 2));
    };
    const double tapL = tap (dlyL), tapR = tap (dlyR);

    // Loop filters on the tap (every repeat, the first included): darkening lowpass, low cut
    const double toneC = onePoleA (static_cast<double> (next (toneHz)), sr);
    const double cutR = 1.0 - 2.0 * pi * std::clamp (static_cast<double> (next (lowcutHz)), 10.0, sr * 0.45) / sr;
    lpL += toneC * (tapL - lpL);
    lpR += toneC * (tapR - lpR);
    const double fL = lpL - hxL + cutR * hyL;
    const double fR = lpR - hxR + cutR * hyR;
    hxL = lpL;
    hyL = fL;
    hxR = lpR;
    hyR = fR;

    // Diffusion (smear) on the way back into the line
    const double gAp = 0.72 * std::clamp (static_cast<double> (next (smear)) * 0.01, 0.0, 1.0);
    const auto allpass = [&] (std::vector<float>& b, double lenMs, double x)
    {
        const int len = static_cast<int> (std::clamp (lenMs * 0.001 * sr, 4.0, static_cast<double> (apMask) - 1.0));
        const double xd = static_cast<double> (b[static_cast<std::size_t> ((apIdx - len) & apMask)]);
        const double v = x + gAp * xd;
        b[static_cast<std::size_t> (apIdx)] = static_cast<float> (v);
        return xd - gAp * v;
    };
    const double sL = allpass (apL, 11.3, fL);
    const double sR = allpass (apR, 13.1, fR);
    apIdx = (apIdx + 1) & apMask;

    // Cross-feed (ping-pong) and write; above 50 % the input folds to mono into the left line
    const double fbRaw = loopGainNow (feedback, barBoostDb, dSlew / sr);
    const double ping = std::clamp (static_cast<double> (next (pingpong)) * 0.01, 0.0, 1.0);
    const double pingIn = std::clamp (2.0 * ping - 1.0, 0.0, 1.0);
    const double backL = sL + ping * (sR - sL), backR = sR + ping * (sL - sR);
    const double fb = fbRaw * limiter.gain (fbRaw * std::max (std::abs (backL), std::abs (backR)));
    dlyL[static_cast<std::size_t> (wIdx)] = static_cast<float> (xl + pingIn * (0.5 * (xl + xr) - xl) + backL * fb);
    dlyR[static_cast<std::size_t> (wIdx)] = static_cast<float> (xr * (1.0 - pingIn) + backR * fb);
    wIdx = (wIdx + 1) & mask;

    // The repeats only, at a fixed level (the source's at its default feedback: 0.72 x sqrt (1 - 0.6^2))
    wl = fL * dubWetLevel;
    wr = fR * dubWetLevel;
}

//==============================================================================
std::vector<ParamSpec> GrainCloud::paramSpecs() const
{
    return {
        { "time_ms", "Time", 10.0f, 2000.0f, 400.0f, Taper::logarithmic, "ms", mul, 20.0f, "time" },
        { "grain_ms", "Grain", 10.0f, 500.0f, 120.0f, Taper::logarithmic, "ms", mul, 20.0f, "" },
        { "density_hz", "Density", 1.0f, 60.0f, 20.0f, Taper::logarithmic, "Hz", mul, 20.0f, "" },
        { "pitch_st", "Pitch", -24.0f, 12.0f, 0.0f, Taper::linear, "st", lin, 20.0f, "" },
        { "detune_cents", "Detune", 0.0f, 100.0f, 15.0f, Taper::linear, "cents", lin, 20.0f, "" },
        { "reverse", "Reverse", 0.0f, 100.0f, 30.0f, Taper::linear, "%", lin, 20.0f, "" },
        { "feedback", "Feedback", 0.0f, 95.0f, 50.0f, Taper::linear, "%", lin, 20.0f, "feedback" },
        { "lowcut_hz", "Low cut", 20.0f, 600.0f, 100.0f, Taper::logarithmic, "Hz", mul, 20.0f, "hp" },
        delaySendParam(),
    };
}

float GrainCloud::tailEstimateSeconds() const
{
    const double grain = static_cast<double> (getParam (grainMs)) * 0.001;
    // Grains come from up to Time ago; the loop gain is at most Feedback / sqrt 2
    return echoTail (static_cast<double> (getParam (timeMs)) * 0.001 + grain, static_cast<double> (getParam (feedback)) * 0.01 * 0.7071, grain + 0.2);
}

void GrainCloud::prepareCore()
{
    // Time (2 s) + a reversed or pitched-up grain (up to 3 x 0.5 s) + margin
    const int size = pow2AtLeast (4.5 * sr);
    buf.assign (static_cast<std::size_t> (size), 0.0f);
    mask = size - 1;
}

void GrainCloud::resetCore() noexcept
{
    std::fill (buf.begin(), buf.end(), 0.0f);
    voices = {};
    wIdx = 0;
    sched = 1.0;
    rng = 4242.0;
    fbL = fbR = hxA = hyA = hxB = hyB = 0.0;
}

double GrainCloud::nextRand() noexcept
{
    rng = std::fmod (rng * 16807.0, 2147483647.0);
    return rng / 2147483647.0;
}

void GrainCloud::wet (double xl, double xr, double& wl, double& wr) noexcept
{
    const double bufN = static_cast<double> (mask + 1);
    const double span = static_cast<double> (next (timeMs)) * 0.001 * sr;
    const double gLen = std::clamp (static_cast<double> (next (grainMs)) * 0.001 * sr, 16.0, 0.5 * sr);
    const double dens = std::clamp (static_cast<double> (next (densityHz)), 1.0, 60.0);
    const double pitch = static_cast<double> (next (pitchSt));
    const double detune = static_cast<double> (next (detuneCents));
    const double rev = static_cast<double> (next (reversePct)) * 0.01;
    const double fb = std::clamp (static_cast<double> (next (feedback)) * 0.01, 0.0, 0.95);
    const double cutR = dcPole (static_cast<double> (next (lowcutHz)), sr);

    // Write: input + fed-back cloud through a two-pole low cut
    const double w0 = 0.5 * (xl + xr) + fb * (fbL + fbR);
    const double ha = w0 - hxA + cutR * hyA;
    hxA = w0;
    hyA = ha;
    const double hb = ha - hxB + cutR * hyB;
    hxB = ha;
    hyB = hb;
    buf[static_cast<std::size_t> (wIdx)] = static_cast<float> (hb);

    // Scheduler: jittered onsets (0.5..1.5 periods apart), a free voice if any
    sched -= dens / sr;
    if (sched <= 0.0)
    {
        sched += 0.5 + nextRand();
        auto slot = std::find_if (voices.begin(), voices.end(), [] (const Voice& v) { return ! v.on; });
        if (slot != voices.end())
        {
            const double ratio = std::exp2 ((pitch * 100.0 + (2.0 * nextRand() - 1.0) * detune) / 1200.0);
            const double dir = nextRand() < rev ? -1.0 : 1.0;
            // Never overtake the writer (pitched up), never run off the buffer (reversed)
            const double minD = dir > 0.0 && ratio > 1.0 ? (ratio - 1.0) * gLen + 2.0 : 2.0;
            const double maxD = bufN - 4.0 - (1.0 + ratio) * gLen;
            const double d0 = std::clamp (minD + nextRand() * span, minD, maxD);
            double p = static_cast<double> (wIdx) - d0;
            if (p < 0.0)
                p += bufN;
            const double pan = nextRand();
            *slot = { true, p, dir * ratio, 0.0, gLen, std::cos (0.5 * pi * pan), std::sin (0.5 * pi * pan) };
        }
    }

    // Play the active grains
    double cloudL = 0.0, cloudR = 0.0, winSum = 0.0;
    for (auto& v : voices)
    {
        if (! v.on)
            continue;
        const double fl = std::floor (v.pos);
        const int i = static_cast<int> (fl);
        const double a = static_cast<double> (buf[static_cast<std::size_t> (i & mask)]);
        const double b = static_cast<double> (buf[static_cast<std::size_t> ((i + 1) & mask)]);
        const double s = a + (v.pos - fl) * (b - a);
        const double win = 0.5 - 0.5 * std::cos (2.0 * pi * v.age / v.len);
        cloudL += s * win * v.panL;
        cloudR += s * win * v.panR;
        winSum += win;
        v.pos += v.inc;
        if (v.pos >= bufN)
            v.pos -= bufN;
        else if (v.pos < 0.0)
            v.pos += bufN;
        v.age += 1.0;
        if (v.age >= v.len)
            v.on = false;
    }
    wIdx = (wIdx + 1) & mask;

    // Level: overlapping uncorrelated grains add as sqrt (N); the feedback by the window sum
    const double norm = 2.4 / std::sqrt (std::clamp (dens * gLen / sr, 2.4, 16.0));
    const double fbN = 1.0 / (1.4142136 * std::max (1.0, winSum));
    fbL = cloudL * fbN;
    fbR = cloudR * fbN;
    wl = cloudL * norm;
    wr = cloudR * norm;
}

} // namespace tubarig
