#include "trajectory.hpp"
#include <random>
#include <cmath>

static thread_local std::mt19937 g_rng{std::random_device{}()};

static float rand_range(float lo, float hi) {
    return std::uniform_real_distribution<float>(lo, hi)(g_rng);
}

std::vector<Vec2> generate_trajectory_in(
    float door_width_mm,
    float door_center_x_mm,
    float door_center_y_mm,
    float exterior_y_min,
    float interior_y_max,
    float platform_width_mm)
{
    std::vector<Vec2> wp;

    float half_door = door_width_mm / 2.0f;
    float half_plat = platform_width_mm / 2.0f;

    // 1. Entry point: random X within door width, at exterior edge
    float entry_x = door_center_x_mm + rand_range(-half_door * 0.8f, half_door * 0.8f);
    wp.push_back({entry_x, exterior_y_min});

    // 2. Approach door: slight convergence toward center
    float approach_x = lerp(entry_x, door_center_x_mm, rand_range(0.2f, 0.5f));
    wp.push_back({approach_x, door_center_y_mm - 100.0f});

    // 3. Door threshold
    float door_x = lerp(approach_x, door_center_x_mm, rand_range(0.1f, 0.3f));
    wp.push_back({door_x, door_center_y_mm + 100.0f});

    // 4. Inside platform: stay within corridor width (between handrail poles)
    float exit_x = rand_range(-half_door * 0.5f, half_door * 0.5f);
    wp.push_back({exit_x, interior_y_max * 0.5f});

    // 5. Exit point (disappear)
    wp.push_back({exit_x + rand_range(-100, 100), interior_y_max});

    return wp;
}

std::vector<Vec2> generate_trajectory_out(
    float door_width_mm,
    float door_center_x_mm,
    float door_center_y_mm,
    float exterior_y_min,
    float interior_y_max,
    float platform_width_mm)
{
    std::vector<Vec2> wp;

    float half_door = door_width_mm / 2.0f;
    float half_plat = platform_width_mm / 2.0f;

    // 1. Start inside (within corridor width between handrail poles)
    float start_x = rand_range(-half_door * 0.5f, half_door * 0.5f);
    wp.push_back({start_x, interior_y_max * 0.8f});

    // 2. Approach door from inside
    float approach_x = lerp(start_x, door_center_x_mm, rand_range(0.3f, 0.6f));
    wp.push_back({approach_x, door_center_y_mm + 200.0f});

    // 3. Door threshold
    float door_x = door_center_x_mm + rand_range(-half_door * 0.6f, half_door * 0.6f);
    wp.push_back({door_x, door_center_y_mm});

    // 4. Approach exit
    wp.push_back({door_x + rand_range(-50, 50), door_center_y_mm - 200.0f});

    // 5. Exit (disappear outside)
    wp.push_back({door_x + rand_range(-200, 200), exterior_y_min});

    return wp;
}

bool advance_along_waypoints(
    std::vector<Vec2>& waypoints,
    int& waypoint_idx,
    float& segment_progress,
    float speed_ms,
    float dt_s,
    float& out_x, float& out_y,
    float& out_heading)
{
    if (waypoint_idx >= (int)waypoints.size() - 1) return false;

    float speed_mm = speed_ms * 1000.0f; // convert to mm/s
    float dist_to_move = speed_mm * dt_s;

    while (dist_to_move > 0 && waypoint_idx < (int)waypoints.size() - 1) {
        Vec2 from = waypoints[waypoint_idx];
        Vec2 to   = waypoints[waypoint_idx + 1];
        Vec2 seg  = to - from;
        float seg_len = seg.length();

        if (seg_len < 1.0f) {
            waypoint_idx++;
            segment_progress = 0;
            continue;
        }

        float remaining_in_seg = seg_len * (1.0f - segment_progress);

        if (dist_to_move < remaining_in_seg) {
            segment_progress += dist_to_move / seg_len;
            dist_to_move = 0;
        } else {
            dist_to_move -= remaining_in_seg;
            waypoint_idx++;
            segment_progress = 0;
        }
    }

    // Compute current position
    if (waypoint_idx >= (int)waypoints.size() - 1) {
        auto& last = waypoints.back();
        out_x = last.x;
        out_y = last.y;
        out_heading = 0;
        return false; // reached end
    }

    Vec2 from = waypoints[waypoint_idx];
    Vec2 to   = waypoints[waypoint_idx + 1];
    out_x = lerp(from.x, to.x, segment_progress);
    out_y = lerp(from.y, to.y, segment_progress);

    Vec2 dir = to - from;
    out_heading = std::atan2(dir.y, dir.x);

    return true;
}
