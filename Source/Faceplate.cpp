#include "Faceplate.h"

#include <tuple>

namespace kohaku
{

namespace
{
    using Rect = juce::Rectangle<float>;
    using Pt = juce::Point<float>;
    using J = juce::Justification;

    int drawCount = 0;

    juce::String numberText (double v)
    {
        const double r = std::round (v);
        return std::abs (v - r) < 1.0e-9 ? juce::String ((int) r) : juce::String (v, 1);
    }

    Rect inkRect (const Rect& box, float w, float h, J j)
    {
        float x = box.getCentreX() - w * 0.5f;
        if (j.testFlags (J::left)) x = box.getX();
        if (j.testFlags (J::right)) x = box.getRight() - w;
        return { x, box.getCentreY() - h * 0.5f, w, h };
    }

    void solid (const Rect& r, bool circle, const juce::String& name) { solidsLog().push_back ({ r, circle, name }); }

    void print (juce::Graphics& g, const juce::String& text, Rect box, const juce::Font& font, J just, juce::Colour colour,
                const juce::String& group)
    {
        recordText (text, box, font, just, group);
        g.setFont (font);
        g.setColour (colour);
        g.drawText (text, box, just, false);
    }

    void tick (juce::Graphics& g, const Palette& p, Pt c, float r0, float r1, float angle, float thickness, juce::Colour colour)
    {
        const auto a = polar (c, r0, angle), b = polar (c, r1, angle);
        g.setColour (p.engraveHi);
        g.drawLine (a.x, a.y + p.engraveDy, b.x, b.y + p.engraveDy, thickness);
        g.setColour (colour);
        g.drawLine (a.x, a.y, b.x, b.y, thickness);
    }

    /** Fluted outline of the caps: r(t) = 1 - d (0.5 + 0.5 cos (20 t)), unit radius. */
    const juce::Path& flutePath()
    {
        static const juce::Path path = []
        {
            juce::Path pth;
            const int steps = 360, flutes = 20;
            const float depth = 0.055f;
            for (int k = 0; k <= steps; ++k)
            {
                const float t = 2.0f * kPiF * (float) k / (float) steps;
                const float r = 1.0f - depth * (0.5f + 0.5f * std::cos ((float) flutes * t));
                const Pt pt { r * std::sin (t), -r * std::cos (t) };
                if (k == 0) pth.startNewSubPath (pt);
                else        pth.lineTo (pt);
            }
            pth.closeSubPath();
            return pth;
        }();
        return path;
    }

    juce::Path blossom (Pt c, float radius, float rotation)
    {
        juce::Path all;
        for (int k = 0; k < 5; ++k)
        {
            juce::Path petal;
            const float w = radius * 0.46f;
            petal.startNewSubPath (0.0f, 0.0f);
            petal.quadraticTo (-w, -radius * 0.45f, -radius * 0.16f, -radius);
            petal.lineTo (0.0f, -radius * 0.84f);
            petal.lineTo (radius * 0.16f, -radius);
            petal.quadraticTo (w, -radius * 0.45f, 0.0f, 0.0f);
            petal.closeSubPath();
            all.addPath (petal, juce::AffineTransform::rotation (rotation + (float) k * 2.0f * kPiF / 5.0f).translated (c.x, c.y));
        }
        return all;
    }

    /** A drop of amber, unit size: pointed at the top, round at the bottom. */
    juce::Path amberDrop()
    {
        juce::Path d;
        d.startNewSubPath (0.0f, -1.0f);
        d.cubicTo (0.30f, -0.58f, 0.64f, -0.18f, 0.64f, 0.22f);
        d.cubicTo (0.64f, 0.62f, 0.35f, 0.90f, 0.0f, 0.90f);
        d.cubicTo (-0.35f, 0.90f, -0.64f, 0.62f, -0.64f, 0.22f);
        d.cubicTo (-0.64f, -0.18f, -0.30f, -0.58f, 0.0f, -1.0f);
        d.closeSubPath();
        return d;
    }

    juce::String vuNumber (float v) { return v > 0.0f ? "+" + juce::String (juce::roundToInt (v)) : juce::String (juce::roundToInt (v)); }

