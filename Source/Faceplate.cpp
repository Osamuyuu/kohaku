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

    // A part of the full panel drawn at its place in the view. The logs hold where things are seen
    juce::AffineTransform unit;
    struct Unit
    {
        Unit (juce::Graphics& gr, const juce::AffineTransform& t) : g (gr)
        {
            g.saveState();
            g.addTransform (t);
            unit = t;
        }
        ~Unit()
        {
            g.restoreState();
            unit = {};
        }
        juce::Graphics& g;
    };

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

    juce::Font lampNameFont (ViewId view)
    {
        return view == ViewId::Simple ? uiFont (lettering (view).name / geo::kSimpleMasterScale, true) : uiFont (lettering (view).small, true);
    }
    juce::Font sectionTitleFont() { return uiFont (22.0f, true).withExtraKerningFactor (0.12f); }

    void solid (const Rect& r, bool circle, const juce::String& name) { solidsLog().push_back ({ r.transformedBy (unit), circle, name }); }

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

    /** 0 VU = +4 dBu, in dBFS through the level alignment. */
    juce::String zeroVuText() { return "0 VU = " + juce::String (juce::roundToInt (4.0 - kDbuAtFullScale)) + " dBFS"; }

    juce::String vuNumber (float v) { return v > 0.0f ? "+" + juce::String (juce::roundToInt (v)) : juce::String (juce::roundToInt (v)); }

    void drawMeterFace (juce::Graphics& g, const Palette& p, bool gr, ViewId view)
    {
        const bool simple = view == ViewId::Simple;
        const auto& sizes = lettering (view);
        const float enlarged = simple ? geo::kSimpleMeterScale : 1.0f;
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

        const juce::String grp = gr ? "grFace" : "outFace";
        // the band under the face: what the meter shows
        {
            const Rect band (window.getX(), face.getBottom(), window.getWidth(), window.getBottom() - face.getBottom());
            g.setColour (juce::Colours::white.withAlpha (0.14f));
            g.fillRect (band.reduced (geo::kFaceInset, 0.0f).withHeight (0.8f));
            const auto name = uiFont (sizes.name / enlarged, true).withExtraKerningFactor (gr || simple ? 0.06f : 0.0f);
            const auto text = simple ? juce::String (gr ? "GAIN REDUCTION" : "OUTPUT LEVEL") : gr ? juce::String ("GAIN REDUCTION") : zeroVuText();
            const float w = textWidth (name, text) + 2.0f;
            if (! simple)
            {
                print (g, text, Rect (w, band.getHeight()).withCentre (band.getCentre()), name, J::centred, p.meterFaceHi, grp);
            }
            else
            {
                const auto words = uiFont (sizes.words / enlarged);
                const auto say = ko (gr ? u8"지금 누르는 양" : u8"지금 나가는 크기");
                const float gap = 10.0f, w2 = textWidth (words, say) + 2.0f, x = band.getCentreX() - 0.5f * (w + gap + w2);
                print (g, text, { x, band.getY(), w, band.getHeight() }, name, J::centredLeft, p.meterFaceHi, grp);
                print (g, say, { x + w + gap, band.getY(), w2, band.getHeight() }, words, J::centredLeft, p.meterFaceHi, grp);
            }
        }

        g.saveState();
        g.reduceClipRegion (face.toNearestInt());
        const auto fNum = uiFont (sizes.meterNumber / enlarged, true);
        const float numH = fNum.getHeight() + 0.5f;
        juce::Path arc;
        arc.addCentredArc (pivot.x, pivot.y, geo::kArcR, geo::kArcR, 0.0f, rad (-geo::kNeedleMaxDeg), rad (geo::kNeedleMaxDeg), true);
        g.setColour (p.meterInk);
        g.strokePath (arc, juce::PathStrokeType (2.0f));
        print (g, gr ? "dB" : "VU", { face.getX() + 8.0f, face.getY() + 4.0f, 34.0f, numH }, fNum, J::centredLeft, p.meterInk, grp);
        struct T { float v; bool label; };
        // a wide number at the side stands further out than one at the top: clear of the needle's tip
        auto numberBox = [&] (const juce::String& s, float a)
        {
            const float w = textWidth (fNum, s) + 2.0f, r = juce::jmax (geo::kNumberR, labelRadius (a, 0.5f * w, 0.28f * fNum.getHeight(), geo::kNeedleLen + 3.0f));
            return Rect (w, numH).withCentre (polar (pivot, r, a));
        };
        if (gr)
        {
            for (auto t : { T { 0, true }, T { 1, true }, T { 2, true }, T { 3, false }, T { 4, true }, T { 6, true }, T { 8, false },
                            T { 10, true }, T { 14, false }, T { 20, true } })
            {
                const float a = rad (needleDeg (grProportion (t.v)));
                const auto a0 = polar (pivot, geo::kArcR, a), a1 = polar (pivot, geo::kArcR + (t.label ? 9.0f : 6.0f), a);
                g.setColour (p.meterInk);
                g.drawLine (a0.x, a0.y, a1.x, a1.y, t.label ? 2.0f : 1.4f);
                if (t.label)
                {
                    const juce::String s (juce::roundToInt (t.v));
                    print (g, s, numberBox (s, a), fNum, J::centred, p.meterInk, grp);
                }
            }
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
                const auto a0 = polar (pivot, geo::kArcR, a), a1 = polar (pivot, geo::kArcR + (t.label ? 9.0f : t.v > 0.0f ? 8.5f : 6.0f), a);
                g.setColour (t.v > 0.0f ? p.meterRed : p.meterInk);
                g.drawLine (a0.x, a0.y, a1.x, a1.y, t.label ? 2.0f : 1.4f);
                if (t.label)
                {
                    const auto s = vuNumber (t.v);
                    print (g, s, numberBox (s, a), fNum, J::centred, t.v >= 0.0f ? p.meterRed : p.meterInk, grp);
                }
            }
            if (simple)     // (on the band in the full panel)
            {
                const auto small = uiFont (sizes.small / enlarged);
                const float h = small.getHeight() + 0.5f, w = textWidth (small, "-18 dBFS") + 2.0f, x = face.getRight() - 6.0f - w;
                print (g, zeroVuText().upToFirstOccurrenceOf ("=", true, false), { x, face.getY() + 4.0f, w, h }, small, J::centredRight, p.meterInk, grp);
                print (g, zeroVuText().fromFirstOccurrenceOf ("= ", false, false), { x, face.getY() + 4.0f + h, w, h }, small, J::centredRight, p.meterInk, grp);
            }
        }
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
    const float w = textWidth (font, text), scale = unit.mat00;   // (a unit is enlarged and moved, never turned)
    // ink height: about the cap height plus a little of the descent (the box check uses the font's full height)
    engraveLog().push_back ({ text, box.transformedBy (unit),
                              inkRect (box, w, font.getAscent() * 0.78f + font.getDescent() * 0.3f, just).transformedBy (unit), w * scale,
                              font.getHeight() * scale, group });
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
    const float w = textWidth (uiFont (geo::kScaleFont, true), s.labels[k]) + 2.0f;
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
    const auto f = uiFont (lettering (ViewId::Full).small, true);
    const juce::String t = up ? "FAST" : "SLOW";
    return { c.x + 16.0f, c.y + (up ? -28.0f : 9.0f), textWidth (f, t) + 4.0f, 19.0f };
}

