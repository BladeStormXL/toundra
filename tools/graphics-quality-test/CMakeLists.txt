# Checks the table of engine/console/GraphicsQuality, and what becomes of its settings in the file they are kept in: a first start, values changed by
# hand, an old client that writes the same file. "ninja GraphicsQualityTest", then "GraphicsQualityTest <empty folder>", where it writes its files. It
# prints each failed check and ends with 1 when there is one.
add_executable(GraphicsQualityTest EXCLUDE_FROM_ALL
    GraphicsQualityTest.cpp
    $<TARGET_OBJECTS:WowClientMain>
)

target_include_directories(GraphicsQualityTest PRIVATE ${CMAKE_SOURCE_DIR})
# The console and the files stand on the whole client, which does not link apart.
target_link_libraries(GraphicsQualityTest PRIVATE $<TARGET_PROPERTY:WowClientMain,INTERFACE_LINK_LIBRARIES>)
target_compile_features(GraphicsQualityTest PRIVATE cxx_std_20)
target_compile_options(GraphicsQualityTest PRIVATE -Wall -Wextra -Wno-unused-parameter)
