#include "count_viewer.hpp"
#include <SDL2/SDL.h>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <algorithm>

// --- 3x5 bitmap font (A-Z, 0-9, symbols) ---
static void get_glyph_pixels(char ch, bool out[5][3]) {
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
    static const uint8_t sym_colon[5] = {0b000, 0b010, 0b000, 0b010, 0b000};
    static const uint8_t sym_plus[5]  = {0b000, 0b010, 0b111, 0b010, 0b000};
    static const uint8_t sym_minus[5] = {0b000, 0b000, 0b111, 0b000, 0b000};
    static const uint8_t sym_pct[5]   = {0b101, 0b001, 0b010, 0b100, 0b101};
    static const uint8_t sym_dot[5]   = {0b000, 0b000, 0b000, 0b000, 0b010};
    static const uint8_t sym_slash[5] = {0b001, 0b001, 0b010, 0b100, 0b100};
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
            case '+': src = sym_plus;  break;
            case '-': src = sym_minus; break;
            case '%': src = sym_pct;   break;
            case '.': src = sym_dot;   break;
            case '/': src = sym_slash; break;
            default:  src = sym_space; break;
        }
    }

    for (int row = 0; row < 5; row++)
        for (int col = 0; col < 3; col++)
            out[row][col] = (src[row] >> (2 - col)) & 1;
}

// --- Turbo colormap ---
static void turbo_colormap(float t, uint8_t& r, uint8_t& g, uint8_t& b) {
    t = std::max(0.0f, std::min(1.0f, t));
    float rf, gf, bf;
    if (t < 0.25f)      { float s = t/0.25f;         rf=0.18f+0.82f*s; gf=0.17f*s;       bf=0.53f-0.50f*s; }
    else if (t < 0.5f)  { float s = (t-0.25f)/0.25f; rf=1.0f;          gf=0.17f+0.73f*s;  bf=0.03f; }
    else if (t < 0.75f) { float s = (t-0.5f)/0.25f;  rf=1.0f-0.60f*s;  gf=0.90f+0.10f*s;  bf=0.03f+0.30f*s; }
    else                { float s = (t-0.75f)/0.25f; rf=0.40f-0.30f*s; gf=1.0f-0.50f*s;   bf=0.33f+0.67f*s; }
    r = (uint8_t)(rf*255); g = (uint8_t)(gf*255); b = (uint8_t)(bf*255);
}

uint32_t CountViewer::depth_to_argb(uint16_t depth, uint16_t min_d, uint16_t max_d) {
    if (depth == 0) return 0xFF000000;
    float t = 1.0f - (float)(depth - min_d) / (float)(max_d - min_d);
    uint8_t r, g, b;
    turbo_colormap(t, r, g, b);
    return 0xFF000000 | ((uint32_t)b << 16) | ((uint32_t)g << 8) | r;
}

uint32_t CountViewer::label_color(int label) {
    static const uint32_t palette[] = {
        0x80FF4444, 0x8044FF44, 0x804444FF, 0x80FFFF44,
        0x80FF44FF, 0x8044FFFF, 0x80FF8844, 0x8088FF44,
    };
    if (label <= 0) return 0;
    return palette[(label - 1) % 8];
}

bool CountViewer::init(int w, int h, float scale) {
    if (SDL_Init(SDL_INIT_VIDEO) < 0) {
        std::fprintf(stderr, "[SDL] Init failed: %s\n", SDL_GetError());
        return false;
    }

    depth_w_ = w;
    depth_h_ = h;
    scale_ = scale;
    disp_w_ = (int)(w * scale);
    disp_h_ = (int)(h * scale);

    auto* win = SDL_CreateWindow("Passenger Counter",
                                 SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                 disp_w_, disp_h_, SDL_WINDOW_SHOWN);
    if (!win) {
        std::fprintf(stderr, "[SDL] CreateWindow failed: %s\n", SDL_GetError());
        return false;
    }
    window_ = win;

    auto* ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!ren) ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);
    if (!ren) {
        std::fprintf(stderr, "[SDL] CreateRenderer failed: %s\n", SDL_GetError());
        return false;
    }
    renderer_ = ren;

    auto* tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888,
                                  SDL_TEXTUREACCESS_STREAMING, w, h);
    if (!tex) {
        std::fprintf(stderr, "[SDL] CreateTexture failed: %s\n", SDL_GetError());
        return false;
    }
    texture_ = tex;

    rgba_ = new uint32_t[w * h];
    return true;
}

