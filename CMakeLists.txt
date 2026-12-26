cmake_minimum_required(VERSION 3.22)

if(APPLE)
    # universal binary (Apple Silicon + Intel), runs on macOS 10.15+
    set(CMAKE_OSX_DEPLOYMENT_TARGET "10.15" CACHE STRING "Minimum macOS version")
    set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "Target architectures")
endif()

project(Kohaku VERSION 1.1.0)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# static MSVC runtime: the plug-in does not depend on a VC++ redistributable being installed
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# JUCE: an existing checkout given with -DKOHAKU_JUCE_DIR=..., else ./JUCE, else fetch JUCE 9.0.6
set(KOHAKU_JUCE_DIR "" CACHE PATH "Existing JUCE checkout to build against (optional)")
if(KOHAKU_JUCE_DIR AND EXISTS "${KOHAKU_JUCE_DIR}/CMakeLists.txt")
    add_subdirectory("${KOHAKU_JUCE_DIR}" "${CMAKE_BINARY_DIR}/JUCE")
elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/JUCE/CMakeLists.txt")
    add_subdirectory(JUCE)
else()
    include(FetchContent)
    FetchContent_Declare(JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG 9.0.6
        GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(JUCE)
endif()

set(KOHAKU_FORMATS VST3)
if(APPLE)
    list(APPEND KOHAKU_FORMATS AU)
endif()

juce_add_plugin(Kohaku
    COMPANY_NAME "Osamuyuu"
    PRODUCT_NAME "Kohaku"
    PLUGIN_MANUFACTURER_CODE Rply
    PLUGIN_CODE Khk1
    FORMATS ${KOHAKU_FORMATS}
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    COPY_PLUGIN_AFTER_BUILD FALSE
    VST3_CATEGORIES Fx Dynamics
    AU_MAIN_TYPE kAudioUnitType_Effect
    BUNDLE_ID com.osamuyuu.kohaku
    DESCRIPTION "Diode bridge compressor / limiter with transformer and class A colour"
    NEEDS_WEB_BROWSER FALSE
    NEEDS_CURL FALSE)

set(KOHAKU_DSP_SOURCES
    Source/KohakuDsp.cpp)

set(KOHAKU_SOURCES
    ${KOHAKU_DSP_SOURCES}
    Source/Parameters.cpp
    Source/PluginProcessor.cpp
    Source/KohakuTheme.cpp
    Source/KohakuLookAndFeel.cpp
    Source/Faceplate.cpp
    Source/Widgets.cpp
    Source/PluginEditor.cpp)

target_sources(Kohaku PRIVATE ${KOHAKU_SOURCES})

target_compile_definitions(Kohaku
    PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0
        JUCE_DISPLAY_SPLASH_SCREEN=0)

target_compile_options(Kohaku PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/utf-8>)

target_link_libraries(Kohaku
    PRIVATE
        juce::juce_audio_utils
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags)

# ---------------------------------------------------------------- test tools (not shipped)
option(KOHAKU_BUILD_TOOLS "Build the test host, the UI test and the DSP check" ON)
if(KOHAKU_BUILD_TOOLS)
    juce_add_console_app(KohakuHost PRODUCT_NAME "KohakuHost")
    target_sources(KohakuHost PRIVATE tools/KohakuHost.cpp)
    target_compile_definitions(KohakuHost PRIVATE JUCE_PLUGINHOST_VST3=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0
                               JUCE_MODAL_LOOPS_PERMITTED=1)
    if(APPLE)
        target_sources(KohakuHost PRIVATE tools/KohakuHostAU.cpp)
        target_compile_definitions(KohakuHost PRIVATE JUCE_PLUGINHOST_AU=1)
        target_link_libraries(KohakuHost PRIVATE "-framework CoreAudioKit" "-framework AudioToolbox")
    endif()
    if(WIN32)
        target_sources(KohakuHost PRIVATE tools/KohakuHostArgs.cpp)
    endif()
    target_compile_options(KohakuHost PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/utf-8>)
    target_link_libraries(KohakuHost PRIVATE juce::juce_audio_processors juce::juce_audio_formats
                          PUBLIC juce::juce_recommended_config_flags)

    juce_add_console_app(KohakuUiShot PRODUCT_NAME "KohakuUiShot")
    target_sources(KohakuUiShot PRIVATE tools/KohakuUiShot.cpp ${KOHAKU_SOURCES})
    if(WIN32)
        target_sources(KohakuUiShot PRIVATE tools/KohakuHostArgs.cpp)
    endif()
    target_compile_definitions(KohakuUiShot PRIVATE "JucePlugin_Name=\"Kohaku\"" "JucePlugin_VersionString=\"${PROJECT_VERSION}\""
                               JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_MODAL_LOOPS_PERMITTED=1)
    target_compile_options(KohakuUiShot PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/utf-8>)
    target_link_libraries(KohakuUiShot PRIVATE juce::juce_audio_utils juce::juce_dsp
                          PUBLIC juce::juce_recommended_config_flags)

    # the DSP alone (no JUCE): the bridge solver, the transformer, the class A stage, the bridge's harmonics
    add_executable(KohakuDspCheck tools/KohakuDspCheck.cpp ${KOHAKU_DSP_SOURCES})
    target_compile_options(KohakuDspCheck PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/utf-8>)
    set_target_properties(KohakuDspCheck PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/KohakuDspCheck_artefacts")
endif()
