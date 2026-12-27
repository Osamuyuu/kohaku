#include "PluginEditor.h"

using namespace kohaku;

namespace
{
    constexpr int kMenuThemeSakura = 1, kMenuThemeDark = 2, kMenuScaleBase = 10;
    constexpr double kOverHoldMs = 1500.0;        // OVER stays lit this long after the output reached 0 dBFS
    constexpr double kStaleMs = 250.0;            // no new audio for this long: the displays go to rest ...
    constexpr double kLongestGapMs = 2000.0;      // ... or, where it arrives in bursts further apart, for longer than those: up to this
    constexpr int kHostBar = 80;                  // what a host puts above the window: its title bar, often a row of its own buttons

    std::function<juce::Rectangle<int> (bool)>& screenForTesting()
    {
        static std::function<juce::Rectangle<int> (bool)> f;
        return f;
    }

    /** 2 -> "2", 0.05 -> "0.05", 1.5 -> "1.5" */
    juce::String num (double v)
    {
        const double r = std::round (v);
        if (std::abs (v - r) < 1.0e-9)
            return juce::String ((int) r);
        auto s = juce::String (v, 2);
        while (s.endsWithChar ('0'))
            s = s.dropLastCharacters (1);
        return s;
    }

    juce::String signedNum (double v) { return (v > 0.0 ? "+" : "") + num (v); }

    juce::String msList (const double* ms)
    {
        return num (ms[0]) + " / " + num (ms[1]) + " / " + num (ms[2]) + " / " + num (ms[3]);
    }

    juce::String percent (float scale) { return juce::String (juce::roundToInt (scale * 100.0f)) + " %"; }

    juce::String oneDecimal (float v)
    {
        const auto t = juce::String (std::abs (v), 1);
        return (t == "0.0" ? t : (v > 0.0f ? "+" : "-") + t);
    }

    juce::String recoveryAutoHint()
    {
        return ko (u8"A1 — 짧은 피크 뒤에는 ") + num (kAutoFastS[0]) + ko (u8"초, 오래 눌린 뒤에는 ") + num (kAutoSlowS[0])
             + ko (u8"초에 걸쳐 풀립니다. A2는 ") + num (kAutoFastS[1]) + ko (u8"초 / ") + num (kAutoSlowS[1]) + ko (u8"초");
    }

    juce::String gainOffHint() { return ko (u8"GAIN — COMPRESS가 꺼져 있어 지금은 걸리지 않습니다 (하드웨어와 같은 방식)"); }
    juce::String linkMonoHint() { return ko (u8"LINK — 모노 트랙에서는 쓰이지 않습니다"); }

    juce::String compressOffHint (const juce::String& name)
    {
        return name + ko (u8" — COMPRESS가 꺼져 있어 지금은 걸리지 않습니다. Full에서 COMPRESS의 IN을 올리면 켜집니다");
    }

    juce::Rectangle<int> box (juce::Rectangle<float> r) { return r.toNearestInt(); }

    bool isAtDefault (const juce::RangedAudioParameter* p) { return std::abs (p->getValue() - p->getDefaultValue()) < 1.0e-6f; }
}

