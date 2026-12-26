#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <algorithm>
#include <cstring>

using namespace kohaku;

namespace
{
    constexpr int kMaxUndoSteps = 100;
    constexpr juce::uint32 kSameGestureMs = 400;   // moves of one control less than this apart are one undo step

    enum Raw { rCompIn, rThresh, rRatio, rCompAttack, rCompRec, rGain, rLimIn, rLevel, rLimAttack, rLimRec, rLink,
               rDrive, rSat, rMix, rOutput, rBypass };

    const juce::String& idOf (int k)
    {
        static const juce::String* ids[kNumParameters] = { &pid::compIn, &pid::compThresh, &pid::compRatio, &pid::compAttack,
                                                           &pid::compRecovery, &pid::compGain, &pid::limIn, &pid::limLevel,
                                                           &pid::limAttack, &pid::limRecovery, &pid::link, &pid::drive, &pid::sat,
                                                           &pid::mix, &pid::output, &pid::bypass };
        return *ids[k];
    }

    // Inf and NaN, tested by bit pattern so that no compiler option can optimise the test away
    template <typename Float>
    inline bool isFiniteSample (Float v) noexcept
    {
        if constexpr (sizeof (Float) == 4)
        {
            juce::uint32 u;
            std::memcpy (&u, &v, sizeof (u));
            return (u & 0x7f800000u) != 0x7f800000u;
        }
        else
        {
            juce::uint64 u;
            std::memcpy (&u, &v, sizeof (u));
            return (u & 0x7ff0000000000000ull) != 0x7ff0000000000000ull;
        }
    }

    void storeMax (std::atomic<float>& slot, float v) noexcept
    {
        float cur = slot.load();
        while (v > cur && ! slot.compare_exchange_weak (cur, v)) {}
    }

    /** The oversampling factor: the smallest of 1, 2, 4, 8 that brings the rate to 176.4 kHz or more (else 8). */
    int factorFor (double rate) noexcept
    {
        for (int f : { 1, 2, 4, 8 })
            if (rate * f >= 176400.0 - 1.0e-6)
                return f;
        return 8;
    }

    /** How much of the oversampling's latency is on the way up (host samples): where an impulse's peak comes out. JUCE
        only tells the sum of both ways, whose filters differ in length. */
    int measureUpsamplingDelay (juce::dsp::Oversampling<double>& os, int channels, int maxBlock, int factor)
    {
        juce::AudioBuffer<double> b (channels, maxBlock);
        b.clear();
        b.setSample (0, 0, 1.0);
        double peak = 0.0;
        int at = 0;
        const int blocks = (int) std::ceil (os.getLatencyInSamples() / maxBlock) + 1;
        for (int k = 0; k < blocks; ++k)
        {
            const auto up = os.processSamplesUp (juce::dsp::AudioBlock<const double> (b));
            for (int i = 0; i < (int) up.getNumSamples(); ++i)
                if (const double v = std::abs (up.getSample (0, i)); v > peak)
                {
                    peak = v;
                    at = k * maxBlock * factor + i;
                }
            b.clear();
        }
        os.reset();
        return juce::roundToInt ((double) at / factor);
    }
}

/** While one of these exists the audio thread keeps the settings it had (a count: loading a state and an A / B
    switch may overlap, on two threads). */
struct KohakuAudioProcessor::SettingsChange
{
    explicit SettingsChange (KohakuAudioProcessor& p) : owner (p) { owner.settingsWriters.fetch_add (1); }
    ~SettingsChange()
    {
        owner.settingsVersion.fetch_add (1);
        owner.settingsWriters.fetch_sub (1);
    }
    KohakuAudioProcessor& owner;
    JUCE_DECLARE_NON_COPYABLE (SettingsChange)
};

const EngineSettings& KohakuAudioProcessor::takeSettings() noexcept
{
    settingsSwitched = false;
    if (settingsWriters.load() == 0)
    {
        const auto version = settingsVersion.load();
        const auto s = readSettings();
        if (settingsWriters.load() == 0 && settingsVersion.load() == version)
        {
            lastSettings = s;
            settingsSwitched = version != lastSettingsVersion;
            lastSettingsVersion = version;
        }
    }
    return lastSettings;
}

