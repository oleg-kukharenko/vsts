// src/c/core/storage_manager.c

#include "storage_manager.h"
#include "superblock.h"
#include "system_log.h"
#include "raw_storage.h"
#include "common.h"
#include "camera_state.h"
#include "storage_common.h"
#include "errors.h"
#include <string.h>
#include <stdio.h> 
#include <stdlib.h>
#include <errno.h>

// Global variables for resource management
static int g_storage_initialized = 0;
static uint32_t g_current_index[MAX_CAMERAS] = {0};
int result;

int storage_manager_init(const char* storage_path) {
    if (!storage_path) {
        log_error("Storage path is NULL");
        return ERROR_INVALID_PARAMETER;
    }
    
    log_info("Initializing integrated storage with path: %s", storage_path);
    
    // Use integrated initialization with index support
    int result = raw_storage_init_integrated(storage_path);
    if (result != SUCCESS) {
        log_error("Failed to initialize integrated raw storage: %d", result);
        return result;
    }
    
    // Reset session counters after successful storage initialization
    raw_storage_reset_session_counters();
    
    // Set initialized flag only after successful initialization
    g_storage_initialized = 1;
    
    // Initialize indices
    for (int i = 0; i < MAX_CAMERAS; i++) {
        g_current_index[i] = 0;
    }
    
    log_info("Integrated storage manager initialized successfully with index support");
    return SUCCESS;
}

int storage_manager_export_video_data(uint32_t camera_id,
                                      uint64_t start_time,
                                      uint64_t end_time,
                                      const char* output_file)
{
    if (!g_storage_initialized) {
        log_debug("SM_EXPORT: storage not initialized (g_storage_initialized=%d)", g_storage_initialized);
        return ERROR_STORAGE_NOT_READY;
    }

    /* Parameter validation */
        /* Parameter validation */
    if (camera_id >= MAX_CAMERAS) {
        log_warn("Export requested for invalid camera_id=%u", camera_id);
        return ERROR_INVALID_CAMERA;
    }

    if (output_file == NULL) {
        log_warn("Export requested with NULL output_file");
        return ERROR_INVALID_PARAMETER;
    }

    if (start_time >= end_time) {
        log_warn("Export requested with invalid time range: start=%llu end=%llu",
                 (unsigned long long)start_time,
                 (unsigned long long)end_time);
        return ERROR_INVALID_PARAMETER;
    }

    /*
     * IMPORTANT:
     *  - time values arrive here already in milliseconds since Unix epoch
     *    (see command_server.c::handle_export_video(), where start_time/end_time
     *    are placed into export_request_t);
     */
    uint64_t start_ms = start_time;
    uint64_t end_ms   = end_time;

    uint8_t codec_type = raw_storage_get_camera_codec((uint8_t)camera_id);
    const char* codec_str = (codec_type == CODEC_H265) ? "H.265" :
                            (codec_type == CODEC_H264) ? "H.264" : "UNKNOWN";

    log_debug("SM_EXPORT: g_storage_initialized=%d camera_id=%u codec=%s start=%llu end=%llu dur=%lld out='%s'",
              g_storage_initialized,
              camera_id,
              codec_str,
              (unsigned long long)start_ms,
              (unsigned long long)end_ms,
              (long long)(end_ms - start_ms),
              output_file);

    log_info("Exporting video for camera %u, codec=%s, time range %lu-%lu ms "
             "to %s (using index)",
             camera_id, codec_str,
             (unsigned long)start_ms, (unsigned long)end_ms,
             output_file);

    errno = 0;
    int result = raw_storage_export_to_file_ex((uint8_t)camera_id,
                                               start_ms,
                                               end_ms,
                                               output_file,
                                               1 /* account_reads */);

    log_debug("SM_EXPORT: raw_storage_export_to_file_ex cam=%u rc=%d errno=%d(%s)",
              camera_id,
              result,
              errno,
              strerror(errno));

    char log_msg[256];
    if (result == SUCCESS) {
        snprintf(log_msg, sizeof(log_msg),
                 "Camera %u: exported video to %s (fast search), time range %lu-%lu ms",
                 camera_id, output_file,
                 (unsigned long)start_ms, (unsigned long)end_ms);
        system_log_add_entry(EVENT_TYPE_STORAGE, camera_id, SEVERITY_INFO, log_msg);
    } else {
        snprintf(log_msg, sizeof(log_msg),
                 "Camera %u: FAILED to export video to %s, rc=%d, time range %lu-%lu ms",
                 camera_id, output_file, result,
                 (unsigned long)start_ms, (unsigned long)end_ms);
        system_log_add_entry(EVENT_TYPE_STORAGE, camera_id, SEVERITY_ERROR, log_msg);
    }

    return result;
}

