#ifndef COMMON_H
#define COMMON_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <pthread.h>
#include <stdio.h>
#include "logger.h"
#include "errors.h"
#include "telemetry_config.h"

// ============================================================================
// CORE SYSTEM CONSTANTS
// ============================================================================


// System parameters (compile-time limits)
#define MAX_BLOCK_SIZE_SECTORS 1024
#define DEFAULT_BLOCK_SIZE_SECTORS 256
#define MAX_RETRY_ATTEMPTS 3
#define HEADER_SECTORS 1
/* Sectors taken by one video chunk on disk: the 48-byte header and the data
 * are written together and padded to a whole sector (raw_storage.c). */
#define VIDEO_CHUNK_SECTORS(data_size) \
    ((sizeof(video_chunk_header_t) + (uint64_t)(data_size) + STORAGE_SECTOR_SIZE - 1) / STORAGE_SECTOR_SIZE)

// [CONFIG] → g_cfg->write_timeout_ms
// #define WRITE_TIMEOUT_MS 5000
#define WRITE_TIMEOUT_MS (g_cfg->write_timeout_ms)

// Other system constants (compile-time limits)
#define MAX_FILENAME_LENGTH 256
#define MAX_LOG_ENTRIES 10000
#define MAX_CAMERAS 30          // compile-time array size limit; runtime count = g_cfg->camera_count
#define STORAGE_SECTOR_SIZE 512
#define SECTOR_SIZE STORAGE_SECTOR_SIZE
#define MAX_PATH_LENGTH 1024
#define MAX_RECENT_INTERRUPTIONS 140
#define MAX_INTERRUPTION_ENTRIES 1000
#define MAX_SENSORS 10
#define MAX_CAN_PARAMS 8
#define CAN_SNAPSHOT_MAX_IDS  16    // max filterable CAN IDs per config

// [CONFIG] → g_cfg->gps_rate_hz, sensors_rate_hz, can_rate_hz
// #define GPS_UPDATE_RATE 1
// #define SENSORS_UPDATE_RATE 10
// #define CAN_UPDATE_RATE 10
#define GPS_UPDATE_RATE     (g_cfg->gps_rate_hz)
#define SENSORS_UPDATE_RATE (g_cfg->sensors_rate_hz)
#define CAN_UPDATE_RATE     (g_cfg->can_rate_hz)

// [CONFIG] → g_cfg->sync_interval_ms
// #define RAW_STORAGE_SYNC_INTERVAL_MS 1000
#define RAW_STORAGE_SYNC_INTERVAL_MS (g_cfg->sync_interval_ms)

// [CONFIG] Monitoring → g_cfg->low_storage_mb, critical_temperature, high_cpu_pct, high_memory_pct
// #define LOW_STORAGE_THRESHOLD_MB 1024
// #define CRITICAL_TEMPERATURE 85
// #define HIGH_CPU_USAGE 90
// #define HIGH_MEMORY_USAGE 85
#define LOW_STORAGE_THRESHOLD_MB (g_cfg->low_storage_mb)
#define CRITICAL_TEMPERATURE     (g_cfg->critical_temperature)
#define HIGH_CPU_USAGE           (g_cfg->high_cpu_pct)
#define HIGH_MEMORY_USAGE        (g_cfg->high_memory_pct)

// [CONFIG] Recovery → g_cfg->recovery_file, checkpoint_file
// #define RECOVERY_FILE "/var/run/telemetry_recovery.state"
// #define CHECKPOINT_FILE "/var/run/telemetry_checkpoint.state"
#define RECOVERY_FILE    (g_cfg->recovery_file)
#define CHECKPOINT_FILE  (g_cfg->checkpoint_file)

// [CONFIG] Command server → g_cfg->command_socket
// #define COMMAND_SOCKET_PATH "/var/run/telemetry_daemon.sock"
#define COMMAND_SOCKET_PATH (g_cfg->command_socket)
#define MAX_COMMAND_CLIENTS 10

// Flags and settings
#define DEFAULT_BUFFER_SIZE 4096
// [CONFIG] → g_cfg->default_timeout_ms
// #define DEFAULT_TIMEOUT_MS 5000
#define DEFAULT_TIMEOUT_MS (g_cfg->default_timeout_ms)

// ============================================================================
// CPU OPTIMIZATION CONSTANTS (2026-01-28)
// ============================================================================
// These constants were introduced to optimize CPU usage from ~800% down to ~10-15%
// See OPTIMIZATION.md for details

// [CONFIG] Camera intervals → g_cfg->camera_check_interval_ms, camera_check_timeout_ms
// #define CAMERA_AVAILABILITY_CHECK_INTERVAL_MS   15000
// #define CAMERA_AVAILABILITY_CHECK_TIMEOUT_MS    2000
#define CAMERA_AVAILABILITY_CHECK_INTERVAL_MS   (g_cfg->camera_check_interval_ms)
#define CAMERA_AVAILABILITY_CHECK_TIMEOUT_MS    (g_cfg->camera_check_timeout_ms)

