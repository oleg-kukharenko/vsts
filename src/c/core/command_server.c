#include "command_server.h"
#include "logger.h"
#include "system_log.h"
#include "storage_manager.h"
#include "raw_storage.h"
#include "camera_state.h"
#include "export_manager.h"
#include "system_monitor.h"
#include "common_utils.h"
#include "common.h"
#include "errors.h"
#include "event_recorder.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <pthread.h>
#include <errno.h>
#include <sys/stat.h>
#include <signal.h>
#include <fcntl.h>
#include <sys/time.h>
#include <poll.h>

/* Socket in /tmp/ — protected against symlink attacks at bind time.
   Production: consider /run/user/<uid>/ or configurable path. */
#define SOCKET_PATH "/tmp/telemetry_daemon.sock"
#define MAX_CLIENTS 10
#define BUFFER_SIZE 4096


static int server_socket = -1;
static volatile int server_running = 0;
static pthread_t server_thread;
static pthread_mutex_t client_mutex = PTHREAD_MUTEX_INITIALIZER;

/*
 * TL-RPC serialization (safe-mode):
 * TL operations (tlinfo/tllast/tlmulti) were historically not fully thread-safe.
 * Under concurrent load this caused hangs/timeouts.
 * TL commands are serialized at the command_server level.
 *
 * Can be disabled via env TL_RPC_SERIALIZE=0 (enabled by default).
 * For diagnostics: TL_RPC_TRACE=1.
 */
static pthread_mutex_t g_tl_rpc_mutex = PTHREAD_MUTEX_INITIALIZER;
static uint64_t g_tl_req_seq = 0;

/* weak: defined in daemon's main.c */
extern pthread_t g_main_thread __attribute__((weak));

extern int raw_storage_tl_export_slice_masks(uint16_t camera_id,
                                             uint64_t t0_ms,
                                             uint64_t t1_ms,
                                             uint8_t *video_bits,
                                             uint8_t *audio_bits,
                                             uint8_t *telem_bits,
                                             uint32_t slots_count,
                                             uint32_t mask_bytes);

/* --- TL_EXPORT_SLICE helpers forward decl (avoid implicit declaration) --- */
static uint64_t tl_export_max_ms(void);
static void fill_presence_from_2bit(const uint8_t *two_bits, uint32_t slots, uint8_t *dst1);
static void or_presence_from_2bit(const uint8_t *two_bits, uint32_t slots, uint8_t *dst1);
/*----------------------------------------------------------------------------*/
static int is_tl_command(uint16_t cmd)
{
    return (cmd == CMD_GET_TIMELINE_INFO ||
            cmd == CMD_GET_TIMELINE_SLICE ||
            cmd == CMD_GET_TIMELINE_SLICE_MULTI ||
            cmd == CMD_TL_EXPORT_SLICE);
}

static int tl_rpc_serialize_enabled(void)
{
    const char *e = getenv("TL_RPC_SERIALIZE");
    if (!e || e[0] == '\0') return 1;
    if (strcmp(e, "0") == 0 || strcasecmp(e, "false") == 0 || strcasecmp(e, "no") == 0) return 0;
    return 1;
}

static int tl_rpc_trace_enabled(void)
{
    const char *e = getenv("TL_RPC_TRACE");
    if (!e || e[0] == '\0') return 0;
    return (strcmp(e, "0") != 0);
}

static int send_all_with_timeout(int fd, const void *buf, size_t len)
{
    const uint8_t *p = (const uint8_t *)buf;
    size_t left = len;

    while (left > 0) {
        ssize_t rc = send(fd, p, left, MSG_NOSIGNAL);
        if (rc > 0) {
            p += (size_t)rc;
            left -= (size_t)rc;
            continue;
        }
        if (rc == 0) {
            return -1; /* peer closed */
        }

        /* rc < 0 */
        if (errno == EINTR) continue;

        if (errno == EAGAIN || errno == EWOULDBLOCK) {
            return -2; /* timeout/backpressure */
        }

        return -1;
    }

    return 0;
}

// Validate command header
static int validate_command_header(const command_header_t* header) {
    if (header->magic != COMMAND_MAGIC) {
        log_error("Invalid command magic: 0x%08X", header->magic);
        return ERROR_INVALID_PARAMETER;
    }
    
    if (header->version != PROTOCOL_VERSION) {
        log_error("Unsupported protocol version: %d", header->version);
        return ERROR_INVALID_PARAMETER;
    }
    
    // Verify checksum
    uint32_t saved_checksum = header->checksum;
    command_header_t temp_header = *header;
    temp_header.checksum = 0;
    
    uint32_t calculated_checksum = calculate_checksum((uint8_t*)&temp_header, sizeof(temp_header));
    if (saved_checksum != calculated_checksum) {
        log_error("Command checksum mismatch: saved=0x%08X, calculated=0x%08X", 
                 saved_checksum, calculated_checksum);
        return ERROR_INVALID_PARAMETER;
    }
    
    return SUCCESS;
}

// Create response header
static void create_response_header(response_header_t* response, const command_header_t* request, 
                                 uint16_t result_code, uint32_t response_size) {
    memcpy(&response->header, request, sizeof(command_header_t));
    response->result_code = result_code;
    response->response_size = response_size;
    response->reserved = 0;
}

// Handle GET_STATUS command
int handle_get_status(command_header_t* cmd, uint8_t** response, uint32_t* response_size) {
    system_status_t status;
    
    // Get current system status
    if (system_monitor_get_status(&status) != SUCCESS) {
        return ERROR_INVALID_PARAMETER;
    }
    
    // Allocate memory for response
    *response_size = sizeof(response_header_t) + sizeof(system_status_t);
    *response = malloc(*response_size);
    if (!*response) {
        return ERROR_OUT_OF_MEMORY;
    }
    
    // Fill response header
    response_header_t* resp_header = (response_header_t*)*response;
    create_response_header(resp_header, cmd, SUCCESS, sizeof(system_status_t));
    
    // Copy status data
    system_status_t* status_data = (system_status_t*)(*response + sizeof(response_header_t));
    memcpy(status_data, &status, sizeof(system_status_t));
    
    log_debug("Status command handled successfully");
    return SUCCESS;
}

// Send Timeline info to client
int handle_get_timeline_info(command_header_t* cmd, uint8_t** response, uint32_t* response_size)
{
    (void)cmd;

    timeline_info_t ti;
    int rc = raw_storage_timeline_get_info(&ti);
    if (rc != SUCCESS)
    {
        /* return error in header without payload */
        *response_size = (uint32_t)sizeof(response_header_t);
        *response = (uint8_t*)malloc(*response_size);
        if (!*response) return ERROR_OUT_OF_MEMORY;

        response_header_t* rh = (response_header_t*)*response;
        create_response_header(rh, cmd, (uint16_t)rc, 0);
        return SUCCESS;
    }

    *response_size = (uint32_t)(sizeof(response_header_t) + sizeof(timeline_info_resp_t));
    *response = (uint8_t*)malloc(*response_size);
    if (!*response) return ERROR_OUT_OF_MEMORY;

    response_header_t* rh = (response_header_t*)*response;
    create_response_header(rh, cmd, SUCCESS, (uint32_t)sizeof(timeline_info_resp_t));

    timeline_info_resp_t* out = (timeline_info_resp_t*)(*response + sizeof(response_header_t));
    out->base_time_ms     = ti.base_time_ms;
    out->total_slots      = ti.total_slots;
    out->slot_ms          = ti.slot_ms;
    out->streams_total    = ti.streams_total;
    out->reserved         = 0;
    out->write_slot       = ti.write_slot;
    out->epoch            = ti.epoch;
    out->last_data_ts_ms  = ti.last_data_ts_ms;

    return SUCCESS;
}