int storage_manager_export_video_data_ex(uint32_t camera_id,
                                         uint64_t start_time,
                                         uint64_t end_time,
                                         const char* output_file,
                                         int *found_vcl,
                                         int *found_paramsets)
{
    if (!g_storage_initialized) {
        return ERROR_STORAGE_NOT_READY;
    }
    if (camera_id >= MAX_CAMERAS || !output_file || start_time >= end_time) {
        return ERROR_INVALID_PARAMETER;
    }

    int result = raw_storage_export_to_file_ex2((uint8_t)camera_id,
                                                 start_time, end_time,
                                                 output_file,
                                                 1 /* account_reads */,
                                                 found_vcl,
                                                 found_paramsets);

    log_info("SM_EXPORT_EX: cam=%u rc=%d vcl=%d ps=%d range=[%llu..%llu)",
             camera_id, result,
             found_vcl ? *found_vcl : -1,
             found_paramsets ? *found_paramsets : -1,
             (unsigned long long)start_time,
             (unsigned long long)end_time);
    return result;
}

int storage_manager_read_video_data(uint64_t start_time,
                                    uint64_t end_time,
                                    uint32_t camera_id,
                                    uint8_t* buffer,
                                    uint32_t buffer_size,
                                    uint32_t* data_size)
{
    if (!g_storage_initialized) {
        return ERROR_STORAGE_NOT_READY;
    }

    if (camera_id >= MAX_CAMERAS) {
        return ERROR_INVALID_CAMERA;
    }

    if (buffer == NULL || data_size == NULL) {
        return ERROR_INVALID_PARAMETER;
    }

    *data_size = 0;

    video_chunk_header_t* chunks = NULL;
    size_t chunk_count = 0;

    int res = raw_storage_find_video_chunks((uint8_t)camera_id,
                                            start_time,
                                            end_time,
                                            &chunks,
                                            &chunk_count);
    if (res != SUCCESS) {
        return res;
    }

    if (chunk_count == 0 || chunks == NULL) {
        free(chunks);
        return SUCCESS;
    }

    /* calculate required space */
    uint32_t needed = 0;
    for (size_t i = 0; i < chunk_count; i++) {
        if (chunks[i].data_size == 0) continue;
        needed += chunks[i].data_size;
    }

    if (needed > buffer_size) {
        free(chunks);
        return ERROR_BUFFER_TOO_SMALL;
    }

    uint32_t used = 0;
    for (size_t i = 0; i < chunk_count; i++) {
        if (chunks[i].data_size == 0) continue;

        res = raw_storage_read_video_chunk_by_info(&chunks[i],
                                                   buffer + used,
                                                   chunks[i].data_size);
        if (res == SUCCESS) {
            used += chunks[i].data_size;
        }
    }

    *data_size = used;

    if (used > 0) {
        /* THIS WAS MISSING -- account for read operations */
        superblock_add_read_operation((uint8_t)camera_id, used);
    }

    free(chunks);
    return SUCCESS;
}

