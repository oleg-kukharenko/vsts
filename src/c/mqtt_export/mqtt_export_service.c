/*
 * mqtt_export_service.c — MQTT-based video export service
 *
 * Subscribes to export requests via MQTT, generates video files
 * using video_export CLI, uploads them via SCP, and publishes
 * status/result messages.
 *
 * Usage:
 *   ./mqtt_export_service [--config <system.yaml>]
 *
 * Environment variables:
 *   MQTT_HOST            MQTT broker host (default: localhost)
 *   MQTT_PORT            MQTT broker port (default: 1884)
 *   MQTT_DEVICE_ID       Device ID for topics (default: hostname)
 *   MQTT_CLIENT_ID       MQTT client ID (default: tl_export_<device_id>)
 *   TL_VIDEO_EXPORT_BIN  Path to video_export binary (default: ./video_export)
 *   TL_EXPORT_TMP_DIR    Temporary/log directory (default: logs)
 *   TL_DAEMON_SOCKET     Daemon socket path (default: /tmp/telemetry_daemon.sock)
 *   TL_CONFIG            Path to system.yaml (default: config/system.yaml)
 */

#include "mqtt_export_handler.h"
#include "mqtt_telemetry_publisher.h"
#include "drm_mqtt_publisher.h"
#include "drm_scenario_engine.h"
#include "cJSON.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <signal.h>
#include <unistd.h>
#include <time.h>
#include <pthread.h>
#include <stdatomic.h>
#include <limits.h>
#include <errno.h>
#include <sys/socket.h>
#include <sys/un.h>

/* ------------------------------------------------------------------ */
/*  Globals                                                            */
/* ------------------------------------------------------------------ */

static volatile sig_atomic_t    g_running = 1;
static mqtt_export_config_t     g_cfg;
static telemetry_publisher_t    g_publisher;
static drm_mqtt_publisher_t     g_drm_pub;
static drm_scenario_engine_t    g_scenario;
static atomic_int               g_export_running = 0;  /* 1 = export in progress */

/* ------------------------------------------------------------------ */
/*  Export queue                                                        */
/* ------------------------------------------------------------------ */

#define EXPORT_QUEUE_MAX 8

static pthread_mutex_t          g_queue_mutex = PTHREAD_MUTEX_INITIALIZER;
static export_request_t         g_queue[EXPORT_QUEUE_MAX];
static int                      g_queue_count = 0;

/* ------------------------------------------------------------------ */
/*  Signal handler                                                     */
/* ------------------------------------------------------------------ */

static void signal_handler(int sig) {
    (void)sig;
    g_running = 0;
}

/* ------------------------------------------------------------------ */
/*  Logging                                                            */
/* ------------------------------------------------------------------ */

static void svc_log(const char *level, const char *fmt, ...) {
    va_list ap;
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    fprintf(stdout, "[%04d-%02d-%02d %02d:%02d:%02d] [%s] ",
            tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
            tm.tm_hour, tm.tm_min, tm.tm_sec, level);
    va_start(ap, fmt);
    vfprintf(stdout, fmt, ap);
    va_end(ap);
    fprintf(stdout, "\n");
    fflush(stdout);
}

/* ------------------------------------------------------------------ */
/*  Emitter control socket (camera toggle)                             */
/* ------------------------------------------------------------------ */

#define EMITTER_CONTROL_SOCKET "/tmp/emitter_control.sock"

static void forward_to_emitter(int camera_id) {
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) {
        svc_log("WARN", "emitter socket: socket() failed: %s", strerror(errno));
        return;
    }

    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    strncpy(addr.sun_path, EMITTER_CONTROL_SOCKET, sizeof(addr.sun_path) - 1);

    struct timeval tv = { .tv_sec = 1, .tv_usec = 0 };
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        svc_log("WARN", "emitter socket: connect failed (emitter not running?): %s",
                strerror(errno));
        close(fd);
        return;
    }

    char buf[128];
    int n = snprintf(buf, sizeof(buf),
                     "{\"cmd\":\"toggle_cam\",\"camera_id\":%d}\n", camera_id);
    send(fd, buf, n, 0);
    close(fd);

    svc_log("INFO", "Forwarded toggle_cam(%d) to emitter", camera_id);
}

