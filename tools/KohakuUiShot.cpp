// Renders the real Kohaku editor (the same sources as the plug-in) to PNG while feeding audio, and runs interaction
// and geometry tests on it, so the GUI can be checked without a DAW or a window.
// The displays are driven with a simulated clock (MainView::tick), not the 60 Hz timer, and the processors' own
// millisecond clock (Undo steps, a reset() during the fade to Bypass) is replaced by fakeMs below: no check depends
// on the wall clock or on how fast the machine is. settle() is the one real wait (a dismissed window closing).
// usage: KohakuUiShot out_prefix [settle ms]
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <cmath>
#include <functional>
#include <iostream>
#include <string>
#include <vector>

#include "../Source/PluginEditor.h"
#include "../Source/PluginProcessor.h"
#include "TextProbe.h"

using namespace juce;
using namespace kohaku;

static void say (const String& s) { std::cout << s.toStdString() << std::endl; }

#if JUCE_WINDOWS
std::vector<std::string> kohakuHostArguments();   // tools/KohakuHostArgs.cpp: the command line as UTF-8 (main()'s argv is in the system code page)
#endif

// the processors' clock in these tests: it moves only when a test moves it
static uint32 fakeMs = 5000000;
static uint32 fakeClock() { return fakeMs; }

static Image snapshot (Component& c) { return c.createComponentSnapshot (c.getLocalBounds(), true, 1.0f); }

static bool savePng (const Image& img, const File& f)
{
    FileOutputStream os (f);
    if (! os.openedOk())
        return false;
    os.setPosition (0);
    os.truncate();
    PNGImageFormat png;
    if (! png.writeImageToStream (img, os))
        return false;
    os.flush();
    if (os.getStatus().failed())
        return false;
    say ("wrote " + f.getFullPathName() + " (" + String (img.getWidth()) + "x" + String (img.getHeight()) + ")");
    return true;
}

// Music-like test signal: a low note, a voice-like tone with syllables, louder phrases; channels a little apart.
static AudioBuffer<float> makeSignal (double sr, double seconds)
{
    const int n = (int) (sr * seconds);
    AudioBuffer<float> b (2, n);
    double ph = 0.0, ph2 = 0.0;
    Random rng (7);
    for (int i = 0; i < n; ++i)
    {
        const double t = i / sr;
        const double f0 = 220.0 + 50.0 * std::sin (2.0 * MathConstants<double>::pi * 0.4 * t);
        ph += 2.0 * MathConstants<double>::pi * f0 / sr;
        ph2 += 2.0 * MathConstants<double>::pi * 55.0 / sr;
        double v = 0.0;
        for (int k = 1; k <= 12; ++k)
            v += std::sin (k * ph) / k;
        const double syl = 0.5 * (1.0 - std::cos (2.0 * MathConstants<double>::pi * std::fmod (t, 0.5) / 0.5));
        const double phrase = 0.35 + 0.65 * (0.5 + 0.5 * std::sin (2.0 * MathConstants<double>::pi * 0.25 * t));
        const float s = (float) (0.45 * v * syl * phrase + 0.25 * std::sin (ph2)) + 0.002f * (rng.nextFloat() - 0.5f);
        b.setSample (0, i, s);
        b.setSample (1, i, s * 0.8f);
    }
    return b;
}

struct GestureCounter : AudioProcessorParameter::Listener
{
    int begun = 0, ended = 0;
    void parameterValueChanged (int, float) override {}
    void parameterGestureChanged (int, bool starting) override { (starting ? begun : ended)++; }
};

/** Counts how often the host is told that the saved state has changed (what is saved but is no parameter). */
struct HostListener : AudioProcessorListener
{
    int stateChanges = 0;
    void audioProcessorParameterChanged (AudioProcessor*, int, float) override {}
    void audioProcessorChanged (AudioProcessor*, const ChangeDetails& d) override { if (d.nonParameterStateChanged) ++stateChanges; }
};

/** Runs something whenever one parameter changes, from inside the change. */
struct OnChange : AudioProcessorParameter::Listener
{
    std::function<void()> run;
    void parameterValueChanged (int, float) override { if (run) run(); }
    void parameterGestureChanged (int, bool) override {}
};

static void collectLabels (Component& c, Array<Label*>& out)
{
    for (auto* ch : c.getChildren())
    {
        if (auto* l = dynamic_cast<Label*> (ch))
            out.add (l);
        collectLabels (*ch, out);
    }
}

// the six names, put together here from pieces so that this file does not contain them
static StringArray brandPieces()
{
    StringArray s;
    s.add (String ("Ne") + "ve");
    s.add (String ("A") + "MS");
    s.add (String ("Ru") + "pert");
    s.add (String ("336") + "09");
    s.add (String ("22") + "54");
    s.add (String ("10") + "73");
    s.add (String ("Mari") + "nair");
    s.add (String ("Pul") + "tec");
    s.add (String ("Fair") + "child");
    s.add (String ("Tele") + "tronix");
    for (auto sep : { "", " ", ".", ". " })
        s.add (String ("S") + "t" + sep + "Iv" + "es");
    return s;
}

static int brandHits (const String& text)
{
    int n = 0;
    for (const auto& b : brandPieces())
        if (text.containsIgnoreCase (b))
            ++n;
    return n;
}

static int copyAndTypedValueTests();     // at the end of this file
static int mouseDisplayAndScreenTests();

