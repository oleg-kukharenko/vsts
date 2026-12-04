/* mqtt_telemetry_publisher.c — Queries daemon IPC, publishes JSON to MQTT.
 *
 * Runs in a dedicated background thread to avoid blocking the mosquitto
 * event loop with synchronous IPC socket calls (2s timeout each). */

#include "mqtt_telemetry_publisher.h"
#include "telemetry_ipc_client.h"
#include "cJSON.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <inttypes.h>
#include <time.h>
#include <unistd.h>
#include <zlib.h>

/* ── CPU / GPU usage helpers ─────────────────────────────────────── */

static unsigned long prev_total = 0, prev_idle = 0;

/* Read /proc/stat and compute CPU usage % since last call. */
static double read_cpu_usage(void) {
    FILE *f = fopen("/proc/stat", "r");
    if (!f) return -1;
    char line[256];
    if (!fgets(line, sizeof(line), f)) { fclose(f); return -1; }
    fclose(f);
    unsigned long user, nice, sys, idle, iowait, irq, sirq, steal;
    if (sscanf(line, "cpu %lu %lu %lu %lu %lu %lu %lu %lu",
               &user, &nice, &sys, &idle, &iowait, &irq, &sirq, &steal) < 4)
        return -1;
    unsigned long total = user + nice + sys + idle + iowait + irq + sirq + steal;
    unsigned long idle_all = idle + iowait;
    double usage = -1;
    if (prev_total > 0) {
        unsigned long dt = total - prev_total;
        unsigned long di = idle_all - prev_idle;
        if (dt > 0) usage = 100.0 * (1.0 - (double)di / dt);
    }
    prev_total = total;
    prev_idle  = idle_all;
    return usage;
}

/* Number of online CPUs. */
static int cpu_core_count(void) {
    long n = sysconf(_SC_NPROCESSORS_ONLN);
    return n > 0 ? (int)n : 1;
}

/* Read AMD/Intel GPU busy % from sysfs.  Returns -1 if unavailable. */
/* Intel i915 RC6 residency — GPU idle time counter.
   busy% = 100 - (delta_rc6_ms / delta_wall_ms * 100). */
static double read_intel_gpu_usage(void) {
    static uint64_t prev_rc6_ms = 0;
    static uint64_t prev_wall_ms = 0;

    const char *rc6_paths[] = {
        "/sys/class/drm/card0/gt/gt0/rc6_residency_ms",
        "/sys/class/drm/card1/gt/gt0/rc6_residency_ms",
        NULL
    };

    uint64_t rc6_ms = 0;
    int found = 0;
    for (const char **p = rc6_paths; *p; ++p) {
        FILE *f = fopen(*p, "r");
        if (f) {
            if (fscanf(f, "%" SCNu64, &rc6_ms) == 1) found = 1;
            fclose(f);
            if (found) break;
        }
    }
    if (!found) return -1;

    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    uint64_t wall_ms = (uint64_t)ts.tv_sec * 1000 + (uint64_t)ts.tv_nsec / 1000000;

    if (prev_wall_ms == 0) {
        prev_rc6_ms = rc6_ms;
        prev_wall_ms = wall_ms;
        return 0;
    }

    uint64_t d_wall = wall_ms - prev_wall_ms;
    uint64_t d_rc6  = rc6_ms  - prev_rc6_ms;
    prev_rc6_ms = rc6_ms;
    prev_wall_ms = wall_ms;

    if (d_wall == 0) return 0;
    double idle_pct = (double)d_rc6 / (double)d_wall * 100.0;
    double busy_pct = 100.0 - idle_pct;
    if (busy_pct < 0) busy_pct = 0;
    if (busy_pct > 100) busy_pct = 100;
    return busy_pct;
}

static double read_gpu_usage(void) {
    /* AMD: gpu_busy_percent (direct %) */
    const char *paths[] = {
        "/sys/class/drm/card0/device/gpu_busy_percent",
        "/sys/class/drm/card1/device/gpu_busy_percent",
        NULL
    };
    for (const char **p = paths; *p; ++p) {
        FILE *f = fopen(*p, "r");
        if (f) {
            int val = 0;
            if (fscanf(f, "%d", &val) == 1) { fclose(f); return (double)val; }
            fclose(f);
        }
    }
    /* Intel i915: RC6 residency */
    return read_intel_gpu_usage();
}

