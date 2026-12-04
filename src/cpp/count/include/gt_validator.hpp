#pragma once
// gt_validator.hpp — ground truth comparison and accuracy metrics

#include "ground_truth.hpp"
#include "blob_detector.hpp"
#include "line_counter.hpp"
#include <cstdint>
#include <cmath>
#include <vector>

struct ValidationMetrics {
    int      frames_processed     = 0;
    int      total_gt_passengers  = 0;   // sum of GT passenger_count across frames
    int      total_detected       = 0;   // sum of our blob count across frames
    int      total_matched        = 0;   // GT passengers matched to a blob
    int      total_unmatched_blobs = 0;  // blobs with no GT passenger nearby

    uint32_t gt_total_in  = 0, gt_total_out  = 0;
    uint32_t det_total_in = 0, det_total_out = 0;
    int32_t  det_salon_count = 0;  // initial_salon + det_in - det_out

    // Per-frame spatial detection rate: fraction of visible GT passengers matched to a blob
    float detection_rate() const {
        return total_gt_passengers > 0 ? (float)total_matched / total_gt_passengers : 1.0f;
    }
    float false_positive_rate() const {
        return total_detected > 0 ? (float)total_unmatched_blobs / total_detected : 0.0f;
    }
    int in_error()  const { return (int)det_total_in  - (int)gt_total_in; }
    int out_error() const { return (int)det_total_out - (int)gt_total_out; }

    // Counting accuracy: 1.0 - |salon_error| / max(gt_salon, 1)
    float counting_accuracy() const {
        int gt_salon = (int)gt_total_in - (int)gt_total_out;
        int salon_err = det_salon_count - gt_salon;
        int gt_total = (int)gt_total_in + (int)gt_total_out;
        if (gt_total == 0) return 1.0f;
        // Accuracy based on total events: 1 - (|in_err| + |out_err|) / gt_total
        float err = (float)(std::abs(in_error()) + std::abs(out_error()));
        float acc = 1.0f - err / (float)gt_total;
        return acc > 0.0f ? acc : 0.0f;
    }
};

class GtValidator {
public:
    void update(const GroundTruthFrame& gt,
                const std::vector<Blob>& blobs,
                const CounterStats& counted,
                float fx, float fy, float cx, float cy,
                float ortho_sx = 0, float ortho_sy = 0);

    // Update only cumulative counts (for idle frames when counting is paused)
    void update_counts(const GroundTruthFrame& gt, const CounterStats& counted) {
        m_.gt_total_in   = gt.total_in;
        m_.gt_total_out  = gt.total_out;
        m_.det_total_in  = counted.total_in;
        m_.det_total_out = counted.total_out;
        m_.det_salon_count = counted.salon_count();
    }

    ValidationMetrics metrics() const { return m_; }
    void print_report() const;

private:
    ValidationMetrics m_;
};
