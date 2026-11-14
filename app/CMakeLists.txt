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
    NEEDS_WEB_BROWSER FALSE
    NEEDS_CURL FALSE)

target_sources(Divague PRIVATE
    Source/AppState.cpp
    Source/AudioHost.cpp
    Source/DivagueLookAndFeel.cpp
    Source/Main.cpp
    Source/MainComponent.cpp)

if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
    target_sources(Divague PRIVATE Source/AudioRouting.mm)
endif()

juce_add_binary_data(DivagueAssets
    NAMESPACE Assets
    HEADER_NAME DivagueAssets.h
    SOURCES
        "${DIVAGUE_ASSET_DIR}/models/modern_a.nam"
        "${DIVAGUE_ASSET_DIR}/models/modern_b.nam"
        "${DIVAGUE_ASSET_DIR}/models/mesa_a.nam"
        "${DIVAGUE_ASSET_DIR}/models/mesa_b.nam"
        "${DIVAGUE_ASSET_DIR}/models/clean_a.nam"
        "${DIVAGUE_ASSET_DIR}/models/clean_b.nam"
        "${DIVAGUE_ASSET_DIR}/cabs/processed/mesa_os_57_m160.f32"
        "${DIVAGUE_ASSET_DIR}/cabs/processed/ml_best.f32"
        "${DIVAGUE_ASSET_DIR}/cabs/processed/bogren_gates.f32"
        "${DIVAGUE_ASSET_DIR}/cabs/processed/bogren_clean.f32")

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
