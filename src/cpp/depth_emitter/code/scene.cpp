#include "scene.hpp"
#include <algorithm>
#include <cstring>

void Scene::init(const SceneConfig& cfg) {
    cfg_ = cfg;
}

void Scene::render(uint16_t* zbuf, int w, int h, const PinholeCamera& cam) const {
    // Fill Z-buffer with floor depth
    uint16_t floor_d = (uint16_t)cfg_.camera_height_mm;
    for (int i = 0; i < w * h; i++) {
        zbuf[i] = floor_d;
    }

    // Render each obstacle
    for (auto& obs : cfg_.obstacles) {
        float depth_at_top = cfg_.camera_height_mm - obs.height_mm;
        if (depth_at_top < 1.0f) depth_at_top = 1.0f;

        switch (obs.type) {
        case Obstacle::POLE:
            render_pole(zbuf, w, h, cam,
                        obs.x_mm, obs.y_mm, obs.radius_mm, depth_at_top);
            break;
        case Obstacle::DOOR_FRAME:
            render_box(zbuf, w, h, cam,
                       obs.x_mm, obs.y_mm, obs.width_mm, obs.depth_mm, depth_at_top);
            break;
        case Obstacle::CABIN:
            render_box(zbuf, w, h, cam,
                       obs.x_mm, obs.y_mm, obs.width_mm, obs.depth_mm, depth_at_top);
            break;
        }
    }
}

void Scene::render_pole(uint16_t* zbuf, int w, int h, const PinholeCamera& cam,
                         float x_mm, float y_mm, float radius_mm, float depth_at_top) const {
    // Pole is a vertical cylinder — top-down it's a circle at depth_at_top
    Vec2 center = cam.project(x_mm, y_mm, depth_at_top);
    float r_px = cam.project_radius(radius_mm, depth_at_top);

    int x0 = clamp_int((int)(center.x - r_px - 1), 0, w - 1);
    int x1 = clamp_int((int)(center.x + r_px + 1), 0, w - 1);
    int y0 = clamp_int((int)(center.y - r_px - 1), 0, h - 1);
    int y1 = clamp_int((int)(center.y + r_px + 1), 0, h - 1);

    float r_px_sq = r_px * r_px;
    uint16_t d = (uint16_t)depth_at_top;

    for (int py = y0; py <= y1; py++) {
        for (int px = x0; px <= x1; px++) {
            float dx = px - center.x;
            float dy = py - center.y;
            if (dx * dx + dy * dy <= r_px_sq) {
                if (d < zbuf[py * w + px]) {
                    zbuf[py * w + px] = d;
                }
            }
        }
    }
}

void Scene::render_box(uint16_t* zbuf, int w, int h, const PinholeCamera& cam,
                        float x_mm, float y_mm, float w_mm, float d_mm, float depth_at_top) const {
    // Box top-down: rectangle at depth_at_top
    // Project 4 corners
    float half_w = w_mm / 2.0f;
    float half_d = d_mm / 2.0f;

    Vec2 tl = cam.project(x_mm - half_w, y_mm - half_d, depth_at_top);
    Vec2 br = cam.project(x_mm + half_w, y_mm + half_d, depth_at_top);

    int px0 = clamp_int((int)std::min(tl.x, br.x), 0, w - 1);
    int px1 = clamp_int((int)std::max(tl.x, br.x), 0, w - 1);
    int py0 = clamp_int((int)std::min(tl.y, br.y), 0, h - 1);
    int py1 = clamp_int((int)std::max(tl.y, br.y), 0, h - 1);

    uint16_t d = (uint16_t)depth_at_top;

    for (int py = py0; py <= py1; py++) {
        for (int px = px0; px <= px1; px++) {
            if (d < zbuf[py * w + px]) {
                zbuf[py * w + px] = d;
            }
        }
    }
}
