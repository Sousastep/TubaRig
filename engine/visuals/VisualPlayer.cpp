// SPDX-License-Identifier: GPL-2.0-or-later
#include "VisualPlayer.h"

#include <algorithm>
#include <cmath>

namespace tubarig
{

std::int64_t VisualPlayer::frameSample (std::int64_t k) const noexcept
{
    return static_cast<std::int64_t> (std::ceil (static_cast<double> (k) * rate / framesPerSecond));
}

void VisualPlayer::setProgram (std::unique_ptr<VisualProgram> next)
{
    if (next != nullptr && program != nullptr)
        next->mask = program->mask;  // an edit doesn't change how the bell is cut
    program = std::move (next);
    if (program == nullptr)
        return;
    std::erase_if (layouts, [this] (const auto& l) { return l.first == program->layout; });
    layouts.emplace_back (program->layout, program->sources);
    if (layouts.size() > 8)
        layouts.erase (layouts.begin());
    slots = {};
    present = {};
    if (started)
        mapSlots();
}

void VisualPlayer::push (const VisualSnapshot& s)
{
    const bool follows = any && s.epoch == newest.epoch && s.sampleRate == newest.sampleRate && s.sample == newest.sample + VisualSnapshot::every;
    pending.push_back ({ s, ! follows || alone });
    alone = false;
    newest = s;
    any = true;
}

bool VisualPlayer::isReady()
{
    constexpr std::int64_t every = VisualSnapshot::every;
    if (! pending.empty() && pending.front().jump
        && (! started || frameSample (frame) >= static_cast<std::int64_t> (now.sample) + every))
    {
        // The frames before the jump are done: go on from where it lands
        const auto s = pending.front().snapshot;
        if ((! started || s.epoch != now.epoch) && program != nullptr && rebuild != nullptr)
        {
            setProgram (rebuild (*program));
            time = 0.0;
        }
        if (! started || s.epoch != now.epoch)
            onsets = s.onsets;
        rate = s.sampleRate > 0.0 ? s.sampleRate : 48000.0;
        frame = static_cast<std::int64_t> (static_cast<double> (s.sample) * framesPerSecond / rate);
        while (frameSample (frame) < static_cast<std::int64_t> (s.sample))
            ++frame;
        pending.pop_front();
        take (s);
        started = true;
    }
    if (! started)
        return false;
    const auto at = frameSample (frame);
    while (! pending.empty() && ! pending.front().jump && static_cast<std::int64_t> (pending.front().snapshot.sample) <= at)
    {
        take (pending.front().snapshot);
        pending.pop_front();
    }
    return at < static_cast<std::int64_t> (now.sample) + every;
}

void VisualPlayer::take (const VisualSnapshot& s)
{
    now = s;
    mapSlots();
}

void VisualPlayer::mapSlots()
{
    if (program == nullptr)
        return;
    const auto from = std::find_if (layouts.begin(), layouts.end(), [this] (const auto& l) { return l.first == now.layout; });
    for (std::size_t i = 0; i < program->sources.size(); ++i)
    {
        present[i] = false;
        if (from == layouts.end())
            continue;
        const auto& list = from->second;
        const auto at = static_cast<std::size_t> (std::find (list.begin(), list.end(), program->sources[i]) - list.begin());
        if (at < list.size())
        {
            slots[i] = now.slots[at];
            present[i] = true;
        }
    }
}

const BellFrame& VisualPlayer::step()
{
    const auto at = frameSample (frame);
    const double perSample = now.playing ? now.bpm / (60.0 * rate) : 0.0;
    const double beat = now.beat + static_cast<double> (at - static_cast<std::int64_t> (now.sample)) * perSample;
    const int samples = static_cast<int> (frameSample (frame + 1) - at);
    ++frame;
    aloneBeat = beat + samples * perSample;
    return run (true, beat, samples);
}

const BellFrame& VisualPlayer::stepAlone()
{
    const int samples = static_cast<int> (frameSample (frame + 1) - frameSample (frame));
    ++frame;
    const double beat = aloneBeat;
    alone = true;
    aloneBeat += now.playing ? samples * now.bpm / (60.0 * rate) : 0.0;
    return run (false, beat, samples);
}

const BellFrame& VisualPlayer::run (bool live, double beat, int samples)
{
    BellFrame made;
    float delayMs = 0.0f;
    if (program != nullptr)
    {
        auto& p = *program;
        for (std::size_t i = 0; i < p.sources.size(); ++i)
        {
            const auto& s = slots[i];
            const auto kind = p.sources[i].kind;
            if (! live && kind != VisualSourceRef::Kind::binding)
                slots[i] = {};
            if (kind == VisualSourceRef::Kind::looper)
            {
                auto& status = p.loopers[i].status;
                status = {};
                status.state = static_cast<LooperState> (static_cast<int> (s.a));
                status.position = s.b;
                status.loopStarts = s.c;
                status.finishes = s.d;
            }
            else if (kind == VisualSourceRef::Kind::gate)
            {
                p.gates[i].closed = live && present[i] ? s.a : 1.0f;
            }
        }

        TempoContext tempo;
        tempo.bpm = now.bpm;
        tempo.beatsPerBar = now.beatsPerBar;
        tempo.swing = now.swing;
        tempo.playing = now.playing;
        tempo.linkActive = now.linkActive;
        tempo.generation = now.generation;
        tempo.beatAtBlockStart = beat;
        tempo.beatsPerSample = now.playing ? now.bpm / (60.0 * rate) : 0.0;
        if (now.playing)
        {
            // The beat that starts within this frame. The small shift keeps one that falls right
            // between two frames from being counted twice, or never
            constexpr double shift = 1.0e-6;
            const double next = std::ceil (beat - shift);
            if (next < beat - shift + samples * tempo.beatsPerSample)
            {
                tempo.beatSample = std::clamp (static_cast<int> ((next - beat) / tempo.beatsPerSample), 0, samples - 1);
                if (std::fmod (next, now.beatsPerBar) == 0.0)
                    tempo.barSample = tempo.beatSample;
            }
        }

        AnalysisContext analysis;
        if (live)
        {
            analysis = now.analysis;
            analysis.onset = now.onsets != onsets ? 0 : -1;
        }
        onsets = now.onsets;

        BellOutput bell;
        const VisualTick visual { slots.data(), present.data(), p.looks.data(), static_cast<int> (p.looks.size()), &bell, p.mask };
        BindingEnvironment env;
        env.tempo = &tempo;
        env.analysis = &analysis;
        env.time = time;
        env.samples = samples;
        env.visuals = &visual;
        env.live = live;
        static const ControllerState noPad;
        p.blocks->tick (noPad, static_cast<float> (samples / rate), nullptr, env);

        p.mask = bell.mask;
        made.on = bell.on;
        if (bell.on)
            made.bytes = encodeBell (bell.look, bell.maximum, bell.mask);
        delayMs = bell.delayMs;
    }
    time += samples / rate;

    // The LED Bell's delay, in whole frames. Switching off is at once
    delayed[writeAt] = made;
    const auto back = std::min (static_cast<std::size_t> (std::lround (static_cast<double> (delayMs) * 0.001 * framesPerSecond)), maxDelayFrames - 1);
    shown = delayed[(writeAt + maxDelayFrames - back) % maxDelayFrames];
    shown.on = made.on;
    writeAt = (writeAt + 1) % maxDelayFrames;
    return shown;
}

} // namespace tubarig
