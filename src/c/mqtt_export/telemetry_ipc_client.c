/* telemetry_ipc_client.c — Minimal IPC client for telemetry daemon */

#include "telemetry_ipc_client.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>

static uint64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    return (uint64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* Rate-limited logging: suppress repeated IPC errors, log at most once per 10s */
#define IPC_LOG_THROTTLE_MS 10000

static uint64_t ipc_last_err_ms = 0;
static int      ipc_suppressed  = 0;

static int ipc_should_log(void) {
    uint64_t now = now_ms();
    if (now - ipc_last_err_ms >= IPC_LOG_THROTTLE_MS) {
        if (ipc_suppressed > 0) {
            fprintf(stderr, "[IPC] (%d errors suppressed)\n", ipc_suppressed);
        }
        ipc_suppressed = 0;
        ipc_last_err_ms = now;
        return 1;
    }
    ipc_suppressed++;
    return 0;
}

static uint32_t djb2_hash(const void *data, size_t len) {
    uint32_t hash = 5381;
    const uint8_t *p = (const uint8_t *)data;
    for (size_t i = 0; i < len; i++)
        hash = ((hash << 5) + hash) + p[i];
    return hash;
}

int ipc_connect(const char *socket_path) {
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return -1;

    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    strncpy(addr.sun_path, socket_path, sizeof(addr.sun_path) - 1);

    /* Set connect timeout via SO_SNDTIMEO */
    struct timeval tv = { .tv_sec = 2, .tv_usec = 0 };
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        if (ipc_should_log())
            fprintf(stderr, "[IPC] connect(%s) failed: %s\n", socket_path, strerror(errno));
        close(fd);
        return -1;
    }
    return fd;
}

void ipc_close(int fd) {
    if (fd >= 0) close(fd);
}

/* Read exactly n bytes from fd. Returns 0 on success, -1 on error/timeout. */
static int read_exact(int fd, void *buf, size_t n) {
    size_t done = 0;
    while (done < n) {
        ssize_t r = recv(fd, (uint8_t *)buf + done, n - done, 0);
        if (r <= 0) return -1;
        done += r;
    }
    return 0;
}

/* Write exactly n bytes. */
static int write_exact(int fd, const void *buf, size_t n) {
    size_t done = 0;
    while (done < n) {
        ssize_t w = send(fd, (const uint8_t *)buf + done, n - done, 0);
        if (w <= 0) return -1;
        done += w;
    }
    return 0;
}

int ipc_send_command(int fd, uint16_t cmd_id,
                     const void *payload, uint32_t payload_size,
                     void *resp_buf, uint32_t resp_buf_size,
                     uint32_t *actual_resp_size)
{
    /* Build command header */
    ipc_command_header_t hdr;
    memset(&hdr, 0, sizeof(hdr));
    hdr.magic     = IPC_MAGIC;
    hdr.version   = IPC_VERSION;
    hdr.command   = cmd_id;
    hdr.data_size = payload_size;
    hdr.timestamp = now_ms();
    /* Checksum: hash the full struct with checksum=0, matching daemon's
     * validate_command_header() which does calculate_checksum(&hdr, sizeof(hdr)). */
    hdr.checksum  = djb2_hash(&hdr, sizeof(hdr));

    /* Send header + payload in a single write so daemon's recv() sees
     * the complete message atomically (daemon expects header + data_size
     * bytes in one recv call). */
    if (payload && payload_size > 0) {
        uint32_t total = sizeof(hdr) + payload_size;
        uint8_t *buf = malloc(total);
        if (!buf) return -1;
        memcpy(buf, &hdr, sizeof(hdr));
        memcpy(buf + sizeof(hdr), payload, payload_size);
        int rc = write_exact(fd, buf, total);
        free(buf);
        if (rc < 0) return -1;
    } else {
        if (write_exact(fd, &hdr, sizeof(hdr)) < 0) return -1;
    }

    /* Receive response header */
    ipc_response_header_t resp_hdr;
    if (read_exact(fd, &resp_hdr, sizeof(resp_hdr)) < 0) {
        if (ipc_should_log())
            fprintf(stderr, "[IPC] read response header failed for cmd 0x%04X\n", cmd_id);
        return -1;
    }

    if (resp_hdr.header.magic != IPC_MAGIC) {
        if (ipc_should_log())
            fprintf(stderr, "[IPC] bad magic 0x%08X (expected 0x%08X) for cmd 0x%04X\n",
                    resp_hdr.header.magic, IPC_MAGIC, cmd_id);
        return -1;
    }
    if (resp_hdr.result_code != 0) {
        if (ipc_should_log())
            fprintf(stderr, "[IPC] cmd 0x%04X returned error: %u\n", cmd_id, resp_hdr.result_code);
        return -1;
    }

    uint32_t resp_size = resp_hdr.response_size;
    if (actual_resp_size) *actual_resp_size = resp_size;

    if (resp_size == 0) return 0;

    /* Read response payload */
    if (resp_size > resp_buf_size) {
        /* Read what fits, discard rest */
        if (read_exact(fd, resp_buf, resp_buf_size) < 0) return -1;
        uint32_t remaining = resp_size - resp_buf_size;
        uint8_t tmp[256];
        while (remaining > 0) {
            uint32_t chunk = remaining < sizeof(tmp) ? remaining : sizeof(tmp);
            if (read_exact(fd, tmp, chunk) < 0) return -1;
            remaining -= chunk;
        }
    } else {
        if (read_exact(fd, resp_buf, resp_size) < 0) return -1;
    }

    return 0;
}

/* --- Convenience wrappers --- */

static int ipc_simple_query(const char *sock, uint16_t cmd,
                            void *out, uint32_t out_size) {
    int fd = ipc_connect(sock);
    if (fd < 0) return -1;

    uint32_t actual = 0;
    int rc = ipc_send_command(fd, cmd, NULL, 0, out, out_size, &actual);
    ipc_close(fd);
    return rc;
}

int ipc_get_status(const char *sock, ipc_system_status_t *out) {
    return ipc_simple_query(sock, CMD_GET_STATUS, out, sizeof(*out));
}

int ipc_get_health(const char *sock, ipc_health_report_t *out) {
    return ipc_simple_query(sock, CMD_GET_HEALTH, out, sizeof(*out));
}

int ipc_get_storage(const char *sock, ipc_storage_info_t *out) {
    return ipc_simple_query(sock, CMD_GET_STORAGE_INFO, out, sizeof(*out));
}

int ipc_get_counters(const char *sock, ipc_data_counters_t *out) {
    return ipc_simple_query(sock, CMD_GET_DATA_COUNTERS, out, sizeof(*out));
}

int ipc_get_live_telemetry(const char *sock, ipc_live_telemetry_t *out) {
    return ipc_simple_query(sock, CMD_GET_LIVE_TELEMETRY, out, sizeof(*out));
}