int main ([[maybe_unused]] int argc, [[maybe_unused]] char* argv[])
{
    ScopedJuceInitialiser_GUI init;
    StringArray args;
   #if JUCE_WINDOWS
    for (const auto& s : kohakuHostArguments())
        args.add (String::fromUTF8 (s.c_str()));
   #else
    for (int i = 0; i < argc; ++i)
        args.add (String::fromUTF8 (argv[i]));
   #endif
    if (args.size() < 2) { say ("usage: KohakuUiShot out_prefix [settle ms]"); return 1; }
    const String prefix (args[1]);
    const int settleMs = args.size() > 2 ? jmax (1, args[2].getIntValue()) : 60;

    // the settings the test saves go to a temp file, not to the user's real settings
    const File realSettings = ThemeManager::getSettingsFile();
    const bool realExisted = realSettings.existsAsFile();
    const Time realTime = realSettings.getLastModificationTime();
    say ("real settings file (not touched): " + realSettings.getFullPathName() + (realExisted ? " (exists)" : " (none)"));
    const File testRoot = File::getSpecialLocation (File::tempDirectory)
                              .getChildFile ("KohakuUiShot_" + String::toHexString (Random::getSystemRandom().nextInt64()));
    testRoot.createDirectory();
    const File testSettings = testRoot.getChildFile ("Kohaku.settings");
    ThemeManager::setSettingsFileForTesting (testSettings);
    // ... and the size of this computer's screen makes no difference (U35 has screens of its own)
    KohakuAudioProcessorEditor::setScreenForTesting ([] (bool) { return Rectangle<int>(); });

    const double sr = 48000.0;
    const int block = 512;
    auto signal = makeSignal (sr, 8.0);
    const int len = signal.getNumSamples();

    int fails = 0;
    auto num = [] (float v) { return v != 0.0f && std::abs (v) < 5.0e-4f ? String (v, 2, true) : String (v, 3); };
    auto check = [&] (const String& what, float got, float want, float tol)
    {
        const bool ok = std::abs (got - want) <= tol;
        if (! ok) ++fails;
        say (String (ok ? "  PASS " : "  FAIL ") + what + ": got " + num (got) + ", want " + num (want));
    };
    auto check1 = [&] (const String& what, bool ok)
    {
        if (! ok) ++fails;
        say (String (ok ? "  PASS " : "  FAIL ") + what);
    };
    auto checkText = [&] (const String& what, const String& got, const String& want)
    {
        const bool ok = got == want;
        if (! ok) ++fails;
        say (String (ok ? "  PASS " : "  FAIL ") + what + ": '" + got + "'" + (ok ? String() : ", want '" + want + "'"));
    };

    //==========================================================================================================
    say ("processor tests:");
    {
        KohakuAudioProcessor raw;
        AudioBuffer<float> buf (2, 300);
        for (int i = 0; i < 300; ++i)
            for (int c = 0; c < 2; ++c)
                buf.setSample (c, i, 0.25f);
        MidiBuffer m;
        raw.processBlock (buf, m);
        check ("processBlock before prepareToPlay returns, audio untouched", buf.getMagnitude (0, 300), 0.25f, 0.0f);
        check ("no presets: one entry", (float) raw.getNumPrograms(), 1.0f, 0.0f);
        checkText ("... named", raw.getProgramName (0), "None");
        checkText ("tail length", String (raw.getTailLengthSeconds(), 2), "1.50");
    }

    auto makeProc = [&] (int blk, std::function<void (KohakuAudioProcessor&)> setup)
    {
        auto p = std::make_unique<KohakuAudioProcessor>();
        p->setPlayConfigDetails (2, 2, sr, blk);
        p->setClockForTesting (fakeClock);
        if (setup) setup (*p);
        p->prepareToPlay (sr, blk);
        return p;
    };
    auto setRaw = [] (KohakuAudioProcessor& p, const String& id, float plain)
    {
        auto* prm = p.apvts.getParameter (id);
        prm->setValueNotifyingHost (prm->convertTo0to1 (plain));
    };

    // U17 reset(): what a host calls between two renders without prepareToPlay(). Nothing of the earlier audio is left.
    {
        struct Setting { const char* name; std::function<void (KohakuAudioProcessor&)> fn; };
        const Setting settings[] = {
            { "compressing 10 dB, Auto 2", [&] (KohakuAudioProcessor& p) { setRaw (p, pid::compThresh, 0.0f); setRaw (p, pid::compRecovery, (float) kAuto2); } },
            { "Bypass", [&] (KohakuAudioProcessor& p) { setRaw (p, pid::bypass, 1.0f); setRaw (p, pid::compThresh, 0.0f); } },
            { "Mix 50 %, limiter", [&] (KohakuAudioProcessor& p) { setRaw (p, pid::mix, 50.0f); setRaw (p, pid::limIn, 1.0f); setRaw (p, pid::limLevel, 0.0f); } },
            { "Drive +18, Gain +10", [&] (KohakuAudioProcessor& p) { setRaw (p, pid::drive, 18.0f); setRaw (p, pid::compGain, 5.0f); } },
            { "Link off, Output +6, Bypass", [&] (KohakuAudioProcessor& p) { setRaw (p, pid::link, 0.0f); setRaw (p, pid::output, 6.0f); setRaw (p, pid::bypass, 1.0f); } } };
        for (const auto& st : settings)
        {
            auto used = makeProc (block, st.fn), fresh = makeProc (block, st.fn);
            AudioBuffer<float> buf (2, block);
            MidiBuffer m;
            for (int k = 0; k < 200; ++k)
            {
                for (int c = 0; c < 2; ++c)
                    for (int i = 0; i < block; ++i)
                        buf.setSample (c, i, (c == 0 ? 0.8f : 0.3f) * (float) std::sin (0.03 * (k * block + i)));
                fakeMs += 11;
                used->processBlock (buf, m);
            }
            check1 (String ("U17 ") + st.name + ": the earlier audio came out (the test has something to forget)", buf.getMagnitude (0, block) > 1.0e-4f);
            used->reset();
            AudioBuffer<float> a (2, block), b (2, block);
            a.clear();
            b.clear();
            used->processBlock (a, m);
            fresh->processBlock (b, m);
            check (String ("U17 ") + st.name + ": silence after reset(): nothing of the earlier audio (peak)", a.getMagnitude (0, block), 0.0f, 0.0f);
            float diff = 0.0f;
            for (int k = 0; k < 60; ++k)
            {
                for (int c = 0; c < 2; ++c)
                    for (int i = 0; i < block; ++i)
                    {
                        const float v = 0.5f * (float) std::sin (0.07 * (k * block + i)) * (c == 0 ? 1.0f : 0.6f);
                        a.setSample (c, i, v);
                        b.setSample (c, i, v);
                    }
                used->processBlock (a, m);
                fresh->processBlock (b, m);
                for (int c = 0; c < 2; ++c)
                    for (int i = 0; i < block; ++i)
                        diff = jmax (diff, std::abs (a.getSample (c, i) - b.getSample (c, i)));
            }
            check (String ("U17 ") + st.name + ": after reset() the output of a new instance (max difference)", diff, 0.0f, 0.0f);
        }
    }
    // reset() while the audio runs, right after Bypass was switched on (JUCE's Audio Unit wrapper does this when the
    // host bypasses through the Audio Unit's bypass property): the 20 ms cross-fade stays as it is, no gap, no jump
    {
        auto setup = [&] (KohakuAudioProcessor& p) { setRaw (p, pid::compThresh, 0.0f); };
        auto withReset = makeProc (block, setup), without = makeProc (block, setup);
        const int lat = withReset->getLatencySamples();
        AudioBuffer<float> a (2, block), b (2, block);
        MidiBuffer m;
        auto feed = [&] (int k)
        {
            for (int c = 0; c < 2; ++c)
                for (int i = 0; i < block; ++i)
                {
                    const float v = 0.8f * (float) std::sin (0.1 * (k * block + i));
                    a.setSample (c, i, v);
                    b.setSample (c, i, v);
                }
            fakeMs += 12;   // the blocks come in real time (512 samples = 10.7 ms)
            withReset->processBlock (a, m);
            without->processBlock (b, m);
        };
        float steadyJump = 0.0f, last = 0.0f;
        for (int k = 0; k < 400; ++k)
        {
            feed (k);
            if (k >= 300)
                for (int i = 0; i < block; ++i)
                {
                    if (k > 300 || i > 0)
                        steadyJump = jmax (steadyJump, std::abs (a.getSample (0, i) - last));
                    last = a.getSample (0, i);
                }
        }
        withReset->apvts.getParameter (pid::bypass)->setValueNotifyingHost (1.0f);
        without->apvts.getParameter (pid::bypass)->setValueNotifyingHost (1.0f);
        withReset->reset();
        float diff = 0.0f, jump = 0.0f, headPeak = 0.0f, dryErr = 0.0f;
        for (int k = 400; k < 406; ++k)
        {
            feed (k);
            for (int i = 0; i < block; ++i)
            {
                const int pos = (k - 400) * block + i;
                diff = jmax (diff, std::abs (a.getSample (0, i) - b.getSample (0, i)), std::abs (a.getSample (1, i) - b.getSample (1, i)));
                jump = jmax (jump, std::abs (a.getSample (0, i) - last));
                last = a.getSample (0, i);
                if (pos < lat)
                    headPeak = jmax (headPeak, std::abs (a.getSample (0, i)));
                if (k == 405)
                    dryErr = jmax (dryErr, std::abs (a.getSample (0, i) - 0.8f * (float) std::sin (0.1 * (k * block + i - lat))));
            }
        }
        check1 ("U17 Bypass on + reset() while playing: no gap in the first " + String (lat) + " samples (peak " + String (headPeak, 3) + ")", headPeak > 0.05f);
        check1 ("U17 ... no jump: largest step " + String (jump, 4) + " against " + String (steadyJump, 4) + " before",
                jump <= jmax (steadyJump, 0.8f * 0.1f) * 1.05f);
        check ("U17 ... the same output as the switch without reset() (max difference)", diff, 0.0f, 0.0f);
        check ("U17 ... 60 ms later the output is the input, delayed by the latency (max error)", dryErr, 0.0f, 1.0e-6f);
    }
    // The same reset() (Bypass on, its fade not finished) also comes while the audio is stopped. The next block tells
    // the two apart: less than half a second more than one block after the last one, the audio has carried on and
    // nothing is cleared; later, the audio had stopped and everything is cleared before that block. If nothing has
    // been processed since an earlier reset(), it is carried out at once.
    {
        struct Case { const char* name; int blk; uint32 resetAfterMs, nextBlockAfterMs; bool cleared; bool hostResetFirst = false; };
        const Case cases[] = {
            { "audio stopped, Bypass on + reset() at once, next render 2 s later", 512, 0, 2000, true },
            { "audio stopped for 60 s, Bypass on + reset() just before the next render", 512, 60000, 60000, true },
            { "Bypass on + reset(), next block 0.6 s after the last (blocks of 512)", 512, 0, 600, true },
            { "Bypass on + reset(), next block 0.4 s after the last (blocks of 512): a late block", 512, 0, 400, false },
            { "Bypass on + reset(), blocks of 32768 (0.68 s), next block 1.0 s after the last", 32768, 0, 1000, false },
            { "Bypass on + reset(), blocks of 32768 (0.68 s), next block 1.3 s after the last", 32768, 0, 1300, true },
            { "host reset() with Bypass off, then Bypass on + reset(), next block 0.1 s after the last", 512, 0, 100, true, true } };
        for (const auto& cs : cases)
        {
            const int blk = cs.blk;
            const uint32 blkMs = (uint32) std::ceil (1000.0 * blk / sr);
            auto make = [&] (bool bypassOn)
            {
                return makeProc (blk, [&] (KohakuAudioProcessor& p)
                {
                    setRaw (p, pid::compThresh, 0.0f);
                    setRaw (p, pid::compRecovery, (float) kAuto2);
                    setRaw (p, pid::bypass, bypassOn ? 1.0f : 0.0f);
                });
            };
            auto used = make (false), ref = make (cs.cleared);
            const String name (cs.name);
            const int lat = used->getLatencySamples();
            AudioBuffer<float> a (2, blk), b (2, blk);
            MidiBuffer m;
            auto sine = [&] (AudioBuffer<float>& buf, int k, float amp, double w)
            {
                for (int c = 0; c < 2; ++c)
                    for (int i = 0; i < blk; ++i)
                        buf.setSample (c, i, amp * (float) std::sin (w * ((double) k * blk + i)));
            };
            float diff = 0.0f;
            auto compare = [&]
            {
                for (int c = 0; c < 2; ++c)
                    for (int i = 0; i < blk; ++i)
                        diff = jmax (diff, std::abs (a.getSample (c, i) - b.getSample (c, i)));
            };
            const int nIn = (int) std::ceil (2.3 * sr / blk);
            for (int k = 0; k < nIn; ++k)
            {
                fakeMs += blkMs;
                sine (a, k, 0.8f, 0.1);
                used->processBlock (a, m);
                if (! cs.cleared)
                {
                    sine (b, k, 0.8f, 0.1);
                    ref->processBlock (b, m);
                }
            }
            const float grBefore = used->grDb[0].load();
            check1 ("U17 " + name + ": the earlier audio came out, the compressor was reducing (" + String (grBefore, 1) + " dB)",
                    a.getMagnitude (0, blk) > 1.0e-4f && grBefore > 3.0f);
            fakeMs += cs.resetAfterMs;
            if (cs.hostResetFirst)
                used->reset();
            used->apvts.getParameter (pid::bypass)->setValueNotifyingHost (1.0f);
            used->reset();
            if (! cs.cleared)
                ref->apvts.getParameter (pid::bypass)->setValueNotifyingHost (1.0f);
            fakeMs += cs.nextBlockAfterMs - cs.resetAfterMs;
            if (cs.cleared)
            {
                if (! cs.hostResetFirst)
                {
                    const int nSilent = (lat + (int) std::ceil (0.02 * sr)) / blk + 1;
                    float peak = 0.0f;
                    for (int k = 0; k < nSilent; ++k)
                    {
                        a.clear();
                        b.clear();
                        used->processBlock (a, m);
                        ref->processBlock (b, m);
                        peak = jmax (peak, a.getMagnitude (0, blk));
                        fakeMs += blkMs;
                    }
                    check ("U17 " + name + ": silence in gives silence out (peak)", peak, 0.0f, 0.0f);
                }
                for (int k = 0; k < (int) std::ceil (0.5 * sr / blk); ++k)
                {
                    sine (a, k, 0.5f, 0.07);
                    sine (b, k, 0.5f, 0.07);
                    used->processBlock (a, m);
                    ref->processBlock (b, m);
                    compare();
                    fakeMs += blkMs;
                }
                check ("U17 " + name + ": then the output of a new instance with Bypass on (max difference)", diff, 0.0f, 0.0f);
            }
            else
            {
                for (int k = nIn; k < nIn + (int) std::ceil (0.1 * sr / blk) + 1; ++k)
                {
                    sine (a, k, 0.8f, 0.1);
                    sine (b, k, 0.8f, 0.1);
                    used->processBlock (a, m);
                    ref->processBlock (b, m);
                    compare();
                    fakeMs += blkMs;
                }
                check ("U17 " + name + ": nothing cleared, the output of the switch without reset() (max difference)", diff, 0.0f, 0.0f);
            }
        }
    }

    // K3 (c) the gain reduction meter does not depend on Mix; K11 HEAT
    {
        auto readings = [&] (std::function<void (KohakuAudioProcessor&)> setup, double freq, float amp, float& gr, float& heat)
        {
            auto p = makeProc (block, setup);
            AudioBuffer<float> buf (2, block);
            MidiBuffer m;
            heat = -120.0f;
            for (int k = 0; k < (int) (1.5 * sr / block); ++k)
            {
                for (int c = 0; c < 2; ++c)
                    for (int i = 0; i < block; ++i)
                        buf.setSample (c, i, amp * (float) std::sin (2.0 * MathConstants<double>::pi * freq * ((double) k * block + i) / sr));
                p->processBlock (buf, m);
                if (k > (int) (1.0 * sr / block))
                    heat = jmax (heat, p->heatDb.exchange (-120.0f));
                else
                    p->heatDb.exchange (-120.0f);
            }
            gr = p->grDb[0].load();
        };
        float g0, g50, g100, h;
        readings ([&] (KohakuAudioProcessor& p) { setRaw (p, pid::compThresh, 3.0f); setRaw (p, pid::mix, 0.0f); }, 1000.0, 0.25f, g0, h);
        readings ([&] (KohakuAudioProcessor& p) { setRaw (p, pid::compThresh, 3.0f); setRaw (p, pid::mix, 50.0f); }, 1000.0, 0.25f, g50, h);
        readings ([&] (KohakuAudioProcessor& p) { setRaw (p, pid::compThresh, 3.0f); setRaw (p, pid::mix, 100.0f); }, 1000.0, 0.25f, g100, h);
        check1 ("K3 the gain reduction meter reads the same at Mix 0 / 50 / 100 % (" + String (g0, 3) + " / " + String (g50, 3) + " / "
                    + String (g100, 3) + " dB)", g100 > 3.0f && std::abs (g0 - g100) <= 0.01f && std::abs (g50 - g100) <= 0.01f);
        float hOff, hZero, hSix0, hSix12, dummy;
        readings ([&] (KohakuAudioProcessor& p) { setRaw (p, pid::sat, 0.0f); setRaw (p, pid::drive, 12.0f); setRaw (p, pid::compThresh, 0.0f); },
                  1000.0, 1.0f, dummy, hOff);
        readings ([&] (KohakuAudioProcessor& p) { setRaw (p, pid::compIn, 0.0f); }, 1000.0, 1.0f, dummy, hZero);
        readings ([&] (KohakuAudioProcessor& p) { setRaw (p, pid::compIn, 0.0f); }, 1000.0, 0.5f, dummy, hSix0);
        readings ([&] (KohakuAudioProcessor& p) { setRaw (p, pid::compIn, 0.0f); setRaw (p, pid::drive, 12.0f); }, 1000.0, 0.5f, dummy, hSix12);
        check1 ("K11 HEAT with SAT off <= -119 dB (" + String (hOff, 1) + ")", hOff <= -119.0f);
        check1 ("K11 HEAT at 1 kHz 0 dBFS, DRIVE 0, no compression: -66 .. -50 dB (" + String (hZero, 1) + ")", hZero >= -66.0f && hZero <= -50.0f);
        check1 ("K11 HEAT at 1 kHz -6 dBFS: DRIVE +12 at least 15 dB over DRIVE 0 (" + String (hSix0, 1) + " -> " + String (hSix12, 1) + ")",
                hSix12 >= hSix0 + 15.0f);
    }

    // K4 state: a parameter missing from a saved state goes to its default; both A / B slots are saved and restored;
    // data that is not a Kohaku state changes nothing
    {
        auto p = makeProc (block, nullptr);
        setRaw (*p, pid::compThresh, 3.0f);
        setRaw (*p, pid::drive, 6.0f);
        MemoryBlock mb;
        p->getStateInformation (mb);
        auto xml = AudioProcessor::getXmlFromBinary (mb.getData(), (int) mb.getSize());
        check1 ("K4 the state is a KohakuState (version 1)", xml != nullptr && xml->hasTagName ("KohakuState") && xml->getIntAttribute ("version") == 1);
        if (xml != nullptr)
            if (auto* st = xml->getChildByName ("KOHAKU"))
                for (auto* e : st->getChildIterator())
                    if (e->getStringAttribute ("id") == pid::drive)
                    {
                        st->removeChildElement (e, true);
                        break;
                    }
        MemoryBlock edited;
        AudioProcessor::copyXmlToBinary (*xml, edited);
        auto q = makeProc (block, nullptr);
        setRaw (*q, pid::drive, -9.0f);
        q->setStateInformation (edited.getData(), (int) edited.getSize());
        auto getQ = [&] (const String& id) { auto* prm = q->apvts.getParameter (id); return prm->convertFrom0to1 (prm->getValue()); };
        check ("K4 a state without Drive: Drive to its default (dB)", getQ (pid::drive), 0.0f, 1.0e-4f);
        check ("K4 ... the rest as saved (Threshold position)", getQ (pid::compThresh), 3.0f, 0.0f);

        // A / B: two slots in the state
        auto r = makeProc (block, nullptr);
        r->setActiveSlot (1);
        setRaw (*r, pid::compRatio, 4.0f);
        setRaw (*r, pid::mix, 40.0f);
        r->setActiveSlot (0);
        setRaw (*r, pid::compRatio, 0.0f);
        MemoryBlock ab;
        r->getStateInformation (ab);
        auto s2 = makeProc (block, nullptr);
        s2->setStateInformation (ab.getData(), (int) ab.getSize());
        auto getS = [&] (const String& id) { auto* prm = s2->apvts.getParameter (id); return prm->convertFrom0to1 (prm->getValue()); };
        check1 ("K4 a loaded state has no undo history", ! s2->canUndo() && ! s2->canRedo() && s2->getHistorySizeForTesting() == 0);
        check ("K4 A / B: slot A loaded (ratio position)", getS (pid::compRatio), 0.0f, 0.0f);
        check ("K4 ... active slot A", (float) s2->getActiveSlot(), 0.0f, 0.0f);
        s2->setActiveSlot (1);
        check ("K4 ... switching to B gives B's ratio position", getS (pid::compRatio), 4.0f, 0.0f);
        check ("K4 ... and B's Mix", getS (pid::mix), 40.0f, 0.01f);

        MemoryBlock before;
        s2->getStateInformation (before);
        Random rng (99);
        for (int k = 0; k < 20; ++k)
        {
            MemoryBlock junk ((size_t) (1 + rng.nextInt (400)));
            for (size_t i = 0; i < junk.getSize(); ++i)
                junk[i] = (char) rng.nextInt (256);
            s2->setStateInformation (junk.getData(), (int) junk.getSize());
        }
        juce::XmlElement other ("OtherState");
        other.setAttribute ("version", 1);
        MemoryBlock otherData;
        AudioProcessor::copyXmlToBinary (other, otherData);
        s2->setStateInformation (otherData.getData(), (int) otherData.getSize());
        MemoryBlock after;
        s2->getStateInformation (after);
        check1 ("K4 20 blocks of random bytes and a state of another kind change nothing", before == after);
    }
    // K4 a state (or a host) with NaN for a value: the default is taken, there is sound, and nothing passes the NaN on
    {
        auto p = makeProc (block, nullptr);
        MemoryBlock mb;
        p->getStateInformation (mb);
        auto xml = AudioProcessor::getXmlFromBinary (mb.getData(), (int) mb.getSize());
        int planted = 0;
        for (auto* e : xml->getChildByName ("KOHAKU")->getChildWithTagNameIterator ("PARAM"))
            if (StringArray { pid::drive, pid::mix, pid::output, pid::compThresh }.contains (e->getStringAttribute ("id")))
            {
                e->setAttribute ("value", "nan");
                ++planted;
            }
        auto* compare = xml->getChildByName ("Compare");
        auto* slotB = compare->createNewChildElement ("Slot");
        slotB->setAttribute ("index", 1);
        slotB->setAttribute (pid::mix, "nan");
        slotB->setAttribute (pid::drive, "nan");
        slotB->setAttribute (pid::compThresh, 3.0);
        AudioProcessor::copyXmlToBinary (*xml, mb);
        check ("K4 a state with NaN for four parameters and in slot B (values planted)", (float) planted, 4.0f, 0.0f);
        auto peakAfter = [&] (KohakuAudioProcessor& q)
        {
            AudioBuffer<float> buf (2, block);
            MidiBuffer m;
            for (int k = 0; k < 20; ++k)
            {
                for (int c = 0; c < 2; ++c)
                    for (int i = 0; i < block; ++i)
                        buf.setSample (c, i, 0.25f * (float) std::sin (0.05 * (k * block + i)));
                fakeMs += 11;
                q.processBlock (buf, m);
            }
            return buf.getMagnitude (0, block);
        };
        p->setStateInformation (mb.getData(), (int) mb.getSize());
        auto text = [&] (const String& id) { return p->apvts.getParameter (id)->getCurrentValueAsText(); };
        checkText ("K4 ... the four parameters are at their defaults", text (pid::drive) + ", " + text (pid::mix) + ", " + text (pid::output) + ", " + text (pid::compThresh),
                   "0.0 dB, 100 %, 0.0 dB, -18 dBFS");
        check1 ("K4 ... there is sound", peakAfter (*p) > 0.1f);
        p->setActiveSlot (1);
        checkText ("K4 ... slot B: defaults for the NaNs, its own threshold", text (pid::drive) + ", " + text (pid::mix) + ", " + text (pid::compThresh), "0.0 dB, 100 %, -36 dBFS");
        check1 ("K4 ... and sound", peakAfter (*p) > 0.05f);
        MemoryBlock again;
        p->getStateInformation (again);
        check1 ("K4 ... the state saved again holds no NaN",
                ! AudioProcessor::getXmlFromBinary (again.getData(), (int) again.getSize())->toString().containsIgnoreCase ("nan"));
        for (const auto& id : { pid::drive, pid::mix, pid::output })
            p->apvts.getParameter (id)->setValue (std::numeric_limits<float>::quiet_NaN()),
            p->apvts.getRawParameterValue (id)->store (std::numeric_limits<float>::quiet_NaN());
        check1 ("K4 a host setting NaN itself: still sound", peakAfter (*p) > 0.05f);
    }
    // K15 an A / B switch writes its parameters one after the other. A block that is processed in the middle of it (by
    // the audio thread; here, to the same effect every time, from inside the first change) still has the old settings
    // whole: the output is that of the same block processed just before the switch.
    {
        std::vector<float> outputs[2];
        for (int way = 0; way < 2; ++way)
        {
            auto p = makeProc (block, nullptr);
            for (const auto& [id, v] : std::initializer_list<std::pair<String, float>> { { pid::compGain, 5.0f }, { pid::limIn, 1.0f }, { pid::limLevel, 0.0f }, { pid::output, 3.0f } })
                setRaw (*p, id, v);
            p->setActiveSlot (1);
            for (const auto& [id, v] : std::initializer_list<std::pair<String, float>> { { pid::compIn, 0.0f }, { pid::compGain, 0.0f }, { pid::limIn, 0.0f }, { pid::output, -3.0f } })
                setRaw (*p, id, v);
            p->setActiveSlot (0);
            int pos = 0;
            auto feed = [&] (int blocks)
            {
                AudioBuffer<float> buf (2, block);
                MidiBuffer m;
                for (int k = 0; k < blocks; ++k)
                {
                    for (int i = 0; i < block; ++i, ++pos)
                        for (int c = 0; c < 2; ++c)
                            buf.setSample (c, i, 0.4f * (float) std::sin (0.13 * pos));
                    fakeMs += 11;
                    p->processBlock (buf, m);
                    for (int i = 0; i < block; ++i)
                        outputs[way].push_back (buf.getSample (0, i));
                }
            };
            feed (60);
            OnChange onChange;
            int inside = 0;
            if (way == 0)
                onChange.run = [&] { if (inside++ == 0) feed (1); };
            else
                feed (1);
            p->apvts.getParameter (pid::compIn)->addListener (&onChange);
            p->setActiveSlot (1);
            p->apvts.getParameter (pid::compIn)->removeListener (&onChange);
            if (way == 0)
                check ("K15 A / B switch: one block processed between two of its parameter changes", (float) jmin (inside, 1), 1.0f, 0.0f);
            feed (20);
        }
        float diff = 0.0f;
        for (size_t i = 0; i < outputs[0].size(); ++i)
            diff = jmax (diff, std::abs (outputs[0][i] - outputs[1][i]));
        check1 ("K15 ... equally long outputs", outputs[0].size() == outputs[1].size());
        check ("K15 ... that block has the settings from before the switch, whole (max difference)", diff, 0.0f, 0.0f);
    }
    // K16 the sound after an A / B switch, an Undo and a loaded state is at once (after the 20 ms cross-fade) the one the
    // plug-in would make had it had these settings all along, with the gain reduction they have by then; on the way there
    // the level stays between the two. A 220 Hz tone with harmonics whose level goes up and down like speech.
    {
        using Values = std::vector<std::pair<String, float>>;
        struct Case { const char* name; int how; Values a, b; };      // how: 0 A / B, 1 Undo, 2 a state loaded
        const Case cases[] {
            { "A / B: THRESHOLD -42 to -12, RECOVERY A1", 0, { { pid::compThresh, 0.0f }, { pid::compRatio, 4.0f }, { pid::compRecovery, 4.0f } },
                                                             { { pid::compThresh, 15.0f }, { pid::compRatio, 4.0f }, { pid::compRecovery, 4.0f } } },
            { "A / B: back", 0, { { pid::compThresh, 15.0f }, { pid::compRatio, 4.0f }, { pid::compRecovery, 4.0f } },
                                { { pid::compThresh, 0.0f }, { pid::compRatio, 4.0f }, { pid::compRecovery, 4.0f } } },
            { "A / B: compressor with GAIN +8 to limiter, OUTPUT -3", 0, { { pid::compThresh, 5.0f }, { pid::compRatio, 3.0f }, { pid::compGain, 4.0f } },
                                { { pid::compIn, 0.0f }, { pid::limIn, 1.0f }, { pid::limLevel, 0.0f }, { pid::output, -3.0f } } },
            { "Undo of THRESHOLD -12 to -42", 1, { { pid::compThresh, 0.0f }, { pid::compRatio, 3.0f }, { pid::compRecovery, 5.0f } },
                                { { pid::compThresh, 15.0f }, { pid::compRatio, 3.0f }, { pid::compRecovery, 5.0f } } },
            { "state loaded: RATIO 6:1 to 1.5:1, GAIN +10 to 0", 2, { { pid::compThresh, 3.0f }, { pid::compRatio, 4.0f }, { pid::compGain, 5.0f } },
                                { { pid::compThresh, 3.0f }, { pid::compRatio, 0.0f } } } };
        const int before = 280, after = 95, step = 240;      // blocks (3 s, 1 s); samples (5 ms)
        for (const auto& k : cases)
        {
            auto put = [&] (KohakuAudioProcessor& p, const Values& v) { for (const auto& [id, x] : v) setRaw (p, id, x); };
            std::vector<double> levels[3];                   // switched, A all along, B all along (dB, steps of 5 ms)
            for (int way = 0; way < 3; ++way)
            {
                auto p = makeProc (block, nullptr);
                MemoryBlock stateB;
                put (*p, k.b);
                p->getStateInformation (stateB);
                if (way == 0 && k.how == 0)
                {
                    p->setActiveSlot (1);
                    for (auto* prm : p->getParameters())
                        prm->setValueNotifyingHost (prm->getDefaultValue());
                    put (*p, k.a);
                }
                else if (way == 1 || (way == 0 && k.how == 2))
                {
                    p = makeProc (block, nullptr);
                    put (*p, k.a);
                }
                else if (way == 0)      // Undo: THRESHOLD is turned from b's to a's before the audio starts
                {
                    auto* prm = p->apvts.getParameter (pid::compThresh);
                    prm->beginChangeGesture();
                    prm->setValueNotifyingHost (prm->convertTo0to1 (k.a[0].second));
                    prm->endChangeGesture();
                }
                std::vector<float> y;
                AudioBuffer<float> buf (2, block);
                MidiBuffer m;
                for (int b = 0, pos = 0; b < before + after; ++b)
                {
                    if (b == before && way == 0)
                    {
                        if (k.how == 0) p->setActiveSlot (0);
                        else if (k.how == 1) p->undo();
                        else p->setStateInformation (stateB.getData(), (int) stateB.getSize());
                    }
                    for (int i = 0; i < block; ++i, ++pos)
                    {
                        const double t = pos / sr, w = MathConstants<double>::twoPi * 220.0 * t;
                        const double e = 0.12 + 0.88 * std::pow (std::sin (MathConstants<double>::pi * 1.7 * t + 0.4), 2.0);
                        const float x = (float) (0.45 * e * (std::sin (w) + 0.5 * std::sin (2.0 * w) + 0.25 * std::sin (3.0 * w)));
                        buf.setSample (0, i, x);
                        buf.setSample (1, i, 0.7f * x);
                    }
                    fakeMs += 11;
                    p->processBlock (buf, m);
                    y.insert (y.end(), buf.getReadPointer (0), buf.getReadPointer (0) + block);
                }
                for (size_t i = 0; i + (size_t) step <= y.size(); i += (size_t) step)
                {
                    double sum = 0.0;
                    for (size_t j = i; j < i + (size_t) step; ++j)
                        sum += (double) y[j] * y[j];
                    levels[way].push_back (10.0 * std::log10 (sum / step + 1.0e-12));
                }
            }
            const size_t at = (size_t) (before * block / step);
            double apart = 0.0, off = 0.0, past = 0.0;
            for (size_t i = at; i < levels[0].size(); ++i)
            {
                apart = jmax (apart, std::abs (levels[1][i] - levels[2][i]));
                if (i >= at + 6)
                    off = jmax (off, std::abs (levels[0][i] - levels[2][i]));
                else
                    past = jmax (past, levels[0][i] - jmax (levels[1][i], levels[2][i]), jmin (levels[1][i], levels[2][i]) - levels[0][i]);
            }
            check1 (String ("K16 ") + k.name + ": the two settings are up to " + String (apart, 1) + " dB apart", apart > 3.0);
            check (String ("K16 ... from 30 ms on the level is the new settings' own (largest difference, dB)"), (float) off, 0.0f, 1.0f);
            check (String ("K16 ... and before that between the two (furthest past either, dB)"), (float) past, 0.0f, 0.5f);
        }
    }

    //==========================================================================================================
    auto proc = makeProc (block, nullptr);
    GestureCounter gestures;
    for (auto* p : proc->getParameters())
        p->addListener (&gestures);
    std::unique_ptr<AudioProcessorEditor> edOwner (proc->createEditorAndMakeActive());
    auto* ed = dynamic_cast<KohakuAudioProcessorEditor*> (edOwner.get());
    auto* view = &ed->getView();
    view->useManualClockForTesting();

    double simMs = 1000.0;
    int audioPos = 0;
    auto tickView = [&] (double ms)
    {
        simMs += ms;
        view->tick (simMs);
    };
    auto runAudio = [&] (double seconds)
    {
        AudioBuffer<float> buf (2, block);
        MidiBuffer midi;
        const int total = (int) (seconds * sr);
        for (int done = 0; done < total; done += block)
        {
            if (audioPos + block > len) audioPos = 0;
            for (int c = 0; c < 2; ++c)
                buf.copyFrom (c, 0, signal, c, audioPos, block);
            proc->processBlock (buf, midi);
            audioPos += block;
            fakeMs += 11;
            tickView (1000.0 * block / sr);
        }
    };
    auto settle = [&] { MessageManager::getInstance()->runDispatchLoopUntil (settleMs); };
    auto param = [&] (const String& id) { return proc->apvts.getParameter (id); };
    auto setP = [&] (const String& id, float v) { auto* p = param (id); p->setValueNotifyingHost (p->convertTo0to1 (v)); };
    auto get = [&] (const String& id) { auto* p = param (id); return p->convertFrom0to1 (p->getValue()); };

    auto src = Desktop::getInstance().getMainMouseSource();
    int64 clock = 1000000;
    auto mk = [&] (Component& c, Point<float> pos, Point<float> down, int clicks, bool dragged, ModifierKeys mods)
    {
        const Time t (++clock);
        return MouseEvent (src, pos, mods, MouseInputSource::defaultPressure, MouseInputSource::defaultOrientation,
                           MouseInputSource::defaultRotation, MouseInputSource::defaultTiltX, MouseInputSource::defaultTiltY,
                           &c, &c, t, down, t, clicks, dragged);
    };
    const ModifierKeys left (ModifierKeys::leftButtonModifier);
    auto dragRaw = [&] (Component& c, Point<float> a, Point<float> b, ModifierKeys mods = ModifierKeys (ModifierKeys::leftButtonModifier))
    {
        c.mouseDown (mk (c, a, a, 1, false, mods));
        for (int s = 1; s <= 8; ++s)
            c.mouseDrag (mk (c, a + (b - a) * ((float) s / 8.0f), a, 1, true, mods));
        c.mouseUp (mk (c, b, a, 1, true, mods));
    };
    auto clickRaw = [&] (Component& c, Point<float> a, ModifierKeys mods = ModifierKeys (ModifierKeys::leftButtonModifier), int clicks = 1)
    {
        c.mouseDown (mk (c, a, a, clicks, false, mods));
        c.mouseUp (mk (c, a, a, clicks, false, mods));
    };
    auto doubleClickRaw = [&] (Component& c, Point<float> a)
    {
        clickRaw (c, a, left, 1);
        clickRaw (c, a, left, 2);
        c.mouseDoubleClick (mk (c, a, a, 2, false, left));
    };
    auto wheelRaw = [&] (Component& c, float delta, bool smooth = false)
    {
        MouseWheelDetails w;
        w.deltaX = 0.0f;
        w.deltaY = delta;
        w.isReversed = false;
        w.isSmooth = smooth;
        w.isInertial = false;
        const auto centre = c.getLocalBounds().toFloat().getCentre();
        c.mouseWheelMove (mk (c, centre, centre, 0, false, ModifierKeys()), w);
    };
    auto typeInto = [&] (ValueWell& v, const String& text)
    {
        v.showEditor();
        if (auto* te = v.getCurrentTextEditor())
            te->setText (text, false);
        v.hideEditor (false);       // what Enter does
    };
    auto centreOf = [] (Component& c) { return c.getLocalBounds().toFloat().getCentre(); };
    auto deg = [] (float radians) { return radians * 180.0f / MathConstants<float>::pi; };

    say ("editor tests (settle " + String (settleMs) + " ms):");

    // ================================================================ U1 sizes
    {
        auto& theme = *SharedResourcePointer<ThemeManager>();
        const int want[5][2] = { { 900, 450 }, { 1200, 600 }, { 1500, 750 }, { 1800, 900 }, { 2400, 1200 } };
        for (int i = 0; i < 5; ++i)
        {
            theme.setScale (kScales[i]);
            const auto img = snapshot (*ed);
            check1 ("U1 scale " + String (juce::roundToInt (kScales[i] * 100.0f)) + " %: window " + String (ed->getWidth()) + " x " + String (ed->getHeight())
                        + ", snapshot " + String (img.getWidth()) + " x " + String (img.getHeight()),
                    ed->getWidth() == want[i][0] && ed->getHeight() == want[i][1] && img.getWidth() == want[i][0] && img.getHeight() == want[i][1]
                        && ed->getWidth() == 2 * ed->getHeight());
        }
        theme.setScale (1.0f);
    }

    // ================================================================ U14 nothing is redrawn at rest
    {
        settle();
        for (int k = 0; k < 20; ++k)
            tickView (16.7);
        const int before = getRedrawCount();
        for (int k = 0; k < 100; ++k)
            tickView (16.7);
        check ("U14 at rest (no audio): redraws of moving parts in 100 ticks", (float) (getRedrawCount() - before), 0.0f, 0.0f);
        check1 ("first open: Sakura theme", currentTheme() == ThemeId::Sakura);
        check1 ("first open: the Simple view", view->getShownView() == ViewId::Simple);
        check1 ("first open: Undo and Redo greyed out", ! view->undoButton.isEnabled() && ! view->redoButton.isEnabled());
        checkText ("version in the hint bar", view->versionLabel.getText(), "Kohaku " JucePlugin_VersionString);
        // nothing in the window keeps the keyboard after a click (Enter would press a button instead of reaching the host)
        int keep = 0;
        for (auto* c : view->getChildren())
            if (c->getWantsKeyboardFocus())
                ++keep;
        check ("no button, knob, lever or well wants the keyboard focus", (float) keep, 0.0f, 0.0f);
        checkText ("first open: default hint", view->hintLabel.getText(), view->defaultHint());
    }
    for (auto* k : view->stepped)
        k->setAnimationForTesting (false);

    // everything up to U16 is about the full panel; the two views have their own part (U20 to U28)
    SharedResourcePointer<ThemeManager>()->setView (ViewId::Full);
    tickView (16.7);

    // ================================================================ U2 / U2b lettering
    auto textChecks = [&] (const String& label)
    {
        // the panel is drawn again here at the current font width
        {
            Image img (Image::RGB, geo::kWidth, geo::kHeight, true);
            Graphics g (img);
            drawFaceplate (g, pal(), view->getShownView());
        }
        const auto& texts = engraveLog();
        auto solids = solidsLog();
        for (auto* b : std::initializer_list<Component*> { &view->aButton, &view->bButton, &view->copyButton, &view->undoButton,
                                                           &view->redoButton, &view->simpleButton, &view->fullButton, &view->gearButton })
            if (b->isVisible())
                solids.push_back ({ b->getBounds().toFloat(), false, "button" });
        float worstFit = 1.0e9f, minFont = 1.0e9f;
        String worstText;
        for (const auto& t : texts)
        {
            if (t.box.getWidth() - t.neededWidth < worstFit)
            {
                worstFit = t.box.getWidth() - t.neededWidth;
                worstText = t.text;
            }
            minFont = jmin (minFont, t.fontHeight);
        }
        check1 (label + " every text has its room (" + String ((int) texts.size()) + " texts, tightest '" + worstText + "' "
                    + String (worstFit, 1) + " px to spare)", worstFit >= 0.0f);
        check1 (label + " smallest text " + String (minFont, 1) + " px >= " + String (kMinFontHeight, 1), minFont >= kMinFontHeight - 1.0e-3f);
        int overlaps = 0;
        for (size_t i = 0; i < texts.size(); ++i)
            for (size_t j = i + 1; j < texts.size(); ++j)
                if (texts[i].ink.expanded (1.0f).intersects (texts[j].ink))
                {
                    ++overlaps;
                    say ("    text overlap: '" + texts[i].text + "' / '" + texts[j].text + "'");
                }
        check1 (label + " no two texts overlap", overlaps == 0);
        int hits = 0;
        for (const auto& t : texts)
            for (const auto& s : solids)
            {
                if ((t.group == "grFace" && s.name == "grMeter") || (t.group == "outFace" && s.name == "outMeter"))
                    continue;
                bool hit;
                if (s.circle)
                {
                    const auto cc = s.r.getCentre();
                    const float rr = s.r.getWidth() * 0.5f + (s.name == "cap" ? 2.0f : 0.0f);
                    const float nx = jlimit (t.ink.getX(), t.ink.getRight(), cc.x), ny = jlimit (t.ink.getY(), t.ink.getBottom(), cc.y);
                    hit = Point<float> (nx, ny).getDistanceFrom (cc) < rr;
                }
                else
                {
                    hit = t.ink.intersects (s.r.expanded (1.0f));
                }
                if (hit)
                {
                    ++hits;
                    say ("    text '" + t.text + "' touches " + s.name + " at " + s.r.toString());
                }
            }
        check1 (label + " no text touches a cap, lever, lamp, screw, well, button or another meter", hits == 0);
        int outside = 0;
        for (const auto& t : texts)
            if (t.ink.getX() < geo::kEar || t.ink.getRight() > (float) geo::kWidth - geo::kEar || t.ink.getBottom() > geo::kHintTop)
            {
                ++outside;
                say ("    outside the panel: " + t.text);
            }
        check1 (label + " every text between the ears and above the hint bar", outside == 0);
        // the longest values fit their wells
        float worstWell = 1.0e9f;
        String worstWellText;
        for (auto t : { "-42 dBFS", "-17.5 dBFS", "1500 ms", "Auto 1", "Auto 2", "+20 dB", "+18.0 dB", "-12.0 dB", "100 %", "99.9 %", "1.5:1" })
        {
            const float spare = (float) view->wellFor (kThreshKnob).getWidth() - 8.0f - textWidth (uiFont (lettering (view->getShownView()).value, true), t);
            if (spare < worstWell)
            {
                worstWell = spare;
                worstWellText = t;
            }
        }
        check1 (label + " the longest values fit the wells (tightest '" + worstWellText + "' " + String (worstWell, 1) + " px to spare)", worstWell >= 0.0f);
        for (auto* b : { &view->undoButton, &view->redoButton, &view->copyButton, &view->simpleButton, &view->fullButton })
            for (const auto& t : { b->getButtonText(), String (b == &view->copyButton ? "Copy to A" : b == &view->fullButton ? "Full (8)" : "") })
            {
                if (t.isEmpty())
                    continue;
                const float need = textWidth (uiFont (kButtonFont, true), t);
                check1 (label + " '" + t + "' fits its button (" + String (need, 1) + " of " + String (b->getWidth()) + " px)", need <= (float) b->getWidth() - 8.0f);
            }
    };
    textChecks ("U2");
    {
        Array<Label*> labels;
        collectLabels (*ed, labels);
        bool allOne = true;
        for (auto* l : labels)
            allOne = allOne && l->getMinimumHorizontalScale() == 1.0f;
        check1 ("U2 no label is squeezed (" + String (labels.size()) + " labels, minimum horizontal scale 1)", allOne);
    }
    setFontStretchForTesting (1.12f);
    textChecks ("U2b font 12 % wider:");
    setFontStretchForTesting (1.0f);
    check1 ("U2b font width back to normal", getFontStretch() == 1.0f
                && std::abs (textWidth (uiFont (16.0f), "THRESHOLD") - GlyphArrangement::getStringWidth (Font (FontOptions (uiTypefaceName(), 16.0f, Font::plain)), "THRESHOLD")) < 0.01f);
    {
        // drawn again at the normal width for the tests below
        Image img (Image::RGB, geo::kWidth, geo::kHeight, true);
        Graphics g (img);
        drawFaceplate (g, pal(), view->getShownView());
    }

    // ================================================================ hints (U2: they fit; U13: they start with the name)
    auto allHints = [&] (bool mac)
    {
        StringArray h;
        std::function<void (Component&)> walk = [&] (Component& c)
        {
            if (c.getProperties().contains ("hint"))
                h.add (keyNames (c.getProperties()["hint"].toString(), mac));
            for (auto* ch : c.getChildren())
                walk (*ch);
        };
        walk (*view);
        h.add (view->defaultHint());
        h.add (ko (u8"GR — 지금 줄어든 양: L 13.2 dB · R 12.9 dB (LIMIT이 누르는 중)"));
        h.add (ko (u8"OUT — 출력 VU: -20 VU 아래 (0 VU = -18 dBFS = +4 dBu)"));
        h.add (ko (u8"OUT — 출력 VU: -14.5 VU (0 VU = -18 dBFS = +4 dBu)"));
        h.add (ko (u8"Copy to A — 지금 설정을 A에 그대로 복사합니다 (Undo로 되돌릴 수 있습니다)"));
        return h;
    };
    {
        // the texts that depend on the state, from the view itself
        setP (pid::compRecovery, (float) kAuto1);
        setP (pid::compIn, 0.0f);
        tickView (16.7);
        const auto autoHint = view->hintFor (view->stepped[kCompRecKnob]);
        const auto gainOff = view->hintFor (view->stepped[kGainKnob]);
        setP (pid::compIn, 1.0f);
        setP (pid::compRecovery, 1.0f);
        tickView (16.7);
        checkText ("U13 RECOVERY at a fixed time", view->hintFor (view->stepped[kCompRecKnob]).upToFirstOccurrenceOf (" ", false, false), "RECOVERY");
        checkText ("U13 RECOVERY at A1 / A2: the A1 text", autoHint.substring (0, 4), "A1 " + String::charToString ((juce_wchar) 0x2014));
        checkText ("U13 GAIN with COMPRESS off", gainOff, ko (u8"GAIN — COMPRESS가 꺼져 있어 지금은 걸리지 않습니다 (하드웨어와 같은 방식)"));
        setP (pid::compRecovery, (float) kAuto1);
        const float room = (float) view->hintLabel.getWidth();
        for (bool mac : { false, true })
        {
            auto hints = allHints (mac);
            hints.add (autoHint);
            hints.add (gainOff);
            hints.add (ko (u8"LINK — 모노 트랙에서는 쓰이지 않습니다"));
            float longest = 0.0f;
            String longestText;
            for (const auto& t : hints)
            {
                const float w = textWidth (uiFont (kHintFont), t);
                if (w > longest) { longest = w; longestText = t; }
            }
            check1 (String ("U2 hints (") + (mac ? "Mac" : "Windows") + " keys, " + String (hints.size()) + "): longest " + String (longest, 0) + " of "
                        + String (room, 0) + " px (" + String (100.0f * longest / room, 1) + " %) <= 90 %", longest <= 0.9f * room);
            if (longest > 0.9f * room)
                say ("    longest: " + longestText);
        }
    }

    // ================================================================ U13 hints name their control
    {
        struct H { Component* c; String name; };
        std::vector<H> want;
        for (int k = 0; k < kNumStepKnobs; ++k)
        {
            if (k != kCompRecKnob && k != kLimRecKnob)
                want.push_back ({ view->stepped[k], steppedSpec (k).caption });
            want.push_back ({ view->wells[k], steppedSpec (k).caption });
        }
        for (int k = 0; k < kNumContKnobs; ++k)
        {
            want.push_back ({ view->continuous[k], continuousSpec (k).caption });
            want.push_back ({ view->wells[kNumStepKnobs + k], continuousSpec (k).caption });
        }
        const char* leverNames[kNumLevers] = { "COMPRESS IN", "ATTACK", "LIMIT IN", "ATTACK", "LINK", "IN", "SAT" };
        for (int k = 0; k < kNumLevers; ++k)
            want.push_back ({ view->levers[k], leverNames[k] });
        want.push_back ({ &view->compLamp, "COMPRESS" });
        want.push_back ({ &view->limLamp, "LIMIT" });
        want.push_back ({ &view->heatLamp, "HEAT" });
        want.push_back ({ &view->overLamp, "OVER" });
        want.push_back ({ &view->grMeter, "GR" });
        want.push_back ({ &view->vuMeter, "OUT" });
        want.push_back ({ &view->aButton, "A / B" });
        want.push_back ({ &view->bButton, "A / B" });
        want.push_back ({ &view->copyButton, "Copy to B" });
        want.push_back ({ &view->undoButton, "Undo" });
        want.push_back ({ &view->redoButton, "Redo" });
        want.push_back ({ &view->gearButton, ko (u8"설정(톱니)") });
        int bad = 0;
        for (const auto& w : want)
        {
            const auto h = view->hintFor (w.c);
            if (! h.startsWith (w.name + " "))
            {
                ++bad;
                say ("    hint of " + w.name + ": " + h);
            }
        }
        check1 ("U13 every control's hint starts with its name (" + String ((int) want.size()) + " controls)", bad == 0);
        const auto outHint = view->hintFor (view->continuous[kOutputKnob]);
       #if JUCE_MAC
        check1 ("U13 the Mac build names Cmd", outHint.contains ("Cmd+") && ! outHint.contains ("Ctrl"));
       #else
        check1 ("U13 the Windows build names Ctrl", outHint.contains ("Ctrl+") && ! outHint.contains ("Cmd"));
       #endif
    }

    // ================================================================ U3 stepped knobs
    {
        int angleBad = 0, dotBad = 0;
        for (int k = 0; k < kNumStepKnobs; ++k)
        {
            auto& kn = *view->stepped[k];
            const auto& s = steppedSpec (k);
            for (int i = 0; i < s.n; ++i)
            {
                setP (s.paramID, (float) i);
                const float want = -0.5f * jmin (270.0f, 40.0f * (float) (s.n - 1)) + jmin (270.0f, 40.0f * (float) (s.n - 1)) * (float) i / (float) (s.n - 1);
                if (std::abs (kn.getShownAngleDeg() - want) > 0.01f)
                    ++angleBad;
                if (kn.getIndex() != i)
                    ++dotBad;
            }
            setP (s.paramID, (float) s.defaultIndex);
        }
        check1 ("U3 every position of the six knobs at its angle (within 0.01 deg)", angleBad == 0);
        check1 ("U3 ... and its dot lit", dotBad == 0);

        for (int k = 0; k < kNumStepKnobs; ++k)
        {
            auto& kn = *view->stepped[k];
            const auto& s = steppedSpec (k);
            const String nm = s.caption + (k == kLimRecKnob ? " (limiter)" : "");
            int labelBad = 0;
            for (int j = 0; j < s.labels.size(); ++j)
            {
                setP (s.paramID, (float) (s.labelAt[(size_t) j] == 0 ? s.n - 1 : 0));
                fakeMs += 1000;
                clickRaw (kn, kn.labelCentre (j));
                if (juce::roundToInt (get (s.paramID)) != s.labelAt[(size_t) j])
                    ++labelBad;
            }
            check1 ("U3 " + nm + ": a click on each number goes there", labelBad == 0);
            int dotBad2 = 0;
            for (int i = 0; i < s.n; ++i)
            {
                setP (s.paramID, (float) (i == 0 ? s.n - 1 : 0));
                fakeMs += 1000;
                clickRaw (kn, kn.dotCentre (i));
                if (juce::roundToInt (get (s.paramID)) != i)
                    ++dotBad2;
            }
            check1 ("U3 " + nm + ": a click on each dot goes there", dotBad2 == 0);
            setP (s.paramID, 2.0f);
            clickRaw (kn, kn.capCentre());
            check (("U3 " + nm + ": a click on the cap changes nothing (") + String (s.n) + " positions)", get (s.paramID), 2.0f, 0.0f);
            const float px = SteppedKnob::pixelsPerStep (s.n);
            setP (s.paramID, 1.0f);
            dragRaw (kn, kn.capCentre(), kn.capCentre() + Point<float> (0.0f, -2.0f * px - 1.0f));
            check ("U3 " + nm + ": dragged up 2 x " + String (px, 0) + " px: two positions up", get (s.paramID), 3.0f, 0.0f);
            dragRaw (kn, kn.capCentre(), kn.capCentre() + Point<float> (1.0f * px + 1.0f, 0.0f));
            check ("U3 " + nm + ": dragged right " + String (px, 0) + " px: one more", get (s.paramID), 4.0f, 0.0f);
            dragRaw (kn, kn.capCentre(), kn.capCentre() + Point<float> (0.0f, 40.0f * px));
            check ("U3 " + nm + ": dragged far down: stops at the first position", get (s.paramID), 0.0f, 0.0f);
            dragRaw (kn, kn.capCentre(), kn.capCentre() + Point<float> (0.0f, -40.0f * px));
            check ("U3 " + nm + ": dragged far up: stops at the last", get (s.paramID), (float) (s.n - 1), 0.0f);
            setP (s.paramID, 2.0f);
            fakeMs += 1000;
            wheelRaw (kn, 0.5f);
            check ("U3 " + nm + ": wheel up one notch", get (s.paramID), 3.0f, 0.0f);
            wheelRaw (kn, -0.5f);
            check ("U3 " + nm + ": wheel down one notch", get (s.paramID), 2.0f, 0.0f);
            for (int j = 0; j < 3; ++j)
                wheelRaw (kn, 0.1f, true);
            check ("U3 " + nm + ": a trackpad's 3 x 0.1: one position", get (s.paramID), 3.0f, 0.0f);
           #if JUCE_WINDOWS
            // Windows hands a touchpad's scroll and a fine wheel's on as many messages under one notch (120 units;
            // JUCE: 0.5 * units / 256 each): together a notch = one position
            auto units = [&] (int u) { wheelRaw (kn, 0.5f * (float) u / 256.0f); };
            setP (s.paramID, 2.0f);
            fakeMs += 1000;
            units (120);
            check ("U3 " + nm + ": one message of a whole notch: one position", get (s.paramID), 3.0f, 0.0f);
            setP (s.paramID, 2.0f);
            for (int j = 0; j < 9; ++j)
                units (12);
            check ("U3 " + nm + ": nine tenths of a notch: nothing yet", get (s.paramID), 2.0f, 0.0f);
            units (12);
            check ("U3 " + nm + ": the tenth: one position", get (s.paramID), 3.0f, 0.0f);
            for (int j = 0; j < 5; ++j)
                units (12);
            for (int j = 0; j < 9; ++j)
                units (-12);
            check ("U3 " + nm + ": half a notch up, then nine tenths down: nothing", get (s.paramID), 3.0f, 0.0f);
            units (-12);
            check ("U3 " + nm + ": ... the tenth down: one position down", get (s.paramID), 2.0f, 0.0f);
            units (60);
            clock += 2000;
            units (60);
            check ("U3 " + nm + ": half a notch, two seconds later another half: a new scroll, nothing", get (s.paramID), 2.0f, 0.0f);
            clock += 2000;
           #endif
            doubleClickRaw (kn, kn.capCentre());
            check ("U3 " + nm + ": double-click = the default", get (s.paramID), (float) s.defaultIndex, 0.0f);
        }

        // click areas: none meets another knob's or another control's
        int clash = 0, areas = 0;
        std::vector<std::pair<int, HitShape>> shapes;
        for (int k = 0; k < kNumStepKnobs; ++k)
            for (const auto& h : steppedHitShapes (k))
                shapes.push_back ({ k, h });
        areas = (int) shapes.size();
        auto meets = [] (const HitShape& a, const Rectangle<float>& b, bool bCircle)
        {
            if (a.circle && bCircle)
                return a.r.getCentre().getDistanceFrom (b.getCentre()) < 0.5f * (a.r.getWidth() + b.getWidth());
            if (a.circle || bCircle)
            {
                const auto& c = a.circle ? a.r : b;
                const auto& rr = a.circle ? b : a.r;
                const float nx = jlimit (rr.getX(), rr.getRight(), c.getCentreX()), ny = jlimit (rr.getY(), rr.getBottom(), c.getCentreY());
                return Point<float> (nx, ny).getDistanceFrom (c.getCentre()) < 0.5f * c.getWidth();
            }
            return a.r.intersects (b);
        };
        for (size_t i = 0; i < shapes.size(); ++i)
            for (size_t j = i + 1; j < shapes.size(); ++j)
                if (shapes[i].first != shapes[j].first && meets (shapes[i].second, shapes[j].second.r, shapes[j].second.circle))
                    ++clash;
        for (const auto& [k, h] : shapes)
        {
            for (auto* c : view->getChildren())
            {
                if (c == view->stepped[k] || c == view->wells[k] || c == &view->hintLabel || c == &view->versionLabel)
                    continue;
                if (dynamic_cast<SteppedKnob*> (c) != nullptr)
                    continue;      // (their click areas are compared above)
                bool hit;
                if (auto* lamp = dynamic_cast<Lamp*> (c))    // a lamp answers the mouse on its lens only
                    hit = meets (h, Rectangle<float> (2.0f * lamp->getLensRadius(), 2.0f * lamp->getLensRadius()).withCentre (c->getBounds().toFloat().getCentre()), true);
                else
                    hit = meets (h, c->getBounds().toFloat(), false);
                if (hit)
                {
                    ++clash;
                    say ("    knob " + steppedSpec (k).caption + " click area " + h.r.toString() + " meets " + c->getBounds().toString());
                }
            }
        }
        check1 ("U3 the click areas (" + String (areas) + ": caps + 6, numbers + 3, dots r 6) meet nothing of another control", clash == 0 && areas == 107);
    }

    // ================================================================ U4 continuous knobs and their wells
    {
        struct A { int knob; float v, wantDeg; };
        for (auto a : { A { kDriveKnob, -12.0f, 225.0f }, A { kDriveKnob, 0.0f, 333.0f }, A { kDriveKnob, 18.0f, 495.0f },
                        A { kMixKnob, 0.0f, 225.0f }, A { kMixKnob, 50.0f, 360.0f }, A { kMixKnob, 100.0f, 495.0f },
                        A { kOutputKnob, -12.0f, 225.0f }, A { kOutputKnob, 0.0f, 360.0f }, A { kOutputKnob, 12.0f, 495.0f } })
        {
            setP (continuousSpec (a.knob).paramID, a.v);
            check ("U4 " + continuousSpec (a.knob).caption + " " + String (a.v, 0) + ": pointer (deg)", deg (view->continuous[a.knob]->getPointerAngle()), a.wantDeg, 0.05f);
        }
        auto& dw = view->continuousWell (kDriveKnob);
        auto& mw = view->continuousWell (kMixKnob);
        typeInto (dw, "+1.5");
        checkText ("U4 DRIVE typed +1.5", dw.getText(), "+1.5 dB");
        typeInto (dw, "-0");
        checkText ("U4 DRIVE typed -0", dw.getText(), "0.0 dB");
        typeInto (mw, "37.5");
        checkText ("U4 MIX typed 37.5", mw.getText(), "37.5 %");
        typeInto (mw, "150");
        checkText ("U4 MIX typed 150", mw.getText(), "100 %");
        typeInto (mw, "60");
        for (const char* junk : { "", "abc", " ", "-", "dB" })
        {
            typeInto (mw, junk);
            check ("U4 MIX typed '" + String (junk) + "': unchanged", get (pid::mix), 60.0f, 0.01f);
        }
        checkText ("U4 ... and the well shows the value again", mw.getText(), "60 %");
        auto& tw = view->wellFor (kThreshKnob);
        typeInto (tw, "-23");
        check ("U4 THRESHOLD well typed -23: the nearest position (-24 dBFS)", thresholdDb (juce::roundToInt (get (pid::compThresh))), -24.0f, 0.0f);
        typeInto (view->wellFor (kCompRecKnob), "auto 2");
        check ("U4 RECOVERY well typed 'auto 2'", get (pid::compRecovery), (float) kAuto2, 0.0f);
        typeInto (view->wellFor (kCompRecKnob), "x");
        check ("U4 RECOVERY well typed 'x': unchanged", get (pid::compRecovery), (float) kAuto2, 0.0f);
        // LEVEL and THRESHOLD have negative positions only: a number without its minus sign means the negative one.
        // RECOVERY takes seconds with their unit
        typeInto (tw, "24");
        checkText ("U4 THRESHOLD well typed 24", tw.getText(), "-24 dBFS");
        typeInto (view->wellFor (kLevelKnob), "10");
        checkText ("U4 LEVEL well typed 10", view->wellFor (kLevelKnob).getText(), "-10.0 dBFS");
        typeInto (view->wellFor (kCompRecKnob), "1.5 s");
        checkText ("U4 RECOVERY well typed '1.5 s'", view->wellFor (kCompRecKnob).getText(), "1500 ms");
        typeInto (view->wellFor (kLimRecKnob), "0.2s");
        checkText ("U4 limiter RECOVERY well typed '0.2s'", view->wellFor (kLimRecKnob).getText(), "200 ms");
        setP (pid::limLevel, (float) kDefaultLimLevel);
        setP (pid::limRecovery, (float) kAuto1);
        // automation moves the parameter while a value for it is being typed: the box stays open and the typed value counts
        {
            mw.showEditor();
            if (auto* te = mw.getCurrentTextEditor())
                te->setText ("42", false);
            setP (pid::mix, 80.0f);
            tickView (16.7);
            check1 ("U4 MIX moved by the host while a value is typed: the text box stays", mw.isBeingEdited() && mw.getCurrentTextEditor()->getText() == "42");
            mw.hideEditor (false);
            check ("U4 ... Enter: the typed value", get (pid::mix), 42.0f, 0.01f);
            checkText ("U4 ... in the well", mw.getText(), "42 %");
            mw.showEditor();
            if (auto* te = mw.getCurrentTextEditor())
                te->setText ("13", false);
            setP (pid::mix, 70.0f);
            mw.hideEditor (true);      // Esc
            tickView (16.7);
            check ("U4 ... Esc: the host's value stays", get (pid::mix), 70.0f, 0.01f);
            checkText ("U4 ... and is shown", mw.getText(), "70 %");
            setP (pid::mix, 60.0f);
        }
        // Ctrl (Cmd on a Mac) + drag: a tenth of the movement, however the mouse delivers it; the key pressed in the
        // middle of a drag slows it from there on without a jump
        for (int k = 0; k < kNumContKnobs; ++k)
        {
            auto& kn = *view->continuous[k];
            const String id = continuousSpec (k).paramID, nm = "U4 " + continuousSpec (k).caption;
            const ModifierKeys fine (ModifierKeys::leftButtonModifier | ModifierKeys::commandModifier);
            auto prop = [&] { return param (id)->getValue(); };
            auto dragUp = [&] (int events, float px, std::function<ModifierKeys (int)> mods)
            {
                param (id)->setValueNotifyingHost (0.3f);
                const float from = prop();
                const auto a = centreOf (kn);
                kn.mouseDown (mk (kn, a, a, 1, false, mods (0)));
                float largest = 0.0f, last = from;
                for (int j = 1; j <= events; ++j)
                {
                    kn.mouseDrag (mk (kn, a + Point<float> (0.0f, -px * (float) j), a, 1, true, mods (j)));
                    largest = jmax (largest, std::abs (prop() - last));
                    last = prop();
                }
                kn.mouseUp (mk (kn, a + Point<float> (0.0f, -px * (float) events), a, 1, true, mods (events)));
                return std::pair<float, float> { prop() - from, largest };
            };
            check (nm + ": drag of 40 px: 40 / 250 of the travel", dragUp (8, 5.0f, [&] (int) { return left; }).first, 0.16f, 0.004f);
            check (nm + ": the same with Ctrl / Cmd: a tenth of it", dragUp (8, 5.0f, [&] (int) { return fine; }).first, 0.016f, 0.004f);
            check (nm + ": ... in 40 events of one pixel", dragUp (40, 1.0f, [&] (int) { return fine; }).first, 0.016f, 0.004f);
            const auto mid = dragUp (40, 1.0f, [&] (int j) { return j <= 20 ? left : fine; });
            check (nm + ": 20 px, then 20 px with the key pressed", mid.first, 0.088f, 0.004f);
            check1 (nm + ": ... and no jump on the way (largest step " + String (mid.second, 4) + ")", mid.second <= 0.008f);
            // far past the end stop, then the key: the knob comes back at once, not after ten times the way past it
            const auto a = centreOf (kn);
            param (id)->setValueNotifyingHost (0.3f);
            kn.mouseDown (mk (kn, a, a, 1, false, left));
            kn.mouseDrag (mk (kn, a + Point<float> (0.0f, -400.0f), a, 1, true, left));
            const float end = prop();
            kn.mouseDrag (mk (kn, a + Point<float> (0.0f, -360.0f), a, 1, true, fine));
            check (nm + ": 400 px up: at the end", end, 1.0f, 0.0f);
            check (nm + ": ... 40 px back with the key: a tenth of 40 px below it", prop(), 1.0f - 0.016f, 0.004f);
            kn.mouseUp (mk (kn, a + Point<float> (0.0f, -360.0f), a, 1, true, fine));
        }
        fakeMs += 1000;
        for (int k = 0; k < kNumContKnobs; ++k)
        {
            auto& kn = *view->continuous[k];
            setP (continuousSpec (k).paramID, continuousSpec (k).minV);
            kn.mouseDoubleClick (mk (kn, centreOf (kn), centreOf (kn), 2, false, left));
            const auto* prm = param (continuousSpec (k).paramID);
            check ("U4 " + continuousSpec (k).caption + ": double-click = the default", get (continuousSpec (k).paramID),
                   prm->convertFrom0to1 (prm->getDefaultValue()), 1.0e-4f);
        }
        setP (pid::compThresh, (float) kDefaultThreshold);
        setP (pid::compRecovery, (float) kAuto1);
    }

    // ================================================================ U5 levers
    {
        const char* names[kNumLevers] = { "COMPRESS IN", "COMPRESS ATTACK", "LIMIT IN", "LIMIT ATTACK", "LINK", "IN (Bypass)", "SAT" };
        for (int k = 0; k < kNumLevers; ++k)
        {
            auto& lv = *view->levers[k];
            const auto& s = leverSpec (k);
            const float before = get (s.paramID);
            clickRaw (lv, lv.leverCentre());
            const float after = get (s.paramID);
            check1 (String ("U5 ") + names[k] + ": a click flips it (" + String (before, 0) + " -> " + String (after, 0) + ")", std::abs (after - before) > 0.5f);
            const bool upNow = lv.isUp();
            setP (s.paramID, before);
            check1 (String ("U5 ") + names[k] + ": follows the host", lv.isUp() != upNow);
            if (s.twoWay)
            {
                setP (s.paramID, 1.0f);
                clickRaw (lv, lv.labelCentre (true));
                check (String ("U5 ") + names[k] + ": a click on FAST goes to Fast", get (s.paramID), 0.0f, 0.0f);
                clickRaw (lv, lv.labelCentre (true));
                check (String ("U5 ") + names[k] + ": ... and again stays there", get (s.paramID), 0.0f, 0.0f);
                clickRaw (lv, lv.labelCentre (false));
                check (String ("U5 ") + names[k] + ": a click on SLOW goes to Slow", get (s.paramID), 1.0f, 0.0f);
                setP (s.paramID, before);
            }
        }
        check1 ("U5 IN up = processing", view->levers[kBypassLever]->isUp() == (get (pid::bypass) < 0.5f));
        check1 ("U5 stereo: LINK active, its lamp lit", ! view->levers[kLinkLever]->isInactive() && view->levers[kLinkLever]->isLampLit());
        // on a mono track LINK has nothing to link: shown greyed, lamp off, its hint says so; the parameter keeps its value
        {
            auto pm = std::make_unique<KohakuAudioProcessor>();
            pm->setPlayConfigDetails (1, 1, sr, block);
            pm->prepareToPlay (sr, block);
            std::unique_ptr<AudioProcessorEditor> em (pm->createEditorAndMakeActive());
            auto& vm = dynamic_cast<KohakuAudioProcessorEditor*> (em.get())->getView();
            vm.useManualClockForTesting();
            vm.tick (1000.0);
            auto& link = *vm.levers[kLinkLever];
            check1 ("U5 mono: LINK greyed (alpha " + String (link.getAlpha(), 2) + "), lamp off", link.isInactive() && link.getAlpha() < 0.7f && ! link.isLampLit());
            checkText ("U5 mono: LINK hint", vm.hintFor (&link), ko (u8"LINK — 모노 트랙에서는 쓰이지 않습니다"));
            auto* lp = pm->apvts.getParameter (pid::link);
            check ("U5 mono: the Link parameter keeps its value", lp->getValue(), 1.0f, 0.0f);
            pm->editorBeingDeleted (em.get());
        }
        setP (pid::compIn, 0.0f);
        tickView (16.7);
        check ("U5 COMPRESS off: GAIN knob dimmed", view->stepped[kGainKnob]->getAlpha(), kGreyed, 0.002f);
        setP (pid::compIn, 1.0f);
        tickView (16.7);
        check ("U5 COMPRESS on: GAIN knob clear", view->stepped[kGainKnob]->getAlpha(), 1.0f, 0.0f);
    }

    // ================================================================ U6 lamps
    {
        check ("U6 section lamp: GR 0.2 dB -> off", Lamp::sectionTarget (0.2f), 0.0f, 0.0f);
        check ("U6 section lamp: GR 0.3 dB -> glow 0.25", Lamp::sectionTarget (0.3f), 0.25f, 1.0e-6f);
        check ("U6 section lamp: GR 6 dB -> full", Lamp::sectionTarget (6.0f), 1.0f, 1.0e-6f);
        check ("U6 HEAT -60 dB -> off", Lamp::heatTarget (-60.0f), 0.0f, 0.0f);
        check ("U6 HEAT -20 dB -> full", Lamp::heatTarget (-20.0f), 1.0f, 1.0e-6f);
        // OVER: the output reached 0 dBFS; lit for 1.5 s, then falls
        for (int k = 0; k < 30; ++k)
            tickView (16.7);
        proc->outPeak.store (1.2f);
        proc->blockCount.fetch_add (1);
        const double t0 = simMs + 1.0;
        view->tick (t0);
        simMs = t0;
        for (int k = 0; k < 60; ++k)
        {
            simMs = t0 + 1499.0 * (k + 1) / 60.0;
            view->tick (simMs);
        }
        check ("U6 OVER at 1499 ms: still full", view->overLamp.getBrightness(), 1.0f, 0.0f);
        simMs = t0 + 1501.0;
        view->tick (simMs);
        check1 ("U6 OVER at 1501 ms: falling (" + String (view->overLamp.getBrightness(), 3) + ")", view->overLamp.getBrightness() < 1.0f);
        // a window that is opened later does not show what happened before as happening now
        {
            auto po = makeProc (block, nullptr);
            AudioBuffer<float> buf (2, block);
            MidiBuffer m;
            auto tone = [&] (float amp)
            {
                for (int c = 0; c < 2; ++c)
                    for (int i = 0; i < block; ++i)
                        buf.setSample (c, i, amp * (float) std::sin (0.1 * i));
                fakeMs += 11;
                po->processBlock (buf, m);
            };
            setRaw (*po, pid::output, 12.0f);
            for (int k = 0; k < 20; ++k)
                tone (0.9f);
            check1 ("U6 the output was over 0 dBFS before the window opened (" + String (po->outPeak.load(), 2) + ")", po->outPeak.load() > 1.0f);
            std::unique_ptr<AudioProcessorEditor> eo (po->createEditorAndMakeActive());
            auto& vo = dynamic_cast<KohakuAudioProcessorEditor*> (eo.get())->getView();
            vo.useManualClockForTesting();
            for (int k = 1; k <= 3; ++k)
                vo.tick (1000.0 + 16.7 * k);
            check1 ("U6 ... the window opens with OVER, HEAT and COMPRESS dark and the needles at rest",
                    vo.overLamp.getTarget() == 0.0f && vo.overLamp.getBrightness() == 0.0f && vo.heatLamp.getTarget() == 0.0f
                        && vo.compLamp.getTarget() == 0.0f && vo.getShownGr (0) == 0.0f);
            tone (0.9f);
            vo.tick (1100.0);
            check ("U6 ... the next block over 0 dBFS lights OVER", vo.overLamp.getTarget(), 1.0f, 0.0f);
            po->editorBeingDeleted (eo.get());
        }
        // bypassed: the working lamps go out; the lever lamps follow their switches
        setP (pid::compThresh, 0.0f);
        runAudio (1.0);
        check1 ("U6 compressing: COMPRESS lamp lit (" + String (view->compLamp.getBrightness(), 2) + ")", view->compLamp.getBrightness() > 0.5f);
        setP (pid::bypass, 1.0f);
        runAudio (0.1);
        check ("U6 bypassed: COMPRESS lamp goes out (its target)", view->compLamp.getTarget(), 0.0f, 0.0f);
        check ("U6 bypassed: HEAT lamp goes out (its target)", view->heatLamp.getTarget(), 0.0f, 0.0f);
        runAudio (3.0);
        check ("U6 bypassed: COMPRESS lamp out after its 400 ms fall", view->compLamp.getBrightness(), 0.0f, 0.0f);
        check ("U6 bypassed: HEAT lamp out", view->heatLamp.getBrightness(), 0.0f, 0.0f);
        setP (pid::bypass, 0.0f);
        setP (pid::compThresh, (float) kDefaultThreshold);
        check1 ("U6 SAT lamp = SAT on", view->levers[kSatLever]->isUp());
        float lum[3];
        const float levels[3] = { 0.0f, 0.25f, 1.0f };
        for (int k = 0; k < 3; ++k)
        {
            view->compLamp.setBrightnessForTesting (levels[k]);
            const auto img = snapshot (view->compLamp);
            lum[k] = img.getPixelAt (img.getWidth() / 2, img.getHeight() / 2 + 2).getPerceivedBrightness();
        }
        say ("    lamp lens brightness off / glow / full: " + String (lum[0], 3) + " / " + String (lum[1], 3) + " / " + String (lum[2], 3));
        check1 ("U6 the lamp is drawn brighter in that order", lum[0] < lum[1] && lum[1] < lum[2]);
        runAudio (0.5);
    }

    // ================================================================ U7 meter scales
    {
        const float grDb[] = { 0, 1, 2, 4, 6, 10, 20 };
        const float grWant[] = { -50.00f, -33.09f, -21.09f, -4.18f, 7.81f, 24.72f, 50.00f };
        for (int i = 0; i < 7; ++i)
            check ("U7 GR " + String (grDb[i], 0) + " dB (deg)", needleDeg (grProportion (grDb[i])), grWant[i], 0.05f);
        const float vu[] = { -20, -10, 0, 3 };
        const float vuWant[] = { -42.92f, -27.61f, 20.79f, 50.00f };
        for (int i = 0; i < 4; ++i)
            check ("U7 VU " + String (vu[i], 0) + " (deg)", needleDeg (vuProportion (vu[i])), vuWant[i], 0.05f);
        // a -18 dBFS 1 kHz sine at the output (Bypass: the output is the input) reads 0 VU. (At 96 kHz: at 48 kHz a
        // 1 kHz sine has exactly 48 samples a cycle, and their mean |x| is 0.14 % under the continuous 2 / pi.)
        auto p = std::make_unique<KohakuAudioProcessor>();
        p->setPlayConfigDetails (2, 2, 96000.0, block);
        p->apvts.getParameter (pid::bypass)->setValueNotifyingHost (1.0f);
        p->prepareToPlay (96000.0, block);
        AudioBuffer<float> buf (2, block);
        MidiBuffer m;
        const float amp = std::pow (10.0f, -18.0f / 20.0f);
        float avg = 0.0f;
        for (int k = 0; k < 200; ++k)
        {
            for (int c = 0; c < 2; ++c)
                for (int i = 0; i < block; ++i)
                    buf.setSample (c, i, amp * (float) std::sin (2.0 * MathConstants<double>::pi * 1000.0 * ((double) k * block + i) / 96000.0));
            p->processBlock (buf, m);
            if (k >= 100)
                avg += p->outAvg[0].load() / 100.0f;
        }
        check ("U7 -18 dBFS 1 kHz sine: VU input u (0 VU = 0.70795)", MainView::kVuScale * avg, 0.70795f, 0.001f);
    }
    // ... and the needle on a steady 0 VU tone stays still with small blocks and low notes: the display ticks every
    // 16 ms (up to 2 ms late, like a timer) while the audio comes in blocks of 32 .. 512 samples, so the meter has to
    // read all the audio since its last tick, not the last block only
    {
        Random jitter (5);
        for (int blk : { 32, 64, 128, 512 })
            for (double f : { 50.0, 100.0 })
            {
                auto pv = makeProc (blk, [&] (KohakuAudioProcessor& q) { setRaw (q, pid::bypass, 1.0f); });
                std::unique_ptr<AudioProcessorEditor> ev (pv->createEditorAndMakeActive());
                auto& vv = dynamic_cast<KohakuAudioProcessorEditor*> (ev.get())->getView();
                vv.useManualClockForTesting();
                AudioBuffer<float> b (2, blk);
                MidiBuffer m;
                const double amp = std::pow (10.0, -18.0 / 20.0);
                int64 pos = 0;
                float lo = 10.0f, hi = -10.0f;
                for (int k = 1; k <= 375; ++k)        // 6 s of ticks; the swing is read over the last 4 s
                {
                    const double tickAt = 16.0 * k + 2.0 * jitter.nextDouble();
                    while ((double) (pos + blk) * 1000.0 / sr <= tickAt)
                    {
                        for (int i = 0; i < blk; ++i)
                        {
                            const float s = (float) (amp * std::sin (2.0 * MathConstants<double>::pi * f * (double) (pos + i) / sr));
                            b.setSample (0, i, s);
                            b.setSample (1, i, s);
                        }
                        pv->processBlock (b, m);
                        pos += blk;
                    }
                    vv.tick (1000.0 + tickAt);
                    if (tickAt >= 2000.0)
                    {
                        lo = jmin (lo, vv.vuMeter.getNeedle (0));
                        hi = jmax (hi, vv.vuMeter.getNeedle (0));
                    }
                }
                check ("U7 VU needle on a 0 VU " + String ((int) f) + " Hz tone, blocks of " + String (blk) + ": swing (dB)",
                       20.0f * std::log10 (hi / lo), 0.0f, 0.15f);
                pv->editorBeingDeleted (ev.get());
            }
    }

    // ================================================================ U8 needles
    {
        auto run = [] (bool gr, double tickMs, float& at, float& peak, float atMs)
        {
            NeedleMeter nm (gr);
            nm.setTargets (1.0f, 0.0f, false);
            double t = 0.0;
            at = -1.0f;
            peak = 0.0f;
            while (t < 1000.0)
            {
                nm.tick ((float) (tickMs / 1000.0));
                t += tickMs;
                peak = jmax (peak, nm.getNeedle (0));
                if (at < 0.0f && t >= atMs - 1.0e-6)
                    at = nm.getNeedle (0);
            }
        };
        float vuAt[3], grAt[3];
        int i = 0;
        for (double tk : { 5.0, 50.0 / 3.0, 100.0 / 3.0 })
        {
            float pk;
            const double atMs = tk * std::ceil (300.0 / tk - 1.0e-9);
            run (false, tk, vuAt[i], pk, (float) atMs);
            check1 ("U8 VU step, ticks of " + String (tk, 1) + " ms: at " + String (atMs, 1) + " ms " + String (vuAt[i], 4) + " (0.985 .. 0.995), overshoot "
                        + String (pk, 4) + " (1.005 .. 1.020)", vuAt[i] >= 0.985f && vuAt[i] <= 0.995f + (float) (atMs - 300.0) * 1.0e-3f && pk >= 1.005f && pk <= 1.020f);
            const double grMs = tk * std::ceil (100.0 / tk - 1.0e-9);
            run (true, tk, grAt[i], pk, (float) grMs);
            check1 ("U8 GR step, ticks of " + String (tk, 1) + " ms: at " + String (grMs, 1) + " ms " + String (grAt[i], 4) + " (0.980 .. 0.995), overshoot "
                        + String (pk, 4) + " (<= 1.020)", grAt[i] >= 0.980f && grAt[i] <= 0.995f + (float) (grMs - 100.0) * 2.0e-3f && pk <= 1.020f);
            ++i;
        }
        // the same moment with ticks of 5, 16.7 and 33.3 ms (all reach 300 ms exactly)
        {
            float a, b, c, pk;
            run (false, 5.0, a, pk, 300.0f);
            run (false, 50.0 / 3.0, b, pk, 300.0f);
            run (false, 100.0 / 3.0, c, pk, 300.0f);
            check ("U8 tick size makes no difference (5 / 16.7 / 33.3 ms ticks, at 300 ms)", jmax (std::abs (a - b), std::abs (a - c)), 0.0f, 0.002f);
        }
        // audio stops: rest after 250 ms; Bypass: the GR needle rests; LINK: one needle or two with L / R
        setP (pid::compThresh, 0.0f);
        setP (pid::link, 0.0f);
        runAudio (1.0);
        check1 ("U8 LINK off, stereo: two needles", view->grMeter.hasTwoNeedles());
        check1 ("U8 ... reading (" + String (view->grMeter.getNeedle (0), 3) + " / " + String (view->grMeter.getNeedle (1), 3) + ")",
                view->grMeter.getNeedle (0) > 0.2f);
        // a snapshot with two needles for the PNGs
        setP (pid::link, 1.0f);
        runAudio (0.3);
        check1 ("U8 LINK on: one needle", ! view->grMeter.hasTwoNeedles());
        for (int k = 0; k < 15; ++k)
            tickView (16.7);      // 250 ms with no audio
        for (int k = 0; k < 120; ++k)
            tickView (16.7);
        check ("U8 no audio for 2 s: GR needle at rest", view->grMeter.getNeedle (0), 0.0f, 0.0f);
        check ("U8 ... VU needle at rest", view->vuMeter.getNeedle (0), 0.0f, 0.0f);
        setP (pid::bypass, 1.0f);
        runAudio (1.0);
        check ("U8 bypassed: GR needle at rest", view->grMeter.getNeedle (0), 0.0f, 0.0f);
        check1 ("U8 bypassed: the VU needle still shows the output (" + String (view->vuMeter.getNeedle (0), 3) + ")", view->vuMeter.getNeedle (0) > 0.05f);
        setP (pid::bypass, 0.0f);
        setP (pid::compThresh, (float) kDefaultThreshold);
        runAudio (0.5);
    }

    // ================================================================ U10 the host moves every parameter
    {
        setP (pid::compIn, 0.0f);
        setP (pid::compThresh, 3.0f);
        setP (pid::compRatio, 4.0f);
        setP (pid::compAttack, 0.0f);
        setP (pid::compRecovery, 2.0f);
        setP (pid::compGain, 7.0f);
        setP (pid::limIn, 1.0f);
        setP (pid::limLevel, 5.0f);
        setP (pid::limAttack, 1.0f);
        setP (pid::limRecovery, 5.0f);
        setP (pid::link, 0.0f);
        setP (pid::drive, 7.5f);
        setP (pid::sat, 0.0f);
        setP (pid::mix, 33.3f);
        setP (pid::output, -4.4f);
        setP (pid::bypass, 1.0f);
        tickView (16.7);
        bool ok = view->stepped[kThreshKnob]->getIndex() == 3 && view->stepped[kRatioKnob]->getIndex() == 4 && view->stepped[kCompRecKnob]->getIndex() == 2
               && view->stepped[kGainKnob]->getIndex() == 7 && view->stepped[kLevelKnob]->getIndex() == 5 && view->stepped[kLimRecKnob]->getIndex() == 5;
        check1 ("U10 the six knobs follow", ok);
        ok = view->wellFor (kThreshKnob).getText() == "-36 dBFS" && view->wellFor (kRatioKnob).getText() == "6:1"
          && view->wellFor (kCompRecKnob).getText() == "800 ms" && view->wellFor (kGainKnob).getText() == "+14 dB"
          && view->wellFor (kLevelKnob).getText() == "-15.5 dBFS" && view->wellFor (kLimRecKnob).getText() == "Auto 2"
          && view->continuousWell (kDriveKnob).getText() == "+7.5 dB" && view->continuousWell (kMixKnob).getText() == "33.3 %"
          && view->continuousWell (kOutputKnob).getText() == "-4.4 dB";
        check1 ("U10 the nine wells follow", ok);
        if (! ok)
            for (auto* w : view->wells)
                say ("    well: " + w->getText());
        ok = ! view->levers[kCompInLever]->isUp() && view->levers[kCompAttackLever]->isUp() && view->levers[kLimInLever]->isUp()
          && ! view->levers[kLimAttackLever]->isUp() && ! view->levers[kLinkLever]->isUp() && ! view->levers[kBypassLever]->isUp()
          && ! view->levers[kSatLever]->isUp();
        check1 ("U10 the seven levers follow", ok);
        check ("U10 DRIVE knob follows", (float) view->continuous[kDriveKnob]->getValue(), 7.5f, 0.001f);
        check ("U10 MIX knob follows", (float) view->continuous[kMixKnob]->getValue(), 33.3f, 0.001f);
        check ("U10 OUTPUT knob follows", (float) view->continuous[kOutputKnob]->getValue(), -4.4f, 0.001f);
        // back to the defaults
        for (auto* p : proc->getParameters())
            p->setValueNotifyingHost (p->getDefaultValue());
        tickView (16.7);
    }

    // ================================================================ U11 Undo / Redo
    say ("Undo / Redo:");
    {
        // (Undo leaves alone what setP, the stand-in for host automation, has moved: that is put back by hand)
        auto undoAll = [&]
        {
            while (proc->canUndo())
                proc->undo();
            for (auto* p : proc->getParameters())
                p->setValueNotifyingHost (p->getDefaultValue());
        };
        undoAll();
        fakeMs += 10000;
        auto& mixWell = view->continuousWell (kMixKnob);
        // Each way of changing a setting is one undo step, and Undo works the moment the edit ends (no message loop,
        // no timer tick). Another control (MIX, typed) is moved first: one Undo must take back the later move only.
        auto oneStep = [&] (const String& what, const String& id, const std::function<void()>& move)
        {
            fakeMs += 1000;
            typeInto (mixWell, "70");
            fakeMs += 1000;
            const float before = get (id);
            const int steps = proc->getHistorySizeForTesting();
            move();
            const float after = get (id);
            check1 (what + " changes the value (" + String (before, 2) + " -> " + String (after, 2) + ")", std::abs (after - before) > 1.0e-3f);
            check ("  ... adds one undo step", (float) (proc->getHistorySizeForTesting() - steps), 1.0f, 0.0f);
            check1 ("  ... at once: canUndo", proc->canUndo());
            check1 ("  ... at once: the Undo button is lit", view->undoButton.isEnabled());
            view->undoButton.onClick();
            check ("  Undo button takes back that move", get (id), before, 0.001f);
            check ("  ... and not the move before it (MIX still 70 %)", get (pid::mix), 70.0f, 0.001f);
            check1 ("  ... Redo is lit at once", view->redoButton.isEnabled());
            view->redoButton.onClick();
            check ("  Redo button brings it back", get (id), after, 0.001f);
            proc->undo();
            proc->undo();
            check ("  second Undo: MIX back to 100 %", get (pid::mix), 100.0f, 0.001f);
            fakeMs += 1000;
        };
        auto& th = *view->stepped[kThreshKnob];
        oneStep ("THRESHOLD dragged", pid::compThresh, [&] { dragRaw (th, th.capCentre(), th.capCentre() + Point<float> (0.0f, -40.0f)); });
        oneStep ("RATIO wheel run (3 notches)", pid::compRatio, [&]
        {
            for (int k = 0; k < 3; ++k)
            {
                wheelRaw (*view->stepped[kRatioKnob], 0.5f);
                fakeMs += 100;
            }
        });
        oneStep ("THRESHOLD typed -30", pid::compThresh, [&] { typeInto (view->wellFor (kThreshKnob), "-30"); });
        setP (pid::compGain, 5.0f);       // (automation: not a step of its own)
        oneStep ("GAIN double-clicked to its default from +10", pid::compGain, [&]
        {
            doubleClickRaw (*view->stepped[kGainKnob], view->stepped[kGainKnob]->capCentre());
        });
        oneStep ("LEVEL number clicked", pid::limLevel, [&] { clickRaw (*view->stepped[kLevelKnob], view->stepped[kLevelKnob]->labelCentre (0)); });
        oneStep ("LIMIT IN lever", pid::limIn, [&] { clickRaw (*view->levers[kLimInLever], view->levers[kLimInLever]->leverCentre()); });
        oneStep ("DRIVE dragged", pid::drive, [&] { dragRaw (*view->continuous[kDriveKnob], centreOf (*view->continuous[kDriveKnob]),
                                                             centreOf (*view->continuous[kDriveKnob]) + Point<float> (0.0f, -30.0f)); });
        // B holds another ratio (4:1), set before the step
        view->bButton.onClick();
        setP (pid::compRatio, 3.0f);
        view->aButton.onClick();
        oneStep ("A / B switch to B (4:1 there)", pid::compRatio, [&] { view->bButton.onClick(); });

        // two drags = two steps
        {
            fakeMs += 1000;
            const float v0 = get (pid::compThresh);
            dragRaw (th, th.capCentre(), th.capCentre() + Point<float> (0.0f, -25.0f));
            const float v1 = get (pid::compThresh);
            fakeMs += 1000;
            dragRaw (th, th.capCentre(), th.capCentre() + Point<float> (0.0f, -25.0f));
            check1 ("two drags move THRESHOLD twice (" + String (v0) + " -> " + String (v1) + " -> " + String (get (pid::compThresh)) + ")", get (pid::compThresh) > v1 && v1 > v0);
            view->undoButton.onClick();
            check ("  Undo once: after the first drag", get (pid::compThresh), v1, 0.0f);
            view->undoButton.onClick();
            check ("  Undo twice: before both", get (pid::compThresh), v0, 0.0f);
        }
        // a number of the same knob clicked twice 399 ms apart = one step, 400 ms apart = two
        for (uint32 gap : { 399u, 400u })
        {
            fakeMs += 1000;
            typeInto (mixWell, "70");
            fakeMs += 1000;
            auto& rk = *view->stepped[kRatioKnob];
            const int steps = proc->getHistorySizeForTesting();
            clickRaw (rk, rk.labelCentre (0));
            fakeMs += gap;
            clickRaw (rk, rk.labelCentre (4));
            check ("two clicks on RATIO " + String ((int) gap) + " ms apart: undo steps", (float) (proc->getHistorySizeForTesting() - steps), gap < 400 ? 1.0f : 2.0f, 0.0f);
            undoAll();
        }
        // a run of wheel notches 0.1 s apart = one step; one 0.4 s after the last = a second
        {
            fakeMs += 1000;
            typeInto (mixWell, "70");
            fakeMs += 1000;
            auto& lk = *view->stepped[kLevelKnob];
            setP (pid::limLevel, 5.0f);
            const int steps = proc->getHistorySizeForTesting();
            for (int k = 0; k < 4; ++k)
            {
                wheelRaw (lk, 0.5f);
                fakeMs += 100;
            }
            check ("four wheel notches 0.1 s apart: one undo step", (float) (proc->getHistorySizeForTesting() - steps), 1.0f, 0.0f);
            fakeMs += 300;
            wheelRaw (lk, 0.5f);
            check ("a fifth 0.4 s after the last: a second step", (float) (proc->getHistorySizeForTesting() - steps), 2.0f, 0.0f);
            proc->undo();
            check ("  first Undo: after four notches", get (pid::limLevel), 9.0f, 0.0f);
            proc->undo();
            check ("  second Undo: before them", get (pid::limLevel), 5.0f, 0.0f);
            undoAll();
        }
        // what the host moves belongs to no step: Undo and Redo leave it alone, reach the steps before it, and Redo
        // stays there (a new instance each)
        {
            auto ph = makeProc (block, nullptr);
            GestureCounter threshGestures;
            ph->apvts.getParameter (pid::compThresh)->addListener (&threshGestures);
            HostListener host;
            ph->addListener (&host);
            std::unique_ptr<AudioProcessorEditor> eh (ph->createEditorAndMakeActive());
            auto& vh = dynamic_cast<KohakuAudioProcessorEditor*> (eh.get())->getView();
            vh.useManualClockForTesting();
            auto getH = [&] (const String& id) { auto* prm = ph->apvts.getParameter (id); return prm->convertFrom0to1 (prm->getValue()); };
            fakeMs += 1000;
            typeInto (vh.continuousWell (kMixKnob), "50");
            fakeMs += 1000;
            typeInto (vh.continuousWell (kDriveKnob), "6");
            setRaw (*ph, pid::compThresh, 3.0f);
            vh.undoButton.onClick();
            check ("two moves, then the host sets THRESHOLD; Undo: DRIVE back", getH (pid::drive), 0.0f, 0.001f);
            check ("  ... THRESHOLD stays where the host put it", getH (pid::compThresh), 3.0f, 0.0f);
            setRaw (*ph, pid::compThresh, 4.0f);
            vh.refreshButtons();
            check1 ("  the host goes on: Redo and Undo stay lit", vh.redoButton.isEnabled() && vh.undoButton.isEnabled());
            vh.undoButton.onClick();
            check ("  second Undo reaches the first move (MIX)", getH (pid::mix), 100.0f, 0.001f);
            check1 ("  ... nothing left to undo", ! vh.undoButton.isEnabled());
            setRaw (*ph, pid::compThresh, 5.0f);
            vh.redoButton.onClick();
            setRaw (*ph, pid::compThresh, 6.0f);
            vh.redoButton.onClick();
            check ("  Redo twice, the host moving in between: MIX", getH (pid::mix), 50.0f, 0.001f);
            check ("  ... DRIVE", getH (pid::drive), 6.0f, 0.001f);
            check ("  ... THRESHOLD still the host's", getH (pid::compThresh), 6.0f, 0.0f);
            check ("  no edit of THRESHOLD was sent to the host", (float) threshGestures.begun, 0.0f, 0.0f);
            check ("  and none of this marked the saved state changed apart from its parameters", (float) host.stateChanges, 0.0f, 0.0f);
            // a new move after an Undo: the Redo steps no longer follow
            vh.undoButton.onClick();
            fakeMs += 1000;
            typeInto (vh.continuousWell (kOutputKnob), "2");
            vh.refreshButtons();
            check1 ("  Undo, then a new move: Redo is gone", ! vh.redoButton.isEnabled());
            // the slots are saved with the project but are no parameters: the host is told
            vh.copyButton.onClick();
            check ("Copy to B: the host is told once that the project has changed", (float) host.stateChanges, 1.0f, 0.0f);
            vh.bButton.onClick();
            check ("  a switch to B with the same values: told", (float) host.stateChanges, 2.0f, 0.0f);
            vh.bButton.onClick();
            check ("  B clicked again: nothing changed, not told", (float) host.stateChanges, 2.0f, 0.0f);
            vh.undoButton.onClick();
            check ("  Undo of the switch: back on A (slot)", (float) ph->getActiveSlot(), 0.0f, 0.0f);
            check ("  ... told", (float) host.stateChanges, 3.0f, 0.0f);
            vh.redoButton.onClick();
            check ("  Redo: B again (slot), told", (float) (ph->getActiveSlot() * 10 + host.stateChanges), 14.0f, 0.0f);
            ph->editorBeingDeleted (eh.get());
            ph->removeListener (&host);
            ph->apvts.getParameter (pid::compThresh)->removeListener (&threshGestures);
        }
        // the host moving the very control a step belongs to, after that step was undone: the step is not found again
        {
            auto pa = makeProc (block, nullptr);
            std::unique_ptr<AudioProcessorEditor> ea (pa->createEditorAndMakeActive());
            auto& va = dynamic_cast<KohakuAudioProcessorEditor*> (ea.get())->getView();
            va.useManualClockForTesting();
            auto getA = [&] (const String& id) { auto* prm = pa->apvts.getParameter (id); return prm->convertFrom0to1 (prm->getValue()); };
            fakeMs += 1000;
            typeInto (va.continuousWell (kMixKnob), "50");
            fakeMs += 1000;
            typeInto (va.continuousWell (kOutputKnob), "3");
            setRaw (*pa, pid::output, -4.0f);                  // automation of OUTPUT plays
            va.undoButton.onClick();
            setRaw (*pa, pid::output, -5.0f);
            va.refreshButtons();
            va.undoButton.onClick();
            check ("the host automates OUTPUT, the last control moved: the second Undo reaches MIX", getA (pid::mix), 100.0f, 0.001f);
            check ("  ... OUTPUT stays where the host put it", getA (pid::output), -5.0f, 0.001f);
            setRaw (*pa, pid::output, -6.0f);
            va.refreshButtons();
            check1 ("  ... then there is nothing left to undo, wherever the host goes", ! va.undoButton.isEnabled());
            fakeMs += 1000;
            va.bButton.onClick();
            va.undoButton.onClick();
            setRaw (*pa, pid::drive, 7.0f);
            va.refreshButtons();
            check1 ("a switch to B undone, then the host moves DRIVE: nothing to undo", ! va.undoButton.isEnabled());
            pa->editorBeingDeleted (ea.get());
        }
        // Bypass and host automation are not undo steps
        {
            fakeMs += 1000;
            const int steps = proc->getHistorySizeForTesting();
            clickRaw (*view->levers[kBypassLever], view->levers[kBypassLever]->leverCentre());
            check1 ("the IN lever bypasses", get (pid::bypass) > 0.5f);
            check ("  ... and is not an undo step", (float) (proc->getHistorySizeForTesting() - steps), 0.0f, 0.0f);
            clickRaw (*view->levers[kBypassLever], view->levers[kBypassLever]->leverCentre());
            for (int k = 0; k < 300; ++k)
            {
                setP (pid::compThresh, (float) (k % 7));
                setP (pid::drive, (float) (k % 5));
            }
            check ("600 automation moves: no undo steps", (float) (proc->getHistorySizeForTesting() - steps), 0.0f, 0.0f);
            setP (pid::compThresh, (float) kDefaultThreshold);
            setP (pid::drive, 0.0f);
        }
        // a move of the same control less than 0.4 s after the last is only one step with that one if nothing came
        // in between: after an A / B switch or a Redo it is a step of its own (a new instance each)
        {
            auto p4 = makeProc (block, nullptr);
            std::unique_ptr<AudioProcessorEditor> e4 (p4->createEditorAndMakeActive());
            auto& v4 = dynamic_cast<KohakuAudioProcessorEditor*> (e4.get())->getView();
            v4.useManualClockForTesting();
            auto mix4 = [&] { auto* prm = p4->apvts.getParameter (pid::mix); return prm->convertFrom0to1 (prm->getValue()); };
            fakeMs += 1000;
            wheelRaw (*v4.continuous[kMixKnob], -0.5f);         // A: MIX down a notch
            const float mixA = mix4();
            fakeMs += 150;
            v4.bButton.onClick();                                 // B (a copy of A)
            fakeMs += 150;
            const int steps = p4->getHistorySizeForTesting();
            wheelRaw (*v4.continuous[kMixKnob], -0.5f);         // B: MIX down again, 0.3 s after the first
            check1 ("MIX moved on B 0.3 s after a move on A and the switch to B (" + String (mixA, 1) + " -> " + String (mix4(), 1) + ")",
                    mix4() < mixA - 0.01f && p4->getActiveSlot() == 1);
            check ("  ... a step of its own", (float) (p4->getHistorySizeForTesting() - steps), 1.0f, 0.0f);
            v4.undoButton.onClick();
            check ("  Undo: still on B (slot)", (float) p4->getActiveSlot(), 1.0f, 0.0f);
            check ("  ... MIX as before the move on B", mix4(), mixA, 0.001f);
            v4.undoButton.onClick();
            check ("  second Undo: back to A (the switch)", (float) p4->getActiveSlot(), 0.0f, 0.0f);
            p4->editorBeingDeleted (e4.get());
        }
        {
            auto p5 = makeProc (block, nullptr);
            std::unique_ptr<AudioProcessorEditor> e5 (p5->createEditorAndMakeActive());
            auto& v5 = dynamic_cast<KohakuAudioProcessorEditor*> (e5.get())->getView();
            v5.useManualClockForTesting();
            auto mix5 = [&] { auto* prm = p5->apvts.getParameter (pid::mix); return prm->convertFrom0to1 (prm->getValue()); };
            auto& well5 = v5.continuousWell (kMixKnob);
            fakeMs += 1000;
            typeInto (well5, "40");
            fakeMs += 100;
            v5.undoButton.onClick();
            fakeMs += 100;
            v5.redoButton.onClick();
            check ("MIX typed 40, Undo, Redo: MIX", mix5(), 40.0f, 0.001f);
            fakeMs += 100;
            typeInto (well5, "60");                               // 0.3 s after the first, right after the Redo
            v5.undoButton.onClick();
            check ("  MIX typed 60 right after the Redo, then Undo: MIX back to 40", mix5(), 40.0f, 0.001f);
            p5->editorBeingDeleted (e5.get());
        }
    }

    // ================================================================ U12 A / B (a new instance: B used for the first time)
    {
        auto p3 = makeProc (block, nullptr);
        std::unique_ptr<AudioProcessorEditor> e3 (p3->createEditorAndMakeActive());
        auto& v3 = dynamic_cast<KohakuAudioProcessorEditor*> (e3.get())->getView();
        v3.useManualClockForTesting();
        auto get3 = [&] (const String& id) { auto* prm = p3->apvts.getParameter (id); return prm->convertFrom0to1 (prm->getValue()); };
        auto set3 = [&] (const String& id, float v) { setRaw (*p3, id, v); };
        set3 (pid::compThresh, 4.0f);
        set3 (pid::drive, 3.0f);
        checkText ("U12 slot A: the copy button names B", v3.copyButton.getButtonText(), "Copy to B");
        v3.bButton.onClick();
        check ("U12 B the first time: a copy of A (threshold position)", get3 (pid::compThresh), 4.0f, 0.0f);
        check ("U12 ... (drive)", get3 (pid::drive), 3.0f, 0.001f);
        check1 ("U12 B lit, A not", v3.bButton.getToggleState() && ! v3.aButton.getToggleState());
        checkText ("U12 slot B: the copy button names A", v3.copyButton.getButtonText(), "Copy to A");
        set3 (pid::compThresh, 9.0f);
        v3.aButton.onClick();
        check ("U12 back to A: A's threshold", get3 (pid::compThresh), 4.0f, 0.0f);
        v3.bButton.onClick();
        check ("U12 B kept its own", get3 (pid::compThresh), 9.0f, 0.0f);
        v3.copyButton.onClick();
        v3.aButton.onClick();
        check ("U12 Copy to A, then A: B's threshold", get3 (pid::compThresh), 9.0f, 0.0f);
        set3 (pid::compThresh, 2.0f);
        MemoryBlock mb;
        p3->getStateInformation (mb);
        auto q = makeProc (block, nullptr);
        q->setStateInformation (mb.getData(), (int) mb.getSize());
        auto* qt = q->apvts.getParameter (pid::compThresh);
        check ("U12 the state: slot A as it was", qt->convertFrom0to1 (qt->getValue()), 2.0f, 0.0f);
        q->setActiveSlot (1);
        check ("U12 ... and slot B (its threshold after loading)", qt->convertFrom0to1 (qt->getValue()), 9.0f, 0.0f);
        p3->editorBeingDeleted (e3.get());
    }

    // ================================================================ U16 closed in the middle of a drag
    {
        auto p2 = makeProc (block, nullptr);
        GestureCounter g2;
        for (auto* prm : p2->getParameters())
            prm->addListener (&g2);
        {
            std::unique_ptr<AudioProcessorEditor> e2 (p2->createEditorAndMakeActive());
            auto& v2 = dynamic_cast<KohakuAudioProcessorEditor*> (e2.get())->getView();
            auto& kn = *v2.stepped[kThreshKnob];
            kn.mouseDown (mk (kn, kn.capCentre(), kn.capCentre(), 1, false, left));
            kn.mouseDrag (mk (kn, kn.capCentre() + Point<float> (0.0f, -40.0f), kn.capCentre(), 1, true, left));
            auto& dk = *v2.continuous[kDriveKnob];
            dk.mouseDown (mk (dk, centreOf (dk), centreOf (dk), 1, false, left));
            dk.mouseDrag (mk (dk, centreOf (dk) + Point<float> (0.0f, -30.0f), centreOf (dk), 1, true, left));
            check1 ("U16 two drags under way (" + String (g2.begun) + " gestures begun)", g2.begun == 2 && g2.ended == 0);
            p2->editorBeingDeleted (e2.get());
        }
        check ("U16 the window closed in the middle: every gesture ended", (float) (g2.begun - g2.ended), 0.0f, 0.0f);
        for (auto* prm : p2->getParameters())
            prm->removeListener (&g2);
    }

    // ================================================================ U9 theme and scale; U15 the panel drawn only when needed
    {
        auto& theme = *SharedResourcePointer<ThemeManager>();
        auto menu = view->createSettingsMenu();
        String text;
        for (PopupMenu::MenuItemIterator it (menu); it.next();)
        {
            const auto& item = it.getItem();
            text << (item.isSectionHeader ? "#" : "") << (item.isSeparator ? String() : item.text) << "|";
        }
        checkText ("U9 settings menu", text, "#Theme|Sakura|Dark||#UI Scale|75 %|100 %|125 %|150 %|200 %||#Kohaku " JucePlugin_VersionString "|");
        (void) snapshot (*ed);
        const int draws0 = getFaceplateDrawCount();
        (void) snapshot (*ed);
        for (int k = 0; k < 30; ++k)
            tickView (16.7);
        (void) snapshot (*ed);
        check ("U15 painted again, nothing changed: the panel not drawn again", (float) (getFaceplateDrawCount() - draws0), 0.0f, 0.0f);
        auto plateLevel = [&]
        {
            const auto img = snapshot (*ed);
            float s = 0.0f;
            int n = 0;
            for (int y = 525; y <= 535; ++y)
                for (int x = 90; x <= 110; ++x, ++n)
                    s += img.getPixelAt (x, y).getPerceivedBrightness();
            return s / (float) n;
        };
        const float sakura = plateLevel();
        view->settingsMenuChosen (2);
        check1 ("U9 Dark chosen", currentTheme() == ThemeId::Dark);
        const float dark = plateLevel();
        check1 ("U15 a new theme: the panel drawn once more (" + String (getFaceplateDrawCount() - draws0) + ")", getFaceplateDrawCount() - draws0 == 1);
        check1 ("U9 panel brightness: Sakura " + String (sakura, 3) + " > 0.7, Dark " + String (dark, 3) + " < 0.2", sakura > 0.7f && dark < 0.2f);
        view->settingsMenuChosen (13);    // 150 %
        check ("U9 150 % chosen: window width", (float) ed->getWidth(), 1800.0f, 0.0f);
        (void) snapshot (*ed);
        check1 ("U15 a new scale: the panel drawn once more", getFaceplateDrawCount() - draws0 == 2);
        // saved: another editor opens the same way
        {
            std::unique_ptr<AudioProcessorEditor> e2 (proc->createEditor());
            check1 ("U9 a new window opens Dark at 150 % (" + String (e2->getWidth()) + " x " + String (e2->getHeight()) + ")",
                    currentTheme() == ThemeId::Dark && e2->getWidth() == 1800);
            proc->editorBeingDeleted (e2.get());
        }
        check1 ("U9 the settings went to the test file", testSettings.existsAsFile());
        check1 ("U9 the real settings file untouched", realSettings.existsAsFile() == realExisted
                    && (! realExisted || realSettings.getLastModificationTime() == realTime));
        // another copy of the plug-in (its own memory) saved Sakura at 100 %: one sync picks it up
        {
            PropertiesFile::Options o;
            o.storageFormat = PropertiesFile::storeAsXML;
            PropertiesFile other (testSettings, o);
            other.setValue ("theme", "Sakura");
            other.setValue ("scale", 1.0);
            other.saveIfNeeded();
            testSettings.setLastModificationTime (Time::getCurrentTime() + RelativeTime::seconds (5.0));
            theme.syncWithFile();
            check1 ("U9 a theme saved by another copy: picked up by one sync", currentTheme() == ThemeId::Sakura && std::abs (theme.getScale() - 1.0f) < 1.0e-4f);
            check ("U9 ... and the window follows its scale", (float) ed->getWidth(), 1200.0f, 0.0f);
        }
        // damaged while windows are open (another program writing it, a computer switched off): they stay as they are
        {
            theme.setTheme (ThemeId::Dark);
            theme.setScale (1.25f);
            testSettings.replaceWithText ("<?xml version=\"1.0\"?><PROPERTIES><VALUE name=\"theme\" val=\"Sa");
            testSettings.setLastModificationTime (Time::getCurrentTime() + RelativeTime::seconds (10.0));
            theme.syncWithFile();
            check1 ("U9 the settings file damaged under an open window: theme and scale stay",
                    currentTheme() == ThemeId::Dark && std::abs (theme.getScale() - 1.25f) < 1.0e-4f && ed->getWidth() == 1500);
            theme.setScale (1.0f);
            check1 ("U9 ... and the next choice writes the whole file again", ThemeManager::loadSaved() == ThemeId::Dark && ThemeManager::loadSavedScale() == 1.0f
                                                                                  && testSettings.loadFileAsString().contains ("theme"));
            theme.setTheme (ThemeId::Sakura);
        }
        // a damaged settings file: Sakura
        {
            const File damaged = testRoot.getChildFile ("Damaged.settings");
            damaged.replaceWithText ("<?xml version=\"1.0\"?><PROPERTIES><VALUE name=\"theme\" val=\"Purple");
            ThemeManager::setSettingsFileForTesting (damaged);
            check1 ("U9 a damaged settings file: Sakura", ThemeManager::loadSaved() == ThemeId::Sakura);
            ThemeManager::setSettingsFileForTesting (testSettings);
        }
    }

    //==========================================================================================================
    // The two views. show() switches like the other half of the switch does; everything starts from the defaults
    auto& themes = *SharedResourcePointer<ThemeManager>();
    auto allDefault = [&]
    {
        for (auto* p : proc->getParameters())
            p->setValueNotifyingHost (p->getDefaultValue());
    };
    auto show = [&] (ViewId v)
    {
        (v == ViewId::Full ? view->fullButton : view->simpleButton).onClick();
        tickView (16.7);
    };
    auto savedValue = [&] (const char* key)
    {
        PropertiesFile::Options o;
        o.storageFormat = PropertiesFile::storeAsXML;
        return PropertiesFile (testSettings, o).getValue (key);
    };

    // ================================================================ U20 the view switch
    {
        themes.setTheme (ThemeId::Sakura);
        themes.setScale (1.0f);
        allDefault();
        setP (pid::compThresh, 7.0f);
        show (ViewId::Full);
        HostListener host;
        proc->addListener (&host);
        MemoryBlock before, after;
        proc->getStateInformation (before);
        const int begun = gestures.begun;
        const bool undo = proc->canUndo(), redo = proc->canRedo();
        view->simpleButton.onClick();
        check1 ("U20 a click on Simple: the Simple view at once", view->getShownView() == ViewId::Simple && view->simpleButton.getToggleState()
                                                                       && ! view->fullButton.getToggleState());
        const auto simpleAt = view->simpleButton.getBounds(), fullAt = view->fullButton.getBounds(), gearAt = view->gearButton.getBounds();
        view->fullButton.onClick();
        check1 ("U20 a click on Full: the full panel at once", view->getShownView() == ViewId::Full && view->fullButton.getToggleState()
                                                                    && ! view->simpleButton.getToggleState());
        check1 ("U20 the switch and the gear are at the same place in both views", view->simpleButton.getBounds() == simpleAt
                                                                                       && view->fullButton.getBounds() == fullAt && view->gearButton.getBounds() == gearAt);
        for (int i = 0; i < 25; ++i)
            (i % 2 == 0 ? view->simpleButton : view->fullButton).onClick();
        check1 ("U20 25 quick clicks: the last one counts", view->getShownView() == ViewId::Simple);
        tickView (16.7);
        proc->getStateInformation (after);
        check1 ("U20 switching moved no parameter, left nothing to undo and the session as it was",
                before == after && gestures.begun == begun && host.stateChanges == 0 && proc->canUndo() == undo && proc->canRedo() == redo);
        proc->removeListener (&host);
        int sizeBad = 0;
        for (float s : kScales)
        {
            themes.setScale (s);
            for (auto v : { ViewId::Full, ViewId::Simple })
            {
                show (v);
                if (ed->getWidth() != roundToInt (1200.0f * s) || ed->getHeight() != roundToInt (600.0f * s))
                    ++sizeBad;
            }
        }
        themes.setScale (1.0f);
        check ("U20 the window keeps its size in both views, at every UI scale (sizes that changed)", (float) sizeBad, 0.0f, 0.0f);

        // saved next to the theme and the scale
        show (ViewId::Full);
        checkText ("U20 the choice is saved", savedValue ("view"), "Full");
        themes.setTheme (ThemeId::Dark);
        check1 ("U20 ... next to the theme and the scale, each without touching the others", savedValue ("view") == "Full" && savedValue ("theme") == "Dark"
                                                                                                 && savedValue ("scale").getFloatValue() == 1.0f);
        {
            std::unique_ptr<AudioProcessorEditor> e2 (proc->createEditor());
            check1 ("U20 a new window opens in the saved view", dynamic_cast<KohakuAudioProcessorEditor*> (e2.get())->getView().getShownView() == ViewId::Full);
            proc->editorBeingDeleted (e2.get());
        }
        themes.setTheme (ThemeId::Sakura);

        // a second plug-in in the same session, its window open too; and switching while audio runs changes no sample
        {
            auto p2 = makeProc (block, nullptr), p3 = makeProc (block, nullptr);
            std::unique_ptr<AudioProcessorEditor> e2 (p2->createEditorAndMakeActive());
            auto& v2 = dynamic_cast<KohakuAudioProcessorEditor*> (e2.get())->getView();
            v2.useManualClockForTesting();
            view->simpleButton.onClick();
            check1 ("U20 another open window follows at once", v2.getShownView() == ViewId::Simple);
            v2.fullButton.onClick();
            check1 ("U20 ... and the other way round", view->getShownView() == ViewId::Full);
            AudioBuffer<float> x (2, block), y (2, block);
            MidiBuffer m;
            bool same = true;
            for (int b = 0; b < 180; ++b)
            {
                for (int c = 0; c < 2; ++c)
                {
                    x.copyFrom (c, 0, signal, c, b * block, block);
                    y.copyFrom (c, 0, signal, c, b * block, block);
                }
                if (b % 4 == 0)
                    (b % 8 == 0 ? v2.simpleButton : v2.fullButton).onClick();
                p2->processBlock (x, m);
                p3->processBlock (y, m);
                for (int c = 0; c < 2; ++c)
                    same = same && std::memcmp (x.getReadPointer (c), y.getReadPointer (c), sizeof (float) * (size_t) block) == 0;
            }
            check1 ("U20 switching 45 times while audio runs: every sample the same as without a window", same);
            p2->editorBeingDeleted (e2.get());
        }
        // closed right after a switch
        for (int i = 0; i < 6; ++i)
        {
            auto p2 = makeProc (block, nullptr);
            std::unique_ptr<AudioProcessorEditor> e2 (p2->createEditorAndMakeActive());
            auto& v2 = dynamic_cast<KohakuAudioProcessorEditor*> (e2.get())->getView();
            (i % 2 == 0 ? v2.simpleButton : v2.fullButton).onClick();
            p2->editorBeingDeleted (e2.get());
        }
        check1 ("U20 windows closed right after a switch: the one still open shows the last choice", view->getShownView() == ViewId::Full);
        view->settingsMenuChosen (2);
        check1 ("U20 the settings menu works after a switch", currentTheme() == ThemeId::Dark);

        // a value being typed
        auto& level = view->wellFor (kLevelKnob);
        const float levelWas = get (pid::limLevel);
        level.showEditor();
        level.getCurrentTextEditor()->setText ("-1", false);
        view->simpleButton.onClick();
        check1 ("U20 half a value typed where Simple shows no well: dropped, like Esc", ! level.isBeingEdited() && get (pid::limLevel) == levelWas);
        auto& thresh = view->wellFor (kThreshKnob);
        thresh.showEditor();
        thresh.getCurrentTextEditor()->setText ("-30", false);
        view->fullButton.onClick();
        tickView (16.7);
        view->simpleButton.onClick();
        tickView (16.7);
        check1 ("U20 a value typed into a well of both views: still open after two switches, with its text",
                thresh.isBeingEdited() && thresh.getCurrentTextEditor()->getText() == "-30"
                    && std::abs (thresh.getCurrentTextEditor()->getFont().getHeight() - lettering (ViewId::Simple).value) < 0.01f);
        thresh.hideEditor (false);
        check ("U20 ... and Enter takes it (position of -30 dBFS)", get (pid::compThresh), 6.0f, 0.0f);

        // a knob in the hand while another window switches
        auto& kn = *view->stepped[kThreshKnob];
        const auto from = kn.capCentre(), to = from + Point<float> (0.0f, -30.0f);
        kn.mouseDown (mk (kn, from, from, 1, false, left));
        kn.mouseDrag (mk (kn, to, from, 1, true, left));
        const int held = kn.getIndex();
        themes.setView (ViewId::Full);
        tickView (16.7);
        kn.mouseDrag (mk (kn, to, from, 1, true, left));
        check1 ("U20 switched elsewhere while a knob is held here: this window waits, the knob does not jump",
                view->getShownView() == ViewId::Simple && kn.getIndex() == held && held > 6);
        kn.mouseUp (mk (kn, to, from, 1, true, left));
        tickView (16.7);
        check1 ("U20 ... and follows when it is let go", view->getShownView() == ViewId::Full && kn.getIndex() == held);
        auto& dk = *view->continuous[kDriveKnob];
        dk.mouseDown (mk (dk, centreOf (dk), centreOf (dk), 1, false, left));
        themes.setView (ViewId::Simple);
        tickView (16.7);
        const bool waited = view->getShownView() == ViewId::Full;
        dk.mouseUp (mk (dk, centreOf (dk), centreOf (dk), 1, false, left));
        tickView (16.7);
        check1 ("U20 ... the same with DRIVE", waited && view->getShownView() == ViewId::Simple);

        // the file: another copy of the plug-in, a damaged file, one that cannot be written, none at all
        int64 later = 20;
        auto touch = [&] { testSettings.setLastModificationTime (Time::getCurrentTime() + RelativeTime::seconds ((double) (later += 5))); };
        {
            PropertiesFile::Options o;
            o.storageFormat = PropertiesFile::storeAsXML;
            PropertiesFile other (testSettings, o);
            other.setValue ("view", "Full");
            other.saveIfNeeded();
        }
        touch();
        themes.syncWithFile();
        check1 ("U20 a view saved by another copy of the plug-in: picked up by one sync", view->getShownView() == ViewId::Full);
        themes.setScale (1.25f);
        testSettings.replaceWithText ("<?xml version=\"1.0\"?><PROPERTIES><VALUE name=\"view\" val=\"Sim");
        touch();
        themes.syncWithFile();
        check1 ("U20 the settings file damaged under an open window: view, theme and scale stay",
                view->getShownView() == ViewId::Full && currentTheme() == ThemeId::Dark && std::abs (themes.getScale() - 1.25f) < 1.0e-4f);
        check1 ("U20 a damaged file, read at the start: Simple", ThemeManager::loadSavedView() == ViewId::Simple);
        view->simpleButton.onClick();
        check1 ("U20 the next choice writes a whole file again, as the windows show it", savedValue ("view") == "Simple" && savedValue ("theme") == "Dark"
                                                                                              && std::abs (savedValue ("scale").getFloatValue() - 1.25f) < 1.0e-4f);
        // a file that could not be read for a moment (locked: neither its time nor its size changes): read again later
        {
            const String whole = "<?xml version=\"1.0\"?><PROPERTIES><VALUE name=\"theme\" val=\"Dark\"/><VALUE name=\"scale\" val=\"1.5\"/><VALUE name=\"view\" val=\"Full\"/></PROPERTIES>";
            const String half = whole.substring (0, whole.length() - 20).paddedRight (' ', whole.length());
            auto writeAt = [&] (const String& text, Time t)
            {
                testSettings.replaceWithText (text);
                testSettings.setLastModificationTime (t);
            };
            const auto t1 = Time::getCurrentTime() + RelativeTime::seconds ((double) (later += 5)), t2 = Time::getCurrentTime() + RelativeTime::seconds ((double) (later += 5));
            writeAt (half, t1);
            themes.syncWithFile();
            const bool stayed = view->getShownView() == ViewId::Simple && std::abs (themes.getScale() - 1.25f) < 1.0e-4f;
            writeAt (whole, t1);
            themes.syncWithFile();
            check1 ("U20 a file that cannot be read for a moment: nothing changes, then it is followed", stayed && view->getShownView() == ViewId::Full && themes.getScale() == 1.5f);
            writeAt (half, t2);
            {
                ThemeManager first;         // what the first window of a session makes
                const bool defaults = currentTheme() == ThemeId::Sakura && first.getScale() == 1.0f && first.getView() == ViewId::Simple;
                writeAt (whole, t2);
                first.syncWithFile();
                check1 ("U20 ... also when that is the moment the first window opens", defaults && currentTheme() == ThemeId::Dark && first.getScale() == 1.5f && first.getView() == ViewId::Full);
            }
            themes.setScale (1.25f);
            view->simpleButton.onClick();
        }
        testSettings.setReadOnly (true);
        view->fullButton.onClick();
        tickView (16.7);
        themes.syncWithFile();
        check1 ("U20 a settings file that cannot be written: the view changes all the same, the file does not",
                view->getShownView() == ViewId::Full && savedValue ("view") == "Simple");
        testSettings.setReadOnly (false);
        testSettings.deleteFile();
        themes.syncWithFile();
        check1 ("U20 the file gone: the windows stay as they are", view->getShownView() == ViewId::Full && currentTheme() == ThemeId::Dark);
        check1 ("U20 no file, read at the start: Simple", ThemeManager::loadSavedView() == ViewId::Simple);
        testSettings.replaceWithText ("<?xml version=\"1.0\"?><PROPERTIES><VALUE name=\"theme\" val=\"Dark\"/><VALUE name=\"view\" val=\"Wide\"/></PROPERTIES>");
        check1 ("U20 a view this version does not know: Simple, the theme beside it is read", ThemeManager::loadSavedView() == ViewId::Simple
                                                                                                  && ThemeManager::loadSaved() == ThemeId::Dark);
        // an update: the file as 1.0.2 leaves it, theme and UI scale and nothing else
        {
            testSettings.deleteFile();
            {
                PropertiesFile::Options o;
                o.storageFormat = PropertiesFile::storeAsXML;
                PropertiesFile old (testSettings, o);
                old.setValue ("theme", "Dark");
                old.setValue ("scale", 1.5);
                old.saveIfNeeded();
            }
            ThemeManager first;
            check1 ("U20 the settings file of 1.0.2: its theme and UI scale, in the Simple view",
                    testSettings.existsAsFile() && currentTheme() == ThemeId::Dark && first.getScale() == 1.5f && first.getView() == ViewId::Simple);
            first.setView (ViewId::Full);
            ThemeManager next;
            check1 ("U20 ... after one click on Full: Full, with the same theme and UI scale", savedValue ("view") == "Full" && currentTheme() == ThemeId::Dark
                                                                                                  && next.getScale() == 1.5f && next.getView() == ViewId::Full);
        }
        themes.setTheme (ThemeId::Sakura);
        themes.setScale (1.0f);
    }

    // ================================================================ U21 every control of the Simple view, at the place where it is seen
    {
        show (ViewId::Simple);
        allDefault();
        tickView (16.7);
        auto seenAt = [&] (Component& c, Point<float> local) { return view->getLocalPoint (&c, local); };
        // the press lands on whatever is there in the window
        auto dragSeen = [&] (Point<float> a, Point<float> by) -> Component*
        {
            auto* c = view->getComponentAt (a);
            if (c != nullptr)
                dragRaw (*c, c->getLocalPoint (view, a), c->getLocalPoint (view, a + by));
            return c;
        };
        for (int k : { (int) kThreshKnob, (int) kRatioKnob, (int) kGainKnob })
        {
            auto& knob = *view->stepped[k];
            const auto& s = steppedSpec (k);
            int missed = 0;
            for (int j = 0; j < s.labels.size(); ++j)
            {
                const auto p = seenAt (knob, knob.labelCentre (j));
                auto* c = view->getComponentAt (p);
                if (c == &knob)
                    clickRaw (*c, c->getLocalPoint (view, p));
                if (c != &knob || knob.getIndex() != s.labelAt[(size_t) j])
                    ++missed;
            }
            for (int i = 0; i < s.n; ++i)
            {
                const auto p = seenAt (knob, knob.dotCentre (i));
                auto* c = view->getComponentAt (p);
                if (c == &knob)
                    clickRaw (*c, c->getLocalPoint (view, p));
                if (c != &knob || knob.getIndex() != i)
                    ++missed;
            }
            check1 ("U21 " + s.caption + ": a click on each number and dot sets it (" + String (s.labels.size() + s.n) + ", " + String (missed) + " missed)", missed == 0);
            setP (s.paramID, (float) s.defaultIndex);
            const auto cap = seenAt (knob, knob.capCentre());
            const auto by = Point<float> (0.0f, s.defaultIndex < s.n - 1 ? -70.0f : 70.0f);
            auto* c = dragSeen (cap, by);
            const int dragged = knob.getIndex();
            wheelRaw (knob, 0.234375f);
            const int wheeled = knob.getIndex();
            doubleClickRaw (knob, knob.capCentre());
            check1 ("U21 " + s.caption + ": drag " + String (s.defaultIndex) + " -> " + String (dragged) + ", a wheel notch -> " + String (wheeled) + ", double-click -> " + String (knob.getIndex()),
                    c == &knob && dragged > s.defaultIndex && wheeled == jmin (s.n - 1, dragged + 1) && knob.getIndex() == s.defaultIndex);
            typeInto (*view->wells[k], k == kThreshKnob ? "-36" : k == kRatioKnob ? "4" : "10");
            const int typed = knob.getIndex();
            setP (s.paramID, 1.0f);
            tickView (16.7);
            check1 ("U21 " + s.caption + ": typed -> position " + String (typed) + "; automation shows '" + view->wells[k]->getText() + "'",
                    typed == (k == kThreshKnob ? 3 : k == kRatioKnob ? 3 : 5) && knob.getIndex() == 1 && view->wells[k]->getText() == knob.getParameter()->getCurrentValueAsText());
            setP (s.paramID, (float) s.defaultIndex);
        }
        for (int k = 0; k < kNumContKnobs; ++k)
        {
            auto& knob = *view->continuous[k];
            const auto& s = continuousSpec (k);
            const float def = get (s.paramID), up = k == kMixKnob ? -1.0f : 1.0f;       // (MIX starts at its end)
            auto* c = dragSeen (seenAt (knob, centreOf (knob)), { 0.0f, -40.0f * up });
            const float dragged = get (s.paramID);
            wheelRaw (knob, 0.234375f * up);
            const float wheeled = get (s.paramID);
            doubleClickRaw (knob, centreOf (knob));
            check1 ("U21 " + s.caption + ": drag " + String (def, 1) + " -> " + String (dragged, 1) + ", wheel -> " + String (wheeled, 1) + ", double-click -> " + String (get (s.paramID), 1),
                    c == &knob && (dragged - def) * up > 1.0f && (wheeled - dragged) * up > 0.0f && std::abs (get (s.paramID) - def) < 1.0e-3f);
            auto& well = view->continuousWell (k);
            typeInto (well, "7.5");
            const float typed = get (s.paramID);
            setP (s.paramID, 3.0f);
            tickView (16.7);
            check1 ("U21 " + s.caption + ": typed -> " + String (typed, 1) + "; automation shows '" + well.getText() + "'",
                    std::abs (typed - 7.5f) < 0.06f && well.getText() == knob.getParameter()->getCurrentValueAsText()
                        && std::abs (deg (knob.getPointerAngle()) - 360.0f - deg (continuousAngle (k, get (s.paramID)))) < 0.2f);
            setP (s.paramID, def);
        }
        auto& in = *view->levers[kBypassLever];
        const auto leverAt = seenAt (in, in.leverCentre());
        auto* c = view->getComponentAt (leverAt);
        if (c != nullptr)
            clickRaw (*c, c->getLocalPoint (view, leverAt));
        check1 ("U21 IN: a click bypasses, its lamp goes out", c == &in && get (pid::bypass) == 1.0f && ! in.isLampLit());
        tickView (16.7);
        checkText ("U21 IN off: the words under it say so", view->words[kInWords]->getText(), ko (u8"지금 꺼짐 — 원음 그대로"));
        clickRaw (in, in.leverCentre());
        tickView (16.7);
        check1 ("U21 IN: a second click, back in the circuit", get (pid::bypass) == 0.0f && in.isLampLit() && view->words[kInWords]->getText() == ko (u8"끄면 원음 그대로"));
        setP (pid::output, 12.0f);
        runAudio (1.0);
        check1 ("U21 OVER lights when the output reaches 0 dBFS", view->overLamp.getBrightness() > 0.95f && view->overLamp.isVisible());
        checkText ("U21 ... and the words under it say what to do", view->words[kOverWords]->getText(), ko (u8"0 dBFS에 닿음 — OUTPUT 내리기"));
        check1 ("U21 both meters move", view->grMeter.getAngleDeg (0) > -45.0f && view->vuMeter.getAngleDeg (0) > 0.0f);
        allDefault();
        for (int i = 0; i < 40; ++i)
            tickView (50.0);
        checkText ("U21 ... until 1.5 s after the last peak", view->words[kOverWords]->getText(), ko (u8"0 dBFS에 닿으면 켜짐"));
        const float knobScale = placeStepped (kThreshKnob, ViewId::Simple).mat00, meterScale = placeMeter (true, ViewId::Simple).mat00;
        check1 ("U21 enlarged: knobs " + String (knobScale, 2) + " x, meters " + String (meterScale, 2) + " x", knobScale >= 1.15f && knobScale <= 1.5f && meterScale >= 1.5f);
        // what is not in Simple cannot be reached there
        int hiddenShown = 0;
        for (int k : { (int) kCompRecKnob, (int) kLevelKnob, (int) kLimRecKnob })
            hiddenShown += (view->stepped[k]->isVisible() ? 1 : 0) + (view->wells[k]->isVisible() ? 1 : 0);
        for (int k = 0; k < kNumLevers; ++k)
            hiddenShown += k != kBypassLever && view->levers[k]->isVisible() ? 1 : 0;
        for (auto* h : std::initializer_list<Component*> { &view->compLamp, &view->limLamp, &view->heatLamp, &view->aButton, &view->bButton, &view->copyButton })
            hiddenShown += h->isVisible() ? 1 : 0;
        check ("U21 parts of the full panel left visible in Simple", (float) hiddenShown, 0.0f, 0.0f);
        show (ViewId::Full);
        int fullHidden = 0;
        for (auto* h : view->getChildren())
            if (! h->isVisible() && dynamic_cast<Words*> (h) == nullptr)
                ++fullHidden;
        check ("U21 back in Full: parts still hidden", (float) fullHidden, 0.0f, 0.0f);
    }

    // ================================================================ U22 "Full (n)": what works without being seen
    {
        show (ViewId::Simple);
        allDefault();
        auto count = [&]
        {
            tickView (16.7);
            return view->fullButton.getButtonText();
        };
        auto listed = [&] { return view->hintFor (&view->fullButton); };
        checkText ("U22 at the defaults: no number", count(), "Full");
        check1 ("U22 ... and the hint says what Full is", listed().startsWith (ko (u8"Full — ")));
        // what Simple shows itself is never counted
        for (auto& id : { pid::compThresh, pid::compRatio, pid::compGain, pid::drive, pid::output })
            setP (id, 2.0f);
        setP (pid::mix, 60.0f);
        checkText ("U22 the six knobs of Simple changed: still no number", count(), "Full");
        allDefault();
        struct S { String id; float v; String text; };
        for (const S& s : { S { pid::compIn, 0.0f, ko (u8"COMPRESS 끔") }, S { pid::compAttack, 0.0f, "ATTACK Fast" }, S { pid::compRecovery, 3.0f, "RECOVERY 1500 ms" },
                            S { pid::limIn, 1.0f, ko (u8"LIMIT 켬") }, S { pid::link, 0.0f, ko (u8"LINK 끔") }, S { pid::sat, 0.0f, ko (u8"SAT 끔") } })
        {
            setP (s.id, s.v);
            const auto shown = count();
            check1 ("U22 " + s.text + ": '" + shown + "', '" + listed() + "'", shown == "Full (1)" && listed() == ko (u8"Full에서 바꾼 설정 1개: ") + s.text);
            allDefault();
            check1 ("U22 ... back at its default: the number is gone", count() == "Full");
        }
        // set, but without an effect now: not counted
        for (auto& id : { pid::limLevel, pid::limAttack, pid::limRecovery })
            setP (id, 1.0f);
        checkText ("U22 LEVEL, ATTACK, RECOVERY of a limiter that is off: no number", count(), "Full");
        setP (pid::limIn, 1.0f);
        checkText ("U22 ... and counted when it is on", count(), "Full (4)");
        checkText ("U22 ... the list", listed(), ko (u8"Full에서 바꾼 설정 4개: LIMIT 켬, LEVEL -17.5 dBFS, LIMIT ATTACK Slow, LIMIT RECOVERY 100 ms"));
        setP (pid::compAttack, 0.0f);
        setP (pid::compRecovery, 3.0f);
        setP (pid::link, 0.0f);
        setP (pid::sat, 0.0f);
        checkText ("U22 everything at once", count(), "Full (8)");
        setP (pid::compIn, 0.0f);
        checkText ("U22 COMPRESS off: its ATTACK and RECOVERY do nothing, COMPRESS itself counts", count(), "Full (7)");
        setP (pid::mix, 0.0f);
        checkText ("U22 MIX at 0 %: only SAT is still heard", count(), "Full (1)");
        setP (pid::bypass, 1.0f);
        checkText ("U22 bypassed: nothing of it is heard", count(), "Full");
        setP (pid::bypass, 0.0f);
        setP (pid::mix, 100.0f);
        setP (pid::compIn, 1.0f);
        checkText ("U22 and back", count(), "Full (8)");
        show (ViewId::Full);
        checkText ("U22 in Full itself: no number", view->fullButton.getButtonText(), "Full");
        show (ViewId::Simple);
        // the longest list is read whole; in a wider font it takes the version's place, and in one too wide even for that
        // it ends with how many more there are (which of these it is depends on the system's font: measured here)
        const auto whole = ko (u8"Full에서 바꾼 설정 8개: ATTACK Fast, RECOVERY 1500 ms, LIMIT 켬, LEVEL -17.5 dBFS, LIMIT ATTACK Slow, "
                               u8"LIMIT RECOVERY 100 ms, LINK 끔, SAT 끔");
        const float bar = (float) (view->versionLabel.getRight() - view->hintLabel.getX());
        for (float stretch : { 1.0f, 1.12f, 1.4f })
        {
            setFontStretchForTesting (stretch);
            view->hintLabel.setFont (uiFont (kHintFont));
            setP (pid::sat, 1.0f);
            (void) count();
            setP (pid::sat, 0.0f);          // (a change: the list is written anew)
            (void) count();
            const auto list = listed();
            view->showHint ({});
            view->showHint (list);
            const float need = textWidth (uiFont (kHintFont), list), room = (float) view->hintLabel.getWidth();
            const int named = StringArray::fromTokens (list.fromFirstOccurrenceOf (": ", false, false), ",", {}).size();
            const int more = list.contains (ko (u8" 외 ")) ? list.fromLastOccurrenceOf (ko (u8" 외 "), false, false).getIntValue() : 0;
            check1 ("U22 all eight" + String (stretch > 1.0f ? ", font " + String (roundToInt ((stretch - 1.0f) * 100.0f)) + " % wider" : String()) + ": " + String (named) + " named, "
                        + String (more) + " more; " + String (roundToInt (need)) + " of " + String (roundToInt (room)) + " px, the version "
                        + (view->versionLabel.isVisible() ? "beside it" : "gives way"),
                    need <= room && named + more == 8
                        && (textWidth (uiFont (kHintFont), whole) <= bar - 4.0f ? list == whole : more > 0)
                        && (! view->versionLabel.isVisible() || view->hintLabel.getRight() < view->versionLabel.getX()));
        }
        setFontStretchForTesting (1.0f);
        view->hintLabel.setFont (uiFont (kHintFont));
        tickView (16.7);
        check1 ("U22 ... and the version is back with the next hint", view->versionLabel.isVisible());
        allDefault();
        // a mono track has nothing to link
        {
            auto p2 = makeProc (block, nullptr);
            AudioProcessor::BusesLayout mono;
            mono.inputBuses.add (AudioChannelSet::mono());
            mono.outputBuses.add (AudioChannelSet::mono());
            p2->setPlayConfigDetails (1, 1, sr, block);
            const bool set = p2->setBusesLayout (mono);
            p2->prepareToPlay (sr, block);
            std::unique_ptr<AudioProcessorEditor> e2 (p2->createEditorAndMakeActive());
            auto& v2 = dynamic_cast<KohakuAudioProcessorEditor*> (e2.get())->getView();
            v2.useManualClockForTesting();
            setRaw (*p2, pid::link, 0.0f);
            v2.tick (100.0);
            check1 ("U22 LINK off on a mono track: not counted ('" + v2.fullButton.getButtonText() + "')", set && p2->isMonoLayout() && v2.fullButton.getButtonText() == "Full");
            p2->editorBeingDeleted (e2.get());
        }
    }

    // ================================================================ U23 what is greyed in Simple does nothing just then, and the words say why
    {
        show (ViewId::Simple);
        allDefault();
        tickView (16.7);
        auto greyed = [&] (Component& c) { return c.getAlpha() < 0.99f; };
        auto both = [&] (int stepKnob) { return greyed (*view->stepped[stepKnob]) && greyed (*view->wells[stepKnob]); };
        auto bothC = [&] (int contKnob) { return greyed (*view->continuous[contKnob]) && greyed (view->continuousWell (contKnob)); };
        auto none = [&]
        {
            int n = 0;
            for (auto* c : view->getChildren())
                n += c->isVisible() && greyed (*c) ? 1 : 0;
            return n == 0;
        };
        check1 ("U23 at the defaults nothing is greyed", none());
        setP (pid::compIn, 0.0f);
        tickView (16.7);
        check1 ("U23 COMPRESS off: THRESHOLD, RATIO, GAIN greyed; with LIMIT off too also MIX; DRIVE and OUTPUT not",
                both (kThreshKnob) && both (kRatioKnob) && both (kGainKnob) && bothC (kMixKnob) && ! bothC (kDriveKnob) && ! bothC (kOutputKnob));
        check1 ("U23 ... one line says so in place of the three", view->words[kCompOffWords]->isVisible() && ! view->words[kThreshWords]->isVisible()
                                                                      && ! view->words[kRatioWords]->isVisible() && ! view->words[kGainWords]->isVisible());
        for (auto* c : std::initializer_list<Component*> { view->stepped[kThreshKnob], view->wells[kThreshKnob], view->words[kCompOffWords], view->continuous[kMixKnob] })
            check1 ("U23 ... and the hint: '" + view->hintFor (c) + "'", view->hintFor (c).contains (ko (u8"꺼져 있어")));
        setP (pid::limIn, 1.0f);
        tickView (16.7);
        check1 ("U23 LIMIT on: MIX has something to mix again", ! bothC (kMixKnob) && both (kThreshKnob));
        allDefault();
        setP (pid::sat, 0.0f);
        tickView (16.7);
        check1 ("U23 SAT off: DRIVE greyed ('" + view->words[kDriveWords]->getText() + "')", bothC (kDriveKnob) && ! both (kThreshKnob) && ! bothC (kMixKnob));
        setP (pid::bypass, 1.0f);
        tickView (16.7);
        check1 ("U23 bypassed: every knob greyed, IN not", both (kThreshKnob) && both (kRatioKnob) && both (kGainKnob) && bothC (kDriveKnob) && bothC (kMixKnob)
                                                               && bothC (kOutputKnob) && ! greyed (*view->levers[kBypassLever]));
        allDefault();
        tickView (16.7);
        check1 ("U23 back at the defaults: nothing greyed", none());
        // the same audio through both settings: not a bit apart
        auto rendered = [&] (std::function<void (KohakuAudioProcessor&)> setup)
        {
            auto p2 = makeProc (block, setup);
            AudioBuffer<float> out (2, 100 * block), x (2, block);
            MidiBuffer m;
            for (int b = 0; b < 100; ++b)
            {
                for (int c = 0; c < 2; ++c)
                    x.copyFrom (c, 0, signal, c, b * block, block);
                p2->processBlock (x, m);
                for (int c = 0; c < 2; ++c)
                    out.copyFrom (c, b * block, x, c, 0, block);
            }
            return out;
        };
        auto differ = [&] (std::function<void (KohakuAudioProcessor&)> a, std::function<void (KohakuAudioProcessor&)> b)
        {
            const auto x = rendered (a), y = rendered (b);
            float d = 0.0f;
            for (int c = 0; c < 2; ++c)
                for (int i = 0; i < x.getNumSamples(); ++i)
                    d = jmax (d, std::abs (x.getSample (c, i) - y.getSample (c, i)));
            return d;
        };
        auto with = [&] (String off, String off2, String id, float v)
        {
            return [=] (KohakuAudioProcessor& p)
            {
                setRaw (p, off, 0.0f);
                if (off2.isNotEmpty()) setRaw (p, off2, 0.0f);
                setRaw (p, id, v);
            };
        };
        check ("U23 SAT off: DRIVE -12 and +18 give the same audio", differ (with (pid::sat, {}, pid::drive, -12.0f), with (pid::sat, {}, pid::drive, 18.0f)), 0.0f, 0.0f);
        check ("U23 COMPRESS off: THRESHOLD -42 and -12", differ (with (pid::compIn, {}, pid::compThresh, 0.0f), with (pid::compIn, {}, pid::compThresh, 15.0f)), 0.0f, 0.0f);
        check ("U23 COMPRESS off: GAIN 0 and +20", differ (with (pid::compIn, {}, pid::compGain, 0.0f), with (pid::compIn, {}, pid::compGain, 10.0f)), 0.0f, 0.0f);
        check ("U23 COMPRESS and LIMIT off: MIX 0 and 100", differ (with (pid::compIn, pid::limIn, pid::mix, 0.0f), with (pid::compIn, pid::limIn, pid::mix, 100.0f)), 0.0f, 1.0e-7f);
        check1 ("U23 (the comparison finds a difference where there is one)", differ (with (pid::sat, {}, pid::output, 0.0f), with (pid::sat, {}, pid::output, 1.0f)) > 0.01f);
    }

    // ================================================================ U24 every text as it is on the screen: size, contrast, whole, apart
    auto drawAll = [&] (Graphics& g)
    {
        {
            Graphics::ScopedSaveState s (g);
            drawFaceplate (g, pal(), view->getShownView());
        }
        view->paintEntireComponent (g, true);
    };
    auto buttonsOf = [&] { return std::vector<TextButton*> { &view->aButton, &view->bButton, &view->copyButton, &view->undoButton, &view->redoButton, &view->simpleButton, &view->fullButton }; };
    enum Kind { kName, kValue, kWords, kNumber, kOther, kNumKinds };
    const char* kindNames[] = { "names", "values", "words and hint bar", "numbers", "other" };
    auto kindOf = [&] (const DrawnText& t, bool& grey) -> Kind
    {
        const auto c = t.ink.getCentre();
        auto on = [&] (const Component& x) { return x.isVisible() && x.getBounds().toFloat().contains (c); };
        grey = false;
        for (auto* w : view->wells)
            if (on (*w))
            {
                grey = w->getAlpha() < 0.99f;
                return kValue;
            }
        for (auto* w : view->words)
            if (on (*w))
                return kWords;
        if (on (view->hintLabel) && ! on (view->versionLabel))
            return kWords;
        for (auto* b : buttonsOf())
            if (on (*b))
            {
                grey = ! b->isEnabled();
                return kOther;
            }
        for (const auto& e : engraveLog())
            if (e.text == t.text && e.box.expanded (3.0f).contains (c))
            {
                if (e.group == "caption" || e.group == "master" || e.group == "section" || (e.group == "switch" && e.text != "FAST" && e.text != "SLOW")
                    || (e.group == "lamp" && view->getShownView() == ViewId::Simple) || e.text == "GAIN REDUCTION" || e.text == "OUTPUT LEVEL")
                    return kName;
                if (e.group == "scale" || ((e.group == "grFace" || e.group == "outFace") && e.text.containsOnly ("+-0123456789")))
                    return kNumber;
                if (e.group == "grFace" || e.group == "outFace")
                    return e.text.containsAnyOf (ko (u8"지")) ? kWords : kOther;
                return kOther;
            }
        return kOther;
    };
    // the smallest size and the lowest contrast allowed at 100 % (sizes as a text program names them)
    auto leastSize = [] (ViewId v, Kind k) { return k == kWords ? 15.0f : v == ViewId::Full ? (k == kName || k == kValue ? 14.0f : 13.0f) : (k == kValue ? 20.0f : k == kName ? 18.0f : 14.0f); };
    // cut off, squeezed, on top of each other, or not there at all
    auto wholeAndApart = [&] (const Measured& m, StringArray& problems)
    {
        String all, run;
        for (const auto& t : m.texts)
        {
            all << t.text << "\n";
            run << t.text;
            if (t.cut)
                problems.add ("cut off: '" + t.text + "'");
            if (t.widthScale < getFontStretch() - 0.001f)
                problems.add ("squeezed: '" + t.text + "'");
        }
        for (size_t i = 0; i < m.texts.size(); ++i)
            for (size_t j = i + 1; j < m.texts.size(); ++j)
                if (m.texts[i].ink.expanded (1.0f).intersects (m.texts[j].ink))
                    problems.add ("overlap: '" + m.texts[i].text + "' / '" + m.texts[j].text + "'");
        StringArray want { view->hintLabel.getText() };
        if (view->versionLabel.isVisible())
            want.add (view->versionLabel.getText());
        for (const auto& e : engraveLog())
            if ((e.text != "L" && e.text != "R") || view->grMeter.hasTwoNeedles())
                want.add (e.text);
        for (auto* w : view->wells)  if (w->isVisible()) want.add (w->getText());
        for (auto* w : view->words)  if (w->isVisible()) want.add (w->getText());
        for (auto* b : buttonsOf())  if (b->isVisible()) want.add (b->getButtonText());
        for (const auto& w : want)
            if (! all.contains (w) && ! run.contains (w))
                problems.add ("not whole on the screen: '" + w + "'");
        return want.size();
    };
    auto setState = [&] (int state)
    {
        allDefault();
        if (state == 1)             // all that can be greyed
            for (auto& id : { pid::compIn, pid::sat })
                setP (id, 0.0f);
        else if (state == 2)        // the longest texts
        {
            setP (pid::bypass, 1.0f);
            setP (pid::compThresh, 0.0f);
            setP (pid::compRecovery, 3.0f);
            setP (pid::compGain, 10.0f);
            setP (pid::drive, 18.0f);
            setP (pid::mix, 99.9f);
        }
        else if (state == 3)        // two needles, every hidden setting changed
        {
            for (auto& id : { pid::limLevel, pid::limAttack, pid::limRecovery, pid::limIn })
                setP (id, 1.0f);
            for (auto& id : { pid::compAttack, pid::link, pid::sat })
                setP (id, 0.0f);
            setP (pid::compRecovery, 3.0f);
            setP (pid::drive, -12.0f);
            setP (pid::output, -12.0f);
        }
        for (int i = 0; i < 40; ++i)
            tickView (50.0);
        if (state == 3)
            view->showHint (view->hintFor (&view->fullButton));
    };
    for (auto v : { ViewId::Simple, ViewId::Full })
    {
        show (v);
        for (auto t : { ThemeId::Sakura, ThemeId::Dark })
        {
            themes.setTheme (t);
            struct Least { float size = 1000.0f; String text; } least[kNumKinds];
            float lowest = 100.0f, lowestGrey = 100.0f, smallest = 1000.0f;
            String lowestText, lowestGreyText;
            StringArray problems;
            int texts = 0;
            for (int state = 0; state < 4; ++state)
            {
                setState (state);
                if (state == 1)         // with OVER lit
                {
                    setP (pid::output, 12.0f);
                    runAudio (0.5);
                }
                const auto m = measureTexts (geo::kWidth, geo::kHeight, 1.0f, drawAll);
                wholeAndApart (m, problems);
                texts += (int) m.texts.size();
                for (const auto& d : m.texts)
                {
                    bool grey = false;
                    const auto kind = kindOf (d, grey);
                    if (d.size < least[kind].size)
                        least[kind] = { d.size, d.text };
                    smallest = jmin (smallest, d.size);
                    auto& low = grey ? lowestGrey : lowest;
                    if (d.contrast < low)
                    {
                        low = d.contrast;
                        (grey ? lowestGreyText : lowestText) = d.text;
                    }
                    if ((kind == kName || kind == kValue) && ! d.bold)
                        problems.add ("not bold: '" + d.text + "'");
                    if (d.contrast < (grey ? 3.0f : 4.5f))
                        problems.add ("contrast " + String (d.contrast, 2) + ": '" + d.text + "'" + (grey ? " (greyed)" : ""));
                }
            }
            const auto label = "U24 " + String (viewName (v)) + ", " + themeName (t) + ": ";
            String sizes;
            bool sizesOk = true;
            for (int k = 0; k < kNumKinds; ++k)
                if (least[k].text.isNotEmpty())
                {
                    sizes << (sizes.isEmpty() ? "" : ", ") << kindNames[k] << " " << String (least[k].size, 1) << " (>= " << String (leastSize (v, (Kind) k), 0) << ")";
                    sizesOk = sizesOk && least[k].size >= leastSize (v, (Kind) k) - 0.005f;
                }
            check1 (label + "smallest text of each kind at 100 %, px: " + sizes, sizesOk);
            check1 (label + "lowest contrast " + String (lowest, 2) + ":1 ('" + lowestText + "') >= 4.5, greyed " + String (lowestGrey, 2) + ":1 ('" + lowestGreyText + "') >= 3",
                    lowest >= 4.5f && lowestGrey >= 3.0f);
            problems.removeDuplicates (false);
            check1 (label + String (texts) + " texts in four states: whole, not squeezed, none on another", problems.isEmpty());
            for (const auto& p : problems)
                say ("    " + p);
        }
    }

    // ================================================================ U25 the same at every UI scale, also in a font 12 % wider
    {
        themes.setTheme (ThemeId::Sakura);
        StringArray problems;
        int pictures = 0;
        for (float stretch : { 1.0f, 1.12f })
        {
            setFontStretchForTesting (stretch);
            for (auto v : { ViewId::Simple, ViewId::Full })
            {
                show (v);
                view->hintLabel.setFont (uiFont (kHintFont));
                view->versionLabel.setFont (uiFont (kButtonFont));
                setState (stretch > 1.0f ? 3 : 2);
                for (float s : kScales)
                {
                    StringArray here;
                    wholeAndApart (measureTexts (geo::kWidth, geo::kHeight, s, drawAll), here);
                    ++pictures;
                    for (const auto& p : here)
                        problems.add (String (viewName (v)) + " " + String (roundToInt (s * 100.0f)) + " %" + (stretch > 1.0f ? ", wider font: " : ": ") + p);
                }
            }
        }
        setFontStretchForTesting (1.0f);
        view->hintLabel.setFont (uiFont (kHintFont));
        view->versionLabel.setFont (uiFont (kButtonFont));
        check1 ("U25 both views at five UI scales in two font widths (" + String (pictures) + " windows): every text whole, none on another", problems.isEmpty());
        for (const auto& p : problems)
            say ("    " + p);
    }

    // ================================================================ U26 the needles never pass over a text; shapes that say something stand out
    {
        int crossed = 0;
        for (auto v : { ViewId::Simple, ViewId::Full })
        {
            Image img (Image::RGB, geo::kWidth, geo::kHeight, true);
            Graphics g (img);
            drawFaceplate (g, pal(), v);
            for (bool gr : { true, false })
            {
                const auto place = placeMeter (gr, v);
                const auto pivot = meterPivot (gr);
                for (float a = -52.0f; a <= 54.0f; a += 0.25f)       // from stop to stop
                    for (float r = 0.0f; r <= geo::kNeedleLen; r += 0.5f)
                    {
                        const auto at = polar (pivot, r, rad (a));
                        if (! meterFace (gr).contains (at))
                            continue;
                        for (const auto& e : engraveLog())
                            if (e.group == (gr ? "grFace" : "outFace") && e.ink.expanded (2.0f).contains (at.transformedBy (place)))
                            {
                                ++crossed;
                                say ("    the needle at " + String (a, 1) + " deg passes over '" + e.text + "'");
                                r = 1.0e6f;
                                break;
                            }
                    }
            }
        }
        check ("U26 needle positions, stop to stop, that pass over a text", (float) crossed, 0.0f, 0.0f);
        for (auto t : { ThemeId::Sakura, ThemeId::Dark })
        {
            const auto& p = paletteFor (t);
            auto over = [] (Colour c, float alpha, Colour under) { return under.interpolatedWith (c, alpha); };
            struct Pair { const char* what; float ratio; };
            const Pair pairs[] = {
                { "needle", contrastRatio (p.needle, p.meterFaceLo) }, { "second needle", contrastRatio (p.needle2, p.meterFaceLo) },
                { "meter scale", contrastRatio (p.meterInk, p.meterFaceLo) }, { "red zone", contrastRatio (p.meterRed, p.meterFaceLo) },
                { "pointer in its edge", contrastRatio (p.pointer, p.pointerEdge) }, { "pointer's edge on the cap", contrastRatio (p.pointerEdge, p.cap) },
                { "greyed pointer", contrastRatio (over (p.pointer, kGreyed, p.plateBottom), over (p.pointerEdge, kGreyed, p.plateBottom)) },
                { "knob on the panel", jmax (contrastRatio (p.cap, p.plateBottom), contrastRatio (p.capEdge, p.plateBottom)) },
                { "ring of the chosen dot", contrastRatio (p.light ? p.capEdge : p.pointer, p.plateTop) }, { "dots", contrastRatio (over (p.inkDim, 0.8f, p.plateBottom), p.plateBottom) },
                { "scale lines", contrastRatio (p.inkDim, p.plateBottom) }, { "underline of FAST / SLOW", contrastRatio (p.ink, p.plateBottom) },
                { "lamp on / off", contrastRatio (p.lampOn, p.lampOff) }, { "OVER on / off", contrastRatio (p.lampRedOn, p.lampOff) }, { "HEAT on / off", contrastRatio (p.lampHeatOn, p.lampOff) },
                { "outline of a chosen button", contrastRatio (p.buttonOnLine, p.wellBg) } };
            const Pair* worst = &pairs[0];
            for (const auto& x : pairs)
                if (x.ratio < worst->ratio)
                    worst = &x;
            check1 ("U26 " + String (themeName (t)) + ": " + String ((int) std::size (pairs)) + " shapes against what is behind them, lowest " + String (worst->ratio, 2) + ":1 (" + worst->what + ") >= 3",
                    worst->ratio >= 3.0f);
        }
    }

    // ================================================================ U27 the settings menu: size and contrast of its texts
    for (auto t : { ThemeId::Sakura, ThemeId::Dark })
    {
        themes.setTheme (t);
        auto menu = view->createSettingsMenu();
        auto& lf = view->getLookAndFeel();
        const auto m = measureTexts (260, 520, 1.0f, [&] (Graphics& g)
        {
            g.fillAll (pal().popupBg);
            int y = 0;
            for (PopupMenu::MenuItemIterator it (menu); it.next();)
            {
                const auto& item = it.getItem();
                int w = 0, h = 0;
                lf.getIdealPopupMenuItemSize (item.text, item.isSeparator, 0, w, h);
                const Rectangle<int> r (0, y, 260, h);
                if (item.isSectionHeader)
                    lf.drawPopupMenuSectionHeader (g, r, item.text);
                else
                    lf.drawPopupMenuItem (g, r, item.isSeparator, item.isEnabled, item.isTicked, item.isTicked, false, item.text, {}, nullptr, nullptr);
                y += h;
            }
        });
        float smallest = 1000.0f, lowest = 100.0f;
        bool cut = false;
        for (const auto& d : m.texts)
        {
            smallest = jmin (smallest, d.size);
            lowest = jmin (lowest, d.contrast);
            cut = cut || d.cut;
        }
        check1 ("U27 settings menu, " + String (themeName (t)) + ": " + String ((int) m.texts.size()) + " texts, smallest " + String (smallest, 1) + " px >= 14, lowest contrast "
                    + String (lowest, 2) + ":1 >= 4.5", m.texts.size() == 10 && smallest >= 14.0f && lowest >= 4.5f && ! cut);
    }

    // ================================================================ U28 nothing is redrawn at rest, the panel once per switch
    {
        themes.setTheme (ThemeId::Sakura);
        allDefault();
        for (auto v : { ViewId::Simple, ViewId::Full })
        {
            show (v);
            for (int k = 0; k < 300; ++k)
                tickView (16.7);
            (void) snapshot (*ed);
            const int before = getRedrawCount(), draws = getFaceplateDrawCount();
            for (int k = 0; k < 100; ++k)
                tickView (16.7);
            (void) snapshot (*ed);
            check1 ("U28 " + String (viewName (v)) + " at rest: " + String (getRedrawCount() - before) + " redraws in 100 ticks, the panel drawn " + String (getFaceplateDrawCount() - draws) + " times",
                    getRedrawCount() == before && getFaceplateDrawCount() == draws);
            show (v == ViewId::Full ? ViewId::Simple : ViewId::Full);
            (void) snapshot (*ed);
            check ("U28 ... a switch: the panel drawn once more", (float) (getFaceplateDrawCount() - draws), 1.0f, 0.0f);
        }
        show (ViewId::Full);
    }

    // ================================================================ U18 no product or company name anywhere
    {
        int hits = 0;
        for (const auto& t : engraveLog())
            hits += brandHits (t.text);
        for (const auto& t : allHints (false))
            hits += brandHits (t);
        for (auto* p : proc->getParameters())
        {
            hits += brandHits (p->getName (100));
            for (int i = 0; i < p->getNumSteps() && i < 64; ++i)
                hits += brandHits (p->getText ((float) i / (float) jmax (1, p->getNumSteps() - 1), 100));
        }
        auto menu = view->createSettingsMenu();
        for (PopupMenu::MenuItemIterator it (menu); it.next();)
            hits += brandHits (it.getItem().text);
        check ("U18 names of products or companies in the lettering, hints, parameters, menu", (float) hits, 0.0f, 0.0f);
    }

    // ================================================================ U14 again after all that, and the gestures balance
    {
        for (int k = 0; k < 300; ++k)      // 5 s: every lamp and needle has come to rest
            tickView (16.7);
        const int before = getRedrawCount();
        for (int k = 0; k < 100; ++k)
            tickView (16.7);
        check ("U14 at rest again: redraws in 100 ticks", (float) (getRedrawCount() - before), 0.0f, 0.0f);
        if (getRedrawCount() != before)
        {
            auto state = [&]
            {
                String t;
                t << "gr " << view->grMeter.getNeedle (0) << " vu " << view->vuMeter.getNeedle (0) << " lamps " << view->compLamp.getBrightness() << "/"
                  << view->limLamp.getBrightness() << "/" << view->heatLamp.getBrightness() << "/" << view->overLamp.getBrightness() << " knobs";
                for (auto* k : view->stepped)
                    t << " " << k->getShownAngleDeg();
                return t;
            };
            for (int k = 0; k < 3; ++k)
            {
                const int r0 = getRedrawCount();
                say ("    before: " + state());
                tickView (16.7);
                say ("    after:  " + state() + " (redraws " + String (getRedrawCount() - r0) + ")");
            }
        }
        check ("U10 every gesture begun was ended (" + String (gestures.begun) + " begun)", (float) (gestures.begun - gestures.ended), 0.0f, 0.0f);
    }

    // ================================================================ U19 pictures
    {
        auto shoot = [&] (const String& suffix)
        {
            runAudio (2.6);
            const File f = File::getCurrentWorkingDirectory().getChildFile (prefix + "_" + suffix + ".png");
            check1 ("U19 picture " + f.getFileName() + " written", savePng (snapshot (*ed), f));
        };
        for (auto v : { ViewId::Simple, ViewId::Full })
        {
            allDefault();
            setP (pid::compThresh, 9.0f);       // -24 dBFS: a few dB of gain reduction on the test signal,
            setP (pid::compGain, 2.0f);         // which GAIN puts back
            setP (pid::drive, 4.0f);
            setP (pid::output, -5.0f);
            setP (pid::limIn, v == ViewId::Full ? 1.0f : 0.0f);
            show (v);
            for (auto t : { ThemeId::Sakura, ThemeId::Dark })
                for (float s : { 1.0f, 2.0f, 0.75f })
                {
                    themes.setTheme (t);
                    themes.setScale (s);
                    shoot (String (viewName (v)).toLowerCase() + "_" + String (themeName (t)).toLowerCase() + "_" + String (roundToInt (s * 100.0f)));
                }
        }
        themes.setTheme (ThemeId::Dark);
        themes.setScale (1.0f);
        setP (pid::link, 0.0f);
        setP (pid::limLevel, 4.0f);
        shoot ("full_two_needles");
        // Simple with settings that only Full shows, and with sections switched off
        show (ViewId::Simple);
        for (auto t : { ThemeId::Sakura, ThemeId::Dark })
        {
            themes.setTheme (t);
            allDefault();
            setP (pid::compThresh, 9.0f);
            setP (pid::compAttack, 0.0f);
            setP (pid::limIn, 1.0f);
            setP (pid::link, 0.0f);
            setP (pid::output, 12.0f);          // over 0 dBFS: OVER lit
            runAudio (2.6);
            view->showHint (view->hintFor (&view->fullButton));
            const auto name = "simple_" + String (themeName (t)).toLowerCase();
            check1 ("U19 picture of Simple with '" + view->fullButton.getButtonText() + "' written",
                    savePng (snapshot (*ed), File::getCurrentWorkingDirectory().getChildFile (prefix + "_" + name + "_count.png")));
            allDefault();
            setP (pid::compIn, 0.0f);
            setP (pid::sat, 0.0f);
            shoot (name + "_off");
            allDefault();
            setP (pid::bypass, 1.0f);
            shoot (name + "_bypass");
        }
        allDefault();
        themes.setTheme (ThemeId::Sakura);
    }

    for (auto* p : proc->getParameters())
        p->removeListener (&gestures);
    proc->editorBeingDeleted (edOwner.get());
    edOwner.reset();
    fails += copyAndTypedValueTests();
    fails += mouseDisplayAndScreenTests();
    // the settings the tests saved go with them
    ThemeManager::setSettingsFileForTesting ({});
    check1 ("the temp folder of the tests is gone", testRoot.getFileName().startsWith ("KohakuUiShot_") && testRoot.deleteRecursively() && ! testRoot.exists());
    say (fails == 0 ? "UI TESTS: ALL PASS" : "UI TESTS: " + String (fails) + " FAILED");
    return fails == 0 ? 0 : 1;
}