//==============================================================================
MainView::MainView (KohakuAudioProcessor& p) : proc (p)
{
    for (int k = 0; k < kNumStepKnobs; ++k)
        stepped.add (new SteppedKnob (p.apvts, k));
    for (int k = 0; k < kNumContKnobs; ++k)
        continuous.add (new ContinuousKnob (p.apvts, k));
    for (int k = 0; k < kNumStepKnobs; ++k)
        wells.add (new ValueWell (p.apvts, steppedSpec (k).paramID));
    for (int k = 0; k < kNumContKnobs; ++k)
        wells.add (new ValueWell (p.apvts, continuousSpec (k).paramID));
    for (int k = 0; k < kNumLevers; ++k)
        levers.add (new Lever (p.apvts, k));
    for (auto* c : std::initializer_list<juce::Component*> { continuous[kDriveKnob], stepped[kThreshKnob], stepped[kRatioKnob], stepped[kGainKnob],
                                                              continuous[kMixKnob], continuous[kOutputKnob], levers[kBypassLever], &overLamp,
                                                              stepped[kRatioKnob] })
        words.add (new Words (*c));

    for (auto* c : stepped)       addAndMakeVisible (c);
    for (auto* c : continuous)    addAndMakeVisible (c);
    for (auto* c : wells)         addAndMakeVisible (c);
    for (auto* c : levers)        addAndMakeVisible (c);
    for (auto* c : words)         addChildComponent (c);
    for (auto* c : std::initializer_list<juce::Component*> { &compLamp, &limLamp, &heatLamp, &overLamp, &grMeter, &vuMeter,
                                                              &aButton, &bButton, &copyButton, &undoButton, &redoButton,
                                                              &simpleButton, &fullButton, &gearButton, &hintLabel, &versionLabel })
        addAndMakeVisible (c);

    // every edit that ends updates Undo / Redo at once (no waiting for the timer)
    auto edited = [this] { refreshButtons(); };
    for (auto* c : stepped)     c->onEdited = edited;
    for (auto* c : continuous)  c->onEdited = edited;
    for (auto* c : wells)       c->onEdited = edited;
    for (auto* c : levers)      c->onEdited = edited;

    aButton.setClickingTogglesState (false);
    bButton.setClickingTogglesState (false);
    aButton.onClick = [this] { proc.setActiveSlot (0); refreshButtons(); };
    bButton.onClick = [this] { proc.setActiveSlot (1); refreshButtons(); };
    copyButton.onClick = [this] { proc.copyActiveSlotToOther(); refreshButtons(); };
    undoButton.onClick = [this] { proc.undo(); refreshButtons(); };
    redoButton.onClick = [this] { proc.redo(); refreshButtons(); };
    simpleButton.onClick = [this] { if (theme->getView() != ViewId::Simple) theme->setView (ViewId::Simple); };
    fullButton.onClick = [this] { if (theme->getView() != ViewId::Full) theme->setView (ViewId::Full); };
    simpleButton.setConnectedEdges (juce::Button::ConnectedOnRight);
    fullButton.setConnectedEdges (juce::Button::ConnectedOnLeft);
    gearButton.onClick = [this]
    {
        juce::Component::SafePointer<MainView> safe (this);
        createSettingsMenu().showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&gearButton),
                                            [safe] (int r) { if (safe != nullptr) safe->settingsMenuChosen (r); });
    };

    // no button keeps the keyboard after a click: Enter would press it again instead of reaching the host
    for (auto* b : std::initializer_list<juce::Button*> { &aButton, &bButton, &copyButton, &undoButton, &redoButton, &simpleButton, &fullButton, &gearButton })
        b->setWantsKeyboardFocus (false);

    for (auto* l : { &hintLabel, &versionLabel })
    {
        l->setFont (uiFont (l == &hintLabel ? kHintFont : kButtonFont));
        l->setMinimumHorizontalScale (1.0f);
        l->setInterceptsMouseClicks (false, false);
        l->setBorderSize ({ 0, 0, 0, 0 });
    }
    hintLabel.setJustificationType (juce::Justification::centredLeft);
    versionLabel.setJustificationType (juce::Justification::centredRight);
    versionLabel.setText (juce::String (JucePlugin_Name) + " " + JucePlugin_VersionString, juce::dontSendNotification);

    // ---- hint bar texts (the Windows key names; a Mac shows Cmd / Option). The numbers come from the DSP constants.
    const auto typeHint = ko (u8" — 더블클릭해서 값을 직접 입력합니다 (Enter = 적용, Esc = 취소)");
    setHint (*stepped[kThreshKnob], ko (u8"THRESHOLD — 압축이 시작되는 레벨 (") + num (thresholdDb (0)) + " ~ "
                                         + num (thresholdDb (kNumThresholds - 1)) + " dBFS, " + num (thresholdDb (1) - thresholdDb (0))
                                         + ko (u8" dB 단위). 낮출수록 많이 눌립니다 (더블클릭 = ") + num (thresholdDb (kDefaultThreshold)) + ")");
    setHint (*stepped[kRatioKnob], ko (u8"RATIO — 문턱을 넘은 소리를 누르는 비율 (") + num (kRatios[0]) + ":1 ~ "
                                        + num (kRatios[kNumRatios - 1]) + ko (u8":1). 문턱 위 ") + num (kKneeDb)
                                        + ko (u8" dB까지는 부드럽게 걸립니다 (더블클릭 = ") + num (kRatios[kDefaultRatio]) + ":1)");
    setHint (*stepped[kCompRecKnob], ko (u8"RECOVERY — 눌렸던 소리가 돌아오는 시간: ") + msList (kCompRecoveryMs)
                                          + ko (u8" ms, A1·A2 = 소리에 따라 자동 (더블클릭 = A1)"));
    setHint (*stepped[kGainKnob], ko (u8"GAIN — 눌린 만큼 다시 올리는 양 (") + num (gainDb (0)) + " ~ " + num (gainDb (kNumGains - 1))
                                       + " dB, " + num (gainDb (1)) + ko (u8" dB 단위). COMPRESS가 켜져 있을 때만 걸립니다 (더블클릭 = 0)"));
    setHint (*stepped[kLevelKnob], ko (u8"LEVEL — 리미터가 막는 레벨 (") + num (limLevelDb (0)) + " ~ " + num (limLevelDb (kNumLimLevels - 1))
                                        + " dBFS, " + num (limLevelDb (1) - limLevelDb (0)) + ko (u8" dB 단위). GAIN을 지난 소리를 봅니다 (더블클릭 = ")
                                        + num (limLevelDb (kDefaultLimLevel)) + ")");
    setHint (*stepped[kLimRecKnob], ko (u8"RECOVERY — 리미터가 풀리는 시간: ") + msList (kLimRecoveryMs)
                                         + ko (u8" ms, A1·A2 = 소리에 따라 자동 (더블클릭 = A1)"));
    for (int k = 0; k < kNumStepKnobs; ++k)
        setHint (*wells[k], steppedSpec (k).caption + typeHint);
    for (int k = 0; k < kNumContKnobs; ++k)
        setHint (*wells[kNumStepKnobs + k], continuousSpec (k).caption + typeHint);

    setHint (*continuous[kDriveKnob], ko (u8"DRIVE — 트랜스·증폭단을 미는 세기 (") + num (kDriveMinDb) + " ~ " + signedNum (kDriveMaxDb)
                                           + ko (u8" dB). 올릴수록 저역이 두꺼워지고 배음이 늘어납니다 (더블클릭 = 0)"));
    setHint (*continuous[kMixKnob], ko (u8"MIX — 압축된 소리와 압축 전 소리를 섞습니다 (병렬 압축). 트랜스·증폭단 색은 그대로 (더블클릭 = 100 %)"));
    setHint (*continuous[kOutputKnob], ko (u8"OUTPUT — 최종 출력 레벨 (") + num (kOutputMinDb) + " ~ " + signedNum (kOutputMaxDb)
                                            + ko (u8" dB). 더블클릭 = 0 dB, Shift나 Ctrl+드래그 = 미세 조절"));

    setHint (*levers[kCompInLever], ko (u8"COMPRESS IN — 컴프레서를 켜고 끕니다. 꺼도 트랜스·증폭단의 색은 남습니다"));
    setHint (*levers[kCompAttackLever], ko (u8"ATTACK — FAST 약 ") + num (kCompAttackNominalMs[0]) + ko (u8" ms / SLOW 약 ")
                                             + num (kCompAttackNominalMs[1]) + ko (u8" ms. SLOW는 ") + num (kSlowHighPassHz)
                                             + ko (u8" Hz 아래에 덜 반응해 저음이 덜 펌핑합니다"));
    setHint (*levers[kLimInLever], ko (u8"LIMIT IN — 리미터를 켜고 끕니다"));
    setHint (*levers[kLimAttackLever], ko (u8"ATTACK — 리미터의 반응 속도: FAST 약 ") + num (kLimAttackNominalMs[0]) + ko (u8" ms / SLOW 약 ")
                                            + num (kLimAttackNominalMs[1]) + ko (u8" ms. 첫 피크는 조금 지나갑니다"));
    setHint (*levers[kLinkLever], ko (u8"LINK — 켜면 왼쪽·오른쪽이 같은 양만큼 눌려 스테레오 이미지가 흔들리지 않습니다. 끄면 채널마다 따로"));
    setHint (*levers[kBypassLever], ko (u8"IN — 내리면 바이패스 (원음 그대로, 지연 보정됨)"));
    setHint (*levers[kSatLever], ko (u8"SAT — 트랜스·증폭단·브리지의 배음을 켜고 끕니다. 꺼도 압축과 주파수 특성은 그대로입니다"));

    setHint (heatLamp, ko (u8"HEAT — 트랜스·증폭단·브리지가 더한 배음의 양. 밝을수록 진하게 물듭니다"));
    setHint (overLamp, ko (u8"OVER — 출력이 0 dBFS에 닿으면 ") + num (kOverHoldMs / 1000.0) + ko (u8"초 동안 켜집니다"));
    setHint (compLamp, ko (u8"COMPRESS 램프 — 컴프레서가 누르고 있으면 켜집니다. 밝을수록 많이 누릅니다"));
    setHint (limLamp, ko (u8"LIMIT 램프 — 리미터가 누르고 있으면 켜집니다"));
    setHint (aButton, ko (u8"A / B — 두 설정을 오가며 비교합니다. B는 처음 누를 때 A를 복사해 시작합니다"));
    setHint (bButton, ko (u8"A / B — 두 설정을 오가며 비교합니다. B는 처음 누를 때 A를 복사해 시작합니다"));
    setHint (undoButton, ko (u8"Undo — 방금 바꾼 것을 되돌립니다"));
    setHint (redoButton, ko (u8"Redo — 되돌린 것을 다시 적용합니다"));
    setHint (simpleButton, ko (u8"Simple — 자주 쓰는 노브 여섯 개와 미터만 크게 봅니다. 소리와 설정은 그대로입니다"));
    setHint (gearButton, ko (u8"설정(톱니) — 테마 Sakura / Dark, 화면 배율 ") + num (kScales[0] * 100.0) + " ~ "
                              + num (kScales[std::size (kScales) - 1] * 100.0) + " %");

    setSize (geo::kWidth, geo::kHeight);

    theme->addChangeListener (this);
    lastScale = theme->getScale();
    applyTheme();
    applyView();
    refreshButtons();
    hintLabel.setText (defaultHint(), juce::dontSendNotification);
    // what happened while no window was open is not shown as happening now
    lastBlocks = proc.blockCount.load();
    proc.outPeak.store (0.0f);
    proc.heatDb.store (-120.0f);
    startTimerHz (60);
}