/* Read RAM from /proc/meminfo.  Sets total/used in bytes. Returns 0 on success. */
static int read_ram_usage(unsigned long *total_bytes, unsigned long *used_bytes) {
    FILE *f = fopen("/proc/meminfo", "r");
    if (!f) return -1;
    char line[256];
    unsigned long mem_total = 0, mem_available = 0;
    int got = 0;
    while (fgets(line, sizeof(line), f) && got < 2) {
        if (sscanf(line, "MemTotal: %lu kB", &mem_total) == 1) got++;
        if (sscanf(line, "MemAvailable: %lu kB", &mem_available) == 1) got++;
    }
    fclose(f);
    if (got < 2) return -1;
    *total_bytes = mem_total * 1024UL;
    *used_bytes  = (mem_total - mem_available) * 1024UL;
    return 0;
}

/* Publish intervals (milliseconds) */
#define INTERVAL_TELEMETRY_MS    200   /* GPS/sensors/CAN — 5 Hz for responsive dashboard */
#define INTERVAL_STATUS_MS      2000
#define INTERVAL_HEALTH_MS      5000
#define INTERVAL_COUNTERS_MS    5000
#define INTERVAL_STORAGE_MS    10000

/* Thread loop sleep (milliseconds) */
#define TICK_SLEEP_MS           100

