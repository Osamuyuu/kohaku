#include "Parameters.h"

namespace kohaku
{

namespace
{
    using Range = juce::NormalisableRange<float>;
    using FloatAttr = juce::AudioParameterFloatAttributes;

    juce::String trimZero (double v, int decimals)
    {
        return juce::String (v, decimals);
    }

    /** Index of the value nearest to v, by plain or by logarithmic distance (the first one on a tie). */
    int nearest (const std::vector<double>& values, double v, bool logDistance)
    {
        int best = 0;
        double bestD = 1.0e300;
        for (int i = 0; i < (int) values.size(); ++i)
        {
            const double d = logDistance ? std::abs (std::log (std::max (1.0e-9, v)) - std::log (values[(size_t) i]))
                                         : std::abs (v - values[(size_t) i]);
            if (d < bestD)
            {
                bestD = d;
                best = i;
            }
        }
        return best;
    }

    /** Typed text in plain characters: full-width digits, letters and signs (from an input method), the minus sign, the
        dashes and the spaces that are not ASCII. */
    juce::String plainText (const juce::String& text)
    {
        juce::String t;
        for (auto p = text.getCharPointer(); ! p.isEmpty();)
        {
            auto c = p.getAndAdvance();
            if (c >= 0xFF01 && c <= 0xFF5E)
                c = (juce::juce_wchar) (c - 0xFEE0);
            else if (c == 0x2212 || c == 0x2013 || c == 0x2014)                     // minus sign, en dash, em dash
                c = '-';
            else if (c == 0x3000 || c == 0x00A0 || c == 0x2009 || c == 0x202F)      // wide, no-break and thin spaces
                c = ' ';
            t += c;
        }
        return t;
    }

    /** "a1", "A 1", "auto1", "Auto 2" ... -> 4 / 5; -1 if the text is not one of these. */
    int autoIndex (const juce::String& text)
    {
        // with the Korean input on, the key A types U+3141 and "auto" comes out as U+BA70 U+C0C8
        const auto t = plainText (text).toLowerCase().removeCharacters (" \t")
                           .replace (juce::String::charToString ((juce::juce_wchar) 0xBA70) + juce::String::charToString ((juce::juce_wchar) 0xC0C8), "auto")
                           .replace (juce::String::charToString ((juce::juce_wchar) 0x3141), "a");
        if (! t.startsWith ("a"))
            return -1;
        const auto rest = t.startsWith ("auto") ? t.substring (4) : t.substring (1);
        if (rest.isEmpty() || rest == "1")
            return kAuto1;
        if (rest == "2")
            return kAuto2;
        return -1;
    }

    std::vector<double> thresholdValues()
    {
        std::vector<double> v;
        for (int i = 0; i < kNumThresholds; ++i)
            v.push_back (thresholdDb (i));
        return v;
    }

    std::vector<double> limLevelValues()
    {
        std::vector<double> v;
        for (int i = 0; i < kNumLimLevels; ++i)
            v.push_back (limLevelDb (i));
        return v;
    }

    std::vector<double> gainValues()
    {
        std::vector<double> v;
        for (int i = 0; i < kNumGains; ++i)
            v.push_back (gainDb (i));
        return v;
    }

    std::optional<float> choiceForText (const juce::String& id, const juce::String& text)
    {
        if (id == pid::compAttack || id == pid::limAttack)
        {
            const auto t = text.trim().toLowerCase();
            if (t.startsWith ("f")) return 0.0f;
            if (t.startsWith ("s")) return 1.0f;
            float v = 0.0f;
            if (parseNumber (text, v))
                return v >= 0.5f ? 1.0f : 0.0f;
            return std::nullopt;
        }
        if (id == pid::compRecovery || id == pid::limRecovery)
        {
            const int a = autoIndex (text);
            if (a >= 0)
                return (float) a;
            // "1.5 s", "1.5 sec", "1.5초" are seconds; "1500 ms", "1500 밀리초" and a bare number milliseconds
            const auto t = plainText (text).toLowerCase();
            const bool ofSecond = t.containsChar ('s') || t.containsChar ((juce::juce_wchar) 0xCD08);
            const bool milli = t.containsChar ('m') || t.containsChar ((juce::juce_wchar) 0xBC00);
            const bool seconds = ofSecond && ! milli;
            float v = 0.0f;
            if (! parseNumber (t, v, ! seconds))      // ("1,500" is 1500 ms, in both sections; "1,500 s" 1.5 s)
                return std::nullopt;
            if (seconds)
                v *= 1000.0f;
            const double* ms = id == pid::compRecovery ? kCompRecoveryMs : kLimRecoveryMs;
            return (float) nearest ({ ms[0], ms[1], ms[2], ms[3] }, v, true);
        }
        if (id == pid::compRatio)
        {
            float v = 0.0f;
            if (! parseNumber (text, v))              // (the number in front of the ":", also if that is a ";")
                return std::nullopt;
            return (float) nearest (std::vector<double> (std::begin (kRatios), std::end (kRatios)), v, true);
        }
        float v = 0.0f;
        if (! parseNumber (text, v))
            return std::nullopt;
        // these two have negative positions only: 24 means -24
        if (id == pid::compThresh) return (float) nearest (thresholdValues(), -std::abs (v), false);
        if (id == pid::limLevel)   return (float) nearest (limLevelValues(), -std::abs (v), false);
        if (id == pid::compGain)   return (float) nearest (gainValues(), v, false);
        return std::nullopt;
    }

