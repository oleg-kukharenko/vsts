/*
 * drm_scenario_engine.h — Automated DRM scenario player
 *
 * Four 20-minute scenarios that simulate bus context changes:
 *   1. City Route — typical bus route with stops, doors, braking
 *   2. Incident at Stop — stress-test incidents (sev 2-4)
 *   3. Rush Hour — frequent stops, high load
 *   4. Road Accident — collision trigger, event recorder, DRM processes
 *
 * tick() is called from the main loop every 500ms.
 * Each event sends DRM IPC commands and publishes MQTT log.
 */
#ifndef DRM_SCENARIO_ENGINE_H
#define DRM_SCENARIO_ENGINE_H

#include <stdint.h>
#include <sys/types.h>

/* Forward declaration — we use the publisher for log/scenario MQTT messages */
struct drm_mqtt_publisher_t_tag;
typedef struct drm_mqtt_publisher_t_tag drm_mqtt_pub_fwd_t;

typedef struct {
    int scenario_id;           /* 0=none, 1-4 */
    uint64_t start_ms;         /* monotonic start time */
    int running;
    int next_event_idx;        /* index of next event to fire */

    const char *drm_socket;    /* DRM manager socket path */
    const char *daemon_socket; /* telemetry daemon socket path (for event trigger IPC) */
    void *mqtt_pub;            /* drm_mqtt_publisher_t* for log publishing */
    uint64_t last_progress_ms; /* throttle scenario progress publish */

    /* Smooth speed interpolation */
    float current_speed;       /* current interpolated speed (km/h) */
    float target_speed;        /* target speed from last event */
    float current_accel;       /* longitudinal acceleration (m/s²) */
    float prev_speed;          /* previous tick speed for accel computation */
    uint8_t current_motion;    /* 0=stop, 1=moving, 2=braking */
    uint8_t current_doors;     /* cached doors state */
    uint8_t current_at_stop;   /* cached at_stop */

    /* Collision/spike override: injected via EVT_CONTEXT accel_g > 0.8 */
    float accel_override_g;    /* decays to 0 over a few ticks */
    uint64_t accel_override_until_ms; /* monotonic ms when the override is cleared */
    int   accident_triggered;  /* 1 = accident event recorder trigger fired */

    /* Auto-managed pose priority (activates when moving + doors closed) */
    int pose_active;           /* 1 = pose running (MEDIUM) */
    int incident_active;       /* 1 = incident analysis in progress */

    /* Depth emitter lifecycle management */
    pid_t depth_emitter_pid;   /* PID of spawned emitter_depth (0 = none) */
    const char *emitter_path;  /* path to emitter_depth binary */

    /* Passenger counter lifecycle management */
    pid_t counter_pid;         /* PID of spawned passenger_counter (0 = none) */
    const char *counter_path;  /* path to passenger_counter binary */

    /* Incident report process lifecycle */
    pid_t incident_report_pid; /* PID of spawned incident_report (0 = none) */
    const char *report_path;   /* path to incident_report binary */
    int report_spawned;        /* 1 = already spawned for this scenario */
    uint64_t report_spawn_at_ms; /* monotonic ms to spawn the report (0 = not scheduled) */
    uint64_t last_tick_ms;       /* monotonic ms of the previous tick (speed integration) */
} drm_scenario_engine_t;

/* Initialize (does not start anything). */
void scenario_engine_init(drm_scenario_engine_t *eng,
                           const char *drm_socket,
                           void *mqtt_pub);

/* Start a scenario (1-4). Stops any running scenario first. */
void scenario_engine_start(drm_scenario_engine_t *eng, int scenario_id);

/* Stop the running scenario and reset context to default. */
void scenario_engine_stop(drm_scenario_engine_t *eng);

/* Stop with control over context file: remove_context=1 deletes bus context
   (emitter returns to free-running), =0 keeps it (for seamless scenario switch). */
void scenario_engine_stop_ex(drm_scenario_engine_t *eng, int remove_context);

/* Tick — call every 500ms. Fires events whose time has arrived. */
void scenario_engine_tick(drm_scenario_engine_t *eng);

/* Get scenario name by ID (1-4). Returns "" for invalid. */
const char *scenario_engine_name(int scenario_id);

#endif /* DRM_SCENARIO_ENGINE_H */
