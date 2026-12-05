#pragma once

#include <vector>

#include "KohakuLookAndFeel.h"
#include "Parameters.h"

namespace kohaku
{

/** Where everything on the front panel sits, in logical pixels (the editor scales the whole view). */
namespace geo
{
    constexpr int kWidth = 1200, kHeight = 600;
    constexpr float kHintTop = 562.0f, kEar = 40.0f, kLeft = 56.0f, kRight = 1144.0f;
    constexpr float kGrooveY = 270.0f, kGroove1 = 700.0f, kGroove2 = 1028.0f, kGrooveTop = 282.0f, kGrooveBottom = 550.0f;

    // upper tier: SAT, DRIVE, the two meters, MIX, OUTPUT
    constexpr float kUpperY = 152.0f, kSatX = 80.0f, kDriveX = 182.0f, kMixX = 880.0f, kOutputX = 1030.0f;
    constexpr float kSatNameY = 108.0f, kSatLeverY = 158.0f, kSatLampY = 204.0f;
    constexpr float kMeterY = 88.0f, kMeterW = 250.0f, kMeterH = 150.0f, kGrMeterX = 300.0f, kVuMeterX = 566.0f;
    constexpr float kPivotDy = 162.0f;                    // the needles' pivot is below the window's top (outside it)
    constexpr float kArcR = 118.0f, kNeedleLen = 123.0f, kNumberR = 137.0f, kPivotCover = 27.0f, kNeedleMaxDeg = 50.0f;
    constexpr float kFaceInset = 5.0f, kCornerTextDy = 28.0f;
    constexpr float kLampY = 100.0f, kHeatLampX = 284.0f, kOverLampX = 1124.0f, kLampR = 6.0f;

    // lower tier: COMPRESS (four knobs), LIMIT (two), the LINK / IN column
    constexpr float kTitleY = 280.0f, kTitleH = 26.0f;
    constexpr float kKnobY = 379.0f;
    constexpr float kThreshX = 136.0f, kRatioX = 296.0f, kCompRecX = 456.0f, kGainX = 616.0f, kLevelX = 784.0f, kLimRecX = 944.0f;
    constexpr float kToggleY = 522.0f, kCompInX = 216.0f, kCompAttackX = 536.0f, kLimInX = 784.0f, kLimAttackX = 944.0f;
    constexpr float kMasterLeverX = 1074.0f, kMasterLampX = 1108.0f, kLinkY = 372.0f, kInY = 522.0f;
    constexpr float kCompLampX = 670.0f, kLimLampX = 998.0f, kSectionLampY = 293.0f, kSectionLampR = 7.0f;

    // knob units
    constexpr float kCapR = 34.0f, kDriveR = 38.0f, kDotR = 44.0f, kLabelClear = 52.0f, kLabelH = 18.0f;
    constexpr float kWellW = 100.0f, kWellH = 26.0f, kWellDy = 61.0f, kCaptionDy = 91.0f, kCaptionH = 18.0f;
    constexpr float kRotaryHalf = 135.0f;
    constexpr float kRotaryStart = 3.9269908169872414f, kRotaryEnd = 8.6393797973719312f;   // 1.25 pi .. 2.75 pi (7 to 5 o'clock)

    // levers
    constexpr float kLeverLampDx = 32.0f, kLeverHalfW = 12.0f, kLeverHalfH = 26.0f;

