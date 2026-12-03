add_executable(guitarrero_tests
    TestMain.cpp
    BasicDspTests.cpp
    BlockTests.cpp
    BounceTests.cpp
    ChainCacheTests.cpp
    EditHistoryTests.cpp
    LaunchFlashTests.cpp
    LfoTests.cpp
    MidiRemoteTests.cpp
    TransposeTests.cpp
    PresetTests.cpp
    ScopeTests.cpp
    ProgramChangeTests.cpp
    SessionTests.cpp
    SongDataTests.cpp
    SongEditsTests.cpp
    SongGridTests.cpp
    SongLanesTests.cpp
    SongTests.cpp
    StemPlayerTests.cpp
    SyncTests.cpp
    TakePeaksTests.cpp
    TakeRecorderTests.cpp
    TakesTests.cpp
    ToneRackTests.cpp
    ToneTests.cpp
    TransportTests.cpp
    TunerTests.cpp)
target_link_libraries(guitarrero_tests PRIVATE guitarrero_core)
target_compile_definitions(guitarrero_tests PRIVATE GUITARRERO_ASSET_DIR="${GUITARRERO_ASSET_DIR}")
add_test(NAME guitarrero_tests COMMAND guitarrero_tests)
