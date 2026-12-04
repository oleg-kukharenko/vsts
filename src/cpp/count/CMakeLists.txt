# passenger_counter — depth stream passenger counting module
# Static library (core algorithms) + standalone binary (SDL viewer + MQTT)

find_package(Threads REQUIRED)
find_package(PkgConfig REQUIRED)

# Project root
set(PROJECT_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../../..)

# -------- count_lib (static, no SDL/MQTT dependency) --------

set(COUNT_LIB_SOURCES
    code/depth_client.cpp
    code/foreground.cpp
    code/blob_detector.cpp
    code/centroid_tracker.cpp
    code/line_counter.cpp
    code/gt_validator.cpp
)

add_library(count_lib STATIC ${COUNT_LIB_SOURCES})

target_include_directories(count_lib PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../depth_emitter/include
)

target_link_libraries(count_lib PUBLIC Threads::Threads)

# Architecture-specific optimizations
if(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|amd64")
    target_compile_options(count_lib PRIVATE -O3 -march=znver1 -mavx2 -mfma)
elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64")
    target_compile_options(count_lib PRIVATE -O3)
endif()

# -------- MQTT support (optional) --------

find_library(MOSQUITTO_LIB mosquitto)
if(MOSQUITTO_LIB)
    message(STATUS "Mosquitto found: ${MOSQUITTO_LIB} — MQTT enabled for passenger_counter")
    set(HAVE_MQTT TRUE)
else()
    message(STATUS "Mosquitto not found — passenger_counter will build without MQTT")
    set(HAVE_MQTT FALSE)
endif()

# -------- passenger_counter (standalone binary with SDL viewer) --------

pkg_check_modules(SDL2 REQUIRED sdl2)

set(COUNTER_SOURCES
    code/passenger_counter.cpp
    code/count_viewer.cpp
)
if(HAVE_MQTT)
    list(APPEND COUNTER_SOURCES code/count_mqtt.cpp)
endif()

add_executable(passenger_counter ${COUNTER_SOURCES})

target_include_directories(passenger_counter PRIVATE
    ${SDL2_INCLUDE_DIRS}
    ${PROJECT_ROOT}/src/c/drm       # drm_client.h, drm_types.h, drm_protocol.h
)

target_compile_options(passenger_counter PRIVATE ${SDL2_CFLAGS_OTHER})
target_link_libraries(passenger_counter PRIVATE count_lib ${SDL2_LIBRARIES})

if(HAVE_MQTT)
    target_compile_definitions(passenger_counter PRIVATE HAVE_MQTT=1)
    target_link_libraries(passenger_counter PRIVATE ${MOSQUITTO_LIB})
endif()
