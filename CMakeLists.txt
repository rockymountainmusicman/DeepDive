cmake_minimum_required(VERSION 3.22)

project(DeepDive VERSION 0.1.1 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

option(DEEPDIVE_ENGINE_ONLY "Build only the JUCE-free engine test (no JUCE download)" OFF)

# JUCE-free engine test (no framework needed)
enable_testing()
add_executable(DeepDiveEngineTest tests/EngineTest.cpp)
add_test(NAME DeepDiveEngineTest COMMAND DeepDiveEngineTest)

if(DEEPDIVE_ENGINE_ONLY)
    return()
endif()

include(FetchContent)
FetchContent_Declare(
    JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG 8.0.12
    GIT_SHALLOW ON)
FetchContent_MakeAvailable(JUCE)

# Optional app icon: a square PNG named icon.png next to this file.
set(DD_ICON_ARGS "")
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/icon.png")
    set(DD_ICON_ARGS ICON_BIG "${CMAKE_CURRENT_SOURCE_DIR}/icon.png"
                     ICON_SMALL "${CMAKE_CURRENT_SOURCE_DIR}/icons/icon-small.png")
endif()

set(DD_ENGINE
    Source/engine/Fft.h
    Source/engine/Dut.h
    Source/engine/Signals.h
    Source/engine/Measure.h
    Source/engine/Checkup.h
    Source/engine/Report.h)

juce_add_plugin(DeepDive
    COMPANY_NAME "Umberfield Audio"
    PLUGIN_MANUFACTURER_CODE uFx1
    PLUGIN_CODE DpDv
    FORMATS VST3 Standalone AU
    PRODUCT_NAME "DeepDive"
    BUNDLE_ID com.ufxaudio.deepdive
    MICROPHONE_PERMISSION_ENABLED TRUE
    MICROPHONE_PERMISSION_TEXT "DeepDive needs your audio input to process it."
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE
    VST3_CATEGORIES Fx Analyzer
    ${DD_ICON_ARGS})

# JUCE has just made an .ico or .icns from the PNGs. Use the hand-drawn ones instead: they have a simpler drawing for the
# smallest sizes.
get_target_property(DD_ICON_FILE DeepDive JUCE_ICON_FILE)
if(DD_ICON_FILE)
    get_filename_component(DD_ICON_EXT "${DD_ICON_FILE}" EXT)
    configure_file("${CMAKE_CURRENT_SOURCE_DIR}/icons/DeepDive${DD_ICON_EXT}" "${DD_ICON_FILE}" COPYONLY)
endif()

target_sources(DeepDive PRIVATE
    ${DD_ENGINE}
    Source/host/PluginDut.h
    Source/host/PluginHost.h
    Source/ui/Look.h
    Source/ui/Plot.h
    Source/ui/Spectrogram.h
    Source/ui/Panels.h
    Source/PluginProcessor.cpp
    Source/PluginProcessor.h
    Source/PluginEditor.cpp
    Source/PluginEditor.h)

target_compile_definitions(DeepDive PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_PLUGINHOST_VST3=1
    JUCE_DISPLAY_SPLASH_SCREEN=0)

# the standalone program's own window: maximize button, and a corner grip that stops at the edges of the screen
target_sources(DeepDive_Standalone PRIVATE Source/StandaloneApp.cpp)
target_compile_definitions(DeepDive_Standalone PRIVATE JUCE_USE_CUSTOM_PLUGIN_STANDALONE_APP=1)

target_link_libraries(DeepDive
    PRIVATE
        juce::juce_audio_utils
        juce::juce_audio_processors
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

# ASIO for the Windows standalone app. JUCE has shipped the ASIO headers since 8.0.11, so no SDK folder is needed here.
if(WIN32)
    # WASAPI exclusive is a low-latency option without an ASIO driver: shows up as "Windows Audio (Exclusive Mode)"
    target_compile_definitions(DeepDive PUBLIC JUCE_ASIO=1 JUCE_WASAPI_EXCLUSIVE=1)
endif()

# Command-line runner: DeepDiveCli <plugin.vst3> --checkup --html report.html  (exit code 1 when a check fails)
juce_add_console_app(DeepDiveCli PRODUCT_NAME "DeepDiveCli" COMPANY_NAME "Umberfield Audio")
target_sources(DeepDiveCli PRIVATE cli/Main.cpp ${DD_ENGINE} Source/host/PluginDut.h Source/host/PluginHost.h)
target_compile_definitions(DeepDiveCli PRIVATE
    JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_PLUGINHOST_VST3=1 JUCE_DISPLAY_SPLASH_SCREEN=0)
target_link_libraries(DeepDiveCli
    PRIVATE
        juce::juce_audio_utils
        juce::juce_audio_processors
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags)
