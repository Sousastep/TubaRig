// SPDX-License-Identifier: GPL-2.0-or-later
#include "AlsaDuplex.h"

#include <alsa/asoundlib.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstring>
#include <pthread.h>
#include <sched.h>

namespace tubarig::player
{

namespace
{
struct Card
{
    int index = -1;
    std::string id, name;
    bool input = false, output = false;
};

std::vector<Card> findCards()
{
    std::vector<Card> cards;
    snd_ctl_card_info_t* info = nullptr;
    snd_pcm_info_t* pcm = nullptr;
    snd_ctl_card_info_alloca (&info);
    snd_pcm_info_alloca (&pcm);
    for (int index = -1; snd_card_next (&index) >= 0 && index >= 0;)
    {
        snd_ctl_t* control = nullptr;
        if (snd_ctl_open (&control, ("hw:" + std::to_string (index)).c_str(), SND_CTL_NONBLOCK) < 0)
            continue;
        if (snd_ctl_card_info (control, info) >= 0)
        {
            Card card { index, snd_ctl_card_info_get_id (info), snd_ctl_card_info_get_name (info), false, false };
            const auto has = [&] (snd_pcm_stream_t stream)
            {
                snd_pcm_info_set_device (pcm, 0);
                snd_pcm_info_set_subdevice (pcm, 0);
                snd_pcm_info_set_stream (pcm, stream);
                return snd_ctl_pcm_info (control, pcm) >= 0;
            };
            card.input = has (SND_PCM_STREAM_CAPTURE);
            card.output = has (SND_PCM_STREAM_PLAYBACK);
            cards.push_back (card);
        }
        snd_ctl_close (control);
    }
    return cards;
}

std::string lower (std::string s)
{
    std::transform (s.begin(), s.end(), s.begin(), [] (unsigned char c) { return static_cast<char> (std::tolower (c)); });
    return s;
}

std::string describe (const char* what, int error)
{
    return std::string (what) + ": " + snd_strerror (error);
}
} // namespace

//==============================================================================
/** One direction: interleaved S32, S24_3 or S16 on the wire, whichever the interface takes first. */
struct AlsaDuplex::Stream
{
    snd_pcm_t* pcm = nullptr;
    snd_pcm_format_t format = SND_PCM_FORMAT_UNKNOWN;
    int channels = 0, bytes = 0;
    std::vector<unsigned char> wire;  // one block (output: the prefill's silence too)

    Stream() = default;
    Stream (const Stream&) = delete;
    Stream& operator= (const Stream&) = delete;
    ~Stream()
    {
        if (pcm != nullptr)
            snd_pcm_close (pcm);
    }

    std::string open (const std::string& id, snd_pcm_stream_t direction, const AlsaSettings& s)
    {
        const char* what = direction == SND_PCM_STREAM_CAPTURE ? "input" : "output";
        if (const int e = snd_pcm_open (&pcm, id.c_str(), direction, SND_PCM_NONBLOCK | SND_PCM_NO_AUTO_RESAMPLE | SND_PCM_NO_AUTO_FORMAT); e < 0)
            return describe (what, e);  // busy: an error, not a wait
        snd_pcm_nonblock (pcm, 0);

        snd_pcm_hw_params_t* hw = nullptr;
        snd_pcm_hw_params_alloca (&hw);
        if (const int e = snd_pcm_hw_params_any (pcm, hw); e < 0)
            return describe (what, e);
        if (const int e = snd_pcm_hw_params_set_access (pcm, hw, SND_PCM_ACCESS_RW_INTERLEAVED); e < 0)
            return describe (what, e);
        for (const auto f : { SND_PCM_FORMAT_S32_LE, SND_PCM_FORMAT_S24_3LE, SND_PCM_FORMAT_S16_LE })
            if (snd_pcm_hw_params_set_format (pcm, hw, f) >= 0)
            {
                format = f;
                break;
            }
        if (format == SND_PCM_FORMAT_UNKNOWN)
            return std::string (what) + ": no sample format in common";
        unsigned int most = 0;
        snd_pcm_hw_params_get_channels_max (hw, &most);
        channels = static_cast<int> (std::min (most, 64u));
        bytes = snd_pcm_format_physical_width (format) / 8;
        if (const int e = snd_pcm_hw_params_set_channels (pcm, hw, static_cast<unsigned int> (channels)); e < 0)
            return describe (what, e);
        if (const int e = snd_pcm_hw_params_set_rate (pcm, hw, static_cast<unsigned int> (s.rate), 0); e < 0)
            return std::string (what) + ": can't run at " + std::to_string (s.rate) + " Hz";
        if (const int e = snd_pcm_hw_params_set_period_size (pcm, hw, static_cast<snd_pcm_uframes_t> (s.block), 0); e < 0)
            return std::string (what) + ": can't use blocks of " + std::to_string (s.block);
        // The input's buffer is roomier: it costs no latency, and an overrun loses more than a click
        const auto wanted = static_cast<snd_pcm_uframes_t> (s.block * (direction == SND_PCM_STREAM_CAPTURE ? std::max (4, s.periods) : s.periods));
        if (const int e = snd_pcm_hw_params_set_buffer_size (pcm, hw, wanted); e < 0)
            return std::string (what) + ": can't buffer " + std::to_string (wanted) + " samples";
        if (const int e = snd_pcm_hw_params (pcm, hw); e < 0)
            return describe (what, e);

        snd_pcm_sw_params_t* sw = nullptr;
        snd_pcm_sw_params_alloca (&sw);
        snd_pcm_uframes_t boundary = 0;
        snd_pcm_sw_params_current (pcm, sw);
        snd_pcm_sw_params_get_boundary (sw, &boundary);
        snd_pcm_sw_params_set_start_threshold (pcm, sw, boundary);  // started by restart() only
        snd_pcm_sw_params_set_avail_min (pcm, sw, static_cast<snd_pcm_uframes_t> (s.block));
        if (const int e = snd_pcm_sw_params (pcm, sw); e < 0)
            return describe (what, e);
        wire.assign (static_cast<std::size_t> (s.block * channels * bytes), 0);
        return {};
    }

