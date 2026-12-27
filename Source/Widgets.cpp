#include "Widgets.h"

#include <utility>

namespace kohaku
{

namespace
{
    int redraws = 0;

    float plainValue (juce::RangedAudioParameter* p) { return p->convertFrom0to1 (p->getValue()); }

    juce::Path makeGear (float cx, float cy, float outerR)
    {
        juce::Path gear;
        const int teeth = 8;
        const float innerR = outerR * 0.74f, holeR = outerR * 0.36f;
        const float step = juce::MathConstants<float>::twoPi / (float) teeth;
        for (int k = 0; k < teeth; ++k)
        {
            const float a = (float) k * step;
            const auto p0 = polar ({ cx, cy }, innerR, a - step * 0.30f);
            if (k == 0) gear.startNewSubPath (p0);
            else        gear.lineTo (p0);
            gear.lineTo (polar ({ cx, cy }, outerR, a - step * 0.17f));
            gear.lineTo (polar ({ cx, cy }, outerR, a + step * 0.17f));
            gear.lineTo (polar ({ cx, cy }, innerR, a + step * 0.30f));
        }
        gear.closeSubPath();
        gear.addEllipse (cx - holeR, cy - holeR, holeR * 2.0f, holeR * 2.0f);
        gear.setUsingNonZeroWinding (false);
        return gear;
    }

    juce::Colour lampColour (const Palette& p, int index)
    {
        return index == 1 ? p.lampHeatOn : index == 2 ? p.lampRedOn : p.lampOn;
    }

