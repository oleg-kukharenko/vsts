#ifndef TELEMETRY_POC_STORAGE_MANAGER_H
#define TELEMETRY_POC_STORAGE_MANAGER_H

#include "common.h"
#include "errors.h"
#include <stdint.h>

// Storage manager - main interface for the storage system
int storage_manager_init(const char* storage_path);
int storage_manager_write_video_data(uint32_t camera_id, const uint8_t* data, uint32_t size, uint64_t timestamp);
int storage_manager_read_video_data(uint64_t start_time, uint64_t end_time, uint32_t camera_id, 
                                             uint8_t* buffer, uint32_t buffer_size, uint32_t* data_size);
int storage_manager_get_system_status(uint64_t* free_space, uint32_t* active_cameras, uint64_t* total_blocks);
int storage_manager_export_video_data(uint32_t camera_id, uint64_t start_time, uint64_t end_time, const char* output_file);
int storage_manager_export_video_data_ex(uint32_t camera_id, uint64_t start_time, uint64_t end_time,
                                         const char* output_file, int *found_vcl, int *found_paramsets);
int storage_manager_get_index_info(uint32_t camera_id, uint32_t* current_index);
int storage_manager_cleanup();

// New functions for extended functionality
int storage_manager_init_ex(const char* storage_path, uint32_t max_cameras, uint32_t buffer_size);
int storage_manager_write_video_data_ex(uint32_t camera_id, const uint8_t* data, uint32_t size, 
                                      uint64_t start_timestamp, uint64_t end_timestamp, uint8_t codec_type);
int storage_manager_register_camera(uint32_t camera_id, uint8_t codec_type);
int storage_manager_unregister_camera(uint32_t camera_id);
int storage_manager_set_camera_codec(uint32_t camera_id, uint8_t codec_type);
int storage_manager_get_detailed_status(uint64_t* free_space, uint32_t* active_cameras, 
                                       uint64_t* total_blocks, uint64_t* write_operations, 
                                       uint64_t* read_operations, uint64_t* error_count);
int storage_manager_emergency_shutdown(void);
int storage_manager_health_check(void);


// New functions for additional data handling
int storage_manager_write_audio_data(const uint8_t* data, uint32_t size, uint64_t timestamp);
int storage_manager_write_gps_data(const gps_data_t* gps_data);
int storage_manager_write_sensors_data(const sensors_data_t* sensors_data);
int storage_manager_write_can_data(const can_data_t* can_data);
int storage_manager_get_detailed_status(uint64_t* free_space, uint32_t* active_cameras, 
                                       uint64_t* total_blocks, uint64_t* write_operations, 
                                       uint64_t* read_operations, uint64_t* error_count);

// Additional data read functions
int storage_manager_read_audio_data(uint64_t start_time, uint64_t end_time,
                                   uint8_t** audio_data, uint32_t* data_size);
int storage_manager_read_gps_data(uint64_t start_time, uint64_t end_time,
                                 gps_data_t** gps_data, uint32_t* record_count);
int storage_manager_read_sensors_data(uint64_t start_time, uint64_t end_time,
                                     sensors_data_t** sensors_data, uint32_t* record_count);
int storage_manager_read_can_data(uint64_t start_time, uint64_t end_time,
                                 can_data_t** can_data, uint32_t* record_count);

// Combined export functions
int storage_manager_export_combined_data(uint64_t start_time, uint64_t end_time,
                                        uint32_t camera_mask,
                                        uint8_t include_audio,
                                        uint8_t include_gps,
                                        uint8_t include_sensors,
                                        uint8_t include_can,
                                        const char* output_path);

int storage_manager_get_circular_buffer_stats(uint64_t* video_position, uint64_t* audio_position,
                                             uint64_t* gps_index, uint64_t* sensors_index, uint64_t* can_index,
                                             uint64_t* video_wraps, uint64_t* audio_wraps,
                                             uint64_t* gps_wraps, uint64_t* sensors_wraps, uint64_t* can_wraps);

int storage_manager_get_storage_stats(uint64_t* total_audio_chunks, uint64_t* audio_data_size,
                                     uint64_t* total_gps_records, uint64_t* total_sensors_records,
                                     uint64_t* total_can_records);

int storage_manager_reset_audio_stats(void);

// Get index statistics
int storage_manager_get_index_stats(uint32_t* total_entries, uint32_t* entries_per_camera);

#endif // TELEMETRY_POC_STORAGE_MANAGER_H