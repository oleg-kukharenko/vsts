#ifndef SUPERBLOCK_H
#define SUPERBLOCK_H

#include <stdint.h>
#include <pthread.h>
#include "common.h"


// Camera statistics structure
typedef struct {
    uint64_t chunks_written;
    uint64_t data_written;
    uint64_t data_read;
} camera_stats_t;

// Main superblock structure (corresponds to superblock.c)
typedef struct {
    char magic[16]; // 15 chars + 1 byte for alignment
    uint32_t version;
    uint32_t sector_size;
    uint64_t total_sectors;
    uint64_t superblock_sectors;
    uint64_t index_table_sectors;
    uint64_t index_start_sector;
    uint64_t data_start_sector;
    uint64_t data_sectors;
    uint8_t max_cameras;
    uint8_t camera_count;
    uint8_t camera_ids[MAX_CAMERAS];
    camera_stats_t camera_stats[MAX_CAMERAS];
    uint64_t created_time;
    uint64_t last_modified;
    uint64_t total_video_chunks;
    uint64_t total_data_written;
    uint64_t total_data_read;
    
    // NEW FIELDS - added for raw_storage.c functionality support
    uint8_t circular_buffer;
    uint8_t auto_recovery;
    uint32_t min_free_space_gb;
    uint8_t camera_codecs[MAX_CAMERAS];

    // NEW FIELDS for additional data
    uint64_t total_audio_chunks;
    uint64_t total_gps_records;
    uint64_t total_sensors_records;
    uint64_t total_can_records;
    uint64_t audio_data_written;
    uint64_t sensors_data_written;
    uint64_t can_data_written;

    // Time range statistics
    uint64_t audio_start_timestamp;
    uint64_t audio_end_timestamp;
    uint64_t gps_start_timestamp;
    uint64_t gps_end_timestamp;
    uint64_t sensors_start_timestamp;
    uint64_t sensors_end_timestamp;
    uint64_t can_start_timestamp;
    uint64_t can_end_timestamp;

    // Circular buffer write positions
    uint64_t video_write_position;    // Current position in video data (bytes)
    uint64_t audio_write_position;    // Current position in audio data (bytes)
    uint64_t gps_write_index;         // Current index in GPS records
    uint64_t sensors_write_index;     // Current index in sensor records
    uint64_t can_write_index;         // Current index in CAN records
    
    // Wraparound statistics
    uint64_t video_wraparound_count;
    uint64_t audio_wraparound_count;
    uint64_t gps_wraparound_count;
    uint64_t sensors_wraparound_count;
    uint64_t can_wraparound_count;

    uint8_t reserved[64]; // For future expansion

} superblock_t;


// Functions from superblock.c
int superblock_init(void);
int superblock_load_or_init(int force_format);
int superblock_format_storage(void);
int superblock_load(void);
int superblock_save(void);
superblock_t* superblock_get(void);
uint64_t superblock_get_data_start_sector(void);
uint64_t superblock_get_data_sectors(void);
uint32_t superblock_get_sector_size(void);
uint64_t superblock_get_current_write_sector(void);
int superblock_register_camera(uint8_t camera_id);
int superblock_add_read_operation(uint8_t camera_id, uint32_t data_size);
// int superblock_update_camera_status(uint8_t camera_id, int status);
void superblock_print_stats(void);

// Functions from previous version (for compatibility)
int read_superblock(superblock_t *sb);
int write_superblock(const superblock_t *sb);
int init_superblock(superblock_t *sb, uint64_t total_sectors);
int validate_superblock(const superblock_t *sb);

// New functions for extended functionality
int superblock_validate_integrity(void);
uint32_t superblock_calculate_checksum(const superblock_t* sb);

// New functions for additional data handling
int superblock_add_audio_chunk(uint32_t chunk_size, uint64_t start_time, uint64_t end_time);
int superblock_add_gps_record(uint64_t timestamp);
int superblock_add_sensors_record(uint64_t timestamp);
int superblock_add_can_record(uint64_t timestamp);
int superblock_get_data_time_ranges(uint64_t* audio_start, uint64_t* audio_end,
                                   uint64_t* gps_start, uint64_t* gps_end,
                                   uint64_t* sensors_start, uint64_t* sensors_end,
                                   uint64_t* can_start, uint64_t* can_end);

uint64_t superblock_get_last_maintenance_ms(void);
int superblock_set_last_maintenance_ms(uint64_t ts_ms);

superblock_t* get_superblock(void);  // Alias for compatibility


#endif