int storage_manager_write_video_data(uint32_t camera_id, const uint8_t* data, uint32_t size, uint64_t timestamp)
{
    if (!g_storage_initialized) {
        return ERROR_STORAGE_NOT_READY;
    }

    if (!CAMERA_ID_VALID(camera_id)) {
        return ERROR_INVALID_CAMERA;
    }

    if (data == NULL || size == 0) {
        return ERROR_INVALID_PARAMETER;
    }

    const uint32_t cam_num = camera_id + 1;

    /* TEMP DEBUG: print once per 200 chunks per camera */
    static uint32_t s_dbg_mod[MAX_CAMERAS] = {0};
    s_dbg_mod[camera_id]++;
    if ((s_dbg_mod[camera_id] % 200U) == 1U) {
        int annexb = 0;
        if (size >= 4 &&
            data[0] == 0x00 && data[1] == 0x00 &&
            ((data[2] == 0x01) || (data[2] == 0x00 && data[3] == 0x01)))
        {
            annexb = 1;
        }

        log_info("STG: cam%u (cam0=%u) write_video_data size=%u annexb=%d first=%02X %02X %02X %02X ts_in=%llu",
                 cam_num, (unsigned)camera_id, (unsigned)size, annexb,
                 (unsigned)data[0], (unsigned)data[1], (unsigned)data[2], (unsigned)data[3],
                 (unsigned long long)timestamp);
    }

    /* Update camera state */
    int result = camera_state_update(camera_id, CAMERA_STATUS_ACTIVE);
    if (result != SUCCESS) {
        log_warn("Failed to update camera state: %d", result);
    }

    result = camera_state_increment_frames(camera_id);
    if (result != SUCCESS) {
        log_warn("Failed to increment frame counter: %d", result);
    }

    g_current_index[camera_id]++;

    uint64_t current_time = (uint64_t)time(NULL) * 1000;
    uint64_t end_time = current_time + 100;

    result = raw_storage_write_video_chunk(camera_id, data, size, current_time, end_time);

    if (result != SUCCESS) {
        camera_state_increment_errors(camera_id);
        log_error("Failed to write video chunk for cam%u (cam0=%u): %d", cam_num, (unsigned)camera_id, result);
        return result;
    }

    if (g_current_index[camera_id] % 100 == 0) {
        char log_msg[256];
        snprintf(log_msg, sizeof(log_msg),
                 "Camera %u: wrote chunk %u, size %u bytes",
                 camera_id, g_current_index[camera_id], size);
        system_log_add_entry(EVENT_TYPE_CAMERA, camera_id, SEVERITY_INFO, log_msg);
    }

    return SUCCESS;
}

int storage_manager_get_system_status(uint64_t* free_space, uint32_t* active_cameras, uint64_t* total_blocks) {
    if (!free_space || !active_cameras || !total_blocks) {
        return ERROR_INVALID_PARAMETER;
    }
    
    // Use the same implementation as in detailed_status for consistency
    storage_info_t info;
    int result = raw_storage_get_info(&info);
    if (result != SUCCESS) {
        return result;
    }
    
    superblock_t* sb = superblock_get();
    if (!sb) {
        return ERROR_STORAGE_NOT_READY;
    }
    
    *free_space = info.free_size;
    *active_cameras = sb->camera_count;
    *total_blocks = sb->total_sectors;
    
    return SUCCESS;
}

int storage_manager_cleanup()
{
    if (!g_storage_initialized) {
        return SUCCESS;
    }

    system_log_add_entry(EVENT_SYSTEM_SHUTDOWN, 0, SEVERITY_INFO,
                         "Storage manager cleanup started");

    /* Save final statistics/superblock if available */
    superblock_t* sb = superblock_get();
    if (sb) {
        /* superblock_save() may write to disk -- do this BEFORE raw_storage_cleanup() */
        superblock_save();

        /* Then save the index checkpoint, so that it is newer than the
         * superblock. Without it the next start finds the checkpoint older
         * than the last storage update, treats the stop as a power loss and
         * rebuilds the index by scanning the whole video area (minutes on
         * a USB stick, without recording). The recorder threads are already
         * stopped, so the index does not change after this point. */
        int ck = raw_storage_force_index_checkpoint();
        if (ck != SUCCESS) {
            log_warn("Storage manager cleanup: index checkpoint not saved (%d); "
                     "the index will be rebuilt on the next start", ck);
        }
    }

    /* Close raw_storage (fd/mmap/buffers) */
    raw_storage_cleanup();

    /* Reset manager state */
    g_storage_initialized = 0;
    for (int i = 0; i < MAX_CAMERAS; i++) {
        g_current_index[i] = 0;
    }
 
    system_log_add_entry(EVENT_SYSTEM_SHUTDOWN, 0, SEVERITY_INFO,
                         "Storage manager cleanup completed");

    return SUCCESS;
}



// Implementation of storage_manager functions for new data types

int storage_manager_write_audio_data(const uint8_t* data, uint32_t size, uint64_t timestamp) {
    return raw_storage_write_audio_chunk(data, size, timestamp);
}

int storage_manager_write_gps_data(const gps_data_t* gps_data) {
    if (gps_data == NULL) {
        return ERROR_INVALID_PARAMETER;
    }
    
    return raw_storage_write_gps_data(gps_data);
}

int storage_manager_write_sensors_data(const sensors_data_t* sensors_data) {
    if (sensors_data == NULL) {
        return ERROR_INVALID_PARAMETER;
    }
    
     return raw_storage_write_sensors_data(sensors_data);
}