    /** A parameter as the host's own text field sees it: typed text is read as the value wells read it, and text that
        says nothing stands for the value the parameter has (JUCE's wrappers take any answer for a value: this one
        changes nothing). */
    template <typename Base>
    struct Typed : Base
    {
        using Base::Base;
        float getValueForText (const juce::String& text) const override
        {
            const auto v = plainValueForText (this->paramID, text);
            return v.has_value() ? this->convertTo0to1 (*v) : static_cast<const juce::AudioProcessorParameter&> (*this).getValue();
        }
    };

    // (no withLabel(): the texts end in their unit, a host that adds the label would show "6.0 dB dB")
    FloatAttr dbAttr()
    {
        return FloatAttr().withStringFromValueFunction ([] (float v, int) { return signedDbText (v); });
    }

    FloatAttr mixAttr()
    {
        return FloatAttr()
            .withStringFromValueFunction ([] (float v, int)
            {
                const float r = std::round (v);
                return (std::abs (v - r) < 0.05f ? juce::String (juce::roundToInt (r)) : juce::String (v, 1)) + " %";
            });
    }

    // version hint 1 = the parameters of Kohaku 1.0 (later additions get 2, 3 ...: keeps the Audio Unit order)
    juce::ParameterID id (const juce::String& s) { return { s, 1 }; }
}

//==============================================================================
juce::StringArray thresholdTexts()
{
    juce::StringArray a;
    for (int i = 0; i < kNumThresholds; ++i)
        a.add (juce::String (juce::roundToInt (thresholdDb (i))) + " dBFS");
    return a;
}

juce::StringArray ratioTexts()
{
    juce::StringArray a;
    for (double r : kRatios)
        a.add ((r == std::floor (r) ? juce::String ((int) r) : juce::String (r, 1)) + ":1");
    return a;
}

juce::StringArray attackTexts() { return { "Fast", "Slow" }; }

juce::StringArray compRecoveryTexts()
{
    juce::StringArray a;
    for (double ms : kCompRecoveryMs)
        a.add (juce::String (juce::roundToInt (ms)) + " ms");
    a.add ("Auto 1");
    a.add ("Auto 2");
    return a;
}

juce::StringArray limRecoveryTexts()
{
    juce::StringArray a;
    for (double ms : kLimRecoveryMs)
        a.add (juce::String (juce::roundToInt (ms)) + " ms");
    a.add ("Auto 1");
    a.add ("Auto 2");
    return a;
}

juce::StringArray gainTexts()
{
    juce::StringArray a;
    for (int i = 0; i < kNumGains; ++i)
        a.add (i == 0 ? juce::String ("0 dB") : "+" + juce::String (juce::roundToInt (gainDb (i))) + " dB");
    return a;
}

juce::StringArray limLevelTexts()
{
    juce::StringArray a;
    for (int i = 0; i < kNumLimLevels; ++i)
        a.add (trimZero (limLevelDb (i), 1) + " dBFS");
    return a;
}

bool parseNumber (const juce::String& text, float& value, bool thousands)
{
    const auto t = plainText (text);
    const int length = t.length();
    auto at = [&] (int k) { return k >= 0 && k < length ? t[k] : (juce::juce_wchar) 0; };
    auto isDigit = [&] (int k) { return at (k) >= '0' && at (k) <= '9'; };

    int i = 0;
    while (i < length && ! isDigit (i))
        ++i;
    if (i == length)
        return false;

    // in front of it: the point of ".5", the sign (also of "- 3")
    const int first = i;
    const bool pointFirst = at (i - 1) == '.' || at (i - 1) == ',';
    int before = pointFirst ? i - 2 : i - 1;
    while (at (before) == ' ' || at (before) == '+')
        --before;
    juce::String number (at (before) == '-' ? "-" : "");
    if (pointFirst)
        number += '.';
    while (isDigit (i))
        number += at (i++);

    if (! pointFirst)
    {
        // groups of three digits, after one to three digits that are not a lone 0
        int end = i;
        if (i - first <= 3 && ! (i - first == 1 && at (first) == '0'))
            while ((at (end) == ',' || at (end) == ' ') && isDigit (end + 1) && isDigit (end + 2) && isDigit (end + 3) && ! isDigit (end + 4))
                end += 4;
        if (thousands || (at (end) == '.' && isDigit (end + 1)))
            for (; i < end; ++i)
                if (isDigit (i))
                    number += at (i);
        if ((at (i) == '.' || at (i) == ',') && isDigit (i + 1))
        {
            number += '.';
            for (++i; isDigit (i); ++i)
                number += at (i);
        }
    }
    value = number.getFloatValue();
    return true;
}

std::optional<float> plainValueForText (const juce::String& paramID, const juce::String& text)
{
    if (paramID == pid::drive || paramID == pid::output || paramID == pid::mix)
    {
        float v = 0.0f;
        if (! parseNumber (text, v))
            return std::nullopt;
        if (paramID == pid::mix)
            return juce::jlimit (0.0f, 100.0f, v);
        return paramID == pid::drive ? juce::jlimit ((float) kDriveMinDb, (float) kDriveMaxDb, v)
                                     : juce::jlimit ((float) kOutputMinDb, (float) kOutputMaxDb, v);
    }
    return choiceForText (paramID, text);
}

juce::String signedDbText (float v)
{
    const auto t = juce::String (std::abs (v), 1);
    return (t == "0.0" ? t : (v > 0.0f ? "+" : "-") + t) + " dB";
}

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout l;
    using Choice = Typed<juce::AudioParameterChoice>;
    using Bool = juce::AudioParameterBool;
    using Float = Typed<juce::AudioParameterFloat>;

