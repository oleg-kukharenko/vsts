#pragma once
// line_counter.hpp — counting line crossing detection

#include "centroid_tracker.hpp"
#include <cstdint>
#include <vector>

struct CounterStats {
    uint32_t total_in  = 0;
    uint32_t total_out = 0;
    uint32_t crossing_seq = 0;  // sequential crossing number (1-based)
    int32_t  initial_salon = 0;  // salon count at startup (from GT or config)

    int32_t salon_count() const {
        return initial_salon + (int32_t)total_in - (int32_t)total_out;
    }
};

struct CrossingEvent {
    uint32_t track_id;
    uint32_t display_id; // sequential passenger number (for visualization)
    uint32_t seq_num;    // sequential crossing number
    uint8_t  direction;  // 1=IN, 2=OUT
    float    x_mm, y_mm;
};

class LineCounter {
public:
    void init(float line_y_mm = 0.0f);

    // Set initial salon count (from GT or config on first frame)
    void set_initial_salon(int32_t count);

    // Check all tracks for line crossing. Returns events this frame.
    std::vector<CrossingEvent> update(std::vector<Track>& tracks);

    // Posthumous counting: check tracks that just died for uncounted crossings.
    std::vector<CrossingEvent> check_dead(const std::vector<Track>& dead_tracks);

    CounterStats stats() const { return stats_; }

private:
    float line_y_mm_ = 0.0f;
    CounterStats stats_;
};
