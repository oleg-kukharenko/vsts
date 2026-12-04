#include "noise_model.hpp"
#include <cmath>
#include <cstring>
#include <algorithm>

void NoiseModel::init(const NoiseConfig& cfg) {
    cfg_ = cfg;
}

uint64_t NoiseModel::next_rand() {
    uint64_t s1 = s_[0];
    uint64_t s0 = s_[1];
    uint64_t result = s0 + s1;
    s_[0] = s0;
    s1 ^= s1 << 23;
    s_[1] = s1 ^ s0 ^ (s1 >> 17) ^ (s0 >> 26);
    return result;
}

float NoiseModel::rand_normal() {
    float u1 = rand_uniform();
    float u2 = rand_uniform();
    if (u1 < 1e-10f) u1 = 1e-10f;
    return std::sqrt(-2.0f * std::log(u1)) * std::cos(2.0f * (float)M_PI * u2);
}

float NoiseModel::rand_uniform() {
    return (next_rand() >> 11) * (1.0 / 9007199254740992.0);
}

void NoiseModel::apply(uint16_t* zbuf, const uint8_t* mat_mask, int w, int h, uint32_t frame_seed) {
    // Seed PRNG
    s_[0] = 0x12345678ABCDEF01ULL ^ ((uint64_t)frame_seed * 6364136223846793005ULL);
    s_[1] = 0xFEDCBA9876543210ULL ^ ((uint64_t)frame_seed * 1442695040888963407ULL);

    // Order matters: stereo shadows first (structural), then mixed pixels, then noise
    apply_stereo_shadows(zbuf, w, h);
    apply_mixed_pixels(zbuf, w, h);
    apply_gaussian_and_dropout(zbuf, mat_mask, w, h);
}

void NoiseModel::apply_stereo_shadows(uint16_t* zbuf, int w, int h) {
    // D457 stereo creates shadow zones on the RIGHT side of foreground objects
    // (left camera reference). Shadow width = baseline * fx / depth_fg
    float baseline = cfg_.baseline_mm;
    float fx = cfg_.focal_px;
    float thresh = cfg_.stereo_shadow_thresh_mm;

    for (int y = 0; y < h; y++) {
        uint16_t* row = zbuf + y * w;

        for (int x = 1; x < w; x++) {
            uint16_t d_left  = row[x - 1];
            uint16_t d_here  = row[x];

            if (d_left == 0 || d_here == 0) continue;

            // Foreground-to-background transition (left pixel is closer)
            int diff = (int)d_here - (int)d_left;
            if (diff > (int)thresh) {
                float fg_depth = (float)d_left;
                int shadow_width = (int)(baseline * fx / fg_depth);
                shadow_width = std::min(shadow_width, 40); // cap

                for (int sx = 0; sx < shadow_width && (x + sx) < w; sx++) {
                    int idx = y * w + x + sx;
                    if ((int)zbuf[idx] - (int)d_left > (int)thresh / 2) {
                        if (rand_uniform() < cfg_.stereo_shadow_prob) {
                            zbuf[idx] = 0;
                        }
                    }
                }
                x += shadow_width - 1; // skip processed zone
            }
        }
    }
}

void NoiseModel::apply_mixed_pixels(uint16_t* zbuf, int w, int h) {
    // At fg/bg boundaries, stereo matching produces "mixed pixels"
    float thresh = cfg_.edge_thresh_mm;

    for (int y = 0; y < h; y++) {
        uint16_t* row = zbuf + y * w;
        for (int x = 1; x < w - 1; x++) {
            if (row[x] == 0) continue;

            uint16_t d = row[x];
            bool left_edge  = (row[x-1] != 0) && (std::abs((int)d - (int)row[x-1]) > (int)thresh);
            bool right_edge = (row[x+1] != 0) && (std::abs((int)d - (int)row[x+1]) > (int)thresh);

            if ((left_edge || right_edge) && rand_uniform() < cfg_.mixed_pixel_prob) {
                uint16_t other = left_edge ? row[x-1] : row[x+1];
                uint16_t lo = std::min(d, other);
                uint16_t hi = std::max(d, other);
                row[x] = lo + (uint16_t)(rand_uniform() * (hi - lo));
            }
        }
    }
}

void NoiseModel::apply_gaussian_and_dropout(uint16_t* zbuf, const uint8_t* mat_mask, int w, int h) {
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            int idx = y * w + x;
            uint16_t d = zbuf[idx];
            if (d == 0) continue;

            float depth_m = d / 1000.0f;
            uint8_t mat = mat_mask[idx];

            // Edge detection
            bool is_edge = false;
            if (x > 0 && zbuf[idx-1] != 0 &&
                std::abs((int)d - (int)zbuf[idx-1]) > (int)cfg_.edge_thresh_mm)
                is_edge = true;
            if (x < w-1 && zbuf[idx+1] != 0 &&
                std::abs((int)d - (int)zbuf[idx+1]) > (int)cfg_.edge_thresh_mm)
                is_edge = true;

            // Gaussian noise
            float sigma = cfg_.gaussian_sigma_base_mm + cfg_.gaussian_sigma_per_m * depth_m;
            if (is_edge) sigma = std::max(sigma, cfg_.edge_noise_sigma_mm);

            float noise = rand_normal() * sigma + rand_normal() * cfg_.temporal_jitter_mm;
            float noisy_d = std::max(1.0f, std::min(65534.0f, (float)d + noise));
            zbuf[idx] = (uint16_t)noisy_d;

            // Material-aware dropout
            float zero_prob;
            switch (mat) {
                case MAT_HEAD:     zero_prob = cfg_.zero_ratio_head; break;
                case MAT_SHOULDER: zero_prob = cfg_.zero_ratio_shoulder; break;
                case MAT_BODY:     zero_prob = cfg_.zero_ratio_body; break;
                case MAT_OBSTACLE: zero_prob = cfg_.zero_ratio_obstacle; break;
                default:           zero_prob = cfg_.zero_ratio_floor; break;
            }
            if (is_edge) zero_prob *= 2.5f;

            // Hair zone: extra dropout for top portion of head
            if (mat == MAT_HEAD && y < h - 3 && mat_mask[idx + 2*w] == MAT_HEAD) {
                zero_prob += 0.08f;
            }

            if (rand_uniform() < zero_prob) {
                zbuf[idx] = 0;
            }
        }
    }
}
