/*
 * telemetry_config.c — YAML configuration loader using libyaml
 *
 * Loads config/system.yaml at startup and populates the global g_cfg.
 * If the file is missing, compiled-in defaults are used.
 * After loading, all derived values (storage offsets, etc.) are computed.
 */

#include "telemetry_config.h"
#include "common.h"           /* sizeof(gps_data_t), sizeof(sensors_data_t), sizeof(can_data_t) */
#include "can_signals.h"      /* CAN_DEFAULT_FILTER_IDS, CAN_DEFAULT_FILTER_COUNT */

#include <yaml.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <libgen.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/ioctl.h>
#include <linux/fs.h>         /* BLKGETSIZE64 */

/* Internal mutable config, exposed as const* via g_cfg */
static tl_config_t s_cfg;
const tl_config_t* g_cfg = &s_cfg;

/* ---------- helpers ---------- */

static void str_copy(char* dst, size_t dst_sz, const char* src)
{
    if (!src) { dst[0] = '\0'; return; }
    size_t len = strlen(src);
    if (len >= dst_sz) len = dst_sz - 1;
    memcpy(dst, src, len);
    dst[len] = '\0';
}

static int codec_type_from_str(const char* s)
{
    if (!s) return 2;
    if (strcmp(s, "h265") == 0 || strcmp(s, "hevc") == 0) return 1;
    if (strcmp(s, "h264") == 0 || strcmp(s, "avc") == 0)  return 0;
    return 2; /* unknown */
}

/* ---------- auto-size helpers ---------- */

/*
 * Parse bitrate string like "1.5M", "2000k", "800K" → bits per second.
 * Supports suffixes: M/m (mega), K/k (kilo). Plain number = bps.
 * Returns 0 on invalid input.
 */
static uint64_t parse_bitrate_bps(const char* s)
{
    if (!s || !s[0]) return 0;
    char* end = NULL;
    double val = strtod(s, &end);
    if (val <= 0) return 0;
    if (end && (*end == 'M' || *end == 'm'))
        return (uint64_t)(val * 1000000.0);
    if (end && (*end == 'K' || *end == 'k'))
        return (uint64_t)(val * 1000.0);
    return (uint64_t)val;
}

/*
 * Detect the storage size: ioctl(BLKGETSIZE64) for a block device, the file
 * size for a regular file (a pre-allocated image, as used by the demo).
 * Returns size in 512-byte sectors, or 0 on failure.
 */
static uint64_t detect_disk_size_sectors(const char* device)
{
    if (!device || !device[0]) return 0;
    int fd = open(device, O_RDONLY);
    if (fd < 0) return 0;
    uint64_t bytes = 0;
    struct stat st;
    if (fstat(fd, &st) == 0 && S_ISREG(st.st_mode)) {
        bytes = (uint64_t)st.st_size;
    } else if (ioctl(fd, BLKGETSIZE64, &bytes) < 0) {
        bytes = 0;
    }
    close(fd);
    return bytes / 512;
}

/* ---------- defaults ---------- */

