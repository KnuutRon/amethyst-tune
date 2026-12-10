cmake_minimum_required(VERSION 3.22)

# Build a universal binary (Apple Silicon + Intel) by default on macOS.
if(APPLE AND NOT CMAKE_OSX_ARCHITECTURES)
    set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "" FORCE)
endif()
set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS version")

# Windows: link the MSVC runtime statically, so the plugin loads on PCs that
# don't have the Visual C++ Redistributable installed.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

project(AmethystTune VERSION 1.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(FetchContent)
FetchContent_Declare(
    JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG        8.0.4
    GIT_SHALLOW    TRUE
)
FetchContent_MakeAvailable(JUCE)

# Install into ~/Library/Audio/Plug-Ins after building on macOS. (On Windows the
# default VST3 folder is in Program Files and needs admin rights, so skip it.)
if(APPLE)
    set(AMETHYST_COPY_AFTER_BUILD TRUE)
else()
    set(AMETHYST_COPY_AFTER_BUILD FALSE)
endif()

juce_add_plugin(AmethystTune
    COMPANY_NAME                "Amethyst Audio"
    BUNDLE_ID                   com.amethystaudio.amethysttune
    PLUGIN_MANUFACTURER_CODE    Amth
    PLUGIN_CODE                 Amtn
    FORMATS                     AU VST3 Standalone
    PRODUCT_NAME                "Amethyst Tune"
    IS_SYNTH                    FALSE
    NEEDS_MIDI_INPUT            FALSE
    NEEDS_MIDI_OUTPUT           FALSE
    IS_MIDI_EFFECT              FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    COPY_PLUGIN_AFTER_BUILD     ${AMETHYST_COPY_AFTER_BUILD}
    VST3_CATEGORIES             Fx "Pitch Shift"
    AU_MAIN_TYPE                kAudioUnitType_Effect
)

target_sources(AmethystTune PRIVATE
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
    Source/VocalEditor.cpp
    Source/NoteEditorView.cpp
)

target_include_directories(AmethystTune PRIVATE Source)

target_compile_definitions(AmethystTune PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0
)

target_link_libraries(AmethystTune
    PRIVATE
        juce::juce_audio_utils
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags
)

# ---------------------------------------------------------------- unit tests
# Builds AmethystTuneTests: key detection accuracy on synthetic beats, the
# sidechain/Auto/Manual logic, state save/load, and a check that
# processBlock() never allocates (run it from a Debug build).
option(AMETHYST_BUILD_TESTS "Build the unit test executable" ON)
if(AMETHYST_BUILD_TESTS)
    juce_add_console_app(AmethystTuneTests PRODUCT_NAME "AmethystTuneTests")
    target_sources(AmethystTuneTests PRIVATE
        Tests/TestMain.cpp
        Tests/AllocationCounter.cpp
        Tests/KeyAnalyzerTests.cpp
        Tests/ProcessorTests.cpp
        Tests/NoteEditorTests.cpp
        Tests/EngineStressTests.cpp
        Source/PluginProcessor.cpp
        Source/PluginEditor.cpp
        Source/VocalEditor.cpp
        Source/NoteEditorView.cpp
    )
    target_include_directories(AmethystTuneTests PRIVATE Source Tests)
    target_compile_definitions(AmethystTuneTests PRIVATE
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_MODAL_LOOPS_PERMITTED=1
        JUCE_DISPLAY_SPLASH_SCREEN=0
    )
    target_link_libraries(AmethystTuneTests
        PRIVATE
            juce::juce_audio_utils
            juce::juce_dsp
        PUBLIC
            juce::juce_recommended_config_flags
            juce::juce_recommended_warning_flags
    )
endif()