/* ------------------------------------------------------------------ */
/*  MQTT callbacks                                                     */
/* ------------------------------------------------------------------ */

static void on_connect(struct mosquitto *mosq, void *userdata, int rc) {
    (void)userdata;

    if (rc != 0) {
        svc_log("ERROR", "MQTT connect failed: %s", mosquitto_connack_string(rc));
        return;
    }

    svc_log("INFO", "Connected to MQTT broker %s:%d",
            g_cfg.mqtt_host, g_cfg.mqtt_port);

    /* Subscribe to export requests */
    char topic[256];
    snprintf(topic, sizeof(topic),
             "telemetry/%s/export/request", g_cfg.device_id);

    int ret = mosquitto_subscribe(mosq, NULL, topic, 1);
    if (ret != MOSQ_ERR_SUCCESS) {
        svc_log("ERROR", "Subscribe failed: %s", mosquitto_strerror(ret));
    } else {
        svc_log("INFO", "Subscribed to: %s", topic);
    }

    /* Subscribe to DRM scenario commands */
    snprintf(topic, sizeof(topic),
             "telemetry/%s/drm/scenario/#", g_cfg.device_id);
    ret = mosquitto_subscribe(mosq, NULL, topic, 1);
    if (ret != MOSQ_ERR_SUCCESS) {
        svc_log("ERROR", "DRM subscribe failed: %s", mosquitto_strerror(ret));
    } else {
        svc_log("INFO", "Subscribed to: %s", topic);
    }

    /* Subscribe to camera toggle commands */
    snprintf(topic, sizeof(topic),
             "telemetry/%s/camera/toggle", g_cfg.device_id);
    ret = mosquitto_subscribe(mosq, NULL, topic, 1);
    if (ret != MOSQ_ERR_SUCCESS) {
        svc_log("ERROR", "Camera toggle subscribe failed: %s", mosquitto_strerror(ret));
    } else {
        svc_log("INFO", "Subscribed to: %s", topic);
    }

    /* Subscribe to counting/state from any device — relay under our device_id.
       passenger_counter may publish with a different device_id or hostname. */
    ret = mosquitto_subscribe(mosq, NULL, "telemetry/+/counting/state", 0);
    if (ret == MOSQ_ERR_SUCCESS)
        svc_log("INFO", "Subscribed to: telemetry/+/counting/state (relay)");
}

static void on_disconnect(struct mosquitto *mosq, void *userdata, int rc) {
    (void)mosq;
    (void)userdata;

    if (rc != 0) {
        svc_log("WARN", "Unexpected disconnect (rc=%d), will reconnect...", rc);
    } else {
        svc_log("INFO", "Disconnected from MQTT broker");
    }
}

static void on_subscribe(struct mosquitto *mosq, void *userdata,
                          int mid, int qos_count, const int *granted_qos) {
    (void)mosq;
    (void)userdata;
    (void)mid;

    svc_log("INFO", "Subscription confirmed (qos_count=%d, granted_qos[0]=%d)",
            qos_count, qos_count > 0 ? granted_qos[0] : -1);
}

/* Background export worker thread */
typedef struct {
    struct mosquitto     *mosq;
    mqtt_export_config_t  cfg;
    export_request_t      req;
} export_worker_ctx_t;

static void *export_worker_thread(void *arg) {
    export_worker_ctx_t *ctx = (export_worker_ctx_t *)arg;
    svc_log("INFO", "Export worker started: id=%s cam=%d",
            ctx->req.request_id, ctx->req.camera_id);

    handle_export_request(ctx->mosq, &ctx->cfg, &ctx->req);
    svc_log("INFO", "Export worker finished: id=%s", ctx->req.request_id);

    /* Process queued exports */
    for (;;) {
        pthread_mutex_lock(&g_queue_mutex);
        if (g_queue_count == 0) {
            atomic_store(&g_export_running, 0);
            pthread_mutex_unlock(&g_queue_mutex);
            break;
        }
        export_request_t next = g_queue[0];
        g_queue_count--;
        if (g_queue_count > 0)
            memmove(&g_queue[0], &g_queue[1],
                    g_queue_count * sizeof(g_queue[0]));
        pthread_mutex_unlock(&g_queue_mutex);

        svc_log("INFO", "Processing queued export: id=%s cam=%d",
                next.request_id, next.camera_id);
        handle_export_request(ctx->mosq, &ctx->cfg, &next);
        svc_log("INFO", "Queued export finished: id=%s", next.request_id);
    }

    free(ctx);
    return NULL;
}