    /** The up and down of a wheel message (a Mac turns it sideways while Shift is down). */
    float verticalWheel (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
    {
        const float d = w.deltaY == 0.0f && e.mods.isShiftDown() ? w.deltaX : w.deltaY;
        return w.isReversed ? -d : d;
    }
}

void redraw (juce::Component& c)
{
    ++redraws;
    c.repaint();
}

int getRedrawCount() noexcept { return redraws; }

bool isFine (const juce::ModifierKeys& m) noexcept { return m.isCtrlDown() || m.isCommandDown() || m.isShiftDown(); }

//==============================================================================
SteppedKnob::SteppedKnob (juce::AudioProcessorValueTreeState& state, int k)
    : param (state.getParameter (steppedSpec (k).paramID)), knob (k), n (steppedSpec (k).n),
      attachment (*param, [this] (float v) { shown (v); }, nullptr)
{
    jassert (param != nullptr);
    index = juce::jlimit (0, n - 1, juce::roundToInt (plainValue (param)));
    shownDeg = stepAngleDeg (n, index);
    attachment.sendInitialUpdate();
}

SteppedKnob::~SteppedKnob()
{
    if (gestureOpen)       // closed in the middle of a drag: the host must not be left with an open gesture
        attachment.endGesture();
}

juce::Rectangle<int> SteppedKnob::boundsFor (int k)
{
    juce::Rectangle<float> r = juce::Rectangle<float> (2.0f * geo::kCapR + 6.0f, 2.0f * geo::kCapR + 6.0f).withCentre (steppedCentre (k));
    for (const auto& h : steppedHitShapes (k))
        r = r.getUnion (h.r);
    return r.expanded (2.0f).getSmallestIntegerContainer();
}

float SteppedKnob::pixelsPerStep (int numPositions) noexcept
{
    return juce::jlimit (12.0f, 24.0f, 160.0f / (float) juce::jmax (1, numPositions - 1));
}

juce::Point<float> SteppedKnob::capCentre() const { return steppedCentre (knob) - getPosition().toFloat(); }

juce::Point<float> SteppedKnob::labelCentre (int k) const { return steppedLabelBox (knob, k).getCentre() - getPosition().toFloat(); }

juce::Point<float> SteppedKnob::dotCentre (int i) const
{
    return polar (steppedCentre (knob), geo::kDotR, rad (stepAngleDeg (n, i))) - getPosition().toFloat();
}

SteppedKnob::Hit SteppedKnob::hitAt (juce::Point<float> local, int& which) const
{
    const auto p = local + getPosition().toFloat();
    const auto& s = steppedSpec (knob);
    for (int k = 0; k < s.labels.size(); ++k)
        if (steppedLabelBox (knob, k).expanded (3.0f).contains (p))
        {
            which = s.labelAt[(size_t) k];
            return Hit::label;
        }
    for (int i = 0; i < n; ++i)
        if (p.getDistanceFrom (polar (steppedCentre (knob), geo::kDotR, rad (stepAngleDeg (n, i)))) <= 6.0f)
        {
            which = i;
            return Hit::dot;
        }
    if (p.getDistanceFrom (steppedCentre (knob)) <= geo::kCapR + 6.0f)
    {
        which = -1;
        return Hit::cap;
    }
    return Hit::none;
}

bool SteppedKnob::hitTest (int x, int y)
{
    int which = 0;
    return hitAt ({ (float) x + 0.5f, (float) y + 0.5f }, which) != Hit::none;
}

void SteppedKnob::shown (float value)
{
    const int i = juce::jlimit (0, n - 1, juce::roundToInt (value));
    if (i == index)
        return;
    index = i;
    const float to = stepAngleDeg (n, index);
    if (animate)
        speedDegPerS = std::abs (to - shownDeg) / 0.060f;       // there in 60 ms
    else
        shownDeg = to;
    redraw (*this);
}

void SteppedKnob::tick (float dt)
{
    const float to = stepAngleDeg (n, index);
    if (shownDeg == to)
        return;
    const float step = juce::jmax (0.5f, speedDegPerS * dt);
    shownDeg = shownDeg < to ? juce::jmin (to, shownDeg + step) : juce::jmax (to, shownDeg - step);
    redraw (*this);
}

void SteppedKnob::setAnimationForTesting (bool shouldAnimate)
{
    animate = shouldAnimate;
    if (! animate)
    {
        shownDeg = stepAngleDeg (n, index);
        repaint();
    }
}

void SteppedKnob::setIndexAsCompleteGesture (int i)
{
    attachment.setValueAsCompleteGesture ((float) juce::jlimit (0, n - 1, i));
}

void SteppedKnob::paint (juce::Graphics& g)
{
    const auto& p = pal();
    for (int i = 0; i < n; ++i)
    {
        const auto d = dotCentre (i);
        if (i == index)
        {
            g.setColour (p.lampOn.withAlpha (0.35f));
            g.fillEllipse (d.x - 6.5f, d.y - 6.5f, 13.0f, 13.0f);
            g.setColour (p.lampOn);
            g.fillEllipse (d.x - 4.0f, d.y - 4.0f, 8.0f, 8.0f);
            g.setColour (p.light ? p.capEdge : p.pointer);      // the ring that sets it off from the panel
            g.drawEllipse (d.x - 4.0f, d.y - 4.0f, 8.0f, 8.0f, 1.6f);
        }
        else
        {
            g.setColour (p.inkDim.withAlpha (0.8f));
            g.fillEllipse (d.x - 2.0f, d.y - 2.0f, 4.0f, 4.0f);
        }
    }
    drawCap (g, p, capCentre(), geo::kCapR, rad (shownDeg));
}

// (the value changes on mouse-up or while dragging, not on mouse-down)
void SteppedKnob::mouseDown (const juce::MouseEvent& e)
{
    if (! e.mods.isLeftButtonDown())
        return;
    downIndex = index;
    held = true;
    moved = false;
    lastPos = e.position;
    travel = 0.0f;
    wheelSum = 0.0f;
    wheelUnits = 0;
}

void SteppedKnob::mouseDrag (const juce::MouseEvent& e)
{
    if (! held)
        return;
    if (e.position.getDistanceFrom (e.mouseDownPosition) >= 4.0f)
        moved = true;
    const float px = pixelsPerStep (n);
    const auto d = e.position - lastPos;
    lastPos = e.position;
    if (isFine (e.mods))       // (what went past an end stop would take three times as long to come back)
        travel = juce::jlimit (-px * (float) downIndex, px * (float) (n - 1 - downIndex), travel);
    travel += (d.x - d.y) * (isFine (e.mods) ? kFineDrag : 1.0f);       // up and right = more
    const int wanted = juce::jlimit (0, n - 1, downIndex + (int) (travel / px));      // (towards zero)
    if (wanted != index)
    {
        if (! gestureOpen)
        {
            attachment.beginGesture();
            gestureOpen = true;
        }
        attachment.setValueAsPartOfGesture ((float) wanted);
    }
}

void SteppedKnob::mouseUp (const juce::MouseEvent& e)
{
    if (! held)
        return;
    held = false;
    if (gestureOpen)
    {
        attachment.endGesture();
        gestureOpen = false;
        if (onEdited) onEdited();
        return;
    }
    if (moved)
        return;
    int which = 0;
    switch (hitAt (e.position, which))
    {
        case Hit::label:
        case Hit::dot:
            setIndexAsCompleteGesture (which);
            break;
        case Hit::cap:
            if (n <= 3)
                setIndexAsCompleteGesture ((index + (e.mods.isShiftDown() ? n - 1 : 1)) % n);
            break;
        case Hit::none:
            return;
    }
    if (onEdited) onEdited();
}

void SteppedKnob::mouseDoubleClick (const juce::MouseEvent& e)
{
    int which = 0;
    if (! e.mods.isLeftButtonDown() || hitAt (e.position, which) != Hit::cap)
        return;      // a number or a dot double-clicked is still that number
    setIndexAsCompleteGesture (steppedSpec (knob).defaultIndex);
    if (onEdited) onEdited();
}

void SteppedKnob::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    const float delta = verticalWheel (e, w);
    if (delta == 0.0f || e.mods.isAnyMouseButtonDown())
        return;
    const auto now = e.eventTime.toMilliseconds();
    if (now - lastWheelMs > 1000)       // a new scroll
    {
        wheelSum = 0.0f;
        wheelUnits = 0;
    }
    lastWheelMs = now;
    int direction = 0;
    if (! w.isSmooth)
    {
       #if JUCE_WINDOWS
        // JUCE hands on every wheel message as 0.5 * its WHEEL_DELTA units / 256. A notch is one message of 120 (or
        // more) and moves one position; a precision touchpad or a fine wheel sends many small ones, which add up
        const int units = juce::roundToInt (delta * 512.0f);
        if (std::abs (units) >= 120)
        {
            direction = units > 0 ? 1 : -1;
            wheelUnits = 0;
        }
        else
        {
            if (wheelUnits != 0 && (wheelUnits > 0) != (units > 0))
                wheelUnits = 0;                 // turned back
            wheelUnits += units;
            if (std::abs (wheelUnits) >= 120)
            {
                direction = wheelUnits > 0 ? 1 : -1;
                wheelUnits -= direction * 120;
            }
        }
       #else
        direction = delta > 0.0f ? 1 : -1;      // a wheel: every notch is a position
       #endif
    }
    else
    {
        // a trackpad: its small steps add up, a position for every quarter; turning back starts again
        if (wheelSum != 0.0f && (wheelSum > 0.0f) != (delta > 0.0f))
            wheelSum = 0.0f;
        wheelSum += delta;
        if (std::abs (wheelSum) >= kSmoothWheelStep)
        {
            direction = wheelSum > 0.0f ? 1 : -1;
            wheelSum -= (float) direction * kSmoothWheelStep;
        }
    }
    if (direction == 0)
        return;
    const int wanted = juce::jlimit (0, n - 1, index + direction);
    if (wanted == index)
        return;
    setIndexAsCompleteGesture (wanted);
    if (onEdited) onEdited();
}

//==============================================================================
ContinuousKnob::ContinuousKnob (juce::AudioProcessorValueTreeState& state, int knob)
    : param (state.getParameter (continuousSpec (knob).paramID))
{
    jassert (param != nullptr);
    setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    setRotaryParameters (geo::kRotaryStart, geo::kRotaryEnd, true);
    getProperties().set ("capRadius", continuousSpec (knob).radius);
    attachment = std::make_unique<juce::SliderParameterAttachment> (*param, *this, nullptr);
    setDoubleClickReturnValue (true, param->convertFrom0to1 (param->getDefaultValue()));
    setPopupMenuEnabled (false);
    setVelocityModeParameters (1.0, 1, 0.0, false);      // (its Ctrl + drag hardly moves: see mouseDrag)
    onDragStart = [this] { dragging = true; };
    onDragEnd = [this] { dragging = false; };
}

ContinuousKnob::~ContinuousKnob()
{
    onDragStart = nullptr;
    onDragEnd = nullptr;
    if (dragging)       // closed in the middle of a drag: the host must not be left with an open gesture
        param->endChangeGesture();
}

juce::Rectangle<int> ContinuousKnob::boundsFor (int knob)
{
    const float r = continuousSpec (knob).radius + 4.0f;
    return juce::Rectangle<float> (2.0f * r, 2.0f * r).withCentre (continuousCentre (knob)).getSmallestIntegerContainer();
}

void ContinuousKnob::mouseDown (const juce::MouseEvent& e)
{
    if (! e.mods.isLeftButtonDown())
        return;
    held = true;
    downPos = lastPos = fedPos = e.position;
    downProportion = valueToProportionOfLength (getValue());
    juce::Slider::mouseDown (e);
}

// juce::Slider works the value out from the distance to where the mouse went down. It is handed a position that
// follows the mouse, by a tenth of each movement while Ctrl, Cmd or Shift is down: pressing the key or letting it go
// in the middle of a drag changes the speed from there on, and the knob never jumps. What a drag went past the end stop
// is dropped before a fine movement: at a tenth of the speed the way back over it would be ten times as long.
void ContinuousKnob::mouseDrag (const juce::MouseEvent& e)
{
    if (! held)
        return;
    if (isFine (e.mods))
    {
        const double range = getMouseDragSensitivity(), moved = (fedPos.x - downPos.x) + (downPos.y - fedPos.y);
        fedPos.y += (float) (moved - juce::jlimit (-downProportion * range, (1.0 - downProportion) * range, moved));
    }
    fedPos += (e.position - lastPos) * (isFine (e.mods) ? kFineDrag : 1.0f);
    lastPos = e.position;
    juce::Slider::mouseDrag (e.withNewPosition (fedPos));
}

void ContinuousKnob::mouseUp (const juce::MouseEvent& e)
{
    if (! held)
        return;
    held = false;
    juce::Slider::mouseUp (e);
    if (onEdited) onEdited();
}

void ContinuousKnob::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (! e.mods.isLeftButtonDown())
        return;
    juce::Slider::mouseDoubleClick (e);
    if (onEdited) onEdited();
}

