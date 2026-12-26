#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>

#include "KohakuDsp.h"
#include "Parameters.h"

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
    int getNumPrograms() override { return 1; }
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
    // control starts being moved (a parameter gesture), and it belongs to that control (an A / B switch: to all of
    // them; Copy: to the slot it overwrites). Automation played by the host has no gesture: it adds no step, and
    // Undo / Redo leave alone what it moved.
    bool canUndo() const;
    bool canRedo() const;
    void undo();
    void redo();
    int getActiveSlot() const;
    void setActiveSlot (int slot);      // 0 = A, 1 = B; B starts as a copy of A the first time
    void copyActiveSlotToOther();       // does nothing if both hold the same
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
    /** What an undo step belongs to: one bit per entry of compareList, and one for what the other slot holds (Copy). */
    using Mask = juce::uint32;
    static constexpr Mask kOtherSlot = (Mask) 1 << 31;
    static constexpr Mask kAllParameters = ~kOtherSlot;

    struct Snapshot
    {
        std::vector<float> values;   // normalised, in the order of compareList
        std::vector<float> other;    // what the slot that is not active holds (empty = not used yet)
        int slot = 0;
        /** Another slot, or another value of something in the mask. */
        bool differsFrom (const Snapshot&, Mask) const noexcept;
    };
    struct Step
    {
        Snapshot state;
        Mask mask = kAllParameters;
    };

    void parameterValueChanged (int, float) override {}
    void parameterGestureChanged (int parameterIndex, bool gestureIsStarting) override;
    Snapshot capture() const;
    void apply (const Snapshot&, Mask);
    void applyStep (const Step&, int slotBefore);
    void pushUndoStep (const Snapshot&, Mask);
    bool changedSinceApply (const Snapshot& now) const noexcept;
    void savedStateChanged();
    juce::uint32 nowMs() const noexcept;
    void clearHistory();

    kohaku::EngineSettings readSettings() const noexcept;
    template <typename Float> void processAny (juce::AudioBuffer<Float>&);
    template <typename Float> void processChunk (juce::AudioBuffer<Float>&, int start, int n, int nCh) noexcept;
    void resetState();

    std::vector<juce::RangedAudioParameter*> compareList;     // every parameter except Bypass
    juce::CriticalSection compareLock;                        // the host may save the state from another thread
    std::vector<Step> undoStack, redoStack;
    Snapshot lastApplied;                                     // what the last Undo / Redo left: Redo only while it holds
    Mask touched = 0;                                         // ... in what was changed in the plug-in since
    std::vector<float> slotValues[2];                         // empty = not used yet
    int activeSlot = 0;
    bool applying = false;
    int lastGestureIndex = -1;
    juce::uint32 lastGestureEndMs = 0;
    juce::uint32 (*testClock)() = nullptr;

    // A / B, Undo and loading a state write many parameters one after the other while audio may be running: the
    // engine takes the settings before or after such a change, never half of it (see SettingsChange, takeSettings)
    struct SettingsChange;
    std::atomic<int> settingsWriters { 0 };
    std::atomic<juce::uint32> settingsVersion { 0 };
    kohaku::EngineSettings lastSettings;                      // audio thread, these three
    juce::uint32 lastSettingsVersion = 0;
    bool settingsSwitched = false;                            // the settings just taken include such a change
    const kohaku::EngineSettings& takeSettings() noexcept;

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
    float defaults[kohaku::kNumParameters] {};                // plain values, taken where a host has set NaN

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (KohakuAudioProcessor)
};
