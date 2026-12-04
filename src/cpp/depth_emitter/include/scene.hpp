#pragma once
// scene.hpp — static scene geometry: floor, door, poles, driver cabin

#include "math_utils.hpp"
#include <vector>

struct Obstacle {
    enum Type { POLE, DOOR_FRAME, CABIN };
    Type  type;
    float x_mm, y_mm;        // center position on floor plane
    float width_mm, depth_mm; // bounding box (for DOOR_FRAME / CABIN)
    float radius_mm;          // for POLE
    float height_mm;          // top of obstacle (distance from floor)
};

struct SceneConfig {
    float camera_height_mm = 2400.0f;

    // Camera intrinsics (needed for visible-area clamping)
    float cam_fx = 337.0f, cam_fy = 433.0f;
    float cam_cx = 320.0f, cam_cy = 240.0f;
    int   cam_w = 640, cam_h = 480;

    // Orthographic mode (if > 0, use ortho instead of perspective for clamping)
    float ortho_sx = 0, ortho_sy = 0;

    // Door
    float door_width_mm  = 1200.0f;
    float door_depth_mm  = 500.0f;
    float door_offset_x  = 0.0f;
    float door_center_y  = -200.0f;  // negative = toward exterior

    // Counting line Y (door threshold)
    float counting_line_y = 0.0f;    // Y=0 = threshold

    // Exterior/interior bounds (spawn/despawn — may be off-screen)
    float exterior_y_min = -1200.0f; // where passengers appear from outside
    float interior_y_max = 1500.0f;  // where passengers disappear inside

    // Platform (physical width, may be larger than camera FOV)
    float platform_width_mm = 2000.0f;
    float platform_depth_mm = 1500.0f;

    std::vector<Obstacle> obstacles;

    // Compute max visible X for passenger center at given head depth (mm).
    // Accounts for body radius to keep entire blob within frame.
    float visible_x_max(float head_depth_mm, float body_radius_mm = 150.0f) const {
        if (ortho_sx > 0) {
            // Ortho: (x + radius) * scale + cx < cam_w
            float x_max = ((float)cam_w - cam_cx) / ortho_sx - body_radius_mm;
            float x_min_abs = cam_cx / ortho_sx - body_radius_mm;
            return std::min(x_max, x_min_abs);
        }
        // Perspective: (x + radius) * fx / depth + cx < cam_w
        float x_max = ((float)cam_w - cam_cx) * head_depth_mm / cam_fx - body_radius_mm;
        float x_min_abs = cam_cx * head_depth_mm / cam_fx - body_radius_mm;
        return std::min(x_max, x_min_abs);
    }

    // Compute visible Y range at given head depth
    float visible_y_max(float head_depth_mm, float body_radius_mm = 150.0f) const {
        if (ortho_sy > 0) {
            float y_max = ((float)cam_h - cam_cy) / ortho_sy - body_radius_mm;
            float y_min_abs = cam_cy / ortho_sy - body_radius_mm;
            return std::min(y_max, y_min_abs);
        }
        float y_max = ((float)cam_h - cam_cy) * head_depth_mm / cam_fy - body_radius_mm;
        float y_min_abs = cam_cy * head_depth_mm / cam_fy - body_radius_mm;
        return std::min(y_max, y_min_abs);
    }
};

class Scene {
public:
    void init(const SceneConfig& cfg);

    // Render static geometry into Z-buffer
    void render(uint16_t* zbuf, int w, int h, const PinholeCamera& cam) const;

    const SceneConfig& config() const { return cfg_; }

private:
    SceneConfig cfg_;

    void render_pole(uint16_t* zbuf, int w, int h, const PinholeCamera& cam,
                     float x_mm, float y_mm, float radius_mm, float height_mm) const;
    void render_box(uint16_t* zbuf, int w, int h, const PinholeCamera& cam,
                    float x_mm, float y_mm, float w_mm, float d_mm, float height_mm) const;
};
