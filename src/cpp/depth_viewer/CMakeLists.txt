# depth_viewer — Real-time viewer for depth emitter SHM stream
# Reads from POSIX SHM produced by emitter_depth, displays with SDL2

find_package(Threads REQUIRED)
find_package(PkgConfig REQUIRED)

pkg_check_modules(SDL2 REQUIRED sdl2)

add_executable(depth_viewer
    code/depth_viewer.cpp
)

target_include_directories(depth_viewer PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../depth_emitter/include
    ${SDL2_INCLUDE_DIRS}
)

target_compile_options(depth_viewer PRIVATE ${SDL2_CFLAGS_OTHER})

target_link_libraries(depth_viewer PRIVATE
    Threads::Threads
    ${SDL2_LIBRARIES}
    rt   # shm_open
)

# Architecture-specific optimizations
if(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|amd64")
    target_compile_options(depth_viewer PRIVATE -O3 -march=znver1 -mavx2 -mfma)
elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64")
    target_compile_options(depth_viewer PRIVATE -O3)
endif()