// [CONFIG] Thread sleep → g_cfg->camera_thread_sleep_us, main_loop_sleep_us
// #define CAMERA_THREAD_SLEEP_US                  (500 * 1000)
// #define MAIN_LOOP_SLEEP_US                      (20 * 1000)
#define CAMERA_THREAD_SLEEP_US                  (g_cfg->camera_thread_sleep_us)
#define MAIN_LOOP_SLEEP_US                      (g_cfg->main_loop_sleep_us)

// [CONFIG] Heartbeat → g_cfg->heartbeat_check_ms
// #define TIMELINE_HEARTBEAT_CHECK_INTERVAL_MS    100
#define TIMELINE_HEARTBEAT_CHECK_INTERVAL_MS    (g_cfg->heartbeat_check_ms)



// ============================================================================
// STORAGE SETTINGS
// ============================================================================


// [CONFIG] Storage → g_cfg->storage_device, total_sectors, superblock_sectors, max_audio_chunk_bytes
// #define STORAGE_DEVICE_PATH "/dev/sda"
// #define STORAGE_TOTAL_SECTORS 60088320
// #define STORAGE_SUPERBLOCK_SECTORS 1024
// #define MAX_AUDIO_CHUNK_SIZE (1 * 1024 * 1024)
#define STORAGE_DEVICE_PATH        (g_cfg->storage_device)
#define STORAGE_TOTAL_SECTORS      (g_cfg->total_sectors)
#define STORAGE_SUPERBLOCK_SECTORS (g_cfg->superblock_sectors)
#define MAX_AUDIO_CHUNK_SIZE       (g_cfg->max_audio_chunk_bytes)

// [CONFIG] Data area sizes → g_cfg->video_sectors, index_sectors, telemetry_sectors, etc.
// #define VIDEO_DATA_SIZE_SECTORS    48828125ULL
// #define STORAGE_INDEX_TABLE_SECTORS (VIDEO_DATA_SIZE_SECTORS / 35)
// #define TELEMETRY_SIZE_SECTORS      195312ULL
// #define AUDIO_SIZE_SECTORS           97656ULL
// #define SYSTEM_LOG_SIZE_SECTORS      48828ULL
#define VIDEO_DATA_SIZE_SECTORS     (g_cfg->video_sectors)
#define STORAGE_INDEX_TABLE_SECTORS (g_cfg->index_sectors)
#define TELEMETRY_SIZE_SECTORS      (g_cfg->telemetry_sectors)
#define AUDIO_SIZE_SECTORS          (g_cfg->audio_sectors)
#define SYSTEM_LOG_SIZE_SECTORS     (g_cfg->syslog_sectors)

/* =========================================================
 * TIMELINE MASK LAYER (circular event bitmasks)
 * ========================================================= */
#define TIMELINE_SLOT_MS          10   // compile-time protocol constant

// [CONFIG] Timeline & data offsets → g_cfg->timeline_sectors, timeline_offset, etc.
// #define TIMELINE_SIZE_SECTORS     ((uint64_t)(STORAGE_TOTAL_SECTORS) / 100ULL)
// #define TIMELINE_OFFSET_SECTOR    (STORAGE_SUPERBLOCK_SECTORS + STORAGE_INDEX_TABLE_SECTORS)
// #define STORAGE_DATA_START_SECTOR (TIMELINE_OFFSET_SECTOR + TIMELINE_SIZE_SECTORS)
// #define VIDEO_DATA_OFFSET         STORAGE_DATA_START_SECTOR
// #define TELEMETRY_OFFSET          (VIDEO_DATA_OFFSET + VIDEO_DATA_SIZE_SECTORS)
// #define AUDIO_OFFSET              (TELEMETRY_OFFSET + TELEMETRY_SIZE_SECTORS)
// #define SYSTEM_LOG_OFFSET         (AUDIO_OFFSET + AUDIO_SIZE_SECTORS)
#define TIMELINE_SIZE_SECTORS     (g_cfg->timeline_sectors)
#define TIMELINE_OFFSET_SECTOR    (g_cfg->timeline_offset)
#define STORAGE_DATA_START_SECTOR (g_cfg->data_start_sector)
#define VIDEO_DATA_OFFSET         (g_cfg->video_offset)
#define TELEMETRY_OFFSET          (g_cfg->telemetry_offset)
#define AUDIO_OFFSET              (g_cfg->audio_offset)
#define SYSTEM_LOG_OFFSET         (g_cfg->syslog_offset)
#define EVENT_AREA_OFFSET_SECTOR  (g_cfg->event_offset)

// [CONFIG] Telemetry record counts → auto-computed by tl_config (g_cfg->max_gps/sensors/can_records)
// At 10 Hz GPS / 10 Hz Sensors / 10 Hz CAN = 864,000 records per 24 hours each
#define MAX_GPS_RECORDS        ((uint32_t)g_cfg->max_gps_records)
#define MAX_SENSORS_RECORDS    ((uint32_t)g_cfg->max_sensors_records)
#define MAX_CAN_RECORDS        ((uint32_t)g_cfg->max_can_records)

