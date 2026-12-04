#pragma once
// math_utils.hpp — lightweight inline math for depth emitter
// Vec2/Vec3, PinholeCamera, lerp/clamp — no Eigen3 needed

#include <cmath>
#include <cstdint>
#include <algorithm>

struct Vec2 {
    float x = 0, y = 0;

    Vec2() = default;
    Vec2(float x_, float y_) : x(x_), y(y_) {}

    Vec2 operator+(Vec2 b) const { return {x + b.x, y + b.y}; }
    Vec2 operator-(Vec2 b) const { return {x - b.x, y - b.y}; }
    Vec2 operator*(float s) const { return {x * s, y * s}; }
    Vec2& operator+=(Vec2 b) { x += b.x; y += b.y; return *this; }

    float length() const { return std::sqrt(x * x + y * y); }
    float length_sq() const { return x * x + y * y; }

    Vec2 normalized() const {
        float l = length();
        return l > 1e-6f ? Vec2{x / l, y / l} : Vec2{0, 0};
    }
};

inline float dot(Vec2 a, Vec2 b) { return a.x * b.x + a.y * b.y; }

struct Vec3 {
    float x = 0, y = 0, z = 0;

    Vec3() = default;
    Vec3(float x_, float y_, float z_) : x(x_), y(y_), z(z_) {}
};

inline float lerp(float a, float b, float t) { return a + (b - a) * t; }
inline float clampf(float v, float lo, float hi) { return std::max(lo, std::min(hi, v)); }
inline int clamp_int(int v, int lo, int hi) { return std::max(lo, std::min(hi, v)); }

// Camera model: world coords (mm) -> pixel coords
// Supports both perspective (pinhole) and orthographic modes.
struct PinholeCamera {
    float fx, fy;   // focal lengths in pixels (perspective) or scale px/mm (ortho)
    float cx, cy;   // principal point (image center)
    int   width, height;

    // Orthographic scale (px/mm). If > 0, orthographic mode is active.
    // In ortho mode, fx/fy still hold the perspective focal lengths for the protocol,
    // but projection uses ortho_sx/sy.
    float ortho_sx = 0, ortho_sy = 0;

    static PinholeCamera from_fov(int w, int h, float fov_h_deg, float fov_v_deg) {
        float fov_h_rad = fov_h_deg * (float)M_PI / 180.0f;
        float fov_v_rad = fov_v_deg * (float)M_PI / 180.0f;
        PinholeCamera c{};
        c.fx = w / (2.0f * std::tan(fov_h_rad / 2.0f));
        c.fy = h / (2.0f * std::tan(fov_v_rad / 2.0f));
        c.cx = w / 2.0f;
        c.cy = h / 2.0f;
        c.width = w;
        c.height = h;
        return c;
    }

    // Configure orthographic mode: map world extent (mm) to fill the frame.
    void set_ortho(float world_width_mm, float world_height_mm) {
        ortho_sx = (float)width  / world_width_mm;
        ortho_sy = (float)height / world_height_mm;
    }

    bool is_ortho() const { return ortho_sx > 0; }

    // Project a 3D point to pixel (u, v)
    Vec2 project(float x_mm, float y_mm, float depth_mm) const {
        if (is_ortho()) {
            return { ortho_sx * x_mm + cx, ortho_sy * y_mm + cy };
        }
        if (depth_mm < 1.0f) depth_mm = 1.0f;
        return {
            fx * x_mm / depth_mm + cx,
            fy * y_mm / depth_mm + cy
        };
    }

    // Project a world radius (mm) to pixel radius
    float project_radius(float radius_mm, float depth_mm) const {
        if (is_ortho()) {
            return ortho_sx * radius_mm;
        }
        if (depth_mm < 1.0f) depth_mm = 1.0f;
        return fx * radius_mm / depth_mm;
    }

    // Project an ellipse: semi-axes in mm -> pixel semi-axes
    Vec2 project_ellipse(float sx_mm, float sy_mm, float depth_mm) const {
        if (is_ortho()) {
            return { ortho_sx * sx_mm, ortho_sy * sy_mm };
        }
        if (depth_mm < 1.0f) depth_mm = 1.0f;
        return {
            fx * sx_mm / depth_mm,
            fy * sy_mm / depth_mm
        };
    }
};
