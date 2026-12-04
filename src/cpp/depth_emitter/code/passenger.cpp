#include "passenger.hpp"
#include <random>

static thread_local std::mt19937 g_rng{std::random_device{}()};

static float rand_range(float lo, float hi) {
    return std::uniform_real_distribution<float>(lo, hi)(g_rng);
}

PassengerParams generate_passenger_params(const PassengerRanges& adult,
                                           const PassengerRanges& child,
                                           float child_probability,
                                           float infant_probability) {
    PassengerParams p{};

    bool is_child = std::uniform_real_distribution<float>(0, 1)(g_rng) < child_probability;
    const auto& r = is_child ? child : adult;

    float head_d = rand_range(r.head_diameter_min, r.head_diameter_max);
    p.head_radius_mm = head_d / 2.0f;
    p.shoulder_w_mm  = rand_range(r.shoulder_w_min, r.shoulder_w_max) / 2.0f; // semi-axis
    p.shoulder_d_mm  = rand_range(r.shoulder_d_min, r.shoulder_d_max) / 2.0f;
    p.body_w_mm      = p.shoulder_w_mm * rand_range(0.85f, 0.95f);
    p.body_d_mm      = p.shoulder_d_mm * rand_range(0.90f, 1.0f);
    p.height_mm      = rand_range(r.height_min, r.height_max);
    p.head_depth_offset_mm = rand_range(150.0f, 200.0f);
    if (is_child) p.head_depth_offset_mm = rand_range(120.0f, 160.0f);
    p.walk_speed_ms  = rand_range(r.speed_min, r.speed_max);
    p.head_bob_amp_mm  = rand_range(r.head_bob_amp_min, r.head_bob_amp_max);
    p.head_bob_freq_hz = rand_range(r.head_bob_freq_min, r.head_bob_freq_max);
    p.is_child = is_child;

    // Infant on arms: only adults, ~5-8% probability
    p.has_infant = false;
    if (!is_child && rand_range(0, 1) < infant_probability) {
        p.has_infant = true;
        p.infant_head_radius_mm = rand_range(40.0f, 55.0f);  // baby head ~80-110mm diam
        // Held on left or right side
        float side = (rand_range(0, 1) < 0.5f) ? -1.0f : 1.0f;
        p.infant_offset_x_mm = side * rand_range(130.0f, 200.0f);
        p.infant_offset_y_mm = rand_range(-50.0f, 80.0f);   // slightly forward or back
        p.infant_height_mm   = rand_range(1100.0f, 1400.0f); // held at chest/shoulder height
        // Carrying a baby slows you down ~20%
        p.walk_speed_ms *= rand_range(0.75f, 0.85f);
        // Wider shoulders from carrying
        p.shoulder_w_mm *= rand_range(1.10f, 1.20f);
    }

    return p;
}
