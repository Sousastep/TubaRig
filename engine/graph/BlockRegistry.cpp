// SPDX-License-Identifier: GPL-2.0-or-later
#include "BlockRegistry.h"

#include "engine/blocks/Delay/DelayBlock.h"
#include "engine/blocks/Delay/EchoBlocks.h"
#include "engine/blocks/Delay/JbDelayBlock.h"
#include "engine/blocks/Delay/LooperBlock.h"
#include "engine/blocks/Delay/StutterBlock.h"
#include "engine/blocks/Dynamics/CompressorBlocks.h"
#include "engine/blocks/Dynamics/LimiterBlocks.h"
#include "engine/blocks/EQ/EqBlock.h"
#include "engine/blocks/Filter/FilterBlocks.h"
#include "engine/blocks/Filter/JbDjFilter.h"
#include "engine/blocks/Filter/JbLpfFilter.h"
#include "engine/blocks/Filter/PhaseRotatorBlock.h"
#include "engine/blocks/Filter/PortedFilters.h"
#include "engine/blocks/Filter/Resonators.h"
#include "engine/blocks/Gain/AutoGainBlock.h"
#include "engine/blocks/Gain/GainBlock.h"
#include "engine/blocks/Modulation/ChorusBlocks.h"
#include "engine/blocks/Modulation/FlangerPhaserBlocks.h"
#include "engine/blocks/Modulation/RotaryBlocks.h"
#include "engine/blocks/Modulation/TremoloBlocks.h"
#include "engine/blocks/IO/IOBlocks.h"
#include "engine/blocks/IO/VfxSendBlock.h"
#include "engine/blocks/Modulators/EnvWindowBlock.h"
#include "engine/blocks/Modulators/ModCrossfadeBlock.h"
#include "engine/blocks/Modulators/JbLfoBlock.h"
#include "engine/blocks/Modulators/ModulatorBlocks.h"
#include "engine/blocks/Drive/DistortionBlocks.h"
#include "engine/blocks/Drive/WavefolderBlocks.h"
#include "engine/blocks/Overdrive/OverdriveBlock.h"
#include "engine/blocks/Performance/SamplerBlock.h"
#include "engine/blocks/Performance/MetronomeBlock.h"
#include "engine/blocks/Performance/OverdubLooperBlock.h"
#include "engine/blocks/Performance/RissetDropBlock.h"
#include "engine/blocks/Overdrive/OverdriveVariants.h"
#include "engine/blocks/Pitch/FundamentalBlock.h"
#include "engine/blocks/Plugin/PluginBlock.h"
#include "engine/blocks/Script/ScriptBlock.h"
#include "engine/blocks/Pitch/PitchBlocks.h"
#include "engine/blocks/PitchTracker/PitchTrackerBlock.h"
#include "engine/blocks/Reverb/ReverbBlock.h"
#include "engine/blocks/Reverb/ReverbVariants.h"
#include "engine/blocks/Synth/SynthBlocks.h"
#include "engine/blocks/Routing/RoutingBlocks.h"

