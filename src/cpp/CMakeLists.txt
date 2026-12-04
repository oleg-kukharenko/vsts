# C++ export tools, emulators, GUI
# Built as subdirectory of the root CMakeLists.txt

set(CMAKE_AUTOMOC ON)

find_package(Threads REQUIRED)
find_package(PkgConfig REQUIRED)

# Project root (works both standalone and as subdirectory)
set(PROJECT_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../..)

# -------- TurboJPEG (libjpeg-turbo) --------
find_path(TURBOJPEG_INCLUDE_DIR turbojpeg.h)
find_library(TURBOJPEG_LIBRARY turbojpeg)

if (TURBOJPEG_INCLUDE_DIR AND TURBOJPEG_LIBRARY)
    message(STATUS "TurboJPEG found: ${TURBOJPEG_LIBRARY}")
    add_compile_definitions(HAVE_TURBOJPEG=1)
else()
    message(FATAL_ERROR "TurboJPEG not found. Install: sudo apt-get install -y libturbojpeg0-dev")
endif()

pkg_check_modules(TURBOJPEG REQUIRED libturbojpeg)

# -------- FFmpeg libav* (for direct H.265/H.264 decoding) --------
pkg_check_modules(FFMPEG REQUIRED
    libavcodec
    libavformat
    libavutil
    libswscale
)
message(STATUS "FFmpeg found: ${FFMPEG_LIBRARIES}")

# libyaml from the system (Ubuntu: libyaml-dev)
pkg_check_modules(LIBYAML REQUIRED yaml-0.1)
set(LIBYAML_A ${LIBYAML_LINK_LIBRARIES})

# ---------------- video_export_lib ----------------
add_library(video_export_lib STATIC
    core/video_export_lib.cpp
    core/telemetry_client.cpp
    core/tl_export_tlmjpeg.cpp
    core/tl_ffmpeg_decoder.cpp
    ${PROJECT_ROOT}/src/c/core/telemetry_config.c
)

target_include_directories(video_export_lib PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${PROJECT_ROOT}/src/c/include
    ${LIBYAML_INCLUDE_DIRS}
    ${TURBOJPEG_INCLUDE_DIRS}
    ${FFMPEG_INCLUDE_DIRS}
)

target_include_directories(video_export_lib PRIVATE ${TURBOJPEG_INCLUDE_DIR})
target_link_libraries(video_export_lib PRIVATE ${TURBOJPEG_LIBRARY})
target_compile_options(video_export_lib PRIVATE ${TURBOJPEG_CFLAGS_OTHER} ${FFMPEG_CFLAGS_OTHER})
target_link_libraries(video_export_lib PRIVATE
    Threads::Threads
    ${TURBOJPEG_LIBRARIES}
    ${FFMPEG_LIBRARIES}
    ${LIBYAML_A}
)

# Export hot path: optional x86-64-v3 code generation (AVX2, FMA, BMI2).
# Off by default so the binary runs on any x86-64 CPU; turn it on for
# Haswell (2013) and newer Intel or Zen and newer AMD CPUs.
option(VSTS_NATIVE_OPT "Build the export library for x86-64-v3 (AVX2/FMA)" OFF)
if(VSTS_NATIVE_OPT AND CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|amd64")
    target_compile_options(video_export_lib PRIVATE -O3 -march=x86-64-v3)
else()
    target_compile_options(video_export_lib PRIVATE -O3)
endif()

# ---------------- video_export (CLI) ----------------
add_executable(video_export
    core/video_export.cpp
)
target_link_libraries(video_export PRIVATE video_export_lib)

# ---------------- emitter_telemetry ----------------
add_executable(emitter_telemetry
    core/emitter_telemetry.cpp
)
target_link_libraries(emitter_telemetry PRIVATE Threads::Threads)

# -------- emitter_depth (D457 depth camera emulator) --------
# Must be before Qt6 section so depth_emitter_lib target is available for emitter_video_gui
add_subdirectory(depth_emitter)

# ---------------- Qt6 GUI targets ----------------
find_package(Qt6 QUIET COMPONENTS Widgets)

if (Qt6_FOUND)
    message(STATUS "Qt6 found: building video_export_gui and emitter_video_gui")

    add_executable(video_export_gui
        core/video_export_gui.cpp
    )
    target_link_libraries(video_export_gui PRIVATE Qt6::Widgets video_export_lib)

    pkg_check_modules(GST REQUIRED
        gstreamer-1.0
        gstreamer-rtsp-server-1.0
        gstreamer-pbutils-1.0
        glib-2.0
        gobject-2.0
    )

    add_executable(emitter_video_gui
        core/emitter_video_gui.cpp
        ${PROJECT_ROOT}/src/c/core/telemetry_config.c
    )
    target_include_directories(emitter_video_gui PRIVATE
        ${GST_INCLUDE_DIRS}
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${PROJECT_ROOT}/src/c/include
        ${LIBYAML_INCLUDE_DIRS}
        ${CMAKE_CURRENT_SOURCE_DIR}/depth_emitter/include
    )
    target_compile_options(emitter_video_gui PRIVATE ${GST_CFLAGS_OTHER})
    target_link_libraries(emitter_video_gui PRIVATE Qt6::Widgets ${GST_LIBRARIES} Threads::Threads ${LIBYAML_A} depth_emitter_lib)

else()
    message(STATUS "Qt6 not found: GUI targets will not be built")
endif()

# -------- depth_viewer (SHM stream viewer) --------
add_subdirectory(depth_viewer)

# -------- passenger_counter (depth stream counting module) --------
add_subdirectory(count)