KohakuAudioProcessor::KohakuAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "KOHAKU", createParameterLayout())
{
    for (int k = 0; k < kNumParameters; ++k)
    {
        raw[k] = apvts.getRawParameterValue (idOf (k));
        const auto* p = apvts.getParameter (idOf (k));
        defaults[k] = p->convertFrom0to1 (p->getDefaultValue());
    }

    for (auto* p : getParameters())
        if (auto* rp = dynamic_cast<juce::RangedAudioParameter*> (p))
            if (rp->paramID != pid::bypass)
            {
                compareList.push_back (rp);
                rp->addListener (this);
            }
    jassert (compareList.size() < 31);      // (a bit of Mask each, and one is kOtherSlot)
}

KohakuAudioProcessor::~KohakuAudioProcessor()
{
    for (auto* rp : compareList)
        rp->removeListener (this);
}

bool KohakuAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto in = layouts.getMainInputChannelSet();
    const auto out = layouts.getMainOutputChannelSet();
    return in == out && (out == juce::AudioChannelSet::mono() || out == juce::AudioChannelSet::stereo());
}

EngineSettings KohakuAudioProcessor::readSettings() const noexcept
{
    auto value = [this] (int k) { const float v = raw[k]->load(); return isFiniteSample (v) ? v : defaults[k]; };
    auto on = [value] (int k) { return value (k) > 0.5f; };
    auto idx = [value] (int k) { return juce::roundToInt (value (k)); };
    EngineSettings s;
    s.compIn = on (rCompIn);
    s.threshold = idx (rThresh);
    s.ratio = idx (rRatio);
    s.compSlow = idx (rCompAttack) == 1;
    s.compRecovery = idx (rCompRec);
    s.gain = idx (rGain);
    s.limIn = on (rLimIn);
    s.limLevel = idx (rLevel);
    s.limSlow = idx (rLimAttack) == 1;
    s.limRecovery = idx (rLimRec);
    s.link = on (rLink);
    s.driveDb = (double) value (rDrive);
    s.sat = on (rSat);
    s.mix = juce::jlimit (0.0, 1.0, (double) value (rMix) / 100.0);
    s.outputDb = (double) value (rOutput);
    return s;
}

void KohakuAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    sr = sampleRate;
    numCh = juce::jlimit (1, kMaxChannels, getTotalNumOutputChannels());
    monoLayout.store (numCh == 1);
    maxBlock = juce::jmax (64, samplesPerBlock);
    factor = factorFor (sampleRate);

    // The oversampling filters' latency is a whole number of samples at the internal rate but not always at the
    // host rate: it is topped up with a plain delay at the internal rate (JUCE's own integer-latency option uses
    // an allpass that bends the phase).
    oversampling.reset();
    osDelay = 0;
    latency = 0;
    if (factor > 1)
    {
        oversampling = std::make_unique<juce::dsp::Oversampling<double>> (
            (size_t) numCh, (size_t) juce::roundToInt (std::log2 ((double) factor)),
            juce::dsp::Oversampling<double>::filterHalfBandFIREquiripple, true, false);
        oversampling->initProcessing ((size_t) maxBlock);
        const double filters = oversampling->getLatencyInSamples();          // e.g. 59.5
        osDelay = juce::roundToInt ((std::ceil (filters - 1.0e-6) - filters) * factor);
        latency = juce::roundToInt (filters + (double) osDelay / factor);
    }
    setLatencySamples (latency);
    const int upDelay = oversampling != nullptr ? measureUpsamplingDelay (*oversampling, numCh, maxBlock, factor) : 0;

    engine.prepare (sampleRate, factor, numCh, maxBlock, osDelay, juce::jmax (0, latency - upDelay));
    work.setSize (kMaxChannels, maxBlock);
    dryNow.setSize (kMaxChannels, maxBlock);
    dryRing.setSize (kMaxChannels, juce::jmax (1, latency));
    bypassRamp.setup (sampleRate, kRampSeconds);
    // half a second more than the longest block the host said it would send (see reset())
    stoppedAfterMs = 500 + (juce::uint32) std::ceil (1000.0 * maxBlock / sampleRate);
    avgMaxCount = (juce::int64) std::ceil (0.1 * sampleRate);    // the VU mean: no older than 0.1 s if nobody reads it
    prepared = true;
    resetState();
}

