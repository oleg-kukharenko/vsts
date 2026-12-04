#ifndef EXPORT_MANAGER_H
#define EXPORT_MANAGER_H

#include "common.h"
#include "errors.h"
#include <stdint.h>
#include <stdbool.h>
#include <pthread.h>

// Export progress tracking structure
typedef struct {
    uint32_t percent;
    char status_message[256];
    time_t last_update;
} export_progress_t;

// Export request structure
typedef struct {
    uint64_t start_time;    // milliseconds since Unix epoch
    uint64_t end_time;      // milliseconds since Unix epoch
    uint32_t camera_mask;
    uint8_t include_audio;
    uint8_t include_gps;
    uint8_t include_sensors;
    uint8_t include_can;
    uint8_t skip_sidecars;  // skip timecodes/audio_gaps sidecar generation (fast path)
    const char* output_path;
} export_request_t;

// Initialization and cleanup
int export_manager_init(void);
int export_manager_cleanup(void);

// Core export functions
int export_manager_create_video_with_audio(const export_request_t* request);
int export_manager_create_data_export(const export_request_t* request, const char* format);
int export_manager_create_combined_export(const export_request_t* request);

// Progress management
int export_manager_get_export_progress(uint32_t* progress_percent, char* status_message, size_t status_size);

#endif // EXPORT_MANAGER_H