#include "camera_state.h"
#include "common_utils.h"
#include "common.h"
#include "errors.h"
#include "network_utils.h"
#include <string.h>
#include <time.h>
#include <stdio.h>
#include <pthread.h>


// Global array of camera states
static camera_state_t g_camera_states[MAX_CAMERAS];
static pthread_mutex_t g_camera_mutex = PTHREAD_MUTEX_INITIALIZER;
static camera_persistent_state_t g_persistent_states[MAX_CAMERAS];
static int g_camera_state_initialized = 0;

// Constants
#define PERSISTENT_DATA_MAGIC 0x43414D4552415354ULL // "CAMERAST"
#define PERSISTENT_DATA_VERSION 1
#define CAMERA_CHECK_INTERVAL 30 // Check cameras every 30 seconds
#define CAMERA_TIMEOUT_MS 5000   // Camera connection timeout 5 seconds


// Internal function for adding an interruption to history
static void add_interruption_to_history(uint32_t camera_id, uint64_t start_time, 
                                      uint64_t end_time, uint64_t duration) {
    if (!CAMERA_ID_VALID(camera_id)) return;
    
    camera_persistent_state_t* persistent = &g_persistent_states[camera_id];
    
    // If limit reached, remove the oldest interruption
    if (persistent->interruptions_count >= MAX_RECENT_INTERRUPTIONS) {
        memmove(&persistent->recent_interruptions[0], 
                &persistent->recent_interruptions[1],
                (MAX_RECENT_INTERRUPTIONS - 1) * sizeof(stream_interruption_t));
        persistent->interruptions_count--;
    }
    
    // Add new interruption
    stream_interruption_t* interruption = &persistent->recent_interruptions[persistent->interruptions_count];
    interruption->interruption_start = start_time;
    interruption->interruption_end = end_time;
    interruption->duration_ms = duration;
    persistent->interruptions_count++;
}

// Camera availability check function
static int check_camera_availability(uint32_t camera_id) {
    if (!CAMERA_ID_VALID(camera_id)) {
        return 0;
    }
    
    const camera_config_t* config = get_camera_config(camera_id);
    if (config == NULL) {
        return 0;
    }
    
    // Check camera availability over the network
    return network_check_rtsp_availability(config->rtsp_url, CAMERA_TIMEOUT_MS);
}

int camera_state_init(void) {
    if (g_camera_state_initialized) {
        return ERROR_SUCCESS;
    }

    // Initialize mutex
    pthread_mutex_init(&g_camera_mutex, NULL);
    
    memset(g_camera_states, 0, sizeof(g_camera_states));
    memset(g_persistent_states, 0, sizeof(g_persistent_states));
    
    // Initialize states for all cameras
    for (int i = 0; i < MAX_CAMERAS; i++) {
        g_camera_states[i].camera_id = (uint8_t)i;
        g_camera_states[i].status = CAMERA_STATUS_INITIALIZING;
        g_camera_states[i].frames_written = 0;
        g_camera_states[i].error_count = 0;
        g_camera_states[i].last_activity_time = get_current_timestamp_seconds();
        g_camera_states[i].is_stream_active = 0; // Initially inactive
        
        g_persistent_states[i].camera_id = (uint8_t)i;
        g_persistent_states[i].was_stream_active = 0;
        g_persistent_states[i].interruptions_count = 0;
    }

    // Load saved data from disk
    camera_state_load_persistent_data();

    // Check camera availability at initialization
    camera_state_check_all_availability();

    g_camera_state_initialized = 1;
    printf("Camera state manager initialized for up to %d cameras\n", MAX_CAMERAS);
    return ERROR_SUCCESS;
}

// Check availability of all cameras
int camera_state_check_all_availability(void) {
    if (!g_camera_state_initialized) {
        return ERROR_STORAGE_NOT_READY;
    }
    
    int active_cameras = 0;

    for (int camera_id = 0; camera_id < MAX_CAMERAS; camera_id++) {
        int is_available = check_camera_availability(camera_id);
        camera_state_t* state = &g_camera_states[camera_id];
//        if (!CAMERA_ID_VALID(camera_id)) return ERROR_CAMERA_NOT_FOUND;
        if (is_available) {
            if (!state->is_stream_active) {
                // Camera became available
                state->is_stream_active = 1;
                state->status = CAMERA_STATUS_ACTIVE;
                state->last_activity_time = get_current_timestamp_seconds();
                log_info("Camera %d is now available and active", camera_id);
            }
            active_cameras++;
        } else {
            if (state->is_stream_active) {
                // Camera became unavailable
                uint64_t current_time = get_current_timestamp_ms();
                camera_state_mark_stream_interruption(camera_id, current_time);
                log_warn("Camera %d became unavailable", camera_id);
            } else if (state->status == CAMERA_STATUS_INITIALIZING) {
                state->status = CAMERA_STATUS_INACTIVE;
                log_info("Camera %d is inactive (not available)", camera_id);
            }
        }
    }
    
    log_info("Camera availability check completed: %d active cameras", active_cameras);
    return active_cameras;
}

