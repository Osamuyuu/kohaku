// Test host: loads the built plug-in (VST3, or an Audio Unit on macOS) through JUCE's hosting classes, sets
// parameters by name, processes a WAV with fixed or random block sizes, writes a float WAV.
//
// usage: KohakuHost plugin in.wav out.wav [options]
//        KohakuHost plugin --batch jobs.txt        one job per line: in.wav <TAB> out.wav <TAB> option <TAB> option ...
// options:
//   Name=Value            parameter by its host name, through the plug-in's own text parser
//   Name=@0.25            ... or as a normalised value (the same in every plug-in format)
//   --block N             host block size (512)
//   --random              random block sizes 1..N
//   --double              64-bit processing
//   --change T Name=V     set a parameter T seconds into the file (on a block boundary)
//   --reset               process the file, reset the plug-in, process it again; the second pass is written.
//                         VST3: reset() of JUCE's VST3 hosting (the plug-in's reset(), then it is prepared again).
//                         Audio Unit: AudioUnitReset (tools/KohakuHostAU.cpp; JUCE's AU hosting has no reset()).
//   --state               save the state, load it into a second instance, compare the parameters
//   --save-state FILE     write the state after processing; --load-state FILE restores it before the parameters
//   --text Name=Input     what the plug-in makes of typed text: prints "TEXT Name|Input|result"
//   --choices             every position of every stepped parameter: its text read back must give that position
//   --editor              open the plug-in's editor off-screen for a moment with audio running, then close it
//   --timing              print the processing time of every second of audio ("SECMS t0,t1,...", milliseconds)
// Each job prints one line "RESULT key=value ..." that the measurement script reads.
// Paths may hold any characters: on Windows the command line is read as Unicode (tools/KohakuHostArgs.cpp).
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_audio_processors/juce_audio_processors.h>

#include <cmath>
#include <iostream>
#include <random>
#include <string>
#include <vector>

#if JUCE_MAC
int kohakuHostResetAudioUnit (void* audioUnit);       // tools/KohakuHostAU.cpp: AudioUnitReset, returns its OSStatus
#else
static int kohakuHostResetAudioUnit (void*) { return -1; }   // there are no Audio Units to host here
#endif
#if JUCE_WINDOWS
std::vector<std::string> kohakuHostArguments();       // tools/KohakuHostArgs.cpp
#endif

using namespace juce;

static void say (const String& s) { std::cout << s.toStdString() << std::endl; }

struct Change { double t = 0.0; String name, value; bool done = false; };

static AudioProcessorParameter* findParam (AudioPluginInstance& inst, const String& name)
{
    for (auto* p : inst.getParameters())
        if (p->getName (100) == name)
            return p;
    return nullptr;
}

static bool setParam (AudioPluginInstance& inst, const String& name, const String& v, bool report)
{
    if (auto* p = findParam (inst, name))
    {
        p->setValueNotifyingHost (v.startsWithChar ('@') ? v.substring (1).getFloatValue() : p->getValueForText (v));
        if (report)
            say ("  set " + name + " -> " + p->getCurrentValueAsText());
        return true;
    }
    say ("  NO SUCH PARAMETER: " + name);
    return false;
}

/** Processing time per second of audio (milliseconds), for --timing. */
static std::vector<double> secondTimes;

