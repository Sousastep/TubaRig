// SPDX-License-Identifier: GPL-2.0-or-later
#include "YdspHost.h"

#include <yup_dsp_jit/yup_dsp_jit.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <set>
#include <string_view>
#include <utility>

namespace tubarig
{

namespace
{
using Graph = yup::YdspAudioGraph;

/** What a script's input stream hears. */
enum class Feed { left, right, middle, sideLeft, sideRight, sideMiddle, mod, pitch, env };

std::string text (const yup::String& s) { return s.toStdString(); }

/** Everything about a source but the running code. */
struct Plan
{
    std::vector<Feed> feeds;     // by input stream
    std::vector<int> slots;                // by param: where the graph keeps it
    std::vector<yup::YdspElementType> types;
    std::vector<char> discrete;  // by param: a choice, a whole number, on / off
    std::vector<char> logarithmic;
    bool perChannel = false;  // one sound in, one out: a stereo block runs two of them
};

//==============================================================================
/** A running source: one graph, or one per channel. */
class Instance final : public ScriptInstance
{
public:
    Instance (std::vector<std::unique_ptr<Graph>> g, Plan p, std::shared_ptr<const ScriptInfo> i)
        : graphs (std::move (g))
        , plan (std::move (p))
        , info (std::move (i))
    {
    }

    bool prepare (double rate, int maxBlock, const float* values) override
    {
        sampleRate = rate;
        block = std::max (1, maxBlock);
        for (auto& g : graphs)
            if (g->prepare (rate, block).failed())
                return false;
        middle.assign (static_cast<std::size_t> (block), 0.0f);
        sideMiddle = silence = pitch = env = scratch = middle;
        params.resize (info->params.size());
        for (std::size_t p = 0; p < params.size(); ++p)
        {
            params[p].now = params[p].target = values[p];
            params[p].sent = false;
        }
        rampSteps = std::max (1, static_cast<int> (std::lround (0.02 * rate / rampChunk)));
        limiterRelease = std::exp (-1.0f / static_cast<float> (0.1 * rate));
        fadeStep = static_cast<float> (1.0 / (0.02 * rate));
        restMax = std::max (1, static_cast<int> (0.1 * rate));
        return true;
    }

    void process (const ScriptIO& io) noexcept override
    {
        prepareFeeds (io);
        bool moving = false;
        for (std::size_t p = 0; p < params.size(); ++p)
            moving = params[p].aim (io.values[p], plan.discrete[p] != 0, plan.logarithmic[p] != 0, rampSteps) || moving;

        setTransport (*io.tempo);
        for (int start = 0; start < io.numSamples;)
        {
            // While a param moves, it does so in small steps
            const int n = std::min (moving ? rampChunk : block, io.numSamples - start);
            moving = false;
            for (std::size_t p = 0; p < params.size(); ++p)
            {
                auto& param = params[p];
                if (param.step() || ! param.sent)
                {
                    for (auto& g : graphs)
                        send (*g, p, param.now);
                    param.sent = true;
                }
                moving = moving || param.left > 0;
            }
            run (io, start, n);
            start += n;
        }
        position += io.numSamples;
        limit (io);
    }

    bool hasBroken() const noexcept override { return broken.load (std::memory_order_relaxed); }

private:
    static constexpr int rampChunk = 8;
    static constexpr float ceiling = 2.0f;  // +6 dBFS

    struct Param
    {
        float now = 0.0f, target = 0.0f, change = 0.0f;
        int left = 0;
        bool sent = false, ratio = false;

        /** True while it moves. */
        bool aim (float value, bool jumps, bool logarithmic, int steps) noexcept
        {
            if (value != target)
            {
                target = value;
                if (jumps)
                {
                    now = value;
                    left = 0;
                    sent = false;
                }
                else
                {
                    left = steps;
                    ratio = logarithmic && now > 0.0f && value > 0.0f;
                    change = ratio ? std::pow (value / now, 1.0f / static_cast<float> (steps)) : (value - now) / static_cast<float> (steps);
                }
            }
            return left > 0;
        }

        bool step() noexcept
        {
            if (left <= 0)
                return false;
            now = --left == 0 ? target : (ratio ? now * change : now + change);
            return true;
        }
    };

