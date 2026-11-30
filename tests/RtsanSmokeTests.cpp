// SPDX-License-Identifier: GPL-2.0-or-later
// Proves RealtimeSanitizer is really active in the rtsan build: an allocation inside a
// [[clang::nonblocking]] function must abort. Compiled out of normal builds.
#if TUBARIG_RTSAN

#include <gtest/gtest.h>

#include "engine/graph/BlockRegistry.h"
#include "engine/graph/Engine.h"

#include <cstdlib>
#include <vector>

namespace
{
[[clang::optnone]] void allocateInRealtimeContext() [[clang::nonblocking]]
{
    void* p = std::malloc (64);
    std::free (p);
}
} // namespace

TEST (RtsanSmoke, AllocationInNonblockingFunctionIsCaught)
{
    EXPECT_DEATH (allocateInRealtimeContext(), "RealtimeSanitizer");
}

namespace
{
/** A badly behaved block: allocates on the audio thread. */
class AllocatingBlock final : public tubarig::EffectNode
{
public:
    tubarig::BlockInfo info() const override
    {
        tubarig::BlockInfo b;
        b.type = "TestAllocating";
        b.inputs = { { "in", 1 } };
        b.outputs = { { "out", 1 } };
        return b;
    }
    void prepare (double, int) override {}
    void reset() noexcept override {}
    void process (tubarig::AudioPorts&, tubarig::ControlPorts&, int) noexcept override
    {
        void* p = allocate (128);  // through a volatile pointer, so it can't be optimised away
        std::free (p);
    }
    static inline void* (*volatile allocate) (std::size_t) = std::malloc;
};
} // namespace

// Engine::process is the audio-thread entry point; RTSan must see through it into blocks
TEST (RtsanSmoke, AllocationInsideABlockIsCaught)
{
    tubarig::BlockRegistry::getInstance().add ({ "TestAllocating", "", [] { return tubarig::EffectNodePtr (std::make_shared<AllocatingBlock>()); } });

    tubarig::Engine engine;
    engine.prepare (48000.0, 64);
    tubarig::RigDescription rig;
    rig.nodes = { { "in", "Input", "", {} }, { "bad", "TestAllocating", "", {} }, { "out", "Output", "", {} } };
    rig.cords = { { "in", "bad", 0, 0 }, { "bad", "out", 0, 0 } };
    ASSERT_EQ (engine.setRigNow (rig), "");

    std::vector<float> in (64), l (64), r (64);
    const float* ins[] = { in.data() };
    float* outs[] = { l.data(), r.data() };
    EXPECT_DEATH (engine.process (ins, 1, outs, 2, 64), "RealtimeSanitizer");
}

#endif