// Handle GET_STORAGE_INFO command
int handle_get_storage_info(command_header_t* cmd, uint8_t** response, uint32_t* response_size) {
    storage_info_t info;
    
    if (raw_storage_get_info(&info) != SUCCESS) {
        return ERROR_STORAGE_NOT_READY;
    }
    
    *response_size = sizeof(response_header_t) + sizeof(storage_info_t);
    *response = malloc(*response_size);
    if (!*response) {
        return ERROR_OUT_OF_MEMORY;
    }
    
    response_header_t* resp_header = (response_header_t*)*response;
    create_response_header(resp_header, cmd, SUCCESS, sizeof(storage_info_t));
    
    storage_info_t* info_data = (storage_info_t*)(*response + sizeof(response_header_t));
    memcpy(info_data, &info, sizeof(storage_info_t));
    
    log_debug("Storage info command handled successfully");
    return SUCCESS;
}

// Handle GET_DATA_COUNTERS command
int handle_get_data_counters(command_header_t* cmd, uint8_t** response, uint32_t* response_size) {
    data_counters_t counters;
    
    if (raw_storage_get_data_counters(&counters) != SUCCESS) {
        return ERROR_STORAGE_NOT_READY;
    }

    log_debug("DBG COUNTERS: v_chunks=%llu v_bytes=%llu v_bps=%.3f v_cps=%.3f",
             (unsigned long long)counters.total_video_chunks,
             (unsigned long long)counters.total_video_bytes,
             counters.video_bytes_per_sec,
             counters.video_chunks_per_sec);

    *response_size = sizeof(response_header_t) + sizeof(data_counters_t);
    *response = malloc(*response_size);
    if (!*response) {
        return ERROR_OUT_OF_MEMORY;
    }
    
    response_header_t* resp_header = (response_header_t*)*response;
    create_response_header(resp_header, cmd, SUCCESS, sizeof(data_counters_t));
    
    data_counters_t* out = (data_counters_t*)(*response + sizeof(response_header_t));
    memcpy(out, &counters, sizeof(data_counters_t));
    
    log_debug("Data counters command handled successfully");
    return SUCCESS;
}


// Handle GET_HEALTH command
int handle_get_health(command_header_t* cmd, uint8_t** response, uint32_t* response_size) {
    system_health_report_t health;
    
    if (system_monitor_get_health_report(&health) != SUCCESS) {
        return ERROR_INVALID_PARAMETER;
    }
    
    *response_size = sizeof(response_header_t) + sizeof(system_health_report_t);
    *response = malloc(*response_size);
    if (!*response) {
        return ERROR_OUT_OF_MEMORY;
    }
    
    response_header_t* resp_header = (response_header_t*)*response;
    create_response_header(resp_header, cmd, SUCCESS, sizeof(system_health_report_t));
    
    system_health_report_t* health_data = (system_health_report_t*)(*response + sizeof(response_header_t));
    memcpy(health_data, &health, sizeof(system_health_report_t));
    
    log_debug("Health check command handled successfully");
    return SUCCESS;
}

// Handle EXPORT_VIDEO command
int handle_export_video(command_header_t* cmd, uint8_t** response, uint32_t* response_size) {
    // Wire payload format (see telemetry_protocol.py):
    // <I Q Q> + 256 bytes path
    const uint32_t MIN_EXPORT_VIDEO_SIZE = 4u + 8u + 8u + 256u;

    if (cmd->data_size < MIN_EXPORT_VIDEO_SIZE) {
        log_error("Invalid export video command size: %u (expected >= %u)",
                  cmd->data_size, MIN_EXPORT_VIDEO_SIZE);
        return ERROR_INVALID_PARAMETER;
    }

    const uint8_t* p = (const uint8_t*)(cmd + 1);

    uint32_t camera_mask = 0;
    uint64_t start_time = 0;
    uint64_t end_time = 0;
    char output_path_local[256];

    // Read fields in the exact order Python packs them:
    memcpy(&camera_mask, p, sizeof(uint32_t));
    p += sizeof(uint32_t);

    // handle_export_video()
    memcpy(&start_time, p, sizeof(uint64_t));
    p += sizeof(uint64_t);
    memcpy(&end_time, p, sizeof(uint64_t));
    p += sizeof(uint64_t);

    // Read 256 bytes of export path (as sent by Python)
    memset(output_path_local, 0, sizeof(output_path_local));
    memcpy(output_path_local, p, sizeof(output_path_local) - 1);
    // p += 256;  // can advance if more fields follow
    // Ensure null-terminator
    output_path_local[sizeof(output_path_local) - 1] = '\0';

    uint64_t start_ms = start_time;
    uint64_t end_ms   = end_time;

    /* Read optional flags (extended payload, backward-compatible) */
    uint32_t export_flags = 0;
    if (cmd->data_size >= MIN_EXPORT_VIDEO_SIZE + sizeof(uint32_t)) {
        const uint8_t* fp = (const uint8_t*)(cmd + 1) + MIN_EXPORT_VIDEO_SIZE;
        memcpy(&export_flags, fp, sizeof(uint32_t));
        log_info("EXPORT_VIDEO: extended flags=0x%08X", export_flags);
    }

    export_request_t request = {
        .start_time     = start_ms,
        .end_time       = end_ms,
        .camera_mask    = camera_mask,
        .include_audio  = 1,
        .include_gps    = 0,
        .include_sensors= 0,
        .include_can    = 0,
        .skip_sidecars  = (export_flags & 0x01) ? 1 : 0,
        .output_path    = output_path_local
    };

    const char* last = strrchr(output_path_local, '/');
    last = last ? (last + 1) : output_path_local;

    log_debug("EXPORT_VIDEO IN: data_size=%u cam_mask=0x%08X start_ms=%llu end_ms=%llu dur_ms=%lld path='%s' last='%s'",
              cmd->data_size,
              camera_mask,
              (unsigned long long)start_ms,
              (unsigned long long)end_ms,
              (long long)(end_ms - start_ms),
              output_path_local,
              last);

    log_info("EXPORT_VIDEO: cam_mask=0x%08X, start_ms=%llu, end_ms=%llu, base_path=\"%s\"",
             camera_mask,
             (unsigned long long)start_time,
             (unsigned long long)end_time,
             output_path_local);

    int result = export_manager_create_video_with_audio(&request);

    // Create response (header only)
    *response_size = sizeof(response_header_t);
    *response = malloc(*response_size);
    if (!*response) {
        return ERROR_OUT_OF_MEMORY;
    }

    response_header_t* resp_header = (response_header_t*)*response;
    create_response_header(resp_header, cmd, result, 0);

    if (result == SUCCESS) {
        log_info("Video export completed: %s", output_path_local);
    } else {
        log_error("Video export failed: %d", result);
    }

    return SUCCESS;
}

// Handle EXPORT_TELEMETRY command
int handle_export_telemetry(command_header_t* cmd, uint8_t** response, uint32_t* response_size) {
    if (cmd->data_size != sizeof(export_telemetry_cmd_t)) {
        log_error("Invalid export telemetry command size: %u", cmd->data_size);
        return ERROR_INVALID_PARAMETER;
    }
    
    export_telemetry_cmd_t* export_cmd = (export_telemetry_cmd_t*)(cmd + 1);
    
    export_request_t request = {
        .start_time = export_cmd->start_time,
        .end_time   = export_cmd->end_time,
        .camera_mask = 0,
        .include_audio = 0,
        .include_gps = export_cmd->include_gps,
        .include_sensors = export_cmd->include_sensors,
        .include_can = export_cmd->include_can,
        .output_path = export_cmd->output_path
    };
    
    int result = export_manager_create_data_export(&request, export_cmd->format);
    
    *response_size = sizeof(response_header_t);
    *response = malloc(*response_size);
    if (!*response) {
        return ERROR_OUT_OF_MEMORY;
    }
    
    response_header_t* resp_header = (response_header_t*)*response;
    create_response_header(resp_header, cmd, result, 0);
    
    if (result == SUCCESS) {
        log_info("Telemetry export completed: %s", export_cmd->output_path);
    } else {
        log_error("Telemetry export failed: %d", result);
    }
    
    return SUCCESS;
}

