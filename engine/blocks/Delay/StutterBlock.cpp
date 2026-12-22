// SPDX-License-Identifier: GPL-2.0-or-later
#include "StutterBlock.h"

#include "engine/core/Subdivision.h"

#include <algorithm>
#include <cmath>

namespace tubarig
{

namespace
{
constexpr double pi = 3.141592653589793;
constexpr double sqrt2 = 1.4142135623730951;

/** smootheststep: zero 1st, 2nd and 3rd derivatives at both ends. */
using rnbo::smoothstep3;

std::int64_t pow2AtLeast (double n)
{
    std::int64_t size = 1;
    while (static_cast<double> (size) < n)
        size <<= 1;
    return size;
}

/** Staircase steps per cycle, by the subdivision's family. */
int stairSteps (int subdivIndex) noexcept
{
    switch (subdivisions[clampSubdivision (subdivIndex)].family)
    {
        case SubdivisionFamily::straight: return 8;
        case SubdivisionFamily::triplet: return 6;
        case SubdivisionFamily::dotted: return 4;
        case SubdivisionFamily::quintuplet: return 5;
    }
    return 8;
}

ParamSpec toggleParam (const char* id, const char* name, float def, const char* role)
{
    return { id, name, 0.0f, 1.0f, def, Taper::toggle, "", SmoothMode::none, 20.0f, role };
}

ParamSpec percentParam (const char* id, const char* name, float lo, float def, const char* role)
{
    return { id, name, lo, 100.0f, def, Taper::linear, "%", SmoothMode::none, 20.0f, role };
}
} // namespace

BlockInfo StutterBlock::info() const
{
    BlockInfo b;
    b.type = "Stutter";
    b.variant = "";
    b.inputs = { { "in", PortSpec::autoChannels }, PortSpec::modulation ("mod") };
    b.outputs = { { "dry", 2 }, { "stutter", 2 }, PortSpec::modulation ("mod dry"), PortSpec::modulation ("mod wet") };
    b.dryWetOutputs = true;
    b.modLane = true;
    ParamSpec dry { "dry_mode", "Dry mode", 0.0f, 1.0f, 0.0f, Taper::integer, "", SmoothMode::none, 20.0f, "dry_mode" };
    dry.choices = "Gated|Thru";
    b.params = {
        toggleParam ("active", "Active", 0.0f, "active"),
        tempo::subdivParam (5),  // 1/8
        toggleParam ("reverse", "Reverse", 0.0f, "reverse"),
        percentParam ("accel", "Accel", -100.0f, 0.0f, "accel"),
        percentParam ("relock", "Re-lock", 0.0f, relock::defaultPct, "relock"),
        percentParam ("autopan", "Autopan", 0.0f, 0.0f, "width"),
        dry,
        { "wet_db", "Wet level", -24.0f, 3.0f, -2.0f, Taper::decibels, "dB", SmoothMode::none, 20.0f, "wet_level" },
        { "window_ms", "Window", 1.0f, 42.0f, 16.0f, Taper::linear, "ms", SmoothMode::none, 20.0f, "window" },
        toggleParam ("bandpass", "Bandpass", 1.0f, "bandpass"),
        toggleParam ("scatter", "Scatter", 0.0f, "scatter"),
        percentParam ("offset", "Offset", 0.0f, 0.0f, "offset"),
        percentParam ("accel_dip", "Accel dip", 0.0f, 50.0f, "accel_dip"),
        toggleParam ("staircase_latch", "Stair latch", 0.0f, "stair_latch"),
        percentParam ("staircase", "Staircase", 0.0f, 0.0f, "staircase"),
    };
    b.tailPolicy = TailPolicy::ringOut;
    b.latencyMeasurable = false;
    return b;
}

void StutterBlock::prepare (double sampleRate, int)
{
    sr = sampleRate;
    allocLen = static_cast<std::int64_t> (std::ceil (bufferSeconds * sr)) + 16;
    bufL.assign (static_cast<std::size_t> (allocLen), 0.0f);
    bufR.assign (static_cast<std::size_t> (allocLen), 0.0f);
    lane.prepare (static_cast<std::size_t> (allocLen));

    const auto ringSize = pow2AtLeast (std::ceil (0.020 * sr) + 2.0);
    deltaRing.assign (static_cast<std::size_t> (ringSize), 0.0f);
    deltaMask = ringSize - 1;
    delayStep = 1.0 / std::max (1.0, scatterRampSeconds * sr);

    const double ramp = rampSeconds * sr;
    for (auto* s : { &baseRate, &effRate, &panDepth })
        s->setTimes (ramp, ramp);
    loopGain.setSamples (0.010 * sr);
    enableRamp.setTimes (enableSeconds * sr, enableSeconds * sr);
    stairDepth.setSamples (0.010 * sr);
    wetGain.setSamples (0.010 * sr);
    holdSamples = std::max (1L, std::lround (relock::holdSeconds * sr));

    offsetSmooth.prepare (sr, 150.0f);
    for (auto* s : { &windowSmooth, &dipSmooth, &gatedSmooth, &bandpassMix })
        s->prepare (sr, 20.0f);
    hpCoeffs.set (hpHz, sr, hpDamping);
    lpCoeffs.set (std::min (lpHz, 0.45 * sr), sr, lpDamping);

    reset();
}

void StutterBlock::prepareInput (int port)
{
    if (port == 1)
        lane.allocate();
}

void StutterBlock::reset() noexcept
{
    std::fill (bufL.begin(), bufL.end(), 0.0f);
    std::fill (bufR.begin(), bufR.end(), 0.0f);
    if (float* mod = lane.get())
        std::fill_n (mod, allocLen, 0.0f);
    std::fill (deltaRing.begin(), deltaRing.end(), 0.0f);
    deltaPos = 0;
    delayFrom = delayTo = getParam (scatter) >= 0.5f ? std::lround (scatterSeconds * sr) : 0;
    delayMix = 1.0;
    writeIdx = 0;
    prevWrapGate = true;
    frozen = false;

    baseRate.reset (1.0);
    effRate.reset (1.0);
    loopGain.reset (0.0);
    holdTimer = holdSamples;
    unlocked = snapReady = false;
    u = lastError = 0.0;
    prevGrainGate = true;
    panSecond = false;
    reversed = false;

    wasOn = false;
    stairStep = 0;
    stairPeak = 0.0;
    stairDepth.reset (0.0);

    muteRamp = 0.0;
    latchedEnable = 0.0;
    enableRamp.reset (0.0);
    panDepth.reset (static_cast<double> (getParam (autopan)) * 0.01);
    wetGain.reset (static_cast<double> (dbToGain (getParam (wetDb))));
    offsetSmooth.reset (getParam (offset));
    windowSmooth.reset (getParam (windowMs));
    dipSmooth.reset (getParam (accelDip));
    gatedSmooth.reset (getParam (dryMode) < 0.5f ? 1.0f : 0.0f);
    bandpassMix.reset (getParam (bandpass) >= 0.5f ? 1.0f : 0.0f);
    for (auto& f : hp)
        f.reset();
    for (auto& f : lp)
        f.reset();

    started = false;
    beats.reset();
}

float StutterBlock::tailEstimateSeconds() const
{
    // After a release the playing grain finishes (at most twice the subdivision while a
    // decel eases off), then the wet fades over 20.8 ms
    const auto t = tempoMemo.context();
    const double len = subdivisionSeconds (static_cast<int> (getParam (subdiv)), std::max (minBpm, t.bpm), t.beatsPerBar);
    return static_cast<float> (std::min (12.0, 2.0 * len + 0.1));
}

double StutterBlock::readBuffer (const float* buf, double idx, std::int64_t len) const noexcept
{
    // RNBO's fastcubicinterp (peek~ @interp 6), neighbours wrapped over the half note
    const double whole = std::floor (idx);
    const double a = idx - whole;
    const auto k = static_cast<std::int64_t> (whole);
    const auto at = [&] (std::int64_t j)
    {
        j %= len;
        if (j < 0)
            j += len;
        return static_cast<double> (buf[j]);
    };
    const double w = at (k - 1), x = at (k), y = at (k + 1), z = at (k + 2);
    const double f0 = z - y - w + x;
    const double f1 = w - x - f0;
    const double f2 = y - w;
    return ((f0 * a + f1) * a + f2) * a + x;
}

void StutterBlock::process (AudioPorts& audio, ControlPorts& control, int n) noexcept
{
    const auto& t = *control.tempo;
    tempoMemo.store (t);
    beats.begin (t, sr, n);
    const double bpb = beats.beatsPerBar();
    const double bpm = std::max (minBpm, t.bpm);
    const double halfLen = 120.0 / bpm * sr;  // a half note, in samples
    const auto halfLenInt = std::clamp (static_cast<std::int64_t> (std::floor (halfLen)), std::int64_t { 2 }, allocLen);
    const double halfNoteMs = 120000.0 / bpm;

    const ChannelBuffer* in = audio.numInputs > 0 ? audio.inputs[0] : nullptr;
    const float* inL = in != nullptr ? in->channel (0) : nullptr;
    const float* inR = in != nullptr ? in->channel (std::min (1, in->getNumChannels() - 1)) : nullptr;
    auto* wetPort = audio.outputs[audio.numOutputs > 1 ? 1 : 0];
    float* wetL = wetPort->channel (0);
    float* wetR = wetPort->channel (1);
    float* dryL = audio.numOutputs > 1 ? audio.outputs[0]->channel (0) : nullptr;
    float* dryR = audio.numOutputs > 1 ? audio.outputs[0]->channel (1) : nullptr;

    // The modulation lane (null until `mod` is wired: its outlets are then 0)
    float* const mod = lane.get();
    const float* modIn = audio.numInputs > 1 ? audio.inputs[1]->channel (0) : nullptr;
    float* modDry = mod != nullptr && audio.numOutputs > 3 ? audio.outputs[2]->channel (0) : nullptr;
    float* modWet = mod != nullptr && audio.numOutputs > 3 ? audio.outputs[3]->channel (0) : nullptr;
    if (mod == nullptr && audio.numOutputs > 3)
    {
        audio.outputs[2]->clear (n);
        audio.outputs[3]->clear (n);
    }

    // Block-rate controls. Bypass releases it (a ring-out bypass then hears the grain finish)
    const bool on = getParam (active) >= 0.5f && getParam (numBlockParams() + bypass) < 0.5f;
    const double aRaw = on ? 0.5 - 0.5 * static_cast<double> (getParam (accel)) * 0.01 : 0.5;
    const double a = std::round (aRaw * 1000.0) * 0.001;
    const bool noAccel = std::abs (a - 0.5) < 1.0e-6;
    const bool scatterOn = getParam (scatter) >= 0.5f;
    const bool freezeRequest = on && ! (scatterOn && noAccel);
    const int reqSubdiv = clampSubdivision (static_cast<int> (getParam (subdiv)));
    const bool reqReverse = getParam (reverse) >= 0.5f;

    if (on != wasOn)
    {
        stairPeak = 0.0;
        stairStep = 0;
        wasOn = on;
    }
    const double aUp = std::clamp (1.0 - 2.0 * aRaw, 0.0, 1.0);
    stairPeak = std::max (stairPeak, aUp);
    const double stairTarget = (getParam (staircaseLatch) >= 0.5f ? stairPeak : aUp) * static_cast<double> (getParam (staircase)) * 0.01;
    const double panTarget = static_cast<double> (getParam (autopan)) * 0.01;
    const double wetTarget = static_cast<double> (dbToGain (getParam (wetDb)));
    offsetSmooth.setTarget (getParam (offset));
    windowSmooth.setTarget (getParam (windowMs));
    dipSmooth.setTarget (getParam (accelDip));
    gatedSmooth.setTarget (getParam (dryMode) < 0.5f ? 1.0f : 0.0f);
    bandpassMix.setTarget (getParam (bandpass) >= 0.5f ? 1.0f : 0.0f);

    // The re-lock loop at the grain rate (the subdivision playing)
    relock::Loop loop;
    loop.set (std::max (1.0e-4, activeBeats * 60.0 / bpm), static_cast<double> (getParam (Param::relock)), sr);

    const std::int64_t delayTarget = scatterOn ? std::lround (scatterSeconds * sr) : 0;
    if (delayTarget != delayTo)
    {
        delayFrom = delayMix >= 0.5 ? delayTo : delayFrom;
        delayTo = delayTarget;
        delayMix = 0.0;
    }

    for (int i = 0; i < n; ++i)
    {
        const double b = beats.beatAt (static_cast<double> (i));
        // Offset: the grain clock runs up to 5 % of a bar ahead of the beat while the half-note
        // capture stays on it, so every repeat (cut and material alike) plays that much earlier
        const double offBeats = 0.05 * static_cast<double> (offsetSmooth.next()) * 0.01 * bpb;
        if (! started)
        {
            activeSubdiv = reqSubdiv;
            activeBeats = subdivisionBeats (activeSubdiv, bpb);
            reversed = reqReverse;
            prevBeat = b;
            prevPhiHalf = tempo::frac (b * 0.5);
            writeIdx = static_cast<std::int64_t> (std::floor (prevPhiHalf * halfLen)) - 1;
            phiStutter = prevPhiRef = tempo::frac ((b + offBeats) / activeBeats);
            started = true;
        }
        const double xl = inL != nullptr ? static_cast<double> (inL[i]) : 0.0;
        const double xr = inR != nullptr ? static_cast<double> (inR[i]) : 0.0;
        const float xm = mod != nullptr && modIn != nullptr ? clampMod (modIn[i]) : 0.0f;

        // The half-note write clock: restarts one sample after each half-note line (scatter:
        // 10.67 ms later), where it also latches the freeze
        const double phiHalf = tempo::frac (b * 0.5);
        deltaRing[static_cast<std::size_t> (deltaPos & deltaMask)] = static_cast<float> (phiHalf - prevPhiHalf);
        prevPhiHalf = phiHalf;
        const auto tap = [&] (std::int64_t d) { return static_cast<double> (deltaRing[static_cast<std::size_t> ((deltaPos - d) & deltaMask)]); };
        const double delayedDelta = delayMix >= 1.0 ? tap (delayTo) : tap (delayFrom) + (tap (delayTo) - tap (delayFrom)) * delayMix;
        delayMix = std::min (1.0, delayMix + delayStep);
        ++deltaPos;
        const bool wrapGate = delayedDelta > -0.5;
        if (! wrapGate || ++writeIdx >= halfLenInt)
            writeIdx = 0;
        if (wrapGate && ! prevWrapGate)
            frozen = freezeRequest;
        prevWrapGate = wrapGate;
        if (! frozen && writeIdx >= 0 && writeIdx < allocLen)
        {
            bufL[static_cast<std::size_t> (writeIdx)] = static_cast<float> (xl);
            bufR[static_cast<std::size_t> (writeIdx)] = static_cast<float> (xr);
            if (mod != nullptr)
                mod[writeIdx] = xm;
        }

        // The grain rate: accel's quadratic map (35 ms ceiling, an octave down at -100 %)
        double sWhole = activeBeats / 4.0;
        double subdivMs = std::max (1.0e-3, activeBeats * 60000.0 / bpm);
        const double mMin = sWhole < 0.0175 ? 0.8333333333333334 : std::min (1.0, 35.0 / subdivMs);
        const double mBaseTarget = noAccel ? 1.0 : (a < 0.5 ? mMin + 4.0 * a * a * (1.0 - mMin) : 1.0 + (2.0 * a - 1.0) * (2.0 * a - 1.0));
        const double mBase = baseRate.process (mBaseTarget);

        double dRef = (b - prevBeat) / activeBeats;
        dRef -= std::round (dRef);
        prevBeat = b;
        const double phiRef = tempo::frac ((b + offBeats) / activeBeats);
        const double prevPhi = phiStutter;

        // ... and the re-lock loop (as LFO JB's), 200 ms after accel returns to 0 %
        double mEff = 1.0;  // the grain length's multiplier (1 / speed)
        if (! noAccel)
        {
            // Accelerating / decelerating: free-running at the accel speed
            if (holdTimer >= holdSamples)
                effRate.reset (1.0 / (1.0 + u));  // from the loop's speed (or the grid's): no step
            unlocked = true;
            snapReady = false;
            holdTimer = 0;
            loopGain.reset (0.0);
            mEff = std::max (1.0e-6, effRate.process (mBase));
            u = 1.0 / mEff - 1.0;
            phiStutter = tempo::frac (phiStutter + dRef / mEff);
        }
        else if (unlocked && holdTimer < holdSamples)
        {
            // Back at 0 %: the tempo's speed (the rate ramps), held 200 ms off the grid
            ++holdTimer;
            mEff = std::max (1.0e-6, effRate.process (mBase));
            u = std::clamp (1.0 / mEff - 1.0, relock::minSpeed - 1.0, relock::maxSpeed - 1.0);
            phiStutter = tempo::frac (phiStutter + dRef / mEff);
        }
        else if (unlocked)
        {
            // The loop pulls the grains back onto the grid; once close, the next wrap snaps
            const double g = loopGain.process (1.0);
            phiStutter = tempo::frac (phiStutter + dRef * (1.0 + u));
            double err = phiStutter - phiRef;
            err -= std::round (err);
            u = loop.step (u, err, g);
            mEff = 1.0 / (1.0 + u);
            snapReady = snapReady || relock::Loop::canSnap (g, err, u);
            // Close enough: snap where the grain and the grid have both crossed the line (the
            // window is closed there). If the grid crosses first, the snap is this grain's wrap
            const bool phiWrapped = phiStutter - prevPhi < -0.5, refWrapped = phiRef - prevPhiRef < -0.5;
            if (snapReady && (phiWrapped || refWrapped) && phiRef < 0.5)
            {
                unlocked = snapReady = false;
                phiStutter = phiRef;
                u = 0.0;
                loopGain.reset (0.0);
                effRate.reset (1.0);
            }
        }
        else
        {
            // On the grid
            phiStutter = phiRef;
            u = 0.0;
            holdTimer = holdSamples;
            loopGain.reset (0.0);
            effRate.reset (1.0);
        }
        const double dPhi = phiStutter - prevPhi;

        // Grain wrap: latch the subdivision (muting the change over the window), reverse, the
        // staircase step and the pan side
        if (dPhi < -0.5)
        {
            const double newBeats = subdivisionBeats (reqSubdiv, bpb);
            const bool newLength = newBeats != activeBeats;
            if (newLength)
                muteRamp = 1.0;
            activeSubdiv = reqSubdiv;
            activeBeats = newBeats;
            sWhole = activeBeats / 4.0;
            subdivMs = std::max (1.0e-3, activeBeats * 60000.0 / bpm);
            reversed = reqReverse;
            panSecond = ! panSecond;
            if (on)
                stairStep = (stairStep + 1) % stairSteps (activeSubdiv);
            // A new subdivision at accel 0 % while re-locking: snap onto the grid here (muted)
            if (noAccel && unlocked && newLength)
            {
                unlocked = snapReady = false;
                u = 0.0;
                loopGain.reset (0.0);
                effRate.reset (1.0);
            }
            if (! unlocked)
                phiStutter = tempo::frac ((b + offBeats) / activeBeats);
        }
        prevPhiRef = tempo::frac ((b + offBeats) / activeBeats);
        lastError = phiStutter - prevPhiRef;
        lastError -= std::round (lastError);

        // The enable latches one sample after a grain wrap
        const bool grainGate = dPhi > -0.5;
        if (grainGate && ! prevGrainGate)
            latchedEnable = on ? 1.0 : 0.0;
        prevGrainGate = grainGate;
        const double eWet = smoothstep3 (enableRamp.process (latchedEnable));

        const double windowNow = static_cast<double> (windowSmooth.next());
        const double dip = 1.0 - 0.9 * static_cast<double> (dipSmooth.next()) * 0.01 * (1.0 - std::clamp (mEff, 0.0, 1.0));
        const double depth = stairDepth.process (stairTarget);
        const double aPan = panDepth.process (panTarget);
        const double gWet = wetGain.process (wetTarget);
        const double bpMix = smoothstep3 (static_cast<double> (bandpassMix.next()));
        const double dryGain = 1.0 - smoothstep3 (static_cast<double> (gatedSmooth.next())) * eWet;  // S-curve: no slope corners
        const double muteNow = muteRamp;
        muteRamp = std::max (0.0, muteRamp - 1.0 / std::max (1.0, windowNow * 0.001 * sr));

        if (dryL != nullptr)
        {
            dryL[i] = static_cast<float> (xl * dryGain);
            dryR[i] = static_cast<float> (xr * dryGain);
        }
        if (modDry != nullptr)
            modDry[i] = xm * static_cast<float> (dryGain);

        if (eWet <= 0.0 && latchedEnable <= 0.0)
        {
            // Silent: no read, the band-pass starts clean next time
            wetL[i] = wetR[i] = 0.0f;
            if (modWet != nullptr)
                modWet[i] = 0.0f;
            for (auto& f : hp)
                f.reset();
            for (auto& f : lp)
                f.reset();
            continue;
        }

        // Read position in the half note: the first `subdiv` (or all of it), plus the staircase
        const double wSub = std::clamp ((0.5 - sWhole) / (0.5 - 0.03125), 0.0, 1.0);
        const double pStair = static_cast<double> (stairStep) * std::clamp (sWhole / 4.0, 0.0, 0.25) * wSub * depth;
        const double phiDir = reversed ? 1.0 - phiStutter : phiStutter;
        const double posRaw = phiDir * activeBeats * 0.5 + pStair;
        const double idx = std::clamp (posRaw, 0.0, 1.0) * halfLen;
        const double sL = readBuffer (bufL.data(), idx, halfLenInt);
        const double sR = readBuffer (bufR.data(), idx, halfLenInt);

        // The grain window: a trapezoid of the window's share of the subdivision (with a ceiling
        // on short grains), the subdivision-change mute, and (a TubaRig addition) a fade where the
        // read would run past the half note's end and hold its last sample
        const double r = windowNow / subdivMs;
        const double uw = std::clamp (r, 0.0, 0.5);
        double trap = 1.0;
        if (uw > 0.0 && phiStutter < uw)
            trap = phiStutter / uw;
        else if (uw > 0.0 && phiStutter > 1.0 - uw)
            trap = 1.0 - (phiStutter - (1.0 - uw)) / uw;
        const double ceiling = 1.0 - std::clamp (r - 0.5, 0.0, 0.7);
        const double edge = std::clamp ((1.0 - posRaw) / std::max (1.0e-6, windowNow / halfNoteMs), 0.0, 1.0);
        const double m = std::clamp (std::max ({ 1.0 - ceiling * trap, muteNow, 1.0 - edge }), 0.0, 1.0);
        const double win = std::cos (0.5 * pi * smoothstep3 (m));
        const double gl = sL * win, gr = sR * win;
        if (modWet != nullptr)
            modWet[i] = clampMod (static_cast<float> (readBuffer (mod, idx, halfLenInt) * win * eWet));

        // The band-pass (kept running while on, so a toggle crossfades)
        const double bl = lp[0].tick (hp[0].tick (gl, hpCoeffs).hp, lpCoeffs).lp;
        const double br = lp[1].tick (hp[1].tick (gr, hpCoeffs).hp, lpCoeffs).lp;
        const double yl = gl + (bl - gl) * bpMix;
        const double yr = gr + (br - gr) * bpMix;

        // Equal-power autopan over two grains
        const double phiPan = 0.5 * (phiStutter + (panSecond ? 1.0 : 0.0));
        const double s = smoothstep3 (0.5 - 0.5 * aPan * std::sin (2.0 * pi * phiPan));
        const double common = dip * eWet * gWet;
        wetL[i] = static_cast<float> (yl * common * sqrt2 * std::sin (0.5 * pi * s));
        wetR[i] = static_cast<float> (yr * common * sqrt2 * std::cos (0.5 * pi * s));
    }
}

} // namespace tubarig
