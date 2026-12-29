# zlib 1.4 and its reader of PKWARE data, unchanged from the release (zlib/README.md).
add_library(zlib STATIC
    zlib/adler32.c
    zlib/compress.c
    zlib/crc32.c
    zlib/deflate.c
    zlib/inffast.c
    zlib/inflate.c
    zlib/inftrees.c
    zlib/trees.c
    zlib/uncompr.c
    zlib/zutil.c
)

target_include_directories(zlib
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/zlib
)

add_library(blast STATIC
    zlib/contrib/blast/blast.c
)

target_include_directories(blast
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/zlib/contrib/blast
)

# libdeflate 1.27, its decompression of zlib streams only, unchanged from the release (libdeflate/README.md).
add_library(libdeflate STATIC
    libdeflate/lib/adler32.c
    libdeflate/lib/deflate_decompress.c
    libdeflate/lib/utils.c
    libdeflate/lib/x86/cpu_features.c
    libdeflate/lib/zlib_decompress.c
)

target_compile_options(libdeflate PRIVATE -w)

target_include_directories(libdeflate
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/libdeflate
)

# bzip2 1.0.8, unchanged from the release (bzip2/README.md).
add_library(bzip2 STATIC
    bzip2/blocksort.c
    bzip2/bzlib.c
    bzip2/compress.c
    bzip2/crctable.c
    bzip2/decompress.c
    bzip2/huffman.c
    bzip2/randtable.c
)

target_include_directories(bzip2
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/bzip2
)

add_library(lzma STATIC
    lzma/LzmaDecode.c
)

target_include_directories(lzma
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/lzma
)

# FreeType 2.15.0, one of its files changed (freetype/README.md). Its modules and its options are chosen in freetype/client.
add_library(freetype STATIC
    freetype/src/base/ftbase.c
    freetype/src/base/ftbitmap.c
    freetype/src/base/ftdebug.c
    freetype/src/base/ftinit.c
    freetype/src/base/ftsystem.c
    freetype/src/cff/cff.c
    freetype/src/psaux/psaux.c
    freetype/src/psnames/psnames.c
    freetype/src/raster/raster.c
    freetype/src/sfnt/sfnt.c
    freetype/src/smooth/smooth.c
    freetype/src/truetype/truetype.c
)

target_compile_definitions(freetype
    PUBLIC
        "FT_CONFIG_MODULES_H=<ftmodule.h>"
        "FT_CONFIG_OPTIONS_H=<ftoption.h>"
    PRIVATE
        FT2_BUILD_LIBRARY
)

target_compile_options(freetype PRIVATE -w)

target_include_directories(freetype
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/freetype/client
        ${CMAKE_CURRENT_SOURCE_DIR}/freetype/include
)

# libexpat 2.11.0, unchanged from the release (expat/README.md).
add_library(expat STATIC
    expat/lib/random_rand_s.c
    expat/lib/xcs.c
    expat/lib/xmlparse.c
    expat/lib/xmlrole.c
    expat/lib/xmltok.c
)

target_compile_definitions(expat
    PUBLIC
        XML_STATIC
)

# Its authors ask every build for the first: some of its casts break the rules the optimizer counts on.
target_compile_options(expat PRIVATE -fno-strict-aliasing -w)

target_include_directories(expat
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/expat/lib
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/expat
)

# PCRE2 10.50, for text in UTF-8, unchanged from the release (pcre2/README.md). engine/base/Regex.h is what the client calls.
add_library(pcre2 STATIC
    pcre2/src/pcre2_auto_possess.c
    pcre2/src/pcre2_chartables.c
    pcre2/src/pcre2_chkdint.c
    pcre2/src/pcre2_compile.c
    pcre2/src/pcre2_compile_cgroup.c
    pcre2/src/pcre2_compile_class.c
    pcre2/src/pcre2_context.c
    pcre2/src/pcre2_error.c
    pcre2/src/pcre2_extuni.c
    pcre2/src/pcre2_find_bracket.c
    pcre2/src/pcre2_match.c
    pcre2/src/pcre2_match_data.c
    pcre2/src/pcre2_newline.c
    pcre2/src/pcre2_ord2utf.c
    pcre2/src/pcre2_script_run.c
    pcre2/src/pcre2_string_utils.c
    pcre2/src/pcre2_study.c
    pcre2/src/pcre2_tables.c
    pcre2/src/pcre2_ucd.c
    pcre2/src/pcre2_valid_utf.c
    pcre2/src/pcre2_xclass.c
)

