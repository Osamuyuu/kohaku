#pragma once

// What a window really shows, for the UI test: every text as it reaches the graphics context (the string, its size,
// its ink, whether something cuts it off), and its contrast against what is really behind it. For the contrast the
// window is painted twice: once without any text, and once with a block in the text's colour in place of each text.
// The two pictures are compared pixel by pixel, so every gradient, texture, greying and translucent layer counts.

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <vector>

#include <juce_gui_basics/juce_gui_basics.h>

struct DrawnText
{
    juce::String text;
    juce::Rectangle<float> ink;             // logical pixels
    float height = 0.0f;                    // the font's height (ascent and descent together), logical pixels
    float size = 0.0f;                      // the size a text program would name (the em), logical pixels
    float widthScale = 1.0f, contrast = 21.0f;
    bool bold = false, cut = false;
};

inline double luminance (juce::Colour c)
{
    auto linear = [] (double v) { return v <= 0.04045 ? v / 12.92 : std::pow ((v + 0.055) / 1.055, 2.4); };
    return 0.2126 * linear (c.getFloatRed()) + 0.7152 * linear (c.getFloatGreen()) + 0.0722 * linear (c.getFloatBlue());
}

inline float contrastRatio (juce::Colour a, juce::Colour b)
{
    const double la = luminance (a), lb = luminance (b);
    return (float) ((juce::jmax (la, lb) + 0.05) / (juce::jmin (la, lb) + 0.05));
}

class TextProbe : public juce::LowLevelGraphicsSoftwareRenderer
{
    using Base = juce::LowLevelGraphicsSoftwareRenderer;

public:
    /** blocks: draws a block for each text and adds it to the list; otherwise texts are left out. */
    TextProbe (const juce::Image& image, bool drawBlocks, std::vector<DrawnText>* texts)
        : Base (image), blocks (drawBlocks), list (texts) { states.push_back ({}); }

    void setOrigin (juce::Point<int> o) override
    {
        states.back().toImage = juce::AffineTransform::translation (o.toFloat()).followedBy (states.back().toImage);
        Base::setOrigin (o);
    }
    void addTransform (const juce::AffineTransform& t) override
    {
        states.back().toImage = t.followedBy (states.back().toImage);
        Base::addTransform (t);
    }
    void saveState() override                          { push(); Base::saveState(); }
    void restoreState() override                       { states.pop_back(); Base::restoreState(); }
    void beginTransparencyLayer (float o) override     { push(); Base::beginTransparencyLayer (o); }
    void endTransparencyLayer() override               { states.pop_back(); Base::endTransparencyLayer(); }
    void setFont (const juce::Font& f) override        { states.back().font = f; Base::setFont (f); }

    // the only image in the window is the fixed panel: it is drawn into this directly instead, with its texts
    void drawImage (const juce::Image&, const juce::AffineTransform&) override {}

    void drawGlyphs (juce::Span<const uint16_t> glyphs, juce::Span<const juce::Point<float>> positions, const juce::AffineTransform& t) override
    {
        if (! blocks)
            return;
        const auto& state = states.back();
        const auto& font = state.font;
        const auto face = font.getTypefacePtr();
        const float em = font.getHeightInPoints();
        DrawnText d;
        juce::Rectangle<float> ink;
        for (size_t i = 0; i < glyphs.size(); ++i)
        {
            d.text += juce::String::charToString (characterFor (*face, glyphs[i]));
            const auto b = face->getGlyphBounds (glyphs[i]);
            if (b.isEmpty())
                continue;
            const juce::Rectangle<float> g (positions[i].x + b.getX() * em * font.getHorizontalScale(), positions[i].y + b.getY() * em,
                                            b.getWidth() * em * font.getHorizontalScale(), b.getHeight() * em);
            ink = ink.isEmpty() ? g : ink.getUnion (g);
        }
        if (ink.isEmpty())
            return;
        ink = ink.transformedBy (t);
        const float scale = state.toImage.mat00;   // (no text is turned)
        d.cut = ! getClipBounds().toFloat().expanded (0.75f / scale).contains (ink);
        d.ink = ink.transformedBy (state.toImage);
        d.height = font.getHeight() * scale;
        d.size = em * scale;
        d.widthScale = font.getHorizontalScale();
        d.bold = font.isBold();
        list->push_back (d);
        Base::fillRect (ink);
    }

private:
    struct State
    {
        juce::AffineTransform toImage;
        juce::Font font { juce::FontOptions() };
    };