template <typename Float>
static void processPass (AudioPluginInstance& inst, const AudioBuffer<float>& in, AudioBuffer<float>& out, int block, bool randomBlocks,
                         Array<Change>& changes, double sr)
{
    const int nCh = in.getNumChannels(), len = in.getNumSamples();
    AudioBuffer<Float> buf;
    MidiBuffer midi;
    std::mt19937 rng (1234);
    for (int pos = 0; pos < len;)
    {
        for (auto& c : changes)
            if (! c.done && pos >= (int) std::lround (c.t * sr))
            {
                setParam (inst, c.name, c.value, false);
                c.done = true;
            }
        int n = randomBlocks ? (int) (rng() % (uint32) block) + 1 : block;
        for (const auto& c : changes)       // a change lands exactly on a block boundary
            if (! c.done)
                n = jmin (n, jmax (1, (int) std::lround (c.t * sr) - pos));
        n = jmin (n, len - pos);
        buf.setSize (nCh, n, false, false, true);
        for (int c = 0; c < nCh; ++c)
            for (int i = 0; i < n; ++i)
                buf.setSample (c, i, (Float) in.getSample (c, pos + i));
        const auto t0 = Time::getHighResolutionTicks();
        inst.processBlock (buf, midi);
        const double ms = Time::highResolutionTicksToSeconds (Time::getHighResolutionTicks() - t0) * 1000.0;
        const auto second = (size_t) ((double) pos / sr);
        if (secondTimes.size() <= second)
            secondTimes.resize (second + 1, 0.0);
        secondTimes[second] += ms;
        for (int c = 0; c < nCh; ++c)
            for (int i = 0; i < n; ++i)
                out.setSample (c, pos + i, (float) buf.getSample (c, i));
        pos += n;
    }
}