// Telemetry area sizes (in bytes)
#define GPS_DATA_SIZE          (sizeof(gps_data_t))
#define SENSORS_DATA_SIZE      (sizeof(sensors_data_t))
#define CAN_DATA_SIZE          (sizeof(can_data_t))

#define GPS_AREA_SIZE          ((uint64_t)MAX_GPS_RECORDS * GPS_DATA_SIZE)
#define SENSORS_AREA_SIZE      ((uint64_t)MAX_SENSORS_RECORDS * SENSORS_DATA_SIZE)
#define CAN_AREA_SIZE          ((uint64_t)MAX_CAN_RECORDS * CAN_DATA_SIZE)

// Offsets within TELEMETRY area (in bytes)
#define GPS_OFFSET_IN_TELEMETRY      0ULL
#define SENSORS_OFFSET_IN_TELEMETRY  (GPS_AREA_SIZE)
#define CAN_OFFSET_IN_TELEMETRY      (SENSORS_OFFSET_IN_TELEMETRY + SENSORS_AREA_SIZE)



// ===================================================================================
// Codec constants
#define CODEC_H264 0
#define CODEC_H265 1
#define CODEC_UNKNOWN 2

// Magic numbers
#define SUPERBLOCK_MAGIC "TELESTORAGE_V1"
#define SUPERBLOCK_MAGIC_LENGTH 15
#define AUDIO_CHUNK_MAGIC 0x415544494F43484BULL
#define COMMON_INDEX_MAGIC 0x494E444558424C4BULL      // "INDEXBLK"
#define COMMON_DATA_MAGIC 0x44415441424C4F434BULL     // "DATABLOCK"


// Versions
#define STORAGE_VERSION 5  /* v5: gyro in sensors_data_t, event recorder area */

// ============================================================================
// SYSTEM SETTINGS
// ============================================================================

// [CONFIG] System → g_cfg->system_name, system_version
// #define SYSTEM_NAME "Telemetry PoC System - NVIDIA Jetson Orin NX"
// #define SYSTEM_VERSION "4.0.0"
#define SYSTEM_NAME    (g_cfg->system_name)
#define SYSTEM_VERSION (g_cfg->system_version)


// ============================================================================
// LOGGING SETTINGS
// ============================================================================

// [CONFIG] Logging → g_cfg->log_level, log_file, log_max_size_mb, log_backup_count
// #define LOGGING_LEVEL "DEBUG"
// #define LOGGING_FILE "./logs/system.log"
// #define LOGGING_MAX_SIZE_MB 100
// #define LOGGING_BACKUP_COUNT 5
#define LOGGING_LEVEL        (g_cfg->log_level)
#define LOGGING_FILE         (g_cfg->log_file)
#define LOGGING_MAX_SIZE_MB  (g_cfg->log_max_size_mb)
#define LOGGING_BACKUP_COUNT (g_cfg->log_backup_count)
#define LOGGING_CAMERA_INTERRUPTIONS true
#define MAX_LOG_MESSAGE_LENGTH 256

/* ================= TIMELINE MASK LAYER ================= */

#define TIMELINE_MAGIC 0x54494D454C494E45ULL  /* "TIMELINE" */
#define TIMELINE_VERSION 1

/* (TIMELINE_SLOT_MS already defined above as compile-time constant) */
/* Minimum window (in seconds) to compute rate/counters correctly.
 * If the window is smaller, data is considered unstable and rate is not updated.
 */
#define DATA_COUNTERS_MIN_WINDOW_SEC 2

/* Layout:
 *  - state: 2 bits per stream (MAX_CAMERAS + 4)
 *  - idr:   1 bit per camera (MAX_CAMERAS)
 */
#define TIMELINE_EXTRA_STREAMS 4
#define CAMERA_ID_MIN 0
#define CAMERA_ID_MAX_EXCL (MAX_CAMERAS)
#define CAMERA_ID_VALID(cam_id0) ((unsigned)(cam_id0) < (unsigned)MAX_CAMERAS)

/* ================= TIMELINE STREAM IDs (single source of truth) =================
 * Video:   stream 0..MAX_CAMERAS-1   (camera_id in raw_storage is usually 1..MAX_CAMERAS)
 * Audio:   stream MAX_CAMERAS        (20)
 * CAN:     stream MAX_CAMERAS+1      (21)
 * GPS:     stream MAX_CAMERAS+2      (22)
 * SENSORS: stream MAX_CAMERAS+3      (23)
 *
 * IMPORTANT: only 0-based stream_id is used for TL.
 */

#define TIMELINE_STREAM_VIDEO(cam_index0)   ((uint16_t)(cam_index0)) /* 0..MAX_CAMERAS-1 */

#define TIMELINE_STREAM_AUDIO_ID            ((uint16_t)(MAX_CAMERAS + 0))
#define TIMELINE_STREAM_CAN_ID              ((uint16_t)(MAX_CAMERAS + 1))
#define TIMELINE_STREAM_GPS_ID              ((uint16_t)(MAX_CAMERAS + 2))
#define TIMELINE_STREAM_SENSORS_ID          ((uint16_t)(MAX_CAMERAS + 3))

