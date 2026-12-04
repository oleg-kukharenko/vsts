/*
 * drm_mqtt_publisher.h — DRM→MQTT bridge
 *
 * Background thread polls DRM manager via IPC and publishes
 * state/processes/log to MQTT topics (QoS 1).
 */
#ifndef DRM_MQTT_PUBLISHER_H
#define DRM_MQTT_PUBLISHER_H

#include <mosquitto.h>
#include <pthread.h>
#include <stdint.h>

typedef struct {
    struct mosquitto *mosq;
    const char *device_id;
    const char *drm_socket;   /* DRM manager socket path */

    /* Internal timestamps */
    uint64_t last_state_ms;
    uint64_t last_processes_ms;

    /* Thread control */
    pthread_t thread;
    volatile int running;
} drm_mqtt_publisher_t;

/* Initialize publisher (does not allocate — caller owns the struct). */
void drm_mqtt_publisher_init(drm_mqtt_publisher_t *pub,
                              struct mosquitto *mosq,
                              const char *device_id,
                              const char *drm_socket);

/* Start background thread. Returns 0 on success. */
int drm_mqtt_publisher_start(drm_mqtt_publisher_t *pub);

/* Stop and join thread. */
void drm_mqtt_publisher_stop(drm_mqtt_publisher_t *pub);

/* Publish a log entry (can be called from any thread — mosquitto_publish is thread-safe). */
void drm_mqtt_publish_log(drm_mqtt_publisher_t *pub,
                           const char *message);

/* Publish scenario status. accident_triggered: 1 if event recorder fired. */
void drm_mqtt_publish_scenario(drm_mqtt_publisher_t *pub,
                                int scenario_id, const char *name,
                                int elapsed_sec, int total_sec, int running,
                                int accident_triggered);

/* ── Direct cache updates (bypass DRM Manager IPC) ──────────────────
   Used by the scenario engine when DRM Manager is not running.
   Thread-safe for small atomic writes. */

/* Set simulated process priority directly in the publisher cache. */
void drm_mqtt_publisher_set_sim_priority(drm_mqtt_publisher_t *pub,
                                          const char *name, uint8_t prio);

/* Force bus context fields (doors, motion, speed, etc.) */
void drm_mqtt_publisher_force_context(drm_mqtt_publisher_t *pub,
                                       uint8_t doors, uint8_t motion,
                                       float speed, uint8_t at_stop,
                                       float accel_g);

/* Trigger an incident directly in the cached state. */
void drm_mqtt_publisher_trigger_incident(drm_mqtt_publisher_t *pub,
                                          uint8_t severity);

/* Resolve the active incident in the cached state. */
void drm_mqtt_publisher_resolve_incident(drm_mqtt_publisher_t *pub);

/* Publish zeroed counting/state to reset dashboard counters. */
void drm_mqtt_publish_counting_reset(drm_mqtt_publisher_t *pub);

#endif /* DRM_MQTT_PUBLISHER_H */
