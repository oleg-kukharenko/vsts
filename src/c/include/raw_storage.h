#ifndef RAW_STORAGE_H
#define RAW_STORAGE_H

#include <stdint.h>
#include <stddef.h>
#include <pthread.h>
#include "superblock.h" 
#include "common.h"

/* ================= Timeline stream IDs =================
 * Video: 0..MAX_CAMERAS-1 corresponds to camera_id=1..MAX_CAMERAS (camera_id-1)
 * Extra streams: right after video.
 *
 * IMPORTANT: some code paths historically use TIMELINE_STREAM_AUDIO()
 * (with parentheses). To avoid "called object is not a function",
 * both *_ID (value) and *_() (wrapper) are provided.
 */


extern int storage_fd;
extern pthread_mutex_t storage_mutex;

typedef struct video_chunk_item_s
{
    const uint8_t *data;
    uint32_t size;
    uint64_t start_ts_ms;
    uint64_t end_ts_ms;
} video_chunk_item_t;

typedef struct audio_chunk_item_s
{
    const uint8_t *data;
    uint32_t size;
    uint64_t ts_ms;
} audio_chunk_item_t;

typedef struct timeline_info_s
{
    uint64_t base_time_ms;
    uint64_t total_slots;
    uint32_t slot_ms;
    uint16_t streams_total;
    uint16_t reserved;
    uint64_t write_slot;
    uint64_t epoch; /* same as in header */
    uint64_t last_data_ts_ms; /* actual timestamp of last written data (max across all cameras) */
} timeline_info_t;

/* Mark timeline for a stream on [start_ms..end_ms]. state: 0..3 */
int raw_storage_timeline_mark(uint16_t stream_id, uint64_t start_ms, uint64_t end_ms, uint8_t state);
int raw_storage_timeline_get_info(timeline_info_t* out);
int timeline_telemetry_heartbeat(uint64_t now_ms);
int raw_storage_timeline_quick_check(void);
void raw_storage_timeline_heartbeat_tick(uint64_t now_ms); // Wrapper for main
// RAW storage initialization
int raw_storage_init(const char* device_path);

// Follow the storage device across USB re-enumeration (sda -> sdb): reopen the
// udev symlink and dup2 it over storage_fd. Call periodically from the main loop.
int raw_storage_check_device(void);
// 1 while the storage device is gone or not yet re-attached.
int raw_storage_device_lost(void);

// Storage deinitialization
void raw_storage_cleanup();

// Write video chunk
int raw_storage_write_video_chunk(uint8_t camera_id, const uint8_t *data, 
                                 size_t size, uint64_t start_timestamp, 
                                 uint64_t end_timestamp);

// Read video chunk
int raw_storage_read_video_chunk(uint8_t camera_id, uint64_t timestamp, 
                                uint8_t *buffer, size_t buffer_size,
                                size_t *bytes_read);

// Read video chunks within a time range
int raw_storage_read_video_chunks(uint8_t camera_id, uint64_t start_time, 
                                 uint64_t end_time, uint8_t **buffers, 
                                 size_t *sizes, size_t max_chunks);

// Get storage information
int raw_storage_get_info(storage_info_t *info);

// Data write counters implementation
int raw_storage_get_data_counters(data_counters_t *counters);
void raw_storage_reset_session_counters(void);

// Index management
int raw_storage_force_index_checkpoint(void);   // Force checkpoint save
void raw_storage_print_index_stats(void);       // Index state diagnostics

// Storage health check
int raw_storage_health_check();            // last result of the periodic check
void raw_storage_health_check_refresh(void); // runs the check every 30 s (storage sync thread)

// Storage recovery after failure
int raw_storage_recover();

// Periodic dirty superblock flush to disk (call from main loop)
int raw_storage_periodic_flush(void);

// Periodic data and superblock sync
int raw_storage_periodic_sync(void);

// Clear camera data
int raw_storage_clear_camera_data(uint8_t camera_id);

// Get list of available chunks for a camera
int raw_storage_get_available_chunks(uint8_t camera_id, uint64_t *timestamps, 
                                    size_t max_timestamps);

// Linear chunk search (fallback, used when index has issues)
int find_video_chunks_linear(uint8_t camera_id,
                             uint64_t start_time,
                             uint64_t end_time,
                             video_chunk_header_t **chunks,
                             uint32_t *chunk_count);

