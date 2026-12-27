#pragma once

#include <functional>

#include <juce_audio_processors/juce_audio_processors.h>

#include "Faceplate.h"

namespace kohaku
{

/** Repaints a moving part of the panel and counts it (the UI test checks that nothing is redrawn at rest). */
void redraw (juce::Component&);
int getRedrawCount() noexcept;

/** Ctrl, Cmd or Shift is down: finer movement, on every control and on both systems. */
bool isFine (const juce::ModifierKeys&) noexcept;

//==============================================================================
/** A knob with detents: THRESHOLD, RATIO, RECOVERY, GAIN, LEVEL. Click a number or a dot = that position; drag
    up or right = more (one position per few pixels); wheel = one position per notch (the parts of a notch a
    touchpad or a fine wheel sends add up); double-click the cap = the default; Ctrl, Cmd or Shift + drag = slower.
    Only the left mouse button does anything, and the wheel does nothing while a button is down (this and the other
    controls). The numbers by it are engraved on the panel; this draws the cap and the dots. */
class SteppedKnob : public juce::Component
{
public:
    SteppedKnob (juce::AudioProcessorValueTreeState&, int knob);
    ~SteppedKnob() override;

    void paint (juce::Graphics&) override;
    bool hitTest (int x, int y) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    void tick (float dtSeconds);
    void setAnimationForTesting (bool shouldAnimate);

    int getIndex() const noexcept { return index; }
    int getNumPositions() const noexcept { return n; }
    int getKnob() const noexcept { return knob; }
    bool isHeld() const noexcept { return held; }         // the mouse button went down on it and is still down
    float getShownAngleDeg() const noexcept { return shownDeg; }
    juce::RangedAudioParameter* getParameter() const noexcept { return param; }
    /** In this component's coordinates. */
    juce::Point<float> capCentre() const;
    juce::Point<float> labelCentre (int k) const;
    juce::Point<float> dotCentre (int position) const;
    /** Logical pixels of drag per position: 160 / (n - 1), at least 12, at most 24. */
    static float pixelsPerStep (int numPositions) noexcept;
    /** Where this knob goes in the view: around all of its click areas. */
    static juce::Rectangle<int> boundsFor (int knob);

    std::function<void()> onEdited;       // after every edit that ended (the editor updates Undo / Redo at once)

    static constexpr float kSmoothWheelStep = 0.25f;
    static constexpr float kFineDrag = 1.0f / 3.0f;       // Ctrl, Cmd or Shift + drag: three times as far for a position

private:
    enum class Hit { none, cap, label, dot };
    Hit hitAt (juce::Point<float>, int& which) const;
    void setIndexAsCompleteGesture (int);
    void shown (float value);

    juce::RangedAudioParameter* param = nullptr;
    int knob = 0, n = 2, index = 0, downIndex = 0;
    float shownDeg = 0.0f, speedDegPerS = 0.0f;
    bool animate = true, moved = false, gestureOpen = false, held = false;
    juce::Point<float> lastPos;           // of the mouse, during a drag
    float travel = 0.0f;                  // ... and how far it has gone up and right
    float wheelSum = 0.0f;                // trackpad (macOS)
    int wheelUnits = 0;                   // Windows: messages smaller than a notch, in WHEEL_DELTA units (120 = a notch)
    juce::int64 lastWheelMs = 0;
    juce::ParameterAttachment attachment;
};

//==============================================================================
/** DRIVE, MIX, OUTPUT: an amber cap that turns 270 degrees. Drag, wheel (its small messages add up), with Ctrl, Cmd
    or Shift = fine, double-click = the default. The scale is engraved on the panel. */
class ContinuousKnob : public juce::Slider
{
public:
    ContinuousKnob (juce::AudioProcessorValueTreeState&, int knob);
    ~ContinuousKnob() override;

    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    juce::RangedAudioParameter* getParameter() const noexcept { return param; }
    bool isHeld() const noexcept { return held; }
    static constexpr float kFineDrag = 0.1f;      // Ctrl, Cmd or Shift: a tenth of the movement
    static constexpr double kWheelTravel = 0.15;  // of the knob's travel for a wheel delta of 1 (a notch on Windows: 0.234)
    /** Whose wheel it is: a Mac marks what comes from a touchpad, on Windows a notch is known by its size. (The window test
        tries both.) */
   #if JUCE_MAC
    static inline bool macWheel = true;
   #else
    static inline bool macWheel = false;
   #endif
    /** Angle of the pointer now, radians clockwise from 12 o'clock (7 o'clock = 1.25 pi). */
    float getPointerAngle();
    static juce::Rectangle<int> boundsFor (int knob);

    std::function<void()> onEdited;

private:
    juce::RangedAudioParameter* param = nullptr;
    bool dragging = false, held = false;
    juce::Point<float> downPos, lastPos, fedPos;  // the mouse (at the press, last), and the position the slider is handed instead
    double downProportion = 0.0;                  // where the knob was at the press
    double wheelAt = 0.0, wheelLeft = 0.0;        // where the wheel has turned it to (between two steps too), and the value it left
    juce::int64 lastWheelMs = -1000000;
    std::unique_ptr<juce::SliderParameterAttachment> attachment;
};

//==============================================================================
/** The value under a knob; double-click to type one (Enter = apply, Esc = cancel). Text with no value in it
    changes nothing. */
class ValueWell : public juce::Label
{
public:
    ValueWell (juce::AudioProcessorValueTreeState&, const juce::String& paramID);
    void paint (juce::Graphics&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void applyThemeColours();
    /** The size of the text, also of one being typed. */
    void setTextHeight (float);
    juce::RangedAudioParameter* getParameter() const noexcept { return param; }
    /** Shows the parameter's value; not while one is being typed (that would close the box and lose what is typed):
        then the editor's next tick after the typing does it (refreshIfStale). */
    void refresh();
    void refreshIfStale() { if (stale && ! isBeingEdited()) refresh(); }

    std::function<void()> onEdited;

private:
    juce::RangedAudioParameter* param = nullptr;
    bool stale = false;
    juce::ParameterAttachment attachment;
};

//==============================================================================
/** A bat-handle lever: IN, ATTACK (FAST up / SLOW down), LINK, the master IN (up = in circuit = Bypass off), SAT.
    A click (released over it) flips it; on an ATTACK lever a click on FAST or SLOW goes to that side. */
class Lever : public juce::Component
{
public:
    Lever (juce::AudioProcessorValueTreeState&, int lever);
    ~Lever() override = default;

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;

