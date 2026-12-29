file(GLOB_RECURSE PRIVATE_SOURCES CONFIGURE_DEPENDS "*.cpp")

add_library(BlizzardCore STATIC
    ${PRIVATE_SOURCES}
)

target_include_directories(BlizzardCore
    PUBLIC
        ${CMAKE_SOURCE_DIR}
)

target_link_libraries(BlizzardCore
    PUBLIC
        blast
        lzma
        zlib
)

if(WIN32)
    target_link_libraries(BlizzardCore
        PUBLIC
            wininet
    )
endif()

# The Ogg decoder of the sound cache.
target_link_libraries(BlizzardCore
    PRIVATE
        Audio
)

# The tables that name the files known by a number, for the archives.
target_link_libraries(BlizzardCore
    PRIVATE
        Formats
)

# The storage the files of the game may come from. It uses the MD5 of this one.
target_link_libraries(BlizzardCore
    PRIVATE
        Casc
)
