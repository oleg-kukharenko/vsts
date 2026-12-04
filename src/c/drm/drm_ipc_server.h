/*
 * drm_ipc_server.h — Unix socket IPC server for DRM
 *
 * Single-threaded, epoll-based. All commands are fast (no blocking I/O),
 * so no worker threads needed.
 *
 * See DRM_SPECIFICATION.md §9 for protocol details.
 */
#ifndef DRM_IPC_SERVER_H
#define DRM_IPC_SERVER_H

#include "drm_types.h"
#include "drm_protocol.h"

/* Forward declaration */
typedef struct drm_ipc_server drm_ipc_server_t;

/*
 * Command handler callback.
 * Called for each valid command received.
 *
 * @param state     DRM manager state (read/write)
 * @param command   command code (drm_command_t)
 * @param payload   request payload (may be NULL if payload_size == 0)
 * @param payload_size  size of request payload
 * @param resp_payload  OUT: allocated response payload (caller frees)
 * @param resp_size     OUT: size of response payload
 * @return drm_status_t
 */
typedef uint8_t (*drm_cmd_handler_t)(drm_state_t *state,
                                     uint8_t command,
                                     const void *payload,
                                     uint32_t payload_size,
                                     void **resp_payload,
                                     uint32_t *resp_size);

/*
 * Create IPC server on given socket path.
 * @param socket_path  Unix socket path (default: DRM_DEFAULT_SOCKET)
 * @param state        DRM state to pass to handlers
 * @param handler      command handler callback
 * @return server handle, or NULL on error
 */
drm_ipc_server_t *drm_ipc_create(const char *socket_path,
                                  drm_state_t *state,
                                  drm_cmd_handler_t handler);

/*
 * Get the epoll fd for integration into external event loop.
 * Add this fd to your epoll set with EPOLLIN.
 */
int drm_ipc_get_fd(const drm_ipc_server_t *srv);

/*
 * Process pending IPC events (accept + handle).
 * Call this when epoll signals the IPC fd is readable.
 * Non-blocking: processes all available events and returns.
 */
void drm_ipc_process(drm_ipc_server_t *srv);

/*
 * Cleanup: close socket, unlink path, free resources.
 */
void drm_ipc_destroy(drm_ipc_server_t *srv);

#endif /* DRM_IPC_SERVER_H */