// Everything that remembers earlier audio starts again from silence and from the current settings.
// Hosts call this between two renders (VST3 setProcessing (false), Audio Unit Reset) without prepareToPlay().
void KohakuAudioProcessor::reset()
{
    // JUCE's Audio Unit wrapper also calls reset() when the host switches Bypass on through the Audio Unit's
    // bypass property, whether or not audio is running at that moment. While it runs, clearing the delayed input
    // and jumping the bypass fade would replace the 20 ms cross-fade with a gap of one latency and an instant
    // switch. So with Bypass on, the fade towards it not finished and audio processed since the last reset, the
    // reset is left to the next block: if that comes stoppedAfterMs or more after the last block, the audio had
    // stopped and everything is cleared before it is processed; if it comes sooner, nothing is cleared.
    if (raw[rBypass]->load() > 0.5f && ! bypassSettled.load() && audioSeen.load())
    {
        resetPending.store (true);
        return;
    }
    resetState();
}

void KohakuAudioProcessor::resetState()
{
    if (! prepared)
        return;
    if (oversampling != nullptr)
        oversampling->reset();
    work.clear();
    dryRing.clear();
    dryNow.clear();
    dryPos = 0;
    avgSum[0] = avgSum[1] = 0.0;
    avgCount = 0;
    engine.reset (takeSettings());
    bypassRamp.setCurrentAndTarget (raw[rBypass]->load() > 0.5f ? 1.0 : 0.0);
    bypassSettled.store (raw[rBypass]->load() > 0.5f);
    audioSeen.store (false);
    resetPending.store (false);
}

template <typename Float>
void KohakuAudioProcessor::processAny (juce::AudioBuffer<Float>& buffer)
{
    juce::ScopedNoDenormals noDenormals;

    const int n = buffer.getNumSamples();
    for (int c = getTotalNumInputChannels(); c < getTotalNumOutputChannels(); ++c)
        buffer.clear (c, 0, n);
    const int nCh = juce::jmin (numCh, buffer.getNumChannels());
    if (n <= 0 || nCh <= 0 || ! prepared)
        return;

    // a reset() that waited for this block (see reset()): carried out if the audio had stopped in between
    if (resetPending.exchange (false) && nowMs() - lastBlockMs.load() >= stoppedAfterMs)
        resetState();

    const auto& settings = takeSettings();
    engine.set (settings, settingsSwitched);
    const bool bypassOn = raw[rBypass]->load() > 0.5f;
    bypassRamp.setTarget (bypassOn ? 1.0 : 0.0);

    blockGr[0] = blockGr[1] = blockComp = blockLim = 0.0;
    blockHeat = -120.0;
    blockAbs[0] = blockAbs[1] = blockPeak = 0.0;
    for (int start = 0; start < n; start += maxBlock)
        processChunk (buffer, start, juce::jmin (maxBlock, n - start), nCh);

    // the VU meter's input: the mean |output| of all the audio since the editor last read it, not of this block
    // only (with small blocks and low notes one block's mean depends on where in the wave the block falls)
    if (outAvgTaken.exchange (false) || avgCount > avgMaxCount)
    {
        avgSum[0] = avgSum[1] = 0.0;
        avgCount = 0;
    }
    for (int c = 0; c < nCh; ++c)
        avgSum[c] += blockAbs[c];
    avgCount += n;
    for (int c = 0; c < 2; ++c)
    {
        const int src = juce::jmin (c, nCh - 1);
        grDb[c].store (bypassOn ? 0.0f : (float) blockGr[src]);
        outAvg[c].store ((float) (avgSum[src] / (double) avgCount));
    }
    compGrDb.store (bypassOn ? 0.0f : (float) blockComp);
    limGrDb.store (bypassOn ? 0.0f : (float) blockLim);
    storeMax (outPeak, (float) blockPeak);
    storeMax (heatDb, (float) blockHeat);

    bypassSettled.store (! bypassRamp.isMoving() && bypassRamp.getCurrent() >= 1.0);
    lastBlockMs.store (nowMs());
    audioSeen.store (true);
    blockCount.fetch_add (1);
}

