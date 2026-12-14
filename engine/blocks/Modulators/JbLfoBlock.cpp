// SPDX-License-Identifier: GPL-2.0-or-later
#include "JbLfoBlock.h"

#include <algorithm>
#include <cmath>

namespace tubarig
{

namespace
{
constexpr double twoPi = 6.283185307179586;

// Times from the RNBO patches' sample counts at 48 kHz, as seconds (rate-independent)
constexpr double pllHoldSeconds = 0.200;        // LFO_PLL: delay 200
constexpr double pllGainSlideSeconds = 0.010;   // slide~ 480 480
constexpr double effRateRampSeconds = 0.075;    // rampsmooth~ 3600 3600
constexpr double flipRampSeconds = 0.001;       // rampsmooth~ 48 48
constexpr double paramSlideSeconds = 0.010;     // slide~ 480 480 (shape, tri-square, pow, swing)
constexpr float phaseSmoothMs = 20.0f;

constexpr double fastestPeriod = 0.084, slowestPeriod = 8.0;  // Accel +100 % / -100 %
constexpr double minSpeed = 0.5, maxSpeed = 2.0;              // the PLL's correction limit
constexpr double snapError = 2.0e-3, snapSpeed = 0.01;        // re-lock snap
} // namespace

//==============================================================================
BlockInfo JbLfoBlock::info() const
{
    BlockInfo b;
    b.type = "LFO";
    b.variant = "JB";
    b.outputs = { PortSpec::modulation ("out") };
    const auto none = SmoothMode::none;
    b.params = {
        tempo::subdivParam(),
        { "accel", "Accel", -100.0f, 100.0f, 0.0f, Taper::linear, "%", none, 20.0f, "accel" },
        { "relock", "Re-lock", 0.0f, 100.0f, 40.0f, Taper::linear, "%", none, 20.0f, "relock" },
        { "morph", "Shape", -100.0f, 100.0f, 0.0f, Taper::linear, "%", none, 20.0f, "tri_morph" },
        { "tri_square", "Tri-Square", 0.0f, 100.0f, 0.0f, Taper::linear, "%", none, 20.0f, "tri_square" },
        { "pow", "Pow", -100.0f, 100.0f, 0.0f, Taper::linear, "%", none, 20.0f, "pow" },
        { "phase", "Phase", 0.0f, 360.0f, 0.0f, Taper::linear, "deg", none, 20.0f, "phase" },
        { "phase_180", "180 Flip", 0.0f, 1.0f, 0.0f, Taper::toggle, "", none, 20.0f, "phase_180" },
        { "retrigger", "Retrigger", 0.0f, 2.0f, 0.0f, Taper::integer, "", none, 20.0f, "retrigger" },
        tempo::retrigGridParam(),
        { "swing", "Swing", 0.0f, 100.0f, 0.0f, Taper::linear, "%", none, 20.0f, "swing" },
        { "swing_subdiv", "Swing subdiv", 0.0f, 3.0f, 2.0f, Taper::integer, "", none, 20.0f, "swing_subdiv" },
        { "smooth", "Smooth", 0.0f, 100.0f, 25.0f, Taper::linear, "%", none, 20.0f, "smooth" },
    };
    b.params[swingSubdiv].choices = "1 bar|1/2|1/4|1/8";
    b.params[retrigger].choices = "Off|Every|Once";
    b.tailPolicy = TailPolicy::crossfade;
    return b;
}

void JbLfoBlock::prepare (double sampleRate, int)
{
    sr = sampleRate;
    holdSamples = static_cast<long> (std::lround (pllHoldSeconds * sr));
    gainSlide.setSamples (pllGainSlideSeconds * sr);
    for (auto* s : { &shapeSlide, &triSqSlide, &powSlide, &swingSlide })
        s->setSamples (paramSlideSeconds * sr);
    effRate.setTimes (effRateRampSeconds * sr, effRateRampSeconds * sr);
    flipRamp.setTimes (flipRampSeconds * sr, flipRampSeconds * sr);
    phaseSmooth.prepare (sr, phaseSmoothMs);
    output.prepare (sr);
    reset();
}

void JbLfoBlock::reset() noexcept
{
    beats.reset();
    started = unlocked = false;
    lastGen = 0;
    phi = prevWarped = u = lastError = anchor = 0.0;
    retrigLines.reset (std::clamp (static_cast<int> (getParam (retrigger)), 0, 2));
    holdTimer = holdSamples;
    lastSubdiv = lastSwingSubdiv = -1;
    lastFlip = getParam (phase180) >= 0.5f;

    const double s = std::clamp (static_cast<double> (getParam (morph)) * 0.01, -1.0, 1.0);
    const double ts = std::clamp (static_cast<double> (getParam (triSquare)) * 0.01, 0.0, 1.0);
    const double pw = std::clamp (static_cast<double> (getParam (pow)) * 0.01, -1.0, 1.0);
    shapeSlide.reset (s);
    triSqSlide.reset (ts);
    powSlide.reset (pw);
    swingSlide.reset (0.5 + 0.25 * std::clamp (static_cast<double> (getParam (swing)) * 0.01, 0.0, 1.0));
    gainSlide.reset (0.0);
    effRate.reset (1.0);
    flipRamp.reset (lastFlip ? 1.0 : 0.0);
    phaseSmooth.reset (getParam (phase) / 360.0f);
    output.setSmooth (static_cast<double> (getParam (smooth)));
    output.reset (evalWave (tempo::frac (static_cast<double> (phaseSmooth.getCurrent()) + (lastFlip ? 0.5 : 0.0)), s, ts, pw));
}

//==============================================================================
double JbLfoBlock::evalWave (double phi, double shapeNorm, double triSqNorm, double powNorm) noexcept
{
    const double s = std::clamp (shapeNorm, -1.0, 1.0);
    const double ts = std::clamp (triSqNorm, 0.0, 1.0);
    const double pw = std::clamp (powNorm, -1.0, 1.0);

    const double rise = 0.5 + 0.45 * s;                    // the rising part of the cycle
    const double invTs = std::clamp (1.0 - ts, 0.01, 1.0);  // the clip's gain is 1 / invTs
    const double expVal = std::exp2 (2.0 * pw);             // Pow: 0.25 .. 4
    const double k = s <= 0.0 ? 2.0 / 3.0 : 2.0 / 3.0 + s / 3.0;  // the level the beat lands on

    // Closed-form offset: the rising edge reaches k (after curve and clip) at phi = 0
    const double uTarget = std::clamp (0.5 + (k - 0.5) * invTs, 0.0, 1.0);
    const double qBeat = std::pow (uTarget, 1.0 / expVal) * rise;

    const double q = tempo::frac (phi + qBeat);
    const double tri = q < rise ? q / rise : (1.0 - q) / (1.0 - rise);
    const double curved = std::pow (std::clamp (tri, 0.0, 1.0), expVal);
    return std::clamp (0.5 + (curved - 0.5) / invTs, 0.0, 1.0);
}

double JbLfoBlock::swingWarp (double b, double span, double mid) noexcept
{
    if (span <= 0.0)
        return b;
    mid = std::clamp (mid, 0.05, 0.95);
    const double start = std::floor (b / span) * span;
    const double a = (b - start) / span;
    const double warped = a < mid ? 0.5 * a / mid : 0.5 + 0.5 * (a - mid) / (1.0 - mid);
    return start + warped * span;
}

double JbLfoBlock::accelMultiplier (double accelPct, double subdivSec) noexcept
{
    if (std::abs (accelPct) < 0.05)
        return 1.0;
    subdivSec = std::max (1.0e-4, subdivSec);
    const double a = 0.5 - 0.5 * std::clamp (accelPct, -100.0, 100.0) * 0.01;
    if (a < 0.5)
    {
        const double mMin = std::min (1.0, fastestPeriod / subdivSec);
        const double t = 2.0 * a;
        return mMin + (1.0 - mMin) * t * t;  // LFO_PLL: scale 0 0.5 mMin 1 2
    }
    const double mMax = std::max (1.0, slowestPeriod / subdivSec);
    const double t = 2.0 * a - 1.0;
    return 1.0 + (mMax - 1.0) * t * t * t * t;  // scale 0.5 1 1 mMax 4
}

double JbLfoBlock::spanBeats (int index, double beatsPerBar) noexcept
{
    switch (index)
    {
        case 0: return beatsPerBar;
        case 1: return 2.0;
        case 3: return 0.5;
        default: return 1.0;
    }
}

//==============================================================================
void JbLfoBlock::process (AudioPorts& audio, ControlPorts& control, int n) noexcept
{
    if (audio.numOutputs == 0)
        return;
    const auto& t = *control.tempo;
    beats.begin (t, sr, n);
    const double bpb = beats.beatsPerBar();
    const double bpm = std::max (20.0, t.bpm);
    const int sub = clampSubdivision (static_cast<int> (getParam (subdiv)));
    const double subdivBeats = std::max (1.0e-6, subdivisionBeats (sub, bpb));
    const double subdivSec = std::max (1.0e-4, subdivBeats * 60.0 / bpm);

    const double accelPct = static_cast<double> (getParam (accel));
    const bool noAccel = std::abs (accelPct) < 0.05;
    const double mBase = accelMultiplier (accelPct, subdivSec);

    // The re-lock loop: err'' + 2 zeta w err' + w^2 err = 0, with err' = f u (u: the speed
    // offset, f: the LFO's rate), so u' = -(w^2 / f) err - 2 zeta w u
    const double fLfo = 1.0 / subdivSec;
    const double omega = twoPi * std::clamp (0.5 * fLfo, 0.2, 2.0);
    const double kErr = omega * omega / fLfo;
    const double kDamp = 2.0 * relockDamping (static_cast<double> (getParam (relock))) * omega;
    const double dt = 1.0 / sr;

    const int swSub = std::clamp (static_cast<int> (getParam (swingSubdiv)), 0, 3);
    const double span = spanBeats (swSub, bpb);
    const bool flipOn = getParam (phase180) >= 0.5f;

    output.setSmooth (static_cast<double> (getParam (smooth)));
    const bool subdivChanged = started && sub != lastSubdiv;
    if (subdivChanged || (started && (swSub != lastSwingSubdiv || flipOn != lastFlip)))
        output.trigger();
    if (subdivChanged && noAccel && unlocked)
        unlocked = false;  // re-locking: snap straight onto the new grid
    lastSubdiv = sub;
    lastSwingSubdiv = swSub;
    lastFlip = flipOn;

    const double shapeTarget = std::clamp (static_cast<double> (getParam (morph)) * 0.01, -1.0, 1.0);
    const double triSqTarget = std::clamp (static_cast<double> (getParam (triSquare)) * 0.01, 0.0, 1.0);
    const double powTarget = std::clamp (static_cast<double> (getParam (pow)) * 0.01, -1.0, 1.0);
    const double midTarget = 0.5 + 0.25 * std::clamp (static_cast<double> (getParam (swing)) * 0.01, 0.0, 1.0);
    phaseSmooth.setTarget (getParam (phase) / 360.0f);

    // Retrigger: the grid restarts on a line (a start or transport jump puts it back on beat 0)
    if (! started || t.generation != lastGen)
        anchor = 0.0;
    double lineBeat = 0.0;
    const int lineAt = retrigLines.find (beats, std::clamp (static_cast<int> (getParam (retrigger)), 0, 2),
                                         std::clamp (static_cast<int> (getParam (retrigGrid)), 0, 2), n, lineBeat);

    float* o = audio.outputs[0]->channel (0);
    for (int i = 0; i < n; ++i)
    {
        const double b = beats.beatAt (static_cast<double> (i));
        const double mid = swingSlide.process (midTarget);
        const double warped = swingWarp (b, span, mid);
        const bool retrig = i == lineAt;
        if (retrig)
            anchor = swingWarp (lineBeat, span, mid);
        const double phiRef = tempo::frac ((warped - anchor) / subdivBeats);
        if (retrig && started && t.generation == lastGen)
        {
            output.trigger();
            if (noAccel)
                unlocked = false;  // on the grid, or re-locking: straight onto the new grid
            else
                phi = phiRef;  // accelerating: the cycle restarts and runs on
        }

        bool first = false;
        if (! started || t.generation != lastGen)
        {
            // Start, or a transport jump: on the grid
            first = ! started;
            if (started)
                output.trigger();
            phi = phiRef;
            prevWarped = warped;
            unlocked = false;
            holdTimer = holdSamples;
            u = 0.0;
            gainSlide.reset (0.0);
            effRate.reset (1.0);
            lastGen = t.generation;
            started = true;
        }

        double dRef = (warped - prevWarped) / subdivBeats;
        dRef -= std::round (dRef);
        prevWarped = warped;

        if (! noAccel)
        {
            // Accelerating / decelerating: free-running at the Accel speed
            unlocked = true;
            holdTimer = 0;
            gainSlide.reset (0.0);
            const double speed = 1.0 / std::max (1.0e-4, effRate.process (mBase));
            u = speed - 1.0;
            phi = tempo::frac (phi + dRef * speed);
        }
        else if (unlocked && holdTimer < holdSamples)
        {
            // Back at 0 %: the tempo's speed (75 ms ramp), held 200 ms off the grid
            ++holdTimer;
            const double speed = 1.0 / std::max (1.0e-4, effRate.process (1.0));
            u = std::clamp (speed - 1.0, minSpeed - 1.0, maxSpeed - 1.0);
            phi = tempo::frac (phi + dRef * speed);
        }
        else if (unlocked)
        {
            // The loop pulls the phase back onto the grid
            const double g = gainSlide.process (1.0);
            phi = tempo::frac (phi + dRef * (1.0 + u));
            double err = phi - phiRef;
            err -= std::round (err);
            u = std::clamp (u + dt * (-kErr * g * err - kDamp * u), minSpeed - 1.0, maxSpeed - 1.0);
            if (g > 0.999 && std::abs (err) < snapError && std::abs (u) < snapSpeed)
            {
                unlocked = false;
                phi = phiRef;
                u = 0.0;
                effRate.reset (1.0);
                output.trigger();
            }
        }
        else
        {
            // On the grid
            phi = phiRef;
            u = 0.0;
            holdTimer = holdSamples;
            gainSlide.reset (0.0);
            effRate.reset (1.0);
        }

        lastError = phi - phiRef;
        lastError -= std::round (lastError);

        const double flip = 0.5 * rnbo::smoothstep3 (flipRamp.process (flipOn ? 1.0 : 0.0));
        const double phi2 = tempo::frac (phi + flip + static_cast<double> (phaseSmooth.next()));
        const double raw = evalWave (phi2, shapeSlide.process (shapeTarget), triSqSlide.process (triSqTarget), powSlide.process (powTarget));
        if (first)
            output.reset (raw);
        o[i] = static_cast<float> (first ? raw : output.process (raw));
    }
}

} // namespace tubarig
