# Checks the download of a storage (engine/casc/download) against a web server of its own on this computer, that can be slow, cut, lie and
# fail: "ninja CascDownloadTest", then "CascDownloadTest [<part of the name of a check>]". It prints each failed check and ends with 1
# when there is one.
# "CascDownloadTest --server <address> ..." asks a real one instead: see RealServer.cpp.
# "CascDownloadTest --serve <folder> ..." gives a storage to a client, slow or damaged if wanted: see ServedFolder.cpp.
add_executable(CascDownloadTest EXCLUDE_FROM_ALL
    CascDownloadTest.cpp
    RealServer.cpp
    ServedFolder.cpp
    TestServer.cpp
    ${CMAKE_SOURCE_DIR}/tools/casc-test/BuiltStorage.cpp
    # How many threads the engine starts: its library needs the rest of the engine.
    ${CMAKE_SOURCE_DIR}/engine/base/Processor.cpp
)

target_link_libraries(CascDownloadTest
    PRIVATE
        ToundraCore
        Casc
        Storm
        Os
        zlib
        ws2_32
)

# The headers of the engine have parameters they do not use.
target_compile_options(CascDownloadTest PRIVATE -Wall -Wextra -Wno-unused-parameter)