static int runJob (AudioPluginFormatManager& pfm, const PluginDescription& type, AudioFormatManager& afm, const StringArray& a)
{
    if (a.size() < 2) { say ("job needs in.wav out.wav"); return 1; }
    const String inPath (a[0]), outPath (a[1]);
    int block = 512;
    bool randomBlocks = false, stateTest = false, useDouble = false, editorTest = false, resetTest = false, choices = false;
    bool timing = false;
    String saveStatePath, loadStatePath;
    StringPairArray values;
    StringArray paramOrder;
    Array<Change> changes;
    StringArray texts;
    for (int i = 2; i < a.size(); ++i)
    {
        const String& s = a[i];
        if (s == "--block" && i + 1 < a.size())             block = a[++i].getIntValue();
        else if (s == "--random")                           randomBlocks = true;
        else if (s == "--double")                           useDouble = true;
        else if (s == "--state")                            stateTest = true;
        else if (s == "--editor")                           editorTest = true;
        else if (s == "--reset")                            resetTest = true;
        else if (s == "--choices")                          choices = true;
        else if (s == "--timing")                           timing = true;
        else if (s == "--save-state" && i + 1 < a.size())   saveStatePath = a[++i];
        else if (s == "--load-state" && i + 1 < a.size())   loadStatePath = a[++i];
        else if (s == "--text" && i + 1 < a.size())         texts.add (a[++i]);
        else if (s == "--change" && i + 2 < a.size())
        {
            Change c;
            c.t = a[++i].getDoubleValue();
            const String kv (a[++i]);
            c.name = kv.upToFirstOccurrenceOf ("=", false, false);
            c.value = kv.fromFirstOccurrenceOf ("=", false, false);
            changes.add (c);
        }
        else if (s.contains ("="))
        {
            const auto k = s.upToFirstOccurrenceOf ("=", false, false);
            values.set (k, s.fromFirstOccurrenceOf ("=", false, false));
            paramOrder.addIfNotAlreadyThere (k);
        }
    }

    std::unique_ptr<AudioFormatReader> reader (afm.createReaderFor (File (inPath)));
    if (reader == nullptr) { say ("cannot read " + inPath); return 2; }
    const int nCh = (int) reader->numChannels;
    const double sr = reader->sampleRate;
    const int len = (int) reader->lengthInSamples;
    AudioBuffer<float> in (nCh, len);
    reader->read (&in, 0, len, 0, true, nCh > 1);

    String err;
    auto inst = pfm.createPluginInstance (type, sr, block, err);
    if (inst == nullptr) { say ("CREATE FAILED: " + err); return 4; }

    AudioProcessor::BusesLayout layout;
    const auto set = nCh == 1 ? AudioChannelSet::mono() : AudioChannelSet::stereo();
    layout.inputBuses.add (set);
    layout.outputBuses.add (set);
    if (! inst->setBusesLayout (layout)) { say ("LAYOUT FAILED for " + String (nCh) + " ch"); return 5; }
    if (useDouble && inst->supportsDoublePrecisionProcessing())
        inst->setProcessingPrecision (AudioProcessor::doublePrecision);
    const bool dbl = inst->isUsingDoublePrecision();
    if (useDouble && ! dbl) { say ("DOUBLE PRECISION NOT AVAILABLE"); return 5; }

    if (loadStatePath.isNotEmpty())
    {
        MemoryBlock mb;
        if (! File (loadStatePath).loadFileAsData (mb)) { say ("cannot read " + loadStatePath); return 8; }
        inst->setStateInformation (mb.getData(), (int) mb.getSize());
        MessageManager::getInstance()->runDispatchLoopUntil (20);
        for (auto* p : inst->getParameters())
            say ("LOADED " + p->getName (100) + "|" + p->getCurrentValueAsText() + "|" + String (p->getValue(), 6));
    }

    for (const auto& k : paramOrder)
        if (! setParam (*inst, k, values[k], true))
            return 9;

    int textCount = 0;
    for (const auto& t : texts)
    {
        const auto name = t.upToFirstOccurrenceOf ("=", false, false), input = t.fromFirstOccurrenceOf ("=", false, false);
        if (auto* p = findParam (*inst, name))
        {
            const float v = p->getValueForText (input);
            say ("TEXT " + name + "|" + input + "|" + p->getText (v, 100));
            ++textCount;
        }
        else
        {
            say ("  NO SUCH PARAMETER: " + name);
            return 9;
        }
    }

    int choiceMism = -1, choiceSteps = 0;
    if (choices)
    {
        choiceMism = 0;
        for (auto* p : inst->getParameters())
        {
            const int steps = p->getNumSteps();
            if (! p->isDiscrete() || steps < 2 || steps > 64)
                continue;
            for (int i = 0; i < steps; ++i)
            {
                const float v = (float) i / (float) (steps - 1);
                const auto text = p->getText (v, 100);
                const float back = p->getValueForText (text);
                ++choiceSteps;
                if (std::abs (back - v) > 1.0e-4f || p->getText (back, 100) != text)
                {
                    ++choiceMism;
                    say ("  choice text mismatch: " + p->getName (100) + " '" + text + "' -> " + String (back, 4));
                }
            }
        }
    }

    inst->setNonRealtime (true);
    inst->prepareToPlay (sr, block);
    {
        // VST3 parameter changes reach the processor with the next process call:
        // run one silent block, then prepare again so processing starts from the final settings
        MidiBuffer m;
        if (dbl) { AudioBuffer<double> s (nCh, block); s.clear(); inst->processBlock (s, m); }
        else     { AudioBuffer<float> s (nCh, block);  s.clear(); inst->processBlock (s, m); }
        // (releaseResources() first: JUCE's VST3 hosting ignores a prepareToPlay() with the same rate and block size
        //  while the plug-in is active, and the render would start with the 20 ms ramps half way)
        inst->releaseResources();
        inst->prepareToPlay (sr, block);
    }

    AudioBuffer<float> out (nCh, len);
    secondTimes.clear();
    const double t0 = Time::getMillisecondCounterHiRes();
    for (int pass = 0; pass < (resetTest ? 2 : 1); ++pass)
    {
        if (pass == 1)
        {
            if (auto* au = inst->getAudioUnitClient())
            {
                const int e = kohakuHostResetAudioUnit (au->getAudioUnitHandle());
                say (e == 0 ? String ("AudioUnitReset() called after the first pass") : "AudioUnitReset() failed: error " + String (e));
            }
            else
            {
                inst->reset();
                say ("reset() called after the first pass");
            }
            for (auto& c : changes)
                c.done = false;
        }
        if (dbl) processPass<double> (*inst, in, out, block, randomBlocks, changes, sr);
        else     processPass<float> (*inst, in, out, block, randomBlocks, changes, sr);
    }
    const double ms = jmax (1.0e-3, Time::getMillisecondCounterHiRes() - t0);
    for (const auto& c : changes)
        if (! c.done) { say ("--change " + String (c.t) + " is past the end of the input"); return 9; }

    int nonFinite = 0;
    for (int c = 0; c < nCh; ++c)
        for (int i = 0; i < len; ++i)
            if (! std::isfinite (out.getSample (c, i)))
                ++nonFinite;

    File outFile (outPath);
    {
        std::unique_ptr<OutputStream> os = std::make_unique<FileOutputStream> (outFile);
        if (! static_cast<FileOutputStream*> (os.get())->openedOk()) { say ("cannot write " + outPath); return 6; }
        static_cast<FileOutputStream*> (os.get())->setPosition (0);
        static_cast<FileOutputStream*> (os.get())->truncate();
        WavAudioFormat wav;
        auto writer = wav.createWriterFor (os, AudioFormatWriterOptions{}.withSampleRate (sr)
                                                                         .withNumChannels (nCh)
                                                                         .withBitsPerSample (32)
                                                                         .withSampleFormat (AudioFormatWriterOptions::SampleFormat::floatingPoint));
        if (writer == nullptr) { say ("cannot write " + outPath); return 6; }
        if (! writer->writeFromAudioSampleBuffer (out, 0, len) || ! writer->flush()) { say ("cannot write " + outPath); return 6; }
    }

    if (editorTest)
    {
        // the plug-in's own editor inside a host window placed off-screen, audio running, then closed
        if (auto* ed = inst->createEditorAndMakeActive())
        {
            auto* win = new DocumentWindow ("editor test", Colours::black, 0);
            win->setUsingNativeTitleBar (true);
            win->setContentOwned (ed, true);
            win->setTopLeftPosition (-6000, -6000);
            win->setVisible (true);
            AudioBuffer<float> b2 (nCh, block);
            MidiBuffer m2;
            const double tEnd = Time::getMillisecondCounterHiRes() + 1500.0;
            int pos2 = 0;
            if (dbl)
                inst->setProcessingPrecision (AudioProcessor::singlePrecision), inst->prepareToPlay (sr, block);
            while (Time::getMillisecondCounterHiRes() < tEnd)
            {
                for (int c = 0; c < nCh; ++c)
                    b2.copyFrom (c, 0, in, c, pos2, block);
                inst->processBlock (b2, m2);
                pos2 = (pos2 + block) % jmax (1, len - block);
                MessageManager::getInstance()->runDispatchLoopUntil (10);
            }
            say ("editor: opened " + String (ed->getWidth()) + "x" + String (ed->getHeight()) + ", ran 1.5 s with audio, closing");
            delete win;
            MessageManager::getInstance()->runDispatchLoopUntil (100);
            say ("editor: closed OK");
        }
        else
        {
            say ("editor: createEditorAndMakeActive returned null");
            return 8;
        }
    }

    if (saveStatePath.isNotEmpty())
    {
        MemoryBlock mb;
        inst->getStateInformation (mb);
        if (! File (saveStatePath).replaceWithData (mb.getData(), mb.getSize())) { say ("cannot write " + saveStatePath); return 6; }
        say ("state saved: " + String ((int) mb.getSize()) + " bytes");
    }

    int mism = -1;
    if (stateTest)
    {
        MemoryBlock mb;
        inst->getStateInformation (mb);
        auto inst2 = pfm.createPluginInstance (type, sr, block, err);
        if (inst2 == nullptr) { say ("CREATE #2 FAILED: " + err); return 7; }
        inst2->setStateInformation (mb.getData(), (int) mb.getSize());
        MessageManager::getInstance()->runDispatchLoopUntil (50);
        mism = 0;
        const auto& pa = inst->getParameters();
        const auto& pb = inst2->getParameters();
        if (pa.size() != pb.size())
            ++mism;
        for (int i = 0; i < jmin (pa.size(), pb.size()); ++i)
            if (std::abs (pa[i]->getValue() - pb[i]->getValue()) > 2.0e-3f
                || pa[i]->getCurrentValueAsText() != pb[i]->getCurrentValueAsText())
            {
                ++mism;
                say ("  state mismatch: " + pa[i]->getName (100) + " " + pa[i]->getCurrentValueAsText()
                     + " vs " + pb[i]->getCurrentValueAsText());
            }
    }

    if (timing)
    {
        String t;
        for (double v : secondTimes)
            t << String (v, 3) << ",";
        say ("SECMS " + t.dropLastCharacters (1));
    }

    String names;
    int labels = 0;      // parameters with a unit of their own (VST3: the units field), which their texts already end in
    for (auto* p : inst->getParameters())
    {
        names << p->getName (100) << "|";
        if (p->getLabel().isNotEmpty())
            ++labels;
    }
    say ("RESULT latency=" + String (inst->getLatencySamples()) + " nonfinite=" + String (nonFinite)
         + " xrt=" + String (len / sr * 1000.0 / ms * (resetTest ? 2.0 : 1.0), 1) + " statemism=" + String (mism)
         + " nparam=" + String (inst->getParameters().size()) + " double=" + String (dbl ? 1 : 0)
         + " tail=" + String (inst->getTailLengthSeconds(), 3) + " texts=" + String (textCount) + " labels=" + String (labels)
         + " choicemism=" + String (choiceMism) + " choicesteps=" + String (choiceSteps)
         + " presets=" + String (inst->getNumPrograms()) + " progname=" + inst->getProgramName (0).replaceCharacter (' ', '_')
         + " names=" + names.replaceCharacter (' ', '_'));
    inst->releaseResources();
    return 0;
}

