#include "common_utils.h"
#include "common.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <sys/time.h>
#include "errors.h"
#include "logger.h"


// Returns current wall-clock time in milliseconds since Unix epoch.
// Kept for backward compatibility with legacy code
uint64_t get_current_timestamp(void) {
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (uint64_t)tv.tv_sec * 1000ULL + (uint64_t)tv.tv_usec / 1000ULL;
}

// Returns current wall-clock time in milliseconds since Unix epoch.
// Primary source of absolute timestamps for video/telemetry/export.
uint64_t get_current_timestamp_ms(void)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);

    uint64_t ms = (uint64_t)tv.tv_sec * 1000ULL + (uint64_t)(tv.tv_usec / 1000ULL);
    return ms;
}


uint64_t get_current_timestamp_seconds(void) {
    return (uint64_t)time(NULL);
}

uint32_t calculate_checksum(const uint8_t* data, size_t size) {
    uint32_t checksum = 5381;
    for (size_t i = 0; i < size; i++) {
        checksum = ((checksum << 5) + checksum) + data[i];
    }
    return checksum;
}

/* Lazy-init bridge: build camera_config_t[] from g_cfg->cameras[] */
static camera_config_t s_camera_configs[MAX_CAMERAS];
static char s_cam_resolution[MAX_CAMERAS][16];
static char s_cam_rtsp_url[MAX_CAMERAS][256];
static int  s_cam_configs_inited = 0;

static void ensure_camera_configs(void) {
    if (s_cam_configs_inited) return;
    for (int i = 0; i < MAX_CAMERAS; i++) {
        const tl_cam_t* tc = tl_cfg_camera(i);
        if (!tc) continue;
        snprintf(s_cam_resolution[i], sizeof(s_cam_resolution[i]), "%dx%d", tc->width, tc->height);
        if (tc->rtsp_url[0] != '\0') {
            /* Production: per-camera RTSP URL from config */
            snprintf(s_cam_rtsp_url[i], sizeof(s_cam_rtsp_url[i]), "%s", tc->rtsp_url);
        } else {
            /* Dev/emulator: auto-generated from base_port + index */
            snprintf(s_cam_rtsp_url[i], sizeof(s_cam_rtsp_url[i]), "rtsp://%s:%d%s",
                     g_cfg->camera_host, g_cfg->camera_base_port + i, g_cfg->camera_rtsp_path);
        }
        s_camera_configs[i].camera_id  = (uint32_t)tc->id;
        s_camera_configs[i].name       = tc->name;
        s_camera_configs[i].resolution = s_cam_resolution[i];
        s_camera_configs[i].frame_rate = (uint32_t)tc->fps;
        s_camera_configs[i].bitrate    = tc->bitrate;
        s_camera_configs[i].rtsp_url   = s_cam_rtsp_url[i];
        s_camera_configs[i].priority   = "medium";
        s_camera_configs[i].codec      = tc->codec_str;
        s_camera_configs[i].codec_type = (uint8_t)tc->codec_type;
    }
    s_cam_configs_inited = 1;
}

const camera_config_t* get_camera_config(uint32_t camera_id) {
    if (!CAMERA_ID_VALID(camera_id)) return NULL;
    ensure_camera_configs();
    return &s_camera_configs[camera_id];
}

uint32_t get_camera_width(uint32_t camera_id) {
    if (!CAMERA_ID_VALID(camera_id)) return 0;
    const tl_cam_t* tc = tl_cfg_camera((int)camera_id);
    return tc ? (uint32_t)tc->width : 0;
}

uint32_t get_camera_height(uint32_t camera_id) {
    if (!CAMERA_ID_VALID(camera_id)) return 0;
    const tl_cam_t* tc = tl_cfg_camera((int)camera_id);
    return tc ? (uint32_t)tc->height : 0;
}

uint8_t get_codec_type_from_string(const char* codec_str) {
    if (strcmp(codec_str, "h264") == 0) {
        return CODEC_H264;
    } else if (strcmp(codec_str, "h265") == 0) {
        return CODEC_H265;
    } else {
        log_warn("Unknown codec: %s, defaulting to H.264", codec_str);
        return CODEC_H264;
    }
}

const char* get_codec_string_from_type(uint8_t codec_type) {
    switch (codec_type) {
        case CODEC_H264: return "h264";
        case CODEC_H265: return "h265";
        default: return "unknown";
    }
}
