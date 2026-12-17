// SPDX-License-Identifier: GPL-2.0-or-later
#include "TakeRecorder.h"

#include <yup_core/yup_core.h>

#include <algorithm>
#include <chrono>

#ifndef TUBARIG_VERSION
 #define TUBARIG_VERSION "unknown"
#endif
#ifndef TUBARIG_GIT_HASH
 #define TUBARIG_GIT_HASH "unknown"
#endif

namespace tubarig::capture
{

namespace
{
const MidiInputState::Channel blankMidiChannel {};  // zero-initialised before any callback
}

const char* gitHash() noexcept
{
    return TUBARIG_GIT_HASH;
}

const char* buildConfig() noexcept
{
#if defined(NDEBUG)
    return "Release";
#else
    return "Debug";
#endif
}

TakeRecorder::~TakeRecorder()
{
    stop();
}

double TakeRecorder::getSeconds() const noexcept
{
    return sampleRate > 0.0 ? static_cast<double> (samplesRecorded.load (std::memory_order_relaxed)) / sampleRate : 0.0;
}

std::string TakeRecorder::describeDamage (std::uint32_t bits)
{
    std::string s;
    const auto add = [&s] (const char* what)
    {
        if (! s.empty())
            s += "; ";
        s += what;
    };
    if (bits & controlFull) add ("the control ring overflowed (callbacks lost)");
    if (bits & dryFull) add ("the dry audio ring overflowed");
    if (bits & heardFull) add ("the heard audio ring overflowed");
    if (bits & midiDropped) add ("MIDI events were dropped");
    if (bits & listFull) add ("a callback had more events than a record holds");
    if (bits & recordTooBig) add ("a callback's record was too big");
    if (bits & writeFailed) add ("writing to disk failed");
    return s;
}

std::string TakeRecorder::start (const TakeSettings& newSettings, double newSampleRate, int maxBlock, std::uint32_t epoch)
{
    if (state.load() != idle)
        return "a take is already recording";
    if (newSampleRate <= 0.0)
        return "the engine isn't prepared";
    if (writer.joinable())
        writer.join();

    settings = newSettings;
    sampleRate = newSampleRate;
    const yup::File folder (yup::String (settings.folder));
    if (folder.exists())
        return "the take folder already exists: " + settings.folder;
    if (! folder.createDirectory())
        return "couldn't create " + settings.folder;
    if (! settings.rigJson.empty())
        folder.getChildFile ("rig.tubarig.json").replaceWithText (yup::String (settings.rigJson));
    if (! settings.bindingsJson.empty())
        folder.getChildFile ("bindings.tubabind.json").replaceWithText (yup::String (settings.bindingsJson));

    const auto numDry = static_cast<std::size_t> (settings.dryChannels.size());
    const auto numHeard = settings.recordHeard ? settings.heardChannels.size() : 0;
    const auto ringFrames = static_cast<std::size_t> (std::max (1.0, settings.ringSeconds * sampleRate));
    controlRing.allocate (settings.controlRingBytes);
    dryRing.allocate (numDry * ringFrames * sizeof (float));
    if (numHeard > 0)
        heardRing.allocate (numHeard * ringFrames * sizeof (float));
    else
        heardRing.release();
    // The first record can hold the whole MIDI state
    record.assign (64 * 1024 + static_cast<std::size_t> (MidiInputState::numSlots) * (sizeof (MidiInputState::Channel) + 2), 0);
    interleave.assign (static_cast<std::size_t> (interleaveFrames) * std::max<std::size_t> ({ numDry, settings.heardChannels.size(), 1 }), 0.0f);
    drainBuffer.assign (256 * 1024, 0);
    if (settings.maxBlock <= 0)
        settings.maxBlock = maxBlock;

    controlFile = std::fopen (folder.getChildFile ("control.bin").getFullPathName().toRawUTF8(), "wb");
    if (controlFile == nullptr)
        return "couldn't write control.bin in " + settings.folder;
    const auto header = controlHeader (sampleRate, static_cast<int> (numDry), static_cast<int> (settings.heardChannels.size()));
    std::fwrite (header.data(), 1, header.size(), controlFile);
    if (! dryWav.open (folder.getChildFile ("dry.wav").getFullPathName().toStdString(), static_cast<int> (numDry), sampleRate))
        return "couldn't write dry.wav in " + settings.folder;
    if (numHeard > 0 && ! heardWav.open (folder.getChildFile ("heard.wav").getFullPathName().toStdString(), static_cast<int> (numHeard), sampleRate))
        return "couldn't write heard.wav in " + settings.folder;

    started = yup::Time::getCurrentTime().toISO8601 (true).toStdString();
    damage.store (0);
    dropped.store (0);
    samplesRecorded.store (0);
    callbacksRecorded.store (0);
    bytesWritten.store (header.size());
    startCaptured.store (false);
    first = true;
    lastFired = lastManual = 0;
    start_ = {};
    midiState = nullptr;
    writeTakeJson (false, nullptr);  // so even a crash leaves a described take

    finishing.store (false);
    writer = std::thread ([this] { writerLoop(); });
    armedEpoch = epoch;
    state.store (armed, std::memory_order_seq_cst);
    return {};
}

bool TakeRecorder::saveFile (const std::string& relativePath, const std::string& text)
{
    const int s = state.load();
    if (s != armed && s != recording)
        return false;
    const auto file = yup::File (yup::String (settings.folder)).getChildFile (yup::String (relativePath));
    file.getParentDirectory().createDirectory();
    return file.replaceWithText (yup::String (text));
}

TakeSummary TakeRecorder::stop()
{
    TakeSummary summary;
    const int was = state.load();
    if (was != recording && was != armed)
        return summary;

    // Dekker hand-over with begin(): either the audio thread sees `stopping`, or this sees it
    // inside a callback and waits for finish(). begin() moves armed -> recording by CAS, so it
    // never undoes this.
    state.store (stopping, std::memory_order_seq_cst);
    while (inCallback.load (std::memory_order_seq_cst))
        std::this_thread::yield();

    finishing.store (true, std::memory_order_release);
    if (writer.joinable())
        writer.join();
    if (controlFile != nullptr)
    {
        std::fclose (controlFile);
        controlFile = nullptr;
    }
    dryWav.close();
    heardWav.close();

    summary.folder = settings.folder;
    summary.samples = samplesRecorded.load();
    summary.seconds = getSeconds();
    summary.callbacks = callbacksRecorded.load();
    summary.bytes = bytesWritten.load();
    summary.dropped = dropped.load();
    summary.damaged = damage.load() != 0;
    summary.damage = describeDamage (damage.load());
    summary.heard = settings.recordHeard && ! settings.heardChannels.empty();
    if (startCaptured.load (std::memory_order_acquire))
    {
        summary.manualEdits = lastManual - start_.manualLanded;
        summary.graphActions = lastFired - start_.fired;
    }
    if (! writeTakeJson (true, &summary))
        summary.error = "couldn't write take.json";

    controlRing.release();
    dryRing.release();
    heardRing.release();
    state.store (idle, std::memory_order_seq_cst);
    return summary;
}

bool TakeRecorder::writeTakeJson (bool complete, const TakeSummary* summary)
{
    auto t = std::make_unique<yup::DynamicObject>();
    const auto ints = [] (const std::vector<int>& v)
    {
        yup::Array<yup::var> a;
        for (const int x : v)
            a.add (x);
        return yup::var (a);
    };
    t->setProperty ("format", takeFormatVersion);
    t->setProperty ("app_version", TUBARIG_VERSION);
    t->setProperty ("git_hash", TUBARIG_GIT_HASH);
    t->setProperty ("build", buildConfig());
    t->setProperty ("fresh", true);
    t->setProperty ("max_block", settings.maxBlock);
    const auto devices = [] (const std::vector<IoDevice>& list)
    {
        yup::Array<yup::var> a;
        for (const auto& d : list)
        {
            auto o = std::make_unique<yup::DynamicObject>();
            o->setProperty ("identifier", yup::String (d.identifier));
            o->setProperty ("name", yup::String (d.name));
            o->setProperty ("slot", d.slot);
            a.add (yup::var (o.release()));
        }
        return yup::var (a);
    };
    t->setProperty ("midi_in", devices (settings.ioDirectory.midiIn));
    t->setProperty ("midi_out", devices (settings.ioDirectory.midiOut));
    t->setProperty ("name", yup::String (settings.name));
    t->setProperty ("notes", yup::String (settings.notes));
    t->setProperty ("started", yup::String (started));
    t->setProperty ("sample_rate", sampleRate);
    t->setProperty ("dry_channels", ints (settings.dryChannels));
    t->setProperty ("heard_channels", ints (settings.heardChannels));
    t->setProperty ("device_inputs", settings.deviceInputs);
    t->setProperty ("device_outputs", settings.deviceOutputs);
    t->setProperty ("heard", settings.recordHeard && ! settings.heardChannels.empty());
    t->setProperty ("complete", complete);
    if (summary != nullptr)
    {
        t->setProperty ("seconds", summary->seconds);
        t->setProperty ("samples", static_cast<yup::int64> (summary->samples));
        t->setProperty ("callbacks", static_cast<yup::int64> (summary->callbacks));
        t->setProperty ("manual_edits", static_cast<int> (summary->manualEdits));
        t->setProperty ("graph_actions", static_cast<int> (summary->graphActions));
        t->setProperty ("dropped", static_cast<int> (summary->dropped));
        t->setProperty ("damaged", summary->damaged);
        t->setProperty ("damage", yup::String (summary->damage));
    }
    if (startCaptured.load (std::memory_order_acquire))
    {
        const auto& c = start_.clock;
        auto tempoObj = std::make_unique<yup::DynamicObject>();
        tempoObj->setProperty ("bpm", c.bpm);
        tempoObj->setProperty ("beats_per_bar", c.beatsPerBar);
        tempoObj->setProperty ("swing", c.swing);
        tempoObj->setProperty ("playing", c.playing);
        tempoObj->setProperty ("beat", c.playing ? c.anchorBeat + static_cast<double> (c.sampleCount - c.anchorSample) * c.beatsPerSample : c.anchorBeat);
        tempoObj->setProperty ("link", c.linkEnabled);
        tempoObj->setProperty ("link_peers", settings.linkPeers);
        t->setProperty ("tempo", yup::var (tempoObj.release()));
    }
    const auto json = yup::JSON::toString (yup::var (t.release()));
    return yup::File (yup::String (settings.folder)).getChildFile ("take.json").replaceWithText (json);
}

//==============================================================================
void TakeRecorder::writerLoop()
{
    for (;;)
    {
        const bool last = finishing.load (std::memory_order_acquire);
        drain();
        if (last)
            break;
        for (int ms = 0; ms < std::max (1, settings.writerIntervalMs) && ! finishing.load (std::memory_order_acquire); ++ms)
            std::this_thread::sleep_for (std::chrono::milliseconds (1));
    }
}

void TakeRecorder::drain()
{
    std::uint64_t written = 0;
    for (std::size_t got; (got = controlRing.read (drainBuffer.data(), drainBuffer.size())) > 0;)
    {
        if (controlFile == nullptr || std::fwrite (drainBuffer.data(), 1, got, controlFile) != got)
            damage.fetch_or (writeFailed);
        written += got;
    }
    for (std::size_t got; (got = dryRing.read (drainBuffer.data(), drainBuffer.size())) > 0;)
    {
        if (! dryWav.write (drainBuffer.data(), got))
            damage.fetch_or (writeFailed);
        written += got;
    }
    for (std::size_t got; (got = heardRing.read (drainBuffer.data(), drainBuffer.size())) > 0;)
    {
        if (! heardWav.write (drainBuffer.data(), got))
            damage.fetch_or (writeFailed);
        written += got;
    }
    if (written > 0)
        bytesWritten.fetch_add (written, std::memory_order_relaxed);
}

//==============================================================================
void TakeRecorder::markDamaged (std::uint32_t bit) noexcept TUBARIG_NONBLOCKING
{
    damage.fetch_or (bit, std::memory_order_relaxed);
    dropped.fetch_add (1, std::memory_order_relaxed);
}

bool TakeRecorder::begin (int n, std::uint32_t epoch) noexcept TUBARIG_NONBLOCKING
{
    inCallback.store (true, std::memory_order_seq_cst);
    int s = state.load (std::memory_order_seq_cst);
    if (s == armed && epoch == armedEpoch)
        s = state.compare_exchange_strong (s, recording, std::memory_order_seq_cst) ? recording : s;
    if (s != recording)
    {
        inCallback.store (false, std::memory_order_seq_cst);
        return false;
    }
    callbackN = n;
    flags = 0;
    midiCount = tempoCount = linkCount = 0;
    return true;
}

void TakeRecorder::noteStart (const StartState& s) noexcept TUBARIG_NONBLOCKING
{
    start_ = s;
    flags |= hasStart;
    lastFired = s.fired;
    lastManual = s.manualLanded;
    startCaptured.store (true, std::memory_order_release);
}

void TakeRecorder::noteMidiState (const MidiInputState& m) noexcept TUBARIG_NONBLOCKING
{
    midiState = &m;  // written in finish(), this callback
    flags |= hasMidiState;
}

void TakeRecorder::notePad (const ControllerState& p) noexcept TUBARIG_NONBLOCKING
{
    if (! first && samePad (p, lastPad))
        return;
    pad = p;
    lastPad = p;
    flags |= hasPad;
}

void TakeRecorder::noteMidi (const MidiInBatch& batch) noexcept TUBARIG_NONBLOCKING
{
    if (batch.dropped > 0)
        markDamaged (midiDropped);
    for (int i = 0; i < batch.count; ++i)
    {
        if (midiCount >= maxMidiPerCallback)
        {
            markDamaged (listFull);
            return;
        }
        midi[static_cast<std::size_t> (midiCount++)] = batch.events[i];
        flags |= hasMidi;
    }
}

void TakeRecorder::noteTempo (const TempoCommand& command) noexcept TUBARIG_NONBLOCKING
{
    if (tempoCount >= maxTempoPerCallback)
    {
        markDamaged (listFull);
        return;
    }
    tempo[static_cast<std::size_t> (tempoCount++)] = command;
    flags |= hasTempo;
}

void TakeRecorder::noteLink (std::int32_t at, const TempoClock::State& clock) noexcept TUBARIG_NONBLOCKING
{
    if (linkCount >= maxLinkPerCallback)
    {
        markDamaged (listFull);
        return;
    }
    link[static_cast<std::size_t> (linkCount++)] = { at, clock };
    flags |= hasLink;
}

void TakeRecorder::noteFired (std::uint32_t value) noexcept TUBARIG_NONBLOCKING
{
    if (value == lastFired && (flags & hasStart) == 0)
        return;
    fired = value;
    lastFired = value;
    flags |= hasFired;
}

void TakeRecorder::noteGraphLanded (std::uint32_t seq) noexcept TUBARIG_NONBLOCKING
{
    graphLanded = seq;
    flags |= hasGraph;
}

void TakeRecorder::noteManualLanded (std::uint32_t count) noexcept TUBARIG_NONBLOCKING
{
    manualLanded = count;
    lastManual = count;
    flags |= hasManual;
}

void TakeRecorder::pushAudio (ByteRing& ring, const std::vector<int>& channels, const float* const* buffers, int numBuffers, int n,
                              std::uint32_t damageBit) noexcept TUBARIG_NONBLOCKING
{
    const auto numChannels = channels.size();
    if (numChannels == 0)
        return;
    for (int offset = 0; offset < n; offset += interleaveFrames)
    {
        const int frames = std::min (interleaveFrames, n - offset);
        for (std::size_t c = 0; c < numChannels; ++c)
        {
            const int hw = channels[c];
            const float* src = hw >= 0 && hw < numBuffers && buffers != nullptr ? buffers[hw] : nullptr;
            float* dst = interleave.data() + c;
            for (int i = 0; i < frames; ++i)
                dst[static_cast<std::size_t> (i) * numChannels] = src != nullptr ? src[offset + i] : 0.0f;
        }
        if (! ring.write (interleave.data(), static_cast<std::size_t> (frames) * numChannels * sizeof (float)))
            markDamaged (damageBit);
    }
}

void TakeRecorder::finish (const float* const* inputs, int numInputs, const float* const* outputs, int numOutputs, double beat) noexcept TUBARIG_NONBLOCKING
{
    if (first)
        flags |= hasPad;  // the first record always says where the pad is
    ByteWriter w { record.data(), record.size() };
    w.put (static_cast<std::uint32_t> (callbackN));
    w.put (flags);
    if (flags & hasStart)
    {
        w.putClock (start_.clock);
        w.put (start_.fired);
        w.put (start_.graphLanded);
        w.put (start_.manualLanded);
    }
    if (flags & hasMidiState)
    {
        // Only the channels that aren't all defaults (usually a handful)
        std::uint16_t count = 0;
        for (int i = 0; i < MidiInputState::numSlots; ++i)
            count = static_cast<std::uint16_t> (count + (std::memcmp (&midiState->slot (i), &blankMidiChannel, sizeof (blankMidiChannel)) != 0 ? 1 : 0));
        w.put (count);
        for (int i = 0; i < MidiInputState::numSlots; ++i)
            if (std::memcmp (&midiState->slot (i), &blankMidiChannel, sizeof (blankMidiChannel)) != 0)
            {
                w.put (static_cast<std::uint16_t> (i));
                w.put (midiState->slot (i));
            }
    }
    if (flags & hasPad)
        w.putPad (pad);
    if (flags & hasMidi)
    {
        w.put (static_cast<std::uint16_t> (midiCount));
        for (int i = 0; i < midiCount; ++i)
        {
            const auto& m = midi[static_cast<std::size_t> (i)];
            w.put (m.slot);
            w.put (m.event.status);
            w.put (m.event.data1);
            w.put (m.event.data2);
            w.put (m.event.size);
        }
    }
    if (flags & hasTempo)
    {
        w.put (static_cast<std::uint8_t> (tempoCount));
        for (int i = 0; i < tempoCount; ++i)
        {
            w.put (static_cast<std::uint8_t> (tempo[static_cast<std::size_t> (i)].type));
            w.put (tempo[static_cast<std::size_t> (i)].value);
        }
    }
    if (flags & hasLink)
    {
        w.put (static_cast<std::uint8_t> (linkCount));
        for (int i = 0; i < linkCount; ++i)
        {
            w.put (link[static_cast<std::size_t> (i)].at);
            w.putClock (link[static_cast<std::size_t> (i)].clock);
        }
    }
    if (flags & hasFired)
        w.put (fired);
    if (flags & hasGraph)
        w.put (graphLanded);
    if (flags & hasManual)
        w.put (manualLanded);
    w.put (beat);
    std::uint64_t hash = hashSeed;
    for (const int hw : settings.heardChannels)
        if (hw >= 0 && hw < numOutputs && outputs != nullptr && outputs[hw] != nullptr)
            hash = hashSamples (hash, outputs[hw], callbackN);
    w.put (hash);

    if (w.overflow)
        markDamaged (recordTooBig);
    else if (! controlRing.write (record.data(), w.size))
        markDamaged (controlFull);

    pushAudio (dryRing, settings.dryChannels, inputs, numInputs, callbackN, dryFull);
    if (settings.recordHeard)
        pushAudio (heardRing, settings.heardChannels, outputs, numOutputs, callbackN, heardFull);

    first = false;
    samplesRecorded.fetch_add (static_cast<std::uint64_t> (callbackN), std::memory_order_relaxed);
    callbacksRecorded.fetch_add (1, std::memory_order_relaxed);
    inCallback.store (false, std::memory_order_seq_cst);
}

} // namespace tubarig::capture
