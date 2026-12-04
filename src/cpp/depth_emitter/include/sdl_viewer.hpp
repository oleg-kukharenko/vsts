#pragma once
// sdl_viewer.hpp — optional SDL2 depth visualization (turbo colormap + DRM overlay)

#include <cstdint>
#include <atomic>

class SdlViewer {
public:
    // Initialize SDL window. Returns false if SDL not available.
    bool init(int width, int height, float scale = 1.5f);

    // Update display with new depth frame + DRM overlay.
    // route_phase: 0=traveling, 1=at_stop
    void update(const uint16_t* depth, int w, int h,
                uint32_t total_in, uint32_t total_out, uint32_t frame_num,
                int active_passengers, float fps,
                int salon_count = 0, int current_stop = 0, int total_stops = 0,
                uint8_t route_phase = 0);

    // Process SDL events. Returns false if window closed.
    bool poll_events();

    void destroy();

    bool is_open() const { return window_ != nullptr; }

private:
    void*    window_   = nullptr; // SDL_Window*
    void*    renderer_ = nullptr; // SDL_Renderer*
    void*    texture_  = nullptr; // SDL_Texture*
    uint32_t* rgba_    = nullptr; // RGBA pixel buffer
    int       disp_w_  = 0, disp_h_ = 0;
    int       depth_w_ = 0, depth_h_ = 0;

    // Turbo colormap: depth (mm) -> RGBA
    static uint32_t depth_to_rgba(uint16_t depth, uint16_t min_d, uint16_t max_d);

    // Bitmap font rendering (3x5 glyphs at 2x scale)
    void draw_char(int x, int y, char ch, uint32_t color);
    void draw_string(int x, int y, const char* str, uint32_t color);
    void draw_panel(int x, int y, int w, int h);
    void draw_hline(int x1, int x2, int y, uint32_t color);
};