// ==================================================================== U12 Copy is an Undo step; U4 typed values
/** Returns the number of failed checks. Uses the temp settings main() has set. */
static int copyAndTypedValueTests()
{
    int fails = 0;
    auto check1 = [&] (const String& what, bool ok)
    {
        if (! ok) ++fails;
        say (String (ok ? "  PASS " : "  FAIL ") + what);
    };
    auto checkText = [&] (const String& what, const String& got, const String& want)
    {
        const bool ok = got == want;
        if (! ok) ++fails;
        say (String (ok ? "  PASS " : "  FAIL ") + what + ": '" + got + "'" + (ok ? String() : ", want '" + want + "'"));
    };

    auto makeProc = []
    {
        auto p = std::make_unique<KohakuAudioProcessor>();
        p->setPlayConfigDetails (2, 2, 48000.0, 512);
        p->setClockForTesting (fakeClock);
        p->prepareToPlay (48000.0, 512);
        return p;
    };
    auto hostSets = [] (KohakuAudioProcessor& p, const String& id, float plain)
    {
        auto* prm = p.apvts.getParameter (id);
        prm->setValueNotifyingHost (prm->convertTo0to1 (plain));
    };
    // what every control of the window does: its parameter moves inside a gesture
    auto move = [&] (KohakuAudioProcessor& p, const String& id, float plain, uint32 afterMs = 1000)
    {
        fakeMs += afterMs;
        auto* prm = p.apvts.getParameter (id);
        prm->beginChangeGesture();
        hostSets (p, id, plain);
        prm->endChangeGesture();
    };
    auto plainOf = [] (KohakuAudioProcessor& p, const String& id)
    {
        auto* prm = p.apvts.getParameter (id);
        return prm->convertFrom0to1 (prm->getValue());
    };
    auto saved = [] (KohakuAudioProcessor& p)
    {
        MemoryBlock mb;
        p.getStateInformation (mb);
        return mb;
    };
    // a setting of slot A (0) or B (1) as the project saves it; "unused" for a slot that has never been used
    auto inSlot = [&] (KohakuAudioProcessor& p, int slot, const String& id)
    {
        const auto mb = saved (p);
        const auto xml = AudioProcessor::getXmlFromBinary (mb.getData(), (int) mb.getSize());
        if (xml != nullptr)
            if (auto* compare = xml->getChildByName ("Compare"))
                for (auto* s : compare->getChildWithTagNameIterator ("Slot"))
                    if (s->getIntAttribute ("index", -1) == slot)
                        return String (s->getDoubleAttribute (id), 1);
        return String ("unused");
    };

    say ("Copy to the other slot is an Undo step:");
    {
        auto p = makeProc();
        // B its own settings, then back on A
        p->setActiveSlot (1);
        move (*p, pid::mix, 70.0f);
        move (*p, pid::drive, 6.0f);
        p->setActiveSlot (0);
        move (*p, pid::mix, 40.0f);
        HostListener host;
        p->addListener (&host);
        struct Moves : AudioProcessorParameter::Listener
        {
            int n = 0;
            void parameterValueChanged (int, float) override { ++n; }
            void parameterGestureChanged (int, bool) override { ++n; }
        } moves;
        for (auto* prm : p->getParameters())
            prm->addListener (&moves);
        const auto before = saved (*p);
        const int steps = p->getHistorySizeForTesting();
        p->copyActiveSlotToOther();
        const auto copied = saved (*p);
        checkText ("U12 Copy to B: B has A's MIX, DRIVE", inSlot (*p, 1, pid::mix) + " " + inSlot (*p, 1, pid::drive), "40.0 0.0");
        checkText ("U12 ... one more step", String (p->getHistorySizeForTesting() - steps), "1");
        checkText ("U12 ... the host told once that the project has changed", String (host.stateChanges), "1");
        p->copyActiveSlotToOther();
        checkText ("U12 Copy again, both slots equal: no step, the host not told",
                   String (p->getHistorySizeForTesting() - steps) + " " + String (host.stateChanges), "1 1");
        p->undo();
        checkText ("U12 Undo: B as it was before the Copy", inSlot (*p, 1, pid::mix) + " " + inSlot (*p, 1, pid::drive), "70.0 6.0");
        checkText ("U12 ... A untouched, still on A", inSlot (*p, 0, pid::mix) + " " + String (p->getActiveSlot()), "40.0 0");
        check1 ("U12 ... the saved project is the one before the Copy, byte for byte", saved (*p) == before);
        checkText ("U12 ... the host told", String (host.stateChanges), "2");
        check1 ("U12 ... Redo offered", p->canRedo());
        p->redo();
        check1 ("U12 Redo: the project as after the Copy, byte for byte", saved (*p) == copied);
        checkText ("U12 ... the host told", String (host.stateChanges), "3");
        checkText ("U12 Copy, Undo and Redo moved no parameter (the audio thread sees nothing of them)", String (moves.n), "0");
        for (auto* prm : p->getParameters())
            prm->removeListener (&moves);
        p->removeListener (&host);
        // the steps before the Copy are reached after it
        p->undo();
        p->undo();
        checkText ("U12 two more Undos: the Copy, then MIX moved before it", inSlot (*p, 1, pid::mix) + " " + inSlot (*p, 0, pid::mix), "70.0 100.0");
        p->redo();
        p->redo();
        check1 ("U12 Redo twice: the project as after the Copy", saved (*p) == copied);
    }
    {
        // a Copy between two moves of one control that follow each other quickly
        auto p = makeProc();
        p->setActiveSlot (1);
        move (*p, pid::mix, 70.0f);
        p->setActiveSlot (0);
        move (*p, pid::mix, 60.0f);
        fakeMs += 100;
        p->copyActiveSlotToOther();
        move (*p, pid::mix, 50.0f, 100);
        p->undo();
        checkText ("U12 MIX, Copy, MIX again within 0.4 s; Undo: the last move (A, B)", inSlot (*p, 0, pid::mix) + " " + inSlot (*p, 1, pid::mix), "60.0 60.0");
        p->undo();
        checkText ("U12 ... Undo: the Copy", inSlot (*p, 0, pid::mix) + " " + inSlot (*p, 1, pid::mix), "60.0 70.0");
        p->undo();
        checkText ("U12 ... Undo: the first move", inSlot (*p, 0, pid::mix) + " " + inSlot (*p, 1, pid::mix), "100.0 70.0");
        // the host's automation after a Copy stays where it is
        move (*p, pid::output, 3.0f);
        p->copyActiveSlotToOther();
        hostSets (*p, pid::compThresh, 3.0f);
        p->undo();
        checkText ("U12 Copy, then the host moves THRESHOLD; Undo: B back, THRESHOLD the host's",
                   inSlot (*p, 1, pid::mix) + " " + String (roundToInt (plainOf (*p, pid::compThresh))), "70.0 3");
        // a Copy ends what Redo offers, also after a look at the other slot
        p->undo();
        check1 ("U12 OUTPUT undone: Redo offered", p->canRedo());
        p->copyActiveSlotToOther();
        check1 ("U12 ... then a Copy: Redo gone", ! p->canRedo());
        p->setActiveSlot (1);
        p->setActiveSlot (0);
        check1 ("U12 ... and still gone after B and A", ! p->canRedo());
        // what Redo offers may be a Copy: it must not come over something done in the other slot since
        p->undo();
        p->undo();
        p->undo();
        checkText ("U12 A, B and the Copy undone", inSlot (*p, 1, pid::mix) + (p->canRedo() ? " Redo" : ""), "70.0 Redo");
        p->setActiveSlot (1);
        p->setActiveSlot (0);
        check1 ("U12 ... a look at B: Redo still offered", p->canRedo());
        p->setActiveSlot (1);
        move (*p, pid::mix, 80.0f);
        p->setActiveSlot (0);
        check1 ("U12 ... MIX moved on B: Redo gone", ! p->canRedo());
        p->redo();
        checkText ("U12 ... and B keeps it", inSlot (*p, 1, pid::mix), "80.0");
    }
    {
        // B never used: Undo leaves it unused again (it starts as a copy of A when it is opened)
        auto p = makeProc();
        move (*p, pid::mix, 40.0f);
        const auto before = saved (*p);
        p->copyActiveSlotToOther();
        checkText ("U12 Copy to B, never used before", inSlot (*p, 1, pid::mix), "40.0");
        p->undo();
        check1 ("U12 ... Undo: B unused again, byte for byte", saved (*p) == before && inSlot (*p, 1, pid::mix) == "unused");
        move (*p, pid::mix, 30.0f);
        move (*p, pid::mix, 20.0f);
        p->undo();
        p->setActiveSlot (1);
        checkText ("U12 ... so B opens as a copy of A as it is now", String (plainOf (*p, pid::mix), 1), "30.0");
        p->setActiveSlot (0);
        check1 ("U12 ... which costs no Redo", p->canRedo());
        p->setActiveSlot (1);
        // a loaded project has no Copy to undo
        p->copyActiveSlotToOther();
        move (*p, pid::mix, 20.0f);
        p->copyActiveSlotToOther();
        const auto state = saved (*p);
        p->setStateInformation (state.getData(), (int) state.getSize());
        check1 ("U12 a project loaded: nothing to undo or redo", ! p->canUndo() && ! p->canRedo());
        check1 ("U12 ... saved again: the same bytes", saved (*p) == state);
    }
    {
        // a long history of moves, switches, Copies, Undos and Redos against a model that keeps whole projects
        struct Whole
        {
            int v[2][3] {}, slot = 0;
            bool operator== (const Whole& o) const
            {
                for (int s = 0; s < 2; ++s)
                    for (int k = 0; k < 3; ++k)
                        if (v[s][k] != o.v[s][k])
                            return false;
                return slot == o.slot;
            }
        };
        const String ids[] = { pid::mix, pid::drive, pid::compThresh };
        Random rng (4711);
        int wrong = 0, ops = 0, copies = 0, redos = 0;
        String first;
        for (int run = 0; run < 40; ++run)
        {
            auto p = makeProc();
            p->setActiveSlot (1);
            p->setActiveSlot (0);
            const auto fresh = saved (*p);
            p->setStateInformation (fresh.getData(), (int) fresh.getSize());    // both slots used, no history
            auto now = [&]
            {
                Whole w;
                for (int s = 0; s < 2; ++s)
                    for (int k = 0; k < 3; ++k)
                        w.v[s][k] = roundToInt (inSlot (*p, s, ids[k]).getFloatValue());
                w.slot = p->getActiveSlot();
                return w;
            };
            std::vector<Whole> past, future;
            Whole want = now(), applied = want;     // applied: what the last Undo / Redo left. Redo goes on from there only
            auto redoOffered = [&] { return ! future.empty() && want == applied; };
            String did;
            for (int k = 0; k < 60; ++k)
            {
                const int what = rng.nextInt (12);
                auto next = want;
                if (what < 4)
                {
                    const int id = rng.nextInt (3), to = rng.nextInt (4);
                    did << " " << ids[id] << to;
                    next.v[want.slot][id] = to;
                    move (*p, ids[id], (float) to, rng.nextBool() ? 1000u : 500u);
                }
                else if (what < 6)
                {
                    did << " " << (want.slot == 0 ? "B" : "A");
                    next.slot = 1 - want.slot;
                    p->setActiveSlot (next.slot);
                }
                else if (what < 8)
                {
                    did << " copy";
                    ++copies;
                    for (int j = 0; j < 3; ++j)
                        next.v[1 - want.slot][j] = want.v[want.slot][j];
                    p->copyActiveSlotToOther();
                }
                else if (what < 10 || ! redoOffered())
                {
                    did << " undo";
                    if (! past.empty())
                    {
                        if (! (want == applied))
                            future.clear();
                        future.push_back (want);
                        next = want = applied = past.back();
                        past.pop_back();
                    }
                    p->undo();
                }
                else
                {
                    did << " redo";
                    ++redos;
                    past.push_back (want);
                    next = want = applied = future.back();
                    future.pop_back();
                    p->redo();
                }
                if (! (next == want))       // an edit (one that changes nothing is no step)
                {
                    past.push_back (want);
                    want = next;
                }
                ++ops;
                if (! (now() == want) || p->canUndo() == past.empty() || p->canRedo() != redoOffered())
                {
                    ++wrong;
                    if (first.isEmpty())
                        first = "run " + String (run) + ":" + did;
                    break;
                }
            }
        }
        check1 ("U12 " + String (ops) + " random moves, switches, Copies (" + String (copies) + "), Undos and Redos (" + String (redos) + "): both slots, the active one and the two buttons as in a model"
                    + (wrong == 0 ? String() : ", wrong in " + String (wrong) + " of 40 runs, first " + first), wrong == 0);
    }

    say ("typed values:");
    {
        auto p = makeProc();
        std::unique_ptr<AudioProcessorEditor> e (p->createEditorAndMakeActive());
        auto& v = dynamic_cast<KohakuAudioProcessorEditor*> (e.get())->getView();
        v.useManualClockForTesting();
        // Copy in the window: Undo lights up with the click
        v.copyButton.onClick();
        check1 ("U12 the Copy button: Undo lit at once", v.undoButton.isEnabled());
        v.undoButton.onClick();
        check1 ("U12 ... the Undo button: Undo dark, Redo lit", ! v.undoButton.isEnabled() && v.redoButton.isEnabled());

        auto type = [] (ValueWell& w, const String& text)
        {
            w.showEditor();
            if (auto* te = w.getCurrentTextEditor())
                te->setText (text, false);
            w.hideEditor (false);       // what Enter does
        };
        auto u = [] (const char* utf8) { return String::fromUTF8 (utf8); };
        auto& rec = v.wellFor (kCompRecKnob);
        auto& limRec = v.wellFor (kLimRecKnob);
        auto& ratio = v.wellFor (kRatioKnob);
        auto& mix = v.continuousWell (kMixKnob);
        auto& drive = v.continuousWell (kDriveKnob);
        auto& output = v.continuousWell (kOutputKnob);
        struct Typed { ValueWell& well; const char* name; String text; const char* want; };
        const Typed list[] = {
            // a comma before three digits: thousands where the control has them, else a decimal comma
            { rec, "RECOVERY", "1,500", "1500 ms" }, { rec, "RECOVERY", "1,500 ms", "1500 ms" }, { rec, "RECOVERY", "1 500", "1500 ms" },
            { rec, "RECOVERY", "1,500.0", "1500 ms" }, { rec, "RECOVERY", "1500", "1500 ms" }, { rec, "RECOVERY", "0,400 s", "400 ms" },
            { rec, "RECOVERY", "1,5 s", "1500 ms" }, { rec, "RECOVERY", "1,500 s", "1500 ms" }, { rec, "RECOVERY", "400,25", "400 ms" },
            { limRec, "LIMIT RECOVERY", "1,000", "800 ms" }, { limRec, "LIMIT RECOVERY", "0,2 s", "200 ms" },
            { mix, "MIX", "12,5", "12.5 %" }, { mix, "MIX", "1,000", "1 %" }, { drive, "DRIVE", "0,500", "+0.5 dB" },
            // A with the Korean input on; "auto" typed the same way
            { rec, "RECOVERY", u ("\xe3\x85\x81" "2"), "Auto 2" }, { rec, "RECOVERY", u ("\xe3\x85\x81 1"), "Auto 1" },
            { rec, "RECOVERY", u ("\xeb\xa9\xb0\xec\x83\x88 2"), "Auto 2" }, { limRec, "LIMIT RECOVERY", u ("\xe3\x85\x81" "2"), "Auto 2" },
            // only the first number counts
            { ratio, "RATIO", "4;1", "4:1" }, { ratio, "RATIO", u ("4\xef\xbc\x9a" "1"), "4:1" }, { ratio, "RATIO", "4 1", "4:1" },
            { ratio, "RATIO", "1.5:1", "1.5:1" }, { ratio, "RATIO", "3", "3:1" }, { mix, "MIX", "1/3", "1 %" }, { mix, "MIX", "50 % 2", "50 %" },
            // full-width digits and signs, the dashes
            { rec, "RECOVERY", u ("\xef\xbc\x91\xef\xbc\x95\xef\xbc\x90\xef\xbc\x90"), "1500 ms" }, { rec, "RECOVERY", u ("\xef\xbc\xa1\xef\xbc\x92"), "Auto 2" },
            { mix, "MIX", u ("\xef\xbc\x95\xef\xbc\x90\xef\xbc\x85"), "50 %" }, { drive, "DRIVE", u ("\xef\xbc\x8b\xef\xbc\x91\xef\xbc\x8e\xef\xbc\x95"), "+1.5 dB" },
            { output, "OUTPUT", u ("\xef\xbc\x8d\xef\xbc\x93\xef\xbc\x8c\xef\xbc\x95"), "-3.5 dB" }, { output, "OUTPUT", u ("\xe2\x88\x92" "3"), "-3.0 dB" },
            { output, "OUTPUT", u ("\xe2\x80\x93" "3"), "-3.0 dB" }, { output, "OUTPUT", u ("\xe2\x80\x94" "3"), "-3.0 dB" },
            { output, "OUTPUT", "- 3 dB", "-3.0 dB" }, { output, "OUTPUT", "-.5", "-0.5 dB" } };
        for (const auto& t : list)
        {
            for (auto* prm : p->getParameters())
                prm->setValueNotifyingHost (prm->getDefaultValue());
            if (t.well.getText() == t.want)         // (what is typed has to change something)
                hostSets (*p, pid::compRecovery, 0.0f);
            fakeMs += 1000;
            type (t.well, t.text);
            checkText (String ("U4 ") + t.name + " typed '" + t.text + "'", t.well.getText(), t.want);
        }
        // the host's own text field: text without a number is the value it has now, not the default
        const std::pair<String, float> now[] = { { pid::mix, 40.0f }, { pid::drive, 6.0f }, { pid::output, -3.0f }, { pid::compThresh, 3.0f },
                                                 { pid::compRatio, 4.0f }, { pid::compRecovery, 1.0f }, { pid::compAttack, 0.0f }, { pid::limLevel, 2.0f } };
        for (const auto& [id, plain] : now)
        {
            hostSets (*p, id, plain);
            auto* prm = p->apvts.getParameter (id);
            bool same = true;
            for (const char* junk : { "", "dB", "-", "xyz" })
                same = same && prm->getValueForText (junk) == prm->getValue();
            check1 ("U4 the host asks what text without a number means for " + prm->getName (100) + ": what it is set to (" + prm->getCurrentValueAsText() + ")", same);
        }
        p->editorBeingDeleted (e.get());
    }
    return fails;
}

