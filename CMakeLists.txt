cmake_minimum_required(VERSION 3.22)

project(DeepDive VERSION 0.1.0 LANGUAGES C CXX)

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
    GIT_TAG 8.0.4
    GIT_SHALLOW ON)
FetchContent_MakeAvailable(JUCE)

# Optional app icon: a square PNG named icon.png next to this file.
set(DD_ICON_ARGS "")
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/icon.png")
    set(DD_ICON_ARGS ICON_BIG "${CMAKE_CURRENT_SOURCE_DIR}/icon.png")
endif()

set(DD_ENGINE
    Source/engine/Fft.h
    Source/engine/Dut.h
    Source/engine/Signals.h
    Source/engine/Measure.h
    Source/engine/Checkup.h
    Source/engine/Report.h)

juce_add_plugin(DeepDive
    COMPANY_NAME "uFx"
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

target_link_libraries(DeepDive
    PRIVATE
        juce::juce_audio_utils
        juce::juce_audio_processors
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

# ASIO for the Windows standalone app (the same setup as TheWorkshop). The SDK headers are in asiosdk/common. If
# that folder is missing the app still builds and uses the normal Windows drivers. Check the SDK's licence terms
# (GPLv3 or Steinberg's proprietary licence) before sharing a build with ASIO inside.
if(WIN32)
    # low-latency option that needs no SDK or driver: shows up as "Windows Audio (Exclusive Mode)"
    target_compile_definitions(DeepDive PUBLIC JUCE_WASAPI_EXCLUSIVE=1)

    file(GLOB_RECURSE DD_ASIO_HDR "${CMAKE_CURRENT_SOURCE_DIR}/asiosdk/*iasiodrv.h")
    if(DD_ASIO_HDR)
        list(GET DD_ASIO_HDR 0 DD_ASIO_FIRST)
        get_filename_component(DD_ASIO_DIR "${DD_ASIO_FIRST}" DIRECTORY)
        message(STATUS "ASIO enabled, SDK headers in ${DD_ASIO_DIR}")

        # JUCE's ASIO code was written for the old SDK, where ASIOInt32 was 'long'; the open-source SDK uses int32_t.
        # Same size on Windows, but different pointer types to C++, so a COPY of the headers in the build folder is
        # patched (the repo is not modified).
        set(DD_ASIO_PATCHED "${CMAKE_BINARY_DIR}/asio_patched")
        file(REMOVE_RECURSE "${DD_ASIO_PATCHED}")
        file(MAKE_DIRECTORY "${DD_ASIO_PATCHED}")
        file(GLOB DD_ASIO_COPY
            "${DD_ASIO_DIR}/asio*.h"
            "${DD_ASIO_DIR}/iasiodrv.h"
            "${DD_ASIO_DIR}/combase.h"
            "${DD_ASIO_DIR}/wxdebug.h")
        file(COPY ${DD_ASIO_COPY} DESTINATION "${DD_ASIO_PATCHED}")
        if(EXISTS "${DD_ASIO_PATCHED}/asio.h")
            file(READ "${DD_ASIO_PATCHED}/asio.h" DD_ASIO_TEXT)
            string(REPLACE "typedef int32_t ASIOInt32;"   "typedef long ASIOInt32;"           DD_ASIO_TEXT "${DD_ASIO_TEXT}")
            string(REPLACE "typedef uint32_t ASIOUInt32;" "typedef unsigned long ASIOUInt32;" DD_ASIO_TEXT "${DD_ASIO_TEXT}")
            file(WRITE "${DD_ASIO_PATCHED}/asio.h" "${DD_ASIO_TEXT}")
        endif()

        target_compile_definitions(DeepDive PUBLIC JUCE_ASIO=1 IEEE754_64FLOAT=1 NATIVE_INT64=0)
        target_include_directories(DeepDive PUBLIC "${DD_ASIO_PATCHED}")
    else()
        message(STATUS "ASIO SDK not found - building without ASIO")
    endif()
endif()

# Command-line runner: DeepDiveCli <plugin.vst3> --checkup --html report.html  (exit code 1 when a check fails)
juce_add_console_app(DeepDiveCli PRODUCT_NAME "DeepDiveCli" COMPANY_NAME "uFx")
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