// Handle EXPORT_COMBINED command
int handle_export_combined(command_header_t* cmd, uint8_t** response, uint32_t* response_size) {
    if (cmd->data_size != sizeof(export_telemetry_cmd_t)) {
        log_error("Invalid export combined command size: %u", cmd->data_size);
        return ERROR_INVALID_PARAMETER;
    }
    
    export_telemetry_cmd_t* export_cmd = (export_telemetry_cmd_t*)(cmd + 1);
    
    export_request_t request = {
        .start_time = export_cmd->start_time,
        .end_time   = export_cmd->end_time,
        .camera_mask = 0xFFFFF, // All cameras
        .include_audio = 1,
        .include_gps = export_cmd->include_gps,
        .include_sensors = export_cmd->include_sensors,
        .include_can = export_cmd->include_can,
        .output_path = export_cmd->output_path
    };
    
    int result = export_manager_create_combined_export(&request);
    
    *response_size = sizeof(response_header_t);
    *response = malloc(*response_size);
    if (!*response) {
        return ERROR_OUT_OF_MEMORY;
    }
    
    response_header_t* resp_header = (response_header_t*)*response;
    create_response_header(resp_header, cmd, result, 0);
    
    if (result == SUCCESS) {
        log_info("Combined export completed: %s", export_cmd->output_path);
    } else {
        log_error("Combined export failed: %d", result);
    }
    
    return SUCCESS;
}

// Handle START_MAINTENANCE command
int handle_start_maintenance(command_header_t* cmd, uint8_t** response, uint32_t* response_size) {
    log_info("Maintenance mode activated by command");
    system_log_add_entry(EVENT_TYPE_MAINTENANCE, 0, SEVERITY_INFO, 
                        "Maintenance mode activated via command");
    
    // TODO: maintenance mode transition logic
    // e.g., pause data recording
    
    *response_size = sizeof(response_header_t);
    *response = malloc(*response_size);
    if (!*response) {
        return ERROR_OUT_OF_MEMORY;
    }
    
    response_header_t* resp_header = (response_header_t*)*response;
    create_response_header(resp_header, cmd, SUCCESS, 0);
    
    return SUCCESS;
}

// Handle STOP_MAINTENANCE command
int handle_stop_maintenance(command_header_t* cmd, uint8_t** response, uint32_t* response_size) {
    log_info("Maintenance mode deactivated by command");
    system_log_add_entry(EVENT_TYPE_MAINTENANCE, 0, SEVERITY_INFO, 
                        "Maintenance mode deactivated via command");
    
    // TODO: return to normal operation mode
    
    *response_size = sizeof(response_header_t);
    *response = malloc(*response_size);
    if (!*response) {
        return ERROR_OUT_OF_MEMORY;
    }
    
    response_header_t* resp_header = (response_header_t*)*response;
    create_response_header(resp_header, cmd, SUCCESS, 0);
    
    return SUCCESS;
}

// Handle FORMAT_STORAGE command
int handle_format_storage(command_header_t* cmd, uint8_t** response, uint32_t* response_size) {
    log_warn("Storage format command received");
    system_log_add_entry(EVENT_TYPE_MAINTENANCE, 0, SEVERITY_WARNING, 
                        "Storage format command received");
    
    // In production, additional safety checks should be performed here
    int result = raw_storage_format(STORAGE_DEVICE_PATH, STORAGE_TOTAL_SECTORS, STORAGE_SECTOR_SIZE);
    
    *response_size = sizeof(response_header_t);
    *response = malloc(*response_size);
    if (!*response) {
        return ERROR_OUT_OF_MEMORY;
    }
    
    response_header_t* resp_header = (response_header_t*)*response;
    create_response_header(resp_header, cmd, result, 0);
    
    if (result == SUCCESS) {
        log_info("Storage formatted successfully");
        system_log_add_entry(EVENT_TYPE_MAINTENANCE, 0, SEVERITY_INFO,
                            "Storage formatted successfully");
    } else {
        log_error("Storage format failed: %d", result);
        system_log_add_entry(EVENT_TYPE_MAINTENANCE, 0, SEVERITY_ERROR,
                            "Storage format failed");
    }

    // Return actual format result so the caller can decide whether shutdown is needed
    return result;
}

// Handle SYSTEM_CHECK command
int handle_system_check(command_header_t* cmd, uint8_t** response, uint32_t* response_size) {
    log_info("System check command received");
    
    // Perform comprehensive system check
    int storage_health = raw_storage_health_check();
    int data_integrity = raw_storage_verify_data_integrity();
    
    uint8_t overall_health = (storage_health == SUCCESS && data_integrity == SUCCESS) ? 1 : 0;
    
    *response_size = sizeof(response_header_t) + sizeof(uint8_t);
    *response = malloc(*response_size);
    if (!*response) {
        return ERROR_OUT_OF_MEMORY;
    }
    
    response_header_t* resp_header = (response_header_t*)*response;
    create_response_header(resp_header, cmd, SUCCESS, sizeof(uint8_t));
    
    uint8_t* health_data = (uint8_t*)(*response + sizeof(response_header_t));
    *health_data = overall_health;
    
    if (overall_health) {
        log_info("System check passed");
        system_log_add_entry(EVENT_TYPE_MAINTENANCE, 0, SEVERITY_INFO, 
                            "System check passed");
    } else {
        log_error("System check failed: storage=%d, integrity=%d", 
                 storage_health, data_integrity);
        system_log_add_entry(EVENT_TYPE_MAINTENANCE, 0, SEVERITY_ERROR, 
                            "System check failed");
    }
    
    return SUCCESS;
}

int handle_get_timeline_slice(command_header_t* cmd, uint8_t** response, uint32_t* response_size)
{
    if (cmd->data_size != sizeof(timeline_slice_cmd_t))
    {
        log_error("CMD_GET_TIMELINE_SLICE: invalid payload size=%u expected=%zu",
                  cmd->data_size, sizeof(timeline_slice_cmd_t));
        return ERROR_INVALID_PARAMETER;
    }

    const timeline_slice_cmd_t* in = (const timeline_slice_cmd_t*)(cmd + 1);

    size_t need = 0;
    int rc = raw_storage_timeline_read_state_slice(in->stream_id, in->t0_ms, in->t1_ms,
                                                   NULL, 0, &need);
    if (rc != SUCCESS && rc != ERROR_BUFFER_TOO_SMALL)
    {
        log_error("CMD_GET_TIMELINE_SLICE: read_size failed rc=%d", rc);
        return rc;
    }
    if (need == 0)
    {
        /* empty interval -- return headers only */
        *response_size = (uint32_t)(sizeof(response_header_t) + sizeof(timeline_slice_resp_t));
        *response = (uint8_t*)malloc(*response_size);
        if (!*response) return ERROR_OUT_OF_MEMORY;

        response_header_t* rh = (response_header_t*)*response;
        create_response_header(rh, cmd, SUCCESS, (uint32_t)sizeof(timeline_slice_resp_t));

        timeline_slice_resp_t* out = (timeline_slice_resp_t*)(*response + sizeof(response_header_t));
        out->stream_count = 1;
        out->reserved = 0;
        out->bytes_per_stream = 0;
        out->total_bytes = 0;

        return SUCCESS;
    }

    const size_t resp_payload = sizeof(timeline_slice_resp_t) + need;

    *response_size = (uint32_t)(sizeof(response_header_t) + resp_payload);
    *response = (uint8_t*)malloc(*response_size);
    if (!*response) return ERROR_OUT_OF_MEMORY;

    response_header_t* rh = (response_header_t*)*response;
    create_response_header(rh, cmd, SUCCESS, (uint32_t)resp_payload);

    timeline_slice_resp_t* out = (timeline_slice_resp_t*)(*response + sizeof(response_header_t));
    out->stream_count = 1;
    out->reserved = 0;
    out->bytes_per_stream = (uint32_t)need;
    out->total_bytes = (uint32_t)need;

    uint8_t* buf = (uint8_t*)(out + 1);

    rc = raw_storage_timeline_read_state_slice(in->stream_id, in->t0_ms, in->t1_ms,
                                               buf, need, NULL);
    if (rc != SUCCESS)
    {
        log_error("CMD_GET_TIMELINE_SLICE: read failed rc=%d", rc);
        /* response already allocated -- just set error code in header */
        rh->result_code = (uint16_t)rc;
        out->bytes_per_stream = 0;
        out->total_bytes = 0;
    }

    return SUCCESS;
}