    void push() { const auto s = states.back(); states.push_back (s); }

    static juce::juce_wchar characterFor (const juce::Typeface& face, uint16_t glyph)
    {
        static std::map<juce::String, std::map<uint32_t, juce::juce_wchar>> maps;
        auto& m = maps[face.getName() + "|" + face.getStyle()];
        if (m.empty())
        {
            auto add = [&] (int from, int to)
            {
                for (int c = from; c <= to; ++c)
                    if (const auto g = face.getNominalGlyphForCodepoint ((juce::juce_wchar) c))
                        m.emplace (*g, (juce::juce_wchar) c);
            };
            add (0x20, 0x7e);
            add (0xa1, 0xff);
            add (0x2010, 0x2044);
            add (0x3131, 0x3163);
            add (0xac00, 0xd7a3);
        }
        const auto it = m.find (glyph);
        return it != m.end() ? it->second : (juce::juce_wchar) 0xfffd;
    }

    bool blocks = false;
    std::vector<DrawnText>* list = nullptr;
    std::vector<State> states;
};

struct Measured
{
    std::vector<DrawnText> texts;       // logical pixels; the engraving's lit edge is not listed twice
    juce::Image background;             // the window without its texts, at the scale it was painted in
};

/** Paints something width x height large at `scale` through the probe and measures every text in it. */
inline Measured measureTexts (int width, int height, float scale, const std::function<void (juce::Graphics&)>& paint)
{
    Measured m;
    const int w = juce::roundToInt ((float) width * scale), h = juce::roundToInt ((float) height * scale);
    m.background = juce::Image (juce::Image::ARGB, w, h, true, juce::SoftwareImageType());
    juce::Image blocks (juce::Image::ARGB, w, h, true, juce::SoftwareImageType());
    std::vector<DrawnText> all;
    for (bool withBlocks : { false, true })
    {
        TextProbe probe (withBlocks ? blocks : m.background, withBlocks, &all);
        juce::Graphics g (probe);
        g.addTransform (juce::AffineTransform::scale (scale));
        paint (g);
    }
    for (size_t i = 0; i < all.size(); ++i)
    {
        auto d = all[i];
        bool edge = false;       // the same text again, a fraction of a pixel away: this one was its lit edge
        for (size_t j = i + 1; j < all.size() && ! edge; ++j)
            edge = all[j].text == d.text && all[j].ink.getCentre().getDistanceFrom (d.ink.getCentre()) < 2.0f * scale;
        if (edge)
            continue;
        std::vector<float> ratios;
        const auto r = d.ink.reduced (juce::jmin (1.5f, d.ink.getWidth() * 0.25f), juce::jmin (1.5f, d.ink.getHeight() * 0.25f)).toNearestInt().getIntersection (blocks.getBounds());
        for (int y = r.getY(); y < juce::jmax (r.getBottom(), r.getY() + 1); ++y)
            for (int x = r.getX(); x < juce::jmax (r.getRight(), r.getX() + 1); ++x)
                ratios.push_back (contrastRatio (blocks.getPixelAt (x, y), m.background.getPixelAt (x, y)));
        std::sort (ratios.begin(), ratios.end());
        d.contrast = ratios.empty() ? 1.0f : ratios[ratios.size() / 10];       // (a tenth may be worse: specks in the paint)
        d.ink = { d.ink.getX() / scale, d.ink.getY() / scale, d.ink.getWidth() / scale, d.ink.getHeight() / scale };
        d.height /= scale;
        d.size /= scale;
        m.texts.push_back (d);
    }
    return m;
}