    void drawMeterFace (juce::Graphics& g, const Palette& p, bool gr)
    {
        const auto window = meterWindow (gr);
        const auto shine = juce::Colours::white.withAlpha (p.light ? 0.55f : 0.07f);
        g.setColour (shine);
        g.fillRoundedRectangle (window.translated (0.0f, 1.0f), 6.0f);
        g.setColour (p.bezel);
        g.fillRoundedRectangle (window, 6.0f);
        const auto face = meterFace (gr);
        const auto pivot = meterPivot (gr);
        // warm backlight: brightest a little above the arc's middle
        g.setGradientFill (juce::ColourGradient (p.meterFaceHi, pivot.x, pivot.y - 110.0f, p.meterFaceLo, face.getX(), face.getY(), true));
        g.fillRoundedRectangle (face, 3.0f);
        solid (window, false, gr ? "grMeter" : "outMeter");
        solid (Rect (2.0f * geo::kPivotCover, 2.0f * geo::kPivotCover).withCentre (pivot), true, "pivot");

        g.saveState();
        g.reduceClipRegion (face.toNearestInt());
        const auto fNum = uiFont (15.0f, true);
        juce::Path arc;
        arc.addCentredArc (pivot.x, pivot.y, geo::kArcR, geo::kArcR, 0.0f, rad (-geo::kNeedleMaxDeg), rad (geo::kNeedleMaxDeg), true);
        g.setColour (p.meterInk);
        g.strokePath (arc, juce::PathStrokeType (1.6f));
        const juce::String grp = gr ? "grFace" : "outFace";
        struct T { float v; bool label; };
        if (gr)
        {
            for (auto t : { T { 0, true }, T { 1, true }, T { 2, true }, T { 3, false }, T { 4, true }, T { 6, true }, T { 8, false },
                            T { 10, true }, T { 14, false }, T { 20, true } })
            {
                const float a = rad (needleDeg (grProportion (t.v)));
                const auto a0 = polar (pivot, geo::kArcR, a), a1 = polar (pivot, geo::kArcR + (t.label ? 9.0f : 6.0f), a);
                g.setColour (p.meterInk);
                g.drawLine (a0.x, a0.y, a1.x, a1.y, t.label ? 1.8f : 1.2f);
                if (t.label)
                {
                    const juce::String s (juce::roundToInt (t.v));
                    print (g, s, Rect (textWidth (fNum, s) + 4.0f, 18.0f).withCentre (polar (pivot, geo::kNumberR, a)), fNum, J::centred, p.meterInk, grp);
                }
            }
            print (g, "dB", { face.getX() + 8.0f, face.getY() + 4.0f, 30.0f, 18.0f }, fNum, J::centredLeft, p.meterInk, grp);
            print (g, "GAIN REDUCTION", { face.getRight() - 156.0f, face.getBottom() - geo::kCornerTextDy, 150.0f, 18.0f }, fNum,
                   J::centredRight, p.meterInk, grp);
        }
        else
        {
            juce::Path red;     // 0 .. +3 VU
            red.addCentredArc (pivot.x, pivot.y, geo::kArcR + 3.0f, geo::kArcR + 3.0f, 0.0f, rad (needleDeg (vuProportion (0.0f))),
                               rad (needleDeg (vuProportion (3.0f))), true);
            g.setColour (p.meterRed);
            g.strokePath (red, juce::PathStrokeType (5.0f));
            for (auto t : { T { -20, true }, T { -10, true }, T { -7, false }, T { -5, true }, T { -3, true }, T { -2, false }, T { -1, false },
                            T { 0, true }, T { 1, false }, T { 2, false }, T { 3, true } })
            {
                const float a = rad (needleDeg (vuProportion (t.v)));
                const auto a0 = polar (pivot, geo::kArcR, a), a1 = polar (pivot, geo::kArcR + (t.label ? 9.0f : 6.0f), a);
                g.setColour (t.v > 0.0f ? p.meterRed : p.meterInk);
                g.drawLine (a0.x, a0.y, a1.x, a1.y, t.label ? 1.8f : 1.2f);
                if (t.label)
                {
                    const auto s = vuNumber (t.v);
                    print (g, s, Rect (textWidth (fNum, s) + 4.0f, 18.0f).withCentre (polar (pivot, geo::kNumberR, a)), fNum, J::centred,
                           t.v >= 0.0f ? p.meterRed : p.meterInk, grp);
                }
            }
            print (g, "VU", { face.getX() + 8.0f, face.getY() + 4.0f, 30.0f, 18.0f }, fNum, J::centredLeft, p.meterInk, grp);
            // 0 VU = +4 dBu, in dBFS through the level alignment
            const auto zeroVu = "0 VU = " + juce::String (juce::roundToInt (4.0 - kDbuAtFullScale)) + " dBFS";
            print (g, zeroVu, { face.getRight() - 156.0f, face.getBottom() - geo::kCornerTextDy, 150.0f, 18.0f }, fNum,
                   J::centredRight, p.meterInk, grp);
        }
        // cover over the needles' pivot
        g.setColour (p.bezel);
        g.fillEllipse (pivot.x - geo::kPivotCover, pivot.y - geo::kPivotCover, 2.0f * geo::kPivotCover, 2.0f * geo::kPivotCover);
        g.restoreState();
    }
}

//==============================================================================
std::vector<EngraveRecord>& engraveLog()
{
    static std::vector<EngraveRecord> log;
    return log;
}

std::vector<SolidRecord>& solidsLog()
{
    static std::vector<SolidRecord> log;
    return log;
}

int getFaceplateDrawCount() noexcept { return drawCount; }

void recordText (const juce::String& text, juce::Rectangle<float> box, const juce::Font& font, juce::Justification just,
                 const juce::String& group)
{
    const float w = textWidth (font, text);
    // ink height: about the cap height plus a little of the descent (the box check uses the font's full height)
    engraveLog().push_back ({ text, box, inkRect (box, w, font.getAscent() * 0.78f + font.getDescent() * 0.3f, just), w,
                              font.getHeight(), group });
}

void engrave (juce::Graphics& g, const Palette& p, const juce::String& text, juce::Rectangle<float> box, const juce::Font& font,
              juce::Justification just, juce::Colour colour, const juce::String& group)
{
    recordText (text, box, font, just, group);
    engraveText (g, p, text, box, font, just, colour);
}

void engraveText (juce::Graphics& g, const Palette& p, const juce::String& text, juce::Rectangle<float> box, const juce::Font& font,
                  juce::Justification just, juce::Colour colour)
{
    g.setFont (font);
    g.setColour (p.engraveHi);
    g.drawText (text, box.translated (0.0f, p.engraveDy), just, false);
    g.setColour (colour);
    g.drawText (text, box, just, false);
}

//==============================================================================
float stepAngleDeg (int n, int i) noexcept
{
    if (n < 2)
        return 0.0f;
    const float sweep = juce::jmin (270.0f, 40.0f * (float) (n - 1));
    return -0.5f * sweep + sweep * (float) i / (float) (n - 1);
}

float labelRadius (float a, float halfW, float halfH, float clear) noexcept
{
    return clear + halfW * std::abs (std::sin (a)) + halfH * std::abs (std::cos (a));
}

const SteppedSpec& steppedSpec (int knob)
{
    static const std::vector<SteppedSpec> specs = []
    {
        std::vector<SteppedSpec> v ((size_t) kNumStepKnobs);
        auto set = [&] (int k, const juce::String& id, const char* caption, float x, int n, int def, std::vector<int> at)
        {
            auto& s = v[(size_t) k];
            s.paramID = id;
            s.caption = caption;
            s.x = x;
            s.n = n;
            s.defaultIndex = def;
            s.labelAt = std::move (at);
        };
        set (kThreshKnob, pid::compThresh, "THRESHOLD", geo::kThreshX, kNumThresholds, kDefaultThreshold, { 0, 3, 6, 9, 12, 15 });
        for (int i : v[kThreshKnob].labelAt)
            v[kThreshKnob].labels.add (numberText (thresholdDb (i)));
        set (kRatioKnob, pid::compRatio, "RATIO", geo::kRatioX, kNumRatios, kDefaultRatio, { 0, 1, 2, 3, 4 });
        for (int i : v[kRatioKnob].labelAt)
            v[kRatioKnob].labels.add (numberText (kRatios[i]));
        set (kCompRecKnob, pid::compRecovery, "RECOVERY", geo::kCompRecX, kNumRecoveries, kAuto1, { 0, 1, 2, 3, 4, 5 });
        for (double ms : kCompRecoveryMs)
            v[kCompRecKnob].labels.add (numberText (ms));
        v[kCompRecKnob].labels.addArray ({ "A1", "A2" });
        set (kGainKnob, pid::compGain, "GAIN", geo::kGainX, kNumGains, 0, { 0, 2, 4, 6, 8, 10 });
        for (int i : v[kGainKnob].labelAt)
            v[kGainKnob].labels.add (numberText (gainDb (i)));
        set (kLevelKnob, pid::limLevel, "LEVEL", geo::kLevelX, kNumLimLevels, kDefaultLimLevel, { 0, 6, 12, 18, 22 });
        for (int i : v[kLevelKnob].labelAt)
            v[kLevelKnob].labels.add (numberText (limLevelDb (i)));
        set (kLimRecKnob, pid::limRecovery, "RECOVERY", geo::kLimRecX, kNumRecoveries, kAuto1, { 0, 1, 2, 3, 4, 5 });
        for (double ms : kLimRecoveryMs)
            v[kLimRecKnob].labels.add (numberText (ms));
        v[kLimRecKnob].labels.addArray ({ "A1", "A2" });
        return v;
    }();
    return specs[(size_t) juce::jlimit (0, (int) kNumStepKnobs - 1, knob)];
}

juce::Point<float> steppedCentre (int knob) { return { steppedSpec (knob).x, geo::kKnobY }; }

juce::Rectangle<float> steppedLabelBox (int knob, int k)
{
    const auto& s = steppedSpec (knob);
    const float a = rad (stepAngleDeg (s.n, s.labelAt[(size_t) k]));
    const float w = textWidth (uiFont (15.0f, true), s.labels[k]) + 4.0f;
    const float r = labelRadius (a, 0.5f * w, 0.5f * geo::kLabelH, geo::kLabelClear);
    return Rect (w, geo::kLabelH).withCentre (polar (steppedCentre (knob), r, a));
}

std::vector<HitShape> steppedHitShapes (int knob)
{
    std::vector<HitShape> v;
    const auto& s = steppedSpec (knob);
    const auto c = steppedCentre (knob);
    v.push_back ({ Rect (2.0f * (geo::kCapR + 6.0f), 2.0f * (geo::kCapR + 6.0f)).withCentre (c), true });
    for (int k = 0; k < s.labels.size(); ++k)
        v.push_back ({ steppedLabelBox (knob, k).expanded (3.0f), false });
    for (int i = 0; i < s.n; ++i)
        v.push_back ({ Rect (12.0f, 12.0f).withCentre (polar (c, geo::kDotR, rad (stepAngleDeg (s.n, i)))), true });
    return v;
}

const ContinuousSpec& continuousSpec (int knob)
{
    static const ContinuousSpec specs[kNumContKnobs] = {
        { pid::drive, "DRIVE", geo::kDriveX, geo::kDriveR, (float) kDriveMinDb, (float) kDriveMaxDb, 3.0f, 6.0f, true },
        { pid::mix, "MIX", geo::kMixX, geo::kCapR, 0.0f, 100.0f, 10.0f, 50.0f, false },
        { pid::output, "OUTPUT", geo::kOutputX, geo::kCapR, (float) kOutputMinDb, (float) kOutputMaxDb, 3.0f, 6.0f, true } };
    return specs[juce::jlimit (0, (int) kNumContKnobs - 1, knob)];
}

juce::Point<float> continuousCentre (int knob) { return { continuousSpec (knob).x, geo::kUpperY }; }

float continuousAngle (int knob, float value) noexcept
{
    const auto& s = continuousSpec (knob);
    return rad (-geo::kRotaryHalf + 2.0f * geo::kRotaryHalf * (value - s.minV) / (s.maxV - s.minV));
}

juce::Rectangle<float> wellBox (juce::Point<float> c)
{
    return { c.x - 0.5f * geo::kWellW, c.y + geo::kWellDy, geo::kWellW, geo::kWellH };
}

const LeverSpec& leverSpec (int lever)
{
    static const LeverSpec specs[kNumLevers] = {
        { pid::compIn, "IN", { geo::kCompInX, geo::kToggleY }, false, false, { geo::kCompInX + geo::kLeverLampDx, geo::kToggleY } },
        { pid::compAttack, "ATTACK", { geo::kCompAttackX, geo::kToggleY }, true, false, {} },
        { pid::limIn, "IN", { geo::kLimInX, geo::kToggleY }, false, false, { geo::kLimInX + geo::kLeverLampDx, geo::kToggleY } },
        { pid::limAttack, "ATTACK", { geo::kLimAttackX, geo::kToggleY }, true, false, {} },
        { pid::link, "LINK", { geo::kMasterLeverX, geo::kLinkY }, false, false, { geo::kMasterLampX, geo::kLinkY } },
        { pid::bypass, "IN", { geo::kMasterLeverX, geo::kInY }, false, true, { geo::kMasterLampX, geo::kInY } },
        { pid::sat, "SAT", { geo::kSatX, geo::kSatLeverY }, false, false, { geo::kSatX, geo::kSatLampY } } };
    return specs[juce::jlimit (0, (int) kNumLevers - 1, lever)];
}

juce::Rectangle<float> attackLabelBox (int lever, bool up)
{
    const auto c = leverSpec (lever).centre;
    const auto f = uiFont (15.0f, true);
    const juce::String t = up ? "FAST" : "SLOW";
    return { c.x + 14.0f, c.y + (up ? -27.0f : 9.0f), textWidth (f, t) + 4.0f, 18.0f };
}

juce::Rectangle<float> meterWindow (bool gr) { return { gr ? geo::kGrMeterX : geo::kVuMeterX, geo::kMeterY, geo::kMeterW, geo::kMeterH }; }
juce::Rectangle<float> meterFace (bool gr) { return meterWindow (gr).reduced (geo::kFaceInset); }
juce::Point<float> meterPivot (bool gr) { return { meterWindow (gr).getCentreX(), geo::kMeterY + geo::kPivotDy }; }

float grProportion (float grDb) noexcept
{
    return std::log10 (1.0f + juce::jlimit (0.0f, 20.0f, grDb) / 2.0f) / std::log10 (11.0f);
}

float vuProportion (float vu) noexcept { return std::pow (10.0f, (vu - 3.0f) / 20.0f); }

float needleDeg (float proportion) noexcept { return -geo::kNeedleMaxDeg + 2.0f * geo::kNeedleMaxDeg * proportion; }

juce::Rectangle<float> legendBox (bool right)
{
    const auto face = meterFace (true);
    return { face.getX() + (right ? 24.0f : 8.0f), face.getBottom() - geo::kCornerTextDy, 14.0f, 18.0f };
}

//==============================================================================
void drawScrew (juce::Graphics& g, const Palette& p, juce::Point<float> c, float r, float slotDeg)
{
    g.setColour (juce::Colours::black.withAlpha (0.25f));
    g.fillEllipse (c.x - r, c.y - r + 1.0f, r * 2.0f, r * 2.0f);
    g.setGradientFill (juce::ColourGradient (p.screwHi, c.x - r * 0.5f, c.y - r * 0.7f, p.screwLo, c.x + r * 0.5f, c.y + r, true));
    g.fillEllipse (c.x - r, c.y - r, r * 2.0f, r * 2.0f);
    g.setColour (p.screwSlot.withAlpha (0.55f));
    g.drawEllipse (c.x - r, c.y - r, r * 2.0f, r * 2.0f, 0.8f);
    const float a = rad (slotDeg), dx = std::cos (a) * r * 0.82f, dy = std::sin (a) * r * 0.82f;
    g.setColour (p.screwSlot);
    g.drawLine (c.x - dx, c.y - dy, c.x + dx, c.y + dy, r * 0.30f);
}

void drawLamp (juce::Graphics& g, const Palette& p, juce::Point<float> c, float r, float brightness, juce::Colour on)
{
    const float b = juce::jlimit (0.0f, 1.0f, brightness);
    if (b > 0.01f)
    {
        const float gr = r * 2.3f;
        g.setGradientFill (juce::ColourGradient (on.withAlpha (0.45f * b), c.x, c.y, on.withAlpha (0.0f), c.x + gr, c.y, true));
        g.fillEllipse (c.x - gr, c.y - gr, gr * 2.0f, gr * 2.0f);
    }
    g.setColour (p.screwLo);
    g.fillEllipse (c.x - r - 2.0f, c.y - r - 2.0f, (r + 2.0f) * 2.0f, (r + 2.0f) * 2.0f);
    g.setColour (p.screwSlot.withAlpha (0.6f));
    g.drawEllipse (c.x - r - 2.0f, c.y - r - 2.0f, (r + 2.0f) * 2.0f, (r + 2.0f) * 2.0f, 0.8f);
    const auto lens = p.lampOff.interpolatedWith (on, b);
    g.setGradientFill (juce::ColourGradient (lens.brighter (0.25f + 0.35f * b), c.x - r * 0.3f, c.y - r * 0.4f,
                                             lens.darker (0.25f), c.x + r * 0.6f, c.y + r, true));
    g.fillEllipse (c.x - r, c.y - r, r * 2.0f, r * 2.0f);
    g.setColour (juce::Colours::white.withAlpha (0.35f + 0.3f * b));
    g.fillEllipse (c.x - r * 0.55f, c.y - r * 0.62f, r * 0.55f, r * 0.4f);
}

void drawCap (juce::Graphics& g, const Palette& p, juce::Point<float> c, float R, float angle)
{
    // shadow: two soft discs, no blur
    g.setColour (juce::Colours::black.withAlpha (0.20f));
    g.fillEllipse (c.x - R, c.y - R + 0.10f * R, 2.0f * R, 2.0f * R);
    g.setColour (juce::Colours::black.withAlpha (0.10f));
    g.fillEllipse (c.x - R - 1.5f, c.y - R + 0.05f * R, 2.0f * R + 3.0f, 2.0f * R + 3.0f);
    const auto turn = juce::AffineTransform::rotation (angle).scaled (R).translated (c.x, c.y);
    // body: amber, lit from the upper left
    g.setGradientFill (juce::ColourGradient (p.capHi, c.x - 0.35f * R, c.y - 0.45f * R, p.capLo, c.x + 0.55f * R, c.y + 0.95f * R, true));
    g.fillPath (flutePath(), turn);
    g.setColour (p.capEdge);
    g.strokePath (flutePath(), juce::PathStrokeType (1.2f), turn);        // (stroke widths are in pixels, not scaled)
    // the flat top: a slightly smaller disc, a smoother gradient
    const float rt = 0.74f * R;
    g.setGradientFill (juce::ColourGradient (p.capHi.interpolatedWith (p.cap, 0.35f), c.x - 0.3f * rt, c.y - 0.5f * rt,
                                             p.cap.interpolatedWith (p.capLo, 0.35f), c.x + 0.4f * rt, c.y + rt, false));
    g.fillEllipse (c.x - rt, c.y - rt, 2.0f * rt, 2.0f * rt);
    g.setColour (p.capEdge.withAlpha (0.55f));
    g.drawEllipse (c.x - rt, c.y - rt, 2.0f * rt, 2.0f * rt, 1.0f);
    // gloss
    g.setColour (juce::Colours::white.withAlpha (0.28f));
    g.fillEllipse (c.x - 0.55f * rt, c.y - 0.78f * rt, 0.75f * rt, 0.42f * rt);
    // pointer: an ivory inlay with a dark edge, from near the middle to the rim
    static const juce::Path pointer = []
    {
        juce::Path ptr;
        ptr.addRoundedRectangle (-0.075f, -0.97f, 0.15f, 0.62f, 0.05f);
        return ptr;
    }();
    g.setColour (p.pointerEdge);
    g.strokePath (pointer, juce::PathStrokeType (0.045f * R), turn);
    g.setColour (p.pointer);
    g.fillPath (pointer, turn);
}

void drawLever (juce::Graphics& g, const Palette& p, juce::Point<float> c, bool up)
{
    juce::Path nut;
    for (int k = 0; k < 6; ++k)
    {
        const auto pt = polar (c, 11.0f, rad (30.0f + 60.0f * (float) k));
        if (k == 0) nut.startNewSubPath (pt);
        else        nut.lineTo (pt);
    }
    nut.closeSubPath();
    g.setColour (juce::Colours::black.withAlpha (0.22f));
    g.fillPath (nut, juce::AffineTransform::translation (0.0f, 1.5f));
    g.setGradientFill (juce::ColourGradient (p.screwHi, c.x, c.y - 11.0f, p.screwLo, c.x, c.y + 11.0f, false));
    g.fillPath (nut);
    g.setColour (p.screwSlot.withAlpha (0.6f));
    g.strokePath (nut, juce::PathStrokeType (0.8f));

    const float dir = up ? -1.0f : 1.0f;
    juce::Path lever;
    lever.startNewSubPath (c.x - 3.5f, c.y);
    lever.lineTo (c.x - 5.0f, c.y + dir * 20.0f);
    lever.quadraticTo (c.x, c.y + dir * 24.0f, c.x + 5.0f, c.y + dir * 20.0f);
    lever.lineTo (c.x + 3.5f, c.y);
    lever.closeSubPath();
    g.setColour (juce::Colours::black.withAlpha (0.22f));
    g.fillPath (lever, juce::AffineTransform::translation (1.5f, 2.0f));
    g.setGradientFill (juce::ColourGradient (p.screwHi, c.x - 5.0f, c.y, p.screwLo, c.x + 5.0f, c.y, false));
    g.fillPath (lever);
    g.setColour (p.screwSlot.withAlpha (0.6f));
    g.strokePath (lever, juce::PathStrokeType (0.8f));
    g.setColour (p.screwLo);
    g.fillEllipse (c.x - 4.0f, c.y - 4.0f, 8.0f, 8.0f);
}

//==============================================================================
void drawFaceplate (juce::Graphics& g, const Palette& p)
{
    ++drawCount;
    engraveLog().clear();
    solidsLog().clear();
    const float W = (float) geo::kWidth, H = geo::kHintTop;
    const auto shade = juce::Colours::black.withAlpha (p.light ? 0.22f : 0.60f);
    const auto shine = juce::Colours::white.withAlpha (p.light ? 0.55f : 0.07f);

    // ---- plate
    g.setGradientFill (juce::ColourGradient (p.plateTop, 0.0f, 0.0f, p.plateBottom, 0.0f, H, false));
    g.fillRect (0.0f, 0.0f, W, H);
    if (p.crinkle)
    {
        juce::Random rng (0x6b6f68);      // the same wrinkles every time
        for (int k = 0; k < 3200; ++k)
        {
            const float x = geo::kEar + rng.nextFloat() * (W - 2.0f * geo::kEar), y = rng.nextFloat() * H;
            const float r = 0.5f + rng.nextFloat() * 0.9f;
            const bool lit = rng.nextFloat() < 0.45f;
            g.setColour (lit ? juce::Colours::white.withAlpha (0.025f + 0.035f * rng.nextFloat())
                             : juce::Colours::black.withAlpha (0.10f + 0.16f * rng.nextFloat()));
            g.fillEllipse (x - r, y - r, 2.0f * r, 2.0f * r);
        }
    }
    g.setColour (shine);
    g.fillRect (0.0f, 0.0f, W, 1.0f);
    g.setColour (shade);
    g.fillRect (0.0f, H - 1.0f, W, 1.0f);

    // ---- rack ears with their slots
    for (float x : { 0.0f, W - geo::kEar })
    {
        g.setColour (p.ear);
        g.fillRect (x, 0.0f, geo::kEar, H);
        const float edge = x == 0.0f ? geo::kEar : x;
        g.setColour (shade);
        g.fillRect (edge - 0.5f, 0.0f, 1.0f, H);
        g.setColour (shine);
        g.fillRect (edge + (x == 0.0f ? 0.5f : -1.5f), 0.0f, 1.0f, H);
        for (float cy : { 64.0f, 498.0f })
        {
            const Rect hole (x + geo::kEar * 0.5f - 7.0f, cy - 12.0f, 14.0f, 24.0f);
            g.setColour (shine);
            g.fillEllipse (hole.translated (0.0f, 1.0f));
            g.setColour (juce::Colour (p.light ? 0xff3a2a30 : 0xff000000));
            g.fillEllipse (hole);
        }
    }

    // ---- grooves: one across under the meters, two down between the lower sections
    g.setColour (shade);
    g.fillRect (geo::kLeft, geo::kGrooveY - 0.5f, geo::kRight - geo::kLeft, 1.0f);
    g.setColour (shine);
    g.fillRect (geo::kLeft, geo::kGrooveY + 0.5f, geo::kRight - geo::kLeft, 1.0f);
    for (float x : { geo::kGroove1, geo::kGroove2 })
    {
        g.setColour (shade);
        g.fillRect (x - 0.5f, geo::kGrooveTop, 1.0f, geo::kGrooveBottom - geo::kGrooveTop);
        g.setColour (shine);
        g.fillRect (x + 0.5f, geo::kGrooveTop, 1.0f, geo::kGrooveBottom - geo::kGrooveTop);
    }

    // ---- screws
    const Pt screws[4] = { { 54.0f, 20.0f }, { W - 54.0f, 20.0f }, { 54.0f, H - 18.0f }, { W - 54.0f, H - 18.0f } };
    const float slots[4] = { 20.0f, -35.0f, 70.0f, 10.0f };
    for (int k = 0; k < 4; ++k)
    {
        drawScrew (g, p, screws[k], 7.0f, slots[k]);
        solid (Rect (14.0f, 14.0f).withCentre (screws[k]), true, "screw");
    }

    // ---- name plate: a drop of amber (a blossom caught in it in Sakura), the name
    {
        const Pt dc { 92.0f, 42.0f };
        const auto shape = amberDrop();
        const auto tr = juce::AffineTransform::scale (20.0f).translated (dc.x, dc.y);
        g.setColour (juce::Colours::black.withAlpha (0.2f));
        g.fillPath (shape, tr.translated (0.0f, 1.5f));
        g.setGradientFill (juce::ColourGradient (p.amberHi, dc.x - 6.0f, dc.y - 8.0f, p.amberLo, dc.x + 8.0f, dc.y + 18.0f, true));
        g.fillPath (shape, tr);
        if (! p.blossom.isTransparent())
        {
            g.setColour (p.blossom.withAlpha (0.8f));
            g.fillPath (blossom ({ dc.x, dc.y + 6.0f }, 7.0f, 0.3f));
            g.setColour (p.blossomEye.withAlpha (0.8f));
            g.fillEllipse (dc.x - 1.6f, dc.y + 4.4f, 3.2f, 3.2f);
        }
        g.setColour (juce::Colours::white.withAlpha (0.55f));
        g.fillEllipse (dc.x - 7.0f, dc.y - 4.0f, 5.0f, 8.0f);
        g.setColour (p.amberLo.darker (0.3f));
        g.strokePath (shape, juce::PathStrokeType (0.06f), tr);

        const auto title = uiFont (30.0f, true).withExtraKerningFactor (0.12f);
        const float tw = textWidth (title, "KOHAKU");
        engrave (g, p, "KOHAKU", { 120.0f, 14.0f, tw + 8.0f, 56.0f }, title, J::centredLeft, p.ink, "title");
        const auto sub = uiFont (15.0f).withExtraKerningFactor (0.2f);
        const juce::String subText ("DIODE BRIDGE COMPRESSOR");
        engrave (g, p, subText, { 120.0f + tw + 22.0f, 20.0f, textWidth (sub, subText) + 8.0f, 50.0f }, sub, J::centredLeft, p.inkDim, "title");
    }

    // ---- continuous knobs: scale, caption (the cap and the value well are moving parts)
    for (int k = 0; k < kNumContKnobs; ++k)
    {
        const auto& s = continuousSpec (k);
        const auto c = continuousCentre (k);
        const auto f = uiFont (15.0f, true);
        const float r0 = s.radius + 8.0f;
        const int steps = juce::roundToInt ((s.maxV - s.minV) / s.tickStep);
        for (int i = 0; i <= steps; ++i)
        {
            const float v = s.minV + s.tickStep * (float) i;
            const float a = continuousAngle (k, v);
            const bool major = std::abs (std::fmod (v - s.minV, s.labelStep)) < 1.0e-3f;
            tick (g, p, c, r0, major ? r0 + 8.0f : r0 + 5.0f, a, major ? 1.8f : 1.2f, major ? p.ink : p.inkDim);
            if (major)
            {
                const juce::String t = (v > 0.0f && s.plusSign) ? "+" + juce::String (juce::roundToInt (v)) : juce::String (juce::roundToInt (v));
                const float w = textWidth (f, t) + 4.0f;
                const float r = labelRadius (a, 0.5f * w, 0.5f * geo::kLabelH, r0 + 10.0f);
                engrave (g, p, t, Rect (w, geo::kLabelH).withCentre (polar (c, r, a)), f, J::centred, p.ink, "scale");
            }
        }
        engrave (g, p, s.caption, { c.x - 75.0f, c.y + geo::kCaptionDy, 150.0f, geo::kCaptionH },
                 uiFont (16.0f, true).withExtraKerningFactor (0.06f), J::centred, p.ink, "caption");
        solid (Rect (2.0f * s.radius, 2.0f * s.radius).withCentre (c), true, "cap");
        solid (wellBox (c), false, "well");
    }

    // ---- lamps with their names in the upper corners
    {
        const auto f = uiFont (15.0f, true);
        auto cornerLamp = [&] (float x, const juce::String& name)
        {
            const float w = textWidth (f, name) + 4.0f;
            engrave (g, p, name, { x - 14.0f - w, geo::kLampY - 9.0f, w, 18.0f }, f, J::centredRight, p.ink, "lamp");
            solid (Rect (2.0f * geo::kLampR + 4.0f, 2.0f * geo::kLampR + 4.0f).withCentre ({ x, geo::kLampY }), true, "lamp");
        };
        cornerLamp (geo::kHeatLampX, "HEAT");
        cornerLamp (geo::kOverLampX, "OVER");
    }

    // ---- meters
    drawMeterFace (g, p, true);
    drawMeterFace (g, p, false);
    recordText ("L", legendBox (false), uiFont (15.0f, true), J::centredLeft, "grFace");     // drawn by the needles (LINK off)
    recordText ("R", legendBox (true), uiFont (15.0f, true), J::centredLeft, "grFace");

    // ---- lower tier: section titles
    {
        const auto tf = uiFont (22.0f, true).withExtraKerningFactor (0.12f);
        for (auto [t, x0, lampX] : { std::tuple<const char*, float, float> { "COMPRESS", geo::kLeft, geo::kCompLampX },
                                     std::tuple<const char*, float, float> { "LIMIT", geo::kGroove1, geo::kLimLampX } })
        {
            engrave (g, p, t, { x0 + 18.0f, geo::kTitleY, textWidth (tf, t) + 8.0f, geo::kTitleH }, tf, J::centredLeft, p.ink, "section");
            solid (Rect (2.0f * geo::kSectionLampR + 4.0f, 2.0f * geo::kSectionLampR + 4.0f).withCentre ({ lampX, geo::kSectionLampY }), true, "lamp");
        }
    }

    // ---- stepped knobs: the numbers by their positions, caption
    for (int k = 0; k < kNumStepKnobs; ++k)
    {
        const auto& s = steppedSpec (k);
        const auto c = steppedCentre (k);
        const auto f = uiFont (15.0f, true);
        for (int i = 0; i < s.labels.size(); ++i)
            engrave (g, p, s.labels[i], steppedLabelBox (k, i), f, J::centred, p.ink, "scale");
        engrave (g, p, s.caption, { c.x - 75.0f, c.y + geo::kCaptionDy, 150.0f, geo::kCaptionH },
                 uiFont (16.0f, true).withExtraKerningFactor (0.06f), J::centred, p.ink, "caption");
        solid (Rect (2.0f * geo::kCapR, 2.0f * geo::kCapR).withCentre (c), true, "cap");
        solid (wellBox (c), false, "well");
    }

    // ---- levers: names (the levers, their lamps and FAST / SLOW are moving parts)
    {
        const auto f = uiFont (16.0f, true);
        for (int k = 0; k < kNumLevers; ++k)
        {
            const auto& s = leverSpec (k);
            const auto c = s.centre;
            if (k == kLinkLever || k == kBypassLever)
                engrave (g, p, s.caption, { 1046.0f, k == kLinkLever ? 318.0f : 462.0f, 80.0f, 20.0f }, f, J::centred, p.ink, "master");
            else if (k == kSatLever)
                engrave (g, p, s.caption, { geo::kSatX - 30.0f, geo::kSatNameY, 60.0f, 20.0f }, f, J::centred, p.ink, "switch");
            else
            {
                const float w = textWidth (f, s.caption) + 4.0f;
                engrave (g, p, s.caption, { c.x - 18.0f - w, c.y - 10.0f, w, 20.0f }, f, J::centredRight, p.ink, "switch");
            }
            solid ({ c.x - geo::kLeverHalfW, c.y - geo::kLeverHalfH, 2.0f * geo::kLeverHalfW, 2.0f * geo::kLeverHalfH }, false, "lever");
            if (s.twoWay)
            {
                const auto fs = uiFont (15.0f, true);
                recordText ("FAST", attackLabelBox (k, true), fs, J::centredLeft, "switch");    // drawn by the lever
                recordText ("SLOW", attackLabelBox (k, false), fs, J::centredLeft, "switch");
            }
            else
            {
                solid (Rect (2.0f * geo::kLampR + 4.0f, 2.0f * geo::kLampR + 4.0f).withCentre (s.lamp), true, "lamp");
            }
        }
    }

    // ---- hint bar
    g.setColour (p.bar);
    g.fillRect (0.0f, geo::kHintTop, W, (float) geo::kHeight - geo::kHintTop);
    g.setColour (shade);
    g.fillRect (0.0f, geo::kHintTop, W, 1.0f);
}

} // namespace kohaku