MainView::~MainView()
{
    juce::PopupMenu::dismissAllActiveMenus();     // (an open settings menu is drawn with this window's look)
    stopTimer();
    theme->removeChangeListener (this);
}

// Every part keeps its bounds from the full panel; Simple moves and enlarges it with a transform, so that what a
// click, a drag or a number means is the same in both views. The wells are plain boxes and are placed directly.
void MainView::layout()
{
    const auto& sizes = lettering (view);
    for (int k = 0; k < kNumStepKnobs; ++k)
    {
        stepped[k]->setBounds (SteppedKnob::boundsFor (k));
        stepped[k]->setTransform (placeStepped (k, view));
        wells[k]->setBounds (steppedWellBox (k, view));
    }
    for (int k = 0; k < kNumContKnobs; ++k)
    {
        continuous[k]->setBounds (ContinuousKnob::boundsFor (k));
        continuous[k]->setTransform (placeContinuous (k, view));
        wells[kNumStepKnobs + k]->setBounds (continuousWellBox (k, view));
    }
    for (auto* w : wells)
        w->setTextHeight (sizes.value);
    for (int k = 0; k < kNumLevers; ++k)
        levers[k]->setBounds (Lever::boundsFor (k));
    levers[kBypassLever]->setTransform (placeMasterLever (view));
    for (int k = 0; k < kNumWords; ++k)
        words[k]->setBounds (wordsBox (k));

    auto lampBox = [] (float x, float y, float r)
    {
        const float half = r * 2.3f + 1.0f;
        return juce::Rectangle<float> (2.0f * half, 2.0f * half).withCentre ({ x, y }).getSmallestIntegerContainer();
    };
    compLamp.setBounds (lampBox (geo::kCompLampX, geo::kSectionLampY, geo::kSectionLampR));
    limLamp.setBounds (lampBox (geo::kLimLampX, geo::kSectionLampY, geo::kSectionLampR));
    heatLamp.setBounds (lampBox (geo::kHeatLampX, geo::kLampY, geo::kLampR));
    overLamp.setBounds (lampBox (geo::kOverLampX, geo::kLampY, geo::kLampR));
    overLamp.setTransform (placeOverLamp (view));
    for (auto* m : { &grMeter, &vuMeter })
    {
        m->setBounds (box (meterFace (m->isGainReduction())));
        m->setTransform (placeMeter (m->isGainReduction(), view));
        m->setLegendHeight (sizes.meterNumber / (view == ViewId::Simple ? geo::kSimpleMeterScale : 1.0f));
    }

    // whose the names, the numbers and the frames engraved on the panel are
    zones.clear();
    auto zone = [&] (juce::Rectangle<float> r, juce::Component& control, const juce::AffineTransform& placed = {}) { zones.push_back ({ r.transformedBy (placed), &control }); };
    for (int k = 0; k < kNumStepKnobs; ++k)
        if (isSteppedShown (k, view))
            zone (SteppedKnob::boundsFor (k).toFloat().getUnion (knobNameBox (steppedCentre (k))), *stepped[k], placeStepped (k, view));
    for (int k = 0; k < kNumContKnobs; ++k)
    {
        const float r = continuousSpec (k).radius + 48.0f;       // the numbers of the scale too
        zone (juce::Rectangle<float> (2.0f * r, 2.0f * r).withCentre (continuousCentre (k)).getUnion (knobNameBox (continuousCentre (k))), *continuous[k], placeContinuous (k, view));
    }
    for (int k = 0; k < kNumLevers; ++k)
        if (isLeverShown (k, view))
            zone (leverNameBox (k, view).getUnion (Lever::boundsFor (k).toFloat()), *levers[k], k == kBypassLever ? placeMasterLever (view) : juce::AffineTransform());
    for (auto* m : { &grMeter, &vuMeter })
        zone (meterWindow (m->isGainReduction()), *m, placeMeter (m->isGainReduction(), view));
    zone (lampNameBox (true, view), overLamp, placeOverLamp (view));
    if (view == ViewId::Full)
    {
        zone (lampNameBox (false, view), heatLamp);
        zone (sectionTitleBox (false), *levers[kCompInLever]);
        zone (sectionTitleBox (true), *levers[kLimInLever]);
    }

    for (auto [b, where] : std::initializer_list<std::pair<juce::Button*, int>> { { &gearButton, kGearBox }, { &fullButton, kFullBox }, { &simpleButton, kSimpleBox },
                                                                                  { &redoButton, kRedoBox }, { &undoButton, kUndoBox }, { &copyButton, kCopyBox },
                                                                                  { &bButton, kBBox }, { &aButton, kABox } })
        b->setBounds (headerButtonBox (where));

    const float barH = (float) geo::kHeight - geo::kHintTop, versionX = (float) geo::kWidth - geo::kVersionW - 16.0f;
    hintBox = box ({ 16.0f, geo::kHintTop, versionX - 28.0f, barH });
    wideHintBox = box ({ 16.0f, geo::kHintTop, (float) geo::kWidth - 32.0f, barH });
    hintLabel.setBounds (hintBox);
    versionLabel.setBounds (box ({ versionX, geo::kHintTop, geo::kVersionW, barH }));
}