#define TIMELINE_STREAM_AUDIO()             (TIMELINE_STREAM_AUDIO_ID)
#define TIMELINE_STREAM_CAN()               (TIMELINE_STREAM_CAN_ID)
#define TIMELINE_STREAM_GPS()               (TIMELINE_STREAM_GPS_ID)
#define TIMELINE_STREAM_SENSORS()           (TIMELINE_STREAM_SENSORS_ID)
// [CONFIG] → g_cfg->export_heartbeat_gap_ms
// #define TIMELINE_HEARTBEAT_GAP_MS 1000ULL
#define TIMELINE_HEARTBEAT_GAP_MS ((uint64_t)g_cfg->export_heartbeat_gap_ms)

/* ================= TL EXPORT (FAST PATH, v1) ================= */

/* base TL step (internal) */
#define TL_SLOT_MS                        TIMELINE_SLOT_MS  /* 10ms */

// [CONFIG] Export defaults → g_cfg->export_default_chunk_ms, export_default_fps
// #define TL_EXPORT_DEFAULT_CHUNK_MS        1000
// #define TL_EXPORT_DEFAULT_OUTPUT_FPS      15
#define TL_EXPORT_DEFAULT_CHUNK_MS        (g_cfg->export_default_chunk_ms)
#define TL_EXPORT_DEFAULT_OUTPUT_FPS      (g_cfg->export_default_fps)
#define TL_EXPORT_DEFAULT_TELEM_STALE_MS  1000   /* protocol constant */

/* Safety limits (compile-time) */
#define TL_EXPORT_MAX_THREADS             16
#define TL_EXPORT_MAX_OUTPUT_FPS          60
#define TL_EXPORT_MIN_OUTPUT_FPS          1
#define TL_EXPORT_MIN_CHUNK_MS            200
#define TL_EXPORT_MAX_CHUNK_MS            5000

// ============================================================================
// CHECKPOINT (A/B) for indexes and timeline header (redundancy)
// ============================================================================

#define INDEX_CKPT_MAGIC   0x49584350u  /* 'IXCP' */
#define INDEX_CKPT_VERSION 1

// INDEX_TABLE is split into 3 parts (A/B/C) for triple redundancy
// These now use g_cfg-derived values via STORAGE_INDEX_TABLE_SECTORS and STORAGE_SUPERBLOCK_SECTORS macros
#define INDEX_CKPT_THIRD_SECTORS  (STORAGE_INDEX_TABLE_SECTORS / 3)
#define INDEX_CKPT_A_SECTOR       (STORAGE_SUPERBLOCK_SECTORS)
#define INDEX_CKPT_B_SECTOR       (STORAGE_SUPERBLOCK_SECTORS + INDEX_CKPT_THIRD_SECTORS)
#define INDEX_CKPT_C_SECTOR       (STORAGE_SUPERBLOCK_SECTORS + 2 * INDEX_CKPT_THIRD_SECTORS)
#define INDEX_CKPT_HALF_SECTORS   INDEX_CKPT_THIRD_SECTORS
// [CONFIG] → g_cfg->index_checkpoint_interval_ms
// #define INDEX_CKPT_INTERVAL_MS    (2ULL * 60ULL * 1000ULL)
#define INDEX_CKPT_INTERVAL_MS    ((uint64_t)g_cfg->index_checkpoint_interval_ms)

// ============================================================================
// GPS, Audio, CAN, Sensors CONFIGURATION
// ============================================================================

// [CONFIG] Camera network → g_cfg->camera_base_port, camera_host, camera_rtsp_path
// #define CAMERA_BASE_PORT 8554
// #define CAMERA_EMITTER_HOST "127.0.0.1"
// #define CAMERA_RTSP_PATH "/stream"
#define CAMERA_BASE_PORT    (g_cfg->camera_base_port)
#define CAMERA_EMITTER_HOST (g_cfg->camera_host)
#define CAMERA_RTSP_PATH    (g_cfg->camera_rtsp_path)

#define HAVE_ALSA
// [CONFIG] Audio → g_cfg->audio_device_primary, audio_device_fallback, audio_sample_rate, audio_channels
// #define AUDIO_CAPTURE_DEVICE_PRIMARY   "plughw:1,0"
// #define AUDIO_CAPTURE_DEVICE_FALLBACK  "hw:1,0"
// #define AUDIO_SAMPLE_RATE    48000
// #define AUDIO_CHANNELS       2
#define AUDIO_CAPTURE_DEVICE_PRIMARY   (g_cfg->audio_device_primary)
#define AUDIO_CAPTURE_DEVICE_FALLBACK  (g_cfg->audio_device_fallback)
#define AUDIO_SAMPLE_RATE              (g_cfg->audio_sample_rate)
#define AUDIO_CHANNELS                 (g_cfg->audio_channels)