/* 2-bit slot state -> 1-bit "has data" */
static inline int tl_get_2bit(const uint8_t *buf, uint32_t i)
{
    const uint32_t bit = i * 2u;
    const uint32_t byte = bit >> 3;
    const uint32_t off  = bit & 7u;
    return (buf[byte] >> off) & 0x3;
}

static inline void tl_set_1bit(uint8_t *buf, uint32_t i)
{
    buf[i >> 3] |= (uint8_t)(1u << (i & 7u));
}

static void tl_convert_2bit_to_1bit_presence(const uint8_t *in2,
                                             uint32_t slots,
                                             uint8_t *out1)
{
    memset(out1, 0, (size_t)((slots + 7u) / 8u));
    for (uint32_t i = 0; i < slots; i++)
    {
        if (tl_get_2bit(in2, i) != 0)
            tl_set_1bit(out1, i);
    }
}

int handle_tl_export_slice(command_header_t* cmd, uint8_t** response, uint32_t* response_size)
{
    if (cmd->data_size != sizeof(tl_export_slice_cmd_t))
    {
        log_error("CMD_TL_EXPORT_SLICE: invalid payload size=%u expected=%zu",
                  cmd->data_size, sizeof(tl_export_slice_cmd_t));
        return ERROR_INVALID_PARAMETER;
    }

    const tl_export_slice_cmd_t* in = (const tl_export_slice_cmd_t*)(cmd + 1);

    if (in->camera_id >= MAX_CAMERAS)
    {
        log_error("CMD_TL_EXPORT_SLICE: invalid camera_id=%u", (unsigned)in->camera_id);
        return ERROR_INVALID_PARAMETER;
    }

    const uint64_t t0 = in->t0_ms;
    const uint64_t t1 = in->t1_ms;

    if (t1 <= t0)
    {
        log_error("CMD_TL_EXPORT_SLICE: invalid range t0=%llu t1=%llu",
                  (unsigned long long)t0, (unsigned long long)t1);
        return ERROR_INVALID_TIMESTAMP;
    }

    const uint64_t slot_ms = (uint64_t)TIMELINE_SLOT_MS;

    if (((t1 - t0) % slot_ms) != 0)
    {
        log_error("CMD_TL_EXPORT_SLICE: range not aligned to slot_ms=%llu: t0=%llu t1=%llu",
                  (unsigned long long)slot_ms,
                  (unsigned long long)t0,
                  (unsigned long long)t1);
        return ERROR_INVALID_TIMESTAMP;
    }

    const uint64_t dur_ms = (t1 - t0);
    const uint64_t max_ms = tl_export_max_ms();
    if (dur_ms > max_ms)
    {
        log_error("CMD_TL_EXPORT_SLICE: duration too big dur_ms=%llu max_ms=%llu",
                  (unsigned long long)dur_ms, (unsigned long long)max_ms);
        return ERROR_INVALID_PARAMETER;
    }

    const uint32_t slots = (uint32_t)(dur_ms / slot_ms);
    if (slots == 0)
    {
        log_error("CMD_TL_EXPORT_SLICE: zero slots");
        return ERROR_INVALID_PARAMETER;
    }

    /* Validate requested window is fully inside TL valid_range */
    timeline_info_t info;
    int irc = raw_storage_timeline_get_info(&info);
    if (irc != SUCCESS)
    {
        log_error("CMD_TL_EXPORT_SLICE: timeline_get_info failed rc=%d", irc);
        return irc;
    }

    const uint64_t tl_min = (uint64_t)info.base_time_ms;
    const uint64_t tl_max_excl = tl_min + (uint64_t)info.total_slots * (uint64_t)info.slot_ms;

    if (info.slot_ms != (uint32_t)slot_ms)
    {
        log_error("CMD_TL_EXPORT_SLICE: slot_ms mismatch daemon=%u expected=%llu",
                  (unsigned)info.slot_ms, (unsigned long long)slot_ms);
        return ERROR_INVALID_DATA;
    }

    if (t0 < tl_min || t1 > tl_max_excl)
    {
        log_error("CMD_TL_EXPORT_SLICE: range out of TL window: req=[%llu..%llu) tl=[%llu..%llu)",
                  (unsigned long long)t0, (unsigned long long)t1,
                  (unsigned long long)tl_min, (unsigned long long)tl_max_excl);
        return ERROR_INVALID_TIMESTAMP;
    }

    const uint32_t mask_bytes = (uint32_t)((slots + 7u) / 8u);
    const uint64_t resp_payload =
        (uint64_t)sizeof(tl_export_slice_resp_t) + (uint64_t)mask_bytes * 3ULL;

    if (resp_payload > (uint64_t)(16ULL * 1024ULL * 1024ULL))
    {
        log_error("CMD_TL_EXPORT_SLICE: payload too big=%llu", (unsigned long long)resp_payload);
        return ERROR_INVALID_PARAMETER;
    }

    *response_size = (uint32_t)(sizeof(response_header_t) + (uint32_t)resp_payload);
    *response = (uint8_t*)malloc(*response_size);
    if (!*response) return ERROR_OUT_OF_MEMORY;

    response_header_t* rh = (response_header_t*)*response;
    create_response_header(rh, cmd, SUCCESS, (uint32_t)resp_payload);

    tl_export_slice_resp_t* out = (tl_export_slice_resp_t*)(*response + sizeof(response_header_t));
    out->t0_ms       = t0;
    out->t1_ms       = t1;
    out->slot_ms     = (uint32_t)slot_ms;
    out->slots_count = slots;
    out->mask_bytes  = mask_bytes;
    out->flags       = 0;

    uint8_t* video_bits = (uint8_t*)(out + 1);
    uint8_t* audio_bits = video_bits + mask_bytes;
    uint8_t* telem_bits = audio_bits + mask_bytes;

    memset(video_bits, 0, mask_bytes);
    memset(audio_bits, 0, mask_bytes);
    memset(telem_bits, 0, mask_bytes);

    /* temp buffer (2-bit slice), thread-local to avoid malloc per request */
    static __thread uint8_t *tls2 = NULL;
    static __thread size_t tls2_cap = 0;

    const size_t need2 = (size_t)((slots * 2u + 7u) / 8u);
    if (need2 == 0) {
        rh->result_code = (uint16_t)ERROR_INVALID_PARAMETER;
        return SUCCESS;
    }

    if (tls2_cap < need2)
    {
        uint8_t *nb = (uint8_t*)realloc(tls2, need2);
        if (!nb) {
            free(*response);
            *response = NULL;
            *response_size = 0;
            return ERROR_OUT_OF_MEMORY;
        }
        tls2 = nb;
        tls2_cap = need2;
    }

    /* end is inclusive for raw_storage_timeline_read_state_slice */
    const uint64_t end_incl = t1 - 1ULL;

    /* VIDEO: stream_id = cam0 (0..MAX_CAMERAS-1). See TIMELINE_STREAM_VIDEO() in common.h */
    memset(tls2, 0, need2);
    int rc = raw_storage_timeline_read_state_slice(TIMELINE_STREAM_VIDEO((uint16_t)in->camera_id), t0, end_incl, tls2, need2, NULL);
    if (rc != SUCCESS)
    {
        log_error("CMD_TL_EXPORT_SLICE: video read failed rc=%d", rc);
        rh->result_code = (uint16_t)rc;
        return SUCCESS;
    }
    fill_presence_from_2bit(tls2, slots, video_bits);


    /* AUDIO */
    memset(tls2, 0, need2);
    rc = raw_storage_timeline_read_state_slice(TIMELINE_STREAM_AUDIO(), t0, end_incl, tls2, need2, NULL);
    if (rc != SUCCESS)
    {
        log_error("CMD_TL_EXPORT_SLICE: audio read failed rc=%d", rc);
        rh->result_code = (uint16_t)rc;
        return SUCCESS;
    }
    fill_presence_from_2bit(tls2, slots, audio_bits);

    /* TELEMETRY = OR(CAN|SENSORS|GPS) */
    memset(tls2, 0, need2);
    rc = raw_storage_timeline_read_state_slice(TIMELINE_STREAM_GPS(), t0, end_incl, tls2, need2, NULL);
    if (rc == SUCCESS) { or_presence_from_2bit(tls2, slots, telem_bits); }
    else { log_warn("CMD_TL_EXPORT_SLICE: gps read failed rc=%d (ignored)", rc); }

    memset(tls2, 0, need2);
    rc = raw_storage_timeline_read_state_slice(TIMELINE_STREAM_SENSORS(), t0, end_incl, tls2, need2, NULL);
    if (rc == SUCCESS) { or_presence_from_2bit(tls2, slots, telem_bits); }
    else { log_warn("CMD_TL_EXPORT_SLICE: sensors read failed rc=%d (ignored)", rc); }

    memset(tls2, 0, need2);
    rc = raw_storage_timeline_read_state_slice(TIMELINE_STREAM_CAN(), t0, end_incl, tls2, need2, NULL);
    if (rc == SUCCESS) { or_presence_from_2bit(tls2, slots, telem_bits); }
    else { log_warn("CMD_TL_EXPORT_SLICE: can read failed rc=%d (ignored)", rc); }

    return SUCCESS;
}


