#include "sdl_viewer.hpp"

#include <SDL2/SDL.h>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <algorithm>

// Turbo colormap (256 entries) — approximation
static void turbo_colormap(float t, uint8_t& r, uint8_t& g, uint8_t& b) {
    t = std::max(0.0f, std::min(1.0f, t));

    float r_f, g_f, b_f;
    if (t < 0.25f) {
        float s = t / 0.25f;
        r_f = 0.18f + 0.82f * s;
        g_f = 0.0f + 0.17f * s;
        b_f = 0.53f - 0.50f * s;
    } else if (t < 0.5f) {
        float s = (t - 0.25f) / 0.25f;
        r_f = 1.0f;
        g_f = 0.17f + 0.73f * s;
        b_f = 0.03f;
    } else if (t < 0.75f) {
        float s = (t - 0.5f) / 0.25f;
        r_f = 1.0f - 0.60f * s;
        g_f = 0.90f + 0.10f * s;
        b_f = 0.03f + 0.30f * s;
    } else {
        float s = (t - 0.75f) / 0.25f;
        r_f = 0.40f - 0.30f * s;
        g_f = 1.0f - 0.50f * s;
        b_f = 0.33f + 0.67f * s;
    }

    r = (uint8_t)(r_f * 255);
    g = (uint8_t)(g_f * 255);
    b = (uint8_t)(b_f * 255);
}

// --- 3x5 bitmap font ---
static void get_glyph_pixels(char ch, bool out[5][3]) {
    // Digits 0-9
    static const uint8_t digits[10][5] = {
        {0b111, 0b101, 0b101, 0b101, 0b111}, // 0
        {0b010, 0b110, 0b010, 0b010, 0b111}, // 1
        {0b111, 0b001, 0b111, 0b100, 0b111}, // 2
        {0b111, 0b001, 0b111, 0b001, 0b111}, // 3
        {0b101, 0b101, 0b111, 0b001, 0b001}, // 4
        {0b111, 0b100, 0b111, 0b001, 0b111}, // 5
        {0b111, 0b100, 0b111, 0b101, 0b111}, // 6
        {0b111, 0b001, 0b010, 0b010, 0b010}, // 7
        {0b111, 0b101, 0b111, 0b101, 0b111}, // 8
        {0b111, 0b101, 0b111, 0b001, 0b111}, // 9
    };
    // Letters A-Z
    static const uint8_t letters[26][5] = {
        {0b111, 0b101, 0b111, 0b101, 0b101}, // A
        {0b110, 0b101, 0b110, 0b101, 0b110}, // B
        {0b111, 0b100, 0b100, 0b100, 0b111}, // C
        {0b110, 0b101, 0b101, 0b101, 0b110}, // D
        {0b111, 0b100, 0b111, 0b100, 0b111}, // E
        {0b111, 0b100, 0b111, 0b100, 0b100}, // F
        {0b111, 0b100, 0b101, 0b101, 0b111}, // G
        {0b101, 0b101, 0b111, 0b101, 0b101}, // H
        {0b111, 0b010, 0b010, 0b010, 0b111}, // I
        {0b001, 0b001, 0b001, 0b101, 0b010}, // J
        {0b101, 0b110, 0b100, 0b110, 0b101}, // K
        {0b100, 0b100, 0b100, 0b100, 0b111}, // L
        {0b101, 0b111, 0b111, 0b101, 0b101}, // M
        {0b101, 0b111, 0b111, 0b101, 0b101}, // N
        {0b111, 0b101, 0b101, 0b101, 0b111}, // O
        {0b111, 0b101, 0b111, 0b100, 0b100}, // P
        {0b111, 0b101, 0b101, 0b111, 0b001}, // Q
        {0b111, 0b101, 0b111, 0b110, 0b101}, // R
        {0b111, 0b100, 0b111, 0b001, 0b111}, // S
        {0b111, 0b010, 0b010, 0b010, 0b010}, // T
        {0b101, 0b101, 0b101, 0b101, 0b111}, // U
        {0b101, 0b101, 0b101, 0b101, 0b010}, // V
        {0b101, 0b101, 0b111, 0b111, 0b101}, // W
        {0b101, 0b101, 0b010, 0b101, 0b101}, // X
        {0b101, 0b101, 0b010, 0b010, 0b010}, // Y
        {0b111, 0b001, 0b010, 0b100, 0b111}, // Z
    };
    // Symbols
    static const uint8_t sym_colon[5] = {0b000, 0b010, 0b000, 0b010, 0b000};
    static const uint8_t sym_dot[5]   = {0b000, 0b000, 0b000, 0b000, 0b010};
    static const uint8_t sym_slash[5] = {0b001, 0b001, 0b010, 0b100, 0b100};
    static const uint8_t sym_minus[5] = {0b000, 0b000, 0b111, 0b000, 0b000};
    static const uint8_t sym_plus[5]  = {0b000, 0b010, 0b111, 0b010, 0b000};
    static const uint8_t sym_pct[5]   = {0b101, 0b001, 0b010, 0b100, 0b101};
    static const uint8_t sym_eq[5]    = {0b000, 0b111, 0b000, 0b111, 0b000};
    static const uint8_t sym_space[5] = {0b000, 0b000, 0b000, 0b000, 0b000};

    const uint8_t* src = sym_space;

    if (ch >= '0' && ch <= '9') {
        src = digits[ch - '0'];
    } else if (ch >= 'A' && ch <= 'Z') {
        src = letters[ch - 'A'];
    } else if (ch >= 'a' && ch <= 'z') {
        src = letters[ch - 'a'];
    } else {
        switch (ch) {
            case ':': src = sym_colon; break;
            case '.': src = sym_dot;   break;
            case '/': src = sym_slash; break;
            case '-': src = sym_minus; break;
            case '+': src = sym_plus;  break;
            case '%': src = sym_pct;   break;
            case '=': src = sym_eq;    break;
            default:  src = sym_space; break;
        }
    }

    for (int row = 0; row < 5; row++)
        for (int col = 0; col < 3; col++)
            out[row][col] = (src[row] >> (2 - col)) & 1;
}

