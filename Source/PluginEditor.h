#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "PluginProcessor.h"
#include "Widgets.h"

namespace kohaku
{

/** Everything inside the plug-in window, at its design size of 1200 x 600 (the editor scales this as a whole for
    the UI scale setting). The fixed parts of the panel are drawn once into an image; only what moves (caps,
    dots, levers, lamps, needles, value wells, buttons, the hint bar) is a component. Two views of the same size:
    Full is the whole panel; Simple shows six of its knobs, both meters, OVER and the master IN, moved together
    and enlarged, with a few plain words under each. */
class MainView : public juce::Component,
                 private juce::Timer,
                 private juce::ChangeListener
{
public:
    explicit MainView (KohakuAudioProcessor&);
    ~MainView() override;

    void paint (juce::Graphics&) override;
    void mouseEnter (const juce::MouseEvent& e) override { mouseAt = e.position; }
    void mouseMove (const juce::MouseEvent& e) override { mouseAt = e.position; }

    // settings menu: public so the UI test can build and answer it without opening a window
    juce::PopupMenu createSettingsMenu();
    void settingsMenuChosen (int);
    juce::String hintFor (juce::Component*) const;
    /** With the mouse at p. */
    juce::String hintAt (juce::Point<float> p);
    /** Nothing under the mouse: Simple says what the plug-in is for, Full where the explanations are. */
    juce::String defaultHint() const;
    /** The UI test drives the displays with its own clock instead of the 60 Hz timer. */
    void useManualClockForTesting() { stopTimer(); }
    void tick (double nowMs);
    void refreshButtons();
    void updateHint();
    void showHint (const juce::String& text);

    juce::OwnedArray<SteppedKnob> stepped;        // StepKnob order
    juce::OwnedArray<ContinuousKnob> continuous;  // ContKnob order
    juce::OwnedArray<ValueWell> wells;            // the stepped knobs' (StepKnob order), then DRIVE, MIX, OUTPUT
    juce::OwnedArray<Lever> levers;               // LeverId order
    juce::OwnedArray<Words> words;                // SimpleWords order
    Lamp compLamp { geo::kSectionLampR, 0 }, limLamp { geo::kSectionLampR, 2 }, heatLamp { geo::kLampR, 1 }, overLamp { geo::kLampR, 2 };
    NeedleMeter grMeter { true }, vuMeter { false };
    PanelButton aButton { "A" }, bButton { "B" }, copyButton { "Copy to B" }, undoButton { "Undo" }, redoButton { "Redo" };
    PanelButton simpleButton { "Simple" }, fullButton { "Full" };         // the two halves of the view switch
    GearButton gearButton;
    juce::Label hintLabel, versionLabel;
    std::function<void()> onScaleChanged;        // the editor chooses its size: another scale was picked,
    std::function<void()> onShown;               // ... or the window is on a screen for the first time
    /** The scale the window is shown at: less than the chosen one on a screen too small for that. */
    void setShownScale (float s) noexcept { shownScale = s; }

    ValueWell& wellFor (int stepKnob) { return *wells[stepKnob]; }
    ValueWell& continuousWell (int contKnob) { return *wells[kNumStepKnobs + contKnob]; }
    /** What the needles read just now, also past the ends of their scales (the hint bar shows it). */
    float getShownGr (int c) const noexcept { return shownGr[c]; }
    float getShownVu() const noexcept { return shownVu; }

    ViewId getShownView() const noexcept { return view; }
    /** What only Full shows, is not at its default and has an effect right now, each as "NAME value". Simple counts
        them on the switch and lists them in the hint bar: nothing works unseen. */
    juce::StringArray hiddenSettings() const;

    static constexpr float kVuScale = 8.83324f;   // (pi / 2) 10^(15 / 20): a -18 dBFS sine's mean |x| reads 0 VU

private:
    void timerCallback() override;
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void applyTheme();
    void applyView();
    void layout();
    void refreshStates();
    void refreshHidden();
    bool isAnyKnobHeld() const;
    bool isShownSmaller() const;
    /** The control that a name, a number or a frame on the panel belongs to; nullptr on the bare panel. */
    juce::Component* controlAt (juce::Point<float>) const;

    KohakuAudioProcessor& proc;
    juce::SharedResourcePointer<ThemeManager> theme;

    juce::Image plate;                           // the fixed parts of the panel, at the resolution it is shown in
    float plateScale = 0.0f;
    ThemeId plateTheme = ThemeId::Sakura;
    ViewId plateView = ViewId::Simple;
    ViewId view = ViewId::Simple;                // shown now (the setting: theme->getView())
    juce::StringArray hidden;
    juce::Rectangle<int> hintBox, wideHintBox;
    struct Zone { juce::Rectangle<float> r; juce::Component* control; };
    std::vector<Zone> zones;                     // what is engraved on the panel, and whose it is
    juce::Point<float> mouseAt { -1.0f, -1.0f };

    juce::uint32 lastBlocks = 0;
    double lastFreshMs = -1.0e9, restAfterMs = 0.0, lastTickMs = 0.0, overUntilMs = -1.0e9;
    int ticks = 0;
    float lastScale = 0.0f, shownScale = 1.0f;
    bool wasShown = false, limiting = false;     // limiting: the last reduction was (mostly) the limiter's
    float shownGr[2] {}, shownVu = -100.0f;
};

} // namespace kohaku

class KohakuAudioProcessorEditor : public juce::AudioProcessorEditor
{
public:
    explicit KohakuAudioProcessorEditor (KohakuAudioProcessor&);
    ~KohakuAudioProcessorEditor() override;

    void resized() override;
    void paint (juce::Graphics&) override;
    kohaku::MainView& getView() { return view; }

    /** The scale a window can have on a screen with this room (without its taskbar): the chosen one, or the largest that
        fits. No screen known (empty): the chosen one. */
    static float fittingScale (float chosen, juce::Rectangle<int> screen) noexcept;
    /** The UI test decides about the screen: called with whether the window is on one yet. */
    static void setScreenForTesting (std::function<juce::Rectangle<int> (bool shown)>);

private:
    void fitToScreen();
    juce::Rectangle<int> screenArea() const;

    juce::SharedResourcePointer<kohaku::ThemeManager> theme;   // before lnf: loads the saved theme first
    kohaku::KohakuLookAndFeel lnf;
    kohaku::MainView view;
    float scale = 1.0f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (KohakuAudioProcessorEditor)
};