juce::Rectangle<float> knobNameBox (juce::Point<float> c) { return Rect (150.0f, 22.0f).withCentre ({ c.x, c.y + geo::kNameDy }); }

juce::Rectangle<float> leverNameBox (int lever, ViewId view)
{
    const bool simple = view == ViewId::Simple;
    const auto& s = leverSpec (lever);
    const auto c = s.centre;
    if (! simple && (lever == kLinkLever || lever == kBypassLever))
        return Rect (80.0f, 20.0f).withCentre ({ c.x + 12.0f, c.y - (lever == kLinkLever ? 44.0f : 50.0f) });
    if (lever == kSatLever)
        return { geo::kSatX - 30.0f, geo::kSatNameY, 60.0f, 20.0f };
    const float w = textWidth (uiFont (lettering (view).name / (simple ? geo::kSimpleMasterScale : 1.0f), true), s.caption) + 4.0f;
    return { c.x - 18.0f - w, c.y - 10.0f, w, 20.0f };
}

juce::Rectangle<float> lampNameBox (bool over, ViewId view)
{
    const auto f = lampNameFont (view);
    const float w = textWidth (f, over ? "OVER" : "HEAT") + 4.0f, h = f.getHeight() + 0.5f;
    return { (over ? geo::kOverLampX : geo::kHeatLampX) - 14.0f - w, geo::kLampY - 0.5f * h, w, h };
}

