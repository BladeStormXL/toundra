# The storage of files in Blizzard's network format (TACT): its lists, its catalogue and the reading of its files, from a
# folder of this computer or from a web server (download). It knows nothing of the game.
file(GLOB PRIVATE_SOURCES CONFIGURE_DEPENDS "*.cpp" "download/*.cpp")

add_library(Casc STATIC
    ${PRIVATE_SOURCES}
)

target_include_directories(Casc
    PUBLIC
        ${CMAKE_SOURCE_DIR}
)

# BlizzardCore, for its MD5, and back: it opens the files of the game.
target_link_libraries(Casc
    PRIVATE
        BlizzardCore
        libdeflate
        unordered_dense
        winhttp
)

# New code: it is held to the warnings.
target_compile_options(Casc PRIVATE -Wall -Wextra -Wconversion)