    // buttons and the hint bar
    constexpr float kButtonsRight = 1126.0f, kButtonsY = 22.0f, kButtonH = 32.0f, kVersionW = 180.0f;
}

constexpr float kPiF = 3.14159265358979f;
inline float rad (float deg) noexcept { return deg * kPiF / 180.0f; }
/** A point at `radius` from `c`, `angle` radians clockwise from 12 o'clock. */
inline juce::Point<float> polar (juce::Point<float> c, float radius, float angle)
{
    return { c.x + radius * std::sin (angle), c.y - radius * std::cos (angle) };
}

//==============================================================================
/** The six stepped knobs. */
enum StepKnob { kThreshKnob, kRatioKnob, kCompRecKnob, kGainKnob, kLevelKnob, kLimRecKnob, kNumStepKnobs };

struct SteppedSpec
{
    juce::String paramID, caption;
    float x = 0.0f;
    int n = 2, defaultIndex = 0;
    std::vector<int> labelAt;          // the positions that have a number engraved
    juce::StringArray labels;
};
const SteppedSpec& steppedSpec (int knob);
juce::Point<float> steppedCentre (int knob);

/** Angle of position i of n, degrees from 12 o'clock: 40 degrees a step, 270 at most, centred on 12 o'clock. */
float stepAngleDeg (int n, int i) noexcept;
/** Radius at which a label of half size halfW x halfH centred on the ray at angle a (radians) stays outside `clear`. */
float labelRadius (float a, float halfW, float halfH, float clear) noexcept;
/** Box of the k-th engraved label of a stepped knob (logical pixels). */
juce::Rectangle<float> steppedLabelBox (int knob, int k);

/** What a click lands on: a circle (r = width / 2) or a box. */
struct HitShape
{
    juce::Rectangle<float> r;
    bool circle = false;
};
/** The click areas of a stepped knob: its cap (R + 6), its labels (+3 px) and its detent dots (radius 6). */
std::vector<HitShape> steppedHitShapes (int knob);

/** The three continuous knobs. */
enum ContKnob { kDriveKnob, kMixKnob, kOutputKnob, kNumContKnobs };
struct ContinuousSpec
{
    juce::String paramID, caption;
    float x = 0.0f, radius = 34.0f, minV = 0.0f, maxV = 1.0f, tickStep = 1.0f, labelStep = 1.0f;
    bool plusSign = true;
};
const ContinuousSpec& continuousSpec (int knob);
juce::Point<float> continuousCentre (int knob);
/** Pointer angle of a value: -135 .. +135 degrees from 12 o'clock (radians). */
float continuousAngle (int knob, float value) noexcept;

/** Value well under a knob centred at c. */
juce::Rectangle<float> wellBox (juce::Point<float> c);

//==============================================================================
// Levers
enum LeverId { kCompInLever, kCompAttackLever, kLimInLever, kLimAttackLever, kLinkLever, kBypassLever, kSatLever, kNumLevers };
struct LeverSpec
{
    juce::String paramID, caption;
    juce::Point<float> centre;
    bool twoWay = false;               // ATTACK: FAST (up) / SLOW (down), no lamp
    bool inverted = false;             // IN (Bypass): up = the parameter off
    juce::Point<float> lamp;           // on / off levers
};
const LeverSpec& leverSpec (int lever);
/** The FAST (up = true) or SLOW label box of an ATTACK lever. */
juce::Rectangle<float> attackLabelBox (int lever, bool up);

//==============================================================================
// Meters
juce::Rectangle<float> meterWindow (bool gr);
juce::Rectangle<float> meterFace (bool gr);
juce::Point<float> meterPivot (bool gr);
/** Gain reduction meter: proportion of the scale for g dB (logarithmic: 0 .. 20 dB). */
float grProportion (float grDb) noexcept;
/** VU meter: proportion of the scale for a reading in VU (+3 VU = 1). */
float vuProportion (float vu) noexcept;
/** Needle angle in degrees from 12 o'clock for a proportion of the scale. */
float needleDeg (float proportion) noexcept;
/** The L and R legend of the gain reduction meter (two needles). */
juce::Rectangle<float> legendBox (bool right);

//==============================================================================
/** One piece of lettering and the room it has (for the UI test: nothing squeezed, cut off or overlapping). */
struct EngraveRecord
{
    juce::String text;
    juce::Rectangle<float> box, ink;
    float neededWidth = 0.0f, fontHeight = 0.0f;
    juce::String group;
};
std::vector<EngraveRecord>& engraveLog();

/** The solid parts of the panel (caps, levers, lamps, screws, wells, buttons, meter windows, pivot covers). */
struct SolidRecord
{
    juce::Rectangle<float> r;
    bool circle = false;
    juce::String name;
};
std::vector<SolidRecord>& solidsLog();

/** Counts how often the fixed panel was drawn (the UI test: only when the theme or the scale changes). */
int getFaceplateDrawCount() noexcept;

/** Engraved lettering: the text and, a fraction of a pixel away, its lit (or shaded) edge. Not squeezed. */
void engrave (juce::Graphics&, const Palette&, const juce::String& text, juce::Rectangle<float> box, const juce::Font&,
              juce::Justification, juce::Colour colour, const juce::String& group = {});
/** The same, without a record (a moving part drawing text the panel has already listed). */
void engraveText (juce::Graphics&, const Palette&, const juce::String& text, juce::Rectangle<float> box, const juce::Font&,
                  juce::Justification, juce::Colour colour);
/** Adds a record for text a moving part draws. */
void recordText (const juce::String& text, juce::Rectangle<float> box, const juce::Font&, juce::Justification,
                 const juce::String& group);

/** Fluted amber cap with an ivory pointer at `angle` (radians, clockwise from 12 o'clock). */
void drawCap (juce::Graphics&, const Palette&, juce::Point<float> centre, float radius, float angle);
/** A jewel lamp, brightness 0 .. 1 in the colour `on`. */
void drawLamp (juce::Graphics&, const Palette&, juce::Point<float> centre, float radius, float brightness, juce::Colour on);
/** Bat-handle lever on a hex nut. */
void drawLever (juce::Graphics&, const Palette&, juce::Point<float> centre, bool up);
/** A screw head with its slot at the given angle (degrees). */
void drawScrew (juce::Graphics&, const Palette&, juce::Point<float> centre, float radius, float slotDeg);

/** Everything on the panel that does not move: plate, ears, grooves, screws, lettering, scales, the meters' faces. */
void drawFaceplate (juce::Graphics&, const Palette&);

} // namespace kohaku