void MainView::applyView()
{
    view = theme->getView();
    const bool full = view == ViewId::Full;
    for (int k = 0; k < kNumStepKnobs; ++k)
    {
        const bool shown = isSteppedShown (k, view);
        if (! shown && wells[k]->isBeingEdited())
            wells[k]->hideEditor (true);        // half a number is not a value: like Esc
        stepped[k]->setVisible (shown);
        wells[k]->setVisible (shown);
    }
    for (int k = 0; k < kNumLevers; ++k)
        levers[k]->setVisible (isLeverShown (k, view));
    for (auto* c : std::initializer_list<juce::Component*> { &compLamp, &limLamp, &heatLamp, &aButton, &bButton, &copyButton })
        c->setVisible (full);
    simpleButton.setToggleState (! full, juce::dontSendNotification);
    fullButton.setToggleState (full, juce::dontSendNotification);
    layout();
    refreshStates();
    refreshHidden();
    updateHint();
    repaint();
}

bool MainView::isAnyKnobHeld() const
{
    for (auto* k : stepped)
        if (k->isHeld())
            return true;
    for (auto* k : continuous)
        if (k->isHeld())
            return true;
    return false;
}

void MainView::changeListenerCallback (juce::ChangeBroadcaster*)
{
    applyTheme();
    if (onScaleChanged && theme->getScale() != lastScale)
        onScaleChanged();
    lastScale = theme->getScale();
    if (theme->getView() != view && ! isAnyKnobHeld())      // (a knob in the hand stays where it is: see tick)
        applyView();
}

