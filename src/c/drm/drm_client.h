/*
 * drm_client.h — Header-only DRM client library
 *
 * Provides simple functions for other processes to communicate with drm_manager:
 *   - Register/unregister
 *   - Send heartbeats
 *   - Query state and processes
 *   - Set priority (debug)
 *
 * Usage:
 *   #define DRM_CLIENT_IMPLEMENTATION   // in exactly one .c file
 *   #include "drm_client.h"
 *
 * Or just include without IMPLEMENTATION to get function declarations.
 *
 * See DRM_SPECIFICATION.md §9 for protocol details.
 */
#ifndef DRM_CLIENT_H
#define DRM_CLIENT_H

#include <stdint.h>
#include <sys/types.h>
#include "drm_protocol.h"

/* ── API ─────────────────────────────────────────────────────────── */

/*
 * Register this process with DRM manager.
 * @param sock_path  Socket path (NULL = DRM_DEFAULT_SOCKET)
 * @param pid        Process PID
 * @param name       Process name (max DRM_NAME_MAX-1 chars)
 * @param priority   Initial priority (proc_priority_t)
 * @param flags      DRM_PROC_FLAG_*
 * @return 0 on success, -1 on error
 */
static inline int drm_client_register(const char *sock_path, pid_t pid,
                                      const char *name, uint8_t priority,
                                      uint8_t flags);

/*
 * Unregister a process.
 * @return 0 on success, -1 on error
 */
static inline int drm_client_unregister(const char *sock_path,
                                        const char *name);

/*
 * Send heartbeat with current metrics.
 * @return 0 on success, -1 on error
 */
static inline int drm_client_heartbeat(const char *sock_path, pid_t pid,
                                       float cpu_pct, uint64_t rss_bytes);

/*
 * Set priority for a process (debug/manual).
 * @return 0 on success, -1 on error
 */
static inline int drm_client_set_priority(const char *sock_path,
                                          const char *name, uint8_t priority);

/*
 * Query DRM state (uptime, counts, context).
 * @param out  Filled on success
 * @return 0 on success, -1 on error
 */
static inline int drm_client_get_state(const char *sock_path,
                                       drm_state_info_t *out);

/*
 * Query info for a specific process by name.
 * @param name  Process name to look up
 * @param out   Filled with process info on success
 * @return 0 on success, -1 on error or not found
 */
static inline int drm_client_get_process_info(const char *sock_path,
                                               const char *name,
                                               drm_process_info_t *out);

/* ── Implementation ──────────────────────────────────────────────── */

#if defined(DRM_CLIENT_IMPLEMENTATION) || defined(DRM_CLIENT_INLINE)

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>

/* Sequence counter (not critical, just for debugging) */
static uint32_t drm_client_seq = 0;

static uint64_t drm_client_now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000 + (uint64_t)ts.tv_nsec / 1000000;
}

/*
 * Internal: connect, send request, receive response.
 * Returns response status (drm_status_t) or -1 on I/O error.
 * If resp_buf is not NULL, copies response payload there.
 */
static int drm_client_rpc(const char *sock_path,
                          uint8_t command,
                          const void *payload, uint32_t payload_size,
                          void *resp_buf, uint32_t resp_buf_size,
                          uint32_t *actual_resp_size)
{
    if (!sock_path) sock_path = DRM_DEFAULT_SOCKET;

    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return -1;

    /* Set timeout */
    struct timeval tv = { .tv_sec = DRM_IPC_TIMEOUT_MS / 1000,
                          .tv_usec = (DRM_IPC_TIMEOUT_MS % 1000) * 1000 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    /* Connect */
    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", sock_path);

    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        close(fd);
        return -1;
    }

    /* Build and send request */
    drm_request_header_t hdr = {
        .magic        = DRM_MAGIC,
        .version      = DRM_VERSION,
        .command      = command,
        .flags        = 0,
        .payload_size = payload_size,
        .seq          = drm_client_seq++,
    };

    if (send(fd, &hdr, sizeof(hdr), MSG_NOSIGNAL) != sizeof(hdr)) {
        close(fd);
        return -1;
    }
    if (payload_size > 0 && payload) {
        if (send(fd, payload, payload_size, MSG_NOSIGNAL) != (ssize_t)payload_size) {
            close(fd);
            return -1;
        }
    }

    /* Receive response header */
    drm_response_header_t resp_hdr;
    ssize_t n = recv(fd, &resp_hdr, sizeof(resp_hdr), MSG_WAITALL);
    if (n != sizeof(resp_hdr)) {
        close(fd);
        return -1;
    }

    if (resp_hdr.magic != DRM_MAGIC) {
        close(fd);
        return -1;
    }

    /* Receive response payload */
    if (resp_hdr.payload_size > 0) {
        if (resp_buf && resp_buf_size >= resp_hdr.payload_size) {
            n = recv(fd, resp_buf, resp_hdr.payload_size, MSG_WAITALL);
            if (n != (ssize_t)resp_hdr.payload_size) {
                close(fd);
                return -1;
            }
        } else {
            /* Drain payload we can't store */
            char tmp[256];
            uint32_t remaining = resp_hdr.payload_size;
            while (remaining > 0) {
                uint32_t chunk = remaining < sizeof(tmp) ? remaining : sizeof(tmp);
                n = recv(fd, tmp, chunk, 0);
                if (n <= 0) break;
                remaining -= (uint32_t)n;
            }
        }
    }

    if (actual_resp_size)
        *actual_resp_size = resp_hdr.payload_size;

    close(fd);
    return (int)resp_hdr.status;
}

