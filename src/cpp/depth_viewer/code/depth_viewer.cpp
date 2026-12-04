// depth_viewer.cpp — Real-time viewer for depth emitter TCP stream (protocol v2)
// Displays raw depth colormap only (no GT overlay — camera outputs raw depth).
// GT data is received but not visualized (used by passenger counting module).
// Usage: depth_viewer [--host ADDR] [--port N] [--scale N]

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <memory>
#include <string>
#include <thread>
#include <algorithm>

#include <sys/socket.h>
#include <sys/types.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <poll.h>

#include <SDL2/SDL.h>

#include "depth_protocol.hpp"
#include "shm_output.hpp" // for DEPTH_WIDTH/HEIGHT/FRAME_BYTES

static std::atomic<bool> g_stop{false};
static void on_signal(int) { g_stop.store(true); }

// --- Turbo colormap ---
static void turbo_colormap(float t, uint8_t& r, uint8_t& g, uint8_t& b) {
    t = std::max(0.0f, std::min(1.0f, t));
    float rf, gf, bf;
    if (t < 0.25f)      { float s = t/0.25f;         rf=0.18f+0.82f*s; gf=0.17f*s;       bf=0.53f-0.50f*s; }
    else if (t < 0.5f)  { float s = (t-0.25f)/0.25f; rf=1.0f;          gf=0.17f+0.73f*s;  bf=0.03f; }
    else if (t < 0.75f) { float s = (t-0.5f)/0.25f;  rf=1.0f-0.60f*s;  gf=0.90f+0.10f*s;  bf=0.03f+0.30f*s; }
    else                 { float s = (t-0.75f)/0.25f; rf=0.40f-0.30f*s; gf=1.0f-0.50f*s;   bf=0.33f+0.67f*s; }
    r = (uint8_t)(rf*255); g = (uint8_t)(gf*255); b = (uint8_t)(bf*255);
}

static uint32_t depth_to_argb(uint16_t depth, uint16_t min_d, uint16_t max_d) {
    if (depth == 0) return 0xFF000000;
    float t = 1.0f - (float)(depth - min_d) / (float)(max_d - min_d);
    uint8_t r, g, b;
    turbo_colormap(t, r, g, b);
    return 0xFF000000 | ((uint32_t)b << 16) | ((uint32_t)g << 8) | r;
}

// --- TCP helpers ---
static bool recv_exact(int fd, void* buf, size_t len) {
    auto* ptr = static_cast<uint8_t*>(buf);
    size_t got = 0;
    while (got < len && !g_stop.load()) {
        struct pollfd pfd{}; pfd.fd = fd; pfd.events = POLLIN;
        int ret = poll(&pfd, 1, 200);
        if (ret < 0) return false;
        if (ret == 0) continue;
        ssize_t n = recv(fd, ptr + got, len - got, 0);
        if (n <= 0) return false;
        got += (size_t)n;
    }
    return got == len;
}

static bool skip_bytes(int fd, size_t len) {
    uint8_t tmp[4096];
    while (len > 0 && !g_stop.load()) {
        size_t chunk = std::min(len, sizeof(tmp));
        if (!recv_exact(fd, tmp, chunk)) return false;
        len -= chunk;
    }
    return true;
}

static int tcp_connect(const char* host, uint16_t port) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    struct sockaddr_in addr{};
    addr.sin_family = AF_INET; addr.sin_port = htons(port);
    inet_aton(host, &addr.sin_addr);
    if (connect(fd, (struct sockaddr*)&addr, sizeof(addr)) < 0) { close(fd); return -1; }
    int opt = 1; setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &opt, sizeof(opt));
    int rcvbuf = 2000000; setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &rcvbuf, sizeof(rcvbuf));
    return fd;
}

