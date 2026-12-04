/*
 * incident_report — Automated incident analysis + CSV report generator.
 *
 * Launched by DRM scenario engine after collision event recorder trigger.
 * Queries daemon for event data, generates CSV report, exits.
 *
 * Usage: incident_report [--output-dir DIR] [--event-index N]
 *
 * Phases (visible as real process in DRM):
 *   1. Connect to daemon, query event list              (~2s)
 *   2. Read event block, analyze acceleration data       (~3s)
 *   3. Generate CSV report with header + samples         (~2s)
 *   4. Compute summary statistics                        (~2s)
 *   5. Write final report                                (~1s)
 *   Total: ~10s real work
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <math.h>
#include <time.h>
#include <sys/stat.h>
#include <getopt.h>
#include <signal.h>

#include "telemetry_ipc_client.h"

/* Event recorder constants (must match event_recorder.h) */
#define EVENT_PRE_SAMPLES     300
#define EVENT_POST_SAMPLES    200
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
} event_block_header_t;            /* 20 bytes, as in common.h */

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

static volatile int g_running = 1;

static void signal_handler(int sig) {
    (void)sig;
    g_running = 0;
}

/* Phase logging */
static void phase(int n, int total, const char *msg) {
    fprintf(stderr, "[incident_report] [%d/%d] %s\n", n, total, msg);
}

