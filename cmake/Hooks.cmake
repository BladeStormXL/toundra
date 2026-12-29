# Hooks by name (the table "hooks" of game/extensions/ext_tables.h): which files keep a place for one in each of their functions, and
# what the compiler must not do there.
option(WOWDECOMP_HOOKS "Let the extensions hook the functions of the client by name" ON)

# These folders, whole: all of the client but the mathematics, the memory, the mixing of the sound, and what talks to the card.
set(WOWDECOMP_HOOKS_IN
    game
    engine/base
    engine/blizzard-core
    engine/console
    engine/event
    engine/formats
    engine/graphics/camera
    engine/graphics/fonts
    engine/graphics/images
    engine/graphics/screen
    engine/graphics/textures
    engine/models
    engine/platform
    engine/services
    engine/sound
    engine/storm
    engine/ui
)

# But these: what runs for each object, tile, group, particle or draw of each frame. A new kind of model, tile or building is hooked where it
# is read, and every reader is in. So is a file with both: there, what draws is marked HOOK_KEPT (engine/base/HookPoint.h).
set(WOWDECOMP_HOOKS_OUT
    # They carry the hooks and the calls of the extensions.
    game/ecs
    game/extensions
    # The memory: a hook that asks for some would call itself.
    engine/base/SIMD.cpp
    engine/blizzard-core/memory
    engine/storm/SMem.cpp
    # The mathematics.
    game/world/queries/CWorldMath.cpp
    # The models: their animation, their detail, their lights, their order, their draws.
    engine/models/DetailLevels.cpp
    engine/models/M2ElementSort.cpp
    engine/models/M2Light.cpp
    engine/models/M2LightRecords.cpp
    engine/models/M2ModelAnimate.cpp
    engine/models/M2ModelDraw.cpp
    engine/models/M2ParticleBatches.cpp
    engine/models/M2Scene.cpp
    engine/models/ModelDraws.cpp
    engine/models/ModelFileParticles.cpp
    engine/models/ModelFilePrograms.cpp
    engine/models/ModelFileRibbons.cpp
    engine/models/ModelGroups.cpp
    game/world/doodads/ModelScene.cpp
    # The buildings: what is seen through their doors, the lights and the draws of their groups.
    game/world/WorldRender_Debug.cpp
    game/world/buildings/BuildingDraw.cpp
    game/world/buildings/BuildingLights.cpp
    game/world/buildings/BuildingScene.cpp
    game/world/buildings/CPortalView.cpp
    game/world/buildings/ClipInfo.cpp
    game/world/buildings/MapObjRender.cpp
    # The ground and its grass: the choice of the tiles and squares in view, their fogs, their draws.
    game/world/map/MapRender.cpp
    game/world/terrain/CoarseGroundChoice.cpp
    game/world/terrain/CoarseGroundDraw.cpp
    game/world/terrain/FogHeights.cpp
    game/world/terrain/GrassDraw.cpp
    game/world/terrain/GroundDraw.cpp
    game/world/terrain/GroundFogs.cpp
    game/world/terrain/MapChunkRender.cpp
    game/world/terrain/MapRenderChunk.cpp
    game/world/terrain/SeenFogs.cpp
    game/world/terrain/ViewAmbient.cpp
    game/world/terrain/ViewFogs.cpp
    # The liquids: their waves and their draws.
    game/world/liquid/LiquidGeomFactories.cpp
    game/world/liquid/LiquidMaterials.cpp
    game/world/liquid/LiquidProcTextures.cpp
    game/world/liquid/LiquidWaveManager.cpp
    game/world/liquid/WaterDraw.cpp
    # The sky, the light of a view, the shadows, the effects on the whole picture. The light of the day and of the maps is read elsewhere.
    game/world/lighting/DayNightRender.cpp
    game/world/lighting/SkyDraw.cpp
    game/world/lighting/SunRayDraw.cpp
    game/world/lighting/ViewFrame.cpp
    game/world/post-effects
    game/world/shadows
    # The chains and beams of spells: their points, moved for each frame, and their draws.
    game/spells/Lightning.cpp
    # What is seen, asked of each thing of the world.
    game/world/visibility
)

#   -fpatchable-function-entry=18,16   sixteen free bytes before each function and an instruction of two bytes that does nothing at its
#                                      entry: a hook is a jump written there, and no code of the function moves.
#   -finline-hint-functions            only what is written inline is copied into its callers.
#   -fno-optimize-sibling-calls        a function that ends by calling itself is not made a loop: each of its calls passes its entry.
#   -force-attribute=noipa             the callers know nothing of a function but its declaration, as if it were in another program: no
#                                      argument, result or call is dropped because of what its body does. clang has no word for it in the
#                                      sources; LLVM describes it in its language reference.
set(WOWDECOMP_HOOKS_OPTIONS -fpatchable-function-entry=18,16 -finline-hint-functions -fno-optimize-sibling-calls -mllvm -force-attribute=noipa)

