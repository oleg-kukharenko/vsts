#pragma once
// centroid_tracker.hpp — multi-frame centroid tracking with persistent IDs

#include "blob_detector.hpp"
#include <cstdint>
#include <vector>

struct Track {
    uint32_t id;
    uint32_t display_id;             // sequential passenger number (for visualization)
    float    x_mm, y_mm;            // world coords (current)
    float    prev_x_mm, prev_y_mm;  // world coords (previous frame)
    float    start_y_mm;            // Y at track creation (for counting)
    float    vx_ms, vy_ms;          // velocity (m/s), EMA-smoothed
    float    mean_depth_mm;
    float    pixel_u, pixel_v;      // last known pixel coords (for rendering)
    int      age;                    // frames since creation
    int      miss_count;            // consecutive frames without match
    int      pixel_count;           // last blob size
    bool     counted;               // already crossed counting line
    uint8_t  direction;             // 0=unknown, 1=IN, 2=OUT
};

struct TrackerConfig {
    float max_match_dist_mm = 400.0f;   // max distance for blob-track match
    int   max_miss_frames   = 20;       // remove track after N misses (~1.3s)
    float velocity_ema      = 0.3f;     // EMA coefficient for velocity
    float position_ema      = 0.5f;     // EMA for position smoothing (1.0 = no smoothing)
    float fps               = 15.0f;    // for velocity calculation
};

class CentroidTracker {
public:
    void init(const TrackerConfig& cfg, float fx, float fy, float cx, float cy,
              float ortho_sx = 0, float ortho_sy = 0);

    // Match blobs to existing tracks, create/remove tracks
    void update(const std::vector<Blob>& blobs);

    // Clear all tracks (for idle mode transitions — keeps display_id counter)
    void clear() { tracks_.clear(); dead_tracks_.clear(); }

    // Full reset for new scenario (resets display_id numbering)
    void reset() { tracks_.clear(); dead_tracks_.clear(); next_id_ = 1; next_display_id_ = 1; }

    const std::vector<Track>& tracks() const { return tracks_; }
    std::vector<Track>& tracks() { return tracks_; }

    // Tracks removed this frame (for posthumous counting)
    const std::vector<Track>& dead_tracks() const { return dead_tracks_; }

private:
    TrackerConfig cfg_;
    float fx_, fy_, cx_, cy_;
    float ortho_sx_ = 0, ortho_sy_ = 0;
    std::vector<Track> tracks_;
    std::vector<Track> dead_tracks_;
    uint32_t next_id_ = 1;
    uint32_t next_display_id_ = 1;  // sequential passenger number (reset on clear)

    void to_world(float u, float v, float depth_mm, float& x_mm, float& y_mm);
};