// =========================================================================
int main(int argc, char* argv[]) {
    std::signal(SIGINT, on_signal);
    std::signal(SIGTERM, on_signal);

    float scale = 1.5f;
    std::string host = "127.0.0.1";
    uint16_t port = DEPTH_PROTO_PORT;

    for (int i = 1; i < argc; i++) {
        if (!std::strcmp(argv[i],"--scale") && i+1<argc) scale = std::atof(argv[++i]);
        else if (!std::strcmp(argv[i],"--host") && i+1<argc) host = argv[++i];
        else if (!std::strcmp(argv[i],"--port") && i+1<argc) port = (uint16_t)std::atoi(argv[++i]);
        else if (!std::strcmp(argv[i],"--help")) {
            std::printf("Usage: depth_viewer [--host ADDR] [--port N] [--scale N]\n");
            std::printf("  Protocol v2: CONFIG + DEPTH + IMU messages\n");
            std::printf("  Keys: SPACE=pause, Q/ESC=quit\n");
            return 0;
        }
    }

    const int W = DEPTH_WIDTH, H = DEPTH_HEIGHT;

    std::printf("============================================================\n");
    std::printf(" Depth Viewer (TCP consumer, protocol v2)\n");
    std::printf("   Resolution : %dx%d\n", W, H);
    std::printf("   Scale      : %.1fx\n", scale);
    std::printf("   Server     : %s:%u\n", host.c_str(), port);
    std::printf("   Keys       : SPACE=pause, Q/ESC=quit\n");
    std::printf("============================================================\n");

    // Connect
    int sock = -1;
    std::printf("[VIEWER] Connecting to %s:%u ...\n", host.c_str(), port);
    while (!g_stop.load()) {
        sock = tcp_connect(host.c_str(), port);
        if (sock >= 0) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
    }
    if (g_stop.load()) return 0;
    std::printf("[VIEWER] Connected!\n");

    bool config_received = false;

    // SDL2
    if (SDL_Init(SDL_INIT_VIDEO) < 0) {
        std::fprintf(stderr, "[SDL] Init failed: %s\n", SDL_GetError());
        return 1;
    }

    int disp_w = (int)(W*scale), disp_h = (int)(H*scale);
    SDL_Window* window = SDL_CreateWindow("Depth Viewer",
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
        disp_w, disp_h, SDL_WINDOW_SHOWN | SDL_WINDOW_RESIZABLE);
    SDL_Renderer* renderer = SDL_CreateRenderer(window, -1,
        SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!renderer) renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_SOFTWARE);
    SDL_Texture* texture = SDL_CreateTexture(renderer,
        SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, W, H);

    auto rgba_ptr = std::make_unique<uint32_t[]>(W*H);
    auto depth_ptr = std::make_unique<uint16_t[]>(W*H);
    auto* rgba = rgba_ptr.get();
    auto* depth_buf = depth_ptr.get();

    bool paused = false;
    uint32_t frames_displayed = 0, last_frame_num = 0;
    auto t_last_fps = std::chrono::steady_clock::now();
    int fps_counter = 0;
    float display_fps = 0;

    // Main message loop
    DmsgHeader mhdr{};

    while (!g_stop.load()) {
        // Poll SDL
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_QUIT) g_stop.store(true);
            if (ev.type == SDL_KEYDOWN) switch (ev.key.keysym.sym) {
                case SDLK_ESCAPE: case SDLK_q: g_stop.store(true); break;
                case SDLK_SPACE: paused=!paused; std::printf("[VIEWER] %s\n", paused?"PAUSED":"RESUMED"); break;
                default: break;
            }
        }

        // Read message header
        if (!recv_exact(sock, &mhdr, DMSG_HEADER_SIZE)) {
            if (g_stop.load()) break;
            std::printf("[VIEWER] Connection lost, reconnecting...\n");
            close(sock); sock = -1;
            while (!g_stop.load()) {
                sock = tcp_connect(host.c_str(), port);
                if (sock >= 0) break;
                std::this_thread::sleep_for(std::chrono::milliseconds(500));
            }
            if (g_stop.load()) break;
            std::printf("[VIEWER] Reconnected!\n");
            config_received = false;
            continue;
        }

        if (mhdr.magic != DEPTH_PROTO_MAGIC) {
            std::fprintf(stderr, "[VIEWER] Bad magic 0x%08X, skipping byte...\n", mhdr.magic);
            // Shift header by 1 byte and read 1 more byte to resync
            std::memmove(&mhdr, reinterpret_cast<uint8_t*>(&mhdr) + 1, DMSG_HEADER_SIZE - 1);
            uint8_t byte;
            if (recv_exact(sock, &byte, 1)) {
                reinterpret_cast<uint8_t*>(&mhdr)[DMSG_HEADER_SIZE - 1] = byte;
            }
            continue;
        }

        // Dispatch by message type
        switch (mhdr.msg_type) {
            case DMSG_CONFIG: {
                DmsgConfigPayload cfg{};
                if (mhdr.payload_bytes >= DMSG_CONFIG_PAYLOAD_SIZE) {
                    if (!recv_exact(sock, &cfg, DMSG_CONFIG_PAYLOAD_SIZE)) break;
                    // Skip any extra bytes
                    if (mhdr.payload_bytes > DMSG_CONFIG_PAYLOAD_SIZE) {
                        skip_bytes(sock, mhdr.payload_bytes - DMSG_CONFIG_PAYLOAD_SIZE);
                    }
                } else {
                    skip_bytes(sock, mhdr.payload_bytes);
                    break;
                }
                config_received = true;
                std::printf("[VIEWER] CONFIG: %ux%u @%.0ffps fx=%.1f fy=%.1f baseline=%.0fmm\n",
                            cfg.width, cfg.height, cfg.fps, cfg.fx, cfg.fy, cfg.baseline_mm);
                break;
            }

            case DMSG_IMU: {
                skip_bytes(sock, mhdr.payload_bytes);
                break;
            }

            case DMSG_DEPTH: {
                // Read depth payload header
                DmsgDepthPayload dpay{};
                if (mhdr.payload_bytes < DMSG_DEPTH_PAYLOAD_SIZE) {
                    skip_bytes(sock, mhdr.payload_bytes);
                    break;
                }
                if (!recv_exact(sock, &dpay, DMSG_DEPTH_PAYLOAD_SIZE)) break;

                size_t remaining = mhdr.payload_bytes - DMSG_DEPTH_PAYLOAD_SIZE;

                // Read depth data
                if (dpay.depth_bytes != DEPTH_FRAME_BYTES || remaining < dpay.depth_bytes) {
                    skip_bytes(sock, remaining);
                    break;
                }
                if (!recv_exact(sock, depth_buf, DEPTH_FRAME_BYTES)) break;
                remaining -= DEPTH_FRAME_BYTES;

                // Skip GT data (consumed by passenger counting module, not viewer)
                if (remaining > 0) skip_bytes(sock, remaining);

                last_frame_num = dpay.frame_number;

                if (paused) break;

                // Colorize raw depth -> turbo colormap
                uint16_t min_d = 300, max_d = 2500;
                for (int i = 0; i < W*H; i++) rgba[i] = depth_to_argb(depth_buf[i], min_d, max_d);

                // Render
                SDL_UpdateTexture(texture, nullptr, rgba, W*sizeof(uint32_t));
                SDL_RenderClear(renderer);
                SDL_RenderCopy(renderer, texture, nullptr, nullptr);
                SDL_RenderPresent(renderer);

                frames_displayed++;
                fps_counter++;

                auto t_now = std::chrono::steady_clock::now();
                double elapsed = std::chrono::duration<double>(t_now - t_last_fps).count();
                if (elapsed >= 1.0) {
                    display_fps = fps_counter / (float)elapsed;
                    fps_counter = 0;
                    t_last_fps = t_now;
                }

                char title[128];
                std::snprintf(title, sizeof(title),
                    "D457 Depth | F:%u | %.1f fps", last_frame_num, display_fps);
                SDL_SetWindowTitle(window, title);
                break;
            }

            default:
                // Unknown message type — skip payload
                skip_bytes(sock, mhdr.payload_bytes);
                break;
        }
    }

    rgba_ptr.reset();
    depth_ptr.reset();
    if (sock >= 0) close(sock);
    SDL_DestroyTexture(texture);
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();

    std::printf("[VIEWER] Stopped. Displayed %u frames.\n", frames_displayed);
    return 0;
}
