#pragma once
// depth_renderer.hpp — Z-buffer renderer: scene + passengers -> Z16 frame + material mask

#include "math_utils.hpp"
#include "scene.hpp"
#include "passenger.hpp"
#include <vector>
#include <cstdint>

// Material types for body-aware noise
enum MaterialType : uint8_t {
    MAT_FLOOR     = 0,  // floor / static scene
    MAT_OBSTACLE  = 1,  // poles, door frames, cabin
    MAT_HEAD      = 2,  // passenger head (hair -> high dropout)
    MAT_SHOULDER  = 3,  // passenger shoulders
    MAT_BODY      = 4,  // passenger torso/clothing
};

class DepthRenderer {
public:
    void init(int width, int height, const PinholeCamera& cam, float camera_height_mm);

    // Render a complete frame: static scene + passengers -> zbuf + material mask
    void render(uint16_t* zbuf, uint8_t* mat_mask,
                const Scene& scene,
                const std::vector<Passenger>& passengers);

private:
    int   w_ = 640, h_ = 480;
    PinholeCamera cam_;
    float camera_h_ = 2400.0f;

    void render_passenger(uint16_t* zbuf, uint8_t* mat_mask, const Passenger& p);

    void rasterize_ellipse(uint16_t* zbuf, uint8_t* mat_mask,
                           float cx, float cy, float rx, float ry,
                           uint16_t depth_val, MaterialType mat);
};
