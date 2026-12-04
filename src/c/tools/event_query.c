/*
 * event_query — CLI tool to query event recorder data from daemon via IPC.
 * Used by Go web server (via SSH) to proxy event API to stand.
 *
 * Usage:
 *   event_query list                    → {"count": N}
 *   event_query read <index>            → full event JSON
 *   event_query read <index> --base64   → header+samples as base64
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>

#include "telemetry_ipc_client.h"

/* Event recorder constants (must match common.h) */
#define EVENT_SAMPLE_RATE_HZ  10
#define EVENT_PRE_SECONDS     30
#define EVENT_POST_SECONDS    20
#define EVENT_PRE_SAMPLES     (EVENT_SAMPLE_RATE_HZ * EVENT_PRE_SECONDS)
#define EVENT_POST_SAMPLES    (EVENT_SAMPLE_RATE_HZ * EVENT_POST_SECONDS)
#define EVENT_TOTAL_SAMPLES   (EVENT_PRE_SAMPLES + EVENT_POST_SAMPLES)

/* Event block header (must match common.h) */
typedef struct __attribute__((packed)) {
    uint32_t magic;
    uint8_t  trigger_type;
    uint8_t  severity;
    uint16_t pre_samples;
    uint16_t post_samples;
    uint16_t sample_rate_hz;
    uint32_t trigger_timestamp_ms;
    uint32_t trigger_wall_sec;
} event_block_header_t;

_Static_assert(sizeof(event_block_header_t) == 20, "event header must be 20 bytes");

/* Event sample (must match common.h) */
typedef struct __attribute__((packed)) {
    uint32_t timestamp_ms;
    float    speed_mph;
    float    accel_x;
    float    accel_y;
    float    accel_z;
    float    gyro_x;
    float    gyro_y;
    float    gyro_z;
} event_sample_t;

#define DAEMON_SOCK "/tmp/telemetry_daemon.sock"

#define CMD_GET_EVENT_LIST   0x0801
#define CMD_READ_EVENT_BLOCK 0x0802

static const char *trigger_names[] = {"BRAKE", "COLLISION", "ACCEL", "ROLLOVER", "MANUAL"};

static const char *trigger_name(uint8_t t) {
    if (t < sizeof(trigger_names)/sizeof(trigger_names[0]))
        return trigger_names[t];
    return "UNKNOWN";
}

static int cmd_list(void) {
    int fd = ipc_connect(DAEMON_SOCK);
    if (fd < 0) {
        fprintf(stderr, "{\"error\":\"cannot connect to daemon\"}\n");
        return 1;
    }

    uint8_t resp[64];
    uint32_t resp_size = 0;
    int rc = ipc_send_command(fd, CMD_GET_EVENT_LIST, NULL, 0,
                              resp, sizeof(resp), &resp_size);
    ipc_close(fd);

    if (rc != 0) {
        fprintf(stderr, "{\"error\":\"IPC command failed\"}\n");
        return 1;
    }

    int count = 0;
    if (resp_size >= 4) {
        memcpy(&count, resp, 4);
    }

    printf("{\"count\":%d}\n", count);
    return 0;
}

static int cmd_briefs(void) {
    /* First get count */
    int fd = ipc_connect(DAEMON_SOCK);
    if (fd < 0) {
        fprintf(stderr, "{\"error\":\"cannot connect to daemon\"}\n");
        return 1;
    }

    uint8_t resp[64];
    uint32_t resp_size = 0;
    int rc = ipc_send_command(fd, CMD_GET_EVENT_LIST, NULL, 0,
                              resp, sizeof(resp), &resp_size);
    ipc_close(fd);

    if (rc != 0) {
        fprintf(stderr, "{\"error\":\"IPC command failed\"}\n");
        return 1;
    }

    int count = 0;
    if (resp_size >= 4) memcpy(&count, resp, 4);

    printf("[");
    int first = 1;
    for (int i = 0; i < count; i++) {
        fd = ipc_connect(DAEMON_SOCK);
        if (fd < 0) continue;

        uint32_t idx = (uint32_t)i;
        /* Read full block to get header — only need first sizeof(header) bytes */
        uint32_t buf_max = sizeof(event_block_header_t) +
                           EVENT_TOTAL_SAMPLES * sizeof(event_sample_t);
        uint8_t *buf = malloc(buf_max);
        if (!buf) { ipc_close(fd); continue; }

        uint32_t buf_size = 0;
        rc = ipc_send_command(fd, CMD_READ_EVENT_BLOCK, &idx, sizeof(idx),
                              buf, buf_max, &buf_size);
        ipc_close(fd);

        if (rc != 0 || buf_size < sizeof(event_block_header_t)) {
            free(buf);
            continue;
        }

        event_block_header_t hdr;
        memcpy(&hdr, buf, sizeof(hdr));
        free(buf);

        if (!first) printf(",");
        first = 0;
        printf("{\"index\":%d,\"trigger_type\":\"%s\",\"severity\":%d,"
               "\"trigger_wall_sec\":%u,\"trigger_time_ms\":%u}",
               i, trigger_name(hdr.trigger_type), hdr.severity,
               hdr.trigger_wall_sec, hdr.trigger_timestamp_ms);
    }
    printf("]\n");
    return 0;
}

