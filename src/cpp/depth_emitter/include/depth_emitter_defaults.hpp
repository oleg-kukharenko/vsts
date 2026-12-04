#pragma once
// depth_emitter_defaults.hpp — shared default configs for depth emitter
// Used by both standalone emitter_depth and DepthEmitterEngine (GUI)

#include "math_utils.hpp"
#include "scene.hpp"
#include "passenger.hpp"
#include "passenger_manager.hpp"
#include "shm_output.hpp"
#include "depth_protocol.hpp"
#include "ground_truth.hpp"

#include <cstring>
#include <cmath>
#include <string>
#include <vector>

inline SceneConfig depth_default_scene() {
    SceneConfig s;
    s.camera_height_mm  = 2200;   // camera at 2.2m above floor
    // Camera intrinsics: D457 @ 640x480, 87° x 58° FOV
    // fx = 640 / (2*tan(43.5°)) ≈ 337, fy = 480 / (2*tan(29°)) ≈ 433
    s.cam_fx = 337.0f; s.cam_fy = 433.0f;
    s.cam_cx = 320.0f; s.cam_cy = 240.0f;
    s.cam_w  = 640;    s.cam_h  = 480;

    // Floor fills the screen at depth 2200mm:
    //   visible_x_floor = ±320 * 2200/337 ≈ ±2089mm (total ~4.2m)
    //   visible_y_floor = ±240 * 2200/433 ≈ ±1218mm (total ~2.4m)
    // Head level (~500mm from camera):
    //   visible_x_head = ±320 * 500/337 ≈ ±475mm (total ~0.95m)
    //   visible_y_head = ±240 * 500/433 ≈ ±277mm (total ~0.55m)
    // Passengers' HEAD positions clamped to head-visible area by clamp_to_scene().

    s.door_width_mm     = 1200;
    s.door_depth_mm     = 500;
    s.door_offset_x     = 0;
    s.door_center_y     = -100;
    s.counting_line_y   = 0;
    s.exterior_y_min    = -1200;  // spawn off-screen (floor visible, head not yet)
    s.interior_y_max    = 1200;   // despawn off-screen
    s.platform_width_mm = 2000;   // floor extent (fills screen)
    s.platform_depth_mm = 1500;

    // Obstacles at floor level (visible because floor depth = 2200mm)
    // Poles at ±500mm: passage between poles = 950mm (fits 2 abreast).
    // Gap between pole and door frame = 125mm — impassable.
    s.obstacles.push_back({Obstacle::POLE, -500, 300, 0, 0, 25, 2000});
    s.obstacles.push_back({Obstacle::POLE,  500, 300, 0, 0, 25, 2000});
    s.obstacles.push_back({Obstacle::DOOR_FRAME, -650, -100, 50, 500, 0, 2100});
    s.obstacles.push_back({Obstacle::DOOR_FRAME,  650, -100, 50, 500, 0, 2100});

    return s;
}

inline ScenarioConfig depth_default_scenario(const std::string& name) {
    ScenarioConfig sc;
    sc.loop = true;

    if (name == "morning_peak") {
        sc.duration_sec = 1200;
        sc.phases = {
            {0,   300, 12, 2, 0.1f},
            {300, 300, 15, 3, 0.2f},
            {600, 300,  8, 2, 0.1f},
            {900, 300,  3, 1, 0.05f}
        };
    } else if (name == "evening_normal") {
        sc.duration_sec = 1200;
        sc.phases = {{0, 1200, 6, 5, 0.15f}};
    } else if (name == "light_traffic") {
        sc.duration_sec = 1200;
        sc.phases = {{0, 1200, 1.5f, 0.5f, 0.0f}};
    } else if (name == "group_boarding") {
        sc.duration_sec = 600;
        sc.phases = {{0, 600, 8, 1, 0.6f}};
    } else {
        sc.duration_sec = 1200;
        sc.phases = {{0, 1200, 6, 4, 0.1f}};
    }
    return sc;
}

inline RouteConfig depth_default_route() {
    RouteConfig r;
    r.travel_sec = 5.0f;    // 5s for testing (production: 120-180s)
    r.loop = true;
    r.stops = {
        { 0, 12, 55.0f, 0.40f},  // Stop 1:  0 out, 12 in -> salon 12
        { 1, 12, 60.0f, 0.40f},  // Stop 2:  1 out, 12 in -> salon 23
        { 2, 10, 55.0f, 0.35f},  // Stop 3:  2 out, 10 in -> salon 31
        { 2, 12, 60.0f, 0.40f},  // Stop 4:  2 out, 12 in -> salon 41
        { 3, 11, 60.0f, 0.35f},  // Stop 5:  3 out, 11 in -> salon 49 (peak)
        { 8,  5, 55.0f, 0.25f},  // Stop 6:  8 out,  5 in -> salon 46
        {12,  3, 55.0f, 0.20f},  // Stop 7: 12 out,  3 in -> salon 37
        {14,  1, 50.0f, 0.10f},  // Stop 8: 14 out,  1 in -> salon 24
        {12,  0, 45.0f, 0.00f},  // Stop 9: 12 out,  0 in -> salon 12
        {12,  0, 50.0f, 0.00f},  // Stop 10: 12 out, 0 in -> salon 0 (terminal)
    };
    return r;
}

