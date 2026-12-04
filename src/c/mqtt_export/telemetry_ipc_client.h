#ifndef TELEMETRY_IPC_CLIENT_H
#define TELEMETRY_IPC_CLIENT_H

#include <stdint.h>
#include <stddef.h>

/* Minimal IPC client for querying the telemetry daemon via Unix socket.
 * Protocol: send command_header_t → recv response_header_t + payload. */

#define IPC_MAGIC       0x54454C45  /* "TELE" */
#define IPC_VERSION     1

/* Command IDs (subset used by the bridge) */
#define CMD_GET_STATUS          0x0001
#define CMD_GET_STORAGE_INFO    0x0002
#define CMD_GET_HEALTH          0x0003
#define CMD_GET_LIVE_TELEMETRY  0x0500
#define CMD_GET_DATA_COUNTERS   0x0600

/* --- Wire structures (must match daemon's common.h / command_server.h) --- */
/* NOTE: NO #pragma pack here — daemon structs use natural alignment. */

typedef struct {
    uint32_t magic;
    uint16_t version;
    uint16_t command;
    uint32_t data_size;
    uint64_t timestamp;
    uint32_t checksum;
} ipc_command_header_t;

typedef struct {
    ipc_command_header_t header;
    uint16_t result_code;
    uint32_t response_size;
    uint32_t reserved;
} ipc_response_header_t;

/* System status (CMD_GET_STATUS response) */
typedef struct {
    uint64_t uptime;
    uint64_t free_space_mb;
    uint32_t active_cameras;
    uint32_t total_errors;
    uint8_t  system_health;
    uint8_t  maintenance_mode;
    uint16_t reserved;
    uint32_t camera_active_mask;
} ipc_system_status_t;

/* Health (CMD_GET_HEALTH response) */
typedef struct {
    uint8_t storage_health;
    uint8_t memory_health;
    uint8_t cpu_health;
    uint8_t network_health;
    uint8_t temperature_health;
    uint8_t overall_health;
    uint8_t gpu_health;
    uint8_t net_health;
} ipc_health_report_t;

/* Storage (CMD_GET_STORAGE_INFO response) */
typedef struct {
    uint64_t total_size;
    uint64_t used_size;
    uint64_t free_size;
    uint32_t sector_size;
    uint8_t  max_cameras;
    uint8_t  initialized;
    uint8_t  reserved[2];
} ipc_storage_info_t;

/* Data counters (CMD_GET_DATA_COUNTERS response) */
typedef struct {
    uint64_t total_video_chunks;
    uint64_t total_video_bytes;
    uint64_t total_audio_chunks;
    uint64_t total_audio_bytes;
    uint64_t total_gps_records;
    uint64_t total_gps_bytes;
    uint64_t total_sensors_records;
    uint64_t total_sensors_bytes;
    uint64_t total_can_records;
    uint64_t total_can_bytes;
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
    uint64_t video_frames_enqueued;
    uint64_t video_frames_written;
    uint64_t video_frames_dropped;
    uint64_t reserved[4];
} ipc_data_counters_t;

/* GPS data (must match gps_data_t in common.h, 72 bytes) */
typedef struct {
    uint64_t timestamp;
    double   latitude;
    double   longitude;
    double   altitude;
    double   speed;
    double   course;
    float    h_accuracy;
    float    v_accuracy;
    float    speed_accuracy;
    float    pdop;
    uint8_t  satellites;
    uint8_t  fix_type;
    uint8_t  reserved[6];
} ipc_gps_data_t;

/* Sensor data */
typedef struct {
    uint64_t timestamp;
    float    acceleration_x;
    float    acceleration_y;
    float    acceleration_z;
    float    gyro_x;          // roll rate, deg/s
    float    gyro_y;          // pitch rate, deg/s
    float    gyro_z;          // yaw rate, deg/s
    float    temperature;
    float    humidity;
    float    pressure;        // atmospheric pressure, hPa (mbar)
    uint8_t  sensor_count;
    float    additional_sensors[10];
} ipc_sensors_data_t;

/* CAN decoded snapshot (mirrors can_data_t from common.h, 40 bytes) */
typedef struct __attribute__((packed)) {
    uint32_t timestamp_ms;
    float    speed_kmh;
    float    rpm;
    float    throttle_pct;
    float    brake_pct;
    float    fuel_pct;
    float    coolant_temp_c;
    float    oil_temp_c;
    float    steering_angle_deg;
    uint8_t  turn_signals;
    uint8_t  door_status;
    uint16_t valid_mask;
} ipc_can_data_t;              /* 40 bytes */

/* RSSI (cellular signal strength) */
typedef struct {
    uint64_t timestamp;
    int16_t  rssi_dbm;
    uint8_t  signal_bars;
    uint8_t  csq_raw;
    uint8_t  reserved[4];
} ipc_rssi_data_t;

/* Live telemetry snapshot (CMD_GET_LIVE_TELEMETRY response) */
typedef struct {
    uint64_t            snapshot_time_ms;
    int                 gps_valid;
    ipc_gps_data_t      gps;
    int               sensors_valid;
    ipc_sensors_data_t sensors;
    int               can_valid;
    ipc_can_data_t    can;
    int               rssi_valid;
    ipc_rssi_data_t   rssi;
} ipc_live_telemetry_t;

/* --- API --- */

/* Connect to daemon Unix socket. Returns fd >= 0 on success, -1 on error. */
int ipc_connect(const char *socket_path);

/* Send a command with optional payload, receive response into caller-provided buffer.
 * Returns 0 on success, -1 on error. resp_buf must be at least resp_buf_size bytes. */
int ipc_send_command(int fd, uint16_t cmd_id,
                     const void *payload, uint32_t payload_size,
                     void *resp_buf, uint32_t resp_buf_size,
                     uint32_t *actual_resp_size);

/* Close connection. */
void ipc_close(int fd);

/* Convenience wrappers: return 0 on success, -1 on error. */
int ipc_get_status(const char *sock, ipc_system_status_t *out);
int ipc_get_health(const char *sock, ipc_health_report_t *out);
int ipc_get_storage(const char *sock, ipc_storage_info_t *out);
int ipc_get_counters(const char *sock, ipc_data_counters_t *out);
int ipc_get_live_telemetry(const char *sock, ipc_live_telemetry_t *out);

#endif /* TELEMETRY_IPC_CLIENT_H */