int handle_get_timeline_slice_multi(command_header_t* cmd, uint8_t** response, uint32_t* response_size)
{
    if (cmd->data_size < sizeof(timeline_slice_multi_cmd_t))
    {
        log_error("CMD_GET_TIMELINE_SLICE_MULTI: payload too small size=%u", cmd->data_size);
        return ERROR_INVALID_PARAMETER;
    }

    const timeline_slice_multi_cmd_t* in = (const timeline_slice_multi_cmd_t*)(cmd + 1);
    const uint16_t n = in->stream_count;

    if (n == 0 || n > 64) /* safety guard */
    {
        log_error("CMD_GET_TIMELINE_SLICE_MULTI: invalid stream_count=%u", n);
        return ERROR_INVALID_PARAMETER;
    }

    const size_t ids_bytes = (size_t)n * sizeof(uint16_t);
    const size_t expect_min = sizeof(timeline_slice_multi_cmd_t) + ids_bytes;

    if (cmd->data_size < expect_min)
    {
        log_error("CMD_GET_TIMELINE_SLICE_MULTI: payload size=%u < expected_min=%zu",
                  cmd->data_size, expect_min);
        return ERROR_INVALID_PARAMETER;
    }

    const uint16_t* ids = (const uint16_t*)((const uint8_t*)in + sizeof(timeline_slice_multi_cmd_t));

    /* Determine bytes_per_stream from the first stream (same for all within the interval) */
    size_t need = 0;
    int rc = raw_storage_timeline_read_state_slice(ids[0], in->t0_ms, in->t1_ms,
                                                   NULL, 0, &need);
    if (rc != SUCCESS && rc != ERROR_BUFFER_TOO_SMALL)
    {
        log_error("CMD_GET_TIMELINE_SLICE_MULTI: read_size failed rc=%d", rc);
        return rc;
    }

    const size_t total = need * (size_t)n;
    const size_t resp_payload = sizeof(timeline_slice_resp_t) + total;

    *response_size = (uint32_t)(sizeof(response_header_t) + resp_payload);
    *response = (uint8_t*)malloc(*response_size);
    if (!*response) return ERROR_OUT_OF_MEMORY;

    response_header_t* rh = (response_header_t*)*response;
    create_response_header(rh, cmd, SUCCESS, (uint32_t)resp_payload);

    timeline_slice_resp_t* out = (timeline_slice_resp_t*)(*response + sizeof(response_header_t));
    out->stream_count = n;
    out->reserved = 0;
    out->bytes_per_stream = (uint32_t)need;
    out->total_bytes = (uint32_t)total;

    uint8_t* blob = (uint8_t*)(out + 1);
    memset(blob, 0, total);

    /* N * single-read for now (already optimized in Step 7) */
    for (uint16_t i = 0; i < n; i++)
    {
        uint8_t* dst = blob + (size_t)i * need;
        int rci = raw_storage_timeline_read_state_slice(ids[i], in->t0_ms, in->t1_ms,
                                                        dst, need, NULL);
        if (rci != SUCCESS)
        {
            log_error("CMD_GET_TIMELINE_SLICE_MULTI: stream[%u]=%u read failed rc=%d",
                      i, (unsigned)ids[i], rci);
            /* do not abort -- just mark overall error in header */
            rh->result_code = (uint16_t)rci;
        }
    }

    return SUCCESS;
}

static uint64_t tl_export_max_ms(void)
{
    /* default: 10 minutes */
    const uint64_t defv = 10ULL * 60ULL * 1000ULL;
    const char *e = getenv("TL_EXPORT_MAX_MS");
    if (!e || !e[0]) return defv;

    char *endp = NULL;
    unsigned long long v = strtoull(e, &endp, 10);
    if (endp == e) return defv;
    if (v < 1000ULL) return 1000ULL;             /* min 1s */
    if (v > 60ULL * 60ULL * 1000ULL) return 60ULL * 60ULL * 1000ULL; /* max 1h */
    return (uint64_t)v;
}

static inline void set_bit1(uint8_t *bits, uint32_t i)
{
    bits[i >> 3] |= (uint8_t)(1u << (i & 7u));
}

static inline uint8_t get_2bit_state(const uint8_t *two_bits, uint32_t i)
{
    /* 2 bits per slot, packed LSB-first inside byte:
       slot i -> bitpos = i*2; byte=bitpos>>3, shift=bitpos&7 */
    const uint32_t bitpos = i * 2u;
    const uint32_t byte_i = bitpos >> 3;
    const uint32_t shift  = bitpos & 7u;
    return (uint8_t)((two_bits[byte_i] >> shift) & 0x3u);
}

static void fill_presence_from_2bit(const uint8_t *two_bits, uint32_t slots, uint8_t *dst1)
{
    for (uint32_t i = 0; i < slots; i++) {
        /* Present only for DATA (1). GAP (2) means "stream expected, no
           data" and must render as NO SIGNAL; EMPTY (0) means not recorded. */
        if (get_2bit_state(two_bits, i) == 1u) {
            set_bit1(dst1, i);
        }
    }
}

static void or_presence_from_2bit(const uint8_t *two_bits, uint32_t slots, uint8_t *dst1)
{
    for (uint32_t i = 0; i < slots; i++) {
        /* Present only for DATA (1). GAP (2) means "stream expected, no
           data" and must render as NO SIGNAL; EMPTY (0) means not recorded. */
        if (get_2bit_state(two_bits, i) == 1u) {
            set_bit1(dst1, i);
        }
    }
}