template <typename Float>
void KohakuAudioProcessor::processChunk (juce::AudioBuffer<Float>& buffer, int start, int n, int nCh) noexcept
{
    double* io[kMaxChannels] = { work.getWritePointer (0), work.getWritePointer (1) };

    // 1) the input, NaN and Inf taken as silence; the dry copy delayed by the latency (Bypass)
    const int ringLen = dryRing.getNumSamples();
    int pos = dryPos;
    for (int c = 0; c < nCh; ++c)
    {
        const Float* x = buffer.getReadPointer (c, start);
        double* ring = dryRing.getWritePointer (c);
        double* d = dryNow.getWritePointer (c);
        pos = dryPos;
        for (int i = 0; i < n; ++i)
        {
            const double v = isFiniteSample (x[i]) ? (double) x[i] : 0.0;
            io[c][i] = v;
            if (latency > 0)
            {
                d[i] = ring[pos];
                ring[pos] = v;
                if (++pos == ringLen)
                    pos = 0;
            }
            else
            {
                d[i] = v;
            }
        }
    }
    dryPos = pos;

    // 2) input transformer, 3) compressor and class A at the internal rate, 4) output transformer
    engine.processInput (io, n);
    if (oversampling != nullptr)
    {
        juce::dsp::AudioBlock<double> block (io, (size_t) nCh, 0, (size_t) n);
        auto up = oversampling->processSamplesUp (juce::dsp::AudioBlock<const double> (block));
        double* ups[kMaxChannels] = { up.getChannelPointer (0), nCh > 1 ? up.getChannelPointer (1) : nullptr };
        engine.processInternal (ups, (int) up.getNumSamples());
        oversampling->processSamplesDown (block);
    }
    else
    {
        engine.processInternal (io, n);
    }
    engine.processOutput (io, n);

    for (int c = 0; c < nCh; ++c)
    {
        blockGr[c] = juce::jmax (blockGr[c], engine.grDb[c]);
        if (! engine.channelIsFinite (c))      // (no input can do this, but should it happen the channel starts again)
            engine.resetChannel (c);
    }
    blockComp = juce::jmax (blockComp, engine.compGrDb);
    blockLim = juce::jmax (blockLim, engine.limGrDb);
    blockHeat = juce::jmax (blockHeat, engine.heatDb);

    // 5) Bypass: a 20 ms cross-fade to the delayed input. Fully bypassed, the output is that input itself (not
    //    y + (dry - y), which rounds, and loses the input altogether should y ever be huge).
    for (int i = 0; i < n; ++i)
    {
        const double bp = bypassRamp.next();
        for (int c = 0; c < nCh; ++c)
        {
            const double dry = dryNow.getSample (c, i);
            double y = io[c][i];
            if (! std::isfinite (y))
                y = 0.0;
            auto o = (Float) (bp >= 1.0 ? dry : y + (dry - y) * bp);
            if (! isFiniteSample (o))       // (after the conversion: a finite double can be too large for a float)
                o = (Float) 0;
            buffer.getWritePointer (c, start)[i] = o;
            blockAbs[c] += std::abs ((double) o);
            blockPeak = juce::jmax (blockPeak, std::abs ((double) o));
        }
    }
}

void KohakuAudioProcessor::processBlock (juce::AudioBuffer<float>& b, juce::MidiBuffer&)  { processAny (b); }
void KohakuAudioProcessor::processBlock (juce::AudioBuffer<double>& b, juce::MidiBuffer&) { processAny (b); }

juce::AudioProcessorParameter* KohakuAudioProcessor::getBypassParameter() const
{
    return apvts.getParameter (pid::bypass);
}