juce::Rectangle<float> sectionTitleBox (bool limit)
{
    return { (limit ? geo::kGroove1 : geo::kLeft) + 18.0f, geo::kTitleY, textWidth (sectionTitleFont(), limit ? "LIMIT" : "COMPRESS") + 8.0f, geo::kTitleH };
}

juce::Rectangle<float> meterWindow (bool gr) { return { gr ? geo::kGrMeterX : geo::kVuMeterX, geo::kMeterY, geo::kMeterW, geo::kMeterH }; }
juce::Rectangle<float> meterFace (bool gr) { return meterWindow (gr).withHeight (geo::kBandDy).withTrimmedTop (geo::kFaceInset).reduced (geo::kFaceInset, 0.0f); }
juce::Point<float> meterPivot (bool gr) { return { meterWindow (gr).getCentreX(), geo::kMeterY + geo::kPivotDy }; }

float grProportion (float grDb) noexcept
{
    return std::log10 (1.0f + juce::jmax (0.0f, grDb) / 2.0f) / std::log10 (11.0f);
}

float grFromProportion (float proportion) noexcept { return 2.0f * (std::pow (11.0f, juce::jmax (0.0f, proportion)) - 1.0f); }

float vuProportion (float vu) noexcept { return std::pow (10.0f, (vu - 3.0f) / 20.0f); }

float needleDeg (float proportion) noexcept { return -geo::kNeedleMaxDeg + 2.0f * geo::kNeedleMaxDeg * proportion; }

juce::Rectangle<float> legendBox (bool right)
{
    const auto face = meterFace (true);
    return { face.getX() + (right ? 25.0f : 8.0f), face.getBottom() - 23.0f, 15.0f, 19.0f };
}

//==============================================================================
const Lettering& lettering (ViewId view) noexcept
{
    static const Lettering full { 18.7f, 20.0f, 20.0f, 17.3f, 17.3f }, simple { 24.0f, 26.7f, 20.0f, 23.0f, 18.7f };
    return view == ViewId::Full ? full : simple;
}

bool isSteppedShown (int knob, ViewId view) noexcept
{
    return view == ViewId::Full || knob == kThreshKnob || knob == kRatioKnob || knob == kGainKnob;
}

bool isLeverShown (int lever, ViewId view) noexcept { return view == ViewId::Full || lever == kBypassLever; }

namespace
{
    juce::AffineTransform moved (Pt from, Pt to, float scale)
    {
        return juce::AffineTransform::translation (-from.x, -from.y).scaled (scale).translated (to.x, to.y);
    }

    float simpleSteppedX (int knob) { return knob == kThreshKnob ? geo::kSimpleThreshX : knob == kRatioKnob ? geo::kSimpleRatioX : geo::kSimpleGainX; }
    float simpleContinuousX (int knob) { return knob == kDriveKnob ? geo::kSimpleDriveX : knob == kMixKnob ? geo::kSimpleMixX : geo::kSimpleOutputX; }
}

juce::AffineTransform placeStepped (int knob, ViewId view)
{
    return view == ViewId::Full ? juce::AffineTransform() : moved (steppedCentre (knob), { simpleSteppedX (knob), geo::kSimpleKnobY }, geo::kSimpleKnobScale);
}

