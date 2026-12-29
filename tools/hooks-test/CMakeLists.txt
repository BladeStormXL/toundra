# HooksProbe: hooks of every kind on the real client, by the table "hooks" of game/extensions/ext_tables.h. hooks_probe.dll is renamed
# WarcraftXL64.dll next to the scripted world, whose list gives client_hooks.h. Never shipped. See hooks-check.sh.
#
#   cmake --build <dir> --target HooksProbe
if (NOT TOUNDRA_SCRIPTED_WORLD OR NOT TOUNDRA_HOOKS)
    return ()
endif ()

set(HOOKS_PROBE_FUNCTIONS
    "TileLoad=map.tile-load"
    "SetTextureFile=CSimpleTexture::SetTexture(CSimpleTexture*, const char*"
    "SpellRange=Spell_C_GetMinMaxRange(Unit, const SpellRec*, float*, float*, CGObject_C*"
    "ShownDisplay=item.shown-display"
    "IsAddOnLoaded"
    "ToResize=CLayoutFrame::AddToResizeList"
    "FrameUpdate=CSimpleFrame::OnLayerUpdate"
    "ObjectPosition=CGObject_C::GetPosition"
    "GroupFileName=BuildingGroupFileName"
    "ScriptGetWidth=CScriptRegionScript.cpp!Script_GetWidth"
    "TextureDraw=CSimpleTexture::Draw"
    "ProcessFile=FrameXML_ProcessFile"
)
set(HOOKS_PROBE_STRUCTURES VisibleItem_C C3Vector CGObject_C CGObjectData)

add_custom_command(OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/client_hooks.h
    COMMAND $<TARGET_FILE:HookList> $<TARGET_FILE:ScriptedWorld> --source ${CMAKE_SOURCE_DIR} --lenient 1
        --header ${CMAKE_CURRENT_BINARY_DIR}/client_hooks.h --functions "${HOOKS_PROBE_FUNCTIONS}" --structures "${HOOKS_PROBE_STRUCTURES}"
    DEPENDS ScriptedWorld HookList
    VERBATIM)

add_library(HooksProbe MODULE EXCLUDE_FROM_ALL hooks_probe.c ${CMAKE_CURRENT_BINARY_DIR}/client_hooks.h)
target_include_directories(HooksProbe PRIVATE ${CMAKE_CURRENT_BINARY_DIR} ${CMAKE_SOURCE_DIR}/game/ecs ${CMAKE_SOURCE_DIR}/game/extensions)
set_target_properties(HooksProbe PROPERTIES PREFIX "" OUTPUT_NAME hooks_probe C_STANDARD 99 C_EXTENSIONS OFF
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin/hooks-test LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin/hooks-test)
target_compile_options(HooksProbe PRIVATE -Wall -Wextra)

# HooksHeadersProbe: the same client, with the C++ headers HookList makes for all its functions. hooks_headers_probe.dll goes to hooks-check.sh.
set(HOOKS_HEADERS ${CMAKE_CURRENT_BINARY_DIR}/headers)
add_custom_command(OUTPUT ${HOOKS_HEADERS}/wxl/hooks/Version.h
    COMMAND $<TARGET_FILE:HookList> $<TARGET_FILE:ScriptedWorld> --source ${CMAKE_SOURCE_DIR} --lenient 1 --headers ${HOOKS_HEADERS}
        --client ScriptedWorld --build 0 --commit none --threads ${CMAKE_SOURCE_DIR}/third-party/hook-list/threads.txt
    DEPENDS ScriptedWorld HookList ${CMAKE_SOURCE_DIR}/third-party/hook-list/threads.txt
    VERBATIM)

add_library(HooksHeadersProbe MODULE EXCLUDE_FROM_ALL hooks_headers_probe.cpp ${HOOKS_HEADERS}/wxl/hooks/Version.h)
target_include_directories(HooksHeadersProbe PRIVATE ${HOOKS_HEADERS} ${CMAKE_SOURCE_DIR}/game/ecs ${CMAKE_SOURCE_DIR}/game/extensions)
set_target_properties(HooksHeadersProbe PROPERTIES PREFIX "" OUTPUT_NAME hooks_headers_probe
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin/hooks-test LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin/hooks-test)
target_compile_options(HooksHeadersProbe PRIVATE -Wall -Wextra)
