#pragma once
// passenger.hpp — passenger body model and parameters

#include "math_utils.hpp"
#include <vector>
#include <cstdint>

struct PassengerParams {
    float head_radius_mm;
    float shoulder_w_mm;     // semi-axis X
    float shoulder_d_mm;     // semi-axis Y
    float body_w_mm;
    float body_d_mm;
    float height_mm;         // standing height
    float head_depth_offset_mm; // shoulder-to-head depth delta
    float walk_speed_ms;
    float head_bob_amp_mm;
    float head_bob_freq_hz;
    bool  is_child;

    // Infant on arms (adult only)
    bool  has_infant = false;
    float infant_head_radius_mm = 0; // ~40-50mm (head ~80-100mm diam)
    float infant_offset_x_mm = 0;    // lateral offset from center (+/- = left/right)
    float infant_offset_y_mm = 0;    // forward offset
    float infant_height_mm = 0;      // height infant is held at (~1100-1400mm)
};

struct Passenger {
    uint32_t        id;
    PassengerParams params;
    uint8_t         direction;    // 0=IN, 1=OUT

    // Position (world coords, mm, origin = camera projection on floor)
    float x_mm = 0, y_mm = 0;

    // Walk cycle
    float phase     = 0;       // current phase (radians)
    float elapsed_s = 0;       // time alive

    // Trajectory
    std::vector<Vec2> waypoints;
    int   waypoint_idx = 0;
    float segment_progress = 0; // 0..1 along current segment

    // State
    bool  active  = true;
    bool  crossed = false;  // crossed counting line this frame
    bool  counted = false;  // already counted (crossed line at least once)
};

// Generate random passenger parameters within ranges
struct PassengerRanges {
    // Head: from overhead all adults look nearly identical (~12% projected variation)
    float head_diameter_min = 250, head_diameter_max = 260;
    // Shoulders/body no longer used for rendering (head-dominant model)
    float shoulder_w_min = 400, shoulder_w_max = 500;
    float shoulder_d_min = 300, shoulder_d_max = 350;
    float height_min = 1650, height_max = 1750;   // cam 2200mm → depth 450-550mm
    float speed_min = 0.15f, speed_max = 0.35f;
    float head_bob_amp_min = 10, head_bob_amp_max = 20;
    float head_bob_freq_min = 1.5f, head_bob_freq_max = 2.5f;
};

PassengerParams generate_passenger_params(const PassengerRanges& adult,
                                           const PassengerRanges& child,
                                           float child_probability,
                                           float infant_probability = 0.0f);