// ==================================================================== U29 to U36 the mouse, the displays, the screen
/** JUCE sends this the mouse as it does a real window; nothing of it appears on the desktop. */
struct MemoryPeer : ComponentPeer
{
    explicit MemoryPeer (Component& c) : ComponentPeer (c, 0) {}
    void* getNativeHandle() const override                              { return nullptr; }
    void setVisible (bool) override                                     {}
    void setTitle (const String&) override                              {}
    void setBounds (const Rectangle<int>& b, bool) override             { bounds = b; }
    Rectangle<int> getBounds() const override                           { return bounds; }
    Point<float> localToGlobal (Point<float> p) override                { return p + bounds.getPosition().toFloat(); }
    Point<float> globalToLocal (Point<float> p) override                { return p - bounds.getPosition().toFloat(); }
    using ComponentPeer::localToGlobal;
    using ComponentPeer::globalToLocal;
    void setMinimised (bool) override                                   {}
    bool isMinimised() const override                                   { return false; }
    bool isShowing() const override                                     { return true; }
    void setFullScreen (bool) override                                  {}
    bool isFullScreen() const override                                  { return false; }
    void setIcon (const Image&) override                                {}
    bool contains (Point<int> p, bool) const override                   { return bounds.withZeroOrigin().contains (p); }
    OptionalBorderSize getFrameSizeIfPresent() const override           { return {}; }
    BorderSize<int> getFrameSize() const override                       { return {}; }
    bool setAlwaysOnTop (bool) override                                 { return true; }
    void toFront (bool) override                                        {}
    void toBehind (ComponentPeer*) override                             {}
    bool isFocused() const override                                     { return false; }
    void grabFocus() override                                           {}
    void repaint (const Rectangle<int>&) override                       {}
    void performAnyPendingRepaintsNow() override                        {}
    void setAlpha (float) override                                      {}
    StringArray getAvailableRenderingEngines() override                 { return { "none" }; }
    void textInputRequired (Point<int>, TextInputTarget&) override      {}
    Rectangle<int> bounds;
};