target_compile_definitions(pcre2
    PUBLIC
        PCRE2_CODE_UNIT_WIDTH=8
        PCRE2_STATIC
    PRIVATE
        HAVE_CONFIG_H
)

target_compile_options(pcre2 PRIVATE -w)

target_include_directories(pcre2
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/pcre2/src
)

# libjpeg-turbo 3.2.2, the half that writes pictures, in C only, unchanged from the release (libjpeg-turbo/README.md).
add_library(jpeg STATIC
    libjpeg-turbo/src/jcapimin.c
    libjpeg-turbo/src/jchuff.c
    libjpeg-turbo/src/jcinit.c
    libjpeg-turbo/src/jclhuff.c
    libjpeg-turbo/src/jcmarker.c
    libjpeg-turbo/src/jcmaster.c
    libjpeg-turbo/src/jcomapi.c
    libjpeg-turbo/src/jcparam.c
    libjpeg-turbo/src/jcphuff.c
    libjpeg-turbo/src/jdatadst.c
    libjpeg-turbo/src/jerror.c
    libjpeg-turbo/src/jfdctflt.c
    libjpeg-turbo/src/jmemmgr.c
    libjpeg-turbo/src/jmemnobs.c
    libjpeg-turbo/src/jpeg_nbits.c
    libjpeg-turbo/src/wrapper/jcapistd-12.c
    libjpeg-turbo/src/wrapper/jcapistd-16.c
    libjpeg-turbo/src/wrapper/jcapistd-8.c
    libjpeg-turbo/src/wrapper/jccoefct-12.c
    libjpeg-turbo/src/wrapper/jccoefct-8.c
    libjpeg-turbo/src/wrapper/jccolor-12.c
    libjpeg-turbo/src/wrapper/jccolor-16.c
    libjpeg-turbo/src/wrapper/jccolor-8.c
    libjpeg-turbo/src/wrapper/jcdctmgr-12.c
    libjpeg-turbo/src/wrapper/jcdctmgr-8.c
    libjpeg-turbo/src/wrapper/jcdiffct-12.c
    libjpeg-turbo/src/wrapper/jcdiffct-16.c
    libjpeg-turbo/src/wrapper/jcdiffct-8.c
    libjpeg-turbo/src/wrapper/jclossls-12.c
    libjpeg-turbo/src/wrapper/jclossls-16.c
    libjpeg-turbo/src/wrapper/jclossls-8.c
    libjpeg-turbo/src/wrapper/jcmainct-12.c
    libjpeg-turbo/src/wrapper/jcmainct-16.c
    libjpeg-turbo/src/wrapper/jcmainct-8.c
    libjpeg-turbo/src/wrapper/jcprepct-12.c
    libjpeg-turbo/src/wrapper/jcprepct-16.c
    libjpeg-turbo/src/wrapper/jcprepct-8.c
    libjpeg-turbo/src/wrapper/jcsample-12.c
    libjpeg-turbo/src/wrapper/jcsample-16.c
    libjpeg-turbo/src/wrapper/jcsample-8.c
    libjpeg-turbo/src/wrapper/jfdctfst-12.c
    libjpeg-turbo/src/wrapper/jfdctfst-8.c
    libjpeg-turbo/src/wrapper/jfdctint-12.c
    libjpeg-turbo/src/wrapper/jfdctint-8.c
    libjpeg-turbo/src/wrapper/jutils-12.c
    libjpeg-turbo/src/wrapper/jutils-16.c
    libjpeg-turbo/src/wrapper/jutils-8.c
)

target_compile_options(jpeg PRIVATE -w)

target_include_directories(jpeg
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/libjpeg-turbo/client
        ${CMAKE_CURRENT_SOURCE_DIR}/libjpeg-turbo/src
)

