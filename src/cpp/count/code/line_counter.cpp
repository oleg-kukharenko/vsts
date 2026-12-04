#include "line_counter.hpp"
#include <cmath>

void LineCounter::init(float line_y_mm) {
    line_y_mm_ = line_y_mm;
    stats_ = {};
}

void LineCounter::set_initial_salon(int32_t count) {
    stats_.initial_salon = count;
}

std::vector<CrossingEvent> LineCounter::update(std::vector<Track>& tracks) {
    std::vector<CrossingEvent> events;

    // Hysteresis margin: start_y must be this far from line on the OPPOSITE side.
    // Increased from 100 to 150mm to reduce false crossings from noise tracks.
    constexpr float MARGIN_MM = 150.0f;
    // Minimum age: 12 frames (0.8s).
    constexpr int MIN_AGE = 12;
    // Minimum velocity to confirm direction (m/s).
    constexpr float MIN_VY_MS = 0.04f;
    constexpr float MIN_VY_RELAXED = 0.01f;
    constexpr float LARGE_DISP_MM = 300.0f;
    // Allow counting during brief misses (up to 3 frames ~0.2s).
    // ORIGINAL baseline value.
    constexpr int MAX_MISS_FOR_COUNT = 3;

    float line_lo = line_y_mm_ - MARGIN_MM;
    float line_hi = line_y_mm_ + MARGIN_MM;

    // Minimum blob size for counting: filters noise tracks from small blobs
    constexpr int MIN_PIXEL_FOR_COUNT = 80;

    for (auto& t : tracks) {
        if (t.age < MIN_AGE) continue;
        if (t.counted) continue;
        if (t.miss_count > MAX_MISS_FOR_COUNT) continue;
        if (t.pixel_count < MIN_PIXEL_FOR_COUNT) continue;

        // Displacement-based velocity relaxation
        float disp = std::abs(t.y_mm - t.start_y_mm);
        float vy_thresh = (disp > LARGE_DISP_MM) ? MIN_VY_RELAXED : MIN_VY_MS;

        // IN: started below line, now above line, velocity confirms
        if (t.start_y_mm < line_lo && t.y_mm > line_hi && t.vy_ms > vy_thresh) {
            t.direction = 1;
            t.counted = true;
            stats_.total_in++;
            uint32_t seq = ++stats_.crossing_seq;
            events.push_back({t.id, t.display_id, seq, 1, t.x_mm, t.y_mm});
        }
        // OUT: started above line, now below line, velocity confirms
        else if (t.start_y_mm > line_hi && t.y_mm < line_lo && t.vy_ms < -vy_thresh) {
            t.direction = 2;
            t.counted = true;
            stats_.total_out++;
            uint32_t seq = ++stats_.crossing_seq;
            events.push_back({t.id, t.display_id, seq, 2, t.x_mm, t.y_mm});
        }
    }

    return events;
}

std::vector<CrossingEvent> LineCounter::check_dead(const std::vector<Track>& dead_tracks) {
    std::vector<CrossingEvent> events;

    constexpr float MARGIN_MM = 100.0f;
    // Posthumous counting: stricter criteria.
    // Track must have lived long enough and traveled far enough.
    constexpr int MIN_POSTHUMOUS_AGE = 10;
    constexpr float MIN_POSTHUMOUS_DISP = 400.0f;

    float line_lo = line_y_mm_ - MARGIN_MM;
    float line_hi = line_y_mm_ + MARGIN_MM;

    for (const auto& t : dead_tracks) {
        if (t.counted) continue;
        if (t.age < MIN_POSTHUMOUS_AGE) continue;

        float disp = std::abs(t.y_mm - t.start_y_mm);
        if (disp < MIN_POSTHUMOUS_DISP) continue;

        // IN: started below line, ended above line
        if (t.start_y_mm < line_lo && t.y_mm > line_hi) {
            stats_.total_in++;
            uint32_t seq = ++stats_.crossing_seq;
            events.push_back({t.id, t.display_id, seq, 1, t.x_mm, t.y_mm});
        }
        // OUT: started above line, ended below line
        else if (t.start_y_mm > line_hi && t.y_mm < line_lo) {
            stats_.total_out++;
            uint32_t seq = ++stats_.crossing_seq;
            events.push_back({t.id, t.display_id, seq, 2, t.x_mm, t.y_mm});
        }
    }

    return events;
}