// Handle CMD_GET_TELEMETRY_RANGE command
int handle_get_telemetry_range(command_header_t* cmd,
                               uint8_t** response,
                               uint32_t* response_size)
{
    if (cmd->data_size != sizeof(telemetry_range_cmd_t)) {
        log_error("Invalid telemetry range cmd size: %u vs expected %u",
                  cmd->data_size, (unsigned)sizeof(telemetry_range_cmd_t));
        return ERROR_INVALID_PARAMETER;
    }

    telemetry_range_cmd_t* req = (telemetry_range_cmd_t*)(cmd + 1);

    gps_data_t*     gps_arr     = NULL;
    sensors_data_t* sensors_arr = NULL;
    can_data_t*     can_arr     = NULL;
    uint32_t gps_count     = 0;
    uint32_t sensors_count = 0;
    uint32_t can_count     = 0;

    if (req->include_gps) {
        int rc = storage_manager_read_gps_data(req->t0_ms, req->t1_ms, &gps_arr, &gps_count);
        if (rc != SUCCESS) {
            log_warn("telemetry_range: GPS read failed rc=%d", rc);
            gps_count = 0;
        }
    }
    if (req->include_sensors) {
        int rc = storage_manager_read_sensors_data(req->t0_ms, req->t1_ms, &sensors_arr, &sensors_count);
        if (rc != SUCCESS) {
            log_warn("telemetry_range: sensors read failed rc=%d", rc);
            sensors_count = 0;
        }
    }
    if (req->include_can) {
        int rc = storage_manager_read_can_data(req->t0_ms, req->t1_ms, &can_arr, &can_count);
        if (rc != SUCCESS) {
            log_warn("telemetry_range: CAN read failed rc=%d", rc);
            can_count = 0;
        }
    }

    size_t gps_bytes     = (size_t)gps_count * sizeof(gps_data_t);
    size_t sensors_bytes = (size_t)sensors_count * sizeof(sensors_data_t);
    size_t can_bytes     = (size_t)can_count * sizeof(can_data_t);
    size_t payload_size  = sizeof(telemetry_range_resp_t) + gps_bytes + sensors_bytes + can_bytes;

    *response_size = sizeof(response_header_t) + payload_size;
    *response = malloc(*response_size);
    if (!*response) {
        free(gps_arr);
        free(sensors_arr);
        free(can_arr);
        return ERROR_OUT_OF_MEMORY;
    }

    response_header_t* resp_hdr = (response_header_t*)*response;
    create_response_header(resp_hdr, cmd, SUCCESS, (uint32_t)payload_size);

    telemetry_range_resp_t* resp = (telemetry_range_resp_t*)(*response + sizeof(response_header_t));
    resp->t0_ms         = req->t0_ms;
    resp->t1_ms         = req->t1_ms;
    resp->gps_count     = gps_count;
    resp->sensors_count = sensors_count;
    resp->can_count     = can_count;
    resp->gps_size      = sizeof(gps_data_t);
    resp->sensors_size  = sizeof(sensors_data_t);
    resp->can_size      = sizeof(can_data_t);

    uint8_t* ptr = (uint8_t*)(resp + 1);
    if (gps_arr && gps_count) {
        memcpy(ptr, gps_arr, gps_bytes);
        ptr += gps_bytes;
    }
    if (sensors_arr && sensors_count) {
        memcpy(ptr, sensors_arr, sensors_bytes);
        ptr += sensors_bytes;
    }
    if (can_arr && can_count) {
        memcpy(ptr, can_arr, can_bytes);
    }

    free(gps_arr);
    free(sensors_arr);
    free(can_arr);

    log_info("telemetry_range: [%llu..%llu] gps=%u sensors=%u can=%u total=%zu bytes",
             (unsigned long long)req->t0_ms, (unsigned long long)req->t1_ms,
             gps_count, sensors_count, can_count, payload_size);

    return SUCCESS;
}

// Handle GET_LIVE_TELEMETRY command
int handle_get_live_telemetry(command_header_t* cmd,
                              uint8_t** response,
                              uint32_t* response_size)
{
    live_telemetry_snapshot_t snap;
    int rc = live_telemetry_get_snapshot(&snap);
    if (rc != SUCCESS) {
        // Not sending anything -- common code will generate error response
        return rc;
    }

    *response_size = sizeof(response_header_t) + sizeof(live_telemetry_snapshot_t);
    *response = malloc(*response_size);
    if (!*response) {
        return ERROR_OUT_OF_MEMORY;
    }

    response_header_t* resp_header = (response_header_t*)*response;
    create_response_header(resp_header, cmd, SUCCESS, sizeof(live_telemetry_snapshot_t));

    live_telemetry_snapshot_t* out =
        (live_telemetry_snapshot_t*)(*response + sizeof(response_header_t));
    memcpy(out, &snap, sizeof(live_telemetry_snapshot_t));

    return SUCCESS;
}

// Get index statistics
int handle_get_index_stats(command_header_t* cmd,
                           uint8_t** response,
                           uint32_t* response_size)
{
    (void)cmd;

    index_stats_resp_t stats;
    memset(&stats, 0, sizeof(stats));

    uint32_t entries_per_cam[MAX_CAMERAS];
    int rc = get_index_stats(&stats.total_entries, entries_per_cam);
    if (rc != SUCCESS) {
        return rc;
    }

    // Copy per-camera statistics (up to 20)
    for (int i = 0; i < MAX_CAMERAS && i < 20; i++) {
        stats.entries_per_camera[i] = entries_per_cam[i];
    }

    // Get global min/max timestamp from indexes
    get_index_time_range(&stats.global_min_timestamp, &stats.global_max_timestamp);

    // Get per-camera min/max timestamps
    get_index_per_camera_time_range(stats.cam_min_timestamp, stats.cam_max_timestamp);

    // checkpoint info can be obtained via a separate function if needed
    stats.checkpoint_seq = 0;
    stats.overflow_pending = 0;

    *response_size = sizeof(response_header_t) + sizeof(index_stats_resp_t);
    *response = malloc(*response_size);
    if (!*response) {
        return ERROR_OUT_OF_MEMORY;
    }

    response_header_t* resp_header = (response_header_t*)*response;
    create_response_header(resp_header, cmd, SUCCESS, sizeof(index_stats_resp_t));

    index_stats_resp_t* out = (index_stats_resp_t*)(*response + sizeof(response_header_t));
    memcpy(out, &stats, sizeof(index_stats_resp_t));

    log_info("CMD_GET_INDEX_STATS: total=%u ckpt_seq=%llu overflow=%d",
             stats.total_entries, (unsigned long long)stats.checkpoint_seq, stats.overflow_pending);

    return SUCCESS;
}

// Force index rebuild
int handle_rebuild_index(command_header_t* cmd,
                         uint8_t** response,
                         uint32_t* response_size)
{
    (void)cmd;

    log_info("CMD_REBUILD_INDEX: starting forced index rebuild...");

    int rc = rebuild_camera_indexes();

    log_info("CMD_REBUILD_INDEX: rebuild completed with rc=%d", rc);

    *response_size = sizeof(response_header_t);
    *response = malloc(*response_size);
    if (!*response) {
        return ERROR_OUT_OF_MEMORY;
    }

    response_header_t* resp_header = (response_header_t*)*response;
    create_response_header(resp_header, cmd, (uint16_t)rc, 0);

    return rc;
}