uint32_t SdlViewer::depth_to_rgba(uint16_t depth, uint16_t min_d, uint16_t max_d) {
    if (depth == 0) return 0xFF000000; // invalid = black

    float t = (float)(depth - min_d) / (float)(max_d - min_d);
    t = 1.0f - t; // invert: close = warm, far = cool

    uint8_t r, g, b;
    turbo_colormap(t, r, g, b);
    return 0xFF000000 | ((uint32_t)b << 16) | ((uint32_t)g << 8) | r;
}

void SdlViewer::draw_char(int x, int y, char ch, uint32_t color) {
    bool pixels[5][3];
    get_glyph_pixels(ch, pixels);
    for (int row = 0; row < 5; row++) {
        for (int col = 0; col < 3; col++) {
            if (!pixels[row][col]) continue;
            for (int sy = 0; sy < 2; sy++) {
                for (int sx = 0; sx < 2; sx++) {
                    int px = x + col * 2 + sx;
                    int py = y + row * 2 + sy;
                    if (px >= 0 && px < depth_w_ && py >= 0 && py < depth_h_) {
                        rgba_[py * depth_w_ + px] = color;
                    }
                }
            }
        }
    }
}

void SdlViewer::draw_string(int x, int y, const char* str, uint32_t color) {
    while (*str) {
        draw_char(x, y, *str, color);
        x += 8; // 3*2 pixels + 2 gap
        str++;
    }
}

void SdlViewer::draw_panel(int x, int y, int w, int h) {
    // Semi-transparent dark background
    for (int py = y; py < y + h && py < depth_h_; py++) {
        if (py < 0) continue;
        for (int px = x; px < x + w && px < depth_w_; px++) {
            if (px < 0) continue;
            int idx = py * depth_w_ + px;
            uint32_t bg = rgba_[idx];
            uint8_t r = (bg & 0xFF) * 2 / 10;
            uint8_t g = ((bg >> 8) & 0xFF) * 2 / 10;
            uint8_t b = ((bg >> 16) & 0xFF) * 2 / 10;
            rgba_[idx] = 0xFF000000 | ((uint32_t)b << 16) | ((uint32_t)g << 8) | r;
        }
    }
}