# The list of the functions is made from the finished program and its debug information. Of the .pdb, the players' program has the name alone.
if (WOWDECOMP_HOOKS)
    add_compile_options($<$<CONFIG:Release>:-g> $<$<CONFIG:Release>:-gcodeview>)
    add_link_options($<$<CONFIG:Release>:-Wl,--pdb=>)
endif ()

foreach (path ${WOWDECOMP_HOOKS_IN} ${WOWDECOMP_HOOKS_OUT})
    if (NOT EXISTS ${CMAKE_SOURCE_DIR}/${path})
        message(FATAL_ERROR "cmake/Hooks.cmake names ${path}, which is not there")
    endif ()
endforeach ()

# Whether `path`, from the root of the sources, is one of these or in one of them.
function (wowdecomp_is_under path out)
    set(${out} OFF PARENT_SCOPE)

    foreach (folder ${ARGN})
        string(FIND "${path}/" "${folder}/" at)

        if (at EQUAL 0)
            set(${out} ON PARENT_SCOPE)
        endif ()
    endforeach ()
endfunction ()

# Gives their places to the files of the libraries made in a folder and in those under it. After all of them are made.
function (wowdecomp_give_places folder)
    get_property(targets DIRECTORY ${folder} PROPERTY BUILDSYSTEM_TARGETS)

    foreach (target ${targets})
        get_target_property(type ${target} TYPE)

        if (NOT type MATCHES "STATIC_LIBRARY|OBJECT_LIBRARY")
            continue ()
        endif ()

        get_target_property(sources ${target} SOURCES)
        get_target_property(made_in ${target} SOURCE_DIR)

        foreach (source ${sources})
            get_filename_component(source "${source}" ABSOLUTE BASE_DIR ${made_in})
            file(RELATIVE_PATH path ${CMAKE_SOURCE_DIR} ${source})
            wowdecomp_is_under(${path} is_in ${WOWDECOMP_HOOKS_IN})
            wowdecomp_is_under(${path} is_out ${WOWDECOMP_HOOKS_OUT})

            if (path MATCHES "\\.cpp$" AND is_in AND NOT is_out)
                set_property(SOURCE ${source} TARGET_DIRECTORY ${target} PROPERTY COMPILE_OPTIONS ${WOWDECOMP_HOOKS_OPTIONS})
                set_property(SOURCE ${source} TARGET_DIRECTORY ${target} APPEND PROPERTY COMPILE_DEFINITIONS WOWDECOMP_HOOKABLE=1)
            endif ()
        endforeach ()
    endforeach ()

    get_property(folders DIRECTORY ${folder} PROPERTY SUBDIRECTORIES)

    foreach (one ${folders})
        wowdecomp_give_places(${one})
    endforeach ()
endfunction ()

# The list of a program, made, checked and put into it each time it is linked: the build stops when a function of these files has no place,
# and, with POINTS, when a promised point is gone or has another signature. With LENIENT it is only said. The linker asks for a version of
# Windows that is none, so that Windows starts no program without its list; HookList writes the true one together with the list.
function (wowdecomp_hooks_list program)
    if (NOT WOWDECOMP_HOOKS)
        return ()
    endif ()

    set(options)

    foreach (path ${WOWDECOMP_HOOKS_IN})
        list(APPEND options --marked ${path})
    endforeach ()

    foreach (path ${WOWDECOMP_HOOKS_OUT})
        list(APPEND options --not ${path})
    endforeach ()

    if ("${ARGN}" STREQUAL "LENIENT")
        list(APPEND options --lenient 1)
    elseif ("${ARGN}" STREQUAL "POINTS")
        list(APPEND options --points ${CMAKE_SOURCE_DIR}/tools/hook-list/points.txt)
    endif ()

    target_link_options(${program} PRIVATE $<$<CONFIG:Release>:-Wl,-Xlink=-pdbaltpath:$<TARGET_FILE_BASE_NAME:${program}>.pdb>
        -Wl,--major-subsystem-version=99,--minor-subsystem-version=0)
    add_dependencies(${program} HookList)
    # Another list or other promised points: the program is linked again, and its list made and checked.
    set_property(TARGET ${program} APPEND PROPERTY LINK_DEPENDS $<TARGET_FILE:HookList> ${CMAKE_SOURCE_DIR}/tools/hook-list/points.txt)
    add_custom_command(TARGET ${program} POST_BUILD
        COMMAND $<TARGET_FILE:HookList> $<TARGET_FILE:${program}> --source ${CMAKE_SOURCE_DIR} ${options} --put 1
            --text $<TARGET_FILE_DIR:${program}>/$<TARGET_FILE_BASE_NAME:${program}>.hooks.txt
        VERBATIM)
endfunction ()
