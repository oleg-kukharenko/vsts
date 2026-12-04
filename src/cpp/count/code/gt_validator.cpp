#include "gt_validator.hpp"
#include <cstdio>
#include <cmath>

// Check if a GT passenger's head projects within the camera frame
static bool is_visible(const PassengerGT& p, float fx, float fy, float cx, float cy,
                        int frame_w, int frame_h,
                        float ortho_sx, float ortho_sy,
                        float margin_px = 20.0f) {
    float u, v;
    if (ortho_sx > 0 && ortho_sy > 0) {
        u = ortho_sx * p.x_mm + cx;
        v = ortho_sy * p.y_mm + cy;
    } else {
        if (p.head_depth_mm < 1.0f) return false;
        u = p.x_mm * fx / p.head_depth_mm + cx;
        v = p.y_mm * fy / p.head_depth_mm + cy;
    }
    return u >= margin_px && u < frame_w - margin_px &&
           v >= margin_px && v < frame_h - margin_px;
}

// Convert blob pixel centroid to world coordinates
static void blob_to_world(float u, float v, float depth_mm,
                           float fx, float fy, float cx, float cy,
                           float ortho_sx, float ortho_sy,
                           float& x_mm, float& y_mm) {
    if (ortho_sx > 0 && ortho_sy > 0) {
        x_mm = (u - cx) / ortho_sx;
        y_mm = (v - cy) / ortho_sy;
    } else {
        x_mm = (u - cx) * depth_mm / fx;
        y_mm = (v - cy) * depth_mm / fy;
    }
}

void GtValidator::update(const GroundTruthFrame& gt,
                          const std::vector<Blob>& blobs,
                          const CounterStats& counted,
                          float fx, float fy, float cx, float cy,
                          float ortho_sx, float ortho_sy) {
    m_.frames_processed++;
    m_.total_detected += (int)blobs.size();

    // Update cumulative counts
    m_.gt_total_in  = gt.total_in;
    m_.gt_total_out = gt.total_out;
    m_.det_total_in  = counted.total_in;
    m_.det_total_out = counted.total_out;
    m_.det_salon_count = counted.salon_count();

    // Only count GT passengers whose head is VISIBLE in the camera frame.
    constexpr int FRAME_W = 640, FRAME_H = 480;

    for (uint32_t gi = 0; gi < gt.passenger_count; gi++) {
        const auto& p = gt.passengers[gi];
        if (!is_visible(p, fx, fy, cx, cy, FRAME_W, FRAME_H, ortho_sx, ortho_sy)) continue;

        m_.total_gt_passengers++;

        // Find nearest blob in world coordinates
        float best_dist = 1e9f;
        for (const auto& b : blobs) {
            float blob_x_mm, blob_y_mm;
            blob_to_world(b.centroid_u, b.centroid_v, b.mean_depth_mm,
                          fx, fy, cx, cy, ortho_sx, ortho_sy,
                          blob_x_mm, blob_y_mm);
            float dx = blob_x_mm - p.x_mm;
            float dy = blob_y_mm - p.y_mm;
            float dist = std::sqrt(dx * dx + dy * dy);
            if (dist < best_dist) best_dist = dist;
        }

        if (best_dist < 400.0f) {
            m_.total_matched++;
        }
    }

    // Count blobs with no nearby visible GT passenger (false positives)
    for (const auto& b : blobs) {
        float blob_x_mm, blob_y_mm;
        blob_to_world(b.centroid_u, b.centroid_v, b.mean_depth_mm,
                      fx, fy, cx, cy, ortho_sx, ortho_sy,
                      blob_x_mm, blob_y_mm);
        float best_dist = 1e9f;
        for (uint32_t gi = 0; gi < gt.passenger_count; gi++) {
            const auto& p = gt.passengers[gi];
            if (p.head_depth_mm < 1.0f) continue;
            float dx = blob_x_mm - p.x_mm;
            float dy = blob_y_mm - p.y_mm;
            float dist = std::sqrt(dx * dx + dy * dy);
            if (dist < best_dist) best_dist = dist;
        }
        if (best_dist >= 400.0f) {
            m_.total_unmatched_blobs++;
        }
    }
}

void GtValidator::print_report() const {
    std::printf("\n");
    std::printf("========== Validation Report ==========\n");
    std::printf("  Frames processed:  %d\n", m_.frames_processed);
    std::printf("  Detection rate:    %.1f%% (%d/%d visible)\n",
                m_.detection_rate() * 100.0f, m_.total_matched, m_.total_gt_passengers);
    std::printf("  False positive:    %.1f%%\n", m_.false_positive_rate() * 100.0f);
    std::printf("  --- Counting ---\n");
    std::printf("  GT  IN: %-4u  OUT: %-4u  Salon: %d\n",
                m_.gt_total_in, m_.gt_total_out, (int)m_.gt_total_in - (int)m_.gt_total_out);
    std::printf("  Det IN: %-4u  OUT: %-4u  Salon: %d\n",
                m_.det_total_in, m_.det_total_out, m_.det_salon_count);
    std::printf("  IN error:  %+d\n", m_.in_error());
    std::printf("  OUT error: %+d\n", m_.out_error());
    std::printf("  Count accuracy: %.1f%%\n", m_.counting_accuracy() * 100.0f);
    std::printf("=======================================\n");
}