juce::AudioProcessorEditor* KohakuAudioProcessor::createEditor()
{
    return new KohakuAudioProcessorEditor (*this);
}

//==============================================================================
namespace
{
    /** Two values of one parameter that are not the same setting (a loaded state may be a rounding away). */
    bool isOtherValue (float a, float b) noexcept { return std::abs (a - b) > 1.0e-6f; }

    /** Two slots with other settings; one that has not been used yet differs from every one that has. */
    bool isOtherSlot (const std::vector<float>& a, const std::vector<float>& b) noexcept
    {
        return ! std::equal (a.begin(), a.end(), b.begin(), b.end(), [] (float x, float y) { return ! isOtherValue (x, y); });
    }
}

bool KohakuAudioProcessor::Snapshot::differsFrom (const Snapshot& o, Mask mask) const noexcept
{
    if (slot != o.slot || values.size() != o.values.size())
        return true;
    for (size_t i = 0; i < values.size(); ++i)
        if (((mask >> i) & 1u) != 0 && isOtherValue (values[i], o.values[i]))
            return true;
    return (mask & kOtherSlot) != 0 && isOtherSlot (other, o.other);
}

KohakuAudioProcessor::Snapshot KohakuAudioProcessor::capture() const
{
    Snapshot s;
    s.values.reserve (compareList.size());
    for (auto* rp : compareList)
        s.values.push_back (rp->getValue());
    const juce::ScopedLock sl (compareLock);
    s.slot = activeSlot;
    s.other = slotValues[1 - activeSlot];
    return s;
}

// Not called with compareLock held: setting a parameter calls into the host. Only what is in the mask is set.
void KohakuAudioProcessor::apply (const Snapshot& s, Mask mask)
{
    const auto current = capture();
    {
        const juce::ScopedLock sl (compareLock);
        if (s.slot != activeSlot)
        {
            slotValues[activeSlot] = current.values;   // leaving a slot (undoing an A / B switch) keeps what it held
            activeSlot = s.slot;
        }
        if ((mask & kOtherSlot) != 0)
            slotValues[1 - activeSlot] = s.other;
    }
    if ((mask & kAllParameters) == 0)
        return;                                        // (a Copy: nothing the audio thread would have to hear of)
    const SettingsChange change (*this);
    applying = true;
    for (size_t i = 0; i < compareList.size() && i < s.values.size(); ++i)
        if (((mask >> i) & 1u) != 0 && std::abs (compareList[i]->getValue() - s.values[i]) > 1.0e-7f)
        {
            compareList[i]->beginChangeGesture();
            compareList[i]->setValueNotifyingHost (s.values[i]);
            compareList[i]->endChangeGesture();
        }
    applying = false;
}

void KohakuAudioProcessor::parameterGestureChanged (int parameterIndex, bool starting)
{
    // gestures come from this plug-in's own controls; automation played by the host has none
    if (applying || ! juce::MessageManager::existsAndIsCurrentThread())
        return;
    const auto now = nowMs();
    if (starting)
    {
        Mask bit = 0;
        for (size_t i = 0; i < compareList.size(); ++i)
            if (compareList[i]->getParameterIndex() == parameterIndex)
                bit = (Mask) 1 << i;
        const bool sameMove = parameterIndex == lastGestureIndex && now - lastGestureEndMs < kSameGestureMs;
        const auto cur = capture();
        const juce::ScopedLock sl (compareLock);
        if (! sameMove || undoStack.empty())
            pushUndoStep (cur, bit);
        touched |= bit;
    }
    else
    {
        lastGestureIndex = parameterIndex;
        lastGestureEndMs = now;
    }
}

juce::uint32 KohakuAudioProcessor::nowMs() const noexcept
{
    return testClock != nullptr ? testClock() : juce::Time::getMillisecondCounter();
}

// (compareLock is held)
void KohakuAudioProcessor::pushUndoStep (const Snapshot& cur, Mask mask)
{
    // if nothing of the newest step (nor of this one) has changed since it was taken, it has nothing left to undo:
    // this step takes its place
    if (! undoStack.empty() && ! undoStack.back().state.differsFrom (cur, undoStack.back().mask | mask))
        undoStack.back() = { cur, mask };
    else
        undoStack.push_back ({ cur, mask });
    if ((int) undoStack.size() > kMaxUndoSteps)
        undoStack.erase (undoStack.begin());
}