// --- DRM-synchronized routes (match drm_scenario_engine.c timings exactly) ---
// Format: {pax_out, pax_in, dwell_sec, group_prob, travel_sec}

inline RouteConfig depth_drm_route_city() {
    RouteConfig r;
    r.travel_sec = 0;  // per-stop only
    r.loop = false;
    r.stops = {
        //  out  in  dwell  grp   travel   (doors open → close)
        {  0,  8, 60.0f, 0.35f, 60.0f},   // Stop 1:  60s-120s,  salon  8
        {  1, 10, 45.0f, 0.40f, 105.0f},  // Stop 2: 225s-270s,  salon 17
        {  2,  6, 30.0f, 0.30f, 165.0f},  // Stop 3: 435s-465s,  salon 21
        {  3,  8, 60.0f, 0.35f, 90.0f},   // Stop 4: 555s-615s,  salon 26
        {  5,  4, 45.0f, 0.25f, 90.0f},   // Stop 5: 705s-750s,  salon 25
        {  8,  2, 35.0f, 0.15f, 160.0f},  // Stop 6: 910s-945s,  salon 19
        { 10,  1, 45.0f, 0.10f, 90.0f},   // Stop 7: 1035s-1080s, salon 10
        { 10,  0, 15.0f, 0.00f, 105.0f},  // Terminus: 1185s-1200s, salon 0
    };
    return r;
}

inline RouteConfig depth_drm_route_incident() {
    RouteConfig r;
    r.travel_sec = 0;
    r.loop = false;
    r.stops = {
        {  0,  6, 105.0f, 0.30f, 45.0f},  // Stop 1:  45s-150s,  salon  6
        {  1,  8,  65.0f, 0.35f, 70.0f},  // Stop 2: 220s-285s,  salon 13
        {  2,  5,  20.0f, 0.30f, 115.0f}, // Stop 3: 400s-420s,  salon 16
        {  1,  7,  95.0f, 0.35f, 70.0f},  // Stop 4: 490s-585s,  salon 22
        {  3,  4,  20.0f, 0.25f, 55.0f},  // Stop 5: 640s-660s,  salon 23
        {  4,  3,  60.0f, 0.20f, 75.0f},  // Stop 6: 735s-795s,  salon 22
        {  6,  1,  20.0f, 0.10f, 85.0f},  // Stop 7: 880s-900s,  salon 17
        {  5,  2,  50.0f, 0.15f, 70.0f},  // Stop 8: 970s-1020s, salon 14
        {  7,  0,  20.0f, 0.00f, 70.0f},  // Stop 9: 1090s-1110s, salon 7
        {  7,  0,  15.0f, 0.00f, 75.0f},  // Terminus: 1185s-1200s, salon 0
    };
    return r;
}

inline RouteConfig depth_drm_route_rush() {
    RouteConfig r;
    r.travel_sec = 0;
    r.loop = false;
    r.stops = {
        {  0, 12, 45.0f, 0.40f,  0.01f},  // Stop 0:   0s-45s,   salon 12 (starts at stop)
        {  1, 10, 30.0f, 0.35f, 60.0f},   // Stop 1: 105s-135s,  salon 21
        {  2, 12, 45.0f, 0.40f, 60.0f},   // Stop 2: 195s-240s,  salon 31
        {  2,  8, 20.0f, 0.35f, 70.0f},   // Stop 3: 310s-330s,  salon 37
        {  3, 10, 30.0f, 0.35f, 60.0f},   // Stop 4: 390s-420s,  salon 44
        {  4,  8, 45.0f, 0.30f, 45.0f},   // Stop 5: 465s-510s,  salon 48 (peak)
        {  6,  3, 30.0f, 0.20f, 45.0f},   // Stop 6: 555s-585s,  salon 45
        {  8,  2, 20.0f, 0.15f, 70.0f},   // Stop 7: 655s-675s,  salon 39
        {  7,  1, 20.0f, 0.10f, 55.0f},   // Stop 8: 730s-750s,  salon 33
        { 10,  2, 60.0f, 0.15f, 60.0f},   // Stop 9: 810s-870s,  salon 25
        {  8,  0, 20.0f, 0.00f, 55.0f},   // Stop 10: 925s-945s, salon 17
        {  7,  0, 20.0f, 0.00f, 55.0f},   // Stop 11: 1000s-1020s, salon 10
        {  6,  0, 30.0f, 0.00f, 60.0f},   // Stop 12: 1080s-1110s, salon 4
        {  4,  0, 30.0f, 0.00f, 60.0f},   // Terminus: 1170s-1200s, salon 0
    };
    return r;
}

