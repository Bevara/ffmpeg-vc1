cmake_minimum_required(VERSION 3.7)
project(Filters)

include(filters.cmake)

add_definitions(-fpic)

SET(FF_SRC_WMV
        ${CMAKE_CURRENT_SOURCE_DIR}/dec_vc1.c
        ${CMAKE_CURRENT_SOURCE_DIR}/wmv_stubs.c
)

SET(FF_LIB_WMV
        ${CMAKE_CURRENT_SOURCE_DIR}/lib/libavcodec.a
        ${CMAKE_CURRENT_SOURCE_DIR}/lib/libavutil.a
)

SET(FF_INCLUDE_WMV
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

# these define functions of the C library: the compiler must not turn them into calls to themselves
set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/wmv_stubs.c PROPERTIES COMPILE_FLAGS "-fno-builtin")

add_filter(ffmpeg-vc1
        "${FF_SRC_WMV}"
        "${FF_LIB_WMV}"
        []
        GPAC_HAS_FFMPEG
        "${FF_INCLUDE_WMV}"
        ""
        "1")