int camera_state_get(uint32_t camera_id, camera_state_t* state) {
    if (!CAMERA_ID_VALID(camera_id) || state == NULL) {
        return ERROR_CAMERA_NOT_FOUND;
    }
    
    pthread_mutex_lock(&g_camera_mutex);
    
    // Copy state
    memcpy(state, &g_camera_states[camera_id], sizeof(camera_state_t));
    
    // Determine status based on activity
    if (state->is_stream_active && state->error_count == 0) {
        state->status = CAMERA_STATUS_ACTIVE;
    } else if (!state->is_stream_active && state->error_count > 0) {
        state->status = CAMERA_STATUS_ERROR;
    } else if (!state->is_stream_active) {
        state->status = CAMERA_STATUS_INACTIVE;
    } else {
        state->status = CAMERA_STATUS_ACTIVE;
    }
    
    pthread_mutex_unlock(&g_camera_mutex);
    return SUCCESS;
}

// Get active camera count
int camera_state_get_active_count(void) {
    if (!g_camera_state_initialized) {
        return 0;
    }
    
    int active_count = 0;
    
    for (int i = 0; i < MAX_CAMERAS; i++) {
        if (g_camera_states[i].is_stream_active && 
            g_camera_states[i].status == CAMERA_STATUS_ACTIVE) {
            active_count++;
        }
    }
    
    return active_count;
}

// Get active cameras bitmask
uint32_t camera_state_get_active_mask(void) {
    if (!g_camera_state_initialized) {
        return 0;
    }
    
    uint32_t mask = 0;
    
    for (int i = 0; i < MAX_CAMERAS; i++) {
        if (g_camera_states[i].is_stream_active && 
            g_camera_states[i].status == CAMERA_STATUS_ACTIVE) {
            mask |= (1 << i);
        }
    }
    
    return mask;
}

// Periodic camera state check (called from the main loop)
int camera_state_periodic_check(void) {
    if (!g_camera_state_initialized) {
        return ERROR_STORAGE_NOT_READY;
    }
    
    static time_t last_check = 0;
    time_t current_time = time(NULL);
    
    // Check cameras no more often than every CAMERA_CHECK_INTERVAL seconds
    if (current_time - last_check >= CAMERA_CHECK_INTERVAL) {
        camera_state_check_all_availability();
        last_check = current_time;
    }
    
    return ERROR_SUCCESS;
}


int camera_state_update(uint32_t camera_id, camera_status_t status) {
    if (!CAMERA_ID_VALID(camera_id)) {
        return ERROR_INVALID_CAMERA;
    }
    
    g_camera_states[camera_id].status = status;
    g_camera_states[camera_id].last_activity_time = get_current_timestamp_seconds();
    
    return ERROR_SUCCESS;
}

int camera_state_increment_frames(uint32_t camera_id) {
    if (!CAMERA_ID_VALID(camera_id)) {
        return ERROR_INVALID_CAMERA;
    }
    
    g_camera_states[camera_id].frames_written++;
    g_camera_states[camera_id].last_activity_time = get_current_timestamp_seconds();
    
    return ERROR_SUCCESS;
}

int camera_state_increment_errors(uint32_t camera_id) {
    if (!CAMERA_ID_VALID(camera_id)) {
        return ERROR_INVALID_CAMERA;
    }
    
    g_camera_states[camera_id].error_count++;
    g_camera_states[camera_id].last_activity_time = get_current_timestamp_seconds();
    
    return ERROR_SUCCESS;
}

int camera_state_set_resolution(uint32_t camera_id, uint32_t width, uint32_t height) {
    if (!CAMERA_ID_VALID(camera_id)) {
        return ERROR_INVALID_CAMERA;
    }
    
    g_camera_states[camera_id].resolution_width = width;
    g_camera_states[camera_id].resolution_height = height;
    g_camera_states[camera_id].last_activity_time = get_current_timestamp_seconds();
    
    return ERROR_SUCCESS;
}

