# The headers of the functions of a finished program, for the extensions written in C++ against WarcraftXL, in one archive for each version of
# the client (third-party/hook-list/Headers.h). The .pdb of the program is beside it. Run by the target HookHeaders, or by hand:
#
#   cmake -DHOOK_LIST=<HookList.exe> -DPROGRAM=<client.exe> -DSOURCE=<its sources> -DVERSION=<ClientVersion.h of its build> -DOUTPUT=<folder>
#         [-DBUILT=<where the sources were when it was made>] -P cmake/PackHookHeaders.cmake
#
# Makes <OUTPUT>/<client>-hooks-<commit>.zip, which holds wxl/hooks.
foreach (needed HOOK_LIST PROGRAM SOURCE VERSION OUTPUT)
    if (NOT DEFINED ${needed})
        message(FATAL_ERROR "PackHookHeaders.cmake needs -D${needed}=")
    endif ()
endforeach ()

if (NOT DEFINED BUILT)
    set(BUILT "${SOURCE}")
endif ()

file(STRINGS "${VERSION}" lines REGEX "#define CLIENT_(BUILD|COMMIT) ")
string(REGEX MATCH "CLIENT_BUILD ([0-9]+)" found "${lines}")
set(build "${CMAKE_MATCH_1}")
string(REGEX MATCH "CLIENT_COMMIT \"([^\"]+)\"" found "${lines}")
set(commit "${CMAKE_MATCH_1}")

if (NOT build OR NOT commit)
    message(FATAL_ERROR "${VERSION} does not say the build and the commit of the client")
endif ()

get_filename_component(client "${PROGRAM}" NAME_WE)
set(folder "${OUTPUT}/${client}-hooks-${commit}")
file(REMOVE_RECURSE "${folder}")
execute_process(COMMAND "${HOOK_LIST}" "${PROGRAM}" --source "${SOURCE}" --built "${BUILT}" --headers "${folder}" --client "${client}"
        --build "${build}" --commit "${commit}" --threads "${SOURCE}/third-party/hook-list/threads.txt"
    RESULT_VARIABLE result)

if (result EQUAL 0)
    execute_process(COMMAND "${CMAKE_COMMAND}" -E tar cf "${folder}.zip" --format=zip wxl WORKING_DIRECTORY "${folder}" RESULT_VARIABLE result)
endif ()

file(REMOVE_RECURSE "${folder}")

if (NOT result EQUAL 0)
    message(FATAL_ERROR "no headers of ${PROGRAM}")
endif ()

file(SIZE "${folder}.zip" size)
message(STATUS "${folder}.zip: ${size} bytes")
