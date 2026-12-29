# ExtTablesTest: drives the tables of game/extensions/ext_tables.h without the game, with the script engine, the Lua
# and the network client of the client itself. tables_probe.dll is the extension host DLL it loads; the same DLL,
# renamed WarcraftXL64.dll next to the client, checks the tables in the real client (see glue-check.sh). Neither is
# ever shipped.
#
#   cmake --build <dir> --target ExtTablesTest && <dir>/bin/ext-tables-test/ExtTablesTest.exe
#
# ExtTablesTest.exe --rows <Data folder of the game> reads the 3.3.5 tables of the game instead, and compares the table
# "rows" with their files. ExtTablesTest.exe --motions <folder> runs every script of the two tables of motions of
# missiles in <folder>\DBFilesClient.
#
# ExtTablesTest.exe --tables <Data folder of the game> prints a line for each table of the client, with sums over all its
# rows: two builds that print the same hold the same values, find the same rows and keep each value in the same place.
set(EXT_TABLES_TEST_OUTPUT ${CMAKE_BINARY_DIR}/bin/ext-tables-test)

add_executable(ExtTablesTest EXCLUDE_FROM_ALL
    ExtTablesTest.cpp
    AddonsCases.cpp
    AmountsCases.cpp
    CharactersCases.cpp
    ConnectionCases.cpp
    MotionCases.cpp
    DrawingCases.cpp
    EmoteCases.cpp
    ListsCases.cpp
    LoginCases.cpp
    LooksCases.cpp
    ProgressCases.cpp
    RowsCases.cpp
    RunsCases.cpp
    ShaderCases.cpp
    TablesCases.cpp
    VariablesCases.cpp
    WidgetsCases.cpp
    SpellsCases.cpp
    StagesCases.cpp
    StorageCases.cpp
    XmlCases.cpp
    # The files the cases of the emotes read are made in code.
    ${CMAKE_SOURCE_DIR}/tools/formats-test/Built.cpp
    # The storage, too.
    ${CMAKE_SOURCE_DIR}/tools/casc-test/BuiltStorage.cpp
    $<TARGET_OBJECTS:WowClientMain>
    # The icon of the client, which its windows load.
    ${CMAKE_SOURCE_DIR}/resources/warcraftxl.rc
)

target_include_directories(ExtTablesTest PRIVATE ${CMAKE_SOURCE_DIR})
# The whole client is linked in, its start left unused: the network client and the script engine do not link apart.
target_link_libraries(ExtTablesTest PRIVATE $<TARGET_PROPERTY:WowClientMain,INTERFACE_LINK_LIBRARIES> zlib)

add_library(ExtTablesProbe MODULE EXCLUDE_FROM_ALL tables_probe.c)
# The probe sees the public headers alone, as an extension host out of this tree does, and is plain C99.
target_include_directories(ExtTablesProbe PRIVATE ${CMAKE_SOURCE_DIR}/game/ecs ${CMAKE_SOURCE_DIR}/game/extensions)
set_target_properties(ExtTablesProbe PROPERTIES PREFIX "" OUTPUT_NAME tables_probe C_STANDARD 99 C_EXTENSIONS OFF)
target_compile_options(ExtTablesProbe PRIVATE -Wall -Wextra -pedantic)

# The small extension host of ExtHostTest that gives a character its choices, over the table of the client.
add_library(ExtTablesLooks MODULE EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tools/ext-host-test/host_looks.c)
target_include_directories(ExtTablesLooks PRIVATE ${CMAKE_SOURCE_DIR}/game/ecs ${CMAKE_SOURCE_DIR}/game/extensions)
set_target_properties(ExtTablesLooks PROPERTIES PREFIX "" OUTPUT_NAME host_looks C_STANDARD 99 C_EXTENSIONS OFF)
target_compile_options(ExtTablesLooks PRIVATE -Wall -Wextra -pedantic)

# The small extension host of ExtHostTest that reads a row, over the table of the client.
add_library(ExtTablesRows MODULE EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tools/ext-host-test/host_rows.c)
target_include_directories(ExtTablesRows PRIVATE ${CMAKE_SOURCE_DIR}/game/ecs ${CMAKE_SOURCE_DIR}/game/extensions)
set_target_properties(ExtTablesRows PROPERTIES PREFIX "" OUTPUT_NAME host_rows C_STANDARD 99 C_EXTENSIONS OFF)
target_compile_options(ExtTablesRows PRIVATE -Wall -Wextra -pedantic)

# The small extension host of ExtHostTest that gives the scripts the table "drawing", over the table of the client.
add_library(ExtTablesDrawing MODULE EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tools/ext-host-test/host_drawing.c)
target_include_directories(ExtTablesDrawing PRIVATE ${CMAKE_SOURCE_DIR}/game/ecs ${CMAKE_SOURCE_DIR}/game/extensions)
set_target_properties(ExtTablesDrawing PROPERTIES PREFIX "" OUTPUT_NAME host_drawing C_STANDARD 99 C_EXTENSIONS OFF)
target_compile_options(ExtTablesDrawing PRIVATE -Wall -Wextra -pedantic)

set_target_properties(ExtTablesTest ExtTablesProbe ExtTablesLooks ExtTablesRows ExtTablesDrawing PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY ${EXT_TABLES_TEST_OUTPUT}
    LIBRARY_OUTPUT_DIRECTORY ${EXT_TABLES_TEST_OUTPUT}
)

add_dependencies(ExtTablesTest ExtTablesProbe ExtTablesLooks ExtTablesRows ExtTablesDrawing)

# The client imports its video decoder: the test needs it beside itself to start.
add_custom_command(TARGET ExtTablesTest POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:XvidDecoder> ${EXT_TABLES_TEST_OUTPUT}
)
add_dependencies(ExtTablesTest XvidDecoder)
target_link_options(ExtTablesTest PRIVATE -municode)

# The same probe as C++ and as C11: the headers must hold in each.
add_library(ExtTablesProbeCxx MODULE EXCLUDE_FROM_ALL tables_probe_cxx.cpp)
add_library(ExtTablesProbeC11 MODULE EXCLUDE_FROM_ALL tables_probe.c)
target_include_directories(ExtTablesProbeCxx PRIVATE ${CMAKE_SOURCE_DIR}/game/ecs ${CMAKE_SOURCE_DIR}/game/extensions)
target_include_directories(ExtTablesProbeC11 PRIVATE ${CMAKE_SOURCE_DIR}/game/ecs ${CMAKE_SOURCE_DIR}/game/extensions)
set_target_properties(ExtTablesProbeC11 PROPERTIES C_STANDARD 11 C_EXTENSIONS OFF)
target_compile_options(ExtTablesProbeCxx PRIVATE -Wall -Wextra -pedantic)
target_compile_options(ExtTablesProbeC11 PRIVATE -Wall -Wextra -pedantic)
set_target_properties(ExtTablesProbeCxx ExtTablesProbeC11 PROPERTIES
    PREFIX ""
    LIBRARY_OUTPUT_DIRECTORY ${EXT_TABLES_TEST_OUTPUT}/other
)
add_dependencies(ExtTablesTest ExtTablesProbeCxx ExtTablesProbeC11)

# What an extension can hook by name (cmake/Hooks.cmake).
wowdecomp_hooks_list(ExtTablesTest)
