/*
 * drm_ipc_server.c — Unix socket IPC server for DRM
 *
 * Single-threaded, epoll-based. Accepts connections, reads request header +
 * payload, dispatches to handler, sends response. One request per connection
 * (short-lived connections, like command_server.c pattern).
 */

#include "drm_ipc_server.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/epoll.h>

/* ── Logging ─────────────────────────────────────────────────────── */

#define DRM_LOG_PREFIX "[drm_ipc] "

#define drm_log(fmt, ...) \
    fprintf(stderr, DRM_LOG_PREFIX fmt "\n", ##__VA_ARGS__)

#define drm_err(fmt, ...) \
    fprintf(stderr, DRM_LOG_PREFIX "ERROR: " fmt ": %s\n", ##__VA_ARGS__, strerror(errno))

/* ── Constants ───────────────────────────────────────────────────── */

#define MAX_EPOLL_EVENTS 16
#define MAX_CLIENTS      32
#define MAX_PAYLOAD_SIZE (64 * 1024)   /* 64 KB max payload */
#define LISTEN_BACKLOG   8

/* ── Server struct ───────────────────────────────────────────────── */

struct drm_ipc_server {
    int               listen_fd;
    int               epoll_fd;
    char              socket_path[256];
    drm_state_t      *state;
    drm_cmd_handler_t handler;
};

/* ── Helpers ─────────────────────────────────────────────────────── */

static int set_nonblocking(int fd)
{
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0) return -1;
    return fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

/* Read exactly `len` bytes with timeout awareness (non-blocking socket). */
static ssize_t recv_exact(int fd, void *buf, size_t len)
{
    uint8_t *p = (uint8_t *)buf;
    size_t remaining = len;

    while (remaining > 0) {
        ssize_t n = recv(fd, p, remaining, 0);
        if (n > 0) {
            p += n;
            remaining -= (size_t)n;
        } else if (n == 0) {
            return -1;  /* connection closed */
        } else {
            if (errno == EAGAIN || errno == EWOULDBLOCK)
                continue;  /* retry (short-lived, will complete quickly) */
            return -1;
        }
    }
    return (ssize_t)len;
}

/* Send all bytes, handling partial writes. */
static int send_all(int fd, const void *buf, size_t len)
{
    const uint8_t *p = (const uint8_t *)buf;
    size_t remaining = len;

    while (remaining > 0) {
        ssize_t n = send(fd, p, remaining, MSG_NOSIGNAL);
        if (n > 0) {
            p += n;
            remaining -= (size_t)n;
        } else if (n == 0) {
            return -1;
        } else {
            if (errno == EAGAIN || errno == EWOULDBLOCK)
                continue;
            return -1;
        }
    }
    return 0;
}

/* ── Connection handling ─────────────────────────────────────────── */

static void handle_client(drm_ipc_server_t *srv, int client_fd)
{
    /* 1. Read request header */
    drm_request_header_t req_hdr;
    if (recv_exact(client_fd, &req_hdr, sizeof(req_hdr)) < 0) {
        drm_log("failed to read request header");
        goto done;
    }

    /* 2. Validate header */
    if (req_hdr.magic != DRM_MAGIC) {
        drm_log("bad magic: 0x%08X (expected 0x%08X)",
                req_hdr.magic, DRM_MAGIC);
        goto done;
    }
    if (req_hdr.version != DRM_VERSION) {
        drm_log("version mismatch: %u (expected %u)",
                req_hdr.version, DRM_VERSION);
        goto done;
    }
    if (req_hdr.payload_size > MAX_PAYLOAD_SIZE) {
        drm_log("payload too large: %u bytes", req_hdr.payload_size);
        goto done;
    }

    /* 3. Read payload (if any) */
    void *payload = NULL;
    if (req_hdr.payload_size > 0) {
        payload = malloc(req_hdr.payload_size);
        if (!payload) {
            drm_log("OOM allocating %u bytes", req_hdr.payload_size);
            goto done;
        }
        if (recv_exact(client_fd, payload, req_hdr.payload_size) < 0) {
            drm_log("failed to read payload (%u bytes)", req_hdr.payload_size);
            free(payload);
            goto done;
        }
    }

    /* 4. Dispatch to handler */
    /* Handler may set resp_payload (caller frees) */
    void *resp_payload = NULL;
    uint32_t resp_size = 0;
    /* Caller owns payload — handler must NOT free it */
    uint8_t status = srv->handler(srv->state, req_hdr.command,
                                  payload, req_hdr.payload_size,
                                  &resp_payload, &resp_size);
    free(payload);

    /* 5. Build and send response */
    drm_response_header_t resp_hdr = {
        .magic        = DRM_MAGIC,
        .version      = DRM_VERSION,
        .status       = status,
        .flags        = 0,
        .payload_size = resp_size,
        .seq          = req_hdr.seq,
    };

    if (send_all(client_fd, &resp_hdr, sizeof(resp_hdr)) < 0) {
        drm_log("failed to send response header");
        free(resp_payload);
        goto done;
    }

    if (resp_size > 0 && resp_payload) {
        if (send_all(client_fd, resp_payload, resp_size) < 0)
            drm_log("failed to send response payload");
    }
    free(resp_payload);

done:
    close(client_fd);
}

/* ── Public API ──────────────────────────────────────────────────── */

drm_ipc_server_t *drm_ipc_create(const char *socket_path,
                                  drm_state_t *state,
                                  drm_cmd_handler_t handler)
{
    if (!socket_path) socket_path = DRM_DEFAULT_SOCKET;

    drm_ipc_server_t *srv = calloc(1, sizeof(*srv));
    if (!srv) return NULL;

    srv->state = state;
    srv->handler = handler;
    srv->listen_fd = -1;
    srv->epoll_fd = -1;
    snprintf(srv->socket_path, sizeof(srv->socket_path), "%s", socket_path);

    /* Remove stale socket file */
    unlink(socket_path);

    /* Create Unix domain socket */
    srv->listen_fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (srv->listen_fd < 0) {
        drm_err("socket");
        goto fail;
    }

    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", socket_path);

    if (bind(srv->listen_fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        drm_err("bind %s", socket_path);
        goto fail;
    }

    if (listen(srv->listen_fd, LISTEN_BACKLOG) < 0) {
        drm_err("listen");
        goto fail;
    }

    if (set_nonblocking(srv->listen_fd) < 0) {
        drm_err("fcntl O_NONBLOCK");
        goto fail;
    }

    /* Create epoll instance */
    srv->epoll_fd = epoll_create1(EPOLL_CLOEXEC);
    if (srv->epoll_fd < 0) {
        drm_err("epoll_create1");
        goto fail;
    }

    struct epoll_event ev = { .events = EPOLLIN, .data.fd = srv->listen_fd };
    if (epoll_ctl(srv->epoll_fd, EPOLL_CTL_ADD, srv->listen_fd, &ev) < 0) {
        drm_err("epoll_ctl add listen_fd");
        goto fail;
    }

    drm_log("listening on %s", socket_path);
    return srv;

fail:
    drm_ipc_destroy(srv);
    return NULL;
}

int drm_ipc_get_fd(const drm_ipc_server_t *srv)
{
    return srv ? srv->epoll_fd : -1;
}

void drm_ipc_process(drm_ipc_server_t *srv)
{
    if (!srv) return;

    struct epoll_event events[MAX_EPOLL_EVENTS];
    int nfds = epoll_wait(srv->epoll_fd, events, MAX_EPOLL_EVENTS, 0);

    for (int i = 0; i < nfds; i++) {
        if (events[i].data.fd == srv->listen_fd) {
            /* Accept all pending connections */
            for (;;) {
                int client_fd = accept(srv->listen_fd, NULL, NULL);
                if (client_fd < 0) {
                    if (errno == EAGAIN || errno == EWOULDBLOCK)
                        break;
                    drm_err("accept");
                    break;
                }

                /* Set a receive timeout to avoid blocking on bad clients */
                struct timeval tv = { .tv_sec = 1, .tv_usec = 0 };
                setsockopt(client_fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
                setsockopt(client_fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

                /* Handle synchronously (commands are fast) */
                handle_client(srv, client_fd);
            }
        }
    }
}

void drm_ipc_destroy(drm_ipc_server_t *srv)
{
    if (!srv) return;

    if (srv->listen_fd >= 0) {
        close(srv->listen_fd);
        unlink(srv->socket_path);
    }
    if (srv->epoll_fd >= 0)
        close(srv->epoll_fd);

    free(srv);
    drm_log("server destroyed");
}
