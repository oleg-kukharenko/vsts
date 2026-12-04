#include "centroid_tracker.hpp"
#include <cmath>
#include <algorithm>
#include <limits>

void CentroidTracker::init(const TrackerConfig& cfg, float fx, float fy, float cx, float cy,
                            float ortho_sx, float ortho_sy) {
    cfg_ = cfg;
    fx_ = fx;
    fy_ = fy;
    cx_ = cx;
    cy_ = cy;
    ortho_sx_ = ortho_sx;
    ortho_sy_ = ortho_sy;
    tracks_.clear();
    next_id_ = 1;
}

void CentroidTracker::to_world(float u, float v, float depth_mm, float& x_mm, float& y_mm) {
    if (ortho_sx_ > 0 && ortho_sy_ > 0) {
        // Orthographic: pixel = scale * world + offset → world = (pixel - offset) / scale
        x_mm = (u - cx_) / ortho_sx_;
        y_mm = (v - cy_) / ortho_sy_;
    } else {
        // Perspective: pixel = fx * world / depth + cx → world = (pixel - cx) * depth / fx
        x_mm = (u - cx_) * depth_mm / fx_;
        y_mm = (v - cy_) * depth_mm / fy_;
    }
}

void CentroidTracker::update(const std::vector<Blob>& blobs) {
    float dt = 1.0f / cfg_.fps;

    // Convert blob centroids to world coords
    struct BlobWorld {
        float x_mm, y_mm, depth_mm;
        int   pixel_count;
        bool  matched = false;
    };
    std::vector<BlobWorld> bw(blobs.size());
    for (size_t i = 0; i < blobs.size(); i++) {
        to_world(blobs[i].centroid_u, blobs[i].centroid_v, blobs[i].mean_depth_mm,
                 bw[i].x_mm, bw[i].y_mm);
        bw[i].depth_mm = blobs[i].mean_depth_mm;
        bw[i].pixel_count = blobs[i].pixel_count;
    }

    // Mark all tracks as unmatched
    std::vector<bool> track_matched(tracks_.size(), false);

    // Build cost matrix with size gating + spatial + depth penalties
    struct Match {
        int   blob_idx;
        int   track_idx;
        float dist;
    };
    std::vector<Match> candidates;
    candidates.reserve(blobs.size() * tracks_.size());

    for (size_t bi = 0; bi < bw.size(); bi++) {
        for (size_t ti = 0; ti < tracks_.size(); ti++) {
            // SIZE GATING: reject blobs whose pixel count differs too much from track.
            // This prevents tracks from locking onto merged blobs (2+ people merged),
            // which is the root cause of the "billiard ball" centroid scatter.
            if (tracks_[ti].pixel_count > 0) {
                float size_ratio = (float)bw[bi].pixel_count / tracks_[ti].pixel_count;
                if (size_ratio > 2.0f || size_ratio < 0.5f) continue;
            }

            // Match against PREDICTED position (current + velocity*dt)
            float pred_x = tracks_[ti].x_mm + tracks_[ti].vx_ms * 1000.0f * dt;
            float pred_y = tracks_[ti].y_mm + tracks_[ti].vy_ms * 1000.0f * dt;
            float dx = bw[bi].x_mm - pred_x;
            float dy = bw[bi].y_mm - pred_y;
            float spatial_dist = std::sqrt(dx * dx + dy * dy);
            if (spatial_dist >= cfg_.max_match_dist_mm) continue;

            // Depth difference penalty
            float depth_diff = std::abs(bw[bi].depth_mm - tracks_[ti].mean_depth_mm);
            float cost = spatial_dist + 0.5f * depth_diff;
            candidates.push_back({(int)bi, (int)ti, cost});
        }
    }

    // Sort by cost (greedy: lowest first)
    std::sort(candidates.begin(), candidates.end(),
              [](const Match& a, const Match& b) { return a.dist < b.dist; });

    // Assign matches
    for (auto& m : candidates) {
        if (bw[m.blob_idx].matched || track_matched[m.track_idx]) continue;

        bw[m.blob_idx].matched = true;
        track_matched[m.track_idx] = true;

        Track& t = tracks_[m.track_idx];
        t.prev_x_mm = t.x_mm;
        t.prev_y_mm = t.y_mm;

        // EMA position smoothing: reduces jitter from blob centroid noise.
        // Raw blob position is blended with previous track position.
        float raw_x = bw[m.blob_idx].x_mm;
        float raw_y = bw[m.blob_idx].y_mm;
        float alpha = cfg_.position_ema;
        if (t.age <= 2) alpha = 1.0f; // no smoothing for first frames (need to converge)
        t.x_mm = t.x_mm * (1.0f - alpha) + raw_x * alpha;
        t.y_mm = t.y_mm * (1.0f - alpha) + raw_y * alpha;

        t.mean_depth_mm = bw[m.blob_idx].depth_mm;
        t.pixel_u = blobs[m.blob_idx].centroid_u;
        t.pixel_v = blobs[m.blob_idx].centroid_v;
        t.pixel_count = bw[m.blob_idx].pixel_count;
        t.miss_count = 0;
        t.age++;

        // Lazy display_id: assign once track survives 5 frames (proves it's real, not noise)
        if (t.display_id == 0 && t.age >= 5) {
            t.display_id = next_display_id_++;
        }

        // Jump detection: if displacement > 200mm/frame, likely a swap or centroid glitch.
        // Reset velocity only (not start_y_mm) — prevents wrong velocity from building up.
        float dx_move = t.x_mm - t.prev_x_mm;
        float dy_move = t.y_mm - t.prev_y_mm;
        float displacement = std::sqrt(dx_move * dx_move + dy_move * dy_move);
        constexpr float MAX_DISP_MM = 200.0f;

        if (displacement > MAX_DISP_MM) {
            t.vx_ms = 0;
            t.vy_ms = 0;
        } else {
            // Normal EMA velocity update
            float vx = dx_move / 1000.0f / dt;
            float vy = dy_move / 1000.0f / dt;
            t.vx_ms = t.vx_ms * (1.0f - cfg_.velocity_ema) + vx * cfg_.velocity_ema;
            t.vy_ms = t.vy_ms * (1.0f - cfg_.velocity_ema) + vy * cfg_.velocity_ema;
        }
    }

    // Save original track count before adding new tracks
    size_t orig_track_count = tracks_.size();

    // Unmatched blobs → new tracks
    for (size_t bi = 0; bi < bw.size(); bi++) {
        if (bw[bi].matched) continue;

        Track t{};
        t.id = next_id_++;
        t.display_id = 0;  // assigned lazily once track proves real
        t.x_mm = bw[bi].x_mm;
        t.y_mm = bw[bi].y_mm;
        t.prev_x_mm = t.x_mm;
        t.prev_y_mm = t.y_mm;
        t.start_y_mm = t.y_mm;
        t.vx_ms = 0;
        t.vy_ms = 0;
        t.mean_depth_mm = bw[bi].depth_mm;
        t.pixel_u = blobs[bi].centroid_u;
        t.pixel_v = blobs[bi].centroid_v;
        t.pixel_count = bw[bi].pixel_count;
        t.age = 1;
        t.miss_count = 0;
        t.counted = false;
        t.direction = 0;
        tracks_.push_back(t);
    }

    // Unmatched tracks → increment miss, predict position
    for (size_t ti = 0; ti < orig_track_count; ti++) {
        if (track_matched[ti]) continue;

        Track& t = tracks_[ti];
        t.prev_x_mm = t.x_mm;
        t.prev_y_mm = t.y_mm;
        t.x_mm += t.vx_ms * 1000.0f * dt;
        t.y_mm += t.vy_ms * 1000.0f * dt;
        t.miss_count++;
        t.age++;
    }

    // Collect dead tracks for posthumous counting, then remove
    dead_tracks_.clear();
    for (const auto& t : tracks_) {
        if (t.miss_count > cfg_.max_miss_frames) {
            dead_tracks_.push_back(t);
        }
    }
    tracks_.erase(
        std::remove_if(tracks_.begin(), tracks_.end(),
                        [this](const Track& t) { return t.miss_count > cfg_.max_miss_frames; }),
        tracks_.end());
}
