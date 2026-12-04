
#ifndef COMMAND_SERVER_H
#define COMMAND_SERVER_H

#include "common.h"
#include "errors.h"
#include <stdint.h>
#include <stdbool.h>

// Command protocol
#define COMMAND_MAGIC 0x54454C45  // "TELE"
#define PROTOCOL_VERSION 1


// Command codes
typedef enum {
    CMD_GET_STATUS = 0x0001,
    CMD_GET_STORAGE_INFO = 0x0002,
    CMD_GET_HEALTH = 0x0003,
    CMD_EXPORT_VIDEO = 0x0004,
    CMD_EXPORT_TELEMETRY = 0x0101, 
    CMD_EXPORT_COMBINED = 0x0102,
    CMD_START_MAINTENANCE = 0x0200,
    CMD_STOP_MAINTENANCE = 0x0201,
    CMD_FORMAT_STORAGE = 0x0300,
    CMD_SYSTEM_CHECK = 0x0301,
    CMD_SET_SYNC_CONFIG = 0x0310,
    CMD_GET_SYNC_CONFIG = 0x0311,
    CMD_GET_TIMELINE_SLICE = 0x0312,
    CMD_GET_TIMELINE_SLICE_MULTI = 0x0313,
    CMD_GET_TIMELINE_INFO = 0x0314,
    CMD_TL_EXPORT_SLICE = 0x0315,
    CMD_SHUTDOWN_DAEMON = 0x0400,
    CMD_GET_LIVE_TELEMETRY = 0x500,
    CMD_GET_DATA_COUNTERS = 0x600,
    CMD_GET_TELEMETRY_RANGE = 0x0601,  /* telemetry request by time range */
    CMD_GET_INDEX_STATS = 0x0700,      /* get index statistics */
    CMD_REBUILD_INDEX = 0x0701,        /* force index rebuild */
    CMD_EVENT_MANUAL_TRIGGER = 0x0800, /* manual event trigger (driver button) */
    CMD_GET_EVENT_LIST = 0x0801,       /* get list of recorded events */
    CMD_READ_EVENT_BLOCK = 0x0802      /* read event block data by index */
} command_code_t;

#pragma pack(push, 1)
typedef struct sync_config_cmd_s
{
    uint8_t  mode;        /* 0=fsync, 1=fdatasync, 2=off */
    uint8_t  reserved[3];
    uint32_t interval_ms; /* sync period */
} sync_config_cmd_t;
#pragma pack(pop)

#pragma pack(push, 1)
typedef struct timeline_slice_cmd_s
{
    uint16_t stream_id;
    uint16_t reserved;
    uint64_t t0_ms;
    uint64_t t1_ms;
} timeline_slice_cmd_t;

typedef struct timeline_slice_multi_cmd_s
{
    uint16_t stream_count;   /* N */
    uint16_t reserved;
    uint64_t t0_ms;
    uint64_t t1_ms;
    /* followed in payload by: N * uint16_t stream_id */
} timeline_slice_multi_cmd_t;

/* Response data header for TL slice */
typedef struct timeline_slice_resp_s
{
    uint16_t stream_count;     /* 1 or N */
    uint16_t reserved;
    uint32_t bytes_per_stream; /* same for all streams in the response */
    uint32_t total_bytes;      /* bytes_per_stream * stream_count */
} timeline_slice_resp_t;

#pragma pack(push, 1)
/* CMD_TL_EXPORT_SLICE request */
typedef struct tl_export_slice_cmd_s
{
    uint16_t camera_id;   /* 0..MAX_CAMERAS-1 */
    uint16_t reserved;    /* 0 */
    uint64_t t0_ms;       /* inclusive */
    uint64_t t1_ms;       /* exclusive */
} tl_export_slice_cmd_t;

/* CMD_TL_EXPORT_SLICE response header, followed by 3 bitmasks */
typedef struct tl_export_slice_resp_s
{
    uint64_t t0_ms;        /* inclusive */
    uint64_t t1_ms;        /* exclusive */
    uint32_t slot_ms;      /* = TL_SLOT_MS (10) */
    uint32_t slots_count;  /* N */
    uint32_t mask_bytes;   /* (N + 7) / 8 */
    uint32_t flags;        /* 0 (reserved) */
    /* followed by: uint8_t video_bits[mask_bytes], audio_bits[mask_bytes], telem_bits[mask_bytes] */
} tl_export_slice_resp_t;
#pragma pack(pop)

#pragma pack(pop)