int storage_manager_write_can_data(const can_data_t* can_data) {
    if (!can_data) {
        return ERROR_INVALID_PARAMETER;
    }
    
    return raw_storage_write_can_data(can_data);
}

// Read functions
int storage_manager_read_audio_data(uint64_t start_time, uint64_t end_time,
                                   uint8_t** audio_data, uint32_t* data_size) {
    return raw_storage_read_audio_data(start_time, end_time, audio_data, data_size);
}

int storage_manager_read_gps_data(uint64_t start_time, uint64_t end_time,
                                 gps_data_t** gps_data, uint32_t* record_count) {
    // Direct call
    return raw_storage_read_gps_data(start_time, end_time, gps_data, record_count);
}

int storage_manager_read_sensors_data(uint64_t start_time, uint64_t end_time,
                                     sensors_data_t** sensors_data, uint32_t* record_count) {
    // Direct call
    return raw_storage_read_sensors_data(start_time, end_time, sensors_data, record_count);
}

int storage_manager_read_can_data(uint64_t start_time, uint64_t end_time,
                                 can_data_t** can_data, uint32_t* record_count) {
    // Direct call
    return raw_storage_read_can_data(start_time, end_time, can_data, record_count);
}

int storage_manager_get_detailed_status(uint64_t* free_space, uint32_t* active_cameras, 
                                       uint64_t* total_blocks, uint64_t* write_operations, 
                                       uint64_t* read_operations, uint64_t* error_count) {
    if (!free_space || !active_cameras || !total_blocks || !write_operations || 
        !read_operations || !error_count) {
        return ERROR_INVALID_PARAMETER;
    }
    
    // Get basic storage information
    storage_info_t info;
    int result = raw_storage_get_info(&info);
    if (result != SUCCESS) {
        log_error("Failed to get storage info: %d", result);
        return result;
    }
    
    // Get information from the superblock
    superblock_t* sb = superblock_get();
    if (!sb) {
        log_error("Superblock not available");
        return ERROR_STORAGE_NOT_READY;
    }
    
    // Fill output parameters
    *free_space = info.free_size;
    *active_cameras = sb->camera_count;
    *total_blocks = sb->total_sectors;
    *write_operations = sb->total_data_written / STORAGE_SECTOR_SIZE;
    *read_operations = sb->total_data_read / STORAGE_SECTOR_SIZE;
    *error_count = 0;
    
    // FIX: check for overflow
    if (*free_space > UINT64_MAX / 2) {
        *free_space = UINT64_MAX; // safe maximum value
    }
    
/*    log_debug("Detailed status: free=%lu, cameras=%u, blocks=%lu, writes=%lu, reads=%lu, errors=%lu",
              *free_space, *active_cameras, *total_blocks, *write_operations, 
              *read_operations, *error_count);
*/    
    return SUCCESS;
}

int storage_manager_get_circular_buffer_stats(uint64_t* video_position, uint64_t* audio_position,
                                             uint64_t* gps_index, uint64_t* sensors_index, uint64_t* can_index,
                                             uint64_t* video_wraps, uint64_t* audio_wraps,
                                             uint64_t* gps_wraps, uint64_t* sensors_wraps, uint64_t* can_wraps) {
    return raw_storage_get_circular_buffer_stats(video_position, audio_position, gps_index, sensors_index, can_index,
                                                video_wraps, audio_wraps, gps_wraps, sensors_wraps, can_wraps);
}

int storage_manager_get_storage_stats(uint64_t* total_audio_chunks, uint64_t* audio_data_size,
                                     uint64_t* total_gps_records, uint64_t* total_sensors_records,
                                     uint64_t* total_can_records) {
    if (!total_audio_chunks || !audio_data_size || !total_gps_records || 
        !total_sensors_records || !total_can_records) {
        return ERROR_INVALID_PARAMETER;
    }
    
    // Use raw_storage_get_storage_stats instead of direct access
    return raw_storage_get_storage_stats(total_audio_chunks, audio_data_size,
                                        total_gps_records, total_sensors_records,
                                        total_can_records);
}

int storage_manager_reset_audio_stats(void) {
    return raw_storage_reset_audio_stats();
}

// Function for retrieving index statistics
int storage_manager_get_index_stats(uint32_t* total_entries, uint32_t* entries_per_camera) {
    return get_index_stats(total_entries, entries_per_camera);
}