    void send (Graph& g, std::size_t p, float value) const noexcept
    {
        // The setters ignore params of another type
        switch (plan.types[p])
        {
            case yup::YdspElementType::float32: g.setParameterBySlot (plan.slots[p], value); break;
            case yup::YdspElementType::float64: g.setDoubleParameterBySlot (plan.slots[p], static_cast<double> (value)); break;
            default: g.setIntParameterBySlot (plan.slots[p], std::lround (value)); break;
        }
    }

    void prepareFeeds (const ScriptIO& io) noexcept
    {
        const auto n = static_cast<std::size_t> (io.numSamples);
        const auto wants = [this] (Feed f) { return std::find (plan.feeds.begin(), plan.feeds.end(), f) != plan.feeds.end(); };
        if (wants (Feed::middle) && io.stereoIn)
            for (std::size_t i = 0; i < n; ++i)
                middle[i] = 0.5f * (io.in[0][i] + io.in[1][i]);
        if (wants (Feed::sideMiddle) && io.sidechain[0] != nullptr)
            for (std::size_t i = 0; i < n; ++i)
                sideMiddle[i] = 0.5f * (io.sidechain[0][i] + io.sidechain[1][i]);
        if (wants (Feed::pitch))
            std::fill_n (pitch.begin(), n, io.analysis->pitchHz);
        if (wants (Feed::env))
        {
            // Measured once per block: a ramp, not a staircase
            const float step = (io.analysis->envelope - envNow) / static_cast<float> (std::max<std::size_t> (1, n));
            for (std::size_t i = 0; i < n; ++i)
                env[i] = envNow += step;
            envNow = io.analysis->envelope;
        }
    }

    const float* source (Feed f, const ScriptIO& io, int channel) const noexcept
    {
        switch (f)
        {
            case Feed::left: return io.in[plan.perChannel ? channel : 0];
            case Feed::right: return io.in[1];
            case Feed::middle: return io.stereoIn ? middle.data() : io.in[0];
            case Feed::sideLeft: return io.sidechain[0] != nullptr ? io.sidechain[0] : silence.data();
            case Feed::sideRight: return io.sidechain[0] != nullptr ? io.sidechain[1] : silence.data();
            case Feed::sideMiddle: return io.sidechain[0] != nullptr ? sideMiddle.data() : silence.data();
            case Feed::mod: return io.mod != nullptr ? io.mod : silence.data();
            case Feed::pitch: return pitch.data();
            case Feed::env: return env.data();
        }
        return silence.data();
    }

    void run (const ScriptIO& io, int start, int n) noexcept
    {
        const auto count = static_cast<std::size_t> (n);
        const bool two = io.outChannels > 1;
        if (rest > 0)  // it broke: silence for a moment, then a fresh start
        {
            silenceOut (io, start, n);
            if ((rest -= n) <= 0)
                for (auto& g : graphs)
                    g->reset();
            return;
        }

        const int runs = plan.perChannel && two && io.stereoIn ? 2 : 1;
        bool fine = true;
        for (int r = 0; r < runs; ++r)
        {
            std::array<yup::YdspInputBuffer, 8> ins;
            for (std::size_t k = 0; k < plan.feeds.size(); ++k)
                ins[k] = yup::Span<const float> (source (plan.feeds[k], io, r) + start, count);
            float* const second = two ? io.out[1] : scratch.data();
            std::array<yup::YdspOutputBuffer, 2> outs { yup::Span<float> (io.out[r] + start, count), yup::Span<float> (second + start, count) };
            yup::YdspProcessRequest request;
            request.inputs = yup::Span<const yup::YdspInputBuffer> (ins.data(), plan.feeds.size());
            request.outputs = yup::Span<yup::YdspOutputBuffer> (outs.data(), static_cast<std::size_t> (info->outputs));
            request.numSamples = n;
            request.transport = &transport;
            request.transportSampleOffset = start;
            fine = graphs[static_cast<std::size_t> (r)]->process (request) == yup::YdspProcessResult::ok && fine;
        }
        if (! two && info->outputs == 2)
            for (int i = start; i < start + n; ++i)
                io.out[0][i] = 0.5f * (io.out[0][i] + scratch[static_cast<std::size_t> (i)]);
        if (two && info->outputs == 1 && runs == 1)
            std::copy_n (io.out[0] + start, n, io.out[1] + start);

        // Any inf or NaN makes this sum one too
        float sum = 0.0f;
        for (int ch = 0; ch < (two ? 2 : 1); ++ch)
            for (int i = start; i < start + n; ++i)
                sum += io.out[ch][i] * 0.0f;
        if (! fine || ! (sum == 0.0f))
        {
            silenceOut (io, start, n);
            broken.store (true, std::memory_order_relaxed);
            rest = restMax;
            fade = 0.0f;
            return;
        }
        for (int i = start; fade < 1.0f && i < start + n; ++i)
        {
            fade = std::min (1.0f, fade + fadeStep);
            const float g = fade * fade * (3.0f - 2.0f * fade);
            for (int ch = 0; ch < (two ? 2 : 1); ++ch)
                io.out[ch][i] *= g;
        }
    }