void tl_config_defaults(tl_config_t* c)
{
    memset(c, 0, sizeof(*c));

    /* system */
    str_copy(c->system_name, sizeof(c->system_name), "Telemetry PoC System");
    str_copy(c->system_version, sizeof(c->system_version), "4.0.0");

    /* cameras */
    c->camera_count = 20;
    c->camera_base_port = 8554;
    str_copy(c->camera_host, sizeof(c->camera_host), "127.0.0.1");
    str_copy(c->camera_rtsp_path, sizeof(c->camera_rtsp_path), "/stream");
    c->camera_check_interval_ms = 15000;
    c->camera_check_timeout_ms  = 2000;
    c->camera_thread_sleep_us   = 500000;

    /* Default camera streams */
    static const struct { int id; const char* name; const char* codec; } cam_defaults[20] = {
        { 1, "Front View - Main",       "h265"},
        { 2, "Rear View - Main",        "h264"},
        { 3, "Left Side - Front",       "h265"},
        { 4, "Right Side - Front",      "h264"},
        { 5, "Left Side - Rear",        "h265"},
        { 6, "Right Side - Rear",       "h264"},
        { 7, "Driver Cabin - Face",     "h264"},
        { 8, "Driver Cabin - Overview",  "h264"},
        { 9, "Passenger Area - Front",  "h265"},
        {10, "Passenger Area - Middle", "h264"},
        {11, "Passenger Area - Rear",   "h264"},
        {12, "Doors - Front Entrance",  "h264"},
        {13, "Doors - Rear Exit",       "h264"},
        {14, "Ticket Validator Area",   "h264"},
        {15, "Staircase View",          "h264"},
        {16, "Overhead Storage",         "h264"},
        {17, "Wheelchair Area",          "h264"},
        {18, "External - Left Mirror",  "h264"},
        {19, "External - Right Mirror", "h264"},
        {20, "External - Rear Bumper",  "h264"},
    };
    int n_defaults = (int)(sizeof(cam_defaults) / sizeof(cam_defaults[0]));
    for (int i = 0; i < n_defaults; i++) {
        c->cameras[i].id = cam_defaults[i].id;
        str_copy(c->cameras[i].name, sizeof(c->cameras[i].name), cam_defaults[i].name);
        str_copy(c->cameras[i].codec_str, sizeof(c->cameras[i].codec_str), cam_defaults[i].codec);
        c->cameras[i].codec_type = codec_type_from_str(cam_defaults[i].codec);
        c->cameras[i].fps = 15;
        str_copy(c->cameras[i].bitrate, sizeof(c->cameras[i].bitrate), "1.5M");
        c->cameras[i].width  = 1280;
        c->cameras[i].height = 720;
    }

    /* storage */
    str_copy(c->storage_device, sizeof(c->storage_device), "/dev/sda");
    c->auto_size           = 1;           /* auto-detect disk size by default */
    c->audio_mb            = 50;          /* audio area: 50 MB */
    c->syslog_mb           = 25;          /* syslog area: 25 MB */
    c->total_sectors       = 0;           /* 0 = auto-detect */
    c->superblock_sectors  = 1024;
    c->video_sectors       = 0;           /* 0 = auto-compute */
    c->index_divisor       = 35;
    c->telemetry_sectors   = 0;           /* 0 = auto-compute */
    c->audio_sectors       = 0;           /* 0 = auto-compute from audio_mb */
    c->syslog_sectors      = 0;           /* 0 = auto-compute from syslog_mb */
    c->timeline_pct        = 1;
    c->max_audio_chunk_bytes = 1048576;
    c->sync_interval_ms    = 1000;
    c->index_checkpoint_interval_ms = 120000;

    /* audio */
    str_copy(c->audio_device_primary,  sizeof(c->audio_device_primary),  "plughw:1,0");
    str_copy(c->audio_device_fallback, sizeof(c->audio_device_fallback), "hw:1,0");
    c->audio_sample_rate = 48000;
    c->audio_channels    = 2;
    str_copy(c->audio_monitor_fifo, sizeof(c->audio_monitor_fifo), "/tmp/telemetry_audio_monitor.pcm");

    /* telemetry */
    c->gps_rate_hz       = 1;
    c->sensors_rate_hz   = 10;
    c->can_rate_hz       = 10;
    c->max_gps_records     = 0;            /* 0 = auto-compute from video duration */
    c->max_sensors_records = 0;            /* 0 = auto-compute from video duration */
    c->max_can_records     = 0;            /* 0 = auto-compute from video duration */
    str_copy(c->gps_device,    sizeof(c->gps_device),    "/tmp/telemetry_gps.fifo");
    c->gps_baudrate = 9600;
    str_copy(c->can_interface, sizeof(c->can_interface), "vcan0");
    /* default CAN filter IDs (J1939 29-bit extended) */
    memcpy(c->can_filter_ids, CAN_DEFAULT_FILTER_IDS, sizeof(CAN_DEFAULT_FILTER_IDS));
    c->can_filter_count   = CAN_DEFAULT_FILTER_COUNT;
    str_copy(c->sensors_json,  sizeof(c->sensors_json),  "/tmp/telemetry_sensors.json");
    str_copy(c->sensors_source, sizeof(c->sensors_source), "json");
    c->sensors_iio_accel_name[0] = '\0';
    c->sensors_iio_hum_name[0]   = '\0';
    str_copy(c->rssi_source, sizeof(c->rssi_source), "json");
    str_copy(c->rssi_json, sizeof(c->rssi_json), "/tmp/telemetry_rssi.json");
    c->rssi_modem_device[0] = '\0';

    /* event recorder */
    c->event_recorder_enabled = 1;
    c->event_brake_g     = 0.6f;
    c->event_collision_g = 1.0f;
    c->event_accel_g     = 0.6f;
    c->event_rollover_deg = 30.0f;
    c->event_debounce_ms = 30000;

    /* network */
    str_copy(c->rtp_listen_addr, sizeof(c->rtp_listen_addr), "0.0.0.0");
    str_copy(c->rtp_client_addr, sizeof(c->rtp_client_addr), "127.0.0.1");
    c->rtp_base_port = 10000;
    str_copy(c->command_socket, sizeof(c->command_socket), "/tmp/telemetry_daemon.sock");

    /* paths */
    str_copy(c->recovery_file,   sizeof(c->recovery_file),   "/var/run/telemetry_recovery.state");
    str_copy(c->checkpoint_file, sizeof(c->checkpoint_file), "/var/run/telemetry_checkpoint.state");
    str_copy(c->recovery_marker, sizeof(c->recovery_marker), "/var/run/telemetry_recovery.marker");
    str_copy(c->vaapi_device,    sizeof(c->vaapi_device),    "/dev/dri/renderD128");

    /* logging */
    str_copy(c->log_level, sizeof(c->log_level), "DEBUG");
    str_copy(c->log_file,  sizeof(c->log_file),  "./logs/system.log");
    c->log_max_size_mb  = 100;
    c->log_backup_count = 5;

    /* monitoring */
    c->low_storage_mb       = 1024;
    c->critical_temperature = 85;
    c->high_cpu_pct         = 90;
    c->high_memory_pct      = 85;

    /* export */
    c->export_default_fps      = 15;
    c->export_default_chunk_ms = 5000;
    c->export_preroll_ms       = 2000;
    c->export_timeline_slot_ms = 10;
    c->export_heartbeat_gap_ms = 1000;

    /* timing */
    c->main_loop_sleep_us  = 20000;
    c->heartbeat_check_ms  = 100;
    c->default_timeout_ms  = 5000;
    c->write_timeout_ms    = 5000;
}

