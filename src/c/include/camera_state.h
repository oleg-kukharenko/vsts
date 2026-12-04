#ifndef TELEMETRY_POC_CAMERA_STATE_H
#define TELEMETRY_POC_CAMERA_STATE_H

#include <stdint.h>
#include "common.h"
#include "errors.h"


// Camera health states
typedef enum {
    CAMERA_HEALTHY = 0,
    CAMERA_FAULTY = 1,
    CAMERA_OFFLINE = 2
} camera_health_status_t;

// Stream interruption tracking structure (persisted to disk)
typedef struct {
    uint64_t interruption_start;  // Interruption start time (Unix timestamp in ms)
    uint64_t interruption_end;    // Recovery time (0 if not yet recovered)
    uint64_t duration_ms;         // Interruption duration
} stream_interruption_t;


// Disk-persistent structure (crash-resilient)
typedef struct {
    uint32_t camera_id;
    uint64_t last_known_state_time;     // Last known state time
    uint8_t was_stream_active;          // Whether stream was active last time
    uint64_t current_interruption_start; // Current interruption (if any)
     camera_status_t last_known_status;  // Last known status
    stream_interruption_t recent_interruptions[MAX_RECENT_INTERRUPTIONS]; // Recent interruptions
    uint32_t interruptions_count;
} camera_persistent_state_t;

// Camera state management functions
int camera_state_init(void);
int camera_state_get(uint32_t camera_id, camera_state_t* state);
int camera_state_update(uint32_t camera_id, camera_status_t status);
int camera_state_increment_frames(uint32_t camera_id);
int camera_state_increment_errors(uint32_t camera_id);
int camera_state_set_resolution(uint32_t camera_id, uint32_t width, uint32_t height);
int camera_state_set_framerate(uint32_t camera_id, uint32_t framerate);
void camera_state_print_all(void);
void camera_state_cleanup(void);
int camera_state_periodic_check(void);
int camera_state_check_all_availability(void);
int camera_state_get_active_count(void);
uint32_t camera_state_get_active_mask(void);


// Stream interruption functions
int camera_state_mark_stream_interruption(uint32_t camera_id, uint64_t interruption_time);
int camera_state_mark_stream_recovery(uint32_t camera_id, uint64_t recovery_time);
int camera_state_get_stream_status(uint32_t camera_id, uint8_t* is_active);
uint64_t camera_state_get_current_interruption_start(uint32_t camera_id);
uint32_t camera_state_get_total_interruptions(uint32_t camera_id);
uint64_t camera_state_get_total_offline_time(uint32_t camera_id);

// Functions for persisting/restoring state to/from disk
int camera_state_save_persistent_data(void);
int camera_state_load_persistent_data(void);
int camera_state_get_interruptions_for_export(uint32_t camera_id, uint64_t start_time, 
                                            uint64_t end_time, stream_interruption_t* interruptions,
                                            uint32_t max_interruptions, uint32_t* actual_count);

#endif // TELEMETRY_POC_CAMERA_STATE_H