# Xvid 1.3.7, the C code only (no assembly): the x64 movie decoder.
file(GLOB_RECURSE XVIDCORE_SOURCES CONFIGURE_DEPENDS "xvidcore/src/*.c")

add_library(xvidcore STATIC ${XVIDCORE_SOURCES})

target_include_directories(xvidcore
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/xvidcore/src
)

target_compile_definitions(xvidcore
    PRIVATE
        ARCH_IS_GENERIC
        ARCH_IS_64BIT
        ARCH_IS_LITTLE_ENDIAN
)

add_library(DivxDecoder INTERFACE)

target_include_directories(DivxDecoder
    INTERFACE
        ${CMAKE_CURRENT_SOURCE_DIR}/divx-decoder
)

target_link_libraries(DivxDecoder
    INTERFACE
        XvidDecoder
)

add_library(vulkan-headers INTERFACE)

target_include_directories(vulkan-headers
    INTERFACE
        ${CMAKE_CURRENT_SOURCE_DIR}/vulkan-headers/include
)

target_compile_definitions(vulkan-headers
    INTERFACE
        VK_USE_PLATFORM_WIN32_KHR
)

add_library(volk STATIC
    volk/volk.c
)

target_include_directories(volk
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/volk
)

target_link_libraries(volk
    PUBLIC
        vulkan-headers
)

# Header only: VulkanMemoryAllocator, SPIRV-Headers and unordered_dense.
add_library(vulkan-memory-allocator INTERFACE)

target_include_directories(vulkan-memory-allocator
    INTERFACE
        ${CMAKE_CURRENT_SOURCE_DIR}/vulkan-memory-allocator/include
)

target_compile_definitions(vulkan-memory-allocator
    INTERFACE
        VMA_STATIC_VULKAN_FUNCTIONS=0
        VMA_DYNAMIC_VULKAN_FUNCTIONS=1
)

target_link_libraries(vulkan-memory-allocator
    INTERFACE
        volk
)

add_library(spirv-headers INTERFACE)

target_include_directories(spirv-headers
    INTERFACE
        ${CMAKE_CURRENT_SOURCE_DIR}/spirv-headers/include
)

add_library(unordered_dense INTERFACE)

target_include_directories(unordered_dense
    INTERFACE
        ${CMAKE_CURRENT_SOURCE_DIR}/unordered-dense/include
)

# flecs 4.2.0 (MIT, flecs/LICENSE), the entity component system behind game/ecs. A small build: the core, the systems
# and the query plans (without them a query takes every term as required), without its checks, without REST and HTTP.
# Only the Ecs library links it and sees its header.
add_library(flecs STATIC
    flecs/flecs.c
)

target_compile_definitions(flecs
    PUBLIC
        FLECS_CUSTOM_BUILD
        FLECS_SYSTEM
        FLECS_QUERY_PLANS
        FLECS_OS_API_IMPL
        FLECS_NDEBUG
        FLECS_NO_REST
        FLECS_NO_HTTP
    PRIVATE
        NDEBUG
)

# Debug-feature builds keep the assertions of flecs, and its log to carry their text: a wrong use of it stops there and
# game/ecs reports it as an assertion of the client, with the message, the file and the line.
if (WOWDECOMP_DEBUG_FEATURES)
    target_compile_definitions(flecs PUBLIC FLECS_KEEP_ASSERT FLECS_LOG)
endif ()

target_compile_options(flecs PRIVATE -w)

target_include_directories(flecs
    SYSTEM PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/flecs
)

# flecs.c prints a backtrace with dbghelp when it aborts.
target_link_libraries(flecs
    PUBLIC
        dbghelp
)

# Sound devices and decoders. Its warnings are its own.
add_library(miniaudio STATIC
    miniaudio/miniaudio_build.c
)

target_include_directories(miniaudio
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/miniaudio
)

target_compile_options(miniaudio PRIVATE -w)

target_link_libraries(miniaudio
    INTERFACE
        ole32
        winmm
)

# dxil-spirv, the translator of Direct3D 12 programs behind engine/graphics/device/modern-programs.
set(DXIL_SPIRV_THIN_LTO_IN_RELEASE ${WOWDECOMP_THIN_LTO})
add_subdirectory(dxil-spirv)