struct MemoryWindow : Component
{
    explicit MemoryWindow (Component& content)
    {
        setSize (content.getWidth(), content.getHeight());
        addAndMakeVisible (content);
        setVisible (true);
        addToDesktop (0);
    }
    ~MemoryWindow() override { removeFromDesktop(); }
    ComponentPeer* createNewPeer (const DesktopWindowOptions&) override { return new MemoryPeer (*this); }
};

/** "BvvE": what the host is told, in its order. */
struct GestureLog : AudioProcessorParameter::Listener
{
    String text;
    void parameterValueChanged (int, float) override { text << "v"; }
    void parameterGestureChanged (int, bool starting) override { text << (starting ? "B" : "E"); }
    String gestures() const { return text.retainCharacters ("BE"); }
};

/** One plug-in with its window, a mouse, and audio that arrives while the displays tick 60 times a second. */
struct Rig
{
    explicit Rig (int blockSize = 512, std::function<void (KohakuAudioProcessor&)> setup = {})
        : block (blockSize), proc (std::make_unique<KohakuAudioProcessor>())
    {
        proc->setPlayConfigDetails (2, 2, sr, block);
        proc->setClockForTesting (fakeClock);
        if (setup) setup (*proc);
        proc->prepareToPlay (sr, block);
        for (auto* p : proc->getParameters())
            p->addListener (&log);
        editor.reset (proc->createEditorAndMakeActive());
        view = &dynamic_cast<KohakuAudioProcessorEditor*> (editor.get())->getView();
        view->useManualClockForTesting();
        for (auto* k : view->stepped)
            k->setAnimationForTesting (false);
        window = std::make_unique<MemoryWindow> (*editor);
        view->tick (nowMs);
    }
    ~Rig()
    {
        ModifierKeys::currentModifiers = ModifierKeys();
        window.reset();
        proc->editorBeingDeleted (editor.get());
        editor.reset();
        for (auto* p : proc->getParameters())
            p->removeListener (&log);
    }