void MainView::applyTheme()
{
    const auto& p = pal();
    if (auto* lf = dynamic_cast<KohakuLookAndFeel*> (&getLookAndFeel()))
        lf->applyPalette (p);
    sendLookAndFeelChange();
    for (auto* w : wells)
        w->applyThemeColours();
    hintLabel.setColour (juce::Label::textColourId, p.barText);
    versionLabel.setColour (juce::Label::textColourId, p.barText.withAlpha (0.85f));
    plate = {};         // drawn again in the new colours
    repaint();
}

void MainView::refreshButtons()
{
    undoButton.setEnabled (proc.canUndo());
    redoButton.setEnabled (proc.canRedo());
    const int slot = proc.getActiveSlot();
    aButton.setToggleState (slot == 0, juce::dontSendNotification);
    bButton.setToggleState (slot == 1, juce::dontSendNotification);
    const juce::String copyText = slot == 0 ? "Copy to B" : "Copy to A";
    if (copyButton.getButtonText() != copyText)
        copyButton.setButtonText (copyText);
    setHint (copyButton, copyText + ko (u8" — 지금 설정을 ") + (slot == 0 ? "B" : "A") + ko (u8"에 그대로 복사합니다 (Undo로 되돌릴 수 있습니다)"));
}

//==============================================================================
juce::StringArray MainView::hiddenSettings() const
{
    juce::StringArray list;
    auto param = [this] (const juce::String& id) { return proc.apvts.getParameter (id); };
    auto on = [&] (const juce::String& id) { return param (id)->getValue() > 0.5f; };
    if (on (pid::bypass))
        return list;                    // the sound goes past all of it
    const bool comp = on (pid::compIn), limit = on (pid::limIn);
    auto value = [&] (const juce::String& id, const char* name)
    {
        if (! isAtDefault (param (id)))
            list.add (juce::String (name) + " " + param (id)->getCurrentValueAsText());
    };
    if (param (pid::mix)->getValue() > 0.0f)        // at MIX 0 % nothing of the two sections is in the sound
    {
        if (comp)
        {
            value (pid::compAttack, "ATTACK");
            value (pid::compRecovery, "RECOVERY");
        }
        else
        {
            list.add (ko (u8"COMPRESS 끔"));
        }
        if (limit)
        {
            list.add (ko (u8"LIMIT 켬"));
            value (pid::limLevel, "LEVEL");
            value (pid::limAttack, "LIMIT ATTACK");
            value (pid::limRecovery, "LIMIT RECOVERY");
        }
        if ((comp || limit) && ! on (pid::link) && ! proc.isMonoLayout())
            list.add (ko (u8"LINK 끔"));
    }
    if (! on (pid::sat))
        list.add (ko (u8"SAT 끔"));
    return list;
}

void MainView::refreshHidden()
{
    const auto now = view == ViewId::Simple ? hiddenSettings() : juce::StringArray();
    const juce::String count = now.isEmpty() ? juce::String ("Full") : "Full (" + juce::String (now.size()) + ")";
    if (now != hidden || fullButton.getButtonText() != count || ! fullButton.getProperties().contains ("hint"))
    {
        hidden = now;
        fullButton.getProperties().set ("lit", ! now.isEmpty());
        fullButton.setButtonText (count);
        // the whole list; in a font too wide for that, as much of it as the bar holds and how many more there are
        auto hint = ko (u8"Full — 모든 기능을 봅니다 (ATTACK, RECOVERY, LIMIT, LINK, SAT, A/B 비교). 소리와 설정은 그대로입니다");
        for (int shown = now.size(); shown > 0; --shown)
        {
            hint = ko (u8"Full에서 바꾼 설정 ") + juce::String (now.size()) + ko (u8"개: ") + now.joinIntoString (", ", 0, shown);
            if (shown < now.size())
                hint << ko (u8" 외 ") << now.size() - shown << ko (u8"개");
            if (textWidth (uiFont (kHintFont), hint) <= (float) wideHintBox.getWidth() - 4.0f)
                break;
        }
        setHint (fullButton, hint);
        redraw (fullButton);
    }
}