    static void silenceOut (const ScriptIO& io, int start, int n) noexcept
    {
        for (int ch = 0; ch < (io.outChannels > 1 ? 2 : 1); ++ch)
            std::fill_n (io.out[ch] + start, n, 0.0f);
    }

    /** Nothing leaves louder than the ceiling, whatever the script does; below it, nothing changes. */
    void limit (const ScriptIO& io) noexcept
    {
        const bool two = io.outChannels > 1;
        for (int i = 0; i < io.numSamples; ++i)
        {
            const float peak = two ? std::max (std::abs (io.out[0][i]), std::abs (io.out[1][i])) : std::abs (io.out[0][i]);
            held = std::max (peak, ceiling + (held - ceiling) * limiterRelease);
            if (held > ceiling * 1.0001f)
            {
                const float g = ceiling / held;
                io.out[0][i] *= g;
                if (two)
                    io.out[1][i] *= g;
            }
        }
    }

    void setTransport (const TempoContext& tempo) noexcept
    {
        transport.setBpm (tempo.bpm);
        transport.setTimeSignature (yup::AudioPlayHead::TimeSignature { static_cast<int> (tempo.beatsPerBar), 4 });
        transport.setPpqPosition (tempo.beatAtBlockStart);
        transport.setPpqPositionOfLastBarStart (std::floor (tempo.beatAtBlockStart / tempo.beatsPerBar) * tempo.beatsPerBar);
        transport.setIsPlaying (tempo.playing);
        transport.setTimeInSamples (position);
        transport.setTimeInSeconds (static_cast<double> (position) / sampleRate);
    }