// Handle incoming connection
// Handle incoming connection
static void* handle_client_connection(void* arg)
{
    /* --- TL RPC serialize: heavyweight commands only --- */
    static pthread_mutex_t g_tl_rpc_mutex = PTHREAD_MUTEX_INITIALIZER;
    static int g_tl_rpc_serialize_inited = 0;
    static int g_tl_rpc_serialize_enabled = 0;

    int client_socket = *(int*)arg;
    free(arg);

    /* Prevent send()/recv() from blocking indefinitely with concurrent clients */
    struct timeval tv;
    tv.tv_sec = 2;
    tv.tv_usec = 0;
    (void)setsockopt(client_socket, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    (void)setsockopt(client_socket, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    if (!g_tl_rpc_serialize_inited) {
        /* simple one-time init; race is harmless (both write the same value) */
        const char* e = getenv("TL_RPC_SERIALIZE");
        g_tl_rpc_serialize_enabled = (e && e[0] == '1') ? 1 : 0;
        g_tl_rpc_serialize_inited = 1;
    }

    uint8_t buffer[BUFFER_SIZE];
    ssize_t bytes_received;

    while ((bytes_received = recv(client_socket, buffer, sizeof(buffer), 0)) > 0)
    {
        if (bytes_received < (ssize_t)sizeof(command_header_t)) {
            log_error("Received incomplete command header: %zd bytes", bytes_received);
            break;
        }

        command_header_t* command = (command_header_t*)buffer;

        if (validate_command_header(command) != SUCCESS) {
            log_error("Invalid command header from client");
            break;
        }

        if (bytes_received < (ssize_t)(sizeof(command_header_t) + command->data_size)) {
            log_error("Incomplete command data: received %zd, expected %u",
                      bytes_received, (unsigned)(sizeof(command_header_t) + command->data_size));
            break;
        }

        log_debug("Processing command: 0x%04X, data size: %u",
                  command->command, command->data_size);

        uint8_t* response = NULL;
        uint32_t response_size = 0;
        int result = ERROR_NOT_IMPLEMENTED;
        int shutdown_after_response = 0;

        /* serialize only TL slice commands (the heaviest ones) */
        int need_tl_lock = 0;
        if (g_tl_rpc_serialize_enabled) {
            if (command->command == CMD_GET_TIMELINE_SLICE ||
                command->command == CMD_GET_TIMELINE_SLICE_MULTI||
                command->command == CMD_TL_EXPORT_SLICE) {
                need_tl_lock = 1;
            }
        }

        if (need_tl_lock) pthread_mutex_lock(&g_tl_rpc_mutex);

        switch (command->command)
        {
            case CMD_GET_STATUS:
                result = handle_get_status(command, &response, &response_size);
                break;
            case CMD_GET_STORAGE_INFO:
                result = handle_get_storage_info(command, &response, &response_size);
                break;
            case CMD_GET_DATA_COUNTERS:
                result = handle_get_data_counters(command, &response, &response_size);
                log_debug("DBG COUNTERS: sizeof(data_counters_t)=%u response_size=%u",
                        (unsigned)sizeof(data_counters_t),
                        (unsigned)response_size);
                break;
            case CMD_GET_LIVE_TELEMETRY:
                result = handle_get_live_telemetry(command, &response, &response_size);
                break;
            case CMD_GET_TELEMETRY_RANGE:
                result = handle_get_telemetry_range(command, &response, &response_size);
                break;
            case CMD_GET_HEALTH:
                result = handle_get_health(command, &response, &response_size);
                break;
            case CMD_GET_TIMELINE_INFO:
                /* IMPORTANT: NOT serialized, otherwise probe would block behind tllast */
                result = handle_get_timeline_info(command, &response, &response_size);
                break;

            case CMD_SET_SYNC_CONFIG:
            {
                if (command->data_size != sizeof(sync_config_cmd_t)) {
                    result = ERROR_INVALID_PARAMETER;
                    break;
                }

                sync_config_cmd_t* cfg = (sync_config_cmd_t*)(command + 1);

                int rc1 = raw_storage_set_sync_mode(cfg->mode);
                int rc2 = raw_storage_set_sync_interval_ms(cfg->interval_ms);

                result = (rc1 == SUCCESS && rc2 == SUCCESS) ? SUCCESS : ERROR_INVALID_PARAMETER;

                response_size = sizeof(response_header_t);
                response = malloc(response_size);
                if (!response) {
                    result = ERROR_OUT_OF_MEMORY;
                    break;
                }

                response_header_t* resp = (response_header_t*)response;
                create_response_header(resp, command, (uint16_t)result, 0);

                log_info("CMD_SET_SYNC_CONFIG: mode=%u interval_ms=%u rc=%d",
                         cfg->mode, cfg->interval_ms, result);
                break;
            }

            case CMD_GET_SYNC_CONFIG:
            {
                int mode = 0;
                uint64_t interval_ms = 0;

                int rc = raw_storage_get_sync_config(&mode, &interval_ms);
                if (rc != SUCCESS) {
                    result = rc;
                    break;
                }

                response_size = sizeof(response_header_t) + sizeof(sync_config_cmd_t);
                response = malloc(response_size);
                if (!response) {
                    result = ERROR_OUT_OF_MEMORY;
                    break;
                }

                response_header_t* resp = (response_header_t*)response;
                create_response_header(resp, command, SUCCESS, sizeof(sync_config_cmd_t));

                sync_config_cmd_t* out = (sync_config_cmd_t*)(response + sizeof(response_header_t));
                memset(out, 0, sizeof(*out));
                out->mode = (uint8_t)mode;
                out->interval_ms = (uint32_t)interval_ms;

                result = SUCCESS;
                break;
            }

            case CMD_EXPORT_VIDEO:
                result = handle_export_video(command, &response, &response_size);
                break;
            case CMD_EXPORT_TELEMETRY:
                result = handle_export_telemetry(command, &response, &response_size);
                break;
            case CMD_EXPORT_COMBINED:
                result = handle_export_combined(command, &response, &response_size);
                break;
            case CMD_START_MAINTENANCE:
                result = handle_start_maintenance(command, &response, &response_size);
                break;
            case CMD_STOP_MAINTENANCE:
                result = handle_stop_maintenance(command, &response, &response_size);
                break;
            case CMD_FORMAT_STORAGE:
                result = handle_format_storage(command, &response, &response_size);
                if (result == SUCCESS) {
                    log_info("CMD_FORMAT_STORAGE: daemon will shutdown after response");
                    shutdown_after_response = 1;
                }
                break;
            case CMD_SYSTEM_CHECK:
                result = handle_system_check(command, &response, &response_size);
                break;
            case CMD_GET_TIMELINE_SLICE:
                result = handle_get_timeline_slice(command, &response, &response_size);
                break;
            case CMD_GET_TIMELINE_SLICE_MULTI:
                result = handle_get_timeline_slice_multi(command, &response, &response_size);
                break;
            case CMD_TL_EXPORT_SLICE:
                result = handle_tl_export_slice(command, &response, &response_size);
                break;
            case CMD_SHUTDOWN_DAEMON:
                log_info("CMD_SHUTDOWN_DAEMON: graceful shutdown requested via command socket");
                result = SUCCESS;
                shutdown_after_response = 1;
                break;

            case CMD_GET_INDEX_STATS:
                result = handle_get_index_stats(command, &response, &response_size);
                break;

            case CMD_REBUILD_INDEX:
                result = handle_rebuild_index(command, &response, &response_size);
                break;

            case CMD_EVENT_MANUAL_TRIGGER:
                log_info("CMD_EVENT_MANUAL_TRIGGER: manual event trigger from IPC");
                event_recorder_manual_trigger();
                result = SUCCESS;
                break;

            case CMD_GET_EVENT_LIST:
                /* Returns event count as a 4-byte int */
                {
                    int count = event_recorder_get_event_count();
                    response_size = sizeof(response_header_t) + sizeof(int);
                    response = malloc(response_size);
                    if (response) {
                        response_header_t *rh = (response_header_t *)response;
                        create_response_header(rh, command, 0, sizeof(int));
                        memcpy(response + sizeof(response_header_t), &count, sizeof(int));
                    }
                    result = SUCCESS;
                }
                break;

            case CMD_READ_EVENT_BLOCK:
                /* Read event block by index. Request: 4-byte int (block index).
                   Response: event_block_header_t + event_sample_t[actual_count] */
                {
                    if (command->data_size < sizeof(int)) {
                        result = ERROR_INVALID_PARAMETER;
                        break;
                    }
                    int block_idx = 0;
                    memcpy(&block_idx, (uint8_t *)(command + 1), sizeof(int));

                    event_block_header_t hdr;
                    event_sample_t *samples = malloc(EVENT_TOTAL_SAMPLES * sizeof(event_sample_t));
                    int actual_samples = 0;

                    if (!samples) {
                        result = ERROR_OUT_OF_MEMORY;
                        break;
                    }

                    int rc = event_recorder_read_event(block_idx, &hdr, samples, &actual_samples);
                    if (rc != 0) {
                        free(samples);
                        result = ERROR_FILE_NOT_FOUND;
                        break;
                    }

                    uint32_t payload_size = (uint32_t)(sizeof(event_block_header_t)
                                            + actual_samples * sizeof(event_sample_t));
                    response_size = sizeof(response_header_t) + payload_size;
                    response = malloc(response_size);
                    if (response) {
                        response_header_t *rh = (response_header_t *)response;
                        create_response_header(rh, command, 0, payload_size);
                        uint8_t *p = response + sizeof(response_header_t);
                        memcpy(p, &hdr, sizeof(event_block_header_t));
                        p += sizeof(event_block_header_t);
                        memcpy(p, samples, actual_samples * sizeof(event_sample_t));
                    }
                    free(samples);
                    result = SUCCESS;
                }
                break;

            default:
                log_error("Unknown command: 0x%04X", command->command);
                result = ERROR_NOT_IMPLEMENTED;
                break;
        }

        if (need_tl_lock) pthread_mutex_unlock(&g_tl_rpc_mutex);

        if (response == NULL)
        {
            response_size = sizeof(response_header_t);
            response = malloc(response_size);
            if (response) {
                response_header_t* resp_header = (response_header_t*)response;
                create_response_header(resp_header, command, (uint16_t)result, 0);
            } else {
                log_error("Failed to allocate memory for response");
                break;
            }
        }

        if (response && response_size > 0)
        {
            int src = send_all_with_timeout(client_socket, response, (size_t)response_size);
            if (src != 0) {
                if (src == -2) {
                    log_warn("TL: send timeout/backpressure on fd=%d -> closing client", client_socket);
                } else {
                    log_warn("TL: send failed on fd=%d errno=%d (%s) -> closing client",
                             client_socket, errno, strerror(errno));
                }
                free(response);
                shutdown(client_socket, SHUT_RDWR);
                close(client_socket);
                return NULL; /* IMPORTANT: do not block, release the thread */
            }
        }

        if (shutdown_after_response)
        {
            shutdown(client_socket, SHUT_RDWR);
            close(client_socket);

            /* IMPORTANT: initiate shutdown from main thread, otherwise SIGTERM may hit the wrong thread */
            if (g_main_thread)
            {
                pthread_kill(g_main_thread, SIGTERM);
            }
            else
            {
                /* fallback for binaries without main.c (e.g. test_telemetry_daemon_client) */
                kill(getpid(), SIGTERM);
            }

            return NULL;
        }

        if (command->command >= CMD_EXPORT_VIDEO &&
            command->command <= CMD_EXPORT_COMBINED) {
            break;
        }
    }

    close(client_socket);
    log_debug("Client connection closed");
    return NULL;
}


// Main server loop
// Main server loop
static void* server_loop(void* arg)
{
    (void)arg;

    struct sockaddr_un server_addr;

    // Create socket
    server_socket = socket(AF_UNIX, SOCK_STREAM, 0);
    if (server_socket < 0)
    {
        log_error("Failed to create server socket: %s", strerror(errno));
        return NULL;
    }

    // Set socket non-blocking (so accept does not block forever)
    int fl = fcntl(server_socket, F_GETFL, 0);
    if (fl >= 0)
    {
        (void)fcntl(server_socket, F_SETFL, fl | O_NONBLOCK);
    }

    // Remove old socket if it exists (guard against symlink attacks)
    struct stat st;
    if (lstat(SOCKET_PATH, &st) == 0) {
        if (S_ISLNK(st.st_mode)) {
            log_error("SECURITY: %s is a symlink — refusing to use it", SOCKET_PATH);
            close(server_socket);
            server_socket = -1;
            return NULL;
        }
        unlink(SOCKET_PATH);
    }

    // Configure server address
    memset(&server_addr, 0, sizeof(server_addr));
    server_addr.sun_family = AF_UNIX;
    strncpy(server_addr.sun_path, SOCKET_PATH, sizeof(server_addr.sun_path) - 1);

    // Bind socket with restrictive permissions (owner only)
    mode_t old_umask = umask(0177);
    int bind_result = bind(server_socket, (struct sockaddr*)&server_addr, sizeof(server_addr));
    umask(old_umask);
    if (bind_result < 0)
    {
        log_error("Failed to bind server socket: %s", strerror(errno));
        close(server_socket);
        server_socket = -1;
        return NULL;
    }

    // Listen for connections
    if (listen(server_socket, MAX_CLIENTS) < 0)
    {
        log_error("Failed to listen on server socket: %s", strerror(errno));
        close(server_socket);
        server_socket = -1;
        return NULL;
    }

    // Owner only: every client (exporter, MQTT bridge, tools, dashboard in
    // local mode) runs as the recorder user. FORMAT and SHUTDOWN are not
    // authenticated, so the socket must not be writable by others.
    chmod(SOCKET_PATH, 0600);

    log_info("Command server started on %s", SOCKET_PATH);
    system_log_add_entry(EVENT_TYPE_SYSTEM, 0, SEVERITY_INFO, "Command server started");

    struct pollfd pfd;
    memset(&pfd, 0, sizeof(pfd));
    pfd.events = POLLIN;

    while (server_running)
    {
        /* fd may have been closed by stop() */
        if (server_socket < 0)
        {
            break;
        }

        /* refresh fd on each iteration */
        pfd.fd = server_socket;
        pfd.revents = 0;

        int prc = poll(&pfd, 1, 500 /* ms */);

        if (!server_running || server_socket < 0)
        {
            break;
        }

        if (prc < 0)
        {
            if (errno == EINTR)
            {
                continue;
            }
            log_error("Command server poll failed: %s", strerror(errno));
            break;
        }

        if (prc == 0)
        {
            continue;
        }

        if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL))
        {
            break;
        }

        if (pfd.revents & POLLIN)
        {
            // Accept all pending connections (non-blocking)
            while (server_running)
            {
                int client_socket = accept(server_socket, NULL, NULL);
                if (client_socket < 0)
                {
                    if (errno == EAGAIN || errno == EWOULDBLOCK)
                    {
                        break; // all accepted
                    }
                    if (errno == EINTR)
                    {
                        continue;
                    }
                    if (server_running)
                    {
                        log_error("Failed to accept client connection: %s", strerror(errno));
                    }
                    break;
                }

                log_debug("New client connection accepted");

                // Create thread to handle client
                pthread_t client_thread;
                int* client_sock_ptr = malloc(sizeof(int));
                if (!client_sock_ptr)
                {
                    close(client_socket);
                    continue;
                }

                *client_sock_ptr = client_socket;

                if (pthread_create(&client_thread, NULL, handle_client_connection, client_sock_ptr) != 0)
                {
                    log_error("Failed to create client thread");
                    free(client_sock_ptr);
                    close(client_socket);
                    continue;
                }

                pthread_detach(client_thread);
            }
        }
    }

    // cleanup (IMPORTANT: avoid double-close on fd owned by stop())
    int fd = server_socket;
    server_socket = -1;

    if (fd >= 0)
    {
        close(fd);
    }

    unlink(SOCKET_PATH);

    log_info("Command server stopped");
    return NULL;
}

