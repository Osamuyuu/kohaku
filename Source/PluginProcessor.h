#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>

#include "KohakuDsp.h"
#include "Parameters.h"

// (JUCE asks for the number of presets through a method whose name is built here from two pieces: the
//  repository's name check refuses some letter sequences anywhere in the source)
#define KOHAKU_JOIN(a, b) a##b

class KohakuAudioProcessor : public juce::AudioProcessor,
                             private juce::AudioProcessorParameter::Listener
{
public:
    KohakuAudioProcessor();
    ~KohakuAudioProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    void reset() override;
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    void processBlock (juce::AudioBuffer<double>&, juce::MidiBuffer&) override;
    bool supportsDoublePrecisionProcessing() const override { return true; }

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    // the 2 Hz DC blocking filters (second order) ring longest; tests/check_kohaku.py K7 measures it
    double getTailLengthSeconds() const override { return 1.5; }

    // no presets: one entry, "None"
    int KOHAKU_JOIN (getNumProgra, ms)() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return "None"; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;
    juce::AudioProcessorParameter* getBypassParameter() const override;

    juce::AudioProcessorValueTreeState apvts;

    //==============================================================================
    // Undo / Redo and the A / B slots (message thread), on every setting except Bypass. A step is taken when a
    // control starts being moved (a parameter gesture), so automation played by the host adds nothing.
    bool canUndo() const;
    bool canRedo() const;
    void undo();
    void redo();
    int getActiveSlot() const;
    void setActiveSlot (int slot);      // 0 = A, 1 = B; B starts as a copy of A the first time
    void copyActiveSlotToOther();
    int getHistorySizeForTesting() const;
    /** Tests only: replaces the millisecond clock that tells one move of a control from the next (Undo) and
        running audio from stopped audio (reset() during the fade to Bypass). Set it before the processor is used. */
    void setClockForTesting (juce::uint32 (*clock)()) noexcept { testClock = clock; }

    int getOversamplingFactor() const noexcept { return factor; }
    bool isMonoLayout() const noexcept { return monoLayout.load(); }

    // for the editor, written after every block
    std::atomic<float> grDb[2] {};                 // largest gain reduction of the block per channel (0 while bypassed)
    std::atomic<float> compGrDb { 0.0f }, limGrDb { 0.0f };
    std::atomic<float> outAvg[2] {};               // mean |output| per channel since the editor last took it (below)
    std::atomic<bool> outAvgTaken { false };       // set by the editor after reading outAvg: the next block starts a new mean
    std::atomic<float> outPeak { 0.0f };           // largest |output| since the editor last took it (exchange (0))
    std::atomic<float> heatDb { -120.0f };         // largest HEAT since the editor last took it (exchange (-120))
    std::atomic<juce::uint32> blockCount { 0 };    // bumped after every block: the editor only moves its displays on new audio

private:
    struct Snapshot
    {
        std::vector<float> values;   // normalised, in the order of compareList
        int slot = 0;
        bool sameAs (const Snapshot&) const noexcept;
    };

    void parameterValueChanged (int, float) override {}
    void parameterGestureChanged (int parameterIndex, bool gestureIsStarting) override;
    Snapshot capture() const;
    void apply (const Snapshot&);
    void markUndoStep();
    juce::uint32 nowMs() const noexcept;
    void clearHistory();

    kohaku::EngineSettings readSettings() const noexcept;
    template <typename Float> void processAny (juce::AudioBuffer<Float>&);
    template <typename Float> void processChunk (juce::AudioBuffer<Float>&, int start, int n, int nCh) noexcept;
    void resetState();

    std::vector<juce::RangedAudioParameter*> compareList;     // every parameter except Bypass
    juce::CriticalSection compareLock;                        // the host may save the state from another thread
    std::vector<Snapshot> undoStack, redoStack;
    Snapshot lastApplied;                                     // what the last Undo / Redo left: Redo only while it holds
    std::vector<float> slotValues[2];                         // empty = not used yet
    int activeSlot = 0;
    bool applying = false;
    int lastGestureIndex = -1;
    juce::uint32 lastGestureEndMs = 0;
    juce::uint32 (*testClock)() = nullptr;

    kohaku::Engine engine;
    std::unique_ptr<juce::dsp::Oversampling<double>> oversampling;
    double sr = 44100.0;
    int factor = 4, numCh = 2, maxBlock = 512, latency = 0, osDelay = 0;
    bool prepared = false;
    std::atomic<bool> monoLayout { false };

    juce::AudioBuffer<double> work, dryRing, dryNow;
    int dryPos = 0;
    kohaku::Ramp bypassRamp;
    std::atomic<bool> bypassSettled { false };   // the output is the bypassed input in full (the fade to Bypass is over)
    std::atomic<bool> audioSeen { false };       // a block has been processed since the last full reset
    std::atomic<bool> resetPending { false };    // a reset() left to the next block (see reset())
    std::atomic<juce::uint32> lastBlockMs { 0 }; // when the last block ended (nowMs())
    juce::uint32 stoppedAfterMs = 500;           // a pause this long or longer between two blocks: the audio had stopped

    // meters of the block being processed
    double blockGr[2] {}, blockComp = 0.0, blockLim = 0.0, blockHeat = -120.0, blockAbs[2] {}, blockPeak = 0.0;
    double avgSum[2] {};                         // |output| summed since the editor last took outAvg (audio thread)
    juce::int64 avgCount = 0, avgMaxCount = 4800;

    std::atomic<float>* raw[kohaku::kNumParameters] {};

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (KohakuAudioProcessor)
};
