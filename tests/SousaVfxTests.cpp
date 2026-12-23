// SPDX-License-Identifier: GPL-2.0-or-later
// 14e (PLAN_VFX): the human's SousaVFX as a factory file, played from made-up signals and compared with what the
// original patch does (measured with scripts/sousavfx-reference).
#include "engine/visuals/SceneBlocks.h"
#include "engine/visuals/VisualPlayer.h"

#include <gtest/gtest.h>

#include <cmath>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <map>
#include <set>
#include <sstream>

using namespace tubarig;

namespace
{
enum Byte { brightness, radius, divisionHi, divisionLo, width, curve, rotation, fadeIn, fadeOut, peak, pattern, gradient, mask, hue, hueSpan, volume, volumeSwing, saturation };

/** What the band does at one moment. */
struct Moment
{
    float bass = 0.0f, tuba = 0.0f, drums = 0.0f;  // the three VFX Sends
    LooperState bassLoop = LooperState::stopped, drumLoop = LooperState::stopped;
    bool plays = false, stutters = false;
};

/** The factory file, fed with snapshots. */
struct SousaVfx
{
    explicit SousaVfx (std::uint64_t seed = 1)
    {
        EXPECT_TRUE (VisualModel::loadFromFile (yup::File (TUBARIG_FACTORY_DIR).getChildFile ("SousaVFX.tubavfx.json"), model).wasOk());
        auto c = visuals::compile (BindingDescription::fromModel (model), seed, state);
        EXPECT_EQ (c.error, "");
        if (c.program == nullptr)
            return;
        c.program->layout = 1;
        sources = c.program->sources;
        player.setProgram (std::move (c.program));
    }

    /** Goes on until `until` seconds; each(t, bytes) after every frame. 120 BPM, 4/4: a bar is 2 s. */
    void play (double until, const std::function<Moment (double)>& band, const std::function<void (double, const BellBytes&)>& each)
    {
        for (; static_cast<double> (sample) < until * 48000.0; sample += VisualSnapshot::every)
        {
            const auto m = band (static_cast<double> (sample) / 48000.0);
            if (lastDrumLoop == LooperState::stopping && m.drumLoop == LooperState::stopped)
                ++finishes;
            lastDrumLoop = m.drumLoop;
            VisualSnapshot s;
            s.sample = static_cast<std::uint64_t> (sample);
            s.layout = 1;
            s.beat = static_cast<double> (sample) / 24000.0;
            for (std::size_t i = 0; i < sources.size(); ++i)
            {
                const auto& id = sources[i].id;
                auto& slot = s.slots[i];
                if (id == "looper")
                    slot.a = static_cast<float> (m.drumLoop), slot.d = finishes;
                else if (id == "looper2")
                    slot.a = static_cast<float> (m.bassLoop);
                else if (sources[i].kind == VisualSourceRef::Kind::gate)
                    slot.a = m.plays ? 0.0f : 1.0f;  // how closed
                else if (sources[i].kind == VisualSourceRef::Kind::binding)
                    slot.b = m.stutters ? 1.0f : 0.0f;
                else
                    slot.a = id == "vfx send" ? m.bass : id == "vfx send2" ? m.drums : m.tuba;
            }
            player.push (s);
            while (player.isReady())
            {
                const double t = player.getNextSample() / 48000.0;
                each (t, player.step().bytes);
            }
        }
    }

    scenes::Status status() const { return scenes::unpack (player.getProgram()->blocks->getOutput ("scenes", 3)); }

    VisualModel model;
    BindingCompiler::State state;
    std::vector<VisualSourceRef> sources;
    VisualPlayer player;
    std::int64_t sample = 0;
    std::uint32_t finishes = 0;
    LooperState lastDrumLoop = LooperState::stopped;
};

/** A song of 40 s: drums (6 s), a bass line while it is recorded (12 s), a solo over it (12 s), the drum loop runs out. */
constexpr double songSeconds = 40.0;
Moment song (double s)
{
    Moment m;
    const auto wave = static_cast<float> (0.5 - 0.5 * std::cos (3.14159265358979 * s));  // once a bar
    if (s < 0.5)
        return m;
    if (s < 6.0)
        m.drumLoop = LooperState::recording, m.drums = 0.3f + 0.6f * wave;
    else if (s < 18.0)
        m.drumLoop = LooperState::playing, m.bassLoop = LooperState::recording, m.plays = true, m.bass = wave, m.drums = 0.3f;
    else if (s < 30.0)
        m.drumLoop = LooperState::playing, m.bassLoop = LooperState::playing, m.plays = s > 18.5, m.tuba = wave, m.drums = 0.3f;
    else if (s < 32.0)
        m.drumLoop = LooperState::stopping;
    return m;
}

double divisionsOf (const BellBytes& b) { return b[divisionHi] + b[divisionLo] / 256.0; }

/** How far a byte with its low byte turned, in turns. */
double turned (const BellBytes& a, const BellBytes& b, std::size_t high, std::size_t low)
{
    const int d = (b[high] * 256 + b[low]) - (a[high] * 256 + a[low]);
    return static_cast<double> (static_cast<std::int16_t> (d)) / 65536.0;
}
} // namespace

