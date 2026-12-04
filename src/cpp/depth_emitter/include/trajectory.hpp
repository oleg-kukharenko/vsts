#pragma once
// trajectory.hpp — waypoint path generation for passengers through door zone

#include "math_utils.hpp"
#include <vector>

// Generate IN trajectory: exterior -> door -> interior
// door_width, door_y, exterior_y_min, interior_y_max — scene parameters
std::vector<Vec2> generate_trajectory_in(
    float door_width_mm,
    float door_center_x_mm,
    float door_center_y_mm,
    float exterior_y_min,
    float interior_y_max,
    float platform_width_mm);

// Generate OUT trajectory: interior -> door -> exterior
std::vector<Vec2> generate_trajectory_out(
    float door_width_mm,
    float door_center_x_mm,
    float door_center_y_mm,
    float exterior_y_min,
    float interior_y_max,
    float platform_width_mm);

// Advance passenger along waypoints. Returns false if reached end.
bool advance_along_waypoints(
    std::vector<Vec2>& waypoints,
    int& waypoint_idx,
    float& segment_progress,
    float speed_ms,
    float dt_s,
    float& out_x, float& out_y,
    float& out_heading);
