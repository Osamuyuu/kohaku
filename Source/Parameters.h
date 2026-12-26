#pragma once

#include <optional>

#include <juce_audio_processors/juce_audio_processors.h>

#include "KohakuDsp.h"

namespace kohaku
{

namespace pid
{
    inline const juce::String compIn       { "compIn" };
    inline const juce::String compThresh   { "compThresh" };
    inline const juce::String compRatio    { "compRatio" };
    inline const juce::String compAttack   { "compAttack" };
    inline const juce::String compRecovery { "compRecovery" };
    inline const juce::String compGain     { "compGain" };
    inline const juce::String limIn        { "limIn" };
    inline const juce::String limLevel     { "limLevel" };
    inline const juce::String limAttack    { "limAttack" };
    inline const juce::String limRecovery  { "limRecovery" };
    inline const juce::String link         { "link" };
    inline const juce::String drive        { "drive" };
    inline const juce::String sat          { "sat" };
    inline const juce::String mix          { "mix" };
    inline const juce::String output       { "output" };
    inline const juce::String bypass       { "bypass" };
}

constexpr int kNumParameters = 16;

/** Texts of the positions of each stepped control, as the host and the value wells show them. */
juce::StringArray thresholdTexts();      // "-42 dBFS" .. "-12 dBFS"
juce::StringArray ratioTexts();          // "1.5:1" .. "6:1"
juce::StringArray attackTexts();         // "Fast", "Slow"
juce::StringArray compRecoveryTexts();   // "100 ms" .. "1500 ms", "Auto 1", "Auto 2"
juce::StringArray limRecoveryTexts();    // "50 ms" .. "800 ms", "Auto 1", "Auto 2"
juce::StringArray gainTexts();           // "0 dB", "+2 dB" .. "+20 dB"
juce::StringArray limLevelTexts();       // "-18.0 dBFS" .. "-7.0 dBFS"

/** The first number in typed text. Full-width digits and signs count as the plain ones, the minus sign and the dashes
    as '-'. A comma is a decimal comma ("3,5", "0,125") or stands between thousands: always in "1,200.5", and where the
    control's values go that far (thousands) in "1,200" and "1 200" too. False if the text has no digit. */
bool parseNumber (const juce::String& text, float& value, bool thousands = false);

/** The plain value (position index for the stepped controls) that typed text stands for, or nothing when the
    text has no value in it (then a value well changes nothing). */
std::optional<float> plainValueForText (const juce::String& paramID, const juce::String& text);

/** "+1.5 dB", "0.0 dB", "-3.0 dB" (no "-0.0"). */
juce::String signedDbText (float v);

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

} // namespace kohaku