    /** The whole block or an error. */
    int transfer (int frames, bool reading) noexcept
    {
        auto* p = wire.data();
        while (frames > 0)
        {
            const auto n = reading ? snd_pcm_readi (pcm, p, static_cast<snd_pcm_uframes_t> (frames)) : snd_pcm_writei (pcm, p, static_cast<snd_pcm_uframes_t> (frames));
            if (n == -EINTR)
                continue;
            if (n < 0)
                return static_cast<int> (n);
            p += n * channels * bytes;
            frames -= static_cast<int> (n);
        }
        return 0;
    }

    void toFloat (std::vector<std::vector<float>>& dest, int frames) const noexcept
    {
        const auto* p = wire.data();
        for (int i = 0; i < frames; ++i)
            for (int ch = 0; ch < channels; ++ch, p += bytes)
            {
                float v = 0.0f;
                if (bytes == 4)
                {
                    std::int32_t x;
                    std::memcpy (&x, p, 4);
                    v = static_cast<float> (x) * (1.0f / 2147483648.0f);
                }
                else if (bytes == 3)
                    v = static_cast<float> (static_cast<std::int32_t> (static_cast<std::uint32_t> (p[0]) << 8 | static_cast<std::uint32_t> (p[1]) << 16 | static_cast<std::uint32_t> (p[2]) << 24)) * (1.0f / 2147483648.0f);
                else
                {
                    std::int16_t x;
                    std::memcpy (&x, p, 2);
                    v = static_cast<float> (x) * (1.0f / 32768.0f);
                }
                dest[static_cast<std::size_t> (ch)][static_cast<std::size_t> (i)] = v;
            }
    }