static void on_message(struct mosquitto *mosq, void *userdata,
                        const struct mosquitto_message *msg) {
    (void)userdata;

    if (!msg->payload || msg->payloadlen == 0) {
        svc_log("WARN", "Empty message on topic: %s", msg->topic);
        return;
    }

    svc_log("INFO", "Received message on %s (%d bytes)",
            msg->topic, msg->payloadlen);

    /* Relay counting/state under our device_id (passenger_counter may use
       a different device_id or connect from a different hostname) */
    if (strstr(msg->topic, "/counting/state")) {
        char relay_topic[256];
        snprintf(relay_topic, sizeof(relay_topic),
                 "telemetry/%s/counting/state", g_cfg.device_id);
        /* Only relay if from a different device (avoid echo loop) */
        if (strcmp(msg->topic, relay_topic) != 0) {
            mosquitto_publish(mosq, NULL, relay_topic,
                              msg->payloadlen, msg->payload, 1, false);
        }
        return;
    }

    /* Route camera toggle commands */
    if (strstr(msg->topic, "/camera/toggle")) {
        cJSON *jroot = cJSON_ParseWithLength((const char *)msg->payload,
                                              msg->payloadlen);
        int cam_id = 0;
        if (jroot) {
            cJSON *jid = cJSON_GetObjectItem(jroot, "camera_id");
            if (jid && cJSON_IsNumber(jid)) cam_id = jid->valueint;
            cJSON_Delete(jroot);
        }
        if (cam_id >= 1 && cam_id <= 20) {
            svc_log("INFO", "Camera toggle request: cam=%d", cam_id);
            forward_to_emitter(cam_id);
        } else {
            svc_log("WARN", "Invalid camera_id in toggle request: %d", cam_id);
        }
        return;
    }

    /* Route DRM scenario commands */
    if (strstr(msg->topic, "/drm/scenario/start")) {
        /* Parse scenario_id from JSON payload */
        cJSON *jroot = cJSON_ParseWithLength((const char *)msg->payload,
                                              msg->payloadlen);
        int sid = 1;
        if (jroot) {
            cJSON *jid = cJSON_GetObjectItem(jroot, "scenario_id");
            if (jid && cJSON_IsNumber(jid)) sid = jid->valueint;
            cJSON_Delete(jroot);
        }
        svc_log("INFO", "DRM scenario start: id=%d", sid);
        scenario_engine_start(&g_scenario, sid);
        return;
    }
    if (strstr(msg->topic, "/drm/scenario/stop")) {
        svc_log("INFO", "DRM scenario stop");
        scenario_engine_stop(&g_scenario);
        return;
    }
    /* Ignore DRM publisher's own messages (scenario progress, state, etc.)
       received back via drm/scenario/# subscription */
    if (strstr(msg->topic, "/drm/")) {
        return;
    }

    /* Parse JSON export request */
    export_request_t req;
    if (parse_export_request((const char *)msg->payload,
                             msg->payloadlen, &req) != 0) {
        svc_log("ERROR", "Failed to parse export request");
        return;
    }

    /* If another export is running, queue the request */
    int expected = 0;
    if (!atomic_compare_exchange_strong(&g_export_running, &expected, 1)) {
        pthread_mutex_lock(&g_queue_mutex);
        if (g_queue_count >= EXPORT_QUEUE_MAX) {
            pthread_mutex_unlock(&g_queue_mutex);
            svc_log("WARN", "Export queue full, rejecting request %s",
                    req.request_id);
            publish_error(mosq, &g_cfg, req.request_id,
                          "export queue is full (max %d)", EXPORT_QUEUE_MAX);
            return;
        }
        g_queue[g_queue_count++] = req;
        int pos = g_queue_count;
        pthread_mutex_unlock(&g_queue_mutex);

        svc_log("INFO", "Export request %s queued (position %d)",
                req.request_id, pos);
        publish_status(mosq, &g_cfg, req.request_id, "queued", 0);
        return;
    }

    /* Launch export in background thread */
    export_worker_ctx_t *ctx = malloc(sizeof(*ctx));
    if (!ctx) {
        svc_log("ERROR", "malloc failed for export worker");
        atomic_store(&g_export_running, 0);
        publish_error(mosq, &g_cfg, req.request_id, "internal error (OOM)");
        return;
    }
    ctx->mosq = mosq;
    ctx->cfg  = g_cfg;
    ctx->req  = req;

    pthread_t tid;
    if (pthread_create(&tid, NULL, export_worker_thread, ctx) != 0) {
        svc_log("ERROR", "pthread_create failed");
        atomic_store(&g_export_running, 0);
        free(ctx);
        publish_error(mosq, &g_cfg, req.request_id, "internal error (thread)");
        return;
    }
    pthread_detach(tid);

    svc_log("INFO", "Export request %s dispatched to background thread",
            req.request_id);
}

