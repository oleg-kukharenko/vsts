#ifndef CAMERA_CAPTURE_H
#define CAMERA_CAPTURE_H

#include "common.h"
#include "errors.h"
#include <stdint.h>
#include <stdbool.h>

// Camera capture context structure
typedef struct camera_capture_context_s camera_capture_context_t;

// Initialization and cleanup
int camera_capture_init(void);
int camera_capture_cleanup(void);

// Capture management for a specific camera
int camera_capture_start(uint8_t camera_id);
int camera_capture_stop(uint8_t camera_id);
bool camera_capture_is_running(uint8_t camera_id);

// Check camera availability
bool camera_capture_check_availability(uint8_t camera_id);

// Main frame processing loop (called in a separate thread)
void* camera_capture_loop(void* arg);

// Get list of active cameras
int camera_capture_get_active_cameras(uint8_t* active_cameras, uint32_t* count);

int camera_capture_start_monitoring_thread(void);
void camera_capture_stop_monitoring_thread(void);

#endif // CAMERA_CAPTURE_H