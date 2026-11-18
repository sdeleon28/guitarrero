# Guitarrero's tone builder as a plugin for a DAW. It is made of the same parts as
# the app: the core's blocks and chain, the app's library on disk, and the tone
# builder interface.

juce_add_plugin(GuitarreroTone
    PRODUCT_NAME "Guitarrero Tone"
    COMPANY_NAME "Guitarrero"
    BUNDLE_ID "com.sdeleon.guitarrero.tone"
    # The codes predate the name Guitarrero; DAW projects find the plugin by them.
    PLUGIN_MANUFACTURER_CODE Dvge
    PLUGIN_CODE Dvtn
    FORMATS VST3 AU
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    COPY_PLUGIN_AFTER_BUILD FALSE
    VST3_CATEGORIES Fx Distortion
    AU_MAIN_TYPE kAudioUnitType_Effect)

target_sources(GuitarreroTone PRIVATE
    ToneEditor.cpp
    ToneProcessor.cpp
    ../app/Source/Library.cpp
    ../app/Source/ui/BlockScope.cpp
    ../app/Source/ui/Theme.cpp
    ../app/Source/ui/ToneBuilder.cpp
    ../app/Source/ui/Widgets.cpp)

target_compile_definitions(GuitarreroTone PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0)

target_link_libraries(GuitarreroTone
    PRIVATE
        guitarrero_core
        GuitarreroAssets
        juce::juce_audio_formats
        juce::juce_audio_utils
        juce::juce_data_structures
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags)

# A development aid: renders the plugin's window to an image without a host.
juce_add_console_app(guitarrero_plugin_snapshot PRODUCT_NAME "guitarrero_plugin_snapshot")

target_sources(guitarrero_plugin_snapshot PRIVATE
    SnapshotMain.cpp
    ToneEditor.cpp
    ToneProcessor.cpp
    ../app/Source/Library.cpp
    ../app/Source/ui/BlockScope.cpp
    ../app/Source/ui/Theme.cpp
    ../app/Source/ui/ToneBuilder.cpp
    ../app/Source/ui/Widgets.cpp)

target_compile_definitions(guitarrero_plugin_snapshot PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_MODAL_LOOPS_PERMITTED=1
    JUCE_USE_CURL=0)

target_link_libraries(guitarrero_plugin_snapshot
    PRIVATE
        guitarrero_core
        GuitarreroAssets
        juce::juce_audio_formats
        juce::juce_audio_utils
        juce::juce_data_structures
    PUBLIC
        juce::juce_recommended_config_flags)