juce::AffineTransform placeContinuous (int knob, ViewId view)
{
    return view == ViewId::Full ? juce::AffineTransform() : moved (continuousCentre (knob), { simpleContinuousX (knob), geo::kSimpleKnobY }, geo::kSimpleKnobScale);
}

juce::AffineTransform placeMeter (bool gr, ViewId view)
{
    return view == ViewId::Full ? juce::AffineTransform()
                                : moved (meterWindow (gr).getPosition(), { gr ? geo::kSimpleGrX : geo::kSimpleVuX, geo::kSimpleMeterY }, geo::kSimpleMeterScale);
}

juce::AffineTransform placeMasterLever (ViewId view)
{
    return view == ViewId::Full ? juce::AffineTransform()
                                : moved (leverSpec (kBypassLever).centre, { geo::kSimpleMasterX - 11.0f, geo::kSimpleLeverY }, geo::kSimpleMasterScale);
}

juce::AffineTransform placeOverLamp (ViewId view)
{
    return view == ViewId::Full ? juce::AffineTransform()
                                : moved ({ geo::kOverLampX, geo::kLampY }, { geo::kSimpleMasterX + 30.0f, geo::kSimpleOverY }, geo::kSimpleMasterScale);
}

juce::Rectangle<int> steppedWellBox (int knob, ViewId view) { return wellBox (steppedCentre (knob)).transformedBy (placeStepped (knob, view)).toNearestInt(); }
juce::Rectangle<int> continuousWellBox (int knob, ViewId view) { return wellBox (continuousCentre (knob)).transformedBy (placeContinuous (knob, view)).toNearestInt(); }

juce::Rectangle<int> headerButtonBox (int button)
{
    struct Room { const char* widest; float around, gap; };      // (gap: to the button on its right)
    static const Room rooms[kNumHeaderButtons] = { { "", 0.0f, 0.0f }, { "Full (8)", 26.0f, 10.0f }, { "Simple", 26.0f, 0.0f }, { "Redo", 26.0f, 16.0f },
                                                   { "Undo", 26.0f, 6.0f }, { "Copy to A", 26.0f, 16.0f }, { "B", 34.0f, 6.0f }, { "A", 34.0f, 6.0f } };
    const auto f = uiFont (kButtonFont, true);
    float x = geo::kButtonsRight - geo::kButtonH, w = geo::kButtonH;
    for (int k = 1; k <= button; ++k)
    {
        w = std::ceil (textWidth (f, rooms[k].widest)) + rooms[k].around;
        x -= rooms[k].gap + w;
    }
    return Rect (x, geo::kButtonsY, w, geo::kButtonH).toNearestInt();
}

