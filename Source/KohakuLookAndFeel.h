#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "KohakuTheme.h"

namespace kohaku
{

/** A system font that has Hangul glyphs. */
inline juce::String uiTypefaceName()
{
   #if JUCE_MAC || JUCE_IOS
    return "Apple SD Gothic Neo";
   #else
    return "Malgun Gothic";
   #endif
}

/** Tests only: draws every text this much wider (the UI test's stand-in for a wider system font). 1 = normal. */
void setFontStretchForTesting (float stretch);
float getFontStretch() noexcept;

juce::Font uiFont (float height, bool bold = false);

/** Where a capital letter of a font stands, in ems, seen from the baseline. */
juce::Rectangle<float> capitalOf (const juce::FontOptions&);

/** The same font with the middle of its capital letters and digits in the middle of the line (JUCE centres a line by the
    font's ascent and descent, and not every font has its letters halfway between them). The letters keep their size. */
juce::FontOptions centredOnCapitals (const juce::FontOptions&, juce::Rectangle<float> capital);
inline juce::FontOptions centredOnCapitals (const juce::FontOptions& o) { return centredOnCapitals (o, capitalOf (o)); }

/** Width of a text in a font (not squeezed: what drawText needs to draw it whole). */
float textWidth (const juce::Font&, const juce::String&);

/** Smallest text anywhere in the editor (logical pixels). */
constexpr float kMinFontHeight = 17.3f;

inline juce::String ko (const char* utf8) { return juce::String::fromUTF8 (utf8); }

/** The text shown in the hint bar while the mouse is over a component (looked up through its parents). */
inline void setHint (juce::Component& c, const juce::String& text) { c.getProperties().set ("hint", text); }

/** The hint texts name the Windows keys; on a Mac the same modifiers are Cmd and Option. */
inline juce::String keyNames (const juce::String& text, bool mac)
{
    return mac ? text.replace ("Ctrl", "Cmd").replace ("Alt", "Option") : text;
}

class KohakuLookAndFeel : public juce::LookAndFeel_V4
{
public:
    KohakuLookAndFeel();

    /** Re-colours everything drawn through this look-and-feel (call sendLookAndFeelChange() afterwards). */
    void applyPalette (const Palette&);

    void drawRotarySlider (juce::Graphics&, int x, int y, int width, int height, float sliderPos,
                           float rotaryStartAngle, float rotaryEndAngle, juce::Slider&) override;
    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour& backgroundColour,
                               bool isMouseOverButton, bool isButtonDown) override;
    void drawButtonText (juce::Graphics&, juce::TextButton&, bool isMouseOverButton, bool isButtonDown) override;
    juce::Font getTextButtonFont (juce::TextButton&, int buttonHeight) override;
    juce::Font getLabelFont (juce::Label&) override;
    juce::Font getPopupMenuFont() override;
};

} // namespace kohaku
