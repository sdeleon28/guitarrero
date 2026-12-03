# Framework agnostic DSP. Nothing in here may depend on JUCE.

set(NAM_DIR "${PROJECT_SOURCE_DIR}/third_party/NeuralAmpModelerCore")

if(NOT EXISTS "${NAM_DIR}/Dependencies/eigen/Eigen/Dense")
    message(FATAL_ERROR "Eigen is missing. Run: git submodule update --init --recursive")
endif()

# Neural Amp Modeler engine
file(GLOB NAM_SOURCES CONFIGURE_DEPENDS "${NAM_DIR}/NAM/*.cpp" "${NAM_DIR}/NAM/*/*.cpp")
add_library(nam_core STATIC ${NAM_SOURCES})
target_include_directories(nam_core SYSTEM PUBLIC
    "${NAM_DIR}"
    "${NAM_DIR}/NAM"
    "${NAM_DIR}/Dependencies/eigen"
    "${NAM_DIR}/Dependencies/nlohmann")
target_compile_definitions(nam_core PUBLIC NAM_SAMPLE_FLOAT NAM_ENABLE_A2_FAST)
target_compile_features(nam_core PUBLIC cxx_std_20)
# The network is far too slow to be usable unoptimised, so optimise it in every configuration.
target_compile_options(nam_core PRIVATE -O3 -w)

# One file per kind of block. A new effect goes here and in the catalogue in src/Block.cpp.
file(GLOB GUITARRERO_BLOCKS CONFIGURE_DEPENDS src/blocks/*.cpp)

add_library(guitarrero_core STATIC
    src/AmpModel.cpp
    src/AudioClip.cpp
    src/Block.cpp
    src/Bounce.cpp
    src/Boost.cpp
    src/CabConvolver.cpp
    src/ChainCache.cpp
    src/Chain.cpp
    src/Compressor.cpp
    src/Delay.cpp
    src/EditHistory.cpp
    src/NoiseGate.cpp
    src/PitchShifter.cpp
    src/LaunchFlash.cpp
    src/MidiRemote.cpp
    src/Pedalboard.cpp
    src/Presets.cpp
    src/ProgramChange.cpp
    src/Reverb.cpp
    src/Scope.cpp
    src/Session.cpp
    src/Song.cpp
    src/SongData.cpp
    src/SongEdits.cpp
    src/SongGrid.cpp
    src/SongLanes.cpp
    src/StemPlayer.cpp
    src/Sync.cpp
    src/TakePeaks.cpp
    src/TakeRecorder.cpp
    src/Takes.cpp
    src/Tone.cpp
    src/ToneRack.cpp
    src/Transport.cpp
    src/Tuner.cpp
    ${GUITARRERO_BLOCKS})
target_include_directories(guitarrero_core PUBLIC include)
target_link_libraries(guitarrero_core PRIVATE nam_core)
target_compile_features(guitarrero_core PUBLIC cxx_std_20)
target_compile_options(guitarrero_core PRIVATE -Wall -Wextra)
if(APPLE)
    target_link_libraries(guitarrero_core PUBLIC "-framework Accelerate")
endif()