/* ── Public functions ────────────────────────────────────────────── */

static inline int drm_client_register(const char *sock_path, pid_t pid,
                                      const char *name, uint8_t priority,
                                      uint8_t flags)
{
    drm_register_t req;
    memset(&req, 0, sizeof(req));
    req.pid = (int32_t)pid;
    snprintf(req.name, DRM_NAME_MAX, "%s", name);
    req.initial_priority = priority;
    req.flags = flags;

    drm_register_resp_t resp;
    int status = drm_client_rpc(sock_path, DRM_CMD_REGISTER,
                                &req, sizeof(req),
                                &resp, sizeof(resp), NULL);
    return (status == DRM_STATUS_OK) ? 0 : -1;
}

static inline int drm_client_unregister(const char *sock_path,
                                        const char *name)
{
    drm_unregister_t req;
    memset(&req, 0, sizeof(req));
    snprintf(req.name, DRM_NAME_MAX, "%s", name);

    int status = drm_client_rpc(sock_path, DRM_CMD_UNREGISTER,
                                &req, sizeof(req), NULL, 0, NULL);
    return (status == DRM_STATUS_OK) ? 0 : -1;
}

static inline int drm_client_heartbeat(const char *sock_path, pid_t pid,
                                       float cpu_pct, uint64_t rss_bytes)
{
    drm_heartbeat_t hb;
    memset(&hb, 0, sizeof(hb));
    hb.pid = (int32_t)pid;
    hb.timestamp_ms = drm_client_now_ms();
    hb.cpu_usage_pct = cpu_pct;
    hb.rss_bytes = rss_bytes;

    int status = drm_client_rpc(sock_path, DRM_CMD_HEARTBEAT,
                                &hb, sizeof(hb), NULL, 0, NULL);
    return (status == DRM_STATUS_OK) ? 0 : -1;
}

static inline int drm_client_set_priority(const char *sock_path,
                                          const char *name, uint8_t priority)
{
    drm_set_priority_t req;
    memset(&req, 0, sizeof(req));
    snprintf(req.name, DRM_NAME_MAX, "%s", name);
    req.priority = priority;

    int status = drm_client_rpc(sock_path, DRM_CMD_SET_PRIORITY,
                                &req, sizeof(req), NULL, 0, NULL);
    return (status == DRM_STATUS_OK) ? 0 : -1;
}

static inline int drm_client_get_state(const char *sock_path,
                                       drm_state_info_t *out)
{
    if (!out) return -1;
    int status = drm_client_rpc(sock_path, DRM_CMD_GET_STATE,
                                NULL, 0, out, sizeof(*out), NULL);
    return (status == DRM_STATUS_OK) ? 0 : -1;
}

static inline int drm_client_get_process_info(const char *sock_path,
                                               const char *name,
                                               drm_process_info_t *out)
{
    if (!out || !name) return -1;

    char buf[sizeof(drm_processes_resp_t) +
             DRM_MAX_PROCESSES * sizeof(drm_process_info_t)];
    uint32_t actual = 0;
    int status = drm_client_rpc(sock_path, DRM_CMD_GET_PROCESSES,
                                NULL, 0, buf, sizeof(buf), &actual);
    if (status != DRM_STATUS_OK) return -1;

    drm_processes_resp_t *resp = (drm_processes_resp_t *)buf;
    drm_process_info_t *procs =
        (drm_process_info_t *)(buf + sizeof(drm_processes_resp_t));
    uint16_t count = resp->count;
    if (count > DRM_MAX_PROCESSES) count = DRM_MAX_PROCESSES;

    for (uint16_t i = 0; i < count; i++) {
        if (strncmp(procs[i].name, name, DRM_NAME_MAX) == 0) {
            *out = procs[i];
            return 0;
        }
    }
    return -1;
}

#endif /* DRM_CLIENT_IMPLEMENTATION || DRM_CLIENT_INLINE */
#endif /* DRM_CLIENT_H */