juce::Rectangle<int> wordsBox (int words)
{
    const float x[] = { geo::kSimpleDriveX, geo::kSimpleThreshX, geo::kSimpleRatioX, geo::kSimpleGainX, geo::kSimpleMixX, geo::kSimpleOutputX,
                        geo::kSimpleMasterX, geo::kSimpleMasterX, geo::kSimpleRatioX };
    const float y = words == kInWords ? geo::kSimpleLeverY + 64.0f : words == kOverWords ? geo::kSimpleOverY + 30.0f : geo::kSimpleKnobY + geo::kSimpleWordsDy;
    const float w = words == kMixWords ? 176.0f : words == kOutputWords ? 136.0f : words == kInWords || words == kOverWords ? 300.0f : words == kCompOffWords ? 560.0f : 188.0f;
    return Rect (w, geo::kSimpleWordsH).withCentre ({ x[words], y }).toNearestInt();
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
    g.strokePath (pointer, juce::PathStrokeType (0.075f * R), turn);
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
void drawFaceplate (juce::Graphics& g, const Palette& p, ViewId view)
{
    const bool simple = view == ViewId::Simple;
    const auto& sizes = lettering (view);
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
    {
        const float across = simple ? geo::kSimpleGrooveY : geo::kGrooveY, top = simple ? geo::kSimpleGrooveTop : geo::kGrooveTop;
        g.setColour (shade);
        g.fillRect (geo::kLeft, across - 0.5f, geo::kRight - geo::kLeft, 1.0f);
        g.setColour (shine);
        g.fillRect (geo::kLeft, across + 0.5f, geo::kRight - geo::kLeft, 1.0f);
        for (float x : { simple ? geo::kSimpleGroove1 : geo::kGroove1, simple ? geo::kSimpleGroove2 : geo::kGroove2 })
        {
            g.setColour (shade);
            g.fillRect (x - 0.5f, top, 1.0f, geo::kGrooveBottom - top);
            g.setColour (shine);
            g.fillRect (x + 0.5f, top, 1.0f, geo::kGrooveBottom - top);
        }
        if (simple)      // between OVER and the master IN
        {
            g.setColour (shade);
            g.fillRect (geo::kSimpleMasterX - 100.0f, geo::kSimpleMasterGrooveY - 0.5f, 200.0f, 1.0f);
            g.setColour (shine);
            g.fillRect (geo::kSimpleMasterX - 100.0f, geo::kSimpleMasterGrooveY + 0.5f, 200.0f, 1.0f);
        }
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
        // the words after it are spaced out as far as the buttons leave room
        const juce::String subText ("DIODE BRIDGE COMPRESSOR");
        auto sub = uiFont (sizes.small);
        const float x = 120.0f + tw + 22.0f, room = (float) headerButtonBox (simple ? kUndoBox : kABox).getX() - 20.0f - x;
        const float spacing = (room - textWidth (sub, subText)) / ((float) subText.length() * sub.getHeight());
        sub.setExtraKerningFactor (juce::jlimit (0.0f, 0.1f, spacing));
        if (spacing > 0.0f)
            engrave (g, p, subText, { x, 20.0f, textWidth (sub, subText) + 8.0f, 50.0f }, sub, J::centredLeft, p.inkDim, "title");
    }

    const float knobScale = simple ? geo::kSimpleKnobScale : 1.0f;
    const auto nameFont = uiFont (sizes.name / knobScale, true).withExtraKerningFactor (0.06f);
    auto engraveName = [&] (const juce::String& name, Pt c)
    {
        engrave (g, p, name, knobNameBox (c), nameFont, J::centred, p.ink, "caption");
    };

    // ---- continuous knobs: scale, name (the cap and the value well are moving parts)
    for (int k = 0; k < kNumContKnobs; ++k)
    {
        const Unit placed (g, placeContinuous (k, view));
        const auto& s = continuousSpec (k);
        const auto c = continuousCentre (k);
        const auto f = uiFont (geo::kScaleFont, true);
        const float r0 = s.radius + 8.0f;
        const int steps = juce::roundToInt ((s.maxV - s.minV) / s.tickStep);
        for (int i = 0; i <= steps; ++i)
        {
            const float v = s.minV + s.tickStep * (float) i;
            const float a = continuousAngle (k, v);
            const bool major = std::abs (std::fmod (v - s.minV, s.labelStep)) < 1.0e-3f;
            tick (g, p, c, r0, major ? r0 + 8.0f : r0 + 5.0f, a, major ? 2.0f : 1.4f, major ? p.ink : p.inkDim);
            if (major)
            {
                const juce::String t = (v > 0.0f && s.plusSign) ? "+" + juce::String (juce::roundToInt (v)) : juce::String (juce::roundToInt (v));
                const float w = textWidth (f, t) + 2.0f;
                const float r = labelRadius (a, 0.5f * w, 0.5f * geo::kLabelH, r0 + 10.0f);
                engrave (g, p, t, Rect (w, geo::kLabelH).withCentre (polar (c, r, a)), f, J::centred, p.ink, "scale");
            }
        }
        engraveName (s.caption, c);
        solid (Rect (2.0f * s.radius, 2.0f * s.radius).withCentre (c), true, "cap");
        solid (wellBox (c), false, "well");
    }

    // ---- stepped knobs: the numbers by their positions, name
    for (int k = 0; k < kNumStepKnobs; ++k)
    {
        if (! isSteppedShown (k, view))
            continue;
        const Unit placed (g, placeStepped (k, view));
        const auto& s = steppedSpec (k);
        const auto c = steppedCentre (k);
        const auto f = uiFont (geo::kScaleFont, true);
        for (int i = 0; i < s.labels.size(); ++i)
            engrave (g, p, s.labels[i], steppedLabelBox (k, i), f, J::centred, p.ink, "scale");
        engraveName (s.caption, c);
        solid (Rect (2.0f * geo::kCapR, 2.0f * geo::kCapR).withCentre (c), true, "cap");
        solid (wellBox (c), false, "well");
    }

    // ---- meters
    for (bool gr : { true, false })
    {
        const Unit placed (g, placeMeter (gr, view));
        drawMeterFace (g, p, gr, view);
        if (gr)
        {
            const auto f = uiFont (sizes.meterNumber / (simple ? geo::kSimpleMeterScale : 1.0f), true);
            recordText ("L", legendBox (false), f, J::centredLeft, "grFace");     // drawn by the needles (LINK off)
            recordText ("R", legendBox (true), f, J::centredLeft, "grFace");
        }
    }

    // ---- lamps with their names in the upper corners
    {
        auto cornerLamp = [&] (bool over)
        {
            engrave (g, p, over ? "OVER" : "HEAT", lampNameBox (over, view), lampNameFont (view), J::centredRight, p.ink, "lamp");
            solid (Rect (2.0f * geo::kLampR + 4.0f, 2.0f * geo::kLampR + 4.0f).withCentre ({ over ? geo::kOverLampX : geo::kHeatLampX, geo::kLampY }), true, "lamp");
        };
        if (! simple)
            cornerLamp (false);
        const Unit placed (g, placeOverLamp (view));
        cornerLamp (true);
    }

    // ---- lower tier: section titles
    if (! simple)
    {
        for (bool limit : { false, true })
        {
            engrave (g, p, limit ? "LIMIT" : "COMPRESS", sectionTitleBox (limit), sectionTitleFont(), J::centredLeft, p.ink, "section");
            solid (Rect (2.0f * geo::kSectionLampR + 4.0f, 2.0f * geo::kSectionLampR + 4.0f).withCentre ({ limit ? geo::kLimLampX : geo::kCompLampX, geo::kSectionLampY }), true, "lamp");
        }
    }

    // ---- levers: names (the levers, their lamps and FAST / SLOW are moving parts)
    for (int k = 0; k < kNumLevers; ++k)
    {
        if (! isLeverShown (k, view))
            continue;
        const Unit placed (g, k == kBypassLever ? placeMasterLever (view) : juce::AffineTransform());
        const auto f = uiFont (sizes.name / (simple ? geo::kSimpleMasterScale : 1.0f), true);
        const auto& s = leverSpec (k);
        const auto c = s.centre;
        const bool above = ! simple && (k == kLinkLever || k == kBypassLever);
        engrave (g, p, s.caption, leverNameBox (k, view), f, above || k == kSatLever ? J::centred : J::centredRight, p.ink, above ? "master" : "switch");
        solid ({ c.x - geo::kLeverHalfW, c.y - geo::kLeverHalfH, 2.0f * geo::kLeverHalfW, 2.0f * geo::kLeverHalfH }, false, "lever");
        if (s.twoWay)
        {
            const auto fs = uiFont (sizes.small, true);
            recordText ("FAST", attackLabelBox (k, true), fs, J::centredLeft, "switch");    // drawn by the lever
            recordText ("SLOW", attackLabelBox (k, false), fs, J::centredLeft, "switch");
        }
        else
        {
            solid (Rect (2.0f * geo::kLampR + 4.0f, 2.0f * geo::kLampR + 4.0f).withCentre (s.lamp), true, "lamp");
        }
    }

    // ---- hint bar
    g.setColour (p.bar);
    g.fillRect (0.0f, geo::kHintTop, W, (float) geo::kHeight - geo::kHintTop);
    g.setColour (shade);
    g.fillRect (0.0f, geo::kHintTop, W, 1.0f);
}

} // namespace kohaku
