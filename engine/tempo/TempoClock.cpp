// SPDX-License-Identifier: GPL-2.0-or-later
#include "TempoClock.h"

#include <algorithm>
#include <cmath>

namespace tubarig
{

namespace
{
/** A beat k starts at the first sample whose position is >= k - tieBeats, so a beat that
    falls exactly on a sample (300 BPM at 48 kHz: every 9600 samples) starts there even when
    s * beatsPerSample rounds to just below k. 1e-9 beats is ~1e-5 samples at any tempo. */
constexpr double tieBeats = 1.0e-9;

/** follow(): differences below this are rounding noise (~0.12 samples at 120 BPM / 48 kHz; Link keeps beats in whole micro-beats). */
constexpr double followNoiseBeats = 5.0e-6;

/** A position just before x: a jump onto a beat starts it. */
double justBefore (double x) noexcept
{
    return x - 1.0e-6;
}
} // namespace

void TempoClock::prepare (double newSampleRate) noexcept
{
    sampleRate = newSampleRate > 0.0 ? newSampleRate : 48000.0;
    updateRate();
    setTapTimeout (tapTimeoutSeconds);
    sampleCount = 0;
    anchorSample = 0;
    anchorBeat = 0.0;
    lastPosition = justBefore (0.0);
    numTaps = runTaps = 0;
    ++generation;
}

void TempoClock::apply (const TempoCommand& c) noexcept
{
    switch (c.type)
    {
        case TempoCommand::Type::setBpm: setBpm (c.value); break;
        case TempoCommand::Type::setBeatsPerBar: setBeatsPerBar (static_cast<int> (std::lround (c.value))); break;
        case TempoCommand::Type::setSwing: setSwing (c.value); break;
        case TempoCommand::Type::tap: tap(); break;
        case TempoCommand::Type::play: play(); break;
        case TempoCommand::Type::stop: stop(); break;
        case TempoCommand::Type::togglePlay: togglePlay(); break;
        case TempoCommand::Type::setLinkEnabled: setLinkEnabled (c.value != 0.0); break;
        case TempoCommand::Type::alignBeatOne: alignBeatOne(); break;
        case TempoCommand::Type::setBeatPosition: setBeatPosition (c.value); break;
    }
}

TempoClock::State TempoClock::getState() const noexcept
{
    State s;
    s.sampleRate = sampleRate;
    s.bpm = bpm;
    s.beatsPerBar = beatsPerBar;
    s.swing = swing;
    s.playing = playing;
    s.linkEnabled = linkEnabled;
    s.linkActive = linkActive;
    s.beatsPerSample = beatsPerSample;
    s.sampleCount = sampleCount;
    s.anchorSample = anchorSample;
    s.anchorBeat = anchorBeat;
    s.lastPosition = lastPosition;
    s.generation = generation;
    s.taps = taps;
    s.numTaps = numTaps;
    s.runTaps = runTaps;
    s.runFirstBeat = runFirstBeat;
    s.tapTimeoutSamples = tapTimeoutSamples;
    s.tapTimeoutSeconds = tapTimeoutSeconds;
    return s;
}

void TempoClock::setState (const State& s) noexcept
{
    sampleRate = s.sampleRate;
    bpm = s.bpm;
    beatsPerBar = s.beatsPerBar;
    swing = s.swing;
    playing = s.playing;
    linkEnabled = s.linkEnabled;
    linkActive = s.linkActive;
    beatsPerSample = s.beatsPerSample;
    sampleCount = s.sampleCount;
    anchorSample = s.anchorSample;
    anchorBeat = s.anchorBeat;
    lastPosition = s.lastPosition;
    generation = s.generation;
    taps = s.taps;
    numTaps = s.numTaps;
    runTaps = s.runTaps;
    runFirstBeat = s.runFirstBeat;
    tapTimeoutSamples = s.tapTimeoutSamples;
    tapTimeoutSeconds = s.tapTimeoutSeconds;
}

void TempoClock::updateRate() noexcept
{
    beatsPerSample = bpm / (60.0 * sampleRate);
}

void TempoClock::reanchor() noexcept
{
    anchorBeat = positionAt (sampleCount);
    anchorSample = sampleCount;
}

void TempoClock::jumpTo (double beat) noexcept
{
    anchorBeat = beat;
    anchorSample = sampleCount;
    lastPosition = justBefore (beat);
    ++generation;
}

void TempoClock::setBpm (double newBpm) noexcept
{
    if (! std::isfinite (newBpm))
        return;
    newBpm = std::clamp (newBpm, minBpm, maxBpm);
    if (newBpm == bpm)
        return;
    reanchor();  // the position carries on from here at the new rate
    bpm = newBpm;
    updateRate();
}

void TempoClock::setBeatsPerBar (int beats) noexcept
{
    beatsPerBar = std::clamp (beats, minBeatsPerBar, maxBeatsPerBar);
}

void TempoClock::setSwing (double amount) noexcept
{
    if (std::isfinite (amount))
        swing = std::clamp (amount, 0.0, 1.0);
}

void TempoClock::setTapTimeout (double seconds) noexcept
{
    if (! std::isfinite (seconds) || seconds <= 0.0)
        return;
    tapTimeoutSeconds = seconds;
    tapTimeoutSamples = static_cast<std::int64_t> (std::llround (seconds * sampleRate));
}

void TempoClock::tap() noexcept
{
    const auto s = sampleCount;
    const double bar = static_cast<double> (beatsPerBar);
    if (numTaps == 0 || s - taps[static_cast<std::size_t> (numTaps - 1)] > tapTimeoutSamples)
    {
        // A new run: its first tap is the nearest bar line
        numTaps = runTaps = 0;
        runFirstBeat = std::max (0.0, std::round (positionAt (s) / bar) * bar);
    }

    if (numTaps == maxTaps)
    {
        std::copy (taps.begin() + 1, taps.end(), taps.begin());
        --numTaps;
    }
    taps[static_cast<std::size_t> (numTaps++)] = s;
    ++runTaps;

    if (numTaps < 2)
        return;
    const auto span = taps[static_cast<std::size_t> (numTaps - 1)] - taps[0];
    if (span <= 0)
        return;
    const double interval = static_cast<double> (span) / static_cast<double> (numTaps - 1);
    bpm = std::clamp (60.0 * sampleRate / interval, minBpm, maxBpm);
    updateRate();
    jumpTo (runFirstBeat + static_cast<double> (runTaps - 1));
}

void TempoClock::play() noexcept
{
    if (playing)
        return;
    playing = true;
    jumpTo (0.0);
}

void TempoClock::stop() noexcept
{
    if (! playing)
        return;
    reanchor();
    playing = false;
    lastPosition = anchorBeat;
}

void TempoClock::alignBeatOne() noexcept
{
    const double bar = static_cast<double> (beatsPerBar);
    const double p = positionAt (sampleCount);
    jumpTo (p > 0.0 ? std::ceil (p / bar) * bar : 0.0);
}

void TempoClock::setBeatPosition (double beat) noexcept
{
    if (std::isfinite (beat))
        jumpTo (std::max (0.0, beat));
}

void TempoClock::setLinkActive (bool active) noexcept
{
    if (linkActive && ! active)
    {
        reanchor();  // back to the tempo's own rate, from where it is
        updateRate();
    }
    linkActive = active;
}

void TempoClock::follow (double beat, double newBpm, double rateBpm, bool run, double jumpBeats) noexcept
{
    if (! std::isfinite (beat) || ! std::isfinite (newBpm) || ! std::isfinite (rateBpm))
        return;
    const double expected = positionAt (sampleCount);  // at the old rate
    bpm = std::clamp (newBpm, minBpm, maxBpm);
    beatsPerSample = std::clamp (rateBpm, minBpm, maxBpm) / (60.0 * sampleRate);

    if (! run)
    {
        if (playing)
        {
            anchorBeat = expected;
            anchorSample = sampleCount;
            playing = false;
            lastPosition = anchorBeat;
        }
        return;
    }
    if (! playing)
    {
        playing = true;
        jumpTo (beat);
        return;
    }
    const double error = beat - expected;
    if (std::abs (error) > jumpBeats)
    {
        jumpTo (beat);
        return;
    }
    // A small correction: re-anchor, keeping lastPosition so no beat start repeats. Rounding
    // noise (Link's times are whole microseconds) is ignored, so a beat that falls on a
    // sample keeps it.
    anchorBeat = std::abs (error) < followNoiseBeats ? expected : beat;
    anchorSample = sampleCount;
}

int TempoClock::findStart (double unit, std::int64_t s0, int n, double lastSamplePos) const noexcept
{
    // The first multiple of unit not yet started at the previous sample
    const double k = (std::floor ((lastPosition + tieBeats) / unit) + 1.0) * unit - tieBeats;
    if (k > lastSamplePos)
        return -1;

    // The first sample at or past k (estimate, then settle exactly against positionAt)
    const double est = std::ceil ((k - positionAt (s0)) / beatsPerSample);
    int i = static_cast<int> (std::clamp (est, 0.0, static_cast<double> (n - 1)));
    while (i > 0 && positionAt (s0 + i - 1) >= k)
        --i;
    while (i < n - 1 && positionAt (s0 + i) < k)
        ++i;
    return i;
}

TempoContext TempoClock::peek (int n) const noexcept
{
    n = std::max (1, n);
    TempoContext c;
    c.bpm = bpm;
    c.beatsPerBar = static_cast<double> (beatsPerBar);
    c.swing = swing;
    c.playing = playing;
    c.linkActive = linkActive;
    c.generation = generation;

    const auto s0 = sampleCount;
    c.beatAtBlockStart = positionAt (s0);
    c.beatsPerSample = playing ? beatsPerSample : 0.0;

    if (playing)
    {
        const double lastSamplePos = positionAt (s0 + n - 1);
        c.beatSample = findStart (1.0, s0, n, lastSamplePos);
        if (c.beatSample >= 0)
            c.barSample = findStart (c.beatsPerBar, s0, n, lastSamplePos);
    }
    return c;
}

TempoContext TempoClock::advance (int n) noexcept
{
    n = std::max (1, n);
    const TempoContext c = peek (n);
    lastPosition = positionAt (sampleCount + n - 1);
    sampleCount += n;
    return c;
}

TempoSnapshot TempoClock::snapshot() const noexcept
{
    TempoSnapshot t;
    const double p = positionAt (sampleCount);
    const double bar = static_cast<double> (beatsPerBar);
    t.bpm = bpm;
    t.beatsPerBar = beatsPerBar;
    t.swing = swing;
    t.beatPhase = p - std::floor (p);
    t.barPhase = p / bar - std::floor (p / bar);
    t.playing = playing;
    t.linkEnabled = linkEnabled;
    t.beatCount = static_cast<std::int64_t> (std::floor (p));
    return t;
}

} // namespace tubarig
