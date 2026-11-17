juce_add_gui_app(Divague
    PRODUCT_NAME "Divague"
    BUNDLE_ID "com.sdeleon.divague"
    COMPANY_NAME "Divague"
    ICON_BIG "${DIVAGUE_ASSET_DIR}/icon/icon.png"
    MICROPHONE_PERMISSION_ENABLED TRUE
    MICROPHONE_PERMISSION_TEXT "Divague needs audio input to process your guitar."
    BACKGROUND_AUDIO_ENABLED TRUE
    STATUS_BAR_HIDDEN TRUE
    REQUIRES_FULL_SCREEN TRUE
    TARGETED_DEVICE_FAMILY "1,2"
    IPHONE_SCREEN_ORIENTATIONS UIInterfaceOrientationLandscapeLeft UIInterfaceOrientationLandscapeRight
    IPAD_SCREEN_ORIENTATIONS UIInterfaceOrientationLandscapeLeft UIInterfaceOrientationLandscapeRight
    FILE_SHARING_ENABLED TRUE
    DOCUMENT_BROWSER_ENABLED TRUE
    PLIST_TO_MERGE "<plist><dict><key>NSLocalNetworkUsageDescription</key><string>Divague syncs your songs, setlists and tones with your computer over the local network.</string></dict></plist>"
    NEEDS_WEB_BROWSER FALSE
    NEEDS_CURL FALSE)

target_sources(Divague PRIVATE
    Source/AudioHost.cpp
    Source/Controller.cpp
    Source/Library.cpp
    Source/Main.cpp
    Source/MainComponent.cpp
    Source/SyncService.cpp
    Source/ui/BlockScope.cpp
    Source/ui/MixScreen.cpp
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
    target_sources(Divague PRIVATE Source/AudioRouting.mm)
endif()

# Every capture and processed cabinet in the assets folder is bundled. To add an
# amp: drop its .nam file in assets/models and give it an entry in the catalogue
# (core/src/Tone.cpp).
file(GLOB DIVAGUE_MODELS CONFIGURE_DEPENDS "${DIVAGUE_ASSET_DIR}/models/*.nam")
file(GLOB DIVAGUE_CABS CONFIGURE_DEPENDS "${DIVAGUE_ASSET_DIR}/cabs/processed/*.f32")

juce_add_binary_data(DivagueAssets
    NAMESPACE Assets
    HEADER_NAME DivagueAssets.h
    SOURCES ${DIVAGUE_MODELS} ${DIVAGUE_CABS})

target_compile_definitions(Divague PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_APPLICATION_NAME_STRING="$<TARGET_PROPERTY:Divague,JUCE_PRODUCT_NAME>"
    JUCE_APPLICATION_VERSION_STRING="$<TARGET_PROPERTY:Divague,JUCE_VERSION>")

target_link_libraries(Divague
    PRIVATE
        divague_core
        DivagueAssets
        juce::juce_audio_devices
        juce::juce_audio_formats
        juce::juce_data_structures
        juce::juce_gui_basics
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags)

if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
    set_target_properties(Divague PROPERTIES
        XCODE_ATTRIBUTE_CODE_SIGN_STYLE "Automatic"
        XCODE_ATTRIBUTE_CODE_SIGN_IDENTITY "Apple Development"
        XCODE_ATTRIBUTE_DEVELOPMENT_TEAM "${DIVAGUE_DEVELOPMENT_TEAM}")
endif()

# Tests of the app layer (library on disk, sync over sockets, controller). They
# build the same sources as the app, minus its interface, into a console program.
if(DIVAGUE_BUILD_TESTS AND NOT CMAKE_SYSTEM_NAME STREQUAL "iOS")
    juce_add_console_app(divague_app_tests PRODUCT_NAME "divague_app_tests")

    target_sources(divague_app_tests PRIVATE
        Source/AudioHost.cpp
        Source/Controller.cpp
        Source/Library.cpp
        Source/SyncService.cpp
        ../tests/app/AppTestMain.cpp
        ../tests/app/AppTests.cpp)

    target_compile_definitions(divague_app_tests PRIVATE
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_MODAL_LOOPS_PERMITTED=1)

    target_link_libraries(divague_app_tests
        PRIVATE
            divague_core
            DivagueAssets
            juce::juce_audio_devices
            juce::juce_audio_formats
            juce::juce_data_structures
            juce::juce_events
        PUBLIC
            juce::juce_recommended_config_flags)
endif()

# The tone server: a headless program that serves a library to the app on
# other devices. It shares the app's library and sync code and has no interface,
# so it also builds on a Linux machine.
if(NOT CMAKE_SYSTEM_NAME STREQUAL "iOS")
    juce_add_console_app(divague-server PRODUCT_NAME "divague-server")

    target_sources(divague-server PRIVATE
        Source/Library.cpp
        Source/SyncService.cpp
        ../server/Main.cpp)

    target_compile_definitions(divague-server PRIVATE
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_MODAL_LOOPS_PERMITTED=1)

    target_link_libraries(divague-server
        PRIVATE
            divague_core
            juce::juce_audio_formats
            juce::juce_data_structures
            juce::juce_events
        PUBLIC
            juce::juce_recommended_config_flags)
endif()

# Tests of the plugin's processor (state, macro knobs, the library link), built
# without its interface.
if(DIVAGUE_BUILD_TESTS AND NOT CMAKE_SYSTEM_NAME STREQUAL "iOS")
    juce_add_console_app(divague_plugin_tests PRODUCT_NAME "divague_plugin_tests")

    target_sources(divague_plugin_tests PRIVATE
        Source/AudioHost.cpp
        Source/Controller.cpp
        Source/Library.cpp
        Source/SyncService.cpp
        ../plugin/ToneProcessor.cpp
        ../tests/app/AppTestMain.cpp
        ../tests/app/PluginTests.cpp)

    target_compile_definitions(divague_plugin_tests PRIVATE
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_MODAL_LOOPS_PERMITTED=1)

    target_link_libraries(divague_plugin_tests
        PRIVATE
            divague_core
            DivagueAssets
            juce::juce_audio_devices
            juce::juce_audio_formats
            juce::juce_audio_processors
            juce::juce_data_structures
            juce::juce_events
        PUBLIC
            juce::juce_recommended_config_flags)
endif()