/* ---------- compute derived values ---------- */

static void compute_offsets(tl_config_t* c)
{
    /* Event area: fixed size ~3.05 MB (20 blocks × ~156 KB) */
    c->event_sectors = (EVENT_AREA_SIZE + 511) / 512;

    if (!c->auto_size) {
        /* Legacy path — explicit sector values from YAML, unchanged */
        c->index_sectors    = (c->index_divisor > 0) ? (c->video_sectors / (uint64_t)c->index_divisor) : 0;
        c->timeline_sectors = (c->total_sectors * (uint64_t)c->timeline_pct) / 100ULL;
        c->timeline_offset  = c->superblock_sectors + c->index_sectors;
        c->data_start_sector = c->timeline_offset + c->timeline_sectors;
        c->video_offset     = c->data_start_sector;
        c->telemetry_offset = c->video_offset + c->video_sectors;
        c->audio_offset     = c->telemetry_offset + c->telemetry_sectors;
        c->syslog_offset    = c->audio_offset + c->audio_sectors;
        c->event_offset     = c->syslog_offset + c->syslog_sectors;
        return;
    }

    /* ===== Auto-size path: detect disk, compute all areas =====
     *
     * IMPORTANT: This function MUST use fixed values from system.yaml only.
     * Camera bitrates/count here are the *budgeted* (configured) values,
     * NOT auto-detected RTSP parameters.  If a future RTSP auto-detect
     * feature discovers actual stream parameters at runtime, those must
     * go into separate fields (e.g. cameras[i].actual_bitrate) and must
     * NOT feed into this function.  Otherwise every reboot could compute
     * different offsets depending on which cameras are online, breaking
     * the on-disk layout validated by the superblock.
     *
     * cameras.count in system.yaml determines how many cameras are budgeted.
     * Set it to the actual number installed on this vehicle (e.g. 8, 12, 20).
     * Changing it after format requires TELEMETRY_FORMAT_STORAGE=1.
     */

    /* 1. Detect disk size if not already set */
    if (c->total_sectors == 0) {
        c->total_sectors = detect_disk_size_sectors(c->storage_device);
        if (c->total_sectors == 0) {
            c->total_sectors = 60088320ULL;  /* 28.65 GiB fallback */
            fprintf(stderr, "[CONFIG] WARN: cannot detect disk '%s', using 28.65 GiB fallback\n",
                    c->storage_device);
        } else {
            fprintf(stderr, "[CONFIG] Detected disk '%s': %llu sectors (%.2f GiB)\n",
                    c->storage_device,
                    (unsigned long long)c->total_sectors,
                    (double)c->total_sectors * 512.0 / (1024.0 * 1024.0 * 1024.0));
        }
    }

    /* 2. Fixed areas */
    if (c->superblock_sectors == 0) c->superblock_sectors = 1024;
    c->syslog_sectors   = (uint64_t)c->syslog_mb * 2048ULL;
    c->timeline_sectors = (c->total_sectors * (uint64_t)c->timeline_pct) / 100ULL;

    /* 3. Total video bitrate (bytes/sec) from camera config */
    uint64_t total_video_Bps = 0;
    for (int i = 0; i < c->camera_count; i++) {
        uint64_t bps = parse_bitrate_bps(c->cameras[i].bitrate);
        total_video_Bps += bps / 8;
    }
    if (total_video_Bps == 0)
        total_video_Bps = (uint64_t)c->camera_count * 187500ULL; /* 1.5 Mbps fallback per cam */

    /* 4. Telemetry bytes/sec */
    uint64_t telem_Bps = (uint64_t)c->gps_rate_hz * sizeof(gps_data_t)
                       + (uint64_t)c->sensors_rate_hz * sizeof(sensors_data_t)
                       + (uint64_t)c->can_rate_hz * sizeof(can_data_t);
    if (telem_Bps == 0) telem_Bps = 1;

    /* 5. Audio bytes/sec: PCM S16LE = sample_rate × channels × 2 */
    uint64_t audio_Bps = (uint64_t)c->audio_sample_rate * (uint64_t)c->audio_channels * 2ULL;
    if (audio_Bps == 0) audio_Bps = 192000ULL; /* 48kHz stereo fallback */

    /* 6. Pool = sectors available for video + index + telemetry + audio */
    uint64_t fixed = c->superblock_sectors + c->syslog_sectors + c->event_sectors + c->timeline_sectors;
    if (c->total_sectors <= fixed) {
        fprintf(stderr, "[CONFIG] ERROR: disk too small for fixed areas (%llu <= %llu)\n",
                (unsigned long long)c->total_sectors, (unsigned long long)fixed);
        return;
    }
    uint64_t pool = c->total_sectors - fixed;

    /* 7. Solve: video + video/D + video*(telem_Bps+audio_Bps)/video_Bps = pool
     * → video = pool * D * video_Bps / ((D+1)*video_Bps + D*(telem_Bps+audio_Bps))
     * Integer math, safe for disks up to ~16 TB. */
    uint64_t D = (uint64_t)(c->index_divisor > 0 ? c->index_divisor : 35);
    uint64_t aux_Bps = telem_Bps + audio_Bps;
    uint64_t numer = pool * D * total_video_Bps;
    uint64_t denom = (D + 1) * total_video_Bps + D * aux_Bps;
    c->video_sectors = (denom > 0) ? (numer / denom) : 0;

    /* 8. Derived: index, duration, record counts, telemetry, audio */
    c->index_sectors = (D > 0) ? (c->video_sectors / D) : 0;

    uint64_t video_bytes   = c->video_sectors * 512ULL;
    uint64_t duration_sec  = (total_video_Bps > 0) ? (video_bytes / total_video_Bps) : 0;

    c->max_gps_records     = (int)(duration_sec * (uint64_t)c->gps_rate_hz);
    c->max_sensors_records = (int)(duration_sec * (uint64_t)c->sensors_rate_hz);
    c->max_can_records     = (int)(duration_sec * (uint64_t)c->can_rate_hz);

    uint64_t telem_bytes = (uint64_t)c->max_gps_records * sizeof(gps_data_t)
                         + (uint64_t)c->max_sensors_records * sizeof(sensors_data_t)
                         + (uint64_t)c->max_can_records * sizeof(can_data_t);
    c->telemetry_sectors = (telem_bytes + 511) / 512;

    uint64_t audio_bytes = duration_sec * audio_Bps;
    c->audio_sectors     = (audio_bytes + 511) / 512;

    /* 9. Offsets: [sb][idx][tl][video][telem][audio][syslog][event] */
    c->timeline_offset   = c->superblock_sectors + c->index_sectors;
    c->data_start_sector = c->timeline_offset + c->timeline_sectors;
    c->video_offset      = c->data_start_sector;
    c->telemetry_offset  = c->video_offset + c->video_sectors;
    c->audio_offset      = c->telemetry_offset + c->telemetry_sectors;
    c->syslog_offset     = c->audio_offset + c->audio_sectors;
    c->event_offset      = c->syslog_offset + c->syslog_sectors;

    fprintf(stderr, "[CONFIG] Auto-sized: %d cameras, video=%.2f GiB (%llu sec), telem=%.1f MB, "
            "audio=%.1f MB, event=%.1f MB, gps=%d sensors=%d can=%d records\n",
            c->camera_count,
            (double)video_bytes / (1024.0 * 1024.0 * 1024.0),
            (unsigned long long)duration_sec,
            (double)(c->telemetry_sectors * 512) / (1024.0 * 1024.0),
            (double)audio_bytes / (1024.0 * 1024.0),
            (double)(c->event_sectors * 512) / (1024.0 * 1024.0),
            c->max_gps_records, c->max_sensors_records, c->max_can_records);
}