TEST (SousaVfx, PlaysSongsAsTheOriginal)
{
    constexpr int songs = 40;
    SousaVfx s;
    std::map<int, std::set<int>> looks, patterns;           // by slot
    std::set<int> turns, gradients, masks;                  // hundredths of a turn per bar
    std::set<std::vector<int>> combinations;
    std::map<int, std::pair<int, int>> moved;               // by look: least and most of its byte
    int forward = 0, backward = 0, drifted = 0, widths = 0;

    struct Part { double from = 0.0, to = 0.0; };
    const Part parts[] = { { 1.5, 5.9 }, { 7.0, 17.9 }, { 20.0, 29.9 } };
    BellBytes first {}, last {};
    std::map<int, std::pair<int, int>> range;
    double turn = 0.0, shift = 0.0;
    s.play (songs * songSeconds, [] (double t) { return song (std::fmod (t, songSeconds)); },
            [&] (double t, const BellBytes& b)
            {
                if (b[mask] == 0)
                    ASSERT_FALSE (divisionsOf (b) > 3.5 && divisionsOf (b) < 4.5) << t;
                const double at = std::fmod (t, songSeconds);
                for (int p = 0; p < 3; ++p)
                {
                    const auto& part = parts[p];
                    if (at < part.from || at > part.to)
                        continue;
                    if (at - part.from < 1.0 / 260.0)
                    {
                        first = last = b;
                        range.clear();
                        turn = shift = 0.0;
                    }
                    turn += turned (last, b, rotation, 18);
                    shift += turned (last, b, gradient, 19);
                    last = b;
                    for (const int i : { static_cast<int> (radius), static_cast<int> (width), static_cast<int> (curve), static_cast<int> (brightness) })
                    {
                        auto [it, isNew] = range.try_emplace (i, b[static_cast<std::size_t> (i)], b[static_cast<std::size_t> (i)]);
                        it->second = { std::min<int> (it->second.first, b[static_cast<std::size_t> (i)]), std::max<int> (it->second.second, b[static_cast<std::size_t> (i)]) };
                    }
                    if (part.to - at > 1.0 / 260.0)
                        continue;

                    // The part is over
                    const auto status = s.status();
                    ASSERT_EQ (status.slot, p + 1) << t;
                    const int look = status.drawn[static_cast<std::size_t> (p)];
                    looks[p].insert (look);
                    patterns[p].insert (b[pattern]);
                    if (p == 0)
                        combinations.insert ({ status.drawn[0], status.drawn[1], status.drawn[2] });
                    masks.insert (b[mask]);
                    const double bars = (part.to - part.from) / 2.0;
                    gradients.insert (static_cast<int> (std::lround (shift / bars * 100.0)));
                    EXPECT_TRUE (b[fadeIn] == 0 || b[fadeOut] == 0) << "only one edge is ever bright";
                    EXPECT_LE (std::max (b[fadeIn], b[fadeOut]), 192);
                    const bool drifts = divisionsOf (first) != divisionsOf (b);
                    if (! drifts)  // a drift that turns around turns the arms too
                        turns.insert (static_cast<int> (std::lround (std::abs (turn) / bars * 100.0)));
                    if (look == 2)
                        ++widths, drifted += drifts ? 1 : 0;
                    else
                        EXPECT_FALSE (drifts) << "look " << look;
                    if (look == 3)
                        EXPECT_LE (divisionsOf (b), 6.0);
                    // Only what the look is about moves
                    const int about[] = { radius, width, curve, brightness };
                    for (int l = 0; l < 4; ++l)
                    {
                        const auto r = range[about[l]];
                        if (l + 1 == look)
                        {
                            auto [it, isNew] = moved.try_emplace (look, r.first, r.second);
                            it->second = { std::min (it->second.first, r.first), std::max (it->second.second, r.second) };
                            EXPECT_GT (r.second - r.first, 40) << "look " << look;
                        }
                        else
                            EXPECT_EQ (r.first, r.second) << "look " << look << " moves byte " << about[l];
                    }
                    (turn > 0.0 ? forward : backward) += 1;
                }
            });

    EXPECT_EQ (looks[0], (std::set<int> { 1, 2 }));
    EXPECT_EQ (looks[1], (std::set<int> { 1, 2, 3 }));
    EXPECT_EQ (looks[2], (std::set<int> { 1, 2, 4 }));
    EXPECT_GE (combinations.size(), 8u);  // of ten
    for (const int p : { 0, 1 })
        for (const int n : patterns[p])
            EXPECT_LE (n, 4);
    EXPECT_GE (patterns[2].size(), 8u);  // of 13
    EXPECT_LE (*patterns[2].rbegin(), 12);
    EXPECT_EQ (masks, (std::set<int> { 0, 1 }));
    for (const int t : turns)
        EXPECT_TRUE ((std::set<int> { 77, 83, 91, 111, 125, 143 }).count (t) == 1) << t;
    EXPECT_EQ (gradients, (std::set<int> { -67, -50, -33, -25, 25, 33, 50, 67 }));
    EXPECT_GT (forward, 20);
    EXPECT_GT (backward, 20);
    EXPECT_GT (drifted, widths / 4);
    EXPECT_LT (drifted, widths * 3 / 4);
    EXPECT_EQ (moved[1].first, 0);
    EXPECT_EQ (moved[1].second, 255);
    EXPECT_EQ (moved[2].second, 255);
    EXPECT_NEAR (moved[3].first, 77, 1);   // 0.3
    EXPECT_NEAR (moved[3].second, 179, 1); // 0.7
    EXPECT_NEAR (moved[4].first, 13, 1);   // 20 of 255, at 66 %
    EXPECT_NEAR (moved[4].second, 168, 1);
}

