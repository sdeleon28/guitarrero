juce_add_gui_app(Guitarrero
    PRODUCT_NAME "Guitarrero"
    BUNDLE_ID "${GUITARRERO_BUNDLE_ID}"
    COMPANY_NAME "Guitarrero"
    ICON_BIG "${GUITARRERO_ASSET_DIR}/icon/icon.png"
    MICROPHONE_PERMISSION_ENABLED TRUE
    MICROPHONE_PERMISSION_TEXT "Guitarrero needs audio input to process your guitar."
    BACKGROUND_AUDIO_ENABLED TRUE
    STATUS_BAR_HIDDEN TRUE
    REQUIRES_FULL_SCREEN TRUE
    TARGETED_DEVICE_FAMILY "1,2"
    IPHONE_SCREEN_ORIENTATIONS UIInterfaceOrientationLandscapeLeft UIInterfaceOrientationLandscapeRight
    IPAD_SCREEN_ORIENTATIONS UIInterfaceOrientationLandscapeLeft UIInterfaceOrientationLandscapeRight
    FILE_SHARING_ENABLED TRUE
    DOCUMENT_BROWSER_ENABLED TRUE
    PLIST_TO_MERGE "<plist><dict><key>NSLocalNetworkUsageDescription</key><string>Guitarrero syncs your songs, setlists and tones with your computer over the local network.</string></dict></plist>"
    NEEDS_WEB_BROWSER FALSE
    NEEDS_CURL FALSE)

target_sources(Guitarrero PRIVATE
    Source/AudioHost.cpp
    Source/Arranger.cpp
    Source/Bouncer.cpp
    Source/Controller.cpp
    Source/Library.cpp
    Source/Main.cpp
    Source/MainComponent.cpp
    Source/RigSettings.cpp
    Source/Mixer.cpp
    Source/Playhead.cpp
    Source/SongDocument.cpp
    Source/SongStore.cpp
    Source/Tones.cpp
    Source/SyncService.cpp
    Source/ui/BlockScope.cpp
    Source/ui/LaunchFlashOverlay.cpp
    Source/ui/MixScreen.cpp
    Source/ui/CurveEditor.cpp
    Source/ui/PerformScreen.cpp
    Source/ui/SetlistsScreen.cpp
    Source/ui/SettingsScreen.cpp
    Source/ui/SongScreen.cpp
    Source/ui/Theme.cpp
    Source/ui/ToneBuilder.cpp
    Source/ui/TonesScreen.cpp
    Source/ui/TunerScreen.cpp
    Source/ui/Widgets.cpp)

if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
    target_sources(Guitarrero PRIVATE Source/AudioRouting.mm Source/ui/Haptics.mm)
endif()

# Every capture and processed cabinet in the assets folder is bundled. To add an
# amp: drop its .nam file in assets/models and give it an entry in the catalogue
# (core/src/Tone.cpp).
file(GLOB GUITARRERO_MODELS CONFIGURE_DEPENDS "${GUITARRERO_ASSET_DIR}/models/*.nam")
file(GLOB GUITARRERO_CABS CONFIGURE_DEPENDS "${GUITARRERO_ASSET_DIR}/cabs/processed/*.f32")

juce_add_binary_data(GuitarreroAssets
    NAMESPACE Assets
    HEADER_NAME GuitarreroAssets.h
    SOURCES ${GUITARRERO_MODELS} ${GUITARRERO_CABS})

target_compile_definitions(Guitarrero PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_APPLICATION_NAME_STRING="$<TARGET_PROPERTY:Guitarrero,JUCE_PRODUCT_NAME>"
    JUCE_APPLICATION_VERSION_STRING="$<TARGET_PROPERTY:Guitarrero,JUCE_VERSION>")

target_link_libraries(Guitarrero
    PRIVATE
        guitarrero_core
        GuitarreroAssets
        juce::juce_audio_devices
        juce::juce_audio_formats
        juce::juce_data_structures
        juce::juce_gui_basics
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags)

