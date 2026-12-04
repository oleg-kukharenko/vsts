# drm_manager — Dynamic Resource Manager
#
# Manages per-process cgroup v2 resources.
# Uses setcap cap_dac_override,cap_kill instead of running as root.

add_executable(drm_manager
    drm_manager.c
    drm_cgroup.c
    drm_ipc_server.c
)

target_include_directories(drm_manager PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(drm_manager
    pthread
)

# Set capabilities after build so drm_manager can access cgroups without sudo
add_custom_command(TARGET drm_manager POST_BUILD
    COMMAND sh -c "sudo -n setcap cap_dac_override,cap_kill+ep \"$1\" 2>/dev/null || echo \"note: no capabilities set; run: sudo setcap cap_dac_override,cap_kill+ep $1\"" sh $<TARGET_FILE:drm_manager>
    COMMENT "Setting capabilities on drm_manager (sudo -n, skipped if a password is needed)"
    VERBATIM
)

# drm_ctl — CLI tool for interacting with drm_manager
add_executable(drm_ctl
    drm_ctl.c
)

target_include_directories(drm_ctl PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
)