// A control that does nothing just now is greyed, and in Simple its words say why. It still works.
void MainView::refreshStates()
{
    const bool simple = view == ViewId::Simple;
    const bool in = levers[kBypassLever]->isUp(), comp = levers[kCompInLever]->isUp(), limit = levers[kLimInLever]->isUp(), sat = levers[kSatLever]->isUp();
    auto grey = [] (juce::Component& c, bool active)
    {
        const float a = active ? 1.0f : kGreyed;
        if (std::abs (c.getAlpha() - a) > 0.01f)
            c.setAlpha (a);
    };
    levers[kLinkLever]->setInactive (proc.isMonoLayout());
    for (int k : { (int) kThreshKnob, (int) kRatioKnob, (int) kGainKnob })
    {
        const bool active = simple ? in && comp : k != kGainKnob || comp;
        grey (*stepped[k], active);
        grey (*wells[k], active || ! simple);
    }
    const bool active[kNumContKnobs] { in && sat, in && (comp || limit), in };
    for (int k = 0; k < kNumContKnobs; ++k)
    {
        grey (*continuous[k], active[k] || ! simple);
        grey (continuousWell (k), active[k] || ! simple);
    }

    static const juce::String usual[kNumWords] = {
        ko (u8"소리에 색 입히기"), ko (u8"낮출수록 많이 누름"), ko (u8"누르는 세기"), ko (u8"줄어든 만큼 올리기"),
        ko (u8"압축 전 소리와 섞기"), ko (u8"나가는 크기"), ko (u8"끄면 원음 그대로"), ko (u8"0 dBFS에 닿으면 켜짐"),
        ko (u8"COMPRESS가 꺼져 있음 — Full에서 켭니다") };
    const bool over = overLamp.getTarget() > 0.5f;
    for (int k = 0; k < kNumWords; ++k)
    {
        const bool ofCompress = k == kThreshWords || k == kRatioWords || k == kGainWords;
        words[k]->setVisible (simple && (k == kCompOffWords ? ! comp : ! ofCompress || comp));
        words[k]->setText (k == kDriveWords && ! sat               ? ko (u8"SAT가 꺼져 있음")
                           : k == kMixWords && ! comp && ! limit   ? ko (u8"압축이 꺼져 있음")
                           : k == kInWords && ! in                 ? ko (u8"지금 꺼짐 — 원음 그대로")
                           : k == kOverWords && over               ? ko (in ? u8"0 dBFS에 닿음 — OUTPUT 내리기" : u8"0 dBFS에 닿음")
                                                                   : usual[k],
                           k == kOverWords && over);
    }
}

//==============================================================================
juce::PopupMenu MainView::createSettingsMenu()
{
    const auto cur = currentTheme();
    juce::PopupMenu m;
    m.setLookAndFeel (&getLookAndFeel());
    m.addSectionHeader ("Theme");
    m.addItem (kMenuThemeSakura, "Sakura", true, cur == ThemeId::Sakura);
    m.addItem (kMenuThemeDark, "Dark", true, cur == ThemeId::Dark);
    m.addSeparator();
    m.addSectionHeader ("UI Scale");
    for (int i = 0; i < (int) std::size (kScales); ++i)
    {
        const bool chosen = std::abs (theme->getScale() - kScales[i]) < 0.01f;
        auto text = percent (kScales[i]);
        if (chosen && isShownSmaller())
            text << ko (u8" (화면에 맞춰 ") << percent (shownScale) << ")";
        m.addItem (kMenuScaleBase + i, text, true, chosen);
    }
    m.addSeparator();
    m.addSectionHeader (versionLabel.getText());
    return m;
}

void MainView::settingsMenuChosen (int r)
{
    if (r == kMenuThemeSakura)      theme->setTheme (ThemeId::Sakura);
    else if (r == kMenuThemeDark)   theme->setTheme (ThemeId::Dark);
    else if (r >= kMenuScaleBase && r < kMenuScaleBase + (int) std::size (kScales))
    {
        theme->setScale (kScales[r - kMenuScaleBase]);
        if (onScaleChanged)       // (the scale it has already: measured again on the screen the window is on now)
            onScaleChanged();
    }
}

bool MainView::isShownSmaller() const { return shownScale < theme->getScale() - 0.004f; }

juce::String MainView::defaultHint() const
{
    return view == ViewId::Full ? ko (u8"컨트롤 위에 마우스를 올리면 설명이 여기에 나옵니다")
                                : ko (u8"KOHAKU — 큰 소리를 눌러 고르게 만들고 따뜻한 색을 입히는 컴프레서입니다. THRESHOLD부터 낮춰 보세요");
}

juce::String MainView::hintFor (juce::Component* c) const
{
   #if JUCE_MAC
    const bool mac = true;
   #else
    const bool mac = false;
   #endif
    const bool simple = view == ViewId::Simple;
    for (auto* x = c; x != nullptr && x != this; x = x->getParentComponent())
    {
        if (auto* w = dynamic_cast<Words*> (x))      // the words under a control stand for it
            x = &w->getControl();
        if (simple)
        {
            if (! levers[kCompInLever]->isUp())
                for (int k : { (int) kThreshKnob, (int) kRatioKnob, (int) kGainKnob })
                    if (x == stepped[k] || x == wells[k])
                        return compressOffHint (steppedSpec (k).caption);
            if (! levers[kSatLever]->isUp() && (x == continuous[kDriveKnob] || x == wells[(int) kNumStepKnobs + (int) kDriveKnob]))
                return ko (u8"DRIVE — SAT가 꺼져 있어 지금은 색이 입혀지지 않습니다. Full에서 SAT를 올리면 켜집니다");
            if (! levers[kCompInLever]->isUp() && ! levers[kLimInLever]->isUp() && (x == continuous[kMixKnob] || x == wells[(int) kNumStepKnobs + (int) kMixKnob]))
                return ko (u8"MIX — COMPRESS와 LIMIT이 모두 꺼져 있어 지금은 섞을 소리가 없습니다");
        }
        if (x == &grMeter)
        {
            auto t = ko (u8"GR — 지금 줄어든 양: ");
            const bool two = grMeter.hasTwoNeedles();
            if (two)
                t << "L " << juce::String (shownGr[0], 1) << ko (u8" dB · R ") << juce::String (shownGr[1], 1) << " dB";
            else
                t << juce::String (juce::jmax (shownGr[0], shownGr[1]), 1) << " dB";
            if (juce::jmax (shownGr[0], shownGr[1]) >= 0.05f)
                t << (limiting ? ko (u8" (LIMIT이 누르는 중)") : juce::String (" (COMPRESS)"));
            return t;
        }
        if (x == &vuMeter)
        {
            const auto reading = shownVu < -20.0f ? ko (u8"-20 VU 아래") : oneDecimal (shownVu) + " VU";
            return ko (u8"OUT — 출력 VU: ") + reading + " (0 VU = " + juce::String (juce::roundToInt (4.0 - kDbuAtFullScale)) + " dBFS = +4 dBu)";
        }
        if (x == stepped[kCompRecKnob] || x == stepped[kLimRecKnob])
            if (static_cast<SteppedKnob*> (x)->getIndex() >= kAuto1)
                return recoveryAutoHint();
        if (x == stepped[kGainKnob] && ! levers[kCompInLever]->isUp())
            return gainOffHint();
        if (x == levers[kLinkLever] && proc.isMonoLayout())
            return linkMonoHint();
        if (x == &gearButton && isShownSmaller())
            return ko (u8"설정(톱니) — 테마, 화면 배율. 고른 ") + percent (theme->getScale()) + ko (u8"는 이 화면보다 커서 ") + percent (shownScale) + ko (u8"로 보입니다");
        const auto& props = x->getProperties();
        if (props.contains ("hint"))
            return keyNames (props["hint"].toString(), mac);
    }
    return defaultHint();
}