int main (int argc, char* argv[])
{
    ScopedJuceInitialiser_GUI init;
    StringArray args;
   #if JUCE_WINDOWS
    for (const auto& s : kohakuHostArguments())
        args.add (String::fromUTF8 (s.c_str()));
    ignoreUnused (argc, argv);
   #else
    for (int i = 0; i < argc; ++i)
        args.add (String::fromUTF8 (argv[i]));
   #endif
    if (args.size() < 4)
    {
        say ("usage: KohakuHost plugin in.wav out.wav [options]   |   KohakuHost plugin --batch jobs.txt");
        return 1;
    }
    const String pluginPath = File::getCurrentWorkingDirectory().getChildFile (args[1]).getFullPathName();

    AudioFormatManager afm;
    afm.registerBasicFormats();
    AudioPluginFormatManager pfm;
    addDefaultFormatsToManager (pfm);
    OwnedArray<PluginDescription> types;
    for (auto* f : pfm.getFormats())   // VST3 (.vst3) or, on macOS, AudioUnit (.component)
        if (f->fileMightContainThisPluginType (pluginPath))
            f->findAllTypesForFile (types, pluginPath);
    if (types.isEmpty()) { say ("SCAN FAILED: " + pluginPath); return 3; }
    say ("format: " + types[0]->pluginFormatName + " | " + types[0]->name + " | vendor " + types[0]->manufacturerName
         + " | version " + types[0]->version + " | category " + types[0]->category);

    if (args[2] == "--batch")
    {
        StringArray lines;
        File (args[3]).readLines (lines);
        int failed = 0, n = 0;
        for (const auto& line : lines)
        {
            if (line.trim().isEmpty())
                continue;
            StringArray a;
            a.addTokens (line, "\t", "");
            say ("JOB " + String (n++) + ": " + a.joinIntoString (" "));
            const int r = runJob (pfm, *types[0], afm, a);
            if (r != 0)
            {
                say ("RESULT failed=" + String (r));
                ++failed;
            }
        }
        say ("batch: " + String (n) + " jobs, " + String (failed) + " failed");
        return failed == 0 ? 0 : 9;
    }

    StringArray a;
    for (int i = 2; i < args.size(); ++i)
        a.add (args[i]);
    return runJob (pfm, *types[0], afm, a);
}