// [CONFIG] GPS/CAN/Sensors → g_cfg->gps_device, gps_baudrate, can_interface, sensors_json
// #define GPS_DEVICE_PRIMARY   "/tmp/telemetry_gps.fifo"
// #define GPS_DEVICE_FALLBACK  "/tmp/telemetry_gps.fifo"
// #define GPS_BAUDRATE         9600
// #define CAN_INTERFACE        "vcan0"
// #define SENSORS_JSON_PATH    "/tmp/telemetry_sensors.json"
#define GPS_DEVICE_PRIMARY   (g_cfg->gps_device)
#define GPS_DEVICE_FALLBACK  (g_cfg->gps_device)
#define GPS_BAUDRATE         (g_cfg->gps_baudrate)
#define CAN_INTERFACE        (g_cfg->can_interface)
#define SENSORS_JSON_PATH    (g_cfg->sensors_json)
#define SENSORS_SOURCE           (g_cfg->sensors_source)
#define SENSORS_IIO_ACCEL_NAME   (g_cfg->sensors_iio_accel_name)
#define SENSORS_IIO_HUM_NAME     (g_cfg->sensors_iio_hum_name)
#define RSSI_SOURCE              (g_cfg->rssi_source)
#define RSSI_JSON_PATH           (g_cfg->rssi_json)
#define RSSI_MODEM_DEVICE        (g_cfg->rssi_modem_device)

// [CONFIG] RTP → g_cfg->rtp_listen_addr, rtp_client_addr, rtp_base_port
// #define VIDEO_RTP_LISTEN_ADDR   "0.0.0.0"
// #define VIDEO_RTP_CLIENT_ADDR   "127.0.0.1"
// #define VIDEO_RTP_BASE_PORT     10000
#define VIDEO_RTP_LISTEN_ADDR   (g_cfg->rtp_listen_addr)
#define VIDEO_RTP_CLIENT_ADDR   (g_cfg->rtp_client_addr)
#define VIDEO_RTP_BASE_PORT     (g_cfg->rtp_base_port)

// Runtime camera count from config
#define VIDEO_RTP_CAMERA_COUNT  (g_cfg->camera_count)

// [CONFIG] → g_cfg->audio_monitor_fifo, recovery_marker
// #define AUDIO_MONITOR_FIFO_PATH "/tmp/telemetry_audio_monitor.pcm"
// #define RECOVERY_MARKER_PATH "/var/run/telemetry_recovery.marker"
#define AUDIO_MONITOR_FIFO_PATH (g_cfg->audio_monitor_fifo)
#define RECOVERY_MARKER_PATH    (g_cfg->recovery_marker)

// ============================================================================
// COMMON STRUCTURES AND SETTINGS
// ============================================================================

// Structure and variables for TIMELINE MASK LAYER
typedef struct __attribute__((packed)) timeline_header_s
{
    uint64_t magic;
    uint32_t version;

    uint16_t slot_ms;           /* 10 */
    uint16_t streams_total;     /* MAX_CAMERAS + 4 */
    uint16_t cameras_total;     /* MAX_CAMERAS */
    uint16_t flags;             /* reserved */

    uint64_t total_slots;       /* how many 10ms slots fit in the allocated area */
    uint64_t base_time_ms;      /* time corresponding to slot 0 */
    uint64_t write_slot;        /* ring buffer head by slots */
    uint64_t epoch;             /* incremented on wraparound */

    uint64_t state_offset_bytes;/* offset of state array from TIMELINE area start */
    uint64_t state_size_bytes;  /* total size of state array */
    uint64_t idr_offset_bytes;  /* offset of idr array */
    uint64_t idr_size_bytes;    /* total size of idr array */

    uint64_t header_checksum;   /* 0 for now, to be added later */
} timeline_header_t;

// System health monitoring structure
typedef struct {
    uint8_t storage_health;
    uint8_t camera_health; 
    uint8_t network_health;
    uint8_t overall_health;
    uint32_t active_cameras;
    uint64_t free_space_mb;
    uint64_t uptime_seconds;
    uint32_t total_errors;
    uint32_t write_speed_kbps;
    uint16_t temperature_c;
} system_health_t;

// System health report
typedef struct {
    uint8_t storage_health;
    uint8_t memory_health;
    uint8_t cpu_health;
    uint8_t network_health;
    uint8_t temperature_health;
    uint8_t overall_health;
    uint8_t gpu_health;
    uint8_t net_health;
} system_health_report_t;

// System status structure for GET_STATUS command
typedef struct {
    uint64_t uptime;
    uint64_t free_space_mb;
    uint32_t active_cameras;
    uint32_t total_errors;
    uint8_t system_health;
    uint8_t maintenance_mode;
    uint16_t reserved;
    uint32_t camera_active_mask;
} system_status_t;

// Performance metrics
typedef struct {
    uint32_t video_write_speed;      // KB/s
    uint32_t data_write_speed;       // KB/s
    uint32_t sync_accuracy;          // ms
    uint32_t buffer_utilization;     // %
    uint64_t total_data_written;     // bytes
    uint64_t total_data_read;        // bytes
} performance_metrics_t;