    static constexpr int left = ModifierKeys::leftButtonModifier, right = ModifierKeys::rightButtonModifier, middle = ModifierKeys::middleButtonModifier;

    /** The mouse is at `at` (in c), with these buttons and keys. */
    void mouse (Component& c, Point<float> at, int mods, int afterMs = 10)
    {
        wait (afterMs);
        ModifierKeys::currentModifiers = ModifierKeys (mods);
        window->getPeer()->handleMouseEvent (MouseInputSource::InputSourceType::mouse, window->getLocalPoint (&c, at), ModifierKeys (mods), 0.0f, 0.0f, mouseMs);
    }
    void click (Component& c, Point<float> at, int button = left, int keys = 0, int afterMs = 1000)
    {
        mouse (c, at, keys, afterMs);
        mouse (c, at, button | keys);
        mouse (c, at, keys);
    }
    void doubleClick (Component& c, Point<float> at, int button = left)
    {
        click (c, at, button);
        mouse (c, at, button, 60);
        mouse (c, at, 0);
    }
    void drag (Component& c, Point<float> at, Point<float> by, int button = left, int keys = 0)
    {
        mouse (c, at, keys, 1000);
        mouse (c, at, button | keys);
        for (int k = 1; k <= 8; ++k)
            mouse (c, at + by * ((float) k / 8.0f), button | keys);
        mouse (c, at + by, keys);
    }
    /** Wheel messages of so many units each (120 = a notch), as JUCE hands them on from Windows. sideways: as a Mac
        sends the up and down of a wheel while Shift is held. */
    void wheel (Component& c, Point<float> at, int units, int count = 1, int mods = 0, int everyMs = 5, bool sideways = false)
    {
        const float delta = 0.5f * (float) units / 256.0f;
        MouseWheelDetails w;
        w.deltaX = sideways ? delta : 0.0f;
        w.deltaY = sideways ? 0.0f : delta;
        w.isSmooth = ContinuousKnob::macWheel && std::abs (units) < 120;      // (a Mac marks what is not a mouse's wheel)
        w.isReversed = w.isInertial = false;
        ModifierKeys::currentModifiers = ModifierKeys (mods);
        for (int k = 0; k < count; ++k)
        {
            wait (everyMs);
            window->getPeer()->handleMouseWheel (MouseInputSource::InputSourceType::mouse, window->getLocalPoint (&c, at), mouseMs, w);
        }
    }
    /** One notch of a mouse's wheel on a Mac, turned so fast that the system makes it so many lines (slowly: 0.1). */
    void macNotch (Component& c, Point<float> at, float lines, int afterMs)
    {
        MouseWheelDetails w;
        w.deltaX = 0.0f;
        w.deltaY = 10.0f / 256.0f * lines;
        w.isReversed = w.isSmooth = w.isInertial = false;
        ModifierKeys::currentModifiers = ModifierKeys();
        wait (afterMs);
        window->getPeer()->handleMouseWheel (MouseInputSource::InputSourceType::mouse, window->getLocalPoint (&c, at), mouseMs, w);
    }
    void wait (int ms) { mouseMs += ms; fakeMs += (uint32) ms; }

