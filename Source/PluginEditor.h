#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "PluginProcessor.h"
#include "Widgets.h"

namespace kohaku
{

/** Everything inside the plug-in window, at its design size of 1200 x 600 (the editor scales this as a whole for
    the UI scale setting). The fixed parts of the panel are drawn once into an image; only what moves (caps,
    dots, levers, lamps, needles, value wells, buttons, the hint bar) is a component. */
class MainView : public juce::Component,
                 private juce::Timer,
                 private juce::ChangeListener
{
public:
    explicit MainView (KohakuAudioProcessor&);
    ~MainView() override;

    void paint (juce::Graphics&) override;

    // settings menu: public so the UI test can build and answer it without opening a window
    juce::PopupMenu createSettingsMenu();
    void settingsMenuChosen (int);
    juce::String hintFor (juce::Component*) const;
    static juce::String defaultHint();
    /** The UI test drives the displays with its own clock instead of the 60 Hz timer. */
    void useManualClockForTesting() { stopTimer(); }
    void tick (double nowMs);
    void refreshButtons();
    void updateHint();

    juce::OwnedArray<SteppedKnob> stepped;        // StepKnob order
    juce::OwnedArray<ContinuousKnob> continuous;  // ContKnob order
    juce::OwnedArray<ValueWell> wells;            // the stepped knobs' (StepKnob order), then DRIVE, MIX, OUTPUT
    juce::OwnedArray<Lever> levers;               // LeverId order
    Lamp compLamp { geo::kSectionLampR, 0 }, limLamp { geo::kSectionLampR, 2 }, heatLamp { geo::kLampR, 1 }, overLamp { geo::kLampR, 2 };
    NeedleMeter grMeter { true }, vuMeter { false };
    juce::TextButton aButton { "A" }, bButton { "B" }, copyButton { "Copy to B" }, undoButton { "Undo" }, redoButton { "Redo" };
    GearButton gearButton;
    juce::Label hintLabel, versionLabel;
    std::function<void (float)> onScaleChanged;

    ValueWell& wellFor (int stepKnob) { return *wells[stepKnob]; }
    ValueWell& continuousWell (int contKnob) { return *wells[kNumStepKnobs + contKnob]; }
    /** The latest readings the displays were given (the hint bar shows them). */
    float getShownGr (int c) const noexcept { return shownGr[c]; }
    float getShownVu() const noexcept { return shownVu; }

    static constexpr float kVuScale = 8.83324f;   // (pi / 2) 10^(15 / 20): a -18 dBFS sine's mean |x| reads 0 VU

private:
    void timerCallback() override;
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void applyTheme();
    void layout();

    KohakuAudioProcessor& proc;
    juce::SharedResourcePointer<ThemeManager> theme;

    juce::Image plate;                           // the fixed parts of the panel, at the resolution it is shown in
    float plateScale = 0.0f;
    ThemeId plateTheme = ThemeId::Sakura;

    juce::uint32 lastBlocks = 0;
    double lastFreshMs = -1.0e9, lastTickMs = 0.0, overUntilMs = -1.0e9;
    int ticks = 0;
    float lastScale = 0.0f;
    float shownGr[2] {}, shownComp = 0.0f, shownLim = 0.0f, shownVu = -100.0f;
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
    void applyScale (float scale);

private:
    juce::SharedResourcePointer<kohaku::ThemeManager> theme;   // before lnf: loads the saved theme first
    kohaku::KohakuLookAndFeel lnf;
    kohaku::MainView view;
    float scale = 1.0f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (KohakuAudioProcessorEditor)
};
