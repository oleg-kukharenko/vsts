#ifndef TELEMETRY_CONFIG_H
#define TELEMETRY_CONFIG_H

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Maximum compile-time limits (for static array sizing) */
#define TL_MAX_CAMERAS 30

/* Camera configuration (parsed from YAML cameras.streams[]) */
typedef struct {
    int    id;            /* 1..30 */
    char   name[64];
    char   codec_str[8];  /* "h264" / "h265" */
    int    codec_type;    /* 0=h264, 1=h265, 2=unknown */
    int    fps;
    char   bitrate[16];
    int    width;
    int    height;
    char   rtsp_url[256]; /* per-camera RTSP URL (production); empty = auto from base_port */
} tl_cam_t;

/* Full system configuration — loaded once at startup, read-only after */
typedef struct {
    bool loaded;

    /* system */
    char system_name[128];
    char system_version[32];

    /* cameras */
    int  camera_count;
    tl_cam_t cameras[TL_MAX_CAMERAS];
    int  camera_base_port;
    char camera_host[64];
    char camera_rtsp_path[64];
    int  camera_check_interval_ms;
    int  camera_check_timeout_ms;
    int  camera_thread_sleep_us;

    /* storage (base sizes — offsets computed in tl_config_load) */
    char     storage_device[256];
    int      auto_size;            /* 1=auto-detect disk size, 0=use explicit values */
    int      audio_mb;             /* audio area size in MB (used when auto_size=1) */
    int      syslog_mb;            /* syslog area size in MB (used when auto_size=1) */
    uint64_t total_sectors;
    uint64_t superblock_sectors;
    uint64_t video_sectors;
    int      index_divisor;
    uint64_t telemetry_sectors;
    uint64_t audio_sectors;
    uint64_t syslog_sectors;
    uint64_t event_sectors;         /* event recorder area */
    int      timeline_pct;
    int      max_audio_chunk_bytes;
    int      sync_interval_ms;
    int      index_checkpoint_interval_ms;

    /* storage — computed offsets (filled by tl_config_load) */
    uint64_t index_sectors;
    uint64_t timeline_sectors;
    uint64_t timeline_offset;
    uint64_t data_start_sector;
    uint64_t video_offset;
    uint64_t telemetry_offset;
    uint64_t audio_offset;
    uint64_t syslog_offset;
    uint64_t event_offset;          /* event recorder area offset */

    /* audio */
    char audio_device_primary[64];
    char audio_device_fallback[64];
    int  audio_sample_rate;
    int  audio_channels;
    char audio_monitor_fifo[256];

    /* telemetry */
    int  gps_rate_hz;
    int  sensors_rate_hz;
    int  can_rate_hz;
    int  max_gps_records;
    int  max_sensors_records;
    int  max_can_records;
    char gps_device[256];
    int  gps_baudrate;
    char can_interface[64];
    uint32_t can_filter_ids[16];  // CAN IDs to accept (kernel filter), max 16
    int  can_filter_count;        // number of IDs in filter list
    char sensors_json[256];
    char sensors_source[32];            /* "json" | "iio" */
    char sensors_iio_accel_name[64];   /* IIO chip name for IMU, e.g. "icm42688", "bmi088_accel" */
    char sensors_iio_hum_name[64];     /* IIO chip name for env sensor, e.g. "bme280" (optional) */
    char rssi_source[32];              /* "json" | "serial" */
    char rssi_json[256];               /* JSON file path for emulator */
    char rssi_modem_device[256];       /* AT+CSQ serial port, e.g. /dev/ttyUSB2 */

    /* event recorder */
    int   event_recorder_enabled;
    float event_brake_g;
    float event_collision_g;
    float event_accel_g;
    float event_rollover_deg;
    int   event_debounce_ms;

    /* network */
    char rtp_listen_addr[64];
    char rtp_client_addr[64];
    int  rtp_base_port;
    char command_socket[256];

    /* paths */
    char recovery_file[256];
    char checkpoint_file[256];
    char recovery_marker[256];
    char vaapi_device[128];

    /* logging */
    char log_level[16];
    char log_file[256];
    int  log_max_size_mb;
    int  log_backup_count;

    /* monitoring */
    int  low_storage_mb;
    int  critical_temperature;
    int  high_cpu_pct;
    int  high_memory_pct;

    /* export */
    int  export_default_fps;
    int  export_default_chunk_ms;
    int  export_preroll_ms;
    int  export_timeline_slot_ms;
    int  export_heartbeat_gap_ms;

    /* timing */
    int  main_loop_sleep_us;
    int  heartbeat_check_ms;
    int  default_timeout_ms;
    int  write_timeout_ms;

} tl_config_t;

/* Global config singleton (read-only after tl_config_load) */
extern const tl_config_t* g_cfg;

/*
 * Load configuration from YAML file.
 * If yaml_path is NULL or file not found, uses compiled-in defaults.
 * Returns 0 on success, -1 on parse error (defaults still loaded).
 * Thread-safe: must be called once from main thread before spawning workers.
 */
int tl_config_load(const char* yaml_path);

/*
 * Fill config with compiled-in defaults (no file needed).
 * Called automatically by tl_config_load if file is missing.
 */
void tl_config_defaults(tl_config_t* cfg);

/* Camera accessors */
int              tl_cfg_camera_count(void);
const tl_cam_t*  tl_cfg_camera(int index);  /* 0-based index */

/* Dump loaded config to stderr (for startup diagnostics) */
void tl_config_dump(void);

#ifdef __cplusplus
}
#endif

#endif /* TELEMETRY_CONFIG_H */
