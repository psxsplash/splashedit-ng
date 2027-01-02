add_executable(splashpack-cli
    main.cpp
    common.cpp
    parser.cpp
    self_dir.cpp
    commands/audio.cpp
    commands/blocks.cpp
    commands/build.cpp
    commands/disc.cpp
    commands/export.cpp
    commands/font.cpp
    commands/gpudump.cpp
    commands/import.cpp
    commands/import_clips.cpp
    commands/import_unity.cpp
    commands/licence.cpp
    commands/luac.cpp
    commands/player.cpp
    commands/project_file.cpp
    commands/resave.cpp
    commands/texstats.cpp)
target_link_libraries(splashpack-cli PRIVATE splashcore)
target_include_directories(splashpack-cli PRIVATE ${PROJECT_SOURCE_DIR} ${args_SOURCE_DIR})
