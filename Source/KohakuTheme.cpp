#include "KohakuTheme.h"

#include <atomic>

namespace kohaku
{

namespace
{
    std::atomic<int> gTheme { (int) ThemeId::Sakura };

    juce::File& settingsFileOverride()
    {
        static juce::File f;
        return f;
    }

    juce::PropertiesFile::Options settingsOptions()
    {
        juce::PropertiesFile::Options o;
        o.applicationName = "Kohaku";
        o.filenameSuffix = ".settings";
        o.folderName = "Kohaku";
        o.osxLibrarySubFolder = "Application Support";
        o.storageFormat = juce::PropertiesFile::storeAsXML;
        o.millisecondsBeforeSaving = -1;   // saved explicitly
        return o;
    }

    juce::Colour c (juce::uint32 argb) { return juce::Colour (argb); }

    // Pink enamel panel with amber knobs (the default).
    Palette makeSakura()
    {
        Palette p;
        p.light = true;
        p.plateTop = c (0xfff3dde2);
        p.plateBottom = c (0xffebcdd5);
        p.ear = c (0xffe6c4cd);
        p.ink = c (0xff5a2e3f);
        p.inkDim = c (0xff74475a);
        p.engraveHi = juce::Colours::white.withAlpha (0.55f);
        p.engraveDy = 0.8f;
        p.capHi = c (0xfff6c978);
        p.cap = c (0xffd08a2e);
        p.capLo = c (0xff8a4b12);
        p.capEdge = c (0xff5c300c);
        p.pointer = c (0xfffff4e0);
        p.pointerEdge = c (0xff4a2a10);
        p.lampOff = c (0xff56303a);
        p.lampOn = c (0xffffa63d);
        p.lampHeatOn = c (0xffff8a2a);
        p.lampRedOn = c (0xffff4f5e);
        p.meterFaceHi = c (0xfffff7e6);
        p.meterFaceLo = c (0xfff4dfb8);
        p.meterInk = c (0xff3b2a20);
        p.needle = c (0xff2a1a12);
        p.needle2 = c (0xffb22644);
        p.meterRed = c (0xffb22644);
        p.bezel = c (0xff3a2a30);
        p.wellBg = c (0xfffffdfb);
        p.wellText = c (0xff5a2e3f);
        p.wellLine = c (0xffd9b3bf);
        p.screwHi = c (0xfff2eeea);
        p.screwLo = c (0xffa9a39c);
        p.screwSlot = c (0xff5e5650);
        p.bar = c (0xfffbe4ec);
        p.barText = c (0xff5a3947);
        p.buttonOn = c (0xfff5adc4);
        p.buttonOnText = c (0xff531d35);
        p.buttonOnLine = c (0xffb23a60);
        p.popupBg = c (0xfffff7fa);
        p.popupText = c (0xff5a3947);
        p.popupHeader = c (0xff7f5767);
        p.popupHighlight = c (0xfff9d6e2);
        p.popupHighlightText = c (0xff4a2633);
        p.editorBg = c (0xffffffff);
        p.accent = c (0xffec85a6);
        p.blossom = c (0xffe889a8);
        p.blossomEye = c (0xffc54a78);
        p.amberHi = c (0xffffd27a);
        p.amberLo = c (0xffb8651a);
        p.crinkle = false;
        return p;
    }