    bool isUp() const noexcept { return up; }
    int getLever() const noexcept { return lever; }
    juce::RangedAudioParameter* getParameter() const noexcept { return param; }
    /** Shown greyed, its lamp off (LINK on a mono track); it still works. */
    void setInactive (bool);
    bool isInactive() const noexcept { return inactive; }
    /** The lamp beside an on / off lever: lit while the lever is up and active. */
    bool isLampLit() const noexcept { return ! leverSpec (lever).twoWay && up && ! inactive; }
    /** In this component's coordinates. */
    juce::Point<float> leverCentre() const;
    juce::Point<float> labelCentre (bool fast) const;
    static juce::Rectangle<int> boundsFor (int lever);

    std::function<void()> onEdited;

private:
    void shown (float value);

    juce::RangedAudioParameter* param = nullptr;
    int lever = 0;
    bool up = true, inactive = false, pressed = false;
    juce::ParameterAttachment attachment;
};

//==============================================================================
/** A status lamp: COMPRESS, LIMIT, HEAT, OVER. Rises in 30 ms, falls in 400 ms. */
class Lamp : public juce::Component
{
public:
    Lamp (float radius, int colourIndex);   // colour: 0 = lampOn, 1 = heat, 2 = red
    void paint (juce::Graphics&) override;
    bool hitTest (int x, int y) override;    // the lens and its rim (the glow around it is not a target)
    float getLensRadius() const noexcept { return radius + 2.0f; }
    void setTarget (float t) noexcept { target = juce::jlimit (0.0f, 1.0f, t); }
    void tick (float dtSeconds);
    float getBrightness() const noexcept { return brightness; }
    float getTarget() const noexcept { return target; }
    void setBrightnessForTesting (float b) { brightness = target = b; repaint(); }

    /** Section lamps: dark below 0.3 dB, then from a glow (0.25) to full at 6 dB. */
    static float sectionTarget (float grDb) noexcept;
    /** HEAT: from -60 dB (dark) to -20 dB (full). */
    static float heatTarget (float heatDb) noexcept;

private:
    float radius = 6.0f, brightness = 0.0f, target = 0.0f;
    int colourIndex = 0;
};

//==============================================================================
/** The needles of a meter (the face is engraved on the panel). Second order needle: overshoots 1.5 %, the VU
    reaches 99 % in 300 ms, the gain reduction needle in 100 ms. */
class NeedleMeter : public juce::Component
{
public:
    explicit NeedleMeter (bool gainReduction);
    void paint (juce::Graphics&) override;
    /** Height of the L and R by the two needles, in the meter's own pixels. */
    void setLegendHeight (float);

    /** Targets as proportions of the scale; two = the gain reduction meter with one needle per channel. */
    void setTargets (float u0, float u1, bool two);
    static constexpr float kFarPast = 1000.0f;       // of the scale: the most a needle is sent to (+63 VU)
    void tick (float dtSeconds);
    void snapForTesting();

    float getNeedle (int k) const noexcept { return x[k]; }
    float getAngleDeg (int k) const noexcept;
    bool hasTwoNeedles() const noexcept { return twoNeedles; }
    bool isGainReduction() const noexcept { return gr; }

    static constexpr float kZeta = 0.8007f, kOmegaVu = 13.126f, kOmegaGr = 39.377f;

private:
    bool gr = true, twoNeedles = false;
    float x[2] {}, v[2] {}, u[2] {};
    float shownDeg[2] { -50.0f, -50.0f };
    float legendHeight = 17.3f;
};

//==============================================================================
/** The plain words under a control in the Simple view. Not engraved on the panel: they change when the control has
    nothing to do (its section is switched off). The mouse over them is over the control, for the hint bar. */
class Words : public juce::Component
{
public:
    explicit Words (juce::Component& c) : control (c) {}
    void paint (juce::Graphics&) override;
    /** warn: in red. */
    void setText (const juce::String&, bool warn = false);
    const juce::String& getText() const noexcept { return text; }
    juce::Component& getControl() const noexcept { return control; }

private:
    juce::Component& control;
    juce::String text;
    bool warning = false;
};

/** Greyed: the control has nothing to do right now (it still works). Its text stays readable. */
constexpr float kGreyed = 0.62f;

/** A button of the header: the left mouse button presses it, the others do nothing. */
class PanelButton : public juce::TextButton
{
public:
    using juce::TextButton::TextButton;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;

private:
    bool pressed = false;
};

/** Settings (gear) button: theme and UI scale. */
class GearButton : public juce::Button
{
public:
    GearButton() : juce::Button ("Settings") {}
    void paintButton (juce::Graphics&, bool isMouseOver, bool isButtonDown) override;
};

} // namespace kohaku