// The knob goes where the sum of the wheel's messages is. (juce::Slider moves a whole step for each of them at least,
// so that a touchpad or a fine wheel, up to 120 messages to a notch, ran away with it, and drops those that come in
// the same millisecond.) A notch in one message is what it is in juce::Slider: a step of the value at least (a Mac
// sends less than that for a mouse's wheel turned slowly), and one if it is delivered twice.
void ContinuousKnob::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    const float sideways = std::abs (w.deltaX) > std::abs (w.deltaY) && ! e.mods.isShiftDown() ? (w.isReversed ? w.deltaX : -w.deltaX) : 0.0f;
    const float delta = sideways != 0.0f ? sideways : verticalWheel (e, w);
    if (delta == 0.0f || e.mods.isAnyMouseButtonDown())
        return;
    const bool notch = macWheel ? ! w.isSmooth : juce::roundToInt (std::abs (delta) * 512.0f) >= 120;      // (see SteppedKnob)
    const auto now = e.eventTime.toMilliseconds();
    if (notch && now == lastWheelMs)
        return;
    if (now - lastWheelMs > 1000 || getValue() != wheelLeft)        // a new scroll, or something else has moved the knob
        wheelAt = valueToProportionOfLength (getValue());
    lastWheelMs = now;
    wheelAt = juce::jlimit (0.0, 1.0, wheelAt + kWheelTravel * delta * (isFine (e.mods) ? kFineDrag : 1.0f));
    const auto range = getNormalisableRange();
    double wanted = range.snapToLegalValue (proportionOfLengthToValue (wheelAt));
    if (notch && wanted == getValue())
    {
        wanted = range.snapToLegalValue (wanted + (delta > 0.0f ? getInterval() : -getInterval()));
        wheelAt = valueToProportionOfLength (wanted);
    }
    if (wanted != getValue())
    {
        {
            const ScopedDragNotification gesture (*this);
            setValue (wanted, juce::sendNotificationSync);
        }
        if (onEdited) onEdited();
    }
    wheelLeft = getValue();
}