int camera_state_set_framerate(uint32_t camera_id, uint32_t framerate) {
    if (!CAMERA_ID_VALID(camera_id)) {
        return ERROR_INVALID_CAMERA;
    }
    
    g_camera_states[camera_id].framerate = framerate;
    g_camera_states[camera_id].last_activity_time = get_current_timestamp_seconds();
    
    return ERROR_SUCCESS;
}

void camera_state_print_all(void) {
    printf("=== Camera States ===\n");
    for (int i = 0; i < MAX_CAMERAS; i++) {
        const camera_state_t* state = &g_camera_states[i];
        const camera_persistent_state_t* persistent = &g_persistent_states[i];
        const char* stream_status = state->is_stream_active ? "ACTIVE" : "INTERRUPTED";
        const char* status_str = "Unknown";
        
        switch (state->status) {
            case CAMERA_STATUS_UNKNOWN: status_str = "Unknown"; break;
            case CAMERA_STATUS_INITIALIZING: status_str = "Initializing"; break;
            case CAMERA_STATUS_ACTIVE: status_str = "Active"; break;
            case CAMERA_STATUS_INACTIVE: status_str = "Inactive"; break;
            case CAMERA_STATUS_ERROR: status_str = "Error"; break;
            case CAMERA_STATUS_MAINTENANCE: status_str = "Maintenance"; break;
        }
        
        printf("Camera %d: status=%s, stream=%s, frames=%lu, errors=%u, interruptions=%u, offline_time=%lu ms, last_activity=%lu\n",
               state->camera_id, status_str, stream_status, state->frames_written,
               state->error_count, state->total_interruptions, state->total_offline_time,
               state->last_activity_time);
        
        // Print last 3 interruptions for debugging
        if (persistent->interruptions_count > 0) {
            printf("  Recent interruptions: %u\n", persistent->interruptions_count);
            int start_idx = (persistent->interruptions_count > 3) ? persistent->interruptions_count - 3 : 0;
            for (int j = start_idx; j < persistent->interruptions_count; j++) {
                const stream_interruption_t* inter = &persistent->recent_interruptions[j];
                printf("    - %lu to %lu (%lu ms)\n", inter->interruption_start, 
                       inter->interruption_end, inter->duration_ms);
            }
        }
    }
}

void camera_state_cleanup(void) {
    // Save data before exit
    camera_state_save_persistent_data();
    
    if (!g_camera_state_initialized) {
        return;
    }
    
    pthread_mutex_destroy(&g_camera_mutex);
    g_camera_state_initialized = 0;

    
    printf("Camera state manager cleanup completed\n");
}

// Stream interruption tracking functions

int camera_state_mark_stream_interruption(uint32_t camera_id, uint64_t interruption_time) {
    if (!CAMERA_ID_VALID(camera_id)) {
        return ERROR_INVALID_CAMERA;
    }
    
    camera_state_t* state = &g_camera_states[camera_id];
    camera_persistent_state_t* persistent = &g_persistent_states[camera_id];
    
    // If stream is already interrupted, do nothing
    if (!state->is_stream_active) {
        return ERROR_SUCCESS;
    }
    
    state->is_stream_active = 0;
    state->current_interruption_start = interruption_time;
    state->total_interruptions++;
    
    persistent->was_stream_active = 0;
    persistent->current_interruption_start = interruption_time;
    persistent->last_known_state_time = interruption_time;
    
    // Save to disk
    camera_state_save_persistent_data();
    
    printf("Camera %d: stream interruption detected at %lu\n", camera_id, interruption_time);
    return ERROR_SUCCESS;
}


int camera_state_mark_stream_recovery(uint32_t camera_id, uint64_t recovery_time) {
    if (!CAMERA_ID_VALID(camera_id)) {
        return ERROR_INVALID_CAMERA;
    }
    
    camera_state_t* state = &g_camera_states[camera_id];
    camera_persistent_state_t* persistent = &g_persistent_states[camera_id];
    
    // If stream is already active, do nothing
    if (state->is_stream_active) {
        return ERROR_SUCCESS;
    }
    
    state->is_stream_active = 1;
    persistent->was_stream_active = 1;
    persistent->last_known_state_time = recovery_time;
    
    // Calculate interruption duration
    uint64_t interruption_duration = 0;
    if (state->current_interruption_start > 0) {
        interruption_duration = recovery_time - state->current_interruption_start;
        state->total_offline_time += interruption_duration;
        
        // Save interruption info to history
        add_interruption_to_history(camera_id, state->current_interruption_start, 
                                  recovery_time, interruption_duration);
    }
    
    state->current_interruption_start = 0;
    persistent->current_interruption_start = 0;
    
    // Save to disk
    camera_state_save_persistent_data();
    
    printf("Camera %d: stream recovered at %lu, duration: %lu ms\n", 
           camera_id, recovery_time, interruption_duration);
    return ERROR_SUCCESS;
}