// Camera statuses
typedef enum {
    CAMERA_STATUS_UNKNOWN = 0,
    CAMERA_STATUS_INITIALIZING = 1,
    CAMERA_STATUS_ACTIVE = 2,
    CAMERA_STATUS_INACTIVE = 3,
    CAMERA_STATUS_ERROR = 4,
    CAMERA_STATUS_MAINTENANCE = 5
} camera_status_t;

// Camera state structure (in-memory only)
typedef struct {
    uint32_t camera_id;
    uint64_t last_timestamp;
    uint64_t bytes_written;
    uint32_t chunks_written;
    uint8_t  is_active;
    camera_status_t status;
    uint64_t frames_written;
    uint32_t error_count;
    uint32_t resolution_width;
    uint32_t resolution_height;
    uint32_t framerate;
    uint64_t last_activity_time;
    // Stream interruption tracking fields
    uint8_t is_stream_active;           // Stream active flag
    uint64_t current_interruption_start; // Current interruption start time
    uint32_t total_interruptions;       // Total number of interruptions
    uint64_t total_offline_time;        // Total offline time (ms)
} camera_state_t;


// Camera configuration structure
typedef struct {
    uint32_t camera_id;
    const char* name;
    const char* resolution;
    uint32_t frame_rate;
    const char* bitrate;
    const char* rtsp_url;
    const char* priority;
    const char* codec;
    uint8_t codec_type;
} camera_config_t;

// [CONFIG] Camera configs moved to config/system.yaml → cameras.streams[]
// CAMERA_CONFIGS[] array removed — use g_cfg->cameras[] via tl_cfg_camera()

/* ================= CAMERA ID / CODEC MAPPING (single source of truth) =================
 * IMPORTANT:
 *  - cam0 within the system: 0..MAX_CAMERAS-1 (bitmasks, TL stream_id, etc.)
 *  - CAMERA_CONFIGS[] stores camera_id=1..20, but the array index corresponds to cam0.
 * Therefore: cam0 -> CAMERA_CONFIGS[cam0].
 */

static inline uint8_t camera_codec_type_by_cam0(uint32_t cam0)
{
    if (cam0 >= (uint32_t)MAX_CAMERAS) return CODEC_UNKNOWN;
    const tl_cam_t* cam = tl_cfg_camera((int)cam0);
    if (!cam) return CODEC_UNKNOWN;
    return (uint8_t)cam->codec_type;
}

static inline const char* camera_codec_str_by_cam0(uint32_t cam0)
{
    if (cam0 >= (uint32_t)MAX_CAMERAS) return "bin";
    const tl_cam_t* cam = tl_cfg_camera((int)cam0);
    if (!cam) return "bin";
    return cam->codec_str;
}
 
/* export filename: cam00_h265.h265 / cam01_h264.h264 */
static inline int build_cam_export_filename(char* out, size_t out_sz, uint32_t cam0)
{
    const char* ext = camera_codec_str_by_cam0(cam0);
    return snprintf(out, out_sz, "cam%02u_%s.%s", (unsigned)cam0, ext, ext);
}

/* temporary filename: cam00_h265.h265.tmp */
static inline int build_cam_export_tmp_filename(char* out, size_t out_sz, uint32_t cam0)
{
    const char* ext = camera_codec_str_by_cam0(cam0);
    return snprintf(out, out_sz, "cam%02u_%s.%s.tmp", (unsigned)cam0, ext, ext);
}

// ============================================================================
// DATA TYPES
// ============================================================================

typedef uint64_t timestamp_t_simple;

// Data types for all information streams
typedef enum {
    DATA_TYPE_VIDEO = 0,
    DATA_TYPE_AUDIO = 1,
    DATA_TYPE_GPS = 2,
    DATA_TYPE_SENSORS = 3,
    DATA_TYPE_CAN = 4,
    DATA_TYPE_EVENT = 5
} data_type_t;

// Storage information structure
typedef struct {
    uint64_t total_size;
    uint64_t used_size;
    uint64_t free_size;
    uint32_t sector_size;
    uint8_t max_cameras;
    uint8_t initialized;
    uint8_t reserved[2];
} storage_info_t;

// Written data counters (video + telemetry)
typedef struct {
    // ===== GLOBAL COUNTERS (since formatting / start of operation) =====
    uint64_t total_video_chunks;      // number of written video chunks
    uint64_t total_video_bytes;       // video data volume, bytes
    uint64_t total_audio_chunks;      // number of written audio chunks
    uint64_t total_audio_bytes;       // audio data volume, bytes
    uint64_t total_gps_records;       // number of written GPS records
    uint64_t total_gps_bytes;         // GPS data volume, bytes
    uint64_t total_sensors_records;   // number of sensor records
    uint64_t total_sensors_bytes;     // sensor data volume, bytes
    uint64_t total_can_records;       // number of CAN records
    uint64_t total_can_bytes;         // CAN data volume, bytes
    // ===== SESSION COUNTERS (since daemon start) =====
    uint64_t session_video_chunks;
    uint64_t session_video_bytes;
    uint64_t session_audio_chunks;
    uint64_t session_audio_bytes;
    uint64_t session_gps_records;
    uint64_t session_gps_bytes;
    uint64_t session_sensors_records;
    uint64_t session_sensors_bytes;
    uint64_t session_can_records;
    uint64_t session_can_bytes;
    // ===== RATES (bytes/sec and records/sec per session) =====
    double   video_bytes_per_sec;
    double   audio_bytes_per_sec;
    double   gps_bytes_per_sec;
    double   sensors_bytes_per_sec;
    double   can_bytes_per_sec;
    double   video_chunks_per_sec;
    double   audio_chunks_per_sec;
    double   gps_records_per_sec;
    double   sensors_records_per_sec;
    double   can_records_per_sec;
    // ===== Additional video stream counters (across all cameras) =====
    // Sourced from data_synchronizer (sync queue)
    uint64_t video_frames_enqueued;
    uint64_t video_frames_written;
    uint64_t video_frames_dropped;
    // Reserved for future use
    uint64_t reserved[4];
} data_counters_t;

