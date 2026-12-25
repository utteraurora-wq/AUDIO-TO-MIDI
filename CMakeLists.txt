cmake_minimum_required(VERSION 3.22)
project(NoteCatcher VERSION 0.1.0)
set(CMAKE_CXX_STANDARD 17)
include(FetchContent)
FetchContent_Declare(JUCE GIT_REPOSITORY https://github.com/juce-framework/JUCE.git GIT_TAG 8.0.4)
FetchContent_MakeAvailable(JUCE)
juce_add_plugin(NoteCatcher
  PRODUCT_NAME "NoteCatcher" COMPANY_NAME "NoteCatcher"
  PLUGIN_MANUFACTURER_CODE Ntct PLUGIN_CODE Nc01
  FORMATS VST3 IS_SYNTH FALSE
  NEEDS_MIDI_INPUT FALSE NEEDS_MIDI_OUTPUT TRUE)
target_sources(NoteCatcher PRIVATE Source/Plugin.cpp)
target_compile_definitions(NoteCatcher PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0)
target_link_libraries(NoteCatcher PRIVATE juce::juce_audio_utils PUBLIC juce::juce_recommended_config_flags)