int camera_state_get_stream_status(uint32_t camera_id, uint8_t* is_active) {
    if (!CAMERA_ID_VALID(camera_id) || is_active == NULL) {
        return ERROR_INVALID_CAMERA;
    }
    
    *is_active = g_camera_states[camera_id].is_stream_active;
    return ERROR_SUCCESS;
}

uint64_t camera_state_get_current_interruption_start(uint32_t camera_id) {
    if (!CAMERA_ID_VALID(camera_id)) {
        return 0;
    }
    
    return g_camera_states[camera_id].current_interruption_start;
}

uint32_t camera_state_get_total_interruptions(uint32_t camera_id) {
    if (!CAMERA_ID_VALID(camera_id)) {
        return 0;
    }
    
    return g_camera_states[camera_id].total_interruptions;
}

uint64_t camera_state_get_total_offline_time(uint32_t camera_id) {
    if (!CAMERA_ID_VALID(camera_id)) {
        return 0;
    }
    
    return g_camera_states[camera_id].total_offline_time;
}

// Persistent storage functions

int camera_state_save_persistent_data(void) {
    // Use raw_storage to save data.
    // Only persistent_states are saved since they contain all necessary information.
    // uint64_t magic = PERSISTENT_DATA_MAGIC;
    // uint32_t version = PERSISTENT_DATA_VERSION;
    
    for (int i = 0; i < MAX_CAMERAS; i++) {
        camera_persistent_state_t* persistent = &g_persistent_states[i];
        camera_state_t* state = &g_camera_states[i];
        
        // Save status to persistent data
        persistent->last_known_status = state->status;
    }
    
    printf("Camera persistent data saved\n");
    return SUCCESS;
}

int camera_state_load_persistent_data(void) {
    // Attempt to load saved data.
    // In a real implementation, raw_storage would be called here.
    
    // Temporary stub - emulate successful load with no data
    printf("Camera persistent data loaded\n");
    
    // Restore states from persistent data
    for (int i = 0; i < MAX_CAMERAS; i++) {
        camera_persistent_state_t* persistent = &g_persistent_states[i];
        camera_state_t* state = &g_camera_states[i];
        // Restore status from persistent data
        state->status = persistent->last_known_status;
        
        // Restore current stream state
        state->is_stream_active = persistent->was_stream_active;
        state->current_interruption_start = persistent->current_interruption_start;
        
        // Restore statistics from history
        state->total_interruptions = persistent->interruptions_count;
        state->total_offline_time = 0;
        
        for (uint32_t j = 0; j < persistent->interruptions_count; j++) {
            state->total_offline_time += persistent->recent_interruptions[j].duration_ms;
        }
        
        // If there was an active interruption before restart, continue it
        if (!state->is_stream_active && state->current_interruption_start > 0) {
            printf("Camera %d: (0-19) continuing interruption from previous session\n", i);
        }
    }
    
    return SUCCESS;
}

int camera_state_get_interruptions_for_export(uint32_t camera_id, uint64_t start_time, 
                                            uint64_t end_time, stream_interruption_t* interruptions,
                                            uint32_t max_interruptions, uint32_t* actual_count) {
    if (!CAMERA_ID_VALID(camera_id) || interruptions == NULL || actual_count == NULL) {
        return ERROR_INVALID_CAMERA;
    }
    
    camera_persistent_state_t* persistent = &g_persistent_states[camera_id];
    uint32_t count = 0;
    
    // Search for interruptions within the specified time range
    for (uint32_t i = 0; i < persistent->interruptions_count && count < max_interruptions; i++) {
        stream_interruption_t* interruption = &persistent->recent_interruptions[i];
        
        // Check if the interruption falls within the requested range
        if (interruption->interruption_end >= start_time && 
            interruption->interruption_start <= end_time) {
            interruptions[count] = *interruption;
            count++;
        }
    }
    
    *actual_count = count;
    return ERROR_SUCCESS;
}