juce::Component* MainView::controlAt (juce::Point<float> p) const
{
    juce::Component* nearest = nullptr;
    float distance = 0.0f;
    for (const auto& z : zones)
    {
        const float d = z.r.getCentre().getDistanceFrom (p);
        if (z.r.contains (p) && (nearest == nullptr || d < distance))
        {
            nearest = z.control;
            distance = d;
        }
    }
    return nearest;
}

juce::String MainView::hintAt (juce::Point<float> p)
{
    auto* c = getComponentAt (p);
    return hintFor (c == nullptr || c == this ? controlAt (p) : c);
}

void MainView::updateHint()
{
    auto* under = juce::Desktop::getInstance().getMainMouseSource().getComponentUnderMouse();
    if (under == this)
        under = controlAt (mouseAt);
    showHint (hintFor (under != nullptr && isParentOf (under) ? under : nullptr));
}

void MainView::showHint (const juce::String& text)
{
    if (text == hintLabel.getText())
        return;
    // the longest list of settings takes the version's place too
    const bool wide = textWidth (hintLabel.getFont(), text) > (float) hintBox.getWidth();
    versionLabel.setVisible (! wide);
    hintLabel.setBounds (wide ? wideHintBox : hintBox);
    hintLabel.setText (text, juce::dontSendNotification);
}

void MainView::timerCallback()
{
    tick (juce::Time::getMillisecondCounterHiRes());
}

void MainView::tick (double now)
{
    if (! wasShown && getPeer() != nullptr)
    {
        wasShown = true;
        if (onShown) onShown();
    }

    // audio arrives in bursts: the displays take new readings only on new blocks, keep them between bursts (large
    // buffers, a host that works ahead: they can be further apart than a quarter of a second), and go to rest once
    // nothing has arrived for longer than that
    const auto blocks = proc.blockCount.load();
    const bool fresh = blocks != lastBlocks;
    lastBlocks = blocks;
    if (fresh)
    {
        const double gap = now - lastFreshMs;
        restAfterMs = gap > kLongestGapMs ? 0.0 : juce::jmax (1.5 * gap, 0.9 * restAfterMs);      // (longer: a pause, not a burst)
        lastFreshMs = now;
    }
    const bool stale = now - lastFreshMs >= juce::jlimit (kStaleMs, kLongestGapMs, restAfterMs);
    const float dt = lastTickMs > 0.0 ? (float) juce::jlimit (0.0, 0.5, (now - lastTickMs) / 1000.0) : 0.0f;
    lastTickMs = now;

    const bool bypassed = ! levers[kBypassLever]->isUp();
    const bool mono = proc.isMonoLayout();
    const bool linked = levers[kLinkLever]->isUp();
    if (fresh || stale)
    {
        const bool working = ! stale && ! bypassed;
        const float gr[2] { working ? proc.grDb[0].load() : 0.0f, working ? proc.grDb[1].load() : 0.0f };
        const float comp = working ? proc.compGrDb.load() : 0.0f, lim = working ? proc.limGrDb.load() : 0.0f;
        if (juce::jmax (comp, lim) >= 0.05f)
            limiting = lim > comp + 0.1f;
        const float avg = stale ? 0.0f : juce::jmax (proc.outAvg[0].load(), proc.outAvg[1].load());
        if (fresh)
            proc.outAvgTaken.store (true);      // the next reading is the mean of the audio from now on

        // (more than the scale has room for goes to the needles as it is: they are drawn at their stop, their numbers go on)
        const bool two = ! linked && ! mono;
        grMeter.setTargets (grProportion (two ? gr[0] : juce::jmax (gr[0], gr[1])), grProportion (gr[1]), two);
        vuMeter.setTargets (kVuScale * avg, 0.0f, false);

        compLamp.setTarget (Lamp::sectionTarget (comp));
        limLamp.setTarget (Lamp::sectionTarget (lim));
        if (fresh)
        {
            const float heat = proc.heatDb.exchange (-120.0f);
            heatLamp.setTarget (bypassed ? 0.0f : Lamp::heatTarget (heat));
            if (proc.outPeak.exchange (0.0f) >= 1.0f)
                overUntilMs = now + kOverHoldMs;
        }
        else
        {
            heatLamp.setTarget (0.0f);
        }
    }
    overLamp.setTarget (now < overUntilMs ? 1.0f : 0.0f);       // (what leaves the plug-in, also when it is bypassed)

    for (auto* l : { &compLamp, &limLamp, &heatLamp, &overLamp })
        l->tick (dt);
    grMeter.tick (dt);
    vuMeter.tick (dt);
    for (int c = 0; c < 2; ++c)
        shownGr[c] = grFromProportion (grMeter.getNeedle (grMeter.hasTwoNeedles() ? c : 0));
    const float vu = vuMeter.getNeedle (0);
    shownVu = vu > 0.0f ? 3.0f + 20.0f * std::log10 (vu) : -100.0f;
    for (auto* k : stepped)
        k->tick (dt);

    if (view != theme->getView() && ! isAnyKnobHeld())      // switched elsewhere while a knob was held here
        applyView();
    refreshStates();
    refreshHidden();
    for (auto* w : wells)
        w->refreshIfStale();
    refreshButtons();
    updateHint();

    // about once a second: a theme picked in another copy of the plug-in that does not share this one's memory
    // (a VST3 and an Audio Unit in one host) reaches this window through the settings file
    if (++ticks % 60 == 0)
        theme->syncWithFile();
}