/* ---------- YAML parser ---------- */

/*
 * Simple flat-key YAML parser.
 * Builds dot-separated paths like "cameras.count", "storage.device",
 * then matches against known config fields.
 *
 * For camera arrays (cameras.streams[]), tracks array index.
 */

/* Parser state */
typedef struct {
    tl_config_t* cfg;
    char path[512];      /* current dot-path: "cameras.count" */
    int  depth;
    char keys[8][64];    /* key stack by depth */
    int  in_streams;     /* inside cameras.streams sequence */
    int  stream_idx;     /* current camera index in sequence */
    int  in_stream_map;  /* inside a stream mapping */
    char cam_key[32];    /* current key within a camera entry */
    int  in_can_filter;  /* inside telemetry.can_filter_ids sequence */
} parse_ctx_t;

static void build_path(parse_ctx_t* ctx)
{
    size_t off = 0;
    for (int i = 0; i <= ctx->depth && i < 8; i++) {
        if (i > 0 && off < sizeof(ctx->path) - 1)
            off += (size_t)snprintf(ctx->path + off, sizeof(ctx->path) - off, ".");
        if (off < sizeof(ctx->path) - 1)
            off += (size_t)snprintf(ctx->path + off, sizeof(ctx->path) - off, "%s", ctx->keys[i]);
    }
    if (off == 0) ctx->path[0] = '\0';
}