    std::vector<std::unique_ptr<Graph>> graphs;
    Plan plan;
    std::shared_ptr<const ScriptInfo> info;
    double sampleRate = 48000.0;
    int block = 1, rampSteps = 1;
    std::vector<float> middle, sideMiddle, silence, pitch, env, scratch;
    std::vector<Param> params;
    yup::AudioPlayHead::PositionInfo transport;
    std::int64_t position = 0;
    float envNow = 0.0f, held = ceiling, limiterRelease = 0.0f, fade = 1.0f, fadeStep = 1.0f;
    int rest = 0, restMax = 1;
    std::atomic<bool> broken { false };
};

//==============================================================================
void refuse (ScriptInfo& info, const std::string& why)
{
    ScriptProblem p;
    p.message = why;
    info.problems.push_back (std::move (p));
}

/** Compiles into `info` and `plan`; nullptr if it doesn't compile or a Script block can't run it. */
std::unique_ptr<Graph> compile (const std::string& source, ScriptInfo& info, Plan& plan)
{
    std::vector<std::string> streams;
    int events = 0;
    yup::YdspCompileOptions options;
    options.onGraphAnalyzed = [&] (const yup::YdspAnalyzedGraph& g)
    {
        for (const auto* s : g.inputStreams)
            streams.push_back (text (s->name));
        events = static_cast<int> (g.inputEvents.size());
    };

    // Nothing but the text itself and the standard library: relative imports find no folder
    yup::YdspCompiler compiler;
    auto result = compiler.compile (yup::String::fromUTF8 (source.c_str()), options, "/nonexistent");
    const auto& said = compiler.getDiagnostics();
    for (int i = 0; i < said.getCount(); ++i)
    {
        const auto& d = said.getItem (i);
        if (d.severity == yup::YdspSeverity::info)
            continue;
        ScriptProblem p;
        p.error = d.severity == yup::YdspSeverity::error;
        p.line = d.range.startLine;
        p.column = d.range.startColumn;
        p.endLine = d.range.endLine;
        p.endColumn = d.range.endColumn;
        p.message = text (d.message);
        info.problems.push_back (std::move (p));
    }
    if (result.failed())
    {
        if (info.firstError().empty())
            refuse (info, text (result.getErrorMessage()));
        return nullptr;
    }
    auto graph = std::move (result).getValue();
    const auto problemsBefore = info.problems.size();

    if (events > 0)
        refuse (info, "a Script block has no notes to give: take out the event input");
    for (int s = 0; s < graph->getInputStreamCount(); ++s)
        if (graph->getInputStreamType (s) != yup::YdspElementType::float32)
            refuse (info, "the graph's inputs must be float");
    for (int s = 0; s < graph->getOutputStreamCount(); ++s)
        if (graph->getOutputStreamType (s) != yup::YdspElementType::float32)
            refuse (info, "the graph's outputs must be float");
    info.outputs = graph->getOutputStreamCount();
    if (info.outputs < 1 || info.outputs > 2)
        refuse (info, "the graph needs one output (mono) or two (left, right)");
    if (! graph->getExecutionReport().isProvenRealtimeSafe())
        refuse (info, "its loops are too long to be sure it keeps up");
    double bytes = 0.0;
    for (const auto& node : graph->getExecutionReport().getNodes())
        bytes += static_cast<double> (node.stateBytesPerVoice) * static_cast<double> (std::max (1, node.voiceCount));
    if (bytes > YdspHost::maxStateBytes)
        refuse (info, "it needs more than 256 MB of memory");

    // Input streams: the named ones, and the others are the sound, left then right
    if (static_cast<int> (streams.size()) != graph->getInputStreamCount())
        streams.assign (static_cast<std::size_t> (graph->getInputStreamCount()), "in");  // not known: all sound
    std::vector<std::size_t> sound, side;
    std::set<std::string> named;
    for (std::size_t s = 0; s < streams.size(); ++s)
    {
        const auto& n = streams[s];
        const std::pair<const char*, Feed> feeds[] = { { "mod", Feed::mod }, { "pitch", Feed::pitch }, { "env", Feed::env } };
        plan.feeds.push_back (Feed::left);
        const auto* feed = std::find_if (std::begin (feeds), std::end (feeds), [&n] (const auto& f) { return n == f.first; });
        if (feed != std::end (feeds))
            plan.feeds[s] = feed->second;
        else if (std::string_view (n).starts_with ("side"))
            side.push_back (s);
        else
            sound.push_back (s);
    }
    info.inputs = static_cast<int> (sound.size());
    if (sound.size() > 2)
        refuse (info, "the graph has " + std::to_string (sound.size()) + " sound inputs: it can have one (mono) or two (left, right), and more only by the names sidechain, mod, pitch and env");
    if (side.size() > 2)
        refuse (info, "a sidechain has at most two channels");
    plan.perChannel = sound.size() == 1 && info.outputs == 1;
    if (sound.size() == 2)
        plan.feeds[sound[1]] = Feed::right;
    else if (sound.size() == 1 && ! plan.perChannel)
        plan.feeds[sound[0]] = Feed::middle;
    if (side.size() == 1)
        plan.feeds[side[0]] = Feed::sideMiddle;
    else if (side.size() == 2)
    {
        plan.feeds[side[0]] = Feed::sideLeft;
        plan.feeds[side[1]] = Feed::sideRight;
    }
    const auto uses = [&plan] (Feed f) { return std::find (plan.feeds.begin(), plan.feeds.end(), f) != plan.feeds.end(); };
    info.usesSidechain = ! side.empty();
    info.usesMod = uses (Feed::mod);
    info.usesPitch = uses (Feed::pitch);
    info.usesEnv = uses (Feed::env);

    // Params
    if (graph->getParameterCount() > YdspHost::maxParams)
        refuse (info, "it has more than " + std::to_string (YdspHost::maxParams) + " parameters");
    std::set<std::string> ids { "trim_in", "trim_out", "bypass" };
    for (int p = 0; p < graph->getParameterCount(); ++p)
    {
        const auto from = graph->getParameterInfo (p);
        auto id = text (from.name);
        std::replace (id.begin(), id.end(), '.', '_');  // one inside a node: "echo.time"
        if (! ids.insert (id).second)
            refuse (info, "a parameter can't be called " + id + (id == "trim_in" || id == "trim_out" || id == "bypass" ? ": every block has one" : ": there are two"));
        ParamSpec spec { scripts::kept (id), scripts::kept (text (from.displayName)), static_cast<float> (from.minValue), static_cast<float> (from.maxValue),
                         static_cast<float> (std::clamp (from.defaultValue, std::min (from.minValue, from.maxValue), std::max (from.minValue, from.maxValue))) };
        if (! (spec.max > spec.min) || ! std::isfinite (spec.min) || ! std::isfinite (spec.max))
        {
            refuse (info, "the parameter " + id + " needs a max above its min");
            spec.max = spec.min + 1.0f;
        }
        const auto unit = text (from.unit);
        spec.unit = scripts::kept (unit);
        const double range = from.maxValue - from.minValue;
        const bool whole = from.type == yup::YdspElementType::int32 || from.type == yup::YdspElementType::int64;
        const int labels = from.discreteValues.size();
        if (labels >= 2 && std::abs (range - static_cast<double> (labels - 1)) < 1.0e-6)
        {
            // Labels one apart: a choice (YDSP spreads them evenly over the range)
            spec.taper = Taper::integer;
            spec.choices = scripts::kept (text (from.discreteValues.joinIntoString ("|")));
        }
        else if (labels >= 2)
        {
            refuse (info, "the values of " + id + " must be one apart: max: " + std::to_string (static_cast<int> (std::lround (from.minValue)) + labels - 1));
        }
        else if (from.type == yup::YdspElementType::boolean)
        {
            spec.min = 0.0f;
            spec.max = 1.0f;
            spec.taper = Taper::toggle;
        }
        else if (whole || (from.stepSize >= 1.0 && std::abs (from.stepSize - 1.0) < 1.0e-6))
        {
            spec.taper = Taper::integer;
        }
        else if (unit == "dB")
        {
            spec.taper = Taper::decibels;
        }
        else if (from.minValue > 0.0 && (unit == "Hz" || unit == "kHz" || (from.midValue && *from.midValue < from.minValue + 0.35 * range)))
        {
            spec.taper = Taper::logarithmic;
        }
        plan.slots.push_back (graph->getParameterSlot (from.name));
        plan.types.push_back (from.type);
        plan.discrete.push_back (spec.taper == Taper::integer || spec.taper == Taper::toggle ? 1 : 0);
        plan.logarithmic.push_back (spec.taper == Taper::logarithmic ? 1 : 0);
        info.params.push_back (spec);
    }
    info.latency = std::max (0, graph->getLatencySamples());
    return info.problems.size() == problemsBefore ? std::move (graph) : nullptr;
}
} // namespace

//==============================================================================
struct YdspHost::Compiled
{
    std::string source;
    std::shared_ptr<const ScriptInfo> info;
    Plan plan;
    std::unique_ptr<Graph> spare;  // the graph describe() made, for the first instance
};

YdspHost::YdspHost() = default;
YdspHost::~YdspHost() = default;

/** With the lock held. */
std::shared_ptr<YdspHost::Compiled> YdspHost::find (const std::string& source)
{
    for (auto it = known.begin(); it != known.end(); ++it)
        if ((*it)->source == source)
        {
            known.splice (known.begin(), known, it);
            return known.front();
        }
    auto c = std::make_shared<Compiled>();
    c->source = source;
    auto info = std::make_shared<ScriptInfo>();
    info->name = scripts::declared (source, "name");
    info->description = scripts::declared (source, "description");
    c->spare = compile (source, *info, c->plan);
    info->ok = c->spare != nullptr;
    c->info = std::move (info);
    known.push_front (c);
    if (known.size() > 32)
        known.pop_back();
    return c;
}

std::shared_ptr<const ScriptInfo> YdspHost::describe (const std::string& source)
{
    const std::lock_guard<std::mutex> guard (lock);
    return find (source)->info;
}

std::unique_ptr<ScriptInstance> YdspHost::make (const std::string& source)
{
    const std::lock_guard<std::mutex> guard (lock);
    const auto c = find (source);
    if (! c->info->ok)
        return nullptr;
    std::vector<std::unique_ptr<Graph>> graphs;
    if (c->spare != nullptr)
        graphs.push_back (std::move (c->spare));
    while (graphs.size() < (c->plan.perChannel ? 2u : 1u))
    {
        ScriptInfo again;
        Plan plan;
        auto g = compile (source, again, plan);
        if (g == nullptr)
            return nullptr;
        graphs.push_back (std::move (g));
    }
    return std::make_unique<Instance> (std::move (graphs), c->plan, c->info);
}

std::string YdspHost::tryOut (const std::string& source, float* load)
{
    const auto info = describe (source);
    if (! info->ok)
        return info->firstError();
    constexpr double rate = 48000.0;
    constexpr int block = 64, blocks = 750;  // a second
    std::vector<float> values (info->params.size() + 1, 0.0f), in[2], key (block), mod (block), out[2];
    for (std::size_t p = 0; p < info->params.size(); ++p)
        values[p] = info->params[p].def;
    for (int ch = 0; ch < 2; ++ch)
    {
        in[ch].resize (block);
        out[ch].resize (block);
    }
    const auto instance = make (source);
    if (instance == nullptr || ! instance->prepare (rate, block, values.data()))
        return "it can't run";

    AnalysisContext analysis;
    analysis.pitchHz = 87.3f;
    analysis.confidence = 1.0f;
    analysis.envelope = 0.3f;
    analysis.isPlaying = true;
    TempoContext tempo;
    tempo.beatsPerSample = tempo.bpm / (60.0 * rate);
    std::vector<double> times;
    double spent = 0.0;
    std::uint32_t noise = 1;
    for (int b = 0; b < blocks; ++b)
    {
        // A tuba-like saw with some noise, then silence
        const float level = b < blocks * 3 / 4 ? 0.3f : 0.0f;
        for (std::size_t i = 0; i < static_cast<std::size_t> (block); ++i)
        {
            const double t = static_cast<double> (b * block) + static_cast<double> (i);
            noise = noise * 1664525u + 1013904223u;
            const float saw = static_cast<float> (std::fmod (t * 87.3 / rate, 1.0) * 2.0 - 1.0);
            in[0][i] = level * (saw + 0.1f * (static_cast<float> (noise >> 16) / 32768.0f - 1.0f));
            in[1][i] = 0.8f * in[0][i];
            key[i] = in[1][i];
            mod[i] = 0.5f + 0.5f * static_cast<float> (std::sin (t * 0.001));
        }
        ScriptIO io;
        io.in[0] = in[0].data();
        io.in[1] = in[1].data();
        io.out[0] = out[0].data();
        io.out[1] = out[1].data();
        io.sidechain[0] = io.sidechain[1] = key.data();
        io.mod = mod.data();
        io.values = values.data();
        io.analysis = &analysis;
        tempo.beatAtBlockStart = tempo.beatsPerSample * static_cast<double> (b * block);
        io.tempo = &tempo;
        io.numSamples = block;
        const auto start = std::chrono::steady_clock::now();
        instance->process (io);
        times.push_back (std::chrono::duration<double> (std::chrono::steady_clock::now() - start).count());
        if ((spent += times.back()) > 1.0 && times.size() > 20)
            break;  // far too slow: no need to wait for the rest
    }
    // The median: other programs may take the processor away for a while
    const auto middle = times.begin() + static_cast<std::ptrdiff_t> (times.size() / 2);
    std::nth_element (times.begin(), middle, times.end());
    const auto share = static_cast<float> (*middle * rate / block);
    if (load != nullptr)
        *load = share;
    if (instance->hasBroken())
        return "it puts out something that is no number (a division by zero, the log or root of a negative number?)";
    if (share > maxLoad)
        return "it takes too long: " + std::to_string (static_cast<int> (std::lround (share * 100.0f))) + " % of the time there is";
    return {};
}

} // namespace tubarig
