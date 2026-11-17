add_executable(divague_tests
    TestMain.cpp
    BasicDspTests.cpp
    BlockTests.cpp
    PresetTests.cpp
    ScopeTests.cpp
    ProgramChangeTests.cpp
    SessionTests.cpp
    SongDataTests.cpp
    SongGridTests.cpp
    SongTests.cpp
    StemPlayerTests.cpp
    SyncTests.cpp
    ToneRackTests.cpp
    ToneTests.cpp
    TransportTests.cpp
    TunerTests.cpp)
target_link_libraries(divague_tests PRIVATE divague_core)
target_compile_definitions(divague_tests PRIVATE DIVAGUE_ASSET_DIR="${DIVAGUE_ASSET_DIR}")
add_test(NAME divague_tests COMMAND divague_tests)