static uint64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    return (uint64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* Publish a JSON string to topic. Takes ownership of json_str (frees it).
 * Payloads > 128 bytes are zlib-compressed (auto-detected by consumers via 0x78 header).
 * mosquitto_publish() is thread-safe — safe to call from the publisher thread. */
static void publish_json(struct mosquitto *mosq, const char *topic, char *json_str) {
    if (!json_str) return;
    int json_len = (int)strlen(json_str);
    int rc;

    if (json_len > 128) {
        uLongf comp_len = compressBound((uLong)json_len);
        uint8_t *comp = malloc(comp_len);
        if (comp && compress(comp, &comp_len, (const uint8_t *)json_str, (uLong)json_len) == Z_OK
            && (int)comp_len < json_len) {
            rc = mosquitto_publish(mosq, NULL, topic, (int)comp_len, comp, 0, false);
            free(comp);
            free(json_str);
            if (rc != 0)
                fprintf(stderr, "[WARN] mosquitto_publish(%s) failed: rc=%d\n", topic, rc);
            return;
        }
        free(comp);
    }

    rc = mosquitto_publish(mosq, NULL, topic, json_len, json_str, 0, false);
    if (rc != 0)
        fprintf(stderr, "[WARN] mosquitto_publish(%s) failed: rc=%d\n", topic, rc);
    free(json_str);
}

/* Build topic: "telemetry/<device_id>/<suffix>" */
static void build_topic(char *buf, size_t buflen, const char *device_id, const char *suffix) {
    snprintf(buf, buflen, "telemetry/%s/%s", device_id, suffix);
}

/* --- Publish functions --- */

static void publish_status(telemetry_publisher_t *pub) {
    ipc_system_status_t st;
    if (ipc_get_status(pub->daemon_socket, &st) < 0) return;

    cJSON *j = cJSON_CreateObject();
    cJSON_AddNumberToObject(j, "uptime", (double)st.uptime);
    cJSON_AddNumberToObject(j, "free_space_mb", (double)st.free_space_mb);
    cJSON_AddNumberToObject(j, "active_cameras", st.active_cameras);
    cJSON_AddNumberToObject(j, "total_errors", st.total_errors);
    cJSON_AddNumberToObject(j, "system_health", st.system_health);
    cJSON_AddNumberToObject(j, "maintenance_mode", st.maintenance_mode);
    cJSON_AddNumberToObject(j, "camera_active_mask", st.camera_active_mask);

    /* Depth camera status — flag file from DRM scenario engine or emitter_video_gui,
       or check if standalone emitter_depth process is running */
    int depth_active = (access("/tmp/drm_depth_active", F_OK) == 0) ? 1 : 0;
    if (!depth_active) {
        /* Only check standalone emitter_depth (NOT emitter_video_gui which always runs) */
        depth_active = (system("pgrep -x emitter_depth >/dev/null 2>&1") == 0) ? 1 : 0;
    }
    cJSON_AddBoolToObject(j, "depth_active", depth_active);

    char topic[256];
    build_topic(topic, sizeof(topic), pub->device_id, "status");
    publish_json(pub->mosq, topic, cJSON_PrintUnformatted(j));
    cJSON_Delete(j);
}

static void publish_health(telemetry_publisher_t *pub) {
    cJSON *j = cJSON_CreateObject();

    /* IPC health dots (optional — may fail if daemon is down) */
    ipc_health_report_t h;
    if (ipc_get_health(pub->daemon_socket, &h) == 0) {
        cJSON_AddNumberToObject(j, "storage_health", h.storage_health);
        cJSON_AddNumberToObject(j, "memory_health", h.memory_health);
        cJSON_AddNumberToObject(j, "cpu_health", h.cpu_health);
        cJSON_AddNumberToObject(j, "network_health", h.network_health);
        cJSON_AddNumberToObject(j, "temperature_health", h.temperature_health);
        cJSON_AddNumberToObject(j, "gpu_health", h.gpu_health);
        cJSON_AddNumberToObject(j, "net_health", h.net_health);
        cJSON_AddNumberToObject(j, "overall_health", h.overall_health);
    }

    /* Live CPU / GPU / RAM usage (always — reads /proc directly) */
    double cpu_pct = read_cpu_usage();
    if (cpu_pct >= 0) cJSON_AddNumberToObject(j, "cpu_usage_pct", cpu_pct);
    cJSON_AddNumberToObject(j, "cpu_cores", cpu_core_count());
    double gpu_pct = read_gpu_usage();
    if (gpu_pct >= 0) cJSON_AddNumberToObject(j, "gpu_usage_pct", gpu_pct);
    unsigned long ram_total, ram_used;
    if (read_ram_usage(&ram_total, &ram_used) == 0) {
        cJSON_AddNumberToObject(j, "ram_total_bytes", (double)ram_total);
        cJSON_AddNumberToObject(j, "ram_used_bytes", (double)ram_used);
    }

    char topic[256];
    build_topic(topic, sizeof(topic), pub->device_id, "health");
    publish_json(pub->mosq, topic, cJSON_PrintUnformatted(j));
    cJSON_Delete(j);
}

static void publish_storage(telemetry_publisher_t *pub) {
    ipc_storage_info_t s;
    if (ipc_get_storage(pub->daemon_socket, &s) < 0) return;

    cJSON *j = cJSON_CreateObject();
    cJSON_AddNumberToObject(j, "total_size", (double)s.total_size);
    cJSON_AddNumberToObject(j, "used_size", (double)s.used_size);
    cJSON_AddNumberToObject(j, "free_size", (double)s.free_size);

    char topic[256];
    build_topic(topic, sizeof(topic), pub->device_id, "storage");
    publish_json(pub->mosq, topic, cJSON_PrintUnformatted(j));
    cJSON_Delete(j);
}

static void publish_counters(telemetry_publisher_t *pub) {
    ipc_data_counters_t c;
    if (ipc_get_counters(pub->daemon_socket, &c) < 0) return;

    cJSON *j = cJSON_CreateObject();
    cJSON_AddNumberToObject(j, "video_bytes_per_sec", c.video_bytes_per_sec);
    cJSON_AddNumberToObject(j, "audio_bytes_per_sec", c.audio_bytes_per_sec);
    cJSON_AddNumberToObject(j, "gps_records_per_sec", c.gps_records_per_sec);
    cJSON_AddNumberToObject(j, "video_frames_written", (double)c.video_frames_written);
    cJSON_AddNumberToObject(j, "video_frames_dropped", (double)c.video_frames_dropped);

    char topic[256];
    build_topic(topic, sizeof(topic), pub->device_id, "counters");
    publish_json(pub->mosq, topic, cJSON_PrintUnformatted(j));
    cJSON_Delete(j);
}

static void publish_live_telemetry(telemetry_publisher_t *pub) {
    ipc_live_telemetry_t snap;
    if (ipc_get_live_telemetry(pub->daemon_socket, &snap) < 0) return;

    char topic[256];

    /* GPS */
    if (snap.gps_valid) {
        cJSON *j = cJSON_CreateObject();
        cJSON_AddNumberToObject(j, "timestamp", (double)snap.gps.timestamp);
        cJSON_AddNumberToObject(j, "latitude", snap.gps.latitude);
        cJSON_AddNumberToObject(j, "longitude", snap.gps.longitude);
        cJSON_AddNumberToObject(j, "altitude", snap.gps.altitude);
        cJSON_AddNumberToObject(j, "speed", snap.gps.speed);
        cJSON_AddNumberToObject(j, "course", snap.gps.course);
        cJSON_AddNumberToObject(j, "h_accuracy", snap.gps.h_accuracy);
        cJSON_AddNumberToObject(j, "fix_type", snap.gps.fix_type);
        cJSON_AddNumberToObject(j, "satellites", snap.gps.satellites);

        build_topic(topic, sizeof(topic), pub->device_id, "gps");
        publish_json(pub->mosq, topic, cJSON_PrintUnformatted(j));
        cJSON_Delete(j);
    }

    /* Sensors */
    if (snap.sensors_valid) {
        cJSON *j = cJSON_CreateObject();
        cJSON_AddNumberToObject(j, "timestamp", (double)snap.sensors.timestamp);
        cJSON_AddNumberToObject(j, "acceleration_x", snap.sensors.acceleration_x);
        cJSON_AddNumberToObject(j, "acceleration_y", snap.sensors.acceleration_y);
        cJSON_AddNumberToObject(j, "acceleration_z", snap.sensors.acceleration_z);
        cJSON_AddNumberToObject(j, "gyro_x", snap.sensors.gyro_x);
        cJSON_AddNumberToObject(j, "gyro_y", snap.sensors.gyro_y);
        cJSON_AddNumberToObject(j, "gyro_z", snap.sensors.gyro_z);
        cJSON_AddNumberToObject(j, "temperature", snap.sensors.temperature);
        cJSON_AddNumberToObject(j, "humidity", snap.sensors.humidity);
        cJSON_AddNumberToObject(j, "pressure", snap.sensors.pressure);

        build_topic(topic, sizeof(topic), pub->device_id, "sensors");
        publish_json(pub->mosq, topic, cJSON_PrintUnformatted(j));
        cJSON_Delete(j);
    }

    /* CAN — 32-byte binary snapshot on telemetry/{id}/can */
    if (snap.can_valid) {
        build_topic(topic, sizeof(topic), pub->device_id, "can");
        int rc = mosquitto_publish(pub->mosq, NULL, topic,
                                   (int)sizeof(snap.can), &snap.can, 0, false);
        if (rc != 0)
            fprintf(stderr, "[WARN] mosquitto_publish(%s) failed: rc=%d\n", topic, rc);
    }

    /* RSSI */
    if (snap.rssi_valid) {
        cJSON *j = cJSON_CreateObject();
        cJSON_AddNumberToObject(j, "rssi_dbm", snap.rssi.rssi_dbm);
        cJSON_AddNumberToObject(j, "signal_bars", snap.rssi.signal_bars);
        cJSON_AddNumberToObject(j, "csq", snap.rssi.csq_raw);

        build_topic(topic, sizeof(topic), pub->device_id, "rssi");
        publish_json(pub->mosq, topic, cJSON_PrintUnformatted(j));
        cJSON_Delete(j);
    }
}

/* --- Thread function --- */

static void publisher_tick(telemetry_publisher_t *pub) {
    uint64_t now = now_ms();

    /* Telemetry first — always use actual time to prevent drift from slow queries */
    if (now - pub->last_telemetry_ms >= INTERVAL_TELEMETRY_MS) {
        publish_live_telemetry(pub);
        pub->last_telemetry_ms = now_ms();
    }

    if (now - pub->last_status_ms >= INTERVAL_STATUS_MS) {
        publish_status(pub);
        pub->last_status_ms = now_ms();
    }

    if (now - pub->last_health_ms >= INTERVAL_HEALTH_MS) {
        publish_health(pub);
        pub->last_health_ms = now_ms();
    }

    if (now - pub->last_counters_ms >= INTERVAL_COUNTERS_MS) {
        publish_counters(pub);
        pub->last_counters_ms = now_ms();
    }

    if (now - pub->last_storage_ms >= INTERVAL_STORAGE_MS) {
        publish_storage(pub);
        pub->last_storage_ms = now_ms();
    }

    /* Publish telemetry again if slow IPC queries consumed significant time */
    uint64_t now2 = now_ms();
    if (now2 - pub->last_telemetry_ms >= INTERVAL_TELEMETRY_MS) {
        publish_live_telemetry(pub);
        pub->last_telemetry_ms = now2;
    }
}

static void *publisher_thread_func(void *arg) {
    telemetry_publisher_t *pub = (telemetry_publisher_t *)arg;

    while (pub->running) {
        publisher_tick(pub);
        usleep(TICK_SLEEP_MS * 1000);
    }

    return NULL;
}

/* --- Public API --- */

void telemetry_publisher_init(telemetry_publisher_t *pub,
                              struct mosquitto *mosq,
                              const char *device_id,
                              const char *daemon_socket)
{
    memset(pub, 0, sizeof(*pub));
    pub->mosq = mosq;
    pub->device_id = device_id;
    pub->daemon_socket = daemon_socket;
}

int telemetry_publisher_start(telemetry_publisher_t *pub) {
    pub->running = 1;
    if (pthread_create(&pub->thread, NULL, publisher_thread_func, pub) != 0) {
        fprintf(stderr, "[ERROR] telemetry publisher thread creation failed\n");
        pub->running = 0;
        return -1;
    }
    return 0;
}

void telemetry_publisher_stop(telemetry_publisher_t *pub) {
    pub->running = 0;
    pthread_join(pub->thread, NULL);
}