static void set_field(parse_ctx_t* ctx, const char* key, const char* val)
{
    tl_config_t* c = ctx->cfg;

    /* Handle camera stream fields */
    if (ctx->in_stream_map && ctx->stream_idx >= 0 && ctx->stream_idx < TL_MAX_CAMERAS) {
        tl_cam_t* cam = &c->cameras[ctx->stream_idx];
        if      (strcmp(key, "id") == 0)      cam->id = atoi(val);
        else if (strcmp(key, "name") == 0)    str_copy(cam->name, sizeof(cam->name), val);
        else if (strcmp(key, "codec") == 0)   { str_copy(cam->codec_str, sizeof(cam->codec_str), val); cam->codec_type = codec_type_from_str(val); }
        else if (strcmp(key, "fps") == 0)     cam->fps = atoi(val);
        else if (strcmp(key, "bitrate") == 0) str_copy(cam->bitrate, sizeof(cam->bitrate), val);
        else if (strcmp(key, "width") == 0)    cam->width = atoi(val);
        else if (strcmp(key, "height") == 0)   cam->height = atoi(val);
        else if (strcmp(key, "rtsp_url") == 0) str_copy(cam->rtsp_url, sizeof(cam->rtsp_url), val);
        return;
    }

    /* Build full path for non-camera fields */
    char full[576];
    snprintf(full, sizeof(full), "%s.%s", ctx->path, key);

    /* Match against known fields */
    /* system */
    if      (strcmp(full, "system.name") == 0)    str_copy(c->system_name, sizeof(c->system_name), val);
    else if (strcmp(full, "system.version") == 0)  str_copy(c->system_version, sizeof(c->system_version), val);
    /* cameras */
    else if (strcmp(full, "cameras.count") == 0)              c->camera_count = atoi(val);
    else if (strcmp(full, "cameras.base_port") == 0)           c->camera_base_port = atoi(val);
    else if (strcmp(full, "cameras.emitter_host") == 0)        str_copy(c->camera_host, sizeof(c->camera_host), val);
    else if (strcmp(full, "cameras.rtsp_path") == 0)           str_copy(c->camera_rtsp_path, sizeof(c->camera_rtsp_path), val);
    else if (strcmp(full, "cameras.check_interval_ms") == 0)   c->camera_check_interval_ms = atoi(val);
    else if (strcmp(full, "cameras.check_timeout_ms") == 0)    c->camera_check_timeout_ms = atoi(val);
    else if (strcmp(full, "cameras.thread_sleep_us") == 0)     c->camera_thread_sleep_us = atoi(val);
    /* storage */
    else if (strcmp(full, "storage.device") == 0)              str_copy(c->storage_device, sizeof(c->storage_device), val);
    else if (strcmp(full, "storage.auto_size") == 0)           c->auto_size = (strcmp(val, "true") == 0 || strcmp(val, "1") == 0) ? 1 : 0;
    else if (strcmp(full, "storage.audio_mb") == 0)            c->audio_mb = atoi(val);
    else if (strcmp(full, "storage.syslog_mb") == 0)           c->syslog_mb = atoi(val);
    else if (strcmp(full, "storage.total_sectors") == 0)        c->total_sectors = (uint64_t)strtoull(val, NULL, 10);
    else if (strcmp(full, "storage.superblock_sectors") == 0)   c->superblock_sectors = (uint64_t)strtoull(val, NULL, 10);
    else if (strcmp(full, "storage.video_sectors") == 0)        c->video_sectors = (uint64_t)strtoull(val, NULL, 10);
    else if (strcmp(full, "storage.index_divisor") == 0)        c->index_divisor = atoi(val);
    else if (strcmp(full, "storage.telemetry_sectors") == 0)    c->telemetry_sectors = (uint64_t)strtoull(val, NULL, 10);
    else if (strcmp(full, "storage.audio_sectors") == 0)        c->audio_sectors = (uint64_t)strtoull(val, NULL, 10);
    else if (strcmp(full, "storage.system_log_sectors") == 0)   c->syslog_sectors = (uint64_t)strtoull(val, NULL, 10);
    else if (strcmp(full, "storage.timeline_pct") == 0)         c->timeline_pct = atoi(val);
    else if (strcmp(full, "storage.max_audio_chunk_bytes") == 0) c->max_audio_chunk_bytes = atoi(val);
    else if (strcmp(full, "storage.sync_interval_ms") == 0)     c->sync_interval_ms = atoi(val);
    else if (strcmp(full, "storage.index_checkpoint_interval_ms") == 0) c->index_checkpoint_interval_ms = atoi(val);
    /* audio */
    else if (strcmp(full, "audio.device_primary") == 0)   str_copy(c->audio_device_primary, sizeof(c->audio_device_primary), val);
    else if (strcmp(full, "audio.device_fallback") == 0)  str_copy(c->audio_device_fallback, sizeof(c->audio_device_fallback), val);
    else if (strcmp(full, "audio.sample_rate") == 0)      c->audio_sample_rate = atoi(val);
    else if (strcmp(full, "audio.channels") == 0)         c->audio_channels = atoi(val);
    else if (strcmp(full, "audio.monitor_fifo") == 0)     str_copy(c->audio_monitor_fifo, sizeof(c->audio_monitor_fifo), val);
    /* telemetry */
    else if (strcmp(full, "telemetry.gps_rate_hz") == 0)       c->gps_rate_hz = atoi(val);
    else if (strcmp(full, "telemetry.sensors_rate_hz") == 0)   c->sensors_rate_hz = atoi(val);
    else if (strcmp(full, "telemetry.can_rate_hz") == 0)       c->can_rate_hz = atoi(val);
    else if (strcmp(full, "telemetry.max_gps_records") == 0)     c->max_gps_records = atoi(val);
    else if (strcmp(full, "telemetry.max_sensors_records") == 0) c->max_sensors_records = atoi(val);
    else if (strcmp(full, "telemetry.max_can_records") == 0)     c->max_can_records = atoi(val);
    else if (strcmp(full, "telemetry.gps_device") == 0)   str_copy(c->gps_device, sizeof(c->gps_device), val);
    else if (strcmp(full, "telemetry.gps_baudrate") == 0) c->gps_baudrate = atoi(val);
    else if (strcmp(full, "telemetry.can_interface") == 0) str_copy(c->can_interface, sizeof(c->can_interface), val);
    else if (strcmp(full, "telemetry.sensors_json") == 0)  str_copy(c->sensors_json, sizeof(c->sensors_json), val);
    else if (strcmp(full, "telemetry.sensors_source") == 0)          str_copy(c->sensors_source, sizeof(c->sensors_source), val);
    else if (strcmp(full, "telemetry.sensors_iio_accel_name") == 0) str_copy(c->sensors_iio_accel_name, sizeof(c->sensors_iio_accel_name), val);
    else if (strcmp(full, "telemetry.sensors_iio_hum_name") == 0)   str_copy(c->sensors_iio_hum_name, sizeof(c->sensors_iio_hum_name), val);
    else if (strcmp(full, "telemetry.rssi_source") == 0)           str_copy(c->rssi_source, sizeof(c->rssi_source), val);
    else if (strcmp(full, "telemetry.rssi_json") == 0)             str_copy(c->rssi_json, sizeof(c->rssi_json), val);
    else if (strcmp(full, "telemetry.rssi_modem_device") == 0)     str_copy(c->rssi_modem_device, sizeof(c->rssi_modem_device), val);
    /* event_recorder */
    else if (strcmp(full, "event_recorder.enabled") == 0)        c->event_recorder_enabled = atoi(val);
    else if (strcmp(full, "event_recorder.brake_g") == 0)        c->event_brake_g = (float)atof(val);
    else if (strcmp(full, "event_recorder.collision_g") == 0)    c->event_collision_g = (float)atof(val);
    else if (strcmp(full, "event_recorder.accel_g") == 0)        c->event_accel_g = (float)atof(val);
    else if (strcmp(full, "event_recorder.rollover_deg") == 0)   c->event_rollover_deg = (float)atof(val);
    else if (strcmp(full, "event_recorder.debounce_ms") == 0)    c->event_debounce_ms = atoi(val);
    /* network */
    else if (strcmp(full, "network.rtp_listen_addr") == 0) str_copy(c->rtp_listen_addr, sizeof(c->rtp_listen_addr), val);
    else if (strcmp(full, "network.rtp_client_addr") == 0) str_copy(c->rtp_client_addr, sizeof(c->rtp_client_addr), val);
    else if (strcmp(full, "network.rtp_base_port") == 0)   c->rtp_base_port = atoi(val);
    else if (strcmp(full, "network.command_socket") == 0)   str_copy(c->command_socket, sizeof(c->command_socket), val);
    /* paths */
    else if (strcmp(full, "paths.recovery_file") == 0)   str_copy(c->recovery_file, sizeof(c->recovery_file), val);
    else if (strcmp(full, "paths.checkpoint_file") == 0) str_copy(c->checkpoint_file, sizeof(c->checkpoint_file), val);
    else if (strcmp(full, "paths.recovery_marker") == 0) str_copy(c->recovery_marker, sizeof(c->recovery_marker), val);
    else if (strcmp(full, "paths.vaapi_device") == 0)    str_copy(c->vaapi_device, sizeof(c->vaapi_device), val);
    /* logging */
    else if (strcmp(full, "logging.level") == 0)         str_copy(c->log_level, sizeof(c->log_level), val);
    else if (strcmp(full, "logging.file") == 0)          str_copy(c->log_file, sizeof(c->log_file), val);
    else if (strcmp(full, "logging.max_size_mb") == 0)   c->log_max_size_mb = atoi(val);
    else if (strcmp(full, "logging.backup_count") == 0)  c->log_backup_count = atoi(val);
    /* monitoring */
    else if (strcmp(full, "monitoring.low_storage_mb") == 0)       c->low_storage_mb = atoi(val);
    else if (strcmp(full, "monitoring.critical_temperature") == 0) c->critical_temperature = atoi(val);
    else if (strcmp(full, "monitoring.high_cpu_pct") == 0)         c->high_cpu_pct = atoi(val);
    else if (strcmp(full, "monitoring.high_memory_pct") == 0)      c->high_memory_pct = atoi(val);
    /* export */
    else if (strcmp(full, "export.default_fps") == 0)      c->export_default_fps = atoi(val);
    else if (strcmp(full, "export.default_chunk_ms") == 0)  c->export_default_chunk_ms = atoi(val);
    else if (strcmp(full, "export.preroll_ms") == 0)        c->export_preroll_ms = atoi(val);
    else if (strcmp(full, "export.timeline_slot_ms") == 0)  c->export_timeline_slot_ms = atoi(val);
    else if (strcmp(full, "export.heartbeat_gap_ms") == 0)  c->export_heartbeat_gap_ms = atoi(val);
    /* timing */
    else if (strcmp(full, "timing.main_loop_sleep_us") == 0) c->main_loop_sleep_us = atoi(val);
    else if (strcmp(full, "timing.heartbeat_check_ms") == 0) c->heartbeat_check_ms = atoi(val);
    else if (strcmp(full, "timing.default_timeout_ms") == 0) c->default_timeout_ms = atoi(val);
    else if (strcmp(full, "timing.write_timeout_ms") == 0)   c->write_timeout_ms = atoi(val);
}