// Set codec for a camera
int raw_storage_set_camera_codec(uint8_t camera_id, uint8_t codec_type);

// Get codec for a camera
uint8_t raw_storage_get_camera_codec(uint8_t camera_id);

// Get usage statistics for a camera
int raw_storage_get_camera_stats(uint8_t camera_id, uint64_t *data_written, 
                                uint64_t *chunks_written);

// Format storage
int raw_storage_format(const char* device_path, uint64_t total_sectors,
                       uint32_t sector_size);

// Data integrity verification
int raw_storage_verify_data_integrity();

// Storage optimization
int raw_storage_optimize();

// Metadata backup
int raw_storage_backup_metadata(const char* backup_path);

// Restore metadata from backup
int raw_storage_restore_metadata(const char* backup_path);

// Get camera data time range
int raw_storage_get_camera_time_range(uint8_t camera_id, uint64_t *first_timestamp, 
                                     uint64_t *last_timestamp);

// Find chunk by timestamp
int raw_storage_find_chunk_by_timestamp(uint8_t camera_id, uint64_t timestamp, 
                                       video_chunk_header_t *header);

// Purge outdated data
int raw_storage_purge_old_data(uint64_t cutoff_timestamp);

// Storage compaction
int raw_storage_compact();

// Get free space information
int raw_storage_get_free_space(uint64_t *free_sectors, uint64_t *used_sectors);

// Set storage parameters
int raw_storage_set_parameters(uint8_t circular_buffer, uint8_t auto_recovery, 
                              uint32_t min_free_space_gb);

// Additional functions for compilation fixes
int raw_storage_write_video_chunk_ex(uint8_t camera_id, const uint8_t *data, 
                                    size_t size, uint64_t start_timestamp, 
                                    uint64_t end_timestamp, uint8_t codec_type);
int raw_storage_find_video_chunks(uint8_t camera_id, uint64_t start_time, 
                                 uint64_t end_time, video_chunk_header_t **chunks, 
                                 size_t *chunk_count);
int raw_storage_export_to_file_ex(uint8_t camera_id, uint64_t start_time,
                                  uint64_t end_time, const char* output_file,
                                  int account_reads);
/* Extended version that also reports NAL scan results (avoids re-reading file). */
int raw_storage_export_to_file_ex2(uint8_t camera_id, uint64_t start_time,
                                   uint64_t end_time, const char* output_file,
                                   int account_reads,
                                   int *found_vcl_out,
                                   int *found_paramsets_out);
int raw_storage_export_to_file(uint8_t camera_id, uint64_t start_time, 
                              uint64_t end_time, const char* output_file);
int raw_storage_read_video_chunk_by_info(video_chunk_header_t *chunk_info, 
                                        uint8_t *buffer, size_t buffer_size);
int raw_storage_get_free_space_single(uint64_t *free_sectors);

// Audio functions
int raw_storage_write_audio_chunk(const uint8_t* data, uint32_t size, uint64_t timestamp);
int raw_storage_read_audio_data(uint64_t start_time, uint64_t end_time,
                               uint8_t** audio_data, uint32_t* data_size);

// GPS functions
int raw_storage_write_gps_data(const gps_data_t* gps_data);
int raw_storage_read_gps_data(uint64_t start_time, uint64_t end_time,
                             gps_data_t** gps_data, uint32_t* record_count);

// Sensor functions
int raw_storage_write_sensors_data(const sensors_data_t* sensors_data);
int raw_storage_read_sensors_data(uint64_t start_time, uint64_t end_time,
                                 sensors_data_t** sensors_data, uint32_t* record_count);

// CAN functions
int raw_storage_write_can_data(const can_data_t* can_data);
int raw_storage_read_can_data(uint64_t start_time, uint64_t end_time,
                             can_data_t** can_data, uint32_t* record_count);


// Event recorder functions (dedicated storage area)
int raw_storage_write_event_block(int block_index,
                                  const event_block_header_t *header,
                                  const event_sample_t *pre_samples, int pre_count,
                                  const event_sample_t *post_samples, int post_count);
int raw_storage_peek_event_header(int block_index, event_block_header_t *header);
int raw_storage_read_event_block(int block_index,
                                 event_block_header_t *header,
                                 event_sample_t *samples, int *actual_samples);