float ContinuousKnob::getPointerAngle()
{
    return geo::kRotaryStart + (geo::kRotaryEnd - geo::kRotaryStart) * (float) valueToProportionOfLength (getValue());
}

//==============================================================================
ValueWell::ValueWell (juce::AudioProcessorValueTreeState& state, const juce::String& paramID)
    : param (state.getParameter (paramID)),
      attachment (*param, [this] (float) { refresh(); }, nullptr)
{
    setJustificationType (juce::Justification::centred);
    setFont (uiFont (lettering (ViewId::Full).value, true));
    setMinimumHorizontalScale (1.0f);       // not squeezed sideways
    setBorderSize ({ 0, 4, 0, 4 });
    setEditable (false, true, false);
    setWantsKeyboardFocus (false);          // (setEditable switched it on; while a value is typed the text box has it)
    onTextChange = [this]
    {
        // text with no value in it (an emptied well, a slip of the keyboard) changes nothing
        const auto v = plainValueForText (param->paramID, getText());
        if (! v.has_value())
        {
            refresh();
            return;
        }
        attachment.setValueAsCompleteGesture (*v);     // one gesture: begin, the value, end
        refresh();
        if (onEdited) onEdited();
    };
    applyThemeColours();
    attachment.sendInitialUpdate();
}

