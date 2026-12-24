cmake_minimum_required(VERSION 3.24)
project(MicEchoCanceller VERSION 1.2.4 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
include(FetchContent)

# The release source kit also supports building without network access.
function(dependency name repository revision hash)
    set(url "https://codeload.github.com/${repository}/tar.gz/${revision}")
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${name}.tar.gz")
        set(url "${CMAKE_CURRENT_SOURCE_DIR}/${name}.tar.gz")
    endif()
    FetchContent_Declare(${name} URL "${url}" URL_HASH "SHA256=${hash}")
endfunction()
dependency(juce juce-framework/JUCE d6181bde38d858c283c3b7bf699ce6340c050b5d
    AB02A58F4CC0E42102A22E863E8BBE3AAA1C3E72899FD567154A5A1AA7898219)
dependency(aec3 Enaium/webrtc-aec3 4252234fc2101396d30820ada8c9fc28050cc697
    935B1696DA60DAE6374C525B3349651D806C65D69EB01253923BF0CA513AD9D8)
FetchContent_MakeAvailable(juce aec3)
include(src/cmake/WebRTC.cmake)
add_library(echo STATIC src/Echo.cpp)
target_link_libraries(echo PRIVATE rtc)

# Keep the original IDs so existing VST3 sessions can restore their state.
juce_add_plugin(MicEchoCanceller
    COMPANY_NAME "Local Audio" BUNDLE_ID "local.audio.discordaec"
    PLUGIN_MANUFACTURER_CODE LcAu PLUGIN_CODE Daec
    FORMATS VST3 PRODUCT_NAME "Mic Echo Canceller"
    VST3_CATEGORIES Fx Restoration)
get_target_property(juce_code MicEchoCanceller JUCE_GENERATED_SOURCES_DIRECTORY)
add_custom_command(OUTPUT "${juce_code}/MicEchoCanceller_resources.rc" APPEND
    DEPENDS "${juce_code}/Info.txt")
target_sources(MicEchoCanceller PRIVATE src/Plugin.cpp src/Loopback.cpp src/Guided.cpp)
target_compile_definitions(MicEchoCanceller PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0 JUCE_USE_FLAC=0 JUCE_USE_OGGVORBIS=0)
target_compile_options(MicEchoCanceller PRIVATE /utf-8)
target_link_libraries(MicEchoCanceller PRIVATE echo juce::juce_audio_processors
    juce::juce_audio_devices juce::juce_dsp)
enable_testing()
add_executable(check_echo src/tests/Check.cpp)
target_include_directories(check_echo PRIVATE src)
target_link_libraries(check_echo PRIVATE MicEchoCanceller)
add_test(NAME simulated_room COMMAND check_echo)
add_executable(check_panel src/tests/CheckPanel.cpp)
target_include_directories(check_panel PRIVATE "${juce_SOURCE_DIR}/modules")
target_link_libraries(check_panel PRIVATE MicEchoCanceller)
add_test(NAME editor_and_state COMMAND check_panel)
add_executable(check_cable EXCLUDE_FROM_ALL src/tests/CableCheck.cpp)
target_include_directories(check_cable PRIVATE src "${juce_SOURCE_DIR}/modules")
target_link_libraries(check_cable PRIVATE MicEchoCanceller)
