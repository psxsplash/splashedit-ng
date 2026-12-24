# Dependencies vendored as git submodules: `git submodule update --init --recursive`.

set(SUPPORT_DIR ${CMAKE_CURRENT_SOURCE_DIR}/support)
foreach(f ${SUPPORT_DIR}/src/support/file.h ${SUPPORT_DIR}/third_party/fmt/include/fmt/format.h
          ${SUPPORT_DIR}/third_party/iec-60908b/edcecc.c ${CMAKE_CURRENT_SOURCE_DIR}/zlib/zlib.h)
    if(NOT EXISTS ${f})
        message(FATAL_ERROR "${f} is missing: run `git submodule update --init --recursive`")
    endif()
endforeach()

# zlib, for support's File IO.
set(ZLIB_DIR ${CMAKE_CURRENT_SOURCE_DIR}/zlib)
add_library(zlib STATIC
    ${ZLIB_DIR}/adler32.c ${ZLIB_DIR}/compress.c ${ZLIB_DIR}/crc32.c ${ZLIB_DIR}/deflate.c
    ${ZLIB_DIR}/gzclose.c ${ZLIB_DIR}/gzlib.c ${ZLIB_DIR}/gzread.c ${ZLIB_DIR}/gzwrite.c
    ${ZLIB_DIR}/infback.c ${ZLIB_DIR}/inffast.c ${ZLIB_DIR}/inflate.c ${ZLIB_DIR}/inftrees.c
    ${ZLIB_DIR}/trees.c ${ZLIB_DIR}/uncompr.c ${ZLIB_DIR}/zutil.c)
target_include_directories(zlib SYSTEM PUBLIC ${ZLIB_DIR})
if(MSVC)
    target_compile_definitions(zlib PRIVATE _CRT_SECURE_NO_DEPRECATE _CRT_NONSTDC_NO_DEPRECATE)
    target_compile_options(zlib PRIVATE /w)
else()
    target_compile_definitions(zlib PRIVATE HAVE_UNISTD_H)
    target_compile_options(zlib PRIVATE -w)
endif()

# fmt, at the version support pins.
add_library(fmt STATIC ${SUPPORT_DIR}/third_party/fmt/src/format.cc)
target_include_directories(fmt SYSTEM PUBLIC ${SUPPORT_DIR}/third_party/fmt/include)
# MSVC: without /utf-8 fmt refuses to build unless Unicode output is off, and
# nothing here prints through fmt.
if(MSVC)
    target_compile_definitions(fmt PUBLIC FMT_UNICODE=0)
endif()

# pcsx-redux/support: the pieces splashedit-ng uses. File IO (support/file.h),
# the SPU-ADPCM encoder (supportpsx/adpcm.h), the CD sector EDC/ECC
# (supportpsx/iec-60908b.h) and the XM song converter (supportpsx/xm-convert.h).
add_library(support STATIC
    ${SUPPORT_DIR}/src/support/file.cc
    ${SUPPORT_DIR}/src/supportpsx/adpcm.cc
    ${SUPPORT_DIR}/src/supportpsx/iec-60908b.cc
    ${SUPPORT_DIR}/src/supportpsx/spu-sample-layout.cc
    ${SUPPORT_DIR}/src/supportpsx/xm-convert.cc
    ${SUPPORT_DIR}/third_party/iec-60908b/correct.c
    ${SUPPORT_DIR}/third_party/iec-60908b/edcecc.c
    ${SUPPORT_DIR}/third_party/iec-60908b/tables.c)
target_include_directories(support SYSTEM PUBLIC ${SUPPORT_DIR}/src ${SUPPORT_DIR}/third_party)
target_link_libraries(support PUBLIC fmt zlib)
if(MSVC)
    target_compile_definitions(support PUBLIC NOMINMAX WIN32_LEAN_AND_MEAN)
    target_compile_options(support PRIVATE /w)
else()
    target_compile_options(support PRIVATE -w)
endif()
