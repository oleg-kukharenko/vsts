cmake_minimum_required(VERSION 3.16)
project(telemetry_poc C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# All binaries go to build/ directory
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})

# Disable strict warnings for project build
set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -D_GNU_SOURCE")
set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -pthread")
set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -O2")

option(MQTT_ONLY "Build only mqtt_export_service (minimal deps)" OFF)

# Find required libraries
find_package(PkgConfig REQUIRED)
if(NOT MQTT_ONLY)
# libav* is used by the C++ export tools only (src/cpp/CMakeLists.txt).
pkg_check_modules(ALSA REQUIRED alsa)
pkg_check_modules(SDL2 REQUIRED sdl2)
pkg_check_modules(SDL2TTF REQUIRED SDL2_ttf)
endif()

# Check for required libraries
find_library(LIBRT rt)
find_package(Threads REQUIRED)

# MQTT-only: build just mqtt_export_service and exit
if(MQTT_ONLY)
    add_subdirectory(src/c/mqtt_export)
    return()
endif()

# Include directories
include_directories(
    ${CMAKE_SOURCE_DIR}/src/c/include
    ${ALSA_INCLUDE_DIRS}
)

# Main daemon sources
set(SOURCES_MAIN
    src/c/core/main.c
    src/c/core/camera_capture.c 
    src/c/core/camera_state.c 
    src/c/core/data_synchronizer.c 
    src/c/core/storage_manager.c 
    src/c/core/raw_storage.c 
    src/c/core/superblock.c 
    src/c/core/system_log.c 
    src/c/core/logger.c 
    src/c/core/common_utils.c 
    src/c/core/errors.c 
    src/c/core/command_server.c 
    src/c/core/system_monitor.c 
    src/c/core/export_manager.c 
    src/c/core/power_recovery.c
    src/c/core/process_incoming_data.c
    src/c/core/network_utils.c
    src/c/core/time_management.c
    src/c/core/rtp_receiver.c
    src/c/core/telemetry_config.c
    src/c/core/can_reader.c
    src/c/core/can_signals.c
    src/c/core/event_recorder.c
)

# Sources for tests (without main.c)
set(SOURCES_CLIENT
    src/c/core/camera_capture.c
    src/c/core/camera_state.c
    src/c/core/data_synchronizer.c 
    src/c/core/storage_manager.c 
    src/c/core/raw_storage.c 
    src/c/core/superblock.c 
    src/c/core/system_log.c 
    src/c/core/logger.c 
    src/c/core/common_utils.c 
    src/c/core/errors.c 
    src/c/core/command_server.c 
    src/c/core/system_monitor.c 
    src/c/core/export_manager.c 
    src/c/core/power_recovery.c
    src/c/core/process_incoming_data.c
    src/c/core/network_utils.c
    src/c/core/time_management.c
    src/c/core/rtp_receiver.c
    src/c/core/telemetry_config.c
    src/c/core/can_reader.c
    src/c/core/can_signals.c
    src/c/core/event_recorder.c
)

# libyaml from the system (Ubuntu: libyaml-dev)
pkg_check_modules(LIBYAML REQUIRED yaml-0.1)
set(LIBYAML_A ${LIBYAML_LINK_LIBRARIES})
include_directories(${LIBYAML_INCLUDE_DIRS})

# Main executable
add_executable(telemetry_poc ${SOURCES_MAIN})
target_link_libraries(telemetry_poc
    ${ALSA_LIBRARIES}
    ${LIBYAML_A}
    pthread
    m
    ${CMAKE_THREAD_LIBS_INIT}
)
if(LIBRT)
    target_link_libraries(telemetry_poc ${LIBRT})
endif()


# Test viewer for video and telemetry. Write metrics.
add_executable(test_telemetry_daemon_client
    src/c/tests/test_telemetry_daemon_client.c
    ${SOURCES_CLIENT}            # full core library
)

target_include_directories(test_telemetry_daemon_client PRIVATE
    ${CMAKE_SOURCE_DIR}/src/c/include
    ${SDL2_INCLUDE_DIRS}
    ${SDL2TTF_INCLUDE_DIRS}
)

target_link_libraries(test_telemetry_daemon_client
    ${ALSA_LIBRARIES}
    ${LIBYAML_A}
    pthread
    m
    ${CMAKE_THREAD_LIBS_INIT}
    ${SDL2_LIBRARIES}
    ${SDL2TTF_LIBRARIES}
)

# TL selftest (standalone utility)
add_executable(tl_selftest
    src/c/tests/tl_selftest.c
)

target_include_directories(tl_selftest PRIVATE
    ${CMAKE_SOURCE_DIR}/src/c/include
)

target_link_libraries(tl_selftest
    pthread
    m
    ${CMAKE_THREAD_LIBS_INIT}
)

if(LIBRT)
    target_link_libraries(tl_selftest ${LIBRT})
endif()

if(LIBRT)
    target_link_libraries(test_telemetry_daemon_client ${LIBRT})
endif()




# CTest: offline timeline write/read check on a small file (no hardware).
# test_telemetry_daemon_client is an interactive SDL status monitor for a
# running daemon, not an automated test.
enable_testing()
add_test(NAME tl_selftest_offline
         COMMAND tl_selftest offline --file ${CMAKE_BINARY_DIR}/tl_selftest.bin
                 --region-bytes 1048576 --slot-ms 10 --streams 24 --cameras 20
                 --base-ms 0 --t0-ms 0 --t1-ms 5000 --stream-id 0
                 --gap-every-ms 1000 --gap-ms 200)

# MQTT export service (separate binary, needs libmosquitto-dev)
add_subdirectory(src/c/mqtt_export)

# DRM — Dynamic Resource Manager (cgroups v2, IPC server)
add_subdirectory(src/c/drm)

# C++ export tools, emulators, GUI
add_subdirectory(src/cpp)

# Go web server (builds with go toolchain, output to build/)
find_program(GO_EXECUTABLE go)
if(GO_EXECUTABLE)
    add_custom_target(web_server ALL
        COMMAND ${CMAKE_COMMAND} -E env CGO_ENABLED=0 ${GO_EXECUTABLE} build -ldflags=-s\ -w -o ${CMAKE_BINARY_DIR}/telemetry_web_server .
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}/src/web_server_go
        COMMENT "Building Go web server"
    )
else()
    message(WARNING "Go not found — skipping web_server target")
endif()

# Install
install(TARGETS telemetry_poc
        RUNTIME DESTINATION bin)