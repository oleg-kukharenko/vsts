# emitter_depth — Synthetic D457 depth camera emitter
# Static library (core) + standalone binary (main + SDL viewer)

find_package(Threads REQUIRED)
find_package(PkgConfig REQUIRED)

# -------- depth_emitter_lib (static, no SDL dependency) --------

set(DEPTH_LIB_SOURCES
    code/shm_output.cpp
    code/ground_truth.cpp
    code/scene.cpp
    code/passenger.cpp
    code/passenger_manager.cpp
    code/trajectory.cpp
    code/depth_renderer.cpp
    code/noise_model.cpp
    code/tcp_server.cpp
    code/bus_motion.cpp
    code/depth_emitter_engine.cpp
)

add_library(depth_emitter_lib STATIC ${DEPTH_LIB_SOURCES})

target_include_directories(depth_emitter_lib PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(depth_emitter_lib PUBLIC
    Threads::Threads
    rt   # shm_open
)

# Architecture-specific optimizations
if(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|amd64")
    target_compile_options(depth_emitter_lib PRIVATE -O3 -march=znver1 -mavx2 -mfma)
elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64")
    target_compile_options(depth_emitter_lib PRIVATE -O3)
endif()

# -------- emitter_depth (standalone binary with SDL viewer) --------

pkg_check_modules(SDL2 REQUIRED sdl2)

add_executable(emitter_depth
    code/emitter_depth.cpp
    code/sdl_viewer.cpp
)

target_include_directories(emitter_depth PRIVATE
    ${SDL2_INCLUDE_DIRS}
)

target_compile_options(emitter_depth PRIVATE ${SDL2_CFLAGS_OTHER})

target_link_libraries(emitter_depth PRIVATE
    depth_emitter_lib
    ${SDL2_LIBRARIES}
)