static int parse_yaml_file(tl_config_t* cfg, const char* path)
{
    FILE* f = fopen(path, "r");
    if (!f) return -1;

    yaml_parser_t parser;
    yaml_event_t event;

    if (!yaml_parser_initialize(&parser)) {
        fclose(f);
        return -1;
    }
    yaml_parser_set_input_file(&parser, f);

    parse_ctx_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.cfg = cfg;
    ctx.depth = -1;
    ctx.stream_idx = -1;

    int  expect_value = 0;      /* 1 = next scalar is a value */
    char pending_key[64] = "";  /* key waiting for its value */
    int  done = 0;

    while (!done) {
        if (!yaml_parser_parse(&parser, &event)) {
            fprintf(stderr, "[CONFIG] YAML parse error at line %zu: %s\n",
                    parser.problem_mark.line + 1, parser.problem);
            yaml_parser_delete(&parser);
            fclose(f);
            return -1;
        }

        switch (event.type) {
        case YAML_STREAM_END_EVENT:
            done = 1;
            break;

        case YAML_MAPPING_START_EVENT:
            if (ctx.in_streams) {
                /* Start of a camera entry in the streams array */
                ctx.in_stream_map = 1;
                ctx.stream_idx++;
            } else {
                /* Entering a new section: push the pending key as path component */
                if (pending_key[0]) {
                    ctx.depth++;
                    if (ctx.depth < 8)
                        str_copy(ctx.keys[ctx.depth], sizeof(ctx.keys[0]), pending_key);
                    build_path(&ctx);
                    pending_key[0] = '\0';
                }
                expect_value = 0;
            }
            break;

        case YAML_MAPPING_END_EVENT:
            if (ctx.in_stream_map) {
                ctx.in_stream_map = 0;
            } else if (ctx.in_streams) {
                /* End of streams sequence mapping — shouldn't happen here */
            } else {
                if (ctx.depth >= 0) ctx.depth--;
                build_path(&ctx);
                expect_value = 0;
            }
            break;

        case YAML_SEQUENCE_START_EVENT:
            /* Check if this is cameras.streams */
            if (strcmp(pending_key, "streams") == 0 && ctx.depth >= 0 &&
                strcmp(ctx.keys[ctx.depth], "cameras") == 0) {
                ctx.in_streams = 1;
                ctx.stream_idx = -1;
            }
            /* Check if this is telemetry.can_filter_ids */
            if (strcmp(pending_key, "can_filter_ids") == 0 && ctx.depth >= 0 &&
                strcmp(ctx.keys[ctx.depth], "telemetry") == 0) {
                ctx.in_can_filter = 1;
                cfg->can_filter_count = 0;
            }
            pending_key[0] = '\0';
            expect_value = 0;
            break;

        case YAML_SEQUENCE_END_EVENT:
            if (ctx.in_streams) {
                ctx.in_streams = 0;
                cfg->camera_count = ctx.stream_idx + 1;
            }
            if (ctx.in_can_filter) {
                ctx.in_can_filter = 0;
            }
            break;

        case YAML_SCALAR_EVENT: {
            const char* val = (const char*)event.data.scalar.value;

            if (ctx.in_can_filter) {
                /* Scalar inside can_filter_ids sequence — each value is a CAN ID (hex or decimal) */
                if (cfg->can_filter_count < 16) {
                    cfg->can_filter_ids[cfg->can_filter_count++] = (uint32_t)strtoul(val, NULL, 0);
                }
            } else if (ctx.in_stream_map) {
                /* Inside a camera stream mapping: alternating key/value */
                if (!expect_value) {
                    str_copy(ctx.cam_key, sizeof(ctx.cam_key), val);
                    expect_value = 1;
                } else {
                    set_field(&ctx, ctx.cam_key, val);
                    expect_value = 0;
                }
            } else if (ctx.in_streams && !ctx.in_stream_map) {
                /* Scalar directly in sequence — flow mapping like { id: 1, ... } */
                /* libyaml should still emit MAPPING_START for flow mappings */
                ctx.stream_idx++;
            } else if (!expect_value) {
                /* This scalar is a mapping key */
                str_copy(pending_key, sizeof(pending_key), val);
                expect_value = 1;
            } else {
                /* This scalar is the value for pending_key */
                set_field(&ctx, pending_key, val);
                pending_key[0] = '\0';
                expect_value = 0;
            }
            break;
        }

        default:
            break;
        }

        yaml_event_delete(&event);
    }

    yaml_parser_delete(&parser);
    fclose(f);
    return 0;
}

