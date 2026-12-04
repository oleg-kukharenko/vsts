#ifndef DATA_SYNCHRONIZER_H
#define DATA_SYNCHRONIZER_H

#include "common.h"
#include "errors.h"
#include <stdint.h>
#include <stdbool.h>
#include <pthread.h>

// Synchronization constants
#define MAX_TIME_DRIFT_MS 1000      // Maximum allowed time drift (1 sec)
#define SYNC_BUFFER_SIZE 16384      // Buffer size per data type (increased x2 to reduce drops)
#define SYNC_WINDOW_MS 100          // Synchronization window (ms)
#define MAX_TIMESTAMP_DIFF_MS 100  // 100ms in nanoseconds

// Synchronized data block structure
typedef struct {
    uint64_t base_timestamp;        // Base timestamp
    uint32_t camera_id;             // Camera ID (for video)
    uint8_t* video_data;            // Video data
    uint32_t video_size;
    uint8_t* audio_data;            // Audio data
    uint32_t audio_size;
    gps_data_t gps_data;            // GPS data
    sensors_data_t sensors_data;    // Sensor data
    can_data_t can_data;            // CAN data
    uint8_t data_present;           // Bitmask of present data types
} synchronized_data_t;

// Pre-synchronization data buffering structure
typedef struct {
    uint64_t timestamp;
    uint8_t* data;
    uint32_t size;
    uint32_t camera_id;  // For video data
} data_buffer_t;

// Synchronizer context structure
typedef struct {
    // Buffers for different data types
    data_buffer_t video_buffers[MAX_CAMERAS][SYNC_BUFFER_SIZE];
    data_buffer_t audio_buffer[SYNC_BUFFER_SIZE];
    data_buffer_t gps_buffer[SYNC_BUFFER_SIZE];
    data_buffer_t sensors_buffer[SYNC_BUFFER_SIZE];
    data_buffer_t can_buffer[SYNC_BUFFER_SIZE];
    
    // Buffer indexes
    uint32_t video_write_index[MAX_CAMERAS];
    uint32_t video_read_index[MAX_CAMERAS];
    uint32_t audio_write_index;
    uint32_t audio_read_index;
    uint32_t gps_write_index;
    uint32_t gps_read_index;
    uint32_t sensors_write_index;
    uint32_t sensors_read_index;
    uint32_t can_write_index;
    uint32_t can_read_index;
    
    // Statistics and state
    uint64_t time_reference;        // System reference time
    int64_t time_offsets[5];        // Offsets for different data types
    uint32_t sync_errors;
    uint32_t successful_syncs;
    
    // Thread safety
    pthread_mutex_t mutex;
    pthread_cond_t data_ready;
    bool initialized;
    
    // Calibration
    bool calibration_done;
    uint64_t calibration_start;
    uint32_t calibration_samples;
} data_synchronizer_t;

// Initialization/cleanup
int data_synchronizer_init(void);
int data_synchronizer_cleanup(void);
int data_synchronizer_process(void);

// Core synchronized write functions
int data_synchronizer_write_video(uint32_t camera_id, const uint8_t* data, 
                                 uint32_t size, uint64_t timestamp);
int data_synchronizer_write_audio(const uint8_t* data, uint32_t size, 
                                 uint64_t timestamp);
int data_synchronizer_write_gps(const gps_data_t* gps_data);
int data_synchronizer_write_sensors(const sensors_data_t* sensors_data);
int data_synchronizer_write_can(const can_data_t* can_data);

// Helper functions
uint64_t data_synchronizer_get_current_time(void);
int data_synchronizer_get_video_counters(uint64_t *enqueued_total,
                                          uint64_t *dequeued_total,
                                          uint64_t *dropped_overflow_total);

// Multithreaded processing: processes only cameras [cam_start..cam_end)
// Used for parallel video writing with multiple threads
int data_synchronizer_process_video_range(int cam_start, int cam_end);

// Process only telemetry (audio/gps/sensors/can) without video
int data_synchronizer_process_telemetry(void);

#endif // DATA_SYNCHRONIZER_H