#ifndef EVENT_RECORDER_H
#define EVENT_RECORDER_H

#include "common.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Event Recorder — high-frequency ring buffer for incident capture.
 *
 * Architecture:
 *   - 10 Hz ring buffer in RAM (speed + accel + gyro), 32 bytes/sample
 *   - Multiple trigger conditions evaluated every sample
 *   - On trigger: freeze pre-trigger data, record post-trigger, flush to disk
 *   - Storage: dedicated event area, up to EVENT_MAX_BLOCKS events
 *
 * Data flow:
 *   CAN reader  -> event_recorder_feed_speed()   (10 Hz)
 *   Sensor proc -> event_recorder_feed_imu()     (10 Hz, accel + gyro)
 *   IPC command -> event_recorder_manual_trigger()
 */

/* Trigger thresholds (configurable via system.yaml) */
typedef struct {
    float brake_g;           /* hard braking threshold (default 0.6g = 5.9 m/s^2) */
    float collision_g;       /* collision threshold (default 1.0g = 9.8 m/s^2) */
    float accel_g;           /* hard acceleration threshold (default 0.6g) */
    float rollover_deg;      /* roll angle threshold (default 30 degrees) */
    int   debounce_ms;       /* min time between triggers (default 30000 ms) */
    int   enabled;           /* 0=disabled, 1=enabled */
} event_recorder_config_t;

/*
 * Initialize event recorder. Must be called once from main thread.
 * Returns 0 on success, -1 on error.
 */
int event_recorder_init(const event_recorder_config_t *cfg);

/*
 * Feed current vehicle speed from CAN reader (called at CAN frame rate).
 * Thread-safe.
 */
void event_recorder_feed_speed(uint32_t timestamp_ms, float speed_mph);

/*
 * Feed IMU data from sensor processing (accel + gyro).
 * This is the main sample insertion point — called at EVENT_SAMPLE_RATE_HZ.
 * Also evaluates trigger conditions.
 * Thread-safe.
 */
void event_recorder_feed_imu(uint32_t timestamp_ms,
                             float accel_x, float accel_y, float accel_z,
                             float gyro_x, float gyro_y, float gyro_z);

/*
 * Manual trigger (driver button / IPC command).
 * Thread-safe.
 */
void event_recorder_manual_trigger(void);

/*
 * Stop and clean up.
 */
void event_recorder_stop(void);

/*
 * Get number of recorded events in storage.
 */
int event_recorder_get_event_count(void);

/*
 * Read event block N (0-based) from storage into caller buffer.
 * header: filled with event header
 * samples: must point to buffer of at least EVENT_TOTAL_SAMPLES elements
 * actual_samples: filled with actual sample count (pre + post)
 * Returns 0 on success, -1 on error.
 */
int event_recorder_read_event(int index,
                              event_block_header_t *header,
                              event_sample_t *samples,
                              int *actual_samples);

#ifdef __cplusplus
}
#endif

#endif /* EVENT_RECORDER_H */