/** True if something was changed in the plug-in since the last Undo / Redo: the Redo steps no longer follow then.
    (compareLock is held) */
bool KohakuAudioProcessor::changedSinceApply (const Snapshot& now) const noexcept
{
    return lastApplied.values.empty() || lastApplied.differsFrom (now, touched);
}

/** The slots and which one is active are saved with the project but are no parameters: the host has to be told that
    the project has changed. */
void KohakuAudioProcessor::savedStateChanged()
{
    updateHostDisplay (juce::AudioProcessor::ChangeDetails().withNonParameterStateChanged (true));
}

void KohakuAudioProcessor::clearHistory()
{
    const juce::ScopedLock sl (compareLock);
    undoStack.clear();
    redoStack.clear();
    lastApplied = {};
    touched = 0;
}

bool KohakuAudioProcessor::canUndo() const
{
    const auto cur = capture();
    const juce::ScopedLock sl (compareLock);
    for (const auto& s : undoStack)
        if (s.state.differsFrom (cur, s.mask))
            return true;
    return false;
}

bool KohakuAudioProcessor::canRedo() const
{
    const auto cur = capture();
    const juce::ScopedLock sl (compareLock);
    return ! redoStack.empty() && ! changedSinceApply (cur);
}

// (Undo, Redo, an A / B switch and a Copy come between two moves of one control: the move after one of them is a step
//  of its own, however soon it follows the move before)
void KohakuAudioProcessor::undo()
{
    lastGestureIndex = -1;
    const auto cur = capture();
    Step target;
    {
        const juce::ScopedLock sl (compareLock);
        while (! undoStack.empty() && ! undoStack.back().state.differsFrom (cur, undoStack.back().mask))
            undoStack.pop_back();
        if (undoStack.empty())
            return;
        // (taken off, not left for Redo to find: the host moving that control again would make it look undoable once
        //  more, and the steps before it could not be reached while automation plays)
        target = undoStack.back();
        undoStack.pop_back();
        if (changedSinceApply (cur))
            redoStack.clear();
        redoStack.push_back ({ cur, target.mask });
    }
    applyStep (target, cur.slot);
}

void KohakuAudioProcessor::applyStep (const Step& target, int slotBefore)
{
    apply (target.state, target.mask);
    const auto now = capture();
    {
        const juce::ScopedLock sl (compareLock);
        lastApplied = now;
        touched = 0;
    }
    if (now.slot != slotBefore || (target.mask & kOtherSlot) != 0)
        savedStateChanged();
}

void KohakuAudioProcessor::redo()
{
    lastGestureIndex = -1;
    const auto cur = capture();
    Step target;
    {
        const juce::ScopedLock sl (compareLock);
        if (redoStack.empty())
            return;
        if (changedSinceApply (cur))
        {
            redoStack.clear();
            return;
        }
        target = redoStack.back();
        redoStack.pop_back();
        pushUndoStep (cur, target.mask);
    }
    applyStep (target, cur.slot);
}

int KohakuAudioProcessor::getActiveSlot() const
{
    const juce::ScopedLock sl (compareLock);
    return activeSlot;
}

int KohakuAudioProcessor::getHistorySizeForTesting() const
{
    const juce::ScopedLock sl (compareLock);
    return (int) (undoStack.size() + redoStack.size());
}

void KohakuAudioProcessor::setActiveSlot (int slot)
{
    slot = juce::jlimit (0, 1, slot);
    if (slot == getActiveSlot())
        return;
    lastGestureIndex = -1;
    const auto cur = capture();
    Snapshot target;
    {
        const juce::ScopedLock sl (compareLock);
        pushUndoStep (cur, kAllParameters);
        touched = kAllParameters | kOtherSlot;      // (what is changed there ends Redo too: a Copy done again would overwrite it)
        slotValues[activeSlot] = cur.values;
        if (slotValues[slot].empty())
            slotValues[slot] = lastApplied.other = cur.values;     // (a slot opened for the first time is no change)
        target.values = slotValues[slot];
        target.slot = slot;
        activeSlot = slot;
    }
    apply (target, kAllParameters);
    savedStateChanged();
}

