file(GLOB_RECURSE PRIVATE_SOURCES CONFIGURE_DEPENDS "*.cpp")

add_library(ToundraCore STATIC
    ${PRIVATE_SOURCES}
)

target_include_directories(ToundraCore
    PUBLIC
        ${CMAKE_SOURCE_DIR}
)

target_link_libraries(ToundraCore
    PUBLIC
        blast
        lzma
        zlib
)

if(WIN32)
    target_link_libraries(ToundraCore
        PUBLIC
            wininet
    )
endif()

# The Ogg decoder of the sound cache.
target_link_libraries(ToundraCore
    PRIVATE
        Audio
)

# The tables that name the files known by a number, for the archives.
target_link_libraries(ToundraCore
    PRIVATE
        Formats
)

# The storage the files of the game may come from. It uses the MD5 of this one.
target_link_libraries(ToundraCore
    PRIVATE
        Casc
)