// Video chunk
typedef struct {
    uint8_t camera_id;
    uint64_t start_timestamp;
    uint64_t end_timestamp;
    uint64_t data_offset;
    uint32_t data_size;
    uint8_t codec_type;
    uint32_t checksum;
    uint8_t flags;
} video_chunk_header_t;

// Index table for fast lookup
typedef struct {
    video_chunk_header_t* entries;
    uint32_t count;
    uint32_t capacity;
    uint64_t min_timestamp;
    uint64_t max_timestamp;
    pthread_mutex_t mutex;
} camera_index_t;

// Audio chunk
typedef struct {
    uint64_t magic;           // Magic number for identification
    uint64_t start_timestamp;
    uint64_t end_timestamp;
    uint64_t data_offset;
    uint32_t data_size;
    uint32_t sample_rate;
    uint8_t channels;
    uint8_t reserved[7];      // Alignment and reserved
    uint32_t checksum;        // Header checksum
} audio_chunk_header_t;

// GPS data (UBX-NAV-PVT compatible, 72 bytes)
typedef struct {
    uint64_t timestamp;        // 0:  ms since epoch
    double   latitude;         // 8:  decimal degrees
    double   longitude;        // 16: decimal degrees
    double   altitude;         // 24: meters above mean sea level
    double   speed;            // 32: km/h (ground speed)
    double   course;           // 40: degrees 0-360 (heading of motion)
    float    h_accuracy;       // 48: horizontal accuracy, meters
    float    v_accuracy;       // 52: vertical accuracy, meters
    float    speed_accuracy;   // 56: speed accuracy, m/s
    float    pdop;             // 60: position dilution of precision
    uint8_t  satellites;       // 64: number of satellites used
    uint8_t  fix_type;         // 65: 0=none, 2=2D, 3=3D, 4=GNSS+DR
    uint8_t  reserved[6];     // 66-71: padding to 72 bytes
} gps_data_t;

// Sensor data
typedef struct {
    uint64_t timestamp;
    float acceleration_x;
    float acceleration_y;
    float acceleration_z;
    float gyro_x;          // roll rate, deg/s
    float gyro_y;          // pitch rate, deg/s
    float gyro_z;          // yaw rate, deg/s
    float temperature;
    float humidity;
    float pressure;        // atmospheric pressure, hPa (mbar)
    uint8_t sensor_count;
    float additional_sensors[MAX_SENSORS];
} sensors_data_t;

// CAN decoded snapshot — J1939, 12 signals from 9 PGNs, stored at 10 Hz
typedef struct __attribute__((packed)) {
    uint32_t timestamp_ms;        // 4   ms since epoch
    float    speed_kmh;           // 4   CCVS (SPN 84): bytes 1-2 LE, scale 1/256
    float    rpm;                 // 4   EEC1 (SPN 190): bytes 3-4 LE, scale 0.125
    float    throttle_pct;        // 4   EEC2 (SPN 91): byte 1, scale 0.4
    float    brake_pct;           // 4   EBC1 (SPN 521): byte 1, scale 0.4
    float    fuel_pct;            // 4   DD   (SPN 96): byte 1, scale 0.4
    float    coolant_temp_c;      // 4   ET1  (SPN 110): byte 0, offset -40
    float    oil_temp_c;          // 4   ET1  (SPN 175): bytes 2-3 LE, scale 0.03125, offset -273
    float    steering_angle_deg;  // 4   VDC2 (SPN 1807): bytes 0-1 LE, scale 0.0078125, offset -31.374
    uint8_t  turn_signals;        // 1   Lighting: bits 0=left, 1=right (hazard=both)
    uint8_t  door_status;         // 1   Door Ctrl (SPN 3411)
    uint16_t valid_mask;          // 2   bitmask: which signals received
} can_data_t;                     // 40 bytes

// RSSI (cellular signal strength) — live only, not stored
typedef struct {
    uint64_t timestamp;
    int16_t  rssi_dbm;       /* -120..-30 dBm typical, 0 = unknown */
    uint8_t  signal_bars;    /* 0-5 computed from rssi_dbm          */
    uint8_t  csq_raw;        /* raw AT+CSQ value 0-31, 99=unknown   */
    uint8_t  reserved[4];
} rssi_data_t;

