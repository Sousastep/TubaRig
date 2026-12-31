// SPDX-License-Identifier: GPL-2.0-or-later
// Compiles and runs YDSP sources for the Script block: the app, tubarig-render and the tests, on the
// Mac only for now.
#pragma once

#include "engine/core/ScriptHost.h"

#include <list>
#include <mutex>

namespace yup
{
class YdspAudioGraph;
}

namespace tubarig
{

/** The compiler. Keeps what it learned about the last sources, so asking again costs nothing.

    What a source must be, beyond correct YDSP: one or two sound outputs; up to two sound inputs
    (left, right), and any of these by name: `sidechain` (or sidechainL, sidechainR), `mod` (0..1),
    `pitch` (Hz), `env` (how loud the tuba is); float streams; no event inputs; imports only from the
    standard library (std.*), so that a rig carries all it needs. */
class YdspHost final : public ScriptHost
{
public:
    YdspHost();
    ~YdspHost() override;

    std::shared_ptr<const ScriptInfo> describe (const std::string& source) override;
    std::unique_ptr<ScriptInstance> make (const std::string& source) override;
    std::string tryOut (const std::string& source, float* load = nullptr) override;

    static constexpr int maxParams = 48;
    static constexpr double maxStateBytes = 256.0 * 1024.0 * 1024.0;
    static constexpr float maxLoad = 0.6f;  // of the time, for tryOut()

private:
    struct Compiled;
    std::shared_ptr<Compiled> find (const std::string& source);

    std::mutex lock;
    std::list<std::shared_ptr<Compiled>> known;  // the last used first
};

} // namespace tubarig
