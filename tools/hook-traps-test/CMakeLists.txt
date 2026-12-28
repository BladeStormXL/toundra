# HookTrapsTest: what cmake/Hooks.cmake asks of the compiler closes each trap (see HookTrapsTest.cpp). Release only: the traps are those of
# the optimiser of the whole program.
add_executable(HookTrapsTest EXCLUDE_FROM_ALL Marked.cpp HookTrapsTest.cpp Hooks.cpp)
add_executable(HookTrapsTestOneFile EXCLUDE_FROM_ALL OneFile.cpp Hooks.cpp)

foreach (target HookTrapsTest HookTrapsTestOneFile)
    target_compile_options(${target} PRIVATE -g -gcodeview)
    target_link_options(${target} PRIVATE -Wl,--pdb=)
    target_link_libraries(${target} PRIVATE dbghelp)
endforeach ()

# The one file that is no part of the optimised program: it stands for a DLL.
set_source_files_properties(Hooks.cpp PROPERTIES COMPILE_OPTIONS "-fno-lto")
# A property of a file takes its options one by one.
string(REPLACE "SHELL:-mllvm " "-mllvm;" options "${WOWDECOMP_HOOKS_OPTIONS}")
set_source_files_properties(Marked.cpp OneFile.cpp PROPERTIES COMPILE_OPTIONS "${options}")