int main(int argc, char *argv[]) {
    const char *output_dir = "exports";
    int event_index = -1;  /* -1 = latest */
    int retry_count = 10;  /* retry for up to 10s waiting for event */

    static struct option long_opts[] = {
        {"output-dir",   required_argument, 0, 'o'},
        {"event-index",  required_argument, 0, 'e'},
        {"retries",      required_argument, 0, 'r'},
        {0, 0, 0, 0}
    };

    int opt;
    while ((opt = getopt_long(argc, argv, "o:e:r:", long_opts, NULL)) != -1) {
        switch (opt) {
        case 'o': output_dir = optarg; break;
        case 'e': event_index = atoi(optarg); break;
        case 'r': retry_count = atoi(optarg); break;
        default:
            fprintf(stderr, "Usage: incident_report [--output-dir DIR] [--event-index N]\n");
            return 1;
        }
    }

    signal(SIGTERM, signal_handler);
    signal(SIGINT, signal_handler);

    fprintf(stderr, "[incident_report] Started (output=%s, event=%d, retries=%d)\n",
            output_dir, event_index, retry_count);

    /* Phase 1: Query event list (with retries — event may still be recording) */
    phase(1, 5, "Querying event recorder...");

    int count = 0;
    for (int attempt = 0; attempt < retry_count && g_running; attempt++) {
        int fd = ipc_connect(DAEMON_SOCK);
        if (fd < 0) {
            fprintf(stderr, "[incident_report] Cannot connect to daemon, retry %d/%d\n",
                    attempt + 1, retry_count);
            sleep(1);
            continue;
        }

        uint8_t resp[64];
        uint32_t resp_size = 0;
        int rc = ipc_send_command(fd, CMD_GET_EVENT_LIST, NULL, 0,
                                  resp, sizeof(resp), &resp_size);
        ipc_close(fd);

        if (rc == 0 && resp_size >= 4) {
            memcpy(&count, resp, 4);
            if (count > 0) break;
        }

        fprintf(stderr, "[incident_report] Event count=%d, waiting... (%d/%d)\n",
                count, attempt + 1, retry_count);
        sleep(1);
    }

    if (!g_running) {
        fprintf(stderr, "[incident_report] Interrupted\n");
        return 1;
    }

    if (count == 0) {
        fprintf(stderr, "[incident_report] No events found after %d retries\n", retry_count);
        return 1;
    }

    fprintf(stderr, "[incident_report] Found %d event(s)\n", count);

    /* Determine which event to read */
    int block_idx = (event_index >= 0) ? event_index : (count - 1);
    if (block_idx >= count) block_idx = count - 1;

    /* Phase 2: Read event block */
    phase(2, 5, "Reading event block from black box...");
    sleep(1);  /* simulate analysis time */

    uint32_t resp_max = sizeof(event_block_header_t) +
                        EVENT_TOTAL_SAMPLES * sizeof(event_sample_t);
    uint8_t *resp = malloc(resp_max);
    if (!resp) {
        fprintf(stderr, "[incident_report] Out of memory\n");
        return 1;
    }

    uint32_t idx = (uint32_t)block_idx;
    uint32_t resp_size = 0;

    int fd = ipc_connect(DAEMON_SOCK);
    if (fd < 0) {
        fprintf(stderr, "[incident_report] Cannot connect to daemon for event read\n");
        free(resp);
        return 1;
    }

    int rc = ipc_send_command(fd, CMD_READ_EVENT_BLOCK, &idx, sizeof(idx),
                              resp, resp_max, &resp_size);
    ipc_close(fd);

    if (rc != 0 || resp_size < sizeof(event_block_header_t)) {
        fprintf(stderr, "[incident_report] Failed to read event block %d\n", block_idx);
        free(resp);
        return 1;
    }

    event_block_header_t hdr;
    memcpy(&hdr, resp, sizeof(hdr));

    int total_samples = hdr.pre_samples + hdr.post_samples;
    int avail = (int)((resp_size - sizeof(hdr)) / sizeof(event_sample_t));
    if (avail < total_samples) total_samples = avail;

    event_sample_t *samples = (event_sample_t *)(resp + sizeof(hdr));

    fprintf(stderr, "[incident_report] Event: type=%s severity=%d pre=%d post=%d rate=%dHz\n",
            trigger_name(hdr.trigger_type), hdr.severity,
            hdr.pre_samples, hdr.post_samples, hdr.sample_rate_hz);

    /* Phase 3: Analyze acceleration data */
    phase(3, 5, "Analyzing acceleration profiles...");
    sleep(1);

    /* Compute statistics */
    float max_accel = 0, min_accel = 0, max_lateral = 0;
    float avg_speed_pre = 0, avg_speed_post = 0;
    int pre_count = 0, post_count = 0;

    for (int i = 0; i < total_samples; i++) {
        float ax = samples[i].accel_x;
        float ay = samples[i].accel_y;
        if (ax < min_accel) min_accel = ax;
        if (ax > max_accel) max_accel = ax;
        if (fabsf(ay) > fabsf(max_lateral)) max_lateral = ay;

        if (i < hdr.pre_samples) {
            avg_speed_pre += samples[i].speed_mph;
            pre_count++;
        } else {
            avg_speed_post += samples[i].speed_mph;
            post_count++;
        }
    }
    if (pre_count > 0) avg_speed_pre /= pre_count;
    if (post_count > 0) avg_speed_post /= post_count;

    float peak_g = fmaxf(fabsf(min_accel), fabsf(max_accel)) / 9.81f;
    float speed_delta = avg_speed_pre - avg_speed_post;

    /* Phase 4: Generate CSV report */
    phase(4, 5, "Generating CSV report...");
    sleep(1);

    /* Ensure output directory exists (with parents) */
    {
        char tmp[512];
        snprintf(tmp, sizeof(tmp), "%s", output_dir);
        for (char *q = tmp + 1; *q; q++) {
            if (*q == '/') { *q = '\0'; mkdir(tmp, 0755); *q = '/'; }
        }
        mkdir(tmp, 0755);
    }

    /* Generate filename with timestamp */
    time_t now = time(NULL);
    struct tm *tm = localtime(&now);
    char filename[256];
    snprintf(filename, sizeof(filename),
             "%s/event_%d_%s_%04d%02d%02d_%02d%02d%02d.csv",
             output_dir, block_idx, trigger_name(hdr.trigger_type),
             tm->tm_year + 1900, tm->tm_mon + 1, tm->tm_mday,
             tm->tm_hour, tm->tm_min, tm->tm_sec);

    FILE *f = fopen(filename, "w");
    if (!f) {
        fprintf(stderr, "[incident_report] Cannot create %s\n", filename);
        free(resp);
        return 1;
    }

    /* Report header */
    fprintf(f, "INCIDENT REPORT\n");
    fprintf(f, "===============\n");
    fprintf(f, "Generated: %04d-%02d-%02d %02d:%02d:%02d\n",
            tm->tm_year + 1900, tm->tm_mon + 1, tm->tm_mday,
            tm->tm_hour, tm->tm_min, tm->tm_sec);
    fprintf(f, "Trigger: %s (severity %d/255)\n", trigger_name(hdr.trigger_type), hdr.severity);
    fprintf(f, "Peak deceleration: %.1fg (%.1f m/s2)\n",
            peak_g, fmaxf(fabsf(min_accel), fabsf(max_accel)));
    fprintf(f, "Max lateral force: %.2f m/s2\n", fabsf(max_lateral));
    fprintf(f, "Pre-impact avg speed: %.1f mph (%.1f km/h)\n",
            avg_speed_pre, avg_speed_pre * 1.60934f);
    fprintf(f, "Post-impact avg speed: %.1f mph (%.1f km/h)\n",
            avg_speed_post, avg_speed_post * 1.60934f);
    fprintf(f, "Speed delta: %.1f mph\n", speed_delta);
    fprintf(f, "Pre-trigger samples: %d\n", hdr.pre_samples);
    fprintf(f, "Post-trigger samples: %d\n", hdr.post_samples);
    fprintf(f, "Sample rate: %d Hz\n", hdr.sample_rate_hz);
    fprintf(f, "Trigger timestamp: %u ms\n\n", hdr.trigger_timestamp_ms);

    /* CSV data */
    fprintf(f, "Timestamp_ms,Offset_s,Speed_mph,Accel_X,Accel_Y,Accel_Z,Gyro_X,Gyro_Y,Gyro_Z\n");

    for (int i = 0; i < total_samples; i++) {
        event_sample_t *s = &samples[i];
        double offset_sec = (double)((int64_t)s->timestamp_ms - (int64_t)hdr.trigger_timestamp_ms) / 1000.0;
        fprintf(f, "%u,%.3f,%.2f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f\n",
                s->timestamp_ms, offset_sec, s->speed_mph,
                s->accel_x, s->accel_y, s->accel_z,
                s->gyro_x, s->gyro_y, s->gyro_z);
    }

    fclose(f);

    /* Phase 5: Finalize */
    phase(5, 5, "Report finalized");

    struct stat st;
    stat(filename, &st);
    fprintf(stderr, "[incident_report] Report written: %s (%ld bytes)\n",
            filename, (long)st.st_size);
    fprintf(stderr, "[incident_report] Summary: %s severity=%d peak=%.1fg speed_delta=%.1f mph\n",
            trigger_name(hdr.trigger_type), hdr.severity, peak_g, speed_delta);

    /* Output report path to stdout for DRM engine to capture */
    printf("%s\n", filename);

    free(resp);
    return 0;
}