/* ------------------------------------------------------------------ */
/*  Print usage                                                        */
/* ------------------------------------------------------------------ */

static void print_usage(const char *progname) {
    printf("Telemetry MQTT Export Service\n\n");
    printf("Usage: %s [options]\n\n", progname);
    printf("Options:\n");
    printf("  --help             Show this help\n");
    printf("  --config <path>    Path to system.yaml config\n\n");
    printf("Environment variables:\n");
    printf("  MQTT_HOST            Broker host (default: localhost)\n");
    printf("  MQTT_PORT            Broker port (default: 1884)\n");
    printf("  MQTT_DEVICE_ID       Device ID for MQTT topics\n");
    printf("  TL_VIDEO_EXPORT_BIN  video_export binary path\n");
    printf("  TL_EXPORT_TMP_DIR    Temp directory for exports\n");
    printf("  TL_DAEMON_SOCKET     Daemon socket path\n\n");
    printf("MQTT topics:\n");
    printf("  telemetry/<device_id>/export/request  - subscribe (incoming)\n");
    printf("  telemetry/<device_id>/export/status   - publish (outgoing)\n");
    printf("  telemetry/<device_id>/export/result   - publish (outgoing)\n");
}

/* ------------------------------------------------------------------ */
/*  Print config                                                       */
/* ------------------------------------------------------------------ */

static void print_config(const mqtt_export_config_t *cfg) {
    svc_log("INFO", "=== Configuration ===");
    svc_log("INFO", "  MQTT broker:    %s:%d", cfg->mqtt_host, cfg->mqtt_port);
    svc_log("INFO", "  Device ID:      %s", cfg->device_id);
    svc_log("INFO", "  Client ID:      %s", cfg->client_id);
    svc_log("INFO", "  video_export:   %s", cfg->video_export_bin);
    svc_log("INFO", "  Tmp dir:        %s", cfg->tmp_dir);
    svc_log("INFO", "  Daemon socket:  %s", cfg->daemon_socket);
    svc_log("INFO", "  Request topic:  telemetry/%s/export/request",
            cfg->device_id);
}

/* ------------------------------------------------------------------ */
/*  main                                                               */
/* ------------------------------------------------------------------ */

