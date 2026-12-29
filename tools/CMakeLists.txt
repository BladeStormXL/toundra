# The tests. The client is built without this folder too.
if (WIN32)
    foreach (test
        audio-test
        casc-download-test
        casc-test
        coarse-ground-test
        detail-levels-test
        ecs-host-test
        ext-host-test
        ext-tables-test
        field-observer-test
        format-check
        formats-test
        graphics-quality-test
        ground-fogs-test
        gx-vulkan-test
        hardware-test
        hidden-run
        hook-traps-test
        modern-programs-test
        shader-translator-test
        texture-levels-test
    )
        add_subdirectory(${test})
    endforeach ()

    if (TOUNDRA_RENDER_BENCH)
        add_subdirectory(render-bench)
    endif ()
    if (TOUNDRA_SCRIPTED_WORLD)
        add_subdirectory(scripted-world)
        add_subdirectory(hooks-test)
    endif ()
endif ()