void CountViewer::destroy() {
    delete[] rgba_;
    rgba_ = nullptr;
    if (texture_)  { SDL_DestroyTexture(static_cast<SDL_Texture*>(texture_)); texture_ = nullptr; }
    if (renderer_) { SDL_DestroyRenderer(static_cast<SDL_Renderer*>(renderer_)); renderer_ = nullptr; }
    if (window_)   { SDL_DestroyWindow(static_cast<SDL_Window*>(window_)); window_ = nullptr; }
    SDL_Quit();
}

bool CountViewer::poll_events(bool& paused) {
    SDL_Event ev;
    while (SDL_PollEvent(&ev)) {
        if (ev.type == SDL_QUIT) return false;
        if (ev.type == SDL_KEYDOWN) {
            switch (ev.key.keysym.sym) {
                case SDLK_ESCAPE:
                case SDLK_q:
                    return false;
                case SDLK_SPACE:
                    paused = !paused;
                    break;
                default:
                    break;
            }
        }
    }
    return true;
}

void CountViewer::draw_circle(int cx, int cy, int r, uint32_t color) {
    uint8_t cr = color & 0xFF;
    uint8_t cg = (color >> 8) & 0xFF;
    uint8_t cb = (color >> 16) & 0xFF;
    uint8_t ca = (color >> 24) & 0xFF;

    for (int dy = -r; dy <= r; dy++) {
        int py = cy + dy;
        if (py < 0 || py >= depth_h_) continue;
        int dx_max = (int)std::sqrt((float)(r * r - dy * dy));
        for (int dx = -dx_max; dx <= dx_max; dx++) {
            int px = cx + dx;
            if (px < 0 || px >= depth_w_) continue;
            int dist2 = dx * dx + dy * dy;
            int r_inner = r - 1;
            if (r > 3 && dist2 < r_inner * r_inner) continue;

            int idx = py * depth_w_ + px;
            uint32_t bg = rgba_[idx];
            uint8_t br2 = bg & 0xFF;
            uint8_t bg2 = (bg >> 8) & 0xFF;
            uint8_t bb2 = (bg >> 16) & 0xFF;
            uint8_t nr = (uint8_t)((cr * ca + br2 * (255 - ca)) / 255);
            uint8_t ng = (uint8_t)((cg * ca + bg2 * (255 - ca)) / 255);
            uint8_t nb = (uint8_t)((cb * ca + bb2 * (255 - ca)) / 255);
            rgba_[idx] = 0xFF000000 | ((uint32_t)nb << 16) | ((uint32_t)ng << 8) | nr;
        }
    }
}

void CountViewer::draw_hline(int x1, int x2, int y, uint32_t color) {
    if (y < 0 || y >= depth_h_) return;
    x1 = std::max(0, x1);
    x2 = std::min(depth_w_ - 1, x2);
    for (int x = x1; x <= x2; x++) {
        rgba_[y * depth_w_ + x] = color;
    }
}

void CountViewer::draw_char(int x, int y, char ch, uint32_t color) {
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

void CountViewer::draw_string(int x, int y, const char* str, uint32_t color) {
    while (*str) {
        draw_char(x, y, *str, color);
        x += 8;
        str++;
    }
}

void CountViewer::draw_number(int x, int y, int num, uint32_t color) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%d", num);
    draw_string(x, y, buf, color);
}

