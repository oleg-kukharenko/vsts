#pragma once
// noise_model.hpp — D457 realistic depth noise model
// Gaussian, stereo occlusion shadows, edge mixed pixels, body-aware dropout, temporal

#include "depth_renderer.hpp" // for MaterialType
#include <cstdint>

struct NoiseConfig {
    float gaussian_sigma_base_mm  = 2.0f;
    float gaussian_sigma_per_m    = 1.5f;
    float temporal_jitter_mm      = 1.0f;

    // Zero-pixel (invalid depth) rates per material
    float zero_ratio_floor     = 0.005f; // floor is reliable
    float zero_ratio_obstacle  = 0.01f;
    float zero_ratio_head      = 0.12f;  // hair absorbs IR → high dropout
    float zero_ratio_shoulder  = 0.04f;  // clothing varies
    float zero_ratio_body      = 0.03f;

    // Stereo artifacts
    float baseline_mm          = 50.0f;  // D457 stereo baseline
    float focal_px             = 367.0f; // fx for shadow width calculation
    float stereo_shadow_thresh_mm = 80.0f; // depth discontinuity threshold
    float stereo_shadow_prob   = 0.85f;  // probability pixel in shadow zone is zeroed

    // Edge artifacts
    float edge_thresh_mm       = 50.0f;  // depth diff to detect edge
    float edge_noise_sigma_mm  = 8.0f;
    float mixed_pixel_prob     = 0.3f;   // chance of mixed pixel at fg/bg boundary
};

class NoiseModel {
public:
    void init(const NoiseConfig& cfg);

    // Apply all noise in-place. mat_mask provides per-pixel material type.
    void apply(uint16_t* zbuf, const uint8_t* mat_mask, int w, int h, uint32_t frame_seed);

private:
    NoiseConfig cfg_;

    uint64_t s_[2] = {0x12345678ABCDEF01ULL, 0xFEDCBA9876543210ULL};
    uint64_t next_rand();
    float    rand_normal();
    float    rand_uniform();

    // Individual noise passes
    void apply_stereo_shadows(uint16_t* zbuf, int w, int h);
    void apply_mixed_pixels(uint16_t* zbuf, int w, int h);
    void apply_gaussian_and_dropout(uint16_t* zbuf, const uint8_t* mat_mask, int w, int h);
};
