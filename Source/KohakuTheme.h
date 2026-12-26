#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace kohaku
{

enum class ThemeId { Sakura = 0, Dark = 1 };

/** Simple: the controls one needs, large, each with a few plain words. Full: everything. */
enum class ViewId { Simple = 0, Full = 1 };

/** Every colour the editor draws with; one instance per theme. */
struct Palette
{
    bool light = true;

    juce::Colour plateTop, plateBottom, ear;                 // the front panel and its rack ears
    juce::Colour ink, inkDim;                                // engraved lettering
    juce::Colour engraveHi;                                  // the lettering's second edge (engraveDy below / above)
    float engraveDy = 0.8f;
    juce::Colour capHi, cap, capLo, capEdge, pointer, pointerEdge;   // amber knob caps
    juce::Colour lampOff, lampOn, lampHeatOn, lampRedOn;
    juce::Colour meterFaceHi, meterFaceLo, meterInk, needle, needle2, meterRed, bezel;
    juce::Colour wellBg, wellText, wellLine;                 // value wells, buttons
    juce::Colour screwHi, screwLo, screwSlot;
    juce::Colour bar, barText;                               // hint bar
    juce::Colour buttonOn, buttonOnText, buttonOnLine;
    juce::Colour popupBg, popupText, popupHeader, popupHighlight, popupHighlightText, editorBg, accent;
    juce::Colour blossom, blossomEye;                        // the blossom caught in the amber drop (transparent = none)
    juce::Colour amberHi, amberLo;                           // the amber drop by the name
    bool crinkle = false;                                    // wrinkle-paint texture on the panel
};

const Palette& paletteFor (ThemeId) noexcept;
const char* themeName (ThemeId) noexcept;
const char* viewName (ViewId) noexcept;

/** The theme in effect for every Kohaku editor in this process (message thread). */
ThemeId currentTheme() noexcept;
const Palette& pal() noexcept;

/** The UI scales offered in the settings menu. */
constexpr float kScales[] = { 0.75f, 1.0f, 1.25f, 1.5f, 2.0f };

/** The saved theme, UI scale and view, shared by all open editors through juce::SharedResourcePointer.
    Sakura at 100 %, Simple, unless something else was picked. Saved in %APPDATA%\Kohaku\Kohaku.settings
    (macOS: ~/Library/Application Support/Kohaku/Kohaku.settings). */
class ThemeManager : public juce::ChangeBroadcaster
{
public:
    ThemeManager();

    void setTheme (ThemeId);
    void setScale (float);                 // 0.75 .. 2
    float getScale() const noexcept { return scale; }
    void setView (ViewId);
    ViewId getView() const noexcept { return view; }
    /** Picks up a theme, scale or view saved by another copy of the plug-in (cheap: looks at the file's time and
        size). A file that is there but cannot be read just now changes nothing; the next call tries again. */
    void syncWithFile();

    static ThemeId loadSaved();
    static float loadSavedScale();
    static ViewId loadSavedView();
    static juce::File getSettingsFile();
    static void setSettingsFileForTesting (const juce::File&);   // keeps the user's real settings untouched

private:
    void save (const juce::String& key, const juce::var& value);
    void noteFile();
    float scale = 1.0f;
    ViewId view = ViewId::Simple;
    juce::int64 fileTime = 0, fileSize = -1;
    JUCE_DECLARE_NON_COPYABLE (ThemeManager)
};

} // namespace kohaku