void CountViewer::draw_panel(int x, int y, int w, int h) {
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

void CountViewer::render(const uint16_t* depth, int w, int h,
                          const std::vector<Blob>& blobs,
                          const std::vector<int>& label_map,
                          const std::vector<Track>& tracks,
                          const CounterStats& stats,
                          const ValidationMetrics& metrics,
                          float line_y_px,
                          uint32_t frame_num, float fps,
                          const DrmDisplayState& drm,
                          int current_stop, int total_stops,
                          uint8_t route_phase) {
    if (!window_) return;

    // 1. Depth colormap
    uint16_t min_d = 300, max_d = 2500;
    for (int i = 0; i < w * h; i++) {
        rgba_[i] = depth_to_argb(depth[i], min_d, max_d);
    }

    // 2. Blob overlay (tint foreground pixels by cluster color)
    for (int i = 0; i < w * h; i++) {
        int lbl = label_map[i];
        if (lbl <= 0) continue;

        uint32_t lc = label_color(lbl);
        uint8_t lr = lc & 0xFF;
        uint8_t lg = (lc >> 8) & 0xFF;
        uint8_t lb = (lc >> 16) & 0xFF;
        uint8_t la = (lc >> 24) & 0xFF;

        uint32_t bg = rgba_[i];
        uint8_t br = bg & 0xFF;
        uint8_t bgg = (bg >> 8) & 0xFF;
        uint8_t bb = (bg >> 16) & 0xFF;

        uint8_t nr = (uint8_t)((lr * la + br * (255 - la)) / 255);
        uint8_t ng = (uint8_t)((lg * la + bgg * (255 - la)) / 255);
        uint8_t nb = (uint8_t)((lb * la + bb * (255 - la)) / 255);
        rgba_[i] = 0xFF000000 | ((uint32_t)nb << 16) | ((uint32_t)ng << 8) | nr;
    }

    // 3. Track centroids
    for (const auto& t : tracks) {
        if (t.miss_count > 3) continue;

        float cu = t.pixel_u;
        float cv = t.pixel_v;

        uint32_t color = 0xFFFFFFFF;
        if (t.direction == 1) color = 0xFF44FF44;
        else if (t.direction == 2) color = 0xFF4444FF;

        draw_circle((int)cu, (int)cv, 5, color);
        draw_number((int)cu + 7, (int)cv - 5, (int)t.id, color);
    }

    // 4. Counting line
    int line_y = (int)line_y_px;
    uint32_t line_color = 0xFF00FFFF; // yellow
    for (int dy = -1; dy <= 1; dy++) {
        draw_hline(0, w - 1, line_y + dy, line_color);
    }

    // 5. Stats overlay (top-left)
    uint32_t white = 0xFFFFFFFF;
    uint32_t green = 0xFF44FF44;
    uint32_t red   = 0xFF4444FF;

    draw_string(5, 5, "IN:", green);
    draw_number(5 + 4 * 8, 5, (int)stats.total_in, green);

    draw_string(5, 18, "OUT:", red);
    draw_number(5 + 5 * 8, 18, (int)stats.total_out, red);

    draw_string(5, 35, "GT:", white);
    draw_number(5 + 4 * 8, 35, (int)metrics.gt_total_in, white);
    draw_string(5 + 4 * 8 + 5 * 8, 35, "-", white);
    draw_number(5 + 4 * 8 + 6 * 8, 35, (int)metrics.gt_total_out, white);

    char det_str[32];
    std::snprintf(det_str, sizeof(det_str), "DET:%d%%", (int)(metrics.detection_rate() * 100));
    draw_string(5, 48, det_str, white);

    // 6. DRM Process Parameters panel (right side, compact)
    const int panel_x = 531;
    const int panel_w = w - panel_x - 2;
    const int panel_y = 3;
    const int panel_h = 280;
    draw_panel(panel_x, panel_y, panel_w, panel_h);

    const int tx = panel_x + 3;
    int ty = panel_y + 3;
    const int lh = 12;  // line height

    uint32_t cyan   = 0xFFFFFF44;  // section headers
    uint32_t orange = 0xFF00AAFF;

    // --- DRM TUNABLE (real data from DRM manager) ---
    draw_string(tx, ty, "DRM", cyan);
    ty += lh + 1;

    char buf[64];

    // Priority with color coding
    uint32_t prio_color = white;
    if (drm.priority >= 6) prio_color = red;       // CRITICAL/ALWAYS_ON
    else if (drm.priority >= 5) prio_color = orange; // HIGH
    else if (drm.priority <= 1) prio_color = 0xFF888888; // FROZEN/IDLE — dim
    draw_string(tx, ty, drm_prio_short(drm.priority), prio_color);
    ty += lh;

    // CPU quota
    if (drm.cpu_quota_us > 0) {
        std::snprintf(buf, sizeof(buf), "C:%uMS", drm.cpu_quota_us / 1000);
    } else {
        std::snprintf(buf, sizeof(buf), "C:MAX");
    }
    draw_string(tx, ty, buf, white);
    ty += lh;

    std::snprintf(buf, sizeof(buf), "W:%u", drm.cpu_weight);
    draw_string(tx, ty, buf, white);
    ty += lh;

    // Self-observed CPU% and RSS
    std::snprintf(buf, sizeof(buf), "%.0f%%", drm.cpu_pct);
    draw_string(tx, ty, buf, (drm.cpu_pct > 50.0f) ? orange : green);
    ty += lh;

    std::snprintf(buf, sizeof(buf), "%.0fM", drm.rss_mb);
    draw_string(tx, ty, buf, white);
    ty += lh + 3;

    // --- OBSERVED ---
    draw_string(tx, ty, "OBS", cyan);
    ty += lh + 1;

    std::snprintf(buf, sizeof(buf), "%.0fF", fps);
    draw_string(tx, ty, buf, green);
    ty += lh;

    std::snprintf(buf, sizeof(buf), "B:%d", (int)blobs.size());
    draw_string(tx, ty, buf, white);
    ty += lh;

    std::snprintf(buf, sizeof(buf), "T:%d", (int)tracks.size());
    draw_string(tx, ty, buf, white);
    ty += lh;

    int salon = stats.salon_count();
    std::snprintf(buf, sizeof(buf), "I:%u", stats.total_in);
    draw_string(tx, ty, buf, green);
    ty += lh;

    std::snprintf(buf, sizeof(buf), "O:%u", stats.total_out);
    draw_string(tx, ty, buf, red);
    ty += lh;

    std::snprintf(buf, sizeof(buf), "S:%d", salon);
    draw_string(tx, ty, buf, white);
    ty += lh;

    std::snprintf(buf, sizeof(buf), "D:%d%%", (int)(metrics.detection_rate() * 100));
    draw_string(tx, ty, buf, white);
    ty += lh;

    std::snprintf(buf, sizeof(buf), "A:%d%%", (int)(metrics.counting_accuracy() * 100));
    draw_string(tx, ty, buf, (metrics.counting_accuracy() >= 0.9f) ? green : orange);
    ty += lh + 3;

    // --- BUS (from DRM context or GT fallback) ---
    draw_string(tx, ty, "BUS", cyan);
    ty += lh + 1;

    if (total_stops > 0) {
        std::snprintf(buf, sizeof(buf), "%d/%d", current_stop, total_stops);
        draw_string(tx, ty, buf, white);
        ty += lh;
    }

    // Prefer DRM bus context if connected, otherwise use GT route_phase
    bool doors_open = drm.drm_connected ? drm.doors_open : (route_phase == 1);
    draw_string(tx, ty, doors_open ? "OPEN" : "SHUT",
                doors_open ? orange : white);
    ty += lh;

    if (drm.drm_connected) {
        const char* motion = (drm.motion_state == 1) ? "MOVE" :
                             (drm.motion_state == 2) ? "BRAKE" : "STOP";
        draw_string(tx, ty, motion,
                    (drm.motion_state == 0) ? green : white);
        ty += lh;

        if (drm.incident_active) {
            std::snprintf(buf, sizeof(buf), "INC:%d", drm.incident_severity);
            draw_string(tx, ty, buf, red);
        }
    } else {
        const char* phase = (route_phase == 1) ? "STOP" : "MOVE";
        draw_string(tx, ty, phase, (route_phase == 1) ? green : white);
    }

    // 7. Upload texture and render
    auto* tex = static_cast<SDL_Texture*>(texture_);
    SDL_UpdateTexture(tex, nullptr, rgba_, w * sizeof(uint32_t));

    auto* ren = static_cast<SDL_Renderer*>(renderer_);
    SDL_RenderClear(ren);
    SDL_RenderCopy(ren, tex, nullptr, nullptr);
    SDL_RenderPresent(ren);

    // 8. Window title
    int gt_salon = (int)metrics.gt_total_in - (int)metrics.gt_total_out;
    char title[320];
    std::snprintf(title, sizeof(title),
                  "Counter | IN:%u OUT:%u Salon:%d | GT:%u/%u/%d | Det:%.0f%% Acc:%.0f%% | F:%u | %.1f fps",
                  stats.total_in, stats.total_out, salon,
                  metrics.gt_total_in, metrics.gt_total_out, gt_salon,
                  metrics.detection_rate() * 100.0f,
                  metrics.counting_accuracy() * 100.0f,
                  frame_num, fps);
    SDL_SetWindowTitle(static_cast<SDL_Window*>(window_), title);
}