namespace tubarig
{

namespace
{
template <typename Block>
EffectNodePtr make()
{
    return std::make_shared<Block>();
}
} // namespace

BlockRegistry& BlockRegistry::getInstance()
{
    static BlockRegistry registry;
    return registry;
}

BlockRegistry::BlockRegistry()
{
    const char* io = blockCategories[0];
    const char* mods = blockCategories[1];
    const char* dyn = blockCategories[2];
    const char* eq = blockCategories[3];
    const char* pitch = blockCategories[4];
    const char* modulation = blockCategories[5];
    const char* drive = blockCategories[6];
    const char* space = blockCategories[7];
    const char* design = blockCategories[8];
    const char* performance = blockCategories[9];
    entries = {
        { "Input", "", &make<InputBlock>, io },
        { "Output", "", &make<OutputBlock>, io },
        { "Gain", "", &make<GainBlock>, io },
        { "Auto Gain", "", &make<AutoGainBlock>, io },
        { "Crossover", "2-band", &make<Crossover2Band>, io },
        { "Crossover", "3-band", &make<Crossover3Band>, io },
        { "Mixer", "", &make<MixerBlock>, io },
        { "Crossfade", "A/B", &make<CrossfadeBlock>, io },
        { "VFX Send", "", &make<VfxSendBlock>, io },
        { "Plugin", "", &make<PluginBlock>, io },
        { "Script", "", &make<ScriptBlock>, io },
        { "LFO", "Classic", &make<LfoBlock>, mods },
        { "LFO", "JB", &make<JbLfoBlock>, mods },
        { "Env Follower", "", &make<EnvelopeFollowerBlock>, mods },
        { "Env Window", "", &make<EnvWindowBlock>, mods },
        { "Mod Crossfade", "", &make<ModCrossfadeBlock>, mods },
        { "Compressor", "Clean", &make<CleanCompressor>, dyn },
        { "Compressor", "VCA", &make<VcaCompressor>, dyn },
        { "Compressor", "Vari-mu", &make<VariMuCompressor>, dyn },
        { "Compressor", "Opto", &make<OptoCompressor>, dyn },
        { "Limiter", "Clean", &make<CleanLimiter>, dyn },
        { "Limiter", "Brickwall", &make<BrickwallLimiter>, dyn },
        { "Limiter", "Modern", &make<ModernLimiter>, dyn },
        { "Limiter", "Clipper", &make<ClipperLimiter>, dyn },
        { "Noise Gate", "", &make<NoiseGate>, dyn },
        { "Transient Shaper", "LDR", &make<LdrTransientShaper>, dyn },
        { "EQ", "", &make<EqBlock>, eq },
        { "Filter", "JB LPF", &make<JbLpfFilter>, eq },
        { "Filter", "Dual-SVF", &make<DualSvfFilter>, eq },
        { "Filter", "OTA", &make<OtaFilter>, eq },
        { "Filter", "Sallen-Key", &make<SallenKeyFilter>, eq },
        { "Multimode Filter", "", &make<SvfFilterBlock>, eq },
        { "DJ Filter", "JB", &make<JbDjFilterBlock>, eq },
        { "DJ Filter", "Sweep", &make<DjFilterBlock>, eq },
        { "Phase Rotator", "", &make<PhaseRotatorBlock>, eq },
        { "Formant", "Cascade", &make<CascadeFormant>, eq },
        { "Formant", "Parallel", &make<ParallelFormant>, eq },
        { "Formant", "Peaking", &make<PeakingFormant>, eq },
        { "Formant", "Wah", &make<WahFormant>, eq },
        { "Comb", "Scream", &make<ScreamComb>, eq },
        { "Comb", "Pitch-tracked", &make<PitchTrackedComb>, eq },
        { "Comb", "Allpass", &make<AllpassComb>, eq },
        { "Comb", "Lowpass loop", &make<LowpassComb>, eq },
        { "Pitch Tracker", "", &make<PitchTrackerBlock>, pitch },
        { "Octaver", "Sub", &make<SubOctaver>, pitch },
        { "Octaver", "Sideband growl", &make<SidebandGrowl>, pitch },
        { "Octaver", "Octave-up fuzz", &make<OctaveFuzz>, pitch },
        { "Fundamental", "", &make<FundamentalBlock>, pitch },
        { "Pitch Shifter", "Microshift", &make<MicroshiftPitch>, pitch },
        { "Pitch Shifter", "Interval", &make<IntervalPitch>, pitch },
        { "Pitch Shifter", "Scale harmonizer", &make<ScalePitch>, pitch },
        { "Pitch Shifter", "Two-tap", &make<DelayPitchShifter>, pitch },
        { "Freq Shifter", "Bode SSB", &make<BodeShifter>, pitch },
        { "Freq Shifter", "Space shift", &make<SpaceShifter>, pitch },
        { "Tuba Synth", "Reese", &make<ReeseSynth>, pitch },
        { "Tuba Synth", "VPS orbit", &make<VpsSynth>, pitch },
        { "Chorus", "BBD clock matrix", &make<BbdChorus>, modulation },
        { "Chorus", "Velvet ensemble", &make<VelvetChorus>, modulation },
        { "Chorus", "Juno", &make<JunoChorus>, modulation },
        { "Chorus", "Supersaw animator", &make<SupersawChorus>, modulation },
        { "Chorus", "Wide ITD", &make<ItdChorus>, modulation },
        { "Tremolo", "Classic", &make<ClassicTremolo>, modulation },
        { "Tremolo", "Harmonic 2-band", &make<HarmonicTremolo2>, modulation },
        { "Tremolo", "Harmonic 3-band", &make<HarmonicTremolo3>, modulation },
        { "Flanger", "Through-zero", &make<ThroughZeroFlanger>, modulation },
        { "Flanger", "SSB", &make<SsbFlanger>, modulation },
        { "Flanger", "Barberpole", &make<BarberpoleFlanger>, modulation },
        { "Phaser", "Allpass", &make<AllpassPhaser>, modulation },
        { "Phaser", "Harmonic-tracked", &make<HarmonicPhaser>, modulation },
        { "Phaser", "Barberpole comb", &make<BarberpolePhaser>, modulation },
        { "Rotary", "Leslie", &make<LeslieRotary>, modulation },
        { "Rotary", "Univibe", &make<UnivibeRotary>, modulation },
        { "Rotary", "Scanner", &make<ScannerRotary>, modulation },
        { "Overdrive", "Simper", &make<SimperOverdrive>, drive },
        { "Overdrive", "Tape", &make<TapeOverdrive>, drive },
        { "Overdrive", "Triode", &make<TriodeOverdrive>, drive },
        { "Overdrive", "Transformer", &make<TransformerOverdrive>, drive },
        { "Overdrive", "Tube Screamer", &make<TubeScreamerOverdrive>, drive },
        { "Overdrive", "Console", &make<ConsoleOverdrive>, drive },
        { "Overdrive", "Tape 2", &make<Tape2Overdrive>, drive },
        { "Distortion", "Rectifier sag", &make<RectifierDistortion>, drive },
        { "Distortion", "RAT", &make<RatDistortion>, drive },
        { "Distortion", "High-gain amp", &make<HighGainDistortion>, drive },
        { "Distortion", "Push-pull", &make<PushPullDistortion>, drive },
        { "Distortion", "Heterodyne inverter", &make<HeterodyneDistortion>, drive },
        { "Wavefolder", "Buchla 259", &make<BuchlaWavefolder>, drive },
        { "Wavefolder", "Chebyshev", &make<ChebyshevWavefolder>, drive },
        { "Wavefolder", "Liquid", &make<LiquidWavefolder>, drive },
        { "Bitcrusher", "Pitch-hold", &make<PitchHoldBitcrusher>, drive },
        { "Cab", "Speaker excursion", &make<SpeakerCab>, drive },
        { "Delay", "JB", &make<JbDelayBlock>, space },  // the default Delay
        { "Delay", "Digital", &make<DelayBlock>, space },
        { "Delay", "BBD", &make<BbdDelay>, space },
        { "Delay", "Reverse", &make<ReverseDelay>, space },
        { "Delay", "Freq-shift spiral", &make<SpiralDelay>, space },
        { "Delay", "Dub", &make<DubDelay>, space },
        { "Granular", "Grain cloud", &make<GrainCloud>, space },
        { "Stutter", "", &make<StutterBlock>, space },
        { "Reverb", "Plate", &make<PlateReverb>, space },
        { "Reverb", "Freeverb", &make<FreeverbReverb>, space },
        { "Reverb", "Spring", &make<SpringReverb>, space },
        { "Reverb", "Room", &make<RoomReverb>, space },
        { "Reverb", "Velvet", &make<VelvetReverb>, space },
        { "Reverb", "Cloud", &make<CloudReverb>, space },
        { "Reverb", "Dark hall", &make<DarkHallReverb>, space },
        { "Reverb", "Coupled rooms", &make<CoupledReverb>, space },
        { "Reverb", "Thick", &make<ThickReverb>, space },
        { "Reverb", "Tiny", &make<TinyReverb>, space },
        { "PD Shaper", "Quadrature Chebyshev", &make<QuadratureChebyshev>, design },
        { "Metronome", "", &make<MetronomeBlock>, performance },
        { "Sampler", "", &make<SamplerBlock>, performance },
        { "Looper", "Dual-head", &make<LooperBlock>, performance },
        { "Looper", "Overdub", &make<OverdubLooperBlock>, performance },
        { "RissetDrop", "", &make<RissetDropBlock>, performance },
    };
}

void BlockRegistry::add (Entry entry)
{
    entries.push_back (entry);
}

EffectNodePtr BlockRegistry::create (const std::string& type, const std::string& variant) const
{
    for (const auto& e : entries)
    {
        if (type == e.type && (variant.empty() || variant == e.variant))
        {
            auto node = e.create();
            node->initialise();
            return node;
        }
    }
    return nullptr;
}

} // namespace tubarig