    l.add (std::make_unique<Bool> (id (pid::compIn), "Comp In", true));
    l.add (std::make_unique<Choice> (id (pid::compThresh), "Comp Threshold", thresholdTexts(), kDefaultThreshold));
    l.add (std::make_unique<Choice> (id (pid::compRatio), "Comp Ratio", ratioTexts(), kDefaultRatio));
    l.add (std::make_unique<Choice> (id (pid::compAttack), "Comp Attack", attackTexts(), 1));
    l.add (std::make_unique<Choice> (id (pid::compRecovery), "Comp Recovery", compRecoveryTexts(), kAuto1));
    l.add (std::make_unique<Choice> (id (pid::compGain), "Comp Gain", gainTexts(), 0));
    l.add (std::make_unique<Bool> (id (pid::limIn), "Limit In", false));
    l.add (std::make_unique<Choice> (id (pid::limLevel), "Limit Level", limLevelTexts(), kDefaultLimLevel));
    l.add (std::make_unique<Choice> (id (pid::limAttack), "Limit Attack", attackTexts(), 0));
    l.add (std::make_unique<Choice> (id (pid::limRecovery), "Limit Recovery", limRecoveryTexts(), kAuto1));
    l.add (std::make_unique<Bool> (id (pid::link), "Link", true));
    l.add (std::make_unique<Float> (id (pid::drive), "Drive", Range ((float) kDriveMinDb, (float) kDriveMaxDb, 0.1f), 0.0f, dbAttr()));
    l.add (std::make_unique<Bool> (id (pid::sat), "Saturation", true));
    l.add (std::make_unique<Float> (id (pid::mix), "Mix", Range (0.0f, 100.0f, 0.1f), 100.0f, mixAttr()));
    l.add (std::make_unique<Float> (id (pid::output), "Output", Range ((float) kOutputMinDb, (float) kOutputMaxDb, 0.01f), 0.0f, dbAttr()));
    l.add (std::make_unique<Bool> (id (pid::bypass), "Bypass", false));
    return l;
}

} // namespace kohaku