void SdlViewer::draw_hline(int x1, int x2, int y, uint32_t color) {
    if (y < 0 || y >= depth_h_) return;
    x1 = std::max(0, x1);
    x2 = std::min(depth_w_ - 1, x2);
    for (int x = x1; x <= x2; x++) {
        rgba_[y * depth_w_ + x] = color;
    }
}

bool SdlViewer::init(int width, int height, float scale) {
    if (SDL_Init(SDL_INIT_VIDEO) < 0) {
        std::fprintf(stderr, "[SDL] Init failed: %s\n", SDL_GetError());
        return false;
    }

    depth_w_ = width;
    depth_h_ = height;
    disp_w_ = (int)(width * scale);
    disp_h_ = (int)(height * scale);

    auto* win = SDL_CreateWindow("D457 Depth Emitter",
                                 SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                 disp_w_, disp_h_, SDL_WINDOW_SHOWN);
    if (!win) {
        std::fprintf(stderr, "[SDL] CreateWindow failed: %s\n", SDL_GetError());
        return false;
    }
    window_ = win;

    auto* ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!ren) {
        ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);
    }
    if (!ren) {
        std::fprintf(stderr, "[SDL] CreateRenderer failed: %s\n", SDL_GetError());
        return false;
    }
    renderer_ = ren;

    auto* tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888,
                                  SDL_TEXTUREACCESS_STREAMING, width, height);
    if (!tex) {
        std::fprintf(stderr, "[SDL] CreateTexture failed: %s\n", SDL_GetError());
        return false;
    }
    texture_ = tex;

    rgba_ = new uint32_t[width * height];

    std::printf("[SDL] Window %dx%d (depth %dx%d, scale %.1fx)\n",
                disp_w_, disp_h_, width, height, scale);
    return true;
}

