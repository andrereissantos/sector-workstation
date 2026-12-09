cmake_minimum_required(VERSION 3.22)

project(SectorWorkstation VERSION 0.1.0 LANGUAGES C CXX OBJC OBJCXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_OSX_DEPLOYMENT_TARGET "13.0" CACHE STRING "Minimum macOS deployment target")

include(FetchContent)

# Fetch JUCE 8 pinned to stable release 8.0.11
FetchContent_Declare(
    JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG        8.0.11
    GIT_SHALLOW    TRUE
)
FetchContent_MakeAvailable(JUCE)

# Embedded kid-friendly workstation UI assets (compiled into BinaryData)
juce_add_binary_data(SectorWorkstationUiAssets
    HEADER_NAME "UiAssetsBinaryData.h"
    NAMESPACE   SectorUiAssets
    SOURCES
        ui/index.html
        ui/styles.css
        ui/app.js
)

juce_add_gui_app(SectorWorkstation
    PRODUCT_NAME                "Sector Workstation"
    COMPANY_NAME                "Sector Audio"
    BUNDLE_ID                   "com.sectoraudio.sectorworkstation"
    ICON_BIG                    "${CMAKE_CURRENT_SOURCE_DIR}/assets/icon.png"
    ICON_SMALL                  "${CMAKE_CURRENT_SOURCE_DIR}/assets/icon.png"
    MICROPHONE_PERMISSION_ENABLED TRUE
    MICROPHONE_PERMISSION_TEXT  "Sector Workstation needs audio input access for Focusrite Scarlett microphone and instrument channels."
)

target_sources(SectorWorkstation
    PRIVATE
        src/app/Main.cpp
        src/audio/AudioEngine.cpp
        src/midi/MidiLogic.cpp
        src/midi/MidiControllerProfile.cpp
        src/midi/MidiLearnMap.cpp
        src/midi/MidiControllerManager.cpp
        src/midi/KeyLabBridge.cpp
        src/looper/LooperEngine.cpp
        src/config/RigConfig.cpp
        src/config/AppSettings.cpp
        src/config/RigBankManager.cpp
        src/ui/WebUiBridge.cpp
)

target_include_directories(SectorWorkstation
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_compile_definitions(SectorWorkstation
    PRIVATE
        JUCE_WEB_BROWSER=1
        JUCE_USE_CURL=0
        JUCE_APPLICATION_NAME_STRING="$<TARGET_PROPERTY:SectorWorkstation,JUCE_PRODUCT_NAME>"
        JUCE_APPLICATION_VERSION_STRING="$<TARGET_PROPERTY:SectorWorkstation,JUCE_VERSION>"
        JUCE_PLUGINHOST_AU=1
        JUCE_PLUGINHOST_VST3=1
        JUCE_STRICT_REFCOUNTEDPOINTER=1
        SECTOR_PROJECT_ROOT="${CMAKE_CURRENT_SOURCE_DIR}"
)

target_link_libraries(SectorWorkstation
    PRIVATE
        SectorWorkstationUiAssets
        juce::juce_audio_basics
        juce::juce_audio_devices
        juce::juce_audio_formats
        juce::juce_audio_processors
        juce::juce_audio_utils
        juce::juce_core
        juce::juce_data_structures
        juce::juce_events
        juce::juce_graphics
        juce::juce_gui_basics
        juce::juce_gui_extra
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags
)

# Lightweight single-file deterministic smoke test (pure C++20, zero hardware mocks)
add_executable(SectorSmokeTest
    tests/core_logic_test.cpp
    src/midi/MidiLogic.cpp
)

target_include_directories(SectorSmokeTest
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_compile_features(SectorSmokeTest PRIVATE cxx_std_20)
target_compile_options(SectorSmokeTest PRIVATE -Wall -Wextra)

# JUCE-linked integration test executable (headless console app, zero GUI window overhead)
juce_add_console_app(SectorIntegrationTest
    PRODUCT_NAME "SectorIntegrationTest"
)

target_sources(SectorIntegrationTest
    PRIVATE
        tests/integration_test.cpp
        src/midi/MidiLogic.cpp
        src/midi/MidiControllerProfile.cpp
        src/midi/MidiLearnMap.cpp
        src/midi/MidiControllerManager.cpp
        src/midi/KeyLabBridge.cpp
        src/config/RigConfig.cpp
        src/config/AppSettings.cpp
        src/config/RigBankManager.cpp
)

target_include_directories(SectorIntegrationTest
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_compile_definitions(SectorIntegrationTest
    PRIVATE
        JUCE_USE_CURL=0
        JUCE_STRICT_REFCOUNTEDPOINTER=1
        SECTOR_PROJECT_ROOT="${CMAKE_CURRENT_SOURCE_DIR}"
)

target_link_libraries(SectorIntegrationTest
    PRIVATE
        juce::juce_audio_basics
        juce::juce_audio_devices
        juce::juce_core
        juce::juce_data_structures
        juce::juce_events
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags
)

target_compile_features(SectorIntegrationTest PRIVATE cxx_std_20)
target_compile_options(SectorIntegrationTest PRIVATE -Wall -Wextra)
set_target_properties(SectorIntegrationTest PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
)

enable_testing()
add_test(NAME SectorSmokeTest COMMAND SectorSmokeTest)
add_test(NAME SectorIntegrationTest COMMAND SectorIntegrationTest)
