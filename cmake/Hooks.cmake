# Hooks by name (the table "hooks" of game/extensions/ext_tables.h): which libraries keep a place for one in each of their
# functions, and what the compiler must not do there.
#
#   -fpatchable-function-entry=18,16   sixteen free bytes before each function and an instruction of two bytes that does nothing at its
#                                      entry: a hook is a jump written there, and no code of the function moves.
#   -finline-hint-functions            only what is written inline is copied into its callers.
#   -fno-optimize-sibling-calls        a function that ends by calling itself is not made a loop: each of its calls passes its entry.
#   -force-attribute=noipa             the callers know nothing of a function but its declaration, as if it were in another program: no
#                                      argument, result or call is dropped because of what its body does. clang has no word for it in the
#                                      sources; LLVM describes it in its language reference.
#
# The list of the functions is made from the finished program and its debug information, so these builds have a .pdb.
set(WOWDECOMP_HOOKS "OFF" CACHE STRING "Hooks by name: OFF, GAME (the game and the interface) or WIDE (all but the hot libraries)")
set_property(CACHE WOWDECOMP_HOOKS PROPERTY STRINGS OFF GAME WIDE)
option(WOWDECOMP_HOOKS_LIST "Make the .pdb and the list of the functions" ON)
option(WOWDECOMP_HOOKS_STRICT "Stop the build when the list does not hold; OFF: only say it" ON)
set(WOWDECOMP_HOOKS_INLINE "-finline-hint-functions" CACHE STRING "What keeps a function out of its callers")
set(WOWDECOMP_HOOKS_OPTIONS -fpatchable-function-entry=18,16 ${WOWDECOMP_HOOKS_INLINE} -fno-optimize-sibling-calls "SHELL:-mllvm -force-attribute=noipa")

if (WOWDECOMP_HOOKS AND WOWDECOMP_HOOKS_LIST)
    add_compile_options($<$<CONFIG:Release>:-g> $<$<CONFIG:Release>:-gcodeview>)
    add_link_options($<$<CONFIG:Release>:-Wl,--pdb=>)
endif ()

# The folders of the sources that belong to them, for the check of HookList.
set(WOWDECOMP_HOOKED --marked game --marked engine/ui --not game/ecs --not game/extensions)
if (WOWDECOMP_HOOKS STREQUAL "WIDE")
    list(APPEND WOWDECOMP_HOOKED --marked engine/base --marked engine/blizzard-core --marked engine/console --marked engine/event --marked engine/models --marked engine/platform --marked engine/services --marked engine/sound --marked engine/storm)
endif ()

# The list beside a program, made and checked each time it is linked: the build stops when a function of a marked folder has no place, and,
# with POINTS, when a promised point is gone or has another signature. With LENIENT it is only said.
function (wowdecomp_hooks_list program)
    if (NOT WOWDECOMP_HOOKS OR NOT WOWDECOMP_HOOKS_LIST)
        return ()
    endif ()
    set(lenient $<NOT:$<BOOL:${WOWDECOMP_HOOKS_STRICT}>>)
    if ("${ARGN}" STREQUAL "LENIENT")
        set(lenient 1)
    endif ()
    if ("${ARGN}" STREQUAL "POINTS")
        set(points --points ${CMAKE_SOURCE_DIR}/tools/hook-list/points.txt)
    endif ()
    add_dependencies(${program} HookList)
    add_custom_command(TARGET ${program} POST_BUILD
        COMMAND $<TARGET_FILE:HookList> $<TARGET_FILE:${program}> --source ${CMAKE_SOURCE_DIR} ${WOWDECOMP_HOOKED} ${points} --lenient ${lenient}
            --out $<TARGET_FILE_DIR:${program}>/$<TARGET_FILE_BASE_NAME:${program}>.hooks --text $<TARGET_FILE_DIR:${program}>/$<TARGET_FILE_BASE_NAME:${program}>.hooks.txt
        VERBATIM)
endfunction ()

# Every library made in these folders. A library that must stay as fast as it can is named after LESS.
function (wowdecomp_hookable)
    cmake_parse_arguments(HOOKS "" "" "FOLDERS;LESS" ${ARGN})
    foreach (folder ${HOOKS_FOLDERS})
        get_property(targets DIRECTORY ${CMAKE_SOURCE_DIR}/${folder} PROPERTY BUILDSYSTEM_TARGETS)
        foreach (target ${targets})
            get_target_property(type ${target} TYPE)
            if (type MATCHES "STATIC_LIBRARY|OBJECT_LIBRARY" AND NOT target IN_LIST HOOKS_LESS)
                foreach (option ${WOWDECOMP_HOOKS_OPTIONS})
                    target_compile_options(${target} PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:${option}>")
                endforeach ()
                target_compile_definitions(${target} PRIVATE WOWDECOMP_HOOKABLE=1)
            endif ()
        endforeach ()
    endforeach ()
endfunction ()
