/*
 * mqtt_export_handler.h — MQTT video export request handler
 *
 * Parses JSON export requests, calls video_export CLI,
 * uploads result via SCP, publishes status/result via MQTT.
 */

#ifndef MQTT_EXPORT_HANDLER_H
#define MQTT_EXPORT_HANDLER_H

#include <stdint.h>
#include <mosquitto.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ------------------------------------------------------------------ */
/*  Configuration                                                      */
/* ------------------------------------------------------------------ */

typedef struct {
    char mqtt_host[256];
    int  mqtt_port;
    char device_id[64];
    char client_id[128];
    char video_export_bin[256];
    char tmp_dir[256];
    char daemon_socket[256];
} mqtt_export_config_t;

/* Load config from environment variables (with defaults). */
void mqtt_export_config_load(mqtt_export_config_t *cfg);

/* ------------------------------------------------------------------ */
/*  Upload target                                                      */
/* ------------------------------------------------------------------ */

typedef struct {
    char method[16];   /* "scp" */
    char host[256];
    char user[64];
    char path[512];
    char key[256];     /* SSH key path, empty = default */
} upload_config_t;

/* ------------------------------------------------------------------ */
/*  Export request (parsed from JSON)                                   */
/* ------------------------------------------------------------------ */

typedef struct {
    char     request_id[64];
    int      camera_id;        /* 0-based */
    uint64_t start_ms;
    uint64_t end_ms;
    char     codec[8];         /* "h265" / "h264" */
    int      crf;              /* 0-51, default 36 */
    char     output_prefix[32]; /* e.g. "incident_cam", default "cam" */
    uint32_t incident_time;     /* Unix epoch seconds of incident (for filename), 0 = use now */
    upload_config_t upload;
} export_request_t;

/* ------------------------------------------------------------------ */
/*  Handler API                                                        */
/* ------------------------------------------------------------------ */

/*
 * Parse a JSON export request message.
 * Returns 0 on success, -1 on parse error.
 */
int parse_export_request(const char *json, int json_len,
                         export_request_t *req);

/*
 * Handle a complete export request:
 *   1. publish "accepted"
 *   2. call video_export CLI
 *   3. publish "uploading"
 *   4. SCP upload
 *   5. publish "completed" or "error"
 *
 * Synchronous — blocks until done.
 * Returns 0 on success, -1 on error.
 */
int handle_export_request(struct mosquitto *mosq,
                          const mqtt_export_config_t *cfg,
                          const export_request_t *req);

/* ------------------------------------------------------------------ */
/*  MQTT publish helpers                                               */
/* ------------------------------------------------------------------ */

void publish_status(struct mosquitto *mosq,
                    const mqtt_export_config_t *cfg,
                    const char *request_id,
                    const char *status,
                    int progress_pct);

void publish_error(struct mosquitto *mosq,
                   const mqtt_export_config_t *cfg,
                   const char *request_id,
                   const char *fmt, ...);

void publish_result(struct mosquitto *mosq,
                    const mqtt_export_config_t *cfg,
                    const char *request_id,
                    const char *file_name,
                    int64_t file_size,
                    double duration_sec,
                    double export_time_sec,
                    const char *remote_path);

/* ------------------------------------------------------------------ */
/*  SCP upload (PoC: via system("scp ..."))                            */
/* ------------------------------------------------------------------ */

int upload_file_scp(const char *local_path,
                    const upload_config_t *up);

#ifdef __cplusplus
}
#endif

#endif /* MQTT_EXPORT_HANDLER_H */
