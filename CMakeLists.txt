cmake_minimum_required(VERSION 3.10)
project(deepstreamJetsonApp LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

set(DEEPSTREAM_ROOT "/opt/nvidia/deepstream/deepstream")


find_package(PkgConfig REQUIRED)
pkg_check_modules(GSTREAMER REQUIRED gstreamer-1.0)
pkg_check_modules(GSTREAMER_VIDEO REQUIRED gstreamer-video-1.0)

file(GLOB SOURCES
        "src/*.cpp"
        "include/*.h"
)

add_executable(deepstreamApp ${SOURCES})

target_include_directories(deepstreamApp PRIVATE
        include
        ${GSTREAMER_INCLUDE_DIRS}
        ${GSTREAMER_VIDEO_INCLUDE_DIRS}
        ${DEEPSTREAM_ROOT}/sources/includes
)

target_link_directories(deepstreamApp PRIVATE
        ${GSTREAMER_LIBRARY_DIRS}
        ${DEEPSTREAM_ROOT}/lib
)

target_link_libraries(deepstreamApp
        ${GSTREAMER_LIBRARIES}
        ${GSTREAMER_VIDEO_LIBRARIES}
        nvdsgst_meta
        nvds_meta
)

target_compile_options(deepstreamApp PRIVATE ${GSTREAMER_CFLAGS_OTHER})