TEST (SousaVfx, RestsAfterTwelveSecondsAndComesBack)
{
    SousaVfx s;
    std::map<int, BellBytes> at;  // by tenths of a second
    const auto band = [] (double t)
    {
        Moment m;
        if (t > 0.5 && t < 2.0)
            m.plays = true, m.bass = 0.5f;
        else if (t >= 200.0 && t < 210.0)  // over the bass loop, a solo; then the loop stutters alone
            m.bassLoop = LooperState::playing, m.plays = t < 205.0, m.tuba = 0.5f, m.stutters = t >= 207.0;
        return m;
    };
    std::map<int, int> slots;
    s.play (212.0, band, [&] (double t, const BellBytes& b)
            {
                at[static_cast<int> (t * 10.0)] = b;
                slots[static_cast<int> (t * 10.0)] = s.status().slot;
            });
    EXPECT_EQ (slots[130], 2);
    EXPECT_EQ (slots[160], 0);
    EXPECT_EQ (at[170][brightness], 0) << "dark for 3 s";
    EXPECT_EQ (at[200][brightness], 168);
    EXPECT_EQ (at[200][radius], 255);
    EXPECT_NEAR (at[200][curve], 127, 1);
    EXPECT_EQ (at[200][pattern], 0);
    EXPECT_EQ (at[200][mask], 1) << "no seam at rest";
    EXPECT_NEAR (divisionsOf (at[1000]) - divisionsOf (at[920]), 1.0, 0.3) << "one more every 4 bars";
    int least = 255, most = 0;
    for (int t = 200; t < 900; ++t)
        least = std::min<int> (least, at[t][width]), most = std::max<int> (most, at[t][width]);
    EXPECT_NEAR (least, 64, 3);
    EXPECT_NEAR (most, 219, 3);
    EXPECT_NE (at[1000][hue], at[1100][hue]) << "new colors every 90 s";
    EXPECT_EQ (at[600][hue], at[1000][hue]);

    // Playing ends it, without its long dark
    EXPECT_EQ (slots[2010], 3);
    EXPECT_EQ (at[2010][mask], 0);
    EXPECT_GT (at[2010][brightness], 60);
    EXPECT_EQ (slots[2065], 3);
    EXPECT_EQ (slots[2080], 2) << "the bass loop stutters while the tuba rests";
}

/** For comparing with the original by hand: TUBARIG_VFX_SCENARIO is a file as scripts/sousavfx-reference reads, and
    TUBARIG_VFX_OUT gets the same table as it writes. */
TEST (SousaVfx, DISABLED_PlaysAScenario)
{
    const char *in = std::getenv ("TUBARIG_VFX_SCENARIO"), *out = std::getenv ("TUBARIG_VFX_OUT");
    ASSERT_TRUE (in != nullptr && out != nullptr);
    std::vector<std::pair<double, Moment>> moments;
    std::ifstream file (in);
    constexpr LooperState states[] = { LooperState::stopped, LooperState::recording, LooperState::playing, LooperState::stopping };
    double t = 0.0, bar = 0.0, bass = 0.0, tuba = 0.0, drums = 0.0;
    int bassLoop = 0, plays = 0, drumLoop = 0, solo = 0, stutters = 0, newSong = 0;
    while (file >> t >> bar >> bass >> tuba >> drums >> bassLoop >> plays >> drumLoop >> solo >> stutters >> newSong)
        moments.push_back ({ t, { static_cast<float> (bass), static_cast<float> (tuba), static_cast<float> (drums), states[bassLoop & 3], states[drumLoop & 3], plays != 0, stutters != 0 } });
    ASSERT_FALSE (moments.empty());
    std::ofstream table (out);
    std::size_t next = 0;
    SousaVfx s;
    s.play (moments.back().first,
            [&] (double at)
            {
                while (next + 1 < moments.size() && moments[next].first < at)
                    ++next;
                return moments[next].second;
            },
            [&] (double at, const BellBytes& b)
            {
                table << at;
                for (std::size_t i = 0; i < 18; ++i)
                    table << "," << static_cast<int> (b[i]);
                table << "\n";
            });
}
