# HookList: the list of the functions an extension can hook by name, made from the finished program (see HookList.cpp and cmake/Hooks.cmake).
set(sources HookList.cpp Headers.cpp Pdb.cpp)

# It runs during the build. On another system than Windows the compiler of the client makes nothing that can run there: that of the system builds it.
if (NOT CMAKE_HOST_WIN32)
    find_program(TOUNDRA_HOST_CXX NAMES c++ g++ clang++ REQUIRED DOC "Compiler of the system the client is built on")
    list(TRANSFORM sources PREPEND ${CMAKE_CURRENT_SOURCE_DIR}/)
    # Not named as the target: CMake would take the file for the target, which would wait for itself.
    set(program ${CMAKE_BINARY_DIR}/bin/hook-list)
    file(GLOB headers CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/*.h)
    add_custom_command(OUTPUT ${program}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_BINARY_DIR}/bin
        COMMAND ${TOUNDRA_HOST_CXX} -std=c++20 -O2 -Wall -Wextra -I${CMAKE_SOURCE_DIR} ${sources} -o ${program}
        DEPENDS ${sources} ${headers} ${CMAKE_SOURCE_DIR}/game/extensions/HookListFormat.h
        VERBATIM)
    add_custom_target(HookListProgram DEPENDS ${program})
    add_executable(HookList IMPORTED GLOBAL)
    set_target_properties(HookList PROPERTIES IMPORTED_LOCATION ${program})
    add_dependencies(HookList HookListProgram)
    return ()
endif ()

add_executable(HookList EXCLUDE_FROM_ALL ${sources})
target_include_directories(HookList PRIVATE ${CMAKE_SOURCE_DIR})
target_compile_options(HookList PRIVATE -fno-lto -Wall -Wextra)