/* ---------- public API ---------- */

/*
 * Try to find config/system.yaml by walking up from the binary's directory.
 * Uses /proc/self/exe to locate the binary.  Returns 1 if found (result in out),
 * 0 otherwise.
 */
static int find_config_near_binary(const char* config_name, char* out, size_t out_sz)
{
    char exe_path[1024];
    ssize_t len = readlink("/proc/self/exe", exe_path, sizeof(exe_path) - 1);
    if (len <= 0) return 0;
    exe_path[len] = '\0';

    /* dirname modifies its argument — work on a copy */
    char dir_buf[1024];
    str_copy(dir_buf, sizeof(dir_buf), exe_path);
    char* dir = dirname(dir_buf);

    char try_path[1280];

    for (int level = 0; level < 6; level++) {
        snprintf(try_path, sizeof(try_path), "%s/%s", dir, config_name);
        if (access(try_path, R_OK) == 0) {
            str_copy(out, out_sz, try_path);
            return 1;
        }
        /* Save current dir, then compute parent */
        char prev[1024];
        str_copy(prev, sizeof(prev), dir);
        str_copy(dir_buf, sizeof(dir_buf), dir);
        dir = dirname(dir_buf);
        if (strcmp(dir, prev) == 0) break;  /* reached root "/" */
    }
    return 0;
}

