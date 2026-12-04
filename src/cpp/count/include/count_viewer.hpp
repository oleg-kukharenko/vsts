#pragma once
// count_viewer.hpp — SDL2 visualization for passenger counter + DRM overlay

#include "blob_detector.hpp"
#include "centroid_tracker.hpp"
#include "line_counter.hpp"
#include "gt_validator.hpp"
#include <cstdint>
#include <vector>

// DRM display state — decoupled from drm_types.h for viewer independence
struct DrmDisplayState {
    uint8_t  priority;          // 0-7 (proc_priority_t)
    uint32_t cpu_quota_us;      // current cpu.max quota (µs per 100ms period)
    uint16_t cpu_weight;        // current cpu.weight
    float    cpu_pct;           // observed CPU% from /proc/self
    float    rss_mb;            // observed RSS in MB
    bool     drm_connected;     // DRM manager reachable?
    bool     doors_open;        // bus context
    bool     at_stop;
    bool     incident_active;
    uint8_t  incident_severity; // 1-4
    uint8_t  motion_state;      // 0=stopped, 1=moving, 2=braking
    float    speed_kmh;
};

static inline const char* drm_prio_short(uint8_t p) {
    static const char* names[] = {"FRZ","IDLE","BG","LOW","MED","HIGH","CRIT","AON"};
    return (p < 8) ? names[p] : "?";
}

struct SDL_Window;
struct SDL_Renderer;
struct SDL_Texture;

class CountViewer {
public:
    bool init(int w, int h, float scale = 1.5f);
    void destroy();

    // Returns false if user wants to quit (ESC/Q/close window).
    // Sets paused toggle on SPACE.
    bool poll_events(bool& paused);

    void render(const uint16_t* depth, int w, int h,
                const std::vector<Blob>& blobs,
                const std::vector<int>& label_map,
                const std::vector<Track>& tracks,
                const CounterStats& stats,
                const ValidationMetrics& metrics,
                float line_y_px,
                uint32_t frame_num, float fps,
                const DrmDisplayState& drm,
                int current_stop = 0, int total_stops = 0,
                uint8_t route_phase = 0);

private:
    SDL_Window*   window_   = nullptr;
    SDL_Renderer* renderer_ = nullptr;
    SDL_Texture*  texture_  = nullptr;
    uint32_t*     rgba_     = nullptr;
    int depth_w_ = 0, depth_h_ = 0;
    int disp_w_ = 0, disp_h_ = 0;
    float scale_ = 1.0f;

    static uint32_t depth_to_argb(uint16_t depth, uint16_t min_d, uint16_t max_d);
    static uint32_t label_color(int label);

    // Drawing primitives (operate on rgba_ buffer in depth-space coords)
    void draw_circle(int cx, int cy, int r, uint32_t color);
    void draw_hline(int x1, int x2, int y, uint32_t color);
    void draw_char(int x, int y, char ch, uint32_t color);
    void draw_string(int x, int y, const char* str, uint32_t color);
    void draw_number(int x, int y, int num, uint32_t color);
    void draw_panel(int x, int y, int w, int h);
};