    // Black wrinkle paint with amber knobs.
    Palette makeDark()
    {
        Palette p;
        p.light = false;
        p.plateTop = c (0xff1e1c1a);
        p.plateBottom = c (0xff151413);
        p.ear = c (0xff0f0f10);
        p.ink = c (0xffeadfc6);
        p.inkDim = c (0xffb0a58f);
        p.engraveHi = juce::Colours::black.withAlpha (0.6f);
        p.engraveDy = -0.8f;
        p.capHi = c (0xfff8cf7e);
        p.cap = c (0xffd38f2f);
        p.capLo = c (0xff7e430e);
        p.capEdge = c (0xff2a1606);
        p.pointer = c (0xfffff4e0);
        p.pointerEdge = c (0xff3a2008);
        p.lampOff = c (0xff4a3a22);
        p.lampOn = c (0xfff2a93b);
        p.lampHeatOn = c (0xffff8a2a);
        p.lampRedOn = c (0xffff4f4f);
        p.meterFaceHi = c (0xfff6dfa6);
        p.meterFaceLo = c (0xffe3bd72);
        p.meterInk = c (0xff2a2016);
        p.needle = c (0xff1a120c);
        p.needle2 = c (0xff961b14);
        p.meterRed = c (0xff961b14);
        p.bezel = c (0xff050608);
        p.wellBg = c (0xff0e1014);
        p.wellText = c (0xfff2a93b);
        p.wellLine = c (0xff2a2f3a);
        p.screwHi = c (0xff9a9da4);
        p.screwLo = c (0xff4a4d54);
        p.screwSlot = c (0xff15171b);
        p.bar = c (0xff10131b);
        p.barText = c (0xffc9ced8);
        p.buttonOn = c (0xff2f6f4a);
        p.buttonOnText = juce::Colours::white;
        p.buttonOnLine = c (0xff63b488);
        p.popupBg = c (0xff151924);
        p.popupText = c (0xffc9ced8);
        p.popupHeader = c (0xff8b93a3);
        p.popupHighlight = c (0xff2a3040);
        p.popupHighlightText = juce::Colours::white;
        p.editorBg = c (0xff151924);
        p.accent = c (0xfff2a93b);
        p.blossom = juce::Colours::transparentBlack;
        p.blossomEye = juce::Colours::transparentBlack;
        p.amberHi = c (0xffffd27a);
        p.amberLo = c (0xffa8560f);
        p.crinkle = true;
        return p;
    }
}

const Palette& paletteFor (ThemeId id) noexcept
{
    static const Palette sakura = makeSakura();
    static const Palette dark = makeDark();
    return id == ThemeId::Dark ? dark : sakura;
}

const char* themeName (ThemeId id) noexcept
{
    return id == ThemeId::Dark ? "Dark" : "Sakura";
}

const char* viewName (ViewId id) noexcept
{
    return id == ViewId::Full ? "Full" : "Simple";
}

ThemeId currentTheme() noexcept
{
    return gTheme.load() == (int) ThemeId::Dark ? ThemeId::Dark : ThemeId::Sakura;
}

const Palette& pal() noexcept
{
    return paletteFor (currentTheme());
}

//==============================================================================
juce::File ThemeManager::getSettingsFile()
{
    if (settingsFileOverride() != juce::File())
        return settingsFileOverride();
    return settingsOptions().getDefaultFile();
}

void ThemeManager::setSettingsFileForTesting (const juce::File& f)
{
    settingsFileOverride() = f;
}

namespace
{
    /** What the settings file says, from one read of it; whatever it does not say (or says wrongly) is the default. */
    struct Saved
    {
        bool readable = false;
        ThemeId theme = ThemeId::Sakura;
        float scale = 1.0f;
        ViewId view = ViewId::Simple;
    };

    Saved readSettings()
    {
        Saved s;
        const auto file = ThemeManager::getSettingsFile();
        if (! file.existsAsFile())
            return s;
        juce::PropertiesFile props (file, settingsOptions());
        s.readable = props.isValidFile();
        if (props.getValue ("theme") == themeName (ThemeId::Dark))
            s.theme = ThemeId::Dark;
        const float saved = (float) props.getDoubleValue ("scale", 1.0);
        for (float k : kScales)
            if (std::abs (saved - k) < 0.01f)
                s.scale = k;
        if (props.getValue ("view") == viewName (ViewId::Full))
            s.view = ViewId::Full;
        return s;
    }
}

ThemeId ThemeManager::loadSaved()    { return readSettings().theme; }
float ThemeManager::loadSavedScale() { return readSettings().scale; }
ViewId ThemeManager::loadSavedView() { return readSettings().view; }

ThemeManager::ThemeManager()
{
    const auto saved = readSettings();
    gTheme = (int) saved.theme;
    scale = saved.scale;
    view = saved.view;
    if (saved.readable)     // (otherwise syncWithFile tries again)
        noteFile();
}

void ThemeManager::noteFile()
{
    const auto file = getSettingsFile();
    fileTime = file.getLastModificationTime().toMilliseconds();
    fileSize = file.existsAsFile() ? file.getSize() : -1;
}

void ThemeManager::syncWithFile()
{
    const auto file = getSettingsFile();
    const auto t = file.getLastModificationTime().toMilliseconds();
    const auto size = file.existsAsFile() ? file.getSize() : -1;
    if (t == fileTime && size == fileSize)
        return;
    // gone, locked by another program, half written, damaged: it says nothing. The windows stay as they are
    const auto saved = readSettings();
    if (! saved.readable)
        return;
    fileTime = t;
    fileSize = size;
    if (saved.theme != currentTheme() || std::abs (saved.scale - scale) > 1.0e-4f || saved.view != view)
    {
        gTheme = (int) saved.theme;
        scale = saved.scale;
        view = saved.view;
        sendSynchronousChangeMessage();
    }
}

void ThemeManager::save (const juce::String& key, const juce::var& value)
{
    const auto file = getSettingsFile();
    if (! file.existsAsFile() || file.hasWriteAccess())      // (JUCE tries for half a second to replace a write-protected file)
    {
        juce::PropertiesFile props (file, settingsOptions());
        if (! file.existsAsFile() || ! props.isValidFile())      // nothing to read in it: all of it, as the windows show it
        {
            props.setValue ("theme", themeName (currentTheme()));
            props.setValue ("scale", (double) scale);
            props.setValue ("view", viewName (view));
        }
        props.setValue (key, value);
        props.saveIfNeeded();
    }
    noteFile();
}

void ThemeManager::setScale (float s)
{
    scale = juce::jlimit (0.75f, 2.0f, s);
    save ("scale", (double) scale);
    sendSynchronousChangeMessage();
}

void ThemeManager::setTheme (ThemeId id)
{
    gTheme = (int) id;
    save ("theme", themeName (id));
    sendSynchronousChangeMessage();
}

void ThemeManager::setView (ViewId v)
{
    view = v;
    save ("view", viewName (v));
    sendSynchronousChangeMessage();
}

} // namespace kohaku
