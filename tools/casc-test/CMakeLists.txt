# Checks the reader of a storage (engine/casc) on storages made in code, whole and damaged, so that no file of the game is
# needed: "ninja CascTest", then "CascTest". It prints each failed check and ends with 1 when there is one.
# "CascTest --storage <folder>" opens a real one instead, reads all its files and says how long it took.
add_executable(CascTest EXCLUDE_FROM_ALL
    BuiltStorage.cpp
    CascTest.cpp
    RealStorage.cpp
    StorageFilesTest.cpp
    # How many threads the engine starts: its library needs the rest of the engine.
    ${CMAKE_SOURCE_DIR}/engine/base/Processor.cpp
)

target_link_libraries(CascTest
    PRIVATE
        BlizzardCore
        Casc
        Storm
        Os
        zlib
        psapi
        unordered_dense
)

# The headers of the engine have parameters they do not use.
target_compile_options(CascTest PRIVATE -Wall -Wextra -Wno-unused-parameter)
