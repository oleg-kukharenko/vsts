#ifndef MQTT_TELEMETRY_PUBLISHER_H
#define MQTT_TELEMETRY_PUBLISHER_H

#include <mosquitto.h>
#include <pthread.h>

/* Periodically queries the telemetry daemon via IPC and publishes
 * JSON status/health/telemetry to MQTT topics.
 *
 * Runs in a dedicated thread so that blocking IPC calls do not stall
 * the mosquitto event loop (which would freeze the dashboard). */

typedef struct {
    struct mosquitto *mosq;
    const char *device_id;
    const char *daemon_socket;

    /* Internal: last publish timestamps (ms) */
    uint64_t last_status_ms;
    uint64_t last_health_ms;
    uint64_t last_storage_ms;
    uint64_t last_telemetry_ms;
    uint64_t last_counters_ms;

    /* Thread control */
    pthread_t thread;
    volatile int running;
} telemetry_publisher_t;

/* Initialize publisher state. Does not allocate — caller owns the struct. */
void telemetry_publisher_init(telemetry_publisher_t *pub,
                              struct mosquitto *mosq,
                              const char *device_id,
                              const char *daemon_socket);

/* Start the publisher background thread. Returns 0 on success. */
int telemetry_publisher_start(telemetry_publisher_t *pub);

/* Stop the publisher thread (blocks until joined). */
void telemetry_publisher_stop(telemetry_publisher_t *pub);

#endif /* MQTT_TELEMETRY_PUBLISHER_H */