void ValueWell::refresh()
{
    stale = isBeingEdited();
    if (stale)
        return;
    setText (param->getCurrentValueAsText(), juce::dontSendNotification);
}

void ValueWell::setTextHeight (float h)
{
    setFont (uiFont (h, true));
    if (auto* open = getCurrentTextEditor())
        open->applyFontToAllText (getFont());
}

void ValueWell::applyThemeColours()
{
    const auto& p = pal();
    setColour (juce::Label::backgroundColourId, juce::Colours::transparentBlack);
    setColour (juce::Label::outlineColourId, juce::Colours::transparentBlack);
    setColour (juce::Label::textColourId, p.wellText);
    setColour (juce::TextEditor::outlineColourId, p.wellLine);
    repaint();
}

void ValueWell::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (e.mods.isLeftButtonDown())
        juce::Label::mouseDoubleClick (e);
}

void ValueWell::paint (juce::Graphics& g)
{
    const auto& p = pal();
    const auto r = getLocalBounds().toFloat();
    g.setColour (p.wellBg);
    g.fillRoundedRectangle (r, 3.0f);
    g.setColour (p.wellLine);
    g.drawRoundedRectangle (r.reduced (0.5f), 3.0f, 1.0f);
    if (! isBeingEdited())
    {
        g.setFont (uiFont (getFont().getHeight(), true));
        g.setColour (p.wellText);
        g.drawText (getText(), r.reduced (4.0f, 0.0f), juce::Justification::centred, false);
    }
}

//==============================================================================
Lever::Lever (juce::AudioProcessorValueTreeState& state, int lv)
    : param (state.getParameter (leverSpec (lv).paramID)), lever (lv),
      attachment (*param, [this] (float v) { shown (v); }, nullptr)
{
    jassert (param != nullptr);
    up = ! up;       // makes the first update count as a change
    shown (plainValue (param));
    attachment.sendInitialUpdate();
}

juce::Rectangle<int> Lever::boundsFor (int lv)
{
    const auto& s = leverSpec (lv);
    auto r = juce::Rectangle<float> (s.centre.x - 14.0f, s.centre.y - 28.0f, 28.0f, 56.0f);
    if (s.twoWay)
        r = r.getUnion (attackLabelBox (lv, true)).getUnion (attackLabelBox (lv, false));
    else
    {
        const float glow = geo::kLampR * 2.3f + 1.0f;
        r = r.getUnion (juce::Rectangle<float> (2.0f * glow, 2.0f * glow).withCentre (s.lamp));
    }
    return r.getSmallestIntegerContainer();
}

juce::Point<float> Lever::leverCentre() const { return leverSpec (lever).centre - getPosition().toFloat(); }

juce::Point<float> Lever::labelCentre (bool fast) const { return attackLabelBox (lever, fast).getCentre() - getPosition().toFloat(); }

void Lever::shown (float value)
{
    const auto& s = leverSpec (lever);
    bool u;
    if (s.twoWay)
        u = juce::roundToInt (value) == 0;            // up = FAST
    else
        u = (value > 0.5f) != s.inverted;             // up = on (the master IN: up = Bypass off)
    if (u != up)
    {
        up = u;
        redraw (*this);
    }
}

void Lever::setInactive (bool b)
{
    if (b == inactive)
        return;
    inactive = b;
    setAlpha (b ? kGreyed : 1.0f);
    redraw (*this);
}

void Lever::mouseDown (const juce::MouseEvent& e) { pressed = e.mods.isLeftButtonDown(); }

