#include "KohakuLookAndFeel.h"

#include "Widgets.h"

namespace kohaku
{

namespace
{
    float gStretch = 1.0f;
}

void setFontStretchForTesting (float stretch) { gStretch = stretch; }
float getFontStretch() noexcept { return gStretch; }

juce::Rectangle<float> capitalOf (const juce::FontOptions& options)
{
    const juce::Font f (options.withHeight (100.0f));
    juce::GlyphArrangement letter;
    letter.addLineOfText (f, "H", 0.0f, 0.0f);
    juce::Path outline;
    letter.createPath (outline);
    return outline.getBounds() / f.getHeightInPoints();
}

juce::FontOptions centredOnCapitals (const juce::FontOptions& options, juce::Rectangle<float> capital)
{
    const juce::Font f (options.withHeight (100.0f));
    // (all in ems; ascent + descent stay together what they were, or the letters would change their size. The middle of the
    // letter, not half of how far it reaches up: the capitals of Apple SD Gothic Neo stand a little above the baseline)
    const float line = (f.getAscentInPoints() + f.getDescentInPoints()) / f.getHeightInPoints(), middle = -capital.getCentreY();
    return options.withAscentOverride (0.5f * line + middle).withDescentOverride (0.5f * line - middle);
}

juce::Font uiFont (float height, bool bold)
{
    auto options = [] (float h, bool b) { return juce::FontOptions (uiTypefaceName(), h, b ? juce::Font::bold : juce::Font::plain); };
   #if JUCE_MAC
    // Apple SD Gothic Neo keeps its capitals and digits above the middle of the line: in buttons and wells they sat too high
    static const juce::FontOptions centred[] { centredOnCapitals (options (100.0f, false)), centredOnCapitals (options (100.0f, true)) };
    const juce::Font f (centred[bold ? 1 : 0].withHeight (height));
   #else
    const juce::Font f (options (height, bold));
   #endif
    return gStretch != 1.0f ? f.withHorizontalScale (gStretch) : f;
}

float textWidth (const juce::Font& f, const juce::String& s)
{
    return juce::GlyphArrangement::getStringWidth (f, s);
}

KohakuLookAndFeel::KohakuLookAndFeel()
{
    setDefaultSansSerifTypefaceName (uiTypefaceName());
    applyPalette (pal());
}

void KohakuLookAndFeel::applyPalette (const Palette& p)
{
    // start from JUCE's matching scheme so anything not themed below fits the background
    setColourScheme (p.light ? getLightColourScheme() : getDarkColourScheme());

    setColour (juce::ResizableWindow::backgroundColourId, p.plateBottom);
    setColour (juce::Label::textColourId, p.wellText);
    setColour (juce::TextButton::buttonColourId, p.wellBg);
    setColour (juce::TextButton::buttonOnColourId, p.buttonOn);
    setColour (juce::TextButton::textColourOffId, p.wellText);
    setColour (juce::TextButton::textColourOnId, p.buttonOnText);
    setColour (juce::PopupMenu::backgroundColourId, p.popupBg);
    setColour (juce::PopupMenu::textColourId, p.popupText);
    setColour (juce::PopupMenu::headerTextColourId, p.popupHeader);
    setColour (juce::PopupMenu::highlightedBackgroundColourId, p.popupHighlight);
    setColour (juce::PopupMenu::highlightedTextColourId, p.popupHighlightText);
    setColour (juce::TextEditor::backgroundColourId, p.editorBg);
    setColour (juce::TextEditor::textColourId, p.popupText);
    setColour (juce::TextEditor::outlineColourId, p.wellLine);
    setColour (juce::TextEditor::focusedOutlineColourId, p.accent);
    setColour (juce::TextEditor::highlightColourId, p.accent.withAlpha (0.3f));
    setColour (juce::TextEditor::highlightedTextColourId, p.popupText);
    setColour (juce::CaretComponent::caretColourId, p.popupText);
    setColour (juce::Label::textWhenEditingColourId, p.popupText);
    setColour (juce::Label::backgroundWhenEditingColourId, p.editorBg);
    setColour (juce::Label::outlineWhenEditingColourId, p.accent);
}

void KohakuLookAndFeel::drawRotarySlider (juce::Graphics& g, int x, int y, int width, int height, float pos,
                                          float startAngle, float endAngle, juce::Slider& slider)
{
    const auto bounds = juce::Rectangle<float> ((float) x, (float) y, (float) width, (float) height);
    const float fallback = juce::jmin (bounds.getWidth(), bounds.getHeight()) * 0.5f - 4.0f;
    const float radius = slider.getProperties().getWithDefault ("capRadius", fallback);
    drawCap (g, pal(), bounds.getCentre(), radius, startAngle + pos * (endAngle - startAngle));
}

void KohakuLookAndFeel::drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour&,
                                              bool over, bool down)
{
    const auto& p = pal();
    auto r = b.getLocalBounds().toFloat().reduced (0.5f);
    auto c = b.getToggleState() ? p.buttonOn : b.getProperties()["lit"] ? p.wellBg.interpolatedWith (p.lampOn, p.light ? 0.30f : 0.22f) : p.wellBg;
    if (b.isEnabled())
    {
        if (down)       c = c.interpolatedWith (p.accent, 0.30f);
        else if (over)  c = c.interpolatedWith (p.accent, 0.15f);
    }
    // the two halves of a switch meet in a straight edge, the chosen one has a clear outline
    const bool left = b.isConnectedOnLeft(), right = b.isConnectedOnRight(), on = b.getToggleState();
    if (on)
        r = r.reduced (0.25f);
    else if (left)
        r.setLeft (r.getX() - 1.0f);        // (one line between them)
    juce::Path shape;
    shape.addRoundedRectangle (r.getX(), r.getY(), r.getWidth(), r.getHeight(), 5.0f, 5.0f, ! left, ! right, ! left, ! right);
    g.setColour (c.withMultipliedAlpha (b.isEnabled() ? 1.0f : 0.55f));
    g.fillPath (shape);
    g.setColour (on ? p.buttonOnLine : p.wellLine);
    g.strokePath (shape, juce::PathStrokeType (on ? 1.5f : 1.0f));
}

// JUCE squeezes button text sideways (down to 70 %) when it thinks it might not fit; draw it at its true width
void KohakuLookAndFeel::drawButtonText (juce::Graphics& g, juce::TextButton& b, bool, bool)
{
    const auto& p = pal();
    g.setFont (getTextButtonFont (b, b.getHeight()));
    g.setColour ((b.getToggleState() ? p.buttonOnText : p.wellText).withMultipliedAlpha (b.isEnabled() ? 1.0f : kGreyed));
    g.drawText (b.getButtonText(), b.getLocalBounds(), juce::Justification::centred, false);
}

juce::Font KohakuLookAndFeel::getTextButtonFont (juce::TextButton&, int) { return uiFont (kButtonFont, true); }
juce::Font KohakuLookAndFeel::getLabelFont (juce::Label& l) { return uiFont (l.getFont().getHeight(), l.getFont().isBold()); }
juce::Font KohakuLookAndFeel::getPopupMenuFont() { return uiFont (kMenuFont); }     // (JUCE draws the items a little smaller)

} // namespace kohaku