    float get (const String& id) { auto* p = proc->apvts.getParameter (id); return p->convertFrom0to1 (p->getValue()); }
    void set (const String& id, float plain) { auto* p = proc->apvts.getParameter (id); p->setValueNotifyingHost (p->convertTo0to1 (plain)); }

    /** `seconds` of sound; after every tick `then` is called with the time in ms. */
    void play (double seconds, const std::function<float (int64)>& sound, const std::function<void (double)>& then = {})
    {
        AudioBuffer<float> b (2, block);
        MidiBuffer m;
        const double end = nowMs + 1000.0 * seconds;
        while (nowMs < end)
        {
            nowMs += 1000.0 / 60.0;
            while ((double) (pos + block) * 1000.0 / sr <= nowMs - 1000.0)
            {
                for (int i = 0; i < block; ++i)
                {
                    const float s = sound (pos + i);
                    b.setSample (0, i, s);
                    b.setSample (1, i, s);
                }
                fakeMs += (uint32) (1000 * block / (int) sr);
                proc->processBlock (b, m);
                pos += block;
            }
            view->tick (nowMs);
            if (then) then (nowMs);
        }
    }

    static constexpr double sr = 48000.0;
    int block;
    std::unique_ptr<KohakuAudioProcessor> proc;
    std::unique_ptr<AudioProcessorEditor> editor;
    std::unique_ptr<MemoryWindow> window;
    MainView* view = nullptr;
    GestureLog log;
    double nowMs = 1000.0;
    int64 mouseMs = 1000000, pos = 0;
};