// Start command server
int command_server_start(void)
{
    if (server_running)
    {
        log_warn("Command server already running");
        return SUCCESS;
    }

    server_running = 1;

    if (pthread_create(&server_thread, NULL, server_loop, NULL) != 0)
    {
        log_error("Failed to create command server thread");
        server_running = 0;
        return ERROR_SYSTEM;
    }

    return SUCCESS;
}

// Stop command server
int command_server_stop(void)
{
    if (!server_running)
    {
        return SUCCESS;
    }

    server_running = 0;

    /* Take a local copy of fd and clear the global one,
       so server_loop is guaranteed to see server_socket < 0 */
    int fd = server_socket;
    server_socket = -1;

    if (fd >= 0)
    {
        shutdown(fd, SHUT_RDWR);
        close(fd);
    }

    /* Cannot join self */
    if (pthread_equal(pthread_self(), server_thread))
    {
        log_warn("command_server_stop(): called from server thread -> skip self-join");
        return SUCCESS;
    }

#ifdef __linux__
    /* Do not block indefinitely */
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    ts.tv_sec += 3;

    int jrc = pthread_timedjoin_np(server_thread, NULL, &ts);
    if (jrc != 0)
    {
        log_error("command_server_stop: timed join failed rc=%d (%s) -> continue shutdown",
                  jrc, strerror(jrc));
        return SUCCESS;
    }
#else
    pthread_join(server_thread, NULL);
#endif

    log_info("Command server stopped");
    system_log_add_entry(EVENT_TYPE_SYSTEM, 0, SEVERITY_INFO, "Command server stopped");
    return SUCCESS;
}

// Check server state
bool command_server_is_running(void) {
    return server_running && (server_socket >= 0);
}
