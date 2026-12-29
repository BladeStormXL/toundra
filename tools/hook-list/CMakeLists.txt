# HookList: the list of the functions an extension can hook by name, made from the finished program (see HookList.cpp and cmake/Hooks.cmake).
add_executable(HookList EXCLUDE_FROM_ALL HookList.cpp Headers.cpp Pdb.cpp)
target_include_directories(HookList PRIVATE ${CMAKE_SOURCE_DIR})
target_compile_options(HookList PRIVATE -fno-lto -Wall -Wextra)