void MainView::paint (juce::Graphics& g)
{
    // the panel is drawn once, at the pixel size it is shown in, and again only when the theme, the scale or the view changes
    const float scale = juce::jmax (0.25f, g.getInternalContext().getPhysicalPixelScaleFactor());
    if (plate.isNull() || std::abs (scale - plateScale) > 1.0e-4f || plateTheme != currentTheme() || plateView != view)
    {
        plateScale = scale;
        plateTheme = currentTheme();
        plateView = view;
        plate = juce::Image (juce::Image::RGB, juce::roundToInt ((float) geo::kWidth * scale), juce::roundToInt ((float) geo::kHeight * scale), false);
        juce::Graphics pg (plate);
        pg.addTransform (juce::AffineTransform::scale (scale));
        drawFaceplate (pg, pal(), view);
    }
    g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
    g.drawImage (plate, getLocalBounds().toFloat());
}

//==============================================================================
KohakuAudioProcessorEditor::KohakuAudioProcessorEditor (KohakuAudioProcessor& p)
    : AudioProcessorEditor (p), view (p)
{
    setLookAndFeel (&lnf);
    addAndMakeVisible (view);
    view.onScaleChanged = view.onShown = [this] { fitToScreen(); };
    setResizable (false, false);        // the size is the UI scale setting (gear button)
    fitToScreen();
}

KohakuAudioProcessorEditor::~KohakuAudioProcessorEditor()
{
    view.onScaleChanged = nullptr;
    view.onShown = nullptr;
    setLookAndFeel (nullptr);
}

float KohakuAudioProcessorEditor::fittingScale (float chosen, juce::Rectangle<int> screen) noexcept
{
    if (screen.isEmpty())
        return chosen;
    const int height = juce::jmin (screen.getWidth() * geo::kHeight / geo::kWidth, screen.getHeight() - kHostBar);
    return juce::jmin (chosen, juce::jmax (0.5f, (float) height / (float) geo::kHeight));
}

void KohakuAudioProcessorEditor::setScreenForTesting (std::function<juce::Rectangle<int> (bool)> f) { screenForTesting() = std::move (f); }

// The screen the window is on; before it has one, the screen with the mouse: that is where it is being opened.
juce::Rectangle<int> KohakuAudioProcessorEditor::screenArea() const
{
    const bool shown = getPeer() != nullptr;
    if (screenForTesting())
        return screenForTesting() (shown);
    const auto& displays = juce::Desktop::getInstance().getDisplays();
    const auto here = getScreenBounds();
    const auto* d = shown ? displays.getDisplayForRect (here) : nullptr;
    if (d == nullptr || ! d->logicalBounds.intersects (here.toFloat()))
        d = displays.getDisplayForPoint (juce::Desktop::getMousePosition().toFloat());
    if (d == nullptr)
        d = displays.getPrimaryDisplay();
    return d != nullptr ? d->userBounds.toNearestInt() : juce::Rectangle<int>();
}

// The chosen scale stays what it is, also in the settings file; it counts again on a screen with room for it.
void KohakuAudioProcessorEditor::fitToScreen()
{
    scale = fittingScale (theme->getScale(), screenArea());
    view.setShownScale (scale);
    view.setTransform (juce::AffineTransform::scale (scale));
    setSize (juce::roundToInt ((float) geo::kWidth * scale), juce::roundToInt ((float) geo::kHeight * scale));
    view.setBounds (0, 0, geo::kWidth, geo::kHeight);
}

void KohakuAudioProcessorEditor::paint (juce::Graphics& g) { g.fillAll (pal().plateBottom); }

void KohakuAudioProcessorEditor::resized()
{
    view.setBounds (0, 0, geo::kWidth, geo::kHeight);
}