    void fromFloat (const std::vector<std::vector<float>>& src, int frames) noexcept
    {
        auto* p = wire.data();
        for (int i = 0; i < frames; ++i)
            for (int ch = 0; ch < channels; ++ch, p += bytes)
            {
                const float s = src[static_cast<std::size_t> (ch)][static_cast<std::size_t> (i)];
                const double v = std::isfinite (s) ? std::clamp (static_cast<double> (s), -1.0, 1.0) : 0.0;
                if (bytes == 2)
                {
                    const auto x = static_cast<std::int16_t> (std::lrint (v * 32767.0));
                    std::memcpy (p, &x, 2);
                    continue;
                }
                const auto x = static_cast<std::int32_t> (std::lrint (v * 2147483647.0));
                if (bytes == 4)
                    std::memcpy (p, &x, 4);
                else
                {
                    const auto u = static_cast<std::uint32_t> (x);
                    p[0] = static_cast<unsigned char> (u >> 8);
                    p[1] = static_cast<unsigned char> (u >> 16);
                    p[2] = static_cast<unsigned char> (u >> 24);
                }
            }
    }
};

//==============================================================================
AlsaDuplex::AlsaDuplex (Process p)
    : process (std::move (p))
{
}

AlsaDuplex::~AlsaDuplex() { close(); }

std::string AlsaDuplex::listCards()
{
    std::string text;
    for (const auto& c : findCards())
        text += "  " + c.name + " (" + c.id + ")" + (c.input ? " in" : "") + (c.output ? " out" : "") + "\n";
    return text.empty() ? "  none\n" : text;
}

std::string AlsaDuplex::open (const AlsaSettings& s, const std::function<void()>& prepare)
{
    close();
    settings = s;
    const Card* chosen = nullptr;
    const auto cards = findCards();
    for (const auto& c : cards)
        if (chosen == nullptr && c.input && c.output
            && (s.device.empty() || lower (c.name).find (lower (s.device)) != std::string::npos || lower (c.id) == lower (s.device)))
            chosen = &c;
    if (chosen == nullptr)
        return s.device.empty() ? "no audio interface with inputs and outputs" : "no audio interface called \"" + s.device + "\"";

    name = chosen->name;
    const auto id = "hw:" + std::to_string (chosen->index);
    in = std::make_unique<Stream>();
    out = std::make_unique<Stream>();
    auto error = in->open (id, SND_PCM_STREAM_CAPTURE, s);
    if (error.empty())
        error = out->open (id, SND_PCM_STREAM_PLAYBACK, s);
    if (error.empty())
        if (const int e = snd_pcm_link (in->pcm, out->pcm); e < 0)
            error = describe ("linking input and output", e);
    if (! error.empty())
    {
        in.reset();
        out.reset();
        return name + " " + error;
    }

    numIns = in->channels;
    numOuts = out->channels;
    const auto length = static_cast<std::size_t> (s.block);
    inBuffers.assign (static_cast<std::size_t> (numIns), std::vector<float> (length));
    outBuffers.assign (static_cast<std::size_t> (numOuts), std::vector<float> (length));
    inPointers.clear();
    outPointers.clear();
    for (auto& b : inBuffers)
        inPointers.push_back (b.data());
    for (auto& b : outBuffers)
        outPointers.push_back (b.data());

    prepare();
    stop = lost = false;
    lostError = 0;
    thread = std::thread ([this] { run(); });
    return {};
}

void AlsaDuplex::close()
{
    stop = true;
    if (thread.joinable())
        thread.join();
    in.reset();
    out.reset();
}

std::string AlsaDuplex::getLostReason() const
{
    const int e = lostError.load();
    return e == 0 ? std::string() : e == -ENODEV ? "unplugged" : e == -ETIMEDOUT ? "stopped sending audio" : snd_strerror (e);
}

int AlsaDuplex::restart()
{
    snd_pcm_drop (in->pcm);
    snd_pcm_drop (out->pcm);
    if (const int e = snd_pcm_prepare (in->pcm); e < 0)
        return e;
    if (snd_pcm_state (out->pcm) != SND_PCM_STATE_PREPARED)
        if (const int e = snd_pcm_prepare (out->pcm); e < 0)
            return e;
    std::fill (out->wire.begin(), out->wire.end(), static_cast<unsigned char> (0));
    for (int k = 0; k < settings.periods; ++k)
        if (const int e = out->transfer (settings.block, false); e < 0)
            return e;
    return snd_pcm_start (in->pcm);  // linked: the output too
}

void AlsaDuplex::run()
{
    sched_param param {};
    param.sched_priority = 80;
    realtime = pthread_setschedparam (pthread_self(), SCHED_FIFO, &param) == 0;
    pthread_setname_np (pthread_self(), "tubarig-audio");

    using Clock = std::chrono::steady_clock;
    int error = restart();
    int failures = 0;  // restarts in a row without a block between
    while (! stop.load (std::memory_order_relaxed))
    {
        if (error == 0)
        {
            const int ready = snd_pcm_wait (in->pcm, 1000);
            error = ready == 0 ? -ETIMEDOUT : ready < 0 ? ready : in->transfer (settings.block, true);
        }
        if (error == 0)
        {
            const auto began = Clock::now();
            in->toFloat (inBuffers, settings.block);
            process (inPointers.data(), numIns, outPointers.data(), numOuts, settings.block);
            out->fromFloat (outBuffers, settings.block);
            const auto ns = static_cast<std::uint64_t> (std::chrono::duration_cast<std::chrono::nanoseconds> (Clock::now() - began).count());
            error = out->transfer (settings.block, false);
            loadNs.fetch_add (ns, std::memory_order_relaxed);
            loadBlocks.fetch_add (1, std::memory_order_relaxed);
            if (ns > worstNs.load (std::memory_order_relaxed))
                worstNs.store (ns, std::memory_order_relaxed);
            blocks.fetch_add (1, std::memory_order_relaxed);
            if (error == 0)
                failures = 0;
        }
        if (error == 0)
            continue;
        if (error == -EPIPE && ++failures < 20)
        {
            xruns.fetch_add (1, std::memory_order_relaxed);
            error = restart();
            continue;
        }
        lostError = error;
        lost.store (true, std::memory_order_release);
        break;
    }
    snd_pcm_drop (in->pcm);
    snd_pcm_drop (out->pcm);
}

AlsaDuplex::Load AlsaDuplex::takeLoad()
{
    const double period = 1.0e9 * settings.block / settings.rate;
    const auto ns = loadNs.exchange (0), n = loadBlocks.exchange (0), worst = worstNs.exchange (0);
    return { n > 0 ? static_cast<double> (ns) / static_cast<double> (n) / period : 0.0, static_cast<double> (worst) / period };
}

} // namespace tubarig::player