inline RouteConfig depth_drm_route_accident() {
    RouteConfig r;
    r.travel_sec = 0;
    r.loop = false;
    r.stops = {
        //  out  in  dwell  grp   travel   (doors open → close)
        {  0,  8, 50.0f, 0.35f, 30.0f},   // Stop 1:   30s-80s,   salon  8
        {  1,  6, 40.0f, 0.30f, 100.0f},  // Stop 2:  180s-220s,  salon 13
        // --- Collision at 300s, doors forced open at 310s ---
        {  3,  0, 60.0f, 0.00f, 80.0f},   // Emergency: 300s-360s, salon 10 (some exit in panic)
        {  5,  0, 90.0f, 0.00f, 30.0f},   // Evacuation: 390s-480s, salon 5
        {  5,  0, 60.0f, 0.00f, 60.0f},   // Final evac: 540s-600s, salon 0
        // After evacuation: no more passenger activity, bus empty
        {  0,  0, 600.0f, 0.00f, 600.0f}, // Idle: empty bus until scenario ends
    };
    return r;
}

inline void depth_default_passenger_ranges(PassengerRanges& adult, PassengerRanges& child) {
    // Camera at 2200mm, passengers 1650-1750mm → head depth 450-550mm (~50cm above heads).
    // From overhead D457: all adult heads look nearly identical.
    adult.head_diameter_min = 250; adult.head_diameter_max = 260;
    adult.shoulder_w_min = 400; adult.shoulder_w_max = 500;  // unused in head-dominant model
    adult.shoulder_d_min = 300; adult.shoulder_d_max = 350;
    adult.height_min = 1650; adult.height_max = 1750;    // depth 450-550mm from camera
    adult.speed_min = 0.15f; adult.speed_max = 0.35f;

    // Children (teenagers): ~15-20% smaller projected size.
    child.head_diameter_min = 230; child.head_diameter_max = 245;
    child.shoulder_w_min = 280; child.shoulder_w_max = 350;
    child.shoulder_d_min = 220; child.shoulder_d_max = 280;
    child.height_min = 1500; child.height_max = 1600;    // depth 600-700mm
    child.speed_min = 0.3f; child.speed_max = 0.6f;
}

inline std::vector<uint8_t> depth_build_config_msg(const PinholeCamera& cam, float camera_h_mm) {
    std::vector<uint8_t> buf(DMSG_HEADER_SIZE + DMSG_CONFIG_PAYLOAD_SIZE);

    auto* hdr = reinterpret_cast<DmsgHeader*>(buf.data());
    hdr->magic = DEPTH_PROTO_MAGIC;
    hdr->msg_type = DMSG_CONFIG;
    hdr->payload_bytes = DMSG_CONFIG_PAYLOAD_SIZE;

    auto* cfg = reinterpret_cast<DmsgConfigPayload*>(buf.data() + DMSG_HEADER_SIZE);
    std::memset(cfg, 0, sizeof(*cfg));
    cfg->version = DEPTH_PROTO_VERSION;
    cfg->width   = DEPTH_WIDTH;
    cfg->height  = DEPTH_HEIGHT;
    cfg->fps     = 15.0f;

    cfg->fx = cam.fx;
    cfg->fy = cam.fy;
    cfg->cx = cam.cx;
    cfg->cy = cam.cy;

    cfg->k1 = 0.0f;
    cfg->k2 = 0.0f;
    cfg->k3 = 0.0f;
    cfg->p1 = 0.0f;
    cfg->p2 = 0.0f;

    cfg->depth_scale   = 0.001f;
    cfg->baseline_mm   = 50.0f;
    cfg->min_depth_mm  = 200.0f;
    cfg->max_depth_mm  = 10000.0f;

    cfg->mount_height_mm  = camera_h_mm;
    cfg->mount_pitch_rad  = -(float)M_PI / 2.0f;

    // Orthographic projection info
    cfg->ortho_scale_x = cam.ortho_sx;
    cfg->ortho_scale_y = cam.ortho_sy;

    return buf;
}