// ============================================================================
// EVENT RECORDER — high-frequency ring buffer for incident capture
// ============================================================================

// Trigger types for event recorder
typedef enum {
    EVENT_TRIGGER_BRAKE       = 0,  // hard braking (accel_x < -threshold)
    EVENT_TRIGGER_COLLISION   = 1,  // impact (vector sum > threshold)
    EVENT_TRIGGER_ACCEL       = 2,  // hard acceleration (accel_x > threshold)
    EVENT_TRIGGER_ROLLOVER    = 3,  // roll angle > 45 deg (from gyro integration)
    EVENT_TRIGGER_MANUAL      = 4,  // driver button / IPC command
    EVENT_TRIGGER_COUNT       = 5
} event_trigger_type_t;

// Single sample in the ring buffer (32 bytes, 100 Hz)
typedef struct __attribute__((packed)) {
    uint32_t timestamp_ms;
    float    speed_mph;     // from CAN 0x244
    float    accel_x;       // longitudinal (m/s^2)
    float    accel_y;       // lateral (m/s^2)
    float    accel_z;       // vertical (m/s^2)
    float    gyro_x;        // roll rate (deg/s)
    float    gyro_y;        // pitch rate (deg/s)
    float    gyro_z;        // yaw rate (deg/s)
} event_sample_t;           // 32 bytes

// Event block header stored on disk before samples
typedef struct __attribute__((packed)) {
    uint32_t magic;                // 0x45565400 "EVT\0"
    uint8_t  trigger_type;         // event_trigger_type_t
    uint8_t  severity;             // 0-255 scaled from g-force
    uint16_t pre_samples;          // number of samples BEFORE trigger
    uint16_t post_samples;         // number of samples AFTER trigger
    uint16_t sample_rate_hz;       // 100
    uint32_t trigger_timestamp_ms; // daemon-internal monotonic ms
    uint32_t trigger_wall_sec;     // Unix epoch seconds at trigger
} event_block_header_t;            // 20 bytes

#define EVENT_BLOCK_MAGIC    0x45565400  /* "EVT\0" */
#define EVENT_MAX_BLOCKS     20         /* max events in storage area (ring) */
#define EVENT_SAMPLE_RATE_HZ 10     /* actual feed rate from sensors (10 Hz) */
#define EVENT_PRE_SECONDS    30
#define EVENT_POST_SECONDS   20
#define EVENT_PRE_SAMPLES    (EVENT_SAMPLE_RATE_HZ * EVENT_PRE_SECONDS)   // 300
#define EVENT_POST_SAMPLES   (EVENT_SAMPLE_RATE_HZ * EVENT_POST_SECONDS)  // 200
#define EVENT_TOTAL_SAMPLES  (EVENT_PRE_SAMPLES + EVENT_POST_SAMPLES)     // 500
// Single event block size: 16 + 500*32 = 16016 bytes (~16 KB)
// Total event area: 20 * 16016 = 320320 bytes (~313 KB)
#define EVENT_BLOCK_SIZE     (sizeof(event_block_header_t) + EVENT_TOTAL_SAMPLES * sizeof(event_sample_t))
#define EVENT_AREA_SIZE      (EVENT_MAX_BLOCKS * EVENT_BLOCK_SIZE)

// Live telemetry snapshot for online viewing
typedef struct {
    uint64_t snapshot_time_ms;   // snapshot creation time, ms since epoch
    int gps_valid;
    gps_data_t gps;
    int sensors_valid;
    sensors_data_t sensors;
    int can_valid;
    can_data_t can;              // decoded CAN snapshot (36 bytes)
    int rssi_valid;
    rssi_data_t rssi;
} live_telemetry_snapshot_t;

// Timestamp structure
typedef struct {
    uint64_t seconds;
    uint64_t miliseconds;
} timestamp_t;

// Operation result structure
typedef struct {
    int error_code;
    const char* error_message;
    size_t bytes_processed;
} operation_result_t;

// ============================================================================
// CONVENIENCE MACROS
// ============================================================================

#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define ALIGN_TO(x, align) (((x) + (align) - 1) & ~((align) - 1))
#define IS_ALIGNED(x, align) (((x) & ((align) - 1)) == 0)

// ============================================================================
// FUNCTION PROTOTYPES
// ============================================================================

const char* error_code_to_string(int error_code);
void initialize_common(void);
void cleanup_common(void);

// Helper functions for camera configuration
const camera_config_t* get_camera_config(uint32_t camera_id);
uint32_t get_camera_width(uint32_t camera_id);
uint32_t get_camera_height(uint32_t camera_id);

// Live telemetry helpers (implemented in process_incoming_data.c)
int  live_telemetry_get_snapshot(live_telemetry_snapshot_t *out);
void live_telemetry_update_gps(const gps_data_t *gps);
void live_telemetry_update_sensors(const sensors_data_t *s);
void live_telemetry_update_can(const can_data_t *c);
void live_telemetry_update_rssi(const rssi_data_t *r);

#endif // COMMON_H