#pragma pack(push, 1)
typedef struct timeline_info_resp_s
{
    uint64_t base_time_ms;
    uint64_t total_slots;
    uint32_t slot_ms;
    uint16_t streams_total;
    uint16_t reserved;
    uint64_t write_slot;
    uint64_t epoch;
    uint64_t last_data_ts_ms; /* actual timestamp of last written data */
} timeline_info_resp_t;
#pragma pack(pop)

// Command header
typedef struct {
    uint32_t magic;
    uint16_t version;
    uint16_t command;
    uint32_t data_size;
    uint64_t timestamp;
    uint32_t checksum;
} command_header_t;

// Response header
typedef struct {
    command_header_t header;
    uint16_t result_code;
    uint32_t response_size;
    uint32_t reserved;
} response_header_t;

// Command data structures
typedef struct {
    uint32_t camera_mask;
    uint64_t start_time;
    uint64_t end_time;
    char output_path[256];
} export_video_cmd_t;

typedef struct {
    uint8_t include_gps;
    uint8_t include_sensors;
    uint8_t include_can;
    uint64_t start_time;
    uint64_t end_time;
    char output_path[256];
    char format[16];
} export_telemetry_cmd_t;

/* CMD_GET_TELEMETRY_RANGE request */
#pragma pack(push, 1)
typedef struct {
    uint64_t t0_ms;       /* inclusive */
    uint64_t t1_ms;       /* exclusive */
    uint8_t  include_gps;
    uint8_t  include_sensors;
    uint8_t  include_can;
    uint8_t  reserved;
} telemetry_range_cmd_t;

/* CMD_GET_TELEMETRY_RANGE response header */
typedef struct {
    uint64_t t0_ms;
    uint64_t t1_ms;
    uint32_t gps_count;       /* number of GPS records */
    uint32_t sensors_count;   /* number of sensor records */
    uint32_t can_count;       /* number of CAN records */
    uint32_t gps_size;        /* sizeof(gps_data_t) */
    uint32_t sensors_size;    /* sizeof(sensors_data_t) */
    uint32_t can_size;        /* sizeof(can_data_t) */
    /* followed by: gps_data_t[gps_count], sensors_data_t[sensors_count], can_data_t[can_count] */
} telemetry_range_resp_t;

/* CMD_GET_INDEX_STATS response */
typedef struct {
    uint32_t total_entries;
    uint32_t entries_per_camera[MAX_CAMERAS];
    uint64_t global_min_timestamp;
    uint64_t global_max_timestamp;
    uint64_t checkpoint_seq;
    uint8_t  overflow_pending;
    uint8_t  reserved[7];
    /* Extended: per-camera min/max timestamps */
    uint64_t cam_min_timestamp[MAX_CAMERAS];
    uint64_t cam_max_timestamp[MAX_CAMERAS];
} index_stats_resp_t;
#pragma pack(pop)



// Server initialization and management
int command_server_start(void);
int command_server_stop(void);
bool command_server_is_running(void);

// Command handlers
int handle_get_status(command_header_t* cmd, uint8_t** response, uint32_t* response_size);
int handle_get_storage_info(command_header_t* cmd, uint8_t** response, uint32_t* response_size);
int handle_get_data_counters(command_header_t* cmd, uint8_t** response, uint32_t* response_size);
int handle_get_health(command_header_t* cmd, uint8_t** response, uint32_t* response_size);
int handle_export_video(command_header_t* cmd, uint8_t** response, uint32_t* response_size);
int handle_export_telemetry(command_header_t* cmd, uint8_t** response, uint32_t* response_size);
int handle_export_combined(command_header_t* cmd, uint8_t** response, uint32_t* response_size);
int handle_start_maintenance(command_header_t* cmd, uint8_t** response, uint32_t* response_size);
int handle_stop_maintenance(command_header_t* cmd, uint8_t** response, uint32_t* response_size);
int handle_format_storage(command_header_t* cmd, uint8_t** response, uint32_t* response_size);
int handle_system_check(command_header_t* cmd, uint8_t** response, uint32_t* response_size);
int handle_get_live_telemetry(command_header_t* cmd, uint8_t** response, uint32_t* response_size);
int handle_get_timeline_slice(command_header_t* cmd, uint8_t** response, uint32_t* response_size);
int handle_get_timeline_slice_multi(command_header_t* cmd, uint8_t** response, uint32_t* response_size);
int handle_get_timeline_info(command_header_t* cmd, uint8_t** response, uint32_t* response_size);
int handle_get_telemetry_range(command_header_t* cmd, uint8_t** response, uint32_t* response_size);
int handle_get_index_stats(command_header_t* cmd, uint8_t** response, uint32_t* response_size);
int handle_rebuild_index(command_header_t* cmd, uint8_t** response, uint32_t* response_size);

#endif // COMMAND_SERVER_H