void KohakuAudioProcessor::copyActiveSlotToOther()
{
    const auto cur = capture();
    if (! isOtherSlot (cur.values, cur.other))
        return;
    lastGestureIndex = -1;
    {
        const juce::ScopedLock sl (compareLock);
        pushUndoStep (cur, kOtherSlot);
        touched |= kOtherSlot;
        slotValues[activeSlot] = cur.values;
        slotValues[1 - activeSlot] = cur.values;
    }
    savedStateChanged();
}

//==============================================================================
void KohakuAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    juce::XmlElement root ("KohakuState");
    root.setAttribute ("version", 1);
    if (auto xml = apvts.copyState().createXml())
        root.addChildElement (xml.release());

    // the A / B slots
    const auto cur = capture();
    auto* compare = root.createNewChildElement ("Compare");
    const juce::ScopedLock sl (compareLock);
    compare->setAttribute ("active", activeSlot);
    for (int k = 0; k < 2; ++k)
    {
        const auto& v = k == activeSlot ? cur.values : slotValues[k];
        if (v.size() != compareList.size())
            continue;
        auto* slot = compare->createNewChildElement ("Slot");
        slot->setAttribute ("index", k);
        for (size_t i = 0; i < compareList.size(); ++i)
            slot->setAttribute (compareList[i]->paramID, (double) compareList[i]->convertFrom0to1 (v[i]));
    }
    copyXmlToBinary (root, destData);
}

void KohakuAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    auto xml = getXmlFromBinary (data, sizeInBytes);
    if (xml == nullptr || ! xml->hasTagName ("KohakuState"))
        return;
    if (auto* st = xml->getChildByName (apvts.state.getType()))
    {
        // a parameter the saved state does not have goes to its default; JUCE would otherwise leave whatever
        // value the instance had before
        auto tree = juce::ValueTree::fromXml (*st);
        for (auto* p : getParameters())
            if (auto* rp = dynamic_cast<juce::RangedAudioParameter*> (p))
                if (! tree.getChildWithProperty ("id", rp->paramID).isValid())
                {
                    juce::ValueTree v ("PARAM");
                    v.setProperty ("id", rp->paramID, nullptr);
                    v.setProperty ("value", rp->convertFrom0to1 (rp->getDefaultValue()), nullptr);
                    tree.appendChild (v, nullptr);
                }
        // ... and so does one whose saved value is no number (NaN would silence the plug-in, and be saved again)
        for (auto v : tree)
            if (auto* rp = apvts.getParameter (v.getProperty ("id").toString()))
                if (! isFiniteSample ((float) v.getProperty ("value")))
                    v.setProperty ("value", rp->convertFrom0to1 (rp->getDefaultValue()), nullptr);
        const SettingsChange change (*this);
        apvts.replaceState (tree);
    }

    clearHistory();     // loading a project is not something to undo step by step
    const juce::ScopedLock sl (compareLock);
    slotValues[0].clear();
    slotValues[1].clear();
    activeSlot = 0;
    if (auto* compare = xml->getChildByName ("Compare"))
    {
        activeSlot = juce::jlimit (0, 1, compare->getIntAttribute ("active", 0));
        for (auto* slot : compare->getChildWithTagNameIterator ("Slot"))
        {
            const int k = slot->getIntAttribute ("index", -1);
            if (k < 0 || k > 1)
                continue;
            auto& v = slotValues[k];
            v.clear();
            for (auto* rp : compareList)   // a slot saved before a parameter existed gets its default
            {
                const auto plain = (float) slot->getDoubleAttribute (rp->paramID);
                v.push_back (slot->hasAttribute (rp->paramID) && isFiniteSample (plain) ? rp->convertTo0to1 (plain)
                                                                                        : rp->getDefaultValue());
            }
        }
    }
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new KohakuAudioProcessor();
}