void SdlViewer::update(const uint16_t* depth, int w, int h,
                        uint32_t total_in, uint32_t total_out, uint32_t frame_num,
                        int active_passengers, float fps,
                        int salon_count, int current_stop, int total_stops,
                        uint8_t route_phase) {
    if (!window_) return;

    // 1. Depth colormap
    uint16_t min_d = 300;
    uint16_t max_d = 2500;
    for (int i = 0; i < w * h; i++) {
        rgba_[i] = depth_to_rgba(depth[i], min_d, max_d);
    }

    // 2. Counting line (yellow, 3px thick)
    uint32_t yellow = 0xFF00FFFF; // ABGR: A=FF, B=00, G=FF, R=FF → yellow
    int line_y = h / 2;
    for (int dy = -1; dy <= 1; dy++) {
        draw_hline(0, w - 1, line_y + dy, yellow);
    }

    // 3. DRM overlay panel (right side)
    // DRM resource profile defaults for "counting" process (CRITICAL priority)
    // From drm_types.h: CRITICAL = cpu_quota=300000us, cpu_weight=400, memory_max=2GB
    const int panel_x = 478;
    const int panel_w = w - panel_x - 2;
    const int panel_y = 3;
    const int panel_h = 240;
    draw_panel(panel_x, panel_y, panel_w, panel_h);

    const int tx = panel_x + 4;  // text start X
    int ty = panel_y + 4;        // text start Y
    const int line_h = 13;       // line height (10px glyph + 3px gap)

    uint32_t white  = 0xFFFFFFFF;
    uint32_t green  = 0xFF44FF44;
    uint32_t cyan   = 0xFFFFFF44;  // ABGR: cyan
    uint32_t orange = 0xFF00AAFF;  // ABGR: orange

    // --- Section: DRM TUNABLE ---
    draw_string(tx, ty, "DRM TUNABLE", cyan);
    ty += line_h + 2;

    draw_string(tx, ty, "PRI:CRITICAL", white);
    ty += line_h;

    char buf[64];

    // CPU quota/period in ms (300ms/100ms = 3 cores)
    std::snprintf(buf, sizeof(buf), "CPU:300/100MS");
    draw_string(tx, ty, buf, white);
    ty += line_h;

    std::snprintf(buf, sizeof(buf), "CWT:400");
    draw_string(tx, ty, buf, white);
    ty += line_h;

    std::snprintf(buf, sizeof(buf), "MEM:2048M");
    draw_string(tx, ty, buf, white);
    ty += line_h + 4;

    // --- Section: OBSERVED ---
    draw_string(tx, ty, "OBSERVED", cyan);
    ty += line_h + 2;

    std::snprintf(buf, sizeof(buf), "FPS:%.1f", fps);
    draw_string(tx, ty, buf, green);
    ty += line_h;

    std::snprintf(buf, sizeof(buf), "PAX:%d", active_passengers);
    draw_string(tx, ty, buf, white);
    ty += line_h;

    std::snprintf(buf, sizeof(buf), "IN:%u OUT:%u", total_in, total_out);
    draw_string(tx, ty, buf, white);
    ty += line_h;

    std::snprintf(buf, sizeof(buf), "SAL:%d", salon_count);
    draw_string(tx, ty, buf, white);
    ty += line_h;

    if (total_stops > 0) {
        std::snprintf(buf, sizeof(buf), "STP:%d/%d", current_stop, total_stops);
        draw_string(tx, ty, buf, white);
        ty += line_h;
    }

    std::snprintf(buf, sizeof(buf), "F:%u", frame_num);
    draw_string(tx, ty, buf, white);
    ty += line_h + 4;

    // --- Section: BUS CONTEXT ---
    draw_string(tx, ty, "BUS CONTEXT", cyan);
    ty += line_h + 2;

    // Doors: open when at stop, closed when traveling
    bool doors_open = (route_phase == 1);
    draw_string(tx, ty, doors_open ? "DOOR:OPEN" : "DOOR:CLOSED", doors_open ? orange : white);
    ty += line_h;

    // Motion state: stopped at stop, moving when traveling
    const char* motion = (route_phase == 1) ? "MOT:STOPPED" : "MOT:MOVING";
    draw_string(tx, ty, motion, white);
    ty += line_h;

    // Phase
    const char* phase = (route_phase == 1) ? "AT STOP" : "TRAVEL";
    draw_string(tx, ty, phase, (route_phase == 1) ? green : white);
    ty += line_h;

    // 4. Upload texture and render
    auto* tex = static_cast<SDL_Texture*>(texture_);
    SDL_UpdateTexture(tex, nullptr, rgba_, w * sizeof(uint32_t));

    auto* ren = static_cast<SDL_Renderer*>(renderer_);
    SDL_RenderClear(ren);
    SDL_RenderCopy(ren, tex, nullptr, nullptr);
    SDL_RenderPresent(ren);

    // 5. Window title (compact summary)
    char title[256];
    if (total_stops > 0) {
        const char* ph = (route_phase == 1) ? "STOP" : "TRAVEL";
        std::snprintf(title, sizeof(title),
                      "D457 | Salon:%d | Stop:%d/%d %s | IN:%u OUT:%u | Pax:%d | F:%u | %.1f fps",
                      salon_count, current_stop, total_stops, ph,
                      total_in, total_out, active_passengers, frame_num, fps);
    } else {
        std::snprintf(title, sizeof(title),
                      "D457 | IN:%u OUT:%u | Pax:%d | F:%u | %.1f fps",
                      total_in, total_out, active_passengers, frame_num, fps);
    }
    SDL_SetWindowTitle(static_cast<SDL_Window*>(window_), title);
}

bool SdlViewer::poll_events() {
    SDL_Event ev;
    while (SDL_PollEvent(&ev)) {
        if (ev.type == SDL_QUIT) return false;
        if (ev.type == SDL_KEYDOWN && ev.key.keysym.sym == SDLK_ESCAPE) return false;
    }
    return true;
}

void SdlViewer::destroy() {
    delete[] rgba_;
    rgba_ = nullptr;

    if (texture_)  { SDL_DestroyTexture(static_cast<SDL_Texture*>(texture_)); texture_ = nullptr; }
    if (renderer_) { SDL_DestroyRenderer(static_cast<SDL_Renderer*>(renderer_)); renderer_ = nullptr; }
    if (window_)   { SDL_DestroyWindow(static_cast<SDL_Window*>(window_)); window_ = nullptr; }
    SDL_Quit();
}
