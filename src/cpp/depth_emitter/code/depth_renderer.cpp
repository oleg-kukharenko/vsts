#include "depth_renderer.hpp"
#include <cstring>
#include <cmath>
#include <algorithm>

void DepthRenderer::init(int width, int height, const PinholeCamera& cam, float camera_height_mm) {
    w_ = width;
    h_ = height;
    cam_ = cam;
    camera_h_ = camera_height_mm;
}

void DepthRenderer::render(uint16_t* zbuf, uint8_t* mat_mask,
                            const Scene& scene,
                            const std::vector<Passenger>& passengers) {
    // 1. Render static scene (fills floor + obstacles)
    scene.render(zbuf, w_, h_, cam_);

    // Init material mask: floor everywhere
    std::memset(mat_mask, MAT_FLOOR, w_ * h_);

    // Mark obstacle pixels (where depth < floor depth - margin)
    uint16_t floor_depth = (uint16_t)camera_h_;
    for (int i = 0; i < w_ * h_; i++) {
        if (zbuf[i] < floor_depth - 50) {
            mat_mask[i] = MAT_OBSTACLE;
        }
    }

    // 2. Render each passenger (Z-buffer handles occlusions)
    for (auto& p : passengers) {
        if (!p.active) continue;
        render_passenger(zbuf, mat_mask, p);
    }
}

void DepthRenderer::render_passenger(uint16_t* zbuf, uint8_t* mat_mask, const Passenger& p) {
    float bob = p.params.head_bob_amp_mm * std::sin(p.phase);

    float head_depth = camera_h_ - p.params.height_mm + bob;
    if (head_depth < 1.0f) head_depth = 1.0f;

    // Realistic overhead model: from a top-down D457 camera you see:
    //   1. Head (dominant, circular, closest to camera)
    //   2. Thin shoulder ring around head (+15% radius, +40mm depth)
    // Body is NOT visible from directly above — hidden under head/shoulders.

    float shoulder_depth = head_depth + 40.0f;
    float shoulder_r = p.params.head_radius_mm * 1.15f;

    // Shoulders (thin ring, rendered first so head overwrites center)
    {
        Vec2 center = cam_.project(p.x_mm, p.y_mm, shoulder_depth);
        float r_px = cam_.project_radius(shoulder_r, shoulder_depth);
        rasterize_ellipse(zbuf, mat_mask, center.x, center.y, r_px, r_px,
                          (uint16_t)shoulder_depth, MAT_SHOULDER);
    }

    // Head (closest, rendered last — overwrites shoulder center)
    {
        Vec2 center = cam_.project(p.x_mm, p.y_mm, head_depth);
        float r_px = cam_.project_radius(p.params.head_radius_mm, head_depth);
        rasterize_ellipse(zbuf, mat_mask, center.x, center.y, r_px, r_px,
                          (uint16_t)head_depth, MAT_HEAD);
    }

    // Infant on arms: not rendered as a separate blob.
    // From overhead, infant merges with parent's shoulder area —
    // parent appears slightly wider, not as two separate blobs.
    // Effect: parent with infant has +20% shoulder radius (set in generate_passenger_params).
    (void)p.params.has_infant;
}

void DepthRenderer::rasterize_ellipse(uint16_t* zbuf, uint8_t* mat_mask,
                                       float cx, float cy, float rx, float ry,
                                       uint16_t depth_val, MaterialType mat) {
    if (rx < 0.5f || ry < 0.5f) return;

    int x0 = clamp_int((int)(cx - rx - 1), 0, w_ - 1);
    int x1 = clamp_int((int)(cx + rx + 1), 0, w_ - 1);
    int y0 = clamp_int((int)(cy - ry - 1), 0, h_ - 1);
    int y1 = clamp_int((int)(cy + ry + 1), 0, h_ - 1);

    float inv_rx_sq = 1.0f / (rx * rx);
    float inv_ry_sq = 1.0f / (ry * ry);

    for (int py = y0; py <= y1; py++) {
        float dy = py - cy;
        float dy_term = dy * dy * inv_ry_sq;
        if (dy_term > 1.0f) continue;

        float x_extent = rx * std::sqrt(1.0f - dy_term);
        int sx0 = clamp_int((int)(cx - x_extent), 0, w_ - 1);
        int sx1 = clamp_int((int)(cx + x_extent), 0, w_ - 1);

        uint16_t* row = zbuf + py * w_;
        uint8_t*  mrow = mat_mask + py * w_;
        for (int px = sx0; px <= sx1; px++) {
            if (depth_val < row[px]) {
                row[px] = depth_val;
                mrow[px] = mat;
            }
        }
    }
}
