# The programs a server gives with the files of the game, the extension host and the extensions: their signed list, whom it is trusted from, and
# the folders they are put into. It is outside of cmake/Hooks.cmake: no extension reaches it. It knows nothing of the game.
file(GLOB PRIVATE_SOURCES CONFIGURE_DEPENDS "*.cpp")

add_library(Programs STATIC
    ${PRIVATE_SOURCES}
)

target_include_directories(Programs
    PUBLIC
        ${CMAKE_SOURCE_DIR}
)

target_link_libraries(Programs
    PRIVATE
        Casc
        bcrypt
)

target_compile_options(Programs PRIVATE -Wall -Wextra -Wconversion)