/** Returns the number of failed checks. Uses the temp settings main() has set. */
static int mouseDisplayAndScreenTests()
{
    int fails = 0;
    auto check1 = [&] (const String& what, bool ok)
    {
        if (! ok) ++fails;
        say (String (ok ? "  PASS " : "  FAIL ") + what);
    };
    auto check = [&] (const String& what, float got, float want, float tol, int decimals = 3)
    {
        check1 (what + ": got " + String (got, decimals) + ", want " + String (want, decimals), std::abs (got - want) <= tol);
    };
    auto checkText = [&] (const String& what, const String& got, const String& want)
    {
        check1 (what + ": '" + got + "'" + (got == want ? String() : ", want '" + want + "'"), got == want);
    };
    const SharedResourcePointer<ThemeManager> settings;     // (held: no window of this part is open all the time)
    auto& theme = *settings;
    theme.setTheme (ThemeId::Sakura);
    theme.setScale (1.0f);
    theme.setView (ViewId::Full);
    auto centreOf = [] (Component& c) { return c.getLocalBounds().toFloat().getCentre(); };
    auto sine = [] (double hz, double db)
    {
        const double amp = std::pow (10.0, db / 20.0), w = MathConstants<double>::twoPi * hz / Rig::sr;
        return [amp, w] (int64 i) { return (float) (amp * std::sin (w * (double) i)); };
    };
    // the number a meter's hint shows
    auto reading = [] (const String& hint) { return hint.fromFirstOccurrenceOf (": ", false, false).getFloatValue(); };

    // ================================================================ U29 only the left button moves anything
    say ("the mouse:");
    {
        Rig r;
        auto& v = *r.view;
        struct Place { String name; Component* c; Point<float> at; };
        std::vector<Place> places;
        for (auto* k : v.stepped)
        {
            const auto name = steppedSpec (k->getKnob()).caption + (k->getKnob() >= kLevelKnob ? " (LIMIT)" : "");
            places.push_back ({ name + " cap", k, k->capCentre() });
            places.push_back ({ name + " first number", k, k->labelCentre (0) });
            places.push_back ({ name + " third dot", k, k->dotCentre (2) });
        }
        for (int k = 0; k < kNumContKnobs; ++k)
            places.push_back ({ continuousSpec (k).caption + " knob", v.continuous[k], centreOf (*v.continuous[k]) });
        for (int k = 0; k < kNumLevers; ++k)
        {
            places.push_back ({ "lever " + leverSpec (k).caption, v.levers[k], v.levers[k]->leverCentre() });
            if (leverSpec (k).twoWay)
                for (bool fast : { true, false })
                    places.push_back ({ String ("ATTACK ") + (fast ? "FAST" : "SLOW"), v.levers[k], v.levers[k]->labelCentre (fast) });
        }
        for (int k = 0; k < kNumStepKnobs + kNumContKnobs; ++k)
            places.push_back ({ "value " + v.wells[k]->getText(), v.wells[k], centreOf (*v.wells[k]) });
        for (auto* b : std::initializer_list<Button*> { &v.aButton, &v.bButton, &v.copyButton, &v.undoButton, &v.redoButton, &v.simpleButton, &v.fullButton })
            places.push_back ({ b->getButtonText(), b, centreOf (*b) });
        // something to undo and something to redo; the active slot is A, B is in use and different
        r.click (v.bButton, centreOf (v.bButton));
        r.wheel (*v.continuous[kMixKnob], centreOf (*v.continuous[kMixKnob]), -120);
        r.click (v.aButton, centreOf (v.aButton));
        r.wait (1000);
        r.wheel (*v.continuous[kDriveKnob], centreOf (*v.continuous[kDriveKnob]), 120);
        r.wait (1000);
        r.wheel (*v.continuous[kDriveKnob], centreOf (*v.continuous[kDriveKnob]), 120);
        r.click (v.undoButton, centreOf (v.undoButton));
        check1 ("U29 (the left button and the wheel arrive: A, Undo and Redo lit)", v.aButton.getToggleState() && v.undoButton.isEnabled() && v.redoButton.isEnabled());
        auto state = [&]
        {
            MemoryBlock mb;
            r.proc->getStateInformation (mb);
            String s = mb.toBase64Encoding();
            s << (int) theme.getView() << (int) v.undoButton.isEnabled() << (int) v.redoButton.isEnabled();
            for (auto* w : v.wells)
                s << (int) w->isBeingEdited();
            return s;
        };
        for (int button : { Rig::right, Rig::middle })
        {
            StringArray moved;
            for (const auto& pl : places)
            {
                const auto before = state();
                r.log.text.clear();
                r.click (*pl.c, pl.at, button);
                r.doubleClick (*pl.c, pl.at, button);
                r.drag (*pl.c, pl.at, { 0.0f, -40.0f }, button);
                r.drag (*pl.c, pl.at, { 1.0f, 0.0f }, button);
                if (state() != before || r.log.text.isNotEmpty())
                    moved.add (pl.name);
                for (auto* w : v.wells)
                    w->hideEditor (true);
                theme.setView (ViewId::Full);
            }
            check1 (String ("U29 ") + (button == Rig::right ? "right" : "middle") + " click, double click and drag on " + String ((int) places.size())
                        + " places: nothing changes, the host is told nothing" + (moved.isEmpty() ? String() : "; changed by: " + moved.joinIntoString (", ")), moved.isEmpty());
        }
        // both buttons: a right click in the middle of a drag with the left one does not end it, nor leave a gesture open
        auto& th = *v.stepped[kThreshKnob];
        r.set (pid::compThresh, 5.0f);
        r.log.text.clear();
        const auto c = th.capCentre();
        r.mouse (th, c, 0, 1000);
        r.mouse (th, c, Rig::left);
        r.mouse (th, c + Point<float> (0.0f, -30.0f), Rig::left);
        r.mouse (th, c + Point<float> (0.0f, -30.0f), Rig::left | Rig::right);
        r.mouse (th, c + Point<float> (0.0f, -30.0f), Rig::right);
        r.mouse (th, c + Point<float> (0.0f, -30.0f), 0);
        checkText ("U29 dragged with the left button, the right one pressed on the way: one gesture", r.log.gestures(), "BE");
    }

    // ================================================================ U30 the wheel
    {
        Rig r;
        auto& v = *r.view;
        std::vector<std::pair<String, Component*>> knobs;
        for (auto* k : v.stepped)
            knobs.push_back ({ steppedSpec (k->getKnob()).paramID, k });
        for (int k = 0; k < kNumContKnobs; ++k)
            knobs.push_back ({ continuousSpec (k).paramID, v.continuous[k] });
        StringArray moved, notOne;
        for (auto& [id, c] : knobs)
        {
            auto* prm = r.proc->apvts.getParameter (id);
            prm->setValueNotifyingHost (0.4f);
            const auto at = dynamic_cast<SteppedKnob*> (c) != nullptr ? static_cast<SteppedKnob*> (c)->capCentre() : centreOf (*c);
            r.log.text.clear();
            r.mouse (*c, at, 0, 1000);
            r.mouse (*c, at, Rig::left);
            r.mouse (*c, at + Point<float> (0.0f, -30.0f), Rig::left);
            const float before = prm->getValue();
            r.wheel (*c, at + Point<float> (0.0f, -30.0f), 120, 2, Rig::left);
            r.wheel (*c, at + Point<float> (0.0f, -30.0f), -40, 7, Rig::left);
            if (prm->getValue() != before)
                moved.add (prm->getName (40));
            r.mouse (*c, at + Point<float> (0.0f, -31.0f), Rig::left);
            r.mouse (*c, at + Point<float> (0.0f, -31.0f), 0);
            if (r.log.gestures() != "BE")
                notOne.add (prm->getName (40) + " " + r.log.gestures());
        }
        check1 ("U30 the wheel turned while a knob is dragged moves nothing (" + String ((int) knobs.size()) + " knobs)" + (moved.isEmpty() ? String() : ": " + moved.joinIntoString (", ")), moved.isEmpty());
        check1 ("U30 ... and the host sees one gesture, begun and ended once" + (notOne.isEmpty() ? String() : ": " + notOne.joinIntoString (", ")), notOne.isEmpty());

        // a notch in one message, in three, in 120 (a fine wheel, a precision touchpad); several in the same millisecond
        for (int k = 0; k < kNumContKnobs; ++k)
        {
            auto& kn = *v.continuous[k];
            auto* prm = kn.getParameter();
            const float range = prm->getNormalisableRange().end - prm->getNormalisableRange().start, step = prm->getNormalisableRange().interval;
            auto turned = [&] (int units, int count, int everyMs)
            {
                r.wait (2000);
                prm->setValueNotifyingHost (0.5f);
                const float from = prm->convertFrom0to1 (prm->getValue());
                r.wheel (kn, centreOf (kn), units, count, 0, everyMs);
                return prm->convertFrom0to1 (prm->getValue()) - from;
            };
            const float notch = 0.15f * 0.234375f * range;         // what one notch of an ordinary wheel has always been
            for (int sign : { 1, -1 })
            {
                const String nm = "U30 " + continuousSpec (k).caption + (sign > 0 ? " up" : " down");
                check (nm + ": one notch in one message", turned (120 * sign, 1, 5), (float) sign * notch, 0.51f * step);
                check (nm + ": ... in 3 of 40", turned (40 * sign, 3, 5), (float) sign * notch, 0.51f * step);
                check (nm + ": ... in 120 of 1", turned (sign, 120, 5), (float) sign * notch, 0.51f * step);
                check (nm + ": ... in 15 of 8, all in the same millisecond", turned (8 * sign, 15, 0), (float) sign * notch, 0.51f * step);
                check (nm + ": ... a whole one delivered twice counts once", turned (120 * sign, 2, 0), (float) sign * notch, 0.51f * step);
            }
            check ("U30 " + continuousSpec (k).caption + ": half a notch up", turned (20, 3, 5), 0.5f * notch, 0.51f * step);
            r.wheel (kn, centreOf (kn), -20, 3);
            check ("U30 " + continuousSpec (k).caption + ": ... down again: where it was", prm->convertFrom0to1 (prm->getValue()), prm->convertFrom0to1 (0.5f), 0.51f * step);
            // a Mac sends less than a step of the value for a notch of a mouse's wheel turned slowly: a step it is all the
            // same, whether the next one follows at once or after a while
            const bool ownWheel = ContinuousKnob::macWheel;
            ContinuousKnob::macWheel = true;
            for (int sign : { 1, -1 })
            {
                r.wait (2000);
                prm->setValueNotifyingHost (0.5f);
                const float from = prm->convertFrom0to1 (prm->getValue());
                int moves = 0;
                for (int j = 0; j < 10; ++j)
                {
                    const float before = prm->getValue();
                    r.macNotch (kn, centreOf (kn), 0.1f * (float) sign, j < 5 ? 100 : 1500);
                    moves += (prm->getValue() - before) * (float) sign > 0.0f ? 1 : 0;
                }
                const float went = std::abs (prm->convertFrom0to1 (prm->getValue()) - from), tenSteps = 10.0f * step, tenNotches = 10.0f * 0.15f * range / 256.0f;
                check1 ("U30 " + continuousSpec (k).caption + ": a Mac's mouse wheel turned slowly" + (sign > 0 ? " up" : " down") + ": " + String (moves) + " of ten notches moved it, by "
                            + String (went, 2) + " in all", moves == 10 && went > tenSteps - 0.51f * step && went < jmax (tenSteps, tenNotches) + 0.51f * step);
            }
            ContinuousKnob::macWheel = ownWheel;
        }
        // a run of notches is one Undo step, a pause of 0.7 s ends it
        auto& mix = *v.continuous[kMixKnob];
        r.set (pid::mix, 100.0f);
        r.wait (2000);
        r.wheel (mix, centreOf (mix), -120, 4, 0, 150);
        const float first = r.get (pid::mix);
        r.wait (700);
        r.wheel (mix, centreOf (mix), -120, 3, 0, 150);
        const float second = r.get (pid::mix);
        r.proc->undo();
        const float back1 = r.get (pid::mix);
        r.proc->undo();
        check1 ("U30 4 notches, 0.7 s, 3 notches (100 -> " + String (first, 1) + " -> " + String (second, 1) + "): two Undo steps (" + String (back1, 1) + ", " + String (r.get (pid::mix), 1) + ")",
                second < first && first < 100.0f && back1 == first && r.get (pid::mix) == 100.0f);
    }

    // ================================================================ U31 Ctrl, Cmd or Shift: finer
    {
        Rig r;
        auto& v = *r.view;
        struct Key { const char* name; int mods; };
        for (const auto& key : { Key { "Ctrl", ModifierKeys::ctrlModifier }, Key { "Cmd", ModifierKeys::commandModifier }, Key { "Shift", ModifierKeys::shiftModifier } })
        {
            for (int k = 0; k < kNumContKnobs; ++k)
            {
                auto& kn = *v.continuous[k];
                auto* prm = kn.getParameter();
                prm->setValueNotifyingHost (0.3f);
                const float from = prm->getValue();
                r.drag (kn, centreOf (kn), { 0.0f, -40.0f }, Rig::left, key.mods);
                check (String ("U31 ") + key.name + " + drag on " + continuousSpec (k).caption + ", 40 px: a tenth of 40 / 250", prm->getValue() - from, 0.016f, 0.004f);
                r.wait (2000);
                prm->setValueNotifyingHost (0.3f);
                r.wheel (kn, centreOf (kn), 120, 10, key.mods);
                check (String ("U31 ") + key.name + " + wheel, ten notches: one", prm->getValue() - from, 0.15f * 0.234375f, 0.004f);
            }
            StringArray wrong;
            for (auto* k : v.stepped)
            {
                auto* prm = k->getParameter();
                auto moved = [&] (int keys)
                {
                    prm->setValueNotifyingHost (0.0f);
                    r.drag (*k, k->capCentre(), { 0.0f, -3.5f * SteppedKnob::pixelsPerStep (k->getNumPositions()) }, Rig::left, keys);
                    return k->getIndex();
                };
                if (moved (0) != 3 || moved (key.mods) != 1)
                    wrong.add (steppedSpec (k->getKnob()).caption);
            }
            check1 (String ("U31 ") + key.name + " + drag on the stepped knobs: one position where it is three without" + (wrong.isEmpty() ? String() : ": not " + wrong.joinIntoString (", ")), wrong.isEmpty());
        }
        // a Mac turns the wheel sideways while Shift is down
        for (int notch : { 120, -120 })
        {
            const String way = notch > 0 ? " up" : " down";
            auto* prm = v.continuous[kDriveKnob]->getParameter();
            auto& kn = *v.continuous[kDriveKnob];
            r.wait (2000);
            prm->setValueNotifyingHost (0.3f);
            const float from = prm->getValue();
            r.wheel (kn, centreOf (kn), notch, 10, ModifierKeys::shiftModifier, 5, true);
            check ("U31 Shift + wheel" + way + " as a Mac sends it (sideways), ten notches: one", prm->getValue() - from, (notch > 0 ? 0.15f : -0.15f) * 0.234375f, 0.004f);
            StringArray wrong;
            for (auto* k : v.stepped)
            {
                auto* q = k->getParameter();
                q->setValueNotifyingHost (0.5f);
                const int before = k->getIndex();
                r.wait (2000);
                r.wheel (*k, k->getLocalBounds().toFloat().getCentre(), notch, 1, ModifierKeys::shiftModifier, 5, true);
                if (k->getIndex() != before + (notch > 0 ? 1 : -1))
                    wrong.add (q->getName (40));
            }
            check1 ("U31 ... one notch" + way + " on the stepped knobs: one position" + (wrong.isEmpty() ? String() : ": not " + wrong.joinIntoString (", ")), wrong.isEmpty());
        }
        ModifierKeys::currentModifiers = ModifierKeys();
    }

    // ================================================================ U32 the displays
    say ("the displays:");
    {
        // the number is the reading, also above the end of the scale
        Rig r (512, [] (KohakuAudioProcessor& p) { p.apvts.getParameter (pid::bypass)->setValueNotifyingHost (1.0f); });
        for (auto [db, vu] : { std::pair<double, float> { -21.0, -3.0f }, { -15.0, 3.0f }, { -14.0, 4.0f }, { -6.0, 12.0f }, { 0.0, 18.0f } })
        {
            r.play (2.0, sine (997.0, db));
            const auto hint = r.view->hintFor (&r.view->vuMeter);
            check ("U32 a sine of " + String (db, 0) + " dBFS: '" + hint.upToFirstOccurrenceOf (" (", false, false) + "'", reading (hint), vu, 0.05f, 1);
        }
        check ("U32 ... the needle at its stop", r.view->vuMeter.getAngleDeg (0), needleDeg (1.04f), 0.01f, 1);
    }
    {
        // ... and the needle's own: speech-like sound with pauses, blocks of 256
        Rig r (256, [] (KohakuAudioProcessor& p) { p.apvts.getParameter (pid::compThresh)->setValueNotifyingHost (0.2f); });
        Random rng (11);
        double ph = 0.0;
        auto speech = [&] (int64 i)
        {
            const double t = (double) i / Rig::sr, syllable = std::pow (0.5 - 0.5 * std::cos (MathConstants<double>::twoPi * 3.7 * t), 2.0);
            ph += MathConstants<double>::twoPi * (170.0 + 40.0 * std::sin (2.1 * t)) / Rig::sr;
            const bool pause = std::fmod (t, 2.5) > 1.9;
            return (float) ((pause ? 0.002 : 0.35 * syllable) * (std::sin (ph) + 0.6 * std::sin (2.0 * ph) + 0.4 * std::sin (3.0 * ph) + 0.3 * (rng.nextDouble() - 0.5)));
        };
        float vuOff = 0.0f, grOff = 0.0f, vuStep = 0.0f, last = -100.0f;
        int vuTicks = 0, grTicks = 0;
        r.play (12.0, speech, [&] (double)
        {
            const float x = r.view->vuMeter.getNeedle (0), needle = x > 0.0f ? 3.0f + 20.0f * std::log10 (x) : -100.0f;
            const auto hint = r.view->hintFor (&r.view->vuMeter);
            const float number = hint.contains (ko (u8"아래")) ? -100.0f : reading (hint);
            if (needle > -19.9f && needle < 3.0f)
            {
                ++vuTicks;
                vuOff = jmax (vuOff, std::abs (number - needle));
                if (last > -19.9f && number > -19.9f)
                    vuStep = jmax (vuStep, std::abs (number - last));
            }
            last = number;
            const float g = 2.0f * (std::pow (11.0f, r.view->grMeter.getNeedle (0)) - 1.0f);
            if (g > 0.0f && g < 20.0f)
            {
                ++grTicks;
                grOff = jmax (grOff, std::abs (reading (r.view->hintFor (&r.view->grMeter)) - g));
            }
        });
        check1 ("U32 speech: the OUT number against its needle, " + String (vuTicks) + " ticks: at most " + String (vuOff, 2) + " dB apart (0.3; largest change from tick to tick " + String (vuStep, 1) + " dB)",
                vuTicks > 300 && vuOff <= 0.3f);
        check1 ("U32 speech: the GR number against its needle, " + String (grTicks) + " ticks: at most " + String (grOff, 2) + " dB apart (0.3)", grTicks > 300 && grOff <= 0.3f);
    }
    {
        // the same for a reduction the scale has no room for (20 dB)
        Rig r (512, [] (KohakuAudioProcessor& p)
        {
            p.apvts.getParameter (pid::compThresh)->setValueNotifyingHost (0.0f);
            p.apvts.getParameter (pid::compRatio)->setValueNotifyingHost (1.0f);
        });
        r.play (4.0, sine (997.0, 0.0));
        const float gr = jmax (r.proc->grDb[0].load(), r.proc->grDb[1].load());
        const auto hint = r.view->hintFor (&r.view->grMeter);
        check1 ("U32 " + String (gr, 1) + " dB of reduction: '" + hint + "', the needle at its stop (" + String (r.view->grMeter.getAngleDeg (0), 1) + " deg)",
                gr > 21.0f && std::abs (reading (hint) - gr) <= 0.15f && std::abs (r.view->grMeter.getAngleDeg (0) - needleDeg (1.04f)) < 0.01f);
    }
    {
        // audio that arrives in bursts further apart than the displays wait for before they go to rest
        for (int blk : { 16384, 48000 })
        {
            Rig r (blk, [] (KohakuAudioProcessor& p) { p.apvts.getParameter (pid::compThresh)->setValueNotifyingHost (0.1f); });
            const auto tone = sine (440.0, -12.0);
            r.play (7.0, tone);
            float lo[2] { 1000.0f, 1000.0f }, hi[2] { -1000.0f, -1000.0f };
            r.play (6.0, tone, [&] (double)
            {
                int k = 0;
                for (auto* m : { &r.view->grMeter, &r.view->vuMeter })
                {
                    lo[k] = jmin (lo[k], m->getAngleDeg (0));
                    hi[k] = jmax (hi[k], m->getAngleDeg (0));
                    ++k;
                }
            });
            const String nm = "U32 a steady tone, a block every " + String (roundToInt (1000.0 * blk / Rig::sr)) + " ms: ";
            check1 (nm + "the GR needle stays at " + String (hi[0], 1) + " deg (swing " + String (hi[0] - lo[0], 2) + ")", hi[0] > -30.0f && hi[0] - lo[0] <= 1.0f);
            check1 (nm + "the VU needle at " + String (hi[1], 1) + " deg (swing " + String (hi[1] - lo[1], 2) + ")", hi[1] > -30.0f && hi[1] - lo[1] <= 1.0f);
            // ... and it still rests once nothing comes any more
            for (int k = 0; k < 60 * 5; ++k)
                r.view->tick (r.nowMs += 1000.0 / 60.0);
            check1 (nm + "stopped for 5 s: both at rest", r.view->grMeter.getNeedle (0) == 0.0f && r.view->vuMeter.getNeedle (0) == 0.0f);
        }
        // after a pause the ordinary quarter of a second counts again
        Rig r (512);
        const auto tone = sine (440.0, -12.0);
        r.play (1.0, tone);
        for (int k = 0; k < 60 * 3; ++k)
            r.view->tick (r.nowMs += 1000.0 / 60.0);
        r.pos = (int64) ((r.nowMs - 1000.0) * Rig::sr / 1000.0);
        r.play (1.0, tone);
        const float playing = r.view->vuMeter.getNeedle (0);
        for (int k = 0; k < 60; ++k)
            r.view->tick (r.nowMs += 1000.0 / 60.0);
        check1 ("U32 played, 3 s of nothing, played, 1 s of nothing: the needle down from " + String (playing, 2) + " to " + String (r.view->vuMeter.getNeedle (0), 3),
                playing > 0.3f && r.view->vuMeter.getNeedle (0) < 0.02f);
    }
    {
        // OVER says what the output does, bypassed or not
        Rig r (512, [] (KohakuAudioProcessor& p) { p.apvts.getParameter (pid::bypass)->setValueNotifyingHost (1.0f); });
        r.play (0.3, sine (997.0, -1.0));
        check ("U32 bypassed, a peak of -1 dBFS: OVER dark", r.view->overLamp.getTarget(), 0.0f, 0.0f, 0);
        r.play (0.3, sine (997.0, 3.0));
        check ("U32 bypassed, the output over 0 dBFS: OVER lit", r.view->overLamp.getTarget(), 1.0f, 0.0f, 0);
        theme.setView (ViewId::Simple);
        r.play (0.1, sine (997.0, 3.0));
        checkText ("U32 ... and Simple says so under the lamp", r.view->words[kOverWords]->getText(), ko (u8"0 dBFS에 닿음"));
        theme.setView (ViewId::Full);
        // a sample that is a number but no sound (something broken in front of the plug-in): the needle comes back from it
        r.play (0.2, [] (int64) { return 1.0e38f; });
        r.play (4.0, sine (997.0, -18.0));
        check ("U32 ... samples of 1e38 for 0.2 s, then -18 dBFS: '" + r.view->hintFor (&r.view->vuMeter) + "'", reading (r.view->hintFor (&r.view->vuMeter)), 0.0f, 0.15f, 1);
        check ("U32 ... and its needle at 0 VU", r.view->vuMeter.getAngleDeg (0), needleDeg (vuProportion (0.0f)), 0.5f, 1);
    }

    // ================================================================ U33 whatever is engraved has a hint
    say ("the hints:");
    for (auto id : { ViewId::Full, ViewId::Simple })
    {
        theme.setView (id);
        Rig r;
        auto& v = *r.view;
        const String where = String ("U33 ") + viewName (id) + ": ";
        StringArray none;
        int visible = 0;
        for (auto* c : v.getChildren())
        {
            if (! c->isVisible() || c == &v.hintLabel || c == &v.versionLabel)
                continue;
            ++visible;
            if (v.hintFor (c) == v.defaultHint())
                none.add (c->getName().isNotEmpty() ? c->getName() : String (typeid (*c).name()));
        }
        check1 (where + "each of the " + String (visible) + " parts one can point at has a hint" + (none.isEmpty() ? String() : ", but not " + none.joinIntoString (", ")), none.isEmpty() && visible > 20);

        Image img (Image::RGB, geo::kWidth, geo::kHeight, true);
        {
            Graphics g (img);
            drawFaceplate (g, pal(), id);
        }
        int texts = 0;
        StringArray wrong;
        for (const auto& rec : engraveLog())
        {
            if (rec.group == "title")
                continue;
            ++texts;
            const auto at = rec.ink.getCentre();
            const auto hint = v.hintAt (at);
            const bool named = rec.group == "caption" || rec.group == "lamp" || rec.group == "section" || rec.group == "master" || rec.group == "switch";
            bool ok = hint != v.defaultHint();
            if (named && rec.text != "FAST" && rec.text != "SLOW")
                ok = ok && (hint.startsWith (rec.text) || (rec.text == "RECOVERY" && hint.startsWith ("A1")) || (rec.text == "IN" && hint.upToFirstOccurrenceOf (ko (u8" —"), false, false).endsWith ("IN")));
            if (rec.group == "grFace")
                ok = hint.startsWith ("GR ");
            if (rec.group == "outFace")
                ok = hint.startsWith ("OUT ");
            if (! ok)
                wrong.add (rec.text + " (" + rec.group + ")");
        }
        check1 (where + "the mouse over each of the " + String (texts) + " engraved words and numbers: the hint of its control"
                    + (wrong.isEmpty() ? String() : "; " + String (wrong.size()) + " without: " + wrong.joinIntoString (", ").substring (0, 200)), wrong.isEmpty() && texts > 40);
        // the same through the mouse itself
        const auto name = placeStepped (kThreshKnob, id).isIdentity() ? Point<float> (geo::kThreshX, geo::kKnobY + geo::kNameDy)
                                                                     : Point<float> (geo::kThreshX, geo::kKnobY + geo::kNameDy).transformedBy (placeStepped (kThreshKnob, id));
        r.mouse (v, name, 0);
        v.tick (r.nowMs += 16.7);
        check1 (where + "the mouse on the name THRESHOLD: '" + v.hintLabel.getText().substring (0, 24) + "'", v.hintLabel.getText().startsWith ("THRESHOLD "));
        r.mouse (v, { 600.0f, 3.0f }, 0);
        v.tick (r.nowMs += 16.7);
        checkText (where + "... on the empty panel: what the bar says by itself", v.hintLabel.getText(), v.defaultHint());
    }
    // ... and it fits, also in a font 12 % wider (another system's)
    for (float stretch : { 1.0f, 1.12f })
    {
        setFontStretchForTesting (stretch);
        StringArray hints;
        for (auto id : { ViewId::Full, ViewId::Simple })
        {
            theme.setView (id);
            for (bool on : { true, false })
            {
                Rig r (512, [on] (KohakuAudioProcessor& p)
                {
                    for (const auto& s : { pid::compIn, pid::sat, pid::link })
                        p.apvts.getParameter (s)->setValueNotifyingHost (on ? 1.0f : 0.0f);
                    p.apvts.getParameter (pid::limIn)->setValueNotifyingHost (on ? 1.0f : 0.0f);
                    for (const auto& s : { pid::compRecovery, pid::limRecovery, pid::compAttack, pid::limAttack, pid::limLevel })
                        p.apvts.getParameter (s)->setValueNotifyingHost (on ? 0.0f : 1.0f);
                });
                r.view->tick (r.nowMs += 16.7);
                hints.add (r.view->defaultHint());
                for (auto* c : r.view->getChildren())
                    hints.addIfNotAlreadyThere (r.view->hintFor (c));
                r.click (r.view->bButton, centreOf (r.view->bButton));
                hints.addIfNotAlreadyThere (r.view->hintFor (&r.view->copyButton));
            }
        }
        Rig r;
        StringArray cut;
        float widest = 0.0f;
        for (const auto& h : hints)
            for (bool mac : { false, true })
            {
                const auto t = keyNames (h, mac);
                r.view->showHint (t);
                const float w = textWidth (r.view->hintLabel.getFont(), t);
                widest = jmax (widest, w);
                if (w > (float) r.view->hintLabel.getWidth())
                    cut.add (t);
            }
        check1 ("U34 letters " + String (roundToInt (100.0f * stretch)) + " % wide: " + String (hints.size()) + " hints, the widest " + String (roundToInt (widest)) + " px: all of them whole in the bar"
                    + (cut.isEmpty() ? String() : ", but not: " + cut.joinIntoString (" | ")), cut.isEmpty() && hints.size() > 40);
    }
    setFontStretchForTesting (1.0f);
    {
        theme.setView (ViewId::Full);
        Rig r;
        checkText ("U34 Copy to B", r.view->hintFor (&r.view->copyButton), ko (u8"Copy to B — 지금 설정을 B에 그대로 복사합니다 (Undo로 되돌릴 수 있습니다)"));
        r.click (r.view->bButton, centreOf (r.view->bButton));
        checkText ("U34 Copy to A", r.view->hintFor (&r.view->copyButton), ko (u8"Copy to A — 지금 설정을 A에 그대로 복사합니다 (Undo로 되돌릴 수 있습니다)"));
    }

    // ================================================================ U35 never larger than the screen
    say ("the screen:");
    {
        Rectangle<int> mouseScreen (0, 0, 2560, 1400), windowScreen = mouseScreen;
        KohakuAudioProcessorEditor::setScreenForTesting ([&] (bool shown) { return shown ? windowScreen : mouseScreen; });
        auto sizeOf = [] (Rig& r) { return String (r.editor->getWidth()) + " x " + String (r.editor->getHeight()); };
        struct Case { const char* name; int w, h; float chosen; const char* want; };
        for (const auto& c : { Case { "2560 x 1400, 200 %", 2560, 1400, 2.0f, "2400 x 1200" }, Case { "1920 x 1040, 200 %", 1920, 1040, 2.0f, "1920 x 960" },
                               Case { "1920 x 1040, 150 %", 1920, 1040, 1.5f, "1800 x 900" }, Case { "1366 x 728, 125 %", 1366, 728, 1.25f, "1296 x 648" },
                               Case { "1366 x 728, 100 %", 1366, 728, 1.0f, "1200 x 600" }, Case { "1280 x 680, 100 %", 1280, 680, 1.0f, "1200 x 600" },
                               Case { "1024 x 728, 100 %", 1024, 728, 1.0f, "1024 x 512" }, Case { "no screen known, 200 %", 0, 0, 2.0f, "2400 x 1200" } })
        {
            mouseScreen = windowScreen = { 0, 0, c.w, c.h };
            theme.setScale (c.chosen);
            Rig r;
            checkText (String ("U35 room for ") + c.name + ": the window opens at", sizeOf (r), c.want);
            check ("U35 ... the choice stays", theme.getScale(), c.chosen, 0.0f, 2);
        }
        // the switch from one screen to another; the menu and the gear's hint say what is going on
        mouseScreen = windowScreen = { 0, 0, 1920, 1040 };
        theme.setScale (2.0f);
        {
            Rig r;
            String ticked;
            auto menu = r.view->createSettingsMenu();
            for (PopupMenu::MenuItemIterator it (menu); it.next();)
                if (it.getItem().isTicked && it.getItem().text.contains ("%"))
                    ticked = it.getItem().text;
            checkText ("U35 the menu: 200 % stays ticked and says what fits", ticked, ko (u8"200 % (화면에 맞춰 160 %)"));
            checkText ("U35 the gear's hint", r.view->hintFor (&r.view->gearButton), ko (u8"설정(톱니) — 테마, 화면 배율. 고른 200 %는 이 화면보다 커서 160 %로 보입니다"));
            theme.setScale (1.0f);
            checkText ("U35 100 % picked: that size", sizeOf (r), "1200 x 600");
            check1 ("U35 ... the gear's hint is the usual one", r.view->hintFor (&r.view->gearButton).startsWith (ko (u8"설정(톱니) — 테마 Sakura / Dark, 화면 배율 75 ~ 200 %")));
            theme.setScale (2.0f);
            checkText ("U35 200 % picked in the open window: what fits", sizeOf (r), "1920 x 960");
        }
        // the mouse on one screen, the host's window on another: the window's counts as soon as it is there
        mouseScreen = { 0, 0, 2560, 1400 };
        windowScreen = { 0, 0, 1366, 728 };
        {
            Rig r;
            checkText ("U35 opened on the smaller of two screens", sizeOf (r), "1296 x 648");
        }
        windowScreen = { 0, 0, 2560, 1400 };
        {
            Rig r;
            checkText ("U35 opened on the larger again: the chosen size", sizeOf (r), "2400 x 1200");
        }
        KohakuAudioProcessorEditor::setScreenForTesting ([] (bool) { return Rectangle<int>(); });
        theme.setScale (1.0f);
    }

    // ================================================================ U36 a settings file with nonsense in it
    {
        const auto file = ThemeManager::getSettingsFile();
        const auto good = file.loadFileAsString();
        int wrong = 0;
        for (const char* s : { "nan", "inf", "-inf", "1e30", "-1", "0", "", "abc", "1.6", "100" })
        {
            file.replaceWithText (String ("<?xml version=\"1.0\"?><PROPERTIES><VALUE name=\"theme\" val=\"Dark\"/><VALUE name=\"scale\" val=\"") + s + "\"/></PROPERTIES>");
            if (ThemeManager::loadSavedScale() != 1.0f || ThemeManager::loadSaved() != ThemeId::Dark)
                ++wrong;
        }
        check1 ("U36 a saved scale of nan, inf, 1e30, -1, 0, nothing, abc, 1.6, 100: 100 %, the rest of the file counts", wrong == 0);
        file.replaceWithText (good);
        theme.syncWithFile();
        theme.setScale (1.0f);
        theme.setView (ViewId::Simple);
    }

    // ================================================================ U37 the middle of a capital letter is the middle of its line (on a Mac)
    for (bool bold : { false, true })
    {
        // where the middle of an "H" lies in a large box (JUCE draws a line at a whole pixel), above (-) or below the
        // middle of the box, in ems
        static constexpr int box = 400;
        auto middle = [] (const Font& font)
        {
            Image img (Image::RGB, box, box, true, SoftwareImageType());
            {
                Graphics g (img);
                g.setColour (Colours::white);
                g.setFont (font);
                g.drawText ("H", img.getBounds(), Justification::centred, false);
            }
            const Image::BitmapData d (img, Image::BitmapData::readOnly);
            int top = box, bottom = 0;
            for (int y = 0; y < box; ++y)
                for (int x = 0; x < box; ++x)
                    if (d.getPixelColour (x, y).getRed() > 128)
                    {
                        top = jmin (top, y);
                        bottom = jmax (bottom, y + 1);
                    }
            return 0.5f * (float) (top + bottom - box) / font.getHeightInPoints();
        };
        const auto options = FontOptions (uiTypefaceName(), 0.8f * (float) box, bold ? Font::bold : Font::plain);
        const Font plain (options), centred (centredOnCapitals (options)), used (uiFont (0.8f * (float) box, bold));
        const String label = String ("U37 ") + (bold ? "bold" : "plain");
        check (label + ": the middle of a capital letter against the middle of its line, centred (in ems; as the font comes: " + String (middle (plain), 3) + ")", middle (centred), 0.0f, 0.012f);
        check (label + " ... the letters keep their size", centred.getHeightInPoints(), plain.getHeightInPoints(), 0.01f, 2);
        // the Mac's font has its capitals about 0.03 em above the baseline (as measured there)
        const Font raised (centredOnCapitals (options, { 0.0f, -0.735f, 0.6f, 0.705f }));
        check (label + " ... a capital from 0.030 to 0.735 em above the baseline: its middle above the line's lower edge as far as below the upper one",
               raised.getAscentInPoints() / raised.getHeightInPoints() - 0.3825f, raised.getDescentInPoints() / raised.getHeightInPoints() + 0.3825f, 0.001f, 4);
       #if JUCE_MAC
        check (label + " ... the window's font on a Mac", middle (used), 0.0f, 0.012f);
       #else
        check (label + " ... the window's font on Windows is the system's as it comes", used.getAscent(), plain.getAscent(), 0.0f, 2);
       #endif
    }
    return fails;
}