void Lever::mouseUp (const juce::MouseEvent& e)
{
    if (! std::exchange (pressed, false) || ! getLocalBounds().toFloat().contains (e.position))
        return;
    const auto& s = leverSpec (lever);
    bool wantUp = ! up;
    if (s.twoWay)
    {
        const auto pos = e.position + getPosition().toFloat();
        if (attackLabelBox (lever, true).contains (pos))
            wantUp = true;
        else if (attackLabelBox (lever, false).contains (pos))
            wantUp = false;
    }
    float value;
    if (s.twoWay)
        value = wantUp ? 0.0f : 1.0f;
    else
        value = (wantUp != s.inverted) ? 1.0f : 0.0f;
    attachment.setValueAsCompleteGesture (value);
    if (onEdited) onEdited();
}

void Lever::paint (juce::Graphics& g)
{
    const auto& p = pal();
    const auto& s = leverSpec (lever);
    const auto c = leverCentre();
    drawLever (g, p, c, up);
    if (s.twoWay)
    {
        const auto f = uiFont (lettering (ViewId::Full).small, true);
        const auto off = -getPosition().toFloat();
        for (bool fast : { true, false })
        {
            const auto b = attackLabelBox (lever, fast).translated (off.x, off.y);
            engraveText (g, p, fast ? "FAST" : "SLOW", b, f, juce::Justification::centredLeft, fast == up ? p.ink : p.inkDim);
            if (fast == up)      // the side it is on is underlined
                g.fillRect (b.getX() + 0.5f, b.getBottom() - 2.0f, b.getWidth() - 4.0f, 2.0f);
        }
    }
    else
    {
        drawLamp (g, p, s.lamp - getPosition().toFloat(), geo::kLampR, isLampLit() ? 1.0f : 0.0f, p.lampOn);
    }
}

//==============================================================================
Lamp::Lamp (float r, int colour) : radius (r), colourIndex (colour)
{
    setInterceptsMouseClicks (true, false);
}

float Lamp::sectionTarget (float grDb) noexcept
{
    if (grDb < 0.3f)
        return 0.0f;
    return 0.25f + 0.75f * juce::jmin (1.0f, (grDb - 0.3f) / 5.7f);
}

float Lamp::heatTarget (float heatDb) noexcept
{
    return std::pow (juce::jlimit (0.0f, 1.0f, (heatDb + 60.0f) / 40.0f), 0.8f);
}

void Lamp::tick (float dt)
{
    if (brightness == target)
        return;
    const float tau = target > brightness ? 0.030f : 0.400f;
    float b = brightness + (1.0f - std::exp (-dt / tau)) * (target - brightness);
    if (std::abs (target - b) < 0.004f)
        b = target;
    if (b != brightness)
    {
        brightness = b;
        redraw (*this);
    }
}

bool Lamp::hitTest (int x, int y)
{
    return getLocalBounds().toFloat().getCentre().getDistanceFrom ({ (float) x + 0.5f, (float) y + 0.5f }) <= getLensRadius();
}

void Lamp::paint (juce::Graphics& g)
{
    const auto& p = pal();
    drawLamp (g, p, getLocalBounds().toFloat().getCentre(), radius, brightness, lampColour (p, colourIndex));
}

//==============================================================================
NeedleMeter::NeedleMeter (bool gainReduction) : gr (gainReduction)
{
    setInterceptsMouseClicks (true, false);
}

float NeedleMeter::getAngleDeg (int k) const noexcept
{
    return needleDeg (juce::jlimit (-0.02f, 1.04f, x[k]));
}

void NeedleMeter::setTargets (float u0, float u1, bool two)
{
    // (a sample can be a number and no sound any more, 1e38 say: with that the needle's own sums would run over and never end)
    auto sane = [] (float p) { return p > 0.0f ? juce::jmin (kFarPast, p) : 0.0f; };
    u[0] = sane (u0);
    u[1] = sane (u1);
    if (two != twoNeedles)
    {
        twoNeedles = two;
        if (two)
        {
            x[1] = x[0];         // the second needle comes out from under the first
            v[1] = v[0];
        }
        redraw (*this);
    }
}