if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
    set_target_properties(Guitarrero PROPERTIES
        XCODE_ATTRIBUTE_CODE_SIGN_STYLE "Automatic"
        XCODE_ATTRIBUTE_CODE_SIGN_IDENTITY "Apple Development"
        XCODE_ATTRIBUTE_DEVELOPMENT_TEAM "${GUITARRERO_DEVELOPMENT_TEAM}")
endif()

# Tests of the app layer (library on disk, sync over sockets, controller). They
# build the same sources as the app, minus its interface, into a console program.
if(GUITARRERO_BUILD_TESTS AND NOT CMAKE_SYSTEM_NAME STREQUAL "iOS")
    juce_add_console_app(guitarrero_app_tests PRODUCT_NAME "guitarrero_app_tests")

    target_sources(guitarrero_app_tests PRIVATE
        Source/AudioHost.cpp
        Source/Arranger.cpp
        Source/Bouncer.cpp
        Source/Controller.cpp
        Source/Library.cpp
        Source/RigSettings.cpp
        Source/Mixer.cpp
        Source/Playhead.cpp
        Source/SongDocument.cpp
        Source/SongStore.cpp
        Source/Tones.cpp
        Source/SyncService.cpp
        ../tests/app/AppTestMain.cpp
        ../tests/app/AppTests.cpp)

    target_compile_definitions(guitarrero_app_tests PRIVATE
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_MODAL_LOOPS_PERMITTED=1)

    target_link_libraries(guitarrero_app_tests
        PRIVATE
            guitarrero_core
            GuitarreroAssets
            juce::juce_audio_devices
            juce::juce_audio_formats
            juce::juce_data_structures
            juce::juce_events
            juce::juce_graphics
        PUBLIC
            juce::juce_recommended_config_flags)
endif()

# The tone server: a headless program that serves a library to the app on
# other devices. It shares the app's library and sync code and has no interface,
# so it also builds on a Linux machine.
if(NOT CMAKE_SYSTEM_NAME STREQUAL "iOS")
    juce_add_console_app(guitarrero-server PRODUCT_NAME "guitarrero-server")

    target_sources(guitarrero-server PRIVATE
        Source/Library.cpp
        Source/SyncService.cpp
        ../server/Main.cpp)

    target_compile_definitions(guitarrero-server PRIVATE
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_MODAL_LOOPS_PERMITTED=1)

    target_link_libraries(guitarrero-server
        PRIVATE
            guitarrero_core
            juce::juce_audio_formats
            juce::juce_data_structures
            juce::juce_events
        PUBLIC
            juce::juce_recommended_config_flags)
endif()

# Tests of the plugin's processor (state, macro knobs, the library link), built
# without its interface.
if(GUITARRERO_BUILD_TESTS AND NOT CMAKE_SYSTEM_NAME STREQUAL "iOS")
    juce_add_console_app(guitarrero_plugin_tests PRODUCT_NAME "guitarrero_plugin_tests")

    target_sources(guitarrero_plugin_tests PRIVATE
        Source/AudioHost.cpp
        Source/Arranger.cpp
        Source/Bouncer.cpp
        Source/Controller.cpp
        Source/Library.cpp
        Source/RigSettings.cpp
        Source/Mixer.cpp
        Source/Playhead.cpp
        Source/SongDocument.cpp
        Source/SongStore.cpp
        Source/Tones.cpp
        Source/SyncService.cpp
        ../plugin/ToneProcessor.cpp
        ../tests/app/AppTestMain.cpp
        ../tests/app/PluginTests.cpp)

    target_compile_definitions(guitarrero_plugin_tests PRIVATE
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_MODAL_LOOPS_PERMITTED=1)

    target_link_libraries(guitarrero_plugin_tests
        PRIVATE
            guitarrero_core
            GuitarreroAssets
            juce::juce_audio_devices
            juce::juce_audio_formats
            juce::juce_audio_processors
            juce::juce_data_structures
            juce::juce_events
        PUBLIC
            juce::juce_recommended_config_flags)
endif()