int tl_config_load(const char* yaml_path)
{
    /* Start with defaults */
    tl_config_defaults(&s_cfg);

    int rc = 0;
    if (yaml_path && yaml_path[0]) {
        rc = parse_yaml_file(&s_cfg, yaml_path);
        if (rc == -1) {
            if (errno == ENOENT) {
                /* Try to find config near the binary */
                char found_path[1280];
                if (find_config_near_binary(yaml_path, found_path, sizeof(found_path))) {
                    rc = parse_yaml_file(&s_cfg, found_path);
                    if (rc == 0) {
                        fprintf(stderr, "[CONFIG] Loaded %s\n", found_path);
                    } else {
                        fprintf(stderr, "[CONFIG] Failed to parse %s, using defaults\n", found_path);
                    }
                } else {
                    fprintf(stderr, "[CONFIG] %s not found, using defaults\n", yaml_path);
                    rc = 0;
                }
            } else {
                fprintf(stderr, "[CONFIG] Failed to parse %s, using defaults\n", yaml_path);
            }
        } else {
            fprintf(stderr, "[CONFIG] Loaded %s\n", yaml_path);
        }
    }

    /* Clamp camera_count */
    if (s_cfg.camera_count < 1) s_cfg.camera_count = 1;
    if (s_cfg.camera_count > TL_MAX_CAMERAS) s_cfg.camera_count = TL_MAX_CAMERAS;

    /* Compute derived storage offsets */
    compute_offsets(&s_cfg);

    s_cfg.loaded = true;
    return rc;
}

int tl_cfg_camera_count(void)
{
    return s_cfg.camera_count;
}

const tl_cam_t* tl_cfg_camera(int index)
{
    if (index < 0 || index >= s_cfg.camera_count) return NULL;
    return &s_cfg.cameras[index];
}

void tl_config_dump(void)
{
    const tl_config_t* c = &s_cfg;
    fprintf(stderr, "[CONFIG] === System Configuration ===\n");
    fprintf(stderr, "[CONFIG] system: %s v%s\n", c->system_name, c->system_version);
    fprintf(stderr, "[CONFIG] cameras: %d, base_port=%d, host=%s\n",
            c->camera_count, c->camera_base_port, c->camera_host);
    for (int i = 0; i < c->camera_count; i++) {
        fprintf(stderr, "[CONFIG]   cam[%d]: id=%d %s codec=%s fps=%d %dx%d\n",
                i, c->cameras[i].id, c->cameras[i].name,
                c->cameras[i].codec_str, c->cameras[i].fps,
                c->cameras[i].width, c->cameras[i].height);
    }
    fprintf(stderr, "[CONFIG] storage: device=%s auto_size=%d total=%llu (%.2f GiB)\n",
            c->storage_device, c->auto_size,
            (unsigned long long)c->total_sectors,
            (double)c->total_sectors * 512.0 / (1024.0 * 1024.0 * 1024.0));
    fprintf(stderr, "[CONFIG] storage areas: video=%llu (%.2f GiB) telem=%llu (%.1f MB) "
            "audio=%llu (%d MB) syslog=%llu (%d MB)\n",
            (unsigned long long)c->video_sectors,
            (double)c->video_sectors * 512.0 / (1024.0 * 1024.0 * 1024.0),
            (unsigned long long)c->telemetry_sectors,
            (double)(c->telemetry_sectors * 512) / (1024.0 * 1024.0),
            (unsigned long long)c->audio_sectors, c->audio_mb,
            (unsigned long long)c->syslog_sectors, c->syslog_mb);
    fprintf(stderr, "[CONFIG] storage offsets: video=%llu telem=%llu audio=%llu syslog=%llu\n",
            (unsigned long long)c->video_offset,
            (unsigned long long)c->telemetry_offset,
            (unsigned long long)c->audio_offset,
            (unsigned long long)c->syslog_offset);
    fprintf(stderr, "[CONFIG] audio: %s (%s) %dHz %dch\n",
            c->audio_device_primary, c->audio_device_fallback,
            c->audio_sample_rate, c->audio_channels);
    fprintf(stderr, "[CONFIG] telemetry: gps=%dHz sensors=%dHz can=%dHz interface=%s\n",
            c->gps_rate_hz, c->sensors_rate_hz, c->can_rate_hz, c->can_interface);
    fprintf(stderr, "[CONFIG] records: gps=%d sensors=%d can=%d\n",
            c->max_gps_records, c->max_sensors_records, c->max_can_records);
    fprintf(stderr, "[CONFIG] network: rtp=%s:%d socket=%s\n",
            c->rtp_listen_addr, c->rtp_base_port, c->command_socket);
    fprintf(stderr, "[CONFIG] export: fps=%d chunk=%dms preroll=%dms\n",
            c->export_default_fps, c->export_default_chunk_ms, c->export_preroll_ms);
    fprintf(stderr, "[CONFIG] ================================\n");
}
