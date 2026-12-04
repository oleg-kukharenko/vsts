#pragma once

#include <cstdint>

extern "C" {
#include "telemetry_config.h"
}

enum class Codec { H264, H265 };

struct EmitterCamConfig {
    int         cam_id;     // 1..20
    Codec       codec;      // H264/H265
    const char* bitrate;    // informational
    int         fps;        // informational
};

// [CONFIG] Camera configs now loaded from config/system.yaml via g_cfg
// static constexpr int kEmitterCamCount = 20;
// static constexpr EmitterCamConfig kEmitterCams[kEmitterCamCount] = { ... };

static inline int emitter_cam_count()
{
    return tl_cfg_camera_count();
}

/* Lazy-init bridge: build EmitterCamConfig[] from g_cfg->cameras[] */
static inline const EmitterCamConfig* emitter_cam_cfg(int cam_id)
{
    static EmitterCamConfig s_cams[TL_MAX_CAMERAS];
    static bool inited = false;
    if (!inited) {
        for (int i = 0; i < TL_MAX_CAMERAS; i++) {
            const tl_cam_t* tc = tl_cfg_camera(i);
            if (!tc) continue;
            s_cams[i].cam_id  = tc->id;
            s_cams[i].codec   = (tc->codec_type == 1) ? Codec::H265 : Codec::H264;
            s_cams[i].bitrate = tc->bitrate;
            s_cams[i].fps     = tc->fps;
        }
        inited = true;
    }
    if (cam_id < 1 || cam_id > tl_cfg_camera_count()) return nullptr;
    return &s_cams[cam_id - 1];
}