void NeedleMeter::tick (float dt)
{
    dt = juce::jlimit (0.0f, 0.5f, dt);
    if (dt <= 0.0f)
        return;
    const float wn = gr ? kOmegaGr : kOmegaVu;
    const int steps = juce::jmax (1, (int) std::ceil (dt / 0.001f));
    const float h = dt / (float) steps;
    bool changed = false;
    for (int k = 0; k < (twoNeedles ? 2 : 1); ++k)
    {
        if (x[k] != u[k] || v[k] != 0.0f)
        {
            for (int s = 0; s < steps; ++s)
            {
                v[k] += h * (wn * wn * (u[k] - x[k]) - 2.0f * kZeta * wn * v[k]);
                x[k] += h * v[k];
            }
            if (std::abs (u[k] - x[k]) < 2.0e-4f && std::abs (v[k]) < 2.0e-3f)
            {
                x[k] = u[k];
                v[k] = 0.0f;
            }
        }
        const float a = getAngleDeg (k);
        if (std::abs (a - shownDeg[k]) > 0.01f)
        {
            shownDeg[k] = a;
            changed = true;
        }
    }
    if (changed)
        redraw (*this);
}

void NeedleMeter::snapForTesting()
{
    for (int k = 0; k < 2; ++k)
    {
        x[k] = u[k];
        v[k] = 0.0f;
        shownDeg[k] = getAngleDeg (k);
    }
    repaint();
}

void NeedleMeter::paint (juce::Graphics& g)
{
    const auto& p = pal();
    const auto off = -getPosition().toFloat();
    const auto pivot = meterPivot (gr) + off;
    const auto face = getLocalBounds().toFloat();
    g.saveState();
    g.reduceClipRegion (face.toNearestInt());
    if (twoNeedles)
    {
        g.setFont (uiFont (legendHeight, true));
        g.setColour (p.needle);
        g.drawText ("L", legendBox (false).translated (off.x, off.y), juce::Justification::centredLeft, false);
        g.setColour (p.needle2);
        g.drawText ("R", legendBox (true).translated (off.x, off.y), juce::Justification::centredLeft, false);
    }
    const juce::Colour cols[2] = { p.needle, p.needle2 };
    for (int k = (twoNeedles ? 1 : 0); k >= 0; --k)
    {
        const float a = rad (shownDeg[k]);
        const auto tip = polar (pivot, geo::kNeedleLen, a);      // (its root is under the band below the face)
        g.setColour (juce::Colours::black.withAlpha (0.18f));
        g.drawLine (pivot.x + 2.0f, pivot.y + 2.5f, tip.x + 2.0f, tip.y + 2.5f, 2.4f);
        g.setColour (cols[k]);
        g.drawLine (pivot.x, pivot.y, tip.x, tip.y, 2.4f);
    }
    g.restoreState();
}

void NeedleMeter::setLegendHeight (float h)
{
    legendHeight = h;
    repaint();
}

//==============================================================================
void Words::paint (juce::Graphics& g)
{
    const auto& p = pal();
    engraveText (g, p, text, getLocalBounds().toFloat(), uiFont (lettering (ViewId::Simple).words, warning), juce::Justification::centred,
                 ! warning ? p.inkDim : p.light ? p.meterRed : p.lampRedOn);
}

void Words::setText (const juce::String& t, bool warn)
{
    if (t == text && warn == warning)
        return;
    text = t;
    warning = warn;
    redraw (*this);
}

//==============================================================================
void PanelButton::mouseDown (const juce::MouseEvent& e)
{
    pressed = e.mods.isLeftButtonDown();
    if (pressed)
        juce::TextButton::mouseDown (e);
}

void PanelButton::mouseDrag (const juce::MouseEvent& e)
{
    if (pressed)
        juce::TextButton::mouseDrag (e);
}

void PanelButton::mouseUp (const juce::MouseEvent& e)
{
    if (std::exchange (pressed, false))
        juce::TextButton::mouseUp (e);
}

//==============================================================================
void GearButton::paintButton (juce::Graphics& g, bool over, bool down)
{
    getLookAndFeel().drawButtonBackground (g, *this, findColour (juce::TextButton::buttonColourId), over, down);
    const auto r = getLocalBounds().toFloat();
    g.setColour (pal().wellText.withAlpha (over || down ? 1.0f : 0.8f));
    g.fillPath (makeGear (r.getCentreX(), r.getCentreY(), juce::jmin (r.getWidth(), r.getHeight()) * 0.31f));
}

} // namespace kohaku