int main(int argc, char **argv) {
    /* Parse arguments */
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            print_usage(argv[0]);
            return 0;
        }
        if (strcmp(argv[i], "--config") == 0 && i + 1 < argc) {
            setenv("TL_CONFIG", argv[i + 1], 1);
            i++;
        }
    }

    /* Enable reading /proc/[pid]/io for non-child processes.
       Required for I/O metrics of daemon and other external processes.
       ptrace_scope=1 (Ubuntu default) blocks cross-process /proc/pid/io reads. */
    {
        FILE *f = fopen("/proc/sys/kernel/yama/ptrace_scope", "r");
        if (f) {
            int scope = -1;
            if (fscanf(f, "%d", &scope) == 1 && scope > 0) {
                fclose(f);
                f = fopen("/proc/sys/kernel/yama/ptrace_scope", "w");
                if (f) {
                    fprintf(f, "0\n");
                    fclose(f);
                    fprintf(stderr, "[INFO] Set ptrace_scope=0 for /proc/pid/io access\n");
                } else {
                    fprintf(stderr, "[WARN] Cannot set ptrace_scope=0 (run as root for "
                                    "full I/O metrics): %s\n", strerror(errno));
                }
            } else {
                fclose(f);
            }
        }
    }

    /* Load configuration */
    mqtt_export_config_load(&g_cfg);
    print_config(&g_cfg);

    /* Set up signal handlers for graceful shutdown */
    signal(SIGINT, signal_handler);
    signal(SIGTERM, signal_handler);

    /* Initialize mosquitto library */
    int rc = mosquitto_lib_init();
    if (rc != MOSQ_ERR_SUCCESS) {
        svc_log("ERROR", "mosquitto_lib_init failed: %s",
                mosquitto_strerror(rc));
        return 1;
    }

    /* Create MQTT client */
    struct mosquitto *mosq = mosquitto_new(g_cfg.client_id, true, NULL);
    if (!mosq) {
        svc_log("ERROR", "mosquitto_new failed: out of memory");
        mosquitto_lib_cleanup();
        return 1;
    }

    /* Register callbacks */
    mosquitto_connect_callback_set(mosq, on_connect);
    mosquitto_disconnect_callback_set(mosq, on_disconnect);
    mosquitto_subscribe_callback_set(mosq, on_subscribe);
    mosquitto_message_callback_set(mosq, on_message);

    /* Connect to broker */
    svc_log("INFO", "Connecting to MQTT broker %s:%d ...",
            g_cfg.mqtt_host, g_cfg.mqtt_port);

    rc = mosquitto_connect(mosq, g_cfg.mqtt_host, g_cfg.mqtt_port, 60);
    if (rc != MOSQ_ERR_SUCCESS) {
        svc_log("ERROR", "mosquitto_connect failed: %s",
                mosquitto_strerror(rc));
        mosquitto_destroy(mosq);
        mosquitto_lib_cleanup();
        return 1;
    }

    /* Initialize and start telemetry publisher in a dedicated thread.
     * This prevents blocking IPC calls from stalling the MQTT event loop. */
    telemetry_publisher_init(&g_publisher, mosq,
                             g_cfg.device_id, g_cfg.daemon_socket);
    if (telemetry_publisher_start(&g_publisher) != 0) {
        svc_log("ERROR", "Failed to start telemetry publisher thread");
        mosquitto_destroy(mosq);
        mosquitto_lib_cleanup();
        return 1;
    }
    svc_log("INFO", "Telemetry publisher thread started (daemon: %s)",
            g_cfg.daemon_socket);

    /* Initialize and start DRM publisher thread */
    const char *drm_socket = getenv("DRM_SOCKET");
    if (!drm_socket) drm_socket = "/tmp/drm.sock";

    drm_mqtt_publisher_init(&g_drm_pub, mosq, g_cfg.device_id, drm_socket);
    if (drm_mqtt_publisher_start(&g_drm_pub) != 0) {
        svc_log("WARN", "Failed to start DRM publisher thread (DRM may not be running)");
    } else {
        svc_log("INFO", "DRM publisher thread started (socket: %s)", drm_socket);
    }

    /* Initialize scenario engine */
    scenario_engine_init(&g_scenario, drm_socket, &g_drm_pub);

    /* Configure depth emitter path — auto-resolve from same directory as this binary */
    {
        static char emitter_path_buf[PATH_MAX];
        const char *env = getenv("DEPTH_EMITTER_BIN");
        if (env) {
            snprintf(emitter_path_buf, sizeof(emitter_path_buf), "%s", env);
        } else {
            /* Resolve own binary path via /proc/self/exe, replace basename with emitter_depth */
            ssize_t len = readlink("/proc/self/exe", emitter_path_buf, sizeof(emitter_path_buf) - 1);
            if (len > 0) {
                emitter_path_buf[len] = '\0';
                char *slash = strrchr(emitter_path_buf, '/');
                if (slash)
                    snprintf(slash + 1, sizeof(emitter_path_buf) - (slash + 1 - emitter_path_buf),
                             "emitter_depth");
                else
                    snprintf(emitter_path_buf, sizeof(emitter_path_buf), "emitter_depth");
            } else {
                snprintf(emitter_path_buf, sizeof(emitter_path_buf), "emitter_depth");
            }
        }
        g_scenario.emitter_path = emitter_path_buf;
    }

    /* Configure passenger_counter path — same directory as this binary */
    {
        static char counter_path_buf[PATH_MAX];
        const char *env = getenv("PASSENGER_COUNTER_BIN");
        if (env) {
            snprintf(counter_path_buf, sizeof(counter_path_buf), "%s", env);
        } else {
            ssize_t len = readlink("/proc/self/exe", counter_path_buf, sizeof(counter_path_buf) - 1);
            if (len > 0) {
                counter_path_buf[len] = '\0';
                char *slash = strrchr(counter_path_buf, '/');
                if (slash)
                    snprintf(slash + 1, sizeof(counter_path_buf) - (slash + 1 - counter_path_buf),
                             "passenger_counter");
                else
                    snprintf(counter_path_buf, sizeof(counter_path_buf), "passenger_counter");
            } else {
                snprintf(counter_path_buf, sizeof(counter_path_buf), "passenger_counter");
            }
        }
        g_scenario.counter_path = counter_path_buf;
    }

    /* Configure incident_report path — same directory as this binary */
    {
        static char report_path_buf[PATH_MAX];
        const char *env = getenv("INCIDENT_REPORT_BIN");
        if (env) {
            snprintf(report_path_buf, sizeof(report_path_buf), "%s", env);
        } else {
            ssize_t len = readlink("/proc/self/exe", report_path_buf, sizeof(report_path_buf) - 1);
            if (len > 0) {
                report_path_buf[len] = '\0';
                char *slash = strrchr(report_path_buf, '/');
                if (slash)
                    snprintf(slash + 1, sizeof(report_path_buf) - (slash + 1 - report_path_buf),
                             "incident_report");
                else
                    snprintf(report_path_buf, sizeof(report_path_buf), "incident_report");
            } else {
                snprintf(report_path_buf, sizeof(report_path_buf), "incident_report");
            }
        }
        g_scenario.report_path = report_path_buf;
    }
    svc_log("INFO", "DRM scenario engine initialized (emitter: %s, counter: %s, report: %s)",
            g_scenario.emitter_path, g_scenario.counter_path, g_scenario.report_path);

    /* Main loop — MQTT I/O + scenario ticks */
    svc_log("INFO", "Entering main loop (Ctrl+C to stop)...");

    while (g_running) {
        rc = mosquitto_loop(mosq, 100, 1);
        if (rc != MOSQ_ERR_SUCCESS) {
            if (!g_running) break;
            svc_log("WARN", "mosquitto_loop error: %s, reconnecting...",
                    mosquitto_strerror(rc));
            sleep(5);
            mosquitto_reconnect(mosq);
            continue;
        }
        /* Tick scenario engine (~every 100ms from mosquitto_loop timeout) */
        scenario_engine_tick(&g_scenario);
    }

    /* Cleanup */
    svc_log("INFO", "Shutting down...");
    scenario_engine_stop(&g_scenario);
    svc_log("INFO", "DRM scenario engine stopped");
    drm_mqtt_publisher_stop(&g_drm_pub);
    svc_log("INFO", "DRM publisher stopped");
    telemetry_publisher_stop(&g_publisher);
    svc_log("INFO", "Telemetry publisher stopped");
    mosquitto_disconnect(mosq);
    mosquitto_destroy(mosq);
    mosquitto_lib_cleanup();

    svc_log("INFO", "Done.");
    return 0;
}