static int cmd_read(int block_idx) {
    int fd = ipc_connect(DAEMON_SOCK);
    if (fd < 0) {
        fprintf(stderr, "{\"error\":\"cannot connect to daemon\"}\n");
        return 1;
    }

    uint32_t idx = (uint32_t)block_idx;
    uint32_t resp_max = sizeof(event_block_header_t) +
                        EVENT_TOTAL_SAMPLES * sizeof(event_sample_t);
    uint8_t *resp = malloc(resp_max);
    if (!resp) {
        ipc_close(fd);
        fprintf(stderr, "{\"error\":\"out of memory\"}\n");
        return 1;
    }

    uint32_t resp_size = 0;
    int rc = ipc_send_command(fd, CMD_READ_EVENT_BLOCK, &idx, sizeof(idx),
                              resp, resp_max, &resp_size);
    ipc_close(fd);

    if (rc != 0 || resp_size < sizeof(event_block_header_t)) {
        free(resp);
        fprintf(stderr, "{\"error\":\"read event block failed\"}\n");
        return 1;
    }

    event_block_header_t hdr;
    memcpy(&hdr, resp, sizeof(hdr));

    int total_samples = hdr.pre_samples + hdr.post_samples;
    int avail = (int)((resp_size - sizeof(hdr)) / sizeof(event_sample_t));
    if (avail < total_samples) total_samples = avail;

    event_sample_t *samples = (event_sample_t *)(resp + sizeof(hdr));

    /* Output as JSON */
    printf("{\"trigger_type\":\"%s\",\"severity\":%d,",
           trigger_name(hdr.trigger_type), hdr.severity);
    printf("\"pre_samples\":%d,\"post_samples\":%d,",
           hdr.pre_samples, hdr.post_samples);
    printf("\"sample_rate_hz\":%d,\"trigger_time_ms\":%u,\"trigger_wall_sec\":%u,",
           hdr.sample_rate_hz, hdr.trigger_timestamp_ms, hdr.trigger_wall_sec);
    printf("\"duration_sec\":%.2f,\"pre_seconds\":%d,\"post_seconds\":%d,",
           (double)(EVENT_PRE_SECONDS + EVENT_POST_SECONDS),
           EVENT_PRE_SECONDS, EVENT_POST_SECONDS);
    printf("\"samples\":[");

    for (int i = 0; i < total_samples; i++) {
        event_sample_t *s = &samples[i];
        if (i > 0) printf(",");
        printf("{\"t\":%u,\"speed\":%.2f,\"ax\":%.4f,\"ay\":%.4f,\"az\":%.4f,"
               "\"gx\":%.4f,\"gy\":%.4f,\"gz\":%.4f}",
               s->timestamp_ms, s->speed_mph,
               s->accel_x, s->accel_y, s->accel_z,
               s->gyro_x, s->gyro_y, s->gyro_z);
    }

    printf("]}\n");

    free(resp);
    return 0;
}

int main(int argc, char *argv[]) {
    if (argc < 2) {
        fprintf(stderr, "Usage: event_query list | briefs | read <index>\n");
        return 1;
    }

    if (strcmp(argv[1], "list") == 0) {
        return cmd_list();
    }

    if (strcmp(argv[1], "briefs") == 0) {
        return cmd_briefs();
    }

    if (strcmp(argv[1], "read") == 0) {
        if (argc < 3) {
            fprintf(stderr, "Usage: event_query read <index>\n");
            return 1;
        }
        int idx = atoi(argv[2]);
        return cmd_read(idx);
    }

    fprintf(stderr, "Unknown command: %s\n", argv[1]);
    return 1;
}