// Extended functions for additional functionality
int raw_storage_read_video_chunk_ex(uint8_t camera_id, uint64_t timestamp, 
                                   uint8_t *buffer, size_t buffer_size,
                                   size_t *bytes_read, video_chunk_header_t *header);
int raw_storage_get_detailed_info(storage_info_t *info, uint64_t *bad_sectors, uint64_t *total_operations);
int raw_storage_emergency_recovery(void);
int raw_storage_lock(void);
int raw_storage_unlock(void);
int raw_storage_flush_buffers(void);

int raw_storage_get_data_time_ranges(uint64_t* audio_start, uint64_t* audio_end,
                                   uint64_t* gps_start, uint64_t* gps_end,
                                   uint64_t* sensors_start, uint64_t* sensors_end,
                                   uint64_t* can_start, uint64_t* can_end);

int raw_storage_get_storage_stats(uint64_t* total_audio_chunks, uint64_t* audio_data_size,
                                 uint64_t* total_gps_records, uint64_t* total_sensors_records,
                                 uint64_t* total_can_records);

int raw_storage_get_circular_buffer_stats(uint64_t* video_position, uint64_t* audio_position,
                                         uint64_t* gps_index, uint64_t* sensors_index, uint64_t* can_index,
                                         uint64_t* video_wraps, uint64_t* audio_wraps,
                                         uint64_t* gps_wraps, uint64_t* sensors_wraps, uint64_t* can_wraps);

int raw_storage_get_storage_stats(uint64_t* total_audio_chunks, uint64_t* audio_data_size,
                                 uint64_t* total_gps_records, uint64_t* total_sensors_records,
                                 uint64_t* total_can_records);

int raw_storage_reset_audio_stats(void);

// Indexing functions
int init_camera_indexes(void);
int rebuild_camera_indexes(void);
int add_to_camera_index(uint8_t camera_id, const video_chunk_header_t* header);
int find_video_chunks_fast(uint8_t camera_id, uint64_t start_time, uint64_t end_time,
                          video_chunk_header_t** chunks, uint32_t* chunk_count);
int find_video_chunks_linear(uint8_t camera_id, uint64_t start_time, uint64_t end_time,
                            video_chunk_header_t** chunks, uint32_t* chunk_count);
void cleanup_camera_indexes(void);
int get_index_stats(uint32_t* total_entries, uint32_t* entries_per_camera);
int get_index_time_range(uint64_t *global_min, uint64_t *global_max);
int get_index_per_camera_time_range(uint64_t *cam_min, uint64_t *cam_max);
const char* get_camera_codec_string(uint8_t camera_id);

// Integrated functions

int raw_storage_init_integrated(const char* device_path);

/* Video stream diagnostics: track RTP byte volume per camera.
 * Called from rtp_receiver.c to accumulate statistics.
 */
void raw_storage_diag_add_rtp_bytes(uint8_t camera_id, size_t bytes);
// Audio: chunk list + gaps.json generation of recording gap list
int raw_storage_list_audio_chunks(uint64_t start_time, uint64_t end_time,
                                  audio_chunk_header_t **out_chunks, size_t *out_count);

int raw_storage_write_video_chunk_batch(uint8_t camera_id,
                                       const video_chunk_item_t *items,
                                       int count);

int raw_storage_write_audio_chunk_batch(const audio_chunk_item_t *items,
                                       int count);
int raw_storage_set_sync_mode(int mode);                 // 0=fsync,1=fdatasync,2=off
int raw_storage_set_sync_interval_ms(uint64_t interval_ms);
int raw_storage_get_sync_config(int* mode, uint64_t* interval_ms);

/* Read timeline state slice for a stream in [t0_ms..t1_ms].
 * Output: packed 2-bit values per slot (00/01/10/11) contiguous.
 * Returns SUCCESS or error.
 *
 * If out_bytes_needed != NULL, returns required bytes for the interval.
 */
int raw_storage_timeline_read_state_slice(uint16_t stream_id,
                                          uint64_t t0_ms,
                                          uint64_t t1_ms,
                                          uint8_t *out,
                                          size_t out_cap,
                                          size_t *out_bytes_needed);

/* Debug: dump last N seconds of timeline for stream_id to log */
int raw_storage_timeline_debug_dump_last(uint16_t stream_id, uint32_t last_seconds);

/* Debug: one-shot selftest at init if env var is set */
void raw_storage_timeline_selftest_on_startup(void);

#endif