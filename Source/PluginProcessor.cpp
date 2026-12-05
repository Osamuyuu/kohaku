#include "PluginProcessor.h"
#include "PluginEditor.h"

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
}

KohakuAudioProcessor::KohakuAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "KOHAKU", createParameterLayout())
{
    for (int k = 0; k < kNumParameters; ++k)
        raw[k] = apvts.getRawParameterValue (idOf (k));

    for (auto* p : getParameters())
        if (auto* rp = dynamic_cast<juce::RangedAudioParameter*> (p))
            if (rp->paramID != pid::bypass)
            {
                compareList.push_back (rp);
                rp->addListener (this);
            }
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
    auto on = [this] (int k) { return raw[k]->load() > 0.5f; };
    auto idx = [this] (int k) { return juce::roundToInt (raw[k]->load()); };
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
    s.driveDb = (double) raw[rDrive]->load();
    s.sat = on (rSat);
    s.mix = juce::jlimit (0.0, 1.0, (double) raw[rMix]->load() / 100.0);
    s.outputDb = (double) raw[rOutput]->load();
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

    engine.prepare (sampleRate, factor, numCh, maxBlock, osDelay);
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
    engine.reset (readSettings());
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

    engine.set (readSettings());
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
bool KohakuAudioProcessor::Snapshot::sameAs (const Snapshot& o) const noexcept
{
    if (slot != o.slot || values.size() != o.values.size())
        return false;
    for (size_t i = 0; i < values.size(); ++i)
        if (std::abs (values[i] - o.values[i]) > 1.0e-6f)
            return false;
    return true;
}

KohakuAudioProcessor::Snapshot KohakuAudioProcessor::capture() const
{
    Snapshot s;
    s.values.reserve (compareList.size());
    for (auto* rp : compareList)
        s.values.push_back (rp->getValue());
    const juce::ScopedLock sl (compareLock);
    s.slot = activeSlot;
    return s;
}

// Not called with compareLock held: setting a parameter calls into the host.
void KohakuAudioProcessor::apply (const Snapshot& s)
{
    const auto current = capture();
    {
        const juce::ScopedLock sl (compareLock);
        if (s.slot != activeSlot)
        {
            slotValues[activeSlot] = current.values;   // leaving a slot (undoing an A / B switch) keeps what it held
            activeSlot = s.slot;
        }
    }
    applying = true;
    for (size_t i = 0; i < compareList.size() && i < s.values.size(); ++i)
        if (std::abs (compareList[i]->getValue() - s.values[i]) > 1.0e-7f)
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
        const bool sameMove = parameterIndex == lastGestureIndex && now - lastGestureEndMs < kSameGestureMs;
        if (! sameMove || undoStack.empty())
            markUndoStep();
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

void KohakuAudioProcessor::markUndoStep()
{
    const auto cur = capture();
    const juce::ScopedLock sl (compareLock);
    if (undoStack.empty() || ! undoStack.back().sameAs (cur))
        undoStack.push_back (cur);
    if ((int) undoStack.size() > kMaxUndoSteps)
        undoStack.erase (undoStack.begin());
}

void KohakuAudioProcessor::clearHistory()
{
    const juce::ScopedLock sl (compareLock);
    undoStack.clear();
    redoStack.clear();
    lastApplied = {};
}

bool KohakuAudioProcessor::canUndo() const
{
    const auto cur = capture();
    const juce::ScopedLock sl (compareLock);
    for (const auto& s : undoStack)
        if (! s.sameAs (cur))
            return true;
    return false;
}

bool KohakuAudioProcessor::canRedo() const
{
    const auto cur = capture();
    const juce::ScopedLock sl (compareLock);
    return ! redoStack.empty() && cur.sameAs (lastApplied);
}

// (Undo, Redo and an A / B switch come between two moves of one control: the move after one of them is a step of
//  its own, however soon it follows the move before)
void KohakuAudioProcessor::undo()
{
    lastGestureIndex = -1;
    const auto cur = capture();
    Snapshot target;
    {
        const juce::ScopedLock sl (compareLock);
        while (! undoStack.empty() && undoStack.back().sameAs (cur))
            undoStack.pop_back();
        if (undoStack.empty())
            return;
        target = undoStack.back();
        if (! redoStack.empty() && ! cur.sameAs (lastApplied))
            redoStack.clear();   // something was changed since the last Undo: the old Redo steps no longer follow
        redoStack.push_back (cur);
    }
    apply (target);
    const auto now = capture();
    const juce::ScopedLock sl (compareLock);
    lastApplied = now;
}

void KohakuAudioProcessor::redo()
{
    lastGestureIndex = -1;
    const auto cur = capture();
    Snapshot target;
    {
        const juce::ScopedLock sl (compareLock);
        if (redoStack.empty())
            return;
        if (! cur.sameAs (lastApplied))
        {
            redoStack.clear();
            return;
        }
        target = redoStack.back();
        redoStack.pop_back();
        if (undoStack.empty() || ! undoStack.back().sameAs (cur))
            undoStack.push_back (cur);
    }
    apply (target);
    const auto now = capture();
    const juce::ScopedLock sl (compareLock);
    lastApplied = now;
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
    markUndoStep();
    const auto cur = capture();
    Snapshot target;
    {
        const juce::ScopedLock sl (compareLock);
        slotValues[activeSlot] = cur.values;
        if (slotValues[slot].empty())
            slotValues[slot] = cur.values;
        target.values = slotValues[slot];
        target.slot = slot;
        activeSlot = slot;
    }
    apply (target);
}

void KohakuAudioProcessor::copyActiveSlotToOther()
{
    const auto cur = capture();
    const juce::ScopedLock sl (compareLock);
    slotValues[activeSlot] = cur.values;
    slotValues[1 - activeSlot] = cur.values;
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
                v.push_back (slot->hasAttribute (rp->paramID)
                                 ? rp->convertTo0to1 ((float) slot->getDoubleAttribute (rp->paramID))
                                 : rp->getDefaultValue());
        }
    }
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new KohakuAudioProcessor();
}
