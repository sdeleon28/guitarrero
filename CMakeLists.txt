cmake_minimum_required(VERSION 3.22)

project(Guitarrero VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(GUITARRERO_BUILD_APP "Build the JUCE application" ON)
option(GUITARRERO_BUILD_TESTS "Build the unit tests (desktop only)" ON)
set(GUITARRERO_DEVELOPMENT_TEAM "" CACHE STRING "Apple development team used to sign the iOS app")
set(GUITARRERO_BUNDLE_ID "com.sdeleon.guitarrero" CACHE STRING "Bundle identifier of the app")

set(GUITARRERO_ASSET_DIR "${CMAKE_CURRENT_SOURCE_DIR}/assets")

add_subdirectory(core)

if(GUITARRERO_BUILD_TESTS AND NOT CMAKE_SYSTEM_NAME STREQUAL "iOS")
    enable_testing()
    add_subdirectory(tests)
endif()

if(GUITARRERO_BUILD_APP)
    add_subdirectory(third_party/JUCE EXCLUDE_FROM_ALL)
    add_subdirectory(app)
    if(NOT CMAKE_SYSTEM_NAME STREQUAL "iOS")
        add_subdirectory(plugin)
    endif()
endif()
